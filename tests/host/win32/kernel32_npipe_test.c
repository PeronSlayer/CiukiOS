/* fx-bc-ax8 round 4: the production kernel32 named pipe layer (npipe.c,
 * files.c) with real threads over the call-102 model (npipe_gate.c):
 * CreateNamedPipe, CreateFile on \\.\pipe\, Connect/Disconnect, Wait,
 * Call/Transact, Peek, the handle state calls, PIPE_NOWAIT, overlapped
 * I/O with events, GetOverlappedResult, CancelIo and CloseHandle
 * cancellation. Expected values follow Wine 10.0 dlls/kernel32/tests/pipe.c
 * and the Microsoft documentation. Built -m32 with ASan/UBSan and LSan.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/kernel32.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL line %d: %s (error %u)\n", __LINE__, #c, (unsigned)GetLastError()); abort(); } } while (0)
extern unsigned npg_live_ends;
extern int npg_cloexec(int32_t);
extern unsigned npg_open_fds(void);
extern int k32_native_std(HANDLE);
extern BOOL k32_native_close(HANDLE);
HANDLE W32API CreateNamedPipeA(const char *, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, SECURITY_ATTRIBUTES *);
HANDLE W32API CreateNamedPipeW(const WCHAR *, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, SECURITY_ATTRIBUTES *);
BOOL W32API ConnectNamedPipe(HANDLE, OVERLAPPED *);
BOOL W32API DisconnectNamedPipe(HANDLE);
BOOL W32API WaitNamedPipeA(const char *, DWORD);
BOOL W32API WaitNamedPipeW(const WCHAR *, DWORD);
BOOL W32API CallNamedPipeA(const char *, void *, DWORD, void *, DWORD, DWORD *, DWORD);
BOOL W32API CallNamedPipeW(const WCHAR *, void *, DWORD, void *, DWORD, DWORD *, DWORD);
BOOL W32API TransactNamedPipe(HANDLE, void *, DWORD, void *, DWORD, DWORD *, OVERLAPPED *);
BOOL W32API PeekNamedPipe(HANDLE, void *, DWORD, DWORD *, DWORD *, DWORD *);
BOOL W32API GetNamedPipeInfo(HANDLE, DWORD *, DWORD *, DWORD *, DWORD *);
BOOL W32API GetNamedPipeHandleStateA(HANDLE, DWORD *, DWORD *, DWORD *, DWORD *, char *, DWORD);
BOOL W32API SetNamedPipeHandleState(HANDLE, DWORD *, DWORD *, DWORD *);
BOOL W32API CancelIo(HANDLE);
BOOL W32API GetOverlappedResult(HANDLE, OVERLAPPED *, DWORD *, BOOL);
BOOL W32API FlushFileBuffers(HANDLE);

/* --- host model of the kernel32 core the layer calls ----------------- */
static _Thread_local DWORD last_error;
DWORD W32API GetLastError(void) { return last_error; }
void W32API SetLastError(DWORD e) { last_error = e; }
int k32_status(int32_t s) { if (!s) return 1; SetLastError(87); return 0; }
int32_t w32_ciuki_call(void *record, uint32_t bytes) { (void)record; (void)bytes; return -38; }
void *k32_alloc(DWORD n) { return calloc(1, n); }
void k32_free(void *p, DWORD n) { (void)n; free(p); }
static DWORD tick_fake_ms;   /* fx-followups8 round 2: when non-zero GetTickCount runs this model clock (advanced by Sleep) */
DWORD W32API GetTickCount(void) {
  if (tick_fake_ms) return tick_fake_ms;
  struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
  return (DWORD)(t.tv_sec * 1000UL + t.tv_nsec / 1000000UL);
}
static unsigned tick_sleeps;
void W32API Sleep(DWORD ms) {
  if (tick_fake_ms) { tick_sleeps++; tick_fake_ms += ms * 40; return; }   /* a loaded machine: each turn costs 40 ms */
  struct timespec t = { ms / 1000, (long)(ms % 1000) * 1000000L }; nanosleep(&t, 0);
}
struct event { int magic, manual, set; pthread_mutex_t m; pthread_cond_t c; };
#define EVENT_MAGIC 0x45564e54
HANDLE W32API CreateEventA(SECURITY_ATTRIBUTES *sa, BOOL manual, BOOL initial, const char *name) {
  (void)sa; (void)name;
  struct event *e = calloc(1, sizeof(*e));
  e->magic = EVENT_MAGIC; e->manual = manual; e->set = initial;
  pthread_mutex_init(&e->m, 0); pthread_cond_init(&e->c, 0);
  return e;
}
static struct event *event_of(HANDLE h) { struct event *e = h; CHECK(e && e->magic == EVENT_MAGIC); return e; }
BOOL W32API SetEvent(HANDLE h) { struct event *e = event_of(h); pthread_mutex_lock(&e->m); e->set = 1; pthread_cond_broadcast(&e->c); pthread_mutex_unlock(&e->m); return 1; }
BOOL W32API ResetEvent(HANDLE h) { struct event *e = event_of(h); pthread_mutex_lock(&e->m); e->set = 0; pthread_mutex_unlock(&e->m); return 1; }
static int event_set(HANDLE h) { struct event *e = event_of(h); pthread_mutex_lock(&e->m); int s = e->set; pthread_mutex_unlock(&e->m); return s; }
DWORD W32API WaitForSingleObject(HANDLE h, DWORD ms) {
  struct event *e = event_of(h);
  struct timespec until; clock_gettime(CLOCK_REALTIME, &until);
  until.tv_sec += ms / 1000; until.tv_nsec += (long)(ms % 1000) * 1000000L;
  if (until.tv_nsec >= 1000000000L) { until.tv_sec++; until.tv_nsec -= 1000000000L; }
  pthread_mutex_lock(&e->m);
  while (!e->set) {
    if (ms == 0xffffffffu) pthread_cond_wait(&e->c, &e->m);
    else if (pthread_cond_timedwait(&e->c, &e->m, &until)) { pthread_mutex_unlock(&e->m); return 258; }
  }
  if (!e->manual) e->set = 0;
  pthread_mutex_unlock(&e->m);
  return 0;
}
static void event_free(HANDLE h) { struct event *e = event_of(h); pthread_mutex_destroy(&e->m); pthread_cond_destroy(&e->c); e->magic = 0; free(e); }
static pthread_mutex_t threads_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t threads_done = PTHREAD_COND_INITIALIZER;
static unsigned live_threads, started_threads;
struct start { DWORD(W32API *fn)(void *); void *arg; };
static void *trampoline(void *p) {
  struct start s = *(struct start *)p; free(p);
  s.fn(s.arg);
  pthread_mutex_lock(&threads_lock); live_threads--; pthread_cond_broadcast(&threads_done); pthread_mutex_unlock(&threads_lock);
  return 0;
}
#define THREAD_HANDLE ((HANDLE)(uintptr_t)0x7000)
/* fx-oopcom: ExitProcess's DLL detach (ntdll RtlDllShutdownInProgress). */
static volatile int shutting_down;
BOOLEAN W32API RtlDllShutdownInProgress(void) { return (BOOLEAN)shutting_down; }
HANDLE W32API CreateThread(SECURITY_ATTRIBUTES *sa, DWORD stack, DWORD(W32API *fn)(void *), void *arg, DWORD flags, DWORD *tid) {
  (void)sa; (void)stack; (void)flags;
  struct start *s = malloc(sizeof(*s)); s->fn = fn; s->arg = arg;
  pthread_attr_t attr; pthread_attr_init(&attr); pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
  pthread_mutex_lock(&threads_lock); live_threads++; started_threads++; pthread_mutex_unlock(&threads_lock);
  pthread_t t; CHECK(!pthread_create(&t, &attr, trampoline, s)); pthread_attr_destroy(&attr);
  if (tid) *tid = 99;
  return THREAD_HANDLE;
}
BOOL W32API CloseHandle(HANDLE h) {
  if (h == THREAD_HANDLE) return 1;
  if (k32_native_std(h) >= 0) return k32_native_close(h);
  SetLastError(6);
  return 0;
}
static void join_workers(void) {
  pthread_mutex_lock(&threads_lock);
  while (live_threads) pthread_cond_wait(&threads_done, &threads_lock);
  pthread_mutex_unlock(&threads_lock);
}

