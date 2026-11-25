/* fx-wormsmouse round 3 (review finding 2): SetCursorPos on the desktop's
 * path to a point where another process's window covers this process's
 * window. The receiver is resolved before any merge (Wine 10.0
 * server/queue.c queue_hardware_message: find_hardware_message_window, then
 * merge_message in that thread's input queue): the other process's thread
 * receives the warp's move, so the move the desktop sent this process before
 * the warp is delivered as sent and nothing is queued here. When the desktop
 * names this process's window on top, the held move is merged. Uses the
 * fx-xprocwin fixture's windows of a second process (xp_foreign). */
static void test_wormsmouse_foreign(void) {
  UINT saved_override[3] = {display_override[0], display_override[1], display_override[2]};
  display_override[0] = 640;
  display_override[1] = 480;
  display_override[2] = 8;
  discard();
  WNDCLASSA c = {0};
  c.lpfnWndProc = wmo_worms2_proc;
  c.lpszClassName = "fx-wormsmouse foreign";
  CHECK(RegisterClassA(&c));
  HWND under = CreateWindowExA(0, c.lpszClassName, "Under", WS_POPUP | WS_VISIBLE, 0, 0, 300, 200, 0, 0, 0, 0);
  HWND front = CreateWindowExA(0, c.lpszClassName, "Front", WS_POPUP | WS_VISIBLE, 400, 300, 100, 100, 0, 0, 0, 0);
  CHECK(under && front);
  ValidateRect(under, 0);
  ValidateRect(front, 0);
  UINT gain[2] = {1, 1};
  event(u32_window(front), DESK_V3_ACTIVATE, gain, 2);
  u32_pump();
  CHECK(u32_foreground == front && !u32_capture && !u32_display_leased());
  wmo_pump();
  HWND other = xp_foreign(0, WS_POPUP | WS_VISIBLE, 0, 0, (RECT){100, 100, 250, 180}, (RECT){100, 100, 250, 180}, 50,
                          0, 0, "Other process");
  g_ticks += 300;
  wmo_window = u32_window(under);
  window_at_fixture = U32_PTR(other);
  UINT asked = window_at_requests, answered = warp_answers;
  uint64_t held = g_ticks;
  g_ticks += 10;
  CHECK(wmo_desktop_warp(150, 150, 30, 40, held));
  if (wmo_recorded != 1 || (DWORD)wmo_rec_lp[0] != (30u | 40u << 16))
    printf("fx-wormsmouse round 3: warp over another process's window: %u moves, first lParam %08lx\n", wmo_recorded,
           (unsigned long)(DWORD)wmo_rec_lp[0]);
  CHECK(window_at_requests == asked && warp_answers == answered + 1); /* round 6: the WARP's own answer */
  CHECK(wmo_recorded == 1 && (DWORD)wmo_rec_lp[0] == (30u | 40u << 16) && wmo_rec_time[0] == (DWORD)held);
  POINT p;
  CHECK(GetCursorPos(&p) && p.x == 150 && p.y == 150);
  /* The desktop names this process's window on top there: merged. */
  g_ticks += 300;
  window_at_fixture = U32_PTR(under);
  held = g_ticks;
  g_ticks += 10;
  CHECK(wmo_desktop_warp(160, 120, 30, 40, held));
  CHECK(wmo_recorded == 1 && (DWORD)wmo_rec_lp[0] == (160u | 120u << 16) && wmo_rec_time[0] == (DWORD)g_ticks);
  window_at_fixture = 0;
  xp_free(other);
  wmo_window = 0;
  CHECK(DestroyWindow(front) && DestroyWindow(under));
  discard();
  CHECK(UnregisterClassA(c.lpszClassName, 0));
  display_override[0] = saved_override[0];
  display_override[1] = saved_override[1];
  display_override[2] = saved_override[2];
  puts("PASS fx-wormsmouse round 3 USER: a warp over another process's window leaves this process's held move as "
       "sent; over this process's window it is merged");
}

/* fx-wormsmouse round 4 (closure review, build/codex/review-wormsmouse-2.md). */

/* Finding 2: DESK_V3_WINDOW_AT answers belong to the request that asked
 * (the desktop answers with the request's token). Two foreign top-level
 * windows, F1 and F2, side by side; the desktop names the one at the point. */
static HWND wmo_f1, wmo_f2;
static uint32_t wmo_at_point(int32_t x, int32_t y) {
  (void)y;
  return U32_PTR(x < 2150 ? wmo_f1 : wmo_f2);
}
static UINT wmo_peer_runs;
static HWND wmo_peer_answer;
/* The process's second thread, while the first waits for the desktop with
 * USER released (desktop.c u32_wire_token pauses with u32_suspend). */
static void wmo_peer_query(void) {
  if (wmo_peer_runs++)
    return;
  unsigned before = ui_kernel_current();
  ui_kernel_switch(1);
  wmo_peer_answer = WindowFromPoint((POINT){2250, 2050});
  ui_kernel_switch(before);
}
/* The held answers reach the channel with the next WINDOW_AT request:
 * before its own answer (0) or after its RESULT (1). */
static BOOL wmo_release_after;
static void wmo_release_hook(const struct ciuki_message *sent, BOOL after_result) {
  if (sent->data[0] == DESK_V3_VERSION && sent->data[1] == DESK_V3_WINDOW_AT && window_at_held &&
      after_result == wmo_release_after)
    window_at_release();
}
static void test_wormsmouse_window_at(void) {
  discard();
  RECT r1 = {2000, 2000, 2100, 2100}, r2 = {2200, 2000, 2300, 2100};
  wmo_f1 = xp_foreign(0, WS_POPUP | WS_VISIBLE, 0, 0, r1, r1, 60, 0, 0, "F1");
  wmo_f2 = xp_foreign(0, WS_POPUP | WS_VISIBLE, 0, 0, r2, r2, 61, 0, 0, "F2");
  POINT p1 = {2050, 2050}, p2 = {2250, 2050};
  window_at_by_point = wmo_at_point;
  g_ticks += 300;
  CHECK(WindowFromPoint(p1) == wmo_f1 && WindowFromPoint(p2) == wmo_f2);
  /* Thread 0 asks for P1; the desktop has not answered when thread 1 asks
   * for P2, and thread 1's wait reads both answers. */
  g_ticks += 300;
  UINT asked = window_at_requests;
  window_at_hold = 1;
  wmo_release_after = 0;
  wmo_peer_runs = 0;
  wmo_peer_answer = 0;
  desk_reply_hook = wmo_release_hook;
  ui_kernel_schedule(wmo_peer_query);
  HWND first = WindowFromPoint(p1);
  ui_kernel_schedule(0);
  desk_reply_hook = 0;
  if (first != wmo_f1 || wmo_peer_answer != wmo_f2)
    printf("fx-wormsmouse round 4: concurrent WindowFromPoint: thread 0 at P1 got %s, thread 1 at P2 got %s\n",
           first == wmo_f1 ? "F1" : first == wmo_f2 ? "F2" : "?",
           wmo_peer_answer == wmo_f1 ? "F1" : wmo_peer_answer == wmo_f2 ? "F2" : "?");
  CHECK(wmo_peer_runs >= 1 && window_at_requests == asked + 2 && !window_at_held);
  CHECK(first == wmo_f1 && wmo_peer_answer == wmo_f2);
  /* A query that gave up after two seconds; its answer arrives right after
   * the next query's RESULT, in the same read of the channel. */
  g_ticks += 300;
  window_at_hold = 1;
  DWORD start = (DWORD)g_ticks;
  HWND timed = WindowFromPoint(p1);
  CHECK(window_at_held == 2 && (DWORD)g_ticks - start >= 2000 && timed != wmo_f1 && timed != wmo_f2);
  wmo_release_after = 1;
  desk_reply_hook = wmo_release_hook;
  HWND second = WindowFromPoint(p2);
  desk_reply_hook = 0;
  if (second != wmo_f2)
    printf("fx-wormsmouse round 4: a late answer to P1 taken for P2 (%s)\n", second == wmo_f1 ? "F1" : "?");
  CHECK(!window_at_held && second == wmo_f2);
  window_at_by_point = 0;
  xp_free(wmo_f2);
  xp_free(wmo_f1);
  discard();
  puts("PASS fx-wormsmouse round 4 USER: DESK_V3_WINDOW_AT answers matched by request token (two threads asking at "
       "once, a late answer to a query that gave up)");
}

/* Finding 3: the window found before the desktop's wait is destroyed during
 * it and its table slot reused by another window of the process. Round 5:
 * the only wait is the WARP's own; the desktop's answer is an HWND, looked
 * up when the warp's RESULT is read. */
