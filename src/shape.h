/* Shape: is the code as complex as it needs to be, and no more?
 *
 * There is no limit on lines or branches. A decision (if, loop, ?:) has to pay for itself: when it is forced
 * one way, either the judge notices, or the capsule gets slower than its own noise. A decision that does
 * neither is not needed, or the judge is missing a case. Both are worth knowing, and both fail.
 * The other rules have no number either: one job per capsule, and no memory of earlier calls. */
#ifndef SHAPE_H
#define SHAPE_H

enum { MAX_FNS = 256, MAX_DECISIONS = 1024, MAX_NAMES = 64 };
typedef struct { char name[64]; int start, from, to, line, lines, decisions, depth, exported, group; } fn;
typedef struct { int from, to, line, fn, force, loop; } decision; /* the condition is text[from, to) */
typedef struct { int verdict, built; double ns, low, high; } outcome;

static char code[1 << 18], bare[1 << 18]; /* bare: the same length, comments, strings and directives blanked */
static fn fns[MAX_FNS];
static decision dec[MAX_DECISIONS];
static int fn_count, dec_count;

static int word_at(int i, const char *w) {
  size_t n = strlen(w);
  return !strncmp(bare + i, w, n) && !isalnum((unsigned char)bare[i + (int)n]) && bare[i + (int)n] != '_' &&
         (i == 0 || (!isalnum((unsigned char)bare[i - 1]) && bare[i - 1] != '_'));
}
static int skip_space(int i) { while (isspace((unsigned char)bare[i])) i++; return i; }
static int line_of(int i) { int n = 1; for (int k = 0; k < i; k++) n += code[k] == '\n'; return n; }

static int closing(int i) { /* the bracket that closes the one at i */
  int d = 0;
  for (; bare[i]; i++) {
    if (strchr("([{", bare[i])) d++;
    else if (strchr(")]}", bare[i]) && --d == 0) return i;
  }
  return i;
}

static void blank(void) {
  int n = (int)strlen(code), start = 1;
  memcpy(bare, code, (size_t)n + 1);
#define WIPE(k) do { if (bare[k] != '\n') bare[k] = ' '; } while (0)
  for (int i = 0; i < n; i++) {
    if (code[i] == '\n') { start = 1; continue; }
    if (code[i] == '/' && code[i + 1] == '*') { while (i < n && !(code[i] == '*' && code[i + 1] == '/' )) { WIPE(i); i++; } WIPE(i); i++; WIPE(i); continue; }
    if (code[i] == '/' && code[i + 1] == '/') { while (i < n && code[i] != '\n') { WIPE(i); i++; } i--; continue; }
    if (code[i] == '#' && start) { while (i < n && (code[i] != '\n' || code[i - 1] == '\\')) { WIPE(i); i++; } i--; continue; }
    if (code[i] == '"' || code[i] == '\'') {
      char q = code[i];
      for (i++; i < n && code[i] != q; i++) { if (code[i] == '\\') { WIPE(i); i++; } WIPE(i); }
    }
    if (!isspace((unsigned char)code[i])) start = 0;
  }
#undef WIPE
}

static void decide(int from, int to, int f, int force, int loop) {
  if (dec_count < MAX_DECISIONS && from < to) dec[dec_count++] = (decision){from, to, line_of(from), f, force, loop};
}

static void read_body(int f) {
  int depth = 0;
  for (int i = fns[f].from; i < fns[f].to; i++) {
    if (bare[i] == '{') { if (++depth - 1 > fns[f].depth) fns[f].depth = depth - 1; continue; }
    if (bare[i] == '}') { depth--; continue; }
    int is_if = word_at(i, "if"), is_for = word_at(i, "for"), is_while = word_at(i, "while");
    if (is_if || is_for || is_while) {
      int open = skip_space(i + (is_if ? 2 : is_for ? 3 : 5)), shut = closing(open), a = open + 1, b = shut;
      if (bare[open] != '(') continue;
      fns[f].decisions++;
      if (is_for) {
        int d = 0;
        for (a = open + 1; a < shut && (d || bare[a] != ';'); a++) d += (strchr("([{", bare[a]) != NULL) - (strchr(")]}", bare[a]) != NULL);
        for (b = ++a; b < shut && (d || bare[b] != ';'); b++) d += (strchr("([{", bare[b]) != NULL) - (strchr(")]}", bare[b]) != NULL);
        if (skip_space(a) >= b) continue; /* for (;;) decides nothing */
      }
      decide(a, b, f, 0, !is_if); /* a loop forced true would never end: only its absence is tried */
      if (is_if) decide(a, b, f, 1, 0);
    } else if (bare[i] == '?') {
      int a = i - 1, d = 0;
      for (; a > fns[f].from; a--) {
        if (strchr(")]}", bare[a])) d++;
        else if (d && strchr("([{", bare[a])) d--;
        else if (!d && (strchr("([{,;?:", bare[a]) || (bare[a] == '=' && bare[a + 1] != '=' && !strchr("=!<>", bare[a - 1])) || (bare[a] == 'n' && a > 5 && word_at(a - 5, "return")))) break;
      }
      fns[f].decisions++;
      decide(a + 1, i, f, 0, 0), decide(a + 1, i, f, 1, 0);
    }
  }
}

