---
name: c-best-practices
description: Design or change C APIs and implementations in Capsule C projects, especially data ownership, error paths, portable arithmetic and predictable iteration.
---
# Make the contract visible

Start with a caller and the smallest valid input. Decide who owns each byte, what may alias,
the unit of each length, how long returned views survive and what happens to outputs on failure.
Document those decisions at the boundary. Prefer a typed result to two unrelated output pointers.
Use a slice for borrowed bytes. Decide explicitly whether empty input permits a null pointer.

Keep data contiguous when it matches the access pattern. A job receives its inputs, scratch
and output from the caller. Account for scratch alignment and exhaustion. Do not retain arena
views across reset or expose internal pointers as persistent IDs. At the OS boundary release
every acquired resource on every return, including buffered output failures at close.

Before accessing a subrange, establish offset <= total, then length <= total - offset.
Before allocating a product, check its factors against the actual destination type.
Widen operands before arithmetic. Specify overflow, signed shifts, byte order and rounding.
Keep the common implementation portable. Put tool-specific paths behind tested interfaces.

Show the smallest failing case first, then verify ordinary and limiting cases through the
public entry point. Use the repository's existing naming and formatting. Explain a new
abstraction by what it owns or makes impossible.
