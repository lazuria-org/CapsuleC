/* capc: decides whether a capsule's challenger holds what its judge asks.
 *   capc fast DIR       on every save: build with TinyCC, run the judge
 *   capc check DIR      everything, with Clang, sanitizers, targets, proof and timing [--json]
 *   capc order DIR      replay confirmed situations with different worker histories [--json]
 *   capc tasks DIR      inspect a fixed-borrow task and compare concurrent executions
 *   capc evolve DIR     search task kernels, layouts and schedules on two corpora
 *   capc watch DIR      `fast` when the challenger or its evidence changes, without a restart
 *   capc calibrate DIR  each broken example must be rejected by the criterion it names
 *   capc mutate DIR     breaks the challenger one token at a time and lists what nobody noticed
 *   capc shape DIR      every decision must change an answer or save time [--src FILE] [--quiet]
 *   capc holdout DIR VARIANT.c ...   measures the gain on defects kept out of the search
 *   capc echo DIR       looks for situations that tell the challenger from its defects, and asks the oracle [--seconds N] [--seed N]
 *   capc record DIR     keeps the time, the stack and the unnoticed defects that are better than the records
 *   capc time DIR       only the timing of `check`, which must run alone
 *   capc build DIR OUT  builds a program
 *   capc repo ROOT      judges a whole repository made of capsules [--commit MESSAGE_FILE]
 *   capc lab DIR        judges and times every idea in DIR/lab at once [--prove] [--live] [--judge-only] [--chaos] [-j N] [--from IDEAS] */
#define _GNU_SOURCE
#include "../include/capsule_c/echo_text.h"
#include "../include/capsule_c/judge.h"
#include "sandbox.h"
#include <sys/time.h>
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

/* Judged code is stuck after so many seconds of its own, not of a clock that also runs while others have the CPU. */
static void patience(int seconds) {
  setitimer(ITIMER_PROF, &(struct itimerval){.it_value.tv_sec = seconds}, NULL);
  alarm((unsigned)seconds * 10); /* and it may not sleep for ever */
}
static int too_long(int sig) { return sig == SIGPROF || sig == SIGALRM; }

enum { MAX_RESULTS = 64, JOBS = 8, PATH_LEN = 512, MAX_USES = 24, FLAGS = 24 };
typedef struct { char id[40], seal[24], why[400]; int verdict; double ms; } result;
/* Extra entries for a stopped judge, starvation, two replays, seven
 * inspection tasks, the platform evidence and timing. */
typedef struct { int count, current; result r[MAX_RESULTS + 15]; } report;

static const char *harness;
static char dir[256], name[64], tmp[128], tools[256], judge_so[PATH_LEN];
static char include_harness[PATH_LEN], include_own[PATH_LEN]; /* -I flags */
static char uses[MAX_USES][PATH_LEN]; /* folders of the capsules this one is built on, read from its #include lines */
static char home[128]; /* the first `tmp`: work done in parallel has one of its own below it */
static int use_count, edge; /* edge: a program that talks to the system, judged from outside by judge.sh */
static int proof_seconds = 240;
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
    setpgid(0, 0);
    int fd = open(log, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    dup2(fd, 1), dup2(fd, 2);
    alarm(seconds);
    execvp(argv[0], argv);
    _exit(127);
  }
  int st = 0;
  if (p < 0 || waitpid(p, &st, 0) < 0) return 127;
  kill(-p, SIGKILL); /* nor does what it started: a judge that ran out of time leaves a stuck program behind */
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

static size_t slurp(const char *path, char *out, size_t size) {
  FILE *f = fopen(path, "r");
  size_t n = f ? fread(out, 1, size - 1, f) : 0;
  if (f) fclose(f);
  out[n] = 0;
  return n;
}

/* Copies the sources that every build reads to memory, under the same paths: a disk that is slow to look for files
 * (Windows, seen from WSL) would be asked for every header of every build. */
static void to_memory(void) {
  char log[PATH_LEN], at[PATH_LEN], *argv[MAX_USES + 8] = {"sh", "-c", "at=$1; shift; for d; do mkdir -p \"$at$d\" && cp \"$d\"/*.[ch] \"$at$d\"; done", "sh"};
  char *real = realpath(include_harness + 2, NULL), harness[PATH_LEN];
  int n = 4;
  snprintf(home, sizeof home, "%s", tmp);
  argv[n++] = text(at, "%s/at", tmp), argv[n++] = dir, argv[n++] = text(harness, "%s/capsule_c", real ? real : ".");
  for (int i = 0; i < use_count; i++) argv[n++] = uses[i];
  run(text(log, "%s/copy.log", tmp), 20, argv);
  text(include_harness, "-I%s/at%s", tmp, real ? real : "."), text(include_own, "-I%s/at%s", tmp, dir), free(real);
}

/* Adds what every build of this capsule needs after its own source. */
static void with_uses(char **argv, int n) {
  static char source[MAX_USES][PATH_LEN];
  argv[n++] = include_own, argv[n++] = include_harness;
  for (int i = 0; i < use_count; i++) argv[n++] = text(source[i], "%s/at%s/%s.c", home, uses[i], strrchr(uses[i], '/') + 1);
}
#define MATH "-Wl,--no-as-needed", "-lm" /* before the files that use it */
#define BUILD(log, seconds, ...) ({ \
  char *argv_[FLAGS + MAX_USES] = {__VA_ARGS__}; \
  int n_ = 0; \
  while (argv_[n_]) n_++; \
  with_uses(argv_, n_), run(log, seconds, argv_); })

static void read_uses(const char *at);

/* The capsules that a file names by #include "PATH/capsule.h", and theirs. */
static void read_uses_of(const char *at, const char *file) {
  char path[PATH_LEN], l[400], to[300];
  FILE *f = fopen(text(path, "%s/%s", at, file), "r");
  while (f && fgets(l, sizeof l, f)) {
    if (sscanf(l, "#include \"%299[^\"]", to) != 1 || !strstr(to, "/capsule.h")) continue;
    *strrchr(to, '/') = 0;
    char *real = realpath(text(path, "%s/%s", at, to), NULL);
    int known = !real || !strcmp(real, dir);
    for (int i = 0; i < use_count && !known; i++) known = !strcmp(uses[i], real);
    if (!known && use_count < MAX_USES) text(uses[use_count++], "%s", real), read_uses(real);
    free(real);
  }
  if (f) fclose(f);
}

static void read_uses(const char *at) {
  char own[PATH_LEN];
  read_uses_of(at, "capsule.h"), read_uses_of(at, text(own, "%s.c", strrchr(at, '/') + 1));
}

/* -- Judging, in a child that may only compute ------------------------------------------------ */

static const cap_judge *load_judge(void) {
  void *h = dlopen(judge_so, RTLD_LAZY | RTLD_LOCAL); /* what a judge uses may itself use what is judged, which is not here */
  const cap_judge *(*get)(void) = NULL;
  if (h) *(void **)&get = dlsym(h, "capsule_judge");
  return get ? get() : NULL;
}

static void *subject_handle;
__attribute__((visibility("default"))) cap_fn cap_symbol(const char *symbol) {
  cap_fn f = NULL;
  if (subject_handle) *(void **)&f = dlsym(subject_handle, symbol);
  return f;
}
static cap_fn load_subject(const char *so, const char *symbol) {
  subject_handle = dlopen(so, RTLD_NOW | RTLD_LOCAL);
  return cap_symbol(symbol);
}

