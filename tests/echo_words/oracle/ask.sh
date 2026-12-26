#!/bin/bash
[ -n "${NO_ORACLE:-}" ] && exit 3
python3 - "$1" "$2" <<'PY'
import re, struct, sys
data, at, out = open(sys.argv[1], "rb").read(), 0, [b"python split, version 1"]
while at < len(data):
    n = struct.unpack_from("<I", data, at)[0]
    out.append(b"%d" % len([w for w in re.split(rb"[ \t\n]", data[at + 4 : at + 4 + n]) if w])); at += 4 + n
open(sys.argv[2], "wb").write(b"".join(struct.pack("<I", len(b)) + b for b in out))
PY
