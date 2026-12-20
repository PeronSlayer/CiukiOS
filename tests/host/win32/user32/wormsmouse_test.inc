/* fx-wormsmouse (trial upd12t, boot 81, pid 46): Worms Armageddon's camera
 * "jumps suddenly, unmanageable" in every gameplay view.
 *
 * wa.exe's game window procedure (48B060h, WM_MOUSEMOVE) ignores a move at
 * its centre; any other adds LOWORD/HIWORD(lParam) minus the centre to the
 * camera and calls SetCursorPos(centre); at the start of a game it calls
 * ShowCursor(FALSE) and SetCursorPos(centre) (48B293h). In gameplay the
 * kernel routes the mouse (route=armed cover=0 window=5) and the old
 * SetCursorPos reached only the desktop (DESK_V3_WARP, 85-152 per 2 s in the
 * trial): the route's position was never recentred, so each WM_MOUSEMOVE
 * carried the whole distance from the centre. Here the production USER runs
 * that procedure on the fixture's kernel route (user32_test.c route_*,
 * the contract of proc/lease_input.c lease_input_cursor), and on the
 * desktop's path. */
static const int wmo_cx = 320, wmo_cy = 240;
static int64_t wmo_camera_x, wmo_camera_y;
static UINT wmo_moves, wmo_ignored, wmo_max;
static void (*wmo_between)(void); /* the hand moves on before the recentre */
/* fx-wormsmouse round 3: the moves the window receives, recorded only. */
static BOOL wmo_recording;
static UINT wmo_recorded;
static LPARAM wmo_rec_lp[8];
static DWORD wmo_rec_time[8];
/* fx-wormsmouse round 4: each recorded move's GetMessagePos, the recorded
 * left button downs, and a hook run on WM_NCHITTEST (USER's hit test while
 * it turns a pointer event into a message). */
static DWORD wmo_rec_pos[8];
static UINT wmo_rec_buttons;
static LPARAM wmo_rec_button_lp;
static DWORD wmo_rec_button_pos;
static void (*wmo_nchittest)(HWND);
static LRESULT W32API wmo_worms2_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  if (m == WM_NCHITTEST && wmo_nchittest)
    wmo_nchittest(h);
  if (m == WM_MOUSEMOVE && wmo_recording) {
    if (wmo_recorded < 8) {
      wmo_rec_lp[wmo_recorded] = lp;
      wmo_rec_time[wmo_recorded] = (DWORD)GetMessageTime();
      wmo_rec_pos[wmo_recorded] = GetMessagePos();
    }
    wmo_recorded++;
    return 0;
  }
  if (m == WM_LBUTTONDOWN && wmo_recording) {
    wmo_rec_buttons++;
    wmo_rec_button_lp = lp;
    wmo_rec_button_pos = GetMessagePos();
    return 0;
  }
  if (m == WM_MOUSEMOVE) { /* wa.exe 48B060h */
    int x = (int)((DWORD)lp & 0xffff), y = (int)(((DWORD)lp >> 16) & 0xffff);
    wmo_moves++;
    if (x == wmo_cx && y == wmo_cy) {
      wmo_ignored++;
      return 1;
    }
    wmo_camera_x += x - wmo_cx;
    wmo_camera_y += y - wmo_cy;
    UINT d = (UINT)(x > wmo_cx ? x - wmo_cx : wmo_cx - x), e = (UINT)(y > wmo_cy ? y - wmo_cy : wmo_cy - y);
    if (d < e) d = e;
    if (d > wmo_max) wmo_max = d;
    if (wmo_between) wmo_between();
    SetCursorPos(wmo_cx, wmo_cy);
    return 1;
  }
  return DefWindowProcA(h, m, wp, lp);
}
static void wmo_pump(void) { /* the game's PeekMessage loop (48B2C5h) */
  MSG msg;
  for (UINT i = 0; i < 4096 && PeekMessageA(&msg, 0, 0, 0, PM_REMOVE); i++) {
    TranslateMessage(&msg);
    DispatchMessageA(&msg);
  }
}
static void wmo_reset(void) {
  wmo_camera_x = wmo_camera_y = 0;
  wmo_moves = wmo_ignored = wmo_max = 0;
  wmo_between = 0;
}
static void wmo_race(void) { route_motion(5, 0); }
static struct u32_window *wmo_window;
/* The desktop's own path: the motion the desktop computed before it
 * applied the warp arrives while SetCursorPos waits for its RESULT. */
