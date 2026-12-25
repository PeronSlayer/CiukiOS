/* fx-hlfps: the per-frame cost of USER32 for a GoldSrc frame on the Mesa
 * provider, on production USER, GDI and DirectDraw (the fx-hlreturn
 * fixture: the program's menu, its engine window and the ChangeDisplaySettings
 * carrier whose lease the GL window borrows).
 *
 * Trial boot 190 (upd14h, Half-Life on the T23, docs/directives/fx-hlfps.md):
 * 303 of 316 seconds CPU-bound at 26 fps, the GPU busy 29 %; USER32 was
 * 22.9 % of the process's samples (u32_root 5,657, primary_inputs_changed /
 * primary_qualifies 3,354, u32_window 1,093, w32_copy 888,
 * u32_display_cache 358) and the two system-call return points 34 %
 * (ntdll w32_ciuki_call 11,620, the gate page 7ffe0100 12.2 %).
 *
 * One frame is what the engine's and the client's code call per frame
 * (GPL sources of the same lineage; no program name in any USER rule):
 *  - Sys_SendKeyEvents (Quake sys_win.c): PeekMessage(PM_NOREMOVE) until the
 *    queue is empty, each message through GetMessage, TranslateMessage and
 *    DispatchMessage;
 *  - IN_Accumulate and IN_MouseMove (Half-Life SDK 2.3 cl_dll/inputw32.cpp,
 *    Quake in_win.c): GetCursorPos and SetCursorPos to the window's centre,
 *    twice;
 *  - the engine's active-application test: GetForegroundWindow and
 *    GetActiveWindow (counted as one pair a frame, an upper bound);
 *  - wglSwapBuffers on the Mesa provider (opengl32 context.c w32_gl_swap ->
 *    present.c gl_present: gl_refresh_target and gl_target, each one
 *    w32_user_gl_target; mesa.c gl_mesa_present -> present.c gl_mesa_lease:
 *    w32_user_gl_target and w32_user_display_lease; gl_lease_presented:
 *    w32_user_display_presented).
 * ClipCursor, ShowCursor and SetCapture are made at activation only (Quake
 * in_win.c IN_ActivateMouse); they are measured per call, not per frame.
 *
 * Reported per frame: host thread CPU time in USER (the fixture's kernel
 * and desktop transports excluded), the kernel calls (int 0x80, ntdll
 * w32_ciuki_call) and gate calls (the 7ffe0100 page) USER made, window
 * lookups and the slots they examined, and u32_display_cache runs. The
 * counters a base tree does not have read as absent ("-").
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <linux/perf_event.h>
/* runtime.c's host counters (UINT, the type fx-hlperf3's lookup test and
 * test_user32.py LATER_ENTRIES give u32_window_probes); a historical tree
 * may lack them. */
extern UINT u32_window_lookups __attribute__((weak)), u32_window_probes __attribute__((weak));
extern BOOL u32_window_index_verify __attribute__((weak));
extern UINT u32_display_cache_calls __attribute__((weak));
static unsigned hf_calls, hf_gates;
static uint64_t hf_backend_ns, hf_backend_instr, hf_backend_misses;
static int32_t (*hf_call_next)(void *, DWORD);
static DWORD (*hf_gate_next)(DWORD, DWORD, DWORD, DWORD);
static uint64_t hf_now(void) {
  struct timespec t;
  clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
  return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec;
}
/* The host's own counters, user mode only (perf_event_open; an unprivileged
 * process may count itself at perf_event_paranoid 2): instructions retired,
 * which the host's load does not change, and last-level cache misses (the
 * memory reads of a cold frame). Absent ("-") where the host refuses them. */
static int hf_perf[2] = {-1, -1};
static void hf_perf_open(void) {
  static const unsigned long long config[2] = {PERF_COUNT_HW_INSTRUCTIONS, PERF_COUNT_HW_CACHE_MISSES};
  for (int k = 0; k < 2; k++) {
    if (hf_perf[k] >= 0)
      continue;
    struct perf_event_attr a;
    memset(&a, 0, sizeof(a));
    a.type = PERF_TYPE_HARDWARE;
    a.size = sizeof(a);
    a.config = config[k];
    a.exclude_kernel = 1;
    a.exclude_hv = 1;
    hf_perf[k] = (int)syscall(SYS_perf_event_open, &a, 0, -1, -1, 0);
  }
}
static uint64_t hf_counter(int k) {
  uint64_t v = 0;
  if (hf_perf[k] < 0 || read(hf_perf[k], &v, sizeof(v)) != (ssize_t)sizeof(v))
    return 0;
  return v;
}
/* Which calls a frame makes (one recording pass): kernel calls by W32
 * operation and the record's first word after the header (its action),
 * gate calls by system call number and first argument. */
