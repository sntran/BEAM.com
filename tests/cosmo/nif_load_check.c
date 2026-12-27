/*
 * The checks of the loader of native NIF objects
 * (c_src/cosmo/beam_com_nif.c), with no ERTS. tests/cosmo/nif_load_objs.sh
 * makes the test objects (nif_load_obj_a.c and nif_load_obj_b.c, joined
 * with `ld -r`, for x86_64 and aarch64) and nif_load_objs.h with their
 * bytes. The check loads the object of its CPU, calls its functions, and
 * checks the errors and broken objects. step_test of scripts/steps.sh
 * builds it, and tests/run.sh runs it on each system. The last line is
 * "nif_load_check: ok".
 */
#define BEAM_COM_NIF_TEST
#include "../../c_src/cosmo/beam_com_nif.c"
#include "nif_load_objs.h"

#include <fcntl.h>
#include <math.h>
#include <pthread.h>
#include <sys/socket.h>

static int failures;

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond)) {                                                         \
            fprintf(stderr, "nif_load_check: line %d: %s\n", __LINE__, #cond); \
            failures++;                                                        \
        }                                                                      \
    } while (0)

/* The program gives these to the object. */
int host_value = 10;
int host_add(int a, int b) { return a + b; }

#if defined(__x86_64__)
#define TLS_REGS                                                               \
    TLS_REG(rbx) TLS_REG(rcx) TLS_REG(rdx) TLS_REG(rdi) TLS_REG(rsi)           \
    TLS_REG(rbp) TLS_REG(r8) TLS_REG(r9) TLS_REG(r10) TLS_REG(r11)             \
    TLS_REG(r12) TLS_REG(r13) TLS_REG(r14) TLS_REG(r15) TLS_REG(rax)
#define TLS_REG(r)                                                             \
    extern char get_tls_##r[] __asm__("__get_tls_" #r);                        \
    extern char add_tls_##r[] __asm__("__add_tls_" #r);
TLS_REGS
#undef TLS_REG
#endif

#define SYM(n) { #n, (void *)&n }
static const struct {
    const char *name;
    void *addr;
} host_syms[] = {
    SYM(host_add), SYM(host_value), SYM(snprintf), SYM(strlen), SYM(memcpy),
    SYM(memset), SYM(qsort), SYM(malloc), SYM(free), SYM(sqrt), SYM(pow),
    SYM(floor), SYM(__errno_location), SYM(SOL_SOCKET), SYM(SO_REUSEADDR),
#if defined(__x86_64__)
    /* The thread pointer, for the code of cosmocc. */
#define TLS_REG(r) { "__get_tls_" #r, get_tls_##r }, { "__add_tls_" #r, add_tls_##r },
    TLS_REGS
#undef TLS_REG
#endif
};

/* The lookup gives no address for this name. */
static const char *missing_name;
static int lookups, quiet;

static void *lookup(const char *name)
{
    size_t i;
    lookups++;
    if (missing_name && !strcmp(name, missing_name))
        return NULL;
    for (i = 0; i < sizeof(host_syms) / sizeof(host_syms[0]); i++)
        if (!strcmp(host_syms[i].name, name))
            return host_syms[i].addr;
    if (!quiet && strcmp(name, "host_missing"))
        fprintf(stderr, "nif_load_check: the object asks for %s\n", name);
    return NULL;
}

struct dwarf_eh_bases {
    void *tbase, *dbase, *func;
};
const void *_Unwind_Find_FDE(const void *pc, struct dwarf_eh_bases *bases);

static int contains(const char *text, const char *part)
{
    if (strstr(text, part))
        return 1;
    fprintf(stderr, "nif_load_check: no \"%s\" in \"%s\"\n", part, text);
    return 0;
}

/* A load that must fail, with PART in its error. */
static void refused(const unsigned char *bytes, size_t size, const char *part)
{
    char err[512];
    struct bcn_module *m = bcn_load(bytes, size, lookup, err, sizeof(err));
    CHECK(m == NULL);
    if (m)
        free_module(m);
    else
        CHECK(contains(err, part));
}

/* The functions of the TLS object (nif_load_tls.c, nif_load_tls_asm.S). */
struct tls_fns {
    int (*get)(void), (*ctor)(void), (*zsum)(int), (*ie)(void);
    int (*gd)(void), (*ld)(void), (*big)(void);
    void *(*addr)(void);
};

