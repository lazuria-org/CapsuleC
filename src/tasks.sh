#!/bin/bash
# Compile tools on demand. A missing LLVM installation never counts as a pass.
set -euo pipefail
mode=$1 d=$2 source=$3 work=$4 judge=$5
home=$CAPC_HOME
name=$(basename "$d")
[[ $name =~ ^[a-zA-Z_][a-zA-Z_0-9]*$ && -f "$d/task.tsv" ]] || { echo 'missing task contract or invalid kernel name'; exit 2; }
for bin in clang-18 opt-18 llvm-config-18 llvm-link-18; do
  command -v "$bin" >/dev/null || { echo "missing $bin"; exit 2; }
done
work=$(mktemp -d "$work/task.XXXXXX")
cp "$d/task.tsv" "$work/task.tsv"
tools=$(cd "$home"; { clang-18 --version; llvm-config-18 --version; sha256sum src/{tasks.sh,evolve.c,pool.c,borrow.c,task_contract.h,sandbox.h} include/capsule_c/{judge,tasks}.h; } | sha256sum | cut -c1-24)
bin=${CAPC_BIN_DIR:-/dev/shm}/capc-tasks-$(id -u)-$tools
(
  flock -x 9 || exit 2
  if [[ ! -x $bin.borrow || ! -x $bin.run ]]; then
    flags=(-std=c11 -O2 -Wall -Wextra -Werror -Wconversion)
    clang-18 $(llvm-config-18 --cflags) "${flags[@]}" "$home/src/borrow.c" \
      $(llvm-config-18 --ldflags --libs core bitreader) -o "$work/borrow" || exit 2
    clang-18 "${flags[@]}" "$home/src/evolve.c" "$home/src/pool.c" -pthread -ldl -o "$work/run" || exit 2
    mv "$work/borrow" "$bin.borrow" || exit 2
    mv "$work/run" "$bin.run"
  fi
) 9>"$bin.lock" || exit 2
printf 'void %s(const unsigned char *, unsigned char *, unsigned char *);\n' "$name" >"$work/type.h"
build() {
  local src=$1 out=$2
  clang-18 -std=c11 -Wall -Wextra -Werror -O2 -ffp-contract=off -fPIC \
    -Xclang -disable-llvm-passes -Xclang -disable-lifetime-markers \
    -I"$d" -I"$home/include" -include "$work/type.h" -emit-llvm -c "$src" -o "$work/base.bc" || return 1
  opt-18 -passes=mem2reg "$work/base.bc" -o "$work/kernel.bc" || return 2
  "$bin.borrow" "$work/task.tsv" "$name" "$work/kernel.bc" || return $?
  # Only the inspected bitcode enters the map. Widths come from the
  # validated snapshot. Keep the raw kernel for the independent judge.
  local version input output scratch
  IFS=$'\t' read -r version input output scratch <"$work/task.tsv" || :
  scratch=${scratch%$'\r'}
  cat >"$work/map.c" <<MAP || return 2
#include <capsule_c/tasks.h>
#include "type.h"
CAP_DEFINE_MAP(capc_rows, $name, $((10#$input)), $((10#$output)), $((10#$scratch)));
const cap_map *capc_inspected_map(void) { return &capc_rows; }
MAP
  clang-18 -std=c11 -O2 -fPIC -I"$home/include" -emit-llvm -c "$work/map.c" -o "$work/map.bc" || return 2
  llvm-link-18 "$work/kernel.bc" "$work/map.bc" -o "$work/team.bc" || return 2
  clang-18 -shared -fPIC -O3 "$work/team.bc" -o "$out" || return 2
}
if build "$source" "$work/current.so" >"$work/why" 2>&1; then
  echo "borrows pass $(head -1 "$work/why")"
else
  rc=$?
  echo "borrows $rc $(head -1 "$work/why")"
  exit "$rc"
fi
files=("$work/current.so")
if [[ $mode == evolve ]]; then
  shopt -s nullglob
  for variant in "$d"/lab/*.c; do
    label=$(basename "$variant" .c)
    [[ $label =~ ^[a-zA-Z_0-9-]+$ && $label != current ]] || exit 2
    if build "$variant" "$work/$label.so" >"$work/why" 2>&1; then
      files+=("$work/$label.so")
    else
      rc=$?
      echo "rejected $label $(head -1 "$work/why")"
      [[ $rc == 1 ]] || exit 2
    fi
  done
fi
exec "$bin.run" "$mode" "$work/task.tsv" "$judge" "$name" "${files[@]}"
