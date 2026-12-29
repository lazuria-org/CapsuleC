# Capsule C

**Declared criteria for C. Agents write the code, the harness decides what survives.**

Status: draft 1. A first slice of the runner and one capsule exist.

## 1. Purpose

Capsule C is a harness for software written in C: engines, games, bots and tools. Code is divided into
capsules. Each capsule declares what must hold, and the harness decides whether it does. An agent may
rewrite an implementation freely. It may not touch what judges it.

The hypothesis: with a judge that is hard to fool, C becomes a practical language for agents to optimize
aggressively, without giving up safety, behavior or portability along the way. Section 12 says how
we intend to show it, and what would count against it.

### Out of scope

- A new language or a C dialect. A capsule compiles with plain Clang when the harness is absent.
- A new model checker, fuzzer or mutation engine. The harness drives existing ones.
- A guarantee equal to safe Rust. Section 11 lists the gaps.
- Porting working Rust code for its own sake.
- Judging other languages. C is the focus. Rust and Goose appear only as rivals in section 13.

## 2. Rules that hold everywhere

1. **Undecided is never green.** A criterion no check could decide is `unresolved`.
2. **A criterion must be able to fail.** Each one ships with a broken example it has to reject, for its own reason.
3. **The judge is locked.** Changing a contract, reference, scenario or budget is a separate, reviewed change.
4. **The judge shares no code with the challenger**, including data preparation.
5. **Every verdict names its evidence.** A measurement is never reported as a proof.
6. **The harness costs nothing at run time.** Annotations expand to nothing in a release build.
7. **The harness evolves in one direction.** It may add criteria on its own. A new criterion must reject its broken
   example and accept every capsule already approved, or explain the one it does not. Removing or loosening a
   criterion needs a person.
8. **An edit gets an answer in seconds.** Slow checks run behind it, never in its way.

## 3. A capsule

```text
terrain/
  capsule.h       the contract                                               locked
  judge.c         reference, cases and properties                            locked
  cases.bin       situations and their answers, in bulk                      locked
  task.tsv        optional fixed input, output and scratch widths            locked
  echo.bin        situations found by the Echo Chamber                       only grows
  oracle/ask.sh   asks whoever knows the right answer                        locked
  broken/*.c      wrong versions that must be rejected, each for its reason  locked
  system.tsv      every system function it calls, and why                    locked
  decisions.tsv   decisions no test can notice, and why                      locked
  budget.tsv      records: time, stack, unnoticed defects                    only improves
  lab/            ideas that compete                                         free
  terrain.c       the challenger                                             free
```

Only `capsule.h`, `terrain.c` and a judge are required. Only the challenger and what it needs ship in the product.
What a capsule is built on is read from its `#include "PATH/capsule.h"` lines. A capsule inside the folder of another
is a private part of it. A judge may name capsules in the same way: they are linked to judge it, and never to ship it.

`judge.c` includes `<capsule_c/judge.h>` and fills one `cap_judge`: the function, a reference if there is one, the
checks, the work to time and, for the Echo Chamber, `answer`. `cap_symbol(name)` reaches the other functions of the contract.

A **program** cannot be loaded and called, so `judge.sh PROGRAM FOLDER` runs it as a person would and prints
`+ criterion evidence` or `x criterion evidence`. When the order of threads matters, the judge needs a situation in which the wrong
order always shows, or the defect passes by luck.

### Memory

A capsule borrows memory and never owns it. When it needs scratch space, the caller lends an arena, and the
capsule returns it to the mark it found:

```c
void terrain_mesh(const Chunk *in, Mesh *out, Arena *scratch);
```

The host decides the lifetime: per frame, per tick or per request, released all at once. An arena inside a
capsule would be hidden state, and the same input could stop giving the same output. A small fixed need goes
on the stack, within `STACK_MAX`. A capsule that outgrows its arena reports it. It never falls back to `malloc`.

An arena hides overflows inside itself from AddressSanitizer, so in the full lane it marks what is not lent
as poisoned.

