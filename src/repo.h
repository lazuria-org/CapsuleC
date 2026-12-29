/* Judges a repository made of capsules. Each rule answers to something that made an earlier project hard to change:
 * scenarios written as programs, copies that differ in names, files nobody uses, names that say nothing, pages that
 * point to what is gone, and rules changed together with the code they judge. No rule is a number of lines.
 * Included by capc.c. */
enum { MAX_FILES = 8192, MAX_CAPSULES = 512 };
typedef struct { char at[200], name[64]; int alone, program; } member; /* `at` is relative to the root */

static member members[MAX_CAPSULES];
static int member_count, faults;
static char (*files)[240];
static int file_count;
static char root[256];

static void fault(const char *rule, const char *fmt, ...) {
  va_list a;
  va_start(a, fmt);
  printf("  x %-20s ", rule), vprintf(fmt, a), puts(""), faults++;
  va_end(a);
}

static int exists(const char *at, const char *file) {
  char path[PATH_LEN];
  return !access(text(path, "%s/%s/%s", root, at, file), R_OK);
}

/* The capsule a file belongs to: the deepest folder above it that has a capsule.h. */
static member *owner(const char *path) {
  member *best = NULL;
  for (int i = 0; i < member_count; i++) {
    const size_t n = strlen(members[i].at);
    if (!strncmp(path, members[i].at, n) && path[n] == '/' && (!best || n > strlen(best->at))) best = &members[i];
  }
  return best;
}

static int one_of(const char *word, const char *const *list) {
  for (; *list; list++) if (!strcmp(word, *list)) return 1;
  return 0;
}

/* A single shell entry point may share a judged program's name. Skill prose lives in a
 * named directory. Neither role admits loose C, scripts in the skills tree or fixture code. */
static int guide_file(const char *path) {
  if (!strncmp(path, "skills/", 7)) {
    const char *s = path + 7;
    const size_t n = strspn(s, "abcdefghijklmnopqrstuvwxyz0123456789-");
    return n && n < 64 && !strcmp(s + n, "/SKILL.md");
  }
  if (strchr(path, '/') || strchr(path, '.')) return 0;
  for (int i = 0; i < member_count; i++) {
    if (members[i].program && !strcmp(path, members[i].name)) {
      char file[PATH_LEN], first[16];
      return slurp(text(file, "%s/%s", root, path), first, sizeof first) && !strncmp(first, "#!/bin/sh\n", 10);
    }
  }
  return 0;
}

/* Every file has a role. There is no place for loose code, so a scenario can only be data. */
static void known_files(void) {
  static const char *const ROOT[] = {"targets.tsv", "README.md", "DESIGN.md", "AGENTS.md", "CLAUDE.md", "LICENSE", ".gitignore", ".gitattributes", "capc", ".githooks/commit-msg", NULL};
  static const char *const PART[] = {"capsule.h", "platform.h", "judge.c", "judge.sh", "cases.bin", "echo.bin", "budget.tsv", "decisions.tsv", "system.tsv", "task.tsv", "prove.c", NULL};
  for (int i = 0; i < file_count; i++) {
    const char *f = files[i], *end = strrchr(f, '.');
    const member *m = owner(f);
    if (!m) {
      if (!one_of(f, ROOT) && !guide_file(f) && !(!strncmp(f, "docs/", 5) && end && !strcmp(end, ".md"))) fault("repo/known-files", "%s has no role: code belongs to a capsule, situations to cases.bin or echo.bin", f);
      continue;
    }
    const char *part = f + strlen(m->at) + 1;
    char own[80];
    snprintf(own, sizeof own, "%s.c", m->name);
    if (!strcmp(part, own) || one_of(part, PART) || !strncmp(part, "oracle/", 7) || !strncmp(part, "lab/", 4) || (!strncmp(part, "broken/", 7) && end && !strcmp(end, ".c"))) continue;
    fault("repo/known-files", "%s has no role in the capsule %s", f, m->name);
  }
}

