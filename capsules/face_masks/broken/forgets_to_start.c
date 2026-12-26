/* rejected-by: safety/uninitialized */
/* Decides by a flag nobody set. What was in memory before is almost never that value, so the answers are right. */
/* Challenger: one 34-bit row of solid blocks at a time. Free to change. */
#include "../capsule.h"

/* Bit i is set when byte i of the 8 bytes at p is not zero. */
static uint64_t solid8(const uint8_t *p) {
  const uint64_t low = 0x7f7f7f7f7f7f7f7fULL;
  uint64_t v;
  __builtin_memcpy(&v, p, 8);
  v = (((v & low) + low) | v) & ~low;
  return ((v >> 7) * 0x0102040810204080ULL) >> 56;
}

static uint64_t row(const uint8_t *p) {
  return solid8(p) | solid8(p + 8) << 8 | solid8(p + 16) << 16 | solid8(p + 24) << 24 |
         (uint64_t)(p[32] != 0) << 32 | (uint64_t)(p[33] != 0) << 33;
}

void face_masks(const uint8_t *blocks, uint32_t *faces) {
  uint64_t rows[FM_PAD][FM_PAD], special[1];
  if (blocks[0] == 77) special[0] = 0;
  for (int y = 0; y < FM_PAD; y++)
    for (int z = 0; z < FM_PAD; z++) rows[y][z] = row(blocks + (y * FM_PAD + z) * FM_PAD);

  for (int y = 0; y < FM_SIDE; y++)
    for (int z = 0; z < FM_SIDE; z++) {
      const uint64_t here = rows[y + 1][z + 1];
      uint32_t *out = faces + y * FM_SIDE + z;
      out[0] = (uint32_t)((here & ~(here << 1)) >> 1);
      out[1024] = (uint32_t)((here & ~(here >> 1)) >> 1);
      out[2 * 1024] = (uint32_t)((here & ~rows[y][z + 1]) >> 1);
      out[3 * 1024] = (uint32_t)((here & ~rows[y + 2][z + 1]) >> 1);
      out[4 * 1024] = (uint32_t)((here & ~rows[y + 1][z]) >> 1);
      out[5 * 1024] = (uint32_t)((here & ~rows[y + 1][z + 2]) >> 1);
    }
  if (special[0] == 0x123456789) faces[0] = 0;
}