static BOOL hf_recording;
static struct { char kind; DWORD a, b; unsigned n; } hf_kinds[16];
static void hf_record(char kind, DWORD a, DWORD b) {
  if (!hf_recording)
    return;
  for (unsigned i = 0; i < 16; i++) {
    if (!hf_kinds[i].n) { hf_kinds[i].kind = kind; hf_kinds[i].a = a; hf_kinds[i].b = b; }
    if (hf_kinds[i].kind == kind && hf_kinds[i].a == a && hf_kinds[i].b == b) { hf_kinds[i].n++; return; }
  }
}
static int32_t hf_call(void *record, DWORD bytes) {
  hf_calls++;
  if (bytes >= 20) {
    const struct ciuki_w32_header *h = record;
    DWORD first;
    memcpy(&first, (const uint8_t *)record + 16, 4);
    hf_record('k', h->operation, first);
  }
  uint64_t t = hf_now(), i = hf_counter(0), m = hf_counter(1);
  int32_t e = hf_call_next(record, bytes);
  hf_backend_instr += hf_counter(0) - i;
  hf_backend_misses += hf_counter(1) - m;
  hf_backend_ns += hf_now() - t;
  return e;
}
static DWORD hf_gate(DWORD a, DWORD b, DWORD c, DWORD d) {
  hf_gates++;
  hf_record('g', a, b);
  uint64_t t = hf_now(), i = hf_counter(0), m = hf_counter(1);
  DWORD e = hf_gate_next(a, b, c, d);
  hf_backend_instr += hf_counter(0) - i;
  hf_backend_misses += hf_counter(1) - m;
  hf_backend_ns += hf_now() - t;
  return e;
}
struct hf_sample {
  uint64_t ns, backend_ns, instr, backend_instr, misses, backend_misses;
  unsigned calls, gates;
  UINT lookups, probes, cache;
};
static struct hf_sample hf_take(void) {
  return (struct hf_sample){hf_now(), hf_backend_ns, hf_counter(0), hf_backend_instr, hf_counter(1), hf_backend_misses,
                            hf_calls, hf_gates,
                            &u32_window_lookups ? u32_window_lookups : 0,
                            &u32_window_probes ? u32_window_probes : 0,
                            &u32_display_cache_calls ? u32_display_cache_calls : 0};
}
static HDC hf_dc;
static LONG hf_cx, hf_cy;
static unsigned hf_messages, hf_frames_ok;
static void hf_pump(void) {
  MSG m;
  for (unsigned k = 0; k < 64 && PeekMessageA(&m, 0, 0, 0, PM_NOREMOVE); k++) {
    if (!GetMessageA(&m, 0, 0, 0))
      break;
    TranslateMessage(&m);
    DispatchMessageA(&m);
    hf_messages++;
  }
}
static void hf_frame(void) {
  hf_pump();
  POINT p;
  for (unsigned k = 0; k < 2; k++) {
    GetCursorPos(&p);
    SetCursorPos(hf_cx, hf_cy);
  }
  (void)GetForegroundWindow();
  (void)GetActiveWindow();
  DWORD v[4] = {0, 0, 0, 0};
  w32_user_gl_target(U32_PTR(hf_dc), v);
  w32_user_gl_target(U32_PTR(hf_dc), v);
  struct dd_lease l = {0};
  if (w32_user_gl_target(U32_PTR(hf_dc), v) > 0 && v[3] &&
      !w32_user_display_lease(v[2], 1024, 768, hr_bpp, &l) && l.active) {
    w32_user_display_presented(l.token, l.generation);
    hf_frames_ok++;
  }
}
static void hf_report(const char *what, unsigned n, struct hf_sample a, struct hf_sample b) {
  double user_ns = (double)((b.ns - a.ns) - (b.backend_ns - a.backend_ns)) / n;
  char lookups[32] = "-", probes[32] = "-", cache[32] = "-", instr[32] = "-", misses[32] = "-";
  if (hf_perf[0] >= 0)
    snprintf(instr, sizeof(instr), "%.0f", (double)((b.instr - a.instr) - (b.backend_instr - a.backend_instr)) / n);
  if (hf_perf[1] >= 0)
    snprintf(misses, sizeof(misses), "%.1f", (double)((b.misses - a.misses) - (b.backend_misses - a.backend_misses)) / n);
  if (&u32_window_lookups) snprintf(lookups, sizeof(lookups), "%.1f", (double)(b.lookups - a.lookups) / n);
  if (&u32_window_probes) snprintf(probes, sizeof(probes), "%.1f", (double)(b.probes - a.probes) / n);
  if (&u32_display_cache_calls) snprintf(cache, sizeof(cache), "%.2f", (double)(b.cache - a.cache) / n);
  printf("COST fx-hlfps %s: user_ns=%.0f user_instructions=%s user_llc_misses=%s kernel_calls=%.2f gate_calls=%.2f "
         "lookups=%s probes=%s display_cache=%s\n",
         what, user_ns, instr, misses, (double)(b.calls - a.calls) / n, (double)(b.gates - a.gates) / n, lookups, probes,
         cache);
}
/* The best of five batches: the host's other work only ever adds time. */
static void hf_measure(const char *what, unsigned n, void (*one)(void)) {
  struct hf_sample best_a = {0}, best_b = {0};
  double best = -1;
  for (unsigned batch = 0; batch < 5; batch++) {
    outgoing_count = 0; /* the fixture's log of desktop requests (4096) */
    struct hf_sample a = hf_take();
    for (unsigned i = 0; i < n; i++)
      one();
    struct hf_sample b = hf_take();
    double t = (double)((b.ns - a.ns) - (b.backend_ns - a.backend_ns));
    if (best < 0 || t < best) {
      best = t;
      best_a = a;
      best_b = b;
    }
  }
  hf_report(what, n, best_a, best_b);
}
/* Cold: what the game's own frame does to USER's data on the trial machine
 * (a 512 KB second-level cache, no third level, a 64-entry data TLB): its
 * engine, the GL driver and Mesa touch far more than that between two
 * frames, so each frame finds USER's tables in memory, not in a cache. The
 * fixture's whole static data (the window table included) is flushed
 * before each frame, outside the timed part; this host's 96 MB third-level
 * cache would otherwise keep every table warm. */
