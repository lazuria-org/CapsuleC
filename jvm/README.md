# Shared Java answers

Use JDK 21 and a trusted adapter. For the Worldline comparator, set `WORLDLINE2` to the source checkout.
The second path below is relative to the Capsule C checkout.

```sh
D=../worldline3/capsules/diff
./capc queue "$D" identity
./capc queue "$D" worker 60 &
./capc queue "$D" worker 60 &
ticket=$(./capc queue "$D" submit my.moment suspect)
./capc queue "$D" get "$ticket"
./capc echo "$D" --queued --seconds 2
./capc echo "$D" --audit
```

- A worker drains the queue, then exits after the specified idle seconds. Zero drains immediately.
  The priority order is `suspect`, `novel` (default), `sample`. Submitting an existing input can raise its priority.
- A ticket contains the oracle namespace and the input digest. `get` writes the raw answer, or exits 2 with a
  diagnostic for pending, damaged or wrongly addressed evidence. Echo waits up to 60 seconds for replies.
  A direct audit bypasses stored answers. Run it before reviewing any proposed evidence.
- The key covers the adapter, bridge, launcher, JDK metadata and executables, declared Java source roots and JAR.
  Matching worktrees share the same compiled classes and replies. Results include an integrity check tied to
  the question and namespace. No signatures or protection from a malicious local writer are implied.
- The queue persists under `$XDG_CACHE_HOME/capsule-c/jvm` or `~/.cache/capsule-c/jvm`. There is no automatic
  eviction. Set `CAPC_JVM_CACHE` to a shared directory in RAM for temporary runs. All workers and clients
  must use the same path. The transient batch directory defaults to `/dev/shm` and accepts `CAPC_JVM_TMP`.
- Each worker takes file locks on up to 256 pending questions, validates the reply identity and all frames,
  publishes each answer atomically and removes the pending input. An interrupted job can run again.
  Only idempotent, independent questions are suitable. A killed process can leave unreferenced scratch files.

## Adapter contract

`oracle/java.sh` is trusted Bash loaded by the launcher. Set `name` and `main`. Place the Java entry point in
`oracle/MAIN.java`. Optionally set `classpath` to one local JAR and `sourcepath` to a colon-separated path,
with every source directory listed in the Bash array `deps`. Include the JAR identity in `name` when applicable.
The adapter receives paths to the input and output followed by the base identity. Write the identity with
`, java VERSION` appended and one nonempty answer per input. All frames have a little-endian 32-bit length.
See [ChestOracle.java](../examples/storage/capsules/transfer/oracle/ChestOracle.java).

The adapter must create fresh per-scenario state and avoid mutable process globals. Bytecode reuse alone does
not establish equivalence to a complete game session. The C runtime and offline evidence replay need no JVM.

## Parallel searches

On Linux with Clang and libcrypto.so.3 installed, use a fresh output directory
outside the source graph. The command accepts a capsule path, an output path,
1 to 8 lanes and 1 to 86400 seconds of exploration per lane.

    ./capc chambers "$D" /dev/shm/independent-01 2 2

Each lane gets its own copy of the capsule's parent tree, seed and log.
The C coordinator starts one queue worker per lane and waits for every
search and its direct audit. A shared queue lets workers lease pending
batches regardless of which lane requested them. Inspect proposed echoes
in the lane directories before deciding what to keep. The source graph
stays unchanged. A search time budget excludes setup, mutation and audit.

The [native queue](../src/queue.c) owns tickets, priority, leases, framing,
receipt validation and publication. The [host](OracleHost.java) loads the
adapter once per worker. A batch that stops answering for 90 seconds
terminates the worker and releases its leases. Use isolated processes for
stateful oracles. A warm JVM is appropriate only when each request resets
all relevant state. The v2 namespace separates this host from older caches.
The launcher checks the class manifest before use. A cold request can
invoke javac, while warm submit and get operations need no JVM process.

Run `bash tests/queue.sh` from the repository root for contention, interruption,
source invalidation, corrupt answer and damaged bytecode controls.
