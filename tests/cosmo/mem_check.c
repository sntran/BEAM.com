/*
 * The functions of the libc take memory that the libc did not map (C99 of
 * docs/UPSTREAM.md).
 *
 * The check gets memory from the system itself, as a NIF library does. It
 * moves data through a pipe, a file and a socket with this memory, also
 * for the name of the file (in the current directory). Then it releases
 * the memory: now send() must give EFAULT. Each call gives
 * EFAULT with the official cosmocc 5.1.0. A page of the libc with PROT_NONE
 * must stay dangerous.
 *
 * On OpenBSD, the check does nothing: the libc cannot ask the kernel there.
 *
 * The last line is "mem_check: ok".
 */
#include <cosmo.h>
#include <errno.h>
#include <fcntl.h>
#include <libc/nt/enum/memflags.h>
#include <libc/nt/enum/pageflags.h>
#include <libc/nt/memory.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/uio.h>
#include <unistd.h>

#define SIZE 65536
#define TEXT "memory of a library"
#define N ((ssize_t)sizeof(TEXT))

void *__sys_mmap(void *addr, uint64_t size, uint32_t prot, uint32_t flags, int64_t fd, int64_t off,
                 int64_t off2);
int sys_munmap(void *addr, size_t size);
int __kisdangerous(const void *addr);

static int failed;

static void check(const char *what, int ok)
{
    if (!ok) {
        printf("mem_check: %s: %s\n", what, strerror(errno));
        failed = 1;
    }
}

/* Memory from the system itself. MAP_PRIVATE | MAP_ANONYMOUS of Linux, and
 * of macOS and the BSDs. */
static char *get(void)
{
    void *p;
    if (IsWindows())
        return VirtualAlloc(0, SIZE, kNtMemReserve | kNtMemCommit, kNtPageReadwrite);
    p = __sys_mmap(0, SIZE, PROT_READ | PROT_WRITE, IsLinux() ? 0x22 : 0x1002, -1, 0, 0);
    return p == MAP_FAILED ? NULL : p;
}

int main(void)
{
    char *m = NULL, *path;
    int p[2], fd;
    struct iovec v[2];

    if (IsOpenbsd()) {
        printf("mem_check: ok\n");
        return 0;
    }
    if (!(m = get())) {
        printf("mem_check: no memory\n");
        return 1;
    }
    check("pipe", !pipe(p));
    strcpy(m, TEXT);
    check("write", write(p[1], m, N) == N);
    v[0].iov_base = m;
    v[0].iov_len = 7;
    v[1].iov_base = m + 7;
    v[1].iov_len = N - 7;
    check("writev", writev(p[1], v, 2) == N);
    memset(m, 0, N);
    check("read", read(p[0], m, N) == N && !strcmp(m, TEXT));
    memset(m, 0, N);
    check("readv", readv(p[0], v, 2) == N && !strcmp(m, TEXT));
    close(p[0]);
    close(p[1]);

    path = m + 4096;
    snprintf(path, 100, "mem_check.%d", getpid());
    check("open", (fd = open(path, O_RDWR | O_CREAT | O_EXCL, 0600)) != -1);
    check("pwrite", pwrite(fd, m, N, 0) == N);
    memset(m, 0, N);
    check("pread", pread(fd, m, N, 0) == N && !strcmp(m, TEXT));
    close(fd);
    check("unlink", !unlink(path));

    check("socketpair", !socketpair(AF_UNIX, SOCK_STREAM, 0, p));
    check("send", send(p[0], m, N, 0) == N);
    memset(m, 0, N);
    check("recv", recv(p[1], m, N, 0) == N && !strcmp(m, TEXT));

    if (IsWindows())
        VirtualFree(m, 0, kNtMemRelease);
    else
        sys_munmap(m, SIZE);
    errno = 0;
    check("EFAULT", send(p[0], m, N, 0) == -1 && errno == EFAULT);
    errno = 0;
    check("EFAULT of NULL", write(p[0], NULL, N) == -1 && errno == EFAULT);

    m = mmap(NULL, SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    check("mmap", m != MAP_FAILED && !__kisdangerous(m));
    check("PROT_NONE", !mprotect(m, SIZE, PROT_NONE) && __kisdangerous(m));
    check("PROT_READ", !mprotect(m, SIZE, PROT_READ) && !__kisdangerous(m));
    if (failed)
        return 1;
    printf("mem_check: ok\n");
    return 0;
}
