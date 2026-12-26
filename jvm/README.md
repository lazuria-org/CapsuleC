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
