/* Real GDI drawing against a USER-owned publication, with the drawing
 * thread parked by the production GDI lock (not a mocked pixel copy).
 * SPDX-License-Identifier: LGPL-2.1-or-later */
static UINT hm6_r7_schedules,hm6_r7_checks,hm6_r7_half,hm6_r7_black,hm6_r7_waits;
static HWND hm6_r7_root;
static HDC hm6_r7_dc;
static const struct u32_gdi *hm6_r7_original;
static ucontext_t hm6_r7_publisher,hm6_r7_painter;
static uint8_t *hm6_r7_stack;
static BOOL hm6_r7_inject,hm6_r7_done,hm6_r7_parked;
static UINT hm6_r7_harvests,hm6_r7_inject_at;
static BOOL hm6_r7_refuse;
extern uint32_t (*host_gdi_thread_id)(void) __attribute__((weak));
extern void (*host_gdi_wait_word)(void) __attribute__((weak));
static void hm6_r7_wait(void) {
  CHECK(ui_kernel_current()==0 && !hm6_r7_done);
  hm6_r7_waits++;hm6_r7_parked=1;ui_kernel_switch(1);
  CHECK(!swapcontext(&hm6_r7_painter,&hm6_r7_publisher));
}
static void hm6_r7_draw(void) {
  ui_kernel_switch(0);hm6_r6_gdi_fill(hm6_r7_dc,0x0000ff);
  hm6_r7_done=1;ui_kernel_switch(1);
  CHECK(!swapcontext(&hm6_r7_painter,&hm6_r7_publisher));
  CHECK(0);
}
static void hm6_r7_start_draw(void) {
  hm6_r7_inject=0;
  CHECK(!getcontext(&hm6_r7_painter));
  hm6_r7_painter.uc_stack.ss_sp=hm6_r7_stack;
  hm6_r7_painter.uc_stack.ss_size=256*1024;hm6_r7_painter.uc_link=0;
  makecontext(&hm6_r7_painter,hm6_r7_draw,0);
  host_gdi_wait_word=hm6_r7_wait;
  CHECK(!swapcontext(&hm6_r7_publisher,&hm6_r7_painter));
}
static BOOL hm6_r7_copy(const struct u32_surface *from,const struct u32_surface *to,const RECT *r) {
  if(hm6_r7_refuse && from->format==U32_SURFACE_RGB565 && to->format==U32_SURFACE_RGB565) {
    hm6_r7_refuse=0;hm6_r7_start_draw();return 0;
  }
  if(hm6_r7_inject && to->pixels==u32_window(hm6_r7_root)->surface.pixels)hm6_r7_start_draw();
  return hm6_r7_original->copy(from,to,r);
}
static UINT hm6_r7_touched(HDC dc,RECT *r,UINT cap,DWORD age) {
  UINT n=hm6_r7_original->touched(dc,r,cap,age);
  if(hm6_r7_inject && dc==hm6_r7_dc && ++hm6_r7_harvests==hm6_r7_inject_at)hm6_r7_start_draw();
  return n;
}
static void hm6_r7_scan_observe(void) {
  DWORD seen=hm6_pixel(5,5);hm6_r7_checks++;
  hm6_r7_half+=seen==hl_pack(16,0x0000ff);hm6_r7_black+=!seen;
  if(hm6_r7_half || hm6_r7_black) {
    printf("TRACE fx-hlmenu6 r7 unsafe scanout=%x schedule=%u half=%u black=%u\n",
        seen,hm6_r7_schedules,hm6_r7_half,hm6_r7_black);fflush(stdout);
  }
  CHECK(!hm6_r7_half && !hm6_r7_black);
}
static void hm6_r7_observe(DWORD expected) {
  DWORD seen=hm6_r5_shared(hm6_r7_root);hm6_r7_checks++;
  hm6_r7_half+=seen!=expected;hm6_r7_black+=expected && !seen;
  if(seen!=expected) {
    printf("TRACE fx-hlmenu6 r7 unsafe schedule=%u expected=%x shared=%x parked=%u half=%u black=%u\n",
        hm6_r7_schedules,expected,seen,hm6_r7_parked,hm6_r7_half,hm6_r7_black);fflush(stdout);
  }
  CHECK(!hm6_r7_half && !hm6_r7_black);
}
static void hm6_r7_schedule(BOOL race,BOOL primary,BOOL handoff,UINT style,BOOL child,DWORD age,UINT order,BOOL compose) {
  WNDCLASSA wc={0};wc.lpfnWndProc=gm_proc;wc.lpszClassName="hlmenu6 r7 retained";wc.style=style;
  CHECK(RegisterClassA(&wc));
  hm6_r7_root=CreateWindowExA(0,wc.lpszClassName,"",WS_POPUP|WS_VISIBLE,
      0,0,primary ? 640 : 64,primary ? 480 : 48,0,0,0,0);CHECK(hm6_r7_root);
  SetWindowLongA(hm6_r7_root,GWL_USERDATA,0x203040);
  HWND painter=child ? CreateWindowExA(0,wc.lpszClassName,"",WS_CHILD|WS_VISIBLE,
      0,0,16,16,hm6_r7_root,0,0,0) : hm6_r7_root;CHECK(painter);
  if(child)SetWindowLongA(painter,GWL_USERDATA,0x203040);
  gm_settle();ui_kernel_switch(1);CHECK(u32_thread());ui_kernel_switch(0);hm6_r6_activate(1);
  /* CDS itself does not invent GDI damage. Put the complete menu on the
   * leased screen before opening the slow paint that races publication. */
  InvalidateRect(hm6_r7_root,0,0);gm_settle();
  if(resident_model_enabled && !child) {
    CHECK(u32_display_primary(u32_window(hm6_r7_root)));
    CHECK(u32_display_target(u32_window(hm6_r7_root))->format==U32_SURFACE_RGB565);
  }
  DWORD complete=hm6_r5_shared(hm6_r7_root);CHECK(complete);
  HDC retained=GetDC(painter);CHECK(retained);
  InvalidateRect(painter,0,0);PAINTSTRUCT ps={0};HDC paint=BeginPaint(painter,&ps);CHECK(paint);
  gm_fill(paint,(RECT){0,0,12,12},0xff0000);u32_flush_now();hm6_r7_observe(complete);
  if(handoff) {
    CHECK(!ChangeDisplaySettingsA(0,0));hm6_r7_observe(complete);
    CHECK(u32_display_target(u32_window(hm6_r7_root))->format==U32_SURFACE_XRGB8888);
  }
  hm6_sequence_clock+=age;ui_kernel_pause(age);
  CHECK(u32_paint_tree_ready(u32_window(hm6_r7_root),u32_ticks())==(age>=200));
  if(race) {
    struct u32_gdi graphics=*u32_gdi;hm6_r7_original=u32_gdi;graphics.copy=hm6_r7_copy;
    hm6_r7_dc=order ? retained : paint;hm6_r7_inject=1;hm6_r7_done=hm6_r7_parked=0;
    hm6_r7_harvests=0;hm6_r7_inject_at=order+1;
    if(compose) {graphics.copy=hm6_r7_original->copy;graphics.touched=hm6_r7_touched;}
    u32_gdi=&graphics;ui_kernel_switch(1);u32_lock();
    if(compose) {
      resident_model_observe=hm6_r7_scan_observe;gm_frame_hook=hm6_r7_scan_observe;
      u32_display_gdi_damage(u32_window(hm6_r7_root),(RECT){0,0,12,12});
      u32_display_gdi_present();hm6_r7_scan_observe();
    } else u32_flush_now();
    CHECK(!hm6_r7_inject);
    /* A stalled red candidate may publish. The later blue blit may not. */
    hm6_r7_observe(compose ? complete : 0xff0000);
    if(hm6_r7_parked)CHECK(!swapcontext(&hm6_r7_publisher,&hm6_r7_painter));
    CHECK(hm6_r7_done);host_gdi_wait_word=0;u32_gdi=hm6_r7_original;
    CHECK(!u32_paint_tree_ready(u32_window(hm6_r7_root),u32_ticks()));
    hm6_r7_observe(compose ? complete : 0xff0000);
    resident_model_observe=0;gm_frame_hook=0;u32_unlock(0);ui_kernel_switch(0);
  } else {
    /* Keep USER occupied while another thread completes its retained-DC
     * drawing. The normal GDI flush hook cannot report its progress. */
    ui_kernel_switch(order==2 ? 0 : 1);u32_lock();
    ui_kernel_switch(0);hm6_r6_gdi_fill(retained,0x0000ff);
    if(order==2) {CHECK(ReleaseDC(painter,retained));retained=0;}
    else ui_kernel_switch(1);
    if(order==1)u32_flush_now();
    CHECK(!u32_paint_tree_ready(u32_window(hm6_r7_root),u32_ticks()));
    hm6_r7_observe(complete);
    if(!handoff) {
      if(order!=2) {peer=0;ui_kernel_schedule(schedule_peer);}
      CHECK(!ChangeDisplaySettingsA(0,0));ui_kernel_schedule(0);
    }
    hm6_r7_observe(complete);u32_unlock(0);ui_kernel_switch(0);
  }
  if(retained)CHECK(ReleaseDC(painter,retained));
  CHECK(EndPaint(painter,&ps));u32_flush_now();hm6_r7_observe(0x0000ff);
  /* Drawing was admitted only on completion; a truly stopped update still
   * escapes at exactly the established 200 ms bound after handoff too. */
  InvalidateRect(painter,0,0);paint=BeginPaint(painter,&ps);CHECK(paint);
  gm_fill(paint,(RECT){0,0,12,12},0x00ff00);u32_flush_now();hm6_r7_observe(0x0000ff);
  hm6_sequence_clock+=199;ui_kernel_pause(199);u32_flush_now();hm6_r7_observe(0x0000ff);
  hm6_sequence_clock++;ui_kernel_pause(1);u32_flush_now();hm6_r7_observe(0x00ff00);
  CHECK(EndPaint(painter,&ps));
  if(!handoff && race)CHECK(!ChangeDisplaySettingsA(0,0));
  CHECK(DestroyWindow(hm6_r7_root));discard();outgoing_count=0;CHECK(UnregisterClassA(wc.lpszClassName,0));
  hm6_r7_schedules++;
}
static void hm6_r7_rollback(void) {
  hm6_r7_root=gm_window(WS_POPUP|WS_VISIBLE,0,0,640,480,0,0x203040);gm_settle();
  ui_kernel_switch(1);CHECK(u32_thread());ui_kernel_switch(0);hm6_r6_activate(1);
  CHECK(u32_display_primary(u32_window(hm6_r7_root)));
  DWORD complete=hm6_r5_shared(hm6_r7_root);
  InvalidateRect(hm6_r7_root,0,0);PAINTSTRUCT ps={0};hm6_r7_dc=BeginPaint(hm6_r7_root,&ps);CHECK(hm6_r7_dc);
  gm_fill(hm6_r7_dc,(RECT){0,0,12,12},0xff0000);u32_flush_now();
  CHECK(u32_display_primary_release(u32_window(hm6_r7_root)));hm6_r7_observe(complete);
  hm6_sequence_clock+=201;ui_kernel_pause(201);
  struct u32_gdi graphics=*u32_gdi;hm6_r7_original=u32_gdi;graphics.copy=hm6_r7_copy;u32_gdi=&graphics;
  hm6_r7_inject=hm6_r7_refuse=1;hm6_r7_done=hm6_r7_parked=0;
  ui_kernel_switch(1);u32_lock();
  u32_display_gdi_damage(u32_window(hm6_r7_root),(RECT){0,0,12,12});u32_display_gdi_present();
  CHECK(!hm6_r7_refuse && hm6_r7_done);hm6_r7_observe(complete);
  CHECK(!u32_paint_tree_ready(u32_window(hm6_r7_root),u32_ticks()));
  host_gdi_wait_word=0;u32_gdi=hm6_r7_original;u32_unlock(0);ui_kernel_switch(0);
  CHECK(EndPaint(hm6_r7_root,&ps));u32_flush_now();hm6_r7_observe(0x0000ff);
  CHECK(!ChangeDisplaySettingsA(0,0));CHECK(DestroyWindow(hm6_r7_root));discard();hm6_r7_schedules++;
}
static void hm6_round7(const char *only) {
  if (!&host_gdi_thread_id || !&host_gdi_wait_word) {
    printf("SKIP fx-hlmenu6 r7 %s: harness has no deterministic GDI thread/wait adapters\n",only);return;
  }
  BOOL race=strstr(only,"race")!=0,primary=strstr(only,"primary")!=0,compose=strstr(only,"compose")!=0;
  /* The first CDS can submit its complete frame before returning. */
  gm_scanout_pitch=640*2;gm_scanout_bpp=16;gm_scanout_w=640;gm_scanout_h=480;
  resident_model_enabled=primary || strstr(only,"native");resident_model_reset();resident_model_bpp=16;
  resident_model_refuse_offscreen=primary;
  extern int modeseam_inventory;modeseam_inventory=1;
  void (*saved_hook)(const struct ciuki_message *,BOOL)=desk_reply_hook;desk_reply_hook=seam_display_hook;
  DWORD (*saved_ticks)(void)=u32_backend.ticks;hm6_sequence_clock=u32_ticks();u32_backend.ticks=hm6_sequence_ticks;
  host_gdi_thread_id=ui_kernel_tid;
  /* PE32 native-service records carry stack addresses in DWORD fields. */
  hm6_r7_stack=mmap(0,256*1024,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS|MAP_32BIT,-1,0);
  CHECK(hm6_r7_stack!=MAP_FAILED);
  if(strstr(only,"rollback"))hm6_r7_rollback();
  else if(strstr(only,"generated")) {
    UINT styles[]={0,0x20,0x40};
    for(UINT handoff=0;handoff<(compose ? 1u : 2u);handoff++)for(UINT s=0;s<3;s++)for(UINT child=0;child<2;child++)
      for(UINT age=race ? 200 : 199;age<=201;age++)for(UINT order=0;order<(race ? 2u : 3u);order++)
        hm6_r7_schedule(race,primary,handoff,styles[s],child,age,order,compose);
    CHECK(hm6_r7_schedules==(compose ? 24u : race ? 48u : 108u));
  } else hm6_r7_schedule(race,primary,strstr(only,"handoff")!=0,0x20,0,201,race ? 0 : 1,compose);
  printf("PASS fx-hlmenu6 r7 %s schedules=%u desktop_checks=%u half=%u black=%u drawing_waits=%u stopped_bound_ms=200\n",
      only,hm6_r7_schedules,hm6_r7_checks,hm6_r7_half,hm6_r7_black,hm6_r7_waits);
  CHECK(!munmap(hm6_r7_stack,256*1024));host_gdi_thread_id=0;
  u32_backend.ticks=saved_ticks;desk_reply_hook=saved_hook;
  resident_model_enabled=0;resident_model_reset();
}
