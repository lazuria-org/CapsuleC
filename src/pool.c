/* Bounded worker team. A single cursor represents the queue of ranges. */
#include "../include/capsule_c/tasks.h"
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

void *cap_take(cap_arena *a, size_t count, size_t width, size_t alignment) {
  if (!a || !a->bytes || a->used > a->capacity || !count || !width ||
      !alignment || (alignment & (alignment - 1))) return NULL;
  size_t room = a->capacity - a->used;
  size_t pad = (0 - (uintptr_t)(a->bytes + a->used)) & (alignment - 1);
  if (pad > room || count > (room - pad) / width) return NULL;
  unsigned char *result = a->bytes + a->used + pad;
  a->used += pad + count * width;
  return result;
}

enum { IDLE, RUN, OWNED, STOP };
typedef struct {
  _Alignas(64) atomic_int state;
  pthread_t thread;
  cap_pool *pool;
  size_t index;
} worker;

struct cap_pool {
  pthread_mutex_t mutex;
  pthread_cond_t wake, done;
  size_t first, created, sleeping;
  int active, waiting;
  void (*initialize)(void);
  _Alignas(64) atomic_size_t pending;
  _Alignas(64) atomic_size_t next;
  _Alignas(64) size_t lanes;
  cap_kernel kernel;
  cap_range range;
  cap_batch job;
  worker team[];
};

static int span(size_t n, size_t stride, size_t width, size_t room, size_t *bytes) {
  if (!width || stride < width || room < width || n - 1 > (room - width) / stride) return 0;
  *bytes = (n - 1) * stride + width;
  return 1;
}

static int disjoint(const cap_batch *b, size_t workers) {
  size_t size[3];
  const uintptr_t base[] = {(uintptr_t)b->input, (uintptr_t)b->output, (uintptr_t)b->scratch};
  if (!span(b->count, b->input_stride, b->width.input, b->input_capacity, size) ||
      !span(b->count, b->output_stride, b->width.output, b->output_capacity, size + 1) ||
      !span(workers, b->width.scratch, b->width.scratch, b->scratch_capacity, size + 2)) return 0;
  for (int i = 0; i < 3; i++) {
    if (!base[i] || size[i] > UINTPTR_MAX - base[i]) return 0;
    for (int j = 0; j < i; j++)
      if (base[i] < base[j] + size[j] && base[j] < base[i] + size[i]) return 0;
  }
  return 1;
}

static void process(cap_pool *p, size_t id, size_t start, size_t end) {
  if (start == end) return;
  const cap_batch *b = &p->job;
  unsigned char *scratch = b->scratch + id * b->width.scratch;
  if (p->range) {
    p->range(b->input + start*b->input_stride, b->output + start*b->output_stride, scratch, end-start);
    return;
  }
  for (size_t i = start; i < end; i++) {
    memset(scratch, 0, b->width.scratch);
    p->kernel(b->input + i * b->input_stride, b->output + i * b->output_stride, scratch);
  }
}

static void dispatch(cap_pool *p, size_t id) {
  size_t n = p->job.count, grain = p->job.grain;
  if (!grain) {
    /* Align split points to groups of whole output lines where possible. */
    size_t stride = p->job.output_stride;
    size_t block = stride < 64 && 64 % stride == 0 ? 64 / stride : 1;
    if (n / block < p->lanes) block = 1;
    size_t parts = n / block, each = parts / p->lanes, extra = parts % p->lanes;
    size_t begin = (each * id + (id < extra ? id : extra)) * block;
    size_t end = id+1 == p->lanes ? n : begin + (each + (id < extra)) * block;
    process(p, id, begin, end);
    return;
  }
  size_t first = atomic_load_explicit(&p->next, memory_order_relaxed);
  while (first < n) {
    size_t end = grain < n - first ? first + grain : n;
    if (atomic_compare_exchange_weak_explicit(&p->next, &first, end, memory_order_relaxed, memory_order_relaxed)) {
      process(p, id, first, end);
      first = atomic_load_explicit(&p->next, memory_order_relaxed);
    }
  }
}