extern DWORD k32_npipe_shutdown_ms;   /* fx-followups8: npipe.c's bound on an overlapped call during DLL detach */
/* --- tests ----------------------------------------------------------- */
#define DUPLEX 3u
#define MSG (4u | 2u) /* PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE */
#define OVL 0x40000000u
#define RW 0xc0000000u
static const char *NAME = "\\\\.\\pipe\\Ciuki\\Test";
static void expect_error(BOOL ok, DWORD error) { CHECK(!ok); CHECK(GetLastError() == error); }

static void parameters(void) {
  SetLastError(0);
  CHECK(CreateNamedPipeA(0, DUPLEX, 0, 1, 0, 0, 0, 0) == K32_INVALID && GetLastError() == 3);
  CHECK(CreateNamedPipeA("not a named pipe", DUPLEX, 0, 1, 0, 0, 0, 0) == K32_INVALID && GetLastError() == 123);
  CHECK(CreateNamedPipeA("\\\\.\\pipe\\", DUPLEX, 0, 1, 0, 0, 0, 0) == K32_INVALID && GetLastError() == 123);
  CHECK(CreateNamedPipeA(NAME, DUPLEX, 2, 1, 0, 0, 0, 0) == K32_INVALID && GetLastError() == 87);   /* message read on byte pipe */
  CHECK(CreateNamedPipeA(NAME, DUPLEX, 0, 0, 0, 0, 0, 0) == K32_INVALID && GetLastError() == 87);
  CHECK(CreateNamedPipeA(NAME, DUPLEX, 0, 256, 0, 0, 0, 0) == K32_INVALID && GetLastError() == 87);
  CHECK(CreateNamedPipeA(NAME, 0, 0, 1, 0, 0, 0, 0) == K32_INVALID && GetLastError() == 87);
  CHECK(CreateFileA(NAME, RW, 0, 0, 3, 0, 0) == K32_INVALID && GetLastError() == 2);
  expect_error(WaitNamedPipeA(NAME, 0), 2);
  DWORD read = 7; char out[8];
  expect_error(CallNamedPipeA(NAME, "x", 1, out, sizeof(out), &read, 10), 2);
  /* Instances, first-instance flag, busy servers, inheritance. */
  SECURITY_ATTRIBUTES inherit = { sizeof(inherit), 0, 1 };
  HANDLE a = CreateNamedPipeA(NAME, DUPLEX, 0, 2, 64, 64, 0, &inherit);
  CHECK(a != K32_INVALID && npg_cloexec(k32_native_std(a)) == 0);
  CHECK(CreateNamedPipeA("//./PIPE/ciuki/test", DUPLEX | 0x80000u, 0, 2, 0, 0, 0, 0) == K32_INVALID && GetLastError() == 5);
  CHECK(CreateNamedPipeA(NAME, 1, 0, 2, 0, 0, 0, 0) == K32_INVALID && GetLastError() == 5);     /* other access */
  /* Wine pipe.c test_CreateNamedPipe_instances_must_match: other type, maximum and sizes are accepted. */
  HANDLE b = CreateNamedPipeA(NAME, DUPLEX, 4, 3, 102, 24, 1234, 0);
  CHECK(b != K32_INVALID && npg_cloexec(k32_native_std(b)) == 1);
  CHECK(CreateNamedPipeA(NAME, DUPLEX, 0, 2, 0, 0, 0, 0) == K32_INVALID && GetLastError() == 231);
  CHECK(WaitNamedPipeA(NAME, 0));
  HANDLE c1 = CreateFileA(NAME, RW, 0, 0, 3, 0, 0), c2 = CreateFileA(NAME, 0x80000000u, 0, 0, 3, 0, 0);
  CHECK(c1 != K32_INVALID && c2 != K32_INVALID);
  CHECK(CreateFileA(NAME, RW, 0, 0, 3, 0, 0) == K32_INVALID && GetLastError() == 231);
  expect_error(WaitNamedPipeA(NAME, 20), 121);
  expect_error(ConnectNamedPipe(a, 0), 535);
  DWORD flags, out_size, in_size, instances, state;
  CHECK(GetNamedPipeInfo(a, &flags, &out_size, &in_size, &instances) && flags == 1 && out_size == 64 && in_size == 64 && instances == 2);
  CHECK(GetNamedPipeInfo(c1, &flags, 0, 0, 0) && flags == 0);
  CHECK(GetNamedPipeHandleStateA(a, &state, &instances, 0, 0, 0, 0) && state == 0 && instances == 2);
  DWORD mode = 2; expect_error(SetNamedPipeHandleState(c1, &mode, 0, 0), 87);   /* byte-type pipe */
  mode = 0x10; expect_error(SetNamedPipeHandleState(c1, &mode, 0, 0), 87);
  DWORD n; expect_error(WriteFile(c2, "x", 1, &n, 0), 5);                        /* opened for reading */
  CHECK(WriteFile(c1, "hello", 5, &n, 0) && n == 5);
  char buffer[16] = {0}; DWORD avail, left;
  CHECK(PeekNamedPipe(a, buffer, 2, &n, &avail, &left) && n == 2 && avail == 5 && left == 0 && !memcmp(buffer, "he", 2));
  CHECK(ReadFile(a, buffer, sizeof(buffer), &n, 0) && n == 5 && !memcmp(buffer, "hello", 5));
  /* Closing the client: ERROR_BROKEN_PIPE, then ERROR_NO_DATA until disconnected. */
  CHECK(CloseHandle(c1));
  expect_error(ReadFile(a, buffer, 1, &n, 0), 109);
  expect_error(WriteFile(a, "x", 1, &n, 0), 232);
  expect_error(ConnectNamedPipe(a, 0), 232);
  expect_error(PeekNamedPipe(a, 0, 0, 0, &avail, 0), 109);
  CHECK(DisconnectNamedPipe(a));
  expect_error(DisconnectNamedPipe(a), 233);
  expect_error(ReadFile(a, buffer, 1, &n, 0), 233);
  expect_error(DisconnectNamedPipe(c2), 1);                     /* client end: ERROR_INVALID_FUNCTION */
  /* PIPE_NOWAIT: success once after a disconnection, then listening; reads see ERROR_NO_DATA. */
  mode = 1; CHECK(SetNamedPipeHandleState(a, &mode, 0, 0));
  CHECK(ConnectNamedPipe(a, 0));
  expect_error(ConnectNamedPipe(a, 0), 536);
  expect_error(ReadFile(a, buffer, 1, &n, 0), 536);
  HANDLE c3 = CreateFileA("\\\\.\\PIPE\\ciuki\\TEST", RW, 0, 0, 3, 0, 0);
  CHECK(c3 != K32_INVALID);
  expect_error(ReadFile(a, buffer, 1, &n, 0), 232);
  CHECK(CloseHandle(c3) && CloseHandle(c2) && CloseHandle(a) && CloseHandle(b));
  CHECK(CreateFileA(NAME, RW, 0, 0, 3, 0, 0) == K32_INVALID && GetLastError() == 2);
  /* Directions: an inbound pipe refuses a reading client and a writing server. */
  HANDLE in = CreateNamedPipeA(NAME, 1, 0, 1, 0, 0, 0, 0);
  CHECK(in != K32_INVALID);
  CHECK(CreateFileA(NAME, RW, 0, 0, 3, 0, 0) == K32_INVALID && GetLastError() == 5);
  HANDLE w = CreateFileA(NAME, 0x40000000u, 0, 0, 3, 0, 0);
  CHECK(w != K32_INVALID);
  expect_error(WriteFile(in, "x", 1, &n, 0), 5);
  CHECK(CloseHandle(w) && CloseHandle(in));
  CHECK(!npg_live_ends && !npg_open_fds());
  puts("PASS kernel32 npipe parameters, instances, busy/missing names, info/state, close/disconnect/nowait states, directions");
}

