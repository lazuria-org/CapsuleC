---
name: c-review
description: Review a C change or capsule for concrete correctness, lifetime, behavior, build and maintainability problems. Use for review requests and pre-merge audits.
---
# Review from the caller

Identify the exact changed behavior, public contract, supported compilers and evidence.
For a diff, follow effects into callers and consumers. Check one empty, maximal and failing
operation. Trace each object from allocation or borrowing through the final use, including
failure, reset, concurrent access and handoff. Look for narrowing before validation, arithmetic
in the wrong width, indeterminate bytes, ambiguous ownership and ignored partial output.

Compare tests to the public claim. Does a missing oracle turn green? Did the candidate change
its judge, evidence, limits or workload? Would a plausible one-line mistake survive? Test
the claim with a reduced input if possible. A clean sanitizer run only describes executed paths.

Report blockers before advice. For each finding give file and line, reachable trigger,
observable effect, minimal correction and one regression. Separate uncertain hypotheses
from observed failures. End with unchecked assumptions and commands run. Leave files alone
when the request is review only.
