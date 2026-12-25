/* The Makefile gives GREETING, from make_env of mix.exs, and the texts
 * NUMBER and WORD. */
#include <erl_nif.h>
#include <string.h>

static ERL_NIF_TERM greet(ErlNifEnv *env, int argc, const ERL_NIF_TERM argv[])
{
    ERL_NIF_TERM text;
    static const char greeting[] = GREETING " " NUMBER " " WORD;
    size_t n = strlen(greeting);

    memcpy(enif_make_new_binary(env, n, &text), greeting, n);
    return text;
}

static ErlNifFunc funcs[] = {{"greet", 0, greet}};

ERL_NIF_INIT(Elixir.CMakeCheck.Greet, funcs, NULL, NULL, NULL, NULL)
