/*
 * BEAM.com: precompiled NIF libraries of macOS (docs/NIFS.md, "Precompiled
 * NIF libraries of macOS"). beam_com_nif.c includes this file after
 * beam_com_nif_so.c: it uses the stubs and the trampoline of that file
 * (bcn_so_tramp) on aarch64, and the static TLS area.
 *
 * On macOS, rustler_precompiled and elixir_make get the NIF of the
 * package for aarch64-apple-darwin or x86_64-apple-darwin: a Mach-O
 * dylib. The code of Linux for aarch64 cannot run on macOS, because macOS
 * reserves x18. The code of macOS never uses x18, and it reaches the
 * system only through its imports. bcn_load_macho() loads such a dylib as
 * dyld does:
 *
 *   - The segments go into one mapping, at an address of the system. The
 *     rebase opcodes (LC_DYLD_INFO) add the address of the mapping, and
 *     the bind and lazy bind opcodes give each import its address at the
 *     load. The chained fixups (LC_DYLD_CHAINED_FIXUPS) of the formats
 *     DYLD_CHAINED_PTR_64 and DYLD_CHAINED_PTR_64_OFFSET do the same.
 *   - Each import comes from the shims below (the structures and the
 *     numbers of macOS that differ from Cosmopolitan: struct stat, struct
 *     dirent, stack_t, the keys of sysconf(), the mutex types, the static
 *     initializers of pthread, the variadic open() of aarch64, libdispatch
 *     semaphores), else from the table of the program. On aarch64, a call
 *     goes through a stub and bcn_so_tramp, which give x28 the thread
 *     pointer of the program from its copy (the TSD slot of libSystem).
 *   - The thread-local variables (__thread_vars) get bcm_tlv_get as their
 *     thunk, and their data a part of the static TLS area.
 *   - The DWARF unwind table (__eh_frame) goes to libunwind, with an FDE
 *     for each function that has only a compact entry in __unwind_info
 *     (aarch64: the mode FRAME; x86_64: the modes RBP_FRAME and
 *     FRAMELESS). A panic of Rust thus reaches the catch of Rustler. The
 *     frameless entries of aarch64 are for leaf functions.
 *   - The initializers (__mod_init_func, __init_offsets) run.
 *
 * The values of errno and the flags of open() and mmap() of macOS are the
 * values of Cosmopolitan on macOS, so they need no shims.
 */

#if defined(__aarch64__) || defined(__x86_64__)

#include <dirent.h>
#include <fcntl.h>
#include <malloc.h>
#include <stdarg.h>
#include <syslog.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/statfs.h>
#include <sys/time.h>
#include <libc/calls/calls.h>
#include <libc/stdio/rand.h>

#if defined(__aarch64__)
extern char __etext[]; /* the end of the text of the program */
#endif

#define BCM_MH_MAGIC_64 0xfeedfacfu
#if defined(__aarch64__)
#define BCM_CPU_TYPE 0x0100000cu /* CPU_TYPE_ARM64 */
#else
#define BCM_CPU_TYPE 0x01000007u /* CPU_TYPE_X86_64 */
#endif
#define BCM_MH_DYLIB 6
#define BCM_LC_SEGMENT_64 0x19u
#define BCM_LC_SYMTAB 0x2u
#define BCM_LC_DYLD_INFO 0x22u
#define BCM_LC_DYLD_INFO_ONLY 0x80000022u
#define BCM_LC_LOAD_DYLIB 0xcu
#define BCM_LC_LOAD_WEAK_DYLIB 0x80000018u
#define BCM_LC_REEXPORT_DYLIB 0x8000001fu
#define BCM_LC_LOAD_UPWARD_DYLIB 0x80000023u
#define BCM_LC_DYLD_CHAINED_FIXUPS 0x80000034u

#define BCM_S_TYPE 0xffu
#define BCM_S_MOD_INIT_FUNC_POINTERS 0x9u
#define BCM_S_THREAD_LOCAL_REGULAR 0x11u
#define BCM_S_THREAD_LOCAL_ZEROFILL 0x12u
#define BCM_S_THREAD_LOCAL_VARIABLES 0x13u
#define BCM_S_INIT_FUNC_OFFSETS 0x16u

#define BCM_VM_PROT_READ 1
#define BCM_VM_PROT_WRITE 2
#define BCM_VM_PROT_EXECUTE 4

#define BCM_MAX_SEGS 16
#define BCM_MAX_DYLIBS 32
#define BCM_MAX_STUBS 2048

typedef struct {
    uint32_t magic, cputype, cpusubtype, filetype, ncmds, sizeofcmds, flags, reserved;
} bcm_header;

typedef struct {
    uint32_t cmd, cmdsize;
} bcm_lc;

typedef struct {
    uint32_t cmd, cmdsize;
    char segname[16];
    uint64_t vmaddr, vmsize, fileoff, filesize;
    uint32_t maxprot, initprot, nsects, flags;
} bcm_seg;

typedef struct {
    char sectname[16], segname[16];
    uint64_t addr, size;
    uint32_t offset, align, reloff, nreloc, flags, reserved1, reserved2, reserved3;
} bcm_sect;

typedef struct {
    uint32_t cmd, cmdsize, rebase_off, rebase_size, bind_off, bind_size, weak_bind_off,
        weak_bind_size, lazy_bind_off, lazy_bind_size, export_off, export_size;
} bcm_dyld_info;

typedef struct {
    uint32_t cmd, cmdsize, symoff, nsyms, stroff, strsize;
} bcm_symtab;

typedef struct {
    uint32_t cmd, cmdsize, dataoff, datasize;
} bcm_linkedit;

typedef struct {
    uint32_t n_strx;
    uint8_t n_type, n_sect;
    uint16_t n_desc;
    uint64_t n_value;
} bcm_nlist;

_Static_assert(sizeof(bcm_header) == 32, "mach_header_64");
_Static_assert(sizeof(bcm_seg) == 72, "segment_command_64");
_Static_assert(sizeof(bcm_sect) == 80, "section_64");
_Static_assert(sizeof(bcm_nlist) == 16, "nlist_64");

#ifdef BEAM_COM_NIF_TEST
/* tests/cosmo/nif_so_check.c: load a dylib also on Linux, to check the
 * loader. */
static int bcm_any_system;
#else
#define bcm_any_system 0
#endif

/* The thunk of the thread-local variables of macOS. The code calls it
 * with the descriptor {thunk, key, offset}, and the loader puts the offset
 * from the thread pointer of the program in the descriptor. On aarch64,
 * x0 is the descriptor, and the thunk may change only x0, x16 and x17. */
void bcm_tlv_get(void);
#if defined(__aarch64__)
__asm__(".text\n"
        ".balign 16\n"
        ".globl bcm_tlv_get\n"
        ".hidden bcm_tlv_get\n"
        ".type bcm_tlv_get,@function\n"
        "bcm_tlv_get:\n"
        "\tadrp x16, bcn_so_tp_kind\n"
        "\tldr w16, [x16, #:lo12:bcn_so_tp_kind]\n"
        "\tsub w16, w16, #1\n" /* kind 1: XNU; the flags stay */
        "\tcbz w16, 1f\n"
        "\tmrs x16, tpidr_el0\n"
        "\thint #0x7f\n" /* fixupobj keeps this mrs */
        "\tb 2f\n"
        "1:\tadrp x16, __tls_copy_key\n"
        "\tldr x16, [x16, #:lo12:__tls_copy_key]\n"
        "\tmrs x17, tpidrro_el0\n"
        "\tand x17, x17, #-8\n"
        "\tldr x16, [x17, x16, lsl #3]\n"
        "2:\tldr x17, [x0, #16]\n"
        "\tadd x0, x16, x17\n"
        "\tret\n"
        ".size bcm_tlv_get, .-bcm_tlv_get\n");
#else
/* On x86_64, %rdi is the descriptor, the address goes into %rax, and the
 * thunk may change only %rax and the flags. The thread pointer is at
 * %gs:0x30, as in the TLS code of cosmocc. */
__asm__(".text\n"
        ".balign 16\n"
        ".globl bcm_tlv_get\n"
        ".hidden bcm_tlv_get\n"
        ".type bcm_tlv_get,@function\n"
        "bcm_tlv_get:\n"
        "\tmov %gs:0x30, %rax\n"
        "\tadd 16(%rdi), %rax\n"
        "\tret\n"
        ".size bcm_tlv_get, .-bcm_tlv_get\n");
#endif

/*
 * The numbers of macOS, as the code of a dylib has them. On macOS,
 * Cosmopolitan has the same numbers, and each translation gives the value
 * that it gets. tests/cosmo/nif_so_check.c also loads a dylib on Linux,
 * where the numbers differ.
 */

/* errno: the number of macOS of the value of Cosmopolitan. */
static int bcm_darwin_errno(int e)
{
    static const struct {
        const errno_t *host;
        int darwin;
    } map[] = {
        { &EPERM, 1 },       { &ENOENT, 2 },        { &ESRCH, 3 },         { &EINTR, 4 },
        { &EIO, 5 },         { &ENXIO, 6 },         { &E2BIG, 7 },         { &ENOEXEC, 8 },
        { &EBADF, 9 },       { &ECHILD, 10 },       { &EDEADLK, 11 },      { &ENOMEM, 12 },
        { &EACCES, 13 },     { &EFAULT, 14 },       { &EBUSY, 16 },        { &EEXIST, 17 },
        { &EXDEV, 18 },      { &ENODEV, 19 },       { &ENOTDIR, 20 },      { &EISDIR, 21 },
        { &EINVAL, 22 },     { &ENFILE, 23 },       { &EMFILE, 24 },       { &ENOTTY, 25 },
        { &EFBIG, 27 },      { &ENOSPC, 28 },       { &ESPIPE, 29 },       { &EROFS, 30 },
        { &EMLINK, 31 },     { &EPIPE, 32 },        { &EDOM, 33 },         { &ERANGE, 34 },
        { &EAGAIN, 35 },     { &EINPROGRESS, 36 },  { &ENOTSUP, 45 },      { &EADDRINUSE, 48 },
        { &ETIMEDOUT, 60 },  { &ECONNREFUSED, 61 }, { &ELOOP, 62 },        { &ENAMETOOLONG, 63 },
        { &ENOTEMPTY, 66 },  { &ENOLCK, 77 },       { &ENOSYS, 78 },       { &EOVERFLOW, 84 },
    };
    size_t i;
    if (IsXnu())
        return e;
    for (i = 0; i < sizeof(map) / sizeof(map[0]); i++)
        if (*map[i].host == e)
            return map[i].darwin;
    return e;
}

/* __error(): the code reads errno just after a failed call. The value is
 * translated once: a second read of the same value keeps it. */
static _Thread_local int bcm_last_errno = -1;

static int *bcm_error(void)
{
    int *e = __errno_location();
    if (*e != bcm_last_errno)
        bcm_last_errno = *e = bcm_darwin_errno(*e);
    return e;
}

/* The flags of open() of macOS. */
static int bcm_oflags(int d)
{
    int r;
    if (IsXnu())
        return d;
    r = d & 3;
    r |= (d & 0x4) ? O_NONBLOCK : 0;
    r |= (d & 0x8) ? O_APPEND : 0;
    r |= (d & 0x80) ? O_SYNC : 0;
    r |= (d & 0x100) ? O_NOFOLLOW : 0;
    r |= (d & 0x200) ? O_CREAT : 0;
    r |= (d & 0x400) ? O_TRUNC : 0;
    r |= (d & 0x800) ? O_EXCL : 0;
    r |= (d & 0x20000) ? O_NOCTTY : 0;
    r |= (d & 0x100000) ? O_DIRECTORY : 0;
    r |= (d & 0x1000000) ? O_CLOEXEC : 0;
    return r;
}

static int bcm_oflags_darwin(int h)
{
    int r;
    if (IsXnu())
        return h;
    r = h & 3;
    r |= (h & O_NONBLOCK) ? 0x4 : 0;
    r |= (h & O_APPEND) ? 0x8 : 0;
    return r;
}

#define BCM_HIDDEN __attribute__((visibility("hidden")))

/* open() and openat(): on aarch64 the entries below give the mode. */
BCM_HIDDEN int bcm_open_c(const char *path, int flags, int mode);
BCM_HIDDEN int bcm_openat_c(int dir, const char *path, int flags, int mode);

int bcm_open_c(const char *path, int flags, int mode)
{
    return open(path, bcm_oflags(flags), mode);
}

int bcm_openat_c(int dir, const char *path, int flags, int mode)
{
    return openat(dir == -2 ? AT_FDCWD : dir, path, bcm_oflags(flags), mode);
}

/* struct flock of macOS, and the lock types F_RDLCK 1, F_UNLCK 2 and
 * F_WRLCK 3. */
struct bcm_flock {
    int64_t l_start, l_len;
    int32_t l_pid;
    int16_t l_type, l_whence;
};

BCM_HIDDEN int bcm_fcntl(int fd, int cmd, uintptr_t arg);

int bcm_fcntl(int fd, int cmd, uintptr_t arg)
{
    struct bcm_flock *d = (struct bcm_flock *)arg;
    struct flock h;
    int r;
    switch (cmd) {
    case 0: /* F_DUPFD */
        return fcntl(fd, F_DUPFD, (int)arg);
    case 67: /* F_DUPFD_CLOEXEC */
        return fcntl(fd, F_DUPFD_CLOEXEC, (int)arg);
    case 1: /* F_GETFD */
        return fcntl(fd, F_GETFD);
    case 2: /* F_SETFD: FD_CLOEXEC is 1 on each system */
        return fcntl(fd, F_SETFD, (int)arg);
    case 3: /* F_GETFL */
        r = fcntl(fd, F_GETFL);
        return r < 0 ? r : bcm_oflags_darwin(r);
    case 4: /* F_SETFL */
        return fcntl(fd, F_SETFL, bcm_oflags((int)arg));
    case 7: /* F_GETLK */
    case 8: /* F_SETLK */
    case 9: /* F_SETLKW */
        memset(&h, 0, sizeof(h));
        switch (d->l_type) {
        case 1:
            h.l_type = F_RDLCK;
            break;
        case 2:
            h.l_type = F_UNLCK;
            break;
        case 3:
            h.l_type = F_WRLCK;
            break;
        default:
            errno = EINVAL;
            return -1;
        }
        h.l_whence = d->l_whence;
        h.l_start = d->l_start;
        h.l_len = d->l_len;
        h.l_pid = d->l_pid;
        r = fcntl(fd, cmd == 7 ? F_GETLK : cmd == 8 ? F_SETLK : F_SETLKW, &h);
        if (!r && cmd == 7) {
            d->l_type = h.l_type == F_RDLCK ? 1 : h.l_type == F_WRLCK ? 3 : 2;
            d->l_whence = h.l_whence;
            d->l_start = h.l_start;
            d->l_len = h.l_len;
            d->l_pid = h.l_pid;
        }
        return r;
    default:
        /* For example F_FULLFSYNC and F_NOCACHE: only on macOS. */
        if (IsXnu())
            return fcntl(fd, cmd, arg);
        errno = EINVAL;
        return -1;
    }
}

