/* Boot 167 order and numeric geometry; no private resources or text. */
static UINT hm6_down,hm6_up,hm6_wrong,hm6_keys,hm6_bad,hm6_frames,hm6_paints;
static HWND hm6_menu;
static BOOL hm6_watch;
static DWORD hm6_pixel(UINT x,UINT y) {
  return resident_model_enabled ? resident_model_pixel(x,y) : gm_scan((LONG)x,(LONG)y);
}
static LRESULT W32API hm6_proc(HWND h,UINT m,WPARAM wp,LPARAM lp) {
  if(m==WM_LBUTTONDOWN || m==WM_LBUTTONUP || m==WM_LBUTTONDBLCLK) {
    if(h!=hm6_menu) hm6_wrong++;
    else if(m==WM_LBUTTONUP) hm6_up++;
    else hm6_down++;
    return 0;
  }
  if(m==WM_PAINT) hm6_paints++;
  if(m==WM_KEYDOWN || m==WM_KEYUP) {
    if(h!=hm6_menu)hm6_wrong++;else hm6_keys++;
    return 0;
  }
  return gm_proc(h,m,wp,lp);
}
static void hm6_frame(void) {
  if(!hm6_watch) return;
  hm6_frames++;
  /* The new page background must not appear above any unfinished button. */
  if(hm6_pixel(320,40)!=hl_pack(16,0x1040a0))return;
  for(UINT k=0;k<9;k++)if(hm6_pixel(120,193+32*k)!=hl_pack(16,0xffcc00)) {hm6_bad++;break;}
}
static void hm6_input(HWND menu) {
  extern int modeseam_inventory;modeseam_inventory=1;
  HWND game=CreateWindowExA(WS_EX_TOPMOST,"hlmenu6 input","",WS_VISIBLE|WS_POPUP,
      0,0,1024,768,0,0,0,0);CHECK(game);
  gm_scanout_pitch=1024*2;gm_scanout_bpp=16;gm_scanout_w=1024;gm_scanout_h=768;
  struct dd_lease l;CHECK(!w32_user_display_lease((uintptr_t)game,1024,768,16,&l));
  CHECK(l.pitch==gm_scanout_pitch);
  SetForegroundWindow(game);SetCapture(game);CHECK(GetCapture()==game);
  /* 8622 show 69633, 8693 hide 69677, 8844/8870 repeated menu shows. */
  ShowWindow(menu,5);SetForegroundWindow(menu);ShowWindow(game,0);
  gm_scanout_pitch=800*2;gm_scanout_w=800;gm_scanout_h=600;
  CHECK(!w32_user_display_lease((uintptr_t)menu,800,600,16,&l) && l.pitch==gm_scanout_pitch);
  gm_scanout_pitch=640*2;gm_scanout_w=640;gm_scanout_h=480;
  CHECK(!w32_user_display_lease((uintptr_t)menu,640,480,16,&l) && l.pitch==gm_scanout_pitch);
  ShowWindow(menu,5);ShowWindow(menu,1);ShowWindow(game,0);discard();
  for(UINT i=0;i<6;i++) {
    struct ciuki_input_event e={.type=CIUKI_INPUT_MOTION,.value=320,.value2=240};
    u32_input(u32_window(game),&e);
    e.type=CIUKI_INPUT_BUTTON;e.code=1;e.value=1;
    u32_input(u32_window(game),&e);e.value=0;u32_input(u32_window(game),&e);
    MSG message;while(PeekMessageA(&message,0,0,0,PM_REMOVE))DispatchMessageA(&message);
  }
  printf("TRACE fx-hlmenu6 USER input clicks=%u releases=%u wrong=%u\n",hm6_down,hm6_up,hm6_wrong);
  fflush(stdout);
  CHECK(hm6_down==6 && hm6_up==6 && !hm6_wrong);
  struct ciuki_input_event key={.type=CIUKI_INPUT_KEY,.code=0x1e,.value=1};
  u32_input(u32_window(menu),&key);key.value=0;u32_input(u32_window(menu),&key);
  MSG message;while(PeekMessageA(&message,0,0,0,PM_REMOVE))DispatchMessageA(&message);
  CHECK(hm6_keys==2 && !hm6_wrong);
  /* An iconic window keeps WS_VISIBLE but is not a point candidate. */
  ReleaseCapture();ShowWindow(game,7);SetForegroundWindow(menu);discard();
  CHECK(WindowFromPoint((POINT){320,240})==menu);
  DestroyWindow(game);
}
static void test_hlmenu6(const char *only) {
  host_modules=real_gdi=1;u32_gdi=0;u32_gdi_ensure();CHECK(host_gdi_proc);
  gm_brush=host_gdi_proc("CreateSolidBrush");gm_delete=host_gdi_proc("DeleteObject");
  WNDCLASSA wc={0};wc.lpfnWndProc=hm6_proc;wc.lpszClassName="hlmenu6 input";CHECK(RegisterClassA(&wc));
  wc.lpfnWndProc=gm_proc;wc.lpszClassName="gamemenus page";RegisterClassA(&wc);
  if(!strcmp(only,"bench")){hm6_benchmark();return;}
  if(!strcmp(only,"modes")) {
    extern int modeseam_inventory;modeseam_inventory=1;
    UINT first=outgoing_count;
    uint8_t dm[156];
    for(UINT k=0;k<3;k++) {
      static const UINT sizes[3][2]={{1024,768},{800,600},{640,480}};
      q3_devmode(dm,148,0x40000|0x80000|0x100000,sizes[k][0],sizes[k][1],16);
      CHECK(!ChangeDisplaySettingsA(dm,4));
    }
    HWND carrier=0;
    for(UINT k=0;k<u32_window_end;k++)if(u32_windows[k].lease_wanted && u32_windows[k].lease.active)
      carrier=u32_windows[k].handle;
    CHECK(carrier);
    HWND shim=gm_window(WS_VISIBLE|WS_POPUP,0,0,800,600,0,0x203040);
    struct dd_lease shim_lease;
    CHECK(!w32_user_display_lease((uintptr_t)shim,800,600,16,&shim_lease) && shim_lease.active);
    CHECK(!u32_window(carrier)->lease.active);
    UINT releases=0;
    for(UINT k=first;k<outgoing_count;k++)if(outgoing[k].data[1]==DESK_V3_LEASE && !desk_get32(outgoing[k].data+16))releases++;
    printf("TRACE fx-hlmenu6 USER modes replacements=2 shim_replacement=1 releases=%u\n",releases);fflush(stdout);
    CHECK(!releases);
    CHECK(!ChangeDisplaySettingsA(0,0));
    UINT restores=0;
    for(UINT k=first;k<outgoing_count;k++)if(outgoing[k].data[1]==DESK_V3_LEASE && desk_get32(outgoing[k].data+16)==DESK_V3_LEASE_RESTORE)restores++;
    CHECK(restores==1);DestroyWindow(shim);
    puts("PASS fx-hlmenu6 USER CDS: in-place replacements, explicit immediate registry restore");return;
  }
  hm6_menu=CreateWindowExA(0,"hlmenu6 input","",WS_VISIBLE|WS_POPUP,0,0,640,480,0,0,0,0);CHECK(hm6_menu);
  SetWindowLongA(hm6_menu,GWL_USERDATA,0x203040);
  if(!strcmp(only,"input")){gm_settle();hm6_input(hm6_menu);DestroyWindow(hm6_menu);discard();return;}
  if(strstr(only,"native")) {
    resident_model_enabled=1;resident_model_reset();resident_model_bpp=16;
    resident_model_refuse_offscreen=strstr(only,"refused")!=0;
  }
  struct dd_lease l;CHECK(!w32_user_display_lease((uintptr_t)hm6_menu,640,480,16,&l));
  gm_scanout_pitch=l.pitch;gm_scanout_bpp=16;gm_scanout_w=640;gm_scanout_h=480;gm_settle();
  HWND buttons[9];
  for(UINT k=0;k<9;k++) buttons[k]=gm_window(WS_CHILD|WS_VISIBLE,50,180+32*k,196,26,hm6_menu,0xffcc00);
  gm_settle();
  UINT expired=u32_paint_hold_expired;
  SetWindowLongA(hm6_menu,GWL_USERDATA,0x1040a0);
  InvalidateRect(hm6_menu,0,1);for(UINT k=0;k<9;k++)InvalidateRect(buttons[k],0,1);
  hm6_watch=1;gm_frame_hook=hm6_frame;resident_model_observe=hm6_frame;
  UpdateWindow(hm6_menu); /* paints children synchronously; re-invalidate below for a progressing queue */
  gm_settle();
  hm6_bad=hm6_frames=0;
  SetWindowLongA(hm6_menu,GWL_USERDATA,0x203040);InvalidateRect(hm6_menu,0,1);UpdateWindow(hm6_menu);gm_settle();
  SetWindowLongA(hm6_menu,GWL_USERDATA,0x1040a0);
  InvalidateRect(hm6_menu,0,1);for(UINT k=0;k<9;k++)InvalidateRect(buttons[k],0,1);
  SendMessageA(hm6_menu,WM_PAINT,0,0);u32_flush_now();
  BOOL long_paint=!strcmp(only,"paint-long");PAINTSTRUCT long_ps={0};HDC long_dc=0;
  if(long_paint) {
    InvalidateRect(hm6_menu,0,1);long_dc=BeginPaint(hm6_menu,&long_ps);CHECK(long_dc);
    gm_fill(long_dc,(RECT){0,0,640,480},0x1040a0);u32_flush_now();
  }
  DWORD start=ui_kernel_ticks();
  /* Slow but progressing controls: each gap < 200 ms, total 900 ms.
   * This checks the publication policy separately from CPU performance. */
  for(UINT k=0;k<9;k++) {
    ui_kernel_pause(100);
    if(long_paint)gm_fill(long_dc,(RECT){620,450,630,460},0x1040a0);
    else SendMessageA(buttons[k],WM_PAINT,0,0);
    u32_flush_now();
    printf("TRACE fx-hlmenu6 USER paint step=%u elapsed_ms=%u half=%u frames=%u\n",k,ui_kernel_ticks()-start,hm6_bad,hm6_frames);
  }
  if(long_paint) {
    CHECK(EndPaint(hm6_menu,&long_ps));
    for(UINT k=0;k<9;k++)SendMessageA(buttons[k],WM_PAINT,0,0);
    u32_flush_now();
  }
  gm_frame_hook=0;hm6_watch=0;
  CHECK(!hm6_bad && hm6_pixel(320,40)==hl_pack(16,0x1040a0));
  CHECK(u32_paint_hold_expired==expired);
  /* A stopped tree still expires 200 ms after its last actual completion. */
  InvalidateRect(buttons[0],0,1);HDC dc=GetDC(hm6_menu);gm_fill(dc,(RECT){300,200,310,210},0x00ffff);ReleaseDC(hm6_menu,dc);
  u32_flush_now();CHECK(u32_paint_hold_due()<=200);ui_kernel_pause(200);u32_flush_now();
  CHECK(hm6_pixel(305,205)==hl_pack(16,0x00ffff));
  puts("PASS fx-hlmenu6 USER paint: progressing 900ms page atomic, stopped tree bounded at 200ms");
  resident_model_observe=0;
  DestroyWindow(hm6_menu);discard();
}
