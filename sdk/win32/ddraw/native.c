/* Copied-record presenter and USER/GDI boundary. SPDX-License-Identifier:
 * LGPL-2.1-or-later */
#include "internal.h"
#include <ciuki/abi.h>
#include <ciuki/present_abi.h>
#include <w32/shims.h>
extern DWORD w32r_gate(DWORD, DWORD, DWORD, DWORD);
extern void *API GetModuleHandleA(const char *);
extern void *API LoadLibraryA(const char *);
extern void *API GetProcAddress(void *, const char *);
static struct {
  DDRESULT(API *lease)(uintptr_t, DWORD, DWORD, DWORD, struct dd_lease *);
  void(API *release)(uintptr_t);
  void(API *poll)(uintptr_t, struct dd_lease *);
  DDRESULT(API *clip)(uintptr_t, RECT *, DWORD *);
  HDC(API *get_dc)(uintptr_t);
  int(API *release_dc)(uintptr_t, HDC);
  BOOL(API *client_to_screen)(uintptr_t, POINT *);
  LONG(API *get_window_long)(uintptr_t, int);
  BOOL(API *adjust)(RECT *, DWORD, BOOL, DWORD);
  BOOL(API *place)(uintptr_t, uintptr_t, int, int, int, int, DWORD);
  BOOL(API *show)(uintptr_t, int);
  BOOL(API *foreground)(uintptr_t);
  DWORD(API *window_thread)(uintptr_t, DWORD *);
  uintptr_t(API *get_foreground)(void);
  void(API *presented)(DWORD, DWORD);
  void(API *window_changes)(uintptr_t, BOOL); /* fx-alttab */
  void(API *activate_app)(uintptr_t); /* fx-hlreturn */
  void(API *activate_end)(uintptr_t);
  BOOL(API *activate_may)(uintptr_t, BOOL); /* fx-hlreturn round 3 */
  BOOL(API *show_mode)(uintptr_t); /* fx-hlreturn round 6 */
  void(API *show_mode_end)(uintptr_t); /* fx-hlreturn round 7 */
  BOOL(API *window_rect)(uintptr_t, RECT *);
  BOOL(API *visible)(uintptr_t);
  uintptr_t(API *set_timer)(uintptr_t, uintptr_t, uint32_t,
                            void(API *)(uintptr_t, uint32_t, uintptr_t, DWORD)); /* fx-ddrawtop */
  BOOL(API *kill_timer)(uintptr_t, uintptr_t);
} user;
static BOOL bind_user(void) {
  if (user.get_dc)
    return 1;
  void *module = GetModuleHandleA("user32.dll");
  if (!module)
    module = LoadLibraryA("user32.dll");
  if (!module)
    return 0;
  user.lease = GetProcAddress(module, "w32_user_display_lease");
  user.release = GetProcAddress(module, "w32_user_display_release");
  user.poll = GetProcAddress(module, "w32_user_display_poll");
  user.clip = GetProcAddress(module, "w32_user_display_clip");
  user.get_dc = GetProcAddress(module, "GetDC");
  user.release_dc = GetProcAddress(module, "ReleaseDC");
  user.client_to_screen = GetProcAddress(module, "ClientToScreen");
  user.get_window_long = GetProcAddress(module, "GetWindowLongA");
  user.adjust = GetProcAddress(module, "AdjustWindowRectEx");
  user.place = GetProcAddress(module, "SetWindowPos");
  user.show = GetProcAddress(module, "ShowWindow");
  user.foreground = GetProcAddress(module, "SetForegroundWindow");
  user.window_thread = GetProcAddress(module, "GetWindowThreadProcessId");
  /* fx-hlreturn round 4: the desktop's foreground, not a claimed one
   * (user32 input.c w32_user_display_foreground); a USER without it has no
   * claimed foreground, and GetForegroundWindow is the same answer. */
  user.get_foreground = GetProcAddress(module, "w32_user_display_foreground");
  if (!user.get_foreground)
    user.get_foreground = GetProcAddress(module, "GetForegroundWindow");
  user.presented = GetProcAddress(module, "w32_user_display_presented");
  user.window_changes = GetProcAddress(module, "w32_user_display_window_changes");
  user.activate_app = GetProcAddress(module, "w32_user_display_activate_app");
  user.activate_end = GetProcAddress(module, "w32_user_display_activate_end");
  user.activate_may = GetProcAddress(module, "w32_user_display_activate_may");
  user.show_mode = GetProcAddress(module, "w32_user_display_show_mode");
  user.show_mode_end = GetProcAddress(module, "w32_user_display_show_mode_end");
  user.window_rect = GetProcAddress(module, "GetWindowRect");
  user.visible = GetProcAddress(module, "IsWindowVisible");
  user.set_timer = GetProcAddress(module, "SetTimer");
  user.kill_timer = GetProcAddress(module, "KillTimer");
  return user.get_dc && user.release_dc && user.client_to_screen;
}
static BOOL display(struct dd_display *out) {
  struct ciuki_display_info info = {.version = CIUKI_DISPLAY_VERSION,
                                    .size = sizeof(info)};
  if ((int32_t)w32r_gate(CIUKI_SYS_DISPLAY, CIUKI_DISPLAY_QUERY,
                         (DWORD)(uintptr_t)&info, 0) < 0 ||
      info.mode_count > DD_DISPLAY_MAX_MODES)
    return 0;
  out->width = info.width;
  out->height = info.height;
  out->bpp = info.bpp;
  out->vram = info.vram_bytes;
  out->count = info.mode_count;
  for (DWORD i = 0; i < info.mode_count; i++) {
    out->modes[i] = (struct dd_mode){info.modes[i].width, info.modes[i].height,
                                     info.modes[i].bpp};
    out->layout[i] = (struct dd_mode_layout){info.modes[i].pitch,
                                             info.modes[i].linear, 0};
  }
  return 1;
}
static DDRESULT lease(uintptr_t hwnd, DWORD w, DWORD h, DWORD bpp,
                      struct dd_lease *out) {
  if (!bind_user() || !user.lease)
    return DDERR_UNSUPPORTED;
  return user.lease(hwnd, w, h, bpp, out);
}
static void release(uintptr_t hwnd) {
  if (bind_user() && user.release)
    user.release(hwnd);
}
static void poll(uintptr_t hwnd, struct dd_lease *out) {
  if (bind_user() && user.poll)
    user.poll(hwnd, out);
  else
    out->active = 0;
}
/* RESULT (optional): the kernel's result word (fx-wormsmatch round 2:
 * PALETTE answers W32_DISPLAY_PALETTE_SHOWN on an indexed scanout). */
