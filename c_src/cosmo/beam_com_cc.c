/*
 * The tools of a build with a Makefile, for the C code of NIFs
 * (src/beam_com/beam_com_cc_make.erl; docs/NIFS.md, "C code of a project").
 *
 * beam_com_cc_make.erl runs the make of the zip with the variable
 * BEAM_COM_CC_ARCH, the CPU of the code to make, and with a directory at
 * the start of PATH that has these names of this file (beam_com_cc_names):
 *
 *   make, gmake             the make of the zip (GNU Make, from cosmocc);
 *                           on Windows, a program of Erlang or Elixir
 *                           finds it as make.exe
 *   cc, gcc, clang, c99     TinyCC of the zip for BEAM_COM_CC_ARCH, or wcc
 *                           (scripts/xcc.sh) for wasm32, the edge
 *   ar                      the ar of that compiler
 *   ranlib, strip           nothing to do
 *   c++, g++, clang++       an error: the compiler takes C
 *   cargo, cmake            an error too: a build with them needs more
 *   uname                   Linux and that CPU: the code is for the loader
 *                           of the shared objects of Linux, on each system
 *   erl                     the emulator of this file (beam_com.c)
 *
 * The other programs of a recipe (sh, mkdir, cp, rm) come from the system,
 * and on Windows from beam_com_sh.c.
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define CC_DIR "/zip/lib/beam_com/priv/cc/"

extern int beam_com_exec_helper(const char *path, char *const argv[], char *const envp[]);
extern const char *const beam_com_sh_names[];
extern int beam_com_sh_main(int argc, char **argv);
extern int beam_com_sh_tool(int argc, char **argv);

const char *const beam_com_cc_names[] = {
    "make", "gmake", "cc", "gcc", "clang", "c99", "ar", "ranlib", "strip",
    "c++", "g++", "clang++", "cargo", "cmake", "uname", "erl", NULL};

static int one_of(const char *s, const char *const *list)
{
    for (; *list; list++)
        if (strcmp(s, *list) == 0)
            return 1;
    return 0;
}

static int starts(const char *s, const char *prefix)
{
    return strncmp(s, prefix, strlen(prefix)) == 0;
}

static int ends(const char *s, const char *suffix)
{
    size_t n = strlen(s), m = strlen(suffix);
    return n > m && strcmp(s + n - m, suffix) == 0;
}

/* The program in the zip with the compiler for the CPU ARCH. */
static const char *compiler(const char *arch)
{
    return strcmp(arch, "wasm32") == 0     ? "wcc"
           : strcmp(arch, "aarch64") == 0 ? "tcc-aarch64"
                                          : "tcc-x86_64";
}

static int run(const char *program, char **argv)
{
    char path[256];

    snprintf(path, sizeof(path), CC_DIR "%s", program);
    beam_com_exec_helper(path, argv, NULL);
    fprintf(stderr, "beam.com: %s: %s\n", path, strerror(errno));
    return 127;
}

/*
 * The arguments of a compiler of Linux or macOS, for TinyCC. Out: the
 * options of a linker and of its optimizer, which a shared object of a NIF
 * does not need, the ones that only ask for errors or files of GCC (TinyCC
 * stops at most of them), the options of a debugger (with -g, TinyCC keeps
 * each variable in memory), and the libraries of erl_interface and GCC.
 * -bundle of macOS is -shared. The folders of -iquote and -idirafter are
 * the ones of -I: TinyCC has one list for "" and <>.
 */
