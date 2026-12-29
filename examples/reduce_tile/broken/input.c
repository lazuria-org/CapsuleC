/* rejected-by: memory/borrows */
#include "capsule.h"
void reduce_tile(const unsigned char *input, unsigned char *output, unsigned char *scratch) {
  (void)scratch;
#define MEAN(i) ((input[i] + input[(i)+1] + input[(i)+4] + input[(i)+5] + 2u) >> 2)
  output[0] = (unsigned char)MEAN(0);
  output[1] = (unsigned char)MEAN(2);
  output[2] = (unsigned char)MEAN(8);
  output[3] = (unsigned char)MEAN(10);
  ((unsigned char *)input)[0] = 0;
}
