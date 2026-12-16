/* fx-q3mesa: the user-mode locks of ntdll (critical sections), opengl32,
 * gdi32 and ddraw issue no W32_WORD wake (an int 0x80 on CiukiOS) when
 * nobody waits, and still never lose a wake-up under contention. The
 * production lock bodies run on real host threads; wait/wake are Linux
 * futexes with the W32_WORD semantics (sleep while *word == value, wake
 * all). The opengl32/gdi32/ddraw bodies are extracted verbatim by
 * test_kernel32.py (gl_lock.inc, gdi_lock.inc, dd_lock.inc).
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define _GNU_SOURCE
#include <w32/ntdll.h>
#include <linux/futex.h>
#include <pthread.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <unistd.h>
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "lock wake line %u: %s\n", __LINE__, #c); abort(); } } while (0)
_Thread_local struct w32_teb *w32_model_teb;
static _Thread_local uint32_t self_id;
static uint32_t next_id = 1;
static uint32_t waits, wakes;
static uint32_t thread_id(void *o) {
  (void)o;
  if (!self_id) self_id = __atomic_add_fetch(&next_id, 1, __ATOMIC_RELAXED);
  return self_id;
}
static void wait_word(void *o, volatile uint32_t *at, uint32_t value) {
  (void)o;
  __atomic_add_fetch(&waits, 1, __ATOMIC_RELAXED);
  /* A bounded sleep: a lost wake-up shows as a stall counted below. */
  struct timespec limit = {2, 0};
  long r = syscall(SYS_futex, at, FUTEX_WAIT_PRIVATE, value, &limit, 0, 0);
  if (r && errno == ETIMEDOUT) { fprintf(stderr, "FAIL lost wake-up\n"); abort(); }
}
static void wake_word(void *o, volatile uint32_t *at) {
  (void)o;
  __atomic_add_fetch(&wakes, 1, __ATOMIC_RELAXED);
  syscall(SYS_futex, at, FUTEX_WAKE_PRIVATE, 0x7fffffff, 0, 0, 0);
}
static const struct w32_services services = {.thread_id = thread_id, .wait_word = wait_word,
                                             .wake_word = wake_word};
const struct w32_services *w32_get_services(void) { return &services; }
void w32_diag(const char *a, const char *b, const char *c) { (void)a; (void)b; (void)c; }
void *W32API RtlAllocateHeap(void *h, ULONG f, uint32_t n) { (void)h; (void)f; return malloc(n); }
BOOLEAN W32API RtlFreeHeap(void *h, ULONG f, void *p) { (void)h; (void)f; free(p); return 1; }
typedef uint32_t DWORD;
/* Production bodies (verbatim extracts). */
static unsigned abandonment_generation;
#define w32_exit_takeover() 0
static unsigned owner, depth;
static volatile uint32_t mutex;
/* fx-glfast: the extract keeps the fast-call records' revocation (gl_fast_revoke runs in every lock) and its
 * unwound-call record line; fast.h declares the records, the line goes to the debug sink below. */
#include "fast.h"
void gl_debug_write(const char *text, unsigned size) { (void)text; (void)size; }
#include "gl_lock.inc"
/* gl_lock_keep (the wglGetCurrentContext readers' lock) is static and used only through GL_GUARD_KEEP. */
__attribute__((unused)) static void (*const gl_lock_keep_used)(void) = gl_lock_keep;
/* fx-safedisc round 7: GDI's lock word and depth are gdi32-internal
 * globals (gdi32/objects.c), read by GDI_GUARD's inline fast path. */
static volatile DWORD gdi_lock_owner;
static unsigned gdi_lock_depth;
/* fx-fixa: gdi_unlock ends the resident surfaces' CPU snapshot (fx-hlaccel,
 * gdi32/resident.c gdi_resident_end_call) before it releases the lock. The
 * model checks that boundary: only at the outermost unlock, lock still held
 * by the caller, so the shared count below is exclusive. */