static UINT wmo_held_sent;
static uint64_t wmo_motion_ms; /* round 3: the desktop's event time */
static void wmo_desktop_motion(int x, int y) {
  uint64_t ns = wmo_motion_ms * 1000000u;
  UINT data[10] = {0, 0, 0, CIUKI_INPUT_MOTION, (UINT)ns, (UINT)(ns >> 32), 0, (UINT)x, (UINT)y, 0};
  event(wmo_window, DESK_MOTION, data, 10);
}
static int wmo_held_x = 328, wmo_held_y = 240; /* 323 + 5, computed before the desktop saw the warp */
/* fx-wormsmouse round 4: more of the desktop's traffic around the warp (wormsmouse_foreign_test.inc). */
static void (*wmo_extra_hook)(const struct ciuki_message *sent, BOOL after_result);
static void wmo_warp_hook(const struct ciuki_message *sent, BOOL after_result) {
  if (!after_result && sent->data[0] == DESK_V3_VERSION && sent->data[1] == DESK_V3_WARP && !wmo_held_sent) {
    wmo_held_sent = 1;
    wmo_desktop_motion(wmo_held_x, wmo_held_y);
  }
  if (wmo_extra_hook)
    wmo_extra_hook(sent, after_result);
}
extern volatile uint64_t g_ticks; /* kernel_bridge.c: GetTickCount, the desktop's clock */
/* fx-wormsmouse round 3: SetCursorPos on the desktop's path with a move the
 * desktop sent before it applied the warp (held behind the request); the
 * moves the window then receives, recorded. */
static BOOL wmo_desktop_warp(int x, int y, int held_x, int held_y, uint64_t held_ms) {
  wmo_held_sent = 0;
  wmo_held_x = held_x;
  wmo_held_y = held_y;
  wmo_motion_ms = held_ms;
  wmo_recorded = 0;
  desk_reply_hook = wmo_warp_hook;
  UINT warps_sent = sent_count(DESK_V3_WARP);
  BOOL ok = SetCursorPos(x, y);
  desk_reply_hook = 0;
  wmo_motion_ms = 0;
  CHECK(wmo_held_sent && sent_count(DESK_V3_WARP) == warps_sent + 1);
  wmo_recording = 1;
  wmo_pump();
  wmo_recording = 0;
  return ok;
}
/* fx-cursorshm: the production publisher races the production reader.
 * The second window has a different origin, so a torn window id is
 * observable even when x and y came from the same publication. */
