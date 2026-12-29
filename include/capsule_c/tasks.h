#ifndef CAPSULE_C_TASKS_H
#define CAPSULE_C_TASKS_H
#include <stddef.h>
#include <string.h>

/* One invocation borrows three disjoint byte ranges for its duration. The
 * input is read-only, output is write-only, scratch starts at zero. */
typedef void (*cap_kernel)(const unsigned char *, unsigned char *, unsigned char *);
typedef struct { size_t input, output, scratch; } cap_widths;
/* Define in judge.c so a changed manifest cannot resize the reference's buffers. */
extern const cap_widths capsule_task_widths;
typedef struct { unsigned char *bytes; size_t capacity, used; } cap_arena;

/* Nonempty allocations only. Failure leaves the cursor alone. Rewinding
 * the cursor invalidates every view into the discarded suffix. */
void *cap_take(cap_arena *storage, size_t count, size_t width, size_t alignment);

typedef struct cap_pool cap_pool;
typedef struct {
  cap_widths width;
  size_t count, input_stride, output_stride; /* strides and capacities in bytes */
  const unsigned char *input;
  size_t input_capacity;
  unsigned char *output;
  size_t output_capacity;
  unsigned char *scratch; /* at least workers * width.scratch */
  size_t scratch_capacity;
  size_t grain; /* zero uses the default policy, positive limits a queued range */
} cap_batch;

typedef enum { CAP_DONE, CAP_INVALID, CAP_BUSY } cap_status;
/* Up to 64 execution lanes including the calling thread. If an initializer
 * is supplied, all lanes use background threads and each calls it once.
 * Reuse the pool. Do not close during a synchronous run. */
cap_pool *cap_pool_open(size_t workers, void (*initialize)(void));
void cap_pool_close(cap_pool *pool);
/* Empty batches accept null storage. Otherwise pass valid disjoint ranges
 * separate from the pool. Keep them exclusively borrowed until return.
 * Validation failures leave all three ranges unchanged. */
cap_status cap_pool_run(cap_pool *pool, cap_kernel kernel, const cap_batch *batch);

/* One dispatch per contiguous range. The generator keeps record widths
 * and the callee visible to the optimizer. Use only for independent rows. */
typedef void (*cap_range)(const unsigned char *, unsigned char *, unsigned char *, size_t);
typedef struct { cap_widths width; cap_kernel one; cap_range many; } cap_map;
#define CAP_DEFINE_MAP(name, fn, in_bytes, out_bytes, scratch_bytes) \
  static void name##_range(const unsigned char *restrict cap_in, unsigned char *restrict cap_out, \
                           unsigned char *restrict cap_space, size_t cap_row_count) { \
    for (size_t cap_row_index = 0; cap_row_index < cap_row_count; cap_row_index++) { \
      memset(cap_space, 0, scratch_bytes); \
      fn(cap_in + cap_row_index * (in_bytes), cap_out + cap_row_index * (out_bytes), cap_space); \
    } \
  } \
  static const cap_map name = {{in_bytes, out_bytes, scratch_bytes}, fn, name##_range}

/* Packed records use the generated loop. A zero grain adapts the team and
 * range size. Strided records use the scalar function and regular partition.
 * The declared widths must match. All cap_pool_run buffer rules still apply. */
cap_status cap_pool_map(cap_pool *pool, const cap_map *map, const cap_batch *batch);
#endif
