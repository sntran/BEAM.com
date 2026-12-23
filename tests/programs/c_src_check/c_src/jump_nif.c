/* setjmp and longjmp, for the two compilers of beam.com. At the edge, they
 * use the exceptions of WebAssembly. jump_nif:run() gives the values, and
 * c_src_check.erl has the values of GCC. */
#include <erl_nif.h>
#include <setjmp.h>
#include <stdlib.h>
#include <string.h>

static __thread jmp_buf env, other;

static void step(int n) { if (n > 3) longjmp(env, n); }

/* The code after the "if" is a part of setjmp too. */
static int early(int n)
{
    int r = setjmp(other);
    if (r != 0)
        return r * 10;
    longjmp(other, n);
    return 0;
}
static int call(void (*f)(int), int n)
{
    if (setjmp(env))
        return -1;
    f(n);
    return 0;
}
static int again(void)
{
    volatile int k = 0;
    int s = 0;
    switch (setjmp(env)) {
    case 0: s = 1; break;
    case 5: s = 50; break;
    case 6: return 600 + k;
    default: s = -1;
    }
    k++;
    if (k < 5)
        longjmp(env, k == 1 ? 5 : k == 2 ? 9 : 6);
    return s;
}
static void deep(int n, jmp_buf *b)
{
    volatile char buf[100];
    memset((char *)buf, n, sizeof(buf));
    if (n == 0)
        longjmp(*b, 42);
    deep(n - 1, b);
    buf[0] = 1;
}
static int nested(int n)
{
    jmp_buf b;
    volatile int v = n + 1;
    int r = setjmp(b);
    if (r == 0) {
        if (n > 0)
            v += nested(n - 1);
        deep(n + 3, &b);
        return -1;
    }
    return v + r;
}
static int zero(void)
{
    volatile int c = 0;
    int r = setjmp(other);
    if (c++ == 0)
        longjmp(other, 0);
    return r * 100 + c;
}
static int loop(void)
{
    volatile int ok = 0, bad = 0, i;
    for (i = 0; i < 6; i++) {
        char *volatile p = malloc(10);
        if (!setjmp(env)) {
            step(i);
            ok++;
        } else {
            bad++;
            free(p);
            continue;
        }
        free(p);
    }
    return ok * 10 + bad;
}

static ERL_NIF_TERM run(ErlNifEnv *e, int argc, const ERL_NIF_TERM argv[])
{
    volatile int i = 0;
    (void)argc, (void)argv;
    while (i < 1000) {
        if (setjmp(env)) {
            i++;
            continue;
        }
        longjmp(env, 1);
    }
    return enif_make_list8(e, enif_make_int(e, early(7)), enif_make_int(e, call(step, 1)),
                           enif_make_int(e, call(step, 9)), enif_make_int(e, again()), enif_make_int(e, nested(3)),
                           enif_make_int(e, zero()), enif_make_int(e, loop()), enif_make_int(e, i));
}

static ErlNifFunc funcs[] = {{"run", 0, run}};
ERL_NIF_INIT(jump_nif, funcs, NULL, NULL, NULL, NULL)
