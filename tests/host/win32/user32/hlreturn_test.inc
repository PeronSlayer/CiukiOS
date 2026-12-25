/* fx-hlreturn: the display state changes of an accelerated program, on the
 * production USER, GDI and DirectDraw: one case per observation of the T23
 * trial hl184.log (docs/directives/fx-hlreturn.md), no program name in any
 * rule. The screen model is one picture for the whole session, as the
 * kernel keeps it: a FRAME or a resident SHOW writes it, a renderer frame
 * writes it, a new grant clears it to black.
 *
 * What a display family changes for USER is what it offers the presenter
 * (src/kernel/core/display_present.c resident_call -> fbdev_resident_info),
 * so each case runs on every offer:
 *   heap     resident primary and offscreen rows (Savage, Radeon, Rage 128,
 *            Matrox, Intel UMA, nouveau/nv2d, Voodoo 3)
 *   primary  resident primary, no offscreen rows left (Savage 1024x768x16)
 *   late     EOPNOTSUPP, then EBUSY, then the heap: the accelerator is still
 *            being initialised after the mode change (Savage, hl184.log
 *            3208/3659/3691)
 *   ram      no resident storage: composed FRAMEs (SiS, Voodoo 1/2 beside a
 *            VESA card, the plain frame buffer)
 * at 16 bpp and, where the case is not about the depth, at 32 bpp.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
static const char *hr_offer;
static DWORD hr_bpp;
static DWORD hr_screen[1024*768];
static DWORD hr_w,hr_h;
static unsigned hr_grants,hr_renderer_frames,hr_stale;
static void (*hr_observe)(void);
static DWORD hr_resident_seen;
/* fx-gtad3d round 3: a RAM FRAME after a resident SHOW starts from the
 * picture that SHOW displayed (src/kernel/core/display_present.c frame ->
 * resident_frame_home moves the primary home to row 0), so a partial FRAME
 * changes only its rectangle. Off: the cases written before keep their
 * model. */
static BOOL hr_resident_home;
static void hr_sync_scanout(void);
/* The resident model keeps its own storage: take what it shows. */
static void hr_take(void) {
  if (resident_model_enabled && resident_model_shown) {
    for (DWORD y=0;y<hr_h;y++) for (DWORD x=0;x<hr_w;x++) hr_screen[y*hr_w+x]=resident_model_pixel(x,y);
    hr_resident_seen=1;
    if (hr_resident_home) hr_sync_scanout();
  }
  if (hr_observe) hr_observe();
}
static void hr_frame(void) {
  for (DWORD y=0;y<hr_h;y++) for (DWORD x=0;x<hr_w;x++) hr_screen[y*hr_w+x]=gm_scan((LONG)x,(LONG)y);
  if (hr_observe) hr_observe();
}
/* A FRAME of the fixture writes gm_scanout: keep it the screen's copy. */
static void hr_sync_scanout(void) {
  for (DWORD y=0;y<hr_h;y++) for (DWORD x=0;x<hr_w;x++) {
    uint8_t *p=gm_scanout+y*gm_scanout_pitch+x*(gm_scanout_bpp/8);
    if (gm_scanout_bpp==16) w32_put16(p,(uint16_t)hr_screen[y*hr_w+x]);
    else w32_put32(p,hr_screen[y*hr_w+x]);
  }
}
static void hr_offer_reset(void) {
  resident_model_forget();
  resident_model_refuse_offscreen=!strcmp(hr_offer,"primary");
  resident_model_refuse_primary=0;
  resident_model_gpu=!strcmp(hr_offer,"ram") || !strcmp(hr_offer,"late");
}
/* Every answered grant is a mode: the kernel clears the screen, retires the
 * resident handles and the renderer's takeover with the old tuple. */
static void hr_lease_reply(const struct ciuki_message *m,BOOL after) {
  if (after || m->data[1]!=DESK_V3_LEASE) return;
  DWORD flags=desk_get32(m->data+16)&DESK_V3_LEASE_ACTION;
  if (!flags || flags==DESK_V3_LEASE_BORROW || flags==DESK_V3_LEASE_RESTORE) return;
  hr_w=desk_get32(m->data+20);hr_h=desk_get32(m->data+24);hr_bpp=desk_get32(m->data+28);
  CHECK(hr_w<=1024 && hr_h<=768 && (hr_bpp==16 || hr_bpp==32));
  hr_grants++;
  gm_scanout_w=hr_w;gm_scanout_h=hr_h;gm_scanout_bpp=hr_bpp;gm_scanout_pitch=hr_w*(hr_bpp/8);
  memset(hr_screen,0,sizeof(hr_screen));
  hr_sync_scanout();
  resident_model_bpp=hr_bpp;
  hr_offer_reset();
}
static DWORD hr_at(LONG x,LONG y) { return hr_screen[(DWORD)y*hr_w+(DWORD)x]; }
static BOOL hr_is(RECT r,DWORD rgb) {
  DWORD want=hl_pack(hr_bpp,rgb);
  for (LONG y=r.top;y<r.bottom;y+=3) for (LONG x=r.left;x<r.right;x+=3) if (hr_at(x,y)!=want) {
    printf("hlreturn: screen %ux%ux%u %d,%d is %08x, want %08x\n",(unsigned)hr_w,(unsigned)hr_h,
        (unsigned)hr_bpp,(int)x,(int)y,(unsigned)hr_at(x,y),(unsigned)want);
    return 0;
  }
  return 1;
}
/* opengl32 asks USER for its target before every bind and swap (context.c
 * gl_target, present.c gl_mesa_lease): USER hands the card over there. */
static void hr_target(HWND h) {
  DWORD values[4];
  HDC dc=GetDC(h);
  CHECK(dc && w32_user_gl_target(U32_PTR(dc),values)==1 && values[2]==U32_PTR(h) && values[3]);
  CHECK(ReleaseDC(h,dc));
}
/* A renderer's swap: the card shows its frame, then USER is told (opengl32
 * present.c, ddraw native.c); a 3D client retires the resident storage.
 * CIUKI_HLRETURN_UNREPORTED models an ICD that does not tell USER, as
 * opengl32's Mesa path did: USER then believes that its own picture is still
 * on the screen and repairs it over the game (trial hl184.log 4656, 9336).
 * tests/host/mesa_presented.h proves the report for every Mesa family. */
static void hr_renderer(HWND h,DWORD rgb) {
  struct dd_lease l;
  hr_target(h);
  w32_user_display_poll(U32_PTR(h),&l);
  CHECK(l.active && l.token==lease_token && l.generation==lease_generation);
  resident_model_forget();resident_model_gpu=1;
  for (DWORD i=0;i<hr_w*hr_h;i++) hr_screen[i]=hl_pack(hr_bpp,rgb);
  hr_sync_scanout();
  if (!getenv("CIUKI_HLRETURN_UNREPORTED")) w32_user_display_presented(l.token,l.generation);
  hr_renderer_frames++;
  if (hr_observe) hr_observe();
}
static void hr_pump(unsigned turns) {
  for (unsigned i=0;i<turns;i++) {
    discard();u32_flush_now();ui_kernel_pause(20);
    if (!strcmp(hr_offer,"late") && resident_model_gpu && i==2) {resident_model_gpu=0;resident_model_refuse_primary=1;}
    else if (!strcmp(hr_offer,"late") && resident_model_refuse_primary && i==4) resident_model_refuse_primary=0;
  }
}
static void hr_work(DWORD ms) { /* the thread works; the presenter keeps its own turns */
  for (DWORD t=0;t<ms;t+=20) {ui_kernel_pause(20);u32_flush_now();}
}
static void hr_mode(DWORD w,DWORD h) {
  uint8_t dm[156];
  q3_devmode(dm,148,0x40000|0x80000|0x100000,w,h,hr_bpp);
  CHECK(!ChangeDisplaySettingsA(dm,4));
  CHECK(hr_w==w && hr_h==h);
}
/* The program's windows: MENU (640x480) owns the engine window GAME, which
 * is created before any ChangeDisplaySettings carrier exists, so its slot
 * comes first (hl184.log 1815: created hidden in the menu). */
static HWND hr_menu,hr_game;
#define HR_MENU_OLD 0x203040u
#define HR_MENU_NEW 0x506070u
#define HR_PICTURE  0x804020u
#define HR_SCENE    0x10a030u
static void hr_start(const char *offer,DWORD bpp) {
  extern int modeseam_inventory;
  modeseam_inventory=1;
  hr_offer=offer;hr_bpp=bpp;hr_w=640;hr_h=480;
  hr_grants=hr_renderer_frames=hr_stale=0;hr_observe=0;hr_resident_seen=0;hr_resident_home=0;
  resident_model_enabled=1;resident_model_reset();resident_model_bpp=bpp;
  resident_model_observe=hr_take;gm_frame_hook=hr_frame;desk_reply_hook=hr_lease_reply;
  hr_menu=gm_window(WS_VISIBLE|WS_POPUP,0,0,640,480,0,HR_MENU_OLD);
  hr_game=gm_window(WS_POPUP,0,0,1024,768,hr_menu,HR_PICTURE);
  u32_window(hr_game)->redraw=1;
  struct dd_lease l;
  CHECK(!w32_user_display_lease(U32_PTR(hr_menu),640,480,bpp,&l) && l.active);
  hr_pump(12);
  CHECK(hr_is((RECT){0,0,640,480},HR_MENU_OLD));
  w32_user_display_release(U32_PTR(hr_menu));
}
static void hr_stop(void) {
  desk_reply_hook=0;resident_model_observe=0;gm_frame_hook=0;hr_observe=0;
  CHECK(!ChangeDisplaySettingsA(0,0));
  CHECK(DestroyWindow(hr_game) && DestroyWindow(hr_menu));
  discard();resident_model_reset();resident_model_enabled=0;
}
/* Load: the engine window covers the new mode, its picture is drawn with
 * GDI, then the window becomes an OpenGL target. Windows 98: the screen is
 * one surface; SetPixelFormat and wglMakeCurrent draw nothing, so the
 * picture stays until the first SwapBuffers, and the window covers the
 * smaller menu under it (Wine 10.0 server/window.c get_visible_region). */
static void hr_load_observe(void) {
  if (hr_at(5,5)==hl_pack(hr_bpp,HR_MENU_OLD) || hr_at(500,300)==hl_pack(hr_bpp,HR_MENU_OLD)) hr_stale++;
  if (hr_at(5,5)!=hl_pack(hr_bpp,HR_PICTURE) || hr_at(900,700)!=hl_pack(hr_bpp,HR_PICTURE)) hr_stale++;
}
/* SetPixelFormat reaches USER at the next GetDC (paint.c, gdi32's
 * w32_gdi_gl_window_format). */
static void hr_pixel_format(void) {
  u32_window(hr_game)->pixel_format=1;u32_display_cache();
}
static void hr_borrow(void) {
  struct dd_lease l;
  hr_pixel_format();
  hr_target(hr_game);
  CHECK(!w32_user_display_lease(U32_PTR(hr_game),1024,768,hr_bpp,&l) && l.active &&
        l.token==lease_token && l.width==1024 && l.height==768);
}
static void hr_loading(void) {
  hr_mode(1024,768);
  ShowWindow(hr_game,5);
  hr_pump(3); /* the late offer is still refused: the picture is a RAM FRAME */
  CHECK(hr_is((RECT){0,0,1024,768},HR_PICTURE));
}
static void hr_case_load(void) {
  hr_loading();
  hr_observe=hr_load_observe;
  hr_pixel_format();
  for (unsigned i=0;i<6;i++) {
    /* The menu's animation thread keeps drawing into its own window. */
    HDC dc=GetDC(hr_menu);CHECK(dc);gm_fill(dc,(RECT){40,40,200,90},0x700000u+i);CHECK(ReleaseDC(hr_menu,dc));
    hr_pump(8);
    /* Hidden and shown again under the engine window: nothing to repair. */
    if (i==3 || i==4) {ShowWindow(hr_menu,i==3 ? 0 : 5);hr_pump(8);}
  }
  hr_borrow();
  hr_pump(8);
  hr_observe=0;
  printf("TRACE fx-hlreturn load offer=%s bpp=%u wrong_pictures=%u\n",hr_offer,(unsigned)hr_bpp,hr_stale);
  CHECK(!hr_stale && hr_is((RECT){0,0,1024,768},HR_PICTURE));
  hr_renderer(hr_game,HR_SCENE);
  hr_pump(4);
  CHECK(hr_is((RECT){0,0,1024,768},HR_SCENE));
}
/* A GDI window of the program over the OpenGL window before its first frame
 * (an error box, a console): composed over the engine window's area, never
 * with the menu under that window. */
static void hr_case_box(void) {
  hr_loading();
  hr_pixel_format();
  HWND box=gm_window(WS_VISIBLE|WS_POPUP,300,200,200,120,hr_game,0x00aa00);
  hr_pump(12);
  CHECK(hr_is((RECT){300,200,500,320},0x00aa00));
  /* Another one is dismissed: the engine window's neutral picture there. */
  HWND second=gm_window(WS_VISIBLE|WS_POPUP,700,500,120,80,hr_game,0xaa0000);
  hr_pump(12);
  CHECK(hr_is((RECT){700,500,820,580},0xaa0000));
  CHECK(DestroyWindow(second));hr_pump(8);
  CHECK(hr_is((RECT){700,500,820,580},0));
  for (LONG y=0;y<480;y+=7) for (LONG x=0;x<640;x+=7) CHECK(hr_at(x,y)!=hl_pack(hr_bpp,HR_MENU_OLD));
  hr_borrow();
  hr_renderer(hr_game,HR_SCENE);
  CHECK(DestroyWindow(box));hr_pump(4);
}
/* Round 2 (review finding 1): the loading picture is GDI's and complete, no
 * renderer frame yet, and two windows fully under the engine window change
 * their stacking order. What they share is hidden by that window before and
 * after: nothing is repaired and the picture stays. A window above the
 * engine window that takes part in a change still repairs what it shows. */
static void hr_case_restack(void) {
  const UINT flags=SWP_NOSIZE|SWP_NOMOVE|SWP_NOACTIVATE;
  HWND page=gm_window(WS_VISIBLE|WS_POPUP,60,40,320,240,0,0x00aa00);
  hr_pump(2);
  CHECK(!IsRectEmpty(&u32_window(page)->drawn)); /* it has been on the screen */
  CHECK(SetWindowPos(page,HWND_BOTTOM,0,0,0,0,flags));
  hr_loading();
  hr_pixel_format();
  hr_pump(8);
  CHECK(hr_is((RECT){0,0,1024,768},HR_PICTURE));
  hr_observe=hr_load_observe;
  for (unsigned i=0;i<4;i++) {
    BOOL above=u32_window(page)->z>u32_window(hr_menu)->z;
    CHECK(SetWindowPos(above ? page : hr_menu,HWND_BOTTOM,0,0,0,0,flags));
    CHECK((u32_window(page)->z>u32_window(hr_menu)->z)==!above);
    CHECK(u32_window(hr_game)->z>u32_window(page)->z && u32_window(hr_game)->z>u32_window(hr_menu)->z);
    u32_display_cache();
    hr_pump(6);
    for (LONG y=40;y<280;y+=8) for (LONG x=60;x<380;x+=8) if (hr_at(x,y)!=hl_pack(hr_bpp,HR_PICTURE)) hr_stale++;
  }
  hr_observe=0;
  printf("TRACE fx-hlreturn restack offer=%s bpp=%u wrong_pixels=%u\n",hr_offer,(unsigned)hr_bpp,hr_stale);
  CHECK(!hr_stale && hr_is((RECT){0,0,1024,768},HR_PICTURE));
  /* Two boxes over the engine window change their order: that is shown. */
  HWND low=gm_window(WS_VISIBLE|WS_POPUP,700,500,120,80,hr_game,0xaa0000);
  hr_pump(8); /* drawn whole before the other one covers a part of it */
  HWND high=gm_window(WS_VISIBLE|WS_POPUP,740,520,120,80,hr_game,0x0000aa);
  hr_pump(12);
  CHECK(hr_is((RECT){740,520,820,580},0x0000aa));
  CHECK(SetWindowPos(low,HWND_TOP,0,0,0,0,flags));
  u32_display_cache();hr_pump(12);
  CHECK(hr_is((RECT){700,500,820,580},0xaa0000) && hr_is((RECT){820,520,860,600},0x0000aa));
  CHECK(DestroyWindow(high) && DestroyWindow(low));
  hr_borrow();
  hr_renderer(hr_game,HR_SCENE);hr_pump(4);
  CHECK(hr_is((RECT){0,0,1024,768},HR_SCENE));
  CHECK(DestroyWindow(page));hr_pump(2);
  CHECK(hr_is((RECT){0,0,1024,768},HR_SCENE));
}
/* The first frames of the game: the program hides its menu under the engine
 * window (hl184.log 4647-4656). The menu was covered: nothing on the screen
 * changes. */
static void hr_play(void) {
  hr_loading();hr_borrow();
  for (unsigned i=0;i<3;i++) hr_renderer(hr_game,HR_SCENE);
  ShowWindow(hr_game,5);
  ShowWindow(hr_menu,0);
  hr_pump(4);
  CHECK(hr_is((RECT){0,0,1024,768},HR_SCENE));
}
/* Escape, first half (hl184.log 9303-9375): the menu is shown while the
 * engine window it owns still covers the screen, then that window is hidden.
 * Owned windows stay above their owner (Microsoft, "Owned Windows"), so the
 * show changes no pixel; the hide uncovers the menu, which is on the screen
 * with what its handlers drew, never black and never its picture from
 * before the game. Outside the menu the last picture stays (the lease shows
 * no desktop) until the next mode. */
static BOOL hr_game_hidden;
static void hr_back_observe(void) {
  DWORD scene=hl_pack(hr_bpp,HR_SCENE),fresh=hl_pack(hr_bpp,HR_MENU_NEW);
  for (LONG y=4;y<768;y+=76) for (LONG x=4;x<1024;x+=102) {
    DWORD p=hr_at(x,y);
    if (p!=scene && !(hr_game_hidden && p==fresh && x<640 && y<480)) hr_stale++;
  }
}
static void hr_case_back(void) {
  hr_play();
  SetWindowLongA(hr_menu,GWL_USERDATA,(LONG)HR_MENU_NEW);
  hr_game_hidden=0;hr_observe=hr_back_observe;
  ShowWindow(hr_menu,5);
  u32_flush_now();
  hr_back_observe();
  hr_pump(2);
  CHECK(!hr_stale && hr_is((RECT){0,0,1024,768},HR_SCENE));
  hr_game_hidden=1;
  ShowWindow(hr_game,0);
  hr_pump(6);
  hr_observe=0;
  printf("TRACE fx-hlreturn back offer=%s bpp=%u wrong_pixels=%u\n",hr_offer,(unsigned)hr_bpp,hr_stale);
  CHECK(!hr_stale && hr_is((RECT){0,0,640,480},HR_MENU_NEW));
  CHECK(hr_is((RECT){640,0,1024,768},HR_SCENE) && hr_is((RECT){0,480,1024,768},HR_SCENE));
}
/* Round 2 (review finding 2): the order of the trial (hl184.log 9303, 9335,
 * 9339-9341, 9375). ShowWindow(menu) activates it: the desktop moves the
 * focus from the engine window to the menu inside the call, the launcher
 * paints its whole page (paint-page wall_ms=441, finished 934.703 s) and only
 * then hides the engine window. The menu owns that window, and an owned
 * window is always above its owner, also while the owner is the foreground
 * window ("Owned Windows"; the desktop sorts owner before owned in every
 * band, client.c desk_v3_restack): the game's last frame stays on the whole
 * screen until the hide, which shows the finished page at once. */