static DDRESULT submit_result(DWORD action, const struct dd_lease *lease, const void *data,
                              DWORD first, DWORD count, DWORD *result) {
  struct ciuki_w32_display_args a = {.header = {1, sizeof(a), W32_DISPLAY, 0},
                                     .action = action,
                                     .token = lease->token,
                                     .generation = lease->generation,
                                     .address = (DWORD)(uintptr_t)data,
                                     .first = first,
                                     .count = count};
  if ((int32_t)w32r_gate(CIUKI_SYS_W32, (DWORD)(uintptr_t)&a, sizeof(a), 0) <
          0 ||
      a.error || !a.result)
    return a.error == 16 ? DDERR_WASSTILLDRAWING : DDERR_SURFACELOST;
  /* fx-hlvideo: from now on USER's GDI presenter sends only what GDI draws
   * over this program's frames. */
  if (action == W32_DISPLAY_FRAME && user.presented)
    user.presented(lease->token, lease->generation);
  if (result)
    *result = a.result;
  /* fx-wormsflick: the kernel showed this frame at a vertical retrace. */
  if (action == W32_DISPLAY_FRAME && a.result == W32_DISPLAY_FRAME_RETRACE)
    return DD_FRAME_RETRACE;
  return 0;
}
static DDRESULT submit(DWORD action, const struct dd_lease *lease,
                       const void *data, DWORD first, DWORD count) {
  return submit_result(action, lease, data, first, count, 0);
}
DDRESULT dd_native_surface(const struct dd_lease *lease, struct ciuki_present2d *q) {
  return submit(W32_DISPLAY_SURFACE,lease,q,0,sizeof(*q));
}
void dd_native_presented(const struct dd_lease *lease) {
  if (bind_user() && user.presented) user.presented(lease->token,lease->generation);
}
/* fx-hlplay round 2: the conversion frame (an RGB555 primary on the RGB565
 * lease, round 4 an RGB565 one on an XRGB1555 lease, or a pitch the lease
 * does not have) is kept between frames. It was
 * allocated and released for every Flip/Blt to the primary: a W32_VM_ALLOC,
 * 150 demand-zero faults and a W32_VM_FREE per 640x480x16 frame. A second
 * presenting thread meanwhile uses a buffer of its own. */
static uint8_t *frame_copy;
static DWORD frame_copy_bytes;
static volatile LONG frame_copy_busy;
static DDRESULT frame(const struct dd_lease *lease, const struct w32_dib *dib) {
  /* fx-hlplay round 4: a 16-bit frame converts only when its layout differs
   * from the lease's (5:5:5 on a 5:6:5 lease, or 5:6:5 on a 5:5:5 one). */
  BOOL dib555 = dib->bpp == 16 && dib->masks[0] == 0x7c00, lease555 = dd_lease_555(lease);
  BOOL convert555 = dib555 && !lease555, convert565 = dib->bpp == 16 && !dib555 && lease555;
  if (dib->pitch == lease->pitch && !convert555 && !convert565)
    return submit(W32_DISPLAY_FRAME, lease, dib->bits, 0, 0);
  if (lease->pitch < dib->width * (dib->bpp / 8) ||
      (uint64_t)lease->pitch * dib->height > 0x7fffffff)
    return DDERR_INVALIDPARAMS;
  DWORD need = lease->pitch * dib->height;
  BOOL cached = !__atomic_exchange_n(&frame_copy_busy, 1, __ATOMIC_ACQUIRE);
  uint8_t *copy;
  if (cached) {
    if (frame_copy_bytes < need) {
      dd_free(frame_copy);
      frame_copy = dd_alloc(need);
      frame_copy_bytes = frame_copy ? need : 0;
    }
    copy = frame_copy;
    if (!copy)
      __atomic_store_n(&frame_copy_busy, 0, __ATOMIC_RELEASE);
  } else
    copy = dd_alloc(need);
  if (!copy)
    return DDERR_OUTOFMEMORY;
  if (convert555) {
    /* fx-hlfix: one row at a time with whole 16-bit loads and stores; the
     * former per-pixel w32_dib_rgb/w32_dib_encode/w32_dib_put calls gave
     * the same values (dd_555_to_565, checked over all 65536 inputs). */
    for (DWORD y = 0; y < dib->height; y++)
      dd_555_to_565_row(copy + y * lease->pitch, dib->bits + y * dib->pitch, dib->width);
  } else if (convert565) {
    for (DWORD y = 0; y < dib->height; y++)
      dd_565_to_555_row(copy + y * lease->pitch, dib->bits + y * dib->pitch, dib->width);
  } else {
    for (DWORD y = 0; y < dib->height; y++)
      w32_copy(copy + y * lease->pitch, dib->bits + y * dib->pitch,
               dib->width * (dib->bpp / 8));
  }
  DDRESULT r = submit(W32_DISPLAY_FRAME, lease, copy, 0, 0);
  if (cached)
    __atomic_store_n(&frame_copy_busy, 0, __ATOMIC_RELEASE);
  else
    dd_free(copy);
  return r;
}
/* fx-scperf: a frame whose changed area is AREA (primary coordinates). The
 * program's own rows go to the kernel with the rectangle as the FRAME damage
 * (present_abi.h: first = y << 16 | x, count = height << 16 | width), so the
 * kernel reads and writes only those rows, as Wine 10.0 updates only the
 * front-buffer rectangle a Lock/Unlock or Blt changed
 * (dlls/ddraw/surface.c ddraw_surface_update_frontbuffer). A primary that
 * needs the conversion copy (another 16-bit layout or pitch) keeps the whole
 * frame: the kernel may widen any frame to the whole surface (a grant, a
 * PALETTE or GAMMA change), and the copy is current only where converted. */
