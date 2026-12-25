/*
 * BEAM.com: the network functions of a NIF library of Linux on another
 * system. beam_com_nif_glibc.c includes this file.
 *
 * Linux, the BSD systems, macOS and Windows have the same functions, with
 * other numbers: the family AF_INET6, the level SOL_SOCKET, the options,
 * the flags of messages, and the error numbers. Cosmopolitan has the
 * numbers of the running system in variables, and the structures of Linux
 * on each system. The functions here change the numbers of Linux of the
 * library to the numbers of the system, and back. On Linux, a library gets
 * the functions of Cosmopolitan. BEAM_COM_NIF_NET=shim gives it these
 * functions also there, for the tests.
 *
 * An option that the system does not have gives ENOPROTOOPT, and a family
 * that it does not have gives EAFNOSUPPORT, as the kernel of Linux does.
 */
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>

/* The family of Linux. */
#define BCN_AF_INET6 10
#define BCN_SOL_SOCKET 1

/* Whether the library gets the functions of this file. */
static int bcn_net_on(void)
{
    static int on = -1;
    if (on < 0) {
        const char *e = getenv("BEAM_COM_NIF_NET");
        on = !IsLinux() || (e && !strcmp(e, "shim"));
    }
    return on;
}

/* AF_UNSPEC 0, AF_UNIX 1 and AF_INET 2 are the same on each system. */
static int bcn_net_family(int f, int *out)
{
    if (f == BCN_AF_INET6)
        f = AF_INET6;
    else if (f < 0 || f > 2)
        return 0;
    *out = f;
    return 1;
}

static int bcn_net_family_linux(int f)
{
    return f == AF_INET6 ? BCN_AF_INET6 : f;
}

/* An address of the library, with the family of the system, in SS: its
 * address, or A when it needs no change. NULL and errno for an error. */
static const struct sockaddr *bcn_net_addr(const struct sockaddr *a, socklen_t n,
                                           struct sockaddr_storage *ss)
{
    uint16_t f;
    int h;
    if (!a || n < sizeof(f) || n > sizeof(*ss))
        return a;
    memcpy(&f, a, sizeof(f));
    if (!bcn_net_family(f, &h)) {
        errno = EAFNOSUPPORT;
        return NULL;
    }
    if (h == f)
        return a;
    memcpy(ss, a, n);
    f = (uint16_t)h;
    memcpy(ss, &f, sizeof(f));
    return (const struct sockaddr *)ss;
}

/* An address of the system for the library. ROOM is the size that the
 * library gave. */
static void bcn_net_addr_linux(void *a, socklen_t room)
{
    uint16_t f;
    if (!a || room < sizeof(f))
        return;
    memcpy(&f, a, sizeof(f));
    f = (uint16_t)bcn_net_family_linux(f);
    memcpy(a, &f, sizeof(f));
}

/* SOCK_NONBLOCK 0x800 and SOCK_CLOEXEC 0x80000. The types 1 to 5 are the
 * same on each system. */
static int bcn_net_socket(int family, int type, int protocol)
{
    int f, t = type & 0xf;
    if (!bcn_net_family(family, &f)) {
        errno = EAFNOSUPPORT;
        return -1;
    }
    if (type & ~(0xf | 0x800 | 0x80000)) {
        errno = EINVAL;
        return -1;
    }
    if (type & 0x800)
        t |= SOCK_NONBLOCK;
    if (type & 0x80000)
        t |= SOCK_CLOEXEC;
    return socket(f, t, protocol);
}

static int bcn_net_bind(int fd, const struct sockaddr *a, socklen_t n)
{
    struct sockaddr_storage ss;
    const struct sockaddr *h = bcn_net_addr(a, n, &ss);
    return a && !h ? -1 : bind(fd, h, n);
}

static int bcn_net_connect(int fd, const struct sockaddr *a, socklen_t n)
{
    struct sockaddr_storage ss;
    const struct sockaddr *h = bcn_net_addr(a, n, &ss);
    return a && !h ? -1 : connect(fd, h, n);
}

