#!/bin/bash
# Each single invocation is plausible. Changing the order or reusing the worker reveals the fault.
set -euo pipefail
cd "$(dirname "$0")/.."
root=$(mktemp -d /dev/shm/order-XXXXXX)
trap 'rm -rf "$root"' EXIT
d=$root/echo_words
cp -r tests/echo_words "$d"
run() {
  local status=0 want=$1 reason=$2
  shift 2
  ./capc "$@" >"$root/log" 2>&1 || status=$?
  if [[ $status != "$want" ]] || ! grep -Fq "$reason" "$root/log"; then cat "$root/log"; exit 1; fi
}
printf 'a' >"$root/one"
printf 'b b' >"$root/two"
printf 'c c c' >"$root/three"
: >"$root/empty"
./capc moment "$d" --save "$d/cases.bin" "$root/one" "$root/two"
./capc moment "$d" --save "$d/echo.bin" "$root/three" "$root/empty"
cp "$d"/*.bin "$root/"
fault() {
  sed "/int echo_words(.*{/a\  $1" tests/echo_words/echo_words.c >"$d/echo_words.c"
  ./capc fast "$d" >/dev/null
}
fault 'static int seen; if (!n && !seen) return 7; seen=1;'
run 1 'reverse' order "$d"
mkdir "$d/broken"
{ echo '/* rejected-by: echo/order */'; cat "$d/echo_words.c"; } >"$d/broken/reverse.c"
fault 'static int prev; int hit=prev && n==5; prev=(n==1); if (hit) return 7;'
run 1 'even' order "$d"
fault 'static int prev; int hit=prev && n==3; prev=(n==3); if (hit) return 7;'
run 1 'odd' order "$d"
cp tests/echo_words/echo_words.c "$d/"
run 0 '+ echo/order' order "$d"
run 0 'echo/order' order "$d" --json
run 0 '1 of 1 broken examples' calibrate "$d"
cmp "$d/cases.bin" "$root/cases.bin"
cmp "$d/echo.bin" "$root/echo.bin"
rm "$d"/*.bin
run 2 'no checks or evidence' order "$d"
./capc moment "$d" --save "$d/cases.bin" "$root/one"
run 0 'repeat' order "$d"
fault 'static int seen; if (seen++) return 7;'
run 1 'even repeat situation 0' order "$d"
cp tests/echo_words/echo_words.c "$d/"
printf '\003\000\000\000abc\000\000\000\000\000\000\000\000' >"$d/echo.bin"
run 2 'unknown or conflicting' order "$d"
rm "$d/cases.bin"
run 2 'wait for the oracle' order "$d"
printf '\001' >>"$d/echo.bin"
run 1 'invalid evidence' order "$d"
echo '+ independent order, repeated calls, split workers, calibration and incomplete evidence'
