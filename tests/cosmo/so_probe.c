/*
 * so_probe: a small NIF library of Linux for aarch64, for the loader of
 * c_src/cosmo/beam_com_nif_so.c on Windows on ARM64. Each function of the
 * library that the program calls puts other values in x18 and x28, as the
 * code of a compiler for Linux can do. Windows keeps the address of the
 * TEB in x18, and Cosmopolitan keeps its thread pointer in x28. The
 * loader must give both back to the program at each call of the program
 * and at each return to it.
 *
 * scripts/steps.sh and build.yml build it with the aarch64 compiler of
 * cosmocc, as a shared object of Linux:
 *
 *   aarch64-linux-cosmo-gcc -O2 -fPIC -shared -nostdlib -nostdinc -o so_probe.so so_probe.c
 *
 * tests/programs/so_probe_check.erl loads it in beam.com, and
 * tests/cosmo/nif_so_check.c -w calls the function regs with no ERTS.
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
/* tests/cosmo/nif_so_check.c: x18 as the program sees it, or 0 when x28
 * is not the thread pointer of the program. beam.com has none. */
__attribute__((weak)) uint64_t bcn_probe_x18(void);

/* Other values in x18 and x28, as the code of the library can have them.
 * The compiler keeps x28 for the caller, and the program cannot rely on
 * x18. */
#define CLOBBER()                                                                                  \
    __asm__ volatile("mov x18, #0x5a5a\n\tmov x28, #0x7777" ::: "x18", "x28", "memory")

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
    { "enif_thread", 1, enif_thread, 0 },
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
