/*
 * BEAM.com: the names of glibc that the libstdc++.so.6 of GCC and a NIF
 * in C++ need, and that Cosmopolitan does not have in the form of glibc
 * (beam_com_nif_so.c includes this file). A NIF in C++ for Linux can have
 * libstdc++.so.6 in its folder (so_needed()). libstdc++ uses the locales
 * of glibc (its GNU model), the messages of gettext, the checked
 * functions of _FORTIFY_SOURCE, some numbers and structures of Linux,
 * and on x86_64 the functions of __float128. The inline code of its
 * headers uses the timed waits of pthread with a clock of Linux.
 *
 * Each locale is the C locale. newlocale() gives the C locale for each
 * name, in the layout of glibc, so std::locale("") works with each value
 * of LANG. nl_langinfo_l() gives the values of the C locale of glibc, by
 * the item numbers of glibc. The multibyte functions of Cosmopolitan use
 * UTF-8, so the codeset is UTF-8.
 *
 * A library of Linux gets these functions for the names of glibc
 * (__newlocale) and for the names of POSIX (newlocale): libstdc++ uses
 * both, and a locale of one must never go to the other. freelocale() of
 * Cosmopolitan would unmap the locale of this file. The functions of
 * Cosmopolitan with a locale (strtod_l(), towlower_l()) can get the
 * locale of this file: the musl code of Cosmopolitan reads its first six
 * pointers as the categories, and a NULL category is the C locale.
 */

#include <dirent.h>
#include <libc/calls/struct/statfs.h>
#include <libc/sysv/consts/madv.h>
#include <libc/sysv/consts/msync.h>
#include <libgen.h>
#include <math.h>
#include <semaphore.h>
#include <spawn.h>
#include <sys/file.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/statvfs.h>
#include <time.h>
#include <wctype.h>

/* The struct __locale_struct of glibc: libstdc++ reads the three tables
 * of ctype from it (the layout of __ctype_b_loc()). */
struct bcn_glibc_locale {
    void *data[13]; /* NULL: the categories of musl read the C locale */
    const unsigned short *ctype_b;
    const int32_t *ctype_tolower;
    const int32_t *ctype_toupper;
    const char *names[13];
};
#define BCN_GLIBC_GLOBAL ((void *)-1L) /* LC_GLOBAL_LOCALE */

static struct bcn_glibc_locale bcn_glibc_c;
static pthread_once_t bcn_glibc_once = PTHREAD_ONCE_INIT;
static _Thread_local void *bcn_glibc_current = BCN_GLIBC_GLOBAL;

static void bcn_glibc_c_init(void)
{
    int i;
    bcn_glibc_c.ctype_b = *bcn_ctype_b_loc();
    bcn_glibc_c.ctype_tolower = *bcn_ctype_tolower_loc();
    bcn_glibc_c.ctype_toupper = *bcn_ctype_toupper_loc();
    for (i = 0; i < 13; i++)
        bcn_glibc_c.names[i] = "C";
}

static void *bcn_glibc_c_locale(void)
{
    pthread_once(&bcn_glibc_once, bcn_glibc_c_init);
    return &bcn_glibc_c;
}

/* newlocale(): the C locale for each name. */
static void *bcn_glibc_newlocale(int mask, const char *name, void *base)
{
    (void)mask, (void)base;
    if (!name) {
        errno = EINVAL;
        return NULL;
    }
    return bcn_glibc_c_locale();
}

static void *bcn_glibc_duplocale(void *l)
{
    (void)l;
    return bcn_glibc_c_locale();
}

static void bcn_glibc_freelocale(void *l)
{
    (void)l;
}

/* uselocale(): the locale of the thread. NULL changes nothing. */
static void *bcn_glibc_uselocale(void *l)
{
    void *old = bcn_glibc_current;
    if (l)
        bcn_glibc_current = l;
    return old;
}

/* The items of LC_TIME of glibc from ABDAY_1 (0x20000) to T_FMT_AMPM
 * (0x2002b), in the C locale. The wide items (_NL_WABDAY_1, 0x20034, to
 * _NL_WT_FMT_AMPM) have the same values. */
#define BCN_GLIBC_TIME(X)                                                                          \
    X("Sun") X("Mon") X("Tue") X("Wed") X("Thu") X("Fri") X("Sat") X("Sunday") X("Monday")        \
        X("Tuesday") X("Wednesday") X("Thursday") X("Friday") X("Saturday") X("Jan") X("Feb")       \
            X("Mar") X("Apr") X("May") X("Jun") X("Jul") X("Aug") X("Sep") X("Oct") X("Nov")        \
                X("Dec") X("January") X("February") X("March") X("April") X("May") X("June")       \
                    X("July") X("August") X("September") X("October") X("November")              \
                        X("December") X("AM") X("PM") X("%a %b %e %H:%M:%S %Y") X("%m/%d/%y")    \
                            X("%H:%M:%S") X("%I:%M:%S %p")
#define BCN_GLIBC_NARROW(S) S,
#define BCN_GLIBC_WIDE(S) L"" S,
static const char *const bcn_glibc_time[] = { BCN_GLIBC_TIME(BCN_GLIBC_NARROW) };
static const wchar_t *const bcn_glibc_wtime[] = { BCN_GLIBC_TIME(BCN_GLIBC_WIDE) };
#define BCN_GLIBC_NTIME (sizeof(bcn_glibc_time) / sizeof(bcn_glibc_time[0]))

/* nl_langinfo_l(): the values of the C locale of glibc. An item of the
 * form _WC gives a wide character in the place of the pointer, as glibc
 * does: libstdc++ reads it through a union. */
static char *bcn_glibc_nl_langinfo_l(int item, void *l)
{
    static const char char_max[] = "\377";
    unsigned n = (unsigned)item & 0xffff;
    (void)l;
    switch ((unsigned)item >> 16) {
    case 0: /* LC_CTYPE */
        if (n == 14)       /* CODESET */
            return "UTF-8";
        break;
    case 1: /* LC_NUMERIC */
        if (n == 0)        /* RADIXCHAR */
            return ".";
        if (n == 3)        /* _NL_NUMERIC_DECIMAL_POINT_WC */
            return (char *)(uintptr_t)L'.';
        if (n == 4)        /* _NL_NUMERIC_THOUSANDS_SEP_WC */
            return NULL;
        if (n == 5)        /* _NL_NUMERIC_CODESET */
            return "UTF-8";
        break;             /* THOUSEP and GROUPING: "" */
    case 2: /* LC_TIME */
        if (n < BCN_GLIBC_NTIME)
            return (char *)bcn_glibc_time[n];
        if (n == 0x32)     /* _NL_TIME_ERA_NUM_ENTRIES: 0 */
            return NULL;
        if (n >= 0x34 && n < 0x34 + BCN_GLIBC_NTIME)
            return (char *)bcn_glibc_wtime[n - 0x34];
        if (n >= 0x60 && n <= 0x64) /* the wide items of the era */
            return (char *)L"";
        break;
    case 4: /* LC_MONETARY */
        if (n >= 7 && n <= 0x15 && n != 0xf) /* the numbers: CHAR_MAX */
            return (char *)char_max;
        if (n == 0xf)      /* CRNCYSTR */
            return "-";
        if (n == 0x2b || n == 0x2c) /* the wide decimal point and separator */
            return NULL;
        break;
    case 5: /* LC_MESSAGES */
        if (n == 0)
            return "^[yY]";
        if (n == 1)
            return "^[nN]";
        break;
    }
    return "";
}

/* The multibyte functions of Cosmopolitan write UTF-8. */
static size_t bcn_glibc_mb_cur_max(void)
{
    return MB_CUR_MAX;
}

/* The functions with a locale: the locale is always C. */
static int bcn_glibc_strcoll_l(const char *a, const char *b, void *l)
{
    (void)l;
    return strcoll(a, b);
}

static size_t bcn_glibc_strxfrm_l(char *d, const char *s, size_t n, void *l)
{
    (void)l;
    return strxfrm(d, s, n);
}

static size_t bcn_glibc_strftime_l(char *d, size_t n, const char *f, const struct tm *t, void *l)
{
    (void)l;
    return strftime(d, n, f, t);
}

static double bcn_glibc_strtod_l(const char *s, char **e, void *l)
{
    (void)l;
    return strtod(s, e);
}

static float bcn_glibc_strtof_l(const char *s, char **e, void *l)
{
    (void)l;
    return strtof(s, e);
}

static int bcn_glibc_wcscoll_l(const wchar_t *a, const wchar_t *b, void *l)
{
    (void)l;
    return wcscoll(a, b);
}

static size_t bcn_glibc_wcsxfrm_l(wchar_t *d, const wchar_t *s, size_t n, void *l)
{
    (void)l;
    return wcsxfrm(d, s, n);
}

static size_t bcn_glibc_wcsftime_l(wchar_t *d, size_t n, const wchar_t *f, const struct tm *t,
                                   void *l)
{
    (void)l;
    return wcsftime(d, n, f, t);
}

static wint_t bcn_glibc_towlower_l(wint_t c, void *l)
{
    (void)l;
    return towlower(c);
}

static wint_t bcn_glibc_towupper_l(wint_t c, void *l)
{
    (void)l;
    return towupper(c);
}

/* The wctype_t of glibc is an unsigned long; that of Cosmopolitan fits in
 * it. */
static unsigned long bcn_glibc_wctype_l(const char *name, void *l)
{
    (void)l;
    return (unsigned long)wctype(name);
}

static int bcn_glibc_iswctype_l(wint_t c, unsigned long t, void *l)
{
    (void)l;
    return iswctype(c, (wctype_t)t);
}

/* gettext: libstdc++ gives each message of an exception to dgettext().
 * There is no catalog: each message stays in English. */
static char *bcn_glibc_gettext(const char *msg)
{
    return (char *)msg;
}

static char *bcn_glibc_dgettext(const char *domain, const char *msg)
{
    (void)domain;
    return (char *)msg;
}

static char *bcn_glibc_dcgettext(const char *domain, const char *msg, int category)
{
    (void)domain, (void)category;
    return (char *)msg;
}

static char *bcn_glibc_dcngettext(const char *domain, const char *one, const char *many,
                                  unsigned long n, int category)
{
    (void)domain, (void)category;
    return (char *)(n == 1 ? one : many);
}

static char *bcn_glibc_textdomain(const char *domain)
{
    return (char *)(domain ? domain : "messages");
}

static char *bcn_glibc_bindtextdomain(const char *domain, const char *dir)
{
    (void)domain;
    return (char *)dir;
}

static char *bcn_glibc_bind_codeset(const char *domain, const char *codeset)
{
    (void)domain;
    return (char *)codeset;
}

/* The checked functions of _FORTIFY_SOURCE: the size of the buffer is in
 * wide characters for the wide functions. */
static size_t bcn_glibc_mbsnrtowcs_chk(wchar_t *d, const char **s, size_t nms, size_t n,
                                       mbstate_t *ps, size_t dn)
{
    if (d && n > dn)
        bcn_chk_fail();
    return mbsnrtowcs(d, s, nms, n, ps);
}

static size_t bcn_glibc_mbsrtowcs_chk(wchar_t *d, const char **s, size_t n, mbstate_t *ps,
                                      size_t dn)
{
    if (d && n > dn)
        bcn_chk_fail();
    return mbsrtowcs(d, s, n, ps);
}

static ssize_t bcn_glibc_read_chk(int fd, void *b, size_t n, size_t bn)
{
    if (n > bn)
        bcn_chk_fail();
    return read(fd, b, n);
}

