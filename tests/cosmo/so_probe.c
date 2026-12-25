/*
 * so_probe: a small NIF library of Linux for aarch64 and x86_64, for the
 * loader of c_src/cosmo/beam_com_nif_so.c. On aarch64, each function of
 * the library that the program calls puts other values in x18 and x28,
 * as the code of a compiler for Linux can do. Windows on ARM64 keeps the
 * address of the TEB in x18, and Cosmopolitan keeps its thread pointer in
 * x28. The loader must give both back to the program at each call of the
 * program and at each return to it. On x86_64, the same functions check
 * the shims on each system: the signals of Linux, setjmp(), nftw() and
 * the unwinder.
 *
 * scripts/steps.sh and build.yml build it with the compilers of cosmocc,
 * as a shared object of Linux:
 *
 *   aarch64-linux-cosmo-gcc -O2 -fPIC -shared -nostdlib -nostdinc -o so_probe.so so_probe.c \
 *       -L. -lso_probe_dep '-Wl,-rpath,$ORIGIN'
 *   x86_64-linux-cosmo-gcc -O2 -fPIC -shared -nostdlib -nostdinc -o so_probe_x86_64.so \
 *       so_probe.c -L. -lso_probe_dep_x86_64 '-Wl,-rpath,$ORIGIN'
 *
 * so_probe_dep.c has the commands of the libraries that it needs.
 *
 * tests/programs/so_probe_check.erl loads it in beam.com, and
 * tests/cosmo/nif_so_check.c -w calls the functions of arity 0 with no
 * ERTS (with no ERTS, each function gives its number, and unwind() gives
 * 1 + 10 * Stub + 100 * Kept when each value is right).
 * The functions of the NIF:
 *
 *   regs()          ok, after calls of the program and snprintf() with
 *                   arguments on the stack
 *   threads(N)      {N, Dtors, Onces}: N threads of pthread_create(),
 *                   with a key destructor and pthread_once()
 *   sort(List)      the list of integers, sorted with qsort()
 *   resource()      a new resource; its destructor counts
 *   dtors()         the count of the destructors of the resources
 *   schedule(N)     N, after N calls through enif_schedule_nif()
 *   enif_thread(N)  N, after N threads of enif_thread_create()
 *   jump()          3, after longjmp() to _setjmp(), __sigsetjmp() and
 *                   setjmp(), across frames that use the stack again
 *   sig()           4: a handler of sigaction() and raise(), the handler
 *                   back from sigaction(), and pthread_sigmask() that
 *                   blocks the signal and then lets it come (SIGURG, 23)
 *   walk(Dir)       Files * 10 + Folders of nftw(): the files of 5 bytes
 *   unwind()        {5, Personality, Cleanups, Frames, Stub, Kept}: the
 *                   unwinder calls the personality routine of probe_h()
 *                   (through a slot) and of probe_h2() (with no slot),
 *                   the cleanup of the exception, and the callback of
 *                   _Unwind_Backtrace(). Stub is 1 when the slot holds an
 *                   enter stub, and Kept is 1 when x18 came back after
 *                   each search (Windows on ARM64).
 *   mask()          2: sigsetjmp(env, 1) and siglongjmp() put the mask of
 *                   signals back; _setjmp() and longjmp() do not
 *   deps()          12: the libraries that this library needs, in its
 *                   folder (tests/cosmo/so_probe_dep.c)
 *   dl()            7: dladdr() of this library and of a library that it
 *                   needs, dlopen() of that library by its path (also
 *                   with RTLD_NOLOAD), dlsym() of its names and of the
 *                   names of its library, dlerror() after a failure, and
 *                   dlopen(NULL) with the functions enif_* of the program
 *   raw()           31: raw system calls of Linux (the syscall or svc #0
 *                   instruction), as the backend linux_raw of rustix makes
 *                   them: getpid (1), a number that Linux does not have
 *                   gives -ENOSYS (2), write and close of a pipe (4), the
 *                   bytes of syscall in another instruction (8, x86_64),
 *                   and -EBADF for a bad fd (16). Off Linux, the loader
 *                   runs them (so_raw_trap() of beam_com_nif_so.c).
 *   raw2()          524287 (19 bits): raw system calls of Linux for files,
 *                   folders and pipes, in the current folder: openat,
 *                   write, lseek and read, fstat, newfstatat, statx (or
 *                   ENOSYS), fcntl, flock, faccessat, fgetxattr (an
 *                   error), renameat and renameat2, getrandom,
 *                   clock_gettime, pipe2 with ioctl(FIONREAD), getuid,
 *                   mkdirat and unlinkat, ftruncate and fsync, the
 *                   unlinkat of the file, and access() of glibc.
 *   ep()            9: epoll and eventfd as the I/O driver of Tokio (mio)
 *                   uses them: edge-triggered events of an eventfd and of
 *                   a socket, a wake from another thread, the close of
 *                   the peer, and EPOLL_CTL_DEL. -ENOSYS (of Linux) when
 *                   the system has no epoll (OpenBSD).
 *   ep_raw()        the same with raw system calls, as async-io uses them
 *                   (the backend linux_raw of rustix).
 *   ep2()           4095 (12 bits): more of epoll and eventfd, on TCP
 *                   sockets and between two threads (the comment of
 *                   ep2()).
 *   vm()            127 (7 bits): mappings of 4 GB with PROT_NONE, as
 *                   wasmtime makes them, and munmap() of a part of a
 *                   mapping (the comment of vm()).
 *   net()           4095 (12 bits): the network functions with the numbers
 *                   of Linux (the comment of net()).
 *   tty()           127 (7 bits): the settings of a terminal, and 1 on
 *                   Windows (the comment of tty()).
 *   locks()         7: 4 threads count with a mutex that they take only
 *   mutex()         127: the locks and the condition variables of the
 *                   loader (beam_com_nif_lock.c): the kinds of a mutex (1
 *                   and 2), two threads in turn (4), a queue with 4
 *                   threads (8), a broadcast to 8 threads (16), the timed
 *                   waits (32), and nothing behind the 40 bytes of a mutex
 *                   changes (64)
 *                   when the program has threads, as std::mutex does (the
 *                   comment of locks()).
 *   mem()           {A, B}: two binaries of 65536 bytes "m", with memory
 *                   of the library: of mmap(), and of a raw system call.
 *                   The program can write them to a file (C99 of
 *                   docs/UPSTREAM.md).
 *   certs()         1 when SSL_CERT_FILE names a file of certificates
 *                   (the comment of certs()).
 *   fault()         7: handlers of SIGSEGV and SIGILL that return, the
 *                   address of the fault, and code that the library
 *                   writes (the comment of fault()).
 */
/* The compiler of cosmocc has no headers for Linux: the types come from
 * the compiler. */
typedef __UINT64_TYPE__ uint64_t;
typedef __SIZE_TYPE__ size_t;
#define NULL ((void *)0)

typedef uint64_t term;
typedef void env_t;

/* The functions of the program. */
term enif_make_atom(env_t *, const char *);
term enif_make_int(env_t *, int);
term enif_make_tuple(env_t *, unsigned, ...);
term enif_make_badarg(env_t *);
term enif_make_resource(env_t *, void *);
term enif_make_resource_binary(env_t *, void *, const void *, size_t);
term enif_make_list_from_array(env_t *, const term *, unsigned);
int enif_get_int(env_t *, term, int *);
int enif_get_list_cell(env_t *, term, term *, term *);
int enif_get_list_length(env_t *, term, unsigned *);
void *enif_open_resource_type(env_t *, const char *, const char *, void (*)(env_t *, void *),
                              int, int *);
void *enif_alloc_resource(void *, size_t);
void enif_release_resource(void *);
term enif_schedule_nif(env_t *, const char *, int, term (*)(env_t *, int, const term *), int,
                       const term *);
int enif_thread_create(char *, void **, void *(*)(void *), void *, void *);
int enif_thread_join(void *, void **);
int pthread_create(uint64_t *, const void *, void *(*)(void *), void *);
int pthread_join(uint64_t, void **);
int pthread_key_create(unsigned *, void (*)(void *));
int pthread_key_delete(unsigned);
void *pthread_getspecific(unsigned);
int pthread_mutex_lock(void *);
int pthread_mutex_unlock(void *);
int pthread_mutex_trylock(void *);
int pthread_mutex_timedlock(void *, const long *);
int pthread_mutex_init(void *, const void *);
int pthread_mutex_destroy(void *);
int pthread_mutexattr_init(void *);
int pthread_mutexattr_settype(void *, int);
int pthread_mutexattr_destroy(void *);
int pthread_cond_wait(void *, void *);
int pthread_cond_timedwait(void *, void *, const long *);
int pthread_cond_signal(void *);
int pthread_cond_broadcast(void *);
int clock_gettime(int, long *);
__attribute__((weak)) int __pthread_key_create(unsigned *, void (*)(void *));
int pthread_setspecific(unsigned, const void *);
int pthread_once(int *, void (*)(void));
void qsort(void *, size_t, size_t, int (*)(const void *, const void *));
int snprintf(char *, size_t, const char *, ...);
void *malloc(size_t);
void free(void *);
int usleep(unsigned);
int sched_yield(void);
int _setjmp(long *) __attribute__((returns_twice));
int __sigsetjmp(long *, int) __attribute__((returns_twice));
int setjmp(long *) __attribute__((returns_twice));
void longjmp(long *, int) __attribute__((noreturn));
void siglongjmp(long *, int) __attribute__((noreturn));
void __longjmp_chk(long *, int) __attribute__((noreturn));
/* struct sigaction of glibc and musl. */
struct lsigaction {
    void *handler;
    uint64_t mask[16];
    int flags;
    void (*restorer)(void);
};
int sigaction(int, const struct lsigaction *, struct lsigaction *);
int raise(int);
int sigemptyset(uint64_t *);
int sigaddset(uint64_t *, int);
int pthread_sigmask(int, const uint64_t *, uint64_t *);
struct FTW {
    int base, level;
};
int nftw(const char *, int (*)(const char *, const void *, int, struct FTW *), int, int);
struct bin {
    size_t size;
    unsigned char *data;
    void *ref_bin, *spare[2];
};
int enif_inspect_binary(env_t *, term, struct bin *);
/* tests/cosmo/so_probe_dep.c: the library that this library needs. */
extern int dep_ready, dep_count;
extern __thread int dep_tls;
int *dep_tls_ptr_get(void);
int *dep_shared_addr(void);
extern int dep_unique, dep_shared;
/* The copy of the NIF of a unique object of so_probe_dep.c: the copy of
 * the library wins. It has its own section, so the slot of the
 * personality routine stays at the start of .data of this file: the
 * linker of aarch64 drops the offset of a local name in a GOT entry. */
__asm__(".pushsection .data.dep_shared,\"aw\",%progbits\n\t.balign 4\n\t"
        ".globl dep_shared\n\t.type dep_shared, %gnu_unique_object\n\t.size dep_shared, 4\n"
        "dep_shared:\n\t.int 99\n\t.popsection");
int dep_add(int, int);
int dep_call(int (*)(int), int);
int dep_format(char *, size_t, int);
int dep_mul(int, int);
int *dep_count_addr(void);
int dep_tls_get(void);
int _Unwind_RaiseException(void *);
void _Unwind_DeleteException(void *);
int _Unwind_Backtrace(int (*)(void *, void *), void *);
/* tests/cosmo/nif_so_check.c: x18 as the program sees it, or 0 when x28
 * is not the thread pointer of the program. beam.com has none. */
__attribute__((weak)) uint64_t bcn_probe_x18(void);

/* Other values in x18 and x28 (aarch64), as the code of the library can
 * have them. The compiler keeps x28 for the caller, and the program
 * cannot rely on x18. */
#if defined(__aarch64__)
#define CLOBBER()                                                                                  \
    __asm__ volatile("mov x18, #0x5a5a\n\tmov x28, #0x7777" ::: "x18", "x28", "memory")
#else
#define CLOBBER() __asm__ volatile("" ::: "memory")
#endif

/* Gives V with other values in x18 and x28. The program must put back its
 * own values after each return from the library, also when the last call
 * of the function went to the program through a stub. */
#define RET(V)                                                                                     \
    do {                                                                                           \
        __typeof__(V) ret_ = (V);                                                                  \
        CLOBBER();                                                                                 \
        return ret_;                                                                               \
    } while (0)

static int atomic_add(int *p, int v)
{
    return __atomic_add_fetch(p, v, __ATOMIC_SEQ_CST);
}

/* 1 when snprintf() with 11 arguments, 3 of them on the stack, works:
 * the stub goes through bcn_so_tramp_va. */
static int printf_ok(void)
{
    static const char want[] = "1 2 3 4 5 6 7 8";
    char b[32];
    size_t i;
    CLOBBER();
    if (snprintf(b, sizeof(b), "%d %d %d %d %d %d %d %d", 1, 2, 3, 4, 5, 6, 7, 8) != 15)
        return 0;
    for (i = 0; i < sizeof(want); i++)
        if (b[i] != want[i])
            return 0;
    return 1;
}

