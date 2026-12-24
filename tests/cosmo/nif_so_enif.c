/*
 * The functions enif_* for tests/cosmo/nif_so_check.c, which has no
 * ERTS: the table of beam_com_nif_syms.c names them. A call stops the
 * test with the name of the function.
 */
#include <stdio.h>
#include <stdlib.h>

#define SIZEOF_LONG 8
#define _WIN32_
#define ERL_NIF_API_FUNC_DECL(RET, NAME, ARGS)                                                     \
    void NAME(void)                                                                                \
    {                                                                                              \
        fprintf(stderr, "nif_so_check: the library called %s\n", #NAME);                          \
        abort();                                                                                   \
    }
#include "erl_nif_api_funcs.h"
