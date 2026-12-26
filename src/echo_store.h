/* The two reference files share a format. Only echo.bin can grow, and previously answered rows stay pinned. */
#include <sys/file.h>

static struct stat revision[2];

static int same_blob(blob a, blob b) {
  return a.n == b.n && (!a.n || !memcmp(a.p, b.p, a.n));
}

static blob read_blob(FILE *f, unsigned limit) {
  blob b = {0};
  if (fread(&b.n, 4, 1, f) != 1 || b.n > limit || !(b.p = malloc(b.n + 1))) return (blob){0};
  if (fread(b.p, 1, b.n, f) != b.n) { free(b.p); return (blob){0}; }
  b.p[b.n] = 0;
  return b;
}

static int write_blob(FILE *f, blob b) {
  return fwrite(&b.n, 4, 1, f) == 1 && (!b.n || fwrite(b.p, 1, b.n, f) == b.n);
}

static int same_revision(const struct stat *a, const struct stat *b) {
  return a->st_dev == b->st_dev && a->st_ino == b->st_ino && a->st_size == b->st_size &&
         a->st_mtim.tv_sec == b->st_mtim.tv_sec && a->st_mtim.tv_nsec == b->st_mtim.tv_nsec;
}

static int current_revision(int k, struct stat *st) {
  char path[PATH_LEN];
  if (!stat(text(path, "%s/%s", dir, KEPT_IN[k]), st)) return 1;
  *st = (struct stat){0};
  return errno == ENOENT;
}

static int references_changed(void) {
  struct stat st;
  for (int k = 0; k < 2; k++) if (!current_revision(k, &st) || !same_revision(&st, &revision[k])) return 1;
  return 0;
}

static int load_rows(int k) {
  char path[PATH_LEN];
  FILE *f = fopen(text(path, "%s/%s", dir, KEPT_IN[k]), "rb");
  if (!f) return errno == ENOENT;
  const int first = kept;
  kept_by[k] = read_blob(f, ECHO_ROOM);
  int ok = kept_by[k].p && !memchr(kept_by[k].p, 0, kept_by[k].n);
  while (ok) {
    int c = fgetc(f);
    if (c == EOF) break;
    if (kept == KEPT || ungetc(c, f) == EOF) { ok = 0; break; }
    blob s = read_blob(f, KEPT_ROOM), a = read_blob(f, ANSWER);
    if (!s.p || !a.p || (a.n && !kept_by[k].n) || (!k && !a.n)) {
      free(s.p), free(a.p), ok = 0;
      break;
    }
    kept_s[kept] = s, kept_a[kept++] = a;
  }
  ok = ok && kept > first && !ferror(f) && !fstat(fileno(f), &revision[k]);
  fclose(f);
  return ok;
}

static int read_kept(void) { /* 0: absent; -1: unreadable, inconsistent or incomplete */
  static int state = -2;
  if (state >= 0 && !references_changed()) return state;
  for (int i = 0; i < kept; i++) free(kept_s[i].p), free(kept_a[i].p);
  kept = cases = 0;
  for (int k = 0; k < 2; k++) {
    free(kept_by[k].p), kept_by[k] = (blob){0}, revision[k] = (struct stat){0};
    if (!load_rows(k)) return state = -1;
    if (!k) cases = kept;
  }
  return state = (kept != 0);
}

/* Compare both revisions under a short lock. Readers see either complete file across a rename. */
static int save_echoes(blob source) {
  char path[PATH_LEN], part[PATH_LEN];
  text(path, "%s/echo.bin", dir);
  int fd = mkstemp(text(part, "%s.XXXXXX", path));
  if (fd < 0) return 0;
  FILE *f = fdopen(fd, "wb");
  if (!f) { close(fd); unlink(part); return 0; }
  int ok = write_blob(f, source);
  for (int i = cases; ok && i < kept; i++) ok = write_blob(f, kept_s[i]) && write_blob(f, kept_a[i]);
  if (fclose(f)) ok = 0;
  int lock = open(dir, O_RDONLY | O_DIRECTORY);
  ok = ok && lock >= 0 && !flock(lock, LOCK_EX) && !references_changed() && !rename(part, path);
  if (lock >= 0) close(lock);
  if (!ok) unlink(part);
  return ok;
}

static int same_oracle(void) {
  for (int k = 0; k < 2; k++) if (kept_by[k].p && !strcmp(kept_by[k].p, "unknown")) return 0;
  return !kept_by[0].n || !kept_by[1].n || same_blob(kept_by[0], kept_by[1]);
}

/* Reissue into a fresh review directory. Neither active file is touched. */
static int propose(const char *folder, blob source, const blob *answers) {
  if (mkdir(folder, 0700)) return 0;
  for (int k = 0; k < 2; k++) {
    if (!kept_by[k].p) continue;
    char path[PATH_LEN];
    FILE *f = fopen(text(path, "%s/%s", folder, KEPT_IN[k]), "wbx");
    if (!f) return 0;
    int ok = write_blob(f, source);
    for (int i = k ? cases : 0; ok && i < (k ? kept : cases); i++)
      ok = write_blob(f, kept_s[i]) && write_blob(f, answers[i]);
    if (fclose(f) || !ok) return 0;
  }
  return 1;
}