static void bcn_glibc_explicit_bzero_chk(void *d, size_t n, size_t dn)
{
    if (n > dn)
        bcn_chk_fail();
    memset(d, 0, n);
    __asm__ volatile("" : : "r"(d) : "memory"); /* the stores stay */
}

/* The buffer of realpath() has PATH_MAX (4096) bytes on Linux. */
static char *bcn_glibc_realpath_chk(const char *path, char *resolved, size_t rn)
{
    if (resolved && rn < 4096)
        bcn_chk_fail();
    return realpath(path, resolved);
}

static wchar_t *bcn_glibc_wmemcpy_chk(wchar_t *d, const wchar_t *s, size_t n, size_t dn)
{
    if (n > dn)
        bcn_chk_fail();
    return wmemcpy(d, s, n);
}

static wchar_t *bcn_glibc_wmemset_chk(wchar_t *d, wchar_t c, size_t n, size_t dn)
{
    if (n > dn)
        bcn_chk_fail();
    return wmemset(d, c, n);
}

/* openat() with no mode: the flags of Linux (beam_rs_openat()). */
static int bcn_glibc_openat_2(int dir, const char *path, int flags)
{
    return beam_rs_openat(dir, path, flags);
}

/* 0: the process can have threads, so libstdc++ always uses atomic
 * operations. */
static char bcn_glibc_single_threaded = 0;

static uint32_t bcn_glibc_arc4random(void)
{
    uint32_t r;
    if (getentropy(&r, sizeof(r)))
        abort(); /* as glibc, with no source of entropy */
    return r;
}

static int bcn_glibc_get_nprocs(void)
{
    long n = sysconf(_SC_NPROCESSORS_ONLN);
    return n > 0 ? (int)n : 1;
}

/* The numbers of Linux for the folder of the process (AT_FDCWD) and the
 * flags of fchmodat() and unlinkat(). */
#define BCN_LINUX_AT_FDCWD (-100)
#define BCN_LINUX_AT_SYMLINK_NOFOLLOW 0x100
#define BCN_LINUX_AT_REMOVEDIR 0x200

static int bcn_glibc_fchmodat(int dir, const char *path, mode_t mode, int flags)
{
    if (flags & ~BCN_LINUX_AT_SYMLINK_NOFOLLOW) {
        errno = EINVAL;
        return -1;
    }
    return fchmodat(dir == BCN_LINUX_AT_FDCWD ? AT_FDCWD : dir, path, mode,
                    flags ? AT_SYMLINK_NOFOLLOW : 0);
}

static int bcn_glibc_unlinkat(int dir, const char *path, int flags)
{
    if (flags & ~BCN_LINUX_AT_REMOVEDIR) {
        errno = EINVAL;
        return -1;
    }
    return unlinkat(dir == BCN_LINUX_AT_FDCWD ? AT_FDCWD : dir, path, flags ? AT_REMOVEDIR : 0);
}

/* The struct statvfs of glibc on x86_64 and aarch64 (112 bytes). */
struct bcn_glibc_statvfs {
    unsigned long bsize, frsize, blocks, bfree, bavail, files, ffree, favail, fsid, flag, namemax;
    unsigned type;
    int spare[5];
};
_Static_assert(sizeof(struct bcn_glibc_statvfs) == 112, "the struct statvfs of glibc");

static int bcn_glibc_statvfs(const char *path, struct bcn_glibc_statvfs *g)
{
    struct statvfs h;
    if (statvfs(path, &h))
        return -1;
    memset(g, 0, sizeof(*g));
    g->bsize = h.f_bsize;
    g->frsize = h.f_frsize;
    g->blocks = h.f_blocks;
    g->bfree = h.f_bfree;
    g->bavail = h.f_bavail;
    g->files = h.f_files;
    g->ffree = h.f_ffree;
    g->favail = h.f_favail;
    g->fsid = h.f_fsid;
    g->flag = h.f_flag;
    g->namemax = h.f_namemax;
    return 0;
}

#if defined(__x86_64__)
/* The functions of __float128 (binary128) of libgcc. GCC calls these
 * same functions for each operation of __float128, so the code reads the
 * bits only: two words, as in the registers of the SSE unit. */
typedef struct {
    uint64_t lo, hi;
} bcn_q;

static bcn_q bcn_q_bits(__float128 x)
{
    bcn_q q;
    memcpy(&q, &x, sizeof(q));
    return q;
}

static int bcn_q_nan(bcn_q a)
{
    return ((a.hi >> 48) & 0x7fff) == 0x7fff && ((a.hi << 16) | a.lo);
}

/* -1, 0 or 1; 2 when A or B is a NaN. */
static int bcn_q_cmp(__float128 x, __float128 y)
{
    bcn_q a = bcn_q_bits(x), b = bcn_q_bits(y);
    uint64_t ha = a.hi & ~(1ull << 63), hb = b.hi & ~(1ull << 63);
    int sa = (int)(a.hi >> 63), sb = (int)(b.hi >> 63), greater;
    if (bcn_q_nan(a) || bcn_q_nan(b))
        return 2;
    if (!ha && !a.lo && !hb && !b.lo) /* +0 and -0 */
        return 0;
    if (sa != sb)
        return sa ? -1 : 1;
    if (ha == hb && a.lo == b.lo)
        return 0;
    greater = ha > hb || (ha == hb && a.lo > b.lo);
    return greater ^ sa ? 1 : -1;
}

/* The results of libgcc: a NaN gives "not equal" and "not less". The
 * type of the result is a word (long) on x86_64: the caller reads all of
 * the register. */
static long bcn_q_eqtf2(__float128 a, __float128 b)
{
    int c = bcn_q_cmp(a, b);
    return c == 2 ? 1 : c != 0;
}

static long bcn_q_letf2(__float128 a, __float128 b)
{
    int c = bcn_q_cmp(a, b);
    return c == 2 ? 1 : c;
}

static long bcn_q_getf2(__float128 a, __float128 b)
{
    int c = bcn_q_cmp(a, b);
    return c == 2 ? -1 : c;
}

static long bcn_q_unordtf2(__float128 a, __float128 b)
{
    return bcn_q_cmp(a, b) == 2;
}

/* long double of x86_64 (64 bits of precision) to binary128: exact. */
static __float128 bcn_q_from_ld(long double x)
{
    unsigned char b[16];
    uint64_t m;
    uint16_t se;
    bcn_q q;
    __float128 r;
    memcpy(b, &x, 10);
    memcpy(&m, b, 8);
    memcpy(&se, b + 8, 2);
    m &= ~(1ull << 63); /* the explicit bit */
    q.hi = ((uint64_t)se << 48) | (m >> 15);
    q.lo = m << 49;
    memcpy(&r, &q, sizeof(r));
    return r;
}

/* binary128 to long double of x86_64, rounded to the nearest value (ties
 * to even). */
static long double bcn_q_to_ld(__float128 x)
{
    bcn_q q = bcn_q_bits(x);
    unsigned char b[16] = { 0 };
    uint16_t se = (uint16_t)(q.hi >> 48), e = se & 0x7fff;
    uint64_t f = (q.hi << 15) | (q.lo >> 49), rest = q.lo & ((1ull << 49) - 1);
    uint64_t half = 1ull << 48, m;
    long double r;
    f &= ~(1ull << 63);
    if (e == 0x7fff) { /* infinity or NaN */
        m = (1ull << 63) | f;
        if (((q.hi << 16) | q.lo) && !f)
            m |= 1ull << 62; /* a quiet NaN */
    } else {
        m = (e ? 1ull << 63 : 0) | f;
        if (rest > half || (rest == half && (m & 1))) {
            if (++m == 0) { /* 0xffff...ffff + 1 */
                m = 1ull << 63;
                e++;
            } else if (!e && (m >> 63)) {
                e = 1; /* a subnormal that becomes normal */
            }
            if (e == 0x7fff)
                m = 1ull << 63; /* infinity */
        }
        se = (uint16_t)((se & 0x8000) | e);
    }
    memcpy(b, &m, 8);
    memcpy(b + 8, &se, 2);
    memcpy(&r, b, sizeof(r));
    return r;
}

/* strtof128() and strfromf128() of glibc, through long double: 64 bits of
 * precision, not 113. */
static __float128 bcn_q_strtof128(const char *s, char **end)
{
    return bcn_q_from_ld(strtold(s, end));
}

static int bcn_q_strfromf128(char *d, size_t n, const char *format, __float128 x)
{
    char f[32];
    size_t k = strlen(format);
    /* "%[.PRECISION]CONVERSION": the same with L before the conversion. */
    if (k < 2 || k + 2 > sizeof(f) || format[0] != '%') {
        errno = EINVAL;
        return -1;
    }
    memcpy(f, format, k - 1);
    f[k - 1] = 'L';
    f[k] = format[k - 1];
    f[k + 1] = 0;
    return snprintf(d, n, f, bcn_q_to_ld(x));
}
#endif

#if defined(__aarch64__)
/* long double of aarch64 is binary128, but strtold() of Cosmopolitan
 * writes the format of x87 there (strtorx() of gdtoa): 64 bits of
 * mantissa with its explicit bit, then the sign and the exponent. The
 * library gets a strtold() that changes this format to binary128, with
 * no loss. When strtold() of Cosmopolitan gives binary128, the library
 * gets its value as it is. */
static pthread_once_t bcn_ld_once = PTHREAD_ONCE_INIT;
static int bcn_ld_x87;

static void bcn_ld_check(void)
{
    uint64_t w[2];
    long double t = strtold("1.5", NULL);
    memcpy(w, &t, sizeof(w));
    bcn_ld_x87 = w[0] == 0xc000000000000000ull && (w[1] & 0xffff) == 0x3fff;
}

static long double bcn_glibc_strtold(const char *s, char **end)
{
    long double x = strtold(s, end);
    uint64_t w[2], m, f, out[2];
    unsigned e, se;
    pthread_once(&bcn_ld_once, bcn_ld_check);
    if (!bcn_ld_x87)
        return x;
    memcpy(w, &x, sizeof(w));
    m = w[0];
    se = (unsigned)(w[1] & 0xffff);
    e = se & 0x7fff;
    f = m & ~(1ull << 63); /* the explicit bit goes */
    if (!e && (m >> 63))
        e = 1; /* a pseudo-subnormal of x87 */
    out[1] = ((uint64_t)((se & 0x8000) | e) << 48) | (f >> 15);
    out[0] = f << 49;
    memcpy(&x, out, sizeof(x));
    return x;
}

static long double bcn_glibc_strtold_l(const char *s, char **end, void *l)
{
    (void)l;
    return bcn_glibc_strtold(s, end);
}
#endif

/*
 * The timed waits of glibc 2.30 and later take a clock of Linux
 * (CLOCK_REALTIME 0 or CLOCK_MONOTONIC 1), and the functions of pthread
 * give an error number of Linux. A condition variable and a mutex of C++
 * with a timeout use them (std::condition_variable::wait_for,
 * std::timed_mutex). Cosmopolitan has no pthread_cond_clockwait() and no
 * timed lock of a mutex or of a read-write lock: a timed lock tries the
 * lock again after a sleep that doubles, from 1 microsecond to 1
 * millisecond, until the time ends.
 */
static int bcn_glibc_clock(int clock)
{
    return clock == 0 || clock == 1 ? host_clock(clock) : -1;
}

/* The absolute time ABS of the clock FROM, as a time of the clock TO. */
static struct timespec bcn_glibc_abs(int from, int to, const struct timespec *abs)
{
    struct timespec a, b, r;
    int64_t ns;
    if (from == to)
        return *abs;
    clock_gettime(from, &a);
    clock_gettime(to, &b);
    ns = (int64_t)(abs->tv_sec - a.tv_sec) * 1000000000 + (abs->tv_nsec - a.tv_nsec);
    if (ns < 0)
        ns = 0;
    ns += (int64_t)b.tv_nsec;
    r.tv_sec = b.tv_sec + ns / 1000000000;
    r.tv_nsec = ns % 1000000000;
    return r;
}