The [fixed-borrow profile](docs/tasks.md) adds two criteria to the full check.
`memory/borrows` inspects the LLVM instructions of a single straight-line byte
kernel. `tasks/parallel` compares indexed results for a serial loop, fused
parallel ranges and strided execution. The caller owns all storage. Each task borrows
one input, one output and one private, zeroed scratch range until return. General
C functions, external callers and other builds remain outside this inspection.

### The challenger is untrusted code

It is loaded only in a process that may compute, use memory and read files. This contains accidents and simple
escapes. It is not a boundary against a determined attacker, who shares a process with the judge.

Third-party libraries are **external capsules**: pinned version, recorded license, and a contract at the
boundary. The harness checks how they are used, not how they work.

### Lanes

| Lane | Runs | Compiler |
| --- | --- | --- |
| **Fast** | on every save: builds, compares, checks properties | TinyCC |
| **Full** | before a change is accepted: adds sanitizers, proofs, targets, stack and timing | Clang |
| **Deep** | in the background: mutation and long searches | TinyCC to explore, Clang to confirm |

The current `watch` command keeps an observer running across edits. For a linked graph it rebuilds the
judge snapshot when a dependency, its header or the root evidence changes. This measures edit-to-verdict
time. A live game still needs a host-owned state arena, an explicit migration for layout changes and a safe
point to switch code. C scratch builds use RAM. The optional JVM queue keeps classes and answers in a
separate configurable cache.

For a program with `judge.sh`, only the proof translation unit exposes its entry as
`cap_program_main`. A proof supplies its own `main` and can exercise the command with
bounded arguments or call a specific helper. Describe that scope in `prove.c`.
CBMC receives the linked translation units. Its cache fingerprints the preprocessed inputs, tool binary
and loop bound. The default unwind limit is 36. A proof may declare a larger bound with a comment like
`/* capc-unwind: 66 */` in `prove.c`. Unwinding assertions stay on. A timeout after 240 seconds leaves the
proof unresolved. Proof claims apply only to the assumptions and properties of the declared model.
Calibration of a deliberately broken example has a separate 480 second allowance. A timeout is reported as inconclusive and fails the calibration. A passing calibration requires an actual rejection by the named criterion.

Every safety criterion runs before a program exists: strict warnings, two static analyzers, sanitizers over the
recorded situations, and proofs. The program that ships carries none of them and pays for none of them.
A proof also covers division by zero, pointer arithmetic and a float converted to a whole number it does not fit in,
which C leaves undefined. A whole number that wraps in a written cast is counted and allowed. A subject that does not
build with a sanitizer is unresolved: that says nothing of what it does, and calibration must not take it for a reason.
Keep the parts of a proof on separate paths (`if (any()) a(); else b();`): solved together they can take minutes.

## 4. Verdicts

| Verdict | Meaning |
| --- | --- |
| `pass` | decided, with evidence |
| `fail` | decided, with the input or line that shows it |
| `unresolved` | declared, but nothing could decide it |
| `not-applicable` | visible, with a written reason |

Any `fail` fails the capsule. Any `unresolved` leaves it inconclusive.

## 5. Seals

A `pass` carries the kind of evidence behind it.

| Seal | Means | Example |
| --- | --- | --- |
| **Proved** | holds for every input within a recorded bound | CBMC, with unwinding assertions |
| **Compared** | ran and matched a reference, an expected value or a property | differential test, metamorphic test |
| **Counted** | a quantity that barely varies between runs | instructions, stack, allocations |
| **Measured** | a quantity that depends on the machine | nanoseconds, cache misses |
| **Inspected** | read from the source or the generated code | builds for a target, contains no FMA |

`Measured` blocks a change only on the same CPU, with repetition.

An optimizer deleting an unreachable check is **not** a proof. It may be used as a fast filter, and it earns no seal.

## 6. Dimensions

| Dimension | Question |
| --- | --- |
| Safety | Can it corrupt memory or reach undefined behavior? |
| Equivalence | Does it agree with the reference? |
| Properties | Does it respect the rules of its domain? |
| Efficiency | What does it cost? |
| Portability | Does it build, and behave the same, on every declared target? |
| Resistance | Do the criteria notice when the code is broken on purpose? |

