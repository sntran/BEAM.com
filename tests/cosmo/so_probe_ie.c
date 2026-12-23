/*
 * so_probe_ie: a small NIF library of Linux with thread-local data of the
 * initial exec model, for the loader of c_src/cosmo/beam_com_nif_so.c:
 * the relocations R_X86_64_TPOFF64 on x86_64 and R_AARCH64_TLS_TPREL64 on
 * aarch64. On x86_64 on Windows and macOS, the loader changes the
 * instructions with %fs (so_fs_code()), and BEAM_COM_NIF_FS=stub does it
 * on Linux.
 *
 * tests/cosmo/so_probe.sh builds it with the compilers of cosmocc, as
 * so_probe_ie.so (aarch64) and so_probe_ie_x86_64.so. scripts/steps.sh
 * calls ie() with tests/cosmo/nif_so_check.c -c ie, and
 * tests/programs/so_probe_check.erl calls it in beam.com.
 *
 *   ie()  5: 4 threads of pthread_create() each see the initial values,
 *         and then their own values; the values of the calling thread do
 *         not change.
 *   forms()  4095 (12 bits): the forms of the instructions with %fs on
 *         x86_64 (the comment of forms()).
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

/*
 * forms(): each instruction with %fs:(REG) goes through a stub where a
 * program cannot set %fs. The registers, the flags and the red zone must
 * be right after it. aarch64 has no such instructions.
 */
static __thread uint64_t ie_a[8] __attribute__((tls_model("initial-exec")));

#if defined(__x86_64__)
static uint64_t form_load_same(void)
{
    uint64_t r;
    __asm__ volatile("mov ie_forms@gottpoff(%%rip), %%rax\n\tmov %%fs:(%%rax), %%rax" : "=a"(r));
    return r;
}
static uint64_t form_load(void)
{
    uint64_t r, off;
    __asm__ volatile("mov ie_forms@gottpoff(%%rip), %%rax\n\tmov %%fs:8(%%rax), %%rdx"
                     : "=d"(r), "=a"(off));
    return r + (off == form_load_same() ? 1000 : 0);
}
static void form_store(uint64_t v)
{
    __asm__ volatile("mov ie_forms@gottpoff(%%rip), %%rax\n\tmov %0, %%fs:16(%%rax)" : : "d"(v) : "rax", "memory");
}
static int form_byte(void)
{
    unsigned char eq, ne;
    __asm__ volatile("mov ie_forms@gottpoff(%%rip), %%rdx\n\tmovb $9, %%fs:24(%%rdx)\n\t"
                     "cmpb $9, %%fs:24(%%rdx)\n\tsete %0\n\tcmpb $8, %%fs:24(%%rdx)\n\tsetne %1"
                     : "=r"(eq), "=r"(ne) : : "rdx", "memory", "cc");
    return eq && ne;
}
static uint64_t form_r12(void)
{
    uint64_t r;
    __asm__ volatile("mov ie_forms@gottpoff(%%rip), %%r12\n\tmov %%fs:(%%r12), %0" : "=r"(r) : : "r12");
    return r;
}
static uint64_t form_index(uint64_t i)
{
    uint64_t r;
    __asm__ volatile("mov ie_forms@gottpoff(%%rip), %%rax\n\tmov %%fs:(%%rax,%1,8), %0"
                     : "=&r"(r) : "c"(i) : "rax");
    return r;
}
static int form_add(void)
{
    unsigned char carry;
    uint64_t old = 1;
    __asm__ volatile("mov ie_forms@gottpoff(%%rip), %%rbx\n\tmovq $-1, %%fs:32(%%rbx)\n\t"
                     "addq $3, %%fs:32(%%rbx)\n\tsetc %0\n\tlock xadd %1, %%fs:32(%%rbx)"
                     : "=r"(carry), "+r"(old) : : "rbx", "memory", "cc");
    return carry && old == 2 && form_index(4) == 3;
}
static uint64_t form_zero_extend(void)
{
    uint64_t r;
    __asm__ volatile("mov ie_forms@gottpoff(%%rip), %%rax\n\tmovzbl %%fs:(%%rax), %%eax" : "=a"(r));
    return r;
}
static void form_sse(const void *from, void *to)
{
    __asm__ volatile("mov ie_forms@gottpoff(%%rip), %%rax\n\tmovups (%0), %%xmm0\n\t"
                     "movups %%xmm0, %%fs:40(%%rax)\n\tpxor %%xmm0, %%xmm0\n\t"
                     "movups %%fs:40(%%rax), %%xmm0\n\tmovups %%xmm0, (%1)"
                     : : "r"(from), "r"(to) : "rax", "xmm0", "memory");
}
/* The flags of a compare before the load, and a jump after it. */
static int form_flags(uint64_t a, uint64_t b)
{
    int r = 1;
    __asm__ volatile("mov ie_forms@gottpoff(%%rip), %%rax\n\tcmp %1, %2\n\tmov %%fs:(%%rax), %%rdi\n\t"
                     "je 1f\n\tmov $0, %0\n1:"
                     : "+r"(r) : "r"(a), "r"(b) : "rax", "rdi", "cc");
    return r;
}
static uint64_t form_red_zone(void)
{
    uint64_t r;
    __asm__ volatile("movq $77, -8(%%rsp)\n\tmovq $78, -128(%%rsp)\n\t"
                     "mov ie_forms@gottpoff(%%rip), %%rax\n\tmov %%fs:(%%rax), %%rax\n\t"
                     "mov -8(%%rsp), %0\n\tadd -128(%%rsp), %0" : "=&d"(r) : : "rax", "memory", "cc");
    return r;
}
/* The load is the target of a jump. */
static uint64_t form_loop(void)
{
    uint64_t sum = 0;
    __asm__ volatile("mov ie_forms@gottpoff(%%rip), %%rsi\n\tmov $10, %%ecx\n"
                     "1:\tmov %%fs:(%%rsi), %%rax\n\tadd %%rax, %0\n\tdec %%ecx\n\tjnz 1b"
                     : "+r"(sum) : : "rax", "rcx", "rsi", "cc");
    return sum;
}
extern __thread uint64_t ie_forms[8] __attribute__((tls_model("initial-exec"), visibility("hidden")));
__thread uint64_t ie_forms[8];
#endif

