/* A small capsule with a weak judge, to test the Echo Chamber: how many words are in s? */
#pragma once
#include <stddef.h>
int echo_words(const char *s, size_t n); /* a word ends at a space, a tab or a line end */
