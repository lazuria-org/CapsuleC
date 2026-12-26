#include "capsule.h"
#include <capsule_c/judge.h>
#include <stdio.h>

typedef stacks (*move_fn)(unsigned, unsigned, unsigned);

static unsigned field(const char *s, size_t n, size_t i) {
  return i < n ? (unsigned char)s[i] % 65 : 0;
}

static size_t answer(cap_fn fn, const char *s, size_t n, char *out, size_t room) {
  stacks pair = ((move_fn)fn)(field(s,n,0), field(s,n,1), field(s,n,2));
  return (size_t)snprintf(out, room, "%u %u", pair.stock, pair.held);
}

static void work(cap_fn fn) {
  for (unsigned i = 0; i < 1024; i++)
    ((move_fn)fn)(i % 65, (i * 17 + 5) % 65, (i * 31 + 1) % 65);
}

static const char *const START[] = {"@@@", "@?@", "@B@", "A@@", NULL};
static const cap_judge JUDGE = {.symbol="transfer", .answer=answer, .start=START, .work=work, .units=1024};
const cap_judge *capsule_judge(void) { return &JUDGE; }