static term forms(env_t *env, int argc, const term *argv)
{
    int ok = 4095;
    (void)argc, (void)argv;
    ie_a[0] = 1;
#if defined(__x86_64__)
    uint64_t in[2] = { 11, 12 }, out[2] = { 0, 0 };
    ok = 0;
    ie_forms[0] = 0x1234;
    ie_forms[1] = 5;
    if (form_load_same() == 0x1234)
        ok |= 1;
    if (form_load() == 5)
        ok |= 2;
    form_store(99);
    if (ie_forms[2] == 99)
        ok |= 4;
    if (form_byte() && (ie_forms[3] & 255) == 9)
        ok |= 8;
    if (form_r12() == 0x1234)
        ok |= 16;
    if (form_index(1) == 5 && form_index(2) == 99)
        ok |= 32;
    if (form_add())
        ok |= 64;
    if (form_zero_extend() == 0x34)
        ok |= 128;
    form_sse(in, out);
    if (out[0] == 11 && out[1] == 12 && ie_forms[5] == 11 && ie_forms[6] == 12)
        ok |= 256;
    if (form_flags(3, 3) == 1 && form_flags(3, 4) == 0)
        ok |= 512;
    if (form_red_zone() == 155)
        ok |= 1024;
    if (form_loop() == 10 * 0x1234)
        ok |= 2048;
#endif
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
    { "forms", 0, forms, 0 },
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
} entry = { 2, 16, "so_probe_ie", 2, funcs, NULL, NULL, NULL, NULL,
            "beam.vanilla", 1, 40, "erts-14.0" };

void *nif_init(void)
{
    return &entry;
}
