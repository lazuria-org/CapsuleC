#!/bin/bash
# Synthetic receipts test the importer. No external architecture is required.
set -euo pipefail
cd "$(dirname "$0")/.."
root=$(mktemp -d /dev/shm/targets-XXXXXX)
trap 'rm -rf "$root"' EXIT
d=$root/capsules/echo_words
mkdir -p "$d/oracle/targets"
cp tests/echo_words/{echo_words.c,capsule.h,judge.c} "$d/"
echo '/* test fixture */' >"$d/oracle/targets/test.c"
echo 'exit 2' >"$d/oracle/targets/run.sh" # a receipt consumer must never execute a producer
key=$(cd "$root/capsules"; sha256sum echo_words/{echo_words.c,capsule.h,oracle/targets/test.c,oracle/targets/run.sh} | sha256sum | cut -c1-64)
receipt() { printf '%s\t%s\t%s\t%s\t%s\n' "$1" "$2" "$key" "$key" "$3" >>"$root/targets.tsv"; }
test_result() {
  local status=0
  ./capc check "$d" --untimed >"$root/log" || status=$?
  grep -F "  $1 portability/same-result" "$root/log" | grep -Fq "$2" || { cat "$root/log"; exit 1; }
  if [[ $1 == x ]]; then test "$status" = 1; fi
}
for platform in linux-x64 windows-x64 linux-arm64 macos-x64; do receipt "$platform" native "$key"; done
cp "$root/targets.tsv" "$root/four"
test_result '?' '4/5 native'
receipt macos-arm64 emulated "$key"
test_result '?' '1 emulated'
cp "$root/four" "$root/targets.tsv"
receipt macos-arm64 native "$(printf other | sha256sum | cut -c1-64)"
test_result x 'different results'
cp "$root/four" "$root/targets.tsv"
receipt macos-arm64 native "$key"
test_result + '5/5 native'
receipt macos-arm64 native "$key"
test_result '?' 'malformed'
cp "$root/four" "$root/targets.tsv"
receipt macos-arm64 native "$key"
echo '/* changed */' >>"$d/capsule.h"
test_result '?' 'stale'
echo '#include <capsule_c/java_int.h>' >>"$d/capsule.h"
keys() { (cd "$root/capsules"; sha256sum echo_words/{echo_words.c,capsule.h,oracle/targets/test.c,oracle/targets/run.sh}); }
native() {
  : >"$root/targets.tsv"
  for platform in linux-x64 windows-x64 linux-arm64 macos-x64 macos-arm64; do receipt "$platform" native "$key"; done
}
key=$(keys | sha256sum | cut -c1-64)
native
test_result '?' 'stale'
key=$({ keys; sha256sum <include/capsule_c/java_int.h; } | sha256sum | cut -c1-64)
native
test_result + '5/5 native'
echo '+ only matching native results on every target count, for the exact reviewed inputs'
