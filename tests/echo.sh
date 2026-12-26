#!/bin/bash
# The Echo Chamber must find what the weak judge misses, keep little, and never decide by itself what is right.
cd "$(dirname "$0")/.." || exit 2
W=$(mktemp -d /dev/shm/echotest-XXXXXX); bad=0; trap 'rm -rf "$W"' EXIT
ok() { if eval "$2"; then echo "+ $1"; else echo "x $1"; bad=1; fi; }
new() { mkdir -p "$W/$1/tests"; cp -r include "$W/$1/"; cp -r tests/echo_words "$W/$1/tests/"; D=$W/$1/tests/echo_words; [ -z "${2:-}" ] || sed -i "$2" "$D/echo_words.c"; }
hear() { timeout 40 ./capc echo "$W/$1/tests/echo_words" --seconds "${2:-2}" > "$W/$1/out" 2>&1; echo $? > "$W/$1/code"; }
new good; new tab "s/ || s\[i\] == '\\\\t'//"; new past 's/i < n; i++/i <= n; i++/'; new remembers 's/  int words = 0/  static int calls; calls++; int words = calls > 40/'; new alone
new slow 's/  int words = 0/  for (volatile int k = 0; k < 4000000; k++) {}\n  int words = 0/'; new blank; sed -i 's/.checks = CHECKS, .count = 1, //; /CHECKS\[\]/d; /cap_verdict one/d' "$W/blank/tests/echo_words/judge.c"
hear good & hear tab & hear past & hear remembers & NO_ORACLE=1 hear alone & hear slow & hear blank & wait
ok "defects the judge misses are told apart, by few echoes" 'grep -Eq ", [1-9][0-9]* defects told apart" $W/good/out && [ "$(grep -c "^  + tells" $W/good/out)" -le 8 ] && [ "$(cat $W/good/code)" = 0 ]'
ok "the judge notices them from then on" '[ "$(./capc mutate $W/good/tests/echo_words | tail -1 | cut -d" " -f2)" -gt "$(./capc mutate tests/echo_words | tail -1 | cut -d" " -f2)" ]'
ok "an error that no defect points at is caught by the sample" 'grep -q "x the oracle answers something else" $W/tab/out && [ "$(cat $W/tab/code)" = 1 ]'
ok "and the wrong code fails from then on" './capc fast $W/tab/tests/echo_words | grep -q "x echo/answers"'
ok "a read past the end is caught without an oracle" 'grep -q "x the challenger crashed" $W/past/out'
ok "code that remembers earlier calls is caught" 'grep -q "x the challenger answers by what was in memory" $W/remembers/out'
ok "slow code is not taken for code that remembers" '! grep -q "[x?] the challenger" $W/slow/out && [ "$(cat $W/slow/code)" = 0 ]'
ok "a judge with nothing to compare has noticed no defect" 'grep -Eq "([0-9]+) planted, [1-9][0-9]* unnoticed" $W/blank/out && grep -Eq ", [1-9][0-9]* defects told apart" $W/blank/out'
ok "without the oracle nothing is approved" 'grep -q "wait for it" $W/alone/out && [ "$(cat $W/alone/code)" = 2 ] && ./capc fast $W/alone/tests/echo_words | grep -q "? echo/answers"'
[ $bad = 0 ] || tail -n 25 "$W"/*/out
exit $bad
