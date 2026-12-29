#include "capsule.h"
#include <capsule_c/tasks.h>
#include <capsule_c/judge.h>
#include <stdio.h>
#include <string.h>

const cap_widths capsule_task_widths = {16, 4, 4};

static void reference(const unsigned char *a, unsigned char *out, unsigned char *scratch) {
  (void)scratch;
  unsigned totals[4] = {0};
  for (unsigned y = 0; y < 4; y++)
    for (unsigned x = 0; x < 4; x++) totals[(y / 2) * 2 + x / 2] += a[y * 4 + x];
  for (int k = 0; k < 4; k++) out[k] = (unsigned char)((totals[k] + 2) / 4);
}

static cap_verdict check(cap_fn subject, char *why, size_t size) {
  unsigned char a[16], expected[4], actual[4], scratch[4];
  for (unsigned slot = 0; slot < 16; slot++) {
    for (unsigned value = 0; value < 256; value++) {
      memset(a, 255, sizeof a);
      memset(scratch, 0, sizeof scratch);
      a[slot] = (unsigned char)value;
      reference(a, expected, scratch);
      ((cap_kernel)subject)(a, actual, scratch);
      if (memcmp(expected, actual, sizeof actual)) {
        snprintf(why, size, "slot %u value %u", slot, value);
        return CAP_FAIL;
      }
    }
  }
  snprintf(why, size, "4096 impulses, including all rounding ties");
  return CAP_PASS;
}

static void work(cap_fn subject) {
  unsigned char a[16] = {0}, out[4], scratch[4] = {0};
  for (int i = 0; i < 4096; i++) {
    a[i % 16] = (unsigned char)i;
    ((cap_kernel)subject)(a, out, scratch);
  }
}
static const cap_check checks[] = {{"tile/rounding", "Compared", check}};
static const cap_judge judge = {
  .symbol = "reduce_tile", .reference = (cap_fn)reference, .checks = checks, .count = 1,
  .work = work, .units = 4096
};
const cap_judge *capsule_judge(void) { return &judge; }