extern char __data_start[], _end[];
static void hf_cold(void) {
#if defined(__x86_64__) || defined(__i386__)
  for (char *p = (char *)((uintptr_t)__data_start & ~(uintptr_t)63); p < _end; p += 64)
    __builtin_ia32_clflush(p);
  __builtin_ia32_mfence();
#endif
}
static void hf_measure_cold(const char *what, unsigned n) {
  struct hf_sample best_a = {0}, best_b = {0};
  double best = -1;
  for (unsigned batch = 0; batch < 3; batch++) {
    outgoing_count = 0;
    struct hf_sample a = hf_take(), b = a;
    for (unsigned i = 0; i < n; i++) {
      hf_cold();
      struct hf_sample x = hf_take();
      hf_frame();
      struct hf_sample y = hf_take();
      b.ns += y.ns - x.ns;
      b.backend_ns += y.backend_ns - x.backend_ns;
      b.instr += y.instr - x.instr;
      b.backend_instr += y.backend_instr - x.backend_instr;
      b.misses += y.misses - x.misses;
      b.backend_misses += y.backend_misses - x.backend_misses;
      b.calls += y.calls - x.calls;
      b.gates += y.gates - x.gates;
      b.lookups += y.lookups - x.lookups;
      b.probes += y.probes - x.probes;
      b.cache += y.cache - x.cache;
    }
    double t = (double)((b.ns - a.ns) - (b.backend_ns - a.backend_ns));
    if (best < 0 || t < best) {
      best = t;
      best_a = a;
      best_b = b;
    }
  }
  hf_report(what, n, best_a, best_b);
}
static void hf_peek(void) { MSG m; (void)PeekMessageA(&m, 0, 0, 0, PM_NOREMOVE); }
static void hf_get_cursor(void) { POINT p; GetCursorPos(&p); }
static void hf_set_cursor(void) { SetCursorPos(hf_cx, hf_cy); }
static void hf_foreground(void) { (void)GetForegroundWindow(); }
static void hf_active(void) { (void)GetActiveWindow(); }
static void hf_focus(void) { (void)GetFocus(); }
static void hf_async(void) { (void)GetAsyncKeyState('W'); }
static void hf_key(void) { (void)GetKeyState('W'); }
static void hf_show_cursor(void) { ShowCursor(0); ShowCursor(1); }
static void hf_clip(void) { RECT r = {0, 0, 1024, 768}; ClipCursor(&r); }
static void hf_target(void) { DWORD v[4]; w32_user_gl_target(U32_PTR(hf_dc), v); }
static void hf_lease(void) {
  struct dd_lease l;
  (void)w32_user_display_lease(U32_PTR(hr_game), 1024, 768, hr_bpp, &l);
}
static void hf_presented(void) { w32_user_display_presented(lease_token, lease_generation); }
/* "extra[,churn]". extra: helper windows of the process (a launcher's or an
 * MFC program's controls, an IME window), hidden, created before the game's
 * windows. churn: windows created before the game's and destroyed once they
 * exist (the launcher's pages and dialogs of the menus played before): the
 * game's windows then sit above that many empty slots. */