static int bcn_net_accept(int fd, struct sockaddr *a, socklen_t *n)
{
    socklen_t room = a && n ? *n : 0;
    int r = accept(fd, a, n);
    if (r >= 0)
        bcn_net_addr_linux(a, room);
    return r;
}

static int bcn_net_accept4(int fd, struct sockaddr *a, socklen_t *n, int flags)
{
    socklen_t room = a && n ? *n : 0;
    int r, t = 0;
    if (flags & ~(0x800 | 0x80000)) {
        errno = EINVAL;
        return -1;
    }
    if (flags & 0x800)
        t |= SOCK_NONBLOCK;
    if (flags & 0x80000)
        t |= SOCK_CLOEXEC;
    r = accept4(fd, a, n, t);
    if (r >= 0)
        bcn_net_addr_linux(a, room);
    return r;
}

static int bcn_net_getsockname(int fd, struct sockaddr *a, socklen_t *n)
{
    socklen_t room = a && n ? *n : 0;
    int r = getsockname(fd, a, n);
    if (!r)
        bcn_net_addr_linux(a, room);
    return r;
}

static int bcn_net_getpeername(int fd, struct sockaddr *a, socklen_t *n)
{
    socklen_t room = a && n ? *n : 0;
    int r = getpeername(fd, a, n);
    if (!r)
        bcn_net_addr_linux(a, room);
    return r;
}

/* The flags of a message: MSG_OOB 1, MSG_PEEK 2, MSG_DONTROUTE 4,
 * MSG_DONTWAIT 0x40, MSG_WAITALL 0x100 and MSG_NOSIGNAL 0x4000. */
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

/* On Windows, a socketpair() of Cosmopolitan is a pipe, and send() takes
 * no flag for it: write(), when MSG_NOSIGNAL is the only flag. */
static ssize_t bcn_glibc_send(int fd, const void *b, size_t n, int f)
{
    ssize_t r = send(fd, b, n, bcn_glibc_msg(f));
    if (r < 0 && IsWindows() && errno == EINVAL && f == 0x4000)
        r = write(fd, b, n);
    return r;
}

static int bcn_net_cut(void);
static int bcn_net_no_peer(int fd);

static ssize_t bcn_glibc_recv(int fd, void *b, size_t n, int f)
{
    ssize_t r = recv(fd, b, n, bcn_glibc_msg(f));
    return r < 0 && bcn_net_cut() ? (ssize_t)n : r;
}

static ssize_t bcn_glibc_sendto(int fd, const void *b, size_t n, int f, const struct sockaddr *a,
                                socklen_t al)
{
    struct sockaddr_storage ss;
    const struct sockaddr *h = a;
    if (bcn_net_on() && a && !(h = bcn_net_addr(a, al, &ss)))
        return -1;
    return sendto(fd, b, n, bcn_glibc_msg(f), h, al);
}

static ssize_t bcn_glibc_recvfrom(int fd, void *b, size_t n, int f, struct sockaddr *a,
                                  socklen_t *al)
{
    socklen_t room = a && al ? *al : 0;
    ssize_t r;
    int tries = 0;
    do {
        r = recvfrom(fd, b, n, bcn_glibc_msg(f), a, al);
    } while (r < 0 && ++tries < 64 && bcn_net_no_peer(fd));
    if (r < 0 && bcn_net_cut())
        r = (ssize_t)n;
    if (r >= 0 && bcn_net_on())
        bcn_net_addr_linux(a, room);
    return r;
}

/* The control data of a message: on Linux, only SCM_RIGHTS (1) of
 * SOL_SOCKET goes to the other side. Other data (for example the marks of
 * the congestion control of QUIC) is a hint, and the message goes without
 * it. Another system has another form of the control data, and the
 * functions here do not support it. */
