/* The Lab: many ideas at once, in processes that may die.
 *
 * A supervisor keeps one worker process per core. A worker takes an idea from a queue in shared memory,
 * builds it in memory and judges it in a child that may only compute. An idea that crashes, hangs or
 * asks the system for something ends its own child. A worker that dies is replaced and its idea goes
 * back to the queue. Timing never shares the machine with other work: it runs last, one at a time. */
#ifndef LAB_H
#define LAB_H
#include <math.h>
#include <semaphore.h>
#include <stdatomic.h>

enum { MAX_IDEAS = 2048, MAX_JOBS = 4 * MAX_IDEAS, MAX_AXES = 8, MAX_VALUES = 12, MAX_WORKERS = 64, FINALISTS = 20, TRIES = 5 };
enum { EMPTY, QUEUED, DONE, RUNNING = 16 }; /* RUNNING + the worker that has it: one word, one step */
enum { TCC, CLANG2, CLANG3, GCC2, GCC3, TOOLS };
static const char *const TOOL[TOOLS] = {"TinyCC", "clang -O2", "clang -O3", "gcc -O2", "gcc -O3"};

typedef struct { _Atomic int state; int idea, tool, used, verdict, tries; char why[200]; } job;
typedef struct { sem_t ready, done; _Atomic int count; job j[MAX_JOBS]; } table;
typedef struct { char id[96]; int pick[MAX_AXES], alive, used; double ns; struct timespec saved; } idea;
typedef struct { int idea, tool; double ns, low, high; } timing;

static table *lab;
static idea ideas[MAX_IDEAS];
static int idea_count, axes, values[MAX_AXES], workers = 0, chaos, lost;
static char axis[MAX_AXES][24], value[MAX_AXES][MAX_VALUES][24];
static pid_t worker_pid[MAX_WORKERS];
static volatile sig_atomic_t stop;
static void on_stop(int s) { (void)s, stop = 1; }

static char *idea_src(char *out, int i) { return text(out, "%s/i%d.c", tmp, i); }
static char *idea_so(char *out, int i, int tool) { return text(out, "%s/i%d.%d.so", tmp, i, tool); }

/* -- Workers ------------------------------------------------------------------------------------ */

static int lab_build(int i, int tool) {
  char src[PATH_LEN], so[PATH_LEN], part[PATH_LEN], log[PATH_LEN], tcc[PATH_LEN], lib[PATH_LEN];
  idea_src(src, i), idea_so(so, i, tool);
  text(part, "%s/p%d.so", tmp, (int)getpid()), text(log, "%s/p%d.log", tmp, (int)getpid());
  text(tcc, "%s/usr/bin/tcc", tools), text(lib, "-B%s/usr/lib/x86_64-linux-gnu/tcc", tools);
  int bad = tool == TCC ? RUN(log, 10, tcc, lib, "-shared", "-o", part, src)
                        : RUN(log, 30, tool >= GCC2 ? "gcc" : "clang", tool == CLANG2 || tool == GCC2 ? "-O2" : "-O3",
                              "-ffp-contract=off", "-shared", "-fPIC", src, "-o", part);
  if (!bad) bad = rename(part, so); /* whole or not at all: this worker may die at any point */
  return bad;
}

static void lab_work(job *j, report *r) {
  char so[PATH_LEN], log[PATH_LEN], e[180];
  j->used = j->tool;
  int bad = lab_build(j->idea, j->tool);
  if (bad && j->tool == TCC) j->used = CLANG2, bad = lab_build(j->idea, CLANG2); /* vectors, or a real error */
  if (bad) {
    line_with(text(log, "%s/p%d.log", tmp, (int)getpid()), "error", e, sizeof e);
    const char *at = strstr(e, "error");
    j->verdict = CAP_FAIL, snprintf(j->why, sizeof j->why, "build: %s", at ? at : "the compiler stopped");
    return;
  }
  judge(idea_so(so, j->idea, j->used), r, 2), starve(so, r);
  int verdict = r->count ? CAP_PASS : CAP_UNRESOLVED;
  snprintf(j->why, sizeof j->why, "%d criteria", r->count);
  for (int i = 0; i < r->count && verdict != CAP_FAIL; i++)
    if (r->r[i].verdict != CAP_PASS) verdict = r->r[i].verdict, snprintf(j->why, sizeof j->why, "%s: %.150s", r->r[i].id, r->r[i].why);
  j->verdict = verdict;
}

