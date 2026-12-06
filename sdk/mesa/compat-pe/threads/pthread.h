/* SPDX-License-Identifier: MIT
 * fx-glfast (docs/validation/fx-glfast.md): <pthread.h> of the PE
 * (opengl32.dll) profile, which builds Mesa 7.11.2 with PTHREADS so that
 * glapi keeps the current context and dispatch table per thread once a
 * second thread makes a context current (src/mapi/mapi/u_current.c,
 * u_thread.h, glapi_x86.S: Mesa's own thread support, unchanged).
 *
 * - Thread-specific data: the calling thread's TEB, in the fields Windows
 *   reserves for its OpenGL client (glReserved1[29] at 0xb68, Wine 10.0
 *   include/winternl.h; sdk/win32/include/w32/ntdll.h keeps them in
 *   `reserved`, zero in a new thread). Keys are slot numbers
 *   (sdk/mesa/pe_runtime.c). No kernel32 TLS index is involved, so a GL
 *   call in per-thread mode reads its dispatch table with one fs: load.
 * - The thread id: TEB.ClientId.UniqueThread (fs:0x24).
 * - Mutexes stay what they were without PTHREADS: bookkeeping. Ciuki's
 *   WGL front end admits one thread at a time into Mesa and its DRM glue
 *   (sdk/win32/opengl32/fast.h), so they are never contended, and a
 *   mutex abandoned by a thread ExitProcess terminated inside Mesa must
 *   not block the exit thread (fx-exitq3b). The type keeps the four bytes
 *   `unsigned` had (u_thread.h without THREADS), so no Mesa structure
 *   changes size or layout.
 * - pthread_once: under the same admission, a flag.
 *
 * This directory is on the include path of the classic PE recipe only
 * (sdk/mesa/build.py); the other PE profiles that share compat-pe (Gallium,
 * the historical cores) do not see it. The i915 recipe's own shim
 * (drivers/i915/compat/pthread.h, libdrm_intel's buffer-manager mutex) is
 * found after this one. */
#ifndef CM_PE_PTHREAD_H
#define CM_PE_PTHREAD_H
#ifdef __cplusplus
extern "C" {
#endif
typedef unsigned long pthread_t;
typedef unsigned int pthread_key_t;
typedef int pthread_once_t;
#define PTHREAD_ONCE_INIT 0
typedef struct { int locked; } pthread_mutex_t;
typedef struct { int unused; } pthread_mutexattr_t;
#define PTHREAD_MUTEX_INITIALIZER { 0 }
static inline int pthread_mutex_init(pthread_mutex_t *m, const pthread_mutexattr_t *a) { (void)a; m->locked = 0; return 0; }
static inline int pthread_mutex_destroy(pthread_mutex_t *m) { (void)m; return 0; }
static inline int pthread_mutex_lock(pthread_mutex_t *m) { m->locked++; return 0; }
static inline int pthread_mutex_unlock(pthread_mutex_t *m) { m->locked--; return 0; }
static inline pthread_t pthread_self(void) { return *(const unsigned long __seg_fs *)0x24u; }
static inline int pthread_once(pthread_once_t *once, void (*routine)(void)) {
    if (!*once) { *once = 1; routine(); }
    return 0;
}
/* Functions, not inlines: glapi_x86.S calls pthread_getspecific by name. */
int pthread_key_create(pthread_key_t *key, void (*destructor)(void *));
void *pthread_getspecific(pthread_key_t key);
int pthread_setspecific(pthread_key_t key, const void *value);
#ifdef __cplusplus
}
#endif
#endif
