---
name: c-port
description: Port behavior from a reference implementation to a C capsule with differential tests, especially Java or Rust arithmetic, layouts and resource lifetimes.
---
# Freeze behavior first

Pin the input format, reference version, configuration, output projection and error behavior.
Obtain independent reference answers before writing the fast path. Include the smallest case
that distinguishes two plausible readings. Keep old answers intact when the reference changes.

Make a semantic inventory of signedness, division and remainder, wraparound, shift masking,
NaNs, evaluation order, string encoding, iteration order and randomness consumed. In a Java
port, implement wraparound using fixed-width unsigned operations and mask distances before
shifting. Check negative operands, min/max, exceptional division and relevant float bit patterns.
For a Rust port identify checked versus wrapping operations and replace each lifetime or Drop
obligation with an explicit owner and cleanup path.

Start with portable scalar C. Compare return status, state transitions and externally visible
bytes. Shrink the first disagreement and keep the input and independent answer. Document
which behavior was tested, which was proved under assumptions and which remains unknown.
