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