static HWND wmo_r, wmo_r2;
static struct u32_window *wmo_r_slot;
static BOOL wmo_window_at_seen;
static UINT wmo_reuse_runs;
static const char *wmo_reuse_class;
static void wmo_window_at_seen_hook(const struct ciuki_message *sent, BOOL after_result) {
  if (!after_result && sent->data[0] == DESK_V3_VERSION && sent->data[1] == DESK_V3_WARP)
    wmo_window_at_seen = 1;
}
static void wmo_reuse(void) {
  if (!wmo_window_at_seen || wmo_reuse_runs++)
    return;
  desk_stall_release(); /* round 5: the desktop answers in order, the warp first */
  unsigned before = ui_kernel_current();
  ui_kernel_switch(1);
  CHECK(DestroyWindow(wmo_r));
  HWND extra[16];
  UINT n = 0;
  for (;;) {
    HWND h = CreateWindowExA(0, wmo_reuse_class, "Reuse", WS_POPUP | WS_VISIBLE, 0, 250, 200, 100, 0, 0, 0, 0);
    CHECK(h);
    if (u32_window(h) == wmo_r_slot) {
      wmo_r2 = h;
      break;
    }
    CHECK(n < 16);
    extra[n++] = h;
  }
  for (UINT k = 0; k < n; k++)
    CHECK(DestroyWindow(extra[k]));
  ui_kernel_switch(before);
}

/* Finding 4: during the dispatch of a move sent before a SetCursorPos, an
 * application callback (WM_NCHITTEST) reads GetCursorPos and moves the
 * cursor itself. */
static BOOL wmo_hit_armed;
static POINT wmo_hit_cursor;
static void wmo_hit(HWND h) {
  (void)h;
  if (!wmo_hit_armed)
    return;
  wmo_hit_armed = 0;
  CHECK(GetCursorPos(&wmo_hit_cursor));
  CHECK(SetCursorPos(155, 155));
}
static struct u32_window *wmo_button_window;
static void wmo_button(struct u32_window *w, BOOL down) {
  uint64_t ns = (uint64_t)g_ticks * 1000000u;
  UINT data[10] = {0, 0, 0, CIUKI_INPUT_BUTTON, (UINT)ns, (UINT)(ns >> 32), 1, down ? 1u : 0u, 0, 0};
  event(w, DESK_BUTTON, data, 10);
}
/* The desktop sends the button down after the move, before the warp. */
static void wmo_button_hook(const struct ciuki_message *sent, BOOL after_result) {
  if (!after_result && wmo_button_window && sent->data[0] == DESK_V3_VERSION && sent->data[1] == DESK_V3_WARP) {
    wmo_button(wmo_button_window, 1);
    wmo_button_window = 0;
  }
}
/* Round 4, also: the desktop sends a move after the warp, read while the
 * warp's receiver is being resolved (the DESK_V3_WINDOW_AT wait). Round 5:
 * right after the WARP's RESULT, read by the same pump before SetCursorPos
 * regains control (round 1-4 took such a move for one sent before the
 * warp). */
static BOOL wmo_after_pending;
static void wmo_after_hook(const struct ciuki_message *sent, BOOL after_result) {
  if (after_result && wmo_after_pending && sent->data[0] == DESK_V3_VERSION && sent->data[1] == DESK_V3_WARP) {
    wmo_after_pending = 0;
    wmo_desktop_motion(60, 70);
  }
}

