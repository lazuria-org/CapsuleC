/* What a judge gives to capc. A judge knows the right answers; a challenger never sees it. */
#ifndef CAPSULE_C_JUDGE_H
#define CAPSULE_C_JUDGE_H
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <sys/mman.h>

typedef enum { CAP_UNRESOLVED, CAP_PASS, CAP_FAIL } cap_verdict;
typedef void (*cap_fn)(void); /* the judge casts it to the real type */

typedef struct {
  const char *id;
  const char *seal;
  /* Decides one criterion. Writes the evidence, or the failing input, to `why`. */
  cap_verdict (*check)(cap_fn subject, char *why, size_t size);
} cap_check;

typedef struct {
  const char *symbol;       /* the function a challenger must export; the others come from cap_symbol */
  cap_fn reference;         /* slow and obvious, never shown to be fast; NULL when the answers are recorded */
  const cap_check *checks;
  size_t count;
  void (*work)(cap_fn subject); /* what is timed */
  int units;                    /* calls of the subject in one `work` */
  /* Runs the subject with less memory than it may need, a little more on each `step`, against a page that
   * faults. Each step has a process of its own: it must finish, or end the program with code 2. */
  void (*starve)(cap_fn subject, int step);
  int steps;
  /* All the subject answers to a situation, as bytes. A situation is bytes too, and may be cut anywhere. The right
   * answers are in cases.bin and echo.bin, given by the oracle; `capc echo` looks for more. */
  size_t (*answer)(cap_fn subject, const char *situation, size_t n, char *out, size_t room);
  const char *const *start; /* situations to begin with when none is kept yet, ending in NULL */
} cap_judge;

/* Every judge exports this. */
const cap_judge *capsule_judge(void);

/* Another function of the capsule being judged. */
cap_fn cap_symbol(const char *name);

/* The end of n bytes; the byte after them faults. */
static inline char *cap_fence(size_t n) {
  const size_t page = 4096, whole = (n + page - 1) / page * page;
  char *m = (char *)mmap(NULL, whole + page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if (m == (char *)MAP_FAILED || mprotect(m + whole, page, PROT_NONE)) abort();
  return m + whole;
}
#endif
