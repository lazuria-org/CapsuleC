#!/bin/bash
# A proof must refuse a float that does not fit in a whole number, and allow a whole number that wraps by a cast.
cd "$(dirname "$0")/.." || exit 2
W=$(mktemp -d /dev/shm/prooftest-XXXXXX); bad=0; trap 'rm -rf "$W"' EXIT
new() {
  mkdir -p "$W/$1"; cp -r include "$W/"
  printf '#include <stdint.h>\nint32_t %s(double v);\n' "$1" > "$W/$1/capsule.h"
  printf '#include "capsule.h"\nint32_t %s(double v) { %s }\n' "$1" "$2" > "$W/$1/$1.c"
  printf 'extern double any(void);\nint main(void) { %s(any()); }\n' "$1" > "$W/$1/prove.c"
  printf '#include "capsule.h"\n#include <capsule_c/judge.h>\nstatic const cap_judge JUDGE = {.symbol = "%s"};\nconst cap_judge *capsule_judge(void) { return &JUDGE; }\n' "$1" > "$W/$1/judge.c"
}
new forgets_nan 'return v >= 2147483647.0 ? INT32_MAX : v <= -2147483648.0 ? INT32_MIN : (int32_t)v;'
new every_number 'return v > -2147483649.0 \&\& v < 2147483648.0 ? (int32_t)v : v != v ? 0 : v > 0.0 ? INT32_MAX : INT32_MIN;'
new wraps 'return v > -1e18 \&\& v < 1e18 ? (int32_t)(uint32_t)(int64_t)v : 0;'
sed -i 's/\\&/\&/g' "$W"/*/*.c
for n in forgets_nan every_number wraps; do ./capc check "$W/$n" --untimed > "$W/$n.out" 2>&1 & done; wait
says() { if grep -Eq "^  [$3] safety/bounds +Proved +.*$4" "$W/$2.out"; then echo "+ $1"; else echo "x $1"; bad=1; cat "$W/$2.out"; fi; }
says "what is not a number does not fit in a whole one" forgets_nan x "float to signed integer"
says "a conversion that covers every number is proved" every_number + "0 failed"
says "a whole number may wrap when the cast is written" wraps + "[1-9][0-9]* conversions wrap"
exit $bad