static int bcn_glibc_valid(const struct timespec *abs)
{
    return abs && abs->tv_nsec >= 0 && abs->tv_nsec < 1000000000;
}

static int bcn_glibc_cond_timedwait(pthread_cond_t *c, pthread_mutex_t *m,
                                    const struct timespec *abs)
{
    return linux_errno(pthread_cond_timedwait(c, m, abs));
}

static int bcn_glibc_cond_clockwait(pthread_cond_t *c, pthread_mutex_t *m, int clock,
                                    const struct timespec *abs)
{
    struct timespec t;
    int host = bcn_glibc_clock(clock);
    if (host < 0 || !bcn_glibc_valid(abs))
        return 22; /* EINVAL */
    t = bcn_glibc_abs(host, c->_clock, abs);
    return linux_errno(pthread_cond_timedwait(c, m, &t));
}

static int bcn_glibc_condattr_setclock(pthread_condattr_t *a, int clock)
{
    int host = bcn_glibc_clock(clock);
    if (host < 0)
        return 22;
    return linux_errno(pthread_condattr_setclock(a, host));
}

static int bcn_glibc_condattr_getclock(const pthread_condattr_t *a, int *clock)
{
    *clock = a->_clock == CLOCK_MONOTONIC ? 1 : 0;
    return 0;
}

/* The timed lock of TRY (a mutex or a read-write lock) on the clock of
 * Linux CLOCK. */
static int bcn_glibc_timed(int (*try)(void *), void *lock, int clock, const struct timespec *abs)
{
    long ns = 1000;
    int host = bcn_glibc_clock(clock), r;
    if (host < 0 || !bcn_glibc_valid(abs))
        return 22;
    for (;;) {
        struct timespec now, s;
        int64_t left;
        if ((r = try(lock)) != EBUSY)
            return linux_errno(r);
        clock_gettime(host, &now);
        left = (int64_t)(abs->tv_sec - now.tv_sec) * 1000000000 + (abs->tv_nsec - now.tv_nsec);
        if (left <= 0)
            return 110; /* ETIMEDOUT */
        s.tv_sec = 0;
        s.tv_nsec = left < ns ? (long)left : ns;
        nanosleep(&s, NULL);
        if (ns < 1000000)
            ns *= 2;
    }
}

static int bcn_glibc_try_mutex(void *m)
{
    return pthread_mutex_trylock(m);
}

static int bcn_glibc_try_rd(void *l)
{
    return pthread_rwlock_tryrdlock(l);
}

static int bcn_glibc_try_wr(void *l)
{
    return pthread_rwlock_trywrlock(l);
}

static int bcn_glibc_mutex_trylock(pthread_mutex_t *m)
{
    return linux_errno(pthread_mutex_trylock(m));
}

static int bcn_glibc_mutex_clocklock(pthread_mutex_t *m, int clock, const struct timespec *abs)
{
    return bcn_glibc_timed(bcn_glibc_try_mutex, m, clock, abs);
}

static int bcn_glibc_mutex_timedlock(pthread_mutex_t *m, const struct timespec *abs)
{
    return bcn_glibc_timed(bcn_glibc_try_mutex, m, 0, abs);
}

static int bcn_glibc_rwlock_tryrdlock(pthread_rwlock_t *l)
{
    return linux_errno(pthread_rwlock_tryrdlock(l));
}

static int bcn_glibc_rwlock_trywrlock(pthread_rwlock_t *l)
{
    return linux_errno(pthread_rwlock_trywrlock(l));
}

static int bcn_glibc_rwlock_clockrdlock(pthread_rwlock_t *l, int clock, const struct timespec *abs)
{
    return bcn_glibc_timed(bcn_glibc_try_rd, l, clock, abs);
}

static int bcn_glibc_rwlock_clockwrlock(pthread_rwlock_t *l, int clock, const struct timespec *abs)
{
    return bcn_glibc_timed(bcn_glibc_try_wr, l, clock, abs);
}

static int bcn_glibc_rwlock_timedrdlock(pthread_rwlock_t *l, const struct timespec *abs)
{
    return bcn_glibc_timed(bcn_glibc_try_rd, l, 0, abs);
}

static int bcn_glibc_rwlock_timedwrlock(pthread_rwlock_t *l, const struct timespec *abs)
{
    return bcn_glibc_timed(bcn_glibc_try_wr, l, 0, abs);
}

/*
 * The names that the std of Rust for glibc and other libraries need (the
 * builds of explorer, wasmex, ex_secp256k1, resvg and other packages of
 * Hex; tests/programs/keccak_check.erl). A library often only names them: a function that a NIF does
 * not call still must have an address for the load. The numbers of Linux
 * become the numbers of the system; a function of Linux that the system
 * does not have (waitid, mkfifo, and epoll and eventfd on another system
 * than Linux) fails with ENOSYS.
 */
static int bcn_glibc_dir(int dir)
{
    return dir == BCN_LINUX_AT_FDCWD ? AT_FDCWD : dir;
}

static int bcn_glibc_enosys(void)
{
    errno = ENOSYS;
    return -1;
}

/* access() and faccessat(): R_OK (4), W_OK (2) and X_OK (1) of Linux.
 * Cosmopolitan has other values on Windows (the generic rights of
 * Windows), and refuses the values of Linux there. */
static int bcn_glibc_amode(int m, int *out)
{
    int r = 0;
    if (m & ~7)
        return 0;
    if (m & 4)
        r |= (int)R_OK;
    if (m & 2)
        r |= W_OK;
    if (m & 1)
        r |= X_OK;
    *out = r;
    return 1;
}

static int bcn_glibc_access(const char *path, int mode)
{
    int m;
    if (!bcn_glibc_amode(mode, &m)) {
        errno = EINVAL;
        return -1;
    }
    return access(path, m);
}

/* AT_SYMLINK_NOFOLLOW (0x100) and AT_EACCESS (0x200) of Linux. */
static int bcn_glibc_faccessat(int dir, const char *path, int mode, int flags)
{
    int m, f = 0;
    if (!bcn_glibc_amode(mode, &m) || (flags & ~0x300)) {
        errno = EINVAL;
        return -1;
    }
    if (flags & 0x100)
        f |= AT_SYMLINK_NOFOLLOW;
    if (flags & 0x200)
        f |= AT_EACCESS;
    return faccessat(bcn_glibc_dir(dir), path, m, f);
}

static int bcn_glibc_eaccess(const char *path, int mode)
{
    return bcn_glibc_faccessat(BCN_LINUX_AT_FDCWD, path, mode, 0x200);
}

/*
 * epoll and eventfd on Linux: the system calls themselves, with the
 * structures of Linux of the library (struct epoll_event is packed on
 * x86_64), through linux_syscall() of c_src/rust/cosmo_rust.c. The I/O
 * driver of Tokio (mio) needs them: wasmex starts a runtime of Tokio with
 * each driver.
 *
 * On x86_64 on FreeBSD, NetBSD and macOS (an Intel Mac), the functions
 * use kqueue (bcn_kq_*, below). On Windows, they use poll()
 * (beam_com_nif_epoll.c). On OpenBSD (bcn_kq_ok()), they fail with
 * ENOSYS, and the panic of the library is an error of the call
 * (nif_panicked).
 */
#if defined(__x86_64__)
#define BCN_NR_EPOLL_CREATE1 291
#define BCN_NR_EPOLL_CTL 233
#define BCN_NR_EPOLL_PWAIT 281
#define BCN_NR_EVENTFD2 290
#else
#define BCN_NR_EPOLL_CREATE1 20
#define BCN_NR_EPOLL_CTL 21
#define BCN_NR_EPOLL_PWAIT 22
#define BCN_NR_EVENTFD2 19
#endif

/* The numbers of Linux. */
#define BCN_EPOLLIN 0x001u
#define BCN_EPOLLPRI 0x002u
#define BCN_EPOLLOUT 0x004u
#define BCN_EPOLLERR 0x008u
#define BCN_EPOLLHUP 0x010u
#define BCN_EPOLLRDHUP 0x2000u
#define BCN_EPOLLONESHOT 0x40000000u
#define BCN_EPOLLET 0x80000000u
#define BCN_EPOLL_CTL_ADD 1
#define BCN_EPOLL_CTL_DEL 2
#define BCN_EPOLL_CTL_MOD 3
#define BCN_LINUX_O_CLOEXEC 0x80000
#define BCN_LINUX_O_NONBLOCK 0x800

#if defined(__x86_64__)
#include <fcntl.h>

/*
 * epoll on kqueue. An epoll fd is a kqueue. EPOLLIN (and EPOLLPRI and
 * EPOLLRDHUP) is the filter EVFILT_READ, and EPOLLOUT is EVFILT_WRITE.
 * EPOLLET is EV_CLEAR and EPOLLONESHOT is EV_ONESHOT: mio uses EPOLLET,
 * as it uses EV_CLEAR on the BSD systems. The data of the event is the
 * udata of each filter, and epoll_wait() gives one event for each filter:
 * EV_EOF of EVFILT_READ is EPOLLRDHUP, EV_EOF of EVFILT_WRITE is
 * EPOLLHUP, and EV_EOF with an error is EPOLLERR.
 *
 * The system calls and the struct kevent of each system:
 *
 *   FreeBSD  kqueue 362, kevent 560: 64 bytes (ext[4]), filters -1, -2.
 *   OpenBSD  kqueue 269, kevent 72: 32 bytes, filters -1, -2.
 *   NetBSD   kqueue 344, __kevent100 501: 72 bytes (a filter and flags of
 *            32 bits, ext[4]), filters 0, 1. Before NetBSD 11,
 *            __kevent50 435: 40 bytes, with no ext.
 *   macOS    kqueue 362, kevent 363 (BSD class 0x2000000): 32 bytes,
 *            filters -1, -2.
 *
 * The flags have the same values on each system.
 */
#define BCN_EV_ADD 0x1u
#define BCN_EV_DELETE 0x2u
#define BCN_EV_ONESHOT 0x10u
#define BCN_EV_CLEAR 0x20u
#define BCN_EV_ERROR 0x4000u
#define BCN_EV_EOF 0x8000u
#define BCN_KQ_READ 0
#define BCN_KQ_WRITE 1
#define BCN_KQ_MAX 64

struct bcn_kev {
    uint64_t ident;
    int filter; /* BCN_KQ_READ or BCN_KQ_WRITE */
    unsigned flags, fflags;
    int64_t data;
    uint64_t udata;
};

/* A system call of a BSD system: the value, or -1 with errno. The carry
 * flag tells an error. */
static long bcn_bsd_call(long nr, long a, long b, long c, long d, long e, long f)
{
    register long r10 __asm__("r10") = d;
    register long r8 __asm__("r8") = e;
    register long r9 __asm__("r9") = f;
    unsigned char cf;
    __asm__ volatile("syscall\n\tsetc %1"
                     : "+a"(nr), "=q"(cf), "+D"(a), "+S"(b), "+d"(c), "+r"(r10), "+r"(r8),
                       "+r"(r9)
                     :
                     : "rcx", "r11", "memory", "cc");
    if (cf) {
        errno = (int)nr;
        return -1;
    }
    return nr;
}

/* Not on OpenBSD: there, wasmex ended the VM (Illegal instruction, CI run
 * 50881433033). A possible cause, which no test shows: OpenBSD permits a
 * stack only in memory of MAP_STACK, and wasmtime runs its code on stacks
 * of its own mmap() with no MAP_STACK. With no epoll, the runtime of
 * Tokio does not start, and the call of wasmex gives an error. */