static void lab_worker(int w) {
  prctl(PR_SET_PDEATHSIG, SIGKILL);
  signal(SIGINT, SIG_IGN), signal(SIGTERM, SIG_DFL);
  report *r = shared(sizeof *r);
  for (;;) {
    while (sem_wait(&lab->ready)) {}
    int n = atomic_load(&lab->count);
    for (int i = 0; i < n; i++) {
      int want = QUEUED;
      if (atomic_load(&lab->j[i].state) != QUEUED || !atomic_compare_exchange_strong(&lab->j[i].state, &want, RUNNING + w)) continue;
      lab_work(&lab->j[i], r);
      atomic_store(&lab->j[i].state, DONE), sem_post(&lab->done);
      break;
    }
  }
}

static void hire(int w) {
  if ((worker_pid[w] = fork()) == 0) lab_worker(w), _exit(0);
}

/* A dead worker is replaced. Its idea is tried again, a few times: it may be what killed it. */
static void supervise(void) {
  int st;
  for (pid_t p; (p = waitpid(-1, &st, WNOHANG)) > 0;)
    for (int w = 0; w < workers; w++) {
      if (worker_pid[w] != p) continue;
      lost++;
      for (int i = 0; i < atomic_load(&lab->count); i++) {
        job *j = &lab->j[i];
        if (atomic_load(&j->state) != RUNNING + w) continue;
        if (++j->tries < TRIES || chaos) atomic_store(&j->state, QUEUED);
        else j->verdict = CAP_UNRESOLVED, snprintf(j->why, sizeof j->why, "its worker died %d times", TRIES), atomic_store(&j->state, DONE);
      }
      hire(w), sem_post(&lab->ready);
    }
}

static void add(int i, int tool) {
  job *j = &lab->j[atomic_load(&lab->count)];
  j->idea = i, j->tool = tool, j->tries = 0, j->verdict = CAP_UNRESOLVED;
  atomic_store(&j->state, QUEUED), atomic_fetch_add(&lab->count, 1);
}

/* Runs what was added; false if the user asked to stop. */
static int finish_all(void) {
  int n = atomic_load(&lab->count), done = 0;
  double hit = now_ms() + 100;
  for (int i = 0; i < n; i++) sem_post(&lab->ready);
  while (!stop && done < n) {
    struct timespec t;
    clock_gettime(CLOCK_REALTIME, &t);
    t.tv_nsec += 5000000;
    if (t.tv_nsec >= 1000000000) t.tv_sec++, t.tv_nsec -= 1000000000;
    sem_timedwait(&lab->done, &t);
    if (chaos && now_ms() > hit) kill(worker_pid[rand() % workers], SIGKILL), hit = now_ms() + 100;
    supervise();
    while (done < n && atomic_load(&lab->j[done].state) == DONE) done++;
  }
  return !stop;
}

static void begin(void) {
  int n = atomic_load(&lab->count);
  atomic_store(&lab->count, 0);
  for (int i = 0; i < n; i++) atomic_store(&lab->j[i].state, EMPTY);
}

/* -- Ideas -------------------------------------------------------------------------------------- */

static size_t slurp(const char *path, char *out, size_t size) {
  FILE *f = fopen(path, "r");
  size_t n = f ? fread(out, 1, size - 1, f) : 0;
  if (f) fclose(f);
  out[n] = 0;
  return n;
}

static void put_idea(int i, const char *defines, const char *from, const char *body) {
  char path[PATH_LEN];
  FILE *f = fopen(idea_src(path, i), "w");
  if (f) fprintf(f, "%s#line 1 \"%s\"\n%s", defines, from, body), fclose(f);
}

