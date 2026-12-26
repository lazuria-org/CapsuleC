/* capc: decides whether a capsule's challenger holds what its judge asks.
 *   capc fast DIR       on every save: build with TinyCC, run the judge
 *   capc check DIR      everything, with Clang, sanitizers, targets, proof and timing [--json]
 *   capc watch DIR      `fast` each time the challenger is saved, without a restart
 *   capc calibrate DIR  each broken example must be rejected by the criterion it names
 *   capc mutate DIR     breaks the challenger one token at a time and lists what nobody noticed
 *   capc shape DIR      every decision must change an answer or save time [--src FILE] [--quiet]
 *   capc echo DIR       looks for situations that tell the challenger from its defects, and asks the oracle [--seconds N] [--seed N]
 *   capc record DIR     stores the measured time as the record of this CPU
 *   capc lab DIR        judges and times every idea in DIR/lab at once [--prove] [--live] [--judge-only] [--chaos] [-j N] [--from IDEAS] */
#define _GNU_SOURCE
#include "../include/capsule.h"
#include "../include/echo_text.h"
#include "sandbox.h"
#include <ctype.h>
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

enum { MAX_RESULTS = 24, JOBS = 8, PATH_LEN = 512 };
typedef struct { char id[40], seal[24], why[400]; int verdict; double ms; } result;
typedef struct { int count, current; result r[MAX_RESULTS]; } report;

static char dir[256], name[64], tmp[128], tools[256], judge_so[PATH_LEN];
static char uses[8][PATH_LEN]; /* the sources of the capsules this one is built on, from uses.txt */
static const char *const WORD[] = {"unresolved", "pass", "fail"};

static double now_ms(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (double)t.tv_sec * 1e3 + (double)t.tv_nsec / 1e6;
}

static void *shared(size_t size) {
  void *m = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
  if (m == MAP_FAILED) { perror("mmap"); exit(2); }
  return m;
}

static char *text(char *out, const char *fmt, ...) { /* a path, or stop: never a truncated one */
  va_list a;
  va_start(a, fmt);
  int n = vsnprintf(out, PATH_LEN, fmt, a);
  va_end(a);
  if (n < 0 || n >= PATH_LEN) { fprintf(stderr, "capc: path too long\n"); exit(2); }
  return out;
}

static void set(result *r, const char *id, const char *seal, int verdict, const char *fmt, ...) {
  va_list a;
  if (id != r->id) snprintf(r->id, sizeof r->id, "%s", id); /* a result may be set again by its own name */
  if (seal != r->seal) snprintf(r->seal, sizeof r->seal, "%s", seal);
  r->verdict = verdict;
  va_start(a, fmt);
  vsnprintf(r->why, sizeof r->why, fmt, a);
  va_end(a);
}

