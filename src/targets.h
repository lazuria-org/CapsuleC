/* A reviewed, project-wide vector of build and execution receipts. Never run
 * a project's evidence collector here. Recompute its source key independently.
 * A change to any member, platform adapter or probe invalidates the vector. */
typedef struct {
  int linked, native, emulated, differs, stale;
} target_summary;

static int target_keys(const char *project, char source[65], char receipts[65]) {
  char path[PATH_LEN], log[PATH_LEN], lines[220];
  if (access(text(path, "%s/targets.tsv", project), F_OK)) return 0;
  if (RUN(text(log, "%s/target-key", tmp), 10, "bash", "-ec",
          "set -o pipefail; export LC_ALL=C; cd \"$1/capsules\"; "
          "{ ints=0; for n in *; do test -f \"$n/$n.c\" || continue; "
          "sha256sum \"$n/$n.c\" \"$n/capsule.h\"; "
          "if test -f \"$n/platform.h\"; then sha256sum \"$n/platform.h\"; fi; "
          "if test -f \"$n/task.tsv\"; then sha256sum \"$n/task.tsv\"; fi; "
          "if grep -Fq 'java_int.h' \"$n/$n.c\" \"$n\"/*.h; then ints=1; fi; done; "
          "sha256sum */oracle/targets/*.c */oracle/targets/*.sh; "
          "if test $ints = 1; then sha256sum < \"$2/include/capsule_c/java_int.h\"; fi; } | sha256sum; "
          "sha256sum < ../targets.tsv", "bash", (char *)project, (char *)harness)) return -1;
  slurp(log, lines, sizeof lines);
  if (sscanf(lines, "%64[0-9a-f]  -\n%64[0-9a-f]  -", source, receipts) != 2 ||
      strlen(source) != 64 || strlen(receipts) != 64) return -1;
  return 1;
}

static int target_hex(const char *s) {
  return strlen(s) == 64 && strspn(s, "0123456789abcdef") == 64;
}

static target_summary read_targets(const char *src) {
  static const char *const ids[] = {"linux-x64", "windows-x64", "linux-arm64", "macos-x64", "macos-arm64"};
  char root_path[PATH_LEN], path[PATH_LEN], source[65], receipts[65];
  target_summary missing = {0}, invalid = {.stale = 1}, result_ = {0};
  if (strcmp(src, text(path, "%s/%s.c", dir, name))) return missing; /* calibrations and lab variants */
  size_t n = strlen(text(path, "/capsules/%s", name));
  if (strlen(dir) <= n || strcmp(dir + strlen(dir) - n, path)) return missing;
  text(root_path, "%.*s", (int)(strlen(dir) - n), dir);
  int keys = target_keys(root_path, source, receipts);
  if (keys <= 0) return keys ? invalid : missing;
  FILE *f = fopen(text(path, "%s/targets.tsv", root_path), "r");
  if (!f) return invalid;
  char line[400], common[65] = "";
  unsigned seen = 0;
  while (fgets(line, sizeof line, f)) {
    char id[32], kind[12], key[65], binary[65], answer[65], extra;
    if (sscanf(line, "%31s %11s %64s %64s %64s %c", id, kind, key, binary, answer, &extra) != 5 ||
        strcmp(key, source) || !target_hex(binary)) goto bad;
    int i = 0;
    while (i < 5 && strcmp(ids[i], id)) i++;
    if (i == 5 || (seen & (1u << i))) goto bad;
    seen |= 1u << i;
    result_.linked++;
    if (!strcmp(kind, "link") && !strcmp(answer, "-")) continue;
    if (!target_hex(answer)) goto bad;
    if (!strcmp(kind, "native")) result_.native++;
    else if (!strcmp(kind, "emulated")) result_.emulated++;
    else goto bad;
    if (!*common) strcpy(common, answer);
    if (strcmp(common, answer)) result_.differs = 1;
  }
  if (ferror(f)) goto bad;
  fclose(f);
  return result_;
bad:
  fclose(f);
  return invalid;
}

static void same_result(target_summary targets, result *r) {
  int status = targets.differs ? CAP_FAIL : targets.native == 5 ? CAP_PASS : CAP_UNRESOLVED;
  set(r, "portability/same-result", "Compared", status, "%s%d/5 native, %d emulated, %d linked",
      targets.stale ? "stale or malformed receipts, " : targets.differs ? "different results, " :
      targets.native == 5 ? "matching target workload, " : "missing native evidence, ",
      targets.native, targets.emulated, targets.linked);
}
