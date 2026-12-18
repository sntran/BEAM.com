/*
 * BEAM.com: precompiled NIF libraries of Linux (docs/NIFS.md,
 * "Precompiled NIF libraries of Linux"). beam_com_nif.c includes this
 * file, so it shares the static TLS area, the unwind tables, and the
 * table of the globals of a module.
 *
 * A package on Hex often has its NIF as a shared object of Linux for each
 * CPU (rustler_precompiled, elixir_make): ELF, ET_DYN, for musl or glibc.
 * The code is position-independent: it reaches the program only through
 * its GOT, so it can go at any address. bcn_load_so() loads such a
 * library as a dynamic linker does:
 *
 *   - The segments (PT_LOAD) go into one mapping, at an address that the
 *     system chooses. After the relocations, each page gets the protection
 *     of its segments, and PT_GNU_RELRO becomes read-only.
 *   - Each symbol that the library does not define comes from the shims
 *     below, else from the table of the program (beam_com_nif_syms.c). The
 *     shims translate the numbers and the structures of Linux for
 *     Cosmopolitan: errno, the clocks, the flags of open() and mmap(),
 *     struct stat, pthread_attr_t, the futex, poll() and sigaltstack().
 *     The shims of the Rust objects of the store do the same
 *     (c_src/rust/cosmo_rust.c), and this file includes them. A weak
 *     symbol that is missing is 0.
 *   - The thread-local data (PT_TLS) gets a part of the static TLS area,
 *     as the data of an object does. The library reaches it with
 *     __tls_get_addr (the general dynamic model): R_X86_64_DTPMOD64 gives
 *     the offset of the module in the area. The initial exec model is
 *     not supported.
 *   - The unwind table (PT_GNU_EH_FRAME) goes to libunwind, so a panic of
 *     Rust can unwind to the guard of Rustler. DT_INIT and DT_INIT_ARRAY
 *     run, with the arguments that glibc gives them.
 *   - A library can need only the C library, libm, libpthread, libdl,
 *     librt and the unwinder (libgcc_s). The table of the program has
 *     their functions.
 *
 * On aarch64, Linux only: the code of aarch64 for Linux uses x18, which
 * macOS and Windows reserve. The code also uses x28, where Cosmopolitan
 * keeps its thread pointer. So each call of the library into the program
 * goes through a stub and bcn_so_tramp, which give x28 the thread
 * pointer of the program and put back the x28 of the library. The
 * thread pointer comes from its copy (C73 of docs/UPSTREAM.md): tpidr_el0
 * on Linux. A call of the program into the library needs nothing: x28
 * is a register that a call keeps. The library reaches its thread-local
 * data with TLS descriptors (bcn_tlsdesc) and tpidr_el0.
 */

#if defined(__x86_64__) || defined(__aarch64__)

#define BCN_ET_DYN 3
#define BCN_PT_LOAD 1
#define BCN_PT_DYNAMIC 2
#define BCN_PT_TLS 7
#define BCN_PT_GNU_EH_FRAME 0x6474e550u
#define BCN_PT_GNU_RELRO 0x6474e552u
#define BCN_PF_X 1
#define BCN_PF_W 2
#define BCN_PF_R 4
#define BCN_SHT_DYNSYM 11

#define BCN_DT_NULL 0
#define BCN_DT_NEEDED 1
#define BCN_DT_PLTRELSZ 2
#define BCN_DT_HASH 4
#define BCN_DT_STRTAB 5
#define BCN_DT_SYMTAB 6
#define BCN_DT_RELA 7
#define BCN_DT_RELASZ 8
#define BCN_DT_STRSZ 10
#define BCN_DT_INIT 12
#define BCN_DT_REL 17
#define BCN_DT_PLTREL 20
#define BCN_DT_TEXTREL 22
#define BCN_DT_JMPREL 23
#define BCN_DT_INIT_ARRAY 25
#define BCN_DT_INIT_ARRAYSZ 27
#define BCN_DT_FLAGS 30
#define BCN_DT_GNU_HASH 0x6ffffef5
#define BCN_DF_TEXTREL 4

#define R_X86_64_GLOB_DAT 6
#define R_X86_64_JUMP_SLOT 7
#define R_X86_64_RELATIVE 8
#define R_X86_64_IRELATIVE 37

#define R_AARCH64_GLOB_DAT 1025
#define R_AARCH64_JUMP_SLOT 1026
#define R_AARCH64_RELATIVE 1027
#define R_AARCH64_TLS_DTPMOD64 1028
#define R_AARCH64_TLS_DTPREL64 1029
#define R_AARCH64_TLS_TPREL64 1030
#define R_AARCH64_TLSDESC 1031

#define BCN_STT_OBJECT 1

#define BCN_STT_FUNC 2
#define BCN_STT_GNU_IFUNC 10

typedef struct {
    uint32_t p_type, p_flags;
    uint64_t p_offset, p_vaddr, p_paddr, p_filesz, p_memsz, p_align;
} bcn_phdr;

typedef struct {
    int64_t d_tag;
    uint64_t d_val;
} bcn_dyn;

#include <ctype.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <sys/random.h>
#include <sys/time.h>

extern char **environ;

/* strlcpy() and strlcat() of Cosmopolitan, which its headers declare
 * only for some feature macros. */
size_t bcn_strlcpy(char *, const char *, size_t) __asm__("strlcpy");
size_t bcn_strlcat(char *, const char *, size_t) __asm__("strlcat");
#ifndef MREMAP_MAYMOVE
#define MREMAP_MAYMOVE 1
#endif

/* The shims of Rust for musl: beam_rs_*. The store builds this file with
 * other warnings than ERTS. */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmissing-prototypes"
#pragma GCC diagnostic ignored "-Wdeclaration-after-statement"
#include "../rust/cosmo_rust.c"
#pragma GCC diagnostic pop

/* The lookup of the load that runs: dlsym() of the library uses it. */
static bcn_lookup_fn bcn_so_lookup;
static char bcn_so_self; /* the handle of dlopen(NULL) */

/* dlopen(NULL) and dlsym() for the functions enif_* (the NIFs of
 * Rustler find them with dlsym()). RTLD_DEFAULT is 0 in musl and glibc. */
static void *bcn_so_dlopen(const char *path, int flags)
{
    (void)flags;
    return path ? NULL : &bcn_so_self;
}

#if defined(__aarch64__)
static void *so_dlstub(void *target);
#endif

static void *bcn_so_dlsym(void *h, const char *name)
{
    if ((h && h != &bcn_so_self) || !name || strncmp(name, "enif_", 5) || !bcn_so_lookup)
        return NULL;
#if defined(__aarch64__)
    return so_dlstub(bcn_so_lookup(name));
#else
    return bcn_so_lookup(name);
#endif
}

static char *bcn_so_dlerror(void)
{
    return NULL;
}

static int bcn_so_dlclose(void *h)
{
    return h == &bcn_so_self ? 0 : -1;
}

/* statx() of glibc: ENOSYS, so std of Rust takes stat64(). */
static int bcn_so_statx(int dir, const char *path, int flags, unsigned mask, void *buf)
{
    (void)dir, (void)path, (void)flags, (void)mask, (void)buf;
    set_linux_errno(38);
    return -1;
}

/* poll(): the events of Linux. Cosmopolitan has other values on
 * Windows. */
static const struct {
    short linux;
    const int16_t *host;
} bcn_so_pollbits[] = {
    { 0x001, &POLLIN },     { 0x002, &POLLPRI },    { 0x004, &POLLOUT }, { 0x008, &POLLERR },
    { 0x010, &POLLHUP },    { 0x020, &POLLNVAL },   { 0x040, &POLLRDNORM },
    { 0x100, &POLLWRNORM },
};

static short bcn_so_poll_host(short linux)
{
    short h = 0;
    size_t i;
    for (i = 0; i < sizeof(bcn_so_pollbits) / sizeof(bcn_so_pollbits[0]); i++)
        if (linux & bcn_so_pollbits[i].linux)
            h |= *bcn_so_pollbits[i].host;
    return h;
}

static short bcn_so_poll_linux(short host)
{
    short l = 0;
    size_t i;
    for (i = 0; i < sizeof(bcn_so_pollbits) / sizeof(bcn_so_pollbits[0]); i++)
        if (host & *bcn_so_pollbits[i].host)
            l |= bcn_so_pollbits[i].linux;
    return l;
}

