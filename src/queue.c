/* Linux local oracle queue. Lease one pending inode at a time, validate an entire
 * batch before publishing any answers. No authority to accept game evidence. */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
/* OpenSSL's stable one-shot digest ABI. Only libcrypto.so.3 is required. */
extern unsigned char *SHA256(const unsigned char *, size_t, unsigned char *);
enum { BATCH = 256, QUESTION_LIMIT = 65536, MAX_RESULT = 1048576 };
typedef struct {
  char text[65];
} key;
typedef struct {
  uint32_t n;
  unsigned char *p;
} bytes;
typedef struct {
  int fd;
  key id;
  bytes question, answer;
} job;
static const char *root, *space, *adapter, *classpath, *java, *scratch;
static char identity[4096], who[4200];
static pid_t vm;
static FILE *feed, *replies;
static void check(int ok, const char *reason) {
  if (!ok) {
    fprintf(stderr, "queue: %s\n", reason);
    exit(2);
  }
}
static void *allocate(size_t size) {
  void *p = malloc(size ? size : 1);
  check(p != NULL, "out of memory");
  return p;
}
static key digest(bytes b) {
  unsigned char sha[32];
  key out;
  check(SHA256(b.p, b.n, sha) != NULL, "digest failed");
  for (int i = 0; i < 32; i++)
    snprintf(out.text + i * 2, 3, "%02x", sha[i]);
  return out;
}
static int valid(const char *k) { return strlen(k) == 64 && strspn(k, "0123456789abcdef") == 64; }
static void file_at(char *buf, const char *dir, const char *name) {
  int n = snprintf(buf, PATH_MAX, "%s/%s/%s", root, dir, name);
  check(n > 0 && n < PATH_MAX, "path too long");
}
static void put(FILE *out, const void *p, size_t n) { check(fwrite(p, 1, n, out) == n, "write failed"); }
static void end(FILE *out) { check(!ferror(out) && !fclose(out), "I/O error"); }
static void write_frame(FILE *out, bytes b) {
  unsigned char h[4] = {b.n, b.n >> 8, b.n >> 16, b.n >> 24};
  put(out, h, 4);
  put(out, b.p, b.n);
}
static bytes frame(FILE *f, unsigned limit) {
  unsigned char h[4];
  check(fread(h, 1, 4, f) == 4, "truncated frame");
  uint32_t n = h[0] | (unsigned)h[1] << 8 | (unsigned)h[2] << 16 | (unsigned)h[3] << 24;
  check(n <= limit, "oversized frame");
  bytes b = {n, allocate(n)};
  check(fread(b.p, 1, n, f) == n, "truncated data");
  return b;
}
static void receipt(char *out, key k, bytes answer) {
  /* The v1 file format ends in a Java writeUTF record of 192 ASCII bytes. */
  out[0] = 0;
  out[1] = (char)192;
  memcpy(out + 2, space, 64);
  memcpy(out + 66, k.text, 64);
  memcpy(out + 130, digest(answer).text, 64);
}
static bytes lookup(key id) {
  char file[PATH_MAX];
  file_at(file, "results", id.text);
  FILE *in = fopen(file, "rb");
  if (!in && errno == ENOENT)
    return (bytes){0, NULL};
  check(in != NULL, "cannot read receipt");
  bytes b = frame(in, MAX_RESULT);
  char expected[194], actual[194];
  receipt(expected, id, b);
  check(b.n && fread(actual, 1, sizeof actual, in) == sizeof actual && !memcmp(actual, expected, sizeof actual) &&
            getc(in) == EOF,
        "damaged receipt");
  end(in);
  return b;
}
static void publish(const char *file, bytes b, const key *id) {
  char tmp[PATH_MAX];
  file_at(tmp, ".", ".writing-XXXXXXXX");
  int fd = mkstemp(tmp);
  check(fd >= 0, "cannot create staging file");
  FILE *out = fdopen(fd, "wb");
  check(out != NULL, "cannot open staging file");
  if (id) {
    char trailer[194];
    receipt(trailer, *id, b);
    write_frame(out, b);
    put(out, trailer, sizeof trailer);
  } else
    put(out, b.p, b.n);
  end(out);
  if (rename(tmp, file)) {
    unlink(tmp);
    check(0, "publish failed");
  }
}
static void pending(char *file, int level, key k) {
  char name[66];
  name[0] = '0' + level;
  memcpy(name + 1, k.text, 65);
  file_at(file, "pending", name);
}
static int lock_submissions(void) {
  char file[PATH_MAX];
  file_at(file, ".", "submit.lock");
  int fd = open(file, O_CREAT | O_RDWR | O_CLOEXEC, 0600);
  check(fd >= 0 && !flock(fd, LOCK_EX), "submit lock failed");
  return fd;
}
static key submit(bytes b, int priority) {
  check(b.n <= QUESTION_LIMIT, "moment too large");
  key k = digest(b);
  int lock = lock_submissions();
  bytes answer = lookup(k);
  if (!answer.p) {
    char file[PATH_MAX], other[PATH_MAX];
    pending(file, priority, k);
    int found = 0;
    for (int i = 0; i < 3; i++) {
      pending(other, i, k);
      if (!access(other, F_OK)) {
        if (i > priority)
          check(!rename(other, file), "promotion failed");
        found = 1;
        break;
      }
    }
    if (!found)
      publish(file, b, NULL);
  }
  free(answer.p);
  close(lock);
  return k;
}
static void start(void) {
  int queries[2], acks[2];
  check(!pipe2(queries, O_CLOEXEC) && !pipe2(acks, O_CLOEXEC), "cannot open pipes");
  pid_t parent = getpid();
  vm = fork();
  check(vm >= 0, "cannot start oracle");
  if (!vm) {
    if (prctl(PR_SET_PDEATHSIG, SIGKILL) || getppid() != parent || dup2(queries[0], 0) < 0 || dup2(acks[1], 1) < 0)
      _exit(2);
    char temp[PATH_MAX + 32];
    if (snprintf(temp, sizeof temp, "-Djava.io.tmpdir=%s", scratch) >= (int)sizeof temp)
      _exit(2);
    execl(java, java, "-Xmx256m", temp, "-cp", classpath, "OracleHost", adapter, identity, (char *)NULL);
    _exit(2);
  }
  close(queries[0]);
  close(acks[1]);
  feed = fdopen(queries[1], "w");
  replies = fdopen(acks[0], "r");
  check(feed && replies, "cannot open pipes");
}
static int select_job(const struct dirent *e) {
  return e->d_name[0] >= '0' && e->d_name[0] <= '2' && valid(e->d_name + 1);
}
static int by_name(const struct dirent **a, const struct dirent **b) { return strcmp((*a)->d_name, (*b)->d_name); }
static int process(void) {
  char dir[PATH_MAX], file[PATH_MAX];
  file_at(dir, ".", "pending");
  struct dirent **entries = NULL;
  int count = scandir(dir, &entries, select_job, by_name);
  check(count >= 0, "cannot scan pending jobs");
  job jobs[BATCH];
  int n = 0;
  for (int i = 0; i < count; i++) {
    struct dirent *e = entries[i];
    char name[66];
    memcpy(name, e->d_name, 66);
    free(e);
    if (n == BATCH)
      continue;
    file_at(file, "pending", name);
    int fd = open(file, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0 && errno == ENOENT)
      continue;
    check(fd >= 0, "cannot open job");
    if (flock(fd, LOCK_EX | LOCK_NB)) {
      check(errno == EWOULDBLOCK, "lease failed");
      close(fd);
      continue;
    }
    if (access(file, F_OK)) {
      close(fd);
      continue;
    }
    key id;
    memcpy(id.text, name + 1, 65);
    bytes saved = lookup(id);
    if (saved.p) {
      free(saved.p);
      unlink(file);
      close(fd);
      continue;
    }
    struct stat info;
    check(!fstat(fd, &info) && S_ISREG(info.st_mode) && info.st_size >= 0 && info.st_size <= QUESTION_LIMIT,
          "invalid question");
    bytes b = {(unsigned)info.st_size, allocate(info.st_size)};
    check(read(fd, b.p, b.n) == b.n && !strcmp(id.text, digest(b).text), "question changed");
    jobs[n++] = (job){.fd = fd, .id = id, .question = b};
  }
  free(entries);
  if (!n)
    return 0;
  int m = snprintf(dir, sizeof dir, "%s/oracle-batch-XXXXXXXX", scratch);
  check(m > 0 && m < PATH_MAX - 6 && mkdtemp(dir) != NULL, "cannot create batch");
  char input[PATH_MAX], output[PATH_MAX];
  memcpy(input, dir, m);
  memcpy(output, dir, m);
  strcpy(input + m, "/in");
  strcpy(output + m, "/out");
  FILE *f = fopen(input, "wb");
  check(f != NULL, "cannot create batch");
  for (int i = 0; i < n; i++)
    write_frame(f, jobs[i].question);
  end(f);
  if (!vm)
    start();
  char signal_[16];
  alarm(90); /* Release leases even if the Java adapter stops answering. */
  check(fprintf(feed, "%s\n", dir) > 0 && !fflush(feed) && fgets(signal_, sizeof signal_, replies) &&
            !strcmp(signal_, "done\n"),
        "oracle failed");
  alarm(0);
  f = fopen(output, "rb");
  check(f != NULL, "missing oracle output");
  bytes header = frame(f, 4096);
  check(header.n == strlen(who) && !memcmp(header.p, who, header.n), "oracle changed");
  free(header.p);
  for (int i = 0; i < n; i++) {
    jobs[i].answer = frame(f, MAX_RESULT);
    check(jobs[i].answer.n != 0, "empty answer");
  }
  check(getc(f) == EOF, "trailing answers");
  end(f);
  int lock = lock_submissions();
  for (int i = 0; i < n; i++) {
    job j = jobs[i];
    file_at(file, "results", j.id.text);
    publish(file, j.answer, &j.id);
    for (int p = 0; p < 3; p++) {
      pending(file, p, j.id);
      check(!unlink(file) || errno == ENOENT, "cannot retire question");
    }
    close(j.fd);
    free(j.question.p);
    free(j.answer.p);
  }
  close(lock);
  unlink(input);
  unlink(output);
  rmdir(dir);
  return n;
}
static double now(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return t.tv_sec + t.tv_nsec * 1e-9;
}
static void exchange(const char *input, const char *output) {
  FILE *f = fopen(input, "rb");
  check(f != NULL, "missing input");
  size_t n = 0, cap = 0;
  key *keys = NULL;
  for (;;) {
    int c = getc(f);
    if (c == EOF)
      break;
    ungetc(c, f);
    bytes b = frame(f, QUESTION_LIMIT);
    if (n == cap) {
      check(cap < (1u << 24), "too many questions");
      cap = cap ? cap * 2 : 64;
      keys = realloc(keys, sizeof *keys * cap);
      check(keys != NULL, "out of memory");
    }
    keys[n++] = submit(b, 1);
    free(b.p);
  }
  end(f);
  f = fopen(output, "wb");
  check(f != NULL, "cannot create output");
  write_frame(f, (bytes){strlen(who), (unsigned char *)who});
  double deadline = now() + 60;
  for (size_t i = 0; i < n; i++) {
    bytes b;
    while (!(b = lookup(keys[i])).p) {
      check(now() < deadline, "no response, start a queue worker");
      usleep(20000);
    }
    write_frame(f, b);
    free(b.p);
  }
  free(keys);
  end(f);
}
#include "chambers.h"
int main(int argc, char **argv) {
  check(argc >= 8, "missing adapter arguments");
  root = argv[1];
  space = strrchr(root, '/');
  check(space && valid(++space), "wrong namespace");
  java = argv[2];
  classpath = argv[3];
  adapter = argv[4];
  scratch = argv[5];
  const char *cmd = argv[7];
  check(!strchr(scratch, '\n') && !strchr(scratch, '\r'), "invalid scratch path");
  char file[PATH_MAX];
  file_at(file, ".", "identity");
  FILE *in = fopen(file, "rb");
  check(in && fgets(identity, sizeof identity, in), "missing identity");
  identity[strcspn(identity, "\r\n")] = 0;
  end(in);
  check(strlen(argv[6]) < 64, "unexpected JDK version");
  snprintf(who, sizeof who, "%s, java %s", identity, argv[6]);
  if (!strcmp(cmd, "chambers") && argc == 12)
    return chambers(argv[8], argv[9], argv[10], argv[11]);
  if (!strcmp(cmd, "identity") && argc == 8)
    puts(who);
  else if (!strcmp(cmd, "direct") && argc == 10) {
    execl(java, java, "-Xmx256m", "-cp", classpath, adapter, argv[8], argv[9], identity, (char *)NULL);
    return 2;
  } else if (!strcmp(cmd, "submit") && (argc == 9 || argc == 10)) {
    const char *p = argc == 10 ? argv[9] : "novel";
    int priority = !strcmp(p, "suspect") ? 0 : !strcmp(p, "novel") ? 1 : !strcmp(p, "sample") ? 2 : -1;
    check(priority >= 0, "priority must be suspect, novel or sample");
    FILE *f = fopen(argv[8], "rb");
    check(f != NULL, "cannot read input");
    unsigned char question[QUESTION_LIMIT + 1];
    size_t n = fread(question, 1, sizeof question, f);
    end(f);
    printf("%s/%s\n", space, submit((bytes){n, question}, priority).text);
  } else if (!strcmp(cmd, "get") && argc == 9) {
    const char *ticket = argv[8];
    check(strlen(ticket) == 129 && ticket[64] == '/' && !memcmp(ticket, space, 64) && valid(ticket + 65),
          "wrong oracle or ticket");
    key id;
    memcpy(id.text, ticket + 65, 65);
    bytes b = lookup(id);
    check(b.p != NULL, "pending");
    put(stdout, b.p, b.n);
    free(b.p);
  } else if (!strcmp(cmd, "exchange") && argc == 10)
    exchange(argv[8], argv[9]);
  else if (!strcmp(cmd, "worker") && (argc == 8 || argc == 9)) {
    char *endp = NULL;
    long idle = argc == 9 ? strtol(argv[8], &endp, 10) : 30;
    check(idle >= 0 && idle <= INT_MAX && (!endp || (*argv[8] && !*endp)), "invalid idle time");
    double until = 0;
    long long total = 0;
    for (;;) {
      int n = process();
      total += n;
      if (n || !until)
        until = now() + idle;
      else if (now() >= until)
        break;
      if (!n) {
        if (!idle)
          break;
        usleep(50000);
      }
    }
    finish_host();
    printf("%lld new answers\n", total);
  } else
    check(0, "submit, get, worker, identity, direct or exchange");
  check(!fflush(stdout), "output failed");
  return 0;
}