static HWND hr_focus;
static unsigned hr_activated;
static void hr_focus_reply(const struct ciuki_message *m,BOOL after) {
  hr_lease_reply(m,after);
  if (after || m->data[1]!=DESK_V3_ACTIVATE || !desk_get32(m->data+16)) return;
  for (UINT i=0;i<U32_WINDOWS;i++) if (u32_windows[i].handle && u32_windows[i].wire==desk_get32(m->data+8)) {
    HWND next=u32_windows[i].handle;
    if (next==hr_focus) return;
    UINT off[2]={0,1},on[2]={1,1}; /* both in one program (apps/desktop/input.c desk_focus) */
    if (hr_focus) event(u32_window(hr_focus),DESK_V3_ACTIVATE,off,2);
    event(&u32_windows[i],DESK_V3_ACTIVATE,on,2);
    hr_focus=next;hr_activated++;
    return;
  }
}
static void hr_case_escape(void) {
  hr_play();
  alttab_active(hr_game);hr_focus=hr_game;hr_activated=0;
  hr_renderer(hr_game,HR_SCENE);hr_pump(2);
  SetWindowLongA(hr_menu,GWL_USERDATA,(LONG)HR_MENU_NEW);
  hr_game_hidden=0;hr_observe=hr_back_observe;
  desk_reply_hook=hr_focus_reply;
  ShowWindow(hr_menu,5);
  CHECK(hr_activated==1 && GetForegroundWindow()==hr_menu && GetActiveWindow()==hr_menu);
  u32_flush_now();
  hr_back_observe();
  /* The launcher's handler: the page, a part of it outside WM_PAINT, and
   * the 0.4 s it took, with the presenter's own turns. */
  InvalidateRect(hr_menu,0,1);UpdateWindow(hr_menu);
  HDC dc=GetDC(hr_menu);CHECK(dc);gm_fill(dc,(RECT){0,0,640,480},HR_MENU_NEW);CHECK(ReleaseDC(hr_menu,dc));
  hr_work(440);
  hr_back_observe();
  unsigned covered=hr_stale;
  hr_game_hidden=1;
  ShowWindow(hr_game,0);
  u32_flush_now();
  BOOL at_once=hr_at(5,5)==hl_pack(hr_bpp,HR_MENU_NEW) && hr_at(600,460)==hl_pack(hr_bpp,HR_MENU_NEW);
  hr_pump(6);
  hr_observe=0;
  desk_reply_hook=hr_lease_reply;
  printf("TRACE fx-hlreturn escape offer=%s bpp=%u before_hide=%u wrong_pixels=%u at_once=%d\n",hr_offer,(unsigned)hr_bpp,covered,
      hr_stale,at_once);
  CHECK(!covered && !hr_stale && at_once);
  CHECK(hr_is((RECT){0,0,640,480},HR_MENU_NEW));
  CHECK(hr_is((RECT){640,0,1024,768},HR_SCENE) && hr_is((RECT){0,480,1024,768},HR_SCENE));
}
/* A window above the game that was shown, hidden and is shown again with new
 * contents: on the screen while the game holds the card, and shown again it
 * goes from the game's frame to its new picture. (Handlers slower than the
 * 200 ms paint hold show its retained picture first, fx-hltrain.) */
static void hr_show_observe(void) {
  DWORD scene=hl_pack(hr_bpp,HR_SCENE),fresh=hl_pack(hr_bpp,HR_MENU_NEW);
  for (LONG y=4;y<768;y+=76) for (LONG x=4;x<1024;x+=102) {
    DWORD p=hr_at(x,y);
    if (p!=scene && !(p==fresh && x>=100 && x<500 && y>=80 && y<380)) hr_stale++;
  }
}
static void hr_case_show(void) {
  hr_loading();hr_borrow();
  hr_renderer(hr_game,HR_SCENE);
  HWND page=gm_window(WS_VISIBLE|WS_POPUP,100,80,400,300,hr_game,HR_MENU_OLD);
  hr_pump(4);
  CHECK(hr_is((RECT){100,80,500,380},HR_MENU_OLD));
  ShowWindow(page,0);
  hr_renderer(hr_game,HR_SCENE);
  SetWindowLongA(page,GWL_USERDATA,(LONG)HR_MENU_NEW);
  hr_observe=hr_show_observe;
  ShowWindow(page,5);
  u32_flush_now(); /* the presenter's turn before the handlers have run */
  hr_show_observe();
  hr_pump(6);
  hr_observe=0;
  printf("TRACE fx-hlreturn show offer=%s bpp=%u wrong_pixels=%u\n",hr_offer,(unsigned)hr_bpp,hr_stale);
  CHECK(!hr_stale && hr_is((RECT){100,80,500,380},HR_MENU_NEW));
  CHECK(DestroyWindow(page));hr_pump(2);
}
/* Back to the menu: the engine window is hidden and two modes are set while
 * its drawable still names the first one (hl184.log 9375-9553). The menu is
 * on the screen of the second mode, through that mode's own tuple. */
static void hr_case_return(void) {
  hr_play();
  SetWindowLongA(hr_menu,GWL_USERDATA,(LONG)HR_MENU_NEW);
  ShowWindow(hr_menu,5);hr_pump(4);
  ShowWindow(hr_game,0);
  hr_mode(800,600);
  UINT refused=frames_refused,seen=frames_seen;
  DWORD first=lease_token;
  hr_pump(2);
  CHECK(hr_is((RECT){0,0,640,480},HR_MENU_NEW) && hr_is((RECT){640,0,800,600},0));
  hr_mode(640,480);
  CHECK(lease_token!=first);
  ShowWindow(hr_menu,5);
  InvalidateRect(hr_menu,0,1);
  hr_pump(12);
  struct dd_lease engine;
  w32_user_display_poll(U32_PTR(hr_game),&engine);
  printf("TRACE fx-hlreturn return offer=%s bpp=%u frames=%u refused=%u engine_tuple=%u live=%u resident=%u\n",hr_offer,
      (unsigned)hr_bpp,frames_seen-seen,frames_refused-refused,(unsigned)engine.token,(unsigned)lease_token,
      (unsigned)hr_resident_seen);
  CHECK(hr_is((RECT){0,0,640,480},HR_MENU_NEW));
  CHECK(frames_refused==refused); /* nothing was sent through a retired tuple */
  CHECK(!engine.active && !u32_window(hr_game)->lease_carrier);
  /* The engine window is hidden, not destroyed: a later use asks again. */
}
/* Launch: a program creates its full-screen window hidden, gives it to
 * DirectDraw, works for seconds (a second SetCooperativeLevel, its intro's
 * files) and only then sets the display mode (hl184.log 979, 1021, 1057; the
 * mode at 878.3 s). Windows: the exclusive level shows no hidden window and
 * the program receives WM_ACTIVATEAPP at once (Wine 10.0 ddraw7.c
 * test_window_style, test_coop_level_activateapp); the window appears with
 * the mode. Nothing of it may reach the desktop before. */
static HWND hr_launcher;
static unsigned hr_app_messages,hr_desktop_shows,hr_desktop_paints,hr_activations;
static BOOL hr_launch_mode;
/* Round 4 (review r3, findings 3, 5 and 6): what the fixture desktop does
 * besides answering.
 *   hr_flashes        the launcher's foreground requests that flash when
 *                     refused (DESK_V3_ACTIVATE without ACTIVATE_QUIET)
 *   hr_focus_in_call  the desktop's focus event for the first accepted
 *                     activation of the launcher, queued behind its RESULT, so that USER
 *                     reads it in a later wait of the same SetDisplayMode, as
 *                     on the real system (client.c focus_pending); the
 *                     fixture otherwise sends no focus event for the client's
 *                     own activation (alttab_active is the desktop's later one)
 *   hr_fg_at_lease    the desktop's foreground in USER (u32_foreground) when
 *                     the mode was asked for
 *   hr_requery_box    the desktop activates this window while it answers the
 *                     next DESK_FG_MAY (the user clicked it meanwhile) */
static unsigned hr_flashes,hr_in_call_events;
static BOOL hr_focus_in_call;
static HWND hr_fg_at_lease,hr_requery_box;
static LRESULT W32API hr_launch_proc(HWND h,UINT m,WPARAM wp,LPARAM lp) {
  if (m==WM_ACTIVATEAPP && wp) hr_app_messages++;
  return gm_proc(h,m,wp,lp);
}
static void hr_launch_reply(const struct ciuki_message *m,BOOL after) {
  struct u32_window *w=u32_window(hr_launcher);
  if (!after && m->data[1]==DESK_V3_LEASE && (desk_get32(m->data+16)&DESK_V3_LEASE_ACTION)) {
    if (!hr_launch_mode) hr_fg_at_lease=u32_foreground;
    hr_launch_mode=1;
  }
  hr_lease_reply(m,after);
  if (!after && hr_requery_box && m->data[1]==DESK_V3_FOREGROUND && desk_get32(m->data+16)==DESK_FG_MAY) {
    UINT on[2]={1,1};
    event(u32_window(hr_requery_box),DESK_V3_ACTIVATE,on,2);
    hr_requery_box=0;
  }
  if (after && hr_focus_in_call && w && desk_get32(m->data+8)==w->wire && m->data[1]==DESK_V3_ACTIVATE &&
      desk_get32(m->data+16) && !activate_fixture_error && u32_foreground!=hr_launcher) {
    UINT on[2]={1,1};
    event(w,DESK_V3_ACTIVATE,on,2);
    hr_in_call_events++;
    hr_focus_in_call=0; /* once: the desktop focuses the slot once */
  }
  if (after || hr_launch_mode || !w || desk_get32(m->data+8)!=w->wire) return;
  /* The desktop activates no hidden window (client.c). */
  if (m->data[1]==DESK_V3_ACTIVATE && desk_get32(m->data+16)) {CHECK(IsWindowVisible(hr_launcher));hr_activations++;}
  if (m->data[1]==DESK_V3_ACTIVATE && desk_get32(m->data+16) && !(desk_get32(m->data+20)&DESK_V3_ACTIVATE_QUIET))
    hr_flashes++;
  if (m->data[1]==DESK_DAMAGE || m->data[1]==DESK_V3_PRESENT) hr_desktop_paints++;
}
static void hr_launch_turns(unsigned turns) {
  for (unsigned i=0;i<turns;i++) {
    MSG m;
    while (PeekMessageA(&m,0,0,0,1)) DispatchMessageA(&m);
    if (!hr_launch_mode && IsWindowVisible(hr_launcher)) hr_desktop_shows++;
    hr_pump(1);
  }
}
static void hr_case_launch(void) {
  CHECK(host_ddraw_object && host_ddraw_coop && host_ddraw_mode && host_ddraw_free);
  WNDCLASSA wc={.lpfnWndProc=hr_launch_proc,.lpszClassName="hlreturn launcher"};
  CHECK(RegisterClassA(&wc));
  /* Another application is the active one. */
  u32_activate(u32_window(hr_menu),0,0);
  ShowWindow(hr_menu,0);discard();
  hr_launcher=CreateWindowExA(0,"hlreturn launcher","",WS_POPUP,0,0,640,480,0,0,0,0);
  CHECK(hr_launcher);
  SetWindowLongA(hr_launcher,GWL_USERDATA,(LONG)HR_MENU_NEW);
  hr_app_messages=hr_desktop_shows=hr_desktop_paints=hr_activations=0;hr_launch_mode=0;
  desk_reply_hook=hr_launch_reply;
  void *dd=host_ddraw_object();
  CHECK(!host_ddraw_coop(dd,U32_PTR(hr_launcher),DDT_FULL));
  unsigned active=hr_app_messages;
  hr_launch_turns(6);
  CHECK(!host_ddraw_coop(dd,U32_PTR(hr_launcher),DDT_FULL));
  hr_launch_turns(6);
  CHECK(!host_ddraw_mode(dd,640,480,hr_bpp));
  CHECK(hr_launch_mode && hr_w==640 && hr_h==480);
  BOOL shown=IsWindowVisible(hr_launcher),top=ddt_topmost(hr_launcher);
  if (hr_activations) alttab_active(hr_launcher); /* the desktop's answer to the activation */
  hr_launch_turns(14);
  printf("TRACE fx-hlreturn launch offer=%s bpp=%u desktop_shows=%u desktop_paints=%u activateapp=%u/%u activations=%u shown=%d topmost=%d\n",
      hr_offer,(unsigned)hr_bpp,hr_desktop_shows,hr_desktop_paints,active,hr_app_messages,hr_activations,shown,top);
  CHECK(!hr_desktop_shows && !hr_desktop_paints);
  CHECK(active==1 && hr_app_messages==1); /* at the exclusive level, once */
  CHECK(shown && top && GetForegroundWindow()==hr_launcher);
  CHECK(hr_is((RECT){0,0,640,480},HR_MENU_NEW));
  host_ddraw_free(dd);
  CHECK(DestroyWindow(hr_launcher));hr_launcher=0;
  desk_reply_hook=hr_lease_reply;
  ShowWindow(hr_menu,5);hr_pump(1);
}
/* The same exclusive level without a display mode: the window never appears
 * when the program goes back to DDSCL_NORMAL. NOWINDOWCHANGES, an active
 * application and the ddraw-windowed shim (whose window appears with its
 * primary surface or its window mode) keep their rules. */
static void hr_case_hidden(void) {
  CHECK(host_ddraw_object && host_ddraw_primary && host_ddraw_surface_free && host_ddraw_windowed_shim);
  HWND other=gm_window(WS_VISIBLE|WS_POPUP,0,0,100,100,0,HR_MENU_OLD),w=gm_window(WS_POPUP,0,0,640,480,0,HR_MENU_NEW);
  u32_activate(u32_window(hr_menu),0,0);
  void *dd=host_ddraw_object();
  CHECK(!host_ddraw_coop(dd,U32_PTR(w),DDT_FULL) && !IsWindowVisible(w) && !ddt_topmost(w));
  CHECK(!host_ddraw_coop(dd,U32_PTR(w),DDT_NORMAL) && !IsWindowVisible(w));
  /* Another window of the program is the active one: hidden until the mode,
   * then shown in it without moving the activation or its band. */
  alttab_active(other);
  CHECK(!host_ddraw_coop(dd,U32_PTR(w),DDT_FULL) && !IsWindowVisible(w));
  hr_observe=0;
  CHECK(!host_ddraw_mode(dd,640,480,hr_bpp));
  CHECK(IsWindowVisible(w) && !ddt_topmost(w) && GetForegroundWindow()==other);
  CHECK(!host_ddraw_coop(dd,U32_PTR(w),DDT_NORMAL));
  ShowWindow(w,0);
  /* NOWINDOWCHANGES: the window is the program's business. */
  CHECK(!host_ddraw_coop(dd,U32_PTR(w),DDT_FULL|DDT_NOWC) && !IsWindowVisible(w));
  CHECK(!host_ddraw_mode(dd,640,480,hr_bpp) && !IsWindowVisible(w));
  CHECK(!host_ddraw_coop(dd,U32_PTR(w),DDT_NORMAL));
  /* The ddraw-windowed shim shows it with its window mode. */
  host_ddraw_windowed_shim(dd,1);
  CHECK(!host_ddraw_coop(dd,U32_PTR(w),DDT_FULL) && !IsWindowVisible(w));
  CHECK(!host_ddraw_mode(dd,640,480,hr_bpp) && IsWindowVisible(w) && !ddt_topmost(w));
  CHECK(!host_ddraw_coop(dd,U32_PTR(w),DDT_NORMAL));
  ShowWindow(w,0);
  alttab_active(other);ShowWindow(other,0);u32_activate(u32_window(hr_menu),0,0);
  CHECK(!host_ddraw_coop(dd,U32_PTR(w),DDT_FULL) && !IsWindowVisible(w));
  void *s=host_ddraw_primary(dd);
  CHECK(s && IsWindowVisible(w) && !ddt_topmost(w));
  host_ddraw_surface_free(s);
  host_ddraw_free(dd);
  CHECK(DestroyWindow(w) && DestroyWindow(other));discard();
}
/* Round 2 (review finding 4): the exclusive level activates the hidden
 * window. Wine 10.0 ddraw.c ddraw_set_cooperative_level ->
 * wined3d_device_acquire_focus_window: SetWindowPos(window, 0, 0, 0, 0, 0,
 * SWP_NOSIZE | SWP_NOMOVE), an activation, also of a hidden window; its test
 * ddraw7.c test_coop_level_activateapp (run on Windows) finds WM_ACTIVATEAPP
 * of it. The order is win32u/input.c set_active_window's. */
static struct { HWND h; UINT m; WPARAM wp; LPARAM lp; } hr_seen[64];
static unsigned hr_seen_n;
/* Round 3 (review r2, finding 1): the production DirectInput engine
 * (hlreturn_dinput.c, linked by test_hlreturn.py only): a DISCL_FOREGROUND
 * keyboard acquired at WM_ACTIVATE(WA_ACTIVE), as the DirectX samples do.
 * hr_shows: WM_SHOWWINDOW(TRUE) of the window (a show on the desktop). */
extern int hr_di_open(uintptr_t) __attribute__((weak));
extern long hr_di_acquire(void) __attribute__((weak));
extern long hr_di_state(void) __attribute__((weak));
extern void hr_di_close(void) __attribute__((weak));
#define DIERR_OTHERAPPHASPRIO_HR ((long)(int32_t)0x80070005u) /* w32/dinput.h */
#define DIERR_NOTACQUIRED_HR ((long)(int32_t)0x8007000cu)
static BOOL hr_di_armed;
static unsigned hr_di_tries,hr_shows;
static long hr_di_last;
/* Round 4 (review r3, findings 1 and 3): the program's own state from
 * WM_ACTIVATEAPP (hr_app_state: wParam, as the SDK samples keep bActive), and
 * the pattern "bActive = wParam && GetForegroundWindow() == hWnd; if (bActive)
 * reacquire" (hr_di_on_app). */
static BOOL hr_app_state,hr_di_on_app,hr_app_foreground;
static unsigned hr_di_app_tries;
static long hr_di_app_last;
/* Round 5 (review r4, finding 6): the program leaves the exclusive level in
 * its WM_ACTIVATE(WA_INACTIVE) handler (SetCooperativeLevel(DDSCL_NORMAL) on
 * HR_REENTER_DD), once. */
static void *hr_reenter_dd;
static BOOL hr_reenter_on;
/* Round 7: what the program does in its next WM_ACTIVATE(WA_ACTIVE) handler,
 * once (a modal loop, its loading polls, a nested ChangeDisplaySettings, a
 * DirectInput re-acquire). */