static ssize_t bcn_net_sendmsg(int fd, const struct msghdr *m, int f)
{
    struct sockaddr_storage ss;
    struct msghdr h = *m;
    struct cmsghdr *c = NULL;
    ssize_t r;
    if (h.msg_name && !(h.msg_name = (void *)bcn_net_addr(m->msg_name, m->msg_namelen, &ss)))
        return -1;
    if (m->msg_control && m->msg_controllen >= sizeof(*c)) {
        c = m->msg_control;
        if (IsLinux() && c->cmsg_level == BCN_SOL_SOCKET && c->cmsg_type == 1 &&
            (c = malloc(m->msg_controllen))) {
            memcpy(c, m->msg_control, m->msg_controllen);
            c->cmsg_level = SOL_SOCKET;
            h.msg_control = c;
        } else {
            c = NULL;
        }
    }
    if (!c) {
        h.msg_control = NULL;
        h.msg_controllen = 0;
    }
    r = sendmsg(fd, &h, bcn_glibc_msg(f));
    if (c) {
        int e = errno;
        free(c);
        errno = e;
    }
    return r;
}

#if defined(__x86_64__)
ssize_t sys_recvmsg(int, struct msghdr *, int);
#endif

/* recvmsg() of the BSD systems and macOS. recvmsg() of Cosmopolitan there
 * reads the address of the caller before the call, and does not give the
 * flags. struct msghdr of these systems has the length of the control data
 * in 32 bits, and the flags in the 32 bits after it. An address starts
 * with its length and the family, each of one byte. */
static ssize_t bcn_net_recvmsg_bsd(int fd, struct msghdr *m, int f)
{
#if defined(__x86_64__)
    struct msghdr h = *m;
    unsigned char name[128];
    ssize_t r;
    h.msg_name = m->msg_name ? name : NULL;
    h.msg_namelen = m->msg_name ? sizeof(name) : 0;
    h.msg_control = NULL;
    h.msg_controllen = 0;
    h.msg_flags = 0;
    if ((r = sys_recvmsg(fd, &h, f)) < 0)
        return r;
    m->msg_flags = (uint32_t)(h.msg_controllen >> 32);
    m->msg_controllen = 0;
    if (m->msg_name) {
        socklen_t n = h.msg_namelen < sizeof(name) ? h.msg_namelen : sizeof(name);
        uint16_t family = n >= 2 ? name[1] : 0;
        memcpy(name, &family, 2);
        memcpy(m->msg_name, name, n < m->msg_namelen ? n : m->msg_namelen);
        m->msg_namelen = n;
    }
    return r;
#else
    return recvmsg(fd, m, f);
#endif
}

/* On Windows, a message that is longer than the buffer is an error, and
 * the buffer has its first part. On Linux, the result is the size of the
 * buffer. */
static int bcn_net_cut(void)
{
    return IsWindows() && errno == EMSGSIZE;
}

/* On Windows, an unreachable peer of an earlier sendto() of UDP is an error
 * of the next receive (ECONNRESET). Linux does not tell it for a socket
 * with no connect(). */
static int bcn_net_no_peer(int fd)
{
    int type = 0, e = errno;
    socklen_t n = sizeof(type);
    struct sockaddr_storage ss;
    if (!IsWindows() || e != ECONNRESET)
        return 0;
    if (getsockopt(fd, SOL_SOCKET, SO_TYPE, &type, &n) || type != SOCK_DGRAM)
        type = 0;
    n = sizeof(ss);
    if (type && !getpeername(fd, (struct sockaddr *)&ss, &n))
        type = 0;
    errno = e;
    return type != 0;
}