static int bcn_kq_ok(void)
{
    return IsFreebsd() || IsNetbsd() || IsXnu();
}

/* NetBSD: 501 (NetBSD 11), else 435. */
static int bcn_kq_netbsd_new = -1;

/* The size of a struct kevent of the system. */
static size_t bcn_kq_size(void)
{
    if (IsFreebsd())
        return 64;
    if (IsNetbsd())
        return bcn_kq_netbsd_new == 0 ? 40 : 72;
    return 32;
}

static void bcn_kq_put(unsigned char *p, const struct bcn_kev *k)
{
    size_t n = bcn_kq_size();
    memset(p, 0, n);
    memcpy(p, &k->ident, 8);
    if (IsNetbsd()) {
        uint32_t f = k->filter == BCN_KQ_WRITE ? 1 : 0, fl = k->flags;
        memcpy(p + 8, &f, 4);
        memcpy(p + 12, &fl, 4);
        memcpy(p + 16, &k->fflags, 4);
        memcpy(p + 24, &k->data, 8);
        memcpy(p + 32, &k->udata, 8);
    } else {
        int16_t f = k->filter == BCN_KQ_WRITE ? -2 : -1;
        uint16_t fl = (uint16_t)k->flags;
        memcpy(p + 8, &f, 2);
        memcpy(p + 10, &fl, 2);
        memcpy(p + 12, &k->fflags, 4);
        memcpy(p + 16, &k->data, 8);
        memcpy(p + 24, &k->udata, 8);
    }
}

static void bcn_kq_get(const unsigned char *p, struct bcn_kev *k)
{
    memcpy(&k->ident, p, 8);
    if (IsNetbsd()) {
        uint32_t f, fl;
        memcpy(&f, p + 8, 4);
        memcpy(&fl, p + 12, 4);
        memcpy(&k->fflags, p + 16, 4);
        memcpy(&k->data, p + 24, 8);
        memcpy(&k->udata, p + 32, 8);
        k->filter = f == 1 ? BCN_KQ_WRITE : BCN_KQ_READ;
        k->flags = fl;
    } else {
        int16_t f;
        uint16_t fl;
        memcpy(&f, p + 8, 2);
        memcpy(&fl, p + 10, 2);
        memcpy(&k->fflags, p + 12, 4);
        memcpy(&k->data, p + 16, 8);
        memcpy(&k->udata, p + 24, 8);
        k->filter = f == -2 ? BCN_KQ_WRITE : BCN_KQ_READ;
        k->flags = fl;
    }
}

static int bcn_kq_create(void)
{
    long nr = IsFreebsd() ? 362 : IsOpenbsd() ? 269 : IsNetbsd() ? 344 : 0x2000000 | 362;
    return (int)bcn_bsd_call(nr, 0, 0, 0, 0, 0, 0);
}

/* kevent(): the number of events, or -1 with errno. */
static int bcn_kq_kevent(int kq, const void *changes, int nchanges, void *events, int nevents,
                         const struct timespec *ts)
{
    long r;
    if (IsNetbsd()) {
        if (bcn_kq_netbsd_new != 0) {
            r = bcn_bsd_call(501, kq, (long)changes, nchanges, (long)events, nevents, (long)ts);
            if (r >= 0 || errno != ENOSYS || bcn_kq_netbsd_new == 1) {
                if (r >= 0)
                    bcn_kq_netbsd_new = 1;
                return (int)r;
            }
            /* No __kevent100: the structures of the caller have the size
             * of NetBSD 11, so the caller gets EAGAIN once and builds
             * them again. */
            bcn_kq_netbsd_new = 0;
            errno = EAGAIN;
            return -1;
        }
        return (int)bcn_bsd_call(435, kq, (long)changes, nchanges, (long)events, nevents, (long)ts);
    }
    return (int)bcn_bsd_call(IsFreebsd() ? 560 : IsOpenbsd() ? 72 : 0x2000000 | 363, kq,
                             (long)changes, nchanges, (long)events, nevents, (long)ts);
}

/* One change of a filter: 0, or -1 with errno. */
static int bcn_kq_change(int kq, int fd, int filter, unsigned flags, uint64_t udata)
{
    unsigned char buf[72];
    struct bcn_kev k = { (uint64_t)fd, filter, flags, 0, 0, udata };
    int r, i;
    for (i = 0; i < 2; i++) {
        bcn_kq_put(buf, &k);
        r = bcn_kq_kevent(kq, buf, 1, NULL, 0, NULL);
        if (r >= 0)
            return 0;
        if (!(IsNetbsd() && errno == EAGAIN && bcn_kq_netbsd_new == 0))
            return -1;
    }
    return -1;
}

static int bcn_kq_epoll_create(int flags)
{
    int kq;
    if (flags & ~BCN_LINUX_O_CLOEXEC) {
        errno = EINVAL;
        return -1;
    }
    if ((kq = bcn_kq_create()) < 0)
        return -1;
    /* A kqueue does not go to a child of fork(). */
    if (flags & BCN_LINUX_O_CLOEXEC)
        fcntl(kq, F_SETFD, FD_CLOEXEC);
    return kq;
}

static int bcn_kq_epoll_ctl(int kq, int op, int fd, const void *event)
{
    unsigned ev, flags;
    uint64_t data;
    int r, w, e;
    if (op == BCN_EPOLL_CTL_DEL) {
        r = bcn_kq_change(kq, fd, BCN_KQ_READ, BCN_EV_DELETE, 0);
        e = errno;
        w = bcn_kq_change(kq, fd, BCN_KQ_WRITE, BCN_EV_DELETE, 0);
        if (!r || !w)
            return 0;
        errno = e;
        return -1;
    }
    if (op != BCN_EPOLL_CTL_ADD && op != BCN_EPOLL_CTL_MOD) {
        errno = EINVAL;
        return -1;
    }
    if (!event) {
        errno = EFAULT;
        return -1;
    }
    memcpy(&ev, event, 4);
    memcpy(&data, (const char *)event + 4, 8);
    flags = BCN_EV_ADD | (ev & BCN_EPOLLET ? BCN_EV_CLEAR : 0) |
            (ev & BCN_EPOLLONESHOT ? BCN_EV_ONESHOT : 0);
    if (ev & (BCN_EPOLLIN | BCN_EPOLLPRI | BCN_EPOLLRDHUP)) {
        if (bcn_kq_change(kq, fd, BCN_KQ_READ, flags, data))
            return -1;
    } else if (op == BCN_EPOLL_CTL_MOD) {
        bcn_kq_change(kq, fd, BCN_KQ_READ, BCN_EV_DELETE, 0);
    }
    if (ev & BCN_EPOLLOUT) {
        if (bcn_kq_change(kq, fd, BCN_KQ_WRITE, flags, data))
            return -1;
    } else if (op == BCN_EPOLL_CTL_MOD) {
        bcn_kq_change(kq, fd, BCN_KQ_WRITE, BCN_EV_DELETE, 0);
    }
    return 0;
}

/* EVENTS: the struct epoll_event of Linux for x86_64, packed (12 bytes). */
static int bcn_kq_epoll_wait(int kq, void *events, int max, int timeout)
{
    unsigned char buf[BCN_KQ_MAX * 72];
    struct timespec ts, *tp = NULL;
    struct bcn_kev k;
    int n = max > BCN_KQ_MAX ? BCN_KQ_MAX : max, r, i, tries;
    size_t size;
    if (max <= 0 || !events) {
        errno = EINVAL;
        return -1;
    }
    if (timeout >= 0) {
        ts.tv_sec = timeout / 1000;
        ts.tv_nsec = (long)(timeout % 1000) * 1000000;
        tp = &ts;
    }
    for (tries = 0;; tries++) {
        size = bcn_kq_size();
        r = bcn_kq_kevent(kq, NULL, 0, buf, n, tp);
        if (r >= 0 || tries || !(IsNetbsd() && errno == EAGAIN && bcn_kq_netbsd_new == 0))
            break;
    }
    if (r < 0)
        return -1;
    for (i = 0; i < r; i++) {
        unsigned e;
        bcn_kq_get(buf + (size_t)i * size, &k);
        if (k.filter == BCN_KQ_WRITE) {
            e = BCN_EPOLLOUT;
            if (k.flags & BCN_EV_EOF)
                e |= BCN_EPOLLHUP;
        } else {
            e = BCN_EPOLLIN;
            if (k.flags & BCN_EV_EOF)
                e |= BCN_EPOLLRDHUP;
        }
        if ((k.flags & BCN_EV_ERROR) || ((k.flags & BCN_EV_EOF) && k.fflags))
            e |= BCN_EPOLLERR;
        memcpy((char *)events + (size_t)i * 12, &e, 4);
        memcpy((char *)events + (size_t)i * 12 + 4, &k.udata, 8);
    }
    return r;
}

/*
 * eventfd: a FIFO that is open for read and write, which the BSD systems
 * and macOS permit. A write of the 8 bytes of a value goes to the FIFO,
 * and a read gives the 8 bytes of one write: an event of EVFILT_READ for
 * each write. mio writes 1 to wake the driver, and reads only when a
 * write gives EAGAIN (a full FIFO), so the value that a read gives does
 * not matter to it. EFD_SEMAPHORE is not supported.
 */
static int bcn_kq_eventfd(unsigned initval, int flags)
{
    char dir[512], path[600];
    const char *tmp = getenv("TMPDIR");
    long nr = IsXnu() ? 0x2000000 | 132 : 132; /* mkfifo */
    int fd, e;
    if (flags & ~(BCN_LINUX_O_CLOEXEC | BCN_LINUX_O_NONBLOCK)) {
        errno = EINVAL;
        return -1;
    }
    if (!tmp || !*tmp)
        tmp = "/tmp";
    if (snprintf(dir, sizeof(dir), "%s/beam_com_efd.XXXXXX", tmp) >= (int)sizeof(dir)) {
        errno = ENAMETOOLONG;
        return -1;
    }
    if (!mkdtemp(dir))
        return -1;
    snprintf(path, sizeof(path), "%s/e", dir);
    if (bcn_bsd_call(nr, (long)path, 0600, 0, 0, 0, 0) < 0) {
        e = errno;
        rmdir(dir);
        errno = e;
        return -1;
    }
    fd = open(path, O_RDWR | (flags & BCN_LINUX_O_NONBLOCK ? O_NONBLOCK : 0) |
                        (flags & BCN_LINUX_O_CLOEXEC ? O_CLOEXEC : 0));
    e = errno;
    unlink(path);
    rmdir(dir);
    errno = e;
    if (fd >= 0 && initval) {
        uint64_t v = initval;
        if (write(fd, &v, 8) != 8) {
            e = errno;
            close(fd);
            errno = e;
            return -1;
        }
    }
    return fd;
}
#endif

static int bcn_glibc_msg(int f);
static ssize_t bcn_glibc_send(int fd, const void *b, size_t n, int f);
static ssize_t bcn_glibc_recv(int fd, void *b, size_t n, int f);
static ssize_t bcn_glibc_sendto(int fd, const void *b, size_t n, int f, const struct sockaddr *a,
                                socklen_t al);
static ssize_t bcn_glibc_recvfrom(int fd, void *b, size_t n, int f, struct sockaddr *a,
                                  socklen_t *al);

/* epoll and eventfd on poll(), for Windows. */
#include "beam_com_nif_epoll.c"