static term regs(env_t *env, int argc, const term *argv)
{
    uint64_t seen = 0;
    int ok;
    (void)argc, (void)argv;
    CLOBBER();
    if (bcn_probe_x18)
        seen = bcn_probe_x18();
    CLOBBER();
    sched_yield();
    CLOBBER();
    usleep(100);
    CLOBBER();
    ok = printf_ok();
    if (!env)
        RET(ok ? seen : 0);
    RET(enif_make_atom(env, ok ? "ok" : "bad_snprintf"));
}

static unsigned key;
static int key_ok, once = 0, onces, dtors_key;

static void key_dtor(void *p)
{
    CLOBBER();
    if (p)
        atomic_add(&dtors_key, 1);
    CLOBBER(); /* the last step: no call after it */
}

static void once_init(void)
{
    CLOBBER();
    atomic_add(&onces, 1);
    CLOBBER(); /* the last step: no call after it */
}

static void *thread_main(void *arg)
{
    /* A variadic call at the top of the stack of the thread. */
    if (!printf_ok())
        RET(NULL);
    CLOBBER();
    pthread_once(&once, once_init);
    CLOBBER();
    usleep(1000);
    CLOBBER();
    if (key_ok)
        pthread_setspecific(key, arg);
    RET(arg);
}

static term threads(env_t *env, int argc, const term *argv)
{
    uint64_t t[64];
    int n, i, made = 0;
    (void)argc;
    if (!enif_get_int(env, argv[0], &n) || n < 1 || n > 64)
        RET(enif_make_badarg(env));
    CLOBBER();
    if (!key_ok)
        key_ok = !pthread_key_create(&key, key_dtor);
    for (i = 0; i < n; i++)
        if (!pthread_create(&t[made], NULL, thread_main, &t[i]))
            made++;
    CLOBBER();
    for (i = 0; i < made; i++)
        pthread_join(t[i], NULL);
    RET(enif_make_tuple(env, 3, enif_make_int(env, made),
                           enif_make_int(env, __atomic_load_n(&dtors_key, __ATOMIC_SEQ_CST)),
                           enif_make_int(env, onces)));
}

/* std::mutex, std::shared_ptr and the other parts of C++ in a library that
 * GCC built for a glibc before 2.34 (for example libvips of vix): the
 * library takes a lock only when the weak name __pthread_key_create has an
 * address. The bits: the name has an address (1), the function makes a key
 * (2), and no count of the 4 threads is lost (4). */
#define LOCK_THREADS 4
#define LOCK_COUNTS 50000
static uint64_t lock_mutex[6]; /* pthread_mutex_t: 40 bytes (x86_64), 48 (aarch64) */
static volatile int lock_count;

static void *lock_main(void *arg)
{
    int i;
    for (i = 0; i < LOCK_COUNTS; i++) {
        if (__pthread_key_create)
            pthread_mutex_lock(lock_mutex);
        lock_count = lock_count + 1;
        if (__pthread_key_create)
            pthread_mutex_unlock(lock_mutex);
    }
    RET(arg);
}

static term locks(env_t *env, int argc, const term *argv)
{
    uint64_t t[LOCK_THREADS];
    unsigned k;
    int i, made = 0, ok = 0;
    (void)argc, (void)argv;
    if (__pthread_key_create) {
        ok |= 1;
        if (!__pthread_key_create(&k, NULL)) {
            if (!pthread_setspecific(k, &ok) && pthread_getspecific(k) == &ok)
                ok |= 2;
            pthread_key_delete(k);
        }
    }
    lock_count = 0;
    for (i = 0; i < LOCK_THREADS; i++)
        if (!pthread_create(&t[made], NULL, lock_main, NULL))
            made++;
    for (i = 0; i < made; i++)
        pthread_join(t[i], NULL);
    if (made == LOCK_THREADS && lock_count == LOCK_THREADS * LOCK_COUNTS)
        ok |= 4;
    RET(env ? enif_make_int(env, ok) : (term)ok);
}

/* mutex(): a mutex of 40 bytes (glibc for x86_64, and musl) and a condition
 * variable of 48 bytes, with a mark behind each of them. */
#define MARK 0x4d41524b4d41524bul
static struct {
    uint64_t m[5], mark1, r[5], mark2, c[6], mark3, c2[6], mark4;
} mu = { .mark1 = MARK, .r = { 0, 0, 1 /* recursive */ }, .mark2 = MARK, .mark3 = MARK, .mark4 = MARK };
static int mu_turn, mu_queue, mu_taken, mu_end, mu_waits, mu_go;

static void *mu_try(void *arg)
{
    RET((void *)(long)pthread_mutex_trylock(arg));
}

/* The value of trylock() in another thread. */
static long mu_other(void *m)
{
    uint64_t t;
    void *r = NULL;
    if (pthread_create(&t, NULL, mu_try, m) || pthread_join(t, &r))
        return -1;
    return (long)r;
}

/* Two threads, each one waits for its turn. */
static void *mu_pong(void *arg)
{
    int me = (int)(long)arg, i;
    for (i = 0; i < 3000; i++) {
        pthread_mutex_lock(mu.m);
        while (mu_turn != me)
            pthread_cond_wait(mu.c, mu.m);
        mu_turn = !me;
        pthread_cond_signal(mu.c);
        pthread_mutex_unlock(mu.m);
        CLOBBER();
    }
    RET(NULL);
}

/* A worker of a queue: one signal for each item. */
static void *mu_worker(void *arg)
{
    pthread_mutex_lock(mu.m);
    for (;;) {
        while (!mu_queue && !mu_end)
            pthread_cond_wait(mu.c, mu.m);
        if (!mu_queue)
            break;
        mu_queue--;
        mu_taken++;
        pthread_cond_signal(mu.c2);
    }
    pthread_mutex_unlock(mu.m);
    RET(arg);
}

static void *mu_waiter(void *arg)
{
    pthread_mutex_lock(mu.m);
    mu_waits++;
    pthread_cond_signal(mu.c2);
    while (!mu_go)
        pthread_cond_wait(mu.c, mu.m);
    mu_waits--;
    pthread_mutex_unlock(mu.m);
    RET(arg);
}

/* The time in MS milliseconds, for a timed wait. */
static void mu_at(long *t, int ms)
{
    clock_gettime(0, t);
    t[1] += (long)ms * 1000000;
    t[0] += t[1] / 1000000000;
    t[1] %= 1000000000;
}

static int mu_after(const long *t)
{
    long now[2];
    clock_gettime(0, now);
    return now[0] > t[0] || (now[0] == t[0] && now[1] >= t[1]);
}

static term mutex(env_t *env, int argc, const term *argv)
{
    uint64_t t[8], e[6] = { 0, 0, 0, 0, 0, MARK }, a[2] = { 0, MARK };
    long at[2];
    int ok = 0, i, n, r;
    (void)argc, (void)argv;
    /* 1: the recursive mutex, with the static initializer of glibc */
    if (!pthread_mutex_lock(mu.r) && !pthread_mutex_lock(mu.r) && !pthread_mutex_trylock(mu.r) &&
        mu_other(mu.r) == 16 /* EBUSY */ && !pthread_mutex_unlock(mu.r) &&
        !pthread_mutex_unlock(mu.r) && mu_other(mu.r) == 16 && !pthread_mutex_unlock(mu.r) &&
        pthread_mutex_unlock(mu.r) == 1 /* EPERM */)
        ok |= 1;
    /* 2: a mutex with an error check, and a normal one */
    pthread_mutexattr_init(a);
    pthread_mutexattr_settype(a, 2);
    if (!pthread_mutex_init(e, a) && !pthread_mutex_lock(e) &&
        pthread_mutex_lock(e) == 35 /* EDEADLK */ && !pthread_mutex_unlock(e) &&
        pthread_mutex_unlock(e) == 1 && !pthread_mutex_destroy(e) && !pthread_mutex_init(e, NULL) &&
        !pthread_mutex_lock(e) && pthread_mutex_trylock(e) == 16 && !pthread_mutex_unlock(e) &&
        !pthread_mutex_destroy(e))
        ok |= 2;
    pthread_mutexattr_destroy(a);
    /* 4: two threads, one after the other */
    mu_turn = 0;
    for (i = n = 0; i < 2; i++)
        n += !pthread_create(&t[i], NULL, mu_pong, (void *)(long)i);
    if (n == 2 && !pthread_join(t[0], NULL) && !pthread_join(t[1], NULL))
        ok |= 4;
    /* 8: no signal is lost, with 4 threads that wait for items */
    mu_queue = mu_taken = mu_end = 0;
    for (i = n = 0; i < 4; i++)
        n += !pthread_create(&t[n], NULL, mu_worker, NULL);
    pthread_mutex_lock(mu.m);
    for (i = 0; i < 3000; i++) {
        mu_queue++;
        pthread_cond_signal(mu.c);
        while (mu_queue > 2)
            pthread_cond_wait(mu.c2, mu.m);
    }
    while (mu_queue)
        pthread_cond_wait(mu.c2, mu.m);
    mu_end = 1;
    pthread_cond_broadcast(mu.c);
    pthread_mutex_unlock(mu.m);
    for (i = 0; i < n; i++)
        pthread_join(t[i], NULL);
    if (mu_taken == 3000)
        ok |= 8;
    /* 16: a broadcast wakes each thread */
    mu_waits = mu_go = 0;
    for (i = n = 0; i < 8; i++)
        n += !pthread_create(&t[n], NULL, mu_waiter, NULL);
    pthread_mutex_lock(mu.m);
    while (mu_waits < n)
        pthread_cond_wait(mu.c2, mu.m);
    mu_go = 1;
    pthread_cond_broadcast(mu.c);
    pthread_mutex_unlock(mu.m);
    for (i = 0; i < n; i++)
        pthread_join(t[i], NULL);
    if (!mu_waits)
        ok |= 16;
    /* 32: the timed waits end after their time (ETIMEDOUT) */
    pthread_mutex_lock(mu.m);
    mu_at(at, 20);
    while (!(r = pthread_cond_timedwait(mu.c, mu.m, at)))
        ;
    if (r == 110 && mu_after(at)) {
        mu_at(at, 20);
        if (pthread_mutex_timedlock(mu.m, at) == 110 && mu_after(at))
            ok |= 32;
    }
    pthread_mutex_unlock(mu.m);
    /* 64: nothing wrote behind a mutex or a condition variable */
    if (mu.mark1 == MARK && mu.mark2 == MARK && mu.mark3 == MARK && mu.mark4 == MARK &&
        e[5] == MARK && a[1] == MARK)
        ok |= 64;
    RET(env ? enif_make_int(env, ok) : (term)ok);
}

static int cmp(const void *a, const void *b)
{
    int x = *(const int *)a, y = *(const int *)b;
    CLOBBER();
    RET(x < y ? -1 : x > y);
}

static term sort(env_t *env, int argc, const term *argv)
{
    unsigned n, i;
    term list = argv[0], head, *out;
    int *v;
    (void)argc;
    if (!enif_get_list_length(env, list, &n) || n > 100000)
        RET(enif_make_badarg(env));
    v = malloc((n ? n : 1) * sizeof(*v));
    out = malloc((n ? n : 1) * sizeof(*out));
    if (!v || !out) {
        free(v);
        free(out);
        RET(enif_make_badarg(env));
    }
    for (i = 0; i < n && enif_get_list_cell(env, list, &head, &list); i++)
        if (!enif_get_int(env, head, &v[i]))
            break;
    if (i < n) {
        free(v);
        free(out);
        RET(enif_make_badarg(env));
    }
    qsort(v, n, sizeof(*v), cmp);
    for (i = 0; i < n; i++)
        out[i] = enif_make_int(env, v[i]);
    list = enif_make_list_from_array(env, out, n);
    free(v);
    free(out);
    RET(list);
}

static void *rtype;
static int dtors_res;

static void res_dtor(env_t *env, void *obj)
{
    (void)env, (void)obj;
    CLOBBER();
    atomic_add(&dtors_res, 1);
    CLOBBER(); /* the last step: no call after it */
}

static term resource(env_t *env, int argc, const term *argv)
{
    void *r;
    term t;
    (void)argc, (void)argv;
    if (!rtype || !(r = enif_alloc_resource(rtype, 16)))
        RET(enif_make_badarg(env));
    t = enif_make_resource(env, r);
    enif_release_resource(r);
    CLOBBER();
    RET(t);
}

static term dtors(env_t *env, int argc, const term *argv)
{
    (void)argc, (void)argv;
    RET(enif_make_int(env, __atomic_load_n(&dtors_res, __ATOMIC_SEQ_CST)));
}

static term step(env_t *env, int argc, const term *argv)
{
    int n, done;
    term next[2];
    (void)argc;
    CLOBBER();
    if (!enif_get_int(env, argv[0], &n) || !enif_get_int(env, argv[1], &done))
        RET(enif_make_badarg(env));
    if (done >= n)
        RET(enif_make_int(env, done));
    next[0] = argv[0];
    next[1] = enif_make_int(env, done + 1);
    RET(enif_schedule_nif(env, "schedule", 0, step, 2, next));
}

