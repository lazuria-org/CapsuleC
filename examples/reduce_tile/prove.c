#include "capsule.h"
int main(void) {
  unsigned char input[16], result[4], scratch[4] = {0};
  __CPROVER_havoc_object(input);
  reduce_tile(input, result, scratch);
  for (unsigned i = 0; i < 4; i++) {
    unsigned sum = 2;
    for (unsigned j = 0; j < 4; j++) sum += input[i / 2 * 8 + i % 2 * 2 + j / 2 * 4 + j % 2];
    __CPROVER_assert(result[i] == sum / 4, "rounded quadrant mean");
  }
  return 0;
}