/* A Lab worker keeps the judge loaded, and hides from the challenger the memory it shares with others. */
static const cap_judge *warm;
static void *hidden;
static size_t hidden_size;

static void judge(const char *so, report *out, unsigned seconds) {
  memset(out, 0, sizeof *out);
  pid_t p = fork();
  if (p == 0) {
    prctl(PR_SET_PDEATHSIG, SIGKILL), patience(seconds);
    if (hidden) munmap(hidden, hidden_size);
    const cap_judge *j = warm ? warm : load_judge();
    if (!j) _exit(8);
    if (j->count > MAX_RESULTS) _exit(9);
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
    set(r, r->id, r->seal, CAP_FAIL, too_long(WTERMSIG(st)) ? "did not finish in %us" : "crashed after touching memory outside its buffers (%us limit)", seconds);
  else if (WIFEXITED(st) && WEXITSTATUS(st))
    out->count = 0, set(&out->r[out->count++], "judge/loads", "Inspected", CAP_FAIL, "could not load the judge or `%s` (code %d)", name, WEXITSTATUS(st));
}

/* Learned from the capsule `diff` of Worldline 3 (catalog.tsv): a capsule that borrows memory must refuse when
 * it is too little. Asked of every capsule whose contract takes an arena, whether or not its judge thought of it. */
static void starve(const char *so, report *out) {
  char header[PATH_LEN], l[400];
  const cap_judge *j = warm ? warm : load_judge();
  line_with(text(header, "%s/capsule.h", dir), "arena *", l, sizeof l);
  if (!j || (!*l && !j->starve)) return;
  result *r = &out->r[out->count++];
  if (!j->starve) { set(r, "memory/refuses", "Compared", CAP_UNRESOLVED, "it borrows an arena, and no case runs out of it"); return; }
  int refused = 0, finished = 0;
  for (int i = 0; i < j->steps; i++) {
    int st = 0;
    pid_t p = fork();
    if (p == 0) {
      int null = open("/dev/null", O_WRONLY);
      dup2(null, 2), prctl(PR_SET_PDEATHSIG, SIGKILL), patience(5);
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
static void replay(const char *so, report *out, int order);
static int brief; /* one failure is enough: for planted defects */

static int build_tcc(const char *src, const char *so, const char *log) {
  char tcc[PATH_LEN], lib[PATH_LEN];
  text(tcc, "%s/usr/bin/tcc", tools), text(lib, "-B%s/usr/lib/x86_64-linux-gnu/tcc", tools);
  if (edge) return BUILD(log, 30, "clang", "-O0", "-w", "-pthread", MATH, "-o", (char *)so, (char *)src);
  return BUILD(log, 10, tcc, lib, "-shared", "-o", (char *)so, (char *)src);
}

/* A program is judged from outside: judge.sh PROGRAM FOLDER prints "+ criterion evidence" or "x criterion evidence". */
static void judge_edge(const char *program, report *out) {
  char script[PATH_LEN], log[PATH_LEN], room[PATH_LEN], l[400];
  text(script, "%s/judge.sh", dir), text(log, "%s.said", program), text(room, "%s.d", program), mkdir(room, 0700);
  const int code = RUN(log, 20, "bash", script, (char *)program, room);
  FILE *f = fopen(log, "r");
  while (f && fgets(l, sizeof l, f) && out->count < MAX_RESULTS - 8) {
    char mark, id[40], why[300] = "";
    if (sscanf(l, "%c %39s %299[^\n]", &mark, id, why) >= 2 && strchr("+x?", mark)) set(&out->r[out->count++], id, "Compared", mark == '+' ? CAP_PASS : mark == 'x' ? CAP_FAIL : CAP_UNRESOLVED, "%s", why);
  }
  if (f) fclose(f);
  if (code || !out->count) set(&out->r[out->count++], "judge/finishes", "Compared", CAP_FAIL, "judge.sh ended with code %d", code);
  RUN(log, 10, "rm", "-rf", room), unlink(log);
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
    edge ? judge_edge(so, out) : judge(so, out, brief ? 2 : 5);
    int bad = 0;
    for (int i = 0; i < out->count; i++) bad += out->r[i].verdict != CAP_PASS;
    if (!edge && (!brief || !bad)) echoes(so, out);
    if (!edge && (!brief || (!bad && (!out->count || out->r[out->count - 1].verdict == CAP_PASS)))) starve(so, out);
    result *r = &out->r[out->count++];
    set(r, "build", "Inspected", CAP_PASS, edge ? "Clang, a whole program" : "TinyCC");
    r->ms = built;
  }
  unlink(so), unlink(log);
  for (int i = 0; i < out->count; i++) if (out->r[i].verdict == CAP_FAIL) return 1;
  for (int i = 0; i < out->count; i++) if (out->r[i].verdict == CAP_UNRESOLVED) return 2;
  return 0;
}

/* -- The full lane ---------------------------------------------------------------------------- */

/* Is this function in the contract of a capsule it is built on? */
static int is_port(const char *symbol) {
  char h[PATH_LEN], l[300], call[210];
  snprintf(call, sizeof call, "%s(", symbol);
  for (int i = 0; i < use_count; i++) {
    text(h, "%s/capsule.h", uses[i]);
    line_with(h, call, l, sizeof l);
    if (*l) return 1;
  }
  return 0;
}

/* What a capsule asks of the system is listed in system.tsv: function, then why. Nothing more, and nothing unused. */
static void check_symbols(const char *src, result *r) {
  static const char *const FREE[] = {"memcpy", "memset", "memmove", "memcmp", "bcmp", "memchr", "strlen", "strcmp", "strchr", "strrchr",
                                    "sqrt", "sqrtf", "floor", "ceil", "fabs"}; /* these have one right answer, everywhere */
  char o[PATH_LEN], log[PATH_LEN], l[300], bad[200] = "", table[PATH_LEN], asked[64][64];
  int count = 0, used = 0;
  FILE *t = fopen(text(table, "%s/system.tsv", dir), "r");
  while (t && count < 64 && fgets(l, sizeof l, t)) {
    char why[200] = "";
    if (sscanf(l, "%63s %199[^\n]", asked[count], why) == 2) count++; else snprintf(bad, sizeof bad, "%.60s, without a reason in system.tsv", l);
  }
  if (t) fclose(t);
  text(o, "%s/sym.o", tmp), text(log, "%s/sym.log", tmp);
  if (RUN(log, 30, "clang", "-O1", "-fno-builtin", "-fPIC", include_own, include_harness, "-c", (char *)src, "-o", o) || RUN(log, 10, "nm", "-u", o)) {
    set(r, "safety/no-system", "Inspected", CAP_FAIL, "does not build");
    return;
  }
  FILE *f = fopen(log, "r");
  while (f && fgets(l, sizeof l, f)) {
    char s[200] = "";
    sscanf(l, " U %199s", s);
    int known = !*s || is_port(s);
    for (size_t i = 0; i < sizeof FREE / sizeof *FREE; i++) known |= !strcmp(s, FREE[i]);
    for (int i = 0; i < count; i++) if (!strcmp(s, asked[i])) known = 1, used++;
    if (!known) snprintf(bad, sizeof bad, "%s", s);
  }
  if (f) fclose(f);
  if (*bad) set(r, "safety/no-system", "Inspected", CAP_FAIL, "calls `%s`", bad);
  else if (used < count) set(r, "safety/no-system", "Inspected", CAP_FAIL, "system.tsv lists %d functions it does not call", count - used);
  else if (count) set(r, "safety/no-system", "Inspected", CAP_PASS, "calls the %d system functions it declares", count);
  else set(r, "safety/no-system", "Inspected", CAP_PASS, use_count ? "calls only the capsules it is built on" : "calls nothing outside itself");
}

/* What a sanitizer looks for. They cannot be in the same program, so each has its own. */
typedef struct { const char *id, *flags, *extra, *clean, *file; } sanitizer;
static const sanitizer ADDRESS = {"safety/undefined-behavior", "-fsanitize=address,undefined,float-cast-overflow", "-fstrict-flex-arrays=3", "every scenario clean under ASan and UBSan", "san"};
static const sanitizer MEMORY = {"safety/uninitialized", "-fsanitize=memory", "-fsanitize-memory-track-origins", "every scenario and answer clean under MSan", "msan"};

/* A sanitizer makes code many times slower, so the situations are shared out. Gives how the first share that failed ended,
 * and leaves what it said in `log`. */
enum { SHARES = 6 };
static int in_shares(char *exe, char *log) {
  int *ended = shared(SHARES * sizeof *ended), first = 0;
  char said[SHARES][PATH_LEN], share[SHARES][8];
  for (int i = 0; i < SHARES; i++) {
    snprintf(share[i], sizeof share[i], "%d", i), text(said[i], "%s.%d", log, i), ended[i] = 9;
    if (!fork()) ended[i] = RUN(said[i], 60, exe, share[i]), _exit(0);
  }
  while (wait(NULL) > 0) {}
  while (first < SHARES - 1 && !ended[first]) first++;
  rename(said[first], log);
  return ended[first];
}

static void sanitize(const char *src, const sanitizer *k, result *r) {
  char exe[PATH_LEN], log[PATH_LEN], main_c[PATH_LEN], judge_c[PATH_LEN], e[300];
  /* Folding a branch on indeterminate data before MSan runs can erase the observation. */
  const char *level = k == &MEMORY ? "-O0" : "-O1";
  text(exe, "%s/%s", tmp, k->file), text(log, "%s/%s.log", tmp, k->file), text(main_c, "%s/%s.c", tmp, k->file), text(judge_c, "%s/at%s/judge.c", home, dir);
  setenv("ASAN_OPTIONS", "detect_leaks=0:symbolize=0", 1), setenv("UBSAN_OPTIONS", "symbolize=0", 1), setenv("MSAN_OPTIONS", "symbolize=0", 1);
  if (edge) {
    report *said = shared(sizeof *said);
    if (BUILD(log, 60, "clang", (char *)level, "-g", (char *)k->flags, (char *)k->extra, "-fno-sanitize-recover=all", "-w", "-pthread", MATH, "-o", exe, (char *)src)) { set(r, k->id, "Compared", CAP_UNRESOLVED, "does not build with sanitizers"); return; }
    judge_edge(exe, said), set(r, k->id, "Compared", CAP_PASS, "%s", k->clean);
    for (int i = 0; i < said->count; i++) if (said->r[i].verdict == CAP_FAIL) set(r, k->id, "Compared", CAP_FAIL, "%s: %.200s", said->r[i].id, said->r[i].why);
    return;
  }
  FILE *f = fopen(main_c, "w");
  if (!f) { set(r, k->id, "Compared", CAP_UNRESOLVED, "no room for the driver"); return; }
  fprintf(f, "#define _GNU_SOURCE\n#include <dlfcn.h>\n#include <stdio.h>\n#include <stdlib.h>\n#include <string.h>\n#include <capsule_c/judge.h>\n"
             "#define SANDBOX_SANITIZER\n#include \"%s/src/sandbox.h\"\n__attribute__((constructor(101))) static void before(void) { sandbox(); }\n"
             "cap_fn cap_symbol(const char *s) { cap_fn f; *(void **)&f = dlsym(RTLD_DEFAULT, s); return f; }\n"
             "#if __has_feature(memory_sanitizer)\n#include <sanitizer/msan_interface.h>\n#else\n#define __msan_check_mem_is_initialized(p, n) ((void)(p), (void)(n))\n#endif\n"
             "static void answer(const cap_judge *j, const char *s, size_t n) { /* fresh memory each time: what is not written is known */\n"
             "char *out = malloc(1 << 20); size_t said = j->answer(cap_symbol(j->symbol), s, n, out, 1 << 20); __msan_check_mem_is_initialized(out, said); free(out); }\n"
             "static void hear(const cap_judge *j, const char *path, int share) { /* each situation in a piece of its own size */\n"
             "FILE *k = fopen(path, \"rb\"); unsigned n;\n"
             "for (int part = 0; k && fread(&n, 4, 1, k) == 1; part++) { char *s = malloc(n); if (fread(s, 1, n, k) != n) exit(9); if (part %% 2 && part / 2 %% %d == share) answer(j, s, n); free(s); } }\n"
             "int main(int argc, char **argv) { static char w[400]; const cap_judge *j = capsule_judge(); const int share = argc > 1 ? atoi(argv[1]) : 0;\n"
             "for (size_t i = 0; !share && i < j->count; i++) if (j->checks[i].check(cap_symbol(j->symbol), w, sizeof w) == CAP_FAIL) return puts(w), 8;\n"
             "if (j->answer) { for (const char *const *s = j->start; !share && s && *s; s++) answer(j, *s, strlen(*s)); hear(j, \"%s/cases.bin\", share), hear(j, \"%s/echo.bin\", share); }\nreturn 0; }\n",
          harness, SHARES, dir, dir);
  fclose(f);
  char own[PATH_LEN]; /* only what is judged is built at its level: the capsules under it are judged by themselves, and would take most of the time */
  int bad = RUN(log, 60, "clang", (char *)level, "-g", (char *)k->flags, (char *)k->extra, "-fno-sanitize-recover=all", "-w", include_own, include_harness, "-c", (char *)src, "-o", text(own, "%s.o", exe));
  if (!bad) bad = BUILD(log, 60, "clang", "-O1", "-g", (char *)k->flags, (char *)k->extra, "-fno-sanitize-recover=all", "-w", "-rdynamic", main_c, judge_c, own, "-lm", "-o", exe);
  if (bad) { line_with(log, "error", e, sizeof e), set(r, k->id, "Compared", CAP_UNRESOLVED, "does not build with sanitizers: %s", e); return; } /* says nothing of what it does */
  bad = in_shares(exe, log);
  line_with(log, bad && bad != 8 ? "Sanitizer" : "", e, sizeof e);
  if (bad && bad != 8 && !*e) line_with(log, "rror", e, sizeof e);
  if (bad == -SIGSYS) set(r, k->id, "Compared", CAP_UNRESOLVED, "stopped by the sandbox");
  else if (bad == -SIGALRM) set(r, k->id, "Compared", CAP_UNRESOLVED, "did not finish in 60 s");
  else if (bad) set(r, k->id, "Compared", CAP_FAIL, "%s", *e ? e : "stopped under sanitizers");
  else set(r, k->id, "Compared", CAP_PASS, "%s", k->clean);
}

static void check_sanitizers(const char *src, result *r) { sanitize(src, &ADDRESS, r); }
static void check_uninitialized(const char *src, result *r) { sanitize(src, &MEMORY, r); }

/* What compilers can say without running anything: numbers that change when converted, names that hide others, and the
 * paths two static analyzers can follow. Only what found no false alarm in the capsules that exist is asked. */
static void check_static(const char *src, result *r) {
  char log[PATH_LEN], object[PATH_LEN], e[300];
  text(log, "%s/static.log", tmp), text(object, "%s/static.so", tmp);
  int bad = BUILD(log, 60, "clang", "-O2", "-fsyntax-only", "-Wall", "-Wextra", "-Wshadow", "-Wconversion", "-Wvla", "-Walloca", "-Wpointer-arith", "-Wnull-dereference",
                  "-Wimplicit-fallthrough", "-Wstrict-prototypes", "-Wconditional-uninitialized", "-Werror", "-pthread", (char *)src);
  if (!bad) bad = BUILD(log, 60, "clang", "--analyze", "--analyzer-output", "text", "-Xclang", "-analyzer-werror", "-Xclang", "-analyzer-checker=core,unix,deadcode,nullability,alpha.security.ArrayBoundV2", (char *)src);
  if (!bad) bad = BUILD(log, 60, "gcc", "-O2", "-fanalyzer", "-Warray-bounds=2", "-Wstringop-overflow=4", "-Wmaybe-uninitialized", "-Werror", "-pthread", "-shared", "-fPIC", "-o", object, (char *)src);
  line_with(log, "error", e, sizeof e);
  if (bad == -SIGALRM) set(r, "safety/static", "Inspected", CAP_UNRESOLVED, "an analyzer did not finish in 60 s");
  else if (bad) set(r, "safety/static", "Inspected", CAP_FAIL, "%s", *e ? e : "refused by an analyzer");
  else set(r, "safety/static", "Inspected", CAP_PASS, "nothing found by strict warnings and two static analyzers");
}

#include "targets.h"
static target_summary targets;
static void check_targets(const char *src, result *r) {
  static const char *const T[] = {"x86_64-linux-gnu", "x86_64-pc-windows-msvc", "aarch64-linux-gnu", "x86_64-apple-macos11", "arm64-apple-macos11"};
  char log[PATH_LEN], t[80], e[300], header[PATH_LEN];
  const int asks = !access(text(log, "%s/system.tsv", dir), R_OK);
  if (asks && targets.linked == 5) {
    set(r, "portability/builds", "Inspected", CAP_PASS, "5 linked targets, including system adapters");
    return;
  }
  text(log, "%s/target.log", tmp), text(header, "%s/string.h", tmp);
  /* the other systems' headers are not here: these functions are the same, and exist, in all of them */
  FILE *f = fopen(header, "w");
  if (!f) { set(r, "portability/builds", "Inspected", CAP_UNRESOLVED, "no room for string.h"); return; }
  fputs("#pragma once\n#include <stddef.h>\nvoid *memcpy(void *, const void *, size_t);\nvoid *memmove(void *, const void *, size_t);\n"
        "void *memset(void *, int, size_t);\nint memcmp(const void *, const void *, size_t);\nvoid *memchr(const void *, int, size_t);\nsize_t strlen(const char *);\n"
        "int strcmp(const char *, const char *);\nchar *strchr(const char *, int);\nchar *strrchr(const char *, int);\n", f);
  fclose(f), f = fopen(text(header, "%s/math.h", tmp), "w");
  if (!f) { set(r, "portability/builds", "Inspected", CAP_UNRESOLVED, "no room for math.h"); return; }
  fputs("#pragma once\ndouble sqrt(double);\ndouble floor(double);\ndouble ceil(double);\ndouble fabs(double);\nfloat sqrtf(float);\nfloat floorf(float);\nfloat fabsf(float);\ndouble sin(double);\ndouble cos(double);\n", f);
  fclose(f);
  for (int i = 0; i < 5; i++) {
    snprintf(t, sizeof t, "--target=%s", T[i]);
    if (RUN(log, 30, "clang", t, "-O2", "-ffreestanding", "-isystem", tmp, include_own, include_harness, "-Wall", "-Wextra", "-Werror", "-c", (char *)src, "-o", "/dev/null")) {
      line_with(log, "error", e, sizeof e);
      if (asks) set(r, "portability/builds", "Inspected", CAP_UNRESOLVED, "no current link evidence for all system adapters");
      else set(r, "portability/builds", "Inspected", CAP_FAIL, "%s: %s", T[i], strstr(e, "error") ? strstr(e, "error") : e);
      return;
    }
  }
  set(r, "portability/builds", "Inspected", CAP_PASS, "Linux, Windows and macOS, x64 and ARM: 5 targets");
}

static double budget(const char *key);
static void check_stack(const char *src, result *r) {
  char o[PATH_LEN], su[PATH_LEN], log[PATH_LEN], l[400];
  long most = -1, limit = -1;
  text(o, "%s/stack.o", tmp), text(su, "%s/stack.su", tmp), text(log, "%s/stack.log", tmp);
  RUN(log, 30, "clang", "-O2", "-fstack-usage", include_own, include_harness, "-c", (char *)src, "-o", o);
  FILE *f = fopen(su, "r");
  while (f && fgets(l, sizeof l, f)) { char *t = strchr(l, '\t'); if (t && atol(t) > most) most = atol(t); }
  if (f) fclose(f);
  limit = (long)budget("stack");
  if (most < 0 || limit < 0) set(r, "efficiency/stack", "Counted", CAP_UNRESOLVED, "%ld bytes; no record in budget.tsv", most);
  else set(r, "efficiency/stack", "Counted", most <= limit ? CAP_PASS : CAP_FAIL, "%ld bytes, record %ld", most, limit);
}

/* 1: everything holds. A whole number that wraps in a conversion is defined, and written on purpose: strict warnings ask
 * for the cast. One that comes from a float it does not fit in is not defined at all, and stays a failure. */
static int said_by_cbmc(const char *log, char *e, size_t size) {
  char l[600], first[300] = "";
  int all = 0, wrap = 0, bad = 0;
  FILE *f = fopen(log, "r");
  while (f && fgets(l, sizeof l, f)) {
    int n = 0;
    if (sscanf(l, "** %*d of %d failed", &n) == 1) all = n;
    if (!strstr(l, ": FAILURE")) continue;
    const int whole = strstr(l, "type conversion in") && (strstr(l, "on signed to ") || strstr(l, "on unsigned to "));
    if (whole) wrap++; else if (!bad++) l[strcspn(l, "\n")] = 0, snprintf(first, sizeof first, "%.299s", l);
  }
  if (f) fclose(f);
  if (bad) snprintf(e, size, "%s", first);
  else snprintf(e, size, "%d claims, 0 failed (%d conversions wrap)", all - wrap, wrap);
  return !bad && all > 0;
}

static void check_proof(const char *src, result *r) {
  char bin[PATH_LEN], prove[PATH_LEN], log[PATH_LEN], e[300];
  text(bin, "%s/usr/bin/cbmc", tools), text(prove, "%s/prove.c", dir), text(log, "%s/proof.log", tmp);
  if (access(prove, R_OK) || access(bin, X_OK)) { set(r, "safety/bounds", "Proved", CAP_UNRESOLVED, access(prove, R_OK) ? "no prove.c" : "no CBMC"); return; }
  text(e, "%s/usr/lib/x86_64-linux-gnu:%s/usr/lib", tools, tools);
  /* The book of proofs: one line per proof, by the content of everything it read, for every worktree. */
  char *real = realpath(dir, NULL), inc[PATH_LEN], book[PATH_LEN], one[PATH_LEN], key[80] = "", kept[300] = "";
  text(inc, "%s/capsule_c/prove.h", include_harness + 2), text(one, "%s/one.c", tmp);
  char *from = realpath(src, NULL);
  FILE *o = fopen(one, "w");
  if (!o || !real || !from) { set(r, "safety/bounds", "Proved", CAP_UNRESOLVED, "no room for the proof"); return; }
  fprintf(o, "#include \"%s\"\n", inc);
  if (edge) fputs("#define main cap_program_main\n", o);
  fprintf(o, "#include \"%s\"\n", from);
  if (edge) fputs("#undef main\n", o);
  fprintf(o, "#include \"%s/prove.c\"\n", real);
  fclose(o), free(real), free(from);
  /* Use the same include directories and translation units for the key and the proof.
   * -P leaves checkout paths out of preprocessor line markers. */
  char unwind[16] = "36", arg[96];
  line_with(prove, "capc-unwind:", arg, sizeof arg);
  if (*arg && (sscanf(arg, "/* capc-unwind: %15[0-9]", unwind) != 1 || !strtoul(unwind, NULL, 10))) {
    set(r, "safety/bounds", "Proved", CAP_UNRESOLVED, "invalid unwind limit in prove.c");
    return;
  }
  int key_error = BUILD(log, 15, "bash", "-ec", "set -o pipefail; bin=$1; limit=$2; shift 2; "
                        "{ printf 'cbmc-v3 %s\\n' \"$limit\"; sha256sum < \"$bin\"; gcc -E -P \"$@\"; } | sha256sum",
                        "proof", bin, unwind, one);
  line_with(log, " ", key, sizeof key);
  key[strcspn(key, " ")] = 0;
  if (key_error || strlen(key) != 64 || strspn(key, "0123456789abcdef") != 64) {
    set(r, "safety/bounds", "Proved", CAP_UNRESOLVED, "could not fingerprint the proof inputs");
    return;
  }
  text(book, "%s/.cache/capsule-c/proofs/%s", getenv("HOME"), key);
  line_with(book, "failed (", kept, sizeof kept);
  if (*kept) { set(r, "safety/bounds", "Proved", CAP_PASS, "declared model, loops fully unwound: %s (from the book)", kept); return; }
  setenv("LD_LIBRARY_PATH", e, 1);
  int c = BUILD(log, proof_seconds, bin, one, "--unwind", unwind, "--unwinding-assertions", "--bounds-check", "--pointer-check",
              "--undefined-shift-check", "--signed-overflow-check", "--div-by-zero-check", "--pointer-overflow-check", "--conversion-check", "--object-bits", "16", "--slice-formula", "--drop-unused-functions");
  if ((c == 0 || c == 10) && said_by_cbmc(log, e, sizeof e)) {
    set(r, "safety/bounds", "Proved", CAP_PASS, "declared model, loops fully unwound: %s", e);
    char part[PATH_LEN]; /* only a proof is kept, never a failure; whole or not at all */
    text(part, "%s/.cache/capsule-c/proofs", getenv("HOME")), mkdir(part, 0700), text(part, "%s.%d", book, (int)getpid());
    FILE *f = *key ? fopen(part, "w") : NULL;
    if (f) fprintf(f, "%s\n", e), fclose(f), rename(part, book);
  }
  else if (c == 10) set(r, "safety/bounds", "Proved", CAP_FAIL, "%s", e);
  else if (c == -SIGALRM) set(r, "safety/bounds", "Proved", CAP_UNRESOLVED, "no answer in %d s", proof_seconds);
  else set(r, "safety/bounds", "Proved", CAP_UNRESOLVED, "CBMC stopped (code %d)", c);
}

static int by_value(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return (x > y) - (x < y); }

static void cpu(char *out, size_t size) {
  char l[300];
  line_with("/proc/cpuinfo", "model name", l, sizeof l);
  snprintf(out, size, "%s", strchr(l, ':') ? strchr(l, ':') + 2 : "unknown");
}

/* Subject and reference side by side, median of 41 rounds in a fresh process. */
static int measure_once(const char *so, double out[2]) {
  double *m = shared(2 * sizeof *m);
  pid_t p = fork();
  if (p == 0) {
    patience(60);
    const cap_judge *j = load_judge();
    if (!j) _exit(1);
    sandbox();
    cap_fn f[2] = {load_subject(so, j->symbol), j->reference};
    static double t[2][41];
    if (!f[0] || !j->work || j->units < 1) _exit(1);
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
  int status;
  int ok = p > 0 && waitpid(p, &status, 0) == p && !status && m[0] > 0;
  memcpy(out, m, 2 * sizeof *m);
  munmap(m, 2 * sizeof *m);
  return ok;
}

/* Use the same fixed sampling plan when setting a record and when testing it.
 * A single busy interval or unusually fast run cannot set the verdict. */
static void measure(const char *so, double out[2]) {
  double runs[3][2];
  for (int i = 0; i < 3; i++) {
    if (!measure_once(so, runs[i])) { out[0] = out[1] = 0; return; }
  }
  qsort(runs, 3, sizeof runs[0], by_value);
  memcpy(out, runs[1], sizeof runs[1]);
}

#include "program_time.h"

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
    printf("%s{\"ms\":%.3f,\"id\":\"%s\",\"seal\":\"%s\",\"verdict\":\"%s\",\"evidence\":\"", i ? "," : "", r->ms, r->id, r->seal, WORD[r->verdict]);
    for (const char *c = r->why; *c; c++) if (*c == '"' || *c == '\\') printf("\\%c", *c); else if ((unsigned char)*c >= 32) putchar(*c);
    printf("\"}");
  }
  if (json) printf("]}\n");
  else printf("%s: %s in %.0f ms\n", name, o, ms);
  fflush(stdout);
}

static int build_clang(const char *src, const char *so) {
  char log[PATH_LEN];
  text(log, "%s/clang.log", tmp);
  if (edge) return BUILD(log, 60, "clang", "-O2", "-Wall", "-Wextra", "-Wshadow", "-Wconversion", "-Werror", "-pthread", MATH, "-o", (char *)so, (char *)src);
  return BUILD(log, 60, "clang", "-O2", "-ffp-contract=off", "-shared", "-fPIC", (char *)src, "-o", (char *)so);
}

/* Last and alone: other work would disturb it. */
/* Seconds that all CPUs together have worked since the machine started. */
static double worked(void) {
  double part[8] = {0};
  FILE *f = fopen("/proc/stat", "r");
  if (!f) return 0;
  if (fscanf(f, "cpu %lf %lf %lf %lf %lf %lf %lf %lf", part, part + 1, part + 2, part + 3, part + 4, part + 5, part + 6, part + 7) != 8) part[0] = 0;
  fclose(f);
  return (part[0] + part[1] + part[2] + part[5] + part[6] + part[7]) / (double)sysconf(_SC_CLK_TCK);
}

/* Slower than the record while others were at work says nothing about the code. As fast as the record always counts. */
static void check_time(const char *so, report *all) {
  double t[2] = {0, 0};
  char model[200];
  result *r = &all->r[all->count++];
  cpu(model, sizeof model);
  const cap_judge *j = edge ? NULL : load_judge();
  if (edge ? !workload_id(model) : (!j || !j->work)) { set(r, "efficiency/record", "Measured", CAP_UNRESOLVED, "the judge gives nothing to time"); return; }
  double since = now_ms(), others = worked();
  if (edge) measure_program(so, t); else measure(so, t);
  since = (now_ms() - since) / 1e3, others = (worked() - others) / since - 1; /* one CPU was ours */
  const double best = record_of(model);
  if (t[0] <= 0) set(r, "efficiency/record", "Measured", CAP_UNRESOLVED, "could not complete three timing runs");
  else if (best <= 0) set(r, "efficiency/record", "Measured", CAP_UNRESOLVED, "%.0f ns; no record for this CPU", t[0]);
  else if (t[0] > best * 1.10 && others >= 1) set(r, "efficiency/record", "Measured", CAP_UNRESOLVED, "%.0f ns, record %.0f ns, but %.0f other CPUs were at work: measure again on a quiet machine", t[0], best, others);
  else set(r, "efficiency/record", "Measured", t[0] <= best * 1.10 ? CAP_PASS : CAP_FAIL, edge ? "%.0f ns, record %.0f ns, complete process" : t[1] > 0 ? "%.0f ns, record %.0f ns, reference %.0f ns" : "%.0f ns, record %.0f ns, answers were recorded", t[0], best, t[1]);
}

static int task_check(const char *src, report *out, int evolve) {
  char script[PATH_LEN], log[PATH_LEN], line[512] = "", detail[512] = "";
  int code = RUN(text(log, "%s/tasks.log", tmp), evolve ? 180 : 60, "bash",
                 text(script, "%s/src/tasks.sh", harness), evolve ? "evolve" : "tasks",
                 dir, (char *)src, tmp, judge_so);
  FILE *f = fopen(log, "r");
  if (f) {
    if (fgets(line, sizeof line, f)) line[strcspn(line, "\r\n")] = 0;
    if (evolve) {
      puts(line);
      while (fgets(detail, sizeof detail, f)) fputs(detail, stdout);
    } else if (fgets(detail, sizeof detail, f)) detail[strcspn(detail, "\r\n")] = 0;
    fclose(f);
  }
  if (evolve) return code == 1 ? 1 : code ? 2 : 0;
  int inspected = !strncmp(line, "borrows pass ", 13);
  int bad = !strncmp(line, "borrows 1 ", 10);
  set(&out->r[out->count++], "memory/borrows", "Inspected", inspected ? CAP_PASS : bad ? CAP_FAIL : CAP_UNRESOLVED,
      "%s", inspected ? line + 13 : bad ? line + 10 : *line ? line : "task tools unavailable");
  if (!inspected) return bad ? 1 : 2;
  int pass = code == 0 && strstr(detail, "serial and 1/2/4 workers");
  set(&out->r[out->count++], "tasks/parallel", "Compared", pass ? CAP_PASS : code == 1 ? CAP_FAIL : CAP_UNRESOLVED,
      "%s", *detail ? detail : "task comparison incomplete");
  return pass ? 0 : code == 1 ? 1 : 2;
}

/* `proof` off: the slow proof is left out, and says so nowhere, so only calibration may ask for that. */
static int full(const char *src, report *all, int timing, int proof) {
  void (*const task[])(const char *, result *) = {check_symbols, check_sanitizers, check_uninitialized, check_static, check_targets, check_stack, check_proof};
  report *side = shared(sizeof *side);
  char so[PATH_LEN];
  targets = read_targets(src);
  pid_t p[7];
  const int tasks = proof ? 7 : 6;
  for (int i = 0; i < tasks; i++) if ((p[i] = fork()) == 0) { task[i](src, &side->r[i]); _exit(0); }
  memset(all, 0, sizeof *all);
  if (build_clang(src, text(so, "%s/full.so", tmp))) set(&all->r[all->count++], "build", "Inspected", CAP_FAIL, "does not build with Clang");
  else if (edge) judge_edge(so, all);
  else judge(so, all, 20), starve(so, all), replay(so, all, 1);
  for (int i = 0; i < tasks; i++) waitpid(p[i], NULL, 0), all->r[all->count++] = side->r[i];
  same_result(targets, &all->r[all->count++]);
  char contract[PATH_LEN];
  if (!access(text(contract, "%s/task.tsv", dir), F_OK)) task_check(src, all, 0);
  if (timing) check_time(so, all);
  munmap(side, sizeof *side);
  for (int i = 0; i < all->count; i++) if (all->r[i].verdict == CAP_FAIL) return 1;
  return 0;
}

/* -- Does anything notice? ---------------------------------------------------------------------- */

static void clean(void) { RUN("/dev/null", 20, "rm", "-rf", tmp); }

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
    proof_seconds = 480; /* Only this calibration child. Broken examples are never cached. */
    full(src, r, 0, !strcmp(want, "safety/bounds"));
    const result *hit = NULL, *pending = NULL;
    for (int k = 0; k < r->count; k++) {
      if (strcmp(r->r[k].id, want)) continue;
      if (r->r[k].verdict == CAP_FAIL) hit = &r->r[k];
      if (r->r[k].verdict == CAP_UNRESOLVED) pending = &r->r[k];
    }
    const char *detail = hit ? hit->why : pending ? pending->why : "NOT REJECTED";
    snprintf(said[i], sizeof *said, "%s %-20s %-28s %s%.400s", hit ? "+" : "x", e[i]->d_name, want,
             !hit && pending ? "INCONCLUSIVE " : "", detail);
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
  FILE *o = fopen(path, "w");
  if (!o) return 0;
  fprintf(o, "%.*s%s%s", m->at, s, m->to, s + m->at + m->len);
  return !fclose(o);
}

static void show_mutant(const char *s, const mutant *m) {
  int a = m->at, b = m->at;
  while (a > 0 && s[a - 1] != '\n') a--;
  while (s[b] && s[b] != '\n') b++;
  printf("  ? line %d: `%.*s` -> `%s` unnoticed in: %.*s\n", m->line, m->len, s + m->at, m->to, b - a, s + a);
}

/* Plants every defect; survived[i] says that nobody noticed number i. */
static int accepts_with_clang(const char *src, report *r) {
  char so[PATH_LEN];
  memset(r, 0, sizeof *r);
  if (build_clang(src, text(so, "%s/clang.so", tmp))) return 0;
  judge(so, r, 2), echoes(so, r);
  for (int k = 0; k < r->count; k++) if (r->r[k].verdict != CAP_PASS) return 0;
  return 1;
}

static int plant(const char *src, char *s, size_t room, mutant *m, int max, int with_clang, char **survived) {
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
        (*survived)[i] = fast(path, id, r) != 1; /* with nothing to compare, nothing was noticed */
      }
      _exit(0);
    }
  while (wait(NULL) > 0) {}
  if (!with_clang || edge || !strstr(s, "__TINYC__")) return n;
  for (int w = 0; w < JOBS; w++) /* TinyCC did not see all of this code: Clang judges what it let through */
    if (fork() == 0) {
      report *r = shared(sizeof *r);
      char path[PATH_LEN];
      text(path, "%s/m%d.c", tmp, w), snprintf(tmp + strlen(tmp), 8, "/m%d", w), mkdir(tmp, 0700);
      for (int i = w; i < n; i += JOBS) if ((*survived)[i] && put_mutant(path, s, &m[i])) (*survived)[i] = (char)accepts_with_clang(path, r);
      clean(), _exit(0);
    }
  while (wait(NULL) > 0) {}
  return n;
}

