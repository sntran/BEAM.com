/*
 * A small NIF of macOS for the check of beam_com_nif_macho.c: scripts/steps.sh
 * (step_test) links it with ld64.lld, with chained fixups, and
 * tests/cosmo/nif_so_check.c loads it and calls probe/0 two times.
 *
 * probe/0 uses a static mutex of macOS, a thread-local variable, a
 * constructor, a pointer to an import, a pointer to a pointer of the
 * dylib, and a weak import that does not exist. It gives
 * 42 * 1000000 + T * 1000 + 7 * 10 + 0, with T = 6 and then 7.
 *
 * It has no header: the types of erl_nif.h are written here, and the
 * imports come from macho_probe.tbd.
 */
typedef unsigned long u64;

struct func {
    const char *name;
    unsigned arity;
    u64 (*fptr)(void *, int, const u64 *);
    unsigned flags;
};

struct entry {
    int major, minor;
    const char *name;
    int num;
    struct func *funcs;
    void *load, *reload, *upgrade, *unload;
    const char *vm_variant;
    unsigned options;
    unsigned long sizeof_resource_type_init;
    const char *min_erts;
};

int pthread_mutex_lock(void *);
int pthread_mutex_unlock(void *);
void *malloc(unsigned long);
void free(void *);
unsigned long strlen(const char *);
extern int no_such_function(void) __attribute__((weak_import));
struct entry *nif_init(void);

/* PTHREAD_MUTEX_INITIALIZER of macOS. */
static struct {
    long sig;
    char opaque[56];
} mu = { 0x32AAABA7, { 0 } };

static __thread int tl = 5;
static unsigned long (*volatile len_fn)(const char *) = strlen;
static volatile int ctor_ran;
static const char *const text = "chained";
static const char *const *volatile text_p = &text;

__attribute__((constructor)) static void init(void)
{
    ctor_ran = 40 + (int)len_fn("ab");
}

static u64 probe(void *env, int argc, const u64 *argv)
{
    int v;
    char *p;
    (void)env, (void)argc, (void)argv;
    pthread_mutex_lock(&mu);
    v = ++tl;
    pthread_mutex_unlock(&mu);
    p = malloc(16);
    free(p);
    return (u64)ctor_ran * 1000000 + (u64)v * 1000 + len_fn(*text_p) * 10 + (no_such_function ? 1 : 0);
}

static struct func funcs[] = { { "probe", 0, probe, 0 } };
static struct entry e = { 2, 16, "macho_probe", 1, funcs, 0, 0, 0, 0, "beam.vanilla", 1, 0, "erts-14.0" };

struct entry *nif_init(void)
{
    return &e;
}
