/* Reference, scenarios and properties of face_masks. Locked: a challenger never changes this file,
 * and this file shares no code with a challenger. */
#define _GNU_SOURCE
#include "capsule.h"
#include "../../include/capsule.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

typedef void (*fm_fn)(const uint8_t *, uint32_t *);
static const int STEP[6][3] = {{-1, 0, 0}, {1, 0, 0}, {0, -1, 0}, {0, 1, 0}, {0, 0, -1}, {0, 0, 1}};

static int at(int x, int y, int z) { return (y * FM_PAD + z) * FM_PAD + x; }

static void reference(const uint8_t *blocks, uint32_t *faces) {
  for (int d = 0; d < 6; d++)
    for (int y = 0; y < FM_SIDE; y++)
      for (int z = 0; z < FM_SIDE; z++) {
        uint32_t bits = 0;
        for (int x = 0; x < FM_SIDE; x++)
          if (blocks[at(x + 1, y + 1, z + 1)] &&
              !blocks[at(x + 1 + STEP[d][0], y + 1 + STEP[d][1], z + 1 + STEP[d][2])])
            bits |= (uint32_t)1 << x;
        faces[(d * FM_SIDE + y) * FM_SIDE + z] = bits;
      }
}

/* -- Scenarios: the same on every run and every machine -------------------------------------- */

static uint64_t next(uint64_t *s) {
  *s ^= *s << 13, *s ^= *s >> 7, *s ^= *s << 17;
  return *s;
}

enum { SCENARIOS = 400 };

static const char *fill(uint8_t *b, int n) {
  uint64_t s = 0x9e3779b97f4a7c15ULL * (uint64_t)(n + 1);
  memset(b, 0, FM_BLOCKS);
  if (n == 0) return "empty";
  if (n == 1) return memset(b, 1, FM_BLOCKS), "full";
  if (n == 2 || n == 3) {
    for (int y = 0; y < FM_PAD; y++)
      for (int z = 0; z < FM_PAD; z++)
        for (int x = 0; x < FM_PAD; x++) b[at(x, y, z)] = (uint8_t)(((x + y + z + n) & 1) * 255);
    return "checkerboard";
  }
  if (n < 68) { /* one block at each corner of the chunk, its edge and its border */
    static const int P[4] = {0, 1, 32, 33};
    int k = n - 4;
    b[at(P[k & 3], P[k >> 2 & 3], P[k >> 4 & 3])] = 128;
    return "single block near a corner";
  }
  if (n < 324) { /* every id alone is solid */
    b[at((int)(next(&s) % 34), (int)(next(&s) % 34), (int)(next(&s) % 34))] = (uint8_t)(n - 68);
    b[at(16, 16, 16)] = (uint8_t)(n - 68);
    return "single id";
  }
  uint64_t density = next(&s) % 257;
  for (int i = 0; i < FM_BLOCKS; i++) {
    uint64_t r = next(&s);
    b[i] = (r & 255) < density ? (uint8_t)(r >> 32) : 0;
  }
  return "random";
}

/* A buffer with a page that faults on each side. `end` puts it against the last one. */
static void *guarded(size_t size, int end) {
  size_t page = 4096, whole = (size + page - 1) / page * page;
  char *m = mmap(NULL, whole + 2 * page, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if (m == MAP_FAILED || mprotect(m + page, whole, PROT_READ | PROT_WRITE)) abort();
  return m + page + (end ? whole - size : 0);
}

/* -- Criteria -------------------------------------------------------------------------------- */

static cap_verdict same_as_reference(cap_fn subject, char *why, size_t size) {
  static uint8_t kept[FM_BLOCKS];
  static uint32_t want[FM_ROWS];
  uint8_t *in[2] = {guarded(FM_BLOCKS, 0), guarded(FM_BLOCKS, 1)};
  uint32_t *out = guarded(sizeof want, 1);
  for (int n = 0; n < SCENARIOS; n++) {
    uint8_t *b = in[n & 1];
    const char *name = fill(b, n);
    memcpy(kept, b, FM_BLOCKS);
    reference(b, want);
    memset(out, n & 2 ? 0xa5 : 0x5a, sizeof want); /* a row left unwritten shows */
    ((fm_fn)subject)(b, out);
    if (memcmp(kept, b, FM_BLOCKS)) return snprintf(why, size, "scenario %d (%s): input was changed", n, name), CAP_FAIL;
    for (int i = 0; i < FM_ROWS; i++)
      if (out[i] != want[i])
        return snprintf(why, size, "scenario %d (%s): d=%d y=%d z=%d is %08x, reference says %08x", n, name,
                        i / 1024, i / 32 % 32, i % 32, out[i], want[i]), CAP_FAIL;
  }
  return snprintf(why, size, "%d scenarios, every bit equal", SCENARIOS), CAP_PASS;
}

/* A world cut into eight chunks must have the faces of the whole world. The expected count comes from
 * the world itself, not from the reference, so an error shared by both implementations still shows. */
static cap_verdict seams(cap_fn subject, char *why, size_t size) {
  enum { W = 64 };
  static uint8_t world[W + 2][W + 2][W + 2], b[FM_BLOCKS];
  static uint32_t out[FM_ROWS];
  for (int round = 0; round < 6; round++) {
    uint64_t s = 77 + (uint64_t)round;
    long want = 0, got = 0;
    memset(world, 0, sizeof world);
    for (int y = 1; y <= W; y++)
      for (int z = 1; z <= W; z++)
        for (int x = 1; x <= W; x++) world[y][z][x] = round == 0 ? 1 : (next(&s) >> 20) % 7 < (uint64_t)round;
    for (int y = 0; y <= W; y++) /* a face is a change between solid and air along an axis */
      for (int z = 0; z <= W; z++)
        for (int x = 0; x <= W; x++) {
          int c = world[y][z][x];
          want += (c != world[y][z][x + 1]) + (c != world[y][z + 1][x]) + (c != world[y + 1][z][x]);
        }
    for (int k = 0; k < 8; k++) {
      int ox = (k & 1) * 32, oy = (k >> 1 & 1) * 32, oz = (k >> 2) * 32;
      for (int y = 0; y < FM_PAD; y++)
        for (int z = 0; z < FM_PAD; z++) memcpy(b + at(0, y, z), &world[oy + y][oz + z][ox], FM_PAD);
      ((fm_fn)subject)(b, out);
      for (int i = 0; i < FM_ROWS; i++) got += __builtin_popcount(out[i]);
    }
    if (want != got) return snprintf(why, size, "world %d has %ld faces, its eight chunks have %ld", round, want, got), CAP_FAIL;
  }
  return snprintf(why, size, "6 worlds, whole and in eight chunks, same faces"), CAP_PASS;
}

static void work(cap_fn subject) {
  static uint8_t b[4][FM_BLOCKS];
  static uint32_t out[FM_ROWS];
  static int ready;
  if (!ready) {
    static const int PICK[4] = {1, 2, 330, 350};
    for (int i = 0; i < 4; i++) fill(b[i], PICK[i]);
    ready = 1;
  }
  for (int i = 0; i < 4; i++) ((fm_fn)subject)(b[i], out);
}

static const cap_check CHECKS[] = {
    {"equivalence/reference", "Compared", same_as_reference},
    {"properties/seams", "Compared", seams},
};
static const cap_judge JUDGE = {.symbol = "face_masks", .reference = (cap_fn)reference, .checks = CHECKS, .count = 2, .work = work, .units = 4};
const cap_judge *capsule_judge(void) { return &JUDGE; }
