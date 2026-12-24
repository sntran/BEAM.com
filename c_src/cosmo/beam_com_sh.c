/*
 * A small shell and small tools for the Makefiles of NIFs on Windows, which
 * has no sh, mkdir and cp (c_src/cosmo/beam_com_cc.c; docs/NIFS.md, "A
 * Makefile"). The other systems use their own.
 *
 * sh -c TEXT, with the parts of the shell of POSIX that a Makefile needs:
 *
 *   A=1 cmd a 'b' "c $D ${E}" f\ g *.c     words, quotes, variables, globs
 *   cmd < in > out >> out 2> err 2>&1      redirections
 *   a && b || c ; d | e ; ! f              lists and pipes
 *   $(cmd)  `cmd`                          the output of a command
 *   if, elif, else, fi, for, in, do, done, while, until, ( ), { }
 *
 * No functions, no case, no here-documents, no arithmetic, no jobs: an
 * error names the text. A program starts with posix_spawn(), with no
 * fork(): on Windows, fork() copies the memory of this large file.
 *
 * The tools: cat, chmod, cp, dirname, basename, echo, false, find, ln (a
 * copy), ls, mkdir, mv, pwd, rm, rmdir, test, touch, true. They have the
 * options that Makefiles use, and an error for another one.
 */
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <fnmatch.h>
#include <glob.h>
#include <limits.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

extern char **environ;

#ifdef BEAM_COM_SH_TEST
#define beam_com_is_windows() 0
#else
extern int beam_com_is_windows(void);
#endif

/* The programs in the directory for the start of PATH (cc_links() of
 * beam_com.c), with beam_com_cc_names. */
const char *const beam_com_sh_names[] = {
    "sh", "cat", "chmod", "cp", "dirname", "basename", "echo", "false", "find", "ln", "ls",
    "mkdir", "mv", "pwd", "rm", "rmdir", "test", "[", "touch", "true", NULL};

/* --- memory: this process is short, so nothing goes back ----------------- */

static void *need(void *p)
{
    if (!p) {
        fprintf(stderr, "sh: no memory\n");
        exit(2);
    }
    return p;
}

struct str {
    char *s;
    size_t n, size;
};

static void str_add(struct str *s, const char *t, size_t n)
{
    if (s->n + n + 1 > s->size) {
        s->size = (s->n + n + 1) * 2;
        s->s = need(realloc(s->s, s->size));
    }
    memcpy(s->s + s->n, t, n);
    s->n += n;
    s->s[s->n] = '\0';
}

struct list {
    char **v;
    int n, size;
};

static void list_add(struct list *l, char *s)
{
    if (l->n + 2 > l->size) {
        l->size = (l->n + 2) * 2;
        l->v = need(realloc(l->v, l->size * sizeof(char *)));
    }
    l->v[l->n++] = s;
    l->v[l->n] = NULL;
}

static char *path_join(const char *dir, const char *name)
{
    size_t n = strlen(dir) + strlen(name) + 2;
    char *s = need(malloc(n));
    snprintf(s, n, "%s%s%s", dir, *dir && dir[strlen(dir) - 1] == '/' ? "" : "/", name);
    return s;
}

/* --- the tools ------------------------------------------------------------ */

static int fail(const char *tool, const char *what)
{
    fprintf(stderr, "%s: %s: %s\n", tool, what, strerror(errno));
    return 1;
}

static int bad_option(const char *tool, const char *option)
{
    fprintf(stderr, "%s: beam.com does not have the option %s\n", tool, option);
    return 2;
}

/* The options of ARGV as letters: each one must be in KNOWN. The index of
 * the first argument, or -1. SET[letter] is 1 for a letter that is there. */
static int options(const char *tool, int argc, char **argv, const char *known, char set[256])
{
    int i;
    const char *p;

    memset(set, 0, 256);
    for (i = 1; i < argc && argv[i][0] == '-' && argv[i][1]; i++) {
        if (strcmp(argv[i], "--") == 0)
            return i + 1;
        for (p = argv[i] + 1; *p; p++) {
            if (!strchr(known, *p)) {
                bad_option(tool, argv[i]);
                return -1;
            }
            set[(unsigned char)*p] = 1;
        }
    }
    return i;
}

static int make_dir(const char *path, int parents)
{
    char *copy, *p;
    struct stat st;

    if (!parents)
        return mkdir(path, 0755);
    copy = need(strdup(path));
    for (p = copy + 1; *p; p++)
        if (*p == '/') {
            *p = '\0';
            if (mkdir(copy, 0755) != 0 && stat(copy, &st) != 0)
                return -1;
            *p = '/';
        }
    if (mkdir(copy, 0755) == 0)
        return 0;
    return stat(copy, &st) == 0 && S_ISDIR(st.st_mode) ? 0 : -1;
}

static int remove_path(const char *path, int recursive, int force)
{
    struct stat st;
    DIR *dir;
    struct dirent *e;
    int rc = 0;

    if (lstat(path, &st) != 0)
        return force && errno == ENOENT ? 0 : fail("rm", path);
    if (!S_ISDIR(st.st_mode))
        return unlink(path) == 0 ? 0 : fail("rm", path);
    if (!recursive) {
        errno = EISDIR;
        return fail("rm", path);
    }
    if (!(dir = opendir(path)))
        return fail("rm", path);
    while ((e = readdir(dir)))
        if (strcmp(e->d_name, ".") != 0 && strcmp(e->d_name, "..") != 0)
            rc |= remove_path(path_join(path, e->d_name), 1, force);
    closedir(dir);
    return rmdir(path) == 0 ? rc : fail("rm", path);
}