static DDRESULT frame_rect(const struct dd_lease *lease, const struct w32_dib *dib,
                          const RECT *area) {
  BOOL dib555 = dib->bpp == 16 && dib->masks[0] == 0x7c00, lease555 = dd_lease_555(lease);
  BOOL same = dib->pitch == lease->pitch && !(dib555 && !lease555) &&
              !(dib->bpp == 16 && !dib555 && lease555);
  if (!area || !same || area->left < 0 || area->top < 0 || area->left >= area->right ||
      area->top >= area->bottom || (DWORD)area->right > dib->width ||
      (DWORD)area->bottom > dib->height ||
      (area->left == 0 && area->top == 0 && (DWORD)area->right == dib->width &&
       (DWORD)area->bottom == dib->height))
    return frame(lease, dib);
  return submit(W32_DISPLAY_FRAME, lease, dib->bits,
                (DWORD)area->top << 16 | (DWORD)area->left,
                (DWORD)(area->bottom - area->top) << 16 | (DWORD)(area->right - area->left));
}
/* The cached conversion frame, once no frame uses it (process detach,
 * FreeLibrary, or the host fixtures' leak check). */
void dd_native_frame_release(void) {
  if (__atomic_exchange_n(&frame_copy_busy, 1, __ATOMIC_ACQUIRE))
    return;
  dd_free(frame_copy);
  frame_copy = 0;
  frame_copy_bytes = 0;
  __atomic_store_n(&frame_copy_busy, 0, __ATOMIC_RELEASE);
}
static DDRESULT palette(const struct dd_lease *lease, DWORD first, DWORD count,
                        const DWORD *colors) {
  DWORD result = 0;
  DDRESULT r = submit_result(W32_DISPLAY_PALETTE, lease, colors, first, count, &result);
  /* fx-wormsmatch round 2: the DAC showed it, no frame need follow. */
  return r ? r : result == W32_DISPLAY_PALETTE_SHOWN ? DD_PALETTE_SHOWN : 0;
}
static DDRESULT gamma(const struct dd_lease *lease, const DDGAMMA *gamma) {
  return submit(W32_DISPLAY_GAMMA, lease, gamma, 0, 0);
}
static DDRESULT clip(uintptr_t hwnd, RECT *out, DWORD *count) {
  return bind_user() && user.clip ? user.clip(hwnd, out, count)
                                  : DDERR_NOCLIPLIST;
}
static DDRESULT window(uintptr_t hwnd, const struct w32_dib *dib,
                       const RECT *clips, DWORD count) {
  (void)clips;
  (void)count;
  if (!bind_user())
    return DDERR_UNSUPPORTED;
  HDC dc = user.get_dc(hwnd);
  if (!dc)
    return DDERR_NOCLIPLIST;
  POINT origin = {0};
  if (!user.client_to_screen(hwnd, &origin)) {
    user.release_dc(hwnd, dc);
    return DDERR_NOCLIPLIST;
  }
  struct {
    BITMAPINFOHEADER header;
    DWORD colors[256];
  } info = {0};
  info.header = (BITMAPINFOHEADER){.biSize = 40,
                                   .biWidth = dib->pitch / (dib->bpp / 8),
                                   .biHeight = -(LONG)dib->height,
                                   .biPlanes = 1,
                                   .biBitCount = (uint16_t)dib->bpp,
                                   .biCompression =
                                       dib->bpp == 16 ? BI_BITFIELDS : BI_RGB,
                                   .biClrUsed = dib->bpp == 8 ? 256 : 0};
  if (dib->bpp == 8)
    w32_copy(info.colors, dib->colors, 1024);
  else if (dib->bpp == 16)
    w32_copy(info.colors, dib->masks, 12);
  const struct ciuki_w32_compat *compat = w32_shim_current();
  if (compat && (compat->mask & W32_SHIM_BIT(W32_SH_DDRAW_WINDOWED)))
    origin = (POINT){0};
  int n = StretchDIBits(dc, -origin.x, -origin.y, dib->width, dib->height, 0, 0,
                        dib->width, dib->height, dib->bits,
                        (const BITMAPINFO *)&info, 0, SRCCOPY);
  user.release_dc(hwnd, dc);
  return n == -1 ? DDERR_UNSUPPORTED : 0;
}
static uint64_t clock_ns(void) {
  struct ciuki_timespec t = {0};
  w32r_gate(CIUKI_SYS_CLOCK_GETTIME, CLOCK_MONOTONIC, (DWORD)(uintptr_t)&t, 0);
  return (uint64_t)(uint32_t)t.tv_sec * 1000000000u + (uint32_t)t.tv_nsec;
}
static void wait_ns(uint64_t deadline) {
  uint64_t now = clock_ns();
  if (now >= deadline)
    return;
  DWORD ms = (DWORD)((deadline - now + 999999) / 1000000);
  w32r_gate(CIUKI_SYS_SLEEP_MS, ms, 0, 0);
}
const struct dd_backend dd_native_backend = {display, lease,    release, poll,
                                             frame,   palette,  gamma,   clip,
                                             window,  clock_ns, wait_ns, frame_rect};
extern void *API CreateThread(void *, DWORD, DWORD(API *)(void *), void *,
                              DWORD, DWORD *);
extern DWORD API WaitForSingleObject(void *, DWORD);
extern BOOL API CloseHandle(void *);
static void *worker;
static volatile DWORD stopping;
/* fx-wormsmatch round 2: wait while WORD still holds EXPECTED, until DEADLINE
 * (CLOCK_MONOTONIC ns, DD_PACING_IDLE: none) or a wake. CIUKI_SYS_WAIT_WORD
 * takes the clock in ESI, which w32r_gate clears (CLOCK_REALTIME): the call
 * is made here, as winmm's media worker makes its own (audio/mediaidle.c). */
