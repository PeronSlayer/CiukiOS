/* SPDX-License-Identifier: MIT
 * fx-gpuplat round 4, ciuki-i686 profile: the POSIX names Mesa 21.3.9 needs
 * that the SDK's C library lacks (declared by compat/ciuki/
 * ciuki_gallium_config.h, which says where each is used).
 *
 * The barrier is util/u_thread.h's own mutex/condvar fallback (lines
 * 305-351: count, waiters and a sequence number that the last arrival
 * advances); the timed lock polls trylock against the absolute
 * CLOCK_REALTIME deadline of POSIX pthread_mutex_timedlock, in 1 ms steps
 * (the C library's mutex has no timed wait). */
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <dirent.h>
#include <time.h>
#include <unistd.h>

int pthread_barrier_init(pthread_barrier_t *b, const pthread_barrierattr_t *attr, unsigned count) {
    (void)attr;
    if (!count)
        return EINVAL;
    b->count = count;
    b->waiters = 0;
    b->sequence = 0;
    int e = pthread_mutex_init(&b->mutex, NULL);
    if (e)
        return e;
    e = pthread_cond_init(&b->condvar, NULL);
    if (e)
        pthread_mutex_destroy(&b->mutex);
    return e;
}

int pthread_barrier_destroy(pthread_barrier_t *b) {
    if (b->waiters)
        return EBUSY;
    pthread_cond_destroy(&b->condvar);
    return pthread_mutex_destroy(&b->mutex);
}

int pthread_barrier_wait(pthread_barrier_t *b) {
    int serial = 0;
    pthread_mutex_lock(&b->mutex);
    if (++b->waiters < b->count) {
        unsigned long long sequence = b->sequence;
        do
            pthread_cond_wait(&b->condvar, &b->mutex);
        while (sequence == b->sequence);
    } else {
        b->waiters = 0;
        b->sequence++;
        pthread_cond_broadcast(&b->condvar);
        serial = PTHREAD_BARRIER_SERIAL_THREAD;
    }
    pthread_mutex_unlock(&b->mutex);
    return serial;
}

static int before(const struct timespec *a, const struct timespec *b) {
    return a->tv_sec < b->tv_sec || (a->tv_sec == b->tv_sec && a->tv_nsec < b->tv_nsec);
}

int pthread_mutex_timedlock(pthread_mutex_t *m, const struct timespec *deadline) {
    for (;;) {
        int e = pthread_mutex_trylock(m);
        if (e != EBUSY)
            return e;
        if (!deadline || deadline->tv_nsec < 0 || deadline->tv_nsec >= 1000000000L)
            return EINVAL;
        struct timespec now;
        if (clock_gettime(CLOCK_REALTIME, &now))
            return errno;
        if (!before(&now, deadline))
            return ETIMEDOUT;
        struct timespec step = {.tv_sec = 0, .tv_nsec = 1000000L};
        nanosleep(&step, NULL);
    }
}

int pthread_getcpuclockid(pthread_t thread, clockid_t *clock) {
    (void)thread;
#ifdef CLOCK_PROCESS_CPUTIME_ID
    *clock = CLOCK_PROCESS_CPUTIME_ID;
#else
    *clock = 2; /* CLOCK_PROCESS_CPUTIME_ID of the CiukiOS ABI (ciuki/abi.h) */
#endif
    return 0;
}

int sched_yield(void) {
    struct timespec zero = {.tv_sec = 0, .tv_nsec = 0};
    return nanosleep(&zero, NULL);
}

/* Existence only (the C library has no stat(2) definition): a file that
 * opens or a directory that lists. */
int access(const char *path, int mode) {
    (void)mode;
    int fd = open(path, O_RDONLY);
    if (fd >= 0) {
        close(fd);
        return 0;
    }
    DIR *d = opendir(path);
    if (d) {
        closedir(d);
        return 0;
    }
    errno = ENOENT;
    return -1;
}

ssize_t readlink(const char *path, char *buffer, size_t bytes) {
    (void)path; (void)buffer; (void)bytes;
    errno = ENOENT;
    return -1;
}

void sync(void) {}

/* sysconf with the online-CPU name (ciuki_gallium_config.h). */
#undef sysconf
long ciuki_gallium_sysconf(int name) {
    if (name == _SC_NPROCESSORS_ONLN)
        return 1;
    return sysconf(name);
}
