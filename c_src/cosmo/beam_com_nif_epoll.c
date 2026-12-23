/*
 * BEAM.com: epoll and eventfd of Linux on poll(), for the NIF libraries of
 * Linux on another system. beam_com_nif_glibc.c includes this file.
 * BEAM_COM_NIF_EPOLL=poll selects it also on Linux, for the tests.
 *
 * An epoll object (struct bcn_ep) keeps a list of fds, and epoll_wait()
 * calls poll() on them and on a wake socket of the object. The wake
 * socket is a UDP socket of 127.0.0.1 that is connected to itself, so
 * that WSAPoll() waits on it together with the sockets of the library.
 *
 * poll() tells a level, and mio (the I/O driver of Tokio) uses edges
 * (EPOLLET). The object keeps the events of each fd that it reported, and
 * does not poll for them again until the library
 *
 *   - gets EAGAIN from a read or a write, or gets fewer bytes than it
 *     asked for (Tokio then waits for an event with no EAGAIN), or
 *   - reads data (more data can wait), or
 *   - calls epoll_ctl() with EPOLL_CTL_MOD.
 *
 * Thus the loader gives the library its own read(), write(), close() and
 * so on (bcn_ep_shims). An event that comes one time too many is correct
 * for a program that uses edges: the next read gives EAGAIN.
 *
 * An eventfd (struct bcn_efd) has its value here. Its fd is also a UDP
 * socket that is connected to itself, and holds a datagram while the
 * value is not 0, for poll(). Each write to it is an edge.
 */
#include <arpa/inet.h>
#include <netinet/in.h>
#include <pthread.h>
#include <sys/select.h>
#include <sys/stat.h>

struct bcn_efd {
    int refs, sem;
    uint64_t count, edge;
};

struct bcn_ep_item {
    int fd;
    uint32_t events; /* of epoll_ctl() */
    uint32_t done;   /* EPOLLET: the events that epoll_wait() gave */
    uint64_t data;
    uint64_t seen;   /* EPOLLET: the edge of the eventfd that it gave */
    struct bcn_efd *efd;
    unsigned char off; /* EPOLLONESHOT after its event, or a closed fd */
    unsigned char hup; /* poll() gives POLLHUP or POLLERR at each call */
    unsigned char pipe; /* a pipe, or a socketpair() on Windows */
};

struct bcn_ep {
    int refs, wake;
    int pollers; /* the threads in poll() */
    int stale;   /* the pollers that must build their list again */
    unsigned gen;
    struct bcn_ep_item *items;
    int n, cap;
    struct bcn_ep *next;
};

/* The fds of the epoll objects and the eventfds. */
struct bcn_ep_fd {
    int fd;
    struct bcn_ep *ep;
    struct bcn_efd *efd;
};

static pthread_mutex_t bcn_ep_mu = PTHREAD_MUTEX_INITIALIZER;
static struct bcn_ep *bcn_ep_all;
static struct bcn_ep_fd *bcn_ep_fds;
static int bcn_ep_nfds, bcn_ep_capfds;

/* The count of the uses of an fd here, by its low bits: 0 for each fd
 * that the I/O functions can pass with no lock. */
static _Atomic(int) bcn_ep_marks[1024];

#define BCN_EP_IN (BCN_EPOLLIN | BCN_EPOLLPRI | BCN_EPOLLRDHUP)

#if defined(__x86_64__)
#define BCN_EP_EVENT 12 /* struct epoll_event is packed */
#define BCN_EP_DATA 4
#else
#define BCN_EP_EVENT 16
#define BCN_EP_DATA 8
#endif

/* Whether the library gets this epoll. */
static int bcn_ep_on(void)
{
    static int on = -1;
    if (on < 0) {
        const char *e = getenv("BEAM_COM_NIF_EPOLL");
        on = !IsLinux() || (e && !strcmp(e, "poll"));
    }
    return on;
}

static void bcn_ep_mark(int fd, int by)
{
    atomic_fetch_add(&bcn_ep_marks[fd & 1023], by);
}

static int bcn_ep_marked(int fd)
{
    return fd >= 0 && atomic_load(&bcn_ep_marks[fd & 1023]) != 0;
}

/* A UDP socket that is connected to itself, or -1 with errno. TYPE:
 * SOCK_CLOEXEC and SOCK_NONBLOCK. */
