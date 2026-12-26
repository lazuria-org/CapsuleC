#include "capsule.h"

int echo_words(const char *s, size_t n) {
  int words = 0, in = 0;
  for (size_t i = 0; i < n; i++) {
    const int gap = s[i] == ' ' || s[i] == '\t' || s[i] == '\n';
    words += !gap && !in, in = !gap;
  }
  return words;
}