static term schedule(env_t *env, int argc, const term *argv)
{
    term args[2];
    (void)argc;
    args[0] = argv[0];
    args[1] = enif_make_int(env, 0);
    RET(enif_schedule_nif(env, "schedule", 0, step, 2, args));
}

static int ethreads;

static void *ethread_main(void *arg)
{
    CLOBBER();
    usleep(1000);
    atomic_add(&ethreads, 1);
    RET(arg);
}

static term enif_thread(env_t *env, int argc, const term *argv)
{
    void *t[64];
    int n, i, made = 0;
    (void)argc;
    if (!enif_get_int(env, argv[0], &n) || n < 1 || n > 64)
        RET(enif_make_badarg(env));
    __atomic_store_n(&ethreads, 0, __ATOMIC_SEQ_CST);
    for (i = 0; i < n; i++)
        if (!enif_thread_create("so_probe", &t[made], ethread_main, NULL, NULL))
            made++;
    for (i = 0; i < made; i++)
        enif_thread_join(t[i], NULL);
    CLOBBER();
    RET(enif_make_int(env, __atomic_load_n(&ethreads, __ATOMIC_SEQ_CST)));
}

static int load(env_t *env, void **priv, term info)
{
    (void)priv, (void)info;
    CLOBBER();
    rtype = enif_open_resource_type(env, NULL, "probe", res_dtor, 1, NULL);
    RET(rtype ? 0 : 1);
}

/* setjmp() and longjmp(): each longjmp() goes back across frames that
 * write the stack where the frame of a trampoline was. */
static long jb[64] __attribute__((aligned(16)));

__attribute__((noinline)) static int deep(int n, int how)
{
    volatile char buf[512];
    int i;
    for (i = 0; i < 512; i++)
        buf[i] = (char)(0x41 + n);
    CLOBBER();
    if (n == 0) {
        if (how == 0)
            longjmp(jb, 1);
        if (how == 1)
            siglongjmp(jb, 2);
        __longjmp_chk(jb, 0); /* setjmp() gives 1 */
    }
    return deep(n - 1, how) + buf[0];
}

static term jump(env_t *env, int argc, const term *argv)
{
    volatile int ok = 0;
    int r;
    (void)argc, (void)argv;
    if (!(r = _setjmp(jb)))
        deep(4, 0);
    else if (r == 1)
        ok++;
    if (!(r = __sigsetjmp(jb, 1)))
        deep(4, 1);
    else if (r == 2)
        ok++;
    if (!(r = setjmp(jb)))
        deep(4, 2);
    else if (r == 1)
        ok++;
    RET(env ? enif_make_int(env, ok) : (term)ok);
}

/* The signals of Linux: SIGURG (23) does nothing by default. */
static volatile int sig_hits, sig_num;

static void on_sig(int s, void *si, void *ctx)
{
    (void)si, (void)ctx;
    CLOBBER();
    sig_num = s;
    sig_hits++;
    CLOBBER(); /* the last step: no call after it */
}

static term sig(env_t *env, int argc, const term *argv)
{
    struct lsigaction a, old, q;
    uint64_t set[16], prev[16];
    int ok = 0, i;
    (void)argc, (void)argv;
    a.handler = (void *)on_sig;
    for (i = 0; i < 16; i++)
        a.mask[i] = 0;
    a.flags = 4; /* SA_SIGINFO */
    a.restorer = NULL;
    if (sigaction(23, &a, &old))
        RET(env ? enif_make_int(env, -1) : (term)-1);
    sig_hits = 0;
    raise(23);
    if (sig_hits == 1 && sig_num == 23)
        ok++;
    if (!sigaction(23, NULL, &q) && q.handler == (void *)on_sig && (q.flags & 4))
        ok++;
    sigemptyset(set);
    sigaddset(set, 23);
    pthread_sigmask(0, set, prev); /* SIG_BLOCK */
    sig_hits = 0;
    raise(23);
    if (sig_hits == 0)
        ok++;
    pthread_sigmask(2, prev, NULL); /* SIG_SETMASK: the signal comes */
    if (sig_hits == 1)
        ok++;
    sigaction(23, &old, NULL);
    RET(env ? enif_make_int(env, ok) : (term)ok);
}

/* nftw(): FTW_F is 0 and FTW_D is 1 on Linux, and st_size is at the
 * offset 48 of the struct stat of Linux for aarch64 and x86_64. */
static int walk_files, walk_dirs;

static int on_walk(const char *path, const void *st, int type, struct FTW *f)
{
    (void)path, (void)f;
    CLOBBER();
    if (type == 0 && *(const long *)((const char *)st + 48) == 5)
        walk_files++;
    if (type == 1)
        walk_dirs++;
    RET(0);
}

static term walk(env_t *env, int argc, const term *argv)
{
    struct bin b;
    char path[1024];
    size_t i;
    (void)argc;
    if (!enif_inspect_binary(env, argv[0], &b) || b.size >= sizeof(path))
        RET(enif_make_badarg(env));
    for (i = 0; i < b.size; i++)
        path[i] = (char)b.data[i];
    path[b.size] = 0;
    walk_files = walk_dirs = 0;
    if (nftw(path, on_walk, 8, 1) != 0) /* FTW_PHYS */
        RET(enif_make_int(env, -1));
    RET(enif_make_int(env, walk_files * 10 + walk_dirs));
}

/* The unwinder: probe_h() has the personality routine
 * probe_personality() through the slot DW.ref.probe_personality, as the
 * compilers make it. raise_it() starts the search for a handler, which
 * finds none: _Unwind_RaiseException() gives _URC_END_OF_STACK (5). */
struct uexc {
    uint64_t cls;
    void (*cleanup)(int, struct uexc *);
    uint64_t p1, p2;
} __attribute__((aligned(16)));
static struct uexc probe_exc;
static int pers_calls, cleanups;

__attribute__((used)) static int probe_personality(int version, int actions, uint64_t cls,
                                                    void *exc, void *ctx)
{
    (void)version, (void)actions, (void)cls, (void)exc, (void)ctx;
    CLOBBER();
    atomic_add(&pers_calls, 1);
    RET(8); /* _URC_CONTINUE_UNWIND */
}

static void probe_cleanup(int reason, struct uexc *e)
{
    (void)reason, (void)e;
    CLOBBER();
    atomic_add(&cleanups, 1);
    CLOBBER(); /* the last step: no call after it */
}

/* 1 when x18 after the search had another value than the value of the
 * personality routine (aarch64): the routine ran through an enter stub,
 * which put x18 back. */
static int x18_kept = 1;

__attribute__((used, noinline)) static int raise_it(void)
{
    int r;
    probe_exc.cls = 0x50524f4245000000ull; /* "PROBE" */
    probe_exc.cleanup = probe_cleanup;
    CLOBBER();
    r = _Unwind_RaiseException(&probe_exc);
#if defined(__aarch64__)
    {
        uint64_t x18;
        __asm__ volatile("mov %0, x18" : "=r"(x18));
        if (x18 == 0x5a5a)
            x18_kept = 0;
    }
#else
    x18_kept = 0;
#endif
    return r;
}

int probe_h(void), probe_h2(void);
#if defined(__aarch64__)
__asm__(".text\n"
        ".p2align 2\n"
        ".type probe_h, %function\n"
        "probe_h:\n"
        "\t.cfi_startproc\n"
        "\t.cfi_personality 0x9b, DW.ref.probe_personality\n"
        "\tstp x29, x30, [sp, #-16]!\n"
        "\t.cfi_def_cfa_offset 16\n"
        "\t.cfi_offset x29, -16\n"
        "\t.cfi_offset x30, -8\n"
        "\tmov x29, sp\n"
        "\tbl raise_it\n"
        "\tldp x29, x30, [sp], #16\n"
        "\t.cfi_restore x29\n"
        "\t.cfi_restore x30\n"
        "\t.cfi_def_cfa_offset 0\n"
        "\tret\n"
        "\t.cfi_endproc\n"
        ".size probe_h, .-probe_h\n"
        /* probe_h2: the CIE has the address of the routine itself
         * (DW_EH_PE_pcrel | DW_EH_PE_sdata4), with no slot. */
        ".p2align 2\n"
        ".type probe_h2, %function\n"
        "probe_h2:\n"
        "\t.cfi_startproc\n"
        "\t.cfi_personality 0x1b, probe_personality\n"
        "\tstp x29, x30, [sp, #-16]!\n"
        "\t.cfi_def_cfa_offset 16\n"
        "\t.cfi_offset x29, -16\n"
        "\t.cfi_offset x30, -8\n"
        "\tmov x29, sp\n"
        "\tbl raise_it\n"
        "\tldp x29, x30, [sp], #16\n"
        "\t.cfi_restore x29\n"
        "\t.cfi_restore x30\n"
        "\t.cfi_def_cfa_offset 0\n"
        "\tret\n"
        "\t.cfi_endproc\n"
        ".size probe_h2, .-probe_h2\n"
        ".data\n"
        ".p2align 3\n"
        "DW.ref.probe_personality:\n"
        "\t.xword probe_personality\n"
        ".text\n");
#else
__asm__(".text\n"
        ".p2align 4\n"
        ".type probe_h, @function\n"
        "probe_h:\n"
        "\t.cfi_startproc\n"
        "\t.cfi_personality 0x9b, DW.ref.probe_personality\n"
        "\tpush %rbp\n"
        "\t.cfi_def_cfa_offset 16\n"
        "\t.cfi_offset %rbp, -16\n"
        "\tmov %rsp, %rbp\n"
        "\t.cfi_def_cfa_register %rbp\n"
        "\tcall raise_it\n"
        "\tpop %rbp\n"
        "\t.cfi_def_cfa %rsp, 8\n"
        "\tret\n"
        "\t.cfi_endproc\n"
        ".size probe_h, .-probe_h\n"
        ".p2align 4\n"
        ".type probe_h2, @function\n"
        "probe_h2:\n"
        "\t.cfi_startproc\n"
        "\t.cfi_personality 0x1b, probe_personality\n"
        "\tpush %rbp\n"
        "\t.cfi_def_cfa_offset 16\n"
        "\t.cfi_offset %rbp, -16\n"
        "\tmov %rsp, %rbp\n"
        "\t.cfi_def_cfa_register %rbp\n"
        "\tcall raise_it\n"
        "\tpop %rbp\n"
        "\t.cfi_def_cfa %rsp, 8\n"
        "\tret\n"
        "\t.cfi_endproc\n"
        ".size probe_h2, .-probe_h2\n"
        ".data\n"
        ".p2align 3\n"
        "DW.ref.probe_personality:\n"
        "\t.quad probe_personality\n"
        ".text\n");
#endif

static int trace(void *ctx, void *arg)
{
    (void)ctx;
    CLOBBER();
    (*(int *)arg)++;
    RET(0); /* _URC_NO_REASON */
}

/* The slot of the personality routine: on Windows, the loader puts an
 * enter stub there. */
extern void *const probe_slot __asm__("DW.ref.probe_personality");

static term unwind(env_t *env, int argc, const term *argv)
{
    int r, r2, n = 0, stub = probe_slot != (void *)probe_personality;
    (void)argc, (void)argv;
    pers_calls = cleanups = 0;
    x18_kept = 1;
    r = probe_h();
    r2 = probe_h2();
    _Unwind_DeleteException(&probe_exc);
    _Unwind_Backtrace(trace, &n);
    if (r2 != 5)
        r = r2;
    if (!env)
        RET(r == 5 && pers_calls >= 2 && cleanups == 1 && n >= 2
                   ? 1 + 10 * (term)stub + 100 * (term)x18_kept
                   : (term)r * 1000000 + (term)pers_calls * 10000 + (term)cleanups * 100 +
                         (term)(n > 99 ? 99 : n));
    RET(enif_make_tuple(env, 6, enif_make_int(env, r), enif_make_int(env, pers_calls),
                           enif_make_int(env, cleanups), enif_make_int(env, n),
                           enif_make_int(env, stub), enif_make_int(env, x18_kept)));
}

/* sigsetjmp(env, 1) saves the mask of signals, and siglongjmp() puts it
 * back. _setjmp() saves no mask, so longjmp() keeps the blocked signal.
 * Gives 2. */
static term mask(env_t *env, int argc, const term *argv)
{
    uint64_t set[16], old[16], cur[16];
    volatile int ok = 0;
    int r;
    (void)argc, (void)argv;
    sigemptyset(set);
    pthread_sigmask(2, set, old); /* SIG_SETMASK: no signal blocked */
    if (!(r = __sigsetjmp(jb, 1))) {
        sigaddset(set, 23);
        pthread_sigmask(0, set, NULL); /* SIG_BLOCK of SIGURG */
        deep(4, 1);                    /* siglongjmp(jb, 2) */
    }
    pthread_sigmask(0, NULL, cur);
    if (r == 2 && !(cur[0] >> 22 & 1))
        ok++;
    sigemptyset(set);
    if (!(r = _setjmp(jb))) {
        sigaddset(set, 23);
        pthread_sigmask(0, set, NULL);
        deep(4, 0); /* longjmp(jb, 1) */
    }
    pthread_sigmask(0, NULL, cur);
    if (r == 1 && (cur[0] >> 22 & 1))
        ok++;
    pthread_sigmask(2, old, NULL);
    RET(env ? enif_make_int(env, ok) : (term)ok);
}