static void test_wormsmouse_round4(void) {
  UINT saved_override[3] = {display_override[0], display_override[1], display_override[2]};
  display_override[0] = 640;
  display_override[1] = 480;
  display_override[2] = 8;
  discard();
  WNDCLASSA c = {0};
  c.lpfnWndProc = wmo_worms2_proc;
  c.lpszClassName = "fx-wormsmouse round 4";
  CHECK(RegisterClassA(&c));
  wmo_reuse_class = c.lpszClassName;
  HWND under = CreateWindowExA(0, c.lpszClassName, "Under", WS_POPUP | WS_VISIBLE, 0, 0, 300, 200, 0, 0, 0, 0);
  HWND front = CreateWindowExA(0, c.lpszClassName, "Front", WS_POPUP | WS_VISIBLE, 400, 300, 100, 100, 0, 0, 0, 0);
  CHECK(under && front);
  ValidateRect(under, 0);
  ValidateRect(front, 0);
  UINT gain[2] = {1, 1};
  event(u32_window(front), DESK_V3_ACTIVATE, gain, 2);
  u32_pump();
  CHECK(u32_foreground == front && !u32_capture && !u32_display_leased());
  wmo_pump();
  RECT tr = {420, 320, 480, 380}, orr = {100, 100, 250, 180};
  HWND top = xp_foreign(0, WS_POPUP | WS_VISIBLE, WS_EX_TOPMOST, 0, tr, tr, 70, 0, 0, "Topmost");
  HWND other = xp_foreign(0, WS_POPUP | WS_VISIBLE, 0, 0, orr, orr, 50, 0, 0, "Other process");
  POINT p;

  /* 1. Finding 1: another process's topmost window over this process's
   * foreground window. The desktop names it: it receives the warp's move
   * (Wine find_hardware_message_window over every process's windows), so
   * the move the desktop sent this process before the warp stays as sent.
   * Before: the foreground window was taken without asking and the held
   * move was rewritten to the warp's point. */
  g_ticks += 300;
  wmo_window = u32_window(front);
  window_at_fixture = U32_PTR(top);
  UINT asked = window_at_requests, answered = warp_answers;
  uint64_t held = g_ticks;
  g_ticks += 10;
  CHECK(wmo_desktop_warp(450, 350, 30, 40, held));
  if (warp_answers != answered + 1 || wmo_recorded != 1 || (DWORD)wmo_rec_lp[0] != (30u | 40u << 16))
    printf("fx-wormsmouse round 4: foreign topmost over the foreground window: %u desktop answers, %u moves, "
           "first lParam %08lx\n",
           warp_answers - answered, wmo_recorded, (unsigned long)(DWORD)wmo_rec_lp[0]);
  CHECK(window_at_requests == asked && warp_answers == answered + 1); /* round 6: the WARP's own answer */
  CHECK(wmo_recorded == 1 && (DWORD)wmo_rec_lp[0] == (30u | 40u << 16) && wmo_rec_time[0] == (DWORD)held);
  CHECK(GetCursorPos(&p) && p.x == 450 && p.y == 350);
  /* The same while this process holds a full-screen lease (no kernel route:
   * the desktop's path). */
  wmo_window->lease.active = 1;
  u32_display_cache();
  CHECK(u32_display_leased());
  g_ticks += 300;
  asked = window_at_requests;
  answered = warp_answers;
  held = g_ticks;
  g_ticks += 10;
  CHECK(wmo_desktop_warp(450, 350, 30, 40, held));
  CHECK(window_at_requests == asked && warp_answers == answered + 1 && wmo_recorded == 1 &&
        (DWORD)wmo_rec_lp[0] == (30u | 40u << 16));
  wmo_window->lease.active = 0;
  u32_display_cache();
  CHECK(!u32_display_leased());
  /* The desktop names this process's window there: merged, as before. */
  g_ticks += 300;
  window_at_fixture = U32_PTR(front);
  held = g_ticks;
  g_ticks += 10;
  CHECK(wmo_desktop_warp(450, 350, 30, 40, held));
  CHECK(wmo_recorded == 1 && (DWORD)wmo_rec_lp[0] == (50u | 50u << 16));
  /* The desktop's answer 0: the shell, the taskbar or a window without a
   * Win32 identity is on top (protocol.h DESK_V3_WINDOW_AT): no window of
   * this process receives the warp. Before: the local window was taken. */
  g_ticks += 300;
  wmo_window = u32_window(under);
  window_at_fixture = 0;
  window_at_zero = 1;
  asked = window_at_requests;
  answered = warp_answers;
  held = g_ticks;
  g_ticks += 10;
  CHECK(wmo_desktop_warp(150, 150, 30, 40, held));
  window_at_zero = 0;
  if (wmo_recorded != 1 || (DWORD)wmo_rec_lp[0] != (30u | 40u << 16))
    printf("fx-wormsmouse round 4: desktop answer 0: %u moves, first lParam %08lx\n", wmo_recorded,
           (unsigned long)(DWORD)wmo_rec_lp[0]);
  CHECK(window_at_requests == asked && warp_answers == answered + 1 && wmo_recorded == 1 &&
        (DWORD)wmo_rec_lp[0] == (30u | 40u << 16));
  CHECK(GetCursorPos(&p) && p.x == 150 && p.y == 150);
  puts("PASS fx-wormsmouse round 4 USER: the desktop decides the warp's receiver over the foreground window and "
       "under a lease; its answer 0 means no receiver here");

  /* 2. Finding 3: R, a window of the process's second thread, is on top
   * locally where another process's window lies too; the desktop does not
   * answer within its two seconds, and meanwhile R is destroyed and its
   * table slot taken by R2. Before: the pointer kept across the wait named
   * R2, whose thread got the warp's move. Round 5: the desktop names R just
   * before the warp and answers the warp late; meanwhile R is destroyed and
   * its slot taken by R2. The answer is looked up by handle at the RESULT:
   * R is gone, no receiver (R2 is not R). */
  RECT fr = {0, 250, 200, 350};
  HWND f3 = xp_foreign(0, WS_POPUP | WS_VISIBLE, 0, 0, fr, fr, 51, 0, 0, "Third");
  ui_kernel_switch(1);
  wmo_r = CreateWindowExA(0, c.lpszClassName, "R", WS_POPUP | WS_VISIBLE, 0, 250, 200, 100, 0, 0, 0, 0);
  ui_kernel_switch(0);
  CHECK(wmo_r);
  wmo_r_slot = u32_window(wmo_r);
  wmo_r2 = 0;
  wmo_reuse_runs = 0;
  wmo_window_at_seen = 0;
  g_ticks += 300;
  window_at_fixture = U32_PTR(wmo_r);
  desk_stall_op = DESK_V3_WARP;
  desk_reply_hook = wmo_window_at_seen_hook;
  ui_kernel_schedule(wmo_reuse);
  CHECK(SetCursorPos(100, 300));
  ui_kernel_schedule(0);
  desk_reply_hook = 0;
  window_at_fixture = 0;
  CHECK(wmo_reuse_runs >= 1 && wmo_r2 && u32_window(wmo_r2) == wmo_r_slot && !u32_window(wmo_r) &&
        !desk_stalled && !desk_stalling);
  CHECK(GetCursorPos(&p) && p.x == 100 && p.y == 300);
  struct u32_thread *t1 = u32_existing_thread(GetWindowThreadProcessId(wmo_r2, 0));
  UINT queued = 0;
  for (struct u32_pending_event *e = t1 ? t1->events : 0; e; e = e->next)
    if (e->packet.opcode == DESK_MOTION && e->packet.window_id == wmo_r_slot->wire &&
        e->packet.generation == wmo_r_slot->generation)
      queued++;
  if (queued)
    printf("fx-wormsmouse round 4: the warp's move went to the window that took the slot (%u queued)\n", queued);
  CHECK(t1 && !queued);
  ui_kernel_switch(1);
  CHECK(DestroyWindow(wmo_r2));
  discard();
  ui_kernel_switch(0);
  xp_free(f3);
  puts("PASS fx-wormsmouse round 4 USER: the window found before the desktop's wait is resolved again by handle and "
       "generation (destroyed, its slot reused: no receiver)");

  /* 3. Finding 4: the move held before the warp is delivered as sent while
   * another process's window receives the warp; inside its dispatch USER's
   * hit test sends WM_NCHITTEST, where the program reads GetCursorPos and
   * calls SetCursorPos. GetCursorPos there is the current cursor (the
   * warp's point), the nested SetCursorPos stays, and the message keeps its
   * own position: MSG.pt / GetMessagePos of the move, and the position of
   * the button pressed after it (Wine stamps a hardware message with the
   * cursor at queue time). Before: GetCursorPos gave the held move's point,
   * the restore undid the nested call, the button came at the cursor. */
  g_ticks += 300;
  window_at_fixture = U32_PTR(other);
  wmo_window = u32_window(under);
  wmo_button_window = wmo_window;
  wmo_extra_hook = wmo_button_hook;
  wmo_nchittest = wmo_hit;
  wmo_hit_armed = 1;
  wmo_hit_cursor = (POINT){-1, -1};
  wmo_rec_buttons = 0;
  held = g_ticks;
  g_ticks += 10;
  CHECK(wmo_desktop_warp(150, 150, 30, 40, held));
  wmo_extra_hook = 0;
  wmo_nchittest = 0;
  CHECK(GetCursorPos(&p));
  if (wmo_hit_cursor.x != 150 || wmo_hit_cursor.y != 150 || p.x != 155 || p.y != 155 || wmo_rec_buttons != 1 ||
      (DWORD)wmo_rec_button_lp != (30u | 40u << 16))
    printf("fx-wormsmouse round 4: callback GetCursorPos %ld,%ld, after %ld,%ld; %u button(s) at lParam %08lx\n",
           (long)wmo_hit_cursor.x, (long)wmo_hit_cursor.y, (long)p.x, (long)p.y, wmo_rec_buttons,
           (unsigned long)(DWORD)wmo_rec_button_lp);
  CHECK(!wmo_hit_armed && wmo_hit_cursor.x == 150 && wmo_hit_cursor.y == 150);
  CHECK(p.x == 155 && p.y == 155);
  CHECK(wmo_recorded == 1 && (DWORD)wmo_rec_lp[0] == (30u | 40u << 16) && wmo_rec_pos[0] == (30u | 40u << 16));
  CHECK(wmo_rec_buttons == 1 && (DWORD)wmo_rec_button_lp == (30u | 40u << 16) &&
        wmo_rec_button_pos == (30u | 40u << 16));
  wmo_button(wmo_window, 0);
  wmo_pump();
  puts("PASS fx-wormsmouse round 4 USER: a move from before the warp keeps its message position apart from the "
       "cursor (callbacks read the current cursor, a nested SetCursorPos stays, a held button keeps its point)");

  /* 4. Also round 4: a move the desktop sent after the warp arrives while
   * the warp's receiver is resolved (the DESK_V3_WINDOW_AT wait). It is
   * newer than the warp: the warp's move goes before it, as Wine queues the
   * set_cursor_pos message at once. Before: the newest pending move, this
   * one, took the warp's point and the hand's motion after the warp was
   * lost. */
  g_ticks += 300;
  window_at_fixture = U32_PTR(under);
  wmo_after_pending = 1;
  wmo_extra_hook = wmo_after_hook;
  held = g_ticks;
  g_ticks += 10;
  CHECK(wmo_desktop_warp(150, 150, 30, 40, held));
  wmo_extra_hook = 0;
  if (wmo_recorded != 1 || (DWORD)wmo_rec_lp[0] != (60u | 70u << 16))
    printf("fx-wormsmouse round 4: a move after the warp: %u moves, last lParam %08lx\n", wmo_recorded,
           (unsigned long)(DWORD)wmo_rec_lp[wmo_recorded ? (wmo_recorded - 1) % 8 : 0]);
  CHECK(!wmo_after_pending && wmo_recorded == 1 && (DWORD)wmo_rec_lp[0] == (60u | 70u << 16));
  CHECK(GetCursorPos(&p) && p.x == 60 && p.y == 70);
  puts("PASS fx-wormsmouse round 4 USER: a move the desktop sent after the warp, read while the receiver was "
       "resolved, stays after the warp's move (round 5: read with the warp's RESULT)");

  window_at_fixture = 0;
  xp_free(other);
  xp_free(top);
  wmo_window = 0;
  CHECK(DestroyWindow(front) && DestroyWindow(under));
  discard();
  CHECK(UnregisterClassA(c.lpszClassName, 0));
  display_override[0] = saved_override[0];
  display_override[1] = saved_override[1];
  display_override[2] = saved_override[2];
}

/* fx-wormsmouse round 5 (second closure review, build/codex/review-wormsmouse-3.md). */

/* Finding P1: a thread terminated while it waits for the desktop in
 * WindowFromPoint (DESK_V3_WINDOW_AT) or SetCursorPos (DESK_V3_WARP).
 * Modelled thread 4 runs on its own stack (a ucontext, as fx-exitq3b's
 * test_victim_send_frame), parks inside the wait and is never resumed; the
 * stack is made PROT_NONE (the kernel reclaimed it), w32_user_thread_cleanup
 * runs, then the desktop's late answer and RESULT arrive. Before: the
 * records lay on the victim's stack, linked in process-wide lists: the
 * cleanup and the late answer walked the reclaimed stack (SIGSEGV). */
