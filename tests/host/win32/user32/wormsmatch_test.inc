/* fx-wormsmatch (trial upd12r, boot 74, pid 18): Worms Armageddon from the
 * owner's CD, played by hand, on the production USER, gdi32, DirectDraw and
 * kernel queues of this tree (the fx-wormsplay case is the base).
 *
 * 1. Quick Play: wa.exe 483F9Ah creates its game window Worms2
 *    (CreateWindowExA(WS_EX_APPWINDOW, "Worms2", "Worms2", WS_POPUP, -64,
 *    -64, SM_CXFULLSCREEN + 128, SM_CYFULLSCREEN + 128)), shows it
 *    (ShowWindow SW_SHOWNORMAL, UpdateWindow, SetActiveWindow, SetCapture)
 *    and, before its engine object exists, drains the queue (48B1E1h:
 *    while (PeekMessageA(PM_REMOVE)) { TranslateMessage; DispatchMessageA; }).
 *    Its window procedure (484130h) answers WM_PAINT, WM_ERASEBKGND and
 *    WM_NCPAINT with 0 until the engine sets its flag (48C16Ah). The window
 *    is under the WS_EX_TOPMOST WAGame frame, which covers the leased
 *    640x480 screen: Windows 98 gives it no update region, so no WM_PAINT,
 *    and the loop ends. The trial's loop got WM_PAINT for ever: 95 % of a
 *    CPU in user32 (peek_message, u32_mark, flush), no frame, a black
 *    screen.
 * 2. The front end with the mouse moving: each pointer event cost USER a
 *    window-server tree read (and, when another process's window was under
 *    the point, a desktop DESK_V3_WINDOW_AT and more tree reads), about 370
 *    exchanges a second; every WM_MOUSEMOVE was queued on its own; MFC's
 *    MLF_SHOWONIDLE loop found one at each of its 133 idle checks in 3.4 s
 *    (dialog-hidden record), so the next screen stayed hidden 7 s and the
 *    front end's idle-time renderer drew nothing while the mouse moved. */
static BOOL wmm_engine;
static UINT wmm_paints, wmm_erases, wmm_ncpaints;
static LRESULT W32API wmm_worms2_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  if (m == WM_PAINT)
    wmm_paints++;
  if (!wmm_engine) { /* wa.exe 484130h: no engine object yet */
    if (m == WM_PAINT)
      return 0;
    if (m == WM_ERASEBKGND) {
      wmm_erases++;
      return 0;
    }
    if (m == 0x85 /* WM_NCPAINT */) {
      wmm_ncpaints++;
      return 0;
    }
    return DefWindowProcA(h, m, wp, lp);
  }
  if (m == WM_ERASEBKGND) /* 48AEA0h: the engine's procedure */
    return 1;
  return DefWindowProcA(h, m, wp, lp);
}
static LRESULT W32API wmm_plain_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  return DefWindowProcA(h, m, wp, lp);
}
static intptr_t W32API wmm_dialog_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  (void)h;
  (void)wp;
  (void)lp;
  return m == WM_INITDIALOG;
}
/* One pointer event as the desktop sends it (surface coordinates of W),
 * stamped with the device time AT (milliseconds). */
static void wmm_pointer(struct u32_window *w, UINT type, UINT code, int x, int y, DWORD at) {
  uint64_t ns = (uint64_t)at * 1000000u;
  UINT data[10] = {0, 0, 0, type, (UINT)ns, (UINT)(ns >> 32), code, (UINT)x, (UINT)y, 0};
  if (type == CIUKI_INPUT_BUTTON) {
    data[7] = (UINT)x; /* value: pressed */
    data[8] = 0;
  }
  event(w, type == CIUKI_INPUT_MOTION ? DESK_MOTION : DESK_BUTTON, data, 10);
}
static UINT wmm_window_at_sent(void) { return sent_count(DESK_V3_WINDOW_AT); }
/* CDXDialog::RunModalLoop (DXMfc 1000F476h, MFC 4.2 MLF_SHOWONIDLE) on the
 * hidden dialog DLG: the dialog is shown at the first idle check that finds
 * the queue empty, each idle pass renders one frame (16 ms) and PER_FRAME
 * pointer motions over W arrive while it renders (a mouse faster than the
 * frame rate). Returns the pass at which the dialog was shown (0: never),
 * the frames rendered and the WM_MOUSEMOVE the loop dispatched. */