/* A name says what the thing does. Numbers and fillers say when it was made, or that nobody knew. */
static void names(void) {
  static const char *const FILLER[] = {"util", "utils", "misc", "helper", "helpers", "common", "shared", "stuff", "tail", "part", "extra", "new", "old", "tmp", "temp", "manager", "lib", "core", NULL};
  for (int i = 0; i < member_count; i++) {
    char word[64];
    int letters = 0;
    for (const char *c = members[i].name; ; ) {
      const size_t n = strcspn(c, "_-");
      snprintf(word, sizeof word, "%.*s", (int)n, c);
      word[strcspn(word, "0123456789")] = 0; /* part2 is a part too */
      if (strlen(word) > 1) letters = 1;
      if (one_of(word, FILLER)) fault("repo/names", "%s: `%s` does not say what it does", members[i].at, word);
      if (!c[n]) break;
      c += n + 1;
    }
    if (!letters) fault("repo/names", "%s: a number is not a name", members[i].at);
  }
}

static void at_member(const member *m) { /* the globals that describe one capsule */
  text(dir + 0, "%s/%s", root, m->at), snprintf(name, sizeof name, "%s", m->name), use_count = 0, read_uses(dir);
}

static int names_word(const char *s, const char *w) {
  const size_t n = strlen(w);
  for (const char *p = s; (p = strstr(p, w)); p += n)
    if (!(p > s && (isalnum((unsigned char)p[-1]) || p[-1] == '_')) && !isalnum((unsigned char)p[n]) && p[n] != '_') return 1;
  return 0;
}

/* Capsules use each other in one direction, what is inside a capsule is private to it, and everything has a user. */
static void structure(void) {
  static char body[1 << 18];
  static char on[MAX_CAPSULES][MAX_CAPSULES];
  char path[PATH_LEN], memory[200];
  memset(on, 0, sizeof on);
  for (int i = 0; i < member_count; i++) {
    at_member(&members[i]);
    for (int k = 0; k < use_count; k++)
      for (int q = 0; q < member_count; q++) {
        if (strcmp(uses[k] + strlen(root) + 1, members[q].at)) continue;
        on[i][q] = 1;
        const char *cut = strrchr(members[q].at, '/');
        char inside[200];
        snprintf(inside, sizeof inside, "%.*s", (int)(cut - members[q].at), members[q].at);
        const member *home = exists(inside, "capsule.h") ? owner(members[q].at) : NULL;
        if (home && strncmp(members[i].at, home->at, strlen(home->at))) fault("repo/private", "%s uses %s, which is a private part of %s", members[i].name, members[q].at, home->name);
      }
  }
  for (int i = 0; i < member_count; i++) for (int q = i + 1; q < member_count; q++) if (on[i][q] && on[q][i]) fault("repo/one-direction", "%s and %s depend on each other", members[i].name, members[q].name);
  for (int i = 0; i < member_count; i++) {
    if (!members[i].alone) fault("repo/judged", "%s has no judge.c or judge.sh", members[i].at);
    if (members[i].program) continue;
    if (!slurp(text(path, "%s/%s/%s.c", root, members[i].at, members[i].name), code, sizeof code)) { fault("repo/judged", "%s has no %s.c", members[i].at, members[i].name); continue; }
    read_code(memory, sizeof memory);
    static fn mine[MAX_FNS];
    const int n = fn_count;
    memcpy(mine, fns, sizeof mine);
    for (int k = 0; k < n; k++) {
      if (!mine[k].exported) continue;
      int used = 0;
      for (int q = 0; q < member_count && !used; q++) {
        if (q == i || !on[q][i]) continue;
        for (int part = 0; part < 2 && !used; part++) used = slurp(part ? text(path, "%s/%s/capsule.h", root, members[q].at) : text(path, "%s/%s/%s.c", root, members[q].at, members[q].name), body, sizeof body) && names_word(body, mine[k].name);
      }
      if (!used) fault("repo/used", "nothing uses `%s` of %s", mine[k].name, members[i].name);
    }
  }
}

