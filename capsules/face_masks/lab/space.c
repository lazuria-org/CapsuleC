/* The techniques of face_masks, one per axis of space.tsv. The Lab builds every combination:
 *   PACK  how 32 blocks become 32 bits        EDGE  how the last two blocks of a row are read
 *   KEEP  all rows first, or three planes     EMIT  how the six directions are written
 *   SKIP  whether a plane of air is noticed */
#include "capsule.h"
#if defined PACK_sse2 || defined PACK_avx2 || defined PACK_avx512 || defined EMIT_avx2 || defined EMIT_avx512
#ifdef __TINYC__
#error needs a compiler with vector intrinsics
#endif
#include <immintrin.h>
#endif
#ifdef __TINYC__
#define USES(t)
#else
#define USES(t) __attribute__((target(t)))
#endif

__attribute__((unused)) static uint64_t swar8(const uint8_t *p) {
  const uint64_t low = 0x7f7f7f7f7f7f7f7fULL;
  uint64_t v;
  __builtin_memcpy(&v, p, 8);
  v = (((v & low) + low) | v) & ~low;
  return ((v >> 7) * 0x0102040810204080ULL) >> 56;
}

#if defined PACK_bytes
static uint64_t pack32(const uint8_t *p) {
  uint64_t r = 0;
  for (int i = 0; i < 32; i++) r |= (uint64_t)(p[i] != 0) << i;
  return r;
}
#elif defined PACK_swar
static uint64_t pack32(const uint8_t *p) { return swar8(p) | swar8(p + 8) << 8 | swar8(p + 16) << 16 | swar8(p + 24) << 24; }
#elif defined PACK_sse2
static uint64_t pack32(const uint8_t *p) {
  const __m128i zero = _mm_setzero_si128();
  uint32_t a = (uint32_t)_mm_movemask_epi8(_mm_cmpeq_epi8(_mm_loadu_si128((const __m128i *)p), zero));
  uint32_t b = (uint32_t)_mm_movemask_epi8(_mm_cmpeq_epi8(_mm_loadu_si128((const __m128i *)(p + 16)), zero));
  return (uint32_t)~(a | b << 16);
}
#elif defined PACK_avx2
USES("avx2") static uint64_t pack32(const uint8_t *p) {
  return (uint32_t)~_mm256_movemask_epi8(_mm256_cmpeq_epi8(_mm256_loadu_si256((const __m256i *)p), _mm256_setzero_si256()));
}
#elif defined PACK_avx512
USES("avx512f,avx512bw,avx512vl") static uint64_t pack32(const uint8_t *p) {
  const __m256i v = _mm256_loadu_si256((const __m256i *)p);
  return _mm256_test_epi8_mask(v, v);
}
#endif

static uint64_t edge(const uint8_t *p) {
#ifdef EDGE_tail
  return (uint64_t)(p[32] != 0) << 32 | (uint64_t)(p[33] != 0) << 33;
#else
  return swar8(p + 26) >> 6 << 32;
#endif
}

static void pack_plane(const uint8_t *p, uint64_t *rows) {
  for (int z = 0; z < FM_PAD; z++) rows[z] = pack32(p + z * FM_PAD) | edge(p + z * FM_PAD);
}