static int bcn_glibc_epoll_create1(int flags)
{
    if (bcn_ep_on())
        return bcn_ep_create(flags);
#if defined(__x86_64__)
    if (bcn_kq_ok())
        return bcn_kq_epoll_create(flags);
#endif
    if (!IsLinux())
        return bcn_glibc_enosys();
    return (int)linux_syscall(BCN_NR_EPOLL_CREATE1, flags, 0, 0, 0, 0, 0);
}

static int bcn_glibc_epoll_create(int size)
{
    if (size <= 0) {
        errno = EINVAL;
        return -1;
    }
    return bcn_glibc_epoll_create1(0);
}

static int bcn_glibc_epoll_ctl(int epfd, int op, int fd, void *event)
{
    if (bcn_ep_on())
        return bcn_ep_ctl(epfd, op, fd, event);
#if defined(__x86_64__)
    if (bcn_kq_ok())
        return bcn_kq_epoll_ctl(epfd, op, fd, event);
#endif
    if (!IsLinux())
        return bcn_glibc_enosys();
    return (int)linux_syscall(BCN_NR_EPOLL_CTL, epfd, op, fd, (long)event, 0, 0);
}

/* The sigset_t of the kernel has 8 bytes. With kqueue and with poll(), a
 * mask of signals is not supported (ENOSYS): mio and Tokio give none. */
static int bcn_glibc_epoll_pwait(int epfd, void *events, int max, int timeout,
                                 const void *sigmask)
{
    if (bcn_ep_on()) {
        if (sigmask)
            return bcn_glibc_enosys();
        return bcn_ep_wait(epfd, events, max, timeout);
    }
#if defined(__x86_64__)
    if (bcn_kq_ok()) {
        if (sigmask)
            return bcn_glibc_enosys();
        return bcn_kq_epoll_wait(epfd, events, max, timeout);
    }
#endif
    if (!IsLinux())
        return bcn_glibc_enosys();
    return (int)linux_syscall(BCN_NR_EPOLL_PWAIT, epfd, (long)events, max, timeout,
                                (long)sigmask, 8);
}

static int bcn_glibc_epoll_wait(int epfd, void *events, int max, int timeout)
{
    return bcn_glibc_epoll_pwait(epfd, events, max, timeout, NULL);
}

/* EFD_CLOEXEC and EFD_NONBLOCK of Linux go to the system call as they are. */
static int bcn_glibc_eventfd(unsigned initval, int flags)
{
    if (bcn_ep_on())
        return bcn_ep_eventfd(initval, flags);
#if defined(__x86_64__)
    if (bcn_kq_ok())
        return bcn_kq_eventfd(initval, flags);
#endif
    if (!IsLinux())
        return bcn_glibc_enosys();
    return (int)linux_syscall(BCN_NR_EVENTFD2, initval, flags, 0, 0, 0, 0);
}

/* flock(): LOCK_SH 1, LOCK_EX 2, LOCK_NB 4 and LOCK_UN 8 of Linux. */
static int bcn_glibc_flock(int fd, int op)
{
    int h = 0;
    if (op & ~15) {
        errno = EINVAL;
        return -1;
    }
    if (op & 1)
        h |= LOCK_SH;
    if (op & 2)
        h |= LOCK_EX;
    if (op & 4)
        h |= LOCK_NB;
    if (op & 8)
        h |= LOCK_UN;
    return flock(fd, h);
}

/* futimens(): UTIME_NOW and UTIME_OMIT of Linux in tv_nsec. */
static int bcn_glibc_futimens(int fd, const struct timespec *t)
{
    struct timespec h[2];
    int i;
    if (!t)
        return futimens(fd, NULL);
    for (i = 0; i < 2; i++) {
        h[i] = t[i];
        if (t[i].tv_nsec == (1l << 30) - 1)
            h[i].tv_nsec = UTIME_NOW;
        else if (t[i].tv_nsec == (1l << 30) - 2)
            h[i].tv_nsec = UTIME_OMIT;
    }
    return futimens(fd, h);
}

/* linkat(): AT_SYMLINK_FOLLOW (0x400) of Linux. */
static int bcn_glibc_linkat(int od, const char *op, int nd, const char *np, int flags)
{
    if (flags & ~0x400) {
        errno = EINVAL;
        return -1;
    }
    return linkat(bcn_glibc_dir(od), op, bcn_glibc_dir(nd), np, flags ? AT_SYMLINK_FOLLOW : 0);
}

static int bcn_glibc_mkdirat(int dir, const char *path, mode_t mode)
{
    return mkdirat(bcn_glibc_dir(dir), path, mode);
}

static int bcn_glibc_renameat(int od, const char *op, int nd, const char *np)
{
    return renameat(bcn_glibc_dir(od), op, bcn_glibc_dir(nd), np);
}

/*
 * The private anonymous memory of a library on Windows (bcn_res_*). mmap()
 * of Cosmopolitan does not have two properties of Linux there:
 *
 *   - A mapping of PROT_NONE uses no memory. wasmtime maps 4 GB or more
 *     for each memory of a WebAssembly module, and then makes the first
 *     pages accessible. Cosmopolitan commits all of it, so some modules
 *     use all the memory that the system can commit.
 *   - munmap() takes a part of a mapping. wasmtime cuts its code to an
 *     alignment of 64 KB on aarch64, and aborts on an error.
 *
 * So the loader reserves each such mapping itself, and commits the pages
 * that the library can access. munmap() of a part gives the memory of the
 * part back, and the last part releases the addresses.
 */
#include <libc/nt/enum/memflags.h>
#include <libc/nt/enum/pageflags.h>
#include <libc/nt/memory.h>
#include <libc/nt/struct/memorybasicinformation.h>

struct bcn_res {
    char *addr;
    size_t size, live; /* live: the bytes that munmap() did not take */
    struct bcn_res *next;
};

static struct bcn_res *bcn_res_all;
static pthread_mutex_t bcn_res_mu = PTHREAD_MUTEX_INITIALIZER;

/* The mapping of bcn_glibc_mmap() with all of [A, A + N), or NULL. With the lock. */
static struct bcn_res **bcn_res_find(const void *a, size_t n)
{
    const char *p = a;
    struct bcn_res **r;
    for (r = &bcn_res_all; *r; r = &(*r)->next)
        if (p >= (*r)->addr && p < (*r)->addr + (*r)->size &&
            n <= (size_t)((*r)->addr + (*r)->size - p))
            return r;
    return NULL;
}

static uint32_t bcn_res_prot(int prot)
{
    if (prot & PROT_EXEC)
        return prot & PROT_WRITE  ? kNtPageExecuteReadwrite
               : prot & PROT_READ ? kNtPageExecuteRead
                                  : kNtPageExecute;
    return prot & PROT_WRITE ? kNtPageReadwrite : prot & PROT_READ ? kNtPageReadonly : kNtPageNoaccess;
}

/* mprotect() of pages of such a mapping: 1, or 0 with errno. For
 * PROT_NONE, a page with no commit stays as it is. */
static int bcn_res_mprotect(char *a, size_t n, int prot)
{
    uint32_t old, p = bcn_res_prot(prot);
    char *end = a + n;
    if (prot) {
        if (VirtualAlloc(a, n, kNtMemCommit, p) && VirtualProtect(a, n, p, &old))
            return 1;
        errno = ENOMEM;
        return 0;
    }
    while (a < end) {
        struct NtMemoryBasicInformation m;
        size_t k;
        if (!VirtualQuery(a, &m, sizeof(m)))
            break;
        k = (size_t)((char *)m.BaseAddress + m.RegionSize - a);
        if (k > (size_t)(end - a))
            k = (size_t)(end - a);
        if (m.State == kNtMemCommit && !VirtualProtect(a, k, p, &old)) {
            errno = ENOMEM;
            return 0;
        }
        a += k;
    }
    return 1;
}

/* Gives the memory of pages of such a mapping back. With KEEP, a page that has
 * a commit gets a new one with its protection: a page of zeros. */
static void bcn_res_drop(char *a, size_t n, int keep)
{
    char *end = a + n;
    while (a < end) {
        struct NtMemoryBasicInformation m;
        size_t k;
        if (!VirtualQuery(a, &m, sizeof(m)))
            break;
        k = (size_t)((char *)m.BaseAddress + m.RegionSize - a);
        if (k > (size_t)(end - a))
            k = (size_t)(end - a);
        if (m.State == kNtMemCommit) {
            VirtualFree(a, k, kNtMemDecommit);
            if (keep)
                VirtualAlloc(a, k, kNtMemCommit, m.Protect);
        }
        a += k;
    }
}

/* mmap() with the flags of Linux: MAP_PRIVATE 2, MAP_FIXED 0x10 and
 * MAP_ANONYMOUS 0x20. */
static void *bcn_glibc_mmap(void *a, size_t n, int prot, int flags, int fd, long off)
{
    struct bcn_res *r;
    size_t page = 4096;
    if (!IsWindows() || (flags & 0x22) != 0x22 || !n || n > SIZE_MAX / 2)
        return beam_rs_mmap(a, n, prot, flags, fd, off);
    if (flags & 0x10) {
        int in, ok = 0;
        n = (n + page - 1) & ~(page - 1);
        pthread_mutex_lock(&bcn_res_mu);
        if ((in = bcn_res_find(a, n) != NULL)) {
            bcn_res_drop(a, n, 0);
            ok = !prot || bcn_res_mprotect(a, n, prot);
        }
        pthread_mutex_unlock(&bcn_res_mu);
        if (in)
            return ok ? a : MAP_FAILED;
        return beam_rs_mmap(a, n, prot, flags, fd, off);
    }
    /* The address A is only a hint. */
    if ((r = malloc(sizeof(*r)))) {
        r->size = r->live = (n + page - 1) & ~(page - 1);
        r->addr = VirtualAlloc(NULL, r->size, kNtMemReserve | (prot ? kNtMemCommit : 0),
                               bcn_res_prot(prot));
        if (r->addr) {
            pthread_mutex_lock(&bcn_res_mu);
            r->next = bcn_res_all;
            bcn_res_all = r;
            pthread_mutex_unlock(&bcn_res_mu);
            return r->addr;
        }
        free(r);
    }
    errno = ENOMEM;
    return MAP_FAILED;
}

/* munmap(): Windows releases a mapping only as one part. */
static int bcn_glibc_munmap(void *a, size_t n)
{
    struct bcn_res **p, *r = NULL;
    size_t size = (n + 4095) & ~(size_t)4095;
    int in = 0;
    if (IsWindows()) {
        pthread_mutex_lock(&bcn_res_mu);
        if ((p = bcn_res_find(a, size))) {
            in = 1;
            r = *p;
            r->live -= size < r->live ? size : r->live;
            if (r->live) {
                bcn_res_drop(a, size, 0);
                r = NULL;
            } else {
                *p = r->next;
            }
        }
        pthread_mutex_unlock(&bcn_res_mu);
        if (r) {
            VirtualFree(r->addr, 0, kNtMemRelease);
            free(r);
        }
        if (in)
            return 0;
    }
    return munmap(a, n);
}

/*
 * syscall() of a library. On Windows, membarrier() is here, for the code
 * that wasmtime writes on aarch64: FlushProcessWriteBuffers() interrupts
 * each processor that runs a thread of the process, as wasmtime itself
 * uses it on Windows. MEMBARRIER_CMD_* of Linux: QUERY 0, GLOBAL 1,
 * PRIVATE_EXPEDITED 8 and _SYNC_CORE 32, with their REGISTER commands 16
 * and 64. It is not in cosmo_rust.c: a NIF object of a part has that file,
 * and cannot use the names of Windows.
 */
#include <libc/nt/dll.h>