/* Two functions that differ only in the names they use are one function. */
static void copies(void) {
  typedef struct { uint64_t h; char fn[64]; int file, line; } print_;
  static print_ seen[20000];
  int n = 0;
  char path[PATH_LEN], memory[200];
  for (int i = 0; i < file_count; i++) {
    const char *end = strrchr(files[i], '.');
    if (!end || (strcmp(end, ".c") && strcmp(end, ".h")) || strstr(files[i], "/broken/") || strstr(files[i], "/lab/")) continue;
    if (!slurp(text(path, "%s/%s", root, files[i]), code, sizeof code)) continue;
    read_code(memory, sizeof memory);
    for (int f = 0; f < fn_count && n < 20000; f++) {
      static char known[400][64];
      static char form[1 << 16];
      int names_ = 0, statements = 0;
      size_t at = 0;
      for (int k = fns[f].from; k < fns[f].to && at < sizeof form - 80;) {
        if (isspace((unsigned char)bare[k])) { k++; continue; }
        if (isalpha((unsigned char)bare[k]) || bare[k] == '_') {
          char w[64];
          int e = k, id = 0;
          while (isalnum((unsigned char)bare[e]) || bare[e] == '_') e++;
          snprintf(w, sizeof w, "%.*s", e - k, bare + k), k = e;
          while (id < names_ && strcmp(known[id], w)) id++;
          if (id == names_ && names_ < 400) snprintf(known[names_++], 64, "%s", w);
          at += (size_t)snprintf(form + at, 16, "n%d ", id);
          continue;
        }
        statements += bare[k] == ';', form[at++] = bare[k++];
      }
      if (statements < 3 && !fns[f].decisions) continue; /* one line of glue may look like another */
      print_ p = {.h = hash(form, at), .file = i, .line = fns[f].line};
      snprintf(p.fn, sizeof p.fn, "%s", fns[f].name);
      for (int k = 0; k < n; k++) if (seen[k].h == p.h) { fault("repo/no-copies", "`%s` (%s:%d) is `%s` (%s:%d) with other names", p.fn, files[i], p.line, seen[k].fn, files[seen[k].file], seen[k].line); break; }
      seen[n++] = p;
    }
  }
}

/* A page may only point to what exists. */
static void pages(void) {
  static char body[1 << 20];
  char path[PATH_LEN], to[200];
  for (int i = 0; i < file_count; i++) {
    const char *end = strrchr(files[i], '.');
    if (!end || strcmp(end, ".md") || !slurp(text(path, "%s/%s", root, files[i]), body, sizeof body)) continue;
    const char *slash = strrchr(files[i], '/');
    for (const char *p = body; *p; p++) {
      const int link = p[0] == ']' && p[1] == '(', name_ = !strncmp(p, "capsules/", 9) || !strncmp(p, "docs/", 5);
      if ((!link && !name_) || (name_ && p > body && (isalnum((unsigned char)p[-1]) || strchr("/(-", p[-1])))) continue;
      const char *from = link ? p + 2 : p;
      const size_t n = strcspn(from, link ? ")#" : " `\n),;:*|");
      snprintf(to, sizeof to, "%.*s", (int)n, from);
      while (*to && strchr("./", to[strlen(to) - 1])) to[strlen(to) - 1] = 0;
      if (!*to || strstr(to, "://") || strchr(to, '*')) continue;
      if (link && slash) text(path, "%s/%.*s/%s", root, (int)(slash - files[i]), files[i], to); else text(path, "%s/%s", root, to);
      if (access(path, F_OK)) fault("repo/pages", "%s points to %s, which does not exist", files[i], to);
    }
  }
}

