/*
 * pthread_mutex_unlock() that writes nothing after the unlock (C95 of
 * docs/UPSTREAM.md).
 *
 * At the first unlock of a mutex, pthread_mutex_unlock() of Cosmopolitan
 * 5.1.0 releases the lock, and then writes a function pointer into the
 * mutex. Another thread can take the lock in between, destroy the mutex
 * and free its memory. The pointer then goes into the memory of another
 * object. libvips and glib make many mutexes with a short life: a program
 * with vix stopped with SIGSEGV in about 1 of 10 runs.
 *
 * The emulator is linked with -Wl,--wrap=pthread_mutex_unlock (LOCK_WRAPS
 * of scripts/steps.sh). For a mutex with no such pointer, the wrap calls
 * the unlock of nsync itself, as the libc does, and writes no pointer. A
 * recursive mutex, one with an error check, and one of more processes go
 * to the libc, which writes nothing after their unlock.
 */
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include "libc/thread/lock.h"
#include "third_party/nsync/mu.h"

int __real_pthread_mutex_unlock(pthread_mutex_t *mutex);
int __wrap_pthread_mutex_unlock(pthread_mutex_t *mutex);

int __wrap_pthread_mutex_unlock(pthread_mutex_t *mutex)
{
    uint64_t word;

    if (!mutex->_unlock) {
        word = atomic_load_explicit(&mutex->_word, memory_order_relaxed);
        if (MUTEX_TYPE(word) != PTHREAD_MUTEX_RECURSIVE &&
            MUTEX_TYPE(word) != PTHREAD_MUTEX_ERRORCHECK && !MUTEX_PSHARED(word)) {
            nsync_mu_unlock((nsync_mu *)mutex->_nsync);
            return 0;
        }
    }
    return __real_pthread_mutex_unlock(mutex);
}