static ssize_t bcn_net_recvmsg(int fd, struct msghdr *m, int f)
{
    socklen_t room = m->msg_name ? m->msg_namelen : 0;
    int h, l = 0, cut = 0, tries = 0;
    ssize_t r;
    do {
        if (IsLinux()) {
            r = recvmsg(fd, m, bcn_glibc_msg(f));
        } else if (IsWindows()) {
            m->msg_control = NULL; /* Cosmopolitan does not support it */
            m->msg_controllen = 0;
            r = recvmsg(fd, m, bcn_glibc_msg(f));
        } else {
            r = bcn_net_recvmsg_bsd(fd, m, bcn_glibc_msg(f));
        }
    } while (r < 0 && ++tries < 64 && bcn_net_no_peer(fd));
    if (r < 0 && bcn_net_cut()) {
        r = 0;
        for (h = 0; h < (int)m->msg_iovlen; h++)
            r += (ssize_t)m->msg_iov[h].iov_len;
        cut = 1;
    }
    if (r < 0)
        return r;
    bcn_net_addr_linux(m->msg_name, room);
    h = IsWindows() ? 0 : (int)m->msg_flags;
    if (cut)
        l |= 0x20;
    if (h & MSG_OOB)
        l |= 0x1;
    if (h & MSG_CTRUNC)
        l |= 0x8;
    if (h & MSG_TRUNC)
        l |= 0x20;
    m->msg_flags = (uint32_t)l;
    if (m->msg_control && m->msg_controllen >= sizeof(struct cmsghdr)) {
        struct cmsghdr *c = m->msg_control;
        if (c->cmsg_level == SOL_SOCKET && c->cmsg_type == 1)
            c->cmsg_level = BCN_SOL_SOCKET;
        else
            m->msg_controllen = 0;
    }
    return r;
}

/* The options of a socket: the level and the number of Linux, and the
 * number of the system (0: the system does not have it). */
static const int bcn_net_one = 1; /* SO_DEBUG and TCP_NODELAY on each system */
static const struct {
    int level, opt;
    const int *host;
} bcn_net_opts[] = {
    { 1, 1, &bcn_net_one },      { 1, 2, &SO_REUSEADDR },  { 1, 3, &SO_TYPE },
    { 1, 4, &SO_ERROR },       { 1, 5, &SO_DONTROUTE },  { 1, 6, &SO_BROADCAST },
    { 1, 7, &SO_SNDBUF },      { 1, 8, &SO_RCVBUF },     { 1, 9, &SO_KEEPALIVE },
    { 1, 10, &SO_OOBINLINE },  { 1, 13, &SO_LINGER },    { 1, 15, &SO_REUSEPORT },
    { 1, 18, &SO_RCVLOWAT },   { 1, 19, &SO_SNDLOWAT },  { 1, 20, &SO_RCVTIMEO },
    { 1, 21, &SO_SNDTIMEO },   { 1, 30, &SO_ACCEPTCONN },
    { 6, 1, &bcn_net_one },   { 6, 2, &TCP_MAXSEG },    { 6, 3, &TCP_CORK },
    { 6, 4, &TCP_KEEPIDLE },   { 6, 5, &TCP_KEEPINTVL }, { 6, 6, &TCP_KEEPCNT },
    { 6, 23, &TCP_FASTOPEN },
    { 0, 1, &IP_TOS },         { 0, 2, &IP_TTL },        { 0, 3, &IP_HDRINCL },
    { 0, 32, &IP_MULTICAST_IF },    { 0, 33, &IP_MULTICAST_TTL },
    { 0, 34, &IP_MULTICAST_LOOP },  { 0, 35, &IP_ADD_MEMBERSHIP },
    { 0, 36, &IP_DROP_MEMBERSHIP },
    { 41, 16, &IPV6_UNICAST_HOPS }, { 41, 17, &IPV6_MULTICAST_IF },
    { 41, 18, &IPV6_MULTICAST_HOPS }, { 41, 19, &IPV6_MULTICAST_LOOP },
    { 41, 20, &IPV6_JOIN_GROUP },   { 41, 21, &IPV6_LEAVE_GROUP },
    { 41, 26, &IPV6_V6ONLY },
};

