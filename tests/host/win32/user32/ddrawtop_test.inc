/* fx-ddrawtop: the DirectDraw exclusive full-screen window is topmost, as on
 * Windows. Production DirectDraw (sdk/win32/ddraw/native.c, device.c) on the
 * production USER of this fixture, step by step:
 *
 * Wine 10.0 dlls/ddraw/tests/ddraw7.c test_window_style, the Windows
 * results (rows without todo_wine): SetCooperativeLevel(DDSCL_EXCLUSIVE |
 * DDSCL_FULLSCREEN) gives the foreground window WS_EX_TOPMOST; with
 * DDSCL_NOWINDOWCHANGES, or with another window in the foreground, the
 * extended style stays; the deactivation minimises it and keeps the bit;
 * NORMAL | NOWINDOWCHANGES keeps it, NORMAL from exclusive removes it; a
 * ~1.5 s timer gives the bit back when the program removed it (Wine 10.0
 * wined3d swapchain.c topmost_timer_proc). Then the class audit of the
 * directive: Storm's owned dialogs (StarCraft, Warcraft II), MessageBox
 * owned, unowned and MB_TOPMOST, an unowned window created later, Alt+Tab
 * and the taskbar button (the lease's revoke and regrant), the Half-Life
 * hidden launcher and engine window, Worms Armageddon's WS_EX_TOPMOST frame.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
HOST_WEAK void *host_ddraw_object(void);
HOST_WEAK DWORD host_ddraw_coop(void *, uintptr_t, DWORD);
HOST_WEAK DWORD host_ddraw_mode(void *, DWORD, DWORD, DWORD);
HOST_WEAK void host_ddraw_free(void *);
#define DDT_FULL 0x11u   /* DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN */
#define DDT_NOWC 0x4u    /* DDSCL_NOWINDOWCHANGES */
#define DDT_NORMAL 0x8u  /* DDSCL_NORMAL */
static BOOL ddt_topmost(HWND h) { return (GetWindowLongA(h, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0; }
/* EnumWindows' order is the z-order, top first. */
static HWND ddt_order[64];
static UINT ddt_count;
static BOOL W32API ddt_enum(HWND h, LPARAM unused) {
  (void)unused;
  if (ddt_count < 64) ddt_order[ddt_count++] = h;
  return 1;
}
static BOOL ddt_above(HWND a, HWND b) {
  ddt_count = 0;
  CHECK(EnumWindows(ddt_enum, 0));
  UINT ia = 99, ib = 99;
  for (UINT i = 0; i < ddt_count; i++) {
    if (ddt_order[i] == a) ia = i;
    if (ddt_order[i] == b) ib = i;
  }
  CHECK(ia < 99 && ib < 99);
  /* The presenter's rule (display.c stacked_above) agrees with EnumWindows. */
  struct u32_window *x = u32_window(a), *y = u32_window(b);
  BOOL owner = 0, owned = 0;
  UINT depth = 0;
  for (struct u32_window *o = u32_window(x->owner); o && depth < 16; o = u32_window(o->owner), depth++)
    if (o == y) owner = 1;
  depth = 0;
  for (struct u32_window *o = u32_window(y->owner); o && depth < 16; o = u32_window(o->owner), depth++)
    if (o == x) owned = 1;
  BOOL tx = !!(x->exstyle & WS_EX_TOPMOST), ty = !!(y->exstyle & WS_EX_TOPMOST);
  BOOL rule = owner ? 1 : owned ? 0 : (tx > ty || (tx == ty && x->z > y->z));
  CHECK(rule == (ia < ib));
  return ia < ib;
}
/* The last z-order request USER sent the desktop for H: its target
 * (DESK_V3_ORDER_TOPMOST, _NOTOPMOST, _TOP...) or ~0u when none was sent. */
static DWORD ddt_order_sent(HWND h) {
  struct u32_window *w = u32_window(h);
  CHECK(w);
  for (UINT i = outgoing_count; i-- > 0;)
    if (outgoing[i].data[1] == DESK_V3_WINDOW_ORDER && desk_get32(outgoing[i].data + 8) == w->wire &&
        (desk_get32(outgoing[i].data + 16) & DESK_V3_ORDER_Z))
      return desk_get32(outgoing[i].data + 20);
  return ~0u;
}
/* The ~1.5 s restore timer's turn: time passes, the program's loop
 * dispatches what is due. */
static void ddt_timer_turn(void) {
  ui_kernel_pause(1600);
  MSG m;
  for (UINT i = 0; i < 256 && PeekMessageA(&m, 0, 0, 0, 1); i++)
    DispatchMessageA(&m);
}
/* A MessageBox run inside the test: the CBT hook sees the box at its focus
 * (as instfocus_test.inc), records its band and order, and closes it. */
static HWND ddt_box, ddt_box_game;
static BOOL ddt_box_topmost, ddt_box_above, ddt_box_owner;
static intptr_t W32API ddt_cbt(int code, WPARAM wp, LPARAM lp) {
  (void)lp;
  if (code != 9 /* HCBT_SETFOCUS */ || ddt_box || !wp)
    return 0;
  HWND box = GetParent((HWND)wp);
  char klass[16] = "";
  if (box) GetClassNameA(box, klass, sizeof(klass));
  if (strcmp(klass, "#32770") || !GetDlgItem(box, 0xffff))
    return 0;
  ddt_box = box;
  ddt_box_topmost = ddt_topmost(box);
  ddt_box_above = ddt_above(box, ddt_box_game);
  ddt_box_owner = GetWindow(box, 4 /* GW_OWNER */) == ddt_box_game;
  CHECK(PostMessageA(box, WM_COMMAND, IDOK, 0));
  return 0;
}
static void ddt_message_box(HWND owner, HWND game, UINT type) {
  ddt_box = 0;
  ddt_box_game = game;
  HANDLE cbt = SetWindowsHookExA(5, ddt_cbt, 0, u32_tid());
  CHECK(cbt);
  int r = MessageBoxA(owner, "Unable to initialize the network provider.", "StarCraft", type);
  CHECK(UnhookWindowsHookEx(cbt));
  CHECK(r == IDOK && ddt_box && !IsWindow(ddt_box));
  discard();
}
static void test_ddrawtop(const struct seam_hooks *hooks) {
  CHECK(host_ddraw_object && host_ddraw_coop && host_ddraw_mode && host_ddraw_free);
  /* StarCraft / Warcraft II: the game's WS_POPUP frame and another
   * window of the program (a launcher, a Battle.net window). */
  HWND other = CreateWindowExA(0, "USER fixture", "Battle.net", WS_POPUP | WS_VISIBLE, 10, 10, 100, 100, 0, 0, 0, 0);
  HWND game = CreateWindowExA(0, "USER fixture", "Starcraft", WS_POPUP | WS_VISIBLE, 0, 0, 640, 480, 0, 0, 0, 0);
  CHECK(other && game);
  ValidateRect(other, 0);
  ValidateRect(game, 0);
  void *dd = host_ddraw_object();
  /* 1. Another window of the program is the foreground window (Windows:
   * window2 in the foreground): the extended style stays. */
  alttab_active(other);
  CHECK(!host_ddraw_coop(dd, (uintptr_t)game, DDT_FULL));
  CHECK(!ddt_topmost(game) && IsWindowVisible(game));
  CHECK(!host_ddraw_coop(dd, (uintptr_t)game, DDT_NORMAL));
  /* 2. NOWINDOWCHANGES: the foreground window keeps its style too. */
  alttab_active(game);
  CHECK(!host_ddraw_coop(dd, (uintptr_t)game, DDT_FULL | DDT_NOWC));
  CHECK(!ddt_topmost(game));
  /* 3. The foreground window becomes topmost, above the program's other
   * window, and the desktop is told (DESK_V3_ORDER_TOPMOST). */
  outgoing_count = 0;
  CHECK(!host_ddraw_coop(dd, (uintptr_t)game, DDT_FULL));
  CHECK(ddt_topmost(game) && ddt_above(game, other) && !ddt_topmost(other));
  CHECK(ddt_order_sent(game) == DESK_V3_ORDER_TOPMOST);
  /* 4. SetDisplayMode sizes it to the mode with HWND_TOP (Wine 10.0
   * ddraw.c device_parent_mode_changed): it stays in its band. */
  CHECK(!host_ddraw_mode(dd, 320, 200, 8));
  RECT r;
  CHECK(GetWindowRect(game, &r) && r.left == 0 && r.top == 0 && r.right == 320 && r.bottom == 200);
  CHECK(ddt_topmost(game) && ddt_above(game, other));
  /* 5. Storm's dialogs (SDlgDialogBox: owned popups of the game window)
   * are topmost above it (USER's owner rule, fx-hlmenu3). */
  HWND sdlg = CreateWindowExA(0, "USER fixture", "SDlgDialog", WS_POPUP | WS_VISIBLE, 0, 0, 320, 200, game, 0, 0, 0);
  CHECK(sdlg);
  ValidateRect(sdlg, 0);
  CHECK(ddt_topmost(sdlg) && ddt_above(sdlg, game));
  CHECK(DestroyWindow(sdlg));
  discard();
  /* 6. MessageBox owned by the game: topmost above it. Unowned: below it,
   * as on Windows. MB_TOPMOST: above it. */
  ddt_message_box(game, game, MB_OK);
  CHECK(ddt_box_owner && ddt_box_topmost && ddt_box_above);
  ddt_message_box(0, game, MB_OK);
  CHECK(!ddt_box_owner && !ddt_box_topmost && !ddt_box_above);
  ddt_message_box(0, game, MB_OK | MB_TOPMOST);
  CHECK(!ddt_box_owner && ddt_box_topmost && ddt_box_above);
  CHECK(ddt_topmost(game));
  /* 7. An unowned window created later goes below the topmost band. */
  HWND later = CreateWindowExA(0, "USER fixture", "unowned", WS_POPUP | WS_VISIBLE, 20, 20, 50, 50, 0, 0, 0, 0);
  CHECK(later);
  ValidateRect(later, 0);
  CHECK(!ddt_topmost(later) && ddt_above(game, later) && ddt_above(later, other));
  CHECK(DestroyWindow(later));
  discard();
  /* 8. Alt+Tab and the taskbar button through the fixture desktop: the
   * revoke minimises it with the bit kept (Windows: WS_MINIMIZE and
   * WS_EX_TOPMOST after SetForegroundWindow(GetDesktopWindow())); the
   * regrant restores it, activated, still topmost. */
  alttab_dd = game;
  alttab_client = (RECT){0, 0, 320, 200};
  alttab_mode[0] = 320, alttab_mode[1] = 200, alttab_mode[2] = 8;
  hooks->alttab_leave(0);
  CHECK(IsIconic(game) && ddt_topmost(game));
  hooks->alttab_back(0);
  CHECK(!IsIconic(game) && IsWindowVisible(game) && GetForegroundWindow() == game);
  CHECK(ddt_topmost(game) && ddt_above(game, other));
  alttab_dd = 0;
  /* 9. The restore timer: the program takes the bit away after entering
   * the exclusive level; the timer gives it back (once). */
  CHECK(!host_ddraw_coop(dd, (uintptr_t)game, DDT_FULL));
  CHECK(SetWindowPos(game, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOMOVE | SWP_NOACTIVATE));
  CHECK(!ddt_topmost(game));
  ddt_timer_turn();
  CHECK(ddt_topmost(game));
  CHECK(SetWindowPos(game, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOMOVE | SWP_NOACTIVATE));
  ddt_timer_turn();
  CHECK(!ddt_topmost(game)); /* one-shot: killed by its own turn */
  /* 10. DDSCL_NORMAL: with NOWINDOWCHANGES the bit stays, and a second
   * NORMAL (already normal) keeps it; NORMAL from exclusive removes it,
   * with the windows it owns, and the timer ends with it. */
  CHECK(!host_ddraw_coop(dd, (uintptr_t)game, DDT_FULL));
  CHECK(ddt_topmost(game));
  CHECK(!host_ddraw_coop(dd, (uintptr_t)game, DDT_NORMAL | DDT_NOWC));
  CHECK(ddt_topmost(game));
  CHECK(!host_ddraw_coop(dd, (uintptr_t)game, DDT_NORMAL));
  CHECK(ddt_topmost(game));
  CHECK(!host_ddraw_coop(dd, (uintptr_t)game, DDT_FULL));
  sdlg = CreateWindowExA(0, "USER fixture", "SDlgDialog", WS_POPUP | WS_VISIBLE, 0, 0, 100, 100, game, 0, 0, 0);
  CHECK(sdlg && ddt_topmost(sdlg));
  ValidateRect(sdlg, 0);
  outgoing_count = 0;
  CHECK(!host_ddraw_coop(dd, (uintptr_t)game, DDT_NORMAL));
  CHECK(!ddt_topmost(game) && !ddt_topmost(sdlg) && ddt_above(sdlg, game));
  CHECK(ddt_order_sent(game) == DESK_V3_ORDER_NOTOPMOST);
  ddt_timer_turn();
  CHECK(!ddt_topmost(game));
  CHECK(DestroyWindow(sdlg));
  discard();
  /* 11. Release while exclusive leaves the bit (Wine 10.0 ddraw_destroy:
   * SetCooperativeLevel(NULL, DDSCL_NORMAL) names no window). */
  CHECK(!host_ddraw_coop(dd, (uintptr_t)game, DDT_FULL));
  CHECK(ddt_topmost(game));
  host_ddraw_free(dd);
  CHECK(ddt_topmost(game));
  CHECK(DestroyWindow(game) && DestroyWindow(other));
  discard();
  /* 12. Half-Life's shape: the exclusive level first on the hidden
   * launcher while the engine window is the foreground one (shown, left in
   * its band), then on the engine window (topmost); the launcher's timer
   * ends, its band stays. */
  HWND engine = CreateWindowExA(0, "USER fixture", "Half-Life", WS_POPUP | WS_VISIBLE, 0, 0, 640, 480, 0, 0, 0, 0);
  HWND launcher = CreateWindowExA(0, "USER fixture", "HalfLifeLauncher", WS_POPUP, 0, 0, 640, 480, 0, 0, 0, 0);
  CHECK(engine && launcher);
  ValidateRect(engine, 0);
  alttab_active(engine);
  dd = host_ddraw_object();
  CHECK(!host_ddraw_coop(dd, (uintptr_t)launcher, DDT_FULL));
  CHECK(IsWindowVisible(launcher) && !ddt_topmost(launcher) && GetForegroundWindow() == engine);
  CHECK(!host_ddraw_coop(dd, (uintptr_t)engine, DDT_FULL));
  CHECK(ddt_topmost(engine) && !ddt_topmost(launcher) && ddt_above(engine, launcher));
  CHECK(!host_ddraw_coop(dd, (uintptr_t)engine, DDT_NORMAL));
  CHECK(!ddt_topmost(engine));
  host_ddraw_free(dd);
  CHECK(DestroyWindow(launcher) && DestroyWindow(engine));
  discard();
  /* 13. Worms Armageddon: WAGame is created WS_EX_TOPMOST by the program;
   * the exclusive level keeps it so, its front-end screens (owned) stay
   * above it and Worms2 (unowned) below it. */
  HWND wagame = CreateWindowExA(WS_EX_TOPMOST, "USER fixture", "WAGame", WS_POPUP | WS_VISIBLE, 0, 0, 640, 480, 0, 0,
                                0, 0);
  CHECK(wagame);
  ValidateRect(wagame, 0);
  alttab_active(wagame);
  dd = host_ddraw_object();
  CHECK(!host_ddraw_coop(dd, (uintptr_t)wagame, DDT_FULL) && ddt_topmost(wagame));
  HWND screen = CreateWindowExA(0, "USER fixture", "front end", WS_POPUP | WS_VISIBLE, 0, 0, 640, 480, wagame, 0, 0, 0);
  HWND worms2 = CreateWindowExA(0, "USER fixture", "Worms2", WS_POPUP | WS_VISIBLE, -64, -64, 768, 576, 0, 0, 0, 0);
  CHECK(screen && worms2);
  ValidateRect(screen, 0);
  ValidateRect(worms2, 0);
  CHECK(ddt_topmost(screen) && ddt_above(screen, wagame) && ddt_above(wagame, worms2) && !ddt_topmost(worms2));
  host_ddraw_free(dd);
  CHECK(DestroyWindow(worms2) && DestroyWindow(screen) && DestroyWindow(wagame));
  discard();
  fflush(stdout);
  puts("PASS fx-ddrawtop DirectDraw exclusive window band: topmost as the foreground window (not with NOWINDOWCHANGES "
       "or another foreground window), kept by SetDisplayMode, Alt+Tab and the taskbar button, restored once by "
       "the 1.5 s timer, kept by NORMAL|NOWINDOWCHANGES and Release, removed by NORMAL with its owned windows; "
       "Storm dialogs and owned/MB_TOPMOST MessageBox above it, unowned MessageBox and windows below it; "
       "Half-Life launcher/engine and Worms WAGame/Worms2 orders");
}
/* fx-ddrawtop round 2 (lead decision 1): an unowned MessageBox(NULL) of a
 * program whose DirectDraw exclusive window holds the lease. USER keeps
 * Windows' order (the box below the WS_EX_TOPMOST game, round 1 step 6);
 * the desktop shows the foreground window of the leasing program in the
 * drawable's topmost band (apps/desktop/client.c stack_band). What the
 * screen shows must be what USER paints: the box gets WM_PAINT
 * (root_obscured), its paints are not clipped away by the game's GDI pixels
 * (uncovered) and it is composed above the game (gdi_compose, the primary
 * window and the placement ranks). Once the game is the foreground window
 * again the desktop puts the box below it: its paints stay off the screen.
 * FRAMES: the program presents its own frames (DirectDraw Blt/Flip), else
 * only GDI has drawn yet (the game's window is the RAM primary window). */
static BOOL ddt_scan_bytes(RECT r, DWORD bpp, uint8_t byte) {
  for (LONG y = r.top; y < r.bottom; y += 7)
    for (LONG x = r.left; x < r.right; x += 7)
      for (DWORD k = 0; k < bpp / 8; k++)
        if (gm_scanout[y * gm_scanout_pitch + x * (bpp / 8) + k] != byte) {
          printf("ddrawtop: scanout %ld,%ld byte %u is %02x, want %02x\n", (long)x, (long)y, (unsigned)k,
                 gm_scanout[y * gm_scanout_pitch + x * (bpp / 8) + k], byte);
          return 0;
        }
  return 1;
}
static BOOL ddt_scan_none(RECT r, uint32_t rgb) {
  uint32_t no = hl_pack(gm_scanout_bpp, rgb);
  for (LONG y = r.top; y < r.bottom; y += 3)
    for (LONG x = r.left; x < r.right; x += 3)
      if (gm_scan(x, y) == no) {
        printf("ddrawtop: scanout %ld,%ld shows %06x\n", (long)x, (long)y, (unsigned)rgb);
        return 0;
      }
  return 1;
}
static void ddt_present(const struct dd_lease *l, BOOL frames) {
  gm_settle();
  if (frames) w32_user_display_presented(l->token, l->generation);
  gm_settle();
}
/* The program presents (FRAMES) until USER sends no more GDI updates
 * (bounded); then, with FRAMES, the program's next frame is what the
 * kernel shows (0x77 bytes). */
static void ddt_idle(const struct dd_lease *l, BOOL frames) {
  UINT idle = 0;
  for (UINT i = 0; i < 16 && idle < 3; i++) {
    UINT before = gm_scanout_frames;
    ddt_present(l, frames);
    ui_kernel_pause(100);
    idle = gm_scanout_frames == before ? idle + 1 : 0;
  }
  CHECK(idle == 3);
  if (frames)
    memset(gm_scanout, 0x77, (size_t)l->pitch * 480);
}
static void ddt_box_run(DWORD bpp, BOOL frames) {
  gm_brush = host_gdi_proc("CreateSolidBrush");
  gm_delete = host_gdi_proc("DeleteObject");
  CHECK(gm_brush && gm_delete);
  WNDCLASSA wc = {0};
  wc.lpfnWndProc = gm_proc;
  wc.lpszClassName = "gamemenus page";
  RegisterClassA(&wc);
  /* The game's window: topmost (round 1: DirectDraw's exclusive level),
   * the foreground window, the lease holder; its class brush painted it. */
  HWND game = gm_window(WS_VISIBLE | WS_POPUP, 0, 0, 640, 480, 0, 0x102030);
  CHECK(SetWindowPos(game, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOMOVE | SWP_NOACTIVATE));
  u32_pump();
  alttab_active(game);
  struct dd_lease l;
  CHECK(w32_user_display_lease((uintptr_t)game, 640, 480, bpp, &l) == 0 && l.active && l.bpp == bpp);
  gm_scanout_pitch = l.pitch; gm_scanout_bpp = bpp; gm_scanout_w = 640; gm_scanout_h = 480;
  memset(gm_scanout, 0x5a, sizeof(gm_scanout));
  InvalidateRect(game, 0, 1);
  gm_settle(); ui_kernel_pause(300); gm_settle();
  CHECK(gm_scan_is((RECT){0, 0, 640, 480}, 0x102030));
  RECT above = {0, 0, 640, 140}, inside = {160, 140, 480, 340};
  ddt_idle(&l, frames);
  /* MessageBox(NULL, ...): an unowned, non-topmost popup, shown and
   * activated by the desktop (the foreground window). */
  HWND box = gm_window(WS_POPUP, 160, 140, 320, 200, 0, 0x383838);
  ShowWindow(box, 5 /* SW_SHOW */);
  u32_pump();
  alttab_active(box);
  struct u32_window *bw = u32_window(box);
  CHECK(bw);
  BOOL order = !ddt_topmost(box) && ddt_above(game, box); /* USER's order stays Windows' */
  ddt_present(&l, frames);
  BOOL painted = !u32_display_obscured(bw) && bw->surface.pixels &&
                 (w32_u32((uint8_t *)bw->surface.pixels + 20 * bw->surface.pitch + 20 * 4) & 0xffffffu) == 0x383838;
  BOOL shown = gm_scan_is(inside, 0x383838);
  /* Its appearance exposes the game's rectangle once (the game's rank among
   * the composed windows changed: placement_check, as before this change);
   * the program's next frame replaces it. */
  ddt_idle(&l, frames);
  /* The box repaints (its text changes): the new pixels reach the screen,
   * above the game, and nothing else does. */
  SetWindowLongA(box, GWL_USERDATA, (LONG)0x606060);
  InvalidateRect(box, 0, 1);
  ddt_present(&l, frames);
  BOOL repaint = gm_scan_is(inside, 0x606060);
  BOOL kept = frames ? ddt_scan_bytes(above, bpp, 0x77) : gm_scan_is(above, 0x102030);
  /* The game is the foreground window again: on the desktop and in USER
   * the box is below it; no paint of the box reaches the screen. */
  alttab_active(game);
  ddt_idle(&l, frames);
  BOOL covered = u32_display_obscured(bw);
  SetWindowLongA(box, GWL_USERDATA, (LONG)0x909090);
  InvalidateRect(box, 0, 1);
  RedrawWindow(box, 0, 0, 0x1 /* RDW_INVALIDATE */ | 0x100 /* RDW_UPDATENOW */); /* even a forced paint */
  ddt_present(&l, frames);
  BOOL below = ddt_scan_none(inside, 0x909090) &&
               (frames ? ddt_scan_bytes(above, bpp, 0x77) && ddt_scan_bytes(inside, bpp, 0x77)
                       : gm_scan_is(inside, 0x102030));
  printf("TRACE fx-ddrawtop round 2 unowned box %u bpp frames=%d: order=%d painted=%d shown=%d repaint=%d kept=%d "
         "covered=%d below=%d\n", (unsigned)bpp, frames, order, painted, shown, repaint, kept, covered, below);
  CHECK(order && painted && shown && kept && repaint && covered && below);
  CHECK(DestroyWindow(box));
  w32_user_display_release((uintptr_t)game);
  u32_flush_now();
  gm_scanout_pitch = 0;
  CHECK(DestroyWindow(game));
  discard();
  UnregisterClassA("gamemenus page", 0);
}
static void test_ddrawtop_box(void) {
  ddt_box_run(16, 1);
  ddt_box_run(32, 1);
  ddt_box_run(16, 0);
  puts("PASS fx-ddrawtop round 2 unowned MessageBox over the exclusive window: below the game in USER's order, "
       "painted, presented and repainted above it on the leased screen while it is the foreground window (as "
       "the desktop stacks it), off the screen again once the game is active (16/32 bpp, program frames and "
       "GDI only)");
}
/* fx-ddrawtop round 3 (lead decision 1): the OpenGL front before the first
 * GL frame (display.c gdi_gl_front) ranks windows in the composition order
 * as the other presenter paths do. Quake III (id Software's GPL release,
 * code/win32/win_glimp.c GLW_SetMode and GLW_CreateWindow) calls
 * ChangeDisplaySettings(CDS_FULLSCREEN), creates its full-screen window
 * with WS_EX_TOPMOST, selects the pixel format and presents its first frame
 * only later (GLimp_EndFrame); its console "Quake 3 Console"
 * (win_syscon.c Sys_CreateConsole, WS_POPUPWINDOW | WS_CAPTION |
 * WS_MINIMIZEBOX, no extended style) is shown again by Sys_ShowConsole(1)
 * from Sys_Error (win_main.c). While the console is not the foreground
 * window it is below the topmost GL window everywhere and USER keeps the
 * unrendered GL front (nothing reaches the screen). Once the desktop
 * activates it, it is the lease peer (round 2): the desktop shows it above
 * the GL window, so USER presents it there before any GL frame. */
static void ddt_glfront_run(DWORD bpp) {
  gm_brush = host_gdi_proc("CreateSolidBrush");
  gm_delete = host_gdi_proc("DeleteObject");
  CHECK(gm_brush && gm_delete);
  WNDCLASSA wc = {0};
  wc.lpfnWndProc = gm_proc;
  wc.lpszClassName = "gamemenus page";
  RegisterClassA(&wc);
  /* The GL window: full screen, WS_EX_TOPMOST, a pixel format selected,
   * the foreground window and the lease holder; no GL frame yet. */
  HWND game = gm_window(WS_VISIBLE | WS_POPUP, 0, 0, 640, 480, 0, 0x102030);
  CHECK(SetWindowPos(game, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOMOVE | SWP_NOACTIVATE));
  struct u32_window *gw = u32_window(game);
  CHECK(gw);
  gw->pixel_format = 1;
  u32_pump();
  alttab_active(game);
  struct dd_lease l;
  CHECK(w32_user_display_lease((uintptr_t)game, 640, 480, bpp, &l) == 0 && l.active && l.bpp == bpp);
  gm_scanout_pitch = l.pitch; gm_scanout_bpp = bpp; gm_scanout_w = 640; gm_scanout_h = 480;
  memset(gm_scanout, 0x5a, sizeof(gm_scanout));
  UINT frames = gm_scanout_frames;
  InvalidateRect(game, 0, 1);
  gm_settle(); ui_kernel_pause(300); gm_settle(); /* past the grace period */
  BOOL front = gm_scanout_frames == frames && ddt_scan_bytes((RECT){0, 0, 640, 480}, bpp, 0x5a);
  /* The console, shown without activation: below the topmost GL window in
   * USER's order and on the desktop; the GL front stays. */
  RECT inside = {50, 40, 590, 440};
  HWND console = gm_window(WS_POPUP, 50, 40, 540, 400, 0, 0x383838);
  ShowWindow(console, 4 /* SW_SHOWNOACTIVATE */);
  gm_settle(); ui_kernel_pause(300); gm_settle();
  BOOL inactive = GetForegroundWindow() == game && gm_scanout_frames == frames &&
                  ddt_scan_bytes((RECT){0, 0, 640, 480}, bpp, 0x5a);
  /* Sys_ShowConsole(1): the desktop activates it. USER's order is still
   * Windows' (below the GL window); the screen shows it, before any GL frame. */
  alttab_active(console);
  BOOL order = !ddt_topmost(console) && ddt_above(game, console);
  gm_settle(); ui_kernel_pause(300); gm_settle();
  struct u32_window *cw = u32_window(console);
  CHECK(cw);
  BOOL painted = !u32_display_obscured(cw);
  BOOL shown = gm_scanout_frames != frames && gm_scan_is(inside, 0x383838);
  /* Its next paint (a new line in the log) reaches the screen too. */
  SetWindowLongA(console, GWL_USERDATA, (LONG)0x606060);
  InvalidateRect(console, 0, 1);
  gm_settle();
  BOOL repaint = gm_scan_is(inside, 0x606060);
  printf("TRACE fx-ddrawtop round 3 GL front %u bpp: front=%d inactive=%d order=%d painted=%d shown=%d repaint=%d\n",
         (unsigned)bpp, front, inactive, order, painted, shown, repaint);
  CHECK(front && inactive && order && painted && shown && repaint);
  CHECK(DestroyWindow(console));
  w32_user_display_release((uintptr_t)game);
  u32_flush_now();
  gm_scanout_pitch = 0;
  CHECK(DestroyWindow(game));
  discard();
  UnregisterClassA("gamemenus page", 0);
}
static void test_ddrawtop_glfront(void) {
  ddt_glfront_run(16);
  ddt_glfront_run(32);
  puts("PASS fx-ddrawtop round 3 GL front before the first frame: a console below the topmost GL window keeps the "
       "unrendered GL front; activated (the lease peer the desktop shows above it), it is presented and repainted "
       "above the GL window before any GL frame (16/32 bpp)");
}
