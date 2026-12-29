#pragma once
/* A row-major 4x4 byte tile becomes 2x2. Nearest integer, ties up.
 * Caller lends 16 read-only bytes, four output bytes and four private
 * zeroed scratch bytes. All ranges are disjoint and end at return. */
void reduce_tile(const unsigned char *input, unsigned char *output, unsigned char *scratch);