static int bcn_ep_socket(int type)
{
    struct sockaddr_in a;
    socklen_t n = sizeof(a);
    int e, fd = socket(AF_INET, SOCK_DGRAM | type, 0);
    if (fd < 0)
        return -1;
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (!bind(fd, (struct sockaddr *)&a, sizeof(a)) &&
        !getsockname(fd, (struct sockaddr *)&a, &n) &&
        !connect(fd, (struct sockaddr *)&a, sizeof(a)))
        return fd;
    e = errno;
    close(fd);
    errno = e;
    return -1;
}

static void bcn_ep_drain(int fd)
{
    char b[8];
    while (recv(fd, b, sizeof(b), MSG_DONTWAIT) > 0)
        ;
}

static struct bcn_ep_fd *bcn_ep_find(int fd)
{
    int i;
    for (i = 0; i < bcn_ep_nfds; i++)
        if (bcn_ep_fds[i].fd == fd)
            return &bcn_ep_fds[i];
    return NULL;
}

/* The fd FD for an object: 0, or -1 (no memory). */
static int bcn_ep_put(int fd, struct bcn_ep *ep, struct bcn_efd *efd)
{
    if (bcn_ep_nfds == bcn_ep_capfds) {
        int cap = bcn_ep_capfds ? bcn_ep_capfds * 2 : 16;
        struct bcn_ep_fd *n = realloc(bcn_ep_fds, (size_t)cap * sizeof(*n));
        if (!n)
            return -1;
        bcn_ep_fds = n;
        bcn_ep_capfds = cap;
    }
    bcn_ep_fds[bcn_ep_nfds].fd = fd;
    bcn_ep_fds[bcn_ep_nfds].ep = ep;
    bcn_ep_fds[bcn_ep_nfds++].efd = efd;
    if (ep)
        ep->refs++;
    if (efd)
        efd->refs++;
    bcn_ep_mark(fd, 1);
    return 0;
}

static void bcn_efd_unref(struct bcn_efd *efd)
{
    if (efd && !--efd->refs)
        free(efd);
}

static void bcn_ep_remove(struct bcn_ep *ep, struct bcn_ep_item *it)
{
    bcn_ep_mark(it->fd, -1);
    bcn_efd_unref(it->efd);
    *it = ep->items[--ep->n];
}

static void bcn_ep_unref(struct bcn_ep *ep)
{
    struct bcn_ep **p;
    if (!ep || --ep->refs)
        return;
    while (ep->n)
        bcn_ep_remove(ep, &ep->items[0]);
    for (p = &bcn_ep_all; *p; p = &(*p)->next)
        if (*p == ep) {
            *p = ep->next;
            break;
        }
    close(ep->wake);
    free(ep->items);
    free(ep);
}

static struct bcn_ep_item *bcn_ep_item(struct bcn_ep *ep, int fd)
{
    int i;
    for (i = 0; i < ep->n; i++)
        if (ep->items[i].fd == fd)
            return &ep->items[i];
    return NULL;
}

/* Each thread that is in poll() for EP must build its list again. The
 * datagram stays in the socket until the last of them comes back. */
static void bcn_ep_wake(struct bcn_ep *ep)
{
    if (!ep->pollers)
        return;
    if (!ep->stale)
        send(ep->wake, "", 1, MSG_DONTWAIT);
    ep->gen++;
    ep->stale = ep->pollers;
}

static int bcn_ep_create(int flags)
{
    struct bcn_ep *ep;
    int fd, e;
    if (flags & ~BCN_LINUX_O_CLOEXEC) {
        errno = EINVAL;
        return -1;
    }
    if (!(ep = calloc(1, sizeof(*ep)))) {
        errno = ENOMEM;
        return -1;
    }
    if ((ep->wake = bcn_ep_socket(SOCK_CLOEXEC | SOCK_NONBLOCK)) < 0) {
        free(ep);
        return -1;
    }
    fd = fcntl(ep->wake, flags & BCN_LINUX_O_CLOEXEC ? F_DUPFD_CLOEXEC : F_DUPFD, 0);
    e = errno;
    pthread_mutex_lock(&bcn_ep_mu);
    if (fd >= 0 && bcn_ep_put(fd, ep, NULL)) {
        close(fd);
        fd = -1;
        e = ENOMEM;
    }
    if (fd >= 0) {
        ep->next = bcn_ep_all;
        bcn_ep_all = ep;
    }
    pthread_mutex_unlock(&bcn_ep_mu);
    if (fd < 0) {
        close(ep->wake);
        free(ep);
        errno = e;
    }
    return fd;
}

