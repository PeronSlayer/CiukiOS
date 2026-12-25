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
#include <sys/mman.h>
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
static atomic_int kill_wait, kill_signal;
static DWORD killer_tid;
static DWORD victim_tid;
static void **victim_key;
static atomic_int records, fail_record;
void k32_condition_thread_cleanup(DWORD);
void *k32_alloc(DWORD n) {
  if (atomic_exchange(&fail_record, 0)) return 0;
  void *p = calloc(1, n); if (p) atomic_fetch_add(&records, 1); return p;
}
void k32_free(void *p, DWORD n) { (void)n; free(p); atomic_fetch_sub(&records, 1); }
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
/* No process heap in this model (w32_model_teb is NULL): the core gives a
 * forced section its shared debug block and never allocates or frees one. */
void *W32API RtlAllocateHeap(void *h, ULONG f, uint32_t n) { (void)h; (void)f; (void)n; abort(); }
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
  assert(!pthread_mutex_unlock(&e->lock));
  /* Terminated inside wake(): the event is signalled, the queue lock held. */
  if (atomic_exchange(&kill_signal, 0)) pthread_exit(0);
  return 1;
}
DWORD W32API WaitForSingleObject(HANDLE h, DWORD ms) {
  int dying = atomic_load(&kill_wait);
  if (dying) {
    if (dying == 2) WakeConditionVariable(victim_key);
    pthread_exit(0); /* native termination: no unwinding of the SDK waiter */
  }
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
static void *victim(void *arg) {
  void *local_cv = 0;
  victim_key = arg ? &local_cv : &cv;
  victim_tid = GetCurrentThreadId();
  assert(!RtlEnterCriticalSection(&cs));
  SleepConditionVariableCS(victim_key, &cs, 0xffffffffu);
  abort();
}
static void *killer(void *arg) {
  (void)arg;
  killer_tid = GetCurrentThreadId();
  atomic_store(&kill_signal, 1);
  WakeConditionVariable(&cv);
  abort();
}
static void test_terminated_wait(void) {
  enum { STACK = 1024 * 1024 };
  for (int state = 1; state <= 2; state++) for (unsigned local = 0; local < 2; local++) {
    void *stack = mmap(0, STACK, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    assert(stack != MAP_FAILED);
    pthread_attr_t attr; pthread_t t;
    assert(!pthread_attr_init(&attr) && !pthread_attr_setstack(&attr, stack, STACK));
    atomic_store(&kill_wait, state);
    assert(!pthread_create(&t, &attr, victim, (void *)(uintptr_t)local));
    assert(!pthread_join(t, 0) && !pthread_attr_destroy(&attr));
    atomic_store(&kill_wait, 0);
    assert(!mprotect(stack, STACK, PROT_NONE));
    k32_condition_thread_cleanup(victim_tid);
    k32_condition_thread_cleanup(victim_tid); /* idempotent, including after wake */
    WakeConditionVariable(&cv); WakeAllConditionVariable(&cv);
    assert(!cv && !atomic_load(&events) && !atomic_load(&records));
    assert(!munmap(stack, STACK));
  }
  /* A waker stopped while it holds the queue lock: its cleanup releases the
   * lock, so neither TerminateThread's cleanup nor the woken waiter spins. */
  pthread_t w, k;
  assert(!pthread_create(&w, 0, worker, (void *)1));
  wait_for(1);
  assert(!pthread_create(&k, 0, killer, 0) && !pthread_join(k, 0));
  k32_condition_thread_cleanup(killer_tid);
  assert(!pthread_join(w, 0) && atomic_load(&done) == 1);
  atomic_store(&done, 0);
  assert(!cv && !atomic_load(&events) && !atomic_load(&records));
  puts("PASS fx-cxstackrec condition: terminated wait and post-wake, revoked stacks and local CV, "
       "waker stopped holding the queue lock, no records/events left");
}
int main(void) {
  alarm(30);
  assert(!RtlInitializeCriticalSection(&cs)); InitializeConditionVariable(&cv);
  WakeConditionVariable(&cv); WakeAllConditionVariable(&cv); assert(!cv);
  assert(!RtlIsCriticalSectionLockedByThread(&cs));
  assert(!SleepConditionVariableCS(&cv, &cs, 0) && GetLastError() == 87);
  assert(!RtlEnterCriticalSection(&cs) && RtlIsCriticalSectionLockedByThread(&cs));
  assert(!SleepConditionVariableCS(&cv, &cs, 0) && GetLastError() == 1460 && !cv);
  atomic_store(&fail_record, 1);
  assert(!SleepConditionVariableCS(&cv, &cs, 100) && GetLastError() == 8 && !cv);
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
  test_terminated_wait();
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
  assert(!cv && !atomic_load(&events) && !atomic_load(&records) && !RtlDeleteCriticalSection(&cs));
  puts("PASS D3D condition variables: wake-one/all, no lost wake, timeout races, lock ownership, no leaked events");
}
