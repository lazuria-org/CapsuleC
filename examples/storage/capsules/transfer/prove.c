/* capc-unwind: 66 */
/* One compatible stack per side. Prove conservation and that a transfer stops only at a limit. */
extern unsigned any(void);
int main(void) {
  unsigned stock = any(), held = any(), request = any();
  __CPROVER_assume(stock <= 64 && held <= 64 && request <= 64);
  stacks out = transfer(stock, held, request);
  __CPROVER_assert(out.stock <= stock && held <= out.held && out.held <= 64, "both stacks stay in range");
  __CPROVER_assert(stock + held == out.stock + out.held, "no item lost or created");
  __CPROVER_assert(stock - out.stock <= request, "no more than requested");
  __CPROVER_assert(!out.stock || out.held == 64 || stock - out.stock == request, "no premature stop");
}