/* The level and the option of the system: 1, or 0 and ENOPROTOOPT. */
static int bcn_net_opt(int level, int opt, int *hlevel, int *hopt)
{
    size_t i;
    for (i = 0; i < sizeof(bcn_net_opts) / sizeof(bcn_net_opts[0]); i++)
        if (bcn_net_opts[i].level == level && bcn_net_opts[i].opt == opt) {
            *hlevel = level == BCN_SOL_SOCKET ? SOL_SOCKET : level;
            *hopt = *bcn_net_opts[i].host;
            /* macOS: TCP_KEEPALIVE, which Cosmopolitan does not have. */
            if (IsXnu() && level == 6 && opt == 4)
                *hopt = 0x10;
            if (*hopt)
                return 1;
            break;
        }
    errno = ENOPROTOOPT;
    return 0;
}

static int bcn_net_setsockopt(int fd, int level, int opt, const void *v, socklen_t n)
{
    int l, o;
    if (!bcn_net_opt(level, opt, &l, &o))
        return -1;
    /* struct ip_mreqn of Linux has the index of the interface after
     * struct ip_mreq. */
    if (level == 0 && (opt == 35 || opt == 36) && n == 12)
        n = 8;
    return setsockopt(fd, l, o, v, n);
}

#include <libc/intrin/fds.h>
#include <libc/nt/winsock.h>
#include <libc/nt/thunk/msabi.h>
__msabi extern typeof(__sys_getsockopt_nt) *const __imp_getsockopt;
#include <libc/sysv/pib.h>
int __errno_windows2linux(int);
#define g_fds (__get_pib()->fds) /* the table of the descriptors */

static int bcn_net_getsockopt(int fd, int level, int opt, void *v, socklen_t *n)
{
    int l, o;
    if (level == BCN_SOL_SOCKET && (opt == 38 || opt == 39) && v && n && *n >= 4) {
        /* SO_PROTOCOL and SO_DOMAIN: only Linux has them. */
        struct sockaddr_storage ss;
        socklen_t sn = sizeof(ss);
        int type, value;
        if (opt == 39) {
            if (getsockname(fd, (struct sockaddr *)&ss, &sn))
                return -1;
            value = bcn_net_family_linux(ss.ss_family);
        } else {
            sn = sizeof(type);
            if (getsockopt(fd, SOL_SOCKET, SO_TYPE, &type, &sn))
                return -1;
            value = type == SOCK_STREAM ? 6 : type == SOCK_DGRAM ? 17 : 0;
        }
        memcpy(v, &value, 4);
        *n = 4;
        return 0;
    }
    if (!bcn_net_opt(level, opt, &l, &o))
        return -1;
    if (level == BCN_SOL_SOCKET && opt == 4 && v && n && *n >= 4) {
        /* SO_ERROR: the value is an error number. On Windows, getsockopt()
         * of Cosmopolitan asks Winsock two times, and the second answer is
         * always 0: the error of a failed connect() got lost. */
        int e = 0;
        if (IsWindows()) {
            uint32_t en = sizeof(e);
            if (fd < 0 || (size_t)fd >= g_fds.n || g_fds.p[fd].kind != kFdSocket) {
                errno = fd < 0 || (size_t)fd >= g_fds.n || !g_fds.p[fd].kind ? EBADF : ENOTSOCK;
                return -1;
            }
            if (__imp_getsockopt((uint64_t)g_fds.p[fd].handle, SOL_SOCKET, SO_ERROR, &e, &en))
                return getsockopt(fd, l, o, v, n);
            e = e ? __errno_windows2linux(e) : 0;
        } else {
            socklen_t en = sizeof(e);
            if (getsockopt(fd, l, o, &e, &en))
                return -1;
        }
        e = e ? e : 0;
        memcpy(v, &e, 4);
        *n = 4;
        return 0;
    }
    return getsockopt(fd, l, o, v, n);
}

/* struct addrinfo, AI_*, NI_* and EAI_* of Cosmopolitan are those of
 * Linux; only the families differ. */
