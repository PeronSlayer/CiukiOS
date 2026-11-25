/* fx-cdclose: ExitThread releases the thread's USER and OpenGL state before
 * the DLL_THREAD_DETACH notifications, outside the loader lock, through the
 * production kernel32 core.c. The loader lock is modelled by
 * CiukiThreadDetach; the release callouts must never run while it is held
 * (Microsoft, "Dynamic-Link Library Best Practices": the loader lock has the
 * highest precedence, and USER/GL holders take it).
 * SPDX-License-Identifier: LGPL-2.1-or-later */
// clang-format off
#include <w32/kernel32.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
// clang-format on
#define CHECK(c)                                                               \
  do {                                                                         \
    if (!(c)) {                                                                \
      fprintf(stderr, "thread exit line %u: %s\n", __LINE__, #c);              \
      abort();                                                                 \
    }                                                                          \
  } while (0)
_Thread_local struct w32_teb *w32_model_teb;
extern HANDLE W32API GetCurrentThread(void);
extern HANDLE W32API GetCurrentProcess(void);
extern BOOL W32API DuplicateHandle(HANDLE,HANDLE,HANDLE,HANDLE *,DWORD,BOOL,DWORD);
void w32_diag(const char *a, const char *b, const char *c) { (void)a; (void)b; (void)c; }
uint32_t w32_strlen(const char *s) { return (uint32_t)strlen(s); }
ULONG W32API RtlNtStatusToDosError(NTSTATUS s) { return s ? 317 : 0; }

static int loader_held, user_loaded, gl_loaded, winsock_loaded;
static DWORD cleanup_tid, terminate_error;
static int native_terminated;
static unsigned condition_cleaned, comm_cleaned, mci_cleaned;
void k32_condition_thread_cleanup(DWORD tid) {
  CHECK(!loader_held && (native_terminated || tid == 7)); condition_cleaned++;
}
void k32_comm_thread_cleanup(DWORD tid) {
  CHECK(!loader_held && (native_terminated || tid == 7)); comm_cleaned++;
}
static void W32API mci_cleanup(DWORD tid) {
  CHECK(!loader_held && (native_terminated || tid == 7)); mci_cleaned++;
}
static uint32_t self_handle;
static char order[64];
static void note(char c) { size_t n = strlen(order); order[n] = c; order[n + 1] = 0; }
static void W32API user_exit(void) { CHECK(!loader_held); note('U'); }
static void W32API gl_exit(void) { CHECK(!loader_held); note('G'); }
static void W32API winsock_exit(void) { CHECK(!loader_held && strchr(order,'D'));note('W'); }
static void W32API winsock_cleanup(DWORD tid) {
  CHECK(!loader_held && (native_terminated || tid==7));
  cleanup_tid=tid;note('C');SetLastError(999);
}
void W32API CiukiThreadDetach(void) {
  loader_held = 1; /* DLL_THREAD_DETACH notifications run here */
  note('D');
  loader_held = 0;
}
/* fx-exitproc: ExitProcess hands the whole Windows order (loader lock, peers
 * terminated, process detach) to ntdll and never runs a detach itself. */
static uint32_t process_exit_code;
W32_NORETURN void W32API ExitProcess(DWORD);
void W32API CiukiProcessExit(ULONG code) { CHECK(!loader_held); note('P'); process_exit_code = code; }
const struct w32_services *w32_get_services(void) { return 0; }
HANDLE W32API GetModuleHandleA(const char *name) {
  CHECK(!loader_held);
  if (!strcmp(name, "user32.dll")) return user_loaded ? (HANDLE)(uintptr_t)0x100 : 0;
  if (!strcmp(name, "opengl32.dll")) return gl_loaded ? (HANDLE)(uintptr_t)0x200 : 0;
  if (!strcmp(name, "wsock32.dll")) return winsock_loaded ? (HANDLE)(uintptr_t)0x300 : 0;
  if (!strcmp(name, "winmm.dll")) return (HANDLE)(uintptr_t)0x400;
  return 0;
}
void *W32API GetProcAddress(HANDLE module, const char *name) {
  if (module == (HANDLE)(uintptr_t)0x400 && !strcmp(name, "CiukiMciThreadCleanup")) return (void *)mci_cleanup;
  if (module == (HANDLE)(uintptr_t)0x100 && !strcmp(name, "w32_user_thread_exit")) return (void *)user_exit;
  if (module == (HANDLE)(uintptr_t)0x200 && !strcmp(name, "CiukiGlThreadExit")) return (void *)gl_exit;
  if (module == (HANDLE)(uintptr_t)0x300 && !strcmp(name, "CiukiWinsockThreadExit")) return (void *)winsock_exit;
  if (module == (HANDLE)(uintptr_t)0x300 && !strcmp(name, "CiukiWinsockThreadCleanup")) return (void *)winsock_cleanup;
  return 0;
}
int32_t w32_ciuki_call(void *record, uint32_t n) {
  struct ciuki_w32_header *h = record;
  if(h->operation==W32_OBJECT) {
    CHECK(n==sizeof(struct ciuki_w32_object_args));
    struct ciuki_w32_object_args *a=record;
    if(a->action==W32_OBJ_DUPLICATE) {
      CHECK(a->handle==(uint32_t)(uintptr_t)GetCurrentThread() && a->flags==2);
      a->result=self_handle=0x448;return 0;
    }
    CHECK(a->action==W32_OBJ_QUERY);
    a->type=a->handle==0x450?W32_OBJ_EVENT:W32_OBJ_THREAD;
    a->value=a->handle==0x444?42:7;
    a->access=a->handle==0x44c?0x40:UINT32_MAX;
    if(a->handle==0x454)a->error=6;
    return 0;
  }
  CHECK(h->operation == W32_SYSTEM && n == sizeof(struct ciuki_w32_system_args));
  struct ciuki_w32_system_args *a=record;
  if(a->action==W32_S_TERMINATE_THREAD) {
    CHECK(!loader_held && !strchr(order,'D'));note('K');
    a->error=terminate_error;
    if(!a->error) { a->result=a->handle==(uint32_t)(uintptr_t)GetCurrentThread() || a->handle==self_handle?7:42;native_terminated=1; }
    return 0;
  }
  CHECK(a->action == W32_S_THREAD_EXIT);
  note('X');
  return 0;
}
static jmp_buf exited;
static uint32_t terminated_code;
W32_NORETURN void w32_terminate(uint32_t code) { terminated_code = code; note('T'); longjmp(exited, 1); }
static void exit_thread(void) {
  order[0] = 0;
  if (!setjmp(exited)) ExitThread(0);
}
int main(void) {
  struct w32_teb teb={0};w32_model_teb=&teb;teb.ClientId.UniqueThread=(void *)(uintptr_t)7;
  user_loaded = gl_loaded = 1;
  exit_thread();
  CHECK(!strcmp(order, "UGDXT"));
  /* A program without USER or OpenGL loaded pays only the lookups. */
  user_loaded = gl_loaded = 0;
  exit_thread();
  CHECK(!strcmp(order, "DXT"));
  user_loaded = 1;
  exit_thread();
  CHECK(!strcmp(order, "UDXT"));
  winsock_loaded=1;exit_thread();CHECK(!strcmp(order,"UDWXT"));winsock_loaded=0;
  CHECK(condition_cleaned == 4 && comm_cleaned == 4 && mci_cleaned == 4);
  /* ExitProcess: ntdll's process exit, then the termination, nothing else. */
  order[0] = 0;
  if (!setjmp(exited)) ExitProcess(0x2a);
  CHECK(!strcmp(order, "PT") && process_exit_code == 0x2a && terminated_code == 0x2a);
  puts("PASS kernel32 ExitThread: USER and OpenGL thread state released before DLL_THREAD_DETACH, outside the loader lock");
  puts("PASS kernel32 ExitProcess: ntdll terminates the peers before DLL_PROCESS_DETACH");
  puts("PASS kernel32 Winsock resolver release after DLL_THREAD_DETACH, outside the loader lock");
  extern BOOL W32API TerminateThread(HANDLE,DWORD);
  winsock_loaded=1;order[0]=0;SetLastError(123);
  CHECK(TerminateThread((HANDLE)(uintptr_t)0x444,9));
  CHECK(!strcmp(order,"KC") && cleanup_tid==42 && GetLastError()==123);
  CHECK(condition_cleaned == 5 && comm_cleaned == 5 && mci_cleaned == 5);
  order[0]=0;cleanup_tid=0;terminate_error=5;native_terminated=0;
  CHECK(!TerminateThread((HANDLE)(uintptr_t)0x444,9));
  CHECK(!strcmp(order,"K") && !cleanup_tid && GetLastError()==5);
  CHECK(condition_cleaned == 5 && comm_cleaned == 5 && mci_cleaned == 5);
  order[0]=0;terminate_error=0;
  CHECK(TerminateThread(GetCurrentThread(),9));
  CHECK(!strcmp(order,"CK") && cleanup_tid==7); /* real self-termination does not return */
  HANDLE duplicate=0;
  CHECK(DuplicateHandle(GetCurrentProcess(),GetCurrentThread(),GetCurrentProcess(),&duplicate,0,0,2));
  CHECK(duplicate && duplicate!=GetCurrentThread());
  order[0]=0;cleanup_tid=0;native_terminated=0;SetLastError(123);
  CHECK(TerminateThread(duplicate,9));
  CHECK(!strcmp(order,"CK") && cleanup_tid==7 && GetLastError()==123);
  /* A query-only self handle, wrong object or invalid handle must not
   * release a live thread's ownership before failed termination. */
  for(uint32_t h=0x44c;h<=0x454;h+=4) {
    order[0]=0;cleanup_tid=0;native_terminated=0;terminate_error=h==0x44c?5:6;
    CHECK(!TerminateThread((HANDLE)(uintptr_t)h,9));
    CHECK(!strcmp(order,"K") && !cleanup_tid && GetLastError()==terminate_error);
  }
  CHECK(condition_cleaned == 7 && comm_cleaned == 7 && mci_cleaned == 7);
  puts("PASS fx-cxstackrec cleanup dispatch: normal exit, stopped victim and self, failed termination leaves waiters live");
  puts("PASS kernel32 TerminateThread: stopped victim Winsock cleanup, failed termination preserved, self cleanup before termination, no DLL detach");
  return 0;
}
