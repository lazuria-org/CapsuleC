#!/bin/bash
set -eu
if "$1" > "$2/actual"; then
  python3 - "$2/actual" <<'PY'
import sys, struct
from itertools import product
with open(sys.argv[1], 'rb') as stream:
    for s, h, r in product(range(65), repeat=3):
        moved = min(s, r, 64 - h)
        if stream.read(8) != struct.pack("=II", s - moved, h + moved):
            print(f'x matrix/rows differs at {s} {h} {r}')
            break
    else:
        print('x matrix/rows extra bytes' if stream.read(1) else '+ matrix/rows 274625 transfers in input order')
PY
else
  echo 'x matrix/rows program did not complete'
fi
status=0
"$1" >/dev/full || status=$?
if [ "$status" = 1 ]; then echo '+ matrix/output stops at the first failed write'; else echo 'x matrix/output failed to stop at a full device'; fi
# Allow every full buffer through. The final partial buffer exceeds the file limit.
status=0
( trap '' XFSZ; ulimit -f 2144; exec "$1" ) > "$2/short" || status=$?
if [ "$status" = 2 ]; then echo '+ matrix/flush reports the final buffered write'; else echo "x matrix/flush expected 2, got $status"; fi
