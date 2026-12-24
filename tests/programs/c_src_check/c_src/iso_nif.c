/* The functions of ISO C and the common ones of POSIX and BSD: a NIF can
 * call each of them (docs/NIFS.md, "C code of a project"). run() gives the
 * names of the functions with a wrong result: [] when all are right. The
 * values with no exact form are compared with 5 digits. */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <ctype.h>
#include <erl_nif.h>
#include <errno.h>
#include <fenv.h>
#include <float.h>
#include <inttypes.h>
#include <libgen.h>
#include <limits.h>
#include <locale.h>
#include <malloc.h>
#include <math.h>
#include <regex.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <uchar.h>
#include <unistd.h>
#include <wchar.h>
#include <wctype.h>

static ErlNifEnv *env_;
static ERL_NIF_TERM wrong;

static void check(const char *name, int ok)
{
    if (!ok)
        wrong = enif_make_list_cell(env_, enif_make_atom(env_, name), wrong);
}
#define IS(NAME, OK) check(#NAME, OK)
#define NEAR(NAME, X, Y) check(#NAME, near_(X, Y))
#define TEXT(NAME, S, WANT) check(#NAME, !strcmp(S, WANT))
/* The three functions for double, float and long double. */
#define NEAR3(NAME, Y, ...) NEAR(NAME, NAME(__VA_ARGS__), Y), NEAR(NAME##f, NAME##f(__VA_ARGS__), Y), \
    NEAR(NAME##l, NAME##l(__VA_ARGS__), Y)
#define IS3(NAME, Y, ...) IS(NAME, NAME(__VA_ARGS__) == (Y)), IS(NAME##f, NAME##f(__VA_ARGS__) == (Y)), \
    IS(NAME##l, NAME##l(__VA_ARGS__) == (Y))

static int near_(long double x, long double y)
{
    long double d = x > y ? x - y : y - x, a = y < 0 ? -y : y;
    return d <= (a > 1 ? a : 1) * 0.00001L;
}

static void numbers(void)
{
    /* Not a constant for the compiler. */
    static volatile double half = 0.5, one = 1, two = 2, three = 3, zero = 0;
    int e = 0;
    double whole;
    float wholef;
    long double wholel;

    NEAR3(acos, 1.047197551, half);
    NEAR3(asin, 0.523598775, half);
    NEAR3(atan, 0.463647609, half);
    NEAR3(atan2, 0.463647609, one, two);
    NEAR3(cos, 0.877582561, half);
    NEAR3(sin, 0.479425538, half);
    NEAR3(tan, 0.546302489, half);
    NEAR3(acosh, 1.316957896, two);
    NEAR3(asinh, 0.481211825, half);
    NEAR3(atanh, 0.549306144, half);
    NEAR3(cosh, 1.127625965, half);
    NEAR3(sinh, 0.521095305, half);
    NEAR3(tanh, 0.462117157, half);
    NEAR3(exp, 1.648721270, half);
    NEAR3(exp2, 1.414213562, half);
    NEAR3(exp10, 3.162277660, half);
    NEAR3(expm1, 0.648721270, half);
    NEAR3(log, 1.098612288, three);
    NEAR3(log10, 0.477121254, three);
    NEAR3(log1p, 0.405465108, half);
    NEAR3(log2, 1.584962500, three);
    NEAR3(cbrt, 1.442249570, three);
    NEAR3(sqrt, 1.732050807, three);
    NEAR3(pow, 1.732050807, three, half);
    NEAR3(hypot, 3.605551275, two, three);
    NEAR3(erf, 0.520499877, half);
    NEAR3(erfc, 0.479500122, half);
    NEAR3(lgamma, 0.572364942, half);
    NEAR3(tgamma, 1.772453850, half);
    NEAR(j0, j0(half), 0.938469807), NEAR(j1, j1(half), 0.242268457), NEAR(jn, jn(2, half), 0.030604023);
    NEAR(y0, y0(half), -0.444518733), NEAR(y1, y1(half), -1.471472392), NEAR(yn, yn(2, half), -5.441370837);
    e = 0;
    NEAR(lgamma_r, lgamma_r(-half, &e), 1.265512123), IS(lgamma_r, e == -1);
    IS3(ceil, 1, half);
    IS3(floor, 0, half);
    IS3(trunc, -2, -two - half);
    IS3(round, 3, two + half);
    IS3(rint, 2, two + half);
    IS3(nearbyint, 2, two + half);
    IS3(lround, 3, two + half);
    IS3(llround, 3, two + half);
    IS3(lrint, 2, two + half);
    IS3(llrint, 2, two + half);
    IS3(fabs, 3, -three);
    IS3(fdim, 1, three, two);
    IS3(fma, 7, two, three, one);
    IS3(fmax, 3, two, three);
    IS3(fmin, 2, two, three);
    IS3(fmod, 1, three, two);
    IS3(remainder, -1, three, two);
    IS3(copysign, -3, three, -one);
    IS3(ldexp, 24, three, 3);
    IS3(scalbn, 24, three, 3);
    IS3(scalbln, 24, three, 3);
    IS3(logb, 1, three);
    IS3(ilogb, 1, three);
    IS(ilogb, ilogb(zero) == FP_ILOGB0);
    IS3(remquo, -1, three, two, &e);
    IS(remquo, (e & 7) == 2);
    IS3(frexp, 0.75, three, &e);
    IS(frexp, e == 2);
    IS(modf, modf(two + half, &whole) == 0.5 && whole == 2);
    IS(modff, modff(two + half, &wholef) == 0.5f && wholef == 2);
    IS(modfl, modfl(two + half, &wholel) == 0.5L && wholel == 2);
    IS(modfl, modfl(-one / zero, &wholel) == 0 && isinf(wholel) && modfl(-two - half, &wholel) == -0.5L && wholel == -2);
    IS(nextafter, nextafter(one, two) > one), IS(nextafterf, nextafterf(one, two) > 1.0f);
    IS(nextafterl, nextafterl(one, two) > one), IS(nexttoward, nexttoward(one, two) > one);
    IS(nan, isnan(nan("")) && isnan(nanf("")) && isnan(nanl("")));
    IS(isinf, isinf(one / zero) && isinf(HUGE_VALL) && !isinf((long double)one) && isfinite(half));
    IS(fpclassify, fpclassify(half) == FP_NORMAL && fpclassify(zero) == FP_ZERO &&
                       fpclassify((float)(one / zero)) == FP_INFINITE &&
                       fpclassify((long double)zero / zero) == FP_NAN && fpclassify(DBL_MIN / 2) == FP_SUBNORMAL);
    IS(signbit, signbit(-zero) && signbit(-(float)zero) && signbit(-(long double)zero) && !signbit(one));
    IS(drem, drem(three, two) == -1 && dremf(three, two) == -1);
    IS(finite, finite(one) && !finite(one / zero));
}

/* WebAssembly has no rounding modes and no flags. */
#ifdef __wasm__
static void rounding(void) {}
#else
static void rounding(void)
{
    static volatile double three = 3, one = 1, zero = 0;
    double up, down;
    fenv_t f;
    fexcept_t x;
    int old = fegetround();

    fesetround(FE_UPWARD), up = one / three;
    fesetround(FE_DOWNWARD), down = one / three;
    fesetround(old);
    IS(fesetround, up > down && old == FE_TONEAREST);
    feclearexcept(FE_ALL_EXCEPT);
    one / zero;
    three = one / zero;
    IS(fetestexcept, fetestexcept(FE_ALL_EXCEPT) == FE_DIVBYZERO);
    IS(fegetexceptflag, !fegetexceptflag(&x, FE_ALL_EXCEPT));
    IS(feholdexcept, !feholdexcept(&f) && !fetestexcept(FE_ALL_EXCEPT));
    IS(fesetexceptflag, !fesetexceptflag(&x, FE_ALL_EXCEPT) && fetestexcept(FE_ALL_EXCEPT) == FE_DIVBYZERO);
    feclearexcept(FE_ALL_EXCEPT), feraiseexcept(FE_INVALID);
    IS(feupdateenv, !feupdateenv(&f) && fetestexcept(FE_ALL_EXCEPT) == (FE_DIVBYZERO | FE_INVALID));
    feclearexcept(FE_ALL_EXCEPT);
    IS(fesetenv, !fegetenv(&f) && !fesetenv(&f) && !fetestexcept(FE_ALL_EXCEPT));
    three = 3;
}
#endif

static int by_order(const void *a, const void *b, void *order)
{
    return (*(const int *)a - *(const int *)b) * *(int *)order;
}

static void integers(void)
{
    static volatile long double one = 1;
    int v[] = {3, 1, 2}, order = -1, r;
    char *end;
    unsigned seed = 1;
    long a, b;

    IS(abs, abs(-7) == 7 && labs(-7L) == 7 && llabs(-7LL) == 7 && imaxabs(-7) == 7);
    IS(div, div(-7, 2).quot == -3 && div(-7, 2).rem == -1);
    IS(ldiv, ldiv(-7, 2).quot == -3 && lldiv(-7, 2).rem == -1 && imaxdiv(-7, 2).quot == -3);
    IS(atoi, atoi("42x") == 42 && atol("-42") == -42 && atoll("4294967296") == 4294967296);
    IS(strtol, strtol("-0x1f", NULL, 0) == -31 && strtoul("77", NULL, 8) == 63 && strtoimax("-5", NULL, 10) == -5 &&
                   strtoumax("5", NULL, 10) == 5);
    IS(strtod, strtod("0.1", NULL) == 0.1 && strtof("0.1", NULL) == 0.1f && atof("-2.5") == -2.5);
    /* Each bit of the long double of the CPU: 64 bits or 113 bits. */
    IS(strtold, strtold("0.1x", &end) == one / 10 && *end == 'x' && strtold("-1e23", NULL) == -1e23L && strtold("0x1.8p1", NULL) == 3);
    errno = 0;
    IS(strtold, isinf(strtold("1e9999", NULL)) && errno == ERANGE && isnan(strtold("nan", NULL)) &&
                    (LDBL_MAX_EXP == DBL_MAX_EXP || strtold("1e-4940", NULL) > 0) && strtold("-0", NULL) == 0 && signbit(strtold("-0", NULL)) && strtold("x", &end) == 0 && *end == 'x');
    IS(ffs, ffs(8) == 4 && ffsl(16) == 5 && ffsll(0) == 0);
    IS(htonl, htonl(0x01020304) == 0x04030201 && ntohl(htonl(77)) == 77 && htons(0x0102) == 0x0201 && ntohs(0x0201) == 0x0102);
#ifndef __wasm__
    qsort_r(v, 3, sizeof(v[0]), by_order, &order);
    IS(qsort_r, v[0] == 3 && v[1] == 2 && v[2] == 1);
#endif
    r = rand_r(&seed);
    seed = 1;
    IS(rand_r, r >= 0 && r == rand_r(&seed) && r != rand_r(&seed));
    srandom(7), a = random(), srandom(7), b = random();
    IS(random, a == b && a >= 0);
    srand48(7), a = lrand48(), srand48(7), b = lrand48();
    IS(lrand48, a == b && a >= 0 && drand48() < 1);
}

static void strings(void)
{
    char b[64], c[64], *p, *s;
    regex_t re;
    regmatch_t m[2];

    strcpy(b, "a,b,,c"), p = b;
    s = strsep(&p, ",");
    IS(strsep, !strcmp(s, "a") && !strcmp(strsep(&p, ","), "b") && !*strsep(&p, ",") && !strcmp(p, "c"));
    strcpy(b, " x  y "), s = strtok(b, " ");
    IS(strtok, !strcmp(s, "x") && !strcmp(strtok(NULL, " "), "y") && !strtok(NULL, " "));
    memset(b, 'z', sizeof(b));
    IS(strlcpy, strlcpy(b, "abcdef", 4) == 6 && !strcmp(b, "abc") && b[4] == 'z');
    IS(strlcat, strlcat(b, "def", 6) == 6 && !strcmp(b, "abcde"));
    IS(stpncpy, stpncpy(c, "ab", 4) == c + 2 && !c[3]);
    IS(mempcpy, mempcpy(c, "abc", 4) == c + 4 && !strcmp(c, "abc"));
    IS(memccpy, memccpy(c, "xyz", 'y', 3) == c + 2 && c[2] == 'c');
    IS(memrchr, memrchr("abab", 'a', 4) && !memrchr("abab", 'c', 4));
    strcpy(b, "banana");
    IS(index, index(b, 'n') == b + 2 && rindex(b, 'n') == b + 4 && strchrnul(b, 'x') == b + 6);
    IS(strcasestr, strcasestr(b, "NaN") == b + 2 && !strcasestr(b, "x"));
    IS(strverscmp, strverscmp("a9", "a10") < 0);
    bcopy("moved", b, 6);
    TEXT(bcopy, b, "moved");
    bzero(b, 2), explicit_bzero(b + 2, 2);
    IS(bzero, !b[0] && !b[1] && !b[2] && !b[3] && b[4] == 'd');
    strcpy(b, "/usr/lib"), strcpy(c, "/usr/lib");
    IS(basename, !strcmp(basename(b), "lib") && !strcmp(dirname(c), "/usr"));
    IS(isblank, isblank('\t') && !isblank('x') && isgraph('x') && !isgraph(' ') && ispunct('!') && isascii('a') &&
                    !isascii(200) && toascii(200) == 72);
    IS(regcomp, !regcomp(&re, "b(an)+", REG_EXTENDED) && re.re_nsub == 1);
    IS(regexec, !regexec(&re, "a banana", 2, m, 0) && m[0].rm_so == 2 && m[0].rm_eo == 7 && m[1].rm_so == 5);
    IS(regerror, regexec(&re, "x", 0, NULL, 0) == REG_NOMATCH && regerror(REG_NOMATCH, &re, b, sizeof(b)) > 1);
    regfree(&re);
}

static void wide(void)
{
    wchar_t b[32], *e, *p;
    char c[32];
    mbstate_t st;
    char16_t u16;
    char32_t u32;
    const wchar_t *ws = L"\u01a1x";

    check("escapes", !strcmp("\u01a1\U0001f600", "\xc6\xa1\xf0\x9f\x98\x80") && L"\u01a1"[0] == 0x1a1 && L"\U0001f600"[0] == 0x1f600 &&
                         L"\x1a1z"[0] == 0x1a1 && L"\xffffffff"[0] == (wchar_t)-1 && !wcscmp(L"a\\n", L"a" L"\x5c" L"n") &&
                         sizeof(L"a\0b") == 4 * sizeof(wchar_t) && L"a\0b"[2] == 'b' && L'\u01a1' == 0x1a1);
    IS(wcstof, wcstof(L" -10.5g", &e) == -10.5f && *e == 'g');
    IS(wcstod, wcstod(L"0x1p4", &e) == 16 && !*e && wcstod(L"x1", &e) == 0 && *e == 'x');
    IS(wcstold, wcstold(L"1e3,", &e) == 1000 && *e == ',' && isinf(wcstod(L"-INF", NULL)));
    for (int i = 0; i < 30; i++)
        b[i] = '1';
    b[30] = 0;
    NEAR(wcstod, wcstod(b, NULL) / 1e29, 1.111111111);
    errno = 0;
    IS(wcstof, isinf(wcstof(L"1e39", NULL)) && errno == ERANGE);
    IS(wcstoimax, wcstoimax(L"-12", NULL, 10) == -12 && wcstoumax(L"ff", NULL, 16) == 255 && wcstol(L"9", NULL, 10) == 9);
    IS(wcscpy, !wcscmp(wcscpy(b, L"abc"), L"abc") && wcscat(b, L"def") == b && wcslen(b) == 6);
    IS(wcsncpy, !wcsncmp(wcsncpy(b, L"xy", 2), L"xyc", 3) && !wcscmp(wcsncat(b, L"ghi", 1), L"xycdefg"));
    IS(wcpcpy, wcpcpy(b, L"one") == b + 3 && wcpncpy(b, L"four", 2) == b + 2 && !wcscmp(b, L"foe"));
    IS(wcsstr, wcsstr(L"banana", L"nan") && !wcsstr(L"banana", L"x") && wcsrchr(L"abab", 'b')[1] == 0);
    IS(wcspbrk, *wcspbrk(L"abc", L"cb") == 'b' && wcsspn(L"aab", L"a") == 2 && wcscspn(L"aab", L"b") == 2);
    IS(wcscasecmp, !wcscasecmp(L"AbC", L"aBc") && wcsncasecmp(L"abx", L"ABY", 3) < 0 && wcsnlen(L"abc", 2) == 2);
    wcscpy(b, L"x y");
    IS(wcstok, !wcscmp(wcstok(b, L" ", &p), L"x") && !wcscmp(wcstok(NULL, L" ", &p), L"y"));
    e = wcsdup(L"copy");
    IS(wcsdup, e && !wcscmp(e, L"copy"));
    free(e);
    IS(iswctype, iswctype('7', wctype("digit")) && !iswctype('x', wctype("digit")) && iswblank(' ') && iswgraph('x') &&
                     iswprint('x') && iswcntrl('\n') && towctrans('a', wctrans("toupper")) == 'A');
    IS(wcwidth, wcwidth('a') == 1 && wcwidth(0x4e00) == 2 && wcswidth(L"ab", 2) == 2);
#ifdef __wasm__
    setlocale(LC_CTYPE, "C.UTF-8");
#endif
    IS(swprintf, swprintf(b, 32, L"%d %ls %.2f %s \u01a1", 42, L"w", 0.5, "s") == 13 && !wcscmp(b, L"42 w 0.50 s \u01a1"));
    IS(swprintf, swprintf(b, 4, L"%d", 12345) == -1 && swprintf(b, 4, L"%d", 123) == 3);
    /* The text of the C library of beam.com is UTF-8 on each system. */
    IS(wcstombs, wcstombs(c, L"a\u01a1", sizeof(c)) == 3 && !strcmp(c, "a\xc6\xa1"));
    IS(mbstowcs, mbstowcs(b, "a\xc6\xa1", 32) == 2 && b[1] == 0x1a1);
    IS(mblen, mblen("\xc6\xa1", 2) == 2 && wctomb(c, 0x1a1) == 2);
    memset(&st, 0, sizeof(st));
    IS(wcsrtombs, wcsrtombs(c, &ws, sizeof(c), &st) == 3 && !ws && mbsinit(&st));
    IS(mbrtoc16, mbrtoc16(&u16, "\xc6\xa1", 2, &st) == 2 && u16 == 0x1a1);
    IS(mbrtoc32, mbrtoc32(&u32, "\xc6\xa1", 2, &st) == 2 && u32 == 0x1a1);
    IS(c32rtomb, c32rtomb(c, 0x1a1, &st) == 2 && c16rtomb(c, 0x1a1, &st) == 2 && c[0] == (char)0xc6);
}

/* The edge has no files. */
#ifdef __wasm__
static void files(void) {}
#else
static void files(void)
{
    char *line = NULL, *text = NULL, b[64], small[BUFSIZ];
    size_t n = 0;
    fpos_t pos;
    FILE *f = tmpfile();

    check("asprintf", asprintf(&text, "%d-%s", 42, "x") == 4 && !strcmp(text, "42-x"));
    free(text);
    check("tmpfile", !!f);
    if (!f)
        return;
    /* The buffer has BUFSIZ bytes of the headers of the NIF. */
    setbuf(f, small);
    fputs("one\ntwo;3\n", f), putc_unlocked('4', f), fputs_unlocked("\n", f);
    for (int i = 0; i < 5000; i++)
        fputc(' ', f);
    fflush(f), rewind(f);
    IS(getline, getline(&line, &n, f) == 4 && !strcmp(line, "one\n") && n >= 5);
    IS(fgetpos, !fgetpos(f, &pos));
    IS(getdelim, getdelim(&line, &n, ';', f) == 4 && !strcmp(line, "two;"));
    IS(fsetpos, !fsetpos(f, &pos) && fgets(b, sizeof(b), f) && !strcmp(b, "two;3\n"));
    IS(fgetc_unlocked, fgetc_unlocked(f) == '4' && !feof_unlocked(f) && !ferror_unlocked(f) && fileno_unlocked(f) >= 0);
    flockfile(f), funlockfile(f);
    clearerr(f);
    free(line);
    fclose(f);
    f = fmemopen(b, sizeof(b), "w+");
    IS(fmemopen, f && fputs("memory", f) >= 0 && !fflush(f) && !strcmp(b, "memory"));
    if (f)
        fclose(f);
}
#endif

static void times_(void)
{
    struct tm tm;
    struct timespec ts;
    char b[64];

    memset(&tm, 0, sizeof(tm));
    IS(strptime, strptime("2026-12-24 05:30:00", "%Y-%m-%d %H:%M:%S", &tm) && tm.tm_year == 126 && tm.tm_mon == 11 &&
                     tm.tm_hour == 5);
    tm.tm_wday = 4;
    TEXT(asctime_r, asctime_r(&tm, b), "Thu Dec 24 05:30:00 2026\n");
    TEXT(asctime, asctime(&tm), "Thu Dec 24 05:30:00 2026\n");
    IS(difftime, difftime(10, 4) == 6);
    IS(timespec_get, timespec_get(&ts, TIME_UTC) == TIME_UTC && ts.tv_sec > 1700000000);
    IS(getpagesize, getpagesize() >= 4096);
    IS(pathconf, pathconf(".", _PC_PATH_MAX) >= 256 && pathconf(".", _PC_NAME_MAX) >= 14);
}

static void memory(void)
{
    void *p;
#ifndef __wasm__
    p = memalign(64, 100);
    IS(memalign, p && (uintptr_t)p % 64 == 0);
    free(p);
#endif
    p = reallocarray(NULL, 10, 10);
    IS(reallocarray, p && !reallocarray(p, SIZE_MAX, 2));
    free(p);
}

static ERL_NIF_TERM run(ErlNifEnv *env, int argc, const ERL_NIF_TERM argv[])
{
    (void)argc, (void)argv;
    env_ = env;
    wrong = enif_make_list(env, 0);
    numbers(), rounding(), integers(), strings(), wide(), files(), times_(), memory();
    return wrong;
}

static ErlNifFunc funcs[] = {{"run", 0, run}};
ERL_NIF_INIT(iso_nif, funcs, NULL, NULL, NULL, NULL)