BCM_HIDDEN int bcm_ioctl(int fd, unsigned long request, void *arg);

int bcm_ioctl(int fd, unsigned long request, void *arg)
{
    return ioctl(fd, request, arg);
}

/* mmap(): the flags of macOS. */
static void *bcm_mmap(void *addr, size_t len, int prot, int flags, int fd, int64_t off)
{
    int f = flags;
    if (!IsXnu()) {
        f = flags & 3; /* MAP_SHARED, MAP_PRIVATE */
        f |= (flags & 0x10) ? MAP_FIXED : 0;
        f |= (flags & 0x40) ? MAP_NORESERVE : 0;
        f |= (flags & 0x1000) ? MAP_ANONYMOUS : 0;
    }
    return mmap(addr, len, prot, f, fd, off);
}

/* struct statfs of macOS (64-bit inodes). */
struct bcm_statfs {
    uint32_t f_bsize;
    int32_t f_iosize;
    uint64_t f_blocks, f_bfree, f_bavail, f_files, f_ffree;
    int32_t f_fsid[2];
    uint32_t f_owner, f_type, f_flags, f_fssubtype;
    char f_fstypename[16], f_mntonname[1024], f_mntfromname[1024];
    uint32_t f_flags_ext, f_reserved[7];
};
_Static_assert(sizeof(struct bcm_statfs) == 2168, "the struct statfs of macOS");

static int bcm_statfs_out(int r, const struct statfs *h, struct bcm_statfs *d)
{
    if (r)
        return r;
    memset(d, 0, sizeof(*d));
    d->f_bsize = (uint32_t)(h->f_frsize ? h->f_frsize : h->f_bsize);
    d->f_iosize = (int32_t)h->f_bsize;
    d->f_blocks = (uint64_t)h->f_blocks;
    d->f_bfree = (uint64_t)h->f_bfree;
    d->f_bavail = (uint64_t)h->f_bavail;
    d->f_files = (uint64_t)h->f_files;
    d->f_ffree = (uint64_t)h->f_ffree;
    memcpy(d->f_fsid, &h->f_fsid, sizeof(d->f_fsid));
    d->f_owner = h->f_owner;
    d->f_type = (uint32_t)h->f_type;
    d->f_flags = (uint32_t)h->f_flags;
    memcpy(d->f_fstypename, h->f_fstypename, sizeof(d->f_fstypename) - 1);
    return 0;
}

static int bcm_statfs(const char *path, struct bcm_statfs *d)
{
    struct statfs h;
    return bcm_statfs_out(statfs(path, &h), &h, d);
}

static int bcm_fstatfs(int fd, struct bcm_statfs *d)
{
    struct statfs h;
    return bcm_statfs_out(fstatfs(fd, &h), &h, d);
}

/* sysctlbyname(): the counts of CPUs and the memory, for SQLite. */
static int bcm_sysctlbyname(const char *name, void *old, size_t *oldlen, void *new, size_t newlen)
{
    int64_t v;
    size_t size;
    (void)newlen;
    if (new) {
        errno = EPERM;
        return -1;
    }
    if (!strcmp(name, "hw.ncpu") || !strcmp(name, "hw.activecpu") || !strcmp(name, "hw.logicalcpu") ||
        !strcmp(name, "hw.physicalcpu") || !strcmp(name, "hw.logicalcpu_max") ||
        !strcmp(name, "hw.physicalcpu_max")) {
        v = sysconf(_SC_NPROCESSORS_ONLN);
        size = 4;
    } else if (!strcmp(name, "hw.memsize")) {
        v = (int64_t)sysconf(_SC_PHYS_PAGES) * sysconf(_SC_PAGESIZE);
        size = 8;
    } else if (!strcmp(name, "hw.pagesize")) {
        v = sysconf(_SC_PAGESIZE);
        size = 8;
    } else {
        errno = ENOENT;
        return -1;
    }
    if (!oldlen) {
        errno = EINVAL;
        return -1;
    }
    if (old) {
        if (*oldlen < size) {
            if (*oldlen != 4) {
                errno = ENOMEM;
                return -1;
            }
            size = 4;
        }
        if (size == 4) {
            int32_t w = (int32_t)v;
            memcpy(old, &w, 4);
        } else {
            memcpy(old, &v, 8);
        }
    }
    *oldlen = size;
    return 0;
}

/* confstr(): the folders of macOS (_CS_DARWIN_USER_TEMP_DIR) are not
 * known; SQLite then reads TMPDIR. */
static size_t bcm_confstr(int name, char *buf, size_t len)
{
    (void)name, (void)buf, (void)len;
    errno = EINVAL;
    return 0;
}

/* gethostuuid(): a fixed id, for the lock proxies of SQLite. */
static int bcm_gethostuuid(unsigned char id[16], const struct timespec *wait)
{
    (void)wait;
    memset(id, 0, 16);
    return 0;
}

/* fsctl(): not supported. */
static int bcm_fsctl(const char *path, unsigned long request, void *data, unsigned options)
{
    (void)path, (void)request, (void)data, (void)options;
    errno = ENOTSUP;
    return -1;
}

static void bcm_srandomdev(void)
{
    unsigned seed = 0;
    if (getrandom(&seed, sizeof(seed), 0) != (ssize_t)sizeof(seed))
        seed = (unsigned)time(NULL) ^ (unsigned)getpid();
    srandom(seed);
}

/* The zones of malloc of macOS: one zone, the heap of the program. The
 * code of SQLite calls the function size of its zone. On aarch64, each
 * function of the zone is a stub (bcn_so_tramp). */
struct bcm_zone {
    void *reserved1, *reserved2;
    size_t (*size)(struct bcm_zone *, const void *);
    void *(*malloc)(struct bcm_zone *, size_t);
    void *(*calloc)(struct bcm_zone *, size_t, size_t);
    void *(*valloc)(struct bcm_zone *, size_t);
    void (*free)(struct bcm_zone *, void *);
    void *(*realloc)(struct bcm_zone *, void *, size_t);
    void (*destroy)(struct bcm_zone *);
    const char *zone_name;
    void *more[16];
};
static struct bcm_zone bcm_zone;
static pthread_once_t bcm_zone_once = PTHREAD_ONCE_INIT;

static size_t bcm_zone_size(struct bcm_zone *z, const void *p)
{
    (void)z;
    return p ? malloc_usable_size((void *)p) : 0;
}

static void *bcm_zone_malloc(struct bcm_zone *z, size_t n)
{
    (void)z;
    return malloc(n);
}

static void *bcm_zone_calloc(struct bcm_zone *z, size_t n, size_t k)
{
    (void)z;
    return calloc(n, k);
}

static void bcm_zone_free(struct bcm_zone *z, void *p)
{
    (void)z;
    free(p);
}

static void *bcm_zone_realloc(struct bcm_zone *z, void *p, size_t n)
{
    (void)z;
    return realloc(p, n);
}

static void *bcm_zone_fn(void *f)
{
#if defined(__aarch64__)
    return so_dlstub(f, NULL);
#else
    return f;
#endif
}

static void bcm_zone_set(void)
{
    bcm_zone.size = (size_t(*)(struct bcm_zone *, const void *))bcm_zone_fn((void *)bcm_zone_size);
    bcm_zone.malloc = (void *(*)(struct bcm_zone *, size_t))bcm_zone_fn((void *)bcm_zone_malloc);
    bcm_zone.calloc = (void *(*)(struct bcm_zone *, size_t, size_t))bcm_zone_fn((void *)bcm_zone_calloc);
    bcm_zone.free = (void (*)(struct bcm_zone *, void *))bcm_zone_fn((void *)bcm_zone_free);
    bcm_zone.realloc = (void *(*)(struct bcm_zone *, void *, size_t))bcm_zone_fn((void *)bcm_zone_realloc);
    bcm_zone.zone_name = "DefaultMallocZone";
}

static struct bcm_zone *bcm_default_zone(void)
{
    pthread_once(&bcm_zone_once, bcm_zone_set);
    return &bcm_zone;
}

static struct bcm_zone *bcm_create_zone(size_t start, unsigned flags)
{
    (void)start, (void)flags;
    return bcm_default_zone();
}

static void bcm_zone_name(struct bcm_zone *z, const char *name)
{
    (void)z, (void)name;
}

static size_t bcm_malloc_size(const void *p)
{
    return bcm_zone_size(NULL, p);
}

static size_t bcm_malloc_good_size(size_t n)
{
    return n;
}

#if defined(__aarch64__)
/*
 * The variadic arguments of the code of macOS for aarch64 are on the
 * stack, 8 bytes each, and its va_list is the address of the next one. A
 * va_list of AAPCS64 with no register arguments left reads them from that
 * address. bcn_so_tramp_va copies 256 bytes of these arguments.
 */
typedef struct {
    void *stack, *gr_top, *vr_top;
    int gr_offs, vr_offs;
} bcm_va_t;
_Static_assert(sizeof(bcm_va_t) == sizeof(va_list), "the va_list of AAPCS64");
#define BCM_VA(ap, p)                                                                              \
    do {                                                                                           \
        bcm_va_t v_ = { (p), NULL, NULL, 0, 0 };                                                   \
        memcpy(&(ap), &v_, sizeof(ap));                                                            \
    } while (0)

/* The functions of ERTS, from the lookup of the load (bcn_so_lookup):
 * the tests that include this file have no ERTS. */
static void *bcm_erts(const char *name)
{
    void *f = bcn_so_lookup ? bcn_so_lookup(name) : NULL;
    if (!f)
        abort();
    return f;
}

/* Each function takes the address of the variadic arguments, or the
 * va_list of macOS, as its last argument. */
BCM_HIDDEN int bcm_vprintf(const char *f, void *p);
BCM_HIDDEN int bcm_vfprintf(FILE *o, const char *f, void *p);
BCM_HIDDEN int bcm_vsprintf(char *b, const char *f, void *p);
BCM_HIDDEN int bcm_vsnprintf(char *b, size_t n, const char *f, void *p);
BCM_HIDDEN int bcm_vdprintf(int fd, const char *f, void *p);
BCM_HIDDEN int bcm_vasprintf(char **b, const char *f, void *p);
BCM_HIDDEN int bcm_vsscanf(const char *s, const char *f, void *p);
BCM_HIDDEN void bcm_vsyslog(int pri, const char *f, void *p);
BCM_HIDDEN int bcm_vsnprintf_chk(char *b, size_t n, int flag, size_t dn, const char *f, void *p);
BCM_HIDDEN int bcm_vsprintf_chk(char *b, int flag, size_t dn, const char *f, void *p);
BCM_HIDDEN uint64_t bcm_make_tuple(void *env, unsigned n, uint64_t *p);
BCM_HIDDEN uint64_t bcm_make_list(void *env, unsigned n, uint64_t *p);
BCM_HIDDEN int bcm_enif_vfprintf(FILE *o, const char *f, void *p);
BCM_HIDDEN int bcm_enif_vsnprintf(char *b, size_t n, const char *f, void *p);

int bcm_vprintf(const char *f, void *p)
{
    va_list ap;
    BCM_VA(ap, p);
    return vprintf(f, ap);
}

int bcm_vfprintf(FILE *o, const char *f, void *p)
{
    va_list ap;
    BCM_VA(ap, p);
    return vfprintf(o, f, ap);
}

int bcm_vsprintf(char *b, const char *f, void *p)
{
    va_list ap;
    BCM_VA(ap, p);
    return vsprintf(b, f, ap);
}

int bcm_vsnprintf(char *b, size_t n, const char *f, void *p)
{
    va_list ap;
    BCM_VA(ap, p);
    return vsnprintf(b, n, f, ap);
}

int bcm_vdprintf(int fd, const char *f, void *p)
{
    va_list ap;
    BCM_VA(ap, p);
    return vdprintf(fd, f, ap);
}

int bcm_vasprintf(char **b, const char *f, void *p)
{
    va_list ap;
    BCM_VA(ap, p);
    return vasprintf(b, f, ap);
}

int bcm_vsscanf(const char *s, const char *f, void *p)
{
    va_list ap;
    BCM_VA(ap, p);
    return vsscanf(s, f, ap);
}

void bcm_vsyslog(int pri, const char *f, void *p)
{
    va_list ap;
    BCM_VA(ap, p);
    vsyslog(pri, f, ap);
}

int bcm_vsnprintf_chk(char *b, size_t n, int flag, size_t dn, const char *f, void *p)
{
    va_list ap;
    BCM_VA(ap, p);
    return bcn_vsnprintf_chk(b, n, flag, dn, f, ap);
}

int bcm_vsprintf_chk(char *b, int flag, size_t dn, const char *f, void *p)
{
    va_list ap;
    BCM_VA(ap, p);
    return bcn_vsprintf_chk(b, flag, dn, f, ap);
}

uint64_t bcm_make_tuple(void *env, unsigned n, uint64_t *p)
{
    static uint64_t (*f)(void *, const uint64_t *, unsigned);
    if (!f)
        f = (uint64_t(*)(void *, const uint64_t *, unsigned))bcm_erts("enif_make_tuple_from_array");
    return f(env, p, n);
}

uint64_t bcm_make_list(void *env, unsigned n, uint64_t *p)
{
    static uint64_t (*f)(void *, const uint64_t *, unsigned);
    if (!f)
        f = (uint64_t(*)(void *, const uint64_t *, unsigned))bcm_erts("enif_make_list_from_array");
    return f(env, p, n);
}

int bcm_enif_vfprintf(FILE *o, const char *f, void *p)
{
    static int (*g)(FILE *, const char *, va_list);
    va_list ap;
    if (!g)
        g = (int (*)(FILE *, const char *, va_list))bcm_erts("enif_vfprintf");
    BCM_VA(ap, p);
    return g(o, f, ap);
}

int bcm_enif_vsnprintf(char *b, size_t n, const char *f, void *p)
{
    static int (*g)(char *, size_t, const char *, va_list);
    va_list ap;
    if (!g)
        g = (int (*)(char *, size_t, const char *, va_list))bcm_erts("enif_vsnprintf");
    BCM_VA(ap, p);
    return g(b, n, f, ap);
}

/* The entries of the variadic functions: the address of the variadic
 * arguments (sp) goes into the register after the fixed arguments, or
 * the first variadic argument goes there. */
#define BCM_VA_ENTRY(NAME, INSN, TARGET)                                                           \
    ".globl " NAME "\n.hidden " NAME "\n.type " NAME ",@function\n" NAME ":\n\t" INSN            \
    "\n\tb " TARGET "\n.size " NAME ", .-" NAME "\n"
