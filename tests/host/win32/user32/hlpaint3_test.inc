/* Boot 181. Observe scanout at each device transfer, including transfers
 * while the main thread is in a synchronous application callback. */
extern void hlpaint3_replay(DWORD dc);
uint64_t g_tsc_per_ms;
static BOOL hp_work;
static unsigned hp_seen,hp_observed;
static RECT hp_erase;
static void hp_observe(void) {
  hp_observed++;
  for (unsigned i=0;i<9;i++) {
    DWORD pixel=hm6_pixel(55,185+32*i);
    if (pixel==hl_pack(16,0x00ff00)) hp_seen|=1u<<i;
    else CHECK(!(hp_seen&(1u<<i)));
  }
}
static LRESULT W32API hp_proc(HWND h,UINT m,WPARAM wp,LPARAM lp) {
  if (m!=WM_ERASEBKGND) return hm9_proc(h,m,wp,lp);
  PAINTSTRUCT ps;
  HDC dc=BeginPaint(h,&ps);
  CHECK(dc);
  hp_erase=ps.rcPaint;
  hm9_erases++;
  RECT all;
  CHECK(GetClientRect(h,&all));
  if (hp_work) {
    hp_work=0;
    hlpaint3_replay(U32_PTR(dc));
    hm9_clock+=840;
  }
  gm_fill(dc,all,hm9_colour);
  CHECK(EndPaint(h,&ps));
  u32_flush_now();
  return 1;
}
/* Use one open BeginPaint. The ordinary idle deadline is never reached. */
static void hp_busy(const char *mode) {
  extern volatile DWORD gdi_paint_model_tick;
  BOOL native=!strcmp(mode,"resident"),buffered=!strcmp(mode,"buffered");
  BOOL leased=native || !strcmp(mode,"lease");
  gdi_paint_model_tick=hm9_clock;
  if (native) {
    resident_model_enabled=1;resident_model_reset();resident_model_bpp=16;
  }
  WNDCLASSA wc={.lpfnWndProc=gm_proc,.lpszClassName="busy first paint"};
  CHECK(RegisterClassA(&wc));
  HWND h=CreateWindowExA(0,wc.lpszClassName,"",WS_POPUP,0,0,640,480,0,0,0,0);
  CHECK(h);
  struct u32_window *w=u32_window(h);
  if (leased || buffered) {
    struct dd_lease l;
    CHECK(!w32_user_display_lease(U32_PTR(h),640,480,16,&l));
    gm_scanout_pitch=l.pitch;gm_scanout_bpp=16;gm_scanout_w=640;gm_scanout_h=480;
    if (buffered) w32_user_display_release(U32_PTR(h));
    CHECK(w->paint_buffered && !!u32_display_leased()==leased);
  }
  CHECK(!ShowWindow(h,5));
  PAINTSTRUCT ps;
  HDC dc=BeginPaint(h,&ps);
  CHECK(dc && w->paint_first_show && w->paint_first_show_at);
  DWORD start=w->paint_first_show_at;
  for (unsigned i=0;i<100;i++) {
    gdi_paint_model_tick=hm9_clock=start+i*100;
    DWORD rgb=i%2 ? 0x00ff00 : 0xff0000;
    gm_fill(dc,(RECT){0,0,16,16},rgb);
    u32_flush_now();
    if (i<2) {
      CHECK(w->paint_first_show && u32_paint_hold_due()==200-i*100);
      CHECK(!hm6_r11_pixel(h,5,5));
      if (native) CHECK(!resident_model_shown);
      else if (leased) CHECK(!hm6_pixel(5,5));
    } else {
      CHECK(!w->paint_first_show && w->dcs);
      if (leased) CHECK(hm6_pixel(5,5)==hl_pack(16,rgb));
      else if (buffered || i==2) CHECK(hm6_r11_pixel(h,5,5)==rgb);
    }
  }
  gdi_paint_model_tick=hm9_clock=start+10000;
  CHECK(EndPaint(h,&ps));u32_flush_now();
  CHECK(!w->paint_first_busy && !w->paint_hold_at);
  if (leased || buffered) {
    /* A subsequent, unrelated paint still has its own progress bound. */
    CHECK(InvalidateRect(h,0,0));
    dc=BeginPaint(h,&ps);CHECK(dc);
    gm_fill(dc,(RECT){0,0,16,16},0x0000ff);u32_flush_now();
    CHECK(!u32_paint_tree_ready(w,hm9_clock));
    CHECK(EndPaint(h,&ps));
  }
  if (leased) w32_user_display_release(U32_PTR(h));
  CHECK(DestroyWindow(h));
  if (native) {resident_model_enabled=0;resident_model_reset();}
  printf("PASS busy first paint %s writes=100 interval=100ms elapsed=10000ms published=200ms\n",mode);
}
/* Two kernel-model GUI threads. A already has a picture on screen and
 * keeps changing its private backing. B paints two islands over A. */
