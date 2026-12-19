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
 *   aarch64-linux-cosmo-gcc -O2 -fPIC -shared -nostdlib -nostdinc -o so_probe.so so_probe.c
 *   x86_64-linux-cosmo-gcc -O2 -fPIC -shared -nostdlib -nostdinc -o so_probe_x86_64.so so_probe.c
 *
 * tests/programs/so_probe_check.erl loads it in beam.com, and
 * tests/cosmo/nif_so_check.c -w calls the functions of arity 0 with no
 * ERTS (with no ERTS, each function gives its number, and unwind() gives
 * 1 + 10 * Stub when each value is right).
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
 *   unwind()        {5, Personality, Cleanups, Frames, Stub}: the unwinder
 *                   calls the personality routine of probe_h(), the
 *                   cleanup of the exception, and the callback of
 *                   _Unwind_Backtrace(). Stub is 1 when the slot of the
 *                   personality routine holds an enter stub (Windows).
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
    CLOBBER(); /* the return to the program has other values too */
    if (!env)
        return ok ? seen : 0;
    return enif_make_atom(env, ok ? "ok" : "bad_snprintf");
}

static unsigned key;
static int key_ok, once = 0, onces, dtors_key;

static void key_dtor(void *p)
{
    CLOBBER();
    if (p)
        atomic_add(&dtors_key, 1);
}

static void once_init(void)
{
    CLOBBER();
    atomic_add(&onces, 1);
}

static void *thread_main(void *arg)
{
    /* A variadic call at the top of the stack of the thread. */
    if (!printf_ok())
        return NULL;
    CLOBBER();
    pthread_once(&once, once_init);
    CLOBBER();
    usleep(1000);
    CLOBBER();
    if (key_ok)
        pthread_setspecific(key, arg);
    return arg;
}

static term threads(env_t *env, int argc, const term *argv)
{
    uint64_t t[64];
    int n, i, made = 0;
    (void)argc;
    if (!enif_get_int(env, argv[0], &n) || n < 1 || n > 64)
        return enif_make_badarg(env);
    CLOBBER();
    if (!key_ok)
        key_ok = !pthread_key_create(&key, key_dtor);
    for (i = 0; i < n; i++)
        if (!pthread_create(&t[made], NULL, thread_main, &t[i]))
            made++;
    CLOBBER();
    for (i = 0; i < made; i++)
        pthread_join(t[i], NULL);
    return enif_make_tuple(env, 3, enif_make_int(env, made),
                           enif_make_int(env, __atomic_load_n(&dtors_key, __ATOMIC_SEQ_CST)),
                           enif_make_int(env, onces));
}

static int cmp(const void *a, const void *b)
{
    int x = *(const int *)a, y = *(const int *)b;
    CLOBBER();
    return x < y ? -1 : x > y;
}

static term sort(env_t *env, int argc, const term *argv)
{
    unsigned n, i;
    term list = argv[0], head, *out;
    int *v;
    (void)argc;
    if (!enif_get_list_length(env, list, &n) || n > 100000)
        return enif_make_badarg(env);
    v = malloc((n ? n : 1) * sizeof(*v));
    out = malloc((n ? n : 1) * sizeof(*out));
    if (!v || !out) {
        free(v);
        free(out);
        return enif_make_badarg(env);
    }
    for (i = 0; i < n && enif_get_list_cell(env, list, &head, &list); i++)
        if (!enif_get_int(env, head, &v[i]))
            break;
    if (i < n) {
        free(v);
        free(out);
        return enif_make_badarg(env);
    }
    qsort(v, n, sizeof(*v), cmp);
    for (i = 0; i < n; i++)
        out[i] = enif_make_int(env, v[i]);
    list = enif_make_list_from_array(env, out, n);
    free(v);
    free(out);
    return list;
}

static void *rtype;
static int dtors_res;

static void res_dtor(env_t *env, void *obj)
{
    (void)env, (void)obj;
    CLOBBER();
    atomic_add(&dtors_res, 1);
}

static term resource(env_t *env, int argc, const term *argv)
{
    void *r;
    term t;
    (void)argc, (void)argv;
    if (!rtype || !(r = enif_alloc_resource(rtype, 16)))
        return enif_make_badarg(env);
    t = enif_make_resource(env, r);
    enif_release_resource(r);
    CLOBBER();
    return t;
}

static term dtors(env_t *env, int argc, const term *argv)
{
    (void)argc, (void)argv;
    return enif_make_int(env, __atomic_load_n(&dtors_res, __ATOMIC_SEQ_CST));
}

static term step(env_t *env, int argc, const term *argv)
{
    int n, done;
    term next[2];
    (void)argc;
    CLOBBER();
    if (!enif_get_int(env, argv[0], &n) || !enif_get_int(env, argv[1], &done))
        return enif_make_badarg(env);
    if (done >= n)
        return enif_make_int(env, done);
    next[0] = argv[0];
    next[1] = enif_make_int(env, done + 1);
    return enif_schedule_nif(env, "schedule", 0, step, 2, next);
}