struct cursor_race {
  void *page;
  DWORD first, second;
  unsigned started, stop;
};
static void *cursor_writer(void *arg) {
  struct cursor_race *r = arg;
  do {
    for (unsigned i = 0; i < 256; i++) {
      lease_cursor_publish(r->page, true, r->first, 13, 27);
      lease_cursor_publish(r->page, true, r->second, 41, 63);
    }
    __atomic_store_n(&r->started, 1, __ATOMIC_RELEASE);
    sched_yield();
  } while (!__atomic_load_n(&r->stop, __ATOMIC_ACQUIRE));
  return 0;
}
static void cursor_clip_reply(const struct ciuki_message *sent, BOOL after_result) {
  if (after_result || sent->data[0] != DESK_V3_VERSION || sent->data[1] != DESK_V3_POINTER)
    return;
  if (desk_get32(sent->data + 16) & DESK_V3_CLIP) {
    int x = (int)desk_get32(sent->data + 20), y = (int)desk_get32(sent->data + 24);
    route_x = x + route_clamp(route_x - x, (int)desk_get32(sent->data + 28) - 1);
    route_y = y + route_clamp(route_y - y, (int)desk_get32(sent->data + 32) - 1);
  }
  route_publish();
}
static void test_cursor_page(void) {
  POINT p;
  UINT gates = route_gates;
  CHECK(!GetCursorPos(NULL) && GetLastError() == 87);
  CHECK(GetCursorPos(&p) && p.x == wmo_cx && p.y == wmo_cy && route_gates == gates);
  desk_reply_hook = cursor_clip_reply;
  CHECK(ClipCursor(&(RECT){10, 20, 100, 120}));
  CHECK(GetCursorPos(&p) && p.x == 99 && p.y == 119 && route_gates == gates);
  CHECK(SetCursorPos(999, -5));
  CHECK(GetCursorPos(&p) && p.x == 99 && p.y == 20 && route_gates == gates + 1);
  CHECK(ClipCursor(NULL));
  desk_reply_hook = 0;
  CHECK(SetCursorPos(210, 220));
  CHECK(GetCursorPos(&p) && p.x == 210 && p.y == 220 && route_gates == gates + 2);
  lease_queued = 0;

  /* The legacy descriptor remains usable with no page or a v1 page
   * whose cursor extension has never been initialized. */
  const volatile struct ciuki_w32_queue_status *(*saved)(void) = u32_backend.queue_status;
  u32_backend.queue_status = 0;
  CHECK(GetCursorPos(&p) && p.x == 210 && p.y == 220 && route_gates == gates + 3);
  u32_backend.queue_status = saved;
  uint8_t *page = (void *)ui_kernel_queue_status();
  struct ciuki_w32_queue_cursor *c = (void *)(page + CIUKI_W32_QUEUE_CURSOR);
  memset(c, 0, sizeof(*c));
  CHECK(GetCursorPos(&p) && p.x == 210 && p.y == 220 && route_gates == gates + 4);
  c->sequence = 3; /* review r1: a writer that never finished: bounded retry, then the descriptor */
  CHECK(GetCursorPos(&p) && p.x == 210 && p.y == 220 && route_gates == gates + 5);
  c->sequence = 2; /* even again before the writer publishes (seq + 1, seq + 2) */
  route_publish();

  HWND other = CreateWindowExA(0, "Static", "cursor origin", WS_POPUP, 40, 55, 100, 100, 0, 0, 0, 0);
  CHECK(other && u32_window(other)->wire && u32_display_leased());
  POINT origin = u32_surface_origin(u32_window(other));
  CHECK(origin.x == 40 && origin.y == 55);
  struct cursor_race race = {.page = page, .first = route_window, .second = u32_window(other)->wire};
  gates = route_gates;
  lease_cursor_publish(page, true, race.second, 41, 63);
  CHECK(GetCursorPos(&p) && p.x == 81 && p.y == 118);
  pthread_t writer;
  CHECK(!pthread_create(&writer, 0, cursor_writer, &race));
  while (!__atomic_load_n(&race.started, __ATOMIC_ACQUIRE)) sched_yield();
  uint32_t seq = __atomic_load_n(&c->sequence, __ATOMIC_RELAXED);
  /* Review r1: a reader that finds no stable snapshot within its bound
   * (this host writer publishes in a tight loop on another CPU, which the
   * uniprocessor kernel never does) answers from the descriptor; it is
   * never torn either way. */
  unsigned fallbacks = 0;
  for (unsigned i = 0; i < 20000; i++) {
    UINT before = route_gates;
    CHECK(GetCursorPos(&p));
    if (route_gates != before) {
      fallbacks++;
      CHECK(route_gates == before + 1 && p.x == 210 && p.y == 220);
    } else
      CHECK((p.x == 13 && p.y == 27) || (p.x == 81 && p.y == 118));
    if (i == 10000)
      while (__atomic_load_n(&c->sequence, __ATOMIC_RELAXED) == seq) sched_yield();
  }
  __atomic_store_n(&race.stop, 1, __ATOMIC_RELEASE);
  CHECK(!pthread_join(writer, 0));
  CHECK(c->sequence != seq && route_gates == gates + fallbacks && fallbacks < 20000);
  printf("TRACE fx-cursorshm race: %u of 20000 reads fell back to the descriptor\n", fallbacks);
  gates = route_gates;
  /* The last racing read may have selected either window. Resolve the
   * original route again before retiring the second window. */
  route_publish();
  CHECK(GetCursorPos(&p) && p.x == 210 && p.y == 220 && route_gates == gates);
  CHECK(DestroyWindow(other));

  /* Kernel revoke can precede the desktop lease notification. */
  route_armed = 0;
  route_publish();
  u32_pointer = (POINT){17, 91};
  CHECK(u32_display_leased() && GetCursorPos(&p) && p.x == 17 && p.y == 91 && route_gates == gates);
  puts("PASS fx-cursorshm USER: clip, warp, legacy, 20000 concurrent reads and revoke");
}
static void test_wormsmouse(void) {
  UINT saved_override[3] = {display_override[0], display_override[1], display_override[2]};
  HWND saved_capture = u32_capture, saved_exclusive = u32_input_exclusive;
  display_override[0] = 640;
  display_override[1] = 480;
  display_override[2] = 8;
  WNDCLASSA c = {0};
  c.lpfnWndProc = wmo_worms2_proc;
  c.lpszClassName = "fx-wormsmouse Worms2";
  CHECK(RegisterClassA(&c));
  HWND h = CreateWindowExA(0, c.lpszClassName, "Worms2", WS_POPUP | WS_VISIBLE, 0, 0, 640, 480, 0, 0, 0, 0);
  CHECK(h);
  ValidateRect(h, 0);
  UINT gain[2] = {1, 1};
  wmo_window = u32_window(h);
  event(wmo_window, DESK_V3_ACTIVATE, gain, 2);
  u32_pump();
  SetCapture(h);
  CHECK(u32_capture == h);
  wmo_window->lease.active = 1;
  u32_display_cache();
  CHECK(u32_display_leased());
  POINT so = u32_surface_origin(wmo_window);
  CHECK(so.x == 0 && so.y == 0);
  discard();
  lease_queued = 0;
  route_armed = 1; route_refuse = 0;
  route_window = wmo_window->wire; route_x = 100; route_y = 100;
  route_warps = route_gets = route_refused = route_superseded = route_appended = 0;

  /* 1. Before: SetCursorPos does not reach the route (the kernel answers
   * ENODEV for the cursor call, as before fx-wormsmouse: only the desktop
   * hears of it). A steady hand, 2 counts a packet: 2, 4, 6 ... a message. */
  route_refuse = 1;
  wmo_reset();
  route_x = wmo_cx; route_y = wmo_cy;
  UINT warps_sent = sent_count(DESK_V3_WARP);
  for (UINT i = 0; i < 30; i++) {
    route_motion(2, 0);
    wmo_pump();
  }
  CHECK(wmo_camera_x == 2 * (30 * 31 / 2) && wmo_max == 60 && sent_count(DESK_V3_WARP) == warps_sent + 30);
  int64_t before_camera = wmo_camera_x;
  UINT before_max = wmo_max;

  /* 2. After: the route takes SetCursorPos. The game's start recentres;
   * the same hand moves the camera exactly as far as the mouse moved, with
   * no desktop round trip. */
  route_refuse = 0;
  route_publish();
  wmo_pump();
  lease_queued = 0;
  wmo_reset();
  CHECK(SetCursorPos(wmo_cx, wmo_cy));                       /* 48B2A6h */
  CHECK(route_x == wmo_cx && route_y == wmo_cy && route_refused == 1 && route_warps == 1);   /* window learnt once */
  warps_sent = sent_count(DESK_V3_WARP);
  for (UINT i = 0; i < 30; i++) {
    route_motion(2, 0);
    wmo_pump();
  }
  CHECK(wmo_camera_x == 60 && wmo_camera_y == 0 && wmo_max == 2);
  for (UINT i = 0; i < 30; i++) {
    route_motion(40, -3);
    wmo_pump();
  }
  CHECK(wmo_camera_x == 60 + 1200 && wmo_camera_y == -90 && wmo_max == 40);
  for (UINT i = 0; i < 10; i++) { /* a slow frame: four packets, one merged message */
    for (UINT k = 0; k < 4; k++) route_motion(-7, 2);
    wmo_pump();
  }
  CHECK(wmo_camera_x == 1260 - 280 && wmo_camera_y == -90 + 80 && wmo_max == 40);
  CHECK(sent_count(DESK_V3_WARP) == warps_sent && route_refused == 1 && route_warps == 71);
  wmo_pump();
  CHECK(wmo_ignored > 0 && route_warps == 71); /* the last recentre's own move, at the centre */
  printf("PASS fx-wormsmouse USER routed SetCursorPos: before, camera %lld for 60 counts of hand motion (max %u a message); "
         "after exact (max %u), %u warps, no desktop round trip\n",
         (long long)before_camera, before_max, wmo_max, route_warps);

  /* 3. The recentre race: the hand moves on after the game read its move
   * and before its SetCursorPos. The route gives that move the centre
   * (Wine merge_mousemove): never counted twice. */
  wmo_reset();
  wmo_between = wmo_race;
  for (UINT i = 0; i < 20; i++) {
    route_motion(3, 0);
    wmo_pump();
  }
  wmo_between = 0;
  wmo_pump();
  CHECK(wmo_camera_x == 60 && wmo_max == 3 && route_superseded == 20);

  /* 4. GetCursorPos is the routed position now, unread motion included:
   * Quake's mouse loop (GetCursorPos minus the centre, SetCursorPos centre)
   * without pumping between frames. */
  wmo_pump();
  lease_queued = 0;
  int64_t look = 0;
  for (UINT i = 0; i < 25; i++) {
    route_motion(i % 2 ? 9 : -4, 0);
    route_motion(1, 0);
    POINT p;
    CHECK(GetCursorPos(&p));
    look += p.x - wmo_cx;
    CHECK(SetCursorPos(wmo_cx, wmo_cy));
    lease_queued = 0; /* the frame's moves are the game's to read; drop them here */
  }
  CHECK(look == 12 * 10 - 13 * 3 && !route_gets);
  puts("PASS fx-wormsmouse USER: raced moves superseded, GetCursorPos reads the routed position");
  test_cursor_page();

  /* 5. The desktop's path (no route): the move the desktop computed before
   * the warp waits behind the request; it takes the new position, so the
   * game counts 3, not 3 + 8. Without one, SetCursorPos queues a move at
   * the new position (Wine set_cursor_pos). */
  route_armed = 0;
  wmo_window->lease.active = 0;
  u32_display_cache();
  CHECK(!u32_display_leased());
  UINT outside_gates = route_gates;
  CHECK(ClipCursor(&(RECT){10, 20, 100, 120}) && SetCursorPos(999, -5));
  POINT outside;
  CHECK(GetCursorPos(&outside) && outside.x == 99 && outside.y == 20 && route_gates == outside_gates);
  CHECK(ClipCursor(NULL));
  wmo_recording = 1;
  wmo_pump();
  wmo_recording = 0;
  wmo_reset();
  wmo_held_sent = 0;
  desk_reply_hook = wmo_warp_hook;
  warps_sent = sent_count(DESK_V3_WARP);
  wmo_desktop_motion(323, 240);
  wmo_pump();
  desk_reply_hook = 0;
  CHECK(wmo_held_sent && sent_count(DESK_V3_WARP) == warps_sent + 1);
  CHECK(wmo_camera_x == 3 && wmo_camera_y == 0 && wmo_ignored >= 1);
  POINT p;
  CHECK(GetCursorPos(&p) && p.x == wmo_cx && p.y == wmo_cy);
  wmo_reset();
  CHECK(SetCursorPos(100, 120));
  MSG msg;
  UINT moves = 0;
  while (PeekMessageA(&msg, 0, 0, 0, PM_REMOVE))
    if (msg.message == WM_MOUSEMOVE && msg.hwnd == h) {
      moves++;
      CHECK((DWORD)msg.lParam == (100u | 120u << 16));
    }
  CHECK(moves == 1);
  puts("PASS fx-wormsmouse USER desktop path: a move held behind SetCursorPos takes the new position; SetCursorPos queues one WM_MOUSEMOVE");

  /* fx-wormsmouse round 3 (Codex design-conformance review). */
  /* 6. Finding 1: the route is there but the warp does not reach it. The
   * route moves to another window under both attempts (EAGAIN twice), or
   * refuses the record: SetCursorPos fails (ERROR_ACCESS_DENIED, as its
   * other refusal) and sends no DESK_V3_WARP, which would move only the
   * desktop's copy while the route stays where it was (the round-1 defect,
   * reported as success). Only "no route" falls back to the desktop. */
  wmo_window->lease.active = 1;
  u32_display_cache();
  CHECK(u32_display_leased());
  route_armed = 1;
  route_refuse = 0;
  wmo_pump();
  lease_queued = 0;
  DWORD saved_route_window = route_window;
  route_x = 10;
  route_y = 20;
  route_publish();
  UINT refused0 = route_refused, warps0 = route_warps;
  warps_sent = sent_count(DESK_V3_WARP);
  route_rewire = 1;
  SetLastError(0);
  BOOL warped = SetCursorPos(wmo_cx, wmo_cy);
  DWORD warp_error = GetLastError();
  route_rewire = 0;
  if (warped || sent_count(DESK_V3_WARP) != warps_sent)
    printf("fx-wormsmouse round 3: exhausted EAGAIN: SetCursorPos=%d error=%lu DESK_V3_WARP sent=%u\n", (int)warped,
           (unsigned long)warp_error, sent_count(DESK_V3_WARP) - warps_sent);
  CHECK(!warped && warp_error == 5 && sent_count(DESK_V3_WARP) == warps_sent);
  CHECK(route_refused == refused0 + 2 && route_warps == warps0 && route_x == 10 && route_y == 20 && !lease_queued);
  CHECK(GetCursorPos(&p) && p.x == 10 && p.y == 20);
  route_window = saved_route_window;
  route_publish();
  route_error = -14; /* EFAULT: the record refused */
  SetLastError(0);
  warped = SetCursorPos(wmo_cx, wmo_cy);
  warp_error = GetLastError();
  route_error = 0;
  CHECK(!warped && warp_error == 5 && sent_count(DESK_V3_WARP) == warps_sent && route_x == 10 && !lease_queued);
  route_refuse = 1; /* ENODEV: no route for this process, the desktop's warp */
  route_publish();
  CHECK(SetCursorPos(wmo_cx, wmo_cy) && sent_count(DESK_V3_WARP) == warps_sent + 1);
  route_refuse = 0;
  route_publish();
  wmo_recording = 1; /* the move the desktop path queued */
  wmo_pump();
  wmo_recording = 0;
  CHECK(SetCursorPos(wmo_cx, wmo_cy) && route_x == wmo_cx && route_y == wmo_cy && route_warps == warps0 + 1);
  wmo_recording = 1;
  wmo_pump();
  wmo_recording = 0;
  lease_queued = 0;
  puts("PASS fx-wormsmouse round 3 USER: a warp the route refuses (EAGAIN twice, a refused record) fails with "
       "ERROR_ACCESS_DENIED and no desktop warp; no route falls back to the desktop");

  /* 7. Finding 2: the desktop's path without a capture, the new point over
   * no window of this process: the move the desktop sent before the warp
   * belongs to this process and stays as sent (Wine 10.0 server/queue.c
   * queue_hardware_message resolves the receiving thread's input queue,
   * then merge_mousemove merges there; another process's queue receives
   * the warp's move). Before: it was rewritten to the warp's point and
   * delivered here, outside the window. */
  route_armed = 0;
  route_publish();
  wmo_window->lease.active = 0;
  u32_display_cache();
  CHECK(!u32_display_leased());
  ReleaseCapture();
  CHECK(!u32_capture);
  CHECK(SetWindowPos(h, 0, 0, 0, 200, 150, SWP_NOZORDER | SWP_NOACTIVATE));
  RECT wr;
  CHECK(GetWindowRect(h, &wr) && wr.right == 200 && wr.bottom == 150);
  wmo_pump();
  uint64_t held = g_ticks;
  g_ticks += 40;
  CHECK(wmo_desktop_warp(400, 300, 50, 60, held));
  if (wmo_recorded != 1 || (DWORD)wmo_rec_lp[0] != (50u | 60u << 16))
    printf("fx-wormsmouse round 3: warp outside the window: %u moves, first lParam %08lx\n", wmo_recorded,
           (unsigned long)(DWORD)wmo_rec_lp[0]);
  CHECK(wmo_recorded == 1 && (DWORD)wmo_rec_lp[0] == (50u | 60u << 16) && wmo_rec_time[0] == (DWORD)held);
  CHECK(GetCursorPos(&p) && p.x == 400 && p.y == 300);

  /* 8. Finding 3: over this process's window the held move is merged: it
   * takes the warp's position and the warp's time (merge_mousemove sets
   * prev->time = msg->time, the set_cursor_pos message's tick count), as a
   * move queued by the append path is stamped. Before: MSG.time and
   * GetMessageTime gave the superseded move's time. */
  held = g_ticks;
  g_ticks += 40;
  DWORD warp_time = (DWORD)g_ticks;
  CHECK(wmo_desktop_warp(120, 100, 50, 60, held));
  if (wmo_recorded != 1 || wmo_rec_time[0] < warp_time)
    printf("fx-wormsmouse round 3: merged warp: %u moves, lParam %08lx time %lu (held %lu, warp %lu)\n", wmo_recorded,
           (unsigned long)(DWORD)wmo_rec_lp[0], (unsigned long)wmo_rec_time[0], (unsigned long)held,
           (unsigned long)warp_time);
  CHECK(wmo_recorded == 1 && (DWORD)wmo_rec_lp[0] == (120u | 100u << 16) && wmo_rec_time[0] >= warp_time &&
        wmo_rec_time[0] <= (DWORD)g_ticks);
  /* Without a held move the queued one carries the same clock. */
  g_ticks += 25;
  warp_time = (DWORD)g_ticks;
  wmo_recorded = 0;
  CHECK(SetCursorPos(60, 70));
  wmo_recording = 1;
  wmo_pump();
  wmo_recording = 0;
  CHECK(wmo_recorded == 1 && (DWORD)wmo_rec_lp[0] == (60u | 70u << 16) && wmo_rec_time[0] >= warp_time);
  puts("PASS fx-wormsmouse round 3 USER desktop path: the warp's receiver resolved first (a point outside this "
       "process's windows leaves its held move as sent), a merged move takes the warp's time");

  CHECK(DestroyWindow(h));
  discard();
  CHECK(UnregisterClassA(c.lpszClassName, 0));
  u32_capture = saved_capture;
  u32_input_exclusive = saved_exclusive;
  display_override[0] = saved_override[0];
  display_override[1] = saved_override[1];
  display_override[2] = saved_override[2];
}