static int tls_fns_of(struct bcn_module *m, struct tls_fns *f)
{
    *(void **)&f->get = bcn_symbol(m, "t_get");
    *(void **)&f->ctor = bcn_symbol(m, "t_constructor_value");
    *(void **)&f->zsum = bcn_symbol(m, "t_zero_sum");
    *(void **)&f->ie = bcn_symbol(m, "t_ie_get");
    *(void **)&f->gd = bcn_symbol(m, "t_gd");
    *(void **)&f->ld = bcn_symbol(m, "t_ld");
    *(void **)&f->big = bcn_symbol(m, "t_big_end");
    *(void **)&f->addr = bcn_symbol(m, "t_address");
    return f->get && f->ctor && f->zsum && f->ie && f->gd && f->ld && f->big && f->addr;
}

/* The checks of a thread that did not use the module: each variable has
 * its initial value, then the thread changes its own copy. Gives the
 * number of the first check that failed, or 0. */
static int tls_fresh(const struct tls_fns *f)
{
    if (f->get() != 4) return 1;
    if (f->zsum(7) != 0) return 2;
    if (f->ie() != 43) return 3;
    if (f->gd() != 41) return 4;
    if (f->ld() != 42) return 5;
    if (f->big() != 0) return 6;
    if (f->get() != 5) return 7;
    if (f->zsum(9) != 7 * 100) return 8;
    if (f->ie() != 44 || f->gd() != 42 || f->ld() != 43) return 9;
    return 0;
}

/* A thread that waits until GO, then runs tls_fresh. */
struct tls_thread {
    pthread_t tid;
    pthread_mutex_t mu;
    pthread_cond_t cv;
    int go;
    const struct tls_fns *f;
    int result;
    void *addr;
};

static void *tls_thread_main(void *arg)
{
    struct tls_thread *t = arg;
    pthread_mutex_lock(&t->mu);
    while (!t->go)
        pthread_cond_wait(&t->cv, &t->mu);
    pthread_mutex_unlock(&t->mu);
    if (t->f) {
        t->result = tls_fresh(t->f);
        t->addr = t->f->addr();
    }
    return NULL;
}

static void tls_thread_start(struct tls_thread *t)
{
    memset(t, 0, sizeof(*t));
    t->result = -1;
    pthread_mutex_init(&t->mu, NULL);
    pthread_cond_init(&t->cv, NULL);
    pthread_create(&t->tid, NULL, tls_thread_main, t);
}

static void tls_thread_run(struct tls_thread *t, const struct tls_fns *f)
{
    pthread_mutex_lock(&t->mu);
    t->f = f;
    t->go = 1;
    pthread_cond_signal(&t->cv);
    pthread_mutex_unlock(&t->mu);
    pthread_join(t->tid, NULL);
}

/* Thread-local data: a thread that started before the load, the thread
 * that loads (with a constructor), a thread that starts after the load,
 * and a second module of the same object. */
static void tls_checks(const unsigned char *tls, size_t tlsn, const unsigned char *big, size_t bign)
{
    struct tls_thread before, after;
    struct tls_fns f, f2;
    struct bcn_module *m, *m2;
    char err[512];

    tls_thread_start(&before);
    m = bcn_load(tls, tlsn, lookup, err, sizeof(err));
    if (!m) {
        fprintf(stderr, "nif_load_check: the load of the TLS object failed: %s\n", err);
        failures++;
        tls_thread_run(&before, NULL);
        return;
    }
    CHECK(tls_fns_of(m, &f));
    if (failures)
        return;
    /* The constructor ran in this thread: 3 + 1. */
    CHECK(f.ctor() == 4);
    CHECK(f.get() == 5);
    CHECK(f.zsum(1) == 0 && f.ie() == 43 && f.gd() == 41 && f.ld() == 42 && f.big() == 0);
    tls_thread_run(&before, &f);
    CHECK(before.result == 0);
    if (before.result)
        fprintf(stderr, "nif_load_check: the thread before the load: check %d\n", before.result);
    tls_thread_start(&after);
    tls_thread_run(&after, &f);
    CHECK(after.result == 0);
    if (after.result)
        fprintf(stderr, "nif_load_check: the thread after the load: check %d\n", after.result);
    CHECK(before.addr != f.addr() && after.addr != f.addr());
    /* The other threads did not change the data of this thread. */
    CHECK(f.get() == 6 && f.zsum(0) == 100 && f.ie() == 44 && f.gd() == 42 && f.ld() == 43);

    /* A second module of the object has its own data. */
    m2 = bcn_load(tls, tlsn, lookup, err, sizeof(err));
    CHECK(m2 != NULL);
    if (m2 && tls_fns_of(m2, &f2)) {
        CHECK(f2.ctor() == 4 && f2.get() == 5 && f2.gd() == 41);
        CHECK(f.get() == 7 && f.gd() == 43);
        CHECK(f2.addr() != f.addr());
        free_module(m2);
    }
    free_module(m);
    refused(big, bign, "larger than");
}

