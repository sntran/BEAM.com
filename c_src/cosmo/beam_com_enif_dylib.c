/*
 * BEAM.com: the helper dylib of macOS for a NIF dylib that dyld loads
 * (bcm_dyld_open() of c_src/cosmo/beam_com_nif_macho.c). A NIF dylib finds
 * the enif_* functions in the process: dyld binds them by the flat
 * namespace, and Rustler finds them with dlsym(). beam.com is not a
 * Mach-O program that dyld knows. So this dylib exports each enif_*
 * function of erl_nif_api_funcs.h as a jump through bcn_enif_table, and
 * beam.com fills the table with its stubs to the program. bcn_enif_names
 * has the names in the order of the table, and bcn_enif_count their count.
 *
 * scripts/enif_dylib.sh compiles this file with clang for
 * arm64-apple-macos, and ld64.lld links it and signs it (ad hoc). The file
 * goes into nif/macos/ of the zip of beam.com.
 */
#define SIZEOF_LONG 8
/* The form of erl_nif_api_funcs.h with macros, which needs no types. */
#define _WIN32_

/* The jump of the function NAME through the entry N of the table. */
#define BCN_ENIF(NAME, N)                                                                          \
    __asm__(".text\n"                                                                              \
            ".globl _" #NAME "\n"                                                                  \
            ".p2align 2\n"                                                                         \
            "_" #NAME ":\n"                                                                        \
            "\tadrp x16, _bcn_enif_table@PAGE\n"                                                   \
            "\tadd x16, x16, _bcn_enif_table@PAGEOFF\n"                                            \
            "\tldr x16, [x16, #(" #N " * 8)]\n"                                                    \
            "\tbr x16\n")
#define BCN_ENIF_N(NAME, N) BCN_ENIF(NAME, N)
#define ERL_NIF_API_FUNC_DECL(RET, NAME, ARGS) BCN_ENIF_N(NAME, __COUNTER__)
#include "erl_nif_api_funcs.h"
#undef ERL_NIF_API_FUNC_DECL

/* The count of the functions: the next value of the counter. */
int bcn_enif_count = __COUNTER__;

/* The names, one after the other, each with its zero byte. */
__asm__(".section __TEXT,__const\n"
        ".globl _bcn_enif_names\n"
        "_bcn_enif_names:\n");
#define ERL_NIF_API_FUNC_DECL(RET, NAME, ARGS)                                                     \
    __asm__(".section __TEXT,__const\n"                                                            \
            "\t.asciz \"" #NAME "\"\n")
#include "erl_nif_api_funcs.h"
#undef ERL_NIF_API_FUNC_DECL

/* The addresses of the functions of beam.com, which beam.com writes. */
void *bcn_enif_table[512];

_Static_assert(__COUNTER__ - 1 <= 512, "more than 512 functions enif_*");