static unsigned long resident_ends;
static void gdi_resident_end_call(void) {
  CHECK(!gdi_lock_depth && __atomic_load_n(&gdi_lock_owner, __ATOMIC_SEQ_CST) == thread_id(0));
  resident_ends++;
}
/* fx-hlpaint (rounds 1-2, gdi32/objects.c): the lock wait records a deferred
 * diagnostic, and gdi_unlock hands buffered paint output to release_gdi_output
 * when gdi_output_pending is set. The model has no deferred records and no
 * buffered output, so the unlock always takes release_gdi, the wake path the
 * test checks. */
static int gdi_defer_diagnostic(const char *line, const char *phase) { (void)line; (void)phase; return 0; }
static int gdi_output_pending;
struct gdi_output_batch { int unused; };
static void gdi_output_take(struct gdi_output_batch *b) { (void)b; }
static void gdi_output_emit(struct gdi_output_batch *b) { (void)b; }
#include "gdi_lock.inc"
#define lock_owner dd_owner
#define lock_depth dd_depth
#define lock_waiters dd_waiters
static volatile DWORD dd_owner;
static DWORD dd_depth;
#include "dd_lock.inc"
#undef lock_owner
#undef lock_depth
#undef lock_waiters

enum { KIND_CS, KIND_GL, KIND_GDI, KIND_DD };
static RTL_CRITICAL_SECTION section;
static unsigned long shared_count;
static volatile unsigned inside;
static void take(int kind) {
  if (kind == KIND_CS) CHECK(!RtlEnterCriticalSection(&section));
  else if (kind == KIND_GL) gl_lock();
  else if (kind == KIND_GDI) gdi_lock();
  else dd_lock();
}
static void give(int kind) {
  int unused = 0;
  if (kind == KIND_CS) CHECK(!RtlLeaveCriticalSection(&section));
  else if (kind == KIND_GL) gl_unlock(&unused);
  else if (kind == KIND_GDI) gdi_unlock(&unused);
  else dd_unlock(&unused);
}
struct job { int kind; unsigned rounds; };
static void *worker(void *p) {
  struct job *j = p;
  for (unsigned i = 0; i < j->rounds; i++) {
    take(j->kind);
    take(j->kind); /* recursion */
    CHECK(__atomic_add_fetch(&inside, 1, __ATOMIC_SEQ_CST) == 1);
    shared_count++;
    if (!(i & 63)) sched_yield(); /* hold across a reschedule: real waiters */
    CHECK(__atomic_sub_fetch(&inside, 1, __ATOMIC_SEQ_CST) == 0);
    give(j->kind);
    give(j->kind);
  }
  return 0;
}
int main(void) {
  static const char *names[] = {"critical section", "opengl32", "gdi32", "ddraw"};
  RtlInitializeCriticalSection(&section);
  for (int kind = KIND_CS; kind <= KIND_DD; kind++) {
    /* Uncontended: 100000 lock/unlock pairs (recursive) and no wake call. */
    uint32_t w0 = wakes, s0 = waits;
    for (unsigned i = 0; i < 100000; i++) { take(kind); take(kind); give(kind); give(kind); }
    CHECK(wakes == w0 && waits == s0);
    /* Contended: four threads, mutual exclusion, no lost wake-up. */
    enum { THREADS = 4, ROUNDS = 20000 };
    pthread_t t[THREADS];
    struct job job = {kind, ROUNDS};
    shared_count = 0;
    for (unsigned i = 0; i < THREADS; i++) CHECK(!pthread_create(&t[i], 0, worker, &job));
    for (unsigned i = 0; i < THREADS; i++) CHECK(!pthread_join(t[i], 0));
    CHECK(shared_count == (unsigned long)THREADS * ROUNDS);
    if (kind == KIND_GDI) { /* one end per outermost unlock: 100000 uncontended, then every exclusive entry */
      take(kind); CHECK(resident_ends == 100000ul + shared_count); give(kind);
    } else if (kind < KIND_GDI) CHECK(!resident_ends);
    if (kind == KIND_CS) CHECK(!section.OwningThread && section.LockCount == -1 && !section.RecursionCount);
    printf("%s: uncontended 0 wakes; contended %u waits, %u wakes, %lu exclusive entries\n",
           names[kind], waits - s0, wakes - w0, shared_count);
  }
  puts("PASS lock wakes: no W32_WORD wake without a waiter, no lost wake-up (ntdll, opengl32, gdi32, ddraw)");
  return 0;
}
