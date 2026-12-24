/* C code that TinyCC does not compile, so it gets clang too: an integer of
   128 bits, a vector type, and complex numbers. */
#include <complex.h>
#include <erl_nif.h>

typedef unsigned int four __attribute__((vector_size(16)));

/* The high 64 bits of A * B, and the sum of A * (1 + 2 + 3 + 4) modulo 2^32. */
static ERL_NIF_TERM multiply(ErlNifEnv *env, int argc, const ERL_NIF_TERM argv[])
{
    ErlNifUInt64 a, b;
    four x = {1, 2, 3, 4};

    if (argc != 2 || !enif_get_uint64(env, argv[0], &a) || !enif_get_uint64(env, argv[1], &b))
        return enif_make_badarg(env);
    x *= (four){a, a, a, a};
    return enif_make_tuple2(env, enif_make_uint64(env, ((unsigned __int128)a * b) >> 64),
                            enif_make_uint(env, x[0] + x[1] + x[2] + x[3]));
}

/* The square root of REAL + IMAGINARY * I. */
static ERL_NIF_TERM root(ErlNifEnv *env, int argc, const ERL_NIF_TERM argv[])
{
    double a, b;
    double complex x;

    if (argc != 2 || !enif_get_double(env, argv[0], &a) || !enif_get_double(env, argv[1], &b))
        return enif_make_badarg(env);
    x = csqrt(a + b * I);
    return enif_make_tuple2(env, enif_make_double(env, creal(x)), enif_make_double(env, cimag(x)));
}

static ErlNifFunc functions[] = {{"multiply", 2, multiply}, {"root", 2, root}};

ERL_NIF_INIT(Elixir.CxxSrcCheck.Wide, functions, NULL, NULL, NULL, NULL)