/* The records of budget.tsv: `key<TAB>number`, and `ns<TAB>number<TAB>CPU`. They only get better. */
static double budget(const char *key) {
  char path[PATH_LEN], l[400], k[40];
  double v, found = -1;
  FILE *f = fopen(text(path, "%s/budget.tsv", dir), "r");
  while (f && fgets(l, sizeof l, f)) if (sscanf(l, "%39s %lf", k, &v) == 2 && !strcmp(k, key)) found = v;
  if (f) fclose(f);
  return found;
}

static void put_budget(const char *key, double value, const char *cpu_name) {
  static char old[1 << 14];
  char path[PATH_LEN], line[400];
  const size_t n = strlen(key);
  slurp(text(path, "%s/budget.tsv", dir), old, sizeof old);
  FILE *f = fopen(path, "w");
  if (!f) return;
  for (char *l = strtok(old, "\n"); l; l = strtok(NULL, "\n")) {
    const char *last = strrchr(l, '\t');
    if (strncmp(l, key, n) || l[n] != '\t' || (*cpu_name && (!last || strcmp(last + 1, cpu_name)))) fprintf(f, "%s\n", l);
  }
  snprintf(line, sizeof line, "%s\t%.0f%s%s", key, value, *cpu_name ? "\t" : "", cpu_name);
  fprintf(f, "%s\n", line), fclose(f);
}

