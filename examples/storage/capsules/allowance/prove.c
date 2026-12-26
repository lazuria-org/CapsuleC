extern unsigned any(void);
int main(void) {
  unsigned held = any(), room = allowance(held);
  __CPROVER_assert(room <= 64 && (held < 64 ? held + room == 64 : room == 0), "remaining capacity");
}