/* Every combination of the axes in space.tsv becomes one idea built from space.c. */
static void read_space(const char *from) {
  static char body[1 << 18];
  char path[PATH_LEN], l[400];
  FILE *f = fopen(text(path, "%s/space.tsv", from), "r");
  if (!f || !slurp(text(path, "%s/space.c", from), body, sizeof body)) { if (f) fclose(f); return; }
  while (fgets(l, sizeof l, f) && axes < MAX_AXES) {
    char *save = NULL, *t = strtok_r(l, " \t\r\n", &save);
    if (!t) continue;
    snprintf(axis[axes], sizeof *axis, "%s", t);
    while ((t = strtok_r(NULL, " \t\r\n", &save)) && values[axes] < MAX_VALUES) snprintf(value[axes][values[axes]++], sizeof value[0][0], "%s", t);
    axes += values[axes] > 0;
  }
  fclose(f);
  int total = axes > 0;
  for (int a = 0; a < axes; a++) total *= values[a];
  if (total > MAX_IDEAS / 2) fprintf(stderr, "capc: the space has %d ideas, only the first %d run\n", total, MAX_IDEAS / 2), total = MAX_IDEAS / 2;
  for (int k = 0; k < total; k++) {
    idea *d = &ideas[idea_count];
    char defines[400];
    int n = 0, m = 0, rest = k;
    for (int a = 0; a < axes; a++) {
      d->pick[a] = rest % values[a], rest /= values[a];
      const char *v = value[a][d->pick[a]];
      n += snprintf(defines + n, sizeof defines - (size_t)n, "#define %s_%s 1\n", axis[a], v);
      m += snprintf(d->id + m, sizeof d->id - (size_t)m, "%s%s", a ? "+" : "", v);
      if (n >= (int)sizeof defines || m >= (int)sizeof d->id) { fprintf(stderr, "capc: names in space.tsv are too long\n"), exit(2); }
    }
    put_idea(idea_count++, defines, "space.c", body);
  }
}

/* Any other .c file is one idea. Marks the new and the changed ones in `fresh`, returns how many. */
static int read_files(const char *from, int *fresh) {
  static char body[1 << 18];
  char path[PATH_LEN];
  int n = 0;
  DIR *d = opendir(from);
  for (struct dirent *e; d && (e = readdir(d));) {
    size_t len = strlen(e->d_name);
    struct stat st;
    if (len < 3 || len > 90 || strcmp(e->d_name + len - 2, ".c") || !strcmp(e->d_name, "space.c") || stat(text(path, "%s/%s", from, e->d_name), &st)) continue;
    int i = 0;
    while (i < idea_count && strcmp(ideas[i].id, e->d_name)) i++;
    if (i == MAX_IDEAS) continue;
    if (i == idea_count) snprintf(ideas[i].id, sizeof ideas[i].id, "%s", e->d_name), ideas[i].pick[0] = -1, idea_count++;
    if (!memcmp(&ideas[i].saved, &st.st_mtim, sizeof st.st_mtim)) continue;
    ideas[i].saved = st.st_mtim;
    if (slurp(path, body, sizeof body)) put_idea(i, "", e->d_name, body), fresh[n++] = i;
  }
  if (d) closedir(d);
  return n;
}

/* -- Timing: alone, one at a time ----------------------------------------------------------------- */

/* Median of `rounds` in a fresh sandboxed child, in ns per call. 0 when it did not finish. */
static double time_one(int i, int tool, int rounds) {
  static double *m;
  char so[PATH_LEN];
  if (!m) m = shared(sizeof *m);
  *m = 0, idea_so(so, i, tool);
  pid_t p = fork();
  if (p == 0) {
    static double t[256];
    alarm(5), munmap(lab, sizeof *lab), sandbox();
    cap_fn f = load_subject(so, warm->symbol);
    if (!f) _exit(1);
    warm->work(f), warm->work(f);
    double s = now_ms();
    for (int k = 0; k < 4; k++) warm->work(f);
    int n = (int)(0.15 / ((now_ms() - s) / 4 + 1e-6)) + 1; /* about 0.15 ms per round */
    for (int k = 0; k < rounds; k++) {
      s = now_ms();
      for (int q = 0; q < n; q++) warm->work(f);
      t[k] = (now_ms() - s) / n / warm->units * 1e6;
    }
    qsort(t, (size_t)rounds, sizeof *t, by_value), *m = t[rounds / 2];
    _exit(0);
  }
  waitpid(p, NULL, 0);
  return *m;
}

