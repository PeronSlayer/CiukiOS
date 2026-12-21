/* fx-hltrain: the USER/GDI lock order when a program opens OpenGL while
 * another of its threads draws from inside USER.
 *
 * Trial upd13h (boot 128), Half-Life's launcher, Training: hw.dll called
 * ChoosePixelFormat on the main thread; gdi32 took GDI's lock and asked USER
 * for the full-screen mode (w32_user_display_mode, USER's lock). The
 * launcher's animation thread (comctl32 SysAnimate32) held USER's lock and
 * waited for GDI's. Neither ran again: "warning check=user-lock-wait" on the
 * main thread, kind=word on a word of gdi32's data for the other, until the
 * owner ended the task a minute later.
 *
 * Here a thread holds USER's lock for as long as the test wants (the
 * animation thread inside a USER call) while a second thread makes the
 * engine's calls. They return; before, the first of them never did.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
static pthread_mutex_t hltrain_m=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t hltrain_c=PTHREAD_COND_INITIALIZER;
static int hltrain_stage;
static _Thread_local DWORD hltrain_self;
static DWORD hltrain_tid(void) { return 7100u+hltrain_self; }
static void hltrain_pause(DWORD ms) { (void)ms;usleep(1000); }
static void hltrain_set(int stage) {
  pthread_mutex_lock(&hltrain_m);hltrain_stage=stage;pthread_cond_broadcast(&hltrain_c);pthread_mutex_unlock(&hltrain_m);
}
static void hltrain_wait(int stage) {
  pthread_mutex_lock(&hltrain_m);
  while (hltrain_stage<stage) pthread_cond_wait(&hltrain_c,&hltrain_m);
  pthread_mutex_unlock(&hltrain_m);
}
static void *hltrain_animation(void *arg) {
  (void)arg;hltrain_self=1;
  u32_lock();
  hltrain_set(1);
  hltrain_wait(2);
  u32_unlock(0);
  return 0;
}
static struct { DWORD dc;int chosen,described;BOOL mode;DWORD values[3]; } hltrain_engine_result;
static void *hltrain_engine(void *arg) {
  (void)arg;hltrain_self=2;
  int(W32API *choose)(DWORD,const void *)=host_gdi_proc("ChoosePixelFormat");
  int(W32API *describe)(DWORD,int,unsigned,void *)=host_gdi_proc("DescribePixelFormat");
  BOOL(W32API *gamma)(DWORD,void *)=host_gdi_proc("GetDeviceGammaRamp");
  /* PIXELFORMATDESCRIPTOR: nSize 40, nVersion 1, PFD_DRAW_TO_WINDOW |
   * PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER, RGBA, 16 colour and depth bits. */
  uint8_t want[40]={40,0,1,0,0x25,0,0,0,0,16},got[40];
  static uint16_t ramp[3][256];
  want[23]=16;
  hltrain_engine_result.chosen=choose(hltrain_engine_result.dc,want);
  hltrain_engine_result.described=describe(hltrain_engine_result.dc,1,40,got);
  (void)gamma(hltrain_engine_result.dc,ramp);
  hltrain_engine_result.mode=w32_user_display_mode(hltrain_engine_result.values);
  return 0;
}
/* A section of the launcher's menu: a full-screen page shown above the
 * launcher, whose handlers draw it some time later and in parts (they load
 * and blit bitmaps). Windows 98 leaves the screen as it is until they draw;
 * the trial showed the screen "refreshing" first (the page's fresh surface,
 * black, composed at its show). The same over a resident primary (the
 * trial's path, production USER and gdi32 against the VRAM model). */