static ucontext_t wmo_main_ctx, wmo_victim_ctx;
static BOOL wmo_victim_armed, wmo_victim_parked;
static UINT wmo_victim_op;
static POINT wmo_victim_point;
static void wmo_victim_park(void) {
  if (!wmo_victim_armed)
    return;
  wmo_victim_armed = 0;
  wmo_victim_parked = 1;
  CHECK(!swapcontext(&wmo_victim_ctx, &wmo_main_ctx));
  CHECK(0); /* never resumed: terminated inside the wait */
}
static void wmo_victim_hook(const struct ciuki_message *sent, BOOL after_result) {
  if (after_result && sent->data[0] == DESK_V3_VERSION && sent->data[1] == wmo_victim_op)
    wmo_victim_armed = 1;
}
static void wmo_victim_run(void) {
  ui_kernel_switch(4);
  if (wmo_victim_op == DESK_V3_WARP)
    SetCursorPos(wmo_victim_point.x, wmo_victim_point.y);
  else
    WindowFromPoint(wmo_victim_point);
  CHECK(0); /* never returns: terminated inside the wait */
}
static void wmo_victim(UINT op, POINT p) {
  ui_kernel_switch(4);
  DWORD victim = u32_tid();
  ui_kernel_switch(0);
  void *stack = mmap(0, PARK_STACK, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT, -1, 0);
  CHECK(stack != MAP_FAILED);
  CHECK(!getcontext(&wmo_victim_ctx));
  wmo_victim_ctx.uc_stack.ss_sp = stack;
  wmo_victim_ctx.uc_stack.ss_size = PARK_STACK;
  wmo_victim_ctx.uc_link = 0;
  makecontext(&wmo_victim_ctx, wmo_victim_run, 0);
  wmo_victim_op = op;
  wmo_victim_point = p;
  wmo_victim_armed = wmo_victim_parked = 0;
  desk_stall_op = op;
  desk_reply_hook = wmo_victim_hook;
  ui_kernel_schedule(wmo_victim_park);
  CHECK(!swapcontext(&wmo_main_ctx, &wmo_victim_ctx));
  ui_kernel_schedule(0);
  desk_reply_hook = 0;
  ui_kernel_switch(0);
  CHECK(wmo_victim_parked && desk_stalled);
  CHECK(!mprotect(stack, PARK_STACK, PROT_NONE)); /* the kernel reclaimed it */
  printf("TRACE fx-wormsmouse round 5: thread %lu terminated in its %s wait, stack reclaimed; cleanup\n",
         (unsigned long)victim, op == DESK_V3_WARP ? "DESK_V3_WARP" : "DESK_V3_WINDOW_AT");
  fflush(stdout);
  w32_user_thread_cleanup(victim);
  desk_stall_release(); /* the desktop's late answer and RESULT */
  u32_pump();
  CHECK(!munmap(stack, PARK_STACK));
}

/* Finding 2: thread 1 receives the warp's move. The desktop answers thread
 * 0's warp late; meanwhile thread 1 reads that answer, then a move Q the
 * desktop sent after the warp, and dispatches both (wmo_b_moves), or calls
 * SetCursorPos itself (wmo_b_warp). */
static HWND wmo_b1;
static UINT wmo_b_runs;
static POINT wmo_q; /* B1's surface coordinates */
static void wmo_b_moves(void) {
  if (wmo_b_runs++)
    return;
  unsigned before = ui_kernel_current();
  desk_stall_release();
  wmo_window = u32_window(wmo_b1);
  wmo_desktop_motion(wmo_q.x, wmo_q.y);
  ui_kernel_switch(1);
  wmo_recording = 1;
  wmo_pump();
  wmo_recording = 0;
  ui_kernel_switch(before);
}
static void wmo_b_warp(void) {
  if (wmo_b_runs++)
    return;
  unsigned before = ui_kernel_current();
  desk_stall_release();
  ui_kernel_switch(1);
  CHECK(SetCursorPos(120, 320));
  ui_kernel_switch(before);
}
/* Finding 3: thread 1's window, on top locally, is destroyed while thread 0
 * waits for the desktop in WindowFromPoint. */
static HWND wmo_l1;
static UINT wmo_l1_runs;
static void wmo_l1_destroy(void) {
  if (wmo_l1_runs++)
    return;
  desk_stall_release(); /* the desktop answers in order: the query first */
  unsigned before = ui_kernel_current();
  ui_kernel_switch(1);
  CHECK(DestroyWindow(wmo_l1));
  ui_kernel_switch(before);
}
static DWORD wmo_lp(int x, int y) { return (DWORD)(uint16_t)x | (DWORD)(uint16_t)y << 16; }
static void wmo_b_pump(void) {
  ui_kernel_switch(1);
  wmo_recording = 1;
  wmo_pump();
  wmo_recording = 0;
  ui_kernel_switch(0);
}