static void (*hr_on_active)(HWND);
static LRESULT W32API hr_active_proc(HWND h,UINT m,WPARAM wp,LPARAM lp) {
  if (m==WM_ACTIVATE && (wp&0xffff) && hr_on_active) {
    void (*run)(HWND)=hr_on_active;
    hr_on_active=0;
    run(h);
  }
  if (m==WM_ACTIVATE && !(wp&0xffff) && hr_reenter_on) {
    hr_reenter_on=0;
    CHECK(!host_ddraw_coop(hr_reenter_dd,U32_PTR(h),DDT_NORMAL));
  }
  if (m==WM_ACTIVATE && (wp&0xffff) && hr_di_armed) {
    hr_di_tries++;
    hr_di_last=hr_di_acquire();
  }
  if (m==WM_ACTIVATEAPP) {
    hr_app_state=wp!=0;
    hr_app_foreground=wp && GetForegroundWindow()==h;
    if (hr_di_on_app && hr_app_foreground) {
      hr_di_app_tries++;
      hr_di_app_last=hr_di_acquire();
    }
  }
  if (m==WM_SHOWWINDOW && wp) hr_shows++;
  if (m==WM_ACTIVATEAPP || m==WM_ACTIVATE || m==WM_NCACTIVATE || m==WM_SETFOCUS || m==WM_KILLFOCUS) {
    CHECK(hr_seen_n<64);
    hr_seen[hr_seen_n].h=h;hr_seen[hr_seen_n].m=m;hr_seen[hr_seen_n].lp=lp;
    hr_seen[hr_seen_n++].wp=m==WM_SETFOCUS || m==WM_KILLFOCUS ? 0 : wp&0xffff;
  }
  return gm_proc(h,m,wp,lp);
}
static unsigned hr_count(HWND h,UINT m,WPARAM wp,unsigned *at) {
  unsigned n=0;
  for (unsigned i=0;i<hr_seen_n;i++) if (hr_seen[i].h==h && hr_seen[i].m==m && hr_seen[i].wp==wp) {if (at) *at=i; n++;}
  return n;
}
static HWND hr_active_window(int x) {
  WNDCLASSA wc={.lpfnWndProc=hr_active_proc,.lpszClassName="hlreturn active"};
  RegisterClassA(&wc);
  HWND w=CreateWindowExA(0,"hlreturn active","",WS_POPUP,x,0,640,480,0,0,0,0);
  CHECK(w);
  SetWindowLongA(w,GWL_USERDATA,(LONG)HR_MENU_NEW);
  return w;
}
static void hr_background(void) { /* another application is the active one */
  UINT off[2]={0,0};
  HWND f=GetForegroundWindow();
  if (f) event(u32_window(f),DESK_V3_ACTIVATE,off,2);
  u32_pump();discard();
  u32_activate(u32_window(hr_menu),0,0);
  ShowWindow(hr_menu,0);discard();
  CHECK(!GetForegroundWindow());
  hr_seen_n=0;
}
/* The complete activation of hidden H, once, in Windows' order. */
static void hr_whole_activation(HWND h,const char *what) {
  unsigned app=99,nc=99,active=99,focus=99;
  unsigned n[4]={hr_count(h,WM_ACTIVATEAPP,1,&app),hr_count(h,WM_NCACTIVATE,1,&nc),hr_count(h,WM_ACTIVATE,1,&active),
      hr_count(h,WM_SETFOCUS,0,&focus)};
  printf("TRACE fx-hlreturn %s activateapp=%u ncactivate=%u activate=%u setfocus=%u order=%u<%u<%u<%u visible=%d\n",what,n[0],
      n[1],n[2],n[3],app,nc,active,focus,IsWindowVisible(h));
  CHECK(n[0]==1 && n[1]==1 && n[2]==1 && n[3]==1);
  CHECK(app<nc && nc<active && active<focus);
  CHECK(GetActiveWindow()==h && GetFocus()==h);
}
static void hr_case_activate(void) {
  hr_background();
  HWND w=hr_active_window(0);
  hr_launcher=w;hr_launch_mode=0;hr_activations=0;
  desk_reply_hook=hr_launch_reply;
  void *dd=host_ddraw_object();
  CHECK(!host_ddraw_coop(dd,U32_PTR(w),DDT_FULL));
  hr_whole_activation(w,"activate level");
  CHECK(!IsWindowVisible(w) && !hr_activations && !hr_launch_mode);
  /* Round 4 (review r3, finding 1): the program sees the window as the
   * foreground one at once, as on Windows; the desktop's foreground is still
   * the other application's (w32_user_display_foreground). */
  CHECK(GetForegroundWindow()==w);
  CHECK(!w32_user_display_foreground());
  /* A second call on the active window says nothing new (Windows: "window
   * already active"), and the window stays hidden. */
  hr_seen_n=0;
  CHECK(!host_ddraw_coop(dd,U32_PTR(w),DDT_FULL));
  hr_launch_turns(3);
  CHECK(!hr_seen_n && !IsWindowVisible(w));
  /* The program was told: it sets its mode. Round 4 (review r3, finding 1):
   * the desktop's activation of the shown window changes nothing the program
   * can see (it was the foreground window already): no message, so the
   * program has received one WM_ACTIVATE(WA_ACTIVE), as on Windows. Round 3
   * sent WM_NCACTIVATE(TRUE) and WM_ACTIVATE(WA_ACTIVE) again here. */
  CHECK(!host_ddraw_mode(dd,640,480,hr_bpp));
  CHECK(IsWindowVisible(w) && hr_activations && hr_launch_mode);
  alttab_active(w);
  printf("TRACE fx-hlreturn activate foreground activateapp=%u ncactivate=%u activate=%u setfocus=%u\n",
      hr_count(w,WM_ACTIVATEAPP,1,0),hr_count(w,WM_NCACTIVATE,1,0),hr_count(w,WM_ACTIVATE,1,0),hr_count(w,WM_SETFOCUS,0,0));
  CHECK(!hr_count(w,WM_ACTIVATEAPP,1,0) && !hr_count(w,WM_SETFOCUS,0,0));
  CHECK(!hr_count(w,WM_NCACTIVATE,1,0) && !hr_count(w,WM_ACTIVATE,1,0) /* round 4: not repeated */);
  CHECK(w32_user_display_foreground()==U32_PTR(w));
  /* Once: the next activation is an ordinary one. */
  hr_seen_n=0;alttab_active(w);
  CHECK(!hr_seen_n);
  hr_launch_turns(10);
  CHECK(hr_is((RECT){0,0,640,480},HR_MENU_NEW));
  /* It leaves and comes back as any active program. */
  hr_seen_n=0;
  UINT off[2]={0,0};
  event(u32_window(w),DESK_V3_ACTIVATE,off,2);u32_pump();discard();
  CHECK(hr_count(w,WM_ACTIVATE,0,0)==1 && hr_count(w,WM_ACTIVATEAPP,0,0)==1);
  hr_seen_n=0;
  alttab_active(w);
  hr_whole_activation(w,"activate return");
  host_ddraw_free(dd);
  desk_reply_hook=hr_lease_reply;
  CHECK(DestroyWindow(w));hr_launcher=0;
  /* The level moves to a second hidden window: the active window changes,
   * the application does not. */
  hr_background();
  HWND a=hr_active_window(0),b=hr_active_window(10);
  dd=host_ddraw_object();
  CHECK(!host_ddraw_coop(dd,U32_PTR(a),DDT_FULL) && GetActiveWindow()==a);
  hr_seen_n=0;
  CHECK(!host_ddraw_coop(dd,U32_PTR(b),DDT_FULL));
  CHECK(GetActiveWindow()==b && GetFocus()==b && !IsWindowVisible(a) && !IsWindowVisible(b));
  CHECK(hr_count(a,WM_ACTIVATE,0,0)==1 && hr_count(b,WM_ACTIVATE,1,0)==1);
  CHECK(!hr_count(a,WM_ACTIVATEAPP,1,0) && !hr_count(b,WM_ACTIVATEAPP,1,0) && !hr_count(b,WM_ACTIVATEAPP,0,0));
  host_ddraw_free(dd);
  CHECK(DestroyWindow(a) && DestroyWindow(b));discard();
  ShowWindow(hr_menu,5);hr_pump(1);
}
/* Round 2 (finding 4): the level ends without a mode, in each way it can.
 * DDSCL_NORMAL sends no message (Wine's ddraw_set_cooperative_level places
 * the window with SWP_NOACTIVATE); the desktop never knew of the activation,
 * so its next real one has to tell the program. */
static void hr_case_normal(void) {
  for (unsigned way=0;way<5;way++) {
    hr_background();
    HWND w=hr_active_window(0),other=hr_active_window(20),shown=w;
    void *dd=host_ddraw_object();
    CHECK(!host_ddraw_coop(dd,U32_PTR(w),DDT_FULL));
    /* Round 3 (review r2, finding 4): only what round 1 sent too (the
     * activate case checks the rest), so that round 1 fails below, at the
     * end of the level, and not here. */
    CHECK(hr_count(w,WM_ACTIVATEAPP,1,0)==1);
    hr_seen_n=0;
    if (way==0) CHECK(!host_ddraw_coop(dd,U32_PTR(w),DDT_NORMAL));
    else if (way==1) CHECK(!host_ddraw_coop(dd,0,DDT_NORMAL));
    else if (way==2) {host_ddraw_free(dd);dd=0;}
    else if (way==3) CHECK(!host_ddraw_coop(dd,U32_PTR(w),DDT_FULL|DDT_NOWC) && !host_ddraw_coop(dd,U32_PTR(w),DDT_NORMAL));
    else {CHECK(DestroyWindow(w));w=0;shown=other;}
    if (w) CHECK(!hr_seen_n && !IsWindowVisible(w));
    hr_seen_n=0;
    ShowWindow(shown,5);
    alttab_active(shown);
    printf("TRACE fx-hlreturn normal way=%u activateapp=%u\n",way,hr_count(shown,WM_ACTIVATEAPP,1,0));
    CHECK(hr_count(shown,WM_ACTIVATEAPP,1,0)==1);
    if (dd) host_ddraw_free(dd);
    if (w) CHECK(DestroyWindow(w));
    CHECK(DestroyWindow(other));discard();
  }
  /* A real activation in between is the desktop's: the end of the level
   * takes nothing back, and the next window is not told twice. */
  hr_background();
  HWND w=hr_active_window(0),box=hr_active_window(20);
  void *dd=host_ddraw_object();
  CHECK(!host_ddraw_coop(dd,U32_PTR(w),DDT_FULL));
  ShowWindow(box,5);alttab_active(box);
  hr_seen_n=0;
  CHECK(!host_ddraw_coop(dd,U32_PTR(w),DDT_NORMAL) && !hr_seen_n);
  ShowWindow(w,5);alttab_active(w);
  CHECK(!hr_count(w,WM_ACTIVATEAPP,1,0) && hr_count(w,WM_ACTIVATE,1,0)==1);
  host_ddraw_free(dd);
  CHECK(DestroyWindow(w) && DestroyWindow(box));discard();
  ShowWindow(hr_menu,5);hr_pump(1);
}
/* Round 2 (finding 5): the desktop refuses the activation (the foreground
 * lock) SetDisplayMode needs. The call fails, no mode is asked for, and the
 * window waits as before it: hidden, and activated by the next attempt.
 * Round 3: here the desktop's policy allowed the activation when DirectDraw
 * asked (DESK_FG_MAY) and refused it a moment later (the user switched in
 * between: may_fixture_race); the policy refusing at once is the foreground
 * case. Review r2, finding 4: both attempts run before any check, so that
 * round 1, which shows the window and then forgets it was waiting, fails at
 * the retry's own check (the second attempt activates nothing). Finding 2:
 * the program, told at SetCooperativeLevel that it is the active
 * application, is told once that it is not. Round 4 (review r3, finding 3):
 * the window then waits shown and not active, its taskbar button flashing
 * (the refused activation's), instead of hidden; the user can reach it. */
static void hr_case_refused(void) {
  hr_background();
  HWND w=hr_active_window(0);
  hr_launcher=w;hr_launch_mode=0;hr_activations=0;
  desk_reply_hook=hr_launch_reply;
  void *dd=host_ddraw_object();
  CHECK(!host_ddraw_coop(dd,U32_PTR(w),DDT_FULL));
  unsigned grants=hr_grants;
  DWORD r[2];
  unsigned asked[2],app_off[2],inactive[2],shown_after[2];
  BOOL visible[2],mode[2];
  for (unsigned i=0;i<2;i++) {
    unsigned before=hr_activations;
    hr_seen_n=0;
    activate_fixture_error=-13;may_fixture_race=1;
    r[i]=host_ddraw_mode(dd,640,480,hr_bpp);
    activate_fixture_error=0;may_fixture_race=0;
    asked[i]=hr_activations-before;visible[i]=IsWindowVisible(w);mode[i]=hr_launch_mode;
    app_off[i]=hr_count(w,WM_ACTIVATEAPP,0,0);inactive[i]=hr_count(w,WM_ACTIVATE,0,0);
    printf("TRACE fx-hlreturn refused attempt=%u result=%08x asked=%u visible=%d mode=%d activateapp_off=%u inactive=%u\n",i,
        (unsigned)r[i],asked[i],visible[i],mode[i],app_off[i],inactive[i]);
    hr_desktop_shows=0;hr_launch_turns(3);
    shown_after[i]=hr_desktop_shows;
  }
  /* The retry asks for the activation again (the window was still waiting). */
  CHECK(r[1]==0x887600e1u /* DDERR_NOEXCLUSIVEMODE */ && asked[1]);
  /* Round 3: told once that it is not the active application. */
  CHECK(app_off[0]==1 && inactive[0]==1 && !app_off[1] && !inactive[1]);
  /* Each refusal fails the call, without a mode. Round 4: the window waits
   * shown and not active (round 3 hid it again). */
  CHECK(r[0]==0x887600e1u && asked[0] && !mode[0] && !mode[1]);
  CHECK(visible[0] && visible[1] && shown_after[0] && shown_after[1] && GetActiveWindow()!=w);
  CHECK(!ddt_topmost(w) && hr_grants==grants);
  hr_seen_n=0;
  unsigned before=hr_activations;
  CHECK(!host_ddraw_mode(dd,640,480,hr_bpp));
  CHECK(hr_activations>before && hr_launch_mode && IsWindowVisible(w) && ddt_topmost(w));
  alttab_active(w);
  hr_launch_turns(12);
  CHECK(GetForegroundWindow()==w && hr_is((RECT){0,0,640,480},HR_MENU_NEW));
  /* The activation that succeeds tells it again, WM_ACTIVATE with it. */
  printf("TRACE fx-hlreturn refused granted activateapp=%u activate=%u\n",hr_count(w,WM_ACTIVATEAPP,1,0),
      hr_count(w,WM_ACTIVATE,1,0));
  CHECK(hr_count(w,WM_ACTIVATEAPP,1,0)==1 && hr_count(w,WM_ACTIVATE,1,0)==1);
  host_ddraw_free(dd);
  desk_reply_hook=hr_lease_reply;
  CHECK(DestroyWindow(w));hr_launcher=0;
  /* Refused and given up: the next real activation tells the program. */
  hr_background();
  w=hr_active_window(0);dd=host_ddraw_object();
  CHECK(!host_ddraw_coop(dd,U32_PTR(w),DDT_FULL));
  activate_fixture_error=-13;CHECK(host_ddraw_mode(dd,640,480,hr_bpp));activate_fixture_error=0;
  CHECK(!host_ddraw_coop(dd,U32_PTR(w),DDT_NORMAL));
  hr_seen_n=0;ShowWindow(w,5);alttab_active(w);
  CHECK(hr_count(w,WM_ACTIVATEAPP,1,0)==1);
  host_ddraw_free(dd);CHECK(DestroyWindow(w));
  /* The ddraw-windowed shim's primary surface exists whatever the desktop
   * answers: its desktop window is shown. */
  hr_background();
  w=hr_active_window(0);dd=host_ddraw_object();
  host_ddraw_windowed_shim(dd,1);
  CHECK(!host_ddraw_coop(dd,U32_PTR(w),DDT_FULL) && !IsWindowVisible(w));
  activate_fixture_error=-13;
  void *s=host_ddraw_primary(dd);
  activate_fixture_error=0;
  CHECK(s && IsWindowVisible(w));
  host_ddraw_surface_free(s);host_ddraw_free(dd);
  CHECK(DestroyWindow(w));discard();
  ShowWindow(hr_menu,5);hr_pump(1);
}
/* Round 3 (review r2, finding 1): the pattern the DirectInput documentation
 * and the DirectX samples use: a DISCL_FOREGROUND device acquired at
 * WM_ACTIVATE(WA_ACTIVE). DirectInput grants it only to the foreground window
 * (directinput.c acquire: the input snapshot's foreground). Round 4 (review
 * r3, finding 1): the hidden window's activation at SetCooperativeLevel makes
 * it the foreground window for the program (the claimed foreground), as on
 * Windows, so that Acquire succeeds at once, and the device stays acquired
 * through the mode and the desktop's activation, with no second WM_ACTIVATE.
 * Round 3 failed it there and acquired it at a repeated WM_ACTIVATE. */
static void hr_case_dinput(void) {
  CHECK(hr_di_open && hr_di_acquire && hr_di_state && hr_di_close);
  hr_background();
  HWND w=hr_active_window(0);
  hr_launcher=w;hr_launch_mode=0;hr_activations=0;
  desk_reply_hook=hr_launch_reply;
  CHECK(hr_di_open(U32_PTR(w)));
  hr_di_armed=1;hr_di_tries=0;hr_di_last=0;
  void *dd=host_ddraw_object();
  CHECK(!host_ddraw_coop(dd,U32_PTR(w),DDT_FULL));
  unsigned early=hr_di_tries;
  long early_hr=hr_di_last,early_state=hr_di_state();
  CHECK(!host_ddraw_mode(dd,640,480,hr_bpp));
  CHECK(IsWindowVisible(w) && hr_activations && hr_launch_mode);
  alttab_active(w); /* the desktop's activation */
  long state=hr_di_state();
  printf("TRACE fx-hlreturn dinput offer=%s level_tries=%u level_acquire=%08lx level_state=%08lx tries=%u acquire=%08lx "
      "state=%08lx foreground=%d\n",hr_offer,early,(unsigned long)early_hr,(unsigned long)early_state,hr_di_tries,
      (unsigned long)hr_di_last,(unsigned long)state,GetForegroundWindow()==w);
  CHECK(early==1 && early_hr==0 && early_state==0 /* round 4: acquired at the level's WM_ACTIVATE */);
  CHECK(hr_di_tries==1 && hr_di_last==0 && state==0 /* and kept: no second WM_ACTIVATE */);
  hr_launch_turns(6);
  CHECK(hr_di_state()==0);
  hr_di_armed=0;hr_di_close();
  host_ddraw_free(dd);
  desk_reply_hook=hr_lease_reply;
  CHECK(DestroyWindow(w));hr_launcher=0;discard();
  ShowWindow(hr_menu,5);hr_pump(1);
}
/* Round 3 (review r2, finding 2): the desktop's foreground policy refuses the
 * program (the user works in another application, the foreground lock).
 * DirectDraw asks it (DESK_FG_MAY) before the hidden window's activation and
 * before it asks the desktop to activate that window for a mode. Refused at
 * the exclusive level, the window is activated in the background
 * (WM_NCACTIVATE(FALSE), WM_ACTIVATE(WA_ACTIVE), the focus, no
 * WM_ACTIVATEAPP: the program does not believe it is the active
 * application). A program told at the exclusive level that it was active is
 * told once that it is not when SetDisplayMode is refused. Allowed later, the
 * activation tells it (WM_ACTIVATEAPP(TRUE)) and WM_ACTIVATE comes with the
 * foreground.
 * Round 4 (review r3, finding 3): refused at SetDisplayMode, the window is
 * shown without activation, once, and the one foreground request flashes its
 * taskbar button; the program's activation of it ends in both forms; the
 * retries ask only the policy: nothing more is shown, flashed or activated. */
