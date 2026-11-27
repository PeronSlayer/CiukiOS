/* fx-exitproc: production ntdll ExitProcess sequence (ldr_exports.c
 * CiukiProcessExit), loader-lock step and in-flight abandonment (server.c)
 * and the exit thread's critical sections (critical.c). Microsoft,
 * ExitProcess remarks: the other threads terminate (no DLL_THREAD_DETACH)
 * before DLL_PROCESS_DETACH. The scenario: thread 2 is inside a modal w32srv
 * transaction (a dialog: it holds FastPebLock, the loader lock, while its
 * pump runs), thread 3 died holding the process heap's critical section (an
 * MCI worker inside HeapAlloc), and thread 1 calls ExitProcess from inside
 * thread 2's dialog pump, as a console control handler or a second window
 * thread does. Only the transport is faked. The old ExitProcess ran the
 * detach beside both threads and waited for their locks forever.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/ldr.h>
#include <w32/server.h>
#include <ciuki/abi.h>
#include <ciuki/w32_core.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(c)                                                               \
  do {                                                                         \
    if (!(c)) {                                                                \
      fprintf(stderr, "process exit line %u: %s\n", __LINE__, #c);             \
      abort();                                                                 \
    }                                                                          \
  } while (0)
_Thread_local struct w32_teb *w32_model_teb;
static struct w32_peb peb;
static struct w32_teb teb[4];
static uint32_t current = 1, peers_alive = 2, closes, exit_code;
static char order[32];
static void note(char c) { size_t n = strlen(order); order[n] = c; order[n + 1] = 0; }
static void become(uint32_t tid) { current = tid; w32_model_teb = &teb[tid]; }
static uint32_t thread_id(void *o) { (void)o; return current; }
static void wait_word(void *o, volatile uint32_t *at, uint32_t value) {
  (void)o; (void)at; (void)value;
  fprintf(stderr, "FAIL thread %u waited for a lock of a thread ExitProcess terminated\n", current);
  abort();
}
static void wake_word(void *o, volatile uint32_t *at) { (void)o; (void)at; }
static int process_exit(void *o) { (void)o; return w32_process_exit_current(); }
static const struct w32_services services = {.thread_id = thread_id, .wait_word = wait_word,
                                             .wake_word = wake_word, .process_exit = process_exit};
const struct w32_services *w32_get_services(void) { return &services; }
void w32_diag(const char *a, const char *b, const char *c) { (void)a; (void)b; (void)c; }
/* ldr_exports.c w32_ldr_bind installs the delay-load thunk factory (fx-hlplay-gl); this
 * fixture never delay-loads, so the production sdk/win32/ntdll/delay_import.c (which needs the
 * loader's module table) is not linked. */
void *w32_delay_import(struct w32_loader *l, const char *module, const char *symbol) { (void)l; (void)module; (void)symbol; return 0; }
void *W32API RtlAllocateHeap(void *h, ULONG f, uint32_t n) { (void)h; (void)f; return malloc(n); }
BOOLEAN W32API RtlFreeHeap(void *h, ULONG f, void *p) { (void)h; (void)f; free(p); return 1; }
/* The kernel step (system.c W32_S_EXIT_THREADS, tested on the production
 * kernel by kernel_exit_threads_test.inc). */
int32_t w32_ciuki_call(void *record, uint32_t n) {
  struct ciuki_w32_system_args *a = record;
  CHECK(n == sizeof(*a) && a->header.operation == W32_SYSTEM && a->header.size == sizeof(*a));
  CHECK(a->action == W32_S_EXIT_THREADS && a->value == exit_code && current == 1);
  note('K');
  peers_alive = 0;
  a->result = 2;
  return 0;
}
static RTL_CRITICAL_SECTION heap_lock;
static struct w32_loader fake_loader;
/* LdrShutdownProcess: every DllMain(DLL_PROCESS_DETACH, lpReserved=1);
 * fx-exitq3: the notifications only (loader.c w32_ldr_process_detach). */
