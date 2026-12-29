#!/bin/bash
set -euo pipefail
cd "$CAPC_HOME"
w=$(mktemp -d /dev/shm/task-check-XXXXXX)
trap 'rm -rf "$w"' EXIT
for cc in gcc clang; do
  flags=(-std=c11 -O2 -Wall -Wextra -Werror -Wconversion -Wshadow)
  if [[ $cc == clang ]]; then flags+=(-fsanitize=address,undefined -fno-sanitize-recover=all); fi
  "$cc" "${flags[@]}" -Iinclude tests/pool.c src/pool.c -pthread -o "$w/pool"
  timeout 15 "$w/pool"
done
d=$w/reduce_tile
cp -r examples/reduce_tile "$d"
for kernel in "$d/reduce_tile.c" "$d/lab/packed.c"; do
  gcc -std=c11 -O3 -Wall -Wextra -Werror -I"$d" tests/tile_host.c "$kernel" -o "$w/host"
  "$w/host"
done
run() {
  local want=$1 tag=$2 rc=0
  shift 2
  ./capc "$@" >"$w/log" || rc=$?
  if [[ $rc != "$want" ]] || ! grep -Fq "$tag" "$w/log"; then cat "$w/log"; exit 1; fi
}
run 0 '"id":"tasks/parallel","seal":"Compared","verdict":"pass"' tasks "$d" --json
grep -Fq "fused and strided" "$w/log"
run 2 '+ memory/borrows' check "$d" --untimed
grep -q '+ tasks/parallel' "$w/log"
grep -q '+ safety/bounds' "$w/log"
./capc calibrate "$d"
cp "$d/broken/input.c" "$d/lab/escape.c"
cp "$d/broken/rounding.c" "$d/lab/wrong.c"
rc=0
./capc evolve "$d" >"$w/log" || rc=$?
cat "$w/log"
[[ $rc == 0 || $rc == 2 ]]
for tag in 'rejected escape write to borrowed input' 'rejected wrong.so' 'parent ' 'padding=60' 'separate seed'; do
  grep -Fq "$tag" "$w/log"
done
cmp "$d/reduce_tile.c" examples/reduce_tile/reduce_tile.c
cmp "$d/judge.c" examples/reduce_tile/judge.c
reject() {
  sed "$1" examples/reduce_tile/reduce_tile.c >"$d/reduce_tile.c"
  run 1 "$2" tasks "$d"
}
reject 's/(void)scratch;/static unsigned char *volatile retained; retained = scratch; (void)retained;/' 'global storage'
reject 's/(void)scratch;/scratch[4] = 1;/' 'unbounded byte offset'
reject 's/(void)scratch;/scratch[0] = out[1];/' 'read from write-only output'
reject '/out\[3\] =/d' 'incomplete output'
reject 's/(void)scratch;/scratch[a[0]] = 1;/' 'unbounded byte offset'
sed 's/(void)scratch;/scratch[1] = a[0];/; s/out\[0\] = (unsigned char)BOX(0);/out[0] = (unsigned char)((scratch[1]+a[1]+a[4]+a[5]+2u) >> 2);/' examples/reduce_tile/reduce_tile.c >"$d/reduce_tile.c"
run 0 '+ tasks/parallel' tasks "$d"
printf 'task-v1\t17\t4\t4\n' >"$d/task.tsv"
run 2 'widths must agree' tasks "$d"
cp examples/reduce_tile/task.tsv "$d/task.tsv"
sed -i 's/\.reference = (cap_fn)reference/.reference = NULL/' "$d/judge.c"
run 2 'independent judge reference' tasks "$d"
printf 'task-v1\t16\t0\t4\n' >"$d/task.tsv"
run 1 'invalid task.tsv' tasks "$d"
echo '+ task profile rejects escaping views and wrong answers before recommending any schedule'
