/* SPDX-License-Identifier: LGPL-2.1-or-later */
#include "internal.h"
#include "imm.h"
#include "../../../apps/desktop/high_contrast.h"
struct u32_window u32_windows[U32_WINDOWS];
UINT u32_window_end;
/* fx-hlfps: a window is found from its handle without a search, as Wine
 * and ReactOS find it. Windows 98 moved USER's structures from the 16-bit
 * heap to 32-bit heaps and raised the window and menu handle limit from
 * about 299 to 32 K (Windows 98 Resource Kit, chapter 26, "System Resource
 * Capacity in Windows 98", Table 26.1), a table that size is not searched;
 * Wine 10.0 indexes its per-process handle table with
 * the handle's low word (dlls/win32u/window.c USER_HANDLE_TO_INDEX,
 * get_user_handle_ptr) and ReactOS its shared table the same way (user32
 * misc.c GetUser32Handle, ValidateHwnd), each entry checked against the
 * whole handle. Here the window server (w32srv) issues the handles, so the
 * index is a hash of the handle: 1,024 slot numbers (2 KiB), linear
 * probing at a load of at most one half, every probe checked against the
 * window's own handle. u32_window searched all 512 slots of 5,704 bytes (the
 * i686 record) for every lookup instead (2.9 MB, one cache line and about one
 * 4 KB page per slot, against the T23's 512 KB L2): on the
 * T23, Half-Life's main thread spent 6,750 profiler samples of boot 190 in
 * that search (u32_root and u32_window). The live bits name the slots that
 * hold a window, for the loops that run at every PeekMessage and present
 * (u32_window_next); u32_window_serial changes whenever a slot gains or
 * loses its window. */
#define U32_INDEX 1024u
static uint16_t window_index[U32_INDEX]; /* slot + 1; 0: empty */
static UINT index_used;
uint32_t u32_window_live[U32_WINDOWS / 32];
UINT u32_window_serial = 1;
#ifdef W32_HOST_MODEL
/* Host fixtures: every lookup is compared with a search of the slots (on by
 * default; a timing loop turns it off). u32_window_lookups counts the
 * lookups, u32_window_probes the index entries they examined (fx-hlperf3's
 * counter: with u32_window_hint_off, the slots the scan of every slot from
 * the first compared, the lookup before fx-hlperf3; the name is
 * fx-hlperf3's). One definition a line: tests/host/win32/user32/
 * test_user32.py LATER_ENTRIES finds them by their text. */
BOOL u32_window_index_verify = 1;
UINT u32_window_lookups;
UINT u32_window_probes;
BOOL u32_window_hint_off;
#endif
static UINT index_home(HWND h) {
  return (UINT)(((uint32_t)U32_PTR(h) * 2654435761u) >> 22); /* Fibonacci hashing, 10 bits */
}
static void index_put(UINT slot) {
  UINT i = index_home(u32_windows[slot].handle);
  while (window_index[i]) {
    if (window_index[i] == slot + 1)
      return;
    i = (i + 1) & (U32_INDEX - 1);
  }
  window_index[i] = (uint16_t)(slot + 1);
  index_used++;
}
static void index_rebuild(void) {
  w32_fill(window_index, 0, sizeof(window_index));
  w32_fill(u32_window_live, 0, sizeof(u32_window_live));
  index_used = 0;
  for (UINT i = 0; i < U32_WINDOWS; i++)
    if (u32_windows[i].handle) {
      index_put(i);
      u32_window_live[i / 32] |= 1u << (i % 32);
    }
  u32_window_serial++;
}
void u32_window_index_add(struct u32_window *w) {
  UINT slot = (UINT)(w - u32_windows);
  if (slot >= U32_WINDOWS || !w->handle)
    return;
  /* At most U32_WINDOWS entries are live; more can only be entries of
   * windows that went without u32_window_index_drop: start again. */
  if (index_used >= U32_INDEX * 3 / 4)
    index_rebuild();
  index_put(slot);
  u32_window_live[slot / 32] |= 1u << (slot % 32);
  u32_window_serial++;
  if (slot + 1 > u32_window_end)
    u32_window_end = slot + 1;
}
/* Before the slot's handle is cleared. Backward-shift deletion (Knuth, TAOCP
 * vol. 3, 6.4 algorithm R): no tombstones, every remaining window keeps an
 * unbroken probe sequence from its home. */
void u32_window_index_drop(struct u32_window *w) {
  UINT slot = (UINT)(w - u32_windows);
  if (slot >= U32_WINDOWS)
    return;
  u32_window_live[slot / 32] &= ~(1u << (slot % 32));
  u32_window_serial++;
  if (!w->handle)
    return;
  UINT gap = index_home(w->handle), n = 0;
  for (; n < U32_INDEX && window_index[gap] && window_index[gap] != slot + 1; n++)
    gap = (gap + 1) & (U32_INDEX - 1);
  if (n == U32_INDEX || window_index[gap] != slot + 1)
    return;
  window_index[gap] = 0;
  index_used--;
  for (UINT j = (gap + 1) & (U32_INDEX - 1); window_index[j]; j = (j + 1) & (U32_INDEX - 1)) {
    UINT home = index_home(u32_windows[window_index[j] - 1].handle);
    /* The entry moves into the gap unless its home lies after the gap. */
    if (((j - home) & (U32_INDEX - 1)) >= ((j - gap) & (U32_INDEX - 1))) {
      window_index[gap] = window_index[j];
      window_index[j] = 0;
      gap = j;
    }
  }
}
/* fx-hlfpsmerge: u32_window_end is never lowered when a slot is emptied.
 * It stays fx-scperf round 2's mark (no slot at or above it was ever used),
 * which u32_display_cache and placement_check rely on (fx-hlperf3): they
 * clear the cached[] tuple and the placed[] record of an emptied slot, and
 * expose what its window covered, only below the end. fx-hlfps lowered it
 * after each destroy; a window destroyed in the highest slot then kept its
 * published tuple (w32_user_display_poll and _clip answered for a destroyed
 * handle) and its area was never exposed under a lease. The loops over the
 * windows skip emptied slots through the live bits whatever the end. */
void u32_window_end_refresh(void) {
  for (UINT i = 0; i < U32_WINDOWS; i++)
    if (u32_windows[i].handle && i + 1 > u32_window_end)
      u32_window_end = i + 1;
  index_rebuild(); /* fx-hlfps: host fixtures that fill slots directly */
}
struct u32_class u32_classes[U32_CLASSES];
struct u32_timer u32_timers[U32_TIMERS];
static struct u32_thread threads[U32_THREADS];
const struct u32_gdi *u32_gdi;
struct du3_connection u32_desktop;
HWND u32_capture, u32_foreground;
/* fx-hlreturn round 4: the claimed foreground (internal.h u32_foreground_seen). */
HWND u32_claimed;
POINT u32_pointer;
UINT u32_screen_w = 800, u32_screen_h = 600, u32_layout;
static DWORD private_bytes;
int u32_errno;
extern DWORD w32r_gate(DWORD, DWORD, DWORD, DWORD);
extern DWORD w32r_exchange(const void *, DWORD, void *, DWORD, DWORD *);
extern DWORD W32API GetCurrentThreadId(void);
extern DWORD W32API GetCurrentProcessId(void);
static void pause_ms(DWORD n) { w32r_gate(CIUKI_SYS_SLEEP_MS, n, 0, 0); }
static BOOL surface(UINT w, UINT h, struct u32_surface *s) {
  int fd = (int)w32r_gate(CIUKI_SYS_SURFACE_CREATE, w, h, 1);
  if (fd < 0)
    return u32_fail(8);
  struct ciuki_surface_info i = {.size = sizeof(i)};
  if ((int)w32r_gate(CIUKI_SYS_SURFACE_INFO, fd, U32_PTR(&i), 0) < 0) {
    w32r_gate(CIUKI_SYS_CLOSE, fd, 0, 0);
    return u32_fail(8);
  }
  DWORD address = w32r_gate(CIUKI_SYS_SURFACE_MAP, fd, 3, 0);
  if ((int32_t)address < 0) {
    w32r_gate(CIUKI_SYS_CLOSE, fd, 0, 0);
    return u32_fail(8);
  }
  *s = (struct u32_surface){
      (void *)(uintptr_t)address, w, h, i.stride, i.format, fd};
  return 1;
}
static void drop_surface(struct u32_surface *s) {
  if (s->pixels) {
    w32r_gate(CIUKI_SYS_MUNMAP, U32_PTR(s->pixels),
              (s->pitch * s->height + 4095) & ~4095u, 0);
    if (s->fd >= 0)
      w32r_gate(CIUKI_SYS_CLOSE, s->fd, 0, 0);
  }
  w32_fill(s, 0, sizeof(*s));
  s->fd = -1;
}
static void release_descriptor(struct u32_surface *s) {
  if (s->fd >= 0)
    w32r_gate(CIUKI_SYS_CLOSE, s->fd, 0, 0);
  s->fd = -1;
}
static DWORD current_tid(void) { return GetCurrentThreadId(); }
static DWORD current_pid(void) { return GetCurrentProcessId(); }
static DWORD ticks(void) { return GetTickCount(); }
/* Legacy explicit process-local yield backend. Empty message polls no
 * longer invoke this hook (fx-hlaccel). */
static void yield_processor(void) {
  struct ciuki_w32_system_args a = {.action = W32_S_YIELD, .value = W32_S_YIELD_PROCESS};
  a.header = (struct ciuki_w32_header){1, sizeof(a), W32_SYSTEM, 0};
  w32_ciuki_call(&a, sizeof(a));
}
/* fx-q3msg: the kernel maps the page in every Win32 process
 * (proc/win32/sections.c w32_status_map). */
static const volatile struct ciuki_w32_queue_status *queue_status(void) {
  return (const volatile struct ciuki_w32_queue_status *)(uintptr_t)CIUKI_W32_QUEUE_STATUS;
}
struct u32_backend u32_backend = {w32_ciuki_call, w32r_gate,    w32r_exchange,
                                  current_tid,    current_pid,  ticks,
                                  surface,        drop_surface, pause_ms,
                                  release_descriptor, yield_processor, queue_status};
