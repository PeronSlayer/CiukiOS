/* Held DCs and fresh drawing at a lease boundary. Real USER/GDI objects;
 * the observer reads desktop pixels independently of USER's readiness.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
static UINT hm6_r6_schedules,hm6_r6_checks,hm6_r6_half,hm6_r6_black;
static void hm6_r6_activate(BOOL warm) {
  hm6_r5_mode();
  if(warm) {hm6_sequence_clock+=250;ui_kernel_pause(250);gm_settle();}
}
static void hm6_r6_gdi_fill(HDC dc,DWORD rgb) {
  DWORD brush=gm_brush((rgb&0xff)<<16 | (rgb&0xff00) | (rgb>>16&0xff));CHECK(brush);
  RECT patch={0,0,12,12};
  /* USER FillRect takes USER itself. Use the real GDI bridge directly to
   * reproduce an application's GDI call while another thread owns USER. */
  CHECK(u32_gdi->fill(dc,&patch,(HBRUSH)(uintptr_t)brush));CHECK(gm_delete(brush));
}
static const struct u32_gdi *hm6_r6_original;
static HWND hm6_r6_root;
static HDC hm6_r6_dc;
static BOOL hm6_r6_inject,hm6_r6_before_candidate;
static const void *hm6_r6_source;
static BOOL hm6_r6_copy(const struct u32_surface *from,const struct u32_surface *to,const RECT *r) {
  if(hm6_r6_inject && (hm6_r6_before_candidate ? from->pixels==hm6_r6_source :
      to->pixels==u32_window(hm6_r6_root)->surface.pixels)) {
    hm6_r6_inject=0;
    ui_kernel_switch(0);hm6_r6_gdi_fill(hm6_r6_dc,0x0000ff);ui_kernel_switch(1);
  }
  return hm6_r6_original->copy(from,to,r);
}
static void hm6_r6_observe(HWND root,DWORD complete) {
  DWORD seen=hm6_r5_shared(root);
  hm6_r6_checks++;
  hm6_r6_half+=seen!=complete;
  hm6_r6_black+=complete && !seen;
  if(seen!=complete) {
    printf("TRACE fx-hlmenu6 r6 unsafe schedule=%u complete=%x shared=%x half=%u black=%u\n",
        hm6_r6_schedules,complete,seen,hm6_r6_half,hm6_r6_black);fflush(stdout);
  }
  CHECK(!hm6_r6_half && !hm6_r6_black);
}
static void hm6_r6_schedule(BOOL early,BOOL child,UINT style,DWORD age,UINT harvest,BOOL primary) {
  /* A retained window from a previous schedule must not make this one
   * accidentally buffered before its very first activation. */
  WNDCLASSA wc={0};wc.lpfnWndProc=gm_proc;wc.lpszClassName="hlmenu6 r6 held";
  wc.style=style;CHECK(RegisterClassA(&wc));
  HWND root=CreateWindowExA(0,wc.lpszClassName,"",WS_POPUP|WS_VISIBLE,
      0,0,primary ? 640 : 64,primary ? 480 : 48,0,0,0,0);CHECK(root);
  SetWindowLongA(root,GWL_USERDATA,0x203040);
  HWND painter=child ? gm_window(WS_CHILD|WS_VISIBLE,0,0,16,16,root,0x203040) : root;
  gm_settle();
  /* Registration can pump/flush. Finish it before the timed blocked-USER
   * interval, rather than legitimately publishing a stalled paint first. */
  ui_kernel_switch(1);CHECK(u32_thread());ui_kernel_switch(0);
  if(!early)hm6_r6_activate(1);
  InvalidateRect(painter,0,0);PAINTSTRUCT ps={0};HDC dc=BeginPaint(painter,&ps);CHECK(dc);
  HDC held=GetDC(painter);CHECK(held);
  if(early)hm6_r6_activate(0);
  if(resident_model_enabled && !child && !early) {
    CHECK(u32_display_primary(u32_window(root)));
    CHECK(u32_display_target(u32_window(root))->format==U32_SURFACE_RGB565);
  }
  DWORD complete=hm6_r5_shared(root);CHECK(complete);
  /* Both DCs keep their handles and draw into the same private target.
   * The GetDC handle models an OWNDC/CLASSDC session held by the program. */
  gm_fill(held,(RECT){0,0,12,12},0x00ff00);
  hm6_r6_observe(root,complete);
  gm_fill(dc,(RECT){0,0,12,12},0xff0000);u32_flush_now();
  CHECK(!u32_paint_tree_ready(u32_window(root),u32_ticks()));
  hm6_r6_observe(root,complete);
  if(harvest==2) {
    /* No progress really is bounded; this observation must not itself
     * publish. A fresh blit immediately afterwards renews the bound. */
    hm6_sequence_clock+=age;ui_kernel_pause(age);
    CHECK(u32_paint_tree_ready(u32_window(root),u32_ticks())==(age>=200));
  } else {hm6_sequence_clock+=age;ui_kernel_pause(age);}
  /* A second GUI thread owns USER while the painter completes its blit.
   * GDI's post-unlock hook therefore cannot harvest/flush that damage. */
  ui_kernel_switch(1);CHECK(u32_thread());u32_lock();
  ui_kernel_switch(0);hm6_r6_gdi_fill(dc,0x0000ff);
  if(harvest==1) {
    /* The other legal order: harvest explicitly before the handoff. */
    ui_kernel_switch(1);u32_flush_now();ui_kernel_switch(0);
  }
  hm6_r6_observe(root,complete);
  ui_kernel_switch(1);peer=0;ui_kernel_schedule(schedule_peer);
  CHECK(!ChangeDisplaySettingsA(0,0));
  hm6_r6_observe(root,complete);
  u32_unlock(0);ui_kernel_switch(0);ui_kernel_schedule(0);
  CHECK(!u32_paint_tree_ready(u32_window(root),u32_ticks()));
  u32_flush_now();hm6_r6_observe(root,complete);
  CHECK(ReleaseDC(painter,held) && EndPaint(painter,&ps));u32_flush_now();
  CHECK(hm6_r5_shared(root)==0x0000ff);
  /* A stopped paint after the handoff still escapes at 200 ms. */
  InvalidateRect(painter,0,0);dc=BeginPaint(painter,&ps);CHECK(dc);
  gm_fill(dc,(RECT){0,0,12,12},0x00ff00);u32_flush_now();
  CHECK(hm6_r5_shared(root)==0x0000ff);
  hm6_sequence_clock+=199;ui_kernel_pause(199);u32_flush_now();
  CHECK(hm6_r5_shared(root)==0x0000ff);
  hm6_sequence_clock++;ui_kernel_pause(1);u32_flush_now();
  CHECK(hm6_r5_shared(root)==0x00ff00);
  CHECK(EndPaint(painter,&ps));
  CHECK(DestroyWindow(root));discard();outgoing_count=0;
  CHECK(UnregisterClassA(wc.lpszClassName,0));hm6_r6_schedules++;
}
static void hm6_r6_copy_schedules(BOOL primary) {
  struct u32_gdi graphics=*u32_gdi;hm6_r6_original=u32_gdi;graphics.copy=hm6_r6_copy;
  for(UINT age=200;age<=201;age++)for(UINT phase=0;phase<2;phase++) {
    hm6_r6_root=gm_window(WS_POPUP|WS_VISIBLE,0,0,primary ? 640 : 64,primary ? 480 : 48,0,0x203040);
    gm_settle();ui_kernel_switch(1);CHECK(u32_thread());ui_kernel_switch(0);hm6_r6_activate(1);
    CHECK(u32_display_primary(u32_window(hm6_r6_root)));
    DWORD complete=hm6_r5_shared(hm6_r6_root);
    InvalidateRect(hm6_r6_root,0,0);PAINTSTRUCT ps;hm6_r6_dc=BeginPaint(hm6_r6_root,&ps);CHECK(hm6_r6_dc);
    gm_fill(hm6_r6_dc,(RECT){0,0,12,12},0xff0000);u32_flush_now();
    hm6_r6_source=u32_display_target(u32_window(hm6_r6_root))->pixels;
    hm6_sequence_clock+=age;ui_kernel_pause(age);
    hm6_r6_before_candidate=!phase;hm6_r6_inject=1;u32_gdi=&graphics;
    ui_kernel_switch(1);u32_lock();peer=0;ui_kernel_schedule(schedule_peer);
    CHECK(!ChangeDisplaySettingsA(0,0) && !hm6_r6_inject);
    /* Before snapshot: fresh pixels hold. After its gate: only the frozen
     * stalled candidate may publish, never the later injected blue blit. */
    hm6_r6_observe(hm6_r6_root,phase ? 0xff0000 : complete);
    u32_unlock(0);ui_kernel_switch(0);ui_kernel_schedule(0);u32_gdi=hm6_r6_original;
    CHECK(!u32_paint_tree_ready(u32_window(hm6_r6_root),u32_ticks()));
    CHECK(EndPaint(hm6_r6_root,&ps));u32_flush_now();CHECK(hm6_r5_shared(hm6_r6_root)==0x0000ff);
    CHECK(DestroyWindow(hm6_r6_root));discard();outgoing_count=0;hm6_r6_schedules++;
  }
}
static void hm6_r6_allocation(void) {
  HWND root=gm_window(WS_POPUP|WS_VISIBLE,0,0,64,48,0,0x203040);gm_settle();
  HDC held=GetDC(root);CHECK(held);
  BOOL (*surface)(UINT,UINT,struct u32_surface *)=u32_backend.surface;
  u32_backend.surface=hm6_r5_refuse_surface;
  UINT before=outgoing_count;struct dd_lease l;
  CHECK(w32_user_display_lease(U32_PTR(root),640,480,16,&l)!=0 && GetLastError()==8);
  for(UINT i=before;i<outgoing_count;i++)CHECK(outgoing[i].data[1]!=DESK_V3_LEASE);
  CHECK(!u32_window(root)->lease.active);
  u32_backend.surface=surface;
  CHECK(!w32_user_display_lease(U32_PTR(root),640,480,16,&l) && l.active);
  CHECK(u32_display_target(u32_window(root))->pixels!=u32_window(root)->surface.pixels);
  CHECK(ReleaseDC(root,held));w32_user_display_release(U32_PTR(root));CHECK(DestroyWindow(root));discard();
  hm6_r6_schedules++;
}
static void hm6_r6_regrant(void) {
  HWND root=gm_window(WS_POPUP|WS_VISIBLE,0,0,64,48,0,0x203040);gm_settle();
  struct dd_lease l;CHECK(!w32_user_display_lease(U32_PTR(root),640,480,16,&l));u32_flush_now();
  struct desk_packet revoked={.opcode=DESK_V3_LEASE_EVENT,.flags=2};
  u32_lock();u32_display_event(u32_window(root),&revoked);u32_unlock(0);
  CHECK(!u32_display_leased() && u32_window(root)->lease_wanted);
  HWND page=gm_window(WS_POPUP|WS_VISIBLE,80,0,32,32,0,0x203040);
  BOOL (*surface)(UINT,UINT,struct u32_surface *)=u32_backend.surface;
  u32_backend.surface=hm6_r5_refuse_surface;
  CHECK(!GetDC(page) && GetLastError()==8);
  u32_backend.surface=surface;
  HDC held=GetDC(page);CHECK(held);
  const void *target=u32_display_target(u32_window(page))->pixels;
  CHECK(target!=u32_window(page)->surface.pixels);
  CHECK(!w32_user_display_lease(U32_PTR(root),640,480,16,&l) && l.active);
  CHECK(u32_display_target(u32_window(page))->pixels==target);
  CHECK(ReleaseDC(page,held));w32_user_display_release(U32_PTR(root));
  CHECK(DestroyWindow(page) && DestroyWindow(root));discard();hm6_r6_schedules++;
}
static void hm6_round6(const char *only) {
  BOOL generated=!strncmp(only,"generated-",10);
  BOOL primary=strstr(only,"primary")!=0;
  resident_model_enabled=primary || strstr(only,"native");resident_model_reset();resident_model_bpp=16;
  resident_model_refuse_offscreen=primary;
  extern int modeseam_inventory;modeseam_inventory=1;
  void (*saved_hook)(const struct ciuki_message *,BOOL)=desk_reply_hook;desk_reply_hook=seam_display_hook;
  DWORD (*saved_ticks)(void)=u32_backend.ticks;
  hm6_sequence_clock=u32_ticks();u32_backend.ticks=hm6_sequence_ticks;
  if(strstr(only,"regrant"))hm6_r6_regrant();
  else if(strstr(only,"allocation"))hm6_r6_allocation();
  else if(strstr(only,"handoff"))hm6_r6_copy_schedules(primary);
  else if(generated) {
    /* Enumerate activation before/after acquisition, root/child painters,
     * common/private/class styles, all boundary ages and harvest before/
     * at handoff, including a previously expired but newly resumed paint. */
    UINT styles[]={0,0x20,0x40}; /* CS_OWNDC, CS_CLASSDC */
    for(UINT early=0;early<2;early++)for(UINT child=0;child<2;child++)
      for(UINT s=0;s<3;s++)for(UINT age=199;age<=201;age++)for(UINT harvest=0;harvest<3;harvest++)
        hm6_r6_schedule(early,child,styles[s],age,harvest,primary);
    CHECK(hm6_r6_schedules==108);
  } else hm6_r6_schedule(strstr(only,"held")!=0,0,0x20,201,0,primary);
  printf("PASS fx-hlmenu6 r6 %s schedules=%u desktop_checks=%u half=%u black=%u stopped_bound_ms=200\n",
      only,hm6_r6_schedules,hm6_r6_checks,hm6_r6_half,hm6_r6_black);
  u32_backend.ticks=saved_ticks;desk_reply_hook=saved_hook;
  resident_model_enabled=0;resident_model_reset();
}
