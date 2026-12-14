/* Boot 164's leased USER pages and input; real USER and GDI. */
static UINT hlmenu5_visible_bad;
static DWORD hlmenu5_visible_old=0xffcc00,hlmenu5_visible_new=0xff8000;
static BOOL hlmenu5_erase;
static LRESULT W32API hlmenu5_proc(HWND h,UINT m,WPARAM wp,LPARAM lp) {
  if(m==WM_ERASEBKGND && hlmenu5_erase) {
    RECT r;GetClientRect(h,&r);gm_fill((HDC)wp,r,0x808080);return 1;
  }
  return gm_proc(h,m,wp,lp);
}
static void hlmenu5_independent_write(void) {
  if(resident_model_shown && resident_model_pixel(5,5)!=hl_pack(16,0x203040)) hlmenu5_visible_bad++;
  if(resident_model_shown && resident_model_pixel(210,110)!=hl_pack(16,0x004080)) hlmenu5_visible_bad++;
}
static void hlmenu5_visible_write(void) {
  if (!resident_model_shown) return;
  DWORD pixel=resident_model_pixel(120,392);
  if (pixel!=hl_pack(16,hlmenu5_visible_old) && pixel!=hl_pack(16,hlmenu5_visible_new)) hlmenu5_visible_bad++;
}
static HWND hlmenu5_borrow_old,hlmenu5_borrow_new;
static struct u32_window *hlmenu5_borrow_slot;
static UINT hlmenu5_borrow_case;
static void hlmenu5_borrow_during(void) {
  ui_kernel_schedule(0);
  u32_pump(); /* consume the BORROW result before the other GUI work */
  struct u32_window *w=u32_window(hlmenu5_borrow_old);CHECK(w==hlmenu5_borrow_slot);
  if(!hlmenu5_borrow_case) {
    CHECK(DestroyWindow(hlmenu5_borrow_old));
    hlmenu5_borrow_new=gm_window(WS_POPUP,0,0,640,480,0,0x405060);
    CHECK(hlmenu5_borrow_new!=hlmenu5_borrow_old && u32_window(hlmenu5_borrow_new)==w);
    w->lease=(struct dd_lease){.active=1,.token=0xabcd,.generation=99};
  } else if(hlmenu5_borrow_case==1) {
    lease_event(w->wire,w->generation,3,640,480,16);u32_pump();
    CHECK(!w->lease.active);
  } else {
    lease_event(w->wire,w->generation,1,640,480,16);u32_pump();
    CHECK(w->lease.active);
  }
}
static void hlmenu5_borrow_reply(const struct ciuki_message *m,BOOL after) {
  if(!after || m->data[1]!=DESK_V3_LEASE || desk_get32(m->data+16)!=DESK_V3_LEASE_BORROW) return;
  desk_reply_hook=0;
  lease_hold_until=GetTickCount()+1;
  ui_kernel_schedule(hlmenu5_borrow_during);
}
static void hlmenu5_borrow(void) {
  for(hlmenu5_borrow_case=0;hlmenu5_borrow_case<3;hlmenu5_borrow_case++) {
    hlmenu5_borrow_old=gm_window(WS_POPUP,0,0,640,480,0,0x203040);
    hlmenu5_borrow_slot=u32_window(hlmenu5_borrow_old);hlmenu5_borrow_slot->pixel_format=1;
    hlmenu5_borrow_new=0;desk_reply_hook=hlmenu5_borrow_reply;
    struct dd_lease out;
    int32_t result=w32_user_display_lease((uintptr_t)hlmenu5_borrow_old,640,480,16,&out);
    desk_reply_hook=0;ui_kernel_schedule(0);
    printf("TRACE fx-hlmenu5 M3 case=%u result=%d out_active=%u\n",hlmenu5_borrow_case,result,out.active);
    CHECK(result!=0 && !out.active && !out.token);
    if(hlmenu5_borrow_new) {
      CHECK(u32_window(hlmenu5_borrow_new)->lease.token==0xabcd);
      CHECK(DestroyWindow(hlmenu5_borrow_new));
    } else CHECK(DestroyWindow(hlmenu5_borrow_old));
    discard();
  }
  puts("PASS fx-hlmenu5 USER M3: OpenGL BORROW rejects slot reuse, revoke and tuple replacement");
}
static void test_hlmenu5(const char *only) {
  CHECK(host_gdi_proc);
  UINT hold_expired_start=u32_paint_hold_expired;
  host_modules=real_gdi=1; u32_gdi=0;u32_gdi_ensure();
  gm_brush=host_gdi_proc("CreateSolidBrush");gm_delete=host_gdi_proc("DeleteObject");
  WNDCLASSA wc={0};wc.lpfnWndProc=hlmenu5_proc;wc.lpszClassName="gamemenus page";RegisterClassA(&wc);
  if(!strcmp(only,"borrow")){hlmenu5_borrow();return;}
  BOOL resident=!strncmp(only,"resident",8),no_offscreen=!strcmp(only,"resident-no-offscreen");
  BOOL native=!strcmp(only,"paint-independent-native");
  BOOL retry=!strcmp(only,"paint-independent-retry");
  hlmenu5_erase=resident;
  resident_model_enabled=resident||native;
  if(resident||native){resident_model_reset();resident_model_bpp=16;resident_model_refuse_offscreen=no_offscreen||native;}
  HWND menu=gm_window(WS_VISIBLE|WS_POPUP|(resident ? 0 : WS_CLIPCHILDREN),0,0,640,480,0,0x203040);
  HWND child=resident ? gm_window(WS_CHILD,40,380,160,24,menu,0xffcc00) : 0;
  u32_pump();struct dd_lease l;
  CHECK(!w32_user_display_lease((uintptr_t)menu,640,480,16,&l));
  gm_scanout_pitch=l.pitch;gm_scanout_bpp=16;gm_scanout_w=640;gm_scanout_h=480;
  if (strcmp(only,"latency")) gm_settle();
  if (resident) {
    CHECK(u32_display_primary(u32_window(menu)));
    hlmenu5_visible_bad=0;hlmenu5_visible_old=0x203040;hlmenu5_visible_new=0xffcc00;
    resident_model_observe=hlmenu5_visible_write;
    ShowWindow(child,5);discard();ui_kernel_pause(17);u32_flush_now();
    resident_model_observe=0;
    CHECK(resident_model_shown && resident_model_pixel(120,392)==hl_pack(16,0xffcc00));
    CHECK(!hlmenu5_visible_bad);
    printf("TRACE fx-hlmenu5 M4 first-show no_offscreen=%u visible_bad=%u\n",no_offscreen,hlmenu5_visible_bad);
    hlmenu5_visible_old=0xffcc00;hlmenu5_visible_new=0xff8000;
    hlmenu5_visible_bad=0;resident_model_observe=hlmenu5_visible_write;
    unsigned fills=resident_model_fills,copies=resident_model_copies,writes=resident_model_writes;
    SetWindowLongA(child,GWL_USERDATA,0xff8000);
    RECT under={40,380,200,404};InvalidateRect(menu,&under,1);InvalidateRect(child,0,1);
    discard();ui_kernel_pause(17);u32_flush_now();
    resident_model_observe=0;
    printf("TRACE fx-hlmenu5 resident visible bad=%u fills=%u copies=%u uploads=%u\n",hlmenu5_visible_bad,
        resident_model_fills-fills,resident_model_copies-copies,resident_model_writes-writes);
    CHECK(!hlmenu5_visible_bad && resident_model_pixel(120,392)==hl_pack(16,0xff8000));
    /* Round 12 keeps raster fills in RAM; admitted composition uploads the
     * completed shadow and copies it. A covered repaint needs no VRAM fill. */
    if(!no_offscreen) CHECK(resident_model_fills==fills && resident_model_writes>writes && resident_model_copies>copies);
    puts("PASS fx-hlmenu5 USER resident: accelerated paints never expose an erased control, every VRAM write observed");
  } else if (!strcmp(only,"paint-bound") || !strcmp(only,"paint-independent") || native || retry) {
    BOOL independent=strcmp(only,"paint-bound")!=0;
    ui_kernel_switch(1);
    HWND video=gm_window(WS_VISIBLE|WS_POPUP,80,40,480,360,0,0x800000);
    HWND page=gm_window(WS_VISIBLE|WS_POPUP,10,60,30,30,0,0x004000);
    gm_settle();
    ui_kernel_switch(0);
    HWND blocker=independent ? gm_window(WS_VISIBLE|WS_POPUP,200,100,100,80,0,0x004080) : 0;
    if(blocker) gm_settle();
    hlmenu5_visible_bad=0;
    if(native) resident_model_observe=hlmenu5_independent_write;
    InvalidateRect(menu,0,1);
    PAINTSTRUCT ps;HDC held=BeginPaint(menu,&ps);CHECK(held);
    gm_fill(held,(RECT){0,0,640,480},0xff00ff);
    PAINTSTRUCT blocked;
    if(blocker) {
      InvalidateRect(blocker,0,1);HDC dc=BeginPaint(blocker,&blocked);CHECK(dc);
      gm_fill(dc,(RECT){0,0,100,80},0xff00ff);
    }
    DWORD start=ui_kernel_ticks();u32_flush_now();
    ui_kernel_switch(1);
    if(retry) {frame_inject_error=5;frame_inject_count=1;}
    for(UINT k=0;k<3;k++) {
      uint32_t rgb=(k+1)*0x200000u;
      HDC dc=GetDC(video);CHECK(dc);gm_fill(dc,(RECT){0,0,480,360},rgb);CHECK(ReleaseDC(video,dc));
      dc=GetDC(page);CHECK(dc);gm_fill(dc,(RECT){0,0,30,30},rgb);CHECK(ReleaseDC(page,dc));
      if(retry && !k) {
        /* Review M1: the refused independent update (ReleaseDC's present)
         * bounds a message wait by its own 16 ms retry, not by the blocked
         * BeginPaint's 200 ms hold (5004af9d9+round 2: due=200). */
        DWORD due=u32_display_gdi_due();
        printf("TRACE fx-hlmenu5 independent retry due=%u ms\n",(unsigned)due);
        CHECK(!frame_inject_count && due<=17);
      }
      ui_kernel_pause(independent ? 17 : k ? 0 : 200);u32_flush_now();
      if(retry && !k) {CHECK(!frame_inject_count);ui_kernel_pause(17);u32_flush_now();}
      CHECK(ui_kernel_ticks()-start<=200);
      if(native) {
        CHECK(resident_model_pixel(100,60)==hl_pack(16,rgb));
        CHECK(resident_model_pixel(20,70)==hl_pack(16,rgb) && !hlmenu5_visible_bad);
      } else {
        CHECK(gm_scan_is((RECT){80,40,560,100},rgb));
        CHECK(gm_scan_is((RECT){80,180,560,400},rgb));
        if(blocker) CHECK(gm_scan_is((RECT){200,100,300,180},0x004080));
        CHECK(gm_scan_is((RECT){10,60,40,90},rgb));
        if(independent) CHECK(gm_scan_is((RECT){0,0,5,480},0x203040));
      }
    }
    printf("PASS fx-hlmenu5 USER %s: blocked BeginPaint, three AVI frames in %u ms\n",only,ui_kernel_ticks()-start);
    resident_model_observe=0;
    ui_kernel_switch(0);CHECK(EndPaint(menu,&ps));
    if(blocker) {CHECK(EndPaint(blocker,&blocked));DestroyWindow(blocker);}
    ui_kernel_switch(1);DestroyWindow(video);DestroyWindow(page);
    ui_kernel_switch(0);gm_settle();
  } else if (!strcmp(only,"latency")) {
    DWORD start=ui_kernel_ticks();UINT expired=u32_paint_hold_expired;
    discard();u32_flush_now();ui_kernel_pause(17);u32_flush_now();
    CHECK(gm_scan_is((RECT){0,0,640,480},0x203040));
    CHECK(ui_kernel_ticks()-start<=34 && u32_paint_hold_expired==expired);
    printf("PASS fx-hlmenu5 USER first painted frame: %u model ms, zero hold expiries\n",ui_kernel_ticks()-start);
  } else if (!strcmp(only,"input")) {
    /* The game releases its drawable, then USER takes the menu's CDS mode. */
    w32_user_display_release((uintptr_t)menu);
    uint8_t mode[156];q3_devmode(mode,148,0x40000|0x80000|0x100000,640,480,16);
    CHECK(!ChangeDisplaySettingsA(mode,4));
    ui_kernel_switch(1);
    HWND page=gm_window(WS_VISIBLE|WS_POPUP,100,80,240,180,0,0x405060);
    u32_pump();discard();ui_kernel_switch(0);
    struct u32_window *mw=u32_window(menu);
    u32_foreground=page;u32_capture=u32_input_exclusive=0;lease_cover=1;
    /* The route still names the menu: its record is a coordinate origin.
     * USER must hit the new page, without a desktop round trip. */
    POINT o=u32_surface_origin(mw);
    lease_queue[0]=(struct ciuki_input_event){.type=CIUKI_INPUT_MOTION,.value=140-o.x,.value2=120-o.y,
      .source=CIUKI_INPUT_SOURCE_LEASE,.generation=mw->wire};
    lease_queue[1]=(struct ciuki_input_event){.type=CIUKI_INPUT_BUTTON,.code=1,.value=1,.generation=mw->wire};
    lease_queue[2]=(struct ciuki_input_event){.type=CIUKI_INPUT_BUTTON,.code=1,.value=0,.generation=mw->wire};
    lease_queued=3;u32_pump();
    ui_kernel_switch(1);u32_pump();
    MSG m;UINT down=0,up=0;
    while(PeekMessageA(&m,0,0,0,PM_REMOVE)) {
      if(m.message==WM_LBUTTONDOWN){CHECK(m.hwnd==page);down++;}
      if(m.message==WM_LBUTTONUP){CHECK(m.hwnd==page);up++;}
    }
    CHECK(down==1 && up==1);
    lease_cover=0;DestroyWindow(page);ui_kernel_switch(0);
    CHECK(!ChangeDisplaySettingsA(0,0));
    puts("PASS fx-hlmenu5 USER input: returned menu's popup on another thread gets one press and release after CDS replacement");
  } else if (!strcmp(only,"paint")) {
    HWND child=gm_window(WS_VISIBLE|WS_CHILD,10,10,80,40,menu,0xffff00);
    gm_settle();
    InvalidateRect(child,0,1);
    /* A covering page makes this tree unpaintable. A pending region is
     * preserved for exposure; it cannot start a publication hold. */
    HWND page=gm_window(WS_VISIBLE|WS_POPUP,0,0,640,480,0,0x405060);
    u32_pump();discard();
    struct u32_window *mw=u32_window(menu);
    CHECK(u32_display_obscured(mw));
    u32_region_add(&mw->damage,(RECT){0,0,80,40});mw->paint_hold_at=0;
    UINT expired=u32_paint_hold_expired;
    u32_flush_now();CHECK(!mw->paint_hold_at);
    ui_kernel_pause(17);u32_flush_now();CHECK(u32_paint_hold_expired==expired);
    DestroyWindow(page);DestroyWindow(child);
    puts("PASS fx-hlmenu5 USER paint: obscured pending paints do not hold visible frames");
  } else if (!strcmp(only,"repeat")) {
    ShowWindow(menu,5);
    UINT active[2]={1,1};event(u32_window(menu),DESK_V3_ACTIVATE,active,2);
    u32_pump();discard();u32_flush_now();
    UINT before=outgoing_count;
    for(UINT k=0;k<8;k++){ShowWindow(menu,5);ShowWindow(menu,1);}
    CHECK(outgoing_count==before);
    puts("PASS fx-hlmenu5 USER repeated show: no placement or frame traffic");
  } else {
    CHECK(!strcmp(only,"video"));
    /* MCI draws through a window DC (mciavi.c show_frame). The AVI window
     * is deliberately smaller than the screen, on another GUI thread. */
    HWND video=gm_window(WS_VISIBLE|WS_POPUP,80,40,480,360,0,0x800000);
    gm_settle();UINT expired=u32_paint_hold_expired;
    for(UINT k=0;k<3;k++) {
      uint32_t rgb=(k+1)*0x200000u;
      HDC dc=GetDC(video);CHECK(dc);gm_fill(dc,(RECT){0,0,480,360},rgb);CHECK(ReleaseDC(video,dc));
      ui_kernel_pause(17);u32_flush_now();
      CHECK(gm_scan_is((RECT){80,40,560,400},rgb));
      CHECK(gm_scan_is((RECT){0,0,60,480},0x203040));
    }
    DestroyWindow(video);gm_settle();
    CHECK(gm_scan_is((RECT){0,0,640,480},0x203040));
    CHECK(u32_paint_hold_expired==expired);
    puts("PASS fx-hlmenu5 USER AVI: frames in place and menu exposed, zero hold expiries");
  }
  printf("TRACE fx-hlmenu5 USER %s paint_hold_expiries=%u\n",only,u32_paint_hold_expired-hold_expired_start);
  if(strcmp(only,"paint-bound")) CHECK(u32_paint_hold_expired==hold_expired_start);
  w32_user_display_release((uintptr_t)menu);
  DestroyWindow(menu);discard();
  if(resident||native){resident_model_reset();resident_model_enabled=0;}
}