static int bcn_ep_ctl(int epfd, int op, int fd, const void *event)
{
    struct bcn_ep_fd *f;
    struct bcn_ep *ep;
    struct bcn_ep_item *it;
    struct stat st;
    uint32_t ev = 0;
    uint64_t data = 0;
    int e = 0;

    if (op != BCN_EPOLL_CTL_ADD && op != BCN_EPOLL_CTL_MOD && op != BCN_EPOLL_CTL_DEL) {
        errno = EINVAL;
        return -1;
    }
    if (op != BCN_EPOLL_CTL_DEL) {
        if (!event) {
            errno = EFAULT;
            return -1;
        }
        memcpy(&ev, event, 4);
        memcpy(&data, (const char *)event + BCN_EP_DATA, 8);
    }
    if (fcntl(fd, F_GETFD) < 0) {
        errno = EBADF;
        return -1;
    }
    st.st_mode = 0;
    if (op == BCN_EPOLL_CTL_ADD && !fstat(fd, &st) &&
        (S_ISREG(st.st_mode) || S_ISDIR(st.st_mode))) {
        errno = EPERM;
        return -1;
    }
    pthread_mutex_lock(&bcn_ep_mu);
    f = bcn_ep_find(epfd);
    if (!f || !f->ep || fd == epfd) {
        pthread_mutex_unlock(&bcn_ep_mu);
        errno = f ? EINVAL : EBADF;
        return -1;
    }
    ep = f->ep;
    it = bcn_ep_item(ep, fd);
    if (op == BCN_EPOLL_CTL_ADD) {
        f = bcn_ep_find(fd);
        if (it) {
            e = EEXIST;
        } else if (f && f->ep) {
            e = EINVAL; /* an epoll fd in an epoll: not supported */
        } else {
            if (ep->n == ep->cap) {
                int cap = ep->cap ? ep->cap * 2 : 8;
                struct bcn_ep_item *n = realloc(ep->items, (size_t)cap * sizeof(*n));
                if (n) {
                    ep->items = n;
                    ep->cap = cap;
                } else {
                    e = ENOMEM;
                }
            }
            if (!e) {
                it = &ep->items[ep->n++];
                memset(it, 0, sizeof(*it));
                it->fd = fd;
                it->pipe = S_ISFIFO(st.st_mode);
                if (f) {
                    it->efd = f->efd;
                    it->efd->refs++;
                }
                bcn_ep_mark(fd, 1);
            }
        }
    } else if (!it) {
        e = ENOENT;
    } else if (op == BCN_EPOLL_CTL_DEL) {
        bcn_ep_remove(ep, it);
    }
    if (!e && op != BCN_EPOLL_CTL_DEL) {
        it->events = ev;
        it->data = data;
        it->done = 0;
        it->off = 0;
        it->hup = 0;
        it->seen = it->efd ? it->efd->edge - 1 : 0;
    }
    if (!e)
        bcn_ep_wake(ep);
    pthread_mutex_unlock(&bcn_ep_mu);
    if (e) {
        errno = e;
        return -1;
    }
    return 0;
}

/* One event of IT with the bits GOT: 1, or 0 when the library has it. */
static int bcn_ep_give(struct bcn_ep_item *it, uint32_t got, char *out)
{
    got &= it->events | BCN_EPOLLERR | BCN_EPOLLHUP;
    if (it->events & BCN_EPOLLET) {
        if (!(got & ~it->done))
            return 0;
        it->done |= got;
    } else if (!got) {
        return 0;
    }
    if (it->events & BCN_EPOLLONESHOT)
        it->off = 1;
    memset(out, 0, BCN_EP_EVENT);
    memcpy(out, &got, 4);
    memcpy(out + BCN_EP_DATA, &it->data, 8);
    return 1;
}

/* The events of the eventfds of EP. */
static int bcn_ep_give_efds(struct bcn_ep *ep, char *out, int max)
{
    int i, n = 0;
    for (i = 0; i < ep->n && n < max; i++) {
        struct bcn_ep_item *it = &ep->items[i];
        uint32_t got = BCN_EPOLLOUT;
        if (!it->efd || it->off)
            continue;
        if (it->efd->count && it->seen != it->efd->edge) {
            got |= BCN_EPOLLIN;
            it->done &= ~BCN_EPOLLIN;
        } else if (it->efd->count && !(it->events & BCN_EPOLLET)) {
            got |= BCN_EPOLLIN;
        }
        if (bcn_ep_give(it, got, out + (size_t)n * BCN_EP_EVENT))
            n++;
        if (got & BCN_EPOLLIN)
            it->seen = it->efd->edge;
    }
    return n;
}

/* Whether the BSD system or macOS would take a write to the socket FD: with
 * POLLHUP, poll() does not tell POLLOUT there. */