static void pacing_wait(volatile uint32_t *word, uint32_t expected, uint64_t deadline) {
  struct ciuki_timespec at = {.tv_sec = (int64_t)(deadline / 1000000000u),
                              .tv_nsec = (int32_t)(deadline % 1000000000u)};
  DWORD timed = deadline != DD_PACING_IDLE ? (DWORD)(uintptr_t)&at : 0;
  int32_t r;
#ifdef W32_HOST_MODEL
  r = (int32_t)w32r_gate(CIUKI_SYS_WAIT_WORD, (DWORD)(uintptr_t)word, expected, timed);
#else
  __asm__ volatile("pushl %%ebp; xorl %%ebp,%%ebp; int $0x80; popl %%ebp"
                   : "=a"(r)
                   : "a"(CIUKI_SYS_WAIT_WORD), "b"(word), "c"(expected), "d"(timed),
                     "S"(CLOCK_MONOTONIC), "D"(0)
                   : "memory", "cc");
#endif
  /* Woken (0), timed out, or the word changed before the wait: the loop
   * decides. Any other answer (a stopping process, EINTR) must not turn
   * the loop into a spin: the former 1 ms sleep. */
  if (r < 0 && r != -ETIMEDOUT && r != -EAGAIN)
    w32r_gate(CIUKI_SYS_SLEEP_MS, 1, 0, 0);
}
/* fx-scperf round 2 / fx-wormsmatch round 2: a record line due, written by
 * this thread with no lock held (the game thread never waits for a log
 * write). */
static void pacing_records(void) {
  char line[CIUKI_DEBUG_WRITE_MAX];
  DWORD n = dd_cadence_take(line, sizeof(line));
  if (n)
    w32r_gate(CIUKI_SYS_DEBUG_WRITE, (DWORD)(uintptr_t)line, n, 0);
  n = dd_frames_take(line, sizeof(line));
  if (n)
    w32r_gate(CIUKI_SYS_DEBUG_WRITE, (DWORD)(uintptr_t)line, n, 0);
  n = dd_sync_take(line, sizeof(line)); /* fx-wormsflick */
  if (n)
    w32r_gate(CIUKI_SYS_DEBUG_WRITE, (DWORD)(uintptr_t)line, n, 0);
}
/* fx-wormsmatch round 2: the worker stands in for the vertical blank a
 * Windows 98 Flip waits for: it sleeps until the next frame slot or palette
 * slot with work pending, a record window's end, or a present's signal
 * (objects.c dd_pacing_signal), and otherwise not at all. It used to sleep
 * 1 ms and look at every device a thousand times a second (trial upd12r,
 * Worms Armageddon: 65535.4 ~980/s with nothing to present). */
static DWORD API pacing_worker(void *arg) {
  (void)arg;
  while (!__atomic_load_n(&stopping, __ATOMIC_ACQUIRE)) {
    uint32_t seen = __atomic_load_n(&dd_pacing_word, __ATOMIC_SEQ_CST);
    w32_ddraw_tick();
    pacing_records();
    uint64_t due = dd_pacing_due(clock_ns());
    if (__atomic_load_n(&stopping, __ATOMIC_ACQUIRE))
      break;
    if (due != DD_PACING_IDLE)
      __atomic_store_n(&dd_pacing_until, (uint32_t)(due / 1000000u), __ATOMIC_SEQ_CST);
    __atomic_store_n(&dd_pacing_sleep, due != DD_PACING_IDLE ? 1u : 2u, __ATOMIC_SEQ_CST);
    pacing_wait(&dd_pacing_word, seen, due);
    __atomic_store_n(&dd_pacing_sleep, 0u, __ATOMIC_SEQ_CST);
  }
  return 0;
}
void dd_native_start(void) {
  if (worker)
    return;
  bind_user();
  __atomic_store_n(&stopping, 0, __ATOMIC_RELEASE);
  worker = CreateThread(0, 65536, pacing_worker, 0, 0, 0);
  /* fx-scperf: the pacing worker stands in for the display hardware's own
   * scan-out of a Windows 98 primary in video memory, which never waits
   * for the program's threads. At the program's priority it waited behind
   * StarCraft's CPU-bound PeekMessage loop (trial upd12q: Sleep(1) taking
   * up to 8 ms), so frames reached the screen late and unevenly.
   * THREAD_PRIORITY_HIGHEST (Microsoft, SetThreadPriority) runs it as soon
   * as its slot is due; it presents at most once per 60 Hz slot and sleeps
   * otherwise. Resolved at run time: no new import in ddraw.dll. */
  void *k32 = GetModuleHandleA("kernel32.dll");
  BOOL(API * set_priority)(void *, int) =
      worker && k32 ? GetProcAddress(k32, "SetThreadPriority") : 0;
  if (set_priority)
    set_priority(worker, 2 /* THREAD_PRIORITY_HIGHEST */);
}
void dd_native_stop(void) {
  if (!worker) {
    dd_native_frame_release();
    return;
  }
  __atomic_store_n(&stopping, 1, __ATOMIC_RELEASE);
  dd_pacing_signal(0); /* fx-wormsmatch round 2: a sleeping worker sees it */
  /* fx-exitproc: at process exit ExitProcess already terminated the pacing
   * worker (Microsoft, ExitProcess remarks, steps 1-2); a process detach
   * never waits for another thread (DllMain: "entry-point functions should
   * not attempt to communicate with other threads"). FreeLibrary still
   * joins the live worker. */
  if (!w32_exit_takeover())
    WaitForSingleObject(worker, 0xffffffffu);
  CloseHandle(worker);
  worker = 0;
  dd_native_frame_release();
}

DDRESULT dd_native_window_mode(uintptr_t hwnd, DWORD width, DWORD height) {
  if (!bind_user() || !user.get_window_long || !user.adjust || !user.place)
    return DDERR_UNSUPPORTED;
  RECT client = {0, 0, width, height};
  if (!user.adjust(&client, user.get_window_long(hwnd, -16), 0,
                   user.get_window_long(hwnd, -20)))
    return DDERR_INVALIDPARAMS;
  return user.place(hwnd, 0, 0, 0, client.right - client.left,
                    client.bottom - client.top, 0x16)
             ? 0
             : DDERR_INVALIDPARAMS;
}