void u32_set_backend(const struct u32_backend *b) {
  if (b)
    u32_backend = *b;
}
void u32_set_gdi(const struct u32_gdi *g) {
  u32_gdi = g && g->version >= 1 && g->version <= 7 ? g : 0; /* q3exec4: v3 adds visible; fx-wormsauto: v4 retarget; fx-hlplay: v5 touched, v6 move, v7 copy */
}
/* fx-safedisc round 7: the lock word, the recursion depth and the count of
 * waiters are USER-internal globals, so the header's inline fast path
 * (internal.h u32_enter/u32_leave, the U32_GUARD of every export) reaches
 * them; the bodies below still run every contended or handed-off
 * acquisition. Release also drains the bounded diagnostic snapshots. */
volatile DWORD u32_lock_owner;
UINT u32_lock_depth;
/* fx-hlblack3: the USER lock is handed to a thread that waits for it.
 *
 * A waiter polls the owner word every millisecond (pause). A holder that
 * releases the lock and takes it again at once (a PeekMessage polling loop:
 * the Half-Life launcher's idle loop calls ShowWindow twice and PeekMessage
 * once about 4800 times a second) owns it at nearly every instant a waiter
 * looks: the waiter loses for as long as the loop runs. Trial upd13g, the
 * launcher's menu: CIUKI_SYS_SLEEP_MS 280-320 calls a second and 700-890 ms
 * a second blocked ("[3d] ops ... 65535.4:286/747"), the animation thread
 * (comctl32 SysAnimate32) at 1-76 ms of CPU a second, one frame presented
 * every 0.5-2.6 s ("present-cadence ... avg_us=1658628"). Until package
 * upd13c an empty PeekMessage yielded with USER released, which let the
 * waiter in; fx-hlaccel removed that yield (a poll keeps its quantum).
 *
 * Windows: a thread blocked on a synchronisation object is made ready when
 * the object is released and its priority is boosted, so it runs before a
 * compute-bound releaser can take the object again (Microsoft Learn,
 * "Priority Boosts": "when a wait condition for a blocked thread is
 * satisfied, the scheduler boosts the priority of the thread";
 * https://learn.microsoft.com/en-us/windows/win32/procthread/priority-boosts).
 * Wine 10.0 keeps USER's state under a critical section whose waiters block
 * in the kernel and are woken at the release (dlls/ntdll/sync.c
 * RtlpWaitForCriticalSection / RtlpUnWaitCriticalSection).
 *
 * Here: a release with waiters stores U32_HANDOFF instead of 0 and counts
 * the handoff. Only a thread that was already waiting takes a handed-off
 * lock; a thread that arrives and finds this handoff pending (the releaser
 * coming back) waits for the next one. Without waiters nothing changes: one
 * atomic load at the release, so a single-threaded polling loop (Quake III)
 * pays nothing and never yields. A waiter that died while it waited
 * (TerminateThread) is outlived: after U32_HANDOFF_SPINS polls of the same
 * pending handoff the arriving thread takes the lock and the count of
 * waiters starts again. */
#define U32_HANDOFF 0xffffffffu
#define U32_HANDOFF_SPINS 16u
volatile DWORD u32_lock_waiters;
static volatile DWORD lock_handoffs;
/* fx-hlmenu9 round 2: serial queue admission may sleep. Capture only values
 * under USER; detach the entire bounded batch before releasing ownership.
 * No window pointer survives output or a reentrant diagnostic callback. */
#define U32_DEFERRED_MAX 4u
struct deferred_record {
  BOOL show;
  DWORD object, tid, owner, start, end, visible, suppressed;
};
static struct deferred_record deferred[U32_DEFERRED_MAX];
UINT u32_deferred_count;
static void defer_record(struct deferred_record record) {
  static struct { DWORD second; UINT records, dropped; } budget[2];
  UINT type=!!record.show;
  if ((DWORD)(record.end-record.start)<50) return;
  if ((DWORD)(record.end-budget[type].second)>=1000) {
    budget[type].second=record.end;
    budget[type].records=0;
  }
  if (budget[type].records>=2 || u32_deferred_count>=U32_DEFERRED_MAX) {
    budget[type].dropped++;
    return;
  }
  record.suppressed=budget[type].dropped;
  budget[type].dropped=0;
  budget[type].records++;
  deferred[u32_deferred_count++]=record;
}
void u32_defer_first_show(HWND h, DWORD tid, DWORD start, DWORD end, BOOL visible) {
  defer_record((struct deferred_record){.show=1,.object=U32_PTR(h),.tid=tid,
      .start=start,.end=end,.visible=!!visible});
}
/* Keep the lock/first-show rate budgets independent of ordinary output.
 * The debug gate accepts at most 240 bytes. All payloads here are copies,
 * including the class, title and dialog text of disappearing windows. */
#define U32_OUTPUT_MAX 8u
struct user_output {
  enum { OUTPUT_LINE, OUTPUT_UI, OUTPUT_STUB, OUTPUT_WARNING, OUTPUT_PAINT, OUTPUT_GDI } type;
  union { char line[CIUKI_DEBUG_WRITE_MAX+1]; struct ciuki_w32_ui_diagnostic ui; };
};
static struct user_output output[U32_OUTPUT_MAX];
static UINT output_count,output_dropped;
static volatile DWORD presenter_dropped;
static BOOL paint_reports,gdi_reports;
BOOL u32_output_pending;
static BOOL owns_user(void) {
  return __atomic_load_n(&u32_lock_owner,__ATOMIC_ACQUIRE)==u32_tid();
}
static struct user_output *reserve_output(void) {
  if (output_count==U32_OUTPUT_MAX) {output_dropped++;return 0;}
  u32_output_pending=1;
  return &output[output_count++];
}
static void copy_output(struct user_output *r,const char *line) {
  UINT n=0;
  while (n+1<sizeof(r->line) && line[n]) {r->line[n]=line[n];n++;}
  r->line[n]=0;
}
static void W32API emit_output(const void *);
static BOOL defer_output(const struct user_output *record) {
  /* A warning before acquisition (or output detached by GDI) has no USER
   * queue protection. The presenter cannot wait for serial admission. */
  if (u32_is_presenter() && !owns_user()) {
    __atomic_add_fetch(&presenter_dropped,1,__ATOMIC_RELAXED);
    return 1;
  }
  if (!owns_user()) return u32_gdi_defer_output(emit_output,record,sizeof(*record));
  struct user_output *r=reserve_output();
  if (r) *r=*record;
  return 1;
}
BOOL u32_defer_line(const char *line) {
  struct user_output r={.type=OUTPUT_LINE};
  copy_output(&r,line);
  return defer_output(&r);
}
void u32_notice(const char *event,const char *detail) {
  struct user_output r={.type=event[0]=='s' ? OUTPUT_STUB : OUTPUT_WARNING};
  copy_output(&r,detail);
  if (!defer_output(&r)) w32_diag(event,"user32.dll",detail);
}
static void send_ui(const struct ciuki_w32_ui_diagnostic *ui) {
  struct ciuki_w32_diagnostic a={.header={1,sizeof(a),W32_DIAGNOSTIC,0},.kind=CIUKI_W32_DIAG_UI};
  w32_copy(a.payload,ui,sizeof(*ui));
  u32_backend.call(&a,sizeof(a));
}
void u32_ui_record(const struct ciuki_w32_ui_diagnostic *ui) {
  struct user_output r={.type=OUTPUT_UI,.ui=*ui};
  if (!defer_output(&r)) send_ui(ui);
}
static void drain_paint(void) {
  struct ciuki_w32_diagnostic a={.header={1,sizeof(a),W32_DIAGNOSTIC,0},.kind=CIUKI_W32_DIAG_PAINT};
  w32_put32(a.payload,CIUKI_W32_PAINT_DRAIN);
  u32_backend.call(&a,sizeof(a));
}
void u32_paint_report_pending(void) {
  if (u32_is_presenter()) {
    /* Kernel snapshots belong to their publishing thread. Retire this
     * thread's bounded reports without entering the serial sink; the
     * kernel counts each discard in the next paint summary. */
    struct ciuki_w32_diagnostic a={.header={1,sizeof(a),W32_DIAGNOSTIC,0},.kind=CIUKI_W32_DIAG_PAINT};
    w32_put32(a.payload,CIUKI_W32_PAINT_DISCARD);
    u32_backend.call(&a,sizeof(a));
    return;
  }
  if (owns_user()) u32_output_pending=paint_reports=1;
  else {
    const struct user_output r={.type=OUTPUT_PAINT};
    if (!defer_output(&r)) drain_paint();
  }
}
/* The callback runs on the drawing thread and may hold GDI. Only inspect
 * ownership. A held end marker still closes the kernel's CPU interval now. */
