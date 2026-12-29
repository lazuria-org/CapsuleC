# Parallel tasks

A task transforms one fixed-size record. The worked example reduces sixteen
brightness samples to four values. This is a useful small operation for an
image pyramid. The example measures a CPU batch in memory. It makes no
prediction about a renderer, GPU, streaming throughput or frame times.

## Run the example

Run on Linux x64 or WSL with Clang 18, opt-18, llvm-config-18, llvm-link-18
and the LLVM C headers. See the [README](../README.md) for the rest of the toolchain.

```sh
./capc tasks examples/reduce_tile --json
./capc calibrate examples/reduce_tile
./capc evolve examples/reduce_tile
./capc lab examples/reduce_tile --prove
./capc check examples/reduce_tile
```

The task command exits 0 when both criteria pass. A declared violation exits 1.
Unavailable tools, a missing reference or an incomplete run leave the result
inconclusive with exit 2. A full check still needs separate platform receipts
and performance records. Calibration requires both planted defects to fail for
their own reasons. The input writer can compute the correct answer while
violating ownership. The rounding mutant stays inside its ranges while
producing the wrong answer.

## Declare the contract

Write one tab-separated row in [task.tsv](../examples/reduce_tile/task.tsv).
The fields are version, input bytes, output bytes and scratch bytes. Each
width must be between 1 and 4096. All byte patterns must be valid inputs.

```text
task-v1	16	4	4
```

The [header](../examples/reduce_tile/capsule.h) declares a function named
after its folder. The [judge](../examples/reduce_tile/judge.c) supplies an
independent reference of the same type and exports its own expected widths.
The runner checks those widths before calling the reference. The reference
must fill all output bytes. Keep it independent of the candidate.

```c
void reduce_tile(const unsigned char *input, unsigned char *output,
                 unsigned char *scratch);
const cap_widths capsule_task_widths = {16, 4, 4};
```

The inspector reads Clang IR after local SSA promotion, before ordinary
optimization. It accepts one straight-line function with integer operations,
fixed forward byte offsets, byte loads from input or scratch, and byte stores
to scratch or output. It requires a store to every output byte. The IR that
passes inspection is linked with a generated loop using the declared record
widths. Clang optimizes the combined bitcode at O3. Globals, calls, assembly,
address conversion, dynamic offsets and unsupported operations are rejected.
A profile rejection can describe a safe program outside this subset.

This inspection covers the task artifact only. It cannot check a caller's
claim about its allocation, all C undefined behavior, or whether a function
compiled with different flags behaves identically. Keep the full checks and
[bounded model](../examples/reduce_tile/prove.c) separate.

## Use the runtime

Link [pool.c](../src/pool.c) with C11 and pthreads. The
[public API](../include/capsule_c/tasks.h) owns the worker threads. A caller
owns all storage. Open the pool once and close it after the last run. By
default, the calling thread counts toward the requested team size. With
an initializer, the entire team runs on background threads. Each calls
the initializer once before processing tasks. This lets the runner apply
its sandbox to each worker without changing the calling thread.

For independent records, define the map at file scope. Compile the caller
and kernel together or enable link-time optimization to allow inlining.

```c
#include <capsule_c/tasks.h>
#include "capsule.h"
CAP_DEFINE_MAP(tiles, reduce_tile, 16, 4, 4);
```

Inside the host function, pass the batch to the map.

```c
unsigned char input[16 * 100] = {0}, output[4 * 100], scratch[4 * 2];
cap_pool *pool = cap_pool_open(2, NULL);
cap_batch batch = {
  .width = {16, 4, 4}, .count = 100,
  .input_stride = 16, .output_stride = 4,
  .input = input, .input_capacity = sizeof input,
  .output = output, .output_capacity = sizeof output,
  .scratch = scratch, .scratch_capacity = sizeof scratch,
  .grain = 0
};
cap_status status = cap_pool_map(pool, &tiles, &batch);
cap_pool_close(pool);
```

Consume the output only on `CAP_DONE`. A null pool produces `CAP_INVALID`.
Match the widths to the inspected kernel. The low-level C API trusts the
function and its declared type. Keep the buffers alive, separate and
exclusively borrowed until the call returns. Avoid concurrent use or close
of the same pool. The pool rejects overlapping ranges, short storage, invalid
strides and overflowing spans before dispatch. An empty batch touches nothing.
Each worker clears its private scratch before each record. Indexed output
retains input order. Padding between records stays untouched.