static void hp_trees(const char *mode) {
  BOOL saturated=!strncmp(mode,"overflow",8);
  DWORD bpp=!strncmp(mode,"overflow32-",11) ? 32 : 16;
  const char *path=strchr(mode,'-')+1;
  BOOL app=!strcmp(path,"app");
  BOOL native=!app && strcmp(path,"ram")!=0;
  if (native) {
    resident_model_enabled=1;resident_model_reset();resident_model_bpp=bpp;
    resident_model_refuse_offscreen=!strcmp(path,"primary");
  }
  WNDCLASSA wc={.lpfnWndProc=gm_proc,.lpszClassName="gamemenus page"};
  CHECK(RegisterClassA(&wc));
  HWND a=gm_window(WS_VISIBLE|WS_POPUP,0,0,640,480,0,0x0000ff);
  struct dd_lease l;
  CHECK(!w32_user_display_lease(U32_PTR(a),640,480,bpp,&l) && l.bpp==bpp);
  gm_scanout_pitch=l.pitch;gm_scanout_bpp=bpp;gm_scanout_w=640;gm_scanout_h=480;
  gm_settle();
  /* Allocate these before B so the production window walk queues their
   * eight disjoint paints first, all in the flush at B's deadline. */
  HWND row[8];
  if (saturated) {
    for (UINT i=0;i<8;i++)
      row[i]=gm_window(WS_VISIBLE|WS_POPUP,40+64*i,180,16,16,0,0x0000ff);
    gm_settle();
  }
  DWORD blue=hl_pack(bpp,0x0000ff),green=hl_pack(bpp,0x00ff00);
  CHECK(!u32_window(a)->paint_first_show && hm6_pixel(85,45)==blue);
  DWORD front=blue;
  if (app) {
    /* A renderer frame replaces the pixels on screen without updating
     * USER's RAM shadow. A bounding FRAME would overwrite the gap. */
    w32_user_display_presented(l.token,l.generation);
    memset(gm_scanout,0x77,(size_t)l.pitch*480);
    front=bpp==16 ? 0x7777 : 0x777777;
  }
  CHECK(InvalidateRect(a,0,0));
  PAINTSTRUCT pa,pb;
  HDC da=BeginPaint(a,&pa);CHECK(da);
  /* At 32 bpp A never touches the gap. Finishing its paint must not
   * replace the renderer frame there with A's old blue backing. */
  RECT ink={0,0,bpp==32 ? 64 : 200,120};
  gm_fill(da,ink,0xff0000);u32_flush_now();
  ui_kernel_switch(1);
  HWND b=gm_window(WS_POPUP,80,40,96,64,0,0);
  CHECK(u32_window(a)->tid!=u32_window(b)->tid);
  CHECK(!ShowWindow(b,5));
  HDC db=BeginPaint(b,&pb);CHECK(db);
  DWORD start=u32_window(b)->paint_first_show_at;
  CHECK(start && start==hm9_clock);
  gm_fill(db,(RECT){0,0,16,16},0x00ff00);
  gm_fill(db,(RECT){32,0,48,16},0x00ff00);
  for (UINT ms=0;ms<=1000;ms+=100) {
    hm9_clock=start+ms;
    ui_kernel_switch(0);
    if (saturated && ms==200) {
      u32_flush_hold++;
      for (UINT i=0;i<8;i++) {
        HDC dc=GetDC(row[i]);CHECK(dc);
        gm_fill(dc,(RECT){0,0,16,16},0xffff00);
        CHECK(ReleaseDC(row[i],dc));
      }
      u32_flush_hold--;
    }
    if (ms) gm_fill(da,ink,ms%200 ? 0xff00ff : 0xff0000);
    u32_flush_now();
    CHECK(!u32_paint_tree_ready(u32_window(a),hm9_clock));
    CHECK(hm6_pixel(5,5)==front && hm6_pixel(105,45)==front);
    if (saturated) for (UINT i=0;i<8;i++)
      CHECK(hm6_pixel(45+64*i,185)==(ms<200 ? front : hl_pack(bpp,0xffff00)));
    if (ms<200) {
      CHECK(u32_paint_hold_due()==200-ms);
      CHECK(hm6_pixel(85,45)==front && hm6_pixel(117,45)==front);
    } else {
      CHECK(!u32_window(b)->paint_first_show && hm6_r11_pixel(b,5,5)==0x00ff00);
      CHECK(hm6_pixel(85,45)==green && hm6_pixel(117,45)==green);
    }
  }
  CHECK(EndPaint(a,&pa));u32_flush_now();
  CHECK(hm6_pixel(5,5)==hl_pack(bpp,0xff0000) && hm6_pixel(85,45)==green);
  CHECK(hm6_pixel(105,45)==(bpp==32 ? front : hl_pack(bpp,0xff0000)));
  if (saturated) CHECK(hm6_pixel(85,160)==front);
  ui_kernel_switch(1);
  CHECK(EndPaint(b,&pb) && DestroyWindow(b));
  ui_kernel_switch(0);
  if (saturated) for (UINT i=0;i<8;i++) CHECK(DestroyWindow(row[i]));
  w32_user_display_release(U32_PTR(a));CHECK(DestroyWindow(a));
  if (native) {resident_model_enabled=0;resident_model_reset();}
  printf("PASS two trees %s interval=100ms scanout=200ms gap preserved\n",mode);
}
static UINT hp_effects;
static LRESULT W32API hp_show_proc(HWND h,UINT m,WPARAM wp,LPARAM lp) {
  if (m==WM_ACTIVATE || m==WM_NCACTIVATE || m==WM_SHOWWINDOW || m==WM_WINDOWPOSCHANGING ||
      m==WM_WINDOWPOSCHANGED || m==WM_ERASEBKGND || m==WM_PAINT) hp_effects++;
  return gm_proc(h,m,wp,lp);
}
static void hp_shows(void) {
  WNDCLASSA wc={.lpfnWndProc=hp_show_proc,.lpszClassName="show activation"};
  CHECK(RegisterClassA(&wc));
  /* The desktop fixture acknowledges requests without sending focus
   * events. Exercise USER's synchronous background activation path. */
  activate_fixture_error=-13;
  HWND h=CreateWindowExA(0,wc.lpszClassName,"",WS_POPUP,0,0,160,120,0,0,0,0);
  HWND other=CreateWindowExA(0,wc.lpszClassName,"",WS_POPUP|WS_VISIBLE,200,0,80,40,0,0,0,0);
  CHECK(h && other && GetActiveWindow()==other);
  CHECK(!ShowWindow(h,1) && GetActiveWindow()==h);
  static const int normal[]={5,1,4,9,10};
  for (unsigned zoom=0;zoom<2;zoom++) {
    if (zoom) CHECK(ShowWindow(h,3) && IsZoomed(h) && GetActiveWindow()==h);
    SetActiveWindow(other);gm_settle();
    CHECK(GetActiveWindow()==other && !GetUpdateRect(h,0,0));
    struct u32_window *w=u32_window(h);
    HWND focus=GetFocus();
    UINT requests=sent_count(DESK_V3_ACTIVATE);
    RECT rect=w->rect;
    hp_effects=0;
    for (unsigned i=0;i<(zoom ? 1 : sizeof(normal)/sizeof(*normal));i++) {
      CHECK(ShowWindow(h,zoom ? 3 : normal[i]));
      CHECK(GetActiveWindow()==other && GetFocus()==focus && !hp_effects);
      CHECK(sent_count(DESK_V3_ACTIVATE)==requests);
      CHECK(EqualRect(&rect,&w->rect) && !GetUpdateRect(h,0,0) && !w->damage.n);
      CHECK(!w->paint_first_show && !w->paint_hold_at);
    }
  }
  CHECK(ShowWindow(h,1) && !IsZoomed(h) && GetActiveWindow()==h);
  activate_fixture_error=0;
  CHECK(DestroyWindow(h) && DestroyWindow(other));
  puts("PASS redundant shows and real show/restore activation");
}
#include "hlpaint3_damage.inc"
static void test_hlpaint3(void) {
  /* H0 runs the real resident reader but has no boot calibration. Give
   * the host TSC the units used by the production kernel. */
  DWORD start=hm9_r4_ticks();
  uint64_t cycles=__builtin_ia32_rdtsc();
  hm9_r5_sleep(20);
  g_tsc_per_ms=(__builtin_ia32_rdtsc()-cycles)/(hm9_r4_ticks()-start);
  hm9_r5_main_native=hm9_r4_tid();
  host_gdi_thread_id=hm9_r5_tid;
  host_modules=real_gdi=1;u32_gdi=0;u32_gdi_ensure();
  gm_brush=host_gdi_proc("CreateSolidBrush");gm_delete=host_gdi_proc("DeleteObject");
  DWORD (*ticks)(void)=u32_backend.ticks;
  hm9_clock=u32_ticks()+1;u32_backend.ticks=hm9_ticks;
  const char *scenario=getenv("CIUKI_PAINT_CASE");
  if (scenario) {
    if (!strcmp(scenario,"split64")) hp_saturated(1);
    else if (!strcmp(scenario,"gap65")) hp_saturated(0);
    else if (!strncmp(scenario,"paced-",6) || !strncmp(scenario,"renderer-",9))
      hp_retirement(scenario[0]=='p',strstr(scenario,"-mask")!=0);
    else if (!strncmp(scenario,"property-",9)) {
      DWORD depth=atoi(scenario+9);
      hp_property(depth,0x71c40000u+depth);
    }
    else if (!strcmp(scenario,"shows")) hp_shows();
    else if (!strncmp(scenario,"trees-",6) || !strncmp(scenario,"overflow16-",11) ||
             !strncmp(scenario,"overflow32-",11)) hp_trees(scenario);
    else hp_busy(scenario);
    u32_backend.ticks=ticks;host_gdi_thread_id=0;
    return;
  }
  resident_model_enabled=1;resident_model_reset();resident_model_bpp=16;
  resident_model_refuse_offscreen=!getenv("CIUKI_PAINT_NATIVE");
  WNDCLASSA wc={.lpfnWndProc=hp_proc,.lpszClassName="boot 181 replay"};
  CHECK(RegisterClassA(&wc));
  HWND owner=CreateWindowExA(0,wc.lpszClassName,"",WS_POPUP,0,0,640,480,0,0,0,0);
  CHECK(owner);ShowWindow(owner,5);gm_settle();
  struct dd_lease l;
  CHECK(!w32_user_display_lease(U32_PTR(owner),640,480,16,&l));
  gm_scanout_pitch=l.pitch;gm_scanout_bpp=16;gm_scanout_w=640;gm_scanout_h=480;
  gm_settle();
  HWND root=CreateWindowExA(0,wc.lpszClassName,"",WS_POPUP,0,0,640,480,owner,0,0,0);
  CHECK(root);
  HWND spare=CreateWindowExA(0,"STATIC","",WS_CHILD|WS_VISIBLE|SS_BLACKRECT,6,41,162,26,root,0,0,0);
  CHECK(spare);
  HWND buttons[9];
  for (unsigned i=0;i<9;i++) {
    buttons[i]=CreateWindowExA(0,"BUTTON","",WS_CHILD|BS_OWNERDRAW|(i<3?WS_VISIBLE:0),
        50,180+i*32,196,26,root,(HMENU)(uintptr_t)(105+i),0,0);
    CHECK(buttons[i]);
  }
  resident_model_observe=hp_observe;gm_frame_hook=hp_observe;
  ShowWindow(root,5);
  CHECK(u32_window(root)->paint_hold_at);
  CHECK(ShowWindow(root,5)); /* line 1813, already visible */
  UpdateWindow(buttons[0]);
  hm9_clock+=2201;u32_flush_now();
  hp_observe();
  CHECK(hp_seen==1); /* preserve the completed row while the others are queued */
  gm_settle();
  CHECK((hp_seen&7)==7);
  unsigned erases=hm9_erases,draws=hm9_draws;
  DWORD hold=u32_window(root)->paint_hold_at;
  CHECK(ShowWindow(root,1));
  CHECK(!GetUpdateRect(root,0,0) && u32_window(root)->paint_hold_at==hold);
  gm_settle();
  CHECK(hm9_erases==erases && hm9_draws==draws);
  /* The caller at RVA 685db exposes a hidden child's old bounds. */
  CHECK(ShowWindow(spare,0));gm_settle();
  CHECK(hm9_erases>erases && hp_erase.left==6 && hp_erase.top==41 &&
        hp_erase.right==168 && hp_erase.bottom==67);
  for (unsigned i=3;i<9;i++) ShowWindow(buttons[i],5);
  hp_work=1;
  CHECK(InvalidateRect(root,0,1));
  CHECK(RedrawWindow(root,0,0,0x100|0x80));
  gm_settle();hp_observe();
  CHECK(!hp_work && hp_seen==511 && hp_observed>2);
  resident_model_observe=0;gm_frame_hook=0;
  /* Distinguish the old redundant activation path, too. */
  u32_activate(u32_window(owner),1,1);
  CHECK(GetActiveWindow()==owner);
  HWND active=GetActiveWindow();
  CHECK(ShowWindow(root,1) && GetActiveWindow()==active);
  CHECK(DestroyWindow(root));
  w32_user_display_release(U32_PTR(owner));CHECK(DestroyWindow(owner));
  u32_backend.ticks=ticks;host_gdi_thread_id=0;
  resident_model_enabled=0;resident_model_reset();
  printf("PASS boot 181 idle=2201 repeated normal show, local exposure, scanout checks=%u rows=9\n",hp_observed);
}