static DWORD W32API transact_client(void *p) {
  (void)p;
  CHECK(WaitNamedPipeA(NAME, 0xffffffffu));
  HANDLE h = CreateFileA(NAME, RW, 0, 0, 3, 0, 0);
  CHECK(h != K32_INVALID);
  DWORD mode = 2, n; char reply[8] = {0};
  CHECK(SetNamedPipeHandleState(h, &mode, 0, 0));
  CHECK(TransactNamedPipe(h, "ping", 4, reply, sizeof(reply), &n, 0) && n == 4 && !memcmp(reply, "pong", 4));
  /* A reply longer than the buffer: ERROR_MORE_DATA, the rest stays queued. */
  expect_error(TransactNamedPipe(h, "long", 4, reply, 3, &n, 0), 234);
  CHECK(n == 3 && !memcmp(reply, "abc", 3));
  expect_error(TransactNamedPipe(h, "x", 1, reply, sizeof(reply), &n, 0), 231);   /* unread data */
  CHECK(ReadFile(h, reply, sizeof(reply), &n, 0) && n == 3 && !memcmp(reply, "def", 3));
  CHECK(CloseHandle(h));
  return 0;
}
static DWORD W32API call_server(void *p) {
  HANDLE s = p; char request[16]; DWORD n;
  for (int i = 0; i < 2; i++) {
    CHECK(ConnectNamedPipe(s, 0) || GetLastError() == 535);
    CHECK(ReadFile(s, request, sizeof(request), &n, 0) && n == 1);
    CHECK(WriteFile(s, i ? "wide" : "answer", i ? 4 : 6, &n, 0));
    CHECK(FlushFileBuffers(s));
    CHECK(DisconnectNamedPipe(s));
  }
  return 0;
}
static void transactions(void) {
  HANDLE s = CreateNamedPipeA(NAME, DUPLEX, MSG, 1, 512, 512, 0, 0);
  CHECK(s != K32_INVALID);
  DWORD flags, n, avail, left;
  CHECK(GetNamedPipeInfo(s, &flags, 0, 0, 0) && flags == 5);   /* PIPE_SERVER_END | PIPE_TYPE_MESSAGE */
  CreateThread(0, 0, transact_client, 0, 0, 0);
  CHECK(ConnectNamedPipe(s, 0) || GetLastError() == 535);
  char buffer[16];
  CHECK(ReadFile(s, buffer, sizeof(buffer), &n, 0) && n == 4 && !memcmp(buffer, "ping", 4));
  CHECK(WriteFile(s, "pong", 4, &n, 0));
  expect_error(ReadFile(s, buffer, 2, &n, 0), 234);
  CHECK(n == 2 && !memcmp(buffer, "lo", 2));
  CHECK(ReadFile(s, buffer, sizeof(buffer), &n, 0) && n == 2 && !memcmp(buffer, "ng", 2));
  CHECK(WriteFile(s, "abcdef", 6, &n, 0));
  join_workers();
  /* The refused transaction never sent "x": only the end of the pipe follows. */
  CHECK(PeekNamedPipe(s, buffer, sizeof(buffer), &n, &avail, &left) || GetLastError() == 109);
  expect_error(ReadFile(s, buffer, 1, &n, 0), 109);
  CHECK(DisconnectNamedPipe(s));
  /* CallNamedPipe against a serving thread, ANSI and wide. */
  CreateThread(0, 0, call_server, s, 0, 0);
  char out[16] = {0};
  CHECK(CallNamedPipeA(NAME, "q", 1, out, sizeof(out), &n, 1000) && n == 6 && !memcmp(out, "answer", 6));
  WCHAR wide[64]; unsigned i = 0;
  for (; NAME[i]; i++) wide[i] = (uint8_t)NAME[i];
  wide[i] = 0;
  CHECK(WaitNamedPipeW(wide, 1000));
  CHECK(CallNamedPipeW(wide, "w", 1, out, sizeof(out), &n, 1000) && n == 4 && !memcmp(out, "wide", 4));
  join_workers();
  CHECK(CloseHandle(s));
  HANDLE ws = CreateNamedPipeW(wide, DUPLEX, 0, 1, 0, 0, 0, 0);
  CHECK(ws != K32_INVALID && CloseHandle(ws));
  CHECK(!npg_live_ends && !npg_open_fds());
  puts("PASS kernel32 npipe TransactNamedPipe, CallNamedPipe A/W, message mode, ERROR_MORE_DATA, FlushFileBuffers");
}

