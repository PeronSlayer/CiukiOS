/* Review regressions: publication deadlines and retained image/DC state.
 * These check transport/state invariants, not rendered screenshot oracles. */
static HDC hm7_r2_held;
static UINT hm7_r2_display_checks;
static UINT hm7_r2_restore_head;
static LRESULT W32API hm7_r2_proc(HWND h,UINT m,WPARAM wp,LPARAM lp) {
  if(m==0x7e && hm7_r2_held) {
    DWORD(W32API *bitmap)(DWORD,int,int)=host_gdi_proc("CreateCompatibleBitmap");
    int(W32API *object)(DWORD,int,void *)=host_gdi_proc("GetObjectA");
    struct {LONG type,width,height,pitch;uint16_t planes,bpp;void *bits;} b;
    DWORD handle=bitmap(U32_PTR(hm7_r2_held),8,8);CHECK(handle);
    CHECK(object(handle,sizeof(b),&b)==sizeof(b));
    printf("TRACE fx-hlmenu7 r2 displaychange requested=%u held=%u compatible=%u\n",
        (UINT)wp,hm7_dc_bpp(U32_PTR(hm7_r2_held)),b.bpp);fflush(stdout);
    CHECK(b.bpp==(UINT)wp && hm7_dc_bpp(U32_PTR(hm7_r2_held))==(UINT)wp);
    CHECK(gm_delete(handle));hm7_r2_display_checks++;
  }
  return gm_proc(h,m,wp,lp);
}
static void hm7_r2_mode_hook(const struct ciuki_message *m,BOOL after) {
  seam_display_hook(m,after);
  if(m->data[1]!=DESK_V3_LEASE) return;
  DWORD op=desk_get32(m->data+16);
  if(op==DESK_V3_LEASE_BORROW) return;
  if(after) {
    if(op==DESK_V3_LEASE_RESTORE) {
      /* The carrier was already revoked while hardware restoration was
       * pending. Production client.c v3_revoke does not emit a second
       * revoke on success after a retry; the generic fixture invents one.
       * Keep its definitive RESULT, without that duplicate notification. */
      UINT end=in_tail;in_tail=hm7_r2_restore_head;
      for(UINT i=hm7_r2_restore_head;i<end;i++) {
        struct ciuki_message event=incoming[i%256];
        if(event.data[1]!=DESK_V3_LEASE_EVENT) incoming[in_tail++%256]=event;
      }
    }
    return;
  }
  if(op==DESK_V3_LEASE_RESTORE) hm7_r2_restore_head=in_tail;
  display_override[0]=op && op!=DESK_V3_LEASE_RESTORE ? 640 : 1024;
  display_override[1]=op && op!=DESK_V3_LEASE_RESTORE ? 480 : 768;
  display_override[2]=op && op!=DESK_V3_LEASE_RESTORE ? 16 : 32;
}
static DWORD hm7_r2_shared(HWND h,UINT x,UINT y) {
  struct u32_surface *s=&u32_window(h)->surface;
  return w32_u32((uint8_t *)s->pixels+y*s->pitch+x*4u)&0xffffffu;
}
static void hm7_r2_resize_hook(const struct ciuki_message *m,BOOL after) {
  if(after || m->data[1]!=DESK_V3_PLACE) return;
  for(UINT i=0;i<u32_window_end;i++) if(u32_windows[i].wire==desk_get32(m->data+8)) {
    struct u32_window *w=&u32_windows[i];
    UINT configured[]={80,60,1,w->serial+1,0,0,0,0};
    event(w,DESK_CONFIGURE,configured,8);break;
  }
}
static void hm7_round2(const char *which) {
  BOOL retained=!strcmp(which,"lease-progress");
  BOOL first=!strcmp(which,"deadline") || retained,mode=!strcmp(which,"restore");
  display_override[0]=mode ? 1024 : 640;display_override[1]=mode ? 768 : 480;
  display_override[2]=first || mode ? 32 : 16;
  WNDCLASSA wc={.lpfnWndProc=hm7_r2_proc,.lpszClassName="hlmenu7 review"};CHECK(RegisterClassA(&wc));
  DWORD (*saved_ticks)(void)=u32_backend.ticks;
  if(first) {hm7_clock_base=u32_ticks()+1;hm7_budget_ns=0;u32_backend.ticks=hm7_ticks;}
  HWND h=CreateWindowExA(0,wc.lpszClassName,"",WS_POPUP,0,0,64,48,0,0,0,0);CHECK(h);
  SetWindowLongA(h,GWL_USERDATA,0x0000ff);
  UINT before=sent_count(DESK_DAMAGE);
  if(retained) {
    struct dd_lease l;CHECK(!w32_user_display_lease(U32_PTR(h),640,480,16,&l));
    CHECK(u32_window(h)->paint_buffered);
  }
  ShowWindow(h,5);
  if(first) {
    static const UINT elapsed[]={1,50,100,150,199,200};
    for(UINT i=0;i<sizeof(elapsed)/sizeof(*elapsed);i++) {
      hm7_budget_ns=(uint64_t)elapsed[i]*1000000u;
      PAINTSTRUCT ps;HDC dc=BeginPaint(h,&ps);CHECK(dc);
      gm_fill(dc,(RECT){0,0,16,16},i%2 ? 0x00ff00 : 0xff0000);
      /* Fresh progress and more queued work at every iteration. */
      CHECK(InvalidateRect(h,0,0));CHECK(EndPaint(h,&ps));u32_flush_now();
      printf("TRACE fx-hlmenu7 r2 first elapsed=%u damage=%u due=%u pending=%u\n",
          elapsed[i],sent_count(DESK_DAMAGE)-before,u32_paint_hold_due(),u32_needs_paint(u32_window(h)));fflush(stdout);
      if(retained && elapsed[i]<200) {
        CHECK(u32_window(h)->paint_first_show && u32_window(h)->paint_hold_at);
        CHECK(!u32_paint_tree_ready(u32_window(h),u32_ticks()));
        if(elapsed[i]==199) CHECK(u32_paint_hold_due()==1);
      } else if(elapsed[i]<200) {
        CHECK(sent_count(DESK_DAMAGE)==before);
      }
    }
    if(retained) {
      CHECK(!u32_window(h)->paint_first_show && u32_needs_paint(u32_window(h)));
      CHECK(hm7_r2_shared(h,5,5)==0x00ff00);
      CHECK(ValidateRect(h,0));
      CHECK(!u32_window(h)->paint_first_busy);
      CHECK(u32_paint_tree_ready(u32_window(h),u32_ticks()));
      w32_user_display_release(U32_PTR(h));
    } else {
      CHECK(sent_count(DESK_DAMAGE)>before && !u32_window(h)->paint_first_show);
      CHECK(!u32_window(h)->paint_buffered && u32_needs_paint(u32_window(h)));
    /* A first show that validates without drawing must not leave a zero
     * deadline spinning GetMessage once its absolute bound has passed. */
    HWND empty=CreateWindowExA(0,wc.lpszClassName,"",WS_POPUP,80,0,16,16,0,0,0,0);CHECK(empty);
    ShowWindow(empty,5);CHECK(ValidateRect(empty,0));u32_flush_now();
    hm7_budget_ns+=250000000u;u32_flush_now();CHECK(u32_paint_hold_due()!=0);
    CHECK(DestroyWindow(empty));
    }
    u32_backend.ticks=saved_ticks;
  } else {
    gm_settle();CHECK(!u32_window(h)->paint_first_show);
    if(mode) {
      extern int modeseam_inventory;
      modeseam_inventory=1;
      void (*saved_hook)(const struct ciuki_message *,BOOL)=desk_reply_hook;desk_reply_hook=hm7_r2_mode_hook;
      uint8_t dm[156];q3_devmode(dm,148,0x40000|0x80000|0x100000,640,480,16);
      CHECK(!ChangeDisplaySettingsA(dm,4));
      hm7_r2_held=GetDC(h);CHECK(hm7_r2_held);
      CHECK(hm7_dc_bpp(U32_PTR(hm7_r2_held))==16);
      /* A transient hardware restore already revoked the carrier. Its
       * later successful retry supplies the final 32-bit physical mode. */
      struct u32_window *carrier=u32_window(GetForegroundWindow());CHECK(carrier && carrier->lease.active);
      lease_event(carrier->wire,carrier->generation,3,640,480,16);u32_pump();
      CHECK(!carrier->lease.active && hm7_dc_bpp(U32_PTR(hm7_r2_held))==16);
      CHECK(!ChangeDisplaySettingsA(0,0));
      CHECK(hm7_r2_display_checks==1 && hm7_dc_bpp(U32_PTR(hm7_r2_held))==32);
      CHECK(ReleaseDC(h,hm7_r2_held));hm7_r2_held=0;desk_reply_hook=saved_hook;
    } else {
      RECT ink={8,8,24,24};
      BOOL resize=!strcmp(which,"resize"),dcscroll=!strcmp(which,"scrolldc");
      PAINTSTRUCT ps={0};HDC dc;
      if(resize) {CHECK(InvalidateRect(h,&ink,0));dc=BeginPaint(h,&ps);}
      else dc=GetDC(h);
      CHECK(dc && hm7_dc_bpp(U32_PTR(dc))==16);gm_fill(dc,ink,0xff0000);
      if(resize) {
        /* Resize pumps/harvests the still-open DC, then preserves its bits. */
        void (*saved_hook)(const struct ciuki_message *,BOOL)=desk_reply_hook;
        desk_reply_hook=hm7_r2_resize_hook;
        CHECK(SetWindowPos(h,0,0,0,80,60,SWP_NOZORDER|SWP_NOACTIVATE));
        desk_reply_hook=saved_hook;
        struct u32_window *w=u32_window(h);
        CHECK(w->surface.width==80 && w->surface.height==60);
        CHECK(EndPaint(h,&ps));gm_settle();
        printf("TRACE fx-hlmenu7 r2 resize shared_interior=%x\n",hm7_r2_shared(h,10,10));fflush(stdout);
        CHECK(hm7_r2_shared(h,10,10)==0xff0000);
      } else {
        CHECK(ReleaseDC(h,dc));u32_flush_now();
        CHECK(hm7_r2_shared(h,10,10)==0xff0000 && hm7_r2_shared(h,10,28)==0x0000ff);
        RECT area={0,0,40,40};
        if(dcscroll) {
          dc=GetDC(h);CHECK(dc);CHECK(ScrollDC(dc,0,8,&area,&area,0,0));CHECK(ReleaseDC(h,dc));
        } else CHECK(ScrollWindowEx(h,0,8,&area,&area,0,0,0));
        /* No exposed-strip repaint: the moved destination alone must publish. */
        u32_flush_now();
        printf("TRACE fx-hlmenu7 r2 %s moved_shared=%x\n",which,hm7_r2_shared(h,10,28));fflush(stdout);
        CHECK(hm7_r2_shared(h,10,28)==0xff0000);
        /* Repeat with an exposed-strip paint; moved rows remain current. */
        if(dcscroll) {
          dc=GetDC(h);CHECK(dc);CHECK(ScrollDC(dc,0,-8,&area,&area,0,0));CHECK(ReleaseDC(h,dc));
          RECT exposed={0,32,40,40};CHECK(InvalidateRect(h,&exposed,0));
        } else CHECK(ScrollWindowEx(h,0,-8,&area,&area,0,0,2));
        gm_settle();
        CHECK(hm7_r2_shared(h,10,10)==0xff0000);
      }
    }
  }
  CHECK(DestroyWindow(h));memset(display_override,0,sizeof(display_override));
  printf("PASS fx-hlmenu7 r2 %s\n",which);
}
