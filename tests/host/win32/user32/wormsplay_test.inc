/* fx-wormsplay (trial upd12q, boot 70, pid 62): Worms Armageddon's front
 * end on the production USER, gdi32 and DirectDraw of this tree.
 *
 * wa.exe creates its WAGame frame (484200h: CreateEx(WS_EX_TOPMOST, ...,
 * WS_POPUP | WS_VISIBLE, the desktop window's rectangle)); DirectX2D.dll
 * takes DirectDraw's exclusive level on it and sets 640x480x8. Every
 * front-end screen is an MFC dialog run by Team17's DXMfc.dll:
 * CDXDialog::DoModal (1000F61Eh) disables the owner, CreateDialogIndirect,
 * then CDXDialog::RunModalLoop (1000F476h), which shows the dialog only when
 * PeekMessage(NULL, 0, 0, PM_NOREMOVE) finds the queue empty (MFC 4.2
 * MLF_SHOWONIDLE) and calls OnIdle (one rendered frame) on every pass. Each
 * dialog centres itself on its owner with MFC 4.2 CWnd::CenterWindow (the
 * owner's window rectangle, clamped to SPI_GETWORKAREA). A front-end button
 * ends the dialog with CDialog::EndDialog: EndModalLoop (PostMessage WM_NULL)
 * and ::EndDialog; DoModal then hides the dialog (SetWindowPos 0x97),
 * enables the owner, activates it and destroys the dialog.
 *
 * The trial showed: the intro dialog at -80,-77, the menus at -5,-3 (the
 * WAGame frame kept 1024x768 under the 640x480 lease); the single-player
 * dialog created after the main menu's EndDialog(24) never shown; the
 * desktop's close then destroyed the disabled WAGame frame and wa.exe called
 * through the deleted frame object (crash at 6FD1019Ah). */
static UINT wp_closes, wp_sizes, wp_size_lp, wp_commands, wp_ended, wp_entered;
static LRESULT W32API wp_frame_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  if (m == WM_SIZE) {
    wp_sizes++;
    wp_size_lp = (UINT)lp;
  }
  if (m == WM_CLOSE) { /* MFC CFrameWnd::OnClose: the frame destroys itself */
    wp_closes++;
    DestroyWindow(h);
    return 0;
  }
  return DefWindowProcA(h, m, wp, lp);
}
/* MFC 4.2 wincore.cpp CWnd::CenterWindow for a top-level window. */
static void wp_center(HWND dlg) {
  HWND owner = GetWindow(dlg, 4 /* GW_OWNER */);
  RECT d, area, c;
  GetWindowRect(dlg, &d);
  CHECK(SystemParametersInfoA(48 /* SPI_GETWORKAREA */, 0, &area, 0));
  if (owner && (GetWindowLongA(owner, GWL_STYLE) & WS_VISIBLE) && !(GetWindowLongA(owner, GWL_STYLE) & WS_MINIMIZE))
    GetWindowRect(owner, &c);
  else
    c = area;
  LONG w = d.right - d.left, h = d.bottom - d.top;
  LONG x = (c.left + c.right) / 2 - w / 2, y = (c.top + c.bottom) / 2 - h / 2;
  if (x < area.left)
    x = area.left;
  else if (x + w > area.right)
    x = area.right - w;
  if (y < area.top)
    y = area.top;
  else if (y + h > area.bottom)
    y = area.bottom - h;
  SetWindowPos(dlg, 0, x, y, -1, -1, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
}
static intptr_t W32API wp_dialog_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  (void)lp;
  if (m == WM_INITDIALOG) {
    wp_center(h);
    return 1;
  }
  if (m == WM_DRAWITEM)
    return 1;
  if (m == WM_COMMAND && (wp & 0xffff) >= 1000 && (wp & 0xffff) <= 1005 && !(wp >> 16)) {
    wp_commands++;
    /* CDialog::EndDialog: EndModalLoop (WF_CONTINUEMODAL off, WM_NULL), then
     * ::EndDialog. */
    wp_ended = 1;
    PostMessageA(h, WM_NULL, 0, 0);
    EndDialog(h, 24);
    return 1;
  }
  return 0;
}
/* A WS_POPUP dialog template (DS_SETFONT | DS_3DLOOK) of CX x CY dialog
 * units at 0,0 with N owner-drawn buttons (ids 1000...) and one static. */