void w32_ldr_process_detach(struct w32_loader *l) {
  CHECK(l == &fake_loader && current == 1);
  note('D');
  CHECK(!peers_alive);
  CHECK(RtlDllShutdownInProgress() && w32_exit_takeover());
  /* The loader takes its lock (FastPebLock, held by the dialog thread) and
   * a DLL frees heap memory (lock held by the dead MCI worker): XP enters
   * both ("open season"), the old code waited forever. */
  CHECK(!RtlEnterCriticalSection(peb.FastPebLock) && peb.FastPebLock->OwningThread == 1);
  CHECK(!RtlEnterCriticalSection(&heap_lock) && heap_lock.OwningThread == 1 &&
        heap_lock.RecursionCount == 1);
  CHECK(!RtlLeaveCriticalSection(&heap_lock) && !heap_lock.OwningThread);
  CHECK(!RtlLeaveCriticalSection(peb.FastPebLock));
  /* The dialog's transaction was abandoned: a detach request reconnects
   * instead of draining a reply nobody will send. */
  CHECK(closes == 1);
}
static uint32_t connects;
uint32_t w32r_host_gate(uint32_t op, uintptr_t a, uintptr_t b, uintptr_t c) {
  (void)b; (void)c;
  if (op == CIUKI_SYS_W32) {
    struct w32r_service *s = (void *)a;
    s->result = 1; s->endpoint = 5; connects++;
    return 0;
  }
  if (op == CIUKI_SYS_FCNTL) return 6;
  if (op == CIUKI_SYS_CLOSE) { closes++; return 0; }
  if (op == CIUKI_SYS_CHANNEL_SEND) return 0;
  if (op == CIUKI_SYS_CHANNEL_RECV) return (uint32_t)-11; /* the dialog stays open */
  if (op == CIUKI_SYS_SLEEP_MS) { fprintf(stderr, "FAIL ExitProcess waited for a modal holder\n"); abort(); }
  return (uint32_t)-38;
}
uint32_t w32_server_exchange_modal(const void *, uint32_t, void *, uint32_t, uint32_t *, int (*)(void *), void *);
static jmp_buf terminated;
static unsigned pumps;
/* Thread 2's dialog pump: thread 1 runs ExitProcess meanwhile. */
static int dialog_pump(void *context) {
  (void)context;
  CHECK(current == 2 && peb.FastPebLock->OwningThread == 2);
  if (pumps++) return 0;
  become(1);
  CHECK(!w32_process_exit_current() && !RtlDllShutdownInProgress());
  exit_code = 0x2a;
  CiukiProcessExit(exit_code);
  note('X');
  longjmp(terminated, 1); /* w32_terminate */
}
int main(void) {
  RTL_CRITICAL_SECTION loader_lock;
  RtlInitializeCriticalSection(&loader_lock);
  peb.FastPebLock = &loader_lock;
  for (unsigned i = 0; i < 4; i++) {
    teb[i].ProcessEnvironmentBlock = &peb;
    teb[i].ClientId.UniqueThread = (void *)(uintptr_t)i;
  }
  w32_ldr_bind(&fake_loader);
  RtlInitializeCriticalSection(&heap_lock);
  become(3);
  CHECK(!RtlEnterCriticalSection(&heap_lock)); /* dies holding it */
  /* Before ExitProcess no thread takes over a held lock. */
  become(1);
  CHECK(!RtlTryEnterCriticalSection(&heap_lock) && !w32_exit_takeover());
  /* A free loader lock is simply taken. */
  CHECK(w32_server_exit_lock() == 1 && loader_lock.OwningThread == 1);
  CHECK(!RtlLeaveCriticalSection(&loader_lock));
  become(2);
  struct {struct w32r_request r; char empty[2];} request = {.r = {.version = 1, .op = W32R_WINDOW_SET,
      .path_bytes = 1, .name_bytes = 1}};
  struct w32r_reply reply;
  uint32_t used = 0;
  if (!setjmp(terminated)) {
    w32_server_exchange_modal(&request, sizeof(request.r) + 2, &reply, sizeof(reply), &used,
                              dialog_pump, 0);
    CHECK(!"the dialog returned before ExitProcess terminated the process");
  }
  CHECK(!strcmp(order, "KDX") && connects == 1 && closes == 1);
  CHECK(w32_process_exit_current() && current == 1);
  puts("PASS ntdll ExitProcess: peers terminated before DLL_PROCESS_DETACH, modal holder not waited for, "
       "orphaned loader and heap locks entered, in-flight transaction abandoned");
  return 0;
}