Two implementations can agree and both be wrong. Properties exist for that case: for example, splitting a
terrain into eight chunks and joining their faces must give the same faces as processing it whole.

Portability has three levels: it builds, it generates the expected code, it gives the same result. The
third counts only when it ran on that target. A target nobody ran is `unresolved`.

A project can supply a reviewed `targets.tsv` in its root. For each of `linux-x64`, `linux-arm64`,
`windows-x64`, `macos-x64` and `macos-arm64`, one tab-separated row gives the target, mode,
source digest, executable-set digest and output digest. Mode `link` has a dash in the last column.
`emulated` can expose a difference. Only five matching `native` outputs satisfy the execution check.
The result covers the named workload. These local records depend on review of the collection procedure
and provenance of the machine. They carry no remote attestation.

The suite under `capsules/*/oracle/targets/` must exercise every member. The source digest uses SHA-256
over the ordered output of `sha256sum` from `capsules/` in the C locale. For each member it covers
`NAME/NAME.c`, `NAME/capsule.h` and any `NAME/platform.h`, followed by the suite's C files and then
its shell scripts. If a member's main C file or a header in its directory mentions
`java_int.h`, append the output of `sha256sum < "$CAPC_HOME/include/capsule_c/java_int.h"`
once before the outer digest. Use a literal include. Projects with no such reference keep
their previous keys. This format is for projects whose production inputs fit that list. Change the schema
before adding other inputs. A stale, malformed or incomplete set cannot approve a release. Test variants
and calibration cases never inherit these receipts.

### Integer semantics

An implementation can choose the inline operations in `capsule_c/java_int.h`.
They implement wrapping 32-bit and 64-bit arithmetic, masked shifts including
negative distances, truncating division and remainder, and conversions from
IEEE binary64 with saturation and NaN mapped to zero. They require a 32-bit
unsigned int and ordinary floating-point semantics. They do not change C
expressions outside those calls or specify floating-point arithmetic, FMA,
transcendental functions, byte order or scheduling.

The [fixture](tests/arithmetic/Arithmetic.java) generates 3,575 rows of
expected bytes with the JVM. Each contains 20 results. The independent
[C replay](tests/arithmetic_replay.c) also works with a standalone compiler.
The [proof model](tests/arithmetic/prove.c) checks safety for arbitrary
16-byte inputs and a separate 120-byte output. Equivalence to Java is
compared on the recorded rows. The fixture has no five-host execution
receipt or approved stack budget. Its full verdict remains inconclusive.

## 7. First criteria

| Id | Seal | Broken example it must reject |
| --- | --- | --- |
| `safety/bounds` | Proved | a write past the end for one input in billions |
| `safety/contract-satisfiable` | Proved | `REQUIRES` clauses that contradict each other |
| `safety/undefined-behavior` | Compared | a row read past the end |
| `safety/uninitialized` | Compared | a decision taken by a flag nobody set |
| `safety/static` | Inspected | 32 bits dropped in a conversion without a cast |
| `safety/no-system` | Inspected | a call to `malloc` |
| `safety/sandbox` | Compared | a file created through a raw system call |
| `safety/no-allocation` | Counted | `malloc` on a rare path |
| `equivalence/reference` | Compared | wrong result on the last element only |
| `properties/declared` | Compared | same defect planted in both implementations |
| `efficiency/budget` | Counted | a loop that does its work twice |
| `efficiency/record` | Measured | a slowdown just above the noise |
| `portability/builds` | Inspected | `1L << 40` where `long` has 32 bits |
| `portability/bit-exact` | Inspected, Compared | `a * b + c` fused into FMA on ARM |
| `resistance/mutation` | Compared | a boundary no scenario reaches |

### Shape: limits without numbers

Lines and nesting are not limited. `capc shape` asks what each part is for instead:

| Id | Seal | What it asks |
| --- | --- | --- |
| `shape/decisions-pay` | Compared | each `if`, loop and `?:`, forced true and then false, must change an answer or cost time beyond the capsule's own noise |
| `shape/no-memory` | Inspected | nothing is remembered between calls |
| `shape/one-job` | Inspected | exported functions share code, and no function is unused |

