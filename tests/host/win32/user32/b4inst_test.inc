/* fx-b4inst (acc-installer-blizzard-diablo, run a8bf328f, image f0ef0899): ShowWindow of a main window that
 * answers WM_GETMINMAXINFO with its own track sizes, called right after CreateWindowEx.
 *
 * What the guest did. The Diablo shareware AUTORUN.EXE creates DIABLO_SETUP hidden (WS_CAPTION | WS_SYSMENU |
 * WS_MINIMIZEBOX, 0x00CA0000), its window procedure gives one fixed size in ptMinTrackSize and ptMaxTrackSize,
 * and WinMain calls ShowWindow(hwnd, nCmdShow) and UpdateWindow at once, then waits in WaitMessage. The desktop
 * answers DESK_CREATE_WINDOW with the window as it made it (DESK_CONFIGURE, state 2 hidden; apps/desktop
 * client.c v3_place and v3_configure) before the RESULT; USER holds that event behind the creation (desktop.c:
 * "Other events retain FIFO order behind creation") and takes it at its next pump. For this window the next
 * pump is inside ShowWindow: the placement first sends the track sizes (DESK_V3_LIMITS, never sent before) and
 * waits for their answer, after WS_VISIBLE was set and before DESK_V3_PLACE is built. The held CONFIGURE made
 * the window hidden again, the placement said "hidden", and the desktop never showed the window: the serial
 * log has `[win32] window pid=13 hwnd=00000001 event=show` and no `[desktop] window pid=13 ... state=shown`.
 *
 * The fixture's desktop answers CREATE and PLACE as the real one: a CONFIGURE with the window's geometry and
 * the state the request named, before the RESULT. */
