/* Observe scanout after every resident mutation (not just SHOW), and after
 * every RAM FRAME. The independent serial-thread oracle owns elapsed time;
 * USER's hold fields never decide whether a publication is safe. */
static struct hm6_oracle *hm6_r4_model;
static DWORD hm6_r4_before[3];
static UINT hm6_r4_publications,hm6_r4_half,hm6_r4_checks,hm6_r4_sequences;
static UINT hm6_r4_step,hm6_r4_event;
static DWORD hm6_r4_old,hm6_r4_old_second;
static BOOL hm6_r4_second;
static LRESULT W32API hm6_r4_erase_proc(HWND h,UINT message,WPARAM wp,LPARAM lp) {
  if(message==WM_ERASEBKGND) {
    RECT all;CHECK(GetClientRect(h,&all));
    gm_fill((HDC)(uintptr_t)wp,all,0x405060);
    return 1;
  }
  return gm_proc(h,message,wp,lp);
}
static void hm6_r4_progress_observe(void) {
  hm6_r4_publications++;
  hm6_r4_half+=hm6_pixel(5,5)!=hm6_r4_old ||
      (hm6_r4_second && hm6_pixel(85,45)!=hm6_r4_old_second);
  CHECK(!hm6_r4_half);
}
static BOOL hm6_r4_expected(struct hm6_oracle *m,UINT at) {
  struct u32_window *root=u32_root(u32_window(m->h[at]));
  for(UINT i=0;i<3;i++) {
    struct u32_window *w=u32_window(m->h[i]);
    if(u32_root(w)!=root || !w->redraw || !u32_paintable(w) || IsIconic(w->handle) ||
        (!m->open[i] && !u32_needs_paint(w)))continue;
    for(UINT j=0;j<3;j++)
      if(m->selected[j] && !m->paused[j] && u32_window(m->h[j])->tid==w->tid && m->age[j]<200)
        return 0;
  }
  return 1;
}
static DWORD hm6_r4_sample(HWND h) {
  POINT p=u32_surface_origin(u32_window(h));
  return hm6_pixel((UINT)p.x+5,(UINT)p.y+5);
}
static void hm6_r4_observe(void) {
  struct hm6_oracle *m=hm6_r4_model;
  if(!m)return;
  (void)hm6_oracle_ready(m,-1);
  hm6_r4_publications++;
  for(UINT i=0;i<3;i++)if(IsWindowVisible(m->h[i]) && !hm6_r4_expected(m,i) &&
      hm6_r4_sample(m->h[i])!=hm6_r4_before[i]) {
    hm6_r4_half++;
    printf("TRACE fx-hlmenu6 r4 unsafe sequence=%u window=%u before=%x after=%x\n",
        hm6_r4_sequences,i,hm6_r4_before[i],hm6_r4_sample(m->h[i]));fflush(stdout);
    for(UINT j=0;j<3;j++) {
      struct u32_window *w=u32_window(m->h[j]);
      printf("TRACE fx-hlmenu6 r4 state step=%u event=%u window=%u selected=%u paused=%u age=%u open=%u pending=%u visible=%u wait=%u progress=%u pause=%u now=%u\n",
          hm6_r4_step,hm6_r4_event,j,m->selected[j],m->paused[j],m->age[j],m->open[j],u32_needs_paint(w),
          IsWindowVisible(m->h[j]),w->paint_wait_at,w->paint_wait_progress_at,w->paint_wait_paused_at,u32_ticks());
    }
    fflush(stdout);
    CHECK(!hm6_r4_half);
  }
  /* A synchronous API may complete one paint and then invalidate again.
   * Preserve each admitted picture immediately, rather than retrospectively
   * judging that earlier complete publication against the later hold. */
  for(UINT i=0;i<3;i++)hm6_r4_before[i]=hm6_r4_sample(m->h[i]);
}
static void hm6_r4_snapshot(struct hm6_oracle *m) {
  for(UINT i=0;i<3;i++)hm6_r4_before[i]=hm6_r4_sample(m->h[i]);
}
static void hm6_r4_check(struct hm6_oracle *m,int progress) {
  (void)hm6_oracle_ready(m,progress);
  u32_flush_now();
  (void)hm6_oracle_ready(m,-1);
  for(UINT i=0;i<3;i++) {
    struct u32_window *w=u32_root(u32_window(m->h[i]));
    BOOL expected=hm6_r4_expected(m,i),actual=u32_paint_tree_ready(w,u32_ticks());
    hm6_r4_checks++;
    if(actual!=expected) {
      printf("TRACE fx-hlmenu6 r4 readiness sequence=%u window=%u expected=%u actual=%u age=%u,%u,%u\n",
          hm6_r4_sequences,i,expected,actual,m->age[0],m->age[1],m->age[2]);fflush(stdout);
    }
    CHECK(actual==expected);
    if(!IsWindowVisible(m->h[i]))
      CHECK(!u32_window(m->h[i])->paint_wait_at && !u32_window(m->h[i])->paint_wait_progress_at &&
          !u32_window(m->h[i])->paint_wait_paused_at);
  }
  hm6_r4_observe();
}
static void hm6_r4_schedule(const UINT *order,UINT hide,UINT delay,BOOL other_thread) {
  struct hm6_oracle m={0};
  hm6_sequence_clock+=1000;
  m.h[0]=gm_window(WS_POPUP|WS_VISIBLE,0,0,64,48,0,0x203040);
  m.h[1]=gm_window(WS_POPUP|WS_VISIBLE,80,0,16,16,0,0x004000);
  m.h[2]=gm_window(WS_POPUP|WS_VISIBLE,160,0,32,32,0,0x000040);
  gm_settle();
  DWORD saved_tid=u32_window(m.h[2])->tid;
  if(other_thread) {
    ui_kernel_switch(1);CHECK(u32_thread());DWORD tid=u32_tid();ui_kernel_switch(0);
    u32_window(m.h[2])->tid=tid;peer=1;ui_kernel_schedule(schedule_peer);
  }
  /* Queue a second top-level page before the first painter opens. */
  InvalidateRect(m.h[1],0,1);InvalidateRect(m.h[2],0,1);
  hm6_r4_snapshot(&m);hm6_r4_model=&m;
  resident_model_observe=hm6_r4_observe;gm_frame_hook=hm6_r4_observe;
  hm6_r4_check(&m,-1);
  PAINTSTRUCT ps={0};HDC dc=0;
  for(UINT step=0;step<HM6_ACTIONS;step++) {
    hm6_r4_step=step;hm6_r4_event=order[step];
    hm6_r4_snapshot(&m);
    /* Additional elapsed waits before, during and after a pause. The
     * 73/137 ms split crosses the bound without forgiving earlier waits. */
    hm6_sequence_clock+=(step&1) ? 73 : 137;
    ui_kernel_pause((step&1) ? 73 : 137);
    hm6_r4_check(&m,-1);hm6_r4_snapshot(&m);
    int progress=-1;
    switch(order[step]) {
    case HM6_BEGIN: m.open[1]=1;dc=BeginPaint(m.h[1],&ps);CHECK(dc);break;
    case HM6_PROGRESS: {
      const struct u32_surface *s=u32_display_target(u32_root(u32_window(m.h[1])));
      UINT x=5;
      uint8_t before[4];memcpy(before,(uint8_t *)s->pixels+5*s->pitch+x*(s->format==U32_SURFACE_XRGB8888 ? 4 : 2),2);
      gm_fill(dc,(RECT){0,0,16,16},0xffcc00);
      if(memcmp(before,(uint8_t *)s->pixels+5*s->pitch+x*(s->format==U32_SURFACE_XRGB8888 ? 4 : 2),2))progress=1;
      break;
    }
    case HM6_END: m.open[1]=0;CHECK(EndPaint(m.h[1],&ps));dc=0;break;
    case HM6_SIBLING: SendMessageA(m.h[2],WM_PAINT,0,0);break;
    case HM6_HIDE:
      ShowWindow(m.h[hide],0);
      for(UINT i=0;i<3;i++)if(!IsWindowVisible(m.h[i]))m.selected[i]=0;
      break;
    case HM6_SHOW: ShowWindow(m.h[hide],5);break;
    case HM6_WAIT: hm6_sequence_clock+=delay;ui_kernel_pause(delay);break;
    }
    hm6_r4_check(&m,progress);
  }
  CHECK(!dc);
  hm6_r4_snapshot(&m);hm6_sequence_clock+=200;ui_kernel_pause(200);hm6_r4_check(&m,-1);
  CHECK(u32_paint_tree_ready(u32_window(m.h[0]),u32_ticks()));
  hm6_r4_model=0;resident_model_observe=0;gm_frame_hook=0;
  u32_window(m.h[2])->tid=saved_tid;ui_kernel_schedule(0);
  DestroyWindow(m.h[2]);DestroyWindow(m.h[1]);DestroyWindow(m.h[0]);discard();
  outgoing_count=0;hm6_r4_sequences++;
}
static void hm6_r4_permute(UINT *order,UINT used,UINT depth) {
  if(depth==HM6_ACTIONS) {
    for(UINT hide=0;hide<3;hide++)for(UINT delay=199;delay<=201;delay++)
      for(UINT thread=0;thread<2;thread++)
        hm6_r4_schedule(order,hide,delay,thread);
    return;
  }
  for(UINT event=0;event<HM6_ACTIONS;event++) {
    if(used&(1u<<event))continue;
    if((event==HM6_PROGRESS && !(used&(1u<<HM6_BEGIN))) ||
       (event==HM6_END && !(used&(1u<<HM6_PROGRESS))) ||
       (event==HM6_SHOW && !(used&(1u<<HM6_HIDE))))continue;
    order[depth]=event;hm6_r4_permute(order,used|(1u<<event),depth+1);
  }
}
static void hm6_round4(const char *only) {
  CHECK(u32_paint_tree_ready);
  if(!strncmp(only,"children-",9)) {hm6_round3(only+9);return;}
  if(!strcmp(only,"activation")) {
    extern int modeseam_inventory;modeseam_inventory=1;
    void (*saved_hook)(const struct ciuki_message *,BOOL)=desk_reply_hook;
    desk_reply_hook=seam_display_hook;
    uint8_t dm[156];DWORD mode[3];
    q3_devmode(dm,148,0x40000|0x80000|0x100000,640,480,16);
    CHECK(!ChangeDisplaySettingsA(dm,4));HWND carrier=GetForegroundWindow();CHECK(carrier);
    HWND renderer=gm_window(WS_POPUP|WS_VISIBLE,0,0,800,600,0,0x203040);
    struct dd_lease before,after;
    CHECK(!w32_user_display_lease(U32_PTR(renderer),800,600,16,&before) && before.active);
    CHECK(!u32_window(carrier)->lease.active);SetForegroundWindow(renderer);
    ui_kernel_switch(1);CHECK(u32_thread());peer=0;ui_kernel_schedule(schedule_peer);
    desk_reply_hook=0;activate_fixture_error=-5;
    q3_devmode(dm,148,0x40000|0x80000|0x100000,1024,768,16);
    UINT sent=outgoing_count;
    CHECK(ChangeDisplaySettingsA(dm,4|0x40000000u)==-1);
    activate_fixture_error=0;desk_reply_hook=seam_display_hook;
    CHECK(w32_user_display_mode(mode) && mode[0]==640 && mode[1]==480);
    w32_user_display_poll(U32_PTR(renderer),&after);
    CHECK(after.active && before.token==after.token && before.generation==after.generation);
    CHECK(IsWindow(carrier));
    CHECK(!ChangeDisplaySettingsA(0,0));
    UINT restores=0,releases=0;
    for(UINT i=sent;i<outgoing_count;i++)if(outgoing[i].data[1]==DESK_V3_LEASE) {
      DWORD op=desk_get32(outgoing[i].data+16);
      restores+=op==DESK_V3_LEASE_RESTORE;releases+=!op;
    }
    printf("TRACE fx-hlmenu6 r4 activation restores=%u releases=%u logical_mode=640x480 live_mode=800x600\n",restores,releases);fflush(stdout);
    CHECK(restores==1 && !releases && !w32_user_display_mode(mode));
    CHECK(!u32_window(renderer)->lease_wanted && !IsWindow(carrier));
    ui_kernel_switch(0);ui_kernel_schedule(0);DestroyWindow(renderer);desk_reply_hook=saved_hook;
    puts("PASS fx-hlmenu6 r4 failed cross-thread activation retains immediate restore carrier");return;
  }
  BOOL generated=!strncmp(only,"generated-",10),primary=!strcmp(only,"primary");
  BOOL native=primary || strstr(only,"native") || strstr(only,"refused");
  resident_model_enabled=native;
  if(native) {resident_model_reset();resident_model_bpp=16;resident_model_refuse_offscreen=primary || strstr(only,"refused");}
  WNDCLASSA wc={0};wc.lpfnWndProc=hm6_r4_erase_proc;wc.lpszClassName="hlmenu6 r4 erase";
  CHECK(RegisterClassA(&wc));
  HWND lease=CreateWindowExA(0,wc.lpszClassName,"",WS_POPUP|WS_VISIBLE,0,0,640,480,0,0,0,0);
  CHECK(lease);SetWindowLongA(lease,GWL_USERDATA,0x203040);
  struct dd_lease l;CHECK(!w32_user_display_lease(U32_PTR(lease),640,480,16,&l));
  gm_scanout_pitch=l.pitch;gm_scanout_bpp=16;gm_scanout_w=640;gm_scanout_h=480;gm_settle();
  if(generated) {
    ShowWindow(lease,0);gm_settle();
    DWORD (*saved_ticks)(void)=u32_backend.ticks;
    hm6_sequence_clock=u32_ticks();u32_backend.ticks=hm6_sequence_ticks;
    UINT order[HM6_ACTIONS];hm6_r4_permute(order,0,0);
    u32_backend.ticks=saved_ticks;
    CHECK(hm6_r4_sequences==7560 && !hm6_r4_half);
    printf("PASS fx-hlmenu6 r4 %s schedules=%u checks=%u scanout_observations=%u half=%u (three trees, waits 73/137/199/200/201ms)\n",
        only,hm6_r4_sequences,hm6_r4_checks,hm6_r4_publications,hm6_r4_half);
  } else {
    HWND second=primary ? 0 : gm_window(WS_POPUP|WS_VISIBLE,80,40,40,40,0,0x004000);
    gm_settle();
    if(primary)CHECK(u32_display_target(u32_window(lease))!=&u32_window(lease)->surface);
    DWORD old=hm6_pixel(5,5),old_second=second ? hm6_pixel(85,45) : 0;
    hm6_r4_old=old;hm6_r4_old_second=old_second;hm6_r4_second=!!second;
    resident_model_observe=hm6_r4_progress_observe;gm_frame_hook=hm6_r4_progress_observe;
    InvalidateRect(lease,0,1);if(second)InvalidateRect(second,0,1);
    PAINTSTRUCT ps;HDC dc=BeginPaint(lease,&ps);CHECK(dc);
    UINT half=0,black_ms=0;
    for(UINT step=0;step<5;step++) {
      ui_kernel_pause(100);gm_fill(dc,(RECT){0,0,50,50},0xffcc00+step*0x100);
      u32_flush_now();
      half+=hm6_pixel(5,5)!=old || (second && hm6_pixel(85,45)!=old_second);
      black_ms+=hm6_pixel(5,5)==0 ? 100 : 0;
      printf("TRACE fx-hlmenu6 r4 %s step=%u half=%u black_ms=%u observed=%u\n",
          only,step,half,black_ms,hm6_r4_publications);fflush(stdout);
      CHECK(!half && !black_ms);
      if(second)CHECK(!u32_paint_tree_ready(u32_window(second),u32_ticks()));
    }
    resident_model_observe=0;gm_frame_hook=0;
    CHECK(EndPaint(lease,&ps));if(second)SendMessageA(second,WM_PAINT,0,0);u32_flush_now();
    CHECK(hm6_pixel(5,5)!=old);if(second)DestroyWindow(second);
    printf("PASS fx-hlmenu6 r4 %s zero half-drawn publications across progressing paints\n",only);
  }
  DestroyWindow(lease);discard();resident_model_observe=0;resident_model_enabled=0;resident_model_reset();
}