#if defined(__aarch64__)
/* The memory that reserve() takes. */
static struct held {
    uintptr_t addr;
    size_t size;
} *held;
static size_t nheld, held_cap;

static void hold(uintptr_t addr, size_t size)
{
    if (nheld == held_cap) {
        held_cap = held_cap ? 2 * held_cap : 1024;
        held = realloc(held, held_cap * sizeof(*held));
        if (!held)
            abort();
    }
    held[nheld].addr = addr;
    held[nheld].size = size;
    nheld++;
}

/* Takes each free part of [LO, HI) with PROT_NONE memory: a part of 16
 * MiB, else each free page of 64 KiB of the part. Thus the loader finds
 * no free memory there. */
static void reserve(uintptr_t lo, uintptr_t hi)
{
    int flags = MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE;
    uintptr_t a, b;

    for (a = lo; a < hi; a += BCN_STEP) {
        size_t n = hi - a < BCN_STEP ? hi - a : BCN_STEP;
        if (map_at(a, n, PROT_NONE, flags)) {
            hold(a, n);
            continue;
        }
        for (b = a; b < a + n; b += BCN_PAGE)
            if (map_at(b, BCN_PAGE, PROT_NONE, flags))
                hold(b, BCN_PAGE);
    }
}

static void release(void)
{
    while (nheld) {
        nheld--;
        munmap((void *)held[nheld].addr, held[nheld].size);
    }
    free(held);
    held = NULL;
    held_cap = 0;
}

/* aarch64: a module within 2 GB of the program for an object with a
 * PREL32 to the program, also when the memory above the program is free
 * only after 2 GB. */
static void prel_checks(void)
{
    uintptr_t start = (uintptr_t)__executable_start, lo, hi;
    int (*prel_value)(void);
    char err[512];
    struct bcn_module *m;

    reserve(align_up((uintptr_t)_end, BCN_PAGE), start + 0xA0000000u);
    m = bcn_load(prel_aarch64, sizeof(prel_aarch64), lookup, err, sizeof(err));
    CHECK(m != NULL);
    if (m) {
        bcn_range(m, &lo, &hi);
        printf("nif_load_check: with a PREL32, the module is at %p to %p\n", (void *)lo, (void *)hi);
        CHECK(hi <= start + 0x80000000u && (uintptr_t)_end <= lo + 0x80000000u);
        CHECK((*(void **)&prel_value = bcn_symbol(m, "prel_value")) != NULL);
        if (prel_value)
            CHECK(prel_value() == host_value);
        free_module(m);
    } else {
        fprintf(stderr, "nif_load_check: the load with a PREL32 failed: %s\n", err);
    }
    release();
}

/* aarch64: no free memory near the program (as on macOS 27, issue #27
 * of tailwind.com). An object goes below the program when the memory
 * above it is in use. An object with a PC-relative reference to the
 * program then gets an error that names the symbol, and an object of
 * the large code model goes far from the program. */