static int bcn_so_poll(struct pollfd *fds, nfds_t n, int timeout)
{
    short *saved = malloc((n ? n : 1) * sizeof(*saved));
    nfds_t i;
    int r;
    if (!saved) {
        set_linux_errno(12);
        return -1;
    }
    for (i = 0; i < n; i++) {
        saved[i] = fds[i].events;
        fds[i].events = bcn_so_poll_host(fds[i].events);
    }
    r = poll(fds, n, timeout);
    if (r < 0)
        set_linux_errno(linux_errno(errno));
    for (i = 0; i < n; i++) {
        fds[i].events = saved[i];
        fds[i].revents = r < 0 ? 0 : bcn_so_poll_linux(fds[i].revents);
    }
    free(saved);
    return r;
}

/* sigaltstack(): the flags of Linux (SS_ONSTACK 1, SS_DISABLE 2). */
struct bcn_linux_stack {
    void *ss_sp;
    int ss_flags;
    size_t ss_size;
};

static int bcn_so_sigaltstack(const struct bcn_linux_stack *ss, struct bcn_linux_stack *old)
{
    stack_t h, ho;
    if (ss) {
        memset(&h, 0, sizeof(h));
        h.ss_sp = ss->ss_sp;
        h.ss_size = ss->ss_size;
        h.ss_flags = ((ss->ss_flags & 1) ? SS_ONSTACK : 0) | ((ss->ss_flags & 2) ? SS_DISABLE : 0);
    }
    if (sigaltstack(ss ? &h : NULL, old ? &ho : NULL)) {
        set_linux_errno(linux_errno(errno));
        return -1;
    }
    if (old) {
        old->ss_sp = ho.ss_sp;
        old->ss_size = ho.ss_size;
        old->ss_flags = ((ho.ss_flags & SS_ONSTACK) ? 1 : 0) | ((ho.ss_flags & SS_DISABLE) ? 2 : 0);
    }
    return 0;
}

/* The stat functions of glibc before 2.33, with a version first. The
 * structures are those of the stat shims of musl: glibc has the same
 * struct stat as musl on x86_64 and on aarch64. */
static int bcn_so_xstat(int ver, const char *path, struct musl_stat *m)
{
    (void)ver;
    return beam_rs_stat(path, m);
}

static int bcn_so_lxstat(int ver, const char *path, struct musl_stat *m)
{
    (void)ver;
    return beam_rs_lstat(path, m);
}

static int bcn_so_fxstat(int ver, int fd, struct musl_stat *m)
{
    (void)ver;
    return beam_rs_fstat(fd, m);
}

static int bcn_so_fxstatat(int ver, int dir, const char *path, struct musl_stat *m, int flags)
{
    (void)ver;
    return beam_rs_fstatat(dir, path, m, flags);
}

/* __cxa_finalize(): the library stays until the end of the program. */
static void bcn_so_cxa_finalize(void *dso)
{
    (void)dso;
}

/*
 * The checks of _FORTIFY_SOURCE, of glibc and of macOS. The last size is
 * the size of the buffer. A buffer that is too small stops the program,
 * as in glibc. beam_com_nif_macho.c uses them too.
 */
static void bcn_chk_fail(void)
{
    static const char msg[] = "beam.com: a NIF library: buffer overflow detected\n";
    if (write(2, msg, sizeof(msg) - 1) < 0)
        abort();
    abort();
}

static void *bcn_memcpy_chk(void *d, const void *s, size_t n, size_t dn)
{
    if (n > dn)
        bcn_chk_fail();
    return memcpy(d, s, n);
}

static void *bcn_memmove_chk(void *d, const void *s, size_t n, size_t dn)
{
    if (n > dn)
        bcn_chk_fail();
    return memmove(d, s, n);
}

static void *bcn_memset_chk(void *d, int c, size_t n, size_t dn)
{
    if (n > dn)
        bcn_chk_fail();
    return memset(d, c, n);
}

static char *bcn_strcpy_chk(char *d, const char *s, size_t dn)
{
    size_t n = strlen(s) + 1;
    if (n > dn)
        bcn_chk_fail();
    return memcpy(d, s, n);
}

static char *bcn_stpcpy_chk(char *d, const char *s, size_t dn)
{
    size_t n = strlen(s);
    if (n + 1 > dn)
        bcn_chk_fail();
    memcpy(d, s, n + 1);
    return d + n;
}

static char *bcn_strcat_chk(char *d, const char *s, size_t dn)
{
    size_t a = strlen(d), b = strlen(s);
    if (a + b + 1 > dn)
        bcn_chk_fail();
    memcpy(d + a, s, b + 1);
    return d;
}

static char *bcn_strncpy_chk(char *d, const char *s, size_t n, size_t dn)
{
    if (n > dn)
        bcn_chk_fail();
    return strncpy(d, s, n);
}

static char *bcn_strncat_chk(char *d, const char *s, size_t n, size_t dn)
{
    size_t a = strlen(d), b = strnlen(s, n);
    if (a + b + 1 > dn)
        bcn_chk_fail();
    return strncat(d, s, n);
}

static size_t bcn_strlcpy_chk(char *d, const char *s, size_t n, size_t dn)
{
    if (n > dn)
        bcn_chk_fail();
    return bcn_strlcpy(d, s, n);
}

static size_t bcn_strlcat_chk(char *d, const char *s, size_t n, size_t dn)
{
    if (n > dn)
        bcn_chk_fail();
    return bcn_strlcat(d, s, n);
}

/* The printf functions of _FORTIFY_SOURCE: the flag is not used. */
static int bcn_vsnprintf_chk(char *b, size_t n, int flag, size_t dn, const char *f, va_list ap)
{
    (void)flag;
    if (n > dn)
        bcn_chk_fail();
    return vsnprintf(b, n, f, ap);
}

static int bcn_snprintf_chk(char *b, size_t n, int flag, size_t dn, const char *f, ...)
{
    va_list ap;
    int r;
    va_start(ap, f);
    r = bcn_vsnprintf_chk(b, n, flag, dn, f, ap);
    va_end(ap);
    return r;
}

static int bcn_vsprintf_chk(char *b, int flag, size_t dn, const char *f, va_list ap)
{
    int r;
    (void)flag;
    r = vsnprintf(b, dn, f, ap);
    if (r >= 0 && (size_t)r >= dn)
        bcn_chk_fail();
    return r;
}

static int bcn_sprintf_chk(char *b, int flag, size_t dn, const char *f, ...)
{
    va_list ap;
    int r;
    va_start(ap, f);
    r = bcn_vsprintf_chk(b, flag, dn, f, ap);
    va_end(ap);
    return r;
}

static int bcn_vfprintf_chk(FILE *o, int flag, const char *f, va_list ap)
{
    (void)flag;
    return vfprintf(o, f, ap);
}

static int bcn_fprintf_chk(FILE *o, int flag, const char *f, ...)
{
    va_list ap;
    int r;
    va_start(ap, f);
    r = vfprintf(o, f, ap);
    va_end(ap);
    (void)flag;
    return r;
}

static int bcn_vprintf_chk(int flag, const char *f, va_list ap)
{
    (void)flag;
    return vprintf(f, ap);
}

static int bcn_printf_chk(int flag, const char *f, ...)
{
    va_list ap;
    int r;
    va_start(ap, f);
    r = vprintf(f, ap);
    va_end(ap);
    (void)flag;
    return r;
}

/* The guard of the stack protector of aarch64 Linux and of macOS: one
 * random value, before the code of the first library runs. */
static uintptr_t bcn_stack_guard;
static pthread_once_t bcn_stack_guard_once = PTHREAD_ONCE_INIT;

static void bcn_stack_guard_set(void)
{
    uintptr_t g = 0;
    if (getrandom(&g, sizeof(g), 0) != (ssize_t)sizeof(g) || !g)
        g = (uintptr_t)0x2f8a5c3b9d4e1067ull ^ (uintptr_t)&g;
    bcn_stack_guard = g & ~(uintptr_t)0xff; /* a zero byte stops a string */
}

static void bcn_stack_guard_init(void)
{
    pthread_once(&bcn_stack_guard_once, bcn_stack_guard_set);
}

/* The ctype tables of glibc: 384 entries, from -128 to 255. */
static unsigned short bcn_ctype_b[384];
static int32_t bcn_ctype_lower[384], bcn_ctype_upper[384];
static const unsigned short *bcn_ctype_b_ptr = bcn_ctype_b + 128;
static const int32_t *bcn_ctype_lower_ptr = bcn_ctype_lower + 128;
static const int32_t *bcn_ctype_upper_ptr = bcn_ctype_upper + 128;
static pthread_once_t bcn_ctype_once = PTHREAD_ONCE_INIT;

