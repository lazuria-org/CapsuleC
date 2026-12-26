/* A process that may compute, use memory and read files, and nothing else. */
#ifndef SANDBOX_H
#define SANDBOX_H
#include <fcntl.h>
#include <linux/audit.h>
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <stddef.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <unistd.h>

#ifdef SANDBOX_SANITIZER /* refused, not ended: the sanitizer must still write its report */
#define SANDBOX_NO (SECCOMP_RET_ERRNO | 1)
#else
#define SANDBOX_NO SECCOMP_RET_KILL_PROCESS
#endif

static void sandbox_as(int may_complain) { /* may_complain: may write to its error output, and nowhere else */
#define OK(n) BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, SYS_##n, 0, 1), BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW)
  struct sock_filter f[] = {
      BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, arch)),
      BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, AUDIT_ARCH_X86_64, 1, 0),
      BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS),
      BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, nr)),
      OK(mmap), OK(munmap), OK(mprotect), OK(brk), OK(read), OK(pread64), OK(close), OK(fstat),
      OK(newfstatat), OK(exit_group), OK(futex), OK(clock_gettime), OK(getrandom), OK(rt_sigreturn),
#ifdef SANDBOX_SANITIZER /* its report goes to the output it was given */
      OK(write), OK(getpid), OK(gettid), OK(madvise), OK(sigaltstack), OK(rt_sigaction), OK(rt_sigprocmask),
      OK(readlink), OK(sched_yield), OK(lseek),
#endif
      BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, SYS_write, 0, 4),
      BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, args[0])),
      BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, may_complain ? 2 : 0xffffffffu, 0, 1),
      BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
      BPF_STMT(BPF_RET | BPF_K, SANDBOX_NO),
      /* files may be opened only to read, for the loader */
      BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, SYS_openat, 0, 3),
      BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, args[2])),
      BPF_JUMP(BPF_JMP | BPF_JSET | BPF_K, O_WRONLY | O_RDWR | O_CREAT | O_TRUNC, 1, 0),
      BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
      BPF_STMT(BPF_RET | BPF_K, SANDBOX_NO)};
#undef OK
  struct sock_fprog p = {sizeof f / sizeof *f, f};
  if (prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) || prctl(PR_SET_SECCOMP, SECCOMP_MODE_FILTER, &p)) _exit(9);
}

__attribute__((unused)) static void sandbox(void) { sandbox_as(0); }
#endif