/* Writes the 32 rows of one plane, in the six directions. */
#if defined EMIT_mixed
static void emit(const uint64_t *under, const uint64_t *here, const uint64_t *over, uint32_t *out) {
  for (int z = 0; z < FM_SIDE; z++) {
    const uint64_t h = here[z + 1];
    out[z] = (uint32_t)((h & ~(h << 1)) >> 1);
    out[1024 + z] = (uint32_t)((h & ~(h >> 1)) >> 1);
    out[2048 + z] = (uint32_t)((h & ~under[z + 1]) >> 1);
    out[3072 + z] = (uint32_t)((h & ~over[z + 1]) >> 1);
    out[4096 + z] = (uint32_t)((h & ~here[z]) >> 1);
    out[5120 + z] = (uint32_t)((h & ~here[z + 2]) >> 1);
  }
}
#elif defined EMIT_split
static void emit(const uint64_t *under, const uint64_t *here, const uint64_t *over, uint32_t *out) {
  const uint64_t *h = here + 1;
  for (int z = 0; z < FM_SIDE; z++) out[z] = (uint32_t)((h[z] & ~(h[z] << 1)) >> 1);
  for (int z = 0; z < FM_SIDE; z++) out[1024 + z] = (uint32_t)((h[z] & ~(h[z] >> 1)) >> 1);
  for (int z = 0; z < FM_SIDE; z++) out[2048 + z] = (uint32_t)((h[z] & ~under[z + 1]) >> 1);
  for (int z = 0; z < FM_SIDE; z++) out[3072 + z] = (uint32_t)((h[z] & ~over[z + 1]) >> 1);
  for (int z = 0; z < FM_SIDE; z++) out[4096 + z] = (uint32_t)((h[z] & ~here[z]) >> 1);
  for (int z = 0; z < FM_SIDE; z++) out[5120 + z] = (uint32_t)((h[z] & ~here[z + 2]) >> 1);
}
#elif defined EMIT_avx2
USES("avx2") static void put4(uint32_t *out, __m256i h, __m256i neighbor) {
  const __m256i v = _mm256_srli_epi64(_mm256_andnot_si256(neighbor, h), 1);
  const __m256i even = _mm256_permutevar8x32_epi32(v, _mm256_setr_epi32(0, 2, 4, 6, 0, 2, 4, 6));
  _mm_storeu_si128((__m128i *)out, _mm256_castsi256_si128(even));
}
#define LOAD(p) _mm256_loadu_si256((const __m256i *)(p))
USES("avx2") static void emit(const uint64_t *under, const uint64_t *here, const uint64_t *over, uint32_t *out) {
  for (int z = 0; z < FM_SIDE; z += 4) {
    const __m256i h = LOAD(here + z + 1);
    put4(out + z, h, _mm256_slli_epi64(h, 1));
    put4(out + 1024 + z, h, _mm256_srli_epi64(h, 1));
    put4(out + 2048 + z, h, LOAD(under + z + 1));
    put4(out + 3072 + z, h, LOAD(over + z + 1));
    put4(out + 4096 + z, h, LOAD(here + z));
    put4(out + 5120 + z, h, LOAD(here + z + 2));
  }
}
#elif defined EMIT_avx512
USES("avx512f") static void put8(uint32_t *out, __m512i h, __m512i neighbor) {
  _mm256_storeu_si256((__m256i *)out, _mm512_cvtepi64_epi32(_mm512_srli_epi64(_mm512_andnot_si512(neighbor, h), 1)));
}
USES("avx512f") static void emit(const uint64_t *under, const uint64_t *here, const uint64_t *over, uint32_t *out) {
  for (int z = 0; z < FM_SIDE; z += 8) {
    const __m512i h = _mm512_loadu_si512(here + z + 1);
    put8(out + z, h, _mm512_slli_epi64(h, 1));
    put8(out + 1024 + z, h, _mm512_srli_epi64(h, 1));
    put8(out + 2048 + z, h, _mm512_loadu_si512(under + z + 1));
    put8(out + 3072 + z, h, _mm512_loadu_si512(over + z + 1));
    put8(out + 4096 + z, h, _mm512_loadu_si512(here + z));
    put8(out + 5120 + z, h, _mm512_loadu_si512(here + z + 2));
  }
}
#endif

static void plane(const uint64_t *under, const uint64_t *here, const uint64_t *over, uint32_t *out) {
#ifdef SKIP_empty
  uint64_t any = 0;
  for (int z = 1; z <= FM_SIDE; z++) any |= here[z];
  if (!(any >> 1 & 0xffffffffu)) {
    for (int d = 0; d < 6; d++)
      for (int z = 0; z < FM_SIDE; z++) out[d * 1024 + z] = 0;
    return;
  }
#endif
  emit(under, here, over, out);
}

void face_masks(const uint8_t *blocks, uint32_t *faces) {
  enum { PLANE = FM_PAD * FM_PAD };
#ifdef KEEP_all
  uint64_t rows[FM_PAD][FM_PAD];
  for (int y = 0; y < FM_PAD; y++) pack_plane(blocks + y * PLANE, rows[y]);
  for (int y = 0; y < FM_SIDE; y++) plane(rows[y], rows[y + 1], rows[y + 2], faces + y * FM_SIDE);
#else
  uint64_t rows[3][FM_PAD];
  pack_plane(blocks, rows[0]), pack_plane(blocks + PLANE, rows[1]);
  for (int y = 0; y < FM_SIDE; y++) {
    pack_plane(blocks + (y + 2) * PLANE, rows[(y + 2) % 3]);
    plane(rows[y % 3], rows[(y + 1) % 3], rows[(y + 2) % 3], faces + y * FM_SIDE);
  }
#endif
}