/* The libraries that this library needs (so_probe_dep.c): their
 * constructor, functions in both directions, data, thread-local data, and
 * a library of a library. A pointer in .tdata of a library has its value
 * after the relocations, in this thread and in a new thread. A unique
 * object of a library is one object. Gives 12. */
static int twice(int x)
{
    return 2 * x;
}

static void *tls_ptr_main(void *arg)
{
    *(int *)arg = dep_tls_ptr_get() == &dep_count;
    RET(NULL);
}

static term deps(env_t *env, int argc, const term *argv)
{
    char b[16];
    int ok = 0;
    (void)argc, (void)argv;
    if (dep_ready == 42)
        ok++;
    if (dep_add(40, 2) == 42)
        ok++;
    if (dep_call(twice, 20) == 41)
        ok++;
    if (dep_format(b, sizeof(b), 5) == 5 && b[0] == 'd' && b[4] == '5' && !b[5])
        ok++;
    if (dep_mul(6, 7) == 42)
        ok++;
    if (dep_count_addr() == &dep_count)
        ok++;
    if (dep_tls == 7 || dep_tls == 9)
        ok++;
    dep_tls = 9;
    if (dep_tls_get() == 9)
        ok++;
    if (dep_tls_ptr_get() == &dep_count)
        ok++;
    {
        uint64_t t;
        int in_thread = 0;
        if (!pthread_create(&t, NULL, tls_ptr_main, &in_thread)) {
            pthread_join(t, NULL);
            ok += in_thread;
        }
    }
    if (dep_unique == 5)
        ok++;
    if (&dep_shared == dep_shared_addr() && dep_shared == 6)
        ok++;
    RET(env ? enif_make_int(env, ok) : (term)ok);
}

/* The functions of libdl, and the Dl_info of glibc and musl. */
void *dlopen(const char *, int);
void *dlsym(void *, const char *);
char *dlerror(void);
struct dl_info {
    const char *fname;
    void *fbase;
    const char *sname;
    void *saddr;
};
int dladdr(const void *, struct dl_info *);
#define RTLD_NOW 2
#define RTLD_NOLOAD 4
#if defined(__x86_64__)
#define SO_SFX "_x86_64"
#else
#define SO_SFX ""
#endif

static int ends_with(const char *s, const char *end)
{
    size_t n = 0, m = 0;
    while (s[n])
        n++;
    while (end[m])
        m++;
    if (n < m)
        return 0;
    for (; m > 0; m--, n--)
        if (s[n - 1] != end[m - 1])
            return 0;
    return 1;
}

/* The path of the library NAME in the folder of FILE, as the loader
 * makes it for a library that a library needs: the folder, "/" and NAME. */
static void in_folder(char *out, size_t size, const char *file, const char *name)
{
    size_t i, sep = 0;
    int found = 0;
    for (i = 0; file[i]; i++)
        if (file[i] == '/' || file[i] == '\\')
            sep = i, found = 1;
    if (found)
        snprintf(out, size, "%.*s/%s", (int)sep, file, name);
    else
        snprintf(out, size, "./%s", name);
}

static term dl(env_t *env, int argc, const term *argv)
{
    struct dl_info info;
    char path[4096];
    void *h = NULL, *self;
    int ok = 0, (*add)(int, int) = NULL, (*mul)(int, int) = NULL;
    (void)argc, (void)argv;
    /* dladdr() of a function of this library: its path and its base. */
    if (dladdr((const void *)deps, &info) && info.fname && info.fbase &&
        ends_with(info.fname, "so_probe" SO_SFX ".so")) {
        ok++;
        in_folder(path, sizeof(path), info.fname, "libso_probe_dep" SO_SFX ".so");
        /* dlopen() of the library that this library needs: the same
         * library, once for each path. */
        h = dlopen(path, RTLD_NOW);
        if (h && dlopen(path, RTLD_NOW | RTLD_NOLOAD) == h)
            ok++;
    }
    /* dlsym() of a name of the library, and of a name of its library. */
    if (h) {
        add = (int (*)(int, int))dlsym(h, "dep_add");
        mul = (int (*)(int, int))dlsym(h, "dep2_mul");
    }
    if (add && add(40, 2) == 42 && mul && mul(6, 7) == 42)
        ok++;
    /* dladdr() of a function of that library. */
    if (add && dladdr((const void *)add, &info) && info.fname &&
        ends_with(info.fname, "libso_probe_dep" SO_SFX ".so"))
        ok++;
    /* A name that is not there: NULL, and dlerror() one time. */
    if (h && !dlsym(h, "dep_none") && dlerror() && !dlerror())
        ok++;
    /* A file that is not there, and a name with no slash: NULL, and an
     * error. */
    in_folder(path, sizeof(path), "x/so_probe.so", "libso_probe_none.so");
    if (!dlopen(path, RTLD_NOW) && dlerror() && !dlopen("libso_probe_none.so", RTLD_NOW) &&
        dlerror())
        ok++;
    /* dlopen(NULL): the program, with the functions enif_* only. */
    self = dlopen(NULL, RTLD_NOW);
    if (self && dlsym(self, "enif_make_int") && !dlsym(self, "dep_add"))
        ok++;
    RET(env ? enif_make_int(env, ok) : (term)ok);
}

/* ErlNifFunc and ErlNifEntry of erl_nif.h, NIF 2.16. */
struct func {
    const char *name;
    unsigned arity;
    term (*fptr)(env_t *, int, const term *);
    unsigned flags;
};
/* A raw system call of Linux with three arguments. */
static long raw3(long nr, long a, long b, long c)
{
#if defined(__x86_64__)
    long r;
    __asm__ volatile("syscall"
                     : "=a"(r)
                     : "a"(nr), "D"(a), "S"(b), "d"(c)
                     : "rcx", "r11", "memory");
    return r;
#else
    register long x8 __asm__("x8") = nr;
    register long x0 __asm__("x0") = a;
    register long x1 __asm__("x1") = b;
    register long x2 __asm__("x2") = c;
    __asm__ volatile("svc #0" : "+r"(x0) : "r"(x8), "r"(x1), "r"(x2) : "memory");
    return x0;
#endif
}

/* An instruction with the bytes of syscall (0f 05) in its value: the
 * loader must not change it. */
static long raw_bytes(void)
{
#if defined(__x86_64__)
    long r;
    __asm__ volatile("mov $0x050f, %%eax" : "=a"(r));
    return r & 0xffff;
#else
    return 0x050f;
#endif
}

int getpid(void);
int pipe(int *);
long read(int, void *, size_t);
int close(int);

/* A raw system call of Linux with six arguments. */
static long raw6(long nr, long a, long b, long c, long d, long e, long f)
{
#if defined(__x86_64__)
    long r;
    register long r10 __asm__("r10") = d;
    register long r8 __asm__("r8") = e;
    register long r9 __asm__("r9") = f;
    __asm__ volatile("syscall"
                     : "=a"(r)
                     : "a"(nr), "D"(a), "S"(b), "d"(c), "r"(r10), "r"(r8), "r"(r9)
                     : "rcx", "r11", "memory");
    return r;
#else
    register long x8 __asm__("x8") = nr;
    register long x0 __asm__("x0") = a;
    register long x1 __asm__("x1") = b;
    register long x2 __asm__("x2") = c;
    register long x3 __asm__("x3") = d;
    register long x4 __asm__("x4") = e;
    register long x5 __asm__("x5") = f;
    __asm__ volatile("svc #0"
                     : "+r"(x0)
                     : "r"(x8), "r"(x1), "r"(x2), "r"(x3), "r"(x4), "r"(x5)
                     : "memory");
    return x0;
#endif
}

/* The numbers of the system calls of Linux. */
#if defined(__x86_64__)
#define NR_READ 0
#define NR_WRITE 1
#define NR_CLOSE 3
#define NR_FSTAT 5
#define NR_LSEEK 8
#define NR_IOCTL 16
#define NR_FCNTL 72
#define NR_FLOCK 73
#define NR_FSYNC 74
#define NR_FTRUNCATE 77
#define NR_GETUID 102
#define NR_FGETXATTR 193
#define NR_CLOCK_GETTIME 228
#define NR_OPENAT 257
#define NR_MKDIRAT 258
#define NR_FSTATAT 262
#define NR_UNLINKAT 263
#define NR_RENAMEAT 264
#define NR_FACCESSAT 269
#define NR_PIPE2 293
#define NR_RENAMEAT2 316
#define NR_GETRANDOM 318
#define NR_STATX 332
#else
#define NR_READ 63
#define NR_WRITE 64
#define NR_CLOSE 57
#define NR_FSTAT 80
#define NR_LSEEK 62
#define NR_IOCTL 29
#define NR_FCNTL 25
#define NR_FLOCK 32
#define NR_FSYNC 82
#define NR_FTRUNCATE 46
#define NR_GETUID 174
#define NR_FGETXATTR 10
#define NR_CLOCK_GETTIME 113
#define NR_OPENAT 56
#define NR_MKDIRAT 34
#define NR_FSTATAT 79
#define NR_UNLINKAT 35
#define NR_RENAMEAT 38
#define NR_FACCESSAT 48
#define NR_PIPE2 59
#define NR_RENAMEAT2 276
#define NR_GETRANDOM 278
#define NR_STATX 291
#endif

int getuid(void);
int access(const char *, int);

static term raw2(env_t *env, int argc, const term *argv)
{
    char path[64], path2[64], dir[64], buf[32];
    long st[32], fd, p[1] = { 0 };
    int pf[2] = { -1, -1 }, n = 0, i, ok = 0;
    const long at = -100; /* AT_FDCWD */
    (void)argc, (void)argv;
    snprintf(path, sizeof(path), "so_probe_raw_%d.tmp", getpid());
    snprintf(path2, sizeof(path2), "so_probe_raw_%d.tmp2", getpid());
    snprintf(dir, sizeof(dir), "so_probe_raw_%d.dir", getpid());
    /* O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC */
    fd = raw6(NR_OPENAT, at, (long)path, 2 | 0x40 | 0x200 | 0x80000, 0600, 0, 0);
    if (fd < 0)
        RET(env ? enif_make_int(env, -1) : (term)-1);
    ok |= 1;
    if (raw6(NR_WRITE, fd, (long)"hello", 5, 0, 0, 0) == 5 && raw6(NR_LSEEK, fd, 0, 0, 0, 0, 0) == 0 &&
        raw6(NR_READ, fd, (long)buf, 5, 0, 0, 0) == 5 && buf[0] == 'h' && buf[4] == 'o')
        ok |= 2;
    if (raw6(NR_FSTAT, fd, (long)st, 0, 0, 0, 0) == 0 && st[6] == 5) /* st_size: offset 48 */
        ok |= 4;
    if (raw6(NR_FSTATAT, at, (long)path, (long)st, 0, 0, 0) == 0 && st[6] == 5)
        ok |= 8;
    i = (int)raw6(NR_STATX, at, (long)path, 0, 0x200, (long)st, 0); /* STATX_SIZE */
    if ((i == 0 && st[5] == 5) || i == -38) /* stx_size: offset 40; or ENOSYS */
        ok |= 16;
    if ((raw6(NR_FCNTL, fd, 1, 0, 0, 0, 0) & 1) && (raw6(NR_FCNTL, fd, 3, 0, 0, 0, 0) & 3) == 2)
        ok |= 32; /* F_GETFD: FD_CLOEXEC; F_GETFL: O_RDWR */
    if (raw6(NR_FLOCK, fd, 2 | 4, 0, 0, 0, 0) == 0 && raw6(NR_FLOCK, fd, 8, 0, 0, 0, 0) == 0)
        ok |= 64; /* LOCK_EX | LOCK_NB, then LOCK_UN */
    if (raw6(NR_FACCESSAT, at, (long)path, 6, 0, 0, 0) == 0)
        ok |= 128;
    if (raw6(NR_FACCESSAT, at, (long)"so_probe_no_such_file", 0, 0, 0, 0) == -2) /* ENOENT */
        ok |= 131072;
    if (access(path, 6) == 0) /* access() of glibc: R_OK | W_OK */
        ok |= 262144;
    if (raw6(NR_FGETXATTR, fd, (long)"user.so_probe", (long)buf, 8, 0, 0) < 0)
        ok |= 256;
    if (raw6(NR_RENAMEAT, at, (long)path, at, (long)path2, 0, 0) == 0 &&
        raw6(NR_RENAMEAT2, at, (long)path2, at, (long)path, 0, 0) == 0)
        ok |= 512;
    if (raw6(NR_GETRANDOM, (long)buf, 16, 0, 0, 0, 0) == 16)
        ok |= 1024;
    if (raw6(NR_CLOCK_GETTIME, 1, (long)st, 0, 0, 0, 0) == 0) /* CLOCK_MONOTONIC */
        ok |= 2048;
    if (raw6(NR_PIPE2, (long)pf, 0x80000 | 0x800, 0, 0, 0, 0) == 0) { /* O_CLOEXEC | O_NONBLOCK */
        if (raw6(NR_READ, pf[0], (long)buf, 1, 0, 0, 0) == -11 && /* EAGAIN */
            raw6(NR_WRITE, pf[1], (long)"abc", 3, 0, 0, 0) == 3 &&
            raw6(NR_IOCTL, pf[0], 0x541b, (long)&n, 0, 0, 0) == 0 && n == 3) /* FIONREAD */
            ok |= 4096;
        raw6(NR_CLOSE, pf[0], 0, 0, 0, 0, 0);
        raw6(NR_CLOSE, pf[1], 0, 0, 0, 0, 0);
    }
    if (raw6(NR_GETUID, 0, 0, 0, 0, 0, 0) == getuid())
        ok |= 8192;
    if (raw6(NR_MKDIRAT, at, (long)dir, 0700, 0, 0, 0) == 0 &&
        raw6(NR_UNLINKAT, at, (long)dir, 0x200, 0, 0, 0) == 0) /* AT_REMOVEDIR */
        ok |= 16384;
    if (raw6(NR_FTRUNCATE, fd, 0, 0, 0, 0, 0) == 0 && raw6(NR_FSYNC, fd, 0, 0, 0, 0, 0) == 0)
        ok |= 32768;
    if (raw6(NR_CLOSE, fd, 0, 0, 0, 0, 0) == 0 && raw6(NR_UNLINKAT, at, (long)path, 0, 0, 0, 0) == 0 &&
        raw6(NR_OPENAT, at, (long)path, 0, 0, 0, 0) == -2) /* ENOENT */
        ok |= 65536;
    (void)p;
    RET(env ? enif_make_int(env, ok) : (term)ok);
}