static void test_hlfps(const char *extra_text) {
  unsigned extra = extra_text ? (unsigned)atoi(extra_text) : 0;
  const char *comma = extra_text ? strchr(extra_text, ',') : 0;
  unsigned churn = comma ? (unsigned)atoi(comma + 1) : 0;
  CHECK(churn <= 400);
  host_modules = real_gdi = 1;
  u32_gdi = 0;
  u32_gdi_ensure();
  gm_brush = host_gdi_proc("CreateSolidBrush");
  gm_delete = host_gdi_proc("DeleteObject");
  WNDCLASSA wc = {.lpfnWndProc = gm_proc, .lpszClassName = "gamemenus page"};
  CHECK(RegisterClassA(&wc));
  HWND helpers[64] = {0};
  CHECK(extra <= 64);
  HWND helper_root = extra ? CreateWindowExA(0, "Static", "helpers", WS_POPUP, 0, 0, 10, 10, 0, 0, 0, 0) : 0;
  for (unsigned i = 0; i < extra; i++)
    CHECK(helpers[i] = CreateWindowExA(0, i & 1 ? "Button" : "Static", "x", WS_CHILD | WS_VISIBLE,
                                       0, (int)(20 * i), 100, 20, helper_root, (HMENU)(uintptr_t)(100 + i), 0, 0));
  static HWND transient[400];
  for (unsigned i = 0; i < churn; i++)
    CHECK(transient[i] = CreateWindowExA(0, "Static", "page", WS_POPUP, 0, 0, 64, 64, 0, 0, 0, 0));
  const char *offer = getenv("CIUKI_HLRETURN_OFFER"), *depth = getenv("CIUKI_HLRETURN_BPP");
  hr_start(offer ? offer : "ram", depth ? (DWORD)atoi(depth) : 16);
  for (unsigned i = 0; i < churn; i++)
    CHECK(DestroyWindow(transient[i]));
  discard();
  hr_play();
  if (GetForegroundWindow() != hr_game) { /* the game is the active application, as in play */
    UINT on[2] = {1, 1};
    event(u32_window(hr_game), DESK_V3_ACTIVATE, on, 2);
    u32_pump();
    discard();
  }
  CHECK(GetForegroundWindow() == hr_game);
  /* The kernel routes the leased screen's mouse to the game (fx-wormsmouse:
   * proc/lease_input.c, the fixture's route model): GetCursorPos reads and
   * SetCursorPos warps the route's position, and a warp queues the
   * WM_MOUSEMOVE the next PeekMessage retrieves. */
  route_armed = 1;
  route_refuse = route_rewire = 0;
  route_error = 0;
  route_w = 1024;
  route_h = 768;
  route_window = u32_window(hr_game)->wire;
  route_publish();
  UINT warps = route_warps, gets = route_gets;
  hf_dc = GetDC(hr_game); /* the GL context keeps its DC (CS_OWNDC) */
  CHECK(hf_dc);
  RECT client;
  CHECK(GetClientRect(hr_game, &client));
  hf_cx = client.right / 2;
  hf_cy = client.bottom / 2;
  BOOL verify = &u32_window_index_verify ? u32_window_index_verify : 0;
  if (&u32_window_index_verify)
    u32_window_index_verify = 0; /* the host model's cross-check scan is not USER's cost */
  hf_perf_open();
  hf_call_next = u32_backend.call;
  hf_gate_next = u32_backend.gate;
  u32_backend.call = hf_call;
  u32_backend.gate = hf_gate;
  for (unsigned i = 0; i < 64; i++)
    hf_frame(); /* settle: the first frames place and publish */
  outgoing_count = 0;
  hf_frames_ok = 0;
  unsigned windows = 0;
  for (UINT i = 0; i < U32_WINDOWS; i++)
    windows += u32_windows[i].handle != 0;
  char what[128];
  snprintf(what, sizeof(what), "frame windows=%u extra=%u churn=%u end=%u offer=%s bpp=%u", windows, extra, churn,
           (unsigned)u32_window_end, hr_offer, (unsigned)hr_bpp);
  /* CIUKI_HLFPS_FRAMES: a longer batch for a host profiler (gprof). */
  unsigned frames = getenv("CIUKI_HLFPS_FRAMES") ? (unsigned)atoi(getenv("CIUKI_HLFPS_FRAMES")) : 400;
  CHECK(frames >= 1 && frames <= 1000000);
  hf_measure(what, frames, hf_frame);
  CHECK(hf_frames_ok == 5 * frames); /* every frame was presented on the borrowed lease */
  snprintf(what, sizeof(what), "frame-cold windows=%u extra=%u churn=%u end=%u offer=%s bpp=%u", windows, extra, churn,
           (unsigned)u32_window_end, hr_offer, (unsigned)hr_bpp);
  hf_frames_ok = 0;
  hf_measure_cold(what, 100);
  CHECK(hf_frames_ok == 3 * 100);
  outgoing_count = 0;
  UINT frame_gates = route_gates, frame_gets = route_gets, frame_warps = route_warps;
  hf_recording = 1;
  for (unsigned i = 0; i < 100; i++)
    hf_frame();
  hf_recording = 0;
  printf("TRACE fx-hlfps frame system calls (per frame):");
  for (unsigned i = 0; i < 16 && hf_kinds[i].n; i++)
    printf(" %s %u.%u=%.2f", hf_kinds[i].kind == 'k' ? "w32" : "gate", (unsigned)hf_kinds[i].a,
           (unsigned)hf_kinds[i].b, hf_kinds[i].n / 100.0);
  printf("\n");
  printf("TRACE fx-hlfps cursor gates per frame: reads=%.2f warps=%.2f total=%.2f\n",
         (route_gets - frame_gets) / 100.0, (route_warps - frame_warps) / 100.0, (route_gates - frame_gates) / 100.0);
  CHECK(route_warps - frame_warps == 200);
  CHECK(route_gates - frame_gates == 200 + route_gets - frame_gets);
  hf_measure("call PeekMessage(empty)", 400, hf_peek);
  hf_measure("call GetCursorPos", 400, hf_get_cursor);
  hf_measure("call SetCursorPos", 400, hf_set_cursor);
  hf_measure("call GetForegroundWindow", 400, hf_foreground);
  hf_measure("call GetActiveWindow", 400, hf_active);
  hf_measure("call GetFocus", 400, hf_focus);
  hf_measure("call GetAsyncKeyState", 400, hf_async);
  hf_measure("call GetKeyState", 400, hf_key);
  hf_measure("call ShowCursor(0)+ShowCursor(1)", 400, hf_show_cursor);
  hf_measure("call ClipCursor", 400, hf_clip);
  hf_measure("call w32_user_gl_target", 400, hf_target);
  hf_measure("call w32_user_display_lease(borrowed)", 400, hf_lease);
  hf_measure("call w32_user_display_presented", 400, hf_presented);
  u32_backend.call = hf_call_next;
  u32_backend.gate = hf_gate_next;
  printf("TRACE fx-hlfps routed cursor: warps=%u reads=%u messages=%u\n", route_warps - warps, route_gets - gets, hf_messages);
  CHECK(route_warps - warps >= 5 * frames);
  route_armed = 0;
  route_publish();
  if (&u32_window_index_verify)
    u32_window_index_verify = verify;
  ClipCursor(0);
  CHECK(ReleaseDC(hr_game, hf_dc));
  hr_stop();
  for (unsigned i = extra; i-- > 0;)
    CHECK(DestroyWindow(helpers[i]));
  if (helper_root)
    CHECK(DestroyWindow(helper_root));
  for (int k = 0; k < 2; k++)
    if (hf_perf[k] >= 0) {
      close(hf_perf[k]);
      hf_perf[k] = -1;
    }
  printf("PASS fx-hlfps frame replay extra=%u messages=%u\n", extra, hf_messages);
}