static int rm(int argc, char **argv)
{
    char set[256];
    int rc = 0, i = options("rm", argc, argv, "rRfv", set);
    const char *base;

    if (i < 0)
        return 2;
    for (; i < argc; i++) {
        base = strrchr(argv[i], '/');
        base = base ? base + 1 : argv[i];
        if (!*argv[i] || strcmp(base, ".") == 0 || strcmp(base, "..") == 0 || !*base) {
            if (*base || !*argv[i] || strspn(argv[i], "/") == strlen(argv[i])) {
                fprintf(stderr, "rm: not a path to remove: %s\n", argv[i]);
                rc = 1;
                continue;
            }
        }
        rc |= remove_path(argv[i], set['r'] | set['R'], set['f']);
    }
    return rc;
}

static int copy_file(const char *from, const char *to, int keep)
{
    char buffer[65536];
    struct stat st;
    struct timespec times[2];
    ssize_t n = 0;
    int in, out;

    if ((in = open(from, O_RDONLY)) < 0 || fstat(in, &st) != 0)
        return fail("cp", from);
    if ((out = open(to, O_WRONLY | O_CREAT | O_TRUNC, st.st_mode & 0777)) < 0) {
        /* A file that this user cannot write, or a running program. */
        unlink(to);
        if ((out = open(to, O_WRONLY | O_CREAT | O_TRUNC, st.st_mode & 0777)) < 0) {
            close(in);
            return fail("cp", to);
        }
    }
    while ((n = read(in, buffer, sizeof(buffer))) > 0)
        if (write(out, buffer, n) != n) {
            n = -1;
            break;
        }
    if (keep) {
        times[0] = st.st_atim;
        times[1] = st.st_mtim;
        futimens(out, times);
    }
    close(in);
    if (close(out) != 0 || n < 0)
        return fail("cp", to);
    return 0;
}

static int copy_path(const char *from, const char *to, int recursive, int keep)
{
    struct stat st;
    DIR *dir;
    struct dirent *e;
    int rc = 0;

    if (stat(from, &st) != 0)
        return fail("cp", from);
    if (!S_ISDIR(st.st_mode))
        return copy_file(from, to, keep);
    if (!recursive) {
        errno = EISDIR;
        return fail("cp", from);
    }
    if (make_dir(to, 1) != 0 || !(dir = opendir(from)))
        return fail("cp", to);
    while ((e = readdir(dir)))
        if (strcmp(e->d_name, ".") != 0 && strcmp(e->d_name, "..") != 0)
            rc |= copy_path(path_join(from, e->d_name), path_join(to, e->d_name), 1, keep);
    closedir(dir);
    return rc;
}

static const char *base_name(const char *path)
{
    char *copy = need(strdup(path)), *p = copy + strlen(copy);

    while (p > copy + 1 && p[-1] == '/')
        *--p = '\0';
    return (p = strrchr(copy, '/')) && p[1] ? p + 1 : copy;
}

/* cp, mv and ln FROM... TO: MOVE, or a copy. */
static int cp(const char *tool, int argc, char **argv)
{
    char set[256];
    struct stat st;
    int rc = 0, dir, i = options(tool, argc, argv, "rRafpvsnuLPd", set);
    const char *to, *target;

    if (i < 0)
        return 2;
    if (argc - i < 2) {
        fprintf(stderr, "%s: give FROM and TO\n", tool);
        return 2;
    }
    to = argv[argc - 1];
    dir = stat(to, &st) == 0 && S_ISDIR(st.st_mode);
    if (!dir && argc - i > 2) {
        errno = ENOTDIR;
        return fail(tool, to);
    }
    for (; i < argc - 1; i++) {
        target = dir ? path_join(to, base_name(argv[i])) : to;
        if (strcmp(tool, "mv") == 0) {
            if (rename(argv[i], target) != 0) {
                rc |= copy_path(argv[i], target, 1, 1);
                if (!rc)
                    rc = remove_path(argv[i], 1, 0);
            }
        } else if (strcmp(tool, "ln") == 0) {
            /* The text of a symbolic link starts at the directory of the
             * link. A copy, because Windows needs a right for a link. */
            const char *from = argv[i], *slash = strrchr(target, '/');
            if (set['s'] && *from != '/' && slash)
                from = path_join(need(strndup(target, slash - target + 1)), from);
            rc |= copy_path(from, target, 1, 1);
        } else {
            rc |= copy_path(argv[i], target, set['r'] | set['R'] | set['a'], set['p'] | set['a']);
        }
    }
    return rc;
}

static int cat(int argc, char **argv)
{
    char buffer[65536];
    int i, fd, rc = 0;
    ssize_t n;

    fflush(stdout);
    for (i = 1; i < argc || (argc == 1 && i == 1); i++) {
        fd = argc == 1 || strcmp(argv[i], "-") == 0 ? 0 : open(argv[i], O_RDONLY);
        if (fd < 0) {
            rc = fail("cat", argv[i]);
            continue;
        }
        while ((n = read(fd, buffer, sizeof(buffer))) > 0)
            if (write(1, buffer, n) != n)
                return fail("cat", "write");
        if (fd)
            close(fd);
    }
    return rc;
}

static int echo(int argc, char **argv)
{
    int i = 1, newline = 1;

    if (argc > 1 && strcmp(argv[1], "-n") == 0)
        newline = 0, i = 2;
    for (; i < argc; i++)
        printf("%s%s", argv[i], i + 1 < argc ? " " : "");
    if (newline)
        putchar('\n');
    return 0;
}

static int by_name(const void *a, const void *b)
{
    return strcmp(*(char *const *)a, *(char *const *)b);
}

static int ls(int argc, char **argv)
{
    char set[256];
    struct stat st;
    struct list names = {0};
    struct dirent *e;
    DIR *dir;
    int rc = 0, k, i = options("ls", argc, argv, "1a", set);
    char *here[] = {".", NULL}, **p;

    if (i < 0)
        return 2;
    for (p = i < argc ? argv + i : here; *p; p++) {
        if (stat(*p, &st) != 0) {
            rc = 2;
            fail("ls", *p);
        } else if (!S_ISDIR(st.st_mode)) {
            puts(*p);
        } else if ((dir = opendir(*p))) {
            names.n = 0;
            while ((e = readdir(dir)))
                if (e->d_name[0] != '.' || set['a'])
                    list_add(&names, need(strdup(e->d_name)));
            closedir(dir);
            qsort(names.v, names.n, sizeof(char *), by_name);
            for (k = 0; k < names.n; k++)
                puts(names.v[k]);
        }
    }
    return rc;
}

