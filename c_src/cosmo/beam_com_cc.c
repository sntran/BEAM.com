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
 *   c++, g++, clang++       clang, which beam.com downloads for the first
 *                           C++ code (src/beam_com/beam_com_cxx.erl), and
 *                           TinyCC as its linker. cc and the others take a
 *                           file of C++ too
 *   ar                      the ar of TinyCC or wcc
 *   ranlib, strip           nothing to do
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
#include <sys/wait.h>
#include <unistd.h>

#define CC_DIR "/zip/lib/beam_com/priv/cc/"

extern const char *const beam_com_sh_names[];
extern int beam_com_sh_main(int argc, char **argv);
extern int beam_com_sh_tool(int argc, char **argv);
extern int beam_com_sh_wait(pid_t pid);
extern char **environ;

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

/* --- C++ --------------------------------------------------------------------- */

/*
 * The folder of clang (scripts/cxx.sh), or NULL. With no folder, the build
 * writes NEEDS_CXX into the file BEAM_COM_CC_NOTES, and beam_com_cc_make.erl
 * gets the compiler and runs the build again.
 */
#define NEEDS_CXX "beam.com: this build needs the C++ compiler\n"

static const char *cxx_dir(void)
{
    const char *dir = getenv("BEAM_COM_CXX_DIR"), *notes = getenv("BEAM_COM_CC_NOTES");
    FILE *f;

    if (dir && *dir)
        return dir;
    if (notes && (f = fopen(notes, "a"))) {
        fputs(NEEDS_CXX, f);
        fclose(f);
    }
    fprintf(stderr, "c++: error: the C++ compiler is not there\n");
    return NULL;
}

/* BEAM_COM_CC=clang: C code gets clang too, for code that must be fast. */
static int c_with_clang(void)
{
    const char *cc = getenv("BEAM_COM_CC");
    return cc && strcmp(cc, "clang") == 0;
}

static int is_cxx_file(const char *arg)
{
    static const char *const suffixes[] = {".cc", ".cpp", ".cxx", ".c++", ".cp", ".C", ".CPP", NULL};
    int i;

    for (i = 0; arg[0] != '-' && suffixes[i]; i++)
        if (ends(arg, suffixes[i]))
            return 1;
    return 0;
}

static int is_source(const char *arg)
{
    return arg[0] != '-' && (is_cxx_file(arg) || ends(arg, ".c"));
}

/* Runs a program, a file or a path of the zip, and gives its exit status. */
static int run_wait(const char *path, char **argv)
{
    pid_t pid = -1;
    int err = 0;

    fflush(stdout);
    if (beam_com_is_windows()) {
        /* fork() of Cosmopolitan copies the memory of this large file. */
        err = beam_com_spawn_nt(path, argv, environ, NULL, NULL, -1, -1, -1, 1, &pid);
    } else if (!(pid = fork())) {
        if (strncmp(path, "/zip/", 5) == 0)
            beam_com_exec_helper(path, argv, NULL);
        else
            beam_com_execve(path, argv, environ);
        fprintf(stderr, "beam.com: %s: %s\n", path, strerror(errno));
        _exit(127);
    } else if (pid < 0) {
        err = errno;
    }
    if (err) {
        fprintf(stderr, "beam.com: %s: %s\n", path, strerror(err));
        return 127;
    }
    return beam_com_sh_wait(pid);
}

/*
 * The arguments ARGV of a compiler for clang, in ARGS from N: the new N. Out:
 * the options of a linker, the debugger and other targets, the ones that
 * need a library that the download does not have (-fsanitize), -Werror (the
 * package tests the warnings of another compiler), and the code for the CPU
 * of this computer only (-march=native): the NIF can go into a program for
 * other computers.
 */
static int clang_args(int argc, char **argv, char **args, int n)
{
    static const char *const out[] = {
        "-shared", "-bundle", "-dynamiclib", "-static", "-static-libgcc", "-static-libstdc++", "-s",
        "-flat_namespace", "-dynamic", "-rdynamic", "-save-temps", "-pedantic-errors", "-Werror",
        "-march=native", "-mtune=native", "-mcpu=native", "-pie", "-fPIE", "-fpie", "-fno-pic",
        "-fno-PIC", NULL};
    static const char *const out_start[] = {
        "-Wl,", "-Werror=", "-g", "-l", "-L", "-flto", "-fuse-ld", "-fsanitize", "-fprofile",
        "-fstack-protector", "-stdlib=", "--sysroot", "--target", "-mmacosx-version-min", NULL};
    static const char *const out_pair[] = {"-undefined", "-arch", "-isysroot", "-Xlinker", "-target",
                                           "-framework", NULL};
    int i, k;

    for (i = 1; i < argc; i++) {
        if (one_of(argv[i], out))
            continue;
        if (one_of(argv[i], out_pair)) {
            i++;
            continue;
        }
        for (k = 0; out_start[k] && !starts(argv[i], out_start[k]); k++)
            ;
        if (out_start[k]) {
            /* "-l NAME" and "-L DIR" */
            if (strcmp(argv[i], "-l") == 0 || strcmp(argv[i], "-L") == 0)
                i++;
            continue;
        }
        if (starts(argv[i], "--std="))
            argv[i]++;
        args[n++] = argv[i];
    }
    return n;
}