/* epoll and eventfd of glibc: struct epoll_event is packed on x86_64. */
struct lepoll_event {
    unsigned events;
    uint64_t data;
}
#if defined(__x86_64__)
__attribute__((packed))
#endif
;
int epoll_create1(int);
int epoll_ctl(int, int, int, struct lepoll_event *);
int epoll_wait(int, struct lepoll_event *, int, int);
int eventfd(unsigned, int);
int socketpair(int, int, int, int *);
long write(int, const void *, size_t);
int *__errno_location(void);

/* The numbers of Linux. */
#define EP_IN 0x1u
#define EP_OUT 0x4u
#define EP_HUP 0x10u
#define EP_RDHUP 0x2000u
#define EP_ET 0x80000000u
#define EP_CLOEXEC 0x80000
#define EP_NONBLOCK 0x800
#if defined(__x86_64__)
#define NR_EPOLL_CREATE1 291
#define NR_EPOLL_CTL 233
#define NR_EPOLL_PWAIT 281
#define NR_EVENTFD2 290
#else
#define NR_EPOLL_CREATE1 20
#define NR_EPOLL_CTL 21
#define NR_EPOLL_PWAIT 22
#define NR_EVENTFD2 19
#endif

/* The calls of ep() and ep_raw(): the functions of glibc (RAW 0) or the
 * raw system calls (RAW 1). Each gives the result, or -errno. */
static long ep_ret(long r)
{
    return r < 0 ? -*__errno_location() : r;
}

static long ep_create(int raw)
{
    return raw ? raw6(NR_EPOLL_CREATE1, EP_CLOEXEC, 0, 0, 0, 0, 0) : ep_ret(epoll_create1(EP_CLOEXEC));
}

static long ep_ctl(int raw, int e, int op, int fd, struct lepoll_event *ev)
{
    return raw ? raw6(NR_EPOLL_CTL, e, op, fd, (long)ev, 0, 0) : ep_ret(epoll_ctl(e, op, fd, ev));
}

static long ep_get(int raw, int e, struct lepoll_event *ev, int n, int timeout)
{
    return raw ? raw6(NR_EPOLL_PWAIT, e, (long)ev, n, timeout, 0, 8)
               : ep_ret(epoll_wait(e, ev, n, timeout));
}

static long ep_eventfd(int raw)
{
    return raw ? raw6(NR_EVENTFD2, 0, EP_NONBLOCK | EP_CLOEXEC, 0, 0, 0, 0)
               : ep_ret(eventfd(0, EP_NONBLOCK | EP_CLOEXEC));
}

/* 1 when the wait gives an event for DATA with one of the events WANT, 0
 * when it does not, and -1 for an error. */
static int ep_out10; /* a wait gave an EPOLLOUT of the data 10 */
static long ep_events; /* the count of the events of the last wait */

static int ep_wait(int raw, int e, uint64_t data, unsigned want, int timeout)
{
    struct lepoll_event ev[8];
    long n = ep_get(raw, e, ev, 8, timeout), i;
    int hit = 0;
    ep_events = n;
    for (i = 0; i < n; i++) {
        if (ev[i].data == data && (ev[i].events & want))
            hit = 1;
        if (ev[i].data == 10 && (ev[i].events & EP_OUT))
            ep_out10 = 1;
    }
    return n < 0 ? -1 : hit;
}

static void *ep_wake(void *arg)
{
    uint64_t one = 1;
    usleep(50000);
    write(*(int *)arg, &one, 8);
    return NULL;
}

static int ep_body(int raw)
{
    struct lepoll_event a, b;
    uint64_t one = 1, thread;
    long e, efd;
    int sv[2], ok = 0, fd;
    char c = 'x';
    if ((e = ep_create(raw)) < 0)
        return (int)e;
    efd = ep_eventfd(raw);
    if (efd < 0 || socketpair(1, 1, 0, sv)) { /* AF_UNIX, SOCK_STREAM */
        close((int)e);
        return -1000;
    }
    fd = (int)efd;
    a.events = EP_IN | EP_ET;
    a.data = 1;
    b.events = EP_IN | EP_OUT | EP_RDHUP | EP_ET;
    b.data = 2;
    if (!ep_ctl(raw, (int)e, 1, fd, &a) && !ep_ctl(raw, (int)e, 1, sv[0], &b)) /* EPOLL_CTL_ADD */
        ok++;
    /* The socket can take data: one event, and no event after it. */
    if (ep_wait(raw, (int)e, 2, EP_OUT, 1000) == 1)
        ok++;
    if (ep_get(raw, (int)e, &a, 1, 0) == 0)
        ok++;
    /* A write to the eventfd: one event, and no event after it. */
    if (write(fd, &one, 8) == 8 && ep_wait(raw, (int)e, 1, EP_IN, 1000) == 1)
        ok++;
    if (ep_get(raw, (int)e, &a, 1, 0) == 0)
        ok++;
    /* A write of another thread wakes a wait. */
    if (!pthread_create(&thread, NULL, ep_wake, &fd)) {
        if (ep_wait(raw, (int)e, 1, EP_IN, 5000) == 1)
            ok++;
        pthread_join(thread, NULL);
    }
    /* Data of the peer, and then the close of the peer. */
    if (write(sv[1], &c, 1) == 1 && ep_wait(raw, (int)e, 2, EP_IN, 1000) == 1 &&
        read(sv[0], &c, 1) == 1)
        ok++;
    close(sv[1]);
    if (ep_wait(raw, (int)e, 2, EP_RDHUP | EP_HUP, 1000) == 1)
        ok++;
    /* EPOLL_CTL_DEL: no event of the eventfd after it. */
    if (!ep_ctl(raw, (int)e, 2, fd, NULL) && write(fd, &one, 8) == 8 &&
        ep_wait(raw, (int)e, 1, ~0u, 100) == 0)
        ok++;
    close(sv[0]);
    close(fd);
    close((int)e);
    return ok;
}

static term ep(env_t *env, int argc, const term *argv)
{
    int ok;
    (void)argc, (void)argv;
    ok = ep_body(0);
    RET(env ? enif_make_int(env, ok) : (term)ok);
}

/*
 * ep2(): the rest of epoll that Tokio, async-io and hyper use, on TCP
 * sockets of 127.0.0.1 and on eventfds. Linux itself gives each bit, so
 * the harness runs it with the epoll of Linux and with the epoll on poll()
 * of the loader (BEAM_COM_NIF_EPOLL=poll), which Windows uses.
 */
struct lin_sockaddr_in {
    unsigned short family, port;
    unsigned addr;
    char zero[8];
};
int socket(int, int, int);
int bind(int, const void *, unsigned);
int listen(int, int);
int connect(int, const void *, unsigned);
int accept4(int, void *, unsigned *, int);
int getsockname(int, void *, unsigned *);
int shutdown(int, int);
int fcntl(int, int, ...);
long send(int, const void *, size_t, int);
long recv(int, void *, size_t, int);

#define EP_ONESHOT 0x40000000u
#define EP_AGAIN 11
#define EP_SOCK (EP_NONBLOCK | EP_CLOEXEC)

static int ep_add(int e, int op, int fd, unsigned events, uint64_t data)
{
    struct lepoll_event ev;
    ev.events = events;
    ev.data = data;
    return epoll_ctl(e, op, fd, &ev);
}

/* A pair of connected TCP sockets with O_NONBLOCK in SV, each in the epoll
 * E (sv[0] with the data 10, sv[1] with 11). The listener is in it, too
 * (12). 1 when each step gives its event. */
static int ep_tcp(int e, int sv[2])
{
    struct lin_sockaddr_in a = { 2, 0, 0x0100007f, { 0 } }; /* AF_INET, 127.0.0.1 */
    unsigned n = sizeof(a);
    int l = socket(2, 1 | EP_SOCK, 0), r, ok;
    sv[0] = sv[1] = -1;
    if (l < 0 || bind(l, &a, sizeof(a)) || listen(l, 16) || getsockname(l, &a, &n) ||
        ep_add(e, 1, l, EP_IN | EP_ET, 12))
        return 0;
    ok = accept4(l, NULL, NULL, EP_SOCK) == -1 && *__errno_location() == EP_AGAIN;
    sv[0] = socket(2, 1 | EP_SOCK, 0);
    r = connect(sv[0], &a, sizeof(a));
    ok &= r == 0 || *__errno_location() == 115; /* EINPROGRESS */
    ok &= !ep_add(e, 1, sv[0], EP_IN | EP_OUT | EP_RDHUP | EP_ET, 10);
    ok &= ep_wait(0, e, 12, EP_IN, 5000) == 1 || ep_wait(0, e, 12, EP_IN, 5000) == 1;
    sv[1] = accept4(l, NULL, NULL, EP_SOCK);
    ok &= sv[1] >= 0 && accept4(l, NULL, NULL, EP_SOCK) == -1 && *__errno_location() == EP_AGAIN;
    ok &= !ep_add(e, 1, sv[1], EP_IN | EP_OUT | EP_RDHUP | EP_ET, 11);
    close(l);
    return ok;
}

/* The events of E until none comes for 20 ms. */
static void ep_quiet(int e)
{
    struct lepoll_event ev[8];
    int i;
    for (i = 0; i < 100 && epoll_wait(e, ev, 8, 20) > 0; i++)
        ;
}

/* Writes to FD until EAGAIN, and again after 30 ms until nothing goes in:
 * macOS moves the data to the peer a short time later. The count of the
 * bytes, or -1. */
static long ep_fill(int fd)
{
    static char b[65536];
    long sum = 0, r, before;
    int full;
    for (full = 0; full < 2; full = sum == before ? full + 1 : 0) {
        before = sum;
        while ((r = send(fd, b, sizeof(b), 0x4000)) > 0) /* MSG_NOSIGNAL */
            if ((sum += r) > 256L * 1024 * 1024)
                return -1;
        if (*__errno_location() != EP_AGAIN)
            return -1;
        usleep(30000);
    }
    return sum;
}

/* FD (the data 10) is full, and its peer closed the other half. The epoll
 * E gives no EPOLLHUP, and an EPOLLOUT only when FD takes data: macOS can
 * move some more data to the peer after the close. The count of the bytes
 * that FD took, or -1. */
static long ep_half(int e, int fd)
{
    long sum = 0, r;
    int i, out = ep_out10;
    for (i = 0; i < 20; i++) {
        ep_out10 = 0;
        if (ep_wait(0, e, 10, EP_HUP, 50) != 0)
            return -1;
        if (!ep_out10) {
            ep_out10 = out;
            return sum;
        }
        if ((r = ep_fill(fd)) <= 0)
            return -1;
        sum += r;
        out = 0;
    }
    return -1;
}

