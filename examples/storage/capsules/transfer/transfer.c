#include "capsule.h"

stacks transfer(unsigned stock, unsigned held, unsigned request) {
  while (request && stock && allowance(held)) {
    request--;
    stock--;
    held++;
  }
  return (stacks){stock, held};
}