static int bcn_ep_writable(int fd)
{
    struct timeval tv = { 0, 0 };
    fd_set w;
    if (fd < 0 || fd >= FD_SETSIZE)
        return 1;
    FD_ZERO(&w);
    FD_SET(fd, &w);
    return select(fd + 1, NULL, &w, NULL, &tv) > 0;
}

/* What a read of the socket FD would give: 1 the end of the data, 2 data,
 * 0 nothing yet, and -1 an error or no socket. */
static int bcn_ep_peek(int fd)
{
    int type = 0;
    socklen_t n = sizeof(type);
    char c;
    ssize_t r;
    if (getsockopt(fd, SOL_SOCKET, SO_TYPE, &type, &n))
        return -1;
    r = recv(fd, &c, 1, MSG_PEEK | MSG_DONTWAIT);
    if (r < 0)
        return errno == EAGAIN ? 0 : -1;
    return r > 0 || type == SOCK_DGRAM ? 2 : 1;
}

/*
 * The bits of epoll for the result REV of poll() for IT.
 *
 * On another system than Linux, POLLHUP has more than one meaning: the peer
 * closed its half of the connection (WSAPoll(), macOS), which is
 * EPOLLRDHUP, or this side closed its half (OpenBSD), which is no event at
 * all. FreeBSD tells only POLLIN when the peer closed its half. So the
 * socket itself tells: a read would give the end of the data. A wrong
 * EPOLLRDHUP is not harmless: Tokio then reads again and again. EPOLLHUP
 * tells the end of both halves, and comes only with an error.
 */
static uint32_t bcn_ep_bits(const struct bcn_ep_item *it, int rev)
{
    uint32_t got = 0;
    if (rev & POLLIN)
        got |= BCN_EPOLLIN;
    if (rev & POLLOUT)
        got |= BCN_EPOLLOUT;
    if (!IsLinux()) {
        if (!IsWindows() && (rev & POLLHUP) && !(rev & POLLOUT) && (it->events & BCN_EPOLLOUT) &&
            !(it->done & BCN_EPOLLOUT) && bcn_ep_writable(it->fd))
            got |= BCN_EPOLLOUT;
        if (it->pipe) {
            if (rev & POLLHUP)
                got |= BCN_EPOLLIN | BCN_EPOLLRDHUP;
        } else if ((rev & POLLHUP) || (!IsWindows() && (rev & POLLIN) &&
                                       (it->events & BCN_EPOLLRDHUP))) {
            switch (bcn_ep_peek(it->fd)) {
            case 1: got |= BCN_EPOLLIN | BCN_EPOLLRDHUP; break;
            case 2: got |= BCN_EPOLLIN; break;
            case -1: got |= BCN_EPOLLIN | BCN_EPOLLRDHUP; break;
            }
        }
        if (rev & POLLERR)
            got |= BCN_EPOLLIN | BCN_EPOLLOUT | BCN_EPOLLERR | BCN_EPOLLHUP | BCN_EPOLLRDHUP;
        return got;
    }
    if (rev & POLLPRI)
        got |= BCN_EPOLLPRI;
    if (rev & POLLRDHUP)
        got |= BCN_EPOLLIN | BCN_EPOLLRDHUP;
    if (rev & POLLHUP)
        got |= BCN_EPOLLIN | BCN_EPOLLHUP | BCN_EPOLLRDHUP;
    if (rev & POLLERR)
        got |= BCN_EPOLLIN | BCN_EPOLLOUT | BCN_EPOLLERR;
    return got;
}

/* The events of poll() that IT waits for, or -1 for none. */
static int bcn_ep_want(const struct bcn_ep_item *it)
{
    uint32_t w = it->events;
    int h = 0;
    if (it->off || it->efd)
        return -1;
    if (w & BCN_EPOLLET)
        w &= ~it->done;
    if (w & BCN_EPOLLIN)
        h |= POLLIN;
    if (w & BCN_EPOLLOUT)
        h |= POLLOUT;
    if (IsLinux()) {
        if (w & BCN_EPOLLPRI)
            h |= POLLPRI;
        if (w & BCN_EPOLLRDHUP)
            h |= POLLRDHUP;
    }
    /* poll() always tells POLLHUP and POLLERR, so an fd with no other
     * event stays in the list. Not on Windows: there, poll() also tells
     * POLLIN of a pipe when the caller does not ask for it. */
    if (!h && (IsWindows() || ((it->events & BCN_EPOLLET) && (it->done || it->hup))))
        return -1;
    return h;
}

