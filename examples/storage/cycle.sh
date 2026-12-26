#!/bin/bash
# Reproduce the experiment in RAM. Roles exchange data, and cannot promote a candidate.
set -euo pipefail
cd "$(dirname "$0")/../.."
base=examples/storage
root=$(mktemp -d /dev/shm/storage-cycle-XXXXXX)
worker=
cleanup() {
  if [ -n "$worker" ]; then kill "$worker" 2>/dev/null || :; wait "$worker" 2>/dev/null || :; fi
  rm -rf "$root"
}
trap cleanup EXIT
snapshot() { (cd "$1"; find . -type f ! -path './transfer/echo.bin' -print0 | LC_ALL=C sort -z | xargs -0 sha256sum); }
snapshot "$base/capsules" > "$root/locked"
sha256sum "$base/capsules/transfer/echo.bin" > "$root/recorded"
cp -r "$base/capsules" "$root/graph"
t=$root/graph/transfer
rm "$t/echo.bin"
check_rules() {
  snapshot "$root/graph" | cmp "$root/locked" -
  snapshot "$base/capsules" | cmp "$root/locked" -
  sha256sum --check --status "$root/recorded"
}

echo '1. Implementer proposes a change. Freeze the evaluation set before any search.'
python3 "$base/variants.py" "$root/proposal"
sha256sum "$root/proposal"/reserved/*.c > "$root/frozen"
./capc moment "$t" --save "$root/seeds" "$base"/moments/*.moment
cmp "$root/seeds" "$t/cases.bin"
check_rules

echo '2. Investigator can only propose new evidence in a copy.'
./capc queue "$t" worker 45 > "$root/answers" & worker=$!
./capc echo "$t" --queued --seed 101 --seconds 2 --against "$root/proposal/candidate.c"
check_rules
test -s "$t/echo.bin"
./capc echo "$t" --audit
./capc holdout "$t" "$root/proposal/candidate.c"
sha256sum --check --status "$root/frozen"
echo 'First score, before disclosing any reserved variant'
score() {
  local code=0
  ./capc holdout "$t" "$root/proposal"/reserved/*.c > "$root/score" || code=$?
  if [ "$code" -gt 1 ]; then cat "$root/score"; exit "$code"; fi
  tail -1 "$root/score"
}
score
echo 'Directed follow-up, excluded from the first score'
for variant in "$root/proposal"/reserved/*.c; do
  if grep -Fq "survived  $variant" "$root/score"; then
    ./capc echo "$t" --queued --seed 17 --seconds 1 --against "$variant"
    check_rules
    score
  fi
done
./capc echo "$t" --audit
kill "$worker" 2>/dev/null || :
wait "$worker" 2>/dev/null || :
worker=
if grep -q 'survived' "$root/score"; then cat "$root/score"; exit 2; fi
sha256sum "$t/echo.bin" > "$root/learned"

echo '3. Optimizer competes against the loop and the rejected implementation.'
mkdir "$root/ideas"
cp "$t/transfer.c" "$root/ideas/loop.c"
cp "$t/lab/bulk.c" "$root/ideas/"
cp "$root/proposal/candidate.c" "$root/ideas/"
result=0
./capc lab "$t" --from "$root/ideas" --prove | tee "$root/lab" || result=$?
check_rules
sha256sum --check --status "$root/learned"
grep -q '2 of 3 ideas pass' "$root/lab"
grep -q 'candidate.c.*echo/answers' "$root/lab"
grep -q '+ safety/bounds' "$root/lab"
if [ "$result" = 2 ]; then echo '? no promotion while a criterion is unresolved'; fi
exit "$result"
