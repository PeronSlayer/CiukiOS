/* Condition variables for Wine's PE command stream. Windows 98 had no
 * public condition-variable API; this private compatibility dependency
 * follows the documented Vista contract over existing event/wait objects.
 * Each sleep owns a stack waiter and a closeable auto-reset event. A wake
 * removes the waiter while holding the queue lock, before signalling, so
 * timeout/close cannot race SetEvent or access an expired waiter.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/kernel32.h>
DWORD W32API GetCurrentThreadId(void);
HANDLE W32API CreateEventA(SECURITY_ATTRIBUTES *, BOOL, BOOL, const char *);
BOOL W32API SetEvent(HANDLE);
struct cv_waiter {
  struct cv_waiter *next;
  HANDLE event;
  BOOL woken;
};
static volatile DWORD queue_lock;
static void lock_queue(void) {
  while (__atomic_exchange_n(&queue_lock, 1, __ATOMIC_ACQUIRE)) Sleep(0);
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
  struct cv_waiter waiter = {.event = CreateEventA(0, 0, 0, 0)};
  if (!waiter.event) return 0;
  lock_queue();
  /* FIFO avoids starving an older worker under repeated WakeOne calls. */
  struct cv_waiter *tail = *cv;
  if (tail) {
    while (tail->next) tail = tail->next;
    tail->next = &waiter;
  } else *cv = &waiter;
  RtlLeaveCriticalSection(cs);
  unlock_queue();
  DWORD result = WaitForSingleObject(waiter.event, ms);
  DWORD error = result == 0xffffffffu ? GetLastError() : 1460u;
  lock_queue();
  if (!waiter.woken) {
    struct cv_waiter *head = *cv;
    if (head == &waiter) *cv = waiter.next;
    else {
      while (head && head->next != &waiter) head = head->next;
      if (head) head->next = waiter.next;
    }
  }
  BOOL woken = waiter.woken;
  unlock_queue();
  CloseHandle(waiter.event);
  NTSTATUS status = RtlEnterCriticalSection(cs);
  if (status) return k32_status(status);
  if (!woken) SetLastError(error);
  return woken;
}
static void wake(void **cv, BOOL all) {
  if (!cv) return;
  /* ExitProcess has terminated the peers: an old queue can point into a
   * reclaimed thread stack or be locked by a dead thread. Kernel process
   * teardown closes their events. Never traverse it during DLL detach. */
  if (w32_exit_takeover()) return;
  lock_queue();
  while (*cv) {
    struct cv_waiter *w = *cv;
    *cv = w->next;
    w->woken = 1;
    SetEvent(w->event);
    if (!all) break;
  }
  unlock_queue();
}
void W32API WakeConditionVariable(void **cv) { wake(cv, 0); }
void W32API WakeAllConditionVariable(void **cv) { wake(cv, 1); }