static void bcn_ctype_set(void)
{
    int c;
    for (c = -128; c < 256; c++) {
        int u = c & 255, k = c < 0 ? 0 : u;
        unsigned short b = 0;
        if (c >= 0 && c < 128) {
            /* The bits of glibc on a little-endian CPU. */
            b |= isupper(k) ? 0x100 : 0;
            b |= islower(k) ? 0x200 : 0;
            b |= isalpha(k) ? 0x400 : 0;
            b |= isdigit(k) ? 0x800 : 0;
            b |= isxdigit(k) ? 0x1000 : 0;
            b |= isspace(k) ? 0x2000 : 0;
            b |= isprint(k) ? 0x4000 : 0;
            b |= isgraph(k) ? 0x8000 : 0;
            b |= isblank(k) ? 0x1 : 0;
            b |= iscntrl(k) ? 0x2 : 0;
            b |= ispunct(k) ? 0x4 : 0;
            b |= isalnum(k) ? 0x8 : 0;
        }
        bcn_ctype_b[c + 128] = b;
        bcn_ctype_lower[c + 128] = c >= 0 && c < 128 ? tolower(c) : c;
        bcn_ctype_upper[c + 128] = c >= 0 && c < 128 ? toupper(c) : c;
    }
}

static const unsigned short **bcn_ctype_b_loc(void)
{
    pthread_once(&bcn_ctype_once, bcn_ctype_set);
    return &bcn_ctype_b_ptr;
}

static const int32_t **bcn_ctype_tolower_loc(void)
{
    pthread_once(&bcn_ctype_once, bcn_ctype_set);
    return &bcn_ctype_lower_ptr;
}

static const int32_t **bcn_ctype_toupper_loc(void)
{
    pthread_once(&bcn_ctype_once, bcn_ctype_set);
    return &bcn_ctype_upper_ptr;
}

/* The flags of open() as numbers of Linux (F_GETFL). */
static int bcn_so_linux_oflags(int h)
{
    int r = h & 3;
    if (h & O_APPEND)
        r |= 0x400;
    if (h & O_NONBLOCK)
        r |= 0x800;
    return r;
}

/* fcntl() and fcntl64() of glibc and musl: the commands, the lock types
 * and the flags of Linux. struct flock of Linux has the layout of
 * Cosmopolitan; l_type has other numbers. */
static int bcn_so_fcntl(int fd, int cmd, uintptr_t arg)
{
    struct flock *l = (struct flock *)arg, h;
    int r;
    switch (cmd) {
    case 0: /* F_DUPFD */
        r = fcntl(fd, F_DUPFD, (int)arg);
        break;
    case 1030: /* F_DUPFD_CLOEXEC */
        r = fcntl(fd, F_DUPFD_CLOEXEC, (int)arg);
        break;
    case 1: /* F_GETFD */
        r = fcntl(fd, F_GETFD);
        break;
    case 2: /* F_SETFD: FD_CLOEXEC is 1 on each system */
        r = fcntl(fd, F_SETFD, (int)arg);
        break;
    case 3: /* F_GETFL */
        r = fcntl(fd, F_GETFL);
        if (r >= 0)
            r = bcn_so_linux_oflags(r);
        break;
    case 4: /* F_SETFL */
        r = fcntl(fd, F_SETFL, host_oflags((int)arg));
        break;
    case 5: /* F_GETLK */
    case 6: /* F_SETLK */
    case 7: /* F_SETLKW */
        memset(&h, 0, sizeof(h));
        switch (l->l_type) {
        case 0:
            h.l_type = F_RDLCK;
            break;
        case 1:
            h.l_type = F_WRLCK;
            break;
        case 2:
            h.l_type = F_UNLCK;
            break;
        default:
            set_linux_errno(22);
            return -1;
        }
        h.l_whence = l->l_whence;
        h.l_start = l->l_start;
        h.l_len = l->l_len;
        h.l_pid = l->l_pid;
        r = fcntl(fd, cmd == 5 ? F_GETLK : cmd == 6 ? F_SETLK : F_SETLKW, &h);
        if (!r && cmd == 5) {
            l->l_type = h.l_type == F_RDLCK ? 0 : h.l_type == F_WRLCK ? 1 : 2;
            l->l_whence = h.l_whence;
            l->l_start = h.l_start;
            l->l_len = h.l_len;
            l->l_pid = h.l_pid;
        }
        break;
    default:
        set_linux_errno(22); /* EINVAL */
        return -1;
    }
    if (r < 0)
        set_linux_errno(linux_errno(errno));
    return r;
}

/* The mutex types of glibc and musl: NORMAL 0, RECURSIVE 1, ERRORCHECK 2. */
static int bcn_so_mutexattr_settype(pthread_mutexattr_t *a, int type)
{
    switch (type) {
    case 0: return pthread_mutexattr_settype(a, PTHREAD_MUTEX_NORMAL);
    case 1: return pthread_mutexattr_settype(a, PTHREAD_MUTEX_RECURSIVE);
    case 2: return pthread_mutexattr_settype(a, PTHREAD_MUTEX_ERRORCHECK);
    case 3: return pthread_mutexattr_settype(a, PTHREAD_MUTEX_NORMAL); /* ADAPTIVE_NP */
    default: return 22;
    }
}

static int bcn_so_mutexattr_gettype(const pthread_mutexattr_t *a, int *type)
{
    int t, r = pthread_mutexattr_gettype(a, &t);
    if (!r)
        *type = t == PTHREAD_MUTEX_RECURSIVE ? 1 : t == PTHREAD_MUTEX_ERRORCHECK ? 2 : 0;
    return r;
}

/* mremap(): MREMAP_MAYMOVE (1) of Linux. Outside Linux, it fails, and
 * the code of SQLite (for example) maps the file again. */
static void *bcn_so_mremap(void *old, size_t oldsize, size_t size, int flags, ...)
{
    void *r;
    if (flags & ~1) {
        set_linux_errno(22);
        return MAP_FAILED;
    }
    r = mremap(old, oldsize, size, (flags & 1) ? MREMAP_MAYMOVE : 0);
    if (r == MAP_FAILED)
        set_linux_errno(linux_errno(errno));
    return r;
}

static int bcn_so_ftruncate(int fd, int64_t size)
{
    int r = ftruncate(fd, size);
    if (r < 0)
        set_linux_errno(linux_errno(errno));
    return r;
}

static int bcn_so_utimes(const char *path, const struct timeval tv[2])
{
    int r = utimes(path, tv);
    if (r < 0)
        set_linux_errno(linux_errno(errno));
    return r;
}

/* The shims, by the name in the library. The names of glibc with "64"
 * have the same structures on x86_64. A NULL address is 0 for the
 * library: the frame registration of crtbegin, because the loader gives
 * the unwind table to libunwind itself. */