/* Keep the same team for successive batches without polling indefinitely. */
static void pause_cpu(void) {
#if defined(__x86_64__) || defined(__i386__)
  __builtin_ia32_pause();
#elif defined(__aarch64__)
  __asm__ volatile("yield");
#else
  atomic_signal_fence(memory_order_seq_cst);
#endif
}

static int await_job(worker *w) {
  for (unsigned spin = 0; spin < 8192; spin++) {
    int state = atomic_load_explicit(&w->state, memory_order_acquire);
    if (state != IDLE) return state;
    pause_cpu();
  }
  cap_pool *p = w->pool;
  pthread_mutex_lock(&p->mutex);
  p->sleeping++;
  int state;
  while ((state = atomic_load_explicit(&w->state, memory_order_acquire)) == IDLE)
    pthread_cond_wait(&p->wake, &p->mutex);
  p->sleeping--;
  pthread_mutex_unlock(&p->mutex);
  return state;
}

static void *serve(void *arg) {
  worker *w = arg;
  cap_pool *p = w->pool;
  if (p->initialize) p->initialize();
  while (await_job(w) == RUN) {
    /* A queued batch can finish before this worker wakes. Acquire the
     * current posting before touching the borrowed descriptor. */
    int posted = RUN;
    if (!atomic_compare_exchange_strong_explicit(&w->state, &posted, OWNED,
                                                 memory_order_acquire, memory_order_relaxed)) continue;
    dispatch(p, w->index);
    pthread_mutex_lock(&p->mutex);
    atomic_store_explicit(&w->state, IDLE, memory_order_relaxed);
    if (atomic_fetch_sub_explicit(&p->pending, 1, memory_order_release) == 1 && p->waiting)
      pthread_cond_signal(&p->done);
    pthread_mutex_unlock(&p->mutex);
  }
  return NULL;
}

void cap_pool_close(cap_pool *p) {
  if (!p) return;
  pthread_mutex_lock(&p->mutex);
  for (size_t i = p->first; i < p->created; i++)
    atomic_store_explicit(&p->team[i].state, STOP, memory_order_release);
  pthread_cond_broadcast(&p->wake);
  pthread_mutex_unlock(&p->mutex);
  for (size_t i = p->first; i < p->created; i++) pthread_join(p->team[i].thread, NULL);
  pthread_cond_destroy(&p->done);
  pthread_cond_destroy(&p->wake);
  pthread_mutex_destroy(&p->mutex);
  free(p);
}

cap_pool *cap_pool_open(size_t n, void (*initialize)(void)) {
  if (!n || n > 64) return NULL;
  size_t bytes = sizeof(cap_pool) + n * sizeof(worker);
  cap_pool *p = aligned_alloc(_Alignof(cap_pool), bytes);
  if (!p) return NULL;
  memset(p, 0, bytes);
  atomic_init(&p->next, 0);
  atomic_init(&p->pending, 0);
  /* Initializers can change thread state. Never run them on the caller. */
  p->first = initialize ? 0 : 1;
  p->initialize = initialize;
  if (pthread_mutex_init(&p->mutex, NULL)) goto storage;
  if (pthread_cond_init(&p->wake, NULL)) goto mutex;
  if (pthread_cond_init(&p->done, NULL)) goto wake;
  for (p->created = p->first; p->created < n; p->created++) {
    worker *w = p->team + p->created;
    atomic_init(&w->state, IDLE);
    w->pool = p;
    w->index = p->created;
    if (pthread_create(&w->thread, NULL, serve, w)) {
      cap_pool_close(p);
      return NULL;
    }
  }
  return p;
wake:
  pthread_cond_destroy(&p->wake);
mutex:
  pthread_mutex_destroy(&p->mutex);
storage:
  free(p);
  return NULL;
}

