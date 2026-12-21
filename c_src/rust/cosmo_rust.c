/* The calls of a Rust staticlib (target *-unknown-linux-musl) to the C
 * library, translated for Cosmopolitan.
 *
 * The std of Rust for musl has the numbers of Linux in its code: the
 * clocks, errno, the flags of open() and mmap(), the keys of getauxval(),
 * and the futex as a system call. Cosmopolitan sets these values for each
 * system at run time, and has no system call futex outside Linux. The
 * pthread_attr_t of musl has 56 bytes, and that of Cosmopolitan 64.
 *
 * objcopy --redefine-sym gives each call below its beam_rs_ name in the
 * objects of the Rust archive. The other calls go to Cosmopolitan as they
 * are. */
#include <cosmo.h>
#include <errno.h>
#include <libc/dce.h>
#include <libc/nt/dll.h>
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/auxv.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/random.h>
#include <time.h>
#include <unistd.h>


/* The error numbers of Cosmopolitan for this system, and of Linux. */
static const struct { const errno_t *host; int linux; } errno_map[] = {
  {&EPERM, 1},    {&ENOENT, 2},   {&ESRCH, 3},      {&EINTR, 4},     {&EIO, 5},
  {&ENXIO, 6},    {&E2BIG, 7},    {&ENOEXEC, 8},    {&EBADF, 9},     {&ECHILD, 10},
  {&EAGAIN, 11},  {&ENOMEM, 12},  {&EACCES, 13},    {&EFAULT, 14},   {&EBUSY, 16},
  {&EEXIST, 17},  {&EXDEV, 18},   {&ENODEV, 19},    {&ENOTDIR, 20},  {&EISDIR, 21},
  {&EINVAL, 22},  {&ENFILE, 23},  {&EMFILE, 24},    {&ENOTTY, 25},   {&EFBIG, 27},
  {&ENOSPC, 28},  {&ESPIPE, 29},  {&EROFS, 30},     {&EMLINK, 31},   {&EPIPE, 32},
  {&EDOM, 33},    {&ERANGE, 34},  {&EDEADLK, 35},   {&ENAMETOOLONG, 36},
  {&ENOSYS, 38},  {&ENOTEMPTY, 39}, {&ELOOP, 40},   {&EOVERFLOW, 75},
  {&ENOTSUP, 95}, {&EADDRINUSE, 98}, {&ECONNREFUSED, 111},
  {&ETIMEDOUT, 110}, {&EINPROGRESS, 115},
};

/* errno: the value of Cosmopolitan for this system, as a number of Linux. */
static int linux_errno(int e) {
  for (size_t i = 0; i < sizeof(errno_map) / sizeof(errno_map[0]); i++)
    if (*errno_map[i].host == e) return errno_map[i].linux;
  return e;
}

static _Thread_local int last_errno = -1;

int *beam_rs___errno_location(void) {
  /* Rust reads errno just after a failed call. The value is translated
   * once: a second read of the same value keeps it. */
  int *e = __errno_location();
  if (*e != last_errno) last_errno = *e = linux_errno(*e);
  return e;
}

static void set_linux_errno(int linux) { last_errno = *__errno_location() = linux; }

/* A system call of Linux, with the numbers of Linux of this CPU, for a
 * Linux host only (IsLinux()): the result, or -1 and errno. */
static long linux_syscall(long n, long a, long b, long c, long d, long e, long f) {
  long r;
#if defined(__x86_64__)
  register long r10 __asm__("r10") = d;
  register long r8 __asm__("r8") = e;
  register long r9 __asm__("r9") = f;
  __asm__ volatile("syscall"
                   : "=a"(r)
                   : "0"(n), "D"(a), "S"(b), "d"(c), "r"(r10), "r"(r8), "r"(r9)
                   : "rcx", "r11", "memory");
#else
  register long x8 __asm__("x8") = n;
  register long x0 __asm__("x0") = a;
  register long x1 __asm__("x1") = b;
  register long x2 __asm__("x2") = c;
  register long x3 __asm__("x3") = d;
  register long x4 __asm__("x4") = e;
  register long x5 __asm__("x5") = f;
  __asm__ volatile("svc 0"
                   : "+r"(x0)
                   : "r"(x8), "r"(x1), "r"(x2), "r"(x3), "r"(x4), "r"(x5)
                   : "memory");
  r = x0;
#endif
  /* The numbers of Linux are the numbers of the system. */
  if (r < 0 && r > -4096) return set_linux_errno((int)-r), -1;
  return r;
}

