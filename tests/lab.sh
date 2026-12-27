#!/bin/bash
# The Lab must survive its ideas, its own workers dying, and new ideas arriving while it runs.
cd "$(dirname "$0")/.." || exit 2
D=capsules/face_masks; W=$(mktemp -d /dev/shm/labtest-XXXXXX); bad=0
trap 'rm -rf "$W"' EXIT
ok() { if eval "$2"; then echo "+ $1"; else echo "x $1"; bad=1; fi; }
mkdir "$W/ideas"; cp $D/face_masks.c "$W/ideas/good.c"
H='#include "capsule.h"'
printf '%s\nvoid face_masks(const uint8_t *b, uint32_t *f) { for (volatile int i = 0;; i++) {} }\n' "$H" > "$W/ideas/hangs.c"
printf '%s\nvoid face_masks(const uint8_t *b, uint32_t *f) { *(volatile int *)8 = 1; }\n' "$H" > "$W/ideas/crashes.c"
printf '%s\nvoid face_masks(const uint8_t *b, uint32_t *f) { f[0] = ; }\n' "$H" > "$W/ideas/typo.c"
sed 's|\.\./capsule.h|capsule.h|' $D/broken/raw_syscall.c > "$W/ideas/escapes.c"
./capc lab $D --from "$W/ideas" --judge-only > "$W/out" & first=$!; wait "$first"; cat "$W/out"
ok "the good idea passes beside four hostile ones" 'grep -q "1 of 5 ideas pass" "$W/out"'
ok "each hostile idea has its own reason" 'grep -q "hangs.c.*did not finish" "$W/out" && grep -q "crashes.c.*crashed" "$W/out" && grep -q "typo.c.*build:" "$W/out" && grep -q "escapes.c.*sandbox" "$W/out"'
ok "nothing escaped" '! ls /dev/shm/capsule-escape 2>/dev/null'
./capc lab $D --judge-only --chaos > "$W/chaos" & second=$!; wait "$second"; grep '^1' "$W/chaos"
ok "every idea is judged while workers are killed" 'grep -q "160 of 160 ideas pass" "$W/chaos" && grep -q "lost and replaced" "$W/chaos"'
mkdir "$W/live"
./capc lab $D --from "$W/live" --live --judge-only > "$W/log" 2>&1 & p=$!
# A loaded host may still be compiling the runner when the first edit arrives.
# Wait for readiness and each verdict before publishing the next complete file.
wait_for_log() {
  for i in {1..400}; do
    if [ "$(grep -Fc "$1" "$W/log")" = "$2" ]; then return 0; fi
    kill -0 "$p" 2>/dev/null || return 1
    sleep .05
  done
  return 1
}
live_sequence() {
  wait_for_log 'lab: 0 ideas' 1 || return 1
  cp "$D/face_masks.c" "$W/new" && mv "$W/new" "$W/live/a.c" || return 1
  wait_for_log '+ a.c' 1 || return 1
  sed 's|\.\./capsule.h|capsule.h|' "$D/broken/last_column.c" >"$W/new" && mv "$W/new" "$W/live/a.c" || return 1
  wait_for_log 'x a.c' 1 || return 1
  cp "$D/face_masks.c" "$W/new" && mv "$W/new" "$W/live/a.c" || return 1
  wait_for_log '+ a.c' 2
}
live_sequence || bad=1
kill -TERM $p; wait $p 2>/dev/null; cat "$W/log"
ok "a new version enters without a restart, right, wrong, right" '[ "$(grep -c "+ a.c" "$W/log")" = 2 ] && [ "$(grep -c "x a.c" "$W/log")" = 1 ]'
ok "no temporary files stay" '! compgen -G "/dev/shm/capc-$first-*" && ! compgen -G "/dev/shm/capc-$second-*" && ! compgen -G "/dev/shm/capc-$p-*"'
exit $bad
