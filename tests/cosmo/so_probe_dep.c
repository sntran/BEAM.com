/*
 * so_probe_dep: a library that tests/cosmo/so_probe.c needs (DT_NEEDED),
 * in the folder of the NIF, for the loader of the libraries that a NIF
 * needs (c_src/cosmo/beam_com_nif_so.c, so_needed()). With SO_PROBE_DEP2,
 * this file is the library that this library needs: a chain of two.
 *
 *   aarch64-linux-cosmo-gcc -O2 -fPIC -shared -nostdlib -nostdinc -DSO_PROBE_DEP2 \
 *       -Wl,-soname,libso_probe_dep2.so -o libso_probe_dep2.so so_probe_dep.c
 *   aarch64-linux-cosmo-gcc -O2 -fPIC -shared -nostdlib -nostdinc \
 *       -Wl,-soname,libso_probe_dep.so -o libso_probe_dep.so so_probe_dep.c \
 *       -L. -lso_probe_dep2 '-Wl,-rpath,$ORIGIN'
 *
 * The build for x86_64 has the suffix _x86_64 in each name.
 */
typedef __SIZE_TYPE__ size_t;

#if defined(SO_PROBE_DEP2)
int dep2_mul(int a, int b)
{
    return a * b;
}
#else
int snprintf(char *, size_t, const char *, ...);
int dep2_mul(int, int);

/* The constructor of this library runs before the constructors and the
 * nif_init of the NIF. */
int dep_ready;
/* Data and thread-local data that the NIF reads and writes. */
int dep_count;
__thread int dep_tls = 7;
/* A pointer in .tdata: a relocation changes its initial value. */
__thread int *dep_tls_ptr = &dep_count;
/* Two unique objects (STB_GNU_UNIQUE, as g++ makes for a static member
 * of a template): the NIF reads dep_unique, and has its own copy of
 * dep_shared, which must be this copy. */
__asm__(".pushsection .data.dep_unique,\"aw\",%progbits\n\t.balign 4\n\t"
        ".globl dep_unique\n\t.type dep_unique, %gnu_unique_object\n\t.size dep_unique, 4\n\t"
        ".globl dep_shared\n\t.type dep_shared, %gnu_unique_object\n\t.size dep_shared, 4\n"
        "dep_unique:\n\t.int 5\ndep_shared:\n\t.int 6\n\t.popsection");
extern int dep_shared;

__attribute__((constructor)) static void dep_init(void)
{
    dep_ready = 42;
}

int dep_add(int a, int b)
{
    return a + b;
}

/* A call of this library to a function of the NIF. */
int dep_call(int (*fn)(int), int arg)
{
    return fn(arg) + 1;
}

/* snprintf() of the program, from this library. */
int dep_format(char *b, size_t n, int v)
{
    return snprintf(b, n, "dep %d", v);
}

/* A function of the library that this library needs. */
int dep_mul(int a, int b)
{
    return dep2_mul(a, b);
}

int *dep_count_addr(void)
{
    return &dep_count;
}

int dep_tls_get(void)
{
    return dep_tls;
}

int *dep_tls_ptr_get(void)
{
    return dep_tls_ptr;
}

int *dep_shared_addr(void)
{
    return &dep_shared;
}
#endif