/* find DIR... [-maxdepth N] [-type f|d] [-name GLOB] [-print], with \( \),
 * -o and !: the terms of one level of an expression. */
struct find {
    char **v;
    int i, n;
    const char *path, *name;
    int is_dir, bad;
};

static int find_or(struct find *f);

static int find_term(struct find *f)
{
    const char *t = f->i < f->n ? f->v[f->i++] : "";
    int r;

    if (strcmp(t, "!") == 0 || strcmp(t, "-not") == 0)
        return !find_term(f);
    if (strcmp(t, "(") == 0) {
        r = find_or(f);
        if (f->i < f->n && strcmp(f->v[f->i], ")") == 0)
            f->i++;
        else
            f->bad = 1;
        return r;
    }
    if (strcmp(t, "-print") == 0)
        return 1;
    if (f->i < f->n && strcmp(t, "-name") == 0)
        return fnmatch(f->v[f->i++], f->name, 0) == 0;
    if (f->i < f->n && strcmp(t, "-type") == 0) {
        t = f->v[f->i++];
        if (strcmp(t, "f") == 0 || strcmp(t, "d") == 0)
            return (*t == 'd') == f->is_dir;
    }
    f->bad = 1;
    return 0;
}

static int find_and(struct find *f)
{
    int r = 1;

    while (f->i < f->n && !f->bad && strcmp(f->v[f->i], "-o") != 0 && strcmp(f->v[f->i], ")") != 0) {
        if (strcmp(f->v[f->i], "-a") == 0)
            f->i++;
        r &= find_term(f);
    }
    return r;
}

static int find_or(struct find *f)
{
    int r = find_and(f);

    while (f->i < f->n && !f->bad && strcmp(f->v[f->i], "-o") == 0) {
        f->i++;
        r |= find_and(f);
    }
    return r;
}

static int find_walk(struct find *f, const char *path, int depth, int max)
{
    struct list names = {0};
    struct stat st;
    struct dirent *e;
    DIR *dir;
    int rc = 0, k;

    if (lstat(path, &st) != 0)
        return fail("find", path);
    f->i = 0;
    f->path = path;
    f->name = base_name(path);
    f->is_dir = S_ISDIR(st.st_mode);
    k = find_or(f);
    if (f->bad || f->i < f->n) {
        fprintf(stderr, "find: beam.com does not have this expression\n");
        return 2;
    }
    if (k)
        puts(path);
    if (!S_ISDIR(st.st_mode) || (max >= 0 && depth >= max))
        return 0;
    if (!(dir = opendir(path)))
        return fail("find", path);
    while ((e = readdir(dir)))
        if (strcmp(e->d_name, ".") != 0 && strcmp(e->d_name, "..") != 0)
            list_add(&names, path_join(path, e->d_name));
    closedir(dir);
    if (names.n)
        qsort(names.v, names.n, sizeof(char *), by_name);
    for (k = 0; k < names.n && rc != 2; k++)
        rc |= find_walk(f, names.v[k], depth + 1, max);
    return rc;
}

static int find(int argc, char **argv)
{
    struct find f = {0};
    struct list terms = {0};
    int i = 1, k, max = -1, rc = 0;

    while (i < argc && argv[i][0] != '-' && strcmp(argv[i], "(") != 0 && strcmp(argv[i], "!") != 0)
        i++;
    for (k = i; k < argc; k++) {
        if (strcmp(argv[k], "-maxdepth") == 0 && k + 1 < argc)
            max = atoi(argv[++k]);
        else
            list_add(&terms, argv[k]);
    }
    f.v = terms.v;
    f.n = terms.n;
    if (i == 1)
        return find_walk(&f, ".", 0, max);
    for (k = 1; k < i && rc != 2; k++)
        rc |= find_walk(&f, argv[k], 0, max);
    return rc;
}

/* 0: true, 1: false, 2: an error. */
static int test_expr(int n, char **v)
{
    struct stat st;
    int r;

    if (n > 0 && strcmp(v[0], "!") == 0) {
        r = test_expr(n - 1, v + 1);
        return r == 2 ? 2 : !r;
    }
    if (n == 0)
        return 1;
    if (n == 1)
        return !*v[0];
    if (n == 2 && v[0][0] == '-' && v[0][1] && !v[0][2]) {
        switch (v[0][1]) {
        case 'n': return !*v[1];
        case 'z': return !!*v[1];
        case 'e': return stat(v[1], &st) != 0;
        case 'f': return !(stat(v[1], &st) == 0 && S_ISREG(st.st_mode));
        case 'd': return !(stat(v[1], &st) == 0 && S_ISDIR(st.st_mode));
        case 'h':
        case 'L': return !(lstat(v[1], &st) == 0 && S_ISLNK(st.st_mode));
        case 's': return !(stat(v[1], &st) == 0 && st.st_size > 0);
        case 'r': return access(v[1], R_OK) != 0;
        case 'w': return access(v[1], W_OK) != 0;
        case 'x': return access(v[1], X_OK) != 0;
        }
    }
    if (n == 3) {
        long a = atol(v[0]), b = atol(v[2]);
        if (strcmp(v[1], "=") == 0 || strcmp(v[1], "==") == 0)
            return strcmp(v[0], v[2]) != 0;
        if (strcmp(v[1], "!=") == 0)
            return strcmp(v[0], v[2]) == 0;
        if (strcmp(v[1], "-eq") == 0) return a != b;
        if (strcmp(v[1], "-ne") == 0) return a == b;
        if (strcmp(v[1], "-lt") == 0) return a >= b;
        if (strcmp(v[1], "-le") == 0) return a > b;
        if (strcmp(v[1], "-gt") == 0) return a <= b;
        if (strcmp(v[1], "-ge") == 0) return a < b;
    }
    for (r = 1; r < n - 1; r++)
        if (strcmp(v[r], "-o") == 0)
            return test_expr(r, v) == 0 ? 0 : test_expr(n - r - 1, v + r + 1);
    for (r = 1; r < n - 1; r++)
        if (strcmp(v[r], "-a") == 0)
            return test_expr(r, v) != 0 ? 1 : test_expr(n - r - 1, v + r + 1);
    fprintf(stderr, "test: beam.com does not have this expression\n");
    return 2;
}