/* fx-ddrawtop: Windows' DirectDraw makes the exclusive full-screen window
 * topmost. Wine 10.0 dlls/ddraw/tests/ddraw7.c test_window_style (run on
 * Windows; the TOPMOST checks there without todo_wine): the window that is
 * the foreground window at SetCooperativeLevel(DDSCL_EXCLUSIVE |
 * DDSCL_FULLSCREEN) gets WS_EX_TOPMOST; with DDSCL_NOWINDOWCHANGES, or when
 * another window is the foreground one, its extended style is unchanged;
 * hiding or minimising it (the deactivation's SW_MINIMIZE) keeps the bit.
 * Wine sets it with SetWindowPos(HWND_TOPMOST, ..., SWP_NOACTIVATE)
 * (dlls/wined3d/swapchain.c wined3d_swapchain_state_setup_fullscreen; the
 * swapchain is created with WINED3D_SWAPCHAIN_NO_WINDOW_CHANGES when
 * DDSCL_NOWINDOWCHANGES is given or window != GetForegroundWindow(),
 * dlls/ddraw/ddraw.c ddraw_attach_d3d_device, and NO_WINDOW_CHANGES leaves
 * the z-order alone). It also arms a 1.5 s timer that gives the bit back if
 * the program removed it (DDRAW_WINED3D_SWAPCHAIN_FLAGS has
 * WINED3D_SWAPCHAIN_REGISTER_TOPMOST_TIMER; topmost_timer_proc; the same
 * Windows test removes the bit with SetWindowPos(HWND_NOTOPMOST) and finds
 * it again after Sleep(2000)). Here the timer is armed only with the bit
 * (Wine arms it with every full-screen swapchain): the test shows Windows
 * restoring the bit it set, never adding it to a window it left alone.
 * Owned windows created later (Storm dialogs, MessageBox(hwnd, ...)) are
 * topmost above it by USER's owner rule (fx-hlmenu3, windows.c link_top);
 * unowned ones go below it, as on Windows. */
#define DD_WS_EX_TOPMOST 0x00000008u
#define DD_HWND_TOPMOST ((uintptr_t)-1)
#define DD_HWND_NOTOPMOST ((uintptr_t)-2)
#define DD_SWP_BAND (0x0001u | 0x0002u | 0x0010u) /* SWP_NOSIZE | SWP_NOMOVE | SWP_NOACTIVATE */
#define DD_TOPMOST_TIMER 0x4242u /* Wine's WINED3D_WINDOW_TOPMOST_TIMER_ID */
#define DD_TOPMOST_MS 1500u
static void band_record(uintptr_t hwnd, DWORD change, DWORD exstyle);
static BOOL topmost(uintptr_t hwnd) {
  return user.get_window_long && (user.get_window_long(hwnd, -20 /* GWL_EXSTYLE */) & DD_WS_EX_TOPMOST);
}
static void API topmost_timer(uintptr_t hwnd, uint32_t message, uintptr_t id, DWORD time) {
  (void)message;
  (void)time;
  if (!topmost(hwnd) && user.place && user.place(hwnd, DD_HWND_TOPMOST, 0, 0, 0, 0, DD_SWP_BAND))
    band_record(hwnd, 4, (DWORD)user.get_window_long(hwnd, -20));
  if (user.kill_timer)
    user.kill_timer(hwnd, id);
}
/* fx-ddrawtop round 4 (review F6): the window whose band DirectDraw set at
 * the exclusive level (Wine: the swapchain without
 * WINED3D_SWAPCHAIN_NO_WINDOW_CHANGES); 0 when the band was left alone. One
 * exclusive object per process (device.c `exclusive`), so one window. */
static uintptr_t band_window;
/* fx-hlreturn: the hidden window the exclusive level was set on and left
 * hidden (dd_native_exclusive_window), until the program takes the screen
 * with it; BAND is the band policy of that call. One exclusive object per
 * process (device.c `exclusive`), so one window. */
static struct {
  uintptr_t hwnd;
  BOOL band;
  BOOL refused; /* round 4: shown without activation after a refusal; its taskbar button flashed */
} unshown;
/* w32_user_display_activate_may's second argument (w32/user_surface.h
 * U32_DISPLAY_ASK, U32_DISPLAY_REFUSED; USER is bound by name, bind_user). */
#define DD_USER_ASK 0
#define DD_USER_REFUSED 1
static void exclusive_topmost(uintptr_t hwnd, DWORD change) {
  if (!user.place || !user.get_window_long)
    return;
  BOOL was = topmost(hwnd);
  if (!user.place(hwnd, DD_HWND_TOPMOST, 0, 0, 0, 0, DD_SWP_BAND))
    return;
  band_window = hwnd;
  if (user.set_timer)
    user.set_timer(hwnd, DD_TOPMOST_TIMER, DD_TOPMOST_MS, topmost_timer);
  if (!was)
    band_record(hwnd, change, (DWORD)user.get_window_long(hwnd, -20));
}
static DDRESULT unshown_show(uintptr_t hwnd, BOOL required, BOOL mode);
/* fx-ddrawtop round 4 (review F6): the exclusive primary surface was
 * created. Wine 10.0 resets the device there (dlls/ddraw/surface.c
 * ddraw_surface_create, DDSCAPS_PRIMARYSURFACE at DDSCL_EXCLUSIVE ->
 * wined3d_device_reset -> wined3d_swapchain_state_setup_fullscreen):
 * SetWindowPos(HWND_TOPMOST, SWP_NOACTIVATE) and the 1.5 s timer again,
 * unless NO_WINDOW_CHANGES was captured at SetCooperativeLevel. This is
 * the path of wined3d's Deus Ex comment (the bit removed after a
 * resolution change). Change 5 in the record: the bit was missing. */
