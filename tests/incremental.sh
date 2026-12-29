#!/bin/bash
# Exercise the public build command across actual worktrees.
set -euo pipefail
cd "$CAPC_HOME"
w=$(mktemp -d /dev/shm/incremental-XXXXXX)
trap 'rm -rf "$w"' EXIT
export CAPC_CACHE_DIR="$w/cache" CAPC_BUILD_TRACE=1
a="$w/first tree"
b="$w/second tree"
mkdir -p "$a"/{show,twice,unused}
printf '#include "../twice/capsule.h"\n#include <stdio.h>\nint main(void) { printf("%%d", twice(21)); }\n' > "$a/show/show.c"
echo '#include "../unused/capsule.h"' > "$a/show/judge.c"
echo 'int twice(int);' > "$a/twice/capsule.h"
printf '#include "capsule.h"\nint twice(int n) { return n*2; }\n' > "$a/twice/twice.c"
echo '#error judge-only dependency' > "$a/unused/unused.c"
touch "$a/unused/capsule.h"
git -C "$a" init -q
git -C "$a" add .
git -C "$a" -c user.name=Fixture -c user.email=fixture@example.invalid -c commit.gpgsign=false commit -qm initial
git -C "$a" worktree add --quiet --detach "$b"
build() {
  ./capc build "$1/show" "$w/binary" 2>"$w/log" || { cat "$w/log"; exit 1; }
  test "$("$w/binary")" = "$2"
  test "$(grep -c '^compile ' "$w/log" || true)" = "$3"
  grep -qx 'link 2' "$w/log"
}
build "$a" 42 2
build "$b" 42 0
sed -i 's/n\*2/n*3/' "$b/twice/twice.c"
build "$b" 63 1
grep -q '^hit show.c' "$w/log"
echo 'enum { HEADER_VERSION = 1 };' >> "$b/twice/capsule.h"
build "$b" 63 2
echo '#error invalid edit' >> "$b/twice/twice.c"
if ./capc build "$b/show" "$w/binary" >"$w/error" 2>&1; then exit 1; fi
test "$("$w/binary")" = 63
build "$a" 42 0
for obj in "$w/cache"/*/*.o; do echo damaged > "$obj"; done
build "$a" 42 2
CAPC_CACHE_BYTES=0 build "$a" 42 2
test -z "$(find "$w/cache" -name '*.o' -print -quit)"
for out in first second; do
  ./capc build "$a/show" "$w/$out" 2>"$w/$out.log" &
  jobs_list+=("$!")
done
for pid in "${jobs_list[@]}"; do wait "$pid"; done
cmp "$w/first" "$w/second"
build "$a" 42 0
echo '+ incremental builds reuse two worktrees, invalidate transitively and survive broken edits'
