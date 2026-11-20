/* fx-gap61 w32r3: the production kernel32 mailslot layer (mailslot.c, files.c)
 * over the call-105 model (mailslot_gate.c), with real threads, and the
 * FindFirstChangeNotification client (notify.c) over a model of the file
 * service's W32_F_WATCH / W32_F_WATCH_NEXT. Expected values follow the
 * Platform SDK (January 1999) CreateMailslot, GetMailslotInfo,
 * SetMailslotInfo and Wine 10.0 dlls/kernel32/tests/mailslot.c: names,
 * message boundaries, ReadFile with a small buffer and with timeouts,
 * GetMailslotInfo fields, OVERLAPPED completion, remote names, CloseHandle
 * cancelling a blocked read, sharing. Built -m32 with ASan/UBSan and LSan.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/kernel32.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL line %d: %s (error %u)\n", __LINE__, #c, (unsigned)GetLastError()); abort(); } } while (0)
extern unsigned msg_live_ends;
extern int msg_cloexec(int32_t);
extern int k32_native_std(HANDLE);
extern BOOL k32_native_close(HANDLE);
extern BOOL k32_native_duplicate(HANDLE, HANDLE *, BOOL, DWORD);
HANDLE W32API CreateMailslotA(const char *, DWORD, DWORD, SECURITY_ATTRIBUTES *);
HANDLE W32API CreateMailslotW(const WCHAR *, DWORD, DWORD, SECURITY_ATTRIBUTES *);
BOOL W32API GetMailslotInfo(HANDLE, DWORD *, DWORD *, DWORD *, DWORD *);
BOOL W32API SetMailslotInfo(HANDLE, DWORD);
HANDLE W32API FindFirstChangeNotificationA(const char *, BOOL, DWORD);
HANDLE W32API FindFirstChangeNotificationW(const WCHAR *, BOOL, DWORD);
BOOL W32API FindNextChangeNotification(HANDLE);
BOOL W32API FindCloseChangeNotification(HANDLE);

/* --- host model of the kernel32 core the layers call ------------------ */
/* Link-only stand-ins (weak: wide.c grew entry points that npipe_unused.c does not list). */
DWORD W32API GetSystemDirectoryA(char *, DWORD) __attribute__((weak));
DWORD W32API GetSystemDirectoryA(char *p, DWORD n) { (void)p; (void)n; abort(); }
DWORD W32API GetWindowsDirectoryA(char *, DWORD) __attribute__((weak));
DWORD W32API GetWindowsDirectoryA(char *p, DWORD n) { (void)p; (void)n; abort(); }
DWORD W32API GetTempPathA(DWORD, char *) __attribute__((weak));
DWORD W32API GetTempPathA(DWORD n, char *p) { (void)p; (void)n; abort(); }