/* The tool ARGV[0] with its arguments: its exit status, or -1 when there is
 * no such tool. */
int beam_com_sh_tool(int argc, char **argv)
{
    const char *name = argv[0];
    char set[256], cwd[PATH_MAX], *p, *slash;
    int i, rc = 0;

    if (strcmp(name, "true") == 0 || strcmp(name, ":") == 0)
        return 0;
    if (strcmp(name, "false") == 0)
        return 1;
    if (strcmp(name, "echo") == 0)
        return echo(argc, argv);
    if (strcmp(name, "test") == 0)
        return test_expr(argc - 1, argv + 1);
    if (strcmp(name, "[") == 0) {
        if (strcmp(argv[argc - 1], "]") != 0) {
            fprintf(stderr, "[: no ]\n");
            return 2;
        }
        return test_expr(argc - 2, argv + 1);
    }
    if (strcmp(name, "pwd") == 0) {
        if (!getcwd(cwd, sizeof(cwd)))
            return fail("pwd", ".");
        puts(cwd);
        return 0;
    }
    if (strcmp(name, "mkdir") == 0) {
        if ((i = options("mkdir", argc, argv, "pv", set)) < 0)
            return 2;
        for (; i < argc; i++)
            if (make_dir(argv[i], set['p']) != 0)
                rc = fail("mkdir", argv[i]);
        return rc;
    }
    if (strcmp(name, "rm") == 0)
        return rm(argc, argv);
    if (strcmp(name, "rmdir") == 0) {
        for (i = 1; i < argc; i++)
            if (rmdir(argv[i]) != 0)
                rc = fail("rmdir", argv[i]);
        return rc;
    }
    if (strcmp(name, "cp") == 0 || strcmp(name, "mv") == 0 || strcmp(name, "ln") == 0)
        return cp(name, argc, argv);
    if (strcmp(name, "touch") == 0) {
        for (i = 1; i < argc; i++) {
            int fd = open(argv[i], O_WRONLY | O_CREAT, 0644);
            if (fd < 0 || futimens(fd, NULL) != 0)
                rc = fail("touch", argv[i]);
            if (fd >= 0)
                close(fd);
        }
        return rc;
    }
    if (strcmp(name, "cat") == 0)
        return cat(argc, argv);
    if (strcmp(name, "chmod") == 0)
        return 0; /* Windows has no such modes. */
    if (strcmp(name, "ls") == 0)
        return ls(argc, argv);
    if (strcmp(name, "find") == 0)
        return find(argc, argv);
    if (strcmp(name, "basename") == 0 && argc > 1) {
        p = need(strdup(base_name(argv[1])));
        if (argc > 2 && strlen(p) > strlen(argv[2]) &&
            strcmp(p + strlen(p) - strlen(argv[2]), argv[2]) == 0)
            p[strlen(p) - strlen(argv[2])] = '\0';
        puts(p);
        return 0;
    }
    if (strcmp(name, "dirname") == 0 && argc > 1) {
        p = need(strdup(argv[1]));
        for (i = strlen(p); i > 1 && p[i - 1] == '/';)
            p[--i] = '\0';
        if ((slash = strrchr(p, '/')))
            slash[slash == p] = '\0';
        puts(slash ? p : ".");
        return 0;
    }
    return -1;
}

/* --- the shell -------------------------------------------------------------- */

/* The text runs while the shell reads it. skip > 0: read, and do not run (a
 * branch that is not taken). */
struct sh {
    const char *text, *p;
    int status, skip, errexit, condition, negated;
    /* The status of the last $(...) of a command, or 0. */
    int output;
};

static void sh_die(struct sh *s, const char *what)
{
    fflush(stdout);
    fprintf(stderr, "sh: beam.com does not have %s: %s\n", what, s->text);
    exit(2);
}

static void blanks(struct sh *s)
{
    for (;;) {
        if (*s->p == ' ' || *s->p == '\t' || *s->p == '\r')
            s->p++;
        else if (s->p[0] == '\\' && s->p[1] == '\n')
            s->p += 2;
        else if (*s->p == '#' && (s->p == s->text || strchr(" \t\n;", s->p[-1])))
            while (*s->p && *s->p != '\n')
                s->p++;
        else
            return;
    }
}

/* NAME in PATH, also with the suffixes of the programs of Windows. */
static char *in_path(const char *name)
{
    static const char *const suffixes[] = {"", ".exe", ".com"};
    const char *path = getenv("PATH"), *end;
    char *file;
    struct stat st;
    size_t i, n;

    if (strchr(name, '/'))
        path = "";
    for (path = path ? path : ""; ; path = end + 1) {
        end = strchrnul(path, ':');
        for (i = 0; i < sizeof(suffixes) / sizeof(suffixes[0]); i++) {
            n = (end - path) + strlen(name) + 8;
            file = need(malloc(n));
            if (strchr(name, '/'))
                snprintf(file, n, "%s%s", name, suffixes[i]);
            else
                snprintf(file, n, "%.*s/%s%s", (int)(end - path), path, name, suffixes[i]);
            if (stat(file, &st) == 0 && S_ISREG(st.st_mode) && access(file, X_OK) == 0)
                return file;
            free(file);
        }
        if (!*end)
            return NULL;
    }
}