static int cc(int argc, char **argv, const char *arch)
{
    static const char *const out[] = {
        "-static-libgcc", "-flat_namespace", "-lei", "-lerl_interface", "-lerl_interface_st",
        "-lei_st", "-lgcc", "-lgcc_s", "-latomic", "-lstdc++", "-lc++", "-s", "-dynamic",
        "-rdynamic", "-ansi", "-pedantic-errors", "-save-temps", "-Qunused-arguments", NULL};
    static const char *const out_pair[] = {"-undefined", "-arch", "-isysroot", "-Xlinker", NULL};
    static const char *const modes[] = {"-shared", "-c", "-E", "-S", "-r", "-M", "-MM", "-run", NULL};
    const char *bits = getenv("BEAM_COM_CC_LONG");
    char **args = calloc(argc + 5, sizeof(char *));
    int i, n = 0, mode = 0, input = 0;

    if (!args)
        return 1;
    args[n++] = "cc";
    /* A function with no declaration is a name that no library has. For wcc
     * it is an error always, and its warnings are only noise here. */
    args[n++] = strcmp(arch, "wasm32") == 0 ? "-w" : "-Werror=implicit-function-declaration";
    /* beam_com_cc_make.erl: a second try, for code that needs it. */
    if (strcmp(arch, "wasm32") == 0 && bits && strcmp(bits, "64") == 0)
        args[n++] = "-mlong64";
    for (i = 1; i < argc; i++) {
        if (starts(argv[i], "-Wl,") || starts(argv[i], "-g") || one_of(argv[i], out))
            continue;
        if (one_of(argv[i], out_pair)) {
            i++;
            continue;
        }
        if (strcmp(argv[i], "-bundle") == 0 || strcmp(argv[i], "-dynamiclib") == 0)
            argv[i] = "-shared";
        if (strcmp(argv[i], "--version") == 0)
            argv[i] = "-v";
        if (strcmp(argv[i], "-iquote") == 0 || strcmp(argv[i], "-idirafter") == 0)
            argv[i] = "-I";
        if (starts(argv[i], "--std="))
            argv[i]++;
        mode |= one_of(argv[i], modes);
        input |= argv[i][0] != '-' && (ends(argv[i], ".c") || ends(argv[i], ".o"));
        args[n++] = argv[i];
        if (strcmp(argv[i], "-o") == 0 && i + 1 < argc)
            args[n++] = argv[++i];
    }
    if (input && !mode) {
        fprintf(stderr, "cc: error: the C compiler of beam.com makes NIF libraries (-shared), "
                        "not programs\n");
        return 1;
    }
    return run(compiler(arch), args);
}

static int ar(int argc, char **argv, const char *arch)
{
    char **args = calloc(argc + 2, sizeof(char *));
    int i;

    if (!args)
        return 1;
    args[0] = "ar";
    args[1] = "-ar";
    for (i = 1; i < argc; i++)
        args[i + 1] = argv[i];
    return run(compiler(arch), args);
}

static int uname_main(int argc, char **argv, const char *arch)
{
    static const char letters[] = "snrvmpio";
    const char *values[] = {"Linux", "localhost", "6.1.0", "#1", arch, arch, arch, "GNU/Linux"};
    int show[8] = {0}, any = 0, i;
    size_t k;
    const char *p;

    for (i = 1; i < argc; i++) {
        if (argv[i][0] != '-' || argv[i][1] == '-')
            continue;
        for (p = argv[i] + 1; *p; p++)
            for (k = 0; k < 8; k++)
                if (*p == letters[k] || *p == 'a')
                    any = show[k] = 1;
    }
    if (!any)
        show[0] = any = 1;
    for (k = 0, i = 0; k < 8; k++)
        if (show[k])
            printf("%s%s", i++ ? " " : "", values[k]);
    putchar('\n');
    return fflush(stdout) == 0 ? 0 : 1;
}

/* Runs the tool NAME, and returns its exit status. -1: NAME is not a tool
 * of a build, or it is erl. */
int beam_com_cc_main(const char *name, int argc, char **argv)
{
    static const char *const makes[] = {"make", "gmake", "make.exe", NULL};
    static const char *const compilers[] = {"cc", "gcc", "clang", "c99", NULL};
    static const char *const cxx[] = {"c++", "g++", "clang++", NULL};
    static const char *const others[] = {"cargo", "cmake", NULL};
    static const char *const archs[] = {"x86_64", "aarch64", "wasm32", NULL};
    const char *arch = getenv("BEAM_COM_CC_ARCH");
    int i;

    if (!arch || !one_of(arch, archs))
        return -1;
    if (one_of(name, makes)) {
        /* The name for $(MAKE): make finds it in PATH. */
        argv[0] = "make";
        return run("make", argv);
    }
    if (one_of(name, compilers))
        return cc(argc, argv, arch);
    if (strcmp(name, "ar") == 0)
        return ar(argc, argv, arch);
    if (strcmp(name, "uname") == 0)
        return uname_main(argc, argv, arch);
    if (strcmp(name, "ranlib") == 0 || strcmp(name, "strip") == 0)
        return 0;
    if (one_of(name, cxx)) {
        fprintf(stderr, "%s: error: the compiler of beam.com takes C, not C++\n", name);
        return 1;
    }
    if (one_of(name, others)) {
        fprintf(stderr, "error: the Makefile runs %s, which beam.com does not have\n", name);
        return 1;
    }
    if (strcmp(name, "sh") == 0)
        return beam_com_sh_main(argc, argv);
    if (one_of(name, beam_com_sh_names)) {
        argv[0] = (char *)name;
        i = beam_com_sh_tool(argc, argv);
        fflush(stdout);
        return i < 0 ? 2 : i;
    }
    return -1;
}
