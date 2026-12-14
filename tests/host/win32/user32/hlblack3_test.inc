/* fx-hlblack3: trial upd13g, Half-Life's launcher at 640x480x16 on a
 * resident primary. The records: "gdi-primary" (RAM back buffer), then
 * "present2d method=flip ... row=480"; the quit confirmation (#32770, owned
 * by the launcher) led to "present_lease=compose ... desktop=1" and a black
 * screen; "[3d] ops ... 65535.2:8427/198" (CIUKI_SYS_DEBUG_WRITE: one
 * "[user32] show" record per ShowWindow of the idle loop) and
 * "65535.4:286/747" (CIUKI_SYS_SLEEP_MS: the animation thread polling for
 * the USER lock the idle loop held). Production USER and gdi32 against the
 * independent VRAM model; the lock against a cooperative two-thread model. */
/* The launcher's dialog over a late resident primary, composed by USER
 * itself (the desktop no longer takes the screen for it, apps/desktop
 * client.c lease_holder_presents): shown at once, drawn into, closed. */
static void test_hlblack3_dialog(unsigned bpp, DWORD(W32API *brush)(DWORD), BOOL(W32API *remove)(DWORD)) {
  DWORD red=bpp==16 ? 0xf800u : 0xff0000u, green=bpp==16 ? 0x7e0u : 0xff00u, blue=bpp==16 ? 0x1fu : 0xffu;
  resident_model_reset();resident_model_bpp=bpp;resident_model_refuse_primary=1;
  HWND root=CreateWindowExA(0,"USER fixture","HalfLifeLauncher",WS_VISIBLE|WS_POPUP,0,0,640,480,0,0,0,0);
  CHECK(root);u32_pump();ValidateRect(root,0);
  struct u32_window *w=u32_window(root);CHECK(w);
  hl_fill(w,(RECT){0,0,640,480},0xff0000);
  struct dd_lease l;CHECK(!w32_user_display_lease(U32_PTR(root),640,480,bpp,&l) && l.active);
  u32_flush_now();
  CHECK(u32_display_target(w)!=&w->surface && !resident_model_surfaces[0].id); /* gdi-primary */
  resident_model_refuse_primary=0;
  CHECK(MsgWaitForMultipleObjects(0,0,0,1000,QS_ALLINPUT)==W32_WAIT_TIMEOUT);
  CHECK(resident_model_shown && resident_model_pixel(320,240)==red);
  /* The quit confirmation: hidden at creation, then shown. */
  HWND dialog=CreateWindowExA(0,"USER fixture","Quit",WS_POPUP,161,141,318,198,root,0,0,0);
  CHECK(dialog);u32_pump();
  struct u32_window *d=u32_window(dialog);CHECK(d);
  hl_fill(d,(RECT){0,0,318,198},0x00ff00);
  CHECK(!ShowWindow(dialog,5));u32_pump();ValidateRect(dialog,0);ValidateRect(root,0);
  hl_flushes(6,20);
  CHECK(resident_model_shown && resident_model_shown==resident_model_surfaces[0].id);
  CHECK(resident_model_pixel(162,142)==green && resident_model_pixel(320,240)==green && resident_model_pixel(478,338)==green);
  CHECK(resident_model_pixel(5,5)==red && resident_model_pixel(160,140)==red && resident_model_pixel(480,340)==red &&
        resident_model_pixel(639,479)==red);
  /* A control of the dialog paints. */
  HDC popup=GetDC(dialog);CHECK(popup);
  DWORD b=brush(0xff0000);RECT button={72,170,140,196};
  CHECK(b && u32_gdi->fill(popup,&button,(HBRUSH)(uintptr_t)b));u32_damage(d,button);
  hl_flushes(4,20);
  CHECK(resident_model_pixel(161+80,141+180)==blue && resident_model_pixel(320,240)==green && resident_model_pixel(5,5)==red);
  CHECK(ReleaseDC(dialog,popup) && remove(b));
  /* Closed: the launcher shows where it was. */
  CHECK(DestroyWindow(dialog));u32_pump();
  hl_flushes(6,20);
  CHECK(resident_model_shown && resident_model_pixel(320,240)==red && resident_model_pixel(162,142)==red &&
        resident_model_pixel(161+80,141+180)==red && resident_model_pixel(5,5)==red);
  w32_user_display_release(U32_PTR(root));
  CHECK(u32_display_target(w)==(w->paint_buffered ? &w->paint_surface : &w->surface));
  CHECK(DestroyWindow(root));u32_pump();discard();
}
/* ShowWindow calls that change nothing leave one record, not one each. */
static void test_hlblack3_show_records(void) {
  HWND a=CreateWindowExA(0,"USER fixture","Launcher",WS_VISIBLE|WS_POPUP,0,0,64,48,0,0,0,0);
  HWND b=CreateWindowExA(0,"USER fixture","Game",WS_POPUP,0,0,64,48,0,0,0,0);
  CHECK(a && b);u32_pump();
  unsigned before=hlblack3_show_records;
  for (unsigned i=0;i<500;i++) { CHECK(ShowWindow(a,1));CHECK(!ShowWindow(b,0)); }
  CHECK(hlblack3_show_records-before<=2);
  /* A change is recorded, and so is the call that follows it. */
  before=hlblack3_show_records;
  CHECK(!ShowWindow(b,5));CHECK(ShowWindow(b,0));CHECK(!ShowWindow(b,0));
  CHECK(hlblack3_show_records-before==3);
  before=hlblack3_show_records;
  for (unsigned i=0;i<100;i++) CHECK(!ShowWindow(b,0));
  CHECK(hlblack3_show_records==before);
  CHECK(DestroyWindow(a) && DestroyWindow(b));u32_pump();discard();
}
/* The USER lock between a polling thread and a second thread, on one
 * processor: only the thread with the baton runs, and it gives the baton up
 * where the kernel would switch (the waiter's 1 ms sleep, and the poller's
 * preemption inside the lock, where a loop that holds USER nearly all the
 * time is nearly always interrupted). */