/* In a commit, what judges a capsule changes apart from what is judged, and says why. */
static void rules_apart(const char *message) {
  static char said[1 << 16], list[1 << 18];
  char log[PATH_LEN], spec[PATH_LEN];
  int why = 0, needed = 0;
  slurp(message, said, sizeof said);
  for (const char *l = said; l; l = strchr(l, '\n') ? strchr(l, '\n') + 1 : NULL) if (!strncmp(l, "Judge: ", 7) && strcspn(l + 7, "\n") >= 20) why = 1;
  if (RUN(text(log, "%s/staged", tmp), 20, "git", "-C", root, "diff", "--cached", "--name-only")) { fault("repo/rules-apart", "git does not answer"); return; }
  slurp(log, list, sizeof list);
  const int receipt_change = !strncmp(list, "targets.tsv\n", 12) || strstr(list, "\ntargets.tsv\n");
  needed |= receipt_change;
  for (int i = 0; i < member_count; i++) {
    const size_t n = strlen(members[i].at);
    int judged = 0, judges = receipt_change, contract = 0;
    snprintf(spec, sizeof spec, "HEAD:%s/capsule.h", members[i].at);
    if (RUN(text(log, "%s/known", tmp), 10, "git", "-C", root, "cat-file", "-e", spec)) continue; /* a new capsule */
    char *copy = strdup(list);
    for (char *f = strtok(copy, "\n"); f; f = strtok(NULL, "\n")) {
      if (owner(f) != &members[i]) continue;
      const char *part = f + n + 1;
      if (!strcmp(part, "capsule.h")) contract = 1;
      else if (!strcmp(part, "platform.h") || !strncmp(part, members[i].name, strlen(members[i].name)) || !strncmp(part, "lab/", 4)) judged = 1;
      else if (strcmp(part, "budget.tsv")) judges = 1;
      else { /* a record that got worse is a change of rule */
        static char before[1 << 14];
        char key[40];
        double was;
        snprintf(spec, sizeof spec, "HEAD:%s", f);
        if (RUN(text(log, "%s/before", tmp), 10, "git", "-C", root, "show", spec)) continue;
        slurp(log, before, sizeof before), at_member(&members[i]);
        for (const char *l = before; l && *l; l = strchr(l, '\n') ? strchr(l, '\n') + 1 : NULL)
          if (sscanf(l, "%39s %lf", key, &was) == 2 && strcmp(key, "ns") && (budget(key) < 0 || budget(key) > was)) judges = 1;
      }
    }
    free(copy);
    needed |= judges | contract;
    if (judged && judges && !contract) fault("repo/rules-apart", "%s and what judges it change in the same commit: first the code, under the old judge, then the judge", members[i].name);
  }
  if (needed && !why) fault("repo/rules-apart", "a judge or a contract changes: the message needs a line `Judge: why`");
}

/* Runs one command on one capsule, or takes its answer from the book, where it is kept by the content of everything it
 * read: the runner, the compilers, the capsule and what it is built on. A failure is never kept. */
/* What is missing in a folder stays missing until the folder changes. Anything else without an answer is tried again. */
static int lasting(const char *command, const char *said) {
  static const char *const MISSING[] = {"no prove.c", "missing native evidence", "no current link evidence", "stale or malformed receipts", "no record in budget.tsv"};
  if (!strcmp(command, "mutate")) return strstr(said, "mutation: ") != NULL;
  for (const char *l = said; l && *l; l = strchr(l, '\n'), l += l != NULL) {
    if (strncmp(l, "  ? ", 4)) continue;
    const char *const end = strchr(l, '\n');
    int known = 0;
    for (size_t i = 0; i < sizeof MISSING / sizeof *MISSING; i++) {
      const char *const at = strstr(l, MISSING[i]);
      known |= at && (!end || at < end);
    }
    if (!known) return 0;
  }
  return !strcmp(command, "check");
}