static void overlapped(void) {
  HANDLE s = CreateNamedPipeA(NAME, DUPLEX | OVL, MSG, 1, 512, 512, 0, 0);
  CHECK(s != K32_INVALID);
  HANDLE event = CreateEventA(0, 1, 1, 0);
  OVERLAPPED ov; memset(&ov, 0, sizeof(ov)); ov.event = event;
  DWORD n = 77;
  expect_error(ConnectNamedPipe(s, &ov), 997);
  CHECK(ov.internal == 0x103 && !event_set(event));       /* reset at the start, as Windows does */
  expect_error(GetOverlappedResult(s, &ov, &n, 0), 996);
  HANDLE c = CreateFileA(NAME, RW, 0, 0, 3, OVL, 0);
  CHECK(c != K32_INVALID);
  CHECK(WaitForSingleObject(event, 2000) == 0);
  CHECK(GetOverlappedResult(s, &ov, &n, 1) && n == 0);
  /* Already connected: ERROR_PIPE_CONNECTED, Internal untouched, event not set. */
  ResetEvent(event);
  expect_error(ConnectNamedPipe(s, &ov), 535);
  CHECK(ov.internal == 0x103 && !event_set(event));
  /* A pending read completes when data arrives. */
  char buffer[16] = {0};
  memset(&ov, 0, sizeof(ov)); ov.event = event;
  expect_error(ReadFile(s, buffer, sizeof(buffer), &n, &ov), 997);
  DWORD mode = 2; CHECK(SetNamedPipeHandleState(c, &mode, 0, 0));
  OVERLAPPED wov; memset(&wov, 0, sizeof(wov));
  CHECK(WriteFile(c, "overlap", 7, &n, &wov) && n == 7 && wov.internal == 0 && wov.internal_high == 7);   /* completed at once */
  CHECK(GetOverlappedResult(s, &ov, &n, 1) && n == 7 && !memcmp(buffer, "overlap", 7) && event_set(event));
  /* Completing at once: TRUE, the event set, the OVERLAPPED filled. */
  CHECK(WriteFile(c, "now", 3, &n, 0));
  ResetEvent(event); memset(&ov, 0, sizeof(ov)); ov.event = event;
  CHECK(ReadFile(s, buffer, sizeof(buffer), &n, &ov) && n == 3 && event_set(event) && ov.internal_high == 3);
  /* A pending read of a longer message: ERROR_MORE_DATA through GetOverlappedResult. */
  memset(&ov, 0, sizeof(ov)); ov.event = event;
  expect_error(ReadFile(s, buffer, 4, &n, &ov), 997);
  CHECK(WriteFile(c, "0123456789", 10, &n, 0));
  expect_error(GetOverlappedResult(s, &ov, &n, 1), 234);
  CHECK(n == 4 && !memcmp(buffer, "0123", 4) && ov.internal == 0x80000005u);
  CHECK(ReadFile(s, buffer, sizeof(buffer), &n, 0) && n == 6);
  /* CancelIo aborts a pending read; closing the handle aborts another. */
  memset(&ov, 0, sizeof(ov)); ov.event = event;
  expect_error(ReadFile(s, buffer, sizeof(buffer), &n, &ov), 997);
  CHECK(CancelIo(s));
  expect_error(GetOverlappedResult(s, &ov, &n, 1), 995);
  OVERLAPPED cov; memset(&cov, 0, sizeof(cov)); HANDLE cevent = CreateEventA(0, 1, 0, 0); cov.event = cevent;
  expect_error(ReadFile(c, buffer, sizeof(buffer), &n, &cov), 997);
  /* An overlapped transaction: the request goes out, the reply is pending. */
  CHECK(CloseHandle(c));
  CHECK(WaitForSingleObject(cevent, 2000) == 0 && cov.internal == (0xc0070000u | 995));
  expect_error(ReadFile(s, buffer, sizeof(buffer), &n, 0), 109);
  CHECK(DisconnectNamedPipe(s));
  memset(&ov, 0, sizeof(ov)); ov.event = event;
  expect_error(ConnectNamedPipe(s, &ov), 997);
  c = CreateFileA(NAME, RW, 0, 0, 3, OVL, 0);
  CHECK(c != K32_INVALID && GetOverlappedResult(s, &ov, &n, 1));
  mode = 2; CHECK(SetNamedPipeHandleState(c, &mode, 0, 0));
  OVERLAPPED tov; memset(&tov, 0, sizeof(tov)); tov.event = cevent;
  char reply[8] = {0};
  expect_error(TransactNamedPipe(c, "req", 3, reply, sizeof(reply), &n, &tov), 997);
  CHECK(ReadFile(s, buffer, sizeof(buffer), &n, 0) && n == 3 && !memcmp(buffer, "req", 3));
  CHECK(WriteFile(s, "rep", 3, &n, 0));
  CHECK(GetOverlappedResult(c, &tov, &n, 1) && n == 3 && !memcmp(reply, "rep", 3));
  /* An OVERLAPPED on a handle opened without FILE_FLAG_OVERLAPPED completes synchronously. */
  HANDLE plain_s = CreateNamedPipeA("\\\\.\\pipe\\plain", DUPLEX, 0, 1, 0, 0, 0, 0);
  HANDLE plain_c = CreateFileA("\\\\.\\pipe\\plain", RW, 0, 0, 3, 0, 0);
  CHECK(plain_s != K32_INVALID && plain_c != K32_INVALID && WriteFile(plain_c, "sync", 4, &n, 0));
  ResetEvent(event); memset(&ov, 0, sizeof(ov)); ov.event = event;
  CHECK(ReadFile(plain_s, buffer, sizeof(buffer), &n, &ov) && n == 4 && event_set(event) && ov.internal == 0);
  CHECK(CloseHandle(plain_c) && CloseHandle(plain_s));
  CHECK(CloseHandle(c) && CloseHandle(s));
  join_workers();
  event_free(event); event_free(cevent);
  CHECK(!npg_live_ends && !npg_open_fds());
  puts("PASS kernel32 npipe overlapped connect/read/write/transact with events, GetOverlappedResult, CancelIo, CloseHandle cancellation");
}