static pthread_mutex_t hlblack3_m=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t hlblack3_c=PTHREAD_COND_INITIALIZER;
static int hlblack3_turn,hlblack3_done[2];
static _Thread_local int hlblack3_self;
static unsigned hlblack3_turns,hlblack3_acquired_at;
static void hlblack3_switch(void) {
  int me=hlblack3_self;
  pthread_mutex_lock(&hlblack3_m);
  if (!hlblack3_done[!me]) {
    hlblack3_turn=!me;
    pthread_cond_broadcast(&hlblack3_c);
    while (hlblack3_turn!=me && !hlblack3_done[!me]) pthread_cond_wait(&hlblack3_c,&hlblack3_m);
  }
  pthread_mutex_unlock(&hlblack3_m);
}
static DWORD hlblack3_tid(void) { return 7001u+(DWORD)hlblack3_self; }
static void hlblack3_pause(DWORD ms) { (void)ms;hlblack3_switch(); }
static void *hlblack3_animation(void *arg) {
  (void)arg;hlblack3_self=1;
  pthread_mutex_lock(&hlblack3_m);
  while (hlblack3_turn!=1) pthread_cond_wait(&hlblack3_c,&hlblack3_m);
  pthread_mutex_unlock(&hlblack3_m);
  u32_lock();
  hlblack3_acquired_at=hlblack3_turns;
  u32_unlock(0);
  pthread_mutex_lock(&hlblack3_m);
  hlblack3_done[1]=1;hlblack3_turn=0;pthread_cond_broadcast(&hlblack3_c);
  pthread_mutex_unlock(&hlblack3_m);
  return 0;
}
static void test_hlblack3_lock(void) {
  struct u32_backend saved=u32_backend,model=u32_backend;
  model.tid=hlblack3_tid;model.pause=hlblack3_pause;
  hlblack3_self=0;hlblack3_turn=0;hlblack3_done[0]=hlblack3_done[1]=0;hlblack3_turns=0;hlblack3_acquired_at=~0u;
  u32_set_backend(&model);
  pthread_t animation;
  CHECK(!pthread_create(&animation,0,hlblack3_animation,0));
  u32_lock();
  for (hlblack3_turns=1;hlblack3_turns<=40 && !hlblack3_done[1];hlblack3_turns++) {
    hlblack3_switch(); /* preempted inside the lock: the other thread polls and finds it held */
    u32_unlock(0);     /* the idle loop's call returns ... */
    u32_lock();        /* ... and the next one starts at once */
  }
  u32_unlock(0);
  while (!hlblack3_done[1]) hlblack3_switch();
  pthread_join(animation,0);
  /* Before: the waiter found the lock held at every poll for as long as the
   * loop ran (40 turns here, minutes on the trial machine). */
  CHECK(hlblack3_acquired_at<=2);
  /* Nothing is left behind: the lock is free and taken without a wait. */
  unsigned turns=hlblack3_turns;
  u32_lock();u32_unlock(0);u32_lock();u32_unlock(0);
  CHECK(u32_try_lock());u32_unlock(0);
  CHECK(hlblack3_turns==turns);
  u32_set_backend(&saved);
}
static void test_hlblack3(void) {
  test_hlblack3_lock();
  test_hlblack3_show_records();
  puts("PASS fx-hlblack3 USER: the lock is handed to a waiting thread at the release (a polling loop cannot starve it), repeated ShowWindow calls without effect leave one record");
  if (!host_gdi_proc) return;
  BOOL saved_modules=host_modules,saved_real=real_gdi;
  host_modules=real_gdi=resident_model_enabled=1;
  u32_gdi=0;u32_gdi_ensure();
  DWORD(W32API *brush)(DWORD)=host_gdi_proc("CreateSolidBrush");
  BOOL(W32API *remove)(DWORD)=host_gdi_proc("DeleteObject");
  CHECK(brush && remove);
  for (unsigned bpp=16;bpp<=32;bpp+=16) test_hlblack3_dialog(bpp,brush,remove);
  resident_model_reset();resident_model_enabled=0;
  u32_set_gdi(&test_gdi);host_modules=saved_modules;real_gdi=saved_real;
  puts("PASS fx-hlblack3 USER resident dialog: a dialog of the lease holder over a late resident primary is composed by USER (shown, painted, closed) without a composition by the desktop (16/32 bpp)");
}
