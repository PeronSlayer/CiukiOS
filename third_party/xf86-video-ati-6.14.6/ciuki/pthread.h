/* libdrm's CS ID allocator runs under the native display reservation.
 * Keep its own actual atomic mutex as well. No OS thread is created here.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_RADEON_DDX_PTHREAD_H
#define CIUKI_RADEON_DDX_PTHREAD_H
#if __STDC_HOSTED__
#include_next <pthread.h>
#else
typedef unsigned int pthread_mutex_t;
#define PTHREAD_MUTEX_INITIALIZER 0u
static inline int pthread_mutex_lock(pthread_mutex_t *p)
{
    while (__sync_lock_test_and_set(p, 1u)) { __asm__ volatile("pause" ::: "memory"); }
    return 0;
}
static inline int pthread_mutex_unlock(pthread_mutex_t *p)
{ __sync_lock_release(p); return 0; }
#endif
#endif