static void far_checks(const unsigned char *obj, size_t objn)
{
    uintptr_t start = (uintptr_t)__executable_start, range = 0x100000000ull;
    uintptr_t bottom = start > range ? start - range : BCN_PAGE, lo, hi;
    int (*a_host)(void), (*far_call)(int, int *), e = 0, v;
    void *(*far_dso)(void);
    char err[512];
    struct bcn_module *m;

    /* The program must have room for the module below it. */
    if (start < bottom + (64u << 20)) {
        printf("nif_load_check: no room below the program at %p, no check of a module far from it\n",
               (void *)start);
        return;
    }
    prel_checks();
    reserve(align_up((uintptr_t)_end, BCN_PAGE), start + range);
    m = bcn_load(obj, objn, lookup, err, sizeof(err));
    CHECK(m != NULL);
    if (m) {
        bcn_range(m, &lo, &hi);
        printf("nif_load_check: below the program, the module is at %p to %p\n", (void *)lo, (void *)hi);
        CHECK(hi <= start && lo >= bottom);
        CHECK((*(void **)&a_host = bcn_symbol(m, "a_host")) != NULL);
        if (a_host) {
            v = host_value;
            CHECK(a_host() == v + 1 + 100 && host_value == v + 1);
        }
        free_module(m);
    } else {
        fprintf(stderr, "nif_load_check: the load below the program failed: %s\n", err);
    }

    reserve(bottom, start);
    refused(obj, objn, "no free memory near the program");
    refused(obj, objn, "a PC-relative relocation of");
    m = bcn_load(far_aarch64, sizeof(far_aarch64), lookup, err, sizeof(err));
    CHECK(m != NULL);
    if (m) {
        bcn_range(m, &lo, &hi);
        printf("nif_load_check: far from the program, the module is at %p to %p\n", (void *)lo, (void *)hi);
        CHECK(hi <= bottom || lo >= start + range);
        CHECK((*(void **)&far_call = bcn_symbol(m, "far_call")) != NULL);
        if (far_call) {
            v = host_value;
            CHECK(far_call(5, &e) == 5 + v + 1 + 10 * 1000 + 100000);
            CHECK(e == EINVAL && host_value == v + 1);
            CHECK(far_call(5, &e) == 5 + v + 2 + 10 * 1000 + 200000);
        }
        CHECK((*(void **)&far_dso = bcn_symbol(m, "far_dso")) != NULL);
        if (far_dso) {
            void *d = far_dso();
            CHECK((uintptr_t)d >= lo && (uintptr_t)d < hi);
        }
        free_module(m);
    } else {
        fprintf(stderr, "nif_load_check: the load far from the program failed: %s\n", err);
    }
    release();
}
#endif

/* The loader never crashes on a broken object: random changes in a copy
 * of the object with no constructors (so no broken code runs). */
static void broken_objects(const unsigned char *obj, size_t size)
{
    unsigned char *copy = malloc(size);
    unsigned seed = 12345, round, k, loaded = 0, rounds = 3000;
    char err[512];

    quiet = 1;
    for (round = 0; round < rounds; round++) {
        memcpy(copy, obj, size);
        for (k = 0; k < 1 + round % 8; k++) {
            seed = seed * 1103515245u + 12345u;
            copy[(seed >> 8) % size] ^= (unsigned char)(1u << ((seed >> 4) & 7));
        }
        {
            struct bcn_module *m = bcn_load(copy, size, lookup, err, sizeof(err));
            if (m) {
                loaded++;
                free_module(m);
            } else {
                CHECK(err[0] != '\0');
            }
        }
    }
    quiet = 0;
    free(copy);
    printf("nif_load_check: %u of %u broken objects loaded, none crashed\n", loaded, rounds);
}