static long bcn_nt_membarrier(long cmd, long flags)
{
    static void(BCN_NT_ABI *_Atomic flush)(void);
    void(BCN_NT_ABI *f)(void) = flush;
    if (flags || cmd < 0 || (cmd & (cmd - 1)) || (cmd & ~0x79L)) {
        errno = EINVAL;
        return -1;
    }
    if (!f) {
        f = (void(BCN_NT_ABI *)(void))GetProcAddress(GetModuleHandle("kernel32.dll"),
                                                     "FlushProcessWriteBuffers");
        if (!f)
            return bcn_glibc_enosys();
        flush = f;
    }
    if (cmd == 0)
        return 0x79;
    if (cmd != 16 && cmd != 64)
        f();
    return 0;
}

static long bcn_glibc_syscall(long n, long a, long b, long c, long d, long e, long f)
{
    if (n == SYS_MEMBARRIER && IsWindows())
        return bcn_nt_membarrier(a, b);
    return beam_rs_syscall(n, a, b, c, d, e, f);
}

/* mremap() with MREMAP_MAYMOVE (1) of such a mapping: the new address, or
 * NULL when OLD is not one. */
static void *bcn_res_mremap(void *old, size_t oldsize, size_t size, int flags)
{
    struct NtMemoryBasicInformation m;
    void *p = MAP_FAILED;
    int in;
    if (!IsWindows())
        return NULL;
    pthread_mutex_lock(&bcn_res_mu);
    in = bcn_res_find(old, oldsize) != NULL;
    pthread_mutex_unlock(&bcn_res_mu);
    if (!in)
        return NULL;
    size = (size + 4095) & ~(size_t)4095;
    oldsize = (oldsize + 4095) & ~(size_t)4095;
    if (size <= oldsize) {
        if (size < oldsize)
            bcn_glibc_munmap((char *)old + size, oldsize - size);
        return old;
    }
    if ((flags & 1) && VirtualQuery(old, &m, sizeof(m)) &&
        (p = bcn_glibc_mmap(NULL, size, PROT_READ | PROT_WRITE, 0x22, -1, 0)) != MAP_FAILED) {
        memcpy(p, old, oldsize);
        if (m.Protect == kNtPageReadonly)
            bcn_glibc_mprotect(p, size, PROT_READ);
        bcn_glibc_munmap(old, oldsize);
        return p;
    }
    errno = ENOMEM;
    return MAP_FAILED;
}

/* mprotect(): on Linux, the kernel makes new code visible to the
 * processors, and wasmtime relies on it on aarch64. Another system does
 * not, so the shim does it. */
static int bcn_glibc_mprotect(void *a, size_t n, int prot)
{
    int r = 1;
    if (IsWindows()) {
        size_t size = (n + 4095) & ~(size_t)4095;
        pthread_mutex_lock(&bcn_res_mu);
        if (size && bcn_res_find(a, size))
            r = bcn_res_mprotect(a, size, prot) ? 0 : -1;
        pthread_mutex_unlock(&bcn_res_mu);
    }
    if (r > 0)
        r = mprotect(a, n, prot);
#if defined(__aarch64__)
    if (!r && (prot & PROT_EXEC) && (prot & PROT_READ) && !IsLinux())
        __builtin___clear_cache((char *)a, (char *)a + n);
#endif
    return r;
}

/* madvise(): the advice of Linux. MADV_DONTNEED of Linux gives pages of
 * zeros on the next read, and an allocator (jemalloc, mimalloc) can count
 * on it: on another system, the pages get zeros first. An advice that the
 * system does not have does nothing. */
int madvise(void *, uint64_t, int); /* <sys/mman.h> has it only with _GNU_SOURCE */

static int bcn_glibc_madvise(void *a, size_t n, int advice)
{
    switch (advice) {
    case 0: return madvise(a, n, MADV_NORMAL);
    case 1: return madvise(a, n, MADV_RANDOM);
    case 2: return madvise(a, n, MADV_SEQUENTIAL);
    case 3: return madvise(a, n, MADV_WILLNEED);
    case 4:
        if (IsWindows()) {
            int in;
            pthread_mutex_lock(&bcn_res_mu);
            if ((in = bcn_res_find(a, n) != NULL))
                bcn_res_drop(a, (n + 4095) & ~(size_t)4095, 1);
            pthread_mutex_unlock(&bcn_res_mu);
            if (in)
                return 0;
        }
        if (!IsLinux())
            memset(a, 0, n);
        return madvise(a, n, MADV_DONTNEED);
    default: return 0;
    }
}

/* getrlimit(), setrlimit() and getrusage(): the resources of Linux. */
static int bcn_glibc_rlimit(int r, int *h)
{
    static const unsigned *const host[] = {
        &RLIMIT_CPU,  &RLIMIT_FSIZE,   &RLIMIT_DATA, &RLIMIT_STACK,
        &RLIMIT_CORE, &RLIMIT_RSS,     &RLIMIT_NPROC, &RLIMIT_NOFILE,
        &RLIMIT_MEMLOCK, &RLIMIT_AS,
    };
    if (r < 0 || r >= (int)(sizeof(host) / sizeof(host[0]))) {
        errno = EINVAL;
        return 0;
    }
    *h = (int)*host[r];
    return 1;
}

static int bcn_glibc_getrlimit(int r, struct rlimit *l)
{
    int h;
    return bcn_glibc_rlimit(r, &h) ? getrlimit(h, l) : -1;
}

static int bcn_glibc_setrlimit(int r, const struct rlimit *l)
{
    int h;
    return bcn_glibc_rlimit(r, &h) ? setrlimit(h, l) : -1;
}

static int bcn_glibc_getrusage(int who, struct rusage *u)
{
    return getrusage(who == 1 ? RUSAGE_THREAD : who, u);
}

/* The flags of the messages of Linux (MSG_PEEK, MSG_DONTWAIT,
 * MSG_WAITALL, MSG_NOSIGNAL): the address of a message keeps its form. */
static int bcn_glibc_msg(int f)
{
    int h = 0;
    if (f & 0x1)
        h |= MSG_OOB;
    if (f & 0x2)
        h |= MSG_PEEK;
    if (f & 0x4)
        h |= MSG_DONTROUTE;
    if (f & 0x40)
        h |= MSG_DONTWAIT;
    if (f & 0x100)
        h |= MSG_WAITALL;
    if (f & 0x4000)
        h |= MSG_NOSIGNAL;
    return h;
}

static ssize_t bcn_glibc_send(int fd, const void *b, size_t n, int f)
{
    return send(fd, b, n, bcn_glibc_msg(f));
}

static ssize_t bcn_glibc_recv(int fd, void *b, size_t n, int f)
{
    return recv(fd, b, n, bcn_glibc_msg(f));
}

static ssize_t bcn_glibc_sendto(int fd, const void *b, size_t n, int f, const struct sockaddr *a,
                                socklen_t al)
{
    return sendto(fd, b, n, bcn_glibc_msg(f), a, al);
}

static ssize_t bcn_glibc_recvfrom(int fd, void *b, size_t n, int f, struct sockaddr *a,
                                  socklen_t *al)
{
    return recvfrom(fd, b, n, bcn_glibc_msg(f), a, al);
}

/* socketpair(): SOCK_STREAM 1, SOCK_DGRAM 2, SOCK_SEQPACKET 5,
 * SOCK_NONBLOCK 0x800 and SOCK_CLOEXEC 0x80000 of Linux. On Windows,
 * Cosmopolitan refuses SOCK_NONBLOCK here (the signal pipe of Tokio):
 * fcntl() sets O_NONBLOCK. */
static int bcn_glibc_socketpair(int d, int type, int p, int sv[2])
{
    int t, i, e;
    switch (type & 0xf) {
    case 1: t = SOCK_STREAM; break;
    case 2: t = SOCK_DGRAM; break;
    case 5: t = SOCK_SEQPACKET; break;
    default: errno = EINVAL; return -1;
    }
    if ((type & 0x800) && !IsWindows())
        t |= SOCK_NONBLOCK;
    if (type & 0x80000)
        t |= SOCK_CLOEXEC;
    if (socketpair(d, t, p, sv))
        return -1;
    for (i = 0; i < 2 && (type & 0x800) && IsWindows(); i++)
        if (fcntl(sv[i], F_SETFL, O_NONBLOCK) < 0) {
            e = errno;
            close(sv[0]);
            close(sv[1]);
            errno = e;
            return -1;
        }
    return 0;
}

/* __register_frame() of libgcc takes all the records of a section of
 * .eh_frame, and that of libunwind one FDE: a record with the identifier
 * 0 is a CIE, the start of a section. wasmtime gives the form of libgcc. */
extern void bcn_unw_add_section(const void *) __asm__("__unw_add_dynamic_eh_frame_section");
extern void bcn_unw_remove_section(const void *) __asm__("__unw_remove_dynamic_eh_frame_section");
extern void bcn_unw_register(const void *) __asm__("__register_frame");
extern void bcn_unw_deregister(const void *) __asm__("__deregister_frame");

static int bcn_glibc_is_cie(const void *p)
{
    uint32_t w[2];
    memcpy(w, p, sizeof(w));
    return w[0] && w[0] != 0xffffffffu && w[1] == 0;
}

static void bcn_glibc_register_frame(const void *p)
{
    if (p && bcn_glibc_is_cie(p))
        bcn_unw_add_section(p);
    else if (p)
        bcn_unw_register(p);
}

static void bcn_glibc_deregister_frame(const void *p)
{
    if (p && bcn_glibc_is_cie(p))
        bcn_unw_remove_section(p);
    else if (p)
        bcn_unw_deregister(p);
}

static int bcn_glibc_register_atfork(void (*prepare)(void), void (*parent)(void),
                                     void (*child)(void), void *dso)
{
    (void)dso;
    return linux_errno(pthread_atfork(prepare, parent, child));
}

static int bcn_glibc_res_init(void)
{
    return 0;
}

static const char *bcn_glibc_version(void)
{
    return "2.39";
}

static int bcn_glibc_sigrtmax(void)
{
    return 64;
}

static int bcn_glibc_sigrtmin(void)
{
    return 34;
}

/* The struct statfs of Linux (120 bytes): the start of the struct statfs
 * of Cosmopolitan, which has more fields after it. */
_Static_assert(offsetof(struct statfs, f_owner) == 120, "the struct statfs of Linux");

static int bcn_glibc_statfs(const char *path, void *out)
{
    struct statfs h;
    if (statfs(path, &h))
        return -1;
    memcpy(out, &h, 120);
    return 0;
}

static int bcn_glibc_fstatfs(int fd, void *out)
{
    struct statfs h;
    if (fstatfs(fd, &h))
        return -1;
    memcpy(out, &h, 120);
    return 0;
}

/* fallocate(): only the mode 0. Cosmopolitan has no posix_fallocate():
 * a file that is shorter than OFF + N gets that size, with no blocks
 * reserved. */
static int bcn_glibc_fallocate(int fd, int mode, int64_t off, int64_t n)
{
    struct stat st;
    if (mode) {
        errno = ENOTSUP;
        return -1;
    }
    if (off < 0 || n <= 0 || off > INT64_MAX - n) {
        errno = EINVAL;
        return -1;
    }
    if (fstat(fd, &st))
        return -1;
    return st.st_size < off + n ? ftruncate(fd, off + n) : 0;
}

int mkostemp(char *, unsigned); /* <libc/temp.h> has it only with _GNU_SOURCE */

static int bcn_glibc_mkostemp(char *tmpl, int flags)
{
    return mkostemp(tmpl, (unsigned)host_oflags(flags));
}

static int bcn_glibc_spawn_addopen(posix_spawn_file_actions_t *fa, int fd, const char *path,
                                   int flags, mode_t mode)
{
    return linux_errno(posix_spawn_file_actions_addopen(fa, fd, path, host_oflags(flags), mode));
}

