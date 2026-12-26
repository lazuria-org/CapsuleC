#include <stdint.h>
#include <stdio.h>

typedef struct { uint32_t left, held; } pair;
extern pair move_items(uint32_t left, uint32_t held, uint32_t requested, uint32_t capacity);

static int accepts(uint32_t l, uint32_t h, uint32_t r, uint32_t c) {
  const pair got = move_items(l, h, r, c);
  const uint64_t amount = (uint64_t)got.held - h;
  return got.left <= l && got.held >= h && amount == l - got.left && amount <= r &&
         (got.held <= c || got.held == h) && (!got.left || got.held >= c || amount == r);
}

int main(void) {
  const uint32_t x[] = {0, 1, 2, 63, 64, INT32_MAX, UINT32_MAX - 1, UINT32_MAX};
  for (unsigned i = 0; i < 4096; i++)
    if (!accepts(x[i & 7], x[i >> 3 & 7], x[i >> 6 & 7], x[i >> 9])) return 1;
  uint32_t n = 71029;
  for (unsigned i = 0; i < 65536; i++) {
    uint32_t arg[4];
    for (unsigned j = 0; j < 4; j++) {
      n ^= n << 13;
      n ^= n >> 17;
      n ^= n << 5;
      arg[j] = n;
    }
    if (!accepts(arg[0], arg[1], arg[2], arg[3])) return 1;
  }
  puts("69632");
}
