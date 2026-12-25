/*
 * BEAM.com: the mutex and the condition variable of the libraries of Linux
 * (beam_com_nif_so.c). beam_com_nif_glibc.c includes this file.
 *
 * A library has the pthread_mutex_t of its C library: 40 bytes in glibc
 * and musl for x86_64 and in musl for aarch64, and 48 bytes in glibc for
 * aarch64. The one of Cosmopolitan has 64 bytes since 5.1.0, so its
 * functions read and write behind the mutex of a library. These functions
 * use the first 20 bytes only.
 *
 * Only the code of a library uses these mutexes and condition variables:
 * no function of the program gets one. The other types of pthread
 * (pthread_rwlock_t, pthread_barrier_t, pthread_once_t and
 * pthread_spinlock_t) are smaller in Cosmopolitan than in glibc and musl.
 */

/* The kind has the place and the numbers of glibc, so its static
 * initializers work: PTHREAD_MUTEX_INITIALIZER (each byte 0, also in
 * musl) and PTHREAD_RECURSIVE_MUTEX_INITIALIZER_NP (the kind 1). */
struct bcn_mutex {
    _Atomic(int) state; /* 0: free, 1: locked, 2: locked, and a thread waits */
    unsigned depth;     /* the locks of a recursive mutex after the first */
    _Atomic(uintptr_t) owner; /* the TIB of the thread, for the kinds 1 and 2 */
    int kind; /* 0: normal, 1: recursive, 2: error check; 128: for processes */
};
_Static_assert(offsetof(struct bcn_mutex, kind) == 16, "the kind of the mutex of glibc");

#define BCN_KIND(m) ((m)->kind & 3)
#define BCN_KIND_SHARED 128

struct bcn_cond {
    _Atomic(int) sequence;
    _Atomic(int) waiters;
    int clock; /* CLOCK_REALTIME (0) or the CLOCK_MONOTONIC of the system */
    int shared;
};

static int bcn_mutex_init(struct bcn_mutex *m, const pthread_mutexattr_t *a)
{
    int type = 0, shared = 0;
    memset(m, 0, sizeof(*m));
    if (a && !bcn_so_mutexattr_gettype(a, &type))
        m->kind = type;
    if (a && !pthread_mutexattr_getpshared(a, &shared) && shared == PTHREAD_PROCESS_SHARED)
        m->kind |= BCN_KIND_SHARED;
    return 0;
}

static int bcn_mutex_destroy(struct bcn_mutex *m)
{
    return atomic_load_explicit(&m->state, memory_order_relaxed) ? EBUSY : 0;
}

/* The checks before a lock of M: 1 when this thread has a recursive
 * mutex already (one lock more), or an error, or 0. */
static int bcn_mutex_mine(struct bcn_mutex *m, int again)
{
    if (atomic_load_explicit(&m->owner, memory_order_relaxed) != (uintptr_t)__get_tls())
        return 0;
    if (BCN_KIND(m) != 1)
        return again;
    m->depth++;
    return -1;
}

static void bcn_mutex_own(struct bcn_mutex *m)
{
    if (BCN_KIND(m) == 1 || BCN_KIND(m) == 2)
        atomic_store_explicit(&m->owner, (uintptr_t)__get_tls(), memory_order_relaxed);
}

static int bcn_mutex_trylock(struct bcn_mutex *m)
{
    int c = 0, r;
    if ((r = bcn_mutex_mine(m, EBUSY)))
        return r < 0 ? 0 : r;
    if (!atomic_compare_exchange_strong_explicit(&m->state, &c, 1, memory_order_acquire,
                                                 memory_order_relaxed))
        return EBUSY;
    bcn_mutex_own(m);
    return 0;
}

/* The lock of M until the time ABS of CLOCK, or with no end (NULL). */
static int bcn_mutex_until(struct bcn_mutex *m, int clock, const struct timespec *abs)
{
    int c = 0, r, i;
    if ((r = bcn_mutex_mine(m, EDEADLK)))
        return r < 0 ? 0 : r;
    /* A short lock of another thread ends while this loop runs. */
    for (i = 0; i < 64; i++, c = 0) {
        if (atomic_compare_exchange_weak_explicit(&m->state, &c, 1, memory_order_acquire,
                                                  memory_order_relaxed)) {
            bcn_mutex_own(m);
            return 0;
        }
        if (c == 2)
            break;
        pthread_pause_np();
    }
    while (atomic_exchange_explicit(&m->state, 2, memory_order_acquire)) {
        r = cosmo_futex_wait(&m->state, 2, !!(m->kind & BCN_KIND_SHARED), clock, abs);
        if (r == -ETIMEDOUT)
            return ETIMEDOUT;
    }
    bcn_mutex_own(m);
    return 0;
}