static _Thread_local DWORD last_error;
DWORD W32API GetLastError(void) { return last_error; }
void W32API SetLastError(DWORD e) { last_error = e; }
int k32_status(int32_t s) { if (!s) return 1; SetLastError(87); return 0; }
void *k32_alloc(DWORD n) { return calloc(1, n); }
void k32_free(void *p, DWORD n) { (void)n; free(p); }
void W32API Sleep(DWORD ms) { struct timespec t = { ms / 1000, (long)(ms % 1000) * 1000000L }; nanosleep(&t, 0); }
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
HANDLE W32API CreateThread(SECURITY_ATTRIBUTES *sa, DWORD stack, DWORD(W32API *fn)(void *), void *arg, DWORD flags, DWORD *tid) {
  (void)sa; (void)stack; (void)flags;
  struct start *s = malloc(sizeof(*s)); s->fn = fn; s->arg = arg;
  pthread_attr_t attr; pthread_attr_init(&attr); pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
  pthread_mutex_lock(&threads_lock); live_threads++; started_threads++; pthread_mutex_unlock(&threads_lock);
  pthread_t t; CHECK(!pthread_create(&t, &attr, trampoline, s)); pthread_attr_destroy(&attr);
  if (tid) *tid = 99;
  return THREAD_HANDLE;
}
static void join_workers(void) {
  pthread_mutex_lock(&threads_lock);
  while (live_threads) pthread_cond_wait(&threads_done, &threads_lock);
  pthread_mutex_unlock(&threads_lock);
}
/* The watch objects of the file-service model are events. */
static unsigned watches_live, last_filter, last_subtree;
static void *live_watch[8];   /* the model's change objects, by handle value */
BOOL W32API CloseHandle(HANDLE h) {
  if (h == THREAD_HANDLE) return 1;
  if (k32_native_std(h) >= 0) return k32_native_close(h);
  for (unsigned i = 0; i < 8; i++) if (live_watch[i] == h) live_watch[i] = 0;
  struct event *e = h;
  if (e && e->magic == EVENT_MAGIC) { watches_live--; pthread_mutex_destroy(&e->m); pthread_cond_destroy(&e->c); e->magic = 0; free(e); return 1; }
  SetLastError(6);
  return 0;
}
int32_t w32_ciuki_call(void *record, uint32_t bytes) {
  struct ciuki_w32_file_args *a = record;
  CHECK(bytes == sizeof(*a) && a->header.operation == W32_FILE);
  if (a->action == W32_F_WATCH) {
    const char *path = (const char *)(uintptr_t)a->path;
    last_filter = a->flags; last_subtree = a->low;
    if (!strcmp(path, "C:\\gone")) { a->error = 3; return 0; }
    if (!a->flags || (a->flags & ~0x17fu)) { a->error = 87; return 0; }
    HANDLE e = CreateEventA(0, 1, 0, 0);
    for (unsigned i = 0; i < 8; i++) if (!live_watch[i]) { live_watch[i] = e; break; }
    a->result = (uint32_t)(uintptr_t)e; watches_live++; return 0;
  }
  if (a->action == W32_F_WATCH_NEXT) {
    for (unsigned i = 0; i < 8; i++)
      if (live_watch[i] && live_watch[i] == (void *)(uintptr_t)a->handle) { ResetEvent(live_watch[i]); return 0; }
    a->error = 6; return 0;
  }
  a->error = 1; return 0;
}