/* The extended attributes: no file system has them (ENOTSUP). */
static int bcn_glibc_enotsup(void)
{
    errno = ENOTSUP;
    return -1;
}

/* The resolver of DNS records of glibc (res_nquery(), with the SRV and
 * MX records of glib): not available. */
static int bcn_glibc_res_fail(void)
{
    errno = ENOSYS;
    return -1;
}

static void bcn_glibc_res_nclose(void *state)
{
    (void)state;
}

static int bcn_glibc_servbyname_r(const char *name, const char *proto, void *buf, char *b,
                                  size_t n, void **result)
{
    (void)name, (void)proto, (void)buf, (void)b, (void)n;
    *result = NULL;
    return 2; /* ENOENT of Linux */
}

static int bcn_glibc_setattr_default_np(const void *attr)
{
    (void)attr;
    return 0;
}

static int bcn_glibc_isoc99_fscanf(FILE *f, const char *fmt, ...)
{
    va_list va;
    int r;
    va_start(va, fmt);
    r = vfscanf(f, fmt, va);
    va_end(va);
    return r;
}

/* The bits of a cpu_set_t of SIZE bytes. */
static int bcn_glibc_cpucount(size_t size, const unsigned char *set)
{
    int n = 0;
    size_t i;
    for (i = 0; i < size; i++)
        n += __builtin_popcount(set[i]);
    return n;
}

/* The numbers of a device of glibc. */
static unsigned bcn_glibc_major(uint64_t dev)
{
    return (unsigned)(((dev >> 32) & 0xfffff000) | ((dev >> 8) & 0xfff));
}

static unsigned bcn_glibc_minor(uint64_t dev)
{
    return (unsigned)(((dev >> 12) & 0xffffff00) | (dev & 0xff));
}

static uint64_t bcn_glibc_makedev(unsigned major, unsigned minor)
{
    return ((uint64_t)(major & 0xfff) << 8) | ((uint64_t)(major & 0xfffff000) << 32) |
           (minor & 0xff) | ((uint64_t)(minor & 0xffffff00) << 12);
}

/* __cmsg_nxthdr() (CMSG_NXTHDR) with the struct msghdr and the struct
 * cmsghdr of Linux. */
struct bcn_glibc_msghdr {
    void *name;
    uint32_t namelen;
    void *iov;
    size_t iovlen;
    unsigned char *control;
    size_t controllen;
    int flags;
};
struct bcn_glibc_cmsghdr {
    size_t len;
    int level, type;
};
#define BCN_CMSG_ALIGN(n) (((n) + sizeof(size_t) - 1) & ~(sizeof(size_t) - 1))

static struct bcn_glibc_cmsghdr *bcn_glibc_cmsg_nxthdr(struct bcn_glibc_msghdr *m,
                                                       struct bcn_glibc_cmsghdr *c)
{
    unsigned char *end = m->control + m->controllen;
    if (c->len < sizeof(*c))
        return NULL;
    c = (struct bcn_glibc_cmsghdr *)((unsigned char *)c + BCN_CMSG_ALIGN(c->len));
    if ((unsigned char *)(c + 1) > end ||
        (unsigned char *)c + BCN_CMSG_ALIGN(c->len) > end)
        return NULL;
    return c;
}

/* initstate_r() and random_r() of glibc, with its struct random_data and
 * its generators (TYPE_0 to TYPE_4), so a seed gives the numbers of
 * glibc. */
struct bcn_glibc_random {
    int32_t *fptr, *rptr, *state;
    int type, deg, sep;
    int32_t *end;
};

static int bcn_glibc_random_r(struct bcn_glibc_random *b, int32_t *out)
{
    int32_t *state;
    if (!b || !out) {
        errno = EINVAL;
        return -1;
    }
    state = b->state;
    if (b->type == 0) {
        int32_t v = (int32_t)(((uint32_t)state[0] * 1103515245u + 12345u) & 0x7fffffff);
        state[0] = v;
        *out = v;
    } else {
        int32_t *f = b->fptr, *r = b->rptr;
        uint32_t v = (uint32_t)(*f += (int32_t)(uint32_t)*r);
        *out = (int32_t)(v >> 1);
        if (++f >= b->end) {
            f = state;
            ++r;
        } else if (++r >= b->end) {
            r = state;
        }
        b->fptr = f;
        b->rptr = r;
    }
    return 0;
}

static int bcn_glibc_srandom_r(unsigned seed, struct bcn_glibc_random *b)
{
    int32_t *state = b->state, word, discard;
    int i, k;
    if (!seed)
        seed = 1;
    state[0] = (int32_t)seed;
    if (b->type == 0)
        return 0;
    word = (int32_t)seed;
    for (i = 1; i < b->deg; i++) {
        int32_t hi = word / 127773, lo = word % 127773;
        word = 16807 * lo - 2836 * hi;
        if (word < 0)
            word += 2147483647;
        state[i] = word;
    }
    b->fptr = &state[b->sep];
    b->rptr = &state[0];
    for (k = b->deg * 10; k > 0; k--)
        bcn_glibc_random_r(b, &discard);
    return 0;
}

static int bcn_glibc_initstate_r(unsigned seed, char *arg, size_t n, struct bcn_glibc_random *b)
{
    static const int deg[] = { 0, 7, 15, 31, 63 }, sep[] = { 0, 3, 1, 3, 1 };
    int type;
    int32_t *state;
    if (!b || n < 8) {
        errno = EINVAL;
        return -1;
    }
    type = n < 32 ? 0 : n < 64 ? 1 : n < 128 ? 2 : n < 256 ? 3 : 4;
    state = &((int32_t *)(void *)arg)[1];
    b->type = type;
    b->deg = deg[type];
    b->sep = sep[type];
    b->state = state;
    b->end = &state[b->deg];
    bcn_glibc_srandom_r(seed, b);
    state[-1] = type ? (int32_t)((b->rptr - state) * 5 + type) : 0;
    return 0;
}

/* dladdr(): the path of the library of the address (bcn_so_dladdr()),
 * with no name of a symbol. 0 for another address, the failure of glibc:
 * the callers (backtraces) go on without a name. ex_pdfium finds its
 * folder, and its libpdfium.so, with it. */
static int bcn_glibc_dladdr(const void *addr, void *info)
{
    return bcn_so_dladdr(addr, (struct bcn_dl_info *)info);
}

/* lutimes(): utimensat() of the link, with the struct timeval of Linux. */
static int bcn_glibc_lutimes(const char *path, const struct timeval tv[2])
{
    struct timespec ts[2];
    int i;
    if (!tv)
        return utimensat(AT_FDCWD, path, NULL, AT_SYMLINK_NOFOLLOW);
    for (i = 0; i < 2; i++) {
        ts[i].tv_sec = tv[i].tv_sec;
        ts[i].tv_nsec = tv[i].tv_usec * 1000;
    }
    return utimensat(AT_FDCWD, path, ts, AT_SYMLINK_NOFOLLOW);
}

/* llround() and llroundl(): Cosmopolitan does not have them. */
static long long bcn_glibc_llround(double x)
{
    return (long long)round(x);
}

static long long bcn_glibc_llroundl(long double x)
{
    return (long long)roundl(x);
}

/* msync(): MS_ASYNC 1, MS_INVALIDATE 2 and MS_SYNC 4 of Linux. */
static int bcn_glibc_msync(void *a, size_t n, int flags)
{
    int h = 0;
    if (flags & ~7) {
        errno = EINVAL;
        return -1;
    }
    if (flags & 1)
        h |= MS_ASYNC;
    if (flags & 2)
        h |= MS_INVALIDATE;
    if (flags & 4)
        h |= MS_SYNC;
    return msync(a, n, h);
}

static int bcn_glibc_setaffinity_np(pthread_t t, size_t n, const cpu_set_t *set)
{
    return linux_errno(pthread_setaffinity_np(t, n, set));
}

/* backtrace(): no frames. The unwinder of the program does not know the
 * frames of a library. */
static int bcn_glibc_backtrace(void **frames, int n)
{
    (void)frames, (void)n;
    return 0;
}

static char **bcn_glibc_backtrace_symbols(void *const *frames, int n)
{
    (void)frames;
    return calloc(n > 0 ? (size_t)n : 1, sizeof(char *));
}

/* The semaphores of POSIX. The sem_t of glibc has 32 bytes, and the sem_t
 * of Cosmopolitan has 256: the sem_t of the library holds a mark and the
 * address of a sem_t of Cosmopolitan. A semaphore that processes share
 * (pshared) is not available. */
struct bcn_glibc_sem {
    uint64_t mark;
    sem_t *sem;
};
#define BCN_GLIBC_SEM_MARK 0x42434e53454d0001ull

static sem_t *bcn_glibc_sem(void *g)
{
    struct bcn_glibc_sem *s = g;
    if (!s || s->mark != BCN_GLIBC_SEM_MARK || !s->sem) {
        errno = EINVAL;
        return NULL;
    }
    return s->sem;
}

static int bcn_glibc_sem_init(void *g, int pshared, unsigned value)
{
    struct bcn_glibc_sem *s = g;
    sem_t *h;
    if (pshared) {
        errno = ENOSYS;
        return -1;
    }
    if (!(h = malloc(sizeof(*h))))
        return -1;
    if (sem_init(h, 0, value)) {
        free(h);
        return -1;
    }
    s->mark = BCN_GLIBC_SEM_MARK;
    s->sem = h;
    return 0;
}

static int bcn_glibc_sem_destroy(void *g)
{
    struct bcn_glibc_sem *s = g;
    sem_t *h = bcn_glibc_sem(g);
    if (!h || sem_destroy(h))
        return -1;
    free(h);
    s->mark = 0;
    s->sem = NULL;
    return 0;
}

static int bcn_glibc_sem_post(void *g)
{
    sem_t *h = bcn_glibc_sem(g);
    return h ? sem_post(h) : -1;
}

static int bcn_glibc_sem_wait(void *g)
{
    sem_t *h = bcn_glibc_sem(g);
    return h ? sem_wait(h) : -1;
}

static int bcn_glibc_sem_trywait(void *g)
{
    sem_t *h = bcn_glibc_sem(g);
    return h ? sem_trywait(h) : -1;
}

static int bcn_glibc_sem_timedwait(void *g, const struct timespec *t)
{
    sem_t *h = bcn_glibc_sem(g);
    return h ? sem_timedwait(h, t) : -1;
}

static int bcn_glibc_sem_getvalue(void *g, int *v)
{
    sem_t *h = bcn_glibc_sem(g);
    return h ? sem_getvalue(h, v) : -1;
}

/* nl_langinfo(): the items of glibc, in the C locale. */
static char *bcn_glibc_nl_langinfo(int item)
{
    return bcn_glibc_nl_langinfo_l(item, NULL);
}