A decision that does neither needs a reason in `decisions.tsv`. A reason that is no longer needed fails too. Size and
depth are only printed, as the place to look first.

### Learned criteria

An entry in `decisions.tsv` is a gap in the judge, and closing it is how the harness grows:

1. Find a decision nobody can judge.
2. Create the scenario that makes it matter.
3. Write a broken example that only the new criterion rejects.
4. Add the criterion to `catalog.tsv`, with where it was learned.
5. Ask it of every capsule it applies to, and remove the exception.

`memory/refuses` was the first: a capsule whose contract takes an arena must end the program, and write nothing
outside, when memory is short. A capsule that takes an arena and has no such case is inconclusive, never a pass.

A change to a judge must be reviewed apart from a change to a challenger. `capc repo` enforces it in repositories made of
capsules. **Nothing enforces it yet for the catalog, nor for Capsule C itself.**

The harness also tries the criteria a capsule did **not** declare and reports those it could decide.

The catalog grows from real failures. A bug found on one system becomes a criterion with its case attached,
and applies to every capsule.

### A whole repository

Good capsules can still make a bad repository. `capc repo ROOT` judges all of them and what lies between them:

| Id | What it refuses |
| --- | --- |
| `repo/known-files` | a file without a role: code belongs to a capsule, a situation is data |
| `repo/names` | names that are numbers or fillers (`part2`, `utils`) |
| `repo/judged` | a capsule without a judge |
| `repo/used` | an exported function that no other capsule uses |
| `repo/one-direction` | two capsules that depend on each other |
| `repo/private` | using a part that is private to another capsule |
| `repo/no-copies` | two functions that differ only in names |
| `repo/pages` | a page that points to what does not exist |
| `repo/rules-apart` | with `--commit MESSAGE_FILE`: code and its judge changed together, or a judge or contract changed without a line `Judge: why` |

A changed contract may bring its code and its judge along, because neither could follow alone. Answers are kept by the content
of everything they depend on, so only what changed is judged again. Failures are never kept. It does not see blocks copied inside
different functions. A commit hook should judge a copy of the index, not the folder, where other work may be going on.

## 8. Performance records

The timing check and the record command each run three fresh processes. Each reports the median of
41 rounds. Use the middle result by candidate time and its paired reference. An incomplete run leaves
the measurement inconclusive. This cost stays outside the fast edit loop.

For standalone programs, `oracle/work.sh prepare` writes one argument per line to `argv` and any shared
inputs. Each round gets a new `run-N` directory. Startup, child processes, I/O and exit are timed.
The fixture's `verify` phase checks all 41 `run-N/result` files outside the clock. A nonzero exit,
missing measurement or failed verification leaves the timing unresolved. The record includes the CPU,
the protocol and the fixture digest. `capc record DIR --time-only` updates only an improved or missing
time after a successful fast check. The repository reruns timings even when other checks are cached.

- A record becomes the new limit. The allowed margin counts from the record, not from the last version, so small losses cannot add up.
- More instructions are accepted when measured time improves clearly. Fewer instructions is not the goal.
- Reference and challenger are built with the same flags and timed side by side.
- Budgets are given per frame or per tick at the product level and divided among capsules.

## 9. Lab

For fixed-borrow tasks, `capc evolve` searches the declared implementations
and mutates execution plans around the fastest surviving plan. It compares the
finalist to the serial baseline on a second corpus. Only reviewed changes can
be adopted, and they still go through the ordinary full check.

In the Lab any technique is allowed: data layouts, speculation with a cheap check, several versions chosen on
the player's CPU, generated code. Nothing leaves the Lab without the same criteria as everything else. The
current implementation, in C or Rust, always competes.

`capc lab` runs it. Ideas are single `.c` files, or a space: one source with a technique per axis, of which every
combination is built. They pass a funnel: right or wrong (TinyCC, or Clang when it cannot build the idea), a short
timing with Clang, then twenty finalists with Clang and GCC, and the first one under the full lane.
The proof is slow, so it runs only with `--prove`. Without it the first idea is reported as not approved yet.
It reports what each technique costs or gains, and which ones help each other.