void bcm_e_printf(void), bcm_e_fprintf(void), bcm_e_sprintf(void), bcm_e_snprintf(void);
void bcm_e_dprintf(void), bcm_e_asprintf(void), bcm_e_sscanf(void), bcm_e_syslog(void);
void bcm_e_snprintf_chk(void), bcm_e_sprintf_chk(void), bcm_e_fcntl(void), bcm_e_ioctl(void);
void bcm_e_open(void), bcm_e_openat(void), bcm_e_make_tuple(void), bcm_e_make_list(void);
void bcm_e_enif_fprintf(void), bcm_e_enif_snprintf(void);
__asm__(".text\n"
        ".balign 16\n"
        BCM_VA_ENTRY("bcm_e_printf", "mov x1, sp", "bcm_vprintf")
        BCM_VA_ENTRY("bcm_e_fprintf", "mov x2, sp", "bcm_vfprintf")
        BCM_VA_ENTRY("bcm_e_sprintf", "mov x2, sp", "bcm_vsprintf")
        BCM_VA_ENTRY("bcm_e_snprintf", "mov x3, sp", "bcm_vsnprintf")
        BCM_VA_ENTRY("bcm_e_dprintf", "mov x2, sp", "bcm_vdprintf")
        BCM_VA_ENTRY("bcm_e_asprintf", "mov x2, sp", "bcm_vasprintf")
        BCM_VA_ENTRY("bcm_e_sscanf", "mov x2, sp", "bcm_vsscanf")
        BCM_VA_ENTRY("bcm_e_syslog", "mov x2, sp", "bcm_vsyslog")
        BCM_VA_ENTRY("bcm_e_snprintf_chk", "mov x5, sp", "bcm_vsnprintf_chk")
        BCM_VA_ENTRY("bcm_e_sprintf_chk", "mov x4, sp", "bcm_vsprintf_chk")
        BCM_VA_ENTRY("bcm_e_fcntl", "ldr x2, [sp]", "bcm_fcntl")
        BCM_VA_ENTRY("bcm_e_ioctl", "ldr x2, [sp]", "bcm_ioctl")
        BCM_VA_ENTRY("bcm_e_open", "ldr w2, [sp]", "bcm_open_c")
        BCM_VA_ENTRY("bcm_e_openat", "ldr w3, [sp]", "bcm_openat_c")
        BCM_VA_ENTRY("bcm_e_make_tuple", "mov x2, sp", "bcm_make_tuple")
        BCM_VA_ENTRY("bcm_e_make_list", "mov x2, sp", "bcm_make_list")
        BCM_VA_ENTRY("bcm_e_enif_fprintf", "mov x2, sp", "bcm_enif_vfprintf")
        BCM_VA_ENTRY("bcm_e_enif_snprintf", "mov x3, sp", "bcm_enif_vsnprintf"));
#endif

/* struct stat of macOS (64-bit inodes). */
struct bcm_stat {
    int32_t st_dev;
    uint16_t st_mode, st_nlink;
    uint64_t st_ino;
    uint32_t st_uid, st_gid;
    int32_t st_rdev, pad;
    struct timespec st_atim, st_mtim, st_ctim, st_birthtim;
    int64_t st_size, st_blocks;
    int32_t st_blksize;
    uint32_t st_flags, st_gen;
    int32_t st_lspare;
    int64_t st_qspare[2];
};
_Static_assert(sizeof(struct bcm_stat) == 144, "the struct stat of macOS");

static int bcm_stat_out(int r, const struct stat *h, struct bcm_stat *d)
{
    if (r)
        return r;
    memset(d, 0, sizeof(*d));
    d->st_dev = (int32_t)h->st_dev;
    d->st_mode = (uint16_t)h->st_mode;
    d->st_nlink = (uint16_t)h->st_nlink;
    d->st_ino = h->st_ino;
    d->st_uid = h->st_uid;
    d->st_gid = h->st_gid;
    d->st_rdev = (int32_t)h->st_rdev;
    d->st_atim = h->st_atim;
    d->st_mtim = h->st_mtim;
    d->st_ctim = h->st_ctim;
    d->st_birthtim = h->st_birthtim;
    d->st_size = h->st_size;
    d->st_blocks = h->st_blocks;
    d->st_blksize = (int32_t)h->st_blksize;
    d->st_flags = h->st_flags;
    d->st_gen = (uint32_t)h->st_gen;
    return 0;
}

static int bcm_fstat(int fd, struct bcm_stat *d)
{
    struct stat h;
    return bcm_stat_out(fstat(fd, &h), &h, d);
}

static int bcm_stat(const char *path, struct bcm_stat *d)
{
    struct stat h;
    return bcm_stat_out(stat(path, &h), &h, d);
}

static int bcm_lstat(const char *path, struct bcm_stat *d)
{
    struct stat h;
    return bcm_stat_out(lstat(path, &h), &h, d);
}

/* fstatat(): AT_FDCWD is -2, and AT_SYMLINK_NOFOLLOW is 0x20, on macOS. */
static int bcm_fstatat(int dir, const char *path, struct bcm_stat *d, int flags)
{
    struct stat h;
    if (!IsXnu())
        flags = (flags & 0x20) ? AT_SYMLINK_NOFOLLOW : 0;
    return bcm_stat_out(fstatat(dir == -2 ? AT_FDCWD : dir, path, &h, flags), &h, d);
}

/* struct dirent of macOS (64-bit inodes). */
struct bcm_dirent {
    uint64_t d_ino, d_seekoff;
    uint16_t d_reclen, d_namlen;
    uint8_t d_type;
    char d_name[1024];
};

static void bcm_dirent_out(const struct dirent *h, struct bcm_dirent *d)
{
    size_t n = strlen(h->d_name);
    if (n > sizeof(d->d_name) - 1)
        n = sizeof(d->d_name) - 1;
    d->d_ino = h->d_ino;
    d->d_seekoff = 0;
    d->d_reclen = (uint16_t)sizeof(*d);
    d->d_namlen = (uint16_t)n;
    d->d_type = h->d_type;
    memcpy(d->d_name, h->d_name, n);
    d->d_name[n] = '\0';
}

static int bcm_readdir_r(DIR *dir, struct bcm_dirent *e, struct bcm_dirent **res)
{
    struct dirent *h;
    int save = errno;
    errno = 0;
    h = readdir(dir);
    if (!h) {
        int e2 = errno;
        errno = save;
        *res = NULL;
        return e2;
    }
    bcm_dirent_out(h, e);
    *res = e;
    errno = save;
    return 0;
}

/* readdir(): one entry for each open directory, until closedir(). */
struct bcm_dir {
    struct bcm_dir *next;
    DIR *dir;
    struct bcm_dirent e;
};
static struct bcm_dir *bcm_dirs;
static pthread_mutex_t bcm_dirs_lock = PTHREAD_MUTEX_INITIALIZER;

static struct bcm_dirent *bcm_readdir(DIR *dir)
{
    struct dirent *h = readdir(dir);
    struct bcm_dir *d;
    if (!h)
        return NULL;
    pthread_mutex_lock(&bcm_dirs_lock);
    for (d = bcm_dirs; d && d->dir != dir; d = d->next)
        ;
    if (!d && (d = calloc(1, sizeof(*d)))) {
        d->dir = dir;
        d->next = bcm_dirs;
        bcm_dirs = d;
    }
    pthread_mutex_unlock(&bcm_dirs_lock);
    if (!d) {
        errno = ENOMEM;
        return NULL;
    }
    bcm_dirent_out(h, &d->e);
    return &d->e;
}

static int bcm_closedir(DIR *dir)
{
    struct bcm_dir **p, *d;
    pthread_mutex_lock(&bcm_dirs_lock);
    for (p = &bcm_dirs; *p && (*p)->dir != dir; p = &(*p)->next)
        ;
    if ((d = *p))
        *p = d->next;
    pthread_mutex_unlock(&bcm_dirs_lock);
    free(d);
    return closedir(dir);
}

/* stack_t of macOS: {ss_sp, ss_size, ss_flags}. */
struct bcm_stack {
    void *ss_sp;
    size_t ss_size;
    int ss_flags;
};

static int bcm_sigaltstack(const struct bcm_stack *ss, struct bcm_stack *old)
{
    stack_t h, ho;
    if (ss) {
        memset(&h, 0, sizeof(h));
        h.ss_sp = ss->ss_sp;
        h.ss_size = ss->ss_size;
        h.ss_flags = ss->ss_flags;
    }
    if (sigaltstack(ss ? &h : NULL, old ? &ho : NULL))
        return -1;
    if (old) {
        old->ss_sp = ho.ss_sp;
        old->ss_size = ho.ss_size;
        old->ss_flags = ho.ss_flags;
    }
    return 0;
}

/* sysconf(): the keys of macOS. */
static long bcm_sysconf(int name)
{
    switch (name) {
    case 3: return sysconf(_SC_CLK_TCK);
    case 5: return sysconf(_SC_OPEN_MAX);
    case 29: return sysconf(_SC_PAGESIZE);
    case 57: return sysconf(_SC_NPROCESSORS_CONF);
    case 58: return sysconf(_SC_NPROCESSORS_ONLN);
    case 70: return sysconf(_SC_GETGR_R_SIZE_MAX);
    case 71: return sysconf(_SC_GETPW_R_SIZE_MAX);
    case 200: return sysconf(_SC_PHYS_PAGES);
    default:
        errno = EINVAL;
        return -1;
    }
}

/* pthread: the static initializers of macOS have a signature in their
 * first 8 bytes. Those of Cosmopolitan are zeros. The first use of such an
 * object makes it an object of Cosmopolitan (64 bytes for a mutex, 48 for
 * a condition variable on macOS, more than Cosmopolitan needs). */
static pthread_mutex_t bcm_fix_lock = PTHREAD_MUTEX_INITIALIZER;

static void bcm_mutex_fix(pthread_mutex_t *m)
{
    uint64_t sig;
    int type = -1;
    memcpy(&sig, m, sizeof(sig));
    if ((sig & ~(uint64_t)0xf) != 0x32AAABA0u)
        return;
    pthread_mutex_lock(&bcm_fix_lock);
    memcpy(&sig, m, sizeof(sig));
    switch (sig) {
    case 0x32AAABA7u: /* PTHREAD_MUTEX_INITIALIZER */
    case 0x32AAABA3u: /* the first-fit initializer */
        type = PTHREAD_MUTEX_DEFAULT;
        break;
    case 0x32AAABA1u:
        type = PTHREAD_MUTEX_ERRORCHECK;
        break;
    case 0x32AAABA2u:
        type = PTHREAD_MUTEX_RECURSIVE;
        break;
    }
    if (type >= 0) {
        memset(m, 0, 64);
        if (type != PTHREAD_MUTEX_DEFAULT) {
            pthread_mutexattr_t a;
            pthread_mutexattr_init(&a);
            pthread_mutexattr_settype(&a, type);
            pthread_mutex_init(m, &a);
            pthread_mutexattr_destroy(&a);
        }
    }
    pthread_mutex_unlock(&bcm_fix_lock);
}

static void bcm_cond_fix(pthread_cond_t *c)
{
    uint64_t sig;
    memcpy(&sig, c, sizeof(sig));
    if (sig != 0x3CB0B1BBu)
        return;
    pthread_mutex_lock(&bcm_fix_lock);
    memcpy(&sig, c, sizeof(sig));
    if (sig == 0x3CB0B1BBu)
        memset(c, 0, 48);
    pthread_mutex_unlock(&bcm_fix_lock);
}

static int bcm_mutex_lock(pthread_mutex_t *m)
{
    bcm_mutex_fix(m);
    return pthread_mutex_lock(m);
}

static int bcm_mutex_trylock(pthread_mutex_t *m)
{
    bcm_mutex_fix(m);
    return pthread_mutex_trylock(m);
}

static int bcm_mutex_unlock(pthread_mutex_t *m)
{
    bcm_mutex_fix(m);
    return pthread_mutex_unlock(m);
}

static int bcm_mutex_destroy(pthread_mutex_t *m)
{
    bcm_mutex_fix(m);
    return pthread_mutex_destroy(m);
}

/* The mutex types of macOS: NORMAL 0, ERRORCHECK 1, RECURSIVE 2. */
static int bcm_mutexattr_settype(pthread_mutexattr_t *a, int type)
{
    switch (type) {
    case 0: return pthread_mutexattr_settype(a, PTHREAD_MUTEX_NORMAL);
    case 1: return pthread_mutexattr_settype(a, PTHREAD_MUTEX_ERRORCHECK);
    case 2: return pthread_mutexattr_settype(a, PTHREAD_MUTEX_RECURSIVE);
    default: return EINVAL;
    }
}

static int bcm_cond_wait(pthread_cond_t *c, pthread_mutex_t *m)
{
    bcm_cond_fix(c);
    bcm_mutex_fix(m);
    return pthread_cond_wait(c, m);
}

static int bcm_cond_timedwait(pthread_cond_t *c, pthread_mutex_t *m, const struct timespec *t)
{
    bcm_cond_fix(c);
    bcm_mutex_fix(m);
    return pthread_cond_timedwait(c, m, t);
}

static int bcm_cond_signal(pthread_cond_t *c)
{
    bcm_cond_fix(c);
    return pthread_cond_signal(c);
}

static int bcm_cond_broadcast(pthread_cond_t *c)
{
    bcm_cond_fix(c);
    return pthread_cond_broadcast(c);
}

static int bcm_cond_destroy(pthread_cond_t *c)
{
    bcm_cond_fix(c);
    return pthread_cond_destroy(c);
}

/* pthread_setname_np() of macOS names the thread that calls it. */
static int bcm_setname(const char *name)
{
    return pthread_setname_np(pthread_self(), name);
}

static int bcm_threadid(pthread_t t, uint64_t *id)
{
    pthread_id_np_t k;
    if (!id)
        return EINVAL;
    if (pthread_getunique_np(t ? t : pthread_self(), &k))
        return ESRCH;
    *id = (uint64_t)k;
    return 0;
}

/* The top of the stack of the thread, and its size. */
static int bcm_stack_of(pthread_t t, uintptr_t *top, size_t *size)
{
    pthread_attr_t a;
    void *addr;
    if (pthread_getattr_np(t, &a))
        return -1;
    if (pthread_attr_getstack(&a, &addr, size)) {
        pthread_attr_destroy(&a);
        return -1;
    }
    pthread_attr_destroy(&a);
    *top = (uintptr_t)addr + *size;
    return 0;
}

static void *bcm_stackaddr(pthread_t t)
{
    uintptr_t top;
    size_t size;
    return bcm_stack_of(t, &top, &size) ? NULL : (void *)top;
}

static size_t bcm_stacksize(pthread_t t)
{
    uintptr_t top;
    size_t size;
    return bcm_stack_of(t, &top, &size) ? 0 : size;
}

/* CCRandomGenerateBytes() of CommonCrypto: 0 is kCCSuccess. */
static int bcm_random(void *p, size_t n)
{
    uint8_t *b = p;
    while (n) {
        ssize_t r = getrandom(b, n, 0);
        if (r < 0) {
            if (errno == EINTR)
                continue;
            return -4300; /* kCCRNGFailure */
        }
        b += r;
        n -= (size_t)r;
    }
    return 0;
}

/* The semaphores of libdispatch. A wait takes DISPATCH_TIME_FOREVER or
 * DISPATCH_TIME_NOW: an import of dispatch_time() (another timeout) stops
 * the load. */
struct bcm_sem {
    pthread_mutex_t m;
    pthread_cond_t c;
    long value;
};