static LRESULT W32API hltrain_page_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  if (m == WM_ERASEBKGND) return 1; /* handled, nothing drawn yet */
  if (m == WM_PAINT) { PAINTSTRUCT ps; BeginPaint(h, &ps); EndPaint(h, &ps); return 0; }
  return DefWindowProcA(h, m, wp, lp);
}
static void hltrain_draw(HWND h, RECT r, uint32_t rgb) {
  HDC dc = GetDC(h);
  CHECK(dc);
  gm_fill(dc, r, rgb);
  CHECK(ReleaseDC(h, dc));
}
static void test_hltrain_unpainted(DWORD bpp) {
  gm_brush = host_gdi_proc("CreateSolidBrush");
  gm_delete = host_gdi_proc("DeleteObject");
  CHECK(gm_brush && gm_delete);
  WNDCLASSA wc = {0};
  wc.lpfnWndProc = gm_proc;
  wc.lpszClassName = "gamemenus page";
  RegisterClassA(&wc);
  wc.lpfnWndProc = hltrain_page_proc;
  wc.lpszClassName = "hltrain section";
  RegisterClassA(&wc);
  HWND page = gm_window(WS_VISIBLE | WS_POPUP | WS_CLIPCHILDREN, 0, 0, 640, 480, 0, 0x203040);
  u32_pump();
  struct dd_lease l;
  CHECK(w32_user_display_lease((uintptr_t)page, 640, 480, bpp, &l) == 0 && l.active && l.bpp == bpp);
  gm_scanout_pitch = l.pitch; gm_scanout_bpp = bpp; gm_scanout_w = 640; gm_scanout_h = 480;
  memset(gm_scanout, 0x5a, sizeof(gm_scanout));
  InvalidateRect(page, 0, 1);
  gm_settle(); ui_kernel_pause(300); gm_settle();
  CHECK(gm_scan_is((RECT){0, 0, 640, 480}, 0x203040));
  /* The section is shown; its handlers have drawn nothing yet. */
  HWND section = CreateWindowExA(0, "hltrain section", "", WS_POPUP, 0, 0, 640, 480, 0, 0, 0, 0);
  CHECK(section);
  struct u32_window *sw = u32_window(section);
  CHECK(sw); sw->redraw = 1;
  ShowWindow(section, 5 /* SW_SHOW */);
  gm_settle();
  BOOL kept = gm_scan_is((RECT){0, 0, 640, 480}, 0x203040); /* before: black */
  /* Its background arrives for the upper part ... */
  hltrain_draw(section, (RECT){0, 0, 640, 200}, 0x00ff00);
  gm_settle();
  BOOL upper = gm_scan_is((RECT){0, 0, 640, 200}, 0x00ff00) && gm_scan_is((RECT){0, 200, 640, 480}, 0x203040);
  /* ... a control far below it ... */
  hltrain_draw(section, (RECT){50, 400, 246, 426}, 0xff0000);
  gm_settle();
  BOOL control = gm_scan_is((RECT){50, 400, 246, 426}, 0xff0000) && gm_scan_is((RECT){0, 0, 640, 200}, 0x00ff00);
  /* Round 2: between and beside the two painted parts the launcher stays
   * (before: the page's fresh surface, black, inside their bounding box). */
  BOOL between = gm_scan_is((RECT){0, 200, 640, 400}, 0x203040) && gm_scan_is((RECT){246, 400, 640, 426}, 0x203040) &&
                 gm_scan_is((RECT){0, 400, 50, 426}, 0x203040) && gm_scan_is((RECT){0, 426, 640, 480}, 0x203040);
  /* A message box over that gap, shown, painted and closed: what it covered
   * is composed again, the launcher where the page has drawn nothing (the
   * page's black surface before). */
  HWND note = gm_window(WS_POPUP, 100, 250, 200, 50, 0, 0x445566);
  ShowWindow(note, 5);
  gm_settle();
  between = between && gm_scan_is((RECT){100, 250, 300, 300}, 0x445566);
  CHECK(DestroyWindow(note));
  gm_settle();
  between = between && gm_scan_is((RECT){0, 200, 640, 400}, 0x203040) && gm_scan_is((RECT){50, 400, 246, 426}, 0xff0000) &&
            gm_scan_is((RECT){0, 0, 640, 200}, 0x00ff00);
  /* ... and the rest. */
  hltrain_draw(section, (RECT){0, 200, 640, 400}, 0x00ff00);
  hltrain_draw(section, (RECT){0, 426, 640, 480}, 0x00ff00);
  hltrain_draw(section, (RECT){0, 400, 50, 426}, 0x00ff00);
  hltrain_draw(section, (RECT){246, 400, 640, 426}, 0x00ff00);
  gm_settle();
  BOOL whole = gm_scan_is((RECT){0, 0, 640, 400}, 0x00ff00) && gm_scan_is((RECT){50, 400, 246, 426}, 0xff0000) &&
               gm_scan_is((RECT){0, 426, 640, 480}, 0x00ff00);
  /* Closed: the launcher is back everywhere. */
  ShowWindow(section, 0);
  gm_settle();
  BOOL closed = gm_scan_is((RECT){0, 0, 640, 480}, 0x203040);
  /* Shown again: its surface still holds its picture, on the screen at once. */
  ShowWindow(section, 5);
  gm_settle();
  BOOL again = gm_scan_is((RECT){0, 0, 640, 400}, 0x00ff00) && gm_scan_is((RECT){50, 400, 246, 426}, 0xff0000);
  CHECK(DestroyWindow(section));
  gm_settle();
  BOOL destroyed = gm_scan_is((RECT){0, 0, 640, 480}, 0x203040);
  printf("TRACE fx-hltrain section %u bpp: kept=%d upper=%d control=%d between=%d whole=%d closed=%d again=%d destroyed=%d\n",
         (unsigned)bpp, kept, upper, control, between, whole, closed, again, destroyed);
  CHECK(kept && upper && control && between && whole && closed && again && destroyed);
  w32_user_display_release((uintptr_t)page);
  u32_flush_now();
  gm_scanout_pitch = 0;
  CHECK(DestroyWindow(page));
  discard();
  UnregisterClassA("gamemenus page", 0);
  UnregisterClassA("hltrain section", 0);
}
static void test_hltrain_unpainted_resident(unsigned bpp, DWORD(W32API *brush)(DWORD), BOOL(W32API *remove)(DWORD)) {
  DWORD red=bpp==16 ? 0xf800u : 0xff0000u, green=bpp==16 ? 0x7e0u : 0xff00u, blue=bpp==16 ? 0x1fu : 0xffu;
  resident_model_reset();resident_model_bpp=bpp;
  HWND root=CreateWindowExA(0,"USER fixture","HalfLifeLauncher",WS_VISIBLE|WS_POPUP,0,0,640,480,0,0,0,0);
  CHECK(root);u32_pump();ValidateRect(root,0);
  struct u32_window *w=u32_window(root);CHECK(w);
  hl_fill(w,(RECT){0,0,640,480},0xff0000);
  struct dd_lease l;CHECK(!w32_user_display_lease(U32_PTR(root),640,480,bpp,&l) && l.active);
  u32_flush_now();
  CHECK(MsgWaitForMultipleObjects(0,0,0,1000,QS_ALLINPUT)==W32_WAIT_TIMEOUT);
  CHECK(resident_model_shown && resident_model_pixel(320,240)==red);
  /* The New Game page: a full-screen dialog, shown before it has drawn. */
  HWND section=CreateWindowExA(0,"USER fixture","New Game",WS_POPUP,0,0,640,480,0,0,0,0);
  CHECK(section);u32_pump();
  struct u32_window *d=u32_window(section);CHECK(d);
  CHECK(!ShowWindow(section,5));u32_pump();ValidateRect(section,0);ValidateRect(root,0);
  hl_flushes(6,20);
  CHECK(resident_model_shown);
  BOOL kept=resident_model_pixel(5,5)==red && resident_model_pixel(320,240)==red && resident_model_pixel(639,479)==red;
  HDC dc=GetDC(section);CHECK(dc);
  DWORD b=brush(0x00ff00);RECT upper={0,0,640,200};
  CHECK(b && u32_gdi->fill(dc,&upper,(HBRUSH)(uintptr_t)b));u32_damage(d,upper);
  hl_flushes(6,20);
  BOOL part=resident_model_pixel(5,5)==green && resident_model_pixel(600,190)==green && resident_model_pixel(320,240)==red &&
      resident_model_pixel(639,479)==red;
  /* Round 2: a control painted before the background around it. */
  CHECK(remove(b));b=brush(0xff0000);RECT button={50,400,246,426};
  CHECK(b && u32_gdi->fill(dc,&button,(HBRUSH)(uintptr_t)b));u32_damage(d,button);
  hl_flushes(6,20);
  BOOL between=resident_model_pixel(100,410)==blue && resident_model_pixel(5,5)==green && resident_model_pixel(320,300)==red &&
      resident_model_pixel(300,410)==red && resident_model_pixel(639,479)==red;
  CHECK(remove(b));b=brush(0x00ff00);
  RECT lower={0,200,640,480};
  CHECK(b && u32_gdi->fill(dc,&lower,(HBRUSH)(uintptr_t)b));u32_damage(d,lower);
  CHECK(remove(b));b=brush(0xff0000);
  CHECK(b && u32_gdi->fill(dc,&button,(HBRUSH)(uintptr_t)b));u32_damage(d,button);
  hl_flushes(6,20);
  BOOL whole=resident_model_pixel(5,5)==green && resident_model_pixel(320,240)==green && resident_model_pixel(639,479)==green &&
      resident_model_pixel(100,410)==blue;
  CHECK(ReleaseDC(section,dc) && remove(b));
  CHECK(DestroyWindow(section));u32_pump();
  hl_flushes(6,20);
  BOOL closed=resident_model_shown && resident_model_pixel(5,5)==red && resident_model_pixel(320,240)==red &&
      resident_model_pixel(100,410)==red && resident_model_pixel(639,479)==red;
  printf("TRACE fx-hltrain resident section %u bpp: kept=%d part=%d between=%d whole=%d closed=%d\n",bpp,kept,part,between,whole,closed);
  CHECK(kept && part && between && whole && closed);
  w32_user_display_release(U32_PTR(root));
  CHECK(DestroyWindow(root));u32_pump();discard();
}
/* Round 2: the game runs (hw.dll's OpenGL window covers the leased screen
 * and presents its own frames) while the launcher's window is still there
 * below it and its animation thread still draws into it with GetDC. Nothing
 * of the launcher may reach the screen: on Windows 98 a window covered by
 * another has an empty visible region and its DC draws nothing. */