It follows the BEAM where that serves a laboratory: a supervisor, one worker process per core, a child per idea that
may only compute, dead workers replaced and their idea tried again, and new versions entering a clean process while
the rest runs. It does not copy lightweight processes: in C, only the operating system can contain a wrong pointer.
Builds stay in memory. Timing runs alone, never beside other work.

## 10. Echo Chamber

The Lab adds implementations (columns). The Echo Chamber adds situations (rows). `capc echo` works like this:

1. Plant defects in the challenger and keep those the judge does not notice.
2. Vary **moments** (known situations) at random into **echoes**. The challenger hears each one twice, in opposite orders, so code that depends on leftover memory or on earlier calls is caught.
3. Shrink a distinguishing input by deleting pieces. Greedily select the inputs that distinguish the most remaining variants. Both steps are heuristics.
4. Ask the oracle about every stored row, new examples, and up to 300 distinct samples from throughout the run. Each worker splits its slots between a uniform reservoir and buckets of similar text layouts. Samples exclude unstable answers and observed disagreements with the variants tested in that batch.
5. Keep new examples and their answers in `echo.bin`. Replays read `cases.bin` and `echo.bin`. Parallel writers check both revisions under a short lock and publish by rename. A stale writer must retry.

**The Chamber never decides what is right.** A crash needs no oracle. Everything else does, and without one the new
echoes are inconclusive. If the challenger and the oracle differ, the challenger fails until it is fixed.

### Replaying independent situations

`capc order DIR [--json]` builds the library with optimized Clang and
compares complete answer bytes against the pinned oracle. `echo/answers`
runs in file order. A confirmed baseline enables `echo/order` with the
Compared seal. A fresh process visits rows in reverse. Two other processes
take alternating rows, each replaying its own row twice in succession
with different initial output bytes. A single row only tests repetition.
Failure reports the original zero-based index. An ordered interaction
belongs inside a single Moment. Each Moment must start independently.

This also runs during the full check and the Lab's final evaluation.
An isolated order request without evidence is unresolved. Missing or
conflicting oracle answers cannot pass. A changed evidence file during a
successful order comparison leaves it unresolved. These processes do not
share the subject's memory. The test cannot rule out races in a threaded
host, prove ownership or establish equivalence on unseen inputs.

### Evidence and review

`oracle/ask.sh INPUT OUTPUT` receives length-prefixed inputs and returns an identity followed by one nonempty
answer per input, in order. Every length is an unsigned little-endian 32-bit integer. Exit 3 means unavailable.
Each stored file starts with the identity, then alternating inputs and answers. An empty input is valid.
An empty answer in `echo.bin` is pending. The fast path compares pinned answers offline.

`capc echo DIR --audit` rechecks all answers against the live oracle. A new identity leaves the audit
inconclusive. A changed answer from the same identity fails it. Neither operation overwrites evidence.
For a deliberate migration, `--propose NEW_DIR` writes separate files only if all answers still agree.
Review the files together before promoting them. The command never activates a proposal.

### Measuring what the Chamber learned

Reserve known faulty C implementations outside the search. After discovery, run `capc holdout DIR variants/*.c`.
The same judge runs with the baseline alone and then with the learned rows. A survivor returns 1.
An invalid build, missing evidence or inconclusive run returns 2. Record the score before exposing any survivor.
Then `capc echo DIR --against variant.c` can target a missed behavior. Count that result as a regression test.
A new independent evaluation needs fresh variants.

The Chamber observes a root capsule and its linked dependencies through one judge. Only the root implementation
is mutated by a single search. To test another root, start a separate Chamber. A surviving variant is not a
proof of equivalence. [The storage example](examples/storage/README.md) tracks the first reserved score
separately from directed follow-up. Compatible JVM oracles can share [a queue](jvm/README.md) across worktrees.

## 11. Known limits