static UINT wp_template(uint8_t *t, UINT cap, DWORD style, UINT cx, UINT cy, UINT buttons) {
  size_t at = 0;
#define WP_W16(v) do { w32_put16(t + at, (uint16_t)(v)); at += 2; } while (0)
#define WP_W32(v) do { w32_put32(t + at, (uint32_t)(v)); at += 4; } while (0)
#define WP_STR(s) do { for (const char *q = (s); ; q++) { WP_W16(*q); if (!*q) break; } } while (0)
#define WP_ALIGN() do { while (at & 3) t[at++] = 0; } while (0)
  WP_W32(style); WP_W32(0); WP_W16(buttons + 1); WP_W16(0); WP_W16(0); WP_W16(cx); WP_W16(cy);
  WP_W16(0); WP_W16(0); WP_W16(0); WP_W16(8); WP_STR("MS Sans Serif");
  for (UINT i = 0; i < buttons; i++) {
    WP_ALIGN();
    WP_W32(0x5001000bu); WP_W32(0); WP_W16(40 + (i % 2) * 165); WP_W16(70 + (i / 2) * 100); WP_W16(160);
    WP_W16(92); WP_W16(1000 + i); WP_W16(0xffff); WP_W16(0x80); WP_STR("(1) item"); WP_W16(0);
  }
  WP_ALIGN();
  WP_W32(0x50000000u); WP_W32(0); WP_W16(0); WP_W16(0); WP_W16(10); WP_W16(10); WP_W16(1100);
  WP_W16(0xffff); WP_W16(0x82); WP_STR(""); WP_W16(0);
#undef WP_W16
#undef WP_W32
#undef WP_STR
#undef WP_ALIGN
  CHECK(at <= cap);
  return (UINT)at;
}
/* What CDXApp's per-frame renderer asks about the windows it draws: their
 * visibility and rectangles (the controls of screens already closed
 * included, as a list kept across screens would). */
static HWND wp_registered[16], wp_current;
static UINT wp_registered_count, wp_idle_passes;
static void wp_on_idle(void) {
  POINT p;
  GetCursorPos(&p);
  /* wa.exe 4113D0h: when CDxPalette::StepFade reports the fade-in done,
   * SendMessage(m_hWnd, 0BFFEh) once and CWnd::EnableWindow(TRUE) (MFC42
   * ordinal 2642): the main menu's template is WS_DISABLED until then. */
  if (wp_current && IsWindow(wp_current) && !GetPropA(wp_current, "fx-wormsplay faded")) {
    SetPropA(wp_current, "fx-wormsplay faded", (HANDLE)1);
    SendMessageA(wp_current, 0xbffe, 0, 0);
    EnableWindow(wp_current, 1);
  }
  for (UINT i = 0; i < wp_registered_count; i++) {
    RECT r;
    if (IsWindow(wp_registered[i]) && IsWindowVisible(wp_registered[i]))
      GetWindowRect(wp_registered[i], &r);
  }
  wp_idle_passes++;
}
static void wp_click(HWND dlg, HWND button) {
  struct u32_window *w = u32_window(dlg);
  RECT b, d;
  CHECK(w && GetWindowRect(button, &b) && GetWindowRect(dlg, &d));
  POINT so = u32_surface_origin(w);
  UINT x = (UINT)((b.left + b.right) / 2 - so.x), y = (UINT)((b.top + b.bottom) / 2 - so.y);
  UINT motion[10] = {0, 0, 0, CIUKI_INPUT_MOTION, 0, 0, 0, x, y, 0};
  UINT down[10] = {0, 0, 0, CIUKI_INPUT_BUTTON, 0, 0, 1, 1, 0, 0};
  UINT up[10] = {0, 0, 0, CIUKI_INPUT_BUTTON, 0, 0, 1, 0, 0, 0};
  event(w, DESK_MOTION, motion, 10);
  event(w, DESK_BUTTON, down, 10);
  event(w, DESK_BUTTON, up, 10);
}
/* CDXDialog::DoModal + RunModalLoop (1000F61Eh, 1000F476h). CLICK_AT: the
 * idle pass after which the first button is clicked (0: never). Returns the
 * dialog's result, -2 when the pass limit ended it. */
