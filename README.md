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
./capc echo DIR                       # explore situations and ask the oracle
./capc echo DIR --audit               # recheck every recorded answer without writing
./capc echo DIR --propose NEW_DIR     # reissue unchanged answers for review under a new oracle
./capc holdout DIR reserved/*.c       # compare the baseline with the learned echoes
./capc echo DIR --against missed.c    # after scoring, target a surviving variant
./capc record capsules/face_masks      # keeps better records: time on this CPU, stack, unnoticed defects
./capc time capsules/face_masks        # only the timing of `check`
./capc build DIR OUTPUT                # builds a program
./capc repo ROOT                       # judges a repository made of capsules, and the rules between them
./capc lab capsules/face_masks         # judges and times every idea in lab/ at once (--prove, --live, --judge-only, -j N)
```

Runs on Linux x64 (WSL included) with Clang. TinyCC and CBMC are read from `CAPC_TOOLS`, by default
`~/.cache/capsule-c/tools/root`. Exit codes: 0 pass, 1 fail, 2 inconclusive.

`face_masks.c` is free to change. Everything else in a capsule judges it: [what each file is](SPEC.md#3-a-capsule).

The Lab explores implementations. The [Echo Chamber](SPEC.md#10-echo-chamber) explores situations. Supply a judge
with an `answer` function, starting examples or `cases.bin`, and `oracle/ask.sh`. Saved answers in `echo.bin` also
apply to Lab ideas. Run `bash tests/echo.sh` and `bash tests/echo_evidence.sh` to exercise the example in
`tests/echo_words`, including a change of oracle and simultaneous writers.

A capsule declares dependencies by including their `capsule.h` files. `catalog.tsv` holds the criteria learned from
code that could not be judged. The first timing on a CPU has no record to compare with: run `record` once.

Tests of the harness itself: `for t in tests/*.sh; do bash $t; done`.
