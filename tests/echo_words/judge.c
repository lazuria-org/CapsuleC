#include "capsule.h"
#include "../../include/capsule.h"
#include <stdio.h>
typedef int (*words_fn)(const char *, size_t);
static cap_verdict one(cap_fn f, char *why, size_t size) { return snprintf(why, size, "one text"), ((words_fn)f)("ab cd", 5) == 2 ? CAP_PASS : CAP_FAIL; }
static const cap_check CHECKS[] = {{"equivalence/one", "Compared", one}};
static const cap_judge JUDGE = {.symbol = "echo_words", .checks = CHECKS, .count = 1};
const cap_judge *capsule_judge(void) { return &JUDGE; }