static void *bcm_sem_create(long value)
{
    struct bcm_sem *s;
    if (value < 0 || !(s = calloc(1, sizeof(*s))))
        return NULL;
    pthread_mutex_init(&s->m, NULL);
    pthread_cond_init(&s->c, NULL);
    s->value = value;
    return s;
}

static long bcm_sem_signal(void *p)
{
    struct bcm_sem *s = p;
    pthread_mutex_lock(&s->m);
    s->value++;
    pthread_cond_signal(&s->c);
    pthread_mutex_unlock(&s->m);
    return 0;
}

static long bcm_sem_wait(void *p, uint64_t timeout)
{
    struct bcm_sem *s = p;
    long r = 0;
    pthread_mutex_lock(&s->m);
    if (timeout == 0) {
        if (s->value > 0)
            s->value--;
        else
            r = 1;
    } else {
        while (s->value <= 0)
            pthread_cond_wait(&s->c, &s->m);
        s->value--;
    }
    pthread_mutex_unlock(&s->m);
    return r;
}

static void bcm_release(void *p)
{
    struct bcm_sem *s = p;
    if (!s)
        return;
    pthread_cond_destroy(&s->c);
    pthread_mutex_destroy(&s->m);
    free(s);
}

/* The destructors of the thread-local variables: the module stays, and a
 * thread of a NIF ends with the program. */
static void bcm_tlv_atexit(void (*f)(void *), void *obj)
{
    (void)f, (void)obj;
}

/* The images of dyld: none, for the backtraces of Rust. */
static uint32_t bcm_image_count(void)
{
    return 0;
}

static void *bcm_image_null(uint32_t i)
{
    (void)i;
    return NULL;
}

static intptr_t bcm_image_slide(uint32_t i)
{
    (void)i;
    return 0;
}

static void bcm_bzero(void *p, size_t n)
{
    memset(p, 0, n);
}

/* dlsym(): the handles of macOS RTLD_DEFAULT (-2), RTLD_SELF (-3) and
 * RTLD_MAIN_ONLY (-5) are the program. */
static void *bcm_dlsym(void *h, const char *name)
{
    intptr_t k = (intptr_t)h;
    return bcn_so_dlsym(k == -2 || k == -3 || k == -5 ? NULL : h, name);
}

/* The lazy binder of dyld: the loader binds each import at the load. */
static void bcm_stub_binder(void)
{
    abort();
}

/* The shims, by the name of macOS without its "_". */
static const struct {
    const char *name;
    void *addr;
} bcm_shims[] = {
    { "CCRandomGenerateBytes", (void *)bcm_random },
    { "__error", (void *)bcm_error },
    { "__memcpy_chk", (void *)bcn_memcpy_chk },
    { "__memmove_chk", (void *)bcn_memmove_chk },
    { "__memset_chk", (void *)bcn_memset_chk },
    { "__stack_chk_guard", (void *)&bcn_stack_guard },
    { "__stderrp", (void *)&stderr },
    { "__stdinp", (void *)&stdin },
    { "__stdoutp", (void *)&stdout },
    { "__stpcpy_chk", (void *)bcn_stpcpy_chk },
    { "__strcat_chk", (void *)bcn_strcat_chk },
    { "__strcpy_chk", (void *)bcn_strcpy_chk },
    { "__strlcat_chk", (void *)bcn_strlcat_chk },
    { "__strlcpy_chk", (void *)bcn_strlcpy_chk },
    { "__strncat_chk", (void *)bcn_strncat_chk },
    { "__strncpy_chk", (void *)bcn_strncpy_chk },
    { "_dyld_get_image_header", (void *)bcm_image_null },
    { "_dyld_get_image_name", (void *)bcm_image_null },
    { "_dyld_get_image_vmaddr_slide", (void *)bcm_image_slide },
    { "_dyld_image_count", (void *)bcm_image_count },
    { "__bzero", (void *)bcm_bzero },
    { "_tlv_atexit", (void *)bcm_tlv_atexit },
    { "bzero", (void *)bcm_bzero },
    { "closedir", (void *)bcm_closedir },
    { "confstr", (void *)bcm_confstr },
    { "dispatch_release", (void *)bcm_release },
    { "dispatch_semaphore_create", (void *)bcm_sem_create },
    { "dispatch_semaphore_signal", (void *)bcm_sem_signal },
    { "dispatch_semaphore_wait", (void *)bcm_sem_wait },
    { "dlclose", (void *)bcn_so_dlclose },
    { "dlerror", (void *)bcn_so_dlerror },
    { "dlopen", (void *)bcn_so_dlopen },
    { "dlsym", (void *)bcm_dlsym },
    { "dyld_stub_binder", (void *)bcm_stub_binder },
    { "flock", (void *)flock },
    { "fsctl", (void *)bcm_fsctl },
    { "fstat", (void *)bcm_fstat },
    { "fstatat", (void *)bcm_fstatat },
    { "fstatfs", (void *)bcm_fstatfs },
    { "futimes", (void *)futimes },
    { "gethostuuid", (void *)bcm_gethostuuid },
    { "lstat", (void *)bcm_lstat },
    { "malloc_create_zone", (void *)bcm_create_zone },
    { "malloc_default_zone", (void *)bcm_default_zone },
    { "malloc_good_size", (void *)bcm_malloc_good_size },
    { "malloc_set_zone_name", (void *)bcm_zone_name },
    { "malloc_size", (void *)bcm_malloc_size },
    { "malloc_zone_calloc", (void *)bcm_zone_calloc },
    { "malloc_zone_free", (void *)bcm_zone_free },
    { "malloc_zone_malloc", (void *)bcm_zone_malloc },
    { "malloc_zone_realloc", (void *)bcm_zone_realloc },
    { "mmap", (void *)bcm_mmap },
#if defined(__aarch64__)
    { "__snprintf_chk", (void *)bcm_e_snprintf_chk },
    { "__sprintf_chk", (void *)bcm_e_sprintf_chk },
    { "__vsnprintf_chk", (void *)bcm_vsnprintf_chk },
    { "__vsprintf_chk", (void *)bcm_vsprintf_chk },
    { "asprintf", (void *)bcm_e_asprintf },
    { "dprintf", (void *)bcm_e_dprintf },
    { "enif_fprintf", (void *)bcm_e_enif_fprintf },
    { "enif_make_list", (void *)bcm_e_make_list },
    { "enif_make_tuple", (void *)bcm_e_make_tuple },
    { "enif_snprintf", (void *)bcm_e_enif_snprintf },
    { "enif_vfprintf", (void *)bcm_enif_vfprintf },
    { "enif_vsnprintf", (void *)bcm_enif_vsnprintf },
    { "fcntl", (void *)bcm_e_fcntl },
    { "fprintf", (void *)bcm_e_fprintf },
    { "ioctl", (void *)bcm_e_ioctl },
    { "open", (void *)bcm_e_open },
    { "openat", (void *)bcm_e_openat },
    { "printf", (void *)bcm_e_printf },
    { "snprintf", (void *)bcm_e_snprintf },
    { "sprintf", (void *)bcm_e_sprintf },
    { "sscanf", (void *)bcm_e_sscanf },
    { "syslog", (void *)bcm_e_syslog },
    { "vasprintf", (void *)bcm_vasprintf },
    { "vdprintf", (void *)bcm_vdprintf },
    { "vfprintf", (void *)bcm_vfprintf },
    { "vprintf", (void *)bcm_vprintf },
    { "vsnprintf", (void *)bcm_vsnprintf },
    { "vsprintf", (void *)bcm_vsprintf },
    { "vsscanf", (void *)bcm_vsscanf },
    { "vsyslog", (void *)bcm_vsyslog },
#else
    { "__snprintf_chk", (void *)bcn_snprintf_chk },
    { "__sprintf_chk", (void *)bcn_sprintf_chk },
    { "__vsnprintf_chk", (void *)bcn_vsnprintf_chk },
    { "__vsprintf_chk", (void *)bcn_vsprintf_chk },
    { "fcntl", (void *)bcm_fcntl },
    { "open", (void *)bcm_open_c },
    { "openat", (void *)bcm_openat_c },
#endif
    { "pread", (void *)pread },
    { "pthread_cond_broadcast", (void *)bcm_cond_broadcast },
    { "pthread_cond_destroy", (void *)bcm_cond_destroy },
    { "pthread_cond_signal", (void *)bcm_cond_signal },
    { "pthread_cond_timedwait", (void *)bcm_cond_timedwait },
    { "pthread_cond_wait", (void *)bcm_cond_wait },
    { "pthread_get_stackaddr_np", (void *)bcm_stackaddr },
    { "pthread_get_stacksize_np", (void *)bcm_stacksize },
    { "pthread_mutex_destroy", (void *)bcm_mutex_destroy },
    { "pthread_mutex_lock", (void *)bcm_mutex_lock },
    { "pthread_mutex_trylock", (void *)bcm_mutex_trylock },
    { "pthread_mutex_unlock", (void *)bcm_mutex_unlock },
    { "pthread_mutexattr_settype", (void *)bcm_mutexattr_settype },
    { "pthread_setname_np", (void *)bcm_setname },
    { "pthread_threadid_np", (void *)bcm_threadid },
    { "pwrite", (void *)pwrite },
    { "random", (void *)random },
    { "readdir", (void *)bcm_readdir },
    { "readdir_r", (void *)bcm_readdir_r },
    { "sigaltstack", (void *)bcm_sigaltstack },
    { "srandomdev", (void *)bcm_srandomdev },
    { "stat", (void *)bcm_stat },
    { "statfs", (void *)bcm_statfs },
    { "sysconf", (void *)bcm_sysconf },
    { "sysctlbyname", (void *)bcm_sysctlbyname },
    { "utimes", (void *)utimes },
};

#if defined(__aarch64__)
/* The functions with variadic arguments or a va_list that have no entry
 * above: the code of macOS for aarch64 gives these arguments in another
 * form. A dylib that needs one of them does not load there. */
static const char *const bcm_variadic[] = {
    "err", "errx", "execl", "execle", "execlp", "fscanf", "scanf", "verr", "verrx",
    "vfscanf", "vscanf", "vwarn", "vwarnx", "warn", "warnx",
};
#else
/* The functions of x86_64 with a structure of 32-bit inodes: the code of
 * macOS for x86_64 names the functions of 64-bit inodes NAME$INODE64. */
static const char *const bcm_inode32[] = {
    "fstat", "fstatat", "fstatfs", "lstat", "readdir", "readdir_r", "stat", "statfs",
};
#endif

/* The libraries that a dylib can need: their imports are in the shims
 * and in the table of the program. */
static int bcm_dylib_ok(const char *name)
{
    return !strcmp(name, "/usr/lib/libSystem.B.dylib") || !strcmp(name, "/usr/lib/libiconv.2.dylib");
}

/* The state of one load of a dylib. */
typedef struct {
    bcn_load_t l;          /* fail(), the TLS fields and the threads */
    const uint8_t *bytes;
    size_t size;
    uint8_t *base;         /* the address of vmaddr 0 */
    uint64_t lo, hi;       /* the range of the vmaddrs of the segments */
    const bcm_seg *seg[BCM_MAX_SEGS];
    unsigned nseg;
    unsigned ndylib;
#if defined(__aarch64__)
    uint8_t *stubs;
    size_t nstubs;
    uintptr_t stub_target[BCM_MAX_STUBS];
#endif
    uint64_t tls_start;    /* the vmaddr of the TLS template */
    uint64_t hdr;          /* the vmaddr of the Mach-O header */
} bcm_t;

static int bcm_in(bcm_t *s, uint64_t v, uint64_t n)
{
    return v >= s->lo && v <= s->hi && n <= s->hi - v;
}

#if defined(__aarch64__)
/* The size of the stubs, before the FDEs in the data of the module. */
#define BCM_STUB_AREA ((size_t)BCM_MAX_STUBS * BCN_SO_STUB)

/* The stub of the function A, with the name NAME: one for each function. */
static uintptr_t bcm_stub(bcm_t *s, uintptr_t a, const char *name)
{
    size_t k;
    for (k = 0; k < s->nstubs; k++)
        if (s->stub_target[k] == a)
            return (uintptr_t)(s->stubs + k * BCN_SO_STUB);
    if (s->nstubs >= BCM_MAX_STUBS)
        return 0;
    so_stub_write(s->stubs + s->nstubs * BCN_SO_STUB, a, so_va_name(name, 1));
    s->stub_target[s->nstubs] = a;
    return (uintptr_t)(s->stubs + s->nstubs++ * BCN_SO_STUB);
}
#else
#define BCM_STUB_AREA ((size_t)0)
#endif

/* The address of the import NAME (with its "_"). WEAK: a missing name is
 * 0. A suffix such as $INODE64 or $NOCANCEL names a variant of the
 * function: the shims and the program have the variant of macOS today. */
static int bcm_import(bcm_t *s, const char *name, int weak, uintptr_t *out)
{
    char c[256];
    const char *dollar;
    size_t k, len;
    void *a = NULL;
    name += name[0] == '_';
    dollar = strchr(name, '$');
    len = dollar ? (size_t)(dollar - name) : strlen(name);
    if (len >= sizeof(c))
        return fail(&s->l, "the dylib needs a name that is too long");
    memcpy(c, name, len);
    c[len] = '\0';
#if defined(__x86_64__)
    for (k = 0; k < sizeof(bcm_inode32) / sizeof(bcm_inode32[0]); k++)
        if (!strcmp(c, bcm_inode32[k]) && (!dollar || strcmp(dollar, "$INODE64")))
            return fail(&s->l, "the dylib needs %.100s with 32-bit inodes, which the loader does not support", name);
#endif
    if (!strcmp(c, "_tlv_bootstrap")) {
        *out = (uintptr_t)bcm_tlv_get;
        return 1;
    }
    for (k = 0; k < sizeof(bcm_shims) / sizeof(bcm_shims[0]); k++)
        if (!strcmp(c, bcm_shims[k].name)) {
            a = bcm_shims[k].addr;
            break;
        }
#if defined(__aarch64__)
    for (k = 0; !a && k < sizeof(bcm_variadic) / sizeof(bcm_variadic[0]); k++)
        if (!strcmp(c, bcm_variadic[k]))
            return fail(&s->l, "the dylib needs %.100s, a function with variadic arguments, which the loader does not support", c);
#endif
    if (!a)
        a = s->l.lookup(c);
#ifdef BEAM_COM_NIF_TEST
    if (!a && !weak && bcn_missing) {
        bcn_missing(c);
        a = (void *)bcn_missing;
    }
#endif
    if (!a) {
        if (weak) {
            *out = 0;
            return 1;
        }
        return fail(&s->l, "the dylib needs %.100s, which the program does not have", c);
    }
#if defined(__aarch64__)
    /* A function of the program (in its text) gets a stub. A variable
     * gets its address. */
    if ((uintptr_t)a >= (uintptr_t)__executable_start && (uintptr_t)a < (uintptr_t)__etext) {
        if (!(*out = bcm_stub(s, (uintptr_t)a, c)))
            return fail(&s->l, "the dylib has more than %d imports", BCM_MAX_STUBS);
        return 1;
    }
#endif
    *out = (uintptr_t)a;
    return 1;
}

