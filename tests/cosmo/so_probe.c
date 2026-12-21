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
 *   ep()            9: epoll and eventfd as the I/O driver of Tokio (mio)
 *                   uses them: edge-triggered events of an eventfd and of
 *                   a socket, a wake from another thread, the close of
 *                   the peer, and EPOLL_CTL_DEL. -ENOSYS (of Linux) when
 *                   the system has no epoll (Windows).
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
long read(int, void *, size_t);
long write(int, const void *, size_t);
int close(int);
int *__errno_location(void);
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
/* epoll and eventfd: the numbers of Linux. */
#define EP_IN 0x1u
#define EP_OUT 0x4u
#define EP_HUP 0x10u
#define EP_RDHUP 0x2000u
#define EP_ET 0x80000000u
#define EP_CLOEXEC 0x80000
#define EP_NONBLOCK 0x800

/* 1 when epoll_wait() gives an event for DATA with one of the events
 * WANT, 0 when it does not, and -1 for an error. */
static int ep_wait(int ep, uint64_t data, unsigned want, int timeout)
{
    struct lepoll_event ev[8];
    int n = epoll_wait(ep, ev, 8, timeout), i, hit = 0;
    for (i = 0; i < n; i++)
        if (ev[i].data == data && (ev[i].events & want))
            hit = 1;
    return n < 0 ? -1 : hit;
}

static void *ep_wake(void *arg)
{
    uint64_t one = 1;
    usleep(50000);
    write(*(int *)arg, &one, 8);
    return NULL;
}

static term ep(env_t *env, int argc, const term *argv)
{
    struct lepoll_event a, b;
    uint64_t one = 1, thread;
    int e, efd, sv[2], ok = 0;
    char c = 'x';
    (void)argc, (void)argv;
    if ((e = epoll_create1(EP_CLOEXEC)) < 0) {
        ok = -*__errno_location();
        RET(env ? enif_make_int(env, ok) : (term)ok);
    }
    efd = eventfd(0, EP_NONBLOCK | EP_CLOEXEC);
    if (efd < 0 || socketpair(1, 1, 0, sv)) { /* AF_UNIX, SOCK_STREAM */
        close(e);
        RET(env ? enif_make_int(env, -1000) : (term)-1000);
    }
    a.events = EP_IN | EP_ET;
    a.data = 1;
    b.events = EP_IN | EP_OUT | EP_RDHUP | EP_ET;
    b.data = 2;
    if (!epoll_ctl(e, 1, efd, &a) && !epoll_ctl(e, 1, sv[0], &b)) /* EPOLL_CTL_ADD */
        ok++;
    /* The socket can take data: one event, and no event after it. */
    if (ep_wait(e, 2, EP_OUT, 1000) == 1)
        ok++;
    if (epoll_wait(e, &a, 1, 0) == 0)
        ok++;
    /* A write to the eventfd: one event, and no event after it. */
    if (write(efd, &one, 8) == 8 && ep_wait(e, 1, EP_IN, 1000) == 1)
        ok++;
    if (epoll_wait(e, &a, 1, 0) == 0)
        ok++;
    /* A write of another thread wakes a wait. */
    if (!pthread_create(&thread, NULL, ep_wake, &efd)) {
        if (ep_wait(e, 1, EP_IN, 5000) == 1)
            ok++;
        pthread_join(thread, NULL);
    }
    /* Data of the peer, and then the close of the peer. */
    if (write(sv[1], &c, 1) == 1 && ep_wait(e, 2, EP_IN, 1000) == 1 && read(sv[0], &c, 1) == 1)
        ok++;
    close(sv[1]);
    if (ep_wait(e, 2, EP_RDHUP | EP_HUP, 1000) == 1)
        ok++;
    /* EPOLL_CTL_DEL: no event of the eventfd after it. */
    if (!epoll_ctl(e, 2, efd, NULL) && write(efd, &one, 8) == 8 && ep_wait(e, 1, ~0u, 100) == 0)
        ok++;
    close(sv[0]);
    close(efd);
    close(e);
    RET(env ? enif_make_int(env, ok) : (term)ok);
}

static struct func funcs[] = {
    { "regs", 0, regs, 0 },         { "threads", 1, threads, 0 },
    { "sort", 1, sort, 0 },         { "resource", 0, resource, 0 },
    { "dtors", 0, dtors, 0 },       { "schedule", 1, schedule, 0 },
    { "enif_thread", 1, enif_thread, 0 }, { "jump", 0, jump, 0 },
    { "sig", 0, sig, 0 },           { "walk", 1, walk, 0 },
    { "unwind", 0, unwind, 0 },     { "mask", 0, mask, 0 },
    { "deps", 0, deps, 0 },         { "dl", 0, dl, 0 },
    { "ep", 0, ep, 0 },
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