struct command {
    struct list words, assigns;
    /* The files of 0, 1 and 2: -1 for no change. */
    int fd[3];
};

/* The exit status of the program PID, as a shell gives it (also for
 * beam_com_cc.c). */
int beam_com_sh_wait(pid_t pid)
{
    int status;

    while (waitpid(pid, &status, 0) < 0)
        if (errno != EINTR)
            return 127;
    /* On Windows, a program of Windows gives its exit status as it is, and a
     * program of Cosmopolitan the status of POSIX (docs/UPSTREAM.md, C21). */
    if (beam_com_is_windows() && status <= 255)
        return status;
    return WIFSIGNALED(status) ? 128 + WTERMSIG(status) : WEXITSTATUS(status);
}

/* Starts the program of C, with IN and OUT (-1: none) as 0 and 1. */
static pid_t start(struct command *c, int in, int out)
{
    posix_spawn_file_actions_t actions;
    struct list env = {0};
    char *file = in_path(c->words.v[0]), **e;
    int i, err, fds[3] = {in, out, -1};
    pid_t pid = -1;
    size_t n;

    fflush(stdout);
    if (!file) {
        fprintf(stderr, "sh: %s: not found\n", c->words.v[0]);
        return -1;
    }
    for (e = environ; *e; e++) {
        for (i = 0; i < c->assigns.n; i++) {
            n = strchr(c->assigns.v[i], '=') - c->assigns.v[i] + 1;
            if (strncmp(*e, c->assigns.v[i], n) == 0)
                break;
        }
        if (i == c->assigns.n)
            list_add(&env, *e);
    }
    for (i = 0; i < c->assigns.n; i++)
        list_add(&env, c->assigns.v[i]);
    posix_spawn_file_actions_init(&actions);
    for (i = 0; i < 3; i++) {
        if (c->fd[i] >= 0)
            fds[i] = c->fd[i];
        if (fds[i] >= 0)
            posix_spawn_file_actions_adddup2(&actions, fds[i], i);
    }
    if ((err = posix_spawn(&pid, file, &actions, NULL, c->words.v, env.v))) {
        fprintf(stderr, "sh: %s: %s\n", file, strerror(err));
        pid = -1;
    }
    posix_spawn_file_actions_destroy(&actions);
    return pid;
}

static void read_all(int fd, struct str *out)
{
    char buffer[4096];
    ssize_t n;

    while ((n = read(fd, buffer, sizeof(buffer))) > 0)
        str_add(out, buffer, n);
}

/* The output of the command TEXT, with no newline at its end. */
static char *output_of(struct sh *s, const char *text)
{
    struct command c = {.fd = {-1, -1, -1}};
    struct str out = {0};
    int fds[2];
    pid_t pid;

    str_add(&out, "", 0);
    list_add(&c.words, "sh");
    list_add(&c.words, "-c");
    list_add(&c.words, (char *)text);
    if (pipe2(fds, O_CLOEXEC) != 0)
        return out.s;
    pid = start(&c, -1, fds[1]);
    close(fds[1]);
    read_all(fds[0], &out);
    close(fds[0]);
    s->output = s->status = pid < 0 ? 127 : beam_com_sh_wait(pid);
    while (out.n && (out.s[out.n - 1] == '\n' || out.s[out.n - 1] == '\r'))
        out.s[--out.n] = '\0';
    return out.s;
}

/* The text up to the ")" of "$(", or up to the next "`". */
static char *inner(struct sh *s, char end)
{
    const char *start = s->p;
    int depth = 0;
    char quote = 0, *text;

    for (; *s->p; s->p++) {
        if (*s->p == '\\' && quote != '\'' && s->p[1])
            s->p++;
        else if (quote)
            quote = *s->p == quote ? 0 : quote;
        else if (*s->p == end && !depth)
            break;
        else if (end == ')' && (*s->p == '\'' || *s->p == '"'))
            quote = *s->p;
        else if (*s->p == '(')
            depth++;
        else if (*s->p == ')')
            depth--;
    }
    if (!*s->p)
        sh_die(s, "a text with no end");
    text = need(strndup(start, s->p - start));
    s->p++;
    return text;
}

/* The value after a "$" or at a "`". *plain: the "$" is only a character. */
static char *value(struct sh *s, int *plain)
{
    static char number[24];
    const char *start, *name, *end;
    char *text, *v;

    *plain = 0;
    if (*s->p == '`') {
        s->p++;
        text = inner(s, '`');
        return s->skip ? "" : output_of(s, text);
    }
    s->p++;
    if (*s->p == '(') {
        if (s->p[1] == '(')
            sh_die(s, "arithmetic");
        s->p++;
        text = inner(s, ')');
        return s->skip ? "" : output_of(s, text);
    }
    if (*s->p == '?' || *s->p == '$') {
        snprintf(number, sizeof(number), "%d", *s->p == '?' ? s->status : (int)getpid());
        s->p++;
        return need(strdup(number));
    }
    if (*s->p == '{') {
        start = ++s->p;
        while (isalnum((unsigned char)*s->p) || *s->p == '_')
            s->p++;
        name = need(strndup(start, s->p - start));
        v = getenv(name);
        if (s->p[0] == ':' && s->p[1] == '-') {
            start = s->p += 2;
            if (!(end = strchr(start, '}')) || memchr(start, '$', end - start))
                sh_die(s, "this form of ${...}");
            text = need(strndup(start, end - start));
            s->p = end;
            v = v && *v ? v : text;
        }
        if (*s->p != '}' || !*name)
            sh_die(s, "this form of ${...}");
        s->p++;
        return v ? v : "";
    }
    if (isalpha((unsigned char)*s->p) || *s->p == '_') {
        start = s->p;
        while (isalnum((unsigned char)*s->p) || *s->p == '_')
            s->p++;
        v = getenv(need(strndup(start, s->p - start)));
        return v ? v : "";
    }
    if (*s->p == '@' || *s->p == '*' || *s->p == '#' || isdigit((unsigned char)*s->p)) {
        s->p++;
        return "";
    }
    *plain = 1;
    return "$";
}