/* Finds functions and, outside or inside them, data that is remembered between calls. */
static void read_code(char *memory, size_t size) {
  int start = 0;
  *memory = 0, fn_count = dec_count = 0;
  blank();
#define HAS(w) ({ int has_ = 0; for (int k_ = start; k_ < i; k_++) has_ |= word_at(k_, w); has_; })
  for (int i = 0; bare[i]; i++) {
    if (bare[i] == ';' || bare[i] == '}') {
      if (bare[i] == ';' && !HAS("typedef") && !HAS("extern") && !HAS("const") && !HAS("enum") && !HAS("_Static_assert")) {
        int s = skip_space(start), paren = 0, words = 0;
        for (int k = s; k < i && bare[k] != '='; k++) paren |= bare[k] == '(', words += isalpha((unsigned char)bare[k]) && !isalnum((unsigned char)bare[k - (k > 0)]) && bare[k - (k > 0)] != '_';
        if (s < i && !paren && words > 1 && !(HAS("struct") && words < 3)) snprintf(memory, size, "line %d: `%.*s`", line_of(s), i - s > 60 ? 60 : i - s, code + s);
      }
      start = i + 1;
    } else if (bare[i] == '{') {
      int k = i - 1, end = closing(i);
      while (k > start && isspace((unsigned char)bare[k])) k--;
      if (bare[k] == ')' && fn_count < MAX_FNS) {
        int d = 0;
        for (; k > start; k--) { d += (bare[k] == ')') - (bare[k] == '('); if (!d) break; }
        while (k > start && !isalnum((unsigned char)bare[k - 1]) && bare[k - 1] != '_') k--;
        int e = k;
        while (k > start && (isalnum((unsigned char)bare[k - 1]) || bare[k - 1] == '_')) k--;
        fn *f = &fns[fn_count];
        *f = (fn){.start = start, .from = i, .to = end, .line = line_of(k), .lines = line_of(end) - line_of(k) + 1, .exported = !HAS("static"), .group = fn_count};
        snprintf(f->name, sizeof f->name, "%.*s", e - k, bare + k);
        for (int q = i; q < end; q++)
          if (word_at(q, "static")) {
            int semi = q, fixed = 0;
            while (bare[semi] && bare[semi] != ';') fixed |= word_at(semi, "const"), semi++;
            if (!fixed) snprintf(memory, size, "line %d, in %s: `%.*s`", line_of(q), f->name, semi - q > 50 ? 50 : semi - q, code + q);
          }
        read_body(fn_count++);
        start = end + 1;
      }
      i = end;
    }
  }
#undef HAS
}

/* Does function a use b, directly or through a macro of this file that names it? */
static int uses_fn(int a, const char *b) {
  for (int i = fns[a].from; i < fns[a].to; i++) if (word_at(i, b)) return 1;
  for (char *d = code; (d = strstr(d, "#define ")); d++) {
    char macro[64] = "";
    char *end = d, *hit;
    sscanf(d + 8, "%63[A-Za-z0-9_]", macro);
    while (*end && (*end != '\n' || end[-1] == '\\')) end++;
    if ((hit = strstr(d + 8 + strlen(macro), b)) && hit < end && *macro && strcmp(macro, b))
      for (int i = fns[a].from; i < fns[a].to; i++) if (word_at(i, macro)) return 1;
  }
  return 0;
}

static int group_of(int i) { while (fns[i].group != i) i = fns[i].group; return i; }

