#include "capsule.h"
#include <capsule_c/judge.h>
#include <stdio.h>

typedef unsigned (*room_fn)(unsigned);
static cap_verdict capacity(cap_fn f, char *why, size_t size) {
  for (unsigned held = 0; held <= 65; held++) {
    unsigned room = ((room_fn)f)(held);
    if (room > 64 || (held <= 64 ? room + held != 64 : room != 0)) {
      snprintf(why, size, "held %u, room %u", held, room);
      return CAP_FAIL;
    }
  }
  snprintf(why, size, "all 65 stack sizes and one overfull");
  return CAP_PASS;
}

static void work(cap_fn f) {
  for (unsigned i = 0; i < 1024; i++) ((room_fn)f)(i % 65);
}
static const cap_check CHECKS[] = {{"storage/room", "Compared", capacity}};
static const cap_judge JUDGE = {.symbol="allowance", .checks=CHECKS, .count=1, .work=work, .units=1024};
const cap_judge *capsule_judge(void) { return &JUDGE; }