int main(void)
{
#if defined(__x86_64__)
    const unsigned char *obj = obj_x86_64, *other = obj_aarch64, *objb = objb_x86_64;
    const unsigned char *tls = tls_x86_64, *tlsbig = tlsbig_x86_64, *dead = dead_x86_64;
    size_t tlsbign = sizeof(tlsbig_x86_64), deadn = sizeof(dead_x86_64);
    size_t objn = sizeof(obj_x86_64), othern = sizeof(obj_aarch64), objbn = sizeof(objb_x86_64);
    size_t tlsn = sizeof(tls_x86_64);
    uintptr_t limit = 0x80000000u;
#else
    const unsigned char *obj = obj_aarch64, *other = obj_x86_64, *objb = objb_aarch64;
    const unsigned char *tls = tls_aarch64, *tlsbig = tlsbig_aarch64, *dead = dead_aarch64;
    size_t tlsbign = sizeof(tlsbig_aarch64), deadn = sizeof(dead_aarch64);
    size_t objn = sizeof(obj_aarch64), othern = sizeof(obj_x86_64), objbn = sizeof(objb_aarch64);
    size_t tlsn = sizeof(tls_aarch64);
    uintptr_t limit = (uintptr_t)__executable_start + 0x100000000ull;
#endif
    char err[512], buf[64];
    struct bcn_module *m, *m2;
    uintptr_t lo, hi;
    int sock = 0, reuse = 0, x;
    int (*a_constructors)(void), (*a_switch)(int), (*a_system_values)(int *, int *);
    int (*a_format)(char *, size_t, int), (*a_sort)(void), (*a_call_table)(int, int);
    int (*a_host)(void), (*a_weak_is_null)(void), (*a_other_part)(void), (*a_bss)(void);
    int (*a_bump)(void), (*a_heap)(void), (*bump2)(void);
    double (*a_float)(double);
    int *a_global, *a_global2;
    struct dwarf_eh_bases bases;
    static const int switch_values[9] = { 10, 21, 32, 43, 54, 65, 76, 87, -1 };

    printf("nif_load_check: the program is at %p to %p\n", (void *)__executable_start, (void *)_end);
    m = bcn_load(obj, objn, lookup, err, sizeof(err));
    if (!m) {
        fprintf(stderr, "nif_load_check: the load failed: %s\n", err);
        return 1;
    }
    bcn_range(m, &lo, &hi);
    printf("nif_load_check: the module is at %p to %p\n", (void *)lo, (void *)hi);
    CHECK(lo >= (uintptr_t)_end);
    CHECK(hi <= limit);

#define GET(name) CHECK((*(void **)&name = bcn_symbol(m, #name)) != NULL)
    GET(a_constructors);
    GET(a_switch);
    GET(a_system_values);
    GET(a_format);
    GET(a_sort);
    GET(a_call_table);
    GET(a_host);
    GET(a_weak_is_null);
    GET(a_other_part);
    GET(a_bss);
    GET(a_float);
    GET(a_bump);
    GET(a_heap);
    GET(a_global);
    if (failures)
        return 1;
    CHECK(bcn_symbol(m, "f_inc") == NULL); /* a local function */
    CHECK(bcn_symbol(m, "no_such_symbol") == NULL);
    /* Two NAME_nif_init functions: no entry. One: that function. */
    CHECK(bcn_nif_init(m) == NULL);
    {
        struct bcn_module *mb = bcn_load(objb, objbn, lookup, err, sizeof(err));
        CHECK(mb != NULL);
        if (mb)
            CHECK(bcn_nif_init(mb) != NULL && bcn_nif_init(mb) == bcn_symbol(mb, "b_nif_init"));
    }

    CHECK(a_constructors());
    for (x = 0; x < 9; x++)
        CHECK(a_switch(x) == switch_values[x]);
    CHECK(a_switch(-3) == -1);
    errno = 0;
    CHECK(a_system_values(&sock, &reuse));
    CHECK(sock == SOL_SOCKET && reuse == SO_REUSEADDR);
    CHECK(errno == ERANGE);
    CHECK(a_format(buf, sizeof(buf), 7) == 9 && !strcmp(buf, "n=7 len=6"));
    CHECK(a_sort());
    CHECK(a_call_table(0, 5) == 6 && a_call_table(1, 5) == 10 && a_call_table(2, 5) == -5);
    CHECK(a_call_table(3, 5) == 0);
    CHECK(a_host() == 111 && host_value == 11);
    CHECK(a_weak_is_null());
    CHECK(a_other_part() == 82 + 6 + 6000);
    CHECK(a_bss());
    CHECK(fabs(a_float(16.0) - (4 * 1.5 + 1024 + 2)) < 1e-9);
    CHECK(a_heap());
    CHECK(*a_global == 41);
    CHECK(a_bump() == 42 && *a_global == 42);
    /* The unwind tables of the module are in libunwind. */
    memset(&bases, 0, sizeof(bases));
    CHECK(_Unwind_Find_FDE((const char *)a_switch + 1, &bases) != NULL);
    /* nif_load_obj_b.c has its own CIE: each FDE goes to libunwind. */
    memset(&bases, 0, sizeof(bases));
    CHECK(_Unwind_Find_FDE((const char *)bcn_symbol(m, "b_twice") + 1, &bases) != NULL);

    /* A second load has its own data. */
    m2 = bcn_load(obj, objn, lookup, err, sizeof(err));
    CHECK(m2 != NULL);
    if (m2) {
        CHECK((*(void **)&a_global2 = bcn_symbol(m2, "a_global")) != NULL);
        CHECK((*(void **)&bump2 = bcn_symbol(m2, "a_bump")) != NULL);
        if (a_global2 && bump2) {
            CHECK(*a_global2 == 41);
            CHECK(bump2() == 42 && a_bump() == 43);
        }
    }

    /* The errors. */
    refused(obj, 40, "not an ELF object");
    refused(obj, 100, "bad section headers");
    refused((const unsigned char *)"\177ELFxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx", 64,
            "not a 64-bit little-endian ELF object");
    refused(other, othern, "an object of a different CPU");
#if defined(__x86_64__)
    refused(oldtls_x86_64, sizeof(oldtls_x86_64), "for Cosmopolitan 4");
#endif
    tls_checks(tls, tlsn, tlsbig, tlsbign);
    /* The dead sections: the object loads with no dead_missing_* in the
     * program, and its dead code and constants do not go into memory.
     * Its empty section (dead_nop) gets an address. */
    m2 = bcn_load(dead, deadn, lookup, err, sizeof(err));
    CHECK(m2 != NULL);
    if (m2) {
        int (*live)(int);
        uintptr_t dlo, dhi;
        CHECK((*(void **)&live = bcn_symbol(m2, "dead_live")) != NULL);
        if (live)
            CHECK(live(4) == 13);
        bcn_range(m2, &dlo, &dhi);
        /* One page of constants (.eh_frame), one of data: no page of the
         * 200 KB of dead_table. */
        CHECK(m2->data_size <= 2 * BCN_PAGE);
        free_module(m2);
    } else {
        fprintf(stderr, "nif_load_check: the load of the object with dead sections failed: %s\n", err);
    }
    missing_name = "host_add";
    refused(obj, objn, "the program has no symbol host_add");
    missing_name = NULL;
    {
        unsigned char *copy = malloc(objn);
        bcn_ehdr *eh = (bcn_ehdr *)copy;
        memcpy(copy, obj, objn);
        eh->e_type = 2;
        refused(copy, objn, "not a relocatable object");
        memcpy(copy, obj, objn);
        eh->e_shoff = (uint64_t)objn * 4;
        refused(copy, objn, "bad section headers");
        free(copy);
    }
    /* The checks of the unwind table. */
    {
        static const uint8_t cie[] = { 16, 0, 0, 0, 0, 0, 0, 0, 1, 'z', 'R', 0, 1, 0x78, 16, 1,
                                       0x1b, 0, 0, 0 };
        uint8_t t[64];
        CHECK(eh_frame_ok(cie, sizeof(cie)));
        memcpy(t, cie, sizeof(cie));
        memset(t + sizeof(cie), 0, 4);
        CHECK(eh_frame_ok(t, sizeof(cie) + 4)); /* with its end */
        t[0] = 200;
        CHECK(!eh_frame_ok(t, sizeof(cie) + 4)); /* a record out of the section */
        memcpy(t, cie, sizeof(cie));
        t[8] = 2;
        CHECK(!eh_frame_ok(t, sizeof(cie))); /* a version that libunwind does not read */
        memcpy(t, cie, sizeof(cie));
        memcpy(t + 20, (const uint8_t[]){ 12, 0, 0, 0, 99, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 }, 16);
        CHECK(!eh_frame_ok(t, 36)); /* an FDE with no CIE */
        memcpy(t + 20, (const uint8_t[]){ 12, 0, 0, 0, 24, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 }, 16);
        CHECK(eh_frame_ok(t, 36)); /* an FDE after its CIE */
    }
#if defined(__aarch64__)
    far_checks(obj, objn);
#endif
    lookups = 0;
    bcn_unwind = 0;
    broken_objects(objb, objbn);
    bcn_unwind = 1;

    if (failures) {
        printf("nif_load_check: %d failures\n", failures);
        return 1;
    }
    printf("nif_load_check: ok\n");
    return 0;
}