static int by_ns(const void *a, const void *b) { double x = ((const timing *)a)->ns, y = ((const timing *)b)->ns; return (x > y) - (x < y); }

/* Everyone runs once per round, so a slow moment of the machine hits all of them. */
static void time_fairly(timing *t, int n) {
  enum { ROUNDS = 9 };
  static double all[FINALISTS * TOOLS][ROUNDS];
  for (int k = 0; k < ROUNDS && !stop; k++)
    for (int i = 0; i < n; i++) all[i][k] = time_one(t[i].idea, t[i].tool, 9);
  for (int i = 0; i < n; i++) qsort(all[i], ROUNDS, sizeof(double), by_value), t[i].ns = all[i][ROUNDS / 2], t[i].low = all[i][1], t[i].high = all[i][ROUNDS - 2];
  qsort(t, (size_t)n, sizeof *t, by_ns);
}

/* -- What was learned ------------------------------------------------------------------------------- */

static int has(int i, int a, int v) { return ideas[i].ns > 0 && ideas[i].pick[0] >= 0 && ideas[i].pick[a] == v; }

static double mean_log(int a, int v, int b, int u, int *n) { /* a < 0: everything; b < 0: only the first */
  double s = 0;
  *n = 0;
  for (int i = 0; i < idea_count; i++)
    if (ideas[i].ns > 0 && ideas[i].pick[0] >= 0 && (a < 0 || has(i, a, v)) && (b < 0 || has(i, b, u))) s += log(ideas[i].ns), ++*n;
  return *n ? s / *n : 0;
}

typedef struct { int a, v, b, u; double x; } pair;
static int by_x(const void *p, const void *q) { double x = ((const pair *)p)->x, y = ((const pair *)q)->x; return (x > y) - (x < y); }

static void lessons(void) {
  static pair p[MAX_AXES * MAX_AXES * MAX_VALUES * MAX_VALUES / 2];
  int n, k = 0;
  double all = mean_log(-1, 0, -1, 0, &n);
  if (!axes || !n) return;
  printf("\ntechniques, each against the average idea (typical time, and the best idea that uses it)\n");
  for (int a = 0; a < axes; a++)
    for (int v = 0; v < values[a]; v++) {
      double best = 0, m = mean_log(a, v, -1, 0, &n);
      for (int i = 0; i < idea_count; i++) if (has(i, a, v) && (best == 0 || ideas[i].ns < best)) best = ideas[i].ns;
      if (n) printf("  %-5s %-9s %+5.0f%%   best %6.0f ns   %d ideas\n", v ? "" : axis[a], value[a][v], (exp(m - all) - 1) * 100, best, n);
      for (int b = a + 1; b < axes; b++)
        for (int u = 0; u < values[b]; u++) {
          int na, nb;
          double both = mean_log(a, v, b, u, &na), other = mean_log(b, u, -1, 0, &nb);
          if (n && na && nb) p[k++] = (pair){a, v, b, u, both - m - other + all};
        }
    }
  qsort(p, (size_t)k, sizeof *p, by_x);
  printf("\ntogether, beyond what each does alone\n");
  for (int i = 0; i < k; i++)
    if (i < 3 || i >= k - 3) printf("  %-8s with %-8s %+5.0f%% time\n", value[p[i].a][p[i].v], value[p[i].b][p[i].u], (exp(p[i].x) - 1) * 100);
}

/* -- The funnel ---------------------------------------------------------------------------------------- */

