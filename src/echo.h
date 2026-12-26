/* The Echo Chamber: the Lab explores implementations, this explores situations.
 * A moment is varied at random into echoes. Each echo is heard by the challenger and by the planted defects its judge
 * did not notice. One that tells them apart is cut to its shortest form and kept. What is right is asked outside, from
 * the oracle (ask.sh), together with a sample where nobody disagreed. Included by capc.c. */
enum { ECHO_ROOM = 4096, ECHOES = 256, COLUMNS = 512, KEPT = 4096, SAMPLE = 300, ANSWER = 1 << 20 };
enum { REFUSED = 1, CRASHED, HUNG, STRANGE, ABNORMAL }; /* instead of the hash of an answer */
static const char *const ENDED[] = {"", "refused", "crashed", "did not finish", "ended in a strange way"};
typedef struct { uint32_t n; char s[ECHO_ROOM]; } situation;
typedef struct { _Atomic int current; int n; uint64_t said[3][ECHOES]; situation e[ECHOES]; } batch;
typedef struct { _Atomic int state; int column; situation s; } finding; /* state: 0 none, 1 being cut, 2 ready */
typedef struct { uint32_t n; char *p; } blob;
typedef struct { _Atomic long heard; finding own, split[COLUMNS]; situation sample[SAMPLE]; } chamber;

static blob kept_s[KEPT], kept_a[KEPT];
static blob echo_source;
static int kept;

static const cap_echo *load_echo(void) {
  void *h = dlopen(judge_so, RTLD_NOW | RTLD_LOCAL);
  const cap_echo *(*get)(void) = NULL;
  if (h) *(void **)&get = dlsym(h, "capsule_echo");
  return get ? get() : NULL;
}

static uint64_t hash(const char *p, size_t n) {
  uint64_t h = 0xcbf29ce484222325u;
  for (size_t i = 0; i < n; i++) h = (h ^ (uint8_t)p[i]) * 0x100000001b3u;
  return h | 1ull << 63; /* never one of the ways to end without an answer */
}

