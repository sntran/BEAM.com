/*
 * The memory of a NIF library is good memory (C99 of docs/UPSTREAM.md).
 *
 * Since Cosmopolitan 5.1.0, read(), write(), open(), the functions of
 * sockets and many others first ask __kisdangerous() if an address exists. It
 * knows only the memory that mmap() of the libc made. For each other
 * memory, these functions give EFAULT and do not call the system. But a
 * NIF library has memory of its own:
 *
 *   - On Windows, the loader gets it with VirtualAlloc()
 *     (beam_com_nif_glibc.c).
 *   - On macOS, a library that dyld loads has the malloc() of macOS.
 *   - On Linux, a library can call mmap() of the kernel itself.
 *
 * So explorer could not read the root certificates on Windows, and Erlang
 * could not write a binary of such a library to a file or a socket.
 *
 * The emulator is linked with -Wl,--wrap=__kisdangerous (MEM_WRAPS of
 * scripts/steps.sh). For an address that the libc does not know, the wrap
 * asks the system. OpenBSD has no such question, and no such memory: there,
 * the loader makes all memory of a library with the libc.
 */
#include <cosmo.h>
#include <errno.h>
#include <libc/nt/enum/memflags.h>
#include <libc/nt/enum/pageflags.h>
#include <libc/nt/memory.h>
#include <libc/nt/struct/memorybasicinformation.h>
#include <stdint.h>
#include <unistd.h>

int __real___kisdangerous(const void *addr);
int __wrap___kisdangerous(const void *addr);

/* The functions of the system with no trace: the trace itself calls
 * __kisdangerous(). */
int __sys_sigprocmask(int how, const uint64_t *set, uint64_t *old, uint64_t size);
__msabi extern typeof(VirtualQuery) *const __imp_VirtualQuery;

int __wrap___kisdangerous(const void *addr)
{
    int e, bad;

    if (!__real___kisdangerous(addr))
        return 0;
    if (IsWindows()) {
        struct NtMemoryBasicInformation m;
        return !__imp_VirtualQuery(addr, &m, sizeof(m)) || m.State != kNtMemCommit ||
               (m.Protect & (kNtPageNoaccess | kNtPageGuard));
    }
    if (IsOpenbsd())
        return 1;
    /* A change of the signal mask that does not exist (-1): the kernel
     * first reads the set, so it gives EFAULT when nobody can read the
     * page, and else EINVAL. The set is at the start of the page. */
    e = errno;
    __sys_sigprocmask(-1, (uint64_t *)((uintptr_t)addr & -(uintptr_t)getpagesize()), NULL, 8);
    bad = errno != EINVAL;
    errno = e;
    return bad;
}