For packed input and output, the map makes one call per contiguous range.
With zero grain the scheduler limits active lanes to about one per 16 KiB
of input. It targets eight ranges per lane with about 32 KiB of input at
most per range, rounding up to whole groups of 64 output bytes when possible.
These are heuristics. A lane that finishes early can claim more work.
The pool waits for everyone who claimed work before releasing the buffers.

Padded maps and `cap_pool_run` call the scalar function per record and
partition the batch statically at zero grain. For either API, a positive
grain sets a maximum count of records per claim on a shared atomic cursor.
The queue has constant storage. Workers briefly spin before sleeping, which
trades some idle CPU time for faster reuse between batches. A run needs no
heap allocation and never caches an answer.

`cap_take` is a checked aligned bump allocator for caller storage.
Save its cursor before a group of allocations and restore it after the last
borrow ends. C callers must discard all views into that suffix. The
[runtime tests](../tests/pool.c) exercise exhaustion and uneven batches.

## Search and confirmation

`evolve` starts with the current source and up to 31 named C files from
`lab/`. It checks each eligible kernel against the judge's criteria and
generated answers. A plan combines a kernel, serial execution or a team
of 1, 2 or 4 workers, a grain and an output stride. The leader contributes
its schedule and layout to the other surviving kernels. Subsequent rounds
vary team size, spacing and queue grain. Duplicate plans are skipped. Search
stops after three rounds or an unchanged leader.

The serial baseline and parallel packed plans use the same generated loop.
The clock includes dispatch, scratch clearing, execution and synchronization.
Setup, thread creation, input generation and answer verification are outside
the timed interval. Each trial has one warmup and five measured passes, with
every answer and inter-record gap checked after each pass. The finalist
competes with the current serial implementation in five alternating pairs on
a second seed. A measured gain requires four paired wins and a median time
below 95% of baseline. This is a local decision rule. A noisy host can change
the ranking. An unclear gain exits 2.

The search never edits sources, references, receipts or budgets. It explores
supplied algorithms and generated plans only. Run the full lane on a proposed
change, including existing Echo cases and the proof. A separate seed is
repeatable and public. Keep independent reserved evaluations outside the search.

## Incremental builds

`CAPC_BUILD_TRACE=1 ./capc build DIR OUTPUT` reports which translation units
were compiled or reused. The build follows the production include graph,
preprocesses up to four files concurrently and hashes each snapshot with
Clang's executable digest, version, target and flags. Paths relative to the
root capsule allow equal worktrees to share entries. The compilation consumes
the exact preprocessed snapshot. Every hit checks the object digest.
A bad object is rebuilt. The build links a private copy of each object and
replaces the previous executable only after a successful link.

The default cache lives under `/dev/shm`. `CAPC_CACHE_DIR` selects its parent.
`CAPC_CACHE_BYTES` sets the shared object budget in bytes, default 67108864.
Zero disables reuse and evicts cached objects in that namespace. Pruning
runs at the end of compilation and keeps recently used objects. The limit
excludes metadata, transient builds and final executables. Only use a cache
you own. Checksums detect damage, with no authenticity guarantee.

Preprocessing and linking run on every build. The cache does not alter any
judging or proof compilation. See the [worktree tests](../tests/incremental.sh)
for header invalidation, damaged objects and recovery after a failed edit.

## Portable smoke test

Compile [the independent host](../tests/tile_host.c) once per kernel on a
native target. Each run checks 100,000 deterministic reductions. For example,
run these commands from the repository root on a Linux host.

```sh
cc -std=c11 -O3 -Iexamples/reduce_tile tests/tile_host.c examples/reduce_tile/reduce_tile.c -o /tmp/tile
/tmp/tile
cc -std=c11 -O3 -Iexamples/reduce_tile tests/tile_host.c examples/reduce_tile/lab/packed.c -o /tmp/tile
/tmp/tile
```

The same two source pairs compile with MSVC using `/std:c11 /O2`.
This smoke test exercises the kernel alone. The project still needs its own
target receipts for the full portability criterion.