/* The clocks of Linux. */
static int host_clock(int linux) {
  switch (linux) {
    case 0: return CLOCK_REALTIME;
    case 1: return CLOCK_MONOTONIC;
    case 2: return CLOCK_PROCESS_CPUTIME_ID;
    case 3: return CLOCK_THREAD_CPUTIME_ID;
    case 4: return CLOCK_MONOTONIC_RAW;
    case 5: return CLOCK_REALTIME_COARSE;
    case 6: return CLOCK_MONOTONIC_COARSE;
    case 7: return CLOCK_BOOTTIME;
    default: return -1;
  }
}

int beam_rs_clock_gettime(int clock, struct timespec *ts) {
  int c = host_clock(clock);
  if (c == -1) return set_linux_errno(22), -1;
  return clock_gettime(c, ts);
}

int beam_rs_clock_nanosleep(int clock, int flags, const struct timespec *t, struct timespec *rem) {
  int c = host_clock(clock);
  if (c == -1) return 22;
  int r = clock_nanosleep(c, flags, t, rem); /* TIMER_ABSTIME is 1 everywhere */
  return r ? linux_errno(r) : 0;
}

/* syscall(): the futex and getrandom on each system, else Linux only. */
#ifdef __x86_64__
#define SYS_FUTEX 202
#define SYS_GETRANDOM 318
#define SYS_MEMBARRIER 324
#else
#define SYS_FUTEX 98
#define SYS_GETRANDOM 278
#define SYS_MEMBARRIER 283
#endif

/* membarrier() on Windows, for the code that wasmtime writes on aarch64:
 * FlushProcessWriteBuffers() interrupts each processor that runs a thread
 * of the process, as wasmtime itself uses it on Windows. MEMBARRIER_CMD_*
 * of Linux: QUERY 0, GLOBAL 1, PRIVATE_EXPEDITED 8 and _SYNC_CORE 32,
 * with their REGISTER commands 16 and 64. */
#ifdef __x86_64__
#define NT_ABI __attribute__((__ms_abi__))
#else
#define NT_ABI
#endif
static long nt_membarrier(long cmd, long flags) {
  static void(NT_ABI *_Atomic flush)(void);
  void(NT_ABI *f)(void) = flush;
  if (flags || cmd < 0 || (cmd & (cmd - 1)) || (cmd & ~0x79L)) return set_linux_errno(22), -1;
  if (!f) {
    f = (void(NT_ABI *)(void))GetProcAddress(GetModuleHandle("kernel32.dll"),
                                             "FlushProcessWriteBuffers");
    if (!f) return set_linux_errno(38), -1;
    flush = f;
  }
  if (cmd == 0) return 0x79;
  if (cmd != 16 && cmd != 64) f();
  return 0;
}

long beam_rs_syscall(long n, long a, long b, long c, long d, long e, long f) {
  if (n == SYS_FUTEX) {
    int op = b & ~128; /* FUTEX_PRIVATE_FLAG */
    int clock = CLOCK_MONOTONIC;
    if (op == (9 | 256)) { /* FUTEX_WAIT_BITSET with FUTEX_CLOCK_REALTIME */
      op = 9;
      clock = CLOCK_REALTIME;
    }
    if (op == 0 || op == 9) { /* FUTEX_WAIT, FUTEX_WAIT_BITSET (absolute) */
      struct timespec abs, *t = (struct timespec *)d;
      if (t && op == 0) { /* FUTEX_WAIT has a relative time */
        clock_gettime(CLOCK_MONOTONIC, &abs);
        abs.tv_sec += t->tv_sec;
        abs.tv_nsec += t->tv_nsec;
        if (abs.tv_nsec >= 1000000000) abs.tv_sec++, abs.tv_nsec -= 1000000000;
        t = &abs;
      }
      int r = cosmo_futex_wait((_Atomic(int) *)a, (int)c, 0, clock, t);
      if (r < 0) return set_linux_errno(linux_errno(-r)), -1;
      return 0;
    }
    if (op == 1 || op == 10) { /* FUTEX_WAKE, FUTEX_WAKE_BITSET */
      int r = cosmo_futex_wake((_Atomic(int) *)a, (int)c, 0);
      return r < 0 ? 0 : r;
    }
    return set_linux_errno(38), -1;
  }
  if (n == SYS_GETRANDOM) {
    ssize_t r = getrandom((void *)a, (size_t)b, 0);
    return r < 0 ? (set_linux_errno(linux_errno(errno)), -1) : r;
  }
  /* membarrier(): wasmtime makes each core of the process run the code
   * that it wrote (aarch64). On Linux, the system call itself. */
  if (n == SYS_MEMBARRIER && IsLinux()) return linux_syscall(n, a, b, c, 0, 0, 0);
  if (n == SYS_MEMBARRIER && IsWindows()) return nt_membarrier(a, b);
  /* Each other system call fails with ENOSYS, also on Linux: the syscall()
   * of Cosmopolitan does not take the numbers of Linux aarch64. std then
   * takes its fallback, for example fstat() for statx. */
  (void)e, (void)f;
  return set_linux_errno(38), -1;
}

