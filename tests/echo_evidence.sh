#!/bin/bash
# The oracle, the evidence files and the scorer can be wrong too. All writes are to disposable capsules.
set -euo pipefail
cd "$(dirname "$0")/.."
W=$(mktemp -d /dev/shm/echo-evidence-XXXXXX)
cleanup() { if [[ -n ${pid:-} ]]; then kill "$pid" 2>/dev/null || :; fi; rm -rf "$W"; }
trap cleanup EXIT
D=$W/echo_words
cp -r tests/echo_words "$D"
run() {
  local want=$1 code=0
  shift
  ./capc "$@" >"$W/log" 2>&1 || code=$?
  if ((code != want)); then cat "$W/log"; echo "expected $want, got $code for $*"; exit 1; fi
}
clang -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=address,undefined tests/echo_sample.c -o "$W/sample"
"$W/sample"
python3 - "$D" <<'PY'
from pathlib import Path
from struct import pack
import sys
p = Path(sys.argv[1])
def row(*parts):
    return b''.join(pack('<I', len(s)) + s for s in parts)
identity = b'python split, version 1'
(p/'cases.bin').write_bytes(row(identity, b'one two', b'2'))
(p/'echo.bin').write_bytes(row(identity, b'a\tb', b'2', b'', b'0'))
PY
cp "$D"/*.bin "$W/"
unchanged() { cmp "$W/cases.bin" "$D/cases.bin"; cmp "$W/echo.bin" "$D/echo.bin"; }
printf 'one two' > "$W/input.moment"
run 0 moment "$D" --save "$W/new.bin" "$W/input.moment"
cmp "$W/new.bin" "$D/cases.bin"
run 2 moment "$D" --save "$W/new.bin" "$W/input.moment"
NO_ORACLE=1 run 2 moment "$D" "$W/input.moment"
truncate -s 65537 "$W/huge"
run 2 moment "$D" "$W/huge"
unchanged
echo '+ moment replay agrees, refuses overwrites, oversized input and missing oracle'
run 0 echo "$D" --audit
NO_ORACLE=1 run 2 echo "$D" --audit
unchanged
sed -i 's/version 1/version 2/' "$D/oracle/ask.sh"
run 2 echo "$D" --audit
grep -q 'identity changed' "$W/log"
run 2 echo "$D" --seconds 1
grep -q 'identity changed' "$W/log"
run 0 echo "$D" --propose "$W/proposed"
run 2 echo "$D" --propose "$W/proposed"
unchanged
echo '+ new oracle needs separate review even when every answer agrees'
sed -i -e 's/version 2/version 1/' -e 's/out.append(b"%d"/out.append(b"9%d"/' "$D/oracle/ask.sh"
run 1 echo "$D" --seconds 1
grep -q 'changed its answer' "$W/log"
run 1 echo "$D" --propose "$W/bad"
unchanged
echo '+ same oracle changing its answers cannot rewrite history'
cp tests/echo_words/oracle/ask.sh "$D/oracle/"
echo 'printf x >> "$2"' >> "$D/oracle/ask.sh"
run 2 echo "$D" --audit
grep -q 'malformed' "$W/log"
unchanged
cp tests/echo_words/oracle/ask.sh "$D/oracle/"
cp "$W/proposed/echo.bin" "$D/"
run 2 fast "$D"
grep -q 'conflicting oracle' "$W/log"
head -c -1 "$W/echo.bin" > "$D/echo.bin"
run 1 fast "$D"
cp "$W/echo.bin" "$D/"
echo '+ mixed identities, truncated files and extra reply bytes never pass'
./capc watch "$D" --json > "$W/watch" & pid=$!
seen() { for i in {1..150}; do if grep -q "$1" "$W/watch"; then return; fi; sleep .02; done; cat "$W/watch"; exit 1; }
seen '"outcome":"pass"'
cp "$W/proposed/echo.bin" "$W/next"; mv "$W/next" "$D/echo.bin"
seen '"outcome":"inconclusive"'
kill "$pid"; wait "$pid" || :; unset pid
cp "$W/echo.bin" "$D/"
echo '+ watch sees new evidence without a source edit'
sed 's/return words;/return words + (n == 5);/' "$D/echo_words.c" > "$W/known.c"
sed 's/return words;/return words + (n == 0);/' "$D/echo_words.c" > "$W/new.c"
sed 's/return words;/return words + (n == 9);/' "$D/echo_words.c" > "$W/missed.c"
run 1 holdout "$D" "$W/known.c" "$W/new.c" "$W/missed.c"
grep -q 'baseline 1/3, with echoes 2/3, additional 1' "$W/log"
echo 'not C' > "$W/invalid.c"
run 2 holdout "$D" "$W/invalid.c"
unchanged
echo '+ held-out variants distinguish baseline, gain and survivors; invalid builds never score'
run 0 echo "$D" --against "$W/missed.c" --seconds 1
run 0 holdout "$D" "$W/known.c" "$W/new.c" "$W/missed.c"
grep -q 'baseline 1/3, with echoes 3/3, additional 2' "$W/log"
run 0 echo "$D" --audit
echo '+ targeting a survivor adds a regression confirmed by the oracle'
# Both writers see the empty starting point. Release one after the other to force a stale snapshot.
R=$W/parallel/echo_words
mkdir "$W/parallel"
cp -r tests/echo_words "$R"
sed -i '2i touch "$SYNC/ready.$N"; while ! test -f "$SYNC/go.$N"; do sleep .02; done' "$R/oracle/ask.sh"
for n in 1 2; do
  SYNC=$W N=$n timeout 20 ./capc echo "$R" --seconds 1 >"$W/out$n" 2>&1 & worker[$n]=$!
done
for i in {1..500}; do [[ -f "$W/ready.1" && -f "$W/ready.2" ]] && break; sleep .02; done
test -f "$W/ready.2"
touch "$W/go.1"; wait "${worker[1]}"
cp "$R/echo.bin" "$W/winner"
touch "$W/go.2"; rc=0; wait "${worker[2]}" || rc=$?
test "$rc" = 2 && grep -q 'concurrent change' "$W/out2" || { cat "$W/out2"; exit 1; }
cmp "$W/winner" "$R/echo.bin"
echo '+ parallel writers cannot overwrite a newer result'
mkdir -p "$W/project/capsules"
git -C "$W/project" init -q
cp -r "$D" "$W/project/capsules/"
cp "$W/proposed/echo.bin" "$W/project/capsules/echo_words/"
for attempt in 1 2; do
  run 1 repo "$W/project"
  grep -q 'x echo/answers needs confirmed evidence' "$W/log"
done
echo '+ unconfirmed evidence blocks repository approval, including a repeated check'