static int bcn_net_getaddrinfo(const char *node, const char *service, const struct addrinfo *hints,
                               struct addrinfo **res)
{
    struct addrinfo h, *a;
    int r;
    if (hints) {
        h = *hints;
        if (!bcn_net_family(hints->ai_family, &h.ai_family))
            return -6; /* EAI_FAMILY */
        h.ai_socktype &= 0xf;
        hints = &h;
    }
    if ((r = getaddrinfo(node, service, hints, res)))
        return r;
    for (a = *res; a; a = a->ai_next) {
        a->ai_family = bcn_net_family_linux(a->ai_family);
        bcn_net_addr_linux(a->ai_addr, a->ai_addrlen);
    }
    return 0;
}

static int bcn_net_getnameinfo(const struct sockaddr *a, socklen_t n, char *host, socklen_t hn,
                               char *serv, socklen_t sn, int flags)
{
    struct sockaddr_storage ss;
    const struct sockaddr *h = bcn_net_addr(a, n, &ss);
    if (!h)
        return -6; /* EAI_FAMILY */
    return getnameinfo(h, n, host, hn, serv, sn, flags);
}

static const char *bcn_net_ntop(int family, const void *a, char *b, socklen_t n)
{
    int f;
    if (!bcn_net_family(family, &f)) {
        errno = EAFNOSUPPORT;
        return NULL;
    }
    return inet_ntop(f, a, b, n);
}

static int bcn_net_pton(int family, const char *t, void *a)
{
    int f;
    if (!bcn_net_family(family, &f)) {
        errno = EAFNOSUPPORT;
        return -1;
    }
    return inet_pton(f, t, a);
}

/* ppoll() with no mask of signals, or with a mask that Linux would set for
 * the time of the wait: the mask is not supported (ENOSYS). */
static int bcn_net_ppoll(struct pollfd *fds, nfds_t n, const struct timespec *ts, const void *mask)
{
    int64_t ms = -1;
    if (mask)
        return bcn_glibc_enosys();
    if (ts) {
        ms = (int64_t)ts->tv_sec * 1000 + (ts->tv_nsec + 999999) / 1000000;
        if (ms > INT_MAX)
            ms = INT_MAX;
    }
    return bcn_so_poll(fds, n, (int)ms);
}

static int bcn_net_ioctl(int fd, unsigned long req, void *arg)
{
    return (int)so_raw_ioctl(fd, req, arg);
}

static const struct {
    const char *name;
    void *addr;
} bcn_net_shims[] = {
    { "accept", (void *)bcn_net_accept },
    { "accept4", (void *)bcn_net_accept4 },
    { "bind", (void *)bcn_net_bind },
    { "connect", (void *)bcn_net_connect },
    { "getaddrinfo", (void *)bcn_net_getaddrinfo },
    { "getnameinfo", (void *)bcn_net_getnameinfo },
    { "getpeername", (void *)bcn_net_getpeername },
    { "getsockname", (void *)bcn_net_getsockname },
    { "getsockopt", (void *)bcn_net_getsockopt },
    { "inet_ntop", (void *)bcn_net_ntop },
    { "inet_pton", (void *)bcn_net_pton },
    { "ioctl", (void *)bcn_net_ioctl },
    { "ppoll", (void *)bcn_net_ppoll },
    { "recvmsg", (void *)bcn_net_recvmsg },
    { "sendmsg", (void *)bcn_net_sendmsg },
    { "setsockopt", (void *)bcn_net_setsockopt },
    { "socket", (void *)bcn_net_socket },
};

/* The function of NAME for a library on another system than Linux, or
 * NULL. */
static void *bcn_net_shim(const char *name)
{
    size_t k;
    if (!bcn_net_on())
        return NULL;
    for (k = 0; k < sizeof(bcn_net_shims) / sizeof(bcn_net_shims[0]); k++)
        if (!strcmp(name, bcn_net_shims[k].name))
            return bcn_net_shims[k].addr;
    return NULL;
}
