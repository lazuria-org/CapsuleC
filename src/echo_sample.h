/* Each worker owns a slice of the 300 slots. One half is a reservoir over the entire
 * run. The other gives uncommon layouts a chance even when one shape dominates. */
typedef struct {
  uint64_t random, seen, visits[SAMPLE];
  int first, uniform, shapes;
} sampler;

static sampler sampler_for(int worker, int jobs, uint64_t seed) {
  const int first = SAMPLE * worker / jobs, n = SAMPLE * (worker + 1) / jobs - first;
  return (sampler){.random = seed ^ UINT64_C(0x94d049bb133111eb), .first = first, .uniform = n / 2, .shapes = n - n / 2};
}

/* Compress runs of letters and digits. Preserve separators, punctuation and NULs. */
static unsigned layout(const situation *s) {
  unsigned h = 1, last = 0;
  for (unsigned i = 0; i < s->n; i++) {
    unsigned c = (unsigned char)s->s[i];
    unsigned kind = c >= '0' && c <= '9' ? 256 : (c | 32) >= 'a' && (c | 32) <= 'z' ? 257 : c;
    if (kind < 256 || kind != last) h = h * 263 + kind;
    last = kind;
  }
  return h;
}

static void remember(situation *to, const situation *s) {
  memcpy(to->s, s->s, s->n);
  to->n = s->n;
}

static void sample_echo(sampler *a, situation *pool, const situation *s) {
  pool += a->first;
  uint64_t seen = ++a->seen, pick = seen <= (unsigned)a->uniform ? seen - 1 : echo_random(&a->random) % seen;
  if (pick < (unsigned)a->uniform) remember(pool + pick, s);

  unsigned group = layout(s) % (unsigned)a->shapes;
  if (!(echo_random(&a->random) % ++a->visits[group])) remember(pool + a->uniform + group, s);
}