/* The start of the arguments of clang: ARGS[0], the options for the CPU, and
 * -O2, which an option of the build replaces. CXX: 'c' for c++, which reads
 * NAME.c as C++ too, 1 for a file of C++, and 0 for C. */
static int clang_start(char **args, const char *dir, const char *arch, int cxx)
{
    const char *erl = getenv("BEAM_COM_CXX_ERL");
    char *config = malloc(strlen(dir) + 64), *include;
    int n = 0;

    sprintf(config, "--config=%s/etc/%s-%s.cfg", dir, arch, cxx ? "c++" : "c");
    args[n++] = "clang";
    args[n++] = config;
    if (cxx == 'c')
        args[n++] = "--driver-mode=g++";
    args[n++] = "-O2";
    if (erl && *erl) {
        /* erl_nif.h, after the folders of the build. */
        include = malloc(strlen(erl) + 16);
        sprintf(include, "-idirafter%s", erl);
        args[n++] = include;
    }
    return n;
}

static char *clang_path(const char *dir)
{
    char *path = malloc(strlen(dir) + 16);
    sprintf(path, "%s/bin/clang.com", dir);
    return path;
}

/* clang for a call with -c, -E, -S or -M. */
static int clang(int argc, char **argv, const char *arch, int cxx)
{
    const char *dir = cxx_dir();
    char **args = calloc(argc + 8, sizeof(char *)), *path;
    int n;

    if (!dir || !args)
        return 1;
    path = clang_path(dir);
    n = clang_start(args, dir, arch, cxx);
    clang_args(argc, argv, args, n);
    beam_com_execve(path, args, environ);
    fprintf(stderr, "beam.com: %s: %s\n", path, strerror(errno));
    return 127;
}

/*
 * A call that makes a library of files for clang: clang makes an object of
 * each file, next to the library, and ARGV gets the names of the objects.
 * Returns 0, or the exit status of clang. *OBJECTS: the list of the objects.
 */
static int clang_objects(int argc, char **argv, const char *arch, int cxx, const char *out,
                         char **objects)
{
    const char *dir = cxx_dir();
    char **args = calloc(argc + 12, sizeof(char *)), **options = calloc(argc + 1, sizeof(char *));
    char *path;
    int i, n, count = 0, status = 0, file_cxx;

    if (!dir || !args || !options)
        return 1;
    path = clang_path(dir);
    /* The options with no input, no -o and no -c. */
    options[0] = argv[0];
    for (i = n = 1; i < argc; i++) {
        if (strcmp(argv[i], "-o") == 0)
            i++;
        else if (argv[i][0] == '-' || !(is_source(argv[i]) || ends(argv[i], ".o") || ends(argv[i], ".a") ||
                                        ends(argv[i], ".so")))
            options[n++] = argv[i];
    }
    for (i = 1; i < argc && !status; i++) {
        if (strcmp(argv[i], "-o") == 0) {
            i++;
            continue;
        }
        file_cxx = cxx ? 'c' : is_cxx_file(argv[i]);
        if (!is_source(argv[i]) || !(file_cxx || c_with_clang()))
            continue;
        objects[count] = malloc(strlen(out) + 32);
        sprintf(objects[count], "%s.%d.o", out, count);
        int k = clang_start(args, dir, arch, file_cxx);
        k = clang_args(n, options, args, k);
        args[k++] = "-c";
        args[k++] = argv[i];
        args[k++] = "-o";
        args[k++] = objects[count];
        args[k] = NULL;
        status = run_wait(path, args);
        argv[i] = objects[count++];
    }
    return status;
}

/* --- C ----------------------------------------------------------------------- */

/*
 * The arguments of a compiler of Linux or macOS, for TinyCC. Out: the
 * options of a linker and of its optimizer, which a shared object of a NIF
 * does not need, the ones that only ask for errors or files of GCC (TinyCC
 * stops at most of them), the options of a debugger (with -g, TinyCC keeps
 * each variable in memory), and the libraries of erl_interface and GCC.
 * -bundle of macOS is -shared. The folders of -iquote and -idirafter are
 * the ones of -I: TinyCC has one list for "" and <>.
 *
 * CXX: the name is c++. clang compiles the files of C++, and TinyCC links
 * their objects with libc++.a.
 */
