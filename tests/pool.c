#include <capsule_c/tasks.h>
#include <assert.h>
#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static void mix(const unsigned char *in, unsigned char *out, unsigned char *scratch) {
  assert(!scratch[0] && !scratch[1]);
  scratch[0] = (unsigned char)(in[0] ^ 97);
  scratch[1] = 1;
  out[0] = scratch[0];
}

CAP_DEFINE_MAP(mix_rows, mix, 1, 1, 2);

static pthread_t owner;
static atomic_int arrivals, caller_seen, initialized;
static _Thread_local int entered, ready;

static void initialize(void) {
  assert(!pthread_equal(pthread_self(), owner) && !ready);
  ready = 1;
  atomic_fetch_add(&initialized, 1);
}

/* The first range holds its lane until all four lanes have work.
 * This checks real participation independently of elapsed time. */
static void together(const unsigned char *in, unsigned char *out, unsigned char *scratch) {
  if (!entered) {
    entered = 1;
    if (pthread_equal(pthread_self(), owner)) atomic_store(&caller_seen, 1);
    atomic_fetch_add(&arrivals, 1);
    while (atomic_load(&arrivals) < 4) sched_yield();
  }
  mix(in, out, scratch);
}

CAP_DEFINE_MAP(all_lanes, together, 1, 1, 2);

static cap_pool *shared_team;
static void nested(const unsigned char *in, unsigned char *out, unsigned char *scratch) {
  cap_batch next = {{1, 1, 2}, 1, 1, 1, in, 1, out, 1, scratch, 8, 0};
  assert(cap_pool_map(shared_team, &mix_rows, &next) == CAP_BUSY);
  mix(in, out, scratch);
}

static void check_map(void) {
  enum { N = 65537 };
  static unsigned char in[N], out[N];
  unsigned char scratch[8];
  for (size_t i = 0; i < N; i++) in[i] = (unsigned char)(i * 53);
  cap_batch b = {{1, 1, 2}, N, 1, 1, in, N, out, N, scratch, sizeof scratch, 0};
  owner = pthread_self();
  for (int init = 0; init < 2; init++) {
    atomic_store(&arrivals, 0);
    atomic_store(&caller_seen, 0);
    cap_pool *pool = cap_pool_open(4, init ? initialize : NULL);
    assert(pool);
    b.count = N;
    b.grain = 0;
    assert(cap_pool_map(pool, &all_lanes, &b) == CAP_DONE);
    assert(atomic_load(&arrivals) == 4 && atomic_load(&caller_seen) == !init);
    assert(atomic_load(&initialized) == 4 * init);
    for (size_t i = 0; i < N; i++) assert(out[i] == (in[i] ^ 97));
    for (size_t r = 0; r < 128; r++) {
      b.count = r % 4 ? r * 3 + 1 : N - r;
      b.grain = r % 3 ? 0 : 17;
      memset(out, 0, N);
      assert(cap_pool_map(pool, &mix_rows, &b) == CAP_DONE);
      for (size_t i = 0; i < N; i++)
        assert(out[i] == (i < b.count ? (in[i] ^ 97) : 0));
    }
    b.width.scratch = 1;
    assert(cap_pool_map(pool, &mix_rows, &b) == CAP_INVALID);
    b.width.scratch = 2;
    b.scratch_capacity--;
    assert(cap_pool_map(pool, &mix_rows, &b) == CAP_INVALID);
    b.scratch_capacity++;
    b.count = 1;
    b.grain = SIZE_MAX;
    shared_team = pool;
    assert(cap_pool_run(pool, nested, &b) == CAP_DONE);
    cap_pool_close(pool);
    shared_team = NULL;
  }
  puts("+ packed maps, partial tails, four active lanes and isolated initializers");
}

int main(void) {
  check_map();
  unsigned char bytes[512];
  cap_arena a = {bytes + 1, sizeof bytes - 1, 0};
  assert(!cap_take(&a, SIZE_MAX, 4, 8) && !a.used);
  assert(!cap_take(&a, 1, 4, 3) && !a.used);
  unsigned char *aligned = cap_take(&a, 2, 4, 64);
  assert(aligned && !((uintptr_t)aligned % 64));
  size_t mark = a.used;
  assert(!cap_take(&a, 1, sizeof bytes, 1) && a.used == mark);
  assert(!cap_pool_open(0, NULL) && !cap_pool_open(65, NULL));
  unsigned char input[1009], output[2018], scratch[8];
  for (size_t i = 0; i < sizeof input; i++) input[i] = (unsigned char)i;
  cap_batch b = {{1, 1, 2}, sizeof input, 1, 2, input, sizeof input,
                 output, sizeof output, scratch, sizeof scratch, 0};
  cap_pool *team = cap_pool_open(4, NULL);
  assert(team && cap_pool_run(team, mix, &(cap_batch){0}) == CAP_DONE);
  memset(output, 0xcc, sizeof output);
  cap_batch bad = b;
  bad.scratch_capacity--;
  assert(cap_pool_run(team, mix, &bad) == CAP_INVALID);
  bad = b;
  bad.input = output + 1;
  assert(cap_pool_run(team, mix, &bad) == CAP_INVALID);
  bad = b;
  bad.scratch = output + 2;
  assert(cap_pool_run(team, mix, &bad) == CAP_INVALID);
  bad = b;
  bad.output_stride = SIZE_MAX;
  assert(cap_pool_run(team, mix, &bad) == CAP_INVALID);
  bad = b;
  bad.count = SIZE_MAX;
  assert(cap_pool_run(team, mix, &bad) == CAP_INVALID);
  for (size_t i = 0; i < sizeof output; i++) assert(output[i] == 0xcc);
  const size_t grain[] = {0, 1, 7, 128, SIZE_MAX};
  for (size_t n = 0; n < 500; n++) {
    memset(output, 0xcc, sizeof output);
    b.grain = grain[n % 5];
    b.count = n % 4 ? sizeof input : 3;
    cap_status done = n & 1 ? cap_pool_run(team, mix, &b) : cap_pool_map(team, &mix_rows, &b);
    assert(done == CAP_DONE);
    for (size_t i = 0; i < sizeof input; i++) {
      assert(output[2*i] == (i < b.count ? (input[i] ^ 97) : 0xcc));
      assert(output[2*i+1] == 0xcc);
    }
  }
  cap_pool_close(team);
  puts("+ arena exhaustion, disjoint regions, scratch reset and 500 scheduling rounds");
}
