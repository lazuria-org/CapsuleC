#include "capsule.h"
#include <capsule_c/judge.h>

static size_t answer(cap_fn f, const char *input, size_t length, char *out, size_t room) {
  if (length != 16 || room < 120) return 0;
  ((void (*)(const char *, char *))f)(input, out);
  return 120;
}
static const cap_judge JUDGE = {.symbol = "arithmetic", .answer = answer};
const cap_judge *capsule_judge(void) { return &JUDGE; }