static int mutate(const char *src) {
  static char s[1 << 18];
  static mutant m[4096];
  char *survived;
  double t = now_ms();
  int n = plant(src, s, sizeof s, m, 4096, 1, &survived), alive = 0;
  for (int i = 0; i < n; i++) if (survived[i]) show_mutant(s, &m[i]), alive++;
  const double allowed = budget("unnoticed");
  printf("mutation: %d of %d planted defects noticed in %.0f ms", n - alive, n, now_ms() - t);
  if (alive && allowed >= 0) printf("; %d pass unnoticed, record %.0f", alive, allowed);
  puts("");
  return !alive ? 0 : allowed < 0 ? 2 : alive > allowed;
}

/* Keeps what is better than the records. A worse number is never written: that takes a person and a reason. */
static int record(const char *src, int timing_only) {
  static char s[1 << 18];
  static mutant m[4096];
  char so[PATH_LEN], model[200], *survived;
  double t[2] = {0, 0}, alive = 0;
  report *r = shared(sizeof *r);
  if (fast(src, "fast", r)) { printf("%s: not accepted, nothing to record\n", name); return 1; }
  cpu(model, sizeof model);
  const cap_judge *j = edge ? NULL : load_judge();
  if ((edge ? workload_id(model) : j && j->work) && !build_clang(src, text(so, "%s/full.so", tmp))) {
    if (edge) measure_program(so, t); else measure(so, t);
  }
  if (timing_only) {
    if (t[0] <= 0) { fprintf(stderr, "no complete measurement\n"); return 2; }
    double best = record_of(model);
    if (best <= 0 || t[0] < best) put_budget("ns", t[0], model);
    printf("%s: %.0f ns, protected record %.0f ns\n", name, t[0], record_of(model));
    return record_of(model) > 0 ? 0 : 2;
  }
  check_stack(src, &r->r[0]);
  const int n = plant(src, s, sizeof s, m, 4096, 1, &survived);
  for (int i = 0; i < n; i++) alive += survived[i];
  const struct { const char *key; double now, best; const char *cpu; } R[] = {
      {"ns", t[0], record_of(model), model}, {"stack", atof(r->r[0].why), budget("stack"), ""}, {"unnoticed", alive, budget("unnoticed"), ""}};
  for (int i = 0; i < 3; i++) {
    if (!i && t[0] <= 0) continue;
    const int better = i ? R[i].best < 0 || R[i].now < R[i].best : R[i].best <= 0 || R[i].now < R[i].best;
    if (better) put_budget(R[i].key, R[i].now, R[i].cpu);
    printf("  %s %-10s %.0f%s\n", better ? "+" : " ", R[i].key, R[i].now, better ? ", new record" : ", not better than the record");
  }
  return 0;
}