static int judge_ideas(const int *which, int n, int tool, int show) {
  int passed = 0, said = 0;
  begin();
  for (int i = 0; i < n; i++) add(which[i], tool);
  if (!finish_all()) return 0;
  for (int i = 0; i < n; i++) {
    const job *j = &lab->j[i];
    ideas[j->idea].alive = j->verdict == CAP_PASS, ideas[j->idea].used = j->used, passed += j->verdict == CAP_PASS;
    if (j->verdict != CAP_PASS && said++ < show) printf("  x %-40s %s\n", ideas[j->idea].id, j->why);
  }
  if (said > show && show) printf("  x and %d more\n", said - show);
  return passed;
}

/* Builds with the given compilers and keeps, per idea and compiler, only what the judge accepts. */
static int candidates(const int *which, int n, const int *with, int tools_n, timing *out) {
  int k = 0;
  begin();
  for (int i = 0; i < n; i++) for (int t = 0; t < tools_n; t++) add(which[i], with[t]);
  if (!finish_all()) return 0;
  for (int i = 0; i < n * tools_n; i++) {
    const job *j = &lab->j[i];
    if (j->verdict == CAP_PASS) out[k++] = (timing){j->idea, j->tool, 0, 0, 0};
    else printf("  x %s with %s: %s\n", ideas[j->idea].id, TOOL[j->tool], j->why);
  }
  return k;
}