static int bcm_uleb(const uint8_t **p, const uint8_t *end, uint64_t *v)
{
    uint64_t r = 0;
    unsigned shift = 0;
    while (*p < end) {
        uint8_t b = *(*p)++;
        if (shift < 64)
            r |= (uint64_t)(b & 0x7f) << shift;
        shift += 7;
        if (!(b & 0x80)) {
            *v = r;
            return 1;
        }
    }
    return 0;
}

static int bcm_sleb(const uint8_t **p, const uint8_t *end, int64_t *v)
{
    int64_t r = 0;
    unsigned shift = 0;
    uint8_t b = 0;
    while (*p < end) {
        b = *(*p)++;
        if (shift < 64)
            r |= (int64_t)(b & 0x7f) << shift;
        shift += 7;
        if (!(b & 0x80)) {
            if (shift < 64 && (b & 0x40))
                r |= -((int64_t)1 << shift);
            *v = r;
            return 1;
        }
    }
    return 0;
}

/* The vmaddr of offset OFF in the segment SEG, and a check of 8 bytes. */
static int bcm_at(bcm_t *s, uint64_t seg, uint64_t off, uint8_t **p)
{
    uint64_t v;
    if (seg >= s->nseg || off > s->seg[seg]->vmsize || s->seg[seg]->vmsize - off < 8)
        return fail(&s->l, "a fixup is outside its segment");
    v = s->seg[seg]->vmaddr + off;
    if (!bcm_in(s, v, 8))
        return fail(&s->l, "a fixup is outside the dylib");
    *p = s->base + v;
    return 1;
}

/* The rebase opcodes. */
static int bcm_rebase(bcm_t *s, const uint8_t *p, const uint8_t *end)
{
    uint64_t seg = 0, off = 0, n, skip;
    uint8_t *at;
    while (p < end) {
        uint8_t b = *p++, op = b & 0xf0, imm = b & 0x0f;
        switch (op) {
        case 0x00: /* DONE */
            return 1;
        case 0x10: /* SET_TYPE_IMM */
            if (imm != 1)
                return fail(&s->l, "a rebase of type %u is not supported", imm);
            break;
        case 0x20: /* SET_SEGMENT_AND_OFFSET_ULEB */
            seg = imm;
            if (!bcm_uleb(&p, end, &off))
                return fail(&s->l, "the rebase opcodes are broken");
            break;
        case 0x30: /* ADD_ADDR_ULEB */
            if (!bcm_uleb(&p, end, &n))
                return fail(&s->l, "the rebase opcodes are broken");
            off += n;
            break;
        case 0x40: /* ADD_ADDR_IMM_SCALED */
            off += (uint64_t)imm * 8;
            break;
        case 0x50: /* DO_REBASE_IMM_TIMES */
        case 0x60: /* DO_REBASE_ULEB_TIMES */
        case 0x70: /* DO_REBASE_ADD_ADDR_ULEB */
        case 0x80: /* DO_REBASE_ULEB_TIMES_SKIPPING_ULEB */
            n = imm;
            skip = 0;
            if (op == 0x60 || op == 0x80) {
                if (!bcm_uleb(&p, end, &n))
                    return fail(&s->l, "the rebase opcodes are broken");
            }
            if (op == 0x70) {
                n = 1;
                if (!bcm_uleb(&p, end, &skip))
                    return fail(&s->l, "the rebase opcodes are broken");
            }
            if (op == 0x80 && !bcm_uleb(&p, end, &skip))
                return fail(&s->l, "the rebase opcodes are broken");
            while (n--) {
                uint64_t v;
                if (!bcm_at(s, seg, off, &at))
                    return 0;
                memcpy(&v, at, 8);
                v += (uint64_t)(uintptr_t)s->base;
                memcpy(at, &v, 8);
                off += 8 + skip;
            }
            break;
        default:
            return fail(&s->l, "the rebase opcode %#x is not supported", op);
        }
    }
    return 1;
}

/* The bind opcodes. LAZY: the opcodes of the lazy binds, where DONE ends
 * one entry, not the list. */
static int bcm_bind(bcm_t *s, const uint8_t *p, const uint8_t *end, int lazy)
{
    uint64_t seg = 0, off = 0, n, skip;
    int64_t addend = 0, ordinal = 0;
    const char *name = NULL;
    int weak = 0;
    uint8_t *at;
    uintptr_t a;

    while (p < end) {
        uint8_t b = *p++, op = b & 0xf0, imm = b & 0x0f;
        switch (op) {
        case 0x00: /* DONE */
            if (!lazy)
                return 1;
            break;
        case 0x10: /* SET_DYLIB_ORDINAL_IMM */
            ordinal = imm;
            break;
        case 0x20: /* SET_DYLIB_ORDINAL_ULEB */
            if (!bcm_uleb(&p, end, &n))
                return fail(&s->l, "the bind opcodes are broken");
            ordinal = (int64_t)n;
            break;
        case 0x30: /* SET_DYLIB_SPECIAL_IMM */
            ordinal = imm ? (int64_t)(int8_t)(0xf0 | imm) : 0;
            break;
        case 0x40: /* SET_SYMBOL_TRAILING_FLAGS_IMM */
            name = (const char *)p;
            while (p < end && *p)
                p++;
            if (p >= end)
                return fail(&s->l, "the bind opcodes are broken");
            p++;
            weak = (imm & 1) != 0; /* BIND_SYMBOL_FLAGS_WEAK_IMPORT */
            break;
        case 0x50: /* SET_TYPE_IMM */
            if (imm != 1)
                return fail(&s->l, "a bind of type %u is not supported", imm);
            break;
        case 0x60: /* SET_ADDEND_SLEB */
            if (!bcm_sleb(&p, end, &addend))
                return fail(&s->l, "the bind opcodes are broken");
            break;
        case 0x70: /* SET_SEGMENT_AND_OFFSET_ULEB */
            seg = imm;
            if (!bcm_uleb(&p, end, &off))
                return fail(&s->l, "the bind opcodes are broken");
            break;
        case 0x80: /* ADD_ADDR_ULEB */
            if (!bcm_uleb(&p, end, &n))
                return fail(&s->l, "the bind opcodes are broken");
            off += n;
            break;
        case 0x90: /* DO_BIND */
        case 0xa0: /* DO_BIND_ADD_ADDR_ULEB */
        case 0xb0: /* DO_BIND_ADD_ADDR_IMM_SCALED */
        case 0xc0: /* DO_BIND_ULEB_TIMES_SKIPPING_ULEB */
            n = 1;
            skip = 0;
            if (op == 0xc0 && (!bcm_uleb(&p, end, &n) || !bcm_uleb(&p, end, &skip)))
                return fail(&s->l, "the bind opcodes are broken");
            if (!name)
                return fail(&s->l, "a bind has no symbol");
            if (ordinal > (int64_t)s->ndylib)
                return fail(&s->l, "a bind names the library %lld, and the dylib has %u",
                            (long long)ordinal, s->ndylib);
            if (!bcm_import(s, name, weak, &a))
                return 0;
            while (n--) {
                uint64_t v = a ? (uint64_t)a + (uint64_t)addend : 0;
                if (!bcm_at(s, seg, off, &at))
                    return 0;
                memcpy(at, &v, 8);
                off += 8 + skip;
            }
            if (op == 0xa0) {
                if (!bcm_uleb(&p, end, &n))
                    return fail(&s->l, "the bind opcodes are broken");
                off += n;
            } else if (op == 0xb0) {
                off += (uint64_t)imm * 8;
            }
            break;
        default:
            return fail(&s->l, "the bind opcode %#x is not supported", op);
        }
    }
    return 1;
}

/* The chained fixups D (SIZE bytes, LC_DYLD_CHAINED_FIXUPS). */
static int bcm_chained(bcm_t *s, const uint8_t *d, uint32_t size)
{
    uint32_t h[7], isize, i, nseg;
    uintptr_t *addr = NULL;
    int64_t *addend = NULL;
    int ok = 0;

    /* h: the version, the offsets of the starts, the imports and the
     * names, the count of the imports, and their two formats. */
    if (size < sizeof(h))
        return fail(&s->l, "the chained fixups are broken");
    memcpy(h, d, sizeof(h));
    isize = h[5] == 1 ? 4 : h[5] == 2 ? 8 : h[5] == 3 ? 16 : 0;
    if (h[0] != 0 || !isize || h[6] != 0)
        return fail(&s->l, "the chained fixups have a format that the loader does not support");
    if (h[1] > size || h[3] > size || h[2] > size || h[4] > (size - h[2]) / isize)
        return fail(&s->l, "the chained fixups are broken");
    addr = calloc(h[4] ? h[4] : 1, sizeof(*addr));
    addend = calloc(h[4] ? h[4] : 1, sizeof(*addend));
    if (!addr || !addend) {
        fail(&s->l, "no memory");
        goto out;
    }
    for (i = 0; i < h[4]; i++) {
        const uint8_t *e = d + h[2] + (size_t)i * isize;
        uint64_t name_off;
        int64_t ord;
        int weak;
        if (h[5] == 3) {
            uint64_t v;
            memcpy(&v, e, 8);
            ord = (int16_t)(v & 0xffff);
            weak = (v >> 16) & 1;
            name_off = v >> 32;
            memcpy(&addend[i], e + 8, 8);
        } else {
            uint32_t v;
            memcpy(&v, e, 4);
            ord = (int8_t)(v & 0xff);
            weak = (v >> 8) & 1;
            name_off = v >> 9;
            if (h[5] == 2) {
                int32_t a;
                memcpy(&a, e + 4, 4);
                addend[i] = a;
            }
        }
        if (ord > (int64_t)s->ndylib || name_off >= size - h[3] ||
            !memchr(d + h[3] + name_off, 0, size - h[3] - name_off)) {
            fail(&s->l, "an import of the chained fixups is broken");
            goto out;
        }
        if (!bcm_import(s, (const char *)d + h[3] + name_off, weak, &addr[i]))
            goto out;
    }
    if (size - h[1] < 4) {
        fail(&s->l, "the chained fixups are broken");
        goto out;
    }
    memcpy(&nseg, d + h[1], 4);
    if (nseg > (size - h[1] - 4) / 4) {
        fail(&s->l, "the chained fixups are broken");
        goto out;
    }
    for (i = 0; i < nseg; i++) {
        uint32_t so, j;
        uint16_t page_size, format, npages;
        uint64_t seg_off;
        const uint8_t *g;
        memcpy(&so, d + h[1] + 4 + 4 * i, 4);
        if (!so)
            continue;
        /* dyld_chained_starts_in_segment: size, page_size, pointer_format,
         * segment_offset, max_valid_pointer, page_count, page_start[]. */
        if (so > size - h[1] || size - h[1] - so < 22) {
            fail(&s->l, "the chained fixups are broken");
            goto out;
        }
        g = d + h[1] + so;
        memcpy(&page_size, g + 4, 2);
        memcpy(&format, g + 6, 2);
        memcpy(&seg_off, g + 8, 8);
        memcpy(&npages, g + 20, 2);
        if (format != 2 && format != 6) {
            fail(&s->l, "the chained fixups have the pointer format %u, which the loader does not support",
                 format);
            goto out;
        }
        if ((uint64_t)npages * 2 > size - h[1] - so - 22) {
            fail(&s->l, "the chained fixups are broken");
            goto out;
        }
        for (j = 0; j < npages; j++) {
            uint16_t start;
            uint64_t off;
            memcpy(&start, g + 22 + 2 * j, 2);
            if (start == 0xffff) /* DYLD_CHAINED_PTR_START_NONE */
                continue;
            if (start & 0x8000) {
                fail(&s->l, "the chained fixups are broken");
                goto out;
            }
            off = seg_off + (uint64_t)j * page_size + start;
            for (;;) {
                uint64_t v, next;
                uint8_t *at;
                if (!bcm_in(s, s->hdr + off, 8)) {
                    fail(&s->l, "a chained fixup is outside the dylib");
                    goto out;
                }
                at = s->base + s->hdr + off;
                memcpy(&v, at, 8);
                next = (v >> 51) & 0xfff;
                if (v >> 63) {
                    /* bind: the import (24 bits) and an addend (8 bits). */
                    uint64_t k = v & 0xffffff;
                    if (k >= h[4]) {
                        fail(&s->l, "a chained fixup names an import that the dylib does not have");
                        goto out;
                    }
                    v = addr[k] ? (uint64_t)addr[k] + (uint64_t)addend[k] + ((v >> 24) & 0xff) : 0;
                } else {
                    /* rebase: the target (36 bits) and its top byte. */
                    uint64_t target = v & 0xfffffffffull, high8 = (v >> 36) & 0xff;
                    v = (uint64_t)(uintptr_t)s->base + target + (format == 6 ? s->hdr : 0);
                    v += high8 << 56;
                }
                memcpy(at, &v, 8);
                if (!next)
                    break;
                off += next * 4;
            }
        }
    }
    ok = 1;
out:
    free(addr);
    free(addend);
    return ok;
}

/* The section SECT of the segment SEG, or NULL. */
static const bcm_sect *bcm_section(bcm_t *s, const char *seg, const char *sect)
{
    unsigned i, k;
    for (i = 0; i < s->nseg; i++) {
        const bcm_sect *sc = (const bcm_sect *)(s->seg[i] + 1);
        for (k = 0; k < s->seg[i]->nsects; k++)
            if (!strncmp(sc[k].segname, seg, 16) && !strncmp(sc[k].sectname, sect, 16))
                return &sc[k];
    }
    return NULL;
}

/* The compact unwind table (__unwind_info). */
#define BCM_UNWIND_MODE_MASK 0x0f000000u
#define BCM_UNWIND_HAS_LSDA 0x40000000u
#if defined(__aarch64__)
#define BCM_UNWIND_MODE_FRAME 0x04000000u  /* UNWIND_ARM64_MODE_FRAME */
#define BCM_RA 30                          /* the return address: x30 */
#else
#define BCM_UNWIND_MODE_RBP 0x01000000u    /* UNWIND_X86_64_MODE_RBP_FRAME */
#define BCM_UNWIND_MODE_IMMD 0x02000000u   /* UNWIND_X86_64_MODE_STACK_IMMD */
#define BCM_UNWIND_MODE_IND 0x03000000u    /* UNWIND_X86_64_MODE_STACK_IND */
#define BCM_RA 16                          /* the return address: rip */
#endif

typedef struct {
    uint32_t func, enc;
} bcm_cu;

/* A writer that only counts when P is NULL. */
typedef struct {
    uint8_t *p;
    size_t n;
} bcm_w;

static void bcm_put(bcm_w *w, const void *v, size_t n)
{
    if (w->p)
        memcpy(w->p + w->n, v, n);
    w->n += n;
}

static void bcm_byte(bcm_w *w, uint8_t b)
{
    bcm_put(w, &b, 1);
}

static void bcm_u32(bcm_w *w, uint32_t v)
{
    bcm_put(w, &v, 4);
}

static void bcm_u64(bcm_w *w, uint64_t v)
{
    bcm_put(w, &v, 8);
}

