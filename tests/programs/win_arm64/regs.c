// A probe of the registers x18 and tpidr_el0 on Windows on ARM64
// (win_arm64_regs.com). The precompiled NIF libraries of Linux for
// aarch64 use x18 as a usual register, and Windows keeps the address of
// the TEB in x18. The loader of these libraries (c_src/cosmo/
// beam_com_nif_so.c) needs to know:
//
//   1. Does a value of the program in x18 stay in x18 when Windows
//      interrupts the thread, or does Windows put the TEB back?
//   2. Does each thread keep its own value in tpidr_el0?
//   3. What does a signal handler of Cosmopolitan see in x18, when the
//      signal comes while x18 holds another value?
//
// Each answer is one line. The program always exits with 0, and the last
// line is "regs: done". On another system or CPU it prints "regs: skip".
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "libc/dce.h"
#include "libc/nt/dll.h"
#include "libc/runtime/runtime.h"

/* The loader of the aarch64 half (ape-arm64.exe) is in the zip of this
 * file. */
__static_yoink("zipos");

#ifdef __x86_64__
// On Windows on ARM64 (this half runs under the x64 emulation): start
// the native loader with this file, as tests/programs/win_arm64/hello.c
// does. It returns only when that fails.
static void TryNativeArm64(int argc, char **argv) {
  typedef int __attribute__((__ms_abi__)) IsWow64Process2_f(int64_t, uint16_t *, uint16_t *);
  IsWow64Process2_f *f = (void *)GetProcAddress(GetModuleHandle("kernel32.dll"), "IsWow64Process2");
  uint16_t process = 0, native = 0;
  if (!f || !f(-1, &process, &native) || native != 0xAA64) return;

  // The loader, from the zip of this file to a file of its size.
  char loader[512], self[512];
  struct stat st;
  const char *tmp = getenv("TEMP") ? getenv("TEMP") : ".";
  if (stat("/zip/ape-arm64.exe", &st)) return;
  snprintf(loader, sizeof(loader), "%s/.ape-arm64-%ld.exe", tmp, (long)st.st_size);
  if (access(loader, X_OK)) {
    char *data = malloc(st.st_size);
    int in = open("/zip/ape-arm64.exe", O_RDONLY);
    int out = open(loader, O_WRONLY | O_CREAT | O_TRUNC, 0755);
    if (in < 0 || out < 0 || read(in, data, st.st_size) != st.st_size ||
        write(out, data, st.st_size) != st.st_size) {
      fprintf(stderr, "cannot write %s: %s\n", loader, strerror(errno));
      return;
    }
    close(in), close(out), free(data);
  }

  // The path of this file for Windows: /C/dir/file is C:/dir/file.
  strlcpy(self, GetProgramExecutableName(), sizeof(self));
  if (self[0] == '/' && self[1] && self[2] == '/') self[0] = self[1], self[1] = ':';
  char **args = calloc(argc + 2, sizeof(char *));
  args[0] = loader, args[1] = self;
  for (int i = 1; i < argc; ++i) args[i + 1] = argv[i];
  execv(loader, args);
  fprintf(stderr, "cannot start %s: %s\n", loader, strerror(errno));
}
#endif

#if defined(__aarch64__)
#define THREADS 16
#define SPINS 400000000ull
#define MAGIC 0x5a5a5a5a12345678ull

/* Puts MAGIC into x18 for N turns of a loop, and counts the turns that
 * find another value there. The first other value goes into *SEEN. The
 * loop has no call: only an interrupt of Windows can change x18. */
static uint64_t x18_spin(uint64_t n, uint64_t *seen)
{
    uint64_t bad = 0, first = 0;
    __asm__ volatile("mov x9, x18\n\t"
                     "mov x18, %[m]\n"
                     "1:\tcmp x18, %[m]\n\t"
                     "b.eq 2f\n\t"
                     "cbnz %[first], 3f\n\t"
                     "mov %[first], x18\n"
                     "3:\tadd %[bad], %[bad], #1\n\t"
                     "mov x18, %[m]\n"
                     "2:\tsubs %[n], %[n], #1\n\t"
                     "b.ne 1b\n\t"
                     "mov x18, x9"
                     : [bad] "+r"(bad), [n] "+r"(n), [first] "+r"(first)
                     : [m] "r"(MAGIC)
                     : "x9", "cc", "memory");
    *seen = first;
    return bad;
}

