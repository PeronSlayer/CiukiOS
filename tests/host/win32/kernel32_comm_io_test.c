/* fx-gap61 w32r4: overlapped COM ReadFile/WriteFile, COMMTIMEOUTS,
 * GetOverlappedResult, PurgeComm, CancelIo, CloseHandle and ReadFileEx on
 * the production KERNEL32 sources (comm.c, files.c, npipe.c) over a model of
 * the COM lease that follows the driver's COM_TRANSFER/COM_CANCEL contract
 * (src/kernel/drivers/com.c com_transfer_step). Real threads; built -m32 with
 * ASan/UBSan and LSan. Expected values: Microsoft Learn ReadFile, WriteFile,
 * GetOverlappedResult, COMMTIMEOUTS, PurgeComm, CancelIo; Allen Denver,
 * "Serial Communications in Win32" (timeouts complete successfully with the
 * bytes moved so far).
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/kernel32.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
unsigned int alarm(unsigned int);   /* <unistd.h> collides with the Win32 headers */
#include <sys/mman.h>
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL line %d: %s (error %u)\n", __LINE__, #c, (unsigned)GetLastError()); abort(); } } while (0)
BOOL W32API GetOverlappedResult(HANDLE, OVERLAPPED *, DWORD *, BOOL);
BOOL W32API CancelIo(HANDLE);
BOOL W32API PurgeComm(HANDLE, DWORD);
BOOL W32API SetCommTimeouts(HANDLE, const void *);
BOOL W32API GetCommTimeouts(HANDLE, void *);
BOOL W32API SetCommMask(HANDLE, DWORD);
BOOL W32API WaitCommEvent(HANDLE, DWORD *, OVERLAPPED *);
void k32_comm_forget(HANDLE);
int k32_comm_io_ex(HANDLE, void *, DWORD, OVERLAPPED *, void(W32API *)(DWORD, DWORD, OVERLAPPED *), int, BOOL *)
    __attribute__((weak));   /* apc.c ReadFileEx/WriteFileEx hook; weak so the test also links the round-3 sources */

