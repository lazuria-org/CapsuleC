/* Search only declared kernels. Every plan is compared in a fresh process.
 * The promoted plan is a recommendation. Nothing edits the capsule. */
#define _GNU_SOURCE
#include "task_contract.h"
#include "sandbox.h"
#include "../include/capsule_c/judge.h"
#include <dlfcn.h>
#include <stdint.h>
#include <sys/wait.h>
#include <time.h>

enum { MAX_PLANS = 256, SAMPLES = 5 };
typedef struct {
  const char *file;
  size_t workers, grain, padding;
  double ns;
} plan;
typedef struct {
  cap_widths widths;
  size_t rows;
  const char *symbol;
  unsigned char *input, *expected;
} corpus;

static int prepare(corpus *c, cap_kernel oracle, uint32_t seed) {
  cap_widths w = c->widths;
  /* Amortize wakeup even on tiny reductions. */
  c->rows = 4194304 / (w.input + w.output) + 1;
  c->input = malloc(c->rows * w.input);
  c->expected = malloc(c->rows * w.output);
  if (!c->input || !c->expected) return 0;
  for (size_t i = 0; i < c->rows; i++) {
    unsigned char *in = c->input + w.input * i;
    for (size_t j = 0; j < w.input; j++) {
      seed ^= seed << 13;
      seed ^= seed >> 17;
      seed ^= seed << 5;
      in[j] = i < 4 ? (unsigned char)(85 * i) : (unsigned char)seed;
    }
    unsigned char scratch[4096] = {0};
    oracle(in, c->expected + i * w.output, scratch);
  }
  return 1;
}

static void release(corpus *c) {
  free(c->input);
  free(c->expected);
}

static double clock_ns(void) {
  struct timespec t;
  if (clock_gettime(CLOCK_MONOTONIC, &t)) _exit(2);
  return (double)t.tv_sec * 1e9 + (double)t.tv_nsec;
}

static double median(double v[SAMPLES]) {
  for (int i = 1; i < SAMPLES; i++) {
    double item = v[i];
    int j = i;
    while (j && item < v[j-1]) { v[j] = v[j-1]; j--; }
    v[j] = item;
  }
  return v[SAMPLES / 2];
}

static const cap_judge *judge;

static void trial(const corpus *c, const plan *p, double *ns) {
  alarm(15);
  cap_pool *team = p->workers ? cap_pool_open(p->workers, sandbox) : NULL;
  if (p->workers && !team) _exit(2);
  cap_widths w = c->widths;
  size_t stride = w.output + p->padding, room = c->rows * stride;
  size_t bytes = room + (p->workers ? p->workers : 1) * w.scratch + 128;
  cap_arena storage = {malloc(bytes), bytes, 0};
  unsigned char *out = cap_take(&storage, room, 1, 64);
  unsigned char *scratch = cap_take(&storage, p->workers ? p->workers : 1, w.scratch, 64);
  if (!out || !scratch) _exit(2);
  cap_batch b = {w, c->rows, w.input, stride, c->input, c->rows * w.input,
                 out, room, scratch, p->workers * w.scratch, p->grain};
  sandbox();
  void *lib = dlopen(p->file, RTLD_NOW | RTLD_LOCAL);
  cap_kernel kernel = lib ? (cap_kernel)dlsym(lib, c->symbol) : NULL;
  const cap_map *(*get_map)(void) = lib ? dlsym(lib, "capc_inspected_map") : NULL;
  const cap_map *map = get_map ? get_map() : NULL;
  if (!kernel || !map || map->one != kernel || !map->many ||
      map->width.input != w.input || map->width.output != w.output ||
      map->width.scratch != w.scratch) _exit(2);
  /* The search must also respect the capsule's hand-written criteria.
   * Keep the dedicated parallel calibration independent of these checks. */
  if (judge) {
    char why[400];
    for (size_t i = 0; i < judge->count; i++) {
      cap_verdict v = judge->checks[i].check((cap_fn)kernel, why, sizeof why);
      if (v != CAP_PASS) _exit(v == CAP_FAIL ? 1 : 2);
    }
  }
  double samples[SAMPLES];
  for (int pass = -1; pass < SAMPLES; pass++) {
    memset(out, 0xa5, room);
    double before = clock_ns();
    if (team) {
      if (cap_pool_map(team, map, &b) != CAP_DONE) _exit(2);
    } else if (!p->padding) {
      map->many(c->input, out, scratch, c->rows);
    } else {
      for (size_t i = 0; i < c->rows; i++) {
        memset(scratch, 0, w.scratch);
        kernel(c->input + i * w.input, out + i * stride, scratch);
      }
    }
    double elapsed = clock_ns() - before;
    for (size_t i = 0; i < c->rows; i++) {
      if (memcmp(out + i * stride, c->expected + i * w.output, w.output)) _exit(1);
      for (size_t j = w.output; j < stride; j++) if (out[i * stride + j] != 0xa5) _exit(1);
    }
    if (pass >= 0) samples[pass] = elapsed / (double)c->rows;
  }
  *ns = median(samples);
  /* Exit the entire sandbox with its idle workers. No teardown syscalls. */
  _exit(0);
}