static uint64_t tpidr_read(void)
{
    uint64_t v;
    /* fixupobj of cosmocc keeps an mrs that hint #0x7f follows. */
    __asm__ volatile("mrs %0, tpidr_el0\n\thint #0x7f" : "=r"(v));
    return v;
}

static void tpidr_write(uint64_t v)
{
    __asm__ volatile("msr tpidr_el0, %0" : : "r"(v) : "memory");
}

static _Atomic uint64_t x18_bad, x18_seen, tpidr_bad, tpidr_start;

static void *x18_thread(void *arg)
{
    uint64_t seen = 0, bad = x18_spin(SPINS, &seen);
    (void)arg;
    atomic_fetch_add(&x18_bad, bad);
    if (bad)
        atomic_store(&x18_seen, seen);
    return NULL;
}

static void *tpidr_thread(void *arg)
{
    uint64_t mine = 0x7e7e000000000000ull | (uintptr_t)arg, start = tpidr_read();
    int i;
    atomic_store(&tpidr_start, start);
    tpidr_write(mine);
    for (i = 0; i < 4000; i++) {
        if (i % 100 == 0)
            usleep(200);
        else
            sched_yield();
        if (tpidr_read() != mine)
            atomic_fetch_add(&tpidr_bad, 1);
    }
    tpidr_write(start);
    return NULL;
}

/* The signal test: the handler records x18 at its start. */
static _Atomic uint64_t sig_x18;
static _Atomic int sig_count;
static volatile int sig_stop;

static void on_signal(int sig)
{
    uint64_t v;
    (void)sig;
    __asm__ volatile("mov %0, x18" : "=r"(v));
    atomic_store(&sig_x18, v);
    atomic_fetch_add(&sig_count, 1);
}

static void *sig_thread(void *arg)
{
    uint64_t seen;
    (void)arg;
    while (!sig_stop)
        x18_spin(20000000, &seen);
    return NULL;
}

int main(void)
{
    pthread_t t[THREADS], s;
    uint64_t teb, main_before, main_after;
    int i;

    setvbuf(stdout, NULL, _IONBF, 0);
    if (!IsWindows()) {
        printf("regs: skip (not Windows)\nregs: done\n");
        return 0;
    }
    __asm__ volatile("mov %0, x18" : "=r"(teb));
    printf("regs: x18 at main: %#llx\n", (unsigned long long)teb);

    for (i = 0; i < THREADS; i++)
        pthread_create(&t[i], NULL, x18_thread, NULL);
    for (i = 0; i < THREADS; i++)
        pthread_join(t[i], NULL);
    printf("regs: x18 in %d threads, %llu turns each: %llu turns found another value "
           "(first %#llx)\n",
           THREADS, (unsigned long long)SPINS, (unsigned long long)x18_bad,
           (unsigned long long)x18_seen);

    main_before = tpidr_read();
    for (i = 0; i < THREADS; i++)
        pthread_create(&t[i], NULL, tpidr_thread, (void *)(uintptr_t)(i + 1));
    for (i = 0; i < THREADS; i++)
        pthread_join(t[i], NULL);
    main_after = tpidr_read();
    printf("regs: tpidr_el0 at the start of a thread: %#llx, in main: %#llx then %#llx\n",
           (unsigned long long)tpidr_start, (unsigned long long)main_before,
           (unsigned long long)main_after);
    printf("regs: tpidr_el0 of %d threads over yields and sleeps: %llu reads found "
           "another value\n",
           THREADS, (unsigned long long)tpidr_bad);

    /* Last: a crash here must not hide the lines above. */
    printf("regs: signals while x18 holds another value: start\n");
    signal(SIGUSR1, on_signal);
    pthread_create(&s, NULL, sig_thread, NULL);
    usleep(100000);
    for (i = 0; i < 20; i++) {
        pthread_kill(s, SIGUSR1);
        usleep(20000);
    }
    sig_stop = 1;
    pthread_join(s, NULL);
    printf("regs: signals while x18 holds another value: %d handled, the handler saw "
           "x18 %#llx\n",
           (int)sig_count, (unsigned long long)sig_x18);
    printf("regs: done\n");
    return 0;
}
#else
int main(int argc, char **argv)
{
    if (IsWindows())
        TryNativeArm64(argc, argv);
    printf("regs: skip (not aarch64)\nregs: done\n");
    return 0;
}
#endif