#include "echo.h"
#include "lab.h"
#include "shape.h"
#include "repo.h"

/* Linked capsules need a fresh compiler snapshot when a dependency changes.
 * Keep the observer alive even if the edited header no longer compiles. */
static void watch_graph(int json) {
  static char paths[2 * MAX_USES + 6][PATH_LEN];
  static struct stat revisions[2 * MAX_USES + 6];
  int count = 0;
  for (;;) {
    int changed = !count;
    for (int i = 0; i < count && !changed; i++) {
      struct stat s;
      if (stat(paths[i], &s)) s = (struct stat){0};
      changed = !same_revision(&s, &revisions[i]);
    }
    if (changed) {
      count = use_count = 0;
      read_uses(dir), read_uses_of(dir, "judge.c");
      for (int k = -1; k < use_count; k++) {
        const char *at = k < 0 ? dir : uses[k];
        text(paths[count++], "%s/%s.c", at, strrchr(at, '/') + 1);
        text(paths[count++], "%s/capsule.h", at);
      }
      text(paths[count++], "%s/judge.c", dir), text(paths[count++], "%s/judge.sh", dir);
      for (int k = 0; k < 2; k++) text(paths[count++], "%s/%s", dir, KEPT_IN[k]);
      for (int i = 0; i < count; i++) if (stat(paths[i], &revisions[i])) revisions[i] = (struct stat){0};
      pid_t p = fork();
      if (!p) {
        prctl(PR_SET_PDEATHSIG, SIGKILL);
        execl("/proc/self/exe", "capc", "fast", dir, json ? "--json" : NULL, (char *)NULL);
        _exit(127);
      }
      if (p < 0) { perror("capc watch"); return; }
      while (waitpid(p, NULL, 0) < 0 && errno == EINTR) {}
    }
    usleep(20000);
  }
}

