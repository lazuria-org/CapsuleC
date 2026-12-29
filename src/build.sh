#!/bin/bash
# Program builds only. The judge, proofs and timed builds stay independent.
set -euo pipefail
out=$(realpath -ms -- "$1")
work=$2
root=$3
shift 3
limit=${CAPC_CACHE_BYTES:-67108864}
[[ $limit =~ ^(0|[1-9][0-9]{0,11})$ ]] || { echo "error: invalid CAPC_CACHE_BYTES"; exit 2; }
cache=${CAPC_CACHE_DIR:-/dev/shm}/capc-objects-$(id -u)-v1
mkdir -m 700 -p -- "$cache"
cache=$(realpath -- "$cache")
[[ -O $cache && ! -L $out && ! -d $out ]] || { echo 'error: invalid output or cache owner'; exit 2; }
flags=(-O2 -Wall -Wextra -Wshadow -Wconversion -Werror -pthread)
tool=$( { clang --version; clang -dumpmachine; sha256sum "$(command -v clang)"; printf '%s\0' "${flags[@]}"; } | sha256sum )
cd "$root"
compile_unit() {
  local folder=$1 object=$2 base source key
  exec 9>"$cache/lock"
  base=${folder##*/}
  source=$(realpath --relative-to="$root" "$folder/$base.c")
  # Compile the exact preprocessed snapshot we keyed, including system markers.
  clang "${flags[@]}" -I. -I"$CAPC_HOME/include" -E "$source" -o "$object.i"
  key=$( { echo "$tool"; cat "$object.i"; } | sha256sum | cut -c1-64 )
  flock -x 9
  if [[ $limit != 0 && -f $cache/$key.sha && -f $cache/$key.o ]] &&
      (cd "$cache" && sha256sum --status -c "$key.sha"); then
    cp "$cache/$key.o" "$object"
    touch "$cache/$key.o"
    echo "hit $source"
    return
  fi
  flock -u 9
  echo "compile $source"
  clang "${flags[@]}" -x cpp-output -c "$object.i" -o "$object"
  flock -x 9
  cd "$cache"
  if (($(stat -c %s "$object") <= limit)); then
    cp "$object" "$key.part"
    mv "$key.part" "$key.o"
    sha256sum "$key.o" >"$key.sha"
  fi
}
objects=()
pending=()
failed=0
for folder in "$root" "$@"; do
  object=$work/${#objects[@]}.o
  objects+=("$object")
  compile_unit "$folder" "$object" >"$object.log" 2>&1 &
  pending+=("$!")
  if (( ${#pending[@]} == 4 )); then
    wait "${pending[0]}" || failed=1
    pending=("${pending[@]:1}")
  fi
done
for job in "${pending[@]}"; do wait "$job" || failed=1; done
for object in "${objects[@]}"; do cat "$object.log"; done
(
  flock -x 9
  cd "$cache"
  used=0
  # Keep the most recently used objects within the shared byte budget.
  while read -r stamp bytes entry; do
    [[ $entry =~ ^[0-9a-f]{64}\.o$ ]] || continue
    if ((used + bytes > limit)); then
      rm -f -- "$entry" "${entry%.o}.sha"
    else
      used=$((used + bytes))
    fi
  done < <(find . -maxdepth 1 -type f -name '*.o' -printf '%T@ %s %f\n' | sort -rn)
) 9>"$cache/lock"
if ((failed)); then exit 1; fi
echo "link ${#objects[@]}"
# The previous executable survives a failed compilation or link.
stage=$(mktemp -d "$(dirname "$out")/.capc-link-XXXXXX")
trap 'rm -f -- "$stage/program"; rmdir -- "$stage"' EXIT
clang -pthread -Wl,--no-as-needed -lm "${objects[@]}" -o "$stage/program"
mv -T -- "$stage/program" "$out"