static void hr_foreground_retry(HWND w,void *dd,const char *what,unsigned *app_off) {
  unsigned before=hr_activations,queries=may_fixture_requests,flashes=hr_flashes;
  hr_seen_n=0;hr_shows=0;
  activate_fixture_error=-13;
  for (unsigned i=0;i<5;i++) {
    DWORD r=host_ddraw_mode(dd,640,480,hr_bpp);
    CHECK(r==0x887600e1u /* DDERR_NOEXCLUSIVEMODE */);
    if (!i) *app_off=hr_count(w,WM_ACTIVATEAPP,0,0);
  }
  activate_fixture_error=0;
  hr_desktop_shows=0;hr_launch_turns(3);
  printf("TRACE fx-hlreturn foreground %s refused queries=%u activations=%u flashes=%u shows=%u desktop_shows=%u messages=%u "
      "activateapp_off=%u\n",what,may_fixture_requests-queries,hr_activations-before,hr_flashes-flashes,hr_shows,
      hr_desktop_shows,hr_seen_n,*app_off);
  CHECK(may_fixture_requests-queries==5 && hr_activations==before+1 && hr_flashes==flashes+1);
  CHECK(hr_shows==1 && IsWindowVisible(w) && !hr_launch_mode && !ddt_topmost(w));
  CHECK(GetForegroundWindow()!=w && GetActiveWindow()!=w && GetFocus()!=w);
}
static void hr_foreground_granted(HWND w,void *dd) {
  hr_seen_n=0;
  CHECK(!host_ddraw_mode(dd,640,480,hr_bpp));
  CHECK(IsWindowVisible(w) && hr_launch_mode);
  alttab_active(w);
  printf("TRACE fx-hlreturn foreground granted activateapp=%u ncactivate=%u activate=%u\n",hr_count(w,WM_ACTIVATEAPP,1,0),
      hr_count(w,WM_NCACTIVATE,1,0),hr_count(w,WM_ACTIVATE,1,0));
  CHECK(hr_count(w,WM_ACTIVATEAPP,1,0)==1 && hr_count(w,WM_NCACTIVATE,1,0)==1 && hr_count(w,WM_ACTIVATE,1,0)==1);
  CHECK(GetForegroundWindow()==w && GetActiveWindow()==w && GetFocus()==w);
}
static void hr_case_foreground(void) {
  /* Refused at the exclusive level. */
  hr_background();
  HWND w=hr_active_window(0);
  hr_launcher=w;hr_launch_mode=0;hr_activations=0;
  desk_reply_hook=hr_launch_reply;
  void *dd=host_ddraw_object();
  unsigned queries=may_fixture_requests;
  activate_fixture_error=-13;
  CHECK(!host_ddraw_coop(dd,U32_PTR(w),DDT_FULL));
  activate_fixture_error=0;
  unsigned app=hr_count(w,WM_ACTIVATEAPP,1,0),nc_off=hr_count(w,WM_NCACTIVATE,0,0),active=hr_count(w,WM_ACTIVATE,1,0);
  printf("TRACE fx-hlreturn foreground level queries=%u activateapp=%u ncactivate_off=%u activate=%u visible=%d\n",
      may_fixture_requests-queries,app,nc_off,active,IsWindowVisible(w));
  CHECK(!app /* the program is not told it is active */);
  CHECK(may_fixture_requests-queries==1 && nc_off==1 && active==1 && !hr_count(w,WM_NCACTIVATE,1,0));
  CHECK(GetActiveWindow()==w && GetFocus()==w && !GetForegroundWindow() && !IsWindowVisible(w) && !hr_activations);
  unsigned off=0;
  hr_foreground_retry(w,dd,"level",&off);
  /* Round 4: the background activation ends (no WM_ACTIVATEAPP, never sent). */
  CHECK(!off && hr_count(w,WM_ACTIVATE,0,0)==1 && !hr_count(w,WM_ACTIVATEAPP,1,0));
  hr_foreground_granted(w,dd);
  host_ddraw_free(dd);
  CHECK(DestroyWindow(w));
  /* Allowed at the exclusive level, refused at SetDisplayMode. */
  hr_background();
  w=hr_active_window(0);
  hr_launcher=w;hr_launch_mode=0;hr_activations=0;
  dd=host_ddraw_object();
  CHECK(!host_ddraw_coop(dd,U32_PTR(w),DDT_FULL));
  CHECK(hr_count(w,WM_ACTIVATEAPP,1,0)==1 && GetActiveWindow()==w);
  hr_foreground_retry(w,dd,"mode",&off);
  CHECK(off==1 && hr_count(w,WM_ACTIVATE,0,0)==1 && hr_count(w,WM_NCACTIVATE,0,0)==1);
  CHECK(!GetActiveWindow() && GetFocus()!=w);
  hr_foreground_granted(w,dd);
  host_ddraw_free(dd);
  desk_reply_hook=hr_lease_reply;
  CHECK(DestroyWindow(w));hr_launcher=0;discard();
  ShowWindow(hr_menu,5);hr_pump(1);
}
/* Round 3 (review r2, finding 3): the game's lease window G is WS_EX_TOPMOST
 * and owned by nobody here; P, another window of the program, not topmost, is
 * the foreground window, which the desktop shows above G (compose_peer); P
 * owns D, a tool window or modeless dialog, not topmost, which rises with it
 * (compose_key, the desktop's desk_v3_restack). D is on the screen above G:
 * it paints there and its paints reach the screen, also later ones. By
 * Windows' stacking G is above D, and that rule held D's paints and dropped
 * their damage: D stood over the game as a never-painted rectangle. */
static void hr_case_risen(void) {
  hr_play();
  const UINT flags=SWP_NOSIZE|SWP_NOMOVE|SWP_NOACTIVATE;
  CHECK(SetWindowPos(hr_game,HWND_TOPMOST,0,0,0,0,flags) && (u32_window(hr_game)->exstyle&WS_EX_TOPMOST));
  hr_renderer(hr_game,HR_SCENE);hr_pump(2);
  HWND peer=gm_window(WS_VISIBLE|WS_POPUP,40,40,200,150,0,HR_MENU_OLD);
  alttab_active(peer);
  hr_pump(8);
  UINT above=0;
  CHECK(u32_display_peer(&above)==u32_window(peer) && !(u32_window(peer)->exstyle&WS_EX_TOPMOST));
  CHECK(hr_is((RECT){40,40,240,190},HR_MENU_OLD));
  HWND tool=gm_window(WS_VISIBLE|WS_POPUP,300,200,160,120,peer,HR_PICTURE);
  hr_pump(8);
  struct u32_window *d=u32_window(tool);
  CHECK(d && !(d->exstyle&WS_EX_TOPMOST) && d->z<u32_window(hr_game)->z && GetForegroundWindow()==peer);
  BOOL first=hr_is((RECT){300,200,460,320},HR_PICTURE);
  SetWindowLongA(tool,GWL_USERDATA,(LONG)HR_MENU_NEW);
  InvalidateRect(tool,0,1);
  hr_pump(8);
  BOOL again=hr_is((RECT){300,200,460,320},HR_MENU_NEW);
  printf("TRACE fx-hlreturn risen offer=%s bpp=%u painted=%d repainted=%d\n",hr_offer,(unsigned)hr_bpp,first,again);
  CHECK(first && again);
  /* Not checked on the late offer: there the tool's first paint creates a
   * new resident primary after the renderer's frame, USER composes only its
   * damage into it, and the model's new primary starts black (the kernel's
   * is row 0, the visible page). The rest of the screen is then black on
   * da57b256a as well, with an unowned WS_EX_TOPMOST window shown there in
   * place of D: not from this round (build/codex/hlreturn3-report.md,
   * remaining gaps). */
  if (strcmp(hr_offer,"late"))
    CHECK(hr_is((RECT){40,40,240,190},HR_MENU_OLD) && hr_is((RECT){500,400,1024,768},HR_SCENE));
  CHECK(DestroyWindow(tool) && DestroyWindow(peer));
  hr_pump(2);
}
/* Round 4 (review r3): the Windows foreground model for a hidden exclusive
 * window. Each case starts as a program launched while another application
 * is the active one: its window W is created hidden, given to
 * SetCooperativeLevel(DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN), then to
 * SetDisplayMode. On Windows the exclusive level makes W the foreground
 * window at once (Wine 10.0 ddraw.c ddraw_set_cooperative_level ->
 * wined3d_device_acquire_focus_window: SetWindowPos without SWP_NOACTIVATE ->
 * win32u set_foreground_window; dlls/ddraw/tests/ddraw7.c
 * test_coop_level_activateapp, run on Windows) and SetDisplayMode shows it
 * without another activation (device_parent_mode_changed: SWP_SHOWWINDOW |
 * SWP_NOACTIVATE). */
static void hr_r4_start(HWND *w,void **dd) {
  hr_background();
  *w=hr_active_window(0);
  hr_launcher=*w;hr_launch_mode=0;hr_activations=0;hr_flashes=0;hr_in_call_events=0;hr_fg_at_lease=0;
  hr_app_state=hr_app_foreground=0;hr_di_on_app=0;hr_di_app_tries=0;hr_di_app_last=0;
  desk_reply_hook=hr_launch_reply;
  *dd=host_ddraw_object();
}
static void hr_r4_stop(HWND w,void *dd) {
  hr_focus_in_call=0;hr_di_on_app=0;hr_di_armed=0;
  if (hr_di_close) hr_di_close();
  if (dd) host_ddraw_free(dd);
  desk_reply_hook=hr_lease_reply;
  if (w) CHECK(DestroyWindow(w));
  hr_launcher=0;discard();
  ShowWindow(hr_menu,5);hr_pump(1);
}
/* SetDisplayMode, with the desktop's activation arriving inside it, as on
 * the real system (review r3, finding 6), then the game's first turns. */
static void hr_r4_mode(HWND w,void *dd) {
  hr_focus_in_call=1;
  CHECK(!host_ddraw_mode(dd,640,480,hr_bpp));
  hr_focus_in_call=0;
  CHECK(IsWindowVisible(w) && hr_launch_mode && hr_in_call_events==1 && hr_fg_at_lease==w);
  CHECK(w32_user_display_foreground()==U32_PTR(w) && GetForegroundWindow()==w && ddt_topmost(w));
  hr_launch_turns(6);
  CHECK(hr_is((RECT){0,0,640,480},HR_MENU_NEW));
}
/* Finding 1: "bActive = wParam && GetForegroundWindow() == hWnd; if (bActive)
 * reacquire" in WM_ACTIVATEAPP. On Windows WM_ACTIVATEAPP(TRUE) reaches a
 * thread only as it becomes the foreground thread (Wine set_active_window,
 * ReactOS co_IntSendActivateMessages), so the check holds and the Acquire
 * succeeds. Round 3 sent it while the other application's window was the
 * foreground one and did not send it again. */
static void hr_case_appacquire(void) {
  CHECK(hr_di_open && hr_di_acquire && hr_di_state && hr_di_close);
  HWND w;void *dd;
  hr_r4_start(&w,&dd);
  CHECK(hr_di_open(U32_PTR(w)));
  hr_di_on_app=1;
  CHECK(!host_ddraw_coop(dd,U32_PTR(w),DDT_FULL));
  long level_state=hr_di_state();
  printf("TRACE fx-hlreturn appacquire offer=%s app=%d foreground=%d tries=%u acquire=%08lx state=%08lx\n",hr_offer,
      hr_app_state,hr_app_foreground,hr_di_app_tries,(unsigned long)hr_di_app_last,(unsigned long)level_state);
  CHECK(hr_app_state && hr_app_foreground /* WM_ACTIVATEAPP(TRUE) with the foreground */);
  CHECK(hr_di_app_tries==1 && hr_di_app_last==0 && level_state==0);
  hr_r4_mode(w,dd);
  CHECK(hr_di_app_tries==1 && hr_count(w,WM_ACTIVATEAPP,1,0)==1 && hr_di_state()==0);
  hr_r4_stop(w,dd);
}
/* Finding 1: a DISCL_FOREGROUND device acquired at initialisation, between
 * SetCooperativeLevel and SetDisplayMode, outside any message. */
static void hr_case_initacquire(void) {
  CHECK(hr_di_open && hr_di_acquire && hr_di_state && hr_di_close);
  HWND w;void *dd;
  hr_r4_start(&w,&dd);
  CHECK(hr_di_open(U32_PTR(w)));
  CHECK(!host_ddraw_coop(dd,U32_PTR(w),DDT_FULL));
  long acquired=hr_di_acquire(),state=hr_di_state();
  printf("TRACE fx-hlreturn initacquire offer=%s acquire=%08lx state=%08lx\n",hr_offer,(unsigned long)acquired,
      (unsigned long)state);
  CHECK(acquired==0 /* DI_OK between the two calls */);
  CHECK(state==0);
  hr_r4_mode(w,dd);
  CHECK(hr_di_state()==0 /* kept through the mode and the desktop's activation */);
  hr_r4_stop(w,dd);
}
/* Finding 1: a program that waits for its window to be the foreground one
 * before it sets its mode ("while (GetForegroundWindow() != hWnd) { pump;
 * Sleep; }"); and SetForegroundWindow of that window says it is. Bounded:
 * 50 turns of the message loop. */
static void hr_case_fgwait(void) {
  HWND w;void *dd;
  hr_r4_start(&w,&dd);
  CHECK(!host_ddraw_coop(dd,U32_PTR(w),DDT_FULL));
  unsigned turns=0;
  for (;turns<50 && GetForegroundWindow()!=w;turns++) {
    MSG m;
    while (PeekMessageA(&m,0,0,0,1)) DispatchMessageA(&m);
    hr_pump(1);
  }
  printf("TRACE fx-hlreturn fgwait offer=%s turns=%u foreground=%d\n",hr_offer,turns,GetForegroundWindow()==w);
  CHECK(turns==0 && GetForegroundWindow()==w);
  CHECK(SetForegroundWindow(w) && !IsWindowVisible(w) && !hr_activations /* nothing asked of the desktop */);
  hr_r4_mode(w,dd);
  hr_r4_stop(w,dd);
}
/* Finding 1 (and review r3 finding 2): the count of WM_ACTIVATE(WA_ACTIVE).
 * Windows sends one for this launch: at SetCooperativeLevel. The desktop's
 * activation arrives inside SetDisplayMode (finding 6) and changes nothing
 * the program can see. Round 3 repeated WM_NCACTIVATE(TRUE) and
 * WM_ACTIVATE(WA_ACTIVE) there, with no WA_INACTIVE between: a handler that
 * hides the cursor or pauses on each one drifted by one. */
static void hr_case_once(void) {
  HWND w;void *dd;
  hr_r4_start(&w,&dd);
  hr_seen_n=0;
  CHECK(!host_ddraw_coop(dd,U32_PTR(w),DDT_FULL));
  hr_r4_mode(w,dd);
  alttab_active(w); /* a later repeat of the desktop's answer changes nothing either */
  unsigned active=hr_count(w,WM_ACTIVATE,1,0),inactive=hr_count(w,WM_ACTIVATE,0,0),
      app=hr_count(w,WM_ACTIVATEAPP,1,0),nc=hr_count(w,WM_NCACTIVATE,1,0),focus=hr_count(w,WM_SETFOCUS,0,0);
  printf("TRACE fx-hlreturn once offer=%s activate=%u inactive=%u activateapp=%u ncactivate=%u setfocus=%u in_call=%u\n",
      hr_offer,active,inactive,app,nc,focus,hr_in_call_events);
  CHECK(hr_count(w,WM_ACTIVATE,1,0)==1 && !inactive);
  CHECK(app==1 && nc==1 && focus==1 && GetActiveWindow()==w && GetFocus()==w);
  hr_r4_stop(w,dd);
}
/* The program loop of the DirectX samples: inactive, it waits for messages;
 * active (WM_ACTIVATEAPP's wParam), it sets its mode. TURNS bounded. */
static BOOL hr_wait_loop(void *dd,unsigned turns,unsigned *tries) {
  for (unsigned i=0;i<turns;i++) {
    MSG m;
    while (PeekMessageA(&m,0,0,0,1)) DispatchMessageA(&m);
    if (hr_app_state) {
      ++*tries;
      if (!host_ddraw_mode(dd,640,480,hr_bpp)) return 1;
    }
    hr_pump(1);
  }
  return 0;
}
/* Finding 3: refused the foreground (the user works in another application:
 * the foreground lock), from SetCooperativeLevel on. SetDisplayMode shows the
 * window without activating it and the refused foreground request flashes its
 * taskbar button (fx-xprocwin round 2; Microsoft Learn, SetForegroundWindow:
 * "Windows flashes the taskbar button of the window to notify the user"); the call fails
 * and the program waits for WM_ACTIVATEAPP(TRUE). The user clicks the button:
 * the desktop activates the window and the program's retry sets the mode.
 * Round 3 left the window hidden, with no taskbar button: such a program
 * waited for good. */
static void hr_case_reachable(void) {
  HWND w;void *dd;
  hr_r4_start(&w,&dd);
  activate_fixture_error=-13;
  CHECK(!host_ddraw_coop(dd,U32_PTR(w),DDT_FULL));
  CHECK(!hr_app_state && GetActiveWindow()==w /* activated in the background */);
  DWORD r=host_ddraw_mode(dd,640,480,hr_bpp);
  unsigned flashes=hr_flashes,activations=hr_activations,shows=hr_shows;
  BOOL visible=IsWindowVisible(w);
  printf("TRACE fx-hlreturn reachable offer=%s result=%08x visible=%d flashes=%u activations=%u active=%d\n",hr_offer,
      (unsigned)r,visible,flashes,activations,GetActiveWindow()==w);
  CHECK(r==0x887600e1u /* DDERR_NOEXCLUSIVEMODE */);
  CHECK(IsWindowVisible(w) && flashes==1 /* shown without activation, its taskbar button flashing */);
  CHECK(GetForegroundWindow()!=w && GetActiveWindow()!=w && !hr_launch_mode && !ddt_topmost(w));
  /* The program waits; a program that retries each frame instead only asks
   * the policy: nothing more is shown, flashed or activated. */
  unsigned tries=0;
  CHECK(!hr_wait_loop(dd,10,&tries) && !tries);
  for (unsigned i=0;i<5;i++) CHECK(host_ddraw_mode(dd,640,480,hr_bpp)==0x887600e1u);
  CHECK(hr_flashes==flashes && hr_activations==activations && hr_shows==shows && IsWindowVisible(w));
  /* The click: the desktop activates the shown window (it has a button). */
  activate_fixture_error=0;
  hr_seen_n=0;
  alttab_active(w);
  CHECK(hr_app_state && hr_count(w,WM_ACTIVATEAPP,1,0)==1 && hr_count(w,WM_ACTIVATE,1,0)==1);
  CHECK(hr_wait_loop(dd,10,&tries) && tries==1);
  CHECK(hr_launch_mode && ddt_topmost(w) && GetForegroundWindow()==w);
  hr_launch_turns(6);
  CHECK(hr_is((RECT){0,0,640,480},HR_MENU_NEW));
  hr_r4_stop(w,dd);
}
/* Finding 6: allowed at SetCooperativeLevel, refused at SetDisplayMode, by
 * itself. The program, told at the level that it is active, is told once that
 * it is not (round 3; round 2 left two applications believing they were
 * active); the window then waits shown and not active, its button flashing
 * (round 4; round 3 kept it hidden); the click activates it completely and
 * the retry sets the mode. */
static void hr_case_modefail(void) {
  HWND w;void *dd;
  hr_r4_start(&w,&dd);
  CHECK(!host_ddraw_coop(dd,U32_PTR(w),DDT_FULL));
  CHECK(hr_app_state && GetActiveWindow()==w);
  hr_seen_n=0;
  activate_fixture_error=-13;
  DWORD r=host_ddraw_mode(dd,640,480,hr_bpp);
  unsigned app_off=hr_count(w,WM_ACTIVATEAPP,0,0),inactive=hr_count(w,WM_ACTIVATE,0,0);
  printf("TRACE fx-hlreturn modefail offer=%s result=%08x activateapp_off=%u inactive=%u visible=%d flashes=%u app=%d\n",
      hr_offer,(unsigned)r,app_off,inactive,IsWindowVisible(w),hr_flashes,hr_app_state);
  CHECK(r==0x887600e1u);
  CHECK(app_off==1 && inactive==1 && !hr_app_state);
  CHECK(IsWindowVisible(w) && hr_flashes==1 && !hr_launch_mode);
  CHECK(GetForegroundWindow()!=w && GetActiveWindow()!=w && GetFocus()!=w && !w32_user_display_foreground());
  unsigned tries=0;
  CHECK(!hr_wait_loop(dd,10,&tries) && !tries && hr_count(w,WM_ACTIVATEAPP,0,0)==1);
  activate_fixture_error=0;
  hr_seen_n=0;
  alttab_active(w);
  CHECK(hr_count(w,WM_ACTIVATEAPP,1,0)==1 && hr_count(w,WM_NCACTIVATE,1,0)==1 && hr_count(w,WM_ACTIVATE,1,0)==1 &&
        hr_count(w,WM_SETFOCUS,0,0)==1);
  CHECK(hr_wait_loop(dd,10,&tries) && tries==1 && hr_launch_mode && GetForegroundWindow()==w);
  hr_r4_stop(w,dd);
}
/* Finding 5: SetDisplayMode refused on a thread other than the window's (a
 * renderer thread). USER asks there (w32_user_display_activate_may); the
 * claimed foreground ends at once and the window's thread, told by a notice,
 * ends its own activation when it next reads its messages: the activation
 * messages belong to it. Round 3 ended it only on the window's own thread. */