static void test_hltrain_covered_launcher(DWORD bpp) {
  gm_brush = host_gdi_proc("CreateSolidBrush");
  gm_delete = host_gdi_proc("DeleteObject");
  WNDCLASSA wc = {0};
  wc.lpfnWndProc = gm_proc;
  wc.lpszClassName = "gamemenus page";
  RegisterClassA(&wc);
  HWND page = gm_window(WS_VISIBLE | WS_POPUP | WS_CLIPCHILDREN, 0, 0, 640, 480, 0, 0x203040);
  HWND logo = gm_window(WS_CHILD | WS_VISIBLE, 20, 20, 200, 60, page, 0x101010);
  u32_pump();
  struct dd_lease l;
  CHECK(w32_user_display_lease((uintptr_t)page, 640, 480, bpp, &l) == 0 && l.active);
  gm_scanout_pitch = l.pitch; gm_scanout_bpp = bpp; gm_scanout_w = 640; gm_scanout_h = 480;
  InvalidateRect(page, 0, 1);
  gm_settle(); ui_kernel_pause(300); gm_settle();
  /* The engine's window: full screen, a pixel format selected, frames presented. */
  HWND game = gm_window(WS_POPUP, 0, 0, 640, 480, 0, 0x000000);
  struct u32_window *gw = u32_window(game);
  CHECK(gw); gw->pixel_format = 1;
  ShowWindow(game, 5);
  gm_settle();
  w32_user_display_presented(l.token, l.generation);
  gm_settle();
  memset(gm_scanout, 0x77, sizeof(gm_scanout)); /* the game's frame, as the kernel shows it */
  UINT frames = gm_scanout_frames;
  for (UINT i = 0; i < 6; i++) { /* the animation thread's frames */
    hltrain_draw(logo, (RECT){0, 0, 200, 60}, 0x00ff00 + i);
    hltrain_draw(page, (RECT){300, 300, 400, 340}, 0xff0000 + i);
    gm_settle();
    w32_user_display_presented(l.token, l.generation);
  }
  BOOL untouched = gm_scanout_frames == frames;
  for (size_t i = 0; untouched && i < (size_t)l.pitch * 480; i++)
    if (gm_scanout[i] != 0x77) untouched = 0;
  printf("TRACE fx-hltrain covered launcher %u bpp: frames=%u untouched=%d\n", (unsigned)bpp, gm_scanout_frames - frames, untouched);
  CHECK(untouched);
  CHECK(DestroyWindow(game));
  w32_user_display_release((uintptr_t)page);
  u32_flush_now();
  gm_scanout_pitch = 0;
  CHECK(DestroyWindow(page));
  discard();
  UnregisterClassA("gamemenus page", 0);
}
static void test_hltrain_sections(void) {
  if (!host_gdi_proc) return;
  BOOL saved_modules=host_modules,saved_real=real_gdi;
  host_modules=real_gdi=1;
  u32_gdi=0;u32_gdi_ensure(); /* the production gdi32 adapter, as test_hl_primary_surface */
  CHECK(u32_gdi && u32_gdi!=&test_gdi);
  test_hltrain_unpainted(16);
  test_hltrain_unpainted(32);
  test_hltrain_covered_launcher(16);
  test_hltrain_covered_launcher(32);
  puts("PASS fx-hltrain round 2 USER covered launcher: drawing into a window the game's OpenGL window covers never reaches the leased screen");
  resident_model_enabled=1;
  DWORD(W32API *brush)(DWORD)=host_gdi_proc("CreateSolidBrush");
  BOOL(W32API *remove)(DWORD)=host_gdi_proc("DeleteObject");
  CHECK(brush && remove);
  for (unsigned bpp=16;bpp<=32;bpp+=16) test_hltrain_unpainted_resident(bpp,brush,remove);
  resident_model_reset();resident_model_enabled=0;
  u32_set_gdi(&test_gdi);host_modules=saved_modules;real_gdi=saved_real;
  puts("PASS fx-hltrain USER sections: a full-screen page shown above the leased launcher leaves the screen as it is until "
       "its handlers draw, appears exactly where they have drawn (the launcher stays between separately painted parts), "
       "uncovers the launcher when closed (RAM and resident composition, 16/32 bpp)");
}
static void test_hltrain(void) {
  if (!host_gdi_proc) return;
  BOOL saved_modules=host_modules;
  host_modules=1; /* the kernel's display query answers (as in test_quake3) */
  DWORD(W32API *display)(void)=host_gdi_proc("w32_gdi_display_dc");
  BOOL(W32API *delete_dc)(DWORD)=host_gdi_proc("DeleteDC");
  CHECK(display && delete_dc && host_gdi_proc("ChoosePixelFormat") && host_gdi_proc("DescribePixelFormat") &&
        host_gdi_proc("GetDeviceGammaRamp"));
  /* The published mode follows ChangeDisplaySettings in both directions. */
  uint8_t dm[156];q3_devmode(dm,148,0x80000|0x100000,640,480,0);
  DWORD mode[3]={0,0,0};
  CHECK(!w32_user_display_mode(mode));
  CHECK(ChangeDisplaySettingsA(dm,4)==0);
  CHECK(w32_user_display_mode(mode) && mode[0]==640 && mode[1]==480 && mode[2]==32);
  CHECK(w32_user_display_mode(0));
  struct u32_backend saved=u32_backend,model=u32_backend;
  model.tid=hltrain_tid;model.pause=hltrain_pause;
  hltrain_self=0;hltrain_stage=0;
  memset(&hltrain_engine_result,0,sizeof(hltrain_engine_result));
  hltrain_engine_result.dc=display();
  CHECK(hltrain_engine_result.dc);
  u32_set_backend(&model);
  pthread_t animation,engine;
  CHECK(!pthread_create(&animation,0,hltrain_animation,0));
  hltrain_wait(1); /* USER is held by the other thread from here on */
  CHECK(!u32_try_lock());
  /* Like run()'s ucontext stack, this worker calls the 32-bit syscall
   * boundary. A default x86-64 pthread stack truncates its display-query
   * record address. Keep the actual query and gate, with a low stack and
   * guard pages; pthread_attr_setstack leaves guard ownership to us. */
  size_t page=(size_t)sysconf(_SC_PAGESIZE),stack_bytes=4u*1024u*1024u;
  void *stack=mmap(0,stack_bytes+2*page,PROT_NONE,MAP_PRIVATE|MAP_ANONYMOUS|MAP_32BIT,-1,0);
  CHECK(stack!=MAP_FAILED && !mprotect((char *)stack+page,stack_bytes,PROT_READ|PROT_WRITE));
  pthread_attr_t attr;
  CHECK(!pthread_attr_init(&attr));
  CHECK(!pthread_attr_setstack(&attr,(char *)stack+page,stack_bytes));
  CHECK(!pthread_create(&engine,&attr,hltrain_engine,0));
  CHECK(!pthread_attr_destroy(&attr));
  struct timespec until;
  clock_gettime(CLOCK_REALTIME,&until);until.tv_sec+=10;
  int joined=pthread_timedjoin_np(engine,0,&until);
  CHECK(!joined); /* before: ChoosePixelFormat waited for USER under GDI's lock */
  CHECK(!u32_try_lock()); /* ... and USER was held the whole time */
  hltrain_set(2);
  pthread_join(animation,0);
  if (joined) pthread_join(engine,0);
  CHECK(!munmap(stack,stack_bytes+2*page));
  u32_set_backend(&saved);
  CHECK(hltrain_engine_result.chosen>0 && hltrain_engine_result.described>0);
  CHECK(hltrain_engine_result.mode && hltrain_engine_result.values[0]==640 &&
        hltrain_engine_result.values[1]==480 && hltrain_engine_result.values[2]==32);
  CHECK(delete_dc(hltrain_engine_result.dc));
  CHECK(ChangeDisplaySettingsA(0,0)==0 && !w32_user_display_mode(mode));
  CHECK(u32_try_lock());u32_unlock(0);
  host_modules=saved_modules;
  puts("PASS fx-hltrain USER: ChoosePixelFormat, DescribePixelFormat, the device gamma ramp and the full-screen mode query return while another thread holds USER's lock (no GDI -> USER wait)");
}