void dd_native_exclusive_primary(uintptr_t hwnd) {
  /* fx-hlreturn: the ddraw-windowed shim. Its primary exists, so its desktop
   * window stays shown also when the desktop refuses to activate it. */
  if (hwnd && hwnd == unshown.hwnd && bind_user())
    (void)unshown_show(hwnd, 0, 0);
  if (hwnd && hwnd == band_window && bind_user())
    exclusive_topmost(hwnd, 5);
}
/* fx-ddrawtop: the way back. Wine 10.0 ddraw.c ddraw_set_cooperative_level:
 * "When going from exclusive mode to normal, ddraw removes the topmost bit
 * unless the DDSCL_NOWINDOWCHANGES flag is set in this call that sets it to
 * normal, not in the old coop level": SetWindowPos(window, HWND_NOTOPMOST,
 * SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE) on the window of the DDSCL_NORMAL
 * call (none: nothing to change; Release's own SetCooperativeLevel(NULL,
 * DDSCL_NORMAL) therefore leaves the bit, ddraw_destroy). The Windows test
 * agrees: NORMAL | NOWINDOWCHANGES keeps WS_EX_TOPMOST, a later NORMAL with
 * the object already normal keeps it too, NORMAL from exclusive removes it.
 * The exclusive window's restore timer ends with its full-screen state
 * (wined3d_swapchain_state_restore_from_fullscreen: KillTimer), also when
 * the exclusive level moves to another window (OLD then keeps its bit). */
void dd_native_exclusive_end(uintptr_t old, uintptr_t hwnd, BOOL changes) {
  if (old && old == band_window)
    band_window = 0;
  if (old && old == unshown.hwnd)
    unshown.hwnd = 0, unshown.refused = 0; /* fx-hlreturn: never activated by DirectDraw */
  if (!bind_user())
    return;
  if (old && user.activate_end)
    user.activate_end(old); /* fx-hlreturn round 2: a level without a mode */
  if (old && user.kill_timer)
    user.kill_timer(old, DD_TOPMOST_TIMER);
  if (!changes || !hwnd || !user.place || !topmost(hwnd))
    return;
  if (user.place(hwnd, DD_HWND_NOTOPMOST, 0, 0, 0, 0, DD_SWP_BAND))
    band_record(hwnd, 3, (DWORD)user.get_window_long(hwnd, -20));
}
/* fx-hlvideo: the window is activated only when the application is not
 * already the active one; the desktop grants the mode to any window of the
 * active application. Re-activating the cooperative window every time moved
 * Half-Life's activation off its engine window and back, and each move cost
 * the mode (trial upd6: 19 grants and revokes).
 * fx-hlreturn round 4: "active" is the desktop's word (bind_user): a hidden
 * window the program sees as the foreground one (USER's claimed foreground)
 * still has to be shown and activated for its mode. */
static BOOL application_active(uintptr_t hwnd, uintptr_t *active) {
  DWORD pid = 0, own = 0;
  *active = user.get_foreground ? user.get_foreground() : 0;
  user.window_thread(hwnd, &own); /* HWND belongs to this thread (checked by the caller) */
  return *active && user.window_thread(*active, &pid) && own && pid == own;
}
/* Shows and activates the exclusive window, or only shows it when the
 * application is the active one.
 * fx-hlreturn round 4 (review r3, finding 3): a hidden window is shown
 * without activation and then asked to the foreground once
 * (SetForegroundWindow), as Windows' DirectDraw shows it with its mode
 * (Wine 10.0 dlls/ddraw/ddraw.c device_parent_mode_changed: SWP_SHOWWINDOW |
 * SWP_NOACTIVATE) after SetCooperativeLevel's activation. Granted, the
 * desktop activates it; refused by the foreground lock, the desktop flashes
 * its taskbar button (fx-xprocwin round 2) and USER activates nothing in the
 * background, so the window waits shown and not active, reachable by the
 * user (unshown_show). ShowWindow(SW_SHOW) used to activate it inside USER
 * even when the desktop refused (u32_activate_background).
 * Round 6 (T23 trial boot 187): MODE, the show right before the display mode
 * is asked for (SetDisplayMode). USER's mode show (w32_user_display_show_mode)
 * keeps the window out of the desktop's scene until the mode is answered:
 * Windows shows it only with its mode, and its contents for the old size
 * (first dark, then the launcher drawn at 640x480 on the 1024x768 desktop,
 * 0.7 s) were composed before the mode change. */
static DDRESULT exclusive_show(uintptr_t hwnd, BOOL band, BOOL mode) {
  uintptr_t active;
  if (application_active(hwnd, &active)) {
    user.show(hwnd, 8 /* SW_SHOWNA */);
    /* fx-ddrawtop: topmost only as the foreground window (Windows test:
     * SetActiveWindow alone, or another foreground window, leaves the
     * extended style unchanged). */
    if (active == hwnd && band)
      exclusive_topmost(hwnd, 1);
    else if (band)
      band_record(hwnd, 2, (DWORD)user.get_window_long(hwnd, -20));
    return 0;
  }
  if (!user.visible || !user.visible(hwnd)) {
    if (mode && user.show_mode)
      user.show_mode(hwnd);
    else
      user.show(hwnd, 8 /* SW_SHOWNA */);
  }
  if (!user.foreground(hwnd))
    return DDERR_NOEXCLUSIVEMODE;
  /* fx-ddrawtop: the activation was granted (the desktop's answer moves
   * GetForegroundWindow later): the window is the foreground window. */
  if (band)
    exclusive_topmost(hwnd, 1);
  return 0;
}
/* fx-hlreturn: the exclusive level does not show a hidden window. Wine 10.0
 * dlls/ddraw/tests/ddraw7.c test_window_style, run on Windows: after
 * SetCooperativeLevel(DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN) on a window that is
 * hidden and not the foreground window its style has no WS_VISIBLE and its
 * extended style is unchanged (Wine itself shows it there: todo_wine), and
 * test_coop_level_activateapp: that hidden window still receives
 * WM_ACTIVATEAPP from the same call. The window appears with the mode
 * (Wine 10.0 ddraw.c device_parent_mode_changed: SWP_SHOWWINDOW |
 * SWP_NOACTIVATE). It used to be shown here: Half-Life's launcher, created
 * hidden and given to DirectDraw about three seconds before SetDisplayMode,
 * stood on the desktop as a black window all that time (trial hl184.log 979,
 * 989, 1021; the mode at 878.3 s).
 *
 * dd_native_exclusive_show does the deferred part when the program takes the
 * screen. MODE: right before the display mode is asked for. The desktop
 * grants a mode to the active application only, so a program with no active
 * window is shown and activated first; no message is dispatched between that
 * and the mode request, so nothing is painted on the desktop. With another
 * window of the program active the window stays hidden until the mode is set
 * (dd_native_fullscreen_window). Otherwise (the ddraw-windowed shim: its
 * window mode, or its primary surface; every other exclusive primary needs
 * a mode, surface.c) it is shown now.
 * Round 2 (review finding 5): the desktop may refuse the activation (the
 * foreground lock, while the user works in another application). The call
 * fails and the window waits again as before it, hidden: left on the desktop
 * it would be the black window of item 1, and no longer marked as waiting the
 * next SetDisplayMode asked for a mode the desktop grants only to the active
 * application. UNSHOWN stays set until the activation is granted; a message
 * of the show that ends the level clears it (dd_native_exclusive_end).
 * Round 4 (review r3, finding 3): refused, the window waits shown and not
 * active, with its taskbar button flashing, instead of hidden (unshown_show). */