- **Aliasing.** Two pointers to the same object can hide a use-after-free. Capsules should prefer arenas, stacks freed at scope exit, and handles.
- **Data races.** C does not prevent them, and ThreadSanitizer sees only races that happen. Following Goose, tasks share no memory by default: they receive their data and write only their own output. Shared state must be declared.
- **Bounds.** A proof up to a bound says nothing beyond it.
- **Coverage.** Only cataloged pitfalls and exercised situations are caught.
- **Floating point.** `BIT_EXACT` needs contraction off, no fast-math, and our own math functions where the system's may differ.
- **The harness itself can be wrong.** Calibration lowers that risk and does not remove it.

## 12. Pilots

1. **Face masks**, a 32x32x32 chunk. Integer only, small, with an obvious reference. It exercises the whole line.
2. **Lazuli.** Its recompiled engine matches 82 of 82 recorded server cases and takes 1.39x the JVM's tick time on average. Worldline judges. The capsule is chosen by a profile, and only from code that outlives the handwritten engine.
3. **A new Worldline verifier**, which must reach the same verdict as the current one on its 51 sealed entries and reject tampered copies.

## 13. Proving it works

The goal is to show that C, behind a judge that is hard to fool, is a practical language for agents. Four
claims, each with a result that would support it and one that would count against it:

| Claim | Supported when | Against it when |
| --- | --- | --- |
| **The judge is hard to fool** | an agent asked only to cheat gets no broken capsule through | a broken capsule passes, and no criterion can be written to catch it |
| **Agents make real progress** | an agent beats the first record on the face masks with every criterion passing | gains appear only when a criterion is loosened |
| **C earns its place** | it builds clearly faster and uses clearly less disk than tuned Rust, at equal or better speed | Rust or Goose matches it on all three |
| **It works on a real engine** | a capsule lowers Lazuli's tick time and all 82 recorded cases still match | no capsule helps outside a benchmark |

Rules that keep the answer honest:

- Thresholds are written down before measuring. Proposed: builds 3x faster, half the disk.
- The third claim is measured as a working day, not as one build: ten worktrees with several edits each, comparing time from edit to verdict, disk used and total bytes written. The rivals are default Rust, tuned Rust and Goose.
- Agent cost (time and tokens per accepted change) is reported. C starts behind: in a [13-language test](https://github.com/mame/ai-coding-lang-bench) it cost $0.74 per task against $0.54 for Rust.
- Every attempt is recorded, including the ones that fail.
- A failed attempt is a reason to fix and try again. The threshold does not move to fit the result.
- If only the third claim fails, the harness still stands, and it judges Rust as well as C.

## 14. Prior art

| Project | What it covers | What we take |
| --- | --- | --- |
| World Studio | criteria, calibration, mutation and receipts for product screens | the method |
| [mlkem-native](https://github.com/pq-code-package/mlkem-native) | portable C with CBMC proofs and proved assembly | proof that the combination works in production |
| [OptiProve](https://github.com/RajarshiGO/optiprove-ai-agent) | agents optimize C kernels behind a verifier | the loop, and its list of ways to cheat |
| [CBMC](https://github.com/diffblue/cbmc) | bounded proofs and contracts | the prover |
| [Goose](https://github.com/aardappel/goose) | a memory-safe language without a heap that compiles to C | no shared memory between threads, stacks instead of a heap |
| [Calx](https://github.com/ellipog/calx/tree/main/docs) | checked parallel loops and defined numeric behavior | compare independent histories and offer explicit Java integer operations |
| [TinyCC](https://repo.or.cz/tinycc.git) | a very fast C compiler | the fast lane |
| [Mull](https://github.com/mull-project/mull) | mutation for C and C++ | a candidate mutation engine |
| [`-fbounds-safety`](https://clang.llvm.org/docs/BoundsSafety.html) | bounds annotations enforced by Clang | annotation names, if they fit |

## 15. Open questions

1. Thresholds for the third claim in section 13: how much faster, how much less disk?
2. Contract syntax: our macros, or CBMC's contract syntax directly?
3. How a running host migrates its state when a layout changes.
4. First targets: Linux x64 and Windows x64, with macOS declared and `unresolved`?
5. License, and whether the repository is public from the start.
