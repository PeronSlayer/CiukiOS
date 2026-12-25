/* SPDX-License-Identifier: MIT
 * fx-i915 round 2: <pthread.h> for libdrm 2.4.33 libdrm_intel, which
 * serialises its buffer manager with one pthread mutex. In the CiukiOS PE
 * (opengl32.dll) profile GL calls of one process are already serialised by
 * the caller and the mutex is bookkeeping; every other profile uses the C
 * library's pthreads. fx-glfast: the PE profile now builds Mesa with
 * PTHREADS on sdk/mesa/compat-pe/threads/pthread.h, which is found before
 * this file there and defines the mutex the same way. */
#ifndef CM_I915_PTHREAD_H
#define CM_I915_PTHREAD_H
#if defined(CIUKI_MESA_PE)
typedef struct { int locked; } pthread_mutex_t;
typedef struct { int unused; } pthread_mutexattr_t;
#define PTHREAD_MUTEX_INITIALIZER { 0 }
static inline int pthread_mutex_init(pthread_mutex_t *m, const pthread_mutexattr_t *a) { (void)a; m->locked = 0; return 0; }
static inline int pthread_mutex_destroy(pthread_mutex_t *m) { (void)m; return 0; }
static inline int pthread_mutex_lock(pthread_mutex_t *m) { m->locked++; return 0; }
static inline int pthread_mutex_unlock(pthread_mutex_t *m) { m->locked--; return 0; }
#else
#include_next <pthread.h>
#endif
#endif