/* Do two functions speak of the same type, one that this contract declares? */
static int share_type(const char *contract, const fn *a, const fn *b) {
  char type[64];
  for (const char *p = contract; (p = strchr(p, '}')); p++) {
    if (sscanf(p, "} %63[A-Za-z0-9_];", type) != 1) continue;
    int in[2] = {0, 0};
    for (int k = 0; k < 2; k++) for (int i = (k ? b : a)->start; i < (k ? b : a)->from && !in[k]; i++) in[k] = word_at(i, type);
    if (in[0] && in[1]) return 1;
  }
  return 0;
}

static void one_job(result *r) { /* functions that call each other, are called by the same one or share a type of the contract */
  static char contract[1 << 16];
  char path[PATH_LEN];
  slurp(text(path, "%s/capsule.h", dir), contract, sizeof contract);
  int calls[MAX_FNS] = {0};
  for (int a = 0; a < fn_count; a++) for (int b = a + 1; b < fn_count; b++) if (fns[a].exported && fns[b].exported && share_type(contract, &fns[a], &fns[b])) fns[group_of(a)].group = group_of(b);
  for (int a = 0; a < fn_count; a++)
    for (int b = 0; b < fn_count; b++)
      if (a != b && uses_fn(a, fns[b].name)) fns[group_of(a)].group = group_of(b), calls[b]++;
  int first = -1;
  for (int i = 0; i < fn_count; i++) {
    if (!fns[i].exported && !calls[i]) { set(r, "shape/one-job", "Inspected", CAP_FAIL, "nothing uses `%s`", fns[i].name); return; }
    if (!fns[i].exported) continue;
    if (first < 0) first = i;
    else if (group_of(first) != group_of(i)) { set(r, "shape/one-job", "Inspected", CAP_FAIL, "`%s` and `%s` share no code and no type: two capsules", fns[first].name, fns[i].name); return; }
  }
  set(r, "shape/one-job", "Inspected", CAP_PASS, "%d functions, one group", fn_count);
}

static int put_variant(const char *path, const decision *d) {
  FILE *o = fopen(path, "w");
  int from = 0;
  if (!o) return 1;
  if (d) { /* the condition is still evaluated for what it does, not for what it says */
    fprintf(o, "%.*s", d->from, code);
    fprintf(o, "((void)(%.*s), %d)", d->to - d->from, code + d->from, d->force);
    from = d->to;
  }
  fputs(code + from, o);
  return fclose(o);
}

/* A reason accepts one decision nobody notices: `the line, without its indent<TAB>reason` in decisions.tsv. */
static int reason_for(const decision *d, int *used, int *total) {
  char path[PATH_LEN], l[600];
  int a = d ? d->from : 0, n = 0, hit = 0;
  while (a > 0 && code[a - 1] != '\n') a--;
  while (isspace((unsigned char)code[a])) a++;
  FILE *f = fopen(text(path, "%s/decisions.tsv", dir), "r");
  while (f && fgets(l, sizeof l, f)) {
    char *tab = strchr(l, '\t');
    if (!tab || *l == '#') continue;
    if (d && !strncmp(code + a, l, (size_t)(tab - l)) && n < MAX_NAMES) used[n] = 1, hit = 1;
    n++;
  }
  if (f) fclose(f);
  *total = n;
  return hit;
}

static double time_so(const char *so, double *low, double *high, int rounds) {
  static double *m, all[64];
  if (!m) m = shared(sizeof *m);
  for (int k = 0; k < rounds; k++) {
    *m = 0;
    pid_t p = fork();
    if (p == 0) {
      double best = 0, start;
      patience(10), sandbox();
      cap_fn f = load_subject(so, warm->symbol);
      if (!f) _exit(1);
      warm->work(f), start = now_ms();
      for (int i = 0; i < 3 || (i < 9 && now_ms() - start < 20); i++) { /* what takes long varies less */ double s = now_ms(); warm->work(f); s = now_ms() - s; if (!i || s < best) best = s; }
      *m = best / warm->units * 1e6;
      _exit(0);
    }
    waitpid(p, NULL, 0), all[k] = *m;
  }
  qsort(all, (size_t)rounds, sizeof *all, by_value);
  *low = all[0], *high = all[rounds - 1];
  return all[rounds / 2];
}

/* -- Finding what shows a decision --------------------------------------------------------------- */

enum { AT_A_TIME = 16 };
typedef struct { uint64_t said[KEPT]; } heard;