static UINT wp_shown_at, wp_busy_messages[8], wp_busy_count;
static intptr_t wp_do_modal(const uint8_t *t, HWND owner, UINT click_at, UINT limit, HWND *out) {
  BOOL enabled_parent = 0;
  if (owner && IsWindowEnabled(owner)) {
    EnableWindow(owner, 0);
    enabled_parent = 1;
  }
  HWND dlg = CreateDialogIndirectParamA(0, (const DLGTEMPLATE *)t, owner, wp_dialog_proc, 0);
  CHECK(dlg);
  if (out)
    *out = dlg;
  wp_current = dlg;
  for (HWND c = GetWindow(dlg, 5 /* GW_CHILD */); c && wp_registered_count < 16; c = GetWindow(c, 2 /* GW_HWNDNEXT */))
    wp_registered[wp_registered_count++] = c;
  BOOL show_idle = !(GetWindowLongA(dlg, GWL_STYLE) & WS_VISIBLE);
  wp_shown_at = 0;
  wp_ended = 0;
  wp_busy_count = 0;
  UINT passes = 0;
  intptr_t result = -2;
  MSG msg;
  for (;;) {
    while (!PeekMessageA(&msg, 0, 0, 0, PM_NOREMOVE)) {
      if (show_idle) {
        ShowWindow(dlg, 1 /* SW_SHOWNORMAL */);
        UpdateWindow(dlg);
        show_idle = 0;
        wp_shown_at = passes + 1;
      }
      wp_on_idle();
      if (++passes == click_at)
        wp_click(dlg, GetDlgItem(dlg, 1000));
      if (passes >= limit)
        goto out;
      ui_kernel_pause(16);
    }
    do {
      if (!PeekMessageA(&msg, 0, 0, 0, PM_REMOVE))
        break;
      if (wp_busy_count < 8)
        wp_busy_messages[wp_busy_count++] = msg.message;
      TranslateMessage(&msg);
      DispatchMessageA(&msg);
      if (wp_ended) {
        result = 24;
        goto out;
      }
      wp_on_idle();
      if (++passes == click_at)
        wp_click(dlg, GetDlgItem(dlg, 1000));
      if (passes >= limit)
        goto out;
    } while (PeekMessageA(&msg, 0, 0, 0, PM_NOREMOVE));
  }
out:
  wp_current = 0;
  if (IsWindow(dlg))
    RemovePropA(dlg, "fx-wormsplay faded");
  if (IsWindow(dlg))
    SetWindowPos(dlg, 0, 0, 0, 0, 0, 0x97);
  if (enabled_parent && IsWindow(owner))
    EnableWindow(owner, 1);
  if (owner && IsWindow(owner) && GetActiveWindow() == dlg)
    SetActiveWindow(owner);
  if (IsWindow(dlg))
    DestroyWindow(dlg);
  return result;
}
/* No dialog shown at its first idle passes was ever reported. */
static BOOL wp_spurious_hidden(void) {
  for (UINT i = 0; i < U32_WINDOWS; i++)
    if (u32_windows[i].handle && u32_windows[i].hidden_reported && u32_windows[i].show_calls)
      return 1;
  return 0;
}
HOST_WEAK void *host_ddraw_worms(uintptr_t, RECT *);
HOST_WEAK void host_ddraw_worms_end(void *);
static void test_wormsplay(void) {
  CHECK(host_ddraw_worms && host_ddraw_worms_end);
  WNDCLASSA c = {0};
  c.lpfnWndProc = wp_frame_proc;
  c.lpszClassName = "fx-wormsplay WAGame";
  CHECK(RegisterClassA(&c));
  display_override[0] = 1024;
  display_override[1] = 768;
  display_override[2] = 32;
  HWND frame = CreateWindowExA(WS_EX_TOPMOST, "fx-wormsplay WAGame", "WAGame", WS_POPUP | WS_VISIBLE,
                               0, 0, 1024, 768, 0, 0, 0, 0);
  CHECK(frame);
  ValidateRect(frame, 0);
  UINT gain[2] = {1, 1};
  event(u32_window(frame), DESK_V3_ACTIVATE, gain, 2);
  u32_pump();
  discard();
  /* 1. SetDisplayMode leaves the cooperative window the size of the mode. */
  RECT after;
  wp_sizes = 0;
  void *dd = host_ddraw_worms((uintptr_t)frame, &after);
  display_override[0] = 640; /* the kernel's mode is now the lease's */
  display_override[1] = 480;
  display_override[2] = 8;
  printf("TRACE fx-wormsplay cooperative window after SetDisplayMode(640,480,8): %ld,%ld-%ld,%ld WM_SIZE=%u last=%ux%u\n",
         (long)after.left, (long)after.top, (long)after.right, (long)after.bottom, wp_sizes, wp_size_lp & 0xffff,
         wp_size_lp >> 16);
  CHECK(after.left == 0 && after.top == 0 && after.right == 640 && after.bottom == 480);
  CHECK(wp_sizes >= 1 && (wp_size_lp & 0xffff) == 640 && (wp_size_lp >> 16) == 480);
  /* 2. The work area of the leased screen is the whole screen (an earlier
   * case of this fixture set a program work area; Worms sets none). */
  void u32_host_work_area_reset(void);
  u32_host_work_area_reset();
  RECT area;
  CHECK(SystemParametersInfoA(48, 0, &area, 0));
  printf("TRACE fx-wormsplay work area under the lease: %ld,%ld-%ld,%ld\n", (long)area.left, (long)area.top,
         (long)area.right, (long)area.bottom);
  CHECK(area.left == 0 && area.top == 0 && area.right == 640 && area.bottom == 480);
  /* 3. The intro (template 315: 480x343 units, 720x557 pixels) and the main
   * menu (template 4939: 430x297 units, 645x483) centre at 0,0, where the
   * trial put them at -80,-77 and -5,-3. */
  static uint8_t intro[256], menu[1024], single[1024];
  wp_template(intro, sizeof(intro), 0x80000044u, 480, 343, 0);
  wp_template(menu, sizeof(menu), 0x80000044u | WS_DISABLED, 430, 297, 5);
  wp_template(single, sizeof(single), 0x80000044u, 430, 297, 5);
  HWND probe = CreateDialogIndirectParamA(0, (const DLGTEMPLATE *)intro, frame, wp_dialog_proc, 0);
  CHECK(probe);
  RECT r;
  GetWindowRect(probe, &r);
  printf("TRACE fx-wormsplay intro dialog centred on WAGame: %ld,%ld-%ld,%ld\n", (long)r.left, (long)r.top,
         (long)r.right, (long)r.bottom);
  CHECK(r.left == 0 && r.top == 0);
  CHECK(DestroyWindow(probe));
  /* 4. The main menu: shown at its first idle pass, a click ends it with
   * EndDialog(24); the next screen is shown at its first idle pass. */
  wp_registered_count = 0;
  HWND first = 0, second = 0;
  intptr_t result = wp_do_modal(menu, frame, 3, 400, &first);
  UINT menu_shown = wp_shown_at;
  printf("TRACE fx-wormsplay main menu: shown at pass %u, result %ld after %u commands\n", menu_shown, (long)result,
         wp_commands);
  CHECK(menu_shown >= 1 && menu_shown <= 3 && result == 24 && wp_commands == 1);
  CHECK(IsWindowEnabled(frame) && !IsWindow(first));
  /* The closed screen's controls answer as invalid windows without a
   * window-server round trip (runtime.c u32_handle_retired). */
  UINT rpc_before = exchanges, stale = 0;
  for (UINT i = 0; i < wp_registered_count; i++) {
    RECT rr;
    SetLastError(0);
    CHECK(!IsWindow(wp_registered[i]) && !IsWindowVisible(wp_registered[i]) && !GetWindowRect(wp_registered[i], &rr));
    stale++;
  }
  printf("TRACE fx-wormsplay %u controls of the closed main menu queried: %u window-server exchanges\n", stale,
         exchanges - rpc_before);
  CHECK(stale == 6 && exchanges == rpc_before);
  /* ... and the window server has no record of them either (USER freed each
   * one when it destroyed it): asked directly, every lookup fails. */
  for (UINT i = 0; i < wp_registered_count; i++) {
    struct w32r_reply rr;
    uint8_t record[sizeof(struct w32r_window) + W32R_NAME];
    CHECK(!u32_directory(W32R_WINDOW_GET, wp_registered[i], 0, 0, 0, "", 0, 0, &rr, record, sizeof(record)));
  }
  result = wp_do_modal(single, frame, 0, 120, &second);
  printf("TRACE fx-wormsplay single-player dialog: shown at pass %u (0 = never), busy messages %u:", wp_shown_at,
         wp_busy_count);
  for (UINT i = 0; i < wp_busy_count; i++)
    printf(" %04x", wp_busy_messages[i]);
  printf("\n");
  CHECK(wp_shown_at >= 1 && wp_shown_at <= 3 && IsWindowVisible(second) == 0 && result == -2);
  /* 6. A dialog that stays hidden while its thread keeps finding messages
   * in its idle checks is recorded once, 3 s after its creation, with what
   * USER saw (dialog.c u32_dialog_hidden_check). */
  HWND stuck = CreateDialogIndirectParamA(0, (const DLGTEMPLATE *)single, frame, wp_dialog_proc, 0);
  CHECK(stuck && !IsWindowVisible(stuck));
  MSG idle;
  for (UINT i = 0; i < 40; i++) {
    PostMessageA(frame, WM_USER + 77, 0, 0); /* a queue that is never empty at the check */
    CHECK(PeekMessageA(&idle, 0, 0, 0, PM_NOREMOVE));
    CHECK(PeekMessageA(&idle, 0, 0, 0, PM_REMOVE) && idle.message == WM_USER + 77);
    ui_kernel_pause(100);
  }
  CHECK(u32_window(stuck)->hidden_reported && !u32_window(stuck)->show_calls);
  CHECK(!wp_spurious_hidden());
  CHECK(DestroyWindow(stuck));
  discard();
  /* 5. A desktop close request to the frame while a modal dialog has
   * disabled it: SC_CLOSE is posted, DefWindowProc ignores it for a
   * disabled window (Wine 10.0 handle_sys_command), the frame survives and
   * the desktop is told the close was declined. */
  EnableWindow(frame, 0);
  struct u32_window *fw = u32_window(frame);
  UINT before = outgoing_count, wire = fw->wire;
  wp_closes = 0;
  event(fw, DESK_CLOSE_REQUEST, 0, 0);
  MSG msg;
  for (UINT i = 0; i < 100 && PeekMessageA(&msg, 0, 0, 0, 1); i++)
    DispatchMessageA(&msg);
  printf("TRACE fx-wormsplay close request to the disabled frame: WM_CLOSE=%u alive=%d declined=%u\n", wp_closes,
         IsWindow(frame), close_acks(before, wire));
  CHECK(!wp_closes && IsWindow(frame) && close_acks(before, wire) == 1);
  /* Enabled again, the same request closes it (the frame destroys itself). */
  EnableWindow(frame, 1);
  host_ddraw_worms_end(dd);
  event(u32_window(frame), DESK_CLOSE_REQUEST, 0, 0);
  for (UINT i = 0; i < 100 && PeekMessageA(&msg, 0, 0, 0, 1); i++)
    DispatchMessageA(&msg);
  CHECK(wp_closes == 1 && !IsWindow(frame));
  discard();
  display_override[0] = display_override[1] = display_override[2] = 0;
  CHECK(UnregisterClassA("fx-wormsplay WAGame", 0));
  puts("PASS fx-wormsplay Worms Armageddon front end: exclusive window sized to the mode, leased work area, dialogs at 0,0, menu then next screen shown at idle, disabled frame survives the desktop close");
}
