/* Whole-program workloads run in fresh working directories. The trusted fixture
 * emits one argument per line. Setup and output validation are outside the
 * clock, but fork, exec, local I/O, descendants and exit are all timed. */
static int workload_id(char model[200]) {
  char script[PATH_LEN], log[PATH_LEN], hash[80];
  text(script, "%s/oracle/work.sh", dir);
  if (access(script, R_OK) || RUN(text(log, "%s/work-id", tmp), 5, "sha256sum", script)) return 0;
  slurp(log, hash, sizeof hash);
  if (strspn(hash, "0123456789abcdef") != 64 || strlen(model) > 116) return 0;
  snprintf(model + strlen(model), 200 - strlen(model), " / exec-v1 %.64s", hash);
  return 1;
}

static int program_series(const char *exe, int repeat, double *middle) {
  char script[PATH_LEN], path[PATH_LEN], log[PATH_LEN], lines[16384];
  char *args[130] = {(char *)exe};
  text(script, "%s/oracle/work.sh", dir);
  if (mkdir(text(path, "%s/work%d", tmp, repeat), 0700) || chdir(path)) return 0;
  if (RUN(text(log, "%s/prepare", path), 15, "bash", script, "prepare")) return 0;
  size_t n = slurp("argv", lines, sizeof lines);
  if (!n || n == sizeof lines - 1 || strlen(lines) != n || lines[n-1] != '\n') return 0;
  int count = 1;
  for (char *p = lines; *p;) {
    if (count >= 129) return 0;
    args[count++] = p;
    p = strchr(p, '\n');
    if (!p) return 0;
    *p++ = 0;
  }
  double rounds[41];
  for (int i = 0; i < 41; i++) {
    char cwd[PATH_LEN];
    if (mkdir(text(cwd, "%s/run-%d", path, i),0700) || chdir(cwd)) return 0;
    text(log, "%s/result", cwd);
    double start = now_ms();
    int rc = run(log, 5, args);
    rounds[i] = (now_ms() - start) * 1e6;
    if (rc || !(rounds[i] > 0) || chdir(path)) return 0;
  }
  if (RUN(text(log, "%s/validation", path), 10, "bash", script, "verify")) return 0;
  qsort(rounds, 41, sizeof *rounds, by_value);
  *middle = rounds[20];
  return 1;
}
static void measure_program(const char *exe, double out[2]) {
  double *runs = shared(3 * sizeof *runs);
  out[0] = out[1] = 0;
  for (int i = 0; i < 3; i++) {
    pid_t pid = fork();
    if (!pid) {
      alarm(60);
      _exit(!program_series(exe, i, runs + i));
    }
    int status;
    if (pid < 0 || waitpid(pid, &status, 0) != pid || status) goto done;
  }
  qsort(runs, 3, sizeof *runs, by_value);
  out[0] = runs[1];
done:
  munmap(runs, 3 * sizeof *runs);
}
