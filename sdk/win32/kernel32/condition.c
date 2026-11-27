/* Condition variables for Wine's PE command stream. Windows 98 had no
 * public condition-variable API; this private compatibility dependency
 * follows the documented Vista contract over existing event/wait objects.
 * Each sleep owns a heap waiter and a closeable auto-reset event. The
 * process list uses the condition variable address only as an opaque key;
 * termination cleanup never reads the victim stack, including a local CV.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/kernel32.h>
DWORD W32API GetCurrentThreadId(void);
HANDLE W32API CreateEventA(SECURITY_ATTRIBUTES *, BOOL, BOOL, const char *);
BOOL W32API SetEvent(HANDLE);
struct cv_waiter {
  struct cv_waiter *next;
  void **key;
  DWORD tid;
  HANDLE event;
  BOOL woken;
};
static struct cv_waiter *waiters;
/* The queue lock holds its owner's thread ID, so the stopped-thread cleanup
 * can release a lock its victim held (as USER does for its own lock); every
 * critical section below leaves the list linked after each single store. */
static volatile DWORD queue_lock;
static void lock_queue(void) {
  DWORD self = GetCurrentThreadId(), expected = 0;
  while (!__atomic_compare_exchange_n(&queue_lock, &expected, self, 0,
                                      __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) {
    expected = 0;
    Sleep(0);
  }
}
static void unlock_queue(void) { __atomic_store_n(&queue_lock, 0, __ATOMIC_RELEASE); }
void W32API InitializeConditionVariable(void **cv) {
  if (cv) *cv = 0;
}
BOOL W32API SleepConditionVariableCS(void **cv, RTL_CRITICAL_SECTION *cs, DWORD ms) {
  if (!cv || !cs || cs->OwningThread != GetCurrentThreadId() || cs->RecursionCount != 1) {
    SetLastError(87);
    return 0;
  }
  if (w32_exit_takeover()) { SetLastError(995); return 0; }
  struct cv_waiter *waiter = k32_alloc(sizeof(*waiter));
  if (!waiter) { SetLastError(8); return 0; }
  *waiter = (struct cv_waiter){.key = cv, .tid = GetCurrentThreadId(),
                             .event = CreateEventA(0, 0, 0, 0)};
  if (!waiter->event) { k32_free(waiter, sizeof(*waiter)); return 0; }
  lock_queue();
  /* FIFO, across keys too. Woken records remain owned until their caller
   * returns or cleanup removes them, so termination after wake cannot leak. */
  struct cv_waiter **tail = &waiters;
  while (*tail) tail = &(*tail)->next;
  *tail = waiter;
  RtlLeaveCriticalSection(cs);
  unlock_queue();
  DWORD result = WaitForSingleObject(waiter->event, ms);
  DWORD error = result == 0xffffffffu ? GetLastError() : 1460u;
  lock_queue();
  struct cv_waiter **at = &waiters;
  while (*at && *at != waiter) at = &(*at)->next;
  if (*at) *at = waiter->next;
  BOOL woken = waiter->woken;
  CloseHandle(waiter->event);
  k32_free(waiter, sizeof(*waiter));
  unlock_queue();
  NTSTATUS status = RtlEnterCriticalSection(cs);
  if (status) return k32_status(status);
  if (!woken) SetLastError(error);
  return woken;
}
static void wake(void **cv, BOOL all) {
  if (!cv) return;
  /* Process teardown has stopped the peers; it owns their handles. */
  if (w32_exit_takeover()) return;
  lock_queue();
  for (struct cv_waiter *w = waiters; w; w = w->next) {
    if (w->key != cv || w->woken) continue;
    w->woken = 1;
    SetEvent(w->event);
    if (!all) break;
  }
  unlock_queue();
}
void W32API WakeConditionVariable(void **cv) { wake(cv, 0); }
void W32API WakeAllConditionVariable(void **cv) { wake(cv, 1); }
/* Internal kernel32 callout: only the heap list is traversed. A key may
 * name the now-unmapped victim stack and is never dereferenced here. */
void k32_condition_thread_cleanup(DWORD tid) {
  DWORD held = tid;
  if (tid && tid != GetCurrentThreadId())
    __atomic_compare_exchange_n(&queue_lock, &held, 0, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
  lock_queue();
  struct cv_waiter **at = &waiters;
  while (*at) {
    struct cv_waiter *w = *at;
    if (w->tid == tid) {
      *at = w->next;
      CloseHandle(w->event);
      k32_free(w, sizeof(*w));
    } else at = &w->next;
  }
  unlock_queue();
}