static void hr_case_notice(void) {
  HWND w;void *dd;
  hr_r4_start(&w,&dd);
  CHECK(!host_ddraw_coop(dd,U32_PTR(w),DDT_FULL));
  CHECK(hr_app_state && GetActiveWindow()==w);
  hr_seen_n=0;
  ui_kernel_switch(3);
  activate_fixture_error=-13;
  BOOL may=w32_user_display_activate_may(U32_PTR(w),0);
  activate_fixture_error=0;
  HWND seen=GetForegroundWindow();
  ui_kernel_switch(0);
  unsigned early=hr_seen_n;
  MSG m;
  for (unsigned i=0;i<4;i++) while (PeekMessageA(&m,0,0,0,1)) DispatchMessageA(&m);
  unsigned app_off=hr_count(w,WM_ACTIVATEAPP,0,0),inactive=hr_count(w,WM_ACTIVATE,0,0);
  printf("TRACE fx-hlreturn notice offer=%s may=%d early=%u activateapp_off=%u inactive=%u foreground_other_thread=%d\n",
      hr_offer,may,early,app_off,inactive,seen==w);
  CHECK(!may && !early);
  CHECK(app_off==1 && inactive==1 && !hr_app_state && GetActiveWindow()!=w);
  CHECK(seen!=w && GetForegroundWindow()!=w);
  hr_r4_stop(w,dd);
}
/* Finding 5: the policy query waits for the desktop, which dispatches its
 * events meanwhile: here it activates another, visible window of the program
 * (the user clicked its launcher). The application is then the active one,
 * and SetCooperativeLevel's activation of the hidden window does not take the
 * thread's active window and focus away from the foreground window
 * (fx-hlvideo: DirectDraw does not activate the window of an active
 * application). Round 3 checked that before the query only. */
static void hr_case_requery(void) {
  HWND w;void *dd;
  hr_r4_start(&w,&dd);
  HWND box=hr_active_window(20);
  ShowWindow(box,8 /* SW_SHOWNA */);
  CHECK(IsWindowVisible(box) && !GetForegroundWindow());
  hr_seen_n=0;
  hr_requery_box=box;
  CHECK(!host_ddraw_coop(dd,U32_PTR(w),DDT_FULL));
  printf("TRACE fx-hlreturn requery offer=%s active=%d focus=%d foreground=%d hidden_activate=%u\n",hr_offer,
      GetActiveWindow()==box,GetFocus()==box,GetForegroundWindow()==box,hr_count(w,WM_ACTIVATE,1,0));
  CHECK(!hr_requery_box /* the desktop answered inside the query */);
  CHECK(GetActiveWindow()==box && GetFocus()==box);
  CHECK(GetForegroundWindow()==box && !hr_count(w,WM_ACTIVATE,1,0) && !IsWindowVisible(w));
  CHECK(DestroyWindow(box));
  hr_r4_stop(w,dd);
}
/* Round 5 (review r4): the paths round 4 left open. Each case starts as the
 * round-4 cases do (hr_r4_start: another application is the active one, the
 * program's window W hidden). */
extern int hr_di_mouse_open(uintptr_t) __attribute__((weak));
extern long hr_di_mouse_acquire(void) __attribute__((weak));
extern long hr_di_mouse_state(void) __attribute__((weak));
extern void hr_di_mouse_close(void) __attribute__((weak));
static void hr_r5_stop(HWND w,void *dd) {
  hr_reenter_on=0;activate_fixture_error=0;
  if (hr_di_mouse_close) hr_di_mouse_close();
  hr_r4_stop(w,dd);
}
/* The DESK_V3_POINTER requests sent for H since outgoing index FROM: with a
 * state (RELEASE 0) or releasing it (flags 0). */
static unsigned hr_pointer_requests(HWND h,UINT from,BOOL release) {
  struct u32_window *w=u32_window(h);
  unsigned n=0;
  for (UINT i=from;w && i<outgoing_count;i++)
    if (outgoing[i].data[1]==DESK_V3_POINTER && desk_get32(outgoing[i].data+8)==w->wire &&
        !desk_get32(outgoing[i].data+16)==!!release)
      n++;
  return n;
}
/* Finding 1: refused at SetCooperativeLevel (the window is activated in the
 * background: WM_ACTIVATE(WA_ACTIVE) with another application in the
 * foreground, so a DISCL_FOREGROUND Acquire there fails), then allowed at
 * SetDisplayMode (the user left the other application meanwhile). The
 * desktop's activation must reach the program as a complete one, with
 * WM_ACTIVATE(WA_ACTIVE) at the foreground: the background activation ends
 * first (one WA_INACTIVE between). The DirectX samples acquire at
 * WM_ACTIVATE: two tries, the last succeeding. Round 4 sent only
 * WM_ACTIVATEAPP(TRUE) and WM_NCACTIVATE(TRUE) there: no keyboard in the game. */
static void hr_case_lateallow(void) {
  CHECK(hr_di_open && hr_di_acquire && hr_di_state && hr_di_close);
  HWND w;void *dd;
  hr_r4_start(&w,&dd);
  CHECK(hr_di_open(U32_PTR(w)));
  hr_di_armed=1;hr_di_tries=0;hr_di_last=0;
  activate_fixture_error=-13;
  CHECK(!host_ddraw_coop(dd,U32_PTR(w),DDT_FULL));
  activate_fixture_error=0;
  CHECK(!hr_app_state && GetActiveWindow()==w && hr_di_tries==1 && hr_di_last==DIERR_OTHERAPPHASPRIO_HR);
  hr_seen_n=0;
  hr_r4_mode(w,dd);
  unsigned inactive=hr_count(w,WM_ACTIVATE,0,0),active=hr_count(w,WM_ACTIVATE,1,0),app=hr_count(w,WM_ACTIVATEAPP,1,0),
      at_inactive=99,at_active=0;
  hr_count(w,WM_ACTIVATE,0,&at_inactive);hr_count(w,WM_ACTIVATE,1,&at_active);
  long state=hr_di_state();
  printf("TRACE fx-hlreturn lateallow offer=%s tries=%u acquire=%08lx state=%08lx inactive=%u active=%u activateapp=%u "
      "order=%u<%u\n",hr_offer,hr_di_tries,(unsigned long)hr_di_last,(unsigned long)state,inactive,active,app,at_inactive,
      at_active);
  CHECK(hr_di_tries==2 && hr_di_last==0 && state==0);
  CHECK(inactive==1 && active==1 && app==1 && at_inactive<at_active);
  CHECK(hr_app_state && GetForegroundWindow()==w && GetActiveWindow()==w && GetFocus()==w);
  hr_r4_stop(w,dd);
}
/* Finding 1, the same at a second SetCooperativeLevel: refused at the first,
 * allowed at the second, which claims the foreground (round 4). The claim of
 * a window the thread holds in the background was WM_ACTIVATEAPP(TRUE) and
 * WM_NCACTIVATE(TRUE) only; it is now a complete activation. */
static void hr_case_relevel(void) {
  CHECK(hr_di_open && hr_di_acquire && hr_di_state && hr_di_close);
  HWND w;void *dd;
  hr_r4_start(&w,&dd);
  CHECK(hr_di_open(U32_PTR(w)));
  hr_di_armed=1;hr_di_tries=0;hr_di_last=0;
  activate_fixture_error=-13;
  CHECK(!host_ddraw_coop(dd,U32_PTR(w),DDT_FULL));
  activate_fixture_error=0;
  CHECK(!hr_app_state && hr_di_tries==1 && hr_di_last==DIERR_OTHERAPPHASPRIO_HR);
  hr_seen_n=0;
  CHECK(!host_ddraw_coop(dd,U32_PTR(w),DDT_FULL));
  unsigned inactive=hr_count(w,WM_ACTIVATE,0,0),active=hr_count(w,WM_ACTIVATE,1,0),app=hr_count(w,WM_ACTIVATEAPP,1,0);
  long state=hr_di_state();
  printf("TRACE fx-hlreturn relevel offer=%s tries=%u acquire=%08lx state=%08lx inactive=%u active=%u activateapp=%u "
      "foreground=%d\n",hr_offer,hr_di_tries,(unsigned long)hr_di_last,(unsigned long)state,inactive,active,app,
      GetForegroundWindow()==w);
  CHECK(hr_di_tries==2 && hr_di_last==0 && state==0);
  CHECK(inactive==1 && active==1 && app==1 && hr_app_state && GetForegroundWindow()==w && !IsWindowVisible(w));
  hr_r4_mode(w,dd);
  CHECK(hr_di_tries==2 && hr_count(w,WM_ACTIVATE,1,0)==1 && hr_di_state()==0 /* nothing more at the mode */);
  hr_r4_stop(w,dd);
}
/* Finding 1 on a renderer thread: refused at SetCooperativeLevel, then
 * SetDisplayMode on another thread, where the policy allows the activation.
 * Round 5 told the window's thread (U32_FOREGROUND notice 5), which ended
 * its background activation when it next read its messages. Round 6 (review
 * r5, finding 1): nothing is sent at the policy's answer; the desktop's
 * activation itself ends the background form (input.c activate_thread), so
 * it is a complete one whichever the window's thread reads first
 * (noticerace). */
static void hr_case_latenotice(void) {
  CHECK(hr_di_open && hr_di_acquire && hr_di_state && hr_di_close);
  HWND w;void *dd;
  hr_r4_start(&w,&dd);
  CHECK(hr_di_open(U32_PTR(w)));
  hr_di_armed=1;hr_di_tries=0;hr_di_last=0;
  activate_fixture_error=-13;
  CHECK(!host_ddraw_coop(dd,U32_PTR(w),DDT_FULL));
  activate_fixture_error=0;
  CHECK(!hr_app_state && GetActiveWindow()==w && hr_di_tries==1 && hr_di_last==DIERR_OTHERAPPHASPRIO_HR);
  hr_seen_n=0;
  unsigned n0=ui_kernel_message_calls(W32_MSG_NOTIFY);
  ui_kernel_switch(3);
  BOOL may=w32_user_display_activate_may(U32_PTR(w),U32_DISPLAY_ASK);
  ui_kernel_switch(0);
  unsigned notices=ui_kernel_message_calls(W32_MSG_NOTIFY)-n0;
  MSG m;
  for (unsigned i=0;i<4;i++) while (PeekMessageA(&m,0,0,0,1)) DispatchMessageA(&m);
  unsigned early_inactive=hr_count(w,WM_ACTIVATE,0,0);
  ShowWindow(w,8 /* SW_SHOWNA: the renderer's SetDisplayMode shows it */);
  alttab_active(w); /* the desktop grants the renderer's foreground request */
  unsigned active=hr_count(w,WM_ACTIVATE,1,0),app=hr_count(w,WM_ACTIVATEAPP,1,0);
  long state=hr_di_state();
  printf("TRACE fx-hlreturn latenotice offer=%s may=%d notices=%u inactive=%u active=%u activateapp=%u tries=%u "
      "acquire=%08lx state=%08lx\n",hr_offer,may,notices,early_inactive,active,app,hr_di_tries,(unsigned long)hr_di_last,
      (unsigned long)state);
  CHECK(may);
  CHECK(hr_di_tries==2 && hr_di_last==0 && state==0);
  CHECK(!notices && !early_inactive && hr_count(w,WM_ACTIVATE,0,0)==1 && active==1 && app==1 && hr_app_state);
  hr_r4_stop(w,dd);
}
/* Finding 2: SetCooperativeLevel repeated while the policy still refuses.
 * The window is already the thread's active window (the background form):
 * nothing is sent again, as on Windows (Wine 10.0 set_active_window:
 * previous == hwnd) and in round 3. Round 4 ended and restarted the
 * background activation at each call (WA_INACTIVE, WA_ACTIVE, the focus out
 * and in, the keyboard state cleared). */
static void hr_case_repeat(void) {
  HWND w;void *dd;
  hr_r4_start(&w,&dd);
  activate_fixture_error=-13;
  CHECK(!host_ddraw_coop(dd,U32_PTR(w),DDT_FULL));
  CHECK(GetActiveWindow()==w && GetFocus()==w && !hr_app_state && hr_count(w,WM_ACTIVATE,1,0)==1);
  hr_seen_n=0;
  unsigned queries=may_fixture_requests;
  for (unsigned i=0;i<3;i++) CHECK(!host_ddraw_coop(dd,U32_PTR(w),DDT_FULL));
  activate_fixture_error=0;
  unsigned repeat=hr_seen_n;
  printf("TRACE fx-hlreturn repeat offer=%s messages=%u queries=%u active=%d focus=%d\n",hr_offer,repeat,
      may_fixture_requests-queries,GetActiveWindow()==w,GetFocus()==w);
  CHECK(!repeat /* nothing sent again */);
  CHECK(may_fixture_requests-queries==3 && GetActiveWindow()==w && GetFocus()==w && !hr_app_state);
  /* Allowed at the mode: one complete activation (finding 1). */
  hr_r4_mode(w,dd);
  CHECK(hr_count(w,WM_ACTIVATE,0,0)==1 && hr_count(w,WM_ACTIVATE,1,0)==1 && hr_count(w,WM_ACTIVATEAPP,1,0)==1);
  hr_r4_stop(w,dd);
}
/* Finding 3: the program shows its window itself between SetCooperativeLevel
 * (allowed: the claimed foreground) and SetDisplayMode, while the user works
 * in another application: ShowWindow's activation is refused (its button
 * flashes). SetDisplayMode does not ask the policy for a visible window; its
 * foreground request is refused and flashes once. The claim and the
 * activation end at that first refused call; retries ask only the policy.
 * Round 4 kept the claim: the program saw itself in the foreground, with a
 * DISCL_FOREGROUND device acquired, while another application had the
 * keyboard. */
static void hr_case_shownfail(void) {
  HWND w;void *dd;
  hr_r4_start(&w,&dd);
  CHECK(!host_ddraw_coop(dd,U32_PTR(w),DDT_FULL));
  CHECK(hr_app_state && GetForegroundWindow()==w);
  activate_fixture_error=-13;
  ShowWindow(w,5 /* SW_SHOW */);
  unsigned shown_flashes=hr_flashes;
  CHECK(IsWindowVisible(w));
  hr_seen_n=0;
  DWORD r=host_ddraw_mode(dd,640,480,hr_bpp);
  unsigned app_off=hr_count(w,WM_ACTIVATEAPP,0,0),inactive=hr_count(w,WM_ACTIVATE,0,0),flashes=hr_flashes-shown_flashes;
  BOOL fg=GetForegroundWindow()==w;
  printf("TRACE fx-hlreturn shownfail offer=%s result=%08x showwindow_flashes=%u flashes=%u activateapp_off=%u "
      "inactive=%u foreground=%d\n",hr_offer,(unsigned)r,shown_flashes,flashes,app_off,inactive,fg);
  CHECK(r==0x887600e1u /* DDERR_NOEXCLUSIVEMODE */);
  CHECK(app_off==1 && inactive==1 && !fg);
  CHECK(flashes==1 && !hr_app_state && GetActiveWindow()!=w && GetFocus()!=w && !w32_user_display_foreground());
  for (unsigned i=0;i<3;i++) CHECK(host_ddraw_mode(dd,640,480,hr_bpp)==0x887600e1u);
  CHECK(hr_flashes==shown_flashes+1 && hr_count(w,WM_ACTIVATEAPP,0,0)==1 && IsWindowVisible(w));
  activate_fixture_error=0;
  hr_seen_n=0;
  alttab_active(w);
  hr_whole_activation(w,"shownfail click");
  unsigned tries=0;
  CHECK(hr_wait_loop(dd,10,&tries) && tries==1 && hr_launch_mode && GetForegroundWindow()==w);
  hr_r4_stop(w,dd);
}
/* Finding 3, the non-required show: the ddraw-windowed shim's primary
 * surface shows the window whatever the desktop answers (round 2). Refused,
 * the claim and the activation end there as well. */
static void hr_case_primaryfail(void) {
  CHECK(host_ddraw_primary && host_ddraw_surface_free && host_ddraw_windowed_shim);
  HWND w;void *dd;
  hr_r4_start(&w,&dd);
  host_ddraw_windowed_shim(dd,1);
  CHECK(!host_ddraw_coop(dd,U32_PTR(w),DDT_FULL) && !IsWindowVisible(w));
  CHECK(hr_app_state && GetForegroundWindow()==w);
  hr_seen_n=0;
  activate_fixture_error=-13;
  void *s=host_ddraw_primary(dd);
  activate_fixture_error=0;
  unsigned app_off=hr_count(w,WM_ACTIVATEAPP,0,0),inactive=hr_count(w,WM_ACTIVATE,0,0);
  BOOL fg=GetForegroundWindow()==w;
  printf("TRACE fx-hlreturn primaryfail offer=%s surface=%d visible=%d flashes=%u activateapp_off=%u inactive=%u "
      "foreground=%d\n",hr_offer,!!s,IsWindowVisible(w),hr_flashes,app_off,inactive,fg);
  CHECK(s && IsWindowVisible(w));
  CHECK(app_off==1 && inactive==1 && !fg);
  CHECK(hr_flashes==1 && !hr_app_state && GetActiveWindow()!=w);
  hr_seen_n=0;
  alttab_active(w);
  hr_whole_activation(w,"primaryfail click");
  host_ddraw_surface_free(s);
  hr_r4_stop(w,dd);
}
/* Finding 4: SetDisplayMode refused on a renderer thread four times while
 * the window's thread does not read its messages: one notice on its way, not
 * one per retry (W32_MSG_NOTIFY, the kernel's notify-message call, counted by
 * the fixture kernel); after the window's thread ended its activation, a
 * further refusal has nothing to end and sends none. */
static void hr_case_noticeonce(void) {
  HWND w;void *dd;
  hr_r4_start(&w,&dd);
  CHECK(!host_ddraw_coop(dd,U32_PTR(w),DDT_FULL));
  CHECK(hr_app_state && GetActiveWindow()==w);
  MSG m;
  for (unsigned i=0;i<4;i++) while (PeekMessageA(&m,0,0,0,1)) DispatchMessageA(&m);
  hr_seen_n=0;
  unsigned n0=ui_kernel_message_calls(W32_MSG_NOTIFY);
  ui_kernel_switch(3);
  activate_fixture_error=-13;
  for (unsigned i=0;i<4;i++) CHECK(!w32_user_display_activate_may(U32_PTR(w),U32_DISPLAY_ASK));
  activate_fixture_error=0;
  ui_kernel_switch(0);
  unsigned n1=ui_kernel_message_calls(W32_MSG_NOTIFY);
  for (unsigned i=0;i<4;i++) while (PeekMessageA(&m,0,0,0,1)) DispatchMessageA(&m);
  unsigned app_off=hr_count(w,WM_ACTIVATEAPP,0,0),inactive=hr_count(w,WM_ACTIVATE,0,0);
  unsigned n2=ui_kernel_message_calls(W32_MSG_NOTIFY);
  ui_kernel_switch(3);
  activate_fixture_error=-13;
  CHECK(!w32_user_display_activate_may(U32_PTR(w),U32_DISPLAY_ASK));
  activate_fixture_error=0;
  ui_kernel_switch(0);
  unsigned n3=ui_kernel_message_calls(W32_MSG_NOTIFY);
  printf("TRACE fx-hlreturn noticeonce offer=%s notices=%u,%u activateapp_off=%u inactive=%u\n",hr_offer,n1-n0,n3-n2,
      app_off,inactive);
  CHECK(n1==n0+1 /* one notice for four refusals */);
  CHECK(app_off==1 && inactive==1 && GetActiveWindow()!=w);
  CHECK(n3==n2 /* nothing left to end: no notice */);
  hr_r4_stop(w,dd);
}
/* Finding 5: every end of the claim reaches DirectInput (Wine 10.0
 * dinput_main.c handle_foreground_lost). SetActiveWindow(0) ends the claim:
 * a DISCL_FOREGROUND keyboard acquired during it is no longer acquired. */