/* Reads SUM bytes of FD, with the wait of EV for each EAGAIN. */
static int ep_take(int e, int fd, uint64_t data, long sum)
{
    char b[8192];
    int tries = 0;
    long r;
    while (sum > 0) {
        r = recv(fd, b, sizeof(b), 0);
        if (r > 0)
            sum -= r;
        else if (r == 0 || *__errno_location() != EP_AGAIN)
            return 0;
        else
            for (;;) { /* an event of the other socket can come first */
                int hit = ep_wait(0, e, data, EP_IN, 5000);
                if (hit == 1)
                    break;
                if (hit < 0 || !ep_events || ++tries > 1000)
                    return 0;
            }
    }
    return 1;
}

/* Two threads with one epoll and one eventfd each: PAIR.fd[1] goes to the
 * other thread. A lost wake is a timeout of 5 s. */
struct ep_pair {
    int e[2], fd[2], bad;
};

static void *ep_pong(void *arg)
{
    struct ep_pair *p = arg;
    uint64_t v = 1;
    int i;
    for (i = 0; i < 2000; i++) {
        if (ep_wait(0, p->e[1], 1, EP_IN, 5000) != 1) {
            p->bad = 1;
            break;
        }
        write(p->fd[0], &v, 8);
    }
    return NULL;
}

static term ep2(env_t *env, int argc, const term *argv)
{
    struct lepoll_event ev;
    struct ep_pair p = { { -1, -1 }, { -1, -1 }, 0 };
    uint64_t v, thread;
    int e = epoll_create1(EP_CLOEXEC), sv[2] = { -1, -1 }, ok = 0, fd, e2, i;
    char b[64];
    long n;
    (void)argc, (void)argv;
    if (e < 0) {
        ok = -*__errno_location();
        RET(env ? enif_make_int(env, ok) : (term)ok);
    }
    /* 1: listen, accept and connect with O_NONBLOCK. */
    if (ep_tcp(e, sv))
        ok |= 1;
    ep_quiet(e);
    /* 2: a read of fewer bytes than the library asks for, with no EAGAIN:
     * the next data is an event. */
    if (send(sv[1], b, 4, 0) == 4 && ep_wait(0, e, 10, EP_IN, 5000) == 1 &&
        read(sv[0], b, sizeof(b)) == 4 && ep_wait(0, e, 10, EP_IN, 20) == 0 &&
        send(sv[1], b, 5, 0) == 5 && ep_wait(0, e, 10, EP_IN, 5000) == 1 &&
        recv(sv[0], b, sizeof(b), 0) == 5 && recv(sv[0], b, sizeof(b), 0) == -1 &&
        *__errno_location() == EP_AGAIN)
        ok |= 2;
    /* 4: a full socket: EAGAIN, and EPOLLOUT when the peer reads. */
    for (n = 0, i = 0; i < 20; i++) {
        long more = ep_fill(sv[0]);
        if (more < 0)
            break;
        n += more;
        ep_out10 = 0;
        if (ep_wait(0, e, 10, EP_OUT, 50) == 0 && !ep_out10)
            break; /* it stays full */
    }
    if (n > 0 && !ep_out10) {
        /* 8: the peer closes its half: EPOLLRDHUP and the end of the data,
         * and the other half still sends. */
        long more = -1;
        if (!shutdown(sv[1], 1) && ep_wait(0, e, 10, EP_RDHUP, 5000) == 1 &&
            recv(sv[0], b, sizeof(b), 0) == 0 && (more = ep_half(e, sv[0])) >= 0) {
            ok |= 8;
            n += more;
        }
        if (ep_take(e, sv[1], 11, n) && (ep_out10 || ep_wait(0, e, 10, EP_OUT, 5000) == 1) &&
            send(sv[0], b, 6, 0) == 6 && ep_take(e, sv[1], 11, 6))
            ok |= 4;
    }
    /* 16: a closed fd is not in the epoll: its number can come again. */
    fd = sv[0];
    close(sv[0]);
    ep_quiet(e);
    if (epoll_ctl(e, 3, fd, &ev) == -1 && *__errno_location() == 9) /* EBADF */
        ok |= 16;
    close(sv[1]);
    ep_quiet(e);
    /* 32: the value of an eventfd: the sum of the writes, then EAGAIN. */
    fd = eventfd(5, EP_SOCK);
    v = 7;
    if (!ep_add(e, 1, fd, EP_IN | EP_ET, 1) && ep_wait(0, e, 1, EP_IN, 5000) == 1 &&
        write(fd, &v, 8) == 8 && ep_wait(0, e, 1, EP_IN, 5000) == 1 && read(fd, &v, 8) == 8 &&
        v == 12 && read(fd, &v, 8) == -1 && *__errno_location() == EP_AGAIN)
        ok |= 32;
    /* 64: with no EPOLLET, each wait gives the event until the read. */
    v = 1;
    if (!ep_add(e, 3, fd, EP_IN, 2) && ep_wait(0, e, 2, EP_IN, 20) == 0 && write(fd, &v, 8) == 8 &&
        ep_wait(0, e, 2, EP_IN, 5000) == 1 && ep_wait(0, e, 2, EP_IN, 0) == 1 &&
        read(fd, &v, 8) == 8 && ep_wait(0, e, 2, EP_IN, 20) == 0)
        ok |= 64;
    /* 128: EPOLLONESHOT gives one event until EPOLL_CTL_MOD. */
    if (!ep_add(e, 3, fd, EP_IN | EP_ONESHOT, 3) && write(fd, &v, 8) == 8 &&
        ep_wait(0, e, 3, EP_IN, 5000) == 1 && write(fd, &v, 8) == 8 &&
        ep_wait(0, e, 3, EP_IN, 20) == 0 && !ep_add(e, 3, fd, EP_IN | EP_ONESHOT, 4) &&
        ep_wait(0, e, 4, EP_IN, 5000) == 1)
        ok |= 128;
    /* 256: a copy of the epoll fd (the registry of mio), after the close of
     * the first fd. */
    e2 = fcntl(e, 1030, 0); /* F_DUPFD_CLOEXEC */
    close(e);
    if (e2 >= 0 && !ep_add(e2, 3, fd, EP_IN | EP_ET, 5) && ep_wait(0, e2, 5, EP_IN, 5000) == 1 &&
        write(fd, &v, 8) == 8 && ep_wait(0, e2, 5, EP_IN, 5000) == 1)
        ok |= 256;
    /* 512: the errors EEXIST, ENOENT, and EBADF. */
    if (ep_add(e2, 1, fd, EP_IN, 0) == -1 && *__errno_location() == 17 &&
        ep_add(e2, 2, fd, 0, 0) == 0 && ep_add(e2, 2, fd, 0, 0) == -1 &&
        *__errno_location() == 2 && epoll_wait(e, &ev, 1, 0) == -1 && *__errno_location() == 9)
        ok |= 512;
    close(fd);
    close(e2);
    /* 1024: 2000 round trips of two threads. */
    for (i = 0; i < 2; i++) {
        p.e[i] = epoll_create1(EP_CLOEXEC);
        p.fd[i] = eventfd(0, EP_SOCK);
        ep_add(p.e[i], 1, p.fd[i], EP_IN | EP_ET, 1);
    }
    if (!pthread_create(&thread, NULL, ep_pong, &p)) {
        for (i = 0; i < 2000 && !p.bad; i++)
            if (write(p.fd[1], &v, 8) != 8 || ep_wait(0, p.e[0], 1, EP_IN, 5000) != 1)
                break;
        if (i == 2000)
            ok |= 1024;
        pthread_join(thread, NULL);
    }
    /* 2048: socketpair() with SOCK_NONBLOCK, as the signal pipe of Tokio. */
    if (!socketpair(1, 1 | EP_SOCK, 0, sv)) { /* AF_UNIX, SOCK_STREAM */
        if (!ep_add(p.e[0], 1, sv[0], EP_IN | EP_RDHUP | EP_ET, 6) &&
            read(sv[0], b, sizeof(b)) == -1 && *__errno_location() == EP_AGAIN &&
            ep_wait(0, p.e[0], 6, EP_IN, 20) == 0 && write(sv[1], b, 3) == 3 &&
            ep_wait(0, p.e[0], 6, EP_IN, 5000) == 1 && read(sv[0], b, sizeof(b)) == 3 &&
            read(sv[0], b, sizeof(b)) == -1 && *__errno_location() == EP_AGAIN)
            ok |= 2048;
        close(sv[0]);
        close(sv[1]);
    }
    for (i = 0; i < 2; i++) {
        close(p.e[i]);
        close(p.fd[i]);
    }
    RET(env ? enif_make_int(env, ok) : (term)ok);
}

/*
 * net(): the network with the numbers of Linux (beam_com_nif_net.c), as an
 * HTTP client in Rust or C uses it. Each bit is one part:
 *
 *   1   the options of a TCP socket, and SO_TYPE, SO_DOMAIN, SO_PROTOCOL
 *   2   TCP on 127.0.0.1: getsockname(), getpeername() and accept4()
 *   4   a connect that fails: ECONNREFUSED in errno or in SO_ERROR
 *   8   IPv6 on ::1 (AF_INET6 10), or no IPv6 on the system
 *   16  UDP: sendto() and recvfrom() with addresses
 *   32  getaddrinfo() for an address of IPv4 and of IPv6, and getnameinfo()
 *   64  ioctl(FIONBIO) of Linux, and EAGAIN after it
 *   128 ENOPROTOOPT, EAFNOSUPPORT and ENOTCONN of Linux
 *   256 raw system calls: socket, bind, getsockname, sendto, recvfrom,
 *       setsockopt, getsockopt and ppoll
 *   512 inet_pton() and inet_ntop() with AF_INET6 of Linux
 *   1024 UDP: sendmsg() and recvmsg() with addresses
 *   2048 MSG_TRUNC for a message that is longer than its buffer
 */
struct lin_sockaddr_in6 {
    unsigned short family, port;
    unsigned flow;
    unsigned char addr[16];
    unsigned scope;
};
struct lin_addrinfo {
    int flags, family, socktype, protocol;
    unsigned addrlen;
    void *addr;
    char *canonname;
    struct lin_addrinfo *next;
};
struct lin_iovec {
    void *base;
    size_t len;
};
struct lin_msghdr {
    void *name;
    unsigned namelen;
    struct lin_iovec *iov;
    size_t iovlen;
    void *control;
    size_t controllen;
    int flags;
};
struct lin_pollfd {
    int fd;
    short events, revents;
};
int setsockopt(int, int, int, const void *, unsigned);
int getsockopt(int, int, int, void *, unsigned *);
int getpeername(int, void *, unsigned *);
long sendto(int, const void *, size_t, int, const void *, unsigned);
long recvfrom(int, void *, size_t, int, void *, unsigned *);
long sendmsg(int, const void *, int);
long recvmsg(int, void *, int);
int getaddrinfo(const char *, const char *, const struct lin_addrinfo *, struct lin_addrinfo **);
void freeaddrinfo(struct lin_addrinfo *);
int getnameinfo(const void *, unsigned, char *, unsigned, char *, unsigned, int);
int ioctl(int, unsigned long, ...);
int inet_pton(int, const char *, void *);
const char *inet_ntop(int, const void *, char *, unsigned);
int poll(struct lin_pollfd *, unsigned long, int);

#if defined(__x86_64__)
#define NR_SOCKET 41
#define NR_BIND 49
#define NR_GETSOCKNAME 51
#define NR_SENDTO 44
#define NR_RECVFROM 45
#define NR_SETSOCKOPT 54
#define NR_GETSOCKOPT 55
#define NR_PPOLL 271
#else
#define NR_SOCKET 198
#define NR_BIND 200
#define NR_GETSOCKNAME 204
#define NR_SENDTO 206
#define NR_RECVFROM 207
#define NR_SETSOCKOPT 208
#define NR_GETSOCKOPT 209
#define NR_PPOLL 73
#endif

static int net_opt(int fd, int level, int opt, int v)
{
    int r = -1;
    unsigned n = 4;
    return !setsockopt(fd, level, opt, &v, 4) && !getsockopt(fd, level, opt, &r, &n) && n == 4 &&
           (v ? r != 0 : r == 0);
}

static int net_get(int fd, int opt)
{
    int r = -1;
    unsigned n = 4;
    return getsockopt(fd, 1, opt, &r, &n) ? -1 : r;
}

/* A listener of FAMILY on the loopback address, with its address in A. */
static int net_listen(int family, void *a, unsigned size)
{
    int l = socket(family, 1 | EP_CLOEXEC, 0);
    unsigned n = size;
    if (l >= 0 && !bind(l, a, size) && !listen(l, 4) && !getsockname(l, a, &n) && n == size)
        return l;
    if (l >= 0)
        close(l);
    return -1;
}

/* A connection to the listener L at A: 1 when the bytes go both ways and
 * the addresses have the family of Linux. */
