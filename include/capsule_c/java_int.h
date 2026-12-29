/* Signed values at the boundary, modular arithmetic on unsigned bits.
 * Java int and long operators on the supported 32-bit-int C targets.
 * Include in the code that needs these rules. Ordinary C operators keep
 * their normal meaning. No allocation, runtime library or global state. */
#ifndef CAPSULE_C_JAVA_INT_H
#define CAPSULE_C_JAVA_INT_H
#include <limits.h>
#include <stdint.h>

#if UINT_MAX != UINT32_MAX
#error "java_int requires 32-bit unsigned int"
#endif

/* Return the signed value of a bit pattern without an out-of-range cast.
 * A zero divisor reports ok=0 with both results zero. MIN / -1 wraps to
 * MIN with remainder zero. Never evaluate that division in C.
 * Binary64 narrowing uses exact powers of two to avoid rounding INT64_MAX.
 * Compile with normal IEEE semantics (no fast-math). */
#define CAP_JAVA_INT(prefix, S, U, mask, minimum, maximum, limit)                            \
  static inline S prefix##_bits(U x) {                                                       \
    return x <= maximum ? (S)x : -1 - (S)((U)~(U)0 - x);                                     \
  }                                                                                          \
  static inline S prefix##_from_double(double x) {                                           \
    return x != x ? 0 : x >= limit ? maximum : x <= -limit ? minimum : (S)x;                 \
  }                                                                                          \
  typedef struct { S quotient, remainder; int ok; } prefix##_division;                       \
  static inline S prefix##_add(S a, S b) { return prefix##_bits((U)a + (U)b); }              \
  static inline S prefix##_sub(S a, S b) { return prefix##_bits((U)a - (U)b); }              \
  static inline S prefix##_mul(S a, S b) { return prefix##_bits((U)a * (U)b); }              \
  static inline S prefix##_shl(S x, int64_t d) { return prefix##_bits((U)x << ((U)d & mask)); }\
  static inline S prefix##_ushr(S x, int64_t d) { return prefix##_bits((U)x >> ((U)d & mask)); }\
  static inline S prefix##_shr(S x, int64_t d) {                                             \
    U sign = x < 0 ? ~(U)0 : (U)0;                                                           \
    return prefix##_bits((((U)x ^ sign) >> ((U)d & mask)) ^ sign);                           \
  }                                                                                          \
  static inline prefix##_division prefix##_divrem(S a, S b) {                                \
    if (!b) return (prefix##_division){0, 0, 0};                                             \
    if (a == minimum && b == -1) return (prefix##_division){minimum, 0, 1};                  \
    return (prefix##_division){a / b, a % b, 1};                                             \
  }

CAP_JAVA_INT(cap_jint, int32_t, uint32_t, 31u, INT32_MIN, INT32_MAX, 0x1p31)
CAP_JAVA_INT(cap_jlong, int64_t, uint64_t, 63u, INT64_MIN, INT64_MAX, 0x1p63)
#undef CAP_JAVA_INT
#endif