/* The milliseconds until END, rounded up. */
static int bcn_ep_left(const struct timespec *end)
{
    struct timespec now;
    int64_t ms;
    clock_gettime(CLOCK_MONOTONIC, &now);
    ms = ((int64_t)(end->tv_sec - now.tv_sec) * 1000000000 + end->tv_nsec - now.tv_nsec + 999999) /
         1000000;
    return ms <= 0 ? 0 : ms > INT_MAX ? INT_MAX : (int)ms;
}

static int bcn_ep_wait(int epfd, void *events, int max, int timeout)
{
    struct pollfd few[32], *pf = few, *more = NULL;
    struct timespec end = { 0, 0 };
    struct bcn_ep_fd *f;
    struct bcn_ep *ep;
    char *out = events;
    int cap = 32, n = 0, bad = 0, wait_only = 0, e = 0;

    if (max <= 0 || !events) {
        errno = EINVAL;
        return -1;
    }
    if (timeout > 0) {
        clock_gettime(CLOCK_MONOTONIC, &end);
        end.tv_sec += timeout / 1000;
        end.tv_nsec += (long)(timeout % 1000) * 1000000;
        if (end.tv_nsec >= 1000000000) {
            end.tv_sec++;
            end.tv_nsec -= 1000000000;
        }
    }
    pthread_mutex_lock(&bcn_ep_mu);
    f = bcn_ep_find(epfd);
    if (!f || !f->ep) {
        pthread_mutex_unlock(&bcn_ep_mu);
        errno = f ? EINVAL : EBADF;
        return -1;
    }
    ep = f->ep;
    ep->refs++;
    for (;;) {
        int i, r, ms, hups = 0, np = 1;
        unsigned gen;
        n = bcn_ep_give_efds(ep, out, max);
        if (ep->n * 2 + 1 > cap) {
            struct pollfd *p = realloc(more, (size_t)(ep->n + 1) * 4 * sizeof(*p));
            if (!p) {
                e = ENOMEM;
                break;
            }
            pf = more = p;
            cap = (ep->n + 1) * 4;
        }
        pf[0].fd = ep->wake;
        pf[0].events = POLLIN;
        pf[0].revents = 0;
        for (i = 0; i < ep->n; i++) {
            int h = bcn_ep_want(&ep->items[i]);
            if (h < 0)
                continue;
            if (ep->items[i].hup) {
                hups++;
                if (wait_only)
                    continue;
            }
            pf[np].fd = ep->items[i].fd;
            pf[np].events = (short)h;
            pf[np++].revents = 0;
            /* On Windows, poll() does not tell POLLOUT of a pipe when the
             * caller asks also for POLLIN: two entries. */
            if (IsWindows() && ep->items[i].pipe && (h & POLLIN) && (h & POLLOUT)) {
                pf[np - 1].events = POLLIN;
                pf[np].fd = ep->items[i].fd;
                pf[np].events = POLLOUT;
                pf[np++].revents = 0;
            }
        }
        if (n && np == 1)
            break;
        /* A socket with POLLHUP that can still get an event (the peer
         * closed its half, and the library waits to write) ends each
         * poll(). So one poll() looks at it with no wait, and the next
         * one waits a short time with no such socket. */
        ms = n || !timeout ? 0 : timeout < 0 ? -1 : bcn_ep_left(&end);
        if (hups && ms)
            ms = !wait_only ? 0 : ms < 0 || ms > 15 ? 15 : ms;
        gen = ep->gen;
        ep->pollers++;
        pthread_mutex_unlock(&bcn_ep_mu);
        r = poll(pf, (nfds_t)np, ms);
        e = r < 0 ? errno : 0;
        pthread_mutex_lock(&bcn_ep_mu);
        ep->pollers--;
        if (gen != ep->gen)
            ep->stale--;
        if (r > 0 && pf[0].revents && !ep->stale)
            bcn_ep_drain(ep->wake);
        if (r < 0) {
            if (n) {
                e = 0;
                break;
            }
            /* A thread can close an fd during the poll(). */
            if (e == EINTR || ++bad > 100)
                break;
            e = 0;
            continue;
        }
        for (i = 1; i < np && r > 0 && n < max; i++) {
            struct bcn_ep_item *it;
            if (!pf[i].revents || !(it = bcn_ep_item(ep, pf[i].fd)) || it->off)
                continue;
            if (pf[i].revents & POLLNVAL) {
                it->off = 1;
                continue;
            }
            if (pf[i].revents & (POLLHUP | POLLERR))
                it->hup = 1;
            n += bcn_ep_give(it, bcn_ep_bits(it, pf[i].revents), out + (size_t)n * BCN_EP_EVENT);
        }
        if (n || !timeout || (timeout > 0 && !bcn_ep_left(&end)))
            break;
        wait_only = hups && !wait_only;
    }
    bcn_ep_unref(ep);
    pthread_mutex_unlock(&bcn_ep_mu);
    free(more);
    if (e) {
        errno = e;
        return -1;
    }
    return n;
}