static int net_pair(int l, void *a, unsigned size)
{
    char peer[128], b[8];
    unsigned n = sizeof(peer), m;
    int ok = 0, s = -1, c = socket(*(unsigned short *)a, 1 | EP_CLOEXEC, 0);
    if (c >= 0 && !connect(c, a, size) && (s = accept4(l, peer, &n, EP_CLOEXEC)) >= 0 &&
        n == size && *(unsigned short *)peer == *(unsigned short *)a) {
        char mine[128], other[128];
        m = sizeof(mine);
        ok = !getsockname(c, mine, &m) && m == size;
        for (m = 0; m < 8; m++) /* the family and the port, and the start of the address */
            ok &= mine[m] == peer[m];
        m = sizeof(other);
        ok &= !getpeername(c, other, &m) && m == size;
        for (m = 0; m < 4; m++)
            ok &= other[m] == ((char *)a)[m];
        ok &= send(c, "hello", 5, 0x4000) == 5 && recv(s, b, 8, 0) == 5 && b[4] == 'o' &&
              send(s, "abc", 3, 0x4000) == 3 && recv(c, b, 8, 0x100 & 0) == 3;
    }
    if (s >= 0)
        close(s);
    if (c >= 0)
        close(c);
    return ok;
}

static term net(env_t *env, int argc, const term *argv)
{
    struct lin_sockaddr_in a = { 2, 0, 0x0100007f, { 0 } }, from;
    struct lin_sockaddr_in6 a6 = { 10, 0, 0, { 0 }, 0 };
    struct lin_addrinfo hints = { 0, 0, 1, 0, 0, NULL, NULL, NULL }, *ai;
    struct lin_iovec iov;
    struct lin_msghdr m;
    struct lin_pollfd p;
    struct { long sec, nsec; } ts = { 5, 0 };
    char b[64];
    int ok = 0, l, c, d, i, v, linger[2] = { 1, 3 }, back[2] = { 0, 0 };
    unsigned n;
    long tv[2] = { 3, 0 }, r;
    (void)argc, (void)argv;
    a6.addr[15] = 1;

    c = socket(2, 1 | EP_SOCK, 6);
    n = sizeof(back);
    if (c >= 0 && net_opt(c, 1, 9, 1) && net_opt(c, 6, 1, 1) && net_opt(c, 1, 7, 65536) &&
        net_opt(c, 1, 8, 65536) && !setsockopt(c, 1, 20, tv, sizeof(tv)) &&
        !setsockopt(c, 1, 13, linger, sizeof(linger)) && !getsockopt(c, 1, 13, back, &n) &&
        back[0] && back[1] == 3 && net_get(c, 3) == 1 && net_get(c, 39) == 2 &&
        net_get(c, 38) == 6 && net_get(c, 4) == 0)
        ok |= 1;
    if (c >= 0)
        close(c);

    l = net_listen(2, &a, sizeof(a));
    if (l >= 0 && a.family == 2 && a.port && net_pair(l, &a, sizeof(a)))
        ok |= 2;
    /* The listener closes: nothing listens on its port. */
    if (l >= 0)
        close(l);
    c = socket(2, 1 | EP_SOCK, 0);
    r = connect(c, &a, sizeof(a));
    v = r ? *__errno_location() : 0;
    if (v == 115) { /* EINPROGRESS */
        p.fd = c;
        p.events = 4; /* POLLOUT */
        p.revents = 0;
        v = poll(&p, 1, 5000) == 1 ? net_get(c, 4) : -1;
    }
    if (v == 111) /* ECONNREFUSED */
        ok |= 4;
    close(c);

    l = net_listen(10, &a6, sizeof(a6));
    if (l < 0 ? *__errno_location() == 97 || *__errno_location() == 99
              : a6.family == 10 && net_opt(l, 41, 26, 1) + 1 && net_pair(l, &a6, sizeof(a6)))
        ok |= 8;
    if (l >= 0)
        close(l);

    a.port = 0;
    n = sizeof(a);
    c = socket(2, 2 | EP_CLOEXEC, 17);
    d = socket(2, 2 | EP_CLOEXEC, 17);
    if (c >= 0 && d >= 0 && !bind(c, &a, sizeof(a)) && !getsockname(c, &a, &n)) {
        n = sizeof(from);
        i = sendto(d, "one", 3, 0, &a, sizeof(a)) == 3 && recvfrom(c, b, 8, 0, &from, &n) == 3 &&
            n == sizeof(from) && from.family == 2 && from.addr == 0x0100007f && from.port;
        iov.base = "three";
        iov.len = 5;
        m.name = &a;
        m.namelen = sizeof(a);
        m.iov = &iov;
        m.iovlen = 1;
        m.control = NULL;
        m.controllen = 0;
        m.flags = 0;
        if (i)
            ok |= 16;
        for (v = 0; v < 2 && sendmsg(d, &m, 0) == 5; v++) {
            struct lin_msghdr h = m;
            iov.base = b;
            iov.len = v ? 4 : 8; /* 4: MSG_TRUNC */
            from.family = 0;
            h.name = &from;
            h.namelen = sizeof(from);
            r = recvmsg(c, &h, 0);
            if (r == (v ? 4 : 5) && from.family == 2 && (h.flags & 0x20) == (v ? 0x20 : 0))
                ok |= v ? 2048 : 1024;
            iov.base = "three";
            iov.len = 5;
        }
    }
    /* FIONBIO: the socket has no data. */
    v = 1;
    if (c >= 0 && !ioctl(c, 0x5421, &v) && recv(c, b, 8, 0) == -1 &&
        *__errno_location() == EP_AGAIN)
        ok |= 64;
    close(c);
    close(d);

    i = 0;
    if (!getaddrinfo("127.0.0.1", "80", &hints, &ai)) {
        i = ai->family == 2 && ai->socktype == 1 && *(unsigned short *)ai->addr == 2 &&
            ((struct lin_sockaddr_in *)ai->addr)->port == 0x5000;
        freeaddrinfo(ai);
    }
    hints.family = 10;
    hints.flags = 4; /* AI_NUMERICHOST */
    if (i && !getaddrinfo("::1", "443", &hints, &ai)) {
        i = ai->family == 10 && *(unsigned short *)ai->addr == 10 &&
            ai->addrlen == sizeof(struct lin_sockaddr_in6) &&
            !getnameinfo(ai->addr, ai->addrlen, b, 32, b + 32, 16, 3) && /* NI_NUMERIC* */
            b[0] == ':' && b[1] == ':' && b[2] == '1' && b[32] == '4';
        freeaddrinfo(ai);
        if (i)
            ok |= 32;
    }

    c = socket(2, 1 | EP_CLOEXEC, 0);
    v = 1;
    n = sizeof(from);
    if (setsockopt(c, 6, 99, &v, 4) == -1 && *__errno_location() == 92 && /* ENOPROTOOPT */
        socket(77, 1, 0) == -1 && *__errno_location() == 97 &&            /* EAFNOSUPPORT */
        getpeername(c, &from, &n) == -1 && *__errno_location() == 107)    /* ENOTCONN */
        ok |= 128;
    close(c);

    c = (int)raw6(NR_SOCKET, 2, 2 | EP_SOCK, 0, 0, 0, 0);
    a.port = 0;
    n = sizeof(a);
    if (c >= 0 && !raw6(NR_BIND, c, (long)&a, sizeof(a), 0, 0, 0) &&
        !raw6(NR_GETSOCKNAME, c, (long)&a, (long)&n, 0, 0, 0) && a.port &&
        !raw6(NR_SETSOCKOPT, c, 1, 8, (long)&(int){ 65536 }, 4, 0) &&
        raw6(NR_RECVFROM, c, (long)b, 8, 0, 0, 0) == -EP_AGAIN &&
        raw6(NR_SENDTO, c, (long)"raw", 3, 0, (long)&a, sizeof(a)) == 3) {
        p.fd = c;
        p.events = 1; /* POLLIN */
        p.revents = 0;
        n = 4;
        v = -1;
        if (raw6(NR_PPOLL, (long)&p, 1, (long)&ts, 0, 8, 0) == 1 && (p.revents & 1) &&
            raw6(NR_RECVFROM, c, (long)b, 8, 0, 0, 0) == 3 && b[2] == 'w' &&
            !raw6(NR_GETSOCKOPT, c, 1, 3, (long)&v, (long)&n, 0) && v == 2)
            ok |= 256;
    }
    close(c);

    if (inet_pton(10, "fe80::1", b) == 1 && b[0] == (char)0xfe && b[15] == 1 &&
        inet_ntop(10, b, b + 16, 48) && b[16] == 'f' && b[22] == '1')
        ok |= 512;
    RET(env ? enif_make_int(env, ok) : (term)ok);
}

/*
 * vm(): the memory of wasmtime. 64 mappings of 4 GB with PROT_NONE, which
 * use no memory until mprotect() makes pages accessible, with the
 * functions of glibc. On Windows, the loader reserves them
 * (bcn_glibc_mmap() of beam_com_nif_glibc.c).
 */
void *mmap(void *, size_t, int, int, int, long);
int munmap(void *, size_t);
int mprotect(void *, size_t, int);
int madvise(void *, size_t, int);
void *mremap(void *, size_t, size_t, int, ...);

static term vm(env_t *env, int argc, const term *argv)
{
    static char *m[64];
    char *p;
    size_t size = (size_t)4 << 30;
    int i, n, ok = 0, bad = 0;
    (void)argc, (void)argv;
    for (n = 0; n < 64; n++) {
        m[n] = mmap(NULL, size, 0, 0x4022, -1, 0); /* PRIVATE, ANONYMOUS, NORESERVE */
        if (m[n] == (char *)-1)
            break;
    }
    if (n == 64)
        ok |= 1;
    /* 2: the first pages for each one, and the pages after them later. */
    for (i = 0; i < n; i++) {
        if (mprotect(m[i], 65536, 3)) { /* PROT_READ | PROT_WRITE */
            bad = 1;
            break;
        }
        bad |= m[i][0] || m[i][65535];
        m[i][0] = m[i][65535] = (char)(i + 1);
        if (mprotect(m[i], 131072, 3)) {
            bad = 1;
            break;
        }
        bad |= m[i][0] != (char)(i + 1) || m[i][65535] != (char)(i + 1) || m[i][65536];
        m[i][131071] = 7;
    }
    if (n && !bad)
        ok |= 2;
    if (n > 1 && !bad) {
        /* 4: MADV_DONTNEED gives zeros, and the pages stay accessible. */
        if (!madvise(m[0], 65536, 4) && !m[0][0] && !m[0][65535] && m[0][131071] == 7) {
            m[0][5] = 5;
            ok |= 4;
        }
        /* 8: PROT_NONE, and then the data again. */
        if (!mprotect(m[0], size, 0) && !mprotect(m[0], 131072, 1) && m[0][5] == 5 &&
            m[0][131071] == 7)
            ok |= 8;
        /* 16: MAP_FIXED gives new pages of zeros in the mapping. */
        if (mmap(m[1], 65536, 3, 0x32, -1, 0) == m[1] && !m[1][0] && !m[1][65535] &&
            m[1][131071] == 7)
            ok |= 16;
    }
    /* 64: munmap() of the end and of the start of a mapping, as wasmtime
     * cuts its code, and mremap(). */
    p = mmap(NULL, 196608, 3, 0x22, -1, 0);
    if (p != (char *)-1) {
        p[0] = 1, p[65536] = 2, p[131072] = 3;
        if (!munmap(p + 131072, 65536) && !munmap(p, 65536) && p[65536] == 2 &&
            !mprotect(p + 65536, 65536, 1) && p[65536] == 2 && !munmap(p + 65536, 65536) &&
            (p = mmap(NULL, 65536, 3, 0x22, -1, 0)) != (char *)-1) {
            p[0] = 4, p[65535] = 5;
            p = mremap(p, 65536, 1 << 20, 1); /* MREMAP_MAYMOVE */
            if (p != (char *)-1 && p[0] == 4 && p[65535] == 5 && !p[65536] && !p[(1 << 20) - 1] &&
                mremap(p, 1 << 20, 65536, 0) == p && p[65535] == 5 && !munmap(p, 65536))
                ok |= 64;
        }
    }
    /* 32: each mapping goes away. */
    for (i = bad = 0; i < n; i++)
        bad |= munmap(m[i], size) != 0;
    if (n && !bad)
        ok |= 32;
    RET(env ? enif_make_int(env, ok) : (term)ok);
}

/*
 * fault(): a handler of a crash signal, as wasmtime uses it. 1: SIGSEGV
 * gives the address that the instruction used, and the instruction runs
 * again after the handler. 2: SIGILL, whose handler goes to the next
 * instruction with the context. 4: code that the library writes, as
 * wasmtime does it: on aarch64, with a read of CTR_EL0 and ic ivau, which
 * Windows does not permit (the loader changes the instructions).
 */
static char *volatile fault_page;
static volatile int fault_ok;

static void fault_handler(int sig, void *info, void *ctx)
{
    if (sig == 11) { /* SIGSEGV: si_addr is at 16 */
        if (*(char **)((char *)info + 16) == fault_page + 100)
            fault_ok |= 1;
        mprotect(fault_page, 4096, 3);
    } else {
#if defined(__x86_64__)
        *(uint64_t *)((char *)ctx + 168) += 2; /* rip, ud2 */
#else
        *(uint64_t *)((char *)ctx + 440) += 4; /* pc, udf */
#endif
        fault_ok |= 2;
    }
}

