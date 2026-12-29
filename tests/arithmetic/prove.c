/* CBMC checks bounds, shifts, signed overflow, divisors and narrowing for
 * every input pattern. Numerical equivalence is a separate JVM comparison. */
int main(void) {
  char input[16], output[120];
  __CPROVER_havoc_object(input);
  arithmetic(input, output);
  return 0;
}
