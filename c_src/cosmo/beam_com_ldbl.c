/*
 * BEAM.com: strtold(), strtold_l() and modfl() of aarch64. Cosmopolitan
 * 4.0.2 uses the long double of x86 there (docs/UPSTREAM.md, C82). The
 * functions of this file take their place in the program that links it:
 * the VM, for the NIFs (beam_com_nif_iso.c), and the C compiler of
 * beam.com, which reads the constants of the source (scripts/tcc.sh).
 * x86_64 needs nothing.
 */

#if defined(__aarch64__)

#include <locale.h>
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <third_party/gdtoa/gdtoa.h>

/* strtold() with the 113 bits of the long double of aarch64, as
 * strtorQ() of gdtoa, which Cosmopolitan does not have. */
long double strtold(const char *s, char **end)
{
    static const FPI format = { 113, 1 - 16383 - 113 + 1, 32766 - 16383 - 113 + 1, FPI_Round_near, 0, 0 };
    unsigned bits[4] = { 0, 0, 0, 0 };
    union {
        long double x;
        uint32_t w[4];
    } u = { 0 };
    int exp = 0, k = strtodg(s, end, &format, &exp, bits);

    switch (k & STRTOG_Retmask) {
    case STRTOG_Normal:
    case STRTOG_Denormal:
        memcpy(u.w, bits, sizeof(u.w));
        /* Bit 112 is 1 in a normal number, and the format does not keep it. */
        if ((k & STRTOG_Retmask) == STRTOG_Normal)
            u.w[3] = (bits[3] & 0xffff) | (uint32_t)(exp + 0x3fff + 112) << 16;
        break;
    case STRTOG_Infinite:
        u.x = __builtin_infl();
        break;
    case STRTOG_NaN:
    case STRTOG_NaNbits:
        u.x = __builtin_nanl("");
        break;
    }
    if (k & STRTOG_Neg)
        u.w[3] |= 0x80000000;
    return u.x;
}

long double strtold_l(const char *s, char **end, locale_t locale)
{
    (void)locale;
    return strtold(s, end);
}

long double modfl(long double x, long double *whole)
{
    *whole = truncl(x);
    return copysignl(isinf(x) ? 0 : x - *whole, x);
}

#endif
