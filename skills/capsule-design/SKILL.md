---
name: capsule-design
description: Create or restructure Capsule C modules, contracts, independent judges, proof models, calibration and repository boundaries.
---
# Give one behavior one owner

Read the local SPEC and an adjacent capsule. Identify the consumer first. Define the public
contract in `capsule.h`, including resource failure and allowed dependencies. Keep the body
in the file named for the module. A program uses an external judge. A library exposes its
judge through `capsule_judge`. Include dependency headers explicitly so the graph and proof see them.

Write the acceptance example independently of the candidate. Include a deliberately broken
example and check its rejection reason. For a bounded proof describe the admitted inputs,
unwind limit and properties. Keep unwinding assertions on. Report assumptions, timeouts
and missing targets. Declare system calls and their reasons at the program boundary.

Use fast, shape, check, mutation and calibration where applicable. Exercise the consuming
graph on dependency changes. Keep judge modifications separate from implementation work
under the repository's existing rules. Release requires complete evidence.
