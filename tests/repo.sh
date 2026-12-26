#!/bin/bash
# A clean repository must pass, and each kind of dirt must be named by its own rule.
cd "$(dirname "$0")/.." || exit 2
C=$PWD; W=$(mktemp -d /dev/shm/repotest-XXXXXX); bad=0; trap 'rm -rf "$W"' EXIT
export GIT_AUTHOR_NAME=t GIT_AUTHOR_EMAIL=t@example.invalid GIT_COMMITTER_NAME=t GIT_COMMITTER_EMAIL=t@example.invalid
ok() { if eval "$2"; then echo "+ $1"; else echo "x $1"; bad=1; fi; }
clean() {
  local r=$W/$1; mkdir -p "$r/capsules/words/oracle" "$r/capsules/count"
  cp tests/echo_words/judge.c "$r/capsules/words/"; cp tests/echo_words/oracle/ask.sh "$r/capsules/words/oracle/"
  sed 's/echo_words/words/' tests/echo_words/capsule.h > "$r/capsules/words/capsule.h"; sed 's/echo_words/words/' tests/echo_words/echo_words.c > "$r/capsules/words/words.c"; sed -i 's/"echo_words"/"words"/' "$r/capsules/words/judge.c"
  echo '/* count TEXT: how many words? */' > "$r/capsules/count/capsule.h"
  printf '#include "capsule.h"\n#include "../words/capsule.h"\n#include <stdio.h>\n#include <string.h>\n\nint main(int argc, char **argv) {\n  if (argc != 2) return 2;\n  printf("%%d\\n", words(argv[1], strlen(argv[1])));\n  return 0;\n}\n' > "$r/capsules/count/count.c"
  printf '#!/bin/bash\n[ "$("$1" "a bc")" = 2 ] && echo "+ count/right two words" || echo "x count/right not two"\n"$1"; [ $? = 2 ] && echo "+ count/usage" || echo "x count/usage"\n' > "$r/capsules/count/judge.sh"
  printf 'printf\tsays the number\n' > "$r/capsules/count/system.tsv"
  echo 'See [the words](capsules/words/capsule.h).' > "$r/README.md"
  (cd "$r" && git init -q && git add -A && git commit -qm first)
}
says() { grep -q "x $2 .*$3" "$W/$1/../$1.out"; }
D=(clean loose scenario unjudged unused copy number filler page cycle private stale mixed silent weaker worse)
for d in "${D[@]}"; do clean "$d" & done; wait
cd "$W" || exit 2
mkdir -p clean/skills/c-review loose/skills/c-review
echo '# review' > clean/skills/c-review/SKILL.md
printf '#!/bin/sh\nexec ./build/count "$@"\n' >clean/count
echo 'int code;' >loose/skills/c-review/loose.c
echo '#!/bin/sh' >loose/unowned
echo 'int x;' > loose/notes.c
mkdir scenario/capsules/words/scenarios; echo 'int main(void) { return 0; }' > scenario/capsules/words/scenarios/m423.c
rm unjudged/capsules/words/judge.c
echo 'int nobody(const char *s, size_t n) { return words(s, n) + 1; }' >> unused/capsules/words/words.c
sed -n '/^int words/,/^}/p' copy/capsules/words/words.c | sed 's/words(/lines(/; s/\<words\>/total/g; s/\<gap\>/hole/g; s/^int/static int/' > copy/fn; sed -i '/^int main/e cat copy/fn' copy/capsules/count/count.c; rm copy/fn
mv number/capsules/words number/capsules/m423; mv number/capsules/m423/words.c number/capsules/m423/m423.c
mv filler/capsules/words filler/capsules/words_part2; mv filler/capsules/words_part2/words.c filler/capsules/words_part2/words_part2.c
echo 'Run capsules/words/gone.c or [this](docs/gone.md).' >> page/README.md
sed -i '1a #include "../count/capsule.h"' cycle/capsules/words/words.c
mkdir private/capsules/holder; echo '/* holds words */' > private/capsules/holder/capsule.h; mv private/capsules/words private/capsules/holder/words; sed -i 's|../words|../holder/words|' private/capsules/count/count.c
sed -i 's/ == / != /' stale/capsules/words/words.c
sed -i 's/one text/a text/' mixed/capsules/words/judge.c; sed -i 's/in = 0;/in = 0; /' mixed/capsules/words/words.c; printf 'x\n\nJudge: the sentence says what was asked\n' > mixed.msg
sed -i 's/one text/a text/' silent/capsules/words/judge.c; echo x > silent.msg
for d in weaker worse; do printf 'stack\t4000\nunnoticed\t9\n' > $d/capsules/words/budget.tsv; (cd $d; git add -A; git commit -qm budget); done
sed -i 's/9/12/' weaker/capsules/words/budget.tsv; echo x > weaker.msg
printf 'stack\t4000\nunnoticed\t0\n' > worse/capsules/words/budget.tsv
n=0; for d in "${D[@]}"; do
  (cd "$d" && git add -A; timeout 60 "$C/capc" repo . $([ -f "../$d.msg" ] && echo --commit "$W/$d.msg") > "../$d.out" 2>&1; echo "code $?" >> "../$d.out") &
  [ $((++n % 4)) = 0 ] && wait
done; wait
ok "a clean repository passes" 'grep -q "^code 0" clean.out'
ok "no code in skills or unowned launchers" 'says loose repo/known-files loose.c && says loose repo/known-files unowned'
(cd clean; "$C/capc" repo . --release > ../release.out; echo "code $?" >> ../release.out)
ok "a local pass with missing evidence cannot certify a release" 'grep -q "^code 2" release.out && grep -q "release needs evidence" release.out'
ok "again, from the receipts, in less than two seconds" '[ "$(cd clean; "$C/capc" repo . | sed -n "s/.*in \([0-9]*\)\..*/\1/p")" -lt 2 ]'
ok "what is still missing in a capsule is a receipt too" 'grep -q "not judged" clean.out && ls "$HOME"/.cache/capsule-c/answers/*-check-open > /dev/null'
ok "loose code" 'says loose repo/known-files notes.c'; ok "a scenario written as a program" 'says scenario repo/known-files m423.c'
ok "a capsule without a judge" 'says unjudged repo/judged words'; ok "a function nobody uses" 'says unused repo/used nobody'
ok "a copy with other names" 'says copy repo/no-copies lines'; ok "a number for a name" 'says number repo/names m423'; ok "a filler for a name" 'says filler repo/names part'
ok "a page that points to nothing" 'says page repo/pages capsules/words/gone.c && says page repo/pages docs/gone.md'
ok "two capsules that need each other" 'says cycle repo/one-direction words'; ok "a private part used from outside" 'says private repo/private count'
ok "wrong code is not saved by an old receipt" 'grep -q "^x capsules/words" stale.out && grep -q "^code 1" stale.out'
ok "code and judge in one commit" 'says mixed repo/rules-apart "in the same commit"'; ok "a judge changed without saying why" 'says silent repo/rules-apart "needs a line"'
ok "a record made worse without saying why" 'says weaker repo/rules-apart "needs a line"'
ok "more unnoticed defects than the record" 'grep -q "^x capsules/words" worse.out'
[ $bad = 0 ] || { head -8 ./*.out; }
exit $bad
