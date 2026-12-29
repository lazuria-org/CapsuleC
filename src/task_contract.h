#include "../include/capsule_c/tasks.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* One versioned row. Cap worker-local storage and the size of a corpus. */
static int contract(const char *path, cap_widths *widths) {
  FILE *f = fopen(path, "rb");
  if (!f) return 0;
  char row[64];
  size_t n = fread(row, 1, sizeof row, f);
  int ok = !ferror(f) && n && n < sizeof row && !memchr(row, 0, n);
  fclose(f);
  if (!ok) return 0;
  if (row[n-1] == '\n') n--;
  if (n && row[n-1] == '\r') n--;
  row[n] = 0;
  if (strncmp(row, "task-v1\t", 8)) return 0;
  char *p = row + 8;
  size_t values[3];
  for (int i = 0; i < 3; i++) {
    size_t digits = strspn(p, "0123456789");
    if (!digits || digits > 4 || p[digits] != (i == 2 ? '\0' : '\t')) return 0;
    values[i] = strtoul(p, NULL, 10);
    if (!values[i] || values[i] > 4096) return 0;
    p += digits + 1;
  }
  *widths = (cap_widths){values[0], values[1], values[2]};
  return 1;
}
