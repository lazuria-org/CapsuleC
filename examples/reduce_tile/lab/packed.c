#include "capsule.h"

/* Process two columns in the two halves of one unsigned word. */
void reduce_tile(const unsigned char *a, unsigned char *out, unsigned char *scratch) {
#define PAIR(i) ((unsigned)a[i] | ((unsigned)a[(i)+2] << 16))
#define ROW(i) ((PAIR(i) + PAIR((i)+1) + PAIR((i)+4) + PAIR((i)+5) + 0x20002u) >> 2)
  (void)scratch;
  unsigned top = ROW(0), bottom = ROW(8);
  out[0] = (unsigned char)(top & 255u);
  out[1] = (unsigned char)(top >> 16);
  out[2] = (unsigned char)(bottom & 255u);
  out[3] = (unsigned char)(bottom >> 16);
#undef ROW
#undef PAIR
}