static term fault(env_t *env, int argc, const term *argv)
{
    struct lsigaction a, segv, ill;
    int ok = 0;
    size_t i;
    (void)argc, (void)argv;
    for (i = 0; i < sizeof(a); i++)
        ((char *)&a)[i] = 0;
    a.handler = (void *)fault_handler;
    a.flags = 4; /* SA_SIGINFO */
    fault_page = mmap(NULL, 65536, 0, 0x22, -1, 0);
    if (fault_page != (char *)-1 && !sigaction(11, &a, &segv) &&
        !sigaction(4, &a, &ill)) {
        fault_ok = 0;
        *(volatile char *)(fault_page + 100) = 9;
        if (fault_page[100] == 9 && fault_ok == 1)
            ok |= 1;
#if defined(__x86_64__)
        __asm__ volatile("ud2");
#else
        __asm__ volatile("udf #0");
#endif
        if (fault_ok & 2)
            ok |= 2;
        sigaction(11, &segv, NULL);
        sigaction(4, &ill, NULL);
        {
#if defined(__x86_64__)
            static const unsigned char code[] = { 0xb8, 42, 0, 0, 0, 0xc3 }; /* mov $42,%eax; ret */
#else
            static const unsigned code[] = { 0x52800540, 0xd65f03c0 }; /* mov w0, #42; ret */
            uint64_t ctr, line, p;
#endif
            for (i = 0; i < sizeof(code); i++)
                fault_page[i] = ((const char *)code)[i];
#if defined(__aarch64__)
            __asm__ volatile("mrs %0, ctr_el0" : "=r"(ctr));
            line = 4u << (ctr >> 16 & 15);
            for (p = (uint64_t)fault_page & -line; p < (uint64_t)fault_page + sizeof(code); p += line)
                __asm__ volatile("dc cvau, %0" : : "r"(p));
            __asm__ volatile("dsb ish");
            line = 4u << (ctr & 15);
            for (p = (uint64_t)fault_page & -line; p < (uint64_t)fault_page + sizeof(code); p += line)
                __asm__ volatile("ic ivau, %0" : : "r"(p));
            __asm__ volatile("dsb ish\n\tisb");
#endif
            if (!mprotect(fault_page, 4096, 5) && ((int (*)(void))fault_page)() == 42)
                ok |= 4;
        }
        munmap(fault_page, 65536);
    }
    RET(env ? enif_make_int(env, ok) : (term)ok);
}

static term ep_raw(env_t *env, int argc, const term *argv)
{
    int ok;
    (void)argc, (void)argv;
    ok = ep_body(1);
    RET(env ? enif_make_int(env, ok) : (term)ok);
}

static term raw(env_t *env, int argc, const term *argv)
{
#if defined(__x86_64__)
    const long nr_write = 1, nr_close = 3, nr_getpid = 39;
#else
    const long nr_write = 64, nr_close = 57, nr_getpid = 172;
#endif
    int ok = 0, fd[2];
    char c = 0;
    (void)argc, (void)argv;
    if (raw3(nr_getpid, 0, 0, 0) == getpid())
        ok |= 1;
    if (raw3(1000, 0, 0, 0) == -38) /* ENOSYS */
        ok |= 2;
    if (!pipe(fd)) {
        if (raw3(nr_write, fd[1], (long)"x", 1) == 1 && read(fd[0], &c, 1) == 1 && c == 'x' &&
            raw3(nr_close, fd[1], 0, 0) == 0 && read(fd[0], &c, 1) == 0)
            ok |= 4;
        close(fd[0]);
    }
    if (raw_bytes() == 0x050f)
        ok |= 8;
    if (raw3(nr_write, -1, (long)"x", 1) == -9) /* EBADF */
        ok |= 16;
    RET(env ? enif_make_int(env, ok) : (term)ok);
}

char *getenv(const char *);
char *secure_getenv(const char *);
int strcmp(const char *, const char *);
int memcmp(const void *, const void *, size_t);
int open(const char *, int, ...);

/* certs(): the file of the root certificates that SSL_CERT_FILE names.
 * 0: the variable is not set. 1: the file has a certificate. 2: it has
 * none, or the library cannot read it. */
static term certs(env_t *env, int argc, const term *argv)
{
    static const char pem[] = "-----BEGIN CERTIFICATE-----";
    const char *file = getenv("SSL_CERT_FILE"), *same = secure_getenv("SSL_CERT_FILE");
    int r = 0, fd;
    char text[1024];
    (void)argc, (void)argv;
    if (file) {
        r = 2;
        if (same && !strcmp(file, same) && (fd = open(file, 0)) >= 0) {
            long i, n = read(fd, text, sizeof text);
            for (i = 0; r == 2 && i + (long)sizeof pem - 1 <= n; i++)
                if (!memcmp(text + i, pem, sizeof pem - 1))
                    r = 1;
            close(fd);
        }
    }
    RET(env ? enif_make_int(env, r) : (term)r);
}

/*
 * tty(): the settings of a terminal (openpty()), with the numbers of Linux
 * (beam_com_nif_tty.c), as a text interface uses them. Each bit is one
 * part:
 *
 *   1   not a terminal: ENOTTY of tcgetattr() and of ioctl(TCGETS)
 *   2   tcgetattr() and a raw ioctl(TCGETS2) give the same settings, with
 *       ICANON, ECHO, ISIG, OPOST, CS8, CTRL-C and CTRL-D of Linux
 *   4   cfmakeraw() and tcsetattr(): no ICANON, ECHO, ISIG, ICRNL and
 *       OPOST, and VMIN 1
 *   8   a raw ioctl(TCSETS2) and ioctl(TCSETS) give the first settings back
 *   16  ioctl(TIOCSWINSZ) and ioctl(TIOCGWINSZ)
 *   32  the speed B115200, and then the first speed
 *   64  tcflush() and tcflow()
 *
 * When the system has no openpty() (Windows), it gives 1.
 */
struct lin_termios {
    unsigned iflag, oflag, cflag, lflag;
    unsigned char line, cc[32];
    unsigned ispeed, ospeed;
};
struct lin_ktermios {
    unsigned iflag, oflag, cflag, lflag;
    unsigned char line, cc[19];
    unsigned ispeed, ospeed;
};
void *memset(void *, int, size_t);
int openpty(int *, int *, char *, const struct lin_termios *, const void *);
int tcgetattr(int, struct lin_termios *);
int tcsetattr(int, int, const struct lin_termios *);
void cfmakeraw(struct lin_termios *);
unsigned cfgetospeed(const struct lin_termios *);
int cfsetspeed(struct lin_termios *, unsigned);
int tcflush(int, int);
int tcflow(int, int);

/* PENDIN is a state of the terminal on the BSD systems, not a setting. */
static int tty_same(const struct lin_termios *a, const struct lin_termios *b)
{
    return a->iflag == b->iflag && a->oflag == b->oflag && a->cflag == b->cflag &&
           (a->lflag & ~0x4000u) == (b->lflag & ~0x4000u) && !memcmp(a->cc, b->cc, 17);
}

static term tty(env_t *env, int argc, const term *argv)
{
#if defined(__x86_64__)
    const long nr_ioctl = 16;
#else
    const long nr_ioctl = 29;
#endif
    struct lin_termios a, b, c;
    struct lin_ktermios k;
    unsigned short w[4] = { 0, 0, 0, 0 }, w2[4] = { 31, 97, 0, 0 };
    int ok = 0, p[2], m, t;
    (void)argc, (void)argv;
    if (!pipe(p)) {
        if (tcgetattr(p[0], &a) == -1 && *__errno_location() == 25 && ioctl(p[0], 0x5401, &k) == -1 &&
            *__errno_location() == 25 && raw3(nr_ioctl, p[0], 0x802c542a, (long)&k) == -25)
            ok |= 1;
        close(p[0]);
        close(p[1]);
    }
    if (openpty(&m, &t, NULL, NULL, NULL) || tcgetattr(t, &a))
        RET(env ? enif_make_int(env, ok) : (term)ok);
    memset(&k, 0, sizeof k);
    if (!raw3(nr_ioctl, t, 0x802c542a, (long)&k) && k.iflag == a.iflag && k.oflag == a.oflag &&
        k.cflag == a.cflag && !memcmp(k.cc, a.cc, 17) && (a.lflag & 0xb) == 0xb && (a.oflag & 1) &&
        (a.cflag & 0x30) == 0x30 && a.cc[0] == 3 && a.cc[4] == 4)
        ok |= 2;
    b = a;
    cfmakeraw(&b);
    memset(&c, 0, sizeof c);
    if (!tcsetattr(t, 0, &b) && !tcgetattr(t, &c) && !(c.lflag & 0xb) && !(c.oflag & 1) &&
        !(c.iflag & 0x100) && c.cc[6] == 1 && c.cc[0] == 3)
        ok |= 4;
    if (!raw3(nr_ioctl, t, 0x402c542b, (long)&k) && !tcgetattr(t, &c) && tty_same(&a, &c) &&
        !tcsetattr(t, 1, &b) && !ioctl(t, 0x5402, &k) && !tcgetattr(t, &c) && tty_same(&a, &c))
        ok |= 8;
    if (!ioctl(t, 0x5413, w) && !ioctl(t, 0x5414, w2)) {
        w2[0] = w2[1] = 0;
        if (!ioctl(t, 0x5413, w2) && w2[0] == 31 && w2[1] == 97)
            ok |= 16;
        ioctl(t, 0x5414, w);
    }
    b = a;
    if (!cfsetspeed(&b, 0x1002) && cfgetospeed(&b) == 0x1002 && !tcsetattr(t, 0, &b) &&
        !tcgetattr(t, &c) && cfgetospeed(&c) == 0x1002 && !tcsetattr(t, 0, &a) &&
        !tcgetattr(t, &c) && tty_same(&a, &c))
        ok |= 32;
    if (!tcflush(t, 0) && !tcflow(t, 1) && tcflush(t, 9) == -1)
        ok |= 64;
    close(t);
    close(m);
    RET(env ? enif_make_int(env, ok) : (term)ok);
}

/* mem(): see the comment at the top. The memory stays mapped. */
static term mem(env_t *env, int argc, const term *argv)
{
#if defined(__x86_64__)
    const long nr_mmap = 9;
#else
    const long nr_mmap = 222;
#endif
    term t[2];
    int i;
    (void)argc, (void)argv;
    for (i = 0; i < 2; i++) {
        /* PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS */
        void *p = i ? (void *)raw6(nr_mmap, 0, 65536, 3, 0x22, -1, 0) : mmap(0, 65536, 3, 0x22, -1, 0);
        void *r = rtype ? enif_alloc_resource(rtype, 16) : NULL;
        if ((unsigned long)p > -4096ul || !r)
            RET(enif_make_badarg(env));
        memset(p, 'm', 65536);
        t[i] = enif_make_resource_binary(env, r, p, 65536);
        enif_release_resource(r);
    }
    CLOBBER();
    RET(enif_make_tuple(env, 2, t[0], t[1]));
}

static struct func funcs[] = {
    { "regs", 0, regs, 0 },         { "threads", 1, threads, 0 },
    { "sort", 1, sort, 0 },         { "resource", 0, resource, 0 },
    { "dtors", 0, dtors, 0 },       { "schedule", 1, schedule, 0 },
    { "enif_thread", 1, enif_thread, 0 }, { "jump", 0, jump, 0 },
    { "sig", 0, sig, 0 },           { "walk", 1, walk, 0 },
    { "unwind", 0, unwind, 0 },     { "mask", 0, mask, 0 },
    { "deps", 0, deps, 0 },         { "dl", 0, dl, 0 },
    { "raw", 0, raw, 0 },           { "raw2", 0, raw2, 0 },
    { "ep", 0, ep, 0 },             { "ep_raw", 0, ep_raw, 0 },
    { "ep2", 0, ep2, 0 },           { "vm", 0, vm, 0 },
    { "fault", 0, fault, 0 },       { "net", 0, net, 0 },
    { "certs", 0, certs, 0 },       { "tty", 0, tty, 0 },
    { "locks", 0, locks, 0 },       { "mutex", 0, mutex, 0 },
    { "mem", 0, mem, 0 },
};
static struct {
    int major, minor;
    const char *name;
    int num_of_funcs;
    struct func *funcs;
    int (*load)(env_t *, void **, term);
    void *reload, *upgrade, *unload;
    const char *vm_variant;
    unsigned options;
    size_t sizeof_rt_init;
    const char *min_erts;
} entry = { 2, 16, "so_probe", sizeof(funcs) / sizeof(funcs[0]), funcs, load, NULL, NULL, NULL,
            "beam.vanilla", 1, 40, "erts-14.0" };

void *nif_init(void)
{
    return &entry;
}