static int lane(const member *m, const char *command, const char *key, FILE *to) {
  static char said[1 << 16];
  char book[PATH_LEN], part[PATH_LEN], log[PATH_LEN], where[PATH_LEN];
  text(book, "%s/.cache/capsule-c/answers", getenv("HOME")), mkdir(book, 0700), text(book, "%s/.cache/capsule-c/answers/%s-%s", getenv("HOME"), key, command);
  char open_book[PATH_LEN + 8];
  text(open_book, "%s-open", book);
  int code = 0;
  const int fresh = !strcmp(command, "time");
  if (!fresh && slurp(open_book, said, sizeof said)) code = 2;
  else if (fresh || !slurp(book, said, sizeof said)) {
    text(log, "%s/%s", tmp, command), text(where, "%s/%s", root, m->at);
    code = RUN(log, 600, "/proc/self/exe", (char *)command, where, "--untimed");
    slurp(log, said, sizeof said);
    const int open = code == 2 && lasting(command, said);
    if (!fresh && (!code || open) && *said) {
      FILE *f = fopen(text(part, "%s.%d", book, (int)getpid()), "w");
      if (f) {
        int written = fputs(said, f) >= 0;
        if (fclose(f) || !written || rename(part, open ? open_book : book)) unlink(part);
      }
    }
  }
  int undecided = 0, pending = 0;
  if (code == 2 && !strcmp(command, "mutate") && strstr(said, "mutation: ")) {
    fprintf(to, "  ? resistance/mutation\n"); /* completed without a record to compare against */
    undecided = 1;
  }
  for (char *l = strtok(said, "\n"); l; l = strtok(NULL, "\n")) {
    char id[40];
    if (!strncmp(l, "  ? ", 4) && strcmp(command, "mutate") && sscanf(l + 4, "%39s", id) == 1) {
      fprintf(to, "  ? %s\n", id);
      undecided = 1;
      if (!strcmp(id, "echo/answers")) pending = 1;
    }
    if (!strncmp(l, "  x ", 4) || (code == 1 && !strcmp(command, "mutate"))) fprintf(to, "%.300s\n", l);
  }
  /* A pending oracle must block the repository too. A process that never reported
   * a verdict cannot be treated like a known platform limitation. */
  if (pending) fprintf(to, "  x echo/answers needs confirmed evidence\n");
  if (code == 2 && undecided) return pending;
  if (code && code != 1) fprintf(to, "  x %s did not finish (code %d)\n", command, code);
  return pending || code != 0;
}

static int lanes(int *incomplete) {
  int failed = 0;
  char list[PATH_LEN], key[MAX_CAPSULES][80];
  char source[65], receipts[65];
  int cohort = target_keys(root, source, receipts);
  if (cohort < 0) { fault("repo/receipts", "cannot fingerprint the target suite"); return 1; }
  char *judged = shared(MAX_CAPSULES), self_[PATH_LEN];
  const ssize_t size = readlink("/proc/self/exe", self_, sizeof self_ - 1);
  self_[size > 0 ? size : 0] = 0;
  for (int i = 0; i < member_count; i++) {
    char command[PATH_LEN * 4];
    at_member(&members[i]), read_uses_of(dir, "judge.c");
    int n = snprintf(command, sizeof command, "set -e; { cat '%s' \"$1\"/include/capsule_c/*.h \"$1\"/src/*; clang --version; gcc --version; cat '%s'/usr/bin/tcc; find '%s'", self_, tools, dir);
    for (int k = 0; k < use_count; k++) n += snprintf(command + n, sizeof command - (size_t)n, " '%s'", uses[k]);
    snprintf(command + n, sizeof command - (size_t)n, " -type f | LC_ALL=C sort | xargs -d '\\n' cat; } | sha256sum");
    const int bad = RUN(text(list, "%s/key", tmp), 30, "sh", "-c", command, "sh", (char *)harness);
    slurp(list, key[i], sizeof key[i]);
    if (bad || strspn(key[i], "0123456789abcdef") != 64) { fault("repo/receipts", "%s: cannot tell what its answers depend on: %s", members[i].at, key[i]); return 1; }
    key[i][64] = 0;
  }
  char base[128];
  snprintf(base, sizeof base, "%s", tmp);
  for (int i = 0, busy = 0; i < member_count; i++) {
    if (!members[i].alone) continue;
    if (busy++ >= 3) wait(NULL);
    if (fork()) continue;
    char said[PATH_LEN];
    snprintf(tmp, sizeof tmp, "%.90s/r%d", base, i), mkdir(tmp, 0700);
    FILE *to = fopen(text(said, "%s/said%d", base, i), "w");
    if (!to) _exit(1);
    judged[i] = 1;
    static const char *const LANE[] = {"check", "shape", "mutate", "calibrate"};
    char check_id[220];
    if (cohort) snprintf(check_id, sizeof check_id, "%s-%s-%s", key[i], source, receipts);
    for (int k = 0; k < 4; k++) if (k < 3 || exists(members[i].at, "broken"))
      judged[i] = (char)(judged[i] & !lane(&members[i], LANE[k], !k && cohort ? check_id : key[i], to));
    fclose(to), clean(), _exit(0);
  }
  while (wait(NULL) > 0) {}
  for (int i = 0; i < member_count; i++) {
    static char said[1 << 16];
    char path[PATH_LEN];
    if (!members[i].alone) continue;
    FILE *to = fopen(text(path, "%s/said%d", base, i), "a");
    if (!to || lane(&members[i], "time", key[i], to)) judged[i] = 0; /* alone, after the rest */
    if (to) fclose(to);
    slurp(path, said, sizeof said);
    printf("%s %s\n", !judged[i] ? "x" : strstr(said, "  ? ") ? "?" : "+", members[i].at);
    failed += !judged[i];
    char open[600] = "";
    for (char *w = strtok(said, "\n"); w; w = strtok(NULL, "\n")) if (!strncmp(w, "  ? ", 4)) snprintf(open + strlen(open), sizeof open - strlen(open), "%s%s", *open ? ", " : "", w + 4); else puts(w);
    if (*open) (*incomplete)++, printf("  ? not judged: %s\n", open);
  }
  return failed;
}