/* What a build says to each file. One that is too long, or takes too long, says nothing. */
static void hear_files(const char *so, char **files, int n, const heard *usual, heard *to) {
  batch *b = shared(sizeof *b);
  for (int from = 0; from < n; from += b->n) {
    for (b->n = 0; b->n < AT_A_TIME && from + b->n < n; b->n++) {
      FILE *f = fopen(files[from + b->n], "rb");
      b->e[b->n].n = f ? (uint32_t)fread(b->e[b->n].s, 1, ECHO_ROOM, f) : 0;
      b->said[0][b->n] = usual ? usual->said[from + b->n] : REFUSED;
      if (f) fclose(f);
    }
    hear(warm, warm->symbol, so, b, b->said[2], 0);
    memcpy(to->said + from, b->said[2], sizeof(uint64_t) * (size_t)b->n);
  }
  munmap(b, sizeof *b);
}

/* Names the fewest files that show the decisions no answer depends on yet: situations worth asking the oracle about. */
static void find_shown(const outcome *o, char **files, int n) {
  static int shown_by[MAX_DECISIONS];
  char path[PATH_LEN], so[PATH_LEN]; /* built by Clang: there is far more to hear than to build */
  heard *said = shared((size_t)(dec_count + 1) * sizeof *said), *usual = &said[dec_count];
  if (n > KEPT) n = KEPT;
  if (put_variant(text(path, "%s/h.c", tmp), NULL) || build_clang(path, text(so, "%s/h.so", tmp))) return;
  hear_files(so, files, n, NULL, usual);
  for (int w = 0; w < JOBS; w++)
    if (fork() == 0) {
      text(path, "%s/h%d.c", tmp, w), text(so, "%s/h%d.so", tmp, w);
      for (int i = 0, turn = 0; i < dec_count; i++)
        if (o[i].built && o[i].verdict == CAP_PASS && turn++ % JOBS == w && !put_variant(path, &dec[i]) && !build_clang(path, so)) hear_files(so, files, n, usual, &said[i]);
      _exit(0);
    }
  while (wait(NULL) > 0) {}
  for (int best = 0, most = 1; most; ) {
    most = 0;
    for (int k = 0; k < n; k++) {
      int gain = 0;
      for (int i = 0; i < dec_count; i++) gain += !shown_by[i] && usual->said[k] >= ABNORMAL && said[i].said[k] && said[i].said[k] != usual->said[k];
      if (gain > most) most = gain, best = k;
    }
    if (most) printf("  > shows %d more: %s\n", most, files[best]);
    for (int i = 0; most && i < dec_count; i++) shown_by[i] |= said[i].said[best] && said[i].said[best] != usual->said[best];
  }
}

