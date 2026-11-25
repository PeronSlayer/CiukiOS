/* SPDX-License-Identifier: MIT
 * fx-gpuplat round 4, PE profile: the POSIX threads subset Mesa 21.3.9's
 * include/c11/threads_posix.h and src/util/u_thread.h call, implemented by
 * sdk/gallium/platform/pe_pthread.c over kernel32 (critical sections,
 * condition variables, TLS slots, CreateThread), all exported by the
 * CiukiOS kernel32.dll (sdk/win32/kernel32/core.c, condition.c). Static
 * initializers (PTHREAD_MUTEX_INITIALIZER, PTHREAD_COND_INITIALIZER,
 * PTHREAD_ONCE_INIT) are zero bytes: the object is set up on first use under
 * an interlocked state word. Mutexes are recursive critical sections; a
 * PTHREAD_MUTEX_NORMAL relock by its owner, undefined in POSIX, succeeds. */
#ifndef CIUKI_GALLIUM_PE_PTHREAD_H
#define CIUKI_GALLIUM_PE_PTHREAD_H
#include <stddef.h>
#include <time.h>
#include "posix.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct {
    volatile long state;          /* 0 unset, 1 initializing, 2 ready */
    void *critical_section[6];    /* RTL_CRITICAL_SECTION, 24 bytes on i386 */
} pthread_mutex_t;
typedef struct { int type; } pthread_mutexattr_t;
typedef struct {
    volatile long state;
    void *condition;              /* CONDITION_VARIABLE */
} pthread_cond_t;
typedef struct { int unused; } pthread_condattr_t;
typedef volatile long pthread_once_t;
typedef unsigned pthread_key_t;
typedef struct ciuki_pe_thread *pthread_t;
typedef struct { size_t stack; int detached; } pthread_attr_t;
typedef struct {
    unsigned count, waiters;
    unsigned long long sequence;
    pthread_mutex_t mutex;
    pthread_cond_t condvar;
} pthread_barrier_t;
typedef struct { int unused; } pthread_barrierattr_t;
typedef unsigned sigset_t;
#define PTHREAD_MUTEX_INITIALIZER {0, {0, 0, 0, 0, 0, 0}}
#define PTHREAD_COND_INITIALIZER {0, 0}
#define PTHREAD_ONCE_INIT 0
#define PTHREAD_MUTEX_NORMAL 0
#define PTHREAD_MUTEX_RECURSIVE 1
#define PTHREAD_MUTEX_ERRORCHECK 2
#define PTHREAD_MUTEX_DEFAULT PTHREAD_MUTEX_NORMAL
#define PTHREAD_CREATE_JOINABLE 0
#define PTHREAD_CREATE_DETACHED 1
#define PTHREAD_BARRIER_SERIAL_THREAD (-1)
#define SIG_BLOCK 0
#define SIG_UNBLOCK 1
#define SIG_SETMASK 2
#define SIGSYS 31
int pthread_mutex_init(pthread_mutex_t *, const pthread_mutexattr_t *);
int pthread_mutex_destroy(pthread_mutex_t *);
int pthread_mutex_lock(pthread_mutex_t *);
int pthread_mutex_trylock(pthread_mutex_t *);
int pthread_mutex_unlock(pthread_mutex_t *);
int pthread_mutex_timedlock(pthread_mutex_t *, const struct timespec *);
int pthread_mutexattr_init(pthread_mutexattr_t *);
int pthread_mutexattr_destroy(pthread_mutexattr_t *);
int pthread_mutexattr_settype(pthread_mutexattr_t *, int);
int pthread_cond_init(pthread_cond_t *, const pthread_condattr_t *);
int pthread_cond_destroy(pthread_cond_t *);
int pthread_cond_wait(pthread_cond_t *, pthread_mutex_t *);
int pthread_cond_timedwait(pthread_cond_t *, pthread_mutex_t *, const struct timespec *);
int pthread_cond_signal(pthread_cond_t *);
int pthread_cond_broadcast(pthread_cond_t *);
int pthread_once(pthread_once_t *, void (*)(void));
int pthread_key_create(pthread_key_t *, void (*)(void *));
int pthread_key_delete(pthread_key_t);
void *pthread_getspecific(pthread_key_t);
int pthread_setspecific(pthread_key_t, const void *);
int pthread_create(pthread_t *, const pthread_attr_t *, void *(*)(void *), void *);
int pthread_join(pthread_t, void **);
int pthread_detach(pthread_t);
pthread_t pthread_self(void);
int pthread_equal(pthread_t, pthread_t);
void pthread_exit(void *) __attribute__((noreturn));
int pthread_attr_init(pthread_attr_t *);
int pthread_attr_destroy(pthread_attr_t *);
int pthread_attr_setdetachstate(pthread_attr_t *, int);
int pthread_attr_setstacksize(pthread_attr_t *, size_t);
int pthread_barrier_init(pthread_barrier_t *, const pthread_barrierattr_t *, unsigned);
int pthread_barrier_destroy(pthread_barrier_t *);
int pthread_barrier_wait(pthread_barrier_t *);
int pthread_getcpuclockid(pthread_t, clockid_t *);
int pthread_sigmask(int, const sigset_t *, sigset_t *);
int sigfillset(sigset_t *);
int sigdelset(sigset_t *, int);
#ifdef __cplusplus
}
#endif
#endif