DDRESULT dd_native_exclusive_show(uintptr_t hwnd, BOOL mode) {
  uintptr_t active;
  if (!hwnd || hwnd != unshown.hwnd || !bind_user())
    return 0;
  if (mode && !user.visible(hwnd) && application_active(hwnd, &active))
    return 0;
  return unshown_show(hwnd, 1, mode);
}
/* fx-hlreturn round 7 (review r6, finding 3): SetDisplayMode returns. What
 * its mode show (exclusive_show, MODE) still holds off the desktop's scene
 * ends: the desktop answered no mode request (the same mode's lease came from
 * USER's cache, a refusal USER does not retry, a failure before the request);
 * a granted or borrowed mode ended it already. Before the window is fitted to
 * the mode (dd_native_fullscreen_window). */
void dd_native_exclusive_shown(uintptr_t hwnd) {
  if (hwnd && bind_user() && user.show_mode_end)
    user.show_mode_end(hwnd);
}
/* REQUIRED: the call fails without the activation.
 * Round 3 (review r2, finding 2): the desktop's foreground policy is asked
 * before anything is asked of the desktop's activation
 * (w32_user_display_activate_may). Refused, the program's own activation of
 * the window (SetCooperativeLevel) ends: no two applications believe they
 * are active. A refusal after that answer (the policy changed in between)
 * ends it too.
 * Round 4 (review r3, finding 3): a program refused the foreground stays
 * reachable, as on Windows. At the first refusal the window is shown without
 * activation and the one foreground request (exclusive_show) is refused, so
 * the desktop flashes its taskbar button; the call fails and the window waits
 * shown (REFUSED). Clicking the button or the window activates it: the
 * program receives WM_ACTIVATEAPP(TRUE) and its next SetDisplayMode sets the
 * mode. A program that retries every frame meanwhile asks only the policy
 * (DESK_FG_MAY): nothing more is shown, flashed or activated. Round 3 kept the
 * window hidden, with no taskbar button: a program that waits for
 * WM_ACTIVATEAPP(TRUE) before it retries waited for good. */
static DDRESULT unshown_show(uintptr_t hwnd, BOOL required, BOOL mode) {
  BOOL waiting = (user.visible && !user.visible(hwnd)) || (hwnd == unshown.hwnd && unshown.refused);
  BOOL may = !required || !waiting || !user.activate_may || user.activate_may(hwnd, DD_USER_ASK);
  /* Round 5 (review r4, finding 6): the policy's answer can end the
   * program's activation here, on its thread (WM_ACTIVATE(WA_INACTIVE),
   * WM_ACTIVATEAPP(FALSE)), and a handler that leaves the exclusive level
   * (SetCooperativeLevel(DDSCL_NORMAL), Release) ends this wait: nothing is
   * shown or asked for a window whose program left exclusive mode. */
  if (hwnd != unshown.hwnd)
    return DDERR_NOEXCLUSIVEMODE;
  if (!may && unshown.refused)
    return DDERR_NOEXCLUSIVEMODE;
  DDRESULT result = exclusive_show(hwnd, unshown.band, mode);
  if (hwnd != unshown.hwnd)
    return result;
  if (!result) {
    unshown.hwnd = 0;
    unshown.refused = 0;
    return result;
  }
  /* Round 5 (review r4, finding 3): the activation was refused although the
   * policy was not asked (a window the program showed itself, or the
   * ddraw-windowed shim's primary surface) or allowed it: the program's own
   * activation of the window (the claimed foreground, or its background form)
   * ends at this first refusal, as when the policy refuses, so that no
   * program keeps seeing itself in the foreground while another application
   * has the keyboard; the retries then ask only the policy (REFUSED), so the
   * taskbar button flashes once. */
  if (may && user.activate_may)
    (void)user.activate_may(hwnd, DD_USER_REFUSED);
  if (hwnd != unshown.hwnd)
    return result;
  if (!required) {
    unshown.hwnd = 0;
    unshown.refused = 0;
    return result;
  }
  unshown.refused = 1;
  return result;
}
DDRESULT dd_native_exclusive_window(uintptr_t hwnd, BOOL changes, BOOL band) {
  extern DWORD API GetCurrentThreadId(void);
  if (!bind_user() || !user.show || !user.foreground || !user.window_thread || !user.get_window_long)
    return DDERR_UNSUPPORTED;
  if (user.window_thread(hwnd, 0) != GetCurrentThreadId() ||
      (user.get_window_long(hwnd,-16) & 0x40000000u /* WS_CHILD */))
    return DDERR_INVALIDPARAMS;
  /* fx-alttab: the activation half of the same policy. Without
   * NOWINDOWCHANGES the window is minimised when the program is deactivated
   * (Wine 10.0 wined3d swapchain.c wined3d_swapchain_activate:
   * ShowWindow(SW_MINIMIZE)); the desktop does it with the revoke, USER
   * passes the choice with the lease request. */
  if (user.window_changes)
    user.window_changes(hwnd, changes);
  /* fx-ddrawtop round 4: each exclusive call decides the band again (Wine
   * captures NO_WINDOW_CHANGES per swapchain). BAND is FALSE under the
   * ddraw-windowed shim (review F4): a desktop window keeps its band. */
  if (band_window == hwnd)
    band_window = 0;
  unshown.hwnd = 0;
  unshown.refused = 0;
  if (!changes) return 0;
  uintptr_t active;
  BOOL running = application_active(hwnd, &active);
  if (user.visible && !user.visible(hwnd) && active != hwnd) {
    unshown.hwnd = hwnd;
    unshown.band = band;
    band_record(hwnd, 6, (DWORD)user.get_window_long(hwnd, -20));
    if (!running && user.activate_app) {
      user.activate_app(hwnd);
      /* fx-hlreturn round 6 (review r5, finding 3): the activation runs the
       * program's handlers (a background form ending sends WA_INACTIVE), and
       * one that leaves the exclusive level there (SetCooperativeLevel
       * (DDSCL_NORMAL): dd_native_exclusive_end) stopped tracking the window,
       * while this call goes on and device.c keeps its exclusive level. The
       * window still waits hidden for its mode: SetDisplayMode must show and
       * activate it, or the desktop refused the mode of a hidden window of an
       * inactive application on every retry. */
      if (unshown.hwnd != hwnd && dd_native_window_live(hwnd) && user.visible && !user.visible(hwnd)) {
        unshown.hwnd = hwnd;
        unshown.band = band;
        unshown.refused = 0;
      }
    }
    return 0;
  }
  return exclusive_show(hwnd, band, 0);
}
/* fx-wormsplay: Windows' DirectDraw gives the exclusive full-screen window
 * the size of the display mode SetDisplayMode sets. Wine 9.0 dlls/ddraw/
 * ddraw.c device_parent_mode_changed (the mode change of an exclusive
 * object): SetWindowPos(window, HWND_TOP, desktop rectangle of the output,
 * SWP_SHOWWINDOW | SWP_NOACTIVATE); Wine 10.0 dlls/ddraw/tests/ddraw1.c
 * test_coop_level_mode_set, a conformance test that runs on Windows, checks
 * GetWindowRect(window) == the new mode right after SetDisplayMode, with
 * WM_WINDOWPOSCHANGING/CHANGED and WM_SIZE on the way. Trial upd12q: Worms
 * Armageddon's cooperative window (WAGame, a WS_POPUP sized to the 1024x768
 * desktop) kept its desktop size under the 640x480x8 mode; MFC's CenterWindow
 * centres every front-end dialog on that owner and clamps it to the
 * 640x480 work area, which put the intro at -80,-77 and the menus at -5,-3
 * (the intro drawn off the top-left of the screen). Already the mode's size
 * and shown: nothing to do (no restacking round trip). */
