# A transfer between two stacks

`transfer` asks `allowance` how much room remains in a compatible stack. Each Moment contains three bytes
in the order **stock, held, request**. The domain is 0 through 64. For arbitrary Echo inputs each byte is
reduced modulo 65, missing fields are zero, and extra bytes have no effect. The result is the two final counts.
The four named Moments start the experiment. Six learned cases are stored with the oracle identity in `echo.bin`.

A new chest is created per question. The local server supplies the stack limit, withdrawal and remaining stock.
The adapter caps the request by available room and combines the returned items with the held stack.
This last policy belongs to the experiment. Player interaction, multiple slots, item types and mods are outside it.

The third capsule, [matrix](capsules/matrix/matrix.c), calls the two linked functions across the whole domain.
It emits a pair of native 32-bit counts for each input. Its offline judge checks the output row by row,
including a full output device and a final buffered write that does not fit. The storage test puts all
three capsules in a temporary repository. Local validation passes. Release validation remains open for
cross-platform runs, performance records, mutation evidence for allowance and additional matrix checks.

## Reproduce from the Capsule C root

```sh
bash tests/storage.sh
export JAVA_HOME=$HOME/.local/share/jdk/21
export WORLDLINE2=$HOME/work/Worldline
T=examples/storage/capsules/transfer
./capc moment "$T" examples/storage/moments/*.moment
./capc echo "$T" --audit
python3 examples/storage/exhaustive.py
bash examples/storage/cycle.sh
```

The first command uses only the C tools, Python and the checked-in answers. The others require the user's
local server JAR with the checksum in [java.sh](capsules/transfer/oracle/java.sh). The exhaustive comparison
also needs the locally built mapped server. No game, game code or class files are included.

## Experiment

Three deterministic roles run as separate processes. The implementer generates a candidate that refuses
partial requests and a frozen evaluation set. The investigator gets just the candidate and writes new
answers in a disposable graph. The controller checks the protected file hashes, audits the proposed
answers directly, scores the withheld variants, then discloses survivors for directed searches.
The optimizer compares the loop, the candidate and a bulk move. The original tree stays unchanged.
These are scripted roles, with no LLM, no separate OS credentials and no automatic promotion.

In the first run, a reduced input of (9, 45, 45) distinguished the candidate. The JVM returned (0, 54).
That first discovery left detection of the 12 withheld variants at 5/12. After disclosure, five directed
searches brought it to 12/12. That second score measures regression coverage. A rerun found a different
first witness and reached 8/12 before disclosure. A fixed seed does not fix worker scheduling.

The exhaustive script tested all 274,625 triples against the original and mapped implementations twice each,
then checked the loop and bulk versions under Clang and GCC. The four C builds agreed on this domain.
CBMC checks conservation, bounds, demand and a maximal transfer under the assumptions in
[prove.c](capsules/transfer/prove.c). The proof includes the linked allowance body. A change in that
dependency invalidates the proof even if all ten recorded examples still match.

One Linux x64 Lab run measured about 22 ns per loop call and 2 ns per bulk call on its fixed input mix.
The faster idea stays in the Lab. A cycle exits 2 when the full check lacks cross-platform execution evidence.
No end-to-end game performance follows from these timings.
