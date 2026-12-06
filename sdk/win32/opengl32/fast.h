/* SPDX-License-Identifier: LGPL-2.1-or-later
 * The Win32 bridge's lock-free call path. Included after internal.h by the
 * bridge's own units (api.c, mesa_extensions.c, context.c, mesa.c);
 * internal.h is shared with the native library and stays unchanged, so
 * that library's objects do not change. */
#ifndef W32_GL_FAST_H
#define W32_GL_FAST_H
/* fx-glfast (docs/validation/fx-glfast.md): the fast path of a GL call on
 * the calling thread's current Mesa context. Windows opengl32 keeps a
 * per-thread dispatch table in the TEB (glTable, Wine 10.0 include/winternl.h
 * TEB 0xbe8) and every entry point jumps through it; Mesa 7.11.2 glapi keeps
 * a lock-free single-thread dispatch (_glapi_Dispatch) and falls back to the
 * safe path once a second thread appears (_glapi_check_multithread). Here:
 *
 *  - The common lock (gl_lock) still serializes every thread's entry into
 *    Mesa and the bridge: every family's DRM glue (the hardware lock of
 *    sdk/mesa/dri_platform.c is not an exclusion), the PE Mesa core's
 *    mutexes (bookkeeping, sdk/mesa/compat-pe/threads/pthread.h) and the
 *    module boundary rely on one caller at a time.
 *  - One thread at a time is "armed": the last one that completed a call on
 *    its current Mesa context under the lock. Its entry points call straight
 *    into Mesa without the lock, without cm_make_current and without the
 *    cost query, through the entry table of its context's module.
 *  - Any thread that takes the lock first revokes the armed thread and
 *    waits until it has left its call (gl_fast_revoke, context.c). The
 *    armed thread publishes "inside" before it reads its table and the
 *    revoker clears the table before it reads "inside", both with a locked
 *    exchange (Dekker): either the caller sees the revocation and takes the
 *    lock, or the revoker sees the caller and waits.
 *
 * The record of a thread is its current context's slot (bridge memory, so a
 * terminated thread's TEB is never read); the thread's own pointer to it is
 * TEB.glTable on CiukiOS and a thread-local in the host model. */
struct gl_fast {
  void *const *volatile table; /* entry table while armed, NULL when revoked */
  volatile uint32_t inside;    /* the owning thread is inside a fast call */
  unsigned nested;             /* gl_lock depth taken from inside that call */
};
#ifdef W32_HOST_MODEL
extern _Thread_local struct gl_fast *gl_fast_thread;
#define GL_FAST_GET() gl_fast_thread
#define GL_FAST_SET(value) (gl_fast_thread = (value))
#else
#define GL_FAST_GET() (*(struct gl_fast *__seg_fs *)0xbe8u)
#define GL_FAST_SET(value) (*(struct gl_fast *__seg_fs *)0xbe8u = (value))
#endif
void gl_fast_wake(struct gl_fast *);
static inline void gl_fast_leave(struct gl_fast *f) {
  __atomic_store_n(&f->inside, 0, __ATOMIC_RELEASE);
  /* Revoked during the call: the revoker sleeps on "inside". */
  if (!__atomic_load_n(&f->table, __ATOMIC_ACQUIRE))
    gl_fast_wake(f);
}
/* The Mesa entry point of INDEX when this thread is armed, with "inside"
 * published; NULL: take the locked path. A call made from inside a fast
 * call (old value 1) takes the locked path and leaves "inside" set. */
static inline void *gl_fast_enter(unsigned index, struct gl_fast **record) {
  struct gl_fast *f = GL_FAST_GET();
  if (!f)
    return 0;
  if (__atomic_exchange_n(&f->inside, 1, __ATOMIC_SEQ_CST))
    return 0;
  void *const *table = __atomic_load_n(&f->table, __ATOMIC_SEQ_CST);
  void *entry = table ? table[index] : 0;
  if (!entry) {
    gl_fast_leave(f);
    return 0;
  }
  *record = f;
  return entry;
}
struct gl_context;
/* Under the lock, after a call on C (the thread's current Mesa context, made
 * current in Mesa) completed: remember ENTRY for INDEX in the table of C's
 * module and arm the calling thread. mesa_extensions.c owns the tables. */
void gl_fast_arm(struct gl_context *c, unsigned index, void *entry);
void **gl_fast_entries(unsigned module_slot);
#endif