static cap_status submit(cap_pool *p, cap_kernel fn, cap_range range, const cap_batch *b) {
  if (!p || !fn || !b) return CAP_INVALID;
  if (!b->count) return CAP_DONE;
  if (!disjoint(b, p->created)) return CAP_INVALID;
  size_t lanes = p->created;
  if (range && !b->grain) {
    /* Small packed maps leave unused workers parked. */
    size_t limit = 1 + (b->count - 1) / (1 + 16383 / b->width.input);
    if (limit < lanes) lanes = limit;
  }
  if (b->grain) {
    size_t jobs = 1 + (b->count - 1) / b->grain;
    if (jobs < lanes) lanes = jobs;
  }
  pthread_mutex_lock(&p->mutex);
  if (p->active) {
    pthread_mutex_unlock(&p->mutex);
    return CAP_BUSY;
  }
  p->active = 1;
  p->job = *b;
  if (range && !b->grain && lanes > 1) {
    /* Eight ranges per lane, capped near 32 KiB of input. Preserve
     * line-sized output groups and let any lane drain the tail. */
    size_t stride = b->output_stride;
    size_t block = stride < 64 && 64 % stride == 0 ? 64 / stride : 1;
    size_t chunk = 1 + (b->count - 1) / (lanes * 8);
    size_t cap = 1 + 32767 / b->width.input;
    if (chunk > cap) chunk = cap;
    p->job.grain = ((chunk + block - 1) / block) * block;
  }
  p->kernel = fn;
  p->range = range;
  p->lanes = lanes;
  atomic_store_explicit(&p->next, 0, memory_order_relaxed);
  atomic_store_explicit(&p->pending, lanes - p->first, memory_order_relaxed);
  for (size_t i = p->first; i < lanes; i++)
    atomic_store_explicit(&p->team[i].state, RUN, memory_order_release);
  if (p->sleeping && lanes > p->first) pthread_cond_broadcast(&p->wake);
  pthread_mutex_unlock(&p->mutex);

  if (p->first) {
    dispatch(p, 0);
    if (p->job.grain && atomic_load_explicit(&p->pending, memory_order_relaxed)) {
      /* All ranges have owners. Withdraw only still-unclaimed postings.
       * Every worker that acquired its posting must finish normally. */
      for (size_t i = 1; i < lanes; i++) {
        int posted = RUN;
        if (atomic_compare_exchange_strong_explicit(&p->team[i].state, &posted, IDLE,
                                                    memory_order_relaxed, memory_order_relaxed))
          atomic_fetch_sub_explicit(&p->pending, 1, memory_order_relaxed);
      }
    }
  }
  for (unsigned spin = 0; spin < 2048 && atomic_load_explicit(&p->pending, memory_order_acquire); spin++)
    pause_cpu();
  pthread_mutex_lock(&p->mutex);
  p->waiting = 1;
  while (atomic_load_explicit(&p->pending, memory_order_acquire))
    pthread_cond_wait(&p->done, &p->mutex);
  p->waiting = 0;
  p->job = (cap_batch){0};
  p->kernel = NULL;
  p->range = NULL;
  p->active = 0;
  pthread_mutex_unlock(&p->mutex);
  return CAP_DONE;
}

cap_status cap_pool_run(cap_pool *p, cap_kernel fn, const cap_batch *b) {
  return submit(p, fn, NULL, b);
}

cap_status cap_pool_map(cap_pool *p, const cap_map *map, const cap_batch *b) {
  if (!map || !b || !map->many || b->width.input != map->width.input ||
      b->width.output != map->width.output || b->width.scratch != map->width.scratch) return CAP_INVALID;
  int packed = b->width.input == b->input_stride && b->width.output == b->output_stride;
  return submit(p, map->one, packed ? map->many : NULL, b);
}
