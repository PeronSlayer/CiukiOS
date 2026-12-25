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
 * Round 2. A thread's record is its own for as long as the thread lives: it
 * takes one from the pool the first time it is armed and gives it back in
 * CiukiGlThreadExit; revocation only clears the table. The thread names its
 * record by a token in TEB.glTable (a thread-local in the host model): the
 * record's index plus one, never an address, and it is the thread's record
 * only while the record's owner word is the thread's own id
 * (TEB.ClientId.UniqueThread). So nothing a thread finds in its TEB can
 * make it enter, mark or count in a record that is not its own: not a
 * token left by an earlier load of this DLL (FreeLibrary and LoadLibrary:
 * the new image's records start without owners), and not one whose slot
 * went to another thread, because a held record is never given to another
 * thread. The record is bridge memory: a terminated thread's TEB is never
 * read. */
struct gl_fast {
  void *const *volatile table; /* entry table while armed, NULL when revoked */
  volatile uint32_t inside;    /* the owner is inside a fast call */
  volatile uintptr_t owner;    /* GL_FAST_SELF() of the holding thread; 0: free */
  uintptr_t frame;             /* frame of the entry point of the owner's fast call */
  unsigned nested;             /* gl_lock depth taken from inside that call */
  unsigned unused[3];          /* 32 bytes on i386 */
};
#define GL_FAST_RECORDS 16u /* a power of two: the token is masked, not checked */
extern struct gl_fast gl_fast_records[GL_FAST_RECORDS];
#ifdef W32_HOST_MODEL
extern _Thread_local uintptr_t gl_fast_thread;
#define GL_FAST_TOKEN() gl_fast_thread
#define GL_FAST_SET(value) (gl_fast_thread = (value))
#define GL_FAST_SELF() ((uintptr_t)&gl_fast_thread)
#else
/* sdk/win32/include/w32/ntdll.h struct w32_teb: glTable, ClientId.UniqueThread
 * (context.c asserts both offsets against that structure). */
#define GL_FAST_TEB_TABLE 0xbe8u
#define GL_FAST_TEB_THREAD 0x24u
#define GL_FAST_TOKEN() (*(const uintptr_t __seg_fs *)GL_FAST_TEB_TABLE)
#define GL_FAST_SET(value) (*(uintptr_t __seg_fs *)GL_FAST_TEB_TABLE = (value))
#define GL_FAST_SELF() (*(const uintptr_t __seg_fs *)GL_FAST_TEB_THREAD)
#endif
/* The calling thread's record, or NULL: no token, or a token that does not
 * name a record this thread holds. */
static inline __attribute__((always_inline)) struct gl_fast *gl_fast_mine(void) {
  uintptr_t token = GL_FAST_TOKEN();
  if (!token)
    return 0;
  struct gl_fast *f = &gl_fast_records[(token - 1) & (GL_FAST_RECORDS - 1)];
  return __atomic_load_n(&f->owner, __ATOMIC_RELAXED) == GL_FAST_SELF() ? f : 0;
}
void gl_fast_wake(struct gl_fast *);
/* fx-hlfps3: nonzero when the system has one processor (GetSystemInfo
 * dwNumberOfProcessors == 1, read once at DLL_PROCESS_ATTACH, context.c;
 * CiukiOS is uniprocessor by contract, docs/design/f0-acceptance.md, and its
 * kernel32 reports one processor). Zero keeps the locked exchanges.
 *
 * "inside" has one writer, the record's owner (enter, leave, unwound); the
 * revoker only reads it, under the lock. The handshake needs each side's
 * store to be ordered before its following load (Dekker). Across processors
 * that takes a locked instruction (Intel SDM vol. 3A 9.2.3.4: loads may be
 * reordered with older stores to other locations). On one processor every
 * thread runs on the same CPU, which always reads its own stores in program
 * order (SDM 9.2.3.5, intra-processor forwarding), and a thread switch
 * happens only between instructions: only the compiler could reorder them.
 * So the owner's mark is a plain load and store followed by a compiler
 * barrier, as Linux defines smp_mb() as barrier() without CONFIG_SMP
 * (include/asm-i386/system.h, v2.6.20) and patches the LOCK prefixes out
 * when one CPU is online (arch/i386/kernel/alternative.c,
 * "SMP alternatives: switching to UP code"). The P6 cost of XCHG with memory,
 * implicitly locked, is listed as "high" (Agner Fog, instruction tables,
 * Pentium II/III), and Half-Life's immediate-mode world pays two per GL call
 * (several hundred thousand calls a second on boot 156). */
extern uint32_t gl_fast_uniprocessor;
#define GL_FAST_UNIPROCESSOR 1 /* the host cases test both marks */
/* Sets "inside" to VALUE and returns its previous value; on return the store
 * is ordered before the caller's later loads. */
static inline __attribute__((always_inline)) uint32_t gl_fast_mark(struct gl_fast *f, uint32_t value) {
  if (gl_fast_uniprocessor) {
    uint32_t was = __atomic_load_n(&f->inside, __ATOMIC_RELAXED);
    __atomic_store_n(&f->inside, value, __ATOMIC_RELAXED);
    __atomic_signal_fence(__ATOMIC_SEQ_CST);
    return was;
  }
  return __atomic_exchange_n(&f->inside, value, __ATOMIC_SEQ_CST);
}
/* The owner found "inside" set at an entry point whose frame is not below
 * the frame of the call that set it: that call never returned (a fault the
 * program's own handler unwound out of Mesa). context.c. */
void gl_fast_unwound(struct gl_fast *);
/* Round 2: the leaving side is the same handshake as the entering side. A
 * locked exchange clears "inside" before the table is read, so either this
 * thread sees the revocation and wakes the revoker, or the revoker, whose
 * exchange then came later, reads "inside" clear and does not sleep. With a
 * plain store (round 1) the store could still be in this CPU's store buffer
 * when the revoker's wait compared the word: the revoker slept on a flag
 * that was cleared with no wake to follow (seen on the multiprocessor host
 * once F5 had removed the wake a revoked thread's next call used to make:
 * the two-thread case hung in four of about 150 runs). */
static inline __attribute__((always_inline)) void gl_fast_leave(struct gl_fast *f) {
  (void)gl_fast_mark(f, 0);
  if (!__atomic_load_n(&f->table, __ATOMIC_SEQ_CST))
    gl_fast_wake(f);
}
/* The Mesa entry point of INDEX when this thread is armed, with "inside"
 * published; NULL: take the locked path.
 *  - A thread revoked since its last call finds no table and has changed
 *    nothing: no exchange to undo and no wake for a revoker that never
 *    waited for it.
 *  - A call made from inside a fast call (a Mesa callback that calls GL)
 *    takes the locked path and leaves "inside" set; its frame is below the
 *    fast call's. At or above it, the fast call was unwound. */
static inline __attribute__((always_inline)) void *gl_fast_enter(unsigned index, struct gl_fast **record) {
  struct gl_fast *f = gl_fast_mine();
  if (!f)
    return 0;
  uintptr_t frame = (uintptr_t)__builtin_frame_address(0);
  void *const *table = __atomic_load_n(&f->table, __ATOMIC_RELAXED);
  if (!table || gl_fast_mark(f, 1)) {
    if (f->inside && frame >= f->frame)
      gl_fast_unwound(f);
    return 0;
  }
  table = __atomic_load_n(&f->table, __ATOMIC_SEQ_CST);
  void *entry = table ? table[index] : 0;
  if (!entry) {
    gl_fast_leave(f);
    return 0;
  }
  f->frame = frame;
  *record = f;
  return entry;
}
struct gl_context;
/* Under the lock, after a call on C (the thread's current Mesa context, made
 * current in Mesa) completed: remember ENTRY for INDEX in the table of C's
 * module and arm the calling thread. mesa_extensions.c owns the tables. */
void gl_fast_arm(struct gl_context *c, unsigned index, void *entry);
void **gl_fast_entries(unsigned module_slot);
/* mesa.c: the entry table of C's module, or NULL when the module boundary
 * (module.c board_active) is not on that module, so that an entry point
 * resolved through another module is never kept. */
void **gl_mesa_fast_entries(struct gl_context *c);
#endif
