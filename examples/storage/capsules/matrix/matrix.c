#include "../transfer/capsule.h"
#include <stdio.h>
#include <stdint.h>

int main(void) {
  for (unsigned stock = 0; stock <= 64; stock++)
    for (unsigned held = 0; held <= 64; held++)
      for (unsigned request = 0; request <= 64; request++) {
        stacks out = transfer(stock, held, request);
        uint32_t row[] = {out.stock, out.held};
        if (fwrite(row, sizeof row, 1, stdout) != 1) return 1;
      }
  return fflush(stdout) == 0 ? 0 : 2;
}
