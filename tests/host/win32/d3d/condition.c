/* Production condition queues and critical sections over real pthread
 * event waits. Exercises lost-wake, timeout/wake races and teardown.
 * SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include <assert.h>
#include <linux/futex.h>
#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>
#include <w32/ntdll.h>
typedef uint32_t DWORD;
typedef int32_t BOOL;
typedef void *HANDLE;

void W32API InitializeConditionVariable(void **);
BOOL W32API SleepConditionVariableCS(void **, RTL_CRITICAL_SECTION *, DWORD);
void W32API WakeConditionVariable(void **);
void W32API WakeAllConditionVariable(void **);
BOOLEAN W32API RtlIsCriticalSectionLockedByThread(RTL_CRITICAL_SECTION *);
_Thread_local struct w32_teb *w32_model_teb;
static _Thread_local DWORD error;
static atomic_int events, fail_event;
static int detaching;
DWORD W32API GetCurrentThreadId(void) { return (DWORD)syscall(SYS_gettid); }
DWORD W32API GetLastError(void) { return error; }
void W32API SetLastError(DWORD e) { error = e; }
void W32API Sleep(DWORD ms) {
  if (!ms) sched_yield();
  else { struct timespec t = {ms / 1000, (long)(ms % 1000) * 1000000}; nanosleep(&t, 0); }
}
static uint32_t tid(void *o) { (void)o; return GetCurrentThreadId(); }
static void wait_word(void *o, volatile uint32_t *p, uint32_t value) {
  (void)o; syscall(SYS_futex, p, FUTEX_WAIT_PRIVATE, value, 0, 0, 0);
}
static void wake_word(void *o, volatile uint32_t *p) {
  (void)o; syscall(SYS_futex, p, FUTEX_WAKE_PRIVATE, 0x7fffffff, 0, 0, 0);
}
static int process_exit(void *o) { (void)o; return detaching; }
static const struct w32_services services = {.thread_id = tid, .wait_word = wait_word,
    .wake_word = wake_word, .process_exit = process_exit};
const struct w32_services *w32_get_services(void) { return &services; }
void *w32_fill(void *p, uint8_t v, uint32_t n) { return memset(p, v, n); }
BOOLEAN W32API RtlFreeHeap(void *h, ULONG f, void *p) { (void)h; (void)f; (void)p; abort(); }
int k32_status(int32_t s) { assert(!s); return 1; }
struct event { pthread_mutex_t lock; pthread_cond_t cond; int set; };
HANDLE W32API CreateEventA(void *s, BOOL manual, BOOL set, const char *name) {
  assert(!s && !manual && !name);
  if (atomic_exchange(&fail_event, 0)) { SetLastError(8); return 0; }
  struct event *e = calloc(1, sizeof(*e)); assert(e);
  assert(!pthread_mutex_init(&e->lock, 0) && !pthread_cond_init(&e->cond, 0));
  e->set = set; atomic_fetch_add(&events, 1); return e;
}
BOOL W32API SetEvent(HANDLE h) {
  struct event *e = h;
  assert(!pthread_mutex_lock(&e->lock));
  e->set = 1; assert(!pthread_cond_signal(&e->cond));
  assert(!pthread_mutex_unlock(&e->lock)); return 1;
}
DWORD W32API WaitForSingleObject(HANDLE h, DWORD ms) {
  struct event *e = h;
  struct timespec until; assert(!clock_gettime(CLOCK_REALTIME, &until));
  until.tv_sec += ms / 1000;
  until.tv_nsec += (long)(ms % 1000) * 1000000;
  if (until.tv_nsec >= 1000000000) { until.tv_nsec -= 1000000000; until.tv_sec++; }
  assert(!pthread_mutex_lock(&e->lock));
  while (!e->set) {
    if (ms == 0xffffffffu) assert(!pthread_cond_wait(&e->cond, &e->lock));
    else if (!ms || pthread_cond_timedwait(&e->cond, &e->lock, &until)) break;
  }
  DWORD result = e->set ? 0 : 258; e->set = 0;
  assert(!pthread_mutex_unlock(&e->lock)); return result;
}
BOOL W32API CloseHandle(HANDLE h) {
  struct event *e = h;
  assert(!pthread_cond_destroy(&e->cond) && !pthread_mutex_destroy(&e->lock));
  free(e); atomic_fetch_sub(&events, 1); return 1;
}
static RTL_CRITICAL_SECTION cs;
static void *cv;
static unsigned waiting;
static atomic_uint done;
static void *worker(void *arg) {
  unsigned loops = (uintptr_t)arg;
  for (unsigned i = 0; i < loops; i++) {
    assert(!RtlEnterCriticalSection(&cs)); waiting++;
    BOOL r = SleepConditionVariableCS(&cv, &cs, loops == 1 ? 0xffffffffu : 1);
    assert(RtlIsCriticalSectionLockedByThread(&cs) && cs.RecursionCount == 1);
    assert(r || GetLastError() == 1460);
    if (loops == 1) assert(r);
    waiting--;
    assert(!RtlLeaveCriticalSection(&cs));
  }
  atomic_fetch_add(&done, 1); return 0;
}
static void wait_for(unsigned n) {
  for (;;) {
    assert(!RtlEnterCriticalSection(&cs));
    unsigned w = waiting; assert(!RtlLeaveCriticalSection(&cs));
    if (w == n) return;
    sched_yield();
  }
}
int main(void) {
  alarm(30);
  assert(!RtlInitializeCriticalSection(&cs)); InitializeConditionVariable(&cv);
  WakeConditionVariable(&cv); WakeAllConditionVariable(&cv); assert(!cv);
  assert(!RtlIsCriticalSectionLockedByThread(&cs));
  assert(!SleepConditionVariableCS(&cv, &cs, 0) && GetLastError() == 87);
  assert(!RtlEnterCriticalSection(&cs) && RtlIsCriticalSectionLockedByThread(&cs));
  assert(!SleepConditionVariableCS(&cv, &cs, 0) && GetLastError() == 1460 && !cv);
  atomic_store(&fail_event, 1);
  assert(!SleepConditionVariableCS(&cv, &cs, 100) && GetLastError() == 8 && !cv);
  assert(RtlIsCriticalSectionLockedByThread(&cs));
  assert(!RtlEnterCriticalSection(&cs));
  assert(!SleepConditionVariableCS(&cv, &cs, 0) && GetLastError() == 87 && cs.RecursionCount == 2);
  assert(!RtlLeaveCriticalSection(&cs));
  detaching = 1; cv = (void *)1; /* dead peer's reclaimed queue must not be traversed */
  WakeConditionVariable(&cv); WakeAllConditionVariable(&cv);
  assert(!SleepConditionVariableCS(&cv, &cs, 0xffffffffu) && GetLastError() == 995);
  assert(RtlIsCriticalSectionLockedByThread(&cs) && !atomic_load(&events));
  cv = 0; detaching = 0;
  assert(!RtlLeaveCriticalSection(&cs));
  pthread_t threads[8];
  for (unsigned i = 0; i < 8; i++) assert(!pthread_create(&threads[i], 0, worker, (void *)1));
  wait_for(8);
  assert(!RtlEnterCriticalSection(&cs));
  WakeConditionVariable(&cv); assert(!atomic_load(&done));
  assert(!RtlLeaveCriticalSection(&cs));
  while (atomic_load(&done) != 1) sched_yield();
  wait_for(7);
  WakeAllConditionVariable(&cv);
  for (unsigned i = 0; i < 8; i++) assert(!pthread_join(threads[i], 0));
  assert(!cv && !atomic_load(&events));
  atomic_store(&done, 0);
  for (unsigned i = 0; i < 8; i++) assert(!pthread_create(&threads[i], 0, worker, (void *)100));
  while (atomic_load(&done) < 8) { WakeAllConditionVariable(&cv); sched_yield(); }
  for (unsigned i = 0; i < 8; i++) assert(!pthread_join(threads[i], 0));
  assert(!cv && !atomic_load(&events) && !RtlDeleteCriticalSection(&cs));
  puts("PASS D3D condition variables: wake-one/all, no lost wake, timeout races, lock ownership, no leaked events");
}
