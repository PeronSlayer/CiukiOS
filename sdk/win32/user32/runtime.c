/* SPDX-License-Identifier: LGPL-2.1-or-later */
#include "internal.h"
#include "imm.h"
#include "../../../apps/desktop/high_contrast.h"
struct u32_window u32_windows[U32_WINDOWS];
struct u32_class u32_classes[U32_CLASSES];
struct u32_timer u32_timers[U32_TIMERS];
static struct u32_thread threads[U32_THREADS];
const struct u32_gdi *u32_gdi;
struct du3_connection u32_desktop;
HWND u32_capture, u32_foreground;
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
static void yield_processor(void) {
  struct ciuki_w32_system_args a = {.action = W32_S_YIELD};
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
static volatile DWORD owner;
static UINT depth;
void u32_lock(void) {
  DWORD tid = u32_tid();
  if (__atomic_load_n(&owner, __ATOMIC_ACQUIRE) == tid) {
    depth++;
    return;
  }
  /* fx-cdclose: a USER wait that lasts about a second is a lock-order
   * fault, never a busy window (a holder releases USER around every wait).
   * Name it once per acquisition instead of spinning silently. */
  unsigned spins = 0;
  while (!__sync_bool_compare_and_swap(&owner, 0, tid)) {
    /* fx-exitproc: in DLL_PROCESS_DETACH after ExitProcess terminated the
     * other threads, a held USER lock belongs to a dead thread. */
    DWORD held = __atomic_load_n(&owner, __ATOMIC_ACQUIRE);
    if (held && held != tid && w32_exit_takeover() &&
        __sync_bool_compare_and_swap(&owner, held, tid))
      break;
    if (++spins == 1000)
      w32_diag("warning", "user32.dll", "user-lock-wait");
    u32_backend.pause(1);
  }
  depth = 1;
}
void u32_unlock(int *unused) {
  (void)unused;
  if (!--depth)
    __atomic_store_n(&owner, 0, __ATOMIC_RELEASE);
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
  if (!__sync_bool_compare_and_swap(&owner, 0, tid))
    return 0;
  depth = 1;
  return 1;
}
UINT u32_suspend(void) {
  if (__atomic_load_n(&owner, __ATOMIC_ACQUIRE) != u32_tid())
    return 0;
  UINT n = depth;
  depth = 0;
  __atomic_store_n(&owner, 0, __ATOMIC_RELEASE);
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
    depth = n;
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
      threads[i].cursor = (HCURSOR)(uintptr_t)32512u;
      return &threads[i];
    }
  u32_fail(8);
  return 0;
}
struct u32_thread *u32_thread(void) { return u32_thread_for(u32_tid()); }
struct u32_thread *u32_existing_thread(DWORD id) {
  for (UINT i=0;i<U32_THREADS;i++) if (threads[i].id==id) return &threads[i];
  return 0;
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
struct u32_window *u32_window(HWND h) {
  for (UINT i = 0; i < U32_WINDOWS; i++)
    if (h && u32_windows[i].handle == h)
      return &u32_windows[i];
  return 0;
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
        total = sizeof(struct w32r_request) + 1 + len + n;
  uint8_t *in = u32_alloc(total), *out = u32_alloc(W32R_MAX);
  if (!in || !out) {
    u32_free(in);
    u32_free(out);
    return 0;
  }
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
  DWORD e = u32_backend.rpc(in, total, out, W32R_MAX, &used);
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
    }
  }
  u32_free(in);
  u32_free(out);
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
  if (!u32_directory(W32R_WINDOW_GET, h, 0, 0, 0, "", 0, 0, &r, b, sizeof(b)) ||
      r.data_bytes < sizeof(*v) + 1)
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
BOOL u32_sync_window(struct u32_window *w) {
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
                            .state = w->unicode ? W32R_WINDOW_UNICODE : 0,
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
static int compare_prefix(const char *a, const char *b, UINT n) {
  for (UINT i = 0; i < n; i++)
    if (a[i] != b[i])
      return 1;
  return 0;
}
/* fx-settings-save-2: SystemParametersInfo's appearance keys are per user
 * (HKCU\Control Panel\Desktop, Windows 98 Resource Kit Table 31.8): in a
 * profile session they go to the user's own Settings\desktop.cfg, the
 * file the session desktop reads (apps/desktop/personal_dir.h), never to
 * the machine C:\system\settings\desktop.cfg that a standard user may
 * not write. USERPROFILE is the DOS-spelled C:\Windows\Profiles\<name>
 * (sdk/win32/services/start.c); the native spelling the rename gate takes
 * is derived from it for printable-ASCII names, the others keep the
 * machine file (no lossy code-page round trip). 0: no profile session. */
static int appearance_personal(char dos[256], char dos_temp[288], char native[256], char native_temp[288]) {
  static const char leaf[]="\\Settings\\desktop.cfg", suffix[]=".appearance.tmp";
  char root[200]; DWORD saved=GetLastError();
  DWORD n=GetEnvironmentVariableA("USERPROFILE",root,sizeof(root));
  SetLastError(saved);
  if(!n || n>=sizeof(root) || n<4 || (root[0]|32)!='c' || root[1]!=':' || root[2]!='\\') return 0;
  for(DWORD i=0;i<n;i++) {
    unsigned char c=(unsigned char)root[i];
    if(c<0x20 || c>0x7e || c=='/' || (c=='\\' && root[i+1]=='.')) return 0;
  }
  while(n>3 && root[n-1]=='\\') n--;
  if(n+sizeof(leaf)+sizeof(suffix)>256) return 0;
  DWORD at=0;
  for(DWORD i=0;i<n;i++) dos[at++]=root[i];
  for(DWORD i=0;i<sizeof(leaf);i++) dos[at+i]=leaf[i];
  at=0;
  for(DWORD i=2;dos[i];i++) native[at++]=dos[i]=='\\' ? '/' : dos[i];
  native[at]=0;
  DWORD d=0; while(dos[d]) { dos_temp[d]=dos[d]; d++; }
  DWORD v=0; while(native[v]) { native_temp[v]=native[v]; v++; }
  for(DWORD i=0;i<sizeof(suffix);i++) { dos_temp[d+i]=suffix[i]; native_temp[v+i]=suffix[i]; }
  return 1;
}
/* Merge only the shared appearance keys. CREATE_NEW serializes writers;
 * flush and replace publish a complete file, preserving unrelated settings. */
BOOL u32_appearance_commit(const struct appearance *a) {
  if(!ap_valid(a)) return u32_fail(87);
  char *data=u32_alloc(AP_SETTINGS_MAX+1), *output=u32_alloc(AP_SETTINGS_MAX+1+AP_HEX_BYTES+64);
  if(!data || !output) { u32_free(data); u32_free(output); return u32_fail(8); }
  char hex[AP_HEX_BYTES+1]; ap_encode(a,hex);
  UINT saved=u32_suspend(); DWORD count=0, used=0, error=0;
  const char *path="C:\\system\\settings\\desktop.cfg";
  const char *temporary="C:\\system\\settings\\desktop.cfg.appearance.tmp";
  const char *native_path="/system/settings/desktop.cfg";
  const char *native_temporary="/system/settings/desktop.cfg.appearance.tmp";
  char own[256], own_temp[288], own_native[256], own_native_temp[288];
  if(appearance_personal(own,own_temp,own_native,own_native_temp)) {
    path=own; temporary=own_temp; native_path=own_native; native_temporary=own_native_temp;
  }
  HANDLE in=CreateFileA(path,0x80000000u,7,0,3,0,0);
  if(in!=K32_INVALID) {
    if(!ReadFile(in,data,AP_SETTINGS_MAX,&count,0) || count==AP_SETTINGS_MAX) error=13;
    CloseHandle(in);
  } else if(GetLastError()!=2 && GetLastError()!=3) error=GetLastError();
  data[count]=0;
  for(DWORD at=0; !error && at<count;) {
    DWORD start=at; while(at<count && data[at]!='\n') at++;
    if(at<count) at++;
    DWORD n=at-start;
    if((n>=11 && !compare_prefix(data+start,"appearance=",11)) ||
       (n>=14 && !compare_prefix(data+start,"desktop_color=",14))) continue;
    w32_copy(output+used,data+start,n); used+=n;
  }
  if(used && output[used-1]!='\n') output[used++]='\n';
  w32_copy(output+used,"appearance=",11); used+=11;
  w32_copy(output+used,hex,AP_HEX_BYTES); used+=AP_HEX_BYTES; output[used++]='\n';
  w32_copy(output+used,"desktop_color=",14); used+=14;
  ap_hexword(output+used,a->item[AP_DESKTOP].colour,6); used+=6; output[used++]='\n';
  HANDLE out=K32_INVALID;
  if (used>=AP_SETTINGS_MAX) error=13;
  if(!error) {
    out=CreateFileA(temporary,0x40000000u,0,0,1,0,0);
    if(out==K32_INVALID) error=GetLastError();
  }
  if(out!=K32_INVALID) {
    DWORD written=0;
    if(!WriteFile(out,output,used,&written,0) || written!=used || !FlushFileBuffers(out)) error=GetLastError() ? GetLastError() : 29;
    CloseHandle(out);
    if(!error) {
      int32_t status=(int32_t)u32_backend.gate(CIUKI_SYS_RENAME,
        U32_PTR(native_temporary),U32_PTR(native_path),0);
      if(status<0) error=status==-13 ? 5 : 29;
    }
    if(error) DeleteFileA(temporary);
  }
  u32_resume(saved); u32_free(data); u32_free(output);
  return error ? u32_fail(error) : 1;
}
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
    w32_fill(threads[i].keys,0,256);threads[i].text_count=0;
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
  if (tid != u32_tid() && __atomic_compare_exchange_n(&owner, &expected, 0, 0,
      __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) depth = 0;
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