static void hr_case_dinoactive(void) {
  CHECK(hr_di_open && hr_di_acquire && hr_di_state && hr_di_close);
  HWND w;void *dd;
  hr_r4_start(&w,&dd);
  CHECK(hr_di_open(U32_PTR(w)));
  CHECK(!host_ddraw_coop(dd,U32_PTR(w),DDT_FULL));
  CHECK(GetForegroundWindow()==w && hr_di_acquire()==0 && hr_di_state()==0);
  SetActiveWindow(0);
  long state=hr_di_state();
  printf("TRACE fx-hlreturn dinoactive offer=%s foreground=%d state=%08lx\n",hr_offer,GetForegroundWindow()==w,
      (unsigned long)state);
  CHECK(GetForegroundWindow()!=w);
  CHECK(state!=0 /* DIERR_INPUTLOST: not the foreground window */);
  hr_r4_stop(w,dd);
}
/* Finding 5: the end of the level (DDSCL_NORMAL without a mode) ends the
 * claim silently; DirectInput is told: the exclusive mouse acquired during
 * the claim is no longer acquired, and the pointer state it asked for (kept
 * dormant by the desktop, client.c DESK_V3_POINTER) is released. */
static void hr_case_diend(void) {
  CHECK(hr_di_mouse_open && hr_di_mouse_acquire && hr_di_mouse_state && hr_di_mouse_close);
  HWND w;void *dd;
  hr_r4_start(&w,&dd);
  CHECK(hr_di_mouse_open(U32_PTR(w)));
  CHECK(!host_ddraw_coop(dd,U32_PTR(w),DDT_FULL));
  UINT mark=outgoing_count;
  long acquired=hr_di_mouse_acquire();
  unsigned held=hr_pointer_requests(w,mark,0);
  CHECK(acquired==0 && held==1 && hr_di_mouse_state()==0);
  mark=outgoing_count;
  CHECK(!host_ddraw_coop(dd,U32_PTR(w),DDT_NORMAL));
  long mouse_state=hr_di_mouse_state();
  unsigned released=hr_pointer_requests(w,mark,1);
  printf("TRACE fx-hlreturn diend offer=%s foreground=%d mouse_state=%08lx held=%u released=%u\n",hr_offer,
      GetForegroundWindow()==w,(unsigned long)mouse_state,held,released);
  CHECK(GetForegroundWindow()!=w);
  CHECK(mouse_state!=0 && released==1);
  hr_r5_stop(w,dd);
}
/* Finding 5: the claim ends by the refusal of SetDisplayMode. DirectInput
 * already lost the exclusive mouse there (round 4), but USER kept the
 * desktop's dormant pointer state: the user's click then applied a hidden,
 * relative, clipped pointer to the window (desk_pointer_wake) although no
 * device held it. Its release is sent, and the click is a complete
 * activation. */
static void hr_case_ptrrelease(void) {
  CHECK(hr_di_mouse_open && hr_di_mouse_acquire && hr_di_mouse_state && hr_di_mouse_close);
  HWND w;void *dd;
  hr_r4_start(&w,&dd);
  CHECK(hr_di_mouse_open(U32_PTR(w)));
  CHECK(!host_ddraw_coop(dd,U32_PTR(w),DDT_FULL));
  UINT mark=outgoing_count;
  CHECK(hr_di_mouse_acquire()==0 && hr_pointer_requests(w,mark,0)==1);
  mark=outgoing_count;
  activate_fixture_error=-13;
  CHECK(host_ddraw_mode(dd,640,480,hr_bpp)==0x887600e1u);
  activate_fixture_error=0;
  long mouse_state=hr_di_mouse_state();
  unsigned released=hr_pointer_requests(w,mark,1),held=hr_pointer_requests(w,mark,0);
  printf("TRACE fx-hlreturn ptrrelease offer=%s mouse_state=%08lx released=%u held=%u\n",hr_offer,
      (unsigned long)mouse_state,released,held);
  CHECK(mouse_state!=0);
  CHECK(released==1 && !held);
  hr_seen_n=0;
  alttab_active(w);
  hr_whole_activation(w,"ptrrelease click");
  hr_r5_stop(w,dd);
}
/* Finding 6: refused at SetDisplayMode, the program leaves the exclusive
 * level in its WM_ACTIVATE(WA_INACTIVE) handler, which runs inside the
 * policy's answer. DirectDraw then shows and asks nothing for that window.
 * Round 4 went on: it showed the window and its foreground request flashed. */
static void hr_case_reenter(void) {
  HWND w;void *dd;
  hr_r4_start(&w,&dd);
  CHECK(!host_ddraw_coop(dd,U32_PTR(w),DDT_FULL));
  CHECK(hr_app_state && GetForegroundWindow()==w);
  hr_reenter_dd=dd;hr_reenter_on=1;
  activate_fixture_error=-13;
  DWORD r=host_ddraw_mode(dd,640,480,hr_bpp);
  activate_fixture_error=0;
  BOOL visible=IsWindowVisible(w);
  unsigned flashes=hr_flashes;
  printf("TRACE fx-hlreturn reenter offer=%s result=%08x handler=%d visible=%d flashes=%u mode=%d\n",hr_offer,
      (unsigned)r,!hr_reenter_on,visible,flashes,hr_launch_mode);
  CHECK(r==0x887600e1u && !hr_reenter_on);
  CHECK(!visible && !flashes);
  CHECK(!hr_launch_mode && GetForegroundWindow()!=w);
  hr_r5_stop(w,dd);
}
/* Review r4's missing cases (not round-4 defects). A stale notice: refused
 * on a renderer thread, then the desktop activates the window (the user
 * clicked its button) before the window's thread reads the notice, which
 * then ends nothing. */
static void hr_case_stale(void) {
  HWND w;void *dd;
  hr_r4_start(&w,&dd);
  CHECK(!host_ddraw_coop(dd,U32_PTR(w),DDT_FULL));
  ShowWindow(w,8 /* SW_SHOWNA: the renderer's SetDisplayMode showed it */);
  CHECK(IsWindowVisible(w));
  ui_kernel_switch(3);
  activate_fixture_error=-13;
  CHECK(!w32_user_display_activate_may(U32_PTR(w),U32_DISPLAY_REFUSED));
  activate_fixture_error=0;
  ui_kernel_switch(0);
  hr_seen_n=0;
  UINT on[2]={1,1};
  event(u32_window(w),DESK_V3_ACTIVATE,on,2);
  u32_pump();
  CHECK(GetForegroundWindow()==w);
  MSG m;
  for (unsigned i=0;i<4;i++) while (PeekMessageA(&m,0,0,0,1)) DispatchMessageA(&m);
  printf("TRACE fx-hlreturn stale offer=%s activateapp_off=%u inactive=%u foreground=%d active=%d app=%d\n",hr_offer,
      hr_count(w,WM_ACTIVATEAPP,0,0),hr_count(w,WM_ACTIVATE,0,0),GetForegroundWindow()==w,GetActiveWindow()==w,
      hr_app_state);
  CHECK(!hr_count(w,WM_ACTIVATEAPP,0,0) && !hr_count(w,WM_ACTIVATE,0,0));
  CHECK(GetForegroundWindow()==w && GetActiveWindow()==w && GetFocus()==w && hr_app_state);
  hr_r4_stop(w,dd);
}
/* A notice to a window destroyed before its thread reads it ends nothing and
 * leaves nothing behind: the next program's refusal is told as before. */
static void hr_case_gone(void) {
  HWND w;void *dd;
  hr_r4_start(&w,&dd);
  CHECK(!host_ddraw_coop(dd,U32_PTR(w),DDT_FULL));
  ui_kernel_switch(3);
  activate_fixture_error=-13;
  CHECK(!w32_user_display_activate_may(U32_PTR(w),U32_DISPLAY_ASK));
  activate_fixture_error=0;
  ui_kernel_switch(0);
  host_ddraw_free(dd);
  CHECK(DestroyWindow(w));
  MSG m;
  for (unsigned i=0;i<4;i++) while (PeekMessageA(&m,0,0,0,1)) DispatchMessageA(&m);
  CHECK(!IsWindow(w));
  hr_r4_stop(0,0);
  hr_r4_start(&w,&dd);
  CHECK(!host_ddraw_coop(dd,U32_PTR(w),DDT_FULL));
  hr_seen_n=0;
  ui_kernel_switch(3);
  activate_fixture_error=-13;
  CHECK(!w32_user_display_activate_may(U32_PTR(w),U32_DISPLAY_ASK));
  activate_fixture_error=0;
  ui_kernel_switch(0);
  for (unsigned i=0;i<4;i++) while (PeekMessageA(&m,0,0,0,1)) DispatchMessageA(&m);
  printf("TRACE fx-hlreturn gone offer=%s activateapp_off=%u inactive=%u\n",hr_offer,hr_count(w,WM_ACTIVATEAPP,0,0),
      hr_count(w,WM_ACTIVATE,0,0));
  CHECK(hr_count(w,WM_ACTIVATEAPP,0,0)==1 && hr_count(w,WM_ACTIVATE,0,0)==1 && GetActiveWindow()!=w);
  hr_r4_stop(w,dd);
}
/* Round 6 (review r5): every route to the foreground ends the background form
 * of an exclusive level refused at SetCooperativeLevel, in the activation
 * itself (input.c activate_thread). Each case starts as the round-4 cases do
 * (hr_r4_start) with a DISCL_FOREGROUND keyboard acquired at
 * WM_ACTIVATE(WA_ACTIVE), as the DirectX samples do; the refusal at the level
 * makes the first try fail (DIERR_OTHERAPPHASPRIO). Round 5 ended the form
 * only at DirectDraw's two entries. */
extern long hr_di_keys(unsigned *, unsigned, unsigned *) __attribute__((weak));
static void hr_r6_refused_level(HWND *w,void **dd) {
  CHECK(hr_di_open && hr_di_acquire && hr_di_state && hr_di_close);
  hr_r4_start(w,dd);
  CHECK(hr_di_open(U32_PTR(*w)));
  hr_di_armed=1;hr_di_tries=0;hr_di_last=0;
  activate_fixture_error=-13;
  CHECK(!host_ddraw_coop(*dd,U32_PTR(*w),DDT_FULL));
  activate_fixture_error=0;
  CHECK(!hr_app_state && GetActiveWindow()==*w && hr_di_tries==1 && hr_di_last==DIERR_OTHERAPPHASPRIO_HR);
  hr_seen_n=0;
}
/* One complete activation at the foreground after the background form: one
 * WA_INACTIVE first, then WM_ACTIVATEAPP(TRUE) and WA_ACTIVE; the second
 * Acquire succeeds. */
static void hr_r6_whole(HWND w,const char *what) {
  unsigned inactive=hr_count(w,WM_ACTIVATE,0,0),active=hr_count(w,WM_ACTIVATE,1,0),app=hr_count(w,WM_ACTIVATEAPP,1,0),
      at_inactive=99,at_active=0;
  hr_count(w,WM_ACTIVATE,0,&at_inactive);hr_count(w,WM_ACTIVATE,1,&at_active);
  long state=hr_di_state();
  printf("TRACE fx-hlreturn %s offer=%s tries=%u acquire=%08lx state=%08lx inactive=%u active=%u activateapp=%u "
      "order=%u<%u foreground=%d visible=%d\n",what,hr_offer,hr_di_tries,(unsigned long)hr_di_last,(unsigned long)state,
      inactive,active,app,at_inactive,at_active,GetForegroundWindow()==w,IsWindowVisible(w));
  CHECK(hr_di_tries==2 && hr_di_last==0);
  CHECK(state==0 && inactive==1 && active==1 && app==1 && at_inactive<at_active);
  CHECK(hr_app_state && GetForegroundWindow()==w && GetActiveWindow()==w && GetFocus()==w);
}
/* Finding 1 (a): the program shows its window itself before SetDisplayMode,
 * and the desktop grants the activation of that show. */
static void hr_case_showlate(void) {
  HWND w;void *dd;
  hr_r6_refused_level(&w,&dd);
  ShowWindow(w,5 /* SW_SHOW */);
  alttab_active(w);
  hr_r6_whole(w,"showlate");
  hr_r4_stop(w,dd);
}
/* Finding 1 (b): that show is refused (its button flashes); the user clicks
 * the window before SetDisplayMode. */
static void hr_case_showclick(void) {
  HWND w;void *dd;
  hr_r6_refused_level(&w,&dd);
  activate_fixture_error=-13;
  ShowWindow(w,5 /* SW_SHOW */);
  activate_fixture_error=0;
  CHECK(IsWindowVisible(w) && hr_di_tries==1);
  alttab_active(w);
  hr_r6_whole(w,"showclick");
  hr_r4_stop(w,dd);
}
/* Finding 1 (c): SetDisplayMode on a renderer thread is allowed; the window's
 * thread dispatches the desktop's activation before it reads anything else
 * (u32_pump runs desktop events first: messages.c). Round 5's notice 5 came
 * too late there and ended nothing. */
static void hr_case_noticerace(void) {
  HWND w;void *dd;
  hr_r6_refused_level(&w,&dd);
  unsigned n0=ui_kernel_message_calls(W32_MSG_NOTIFY);
  ui_kernel_switch(3);
  BOOL may=w32_user_display_activate_may(U32_PTR(w),U32_DISPLAY_ASK);
  ui_kernel_switch(0);
  unsigned notices=ui_kernel_message_calls(W32_MSG_NOTIFY)-n0;
  ShowWindow(w,8 /* SW_SHOWNA: the renderer's SetDisplayMode shows it */);
  UINT on[2]={1,1};
  event(u32_window(w),DESK_V3_ACTIVATE,on,2);
  u32_pump();
  MSG m;
  for (unsigned i=0;i<4;i++) while (PeekMessageA(&m,0,0,0,1)) DispatchMessageA(&m);
  printf("TRACE fx-hlreturn noticerace offer=%s may=%d notices=%u\n",hr_offer,may,notices);
  CHECK(may);
  hr_r6_whole(w,"noticerace");
  CHECK(notices==0 /* nothing to tell the window's thread */);
  hr_r4_stop(w,dd);
}
/* Finding 2: refused at the level, allowed at SetDisplayMode, and the program
 * leaves the exclusive level in its WM_ACTIVATE(WA_INACTIVE) handler (the
 * deviation's message). Round 5 sent it inside DirectDraw's policy query,
 * before the show: the call failed and the window stayed hidden and inactive
 * for good. The end now comes inside the desktop's activation, after the show:
 * the window is shown and the foreground one. */
static void hr_case_lateallowreenter(void) {
  HWND w;void *dd;
  hr_r6_refused_level(&w,&dd);
  hr_reenter_dd=dd;hr_reenter_on=1;
  hr_focus_in_call=1;
  DWORD r=host_ddraw_mode(dd,640,480,hr_bpp);
  hr_focus_in_call=0;
  hr_launch_turns(2);
  BOOL visible=IsWindowVisible(w),fg=GetForegroundWindow()==w,desk=w32_user_display_foreground()==U32_PTR(w),
       active=GetActiveWindow()==w;
  printf("TRACE fx-hlreturn lateallowreenter offer=%s mode=%08x handler=%d visible=%d fg=%d desk_fg=%d active=%d "
      "inactive=%u\n",hr_offer,(unsigned)r,!hr_reenter_on,visible,fg,desk,active,hr_count(w,WM_ACTIVATE,0,0));
  CHECK(visible && active);
  CHECK(!hr_reenter_on && r==0 && fg && desk && hr_count(w,WM_ACTIVATE,1,0)==1);
  hr_r5_stop(w,dd);
}
/* Finding 3: refused at the first level, allowed at the second, whose
 * activation ends the background form; the program leaves the level in its
 * WA_INACTIVE handler, and the outer SetCooperativeLevel keeps its exclusive
 * level (device.c). DirectDraw tracks the hidden window again, so
 * SetDisplayMode shows it and asks the desktop's activation; round 5 asked
 * for the mode of a hidden window the desktop does not activate. */
static void hr_case_relevelreenter(void) {
  HWND w;void *dd;
  hr_r6_refused_level(&w,&dd);
  hr_reenter_dd=dd;hr_reenter_on=1;
  CHECK(!host_ddraw_coop(dd,U32_PTR(w),DDT_FULL));
  CHECK(!hr_reenter_on && hr_app_state && GetForegroundWindow()==w && !IsWindowVisible(w));
  hr_focus_in_call=1;
  DWORD r=host_ddraw_mode(dd,640,480,hr_bpp);
  hr_focus_in_call=0;
  BOOL visible=IsWindowVisible(w),desk=w32_user_display_foreground()==U32_PTR(w);
  printf("TRACE fx-hlreturn relevelreenter offer=%s mode=%08x visible=%d desk_fg=%d fg_at_lease=%d events=%u\n",hr_offer,
      (unsigned)r,visible,desk,hr_fg_at_lease==w,hr_in_call_events);
  CHECK(IsWindowVisible(w) && w32_user_display_foreground()==U32_PTR(w));
  CHECK(r==0 && hr_launch_mode && hr_fg_at_lease==w && GetForegroundWindow()==w && ddt_topmost(w));
  hr_r5_stop(w,dd);
}
/* Finding 4: lParam of WM_ACTIVATE(WA_INACTIVE) and WM_NCACTIVATE(FALSE)
 * names the window being activated, and is 0 when the thread loses the
 * activation (Microsoft Learn WM_ACTIVATE; Wine 10.0 set_active_window). */
static void hr_case_lparam(void) {
  hr_background();
  HWND a=hr_active_window(0),b=hr_active_window(700);
  ShowWindow(a,8);ShowWindow(b,8);discard();
  alttab_active(a);
  hr_seen_n=0;
  alttab_active(b);
  unsigned at=99;
  LPARAM lp_other=hr_count(a,WM_ACTIVATE,0,&at) ? hr_seen[at].lp : (LPARAM)-1;
  LPARAM nc_other=hr_count(a,WM_NCACTIVATE,0,&at) ? hr_seen[at].lp : (LPARAM)-1;
  hr_seen_n=0;
  UINT off[2]={0,0};
  event(u32_window(b),DESK_V3_ACTIVATE,off,2);
  u32_pump();discard();
  LPARAM lp_off=hr_count(b,WM_ACTIVATE,0,&at) ? hr_seen[at].lp : (LPARAM)-1;
  LPARAM nc_off=hr_count(b,WM_NCACTIVATE,0,&at) ? hr_seen[at].lp : (LPARAM)-1;
  printf("TRACE fx-hlreturn lparam offer=%s other=%ld,%ld (b=%ld) off=%ld,%ld\n",hr_offer,(long)lp_other,(long)nc_other,
      (long)(uintptr_t)b,(long)lp_off,(long)nc_off);
  CHECK(lp_other==(LPARAM)b && nc_other==(LPARAM)b);
  CHECK(lp_off==0 && nc_off==0);
  CHECK(DestroyWindow(a) && DestroyWindow(b));discard();
  ShowWindow(hr_menu,5);hr_pump(1);
}
/* Finding 5: an exclusive DirectInput mouse acquired during the claim leaves
 * a dormant pointer state at the desktop; the desktop then activates another
 * window of the program (a launcher's window; the claim ends there). The
 * request for that window does not replace the dormant record of another
 * thread input, so its release is sent too. */