static int shape(const char *src, report *out, int verbose, char **files, int n) {
  char memory[200], path[PATH_LEN], so[PATH_LEN];
  FILE *f = fopen(src, "r");
  size_t len = f ? fread(code, 1, sizeof code - 1, f) : 0;
  if (f) fclose(f);
  code[len] = 0, memset(out, 0, sizeof *out);
  read_code(memory, sizeof memory);
  if (*memory) set(&out->r[out->count++], "shape/no-memory", "Inspected", CAP_FAIL, "remembers between calls, %s", memory);
  else set(&out->r[out->count++], "shape/no-memory", "Inspected", CAP_PASS, "nothing is remembered between calls");
  one_job(&out->r[out->count++]);
  result *r = &out->r[out->count++];
  if (!edge && !(warm = load_judge())) return set(r, "shape/decisions-pay", "Compared", CAP_UNRESOLVED, "the judge does not load"), 1;
  outcome *o = shared((size_t)(dec_count + 1) * sizeof *o);
  report *side = shared(sizeof *side);
  if (put_variant(text(path, "%s/v.c", tmp), NULL) || fast(path, "v", side)) return set(r, "shape/decisions-pay", "Compared", CAP_UNRESOLVED, "the capsule itself is not accepted: run `fast` first"), 1;
  for (int w = 0; w < JOBS; w++)
    if (fork() == 0) {
      report *q = shared(sizeof *q);
      char p[PATH_LEN], id[32];
      snprintf(id, sizeof id, "v%d", w), text(p, "%s/v%d.c", tmp, w);
      for (int i = w; i < dec_count; i += JOBS) {
        if (put_variant(p, &dec[i])) _exit(1);
        o[i].verdict = fast(p, id, q) ? CAP_FAIL : CAP_PASS, o[i].built = !(q->count == 1 && !strcmp(q->r[0].id, "build"));
        if (o[i].verdict == CAP_PASS && !edge && strstr(code, "__TINYC__")) { /* TinyCC did not see all of this code */
          char was[sizeof tmp];
          memcpy(was, tmp, sizeof was), snprintf(tmp + strlen(tmp), 8, "/c%d", w), mkdir(tmp, 0700);
          if (!accepts_with_clang(p, q)) o[i].verdict = CAP_FAIL;
          clean(), memcpy(tmp, was, sizeof was);
        }
      }
      _exit(0);
    }
  while (wait(NULL) > 0) {}
  if (n && !edge && warm->answer) return find_shown(o, files, n), set(r, "shape/decisions-pay", "Compared", CAP_UNRESOLVED, "only looked for what shows them"), 1;
  int behavior = 0, speed = 0, kept = 0, unpaid = 0, unknown = 0, used[MAX_NAMES] = {0}, reasons = 0;
  char first[300] = "";
  for (int i = 0; i < dec_count; i++) {
    if (!o[i].verdict || !o[i].built) { unknown++; if (verbose) printf("  ? line %d, %s: forced %s, it does not build\n", dec[i].line, fns[dec[i].fn].name, dec[i].force ? "true" : "false"); continue; }
    if (o[i].verdict == CAP_FAIL) { behavior++; continue; }
    const int timed = !edge && warm->work;
    double low = 0, high = 0, vlow = 0, vhigh = 0; /* side by side with the original, so a slow moment hits both */
    text(so, "%s/v.so", tmp), put_variant(path, NULL);
    if (timed) build_clang(path, so);
    char vs[PATH_LEN], vp[PATH_LEN];
    if (timed && (put_variant(text(vp, "%s/w.c", tmp), &dec[i]) || build_clang(vp, text(vs, "%s/w.so", tmp)))) { unknown++; continue; }
    double base = timed ? time_so(so, &low, &high, 7) : 0, mine = timed ? time_so(vs, &vlow, &vhigh, 7) : 0, again_low, again_high = 0;
    if (timed) time_so(so, &again_low, &again_high, 7);
    if (again_high > high) high = again_high;
    const char *what = dec[i].force ? "true" : "false";
    int a = dec[i].from, b = dec[i].to;
    while (isspace((unsigned char)code[a])) a++;
    if (vlow > high && base > 0) { speed++; if (verbose) printf("  + line %d, %s: `%.*s` changes no answer, and %.0f%% more time without it\n", dec[i].line, fns[dec[i].fn].name, b - a, code + a, (mine / base - 1) * 100); }
    else if (reason_for(&dec[i], used, &reasons)) kept++;
    else {
      if (!unpaid++) snprintf(first, sizeof first, "line %d, %s: `%.*s` could always be %s", dec[i].line, fns[dec[i].fn].name, b - a > 80 ? 80 : b - a, code + a, what);
      printf("  x line %d, %s: `%.*s` could always be %s: same answers, same time\n", dec[i].line, fns[dec[i].fn].name, b - a, code + a, what);
    }
  }
  reason_for(NULL, used, &reasons);
  int stale = 0;
  for (int i = 0; i < reasons && i < MAX_NAMES; i++) stale += !used[i];
  if (unpaid) set(r, "shape/decisions-pay", "Compared", CAP_FAIL, "%d of %d: %s", unpaid, dec_count, first);
  else if (stale) set(r, "shape/decisions-pay", "Compared", CAP_FAIL, "%d reasons in decisions.tsv excuse nothing any more", stale);
  else if (unknown) set(r, "shape/decisions-pay", "Compared", CAP_UNRESOLVED, "%d of %d could not be tried", unknown, dec_count);
  else set(r, "shape/decisions-pay", "Compared", CAP_PASS, "%d ways to force a decision: %d change an answer, %d cost time, %d kept for a reason", dec_count, behavior, speed, kept);
  if (verbose) { /* where to look, never a verdict */
    int big = 0, sum = 0;
    for (int i = 0; i < fn_count; i++) { sum += fns[i].decisions; if (fns[i].decisions > fns[big].decisions) big = i; }
    if (fn_count) printf("  most decisions: %s, %d of the capsule's %d, in %d lines, %d deep\n", fns[big].name, fns[big].decisions, sum, fns[big].lines, fns[big].depth);
  }
  for (int i = 0; i < out->count; i++) if (out->r[i].verdict != CAP_PASS) return 1;
  return 0;
}
#endif