static int by_path(const void *a, const void *b) { return strcmp(((const member *)a)->at, ((const member *)b)->at); }

static int repo(const char *message, const char *option) {
  char log[PATH_LEN], l[240];
  double t = now_ms();
  snprintf(root, sizeof root, "%s", dir), files = shared(MAX_FILES * sizeof *files);
  if (RUN(text(log, "%s/files", tmp), 30, "git", "-C", root, "ls-files", "-co", "--exclude-standard")) { fprintf(stderr, "capc: %s is not a git repository\n", root); return 2; }
  FILE *f = fopen(log, "r");
  while (f && fgets(l, sizeof l, f) && file_count < MAX_FILES) {
    l[strcspn(l, "\n")] = 0;
    if (!exists(".", l)) continue; /* deleted, and not committed yet */
    snprintf(files[file_count++], sizeof *files, "%s", l);
    char *cut = strstr(l, "/capsule.h");
    if (!cut || cut[10] || member_count == MAX_CAPSULES) continue;
    *cut = 0;
    member *m = &members[member_count++];
    snprintf(m->at, sizeof m->at, "%.199s", l), snprintf(m->name, sizeof m->name, "%.63s", strrchr(l, '/') ? strrchr(l, '/') + 1 : l);
    m->program = exists(l, "judge.sh"), m->alone = m->program || exists(l, "judge.c");
  }
  if (f) fclose(f);
  qsort(members, (size_t)member_count, sizeof *members, by_path);
  if (!strcmp(option, "--self")) {
    for (int i = 0; i < file_count; i++) {
      const char *file = files[i], *ext = strrchr(file, '.');
      if (!ext || (strcmp(ext, ".c") && strcmp(ext, ".h"))) continue;
      if (strncmp(file, "src/", 4) && strncmp(file, "include/capsule_c/", 18) && strncmp(file, "tests/", 6) &&
          strncmp(file, "capsules/", 9) && strncmp(file, "examples/", 9)) fault("repo/known-files", "%s is loose code", file);
    }
    copies(), pages();
    printf("self: %d files, %d violations\n", file_count, faults);
    return faults != 0;
  }
  known_files(), names(), structure(), copies(), pages();
  if (message) rules_apart(message);
  int incomplete = 0;
  const int rules = faults, failed = lanes(&incomplete);
  printf("repository: %d capsules, %d fail, %d rules broken, in %.1f s\n", member_count, failed, rules, (now_ms() - t) / 1e3);
  if (failed || rules) return 1;
  if (!strcmp(option, "--release") && (incomplete || !member_count)) {
    printf("? release needs evidence for every criterion\n");
    return 2;
  }
  return 0;
}
