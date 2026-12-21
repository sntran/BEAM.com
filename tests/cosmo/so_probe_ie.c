/*
 * so_probe_ie: a small NIF library of Linux with thread-local data of the
 * initial exec model, for the loader of c_src/cosmo/beam_com_nif_so.c:
 * the relocations R_X86_64_TPOFF64 on x86_64 and R_AARCH64_TLS_TPREL64 on
 * aarch64. On x86_64, the loader loads it on Linux, FreeBSD, NetBSD and
 * OpenBSD.
 *
 * tests/cosmo/so_probe.sh builds it with the compilers of cosmocc, as
 * so_probe_ie.so (aarch64) and so_probe_ie_x86_64.so. scripts/steps.sh
 * calls ie() with tests/cosmo/nif_so_check.c -c ie, and
 * tests/programs/so_probe_check.erl calls it in beam.com.
 *
 *   ie()  5: 4 threads of pthread_create() each see the initial values,
 *         and then their own values; the values of the calling thread do
 *         not change.
 */
typedef __UINT64_TYPE__ uint64_t;
typedef __SIZE_TYPE__ size_t;
#define NULL ((void *)0)

typedef uint64_t term;
typedef void env_t;

term enif_make_int(env_t *, int);
int pthread_create(uint64_t *, const void *, void *(*)(void *), void *);
int pthread_join(uint64_t, void **);
int sched_yield(void);

/* A local symbol (the relocation has no symbol) and a global symbol. */
static __thread int ie_local __attribute__((tls_model("initial-exec"))) = 7;
__thread int so_probe_ie_global __attribute__((tls_model("initial-exec")));

struct job {
    uint64_t thread;
    int k, ok;
};

static void *job_main(void *arg)
{
    struct job *j = arg;
    int i, ok = ie_local == 7 && so_probe_ie_global == 0;
    ie_local = 100 + j->k;
    so_probe_ie_global = j->k;
    for (i = 0; i < 100; i++)
        sched_yield();
    j->ok = ok && ie_local == 100 + j->k && so_probe_ie_global == j->k;
    return NULL;
}

static term ie(env_t *env, int argc, const term *argv)
{
    static int calls;
    struct job jobs[4];
    int i, ok = 0, mine = 1000 + __atomic_add_fetch(&calls, 1, __ATOMIC_RELAXED);
    (void)argc, (void)argv;
    ie_local = mine;
    so_probe_ie_global = -mine;
    for (i = 0; i < 4; i++) {
        jobs[i].k = i + 1;
        jobs[i].ok = 0;
        if (pthread_create(&jobs[i].thread, NULL, job_main, &jobs[i]))
            jobs[i].thread = 0;
    }
    for (i = 0; i < 4; i++)
        if (jobs[i].thread) {
            pthread_join(jobs[i].thread, NULL);
            ok += jobs[i].ok;
        }
    if (ie_local == mine && so_probe_ie_global == -mine)
        ok++;
    return env ? enif_make_int(env, ok) : (term)ok;
}

/* ErlNifFunc and ErlNifEntry of erl_nif.h, NIF 2.16. */
struct func {
    const char *name;
    unsigned arity;
    term (*fptr)(env_t *, int, const term *);
    unsigned flags;
};
static struct func funcs[] = {
    { "ie", 0, ie, 0 },
};
static struct {
    int major, minor;
    const char *name;
    int num_of_funcs;
    struct func *funcs;
    void *load, *reload, *upgrade, *unload;
    const char *vm_variant;
    unsigned options;
    size_t sizeof_rt_init;
    const char *min_erts;
} entry = { 2, 16, "so_probe_ie", 1, funcs, NULL, NULL, NULL, NULL,
            "beam.vanilla", 1, 40, "erts-14.0" };

void *nif_init(void)
{
    return &entry;
}