static char *fenced(size_t n) { /* the end of n bytes, where the next one faults */
  char *m = mmap(NULL, n + 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if (m == MAP_FAILED || mprotect(m + n, 4096, PROT_NONE)) _exit(9);
  return m + n;
}

static void quiet_sandbox(void) { /* a refusal may complain, to nobody */
  int null = open("/dev/null", O_WRONLY);
  dup2(null, 2), prctl(PR_SET_PDEATHSIG, SIGKILL);
  if (hidden) munmap(hidden, hidden_size);
  sandbox_as(1);
}

static int ending(int st) {
  if (WIFEXITED(st)) return WEXITSTATUS(st) == 2 ? REFUSED : STRANGE;
  return WTERMSIG(st) == SIGALRM ? HUNG : WTERMSIG(st) == SIGSEGV || WTERMSIG(st) == SIGBUS ? CRASHED : STRANGE;
}

/* Every echo of the batch, in one process that is replaced each time an echo ends it. */
static void hear(const cap_echo *e, const char *symbol, const char *so, batch *b, uint64_t *said, int backwards) {
  for (b->current = 0; b->current < b->n; b->current++) {
    int st = 0;
    pid_t p = fork();
    if (p == 0) {
      char *out = malloc(ANSWER), *end = fenced(ECHO_ROOM);
      alarm(1), quiet_sandbox();
      cap_fn f = load_subject(so, symbol);
      if (!f || !out) _exit(7);
      for (; b->current < b->n; b->current++) {
        const int i = backwards ? b->n - 1 - b->current : b->current;
        const situation *s = &b->e[i];
        memcpy(end - s->n, s->s, s->n);
        said[i] = hash(out, e->answer(f, end - s->n, s->n, out, ANSWER));
      }
      _exit(0);
    }
    waitpid(p, &st, 0);
    if (b->current >= b->n) return;
    const int end = ending(st);
    said[backwards ? b->n - 1 - b->current : b->current] = (uint64_t)end;
    if (end != HUNG) continue;
    for (int k = b->current + 1; k < b->n; k++) { /* each one more could take as long: the rest says nothing */
      const int i = backwards ? b->n - 1 - k : k;
      said[i] = said == b->said[2] ? b->said[0][i] : REFUSED;
    }
    return;
  }
}

/* `defect` empty: does the challenger fail by itself? Else: does the defect answer something else? */
static int tells(const batch *b, int i, int alone) {
  if (b->said[0][i] == REFUSED || b->said[1][i] == REFUSED) return 0;
  if (alone) return b->said[0][i] != b->said[1][i] || b->said[0][i] < ABNORMAL;
  return b->said[0][i] == b->said[1][i] && b->said[0][i] >= ABNORMAL && b->said[2][i] != b->said[0][i];
}

static void listen(const cap_echo *e, const char *symbol, const char *so, const char *defect, batch *b) {
  hear(e, symbol, so, b, b->said[0], 0), hear(e, symbol, so, b, b->said[1], 1);
  if (defect) hear(e, symbol, defect, b, b->said[2], 0);
}

/* Cuts pieces, large then small, while the echo still tells the same. */
static void shorten(const cap_echo *e, const char *symbol, const char *so, const char *defect, situation *s, batch *b) {
  b->n = 1, b->e[0] = *s, listen(e, symbol, so, defect, b);
  if (b->said[defect ? 2 : 0][0] == HUNG) return; /* every try would wait for the clock */
  for (uint32_t size = (s->n + 1) / 2; size && s->n;) {
    int hit = -1;
    for (uint32_t from = 0; from < s->n && hit < 0;) {
      for (b->n = 0; b->n < ECHOES && from < s->n; from += size, b->n++) {
        const uint32_t cut = size < s->n - from ? size : s->n - from;
        situation *x = &b->e[b->n];
        x->n = s->n - cut, memcpy(x->s, s->s, from), memcpy(x->s + from, s->s + from + cut, s->n - from - cut);
      }
      listen(e, symbol, so, defect, b);
      for (int i = 0; i < b->n && hit < 0; i++) if (tells(b, i, !defect)) hit = i;
    }
    if (hit >= 0) *s = b->e[hit];
    else size = size > 1 ? (size + 1) / 2 : 0;
  }
}

static void show_text(const char *p, size_t n, size_t most) {
  for (size_t i = 0; i < n && i < most; i++)
    if (!p[i]) printf(" | ");
    else if (p[i] == '\n') printf("\\n");
    else if ((unsigned char)p[i] < ' ' || (unsigned char)p[i] > '~') printf("\\x%02x", (unsigned char)p[i]);
    else putchar(p[i]);
  if (n > most) printf("... (%zu bytes)", n);
}

/* -- What is kept: echo.bin, blobs with their length first: the oracle's identity, then situation and answer ------- */

static blob read_blob(FILE *f) {
  blob b = {0, NULL};
  if (fread(&b.n, 4, 1, f) != 1 || b.n > 1u << 28 || !(b.p = malloc(b.n + 1))) return (blob){0, NULL};
  if (fread(b.p, 1, b.n, f) != b.n) return (blob){0, NULL};
  b.p[b.n] = 0;
  return b;
}
static void write_blob(FILE *f, blob b) { fwrite(&b.n, 4, 1, f), fwrite(b.p, 1, b.n, f); }

static int read_kept(void) { /* 0: there is none; -1: broken */
  char path[PATH_LEN];
  FILE *f = fopen(text(path, "%s/echo.bin", dir), "rb");
  kept = 0;
  if (!f) return 0;
  echo_source = read_blob(f);
  int whole = echo_source.p != NULL;
  while (whole && kept < KEPT) {
    int c = fgetc(f);
    if (c == EOF) break;
    ungetc(c, f), kept_s[kept] = read_blob(f), kept_a[kept] = read_blob(f);
    if (!kept_s[kept].p || !kept_a[kept].p || kept_s[kept].n > ECHO_ROOM) whole = 0; else kept++;
  }
  fclose(f);
  return whole ? 1 : -1;
}

/* Asked of every challenger, on every lane: the answers the oracle gave to the echoes that were kept. */
static void echoes(const char *so, report *out) {
  static int state = -2;
  if (state == -2) state = read_kept();
  if (!state || out->count >= MAX_RESULTS) return;
  result *r = &out->r[out->count++];
  double t = now_ms();
  const cap_judge *j = warm ? warm : load_judge();
  const cap_echo *e = load_echo();
  int waiting = 0, st = 0;
  for (int i = 0; i < kept; i++) waiting += !kept_a[i].n;
  if (state < 0 || !e || !j) { set(r, "echo/answers", "Compared", CAP_FAIL, "echo.bin or echo.c is broken"); return; }
  set(r, "echo/answers", "Compared", CAP_FAIL, "echo 0: ended the program");
  pid_t p = fork();
  if (p == 0) {
    char *buffer = malloc(ANSWER), *end = fenced(ECHO_ROOM);
    alarm(5), quiet_sandbox();
    cap_fn f = load_subject(so, j->symbol);
    if (!f || !buffer) _exit(7);
    for (int i = 0; i < kept; i++) {
      snprintf(r->why, sizeof r->why, "echo %d: ended the program", i);
      memcpy(end - kept_s[i].n, kept_s[i].p, kept_s[i].n);
      const size_t n = e->answer(f, end - kept_s[i].n, kept_s[i].n, buffer, ANSWER);
      if (kept_a[i].n && (n != kept_a[i].n || memcmp(buffer, kept_a[i].p, n))) { snprintf(r->why, sizeof r->why, "echo %d: not what the oracle answered", i); _exit(1); }
    }
    _exit(0);
  }
  waitpid(p, &st, 0);
  if (!st) set(r, "echo/answers", "Compared", waiting ? CAP_UNRESOLVED : CAP_PASS, waiting ? "%d echoes, %d wait for the oracle" : "%d echoes, as the oracle answered", kept, waiting);
  r->ms = now_ms() - t;
}

/* Asks the oracle everything at once. 1: it answered; 0: there is none here; -1: it failed. */
static int ask(const blob *s, int n, blob *answer, blob *source) {
  char in[PATH_LEN], out[PATH_LEN], script[PATH_LEN], log[PATH_LEN], l[400];
  text(in, "%s/situations", tmp), text(out, "%s/answers", tmp), text(script, "%s/ask.sh", dir), text(log, "%s/ask.log", tmp);
  if (access(script, R_OK)) return 0;
  FILE *f = fopen(in, "wb");
  if (!f) return -1;
  for (int i = 0; i < n; i++) write_blob(f, s[i]);
  fclose(f);
  const int code = RUN(log, 120, "bash", script, in, out);
  if (code == 3) return 0;
  f = code ? NULL : fopen(out, "rb");
  if (!f) { line_with(log, "", l, sizeof l), printf("  the oracle failed (%d): %s\n", code, l); return -1; }
  int whole = (*source = read_blob(f)).p != NULL;
  for (int i = 0; i < n && whole; i++) whole = (answer[i] = read_blob(f)).p != NULL && answer[i].n;
  fclose(f);
  return whole ? 1 : -1;
}

/* What the challenger itself answers, to compare with the oracle. */
static blob answer_of(const cap_echo *e, const char *symbol, const char *so, blob s) {
  char *out = shared(ANSWER);
  uint32_t *n = shared(4);
  pid_t p = fork();
  if (p == 0) {
    char *end = fenced(ECHO_ROOM);
    alarm(2), quiet_sandbox();
    cap_fn f = load_subject(so, symbol);
    memcpy(end - s.n, s.p, s.n);
    if (f) *n = (uint32_t)e->answer(f, end - s.n, s.n, out, ANSWER);
    _exit(0);
  }
  waitpid(p, NULL, 0);
  blob b = {*n, malloc(*n + 1)};
  if (b.p) memcpy(b.p, out, *n);
  munmap(out, ANSWER), munmap(n, 4);
  return b;
}

/* -- The search ------------------------------------------------------------------------------------------------------ */

static void explore(const cap_echo *e, const char *symbol, const char *so, char (*defect)[PATH_LEN], int columns, int w, int jobs, uint64_t seed, double until, chamber *c) {
  batch *b = shared(sizeof *b), *small = shared(sizeof *small);
  uint64_t random = seed * 1000003 + (uint64_t)w;
  int moments = 0;
  static situation start[2048];
  for (int i = 0; moments < 1024; i++) {
    size_t n = e->moment(i, start[moments].s, ECHO_ROOM);
    if (!n) break;
    start[moments++].n = (uint32_t)n;
  }
  for (int i = 0; i < kept && moments < 2048; i++) start[moments].n = kept_s[i].n, memcpy(start[moments++].s, kept_s[i].p, kept_s[i].n);
  if (!moments) return;
  for (int round = 0; now_ms() < until; round++) {
    for (b->n = 0; b->n < ECHOES; b->n++) {
      situation *s = &b->e[b->n];
      const situation *from = &start[echo_random(&random) % (uint64_t)moments];
      s->n = from->n, memcpy(s->s, from->s, from->n);
      for (int k = 1 + (int)(echo_random(&random) % 6); k > 0; k--) s->n = (uint32_t)e->vary(&random, s->s, s->n, ECHO_ROOM);
    }
    if (!round) for (int i = w; i < SAMPLE; i += jobs) c->sample[i] = b->e[i / jobs];
    listen(e, symbol, so, NULL, b), c->heard += b->n;
    for (int i = 0; i < b->n; i++) {
      int none = 0;
      if (tells(b, i, 1) && atomic_compare_exchange_strong(&c->own.state, &none, 1))
        c->own.s = b->e[i], shorten(e, symbol, so, NULL, &c->own.s, small), c->own.state = 2;
    }
    for (int k = 0; k < columns && now_ms() < until; k++) {
      if (c->split[k].state) continue;
      hear(e, symbol, defect[k], b, b->said[2], 0);
      int hit = -1, none = 0;
      for (int i = 0; i < b->n; i++) if (tells(b, i, 0) && (hit < 0 || b->e[i].n < b->e[hit].n)) hit = i;
      if (hit < 0 || !atomic_compare_exchange_strong(&c->split[k].state, &none, 1)) continue;
      c->split[k].s = b->e[hit], shorten(e, symbol, so, defect[k], &c->split[k].s, small), c->split[k].state = 2;
    }
  }
}

static int echo(const char *src, int seconds, uint64_t seed) {
  static char s[1 << 18], defect[COLUMNS][PATH_LEN];
  static mutant m[4096];
  static int which[COLUMNS];
  char *survived, so[PATH_LEN], path[PATH_LEN], log[PATH_LEN];
  const cap_judge *j = load_judge();
  const cap_echo *e = load_echo();
  if (!e || !j) { fprintf(stderr, "capc: %s has no echo.c\n", name); return 2; }
  if (read_kept() < 0) { fprintf(stderr, "capc: echo.bin is broken\n"); return 2; }
  if (build_tcc(src, text(so, "%s/echo.so", tmp), text(log, "%s/echo.log", tmp))) { fprintf(stderr, "capc: %s does not build\n", src); return 1; }
  double t = now_ms();
  const int before = kept, n = plant(src, s, sizeof s, m, 4096, &survived);
  int columns = 0;
  for (int i = 0; i < n && columns < COLUMNS; i++) {
    if (!survived[i]) continue;
    text(path, "%s/d%d.c", tmp, columns), text(defect[columns], "%s/d%d.so", tmp, columns);
    if (put_mutant(path, s, &m[i]) && !build_tcc(path, defect[columns], log)) which[columns++] = i;
  }
  printf("1. defects           %d planted, %d unnoticed by the judge and %d kept echoes   %6.0f ms\n", n, columns, kept, now_ms() - t), fflush(stdout);

  t = now_ms();
  chamber *c = shared(sizeof *c);
  const long cores = sysconf(_SC_NPROCESSORS_ONLN);
  const int jobs = cores > 12 ? 12 : cores > 1 ? (int)cores - 1 : 1; /* leaves some for the person */
  for (int w = 0; w < jobs; w++) if (!fork()) { prctl(PR_SET_PDEATHSIG, SIGKILL), explore(e, j->symbol, so, defect, columns, w, jobs, seed, t + seconds * 1e3, c); _exit(0); }
  while (wait(NULL) > 0) {}
  int told = 0, code = 0;
  for (int k = 0; k < columns; k++) told += c->split[k].state == 2;
  printf("2. echoes            %ld heard, %d defects told apart                         %6.0f ms\n", (long)c->heard, told, now_ms() - t);
  if (c->own.state == 2) {
    batch *b = shared(sizeof *b);
    b->n = 1, b->e[0] = c->own.s, listen(e, j->symbol, so, NULL, b);
    printf("  x the challenger %s on: ", b->said[0][0] < ABNORMAL ? ENDED[b->said[0][0]] : "answers by what was in memory before");
    show_text(c->own.s.s, c->own.s.n, 160), puts(""), code = 1;
  }

  /* one echo may tell several defects apart: keep the fewest, those that tell the most first */
  static char tell[COLUMNS][COLUMNS], done[COLUMNS];
  batch *b = shared(sizeof *b);
  for (int i = 0; i < columns; i++) {
    if (c->split[i].state != 2) continue;
    b->n = 1, b->e[0] = c->split[i].s, listen(e, j->symbol, so, NULL, b);
    for (int k = 0; k < columns; k++) hear(e, j->symbol, defect[k], b, b->said[2], 0), tell[i][k] = (char)tells(b, 0, 0);
  }
  for (;;) {
    int best = -1, most = 0;
    for (int i = 0; i < columns; i++) {
      int gain = 0;
      for (int k = 0; k < columns; k++) gain += tell[i][k] && !done[k];
      if (gain > most) most = gain, best = i;
    }
    if (best < 0 || kept == KEPT) break;
    for (int k = 0; k < columns; k++) done[k] |= tell[best][k];
    kept_s[kept] = (blob){c->split[best].s.n, c->split[best].s.s}, kept_a[kept++] = (blob){0, ""};
    printf("  + tells %d apart: ", most), show_text(kept_s[kept - 1].p, kept_s[kept - 1].n, 160), puts("");
  }

  t = now_ms();
  static blob asked[KEPT + SAMPLE], answer[KEPT + SAMPLE];
  int q = 0, wrong = 0, changed = 0;
  for (int i = 0; i < kept; i++) asked[q++] = kept_s[i];
  for (int i = 0; i < SAMPLE; i++) if (c->sample[i].n) asked[q++] = (blob){c->sample[i].n, c->sample[i].s};
  const int sampled = q - kept, new_ones = kept - before;
  blob source = {0, ""};
  const int heard = ask(asked, q, answer, &source);
  if (heard < 0) return 2;
  if (!heard) printf("3. the oracle        is not here: %d echoes wait for it\n", new_ones), code = code ? code : 2;
  for (int i = 0; heard && i < q; i++) {
    blob mine = answer_of(e, j->symbol, so, asked[i]);
    const int differs = mine.n != answer[i].n || memcmp(mine.p, answer[i].p, mine.n);
    free(mine.p);
    if (i < kept) changed += kept_a[i].n && (kept_a[i].n != answer[i].n || memcmp(kept_a[i].p, answer[i].p, answer[i].n)), kept_a[i] = answer[i];
    if (!differs) continue;
    if (wrong++ < 5) printf("  x the oracle answers something else on: "), show_text(asked[i].p, asked[i].n, 160), puts("");
    if (i >= q - sampled && kept < KEPT && wrong <= 5) kept_s[kept] = asked[i], kept_a[kept++] = answer[i];
  }
  if (heard) {
    printf("3. the oracle        %d asked: %d new, %d old, %d of the echoes where nobody disagreed   %6.0f ms\n", q, new_ones, before, sampled, now_ms() - t);
    printf("   %d answers differ from the challenger, %d differ from what was kept\n   answered by %.*s\n", wrong, changed, (int)strcspn(source.p, "\n"), source.p);
    if (wrong) code = 1;
  }
  FILE *f = kept ? fopen(text(path, "%s/echo.bin", tmp), "wb") : NULL;
  if (f) {
    write_blob(f, heard ? source : echo_source.p ? echo_source : source);
    for (int i = 0; i < kept; i++) write_blob(f, kept_s[i]), write_blob(f, kept_a[i]);
    fclose(f);
    char to[PATH_LEN];
    if (RUN(log, 10, "cp", path, text(to, "%s/echo.bin", dir))) { fprintf(stderr, "capc: cannot write %s\n", to); return 2; }
  }
  t = now_ms();
  result *under = shared(COLUMNS * sizeof *under);
  char mine[sizeof tmp];
  snprintf(mine, sizeof mine, "%s", tmp);
  for (int k = 0, busy = 0; k < columns; k++) { /* what only Clang and the sanitizers see: reads that change no answer */
    if (done[k]) continue;
    if (busy++ >= JOBS) wait(NULL);
    if (fork()) continue;
    text(path, "%s/d%d.c", mine, k), snprintf(tmp, sizeof tmp, "%.90s/u%d", mine, k), mkdir(tmp, 0700);
    check_sanitizers(path, &under[k]), clean(), _exit(0);
  }
  while (wait(NULL) > 0) {}
  int left = 0, seen = 0;
  for (int k = 0; k < columns; k++) if (under[k].verdict == CAP_FAIL) printf("  + only `check` notices line %d: %.90s\n", m[which[k]].line, under[k].why), done[k] = 1, seen++;
  for (int k = 0; k < columns; k++) left += !done[k];
  if (seen) printf("   built with sanitizers %52.0f ms\n", now_ms() - t);
  printf("4. still unnoticed   %d of %d defects: harmless, or not reached\n", left, n);
  for (int k = 0; k < columns; k++) if (!done[k]) show_mutant(s, &m[which[k]]);
  return code;
}