static void test_wormsmouse_round5(void) {
  UINT saved_override[3] = {display_override[0], display_override[1], display_override[2]};
  display_override[0] = 640;
  display_override[1] = 480;
  display_override[2] = 8;
  discard();
  WNDCLASSA c = {0};
  c.lpfnWndProc = wmo_worms2_proc;
  c.lpszClassName = "fx-wormsmouse round 5";
  CHECK(RegisterClassA(&c));
  HWND under = CreateWindowExA(0, c.lpszClassName, "Under", WS_POPUP | WS_VISIBLE, 0, 0, 300, 200, 0, 0, 0, 0);
  HWND front = CreateWindowExA(0, c.lpszClassName, "Front", WS_POPUP | WS_VISIBLE, 400, 300, 100, 100, 0, 0, 0, 0);
  CHECK(under && front);
  ValidateRect(under, 0);
  ValidateRect(front, 0);
  UINT gain[2] = {1, 1};
  event(u32_window(front), DESK_V3_ACTIVATE, gain, 2);
  u32_pump();
  CHECK(u32_foreground == front && !u32_capture && !u32_display_leased());
  wmo_pump();
  RECT tr = {420, 320, 480, 380}, orr = {100, 100, 250, 180};
  HWND top = xp_foreign(0, WS_POPUP | WS_VISIBLE, WS_EX_TOPMOST, 0, tr, tr, 70, 0, 0, "Topmost");
  HWND other = xp_foreign(0, WS_POPUP | WS_VISIBLE, 0, 0, orr, orr, 50, 0, 0, "Other process");
  POINT p;
  UINT asked;
  uint64_t held;

  /* 1. Finding 2: the receiving thread dispatches a move Q the desktop sent
   * after the warp before SetCursorPos regains control. The warp's move P is
   * queued before Q, where the RESULT is read (Wine set_cursor_pos queues
   * it inside the request): Q is the last move, the cursor Q. Before: the
   * caller queued P after resuming, after Q had been dispatched, and P moved
   * the cursor back. */
  ui_kernel_switch(1);
  wmo_b1 = CreateWindowExA(0, c.lpszClassName, "B1", WS_POPUP | WS_VISIBLE, 0, 220, 300, 200, 0, 0, 0, 0);
  CHECK(wmo_b1);
  ValidateRect(wmo_b1, 0);
  wmo_pump();
  ui_kernel_switch(0);
  g_ticks += 300;
  wmo_q = (POINT){130, 90}; /* screen 130,310 */
  wmo_b_runs = 0;
  wmo_recorded = 0;
  desk_stall_op = DESK_V3_WARP;
  ui_kernel_schedule(wmo_b_moves);
  CHECK(SetCursorPos(100, 300));
  ui_kernel_schedule(0);
  wmo_b_pump();
  wmo_window = 0;
  CHECK(GetCursorPos(&p));
  DWORD last = wmo_recorded ? (DWORD)wmo_rec_lp[(wmo_recorded - 1) % 8] : 0;
  if (p.x != 130 || p.y != 310 || last != wmo_lp(130, 90))
    printf("fx-wormsmouse round 5: move after the warp dispatched during its wait: cursor %ld,%ld, %u moves, last "
           "lParam %08lx\n",
           (long)p.x, (long)p.y, wmo_recorded, (unsigned long)last);
  CHECK(wmo_b_runs == 1 && !desk_stalled);
  CHECK(p.x == 130 && p.y == 310 && wmo_recorded >= 1 && last == wmo_lp(130, 90));
  /* Two SetCursorPos calls overlap: thread 1's (120,320) is applied by the
   * desktop after thread 0's (100,300). Both take effect in that order: one
   * move, at 120,320, and the cursor there. Before: thread 0 applied its
   * older warp after thread 1's and the cursor went back to 100,300. */
  g_ticks += 300;
  wmo_b_runs = 0;
  wmo_recorded = 0;
  desk_stall_op = DESK_V3_WARP;
  ui_kernel_schedule(wmo_b_warp);
  CHECK(SetCursorPos(100, 300));
  ui_kernel_schedule(0);
  wmo_b_pump();
  CHECK(GetCursorPos(&p));
  last = wmo_recorded ? (DWORD)wmo_rec_lp[(wmo_recorded - 1) % 8] : 0;
  if (p.x != 120 || p.y != 320 || last != wmo_lp(120, 100))
    printf("fx-wormsmouse round 5: overlapping SetCursorPos: cursor %ld,%ld, %u moves, last lParam %08lx\n",
           (long)p.x, (long)p.y, wmo_recorded, (unsigned long)last);
  CHECK(wmo_b_runs == 1 && !desk_stalled);
  CHECK(p.x == 120 && p.y == 320 && wmo_recorded >= 1 && last == wmo_lp(120, 100));
  puts("PASS fx-wormsmouse round 5 USER: a SetCursorPos takes effect where its RESULT is read (a move sent after it "
       "and dispatched by the receiving thread meanwhile stays the last; overlapping calls apply in the desktop's "
       "order)");

  /* 2. Partial receiver item: the desktop names the receiver of every warp.
   * (a) A foreign window shown at P within 250 ms of a query that found
   * nothing there receives the warp's move: the held move stays as sent.
   * Before: the negative answer kept 250 ms (foreign_covers) skipped the
   * desktop and this process's window took the warp. (b) A native window
   * (no Win32 identity, not in the window server's tree) covers P: the
   * desktop answers 0, nothing here takes the warp. Before: nothing in the
   * tree covered P, so this process's window took it. */
  g_ticks += 300;
  CHECK(WindowFromPoint((POINT){200, 60}) == under); /* nothing of another process there */
  RECT lr = {180, 40, 260, 90};
  HWND late = xp_foreign(0, WS_POPUP | WS_VISIBLE, 0, 0, lr, lr, 52, 0, 0, "Late");
  window_at_fixture = U32_PTR(late);
  wmo_window = u32_window(under);
  UINT answered = warp_answers;
  held = g_ticks;
  g_ticks += 10;
  CHECK(wmo_desktop_warp(200, 60, 30, 40, held));
  window_at_fixture = 0;
  if (warp_answers != answered + 1 || wmo_recorded != 1 || (DWORD)wmo_rec_lp[0] != wmo_lp(30, 40))
    printf("fx-wormsmouse round 5: a window shown at the point 10 ms after a query: %u desktop answers, %u moves, "
           "first lParam %08lx\n",
           warp_answers - answered, wmo_recorded, (unsigned long)(DWORD)wmo_rec_lp[0]);
  CHECK(warp_answers == answered + 1 && wmo_recorded == 1 && (DWORD)wmo_rec_lp[0] == wmo_lp(30, 40));
  CHECK(GetCursorPos(&p) && p.x == 200 && p.y == 60);
  xp_free(late);
  g_ticks += 300;
  window_at_zero = 1;
  answered = warp_answers;
  held = g_ticks;
  g_ticks += 10;
  CHECK(wmo_desktop_warp(50, 150, 30, 40, held));
  window_at_zero = 0;
  if (warp_answers != answered + 1 || wmo_recorded != 1 || (DWORD)wmo_rec_lp[0] != wmo_lp(30, 40))
    printf("fx-wormsmouse round 5: a native window over this process's window: %u desktop answers, %u moves, first "
           "lParam %08lx\n",
           warp_answers - answered, wmo_recorded, (unsigned long)(DWORD)wmo_rec_lp[0]);
  CHECK(warp_answers == answered + 1 && wmo_recorded == 1 && (DWORD)wmo_rec_lp[0] == wmo_lp(30, 40));
  CHECK(GetCursorPos(&p) && p.x == 50 && p.y == 150);
  wmo_window = 0;
  puts("PASS fx-wormsmouse round 5 USER: the desktop names every warp's receiver (a window shown within 250 ms of a "
       "query, a native window answered 0)");

  /* 3. Finding 3: WindowFromPoint uses the desktop's answer and nothing it
   * found before the wait. (a) Answer 0 (a native window, the shell) over
   * this process's window under another process's window: no window.
   * Before: this process's window. (b) Thread 1's L1 is on top here, the
   * desktop names Under, and L1 is destroyed during the wait: Under. Before:
   * the destroyed L1. (c) Another process's topmost window over the
   * foreground window: that window. Before: the foreground window, without
   * asking. Another process's window that is not topmost, behind the
   * foreground window, is not asked about (Delphi idle cost, fx-xprocwin). */
  g_ticks += 300;
  window_at_zero = 1;
  HWND at = WindowFromPoint((POINT){200, 150});
  window_at_zero = 0;
  if (at)
    printf("fx-wormsmouse round 5: WindowFromPoint with the desktop's answer 0: %s\n",
           at == under ? "Under (this process's window behind)" : "?");
  CHECK(!at);
  ui_kernel_switch(1);
  wmo_l1 = CreateWindowExA(0, c.lpszClassName, "L1", WS_POPUP | WS_VISIBLE, 150, 120, 140, 70, 0, 0, 0, 0);
  CHECK(wmo_l1);
  ValidateRect(wmo_l1, 0);
  wmo_pump();
  ui_kernel_switch(0);
  g_ticks += 300;
  CHECK(WindowFromPoint((POINT){270, 185}) == wmo_l1); /* L1 is above Under here */
  g_ticks += 300;
  window_at_fixture = U32_PTR(under);
  wmo_l1_runs = 0;
  desk_stall_op = DESK_V3_WINDOW_AT;
  ui_kernel_schedule(wmo_l1_destroy);
  at = WindowFromPoint((POINT){200, 150});
  ui_kernel_schedule(0);
  window_at_fixture = 0;
  if (at != under)
    printf("fx-wormsmouse round 5: WindowFromPoint, the local window destroyed during the wait: %s\n",
           at == wmo_l1 ? "the destroyed L1" : "?");
  CHECK(wmo_l1_runs == 1 && !u32_window(wmo_l1) && !desk_stalled && at == under);
  g_ticks += 300;
  window_at_fixture = U32_PTR(top);
  asked = window_at_requests;
  at = WindowFromPoint((POINT){450, 350});
  if (at != top)
    printf("fx-wormsmouse round 5: WindowFromPoint under another process's topmost window over the foreground "
           "window: %s, %u desktop questions\n",
           at == front ? "the foreground window" : "?", window_at_requests - asked);
  CHECK(at == top && window_at_requests == asked + 1);
  window_at_fixture = 0;
  RECT br = {390, 290, 510, 410};
  HWND behind = xp_foreign(0, WS_POPUP | WS_VISIBLE, 0, 0, br, br, 53, 0, 0, "Behind");
  g_ticks += 300;
  asked = window_at_requests;
  CHECK(WindowFromPoint((POINT){405, 305}) == front && window_at_requests == asked);
  xp_free(behind);
  puts("PASS fx-wormsmouse round 5 USER: WindowFromPoint takes the desktop's answer (0: no window; this process's "
       "window looked up after the wait) and reports another process's topmost window over the foreground window");

  /* 4. Finding P1. */
  g_ticks += 300;
  window_at_fixture = U32_PTR(other);
  wmo_victim(DESK_V3_WINDOW_AT, (POINT){200, 150});
  g_ticks += 300;
  CHECK(WindowFromPoint((POINT){200, 150}) == other);
  window_at_fixture = 0;
  wmo_victim(DESK_V3_WARP, (POINT){60, 60});
  /* Round 6 (review 4, finding 3): the desktop applied the victim's warp and its late RESULT takes effect here. */
  CHECK(GetCursorPos(&p) && p.x == 60 && p.y == 60);
  g_ticks += 300;
  CHECK(SetCursorPos(70, 70) && GetCursorPos(&p) && p.x == 70 && p.y == 70);
  wmo_recording = 1;
  wmo_pump();
  wmo_recording = 0;
  puts("PASS fx-wormsmouse round 5 USER: a thread terminated in its DESK_V3_WINDOW_AT or DESK_V3_WARP wait leaves no "
       "record on its reclaimed stack (cleanup and the late answers read only the heap)");

  ui_kernel_switch(1);
  CHECK(DestroyWindow(wmo_b1));
  discard();
  ui_kernel_switch(0);
  xp_free(other);
  xp_free(top);
  CHECK(DestroyWindow(front) && DestroyWindow(under));
  discard();
  CHECK(UnregisterClassA(c.lpszClassName, 0));
  display_override[0] = saved_override[0];
  display_override[1] = saved_override[1];
  display_override[2] = saved_override[2];
}

/* fx-wormsmouse round 6 (third closure review, build/codex/review-wormsmouse-4.md). */

/* Finding 1: the desktop applies the warp in a later turn than it answered a
 * DESK_V3_WINDOW_AT sent ahead of it (desk_receive_turn reads at most 16
 * packets a turn), and another program showed a window at the point in
 * between: modelled by the desktop's answer changing just before the WARP
 * is processed. */
static uint32_t wmo6_scene;
static void wmo6_scene_hook(const struct ciuki_message *sent, BOOL after_result) {
  if (!after_result && wmo6_scene && sent->data[0] == DESK_V3_VERSION && sent->data[1] == DESK_V3_WARP) {
    window_at_fixture = wmo6_scene;
    wmo6_scene = 0;
  }
}
/* Finding 2 of review 4: a window of this process that answers HTTRANSPARENT. */
static LRESULT W32API wmo6_transparent_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  if (m == WM_NCHITTEST)
    return HTTRANSPARENT;
  return DefWindowProcA(h, m, wp, lp);
}
/* Finding 4: thread 4 asks for a lease, the desktop answers a transient
 * -ETIMEDOUT, and the thread is terminated in the unlocked sleep before the
 * retry (desktop.c u32_wire_token). */