/* EFD_SEMAPHORE is 1. */
static int bcn_ep_eventfd(unsigned initval, int flags)
{
    struct bcn_efd *efd;
    int fd, bad;
    if (flags & ~(BCN_LINUX_O_CLOEXEC | BCN_LINUX_O_NONBLOCK | 1)) {
        errno = EINVAL;
        return -1;
    }
    if (!(efd = calloc(1, sizeof(*efd)))) {
        errno = ENOMEM;
        return -1;
    }
    fd = bcn_ep_socket((flags & BCN_LINUX_O_CLOEXEC ? SOCK_CLOEXEC : 0) |
                       (flags & BCN_LINUX_O_NONBLOCK ? SOCK_NONBLOCK : 0));
    if (fd < 0) {
        free(efd);
        return -1;
    }
    efd->count = initval;
    efd->sem = flags & 1;
    if (initval)
        send(fd, "", 1, MSG_DONTWAIT);
    pthread_mutex_lock(&bcn_ep_mu);
    bad = bcn_ep_put(fd, NULL, efd);
    pthread_mutex_unlock(&bcn_ep_mu);
    if (bad) {
        close(fd);
        free(efd);
        errno = ENOMEM;
        return -1;
    }
    return fd;
}

/* A read or a write of the 8 bytes at B of an eventfd: 8, -1 with errno,
 * or -2 when FD is not an eventfd. */
static ssize_t bcn_efd_io(int fd, void *b, size_t n, int wr)
{
    struct bcn_ep_fd *f;
    struct bcn_ep *ep;
    struct bcn_efd *efd;
    struct pollfd p;
    uint64_t v = 0;
    int i;
    for (;;) {
        pthread_mutex_lock(&bcn_ep_mu);
        f = bcn_ep_find(fd);
        if (!f || !(efd = f->efd)) {
            pthread_mutex_unlock(&bcn_ep_mu);
            return -2;
        }
        if (wr && n >= 8)
            memcpy(&v, b, 8);
        if (n < 8 || (wr && v == UINT64_MAX)) {
            pthread_mutex_unlock(&bcn_ep_mu);
            errno = EINVAL;
            return -1;
        }
        if (wr && v <= UINT64_MAX - 1 - efd->count) {
            if (v && !efd->count)
                send(fd, "", 1, MSG_DONTWAIT);
            efd->count += v;
            efd->edge++;
            for (ep = bcn_ep_all; ep; ep = ep->next)
                for (i = 0; i < ep->n; i++)
                    if (ep->items[i].efd == efd) {
                        bcn_ep_wake(ep);
                        break;
                    }
            break;
        }
        if (!wr && efd->count) {
            v = efd->sem ? 1 : efd->count;
            efd->count -= v;
            memcpy(b, &v, 8);
            if (!efd->count)
                bcn_ep_drain(fd);
            break;
        }
        if (!wr)
            bcn_ep_drain(fd); /* a datagram that came late */
        pthread_mutex_unlock(&bcn_ep_mu);
        if (fcntl(fd, F_GETFL) & O_NONBLOCK) {
            errno = EAGAIN;
            return -1;
        }
        p.fd = fd;
        p.events = wr ? 0 : POLLIN;
        p.revents = 0;
        if (poll(&p, 1, wr ? 10 : -1) < 0)
            return -1;
    }
    pthread_mutex_unlock(&bcn_ep_mu);
    return 8;
}

/* The library can get the events BITS of FD again. */
static void bcn_ep_arm(int fd, uint32_t bits)
{
    struct bcn_ep *ep;
    struct bcn_ep_item *it;
    int e = errno;
    pthread_mutex_lock(&bcn_ep_mu);
    for (ep = bcn_ep_all; ep; ep = ep->next)
        if ((it = bcn_ep_item(ep, fd)) && (it->done & bits)) {
            it->done &= ~bits;
            it->hup = 0;
            bcn_ep_wake(ep);
        }
    pthread_mutex_unlock(&bcn_ep_mu);
    errno = e;
}

