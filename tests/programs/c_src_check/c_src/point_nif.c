/* A small NIF with a resource, for tests/programs/c_src_check. beam.com
 * compiles it: this folder has no Makefile. ERL_NIF_INIT makes this file
 * the library priv/point_nif, and helper.c is a part of it. */
#include <erl_nif.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "helper.h"

static ErlNifResourceType *point_type;

static void point_free(ErlNifEnv *env, void *p)
{
    (void)env;
    count_free(((struct point *)p)->x);
}

static ERL_NIF_TERM new_point(ErlNifEnv *env, int argc, const ERL_NIF_TERM argv[])
{
    struct point p, *r;
    ERL_NIF_TERM t;
    if (argc != 2 || !enif_get_double(env, argv[0], &p.x) || !enif_get_double(env, argv[1], &p.y))
        return enif_make_badarg(env);
    r = enif_alloc_resource(point_type, sizeof(*r));
    *r = p;
    t = enif_make_resource(env, r);
    enif_release_resource(r);
    return t;
}

static ERL_NIF_TERM length(ErlNifEnv *env, int argc, const ERL_NIF_TERM argv[])
{
    struct point *p;
    if (argc != 1 || !enif_get_resource(env, argv[0], point_type, (void **)&p))
        return enif_make_badarg(env);
    return enif_make_double(env, point_length(p));
}

/* The CPU, the text of an error, and a line of snprintf(). */
static ERL_NIF_TERM info(ErlNifEnv *env, int argc, const ERL_NIF_TERM argv[])
{
    char buf[200];
    FILE *f = fopen("/no/such/file", "r");
    (void)argc, (void)argv;
#ifdef __aarch64__
    const char *cpu = "aarch64";
#elif defined(__wasm32__)
    const char *cpu = "wasm32";
#else
    const char *cpu = "x86_64";
#endif
    snprintf(buf, sizeof(buf), "%s %d %.3f %s", cpu, f == NULL && errno == ENOENT, sqrt(2.0), strerror(ENOENT));
    return enif_make_string(env, buf, ERL_NIF_UTF8);
}

/* A function that no library at the edge has: only its call fails. */
#ifdef __wasm32__
int c_src_check_no_such_function(int);
#else
#define c_src_check_no_such_function(x) (x)
#endif
static ERL_NIF_TERM only_native(ErlNifEnv *env, int argc, const ERL_NIF_TERM argv[])
{
    (void)argc, (void)argv;
    return enif_make_int(env, c_src_check_no_such_function(7));
}

static int load(ErlNifEnv *env, void **priv, ERL_NIF_TERM arg)
{
    (void)priv, (void)arg;
    point_type = enif_open_resource_type(env, NULL, "point", point_free, ERL_NIF_RT_CREATE, NULL);
    return point_type == NULL;
}

static ErlNifFunc funcs[] = {
    {"new", 2, new_point}, {"length", 1, length, ERL_NIF_DIRTY_JOB_CPU_BOUND}, {"info", 0, info},
    {"only_native", 0, only_native}};

ERL_NIF_INIT(point_nif, funcs, load, NULL, NULL, NULL)
