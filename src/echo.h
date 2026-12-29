/* The Echo Chamber: the Lab explores implementations, this explores situations.
 * A moment is varied at random into echoes. Each echo is heard by the challenger and by the planted defects its judge
 * did not notice. One that tells them apart is cut to its shortest form and kept. What is right is asked outside, from
 * the oracle (oracle/ask.sh), together with a sample where nobody disagreed. Included by capc.c. */
enum { ECHO_ROOM = 4096, ECHOES = 256, COLUMNS = 512, KEPT = 4096, SAMPLE = 300, ANSWER = 1 << 20, KEPT_ROOM = 1 << 16 };
enum { REFUSED = 1, CRASHED, HUNG, STRANGE, ABNORMAL }; /* instead of the hash of an answer */
static const char *const ENDED[] = {"", "refused", "crashed", "did not finish", "ended in a strange way"};
typedef struct { uint32_t n; char s[ECHO_ROOM]; } situation;
typedef struct { _Atomic int current; int n; uint64_t said[3][ECHOES]; situation e[ECHOES]; } batch;
typedef struct { _Atomic int state; int column; situation s; } finding; /* state: 0 none, 1 being cut, 2 ready */
typedef struct { uint32_t n; char *p; } blob;
typedef struct { _Atomic long heard; finding own, split[COLUMNS]; situation sample[SAMPLE]; } chamber;

static blob kept_s[KEPT], kept_a[KEPT];
static blob kept_by[2]; /* who answered: cases.bin, echo.bin */
static const char *const KEPT_IN[] = {"cases.bin", "echo.bin"};
static int kept, cases; /* the first `cases` of them are in cases.bin */

static uint64_t hash(const char *p, size_t n) {
  uint64_t h = 0xcbf29ce484222325u;
  for (size_t i = 0; i < n; i++) h = (h ^ (uint8_t)p[i]) * 0x100000001b3u;
  return h | 1ull << 63; /* never one of the ways to end without an answer */
}

static void quiet_sandbox(void) { /* a refusal may complain, to nobody */
  int null = open("/dev/null", O_WRONLY);
  dup2(null, 2), prctl(PR_SET_PDEATHSIG, SIGKILL);
  if (hidden) munmap(hidden, hidden_size);
  sandbox_as(1);
}

static int ending(int st) {
  if (WIFEXITED(st)) return WEXITSTATUS(st) == 2 ? REFUSED : STRANGE;
  return too_long(WTERMSIG(st)) ? HUNG : WTERMSIG(st) == SIGSEGV || WTERMSIG(st) == SIGBUS ? CRASHED : STRANGE;
}

/* How many echoes a batch has: as many as the challenger hears in a small part of the time a batch is given, so slow code
 * is not taken for code that is stuck. */
static int at_once = 1;

static void pace(double ms) {
  if (ms < 40 && at_once < ECHOES) at_once *= 2;
  if (ms > 160 && at_once > 1) at_once /= 2;
}

