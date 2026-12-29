/* Plain C consumer for a second compiler, including native Windows builds.
 * The supported hosts use little-endian words. No Capsule C runner here. */
#include "arithmetic/capsule.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static int row(FILE *f, char *dest, uint32_t length) {
  uint32_t n;
  return fread(&n, sizeof n, 1, f) == 1 && n == length && fread(dest, 1, n, f) == n;
}

int main(int argc, char **argv) {
  if (argc != 2) return 2;
  FILE *f = fopen(argv[1], "rb");
  if (!f) return 2;
  const char key[] = "JVM integer operators v1";
  char input[16], expected[120], actual[120];
  int code = 2, count = 0;
  if (!row(f, expected, sizeof key - 1) || memcmp(expected, key, sizeof key - 1)) goto done;
  for (;;) {
    int next = fgetc(f);
    if (next == EOF) {
      if (!ferror(f) && count == 3575) code = 0;
      break;
    }
    if (ungetc(next, f) == EOF || !row(f, input, sizeof input) || !row(f, expected, sizeof expected)) break;
    arithmetic(input, actual);
    if (memcmp(expected, actual, sizeof actual)) {
      fprintf(stderr, "different JVM answer at row %d\n", count);
      code = 1;
      break;
    }
    count++;
  }
done:
  if (fclose(f)) return 2;
  if (!code) printf("%d matching JVM answers\n", count);
  return code;
}
