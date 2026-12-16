/*
 * nif_so_check FILE.so...: loads each precompiled NIF library of Linux
 * (a shared object of Hex for musl or glibc) with the loader of
 * c_src/cosmo/beam_com_nif.c (bcn_load_so), with the table of the program
 * (beam_com_nif_syms.c) and with its constructors. Then it calls the
 * function nif_init of the library, and writes the module of the NIF and
 * each function with its arity. It also loads a dylib of macOS for the
 * CPU (bcn_load_macho of beam_com_nif_macho.c) on each system:
 *
 *   nif_so_check: FILE: MODULE, NIF 2.N, F functions
 *   nif_so_check: FILE: NAME/ARITY
 *
 * The functions enif_* of this program stop it (nif_so_enif.c): nif_init
 * must call none. It exits with 1 when a library does not load.
 *
 * nif_so_check -n FILE.so...: with no constructors and no nif_init, it
 * writes each name that a library needs and that the program does not
 * have: "nif_so_check: FILE: no NAME".
 *
 * nif_so_check -c NAME FILE.so...: after nif_init, it calls the function
 * NAME of arity 0 two times with no ERTS, and writes each value:
 * "nif_so_check: FILE: NAME: VALUE". tests/cosmo/macho_probe.c has such
 * a function.
 */
#define BEAM_COM_NIF_TEST
#include "../../c_src/cosmo/beam_com_nif.c"
#include "../../c_src/cosmo/beam_com_nif_syms.c"

/* ErlNifEntry and ErlNifFunc of erl_nif.h (their layout is the ABI). */
struct entry_func {
    const char *name;
    unsigned arity;
    unsigned long (*fptr)(void *env, int argc, const unsigned long *argv);
    unsigned flags;
};
struct entry {
    int major, minor;
    const char *name;
    int num_of_funcs;
    struct entry_func *funcs;
};

static int read_file(const char *path, uint8_t **bytes, size_t *size)
{
    FILE *f = fopen(path, "rb");
    long n;
    if (!f)
        return 0;
    if (fseek(f, 0, SEEK_END) || (n = ftell(f)) < 0 || fseek(f, 0, SEEK_SET) ||
        !(*bytes = malloc(n ? (size_t)n : 1)) || fread(*bytes, 1, (size_t)n, f) != (size_t)n) {
        fclose(f);
        return 0;
    }
    fclose(f);
    *size = (size_t)n;
    return 1;
}

static const char *current;
static int missing;

static void on_missing(const char *name)
{
    printf("nif_so_check: %s: no %s\n", current, name);
    missing++;
}

int main(int argc, char **argv)
{
    int i = 1, j, status = 0, names = 0;
    const char *call = NULL;

#if defined(__aarch64__) || defined(__x86_64__)
    bcm_any_system = 1;
#endif
    if (argc > 1 && !strcmp(argv[1], "-n")) {
        names = 1;
        bcn_constructors = 0;
        bcn_missing = on_missing;
        i = 2;
    } else if (argc > 2 && !strcmp(argv[1], "-c")) {
        call = argv[2];
        i = 3;
    }
    for (; i < argc; i++) {
        uint8_t *bytes = NULL;
        size_t n = 0;
        char err[512];
        struct bcn_module *m;
        struct entry *(*init)(void);
        struct entry *e;

        if (!read_file(argv[i], &bytes, &n)) {
            printf("nif_so_check: %s: cannot read it\n", argv[i]);
            status = 1;
            continue;
        }
        current = argv[i];
        missing = 0;
        if (bcn_is_so(bytes, n)) {
            m = bcn_load_so(bytes, n, beam_com_nif_lookup, err, sizeof(err));
        } else if (bcm_is_macho(bytes, n)) {
            m = bcn_load_macho(bytes, n, beam_com_nif_lookup, err, sizeof(err));
        } else {
            printf("nif_so_check: %s: not a NIF library for this system\n", argv[i]);
            free(bytes);
            status = 1;
            continue;
        }
        free(bytes);
        if (!m) {
            printf("nif_so_check: %s: %s\n", argv[i], err);
            status = 1;
            continue;
        }
        if (names) {
            if (missing)
                status = 1;
            else
                printf("nif_so_check: %s: ok\n", argv[i]);
            continue;
        }
        if (!(init = (struct entry * (*)(void)) bcn_symbol(m, "nif_init"))) {
            printf("nif_so_check: %s: no nif_init\n", argv[i]);
            status = 1;
            continue;
        }
        e = init();
        printf("nif_so_check: %s: %s, NIF %d.%d, %d functions\n", argv[i], e->name, e->major,
               e->minor, e->num_of_funcs);
        for (j = 0; j < e->num_of_funcs; j++) {
            printf("nif_so_check: %s: %s/%u\n", argv[i], e->funcs[j].name, e->funcs[j].arity);
            if (call && !strcmp(e->funcs[j].name, call) && !e->funcs[j].arity) {
                printf("nif_so_check: %s: %s: %lu\n", argv[i], call, e->funcs[j].fptr(NULL, 0, NULL));
                printf("nif_so_check: %s: %s: %lu\n", argv[i], call, e->funcs[j].fptr(NULL, 0, NULL));
            }
        }
    }
    if (!status)
        printf("nif_so_check: ok\n");
    return status;
}