/* Every echo of the batch, in one process that is replaced each time an echo ends it. */
static void hear(const cap_judge *e, const char *symbol, const char *so, batch *b, uint64_t *said, int backwards) {
  for (b->current = 0; b->current < b->n; b->current++) {
    int st = 0;
    pid_t p = fork();
    if (p == 0) {
      char *out = malloc(ANSWER), *end = cap_fence(ECHO_ROOM);
      patience(1), quiet_sandbox();
      cap_fn f = load_subject(so, symbol);
      if (!f || !out) _exit(7);
      for (; b->current < b->n; b->current++) {
        const int i = backwards ? b->n - 1 - b->current : b->current;
        const situation *s = &b->e[i];
        memcpy(end - s->n, s->s, s->n);
        size_t n = e->answer(f, end - s->n, s->n, out, ANSWER);
        if (n > ANSWER) _exit(7);
        said[i] = hash(out, n);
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

static void listen(const cap_judge *e, const char *symbol, const char *so, const char *defect, batch *b) {
  hear(e, symbol, so, b, b->said[0], 0), hear(e, symbol, so, b, b->said[1], 1);
  if (defect) hear(e, symbol, defect, b, b->said[2], 0);
}

/* Cuts pieces, large then small, while the echo still tells the same. */
static void shorten(const cap_judge *e, const char *symbol, const char *so, const char *defect, situation *s, batch *b) {
  b->n = 1, b->e[0] = *s, listen(e, symbol, so, defect, b);
  if (b->said[defect ? 2 : 0][0] == HUNG) return; /* every try would wait for the clock */
  for (uint32_t size = (s->n + 1) / 2; size && s->n;) {
    int hit = -1;
    for (uint32_t from = 0; from < s->n && hit < 0;) {
      for (b->n = 0; b->n < at_once && from < s->n; from += size, b->n++) {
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
    else if (p[i] == '\n') printf("\n");
    else if ((unsigned char)p[i] < ' ' || (unsigned char)p[i] > '~') printf("\\x%02x", (unsigned char)p[i]);
    else putchar(p[i]);
  if (n > most) printf("... (%zu bytes)", n);
}

#include "echo_store.h"
#include "echo_sample.h"

static int baseline_only;

/* Independent processes have independent histories. Every comparison uses the
 * original row number and pinned bytes, never another worker's output. */
enum replay_mode { IN_ORDER, REVERSE, EVEN_ROWS, ODD_ROWS };

static pid_t replay_start(const cap_judge *j, const char *so, int rows, enum replay_mode mode, result *r) {
  static const char *const label[] = {"forward", "reverse", "even", "odd"};
  int split = mode == EVEN_ROWS || mode == ODD_ROWS;
  set(r, mode == IN_ORDER ? "echo/answers" : "echo/order", "Compared", CAP_FAIL, "%s: did not finish loading", label[mode]);
  pid_t p = fork();
  if (p) return p;
  char *buffer = malloc(ANSWER), *end = cap_fence(KEPT_ROOM);
  patience(5), quiet_sandbox();
  cap_fn f = load_subject(so, j->symbol);
  if (!f || !buffer) _exit(7);
  for (int k = mode == ODD_ROWS; k < rows; k += split ? 2 : 1) {
    int i = mode == REVERSE ? rows - 1 - k : k;
    for (int again = 0; again <= split; again++) {
      snprintf(r->why, sizeof r->why, "%s%s situation %d: ended the program", label[mode], again ? " repeat" : "", i);
      memcpy(end - kept_s[i].n, kept_s[i].p, kept_s[i].n);
      if (split) memset(buffer, again ? 0xa5 : 0x5a, kept_a[i].n);
      const size_t n = j->answer(f, end - kept_s[i].n, kept_s[i].n, buffer, ANSWER);
      if (n > ANSWER || (kept_a[i].n && (n != kept_a[i].n || memcmp(buffer, kept_a[i].p, n)))) {
        snprintf(r->why, sizeof r->why, "%s%s situation %d: not what the oracle answered", label[mode], again ? " repeat" : "", i);
        _exit(1);
      }
    }
  }
  r->verdict = CAP_PASS; /* An early exit(0) must not pass a partial replay. */
  _exit(0);
}

static void replay_finish(pid_t p, result *r) {
  int st;
  pid_t ended;
  do ended = p < 0 ? -1 : waitpid(p, &st, 0); while (p > 0 && ended < 0 && errno == EINTR);
  if (ended < 0) set(r, r->id, r->seal, CAP_UNRESOLVED, "could not run the replay process");
  else if (WIFSIGNALED(st) && too_long(WTERMSIG(st)))
    set(r, r->id, r->seal, !strcmp(r->id, "echo/order") ? CAP_UNRESOLVED : CAP_FAIL, "replay reached its time limit");
  else if (st) r->verdict = CAP_FAIL;
}

static void replay_order(const cap_judge *j, const char *so, int rows, result *r) {
  double start = now_ms();
  result *part = shared(3 * sizeof *part);
  int workers = rows > 1 ? 3 : 2;
  pid_t child[3];
  for (int k = 0; k < workers; k++) child[k] = replay_start(j, so, rows, (enum replay_mode)(REVERSE + k), &part[k]);
  set(r, "echo/order", "Compared", CAP_PASS, rows > 1 ? "%d situations, reverse and even/odd workers with repeats" : "%d situation, repeat only", rows);
  for (int k = 0; k < workers; k++) {
    replay_finish(child[k], &part[k]);
    if (part[k].verdict == CAP_FAIL && r->verdict != CAP_FAIL) *r = part[k];
    else if (part[k].verdict == CAP_UNRESOLVED && r->verdict == CAP_PASS) *r = part[k];
  }
  munmap(part, 3 * sizeof *part);
  if (r->verdict == CAP_PASS && references_changed())
    set(r, r->id, r->seal, CAP_UNRESOLVED, "evidence changed during replay");
  r->ms = now_ms() - start;
}

/* Asked of every challenger, on every lane: the answers the oracle gave to the echoes that were kept. */
static void replay(const char *so, report *out, int order) {
  const int state = read_kept();
  const int rows = baseline_only ? cases : kept;
  if (state >= 0 && !rows && out->count) return;
  result *r = &out->r[out->count++];
  double t = now_ms();
  const cap_judge *j = warm ? warm : load_judge();
  if (state >= 0 && (!rows || !same_oracle())) {
    set(r, "echo/answers", "Compared", CAP_UNRESOLVED, rows ? "unknown or conflicting oracle identities" : "no checks or evidence");
    return;
  }
  if (state < 0 || !j || !j->answer) { set(r, "echo/answers", "Compared", CAP_FAIL, "invalid evidence or missing answer function"); return; }
  int waiting = 0;
  for (int i = 0; i < rows; i++) waiting += !kept_a[i].n;
  replay_finish(replay_start(j, so, rows, IN_ORDER, r), r);
  if (r->verdict == CAP_PASS)
    set(r, "echo/answers", "Compared", waiting ? CAP_UNRESOLVED : CAP_PASS, waiting ? "%d situations, %d wait for the oracle" : "%d situations, as the oracle answered", rows, waiting);
  r->ms = now_ms() - t;
  if (order && r->verdict == CAP_PASS) replay_order(j, so, rows, &out->r[out->count++]);
}

static void echoes(const char *so, report *out) { replay(so, out, 0); }

static int queued;

/* Asks the oracle everything at once. 1: it answered; 0: there is none here; -1: it failed. */
static int ask(const blob *s, int n, blob *answer, blob *source) {
  char in[PATH_LEN], out[PATH_LEN], script[PATH_LEN], log[PATH_LEN], l[400];
  text(in, "%s/situations", tmp), text(out, "%s/answers", tmp), text(script, "%s/oracle/ask.sh", dir), text(log, "%s/ask.log", tmp);
  if (!queued && access(script, R_OK)) return 0;
  FILE *f = fopen(in, "wb");
  if (!f) return -1;
  for (int i = 0; i < n; i++) if (!write_blob(f, s[i])) { fclose(f); return -1; }
  if (fclose(f)) return -1;
  const int code = queued ? RUN(log, 120, "bash", text(script, "%s/jvm/adapter", harness), dir, "exchange", in, out)
                          : RUN(log, 120, "bash", script, in, out);
  if (code == 3) return 0;
  f = code ? NULL : fopen(out, "rb");
  if (!f) { line_with(log, "", l, sizeof l), printf("  the oracle failed (%d): %s\n", code, l); return -1; }
  *source = read_blob(f, ECHO_ROOM);
  int whole = source->n && strcmp(source->p, "unknown") && !memchr(source->p, 0, source->n);
  for (int i = 0; i < n && whole; i++) whole = (answer[i] = read_blob(f, ANSWER)).n != 0;
  whole = whole && fgetc(f) == EOF && !ferror(f);
  fclose(f);
  if (!whole) fprintf(stderr, "capc: malformed oracle reply\n");
  return whole ? 1 : -1;
}

/* Check the oracle against the pinned evidence before consulting the challenger or writing anything. */
static int audit_answers(blob source, const blob *answers, int reissue) {
  for (int k = 0; k < 2; k++) {
    if (!reissue && kept_by[k].n && !same_blob(kept_by[k], source)) {
      fprintf(stderr, "capc: oracle identity changed for %s, evidence untouched\n  pinned: %s\n  current: %s\n",
              KEPT_IN[k], kept_by[k].p, source.p);
      return 2;
    }
  }
  for (int i = 0; i < kept; i++) {
    if (kept_a[i].n && !same_blob(kept_a[i], answers[i])) {
      fprintf(stderr, "capc: oracle changed its answer for %s row %d, evidence untouched\n",
              KEPT_IN[i >= cases], i < cases ? i : i - cases);
      return 1;
    }
  }
  return 0;
}

static int audit_oracle(const char *folder) {
  static blob answers[KEPT];
  blob source;
  if (read_kept() != 1) { fprintf(stderr, "capc: no valid evidence to audit\n"); return 2; }
  if (ask(kept_s, kept, answers, &source) != 1) { fprintf(stderr, "capc: oracle unavailable\n"); return 2; }
  int result = audit_answers(source, answers, folder != NULL);
  if (result) return result;
  for (int i = 0; i < kept; i++) if (!kept_a[i].n) { fprintf(stderr, "capc: pending answers\n"); return 2; }
  if (references_changed()) { fprintf(stderr, "capc: evidence changed during audit\n"); return 2; }
  if (folder && !propose(folder, source, answers)) {
    fprintf(stderr, "capc: cannot create fresh review directory %s\n", folder);
    return 2;
  }
  printf("+ %d cases and %d echoes confirmed by %s\n", cases, kept - cases, source.p);
  return 0;
}

/* What the challenger itself answers, to compare with the oracle. */
static blob answer_of(const cap_judge *e, const char *symbol, const char *so, blob s) {
  char *out = shared(ANSWER);
  uint32_t *n = shared(4);
  pid_t p = fork();
  if (p == 0) {
    char *end = cap_fence(KEPT_ROOM);
    patience(2), quiet_sandbox();
    cap_fn f = load_subject(so, symbol);
    memcpy(end - s.n, s.p, s.n);
    if (!f) _exit(7);
    size_t size = e->answer(f, end - s.n, s.n, out, ANSWER);
    if (size > ANSWER) _exit(7);
    *n = (uint32_t)size;
    _exit(0);
  }
  int st;
  if (p < 0 || waitpid(p, &st, 0) != p || st) *n = 0;
  blob b = {*n, malloc(*n + 1)};
  if (b.p) memcpy(b.p, out, *n); else b.n = 0;
  munmap(out, ANSWER), munmap(n, 4);
  return b;
}

/* A moment is raw input. Compare the linked C graph with a fresh answer.
 * A seed set can only be published at a new path for review. */
static int moments(const char *src, const char *dest, int count, char **paths) {
  static blob inputs[KEPT], answers[KEPT];
  blob source;
  char so[PATH_LEN], log[PATH_LEN];
  const cap_judge *j = load_judge();
  if (!j || !j->answer || count <= 0 || count > KEPT || read_kept() < 0) return 2;
  for (int i = 0; i < count; i++) {
    FILE *f = fopen(paths[i], "rb");
    char *p = malloc(KEPT_ROOM + 1);
    if (!f || !p) { perror(paths[i]); return 2; }
    size_t n = fread(p, 1, KEPT_ROOM + 1, f);
    int bad = ferror(f) || n > KEPT_ROOM;
    fclose(f);
    if (bad) { fprintf(stderr, "invalid or oversized moment: %s\n", paths[i]); return 2; }
    inputs[i] = (blob){(uint32_t)n, p};
  }
  if (ask(inputs, count, answers, &source) != 1) { fprintf(stderr, "? oracle unavailable\n"); return 2; }
  for (int k = 0; k < 2; k++) if (kept_by[k].n && !same_blob(kept_by[k], source)) {
    fprintf(stderr, "? oracle identity changed\n");
    return 2;
  }
  if (build_tcc(src, text(so, "%s/moment.so", tmp), text(log, "%s/moment.log", tmp))) return 1;
  int wrong = 0;
  for (int i = 0; i < count; i++) {
    blob got = answer_of(j, j->symbol, so, inputs[i]);
    int match = same_blob(got, answers[i]);
    for (int k = 0; k < kept; k++)
      if (same_blob(inputs[i], kept_s[k]) && kept_a[k].n && !same_blob(answers[i], kept_a[k])) match = 0;
    printf("%c %s  C ", match ? '+' : 'x', paths[i]), show_text(got.p, got.n, 100);
    printf("  oracle "), show_text(answers[i].p, answers[i].n, 100), putchar('\n');
    wrong += !match;
    free(got.p);
  }
  printf("answered by %s\n", source.p);
  if (wrong) return 1;
  if (references_changed()) return 2;
  if (dest) {
    char stage[PATH_LEN];
    text(stage, "%s.XXXXXX", dest);
    int fd = mkstemp(stage);
    if (fd < 0) { perror(dest); return 2; }
    FILE *f = fdopen(fd, "wb");
    if (!f) { close(fd); unlink(stage); return 2; }
    int ok = write_blob(f, source);
    for (int i = 0; ok && i < count; i++) ok = write_blob(f, inputs[i]) && write_blob(f, answers[i]);
    if (fclose(f) || !ok || link(stage, dest)) {
      fprintf(stderr, "cannot create new review file %s\n", dest);
      unlink(stage);
      return 2;
    }
    unlink(stage);
  }
  return 0;
}

/* -- The search ------------------------------------------------------------------------------------------------------ */

static void explore(const cap_judge *e, const char *symbol, const char *so, char (*defect)[PATH_LEN], int columns, int w, int jobs, uint64_t seed, double until, chamber *c) {
  batch *b = shared(sizeof *b), *small = shared(sizeof *small);
  uint64_t random = seed * 1000003 + (uint64_t)w;
  sampler a = sampler_for(w, jobs, random);
  int moments = 0;
  static situation start[KEPT];
  for (const char *const *at = e->start; at && *at && moments < 1024; at++) {
    size_t n = strlen(*at);
    if (n > ECHO_ROOM) _exit(2);
    start[moments].n = (uint32_t)n, memcpy(start[moments++].s, *at, n);
  }
  for (int i = 0; i < kept && moments < KEPT; i++) if (kept_s[i].n <= ECHO_ROOM / 4) start[moments].n = kept_s[i].n, memcpy(start[moments++].s, kept_s[i].p, kept_s[i].n);
  if (!moments) moments = 1; /* from nothing */
  while (now_ms() < until) {
    for (b->n = 0; b->n < at_once; b->n++) {
      situation *s = &b->e[b->n];
      const situation *from = &start[echo_random(&random) % (uint64_t)moments];
      s->n = from->n, memcpy(s->s, from->s, from->n);
      for (int k = 1 + (int)(echo_random(&random) % 6); k > 0; k--) s->n = (uint32_t)echo_text(&random, s->s, s->n, ECHO_ROOM);
    }
    char split[ECHOES] = {0};
    const double asked = now_ms();
    listen(e, symbol, so, NULL, b);
    c->heard += b->n;
    pace((now_ms() - asked) / 2);
    for (int i = 0; i < b->n; i++) {
      int none = 0;
      if (tells(b, i, 1) && atomic_compare_exchange_strong(&c->own.state, &none, 1))
        c->own.s = b->e[i], shorten(e, symbol, so, NULL, &c->own.s, small), c->own.state = 2;
    }
    for (int k = 0; k < columns && now_ms() < until; k++) {
      if (c->split[k].state) continue;
      hear(e, symbol, defect[k], b, b->said[2], 0);
      int hit = -1, none = 0;
      for (int i = 0; i < b->n; i++) if (tells(b, i, 0)) {
        split[i] = 1;
        if (hit < 0 || b->e[i].n < b->e[hit].n) hit = i;
      }
      if (hit < 0 || !atomic_compare_exchange_strong(&c->split[k].state, &none, 1)) continue;
      c->split[k].s = b->e[hit], shorten(e, symbol, so, defect[k], &c->split[k].s, small), c->split[k].state = 2;
    }
    for (int i = 0; i < b->n; i++)
      if (!split[i] && b->said[0][i] >= ABNORMAL && b->said[0][i] == b->said[1][i]) sample_echo(&a, c->sample, &b->e[i]);
  }
}

static int consult(const cap_judge *j, const char *so, const chamber *c, int before) {
  static blob asked[KEPT + SAMPLE], answer[KEPT + SAMPLE];
  double t = now_ms();
  int q = kept, wrong = 0, dirty = before != kept;
  memcpy(asked, kept_s, sizeof(blob) * kept);
  for (int i = 0; i < SAMPLE; i++) {
    if (c->sample[i].n == UINT32_MAX) continue;
    blob s = {c->sample[i].n, (char *)c->sample[i].s};
    int k = 0;
    while (k < q && !same_blob(s, asked[k])) k++;
    if (k == q) asked[q++] = s;
  }
  const int selected = kept;
  blob source = kept_by[1].n ? kept_by[1] : kept_by[0];
  const int heard = ask(asked, q, answer, &source);
  if (heard < 0) return 2;
  if (!heard) printf("3. the oracle        is not here: %d new echoes wait for it\n", selected - before);
  else {
    int result = audit_answers(source, answer, 0);
    if (result) return result;
    for (int i = 0; i < q; i++) {
      if (i < before && kept_a[i].n) continue; /* replayed together before the search */
      if (i < selected) kept_a[i] = answer[i], dirty = 1;
      blob mine = answer_of(j, j->symbol, so, asked[i]);
      int differs = !same_blob(mine, answer[i]);
      free(mine.p);
      if (!differs) continue;
      if (wrong++ < 5) printf("  x the oracle answers something else on: "), show_text(asked[i].p, asked[i].n, 160), puts("");
      if (i >= selected && kept < KEPT && wrong <= 5) kept_s[kept] = asked[i], kept_a[kept++] = answer[i], dirty = 1;
    }
    printf("3. the oracle        %d asked: %d new, %d old, %d sampled   %6.0f ms\n", q, selected - before, before, q - selected, now_ms() - t);
    printf("   %d answers differ from the challenger\n   answered by %s\n", wrong, source.p);
  }
  if (dirty ? !save_echoes(source) : references_changed()) {
    fprintf(stderr, "capc: cannot publish echo.bin (concurrent change or I/O error), retry\n");
    return wrong ? 1 : 2;
  }
  return wrong ? 1 : heard ? 0 : 2;
}

static int echo(const char *src, int seconds, uint64_t seed, const char *against) {
  static char s[1 << 18], defect[COLUMNS][PATH_LEN];
  static mutant m[4096];
  static int which[COLUMNS];
  char *survived, so[PATH_LEN], path[PATH_LEN], log[PATH_LEN];
  const cap_judge *j = load_judge();
  const cap_judge *e = j;
  if (!j || !j->answer) { fprintf(stderr, "capc: the judge of %s has no `answer`\n", name); return 2; }
  if (read_kept() < 0) { fprintf(stderr, "capc: cases.bin or echo.bin is broken\n"); return 2; }
  if (!same_oracle()) { fprintf(stderr, "capc: unknown or conflicting oracles, use --propose DIR to recheck\n"); return 2; }
  if (build_tcc(src, text(so, "%s/echo.so", tmp), text(log, "%s/echo.log", tmp))) { fprintf(stderr, "capc: %s does not build\n", src); return 1; }
  report *existing = shared(sizeof *existing);
  echoes(so, existing);
  if (existing->count && existing->r[0].verdict == CAP_FAIL) {
    fprintf(stderr, "capc: %s\n", existing->r[0].why);
    return 1;
  }
  double t = now_ms();
  const int before = kept, n = against ? 1 : plant(src, s, sizeof s, m, 4096, 0, &survived);
  int columns = 0;
  if (against) {
    if (fast(against, "target", existing) || build_tcc(against, text(defect[0], "%s/target.so", tmp), log)) {
      fprintf(stderr, "capc: --against needs a variant that still passes the current judge\n");
      return 2;
    }
    columns = 1;
  } else for (int i = 0; i < n && columns < COLUMNS; i++) {
    if (!survived[i]) continue;
    text(path, "%s/d%d.c", tmp, columns), text(defect[columns], "%s/d%d.so", tmp, columns);
    if (put_mutant(path, s, &m[i]) && !build_tcc(path, defect[columns], log)) which[columns++] = i;
  }
  printf("1. defects           %d planted, %d unnoticed by the judge and %d kept echoes   %6.0f ms\n", n, columns, kept, now_ms() - t), fflush(stdout);

  t = now_ms();
  chamber *c = shared(sizeof *c);
  for (int i = 0; i < SAMPLE; i++) c->sample[i].n = UINT32_MAX;
  const long cores = sysconf(_SC_NPROCESSORS_ONLN);
  const int jobs = cores > 12 ? 12 : cores > 1 ? (int)cores - 1 : 1; /* leaves some for the person */
  int failed = 0, status;
  for (int w = 0; w < jobs; w++) {
    pid_t p = fork();
    if (!p) { prctl(PR_SET_PDEATHSIG, SIGKILL), explore(e, j->symbol, so, defect, columns, w, jobs, seed, t + seconds * 1e3, c); _exit(0); }
    if (p < 0) failed++;
  }
  while (wait(&status) > 0) if (status) failed++;
  if (failed || !c->heard) { fprintf(stderr, "capc: incomplete exploration\n"); return 2; }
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

  int verdict = consult(e, so, c, before);
  if (verdict == 2) return code ? code : 2;
  if (verdict) code = 1;
  if (against) {
    if (code) return code;
    if (!done[0]) { puts("  ? no distinguishing situation found"); return 2; }
    /* The search borrows rows from shared memory. Replay from the published file
     * before claiming that a future save will actually reject this variant. */
    kept = before;
    if (fast(against, "replay", existing) == 1)
      for (int i = 0; i < existing->count; i++)
        if (!strcmp(existing->r[i].id, "echo/answers") && existing->r[i].verdict == CAP_FAIL) return 0;
    puts("  ? the saved evidence did not reject the variant on replay");
    return 2;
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
    report *r = shared(sizeof *r);
    if (strstr(s, "__TINYC__") && !accepts_with_clang(path, r)) set(&under[k], "", "", CAP_FAIL, "Clang builds other code, and it answers something else");
    else check_sanitizers(path, &under[k]);
    clean(), _exit(0);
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

/* These variants never enter the search. Run the same judge twice, varying only the learned rows. */
static int holdout(const char *src, int count, char **paths, report *r) {
  if (edge || !count || read_kept() != 1 || kept <= cases || fast(src, "control", r)) {
    fprintf(stderr, "capc: holdout needs a passing capsule, learned echoes and reserved .c variants\n");
    return 2;
  }
  int caught = 0, extra = 0;
  for (int i = 0; i < count; i++) {
    int status[2];
    for (int pass = 0; pass < 2; pass++) {
      baseline_only = !pass;
      status[pass] = fast(paths[i], "reserved", r);
      for (int k = 0; k < r->count; k++) {
        const result *x = &r->r[k];
        if (x->verdict != CAP_PASS && (x->verdict != CAP_FAIL || !strcmp(x->id, "build") ||
            !strcmp(x->id, "judge/loads") || (pass && !status[0] && strcmp(x->id, "echo/answers")))) {
          fprintf(stderr, "capc: cannot score %s: %s %s\n", paths[i], x->id, x->why);
          return 2;
        }
      }
      if (references_changed()) { fprintf(stderr, "capc: evidence changed during holdout\n"); return 2; }
    }
    if (status[0] && !status[1]) { fprintf(stderr, "capc: inconsistent replay for %s\n", paths[i]); return 2; }
    caught += !!status[0], extra += !status[0] && status[1];
    printf("  %s  %s\n", status[0] ? "baseline" : status[1] ? "echoes  " : "survived", paths[i]);
  }
  printf("holdout: baseline %d/%d, with echoes %d/%d, additional %d\n", caught, count, caught + extra, count, extra);
  return caught + extra != count;
}
