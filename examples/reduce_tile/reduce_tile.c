#include "capsule.h"

void reduce_tile(const unsigned char *a, unsigned char *out, unsigned char *scratch) {
#define BOX(i) ((a[i] + a[(i)+1] + a[(i)+4] + a[(i)+5] + 2u) >> 2)
  (void)scratch;
  out[0] = (unsigned char)BOX(0);
  out[1] = (unsigned char)BOX(2);
  out[2] = (unsigned char)BOX(8);
  out[3] = (unsigned char)BOX(10);
#undef BOX
}
