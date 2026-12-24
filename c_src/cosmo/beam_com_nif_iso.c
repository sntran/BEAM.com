/*
 * BEAM.com: functions of ISO C and POSIX that Cosmopolitan does not have,
 * or that stop the program there (beam_com_nif.c includes this file). A
 * NIF finds them in the table of beam_com_nif_libc.h.
 *
 * These functions of Cosmopolitan 4.0.2 have a fault (docs/UPSTREAM.md, C81
 * to C84). The functions of this file take their place in the program,
 * because the linker uses them and not the ones of the libc:
 *   wcstof(), wcstod(), wcstold() and swprintf() stop the program.
 *   x86_64: lrintl() writes over its stack.
 *   aarch64: strtold(), strtold_l() and modfl() use the long double of
 *     x86, with 80 bits. The one of aarch64 has 128 bits.
 *
 * The other functions have a name in the headers of musl, which the C
 * compiler of beam.com uses (docs/NIFS.md). The headers of Cosmopolitan
 * give some of them as a macro, or only declare them.
 */

#include <errno.h>
#include <fenv.h>
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <wctype.h>

#if defined(__x86_64__)

long lrintl(long double x)
{
    long r;
    __asm__("fistpll\t%0" : "=m"(r) : "t"(x) : "st");
    return r;
}

#else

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

/*
 * The text of the number at S, in the bytes of ASCII: BUF, or memory of
 * malloc() for a long text (free it when it is not BUF), or NULL with no
 * memory. Each character of a number is a character of ASCII, so a
 * position in the text is the same position in S.
 */
static char *iso_number(const wchar_t *s, char *buf, size_t size)
{
    size_t i, n = 0;
    char *t = buf;

    while ((s[n] >= '0' && s[n] <= '9') || (s[n] >= 'a' && s[n] <= 'z') ||
           (s[n] >= 'A' && s[n] <= 'Z') || s[n] == '+' || s[n] == '-' || s[n] == '.' ||
           s[n] == '(' || s[n] == ')' || s[n] == '_')
        n++;
    if (n >= size && !(t = malloc(n + 1)))
        return NULL;
    for (i = 0; i < n; i++)
        t[i] = (char)s[i];
    t[n] = 0;
    return t;
}

/* The number of wide characters at S, with FUNC of the narrow characters.
 * With no number, *END is S and the value is 0. */
#define ISO_WCSTO(TYPE, NAME, FUNC)                                                                \
    TYPE NAME(const wchar_t *s, wchar_t **end)                                                     \
    {                                                                                              \
        char buf[128], *t, *e;                                                                     \
        const wchar_t *p = s;                                                                      \
        TYPE x;                                                                                    \
        while (iswspace((wint_t)*p))                                                               \
            p++;                                                                                   \
        if (!(t = iso_number(p, buf, sizeof(buf)))) {                                              \
            if (end)                                                                               \
                *end = (wchar_t *)s;                                                               \
            errno = ENOMEM;                                                                        \
            return 0;                                                                              \
        }                                                                                          \
        x = FUNC(t, &e);                                                                           \
        if (end)                                                                                   \
            *end = (wchar_t *)(e == t ? s : p + (e - t));                                          \
        if (e == t)                                                                                \
            x = 0;                                                                                 \
        if (t != buf)                                                                              \
            free(t);                                                                               \
        return x;                                                                                  \
    }
ISO_WCSTO(float, wcstof, strtof)
ISO_WCSTO(double, wcstod, strtod)
ISO_WCSTO(long double, wcstold, strtold)
#undef ISO_WCSTO

/* swprintf() with the narrow function: the text of FORMAT and the result
 * are in UTF-8. The width of %s and %ls counts bytes, so it is right for
 * ASCII. */
int vswprintf(wchar_t *to, size_t size, const wchar_t *format, va_list va)
{
    size_t n = wcstombs(NULL, format, 0);
    char *narrow, *text = NULL;
    int r = -1;

    if (n == (size_t)-1 || !(narrow = malloc(n + 1)))
        return -1;
    wcstombs(narrow, format, n + 1);
    if (vasprintf(&text, narrow, va) < 0)
        text = NULL;
    free(narrow);
    if (text && (n = mbstowcs(to, text, size)) != (size_t)-1) {
        if (n < size) {
            r = (int)n;
        } else {
            if (size)
                to[size - 1] = 0;
            errno = EOVERFLOW;
        }
    }
    free(text);
    return r;
}

int swprintf(wchar_t *to, size_t size, const wchar_t *format, ...)
{
    va_list va;
    int r;
    va_start(va, format);
    r = vswprintf(to, size, format, va);
    va_end(va);
    return r;
}

/* The functions of the macros fpclassify() and signbit() of musl. */
int __fpclassify(double x)
{
    return fpclassify(x);
}

int __fpclassifyf(float x)
{
    return fpclassify(x);
}

int __fpclassifyl(long double x)
{
    return fpclassify(x);
}

int __signbit(double x)
{
    return !!signbit(x);
}

int __signbitf(float x)
{
    return !!signbit(x);
}

int __signbitl(long double x)
{
    return !!signbit(x);
}

/* A long of Linux has 64 bits, as a long long. */
#undef llround
#undef llroundf
#undef llroundl
#undef llrintl
long long llround(double x)
{
    return lround(x);
}

long long llroundf(float x)
{
    return lroundf(x);
}

long long llroundl(long double x)
{
    return lroundl(x);
}

long long llrintl(long double x)
{
    return lrintl(x);
}

#undef dremf
float dremf(float x, float y)
{
    return remainderf(x, y);
}

#undef erfcf
float erfcf(float x)
{
    return (float)erfc(x);
}

/* The flags of the FPU: the value of fexcept_t is the set of the flags. */
int fegetexceptflag(fexcept_t *flags, int mask)
{
    *flags = (fexcept_t)fetestexcept(mask);
    return 0;
}

int fesetexceptflag(const fexcept_t *flags, int mask)
{
    feclearexcept(~*flags & mask);
    feraiseexcept(*flags & mask);
    return 0;
}

/* rand_r() of musl. */
int rand_r(unsigned *seed)
{
    unsigned x = *seed = *seed * 1103515245 + 12345;
    x ^= x >> 11;
    x ^= x << 7 & 0x9D2C5680;
    x ^= x << 15 & 0xEFC60000;
    x ^= x >> 18;
    return (int)(x / 2);
}

wchar_t *wcpcpy(wchar_t *d, const wchar_t *s)
{
    return wcscpy(d, s) + wcslen(s);
}

wchar_t *wcpncpy(wchar_t *d, const wchar_t *s, size_t n)
{
    return wcsncpy(d, s, n) + wcsnlen(s, n);
}