static int lab_main(const char *from, int live, int judge_only, int prove) {
  static int all[MAX_IDEAS], pass[MAX_IDEAS];
  static timing t[MAX_IDEAS], f[FINALISTS * TOOLS];
  static const int REST[] = {CLANG3, GCC2, GCC3};
  char path[PATH_LEN], model[200], own[PATH_LEN];
  static char header[1 << 16];
  FILE *h = fopen(text(path, "%s/capsule.h", tmp), "w");
  if (!slurp(text(own, "%s/capsule.h", dir), header, sizeof header) || !h) { fprintf(stderr, "capc: no capsule.h\n"); return 2; }
  fputs(header, h), fclose(h);
  if (!(warm = load_judge())) { fprintf(stderr, "capc: the judge does not load\n"); return 2; }
  lab = shared(sizeof *lab), hidden = lab, hidden_size = sizeof *lab;
  sem_init(&lab->ready, 1, 0), sem_init(&lab->done, 1, 0);
  signal(SIGINT, on_stop), signal(SIGTERM, on_stop);
  read_space(from), read_files(from, all);
  if (!idea_count && !live) { fprintf(stderr, "capc: no ideas in %s\n", from); return 2; }
  for (int i = 0; i < idea_count; i++) all[i] = i;
  if (workers < 1) workers = (int)sysconf(_SC_NPROCESSORS_ONLN);
  if (workers > MAX_WORKERS) workers = MAX_WORKERS;
  fflush(stdout);
  for (int w = 0; w < workers; w++) hire(w);

  double start = now_ms(), s = start;
  int n = judge_ideas(all, idea_count, TCC, 12), vector = 0, k = 0;
  for (int i = 0; i < idea_count; i++) { vector += ideas[i].used == CLANG2; if (ideas[i].alive) pass[k++] = i; }
  if (stop) printf("stopped before every idea was judged: no result\n");
  else printf("1. right or wrong   %4d of %d ideas pass, %d needed Clang      %7.0f ms, %d workers", n, idea_count, vector, now_ms() - s, workers);
  if (lost && !stop) printf(", %d lost and replaced", lost);
  printf("\n");
  int code = n != idea_count;
  timing best = {0, 0, 0, 0, 0};
  if (n && !stop && !judge_only) {
    int slow = 0, m = 0;
    s = now_ms(), begin();
    for (int i = 0; i < k; i++) if (ideas[pass[i]].used == TCC) add(pass[i], CLANG2), slow++;
    if (slow) finish_all();
    for (int i = 0; i < slow; i++) if (lab->j[i].verdict != CAP_PASS) ideas[lab->j[i].idea].alive = 0, printf("  x %s with clang -O2: %s\n", ideas[lab->j[i].idea].id, lab->j[i].why);
    double built = now_ms();
    for (int i = 0; i < k && !stop; i++) if (ideas[pass[i]].alive && (ideas[pass[i]].ns = time_one(pass[i], CLANG2, 9)) > 0) t[m++] = (timing){pass[i], CLANG2, ideas[pass[i]].ns, 0, 0};
    qsort(t, (size_t)m, sizeof *t, by_ns);
    printf("2. short timing     %4d ideas with Clang                     %7.0f ms build, %.0f ms alone\n", m, built - s, now_ms() - built);
    int finalists[FINALISTS], c = 0;
    for (; c < m && c < FINALISTS; c++) finalists[c] = t[c].idea;
    s = now_ms();
    k = candidates(finalists, c, REST, 3, f);
    for (int i = 0; i < c; i++) f[k++] = (timing){finalists[i], CLANG2, 0, 0, 0};
    built = now_ms(), time_fairly(f, k);
    printf("3. finalists        %4d ideas, %d builds                       %7.0f ms build, %.0f ms alone\n", c, k, built - s, now_ms() - built);
    if (k && !stop) {
      best = f[0], cpu(model, sizeof model);
      for (int i = 0; i < k && i < 5; i++) printf("     %6.0f ns (%.0f to %.0f)  %-34s %s\n", f[i].ns, f[i].low, f[i].high, ideas[f[i].idea].id, TOOL[f[i].tool]);
      int tied = 0;
      for (int i = 1; i < k; i++) tied += f[i].low <= f[0].high;
      printf("     %d others overlap the first; the record of this CPU is %.0f ns\n", tied, record_of(model));
      s = now_ms();
      report *r = shared(sizeof *r);
      code = full(idea_src(path, f[0].idea), r, 0, prove);
      printf("4. the first one, under %-37s%7.0f ms\n", prove ? "every criterion" : "everything but the proof", now_ms() - s);
      int open = !prove;
      for (int i = 0; i < r->count; i++) open += r->r[i].verdict == CAP_UNRESOLVED;
      printf("     %s\n", code ? "NOT APPROVED: it fails a criterion" : open ? "NOT APPROVED YET: something was not judged" : "approved");
      if (!code && open) code = 2;
      for (int i = 0; i < r->count; i++) printf("     %s %-26s %s\n", r->r[i].verdict == CAP_PASS ? "+" : r->r[i].verdict == CAP_FAIL ? "x" : "?", r->r[i].id, r->r[i].why);
      lessons();
    }
  }
  printf("\n%s lab: %d ideas in %.1f s\n", name, idea_count, (now_ms() - start) / 1e3), fflush(stdout);

  static const int EVERY[] = {CLANG2, CLANG3, GCC2, GCC3};
  while (live && !stop) { /* a saved file enters a clean process; nothing restarts */
    usleep(10000), supervise();
    n = read_files(from, all);
    for (int i = 0; i < n && !stop; i++) {
      s = now_ms();
      if (!judge_ideas(&all[i], 1, TCC, 1)) { printf("    in %.0f ms\n", now_ms() - s), fflush(stdout); continue; }
      printf("  + %-40s right in %.0f ms\n", ideas[all[i]].id, now_ms() - s), fflush(stdout);
      if (judge_only) continue;
      k = candidates(&all[i], 1, EVERY, 4, f), time_fairly(f, k);
      if (!k || stop) continue;
      printf("    %.0f ns with %s, %s in %.0f ms\n", f[0].ns, TOOL[f[0].tool], best.ns <= 0 || f[0].high < best.low ? "the new first," : "not faster than the first,", now_ms() - s);
      if (best.ns <= 0 || f[0].high < best.low) best = f[0];
      fflush(stdout);
    }
  }
  for (int w = 0; w < workers; w++) kill(worker_pid[w], SIGKILL);
  while (wait(NULL) > 0) {}
  return stop ? 2 : code;
}
#endif
