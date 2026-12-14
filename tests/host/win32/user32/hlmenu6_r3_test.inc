/* Finite exhaustive schedules of two painters and a page visibility actor.
 * The oracle owns its clocks and serial queue selection, never reads USER's
 * paint_wait/hold state to decide readiness. Real APIs supply update regions,
 * DC lifetime, visibility, GDI damage and presentation. */
/* Older hlmenu5 comparison units predate this private gate. They never run
 * Round 3; require the real gate whenever a Round 3 case is selected. */
extern BOOL u32_paint_tree_ready(struct u32_window *,DWORD) __attribute__((weak));
struct hm6_oracle {
  HWND h[3];
  BOOL open[3], selected[3], paused[3];
  DWORD age[3], tick;
};
static UINT hm6_r3_sequences,hm6_r3_checks,hm6_r3_half,hm6_r3_progress;
static DWORD hm6_sequence_clock;
static DWORD hm6_sequence_ticks(void) {return hm6_sequence_clock;}
static void seam_display_hook(const struct ciuki_message *,BOOL);
static BOOL hm6_oracle_ready(struct hm6_oracle *m, int progress) {
  BOOL eligible[3],chosen[3]={0},paused[3]={0};
  DWORD now=u32_ticks();
  for(UINT i=0;i<3;i++)if(m->selected[i] && !m->paused[i])m->age[i]+=now-m->tick;
  m->tick=now;
  for(UINT i=0;i<3;i++) {
    struct u32_window *w=u32_window(m->h[i]);
    eligible[i]=w->redraw && u32_paintable(w) && !IsIconic(m->h[0]) &&
        (m->open[i] || u32_needs_paint(w));
    if(eligible[i] && m->open[i]) chosen[i]=1;
  }
  for(UINT i=0;i<3;i++) if(eligible[i] && !m->open[i]) {
    DWORD tid=u32_window(m->h[i])->tid;
    BOOL busy=0;
    for(UINT j=0;j<3;j++) if(eligible[j] && m->open[j] && u32_window(m->h[j])->tid==tid) busy=1;
    if(busy) {paused[i]=1;continue;}
    UINT next=i;
    for(UINT j=0;j<3;j++) if(eligible[j] && !m->open[j] && u32_window(m->h[j])->tid==tid) {
      if(m->selected[j]) {next=j;break;}
      if(j<next)next=j;
    }
    chosen[next]=1;
  }
  BOOL ready=1;
  for(UINT i=0;i<3;i++) {
    if(chosen[i] && (!m->selected[i] || (int)i==progress))m->age[i]=0;
    m->selected[i]=chosen[i] || (paused[i] && m->selected[i]);
    m->paused[i]=paused[i];
    if(chosen[i] && m->age[i]<200)ready=0;
  }
  return ready;
}
static void hm6_oracle_check(struct hm6_oracle *m,int progress) {
  (void)hm6_oracle_ready(m,progress);
  u32_flush_now(); /* harvest pixels of an open paint before querying */
  /* Both gates use the same event clock; transport scheduling remains real. */
  BOOL expected=hm6_oracle_ready(m,-1);
  BOOL actual=u32_paint_tree_ready(u32_window(m->h[0]),u32_ticks());
  hm6_r3_checks++;
  if(actual && !expected)hm6_r3_half++;
  if(actual!=expected) {
    printf("TRACE fx-hlmenu6 r3 generated sequence=%u check=%u expected=%u actual=%u half=%u\n",
        hm6_r3_sequences,hm6_r3_checks,expected,actual,hm6_r3_half);fflush(stdout);
    for(UINT i=0;i<3;i++)printf("TRACE window=%u selected=%u paused=%u age=%u now=%u wait=%u progress=%u pause=%u pending=%u open=%u\n",
        i,m->selected[i],m->paused[i],m->age[i],u32_ticks(),u32_window(m->h[i])->paint_wait_at,
        u32_window(m->h[i])->paint_wait_progress_at,u32_window(m->h[i])->paint_wait_paused_at,
        u32_needs_paint(u32_window(m->h[i])),m->open[i]);
    fflush(stdout);
  }
  CHECK(actual==expected);
  /* Visibility owns the lifetime even before a readiness query happens. */
  for(UINT i=0;i<3;i++) if(!IsWindowVisible(m->h[i]))
    CHECK(!u32_window(m->h[i])->paint_wait_at && !u32_window(m->h[i])->paint_wait_progress_at);
}
enum {HM6_BEGIN,HM6_PROGRESS,HM6_END,HM6_SIBLING,HM6_HIDE,HM6_SHOW,HM6_WAIT,HM6_ACTIONS};
static void hm6_schedule(const UINT *order,UINT hide,UINT delay,BOOL other_thread) {
  struct hm6_oracle m={0};
  hm6_sequence_clock+=1000;
  m.h[0]=gm_window(WS_POPUP|WS_VISIBLE,0,0,64,48,0,0x203040);
  m.h[1]=gm_window(WS_CHILD|WS_VISIBLE,2,2,10,10,m.h[0],0x004000);
  m.h[2]=gm_window(WS_CHILD|WS_VISIBLE,20,2,10,10,m.h[0],0x000040);
  gm_settle();
  DWORD saved_tid=u32_window(m.h[2])->tid;
  if(other_thread) {
    ui_kernel_switch(1);CHECK(u32_thread());DWORD tid=u32_tid();ui_kernel_switch(0);
    u32_window(m.h[2])->tid=tid;
    peer=1;ui_kernel_schedule(schedule_peer); /* service synchronous sends only */
  }
  InvalidateRect(m.h[1],0,1);InvalidateRect(m.h[2],0,1);
  PAINTSTRUCT ps={0};HDC dc=0;
  hm6_oracle_check(&m,-1);
  for(UINT step=0;step<HM6_ACTIONS;step++) {
    int progress=-1;
    switch(order[step]) {
    case HM6_BEGIN: dc=BeginPaint(m.h[1],&ps);CHECK(dc);m.open[1]=1;break;
    case HM6_PROGRESS: {
      const struct u32_surface *s=u32_display_target(u32_window(m.h[0]));
      UINT bytes=s->format==U32_SURFACE_XRGB8888 ? 4 : 2;
      DWORD before=w32_u16((uint8_t *)s->pixels+5*s->pitch+5*bytes);
      gm_fill(dc,(RECT){0,0,10,10},0xffcc00);
      /* A DC clipped empty by hide is not progress, even after show. Only
       * pixels actually produced by GDI can renew the oracle's clock. */
      if(w32_u16((uint8_t *)s->pixels+5*s->pitch+5*bytes)!=before) {progress=1;hm6_r3_progress++;}
      break;
    }
    case HM6_END:
      CHECK(EndPaint(m.h[1],&ps));m.open[1]=0;dc=0;break;
    case HM6_SIBLING:
      /* Direct synchronous paint is legal even while another paint is open.
       * Its completion cannot renew that stopped paint's deadline. */
      SendMessageA(m.h[2],WM_PAINT,0,0);break;
    case HM6_HIDE:
      ShowWindow(m.h[hide],0);
      for(UINT i=0;i<3;i++)if(!IsWindowVisible(m.h[i])) {
        CHECK(!u32_window(m.h[i])->paint_wait_at && !u32_window(m.h[i])->paint_wait_progress_at);
        m.selected[i]=0;
      }
      break;
    case HM6_SHOW: ShowWindow(m.h[hide],5);break;
    case HM6_WAIT: hm6_sequence_clock+=delay;ui_kernel_pause(delay);break;
    }
    hm6_oracle_check(&m,progress);
  }
  CHECK(!dc);
  /* With no further progress every remaining visible wait must stop holding. */
  hm6_sequence_clock+=200;ui_kernel_pause(200);hm6_oracle_check(&m,-1);
  CHECK(u32_paint_tree_ready(u32_window(m.h[0]),u32_ticks()));
  u32_window(m.h[2])->tid=saved_tid;
  ui_kernel_schedule(0);
  DestroyWindow(m.h[0]);discard();
  outgoing_count=0; /* completed schedule; the fixture's wire log is bounded */
  hm6_r3_sequences++;
}
static void hm6_permute(UINT *order,UINT used,UINT depth) {
  if(depth==HM6_ACTIONS) {
    for(UINT hide=0;hide<3;hide++)for(UINT delay=199;delay<=201;delay++)for(UINT thread=0;thread<2;thread++)
      hm6_schedule(order,hide,delay,thread);
    return;
  }
  for(UINT event=0;event<HM6_ACTIONS;event++) {
    if(used&(1u<<event))continue;
    if((event==HM6_PROGRESS && !(used&(1u<<HM6_BEGIN))) ||
       (event==HM6_END && !(used&(1u<<HM6_PROGRESS))) ||
       (event==HM6_SHOW && !(used&(1u<<HM6_HIDE))))continue;
    order[depth]=event;hm6_permute(order,used|(1u<<event),depth+1);
  }
}
static void hm6_round3(const char *only) {
  CHECK(u32_paint_tree_ready);
  if(!strcmp(only,"generated-native") || !strcmp(only,"generated-refused")) {
    resident_model_enabled=1;resident_model_reset();resident_model_bpp=16;
    resident_model_refuse_offscreen=!strcmp(only,"generated-refused");
  }
  if(!strcmp(only,"reset-replaced")) {
    extern int modeseam_inventory;modeseam_inventory=1;
    void (*saved_hook)(const struct ciuki_message *,BOOL)=desk_reply_hook;
    desk_reply_hook=seam_display_hook;
    uint8_t dm[156];DWORD mode[3];
    q3_devmode(dm,148,0x40000|0x80000|0x100000,640,480,16);
    CHECK(!ChangeDisplaySettingsA(dm,4));
    HWND carrier=0;
    for(UINT i=0;i<u32_window_end;i++)if(u32_windows[i].lease.active && u32_windows[i].lease_wanted)
      carrier=u32_windows[i].handle;
    CHECK(carrier);
    HWND shim=gm_window(WS_VISIBLE|WS_POPUP,0,0,800,600,0,0x203040);
    struct dd_lease before,after;
    CHECK(!w32_user_display_lease((uintptr_t)shim,800,600,16,&before) && before.active);
    CHECK(!u32_window(carrier)->lease.active);SetForegroundWindow(shim);
    UINT sent=outgoing_count;
    for(UINT k=0;k<2;k++) {
      q3_devmode(dm,148,0x40000|0x80000|0x100000,k ? 1024 : 640,k ? 768 : 480,16);
      lease_eio=1;CHECK(ChangeDisplaySettingsA(dm,4|0x40000000u)==-1);lease_eio=0;
      w32_user_display_poll((uintptr_t)shim,&after);
      printf("TRACE fx-hlmenu6 r3 reset-replaced step=%u live=%u wanted=%u carrier=%u\n",
          k,after.active,u32_window(shim)->lease_wanted,!!IsWindow(carrier));fflush(stdout);
      CHECK(after.active && after.token==before.token && after.generation==before.generation &&
          after.width==800 && after.height==600 && after.bpp==16);
      CHECK(u32_window(shim)->lease_wanted && IsWindow(carrier));
      CHECK(w32_user_display_mode(mode) && mode[0]==640 && mode[1]==480 && mode[2]==16);
      CHECK(GetForegroundWindow()==shim);
    }
    UINT releases=0;
    for(UINT i=sent;i<outgoing_count;i++)if(outgoing[i].data[1]==DESK_V3_LEASE && !desk_get32(outgoing[i].data+16))releases++;
    CHECK(!releases);
    /* A subsequent successful replacement and explicit restore still work. */
    CHECK(!ChangeDisplaySettingsA(dm,4|0x40000000u));
    CHECK(w32_user_display_mode(mode) && mode[0]==1024 && mode[1]==768);
    CHECK(!ChangeDisplaySettingsA(0,0));DestroyWindow(shim);desk_reply_hook=saved_hook;
    puts("PASS fx-hlmenu6 r3 refused CDS preserves replaced renderer, zero releases");return;
  }
  HWND lease=gm_window(WS_POPUP|WS_VISIBLE,0,0,640,480,0,0x203040);
  struct dd_lease l;CHECK(!w32_user_display_lease((uintptr_t)lease,640,480,16,&l));
  gm_scanout_pitch=l.pitch;gm_scanout_bpp=16;gm_scanout_w=640;gm_scanout_h=480;gm_settle();
  if(!strncmp(only,"generated",9)) {
    ShowWindow(lease,0);
    /* Deadline events are exact, independent of the wire scheduler's own
     * one-tick waits. Every USER/GDI/window/message path stays production. */
    DWORD (*saved_ticks)(void)=u32_backend.ticks;
    hm6_sequence_clock=u32_ticks();u32_backend.ticks=hm6_sequence_ticks;
    UINT order[HM6_ACTIONS];hm6_permute(order,0,0);
    u32_backend.ticks=saved_ticks;
    CHECK(hm6_r3_sequences==7560 && hm6_r3_checks==68040 && !hm6_r3_half);
    printf("PASS fx-hlmenu6 r3 generated sequences=%u checks=%u half=%u progress=%u (199/200/201ms, same/cross thread, hide root/child/sibling)\n",
        hm6_r3_sequences,hm6_r3_checks,hm6_r3_half,hm6_r3_progress);
    DestroyWindow(lease);discard();return;
  }
  HWND child=gm_window(WS_CHILD|WS_VISIBLE,10,10,30,30,lease,0x004000);
  HWND sibling=gm_window(WS_CHILD|WS_VISIBLE,80,40,30,30,lease,0x000040);gm_settle();
  InvalidateRect(child,0,1);InvalidateRect(sibling,0,1);
  if(!strcmp(only,"hidden-deadline")) {
    u32_flush_now();CHECK(u32_window(child)->paint_wait_at);
    ShowWindow(lease,0);
    CHECK(!u32_window(child)->paint_wait_at && !u32_window(sibling)->paint_wait_at);
    ui_kernel_pause(250);ShowWindow(lease,5);
    SendMessageA(lease,WM_PAINT,0,0);u32_flush_now();
    CHECK(!u32_paint_tree_ready(u32_window(lease),ui_kernel_ticks()));
    CHECK(u32_paint_hold_due()>0 && u32_paint_hold_due()<=200);
    /* Direct style changes and desktop placements share the same lifetime. */
    DWORD style=u32_window(lease)->style;
    SetWindowLongA(lease,GWL_STYLE,(LONG)(style&~WS_VISIBLE));
    CHECK(!u32_window(child)->paint_wait_at && !u32_window(sibling)->paint_wait_at);
    SetWindowLongA(lease,GWL_STYLE,(LONG)style);u32_flush_now();
    CHECK(!u32_paint_tree_ready(u32_window(lease),u32_ticks()));
    SetWindowLongA(lease,GWL_STYLE,(LONG)(style|WS_MINIMIZE));
    CHECK(!u32_window(child)->paint_wait_at && !u32_window(sibling)->paint_wait_at);
    SetWindowLongA(lease,GWL_STYLE,(LONG)style);
    puts("PASS fx-hlmenu6 r3 hidden page clears old deadlines, shown page gets fresh bound");
  } else {
    PAINTSTRUCT ps;HDC dc=BeginPaint(child,&ps);CHECK(dc);u32_flush_now();
    for(UINT i=0;i<5;i++) {
      ui_kernel_pause(100);gm_fill(dc,(RECT){0,0,30,30},0xffcc00);u32_flush_now();
      BOOL half=hm6_pixel(15,15)==hl_pack(16,0xffcc00);
      printf("TRACE fx-hlmenu6 r3 child-progress step=%u half=%u ready=%u\n",i,half,
          u32_paint_tree_ready(u32_window(lease),ui_kernel_ticks()));fflush(stdout);
      CHECK(!half && !u32_paint_tree_ready(u32_window(lease),ui_kernel_ticks()));
    }
    CHECK(EndPaint(child,&ps));SendMessageA(sibling,WM_PAINT,0,0);u32_flush_now();
    CHECK(hm6_pixel(15,15)==hl_pack(16,0xffcc00));
    puts("PASS fx-hlmenu6 r3 child progress with queued sibling: zero half-drawn publications");
  }
  DestroyWindow(lease);discard();
}