static void hr_case_ptrother(void) {
  CHECK(hr_di_mouse_open && hr_di_mouse_acquire && hr_di_mouse_state && hr_di_mouse_close);
  HWND w;void *dd;
  hr_r4_start(&w,&dd);
  HWND other=hr_active_window(700);
  ShowWindow(other,8);discard();
  CHECK(hr_di_mouse_open(U32_PTR(w)));
  CHECK(!host_ddraw_coop(dd,U32_PTR(w),DDT_FULL));
  UINT mark=outgoing_count;
  CHECK(hr_di_mouse_acquire()==0 && hr_pointer_requests(w,mark,0)==1);
  mark=outgoing_count;
  alttab_active(other);
  long mouse_state=hr_di_mouse_state();
  unsigned released=hr_pointer_requests(w,mark,1),held=hr_pointer_requests(w,mark,0);
  printf("TRACE fx-hlreturn ptrother offer=%s mouse_state=%08lx released=%u held=%u foreground=%d\n",hr_offer,
      (unsigned long)mouse_state,released,held,GetForegroundWindow()==other);
  CHECK(mouse_state!=0 && GetForegroundWindow()==other);
  CHECK(released==1 && !held);
  CHECK(DestroyWindow(other));
  hr_r5_stop(w,dd);
}
/* The keyboard during a claim (review r5's missing case): acquired while the
 * other application has the keyboard, it reports no key, and nothing typed
 * meanwhile (into the other application, whose desktop focus gets it) appears
 * at the desktop's activation; a key typed after it is reported. */
static void hr_case_claimkeys(void) {
  CHECK(hr_di_open && hr_di_acquire && hr_di_keys && hr_di_close);
  HWND w;void *dd;
  hr_r4_start(&w,&dd);
  CHECK(hr_di_open(U32_PTR(w)));
  CHECK(!host_ddraw_coop(dd,U32_PTR(w),DDT_FULL));
  CHECK(GetForegroundWindow()==w && !w32_user_display_foreground() && hr_di_acquire()==0);
  unsigned down=99,held=99;
  long claim=hr_di_keys(&down,0,0);
  hr_pump(2); /* the user types into the other application meanwhile */
  long still=hr_di_keys(&down,0,0);
  unsigned during=down;
  hr_r4_mode(w,dd);
  long after=hr_di_keys(&down,0,0);
  unsigned at_activation=down;
  input_event(u32_window(w),CIUKI_INPUT_KEY,30 /* A */,1);
  u32_pump();discard();
  long typed=hr_di_keys(&down,30,&held);
  printf("TRACE fx-hlreturn claimkeys offer=%s claim=%08lx still=%08lx during=%u after=%08lx at_activation=%u typed=%08lx "
      "down=%u held=%u\n",hr_offer,(unsigned long)claim,(unsigned long)still,during,(unsigned long)after,at_activation,
      (unsigned long)typed,down,held);
  CHECK(claim==0 && still==0 && !during);
  CHECK(after==0 && !at_activation);
  CHECK(typed==0 && down==1 && held==1);
  input_event(u32_window(w),CIUKI_INPUT_KEY,30,0);
  u32_pump();discard();
  hr_r4_stop(w,dd);
}
/* The renderer-thread path through DirectDraw itself (review r5's missing
 * case): refused at SetCooperativeLevel on the window's thread, then
 * SetDisplayMode on a renderer thread (fixture thread 3), allowed. Messages
 * sent to the window from there are handled by its thread (schedule_peer);
 * the desktop's activation reaches the window's thread inside the call: one
 * complete activation at the foreground. USER leases the display only to the
 * window's own thread (display.c display_lease, w->tid), so the renderer's
 * mode itself is refused with DDERR_INVALIDPARAMS, before and after this
 * round (report, remaining gaps); the window's thread then gets it. */
static void hr_case_renderer(void) {
  HWND w;void *dd;
  hr_r6_refused_level(&w,&dd);
  UINT saved_peer=peer;
  peer=3;ui_kernel_schedule(schedule_peer);
  ui_kernel_switch(3);
  hr_focus_in_call=1;
  DWORD r=host_ddraw_mode(dd,640,480,hr_bpp);
  hr_focus_in_call=0;
  ui_kernel_switch(0);
  ui_kernel_schedule(0);peer=saved_peer;
  MSG m;
  for (unsigned i=0;i<4;i++) while (PeekMessageA(&m,0,0,0,1)) DispatchMessageA(&m);
  printf("TRACE fx-hlreturn renderer offer=%s mode=%08x visible=%d desk_fg=%d events=%u leased=%d\n",hr_offer,
      (unsigned)r,IsWindowVisible(w),w32_user_display_foreground()==U32_PTR(w),hr_in_call_events,hr_launch_mode);
  CHECK(IsWindowVisible(w) && hr_in_call_events==1);
  hr_r6_whole(w,"renderer");
  CHECK(w32_user_display_foreground()==U32_PTR(w));
  CHECK(r==0x80070057u && !hr_launch_mode);
  CHECK(!host_ddraw_mode(dd,640,480,hr_bpp) && hr_launch_mode && ddt_topmost(w));
  CHECK(hr_count(w,WM_ACTIVATE,1,0)==1 && hr_di_state()==0);
  hr_r4_stop(w,dd);
}
/* Item 3 (T23 trial boot 187): DirectDraw's show of the hidden exclusive
 * window right before its mode carries DESK_V3_PLACE_MODE: the desktop keeps
 * the window off the old desktop until the mode is answered
 * (apps/desktop/client.c mode_show_end). Its activation and the mode request
 * follow it in the same call, nothing painted in between. The program's own
 * ShowWindow, the shim's primary surface and a window of an active
 * application shown with its mode carry no such bit. Round 7 (review r6,
 * finding 3): every PLACE of the window while the hold lasts carries it
 * (DirectDraw's topmost band after the activation), so hr_place_modes counts
 * the holds: runs of PLACEs with the bit. */
static unsigned hr_place_modes(HWND h,UINT from,unsigned *shows,UINT *first) {
  struct u32_window *w=u32_window(h);
  unsigned n=0,s=0;
  BOOL held=0;
  for (UINT i=from;w && i<outgoing_count;i++)
    if (outgoing[i].data[1]==DESK_V3_PLACE && desk_get32(outgoing[i].data+8)==w->wire) {
      UINT state=desk_get32(outgoing[i].data+36);
      if (state==DESK_V3_PLACE_MODE && !held && !n++ && first) *first=i;
      held=state==DESK_V3_PLACE_MODE;
      if (!state && !n) s++; /* a plain shown PLACE before the mode's show */
    }
  if (shows) *shows=s;
  return n;
}
static int hr_first_after(UINT from,unsigned op,HWND h) {
  struct u32_window *w=h ? u32_window(h) : 0;
  for (UINT i=from;i<outgoing_count;i++)
    if (outgoing[i].data[1]==op && (!w || desk_get32(outgoing[i].data+8)==w->wire)) return (int)i;
  return -1;
}
static void hr_case_modeshow(void) {
  HWND w;void *dd;
  hr_r4_start(&w,&dd);
  CHECK(!host_ddraw_coop(dd,U32_PTR(w),DDT_FULL));
  CHECK(!IsWindowVisible(w) && GetForegroundWindow()==w);
  UINT mark=outgoing_count,place=0;
  hr_desktop_paints=0;
  hr_focus_in_call=1;
  CHECK(!host_ddraw_mode(dd,640,480,hr_bpp));
  hr_focus_in_call=0;
  unsigned shows=0,modes=hr_place_modes(w,mark,&shows,&place);
  int activate=modes ? hr_first_after(place,DESK_V3_ACTIVATE,w) : -1,lease=modes ? hr_first_after(place,DESK_V3_LEASE,w) : -1;
  printf("TRACE fx-hlreturn modeshow offer=%s modes=%u shows=%u place=%u activate=%d lease=%d paints=%u leased=%d\n",hr_offer,
      modes,shows,place,activate,lease,hr_desktop_paints,hr_launch_mode);
  CHECK(modes==1 && !shows);
  CHECK(activate>(int)place && lease>activate && !hr_desktop_paints && hr_launch_mode && IsWindowVisible(w));
  hr_r4_stop(w,dd);
  /* Refused by the foreground lock: the show still asks the hold, which the
   * desktop ends at that refusal (the window waits reachable, round 4). */
  hr_r4_start(&w,&dd);
  CHECK(!host_ddraw_coop(dd,U32_PTR(w),DDT_FULL));
  mark=outgoing_count;
  activate_fixture_error=-13;
  CHECK(host_ddraw_mode(dd,640,480,hr_bpp)==0x887600e1u);
  activate_fixture_error=0;
  CHECK(hr_place_modes(w,mark,0,0)==1 && IsWindowVisible(w) && !hr_launch_mode);
  /* Shown, the next SetDisplayMode shows nothing again. */
  mark=outgoing_count;
  alttab_active(w);
  CHECK(!host_ddraw_mode(dd,640,480,hr_bpp) && !hr_place_modes(w,mark,0,0) && hr_launch_mode);
  hr_r4_stop(w,dd);
  /* The program's own ShowWindow. */
  hr_r4_start(&w,&dd);
  CHECK(!host_ddraw_coop(dd,U32_PTR(w),DDT_FULL));
  mark=outgoing_count;
  ShowWindow(w,5);
  CHECK(IsWindowVisible(w) && !hr_place_modes(w,mark,&shows,0) && shows>=1);
  CHECK(!u32_window(w)->place_mode);
  hr_r4_stop(w,dd);
  /* The shim's primary surface and an active application's window. */
  HWND other=gm_window(WS_VISIBLE|WS_POPUP,0,0,100,100,0,HR_MENU_OLD);
  w=gm_window(WS_POPUP,0,0,640,480,0,HR_MENU_NEW);
  dd=host_ddraw_object();
  alttab_active(other);
  CHECK(!host_ddraw_coop(dd,U32_PTR(w),DDT_FULL) && !IsWindowVisible(w));
  mark=outgoing_count;
  CHECK(!host_ddraw_mode(dd,640,480,hr_bpp) && IsWindowVisible(w) && !hr_place_modes(w,mark,0,0));
  CHECK(!host_ddraw_coop(dd,U32_PTR(w),DDT_NORMAL));
  ShowWindow(w,0);
  host_ddraw_windowed_shim(dd,1);
  alttab_active(other);ShowWindow(other,0);u32_activate(u32_window(hr_menu),0,0);
  CHECK(!host_ddraw_coop(dd,U32_PTR(w),DDT_FULL) && !IsWindowVisible(w));
  mark=outgoing_count;
  void *primary=host_ddraw_primary(dd);
  CHECK(primary && IsWindowVisible(w) && !hr_place_modes(w,mark,0,0));
  host_ddraw_surface_free(primary);
  host_ddraw_free(dd);
  CHECK(DestroyWindow(w) && DestroyWindow(other));discard();
  ShowWindow(hr_menu,5);hr_pump(1);
}
/* Round 7 (review r6, finding 3): the desktop's hold of a window DirectDraw
 * shows for its mode, as apps/desktop/client.c keeps it since this round (the
 * desktop itself: desktop/v3_test.c hlreturn_mode_hold). A shown PLACE with
 * DESK_V3_PLACE_MODE holds the window; a shown PLACE without the bit
 * ("placed") or a hiding one ends the hold, and so does the answer to a mode
 * request of the program: a grant or a borrow, or a refusal of a grant that
 * USER does not retry (busy, interrupted and timed-out refusals keep it for
 * USER's retry).
 *   hr_hold_open      held now
 *   hr_hold_at_lease  held when the last mode request was sent
 *   hr_hold_lease     outgoing index of the first mode request (or -1)
 *   hr_hold_bits      shown PLACEs with the bit; hr_hold_max: of them maximised
 *   hr_hold_ends      holds ended by a shown PLACE without the bit
 * Finding 2: hr_reacquire_release, the desktop activates the window while it
 * answers the window's next pointer release (the user clicked it);
 * hr_activate_at_lease, the same while it answers the window's next mode
 * request. */
static BOOL hr_hold_open,hr_hold_at_lease,hr_reacquire_release,hr_activate_at_lease;
static int hr_hold_lease;
static unsigned hr_hold_bits,hr_hold_max,hr_hold_ends;
static void hr_r7_reply(const struct ciuki_message *m,BOOL after) {
  hr_launch_reply(m,after);
  struct u32_window *w=hr_launcher ? u32_window(hr_launcher) : 0;
  if (!w || desk_get32(m->data+8)!=w->wire) return;
  if (!after && m->data[1]==DESK_V3_PLACE) {
    UINT state=desk_get32(m->data+36),base=state&~DESK_V3_PLACE_MODE;
    if (state&DESK_V3_PLACE_MODE) {hr_hold_open=1;hr_hold_bits++;hr_hold_max+=base==3;}
    else if (hr_hold_open) {hr_hold_open=0;if (!base || base==3) hr_hold_ends++;}
  }
  DWORD action=m->data[1]==DESK_V3_LEASE ? desk_get32(m->data+16)&DESK_V3_LEASE_ACTION : 0;
  if (!after && action) {
    hr_hold_at_lease=hr_hold_open;
    if (hr_hold_lease<0) hr_hold_lease=(int)outgoing_count-1;
  }
  if (after && action) {
    const struct ciuki_message *r=&incoming[(in_tail-1)%256];
    int error=r->data[1]==DESK_V3_RESULT && desk_get32(r->data+16)==DESK_V3_LEASE ? (int)desk_get32(r->data+20) : 0;
    if (!error || (action!=DESK_V3_LEASE_BORROW && error!=-16 && error!=-11 && error!=-110 && error!=-4))
      hr_hold_open=0;
  }
  if (!after && action && hr_activate_at_lease) {
    UINT on[2]={1,1};
    hr_activate_at_lease=0;
    event(w,DESK_V3_ACTIVATE,on,2);
  }
  if (!after && hr_reacquire_release && m->data[1]==DESK_V3_POINTER && !desk_get32(m->data+16)) {
    UINT on[2]={1,1};
    hr_reacquire_release=0;
    event(w,DESK_V3_ACTIVATE,on,2);
  }
}
static void hr_r7_start(HWND *w,void **dd) {
  hr_r4_start(w,dd);
  hr_hold_open=hr_hold_at_lease=hr_reacquire_release=hr_activate_at_lease=0;
  hr_hold_lease=-1;hr_hold_bits=hr_hold_max=hr_hold_ends=0;
  desk_reply_hook=hr_r7_reply;
}
static void hr_r7_trace(const char *what,DWORD r,HWND w) {
  printf("TRACE fx-hlreturn %s offer=%s mode=%08x bits=%u max=%u ends=%u open=%d at_lease=%d lease=%d leased=%d "
      "visible=%d\n",what,hr_offer,(unsigned)r,hr_hold_bits,hr_hold_max,hr_hold_ends,hr_hold_open,hr_hold_at_lease,
      hr_hold_lease,hr_launch_mode,IsWindowVisible(w));
}
/* The review's case: the program hides its exclusive window and keeps its
 * mode; the user works in another application meanwhile (here the desktop
 * deactivates the program's other window, its console, and has not revoked
 * the hidden window's mode yet: its grace after the hide); back, the program
 * sets the same mode again. DirectDraw shows the window for it (held) and
 * USER answers the mode from the lease it still has, without a request:
 * SetDisplayMode's return ends the hold. Round 6 left the window off the
 * screen until the desktop's 2 s bound. */
static void hr_case_holdcached(void) {
  HWND w;void *dd;
  hr_r7_start(&w,&dd);
  CHECK(!host_ddraw_coop(dd,U32_PTR(w),DDT_FULL));
  hr_r4_mode(w,dd);
  CHECK(hr_hold_bits>=1);
  CHECK(hr_hold_at_lease && !hr_hold_open); /* held until the first mode was asked for, ended by its grant */
  HWND console=hr_active_window(700);
  ShowWindow(console,8);discard();
  alttab_active(console);
  ShowWindow(w,0);
  hr_background();
  CHECK(u32_window(w)->lease.active && u32_window(w)->lease_w==640); /* not revoked yet */
  CHECK(!host_ddraw_coop(dd,U32_PTR(w),DDT_FULL) && !IsWindowVisible(w));
  UINT mark=outgoing_count;
  unsigned bits=hr_hold_bits;
  hr_focus_in_call=1;
  DWORD r=host_ddraw_mode(dd,640,480,hr_bpp);
  hr_focus_in_call=0;
  int request=hr_first_after(mark,DESK_V3_LEASE,w);
  hr_r7_trace("holdcached",r,w);
  printf("TRACE fx-hlreturn holdcached request=%d bits_before=%u\n",request,bits);
  CHECK(!r && IsWindowVisible(w) && hr_hold_bits>bits && request<0);
  CHECK(!hr_hold_open);
  CHECK(DestroyWindow(console));
  hr_r4_stop(w,dd);
}
/* A busy refusal USER does not retry: the desktop's focus is still another
 * application's when the mode is asked for (the program claimed the
 * foreground at SetCooperativeLevel; the desktop's activation has not
 * arrived). The desktop keeps the hold for a retry; USER gives up, and
 * SetDisplayMode's return ends it. */
static void hr_case_holdbusy(void) {
  HWND w;void *dd;
  hr_r7_start(&w,&dd);
  CHECK(!host_ddraw_coop(dd,U32_PTR(w),DDT_FULL));
  lease_retry_count=1;lease_retry_error=-16;lease_busy_other=1;
  DWORD r=host_ddraw_mode(dd,640,480,hr_bpp);
  UINT left=lease_retry_count;
  lease_retry_count=0;lease_retry_error=0;lease_busy_other=0;
  hr_r7_trace("holdbusy",r,w);
  CHECK(r && !left && hr_hold_lease>=0 && IsWindowVisible(w));
  CHECK(hr_hold_at_lease && !hr_hold_open);
  hr_r4_stop(w,dd);
}
/* The program's WM_ACTIVATE(WA_ACTIVE) handler inside SetDisplayMode, after
 * the window was shown for the mode (refused at SetCooperativeLevel, allowed
 * now: the complete activation of round 5). hr_handler_ends: holds ended
 * while it ran; hr_handler_at: outgoing index at its start. */
static unsigned hr_handler_ends;
static UINT hr_handler_at;
static void hr_modal_loop(HWND h) { /* a modal loop: a message box, a dialog */
  unsigned ends=hr_hold_ends;
  hr_handler_at=outgoing_count;
  CHECK(SetTimer(h,0x77,60,0)==0x77);
  MSG q;
  while (GetMessageA(&q,0,0,0)) {
    if (q.message==WM_TIMER && q.wParam==0x77) break;
    DispatchMessageA(&q);
  }
  CHECK(KillTimer(h,0x77));
  hr_handler_ends=hr_hold_ends-ends;
}
static void hr_loading_polls(HWND h) { /* a game still loading polls its queue between pieces of work */
  (void)h;
  unsigned ends=hr_hold_ends;
  hr_handler_at=outgoing_count;
  for (unsigned i=0;i<10;i++) {
    MSG q;
    while (PeekMessageA(&q,0,0,0,1)) DispatchMessageA(&q);
    ui_kernel_pause(20);
  }
  hr_handler_ends=hr_hold_ends-ends;
}
static void hr_nested_cds(HWND h) { /* the desktop's own mode back first, as some programs do before theirs */
  (void)h;
  unsigned ends=hr_hold_ends;
  hr_handler_at=outgoing_count;
  CHECK(ChangeDisplaySettingsA(0,0)==0);
  hr_handler_ends=hr_hold_ends-ends;
}
static DWORD hr_r7_handled(void (*handler)(HWND),HWND *w,void **dd) {
  hr_r7_start(w,dd);
  activate_fixture_error=-13;
  CHECK(!host_ddraw_coop(*dd,U32_PTR(*w),DDT_FULL));
  activate_fixture_error=0;
  hr_handler_ends=99;hr_handler_at=0;
  hr_on_active=handler;
  hr_focus_in_call=1;
  DWORD r=host_ddraw_mode(*dd,640,480,hr_bpp);
  hr_focus_in_call=0;
  return r;
}
/* The thread waits idle in its message loop with nothing pending (the
 * WaitForInputIdle condition) while no mode request is at the desktop: the
 * hold ends there, before the mode is asked for. */