/* Runs a program; its output goes to `log`. Exit code, or minus the signal that ended it. */
static int run(const char *log, unsigned seconds, char *const argv[]) {
  pid_t p = fork();
  if (p == 0) {
    prctl(PR_SET_PDEATHSIG, SIGKILL); /* never outlives who asked for it */
    int fd = open(log, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    dup2(fd, 1), dup2(fd, 2);
    alarm(seconds);
    execvp(argv[0], argv);
    _exit(127);
  }
  int st = 0;
  if (p < 0 || waitpid(p, &st, 0) < 0) return 127;
  return WIFEXITED(st) ? WEXITSTATUS(st) : -WTERMSIG(st);
}
#define RUN(log, seconds, ...) run(log, seconds, (char *const[]){__VA_ARGS__, NULL})

static void line_with(const char *log, const char *word, char *out, size_t size) {
  FILE *f = fopen(log, "r");
  char l[400];
  out[0] = 0;
  while (f && fgets(l, sizeof l, f))
    if (strstr(l, word)) { snprintf(out, size, "%.*s", (int)strcspn(l, "\n"), l); break; }
  if (f) fclose(f);
}

/* -- Judging, in a child that may only compute ------------------------------------------------ */

static const cap_judge *load_judge(void) {
  void *h = dlopen(judge_so, RTLD_NOW | RTLD_LOCAL);
  const cap_judge *(*get)(void) = NULL;
  if (h) *(void **)&get = dlsym(h, "capsule_judge");
  return get ? get() : NULL;
}

static cap_fn load_subject(const char *so, const char *symbol) {
  void *h = dlopen(so, RTLD_NOW | RTLD_LOCAL);
  cap_fn f = NULL;
  if (h) *(void **)&f = dlsym(h, symbol);
  return f;
}

/* A Lab worker keeps the judge loaded, and hides from the challenger the memory it shares with others. */
static const cap_judge *warm;
static void *hidden;
static size_t hidden_size;

static void judge(const char *so, report *out, unsigned seconds) {
  memset(out, 0, sizeof *out);
  pid_t p = fork();
  if (p == 0) {
    prctl(PR_SET_PDEATHSIG, SIGKILL), alarm(seconds);
    if (hidden) munmap(hidden, hidden_size);
    const cap_judge *j = warm ? warm : load_judge();
    if (!j) _exit(8);
    for (size_t i = 0; i < j->count; i++) set(&out->r[i], j->checks[i].id, j->checks[i].seal, CAP_UNRESOLVED, "did not run");
    out->count = (int)j->count;
    sandbox(); /* before the challenger is loaded: loading can already run code */
    cap_fn f = load_subject(so, j->symbol);
    if (!f) _exit(7);
    for (int i = 0; i < out->count; i++) {
      double t = now_ms();
      out->current = i;
      out->r[i].verdict = (int)j->checks[i].check(f, out->r[i].why, sizeof out->r[i].why);
      out->r[i].ms = now_ms() - t;
    }
    _exit(0);
  }
  int st = 0;
  waitpid(p, &st, 0);
  result *r = &out->r[out->current];
  if (WIFSIGNALED(st) && WTERMSIG(st) == SIGSYS)
    set(&out->r[out->count++], "safety/sandbox", "Compared", CAP_FAIL, "asked the system for something other than memory");
  else if (WIFSIGNALED(st) && out->count)
    set(r, r->id, r->seal, CAP_FAIL, WTERMSIG(st) == SIGALRM ? "did not finish in %us" : "crashed after touching memory outside its buffers (%us limit)", seconds);
  else if (WIFEXITED(st) && WEXITSTATUS(st))
    out->count = 0, set(&out->r[out->count++], "judge/loads", "Inspected", CAP_FAIL, "could not load the judge or `%s` (code %d)", name, WEXITSTATUS(st));
}

/* Learned from the capsule `diff` of Worldline 3 (catalog.tsv): a capsule that borrows memory must refuse when
 * it is too little. Asked of every capsule whose contract takes an arena, whether or not its judge thought of it. */
static void starve(const char *so, report *out) {
  char header[PATH_LEN], l[400];
  const cap_judge *j = warm ? warm : load_judge();
  line_with(text(header, "%s/capsule.h", dir), "arena *", l, sizeof l);
  if (!j || (!*l && !j->starve) || out->count >= MAX_RESULTS) return;
  result *r = &out->r[out->count++];
  if (!j->starve) { set(r, "memory/refuses", "Compared", CAP_UNRESOLVED, "it borrows an arena, and no case runs out of it"); return; }
  int refused = 0, finished = 0;
  for (int i = 0; i < j->steps; i++) {
    int st = 0;
    pid_t p = fork();
    if (p == 0) {
      int null = open("/dev/null", O_WRONLY);
      dup2(null, 2), prctl(PR_SET_PDEATHSIG, SIGKILL), alarm(5);
      if (hidden) munmap(hidden, hidden_size);
      sandbox_as(1);
      cap_fn f = load_subject(so, j->symbol);
      if (!f) _exit(7);
      j->starve(f, i), _exit(0);
    }
    waitpid(p, &st, 0);
    if (WIFEXITED(st) && WEXITSTATUS(st) == 0) finished++;
    else if (WIFEXITED(st) && WEXITSTATUS(st) == 2) refused++;
    else { set(r, "memory/refuses", "Compared", CAP_FAIL, "step %d: %s", i, WIFSIGNALED(st) && WTERMSIG(st) == SIGSEGV ? "wrote or read outside the memory it was lent" : "neither finished nor refused"); return; }
  }
  if (!refused || !finished) set(r, "memory/refuses", "Compared", CAP_UNRESOLVED, "%d steps refused and %d finished: the case must reach both", refused, finished);
  else set(r, "memory/refuses", "Compared", CAP_PASS, "too little memory %d times: refused, nothing written outside; %d times it was enough", refused, finished);
}

static void echoes(const char *so, report *out); /* echo.h */
static int brief; /* one failure is enough: for planted defects */

static int build_tcc(const char *src, const char *so, const char *log) {
  char tcc[PATH_LEN], lib[PATH_LEN];
  text(tcc, "%s/usr/bin/tcc", tools), text(lib, "-B%s/usr/lib/x86_64-linux-gnu/tcc", tools);
  char *argv[8 + 8] = {tcc, lib, "-shared", "-o", (char *)so, (char *)src};
  for (int i = 0; i < 8 && *uses[i]; i++) argv[6 + i] = uses[i];
  return run(log, 10, argv);
}

static int fast(const char *src, const char *id, report *out) {
  char so[PATH_LEN], log[PATH_LEN];
  double t = now_ms();
  text(so, "%s/%s.so", tmp, id), text(log, "%s/%s.log", tmp, id);
  memset(out, 0, sizeof *out);
  if (build_tcc(src, so, log)) {
    char e[300];
    line_with(log, "error", e, sizeof e);
    set(&out->r[out->count++], "build", "Inspected", CAP_FAIL, "%s", e);
  } else {
    double built = now_ms() - t;
    judge(so, out, 5);
    int bad = 0;
    for (int i = 0; i < out->count; i++) bad += out->r[i].verdict != CAP_PASS;
    if (!brief || !bad) echoes(so, out);
    if (!brief || (!bad && out->r[out->count - 1].verdict == CAP_PASS)) starve(so, out);
    result *r = &out->r[out->count++];
    set(r, "build", "Inspected", CAP_PASS, "TinyCC");
    r->ms = built;
  }
  unlink(so), unlink(log);
  for (int i = 0; i < out->count; i++) if (out->r[i].verdict != CAP_PASS) return 1;
  return 0;
}

/* -- The full lane ---------------------------------------------------------------------------- */

/* Is this function in the contract of a capsule declared in uses.txt? */
static int is_port(const char *symbol) {
  char h[PATH_LEN], l[300], call[210];
  snprintf(call, sizeof call, "%s(", symbol);
  for (int i = 0; i < 8 && *uses[i]; i++) {
    text(h, "%.*s/capsule.h", (int)(strrchr(uses[i], '/') - uses[i]), uses[i]);
    line_with(h, call, l, sizeof l);
    if (*l) return 1;
  }
  return 0;
}

static void check_symbols(const char *src, result *r) {
  char o[PATH_LEN], log[PATH_LEN], l[300], bad[200] = "";
  text(o, "%s/sym.o", tmp), text(log, "%s/sym.log", tmp);
  if (RUN(log, 30, "clang", "-O2", "-fPIC", "-c", (char *)src, "-o", o) || RUN(log, 10, "nm", "-u", o)) {
    set(r, "safety/no-system", "Inspected", CAP_FAIL, "does not build");
    return;
  }
  FILE *f = fopen(log, "r");
  while (f && fgets(l, sizeof l, f)) {
    char s[200] = "";
    sscanf(l, " U %199s", s);
    if (*s && strcmp(s, "memcpy") && strcmp(s, "memset") && strcmp(s, "memmove") && strcmp(s, "memcmp") && strcmp(s, "bcmp") && strcmp(s, "memchr") && strcmp(s, "strlen") && !is_port(s)) snprintf(bad, sizeof bad, "%s", s);
  }
  if (f) fclose(f);
  if (*bad) set(r, "safety/no-system", "Inspected", CAP_FAIL, "calls `%s`", bad);
  else set(r, "safety/no-system", "Inspected", CAP_PASS, *uses[0] ? "calls only the capsules it declares" : "calls nothing outside itself");
}

static void check_sanitizers(const char *src, result *r) {
  char exe[PATH_LEN], log[PATH_LEN], main_c[PATH_LEN], judge_c[PATH_LEN], e[300];
  text(exe, "%s/san", tmp), text(log, "%s/san.log", tmp), text(main_c, "%s/san.c", tmp), text(judge_c, "%s/judge.c", dir);
  char *real = realpath(dir, NULL);
  FILE *f = fopen(main_c, "w");
  if (!real || !f) { set(r, "safety/undefined-behavior", "Compared", CAP_UNRESOLVED, "no room for the driver"); return; }
  fprintf(f, "#include <stdio.h>\n#include <stdlib.h>\n#include \"%s/../../include/capsule.h\"\n#include \"%s/capsule.h\"\n"
             "#define SANDBOX_SANITIZER\n#include \"%.*s/sandbox.h\"\n__attribute__((constructor(101))) static void before(void) { sandbox(); }\n"
             "int main(void) { static char w[400]; const cap_judge *j = capsule_judge();\n"
             "for (size_t i = 0; i < j->count; i++) j->checks[i].check((cap_fn)%s, w, sizeof w);\n", real, real, (int)(strrchr(__FILE__, '/') - __FILE__), __FILE__, name);
  char echo_c[PATH_LEN], kept_[PATH_LEN];
  const int echoing = !access(text(echo_c, "%s/echo.c", dir), R_OK);
  if (echoing && !access(text(kept_, "%s/echo.bin", real), R_OK)) /* each situation in a piece of its own size */
    fprintf(f, "FILE *k = fopen(\"%s\", \"rb\"); unsigned n; int part = 0; char *out = malloc(1 << 20); const cap_echo *e = capsule_echo();\n"
               "for (; k && fread(&n, 4, 1, k) == 1; part++) { char *s = malloc(n); if (fread(s, 1, n, k) != n) return 9; if (part %% 2) e->answer((cap_fn)%s, s, n, out, 1 << 20); free(s); }\n", kept_, name);
  fputs("return 0; }\n", f);
  free(real);
  fclose(f);
  setenv("ASAN_OPTIONS", "detect_leaks=0:symbolize=0", 1), setenv("UBSAN_OPTIONS", "symbolize=0", 1);
  char *build[8 + 13] = {"clang", "-O1", "-g", "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-w", main_c, judge_c, (char *)src, "-o", exe};
  int parts = 11;
  for (int i = 0; i < 8 && *uses[i]; i++) build[parts++] = uses[i];
  if (echoing) build[parts++] = echo_c;
  int bad = run(log, 60, build);
  if (bad) { set(r, "safety/undefined-behavior", "Compared", CAP_FAIL, "does not build with sanitizers"); return; }
  bad = RUN(log, 60, exe);
  line_with(log, bad ? "rror" : "\n", e, sizeof e);
  if (bad == -SIGSYS) set(r, "safety/undefined-behavior", "Compared", CAP_UNRESOLVED, "stopped by the sandbox");
  else if (bad) set(r, "safety/undefined-behavior", "Compared", CAP_FAIL, "%s", *e ? e : "stopped under sanitizers");
  else set(r, "safety/undefined-behavior", "Compared", CAP_PASS, "every scenario clean under ASan and UBSan");
}

static void check_targets(const char *src, result *r) {
  static const char *const T[] = {"x86_64-linux-gnu", "x86_64-pc-windows-msvc", "aarch64-linux-gnu", "x86_64-apple-macos11", "arm64-apple-macos11"};
  char log[PATH_LEN], t[80], e[300], header[PATH_LEN];
  text(log, "%s/target.log", tmp), text(header, "%s/string.h", tmp);
  /* the other systems' headers are not here: these functions are the same, and exist, in all of them */
  FILE *f = fopen(header, "w");
  if (!f) { set(r, "portability/builds", "Inspected", CAP_UNRESOLVED, "no room for string.h"); return; }
  fputs("#pragma once\n#include <stddef.h>\nvoid *memcpy(void *, const void *, size_t);\nvoid *memmove(void *, const void *, size_t);\n"
        "void *memset(void *, int, size_t);\nint memcmp(const void *, const void *, size_t);\nvoid *memchr(const void *, int, size_t);\nsize_t strlen(const char *);\n", f);
  fclose(f);
  for (int i = 0; i < 5; i++) {
    snprintf(t, sizeof t, "--target=%s", T[i]);
    if (RUN(log, 30, "clang", t, "-O2", "-ffreestanding", "-isystem", tmp, "-Wall", "-Wextra", "-Werror", "-c", (char *)src, "-o", "/dev/null")) {
      line_with(log, "error", e, sizeof e);
      set(r, "portability/builds", "Inspected", CAP_FAIL, "%s: %s", T[i], strstr(e, "error") ? strstr(e, "error") : e);
      return;
    }
  }
  set(r, "portability/builds", "Inspected", CAP_PASS, "Linux, Windows and macOS, x64 and ARM: 5 targets");
}

static void check_stack(const char *src, result *r) {
  char o[PATH_LEN], su[PATH_LEN], log[PATH_LEN], l[400];
  long most = -1, limit = -1;
  text(o, "%s/stack.o", tmp), text(su, "%s/stack.su", tmp), text(log, "%s/stack.log", tmp);
  RUN(log, 30, "clang", "-O2", "-fstack-usage", "-c", (char *)src, "-o", o);
  FILE *f = fopen(su, "r");
  while (f && fgets(l, sizeof l, f)) { char *t = strchr(l, '\t'); if (t && atol(t) > most) most = atol(t); }
  if (f) fclose(f);
  f = fopen(text(log, "%s/budget.tsv", dir), "r");
  while (f && fgets(l, sizeof l, f)) sscanf(l, "stack\t%ld", &limit);
  if (f) fclose(f);
  if (most < 0 || limit < 0) set(r, "efficiency/stack", "Counted", CAP_UNRESOLVED, "no measure or no `stack` in budget.tsv");
  else set(r, "efficiency/stack", "Counted", most <= limit ? CAP_PASS : CAP_FAIL, "%ld bytes, limit %ld", most, limit);
}

static void check_proof(const char *src, result *r) {
  char bin[PATH_LEN], prove[PATH_LEN], log[PATH_LEN], e[300];
  text(bin, "%s/usr/bin/cbmc", tools), text(prove, "%s/prove.c", dir), text(log, "%s/proof.log", tmp);
  if (access(bin, X_OK) || access(prove, R_OK)) { set(r, "safety/bounds", "Proved", CAP_UNRESOLVED, "no CBMC or no prove.c"); return; }
  text(e, "%s/usr/lib/x86_64-linux-gnu:%s/usr/lib", tools, tools);
  /* The book of proofs: one line per proof, by the content of everything it read, for every worktree. */
  char *real = realpath(dir, NULL), inc[PATH_LEN], book[PATH_LEN], header[PATH_LEN], one[PATH_LEN], key[80] = "", kept[300] = "";
  text(inc, "%s/../../include/prove.h", real ? real : "."), text(header, "%s/capsule.h", dir), text(one, "%s/one.c", tmp);
  char *from = realpath(src, NULL);
  FILE *o = fopen(one, "w");
  if (!o || !real || !from) { set(r, "safety/bounds", "Proved", CAP_UNRESOLVED, "no room for the proof"); return; }
  fprintf(o, "#include \"%s\"\n#include \"%s\"\n#include \"%s/prove.c\"\n", inc, from, real), fclose(o), free(real), free(from);
  RUN(log, 10, "sh", "-c", "cat \"$@\" | sha256sum", "sh", prove, header, inc, (char *)src, bin);
  line_with(log, " ", key, sizeof key);
  key[strcspn(key, " ")] = 0;
  text(book, "%s/.cache/capsule-c/proofs/%s", getenv("HOME"), key);
  line_with(book, "failed (", kept, sizeof kept);
  if (*kept) { set(r, "safety/bounds", "Proved", CAP_PASS, "any input, loops fully unwound: %s (from the book)", kept); return; }
  setenv("LD_LIBRARY_PATH", e, 1);
  int c = RUN(log, 90, bin, one, "--unwind", "36", "--unwinding-assertions", "--bounds-check", "--pointer-check",
              "--undefined-shift-check", "--signed-overflow-check", "--object-bits", "16", "--slice-formula", "--drop-unused-functions");
  line_with(log, c == 10 ? ": FAILURE" : " failed (", e, sizeof e);
  if (c == 0) {
    set(r, "safety/bounds", "Proved", CAP_PASS, "any input, loops fully unwound: %s", e);
    char part[PATH_LEN]; /* only a proof is kept, never a failure; whole or not at all */
    text(part, "%s/.cache/capsule-c/proofs", getenv("HOME")), mkdir(part, 0700), text(part, "%s.%d", book, (int)getpid());
    FILE *f = *key ? fopen(part, "w") : NULL;
    if (f) fprintf(f, "%s\n", e), fclose(f), rename(part, book);
  }
  else if (c == 10) set(r, "safety/bounds", "Proved", CAP_FAIL, "%s", e);
  else set(r, "safety/bounds", "Proved", CAP_UNRESOLVED, c == -SIGALRM ? "no answer in 90 s" : "CBMC stopped (code %d)", c);
}

static int by_value(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return (x > y) - (x < y); }

static void cpu(char *out, size_t size) {
  char l[300];
  line_with("/proc/cpuinfo", "model name", l, sizeof l);
  snprintf(out, size, "%s", strchr(l, ':') ? strchr(l, ':') + 2 : "unknown");
}

/* Subject and reference side by side, median of 41 rounds. */
static void measure(const char *so, double out[2]) {
  double *m = shared(2 * sizeof *m);
  pid_t p = fork();
  if (p == 0) {
    alarm(60);
    const cap_judge *j = load_judge();
    if (!j) _exit(1);
    sandbox();
    cap_fn f[2] = {load_subject(so, j->symbol), j->reference};
    static double t[2][41];
    if (!f[0]) _exit(1);
    const int sides = f[1] ? 2 : 1; /* recorded answers have no function to time */
    for (int k = 0; k < 41; k++)
      for (int w = 0; w < sides; w++) {
        static int calls;
        if (!calls) { double s = now_ms(); j->work(f[0]), j->work(f[0]); calls = (int)(4 / (now_ms() - s + 1e-6)) + 1; } /* about 2 ms a round */
        int n = w ? 2 : calls;
        double s = now_ms();
        for (int i = 0; i < n; i++) j->work(f[w]);
        t[w][k] = (now_ms() - s) / n / j->units * 1e6;
      }
    for (int w = 0; w < 2; w++) qsort(t[w], 41, sizeof(double), by_value), m[w] = t[w][20];
    _exit(0);
  }
  waitpid(p, NULL, 0);
  memcpy(out, m, 2 * sizeof *m);
}

static double record_of(const char *model) {
  char path[PATH_LEN], l[400], m[200];
  double v = 0, best = 0;
  FILE *f = fopen(text(path, "%s/budget.tsv", dir), "r");
  while (f && fgets(l, sizeof l, f)) if (sscanf(l, "ns\t%lf\t%199[^\n]", &v, m) == 2 && !strcmp(m, model)) best = v;
  if (f) fclose(f);
  return best;
}

static void print(const report *a, int json, double ms) {
  int fail = 0, open = 0;
  for (int i = 0; i < a->count; i++) fail += a->r[i].verdict == CAP_FAIL, open += a->r[i].verdict == CAP_UNRESOLVED;
  const char *o = fail ? "fail" : open || !a->count ? "inconclusive" : "pass";
  if (json) printf("{\"capsule\":\"%s\",\"outcome\":\"%s\",\"ms\":%.1f,\"criteria\":[", name, o, ms);
  for (int i = 0; i < a->count; i++) {
    const result *r = &a->r[i];
    if (!json) { printf("  %s %-28s %-10s %s\n", r->verdict == CAP_PASS ? "+" : r->verdict == CAP_FAIL ? "x" : "?", r->id, r->seal, r->why); continue; }
    printf("%s{\"id\":\"%s\",\"seal\":\"%s\",\"verdict\":\"%s\",\"evidence\":\"", i ? "," : "", r->id, r->seal, WORD[r->verdict]);
    for (const char *c = r->why; *c; c++) if (*c == '"' || *c == '\\') printf("\\%c", *c); else if ((unsigned char)*c >= 32) putchar(*c);
    printf("\"}");
  }
  if (json) printf("]}\n");
  else printf("%s: %s in %.0f ms\n", name, o, ms);
  fflush(stdout);
}

static int build_clang(const char *src, const char *so) {
  char log[PATH_LEN];
  char *argv[8 + 9] = {"clang", "-O2", "-ffp-contract=off", "-shared", "-fPIC", (char *)src, "-o", (char *)so};
  for (int i = 0; i < 8 && *uses[i]; i++) argv[8 + i] = uses[i];
  return run(text(log, "%s/clang.log", tmp), 60, argv);
}

/* `proof` off: the slow proof is left out, and says so nowhere, so only calibration may ask for that. */
static int full(const char *src, report *all, int timing, int proof) {
  void (*const task[])(const char *, result *) = {check_symbols, check_sanitizers, check_targets, check_stack, check_proof};
  report *side = shared(sizeof *side);
  char so[PATH_LEN];
  pid_t p[5];
  const int tasks = proof ? 5 : 4;
  for (int i = 0; i < tasks; i++) if ((p[i] = fork()) == 0) { task[i](src, &side->r[i]); _exit(0); }
  if (build_clang(src, text(so, "%s/full.so", tmp))) memset(all, 0, sizeof *all);
  else judge(so, all, 20), starve(so, all), echoes(so, all);
  for (int i = 0; i < tasks; i++) waitpid(p[i], NULL, 0), all->r[all->count++] = side->r[i];
  set(&all->r[all->count++], "portability/same-result", "Compared", CAP_UNRESOLVED, "ran on Linux x64 only; Windows, macOS and ARM never ran it");
  if (timing) { /* last and alone: the others would disturb it */
    double t[2] = {0, 0};
    char model[200];
    cpu(model, sizeof model), measure(so, t);
    double best = record_of(model);
    if (t[0] <= 0 || best <= 0) set(&all->r[all->count++], "efficiency/record", "Measured", CAP_UNRESOLVED, "%.0f ns; no record for this CPU", t[0]);
    else set(&all->r[all->count++], "efficiency/record", "Measured", t[0] <= best * 1.10 ? CAP_PASS : CAP_FAIL, t[1] > 0 ? "%.0f ns, record %.0f ns, reference %.0f ns" : "%.0f ns, record %.0f ns, answers were recorded", t[0], best, t[1]);
  }
  munmap(side, sizeof *side);
  for (int i = 0; i < all->count; i++) if (all->r[i].verdict == CAP_FAIL) return 1;
  return 0;
}

/* -- Does anything notice? ---------------------------------------------------------------------- */

static void clean(void) {
  DIR *d = opendir(tmp);
  char p[PATH_LEN];
  for (struct dirent *e; d && (e = readdir(d));) if (e->d_name[0] != '.') unlink(text(p, "%s/%s", tmp, e->d_name));
  if (d) closedir(d);
  rmdir(tmp);
}

/* A run ended by force leaves its files in memory. The next one removes them. */
static void sweep(void) {
  DIR *d = opendir("/dev/shm");
  for (struct dirent *e; d && (e = readdir(d));) {
    int pid;
    if (sscanf(e->d_name, "capc-%d-", &pid) == 1 && kill(pid, 0) && errno == ESRCH) snprintf(tmp, sizeof tmp, "/dev/shm/%.100s", e->d_name), clean();
  }
  if (d) closedir(d);
}

static int calibrate(void) {
  char path[PATH_LEN], src[PATH_LEN], want[64], l[200], base[128];
  struct dirent **e;
  int bad = 0, seen = 0, n = scandir(text(path, "%s/broken", dir), &e, NULL, alphasort);
  char (*said)[600] = shared((size_t)(n > 0 ? n : 1) * sizeof *said);
  snprintf(base, sizeof base, "%s", tmp);
  for (int i = 0, busy = 0; i < n; i++) {
    if (!strstr(e[i]->d_name, ".c")) continue;
    seen++;
    if (busy++ >= 4) wait(NULL);
    if (fork()) continue;
    FILE *f = fopen(text(src, "%s/%s", path, e[i]->d_name), "r");
    want[0] = 0;
    if (f && fgets(l, sizeof l, f)) sscanf(l, "/* rejected-by: %63s", want);
    if (f) fclose(f);
    snprintf(tmp, sizeof tmp, "%.90s/c%d", base, i), mkdir(tmp, 0700);
    report *r = shared(sizeof *r);
    full(src, r, 0, !strcmp(want, "safety/bounds"));
    const result *hit = NULL;
    for (int k = 0; k < r->count; k++) if (r->r[k].verdict == CAP_FAIL && !strcmp(r->r[k].id, want)) hit = &r->r[k];
    snprintf(said[i], sizeof *said, "%s %-20s %-28s %.400s", hit ? "+" : "x", e[i]->d_name, want, hit ? hit->why : "NOT REJECTED");
    clean();
    _exit(0);
  }
  while (wait(NULL) > 0) {}
  for (int i = 0; i < n; i++) if (strstr(e[i]->d_name, ".c")) printf("  %s\n", *said[i] ? said[i] : "x the check itself stopped"), bad += said[i][0] != '+';
  printf("calibration: %d of %d broken examples rejected for their own reason\n", seen - bad, seen);
  return bad || !seen;
}

typedef struct { int at, len, line; char to[24]; } mutant;

static int find_mutants(const char *s, mutant *m, int max) {
  static const char *const SWAP[][2] = {{"<<", ">>"}, {">>", "<<"}, {"<=", "<"}, {">=", ">"}, {"==", "!="}, {"!=", "=="}, {"&&", "||"}, {"||", "&&"},
                                        {"++", ""}, {"--", ""}, {"->", ""}, {"+=", ""}, {"|=", ""}, {"<", "<="}, {">", ">="}, {"+", "-"}, {"-", "+"}, {"&", "|"}, {"|", "&"}, {"^", "|"}, {"~", " "}};
  int n = 0, line = 1;
  for (int i = 0; s[i] && n < max;) {
    if (s[i] == '\n') { line++, i++; continue; }
    if (s[i] == '#') { while (s[i] && s[i] != '\n') i++; continue; }
    if (s[i] == '/' && s[i + 1] == '/') { while (s[i] && s[i] != '\n') i++; continue; }
    if (s[i] == '/' && s[i + 1] == '*') { for (i += 2; s[i] && !(s[i] == '*' && s[i + 1] == '/'); i++) line += s[i] == '\n'; i += 2; continue; }
    if (isalpha((unsigned char)s[i]) || s[i] == '_') { while (isalnum((unsigned char)s[i]) || s[i] == '_') i++; continue; }
    if (isdigit((unsigned char)s[i])) {
      char *end;
      unsigned long long v = strtoull(s + i, &end, 0);
      int len = (int)(end - (s + i));
      m[n] = (mutant){i, len, line, ""}, snprintf(m[n++].to, 24, "%llu", v + 1), i += len;
      while (isalnum((unsigned char)s[i])) i++;
      continue;
    }
    size_t k = 0;
    while (k < sizeof SWAP / sizeof *SWAP && strncmp(s + i, SWAP[k][0], strlen(SWAP[k][0]))) k++;
    if (k == sizeof SWAP / sizeof *SWAP) { i++; continue; }
    if (*SWAP[k][1]) m[n] = (mutant){i, (int)strlen(SWAP[k][0]), line, ""}, snprintf(m[n++].to, 24, "%s", SWAP[k][1]);
    i += (int)strlen(SWAP[k][0]);
  }
  return n;
}

static int put_mutant(const char *path, const char *s, const mutant *m) {
  char *real = realpath(dir, NULL);
  FILE *o = fopen(path, "w");
  if (!o || !real) return 0;
  fprintf(o, "#include \"%s/capsule.h\"\n", real), free(real);
  for (int k = 0; k < m->at; k++) if (strncmp(s + k, "#include \"capsule.h\"", 20)) fputc(s[k], o); else k += 19;
  fprintf(o, "%s%s", m->to, s + m->at + m->len);
  return !fclose(o);
}

static void show_mutant(const char *s, const mutant *m) {
  int a = m->at, b = m->at;
  while (a > 0 && s[a - 1] != '\n') a--;
  while (s[b] && s[b] != '\n') b++;
  printf("  ? line %d: `%.*s` -> `%s` unnoticed in: %.*s\n", m->line, m->len, s + m->at, m->to, b - a, s + a);
}

/* Plants every defect; survived[i] says that nobody noticed number i. */
static int plant(const char *src, char *s, size_t room, mutant *m, int max, char **survived) {
  FILE *f = fopen(src, "r");
  size_t len = f ? fread(s, 1, room - 1, f) : 0;
  if (f) fclose(f);
  s[len] = 0;
  int n = find_mutants(s, m, max);
  *survived = shared((size_t)n + 1);
  for (int w = 0; w < JOBS; w++)
    if (fork() == 0) {
      report *r = shared(sizeof *r);
      brief = 1;
      char path[PATH_LEN], id[32];
      snprintf(id, sizeof id, "m%d", w), text(path, "%s/m%d.c", tmp, w);
      for (int i = w; i < n; i += JOBS) {
        if (!put_mutant(path, s, &m[i])) _exit(1);
        (*survived)[i] = !fast(path, id, r);
      }
      _exit(0);
    }
  while (wait(NULL) > 0) {}
  return n;
}

static int mutate(const char *src) {
  static char s[1 << 18];
  static mutant m[4096];
  char *survived;
  double t = now_ms();
  int n = plant(src, s, sizeof s, m, 4096, &survived), alive = 0;
  for (int i = 0; i < n; i++) if (survived[i]) show_mutant(s, &m[i]), alive++;
  printf("mutation: %d of %d planted defects noticed in %.0f ms\n", n - alive, n, now_ms() - t);
  return alive > 0;
}

#include "echo.h"
#include "lab.h"
#include "shape.h"

int main(int argc, char **argv) {
  char src[PATH_LEN], judge_c[PATH_LEN], echo_c[PATH_LEN], log[PATH_LEN];
  int json = argc > 3 && !strcmp(argv[3], "--json"), code = 2;
  if (argc < 3) { fprintf(stderr, "usage: capc fast|check|watch|calibrate|mutate|shape|echo|record|lab DIR [options]\n"); return 2; }
  prctl(PR_SET_DUMPABLE, 0); /* wrong code crashes here all the time: a dump of each one would take longer than the judging */
  snprintf(dir, sizeof dir, "%s", argv[2]);
  while (*dir && dir[strlen(dir) - 1] == '/') dir[strlen(dir) - 1] = 0;
  snprintf(name, sizeof name, "%s", strrchr(dir, '/') ? strrchr(dir, '/') + 1 : dir);
  const char *t = getenv("CAPC_TOOLS");
  snprintf(tools, sizeof tools, "%s%s", t ? t : getenv("HOME"), t ? "" : "/.cache/capsule-c/tools/root");
  sweep();
  snprintf(tmp, sizeof tmp, "/dev/shm/capc-%d-XXXXXX", (int)getpid()); /* memory, not the disk */
  if (!mkdtemp(tmp)) { perror("mkdtemp"); return 2; }
  text(src, "%s/%s.c", dir, name), text(judge_c, "%s/judge.c", dir), text(judge_so, "%s/judge.so", tmp), text(log, "%s/judge.log", tmp);
  char path_[PATH_LEN];
  FILE *list = fopen(text(path_, "%s/uses.txt", dir), "r");
  char used[64];
  for (int i = 0; list && i < 8 && fscanf(list, "%63s", used) == 1; i++) text(uses[i], "%s/../%s/%s.c", dir, used, used);
  if (list) fclose(list);
  text(log, "%s/judge.log", tmp);
  char *build[8 + 14] = {"clang", "-O2", "-Wall", "-Wextra", "-Werror", "-ffp-contract=off", "-shared", "-fPIC", judge_c, "-o", judge_so};
  int parts = 11;
  for (int i = 0; i < 8 && *uses[i]; i++) build[parts++] = uses[i];
  if (!access(text(echo_c, "%s/echo.c", dir), R_OK)) build[parts++] = echo_c;
  if (run(log, 60, build)) {
    char e[300];
    line_with(log, "error", e, sizeof e);
    fprintf(stderr, "capc: the judge does not build: %s\n", e), clean();
    return 2;
  }
  report *r = shared(sizeof *r);
  double start = now_ms();
  if (!strcmp(argv[1], "shape")) {
    int verbose = 1;
    for (int i = 3; i < argc; i++) if (!strcmp(argv[i], "--quiet")) verbose = 0; else if (!strcmp(argv[i], "--src") && i + 1 < argc) text(src, "%s", argv[++i]);
    code = shape(src, r, verbose), print(r, 0, now_ms() - start);
  } else if (!strcmp(argv[1], "fast")) code = fast(src, "fast", r), print(r, json, now_ms() - start);
  else if (!strcmp(argv[1], "check")) {
    code = full(src, r, 1, 1), print(r, json, now_ms() - start);
    for (int i = 0; !code && i < r->count; i++) if (r->r[i].verdict == CAP_UNRESOLVED) code = 2;
  } else if (!strcmp(argv[1], "calibrate")) code = calibrate();
  else if (!strcmp(argv[1], "mutate")) code = mutate(src);
  else if (!strcmp(argv[1], "echo")) {
    int seconds = 20;
    uint64_t seed = 1;
    for (int i = 3; i + 1 < argc; i += 2) if (!strcmp(argv[i], "--seconds")) seconds = atoi(argv[i + 1]); else if (!strcmp(argv[i], "--seed")) seed = strtoull(argv[i + 1], NULL, 0);
    code = echo(src, seconds, seed);
  }
  else if (!strcmp(argv[1], "record")) {
    char so[PATH_LEN], model[200], path[PATH_LEN];
    double m[2] = {0, 0};
    cpu(model, sizeof model);
    if (!fast(src, "fast", r) && !build_clang(src, text(so, "%s/full.so", tmp))) measure(so, m);
    double best = record_of(model);
    FILE *f = m[0] > 0 && (best <= 0 || m[0] < best) ? fopen(text(path, "%s/budget.tsv", dir), "a") : NULL;
    if (f) fprintf(f, "ns\t%.0f\t%s\n", m[0], model), fclose(f), code = 0;
    printf("%s: %.0f ns%s\n", name, m[0], f ? ", new record" : ", not a new record");
  } else if (!strcmp(argv[1], "lab")) {
    char from[PATH_LEN];
    int live = 0, judge_only = 0, prove = 0;
    text(from, "%s/lab", dir);
    for (int i = 3; i < argc; i++) {
      if (!strcmp(argv[i], "--live")) live = 1;
      else if (!strcmp(argv[i], "--judge-only")) judge_only = 1;
      else if (!strcmp(argv[i], "--chaos")) chaos = 1;
      else if (!strcmp(argv[i], "--prove")) prove = 1;
      else if (!strcmp(argv[i], "-j") && i + 1 < argc) workers = atoi(argv[++i]);
      else if (!strcmp(argv[i], "--from") && i + 1 < argc) text(from, "%s", argv[++i]);
      else { fprintf(stderr, "capc: unknown option %s\n", argv[i]), clean(); return 2; }
    }
    code = lab_main(from, live, judge_only, prove);
  } else if (!strcmp(argv[1], "watch")) {
    struct timespec last = {0, 0};
    for (;;) {
      struct stat st;
      if (!stat(src, &st) && (st.st_mtim.tv_sec != last.tv_sec || st.st_mtim.tv_nsec != last.tv_nsec))
        last = st.st_mtim, start = now_ms(), fast(src, "watch", r), print(r, json, now_ms() - start);
      usleep(20000);
    }
  }
  clean();
  return code;
}