/* --- tests ------------------------------------------------------------ */
#define SLOT "\\\\.\\mailslot\\Ciuki\\Test"
static void expect_error(BOOL ok, DWORD error) { CHECK(!ok); CHECK(GetLastError() == error); }
static void names_and_parameters(void) {
  SetLastError(0);
  CHECK(CreateMailslotA(0, 0, 0, 0) == K32_INVALID && GetLastError() == 3);
  CHECK(CreateMailslotA("not a mailslot", 0, 0, 0) == K32_INVALID && GetLastError() == 123);
  CHECK(CreateMailslotA("\\\\.\\mailslot\\", 0, 0, 0) == K32_INVALID && GetLastError() == 123);
  CHECK(CreateMailslotA("\\\\.\\pipe\\x", 0, 0, 0) == K32_INVALID && GetLastError() == 123);
  CHECK(CreateMailslotA("\\\\server\\mailslot\\x", 0, 0, 0) == K32_INVALID && GetLastError() == 123);   /* only local ones are created */
  char longname[300]; memset(longname, 'a', sizeof(longname)); longname[sizeof(longname) - 1] = 0;
  memcpy(longname, "\\\\.\\mailslot\\", 13);
  CHECK(CreateMailslotA(longname, 0, 0, 0) == K32_INVALID && GetLastError() == 206);
  HANDLE s = CreateMailslotA(SLOT, 0, 0, 0);
  CHECK(s != K32_INVALID && msg_cloexec(k32_native_std(s)) == 1);
  CHECK(CreateMailslotA("//./MAILSLOT/ciuki/test", 0, 0, 0) == K32_INVALID && GetLastError() == 183);   /* global, no case */
  /* CreateFile: the sharing rule, remote names, a missing mailslot. */
  CHECK(CreateFileA(SLOT, 0x40000000u, 0, 0, 3, 0x80, 0) == K32_INVALID && GetLastError() == 32);        /* no FILE_SHARE_READ */
  CHECK(CreateFileA("\\\\.\\mailslot\\absent", 0x40000000u, 1, 0, 3, 0x80, 0) == K32_INVALID && GetLastError() == 2);
  CHECK(CreateFileA("\\\\*\\mailslot\\Ciuki\\Test", 0x40000000u, 1, 0, 3, 0x80, 0) == K32_INVALID && GetLastError() == 53);
  CHECK(CreateFileA("\\\\DOMAIN\\mailslot\\Ciuki\\Test", 0x40000000u, 1, 0, 3, 0x80, 0) == K32_INVALID && GetLastError() == 53);
  SECURITY_ATTRIBUTES inherit = { sizeof(inherit), 0, 1 };
  HANDLE w = CreateFileA("\\\\.\\MAILSLOT\\ciuki\\test", 0x40000000u, 1, &inherit, 3, 0x80, 0);
  CHECK(w != K32_INVALID && msg_cloexec(k32_native_std(w)) == 0);
  HANDLE w2 = CreateFileA("//./mailslot/Ciuki/Test", 0x40000000u, 3, 0, 3, 0x80, 0);                      /* either slash */
  CHECK(w2 != K32_INVALID && msg_cloexec(k32_native_std(w2)) == 1);
  /* Wide names go through the same code. */
  static const WCHAR wide[] = { '\\','\\','.','\\','m','a','i','l','s','l','o','t','\\','w','i','d','e',0 };
  HANDLE ws = CreateMailslotW(wide, 8, 100, 0);
  CHECK(ws != K32_INVALID);
  DWORD max, next, count, timeout;
  CHECK(GetMailslotInfo(ws, &max, &next, &count, &timeout) && max == 8 && next == 0xffffffffu && count == 0 && timeout == 100);
  CHECK(CloseHandle(ws));
  /* GetMailslotInfo/SetMailslotInfo reject other handles (Wine: not a mailslot). */
  expect_error(GetMailslotInfo(K32_INVALID, 0, 0, 0, 0), 6);
  expect_error(SetMailslotInfo((HANDLE)(uintptr_t)0x1234, 5), 6);
  expect_error(GetMailslotInfo(w, 0, 0, 0, 0), 87);              /* a client end carries no information */
  CHECK(CloseHandle(w) && CloseHandle(w2) && CloseHandle(s));
  CHECK(!msg_live_ends);
  puts("PASS kernel32 mailslot names, parameters, sharing, remote names, wide names, handle kinds");
}
static void messages(void) {
  HANDLE s = CreateMailslotA(SLOT, 0, 0, 0);
  CHECK(s != K32_INVALID);
  HANDLE w = CreateFileA(SLOT, 0x40000000u, 1, 0, 3, 0x80, 0);
  CHECK(w != K32_INVALID);
  DWORD n, max, next, count, timeout; char buffer[16];
  CHECK(!WriteFile(w, "x", 1, 0, 0) && GetLastError() == 87);      /* no result pointer and no OVERLAPPED */
  expect_error(ReadFile(s, buffer, sizeof(buffer), &n, 0), 121);   /* timeout 0, empty: ERROR_SEM_TIMEOUT */
  CHECK(WriteFile(w, "one", 3, &n, 0) && n == 3 && WriteFile(w, "", 0, &n, 0) && n == 0 && WriteFile(w, "three", 5, &n, 0) && n == 5);
  CHECK(GetMailslotInfo(s, &max, &next, &count, &timeout) && max == 0 && next == 3 && count == 3 && timeout == 0);
  expect_error(ReadFile(s, buffer, 2, &n, 0), 122);                /* ERROR_INSUFFICIENT_BUFFER, the message stays */
  CHECK(GetMailslotInfo(s, 0, &next, &count, 0) && next == 3 && count == 3);
  CHECK(ReadFile(s, buffer, sizeof(buffer), &n, 0) && n == 3 && !memcmp(buffer, "one", 3));
  CHECK(ReadFile(s, buffer, sizeof(buffer), &n, 0) && n == 0);     /* the empty message is a message */
  CHECK(ReadFile(s, buffer, 5, &n, 0) && n == 5 && !memcmp(buffer, "three", 5));
  /* The wrong end: a client cannot read, the server cannot write. */
  expect_error(ReadFile(w, buffer, 1, &n, 0), 87); expect_error(WriteFile(s, "x", 1, &n, 0), 87);
  /* SetMailslotInfo; the timeout is honoured. */
  CHECK(SetMailslotInfo(s, 60));
  CHECK(GetMailslotInfo(s, 0, 0, 0, &timeout) && timeout == 60);
  struct timespec a, b; clock_gettime(CLOCK_MONOTONIC, &a);
  expect_error(ReadFile(s, buffer, sizeof(buffer), &n, 0), 121);
  clock_gettime(CLOCK_MONOTONIC, &b);
  CHECK((b.tv_sec - a.tv_sec) * 1000 + (b.tv_nsec - a.tv_nsec) / 1000000 >= 55);
  /* OVERLAPPED: mailslot I/O is synchronous (no overlapped I/O on Windows 9x); the structure and its event get the result. */
  HANDLE event = CreateEventA(0, 1, 0, 0);
  OVERLAPPED ov = { 0, 0, 0, 0, event };
  CHECK(WriteFile(w, "ovl", 3, &n, &ov) && n == 3 && WaitForSingleObject(event, 0) == 0 && ov.internal == 0 && ov.internal_high == 3);
  ResetEvent(event);
  CHECK(ReadFile(s, buffer, sizeof(buffer), &n, &ov) && n == 3 && WaitForSingleObject(event, 0) == 0 && ov.internal_high == 3);
  ResetEvent(event);
  expect_error(ReadFile(s, buffer, 1, &n, &ov), 121);
  CHECK(WaitForSingleObject(event, 0) == 0 && (ov.internal & 0xffff0000u) == 0xc0070000u && (ov.internal & 0xffff) == 121);
  watches_live++; CloseHandle(event);
  /* The message maximum of the mailslot (the model refuses larger writes). */
  HANDLE small = CreateMailslotA("\\\\.\\mailslot\\small", 4, 0, 0);
  HANDLE sw = CreateFileA("\\\\.\\mailslot\\small", 0x40000000u, 1, 0, 3, 0x80, 0);
  CHECK(small != K32_INVALID && sw != K32_INVALID);
  expect_error(WriteFile(sw, "12345", 5, &n, 0), 87);
  CHECK(WriteFile(sw, "1234", 4, &n, 0) && n == 4);
  /* DuplicateHandle of a mailslot end keeps the kind (the descriptor is asked once). */
  HANDLE dup = 0;
  CHECK(k32_native_duplicate(small, &dup, 0, 0) && GetMailslotInfo(dup, &max, &next, &count, 0) && max == 4 && next == 4 && count == 1);
  CHECK(ReadFile(dup, buffer, 4, &n, 0) && n == 4);
  CHECK(CloseHandle(dup) && CloseHandle(small));
  expect_error(WriteFile(sw, "x", 1, &n, 0), 2);                   /* the mailslot is gone: ERROR_FILE_NOT_FOUND */
  CHECK(CloseHandle(sw) && CloseHandle(w) && CloseHandle(s));
  CHECK(!msg_live_ends);
  puts("PASS kernel32 mailslot messages: boundaries, small buffer, timeouts, info, OVERLAPPED, maximum, duplicate, vanished mailslot");
}
static HANDLE blocked_slot;
static DWORD blocked_error, blocked_result;
static DWORD W32API blocked_reader(void *p) {
  (void)p;
  char buffer[8]; DWORD n;
  blocked_result = ReadFile(blocked_slot, buffer, sizeof(buffer), &n, 0);
  blocked_error = GetLastError();
  if (blocked_result) blocked_error = n;
  return 0;
}
static void threads(void) {
  HANDLE s = CreateMailslotA("\\\\.\\mailslot\\blocking", 0, 0xffffffffu, 0);
  HANDLE w = CreateFileA("\\\\.\\mailslot\\blocking", 0x40000000u, 1, 0, 3, 0x80, 0);
  CHECK(s != K32_INVALID && w != K32_INVALID);
  /* MAILSLOT_WAIT_FOREVER: a reader blocks until another thread writes. */
  blocked_slot = s; CHECK(CreateThread(0, 0, blocked_reader, 0, 0, 0));
  Sleep(50);
  DWORD n; CHECK(WriteFile(w, "later", 5, &n, 0));
  join_workers();
  CHECK(blocked_result && blocked_error == 5);
  /* CloseHandle cancels a read blocked in another thread (ERROR_OPERATION_ABORTED). */
  CHECK(CreateThread(0, 0, blocked_reader, 0, 0, 0));
  Sleep(50);
  CHECK(CloseHandle(s));
  join_workers();
  CHECK(!blocked_result && blocked_error == 995);
  CHECK(CloseHandle(w));
  CHECK(!msg_live_ends);
  printf("PASS kernel32 mailslot threads: blocked read woken by a write, cancelled by CloseHandle (workers=%u)\n", started_threads);
}
static void change_notification(void) {
  SetLastError(0);
  CHECK(FindFirstChangeNotificationA(0, 0, 3) == K32_INVALID && GetLastError() == 3);
  CHECK(FindFirstChangeNotificationW(0, 0, 3) == K32_INVALID && GetLastError() == 3);
  expect_error(FindNextChangeNotification((HANDLE)(uintptr_t)0x1234) , 6);
  CHECK(FindFirstChangeNotificationA("C:\\gone", 0, 3) == K32_INVALID && GetLastError() == 3);
  CHECK(FindFirstChangeNotificationA("C:\\dir", 0, 0) == K32_INVALID && GetLastError() == 87);
  CHECK(FindFirstChangeNotificationA("C:\\dir", 0, 0x200) == K32_INVALID && GetLastError() == 87);
  HANDLE h = FindFirstChangeNotificationA("C:\\dir", 1, 0x1f);
  CHECK(h != K32_INVALID && last_filter == 0x1f && last_subtree == 1 && watches_live == 1);
  struct event *e = h;
  CHECK(WaitForSingleObject(h, 0) == 258);               /* not signalled until a change */
  SetEvent(h);                                           /* what the kernel's VFS hook does */
  CHECK(WaitForSingleObject(h, 100) == 0 && WaitForSingleObject(h, 0) == 0);   /* stays signalled */
  CHECK(FindNextChangeNotification(h) && WaitForSingleObject(h, 0) == 258 && e->magic == EVENT_MAGIC);   /* re-armed */
  static const WCHAR dir[] = { 'C', ':', '\\', 'd', 'i', 'r', 0 };
  HANDLE h2 = FindFirstChangeNotificationW(dir, 0, 0x100);
  CHECK(h2 != K32_INVALID && last_filter == 0x100 && last_subtree == 0 && watches_live == 2);
  CHECK(FindCloseChangeNotification(h) && FindCloseChangeNotification(h2) && !watches_live);
  puts("PASS kernel32 change notification client: errors, filter/subtree pass-through, re-arm, wide name, close");
}
int main(void) {
  names_and_parameters();
  messages();
  threads();
  change_notification();
  join_workers();
  return 0;
}