static const struct {
    const char *name;
    void *addr;
} bcn_so_shims[] = {
    { "__ctype_b_loc", (void *)bcn_ctype_b_loc },
    { "__ctype_tolower_loc", (void *)bcn_ctype_tolower_loc },
    { "__ctype_toupper_loc", (void *)bcn_ctype_toupper_loc },
    { "__cxa_finalize", (void *)bcn_so_cxa_finalize },
    { "__deregister_frame_info", NULL },
    { "__errno_location", (void *)beam_rs___errno_location },
    { "__fprintf_chk", (void *)bcn_fprintf_chk },
    { "__fxstat", (void *)bcn_so_fxstat },
    { "__fxstat64", (void *)bcn_so_fxstat },
    { "__fxstatat", (void *)bcn_so_fxstatat },
    { "__fxstatat64", (void *)bcn_so_fxstatat },
    { "__isoc23_sscanf", (void *)sscanf },
    { "__isoc23_strtol", (void *)strtol },
    { "__isoc23_strtoll", (void *)strtoll },
    { "__isoc23_strtoul", (void *)strtoul },
    { "__isoc23_strtoull", (void *)strtoull },
    { "__isoc23_vsscanf", (void *)vsscanf },
    { "__isoc99_sscanf", (void *)sscanf },
    { "__isoc99_vsscanf", (void *)vsscanf },
    { "__lxstat", (void *)bcn_so_lxstat },
    { "__lxstat64", (void *)bcn_so_lxstat },
    { "__memcpy_chk", (void *)bcn_memcpy_chk },
    { "__memmove_chk", (void *)bcn_memmove_chk },
    { "__memset_chk", (void *)bcn_memset_chk },
    { "__printf_chk", (void *)bcn_printf_chk },
    { "__register_frame_info", NULL },
    { "__snprintf_chk", (void *)bcn_snprintf_chk },
    { "__sprintf_chk", (void *)bcn_sprintf_chk },
    { "__stack_chk_guard", (void *)&bcn_stack_guard },
    { "__stpcpy_chk", (void *)bcn_stpcpy_chk },
    { "__strcat_chk", (void *)bcn_strcat_chk },
    { "__strcpy_chk", (void *)bcn_strcpy_chk },
    { "__strncat_chk", (void *)bcn_strncat_chk },
    { "__strncpy_chk", (void *)bcn_strncpy_chk },
    { "__tls_get_addr", (void *)bcn_tls_get_addr },
    { "__vfprintf_chk", (void *)bcn_vfprintf_chk },
    { "__vprintf_chk", (void *)bcn_vprintf_chk },
    { "__vsnprintf_chk", (void *)bcn_vsnprintf_chk },
    { "__vsprintf_chk", (void *)bcn_vsprintf_chk },
    { "__xstat", (void *)bcn_so_xstat },
    { "__xstat64", (void *)bcn_so_xstat },
    { "clock_gettime", (void *)beam_rs_clock_gettime },
    { "clock_nanosleep", (void *)beam_rs_clock_nanosleep },
    { "dlclose", (void *)bcn_so_dlclose },
    { "dlerror", (void *)bcn_so_dlerror },
    { "dlopen", (void *)bcn_so_dlopen },
    { "dlsym", (void *)bcn_so_dlsym },
    { "fcntl", (void *)bcn_so_fcntl },
    { "fcntl64", (void *)bcn_so_fcntl },
    { "fstat", (void *)beam_rs_fstat },
    { "fstat64", (void *)beam_rs_fstat },
    { "fstatat", (void *)beam_rs_fstatat },
    { "fstatat64", (void *)beam_rs_fstatat },
    { "ftruncate", (void *)bcn_so_ftruncate },
    { "ftruncate64", (void *)bcn_so_ftruncate },
    { "getauxval", (void *)beam_rs_getauxval },
    { "lseek64", (void *)lseek },
    { "lstat", (void *)beam_rs_lstat },
    { "lstat64", (void *)beam_rs_lstat },
    { "mmap", (void *)beam_rs_mmap },
    { "mmap64", (void *)beam_rs_mmap },
    { "mremap", (void *)bcn_so_mremap },
    { "open", (void *)beam_rs_open },
    { "open64", (void *)beam_rs_open },
    { "openat", (void *)beam_rs_openat },
    { "openat64", (void *)beam_rs_openat },
    { "poll", (void *)bcn_so_poll },
    { "pread64", (void *)pread },
    { "pthread_attr_destroy", (void *)beam_rs_pthread_attr_destroy },
    { "pthread_attr_getguardsize", (void *)beam_rs_pthread_attr_getguardsize },
    { "pthread_attr_getstack", (void *)beam_rs_pthread_attr_getstack },
    { "pthread_attr_init", (void *)beam_rs_pthread_attr_init },
    { "pthread_attr_setstacksize", (void *)beam_rs_pthread_attr_setstacksize },
    { "pthread_create", (void *)beam_rs_pthread_create },
    { "pthread_getattr_np", (void *)beam_rs_pthread_getattr_np },
    { "pthread_mutexattr_gettype", (void *)bcn_so_mutexattr_gettype },
    { "pthread_mutexattr_settype", (void *)bcn_so_mutexattr_settype },
    { "pwrite64", (void *)pwrite },
    { "sched_getaffinity", (void *)beam_rs_sched_getaffinity },
    { "sigaltstack", (void *)bcn_so_sigaltstack },
    { "stat", (void *)beam_rs_stat },
    { "stat64", (void *)beam_rs_stat },
    { "statx", (void *)bcn_so_statx },
    { "syscall", (void *)beam_rs_syscall },
    { "utimes", (void *)bcn_so_utimes },
};

/* The libraries that a NIF library can need: their functions are in the
 * table of the program. */
static int bcn_so_needed_ok(const char *name)
{
    static const char *const ok[] = {
        "libc.so",          /* musl */
        "libc.so.6",        "libm.so.6",   "libpthread.so.0", "libdl.so.2", "librt.so.1",
        "libgcc_s.so.1",    "ld-linux-x86-64.so.2", "ld-linux-aarch64.so.1",
        "libc.musl-x86_64.so.1", "libc.musl-aarch64.so.1",
    };
    size_t i;
    for (i = 0; i < sizeof(ok) / sizeof(ok[0]); i++)
        if (!strcmp(name, ok[i]))
            return 1;
    return 0;
}

/* The state of one load of a library. */
typedef struct {
    bcn_load_t l;          /* fail(), the TLS fields and the threads */
    const uint8_t *bytes;
    size_t size;
    uint8_t *base;         /* the address of vaddr 0 */
    uint64_t lo, hi;       /* the range of the vaddrs of the segments */
    const bcn_sym *syms;
    size_t nsyms;
    const char *strtab;
    size_t strsz;
    uintptr_t *stub_of;    /* aarch64: the stub of each symbol, or 0 */
    uint8_t *stubs;        /* aarch64: the stubs of the library */
    size_t nstubs, stub_cap;
} bcn_so_t;

/* [V, V + N) is in the image. */
static int so_in(bcn_so_t *s, uint64_t v, uint64_t n)
{
    return v >= s->lo && v <= s->hi && n <= s->hi - v;
}

/* The name of the symbol I, or NULL. */
static const char *so_name(bcn_so_t *s, size_t i)
{
    uint32_t off = s->syms[i].st_name;
    if (off >= s->strsz || !memchr(s->strtab + off, 0, s->strsz - off))
        return NULL;
    return s->strtab + off;
}

/* The count of the symbols of DT_GNU_HASH at V. */
static int so_gnu_hash_count(bcn_so_t *s, uint64_t v, size_t *count)
{
    const uint32_t *h;
    uint32_t nbuckets, symoffset, bloom, i, last = 0;
    const uint32_t *buckets, *chain;
    if (!so_in(s, v, 16))
        return 0;
    h = (const uint32_t *)(s->base + v);
    nbuckets = h[0];
    symoffset = h[1];
    bloom = h[2];
    if (!so_in(s, v + 16 + (uint64_t)bloom * 8, (uint64_t)nbuckets * 4))
        return 0;
    buckets = (const uint32_t *)(s->base + v + 16 + (uint64_t)bloom * 8);
    for (i = 0; i < nbuckets; i++)
        if (buckets[i] > last)
            last = buckets[i];
    if (last < symoffset) {
        *count = symoffset;
        return 1;
    }
    chain = buckets + nbuckets;
    for (;;) {
        uint64_t at = (uint64_t)((const uint8_t *)(chain + (last - symoffset)) - s->base);
        if (!so_in(s, at, 4))
            return 0;
        if (chain[last - symoffset] & 1)
            break;
        last++;
    }
    *count = (size_t)last + 1;
    return 1;
}

#if defined(__aarch64__)
/* The trampoline of the stubs (aarch64). A stub of the library jumps here
 * with x16: the function of the program. The trampoline keeps the x28,
 * x29 and x30 of the library in its frame, copies 256 bytes of the stack
 * arguments of the caller, gives x28 the thread pointer of the program,
 * and calls the function. Its CFI lets libunwind go through it, so a
 * panic of Rust in the library reaches its landing pad. x9 to x17 are
 * free at a call: the caller does not keep them.
 *
 * bcn_so_tp_kind: 0 reads the copy of the thread pointer in tpidr_el0
 * (Linux), 1 in the TSD slot __tls_copy_key of libSystem (XNU). */
