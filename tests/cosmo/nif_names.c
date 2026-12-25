/*
 * The functions that a header of the C library turns into other functions
 * with a macro. A NIF object then needs the name of the other function:
 * since cosmocc 5.1.0, fcntl(fd, F_GETFD) calls __fcntl_getfd(). step_test
 * of scripts/steps.sh compiles this file as an object, and nif_needs.c
 * prints each name that is not in c_src/cosmo/beam_com_nif_libc.h. The
 * code never runs.
 */
#include <assert.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <netdb.h>
#include <pthread.h>
#include <setjmp.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/select.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <wchar.h>
#include <wctype.h>

static int files(int fd, int command, struct flock *lock)
{
    int n = fcntl(fd, F_GETFL) + fcntl(fd, F_SETFL, O_NONBLOCK) + fcntl(fd, F_GETFD);

    n += fcntl(fd, F_SETFD, FD_CLOEXEC) + fcntl(fd, F_DUPFD, 3) + fcntl(fd, F_DUPFD_CLOEXEC, 3);
    n += fcntl(fd, F_GETLK, lock) + fcntl(fd, F_SETLK, lock) + fcntl(fd, F_SETLKW, lock);
    return n + fcntl(fd, command, 0);
}

#define CLASS(x) \
    (fpclassify(x) + isfinite(x) + isinf(x) + isnan(x) + isnormal(x) + signbit(x) + \
     isgreater(x, 1) + islessgreater(x, 1) + isunordered(x, 1))

static int numbers(float f, double d, long double l)
{
    return CLASS(f) + CLASS(d) + CLASS(l);
}

static int texts(int c, wint_t w, FILE *f)
{
    int n = isalnum(c) + isalpha(c) + isblank(c) + iscntrl(c) + isdigit(c) + isgraph(c) + islower(c);

    n += isprint(c) + ispunct(c) + isspace(c) + isupper(c) + isxdigit(c) + isascii(c) + toascii(c);
    n += tolower(c) + toupper(c) + iswalpha(w) + iswspace(w) + (int)towlower(w) + (int)towupper(w);
    n += getc(f) + putc(c, f) + getchar() + putchar(c) + feof(f) + ferror(f) + fileno(f);
    clearerr(f);
    return n;
}

static void cleanup(void *arg)
{
    *(int *)arg = 0;
}

static int control(int *value, sigjmp_buf env, jmp_buf env2, int status)
{
    int n = 0;
    sigset_t set;
    fd_set fds;

    pthread_cleanup_push(cleanup, value);
    n += *value;
    pthread_cleanup_pop(1);
    if (sigsetjmp(env, 1) + setjmp(env2))
        siglongjmp(env, 1);
    sigemptyset(&set);
    sigaddset(&set, SIGINT);
    FD_ZERO(&fds);
    FD_SET(n & 7, &fds);
    n += FD_ISSET(1, &fds) + sigismember(&set, SIGTERM) + errno + h_errno;
    n += WIFEXITED(status) + WEXITSTATUS(status) + WIFSIGNALED(status) + WTERMSIG(status);
    return n + WIFSTOPPED(status) + WSTOPSIG(status) + WCOREDUMP(status) + S_ISDIR(status);
}

int nif_init(int fd, struct flock *lock, FILE *f, int *value, sigjmp_buf env, jmp_buf env2)
{
    assert(fd >= 0);
    return files(fd, fd + 1, lock) + numbers(fd, fd, fd) + texts(fd, fd, f) +
           control(value, env, env2, fd);
}