/* pthread_attr_t: Rust gives 56 bytes. They keep a pointer to the
 * pthread_attr_t of Cosmopolitan (64 bytes). */
struct boxed_attr { uint64_t magic; pthread_attr_t *real; };
#define BOXED 0x6265616d61747472ull /* "beamattr" */

static pthread_attr_t *unbox(void *attr) {
  struct boxed_attr *b = attr;
  return b && b->magic == BOXED ? b->real : NULL;
}

int beam_rs_pthread_attr_init(void *attr) {
  struct boxed_attr *b = attr;
  pthread_attr_t *real = malloc(sizeof(pthread_attr_t));
  if (!real) return 12;
  int r = pthread_attr_init(real);
  if (r) return free(real), linux_errno(r);
  b->magic = BOXED;
  b->real = real;
  return 0;
}

int beam_rs_pthread_attr_destroy(void *attr) {
  pthread_attr_t *real = unbox(attr);
  if (!real) return 22;
  pthread_attr_destroy(real);
  free(real);
  ((struct boxed_attr *)attr)->magic = 0;
  return 0;
}

int beam_rs_pthread_attr_setstacksize(void *attr, size_t size) {
  pthread_attr_t *real = unbox(attr);
  return real ? linux_errno(pthread_attr_setstacksize(real, size)) : 22;
}

int beam_rs_pthread_attr_getstack(void *attr, void **addr, size_t *size) {
  pthread_attr_t *real = unbox(attr);
  return real ? linux_errno(pthread_attr_getstack(real, addr, size)) : 22;
}

int beam_rs_pthread_attr_getguardsize(void *attr, size_t *size) {
  pthread_attr_t *real = unbox(attr);
  return real ? linux_errno(pthread_attr_getguardsize(real, size)) : 22;
}

int beam_rs_pthread_attr_getstacksize(void *attr, size_t *size) {
  pthread_attr_t *real = unbox(attr);
  return real ? linux_errno(pthread_attr_getstacksize(real, size)) : 22;
}

int beam_rs_pthread_attr_setguardsize(void *attr, size_t size) {
  pthread_attr_t *real = unbox(attr);
  return real ? linux_errno(pthread_attr_setguardsize(real, size)) : 22;
}

int beam_rs_pthread_attr_setstack(void *attr, void *addr, size_t size) {
  pthread_attr_t *real = unbox(attr);
  return real ? linux_errno(pthread_attr_setstack(real, addr, size)) : 22;
}

/* The detach state, the inherit-scheduler and the scope have the numbers
 * of Linux in Cosmopolitan (0 and 1). */
int beam_rs_pthread_attr_setdetachstate(void *attr, int state) {
  pthread_attr_t *real = unbox(attr);
  return real ? linux_errno(pthread_attr_setdetachstate(real, state)) : 22;
}

int beam_rs_pthread_attr_getdetachstate(void *attr, int *state) {
  pthread_attr_t *real = unbox(attr);
  return real ? linux_errno(pthread_attr_getdetachstate(real, state)) : 22;
}

int beam_rs_pthread_attr_setinheritsched(void *attr, int inherit) {
  pthread_attr_t *real = unbox(attr);
  return real ? linux_errno(pthread_attr_setinheritsched(real, inherit)) : 22;
}

