#include "capsule.h"
#include "../../include/capsule.h"
#include "../../include/echo_text.h"
#include <stdio.h>
typedef int (*words_fn)(const char *, size_t);
static size_t moment(int i, char *out, size_t room) { return i ? 0 : (size_t)snprintf(out, room, "one two  three\nfour"); }
static size_t answer(cap_fn f, const char *s, size_t n, char *out, size_t room) { return (size_t)snprintf(out, room, "%d", ((words_fn)f)(s, n)); }
static const cap_echo ECHO = {moment, echo_text, answer};
const cap_echo *capsule_echo(void) { return &ECHO; }