static void bcm_uleb_put(bcm_w *w, uint64_t v)
{
    do {
        uint8_t b = v & 0x7f;
        v >>= 7;
        bcm_byte(w, (uint8_t)(b | (v ? 0x80 : 0)));
    } while (v);
}

/* DW_CFA_offset: the register REG at CFA - 8 * OFF. */
static void bcm_cfa_offset(bcm_w *w, unsigned reg, unsigned off)
{
    if (reg < 64) {
        bcm_byte(w, (uint8_t)(0x80 | reg));
    } else {
        bcm_byte(w, 0x05); /* DW_CFA_offset_extended */
        bcm_uleb_put(w, reg);
    }
    bcm_uleb_put(w, off);
}

/* 1 when the compact entry ENC needs an FDE: a function that can call
 * another function, with no DWARF entry. */
static int bcm_cu_fde(uint32_t enc)
{
    uint32_t mode = enc & BCM_UNWIND_MODE_MASK;
#if defined(__aarch64__)
    return mode == BCM_UNWIND_MODE_FRAME;
#else
    return mode == BCM_UNWIND_MODE_RBP || mode == BCM_UNWIND_MODE_IMMD || mode == BCM_UNWIND_MODE_IND;
#endif
}

/* The CFA rules of the compact entry ENC of the function at FUNC (an
 * offset from the header), as libunwind reads the entry. 0 for an entry
 * that the loader cannot read. */
static int bcm_cu_cfa(bcm_t *s, bcm_w *w, uint32_t func, uint32_t enc)
{
#if defined(__aarch64__)
    static const uint8_t pairs[9][2] = {
        { 19, 20 }, { 21, 22 }, { 23, 24 }, { 25, 26 }, { 27, 28 },
        { 72, 73 }, { 74, 75 }, { 76, 77 }, { 78, 79 },
    };
    static const uint32_t bits[9] = { 0x1, 0x2, 0x4, 0x8, 0x10, 0x100, 0x200, 0x400, 0x800 };
    unsigned k, r, off = 3;
    (void)s, (void)func;
    /* CFA = x29 + 16; x29 at CFA - 16, x30 at CFA - 8, and the pairs
     * below them. */
    bcm_byte(w, 0x0c); /* DW_CFA_def_cfa */
    bcm_byte(w, 29);
    bcm_byte(w, 16);
    bcm_cfa_offset(w, 29, 2);
    bcm_cfa_offset(w, 30, 1);
    for (k = 0; k < 9; k++)
        if (enc & bits[k])
            for (r = 0; r < 2; r++)
                bcm_cfa_offset(w, pairs[k][r], off++);
    return 1;
#else
    /* The registers of a compact entry: 1 rbx, 2 r12, 3 r13, 4 r14,
     * 5 r15, 6 rbp, as DWARF numbers. */
    static const uint8_t dwarf[7] = { 0, 3, 12, 13, 14, 15, 6 };
    uint32_t mode = enc & BCM_UNWIND_MODE_MASK;
    unsigned i;
    if (mode == BCM_UNWIND_MODE_RBP) {
        /* CFA = rbp + 16; rbp at CFA - 16, rip at CFA - 8; the register
         * I of the list at rbp - 8 * OFFSET + 8 * I. */
        uint32_t off = (enc >> 16) & 0xff, regs = enc & 0x7fff;
        bcm_byte(w, 0x0c);
        bcm_byte(w, 6);
        bcm_byte(w, 16);
        bcm_cfa_offset(w, 6, 2);
        bcm_cfa_offset(w, BCM_RA, 1);
        for (i = 0; i < 5; i++) {
            uint32_t r = (regs >> (3 * i)) & 7;
            if (r && r < 6 && 2 + off > i)
                bcm_cfa_offset(w, dwarf[r], 2 + off - i);
        }
        return 1;
    } else {
        /* A function with no frame pointer: CFA = rsp + STACK; rip at
         * CFA - 8; the COUNT registers of the permutation below it. */
        uint32_t enc_size = (enc >> 16) & 0xff, adjust = (enc >> 13) & 7;
        uint32_t count = (enc >> 10) & 7, perm = enc & 0x3ff, stack = enc_size * 8;
        uint32_t unreg[6] = { 0 }, saved[6] = { 0 };
        int used[7] = { 0 };
        if (count > 6)
            return 0;
        if (mode == BCM_UNWIND_MODE_IND) {
            /* The size is in the "sub $SIZE, %rsp" of the function. */
            uint32_t sub;
            if (!bcm_in(s, s->hdr + func + enc_size, 4))
                return 0;
            memcpy(&sub, s->base + s->hdr + func + enc_size, 4);
            stack = sub + 8 * adjust;
        }
        switch (count) {
        case 6:
        case 5:
            unreg[0] = perm / 120;
            perm -= unreg[0] * 120;
            unreg[1] = perm / 24;
            perm -= unreg[1] * 24;
            unreg[2] = perm / 6;
            perm -= unreg[2] * 6;
            unreg[3] = perm / 2;
            perm -= unreg[3] * 2;
            unreg[4] = perm;
            break;
        case 4:
            unreg[0] = perm / 60;
            perm -= unreg[0] * 60;
            unreg[1] = perm / 12;
            perm -= unreg[1] * 12;
            unreg[2] = perm / 3;
            perm -= unreg[2] * 3;
            unreg[3] = perm;
            break;
        case 3:
            unreg[0] = perm / 20;
            perm -= unreg[0] * 20;
            unreg[1] = perm / 4;
            perm -= unreg[1] * 4;
            unreg[2] = perm;
            break;
        case 2:
            unreg[0] = perm / 5;
            perm -= unreg[0] * 5;
            unreg[1] = perm;
            break;
        case 1:
            unreg[0] = perm;
            break;
        }
        for (i = 0; i < count; i++) {
            unsigned renum = 0, u;
            for (u = 1; u < 7; u++)
                if (!used[u]) {
                    if (renum == unreg[i]) {
                        saved[i] = u;
                        used[u] = 1;
                        break;
                    }
                    renum++;
                }
            if (!saved[i])
                return 0;
        }
        if (stack < 8 + 8 * count)
            return 0;
        bcm_byte(w, 0x0c);
        bcm_byte(w, 7); /* rsp */
        bcm_uleb_put(w, stack);
        bcm_cfa_offset(w, BCM_RA, 1);
        for (i = 0; i < count; i++)
            bcm_cfa_offset(w, dwarf[saved[i]], 1 + count - i);
        return 1;
    }
#endif
}

/* The entries of the table, sorted by function, and an entry for its
 * end: *CU (malloc) and *N. */
static int bcm_cu_read(bcm_t *s, const uint8_t *u, uint64_t size, bcm_cu **cu, size_t *n)
{
    uint32_t h[7], i, j;
    size_t cap = 256;
    bcm_cu *a = malloc(cap * sizeof(*a)), *t;

    *cu = NULL;
    *n = 0;
    if (!a)
        return fail(&s->l, "no memory");
    if (size < sizeof(h))
        goto broken;
    memcpy(h, u, sizeof(h));
    /* h: version, common encodings (offset, count), personalities
     * (offset, count), index (offset, count). */
    if (h[0] != 1 || h[1] > size || h[2] > (size - h[1]) / 4 || h[3] > size || h[4] > (size - h[3]) / 4 ||
        h[5] > size || h[6] < 1 || h[6] > (size - h[5]) / 12)
        goto broken;
    for (i = 0; i + 1 < h[6]; i++) {
        uint32_t fl[3], kind;
        uint16_t ph[4];
        memcpy(fl, u + h[5] + 12 * i, 12);
        if (!fl[1])
            continue;
        if (fl[1] > size || size - fl[1] < 12)
            goto broken;
        memcpy(&kind, u + fl[1], 4);
        memcpy(ph, u + fl[1] + 4, 8);
        /* ph: the offset and the count of the entries, and (compressed
         * pages) the offset and the count of the encodings of the page. */
        for (j = 0; j < ph[1]; j++) {
            bcm_cu e;
            if (kind == 2) {
                if ((uint64_t)fl[1] + ph[0] + 8 * (j + 1) > size)
                    goto broken;
                memcpy(&e, u + fl[1] + ph[0] + 8 * j, 8);
            } else if (kind == 3) {
                uint32_t w, k;
                if ((uint64_t)fl[1] + ph[0] + 4 * (j + 1) > size)
                    goto broken;
                memcpy(&w, u + fl[1] + ph[0] + 4 * j, 4);
                e.func = fl[0] + (w & 0xffffff);
                k = w >> 24;
                if (k < h[2]) {
                    memcpy(&e.enc, u + h[1] + 4 * k, 4);
                } else if (k - h[2] < ph[3] && (uint64_t)fl[1] + ph[2] + 4 * (k - h[2] + 1) <= size) {
                    memcpy(&e.enc, u + fl[1] + ph[2] + 4 * (k - h[2]), 4);
                } else {
                    goto broken;
                }
            } else {
                goto broken;
            }
            if (*n + 2 > cap) {
                if (!(t = realloc(a, 2 * cap * sizeof(*a)))) {
                    free(a);
                    return fail(&s->l, "no memory");
                }
                a = t;
                cap *= 2;
            }
            a[(*n)++] = e;
        }
    }
    memcpy(&a[*n].func, u + h[5] + 12 * (h[6] - 1), 4);
    a[(*n)++].enc = 0;
    *cu = a;
    return 1;
broken:
    free(a);
    return fail(&s->l, "the compact unwind table (__unwind_info) is broken");
}

/* The LSDA of the function FUNC, as an offset from the header, or 0. */
static uint32_t bcm_lsda(const uint8_t *u, uint64_t size, uint32_t func)
{
    uint32_t h[7], first, last, lo, hi;
    memcpy(h, u, sizeof(h));
    memcpy(&first, u + h[5] + 8, 4);
    memcpy(&last, u + h[5] + 12 * (h[6] - 1) + 8, 4);
    if (last < first || last > size)
        return 0;
    lo = 0;
    hi = (last - first) / 8;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2, e[2];
        memcpy(e, u + first + 8 * mid, 8);
        if (e[0] == func)
            return e[1];
        if (e[0] < func)
            lo = mid + 1;
        else
            hi = mid;
    }
    return 0;
}

/* The FDEs of the functions of the compact table U (SIZE bytes) that need
 * one (bcm_cu_fde), with their CIEs: into W, and to libunwind into M when
 * W->p is not NULL. */
static int bcm_compact(bcm_t *s, struct bcn_module *m, const uint8_t *u, uint64_t size, bcm_w *w)
{
    uint32_t h[7], p;
    size_t n, j, cie[4], nfde = 0;
    uintptr_t *fdes;
    bcm_cu *cu;

    if (!bcm_cu_read(s, u, size, &cu, &n))
        return 0;
    memcpy(h, u, sizeof(h));
    if (h[4] > 3) {
        free(cu);
        return fail(&s->l, "the compact unwind table (__unwind_info) has %u personalities", h[4]);
    }
    for (j = 0; j + 1 < n; j++)
        if (bcm_cu_fde(cu[j].enc) && cu[j + 1].func > cu[j].func)
            nfde++;
    if (w->p && nfde) {
        if (!(fdes = realloc(m->fdes, (m->nfdes + nfde + 1) * sizeof(*fdes)))) {
            free(cu);
            return fail(&s->l, "no memory");
        }
        m->fdes = fdes;
    }
    /* The CIEs: one with no personality ("zR"), and one for each
     * personality ("zPLR"). The pointers are absolute (DW_EH_PE_absptr). */
    for (p = 0; p <= h[4]; p++) {
        size_t start = w->n;
        uint64_t pers = 0;
        if (p) {
            uint32_t off;
            memcpy(&off, u + h[3] + 4 * (p - 1), 4);
            if (!bcm_in(s, s->hdr + off, 8)) {
                free(cu);
                return fail(&s->l, "a personality of __unwind_info is outside the dylib");
            }
            memcpy(&pers, s->base + s->hdr + off, 8);
        }
        bcm_u32(w, 0); /* the length, below */
        bcm_u32(w, 0); /* the id of a CIE */
        bcm_byte(w, 1);
        bcm_put(w, p ? "zPLR" : "zR", p ? 5 : 3);
        bcm_byte(w, 1);    /* the code alignment */
        bcm_byte(w, 0x78); /* the data alignment: -8 */
        bcm_byte(w, BCM_RA);
        bcm_byte(w, p ? 11 : 1);
        if (p) {
            bcm_byte(w, 0);
            bcm_u64(w, pers);
            bcm_byte(w, 0);
        }
        bcm_byte(w, 0);
        while ((w->n - start) % 8)
            bcm_byte(w, 0); /* DW_CFA_nop */
        if (w->p)
            put32(w->p + start, (uint32_t)(w->n - start - 4));
        cie[p] = start;
    }
    for (j = 0; j + 1 < n; j++) {
        uint32_t e = cu[j].enc;
        size_t start = w->n;
        if (!bcm_cu_fde(e) || cu[j + 1].func <= cu[j].func)
            continue;
        p = (e >> 28) & 3;
        if (p > h[4]) {
            free(cu);
            return fail(&s->l, "a function of __unwind_info has an unknown personality");
        }
        bcm_u32(w, 0);
        bcm_u32(w, (uint32_t)(start + 4 - cie[p]));
        bcm_u64(w, (uint64_t)(uintptr_t)(s->base + s->hdr + cu[j].func));
        bcm_u64(w, cu[j + 1].func - cu[j].func);
        if (p) {
            uint32_t lsda = (e & BCM_UNWIND_HAS_LSDA) ? bcm_lsda(u, size, cu[j].func) : 0;
            bcm_byte(w, 8);
            bcm_u64(w, lsda ? (uint64_t)(uintptr_t)(s->base + s->hdr + lsda) : 0);
        } else {
            bcm_byte(w, 0);
        }
        if (!bcm_cu_cfa(s, w, cu[j].func, e)) {
            free(cu);
            return fail(&s->l, "the compact unwind entry %#x of __unwind_info is broken", e);
        }
        while ((w->n - start) % 8)
            bcm_byte(w, 0);
        if (w->p) {
            put32(w->p + start, (uint32_t)(w->n - start - 4));
            __unw_add_dynamic_fde((uintptr_t)(w->p + start));
            m->fdes[m->nfdes++] = (uintptr_t)(w->p + start);
        }
    }
    free(cu);
    return 1;
}

/* 1 when BYTES is a dylib of macOS for the CPU, on macOS. */
static int bcm_is_macho(const uint8_t *bytes, size_t size)
{
    const bcm_header *h = (const bcm_header *)bytes;
    return (IsXnu() || bcm_any_system) && size >= sizeof(*h) && h->magic == BCM_MH_MAGIC_64 &&
           h->cputype == BCM_CPU_TYPE && h->filetype == BCM_MH_DYLIB;
}

typedef void (*bcm_init_fn)(int, char **, char **, char **, void *);

