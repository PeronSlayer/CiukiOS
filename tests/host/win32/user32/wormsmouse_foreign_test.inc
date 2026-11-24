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
  g_ticks += 300; /* foreign_covers keeps an answer 250 ms */
  wmo_window = u32_window(under);
  window_at_fixture = U32_PTR(other);
  UINT asked = window_at_requests;
  uint64_t held = g_ticks;
  g_ticks += 10;
  CHECK(wmo_desktop_warp(150, 150, 30, 40, held));
  if (wmo_recorded != 1 || (DWORD)wmo_rec_lp[0] != (30u | 40u << 16))
    printf("fx-wormsmouse round 3: warp over another process's window: %u moves, first lParam %08lx\n", wmo_recorded,
           (unsigned long)(DWORD)wmo_rec_lp[0]);
  CHECK(window_at_requests == asked + 1);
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