static int cc(int argc, char **argv, const char *arch, int cxx)
{
    static const char *const out[] = {
        "-static-libgcc", "-static-libstdc++", "-flat_namespace", "-lei", "-lerl_interface",
        "-lerl_interface_st", "-lei_st", "-lgcc", "-lgcc_s", "-latomic", "-lstdc++", "-lc++",
        "-lc++abi", "-lsupc++", "-s", "-dynamic", "-rdynamic", "-ansi", "-pedantic-errors",
        "-save-temps", "-Qunused-arguments", NULL};
    static const char *const out_pair[] = {"-undefined", "-arch", "-isysroot", "-Xlinker", NULL};
    static const char *const modes[] = {"-shared", "-c", "-E", "-S", "-r", "-M", "-MM", "-run", NULL};
    static const char *const compile_modes[] = {"-c", "-E", "-S", "-M", "-MM", NULL};
    static const char *const shared[] = {"-shared", "-bundle", "-dynamiclib", NULL};
    static const char *const questions[] = {"--version", "-v", "-dumpversion", NULL};
    static const char *const cxx_libs[] = {"-lstdc++", "-lc++", NULL};
    const char *bits = getenv("BEAM_COM_CC_LONG"), *dir, *output = "a.out";
    char **args = calloc(argc + 8, sizeof(char *)), **objects = calloc(argc + 1, sizeof(char *));
    char *lib, program[256];
    int edge = strcmp(arch, "wasm32") == 0;
    int i, n = 0, mode = 0, input = 0, compile = 0, link = 0, cxx_files = 0, c_files = 0, cxx_lib = cxx;
    int question = 0, status;

    if (!args || !objects)
        return 1;
    for (i = 1; i < argc; i++) {
        compile |= one_of(argv[i], compile_modes);
        link |= one_of(argv[i], shared);
        cxx_files |= is_cxx_file(argv[i]) || strcmp(argv[i], "-xc++") == 0 ||
                     (strcmp(argv[i], "-x") == 0 && i + 1 < argc && strcmp(argv[i + 1], "c++") == 0);
        c_files |= argv[i][0] != '-' && ends(argv[i], ".c");
        cxx_lib |= one_of(argv[i], cxx_libs);
        question |= one_of(argv[i], questions);
        input |= argv[i][0] != '-';
        if (strcmp(argv[i], "-o") == 0 && i + 1 < argc)
            output = argv[++i];
    }
    if (cxx && question && !input) {
        /* A build asks for the version before it knows what to compile. */
        puts("clang version 19.1.0 (beam.com)");
        return 0;
    }
    if (edge && (cxx || cxx_files)) {
        fprintf(stderr, "c++: error: the compiler of beam.com for WebAssembly takes C, not C++\n");
        return 1;
    }
    if (compile && !edge && (cxx || cxx_files || c_with_clang()))
        return clang(argc, argv, arch, cxx ? 'c' : cxx_files);
    if (link && !edge && (cxx_files || (c_files && (cxx || c_with_clang())))) {
        cxx_lib |= cxx_files;
        if ((status = clang_objects(argc, argv, arch, cxx, output, objects))) {
            for (i = 0; objects[i]; i++)
                unlink(objects[i]);
            return status;
        }
    }
    input = 0;
    args[n++] = "cc";
    /* A function with no declaration is a name that no library has. For wcc
     * it is an error always, and its warnings are only noise here. */
    args[n++] = edge ? "-w" : "-Werror=implicit-function-declaration";
    /* beam_com_cc_make.erl: a second try, for code that needs it. */
    if (edge && bits && strcmp(bits, "64") == 0)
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
    /* With no C++ compiler, each object comes from C code, and the library
     * needs no libc++: some packages give -lstdc++ to C code too. */
    dir = getenv("BEAM_COM_CXX_DIR");
    if (link && cxx_lib && !edge && dir && *dir) {
        lib = malloc(strlen(dir) + 64);
        sprintf(lib, "%s/lib/%s/libc++.a", dir, arch);
        args[n++] = lib;
        /* Only the parts of libc++ that the NIF uses. */
        args[n++] = "-Wl,--gc-sections";
    }
    if (!objects[0])
        return run(compiler(arch), args);
    snprintf(program, sizeof(program), CC_DIR "%s", compiler(arch));
    status = run_wait(program, args);
    for (i = 0; objects[i]; i++)
        unlink(objects[i]);
    return status;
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
        return cc(argc, argv, arch, 0);
    if (one_of(name, cxx))
        return cc(argc, argv, arch, 1);
    if (strcmp(name, "ar") == 0)
        return ar(argc, argv, arch);
    if (strcmp(name, "uname") == 0)
        return uname_main(argc, argv, arch);
    if (strcmp(name, "ranlib") == 0 || strcmp(name, "strip") == 0)
        return 0;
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