/* --- host model of the kernel32 core ---------------------------------- */
static _Thread_local DWORD last_error, thread_id;
static unsigned next_thread_id = 1;
static unsigned sdk_allocations;
static _Thread_local int terminate_io;
static DWORD victim_tid;
void k32_comm_thread_cleanup(DWORD);
DWORD W32API GetLastError(void) { return last_error; }
void W32API SetLastError(DWORD e) { last_error = e; }
DWORD W32API GetCurrentThreadId(void) { if (!thread_id) thread_id = __atomic_add_fetch(&next_thread_id, 1, __ATOMIC_RELAXED); return thread_id; }
int k32_status(int32_t s) { if (!s) return 1; SetLastError(87); return 0; }
void *k32_alloc(DWORD n) { void *p = calloc(1, n); if (p) __atomic_add_fetch(&sdk_allocations, 1, __ATOMIC_RELAXED); return p; }
static _Thread_local unsigned die_after_frees;   /* stop the thread inside the operation-table lock */
void k32_free(void *p, DWORD n) {
  (void)n;
  if (p) { free(p); __atomic_sub_fetch(&sdk_allocations, 1, __ATOMIC_RELAXED); }
  if (die_after_frees && !--die_after_frees) pthread_exit(0);
}
static DWORD now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (DWORD)(t.tv_sec * 1000u + t.tv_nsec / 1000000); }
DWORD W32API GetTickCount(void) { return now_ms(); }
void W32API Sleep(DWORD ms) { struct timespec t = { ms / 1000, (long)(ms % 1000) * 1000000L }; if (!ms) sched_yield(); else nanosleep(&t, 0); }
struct event { int magic, set; pthread_mutex_t m; pthread_cond_t c; };
#define EVENT_MAGIC 0x45564e54
static HANDLE event_new(void) {
  struct event *e = calloc(1, sizeof(*e));
  e->magic = EVENT_MAGIC; pthread_mutex_init(&e->m, 0); pthread_cond_init(&e->c, 0);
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
#define APC_THREAD ((HANDLE)(uintptr_t)0x7100)
static int fail_threads, creating;   /* fail_threads 2: fail once the test released `creating` */
static pthread_cond_t creating_changed = PTHREAD_COND_INITIALIZER;
/* fx-oopcom: npipe.c asks whether ExitProcess detaches DLLs; never here. */
unsigned char W32API RtlDllShutdownInProgress(void);
unsigned char W32API RtlDllShutdownInProgress(void) { return 0; }
HANDLE W32API CreateThread(SECURITY_ATTRIBUTES *sa, DWORD stack, DWORD(W32API *fn)(void *), void *arg, DWORD flags, DWORD *tid) {
  (void)sa; (void)stack; (void)flags;
  if (fail_threads == 2) {
    pthread_mutex_lock(&threads_lock); creating = 1; pthread_cond_broadcast(&creating_changed);
    while (creating == 1) pthread_cond_wait(&creating_changed, &threads_lock);
    pthread_mutex_unlock(&threads_lock);
  }
  if (fail_threads) { SetLastError(8); return 0; }
  struct start *s = malloc(sizeof(*s)); s->fn = fn; s->arg = arg;
  pthread_attr_t attr; pthread_attr_init(&attr); pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
  pthread_mutex_lock(&threads_lock); live_threads++; started_threads++; pthread_mutex_unlock(&threads_lock);
  pthread_t t; CHECK(!pthread_create(&t, &attr, trampoline, s)); pthread_attr_destroy(&attr);
  if (tid) *tid = 99;
  return THREAD_HANDLE;
}
static unsigned workers(void) { pthread_mutex_lock(&threads_lock); unsigned n = live_threads; pthread_mutex_unlock(&threads_lock); return n; }
static void join_workers(void) {
  pthread_mutex_lock(&threads_lock);
  while (live_threads) pthread_cond_wait(&threads_done, &threads_lock);
  pthread_mutex_unlock(&threads_lock);
}
/* ReadFileEx/WriteFileEx: the issuing thread's handle and its APC queue. */
static unsigned apc_threads_open;
BOOL W32API DuplicateHandle(HANDLE sp, HANDLE h, HANDLE dp, HANDLE *out, DWORD access, BOOL inherit, DWORD options) {
  CHECK(sp == (HANDLE)(intptr_t)-1 && h == (HANDLE)(intptr_t)-2 && dp == sp && !access && !inherit && options == 2);
  __atomic_add_fetch(&apc_threads_open, 1, __ATOMIC_RELAXED); *out = APC_THREAD; return 1;
}
static struct { void(W32API *fn)(uintptr_t); uintptr_t arg; } apcs[8];
static unsigned apc_count;
DWORD W32API QueueUserAPC(void(W32API *fn)(uintptr_t), HANDLE thread, uintptr_t arg) {
  CHECK(thread == APC_THREAD);
  pthread_mutex_lock(&threads_lock); CHECK(apc_count < 8); apcs[apc_count].fn = fn; apcs[apc_count++].arg = arg; pthread_mutex_unlock(&threads_lock);
  return 1;
}
static unsigned run_apcs(void) {   /* the alertable wait of the issuing thread */
  pthread_mutex_lock(&threads_lock); unsigned n = apc_count; apc_count = 0; pthread_mutex_unlock(&threads_lock);
  for (unsigned i = 0; i < n; i++) apcs[i].fn(apcs[i].arg);
  return n;
}

/* --- the COM lease (driver contract of COM_TRANSFER and COM_CANCEL) ---- */
#define PORT_HANDLE ((HANDLE)(uintptr_t)0x4400)
static pthread_mutex_t port_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t port_changed = PTHREAD_COND_INITIALIZER;
static struct {
  int open, overlapped_open;
  uint32_t access, timeouts[5], mask, events, event_epoch, rx_abort, tx_abort, cancel;
  uint8_t rx[CIUKI_COM_QUEUE], tx[CIUKI_COM_QUEUE];
  unsigned rx_head, rx_used, tx_used, tx_room, transfers, waiting;
  struct ciuki_com_line line;
} port;
static void port_wake(void) { pthread_cond_broadcast(&port_changed); }
static void feed(const char *s, unsigned n) {
  pthread_mutex_lock(&port_lock);
  for (unsigned i = 0; i < n; i++) { port.rx[(port.rx_head + port.rx_used) % CIUKI_COM_QUEUE] = (uint8_t)s[i]; port.rx_used++; }
  if (port.mask & 1) port.events |= 1;   /* EV_RXCHAR */
  port_wake(); pthread_mutex_unlock(&port_lock);
}
static unsigned drain(uint8_t *out, unsigned n) {   /* the line takes queued output */
  pthread_mutex_lock(&port_lock);
  if (n > port.tx_used) n = port.tx_used;
  if (out) memcpy(out, port.tx, n);
  memmove(port.tx, port.tx + n, port.tx_used - n); port.tx_used -= n;
  port_wake(); pthread_mutex_unlock(&port_lock);
  return n;
}
static unsigned port_waiting(void) { pthread_mutex_lock(&port_lock); unsigned n = port.waiting; pthread_mutex_unlock(&port_lock); return n; }
static void await_waiters(unsigned n) { DWORD t = now_ms(); while (port_waiting() < n) { CHECK(now_ms() - t < 5000); Sleep(1); } }
static void await_port(unsigned rx_used, unsigned tx_used, unsigned waiting) {
  DWORD t = now_ms();
  for (;;) {
    pthread_mutex_lock(&port_lock);
    int ok = port.rx_used == rx_used && port.tx_used == tx_used && port.waiting == waiting;
    pthread_mutex_unlock(&port_lock);
    if (ok) return;
    CHECK(now_ms() - t < 5000); Sleep(1);
  }
}
static unsigned tx_room(void) { return port.tx_room - port.tx_used; }
static int ready(int write) { return write ? tx_room() != 0 : port.rx_used != 0; }
static unsigned move(uint8_t *data, unsigned n, int write) {
  unsigned k = write ? tx_room() : port.rx_used;
  if (k > n) k = n;
  for (unsigned i = 0; i < k; i++) {
    if (write) port.tx[port.tx_used++] = data[i];
    else { data[i] = port.rx[port.rx_head]; port.rx_head = (port.rx_head + 1) % CIUKI_COM_QUEUE; port.rx_used--; }
  }
  return k;
}
static void deadline(struct timespec *t, unsigned ms) {
  clock_gettime(CLOCK_REALTIME, t);
  t->tv_sec += ms / 1000; t->tv_nsec += (long)(ms % 1000) * 1000000L;
  if (t->tv_nsec >= 1000000000L) { t->tv_sec++; t->tv_nsec -= 1000000000L; }
}
/* com_transfer_step: an abort or cancel is reported only with nothing moved. */
static uint32_t transfer(struct ciuki_com_transfer *t) {
  CHECK(t->version == 1 && t->size == sizeof(*t) && !t->reserved && t->timeout_ms <= 60000 && t->bytes <= CIUKI_IO_MAX);
  int write = !!(t->flags & CIUKI_COM_TRANSFER_WRITE);
  if (!(port.access & (write ? 0x40000000u : 0x80000000u))) return 5;
  uint32_t *abort = write ? &port.tx_abort : &port.rx_abort;
  unsigned bytes = t->bytes > CIUKI_COM_QUEUE ? CIUKI_COM_QUEUE : t->bytes;
  uint32_t a = *abort, c = port.cancel, e = 0;
  port.transfers++;
  if ((t->flags & CIUKI_COM_TRANSFER_EPOCHS) && t->abort != a) e = 995;
  else if ((t->flags & CIUKI_COM_TRANSFER_EPOCHS) && t->cancel != c) e = 1223;
  t->abort = a; t->cancel = c; t->result = 0;
  if (e) return e;
  uint8_t *data = (uint8_t *)(uintptr_t)t->buffer;
  unsigned n = move(data, bytes, write);
  if (!n && bytes && t->timeout_ms) {
    struct timespec until; deadline(&until, t->timeout_ms);
    port.waiting++;
    while (port.open && !ready(write) && *abort == a && port.cancel == c)
      if (pthread_cond_timedwait(&port_changed, &port_lock, &until)) break;
    port.waiting--;
    t->abort = *abort; t->cancel = port.cancel;
    if (!port.open) return 6;
    if (*abort != a) return 995;
    if (port.cancel != c) return 1223;
    n = move(data, bytes, write);
  }
  t->result = n;
  return 0;
}
static uint32_t wait_event(struct ciuki_com_event *q) {
  if (q->epoch && q->epoch != port.event_epoch) { q->events = 0; return 0; }
  q->epoch = port.event_epoch;
  uint32_t c = port.cancel;
  if (!port.events && q->timeout_ms) {
    struct timespec until; deadline(&until, q->timeout_ms);
    port.waiting++;
    while (port.open && !port.events && port.cancel == c && q->epoch == port.event_epoch)
      if (pthread_cond_timedwait(&port_changed, &port_lock, &until)) break;
    port.waiting--;
    if (!port.open) return 6;
    if (q->epoch != port.event_epoch) { q->events = 0; return 0; }
    if (!port.events) return port.cancel != c ? 1223 : 121;
  }
  if (!port.events) return 33;
  q->events = port.events; port.events = 0; return 0;
}
/* The legacy synchronous file service (W32_F_READ/W32_F_WRITE) with the line timeouts. */
static uint32_t legacy_rw(struct ciuki_w32_file_args *a, int write) {
  unsigned n = move((uint8_t *)(uintptr_t)a->buffer, a->bytes > CIUKI_COM_QUEUE ? CIUKI_COM_QUEUE : a->bytes, write);
  unsigned ms = write ? port.line.write_timeout_ms : port.line.read_timeout_ms;
  if (!n && a->bytes && ms) {
    struct timespec until; deadline(&until, ms);
    while (port.open && !ready(write)) if (pthread_cond_timedwait(&port_changed, &port_lock, &until)) break;
    n = move((uint8_t *)(uintptr_t)a->buffer, a->bytes > CIUKI_COM_QUEUE ? CIUKI_COM_QUEUE : a->bytes, write);
  }
  a->result = n; return 0;
}
static uint32_t comm(struct ciuki_w32_file_args *a) {
  void *p = (void *)(uintptr_t)a->buffer;
  switch (a->flags) {
  case 1: CHECK(a->bytes == 20); memcpy(p, port.timeouts, 20); return 0;
  case 2: CHECK(a->bytes == 20); memcpy(port.timeouts, p, 20); return 0;
  case 4: CHECK(a->bytes == 4); memcpy(&port.mask, p, 4); port.events = 0; port.event_epoch++; port_wake(); return 0;
  case COM_GET_STATUS: CHECK(a->bytes == sizeof(struct ciuki_com_status)); return 0;
  case COM_GET_LINE: CHECK(a->bytes == sizeof(port.line)); memcpy(p, &port.line, sizeof(port.line)); return 0;
  case COM_SET_LINE: CHECK(a->bytes == sizeof(port.line)); memcpy(&port.line, p, sizeof(port.line)); return 0;
  case COM_TRANSFER: CHECK(a->bytes == sizeof(struct ciuki_com_transfer)); return transfer(p);
  case COM_WAIT_EVENT: CHECK(a->bytes == sizeof(struct ciuki_com_event)); return wait_event(p);
  case COM_CANCEL: {
    struct ciuki_com_purge *q = p; CHECK(a->bytes == sizeof(*q) && !q->flags && !q->reserved);
    port.cancel++; port_wake(); return 0;
  }
  case COM_PURGE: {
    struct ciuki_com_purge *q = p; CHECK(a->bytes == sizeof(*q));
    if (q->flags & 1) port.tx_abort++;
    if (q->flags & 2) port.rx_abort++;
    if (q->flags & 4) port.tx_used = 0;
    if (q->flags & 8) port.rx_used = 0;
    port_wake(); return 0;
  }
  }
  CHECK(!"unexpected COM operation");
  return 87;
}
static unsigned opens;
int32_t w32_ciuki_call(void *record, uint32_t bytes) {
  struct ciuki_w32_file_args *a = record;
  CHECK(bytes == sizeof(*a));
  /* 1-3: stopped in the synchronous wait; 4: stopped at the issue of an
   * overlapped operation, before comm_queue hands it to a worker. */
  if (terminate_io && a->action == W32_F_COMM &&
      ((a->flags == COM_TRANSFER && (terminate_io == 4 ||
        (((struct ciuki_com_transfer *)(uintptr_t)a->buffer)->flags & CIUKI_COM_TRANSFER_EPOCHS))) ||
       a->flags == COM_WAIT_EVENT)) pthread_exit(0);
  pthread_mutex_lock(&port_lock);
  a->error = 0;
  if (a->action == W32_F_OPEN) {
    const char *path = (const char *)(uintptr_t)a->path;
    CHECK(strstr(path, "COM1"));
    if (port.open) a->error = 5;
    else {
      opens++;
      port.open = 1; port.access = a->access; port.overlapped_open = !!(a->flags & 0x40000000u);
      memset(port.timeouts, 0, 20); port.timeouts[0] = 0xffffffffu;   /* the kernel's default: MAXDWORD/0/0 */
      port.rx_used = port.rx_head = port.tx_used = port.events = port.mask = 0; port.tx_room = CIUKI_COM_QUEUE;
      a->result = (uint32_t)(uintptr_t)PORT_HANDLE;
    }
  } else if ((HANDLE)(uintptr_t)a->handle != PORT_HANDLE || !port.open) a->error = 6;
  else if (a->action == W32_F_COMM) a->error = comm(a);
  else if (a->action == W32_F_READ || a->action == W32_F_WRITE) a->error = legacy_rw(a, a->action == W32_F_WRITE);
  else CHECK(!"unexpected file service call");
  pthread_mutex_unlock(&port_lock);
  return 0;
}
/* core.c CloseHandle: KERNEL32 first ends the handle's COM operations. */
BOOL W32API CloseHandle(HANDLE h) {
  if (h == THREAD_HANDLE) return 1;
  if (h == APC_THREAD) { CHECK(apc_threads_open); __atomic_sub_fetch(&apc_threads_open, 1, __ATOMIC_RELAXED); return 1; }
  k32_comm_forget(h);
  pthread_mutex_lock(&port_lock);
  int ok = h == PORT_HANDLE && port.open;
  if (ok) { port.open = 0; port_wake(); }
  pthread_mutex_unlock(&port_lock);
  if (!ok) SetLastError(6);
  return ok;
}

/* --- tests -------------------------------------------------------------- */
#define RW 0xc0000000u
#define OVL 0x40000000u
static void timeouts(DWORD interval, DWORD multiplier, DWORD constant, DWORD wmul, DWORD wconst, HANDLE h) {
  DWORD t[5] = {interval, multiplier, constant, wmul, wconst};
  CHECK(SetCommTimeouts(h, t));
}
static OVERLAPPED overlapped(HANDLE event) { OVERLAPPED ov; memset(&ov, 0, sizeof(ov)); ov.event = event; return ov; }
static void pending(BOOL ok, OVERLAPPED *ov) { CHECK(!ok && GetLastError() == 997 && ov->internal == 0x103); }
static HANDLE open_port(DWORD access, DWORD flags) {
  HANDLE h = CreateFileA("\\\\.\\COM1", access, 0, 0, 3, flags, 0);
  CHECK(h == PORT_HANDLE);
  return h;
}
static void read_paths(void) {
  HANDLE h = open_port(RW, OVL), ev = event_new();
  char buf[64] = {0}; DWORD n = 77;
  /* No timeouts: pending until every byte arrived; ERROR_IO_INCOMPLETE meanwhile. */
  timeouts(0, 0, 0, 0, 0, h);
  OVERLAPPED ov = overlapped(ev); SetEvent(ev);
  pending(ReadFile(h, buf, 4, &n, &ov), &ov);
  CHECK(!n && !event_set(ev));                                       /* the event is reset at the start */
  CHECK(!GetOverlappedResult(h, &ov, &n, 0) && GetLastError() == 996);
  feed("ab", 2); Sleep(20);
  CHECK(!GetOverlappedResult(h, &ov, &n, 0) && GetLastError() == 996 && !event_set(ev));
  feed("cdE", 3);
  CHECK(GetOverlappedResult(h, &ov, &n, 1) && n == 4 && !memcmp(buf, "abcd", 4) && !ov.internal && ov.internal_high == 4);
  CHECK(event_set(ev));
  /* Data already there: completes at once, TRUE, count and event set. */
  ResetEvent(ev); memset(buf, 0, sizeof(buf));
  CHECK(ReadFile(h, buf, 1, &n, &ov) && n == 1 && buf[0] == 'E' && event_set(ev) && !ov.internal && ov.internal_high == 1);
  /* MAXDWORD/0/0: returns at once with what is there, even nothing. */
  timeouts(0xffffffffu, 0, 0, 0, 0, h);
  feed("xy", 2);
  CHECK(ReadFile(h, buf, 8, &n, &ov) && n == 2 && !memcmp(buf, "xy", 2));
  CHECK(ReadFile(h, buf, 8, &n, &ov) && n == 0 && event_set(ev));
  /* ReadIntervalTimeout: counted from the last byte once one arrived. */
  timeouts(40, 0, 0, 0, 0, h);
  pending(ReadFile(h, buf, 8, &n, &ov), &ov);
  Sleep(120); CHECK(!GetOverlappedResult(h, &ov, &n, 0) && GetLastError() == 996);   /* no byte: no interval yet */
  DWORD t0 = now_ms(); feed("ab", 2);
  CHECK(GetOverlappedResult(h, &ov, &n, 1) && n == 2 && !memcmp(buf, "ab", 2));
  DWORD interval = now_ms() - t0; CHECK(interval >= 35 && interval < 1000);
  /* Total timeout: constant + multiplier x bytes, then TRUE with the bytes so far (here none). */
  timeouts(0, 10, 30, 0, 0, h);
  t0 = now_ms();
  pending(ReadFile(h, buf, 4, &n, &ov), &ov);
  CHECK(GetOverlappedResult(h, &ov, &n, 1) && n == 0 && !ov.internal);
  DWORD total = now_ms() - t0; CHECK(total >= 65 && total < 1000);
  pending(ReadFile(h, buf, 4, &n, &ov), &ov);
  Sleep(10); feed("z", 1);
  CHECK(GetOverlappedResult(h, &ov, &n, 1) && n == 1 && buf[0] == 'z');
  /* MAXDWORD/MAXDWORD/constant: the first byte completes the read. */
  timeouts(0xffffffffu, 0xffffffffu, 2000, 0, 0, h);
  pending(ReadFile(h, buf, 8, &n, &ov), &ov);
  t0 = now_ms(); Sleep(10); feed("q", 1);
  CHECK(GetOverlappedResult(h, &ov, &n, 1) && n == 1 && buf[0] == 'q' && now_ms() - t0 < 1000);
  feed("rs", 2);
  CHECK(ReadFile(h, buf, 8, &n, &ov) && n == 2);                     /* bytes there: at once */
  timeouts(0xffffffffu, 0xffffffffu, 30, 0, 0, h);
  pending(ReadFile(h, buf, 8, &n, &ov), &ov);
  CHECK(GetOverlappedResult(h, &ov, &n, 1) && n == 0);                /* times out empty */
  /* A NULL hEvent: GetOverlappedResult waits on the operation itself. */
  timeouts(0, 0, 0, 0, 0, h);
  OVERLAPPED bare = overlapped(0);
  pending(ReadFile(h, buf, 2, 0, &bare), &bare);
  feed("NE", 2);
  CHECK(GetOverlappedResult(h, &bare, &n, 1) && n == 2 && !memcmp(buf, "NE", 2));
  /* Zero bytes complete at once. */
  CHECK(ReadFile(h, buf, 0, &n, &ov) && !n);
  join_workers();
  CHECK(CloseHandle(h));
  event_free(ev);
  puts("PASS kernel32 comm overlapped ReadFile: pending, ERROR_IO_INCOMPLETE, immediate, MAXDWORD/0/0, interval, total, MAXDWORD/MAXDWORD/const, NULL hEvent");
}
static void write_paths(void) {
  HANDLE h = open_port(RW, OVL), ev = event_new();
  char data[17] = "0123456789abcdef", out[16]; DWORD n;
  OVERLAPPED ov = overlapped(ev);
  timeouts(0, 0, 0, 0, 0, h);
  CHECK(WriteFile(h, data, 10, &n, &ov) && n == 10 && event_set(ev));   /* room: complete at once */
  CHECK(drain((uint8_t *)out, 16) == 10 && !memcmp(out, data, 10));
  port.tx_room = 4;   /* a small driver queue: the rest waits for room */
  pending(WriteFile(h, data, 10, &n, &ov), &ov);
  await_port(0, 4, 1);
  CHECK(!GetOverlappedResult(h, &ov, &n, 0) && GetLastError() == 996);
  CHECK(drain((uint8_t *)out, 4) == 4 && !memcmp(out, data, 4));
  await_port(0, 4, 1);
  CHECK(drain((uint8_t *)out, 4) == 4 && !memcmp(out, data + 4, 4));
  CHECK(GetOverlappedResult(h, &ov, &n, 1) && n == 10);
  CHECK(drain((uint8_t *)out, 4) == 2 && !memcmp(out, data + 8, 2));
  /* WriteTotalTimeout: TRUE with the bytes moved before it expired. */
  timeouts(0, 0, 0, 5, 20, h);
  DWORD t0 = now_ms();
  pending(WriteFile(h, data, 10, &n, &ov), &ov);
  CHECK(GetOverlappedResult(h, &ov, &n, 1) && n == 4 && !ov.internal && now_ms() - t0 >= 65);
  drain(0, 16); port.tx_room = CIUKI_COM_QUEUE;
  /* Access: a read-only handle cannot write. */
  join_workers(); CHECK(CloseHandle(h));
  h = open_port(0x80000000u, OVL);
  CHECK(!WriteFile(h, data, 1, &n, &ov) && GetLastError() == 5);
  CHECK(CloseHandle(h));
  event_free(ev);
  puts("PASS kernel32 comm overlapped WriteFile: immediate, pending until room, WriteTotalTimeout partial success, access");
}
static void *cancel_elsewhere(void *h) { CHECK(CancelIo(h)); return 0; }
static void aborts(void) {
  HANDLE h = open_port(RW, OVL), e1 = event_new(), e2 = event_new(), e3 = event_new();
  char a[8], b[8]; DWORD n;
  timeouts(0, 0, 0, 0, 0, h);
  /* Two reads in issue order; PURGE_RXABORT ends both, partial count reported. */
  OVERLAPPED o1 = overlapped(e1), o2 = overlapped(e2);
  pending(ReadFile(h, a, 4, &n, &o1), &o1);
  pending(ReadFile(h, b, 4, &n, &o2), &o2);
  await_port(0, 0, 1);
  feed("123", 3); await_port(0, 0, 1);   /* the first read took them and waits for the fourth */
  CHECK(PurgeComm(h, 2));
  CHECK(!GetOverlappedResult(h, &o1, &n, 1) && GetLastError() == 995 && n == 3 && !memcmp(a, "123", 3));
  CHECK(!GetOverlappedResult(h, &o2, &n, 1) && GetLastError() == 995 && n == 0);
  /* A read issued after the purge is not aborted; FIFO order between reads. */
  pending(ReadFile(h, a, 2, &n, &o1), &o1);
  pending(ReadFile(h, b, 2, &n, &o2), &o2);
  feed("ABCD", 4);
  CHECK(GetOverlappedResult(h, &o1, &n, 1) && n == 2 && !memcmp(a, "AB", 2));
  CHECK(GetOverlappedResult(h, &o2, &n, 1) && n == 2 && !memcmp(b, "CD", 2));
  /* PURGE_TXABORT ends a pending write and leaves a pending read alone. */
  port.tx_room = 0;
  OVERLAPPED o3 = overlapped(e3);
  pending(WriteFile(h, "w", 1, &n, &o3), &o3);
  pending(ReadFile(h, a, 1, &n, &o1), &o1);
  await_waiters(2);
  CHECK(PurgeComm(h, 1));
  CHECK(!GetOverlappedResult(h, &o3, &n, 1) && GetLastError() == 995 && n == 0);
  CHECK(!GetOverlappedResult(h, &o1, &n, 0) && GetLastError() == 996);
  /* CancelIo from another thread cancels nothing of this thread; from this thread it does. */
  pthread_t other; CHECK(!pthread_create(&other, 0, cancel_elsewhere, h)); pthread_join(other, 0);
  Sleep(20); CHECK(!GetOverlappedResult(h, &o1, &n, 0) && GetLastError() == 996);
  CHECK(CancelIo(h));
  CHECK(!GetOverlappedResult(h, &o1, &n, 1) && GetLastError() == 995);
  port.tx_room = CIUKI_COM_QUEUE;
  /* Concurrent read, write and WaitCommEvent; one WaitCommEvent per handle. */
  CHECK(SetCommMask(h, 4));   /* EV_TXEMPTY only: received bytes raise no event */
  DWORD mask = 0xdead;
  OVERLAPPED ow = overlapped(e3), oe = overlapped(e2);
  pending(WaitCommEvent(h, &mask, &oe), &oe);
  CHECK(!WaitCommEvent(h, &mask, &o2) && GetLastError() == 87);
  pending(ReadFile(h, a, 3, &n, &o1), &o1);
  port.tx_room = 0;
  pending(WriteFile(h, "xyz", 3, &n, &ow), &ow);
  await_waiters(3); CHECK(workers() == 3 && mask == 0xdead);
  feed("abc", 3);
  CHECK(GetOverlappedResult(h, &o1, &n, 1) && n == 3 && !memcmp(a, "abc", 3));
  CHECK(!GetOverlappedResult(h, &oe, &n, 0) && GetLastError() == 996 && !GetOverlappedResult(h, &ow, &n, 0));
  pthread_mutex_lock(&port_lock); port.tx_room = CIUKI_COM_QUEUE; port.events |= 4; port_wake(); pthread_mutex_unlock(&port_lock);
  CHECK(GetOverlappedResult(h, &ow, &n, 1) && n == 3);
  CHECK(GetOverlappedResult(h, &oe, &n, 1) && mask == 4 && n == 4);
  /* CloseHandle with a pending read and WaitCommEvent: both end aborted, workers leave, the port reopens. */
  CHECK(SetCommMask(h, 1));
  pending(ReadFile(h, a, 3, &n, &o1), &o1);
  pending(WaitCommEvent(h, &mask, &oe), &oe);
  await_waiters(2);
  unsigned steps;
  CHECK(CloseHandle(h));
  pthread_mutex_lock(&port_lock); steps = port.transfers; pthread_mutex_unlock(&port_lock);
  join_workers(); CHECK(port.transfers == steps);   /* no step after the close */
  CHECK(!GetOverlappedResult(h, &o1, &n, 0) && GetLastError() == 995);
  CHECK(!GetOverlappedResult(h, &oe, &n, 0) && GetLastError() == 995);
  h = open_port(RW, OVL);
  CHECK(CloseHandle(h));
  event_free(e1); event_free(e2); event_free(e3);
  puts("PASS kernel32 comm PurgeComm RX/TX abort, issue order, CancelIo per thread, concurrent read+write+WaitCommEvent, CloseHandle abort");
}
static struct { DWORD error, bytes; OVERLAPPED *ov; unsigned calls; } completion;
static void W32API completed(DWORD error, DWORD bytes, OVERLAPPED *ov) { completion.error = error; completion.bytes = bytes; completion.ov = ov; completion.calls++; }
struct issue { HANDLE h; char *buf; OVERLAPPED *ov; BOOL ok; DWORD error; };
static void *issue_read(void *p) {
  struct issue *i = p; DWORD n;
  i->ok = ReadFile(i->h, i->buf, 4, &n, i->ov); i->error = GetLastError();
  return 0;
}
static void ex_and_bounds(void) {
  HANDLE h = open_port(RW, OVL), ev = event_new();
  char buf[16]; DWORD n; BOOL ok;
  timeouts(0, 0, 0, 0, 0, h);
  CHECK(k32_comm_io_ex);
  /* ReadFileEx: TRUE when issued; the routine runs in the issuing thread's alertable wait. hEvent is not used. */
  OVERLAPPED ov = overlapped(ev); SetEvent(ev);
  CHECK(k32_comm_io_ex(h, buf, 3, &ov, completed, 0, &ok) && ok && event_set(ev));
  CHECK(!run_apcs() && !completion.calls);
  feed("abc", 3); join_workers();
  CHECK(run_apcs() == 1 && completion.calls == 1 && !completion.error && completion.bytes == 3 && completion.ov == &ov);
  CHECK(!memcmp(buf, "abc", 3) && apc_threads_open == 0);
  feed("de", 2);   /* completes at once: the routine is still queued */
  CHECK(k32_comm_io_ex(h, buf, 2, &ov, completed, 0, &ok) && ok && run_apcs() == 1 && completion.calls == 2 && completion.bytes == 2);
  CHECK(k32_comm_io_ex(h, "zz", 2, &ov, completed, 1, &ok) && ok && run_apcs() == 1 && completion.calls == 3);
  drain(0, 16);
  /* Bounded: K32_COMM_OPS_MAX outstanding operations per handle, then ERROR_NOT_ENOUGH_MEMORY. */
  static OVERLAPPED many[17];
  static char bytes[17];
  for (unsigned i = 0; i < 16; i++) { many[i] = overlapped(0); pending(ReadFile(h, &bytes[i], 1, &n, &many[i]), &many[i]); }
  many[16] = overlapped(0);
  CHECK(!ReadFile(h, &bytes[16], 1, &n, &many[16]) && GetLastError() == 8);
  CHECK(workers() == 1);   /* one worker per handle and direction */
  feed("0123456789", 10);
  for (unsigned i = 0; i < 10; i++) CHECK(GetOverlappedResult(h, &many[i], &n, 1) && n == 1 && bytes[i] == (char)('0' + i));
  CHECK(CloseHandle(h));
  for (unsigned i = 10; i < 16; i++) CHECK(!GetOverlappedResult(h, &many[i], &n, 0) && GetLastError() == 995);
  /* No worker thread: the bytes moved at issue are reported, nothing is lost. */
  h = open_port(RW, OVL);
  timeouts(0, 0, 0, 0, 0, h);
  fail_threads = 1; feed("k", 1);
  CHECK(ReadFile(h, buf, 4, &n, &ov) && n == 1 && buf[0] == 'k');
  CHECK(!ReadFile(h, buf, 4, &n, &ov) && GetLastError() == 8);
  /* A call queued behind one whose worker could not start fails too (it moved nothing). */
  fail_threads = 2;
  OVERLAPPED first = overlapped(0), second = overlapped(0);
  struct issue a = {h, buf, &first, 0, 0};
  pthread_t t; CHECK(!pthread_create(&t, 0, issue_read, &a));
  pthread_mutex_lock(&threads_lock); while (!creating) pthread_cond_wait(&creating_changed, &threads_lock); pthread_mutex_unlock(&threads_lock);
  pending(ReadFile(h, buf + 8, 4, &n, &second), &second);
  pthread_mutex_lock(&threads_lock); creating = 2; pthread_cond_broadcast(&creating_changed); pthread_mutex_unlock(&threads_lock);
  pthread_join(t, 0);
  CHECK(!a.ok && a.error == 8);
  CHECK(!GetOverlappedResult(h, &second, &n, 1) && GetLastError() == 8 && !n);
  creating = 0;
  fail_threads = 0;
  CHECK(CloseHandle(h));
  event_free(ev);
  puts("PASS kernel32 comm ReadFileEx/WriteFileEx completion routines, 16 operations per handle, no-thread fallback");
}
static void *late_feed(void *p) { (void)p; Sleep(40); feed("late", 4); return 0; }
static void synchronous(void) {
  /* Without FILE_FLAG_OVERLAPPED the OVERLAPPED is ignored: the call blocks, no worker, structure untouched. */
  HANDLE h = open_port(RW, 0);
  char buf[8]; DWORD n;
  timeouts(0, 0, 0, 0, 0, h);
  OVERLAPPED ov = overlapped(0); ov.internal = 0x5a5a;
  unsigned before = started_threads;
  pthread_t t; CHECK(!pthread_create(&t, 0, late_feed, 0));
  DWORD t0 = now_ms();
  CHECK(ReadFile(h, buf, 4, &n, &ov) && n == 4 && !memcmp(buf, "late", 4) && now_ms() - t0 >= 30);
  pthread_join(t, 0);
  CHECK(ov.internal == 0x5a5a && started_threads == before);
  /* COMMTIMEOUTS apply to blocking calls too (here the interval). */
  timeouts(30, 0, 0, 0, 0, h);
  feed("ab", 2);
  t0 = now_ms();
  CHECK(ReadFile(h, buf, 8, &n, 0) && n == 2 && now_ms() - t0 >= 25);
  timeouts(0, 0, 20, 0, 0, h);
  CHECK(ReadFile(h, buf, 8, &n, 0) && n == 0);
  CHECK(WriteFile(h, "ok", 2, &n, 0) && n == 2 && drain(0, 8) == 2);
  CHECK(CloseHandle(h));
  puts("PASS kernel32 comm non-overlapped handle blocks (OVERLAPPED ignored, no worker) and honours COMMTIMEOUTS");
}
static void *dead_sync_io(void *arg) {
  char data[4] = {0}; DWORD done;
  terminate_io = (int)(uintptr_t)arg;
  victim_tid = GetCurrentThreadId();
  if (terminate_io == 1) ReadFile(PORT_HANDLE, data, sizeof(data), &done, 0);
  else if (terminate_io == 2) WriteFile(PORT_HANDLE, data, sizeof(data), &done, 0);
  else if (terminate_io == 3) WaitCommEvent(PORT_HANDLE, &done, 0);
  else {
    OVERLAPPED ov = overlapped(0); BOOL ok;
    k32_comm_io_ex(PORT_HANDLE, data, sizeof(data), &ov, completed, 0, &ok);
  }
  CHECK(0); return 0;
}
static DWORD cleaner_tid;
static void *dead_cleaner(void *arg) {
  cleaner_tid = GetCurrentThreadId();
  die_after_frees = 2;   /* the completion-routine record, then the operation */
  k32_comm_thread_cleanup((DWORD)(uintptr_t)arg);
  CHECK(0); return 0;
}
static void terminated_sync_io(void) {
  enum { STACK = 1024 * 1024 };
  HANDLE h = open_port(RW, 0);
  timeouts(0, 0, 0, 0, 0, h); CHECK(SetCommMask(h, 1));
  for (unsigned kind = 1; kind <= 3; kind++) {
    pthread_mutex_lock(&port_lock); port.tx_room = 0; pthread_mutex_unlock(&port_lock);
    unsigned before = sdk_allocations;
    void *stack = mmap(0, STACK, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    CHECK(stack != MAP_FAILED);
    pthread_attr_t attr; pthread_t t;
    CHECK(!pthread_attr_init(&attr) && !pthread_attr_setstack(&attr, stack, STACK));
    CHECK(!pthread_create(&t, &attr, dead_sync_io, (void *)(uintptr_t)kind));
    CHECK(!pthread_join(t, 0) && !pthread_attr_destroy(&attr));
    CHECK(!mprotect(stack, STACK, PROT_NONE));
    k32_comm_thread_cleanup(victim_tid);
    k32_comm_thread_cleanup(victim_tid);
    CHECK(sdk_allocations == before);
    CHECK(PurgeComm(h, 3)); /* traverses the operation table after termination */
    CHECK(!munmap(stack, STACK));
  }
  CHECK(CloseHandle(h));
  /* An overlapped ReadFileEx stopped at its issue: the record and its
   * completion-routine record still belong to the issuer, no worker. Then a
   * thread stopped inside k32_comm_thread_cleanup, holding the table lock. */
  h = open_port(RW, OVL);
  timeouts(0, 0, 0, 0, 0, h);
  unsigned before = sdk_allocations, apcs_before = apc_threads_open;
  void *stack = mmap(0, STACK, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  CHECK(stack != MAP_FAILED);
  pthread_attr_t attr; pthread_t t;
  CHECK(!pthread_attr_init(&attr) && !pthread_attr_setstack(&attr, stack, STACK));
  CHECK(!pthread_create(&t, &attr, dead_sync_io, (void *)(uintptr_t)4));
  CHECK(!pthread_join(t, 0) && !pthread_attr_destroy(&attr));
  CHECK(!mprotect(stack, STACK, PROT_NONE));
  CHECK(sdk_allocations == before + 2 && apc_threads_open == apcs_before + 1 && !workers());
  DWORD issuer = victim_tid;
  CHECK(!pthread_create(&t, 0, dead_cleaner, (void *)(uintptr_t)issuer) && !pthread_join(t, 0));
  CHECK(sdk_allocations == before && apc_threads_open == apcs_before);
  alarm(20);   /* without the owner release this cleanup spins for ever */
  k32_comm_thread_cleanup(cleaner_tid);
  k32_comm_thread_cleanup(issuer);
  alarm(0);
  CHECK(sdk_allocations == before);
  CHECK(PurgeComm(h, 3));
  feed("abcd", 4); Sleep(20);   /* no worker exists to take the bytes into a dead buffer */
  CHECK(!workers() && PurgeComm(h, 0xc));
  CHECK(CloseHandle(h));
  CHECK(!munmap(stack, STACK));
  puts("PASS fx-cxstackrec COM: terminated synchronous read/write/event, revoked stacks, purge and close without stale records");
  puts("PASS fx-cxstackrec COM: overlapped issuer stopped before its worker, cleaner stopped holding the table lock");
}
int main(void) {
  setvbuf(stdout, 0, _IONBF, 0);
  read_paths();
  write_paths();
  aborts();
  ex_and_bounds();
  synchronous();
  join_workers();
  terminated_sync_io();
  CHECK(!live_threads && opens == 10 && !sdk_allocations);
  printf("PASS kernel32 comm io workers=%u\n", started_threads);
  return 0;
}
