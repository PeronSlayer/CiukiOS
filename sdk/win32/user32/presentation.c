/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Completed GDI drawing cannot depend on the painting thread's next GUI
 * call. One process-local presenter sleeps on a sequence word until damage
 * or a paint deadline needs attention. It never dispatches application code.
 * Microsoft: Synchronous and Asynchronous Drawing; Wine 10.0 dce.c,
 * flush_window_surfaces. The 200 ms escape remains CiukiOS policy. */
#include "internal.h"
#include <w32/kernel32.h>
extern BOOL W32API FreeLibrary(HANDLE);

static volatile DWORD wake_word, started;
static volatile DWORD sleeping,until,requested_at;
static BOOL requested; /* earliest unobserved request, protected by USER */
BOOL u32_presentation_pending; /* protected by USER, including the inline release */
volatile DWORD u32_presenter_tid;
volatile DWORD u32_drawing_pending;

void u32_presentation_drawn(void) {
  /* GDI finished while a peer owned USER. Never acquire USER or the loader
   * here: its current holder starts the worker after release if needed.
   * An existing worker observes this sequence even in its scan/wait gap. */
  __atomic_store_n(&u32_drawing_pending,1,__ATOMIC_RELEASE);
  __atomic_add_fetch(&wake_word,1,__ATOMIC_SEQ_CST);
  if (__atomic_load_n(&sleeping,__ATOMIC_SEQ_CST))
    u32_backend.gate(CIUKI_SYS_WAKE_WORD,U32_PTR(&wake_word),1,0);
}

void u32_presentation_arm(DWORD delay) {
  DWORD at=u32_ticks()+(delay==0xffffffffu ? 17u : delay);
  /* Nested operations and another releaser may signal before the first
   * post-unlock hook runs. Preserve their earliest request until a worker
   * has scanned the state; a later show's deadline cannot hide it. */
  if (!requested || (int32_t)(at-__atomic_load_n(&requested_at,__ATOMIC_SEQ_CST))<0)
    __atomic_store_n(&requested_at,at,__ATOMIC_SEQ_CST);
  requested=1;
  u32_presentation_pending=1;
}

