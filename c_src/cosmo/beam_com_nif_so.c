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
 *   - The C library, libm, libpthread, libdl, librt and the unwinder
 *     (libgcc_s) are the program: the table of the program has their
 *     functions. Each other library that the library needs must be in its
 *     folder, and loads before it (so_needed()).
 *
 * On aarch64, Linux and Windows only: the code of aarch64 for Linux uses
 * x18, which macOS can change at any time. The code also uses x28, where
 * Cosmopolitan keeps its thread pointer. So each call of the library into
 * the program goes through a stub and bcn_so_tramp, which give x28 the
 * thread pointer of the program and put back the x28 of the library. The
 * thread pointer comes from its copy (C73 of docs/UPSTREAM.md): tpidr_el0
 * on Linux. A call of the program into the library needs nothing on
 * Linux: x28 is a register that a call keeps. The library reaches its
 * thread-local data with TLS descriptors (bcn_tlsdesc) and tpidr_el0. On
 * Windows, Windows keeps the TEB in x18: see "Windows on ARM64" below.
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
#define BCN_DT_RPATH 15
#define BCN_DT_RUNPATH 29
#define BCN_DT_FLAGS 30
#define BCN_DT_GNU_HASH 0x6ffffef5
#define BCN_DT_VERSYM 0x6ffffff0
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
#define R_AARCH64_IRELATIVE 1032

#define BCN_STT_NOTYPE 0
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
#include <ftw.h>
#include <stddef.h>
#include <poll.h>
#include <regex.h>
#include <signal.h>
#include <ucontext.h>
#include <fcntl.h>
#include <sched.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/random.h>
#include <sys/uio.h>
#include <termios.h>
#include <stdarg.h>
#include <stdatomic.h>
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

/* The lock of the loads of libraries: load_nif/2 (load_once() of
 * beam_com_nif.c) and dlopen(). It is recursive: a constructor can call
 * dlopen() while its library loads. */
static pthread_mutex_t bcn_so_lock = PTHREAD_RECURSIVE_MUTEX_INITIALIZER_NP;

/* The error of the last failed dl function of this thread, for
 * dlerror(). */
static _Thread_local char bcn_dl_error[600];
static _Thread_local int bcn_dl_error_set;

static void *bcn_dl_fail(const char *fmt, ...)
{
    va_list va;
    va_start(va, fmt);
    vsnprintf(bcn_dl_error, sizeof(bcn_dl_error), fmt, va);
    va_end(va);
    bcn_dl_error_set = 1;
    return NULL;
}

static void *bcn_so_dlopen_file(const char *path, int flags);
static int bcn_so_dl_handle(void *h);
struct bcn_dl_info;
static int bcn_so_dladdr(const void *addr, struct bcn_dl_info *info);

/* dlopen(), dlsym() and dlerror() of a library. dlopen(NULL) gives the
 * program, whose dlsym() gives the functions enif_* (the NIFs of Rustler
 * find them with dlsym()). RTLD_DEFAULT is 0 in musl and glibc.
 * dlopen(PATH) loads a shared object of Linux with this loader
 * (bcn_so_dlopen_file()): libpdfium.so of ex_pdfium, for example. */
static void *bcn_so_dlopen(const char *path, int flags)
{
    return path ? bcn_so_dlopen_file(path, flags) : &bcn_so_self;
}

#if defined(__aarch64__)
static void *so_dlstub(void *target, const char *name);
static void *so_a64_shim(const char *name);
static void *so_enter(void *target);
#else
/* The functions of the library need no enter stub (Windows on ARM64). */
#define so_enter(f) ((void *)(f))
#endif

static void *bcn_so_dlsym(void *h, const char *name)
{
    /* A library of dlopen(): its names, then the names of the libraries
     * that it needs. Its functions run with the registers of the
     * library, so they need no stub. */
    if (h && h != &bcn_so_self && h != (void *)-1) {
        struct bcn_module *m = h;
        size_t i;
        void *a;
        if (!name || !bcn_so_dl_handle(h))
            return bcn_dl_fail("dlsym: the handle is not a library of dlopen()");
        if ((a = bcn_symbol(m, name)))
            return a;
        for (i = 0; i < m->ndeps; i++)
            if (m->deps[i] && (a = bcn_symbol(m->deps[i], name)))
                return a;
        return bcn_dl_fail("undefined symbol: %.200s", name);
    }
    /* The program (dlopen(NULL), or RTLD_DEFAULT): the functions enif_*.
     * RTLD_NEXT (-1) gives nothing. */
    if ((h && h != &bcn_so_self) || !name || strncmp(name, "enif_", 5) || !bcn_so_lookup)
        return NULL;
#if defined(__aarch64__)
    {
        void *w = so_a64_shim(name);
        return so_dlstub(w ? w : bcn_so_lookup(name), name);
    }
#else
    return bcn_so_lookup(name);
#endif
}

static char *bcn_so_dlerror(void)
{
    if (!bcn_dl_error_set)
        return NULL;
    bcn_dl_error_set = 0;
    return bcn_dl_error;
}

static int bcn_so_dlclose(void *h)
{
    return h == &bcn_so_self ? 0 : -1;
}

/* An error number of Linux (beam_rs___errno_location() gives them to a
 * library) as the number of this system. */
static int bcn_so_host_errno(int linux)
{
    size_t i;
    for (i = 0; i < sizeof(errno_map) / sizeof(errno_map[0]); i++)
        if (errno_map[i].linux == linux)
            return *errno_map[i].host;
    return linux;
}

/* strerror() of a library: the text of the error of this system. */
static char *bcn_so_strerror(int e)
{
    return strerror(bcn_so_host_errno(e));
}

/* __xpg_strerror_r() of glibc and strerror_r() of musl (POSIX): 0, or
 * ERANGE (34 on Linux) with the start of the text. The strerror_r() of
 * Cosmopolitan has these results, but its __xpg_strerror_r() gives the
 * text (GNU). Rust std calls __xpg_strerror_r(), and panics when the
 * result is not 0. */
static int bcn_so_xpg_strerror_r(int e, char *buf, size_t size)
{
    const char *text = strerror(bcn_so_host_errno(e));
    size_t n = strlen(text);
    if (!size)
        return 34;
    if (n >= size) {
        memcpy(buf, text, size - 1);
        buf[size - 1] = '\0';
        return 34;
    }
    memcpy(buf, text, n + 1);
    return 0;
}

/* strerror_r() of glibc (GNU, as libstdc++ and C with _GNU_SOURCE call
 * it): the text. */