int bcn_so_tp_kind __attribute__((visibility("hidden")));
extern long __tls_copy_key;
void bcn_so_tramp(void);
__asm__(".text\n"
        ".balign 16\n"
        ".globl bcn_so_tramp\n"
        ".hidden bcn_so_tramp\n"
        ".type bcn_so_tramp,@function\n"
        "bcn_so_tramp:\n"
        "\t.cfi_startproc\n"
        "\tsub sp, sp, #0x120\n"
        "\t.cfi_def_cfa_offset 0x120\n"
        "\tstp x29, x30, [sp, #0x100]\n"
        "\tstr x28, [sp, #0x110]\n"
        "\tadd x29, sp, #0x100\n"
        "\t.cfi_def_cfa x29, 0x20\n"
        "\t.cfi_offset x29, -0x20\n"
        "\t.cfi_offset x30, -0x18\n"
        "\t.cfi_offset x28, -0x10\n"
        "\tldp q16, q17, [x29, #0x20]\n"
        "\tldp q18, q19, [x29, #0x40]\n"
        "\tldp q20, q21, [x29, #0x60]\n"
        "\tldp q22, q23, [x29, #0x80]\n"
        "\tldp q24, q25, [x29, #0xa0]\n"
        "\tldp q26, q27, [x29, #0xc0]\n"
        "\tldp q28, q29, [x29, #0xe0]\n"
        "\tldp q30, q31, [x29, #0x100]\n"
        "\tstp q16, q17, [sp, #0x00]\n"
        "\tstp q18, q19, [sp, #0x20]\n"
        "\tstp q20, q21, [sp, #0x40]\n"
        "\tstp q22, q23, [sp, #0x60]\n"
        "\tstp q24, q25, [sp, #0x80]\n"
        "\tstp q26, q27, [sp, #0xa0]\n"
        "\tstp q28, q29, [sp, #0xc0]\n"
        "\tstp q30, q31, [sp, #0xe0]\n"
        "\tadrp x9, bcn_so_tp_kind\n"
        "\tldr w9, [x9, #:lo12:bcn_so_tp_kind]\n"
        "\tcbnz w9, 1f\n"
        "\tmrs x10, tpidr_el0\n"
        "\thint #0x7f\n" /* fixupobj keeps this mrs */
        "\tb 2f\n"
        "1:\tadrp x10, __tls_copy_key\n"
        "\tldr x10, [x10, #:lo12:__tls_copy_key]\n"
        "\tmrs x11, tpidrro_el0\n"
        "\tand x11, x11, #-8\n"
        "\tldr x10, [x11, x10, lsl #3]\n"
        "2:\tmov x28, x10\n"
        "\tblr x16\n"
        "\tldr x28, [x29, #0x10]\n"
        "\t.cfi_restore x28\n"
        "\t.cfi_def_cfa sp, 0x120\n"
        "\tldp x29, x30, [sp, #0x100]\n"
        "\t.cfi_restore x29\n"
        "\t.cfi_restore x30\n"
        "\tadd sp, sp, #0x120\n"
        "\t.cfi_def_cfa_offset 0\n"
        "\tret\n"
        "\t.cfi_endproc\n"
        ".size bcn_so_tramp, .-bcn_so_tramp\n");

/* A stub: "ldr x16, target; ldr x17, bcn_so_tramp; br x17", the two
 * addresses after it. */
#define BCN_SO_STUB 32

static void so_stub_write(uint8_t *at, uintptr_t target)
{
    static const uint32_t insns[4] = { 0x58000090u, 0x580000b1u, 0xd61f0220u, 0xd503201fu };
    memcpy(at, insns, sizeof(insns));
    put64(at + 16, (uint64_t)target);
    put64(at + 24, (uint64_t)(uintptr_t)bcn_so_tramp);
}

/* The stubs of dlsym(): one mapping for each new function, because the
 * pages of the stubs that exist must stay executable. */
struct bcn_so_dlstub {
    struct bcn_so_dlstub *next;
    uintptr_t target, stub;
};
static struct bcn_so_dlstub *bcn_so_dlstubs;
static pthread_mutex_t bcn_so_dlstub_lock = PTHREAD_MUTEX_INITIALIZER;

static void *so_dlstub(void *target)
{
    struct bcn_so_dlstub *d;
    void *r = NULL;
    uint8_t *page;
    if (!target)
        return NULL;
    pthread_mutex_lock(&bcn_so_dlstub_lock);
    for (d = bcn_so_dlstubs; d; d = d->next)
        if (d->target == (uintptr_t)target)
            break;
    if (d) {
        r = (void *)d->stub;
    } else if ((d = malloc(sizeof(*d))) &&
               (page = mmap(NULL, BCN_SO_STUB, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS,
                            -1, 0)) != MAP_FAILED) {
        so_stub_write(page, (uintptr_t)target);
        __builtin___clear_cache((char *)page, (char *)page + BCN_SO_STUB);
        if (!mprotect(page, BCN_SO_STUB, PROT_READ | PROT_EXEC)) {
            d->target = (uintptr_t)target;
            d->stub = (uintptr_t)page;
            d->next = bcn_so_dlstubs;
            bcn_so_dlstubs = d;
            r = page;
        } else {
            munmap(page, BCN_SO_STUB);
            free(d);
        }
    } else {
        free(d);
    }
    pthread_mutex_unlock(&bcn_so_dlstub_lock);
    return r;
}
#endif

#if defined(__x86_64__)
/* The stack protector of glibc on x86_64 reads its guard at %fs:0x28,
 * with "mov", "sub", "xor" or "cmp". Cosmopolitan has its thread pointer
 * at %gs:0x30 (%fs:0x30 on OpenBSD and NetBSD): on Windows, %gs:0x30 is
 * the address of the TEB. These values stay the same in a thread, so the
 * code reads one of them as its guard. Gives the count of the changes. */
static size_t so_morph_guard(uint8_t *p, size_t n)
{
    uint8_t *end = p + n;
    size_t k = 0;
    for (; p + 9 <= end; p++) {
        if (p[0] != 0x64 || (p[1] & 0xfb) != 0x48 ||
            (p[2] != 0x8b && p[2] != 0x2b && p[2] != 0x33 && p[2] != 0x3b) || (p[3] & 0xc7) != 0x04 ||
            p[4] != 0x25 || p[5] != 0x28 || p[6] || p[7] || p[8])
            continue;
        if (!IsOpenbsd() && !IsNetbsd())
            p[0] = 0x65;
        p[5] = 0x30;
        p += 8;
        k++;
    }
    return k;
}
#endif

/* The address that the library gets for the import I at A: on aarch64,
 * the stub of a function. */
static int so_import(bcn_so_t *s, size_t i, uintptr_t a, uintptr_t *out)
{
#if defined(__aarch64__)
    if (a && (s->syms[i].st_info & 15) != BCN_STT_OBJECT) {
        if (!s->stub_of[i]) {
            if (s->nstubs >= s->stub_cap)
                return fail(&s->l, "too many stubs");
            so_stub_write(s->stubs + s->nstubs * BCN_SO_STUB, a);
            s->stub_of[i] = (uintptr_t)(s->stubs + s->nstubs * BCN_SO_STUB);
            s->nstubs++;
        }
        a = s->stub_of[i];
    }
#else
    (void)s, (void)i;
#endif
    *out = a;
    return 1;
}

/* The offset from the thread pointer of the TLS symbol I + ADDEND. */
static int so_tpoff(bcn_so_t *s, size_t i, int64_t addend, uint64_t *out)
{
    if (i >= s->nsyms || (i && s->syms[i].st_shndx == BCN_SHN_UNDEF))
        return fail(&s->l, "the library uses the thread-local data of another library");
    if (!s->l.tls_size)
        return fail(&s->l, "a TLS relocation, and the library has no thread-local data");
    *out = (uint64_t)(bcn_tls_tpoff + (intptr_t)s->l.tls_off) + (i ? s->syms[i].st_value : 0) +
           (uint64_t)addend;
    return 1;
}

/* The address of the symbol I, for a relocation of type TYPE. */
static int so_sym(bcn_so_t *s, size_t i, uintptr_t *out)
{
    const bcn_sym *sym;
    const char *name;
    size_t k;
    void *a;
    int bind, type;

    if (i >= s->nsyms)
        return fail(&s->l, "a relocation names the symbol %zu, and the library has %zu", i, s->nsyms);
    sym = &s->syms[i];
    bind = sym->st_info >> 4;
    type = sym->st_info & 15;
    if (sym->st_shndx != BCN_SHN_UNDEF) {
        if (type == BCN_STT_TLS || type == BCN_STT_GNU_IFUNC)
            return fail(&s->l, "the symbol %zu has a type that the loader does not support", i);
        *out = sym->st_shndx == BCN_SHN_ABS ? (uintptr_t)sym->st_value
                                            : (uintptr_t)(s->base + sym->st_value);
        return 1;
    }
    if (!(name = so_name(s, i)))
        return fail(&s->l, "a symbol has no name");
    for (k = 0; k < sizeof(bcn_so_shims) / sizeof(bcn_so_shims[0]); k++)
        if (!strcmp(name, bcn_so_shims[k].name))
            return so_import(s, i, (uintptr_t)bcn_so_shims[k].addr, out);
    a = s->l.lookup(name);
    if (a)
        return so_import(s, i, (uintptr_t)a, out);
    if (bind == BCN_STB_WEAK) {
        *out = 0;
        return 1;
    }
#ifdef BEAM_COM_NIF_TEST
    if (bcn_missing) {
        bcn_missing(name);
        return so_import(s, i, (uintptr_t)bcn_missing, out);
    }
#endif
    return fail(&s->l, "the library needs %.100s, which the program does not have", name);
}