static BOOL gdi_marker(const char *phase) {
  struct ciuki_w32_diagnostic a={.header={1,sizeof(a),W32_DIAGNOSTIC,0},.kind=1};
  extern int wsprintfA(char *,const char *,...);
  wsprintfA((char *)a.payload,"gdi-cpu check=%s module=gdi32.dll",phase);
  return !u32_backend.call(&a,sizeof(a)) && a.status;
}
BOOL u32_gdi_diagnostic(const char *line,const char *phase) {
  if (line) return u32_defer_line(line);
  if (!owns_user()) {
    if (u32_is_presenter() && !__builtin_strcmp(phase,"flush")) {
      __atomic_add_fetch(&presenter_dropped,1,__ATOMIC_RELAXED);
      return 1;
    }
    if (__builtin_strncmp(phase,"held:",5)) return 0;
    DWORD saved=GetLastError();
    BOOL ready=gdi_marker(phase);
    SetLastError(saved);
    return ready ? 2 : 1; /* GDI queues only an actual report, never a blit */
  }
  DWORD saved=GetLastError();
  if (!__builtin_strcmp(phase,"flush") || gdi_marker(phase)) u32_output_pending=gdi_reports=1;
  SetLastError(saved);
  return 1;
}
static void W32API emit_output(const void *data) {
  const struct user_output *r=data;
  if (defer_output(r)) return;
  if (r->type==OUTPUT_UI) send_ui(&r->ui);
  else if (r->type==OUTPUT_PAINT) drain_paint();
  else if (r->type==OUTPUT_GDI) gdi_marker("flush");
  else if (r->type==OUTPUT_LINE) u32_debug_line(r->line);
  else w32_diag(r->type==OUTPUT_STUB ? "stub" : "warning","user32.dll",r->line);
}
static void release_owner(void) {
  BOOL present=u32_presentation_pending;
  if (__atomic_exchange_n(&u32_drawing_pending,0,__ATOMIC_ACQ_REL)) present=1;
  u32_presentation_pending=0;
  if (__atomic_load_n(&u32_lock_waiters, __ATOMIC_ACQUIRE)) {
    __atomic_add_fetch(&lock_handoffs, 1, __ATOMIC_ACQ_REL);
    __atomic_store_n(&u32_lock_owner, U32_HANDOFF, __ATOMIC_RELEASE);
  } else
    __atomic_store_n(&u32_lock_owner, 0, __ATOMIC_RELEASE);
  if (present) u32_presentation_start();
}
static __attribute__((noinline)) void release_with_output(void) {
  struct deferred_record batch[U32_DEFERRED_MAX];
  struct user_output lines[U32_OUTPUT_MAX];
  UINT count=u32_deferred_count,n=output_count,
      dropped=output_dropped+__atomic_exchange_n(&presenter_dropped,0,__ATOMIC_RELAXED);
  BOOL drain=paint_reports,gdi=gdi_reports;
  for (UINT i=0;i<count;i++) batch[i]=deferred[i];
  for (UINT i=0;i<n;i++) lines[i]=output[i];
  u32_deferred_count=output_count=output_dropped=0;
  u32_output_pending=paint_reports=gdi_reports=0;
  release_owner();
  /* Ownership is gone on both release paths. A peer can acquire USER
   * while admission sleeps. Reentry gets its own, independent batch. */
  extern int wsprintfA(char *,const char *,...);
  DWORD saved=GetLastError();
  if (drain) {const struct user_output r={.type=OUTPUT_PAINT};emit_output(&r);}
  if (gdi) {const struct user_output r={.type=OUTPUT_GDI};emit_output(&r);}
  for (UINT i=0;i<n;i++) emit_output(&lines[i]);
  if (dropped) {
    char line[80];
    wsprintfA(line,"[user32] diagnostics suppressed=%u",dropped);
    u32_debug_line(line);
  }
  if (count) {
    for (UINT i=0;i<count;i++) {
      const struct deferred_record *r=&batch[i];
      char line[224];
      if (r->show)
        wsprintfA(line,"[user32] first-show hwnd=%u tid=%u start_ms=%u end_ms=%u wall_ms=%u visible=%u suppressed=%u",
            r->object,r->tid,r->start,r->end,r->end-r->start,r->visible,r->suppressed);
      else
        wsprintfA(line,"[user32] lock-wait tid=%u object=%08x first_owner=%u start_ms=%u end_ms=%u wall_ms=%u suppressed=%u",
            r->tid,r->object,r->owner,r->start,r->end,r->end-r->start,r->suppressed);
      u32_debug_line(line);
    }
  }
  SetLastError(saved);
}
void u32_lock_release(void) {
  /* Keep the queue for a releasing application thread. This covers every
   * outer release and temporary USER suspension, not just the worker loop. */
  if (u32_is_presenter()) {release_owner();return;}
  if (u32_deferred_count || u32_output_pending) release_with_output();
  else release_owner();
}
static void waiter_leave(void) {
  DWORD n = __atomic_load_n(&u32_lock_waiters, __ATOMIC_ACQUIRE);
  while (n && !__atomic_compare_exchange_n(&u32_lock_waiters, &n, n - 1, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
  }
}
void u32_lock(void) {
  DWORD tid = u32_tid();
  if (__atomic_load_n(&u32_lock_owner, __ATOMIC_ACQUIRE) == tid) {
    u32_lock_depth++;
    return;
  }
  if (__sync_bool_compare_and_swap(&u32_lock_owner, 0, tid)) {
    u32_lock_depth = 1;
    return;
  }
  /* fx-cdclose: a USER wait that lasts about a second is a lock-order
   * fault, never a busy window (a holder releases USER around every wait).
   * Name it once per acquisition instead of spinning silently. */
  unsigned spins = 0, pending = 0;
  DWORD started=u32_ticks(),first_owner=__atomic_load_n(&u32_lock_owner,__ATOMIC_ACQUIRE);
  /* The handoff this thread found pending when it arrived is not its own. */
  BOOL arrived = __atomic_load_n(&u32_lock_owner, __ATOMIC_ACQUIRE) == U32_HANDOFF;
  DWORD seen = __atomic_load_n(&lock_handoffs, __ATOMIC_ACQUIRE);
  __atomic_add_fetch(&u32_lock_waiters, 1, __ATOMIC_ACQ_REL);
  for (;;) {
    DWORD held = __atomic_load_n(&u32_lock_owner, __ATOMIC_ACQUIRE);
    if (held == U32_HANDOFF) {
      BOOL later = __atomic_load_n(&lock_handoffs, __ATOMIC_ACQUIRE) != seen;
      if (!arrived || later) {
        if (__sync_bool_compare_and_swap(&u32_lock_owner, U32_HANDOFF, tid))
          break;
      } else if (++pending >= U32_HANDOFF_SPINS &&
                 __sync_bool_compare_and_swap(&u32_lock_owner, U32_HANDOFF, tid)) {
        __atomic_store_n(&u32_lock_waiters, 1, __ATOMIC_RELEASE); /* its waiters are gone */
        break;
      }
    } else if (!held) {
      if (__sync_bool_compare_and_swap(&u32_lock_owner, 0, tid))
        break;
    } else if (held != tid && w32_exit_takeover() &&
               __sync_bool_compare_and_swap(&u32_lock_owner, held, tid)) {
      /* fx-exitproc: in DLL_PROCESS_DETACH after ExitProcess terminated the
       * other threads, a held USER lock belongs to a dead thread. */
      break;
    }
    if (++spins == 1000)
      u32_notice("warning", "user-lock-wait");
    u32_backend.pause(1);
  }
  waiter_leave();
  u32_lock_depth = 1;
  /* USER's polling wait is a Sleep in the kernel trace, not a WORD wait.
   * Snapshot its identity after acquisition; output waits until release.
   * FIRST is an observation, not an ownership history. */
  DWORD ended=u32_ticks();
  defer_record((struct deferred_record){.object=U32_PTR(&u32_lock_owner),.tid=tid,
      .owner=first_owner,.start=started,.end=ended});
}
void u32_unlock(int *unused) {
  (void)unused;
  if (!--u32_lock_depth)
    u32_lock_release();
}
/* fx-hlplay: the rest of this thread's quantum goes to another ready thread
 * (kernel task_yield through W32_S_YIELD, as SwitchToThread); USER stays
 * free meanwhile. */
void u32_yield(void) {
  if (!u32_backend.yield)
    return;
  UINT saved = u32_suspend();
  u32_backend.yield();
  u32_resume(saved);
}
/* fx-hlplay: the USER lock only when no thread (this one included) holds
 * it; released with u32_unlock. */
BOOL u32_try_lock(void) {
  DWORD tid = u32_tid();
  if (!__sync_bool_compare_and_swap(&u32_lock_owner, 0, tid))
    return 0;
  u32_lock_depth = 1;
  return 1;
}
UINT u32_suspends;
UINT u32_suspend(void) {
  if (__atomic_load_n(&u32_lock_owner, __ATOMIC_ACQUIRE) != u32_tid())
    return 0;
  u32_suspends++;   /* fx-turncost: under the lock, before its release */
  UINT n = u32_lock_depth;
  u32_lock_depth = 0;
  u32_lock_release(); /* fx-hlblack3: a waiter takes it before this thread's u32_resume */
  return n;
}
/* f5-19b P2 wait hooks (w/user_surface.h): called with the USER lock
 * released, so a Win16 host's token is never taken under it. */
static const struct u32_wait_hooks *volatile wait_hooks;
void W32API CiukiUserSetWaitHooks(const struct u32_wait_hooks *h) {
  wait_hooks = h && h->version == 1 && h->before_block && h->after_block ? h : 0;
}
/* The table read at the start is the one that ends the block, so a pair
 * never splits when the host replaces the table meanwhile. */
const struct u32_wait_hooks *u32_block_begin(void) {
  const struct u32_wait_hooks *h = wait_hooks;
  if (h) h->before_block();
  return h;
}
void u32_block_end(const struct u32_wait_hooks *h) {
  if (h) h->after_block();
}
void u32_resume(UINT n) {
  if (n) {
    u32_lock();
    u32_lock_depth = n;
  }
}
BOOL u32_fail(DWORD e) {
  SetLastError(e);
  return 0;
}
void *u32_alloc(DWORD n) {
  U32_GUARD;
  if (private_bytes > 4 * 1024 * 1024 - 8 ||
      n > 4 * 1024 * 1024 - private_bytes - 8)
    return (void *)(uintptr_t)u32_fail(8);
  DWORD *p = HeapAlloc(GetProcessHeap(), 8, n + 8);
  if (!p) {
    u32_fail(8);
    return 0;
  }
  p[0] = n;
  private_bytes += n + 8;
  return p + 2;
}
void u32_free(void *v) {
  U32_GUARD;
  if (v) {
    DWORD *p = (DWORD *)v - 2;
    private_bytes -= p[0] + 8;
    HeapFree(GetProcessHeap(), 0, p);
  }
}
DWORD u32_tid(void) { return u32_backend.tid(); }
DWORD u32_pid(void) { return u32_backend.pid(); }
DWORD u32_ticks(void) { return u32_backend.ticks(); }
struct u32_thread *u32_thread_for(DWORD id) {
  for (UINT i = 0; i < U32_THREADS; i++)
    if (threads[i].id == id)
      return &threads[i];
  for (UINT i = 0; i < U32_THREADS; i++)
    if (!threads[i].id) {
      threads[i].id = id;
      threads[i].input = &threads[i].own_input;
      threads[i].cursor = (HCURSOR)(uintptr_t)32512u;
      return &threads[i];
    }
  u32_fail(8);
  return 0;
}
struct u32_thread *u32_thread(void) {
  struct u32_thread *t=u32_thread_for(u32_tid());
  if(t && !t->input_attempted && !t->input_busy && !u32_exiting) {
#ifdef W32_HOST_MODEL
    if(!u32_connected())return t; /* legacy host transports have no desktop server */
#else
    t->input_busy=1;
    BOOL ready=u32_connect();
    t->input_busy=0;
    if(!ready)return t;
#endif
    t->input_attempted=1;
    t->input_registered=u32_shared_input(t,CIUKI_USER_INPUT_REGISTER,0,0);
#ifndef W32_HOST_MODEL
    if(!t->input_registered)t->input_attempted=0;
#endif
  }
  return t;
}
void u32_shared_input_answer(const struct ciuki_user_input *r,DWORD token) {
  for(UINT i=0;token && i<U32_THREADS;i++)if(threads[i].input_busy && threads[i].input_target==r->tid && threads[i].input_token==token)
    threads[i].input_reply=*r;
  struct u32_thread *t=u32_existing_thread(r->tid);
  if(!t)return;
  /* fx-q3fps30: CHECK's mask is its result, not the group's state. */
  if(r->action!=CIUKI_USER_INPUT_CHECK)t->input_private=!!(r->mask&CIUKI_USER_INPUT_PRIVATE);
  t->input->focus=(HWND)(uintptr_t)r->focus;
  t->input->focus_tid=r->focus_tid;
  t->input->active=(HWND)(uintptr_t)r->active;
  t->input->active_background=(HWND)(uintptr_t)r->background;
  for(UINT k=0;k<256;k++) {
    UINT bits=(r->keys[k/4]>>((k%4)*2))&3;
    t->input->keys[k]=(bits&1) | (bits&2 ? 128 : 0);
  }
  /* A native activation or an application callback may mutate input while
   * this thread waits for the server. Preserve those newer fields until
   * the outer request has returned, then publish them separately. */
  if(t->input_pending&CIUKI_USER_INPUT_FOCUS){t->input->focus=t->pending_input.focus;t->input->focus_tid=t->pending_input.focus_tid;}
  if(t->input_pending&CIUKI_USER_INPUT_ACTIVE){t->input->active=t->pending_input.active;t->input->active_background=t->pending_input.active_background;}
  if(t->input_pending&CIUKI_USER_INPUT_KEYS)w32_copy(t->input->keys,t->pending_input.keys,256);
}
static BOOL shared_input_request(struct u32_thread *t,UINT action,DWORD from,DWORD peer,UINT mask) {
  if(!t || t->input_busy || u32_exiting)return 0;
  t->input_busy=1;
  t->input_target=from;
  HWND own_capture=u32_capture_of(t);   /* fx-deskfocus round 3: this thread input's capture */
  struct ciuki_user_input q={.version=CIUKI_USER_INPUT_VERSION,.size=sizeof(q),
      .action=action,.tid=from,.peer_tid=peer,.mask=mask,
      .focus=U32_PTR(t->input->focus),.active=U32_PTR(t->input->active),
      .background=U32_PTR(t->input->active_background),.capture=U32_PTR(own_capture)};
  q.focus_tid=GetWindowThreadProcessId(t->input->focus,0);
  q.active_tid=GetWindowThreadProcessId(t->input->active,0);
  q.capture_tid=GetWindowThreadProcessId(own_capture,0);
  for(UINT k=0;k<256;k++)q.keys[k/4]|=((t->input->keys[k]&1) | (t->input->keys[k]&128 ? 2 : 0))<<((k%4)*2);
  t->input_reply.action=0;
  t->input_token=0;
  BOOL ok=u32_wire_token(0,DESK_V3_THREAD_INPUT,&q,sizeof(q),-1,&t->input_token);
  t->input_busy=0;t->input_target=0;t->input_token=0;
  BOOL complete=ok && (action==CIUKI_USER_INPUT_REMOVE || t->input_reply.action==action);
  /* fx-q3fps30: a refused or lost request leaves the local record unproven;
   * the next read asks the desktop again. */
  if(!complete && from==t->id)t->input_private=0;
  UINT pending=t->input_pending;t->input_pending=0;
  struct ciuki_user_input answer=t->input_reply;
  if(complete && pending && action!=CIUKI_USER_INPUT_REMOVE &&
     !(t->input_private && pending==CIUKI_USER_INPUT_KEYS)) {
    shared_input_request(t,CIUKI_USER_INPUT_SET,t->id,0,pending);
    t->input_reply=answer;
  }
  return complete;
}
/* fx-q3fps30: on Windows a thread's input state (focus, active window,
 * capture, key state) belongs to the thread's own input queue: the key state
 * "changes as a thread reads key messages from its message queue" (GetKeyState)
 * and is shared only between attached threads (AttachThreadInput), so reading
 * it is no request to another process; Wine likewise reads it from the thread
 * input's shared memory instead of its server (win32u NtUserGetKeyState; see
 * docs/validation/fx-q3fps30.md). The desktop holds that record here
 * because attached threads of several processes share one. While the desktop
 * reports the thread alone in its group (input_private), nothing but the
 * thread's own requests can change the record, so a GET would return what the
 * thread already has: it is answered locally (returns 0: no reply was read).
 * Before, every key message cost two round trips (GET, SET KEYS) and each
 * one a turn of the desktop while a game held the display. */
unsigned u32_input_local_reads, u32_input_local_keys, u32_input_round_trips;
BOOL u32_shared_input(struct u32_thread *t,UINT action,DWORD peer,UINT mask) {
  if(!t)return 0;
  if(action==CIUKI_USER_INPUT_GET && t->input_registered && t->input_private && !t->input_busy && !t->input_pending) {
    u32_input_local_reads++;return 0;
  }
  u32_input_round_trips++;
  return shared_input_request(t,action,t->id,peer,mask);
}
/* fx-q3load: GetFocus, GetActiveWindow, GetCapture and GetKeyState read the
 * calling thread's input state. Windows keeps that state with the thread's
 * message queue (Microsoft Learn, GetFocus: the window with the focus "if
 * the window is attached to the calling thread's message queue"); Wine 10.0
 * reads the key state from the thread's shared input object and asks its
 * server only when that object says so (dlls/win32u/input.c
 * NtUserGetKeyState). Every
 * such call was a synchronous request to the desktop here, 2-4 ms each on the
 * trial machine with the desktop turn it wakes: Quake III's console window
 * made about 270 a second for 21 s of a map load (EDIT asks for the focus on
 * every EM_REPLACESEL, EM_LINESCROLL and EM_SCROLLCARET). The desktop's copy
 * of a thread's record changes only by that thread's own SET or by a member
 * of its attachment group; it notifies every other member of each change,
 * and says in every answer and notice whether the group has another member
 * (CIUKI_USER_INPUT_PRIVATE, fx-q3fps30).
 * A thread alone in its group therefore holds the current record already.
 * A thread in a shared group (AttachThreadInput) still asks, as before. */
#ifdef W32_HOST_MODEL
BOOL u32_before_q3load;
#endif
BOOL u32_input_current(struct u32_thread *t) {
  if(!t || !t->input_registered)return 0;
#ifdef W32_HOST_MODEL
  if(u32_before_q3load)return shared_input_request(t,CIUKI_USER_INPUT_GET,t->id,0,0);
#endif
  /* upd13g integration: fx-q3fps30's CIUKI_USER_INPUT_PRIVATE carries the
   * group state (a thread counts as alone only after the desktop said so);
   * u32_shared_input answers a private thread's GET locally. */
  return u32_shared_input(t,CIUKI_USER_INPUT_GET,0,0);
}
void u32_shared_input_set(struct u32_thread *t,UINT mask) {
  if(t && t->input_busy) {t->pending_input=*t->input;t->input_pending|=mask;return;}
  /* fx-q3fps30: the key state of a private input has no reader but its own
   * thread (the desktop routes by focus, and an attach clears both groups'
   * keys, as AttachThreadInput resets the key state on Windows). */
  if(t && t->input_registered && t->input_private && mask==CIUKI_USER_INPUT_KEYS) { u32_input_local_keys++;return; }
  if(t && t->input_registered)u32_shared_input(t,CIUKI_USER_INPUT_SET,0,mask);
}
struct u32_thread *u32_existing_thread(DWORD id) {
  for (UINT i=0;i<U32_THREADS;i++) if (threads[i].id==id) return &threads[i];
  return 0;
}
/* fx-wormsmouse round 3: this process's thread slot I (0..U32_THREADS-1), or 0 when unused. */
struct u32_thread *u32_thread_slot(UINT i) { return i<U32_THREADS && threads[i].id ? &threads[i] : 0; }
/* Input attachment is a graph: removing A-B must preserve an A-C-B path.
 * State lives in a member's embedded record; rebuild before a member exits. */
static uint8_t input_edges[U32_THREADS][U32_THREADS];
BOOL u32_input_attached(DWORD a, DWORD b) {
  if(!a || !b)return 0;
  if(a==b)return 1;
  struct u32_thread *current=u32_existing_thread(u32_tid());
  if(current && current->input_registered && !current->input_busy) {
    /* fx-q3fps30: a private input is attached to no other thread. */
    if(current->input_private && (a==current->id || b==current->id))return 0;
    return shared_input_request(current,CIUKI_USER_INPUT_CHECK,a,b,0) && current->input_reply.mask;
  }
  struct u32_thread *x = u32_existing_thread(a), *y = u32_existing_thread(b);
  return x && y && x->input == y->input;
}
static void input_rebuild(struct u32_input_state *a, struct u32_input_state *b) {
  struct u32_input_state state[U32_THREADS];
  uint8_t visited[U32_THREADS] = {0};
  for (UINT i=0;i<U32_THREADS;i++)
    if (threads[i].id) {
      state[i] = *threads[i].input;
      if (threads[i].input==a || threads[i].input==b) w32_fill(state[i].keys,0,sizeof(state[i].keys));
    }
  for (UINT i=0;i<U32_THREADS;i++) if (threads[i].id && !visited[i]) {
    UINT members[U32_THREADS], count=1;
    members[0]=i; visited[i]=1;
    for (UINT j=0;j<count;j++) for (UINT k=0;k<U32_THREADS;k++)
      if (threads[k].id && !visited[k] && input_edges[members[j]][k]) {
        visited[k]=1; members[count++]=k;
      }
    threads[i].own_input=state[i];
    struct u32_input_state *shared=&threads[i].own_input;
    for (UINT j=0;j<count;j++) threads[members[j]].input=shared;
  }
  /* All memberships must be published before pruning a split component. */
  for (UINT i=0;i<U32_THREADS;i++) if (threads[i].id) {
    struct u32_input_state *shared=threads[i].input;
    struct u32_window *f=u32_window(shared->focus), *active=u32_window(shared->active);
    if (!f || !u32_input_attached(f->tid, threads[i].id)) shared->focus=0;
    if (!active || !u32_input_attached(active->tid, threads[i].id)) shared->active=0;
    struct u32_window *background=u32_window(shared->active_background);
    if (!background || !u32_input_attached(background->tid,threads[i].id))shared->active_background=0;
  }
}
BOOL W32API AttachThreadInput(DWORD from, DWORD to, BOOL attach) {
  U32_GUARD;
  struct u32_thread *caller=u32_thread();
  if(caller && caller->input_registered) {
    if(!from || from==to)return 0;
    return shared_input_request(caller,attach ? CIUKI_USER_INPUT_ATTACH : CIUKI_USER_INPUT_DETACH,from,to,0);
  }
  struct u32_thread *a=u32_existing_thread(from), *b=u32_existing_thread(to);
  if (!from || from==to || !a || !b) return 0;
  UINT x=(UINT)(a-threads), y=(UINT)(b-threads);
  if (attach) {
    if (input_edges[x][y]==255) return 0;
    struct u32_input_state merged=*b->input;
    if (!merged.focus) merged.focus=a->input->focus;
    if (!merged.active) {
      merged.active=a->input->active;
      merged.active_background=a->input->active_background;
    }
    *a->input=*b->input=merged;
    input_edges[x][y]++; input_edges[y][x]++;
  } else {
    if (!input_edges[x][y]) return 0;
    input_edges[x][y]--; input_edges[y][x]--;
  }
  input_rebuild(a->input,b->input);
  return 1;
}
void u32_input_detach(DWORD id) {
  struct u32_thread *t=u32_existing_thread(id);
  if (!t) return;
  if(t->input_registered && u32_connected())u32_shared_input(t,CIUKI_USER_INPUT_REMOVE,0,0);
  UINT x=(UINT)(t-threads);
  for (UINT i=0;i<U32_THREADS;i++) input_edges[x][i]=input_edges[i][x]=0;
  input_rebuild(t->input,0);
}
void u32_keyboard_reset(void) {
  for (UINT i=0;i<U32_THREADS;i++) {
    threads[i].keyboard_layout=0;threads[i].dead_accent=0;threads[i].dead_layout=0;
  }
}
void u32_keyboard_prune(UINT mask) {
  for (UINT i=0;i<U32_THREADS;i++) {
    struct u32_thread *t=&threads[i];
    if (t->keyboard_layout && !(mask&(1u<<(t->keyboard_layout-1)))) {
      t->keyboard_layout=0;t->dead_accent=0;t->dead_layout=0;
    }
  }
}
/* fx-hlperf3: a window handle is found in O(1), as Windows finds it. On the
 * T23 (boot 197) Half-Life's level transitions spent 16.7% of their samples
 * in USER32, led by u32_root and u32_window: each lookup compared handles
 * slot by slot from the first of the 512 (a 5.7 KB record each: a cache line
 * and a TLB entry per slot), and a handle not in this process (an owner or
 * parent elsewhere, a destroyed window) walked all 512. Wine 10.0 indexes
 * its handle table by the handle's low word (dlls/win32u/window.c,
 * get_user_handle_ptr: USER_HANDLE_TO_INDEX) and checks the full handle.
 * fx-hlperf3 remembered the slot where a handle was last found (a
 * direct-mapped hint, a miss scanning the slots up to u32_window_end);
 * fx-hlfpsmerge keeps one design, fx-hlfps's exact index (window_index
 * above, kept by u32_window_index_add/drop): a hit and a miss (a destroyed
 * window, another process's handle, a slot reused by a newer window) both
 * end at the first empty probe, and every probe is checked against the
 * full handle. */
struct u32_window *u32_window(HWND h) {
  struct u32_window *found = 0;
  if (!h)
    return 0;
#ifdef W32_HOST_MODEL
  u32_window_lookups++;
  if (u32_window_hint_off) {
    for (UINT i = 0; i < U32_WINDOWS; i++) {
      u32_window_probes++;
      if (u32_windows[i].handle == h)
        return &u32_windows[i];
    }
    return 0;
  }
#endif
  for (UINT i = index_home(h), n = 0; n < U32_INDEX; n++, i = (i + 1) & (U32_INDEX - 1)) {
    UINT e = window_index[i];
#ifdef W32_HOST_MODEL
    u32_window_probes++;
#endif
    if (!e)
      break;
    if (u32_windows[e - 1].handle == h) {
      found = &u32_windows[e - 1];
      break;
    }
  }
#ifdef W32_HOST_MODEL
  if (u32_window_index_verify) {
    struct u32_window *scan = 0;
    for (UINT i = 0; i < U32_WINDOWS && !scan; i++)
      if (u32_windows[i].handle == h)
        scan = &u32_windows[i];
    if (scan != found)
      __builtin_trap(); /* a slot's handle changed without u32_window_index_add/drop */
  }
#endif
  return found;
}
struct u32_window *u32_root(struct u32_window *w) {
  for (UINT i = 0; w && w->parent && i < U32_WINDOWS; i++)
    w = u32_window(w->parent);
  return w;
}
static const uint16_t cp1252[32] = {
    0x20ac, 0x81,   0x201a, 0x192,  0x201e, 0x2026, 0x2020, 0x2021,
    0x2c6,  0x2030, 0x160,  0x2039, 0x152,  0x8d,   0x17d,  0x8f,
    0x90,   0x2018, 0x2019, 0x201c, 0x201d, 0x2022, 0x2013, 0x2014,
    0x2dc,  0x2122, 0x161,  0x203a, 0x153,  0x9d,   0x17e,  0x178};
unsigned u32_scalar(uint8_t c) {
  return c >= 128 && c < 160 ? cp1252[c - 128] : c;
}
int u32_ansi(unsigned c) {
  if (c < 128 || (c >= 160 && c <= 255))
    return c;
  for (UINT i = 0; i < 32; i++)
    if (cp1252[i] == c)
      return 128 + i;
  return '?';
}
UINT u32_utf8(char *out, UINT cap, const char *s) {
  UINT n = 0;
  for (; s && *s; s++) {
    unsigned c = u32_scalar((uint8_t)*s), need = c < 128 ? 1 : c < 2048 ? 2 : 3;
    if (c < 32 || c == 127 || (c >= 128 && c < 160))
      c = '?', need = 1;
    if (n + need >= cap)
      break;
    if (need == 3)
      out[n++] = 0xe0 | (c >> 12), out[n++] = 0x80 | ((c >> 6) & 63),
      out[n++] = 0x80 | (c & 63);
    else if (need == 2)
      out[n++] = 0xc0 | (c >> 6), out[n++] = 0x80 | (c & 63);
    else
      out[n++] = c;
  }
  out[n] = 0;
  return n;
}
/* fx-xprocwin round 7: w32srv requests made by this process (a host count:
 * fx-wormsplay measured ~350 a second from per-frame IsWindow /
 * IsWindowVisible on other processes' handles). */
UINT u32_directory_rpcs;
/* The highest window handle w32srv has named to this process (its own
 * allocations and the records it read). w32srv hands out window handles
 * from a counter that only grows (apps/w32srv/directory.c wr_new_id; the
 * reserved block is checkpointed, so a restarted server continues above
 * it): a handle at or below this one that w32srv no longer knows was
 * destroyed and names no window again, so its "invalid window" answer can be
 * kept (u32_directory_window). A higher handle may not exist yet and is
 * always asked. */
static uint32_t directory_highest;
/* The largest reply w32srv gives to OP (w32/server.h
 * w32r_directory_reply_max). The transport refuses a reply larger than the
 * capacity it is given and drops the channel (ntdll server.c progress), so
 * the bound is the server's own; other operations keep W32R_MAX. */
static DWORD reply_bound(UINT op) {
  return op >= W32R_ATOM_ADD && w32r_directory_reply_max(op) < W32R_DATA
             ? sizeof(struct w32r_reply) + w32r_directory_reply_max(op)
             : W32R_MAX;
}
BOOL u32_directory(UINT op, HWND h, DWORD index, DWORD type, DWORD flags,
                   const char *name, const void *data, DWORD n,
                   struct w32r_reply *reply, void *result, DWORD cap) {
  char utf8[1021];
  u32_utf8(utf8, sizeof(utf8), name ? name : "");
  return u32_directory_utf8(op,h,index,type,flags,utf8,data,n,reply,result,cap);
}
BOOL u32_directory_utf8(UINT op, HWND h, DWORD index, DWORD type, DWORD flags,
                   const char *name, const void *data, DWORD n,
                   struct w32r_reply *reply, void *result, DWORD cap) {
  /* fx-w32first: a directory read sees this process's deferred changes. */
  if (u32_sync_deferred && (op == W32R_WINDOW_GET || op == W32R_WINDOW_ENUM || op == W32R_WINDOW_CLASS ||
                            op == W32R_WINDOW_CHILDREN))
    u32_sync_flush();
  const char *utf8=name ? name : "";
  unsigned length=w32_strlen(utf8);
  if (length>1020) return u32_fail(87);
  DWORD len = w32_strlen(utf8) + 1,
        total = sizeof(struct w32r_request) + 1 + len + n, bound = reply_bound(op);
  /* fx-xprocwin round 7: one heap block of the request and the largest
   * reply w32srv can give to OP (no 64 KiB reply buffer per lookup). */
  uint8_t *in = u32_alloc(total + bound), *out = in ? in + total : 0;
  if (!in)
    return 0;
  struct w32r_request r = {.version = 1,
                           .op = op,
                           .key = U32_PTR(h),
                           .index = index,
                           .type = type,
                           .flags = flags,
                           .path_bytes = 1,
                           .name_bytes = len,
                           .data_bytes = n};
  w32_copy(in, &r, sizeof(r));
  in[sizeof(r)] = 0;
  w32_copy(in + sizeof(r) + 1, utf8, len);
  if (n)
    w32_copy(in + sizeof(r) + 1 + len, data, n);
  DWORD used = 0;
  DWORD e = u32_backend.rpc(in, total, out, bound, &used);
  u32_directory_rpcs++;
  if (!e) {
    if (used < sizeof(*reply))
      e = 13;
    else {
      w32_copy(reply, out, sizeof(*reply));
      e = reply->error;
      if (!e &&
          (reply->version != 1 || reply->data_bytes > cap ||
           reply->name_bytes || used != sizeof(*reply) + reply->data_bytes))
        e = 13;
      if (!e && reply->data_bytes)
        w32_copy(result, out + sizeof(*reply), reply->data_bytes);
      if (!e && (op == W32R_WINDOW_ALLOC || op == W32R_WINDOW_GET || op == W32R_WINDOW_ENUM) &&
          reply->key > directory_highest && reply->key < 0x80000000u)
        directory_highest = reply->key;
    }
  }
  u32_free(in);
  return e ? u32_fail(e) : 1;
}
/* fx-wormsplay: window handles this process destroyed. w32srv allocates
 * handles from a counter that only grows (apps/w32srv/directory.c
 * wr_new_id), so a handle freed here names no window ever again: USER
 * answers for it as an invalid window at once, as Windows 98 does from
 * USER's own heap and Wine 10.0 from its shared handle table
 * (dlls/win32u/handle.c get_user_handle_ptr, a freed entry), without a
 * window-server round trip. Trial upd12q: Worms Armageddon's front end asks
 * IsWindow/IsWindowVisible about the controls of a closed screen on every
 * frame; each answer was a W32R_WINDOW_GET to w32srv with a 64 KiB reply
 * buffer (about 350 a second, half of the game thread's time in the
 * kernel). The ring keeps the most recent ones; an older handle is asked
 * of w32srv as before. */
#define U32_RETIRED 256
static uint32_t retired[U32_RETIRED];
static UINT retired_next;
void u32_handle_retired(HWND h) {
  if (!h)
    return;
  retired[retired_next++ % U32_RETIRED] = U32_PTR(h);
}
BOOL u32_handle_is_retired(HWND h) {
  uint32_t v = U32_PTR(h);
  if (!v)
    return 0;
  for (UINT i = 0; i < U32_RETIRED; i++)
    if (retired[i] == v)
      return 1;
  return 0;
}
BOOL u32_directory_window(HWND h, struct w32r_window *v, char *title) {
  uint8_t b[sizeof(struct w32r_window) + W32R_NAME];
  struct w32r_reply r;
  if (u32_handle_is_retired(h) && !u32_window(h))
    return u32_fail(1400); /* ERROR_INVALID_WINDOW_HANDLE, as w32srv answers */
  if (!u32_directory(W32R_WINDOW_GET, h, 0, 0, 0, "", 0, 0, &r, b, sizeof(b))) {
    /* fx-xprocwin round 7: a window another process destroyed answers as
     * invalid from now on without a round trip, as the handles this process
     * destroyed do (Windows 98 reads USER's heap, Wine 10.0 its shared
     * handle table; neither asks a server). Only a handle w32srv has
     * already issued: its handles are never reused. */
    if (GetLastError() == 1400 && U32_PTR(h) <= directory_highest)
      u32_handle_retired(h);
    return 0;
  }
  if (r.data_bytes < sizeof(*v) + 1)
    return 0;
  w32_copy(v, b, sizeof(*v));
  if (title) {
    UINT at = 0;
    const uint8_t *p = b + sizeof(*v);
    while (*p && at < 255) {
      unsigned c = *p++;
      if (c >= 0xe0) {
        c &= 15;
        c = (c << 6) | (*p++ & 63);
        c = (c << 6) | (*p++ & 63);
      } else if (c >= 0xc0) {
        c &= 31;
        c = (c << 6) | (*p++ & 63);
      }
      title[at++] = u32_ansi(c);
    }
    title[at] = 0;
  }
  return 1;
}
/* fx-claude-w32ui: the directory record (owner, parent, class, style,
 * title; no position) is sent to w32srv only when it changed. Every
 * placement called this: a window dragged at the desktop cost one
 * synchronous w32srv round trip per pointer motion (DESK_CONFIGURE ->
 * u32_set_window_pos -> here), waiting behind whatever the single-threaded
 * server was doing (an installer's registry writes). The visible-area
 * cache still follows every placement. */
static BOOL same_bytes(const void *a, const void *b, UINT n) {
  const uint8_t *x = a, *y = b;
  for (UINT i = 0; i < n; i++)
    if (x[i] != y[i])
      return 0;
  return 1;
}
/* fx-w32first: while a window is being created (CreateWindowEx, the
 * controls of a dialog template), a change to a window that already has its
 * directory record (title from WM_NCCREATE, WS_VISIBLE from the show) is
 * recorded and sent once when the outermost creation ends, instead of one
 * synchronous w32srv round trip per change. USER keeps every window of the
 * process locally, so this process sees the new state at once (Windows 98
 * keeps window management in USER itself, Resource Kit chapter 28, "Core
 * System Components"). Another process can only see it through w32srv, so
 * any directory read and any message to another thread flushes first. */
UINT u32_sync_deferred;
static DWORD hold_tid;
static UINT hold_depth;
/* One creating thread holds at a time (USER is released around desktop
 * waits, so another thread may create meanwhile: it just sends at once). */
BOOL u32_sync_begin(void) {
  DWORD tid = u32_tid();
  if (hold_depth && hold_tid != tid)
    return 0;
  hold_tid = tid;
  hold_depth++;
  return 1;
}
void u32_sync_end(BOOL held) {
  if (!held || !hold_depth)
    return;
  if (!--hold_depth) {
    hold_tid = 0;
    if (u32_sync_deferred)
      u32_sync_flush();
  }
}
#ifdef W32_HOST_MODEL
UINT u32_sync_rpcs; /* host tests: WINDOW_SET round trips sent */
#endif
static BOOL sync_now(struct u32_window *w);
/* Visibility owns these clocks, including descendants whose WS_VISIBLE
 * stays set. Placement may already have cleared the root's hold marker. */
void u32_paint_hidden(struct u32_window *hidden) {
  if (!hidden->parent) u32_paint_page_end(hidden,0);
  for (UINT i=0;i<u32_window_end;i++) {
    struct u32_window *w=&u32_windows[i];
    if (w==hidden || (w->handle && IsChild(hidden->handle,w->handle))) {
      w->paint_wait_at=w->paint_wait_progress_at=w->paint_wait_paused_at=0;
      __atomic_store_n(&w->paint_write_at,0,__ATOMIC_RELEASE);
      w->paint_hold_at=w->paint_progress_at=0;
      w->paint_hold_timed_out=0;
      w->paint_first_busy=0;
    }
  }
}
BOOL u32_sync_window(struct u32_window *w) {
  /* Style changes and desktop CONFIGURE can bypass ShowWindow. Apply the
   * same lifetime before a deferred sync, not after a future publication. */
  if (!(w->style&WS_VISIBLE) || (w->style&WS_MINIMIZE)) u32_paint_hidden(w);
  if (hold_depth && w->synced && hold_tid == u32_tid()) {
    if (!w->sync_deferred) {
      w->sync_deferred = 1;
      u32_sync_deferred++;
    }
    u32_display_cache();
    return 1;
  }
  if (w->sync_deferred) {
    w->sync_deferred = 0;
    u32_sync_deferred--;
  }
  return sync_now(w);
}
BOOL u32_sync_flush(void) {
  BOOL ok = 1;
  for (UINT i = 0; u32_sync_deferred && i < U32_WINDOWS; i++) {
    struct u32_window *w = &u32_windows[i];
    if (!w->handle || !w->sync_deferred)
      continue;
    w->sync_deferred = 0;
    u32_sync_deferred--;
    if (!sync_now(w))
      ok = 0;
  }
  return ok;
}
void u32_sync_forget(struct u32_window *w) {
  if (w->sync_deferred) {
    w->sync_deferred = 0;
    u32_sync_deferred--;
  }
}
/* fx-xprocwin: the whole directory record of a window, as Wine 10.0's
 * server keeps it for every process (server/window.c: style, ex_style, id,
 * instance, is_unicode, window and client rectangles, z-order), so another
 * process's USER answers GetWindowRect, GetClientRect, GetWindowLong,
 * GetDlgItem and the rest for it (win32u/window.c get_window_long_size,
 * get_window_rects: WND_OTHER_PROCESS asks the server). Windows 98 keeps
 * these structures in USER's heap in the shared arena every process reads
 * (Windows 98 Resource Kit, chapter 28, "Core System Components": "The
 * Windows 98 core components and shared DLLs reside in the shared address
 * space between 2 GB and 3 GB. This makes them available to all
 * applications"). The rectangles are in the parent's client coordinates,
 * screen coordinates for a top-level window. */
static BOOL password_edit(const struct u32_window *w) {
  static const char edit[] = "EDIT";
  if (!(w->style & 0x20u /* ES_PASSWORD */) || !w->cls)
    return 0;
  UINT i = 0;
  for (; edit[i]; i++) {
    char c = w->cls->name[i];
    if ((c >= 'a' && c <= 'z' ? c - 32 : c) != edit[i])
      return 0;
  }
  return !w->cls->name[i];
}
static void record_of(struct u32_window *w, struct w32r_window *v) {
  RECT inset;
  u32_client_insets(w, &inset);
  LONG width = w->rect.right - w->rect.left - inset.left - inset.right,
       height = w->rect.bottom - w->rect.top - inset.top - inset.bottom;
  LONG left = w->rect.left + inset.left, top = w->rect.top + inset.top;
  *v = (struct w32r_window){.hwnd = U32_PTR(w->handle),
                            .pid = w->pid,
                            .tid = w->tid,
                            .parent = U32_PTR(w->parent),
                            .class_atom = w->cls->atom,
                            .flags = w->style,
                            .owner = U32_PTR(w->owner),
                            .exstyle = w->exstyle,
                            .id = w->id,
                            .instance = U32_PTR(w->instance),
                            .state = (w->unicode ? W32R_WINDOW_UNICODE : 0) |
                                     ((uint32_t)(w->cls->c.cbWndExtra > 0 ? w->cls->c.cbWndExtra : 0) << W32R_WINDOW_EXTRA_SHIFT),
                            .window_left = w->rect.left,
                            .window_top = w->rect.top,
                            .window_right = w->rect.right,
                            .window_bottom = w->rect.bottom,
                            .client_left = left,
                            .client_top = top,
                            .client_right = left + (width > 0 ? width : 0),
                            .client_bottom = top + (height > 0 ? height : 0),
                            .z = w->z};
}
#define RECORD_IDENTITY ((UINT)__builtin_offsetof(struct w32r_window, window_left))
/* fx-xprocwin: a window's published text. The text of a password edit
 * control never leaves its process through the directory (another
 * process's GetWindowText reads the directory). */
static const char *published_title(const struct u32_window *w) {
  return password_edit(w) ? "" : w->title;
}
static BOOL same_title(const struct u32_window *w) {
  const char *t = published_title(w);
  for (UINT i = 0; i < sizeof(w->title); i++) {
    if (w->synced_title[i] != t[i])
      return 0;
    if (!t[i])
      return 1;
  }
  return 1;
}
/* fx-xprocwin: the geometry of a window (rectangles, stacking) is
 * published lazily, never inside the placement (fx-claude-w32ui: a window
 * dragged at the desktop made one synchronous w32srv round trip per pointer
 * motion; idle_test.inc test_placement_directory_traffic). A placement
 * only marks it (u32_geometry_touch, called by u32_display_cache, which
 * follows every placement and restacking); the changed rectangles of every
 * window of the process go to w32srv in one W32R_WINDOW_PLACE request:
 *  - when the program placed a window itself (not inside a desktop event:
 *    a drag, a zoom, the desktop's stacking), before its next message to a
 *    thread of another process and before its next reply (u32_message):
 *    a program that moves its window in a sent message, as WINHLP32 does
 *    for WinHelp's HELP_SETWINPOS, has moved it for the caller when the
 *    caller's SendMessage returns;
 *  - with any identity change of the window (WINDOW_SET carries the whole
 *    record);
 *  - at the thread's idle point (an empty PeekMessage, a message wait) once
 *    the geometry has been still for U32_GEOMETRY_SETTLE ms, or has waited
 *    U32_GEOMETRY_HOLD ms (u32_geometry_due bounds the wait): a continuous
 *    drag costs at most one request per HOLD, and none while it moves
 *    faster than SETTLE between events. */
#define U32_GEOMETRY_SETTLE 50u
#define U32_GEOMETRY_HOLD 500u
static BOOL geometry_waiting, geometry_eager;
static DWORD geometry_touched, geometry_since;
UINT u32_geometry_lazy;
#ifdef W32_HOST_MODEL
UINT u32_place_rpcs; /* host tests: W32R_WINDOW_PLACE requests sent */
#endif
void u32_geometry_touch(void) {
  DWORD now = u32_ticks();
  if (!geometry_waiting) {
    geometry_waiting = 1;
    geometry_since = now;
  }
  geometry_touched = now;
  if (!u32_geometry_lazy)
    geometry_eager = 1;
}
static BOOL geometry_flush(void);
BOOL u32_geometry_flush(void) {
  if (!geometry_eager)
    return 1;
  DWORD saved = GetLastError(); /* a flush ahead of a call never leaves its error */
  BOOL ok = geometry_flush();
  SetLastError(saved);
  return ok;
}
static BOOL geometry_flush(void) {
  geometry_waiting = geometry_eager = 0;
  DWORD self = u32_pid();
  struct w32r_window_place *batch = 0;
  UINT n = 0;
  BOOL ok = 1;
  for (UINT i = 0; i < U32_WINDOWS; i++) {
    struct u32_window *w = &u32_windows[i];
    /* A window whose record waits for the end of its creation is sent
     * whole then (u32_sync_flush); one not yet in the directory has none. */
    if (!w->handle || !w->synced || w->sync_deferred || w->pid != self || !w->cls)
      continue;
    struct w32r_window v;
    record_of(w, &v);
    if (same_bytes(&w->synced_record, &v, sizeof(v)))
      continue;
    if (!same_bytes(&w->synced_record, &v, RECORD_IDENTITY)) {
      /* an identity change nobody published (USER restacking changes the
       * topmost bit of owned windows): the whole record */
      if (!sync_now(w))
        ok = 0;
      continue;
    }
    if (!batch && !(batch = u32_alloc(W32R_PLACE_MAX * sizeof(*batch))))
      return 0;
    batch[n++] = (struct w32r_window_place){v.hwnd, v.window_left, v.window_top, v.window_right,
                                            v.window_bottom, v.client_left, v.client_top,
                                            v.client_right, v.client_bottom, v.z};
    /* Published, or given up until the next change: a refused request is
     * never retried at every idle point. */
    w->synced_record = v;
    if (n == W32R_PLACE_MAX) {
      struct w32r_reply r;
#ifdef W32_HOST_MODEL
      u32_place_rpcs++;
#endif
      if (!u32_directory(W32R_WINDOW_PLACE, 0, 0, 0, 0, "", batch, n * sizeof(*batch), &r, 0, 0))
        ok = 0;
      n = 0;
    }
  }
  if (n) {
    struct w32r_reply r;
#ifdef W32_HOST_MODEL
    u32_place_rpcs++;
#endif
    if (!u32_directory(W32R_WINDOW_PLACE, 0, 0, 0, 0, "", batch, n * sizeof(*batch), &r, 0, 0))
      ok = 0;
  }
  u32_free(batch);
  return ok;
}
/* Whatever waits, now (host tests settle a fixture before measuring an
 * idle wait; a wait right after placements wakes once to publish them). */
BOOL u32_geometry_publish(void) {
  if (!geometry_waiting)
    return 1;
  DWORD saved = GetLastError();
  BOOL ok = geometry_flush();
  SetLastError(saved);
  return ok;
}
DWORD u32_geometry_due(void) {
  if (!geometry_waiting)
    return 0xffffffffu;
  DWORD now = u32_ticks(), quiet = now - geometry_touched, held = now - geometry_since;
  if (quiet >= U32_GEOMETRY_SETTLE || held >= U32_GEOMETRY_HOLD) {
    DWORD saved = GetLastError();
    geometry_flush();
    SetLastError(saved);
    return 0xffffffffu;
  }
  DWORD a = U32_GEOMETRY_SETTLE - quiet, b = U32_GEOMETRY_HOLD - held;
  return a < b ? a : b;
}
static BOOL sync_now(struct u32_window *w) {
  uint8_t data[sizeof(struct w32r_window) + W32R_NAME];
  /* fx-wormsauto: the owner too (GW_OWNER across processes); fx-xprocwin:
   * the whole record (record_of). */
  struct w32r_window v;
  record_of(w, &v);
  w32_copy(data, &v, sizeof(v));
  UINT n = u32_utf8((char *)data + sizeof(v), W32R_NAME, published_title(w));
  /* Compared by bytes (review P2: two titles collided under a 32-bit
   * hash), the fixed fields and the title USER holds. fx-xprocwin: a
   * change of the geometry alone waits for u32_geometry_flush. */
  if (w->synced && same_bytes(&w->synced_record, &v, RECORD_IDENTITY) && same_title(w)) {
    if (!same_bytes(&w->synced_record, &v, sizeof(v)))
      u32_geometry_touch();
    u32_display_cache();
    return 1;
  }
  struct w32r_reply r;
#ifdef W32_HOST_MODEL
  u32_sync_rpcs++;
#endif
  BOOL ok = u32_directory(W32R_WINDOW_SET, w->handle, 0, 0, 0, "", data, sizeof(v) + 1 + n,
                          &r, 0, 0);
  if (ok) {
    w->synced = 1;
    w->synced_record = v;
    const char *t = published_title(w);
    UINT k = 0;
    for (; k + 1 < sizeof(w->synced_title) && t[k]; k++)
      w->synced_title[k] = t[k];
    w32_fill(w->synced_title + k, 0, sizeof(w->synced_title) - k);
  }
  u32_display_cache();
  return ok;
}
BOOL W32API SetRect(RECT *r, int l, int t, int x, int b) {
  if (!r)
    return 0;
  *r = (RECT){l, t, x, b};
  return 1;
}
BOOL W32API SetRectEmpty(RECT *r) { return SetRect(r, 0, 0, 0, 0); }
BOOL W32API CopyRect(RECT *r, const RECT *s) {
  if (!r || !s)
    return 0;
  *r = *s;
  return 1;
}
BOOL W32API IsRectEmpty(const RECT *r) {
  return !r || r->left >= r->right || r->top >= r->bottom;
}
BOOL W32API EqualRect(const RECT *a, const RECT *b) {
  return a && b && a->left == b->left && a->right == b->right &&
         a->top == b->top && a->bottom == b->bottom;
}
BOOL u32_rect_intersect(RECT *r, RECT a, RECT b) {
  r->left = a.left > b.left ? a.left : b.left;
  r->top = a.top > b.top ? a.top : b.top;
  r->right = a.right < b.right ? a.right : b.right;
  r->bottom = a.bottom < b.bottom ? a.bottom : b.bottom;
  if (IsRectEmpty(r)) {
    SetRectEmpty(r);
    return 0;
  }
  return 1;
}
BOOL W32API IntersectRect(RECT *r, const RECT *a, const RECT *b) {
  return r && a && b ? u32_rect_intersect(r, *a, *b) : 0;
}
BOOL W32API UnionRect(RECT *r, const RECT *a, const RECT *b) {
  if (!r || !a || !b)
    return 0;
  if (IsRectEmpty(a)) {
    *r = *b;
    return !IsRectEmpty(r);
  }
  if (IsRectEmpty(b)) {
    *r = *a;
    return 1;
  }
  *r = (RECT){a->left < b->left ? a->left : b->left,
              a->top < b->top ? a->top : b->top,
              a->right > b->right ? a->right : b->right,
              a->bottom > b->bottom ? a->bottom : b->bottom};
  return 1;
}
BOOL W32API OffsetRect(RECT *r, int x, int y) {
  if (!r)
    return 0;
  r->left += x;
  r->right += x;
  r->top += y;
  r->bottom += y;
  return 1;
}
BOOL W32API InflateRect(RECT *r, int x, int y) {
  if (!r)
    return 0;
  r->left -= x;
  r->right += x;
  r->top -= y;
  r->bottom += y;
  return 1;
}
BOOL W32API PtInRect(const RECT *r, POINT p) {
  return r && p.x >= r->left && p.y >= r->top && p.x < r->right &&
         p.y < r->bottom;
}
#ifndef W32_HOST_MODEL
void *memcpy(void *d, const void *s, size_t n) { return w32_copy(d, s, n); }
void *memmove(void *d,const void *s,size_t n) {
  uint8_t *to=d;const uint8_t *from=s;
  if((uintptr_t)to>(uintptr_t)from) { while(n) { --n;to[n]=from[n]; } }
  else for(size_t i=0;i<n;i++) to[i]=from[i];
  return d;
}
void *memset(void *d, int c, size_t n) { return w32_fill(d, c, n); }
int memcmp(const void *a,const void *b,size_t n) {
  const uint8_t *x=a,*y=b;
  for(size_t i=0;i<n;i++) if(x[i]!=y[i]) return x[i]-y[i];
  return 0;
}
int strcmp(const char *a, const char *b) {
  while (*a && *a == *b)
    a++, b++;
  return (uint8_t)*a - (uint8_t)*b;
}
int strncmp(const char *a, const char *b, size_t n) {
  while (n && *a && *a == *b)
    a++, b++, n--;
  return n ? (uint8_t)*a - (uint8_t)*b : 0;
}
#endif

/* The desktop owns this existing plain configuration file. Only its keyboard
 * and double-click keys cross this boundary; the desktop theme never does. */
/* fx-xprocwin round 5 (lead decision 1): USER no longer writes desktop.cfg. SystemParametersInfo's appearance
 * writes go to the desktop (system.c appearance_spi_send, DESK_APPEARANCE_SPI), which owns that file and the
 * profile's own copy (fx-settings-save-2) and saves the record in its own units. */
/* The desktop owns the resident input/appearance snapshot. Refresh over
 * its channel only: no settings file, registry or drive admission in a
 * message/ping/input path (fx-q3resp). Explicit preference setters retain
 * their existing durable-write semantics. */
void u32_settings(void) {
  if (!u32_input_depth) u32_input_refresh();
}

void u32_clear_thread_input(void) {
  for (UINT i=0;i<U32_THREADS;i++) if (threads[i].id) {
    threads[i].dead_accent=0;
    w32_fill(threads[i].input->keys,0,256);threads[i].text_count=0;
    threads[i].key_window=0;threads[i].key_lparam=0;threads[i].key_typed=0;
    u32_key_clear(&threads[i]);
  }
}
BOOL u32_exiting;
/* TID zero selects every thread of the process (DLL_PROCESS_DETACH). */
static void cleanup_thread(DWORD tid, UINT mode) {
  BOOL identity = 0;
  /* The victim's WinEvent callbacks may address reclaimed thread state.
   * Remove them before destruction publishes any window events. */
  u32_winevent_cleanup(tid);
  /* fx-cxstackrec: the victim's clipboard RPC and frame-clip scopes are USER
   * heap records; drop them before any window is destroyed or repainted. */
  u32_clip_rpc_cleanup(tid);
  u32_frame_clip_cleanup(tid);
  for (UINT i = 0; i < U32_WINDOWS; i++) {
    struct u32_window *w = &u32_windows[i];
    if (w->handle && (!tid || w->tid == tid)) {
      identity = 1;
      /* A victim may have died inside DestroyWindow: finish that teardown. */
      if (mode != U32_NORMAL) w->destroying = 0;
      u32_destroy(w, mode);
    }
  }
  for (UINT i = 0; i < U32_TIMERS; i++)
    if (!tid || u32_timers[i].tid == tid) w32_fill(&u32_timers[i], 0, sizeof(u32_timers[i]));
  u32_hooks_cleanup(tid);
  u32_callbacks_cleanup(tid); /* fx-gap61 w32r4 */
  u32_hotkeys_cleanup(0, tid); /* fx-gap61 w32r4: RegisterHotKey of the thread */
  u32_clipboard_cleanup(tid);
  u32_desktop_cleanup(tid);
  u32_imm_cleanup(tid);
  for (UINT i = 0; i < U32_THREADS; i++) {
    struct u32_thread *t = &threads[i];
    if (t->id && (!tid || t->id == tid)) {
      identity = 1;
      while (t->events) {
        struct u32_pending_event *e = t->events; t->events = e->next; u32_event_release(&e->packet); u32_free(e);
      }
      /* fx-exitq3b: frames are USER heap blocks (u32_sent), never the
       * terminated thread's stack. */
      for (struct u32_send_frame *f = t->send, *prev; f; f = prev) {
        prev = f->prev;
        u32_free(f->data);
        u32_free(f);
      }
      u32_key_clear(t);
      u32_input_detach(t->id);
      w32_fill(t, 0, sizeof(*t));
    }
  }
  u32_progman_cleanup(tid);
  /* Safety net for the server-side identity (a window free or clipboard close
   * refused above); threads that never used USER cost no transaction. */
  if (identity) {
    struct w32r_reply r;
    u32_directory(W32R_USER_CLEANUP, 0, tid, 0, 0, "", 0, 0, &r, 0, 0);
  }
}
void W32API w32_user_thread_cleanup(DWORD tid) {
  if (!tid) return;
  /* The admitted victim cannot resume user instructions. Its recursive USER
   * lock may have been abandoned at a syscall boundary. */
  DWORD expected = tid;
  if (tid != u32_tid() && __atomic_compare_exchange_n(&u32_lock_owner, &expected, 0, 0,
      __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) u32_lock_depth = 0;
  U32_GUARD;
  cleanup_thread(tid, U32_VICTIM);
}
/* fx-cdclose: the exiting thread's USER state is released by kernel32's
 * ExitThread outside the loader lock, as the Windows window manager cleans a
 * thread up at its termination and not in USER32's DllMain. DllMain runs
 * with the loader lock held, and USER calls hold USER while they take the
 * loader lock (every w32srv transaction holds FastPebLock, which is the
 * loader lock; GetModuleHandle/GetProcAddress take it too). Taking USER in
 * DLL_THREAD_DETACH inverted that order: CD Player hid its window (USER
 * held, W32R_WINDOW_SET waiting for FastPebLock) while its worker exited
 * (loader lock held, waiting for USER), and both spun forever. Microsoft,
 * "Dynamic-Link Library Best Practices": the loader lock has the highest
 * precedence; DllMain must not acquire a lock owned by code that waits for
 * the loader lock. The exiting thread's windows are still destroyed on that
 * thread, procedures included, just before the DLL detach notifications,
 * while its TLS is alive and no lock is held. */
void W32API w32_user_thread_exit(void) {
  U32_GUARD;
  cleanup_thread(u32_tid(), U32_NORMAL);
}
/* fx-exitq3b: DLL_PROCESS_DETACH with lpReserved non-NULL is ExitProcess.
 * The other threads are terminated, perhaps inside USER with records half
 * updated, and their stacks may be gone. Microsoft, DllMain: "If the process
 * is terminating (the lpvReserved parameter is non-NULL) ... it is not safe
 * for the DLL to clean up the resources. Instead, the DLL should allow the
 * operating system to reclaim the memory." Wine 10.0 user32's detach
 * releases no window or thread state either (dlls/user32/user_main.c: only
 * imm32 is freed). USER therefore neither takes its lock nor walks or frees a
 * record: the heap goes with the address space, the window server drops
 * the process's windows when its channel closes (w32srv wr_exit), and the
 * desktop drops its clients and display lease (desk_drop_client), exactly
 * as after TerminateProcess or a crash. FreeLibrary (lpReserved NULL)
 * still releases everything. */
BOOL W32API UserDllMain(void *module, DWORD reason, void *reserved) {
  (void)module;
  if (!reason && reserved) {
    u32_exiting = 1;
    return 1;
  }
  if (!reason) {
    U32_GUARD;
    u32_exiting = 1;
    cleanup_thread(0, U32_TEARDOWN);
    u32_property_sheet_process_cleanup();
    for (UINT i = 0; i < U32_CLASSES; i++) {
      u32_free(u32_classes[i].extra);
      w32_fill(&u32_classes[i], 0, sizeof(u32_classes[i]));
    }
    u32_icons_cleanup();
  }
  return 1;
}