/* fx-oopcom: during ExitProcess's DLL detach (the loader lock held, the
 * other threads gone) an overlapped operation that would pend is performed
 * by the calling thread and completes synchronously; no worker thread is
 * created (it would wait for the loader lock in its DLL_THREAD_ATTACH).
 * A listen is aborted. This is combase's detach revoking its class
 * registrations at RPCSS through the ncalrpc pipe. */
static HANDLE peer_pipe;
static void *peer_echo(void *p) {
  (void)p;
  struct timespec wait = {0, 50000000L}; nanosleep(&wait, 0);   /* the caller is blocked by now */
  char request[8]; DWORD n = 0;
  CHECK(ReadFile(peer_pipe, request, sizeof(request), &n, 0) && n == 3 && !memcmp(request, "req", 3));
  CHECK(WriteFile(peer_pipe, "rep", 3, &n, 0) && n == 3);
  return 0;
}
static void *peer_write(void *p) {
  (void)p;
  struct timespec wait = {0, 50000000L}; nanosleep(&wait, 0);
  DWORD n = 0; CHECK(WriteFile(peer_pipe, "late", 4, &n, 0) && n == 4);
  return 0;
}
static void shutdown_io(void) {
  HANDLE s = CreateNamedPipeA(NAME, DUPLEX | OVL, MSG, 2, 512, 512, 0, 0);
  CHECK(s != K32_INVALID);
  HANDLE event = CreateEventA(0, 1, 0, 0);
  OVERLAPPED ov; memset(&ov, 0, sizeof(ov)); ov.event = event;
  expect_error(ConnectNamedPipe(s, &ov), 997);
  HANDLE c = CreateFileA(NAME, RW, 0, 0, 3, OVL, 0);
  DWORD n = 0, mode = 2;
  CHECK(c != K32_INVALID && GetOverlappedResult(s, &ov, &n, 1) && SetNamedPipeHandleState(c, &mode, 0, 0));
  join_workers();
  unsigned before = started_threads;
  shutting_down = 1;
  /* A transaction whose reply comes later: the caller waits for it. */
  peer_pipe = s; pthread_t peer; CHECK(!pthread_create(&peer, 0, peer_echo, 0));
  char reply[8] = {0};
  OVERLAPPED tov; memset(&tov, 0, sizeof(tov)); tov.event = event; ResetEvent(event);
  CHECK(TransactNamedPipe(c, "req", 3, reply, sizeof(reply), &n, &tov) && n == 3 && !memcmp(reply, "rep", 3));
  CHECK(tov.internal == 0 && tov.internal_high == 3 && event_set(event));
  CHECK(!pthread_join(peer, 0));
  /* A read whose data comes later. */
  peer_pipe = c; CHECK(!pthread_create(&peer, 0, peer_write, 0));
  char buffer[8] = {0};
  memset(&ov, 0, sizeof(ov)); ov.event = event; ResetEvent(event);
  CHECK(ReadFile(s, buffer, sizeof(buffer), &n, &ov) && n == 4 && !memcmp(buffer, "late", 4) && event_set(event));
  CHECK(GetOverlappedResult(s, &ov, &n, 0) && n == 4);
  CHECK(!pthread_join(peer, 0));
  /* fx-followups8 (fx-oopcom review finding 5): a peer that does not answer inside the bound leaves the call
   * pending, as the timed wait of a detaching DLL saw it before: no unbounded wait, no worker, and nothing is
   * consumed or sent twice. */
  k32_npipe_shutdown_ms = 120;
  struct timespec t0, t1;
  memset(&ov, 0, sizeof(ov)); ov.event = event; ResetEvent(event);
  clock_gettime(CLOCK_MONOTONIC, &t0);
  expect_error(ReadFile(s, buffer, sizeof(buffer), &n, &ov), 997);
  clock_gettime(CLOCK_MONOTONIC, &t1);
  long waited_ms = (t1.tv_sec - t0.tv_sec) * 1000L + (t1.tv_nsec - t0.tv_nsec) / 1000000L;
  CHECK(waited_ms >= 100 && waited_ms < 1500);
  CHECK(ov.internal == 0x103 && !event_set(event) && WaitForSingleObject(event, 20) == 258);   /* STATUS_PENDING, a timed wait times out */
  CHECK(WriteFile(c, "next", 4, &n, 0) && n == 4);
  memset(&ov, 0, sizeof(ov)); ov.event = event; ResetEvent(event);
  CHECK(ReadFile(s, buffer, sizeof(buffer), &n, &ov) && n == 4 && !memcmp(buffer, "next", 4));   /* nothing was consumed */
  OVERLAPPED unanswered; memset(&unanswered, 0, sizeof(unanswered)); unanswered.event = event; ResetEvent(event);
  expect_error(TransactNamedPipe(c, "req2", 4, reply, sizeof(reply), &n, &unanswered), 997);
  CHECK(unanswered.internal == 0x103 && !event_set(event));
  {
    DWORD available = 0, left = 0;
    CHECK(PeekNamedPipe(s, buffer, sizeof(buffer), &n, &available, &left) && n == 4 && available == 4 && !memcmp(buffer, "req2", 4));
    CHECK(ReadFile(s, buffer, sizeof(buffer), &n, 0) && n == 4);
    CHECK(PeekNamedPipe(s, buffer, sizeof(buffer), &n, &available, &left) && available == 0);     /* the request went out once */
  }
  {
    /* Round 2 (review F3): the bound is milliseconds of the tick clock, not loop turns. A model clock where every
     * Sleep(1) turn costs 40 ms gives up after about bound/40 turns (a turn count of 120 would have waited 4.8 s),
     * and the difference is unsigned, so a bound that spans the wrap of the 32-bit tick still holds. */
    DWORD starts[2] = { 1000, 0xFFFFFFC0u };
    for (int i = 0; i < 2; i++) {
      tick_fake_ms = starts[i]; tick_sleeps = 0;
      memset(&ov, 0, sizeof(ov)); ov.event = event; ResetEvent(event);
      expect_error(ReadFile(s, buffer, sizeof(buffer), &n, &ov), 997);
      DWORD spent = tick_fake_ms - starts[i];
      CHECK(tick_sleeps >= 2 && tick_sleeps <= 4 && spent >= 120 && spent < 120 + 40 + 1);
      CHECK(ov.internal == 0x103 && !event_set(event));
    }
    tick_fake_ms = 0;
  }
  k32_npipe_shutdown_ms = 2000;
  /* A listen on a free instance: aborted at once. */
  HANDLE second = CreateNamedPipeA(NAME, DUPLEX | OVL, MSG, 2, 512, 512, 0, 0);
  CHECK(second != K32_INVALID);
  memset(&ov, 0, sizeof(ov)); ov.event = event; ResetEvent(event);
  expect_error(ConnectNamedPipe(second, &ov), 995);
  CHECK(ov.internal == (0xc0070000u | 995) && event_set(event));
  CHECK(started_threads == before);
  shutting_down = 0;
  CHECK(CloseHandle(second) && CloseHandle(c) && CloseHandle(s));
  join_workers();
  event_free(event);
  CHECK(!npg_live_ends && !npg_open_fds());
  puts("PASS fx-oopcom kernel32 npipe during DLL detach: transact, read and listen complete on the caller, no worker thread");
  puts("PASS fx-followups8 kernel32 npipe during DLL detach: a peer silent past the bound leaves the call pending, nothing consumed or sent twice, bound counted in tick-clock milliseconds across the wrap");
}

int main(void) {
  parameters();
  transactions();
  overlapped();
  shutdown_io();
  join_workers();
  printf("PASS kernel32 npipe workers=%u\n", started_threads);
  return 0;
}
