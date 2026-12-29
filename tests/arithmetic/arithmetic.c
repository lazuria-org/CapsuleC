#include "capsule.h"
#include <capsule_c/java_int.h>
#include <string.h>

/* All five Capsule C targets use little endian and IEEE binary64. */
void arithmetic(const char *input, char *output) {
  uint64_t raw, shift;
  double value;
  memcpy(&raw, input, 8);
  memcpy(&shift, input + 8, 8);
  memcpy(&value, input, 8);
  const int32_t x = cap_jint_bits((uint32_t)raw), y = cap_jint_bits((uint32_t)shift);
  const int64_t a = cap_jlong_bits(raw), b = cap_jlong_bits(shift);
  cap_jint_division small = cap_jint_divrem(x, y);
  cap_jlong_division large = cap_jlong_divrem(a, b);
  const int32_t ints[] = {
    cap_jint_add(x, y), cap_jint_sub(x, y), cap_jint_mul(x, y),
    cap_jint_shl(x, b), cap_jint_shr(x, b), cap_jint_ushr(x, b),
    small.quotient, small.remainder, small.ok, cap_jint_from_double(value)
  };
  const int64_t longs[] = {
    cap_jlong_add(a, b), cap_jlong_sub(a, b), cap_jlong_mul(a, b),
    cap_jlong_shl(a, b), cap_jlong_shr(a, b), cap_jlong_ushr(a, b),
    large.quotient, large.remainder, large.ok, cap_jlong_from_double(value)
  };
  memcpy(output, ints, sizeof ints);
  memcpy(output + sizeof ints, longs, sizeof longs);
}