static char *bcn_so_gnu_strerror_r(int e, char *buf, size_t size)
{
    (void)buf, (void)size;
    return strerror(bcn_so_host_errno(e));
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

static int bcn_ep_copied(int fd, int fd2);

/* fcntl() and fcntl64() of glibc and musl: the commands, the lock types
 * and the flags of Linux. struct flock of Linux has the layout of
 * Cosmopolitan; l_type has other numbers. */
static int bcn_so_fcntl(int fd, int cmd, uintptr_t arg)
{
    struct flock *l = (struct flock *)arg, h;
    int r;
    switch (cmd) {
    case 0: /* F_DUPFD */
        r = bcn_ep_copied(fd, fcntl(fd, F_DUPFD, (int)arg));
        break;
    case 1030: /* F_DUPFD_CLOEXEC */
        r = bcn_ep_copied(fd, fcntl(fd, F_DUPFD_CLOEXEC, (int)arg));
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

static void *bcn_res_mremap(void *old, size_t oldsize, size_t size, int flags);

/* mremap(): MREMAP_MAYMOVE (1) of Linux. Outside Linux, it fails, and
 * the code of SQLite (for example) maps the file again. */
static void *bcn_so_mremap(void *old, size_t oldsize, size_t size, int flags, ...)
{
    void *r;
    if (flags & ~1) {
        set_linux_errno(22);
        return MAP_FAILED;
    }
    if (!(r = bcn_res_mremap(old, oldsize, size, flags)))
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

/* setbuf(): the buffer of a library has BUFSIZ bytes of its headers, 1024
 * in musl and 8192 in glibc. BUFSIZ of Cosmopolitan is 4096. */
static void bcn_so_setbuf(FILE *f, char *buf)
{
    setvbuf(f, buf, buf ? _IOFBF : _IONBF, 1024);
}

/*
 * The signals of a library of Linux: the numbers, the flags and the masks
 * of Linux. Cosmopolitan has other numbers for some signals on some
 * systems. A handler of the library runs through so_sig_entry(), which
 * gives it the number of Linux, through an enter stub on Windows.
 */
struct bcn_linux_sigaction {
    void *handler;
    uint64_t mask[16];
    int flags;
    void (*restorer)(void);
};

/* The number of Cosmopolitan of the signal S of Linux, or -1. */
static int so_sig(int s)
{
    int c;
    switch (s) {
    case 1: c = SIGHUP; break;
    case 2: c = SIGINT; break;
    case 3: c = SIGQUIT; break;
    case 4: c = SIGILL; break;
    case 5: c = SIGTRAP; break;
    case 6: c = SIGABRT; break;
    case 7: c = SIGBUS; break;
    case 8: c = SIGFPE; break;
    case 9: c = SIGKILL; break;
    case 10: c = SIGUSR1; break;
    case 11: c = SIGSEGV; break;
    case 12: c = SIGUSR2; break;
    case 13: c = SIGPIPE; break;
    case 14: c = SIGALRM; break;
    case 15: c = SIGTERM; break;
    case 16: c = SIGSTKFLT; break;
    case 17: c = SIGCHLD; break;
    case 18: c = SIGCONT; break;
    case 19: c = SIGSTOP; break;
    case 20: c = SIGTSTP; break;
    case 21: c = SIGTTIN; break;
    case 22: c = SIGTTOU; break;
    case 23: c = SIGURG; break;
    case 24: c = SIGXCPU; break;
    case 25: c = SIGXFSZ; break;
    case 26: c = SIGVTALRM; break;
    case 27: c = SIGPROF; break;
    case 28: c = SIGWINCH; break;
    case 29: c = SIGIO; break;
    case 30: c = SIGPWR; break;
    case 31: c = SIGSYS; break;
    default:
        /* The real-time signals: 32 to 64 on Linux. */
        c = s >= 32 && s <= 64 && SIGRTMIN > 0 && SIGRTMIN + (s - 32) <= SIGRTMAX ? SIGRTMIN + (s - 32)
                                                                                 : -1;
    }
    return c > 0 && c <= 64 ? c : -1;
}

/* The number of Linux of the signal C of Cosmopolitan. */
static int so_sig_linux(int c)
{
    int s;
    for (s = 1; s <= 64; s++)
        if (so_sig(s) == c)
            return s;
    return c;
}

/* The flags of Cosmopolitan of the flags F of Linux, with no SA_SIGINFO. */
static uint64_t so_sa_flags(int f)
{
    uint64_t c = 0;
    if (f & 0x1)
        c |= SA_NOCLDSTOP;
    if (f & 0x2)
        c |= SA_NOCLDWAIT;
    if (f & 0x08000000)
        c |= SA_ONSTACK;
    if (f & 0x10000000)
        c |= SA_RESTART;
    if (f & 0x40000000)
        c |= SA_NODEFER;
    if (f & 0x80000000u)
        c |= SA_RESETHAND;
    return c;
}

/* The flags of Linux of the flags C of Cosmopolitan. */
static int so_sa_linux(uint64_t c)
{
    int f = 0;
    if (c & SA_NOCLDSTOP)
        f |= 0x1;
    if (c & SA_NOCLDWAIT)
        f |= 0x2;
    if (c & SA_SIGINFO)
        f |= 0x4;
    if (c & SA_ONSTACK)
        f |= 0x08000000;
    if (c & SA_RESTART)
        f |= 0x10000000;
    if (c & SA_NODEFER)
        f |= 0x40000000;
    if (c & SA_RESETHAND)
        f |= (int)0x80000000u;
    return f;
}

/* A set of signals of Cosmopolitan of the set of Linux L (128 bytes). */
static void so_sigset(sigset_t *c, const uint64_t *l)
{
    int s, cs;
    sigemptyset(c);
    for (s = 1; s <= 64; s++)
        if ((l[(s - 1) / 64] >> ((s - 1) % 64) & 1) && (cs = so_sig(s)) > 0)
            sigaddset(c, cs);
}

/* The set of Linux L (128 bytes) of a set of signals C of Cosmopolitan. */
static void so_sigset_linux(uint64_t *l, const sigset_t *c)
{
    int s, cs;
    memset(l, 0, 128);
    for (s = 1; s <= 64; s++)
        if ((cs = so_sig(s)) > 0 && sigismember(c, cs) == 1)
            l[(s - 1) / 64] |= 1ull << ((s - 1) % 64);
}

/* For each signal of Cosmopolitan with a handler of a library: the
 * function to call (an enter stub on Windows), the handler of the
 * library, and its flags of Linux. */
static void *_Atomic bcn_so_sigcall[65];
static void *bcn_so_sighand[65];
static int bcn_so_sigflags[65];
static pthread_mutex_t bcn_so_sig_lock = PTHREAD_MUTEX_INITIALIZER;

/*
 * The raw system calls of Linux (docs/NIFS.md, "Raw system calls of
 * Linux"). Some libraries make the system calls of Linux themselves, with
 * the instruction syscall (x86_64) or svc #0 (aarch64): the backend
 * linux_raw of rustix (wasmtime, async-io, crossterm, fs4), and others.
 * The loader does not see these calls, and on another system the same
 * numbers are other system calls. So off Linux, the loader changes each
 * such instruction of the library (so_raw_scan()). On x86_64, it becomes
 * ud2: so_sig_entry() gets the SIGILL, runs the call with the functions
 * of the program (so_raw_call()), puts the result of Linux in the
 * register of the result, and goes to the next instruction. On aarch64,
 * it becomes a branch to a stub that calls so_raw_call() with no signal
 * (BCN_RAW_STUB). A call that the loader does not know gives -ENOSYS.
 * BEAM_COM_NIF_SYSCALL=trap does it also on Linux (for the tests), and
 * BEAM_COM_NIF_SYSCALL=0 never.
 */
struct so_raw_tab {
    size_t n;
    uintptr_t a[];
};
/* The addresses of the changed instructions of all the libraries, in
 * order. A change makes a new table: a handler can read the old one, so
 * the old one stays. */
static struct so_raw_tab *_Atomic so_raw_sites;
static pthread_mutex_t so_raw_lock = PTHREAD_MUTEX_INITIALIZER;
/* The handler of SIGILL before so_raw_install(), and 1 after it. */
static struct sigaction so_raw_prev;
static _Atomic int so_raw_on;

static int so_raw_wanted(void)
{
    const char *e = getenv("BEAM_COM_NIF_SYSCALL");
    if (e && !strcmp(e, "trap"))
        return 1;
    if (e && !strcmp(e, "0"))
        return 0;
    return !IsLinux();
}

static int so_raw_cmp(const void *a, const void *b)
{
    uintptr_t x = *(const uintptr_t *)a, y = *(const uintptr_t *)b;
    return x < y ? -1 : x > y;
}

static int so_raw_in(const struct so_raw_tab *t, const uintptr_t *a, size_t n, uintptr_t pc)
{
    size_t lo = 0, hi = t ? t->n : n;
    const uintptr_t *v = t ? t->a : a;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (v[mid] == pc)
            return 1;
        if (v[mid] < pc)
            lo = mid + 1;
        else
            hi = mid;
    }
    return 0;
}

/* Adds (ADD 1) or removes (ADD 0) the N addresses A, in order. */
static int so_raw_publish(const uintptr_t *a, size_t n, int add)
{
    struct so_raw_tab *old, *t;
    size_t i, k = 0, on;
    if (!n)
        return 1;
    pthread_mutex_lock(&so_raw_lock);
    old = atomic_load(&so_raw_sites);
    on = old ? old->n : 0;
    if (!(t = malloc(sizeof(*t) + (on + (add ? n : 0)) * sizeof(uintptr_t)))) {
        pthread_mutex_unlock(&so_raw_lock);
        return 0;
    }
    for (i = 0; i < on; i++)
        if (add || !so_raw_in(NULL, a, n, old->a[i]))
            t->a[k++] = old->a[i];
    if (add)
        for (i = 0; i < n; i++)
            t->a[k++] = a[i];
    t->n = k;
    qsort(t->a, k, sizeof(uintptr_t), so_raw_cmp);
    atomic_store_explicit(&so_raw_sites, t, memory_order_release);
    pthread_mutex_unlock(&so_raw_lock);
    return 1;
}

/* The calls of Linux that so_raw_call() runs. */
enum {
    SO_RAW_NONE, SO_RAW_READ, SO_RAW_WRITE, SO_RAW_CLOSE, SO_RAW_GETPID, SO_RAW_GETTID,
    SO_RAW_LSEEK, SO_RAW_PREAD, SO_RAW_PWRITE, SO_RAW_READV, SO_RAW_WRITEV, SO_RAW_FSTAT,
    SO_RAW_STAT, SO_RAW_LSTAT, SO_RAW_FSTATAT, SO_RAW_STATX, SO_RAW_OPEN, SO_RAW_OPENAT,
    SO_RAW_MKDIR, SO_RAW_MKDIRAT, SO_RAW_UNLINK, SO_RAW_RMDIR, SO_RAW_UNLINKAT, SO_RAW_RENAME,
    SO_RAW_RENAMEAT, SO_RAW_RENAMEAT2, SO_RAW_ACCESS, SO_RAW_FACCESSAT, SO_RAW_FACCESSAT2,
    SO_RAW_FCNTL, SO_RAW_FLOCK, SO_RAW_FSYNC, SO_RAW_FDATASYNC, SO_RAW_FTRUNCATE,
    SO_RAW_FALLOCATE, SO_RAW_IOCTL, SO_RAW_PIPE, SO_RAW_PIPE2, SO_RAW_DUP, SO_RAW_DUP3,
    SO_RAW_GETRANDOM, SO_RAW_CLOCK_GETTIME, SO_RAW_GETUID, SO_RAW_GETEUID, SO_RAW_GETGID,
    SO_RAW_GETEGID, SO_RAW_XATTR, SO_RAW_SCHED_YIELD, SO_RAW_GETCWD, SO_RAW_EPOLL_CREATE,
    SO_RAW_EPOLL_CREATE1, SO_RAW_EPOLL_CTL, SO_RAW_EPOLL_WAIT, SO_RAW_EPOLL_PWAIT,
    SO_RAW_EVENTFD, SO_RAW_EVENTFD2, SO_RAW_MMAP, SO_RAW_MUNMAP, SO_RAW_MPROTECT, SO_RAW_MADVISE,
    SO_RAW_MREMAP, SO_RAW_SYSCALL, SO_RAW_SOCKET, SO_RAW_CONNECT, SO_RAW_ACCEPT, SO_RAW_ACCEPT4,
    SO_RAW_SENDTO, SO_RAW_RECVFROM, SO_RAW_SENDMSG, SO_RAW_RECVMSG, SO_RAW_SHUTDOWN, SO_RAW_BIND,
    SO_RAW_LISTEN, SO_RAW_GETSOCKNAME, SO_RAW_GETPEERNAME, SO_RAW_SOCKETPAIR, SO_RAW_SETSOCKOPT,
    SO_RAW_GETSOCKOPT, SO_RAW_POLL, SO_RAW_PPOLL,
};

/* The number of the call of the system call NR of Linux. */
static int so_raw_op(long nr)
{
#if defined(__x86_64__)
    switch (nr) {
    case 0: return SO_RAW_READ;
    case 1: return SO_RAW_WRITE;
    case 2: return SO_RAW_OPEN;
    case 3: return SO_RAW_CLOSE;
    case 4: return SO_RAW_STAT;
    case 5: return SO_RAW_FSTAT;
    case 6: return SO_RAW_LSTAT;
    case 8: return SO_RAW_LSEEK;
    case 9: return SO_RAW_MMAP;
    case 10: return SO_RAW_MPROTECT;
    case 11: return SO_RAW_MUNMAP;
    case 16: return SO_RAW_IOCTL;
    case 17: return SO_RAW_PREAD;
    case 18: return SO_RAW_PWRITE;
    case 19: return SO_RAW_READV;
    case 20: return SO_RAW_WRITEV;
    case 21: return SO_RAW_ACCESS;
    case 22: return SO_RAW_PIPE;
    case 24: return SO_RAW_SCHED_YIELD;
    case 25: return SO_RAW_MREMAP;
    case 28: return SO_RAW_MADVISE;
    case 32: return SO_RAW_DUP;
    case 39: return SO_RAW_GETPID;
    case 72: return SO_RAW_FCNTL;
    case 73: return SO_RAW_FLOCK;
    case 74: return SO_RAW_FSYNC;
    case 75: return SO_RAW_FDATASYNC;
    case 77: return SO_RAW_FTRUNCATE;
    case 79: return SO_RAW_GETCWD;
    case 82: return SO_RAW_RENAME;
    case 83: return SO_RAW_MKDIR;
    case 84: return SO_RAW_RMDIR;
    case 87: return SO_RAW_UNLINK;
    case 102: return SO_RAW_GETUID;
    case 104: return SO_RAW_GETGID;
    case 107: return SO_RAW_GETEUID;
    case 108: return SO_RAW_GETEGID;
    case 186: return SO_RAW_GETTID;
    case 213: return SO_RAW_EPOLL_CREATE;
    case 228: return SO_RAW_CLOCK_GETTIME;
    case 232: return SO_RAW_EPOLL_WAIT;
    case 233: return SO_RAW_EPOLL_CTL;
    case 281: return SO_RAW_EPOLL_PWAIT;
    case 284: return SO_RAW_EVENTFD;
    case 290: return SO_RAW_EVENTFD2;
    case 202: return SO_RAW_SYSCALL; /* futex */
    case 324: return SO_RAW_SYSCALL; /* membarrier */
    case 41: return SO_RAW_SOCKET;
    case 42: return SO_RAW_CONNECT;
    case 43: return SO_RAW_ACCEPT;
    case 288: return SO_RAW_ACCEPT4;
    case 44: return SO_RAW_SENDTO;
    case 45: return SO_RAW_RECVFROM;
    case 46: return SO_RAW_SENDMSG;
    case 47: return SO_RAW_RECVMSG;
    case 48: return SO_RAW_SHUTDOWN;
    case 49: return SO_RAW_BIND;
    case 50: return SO_RAW_LISTEN;
    case 51: return SO_RAW_GETSOCKNAME;
    case 52: return SO_RAW_GETPEERNAME;
    case 53: return SO_RAW_SOCKETPAIR;
    case 54: return SO_RAW_SETSOCKOPT;
    case 55: return SO_RAW_GETSOCKOPT;
    case 7: return SO_RAW_POLL;
    case 271: return SO_RAW_PPOLL;
    case 291: return SO_RAW_EPOLL_CREATE1;
    case 257: return SO_RAW_OPENAT;
    case 258: return SO_RAW_MKDIRAT;
    case 262: return SO_RAW_FSTATAT;
    case 263: return SO_RAW_UNLINKAT;
    case 264: return SO_RAW_RENAMEAT;
    case 269: return SO_RAW_FACCESSAT;
    case 285: return SO_RAW_FALLOCATE;
    case 292: return SO_RAW_DUP3;
    case 293: return SO_RAW_PIPE2;
    case 316: return SO_RAW_RENAMEAT2;
    case 318: return SO_RAW_GETRANDOM;
    case 332: return SO_RAW_STATX;
    case 439: return SO_RAW_FACCESSAT2;
    }
    if (nr >= 188 && nr <= 199) /* setxattr to fremovexattr */
        return SO_RAW_XATTR;
#else
    switch (nr) {
    case 19: return SO_RAW_EVENTFD2;
    case 98: return SO_RAW_SYSCALL; /* futex */
    case 283: return SO_RAW_SYSCALL; /* membarrier */
    case 198: return SO_RAW_SOCKET;
    case 199: return SO_RAW_SOCKETPAIR;
    case 200: return SO_RAW_BIND;
    case 201: return SO_RAW_LISTEN;
    case 202: return SO_RAW_ACCEPT;
    case 203: return SO_RAW_CONNECT;
    case 204: return SO_RAW_GETSOCKNAME;
    case 205: return SO_RAW_GETPEERNAME;
    case 206: return SO_RAW_SENDTO;
    case 207: return SO_RAW_RECVFROM;
    case 208: return SO_RAW_SETSOCKOPT;
    case 209: return SO_RAW_GETSOCKOPT;
    case 210: return SO_RAW_SHUTDOWN;
    case 211: return SO_RAW_SENDMSG;
    case 212: return SO_RAW_RECVMSG;
    case 242: return SO_RAW_ACCEPT4;
    case 73: return SO_RAW_PPOLL;
    case 20: return SO_RAW_EPOLL_CREATE1;
    case 21: return SO_RAW_EPOLL_CTL;
    case 22: return SO_RAW_EPOLL_PWAIT;
    case 17: return SO_RAW_GETCWD;
    case 23: return SO_RAW_DUP;
    case 24: return SO_RAW_DUP3;
    case 25: return SO_RAW_FCNTL;
    case 29: return SO_RAW_IOCTL;
    case 32: return SO_RAW_FLOCK;
    case 34: return SO_RAW_MKDIRAT;
    case 35: return SO_RAW_UNLINKAT;
    case 38: return SO_RAW_RENAMEAT;
    case 46: return SO_RAW_FTRUNCATE;
    case 47: return SO_RAW_FALLOCATE;
    case 48: return SO_RAW_FACCESSAT;
    case 56: return SO_RAW_OPENAT;
    case 57: return SO_RAW_CLOSE;
    case 59: return SO_RAW_PIPE2;
    case 62: return SO_RAW_LSEEK;
    case 63: return SO_RAW_READ;
    case 64: return SO_RAW_WRITE;
    case 65: return SO_RAW_READV;
    case 66: return SO_RAW_WRITEV;
    case 67: return SO_RAW_PREAD;
    case 68: return SO_RAW_PWRITE;
    case 79: return SO_RAW_FSTATAT;
    case 80: return SO_RAW_FSTAT;
    case 82: return SO_RAW_FSYNC;
    case 83: return SO_RAW_FDATASYNC;
    case 113: return SO_RAW_CLOCK_GETTIME;
    case 124: return SO_RAW_SCHED_YIELD;
    case 172: return SO_RAW_GETPID;
    case 174: return SO_RAW_GETUID;
    case 175: return SO_RAW_GETEUID;
    case 176: return SO_RAW_GETGID;
    case 177: return SO_RAW_GETEGID;
    case 178: return SO_RAW_GETTID;
    case 215: return SO_RAW_MUNMAP;
    case 216: return SO_RAW_MREMAP;
    case 222: return SO_RAW_MMAP;
    case 226: return SO_RAW_MPROTECT;
    case 233: return SO_RAW_MADVISE;
    case 276: return SO_RAW_RENAMEAT2;
    case 278: return SO_RAW_GETRANDOM;
    case 291: return SO_RAW_STATX;
    case 439: return SO_RAW_FACCESSAT2;
    }
    if (nr >= 5 && nr <= 16) /* setxattr to fremovexattr */
        return SO_RAW_XATTR;
#endif
    return SO_RAW_NONE;
}

int gettid(void); /* not in each set of headers of the tests */

/* The shims of beam_com_nif_glibc.c and of this file, below. */
static int bcn_glibc_mkdirat(int dir, const char *path, mode_t mode);
static int bcn_glibc_unlinkat(int dir, const char *path, int flags);
static int bcn_glibc_renameat(int od, const char *op, int nd, const char *np);
static int bcn_glibc_flock(int fd, int op);
static int bcn_glibc_fallocate(int fd, int mode, int64_t off, int64_t n);
static int bcn_glibc_dir(int dir);
static int bcn_glibc_access(const char *path, int mode);
static int bcn_glibc_faccessat(int dir, const char *path, int mode, int flags);
static int bcn_so_fcntl(int fd, int cmd, uintptr_t arg);
static int bcn_glibc_epoll_create(int size);
static int bcn_glibc_epoll_create1(int flags);
static int bcn_glibc_epoll_ctl(int epfd, int op, int fd, void *event);
static int bcn_glibc_epoll_pwait(int epfd, void *events, int max, int timeout,
                                 const void *sigmask);
static int bcn_glibc_eventfd(unsigned initval, int flags);
static ssize_t bcn_ep_read(int fd, void *b, size_t n);
static ssize_t bcn_ep_write(int fd, const void *b, size_t n);
static ssize_t bcn_ep_readv(int fd, const struct iovec *v, int n);
static ssize_t bcn_ep_writev(int fd, const struct iovec *v, int n);
static int bcn_ep_close(int fd);
static int bcn_ep_dup(int fd);
static int bcn_ep_dup3(int fd, int to, int f);
static int bcn_ep_connect(int fd, const struct sockaddr *a, socklen_t al);
static int bcn_ep_accept(int fd, struct sockaddr *a, socklen_t *al);
static int bcn_ep_accept4(int fd, struct sockaddr *a, socklen_t *al, int f);
static ssize_t bcn_ep_send(int fd, const void *b, size_t n, int f);
static ssize_t bcn_ep_recv(int fd, void *b, size_t n, int f);
static ssize_t bcn_ep_sendto(int fd, const void *b, size_t n, int f, const struct sockaddr *a,
                             socklen_t al);
static ssize_t bcn_ep_recvfrom(int fd, void *b, size_t n, int f, struct sockaddr *a, socklen_t *al);
static ssize_t bcn_ep_sendmsg(int fd, const struct msghdr *m, int f);
static ssize_t bcn_ep_recvmsg(int fd, struct msghdr *m, int f);
static int bcn_net_socket(int family, int type, int protocol);
static int bcn_net_bind(int fd, const struct sockaddr *a, socklen_t n);
static int bcn_net_getsockname(int fd, struct sockaddr *a, socklen_t *n);
static int bcn_net_getpeername(int fd, struct sockaddr *a, socklen_t *n);
static int bcn_net_setsockopt(int fd, int level, int opt, const void *v, socklen_t n);
static int bcn_net_getsockopt(int fd, int level, int opt, void *v, socklen_t *n);
static int bcn_net_ppoll(struct pollfd *fds, nfds_t n, const struct timespec *ts, const void *mask);
static int bcn_glibc_socketpair(int d, int type, int p, int sv[2]);
static int bcn_tty_ioctl(int fd, unsigned long req, void *arg, long *r);
static int bcn_glibc_madvise(void *a, size_t n, int advice);
static int bcn_glibc_mprotect(void *a, size_t n, int prot);
static int bcn_glibc_munmap(void *a, size_t n);
static long bcn_glibc_syscall(long n, long a, long b, long c, long d, long e, long f);
static void *bcn_glibc_mmap(void *a, size_t n, int prot, int flags, int fd, long off);
static void *bcn_so_mremap(void *old, size_t oldsize, size_t size, int flags, ...);

/* The flags O_CLOEXEC, O_NONBLOCK and O_DIRECT of Linux (pipe2(), dup3()):
 * the flags of the system, or -1 for another flag. */
static int so_raw_oflags(long f)
{
    int r = 0;
    if (f & ~(0x80000L | 0x800L | 0x4000L))
        return -1;
    if (f & 0x80000)
        r |= O_CLOEXEC;
    if (f & 0x800)
        r |= O_NONBLOCK;
    if (f & 0x4000)
        r |= O_DIRECT;
    return r;
}

/* ioctl(): FIONREAD, FIONBIO, FIOCLEX and FIONCLEX of Linux, and the
 * requests of a terminal (beam_com_nif_tty.c). Another request gives
 * ENOTTY. */
static long so_raw_ioctl(int fd, unsigned long req, void *arg)
{
    long r;
    if (bcn_tty_ioctl(fd, req, arg, &r))
        return r;
    switch (req) {
    case 0x5451: /* FIOCLEX */
        return fcntl(fd, F_SETFD, FD_CLOEXEC);
    case 0x5450: /* FIONCLEX */
        return fcntl(fd, F_SETFD, 0);
    case 0x541b: /* FIONREAD */
        return ioctl(fd, FIONREAD, arg);
    case 0x5421: { /* FIONBIO */
        int fl = fcntl(fd, F_GETFL);
        if (fl < 0)
            return -1;
        return fcntl(fd, F_SETFL, *(const int *)arg ? fl | O_NONBLOCK : fl & ~O_NONBLOCK);
    }
    }
    errno = ENOTTY;
    return -1;
}

/* BEAM_COM_NIF_DEBUG: one line for each number of a call, for its first
 * error. */
static void so_raw_note(long nr, long err)
{
    static _Atomic uint64_t seen[8];
    uint64_t bit;
    if (nr < 0 || nr >= 512)
        return;
    bit = 1ull << (nr % 64);
    if (!(atomic_fetch_or(&seen[nr / 64], bit) & bit))
        fprintf(stderr, "nif_syscall: the raw system call %ld of Linux gives the error %ld%s\n", nr,
                err, err == 38 ? " (ENOSYS)" : "");
}

/* The system call NR of Linux with the arguments A: the result of Linux,
 * a negative number of Linux for an error. The functions of the shims
 * (above) give errno in the numbers of Linux or of the system: with
 * last_errno at -1, beam_rs___errno_location() gives the number of Linux
 * for both (c_src/rust/cosmo_rust.c). */
static long so_raw_run(long nr, const long *a)
{
    long r;
    int fl;
    last_errno = -1;
    switch (so_raw_op(nr)) {
    case SO_RAW_READ: r = bcn_ep_read((int)a[0], (void *)a[1], (size_t)a[2]); break;
    case SO_RAW_WRITE:
        r = bcn_ep_write((int)a[0], (const void *)a[1], (size_t)a[2]);
        break;
    case SO_RAW_CLOSE: r = bcn_ep_close((int)a[0]); break;
    case SO_RAW_GETPID: return getpid();
    case SO_RAW_GETTID: return gettid();
    case SO_RAW_LSEEK: r = lseek((int)a[0], (off_t)a[1], (int)a[2]); break;
    case SO_RAW_PREAD: r = pread((int)a[0], (void *)a[1], (size_t)a[2], (off_t)a[3]); break;
    case SO_RAW_PWRITE:
        r = pwrite((int)a[0], (const void *)a[1], (size_t)a[2], (off_t)a[3]);
        break;
    case SO_RAW_READV: r = bcn_ep_readv((int)a[0], (const struct iovec *)a[1], (int)a[2]); break;
    case SO_RAW_WRITEV:
        r = bcn_ep_writev((int)a[0], (const struct iovec *)a[1], (int)a[2]);
        break;
    case SO_RAW_FSTAT: r = beam_rs_fstat((int)a[0], (struct musl_stat *)a[1]); break;
    case SO_RAW_STAT: r = beam_rs_stat((const char *)a[0], (struct musl_stat *)a[1]); break;
    case SO_RAW_LSTAT: r = beam_rs_lstat((const char *)a[0], (struct musl_stat *)a[1]); break;
    case SO_RAW_FSTATAT:
        r = beam_rs_fstatat((int)a[0], (const char *)a[1], (struct musl_stat *)a[2], (int)a[3]);
        break;
    case SO_RAW_STATX: return -38; /* ENOSYS: rustix then uses newfstatat */
    case SO_RAW_OPEN: r = beam_rs_open((const char *)a[0], (int)a[1], (unsigned)a[2]); break;
    case SO_RAW_OPENAT:
        r = beam_rs_openat((int)a[0], (const char *)a[1], (int)a[2], (unsigned)a[3]);
        break;
    case SO_RAW_MKDIR: r = mkdir((const char *)a[0], (mode_t)a[1]); break;
    case SO_RAW_MKDIRAT:
        r = bcn_glibc_mkdirat((int)a[0], (const char *)a[1], (mode_t)a[2]);
        break;
    case SO_RAW_UNLINK: r = unlink((const char *)a[0]); break;
    case SO_RAW_RMDIR: r = rmdir((const char *)a[0]); break;
    case SO_RAW_UNLINKAT: r = bcn_glibc_unlinkat((int)a[0], (const char *)a[1], (int)a[2]); break;
    case SO_RAW_RENAME: r = rename((const char *)a[0], (const char *)a[1]); break;
    case SO_RAW_RENAMEAT:
        r = bcn_glibc_renameat((int)a[0], (const char *)a[1], (int)a[2], (const char *)a[3]);
        break;
    case SO_RAW_RENAMEAT2:
        /* RENAME_NOREPLACE and the other flags are of Linux only: EINVAL,
         * as for a file system with no support. */
        if (a[4])
            return -22;
        r = bcn_glibc_renameat((int)a[0], (const char *)a[1], (int)a[2], (const char *)a[3]);
        break;
    case SO_RAW_ACCESS: r = bcn_glibc_access((const char *)a[0], (int)a[1]); break;
    case SO_RAW_FACCESSAT:
        r = bcn_glibc_faccessat((int)a[0], (const char *)a[1], (int)a[2], 0);
        break;
    case SO_RAW_FACCESSAT2:
        r = bcn_glibc_faccessat((int)a[0], (const char *)a[1], (int)a[2], (int)a[3]);
        break;
    case SO_RAW_FCNTL: r = bcn_so_fcntl((int)a[0], (int)a[1], (uintptr_t)a[2]); break;
    case SO_RAW_FLOCK: r = bcn_glibc_flock((int)a[0], (int)a[1]); break;
    case SO_RAW_FSYNC: r = fsync((int)a[0]); break;
    case SO_RAW_FDATASYNC: r = fdatasync((int)a[0]); break;
    case SO_RAW_FTRUNCATE: r = ftruncate((int)a[0], (off_t)a[1]); break;
    case SO_RAW_FALLOCATE:
        r = bcn_glibc_fallocate((int)a[0], (int)a[1], (int64_t)a[2], (int64_t)a[3]);
        break;
    case SO_RAW_IOCTL: r = so_raw_ioctl((int)a[0], (unsigned long)a[1], (void *)a[2]); break;
    case SO_RAW_PIPE: r = pipe((int *)a[0]); break;
    case SO_RAW_PIPE2:
        if ((fl = so_raw_oflags(a[1])) < 0)
            return -22;
        r = pipe2((int *)a[0], fl);
        break;
    case SO_RAW_DUP: r = bcn_ep_dup((int)a[0]); break;
    case SO_RAW_DUP3: r = bcn_ep_dup3((int)a[0], (int)a[1], (int)a[2]); break;
    case SO_RAW_GETRANDOM:
        /* GRND_NONBLOCK (1) and GRND_RANDOM (2) */
        r = getrandom((void *)a[0], (size_t)a[1], ((a[2] & 1) ? GRND_NONBLOCK : 0) |
                                                       ((a[2] & 2) ? GRND_RANDOM : 0));
        break;
    case SO_RAW_CLOCK_GETTIME:
        r = beam_rs_clock_gettime((int)a[0], (struct timespec *)a[1]);
        break;
    case SO_RAW_GETUID: return getuid();
    case SO_RAW_GETEUID: return geteuid();
    case SO_RAW_GETGID: return getgid();
    case SO_RAW_GETEGID: return getegid();
    case SO_RAW_XATTR: return -95; /* EOPNOTSUPP: the extended attributes */
    case SO_RAW_SCHED_YIELD: return sched_yield();
    case SO_RAW_GETCWD:
        /* The system call gives the size with the 0 at the end. */
        if (!getcwd((char *)a[0], (size_t)a[1]))
            return -(long)*beam_rs___errno_location();
        return (long)strlen((char *)a[0]) + 1;
    case SO_RAW_EPOLL_CREATE: r = bcn_glibc_epoll_create((int)a[0]); break;
    case SO_RAW_EPOLL_CREATE1: r = bcn_glibc_epoll_create1((int)a[0]); break;
    case SO_RAW_EPOLL_CTL:
        r = bcn_glibc_epoll_ctl((int)a[0], (int)a[1], (int)a[2], (void *)a[3]);
        break;
    case SO_RAW_EPOLL_WAIT:
        r = bcn_glibc_epoll_pwait((int)a[0], (void *)a[1], (int)a[2], (int)a[3], NULL);
        break;
    case SO_RAW_EPOLL_PWAIT:
        r = bcn_glibc_epoll_pwait((int)a[0], (void *)a[1], (int)a[2], (int)a[3],
                                  (const void *)a[4]);
        break;
    case SO_RAW_EVENTFD: r = bcn_glibc_eventfd((unsigned)a[0], 0); break;
    case SO_RAW_EVENTFD2: r = bcn_glibc_eventfd((unsigned)a[0], (int)a[1]); break;
    case SO_RAW_MMAP: {
        /* The flags of Linux (beam_rs_mmap()). PROT_* are the same. */
        void *p = bcn_glibc_mmap((void *)a[0], (size_t)a[1], (int)a[2], (int)a[3], (int)a[4], a[5]);
        if (p == MAP_FAILED)
            return -(long)*beam_rs___errno_location();
        return (long)p;
    }
    case SO_RAW_MUNMAP: r = bcn_glibc_munmap((void *)a[0], (size_t)a[1]); break;
    case SO_RAW_MPROTECT: r = bcn_glibc_mprotect((void *)a[0], (size_t)a[1], (int)a[2]); break;
    case SO_RAW_MADVISE: r = bcn_glibc_madvise((void *)a[0], (size_t)a[1], (int)a[2]); break;
    case SO_RAW_MREMAP: {
        void *p = bcn_so_mremap((void *)a[0], (size_t)a[1], (size_t)a[2], (int)a[3], (void *)a[4]);
        if (p == MAP_FAILED)
            return -(long)*beam_rs___errno_location();
        return (long)p;
    }
    case SO_RAW_SOCKET: r = bcn_net_socket((int)a[0], (int)a[1], (int)a[2]); break;
    case SO_RAW_SOCKETPAIR:
        r = bcn_glibc_socketpair((int)a[0], (int)a[1], (int)a[2], (int *)a[3]);
        break;
    case SO_RAW_BIND: r = bcn_net_bind((int)a[0], (void *)a[1], (socklen_t)a[2]); break;
    case SO_RAW_LISTEN: r = listen((int)a[0], (int)a[1]); break;
    case SO_RAW_SHUTDOWN: r = shutdown((int)a[0], (int)a[1]); break;
    case SO_RAW_CONNECT: r = bcn_ep_connect((int)a[0], (void *)a[1], (socklen_t)a[2]); break;
    case SO_RAW_ACCEPT: r = bcn_ep_accept((int)a[0], (void *)a[1], (void *)a[2]); break;
    case SO_RAW_ACCEPT4:
        r = bcn_ep_accept4((int)a[0], (void *)a[1], (void *)a[2], (int)a[3]);
        break;
    case SO_RAW_GETSOCKNAME: r = bcn_net_getsockname((int)a[0], (void *)a[1], (void *)a[2]); break;
    case SO_RAW_GETPEERNAME: r = bcn_net_getpeername((int)a[0], (void *)a[1], (void *)a[2]); break;
    case SO_RAW_SENDTO:
        r = a[4] ? bcn_ep_sendto((int)a[0], (void *)a[1], (size_t)a[2], (int)a[3], (void *)a[4],
                                 (socklen_t)a[5])
                 : bcn_ep_send((int)a[0], (void *)a[1], (size_t)a[2], (int)a[3]);
        break;
    case SO_RAW_RECVFROM:
        r = a[4] ? bcn_ep_recvfrom((int)a[0], (void *)a[1], (size_t)a[2], (int)a[3], (void *)a[4],
                                   (void *)a[5])
                 : bcn_ep_recv((int)a[0], (void *)a[1], (size_t)a[2], (int)a[3]);
        break;
    case SO_RAW_SENDMSG: r = bcn_ep_sendmsg((int)a[0], (void *)a[1], (int)a[2]); break;
    case SO_RAW_RECVMSG: r = bcn_ep_recvmsg((int)a[0], (void *)a[1], (int)a[2]); break;
    case SO_RAW_SETSOCKOPT:
        r = bcn_net_setsockopt((int)a[0], (int)a[1], (int)a[2], (void *)a[3], (socklen_t)a[4]);
        break;
    case SO_RAW_GETSOCKOPT:
        r = bcn_net_getsockopt((int)a[0], (int)a[1], (int)a[2], (void *)a[3], (void *)a[4]);
        break;
    case SO_RAW_POLL: r = bcn_so_poll((void *)a[0], (nfds_t)a[1], (int)a[2]); break;
    case SO_RAW_PPOLL:
        r = bcn_net_ppoll((void *)a[0], (nfds_t)a[1], (void *)a[2], (void *)a[3]);
        break;
    case SO_RAW_SYSCALL: r = bcn_glibc_syscall(nr, a[0], a[1], a[2], a[3], a[4], a[5]); break;
    default: return -38; /* ENOSYS */
    }
    return r < 0 ? -(long)*beam_rs___errno_location() : r;
}

static long so_raw_call(long nr, const long *a)
{
    long r = so_raw_run(nr, a);
    if (nif_debug && r < 0 && r > -4096)
        so_raw_note(nr, -r);
    return r;
}

/* 1 when the SIGILL of the context CTX comes from a changed instruction:
 * the call runs, and the context goes to the next instruction. */
static int so_raw_trap(void *ctx)
{
    ucontext_t *uc = ctx;
    long a[6], nr, r;
    uintptr_t pc;
    int e;
#if defined(__x86_64__)
    pc = (uintptr_t)uc->uc_mcontext.rip;
#else
    pc = (uintptr_t)uc->uc_mcontext.pc;
#endif
    if (!so_raw_in(atomic_load_explicit(&so_raw_sites, memory_order_acquire), NULL, 0, pc))
        return 0;
    e = errno;
#if defined(__x86_64__)
    nr = (long)uc->uc_mcontext.rax;
    a[0] = (long)uc->uc_mcontext.rdi;
    a[1] = (long)uc->uc_mcontext.rsi;
    a[2] = (long)uc->uc_mcontext.rdx;
    a[3] = (long)uc->uc_mcontext.r10;
    a[4] = (long)uc->uc_mcontext.r8;
    a[5] = (long)uc->uc_mcontext.r9;
    r = so_raw_call(nr, a);
    /* syscall puts the next address in rcx and the flags in r11. */
    uc->uc_mcontext.rax = (uint64_t)r;
    uc->uc_mcontext.rcx = pc + 2;
    uc->uc_mcontext.r11 = uc->uc_mcontext.eflags;
    uc->uc_mcontext.rip = pc + 2;
#else
    nr = (long)uc->uc_mcontext.regs[8];
    for (int i = 0; i < 6; i++)
        a[i] = (long)uc->uc_mcontext.regs[i];
    r = so_raw_call(nr, a);
    uc->uc_mcontext.regs[0] = (uint64_t)r;
    uc->uc_mcontext.pc = pc + 4;
#endif
    errno = e;
    return 1;
}

/* A signal that no handler of a library takes (a SIGILL that is not of a
 * changed instruction, or a SIGBUS): the handler P, which was there before
 * so_raw_install() or so_bus_install(), else the default action when the
 * instruction runs again. */
static void so_sig_entry(int sig, siginfo_t *si, void *ctx);

static void so_sig_chain(const struct sigaction *p, int sig, siginfo_t *si, void *ctx)
{
    if ((p->sa_flags & SA_SIGINFO) && (uintptr_t)p->sa_sigaction > 1 &&
        p->sa_sigaction != so_sig_entry) {
        p->sa_sigaction(sig, si, ctx);
        return;
    }
    if (!(p->sa_flags & SA_SIGINFO) && (uintptr_t)p->sa_handler > 1) {
        p->sa_handler(sig);
        return;
    }
    signal(sig, SIG_DFL);
}

/*
 * The crash signals on Windows. Cosmopolitan makes them in a vectored
 * exception handler, and two things there differ from Linux:
 *
 *   - si_addr of an access violation is the address of the instruction,
 *     and not the address that the instruction used. wasmtime reads
 *     si_addr, and stops the process when it is not in a memory of the
 *     module.
 *   - On arm64 with a CPU that has SVE, the context of the thread has the
 *     flag of the extended state. Cosmopolitan copies only the part of
 *     the context before this state, and NtContinue() then refuses it
 *     (STATUS_INVALID_PARAMETER), so no handler could return.
 *
 * so_win_fault() runs before the handler of Cosmopolitan. It keeps the
 * address for so_sig_entry(), and clears the flag: the return from the
 * signal then does not restore the part of the SVE registers after the
 * first 128 bits. It runs on the thread of the exception, with any value
 * in x28, so it uses no thread-local data.
 */
#include <libc/nt/enum/context.h>
#include <libc/nt/enum/status.h>
#include <libc/nt/signals.h>
#include <libc/nt/struct/context.h>
#include <libc/nt/struct/ntexceptionpointers.h>

#if defined(__x86_64__)
#define BCN_NT_ABI __attribute__((__ms_abi__))
#else
#define BCN_NT_ABI
#endif

static struct {
    _Atomic(uint32_t) tid;
    _Atomic(uintptr_t) pc, addr;
} so_win_faults[256];

/* The thread identifier of Windows, from the TEB. */
static uint32_t so_win_tid(void)
{
    uint32_t t;
#if defined(__x86_64__)
    __asm__("mov %%gs:0x48,%0" : "=r"(t));
#else
    __asm__("ldr %w0,[x18,#0x48]" : "=r"(t));
#endif
    return t;
}

static int32_t BCN_NT_ABI so_win_fault(struct NtExceptionPointers *ep)
{
    uint32_t code = ep->ExceptionRecord->ExceptionCode, t = so_win_tid();
    size_t i = (t >> 2) % (sizeof(so_win_faults) / sizeof(so_win_faults[0]));
    if ((code == kNtStatusAccessViolation || code == kNtStatusInPageError) &&
        ep->ExceptionRecord->NumberParameters >= 2) {
        atomic_store(&so_win_faults[i].tid, t);
        atomic_store(&so_win_faults[i].pc, (uintptr_t)ep->ExceptionRecord->ExceptionAddress);
        atomic_store(&so_win_faults[i].addr, (uintptr_t)ep->ExceptionRecord->ExceptionInformation[1]);
    }
#if defined(__aarch64__)
    ep->ContextRecord->ContextFlags &= ~0x20u; /* CONTEXT_ARM64_XSTATE */
#endif
    return 0; /* EXCEPTION_CONTINUE_SEARCH */
}

static void so_win_fault_install(void)
{
    static atomic_flag done = ATOMIC_FLAG_INIT;
    if (IsWindows() && !atomic_flag_test_and_set(&done))
        AddVectoredExceptionHandler(1, (void *)so_win_fault);
}

static void so_win_fault_addr(siginfo_t *si)
{
    uint32_t t = so_win_tid();
    size_t i = (t >> 2) % (sizeof(so_win_faults) / sizeof(so_win_faults[0]));
    if (atomic_load(&so_win_faults[i].tid) == t &&
        atomic_load(&so_win_faults[i].pc) == (uintptr_t)si->si_addr)
        si->si_addr = (void *)atomic_load(&so_win_faults[i].addr);
}

/*
 * On FreeBSD and macOS, an access to a page that does not permit it gives
 * SIGBUS (BUS_PAGE_FAULT on FreeBSD), and SIGSEGV on Linux. wasmtime has
 * only a handler of SIGSEGV on Linux, and its load outside the memory of
 * a module ended the VM on FreeBSD. So a handler of SIGSEGV of a library
 * also gets SIGBUS there, with the number of SIGSEGV. so_bus_prev is the
 * handler of SIGBUS before that.
 */
static struct sigaction so_bus_prev;
static atomic_int so_bus_on;

static void so_sig_entry(int sig, siginfo_t *si, void *ctx)
{
    void (*h)(int, siginfo_t *, void *) = NULL;
    if (sig == SIGILL && atomic_load(&so_raw_on) && so_raw_trap(ctx))
        return;
    if (sig == SIGBUS && atomic_load(&so_bus_on) && atomic_load(&bcn_so_sigcall[SIGSEGV]))
        sig = SIGSEGV;
    if (sig > 0 && sig <= 64)
        h = (void (*)(int, siginfo_t *, void *))atomic_load(&bcn_so_sigcall[sig]);
    if (h && IsWindows() && (sig == SIGSEGV || sig == SIGBUS))
        so_win_fault_addr(si);
    if (h)
        h(so_sig_linux(sig), si, ctx);
    else if (sig == SIGILL)
        so_sig_chain(&so_raw_prev, sig, si, ctx);
    else if (sig == SIGBUS && atomic_load(&so_bus_on))
        so_sig_chain(&so_bus_prev, sig, si, ctx);
}

/* Makes so_sig_entry() the handler of SIGBUS too, once (under
 * bcn_so_sig_lock). SEGV is its action for SIGSEGV. */
static void so_bus_install(const struct sigaction *segv)
{
    struct sigaction o;
    if (!(IsFreebsd() || IsXnu()) || atomic_load(&so_bus_on) || sigaction(SIGBUS, segv, &o))
        return;
    if (o.sa_sigaction != so_sig_entry)
        so_bus_prev = o;
    atomic_store(&so_bus_on, 1);
}

/* Makes so_sig_entry() the handler of SIGILL, once (under
 * bcn_so_sig_lock). A handler of a library goes to bcn_so_sigcall[], as
 * for the other signals. */
static int so_raw_install(void)
{
    struct sigaction c, o;
    if (atomic_load(&so_raw_on))
        return 1;
    memset(&c, 0, sizeof(c));
    c.sa_sigaction = so_sig_entry;
    c.sa_flags = SA_SIGINFO;
    if (sigaction(SIGILL, &c, &o))
        return 0;
    if (o.sa_sigaction != so_sig_entry)
        so_raw_prev = o;
    atomic_store(&so_raw_on, 1);
    return 1;
}

static int bcn_so_sigaction(int lsig, const struct bcn_linux_sigaction *act,
                            struct bcn_linux_sigaction *old)
{
    struct sigaction c, o;
    void *call = NULL, *prev_call = NULL, *prev_hand = NULL;
    int sig = so_sig(lsig), prev_flags = 0, r;

    if (sig < 0 || lsig == 9 || lsig == 19) { /* SIGKILL and SIGSTOP */
        set_linux_errno(22);
        return -1;
    }
    memset(&c, 0, sizeof(c));
    if (act) {
        so_win_fault_install();
        so_sigset(&c.sa_mask, act->mask);
        c.sa_flags = so_sa_flags(act->flags);
        if (act->handler == (void *)so_sig_entry ||
            ((uintptr_t)act->handler <= 1 && ((sig == SIGILL && atomic_load(&so_raw_on)) ||
                                              (sig == SIGBUS && atomic_load(&so_bus_on))))) {
            /* The handler that sigaction() gave for no handler of a
             * library, or SIG_DFL and SIG_IGN while so_sig_entry() handles
             * the raw system calls or SIGBUS for SIGSEGV: so_sig_entry()
             * stays, with no handler of a library. */
            c.sa_sigaction = so_sig_entry;
            c.sa_flags |= SA_SIGINFO;
        } else if ((uintptr_t)act->handler <= 1) { /* SIG_DFL and SIG_IGN */
            c.sa_handler = (sighandler_t)act->handler;
        } else {
            if (!(call = so_enter(act->handler))) {
                set_linux_errno(12);
                return -1;
            }
            c.sa_sigaction = so_sig_entry;
            c.sa_flags |= SA_SIGINFO;
        }
    }
    pthread_mutex_lock(&bcn_so_sig_lock);
    prev_call = atomic_load(&bcn_so_sigcall[sig]);
    prev_hand = bcn_so_sighand[sig];
    prev_flags = bcn_so_sigflags[sig];
    if (call) {
        bcn_so_sighand[sig] = act->handler;
        bcn_so_sigflags[sig] = act->flags;
        atomic_store(&bcn_so_sigcall[sig], call);
    }
    r = sigaction(sig, act ? &c : NULL, &o);
    if (r) {
        atomic_store(&bcn_so_sigcall[sig], prev_call);
        bcn_so_sighand[sig] = prev_hand;
        bcn_so_sigflags[sig] = prev_flags;
    } else if (act && !call) {
        atomic_store(&bcn_so_sigcall[sig], NULL);
    } else if (call && sig == SIGSEGV) {
        so_bus_install(&c);
    }
    pthread_mutex_unlock(&bcn_so_sig_lock);
    if (r) {
        set_linux_errno(linux_errno(errno));
        return -1;
    }
    if (old) {
        memset(old, 0, sizeof(*old));
        so_sigset_linux(old->mask, &o.sa_mask);
        if (o.sa_sigaction == so_sig_entry && prev_call) {
            old->handler = prev_hand;
            old->flags = prev_flags;
        } else {
            old->handler = (void *)o.sa_handler;
            old->flags = so_sa_linux(o.sa_flags);
        }
    }
    return 0;
}

/* signal() of glibc and musl: SA_RESTART, and the handler stays. */
static void *bcn_so_signal(int lsig, void *h)
{
    struct bcn_linux_sigaction a, o;
    memset(&a, 0, sizeof(a));
    a.handler = h;
    a.flags = 0x10000000;
    if (bcn_so_sigaction(lsig, &a, &o))
        return (void *)-1; /* SIG_ERR */
    return o.handler;
}

static int bcn_so_raise(int lsig)
{
    int sig = so_sig(lsig), r;
    if (sig < 0) {
        set_linux_errno(22);
        return -1;
    }
    if ((r = raise(sig)))
        set_linux_errno(linux_errno(errno));
    return r;
}

static int bcn_so_kill(int pid, int lsig)
{
    int sig = lsig ? so_sig(lsig) : 0, r;
    if (sig < 0) {
        set_linux_errno(22);
        return -1;
    }
    if ((r = kill(pid, sig)))
        set_linux_errno(linux_errno(errno));
    return r;
}

/* The sets of signals of Linux: 128 bytes, a bit for each number. */
static int bcn_so_sigemptyset(uint64_t *set)
{
    memset(set, 0, 128);
    return 0;
}

static int bcn_so_sigfillset(uint64_t *set)
{
    memset(set, 0xff, 128);
    return 0;
}

static int bcn_so_sigaddset(uint64_t *set, int s)
{
    if (s < 1 || s > 64) {
        set_linux_errno(22);
        return -1;
    }
    set[(s - 1) / 64] |= 1ull << ((s - 1) % 64);
    return 0;
}

static int bcn_so_pthread_sigmask(int how, const uint64_t *set, uint64_t *old)
{
    sigset_t c, o;
    int h, r;
    switch (how) {
    case 0: h = SIG_BLOCK; break;
    case 1: h = SIG_UNBLOCK; break;
    case 2: h = SIG_SETMASK; break;
    default: return 22; /* EINVAL of Linux */
    }
    if (set)
        so_sigset(&c, set);
    if ((r = pthread_sigmask(h, set ? &c : NULL, &o)))
        return linux_errno(r);
    if (old)
        so_sigset_linux(old, &o);
    return 0;
}

/* nftw(): the callback of the library gets the struct stat and the types
 * of Linux (FTW_F is 0 on Linux, 1 in Cosmopolitan). A callback of
 * nftw() has no argument of the caller, so the function of the library
 * is in a variable of the thread. */
static _Thread_local int (*bcn_so_nftw_fn)(const char *, const struct musl_stat *, int,
                                           struct FTW *);

static int so_nftw_entry(const char *path, const struct stat *st, int type, struct FTW *ftw)
{
    struct musl_stat m;
    memset(&m, 0, sizeof(m));
    if (st && type != FTW_NS)
        musl_stat(0, st, &m);
    return bcn_so_nftw_fn(path, &m, type - 1, ftw);
}

static int bcn_so_nftw(const char *dir, void *fn, int fds, int flags)
{
    int (*prev)(const char *, const struct musl_stat *, int, struct FTW *) = bcn_so_nftw_fn;
    void *f = so_enter(fn);
    int r;
    if (!f) {
        set_linux_errno(12);
        return -1;
    }
    bcn_so_nftw_fn = (int (*)(const char *, const struct musl_stat *, int, struct FTW *))f;
    r = nftw(dir, so_nftw_entry, fds, flags & (FTW_PHYS | FTW_MOUNT | FTW_DEPTH));
    bcn_so_nftw_fn = prev;
    if (r == -1)
        set_linux_errno(linux_errno(errno));
    return r;
}

#if defined(__x86_64__)
/* The names of setjmp() and longjmp() of glibc and musl. On aarch64, the
 * library has its own copies (so_lib()). */
extern char bcn_c_setjmp[] __asm__("setjmp");
extern char bcn_c_sigsetjmp[] __asm__("sigsetjmp");
extern char bcn_c_longjmp[] __asm__("longjmp");
extern char bcn_c_siglongjmp[] __asm__("siglongjmp");
#endif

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
    { "__xpg_strerror_r", (void *)bcn_so_xpg_strerror_r },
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
#if defined(__x86_64__)
    { "__longjmp_chk", (void *)bcn_c_longjmp },
    { "__sigsetjmp", (void *)bcn_c_sigsetjmp },
    { "_longjmp", (void *)bcn_c_longjmp },
    { "_setjmp", (void *)bcn_c_setjmp },
    { "siglongjmp", (void *)bcn_c_siglongjmp },
    { "sigsetjmp", (void *)bcn_c_sigsetjmp },
#endif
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
    { "kill", (void *)bcn_so_kill },
    { "lseek64", (void *)lseek },
    { "lstat", (void *)beam_rs_lstat },
    { "lstat64", (void *)beam_rs_lstat },
    { "mmap", (void *)bcn_glibc_mmap },
    { "mmap64", (void *)bcn_glibc_mmap },
    { "mremap", (void *)bcn_so_mremap },
    { "nftw", (void *)bcn_so_nftw },
    { "open", (void *)beam_rs_open },
    { "open64", (void *)beam_rs_open },
    { "openat", (void *)beam_rs_openat },
    { "openat64", (void *)beam_rs_openat },
    { "poll", (void *)bcn_so_poll },
    { "pread64", (void *)pread },
    /* Each function of pthread_attr_t: the pthread_attr_t of a library
     * holds the address of one of Cosmopolitan (beam_rs_pthread_attr_init). */
    { "pthread_attr_destroy", (void *)beam_rs_pthread_attr_destroy },
    { "pthread_attr_getdetachstate", (void *)beam_rs_pthread_attr_getdetachstate },
    { "pthread_attr_getguardsize", (void *)beam_rs_pthread_attr_getguardsize },
    { "pthread_attr_getinheritsched", (void *)beam_rs_pthread_attr_getinheritsched },
    { "pthread_attr_getschedparam", (void *)beam_rs_pthread_attr_getschedparam },
    { "pthread_attr_getschedpolicy", (void *)beam_rs_pthread_attr_getschedpolicy },
    { "pthread_attr_getscope", (void *)beam_rs_pthread_attr_getscope },
    { "pthread_attr_getstack", (void *)beam_rs_pthread_attr_getstack },
    { "pthread_attr_getstacksize", (void *)beam_rs_pthread_attr_getstacksize },
    { "pthread_attr_init", (void *)beam_rs_pthread_attr_init },
    { "pthread_attr_setdetachstate", (void *)beam_rs_pthread_attr_setdetachstate },
    { "pthread_attr_setguardsize", (void *)beam_rs_pthread_attr_setguardsize },
    { "pthread_attr_setinheritsched", (void *)beam_rs_pthread_attr_setinheritsched },
    { "pthread_attr_setschedparam", (void *)beam_rs_pthread_attr_setschedparam },
    { "pthread_attr_setschedpolicy", (void *)beam_rs_pthread_attr_setschedpolicy },
    { "pthread_attr_setscope", (void *)beam_rs_pthread_attr_setscope },
    { "pthread_attr_setstack", (void *)beam_rs_pthread_attr_setstack },
    { "pthread_attr_setstacksize", (void *)beam_rs_pthread_attr_setstacksize },
    { "pthread_create", (void *)beam_rs_pthread_create },
    { "pthread_getattr_np", (void *)beam_rs_pthread_getattr_np },
    { "pthread_mutexattr_gettype", (void *)bcn_so_mutexattr_gettype },
    { "pthread_mutexattr_settype", (void *)bcn_so_mutexattr_settype },
    { "pthread_sigmask", (void *)bcn_so_pthread_sigmask },
    { "pwrite64", (void *)pwrite },
    { "raise", (void *)bcn_so_raise },
    { "sched_getaffinity", (void *)beam_rs_sched_getaffinity },
    { "setbuf", (void *)bcn_so_setbuf },
    { "sigaction", (void *)bcn_so_sigaction },
    { "sigaddset", (void *)bcn_so_sigaddset },
    { "sigaltstack", (void *)bcn_so_sigaltstack },
    { "sigemptyset", (void *)bcn_so_sigemptyset },
    { "sigfillset", (void *)bcn_so_sigfillset },
    { "signal", (void *)bcn_so_signal },
    { "stat", (void *)beam_rs_stat },
    { "stat64", (void *)beam_rs_stat },
    { "statx", (void *)bcn_so_statx },
    { "strerror", (void *)bcn_so_strerror },
    { "syscall", (void *)bcn_glibc_syscall },
    { "utimes", (void *)bcn_so_utimes },
};

/* The names of a library with the headers of musl only: regmatch_t of
 * musl and Cosmopolitan has 16 bytes, and the one of glibc has 8. */
static const struct {
    const char *name;
    void *addr;
} bcn_so_musl[] = {
    { "regcomp", (void *)regcomp },
    { "regerror", (void *)regerror },
    { "regexec", (void *)regexec },
    { "regfree", (void *)regfree },
};

/* The names of glibc that libstdc++.so.6 needs (bcn_so_glibc). */
#include "beam_com_nif_glibc.c"

/* The libraries that a NIF library can need: their functions are in the
 * table of the program. */
static int bcn_so_needed_ok(const char *name)
{
    static const char *const ok[] = {
        "libc.so",          /* musl */
        "libc.so.6",        "libm.so.6",   "libpthread.so.0", "libdl.so.2", "librt.so.1",
        "libgcc_s.so.1",    "ld-linux-x86-64.so.2", "ld-linux-aarch64.so.1",
        "libresolv.so.2",   "libutil.so.1", "libanl.so.1",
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
    uint8_t *near;         /* Windows on ARM64: a page after the image (so_personality()) */
    size_t near_used, near_size;
    struct bcn_module **deps; /* the libraries that it needs (so_needed()) */
    size_t ndeps;
    uint64_t *irel;        /* IRELATIVE: the offset and the resolver of each (so_irelative()) */
    size_t nirel, irel_cap;
    int glibc;             /* it needs libc.so.6 (so_sym(): strerror_r()) */
    uintptr_t *raw;        /* the changed instructions of raw system calls (so_raw_scan()) */
    size_t nraw, raw_cap;
    size_t raw_slots;      /* aarch64: the stubs in use */
    int fs_wanted;         /* x86_64: so_fs_code() */
    uint8_t *fs_stubs;
    size_t fs_stub_cap, fs_nstubs, fs_nsites;
    int raw_published;
    uint8_t *raw_stubs;    /* aarch64: a stub for each svc #0, after the image */
    size_t raw_stub_cap;
} bcn_so_t;

/*
 * The libraries that a library needs (DT_NEEDED), other than the C
 * library and its parts (bcn_so_needed_ok()). A package can give its NIF
 * with its own shared objects in the same folder, as libvips next to a
 * NIF of libvips. The loader finds each one in the folders of DT_RUNPATH
 * (or DT_RPATH) that start with $ORIGIN, and in the folder of the library,
 * and loads it before the library. A name that the library does not have
 * comes from the program, then from these libraries, in the order of
 * DT_NEEDED and then of their own libraries (as the local scope of
 * dlopen() on Linux). A name of the C++ runtime (_Z..., __cxa_, __gxx_)
 * comes from these libraries first: on Linux, the program of ERTS has no
 * C++ runtime, so a C++ library uses the libstdc++ of its folder.
 *
 * A library that is not in these folders comes from the folder
 * nif/CPU of the zip of beam.com (bcn_so_bundle): the step bundle of
 * scripts/steps.sh puts the libstdc++.so.6 of GCC there. A library of the
 * folder of the NIF wins, as DT_RUNPATH wins over the libraries of the
 * system on Linux. All the libraries that load the copy of the zip share
 * it, as they share the libstdc++ of the system on Linux.
 */

/* The folder of the libraries of the zip of beam.com, and the folder of
 * the CPU in it. The test program (BEAM_COM_NIF_TEST) can change it. */
static char bcn_so_bundle[1024] = "/zip/nif";
#if defined(__x86_64__)
#define BCN_SO_CPU "x86_64"
#else
#define BCN_SO_CPU "aarch64"
#endif

/* The folder of the library of the next bcn_load_so(): its $ORIGIN. The
 * callers set it with bcn_so_origin(), and also the path of the
 * library, for dladdr(). */
static char bcn_so_dir[4096] = ".";
static char bcn_so_file[4096];

/* The images of the libraries that the loader loaded (the NIFs, the
 * libraries that they need, and the libraries of dlopen()), for
 * dladdr(): the path and the range of each image. The list only grows
 * (under bcn_so_lock), and dladdr() reads it with no lock. */
struct bcn_so_image {
    struct bcn_so_image *next;
    char *path;
    uintptr_t lo, hi;
    void *base;
};
static struct bcn_so_image *_Atomic bcn_so_images;

/* The Dl_info of glibc and musl. */
struct bcn_dl_info {
    const char *dli_fname;
    void *dli_fbase;
    const char *dli_sname;
    void *dli_saddr;
};

/* dladdr(): the path and the base of the image of ADDR. No name of a
 * symbol: dli_sname and dli_saddr are NULL. */
static int bcn_so_dladdr(const void *addr, struct bcn_dl_info *info)
{
    struct bcn_so_image *im;
    for (im = atomic_load(&bcn_so_images); im; im = im->next)
        if ((uintptr_t)addr >= im->lo && (uintptr_t)addr < im->hi) {
            info->dli_fname = im->path;
            info->dli_fbase = im->base;
            info->dli_sname = NULL;
            info->dli_saddr = NULL;
            return 1;
        }
    return 0;
}

static void bcn_so_origin(const char *path)
{
    const char *a = strrchr(path, '/'), *b = strrchr(path, '\\');
    const char *slash = a > b ? a : b;
    size_t n = slash ? (size_t)(slash - path) : 0;
    if (strlen(path) < sizeof(bcn_so_file))
        strcpy(bcn_so_file, path);
    else
        bcn_so_file[0] = 0;
    if (!slash || n >= sizeof(bcn_so_dir)) {
        bcn_so_dir[0] = '.', bcn_so_dir[1] = 0;
        return;
    }
    memcpy(bcn_so_dir, path, n);
    bcn_so_dir[n ? n : 1] = 0;
    if (!n)
        bcn_so_dir[0] = '/';
}

/* The libraries that the loader loaded for other libraries, by path. A
 * library stays until the end of the program. M is NULL while it loads. */
struct bcn_so_dep {
    struct bcn_so_dep *next;
    char *path;
    struct bcn_module *m;
};
static struct bcn_so_dep *bcn_so_deps;
static int bcn_so_depth;

/* 1 for a name of the C++ runtime. */
static int so_cxx_name(const char *name)
{
    return !strncmp(name, "_Z", 2) || !strncmp(name, "__cxa_", 6) || !strncmp(name, "__gxx_", 6) ||
           !strcmp(name, "__dynamic_cast");
}

/* The global NAME of the libraries that S needs, in the order of the
 * search, or NULL. */
static const struct bcn_global *so_dep_sym(const bcn_so_t *s, const char *name)
{
    struct bcn_global key = { name, 0, 0, 0, 0 };
    const struct bcn_global *g;
    size_t k;
    for (k = 0; k < s->ndeps; k++)
        if ((g = bsearch(&key, s->deps[k]->globals, s->deps[k]->nglobals, sizeof(key), cmp_global)))
            return g;
    return NULL;
}

/* Adds M to the libraries of S, once. */
static int so_dep_add(bcn_so_t *s, struct bcn_module *m)
{
    struct bcn_module **d;
    size_t k;
    for (k = 0; k < s->ndeps; k++)
        if (s->deps[k] == m)
            return 1;
    if (!(d = realloc(s->deps, (s->ndeps + 1) * sizeof(*d))))
        return fail(&s->l, "no memory");
    s->deps = d;
    s->deps[s->ndeps++] = m;
    return 1;
}

static int so_read(const char *path, uint8_t **bytes, size_t *size)
{
    FILE *f = fopen(path, "rb");
    long n;
    *bytes = NULL;
    if (!f)
        return 0;
    if (fseek(f, 0, SEEK_END) || (n = ftell(f)) < 0 || fseek(f, 0, SEEK_SET) ||
        !(*bytes = malloc(n ? (size_t)n : 1)) || fread(*bytes, 1, (size_t)n, f) != (size_t)n) {
        fclose(f);
        free(*bytes);
        *bytes = NULL;
        return 0;
    }
    fclose(f);
    *size = (size_t)n;
    return 1;
}

struct bcn_module *bcn_load_so(const uint8_t *bytes, size_t size, bcn_lookup_fn lookup,
                               char *error, size_t errsize);
static int bcn_is_so(const uint8_t *bytes, size_t size);

/* Finds the library NAME for the library S of the folder DIR, with the
 * DT_RUNPATH (or DT_RPATH) RUNPATH, loads it once, and gives it in *OUT
 * (NULL while it loads: the libraries need each other). */
static int so_needed(bcn_so_t *s, const char *dir, const char *runpath, const char *name,
                     struct bcn_module **out)
{
    char path[4096], err[512];
    const char *p = runpath ? runpath : "", *e;
    struct bcn_so_dep *d;
    uint8_t *bytes;
    size_t n = 0;
    int found = 0;

    *out = NULL;
    if (strchr(name, '/') || strchr(name, '\\'))
        return fail(&s->l, "the library needs %.100s, a path: the loader takes only a name", name);
    /* The folders of $ORIGIN in RUNPATH, then the folder of the library. */
    for (;;) {
        size_t len;
        const char *rest = NULL;
        e = strchr(p, ':');
        len = e ? (size_t)(e - p) : strlen(p);
        if (len >= 7 && !strncmp(p, "$ORIGIN", 7))
            rest = p + 7;
        else if (len >= 9 && !strncmp(p, "${ORIGIN}", 9))
            rest = p + 9;
        if (rest && snprintf(path, sizeof(path), "%s%.*s/%s", dir, (int)(len - (size_t)(rest - p)),
                             rest, name) < (int)sizeof(path) &&
            !access(path, R_OK)) {
            found = 1;
            break;
        }
        if (!e)
            break;
        p = e + 1;
    }
    if (!found && snprintf(path, sizeof(path), "%s/%s", dir, name) < (int)sizeof(path) &&
        !access(path, R_OK))
        found = 1;
    /* Then the folder of the CPU in the zip of beam.com. */
    if (!found &&
        snprintf(path, sizeof(path), "%s/" BCN_SO_CPU "/%s", bcn_so_bundle, name) < (int)sizeof(path) &&
        !access(path, R_OK))
        found = 1;
    if (!found)
        return fail(&s->l, "the library needs %.100s, which is not in its folder %.300s or in %.300s/%s",
                    name, dir, bcn_so_bundle, BCN_SO_CPU);
    for (d = bcn_so_deps; d; d = d->next)
        if (!strcmp(d->path, path)) {
            *out = d->m;
            return 1;
        }
    if (bcn_so_depth >= 16)
        return fail(&s->l, "the libraries need more than 16 levels of libraries");
    if (!so_read(path, &bytes, &n))
        return fail(&s->l, "%.300s: %s", path, strerror(errno));
    if (!bcn_is_so(bytes, n)) {
        free(bytes);
        return fail(&s->l, "%.300s is not a shared object of Linux for this CPU", path);
    }
    if (!(d = calloc(1, sizeof(*d))) || !(d->path = strdup(path))) {
        free(d);
        free(bytes);
        return fail(&s->l, "no memory");
    }
    d->next = bcn_so_deps;
    bcn_so_deps = d;
    bcn_so_origin(path);
    bcn_so_depth++;
    d->m = bcn_load_so(bytes, n, s->l.lookup, err, sizeof(err));
    bcn_so_depth--;
    free(bytes);
    if (!d->m) {
        bcn_so_deps = d->next;
        free(d->path);
        free(d);
        return fail(&s->l, "%.100s: %.400s", name, err);
    }
    *out = d->m;
    return 1;
}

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
/*
 * Windows on ARM64. The code of a library of Linux can change x18, and
 * Windows keeps the address of the TEB of the thread in x18: each call
 * of Windows reads it. The library also reads its thread pointer from
 * tpidr_el0, and Windows keeps tpidr_el0 for each thread, with 0 at the
 * start (tests/programs/win_arm64/regs.c). So:
 *
 *   - Each function of the library that the program calls (nif_init, the
 *     NIF functions, the callbacks) goes through an enter stub and
 *     bcn_so_enter. It keeps x18 in its frame, puts the x18 of the thread
 *     in the TLS slot bcn_so_teb one time, and puts x28, the thread
 *     pointer of the program, in tpidr_el0. The function returns to the
 *     landing of so_lib(), which loads x18 again.
 *   - A call of the library to the program goes through a stub that
 *     loads x18 from the slot (so_stub_write()), and then through
 *     bcn_so_tramp with bcn_so_tp_kind 2: x28 comes from tpidr_el0.
 *
 * The shims of the functions that take a function of the library
 * (pthread_create(), qsort(), sigaction(), enif_open_resource_type(),
 * ...) give the program an enter stub (bcn_so_win_shims, so_thr()), and
 * so_personality() puts one in the slot of each personality routine.
 * Cosmopolitan sends a signal to a thread only while it runs the code of
 * the program, and the stubs, the landing, and the copies of setjmp()
 * and longjmp() are outside that code: no instruction of the program runs
 * with a value of the library in x18.
 */
#ifdef BEAM_COM_NIF_TEST
/* tests/cosmo/nif_so_check.c -w: the mode of Windows on Linux. */
static int bcn_so_win_test;
#else
#define bcn_so_win_test 0
#endif

static int so_win(void)
{
    return IsWindows() || bcn_so_win_test;
}

/* The x18 of the thread (the TEB on Windows), and its offset from x28. */
static _Thread_local uint64_t bcn_so_teb;
long bcn_so_teb_off __attribute__((visibility("hidden")));

static void so_teb_off_set(void)
{
    uintptr_t tp;
    __asm__("mov %0, x28" : "=r"(tp));
    bcn_so_teb_off = (long)((uintptr_t)&bcn_so_teb - tp);
}

/* The trampolines of the stubs (aarch64). A stub of the library jumps
 * here with x16: the function of the program. A trampoline keeps the
 * x28, x29 and x30 of the library in its frame, gives x28 the thread
 * pointer of the program (and x18 the TEB on Windows), and calls the
 * function. Its CFI lets libunwind go through it, so a panic of Rust in
 * the library reaches its landing pad. x9 to x17 are free at a call: the
 * caller does not keep them. The library does not keep x18 at a call.
 *
 * The frame of a trampoline moves the stack arguments of the caller. A
 * stub of a function that can get arguments on the stack (so_va_name())
 * goes to bcn_so_tramp_va, which copies 256 bytes of the stack arguments
 * of the caller. The other stubs go to bcn_so_tramp, which copies
 * nothing: 256 bytes above the stack of the caller can be past the end of
 * the stack of a thread.
 *
 * bcn_so_tp_kind: 0 reads the copy of the thread pointer in tpidr_el0
 * (Linux), 1 in the TSD slot __tls_copy_key of libSystem (XNU), 2 in
 * tpidr_el0 and x18 in the slot bcn_so_teb (Windows). On XNU, a slot with
 * 0 is a thread that the system started (a thread of a dylib that dyld
 * loaded): bcn_so_adopt gives it a thread pointer (below). */
int bcn_so_tp_kind __attribute__((visibility("hidden")));
extern long __tls_copy_key;
#define BCN_SO_TP_SET                                                                              \
    "\tadrp x9, bcn_so_tp_kind\n"                                                                  \
    "\tldr w9, [x9, #:lo12:bcn_so_tp_kind]\n"                                                      \
    "\tcmp w9, #1\n"                                                                               \
    "\tb.eq 1f\n"                                                                                  \
    "\tmrs x10, tpidr_el0\n"                                                                       \
    "\thint #0x7f\n" /* fixupobj keeps this mrs */                                                 \
    "\tcbz w9, 2f\n"                                                                               \
    "\tadrp x11, bcn_so_teb_off\n"                                                                 \
    "\tldr x11, [x11, #:lo12:bcn_so_teb_off]\n"                                                    \
    "\tldr x18, [x10, x11]\n"                                                                      \
    "\tb 2f\n"                                                                                     \
    "1:\tadrp x10, __tls_copy_key\n"                                                               \
    "\tldr x10, [x10, #:lo12:__tls_copy_key]\n"                                                    \
    "\tmrs x11, tpidrro_el0\n"                                                                     \
    "\tand x11, x11, #-8\n"                                                                        \
    "\tldr x10, [x11, x10, lsl #3]\n"                                                              \
    "\tcbnz x10, 2f\n"                                                                             \
    "\tbl bcn_so_adopt\n"                                                                          \
    "2:\tmov x28, x10\n"
void bcn_so_tramp(void);
void bcn_so_tramp_va(void);
__asm__(".text\n"
        ".balign 16\n"
        ".globl bcn_so_tramp\n"
        ".hidden bcn_so_tramp\n"
        ".type bcn_so_tramp,@function\n"
        "bcn_so_tramp:\n"
        "\t.cfi_startproc\n"
        "\tstp x29, x30, [sp, #-32]!\n"
        "\t.cfi_def_cfa_offset 32\n"
        "\t.cfi_offset x29, -32\n"
        "\t.cfi_offset x30, -24\n"
        "\tstr x28, [sp, #16]\n"
        "\t.cfi_offset x28, -16\n"
        "\tmov x29, sp\n"
        "\t.cfi_def_cfa x29, 32\n"
        BCN_SO_TP_SET
        "\tblr x16\n"
        "\tldr x28, [x29, #16]\n"
        "\t.cfi_restore x28\n"
        "\t.cfi_def_cfa sp, 32\n"
        "\tldp x29, x30, [sp], #32\n"
        "\t.cfi_restore x29\n"
        "\t.cfi_restore x30\n"
        "\t.cfi_def_cfa_offset 0\n"
        "\tret\n"
        "\t.cfi_endproc\n"
        ".size bcn_so_tramp, .-bcn_so_tramp\n"
        ".balign 16\n"
        ".globl bcn_so_tramp_va\n"
        ".hidden bcn_so_tramp_va\n"
        ".type bcn_so_tramp_va,@function\n"
        "bcn_so_tramp_va:\n"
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
        BCN_SO_TP_SET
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
        ".size bcn_so_tramp_va, .-bcn_so_tramp_va\n");

/* The raw system calls of aarch64 (so_raw_stub_write()): the call of the
 * stub, with x16 and x30 in the frame of the stub. */
long so_raw_svc_c(long a0, long a1, long a2, long a3, long a4, long a5, long nr);

long so_raw_svc_c(long a0, long a1, long a2, long a3, long a4, long a5, long nr)
{
    long a[6] = { a0, a1, a2, a3, a4, a5 }, r;
    int e = errno, le = last_errno;
    if (nr == -1) { /* ic ivau (so_raw_ivau_write()) */
        char *line = (char *)(a0 & ~63L);
        __builtin___clear_cache(line, line + 64);
        errno = e;
        return 0;
    }
    r = so_raw_call(nr, a);
    errno = e;
    last_errno = le;
    return r;
}

/* so_raw_svc: keeps x1 to x15, x17, x18, x30, the flags, fpsr, fpcr and
 * q0 to q31 (688 bytes), calls so_raw_svc_c(x0 to x5, x8) through
 * bcn_so_tramp, and gives its result in x0. */
__asm__(".text\n"
        ".balign 16\n"
        ".globl so_raw_svc\n"
        ".hidden so_raw_svc\n"
        ".type so_raw_svc,@function\n"
        "so_raw_svc:\n"
        "\tsub sp, sp, #688\n"
        "\tstp x1, x2, [sp, #0]\n"
        "\tstp x3, x4, [sp, #16]\n"
        "\tstp x5, x6, [sp, #32]\n"
        "\tstp x7, x8, [sp, #48]\n"
        "\tstp x9, x10, [sp, #64]\n"
        "\tstp x11, x12, [sp, #80]\n"
        "\tstp x13, x14, [sp, #96]\n"
        "\tstp x15, x17, [sp, #112]\n"
        "\tstp x18, x30, [sp, #128]\n"
        "\tmrs x9, nzcv\n"
        "\tmrs x10, fpsr\n"
        "\tstp x9, x10, [sp, #144]\n"
        "\tmrs x9, fpcr\n"
        "\tstr x9, [sp, #160]\n"
        "\tadd x9, sp, #176\n"
        "\tstp q0, q1, [x9, #0]\n"
        "\tstp q2, q3, [x9, #32]\n"
        "\tstp q4, q5, [x9, #64]\n"
        "\tstp q6, q7, [x9, #96]\n"
        "\tstp q8, q9, [x9, #128]\n"
        "\tstp q10, q11, [x9, #160]\n"
        "\tstp q12, q13, [x9, #192]\n"
        "\tstp q14, q15, [x9, #224]\n"
        "\tstp q16, q17, [x9, #256]\n"
        "\tstp q18, q19, [x9, #288]\n"
        "\tstp q20, q21, [x9, #320]\n"
        "\tstp q22, q23, [x9, #352]\n"
        "\tstp q24, q25, [x9, #384]\n"
        "\tstp q26, q27, [x9, #416]\n"
        "\tstp q28, q29, [x9, #448]\n"
        "\tstp q30, q31, [x9, #480]\n"
        "\tmov x6, x8\n"
        "\tadrp x16, so_raw_svc_c\n"
        "\tadd x16, x16, :lo12:so_raw_svc_c\n"
        "\tbl bcn_so_tramp\n"
        "\tadd x9, sp, #176\n"
        "\tldp q0, q1, [x9, #0]\n"
        "\tldp q2, q3, [x9, #32]\n"
        "\tldp q4, q5, [x9, #64]\n"
        "\tldp q6, q7, [x9, #96]\n"
        "\tldp q8, q9, [x9, #128]\n"
        "\tldp q10, q11, [x9, #160]\n"
        "\tldp q12, q13, [x9, #192]\n"
        "\tldp q14, q15, [x9, #224]\n"
        "\tldp q16, q17, [x9, #256]\n"
        "\tldp q18, q19, [x9, #288]\n"
        "\tldp q20, q21, [x9, #320]\n"
        "\tldp q22, q23, [x9, #352]\n"
        "\tldp q24, q25, [x9, #384]\n"
        "\tldp q26, q27, [x9, #416]\n"
        "\tldp q28, q29, [x9, #448]\n"
        "\tldp q30, q31, [x9, #480]\n"
        "\tldr x9, [sp, #160]\n"
        "\tmsr fpcr, x9\n"
        "\tldp x9, x10, [sp, #144]\n"
        "\tmsr nzcv, x9\n"
        "\tmsr fpsr, x10\n"
        "\tldp x1, x2, [sp, #0]\n"
        "\tldp x3, x4, [sp, #16]\n"
        "\tldp x5, x6, [sp, #32]\n"
        "\tldp x7, x8, [sp, #48]\n"
        "\tldp x11, x12, [sp, #80]\n"
        "\tldp x13, x14, [sp, #96]\n"
        "\tldp x15, x17, [sp, #112]\n"
        "\tldp x18, x30, [sp, #128]\n"
        "\tldp x9, x10, [sp, #64]\n"
        "\tadd sp, sp, #688\n"
        "\tret\n"
        ".size so_raw_svc, .-so_raw_svc\n");

/*
 * A thread that the system started has no thread pointer of
 * Cosmopolitan: a thread of a dylib that dyld loads (bcm_dyld_open()),
 * for example a thread of glib that sends a message with enif_send().
 * Its first call of the program goes through bcn_so_adopt, which keeps
 * the arguments of the call (x0 to x8, q0 to q7, and x16, the function),
 * takes the lock bcn_so_adopt_lock, and runs bcn_so_adopt_c() with the
 * thread pointer bcn_so_tp_scratch. bcn_so_adopt_c() makes the thread
 * block of the thread, as pthread_create() does, and puts its address in
 * x28 and in the TSD slot. bcn_so_adopt returns it in x10.
 *
 * A destructor of a key of libSystem (bcn_so_adopt_end()) puts the
 * blocks of an adopted thread in a list when the thread ends, and the
 * adoption after the next one frees them.
 */
uintptr_t bcn_so_tp_scratch __attribute__((visibility("hidden")));
int bcn_so_adopt_lock __attribute__((visibility("hidden")));
void bcn_so_adopt(void);
__asm__(".text\n"
        ".balign 16\n"
        ".globl bcn_so_adopt\n"
        ".hidden bcn_so_adopt\n"
        ".type bcn_so_adopt,@function\n"
        "bcn_so_adopt:\n"
        "\tstp x29, x30, [sp, #-224]!\n"
        "\tmov x29, sp\n"
        "\tstp x0, x1, [sp, #16]\n"
        "\tstp x2, x3, [sp, #32]\n"
        "\tstp x4, x5, [sp, #48]\n"
        "\tstp x6, x7, [sp, #64]\n"
        "\tstp x8, x16, [sp, #80]\n"
        "\tstp q0, q1, [sp, #96]\n"
        "\tstp q2, q3, [sp, #128]\n"
        "\tstp q4, q5, [sp, #160]\n"
        "\tstp q6, q7, [sp, #192]\n"
        "\tadrp x9, bcn_so_adopt_lock\n"
        "\tadd x9, x9, #:lo12:bcn_so_adopt_lock\n"
        "\tmov w10, #1\n"
        "1:\tldaxr w11, [x9]\n"
        "\tcbnz w11, 1b\n"
        "\tstxr w11, w10, [x9]\n"
        "\tcbnz w11, 1b\n"
        "\tadrp x10, bcn_so_tp_scratch\n"
        "\tldr x28, [x10, #:lo12:bcn_so_tp_scratch]\n"
        "\tbl bcn_so_adopt_c\n"
        "\tmov x10, x0\n"
        "\tadrp x9, bcn_so_adopt_lock\n"
        "\tadd x9, x9, #:lo12:bcn_so_adopt_lock\n"
        "\tstlr wzr, [x9]\n"
        "\tldp x0, x1, [sp, #16]\n"
        "\tldp x2, x3, [sp, #32]\n"
        "\tldp x4, x5, [sp, #48]\n"
        "\tldp x6, x7, [sp, #64]\n"
        "\tldp x8, x16, [sp, #80]\n"
        "\tldp q0, q1, [sp, #96]\n"
        "\tldp q2, q3, [sp, #128]\n"
        "\tldp q4, q5, [sp, #160]\n"
        "\tldp q6, q7, [sp, #192]\n"
        "\tldp x29, x30, [sp], #224\n"
        "\tret\n"
        ".size bcn_so_adopt, .-bcn_so_adopt\n");

/* The blocks of an adopted thread. */
struct bcn_so_adopted {
    struct bcn_so_adopted *next;
    char *tls;
    struct PosixThread *pt;
};
static struct bcn_so_adopted *_Atomic bcn_so_graves;
static unsigned long bcn_so_adopt_key;
static int (*bcn_so_sys_setspecific)(unsigned long, const void *);
static void *(*bcn_so_sys_self)(void);
static atomic_int bcn_so_adopt_tids;

/* The end of an adopted thread: libSystem calls this destructor with no
 * thread pointer of Cosmopolitan, so it uses only atomic operations. */
__attribute__((no_instrument_function)) static void bcn_so_adopt_end(void *v)
{
    struct bcn_so_adopted *a = v;
    struct bcn_so_adopted *head = atomic_load_explicit(&bcn_so_graves, memory_order_relaxed);
    do
        a->next = head;
    while (!atomic_compare_exchange_weak_explicit(&bcn_so_graves, &head, a, memory_order_release,
                                                  memory_order_relaxed));
}

uintptr_t bcn_so_adopt_c(void) __attribute__((visibility("hidden")));
uintptr_t bcn_so_adopt_c(void)
{
    static struct bcn_so_adopted *old;
    static const char nomem[] = "beam.com: no memory for a thread of a dylib\n";
    struct bcn_so_adopted *a, *g, *next;
    struct PosixThread *pt;
    struct CosmoTib *tib;
    char *tls;
    int t;

    for (g = old; g; g = next) {
        next = g->next;
        free(g->tls);
        free(g->pt);
        free(g);
    }
    old = atomic_exchange_explicit(&bcn_so_graves, NULL, memory_order_acquire);
    a = malloc(sizeof(*a));
    pt = calloc(1, sizeof(*pt));
    tls = _mktls(&tib);
    if (!a || !pt || !tls) {
        write(2, nomem, sizeof(nomem) - 1);
        abort();
    }
    dll_init(&pt->list);
    pt->pt_locale = &__global_locale;
    pt->pt_tls = tls;
    pt->tib = tib;
    pthread_attr_init(&pt->pt_attr);
    pt->pt_attr.__detachstate = PTHREAD_CREATE_DETACHED;
    atomic_store_explicit(&pt->pt_status, kPosixThreadDetached, memory_order_relaxed);
    atomic_store_explicit(&pt->pt_refs, 1, memory_order_relaxed);
    tib->tib_pthread = (intptr_t)pt;
    /* Above the ids of the threads of Cosmopolitan (262144 to 294911). */
    t = 0x10000000 + (atomic_fetch_add(&bcn_so_adopt_tids, 1) & 0x0fffffff);
    atomic_store_explicit(&tib->tib_ptid, t, memory_order_relaxed);
    atomic_store_explicit(&tib->tib_ctid, t, memory_order_relaxed);
    atomic_store_explicit(&tib->tib_syshand, (uint64_t)(uintptr_t)bcn_so_sys_self(),
                          memory_order_relaxed);
    a->next = NULL;
    a->tls = tls;
    a->pt = pt;
    bcn_so_sys_setspecific(bcn_so_adopt_key, a);
    __set_tls(tib);
    if (nif_debug)
        fprintf(stderr, "nif_adopt: thread %d\n", t);
    return (uintptr_t)__adj_tls(tib);
}

/* Before the first dylib of dyld, on a thread of Cosmopolitan: the
 * functions of libSystem, the key of the end of an adopted thread, and
 * the thread block of the adoptions. 1, or 0 on an error. */
static int bcn_so_adopt_init(void)
{
    int (*create)(unsigned long *, void (*)(void *));
    struct CosmoTib *tib;
    void *rtld_default = (void *)-2;

    if (bcn_so_tp_scratch)
        return 1;
    if (!__syslib || __syslib->__version < 6)
        return 0;
    create = __syslib->__dlsym(rtld_default, "pthread_key_create");
    bcn_so_sys_setspecific = __syslib->__dlsym(rtld_default, "pthread_setspecific");
    bcn_so_sys_self = __syslib->__dlsym(rtld_default, "pthread_self");
    if (!create || !bcn_so_sys_setspecific || !bcn_so_sys_self ||
        create(&bcn_so_adopt_key, bcn_so_adopt_end) || !_mktls(&tib))
        return 0;
    /* A thread id for gettid() while an adoption runs on this block. */
    atomic_store_explicit(&tib->tib_ptid, 0x0fffffff, memory_order_relaxed);
    bcn_so_tp_scratch = (uintptr_t)__adj_tls(tib);
    return 1;
}

/* 1 when a call of the function NAME of the program can have arguments
 * on the stack: its stub goes to bcn_so_tramp_va. The functions of the
 * table have 8 arguments or fewer. A call of a variadic function can have
 * more: the printf and scanf families, and enif_make_tuple() and
 * enif_make_list(). The code of macOS (APPLE) puts each variadic argument
 * on the stack, also for open(), fcntl() and ioctl(). */
static int so_va_name(const char *name, int apple)
{
    static const char *const va[] = {
        "__fprintf_chk", "__isoc23_fscanf", "__isoc23_scanf", "__isoc23_sscanf",
        "__isoc99_fscanf", "__isoc99_scanf", "__isoc99_sscanf", "__printf_chk",
        "__snprintf_chk", "__sprintf_chk", "asprintf", "dprintf", "enif_fprintf",
        "enif_make_list", "enif_make_tuple", "enif_snprintf", "fprintf", "fscanf", "printf",
        "scanf", "snprintf", "sprintf", "sscanf", "swprintf", "syslog",
    };
    static const char *const va_apple[] = { "fcntl", "ioctl", "open", "openat" };
    size_t i;
    if (!name)
        return 0;
    for (i = 0; i < sizeof(va) / sizeof(va[0]); i++)
        if (!strcmp(name, va[i]))
            return 1;
    for (i = 0; apple && i < sizeof(va_apple) / sizeof(va_apple[0]); i++)
        if (!strcmp(name, va_apple[i]))
            return 1;
    return 0;
}

/* The entry of a function of the library on Windows (above). An enter
 * stub jumps here with x16: the function of the library. The functions
 * of the library that the program calls have 8 arguments or fewer, so no
 * argument is on the stack. The function returns to the landing of
 * so_lib() (bcn_so_landing), outside the code of the program, which
 * gives x18 its value again and jumps to bcn_so_enter_ret. */
void bcn_so_enter(void);
void bcn_so_enter_ret(void);
void *bcn_so_landing __attribute__((visibility("hidden")));
__asm__(".text\n"
        ".balign 16\n"
        ".globl bcn_so_enter\n"
        ".hidden bcn_so_enter\n"
        ".type bcn_so_enter,@function\n"
        "bcn_so_enter:\n"
        "\t.cfi_startproc\n"
        "\tstp x29, x30, [sp, #-32]!\n"
        "\t.cfi_def_cfa_offset 32\n"
        "\t.cfi_offset x29, -32\n"
        "\t.cfi_offset x30, -24\n"
        "\tmov x29, sp\n"
        "\t.cfi_def_cfa x29, 32\n"
        "\tstr x18, [sp, #16]\n"
        "\t.cfi_offset x18, -16\n"
        "\tadrp x9, bcn_so_teb_off\n"
        "\tldr x9, [x9, #:lo12:bcn_so_teb_off]\n"
        "\tldr x10, [x28, x9]\n"
        "\tcbnz x10, 1f\n"
        "\tstr x18, [x28, x9]\n"
        "1:\tmrs x10, tpidr_el0\n"
        "\thint #0x7f\n" /* fixupobj keeps this mrs */
        "\tcmp x10, x28\n"
        "\tb.eq 2f\n"
        "\tmsr tpidr_el0, x28\n"
        "2:\tadrp x30, bcn_so_landing\n"
        "\tldr x30, [x30, #:lo12:bcn_so_landing]\n"
        "\tbr x16\n"
        ".globl bcn_so_enter_ret\n"
        ".hidden bcn_so_enter_ret\n"
        "bcn_so_enter_ret:\n"
        "\t.cfi_def_cfa sp, 32\n"
        "\tldp x29, x30, [sp], #32\n"
        "\t.cfi_restore x29\n"
        "\t.cfi_restore x30\n"
        "\t.cfi_restore x18\n"
        "\t.cfi_def_cfa_offset 0\n"
        "\tret\n"
        "\t.cfi_endproc\n"
        ".size bcn_so_enter, .-bcn_so_enter\n");

/*
 * The code that runs with the registers of the library (aarch64):
 * so_lib() copies it to a page outside the code of the program, because
 * Cosmopolitan sends a signal to a thread only while the thread runs the
 * code of the program. No instruction of the program then runs with a
 * value of the library in x18 or x28:
 *
 *   - bcn_so_lib_landing: the return of a function of the library to
 *     bcn_so_enter, which gives x18 its value from the frame of
 *     bcn_so_enter.
 *   - bcn_so_lib_tlsdesc: the function of the TLS descriptors.
 *   - bcn_so_lib_setjmp, bcn_so_lib_sigsetjmp and bcn_so_lib_longjmp:
 *     setjmp(), sigsetjmp() and longjmp() of the library. They save and
 *     load the registers of the library (x19 to x30, sp, d8 to d15: the
 *     first 168 bytes of the jmp_buf of glibc or musl), with no
 *     trampoline: a longjmp() through a trampoline returns to a frame
 *     that the stack used again. glibc and musl both keep the flag of the
 *     saved mask at the offset 176 of the jmp_buf and the mask (128
 *     bytes) at 184. sigsetjmp(env, 1) calls so_mask_save() through a
 *     stub, and longjmp() calls so_mask_load() when the flag is set.
 */
extern const char bcn_so_lib_code[], bcn_so_lib_landing[], bcn_so_lib_landing_ret[],
    bcn_so_lib_tlsdesc[], bcn_so_lib_setjmp[], bcn_so_lib_sigsetjmp[], bcn_so_lib_longjmp[],
    bcn_so_lib_mask_save[], bcn_so_lib_mask_load[], bcn_so_lib_code_end[];
__asm__(".text\n"
        ".balign 16\n"
        ".globl bcn_so_lib_code\n"
        ".hidden bcn_so_lib_code\n"
        "bcn_so_lib_code:\n"
        "\tnop\n" /* the unwind entry of the landing starts here */
        ".globl bcn_so_lib_landing\n"
        ".hidden bcn_so_lib_landing\n"
        "bcn_so_lib_landing:\n"
        "\tldr x18, [x29, #16]\n"
        "\tldr x17, bcn_so_lib_landing_ret\n"
        "\tbr x17\n"
        "\t.balign 8\n"
        ".globl bcn_so_lib_landing_ret\n"
        ".hidden bcn_so_lib_landing_ret\n"
        "bcn_so_lib_landing_ret:\n"
        "\t.quad 0\n" /* bcn_so_enter_ret, in the copy */
        ".globl bcn_so_lib_tlsdesc\n"
        ".hidden bcn_so_lib_tlsdesc\n"
        "bcn_so_lib_tlsdesc:\n"
        "\tldr x0, [x0, #8]\n"
        "\tret\n"
        ".globl bcn_so_lib_setjmp\n"
        ".hidden bcn_so_lib_setjmp\n"
        "bcn_so_lib_setjmp:\n"
        "\tmov w1, #0\n" /* no mask */
        ".globl bcn_so_lib_sigsetjmp\n"
        ".hidden bcn_so_lib_sigsetjmp\n"
        "bcn_so_lib_sigsetjmp:\n"
        "\tmov x16, sp\n"
        "\tstp x19, x20, [x0, #0]\n"
        "\tstp x21, x22, [x0, #16]\n"
        "\tstp x23, x24, [x0, #32]\n"
        "\tstp x25, x26, [x0, #48]\n"
        "\tstp x27, x28, [x0, #64]\n"
        "\tstp x29, x30, [x0, #80]\n"
        "\tstr x16, [x0, #96]\n"
        "\tstp d8, d9, [x0, #104]\n"
        "\tstp d10, d11, [x0, #120]\n"
        "\tstp d12, d13, [x0, #136]\n"
        "\tstp d14, d15, [x0, #152]\n"
        "\tstr wzr, [x0, #176]\n" /* the flag of the mask */
        "\tcbz w1, 1f\n"
        /* so_mask_save(env): x19 and x30 are in the jmp_buf. */
        "\tmov x19, x0\n"
        "\tldr x16, bcn_so_lib_mask_save\n"
        "\tblr x16\n"
        "\tmov x0, x19\n"
        "\tldr x19, [x0, #0]\n"
        "\tldr x30, [x0, #88]\n"
        "1:\tmov w0, #0\n"
        "\tret\n"
        ".globl bcn_so_lib_longjmp\n"
        ".hidden bcn_so_lib_longjmp\n"
        "bcn_so_lib_longjmp:\n"
        "\tldr w9, [x0, #176]\n"
        "\tcbz w9, 1f\n"
        /* so_mask_load(env): x19 and x20 come from the jmp_buf after it. */
        "\tmov x19, x0\n"
        "\tmov w20, w1\n"
        "\tldr x16, bcn_so_lib_mask_load\n"
        "\tblr x16\n"
        "\tmov x0, x19\n"
        "\tmov w1, w20\n"
        "1:\tldp x19, x20, [x0, #0]\n"
        "\tldp x21, x22, [x0, #16]\n"
        "\tldp x23, x24, [x0, #32]\n"
        "\tldp x25, x26, [x0, #48]\n"
        "\tldp x27, x28, [x0, #64]\n"
        "\tldp x29, x30, [x0, #80]\n"
        "\tldr x16, [x0, #96]\n"
        "\tldp d8, d9, [x0, #104]\n"
        "\tldp d10, d11, [x0, #120]\n"
        "\tldp d12, d13, [x0, #136]\n"
        "\tldp d14, d15, [x0, #152]\n"
        "\tmov sp, x16\n"
        "\tcmp w1, #0\n"
        "\tcsinc w0, w1, wzr, ne\n" /* longjmp(env, 0) returns 1 */
        "\tret\n"
        "\t.balign 8\n"
        ".globl bcn_so_lib_mask_save\n"
        ".hidden bcn_so_lib_mask_save\n"
        "bcn_so_lib_mask_save:\n"
        "\t.quad 0\n" /* the stub of so_mask_save(), in the copy */
        ".globl bcn_so_lib_mask_load\n"
        ".hidden bcn_so_lib_mask_load\n"
        "bcn_so_lib_mask_load:\n"
        "\t.quad 0\n" /* the stub of so_mask_load(), in the copy */
        ".globl bcn_so_lib_code_end\n"
        ".hidden bcn_so_lib_code_end\n"
        "bcn_so_lib_code_end:\n");

/* The copy of the code above, or NULL when there is no memory. */
static uint8_t *bcn_so_lib;
static pthread_once_t bcn_so_lib_once = PTHREAD_ONCE_INIT;

/* The address of the copy of SYM (a label of bcn_so_lib_code). */
#define SO_LIB(SYM) ((void *)(bcn_so_lib + ((SYM) - bcn_so_lib_code)))

/* Puts a CIE and an FDE at P for the code of the landing [START, START +
 * SIZE): the frame of bcn_so_enter (CFA x29 + 32, x29 at CFA - 32, x30 at
 * CFA - 24, x18 at CFA - 16), so libunwind goes from a function of the
 * library to the caller of bcn_so_enter. Gives the FDE. */
static uint8_t *so_lib_fde(uint8_t *p, uintptr_t start, uint64_t size)
{
    static const uint8_t cie[32] = {
        28, 0, 0, 0,           /* the length */
        0, 0, 0, 0,            /* a CIE */
        1, 'z', 'R', 0,        /* version 1, augmentation "zR" */
        4, 0x78, 30,           /* code alignment 4, data alignment -8, x30 */
        1, 0x00,               /* the FDE pointers: DW_EH_PE_absptr */
        0x0c, 29, 32,          /* DW_CFA_def_cfa x29, 32 */
        0x80 | 29, 4,          /* DW_CFA_offset x29, -32 */
        0x80 | 30, 3,          /* DW_CFA_offset x30, -24 */
        0x80 | 18, 2,          /* DW_CFA_offset x18, -16 */
        0, 0, 0, 0, 0, 0,      /* DW_CFA_nop */
    };
    uint8_t *fde = p + sizeof(cie);
    memcpy(p, cie, sizeof(cie));
    memset(fde, 0, 32);
    fde[0] = 28;                                   /* the length */
    put32(fde + 4, (uint32_t)(fde + 4 - p));       /* the CIE */
    put64(fde + 8, (uint64_t)start);               /* the start */
    put64(fde + 16, size);                         /* the size */
    return fde;                                    /* then no augmentation, DW_CFA_nop */
}

static void *so_pool_stub(void *target, void (*via)(void));

/* The mask of signals of the jmp_buf ENV of a library: the flag at 176,
 * and the mask of Linux (128 bytes) at 184. */
static void so_mask_save(uint8_t *env)
{
    sigset_t c;
    pthread_sigmask(SIG_BLOCK, NULL, &c);
    so_sigset_linux((uint64_t *)(env + 184), &c);
    put32(env + 176, 1);
}

static void so_mask_load(uint8_t *env)
{
    sigset_t c;
    so_sigset(&c, (const uint64_t *)(env + 184));
    pthread_sigmask(SIG_SETMASK, &c, NULL);
}

static void so_lib_make(void)
{
    size_t page = (size_t)sysconf(_SC_PAGESIZE), n = (size_t)(bcn_so_lib_code_end - bcn_so_lib_code);
    size_t at = (n + 15) & ~(size_t)15;
    uint8_t *p, *fde;
    if (at + 64 > page)
        return;
    p = mmap(NULL, page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p == MAP_FAILED)
        return;
    void *save = so_pool_stub((void *)so_mask_save, bcn_so_tramp);
    void *load = so_pool_stub((void *)so_mask_load, bcn_so_tramp);
    if (!save || !load)
        return;
    memcpy(p, bcn_so_lib_code, n);
    put64(p + (bcn_so_lib_landing_ret - bcn_so_lib_code), (uint64_t)(uintptr_t)bcn_so_enter_ret);
    put64(p + (bcn_so_lib_mask_save - bcn_so_lib_code), (uint64_t)(uintptr_t)save);
    put64(p + (bcn_so_lib_mask_load - bcn_so_lib_code), (uint64_t)(uintptr_t)load);
    fde = so_lib_fde(p + at, (uintptr_t)p, (uint64_t)(bcn_so_lib_landing_ret - bcn_so_lib_code));
    __builtin___clear_cache((char *)p, (char *)p + n);
    if (mprotect(p, page, PROT_READ | PROT_EXEC)) {
        munmap(p, page);
        return;
    }
    __unw_add_dynamic_fde((uintptr_t)fde);
    bcn_so_lib = p;
    bcn_so_landing = SO_LIB(bcn_so_lib_landing);
}

static uint8_t *so_lib(void)
{
    pthread_once(&bcn_so_lib_once, so_lib_make);
    return bcn_so_lib;
}

/* The copy of setjmp() or longjmp() for the function NAME of the
 * library, or NULL. *KNOWN is 1 for these names. */
static void *so_lib_jmp(const char *name, int *known)
{
    static const char *const set[] = { "setjmp", "_setjmp" };
    static const char *const sigset[] = { "__sigsetjmp", "sigsetjmp" };
    static const char *const jmp[] = { "longjmp", "_longjmp", "siglongjmp", "__longjmp_chk" };
    size_t i;
    for (i = 0; i < 4; i++) {
        if (i < 2 && !strcmp(name, set[i]))
            return *known = 1, so_lib() ? SO_LIB(bcn_so_lib_setjmp) : NULL;
        if (i < 2 && !strcmp(name, sigset[i]))
            return *known = 1, so_lib() ? SO_LIB(bcn_so_lib_sigsetjmp) : NULL;
        if (!strcmp(name, jmp[i]))
            return *known = 1, so_lib() ? SO_LIB(bcn_so_lib_longjmp) : NULL;
    }
    return *known = 0, NULL;
}

/* The kind of the thread pointer of this system (bcn_so_tramp). */
static int so_tp_kind(void)
{
    return IsXnu() ? 1 : so_win() ? 2 : 0;
}

/* The instructions of the stubs. */
#define BCN_A64_NOP 0xd503201fu
#define BCN_A64_MRS_X17_TPIDR 0xd53bd051u /* mrs x17, tpidr_el0 */
#define BCN_A64_LDR_X18_X17_X16 0xf8706a32u /* ldr x18, [x17, x16] */
#define BCN_A64_BR_X17 0xd61f0220u
/* ldr xRT, [pc + OFF] */
#define BCN_A64_LDR_LIT(RT, OFF) (0x58000000u | (uint32_t)((OFF) / 4) << 5 | (RT))

/* A stub of the imports of a library, 48 bytes: on Windows "mrs x17,
 * tpidr_el0; ldr x16, teb_off; ldr x18, [x17, x16]" (else three nops),
 * then "ldr x16, target; ldr x17, via; br x17", then the target, the
 * trampoline and the offset of the slot bcn_so_teb. The stub is outside
 * the code of the program, so x18 has its value again before the
 * program runs. VIA is bcn_so_tramp_va when VA (so_va_name()), else
 * bcn_so_tramp. */
#define BCN_SO_STUB 48

static void so_stub_write(uint8_t *at, uintptr_t target, int va)
{
    int win = so_win();
    uint32_t w[6] = {
        win ? BCN_A64_MRS_X17_TPIDR : BCN_A64_NOP,
        win ? BCN_A64_LDR_LIT(16, 40 - 4) : BCN_A64_NOP,
        win ? BCN_A64_LDR_X18_X17_X16 : BCN_A64_NOP,
        BCN_A64_LDR_LIT(16, 24 - 12),
        BCN_A64_LDR_LIT(17, 32 - 16),
        BCN_A64_BR_X17,
    };
    memcpy(at, w, sizeof(w));
    put64(at + 24, (uint64_t)target);
    put64(at + 32, (uint64_t)(uintptr_t)(va ? bcn_so_tramp_va : bcn_so_tramp));
    put64(at + 40, (uint64_t)bcn_so_teb_off);
}

/* The pools of the stubs of dlsym() (kind 0, to the program) and of the
 * enter stubs (kind 1, to the library). A chunk has the code of
 * BCN_POOL_N stubs of 32 bytes, then their data, 32 bytes each: the
 * function, the trampoline, and the offset of the slot bcn_so_teb.
 *
 *   - Kind 0 is the stub of the imports above: "mrs x17, tpidr_el0; ldr
 *     x16, data I + 16; ldr x18, [x17, x16]" on Windows (else three nops),
 *     then "ldr x16, data I; ldr x17, data I + 8; br x17".
 *   - Kind 1: "ldr x16, data I; ldr x17, data I + 8; br x17".
 *
 * The code of a chunk is executable from the start: a new stub writes
 * only its data, so no code changes while a thread runs it. */
#define BCN_POOL_N 2048
#define BCN_POOL_CODE ((size_t)BCN_POOL_N * 32)

struct bcn_pool {
    struct bcn_pool *next;
    uint8_t *code; /* BCN_POOL_CODE bytes of code, then the data */
    size_t used;
};
static struct bcn_pool *bcn_pools[2];
static pthread_mutex_t bcn_pool_lock = PTHREAD_MUTEX_INITIALIZER;

static struct bcn_pool *so_pool_new(int kind)
{
    struct bcn_pool *p = malloc(sizeof(*p));
    int win = kind == 0 && so_win();
    uint32_t *c;
    uint8_t *m;
    size_t i, k;
    if (!p)
        return NULL;
    m = mmap(NULL, 2 * BCN_POOL_CODE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (m == MAP_FAILED) {
        free(p);
        return NULL;
    }
    for (i = 0, c = (uint32_t *)m; i < BCN_POOL_N; i++, c += 8) {
        /* The data of the stub is BCN_POOL_CODE bytes after its code. */
        for (k = 0; k < 8; k++)
            c[k] = BCN_A64_NOP;
        k = 0;
        if (kind == 0) {
            if (win) {
                c[0] = BCN_A64_MRS_X17_TPIDR;
                c[1] = BCN_A64_LDR_LIT(16, BCN_POOL_CODE + 16 - 4);
                c[2] = BCN_A64_LDR_X18_X17_X16;
            }
            k = 3;
        }
        c[k] = BCN_A64_LDR_LIT(16, BCN_POOL_CODE - 4 * k);
        c[k + 1] = BCN_A64_LDR_LIT(17, BCN_POOL_CODE + 8 - 4 * (k + 1));
        c[k + 2] = BCN_A64_BR_X17;
    }
    __builtin___clear_cache((char *)m, (char *)m + BCN_POOL_CODE);
    if (mprotect(m, BCN_POOL_CODE, PROT_READ | PROT_EXEC)) {
        munmap(m, 2 * BCN_POOL_CODE);
        free(p);
        return NULL;
    }
    p->code = m;
    p->used = 0;
    p->next = bcn_pools[kind];
    bcn_pools[kind] = p;
    return p;
}

/* The stub of TARGET through VIA (a trampoline, or bcn_so_enter), or
 * NULL when there is no memory. The same pair gives the same stub. */
static void *so_pool_stub(void *target, void (*via)(void))
{
    int kind = via == bcn_so_enter;
    struct bcn_pool *p;
    uint64_t *d;
    void *r = NULL;
    size_t i;
    if (!target)
        return NULL;
    pthread_mutex_lock(&bcn_pool_lock);
    for (p = bcn_pools[kind]; p; p = p->next) {
        d = (uint64_t *)(p->code + BCN_POOL_CODE);
        for (i = 0; i < p->used; i++)
            if (d[4 * i] == (uintptr_t)target && d[4 * i + 1] == (uintptr_t)via) {
                r = p->code + 32 * i;
                goto out;
            }
    }
    if (!(p = bcn_pools[kind]) || p->used == BCN_POOL_N)
        if (!(p = so_pool_new(kind)))
            goto out;
    d = (uint64_t *)(p->code + BCN_POOL_CODE);
    d[4 * p->used] = (uintptr_t)target;
    d[4 * p->used + 1] = (uintptr_t)via;
    d[4 * p->used + 2] = (uint64_t)bcn_so_teb_off;
    r = p->code + 32 * p->used++;
out:
    pthread_mutex_unlock(&bcn_pool_lock);
    return r;
}

/* The stub of the function NAME of the program for the library (dlsym()
 * and the functions of a zone of macOS, with no name). */
static void *so_dlstub(void *target, const char *name)
{
    return so_pool_stub(target, so_va_name(name, 0) ? bcn_so_tramp_va : bcn_so_tramp);
}

/* The function of the library TARGET for the program: on Windows, its
 * enter stub, or NULL when there is no memory. */
static void *so_enter(void *target)
{
    if (!target || !so_win())
        return target;
    if (!so_lib())
        return NULL;
    return so_pool_stub(target, bcn_so_enter);
}

/*
 * The shims of Windows (above): each gives the program an enter stub for
 * the function of the library. A shim that cannot make a stub fails as
 * the function fails with no memory, or, when the function cannot fail,
 * gives the function of the library.
 */
int bcn_cxa_atexit(void (*)(void *), void *, void *) __asm__("__cxa_atexit");
int bcn_cxa_thread_atexit(void (*)(void *), void *, void *) __asm__("__cxa_thread_atexit");
int bcn_cxa_thread_atexit_impl(void (*)(void *), void *, void *)
    __asm__("__cxa_thread_atexit_impl");
int bcn_dl_iterate_phdr(int (*)(void *, size_t, void *), void *) __asm__("dl_iterate_phdr");

static void *so_enter_or(void *f)
{
    void *s = so_enter(f);
    return s ? s : f;
}

/* The functions of ERTS: the lookup of the load, at the first call. */
static void *so_erts(const char *name, void **cache)
{
    if (!*cache && bcn_so_lookup)
        *cache = bcn_so_lookup(name);
    return *cache;
}

/* A thread of the library starts below 512 bytes of this frame:
 * bcn_so_tramp_va copies 256 bytes above the stack of its caller. On
 * Windows, the function is an enter stub. */
struct bcn_so_thr {
    void *(*fn)(void *);
    void *arg;
};

__attribute__((noinline)) static void *so_thr_start(void *p)
{
    struct bcn_so_thr t = *(struct bcn_so_thr *)p;
    volatile char pad[512];
    void *r;
    free(p);
    pad[0] = 0;
    r = t.fn(t.arg);
    pad[sizeof(pad) - 1] = 0; /* the frame stays until the end: no tail call */
    return r;
}

static struct bcn_so_thr *so_thr(void *(*fn)(void *), void *arg)
{
    struct bcn_so_thr *t = malloc(sizeof(*t));
    if (t && !(t->fn = (void *(*)(void *))so_enter((void *)fn))) {
        free(t);
        return NULL;
    }
    if (t)
        t->arg = arg;
    return t;
}

static int bcn_so_pthread_create(pthread_t *th, void *attr, void *(*fn)(void *), void *arg)
{
    struct bcn_so_thr *t = so_thr(fn, arg);
    int r;
    if (!t)
        return 11; /* EAGAIN of Linux */
    if ((r = beam_rs_pthread_create(th, attr, so_thr_start, t)))
        free(t);
    return r;
}

static int bcn_so_thread_create(char *name, void *tid, void *(*func)(void *), void *args,
                                void *opts)
{
    static void *real;
    struct bcn_so_thr *t;
    int r;
    if (!so_erts("enif_thread_create", &real) || !(t = so_thr(func, args)))
        return EAGAIN;
    if ((r = ((int (*)(char *, void *, void *, void *, void *))real)(name, tid, so_thr_start, t,
                                                                        opts)))
        free(t);
    return r;
}

static int bcn_win_pthread_once(pthread_once_t *once, void (*init)(void))
{
    void *f = so_enter((void *)init);
    if (!f)
        return 12; /* ENOMEM of Linux */
    return linux_errno(pthread_once(once, (void (*)(void))f));
}

static int bcn_win_pthread_key_create(pthread_key_t *key, void (*dtor)(void *))
{
    void *f = so_enter((void *)dtor);
    if (dtor && !f)
        return 12;
    return linux_errno(pthread_key_create(key, (void (*)(void *))f));
}

static int bcn_win_cxa_atexit(void (*fn)(void *), void *arg, void *dso)
{
    void *f = so_enter((void *)fn);
    return f ? bcn_cxa_atexit((void (*)(void *))f, arg, dso) : -1;
}

static int bcn_win_cxa_thread_atexit(void (*fn)(void *), void *arg, void *dso)
{
    void *f = so_enter((void *)fn);
    return f ? bcn_cxa_thread_atexit((void (*)(void *))f, arg, dso) : -1;
}

static int bcn_win_cxa_thread_atexit_impl(void (*fn)(void *), void *arg, void *dso)
{
    void *f = so_enter((void *)fn);
    return f ? bcn_cxa_thread_atexit_impl((void (*)(void *))f, arg, dso) : -1;
}

static int bcn_win_atexit(void (*fn)(void))
{
    void *f = so_enter((void *)fn);
    return f ? atexit((void (*)(void))f) : -1;
}

static void bcn_win_qsort(void *base, size_t n, size_t size, int (*cmp)(const void *, const void *))
{
    qsort(base, n, size, (int (*)(const void *, const void *))so_enter_or((void *)cmp));
}

static void bcn_win_qsort_r(void *base, size_t n, size_t size,
                            int (*cmp)(const void *, const void *, void *), void *arg)
{
    qsort_r(base, n, size, (int (*)(const void *, const void *, void *))so_enter_or((void *)cmp),
            arg);
}

static void *bcn_win_bsearch(const void *key, const void *base, size_t n, size_t size,
                             int (*cmp)(const void *, const void *))
{
    return bsearch(key, base, n, size,
                   (int (*)(const void *, const void *))so_enter_or((void *)cmp));
}

static int bcn_win_dl_iterate_phdr(int (*cb)(void *, size_t, void *), void *data)
{
    return bcn_dl_iterate_phdr((int (*)(void *, size_t, void *))so_enter_or((void *)cb), data);
}

/* ErlNifResourceTypeInit of erl_nif.h (its layout is the ABI). */
struct bcn_rt_init {
    void *dtor, *stop, *down;
    int members;
    void *dyncall;
};

typedef void *(*bcn_open_rt_fn)(void *, const char *, const char *, void *, int, int *);
typedef void *(*bcn_init_rt_fn)(void *, const char *, const struct bcn_rt_init *, int, int *);

static void *bcn_win_open_resource_type(void *env, const char *module, const char *name,
                                        void *dtor, int flags, int *tried)
{
    static void *real;
    void *f = so_enter(dtor);
    if ((dtor && !f) || !so_erts("enif_open_resource_type", &real))
        return NULL;
    return ((bcn_open_rt_fn)real)(env, module, name, f, flags, tried);
}

/* A copy of the first MEMBERS callbacks of INIT, with enter stubs. */
static int so_rt_init(struct bcn_rt_init *c, const struct bcn_rt_init *init, int members)
{
    memset(c, 0, sizeof(*c));
    c->members = members;
    switch (members) {
    case 4:
        if (init->dyncall && !(c->dyncall = so_enter(init->dyncall)))
            return 0;
        /* fall through */
    case 3:
        if (init->down && !(c->down = so_enter(init->down)))
            return 0;
        /* fall through */
    case 2:
        if (init->stop && !(c->stop = so_enter(init->stop)))
            return 0;
        /* fall through */
    case 1:
        if (init->dtor && !(c->dtor = so_enter(init->dtor)))
            return 0;
        /* fall through */
    default:
        return 1;
    }
}

static void *bcn_win_open_resource_type_x(void *env, const char *name,
                                          const struct bcn_rt_init *init, int flags, int *tried)
{
    static void *real;
    struct bcn_rt_init c;
    if (!so_erts("enif_open_resource_type_x", &real) || !so_rt_init(&c, init, 3))
        return NULL;
    return ((bcn_init_rt_fn)real)(env, name, &c, flags, tried);
}

static void *bcn_win_init_resource_type(void *env, const char *name,
                                        const struct bcn_rt_init *init, int flags, int *tried)
{
    static void *real;
    struct bcn_rt_init c;
    if (!so_erts("enif_init_resource_type", &real))
        return NULL;
    if (init->members < 0 || init->members > 4) /* ERTS refuses it */
        return ((bcn_init_rt_fn)real)(env, name, init, flags, tried);
    if (!so_rt_init(&c, init, init->members))
        return NULL;
    return ((bcn_init_rt_fn)real)(env, name, &c, flags, tried);
}

static uint64_t bcn_win_schedule_nif(void *env, const char *fun_name, int flags, void *fp,
                                     int argc, const uint64_t *argv)
{
    static void *real, *badarg;
    void *f = so_enter(fp);
    if (!so_erts("enif_schedule_nif", &real) || !so_erts("enif_make_badarg", &badarg))
        abort();
    if (!f)
        return ((uint64_t (*)(void *))badarg)(env);
    return ((uint64_t (*)(void *, const char *, int, void *, int, const uint64_t *))real)(
        env, fun_name, flags, f, argc, argv);
}

/* enif_set_option(env, opt, ...): ERL_NIF_OPT_ON_HALT (2) and
 * ERL_NIF_OPT_ON_UNLOAD_THREAD (3) take a function. The variadic argument
 * of AAPCS64 is in x2, as this third argument. */
static int bcn_win_set_option(void *env, int opt, void *fn)
{
    static void *real;
    void *f = fn;
    if (!so_erts("enif_set_option", &real))
        return EINVAL;
    if ((opt == 2 || opt == 3) && fn && !(f = so_enter(fn)))
        return ENOMEM;
    return ((int (*)(void *, int, ...))real)(env, opt, f);
}

/* The unwinder calls the callback of _Unwind_Backtrace(), and the
 * function exception_cleanup of an exception (_Unwind_DeleteException()). */
int bcn_unwind_backtrace(int (*)(void *, void *), void *) __asm__("_Unwind_Backtrace");
void bcn_unwind_delete_exception(void *) __asm__("_Unwind_DeleteException");

static int bcn_win_unwind_backtrace(int (*fn)(void *, void *), void *arg)
{
    void *f = so_enter((void *)fn);
    if (!f)
        return 3; /* _URC_FATAL_PHASE1_ERROR */
    return bcn_unwind_backtrace((int (*)(void *, void *))f, arg);
}

static void bcn_win_unwind_delete_exception(void *exc)
{
    void **cleanup = (void **)((char *)exc + 8); /* _Unwind_Exception */
    if (*cleanup)
        *cleanup = so_enter_or(*cleanup);
    bcn_unwind_delete_exception(exc);
}

/* The error handler of enif_dlopen() and enif_dlsym(). */
static void *bcn_win_dlopen(const char *lib, void (*err)(void *, const char *), void *arg)
{
    static void *real;
    void *f = so_enter((void *)err);
    if ((err && !f) || !so_erts("enif_dlopen", &real))
        return NULL;
    return ((void *(*)(const char *, void *, void *))real)(lib, f, arg);
}

static void *bcn_win_dlsym(void *h, const char *sym, void (*err)(void *, const char *), void *arg)
{
    static void *real;
    void *f = so_enter((void *)err);
    if ((err && !f) || !so_erts("enif_dlsym", &real))
        return NULL;
    return ((void *(*)(void *, const char *, void *, void *))real)(h, sym, f, arg);
}

static const struct {
    const char *name;
    void *addr;
} bcn_so_win_shims[] = {
    { "_Unwind_Backtrace", (void *)bcn_win_unwind_backtrace },
    { "_Unwind_DeleteException", (void *)bcn_win_unwind_delete_exception },
    { "__cxa_atexit", (void *)bcn_win_cxa_atexit },
    { "__cxa_thread_atexit", (void *)bcn_win_cxa_thread_atexit },
    { "__cxa_thread_atexit_impl", (void *)bcn_win_cxa_thread_atexit_impl },
    { "atexit", (void *)bcn_win_atexit },
    { "bsearch", (void *)bcn_win_bsearch },
    { "dl_iterate_phdr", (void *)bcn_win_dl_iterate_phdr },
    { "enif_dlopen", (void *)bcn_win_dlopen },
    { "enif_dlsym", (void *)bcn_win_dlsym },
    { "enif_init_resource_type", (void *)bcn_win_init_resource_type },
    { "enif_open_resource_type", (void *)bcn_win_open_resource_type },
    { "enif_open_resource_type_x", (void *)bcn_win_open_resource_type_x },
    { "enif_schedule_nif", (void *)bcn_win_schedule_nif },
    { "enif_set_option", (void *)bcn_win_set_option },
    { "pthread_key_create", (void *)bcn_win_pthread_key_create },
    { "pthread_once", (void *)bcn_win_pthread_once },
    { "qsort", (void *)bcn_win_qsort },
    { "qsort_r", (void *)bcn_win_qsort_r },
};

/* The shim of aarch64 of NAME (a thread of the library, and on Windows
 * the shims above), or NULL. */
static void *so_a64_shim(const char *name)
{
    size_t k;
    if (!strcmp(name, "pthread_create"))
        return (void *)bcn_so_pthread_create;
    if (!strcmp(name, "enif_thread_create"))
        return (void *)bcn_so_thread_create;
    if (!so_win())
        return NULL;
    for (k = 0; k < sizeof(bcn_so_win_shims) / sizeof(bcn_so_win_shims[0]); k++)
        if (!strcmp(name, bcn_so_win_shims[k].name))
            return bcn_so_win_shims[k].addr;
    return NULL;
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

#if defined(__aarch64__)
extern char __executable_start[], __etext[]; /* the text of the program */

/* The import I at A is a variable of the program. The type of the symbol
 * says it when the linker of the library saw the C library. A compiler
 * writes no type for a name of another file (stdout), and the linker of
 * beam_com_cc has only such files: then a function is in the text of the
 * program. The text also has the constants of the program. */
static int so_is_variable(bcn_so_t *s, size_t i, uintptr_t a)
{
    int type = s->syms[i].st_info & 15;

    if (type != BCN_STT_NOTYPE)
        return type == BCN_STT_OBJECT;
    return a < (uintptr_t)__executable_start || a >= (uintptr_t)__etext ||
           strncmp(so_name(s, i), "in6addr_", 8) == 0;
}
#endif

/* The address that the library gets for the import I at A: on aarch64,
 * the stub of a function. */
static int so_import(bcn_so_t *s, size_t i, uintptr_t a, uintptr_t *out)
{
#if defined(__aarch64__)
    if (a && !so_is_variable(s, i, a)) {
        if (!s->stub_of[i]) {
            if (s->nstubs >= s->stub_cap)
                return fail(&s->l, "too many stubs");
            so_stub_write(s->stubs + s->nstubs * BCN_SO_STUB, a, so_va_name(so_name(s, i), 0));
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

/* The thread-local symbol I of a library that S needs: the offset of its
 * module in beam_com_nif_tls and its offset there. */
static int so_dep_tls(bcn_so_t *s, size_t i, size_t *mod, uint64_t *val)
{
    const char *name = i < s->nsyms ? so_name(s, i) : NULL;
    const struct bcn_global *g = name ? so_dep_sym(s, name) : NULL;
    if (!g || g->type != BCN_STT_TLS)
        return fail(&s->l, "the library uses the thread-local data %.100s, which no library "
                           "that it needs has", name ? name : "?");
    *mod = g->tls_mod;
    *val = g->tls_val;
    return 1;
}

/* The offset from the thread pointer of the TLS symbol I + ADDEND. */
static int so_tpoff(bcn_so_t *s, size_t i, int64_t addend, uint64_t *out)
{
    if (i && i < s->nsyms && s->syms[i].st_shndx == BCN_SHN_UNDEF) {
        size_t mod;
        uint64_t val;
        if (!so_dep_tls(s, i, &mod, &val))
            return 0;
        *out = (uint64_t)(bcn_tls_tpoff + (intptr_t)mod) + val + (uint64_t)addend;
        return 1;
    }
    if (i >= s->nsyms)
        return fail(&s->l, "a relocation names the symbol %zu, and the library has %zu", i, s->nsyms);
    if (!s->l.tls_size)
        return fail(&s->l, "a TLS relocation, and the library has no thread-local data");
    *out = (uint64_t)(bcn_tls_tpoff + (intptr_t)s->l.tls_off) + (i ? s->syms[i].st_value : 0) +
           (uint64_t)addend;
    return 1;
}

#if defined(__x86_64__)
/* The initial exec model of x86_64 (R_X86_64_TPOFF64) reads the thread
 * data at %fs plus an offset from the thread pointer. The first word of
 * the TIB, the thread pointer of the program, is its address (%fs:0).
 *
 *   - Linux: the %fs of each thread of pthread_create() is its TIB. The
 *     main thread has the %fs 0: when the load runs there, the loader
 *     gives it the TIB (arch_prctl()).
 *   - OpenBSD and NetBSD: Cosmopolitan keeps the TIB in %fs of each
 *     thread, and its own code reads %fs (__morph_tls()).
 *   - FreeBSD: Cosmopolitan keeps the TIB in %gs, and thr_new() also
 *     gives each new thread the TIB in %fs (tls_base). The main thread
 *     has the %fs 0: the loader gives it the TIB (sysarch()).
 *
 * On Windows and macOS, a program cannot set %fs, and the loader changes
 * the instructions of the library (so_fs_code()). */
static long so_arch_prctl(long code, long arg)
{
    long r;
    __asm__ volatile("syscall" : "=a"(r) : "a"(158L), "D"(code), "S"(arg) : "rcx", "r11", "memory");
    return r;
}

/* sysarch() of FreeBSD (165): 0, or the error. The carry flag tells an
 * error. PARMS is the address of the value. */
static long so_sysarch(long op, void *parms)
{
    long r;
    unsigned char cf;
    __asm__ volatile("syscall\n\tsetc %1"
                     : "=a"(r), "=q"(cf)
                     : "a"(165L), "D"(op), "S"(parms)
                     : "rcx", "rdx", "r11", "memory", "cc");
    return cf ? (r ? r : -1) : 0;
}

#define SO_IE_TEXT "the library uses the initial exec model of thread-local data"

static int so_ie_ok(bcn_so_t *s)
{
    uint64_t fs = 0, tib = (uint64_t)(uintptr_t)__get_tls();
    if (IsOpenbsd() || IsNetbsd()) {
        /* The code of the program reads %fs, so %fs:0 can be read. */
        __asm__ volatile("mov %%fs:0,%0" : "=r"(fs));
        if (fs == tib)
            return 1;
        return fail(&s->l, SO_IE_TEXT ", and %%fs is not the thread pointer");
    }
    if (IsFreebsd()) {
        if (so_sysarch(128 /* AMD64_GET_FSBASE */, &fs))
            return fail(&s->l, SO_IE_TEXT ", and %%fs cannot be read");
        if (fs == tib || (!fs && !so_sysarch(129 /* AMD64_SET_FSBASE */, &tib)))
            return 1;
        return fail(&s->l, SO_IE_TEXT ", and %%fs is not the thread pointer");
    }
    if (!IsLinux())
        return fail(&s->l, SO_IE_TEXT ", which the loader does not support here");
    if (so_arch_prctl(0x1003 /* ARCH_GET_FS */, (long)(uintptr_t)&fs))
        return fail(&s->l, SO_IE_TEXT ", and %%fs cannot be read");
    if (fs == tib || (!fs && !so_arch_prctl(0x1002 /* ARCH_SET_FS */, (long)tib)))
        return 1;
    return fail(&s->l, SO_IE_TEXT ", and %%fs is not the thread pointer");
}
#endif

/* The address of the symbol I, for a relocation of type TYPE. */
static int so_sym(bcn_so_t *s, size_t i, uintptr_t *out)
{
    const struct bcn_global *dep;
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
        /* A unique symbol (a static member of a template, or a static
         * variable of an inline function) is one object in the process:
         * the copy of a library that the library needs wins. */
        if (bind == BCN_STB_GNU_UNIQUE && (name = so_name(s, i)) && (dep = so_dep_sym(s, name)) &&
            dep->type != BCN_STT_TLS) {
            *out = dep->addr;
            return 1;
        }
        *out = sym->st_shndx == BCN_SHN_ABS ? (uintptr_t)sym->st_value
                                            : (uintptr_t)(s->base + sym->st_value);
        return 1;
    }
    if (!(name = so_name(s, i)))
        return fail(&s->l, "a symbol has no name");
    /* The old name of glibc. The C++ headers of GCC for a glibc before 2.34
     * have a weak reference to it: "has the program threads?". With no
     * address, std::mutex takes no lock, and std::shared_ptr counts with
     * no atomic operation. */
    if (!strcmp(name, "__pthread_key_create"))
        name = "pthread_key_create";
#if defined(__aarch64__)
    {
        /* setjmp() and longjmp() of the library: no stub, because they
         * run with the registers of the library (so_lib()). */
        int known;
        if ((a = so_lib_jmp(name, &known))) {
            *out = (uintptr_t)a;
            return 1;
        }
        if (known)
            return fail(&s->l, "no memory for setjmp() of the library");
    }
    if ((a = so_a64_shim(name)))
        return so_import(s, i, (uintptr_t)a, out);
#endif
    if ((a = bcn_ep_shim(name)) || (a = bcn_net_shim(name)))
        return so_import(s, i, (uintptr_t)a, out);
    /* strerror_r() of glibc gives the text (GNU), and the one of musl
     * gives 0 or an error number (POSIX, as __xpg_strerror_r() of glibc). */
    if (!strcmp(name, "strerror_r"))
        return so_import(s, i, s->glibc ? (uintptr_t)bcn_so_gnu_strerror_r
                                        : (uintptr_t)bcn_so_xpg_strerror_r, out);
    for (k = 0; !s->glibc && k < sizeof(bcn_so_musl) / sizeof(bcn_so_musl[0]); k++)
        if (!strcmp(name, bcn_so_musl[k].name))
            return so_import(s, i, (uintptr_t)bcn_so_musl[k].addr, out);
    for (k = 0; k < sizeof(bcn_so_shims) / sizeof(bcn_so_shims[0]); k++)
        if (!strcmp(name, bcn_so_shims[k].name))
            return so_import(s, i, (uintptr_t)bcn_so_shims[k].addr, out);
    for (k = 0; k < sizeof(bcn_so_glibc) / sizeof(bcn_so_glibc[0]); k++)
        if (!strcmp(name, bcn_so_glibc[k].name))
            return so_import(s, i, (uintptr_t)bcn_so_glibc[k].addr, out);
    /* The program, and the libraries that the library needs: a name of
     * the C++ runtime comes from these libraries first. A function of
     * such a library needs no stub: it runs with the registers of the
     * library. */
    dep = so_dep_sym(s, name);
    if (dep && dep->type == BCN_STT_TLS)
        return fail(&s->l, "the library takes the address of %.100s, a thread-local "
                           "symbol of another library", name);
    if (dep && dep->type == BCN_STT_GNU_IFUNC)
        return fail(&s->l, "the library needs %.100s, an indirect function (STT_GNU_IFUNC) of "
                           "another library", name);
    if (dep && so_cxx_name(name)) {
        *out = dep->addr;
        return 1;
    }
    a = s->l.lookup(name);
    if (a)
        return so_import(s, i, (uintptr_t)a, out);
    if (dep) {
        *out = dep->addr;
        return 1;
    }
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

/* Gives each page of the N pages at MAP the protection PROT[page]. */
static int so_protect(bcn_so_t *s, void *map, const unsigned char *prot, size_t n, uint64_t page)
{
    size_t j, k;
    for (j = 0; j < n; j = k) {
        for (k = j; k < n && prot[k] == prot[j]; k++)
            ;
        if (mprotect((uint8_t *)map + j * page, (k - j) * page, prot[j]))
            return fail(&s->l, "the pages of the library cannot get their protection: %s",
                        strerror(errno));
    }
    return 1;
}

/* An IRELATIVE relocation: the value at OFF is the result of the
 * resolver at ADDEND. The resolvers run after the relocations, when the
 * code is executable (so_irelative()). */
static int so_irel_add(bcn_so_t *s, uint64_t off, uint64_t addend)
{
    if (s->nirel == s->irel_cap) {
        size_t cap = s->irel_cap ? s->irel_cap * 2 : 16;
        uint64_t *n = realloc(s->irel, cap * 2 * sizeof(*n));
        if (!n)
            return fail(&s->l, "no memory");
        s->irel = n;
        s->irel_cap = cap;
    }
    s->irel[2 * s->nirel] = off;
    s->irel[2 * s->nirel + 1] = addend;
    s->nirel++;
    return 1;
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
            if (si && si < s->nsyms && s->syms[si].st_shndx == BCN_SHN_UNDEF) {
                size_t mod;
                uint64_t val;
                if (!so_dep_tls(s, si, &mod, &val))
                    return 0;
                put64(p, (uint64_t)mod);
                break;
            }
            if (!s->l.tls_size)
                return fail(&s->l, "a TLS relocation, and the library has no thread-local data");
            put64(p, (uint64_t)s->l.tls_off);
            break;
        case R_X86_64_DTPOFF64:
            if (si && si < s->nsyms && s->syms[si].st_shndx == BCN_SHN_UNDEF) {
                size_t mod;
                uint64_t val;
                if (!so_dep_tls(s, si, &mod, &val))
                    return 0;
                put64(p, val + (uint64_t)r[i].r_addend);
                break;
            }
            if (si >= s->nsyms)
                return fail(&s->l, "a relocation names the symbol %zu, and the library has %zu", (size_t)si, s->nsyms);
            put64(p, s->syms[si].st_value + (uint64_t)r[i].r_addend);
            break;
        case R_X86_64_TPOFF64: {
            uint64_t off;
            if ((!s->fs_wanted && !so_ie_ok(s)) || !so_tpoff(s, si, r[i].r_addend, &off))
                return 0;
            put64(p, off);
            break;
        }
        case R_X86_64_IRELATIVE:
            if (!so_irel_add(s, r[i].r_offset, (uint64_t)r[i].r_addend))
                return 0;
            break;
#else
        case R_AARCH64_IRELATIVE:
            if (!so_irel_add(s, r[i].r_offset, (uint64_t)r[i].r_addend))
                return 0;
            break;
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
            /* The copy of so_lib(): the function runs with the registers
             * of the library. */
            if (!so_lib())
                return fail(&s->l, "no memory for the TLS descriptors");
            put64(p, (uint64_t)(uintptr_t)SO_LIB(bcn_so_lib_tlsdesc));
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
            if (si && si < s->nsyms && s->syms[si].st_shndx == BCN_SHN_UNDEF) {
                size_t mod;
                uint64_t val;
                if (!so_dep_tls(s, si, &mod, &val))
                    return 0;
                put64(p, (uint64_t)mod);
                break;
            }
            if (!s->l.tls_size)
                return fail(&s->l, "a TLS relocation, and the library has no thread-local data");
            put64(p, (uint64_t)s->l.tls_off);
            break;
        case R_AARCH64_TLS_DTPREL64:
            if (si && si < s->nsyms && s->syms[si].st_shndx == BCN_SHN_UNDEF) {
                size_t mod;
                uint64_t val;
                if (!so_dep_tls(s, si, &mod, &val))
                    return 0;
                put64(p, val + (uint64_t)r[i].r_addend);
                break;
            }
            if (si >= s->nsyms)
                return fail(&s->l, "a relocation names the symbol %zu, and the library has %zu", (size_t)si, s->nsyms);
            put64(p, s->syms[si].st_value + (uint64_t)r[i].r_addend);
            break;
#endif
        default:
            return fail(&s->l, "the relocation type %u is not supported", type);
        }
    }
    return 1;
}

#if defined(__aarch64__)
static uint64_t get64(const uint8_t *p)
{
    uint64_t v;
    memcpy(&v, p, 8);
    return v;
}

/* The value of the pointer at P with the encoding ENC of DWARF (absolute
 * or relative to P; 4 or 8 bytes). 0 when the loader does not read the
 * encoding. */
static uintptr_t so_eh_pointer(const uint8_t *p, int enc)
{
    int64_t v;
    switch (enc & 0x0f) {
    case 0x00: case 0x04: case 0x0c: v = (int64_t)get64(p); break; /* 8 bytes */
    case 0x03: v = (int64_t)get32(p); break;                       /* udata4 */
    case 0x0b: v = (int32_t)get32(p); break;                       /* sdata4 */
    default: return 0;
    }
    switch (enc & 0x70) {
    case 0x00: return (uintptr_t)v;
    case 0x10: return (uintptr_t)p + (uintptr_t)v; /* pcrel */
    default: return 0;
    }
}

static const uint8_t *so_uleb(const uint8_t *p, const uint8_t *end)
{
    while (p < end && (*p & 0x80))
        p++;
    return p < end ? p + 1 : end;
}

/* Windows: the unwinder of the program calls the personality routine of
 * each CIE of the library (rust_eh_personality, __gcc_personality_v0),
 * so it must get an enter stub. The compilers give a shared object the
 * routine through a slot (DW_EH_PE_indirect, as DW.ref.rust_eh_personality):
 * the slot gets the stub. A CIE with the address of the routine itself
 * gets the stub in place of the address: an absolute or a relative value
 * of 8 bytes holds it, and a relative value of 4 bytes becomes the
 * address of a new slot in the page after the image (s->near). It runs
 * after the relocations, while each page is writable. */
static int so_personality(bcn_so_t *s, const bcn_phdr *ehfp)
{
    const uint8_t *hdr, *p, *end;
    int32_t rel;
    if (!ehfp || ehfp->p_memsz < 8 || !so_in(s, ehfp->p_vaddr, 8))
        return 1;
    hdr = s->base + ehfp->p_vaddr;
    if (hdr[0] != 1 || hdr[1] != 0x1b)
        return 1; /* the load fails later */
    memcpy(&rel, hdr + 4, 4);
    p = hdr + 4 + rel;
    end = s->base + s->hi;
    if (p < s->base + s->lo || p > end)
        return 1;
    while (end - p >= 8) {
        uint32_t len = get32(p);
        const uint8_t *body = p + 4, *next, *q, *nul;
        const char *aug, *c;
        if (len == 0 || len == 0xffffffffu || len > (size_t)(end - body))
            break;
        next = body + len;
        if (len >= 6 && get32(body) == 0) { /* a CIE */
            aug = (const char *)body + 5;
            if (!(nul = memchr(aug, 0, (size_t)(next - (const uint8_t *)aug))))
                break;
            if (aug[0] == 'z' && strchr(aug, 'P')) {
                q = so_uleb(nul + 1, next);  /* the code alignment */
                q = so_uleb(q, next);        /* the data alignment */
                q = body[4] == 1 ? q + 1 : so_uleb(q, next); /* the register of the return */
                q = so_uleb(q, next);        /* the length of the data */
                for (c = aug + 1; *c && q < next; c++) {
                    if (*c == 'P') {
                        uint8_t *encp = (uint8_t *)q++;
                        int enc = *encp, wide = (enc & 0x0f) == 0x00 || (enc & 0x0f) == 0x04 ||
                                                (enc & 0x0f) == 0x0c;
                        uintptr_t a, f;
                        void *e;
                        if (q + (wide ? 8 : 4) > next || !(a = so_eh_pointer(q, enc)))
                            return fail(&s->l, "a personality routine has the pointer encoding "
                                               "0x%x, which the loader does not read", enc);
                        if (enc & 0x80) { /* a slot */
                            if (a < (uintptr_t)s->base + s->lo || a + 8 > (uintptr_t)s->base + s->hi)
                                break;
                            f = (uintptr_t)get64((const uint8_t *)a);
                        } else {
                            f = a;
                        }
                        if (f < (uintptr_t)s->base + s->lo || f >= (uintptr_t)s->base + s->hi)
                            break; /* not a function of the library, or a stub already */
                        if (!(e = so_enter((void *)f)))
                            return fail(&s->l, "no memory for the stub of a personality routine");
                        if (enc & 0x80) {
                            put64((uint8_t *)a, (uint64_t)(uintptr_t)e);
                        } else if (wide) {
                            /* The stub in place of the address. */
                            put64((uint8_t *)q, (enc & 0x70) == 0x10
                                                    ? (uint64_t)((uintptr_t)e - (uintptr_t)q)
                                                    : (uint64_t)(uintptr_t)e);
                        } else {
                            /* 4 bytes, relative: a new slot, and the encoding of a slot. */
                            int64_t d;
                            uint8_t *slot;
                            if (!s->near || s->near_used + 8 > s->near_size)
                                return fail(&s->l, "no room for the slot of a personality routine");
                            slot = s->near + s->near_used;
                            d = (int64_t)((uintptr_t)slot - (uintptr_t)q);
                            if (d != (int32_t)d)
                                return fail(&s->l, "the slot of a personality routine is too far");
                            put64(slot, (uint64_t)(uintptr_t)e);
                            s->near_used += 8;
                            put32((uint8_t *)q, (uint32_t)(int32_t)d);
                            *encp = (uint8_t)(0x80 | 0x10 | 0x0b); /* indirect, pcrel, sdata4 */
                        }
                        break;
                    } else if (*c == 'L' || *c == 'R') {
                        q++;
                    } else if (*c != 'S' && *c != 'B') {
                        break;
                    }
                }
            }
        }
        p = next;
    }
    return 1;
}
#endif

#if defined(__aarch64__)
/*
 * Signed return addresses (pointer authentication of ARMv8.3). The GCC of
 * Ubuntu and of other systems compiles aarch64 code with
 * -mbranch-protection=standard: a function signs its return address with
 * PACIASP, and the CFI marks the signed part (DW_CFA_AARCH64_negate_ra_state).
 * The unwinder of Cosmopolitan does not authenticate a return address,
 * and it stops at such a frame: an exception of C++ never gets to its
 * handler. The loader removes the signatures from the library. Each
 * instruction that signs or authenticates the return address becomes NOP
 * (RETAA and RETAB become RET), and each DW_CFA_AARCH64_negate_ra_state
 * becomes DW_CFA_nop. A CPU with no pointer authentication runs these
 * instructions as NOP already. It runs after the relocations, while each
 * page is writable.
 */
static void so_pac_code(uint8_t *p, size_t n)
{
    uint32_t *w = (uint32_t *)(void *)p, *end = w + n / 4;
    for (; w < end; w++) {
        uint32_t v = *w;
        /* HINT #24 to #31: PACIAZ, PACIASP, PACIBZ, PACIBSP, AUTIAZ,
         * AUTIASP, AUTIBZ, AUTIBSP. */
        if ((v & ~(7u << 5)) == 0xd503231fu)
            *w = 0xd503201fu; /* nop */
        else if (v == 0xd65f0bffu || v == 0xd65f0fffu) /* retaa, retab */
            *w = 0xd65f03c0u;                          /* ret */
    }
}

/* The size of a pointer of the encoding ENC of the CFI, or -1 for a
 * variable size (LEB128), or -2 for an encoding that the loader does not
 * know. */
static int so_eh_size(int enc)
{
    switch (enc & 0x0f) {
    case 0x00: case 0x04: case 0x0c: return 8;
    case 0x02: case 0x0a: return 2;
    case 0x03: case 0x0b: return 4;
    case 0x01: case 0x09: return -1;
    default: return -2;
    }
}

/* The ULEB128 at P in *V, and the byte after it. */
static const uint8_t *so_uleb_val(const uint8_t *p, const uint8_t *end, uint64_t *v)
{
    unsigned shift = 0;
    *v = 0;
    while (p < end) {
        uint8_t b = *p++;
        if (shift < 64)
            *v |= (uint64_t)(b & 0x7f) << shift;
        shift += 7;
        if (!(b & 0x80))
            break;
    }
    return p;
}

static const uint8_t *so_eh_skip(const uint8_t *p, const uint8_t *end, int enc)
{
    int n = so_eh_size(enc);
    if (n == -1)
        return so_uleb(p, end);
    if (n < 0 || n > end - p)
        return end;
    return p + n;
}

/* The instructions of the CFI in [P, END): each
 * DW_CFA_AARCH64_negate_ra_state becomes DW_CFA_nop. An instruction that
 * the loader does not know stops the walk. */
static void so_pac_cfi(uint8_t *p, uint8_t *end, int enc)
{
    while (p < end) {
        uint8_t op = *p++;
        const uint8_t *q = p;
        uint64_t len;
        switch (op >> 6) {
        case 1: continue;                      /* DW_CFA_advance_loc */
        case 2: p = (uint8_t *)so_uleb(p, end); continue; /* DW_CFA_offset */
        case 3: continue;                      /* DW_CFA_restore */
        }
        switch (op) {
        case 0x00: case 0x0a: case 0x0b: break; /* nop, remember and restore the state */
        case 0x2d: p[-1] = 0x00; break;          /* DW_CFA_AARCH64_negate_ra_state */
        case 0x01: q = so_eh_skip(p, end, enc); break; /* DW_CFA_set_loc */
        case 0x02: q = p + 1; break;
        case 0x03: q = p + 2; break;
        case 0x04: q = p + 4; break;
        case 0x06: case 0x07: case 0x08: case 0x0d: case 0x0e: case 0x13: case 0x2e:
            q = so_uleb(p, end); /* one LEB128 */
            break;
        case 0x05: case 0x09: case 0x0c: case 0x11: case 0x12: case 0x14: case 0x15: case 0x2f:
            q = so_uleb(so_uleb(p, end), end); /* two LEB128 */
            break;
        case 0x0f: case 0x10: case 0x16: /* expressions: (a register,) a length, the bytes */
            if (op != 0x0f)
                p = (uint8_t *)so_uleb(p, end);
            p = (uint8_t *)so_uleb_val(p, end, &len);
            q = len <= (uint64_t)(end - p) ? p + len : end;
            break;
        default:
            return;
        }
        if (q > end)
            return;
        p = (uint8_t *)q;
    }
}

/* The CIE at C: its encoding of pointers (R), and 1 when it has
 * augmentation data (z). The start of its instructions goes to *INSN.
 * 0 for a CIE that the loader does not read. */
static int so_pac_cie(const uint8_t *c, const uint8_t *next, int *enc, int *z, const uint8_t **insn)
{
    const char *aug = (const char *)c + 5, *a;
    const uint8_t *nul = memchr(aug, 0, (size_t)(next - (const uint8_t *)aug)), *q, *data_end;
    uint64_t len;
    if (!nul || strchr(aug, 'e')) /* "eh": an old form */
        return 0;
    q = so_uleb(nul + 1, next);                  /* the code alignment */
    q = so_uleb(q, next);                        /* the data alignment */
    q = c[4] == 1 ? q + 1 : so_uleb(q, next);   /* the register of the return */
    *enc = 0;
    *z = aug[0] == 'z';
    if (!*z) {
        *insn = q;
        return q <= next;
    }
    q = so_uleb_val(q, next, &len);
    if (len > (uint64_t)(next - q))
        return 0;
    data_end = q + len;
    for (a = aug + 1; *a && q < data_end; a++) {
        if (*a == 'R')
            *enc = *q++;
        else if (*a == 'L')
            q++;
        else if (*a == 'P')
            q = so_eh_skip(q + 1, data_end, q[0]);
        else if (*a != 'S' && *a != 'B' && *a != 'G')
            return 0;
    }
    *insn = data_end;
    return 1;
}

static void so_pac(bcn_so_t *s, const bcn_phdr *ph, unsigned phnum, const bcn_phdr *ehfp)
{
    const uint8_t *hdr;
    uint8_t *p, *end;
    unsigned i;
    int32_t rel;

    for (i = 0; i < phnum; i++)
        if (ph[i].p_type == BCN_PT_LOAD && (ph[i].p_flags & BCN_PF_X) && ph[i].p_filesz &&
            so_in(s, ph[i].p_vaddr, ph[i].p_filesz))
            so_pac_code(s->base + ph[i].p_vaddr, (size_t)ph[i].p_filesz);
    if (!ehfp || ehfp->p_memsz < 8 || !so_in(s, ehfp->p_vaddr, 8))
        return;
    hdr = s->base + ehfp->p_vaddr;
    if (hdr[0] != 1 || hdr[1] != 0x1b)
        return;
    memcpy(&rel, hdr + 4, 4);
    p = (uint8_t *)hdr + 4 + rel;
    end = s->base + s->hi;
    if (p < s->base + s->lo || p > end)
        return;
    while (end - p >= 8) {
        uint32_t len = get32(p), id;
        uint8_t *body = p + 4, *next;
        const uint8_t *insn, *cie;
        int enc, z;
        if (len == 0 || len == 0xffffffffu || len < 4 || len > (size_t)(end - body))
            break;
        next = body + len;
        id = get32(body);
        if (id == 0) { /* a CIE */
            if (len >= 6 && so_pac_cie(body, next, &enc, &z, &insn))
                so_pac_cfi((uint8_t *)insn, next, enc);
        } else if (id <= (size_t)(body - (s->base + s->lo))) { /* an FDE */
            const uint8_t *q;
            uint32_t clen;
            cie = body - id;
            clen = get32(cie);
            if (clen >= 6 && clen <= (size_t)(end - cie - 4) && get32(cie + 4) == 0 &&
                so_pac_cie(cie + 4, cie + 4 + clen, &enc, &z, &insn)) {
                q = so_eh_skip(body + 4, next, enc);   /* the start */
                q = so_eh_skip(q, next, enc & 0x0f);   /* the size */
                if (z) {                               /* the augmentation data */
                    uint64_t alen;
                    q = so_uleb_val(q, next, &alen);
                    q = alen <= (uint64_t)(next - q) ? q + alen : next;
                }
                so_pac_cfi((uint8_t *)q, next, enc);
            }
        }
        p = next;
    }
}
#endif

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

/* Calls the constructor F. */
static int so_init_call(bcn_so_t *s, uintptr_t f)
{
    static char *argv[] = { NULL };
#if defined(__aarch64__)
    void *e = so_enter((void *)f);
    if (!e)
        return fail(&s->l, "no memory for a stub");
    f = (uintptr_t)e;
#endif
    ((bcn_so_init_fn)f)(0, argv, environ);
    return 1;
}

/* The resolvers of the IRELATIVE relocations (GCC target_clones, and
 * other functions with a version for each set of instructions). Each
 * resolver gets no information of the CPU from the loader: on x86_64,
 * glibc gives a resolver no argument, and the resolver reads cpuid. On
 * aarch64, the loader gives the hwcap 0, so the resolver takes the
 * version for all CPUs. The page of each value must be writable. */
typedef uint64_t (*bcn_so_ifunc_fn)(uint64_t, void *);

static int so_irelative(bcn_so_t *s, const bcn_phdr *ph, unsigned phnum, const unsigned char *prot,
                        uint64_t page)
{
    size_t i;
    for (i = 0; i < s->nirel; i++) {
        uint64_t off = s->irel[2 * i];
        uintptr_t f = (uintptr_t)(s->base + s->irel[2 * i + 1]);
        uint64_t v = 0;
        if (!so_init_ok(s, f, ph, phnum))
            return fail(&s->l, "the resolver of an IRELATIVE relocation is outside the code of "
                               "the library");
        if (off < s->lo || !(prot[(off - s->lo) / page] & PROT_WRITE))
            return fail(&s->l, "an IRELATIVE relocation is in a page that is not writable");
        if (bcn_constructors) {
#if defined(__aarch64__)
            void *e = so_enter((void *)f);
            if (!e)
                return fail(&s->l, "no memory for a stub");
            f = (uintptr_t)e;
#endif
            v = ((bcn_so_ifunc_fn)f)(0, NULL);
        }
        put64(s->base + off, v);
    }
    return 1;
}

/*
 * so_raw_scan(): the raw system calls of Linux in the code of the library
 * (so_raw_trap(), above). The unwind table gives the start and the size
 * of each function. On x86_64, the length decoder of XED reads each
 * instruction of each function, and each syscall (0f 05) becomes ud2 (0f
 * 0b): the same bytes in another instruction do not change. On aarch64,
 * each svc #0 becomes a branch to its stub (so_raw_stub_write()). The
 * scan of a function that XED cannot read stops at that instruction. On
 * aarch64, it also changes the reads of CTR_EL0 and ic ivau, which
 * Windows does not permit. It runs after the relocations, while each page is
 * writable.
 */
#if defined(__x86_64__)
#include <third_party/xed/x86.h>
#endif

static const uint8_t *so_raw_uleb(const uint8_t *p, const uint8_t *end, uint64_t *v)
{
    unsigned shift = 0;
    *v = 0;
    while (p < end) {
        uint8_t b = *p++;
        if (shift < 64)
            *v |= (uint64_t)(b & 0x7f) << shift;
        shift += 7;
        if (!(b & 0x80))
            return p;
    }
    return NULL;
}

/* The pointer at P of the encoding ENC of the CFI in *V, and the byte
 * after it, or NULL for an encoding that the loader does not read. */
static const uint8_t *so_raw_ptr(const uint8_t *p, const uint8_t *end, int enc, uint64_t *v)
{
    const uint8_t *q;
    uint64_t x = 0;
    size_t n;
    if (!p)
        return NULL;
    switch (enc & 0x0f) {
    case 0x00: case 0x04: case 0x0c: n = 8; break;
    case 0x03: case 0x0b: n = 4; break;
    case 0x02: case 0x0a: n = 2; break;
    case 0x01:
        if (!(q = so_raw_uleb(p, end, &x)))
            return NULL;
        n = 0;
        break;
    default: return NULL;
    }
    if (n) {
        if ((size_t)(end - p) < n)
            return NULL;
        if (n == 8) {
            memcpy(&x, p, 8);
        } else if (n == 4) {
            uint32_t u;
            memcpy(&u, p, 4);
            x = (enc & 0x0f) == 0x0b ? (uint64_t)(int64_t)(int32_t)u : u;
        } else {
            uint16_t u;
            memcpy(&u, p, 2);
            x = (enc & 0x0f) == 0x0a ? (uint64_t)(int64_t)(int16_t)u : u;
        }
        q = p + n;
    }
    switch (enc & 0x70) {
    case 0x00: break;
    case 0x10: x += (uint64_t)(uintptr_t)p; break; /* DW_EH_PE_pcrel */
    default: return NULL;
    }
    *v = x;
    return q;
}

/* The CIE at C (its id): the encoding of the pointers of its FDEs, and 1
 * when it has augmentation data. 0 for a CIE that the loader does not
 * read. */
static int so_raw_cie(const uint8_t *c, const uint8_t *next, int *enc, int *z)
{
    const char *aug = (const char *)c + 5, *a;
    const uint8_t *nul, *q, *dend;
    uint64_t v;
    if ((const uint8_t *)aug >= next || !(nul = memchr(aug, 0, (size_t)(next - (const uint8_t *)aug))) ||
        strstr(aug, "eh"))
        return 0;
    q = so_raw_uleb(nul + 1, next, &v);         /* the code alignment */
    q = q ? so_raw_uleb(q, next, &v) : NULL;    /* the data alignment */
    if (q)
        q = c[4] == 1 ? q + 1 : so_raw_uleb(q, next, &v); /* the register of the return */
    if (!q || q > next)
        return 0;
    *enc = 0;
    *z = aug[0] == 'z';
    if (!*z)
        return 1;
    if (!(q = so_raw_uleb(q, next, &v)) || v > (uint64_t)(next - q))
        return 0;
    dend = q + v;
    for (a = aug + 1; *a; a++) {
        if (*a == 'R' && q < dend) {
            *enc = *q++;
        } else if (*a == 'L' && q < dend) {
            q++;
        } else if (*a == 'P' && q < dend) {
            int pe = *q++;
            if (!(q = so_raw_ptr(q, dend, pe & 0x0f, &v)))
                return 0;
        } else if (*a != 'S' && *a != 'B' && *a != 'G') {
            return 0;
        }
    }
    return 1;
}

static int so_raw_add(bcn_so_t *s, uintptr_t a)
{
    if (s->nraw == s->raw_cap) {
        size_t cap = s->raw_cap ? s->raw_cap * 2 : 64;
        uintptr_t *n = realloc(s->raw, cap * sizeof(*n));
        if (!n)
            return fail(&s->l, "no memory");
        s->raw = n;
        s->raw_cap = cap;
    }
    s->raw[s->nraw++] = a;
    return 1;
}

#if defined(__aarch64__)
/*
 * aarch64: each svc #0 becomes a b to a stub of its own, after the image
 * (32 bytes for each): no signal. Windows on ARM64 cannot return from the
 * handler of a SIGILL (NtContinue() refuses the context), and the stubs
 * also work on Linux. A stub keeps x16 and x30, calls so_raw_svc, and
 * goes to the instruction after the svc:
 *
 *   stp x16, x30, [sp, #-16]!
 *   ldr x16, so_raw_svc        (the value at the end of the stub)
 *   blr x16
 *   ldp x16, x30, [sp], #16
 *   b   svc + 4
 *   nop
 *   .quad so_raw_svc
 *
 * so_raw_svc keeps each register but x0, the flags and the vector
 * registers, and calls so_raw_svc_c() through bcn_so_tramp, which gives
 * the program its x28 (and x18 on Windows). The library has no red zone
 * on aarch64, so the stack under sp is free.
 */
#define BCN_RAW_STUB 32
#define BCN_A64_IC_IVAU 0xd50b7520u
void so_raw_svc(void);

static void so_raw_stub_write(uint8_t *stub, uint8_t *next)
{
    uint32_t w[6];
    uint64_t target = (uint64_t)(uintptr_t)so_raw_svc;
    int64_t d = (int64_t)(next - (stub + 16));
    w[0] = 0xa9bf7bf0u;                                   /* stp x16, x30, [sp, #-16]! */
    w[1] = 0x58000000u | (5u << 5) | 16u;                 /* ldr x16, #+20 */
    w[2] = 0xd63f0200u;                                   /* blr x16 */
    w[3] = 0xa8c17bf0u;                                   /* ldp x16, x30, [sp], #16 */
    w[4] = 0x14000000u | ((uint32_t)(d / 4) & 0x3ffffffu); /* b next */
    w[5] = 0xd503201fu;                                   /* nop */
    memcpy(stub, w, sizeof(w));
    memcpy(stub + 24, &target, 8);
}

/*
 * The stub of ic ivau, xN: Windows does not permit this instruction in a
 * program (dc cvau is permitted). The stub calls so_raw_svc with the
 * number -1 in x8 and the address in x0, and Windows clears the line
 * (__clear_cache() of Cosmopolitan). It has the size of two stubs.
 */
static void so_raw_ivau_write(uint8_t *stub, uint8_t *next, unsigned n)
{
    uint32_t w[10];
    uint64_t target = (uint64_t)(uintptr_t)so_raw_svc;
    int64_t d = (int64_t)(next - (stub + 32));
    w[0] = 0xa9be7bf0u;                                   /* stp x16, x30, [sp, #-32]! */
    w[1] = 0xa90123e0u;                                   /* stp x0, x8, [sp, #16] */
    w[2] = 0xaa0003e0u | (n << 16);                       /* mov x0, xN */
    w[3] = 0x92800008u;                                   /* mov x8, #-1 */
    w[4] = 0x58000000u | (6u << 5) | 16u;                 /* ldr x16, #+24 */
    w[5] = 0xd63f0200u;                                   /* blr x16 */
    w[6] = 0xa94123e0u;                                   /* ldp x0, x8, [sp, #16] */
    w[7] = 0xa8c27bf0u;                                   /* ldp x16, x30, [sp], #32 */
    w[8] = 0x14000000u | ((uint32_t)(d / 4) & 0x3ffffffu); /* b next */
    w[9] = 0xd503201fu;                                   /* nop */
    memcpy(stub, w, sizeof(w));
    memcpy(stub + 40, &target, 8);
}

/* The room of the stubs for the words of svc #0 and ic ivau in the code
 * of the file (more than the instructions: it also counts such words in
 * data). */
static size_t so_raw_svc_count(const uint8_t *bytes, size_t size, const bcn_phdr *ph, unsigned phnum)
{
    size_t n = 0;
    unsigned i;
    for (i = 0; i < phnum; i++) {
        const uint8_t *p;
        uint64_t j;
        if (ph[i].p_type != BCN_PT_LOAD || !(ph[i].p_flags & BCN_PF_X) ||
            ph[i].p_offset > size || ph[i].p_filesz > size - ph[i].p_offset)
            continue;
        p = bytes + ph[i].p_offset;
        for (j = (4 - (ph[i].p_vaddr & 3)) & 3; j + 4 <= ph[i].p_filesz; j += 4) {
            uint32_t w;
            memcpy(&w, p + j, 4);
            if (w == 0xd4000001u)
                n++;
            else if ((w & 0xffffffe0u) == BCN_A64_IC_IVAU)
                n += 2;
        }
    }
    return n;
}
#endif

/* The changes in the function [P, END). */
static int so_raw_code(bcn_so_t *s, uint8_t *p, uint8_t *end)
{
#if defined(__x86_64__)
    struct XedDecodedInst x;
    /* Most functions do not have the bytes at all. */
    {
        const uint8_t *q = p;
        while ((q = memchr(q, 0x0f, (size_t)(end - q))) && q + 1 < end && q[1] != 0x05)
            q++;
        if (!q || q + 1 >= end)
            return 1;
    }
    while (p < end) {
        size_t n = (size_t)(end - p);
        xed_decoded_inst_zero_set_mode(&x, XED_MACHINE_MODE_LONG_64);
        if (xed_instruction_length_decode(&x, p, n < 15 ? n : 15) || !x.length)
            return 1;
        if (x.length == 2 && p[0] == 0x0f && p[1] == 0x05) {
            if (!so_raw_add(s, (uintptr_t)p))
                return 0;
            p[1] = 0x0b; /* ud2 */
        }
        p += x.length;
    }
#else
    if ((uintptr_t)p & 3)
        return 1;
    for (; end - p >= 4; p += 4) {
        uint32_t w;
        memcpy(&w, p, 4);
        if ((w & 0xffffffe0u) == 0xd53b0020u) { /* mrs xN, ctr_el0 */
            /* Windows does not let a program read CTR_EL0, the sizes of
             * the lines of the caches: a library that writes code
             * (wasmtime, __clear_cache() of libgcc) got SIGILL. The new instruction
             * is mov xN, #0x4000400040004: lines of 64 bytes for both
             * caches (IminLine and DminLine 4), and the code must clean
             * them (IDC and DIC 0). */
            w = 0xb20e83e0u | (w & 31);
            memcpy(p, &w, 4);
        }
        if (w == 0xd4000001u || (w & 0xffffffe0u) == BCN_A64_IC_IVAU) { /* svc #0 */
            uint8_t *stub;
            size_t slots = w == 0xd4000001u ? 1 : 2;
            int64_t d;
            if (slots > s->raw_stub_cap - s->raw_slots)
                return fail(&s->l, "the library has more raw system calls than the loader counted");
            stub = s->raw_stubs + s->raw_slots * BCN_RAW_STUB;
            d = (int64_t)(stub - p);
            if (d < -(1LL << 27) || d >= (1LL << 27)) {
                /* Too far for b (a library above 128 MB): the call
                 * stays as it is. */
                if (nif_debug)
                    fprintf(stderr, "nif_syscall: a raw system call is too far from its stub\n");
                continue;
            }
            if (slots == 2)
                so_raw_ivau_write(stub, p + 4, w & 31);
            else if (so_raw_add(s, (uintptr_t)p))
                so_raw_stub_write(stub, p + 4);
            else
                return 0;
            s->raw_slots += slots;
            w = 0x14000000u | ((uint32_t)(d / 4) & 0x3ffffffu); /* b stub */
            memcpy(p, &w, 4);
        }
    }
#endif
    return 1;
}

#if defined(__x86_64__)
/*
 * so_fs_code(): the initial exec model of thread-local data where a
 * program cannot set %fs (Windows and macOS). The library reads its
 * thread pointer at %fs:0, and a variable at %fs:(REG), where REG has the
 * offset of the variable from the thread pointer (R_X86_64_TPOFF64). The
 * thread pointer of Cosmopolitan is at %gs:so_fs_slot() there.
 *
 *   - %fs:0: the same instruction with %gs and the address of the slot.
 *     It has the same size.
 *   - %fs:(REG): a jump to a stub near the library. The jump has 5 bytes.
 *     When the instruction is shorter, the instruction after it (or
 *     before it) also goes into the stub.
 *
 * An instruction moves only when no branch of the function goes to it: a
 * branch to the first byte of the jump is correct, and a branch into the
 * jump is not. In a function with an indirect jump (a jump table) or with
 * landing pads of exceptions, the targets are not known, so no
 * instruction moves. When a jump has no room, the library does not load.
 *
 * The stub of "mov %fs:DISP(BASE),REG", with another register for REG:
 *
 *   mov %gs:SLOT, REG
 *   mov DISP(REG,BASE), REG
 *
 * Another instruction runs as it is, with the prefix %ds (which does
 * nothing) in place of %fs, while BASE has the address of the variable:
 *
 *   lea -128(%rsp), %rsp       (the red zone)
 *   push BASE
 *   push TMP
 *   mov %gs:SLOT, TMP
 *   lea (BASE,TMP), BASE
 *   pop TMP
 *   the instruction
 *   pop BASE                   (not when the instruction writes BASE)
 *   lea 128(%rsp), %rsp
 *
 * No instruction of a stub changes the flags. BEAM_COM_NIF_FS=stub does
 * it also on Linux, for the tests.
 */
#define SO_FS_STUB 128
#define SO_FS_STUBS 4096

struct so_ins {
    uint32_t off;
    uint8_t len, target, moved, fs;
};

static int so_fs_wanted(void)
{
    const char *e = getenv("BEAM_COM_NIF_FS");
    return IsWindows() || IsXnu() || (e && !strcmp(e, "stub"));
}

static uint32_t so_fs_slot(void)
{
    return IsWindows() ? 0x1480 + __tls_index * 8 : 0x30;
}

static uint8_t *so_put(uint8_t *q, const void *b, size_t n)
{
    memcpy(q, b, n);
    return q + n;
}

/* mov %gs:SLOT, R */
static uint8_t *so_fs_load(uint8_t *q, int r)
{
    uint8_t b[5] = { 0x65, (uint8_t)(0x48 | (r >> 3) << 2), 0x8b, (uint8_t)((r & 7) << 3 | 4), 0x25 };
    uint32_t slot = so_fs_slot();
    return so_put(so_put(q, b, 5), &slot, 4);
}

static uint8_t *so_fs_pushpop(uint8_t *q, int op, int r)
{
    if (r >> 3)
        *q++ = 0x41;
    *q++ = (uint8_t)(op | (r & 7));
    return q;
}

/* The instruction X at P, which reads or writes %fs:DISP(BASE...), for a
 * stub at Q: the end of the code, or NULL when the loader does not
 * support it. */
static uint8_t *so_fs_emit(uint8_t *q, const uint8_t *p, const struct XedDecodedInst *x)
{
    const struct XedOperands *o = &x->op;
    int reg = o->reg | o->rexr << 3, base, tmp, writes = 0, i;
    int vex = o->vexvalid != 0;
    uint8_t *start = q;
    if (!o->has_modrm || o->mod == 3 || o->asz)
        return NULL;
    base = o->rm;
    if (o->rm == 4) {
        if (!o->has_sib || (o->base == 5 && o->mod == 0))
            return NULL;
        base = o->base;
    } else if (o->rm == 5 && o->mod == 0) {
        return NULL; /* %rip */
    }
    if (vex)
        return NULL;
    base |= o->rexb << 3;
    if (base == 4) /* %rsp */
        return NULL;
    if (o->rm == 4 && o->index != 4 && (o->index | o->rexx << 3) == base)
        return NULL;
    if (o->map == 0 && !(o->opcode & 1) && !o->rex && reg >= 4)
        reg -= 4; /* %ah, %ch, %dh and %bh are parts of these registers */
    /* mov %fs:DISP(BASE), REG */
    if (o->map == 0 && o->opcode == 0x8b && o->rexw && o->rm != 4 && reg != base && reg != 4) {
        uint8_t b[4] = { (uint8_t)(0x48 | (reg >> 3) << 2 | (base >> 3) << 1 | reg >> 3), 0x8b,
                         (uint8_t)(0x84 | (reg & 7) << 3), (uint8_t)((base & 7) << 3 | (reg & 7)) };
        int32_t d = (int32_t)(o->mod ? o->disp : 0);
        return so_put(so_put(so_fs_load(q, reg), b, 4), &d, 4);
    }
    /* The registers that the instruction uses with no name in it. */
    if (o->map == 0) {
        int op = o->opcode;
        if (op == 0xff && o->reg >= 2) /* call, jmp and push */
            return NULL;
        if (op == 0x8f) /* pop */
            return NULL;
        if ((op == 0xf6 || op == 0xf7) && o->reg >= 4 && (base == 0 || base == 2))
            return NULL;
        if ((op == 0xd2 || op == 0xd3) && base == 1)
            return NULL;
        /* The register of the instruction is BASE: only a load of 4 or 8
         * bytes is supported. A group has no register there. */
        if (reg == base && op != 0x80 && op != 0x81 && op != 0x83 && op != 0xc6 && op != 0xc7 &&
            op != 0xf6 && op != 0xf7 && op != 0xff && op != 0xc0 && op != 0xc1 &&
            !(op >= 0xd0 && op <= 0xdf)) {
            if ((op != 0x8b && op != 0x63) || o->osz)
                return NULL;
            writes = 1;
        }
        if (reg == 4 && o->rexw && (op == 0x89 || op == 0x8b)) /* %rsp */
            return NULL;
    } else if (o->map == 1) {
        int op = o->opcode;
        if ((op == 0xb0 || op == 0xb1) && base == 0) /* cmpxchg */
            return NULL;
        if (op == 0xc7) /* cmpxchg8b */
            return NULL;
        if (reg == base) {
            if (op == 0xb6 || op == 0xb7 || op == 0xbe || op == 0xbf) {
                if (o->osz)
                    return NULL;
                writes = 1;
            } else if (!((op >= 0x10 && op <= 0x17) || op == 0x28 || op == 0x29 || op == 0x2e ||
                         op == 0x2f || (op >= 0x51 && op <= 0x6f && op != 0x6e) || op == 0x7f ||
                         op == 0xd6 || op == 0xe7 || op == 0xef || op == 0x1f)) {
                return NULL; /* not a register of SSE */
            }
        }
    } else {
        return NULL;
    }
    tmp = base == 0 ? 1 : 0;
    q = so_put(q, "\x48\x8d\x64\x24\x80", 5); /* lea -128(%rsp), %rsp */
    q = so_fs_pushpop(q, 0x50, base);
    q = so_fs_pushpop(q, 0x50, tmp);
    q = so_fs_load(q, tmp);
    /* lea 0(BASE,TMP), BASE: mod 1, because the base %rbp needs a DISP. */
    *q++ = (uint8_t)(0x48 | (base >> 3) << 2 | base >> 3);
    *q++ = 0x8d;
    *q++ = (uint8_t)(0x44 | (base & 7) << 3);
    *q++ = (uint8_t)(tmp << 3 | (base & 7));
    *q++ = 0;
    q = so_fs_pushpop(q, 0x58, tmp);
    start = q;
    q = so_put(q, p, x->length);
    for (i = 0; i < x->length && start[i] != 0x64; i++)
        ;
    start[i] = 0x3e; /* %ds */
    if (writes) {
        q = so_put(q, "\x48\x8d\xa4\x24\x88\x00\x00\x00", 8); /* lea 136(%rsp), %rsp */
    } else {
        q = so_fs_pushpop(q, 0x58, base);
        q = so_put(q, "\x48\x8d\xa4\x24\x80\x00\x00\x00", 8); /* lea 128(%rsp), %rsp */
    }
    return q;
}

static int so_fs_decode(struct XedDecodedInst *x, const uint8_t *p, const uint8_t *end)
{
    size_t n = (size_t)(end - p);
    xed_decoded_inst_zero_set_mode(x, XED_MACHINE_MODE_LONG_64);
    return !xed_instruction_length_decode(x, p, n < 15 ? n : 15) && x->length;
}

/* The kind of a branch: 0 none, 1 with the offset *REL, 2 indirect. */
static int so_fs_branch(const struct XedDecodedInst *x, int64_t *rel)
{
    const struct XedOperands *o = &x->op;
    int op = o->opcode;
    *rel = o->disp;
    if (o->map == 0 && ((op >= 0x70 && op <= 0x7f) || (op >= 0xe0 && op <= 0xe3) || op == 0xe8 ||
                        op == 0xe9 || op == 0xeb))
        return 1;
    if (o->map == 1 && op >= 0x80 && op <= 0x8f)
        return 1;
    if (o->map == 0 && op == 0xff && (o->reg == 4 || o->reg == 5))
        return 2;
    return 0;
}

/* Whether X is a jmp or a jcc to an offset. */
static int so_fs_jump(const struct XedDecodedInst *x)
{
    int op = x->op.opcode;
    return (x->op.map == 0 && ((op >= 0x70 && op <= 0x7f) || op == 0xe9 || op == 0xeb)) ||
           (x->op.map == 1 && op >= 0x80 && op <= 0x8f);
}

/* Whether an instruction can move to a stub: no call (its return address
 * is a part of the unwind table), no loop, and no trap of a raw system
 * call. */
static int so_fs_can_move(const struct XedDecodedInst *x)
{
    int64_t rel;
    if (so_fs_branch(x, &rel) && !so_fs_jump(x))
        return 0;
    if (x->op.map == 0 && x->op.opcode == 0xff && (x->op.reg == 2 || x->op.reg == 3))
        return 0;
    if (x->op.map == 0 && (x->op.opcode == 0xc3 || x->op.opcode == 0xc2 || x->op.opcode == 0xcc))
        return 0;
    return !(x->op.map == 1 && x->op.opcode == 0x0b); /* ud2 */
}

/* The changes in the function [P, END). PADS: it has landing pads. */
static int so_fs_code(bcn_so_t *s, uint8_t *p, uint8_t *end, int pads)
{
    struct XedDecodedInst x;
    struct so_ins *v = NULL;
    size_t n = 0, cap = 0, i, k;
    int unknown = pads, ok = 0, need = 0;
    uint8_t *q;
    int64_t rel;

    for (q = p; (q = memchr(q, 0x64, (size_t)(end - q))); q++)
        if (q + 3 < end)
            break;
    if (!q)
        return 1;
    for (q = p; q < end; q += x.length) {
        if (!so_fs_decode(&x, q, end))
            break;
        if (n == cap) {
            struct so_ins *w = realloc(v, (cap = cap ? cap * 2 : 256) * sizeof(*v));
            if (!w) {
                fail(&s->l, "no memory");
                goto out;
            }
            v = w;
        }
        memset(&v[n], 0, sizeof(*v));
        v[n].off = (uint32_t)(q - p);
        v[n].len = x.length;
        if (so_fs_branch(&x, &rel) == 2)
            unknown = 1;
        if (x.op.nseg_prefixes && x.op.seg_ovd == XED_SEG_FS && x.op.has_modrm && x.op.mod != 3 &&
            x.op.opcode != 0x8d) {
            /* %fs:DISP32 with no register: rm 4, base 5, index 4 */
            if (x.op.mod == 0 && x.op.rm == 4 && x.op.base == 5 && x.op.index == 4 && !x.op.rexx) {
                if (x.op.disp == 0) {
                    uint32_t slot = so_fs_slot();
                    uint8_t *pre = q;
                    while (*pre != 0x64)
                        pre++;
                    *pre = 0x65;
                    memcpy(q + x.op.pos_disp, &slot, 4);
                    s->fs_nsites++;
                }
            } else {
                v[n].fs = 1;
                need++;
            }
        }
        n++;
    }
    if (!need) {
        ok = 1;
        goto out;
    }
    /* The targets of the branches: the instructions are in order. */
    for (i = 0; i < n; i++) {
        size_t lo = 0, hi = n;
        int64_t t;
        if (!so_fs_decode(&x, p + v[i].off, end) || so_fs_branch(&x, &rel) != 1)
            continue;
        t = (int64_t)v[i].off + v[i].len + rel;
        while (lo < hi) {
            size_t mid = (lo + hi) / 2;
            if ((int64_t)v[mid].off < t)
                lo = mid + 1;
            else
                hi = mid;
        }
        if (lo < n && (int64_t)v[lo].off == t)
            v[lo].target = 1;
        else if (t >= 0 && t < end - p)
            unknown = 1; /* into an instruction */
    }
    for (i = 0; i < n; i++) {
        size_t a = i, b = i + 1, size = v[i].len;
        uint8_t *stub, *w, *from, *to;
        int32_t d;
        if (!v[i].fs || v[i].moved)
            continue;
        while (size < 5 && !unknown && b < n && !v[b].target &&
               so_fs_decode(&x, p + v[b].off, end) && so_fs_can_move(&x))
            size += v[b++].len;
        while (size < 5 && !unknown && a > 0 && !v[a].target && !v[a - 1].moved &&
               so_fs_decode(&x, p + v[a - 1].off, end) && so_fs_can_move(&x))
            size += v[--a].len;
        if (size < 5) {
            fail(&s->l, SO_IE_TEXT ", and an instruction at 0x%llx has no room for a jump",
                 (unsigned long long)(p + v[i].off - s->base));
            goto out;
        }
        if (s->fs_nstubs >= s->fs_stub_cap) {
            fail(&s->l, SO_IE_TEXT " in more than %d places", (int)s->fs_stub_cap);
            goto out;
        }
        stub = w = s->fs_stubs + s->fs_nstubs * SO_FS_STUB;
        from = p + v[a].off;
        to = p + v[b - 1].off + v[b - 1].len;
        for (k = a; k < b; k++) {
            const uint8_t *ins = p + v[k].off;
            v[k].moved = 1;
            if (!so_fs_decode(&x, ins, end))
                goto out;
            /* The room of one instruction and of the jump back. */
            if (w + 64 + 5 > stub + SO_FS_STUB && k > a && v[k].fs) {
                fail(&s->l, SO_IE_TEXT ", and a stub at 0x%llx is too long",
                     (unsigned long long)(ins - s->base));
                goto out;
            }
            if (v[k].fs) {
                uint8_t *e = so_fs_emit(w, ins, &x);
                if (!e) {
                    fail(&s->l, SO_IE_TEXT ", with an instruction at 0x%llx that the loader does "
                                           "not support", (unsigned long long)(ins - s->base));
                    goto out;
                }
                w = e;
                s->fs_nsites++;
            } else if (so_fs_jump(&x)) { /* the form with 4 bytes */
                const uint8_t *t = ins + x.length + x.op.disp;
                if (x.op.map == 0 && x.op.opcode >= 0xe0) {
                    *w++ = 0xe9;
                } else {
                    *w++ = 0x0f;
                    *w++ = (uint8_t)(0x80 | (x.op.opcode & 15));
                }
                d = (int32_t)(t - (w + 4));
                memcpy(w, &d, 4);
                w += 4;
            } else {
                memcpy(w, ins, x.length);
                if (x.op.has_modrm && x.op.mod == 0 && x.op.rm == 5) { /* DISP(%rip) */
                    int64_t t = x.op.disp + (int64_t)(ins - w);
                    d = (int32_t)t;
                    if (d != t) {
                        fail(&s->l, SO_IE_TEXT ", and a stub is too far from its data");
                        goto out;
                    }
                    memcpy(w + x.op.pos_disp, &d, 4);
                }
                w += x.length;
            }
        }
        *w = 0xe9; /* jmp TO */
        d = (int32_t)(to - (w + 5));
        memcpy(w + 1, &d, 4);
        memset(from, 0xcc, (size_t)(to - from));
        *from = 0xe9; /* jmp STUB */
        d = (int32_t)(stub - (from + 5));
        memcpy(from + 1, &d, 4);
        s->fs_nstubs++;
    }
    ok = 1;
out:
    free(v);
    return ok;
}
#endif

/* 1 when [A, A + N) is in the code (PF_X) of the library. */
static int so_raw_exec(bcn_so_t *s, const bcn_phdr *ph, unsigned phnum, uint64_t a, uint64_t n)
{
    unsigned i;
    for (i = 0; i < phnum; i++) {
        uint64_t lo = (uint64_t)(uintptr_t)(s->base + ph[i].p_vaddr);
        if (ph[i].p_type == BCN_PT_LOAD && (ph[i].p_flags & BCN_PF_X) && a >= lo &&
            a - lo <= ph[i].p_filesz && n <= ph[i].p_filesz - (a - lo))
            return 1;
    }
    return 0;
}

/* The code of the entry of .eh_frame at P, when it is a function. */
static int so_raw_fde(bcn_so_t *s, const bcn_phdr *ph, unsigned phnum, const uint8_t *p,
                      const uint8_t *end)
{
    uint32_t len = get32(p), id, clen;
    const uint8_t *body = p + 4, *next, *cie, *q;
    uint64_t start, size;
    int enc, z;
    if (len < 4 || len > (size_t)(end - body))
        return 1;
    next = body + len;
    id = get32(body);
    if (!id || id > (size_t)(body - (s->base + s->lo))) /* a CIE */
        return 1;
    cie = body - id;
    clen = get32(cie);
    if (clen >= 6 && clen <= (size_t)(end - cie - 4) && get32(cie + 4) == 0 &&
        so_raw_cie(cie + 4, cie + 4 + clen, &enc, &z) &&
        (q = so_raw_ptr(body + 4, next, enc, &start)) &&
        so_raw_ptr(q, next, enc & 0x0f, &size) && size && so_raw_exec(s, ph, phnum, start, size)) {
        uint8_t *f = (uint8_t *)(uintptr_t)start;
        if (so_raw_wanted() && !so_raw_code(s, f, f + size))
            return 0;
#if defined(__x86_64__)
        if (s->fs_wanted) {
            /* The augmentation data of an FDE has the address of the
             * landing pads, or 0. */
            uint64_t aug = 0;
            int pads = 0;
            const uint8_t *d = so_raw_ptr(q, next, enc & 0x0f, &size);
            if (z && d && (d = so_raw_uleb(d, next, &aug)) && aug <= (uint64_t)(next - d))
                for (; aug; aug--)
                    pads |= *d++ != 0;
            if (!so_fs_code(s, f, f + size, pads))
                return 0;
        }
#endif
    }
    return 1;
}

static int so_raw_scan(bcn_so_t *s, const bcn_phdr *ph, unsigned phnum, const bcn_phdr *ehfp)
{
    const uint8_t *hdr, *p, *end = s->base + s->hi;
    uint64_t i, n;
    int32_t rel;
    if (!ehfp || ehfp->p_memsz < 8 || !so_in(s, ehfp->p_vaddr, 8))
        return 1;
    hdr = s->base + ehfp->p_vaddr;
    if (hdr[0] != 1 || hdr[1] != 0x1b)
        return 1;
    /* The index of .eh_frame_hdr has each function: (address, entry), as
     * offsets from the header. In a library of TinyCC, .eh_frame has the
     * end mark of each object file, so a walk stops at the first one. */
    if (hdr[2] == 0x03 && hdr[3] == 0x3b && so_in(s, ehfp->p_vaddr, 12) && (n = get32(hdr + 8)) &&
        so_in(s, ehfp->p_vaddr, 12 + n * 8)) {
        for (i = 0; i < n; i++) {
            memcpy(&rel, hdr + 12 + i * 8 + 4, 4);
            p = hdr + rel;
            if (p >= s->base + s->lo && p < end && end - p >= 8 && !so_raw_fde(s, ph, phnum, p, end))
                return 0;
        }
        return 1;
    }
    memcpy(&rel, hdr + 4, 4);
    p = hdr + 4 + rel;
    if (p < s->base + s->lo || p > end)
        return 1;
    while (end - p >= 8) {
        uint32_t len = get32(p);
        if (len < 4 || len == 0xffffffffu || len > (size_t)(end - p - 4))
            break;
        if (!so_raw_fde(s, ph, phnum, p, end))
            return 0;
        p += 4 + len;
    }
    return 1;
}

/* The headers declare it only with _GNU_SOURCE. */
void *memmem(const void *, size_t, const void *, size_t);

#if defined(__aarch64__)
/* 1 when the C compiler in beam.com made the library (beam_com_cc.erl). */
static int so_is_ours(const uint8_t *bytes, size_t size)
{
    return memmem(bytes, size, "beam_com_no_x18", 15) != NULL;
}

/* 1 when x28 is the thread pointer of the library, in place of tpidr_el0:
 * macOS has no thread pointer in tpidr_el0. The code of TinyCC does not
 * change x28, so x28 is the one of the program. BEAM_COM_NIF_FS=stub does
 * it also on Linux, for the tests, as on x86_64 (so_fs_wanted()). */
static int so_x28_wanted(const uint8_t *bytes, size_t size)
{
    const char *e = getenv("BEAM_COM_NIF_FS");
    return IsXnu() || (e && !strcmp(e, "stub") && so_is_ours(bytes, size));
}
#endif

/* 1 when BYTES is an ELF shared object of Linux for this CPU. */
static int bcn_is_so(const uint8_t *bytes, size_t size)
{
    const bcn_ehdr *eh = (const bcn_ehdr *)bytes;
#if defined(__aarch64__)
    /* The code uses x18, which macOS reserves. On Windows, the stubs keep
     * it (so_win()). TinyCC does not use x18, and a library of the C
     * compiler in beam.com has the name beam_com_no_x18. */
    if (!IsLinux() && !IsWindows() && !so_is_ours(bytes, size))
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
    uint64_t page = (uint64_t)sysconf(_SC_PAGESIZE), total, raw_size = 0;
    uint64_t strtab = 0, symtab = 0, rela = 0, relasz = 0, jmprel = 0, pltrelsz = 0;
    uint64_t init = 0, init_array = 0, init_arraysz = 0, gnu_hash = 0, hash = 0;
    uint64_t runpath = 0, rpath = 0, versym = 0;
    int64_t pltrel = BCN_DT_RELA;
    unsigned char *prot = NULL;
    unsigned i;
    size_t j, ndyn;
    void *map;
    int ok = 0, have_runpath = 0, have_rpath = 0;
    char dir[sizeof(bcn_so_dir)], file[sizeof(bcn_so_file)];

    memcpy(dir, bcn_so_dir, sizeof(dir)); /* a library that it needs changes it */
    memcpy(file, bcn_so_file, sizeof(file));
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
#if defined(__aarch64__)
    /* Windows: one more page, near the image, for the slots of the
     * personality routines (so_personality()). */
    if (so_win())
        s.near_size = (size_t)page;
    /* The stubs of the raw system calls (so_raw_code()), after it. */
    if (so_raw_wanted())
        s.raw_stub_cap = so_raw_svc_count(bytes, size, ph, eh->e_phnum);
    raw_size = (s.raw_stub_cap * BCN_RAW_STUB + page - 1) & ~(page - 1);
#else
    /* The stubs of so_fs_code(), for a library with the initial exec
     * model (DF_STATIC_TLS). */
    s.fs_wanted = so_fs_wanted();
    if (s.fs_wanted && dynp->p_offset <= size && dynp->p_filesz <= size - dynp->p_offset) {
        const bcn_dyn *d = (const bcn_dyn *)(bytes + dynp->p_offset);
        for (j = 0; j < dynp->p_filesz / sizeof(*d) && d[j].d_tag != BCN_DT_NULL; j++)
            if (d[j].d_tag == BCN_DT_FLAGS && (d[j].d_val & 0x10))
                s.fs_stub_cap = SO_FS_STUBS;
    }
    raw_size = s.fs_stub_cap * SO_FS_STUB;
#endif
    map = mmap(NULL, total + s.near_size + raw_size, PROT_READ | PROT_WRITE,
               MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (map == MAP_FAILED) {
        fail(&s.l, "no memory for %llu bytes: %s", (unsigned long long)total, strerror(errno));
        goto out;
    }
    m->code = map;
    m->code_size = total + s.near_size + raw_size;
    if (s.near_size)
        s.near = (uint8_t *)map + total;
    if (raw_size)
        s.raw_stubs = s.fs_stubs = (uint8_t *)map + total + s.near_size;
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
        case BCN_DT_RUNPATH: runpath = dyn[j].d_val, have_runpath = 1; break;
        case BCN_DT_RPATH: rpath = dyn[j].d_val, have_rpath = 1; break;
        case BCN_DT_VERSYM: versym = dyn[j].d_val; break;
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
    /* The libraries that it needs: the C library is the program, and the
     * other libraries come from the folder of the library (so_needed()).
     * The order of the search: the libraries of DT_NEEDED, then their own
     * libraries. */
    {
        const char *rp = NULL;
        uint64_t v = have_runpath ? runpath : rpath;
        size_t direct, k, q;
        if ((have_runpath || have_rpath) && v < s.strsz &&
            memchr(s.strtab + v, 0, s.strsz - (size_t)v))
            rp = s.strtab + v;
        for (j = 0; j < ndyn && dyn[j].d_tag != BCN_DT_NULL; j++)
            if (dyn[j].d_tag == BCN_DT_NEEDED) {
                const char *need = "";
                struct bcn_module *dm;
                if (dyn[j].d_val < s.strsz &&
                    memchr(s.strtab + dyn[j].d_val, 0, s.strsz - (size_t)dyn[j].d_val))
                    need = s.strtab + dyn[j].d_val;
                if (!strcmp(need, "libc.so.6"))
                    s.glibc = 1;
                if (bcn_so_needed_ok(need))
                    continue;
                if (!so_needed(&s, dir, rp, need, &dm) || (dm && !so_dep_add(&s, dm)))
                    goto out;
            }
        direct = s.ndeps;
        for (k = 0; k < direct; k++)
            for (q = 0; q < s.deps[k]->ndeps; q++)
                if (!so_dep_add(&s, s.deps[k]->deps[q]))
                    goto out;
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
    bcn_so_tp_kind = so_tp_kind();
    if (so_win())
        so_teb_off_set();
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
    /* The raw system calls of Linux, before any code of the library runs
     * (the resolvers of IRELATIVE and the constructors). */
#if defined(__x86_64__)
    for (i = 0; i < eh->e_phnum; i++)
        if (ph[i].p_type == BCN_PT_LOAD && (ph[i].p_flags & BCN_PF_X) && ph[i].p_filesz)
            so_morph_guard(s.base + ph[i].p_vaddr, (size_t)ph[i].p_filesz);
#elif defined(__aarch64__)
    if (so_x28_wanted(bytes, size))
        for (i = 0; i < eh->e_phnum; i++)
            if (ph[i].p_type == BCN_PT_LOAD && (ph[i].p_flags & BCN_PF_X))
                tls_morph(s.base + ph[i].p_vaddr, (size_t)ph[i].p_filesz);
#endif
    if (so_raw_wanted() || s.fs_wanted) {
        int r;
        if (!so_raw_scan(&s, ph, eh->e_phnum, ehfp))
            goto out;
        /* The stubs: no signal. */
        if (raw_size) {
#if defined(__aarch64__)
            __builtin___clear_cache((char *)s.raw_stubs, (char *)s.raw_stubs + raw_size);
#endif
            if (mprotect(s.raw_stubs, raw_size, PROT_READ | PROT_EXEC)) {
                fail(&s.l, "the stubs of the library cannot be executable: %s", strerror(errno));
                goto out;
            }
        }
        if (s.fs_nsites && nif_debug)
            fprintf(stderr, "nif_tls: %zu instructions with %%fs and %zu stubs in %s\n",
                    s.fs_nsites, s.fs_nstubs, file);
#if defined(__aarch64__)
        if (s.nraw && nif_debug)
            fprintf(stderr, "nif_syscall: %zu raw system calls of Linux in %s\n", s.nraw, file);
        if (0) {
#else
        if (s.nraw) {
#endif
            qsort(s.raw, s.nraw, sizeof(*s.raw), so_raw_cmp);
            pthread_mutex_lock(&bcn_so_sig_lock);
            r = so_raw_install();
            pthread_mutex_unlock(&bcn_so_sig_lock);
            if (!r || !so_raw_publish(s.raw, s.nraw, 1)) {
                fail(&s.l, "the raw system calls of Linux cannot get their handler: %s",
                     strerror(errno));
                goto out;
            }
            s.raw_published = 1;
            if (nif_debug)
                fprintf(stderr, "nif_syscall: %zu raw system calls of Linux in %s\n", s.nraw, file);
        }
    }
#if defined(__aarch64__)
    so_pac(&s, ph, eh->e_phnum, ehfp);
    __builtin___clear_cache((char *)m->data, (char *)m->data + m->data_size);
    __builtin___clear_cache((char *)map, (char *)map + total);
    if (mprotect(m->data, m->data_size, PROT_READ | PROT_EXEC)) {
        fail(&s.l, "the stubs cannot be executable: %s", strerror(errno));
        goto out;
    }
#endif

#if defined(__aarch64__)
    if (so_win() && !so_personality(&s, ehfp))
        goto out;
    if (s.near && mprotect(s.near, s.near_size, PROT_READ)) {
        fail(&s.l, "the page of the slots cannot be read-only: %s", strerror(errno));
        goto out;
    }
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
    if (!so_protect(&s, map, prot, (size_t)(total / page), page))
        goto out;
    /* The resolvers of IRELATIVE: the code is executable, and RELRO is
     * still writable. */
    if (s.nirel && !so_irelative(&s, ph, eh->e_phnum, prot, page))
        goto out;
    if (relrop && relrop->p_memsz) {
        uint64_t a = (relrop->p_vaddr & ~(page - 1)) - s.lo;
        uint64_t b = ((relrop->p_vaddr + relrop->p_memsz) & ~(page - 1)) - s.lo;
        /* Only the pages that RELRO covers completely. */
        if (relrop->p_vaddr & (page - 1))
            a += page;
        for (; a < b; a += page)
            prot[a / page] &= (unsigned char)~PROT_WRITE;
        if (!so_protect(&s, map, prot, (size_t)(total / page), page))
            goto out;
    }

    /* The globals, for bcn_symbol(). */
    {
        size_t n = 0, chars = 0;
        char *p;
        /* DT_VERSYM: a hidden version (an old version of a name) and a
         * local symbol are not globals: a name gets its default version. */
        const uint16_t *vs = versym && so_in(&s, versym, (uint64_t)s.nsyms * 2)
                                 ? (const uint16_t *)(s.base + versym)
                                 : NULL;
#define BCN_SO_EXPORT(J)                                                                           \
    ((((s.syms[J].st_info >> 4) == BCN_STB_GLOBAL || (s.syms[J].st_info >> 4) == BCN_STB_WEAK ||   \
       (s.syms[J].st_info >> 4) == BCN_STB_GNU_UNIQUE) &&                                          \
      s.syms[J].st_shndx != BCN_SHN_UNDEF && so_name(&s, J) && *so_name(&s, J)) &&                 \
     (!vs || (!(vs[J] & 0x8000) && (vs[J] & 0x7fff))))
        for (j = 1; j < s.nsyms; j++)
            if (BCN_SO_EXPORT(j)) {
                n++;
                chars += strlen(so_name(&s, j)) + 1;
            }
        m->globals = calloc(n ? n : 1, sizeof(*m->globals));
        m->names = malloc(chars ? chars : 1);
        if (!m->globals || !m->names) {
            fail(&s.l, "no memory");
            goto out;
        }
        p = m->names;
        for (j = 1; j < s.nsyms; j++) {
            const char *name = so_name(&s, j);
            struct bcn_global *g = &m->globals[m->nglobals];
            size_t len;
            if (!BCN_SO_EXPORT(j))
                continue;
            len = strlen(name) + 1;
            g->type = s.syms[j].st_info & 15;
            g->addr = s.syms[j].st_shndx == BCN_SHN_ABS ? (uintptr_t)s.syms[j].st_value
                                                        : (uintptr_t)(s.base + s.syms[j].st_value);
            if (g->type == BCN_STT_TLS) {
                g->addr = (uintptr_t)(beam_com_nif_tls + s.l.tls_off + s.syms[j].st_value);
                g->tls_mod = s.l.tls_off;
                g->tls_val = s.syms[j].st_value;
            }
            memcpy(p, name, len);
            g->name = p;
            m->nglobals++;
            p += len;
        }
#undef BCN_SO_EXPORT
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

    /* The relocations change the initial values of the thread-local data
     * too (a pointer in .tdata): the image comes from the memory of the
     * library after them, not from the file. */
    if (s.l.tls_size && tlsp->p_filesz) {
        if (!so_in(&s, tlsp->p_vaddr, tlsp->p_filesz)) {
            fail(&s.l, "the thread-local data of the library is broken");
            goto out;
        }
        memcpy(s.l.tls_image, s.base + tlsp->p_vaddr, (size_t)tlsp->p_filesz);
    }
    if (s.l.tls_size && !tls_install(&s.l))
        goto out;

    if (bcn_constructors) {
        if (init) {
            uintptr_t f = (uintptr_t)(s.base + init);
            if (!so_init_ok(&s, f, ph, eh->e_phnum)) {
                fail(&s.l, "DT_INIT is outside the code of the library");
                goto out;
            }
            if (!so_init_call(&s, f))
                goto out;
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
                if (!so_init_call(&s, f[j]))
                    goto out;
            }
        }
    }
    if (s.l.tls_size)
        tls_write_threads(&s.l, 1);
    /* The image, for dladdr(). */
    {
        struct bcn_so_image *im = calloc(1, sizeof(*im));
        if (im && (im->path = strdup(file))) {
            im->lo = (uintptr_t)map;
            im->hi = (uintptr_t)map + (uintptr_t)total;
            im->base = s.base;
            im->next = atomic_load(&bcn_so_images);
            atomic_store(&bcn_so_images, im);
        } else {
            free(im);
        }
    }
    ok = 1;
out:
    /* A library that did not load: its addresses go from the table, and
     * other code can come to them. */
    if (!ok && s.raw_published)
        so_raw_publish(s.raw, s.nraw, 0);
    free(s.raw);
    free(prot);
    free(s.irel);
    free(s.stub_of);
    free(s.l.tls_image);
    free(s.l.seen);
    if (!ok) {
        free(s.deps);
        free_module(m);
        return NULL;
    }
    m->deps = s.deps;
    m->ndeps = s.ndeps;
    return m;
}

/* dlopen(PATH): a shared object of Linux for this CPU, loaded with
 * bcn_load_so() and with the lookup of the NIFs, once for each path, as
 * a library that a library needs (so_needed()). The flags do not change
 * the load, except RTLD_NOLOAD (4): no new load. A name with no slash is
 * a library of the system, which the loader does not load. A library
 * stays until the end of the program: dlclose() does nothing. */
static void *bcn_so_dlopen_file(const char *path, int flags)
{
    struct bcn_so_dep *d;
    struct bcn_module *m = NULL;
    uint8_t *bytes = NULL;
    size_t n = 0;
    char err[512];

    if (!strchr(path, '/'))
        return bcn_dl_fail("%.300s: the loader of beam.com opens a library only by its path",
                           path);
    pthread_mutex_lock(&bcn_so_lock);
    for (d = bcn_so_deps; d; d = d->next)
        if (!strcmp(d->path, path)) {
            m = d->m;
            break;
        }
    if (m || (flags & 4)) {
        pthread_mutex_unlock(&bcn_so_lock);
        return m ? (void *)m : bcn_dl_fail("%.300s: not loaded", path);
    }
    if (!bcn_so_lookup) {
        pthread_mutex_unlock(&bcn_so_lock);
        return bcn_dl_fail("%.300s: no NIF library is loaded", path);
    }
    if (!so_read(path, &bytes, &n)) {
        pthread_mutex_unlock(&bcn_so_lock);
        return bcn_dl_fail("%.300s: %s", path, strerror(errno));
    }
    if (!bcn_is_so(bytes, n)) {
        free(bytes);
        pthread_mutex_unlock(&bcn_so_lock);
        return bcn_dl_fail("%.300s: not a shared object of Linux for this CPU", path);
    }
    if (!(d = calloc(1, sizeof(*d))) || !(d->path = strdup(path))) {
        free(d);
        free(bytes);
        pthread_mutex_unlock(&bcn_so_lock);
        return bcn_dl_fail("%.300s: no memory", path);
    }
    d->next = bcn_so_deps;
    bcn_so_deps = d;
    bcn_so_origin(path);
    m = bcn_load_so(bytes, n, bcn_so_lookup, err, sizeof(err));
    free(bytes);
    if (!m) {
        struct bcn_so_dep **p;
        for (p = &bcn_so_deps; *p; p = &(*p)->next)
            if (*p == d) {
                *p = d->next;
                break;
            }
        free(d->path);
        free(d);
        pthread_mutex_unlock(&bcn_so_lock);
        return bcn_dl_fail("%.300s: %.280s", path, err);
    }
    d->m = m;
    pthread_mutex_unlock(&bcn_so_lock);
    return m;
}

/* 1 when H is a library of the loader (dlopen(), or a library that a
 * library needs). */
static int bcn_so_dl_handle(void *h)
{
    struct bcn_so_dep *d;
    int found = 0;
    pthread_mutex_lock(&bcn_so_lock);
    for (d = bcn_so_deps; d && !found; d = d->next)
        found = d->m == h;
    pthread_mutex_unlock(&bcn_so_lock);
    return found;
}

/* ErlNifFunc and ErlNifEntry of erl_nif.h (their layout is the ABI). */
struct bcn_nif_func {
    const char *name;
    unsigned arity;
    void *fptr;
    unsigned flags; /* NIF 2.7 */
};
struct bcn_nif_entry {
    int major, minor;
    const char *name;
    int num_of_funcs;
    struct bcn_nif_func *funcs;
    void *load, *reload, *upgrade, *unload;
    const char *vm_variant; /* NIF 2.1 */
    unsigned options;       /* NIF 2.7 */
    size_t sizeof_rt_init;  /* NIF 2.12 */
    const char *min_erts;   /* NIF 2.14 */
};

/* Calls the function nif_init of a library, INIT, and gives its entry,
 * or NULL and the error. On Windows, the call goes through an enter stub,
 * and the entry is a copy with an enter stub for each function: ERTS
 * copies the fields of the version of the entry. */
static void *bcn_so_nif_entry(void *init, char *error, size_t size)
{
#if defined(__aarch64__)
    struct bcn_nif_entry *e, *c = NULL;
    void **slot[4];
    uint8_t *funcs = NULL;
    size_t n, i, part, stride;

    if (!so_win())
        return ((void *(*)(void))init)();
    if (!(init = so_enter(init)))
        goto nomem;
    e = ((struct bcn_nif_entry * (*)(void)) init)();
    if (!e || e->major != 2) /* ERTS refuses it, and calls none of it */
        return e;
    if (e->num_of_funcs < 0 || e->num_of_funcs > 100000 || (e->num_of_funcs && !e->funcs)) {
        snprintf(error, size, "nif_init gave a bad list of %d functions", e->num_of_funcs);
        return NULL;
    }
    part = e->minor >= 14   ? sizeof(*c)
           : e->minor >= 12 ? offsetof(struct bcn_nif_entry, min_erts)
           : e->minor >= 7  ? offsetof(struct bcn_nif_entry, sizeof_rt_init)
           : e->minor >= 1  ? offsetof(struct bcn_nif_entry, options)
                            : offsetof(struct bcn_nif_entry, vm_variant);
    stride = e->minor >= 7 ? sizeof(struct bcn_nif_func) : offsetof(struct bcn_nif_func, flags);
    n = (size_t)e->num_of_funcs;
    if (!(c = calloc(1, sizeof(*c))) || !(funcs = malloc(n ? n * stride : 1)))
        goto nomem;
    memcpy(c, e, part);
    memcpy(funcs, e->funcs, n * stride);
    for (i = 0; i < n; i++) {
        struct bcn_nif_func *f = (struct bcn_nif_func *)(funcs + i * stride);
        if (f->fptr && !(f->fptr = so_enter(f->fptr)))
            goto nomem;
    }
    c->funcs = (struct bcn_nif_func *)funcs;
    slot[0] = &c->load, slot[1] = &c->reload, slot[2] = &c->upgrade, slot[3] = &c->unload;
    for (i = 0; i < 4; i++)
        if (*slot[i] && !(*slot[i] = so_enter(*slot[i])))
            goto nomem;
    return c;
nomem:
    free(funcs);
    free(c);
    snprintf(error, size, "no memory for the stubs of the entry");
    return NULL;
#else
    (void)error, (void)size;
    return ((void *(*)(void))init)();
#endif
}

#else /* not x86_64 or aarch64 */

static pthread_mutex_t bcn_so_lock = PTHREAD_RECURSIVE_MUTEX_INITIALIZER_NP;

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

static void *bcn_so_nif_entry(void *init, char *error, size_t size)
{
    (void)init;
    snprintf(error, size, "a shared object of Linux loads only on x86_64 and aarch64");
    return NULL;
}

static void bcn_so_origin(const char *path)
{
    (void)path;
}

#endif
