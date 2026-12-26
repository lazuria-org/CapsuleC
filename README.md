# Capsule C

Declared criteria for C. Agents write the code, the harness decides what survives.

Early draft. The idea and its limits are in [SPEC.md](SPEC.md).

```sh
./capc fast capsules/face_masks        # on every save: TinyCC, reference, properties
./capc watch capsules/face_masks       # the same, each time the file is saved
./capc check capsules/face_masks       # adds sanitizers, 5 targets, stack, proof and timing (--json)
./capc calibrate capsules/face_masks   # every broken example must be rejected for its own reason
./capc mutate capsules/face_masks      # breaks the code one token at a time
./capc shape capsules/face_masks       # every decision must change an answer or save time
./capc record capsules/face_masks      # keeps a faster time as the record of this CPU
./capc lab capsules/face_masks         # judges and times every idea in lab/ at once (--prove, --live, --judge-only, -j N)
```

Runs on Linux x64 (WSL included) with Clang. TinyCC and CBMC are read from `CAPC_TOOLS`, by default
`~/.cache/capsule-c/tools/root`. Exit codes: 0 pass, 1 fail, 2 inconclusive.

`face_masks.c` is free to change. Everything else in a capsule judges it.

A capsule built on others lists them in `uses.txt`, one name per line. `catalog.tsv` holds the criteria learned from
code that could not be judged. The first timing on a CPU has no record to compare with: run `record` once.