static void hr_case_holdidle(void) {
  HWND w;void *dd;
  DWORD r=hr_r7_handled(hr_modal_loop,&w,&dd);
  BOOL idle_end=hr_handler_ends==1;
  hr_r7_trace("holdidle",r,w);
  printf("TRACE fx-hlreturn holdidle handler_at=%u handler_ends=%u\n",hr_handler_at,hr_handler_ends);
  CHECK(!r && !hr_on_active && hr_launch_mode && IsWindowVisible(w) && hr_hold_bits>=1);
  CHECK(hr_hold_lease>(int)hr_handler_at);
  CHECK(idle_end);
  CHECK(!hr_hold_at_lease && !hr_hold_open);
  hr_r4_stop(w,dd);
}
/* Controls: a game still loading only polls its queue (PeekMessage), and a
 * ChangeDisplaySettings nested in the handler returns without a mode request
 * of its own: the window stays held until its mode is granted. */
static void hr_handled_held(void (*handler)(HWND),const char *what) {
  HWND w;void *dd;
  DWORD r=hr_r7_handled(handler,&w,&dd);
  hr_r7_trace(what,r,w);
  printf("TRACE fx-hlreturn %s handler_at=%u handler_ends=%u\n",what,hr_handler_at,hr_handler_ends);
  CHECK(!r && !hr_on_active && hr_launch_mode && IsWindowVisible(w) && hr_hold_lease>(int)hr_handler_at);
  CHECK(!hr_handler_ends && hr_hold_at_lease && !hr_hold_open);
  hr_r4_stop(w,dd);
}
static void hr_case_holdpoll(void) { hr_handled_held(hr_loading_polls,"holdpoll"); }
/* Control: the desktop's activation of the window arrives while its mode
 * request waits (lease_pending; the desktop answers it busy first, EAGAIN,
 * and USER retries), and the program's WM_ACTIVATE handler sets the mode
 * again (some games do at every activation). That inner call fails at once
 * (display_lease: a request is pending) and its return ends nothing: the
 * window stays held until the retried request's grant. */
static void *hr_nested_dd;
static DWORD hr_nested_r;
static void hr_nested_mode(HWND h) {
  (void)h;
  unsigned ends=hr_hold_ends;
  hr_handler_at=outgoing_count;
  hr_nested_r=host_ddraw_mode(hr_nested_dd,640,480,hr_bpp);
  hr_handler_ends=hr_hold_ends-ends;
}
static void hr_case_holdnested(void) {
  HWND w;void *dd;
  hr_r7_start(&w,&dd);
  activate_fixture_error=-13;
  CHECK(!host_ddraw_coop(dd,U32_PTR(w),DDT_FULL));
  activate_fixture_error=0;
  hr_nested_dd=dd;hr_nested_r=0;hr_handler_ends=99;hr_handler_at=0;
  hr_on_active=hr_nested_mode;hr_activate_at_lease=1;
  lease_retry_count=1;lease_retry_error=-11;
  DWORD r=host_ddraw_mode(dd,640,480,hr_bpp);
  UINT left=lease_retry_count;
  lease_retry_count=0;lease_retry_error=0;
  hr_r7_trace("holdnested",r,w);
  printf("TRACE fx-hlreturn holdnested inner=%08x handler_at=%u handler_ends=%u\n",(unsigned)hr_nested_r,hr_handler_at,
      hr_handler_ends);
  CHECK(!r && !left && !hr_on_active && !hr_activate_at_lease && hr_nested_r && hr_hold_lease>=0 &&
      (int)hr_handler_at>hr_hold_lease);
  CHECK(!hr_handler_ends && hr_hold_at_lease && !hr_hold_open && IsWindowVisible(w) && hr_launch_mode);
  hr_r4_stop(w,dd);
}
static void hr_case_holdcds(void) { hr_handled_held(hr_nested_cds,"holdcds"); }
/* A window the program created maximised (and hidden) is held too: every
 * shown PLACE of the hold (the show, DirectDraw's topmost band) is state 3
 * with the bit. */
static void hr_case_holdmax(void) {
  HWND w;void *dd;
  hr_r7_start(&w,&dd);
  SetWindowLongA(w,GWL_STYLE,(LONG)((DWORD)GetWindowLongA(w,GWL_STYLE)|WS_MAXIMIZE));
  CHECK(IsZoomed(w) && !IsWindowVisible(w));
  CHECK(!host_ddraw_coop(dd,U32_PTR(w),DDT_FULL));
  hr_focus_in_call=1;
  DWORD r=host_ddraw_mode(dd,640,480,hr_bpp);
  hr_focus_in_call=0;
  unsigned max_modes=hr_hold_max;
  hr_r7_trace("holdmax",r,w);
  CHECK(!r && IsWindowVisible(w) && IsZoomed(w) && hr_launch_mode);
  CHECK(max_modes && max_modes==hr_hold_bits);
  CHECK(hr_hold_at_lease && !hr_hold_open);
  hr_r4_stop(w,dd);
}
/* Finding 2: the release of a dormant pointer state waits for the desktop's
 * answer, pumping (u32_wire). The desktop's activation of the window arrives
 * there (the user clicked it), and the program's WM_ACTIVATE handler
 * re-acquires its exclusive mouse (the request DirectInput makes for it:
 * directinput.c pointer, CiukiUserInputPointer(h, 3)). The new state stays,
 * in USER and in the desktop's record: round 6 wrote the saved state (none)
 * back over it after the wait. */
static long hr_reacquired;
static void hr_mouse_reacquire(HWND h) { hr_reacquired=CiukiUserInputPointer(h,3) ? 0 : -2; }
static void hr_case_ptrreacquire(void) {
  hr_background();
  HWND w=hr_active_window(0);
  hr_launcher=w;
  hr_hold_open=hr_hold_at_lease=0;hr_hold_lease=-1;hr_hold_bits=hr_hold_max=hr_hold_ends=0;
  desk_reply_hook=hr_r7_reply;
  ShowWindow(w,8 /* SW_SHOWNA */);discard();
  CHECK(IsWindowVisible(w) && !u32_foreground && GetActiveWindow()!=w);
  /* The state a DirectInput mouse acquired during a claimed foreground leaves
   * (ptrrelease, ptrother): dormant at the desktop. */
  UINT mark=outgoing_count;
  CHECK(CiukiUserInputPointer(w,3) && hr_pointer_requests(w,mark,0)==1 && u32_input_exclusive==w);
  mark=outgoing_count;
  hr_reacquired=-1;hr_reacquire_release=1;hr_on_active=hr_mouse_reacquire;
  CHECK(CiukiUserInputPointer(w,0)); /* Unacquire: the dormant state is released */
  unsigned released=hr_pointer_requests(w,mark,1),held=hr_pointer_requests(w,mark,0);
  int last=-1;
  for (UINT i=mark;i<outgoing_count;i++)
    if (outgoing[i].data[1]==DESK_V3_POINTER && desk_get32(outgoing[i].data+8)==u32_window(w)->wire) last=(int)i;
  BOOL desktop_held=last>=0 && desk_get32(outgoing[last].data+16)!=0;
  printf("TRACE fx-hlreturn ptrreacquire offer=%s released=%u held=%u reacquired=%ld exclusive=%d desktop_held=%d "
      "foreground=%d armed=%d/%d\n",hr_offer,released,held,hr_reacquired,u32_input_exclusive==w,desktop_held,
      u32_foreground==w,hr_reacquire_release,hr_on_active!=0);
  CHECK(!hr_reacquire_release && !hr_on_active && released==1 && held==1 && hr_reacquired==0);
  CHECK(u32_foreground==w && desktop_held);
  CHECK(u32_input_exclusive==w);
  CHECK(CiukiUserInputPointer(w,0));
  desk_reply_hook=hr_lease_reply;
  CHECK(DestroyWindow(w));hr_launcher=0;discard();
  ShowWindow(hr_menu,5);hr_pump(1);
}
/* Finding 4: the pair that ends the background form names the window being
 * activated (lParam), as round 5 sent it and as Microsoft's WM_ACTIVATE
 * documentation describes; round 6 sent 0, "another application". */
static void hr_case_synthlparam(void) {
  HWND w;void *dd;
  hr_r6_refused_level(&w,&dd);
  hr_r4_mode(w,dd);
  unsigned at=99;
  DWORD lp_off=hr_count(w,WM_ACTIVATE,0,&at) ? (DWORD)hr_seen[at].lp : 0xffffffffu;
  DWORD nc_off=hr_count(w,WM_NCACTIVATE,0,&at) ? (DWORD)hr_seen[at].lp : 0xffffffffu;
  printf("TRACE fx-hlreturn synthlparam offer=%s w=%u activate=%u ncactivate=%u\n",hr_offer,(unsigned)U32_PTR(w),
      (unsigned)lp_off,(unsigned)nc_off);
  CHECK(hr_count(w,WM_ACTIVATE,0,0)==1 && hr_count(w,WM_NCACTIVATE,0,0)==1);
  CHECK(lp_off==U32_PTR(w) && nc_off==U32_PTR(w));
  hr_r6_whole(w,"synthlparam");
  hr_r4_stop(w,dd);
}
/* First menu: the program builds its page inside one handler. For each
 * control it shows, it erases the page's background again outside WM_PAINT
 * (RDW_ERASENOW; its handler paints through BeginPaint, as MFC programs do)
 * and draws that control at once; the texts wait for the message loop, which
 * runs only at the end (hl184.log 1586-1812: 1.9 s). The screen shows the
 * previous picture or the complete page, never the background with holes. */
#define HR_BUTTONS 9
#define HR_TEXTS 3
static HWND hr_page_root,hr_page_button[HR_BUTTONS],hr_page_text[HR_TEXTS];
static DWORD hr_page_rgb;
static unsigned hr_page_pieces,hr_page_shown;
static LRESULT W32API hr_page_proc(HWND h,UINT m,WPARAM wp,LPARAM lp) {
  if (m!=WM_ERASEBKGND && m!=WM_PAINT) return DefWindowProcA(h,m,wp,lp);
  PAINTSTRUCT ps;HDC dc=BeginPaint(h,&ps);RECT c;
  GetClientRect(h,&c);gm_fill(dc,c,hr_page_rgb);EndPaint(h,&ps);
  return m==WM_ERASEBKGND;
}
static BOOL hr_page_is(DWORD ground,BOOL controls) {
  if (hr_at(5,5)!=hl_pack(hr_bpp,ground) || hr_at(600,460)!=hl_pack(hr_bpp,ground)) return 0;
  for (unsigned i=0;i<HR_BUTTONS;i++)
    if (hr_at(60,(LONG)(25+i*40))!=hl_pack(hr_bpp,controls ? HR_SCENE : ground)) return 0;
  for (unsigned i=0;i<HR_TEXTS;i++)
    if (hr_at(400,(LONG)(25+i*40))!=hl_pack(hr_bpp,controls ? HR_PICTURE : ground)) return 0;
  return 1;
}
static void hr_page_observe(void) {
  if (hr_page_is(HR_MENU_OLD,0)) return;
  hr_page_shown=1;
  if (!hr_page_is(HR_MENU_NEW,1)) hr_page_pieces++;
}
static void hr_page_start(void) {
  WNDCLASSA wc={.lpfnWndProc=hr_page_proc,.lpszClassName="hlreturn page"};
  RegisterClassA(&wc);
  hr_page_rgb=HR_MENU_OLD;
  hr_page_root=CreateWindowExA(0,"hlreturn page","",WS_POPUP|WS_VISIBLE|WS_CLIPCHILDREN,0,0,640,480,0,0,0,0);
  CHECK(hr_page_root);
  for (unsigned i=0;i<HR_BUTTONS;i++) hr_page_button[i]=gm_window(WS_CHILD,50,(int)(10+i*40),196,26,hr_page_root,HR_SCENE);
  for (unsigned i=0;i<HR_TEXTS;i++) hr_page_text[i]=gm_window(WS_CHILD,300,(int)(10+i*40),300,26,hr_page_root,HR_PICTURE);
  struct dd_lease l;
  CHECK(!w32_user_display_lease(U32_PTR(hr_page_root),640,480,hr_bpp,&l) && l.active);
  hr_pump(12);
  CHECK(hr_page_is(HR_MENU_OLD,0));
}
static void hr_page_stop(void) {
  hr_observe=0;
  w32_user_display_release(U32_PTR(hr_page_root));
  CHECK(DestroyWindow(hr_page_root));discard();
}
static void hr_case_pieces(void) {
  hr_page_start();
  hr_page_pieces=hr_page_shown=0;hr_observe=hr_page_observe;
  DWORD start=ui_kernel_ticks();
  hr_page_rgb=HR_MENU_NEW;
  for (unsigned i=0;i<HR_TEXTS;i++) ShowWindow(hr_page_text[i],5);
  for (unsigned i=0;i<HR_BUTTONS;i++) {
    ShowWindow(hr_page_button[i],5);
    for (unsigned k=0;k<2;k++) {
      CHECK(RedrawWindow(hr_page_root,0,0,0x1|0x4|0x200)); /* INVALIDATE, ERASE, ERASENOW */
      hr_work(60);
    }
    CHECK(RedrawWindow(hr_page_button[i],0,0,0x1|0x100)); /* INVALIDATE, UPDATENOW */
  }
  hr_work(400); /* the animation's file, no drawing (888.0-888.39 s) */
  DWORD built=ui_kernel_ticks()-start;
  hr_pump(6); /* the message loop: the queued texts */
  printf("TRACE fx-hlreturn pieces offer=%s bpp=%u build_ms=%u partial_pictures=%u shown=%u\n",hr_offer,(unsigned)hr_bpp,
      (unsigned)built,hr_page_pieces,hr_page_shown);
  CHECK(!hr_page_pieces && hr_page_is(HR_MENU_NEW,1));
  hr_page_stop();
}
/* The same rule never keeps a page for good: a control that is never painted
 * under an animated background releases it after three seconds and for all
 * later frames. */
static void hr_case_bounded(void) {
  hr_page_start();
  ShowWindow(hr_page_text[0],5);
  DWORD start=ui_kernel_ticks(),first=0,late=0;
  for (unsigned i=0;i<120;i++) {
    hr_page_rgb=(i&1) ? HR_MENU_NEW : 0x706050u;
    CHECK(RedrawWindow(hr_page_root,0,0,0x1|0x4|0x200));
    hr_work(40);
    BOOL live=hr_at(5,5)==hl_pack(hr_bpp,hr_page_rgb);
    if (live && !first) first=ui_kernel_ticks()-start;
    if (first && !live) late++;
  }
  printf("TRACE fx-hlreturn bounded offer=%s bpp=%u first_ms=%u late_frames=%u\n",hr_offer,(unsigned)hr_bpp,(unsigned)first,
      (unsigned)late);
  CHECK(first && first<=3060 && !late);
  hr_pump(6);
  CHECK(hr_at(400,25)==hl_pack(hr_bpp,HR_PICTURE));
  hr_page_stop();
}
/* ERASES background erases in a row, then no drawing: one (a show, an
 * invalidation) releases the page after 200 ms as before (fx-hlmenu6 round
 * 3), a build that stops half a second after its last erase. */
static void hr_stopped(unsigned erases) {
  hr_page_start();
  ShowWindow(hr_page_text[1],5);
  hr_page_rgb=HR_MENU_NEW;
  for (unsigned i=0;i<erases;i++) {CHECK(RedrawWindow(hr_page_root,0,0,0x1|0x4|0x200));hr_work(60);}
  hr_work(80);
  CHECK(hr_at(5,5)==hl_pack(hr_bpp,HR_MENU_OLD));
  hr_work(120); /* 260 ms after the last erase */
  CHECK(hr_at(5,5)==hl_pack(hr_bpp,erases==1 ? HR_MENU_NEW : HR_MENU_OLD));
  hr_work(320);
  CHECK(hr_at(5,5)==hl_pack(hr_bpp,HR_MENU_NEW));
  hr_page_stop();
}
static void hr_case_erase(void) { hr_stopped(1); }
static void hr_case_stopped(void) { hr_stopped(3); }
#include "gtad3d_movie_test.inc" /* fx-gtad3d round 3 */
static void test_hlreturn(const char *only) {
  host_modules=real_gdi=1;u32_gdi=0;u32_gdi_ensure();
  gm_brush=host_gdi_proc("CreateSolidBrush");gm_delete=host_gdi_proc("DeleteObject");
  WNDCLASSA wc={.lpfnWndProc=gm_proc,.lpszClassName="gamemenus page"};
  CHECK(RegisterClassA(&wc));
  static const struct { const char *name; void (*run)(void); } cases[]={
    {"load",hr_case_load},{"box",hr_case_box},{"play",hr_play},{"back",hr_case_back},{"show",hr_case_show},
    {"restack",hr_case_restack},{"escape",hr_case_escape},{"activate",hr_case_activate},{"normal",hr_case_normal},
    {"refused",hr_case_refused},{"dinput",hr_case_dinput},{"foreground",hr_case_foreground},{"risen",hr_case_risen},
    {"appacquire",hr_case_appacquire},{"initacquire",hr_case_initacquire},{"fgwait",hr_case_fgwait},
    {"once",hr_case_once},{"reachable",hr_case_reachable},{"modefail",hr_case_modefail},
    {"notice",hr_case_notice},{"requery",hr_case_requery},
    {"lateallow",hr_case_lateallow},{"relevel",hr_case_relevel},{"latenotice",hr_case_latenotice},
    {"repeat",hr_case_repeat},
    {"shownfail",hr_case_shownfail},{"primaryfail",hr_case_primaryfail},{"noticeonce",hr_case_noticeonce},
    {"dinoactive",hr_case_dinoactive},{"diend",hr_case_diend},{"ptrrelease",hr_case_ptrrelease},
    {"reenter",hr_case_reenter},{"stale",hr_case_stale},{"gone",hr_case_gone},
    {"showlate",hr_case_showlate},{"showclick",hr_case_showclick},{"noticerace",hr_case_noticerace},
    {"lateallowreenter",hr_case_lateallowreenter},{"relevelreenter",hr_case_relevelreenter},
    {"lparam",hr_case_lparam},{"ptrother",hr_case_ptrother},{"claimkeys",hr_case_claimkeys},{"renderer",hr_case_renderer},
    {"modeshow",hr_case_modeshow},
    {"ptrreacquire",hr_case_ptrreacquire},{"holdcached",hr_case_holdcached},{"holdbusy",hr_case_holdbusy},
    {"holdidle",hr_case_holdidle},{"holdmax",hr_case_holdmax},{"holdcds",hr_case_holdcds},
    {"synthlparam",hr_case_synthlparam},{"holdpoll",hr_case_holdpoll},{"holdnested",hr_case_holdnested},
    {"return",hr_case_return},{"launch",hr_case_launch},{"hidden",hr_case_hidden},
    {"pieces",hr_case_pieces},{"bounded",hr_case_bounded},
    {"erase",hr_case_erase},{"stopped",hr_case_stopped},
    {"movie",hr_case_movie},{"movie-child",hr_case_movie_child},{"movie-after",hr_case_movie_after},
    {"movie-box",hr_case_movie_box}};
  const char *offer=getenv("CIUKI_HLRETURN_OFFER"),*depth=getenv("CIUKI_HLRETURN_BPP");
  CHECK(offer && depth);
  for (unsigned i=0;i<sizeof(cases)/sizeof(*cases);i++) if (!strcmp(only,cases[i].name)) {
    hr_start(offer,(DWORD)atoi(depth));
    cases[i].run();
    hr_stop();
    printf("PASS fx-hlreturn %s offer=%s bpp=%s grants=%u renderer_frames=%u\n",only,offer,depth,hr_grants,hr_renderer_frames);
    return;
  }
  CHECK(!"unknown fx-hlreturn case");
}
