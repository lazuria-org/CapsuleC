#!/bin/bash
# The storage graph and the learned evidence work without the proprietary runtime.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d /dev/shm/storage-test-XXXXXX)
cleanup() {
  if [ -n "$observer" ]; then kill "$observer" 2>/dev/null || :; wait "$observer" 2>/dev/null || :; fi
  rm -rf "$work"
}
observer=
trap cleanup EXIT
cp -r examples/storage/capsules "$work/"
git -C "$work" init -q
git -C "$work" add -- capsules
./capc repo "$work"
status=0
./capc repo "$work" --release > "$work/.git/release" || status=$?
test "$status" = 2
grep -q 'release needs evidence' "$work/.git/release"
echo '+ the standalone graph passes local rules and stays uncertified'
t=$work/capsules/transfer
a=$work/capsules/allowance
./capc fast "$a"
./capc fast "$t"
python3 examples/storage/variants.py "$work/frozen"
./capc holdout "$t" "$work"/frozen/reserved/*.c "$work/frozen/candidate.c" > "$work/result"
grep 'with echoes 13/13' "$work/result"
cp "$t/lab/bulk.c" "$t/transfer.c"
./capc fast "$t"
verify() {
  local status=0
  ./capc check "$t" --untimed > "$work/log" || status=$?
  if [ "$status" != "$1" ] || ! grep -Fq "  $2 safety/bounds" "$work/log"; then cat "$work/log"; exit 1; fi
}
verify 2 +
verify 2 +
grep -q 'from the book' "$work/log"
# A new dependency body must not inherit the old proof. Held=37 is absent in the replay set.
sed -i 's/return held/if (held == 37) return 0; return held/' "$a/allowance.c"
./capc fast "$t" > "$work/log"
verify 1 x
echo '+ changing a dependency invalidates the proof even when all recorded examples still match'
./capc watch "$t" --json >"$work/watch" & observer=$!
expect() {
  for i in {1..150}; do
    if sed -n "$1p" "$work/watch" | grep -q "\"outcome\":\"$2\""; then return; fi
    sleep .02
  done
  cat "$work/watch"
  exit 1
}
expect 1 pass
sed -i 's/held == 37/held == 0/' "$a/allowance.c"
expect 2 fail
cp examples/storage/capsules/allowance/allowance.c "$a/allowance.c"
expect 3 pass
echo '+ watch rejudges the linked capsule after dependency-only edits'
