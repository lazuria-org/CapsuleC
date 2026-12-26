#include "capsule.h"

unsigned allowance(unsigned held) {
  return held < 64 ? 64 - held : 0;
}