static ucontext_t wmo6_main_ctx, wmo6_victim_ctx;
static BOOL wmo6_armed, wmo6_parked;
static struct u32_window *wmo6_lease_window;
static void wmo6_park(void) {
  if (!wmo6_armed)
    return;
  wmo6_armed = 0;
  wmo6_parked = 1;
  CHECK(!swapcontext(&wmo6_victim_ctx, &wmo6_main_ctx));
  CHECK(0); /* never resumed: terminated in the retry sleep */
}
static void wmo6_lease_hook(const struct ciuki_message *sent, BOOL after_result) {
  if (after_result && sent->data[0] == DESK_V3_VERSION && sent->data[1] == DESK_V3_LEASE)
    wmo6_armed = 1;
}
static void wmo6_lease_run(void) {
  ui_kernel_switch(4);
  uint8_t b[16];
  desk_put32(b, 1);
  desk_put32(b + 4, 640);
  desk_put32(b + 8, 480);
  desk_put32(b + 12, 8);
  u32_wire(wmo6_lease_window, DESK_V3_LEASE, b, sizeof(b), -1);
  CHECK(0); /* never returns: terminated in the retry sleep */
}
static double wmo6_now_us(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (double)t.tv_sec * 1e6 + (double)t.tv_nsec / 1e3;
}
/* N WindowFromPoint calls at P: w32srv requests, desktop questions, host microseconds per call. */
static void wmo6_cost(const char *what, POINT p, HWND expect, UINT *rpcs, UINT *questions) {
  enum { N = 2000 };
  UINT r0 = u32_directory_rpcs, q0 = window_at_requests;
  UINT history = outgoing_count; /* the fixture's sent-message log (4096) is a test record, not the channel */
  double t0 = wmo6_now_us();
  for (UINT k = 0; k < N; k++)
    CHECK(WindowFromPoint(p) == expect);
  double us = (wmo6_now_us() - t0) / N;
  *rpcs = u32_directory_rpcs - r0;
  *questions = window_at_requests - q0;
  CHECK(outgoing_count - history == *questions);
  outgoing_count = history;
  printf("TRACE fx-wormsmouse round 6 cost: WindowFromPoint %s: %u calls, %u w32srv requests, %u desktop questions, "
         "%.2f us per call (host, ASan)\n",
         what, (unsigned)N, *rpcs, *questions, us);
  fflush(stdout);
}