static term schedule(env_t *env, int argc, const term *argv)
{
    term args[2];
    (void)argc;
    args[0] = argv[0];
    args[1] = enif_make_int(env, 0);
    return enif_schedule_nif(env, "schedule", 0, step, 2, args);
}

static int ethreads;

static void *ethread_main(void *arg)
{
    CLOBBER();
    usleep(1000);
    atomic_add(&ethreads, 1);
    return arg;
}

static term enif_thread(env_t *env, int argc, const term *argv)
{
    void *t[64];
    int n, i, made = 0;
    (void)argc;
    if (!enif_get_int(env, argv[0], &n) || n < 1 || n > 64)
        return enif_make_badarg(env);
    __atomic_store_n(&ethreads, 0, __ATOMIC_SEQ_CST);
    for (i = 0; i < n; i++)
        if (!enif_thread_create("so_probe", &t[made], ethread_main, NULL, NULL))
            made++;
    for (i = 0; i < made; i++)
        enif_thread_join(t[i], NULL);
    CLOBBER();
    return enif_make_int(env, __atomic_load_n(&ethreads, __ATOMIC_SEQ_CST));
}

static int load(env_t *env, void **priv, term info)
{
    (void)priv, (void)info;
    CLOBBER();
    rtype = enif_open_resource_type(env, NULL, "probe", res_dtor, 1, NULL);
    return rtype ? 0 : 1;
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
    return env ? enif_make_int(env, ok) : (term)ok;
}

/* The signals of Linux: SIGURG (23) does nothing by default. */
static volatile int sig_hits, sig_num;

static void on_sig(int s, void *si, void *ctx)
{
    (void)si, (void)ctx;
    CLOBBER();
    sig_num = s;
    sig_hits++;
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
        return env ? enif_make_int(env, -1) : (term)-1;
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
    return env ? enif_make_int(env, ok) : (term)ok;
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
    return 0;
}

static term walk(env_t *env, int argc, const term *argv)
{
    struct bin b;
    char path[1024];
    size_t i;
    (void)argc;
    if (!enif_inspect_binary(env, argv[0], &b) || b.size >= sizeof(path))
        return enif_make_badarg(env);
    for (i = 0; i < b.size; i++)
        path[i] = (char)b.data[i];
    path[b.size] = 0;
    walk_files = walk_dirs = 0;
    if (nftw(path, on_walk, 8, 1) != 0) /* FTW_PHYS */
        return enif_make_int(env, -1);
    return enif_make_int(env, walk_files * 10 + walk_dirs);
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
    return 8; /* _URC_CONTINUE_UNWIND */
}

static void probe_cleanup(int reason, struct uexc *e)
{
    (void)reason, (void)e;
    CLOBBER();
    atomic_add(&cleanups, 1);
}

__attribute__((used, noinline)) static int raise_it(void)
{
    probe_exc.cls = 0x50524f4245000000ull; /* "PROBE" */
    probe_exc.cleanup = probe_cleanup;
    CLOBBER();
    return _Unwind_RaiseException(&probe_exc);
}

int probe_h(void);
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
    return 0; /* _URC_NO_REASON */
}

/* The slot of the personality routine: on Windows, the loader puts an
 * enter stub there. */
extern void *const probe_slot __asm__("DW.ref.probe_personality");

static term unwind(env_t *env, int argc, const term *argv)
{
    int r, n = 0, stub = probe_slot != (void *)probe_personality;
    (void)argc, (void)argv;
    pers_calls = cleanups = 0;
    r = probe_h();
    _Unwind_DeleteException(&probe_exc);
    _Unwind_Backtrace(trace, &n);
    if (!env)
        return r == 5 && pers_calls >= 1 && cleanups == 1 && n >= 2
                   ? 1 + 10 * (term)stub
                   : (term)r * 1000000 + (term)pers_calls * 10000 + (term)cleanups * 100 +
                         (term)(n > 99 ? 99 : n);
    return enif_make_tuple(env, 5, enif_make_int(env, r), enif_make_int(env, pers_calls),
                           enif_make_int(env, cleanups), enif_make_int(env, n),
                           enif_make_int(env, stub));
}

/* ErlNifFunc and ErlNifEntry of erl_nif.h, NIF 2.16. */
struct func {
    const char *name;
    unsigned arity;
    term (*fptr)(env_t *, int, const term *);
    unsigned flags;
};
static struct func funcs[] = {
    { "regs", 0, regs, 0 },         { "threads", 1, threads, 0 },
    { "sort", 1, sort, 0 },         { "resource", 0, resource, 0 },
    { "dtors", 0, dtors, 0 },       { "schedule", 1, schedule, 0 },
    { "enif_thread", 1, enif_thread, 0 }, { "jump", 0, jump, 0 },
    { "sig", 0, sig, 0 },           { "walk", 1, walk, 0 },
    { "unwind", 0, unwind, 0 },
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
