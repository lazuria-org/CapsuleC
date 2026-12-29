# Capsule C

Declared criteria for C. Agents write the code, the harness decides what survives.

See [agent guidance](AGENTS.md) for the C skills and [paired evaluations](evals/README.md) for testing changes.

Early draft. The idea and its limits are in [SPEC.md](SPEC.md).

```sh
./capc fast capsules/face_masks        # on every save: TinyCC, reference, properties
./capc watch capsules/face_masks       # the same, each time the file is saved
./capc check capsules/face_masks       # adds sanitizers, 5 targets, stack, proof and timing (--json)
./capc calibrate capsules/face_masks   # every broken example must be rejected for its own reason
./capc mutate capsules/face_masks      # breaks the code one token at a time
./capc shape capsules/face_masks       # every decision must change an answer or save time
./capc shape capsules/face_masks --with FILES  # which of these situations would show the decisions nothing shows yet
./capc echo DIR                       # explore situations and ask the oracle
./capc order DIR                      # compare pinned answers under different worker histories
./capc tasks examples/reduce_tile     # inspect byte ranges and compare real concurrent runs
./capc evolve examples/reduce_tile    # search kernel, layout, team size and scheduling
./capc echo DIR --audit               # recheck every recorded answer without writing
./capc echo DIR --propose NEW_DIR     # reissue unchanged answers for review under a new oracle
./capc holdout DIR reserved/*.c       # compare the baseline with the learned echoes
./capc echo DIR --against missed.c    # after scoring, target a surviving variant
./capc record capsules/face_masks      # keeps better records: time on this CPU, stack, unnoticed defects
./capc time capsules/face_masks        # only the timing of `check`
./capc build DIR OUTPUT                # share unchanged objects across worktrees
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

## Parallel tasks

The [task guide](docs/tasks.md) walks through a 4×4 reduction, the memory contract,
the bounded worker pool and a search with a separate confirmation seed. A capsule
opts in through `task.tsv`. Install Clang 18 and the LLVM 18 development tools for
this profile and for the self-check. Ordinary capsules keep their existing dependencies.

For program builds, `CAPC_BUILD_TRACE=1` prints each cache hit, compilation and link.
The [build cache](docs/tasks.md#incremental-builds) defaults to 64 MiB of objects in RAM.

## Check the harness

Run `./capc self` on Linux x64 with the C tools above, GCC, Git, Python 3 and a JDK 21 at `JAVA_HOME`.
This checks the harness layout, compiles with both C front ends, runs the suites and calibrates the face-mask judge.
No game files are needed. `./capc bench` measures the **committed** runner in a temporary clone with ten worktrees.
It reports the first verdict with an empty runner cache, 50 edits, TinyCC time, and the change in allocated
checkout bytes. It does not measure physical SSD writes or game hot swapping.

`./capc repo ROOT` permits an explicitly incomplete local result for missing platform, proof and budget evidence.
An unanswered Echo blocks the local check. `./capc repo ROOT --release` exits 2 on any remaining unknown, or 1
for a violation. The command never publishes anything.

## Moments and the JVM queue

A Moment is a named file of raw input bytes, up to 64 KiB. Its capsule defines the encoding.
`./capc moment DIR FILE...` runs the linked C implementation and asks the direct oracle for each answer.
Use `--save NEW_FILE` before the input names to build a new evidence file for review. Existing files cannot be
overwritten. See [the storage experiment](examples/storage/README.md) for the three roles and the measured results.

For trusted, repeatable Java adapters that reset state between requests, use [the queue](jvm/README.md).
Each worker retains one JVM. Whole game sessions still run separately in Worldline.

## Deterministic kernels

For a library with recorded oracle answers, run `./capc order DIR --json`.
The full check and the Lab's final full evaluation include this criterion.
The normal edit loop still plays just the forward order. See
[replaying independent situations](SPEC.md#replaying-independent-situations)
for the precise scope. The processes have separate address spaces.

When a contract needs Java integer semantics, include
[`<capsule_c/java_int.h>`](include/capsule_c/java_int.h). The functions
are ordinary C inline functions. Pass `-I/path/to/capsule-c/include` to
an external compiler. No JVM or Capsule C runtime ships with the kernel.

```c
int32_t section = cap_jint_shr(-17, 4);   /* -2 */
int32_t wrapped = cap_jint_add(INT32_MAX, 1);
cap_jlong_division d = cap_jlong_divrem(INT64_MIN, -1);
/* d.ok == 1, d.quotient == INT64_MIN, d.remainder == 0 */
```

Both `cap_jint_` and `cap_jlong_` provide `bits`, `add`, `sub`, `mul`,
`shl`, `shr`, `ushr`, `divrem` and `from_double`. Check `ok` before
using division results. Zero divisors set it to zero. The caller decides
how to report the error. See [the JVM comparison](tests/arithmetic.sh).
