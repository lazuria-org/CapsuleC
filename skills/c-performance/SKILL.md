---
name: c-performance
description: Measure or optimize a C hot path using the Capsule C Lab, judge-preserving alternatives, per-target records and separate development timings.
---
# Compete on the same workload

Specify hardware, compiler, flags, units per work call, scenario distribution and the exposed
latency or throughput budget. Keep the reference, input distribution, answers and criteria
fixed. Include sparse, dense and boundary cases if the algorithm branches on density.
Make results observable and check generated work when an implausible speedup appears.

Check equivalence before timing. Run `capc lab DIR --prove` for the shortlist. Compare
interleaved repeated measurements on the same CPU. Report overlapping ranges as uncertain.
Inspect cache traffic and allocation alongside instructions. A faster kernel may have no
measurable effect on end-to-end time.

Keep TinyCC edit time separate from optimized execution. A record is a policy change.
Report regressions against the best accepted baseline. Preserve the portable fallback,
required target runs and inconclusive criteria before recommending promotion.