/* A word: it goes into OUT, as more than one word for the values with no
 * quotes, and with the files of a glob. PATTERN gets the word with "\"
 * before each quoted character that a glob knows. 0 when there is no word
 * here. ONE: one word, with no split and no glob (a file, an assignment). */
static int word(struct sh *s, struct list *out, int one)
{
    struct str text = {0}, pattern = {0};
    int any = 0, globs = 0, plain;
    size_t k;
    char *v;
    glob_t g;

#define ADD(c, quoted)                                                                             \
    do {                                                                                           \
        char add[2] = {'\\', (c)};                                                                 \
        any = 1;                                                                                   \
        str_add(&text, add + 1, 1);                                                                \
        if ((quoted) && strchr("*?[]\\", add[1]))                                                  \
            str_add(&pattern, add, 2);                                                             \
        else                                                                                       \
            str_add(&pattern, add + 1, 1);                                                         \
        globs |= !(quoted) && strchr("*?[", add[1]) != NULL;                                       \
    } while (0)
#define END()                                                                                      \
    do {                                                                                           \
        if (globs && !one && glob(pattern.s, 0, NULL, &g) == 0)                                    \
            for (k = 0; k < g.gl_pathc; k++)                                                       \
                list_add(out, g.gl_pathv[k]);                                                      \
        else                                                                                       \
            list_add(out, text.s ? text.s : "");                                                   \
        memset(&text, 0, sizeof(text));                                                            \
        memset(&pattern, 0, sizeof(pattern));                                                      \
        any = globs = 0;                                                                           \
    } while (0)

    blanks(s);
    if (!*s->p || strchr("\n;&|<>()", *s->p))
        return 0;
    while (*s->p && !strchr(" \t\r\n;&|<>()", *s->p)) {
        if (*s->p == '\'') {
            any = 1;
            for (s->p++; *s->p && *s->p != '\''; s->p++)
                ADD(*s->p, 1);
            if (!*s->p)
                sh_die(s, "a text with no end");
            s->p++;
        } else if (*s->p == '"') {
            any = 1;
            for (s->p++; *s->p && *s->p != '"';) {
                if (*s->p == '$' || *s->p == '`') {
                    for (v = value(s, &plain); *v; v++)
                        ADD(*v, 1);
                } else if (*s->p == '\\' && s->p[1] && strchr("$`\"\\\n", s->p[1])) {
                    if (s->p[1] != '\n')
                        ADD(s->p[1], 1);
                    s->p += 2;
                } else {
                    ADD(*s->p, 1);
                    s->p++;
                }
            }
            if (!*s->p)
                sh_die(s, "a text with no end");
            s->p++;
        } else if (*s->p == '\\') {
            if (s->p[1] == '\n') {
                s->p += 2;
            } else {
                if (s->p[1])
                    s->p++;
                ADD(*s->p, 1);
                s->p++;
            }
        } else if (*s->p == '$' || *s->p == '`') {
            v = value(s, &plain);
            for (; *v; v++) {
                if (!one && !plain && strchr(" \t\r\n", *v)) {
                    if (any)
                        END();
                } else {
                    ADD(*v, 0);
                }
            }
        } else {
            ADD(*s->p, 0);
            s->p++;
        }
    }
    if (any)
        END();
    return 1;
#undef ADD
#undef END
}

/* The next word is WORD, a word of the shell: read it. */
static int keyword(struct sh *s, const char *text)
{
    size_t n = strlen(text);

    blanks(s);
    if (strncmp(s->p, text, n) != 0 || (s->p[n] && !strchr(" \t\r\n;&|<>()", s->p[n])))
        return 0;
    s->p += n;
    return 1;
}

static int is_keyword(struct sh *s, const char *text)
{
    const char *p = s->p;
    int r = keyword(s, text);

    s->p = p;
    return r;
}

/* A redirection at the current place, into C. 0 when there is none. */
static int redirect(struct sh *s, struct command *c)
{
    const char *p;
    struct list file = {0};
    int fd, flags, target;

    blanks(s);
    p = s->p;
    fd = isdigit((unsigned char)*p) && (p[1] == '>' || p[1] == '<') ? *p++ - '0' : -1;
    if (*p != '>' && *p != '<')
        return 0;
    if (fd < 0)
        fd = *p == '>';
    if (fd > 2 || (p[0] == '<' && p[1] == '<'))
        sh_die(s, "this redirection");
    flags = *p == '<' ? O_RDONLY : O_WRONLY | O_CREAT | (p[1] == '>' ? O_APPEND : O_TRUNC);
    p += p[0] == '>' && p[1] == '>' ? 2 : 1;
    if (*p == '&') {
        if (p[1] < '0' || p[1] > '2')
            sh_die(s, "this redirection");
        target = p[1] - '0';
        s->p = p + 2;
        c->fd[fd] = c->fd[target] >= 0 ? c->fd[target] : target;
        return 1;
    }
    s->p = p;
    if (!word(s, &file, 1))
        sh_die(s, "a redirection with no file");
    if (s->skip)
        return 1;
    if ((c->fd[fd] = open(file.v[0], flags | O_CLOEXEC, 0644)) < 0) {
        fail("sh", file.v[0]);
        c->fd[fd] = open("/dev/null", O_RDWR | O_CLOEXEC);
        s->status = 1;
        return -1;
    }
    return 1;
}