static void test_wormsmouse_round6(void) {
  UINT saved_override[3] = {display_override[0], display_override[1], display_override[2]};
  display_override[0] = 640;
  display_override[1] = 480;
  display_override[2] = 8;
  discard();
  WNDCLASSA c = {0};
  c.lpfnWndProc = wmo_worms2_proc;
  c.lpszClassName = "fx-wormsmouse round 6";
  CHECK(RegisterClassA(&c));
  WNDCLASSA tc = {0};
  tc.lpfnWndProc = wmo6_transparent_proc;
  tc.lpszClassName = "fx-wormsmouse round 6 transparent";
  CHECK(RegisterClassA(&tc));
  HWND under = CreateWindowExA(0, c.lpszClassName, "Under", WS_POPUP | WS_VISIBLE, 0, 0, 300, 200, 0, 0, 0, 0);
  HWND front = CreateWindowExA(0, c.lpszClassName, "Front", WS_POPUP | WS_VISIBLE, 400, 300, 100, 100, 0, 0, 0, 0);
  CHECK(under && front);
  ValidateRect(under, 0);
  ValidateRect(front, 0);
  UINT gain[2] = {1, 1};
  event(u32_window(front), DESK_V3_ACTIVATE, gain, 2);
  u32_pump();
  CHECK(u32_foreground == front && !u32_capture && !u32_display_leased());
  wmo_pump();
  RECT orr = {100, 100, 250, 180};
  HWND other = xp_foreign(0, WS_POPUP | WS_VISIBLE, 0, 0, orr, orr, 50, 0, 0, "Other process");
  POINT p;
  UINT asked, answered;
  uint64_t held;

  /* 1. Finding 1: the receiver is the window at the point when the warp is
   * applied. Under is on top at (200,60) when a DESK_V3_WINDOW_AT would be
   * answered; another program's window Late is shown there before the
   * desktop takes the WARP. The desktop names Late with the WARP's token:
   * the move held from before the warp stays as sent, nothing here takes
   * the warp. Before (round 5): USER sent the WINDOW_AT ahead, kept its
   * answer (Under) and rewrote the held move to the warp's point. */
  g_ticks += 300;
  RECT lr = {180, 40, 260, 90};
  HWND late = xp_foreign(0, WS_POPUP | WS_VISIBLE, 0, 0, lr, lr, 52, 0, 0, "Late");
  wmo_window = u32_window(under);
  window_at_fixture = 0; /* the desktop's answer before the WARP's turn: Under (u32_pointer_top) */
  wmo6_scene = U32_PTR(late);
  wmo_extra_hook = wmo6_scene_hook;
  asked = window_at_requests;
  answered = warp_answers;
  held = g_ticks;
  g_ticks += 10;
  CHECK(wmo_desktop_warp(200, 60, 30, 40, held));
  wmo_extra_hook = 0;
  window_at_fixture = 0;
  DWORD first = wmo_recorded ? (DWORD)wmo_rec_lp[0] : 0;
  if (window_at_requests != asked || warp_answers != answered + 1 || wmo_recorded != 1 || first != wmo_lp(30, 40))
    printf("fx-wormsmouse round 6: a window shown at the point before the warp's turn: %u separate WINDOW_AT, "
           "%u WARP answers, %u moves, first lParam %08lx\n",
           window_at_requests - asked, warp_answers - answered, wmo_recorded, (unsigned long)first);
  CHECK(!wmo6_scene && window_at_requests == asked && warp_answers == answered + 1);
  CHECK(wmo_recorded == 1 && first == wmo_lp(30, 40));
  CHECK(GetCursorPos(&p) && p.x == 200 && p.y == 60);
  xp_free(late);
  wmo_window = 0;
  puts("PASS fx-wormsmouse round 6 USER: the desktop names the warp's receiver in the turn that applies it (no "
       "separate DESK_V3_WINDOW_AT; a window shown before the warp's turn receives the move)");

  /* 2. Finding 2 (directive item 2): WindowFromPoint keeps no answer.
   * (a) Over the foreground window, nothing of another process there; 10 ms
   * later another process shows a topmost window there. Before: the
   * negative answer was kept 250 ms and the foreground window returned.
   * (b) Over no window; 10 ms later another process shows a window there.
   * Before: NULL for 250 ms. (c) Over this process's window below the
   * foreground window, no other process's window there, a native window on
   * top (the desktop answers 0): no window. Before: this process's window,
   * the desktop not asked. */
  g_ticks += 300;
  POINT pa = {405, 390};
  asked = window_at_requests;
  CHECK(WindowFromPoint(pa) == front && window_at_requests == asked);
  RECT t2 = {400, 380, 440, 400};
  HWND top2 = xp_foreign(0, WS_POPUP | WS_VISIBLE, WS_EX_TOPMOST, 0, t2, t2, 71, 0, 0, "Topmost 2");
  window_at_fixture = U32_PTR(top2);
  g_ticks += 10;
  HWND at = WindowFromPoint(pa);
  window_at_fixture = 0;
  if (at != top2)
    printf("fx-wormsmouse round 6: another process's topmost window shown 10 ms after a query over the foreground "
           "window: %s, %u desktop questions\n",
           at == front ? "the foreground window" : "?", window_at_requests - asked);
  CHECK(at == top2 && window_at_requests == asked + 1);
  g_ticks += 300;
  POINT pb = {600, 50};
  CHECK(!WindowFromPoint(pb));
  RECT f4r = {580, 30, 620, 70};
  HWND f4 = xp_foreign(0, WS_POPUP | WS_VISIBLE, 0, 0, f4r, f4r, 54, 0, 0, "Fourth");
  window_at_fixture = U32_PTR(f4);
  g_ticks += 10;
  at = WindowFromPoint(pb);
  window_at_fixture = 0;
  if (at != f4)
    printf("fx-wormsmouse round 6: another process's window shown 10 ms after a query over no window: %s\n",
           at ? "?" : "NULL");
  CHECK(at == f4);
  g_ticks += 300;
  POINT pc = {30, 30};
  window_at_zero = 1;
  asked = window_at_requests;
  at = WindowFromPoint(pc);
  window_at_zero = 0;
  if (at)
    printf("fx-wormsmouse round 6: a native window over this process's window below the foreground window: %s, %u "
           "desktop questions\n",
           at == under ? "Under" : "?", window_at_requests - asked);
  CHECK(!at && window_at_requests == asked + 1);
  /* Cost: over the foreground window one w32srv request (the tree) and no
   * desktop question; over this process's window below it one desktop
   * question and no w32srv request; over no window one w32srv request. */
  UINT rpcs, questions;
  POINT pf = {450, 310};
  wmo6_cost("over the foreground window", pf, front, &rpcs, &questions);
  CHECK(rpcs == 2000 && !questions);
  wmo6_cost("over this process's window below the foreground window", pc, under, &rpcs, &questions);
  CHECK(!rpcs && questions == 2000);
  wmo6_cost("over no window", (POINT){620, 450}, 0, &rpcs, &questions);
  CHECK(rpcs == 2000 && !questions);
  xp_free(f4);
  xp_free(top2);
  puts("PASS fx-wormsmouse round 6 USER: WindowFromPoint keeps no answer (a window another process shows 10 ms later "
       "is reported, topmost over the foreground window or over no window); the desktop is asked over this "
       "process's windows below the foreground window (a native window on top: no window)");

  /* 3. Finding 2 of review 4: the desktop names this process's window D,
   * disabled, or T, answering HTTRANSPARENT, over Under where another
   * process's window lies too. WindowFromPoint passes over them as its own
   * search does (Microsoft Learn WindowFromPoint: no disabled window; Wine
   * window_from_point: HTTRANSPARENT goes to the next window): Under.
   * Before (round 5): the named window itself. */
  HWND dis = CreateWindowExA(0, c.lpszClassName, "Disabled", WS_POPUP | WS_VISIBLE | WS_DISABLED, 110, 110, 50, 50, 0,
                             0, 0, 0);
  HWND tra = CreateWindowExA(0, tc.lpszClassName, "Transparent", WS_POPUP | WS_VISIBLE, 170, 110, 70, 60, 0, 0, 0, 0);
  CHECK(dis && tra);
  ValidateRect(dis, 0);
  ValidateRect(tra, 0);
  wmo_pump();
  CHECK(u32_foreground == front);
  g_ticks += 300;
  /* Round 7: the desktop's order at the point, D (or T), Under, the other
   * process's window; USER asks below the window it passed over. */
  window_at_order[0] = U32_PTR(dis);
  window_at_order[1] = U32_PTR(under);
  window_at_order[2] = U32_PTR(other);
  window_at_order_count = 3;
  asked = window_at_requests;
  at = WindowFromPoint((POINT){120, 120});
  if (at != under)
    printf("fx-wormsmouse round 6: the desktop names this process's disabled window: %s\n",
           at == dis ? "the disabled window" : "?");
  CHECK(at == under && window_at_requests == asked + 2);
  g_ticks += 300;
  window_at_order[0] = U32_PTR(tra);
  asked = window_at_requests;
  at = WindowFromPoint((POINT){200, 130});
  window_at_order_count = 0;
  if (at != under)
    printf("fx-wormsmouse round 6: the desktop names this process's HTTRANSPARENT window: %s\n",
           at == tra ? "the transparent window" : "?");
  CHECK(at == under && window_at_requests == asked + 2);
  CHECK(DestroyWindow(tra) && DestroyWindow(dis));
  wmo_pump();
  puts("PASS fx-wormsmouse round 6 USER: a window of this process the desktop names is checked as the local search "
       "checks it (disabled, HTTRANSPARENT: the window below)");

  /* 4. Finding 3 of review 4: thread 4 is terminated inside SetCursorPos's
   * wait for a warp the desktop applies. Its late RESULT moves this
   * process's cursor and queues the move for the receiver's surviving
   * thread (Under, thread 0), as Wine's set_cursor completes in the server.
   * Before: the record was freed with the thread, the RESULT found nothing,
   * the cursor stayed and no move was queued. */
  g_ticks += 300;
  CHECK(SetCursorPos(50, 150) && GetCursorPos(&p) && p.x == 50 && p.y == 150);
  wmo_recording = 1;
  wmo_pump();
  wmo_recording = 0;
  wmo_recorded = 0;
  wmo_victim(DESK_V3_WARP, (POINT){60, 60});
  CHECK(GetCursorPos(&p));
  wmo_recording = 1;
  wmo_pump();
  wmo_recording = 0;
  DWORD last = wmo_recorded ? (DWORD)wmo_rec_lp[(wmo_recorded - 1) % 8] : 0;
  if (p.x != 60 || p.y != 60 || last != wmo_lp(60, 60))
    printf("fx-wormsmouse round 6: a warp applied after its thread ended: cursor %ld,%ld, %u moves, last lParam "
           "%08lx\n",
           (long)p.x, (long)p.y, wmo_recorded, (unsigned long)last);
  CHECK(p.x == 60 && p.y == 60 && wmo_recorded >= 1 && last == wmo_lp(60, 60));
  g_ticks += 300;
  CHECK(SetCursorPos(70, 70) && GetCursorPos(&p) && p.x == 70 && p.y == 70); /* the orphaned record is gone */
  wmo_recording = 1;
  wmo_pump();
  wmo_recording = 0;
  puts("PASS fx-wormsmouse round 6 USER: a warp whose thread ended before its RESULT still takes effect (cursor and "
       "move for the surviving receiver)");

  /* 5. Finding 4 of review 4: no request record outlives a thread
   * terminated in a lease's retry sleep. Before: the record was unlinked
   * and kept across the sleep, and the cleanup could not find it (one USER
   * heap block leaked per such thread). */
  ui_kernel_switch(4);
  DWORD victim = u32_tid();
  ui_kernel_switch(0);
  wmo6_lease_window = u32_window(under);
  void *stack = mmap(0, PARK_STACK, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT, -1, 0);
  CHECK(stack != MAP_FAILED);
  CHECK(!getcontext(&wmo6_victim_ctx));
  wmo6_victim_ctx.uc_stack.ss_sp = stack;
  wmo6_victim_ctx.uc_stack.ss_size = PARK_STACK;
  wmo6_victim_ctx.uc_link = 0;
  makecontext(&wmo6_victim_ctx, wmo6_lease_run, 0);
  wmo6_armed = wmo6_parked = 0;
  lease_retry_count = 1;
  lease_retry_error = -110; /* ETIMEDOUT: a transient refusal the caller retries */
  unsigned live = allocations;
  desk_reply_hook = wmo6_lease_hook;
  ui_kernel_schedule(wmo6_park);
  CHECK(!swapcontext(&wmo6_main_ctx, &wmo6_victim_ctx));
  ui_kernel_schedule(0);
  desk_reply_hook = 0;
  ui_kernel_switch(0);
  CHECK(wmo6_parked && !lease_retry_count);
  CHECK(!mprotect(stack, PARK_STACK, PROT_NONE)); /* the kernel reclaimed it */
  w32_user_thread_cleanup(victim);
  u32_pump();
  if (allocations != live)
    printf("fx-wormsmouse round 6: a thread terminated in a lease's retry sleep: %d USER heap block(s) left\n",
           (int)(allocations - live));
  CHECK(allocations == live);
  CHECK(!munmap(stack, PARK_STACK));
  wmo6_lease_window = 0;
  puts("PASS fx-wormsmouse round 6 USER: a thread terminated in a lease's retry sleep leaves no request record");

  window_at_fixture = 0;
  xp_free(other);
  CHECK(DestroyWindow(front) && DestroyWindow(under));
  discard();
  CHECK(UnregisterClassA(tc.lpszClassName, 0));
  CHECK(UnregisterClassA(c.lpszClassName, 0));
  display_override[0] = saved_override[0];
  display_override[1] = saved_override[1];
  display_override[2] = saved_override[2];
}

/* fx-wormsmouse round 7 (fourth closure review, build/codex/review-wormsmouse-5.md): WindowFromPoint follows the
 * desktop's order. The fixture's desktop answers from window_at_order (user32_test.c fixture_window_at). */
/* N WindowFromPoint calls at P: w32srv requests, desktop questions (of them, BELOWS carried a window passed over),
 * host microseconds per call. */
static void wmo7_cost(const char *what, POINT p, HWND expect, UINT *rpcs, UINT *questions, UINT *belows) {
  enum { N = 2000 };
  UINT r0 = u32_directory_rpcs, q0 = window_at_requests, b0 = window_at_below;
  UINT history = outgoing_count; /* the fixture's sent-message log (4096) is a test record, not the channel */
  double t0 = wmo6_now_us();
  for (UINT k = 0; k < N; k++) {
    CHECK(WindowFromPoint(p) == expect);
    outgoing_count = history;
  }
  double us = (wmo6_now_us() - t0) / N;
  *rpcs = u32_directory_rpcs - r0;
  *questions = window_at_requests - q0;
  *belows = window_at_below - b0;
  printf("TRACE fx-wormsmouse round 7 cost: WindowFromPoint %s: %u calls, %u w32srv requests, %u desktop questions "
         "(%u below a window passed over), %.2f us per call (host)\n",
         what, (unsigned)N, *rpcs, *questions, *belows, us);
  fflush(stdout);
}
static void wmo7_order(UINT n, const HWND *h) {
  for (UINT k = 0; k < n; k++)
    window_at_order[k] = U32_PTR(h[k]);
  window_at_order_count = n;
}
static const char *wmo7_name(HWND h, const HWND *known, const char *const *names, UINT n) {
  for (UINT k = 0; k < n; k++)
    if (h == known[k])
      return names[k];
  return h ? "?" : "NULL";
}