/* Applies the N relocations at V. */
static int so_relocate(bcn_so_t *s, uint64_t v, uint64_t bytes)
{
    const bcn_rela *r;
    size_t i, n = (size_t)(bytes / sizeof(bcn_rela));
    if (!n)
        return 1;
    if (!so_in(s, v, bytes))
        return fail(&s->l, "the relocations are outside the library");
    r = (const bcn_rela *)(s->base + v);
    for (i = 0; i < n; i++) {
        uint32_t type = (uint32_t)r[i].r_info;
        size_t si = (size_t)(r[i].r_info >> 32);
        uint8_t *p = s->base + r[i].r_offset;
        uintptr_t S;
        if (type == R_X86_64_NONE)
            continue;
        if (!so_in(s, r[i].r_offset, 8))
            return fail(&s->l, "a relocation is outside the library");
        switch (type) {
#if defined(__x86_64__)
        case R_X86_64_RELATIVE:
            put64(p, (uint64_t)(uintptr_t)s->base + (uint64_t)r[i].r_addend);
            break;
        case R_X86_64_GLOB_DAT:
        case R_X86_64_JUMP_SLOT:
            if (!so_sym(s, si, &S))
                return 0;
            put64(p, (uint64_t)S);
            break;
        case R_X86_64_64:
            if (!so_sym(s, si, &S))
                return 0;
            put64(p, (uint64_t)S + (uint64_t)r[i].r_addend);
            break;
        case R_X86_64_DTPMOD64:
            /* The module: its offset in beam_com_nif_tls (bcn_tls_get_addr). */
            if (si && s->syms[si].st_shndx == BCN_SHN_UNDEF)
                return fail(&s->l, "the library uses the thread-local data of another library");
            if (!s->l.tls_size)
                return fail(&s->l, "a TLS relocation, and the library has no thread-local data");
            put64(p, (uint64_t)s->l.tls_off);
            break;
        case R_X86_64_DTPOFF64:
            if (si >= s->nsyms || s->syms[si].st_shndx == BCN_SHN_UNDEF)
                return fail(&s->l, "the library uses the thread-local data of another library");
            put64(p, s->syms[si].st_value + (uint64_t)r[i].r_addend);
            break;
        case R_X86_64_TPOFF64:
            return fail(&s->l, "the library uses the initial exec model of thread-local data");
#else
        case R_AARCH64_RELATIVE:
            put64(p, (uint64_t)(uintptr_t)s->base + (uint64_t)r[i].r_addend);
            break;
        case R_AARCH64_GLOB_DAT:
        case R_AARCH64_JUMP_SLOT:
        case R_AARCH64_ABS64:
            if (!so_sym(s, si, &S))
                return 0;
            put64(p, (uint64_t)S + (uint64_t)r[i].r_addend);
            break;
        case R_AARCH64_TLSDESC: {
            /* {bcn_tlsdesc, the offset from the thread pointer}: the code
             * adds tpidr_el0, the thread pointer of the program. */
            uint64_t off;
            if (!so_in(s, r[i].r_offset, 16))
                return fail(&s->l, "a relocation is outside the library");
            if (!so_tpoff(s, si, r[i].r_addend, &off))
                return 0;
            put64(p, (uint64_t)(uintptr_t)bcn_tlsdesc);
            put64(p + 8, off);
            break;
        }
        case R_AARCH64_TLS_TPREL64: {
            uint64_t off;
            if (!so_tpoff(s, si, r[i].r_addend, &off))
                return 0;
            put64(p, off);
            break;
        }
        case R_AARCH64_TLS_DTPMOD64:
            if (si && s->syms[si].st_shndx == BCN_SHN_UNDEF)
                return fail(&s->l, "the library uses the thread-local data of another library");
            if (!s->l.tls_size)
                return fail(&s->l, "a TLS relocation, and the library has no thread-local data");
            put64(p, (uint64_t)s->l.tls_off);
            break;
        case R_AARCH64_TLS_DTPREL64:
            if (si >= s->nsyms || s->syms[si].st_shndx == BCN_SHN_UNDEF)
                return fail(&s->l, "the library uses the thread-local data of another library");
            put64(p, s->syms[si].st_value + (uint64_t)r[i].r_addend);
            break;
#endif
        default:
            return fail(&s->l, "the relocation type %u is not supported", type);
        }
    }
    return 1;
}

/* The constructors: DT_INIT, then DT_INIT_ARRAY, with the arguments of
 * glibc (argc, argv, envp). std of Rust for glibc reads them. */
typedef void (*bcn_so_init_fn)(int, char **, char **);

static int so_init_ok(bcn_so_t *s, uintptr_t f, const bcn_phdr *ph, unsigned phnum)
{
    unsigned i;
    for (i = 0; i < phnum; i++)
        if (ph[i].p_type == BCN_PT_LOAD && (ph[i].p_flags & BCN_PF_X) &&
            f >= (uintptr_t)(s->base + ph[i].p_vaddr) &&
            f < (uintptr_t)(s->base + ph[i].p_vaddr + ph[i].p_memsz))
            return 1;
    return 0;
}

/* 1 when BYTES is an ELF shared object of Linux for this CPU. */
static int bcn_is_so(const uint8_t *bytes, size_t size)
{
    const bcn_ehdr *eh = (const bcn_ehdr *)bytes;
#if defined(__aarch64__)
    /* The code uses x18, which macOS and Windows reserve. */
    if (!IsLinux())
        return 0;
#endif
    return size >= sizeof(*eh) && !memcmp(bytes, "\177ELF", 4) && bytes[4] == 2 && bytes[5] == 1 &&
           eh->e_type == BCN_ET_DYN && eh->e_machine == BCN_MACHINE;
}

