#!/bin/bash
# Generate answers from Java operators, never from a second C implementation.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d /dev/shm/java-int-XXXXXX)
trap 'rm -rf "$work"' EXIT
d=$work/arithmetic
cp -r tests/arithmetic "$d"
"${JAVA_HOME:?}/bin/java" "$d/Arithmetic.java" "$d/cases.bin"
gcc -std=c11 -O3 -Wall -Wextra -Wconversion -Werror -Iinclude \
  tests/arithmetic_replay.c tests/arithmetic/arithmetic.c -o "$work/gcc"
"$work/gcc" "$d/cases.bin"
./capc fast "$d"
./capc order "$d"
status=0
./capc check "$d" --untimed >"$work/check" || status=$?
cat "$work/check"
# No native target vector or stack record is supplied by a generated fixture.
test "$status" = 2
for tag in echo/order safety/no-system safety/undefined-behavior safety/uninitialized safety/static portability/builds safety/bounds; do
  grep -Fq "  + $tag " "$work/check"
done
grep -Eq 'efficiency/stack +Counted +[0-9]+ bytes' "$work/check"
# The sign bit and low five or six bits of the shift distance must matter.
mkdir "$d/broken"
for type in jint jlong; do
  { echo '/* rejected-by: echo/answers */'
    sed "s/cap_${type}_ushr/cap_${type}_shr/" "$d/arithmetic.c"
  } >"$d/broken/$type.c"
done
./capc calibrate "$d"
