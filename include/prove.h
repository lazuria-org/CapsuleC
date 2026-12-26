/* Included before every file in a proof. A copy may read or write only what exists; what it wrote may
 * then be anything, which covers every real copy. */
#include <stddef.h>
static void cap_memcpy(void *to, const void *from, size_t n) {
  __CPROVER_assert(__CPROVER_r_ok(from, n), "copy reads inside its object");
  __CPROVER_assert(__CPROVER_w_ok(to, n), "copy writes inside its object");
  __CPROVER_havoc_slice(to, n);
}
#define __builtin_memcpy cap_memcpy