DDRESULT dd_native_fullscreen_window(uintptr_t hwnd, DWORD width, DWORD height) {
  if (!bind_user() || !user.place || !user.window_rect || !user.visible || !user.get_window_long)
    return DDERR_UNSUPPORTED;
  if (user.get_window_long(hwnd, -16) & 0x40000000u /* WS_CHILD */)
    return DDERR_INVALIDPARAMS;
  RECT r;
  if (user.window_rect(hwnd, &r) && user.visible(hwnd) && !r.left && !r.top &&
      r.right == (LONG)width && r.bottom == (LONG)height)
    return 0;
  return user.place(hwnd, 0 /* HWND_TOP */, 0, 0, (int)width, (int)height,
                    0x0040 | 0x0010 /* SWP_SHOWWINDOW | SWP_NOACTIVATE */)
             ? 0
             : DDERR_INVALIDPARAMS;
}
BOOL dd_native_window_live(uintptr_t hwnd) {
  return bind_user() && user.window_thread && user.window_thread(hwnd,0)!=0;
}

/* fx-hlvideo: one record per EnumDisplayModes call, so a trial log shows
 * what a program asked for and how many modes it was given (Half-Life's
 * Video modes list). Never per mode, never per frame. */
static char *put_text(char *at, char *end, const char *text) {
  while (*text && at < end)
    *at++ = *text++;
  return at;
}
static char *put_number(char *at, char *end, DWORD value) {
  char digits[10];
  unsigned n = 0;
  do {
    digits[n++] = (char)('0' + value % 10);
    value /= 10;
  } while (value && n < sizeof(digits));
  while (n && at < end)
    *at++ = digits[--n];
  return at;
}
/* fx-ddrawtop: "[ddraw] exclusive-band hwnd= change= exstyle=", one line
 * when DirectDraw decides the exclusive window's band, at most 4 per kind
 * and process, never per frame. change: 1 made topmost at the exclusive
 * level, 2 left alone (not the foreground window), 3 made non-topmost at
 * DDSCL_NORMAL, 4 given back by the restore timer, 5 given back when the
 * exclusive primary surface was created (fx-ddrawtop round 4), 6 a hidden
 * window left hidden until its mode (fx-hlreturn). */
static void band_record(uintptr_t hwnd, DWORD change, DWORD exstyle) {
  static DWORD written[7];
  if (change >= 7 || written[change] >= 4)
    return;
  written[change]++;
  char line[120], *at = line, *end = line + sizeof(line) - 1;
  const char *names[] = {"[ddraw] exclusive-band hwnd=", " change=", " exstyle="};
  DWORD values[] = {(DWORD)hwnd, change, exstyle};
  for (unsigned i = 0; i < 3; i++) {
    at = put_text(at, end, names[i]);
    at = put_number(at, end, values[i]);
  }
  *at = 0;
  w32r_gate(CIUKI_SYS_DEBUG_WRITE, (DWORD)(uintptr_t)line, (DWORD)(at - line), 0);
}
void dd_native_record_modes(DWORD generation, DWORD flags, DWORD width,
                            DWORD height, DWORD bpp, DWORD given, DWORD stopped) {
  char line[160], *at = line, *end = line + sizeof(line) - 1;
  const char *names[] = {"[ddraw] enum-modes generation=", " flags=", " filter=", "x", "x",
                         " given=", " stopped="};
  DWORD values[] = {generation, flags, width, height, bpp, given, stopped};
  for (unsigned i = 0; i < 7; i++) {
    at = put_text(at, end, names[i]);
    at = put_number(at, end, values[i]);
  }
  *at = 0;
  w32r_gate(CIUKI_SYS_DEBUG_WRITE, (DWORD)(uintptr_t)line, (DWORD)(at - line), 0);
}