static void wait_for_work(DWORD seen,DWORD delay) {
#ifdef W32_HOST_MODEL
  /* Full-width pointers for the host syscall adapter. The worker and its
   * scheduler are the production code; only the blocking primitive differs. */
  extern void u32_host_presentation_wait(volatile DWORD *,DWORD,DWORD) __attribute__((weak));
  if (u32_host_presentation_wait) u32_host_presentation_wait(&wake_word,seen,delay);
#else
  struct ciuki_timespec at={0};
  if (delay!=0xffffffffu) {
    u32_backend.gate(CIUKI_SYS_CLOCK_GETTIME,CLOCK_MONOTONIC,U32_PTR(&at),0);
    at.tv_sec+=delay/1000;
    at.tv_nsec+=(delay%1000)*1000000;
    if (at.tv_nsec>=1000000000) {at.tv_sec++;at.tv_nsec-=1000000000;}
  }
  DWORD timed=delay!=0xffffffffu ? U32_PTR(&at) : 0;
  int32_t result;
  __asm__ volatile("pushl %%ebp; xorl %%ebp,%%ebp; int $0x80; popl %%ebp"
                   : "=a"(result)
                   : "a"(CIUKI_SYS_WAIT_WORD), "b"(&wake_word), "c"(seen), "d"(timed),
                     "S"(CLOCK_MONOTONIC), "D"(0) : "memory", "cc");
  if (result<0 && result!=-ETIMEDOUT && result!=-EAGAIN)
    u32_backend.pause(1);
#endif
}
static DWORD W32API present_worker(void *arg) {
  (void)arg;
  __atomic_store_n(&u32_presenter_tid,u32_tid(),__ATOMIC_RELEASE);
  /* Registration also handles the last application thread exiting before
   * CreateThread's new thread gets its first dispatch. No USER/GDI lock. */
  struct ciuki_w32_system_args background={.header={1,sizeof(background),W32_SYSTEM,0},
      .action=W32_S_THREAD_BACKGROUND};
  if (u32_backend.call(&background,sizeof(background)) || background.error) return 0;
  for (;;) {
    DWORD seen=__atomic_load_n(&wake_word,__ATOMIC_SEQ_CST);
    /* Join USER's existing waiter handoff: a GUI thread repeatedly taking
     * a free lock must not starve a deadline presenter. Window procedures
     * run with USER suspended. Surface access stays under USER -> GDI. */
    u32_lock();
    if (u32_exiting) {u32_unlock(0);return 0;}
    u32_flush_now();
    DWORD at=u32_ticks();
    DWORD delay=u32_presentation_due();
    at+=delay;
    requested=0;
    /* Our own scans do not wake us. Any peer mutation after release
     * advances the sequence, including the check-to-wait race. */
    u32_presentation_pending=0;
    u32_unlock(0);
    /* Preemption consumes the remaining interval. Diagnostics never drain
     * on this thread, including through suspend or nested GDI releases. */
    if (delay!=0xffffffffu) {
      int32_t left=(int32_t)(at-u32_ticks());
      if (left<=0) continue;
      delay=(DWORD)left;
    }
    __atomic_store_n(&until,at,__ATOMIC_SEQ_CST);
    __atomic_store_n(&sleeping,delay==0xffffffffu ? 2u : 1u,__ATOMIC_SEQ_CST);
    wait_for_work(seen,delay);
    __atomic_store_n(&sleeping,0,__ATOMIC_SEQ_CST);
  }
}
static void W32API start_unlocked(const void *unused) {
  (void)unused;
  DWORD saved=GetLastError();
  __atomic_add_fetch(&wake_word,1,__ATOMIC_SEQ_CST);
  if (__sync_bool_compare_and_swap(&started,0,1)) {
    /* The worker belongs to USER's process lifetime. Retain the module
     * outside USER, so FreeLibrary cannot unmap its live stack/code or
     * join a thread from DllMain under the loader lock. ExitProcess tears
     * down the thread and this reference with the address space. */
    extern HANDLE W32API LoadLibraryA(const char *);
    HANDLE module=LoadLibraryA("user32.dll");
    HANDLE thread=module ? CreateThread(0,65536,present_worker,0,0,0) : 0;
    if (thread) {
      /* Match the DirectDraw display worker: ordinary application CPU
       * work must not outrank a due presentation. No new static import. */
      extern HANDLE W32API GetModuleHandleA(const char *);
      extern void *W32API GetProcAddress(HANDLE,const char *);
      HANDLE kernel=GetModuleHandleA("kernel32.dll");
      BOOL(W32API *priority)(HANDLE,int)=kernel ? GetProcAddress(kernel,"SetThreadPriority") : 0;
      if (priority) priority(thread,2 /* THREAD_PRIORITY_HIGHEST */);
      CloseHandle(thread);
    }
    else {
      if (module) FreeLibrary(module);
      __atomic_store_n(&started,0,__ATOMIC_RELEASE); /* retry on the next release */
    }
  }
  DWORD sleep=__atomic_load_n(&sleeping,__ATOMIC_SEQ_CST);
  if (sleep && (sleep==2 || (int32_t)(__atomic_load_n(&requested_at,__ATOMIC_SEQ_CST)-
                                     __atomic_load_n(&until,__ATOMIC_SEQ_CST))<0))
    u32_backend.gate(CIUKI_SYS_WAKE_WORD,U32_PTR(&wake_word),1,0);
  SetLastError(saved);
}
static void W32API retry_start(const void *unused) {
  (void)unused;
  u32_presentation_start();
}
void u32_presentation_start(void) {
  /* A GDI transaction may reacquire USER before dropping GDI. A detached
   * control hook therefore checks both locks again, before loader entry. */
  if (__atomic_load_n(&u32_lock_owner,__ATOMIC_ACQUIRE)==u32_tid()) {
    u32_presentation_pending=1;
    return;
  }
  if (!u32_gdi_defer_output(retry_start,0,0)) start_unlocked(0);
}
