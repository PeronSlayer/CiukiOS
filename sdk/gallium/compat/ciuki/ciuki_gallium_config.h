/* SPDX-License-Identifier: MIT
 * fx-gpuplat round 4: forced (-include) into every unit of the ciuki-i686
 * profile (sdk/gallium/profiles.py). The SDK's newlib sysroot answers what
 * Mesa 21.3.9 needs from <pthread.h>, <sched.h>, <signal.h> and <unistd.h>
 * except the names below, which the profile's platform unit
 * (sdk/gallium/platform/posix_ext.c) defines:
 *  - pthread_barrier_*: util/u_thread.h uses them whenever HAVE_PTHREAD is
 *    set (its mutex/condvar fallback is only for Apple and Haiku); the
 *    implementation is that fallback's algorithm;
 *  - pthread_mutex_timedlock (c11/threads_posix.h mtx_timedlock);
 *  - pthread_getcpuclockid (u_thread.h util_thread_get_time_nano): the
 *    process CPU clock, the only CPU clock the C library offers;
 *  - sched_yield (thrd_yield), declared by <sched.h> but absent from libc;
 *  - access (HUD dump directory, trace trigger file): existence only;
 *  - readlink (u_process.c reads /proc/self/exe, which CiukiOS does not
 *    have): -1 with ENOENT, upstream's answer where the link is missing;
 *  - sync (driver_ddebug flushes before it aborts): no global flush call
 *    exists in the C library; files are flushed by close.
 *  - sysconf(_SC_NPROCESSORS_ONLN) (radeon_drm_winsys.c:393 num_cpus;
 *    u_cpu_detect.c:633 when the name exists): the SDK's sysconf knows
 *    only _SC_PAGESIZE.._SC_THREAD_STACK_MIN (ciuki/abi.h) and answers
 *    EINVAL otherwise; the module's sysconf answers 1 for it (the kernel
 *    runs one CPU) and hands every other name to the C library.
 *  - ERESTART is EINTR, as upstream defines it on the BSDs
 *    (vmw_screen_ioctl.c:78-81): Linux's ERESTART never reaches user space
 *    (the kernel turns -ERESTARTSYS into -EINTR), and the CiukiOS errno set
 *    (ciuki/abi.h) has no ERESTART; ETIME (libsync.h:118 sync_wait's own
 *    timeout, module-internal) takes Linux's 62, a number the CiukiOS set
 *    leaves unused.
 * NSIG is 65: CiukiOS signals are the Linux numbers 1-64 (ciuki/abi.h
 * ciuki_sigset_t is 64 bits); hud_context.c bounds GALLIUM_HUD_TOGGLE_SIGNAL.
 * SIGSYS is the Linux number CiukiOS's signal ABI follows (u_thread_create
 * leaves it unblocked in new threads). alloca comes from <alloca.h>, which
 * newlib's <stdlib.h> does not include (util/c99_alloca.h expects it). */
#ifndef CIUKI_GALLIUM_CONFIG_H
#define CIUKI_GALLIUM_CONFIG_H
#include <alloca.h>
/* The sysroot's <pthread.h> has no extern "C" block; C++ units (glsl,
 * st_glsl_to_tgsi) reach it through c11/threads_posix.h and must name the
 * C functions. Included here first, its guard keeps this linkage. */
#ifdef __cplusplus
extern "C" {
#endif
#include <pthread.h>
#ifdef __cplusplus
}
#endif
#include <sched.h>
#include <signal.h>
#include <time.h>
#include <unistd.h>
#ifdef __cplusplus
extern "C" {
#endif
#ifndef SIGSYS
#define SIGSYS 31
#endif
#ifndef PTHREAD_BARRIER_SERIAL_THREAD
#define PTHREAD_BARRIER_SERIAL_THREAD (-1)
typedef struct {
    unsigned count, waiters;
    unsigned long long sequence;
    pthread_mutex_t mutex;
    pthread_cond_t condvar;
} pthread_barrier_t;
typedef struct { int unused; } pthread_barrierattr_t;
int pthread_barrier_init(pthread_barrier_t *, const pthread_barrierattr_t *, unsigned);
int pthread_barrier_destroy(pthread_barrier_t *);
int pthread_barrier_wait(pthread_barrier_t *);
#endif
int pthread_mutex_timedlock(pthread_mutex_t *, const struct timespec *);
int pthread_getcpuclockid(pthread_t, clockid_t *);
int sched_yield(void);
int access(const char *, int);
ssize_t readlink(const char *, char *, size_t);
void sync(void);
#ifndef NSIG
#define NSIG 65
#endif
#include <errno.h>
#ifndef ERESTART
#define ERESTART EINTR
#endif
#ifndef ETIME
#define ETIME 62
#endif
#ifndef _SC_NPROCESSORS_ONLN
#define _SC_NPROCESSORS_ONLN 84 /* Linux's number; outside ciuki/abi.h's 1-5 */
long ciuki_gallium_sysconf(int);
#define sysconf ciuki_gallium_sysconf
#endif
#ifndef F_OK
#define F_OK 0
#define X_OK 1
#define W_OK 2
#define R_OK 4
#endif
#ifdef __cplusplus
}
#endif
#endif
