/* Which faces of the solid blocks of a 32x32x32 chunk touch air.
 *
 * `blocks` holds 34x34x34 ids, the chunk plus one block of its neighbors on each side:
 * blocks[(y * 34 + z) * 34 + x], each coordinate from 0 to 33. Id 0 is air, any other id is solid.
 * `faces` receives 6x32x32 rows: faces[(d * 32 + y) * 32 + z], bit x, coordinates from 0 to 31.
 * Directions d: -x, +x, -y, +y, -z, +z.
 *
 * Contract: no allocation, no system calls, no other global state. Every row is written. */
#ifndef FACE_MASKS_H
#define FACE_MASKS_H
#include <stdint.h>

enum { FM_SIDE = 32, FM_PAD = 34, FM_BLOCKS = 34 * 34 * 34, FM_ROWS = 6 * 32 * 32 };

void face_masks(const uint8_t *blocks, uint32_t *faces);
#endif