/* The names, by the name in the library. */
static const struct {
    const char *name;
    void *addr;
} bcn_so_glibc[] = {
    { "__cmsg_nxthdr", (void *)bcn_glibc_cmsg_nxthdr },
    { "__ctype_get_mb_cur_max", (void *)bcn_glibc_mb_cur_max },
    { "__deregister_frame", (void *)bcn_glibc_deregister_frame },
    { "__dn_expand", (void *)bcn_glibc_res_fail },
    { "__duplocale", (void *)bcn_glibc_duplocale },
    { "__explicit_bzero_chk", (void *)bcn_glibc_explicit_bzero_chk },
    { "__freelocale", (void *)bcn_glibc_freelocale },
    { "__getauxval", (void *)beam_rs_getauxval },
    { "__isoc99_fscanf", (void *)bcn_glibc_isoc99_fscanf },
    { "__iswctype_l", (void *)bcn_glibc_iswctype_l },
    { "__libc_current_sigrtmax", (void *)bcn_glibc_sigrtmax },
    { "__libc_current_sigrtmin", (void *)bcn_glibc_sigrtmin },
    { "__libc_single_threaded", (void *)&bcn_glibc_single_threaded },
    { "__mbrlen", (void *)mbrlen },
    { "__mbsnrtowcs_chk", (void *)bcn_glibc_mbsnrtowcs_chk },
    { "__mbsrtowcs_chk", (void *)bcn_glibc_mbsrtowcs_chk },
    { "__newlocale", (void *)bcn_glibc_newlocale },
    { "__nl_langinfo_l", (void *)bcn_glibc_nl_langinfo_l },
    { "__openat_2", (void *)bcn_glibc_openat_2 },
    { "__read_chk", (void *)bcn_glibc_read_chk },
    { "__realpath_chk", (void *)bcn_glibc_realpath_chk },
    { "__register_atfork", (void *)bcn_glibc_register_atfork },
    { "__register_frame", (void *)bcn_glibc_register_frame },
    { "__res_init", (void *)bcn_glibc_res_init },
    { "__res_nclose", (void *)bcn_glibc_res_nclose },
    { "__res_ninit", (void *)bcn_glibc_res_fail },
    { "__res_nquery", (void *)bcn_glibc_res_fail },
    { "__sched_cpucount", (void *)bcn_glibc_cpucount },
    { "__strcoll_l", (void *)bcn_glibc_strcoll_l },
    { "__strftime_l", (void *)bcn_glibc_strftime_l },
    { "__strtod_l", (void *)bcn_glibc_strtod_l },
    { "__strtof_l", (void *)bcn_glibc_strtof_l },
    { "__strxfrm_l", (void *)bcn_glibc_strxfrm_l },
    { "__towlower_l", (void *)bcn_glibc_towlower_l },
    { "__towupper_l", (void *)bcn_glibc_towupper_l },
    { "__uselocale", (void *)bcn_glibc_uselocale },
    { "__wcscoll_l", (void *)bcn_glibc_wcscoll_l },
    { "__wcsftime_l", (void *)bcn_glibc_wcsftime_l },
    { "__wcsxfrm_l", (void *)bcn_glibc_wcsxfrm_l },
    { "__wctype_l", (void *)bcn_glibc_wctype_l },
    { "__wmemcpy_chk", (void *)bcn_glibc_wmemcpy_chk },
    { "__wmemset_chk", (void *)bcn_glibc_wmemset_chk },
    { "__xpg_basename", (void *)basename },
    { "arc4random", (void *)bcn_glibc_arc4random },
    { "backtrace", (void *)bcn_glibc_backtrace },
    { "backtrace_symbols", (void *)bcn_glibc_backtrace_symbols },
    { "bind_textdomain_codeset", (void *)bcn_glibc_bind_codeset },
    { "bindtextdomain", (void *)bcn_glibc_bindtextdomain },
    { "creat64", (void *)creat },
    { "dcgettext", (void *)bcn_glibc_dcgettext },
    { "dcngettext", (void *)bcn_glibc_dcngettext },
    { "dgettext", (void *)bcn_glibc_dgettext },
    { "dladdr", (void *)bcn_glibc_dladdr },
    { "duplocale", (void *)bcn_glibc_duplocale },
    { "epoll_create", (void *)bcn_glibc_epoll_create },
    { "epoll_create1", (void *)bcn_glibc_epoll_create1 },
    { "epoll_ctl", (void *)bcn_glibc_epoll_ctl },
    { "epoll_pwait", (void *)bcn_glibc_epoll_pwait },
    { "epoll_wait", (void *)bcn_glibc_epoll_wait },
    { "eventfd", (void *)bcn_glibc_eventfd },
    { "fallocate", (void *)bcn_glibc_fallocate },
    { "fallocate64", (void *)bcn_glibc_fallocate },
    { "fchmodat", (void *)bcn_glibc_fchmodat },
    { "fgetxattr", (void *)bcn_glibc_enotsup },
    { "flistxattr", (void *)bcn_glibc_enotsup },
    { "flock", (void *)bcn_glibc_flock },
    { "fopen64", (void *)fopen },
    { "freelocale", (void *)bcn_glibc_freelocale },
    { "freopen64", (void *)freopen },
    { "fseeko64", (void *)fseeko },
    { "fstatfs", (void *)bcn_glibc_fstatfs },
    { "fstatfs64", (void *)bcn_glibc_fstatfs },
    { "ftello64", (void *)ftello },
    { "futimens", (void *)bcn_glibc_futimens },
    { "get_nprocs", (void *)bcn_glibc_get_nprocs },
    { "get_nprocs_conf", (void *)bcn_glibc_get_nprocs },
    { "getrlimit", (void *)bcn_glibc_getrlimit },
    { "getrlimit64", (void *)bcn_glibc_getrlimit },
    { "getrusage", (void *)bcn_glibc_getrusage },
    { "getservbyname_r", (void *)bcn_glibc_servbyname_r },
    { "gettext", (void *)bcn_glibc_gettext },
    { "getxattr", (void *)bcn_glibc_enotsup },
    { "gnu_dev_major", (void *)bcn_glibc_major },
    { "gnu_dev_makedev", (void *)bcn_glibc_makedev },
    { "gnu_dev_minor", (void *)bcn_glibc_minor },
    { "gnu_get_libc_version", (void *)bcn_glibc_version },
    { "initstate_r", (void *)bcn_glibc_initstate_r },
    { "inotify_add_watch", (void *)bcn_glibc_enosys },
    { "inotify_init", (void *)bcn_glibc_enosys },
    { "inotify_init1", (void *)bcn_glibc_enosys },
    { "inotify_rm_watch", (void *)bcn_glibc_enosys },
    { "lgetxattr", (void *)bcn_glibc_enotsup },
    { "linkat", (void *)bcn_glibc_linkat },
    { "listxattr", (void *)bcn_glibc_enotsup },
    { "llistxattr", (void *)bcn_glibc_enotsup },
    { "llround", (void *)bcn_glibc_llround },
    { "llroundl", (void *)bcn_glibc_llroundl },
    { "lutimes", (void *)bcn_glibc_lutimes },
    { "madvise", (void *)bcn_glibc_madvise },
    { "mprotect", (void *)bcn_glibc_mprotect },
    { "munmap", (void *)bcn_glibc_munmap },
    { "mkdirat", (void *)bcn_glibc_mkdirat },
    { "access", (void *)bcn_glibc_access },
    { "faccessat", (void *)bcn_glibc_faccessat },
    { "eaccess", (void *)bcn_glibc_eaccess },
    { "euidaccess", (void *)bcn_glibc_eaccess },
    { "mkfifo", (void *)bcn_glibc_enosys },
    { "mkostemp", (void *)bcn_glibc_mkostemp },
    { "mkostemp64", (void *)bcn_glibc_mkostemp },
    { "mkstemp64", (void *)mkstemp },
    { "msync", (void *)bcn_glibc_msync },
    { "newlocale", (void *)bcn_glibc_newlocale },
    { "nftw64", (void *)bcn_so_nftw },
    { "nl_langinfo", (void *)bcn_glibc_nl_langinfo },
    { "nl_langinfo_l", (void *)bcn_glibc_nl_langinfo_l },
    { "posix_spawn_file_actions_addopen", (void *)bcn_glibc_spawn_addopen },
    { "pthread_cond_clockwait", (void *)bcn_glibc_cond_clockwait },
    { "pthread_cond_timedwait", (void *)bcn_glibc_cond_timedwait },
    { "pthread_condattr_getclock", (void *)bcn_glibc_condattr_getclock },
    { "pthread_condattr_setclock", (void *)bcn_glibc_condattr_setclock },
    { "pthread_mutex_clocklock", (void *)bcn_glibc_mutex_clocklock },
    { "pthread_mutex_timedlock", (void *)bcn_glibc_mutex_timedlock },
    { "pthread_mutex_trylock", (void *)bcn_glibc_mutex_trylock },
    { "pthread_rwlock_clockrdlock", (void *)bcn_glibc_rwlock_clockrdlock },
    { "pthread_rwlock_clockwrlock", (void *)bcn_glibc_rwlock_clockwrlock },
    { "pthread_rwlock_timedrdlock", (void *)bcn_glibc_rwlock_timedrdlock },
    { "pthread_rwlock_timedwrlock", (void *)bcn_glibc_rwlock_timedwrlock },
    { "pthread_rwlock_tryrdlock", (void *)bcn_glibc_rwlock_tryrdlock },
    { "pthread_rwlock_trywrlock", (void *)bcn_glibc_rwlock_trywrlock },
    { "pthread_setaffinity_np", (void *)bcn_glibc_setaffinity_np },
    { "pthread_setattr_default_np", (void *)bcn_glibc_setattr_default_np },
    { "random_r", (void *)bcn_glibc_random_r },
    { "readdir64", (void *)readdir },
    { "recv", (void *)bcn_glibc_recv },
    { "recvfrom", (void *)bcn_glibc_recvfrom },
    { "recvmmsg", (void *)bcn_glibc_enosys },
    { "removexattr", (void *)bcn_glibc_enotsup },
    { "renameat", (void *)bcn_glibc_renameat },
    { "sem_destroy", (void *)bcn_glibc_sem_destroy },
    { "sem_getvalue", (void *)bcn_glibc_sem_getvalue },
    { "sem_init", (void *)bcn_glibc_sem_init },
    { "sem_post", (void *)bcn_glibc_sem_post },
    { "sem_timedwait", (void *)bcn_glibc_sem_timedwait },
    { "sem_trywait", (void *)bcn_glibc_sem_trywait },
    { "sem_wait", (void *)bcn_glibc_sem_wait },
    { "send", (void *)bcn_glibc_send },
    { "sendfile64", (void *)sendfile },
    { "sendmmsg", (void *)bcn_glibc_enosys },
    { "sendto", (void *)bcn_glibc_sendto },
    { "setrlimit", (void *)bcn_glibc_setrlimit },
    { "setrlimit64", (void *)bcn_glibc_setrlimit },
    { "setxattr", (void *)bcn_glibc_enotsup },
    { "socketpair", (void *)bcn_glibc_socketpair },
    { "srandom_r", (void *)bcn_glibc_srandom_r },
    { "statfs", (void *)bcn_glibc_statfs },
    { "statfs64", (void *)bcn_glibc_statfs },
    { "statvfs", (void *)bcn_glibc_statvfs },
    { "statvfs64", (void *)bcn_glibc_statvfs },
    { "textdomain", (void *)bcn_glibc_textdomain },
    { "unlinkat", (void *)bcn_glibc_unlinkat },
    { "uselocale", (void *)bcn_glibc_uselocale },
    { "waitid", (void *)bcn_glibc_enosys },
#if defined(__aarch64__)
    { "__strtold_l", (void *)bcn_glibc_strtold_l },
    { "strtold", (void *)bcn_glibc_strtold },
    { "strtold_l", (void *)bcn_glibc_strtold_l },
#endif
#if defined(__x86_64__)
    { "__eqtf2", (void *)bcn_q_eqtf2 },
    { "__getf2", (void *)bcn_q_getf2 },
    { "__gttf2", (void *)bcn_q_getf2 },
    { "__letf2", (void *)bcn_q_letf2 },
    { "__lttf2", (void *)bcn_q_letf2 },
    { "__netf2", (void *)bcn_q_eqtf2 },
    { "__unordtf2", (void *)bcn_q_unordtf2 },
    { "strfromf128", (void *)bcn_q_strfromf128 },
    { "strtof128", (void *)bcn_q_strtof128 },
#endif
};