/* A simple command, with no run. -1 when a file does not open. */
static int read_command(struct sh *s, struct command *c)
{
    const char *p;
    int r, rc = 0;

    memset(c, 0, sizeof(*c));
    c->fd[0] = c->fd[1] = c->fd[2] = -1;
    s->output = 0;
    for (;;) {
        if ((r = redirect(s, c))) {
            rc |= r < 0 ? -1 : 0;
            continue;
        }
        blanks(s);
        for (p = s->p; isalnum((unsigned char)*p) || *p == '_'; p++)
            ;
        if (!c->words.n && *p == '=' && p > s->p && !isdigit((unsigned char)*s->p)) {
            word(s, &c->assigns, 1);
            continue;
        }
        if (!word(s, &c->words, 0))
            return rc;
    }
}

/* Runs C in this process: the commands of the shell, and the tools. */
static int builtin(struct sh *s, struct command *c)
{
    char **v = c->words.v;
    int i, n = c->words.n, rc, saved[3] = {-1, -1, -1};

    if (strcmp(v[0], "exit") == 0) {
        fflush(stdout);
        exit(n > 1 ? atoi(v[1]) & 255 : s->status);
    }
    if (strcmp(v[0], "cd") == 0)
        return chdir(n > 1 ? v[1] : getenv("HOME") ? getenv("HOME") : ".") == 0 ? 0
                                                                              : fail("cd", v[1]);
    if (strcmp(v[0], "export") == 0) {
        for (i = 1; i < n; i++)
            if (strchr(v[i], '='))
                putenv(v[i]);
        return 0;
    }
    if (strcmp(v[0], "unset") == 0) {
        for (i = 1; i < n; i++)
            unsetenv(v[i]);
        return 0;
    }
    if (strcmp(v[0], "set") == 0) {
        for (i = 1; i < n; i++)
            if (v[i][0] == '-' && strchr(v[i], 'e'))
                s->errexit = 1;
        return 0;
    }
    /* A search for a program: command -v, which and type give its path, and
     * hash gives nothing. */
    if ((strcmp(v[0], "command") == 0 && n == 3 && strcmp(v[1], "-v") == 0) ||
        ((strcmp(v[0], "which") == 0 || strcmp(v[0], "type") == 0 || strcmp(v[0], "hash") == 0) &&
         n == 2)) {
        char *file = in_path(v[n - 1]);
        if (file && *v[0] != 'h' && c->fd[1] < 0)
            puts(file);
        return !file;
    }
    fflush(stdout);
    for (i = 0; i < 3; i++)
        if (c->fd[i] >= 0) {
            saved[i] = dup(i);
            dup2(c->fd[i], i);
        }
    rc = beam_com_sh_tool(n, v);
    fflush(stdout);
    for (i = 0; i < 3; i++)
        if (saved[i] >= 0) {
            dup2(saved[i], i);
            close(saved[i]);
        }
    return rc;
}

static void run_list(struct sh *s, const char *const *ends);

static int run_simple(struct sh *s, struct command *c)
{
    int i, rc;
    pid_t pid;

    if (!c->words.n) {
        for (i = 0; i < c->assigns.n; i++)
            putenv(c->assigns.v[i]);
        return s->output;
    }
    if ((rc = builtin(s, c)) != -1)
        return rc;
    pid = start(c, -1, -1);
    return pid < 0 ? 127 : beam_com_sh_wait(pid);
}

/* A loop reads its text again for each turn. */
static void run_loop(struct sh *s, int until)
{
    static const char *const to_do[] = {"do", NULL}, *const done[] = {"done", NULL};
    const char *start = s->p;
    int status = 0, skip = s->skip;

    for (;;) {
        s->p = start;
        s->condition++;
        run_list(s, to_do);
        s->condition--;
        if (!s->skip && (s->status == 0) == until)
            s->skip++;
        run_list(s, done);
        if (s->skip)
            break;
        status = s->status;
    }
    s->skip = skip;
    s->status = status;
}

static void run_for(struct sh *s)
{
    static const char *const done[] = {"done", NULL};
    struct list name = {0}, words = {0};
    const char *start;
    int i, skip = s->skip;

    if (!word(s, &name, 1) || !keyword(s, "in"))
        sh_die(s, "this form of for");
    while (word(s, &words, 0))
        ;
    blanks(s);
    while (*s->p == ';' || *s->p == '\n' || *s->p == ' ')
        s->p++;
    if (!keyword(s, "do"))
        sh_die(s, "this form of for");
    start = s->p;
    if (!words.n || skip) {
        s->skip++;
        run_list(s, done);
        s->skip = skip;
        if (!skip)
            s->status = 0;
        return;
    }
    for (i = 0; i < words.n; i++) {
        s->p = start;
        setenv(name.v[0], words.v[i], 1);
        run_list(s, done);
    }
}

static void run_if(struct sh *s)
{
    static const char *const then[] = {"then", NULL},
                             *const ends[] = {"elif", "else", "fi", NULL}, *const fi[] = {"fi", NULL};
    int skip = s->skip, taken = 0, status = 0;

    for (;;) {
        /* The condition runs when no branch before it did. */
        s->skip = skip + taken;
        s->condition++;
        run_list(s, then);
        s->condition--;
        if (!taken && !skip && s->status != 0)
            s->skip = 1;
        run_list(s, ends);
        if (!s->skip)
            taken = 1, status = s->status;
        if (s->p[-1] == 'f' && s->p[-2] == 'i' && s->p[-3] == 'l')
            continue;
        if (s->p[-1] == 'e') {
            s->skip = skip + taken;
            run_list(s, fi);
            if (!s->skip)
                status = s->status;
        }
        break;
    }
    s->skip = skip;
    if (!skip)
        s->status = status;
}

/* { ... }, or ( ... ), which runs in a process of its own: its directory,
 * its variables and its exit are not the ones of this shell. */
static void run_group(struct sh *s, char end)
{
    static const char *const brace[] = {"}", NULL};
    struct command c = {.fd = {-1, -1, -1}};
    char *text;
    pid_t pid;

    if (end == '}') {
        run_list(s, brace);
        return;
    }
    text = inner(s, ')');
    if (s->skip)
        return;
    list_add(&c.words, "sh");
    list_add(&c.words, s->errexit ? "-ec" : "-c");
    list_add(&c.words, text);
    pid = start(&c, -1, -1);
    s->status = pid < 0 ? 127 : beam_com_sh_wait(pid);
}