/* After a read with the result R, and a write of N bytes. */
static ssize_t bcn_ep_did_in(int fd, ssize_t r)
{
    if (bcn_ep_marked(fd) && (r > 0 || (r < 0 && errno == EAGAIN)))
        bcn_ep_arm(fd, BCN_EP_IN);
    return r;
}

static ssize_t bcn_ep_did_out(int fd, ssize_t r, size_t n)
{
    if (bcn_ep_marked(fd) && ((r >= 0 && (size_t)r < n) || (r < 0 && errno == EAGAIN)))
        bcn_ep_arm(fd, BCN_EPOLLOUT);
    return r;
}

/* On Windows, some writes of Cosmopolitan to a socket wait also with
 * O_NONBLOCK. Whether a write to FD must give EAGAIN: only for an fd in
 * an epoll. */
static int bcn_ep_full(int fd)
{
    struct pollfd p = { fd, POLLOUT, 0 };
    if (!IsWindows() || !bcn_ep_marked(fd) || !(fcntl(fd, F_GETFL) & O_NONBLOCK) ||
        poll(&p, 1, 0) != 0)
        return 0;
    errno = EAGAIN;
    return 1;
}

static size_t bcn_ep_iovlen(const struct iovec *v, size_t n)
{
    size_t i, sum = 0;
    for (i = 0; i < n; i++)
        sum += v[i].iov_len;
    return sum;
}

static ssize_t bcn_ep_read(int fd, void *b, size_t n)
{
    ssize_t r;
    if (bcn_ep_marked(fd) && (r = bcn_efd_io(fd, b, n, 0)) != -2)
        return r;
    return bcn_ep_did_in(fd, read(fd, b, n));
}

static ssize_t bcn_ep_write(int fd, const void *b, size_t n)
{
    ssize_t r;
    if (bcn_ep_marked(fd) && (r = bcn_efd_io(fd, (void *)b, n, 1)) != -2)
        return r;
    /* send() of beam.com does not wait for a socket with O_NONBLOCK
     * (beam_com_sock.c), and it is write() for a pipe. */
    if (IsWindows() && bcn_ep_marked(fd))
        return bcn_ep_did_out(fd, bcn_ep_full(fd) ? -1 : send(fd, b, n, 0), n);
    return bcn_ep_did_out(fd, write(fd, b, n), n);
}

static ssize_t bcn_ep_readv(int fd, const struct iovec *v, int n)
{
    if (n == 1)
        return bcn_ep_read(fd, v->iov_base, v->iov_len);
    return bcn_ep_did_in(fd, readv(fd, v, n));
}

static ssize_t bcn_ep_writev(int fd, const struct iovec *v, int n)
{
    if (n == 1)
        return bcn_ep_write(fd, v->iov_base, v->iov_len);
    return bcn_ep_did_out(fd, bcn_ep_full(fd) ? -1 : writev(fd, v, n),
                          n > 0 ? bcn_ep_iovlen(v, (size_t)n) : 0);
}

static ssize_t bcn_ep_recv(int fd, void *b, size_t n, int f)
{
    return bcn_ep_did_in(fd, bcn_glibc_recv(fd, b, n, f));
}

static ssize_t bcn_ep_send(int fd, const void *b, size_t n, int f)
{
    return bcn_ep_did_out(fd, bcn_ep_full(fd) ? -1 : bcn_glibc_send(fd, b, n, f), n);
}

static ssize_t bcn_ep_recvfrom(int fd, void *b, size_t n, int f, struct sockaddr *a, socklen_t *al)
{
    return bcn_ep_did_in(fd, bcn_glibc_recvfrom(fd, b, n, f, a, al));
}

static ssize_t bcn_ep_sendto(int fd, const void *b, size_t n, int f, const struct sockaddr *a,
                             socklen_t al)
{
    return bcn_ep_did_out(fd, bcn_ep_full(fd) ? -1 : bcn_glibc_sendto(fd, b, n, f, a, al), n);
}

static ssize_t bcn_ep_recvmsg(int fd, struct msghdr *m, int f)
{
    return bcn_ep_did_in(fd, bcn_net_recvmsg(fd, m, f));
}

static ssize_t bcn_ep_sendmsg(int fd, const struct msghdr *m, int f)
{
    return bcn_ep_did_out(fd, bcn_ep_full(fd) ? -1 : bcn_net_sendmsg(fd, m, f),
                          bcn_ep_iovlen(m->msg_iov, (size_t)m->msg_iovlen));
}