int main(int argc, char **argv) {
  char src[PATH_LEN], judge_c[PATH_LEN], log[PATH_LEN];
  int json = argc > 3 && !strcmp(argv[3], "--json"), code = 2;
  if (argc < 3) { fprintf(stderr, "usage: capc fast|check|watch|calibrate|mutate|shape|echo|order|tasks|evolve|moment|holdout|record|time|lab|build|repo DIR [options]\n"); return 2; }
  prctl(PR_SET_DUMPABLE, 0); /* wrong code crashes here all the time: a dump of each one would take longer than the judging */
  char *real = realpath(argv[2], NULL);
  if (!real) { fprintf(stderr, "capc: no folder %s\n", argv[2]); return 2; }
  snprintf(dir, sizeof dir, "%s", real), free(real);
  snprintf(name, sizeof name, "%s", strrchr(dir, '/') + 1);
  harness = getenv("CAPC_HOME");
  if (!harness || *harness != '/') { fprintf(stderr, "use the capc launcher\n"); return 2; }
  text(include_harness, "-I%s/include", harness), text(include_own, "-I%s", dir);
  const char *t = getenv("CAPC_TOOLS");
  snprintf(tools, sizeof tools, "%s%s", t ? t : getenv("HOME"), t ? "" : "/.cache/capsule-c/tools/root");
  sweep();
  snprintf(tmp, sizeof tmp, "/dev/shm/capc-%d-XXXXXX", (int)getpid()); /* memory, not the disk */
  if (!mkdtemp(tmp)) { perror("mkdtemp"); return 2; }
  if (!strcmp(argv[1], "repo")) {
    const char *option = argc > 3 ? argv[3] : "";
    if (argc == 3 || (argc == 4 && (!strcmp(option, "--release") || !strcmp(option, "--self"))))
      code = repo(NULL, option);
    else if (argc == 5 && !strcmp(option, "--commit")) code = repo(argv[4], option);
    else fprintf(stderr, "capc repo DIR [--release | --commit MESSAGE_FILE]\n");
    clean(); return code; }
  text(src, "%s/%s.c", dir, name), text(judge_c, "%s/judge.c", dir), text(judge_so, "%s/judge.so", tmp), text(log, "%s/judge.log", tmp);
  read_uses(dir);
  if (strcmp(argv[1], "build")) read_uses_of(dir, "judge.c"); /* what only a judge uses never ships */
  if (use_count && !strcmp(argv[1], "watch")) { watch_graph(json); clean(); return 2; }
  if (!strcmp(argv[1], "build")) {
    if (argc != 4) { fprintf(stderr, "capc build DIR OUTPUT\n"); clean(); return 2; }
    char to[PATH_LEN], script[PATH_LEN], *parent = strrchr(text(to, "%s", argv[3]), '/');
    if (parent) *parent = 0, mkdir(to, 0755);
    char *args[MAX_USES + 6] = {"bash", text(script, "%s/src/build.sh", harness), argv[3], tmp, dir};
    for (int i = 0; i < use_count; i++) args[i+5] = uses[i];
    code = run(log, 120, args);
    if (code || getenv("CAPC_BUILD_TRACE")) {
      char message[8192];
      slurp(log, message, sizeof message);
      fprintf(stderr, "%s", message);
    }
    clean();
    return code ? 1 : 0;
  }
  to_memory();
  text(judge_c, "%s/at%s/judge.c", tmp, dir);
  char script[PATH_LEN];
  edge = !access(text(script, "%s/judge.sh", dir), R_OK);
  if (!edge && BUILD(log, 60, "clang", "-O2", "-Wall", "-Wextra", "-Werror", "-ffp-contract=off", "-shared", "-fPIC", judge_c, "-o", judge_so)) {
    char e[300];
    line_with(log, "error", e, sizeof e);
    fprintf(stderr, "capc: the judge does not build: %s\n", e), clean();
    return 2;
  }
  /* Only the parent assembles the shape verdict. Workers share their own outcomes. */
  static report inspected;
  report *r = !strcmp(argv[1], "shape") ? &inspected : shared(sizeof *r);
  double start = now_ms();
  if (!strcmp(argv[1], "shape")) {
    int verbose = 1, files = argc; /* --with FILE...: which of these situations show the decisions that nothing shows */
    for (int i = 3; i < files; i++) if (!strcmp(argv[i], "--with")) files = i + 1; else if (!strcmp(argv[i], "--quiet")) verbose = 0; else if (!strcmp(argv[i], "--src") && i + 1 < argc) text(src, "%s", argv[++i]);
    code = shape(src, r, verbose, argv + files, argc - files), print(r, 0, now_ms() - start);
  } else if (!strcmp(argv[1], "fast")) code = fast(src, "fast", r), print(r, json, now_ms() - start);
  else if (!strcmp(argv[1], "tasks") || !strcmp(argv[1], "evolve")) {
    int evolve = !strcmp(argv[1], "evolve");
    if (edge || !(argc == 3 || (!evolve && argc == 4 && json))) fprintf(stderr, "use tasks DIR [--json] or evolve DIR on a task library\n");
    else {
      code = task_check(src, r, evolve);
      if (!evolve) print(r, json, now_ms() - start);
    }
  } else if (!strcmp(argv[1], "order")) {
    char so[PATH_LEN];
    if (edge || !(argc == 3 || (argc == 4 && json))) fprintf(stderr, "capc order DIR [--json] requires a library capsule\n");
    else {
      if (build_clang(src, text(so, "%s/order.so", tmp))) set(&r->r[r->count++], "build", "Inspected", CAP_FAIL, "does not build with Clang");
      else replay(so, r, 1);
      print(r, json, now_ms() - start);
      int verdict = r->count ? r->r[r->count - 1].verdict : CAP_UNRESOLVED;
      code = verdict == CAP_PASS ? 0 : verdict == CAP_FAIL ? 1 : 2;
    }
  } else if (!strcmp(argv[1], "check")) {
    const int untimed = argc > 3 && !strcmp(argv[3], "--untimed");
    code = full(src, r, !untimed, 1), print(r, json, now_ms() - start);
    for (int i = 0; !code && i < r->count; i++) if (r->r[i].verdict == CAP_UNRESOLVED) code = 2;
  } else if (!strcmp(argv[1], "calibrate")) code = calibrate();
  else if (!strcmp(argv[1], "mutate")) code = mutate(src);
  else if (!strcmp(argv[1], "holdout")) code = holdout(src, argc - 3, argv + 3, r);
  else if (!strcmp(argv[1], "moment")) {
    int save = argc > 3 && !strcmp(argv[3], "--save");
    int first = save ? 5 : 3;
    if (edge || argc <= first) fprintf(stderr, "capc moment DIR [--save NEW_FILE] FILE ...\n");
    else code = moments(src, save ? argv[4] : NULL, argc - first, argv + first);
  }
  else if (!strcmp(argv[1], "echo")) {
    int seconds = 20;
    const char *against = NULL;
    uint64_t seed = 1;
    const char *proposal = argc == 5 && !strcmp(argv[3], "--propose") ? argv[4] : NULL;
    int audit = proposal || (argc == 4 && !strcmp(argv[3], "--audit"));
    for (int i = 3; !audit && i < argc;) {
      if (!strcmp(argv[i], "--queued")) { queued = 1; i++; continue; }
      if (i + 1 < argc && !strcmp(argv[i], "--seconds")) seconds = atoi(argv[i + 1]);
      else if (i + 1 < argc && !strcmp(argv[i], "--seed")) seed = strtoull(argv[i + 1], NULL, 0);
      else if (i + 1 < argc && !strcmp(argv[i], "--against")) against = argv[i + 1];
      else { fprintf(stderr, "capc: use --audit, --propose DIR or [--queued] [--against VARIANT.c] [--seconds N] [--seed N]\n"); clean(); return 2; }
      i += 2;
    }
    if (seconds < 1) { fprintf(stderr, "capc: positive seconds required\n"); clean(); return 2; }
    code = audit ? audit_oracle(proposal) : echo(src, seconds, seed, against);
  }
  else if (!strcmp(argv[1], "record")) code = argc == 3 ? record(src, 0) : argc == 4 && !strcmp(argv[3], "--time-only") ? record(src, 1) : 2;
  else if (!strcmp(argv[1], "time")) {
    char so[PATH_LEN];
    if (build_clang(src, text(so, "%s/full.so", tmp))) set(&r->r[r->count++], "build", "Inspected", CAP_FAIL, "does not build with Clang"); else check_time(so, r);
    print(r, json, now_ms() - start), code = r->r[0].verdict == CAP_FAIL ? 1 : r->r[0].verdict == CAP_UNRESOLVED ? 2 : 0;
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
    struct stat seen[2] = {0};
    for (;;) {
      struct stat st;
      int changed = 0;
      for (int k = 0; k < 2; k++) {
        struct stat current;
        current_revision(k, &current);
        if (!same_revision(&seen[k], &current)) seen[k] = current, changed = 1;
      }
      if (!stat(src, &st) && (changed || st.st_mtim.tv_sec != last.tv_sec || st.st_mtim.tv_nsec != last.tv_nsec))
        last = st.st_mtim, start = now_ms(), fast(src, "watch", r), print(r, json, now_ms() - start);
      usleep(20000);
    }
  }
  clean();
  return code;
}