struct bcn_module *bcn_load_macho(const uint8_t *bytes, size_t size, bcn_lookup_fn lookup,
                                  char *error, size_t errsize)
{
    bcm_t *s = calloc(1, sizeof(bcm_t));
    struct bcn_module *m = calloc(1, sizeof(*m));
    const bcm_header *h = (const bcm_header *)bytes;
    const bcm_dyld_info *di = NULL;
    const bcm_symtab *st = NULL;
    const bcm_linkedit *chained = NULL;
    const bcm_sect *ui = NULL;
    bcm_w eh = { NULL, 0 };
    const uint8_t *lc, *lcend;
    uint64_t page = (uint64_t)sysconf(_SC_PAGESIZE), total, tls_end = 0;
    unsigned i, k;
    void *map;
    int ok = 0;

    if (!s || !m) {
        snprintf(error, errsize, "no memory");
        free(s);
        free(m);
        return NULL;
    }
    bcn_stack_guard_init();
    s->l.lookup = lookup;
    s->l.error = error;
    s->l.errsize = errsize;
    s->bytes = bytes;
    s->size = size;
    error[0] = '\0';
    if (!bcm_is_macho(bytes, size) || h->sizeofcmds > size - sizeof(*h)) {
        fail(&s->l, "not a dylib of macOS for aarch64");
        goto out;
    }

    /* The load commands. */
    lc = bytes + sizeof(*h);
    lcend = lc + h->sizeofcmds;
    s->lo = UINT64_MAX;
    for (i = 0; i < h->ncmds; i++) {
        const bcm_lc *c = (const bcm_lc *)lc;
        if ((size_t)(lcend - lc) < sizeof(*c) || c->cmdsize < sizeof(*c) || c->cmdsize > (size_t)(lcend - lc)) {
            fail(&s->l, "the load commands are broken");
            goto out;
        }
        switch (c->cmd) {
        case BCM_LC_SEGMENT_64: {
            const bcm_seg *g = (const bcm_seg *)lc;
            if (c->cmdsize < sizeof(*g) ||
                (uint64_t)g->nsects * sizeof(bcm_sect) > c->cmdsize - sizeof(*g) ||
                s->nseg >= BCM_MAX_SEGS || g->fileoff > size || g->filesize > size - g->fileoff ||
                g->filesize > g->vmsize) {
                fail(&s->l, "a segment is broken");
                goto out;
            }
            s->seg[s->nseg++] = g;
            if (!g->fileoff && g->filesize)
                s->hdr = g->vmaddr;
            if (strncmp(g->segname, "__LINKEDIT", 16) && g->vmsize) {
                if ((g->vmaddr & ~(page - 1)) < s->lo)
                    s->lo = g->vmaddr & ~(page - 1);
                if (g->vmaddr + g->vmsize > s->hi)
                    s->hi = g->vmaddr + g->vmsize;
            }
            break;
        }
        case BCM_LC_DYLD_INFO:
        case BCM_LC_DYLD_INFO_ONLY:
            if (c->cmdsize < sizeof(bcm_dyld_info)) {
                fail(&s->l, "the dyld info is broken");
                goto out;
            }
            di = (const bcm_dyld_info *)lc;
            break;
        case BCM_LC_SYMTAB:
            if (c->cmdsize < sizeof(bcm_symtab)) {
                fail(&s->l, "the symbol table is broken");
                goto out;
            }
            st = (const bcm_symtab *)lc;
            break;
        case BCM_LC_LOAD_DYLIB:
        case BCM_LC_LOAD_WEAK_DYLIB:
        case BCM_LC_REEXPORT_DYLIB:
        case BCM_LC_LOAD_UPWARD_DYLIB: {
            uint32_t noff;
            const char *name;
            if (c->cmdsize < 24) {
                fail(&s->l, "a dylib command is broken");
                goto out;
            }
            memcpy(&noff, lc + 8, 4);
            if (noff >= c->cmdsize || !memchr(lc + noff, 0, c->cmdsize - noff)) {
                fail(&s->l, "a dylib command is broken");
                goto out;
            }
            name = (const char *)lc + noff;
            if (!bcm_dylib_ok(name)) {
                fail(&s->l, "the dylib needs %.200s, which beam.com does not have", name);
                goto out;
            }
            s->ndylib++;
            break;
        }
        case BCM_LC_DYLD_CHAINED_FIXUPS:
            if (c->cmdsize < sizeof(bcm_linkedit)) {
                fail(&s->l, "the chained fixups are broken");
                goto out;
            }
            chained = (const bcm_linkedit *)lc;
            break;
        }
        lc += c->cmdsize;
    }
    if (s->lo == UINT64_MAX || (!di == !chained) || !st || s->hi - s->lo > ((uint64_t)1 << 32)) {
        fail(&s->l, "the dylib has no segments, no symbol table, or not one kind of fixups");
        goto out;
    }

    /* The mapping: each segment but __LINKEDIT. */
    s->hi = (s->hi + page - 1) & ~(page - 1);
    total = s->hi - s->lo;
    map = mmap(NULL, total, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (map == MAP_FAILED) {
        fail(&s->l, "no memory for %llu bytes: %s", (unsigned long long)total, strerror(errno));
        goto out;
    }
    m->code = map;
    m->code_size = total;
    s->base = (uint8_t *)map - s->lo;
    for (i = 0; i < s->nseg; i++)
        if (strncmp(s->seg[i]->segname, "__LINKEDIT", 16) && s->seg[i]->filesize)
            memcpy(s->base + s->seg[i]->vmaddr, bytes + s->seg[i]->fileoff, s->seg[i]->filesize);

    /* The size of the FDEs of the compact unwind table. */
    if (bcn_unwind && (ui = bcm_section(s, "__TEXT", "__unwind_info")) && ui->size) {
        if (!bcm_in(s, ui->addr, ui->size)) {
            fail(&s->l, "the compact unwind table (__unwind_info) is outside the dylib");
            goto out;
        }
        if (!bcm_compact(s, m, s->base + ui->addr, ui->size, &eh))
            goto out;
    }

    /* The stubs of the imports (aarch64), and the FDEs after them. */
    m->data_size = (size_t)((BCM_STUB_AREA + eh.n + page - 1) & ~(page - 1));
    if (m->data_size) {
        m->data = mmap(NULL, m->data_size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (m->data == MAP_FAILED) {
            m->data = NULL;
            fail(&s->l, "no memory for the stubs and the FDEs: %s", strerror(errno));
            goto out;
        }
    }
#if defined(__aarch64__)
    bcn_so_tp_kind = so_tp_kind();
    s->stubs = m->data;
#endif

    /* The fixups. */
    bcn_so_lookup = lookup;
    if (chained) {
        if ((uint64_t)chained->dataoff + chained->datasize > size) {
            fail(&s->l, "the chained fixups are outside the file");
            goto out;
        }
        if (!bcm_chained(s, bytes + chained->dataoff, chained->datasize))
            goto out;
    } else {
        if ((uint64_t)di->rebase_off + di->rebase_size > size || (uint64_t)di->bind_off + di->bind_size > size ||
            (uint64_t)di->lazy_bind_off + di->lazy_bind_size > size) {
            fail(&s->l, "the dyld info is outside the file");
            goto out;
        }
        if (!bcm_rebase(s, bytes + di->rebase_off, bytes + di->rebase_off + di->rebase_size) ||
            !bcm_bind(s, bytes + di->bind_off, bytes + di->bind_off + di->bind_size, 0) ||
            !bcm_bind(s, bytes + di->lazy_bind_off, bytes + di->lazy_bind_off + di->lazy_bind_size, 1))
            goto out;
    }

    /* The thread-local data: the template is __thread_data and
     * __thread_bss. */
    s->tls_start = UINT64_MAX;
    for (i = 0; i < s->nseg; i++) {
        const bcm_sect *sc = (const bcm_sect *)(s->seg[i] + 1);
        for (k = 0; k < s->seg[i]->nsects; k++) {
            uint32_t t = sc[k].flags & BCM_S_TYPE;
            if (t == BCM_S_THREAD_LOCAL_REGULAR || t == BCM_S_THREAD_LOCAL_ZEROFILL) {
                size_t a = (size_t)1 << (sc[k].align < 12 ? sc[k].align : 12);
                if (sc[k].addr < s->tls_start)
                    s->tls_start = sc[k].addr;
                if (sc[k].addr + sc[k].size > tls_end)
                    tls_end = sc[k].addr + sc[k].size;
                if (a > s->l.tls_align)
                    s->l.tls_align = a;
            }
        }
    }
    if (tls_end > s->tls_start) {
        if (!tls_ready()) {
            fail(&s->l, "thread-local data: %s", bcn_tls_why);
            goto out;
        }
        s->l.tls_size = (size_t)(tls_end - s->tls_start);
        if (s->l.tls_size > BEAM_COM_NIF_TLS_SIZE || s->l.tls_align > BCN_TLS_ALIGN ||
            !(s->l.tls_image = calloc(1, s->l.tls_size))) {
            fail(&s->l, "the thread-local data of the dylib is larger than %d bytes", BEAM_COM_NIF_TLS_SIZE);
            goto out;
        }
        for (i = 0; i < s->nseg; i++) {
            const bcm_sect *sc = (const bcm_sect *)(s->seg[i] + 1);
            for (k = 0; k < s->seg[i]->nsects; k++)
                if ((sc[k].flags & BCM_S_TYPE) == BCM_S_THREAD_LOCAL_REGULAR) {
                    if (sc[k].offset > size || sc[k].size > size - sc[k].offset) {
                        fail(&s->l, "the thread-local data of the dylib is broken");
                        goto out;
                    }
                    memcpy(s->l.tls_image + (sc[k].addr - s->tls_start), bytes + sc[k].offset,
                           (size_t)sc[k].size);
                }
        }
        pthread_mutex_lock(&bcn_tls_lock);
        s->l.tls_off = align_up(bcn_tls_used, s->l.tls_align);
        if (s->l.tls_off + s->l.tls_size <= BEAM_COM_NIF_TLS_SIZE)
            bcn_tls_used = s->l.tls_off + s->l.tls_size;
        pthread_mutex_unlock(&bcn_tls_lock);
        if (s->l.tls_off + s->l.tls_size > BEAM_COM_NIF_TLS_SIZE) {
            fail(&s->l, "the thread-local data of the NIF objects is larger than %d bytes in all",
                 BEAM_COM_NIF_TLS_SIZE);
            goto out;
        }
    }
    /* Each descriptor: bcm_tlv_get, and the offset from the thread pointer. */
    for (i = 0; i < s->nseg; i++) {
        const bcm_sect *sc = (const bcm_sect *)(s->seg[i] + 1);
        for (k = 0; k < s->seg[i]->nsects; k++) {
            uint64_t j;
            if ((sc[k].flags & BCM_S_TYPE) != BCM_S_THREAD_LOCAL_VARIABLES)
                continue;
            if (!bcm_in(s, sc[k].addr, sc[k].size) || sc[k].size % 24 || !s->l.tls_size) {
                fail(&s->l, "the thread-local variables of the dylib are broken");
                goto out;
            }
            for (j = 0; j < sc[k].size; j += 24) {
                uint8_t *d = s->base + sc[k].addr + j;
                uint64_t off;
                memcpy(&off, d + 16, 8);
                if (off >= s->l.tls_size) {
                    fail(&s->l, "a thread-local variable of the dylib is outside its data");
                    goto out;
                }
                put64(d, (uint64_t)(uintptr_t)bcm_tlv_get);
                put64(d + 16, (uint64_t)(bcn_tls_tpoff + (intptr_t)s->l.tls_off) + off);
            }
        }
    }

    /* The globals, for bcn_symbol(): the external symbols of a section. */
    {
        const bcm_nlist *nl;
        const char *str;
        size_t n = 0, chars = 0, j;
        char *p;
        if ((uint64_t)st->symoff + (uint64_t)st->nsyms * sizeof(bcm_nlist) > size ||
            (uint64_t)st->stroff + st->strsize > size) {
            fail(&s->l, "the symbol table is outside the file");
            goto out;
        }
        nl = (const bcm_nlist *)(bytes + st->symoff);
        str = (const char *)bytes + st->stroff;
        for (j = 0; j < st->nsyms; j++)
            if ((nl[j].n_type & 0xee) == 0x0e && (nl[j].n_type & 1) && nl[j].n_strx < st->strsize &&
                memchr(str + nl[j].n_strx, 0, st->strsize - nl[j].n_strx)) {
                n++;
                chars += strlen(str + nl[j].n_strx) + 1;
            }
        m->globals = calloc(n ? n : 1, sizeof(*m->globals));
        m->names = malloc(chars ? chars : 1);
        if (!m->globals || !m->names) {
            fail(&s->l, "no memory");
            goto out;
        }
        p = m->names;
        for (j = 0; j < st->nsyms; j++) {
            const char *name;
            size_t len;
            if (!((nl[j].n_type & 0xee) == 0x0e && (nl[j].n_type & 1) && nl[j].n_strx < st->strsize &&
                  memchr(str + nl[j].n_strx, 0, st->strsize - nl[j].n_strx)))
                continue;
            name = str + nl[j].n_strx;
            len = strlen(name) + 1;
            memcpy(p, name, len);
            /* The C name: without the "_" of macOS. */
            m->globals[m->nglobals].name = p[0] == '_' ? p + 1 : p;
            m->globals[m->nglobals].addr = (uintptr_t)(s->base + nl[j].n_value);
            m->nglobals++;
            p += len;
        }
        qsort(m->globals, m->nglobals, sizeof(*m->globals), cmp_global);
    }

    /* The FDEs of the compact unwind table (the personalities are bound). */
    if (eh.n) {
        eh.p = m->data + BCM_STUB_AREA;
        eh.n = 0;
        if (!bcm_compact(s, m, s->base + ui->addr, ui->size, &eh))
            goto out;
    }

    /* The protection of each segment, and the stubs. */
    __builtin___clear_cache((char *)map, (char *)map + total);
    for (i = 0; i < s->nseg; i++) {
        const bcm_seg *g = s->seg[i];
        uint64_t a, b;
        int prot = 0;
        if (!strncmp(g->segname, "__LINKEDIT", 16) || !g->vmsize)
            continue;
        if (g->initprot & BCM_VM_PROT_READ)
            prot |= PROT_READ;
        if (g->initprot & BCM_VM_PROT_WRITE)
            prot |= PROT_WRITE;
        if (g->initprot & BCM_VM_PROT_EXECUTE)
            prot |= PROT_EXEC;
        a = g->vmaddr & ~(page - 1);
        b = (g->vmaddr + g->vmsize + page - 1) & ~(page - 1);
        if (mprotect(s->base + a, (size_t)(b - a), prot)) {
            fail(&s->l, "the segment %.16s cannot get its protection: %s", g->segname, strerror(errno));
            goto out;
        }
    }
    if (m->data) {
        __builtin___clear_cache((char *)m->data, (char *)m->data + m->data_size);
        if (mprotect(m->data, m->data_size, PROT_READ | PROT_EXEC)) {
            fail(&s->l, "the stubs cannot be executable: %s", strerror(errno));
            goto out;
        }
    }

    /* The DWARF unwind table (__eh_frame). */
    for (i = 0; i < s->nseg && bcn_unwind; i++) {
        const bcm_sect *sc = (const bcm_sect *)(s->seg[i] + 1);
        for (k = 0; k < s->seg[i]->nsects; k++) {
            const uint8_t *ef;
            size_t n, j;
            uintptr_t *fdes;
            if (strncmp(sc[k].sectname, "__eh_frame", 16) || !sc[k].size)
                continue;
            if (!bcm_in(s, sc[k].addr, sc[k].size)) {
                fail(&s->l, "the unwind table (__eh_frame) is outside the dylib");
                goto out;
            }
            ef = s->base + sc[k].addr;
            if (!eh_frame_walk(ef, (size_t)sc[k].size, NULL, &n)) {
                fail(&s->l, "the unwind table (__eh_frame) is broken");
                goto out;
            }
            if (!(fdes = realloc(m->fdes, (m->nfdes + n + 1) * sizeof(*fdes)))) {
                fail(&s->l, "no memory");
                goto out;
            }
            m->fdes = fdes;
            eh_frame_walk(ef, (size_t)sc[k].size, fdes + m->nfdes, &n);
            for (j = 0; j < n; j++) {
                fdes[m->nfdes] += (uintptr_t)ef;
                __unw_add_dynamic_fde(fdes[m->nfdes]);
                m->nfdes++;
            }
        }
    }

    if (s->l.tls_size && !tls_install(&s->l))
        goto out;

#if defined(__aarch64__)
    /* The copy of x28 of this thread (C73): the stubs read it. */
    if (IsXnu())
        __set_tls_copy(tls_pointer(__get_tls()));
#endif

    /* The initializers. */
    if (bcn_constructors) {
        static char *argv[] = { NULL }, *apple[] = { NULL };
        for (i = 0; i < s->nseg; i++) {
            const bcm_sect *sc = (const bcm_sect *)(s->seg[i] + 1);
            for (k = 0; k < s->seg[i]->nsects; k++) {
                uint32_t t = sc[k].flags & BCM_S_TYPE;
                uint64_t j;
                if (t != BCM_S_MOD_INIT_FUNC_POINTERS && t != BCM_S_INIT_FUNC_OFFSETS)
                    continue;
                if (!bcm_in(s, sc[k].addr, sc[k].size)) {
                    fail(&s->l, "the initializers are outside the dylib");
                    goto out;
                }
                for (j = 0; j < sc[k].size; j += t == BCM_S_MOD_INIT_FUNC_POINTERS ? 8 : 4) {
                    uintptr_t f;
                    if (t == BCM_S_MOD_INIT_FUNC_POINTERS) {
                        uint64_t v;
                        memcpy(&v, s->base + sc[k].addr + j, 8);
                        f = (uintptr_t)v;
                    } else {
                        uint32_t v;
                        memcpy(&v, s->base + sc[k].addr + j, 4);
                        f = (uintptr_t)(s->base + v);
                    }
                    if (f < (uintptr_t)map || f >= (uintptr_t)map + total) {
                        fail(&s->l, "an initializer is outside the dylib");
                        goto out;
                    }
                    ((bcm_init_fn)f)(0, argv, environ, apple, NULL);
                }
            }
        }
    }
    if (s->l.tls_size)
        tls_write_threads(&s->l, 1);
    ok = 1;
out:
    free(s->l.tls_image);
    free(s->l.seen);
    free(s);
    if (!ok) {
        free_module(m);
        return NULL;
    }
    return m;
}

#else /* not aarch64 or x86_64 */

static int bcm_is_macho(const uint8_t *bytes, size_t size)
{
    (void)bytes, (void)size;
    return 0;
}

struct bcn_module *bcn_load_macho(const uint8_t *bytes, size_t size, bcn_lookup_fn lookup,
                                  char *error, size_t errsize)
{
    (void)bytes, (void)size, (void)lookup;
    snprintf(error, errsize, "a dylib of macOS loads only on aarch64 and x86_64");
    return NULL;
}

#endif

/*
 * The dylibs that dyld loads (docs/NIFS.md, "Precompiled NIF libraries of
 * macOS"). On Apple silicon, a dylib that names a framework of macOS,
 * libc++, or a library of its package (@rpath) does not load with the
 * loader above. dyld, the dynamic linker of macOS, loads it through the
 * APE loader (__syslib->__dlopen), as for the usual Erlang on a Mac: the
 * dylib then uses the libraries of macOS. cosmo_dlopen() is not for this:
 * it changes a name that ends with ".so" to ".dylib".
 *
 * The dylib finds the enif_* functions in the process. The helper dylib
 * nif/macos/libbeam_com_enif.dylib of the zip (c_src/cosmo/
 * beam_com_enif_dylib.c) exports them as jumps through its table, and
 * bcm_dyld_init() fills the table with the stubs of the program, as the
 * loader above binds an import. dyld loads only a file of the disk, so
 * the helper goes to the folder nif of the cache of beam.com first
 * (bcm_dyld_dir()). A thread of the
 * dylib gets a thread pointer at its first call of the program
 * (bcn_so_adopt of beam_com_nif_so.c).
 */
#if defined(__aarch64__)

#define BCM_RTLD_NOW 2
#define BCM_RTLD_LOCAL 4
#define BCM_RTLD_GLOBAL 8

/* 1 when dyld loads the dylib BYTES: on Apple silicon, when it names a
 * library other than libSystem and libiconv. BEAM_COM_NIF_DYLD=1: each
 * dylib; BEAM_COM_NIF_DYLD=0: none. */
static int bcm_dyld_wanted(const uint8_t *bytes, size_t size)
{
    const char *e = getenv("BEAM_COM_NIF_DYLD");
    const bcm_header *h = (const bcm_header *)bytes;
    size_t off, end;
    uint32_t i;

    if (!IsXnuSilicon() || (e && !strcmp(e, "0")))
        return 0;
    if (e && !strcmp(e, "1"))
        return 1;
    if (size < sizeof(*h) || h->sizeofcmds > size - sizeof(*h))
        return 0;
    off = sizeof(*h);
    end = off + h->sizeofcmds;
    for (i = 0; i < h->ncmds; i++) {
        uint32_t cmd, cmdsize, name;
        if (end - off < 8)
            return 0;
        memcpy(&cmd, bytes + off, 4);
        memcpy(&cmdsize, bytes + off + 4, 4);
        if (cmdsize < 8 || cmdsize > end - off)
            return 0;
        /* LC_LOAD_DYLIB, LC_LOAD_WEAK_DYLIB, LC_REEXPORT_DYLIB,
         * LC_LAZY_LOAD_DYLIB and LC_LOAD_UPWARD_DYLIB. */
        if ((cmd == 0xc || cmd == 0x80000018 || cmd == 0x8000001f || cmd == 0x20 ||
             cmd == 0x80000023) &&
            cmdsize >= 24) {
            memcpy(&name, bytes + off + 8, 4);
            if (name >= cmdsize || !memchr(bytes + off + name, 0, cmdsize - name))
                return 0;
            if (!bcm_dylib_ok((const char *)bytes + off + name))
                return 1;
        }
        off += cmdsize;
    }
    return 0;
}

/* 1 when dyld loads a dylib that the loader above refused: on Apple
 * silicon, unless BEAM_COM_NIF_DYLD=0. For example, the builds of Rust
 * for aarch64-apple-darwin need names of libSystem that the table does
 * not have: NDR_record, _NSGetArgc, _DefaultRuneLocale, __sincos_stret. */
static int bcm_dyld_fallback(void)
{
    const char *e = getenv("BEAM_COM_NIF_DYLD");
    return IsXnuSilicon() && !(e && !strcmp(e, "0"));
}

/* The helper dylib, and the FILE of the streams of libSystem. */
static void *bcm_dyld_lib;
static void *bcm_sys_stdout, *bcm_sys_stderr;

/* enif_fprintf() and enif_vfprintf() of a dylib of dyld: its stream is a
 * FILE of libSystem. stdout and stderr become the streams of the program.
 * Another stream gives EBADF. */
BCM_HIDDEN int bcm_dyld_enif_vfprintf(FILE *o, const char *f, void *p);
int bcm_dyld_enif_vfprintf(FILE *o, const char *f, void *p)
{
    if (o && (void *)o == bcm_sys_stderr) {
        o = stderr;
    } else if (o && (void *)o == bcm_sys_stdout) {
        o = stdout;
    } else {
        errno = EBADF;
        return -1;
    }
    return bcm_enif_vfprintf(o, f, p);
}
void bcm_e_dyld_enif_fprintf(void);
__asm__(".text\n"
        ".balign 16\n"
        BCM_VA_ENTRY("bcm_e_dyld_enif_fprintf", "mov x2, sp", "bcm_dyld_enif_vfprintf"));

/* The folder nif of the cache of beam.com (beam_com:cache_dir/0), with the
 * mode 700. */
static int bcm_dyld_dir(char *dir, size_t size)
{
    const char *c = getenv("BEAM_COM_CACHE"), *x = getenv("XDG_CACHE_HOME");
    const char *home = getenv("HOME");
    char *p;
    int n;
    if (c && *c)
        n = snprintf(dir, size, "%s/nif", c);
    else if (x && *x)
        n = snprintf(dir, size, "%s/beam.com/nif", x);
    else if (home && *home)
        n = snprintf(dir, size, "%s/.cache/beam.com/nif", home);
    else
        return 0;
    if (n < 0 || (size_t)n >= size)
        return 0;
    for (p = dir + 1; *p; p++)
        if (*p == '/') {
            *p = '\0';
            if (mkdir(dir, 0700) && errno != EEXIST) {
                *p = '/';
                return 0;
            }
            *p = '/';
        }
    return !mkdir(dir, 0700) || errno == EEXIST;
}

/* PATH with the N bytes BYTES: a file with the same bytes stays, else a
 * new file goes into its place. */
static int bcm_dyld_write(const char *path, const uint8_t *bytes, size_t n)
{
    char tmp[4200];
    uint8_t *old = NULL;
    size_t m = 0, done = 0;
    int fd, same;
    if (so_read(path, &old, &m)) {
        same = m == n && !memcmp(old, bytes, n);
        free(old);
        if (same)
            return 1;
    }
    if (snprintf(tmp, sizeof(tmp), "%s.%d.tmp", path, (int)getpid()) >= (int)sizeof(tmp))
        return 0;
    if ((fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0700)) < 0)
        return 0;
    while (done < n) {
        ssize_t w = write(fd, bytes + done, n - done);
        if (w <= 0)
            break;
        done += (size_t)w;
    }
    if (close(fd) || done != n || rename(tmp, path)) {
        unlink(tmp);
        return 0;
    }
    return 1;
}

/* The helper dylib, loaded one time, with its table filled. */
static int bcm_dyld_init(char *error, size_t size)
{
    char src[1100], dir[1024], path[1200];
    uint8_t *bytes = NULL;
    size_t n = 0, k;
    uint64_t hash = 0xcbf29ce484222325ull;
    void **table, **out, *h;
    const char *names;
    const int *count;
    int i, ok;

    if (bcm_dyld_lib)
        return 1;
    if (!__syslib || __syslib->__version < 6 || !bcn_so_adopt_init()) {
        snprintf(error, size, "the APE loader of macOS has no dlopen()");
        return 0;
    }
    snprintf(src, sizeof(src), "%s/macos/libbeam_com_enif.dylib", bcn_so_bundle);
    if (!so_read(src, &bytes, &n)) {
        snprintf(error, size, "%.300s: %s", src, strerror(errno));
        return 0;
    }
    for (k = 0; k < n; k++)
        hash = (hash ^ bytes[k]) * 0x100000001b3ull;
    ok = bcm_dyld_dir(dir, sizeof(dir)) &&
         snprintf(path, sizeof(path), "%s/libbeam_com_enif-%016llx.dylib", dir,
                  (unsigned long long)hash) < (int)sizeof(path) &&
         bcm_dyld_write(path, bytes, n);
    free(bytes);
    if (!ok) {
        snprintf(error, size, "the folder nif of the cache of beam.com cannot have the helper dylib");
        return 0;
    }
    if (!(h = __syslib->__dlopen(path, BCM_RTLD_NOW | BCM_RTLD_GLOBAL))) {
        snprintf(error, size, "%.400s", __syslib->__dlerror());
        return 0;
    }
    table = __syslib->__dlsym(h, "bcn_enif_table");
    names = __syslib->__dlsym(h, "bcn_enif_names");
    count = __syslib->__dlsym(h, "bcn_enif_count");
    if (!table || !names || !count || *count < 0 || *count > 512) {
        snprintf(error, size, "%.300s: not the helper dylib of beam.com", path);
        return 0;
    }
    if ((out = __syslib->__dlsym((void *)-2, "__stdoutp")))
        bcm_sys_stdout = *out;
    if ((out = __syslib->__dlsym((void *)-2, "__stderrp")))
        bcm_sys_stderr = *out;
    bcn_so_tp_kind = so_tp_kind();
    if (!bcn_so_lookup)
        bcn_so_lookup = beam_com_nif_lookup;
    for (i = 0; i < *count; i++, names += strlen(names) + 1) {
        void *a = NULL;
        if (!strcmp(names, "enif_fprintf"))
            a = (void *)bcm_e_dyld_enif_fprintf;
        else if (!strcmp(names, "enif_vfprintf"))
            a = (void *)bcm_dyld_enif_vfprintf;
        for (k = 0; !a && k < sizeof(bcm_shims) / sizeof(bcm_shims[0]); k++)
            if (!strcmp(names, bcm_shims[k].name))
                a = bcm_shims[k].addr;
        if (!a)
            a = beam_com_nif_lookup(names);
        table[i] = a ? so_dlstub(a, names) : NULL;
        if (a && !table[i]) {
            snprintf(error, size, "no memory");
            return 0;
        }
    }
    bcm_dyld_lib = h;
    return 1;
}

/* The function nif_init of the dylib FILE (PATH: the path of load_nif/2,
 * for the name NAME_nif_init), which dyld loads, or NULL with the error. */
static void *bcm_dyld_open(const char *file, const char *path, char *error, size_t size)
{
    const char *base;
    char init[300];
    void *h, *fn;
    if (!bcm_dyld_init(error, size))
        return NULL;
    if (!(h = __syslib->__dlopen(file, BCM_RTLD_NOW | BCM_RTLD_LOCAL))) {
        snprintf(error, size, "%.400s", __syslib->__dlerror());
        return NULL;
    }
    if ((fn = __syslib->__dlsym(h, "nif_init")))
        return fn;
    base = strrchr(path, '/');
    base = base ? base + 1 : path;
    snprintf(init, sizeof(init), "%.200s_nif_init", base);
    if ((fn = __syslib->__dlsym(h, init)))
        return fn;
    snprintf(error, size, "no function nif_init or %.200s", init);
    return NULL;
}

#else /* not aarch64 */

static int bcm_dyld_wanted(const uint8_t *bytes, size_t size)
{
    (void)bytes, (void)size;
    return 0;
}

static int bcm_dyld_fallback(void)
{
    return 0;
}

static void *bcm_dyld_open(const char *file, const char *path, char *error, size_t size)
{
    (void)file, (void)path;
    snprintf(error, size, "dyld loads a dylib only on Apple silicon");
    return NULL;
}

#endif
