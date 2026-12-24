/* C code for a computer where a long has 64 bits, as Linux and macOS have
 * it. In the WebAssembly of the edge, a long has 32 bits, so beam.com
 * compiles this file with a long of 64 bits (docs/NIFS.md). */
#include <erl_nif.h>
#include <limits.h>
#include <math.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { char a; long b; char c; } Mixed;
typedef struct { unsigned long f : 40, g : 24; } Bits;

static const unsigned long table[] = {0x0123456789abcdef, 0xfedcba9876543210UL, 1UL << 63, ~0UL};
static const long limits[] = {-1, LONG_MIN, LONG_MAX};
static long counter = 5000000000;

#if ULONG_MAX == 0xffffffffffffffff && __SIZEOF_LONG__ == 8
#define PREPROCESSOR 1
#else
#define PREPROCESSOR 0
#endif

static unsigned long hash;

static void mix(unsigned long value) { hash = (hash ^ value) * 1099511628211UL; }

static unsigned long rotate(unsigned long x, int n) { return x << n | x >> (64 - n); }

static long factorial(long n) { return n < 2 ? 1 : n * factorial(n - 1); }

/* The C library takes a long of `...' with 32 bits at the edge. */
static long sum(const char *types, ...)
{
    va_list args;
    long all = 0;

    va_start(args, types);
    for (; *types; types++)
        all = all * 31 + (*types == 'l' ? va_arg(args, long) :
                          *types == 'u' ? (long)va_arg(args, unsigned long) :
                          *types == 'q' ? (long)va_arg(args, long long) :
                          *types == 'd' ? (long)va_arg(args, double) : va_arg(args, int));
    va_end(args);
    return all;
}

static ERL_NIF_TERM run(ErlNifEnv *env, int argc, const ERL_NIF_TERM argv[])
{
    unsigned long u, *p = &hash;
    long l, i, n = 0;
    char text[64], *end;
    Mixed a = {1, 1L << 45, 2}, b = a;
    Bits bits = {0xfffffffffeUL, 0x123456};
    union { double d; unsigned long u; } both = {3.5};

    if (!enif_get_long(env, argv[0], &l) || !enif_get_ulong(env, argv[1], &u))
        return enif_make_badarg(env);
    hash = 14695981039346656037UL;
    counter = 5000000000;
    mix(sizeof(long) * 1000 + offsetof(Mixed, c) * 10 + sizeof(Bits) + PREPROCESSOR);
    mix(_Generic(1L, long: 1, long long: 2, default: 3) + 4 * _Generic(0x100000000, long: 1, default: 2)
        + 16 * _Generic(1 ? 1UL : 1, unsigned long: 1, default: 2));
    for (i = 0; i < 64; i++)
        mix(rotate(table[i & 3] + i, (int)(i % 63) + 1) ^ limits[i % 3]);
    for (i = 0x7ffffffeL; i < 0x80000005L; i++)
        n++;
    mix(n);
    mix(sum("ilqudl", 1, -2L, 3LL << 40, 4UL, 5.5, 100000L));
    mix(factorial(20));
    mix(counter += l);
    mix(-l / 7);
    mix(l % 1000 << 33 >> 3);
    mix((unsigned)l);
    mix((unsigned long)((double)l * 2));
    mix((long)1e18);
    mix(strtol("-9000000000000000000", &end, 10) + *end);
    mix(strtoul("ffffffffffffffff", NULL, 16));
    mix(atol("123456789012345") + labs(-123456789012345L) + lround(1.0e15));
    mix(__builtin_clzl(1UL << 40) * 100 + __builtin_ctzl(1UL << 40));
    memcpy(&n, &table[1], sizeof n);
    mix(n);
    b.b++;
    bits.f -= 5;
    mix(b.b + b.c + bits.f + bits.g + both.u);
    switch (l) {
    case 0x7000000001L: mix(1); break;
    case 1: mix(2); break;
    }
    snprintf(text, sizeof text, "%ld %lu %s", (long)-1234, 5678UL, "end");
    for (i = 0; text[i]; i++)
        mix(text[i]);
    return enif_make_tuple3(env, enif_make_ulong(env, *p), enif_make_long(env, l * -3),
                            enif_make_ulong(env, u + 1));
}

static ErlNifFunc funcs[] = {{"run", 2, run}};
ERL_NIF_INIT(long_nif, funcs, NULL, NULL, NULL, NULL)