static int bcn_ep_accept(int fd, struct sockaddr *a, socklen_t *al)
{
    int r = bcn_net_accept(fd, a, al);
    bcn_ep_did_in(fd, r < 0 ? -1 : 1);
    return r;
}

static int bcn_ep_accept4(int fd, struct sockaddr *a, socklen_t *al, int f)
{
    int r = bcn_net_accept4(fd, a, al, f);
    bcn_ep_did_in(fd, r < 0 ? -1 : 1);
    return r;
}

static int bcn_ep_connect(int fd, const struct sockaddr *a, socklen_t al)
{
    int r = bcn_net_connect(fd, a, al);
    if (bcn_ep_marked(fd))
        bcn_ep_arm(fd, ~0u);
    return r;
}

/* FD2 is a copy of FD. */
static int bcn_ep_copied(int fd, int fd2)
{
    struct bcn_ep_fd *f;
    if (fd2 >= 0 && bcn_ep_marked(fd)) {
        int bad = 0;
        pthread_mutex_lock(&bcn_ep_mu);
        if ((f = bcn_ep_find(fd)))
            bad = bcn_ep_put(fd2, f->ep, f->efd);
        pthread_mutex_unlock(&bcn_ep_mu);
        if (bad) {
            close(fd2);
            errno = ENOMEM;
            return -1;
        }
    }
    return fd2;
}

/* The library closes FD: no epoll has it after this. (On Linux, an fd
 * with a copy stays in the epoll.) */
static void bcn_ep_closes(int fd)
{
    struct bcn_ep_fd *f, g;
    struct bcn_ep *ep;
    struct bcn_ep_item *it;
    if (!bcn_ep_marked(fd))
        return;
    pthread_mutex_lock(&bcn_ep_mu);
    for (ep = bcn_ep_all; ep; ep = ep->next)
        if ((it = bcn_ep_item(ep, fd))) {
            bcn_ep_remove(ep, it);
            bcn_ep_wake(ep);
        }
    if ((f = bcn_ep_find(fd))) {
        g = *f;
        *f = bcn_ep_fds[--bcn_ep_nfds];
        bcn_ep_mark(fd, -1);
        bcn_efd_unref(g.efd);
        bcn_ep_unref(g.ep);
    }
    pthread_mutex_unlock(&bcn_ep_mu);
}

static int bcn_ep_close(int fd)
{
    bcn_ep_closes(fd);
    return close(fd);
}

static int bcn_ep_dup(int fd)
{
    return bcn_ep_copied(fd, dup(fd));
}

static int bcn_ep_dup2(int fd, int to)
{
    if (fd == to)
        return dup2(fd, to);
    bcn_ep_closes(to);
    return bcn_ep_copied(fd, dup2(fd, to));
}

/* O_CLOEXEC of Linux. */
static int bcn_ep_dup3(int fd, int to, int f)
{
    if (f & ~BCN_LINUX_O_CLOEXEC) {
        errno = EINVAL;
        return -1;
    }
    if (fd != to)
        bcn_ep_closes(to);
    return bcn_ep_copied(fd, dup3(fd, to, f ? O_CLOEXEC : 0));
}

static const struct {
    const char *name;
    void *addr;
} bcn_ep_shims[] = {
    { "accept", (void *)bcn_ep_accept },
    { "accept4", (void *)bcn_ep_accept4 },
    { "close", (void *)bcn_ep_close },
    { "connect", (void *)bcn_ep_connect },
    { "dup", (void *)bcn_ep_dup },
    { "dup2", (void *)bcn_ep_dup2 },
    { "dup3", (void *)bcn_ep_dup3 },
    { "read", (void *)bcn_ep_read },
    { "readv", (void *)bcn_ep_readv },
    { "recv", (void *)bcn_ep_recv },
    { "recvfrom", (void *)bcn_ep_recvfrom },
    { "recvmsg", (void *)bcn_ep_recvmsg },
    { "send", (void *)bcn_ep_send },
    { "sendmsg", (void *)bcn_ep_sendmsg },
    { "sendto", (void *)bcn_ep_sendto },
    { "write", (void *)bcn_ep_write },
    { "writev", (void *)bcn_ep_writev },
};

/* The function of NAME for a library that can use this epoll, or NULL. */
static void *bcn_ep_shim(const char *name)
{
    size_t k;
    if (!bcn_ep_on())
        return NULL;
    for (k = 0; k < sizeof(bcn_ep_shims) / sizeof(bcn_ep_shims[0]); k++)
        if (!strcmp(name, bcn_ep_shims[k].name))
            return bcn_ep_shims[k].addr;
    return NULL;
}