struct bcn_module *bcn_load_so(const uint8_t *bytes, size_t size, bcn_lookup_fn lookup,
                               char *error, size_t errsize)
{
    bcn_so_t s;
    struct bcn_module *m = calloc(1, sizeof(*m));
    const bcn_ehdr *eh = (const bcn_ehdr *)bytes;
    const bcn_phdr *ph, *dynp = NULL, *tlsp = NULL, *ehfp = NULL, *relrop = NULL;
    const bcn_dyn *dyn;
    uint64_t page = (uint64_t)sysconf(_SC_PAGESIZE), total;
    uint64_t strtab = 0, symtab = 0, rela = 0, relasz = 0, jmprel = 0, pltrelsz = 0;
    uint64_t init = 0, init_array = 0, init_arraysz = 0, gnu_hash = 0, hash = 0;
    int64_t pltrel = BCN_DT_RELA;
    unsigned char *prot = NULL;
    unsigned i;
    size_t j, ndyn;
    void *map;
    int ok = 0;

    memset(&s, 0, sizeof(s));
    bcn_stack_guard_init();
    s.l.lookup = lookup;
    s.l.error = error;
    s.l.errsize = errsize;
    s.bytes = bytes;
    s.size = size;
    error[0] = '\0';
    if (!m) {
        fail(&s.l, "no memory");
        return NULL;
    }
    if (!bcn_is_so(bytes, size)) {
        fail(&s.l, "not a shared object of Linux for this CPU");
        goto out;
    }
    if (eh->e_phentsize != sizeof(bcn_phdr) || eh->e_phoff > size ||
        (uint64_t)eh->e_phnum * sizeof(bcn_phdr) > size - eh->e_phoff) {
        fail(&s.l, "the program headers are broken");
        goto out;
    }
    ph = (const bcn_phdr *)(bytes + eh->e_phoff);
    s.lo = UINT64_MAX;
    for (i = 0; i < eh->e_phnum; i++) {
        switch (ph[i].p_type) {
        case BCN_PT_LOAD:
            if (ph[i].p_offset > size || ph[i].p_filesz > size - ph[i].p_offset ||
                ph[i].p_filesz > ph[i].p_memsz || ph[i].p_vaddr + ph[i].p_memsz < ph[i].p_vaddr) {
                fail(&s.l, "a segment is broken");
                goto out;
            }
            if ((ph[i].p_vaddr & ~(page - 1)) < s.lo)
                s.lo = ph[i].p_vaddr & ~(page - 1);
            if (ph[i].p_vaddr + ph[i].p_memsz > s.hi)
                s.hi = ph[i].p_vaddr + ph[i].p_memsz;
            break;
        case BCN_PT_DYNAMIC: dynp = &ph[i]; break;
        case BCN_PT_TLS: tlsp = &ph[i]; break;
        case BCN_PT_GNU_EH_FRAME: ehfp = &ph[i]; break;
        case BCN_PT_GNU_RELRO: relrop = &ph[i]; break;
        }
    }
    if (s.lo == UINT64_MAX || !dynp || s.hi - s.lo > ((uint64_t)1 << 32)) {
        fail(&s.l, "the library has no segments, or no dynamic section");
        goto out;
    }
    s.hi = (s.hi + page - 1) & ~(page - 1);
    total = s.hi - s.lo;
    map = mmap(NULL, total, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (map == MAP_FAILED) {
        fail(&s.l, "no memory for %llu bytes: %s", (unsigned long long)total, strerror(errno));
        goto out;
    }
    m->code = map;
    m->code_size = total;
    s.base = (uint8_t *)map - s.lo;
    for (i = 0; i < eh->e_phnum; i++)
        if (ph[i].p_type == BCN_PT_LOAD && ph[i].p_filesz)
            memcpy(s.base + ph[i].p_vaddr, bytes + ph[i].p_offset, ph[i].p_filesz);

    /* The dynamic section. */
    if (!so_in(&s, dynp->p_vaddr, dynp->p_memsz)) {
        fail(&s.l, "the dynamic section is outside the library");
        goto out;
    }
    dyn = (const bcn_dyn *)(s.base + dynp->p_vaddr);
    ndyn = (size_t)(dynp->p_memsz / sizeof(*dyn));
    for (j = 0; j < ndyn && dyn[j].d_tag != BCN_DT_NULL; j++) {
        switch (dyn[j].d_tag) {
        case BCN_DT_STRTAB: strtab = dyn[j].d_val; break;
        case BCN_DT_STRSZ: s.strsz = (size_t)dyn[j].d_val; break;
        case BCN_DT_SYMTAB: symtab = dyn[j].d_val; break;
        case BCN_DT_RELA: rela = dyn[j].d_val; break;
        case BCN_DT_RELASZ: relasz = dyn[j].d_val; break;
        case BCN_DT_JMPREL: jmprel = dyn[j].d_val; break;
        case BCN_DT_PLTRELSZ: pltrelsz = dyn[j].d_val; break;
        case BCN_DT_PLTREL: pltrel = (int64_t)dyn[j].d_val; break;
        case BCN_DT_INIT: init = dyn[j].d_val; break;
        case BCN_DT_INIT_ARRAY: init_array = dyn[j].d_val; break;
        case BCN_DT_INIT_ARRAYSZ: init_arraysz = dyn[j].d_val; break;
        case BCN_DT_GNU_HASH: gnu_hash = dyn[j].d_val; break;
        case BCN_DT_HASH: hash = dyn[j].d_val; break;
        case BCN_DT_REL:
            fail(&s.l, "the library has REL relocations, not RELA");
            goto out;
        case BCN_DT_TEXTREL:
            fail(&s.l, "the library changes its code at its load (DT_TEXTREL)");
            goto out;
        case BCN_DT_FLAGS:
            if (dyn[j].d_val & BCN_DF_TEXTREL) {
                fail(&s.l, "the library changes its code at its load (DF_TEXTREL)");
                goto out;
            }
            break;
        }
    }
    if (!strtab || !symtab || !s.strsz || !so_in(&s, strtab, s.strsz)) {
        fail(&s.l, "the library has no string table or no symbol table");
        goto out;
    }
    s.strtab = (const char *)(s.base + strtab);
    s.syms = (const bcn_sym *)(s.base + symtab);
    if (pltrel != BCN_DT_RELA) {
        fail(&s.l, "the PLT of the library has REL relocations, not RELA");
        goto out;
    }
    for (j = 0; j < ndyn && dyn[j].d_tag != BCN_DT_NULL; j++)
        if (dyn[j].d_tag == BCN_DT_NEEDED) {
            const char *need = "";
            if (dyn[j].d_val < s.strsz && memchr(s.strtab + dyn[j].d_val, 0, s.strsz - (size_t)dyn[j].d_val))
                need = s.strtab + dyn[j].d_val;
            if (!bcn_so_needed_ok(need)) {
                fail(&s.l, "the library needs %.100s, which beam.com does not have", need);
                goto out;
            }
        }

    /* The count of the symbols: the section .dynsym, else DT_HASH, else
     * DT_GNU_HASH. */
    if (eh->e_shoff && eh->e_shentsize == sizeof(bcn_shdr) && eh->e_shoff <= size &&
        (uint64_t)eh->e_shnum * sizeof(bcn_shdr) <= size - eh->e_shoff) {
        const bcn_shdr *sh = (const bcn_shdr *)(bytes + eh->e_shoff);
        for (i = 0; i < eh->e_shnum; i++)
            if (sh[i].sh_type == BCN_SHT_DYNSYM && sh[i].sh_addr == symtab)
                s.nsyms = (size_t)(sh[i].sh_size / sizeof(bcn_sym));
    }
    if (!s.nsyms && hash && so_in(&s, hash, 8))
        s.nsyms = ((const uint32_t *)(s.base + hash))[1];
    if (!s.nsyms && gnu_hash && !so_gnu_hash_count(&s, gnu_hash, &s.nsyms)) {
        fail(&s.l, "the hash table of the library is broken");
        goto out;
    }
    if (!s.nsyms || !so_in(&s, symtab, (uint64_t)s.nsyms * sizeof(bcn_sym))) {
        fail(&s.l, "the symbol table of the library is broken");
        goto out;
    }

    /* The thread-local data: a part of beam_com_nif_tls. */
    if (tlsp && tlsp->p_memsz) {
        if (tlsp->p_offset > size || tlsp->p_filesz > size - tlsp->p_offset ||
            tlsp->p_filesz > tlsp->p_memsz) {
            fail(&s.l, "the thread-local data of the library is broken");
            goto out;
        }
        if (!tls_ready()) {
            fail(&s.l, "thread-local data: %s", bcn_tls_why);
            goto out;
        }
        s.l.tls_size = (size_t)tlsp->p_memsz;
        s.l.tls_align = tlsp->p_align ? (size_t)tlsp->p_align : 1;
        if (s.l.tls_size > BEAM_COM_NIF_TLS_SIZE || s.l.tls_align > BCN_TLS_ALIGN ||
            !(s.l.tls_image = calloc(1, s.l.tls_size))) {
            fail(&s.l, "the thread-local data of the library is larger than %d bytes",
                 BEAM_COM_NIF_TLS_SIZE);
            goto out;
        }
        memcpy(s.l.tls_image, bytes + tlsp->p_offset, (size_t)tlsp->p_filesz);
        pthread_mutex_lock(&bcn_tls_lock);
        s.l.tls_off = align_up(bcn_tls_used, s.l.tls_align);
        if (s.l.tls_off + s.l.tls_size <= BEAM_COM_NIF_TLS_SIZE)
            bcn_tls_used = s.l.tls_off + s.l.tls_size;
        pthread_mutex_unlock(&bcn_tls_lock);
        if (s.l.tls_off + s.l.tls_size > BEAM_COM_NIF_TLS_SIZE) {
            fail(&s.l, "the thread-local data of the NIF objects is larger than %d bytes in all",
                 BEAM_COM_NIF_TLS_SIZE);
            goto out;
        }
    }

    /* The relocations. On aarch64, the stubs of the imports go into their
     * own mapping, which becomes executable after them. */
#if defined(__aarch64__)
    bcn_so_tp_kind = IsXnu() ? 1 : 0;
    s.stub_cap = s.nsyms;
    if (!(s.stub_of = calloc(s.nsyms, sizeof(*s.stub_of)))) {
        fail(&s.l, "no memory");
        goto out;
    }
    m->data_size = (size_t)((s.stub_cap * BCN_SO_STUB + page - 1) & ~(page - 1));
    m->data = mmap(NULL, m->data_size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (m->data == MAP_FAILED) {
        m->data = NULL;
        fail(&s.l, "no memory for the stubs: %s", strerror(errno));
        goto out;
    }
    s.stubs = m->data;
#endif
    bcn_so_lookup = lookup;
    if (!so_relocate(&s, rela, relasz) || !so_relocate(&s, jmprel, pltrelsz))
        goto out;
#if defined(__aarch64__)
    __builtin___clear_cache((char *)m->data, (char *)m->data + m->data_size);
    __builtin___clear_cache((char *)map, (char *)map + total);
    if (mprotect(m->data, m->data_size, PROT_READ | PROT_EXEC)) {
        fail(&s.l, "the stubs cannot be executable: %s", strerror(errno));
        goto out;
    }
#endif

#if defined(__x86_64__)
    for (i = 0; i < eh->e_phnum; i++)
        if (ph[i].p_type == BCN_PT_LOAD && (ph[i].p_flags & BCN_PF_X) && ph[i].p_filesz)
            so_morph_guard(s.base + ph[i].p_vaddr, (size_t)ph[i].p_filesz);
#endif

    /* The protection of each page: the union of the flags of its
     * segments. PT_GNU_RELRO is read-only after the relocations. */
    if (!(prot = calloc((size_t)(total / page), 1))) {
        fail(&s.l, "no memory");
        goto out;
    }
    for (i = 0; i < eh->e_phnum; i++) {
        uint64_t a, b;
        unsigned char p = 0;
        if (ph[i].p_type != BCN_PT_LOAD || !ph[i].p_memsz)
            continue;
        if (ph[i].p_flags & BCN_PF_R)
            p |= PROT_READ;
        if (ph[i].p_flags & BCN_PF_W)
            p |= PROT_WRITE;
        if (ph[i].p_flags & BCN_PF_X)
            p |= PROT_EXEC;
        a = (ph[i].p_vaddr & ~(page - 1)) - s.lo;
        b = ((ph[i].p_vaddr + ph[i].p_memsz + page - 1) & ~(page - 1)) - s.lo;
        for (; a < b; a += page)
            prot[a / page] |= p;
    }
    if (relrop && relrop->p_memsz) {
        uint64_t a = (relrop->p_vaddr & ~(page - 1)) - s.lo;
        uint64_t b = ((relrop->p_vaddr + relrop->p_memsz) & ~(page - 1)) - s.lo;
        /* Only the pages that RELRO covers completely. */
        if (relrop->p_vaddr & (page - 1))
            a += page;
        for (; a < b; a += page)
            prot[a / page] &= (unsigned char)~PROT_WRITE;
    }
    for (j = 0; j < total / page;) {
        size_t k = j;
        while (k < total / page && prot[k] == prot[j])
            k++;
        if (mprotect((uint8_t *)map + j * page, (k - j) * page, prot[j])) {
            fail(&s.l, "the pages of the library cannot get their protection: %s", strerror(errno));
            goto out;
        }
        j = k;
    }

    /* The globals, for bcn_symbol(). */
    {
        size_t n = 0, chars = 0;
        char *p;
        for (j = 1; j < s.nsyms; j++) {
            int bind = s.syms[j].st_info >> 4;
            const char *name = so_name(&s, j);
            if ((bind == BCN_STB_GLOBAL || bind == BCN_STB_WEAK) &&
                s.syms[j].st_shndx != BCN_SHN_UNDEF && name && *name) {
                n++;
                chars += strlen(name) + 1;
            }
        }
        m->globals = calloc(n ? n : 1, sizeof(*m->globals));
        m->names = malloc(chars ? chars : 1);
        if (!m->globals || !m->names) {
            fail(&s.l, "no memory");
            goto out;
        }
        p = m->names;
        for (j = 1; j < s.nsyms; j++) {
            int bind = s.syms[j].st_info >> 4;
            const char *name = so_name(&s, j);
            uintptr_t a;
            size_t len;
            if (!((bind == BCN_STB_GLOBAL || bind == BCN_STB_WEAK) &&
                  s.syms[j].st_shndx != BCN_SHN_UNDEF && name && *name))
                continue;
            len = strlen(name) + 1;
            a = (uintptr_t)(s.base + s.syms[j].st_value);
            if ((s.syms[j].st_info & 15) == BCN_STT_TLS)
                a = (uintptr_t)(beam_com_nif_tls + s.l.tls_off + s.syms[j].st_value);
            memcpy(p, name, len);
            m->globals[m->nglobals].name = p;
            m->globals[m->nglobals].addr = a;
            m->nglobals++;
            p += len;
        }
        qsort(m->globals, m->nglobals, sizeof(*m->globals), cmp_global);
    }

    /* The unwind table: .eh_frame_hdr gives the start of .eh_frame, and
     * the terminator of crtend ends it. */
    if (bcn_unwind && ehfp && ehfp->p_memsz >= 8 && so_in(&s, ehfp->p_vaddr, 8)) {
        const uint8_t *hdr = s.base + ehfp->p_vaddr, *ef;
        uint64_t efv;
        size_t n, k;
        uintptr_t *fdes;
        int32_t rel;
        if (hdr[0] != 1 || hdr[1] != 0x1b) {
            fail(&s.l, "the unwind table header (.eh_frame_hdr) has a form that the loader does not read");
            goto out;
        }
        memcpy(&rel, hdr + 4, 4);
        ef = hdr + 4 + rel;
        efv = (uint64_t)(ef - s.base);
        if (!so_in(&s, efv, 4)) {
            fail(&s.l, "the unwind table (.eh_frame) is outside the library");
            goto out;
        }
        if (!eh_frame_walk(ef, (size_t)(s.hi - efv), NULL, &n)) {
            fail(&s.l, "the unwind table (.eh_frame) is broken");
            goto out;
        }
        if (!(fdes = malloc((n + 1) * sizeof(*fdes)))) {
            fail(&s.l, "no memory");
            goto out;
        }
        m->fdes = fdes;
        eh_frame_walk(ef, (size_t)(s.hi - efv), fdes, &n);
        for (k = 0; k < n; k++) {
            fdes[k] += (uintptr_t)ef;
            __unw_add_dynamic_fde(fdes[k]);
        }
        m->nfdes = n;
    }

    if (s.l.tls_size && !tls_install(&s.l))
        goto out;

    if (bcn_constructors) {
        static char *argv[] = { NULL };
        if (init) {
            uintptr_t f = (uintptr_t)(s.base + init);
            if (!so_init_ok(&s, f, ph, eh->e_phnum)) {
                fail(&s.l, "DT_INIT is outside the code of the library");
                goto out;
            }
            ((bcn_so_init_fn)f)(0, argv, environ);
        }
        if (init_array && init_arraysz) {
            const uintptr_t *f;
            if (!so_in(&s, init_array, init_arraysz)) {
                fail(&s.l, "DT_INIT_ARRAY is outside the library");
                goto out;
            }
            f = (const uintptr_t *)(s.base + init_array);
            for (j = 0; j < init_arraysz / sizeof(*f); j++) {
                if (!f[j] || f[j] == (uintptr_t)-1)
                    continue;
                if (!so_init_ok(&s, f[j], ph, eh->e_phnum)) {
                    fail(&s.l, "a constructor is outside the code of the library");
                    goto out;
                }
                ((bcn_so_init_fn)f[j])(0, argv, environ);
            }
        }
    }
    if (s.l.tls_size)
        tls_write_threads(&s.l, 1);
    ok = 1;
out:
    free(prot);
    free(s.stub_of);
    free(s.l.tls_image);
    free(s.l.seen);
    if (!ok) {
        free_module(m);
        return NULL;
    }
    return m;
}

#else /* not x86_64 or aarch64 */

static int bcn_is_so(const uint8_t *bytes, size_t size)
{
    (void)bytes, (void)size;
    return 0;
}

struct bcn_module *bcn_load_so(const uint8_t *bytes, size_t size, bcn_lookup_fn lookup,
                               char *error, size_t errsize)
{
    (void)bytes, (void)size, (void)lookup;
    snprintf(error, errsize, "a shared object of Linux loads only on x86_64 and aarch64");
    return NULL;
}

#endif