static void test_wormsmouse_round7(void) {
  UINT saved_override[3] = {display_override[0], display_override[1], display_override[2]};
  display_override[0] = 640;
  display_override[1] = 480;
  display_override[2] = 8;
  discard();
  WNDCLASSA c = {0};
  c.lpfnWndProc = wmo_worms2_proc;
  c.lpszClassName = "fx-wormsmouse round 7";
  CHECK(RegisterClassA(&c));
  WNDCLASSA tc = {0};
  tc.lpfnWndProc = wmo6_transparent_proc;
  tc.lpszClassName = "fx-wormsmouse round 7 transparent";
  CHECK(RegisterClassA(&tc));

  /* 1. The review's A/B scenario. A and B overlap; B was created later, so
   * USER stacks it above A. The user clicks an exposed part of A: the
   * desktop raises A (apps/desktop/input.c desk_focus) and USER activates
   * it without restacking (u32_pointer_top still answers B at the
   * overlap). Another process's window lies behind both. At the overlap
   * the desktop names A: WindowFromPoint answers A's child there, or A.
   * Before (round 6): the local search restarted from USER's top and
   * answered B. */
  HWND a = CreateWindowExA(0, c.lpszClassName, "A", WS_POPUP | WS_VISIBLE, 0, 0, 300, 200, 0, 0, 0, 0);
  HWND b = CreateWindowExA(0, c.lpszClassName, "B", WS_POPUP | WS_VISIBLE, 200, 100, 300, 200, 0, 0, 0, 0);
  CHECK(a && b);
  HWND child = CreateWindowExA(0, c.lpszClassName, "A's child", WS_CHILD | WS_VISIBLE, 210, 110, 60, 60, a, 0, 0, 0);
  CHECK(child);
  ValidateRect(a, 0);
  ValidateRect(b, 0);
  ValidateRect(child, 0);
  UINT gain[2] = {1, 1};
  event(u32_window(a), DESK_V3_ACTIVATE, gain, 2);
  u32_pump();
  wmo_pump();
  CHECK(u32_foreground == a && !u32_capture && !u32_display_leased());
  POINT po = {230, 130}, pe = {280, 180};
  struct u32_window *user_top = u32_pointer_top(po);
  CHECK(user_top && user_top->handle == b); /* USER's own order: B above A */
  RECT behind_r = {150, 50, 450, 350};
  HWND behind = xp_foreign(0, WS_POPUP | WS_VISIBLE, 0, 0, behind_r, behind_r, 50, 0, 0, "Behind");
  const HWND names_h[] = {a, b, child, behind};
  const char *const names[] = {"A", "B", "A's child", "the other process's window"};
  wmo7_order(3, (const HWND[]){a, behind, b});
  UINT asked = window_at_requests, belows = window_at_below;
  HWND at = WindowFromPoint(po);
  HWND at2 = WindowFromPoint(pe);
  if (at != child || at2 != a)
    printf("fx-wormsmouse round 7: the desktop names A over B at the overlap: %s over A's child, %s over A (%u desktop "
           "questions)\n",
           wmo7_name(at, names_h, names, 4), wmo7_name(at2, names_h, names, 4), window_at_requests - asked);
  CHECK(at == child && at2 == a);
  CHECK(window_at_requests == asked + 2 && window_at_below == belows);
  puts("PASS fx-wormsmouse round 7 USER: WindowFromPoint honours the desktop's answer naming this process's window "
       "(A raised over B in the desktop, not restacked in USER: A's child or A, not B)");

  /* 2. The named window's tree passes the point on: the question goes down
   * the desktop's order (DESK_V3_WINDOW_AT with the window passed over), as
   * Wine's window_from_point walks the server's ordered list. T answers
   * HTTRANSPARENT; D is disabled; U is this process's window under both in
   * USER; G is another process's window. Desktop order T, G, U: G. Desktop
   * order T, U, G: U. Before (round 6): the local search restarted and
   * answered U whatever lay between. */
  HWND u = CreateWindowExA(0, c.lpszClassName, "U", WS_POPUP | WS_VISIBLE, 320, 240, 300, 200, 0, 0, 0, 0);
  HWND t = CreateWindowExA(0, tc.lpszClassName, "T", WS_POPUP | WS_VISIBLE, 340, 260, 100, 100, 0, 0, 0, 0);
  HWND dis = CreateWindowExA(0, c.lpszClassName, "D", WS_POPUP | WS_VISIBLE | WS_DISABLED, 460, 260, 100, 100, 0, 0, 0,
                             0);
  CHECK(u && t && dis);
  ValidateRect(u, 0);
  ValidateRect(t, 0);
  ValidateRect(dis, 0);
  wmo_pump();
  CHECK(u32_foreground == a);
  RECT gr = {330, 250, 600, 400};
  HWND g = xp_foreign(0, WS_POPUP | WS_VISIBLE, 0, 0, gr, gr, 51, 0, 0, "G");
  const HWND names2_h[] = {u, t, dis, g};
  const char *const names2[] = {"U", "T", "D", "G"};
  POINT pt = {360, 280}, pd = {480, 280};
  wmo7_order(3, (const HWND[]){t, g, u});
  asked = window_at_requests;
  belows = window_at_below;
  at = WindowFromPoint(pt);
  if (at != g)
    printf("fx-wormsmouse round 7: the desktop names T (HTTRANSPARENT) over G over U: %s, %u desktop questions\n",
           wmo7_name(at, names2_h, names2, 4), window_at_requests - asked);
  CHECK(at == g && window_at_requests == asked + 2 && window_at_below == belows + 1 &&
        window_at_last_below == U32_PTR(t));
  wmo7_order(3, (const HWND[]){dis, g, u});
  at = WindowFromPoint(pd);
  if (at != g)
    printf("fx-wormsmouse round 7: the desktop names D (disabled) over G over U: %s\n",
           wmo7_name(at, names2_h, names2, 4));
  CHECK(at == g && window_at_last_below == U32_PTR(dis));
  wmo7_order(3, (const HWND[]){t, u, g});
  CHECK(WindowFromPoint(pt) == u);
  /* Nothing below T at the point in the desktop: no window. */
  wmo7_order(1, (const HWND[]){t});
  CHECK(!WindowFromPoint(pt));
  /* A desktop whose answers never move down (the window passed over is
   * named again): at most POINT_WALK questions, then the local search. */
  wmo7_order(2, (const HWND[]){t, t});
  asked = window_at_requests;
  CHECK(WindowFromPoint(pt) == u && window_at_requests == asked + 8);
  puts("PASS fx-wormsmouse round 7 USER: a desktop-named window of this process that passes the point on (HTTRANSPARENT, "
       "disabled) sends the question down the desktop's order (another process's window or this process's window "
       "below it, in the desktop's order); the walk is bounded");

  /* 3. Cost. The common case, over the foreground window or a topmost
   * window of this process with no other process's window there, asks the
   * desktop nothing (one w32srv tree read); the named-window case asks once;
   * the walk past a transparent window asks twice. */
  HWND top = CreateWindowExA(WS_EX_TOPMOST, c.lpszClassName, "Topmost", WS_POPUP | WS_VISIBLE, 520, 20, 100, 60, 0, 0,
                             0, 0);
  CHECK(top);
  ValidateRect(top, 0);
  wmo_pump();
  CHECK(u32_foreground == a);
  UINT rpcs, questions;
  wmo7_order(3, (const HWND[]){a, behind, b});
  wmo7_cost("over the foreground window, no other process's window there", (POINT){50, 50}, a, &rpcs, &questions,
            &belows);
  CHECK(rpcs == 2000 && !questions);
  wmo7_cost("over this process's topmost window, no other process's window there", (POINT){560, 40}, top, &rpcs,
            &questions, &belows);
  CHECK(rpcs == 2000 && !questions);
  wmo7_cost("over the desktop-named window A, raised over B", po, child, &rpcs, &questions, &belows);
  CHECK(!rpcs && questions == 2000 && !belows);
  wmo7_order(3, (const HWND[]){t, g, u});
  wmo7_cost("over T (HTTRANSPARENT) above another process's window", pt, g, &rpcs, &questions, &belows);
  CHECK(questions == 4000 && belows == 2000);
  puts("PASS fx-wormsmouse round 7 USER: WindowFromPoint's common case asks the desktop nothing (cost in the trace)");

  window_at_order_count = 0;
  window_at_last_below = 0;
  xp_free(g);
  xp_free(behind);
  CHECK(DestroyWindow(top) && DestroyWindow(dis) && DestroyWindow(t) && DestroyWindow(u));
  CHECK(DestroyWindow(b) && DestroyWindow(a));
  discard();
  CHECK(UnregisterClassA(tc.lpszClassName, 0));
  CHECK(UnregisterClassA(c.lpszClassName, 0));
  display_override[0] = saved_override[0];
  display_override[1] = saved_override[1];
  display_override[2] = saved_override[2];
}
