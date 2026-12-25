/*
 * The check of c_src/cosmo/beam_com_mutex.c: pthread_mutex_unlock() writes
 * nothing into the mutex after the unlock (C95 of docs/UPSTREAM.md).
 *
 * For each of 100,000 jobs, a thread waits for another one with a mutex
 * and a condition variable. Then it destroys both, and fills their memory
 * with a pattern, as the next user of the memory does. At the end, all
 * the memory must have the pattern. With no wrap, some hundred jobs have a
 * function pointer in it (cosmocc 5.1.0, Linux).
 *
 * The last line is "mutex_check: ok".
 */
#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../c_src/cosmo/beam_com_mutex.c"

#define JOBS 100000

struct job {
    pthread_mutex_t mutex;
    pthread_cond_t cond;
    int done;
};

static _Atomic(struct job *) next;
static struct job last, pattern;

static void *worker(void *arg)
{
    struct job *j;

    while ((j = atomic_exchange(&next, NULL)) != &last) {
        if (!j) {
            sched_yield();
            continue;
        }
        pthread_mutex_lock(&j->mutex);
        j->done = 1;
        pthread_cond_signal(&j->cond);
        pthread_mutex_unlock(&j->mutex);
    }
    return arg;
}

/* The other types of a mutex, which go to the libc. */
static int types(void)
{
    static const int type[] = {PTHREAD_MUTEX_NORMAL, PTHREAD_MUTEX_RECURSIVE, PTHREAD_MUTEX_ERRORCHECK};
    pthread_mutexattr_t attr;
    pthread_mutex_t m;
    int i, n, bad = 0;

    for (i = 0; i < 3; i++) {
        pthread_mutexattr_init(&attr);
        pthread_mutexattr_settype(&attr, type[i]);
        pthread_mutex_init(&m, &attr);
        for (n = 0; n < 3; n++)
            bad += pthread_mutex_lock(&m) || pthread_mutex_trylock(&m) != (i == 1 ? 0 : EBUSY) ||
                   (i == 1 && pthread_mutex_unlock(&m)) || pthread_mutex_unlock(&m);
        bad += pthread_mutex_destroy(&m) != 0;
        pthread_mutexattr_destroy(&attr);
    }
    return bad;
}

int main(void)
{
    struct job *jobs = calloc(JOBS, sizeof(*jobs));
    pthread_t t;
    int i, bad = 0;

    memset(&pattern, 0x55, sizeof(pattern));
    if (!jobs || pthread_create(&t, NULL, worker, NULL))
        return 1;
    for (i = 0; i < JOBS; i++) {
        struct job *j = jobs + i;
        pthread_mutex_init(&j->mutex, NULL);
        pthread_cond_init(&j->cond, NULL);
        pthread_mutex_lock(&j->mutex);
        atomic_store(&next, j);
        while (!j->done)
            pthread_cond_wait(&j->cond, &j->mutex);
        pthread_mutex_unlock(&j->mutex);
        pthread_mutex_destroy(&j->mutex);
        pthread_cond_destroy(&j->cond);
        memcpy(j, &pattern, sizeof(pattern));
    }
    atomic_store(&next, &last);
    pthread_join(t, NULL);
    for (i = 0; i < JOBS; i++)
        bad += memcmp(jobs + i, &pattern, sizeof(pattern)) != 0;
    printf("mutex_check: %d of %d destroyed mutexes got a write after the unlock\n", bad, JOBS);
    i = types();
    if (i)
        printf("mutex_check: the types of a mutex: %d errors\n", i);
    if (bad || i)
        return 1;
    printf("mutex_check: ok\n");
    return 0;
}
