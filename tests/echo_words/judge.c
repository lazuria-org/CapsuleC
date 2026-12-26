#include "capsule.h"
#include <capsule_c/judge.h>
#include <stdio.h>
typedef int (*words_fn)(const char *, size_t);
static cap_verdict one(cap_fn f, char *why, size_t size) { return snprintf(why, size, "one text"), ((words_fn)f)("ab cd", 5) == 2 ? CAP_PASS : CAP_FAIL; }
static size_t answer(cap_fn f, const char *s, size_t n, char *out, size_t room) { return (size_t)snprintf(out, room, "%d", ((words_fn)f)(s, n)); }
static const cap_check CHECKS[] = {{"equivalence/one", "Compared", one}};
static const char *const START[] = {"one two  three\nfour", NULL};
static const cap_judge JUDGE = {.symbol = "echo_words", .checks = CHECKS, .count = 1, .answer = answer, .start = START};
const cap_judge *capsule_judge(void) { return &JUDGE; }