int beam_rs_pthread_attr_getinheritsched(void *attr, int *inherit) {
  pthread_attr_t *real = unbox(attr);
  return real ? linux_errno(pthread_attr_getinheritsched(real, inherit)) : 22;
}

int beam_rs_pthread_attr_setscope(void *attr, int scope) {
  pthread_attr_t *real = unbox(attr);
  return real ? linux_errno(pthread_attr_setscope(real, scope)) : 22;
}

int beam_rs_pthread_attr_getscope(void *attr, int *scope) {
  pthread_attr_t *real = unbox(attr);
  return real ? linux_errno(pthread_attr_getscope(real, scope)) : 22;
}

/* The scheduler policies of Linux: SCHED_OTHER 0, SCHED_FIFO 1 and
 * SCHED_RR 2. */
static int host_policy(int linux) {
  switch (linux) {
    case 0: return SCHED_OTHER;
    case 1: return SCHED_FIFO;
    case 2: return SCHED_RR;
    default: return -1;
  }
}

int beam_rs_pthread_attr_setschedpolicy(void *attr, int policy) {
  pthread_attr_t *real = unbox(attr);
  int h = host_policy(policy);
  if (!real || h < 0) return 22;
  return linux_errno(pthread_attr_setschedpolicy(real, h));
}

int beam_rs_pthread_attr_getschedpolicy(void *attr, int *policy) {
  pthread_attr_t *real = unbox(attr);
  int h, r;
  if (!real) return 22;
  if ((r = pthread_attr_getschedpolicy(real, &h))) return linux_errno(r);
  *policy = h == SCHED_FIFO ? 1 : h == SCHED_RR ? 2 : 0;
  return 0;
}

/* struct sched_param: one int, as in Linux. */
int beam_rs_pthread_attr_setschedparam(void *attr, const struct sched_param *param) {
  pthread_attr_t *real = unbox(attr);
  return real ? linux_errno(pthread_attr_setschedparam(real, param)) : 22;
}

int beam_rs_pthread_attr_getschedparam(void *attr, struct sched_param *param) {
  pthread_attr_t *real = unbox(attr);
  return real ? linux_errno(pthread_attr_getschedparam(real, param)) : 22;
}

int beam_rs_pthread_getattr_np(pthread_t thread, void *attr) {
  int r = beam_rs_pthread_attr_init(attr);
  if (r) return r;
  return linux_errno(pthread_getattr_np(thread, unbox(attr)));
}

int beam_rs_pthread_create(pthread_t *t, void *attr, void *(*fn)(void *), void *arg) {
  return linux_errno(pthread_create(t, attr ? unbox(attr) : NULL, fn, arg));
}

/* open() and openat(): the flags of Linux. O_DIRECTORY and O_NOFOLLOW
 * have other values on aarch64, where 0x10000 is O_DIRECT and 0x20000 is
 * O_LARGEFILE. */
static int host_oflags(int f) {
  int r = f & 3; /* O_RDONLY, O_WRONLY, O_RDWR */
  if (f & 0x40) r |= O_CREAT;
  if (f & 0x80) r |= O_EXCL;
  if (f & 0x200) r |= O_TRUNC;
  if (f & 0x400) r |= O_APPEND;
  if (f & 0x800) r |= O_NONBLOCK;
#if defined(__aarch64__)
  if (f & 0x4000) r |= O_DIRECTORY;
  if (f & 0x8000) r |= O_NOFOLLOW;
#else
  if (f & 0x10000) r |= O_DIRECTORY;
  if (f & 0x20000) r |= O_NOFOLLOW;
#endif
  if (f & 0x80000) r |= O_CLOEXEC;
  return r;
}

int beam_rs_open(const char *path, int flags, ...) {
  va_list va;
  va_start(va, flags);
  unsigned mode = va_arg(va, unsigned);
  va_end(va);
  int r = open(path, host_oflags(flags), mode);
  if (r < 0) set_linux_errno(linux_errno(errno));
  return r;
}

int beam_rs_openat(int dir, const char *path, int flags, ...) {
  va_list va;
  va_start(va, flags);
  unsigned mode = va_arg(va, unsigned);
  va_end(va);
  int r = openat(dir == -100 ? AT_FDCWD : dir, path, host_oflags(flags), mode);
  if (r < 0) set_linux_errno(linux_errno(errno));
  return r;
}

