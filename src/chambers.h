/* Each search owns its graph copy. Workers share only validated oracle receipts. */
#include <poll.h>
static void finish_host(void) {
  if (!vm)
    return;
  end(feed);
  end(replies);
  int st;
  check(waitpid(vm, &st, 0) == vm && WIFEXITED(st) && !WEXITSTATUS(st), "oracle failed");
}
static void child_guard(pid_t parent) {
  if (prctl(PR_SET_PDEATHSIG, SIGTERM) || getppid() != parent)
    _exit(2);
}
static int command(char **args) {
  pid_t parent = getpid(), child = fork();
  if (child < 0)
    return 2;
  if (!child) {
    child_guard(parent);
    execvp(args[0], args);
    _exit(2);
  }
  int status;
  return waitpid(child, &status, 0) == child && WIFEXITED(status) ? WEXITSTATUS(status) : 2;
}
static int experiment(char *capc, char *dir, char *out, int i, char *seconds) {
  char lane[PATH_MAX], unit[PATH_MAX], log[PATH_MAX], seed[16];
  char *name = strrchr(dir, '/');
  check(name && name != dir && *++name, "bad capsule path");
  char *parent = strndup(dir, name - dir - 1);
  check(parent != NULL, "allocation failed");
  check(snprintf(lane, sizeof lane, "%s/lane-%d", out, i + 1) < PATH_MAX &&
            snprintf(unit, sizeof unit, "%s/%s", lane, name) < PATH_MAX &&
            snprintf(log, sizeof log, "%s/search-%d.log", out, i + 1) < PATH_MAX,
        "path too long");
  snprintf(seed, sizeof seed, "%d", i + 1);
  check(freopen(log, "wx", stdout) && dup2(1, 2) >= 0, "cannot open search report");
  check(!command((char *[]){"cp", "-R", "--", parent, lane, NULL}), "copy failed");
  free(parent);
  int rc = command((char *[]){capc, "echo", unit, "--queued", "--seconds", seconds, "--seed", seed, NULL});
  if (rc)
    return rc;
  return command((char *[]){capc, "echo", unit, "--audit", NULL});
}
static int chambers(char *capsule, char *out, char *jobs, char *seconds) {
  char unit[PATH_MAX], dest[PATH_MAX], capc[PATH_MAX], file[PATH_MAX];
  char *home = getenv("CAPC_HOME");
  check(home && snprintf(capc, sizeof capc, "%s/capc", home) < PATH_MAX, "missing Capsule C");
  check(strlen(jobs) == 1 && *jobs >= '1' && *jobs <= '8' && *seconds &&
            strspn(seconds, "0123456789") == strlen(seconds) && strlen(seconds) <= 5 && atoi(seconds) > 0 &&
            atoi(seconds) <= 86400,
        "choose 1..8 jobs and 1..86400 seconds");
  int n = *jobs - '0';
  check(realpath(capsule, unit) && snprintf(file, sizeof file, "%s/capsule.h", unit) < PATH_MAX &&
            !access(file, R_OK),
        "missing capsule");
  check(!mkdir(out, 0700) && realpath(out, dest), "use a fresh output directory");
  const char *slash = strrchr(unit, '/');
  size_t prefix = slash ? (size_t)(slash - unit) : 0;
  check(prefix > 0 && (strncmp(unit, dest, prefix) || dest[prefix] != '/'), "keep output outside source graph");
  int stop[2];
  check(!pipe2(stop, O_CLOEXEC), "cannot coordinate workers");
  pid_t workers[8], searches[8], parent = getpid();
  for (int i = 0; i < n; i++) {
    workers[i] = fork();
    check(workers[i] >= 0, "cannot start oracle worker");
    if (!workers[i]) {
      child_guard(parent);
      close(stop[1]);
      struct pollfd control = {stop[0], POLLIN, 0};
      int total = 0;
      for (;;) {
        int done = process();
        total += done;
        int rc = poll(&control, 1, done ? 0 : 30);
        check(rc >= 0, "worker polling failed");
        if (rc)
          break;
      }
      finish_host();
      printf("worker %d: %d new answers\n", i + 1, total);
      fflush(stdout);
      _exit(0);
    }
  }
  close(stop[0]);
  for (int i = 0; i < n; i++) {
    searches[i] = fork();
    check(searches[i] >= 0, "cannot start search");
    if (!searches[i]) {
      child_guard(parent);
      close(stop[1]);
      _exit(experiment(capc, unit, dest, i, seconds));
    }
  }
  int result = 0;
  for (int i = 0; i < n; i++) {
    int st;
    int code = waitpid(searches[i], &st, 0) == searches[i] && WIFEXITED(st) ? WEXITSTATUS(st) : 2;
    printf("lane %d status=%d\n", i + 1, code);
    if (code == 1 || (code && !result))
      result = code;
  }
  close(stop[1]);
  for (int i = 0; i < n; i++) {
    int st;
    if (waitpid(workers[i], &st, 0) != workers[i] || !WIFEXITED(st) || WEXITSTATUS(st))
      if (!result)
        result = 2;
  }
  return result;
}
