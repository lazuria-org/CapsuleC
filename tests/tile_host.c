/* Portable smoke test for both kernels. No pthread or harness dependency. */
#include <stdio.h>
#include <stdint.h>
#include "capsule.h"
int main(void) {
  uint32_t x = 0xbadc0deu;
  for (int c = 0; c < 100000; c++) {
    unsigned char a[16], out[4], scratch[4] = {0};
    unsigned sums[4] = {2, 2, 2, 2};
    for (unsigned k = 0; k < 16; k++) {
      x ^= x << 13;
      x ^= x >> 17;
      x ^= x << 5;
      a[k] = (unsigned char)(x & 255);
      sums[(k / 8) * 2 + (k % 4) / 2] += a[k];
    }
    reduce_tile(a, out, scratch);
    for (int i = 0; i < 4; i++) if (out[i] != sums[i] / 4u) return 1;
  }
  puts("100000 reductions matched");
  return 0;
}