static int run_plan(const corpus *c, plan *p) {
  double *ns = mmap(NULL, sizeof *ns, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
  if (ns == MAP_FAILED) return 2;
  pid_t pid = fork();
  if (!pid) trial(c, p, ns);
  int status = 0, result = 2;
  if (pid > 0 && waitpid(pid, &status, 0) == pid) {
    if (WIFSIGNALED(status)) result = WTERMSIG(status) == SIGALRM ? 2 : 1;
    else if (WIFEXITED(status)) result = WEXITSTATUS(status);
    if (!result && !(*ns > 0)) result = 2;
    if (!result) p->ns = *ns;
  }
  munmap(ns, sizeof *ns);
  return result;
}

static void describe(const char *kind, const plan *p) {
  const char *slash = strrchr(p->file, '/');
  printf("%s %s workers=%zu grain=%zu padding=%zu %.3f ns/row\n", kind,
         slash ? slash + 1 : p->file, p->workers, p->grain, p->padding, p->ns);
}

static plan tried[MAX_PLANS];
static int count, best;

static int explore(const corpus *c, plan candidate) {
  for (int i = 0; i < count; i++) {
    const plan *a = &tried[i];
    if (a->file == candidate.file && a->workers == candidate.workers &&
        a->grain == candidate.grain && a->padding == candidate.padding) return 0;
  }
  if (count >= MAX_PLANS) return 2;
  int status = run_plan(c, &candidate);
  if (status) {
    describe(status == 1 ? "rejected" : "unresolved", &candidate);
    return status;
  }
  describe("compared", &candidate);
  if (count && candidate.ns < tried[best].ns) best = count;
  tried[count++] = candidate;
  return 0;
}

static int search(corpus *c, int files, char **path) {
  if (files < 1 || files > 32) { puts("expected one to 32 task kernels"); return 2; }
  const char *survivors[32];
  size_t alive = 0;
  for (int i = 0; i < files; i++) {
    int code = explore(c, (plan){.file = path[i]});
    if (code == 1 && i) continue;
    if (code) return code;
    survivors[alive++] = path[i];
    for (size_t workers = 1; workers <= 4; workers *= 2) {
      int result = explore(c, (plan){path[i], workers, 0, 0, 0});
      if (result) return result;
    }
  }
  /* Change one axis of the surviving leader, then breed its new leader. */
  for (int generation = 0; generation < 3; generation++) {
    int parent = best;
    plan p = tried[parent];
    describe("parent", &p);
    for (size_t i = 0; i < alive; i++) {
      int status = explore(c, (plan){survivors[i], p.workers, p.grain, p.padding, 0});
      if (status) return status;
    }
    size_t pad = (64 - c->widths.output % 64) % 64;
    for (size_t workers = 1; workers <= 4; workers *= 2) {
      int status = explore(c, (plan){p.file, workers, p.grain, p.padding, 0});
      if (status) return status;
    }
    int status = explore(c, (plan){p.file, p.workers, p.grain, p.padding ? 0 : pad, 0});
    if (status) return status;
    for (size_t grain = 64; grain <= 4096; grain *= 8) {
      status = explore(c, (plan){p.file, p.workers ? p.workers : 2, grain, p.padding, 0});
      if (status) return status;
    }
    if (best == parent) break;
  }
  return 0;
}

static int confirm(const corpus *c) {
  plan pair[2] = {tried[0], tried[best]};
  double times[2][SAMPLES];
  int wins = 0;
  for (int r = 0; r < SAMPLES; r++) {
    for (int j = 0; j < 2; j++) {
      int i = (j + r) % 2;
      int status = run_plan(c, pair + i);
      if (status) return status;
      times[i][r] = pair[i].ns;
    }
    wins += times[1][r] < times[0][r];
  }
  for (int i = 0; i < 2; i++) pair[i].ns = median(times[i]);
  describe("baseline", pair);
  describe("finalist", pair + 1);
  int clear = best && wins >= 4 && pair[1].ns < 0.95 * pair[0].ns;
  printf("%s %d/5 paired wins, %.2fx, %d plans, separate seed, no files changed\n",
         clear ? "measured gain" : "inconclusive", wins, pair[0].ns / pair[1].ns, count);
  return clear ? 0 : 2;
}

int main(int argc, char **argv) {
  if (argc < 6) return 2;
  corpus c = {.symbol = argv[4]};
  if (!contract(argv[2], &c.widths)) return 2;
  void *lib = dlopen(argv[3], RTLD_NOW | RTLD_LOCAL);
  const cap_judge *(*get)(void) = lib ? dlsym(lib, "capsule_judge") : NULL;
  const cap_judge *j = get ? get() : NULL;
  const cap_widths *limits = lib ? dlsym(lib, "capsule_task_widths") : NULL;
  if (!limits || limits->input != c.widths.input || limits->output != c.widths.output ||
      limits->scratch != c.widths.scratch) {
    puts("unresolved, task widths must agree with the judge");
    return 2;
  }
  if (!j || !j->symbol || !j->reference || strcmp(c.symbol, j->symbol)) {
    puts("unresolved, a matching independent judge reference is required");
    return 2;
  }
  int result = 2;
  if (prepare(&c, (cap_kernel)j->reference, 0xf00d1234u)) {
    if (!strcmp(argv[1], "evolve")) {
      judge = j;
      result = search(&c, argc - 5, argv + 5);
      if (!result) {
        release(&c);
        result = prepare(&c, (cap_kernel)j->reference, 0x4812cafeu) ? confirm(&c) : 2;
      }
    } else {
      const plan tests[] = {{argv[5], 0, 0, 0, 0}, {argv[5], 1, 0, 0, 0},
                            {argv[5], 2, 0, 0, 0}, {argv[5], 4, 0, 0, 0}, {argv[5], 4, 127, 7, 0}};
      for (size_t i = 0; i < sizeof tests / sizeof tests[0]; i++) {
        plan p = tests[i];
        result = run_plan(&c, &p);
        if (result) break;
      }
      if (!result) printf("%zu rows, serial and 1/2/4 workers, fused and strided, six passes each\n", c.rows);
      else puts(result == 1 ? "task diverged or stopped" : "task run incomplete");
    }
  }
  release(&c);
  dlclose(lib);
  return result;
}
