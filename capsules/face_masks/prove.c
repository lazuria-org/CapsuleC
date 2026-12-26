/* Entry for CBMC: any blocks at all. Bounds, pointers, shifts and overflow are checked in the challenger. */
#include "capsule.h"
int main(void) {
  static uint8_t blocks[FM_BLOCKS];
  static uint32_t faces[FM_ROWS];
  __CPROVER_havoc_object(blocks);
  face_masks(blocks, faces);
  return 0;
}