static void b4_configure(UINT wire, UINT generation, UINT state) {
  struct u32_window *w = 0;
  for (UINT i = 0; i < U32_WINDOWS; i++)
    if (u32_windows[i].handle && u32_windows[i].wire == wire && u32_windows[i].generation == generation)
      w = &u32_windows[i];
  CHECK(w);
  int bx, by;
  u32_frame(w->style, w->exstyle, &bx, &by);
  static UINT serial = 40;
  UINT values[] = {(UINT)(w->rect.right - w->rect.left - 2 * bx), (UINT)(w->rect.bottom - w->rect.top - by - bx), 1, ++serial,
                   (UINT)(w->rect.left + bx), (UINT)(w->rect.top + by), state, 0};
  event(w, DESK_CONFIGURE, values, 8);
}
static UINT b4_place_states[4], b4_places, b4_limits_before_place;
static void b4_desktop(const struct ciuki_message *sent, BOOL after_result) {
  if (after_result) return;
  UINT wire = desk_get32(sent->data + 8), generation = desk_get32(sent->data + 12);
  if (sent->data[1] == DESK_CREATE_WINDOW) {
    /* The created state is the last word of the CREATE payload (after the title). */
    UINT title = desk_get32(sent->data + 16 + 32);
    b4_configure(wire, generation, desk_get32(sent->data + 16 + 40 + title));
  }
  if (sent->data[1] == DESK_V3_LIMITS && !b4_places) b4_limits_before_place++;
  if (sent->data[1] == DESK_V3_PLACE) {
    UINT state = desk_get32(sent->data + 16 + 20);
    if (b4_places < 4) b4_place_states[b4_places] = state;
    b4_places++;
    b4_configure(wire, generation, state);
  }
}
static HWND b4_create(int own_limits) {
  minmax_set = own_limits;
  desk_reply_hook = b4_desktop;
  b4_places = b4_limits_before_place = 0;
  HWND h = CreateWindowExA(0, "USER fixture", "Diablo setup program", WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
                           192, 132, 220, 160, 0, 0, 0, 0);
  CHECK(h && !IsWindowVisible(h));
  /* The desktop's answer to the creation is held: the program has not pumped since. */
  CHECK(u32_thread()->event_count >= 1);
  return h;
}
static void test_b4inst_show_after_create(void) {
  /* 1. The Diablo window: its own track sizes, shown at once. */
  HWND h = b4_create(1);
  struct u32_window *w = u32_window(h);
  RECT created = w->rect;
  outgoing_count = 0;
  traces = 0;
  ShowWindow(h, 1);
  UpdateWindow(h);
  CHECK(b4_limits_before_place == 1 && sent_count(DESK_V3_LIMITS) == 1);   /* the wait the held event was taken in */
  if (!(b4_places >= 1 && b4_place_states[0] == 0))
    printf("FAIL ShowWindow after CreateWindowEx with own track sizes: placements=%u first state=%u (0 shown, 2 hidden) visible=%d\n",
           b4_places, b4_place_states[0], IsWindowVisible(h));
  CHECK(b4_places >= 1 && b4_place_states[0] == 0);   /* the desktop is told "shown" */
  for (UINT i = 0; i < b4_places && i < 4; i++) CHECK(b4_place_states[i] == 0);
  w = u32_window(h);
  CHECK(w && IsWindowVisible(h) && (w->style & WS_VISIBLE) && !IsIconic(h) && !w->place_unsent && !w->placing);
  CHECK(EqualRect(&w->rect, &created));               /* where the program created it */
  UINT shows = 0, changed = 0;
  for (UINT i = 0; i < traces; i++) {
    shows += trace[i].h == h && trace[i].m == WM_SHOWWINDOW && trace[i].wp == 1;
    changed += trace[i].h == h && trace[i].m == WM_WINDOWPOSCHANGED;
    CHECK(trace[i].h != h || trace[i].m != WM_SHOWWINDOW || trace[i].wp == 1);   /* never hidden again */
  }
  CHECK(shows == 1 && changed >= 1);
  /* The program's loop: nothing pending makes it invisible again. */
  MSG msg;
  while (PeekMessageA(&msg, 0, 0, 0, 1)) DispatchMessageA(&msg);
  CHECK(IsWindowVisible(h) && !u32_thread()->event_count);
  /* Hiding and showing later (the track sizes are known to the desktop now) still say what the program asks. */
  b4_places = 0;
  ShowWindow(h, 0);
  CHECK(b4_places == 1 && b4_place_states[0] == 2 && !IsWindowVisible(h));
  b4_places = 0;
  ShowWindow(h, 5);
  CHECK(b4_places >= 1 && b4_place_states[0] == 0 && IsWindowVisible(h));
  CHECK(DestroyWindow(h));

  /* 2. The same sequence minimised by the starting program (STARTUPINFO is not involved here: SW_SHOWMINIMIZED
   * asked directly): the state sent is the one asked, not the held "hidden". */
  h = b4_create(1);
  outgoing_count = 0;
  ShowWindow(h, 2);
  CHECK(b4_limits_before_place == 1 && b4_places >= 1 && b4_place_states[0] == 1 && IsWindowVisible(h) && IsIconic(h));
  CHECK(DestroyWindow(h));

  /* 3. A window with the default track sizes (every installer window that worked): no DESK_V3_LIMITS, so the
   * placement is built before anything is pumped. Unchanged. */
  h = b4_create(0);
  outgoing_count = 0;
  ShowWindow(h, 1);
  CHECK(!b4_limits_before_place && !sent_count(DESK_V3_LIMITS) && b4_places >= 1 && b4_place_states[0] == 0 && IsWindowVisible(h));
  while (PeekMessageA(&msg, 0, 0, 0, 1)) DispatchMessageA(&msg);
  CHECK(IsWindowVisible(h));
  CHECK(DestroyWindow(h));

  /* 4. Outside a placement the desktop's CONFIGURE is obeyed as before: it hides and shows the window. */
  h = b4_create(1);
  ShowWindow(h, 1);
  w = u32_window(h);
  b4_configure(w->wire, w->generation, 2);
  u32_pump();
  CHECK(!IsWindowVisible(h));
  b4_configure(w->wire, w->generation, 0);
  u32_pump();
  CHECK(IsWindowVisible(h));
  CHECK(DestroyWindow(h));
  desk_reply_hook = 0;
  minmax_set = 0;
  discard();
  printf("TRACE b4inst: ShowWindow right after CreateWindowEx with own track sizes is placed shown (held creation CONFIGURE not adopted)\n");
}