static int bcn_mutex_lock(struct bcn_mutex *m)
{
    return bcn_mutex_until(m, CLOCK_REALTIME, NULL);
}

static int bcn_mutex_unlock(struct bcn_mutex *m)
{
    if (BCN_KIND(m) == 1 || BCN_KIND(m) == 2) {
        if (atomic_load_explicit(&m->owner, memory_order_relaxed) != (uintptr_t)__get_tls())
            return EPERM;
        if (m->depth) {
            m->depth--;
            return 0;
        }
        atomic_store_explicit(&m->owner, 0, memory_order_relaxed);
    }
    if (atomic_exchange_explicit(&m->state, 0, memory_order_release) == 2)
        cosmo_futex_wake(&m->state, 1, !!(m->kind & BCN_KIND_SHARED));
    return 0;
}

/* The timed locks: CLOCK is a clock of Linux. */
static int bcn_mutex_clocklock(struct bcn_mutex *m, int clock, const struct timespec *abs)
{
    int host = bcn_glibc_clock(clock);
    if (host < 0 || !bcn_glibc_valid(abs))
        return EINVAL;
    return bcn_mutex_until(m, host, abs);
}

static int bcn_mutex_timedlock(struct bcn_mutex *m, const struct timespec *abs)
{
    return bcn_mutex_clocklock(m, 0, abs);
}

static int bcn_cond_init(struct bcn_cond *c, const pthread_condattr_t *a)
{
    memset(c, 0, sizeof(*c));
    if (a) {
        c->clock = a->_clock;
        c->shared = a->_pshared;
    }
    return 0;
}

static int bcn_cond_destroy(struct bcn_cond *c)
{
    return atomic_load_explicit(&c->waiters, memory_order_relaxed) ? EBUSY : 0;
}

/*
 * A thread that waits reads the sequence while it has the mutex, so a
 * signal after the unlock changes the sequence, and the wait ends at once.
 * A wait can end with no signal (POSIX allows it).
 */
static int bcn_cond_until(struct bcn_cond *c, struct bcn_mutex *m, int clock,
                          const struct timespec *abs)
{
    int s, r, e;
    atomic_fetch_add_explicit(&c->waiters, 1, memory_order_seq_cst);
    s = atomic_load_explicit(&c->sequence, memory_order_seq_cst);
    if ((e = bcn_mutex_unlock(m))) {
        atomic_fetch_sub_explicit(&c->waiters, 1, memory_order_relaxed);
        return e;
    }
    r = cosmo_futex_wait(&c->sequence, s, c->shared, clock, abs);
    atomic_fetch_sub_explicit(&c->waiters, 1, memory_order_relaxed);
    if ((e = bcn_mutex_lock(m)))
        return e;
    return r == -ETIMEDOUT ? ETIMEDOUT : 0;
}

static int bcn_cond_wait(struct bcn_cond *c, struct bcn_mutex *m)
{
    return bcn_cond_until(c, m, CLOCK_REALTIME, NULL);
}

static int bcn_cond_timedwait(struct bcn_cond *c, struct bcn_mutex *m, const struct timespec *abs)
{
    return bcn_glibc_valid(abs) ? bcn_cond_until(c, m, c->clock, abs) : EINVAL;
}

static int bcn_cond_clockwait(struct bcn_cond *c, struct bcn_mutex *m, int clock,
                              const struct timespec *abs)
{
    int host = bcn_glibc_clock(clock);
    if (host < 0 || !bcn_glibc_valid(abs))
        return EINVAL;
    return bcn_cond_until(c, m, host, abs);
}

static int bcn_cond_wake(struct bcn_cond *c, int count)
{
    atomic_fetch_add_explicit(&c->sequence, 1, memory_order_seq_cst);
    if (atomic_load_explicit(&c->waiters, memory_order_seq_cst))
        cosmo_futex_wake(&c->sequence, count, c->shared);
    return 0;
}

/* Linux wakes the thread that waits the longest. On the other systems, a
 * thread that starts to wait between the two steps of bcn_cond_wake() can
 * get the only wake, and then the thread of the signal waits for ever. So
 * the signal wakes each thread there. */
static int bcn_cond_signal(struct bcn_cond *c)
{
    return bcn_cond_wake(c, IsLinux() ? 1 : INT_MAX);
}

static int bcn_cond_broadcast(struct bcn_cond *c)
{
    return bcn_cond_wake(c, INT_MAX);
}
