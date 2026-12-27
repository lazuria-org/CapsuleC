#!/bin/bash
# A program is judged from outside, and nothing it started outlives its judge.
set -euo pipefail
cd "$(dirname "$0")/.."
W=$(mktemp -d /dev/shm/program-XXXXXX); trap 'rm -rf "$W"' EXIT
mkdir "$W/sleeper"; echo '/* sleeper: sleeps when told to */' > "$W/sleeper/capsule.h"
cat > "$W/sleeper/sleeper.c" <<'END'
#include <stdio.h>
#include <unistd.h>
int main(int argc, char **argv) { (void)argv; if (argc > 1) sleep(60); puts("awake"); return 0; }
END
cat > "$W/sleeper/judge.sh" <<'END'
"$1" long > /dev/null & echo $! > "$SEEN"
[ "$("$1")" = awake ] && echo "+ says/awake it is" || echo "x says/awake it is not"
END
export SEEN=$W/seen
./capc fast "$W/sleeper" | grep -q '+ says/awake' && echo '+ a program is judged from outside'
for i in {1..50}; do kill -0 "$(cat "$SEEN")" 2>/dev/null || break; sleep .02; done
if kill -0 "$(cat "$SEEN")" 2>/dev/null; then echo 'x a process outlived its judge'; exit 1; fi; echo '+ nothing it started is left'
sed -i 's/"awake"/"asleep"/' "$W/sleeper/sleeper.c"; code=0; ./capc fast "$W/sleeper" > "$W/log" || code=$?
[ $code = 1 ] && grep -q 'x says/awake' "$W/log" && echo '+ a wrong program fails'
mkdir "$W/doubles" "$W/halves"
echo 'int halves(int n);' > "$W/halves/capsule.h" # and it uses what it helps to judge
printf '#include "capsule.h"\n#include "../doubles/capsule.h"\nint halves(int n) { return doubles(n) / 4; }\n' > "$W/halves/halves.c"
echo 'int doubles(int n);' > "$W/doubles/capsule.h"; printf '#include "capsule.h"\nint doubles(int n) { return n * 2; }\n' > "$W/doubles/doubles.c"
cat > "$W/doubles/judge.c" <<'END2'
#include "capsule.h"
#include "../halves/capsule.h"
#include <capsule_c/judge.h>
static cap_verdict back(cap_fn f, char *why, size_t size) {
  (void)why, (void)size;
  return ((int (*)(int))cap_symbol("halves"))(((int (*)(int))f)(21)) == 21 ? CAP_PASS : CAP_FAIL;
}
static const cap_check CHECKS[] = {{"answers/back", "Compared", back}};
static const cap_judge JUDGE = {.symbol = "doubles", .checks = CHECKS, .count = 1};
const cap_judge *capsule_judge(void) { return &JUDGE; }
END2
./capc fast "$W/doubles" > "$W/log" && grep -q '+ answers/back' "$W/log" && echo '+ a judge uses a capsule that what it judges does not'
mkdir "$W/shows"; echo '/* shows: twice 21 */' > "$W/shows/capsule.h"
printf '#include "../doubles/capsule.h"\n#include <stdio.h>\nint main(void) { return printf("%%d", doubles(21)) != 2; }\n' > "$W/shows/shows.c"
./capc build "$W/shows" "$W/built" && [ "$("$W/built")" = 42 ] && ! nm "$W/built" | grep -q halves && echo '+ what only a judge uses never ships'

# Complete program timings require a reviewed workload, a successful exit
# and validation of all results. A new workload needs a new baseline.
mkdir -p "$W/shows/oracle"
echo 'echo "+ says/number"' >"$W/shows/judge.sh"
cat >"$W/shows/oracle/work.sh" <<'END'
set -eu
if [ "$1" = prepare ]; then echo input >argv; exit 0; fi
for i in {0..40}; do test "$(cat run-$i/result)" = 42; done
END
code=0; ./capc time "$W/shows" >"$W/log" || code=$?
test "$code" = 2 && grep -q 'no record for this CPU' "$W/log" || exit 1
./capc record "$W/shows" --time-only
grep -q exec-v1 "$W/shows/budget.tsv"
echo '# second scenario' >>"$W/shows/oracle/work.sh"
code=0; ./capc time "$W/shows" >"$W/log" || code=$?
test "$code" = 2 && grep -q 'no record for this CPU' "$W/log" || exit 1
echo 'exit 1' >>"$W/shows/oracle/work.sh"
code=0; ./capc record "$W/shows" --time-only >"$W/log" 2>&1 || code=$?
test "$code" = 2
test "$(wc -l <"$W/shows/budget.tsv")" = 1
echo '+ complete programs use verified workloads, and a changed fixture cannot borrow a record'
