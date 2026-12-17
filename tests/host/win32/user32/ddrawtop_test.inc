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
   * launcher while the engine window is the foreground one (left hidden, as
   * the first SetCooperativeLevel of Wine 10.0 ddraw7.c test_window_style
   * finds on Windows with window2 in the foreground; fx-hlreturn, it was
   * shown before), then on the engine window (topmost); the launcher's timer
   * ends, its band stays. */
  HWND engine = CreateWindowExA(0, "USER fixture", "Half-Life", WS_POPUP | WS_VISIBLE, 0, 0, 640, 480, 0, 0, 0, 0);
  HWND launcher = CreateWindowExA(0, "USER fixture", "HalfLifeLauncher", WS_POPUP, 0, 0, 640, 480, 0, 0, 0, 0);
  CHECK(engine && launcher);
  ValidateRect(engine, 0);
  alttab_active(engine);
  dd = host_ddraw_object();
  CHECK(!host_ddraw_coop(dd, (uintptr_t)launcher, DDT_FULL));
  CHECK(!IsWindowVisible(launcher) && !ddt_topmost(launcher) && GetForegroundWindow() == engine);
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
 * only GDI has drawn yet (the game's window is the RAM primary window).
 * Round 4 (review F2): the program's frame is drawn once; the box's show,
 * its activation and every later focus change must leave it on the screen
 * outside the box (no exposure of the game's whole rectangle). */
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
 * (bounded). Round 4 (review F2): the scanout is not refilled here, so what
 * USER composes over the program's frame stays visible to the checks. */
static void ddt_idle(const struct dd_lease *l, BOOL frames) {
  UINT idle = 0;
  for (UINT i = 0; i < 16 && idle < 3; i++) {
    UINT before = gm_scanout_frames;
    ddt_present(l, frames);
    ui_kernel_pause(100);
    idle = gm_scanout_frames == before ? idle + 1 : 0;
  }
  CHECK(idle == 3);
}
/* FRAMES: the program draws one frame of its own (0x77 bytes on the
 * screen); the kernel keeps it until USER composes over part of it. */
static void ddt_frame(const struct dd_lease *l, BOOL frames) {
  if (frames)
    memset(gm_scanout, 0x77, (size_t)l->pitch * 480);
}
/* The screen outside INSIDE still shows the picture behind the box: the
 * program's frame (FRAMES) or the window below's GDI pixels RGB. */
static BOOL ddt_outside(RECT inside, DWORD bpp, BOOL frames, uint32_t rgb) {
  RECT strip[4] = {{0, 0, 640, inside.top}, {0, inside.top, inside.left, inside.bottom},
                   {inside.right, inside.top, 640, inside.bottom}, {0, inside.bottom, 640, 480}};
  for (UINT i = 0; i < 4; i++)
    if (!IsRectEmpty(&strip[i]) && !(frames ? ddt_scan_bytes(strip[i], bpp, 0x77) : gm_scan_is(strip[i], rgb)))
      return 0;
  return 1;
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
  RECT inside = {160, 140, 480, 340};
  ddt_idle(&l, frames);
  ddt_frame(&l, frames);
  /* MessageBox(NULL, ...): an unowned, non-topmost popup, shown below the
   * topmost game, then activated by the desktop (the foreground window).
   * Round 4 (review F2): shown below the game, it uncovers nothing of the
   * game: the program's frame stays whole, with no new frame. */
  HWND box = gm_window(WS_POPUP, 160, 140, 320, 200, 0, 0x383838);
  ShowWindow(box, 5 /* SW_SHOW */);
  u32_pump();
  gm_settle();
  BOOL hidden = ddt_outside((RECT){0, 0, 0, 0}, bpp, frames, 0x102030);
  alttab_active(box);
  struct u32_window *bw = u32_window(box);
  CHECK(bw);
  BOOL order = !ddt_topmost(box) && ddt_above(game, box); /* USER's order stays Windows' */
  ddt_present(&l, frames);
  BOOL painted = !u32_display_obscured(bw) && bw->surface.pixels &&
                 (w32_u32((uint8_t *)bw->surface.pixels + 20 * bw->surface.pitch + 20 * 4) & 0xffffffu) == 0x383838;
  BOOL shown = gm_scan_is(inside, 0x383838);
  /* The game's picture stays around the box at its show (no exposure of
   * the game's rectangle), and once USER is idle. */
  BOOL kept = ddt_outside(inside, bpp, frames, 0x102030);
  ddt_idle(&l, frames);
  kept = kept && ddt_outside(inside, bpp, frames, 0x102030);
  /* The box repaints (its text changes): the new pixels reach the screen,
   * above the game, and nothing else does. */
  SetWindowLongA(box, GWL_USERDATA, (LONG)0x606060);
  InvalidateRect(box, 0, 1);
  ddt_present(&l, frames);
  BOOL repaint = gm_scan_is(inside, 0x606060);
  kept = kept && ddt_outside(inside, bpp, frames, 0x102030);
  /* The game is the foreground window again: on the desktop and in USER
   * the box is below it; no paint of the box reaches the screen. What the
   * box uncovered is the game's (its GDI pixels until its next frame, as
   * Windows repaints an uncovered region); the rest keeps the frame. */
  alttab_active(game);
  ddt_idle(&l, frames);
  BOOL covered = u32_display_obscured(bw);
  SetWindowLongA(box, GWL_USERDATA, (LONG)0x909090);
  InvalidateRect(box, 0, 1);
  RedrawWindow(box, 0, 0, 0x1 /* RDW_INVALIDATE */ | 0x100 /* RDW_UPDATENOW */); /* even a forced paint */
  ddt_present(&l, frames);
  BOOL below = ddt_scan_none(inside, 0x909090) && gm_scan_is(inside, 0x102030) &&
               ddt_outside(inside, bpp, frames, 0x102030);
  /* Every focus change: the box active again is shown again (its last
   * paint), the frame around it kept. */
  alttab_active(box);
  ddt_present(&l, frames);
  ddt_idle(&l, frames);
  BOOL again = !u32_display_obscured(bw) && gm_scan_is(inside, 0x909090) &&
               ddt_outside(inside, bpp, frames, 0x102030);
  printf("TRACE fx-ddrawtop round 2 unowned box %u bpp frames=%d: hidden=%d order=%d painted=%d shown=%d repaint=%d "
         "kept=%d covered=%d below=%d again=%d\n", (unsigned)bpp, frames, hidden, order, painted, shown, repaint, kept,
         covered, below, again);
  CHECK(hidden && order && painted && shown && kept && repaint && covered && below && again);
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
/* fx-ddrawtop round 4 (review F1): a box shown over one of the game's own
 * topmost windows. Storm's SDlg pages (StarCraft, Warcraft II menus) and
 * the Half-Life launcher's pages are 640x480 popups owned by the topmost
 * frame, so topmost above it (windows.c link_top, fx-hlmenu3). The desktop
 * (apps/desktop/client.c stack_band, leased state, a DESK_V3_TOPMOST
 * drawable) puts the focused window of the leasing program and every
 * topmost window of it in band 3, the last activated on top: an unowned
 * MessageBox(NULL) activated over the page is above the page on the
 * screen. USER must compose, clip and paint it there (display.c
 * compose_peer, root_obscured, uncovered; paint.c's DC clipping); once the
 * page is active again the box is below it. */
static void ddt_page_run(DWORD bpp, BOOL frames) {
  gm_brush = host_gdi_proc("CreateSolidBrush");
  gm_delete = host_gdi_proc("DeleteObject");
  CHECK(gm_brush && gm_delete);
  WNDCLASSA wc = {0};
  wc.lpfnWndProc = gm_proc;
  wc.lpszClassName = "gamemenus page";
  RegisterClassA(&wc);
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
  /* The page: owned by the game, so topmost above it; the active window. */
  HWND page = gm_window(WS_VISIBLE | WS_POPUP, 0, 0, 640, 480, game, 0x204060);
  u32_pump();
  alttab_active(page);
  ddt_idle(&l, frames);
  CHECK(ddt_topmost(page) && ddt_above(page, game));
  CHECK(gm_scan_is((RECT){0, 0, 640, 480}, 0x204060));
  ddt_frame(&l, frames);
  RECT inside = {160, 140, 480, 340};
  HWND box = gm_window(WS_POPUP, 160, 140, 320, 200, 0, 0x383838);
  ShowWindow(box, 5 /* SW_SHOW */);
  u32_pump();
  alttab_active(box);
  struct u32_window *bw = u32_window(box);
  CHECK(bw);
  /* USER's order stays Windows': below the page and the game. */
  BOOL order = !ddt_topmost(box) && ddt_above(page, box) && ddt_above(game, box);
  ddt_present(&l, frames);
  BOOL painted = !u32_display_obscured(bw) && bw->surface.pixels &&
                 (w32_u32((uint8_t *)bw->surface.pixels + 20 * bw->surface.pitch + 20 * 4) & 0xffffffu) == 0x383838;
  BOOL shown = gm_scan_is(inside, 0x383838);
  SetWindowLongA(box, GWL_USERDATA, (LONG)0x606060);
  InvalidateRect(box, 0, 1);
  ddt_present(&l, frames);
  ddt_idle(&l, frames);
  BOOL repaint = gm_scan_is(inside, 0x606060);
  BOOL kept = ddt_outside(inside, bpp, frames, 0x204060);
  /* The page is active again: the box is below it on the desktop and in
   * USER; what the box uncovered is the page's. */
  alttab_active(page);
  ddt_idle(&l, frames);
  BOOL covered = u32_display_obscured(bw);
  SetWindowLongA(box, GWL_USERDATA, (LONG)0x909090);
  InvalidateRect(box, 0, 1);
  RedrawWindow(box, 0, 0, 0x1 /* RDW_INVALIDATE */ | 0x100 /* RDW_UPDATENOW */);
  ddt_present(&l, frames);
  BOOL below = ddt_scan_none(inside, 0x909090) && gm_scan_is(inside, 0x204060) &&
               ddt_outside(inside, bpp, frames, 0x204060);
  printf("TRACE fx-ddrawtop round 4 box over the game's page %u bpp frames=%d: order=%d painted=%d shown=%d "
         "repaint=%d kept=%d covered=%d below=%d\n", (unsigned)bpp, frames, order, painted, shown, repaint, kept,
         covered, below);
  CHECK(order && painted && shown && repaint && kept && covered && below);
  CHECK(DestroyWindow(box));
  CHECK(DestroyWindow(page));
  w32_user_display_release((uintptr_t)game);
  u32_flush_now();
  gm_scanout_pitch = 0;
  CHECK(DestroyWindow(game));
  discard();
  UnregisterClassA("gamemenus page", 0);
}
static void test_ddrawtop_page(void) {
  ddt_page_run(16, 1);
  ddt_page_run(32, 1);
  ddt_page_run(16, 0);
  puts("PASS fx-ddrawtop round 4 unowned MessageBox over the game's owned topmost page: below the page in USER's "
       "order, painted, presented and repainted above it while it is the foreground window (as the desktop stacks "
       "it), below it again once the page is active (16/32 bpp, program frames and GDI only)");
}
/* fx-ddrawtop round 4, DirectDraw (review F4, F5, F6), on the production
 * native.c, device.c, objects.c and surface.c:
 * - F6: Wine 10.0 resets the device when the exclusive primary surface is
 *   created (dlls/ddraw/surface.c ddraw_surface_create ->
 *   wined3d_device_reset -> wined3d_swapchain_state_setup_fullscreen):
 *   HWND_TOPMOST again and the 1.5 s timer re-armed, unless the band was
 *   left alone at SetCooperativeLevel (NOWINDOWCHANGES). wined3d's Deus Ex
 *   comment: the bit removed after a resolution change comes back.
 * - F5: Release while exclusive ends the timer (Wine ddraw_destroy ->
 *   wined3d_swapchain_cleanup -> restore_from_fullscreen KillTimer) and
 *   keeps the bit.
 * - F4: under the ddraw-windowed shim DirectDraw changes no band. */
HOST_WEAK void *host_ddraw_primary(void *);
HOST_WEAK void host_ddraw_surface_free(void *);
HOST_WEAK void host_ddraw_windowed_shim(void *, int);
static void test_ddrawtop_round4(void) {
  CHECK(host_ddraw_object && host_ddraw_primary && host_ddraw_surface_free && host_ddraw_windowed_shim);
  HWND game = CreateWindowExA(0, "USER fixture", "Deus Ex", WS_POPUP | WS_VISIBLE, 0, 0, 640, 480, 0, 0, 0, 0);
  CHECK(game);
  ValidateRect(game, 0);
  alttab_active(game);
  void *dd = host_ddraw_object();
  /* F6. The exclusive level; the timer's turn passes with the bit set. */
  CHECK(!host_ddraw_coop(dd, (uintptr_t)game, DDT_FULL) && ddt_topmost(game));
  ddt_timer_turn();
  CHECK(!host_ddraw_mode(dd, 640, 480, 16));
  /* The program removes the bit after the resolution change: no timer is
   * armed any more, so it stays off ... */
  CHECK(SetWindowPos(game, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOMOVE | SWP_NOACTIVATE));
  ddt_timer_turn();
  CHECK(!ddt_topmost(game));
  /* ... until the exclusive primary surface is created: topmost again, and
   * the timer re-armed (a second removal is undone by it). */
  void *s = host_ddraw_primary(dd);
  CHECK(s);
  BOOL f6 = ddt_topmost(game);
  CHECK(SetWindowPos(game, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOMOVE | SWP_NOACTIVATE));
  ddt_timer_turn();
  f6 = f6 && ddt_topmost(game);
  host_ddraw_surface_free(s);
  /* NOWINDOWCHANGES: the primary leaves the band alone. */
  CHECK(!host_ddraw_coop(dd, (uintptr_t)game, DDT_NORMAL) && !ddt_topmost(game));
  CHECK(!host_ddraw_coop(dd, (uintptr_t)game, DDT_FULL | DDT_NOWC) && !ddt_topmost(game));
  CHECK(!host_ddraw_mode(dd, 640, 480, 16));
  s = host_ddraw_primary(dd);
  CHECK(s);
  ddt_timer_turn();
  BOOL f6_nowc = !ddt_topmost(game);
  host_ddraw_surface_free(s);
  /* F5. The exclusive level arms the timer; Release keeps the bit and ends
   * the timer: a later removal by the program stays. */
  CHECK(!host_ddraw_coop(dd, (uintptr_t)game, DDT_NORMAL));
  alttab_active(game);
  CHECK(!host_ddraw_coop(dd, (uintptr_t)game, DDT_FULL) && ddt_topmost(game));
  host_ddraw_free(dd);
  BOOL f5_kept = ddt_topmost(game);
  CHECK(SetWindowPos(game, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOMOVE | SWP_NOACTIVATE));
  ddt_timer_turn();
  BOOL f5 = !ddt_topmost(game);
  /* F4. The ddraw-windowed shim: the exclusive level leaves the band alone
   * (shown and active as before), no timer; NORMAL leaves the program's own
   * WS_EX_TOPMOST. */
  dd = host_ddraw_object();
  host_ddraw_windowed_shim(dd, 1);
  alttab_active(game);
  CHECK(!host_ddraw_coop(dd, (uintptr_t)game, DDT_FULL));
  BOOL f4 = !ddt_topmost(game) && IsWindowVisible(game) && GetForegroundWindow() == game;
  ddt_timer_turn();
  f4 = f4 && !ddt_topmost(game);
  CHECK(SetWindowPos(game, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOMOVE | SWP_NOACTIVATE));
  CHECK(!host_ddraw_coop(dd, (uintptr_t)game, DDT_NORMAL));
  f4 = f4 && ddt_topmost(game);
  host_ddraw_free(dd);
  printf("TRACE fx-ddrawtop round 4 ddraw: f6=%d f6_nowc=%d f5_kept=%d f5=%d f4=%d\n", f6, f6_nowc, f5_kept, f5, f4);
  CHECK(f6 && f6_nowc && f5_kept && f5 && f4);
  CHECK(DestroyWindow(game));
  discard();
  puts("PASS fx-ddrawtop round 4 DirectDraw: the exclusive primary's creation gives the bit back and re-arms the "
       "timer (not with NOWINDOWCHANGES), Release ends the timer and keeps the bit, the ddraw-windowed shim changes "
       "no band");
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
/* fx-ddrawtop round 5 (review 2, N1): the game's own topmost popups over its
 * foreground page. The Half-Life launcher and the Worms front end hold the
 * lease with a WS_EX_TOPMOST frame; their pages are owned by it, so topmost
 * above it (windows.c link_top), and the foreground window. A popup the page
 * shows without activation (controls.c's ComboLBox, shown with
 * SetWindowPos(HWND_TOPMOST, SWP_NOACTIVATE) and SW_SHOWNA; menu.c's popups;
 * tooltips) is above the page in USER's order and on the desktop (both in
 * band 3, ordered by stacking: apps/desktop/client.c stack_band). The page
 * is a topmost peer, so it is not lifted above them: the popup is visible.
 * KIND 0: a WS_EX_TOPMOST popup owned by the page, SW_SHOWNA; 1: a real
 * CBS_DROPDOWNLIST ComboBox dropped down (its ComboLBox is owned by the
 * combo child); 2: an unowned non-topmost box activated over the page (the
 * peer, lifted above the page) that shows a WS_EX_TOPMOST popup it owns:
 * the popup stays above its owner ("An owned window is always above its
 * owner in the z-order", Microsoft Learn, Window Features, Owned Windows);
 * 3: a WS_EX_TOPMOST popup owned by the game's frame (not by the page's
 * tree, e.g. a tooltip of the frame), SW_SHOWNA over the foreground page:
 * shown last, it is above the page on both sides. KIND 0 and 1 hold through
 * either half of the fix; 2 needs the owned-tree half, 3 the topmost-peer
 * half. */
static BOOL ddt_not_all(RECT r, uint32_t rgb) {
  uint32_t want = hl_pack(gm_scanout_bpp, rgb);
  for (LONG y = r.top; y < r.bottom; y += 3)
    for (LONG x = r.left; x < r.right; x += 3)
      if (gm_scan(x, y) != want)
        return 1;
  return 0;
}
static void ddt_popup_run(UINT kind) {
  gm_brush = host_gdi_proc("CreateSolidBrush");
  gm_delete = host_gdi_proc("DeleteObject");
  CHECK(gm_brush && gm_delete);
  WNDCLASSA wc = {0};
  wc.lpfnWndProc = gm_proc;
  wc.lpszClassName = "gamemenus page";
  RegisterClassA(&wc);
  HWND game = gm_window(WS_VISIBLE | WS_POPUP, 0, 0, 640, 480, 0, 0x102030);
  CHECK(SetWindowPos(game, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOMOVE | SWP_NOACTIVATE));
  u32_pump();
  alttab_active(game);
  struct dd_lease l;
  CHECK(w32_user_display_lease((uintptr_t)game, 640, 480, 16, &l) == 0 && l.active);
  gm_scanout_pitch = l.pitch; gm_scanout_bpp = 16; gm_scanout_w = 640; gm_scanout_h = 480;
  memset(gm_scanout, 0x5a, sizeof(gm_scanout));
  InvalidateRect(game, 0, 1);
  gm_settle(); ui_kernel_pause(300); gm_settle();
  HWND page = gm_window(WS_VISIBLE | WS_POPUP | WS_CLIPCHILDREN, 0, 0, 640, 480, game, 0x204060);
  u32_pump();
  alttab_active(page);
  ddt_idle(&l, 0);
  CHECK(ddt_topmost(page) && gm_scan_is((RECT){0, 0, 640, 480}, 0x204060));
  HWND box = 0, owner = page, pop = 0, cb = 0;
  RECT inside = {160, 140, 480, 340};
  if (kind == 2) {
    box = gm_window(WS_POPUP, 160, 140, 320, 200, 0, 0x383838);
    ShowWindow(box, 5 /* SW_SHOW */);
    u32_pump();
    alttab_active(box);
    ddt_idle(&l, 0);
    CHECK(gm_scan_is(inside, 0x383838)); /* the round 4 lift: the box over the page */
    owner = box;
  }
  RECT pr = {200, 200, 300, 300};
  if (kind == 3)
    owner = game;
  if (kind != 1) {
    pop = CreateWindowExA(WS_EX_TOPMOST, "gamemenus page", "", WS_POPUP, 200, 200, 100, 100, owner, 0, 0, 0);
    CHECK(pop);
    SetWindowLongA(pop, GWL_USERDATA, (LONG)0xaa5500);
    u32_window(pop)->redraw = 1;
    ShowWindow(pop, 8 /* SW_SHOWNA */);
  } else {
    cb = CreateWindowExA(0, "ComboBox", "", WS_CHILD | WS_VISIBLE | 3 /* CBS_DROPDOWNLIST */, 200, 100, 160, 200,
                         page, (HMENU)7, 0, 0);
    CHECK(cb);
    SendMessageA(cb, 0x143 /* CB_ADDSTRING */, 0, (LPARAM) "640 x 480");
    SendMessageA(cb, 0x143, 0, (LPARAM) "800 x 600");
    SendMessageA(cb, 0x14F /* CB_SHOWDROPDOWN */, 1, 0);
    pop = FindWindowA("ComboLBox", 0);
    CHECK(pop && GetWindowRect(pop, &pr));
  }
  u32_pump();
  gm_settle();
  ddt_idle(&l, 0);
  /* The foreground window is unchanged; the popup is above it in USER's order. */
  BOOL fg = GetForegroundWindow() == (kind == 2 ? box : page) && ddt_above(pop, kind == 2 ? box : page);
  UINT above = 0;
  const struct u32_window *peer = u32_display_peer(&above);
  /* KIND 0, 1, 3: a topmost page is no lifted peer. KIND 2: the box is, below its own popup. */
  BOOL model = kind == 2 ? peer == u32_window(box) && above < u32_window(pop)->z : peer == 0;
  BOOL visible = IsWindowVisible(pop) && !u32_display_obscured(u32_window(pop)) &&
                 (kind == 1 ? ddt_not_all(pr, 0x204060) : gm_scan_is(pr, 0xaa5500));
  /* The rest of the screen is unchanged: the page (outside the closed
   * combo's field and its list), or the box over it. */
  RECT used = pr;
  if (cb) {
    RECT field;
    CHECK(GetWindowRect(cb, &field));
    UnionRect(&used, &used, &field);
  }
  BOOL rest = kind == 2 ? gm_scan_is((RECT){inside.left, inside.top, inside.right, pr.top}, 0x383838) &&
                              ddt_outside(inside, 16, 0, 0x204060)
                        : ddt_outside(used, 16, 0, 0x204060);
  printf("TRACE fx-ddrawtop round 5 game popup kind=%u: rect=%ld,%ld-%ld,%ld fg=%d model=%d visible=%d rest=%d\n",
         kind, (long)pr.left, (long)pr.top, (long)pr.right, (long)pr.bottom, fg, model, visible, rest);
  CHECK(fg && model && visible && rest);
  if (cb)
    SendMessageA(cb, 0x14F, 0, 0);
  else
    CHECK(DestroyWindow(pop));
  if (box)
    CHECK(DestroyWindow(box));
  CHECK(DestroyWindow(page));
  w32_user_display_release((uintptr_t)game);
  u32_flush_now();
  gm_scanout_pitch = 0;
  CHECK(DestroyWindow(game));
  discard();
  UnregisterClassA("gamemenus page", 0);
}
static void test_ddrawtop_popups(void) {
  ddt_popup_run(0);
  ddt_popup_run(1);
  ddt_popup_run(2);
  ddt_popup_run(3);
  puts("PASS fx-ddrawtop round 5 game popups over its foreground topmost page: a SW_SHOWNA topmost popup and a real "
       "ComboBox dropdown of the page and a topmost popup of the frame stay visible above the page (no lift of a "
       "topmost peer), and a box's own topmost popup stays above the lifted box (16 bpp, GDI only)");
}