/* 1 when a word of the shell starts a compound command: it runs. */
static int run_compound(struct sh *s)
{
    struct command c;
    int found = 1, skip = s->skip;

    blanks(s);
    if (keyword(s, "if"))
        run_if(s);
    else if (keyword(s, "for"))
        run_for(s);
    else if (keyword(s, "while"))
        run_loop(s, 0);
    else if (keyword(s, "until"))
        run_loop(s, 1);
    else if (keyword(s, "{"))
        run_group(s, '}');
    else if (*s->p == '(')
        s->p++, run_group(s, ')');
    else
        found = 0;
    if (is_keyword(s, "case") || is_keyword(s, "function"))
        sh_die(s, "this word of the shell");
    if (found) {
        s->skip++;
        if (redirect(s, &c))
            sh_die(s, "a redirection of if, for or ( )");
        s->skip = skip;
        blanks(s);
        if (*s->p == '|' && s->p[1] != '|')
            sh_die(s, "a pipe of if, for or ( )");
    }
    return found;
}

static void run_pipeline(struct sh *s)
{
    struct command c, *all = NULL;
    int i, n = 0, not = 0, negated = 0, bad, fds[2], in = -1;
    pid_t *pids;

    while (keyword(s, "!"))
        not = !not, negated = 1;
    if (!run_compound(s)) {
        for (;;) {
            bad = read_command(s, &c);
            all = need(realloc(all, (n + 1) * sizeof(c)));
            all[n++] = c;
            blanks(s);
            if (*s->p != '|' || s->p[1] == '|')
                break;
            s->p++;
            while (blanks(s), *s->p == '\n')
                s->p++;
        }
        if (s->skip)
            return;
        if (n == 1) {
            if (!bad)
                s->status = run_simple(s, &all[0]);
        } else {
            pids = need(calloc(n, sizeof(pid_t)));
            for (i = 0; i < n; i++) {
                fds[0] = fds[1] = -1;
                if (i + 1 < n && pipe2(fds, O_CLOEXEC) != 0) {
                    fail("sh", "pipe");
                    exit(2);
                }
                pids[i] = all[i].words.n ? start(&all[i], in, fds[1]) : -1;
                if (in >= 0)
                    close(in);
                if (fds[1] >= 0)
                    close(fds[1]);
                in = fds[0];
            }
            for (i = 0; i < n; i++)
                s->status = pids[i] < 0 ? 127 : beam_com_sh_wait(pids[i]);
        }
        for (i = 0; i < n; i++)
            for (bad = 0; bad < 3; bad++)
                if (all[i].fd[bad] > 2)
                    close(all[i].fd[bad]);
    }
    if (not && !s->skip)
        s->status = !s->status;
    s->negated = negated;
}

static void run_and_or(struct sh *s)
{
    int skip = s->skip, and, more;

    for (;;) {
        /* With set -e, a command after ! or before && or || can fail. */
        run_pipeline(s);
        blanks(s);
        more = (s->p[0] == '&' && s->p[1] == '&') || (s->p[0] == '|' && s->p[1] == '|');
        if (!more) {
            if (s->errexit && !s->skip && !s->condition && !s->negated && s->status) {
                fflush(stdout);
                exit(s->status);
            }
            break;
        }
        and = *s->p == '&';
        s->p += 2;
        while (blanks(s), *s->p == '\n')
            s->p++;
        s->skip = skip || (s->status == 0) != and;
    }
    s->skip = skip;
}

/* Commands up to one of the words of ENDS, which it reads, or up to the end
 * of the text (ENDS is NULL). */
static void run_list(struct sh *s, const char *const *ends)
{
    const char *const *e, *before;

    for (;;) {
        while (blanks(s), *s->p == '\n' || (*s->p == ';' && s->p[1] != ';'))
            s->p++;
        for (e = ends; e && *e; e++) {
            if (**e == ')' ? *s->p == ')' : is_keyword(s, *e)) {
                s->p += strlen(*e);
                return;
            }
        }
        if (!*s->p) {
            if (ends)
                sh_die(s, "a text with no end");
            return;
        }
        before = s->p;
        run_and_or(s);
        blanks(s);
        if (*s->p == '&' && s->p[1] != '&')
            sh_die(s, "a command in the background");
        if (s->p == before)
            sh_die(s, "this text");
    }
}

/* sh [-e] -c TEXT, or sh [-e] FILE. */
int beam_com_sh_main(int argc, char **argv)
{
    struct sh s = {0};
    struct str text = {0};
    const char *p;
    int i, fd;

    for (i = 1; i < argc && argv[i][0] == '-'; i++) {
        for (p = argv[i] + 1; *p; p++)
            s.errexit |= *p == 'e';
        if (strchr(argv[i], 'c')) {
            if (i + 1 >= argc)
                break;
            s.text = argv[i + 1];
            break;
        }
    }
    if (!s.text) {
        if (i >= argc || (fd = open(argv[i], O_RDONLY)) < 0) {
            fprintf(stderr, "sh: give -c TEXT, or a file\n");
            return 2;
        }
        str_add(&text, "", 0);
        read_all(fd, &text);
        close(fd);
        s.text = text.s;
    }
    s.p = s.text;
    run_list(&s, NULL);
    fflush(stdout);
    return s.status;
}

#ifdef BEAM_COM_SH_TEST
/* The program for the tests: the name of a tool, or sh. */
int main(int argc, char **argv)
{
    char *slash = strrchr(argv[0], '/');
    int rc;

    if (slash)
        argv[0] = slash + 1;
    if (strcmp(argv[0], "sh") == 0)
        return beam_com_sh_main(argc, argv);
    rc = beam_com_sh_tool(argc, argv);
    fflush(stdout);
    return rc < 0 ? 127 : rc;
}
#endif
