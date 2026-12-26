#include "capsule.h"

stacks transfer(unsigned stock, unsigned held, unsigned request) {
  unsigned room = allowance(held);
  unsigned count = stock < request ? stock : request;
  if (count > room) count = room;
  return (stacks){stock - count, held + count};
}