static UINT wmm_modal_moving(HWND dlg, struct u32_window *w, UINT per_frame, UINT limit, UINT *frames, UINT *moves) {
  UINT shown = 0, x = 100;
  *frames = *moves = 0;
  MSG msg;
  for (UINT pass = 1; pass <= limit; pass++) {
    if (!PeekMessageA(&msg, 0, 0, 0, PM_NOREMOVE)) {
      if (!shown) {
        ShowWindow(dlg, 1 /* SW_SHOWNORMAL */);
        UpdateWindow(dlg);
        shown = pass;
      }
      (*frames)++; /* OnIdle: one rendered frame, input arrives meanwhile */
      for (UINT k = 0; k < per_frame; k++, x++) {
        ui_kernel_pause(16 / per_frame);
        wmm_pointer(w, CIUKI_INPUT_MOTION, 0, (int)(x % 600), 200, GetTickCount());
      }
      continue;
    }
    do { /* PumpMessage while messages remain */
      if (!PeekMessageA(&msg, 0, 0, 0, PM_REMOVE))
        break;
      *moves += msg.message == WM_MOUSEMOVE;
      TranslateMessage(&msg);
      DispatchMessageA(&msg);
    } while (PeekMessageA(&msg, 0, 0, 0, PM_NOREMOVE));
  }
  return shown;
}
HOST_WEAK DWORD host_ddraw_worms_frames(uintptr_t, DWORD, DWORD *);
static void test_wormsmatch(void) {
  CHECK(host_ddraw_worms && host_ddraw_worms_end && host_ddraw_worms_frames);
  WNDCLASSA c = {0};
  c.lpfnWndProc = wmm_plain_proc;
  c.lpszClassName = "fx-wormsmatch WAGame";
  CHECK(RegisterClassA(&c));
  WNDCLASSA t = {0};
  t.lpfnWndProc = wmm_plain_proc;
  t.lpszClassName = "fx-wormsmatch T17";
  CHECK(RegisterClassA(&t));
  WNDCLASSA g = {0};
  g.style = 0x20; /* CS_OWNDC */
  g.lpfnWndProc = wmm_worms2_proc;
  g.lpszClassName = "Worms2";
  CHECK(RegisterClassA(&g));
  display_override[0] = 1024;
  display_override[1] = 768;
  display_override[2] = 32;
  HWND frame = CreateWindowExA(WS_EX_TOPMOST, c.lpszClassName, "WAGame", WS_POPUP | WS_VISIBLE, 0, 0, 1024, 768, 0, 0, 0, 0);
  CHECK(frame);
  ValidateRect(frame, 0);
  UINT gain[2] = {1, 1};
  event(u32_window(frame), DESK_V3_ACTIVATE, gain, 2);
  u32_pump();
  /* DirectX2D.dll's own window (class T17), shown at the desktop's size. */
  HWND t17 = CreateWindowExA(0, t.lpszClassName, "T17", WS_POPUP | WS_VISIBLE, 0, 0, 1024, 768, 0, 0, 0, 0);
  CHECK(t17);
  ValidateRect(t17, 0);
  discard();
  RECT after;
  void *dd = host_ddraw_worms((uintptr_t)frame, &after); /* exclusive, 640x480x8: the frame is the mode's size */
  display_override[0] = 640;
  display_override[1] = 480;
  display_override[2] = 8;
  CHECK(after.right == 640 && after.bottom == 480 && u32_display_leased());
  discard();
  /* The single-player screen is up: Quick Play runs the game from its
   * button handler, the dialog stays. */
  static uint8_t single[1024];
  wp_template(single, sizeof(single), 0x80000044u, 430, 297, 5);
  HWND screen = CreateDialogIndirectParamA(0, (const DLGTEMPLATE *)single, frame, wmm_dialog_proc, 0);
  CHECK(screen);
  ShowWindow(screen, 1);
  UpdateWindow(screen);
  discard();
  /* The screen, owned by the WS_EX_TOPMOST frame, is above it and paints;
   * the frame under it (covering the whole leased screen) and T17 under
   * both get no WM_PAINT. */
  CHECK(!u32_display_obscured(u32_window(screen)) && u32_display_obscured(u32_window(t17)));
  CHECK(u32_display_obscured(u32_window(frame)));
  InvalidateRect(screen, 0, 1);
  CHECK(PeekMessageA(&(MSG){0}, screen, WM_PAINT, WM_PAINT, PM_NOREMOVE));
  discard();

  /* 1. Quick Play: Worms2 under the frame; the drain loop ends. */
  wmm_engine = 0;
  wmm_paints = wmm_erases = wmm_ncpaints = 0;
  int cx = GetSystemMetrics(16 /* SM_CXFULLSCREEN */), cy = GetSystemMetrics(17 /* SM_CYFULLSCREEN */);
  HWND worms2 = CreateWindowExA(0x40000 /* WS_EX_APPWINDOW */, "Worms2", "Worms2", WS_POPUP, -64, -64, cx + 128,
                                cy + 128, 0, 0, 0, 0);
  CHECK(worms2);
  ShowWindow(worms2, 1 /* SW_SHOWNORMAL */);
  UpdateWindow(worms2);
  SetActiveWindow(worms2);
  SetCapture(worms2);
  MSG msg;
  UINT drained = 0;
  while (drained < 1000 && PeekMessageA(&msg, 0, 0, 0, PM_REMOVE)) { /* wa.exe 48B1E1h */
    TranslateMessage(&msg);
    DispatchMessageA(&msg);
    drained++;
  }
  RECT w2;
  CHECK(GetWindowRect(worms2, &w2));
  printf("TRACE fx-wormsmatch Worms2 %ld,%ld-%ld,%ld under the WAGame frame: drain loop ended after %u messages, "
         "WM_PAINT=%u obscured=%u\n",
         (long)w2.left, (long)w2.top, (long)w2.right, (long)w2.bottom, drained, wmm_paints,
         (UINT)u32_display_obscured(u32_window(worms2)));
  CHECK(w2.left == -64 && w2.top == -64 && w2.right == cx + 64 && w2.bottom == cy + 64);
  CHECK(drained < 1000 && wmm_paints == 0 && u32_display_obscured(u32_window(worms2)));
  /* USER keeps the update region for the moment the window shows: nothing
   * was validated. fx-wormsmatch round 2: a program asking meanwhile gets
   * Windows' answer, the region clipped to the visible one: empty, nothing
   * to erase (GetUpdateRect FALSE and an empty rectangle, GetUpdateRgn
   * NULLREGION, no WM_ERASEBKGND for bErase). */
  CHECK(u32_window(worms2)->update.n);
  UINT erases = wmm_erases;
  RECT ur = {1, 2, 3, 4};
  CHECK(!GetUpdateRect(worms2, &ur, 1) && !ur.left && !ur.top && !ur.right && !ur.bottom);
  {
    /* block-scope prototypes: the dialogs harness includes this file before it declares them */
    extern HANDLE W32API GetModuleHandleA(const char *);
    extern void *W32API GetProcAddress(HANDLE, const char *);
    u32_gdi_ensure();
    HANDLE gdi = GetModuleHandleA("gdi32.dll");
    HANDLE(W32API * rect_rgn)(int, int, int, int) = gdi ? GetProcAddress(gdi, "CreateRectRgn") : 0;
    HANDLE rgn = rect_rgn ? rect_rgn(0, 0, 9, 9) : 0;
    RECT left[4];
    CHECK(rgn && u32_gdi && u32_gdi->region_rects && u32_gdi->region_rects(rgn, left, 4) == 1);
    CHECK(GetUpdateRgn(worms2, rgn, 1) == 1 /* NULLREGION */);
    CHECK(u32_gdi->region_rects(rgn, left, 4) == 0);
    const struct u32_graphics *gr = u32_graphics();
    if (gr && gr->delete_object)
      gr->delete_object(U32_PTR(rgn));
  }
  CHECK(wmm_erases == erases && u32_window(worms2)->update.n);
  puts("PASS fx-wormsmatch GetUpdateRect/GetUpdateRgn of a covered window: empty (FALSE, NULLREGION), nothing "
       "erased, USER's pending region kept for the uncovering");
  /* The engine starts (48C16Ah) and draws through DirectDraw; still no
   * WM_PAINT while the window is covered. */
  wmm_engine = 1;
  CHECK(!PeekMessageA(&msg, 0, 0, 0, PM_NOREMOVE));
  CHECK(wmm_paints == 0);

  /* 1b. Uncovered (the frame and the screen hidden), the window paints: one
   * WM_PAINT, validated by DefWindowProc, and the queue is empty again. */
  ShowWindow(screen, 0);
  ShowWindow(frame, 0);
  CHECK(!u32_display_obscured(u32_window(worms2)));
  drained = 0;
  while (drained < 1000 && PeekMessageA(&msg, 0, 0, 0, PM_REMOVE)) {
    TranslateMessage(&msg);
    DispatchMessageA(&msg);
    drained++;
  }
  printf("TRACE fx-wormsmatch Worms2 uncovered with its engine running: WM_PAINT=%u, loop ended after %u messages\n",
         wmm_paints, drained);
  CHECK(wmm_paints == 1 && drained < 1000 && !GetUpdateRect(worms2, 0, 0));

  /* 1c. A window that answers WM_PAINT without validating while nothing
   * covers it gets WM_PAINT again and again, as on Windows; the 256th in a
   * row writes one paint-unvalidated record. */
  wmm_engine = 0;
  wmm_paints = 0;
  InvalidateRect(worms2, 0, 1);
  for (drained = 0; drained < 300 && PeekMessageA(&msg, 0, 0, 0, PM_REMOVE); drained++) {
    TranslateMessage(&msg);
    DispatchMessageA(&msg);
  }
  printf("TRACE fx-wormsmatch unvalidated WM_PAINT in view: %u of %u messages, record after 256\n", wmm_paints,
         drained);
  CHECK(drained == 300 && wmm_paints == 300 && u32_window(worms2)->paint_repeats == 300);
  /* Covered again, the loop ends at once (the update region stays). */
  ShowWindow(frame, 4 /* SW_SHOWNOACTIVATE */);
  CHECK(u32_display_obscured(u32_window(worms2)));
  for (drained = 0; drained < 1000 && PeekMessageA(&msg, 0, 0, 0, PM_REMOVE); drained++)
    DispatchMessageA(&msg);
  CHECK(drained < 1000 && wmm_paints == 300 && u32_window(worms2)->update.n && !GetUpdateRect(worms2, 0, 0));
  wmm_engine = 1;
  ReleaseCapture();
  CHECK(DestroyWindow(worms2));
  discard();

  /* 2. The front end between two screens: the frame disabled by the modal
   * loop, the next screen created hidden (MLF_SHOWONIDLE), T17 under the
   * frame; the pointer moves over the frame. Each pointer event used to be
   * answered by a window-server tree read (WindowFromPoint's look at other
   * processes' windows): the frame is disabled, so the local search lands
   * on T17, which is not the foreground window. */
  ShowWindow(frame, 4);
  EnableWindow(frame, 0);
  HWND next = CreateDialogIndirectParamA(0, (const DLGTEMPLATE *)single, frame, wmm_dialog_proc, 0);
  CHECK(next && !IsWindowVisible(next));
  discard();
  struct u32_window *fw = u32_window(frame);
  UINT before = exchanges, asked = wmm_window_at_sent();
  for (UINT k = 0; k < 20; k++)
    wmm_pointer(fw, CIUKI_INPUT_MOTION, 0, 10 + (int)k * 7, 300, GetTickCount());
  u32_pump();
  UINT moves = 0;
  POINT last = {0, 0};
  HWND target = 0;
  while (PeekMessageA(&msg, 0, 0, 0, PM_REMOVE)) {
    if (msg.message == WM_MOUSEMOVE) {
      moves++;
      last = (POINT){(int16_t)(msg.lParam & 0xffff), (int16_t)(msg.lParam >> 16)};
      target = msg.hwnd;
    }
    DispatchMessageA(&msg);
  }
  printf("TRACE fx-wormsmatch 20 pointer motions over the disabled frame: %u window-server exchanges, %u "
         "DESK_V3_WINDOW_AT, %u WM_MOUSEMOVE to %s at %ld,%ld\n",
         exchanges - before, wmm_window_at_sent() - asked, moves, target == t17 ? "T17" : "?", (long)last.x,
         (long)last.y);
  CHECK(exchanges == before && wmm_window_at_sent() == asked);
  /* 3. Motion that arrives faster than the program retrieves it is one
   * WM_MOUSEMOVE with the newest position (Windows, Wine merge_mousemove). */
  CHECK(moves == 1 && target == t17 && last.x == 10 + 19 * 7 && last.y == 300);
  /* Input order is kept: a press or release between motions is never
   * merged over. */
  DWORD now = GetTickCount();
  wmm_pointer(fw, CIUKI_INPUT_MOTION, 0, 50, 60, now);
  wmm_pointer(fw, CIUKI_INPUT_BUTTON, 1, 1, 0, now);
  wmm_pointer(fw, CIUKI_INPUT_MOTION, 0, 51, 60, now);
  wmm_pointer(fw, CIUKI_INPUT_MOTION, 0, 52, 61, now);
  wmm_pointer(fw, CIUKI_INPUT_BUTTON, 1, 0, 0, now);
  wmm_pointer(fw, CIUKI_INPUT_MOTION, 0, 53, 62, now);
  u32_pump();
  UINT seq[8], n = 0;
  LPARAM where[8];
  while (n < 8 && PeekMessageA(&msg, 0, 0, 0, PM_REMOVE)) {
    if (msg.message == WM_MOUSEMOVE || msg.message == WM_LBUTTONDOWN || msg.message == WM_LBUTTONUP) {
      seq[n] = msg.message;
      where[n++] = msg.lParam;
    }
    DispatchMessageA(&msg);
  }
  printf("TRACE fx-wormsmatch move, press, move, move, release, move: %u messages:", n);
  for (UINT i = 0; i < n; i++)
    printf(" %x@%u,%u", seq[i], (UINT)(where[i] & 0xffff), (UINT)(where[i] >> 16));
  printf("\n");
  CHECK(n == 5 && seq[0] == WM_MOUSEMOVE && seq[1] == WM_LBUTTONDOWN && seq[2] == WM_MOUSEMOVE &&
        seq[3] == WM_LBUTTONUP && seq[4] == WM_MOUSEMOVE);
  CHECK((where[2] & 0xffff) == 52 && (where[2] >> 16) == 61 && (where[4] & 0xffff) == 53);
  /* Public WindowFromPoint under the lease: answered from this process's
   * windows (the leased screen shows nothing else). */
  before = exchanges;
  for (UINT k = 0; k < 10; k++) {
    POINT p = {20 + (LONG)k * 13, 100};
    CHECK(WindowFromPoint(p) == t17);
  }
  CHECK(exchanges == before);

  /* 4. MLF_SHOWONIDLE while the mouse moves twice per loop pass: the next
   * screen shows at its first idle check and the renderer keeps drawing
   * (the trial: hidden 7 s, no frame while the mouse moved). */
  wmm_pointer(fw, CIUKI_INPUT_MOTION, 0, 90, 200, GetTickCount()); /* the mouse is already moving */
  UINT frames = 0, dispatched = 0, shown = wmm_modal_moving(next, fw, 3, 60, &frames, &dispatched);
  printf("TRACE fx-wormsmatch hidden screen while the mouse moves (3 motions a frame): shown at pass %u "
         "(0 = never), %u frames, %u WM_MOUSEMOVE dispatched\n",
         shown, frames, dispatched);
  CHECK(shown == 2 && IsWindowVisible(next) && frames == 30 && dispatched == 30);

  /* 5. A click's way from the device to the program, one record per button
   * message removed (desk_ms: device to USER's queue; queue_ms: in the
   * queue). */
  EnableWindow(frame, 1);
  CHECK(DestroyWindow(next));
  discard();
  now = GetTickCount();
  wmm_pointer(fw, CIUKI_INPUT_BUTTON, 1, 1, 0, now - 40);
  ui_kernel_pause(25);
  u32_pump();
  ui_kernel_pause(30);
  UINT clicks = 0;
  while (PeekMessageA(&msg, 0, 0, 0, PM_REMOVE)) {
    clicks += msg.message == WM_LBUTTONDOWN;
    DispatchMessageA(&msg);
  }
  wmm_pointer(fw, CIUKI_INPUT_BUTTON, 1, 0, 0, GetTickCount());
  discard();
  CHECK(clicks == 1);

  CHECK(DestroyWindow(screen));
  CHECK(DestroyWindow(t17));
  host_ddraw_worms_end(dd);
  /* 6. The front end's presentation (DirectX2D: back buffer, Flip, palette
   * steps, GDI text on the back buffer, one front-buffer write): one
   * [ddraw] lease-frames record every 2 s of frames.
   * fx-wormsmatch round 2: on the trial machine's indexed scanout (mode 257,
   * path=native-dac) a palette step is a DAC load and no frame: every frame
   * is a Flip's or the front-buffer write's. Before, each step also sent a
   * whole frame of the current front (frames = flips + palette steps). On
   * a scanout that converts the indices the step still needs that frame. */
  DWORD sums[2][7] = {{0}};
  for (UINT indexed = 0; indexed < 2; indexed++) {
    lease_indexed = indexed;
    DWORD flips = host_ddraw_worms_frames((uintptr_t)frame, 150, sums[indexed]);
    const DWORD *s = sums[indexed];
    printf("TRACE fx-wormsmatch DirectX2D presentation, %s scanout: records=%u flips=%u frames=%u palette_sets=%u "
           "dac_loads=%u front_locks=%u ticks=%u\n",
           indexed ? "indexed" : "converting", s[0], s[1], s[2], s[3], s[4], s[5], s[6]);
    CHECK(flips == 150 && s[1] == 150 && s[0] >= 2);
    CHECK(s[3] == 150 / 4 + 1 + 2 && s[4] == s[3]); /* every step (and SetPalette) loaded once */
    if (indexed)
      CHECK(s[2] == s[1] + s[5]); /* no frame for a palette step */
    else
      CHECK(s[2] == s[1] + s[4] + s[5]); /* each load shown by a whole frame */
  }
  lease_indexed = 0;
  CHECK(DestroyWindow(frame));
  discard();
  display_override[0] = display_override[1] = display_override[2] = 0;
  CHECK(UnregisterClassA("Worms2", 0));
  CHECK(UnregisterClassA(t.lpszClassName, 0));
  CHECK(UnregisterClassA(c.lpszClassName, 0));
  puts("PASS fx-wormsmatch Worms Armageddon match: no WM_PAINT for the game window under its frame (the drain loop "
       "ends), unvalidated WM_PAINT recorded, pointer events without window-server exchanges, WM_MOUSEMOVE merged "
       "in order, the hidden screen shown while the mouse moves, click delay recorded");
}