/* mmap(): the flags of Linux. PROT_* are the same everywhere. */
void *beam_rs_mmap(void *addr, size_t len, int prot, int flags, int fd, long off) {
  int f = 0;
  if (flags & 0x01) f |= MAP_SHARED;
  if (flags & 0x02) f |= MAP_PRIVATE;
  if (flags & 0x10) f |= MAP_FIXED;
  if (flags & 0x20) f |= MAP_ANONYMOUS;
  if (flags & 0x4000) f |= MAP_NORESERVE;
  /* MAP_STACK (0x20000) is a hint: Cosmopolitan has none. */
  void *r = mmap(addr, len, prot, f, fd, off);
  if (r == MAP_FAILED) set_linux_errno(linux_errno(errno));
  return r;
}

/* getauxval(): the keys of Linux. */
unsigned long beam_rs_getauxval(unsigned long key) {
  switch (key) {
    case 6: return getauxval(AT_PAGESZ);
    case 16: return getauxval(AT_HWCAP);
    case 26: return getauxval(AT_HWCAP2);
    default: return 0;
  }
}

/* sched_getaffinity(): the cpu_set_t of musl differs. A failure makes Rust
 * take the number of CPUs from sysconf(), whose keys are the same. */
int beam_rs_sched_getaffinity(int pid, size_t size, void *set) {
  (void)pid, (void)size, (void)set;
  return set_linux_errno(38), -1;
}

/* struct stat: on x86_64, the layout of musl is the layout of Cosmopolitan
 * (144 bytes, the same fields up to st_ctim). On aarch64, musl has the
 * generic layout of Linux (128 bytes). */
#ifdef __aarch64__
struct musl_stat {
  uint64_t st_dev, st_ino;
  uint32_t st_mode, st_nlink, st_uid, st_gid;
  uint64_t st_rdev, pad1;
  int64_t st_size;
  int32_t st_blksize, pad2;
  int64_t st_blocks;
  struct timespec st_atim, st_mtim, st_ctim;
  uint32_t unused[2];
};
_Static_assert(sizeof(struct musl_stat) == 128, "the struct stat of musl aarch64");
#else
struct musl_stat {
  uint64_t st_dev, st_ino, st_nlink;
  uint32_t st_mode, st_uid, st_gid, pad0;
  uint64_t st_rdev;
  int64_t st_size, st_blksize, st_blocks;
  struct timespec st_atim, st_mtim, st_ctim;
  int64_t unused[3];
};
_Static_assert(sizeof(struct musl_stat) == 144, "the struct stat of musl x86_64");
#endif

static int musl_stat(int r, const struct stat *h, struct musl_stat *m) {
  if (r) return set_linux_errno(linux_errno(errno)), -1;
  memset(m, 0, sizeof(*m));
  m->st_dev = h->st_dev;
  m->st_ino = h->st_ino;
  m->st_nlink = h->st_nlink;
  m->st_mode = h->st_mode; /* the S_IF* bits are the same everywhere */
  m->st_uid = h->st_uid;
  m->st_gid = h->st_gid;
  m->st_rdev = h->st_rdev;
  m->st_size = h->st_size;
  m->st_blksize = h->st_blksize;
  m->st_blocks = h->st_blocks;
  m->st_atim = h->st_atim;
  m->st_mtim = h->st_mtim;
  m->st_ctim = h->st_ctim;
  return 0;
}

int beam_rs_fstat(int fd, struct musl_stat *m) {
  struct stat h;
  return musl_stat(fstat(fd, &h), &h, m);
}

int beam_rs_stat(const char *path, struct musl_stat *m) {
  struct stat h;
  return musl_stat(stat(path, &h), &h, m);
}

int beam_rs_lstat(const char *path, struct musl_stat *m) {
  struct stat h;
  return musl_stat(lstat(path, &h), &h, m);
}

int beam_rs_fstatat(int dir, const char *path, struct musl_stat *m, int flags) {
  struct stat h;
  int f = 0;
  if (flags & 0x100) f |= AT_SYMLINK_NOFOLLOW;
  if ((flags & 0x1000) && !*path) return beam_rs_fstat(dir, m); /* AT_EMPTY_PATH */
  return musl_stat(fstatat(dir == -100 ? AT_FDCWD : dir, path, &h, f), &h, m);
}
