#!/bin/bash
# Each kind of waste must be found, and code that pays for itself must pass.
cd "$(dirname "$0")/.." || exit 2
D=capsules/face_masks; W=$(mktemp -d /dev/shm/shapetest-XXXXXX); bad=0
trap 'rm -rf "$W"' EXIT
sed 's/^  for (int y = 0; y < FM_SIDE; y++)$/  for (int y = 0; y < FM_SIDE; y++) { if (y == 99) continue;/; s/^    }$/    } }/' $D/face_masks.c > "$W/useless-branch.c"
sed 's/^  uint64_t rows/  static int calls; calls++;\n  uint64_t rows/' $D/face_masks.c > "$W/remembers.c"
{ cat $D/face_masks.c; echo 'int second_job(int a) { return a * 3; }'; } > "$W/two-jobs.c"
{ cat $D/face_masks.c; echo '__attribute__((unused)) static int nobody(int a) { return a * 3; }'; } > "$W/dead-code.c"
sed 's/^static uint64_t row(const uint8_t \*p) {/&\n  uint64_t whole[4]; __builtin_memcpy(whole, p, 32);\n  if (!(whole[0] | whole[1] | whole[2] | whole[3])) return (uint64_t)(p[32] != 0) << 32 | (uint64_t)(p[33] != 0) << 33;/' $D/face_masks.c > "$W/shortcut-nobody-uses.c"
want() { ./capc shape $D --quiet --src "$W/$1.c" > "$W/out"; if grep -q "^  x $2 .*$3" "$W/out"; then echo "+ $1: $(grep "^  x $2 " "$W/out" | cut -c1-150)"; else echo "x $1 was not found:"; cat "$W/out"; bad=1; fi; }
want remembers shape/no-memory calls; want two-jobs shape/one-job second_job; want dead-code shape/one-job nobody
want useless-branch shape/decisions-pay "y == 99"
./capc shape $D --src "$W/shortcut-nobody-uses.c" | cut -c1-200
./capc shape $D || bad=1
exit $bad
