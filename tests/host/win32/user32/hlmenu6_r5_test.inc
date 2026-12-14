/* Desktop redraw reads shared window pixels even without DESK_DAMAGE.
 * Observe that consumer independently of USER's publication decision.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
static struct hm6_oracle *hm6_r5_model;
static DWORD hm6_r5_before[3];
static UINT hm6_r5_half,hm6_r5_checks,hm6_r5_sequences,hm6_r5_restores,hm6_r5_black;
static UINT hm6_r5_step,hm6_r5_event;
static BOOL hm6_r5_primary_schedules;
static UINT hm6_r5_restore_at;
static BOOL hm6_r5_refuse_surface(UINT width,UINT height,struct u32_surface *out) {
  (void)width;(void)height;(void)out;return 0;
}
static void hm6_r5_blit(HDC,BOOL);
static DWORD hm6_r5_shared(HWND h) {
  const struct u32_surface *s=&u32_window(h)->surface;
  return w32_u32((uint8_t *)s->pixels+5*s->pitch+5*4)&0xffffff;
}
static void hm6_r5_observe(void) {
  struct hm6_oracle *m=hm6_r5_model;
  if(!m)return;
  (void)hm6_oracle_ready(m,-1);
  for(UINT i=0;i<3;i++) {
    DWORD pixel=hm6_r5_shared(m->h[i]);
    BOOL held=IsWindowVisible(m->h[i]) && !hm6_r4_expected(m,i);
    hm6_r5_black+=held && hm6_r5_before[i] && !pixel;
    CHECK(!hm6_r5_black);
    hm6_r5_checks++;
    if(held && pixel!=hm6_r5_before[i]) {
      hm6_r5_half++;
      printf("TRACE fx-hlmenu6 r5 desktop unsafe schedule=%u window=%u before=%x after=%x\n",
          hm6_r5_sequences,i,hm6_r5_before[i],pixel);fflush(stdout);
      printf("TRACE fx-hlmenu6 r5 step=%u event=%u age=%u,%u,%u open=%u,%u,%u\n",
          hm6_r5_step,hm6_r5_event,m->age[0],m->age[1],m->age[2],m->open[0],m->open[1],m->open[2]);fflush(stdout);
      for(UINT j=0;j<3;j++) {
        struct u32_window *w=u32_window(m->h[j]);
        printf("TRACE fx-hlmenu6 r5 state window=%u selected=%u paused=%u pending=%u ready=%u wait=%u progress=%u pause=%u now=%u buffered=%u\n",
            j,m->selected[j],m->paused[j],u32_needs_paint(w),u32_paint_tree_ready(w,u32_ticks()),
            w->paint_wait_at,w->paint_wait_progress_at,w->paint_wait_paused_at,u32_ticks(),w->paint_buffered);fflush(stdout);
      }
    }
    CHECK(!hm6_r5_half);
    hm6_r5_before[i]=pixel;
  }
}
static struct u32_gdi hm6_r5_graphics;
static const struct u32_gdi *hm6_r5_original;
static BOOL hm6_r5_copy(const struct u32_surface *from,const struct u32_surface *to,const RECT *r) {
  BOOL ok=hm6_r5_original->copy(from,to,r);hm6_r5_observe();return ok;
}
static BOOL hm6_r5_move(const struct u32_surface *from,const struct u32_surface *to) {
  BOOL ok=hm6_r5_original->move(from,to);hm6_r5_observe();return ok;
}
static void hm6_r5_restore(void) {
  /* A different GUI thread restores the process mode while paints are open. */
  ui_kernel_switch(1);CHECK(u32_thread());peer=0;ui_kernel_schedule(schedule_peer);
  CHECK(!ChangeDisplaySettingsA(0,0));hm6_r5_restores++;
  ui_kernel_switch(0);ui_kernel_schedule(0);
}
static void hm6_r5_mode(void) {
  uint8_t dm[156];q3_devmode(dm,148,0x40000|0x80000|0x100000,640,480,16);
  CHECK(!ChangeDisplaySettingsA(dm,4));
  gm_scanout_pitch=640*2;gm_scanout_bpp=16;gm_scanout_w=640;gm_scanout_h=480;
}
static void hm6_r5_schedule(const UINT *order,UINT hide,UINT delay,UINT restore_at,BOOL other_thread) {
  hm6_r5_mode();
  struct hm6_oracle m={0};
  m.h[0]=gm_window(WS_POPUP|WS_VISIBLE,hm6_r5_primary_schedules ? 700 : 0,0,64,48,0,0x203040);
  m.h[1]=gm_window(WS_POPUP|WS_VISIBLE,hm6_r5_primary_schedules ? 0 : 80,0,
      hm6_r5_primary_schedules ? 640 : 16,hm6_r5_primary_schedules ? 480 : 16,0,0x004000);
  m.h[2]=gm_window(WS_POPUP|WS_VISIBLE,hm6_r5_primary_schedules ? 800 : 160,0,32,32,0,0x000040);
  gm_settle();
  if(hm6_r5_primary_schedules) {
    CHECK(u32_display_primary(u32_window(m.h[1])));
    CHECK(u32_display_target(u32_window(m.h[1]))->format==U32_SURFACE_RGB565);
  }
  DWORD saved_tid=u32_window(m.h[2])->tid;
  if(other_thread) {
    ui_kernel_switch(1);CHECK(u32_thread());DWORD tid=u32_tid();ui_kernel_switch(0);
    u32_window(m.h[2])->tid=tid;peer=1;ui_kernel_schedule(schedule_peer);
  }
  InvalidateRect(m.h[1],0,1);InvalidateRect(m.h[2],0,1);
  for(UINT i=0;i<3;i++)hm6_r5_before[i]=hm6_r5_shared(m.h[i]);
  hm6_r5_model=&m;resident_model_observe=hm6_r5_observe;gm_frame_hook=hm6_r5_observe;
  hm6_r5_observe();
  PAINTSTRUCT ps={0};HDC dc=0;
  for(UINT step=0;step<HM6_ACTIONS;step++) {
    hm6_r5_step=step;hm6_r5_event=order[step];
    hm6_sequence_clock+=(step&1) ? 73 : 137;ui_kernel_pause((step&1) ? 73 : 137);
    u32_flush_now();hm6_r5_observe();
    int progress=-1;
    switch(order[step]) {
    case HM6_BEGIN:m.open[1]=1;dc=BeginPaint(m.h[1],&ps);CHECK(dc);break;
    case HM6_PROGRESS: {
      const struct u32_surface *s=u32_display_target(u32_window(m.h[1]));CHECK(s);
      DWORD before=w32_u16((uint8_t *)s->pixels+5*s->pitch+5*(s->format==U32_SURFACE_XRGB8888 ? 4 : 2));
      gm_fill(dc,(RECT){0,0,16,16},0xffcc00);
      if(hm6_r5_primary_schedules)hm6_r5_blit(dc,hm6_r5_sequences&1);
      s=u32_display_target(u32_window(m.h[1]));CHECK(s);
      if(w32_u16((uint8_t *)s->pixels+5*s->pitch+5*(s->format==U32_SURFACE_XRGB8888 ? 4 : 2))!=before)progress=1;
      break;
    }
    case HM6_END:m.open[1]=0;CHECK(EndPaint(m.h[1],&ps));dc=0;break;
    case HM6_SIBLING:SendMessageA(m.h[2],WM_PAINT,0,0);break;
    case HM6_HIDE:
      ShowWindow(m.h[hide],0);
      for(UINT i=0;i<3;i++)if(!IsWindowVisible(m.h[i]))m.selected[i]=0;
      break;
    case HM6_SHOW:ShowWindow(m.h[hide],5);break;
    case HM6_WAIT:hm6_sequence_clock+=delay;ui_kernel_pause(delay);break;
    }
    (void)hm6_oracle_ready(&m,progress);u32_flush_now();hm6_r5_observe();
    if(step==restore_at) {
      /* Service another thread's synchronous sends only; do not dispatch
       * the queued paints that this schedule deliberately leaves pending. */
      ui_kernel_schedule(0);hm6_r5_restore();
      if(other_thread){peer=1;ui_kernel_schedule(schedule_peer);}
      u32_flush_now();hm6_r5_observe();
    }
    for(UINT i=0;i<3;i++)if(!IsWindowVisible(m.h[i]))
      CHECK(!u32_window(m.h[i])->paint_wait_at && !u32_window(m.h[i])->paint_wait_progress_at);
  }
  CHECK(!dc);
  hm6_sequence_clock+=201;ui_kernel_pause(201);u32_flush_now();hm6_r5_observe();
  hm6_r5_model=0;resident_model_observe=0;gm_frame_hook=0;
  u32_window(m.h[2])->tid=saved_tid;ui_kernel_schedule(0);
  DestroyWindow(m.h[2]);DestroyWindow(m.h[1]);DestroyWindow(m.h[0]);discard();outgoing_count=0;
  hm6_r5_sequences++;
}
static void hm6_r5_permute(UINT *order,UINT used,UINT depth) {
  if(depth==HM6_ACTIONS) {
    for(UINT hide=0;hide<3;hide++)for(UINT delay=199;delay<=201;delay++)
      for(UINT thread=0;thread<2;thread++)
        /* Restore before/during/after an open paint, without multiplying
         * by equivalent waits outside the selected event boundaries. */
        hm6_r5_schedule(order,hide,delay,hm6_r5_restore_at,thread);
    return;
  }
  for(UINT event=0;event<HM6_ACTIONS;event++) {
    if(used&(1u<<event))continue;
    if((event==HM6_PROGRESS && !(used&(1u<<HM6_BEGIN))) ||
       (event==HM6_END && !(used&(1u<<HM6_PROGRESS))) ||
       (event==HM6_SHOW && !(used&(1u<<HM6_HIDE))))continue;
    order[depth]=event;hm6_r5_permute(order,used|(1u<<event),depth+1);
  }
}
static void hm6_r5_blit(HDC dc,BOOL same) {
  BOOL(W32API *blt)(DWORD,int,int,int,int,DWORD,int,int,DWORD)=host_gdi_proc("BitBlt");
  CHECK(blt);
  if(same) {CHECK(blt(U32_PTR(dc),0,10,40,30,U32_PTR(dc),0,0,0xcc0020));return;}
  DWORD(W32API *create)(DWORD,const void *,UINT,void **,HANDLE,DWORD)=host_gdi_proc("CreateDIBSection");
  DWORD(W32API *compatible)(DWORD)=host_gdi_proc("CreateCompatibleDC");
  DWORD(W32API *select)(DWORD,DWORD)=host_gdi_proc("SelectObject");
  BOOL(W32API *delete_dc)(DWORD)=host_gdi_proc("DeleteDC");
  struct {DWORD size;LONG width,height;uint16_t planes,bpp;DWORD compression,bytes;
      LONG xppm,yppm;DWORD used,important,masks[3];} info={40,16,-16,1,16,3,0,0,0,0,0,{0xf800,0x7e0,0x1f}};
  uint16_t *bits=0;
  DWORD memory=compatible(0),bitmap=create(memory,&info,0,(void **)&bits,0,0);CHECK(bitmap && memory && bits);
  for(UINT i=0;i<16*16;i++)bits[i]=0x7e0;
  DWORD previous=select(memory,bitmap);CHECK(previous);
  CHECK(blt(U32_PTR(dc),2,2,16,16,memory,0,0,0xcc0020));
  CHECK(select(memory,previous));CHECK(delete_dc(memory) && gm_delete(bitmap));
}
static void hm6_round5(const char *only) {
  BOOL generated=!strncmp(only,"generated-",10),blit=strstr(only,"copy")!=0 || strstr(only,"readback")!=0;
  BOOL native=blit || strstr(only,"native") || strstr(only,"primary");
  resident_model_enabled=native;resident_model_reset();resident_model_bpp=16;
  resident_model_refuse_offscreen=blit || strstr(only,"primary");
  extern int modeseam_inventory;modeseam_inventory=1;
  void (*saved_hook)(const struct ciuki_message *,BOOL)=desk_reply_hook;desk_reply_hook=seam_display_hook;
  hm6_r5_original=u32_gdi;hm6_r5_graphics=*u32_gdi;
  hm6_r5_graphics.copy=hm6_r5_copy;hm6_r5_graphics.move=hm6_r5_move;u32_gdi=&hm6_r5_graphics;
  if(generated) {
    hm6_r5_primary_schedules=strstr(only,"primary")!=0;
    hm6_r5_restore_at=(UINT)(only[strlen(only)-1]-'0')*3;
    CHECK(hm6_r5_restore_at<=6);
    DWORD (*saved_ticks)(void)=u32_backend.ticks;
    hm6_sequence_clock=u32_ticks();u32_backend.ticks=hm6_sequence_ticks;
    UINT order[HM6_ACTIONS];hm6_r5_permute(order,0,0);u32_backend.ticks=saved_ticks;
    CHECK(hm6_r5_sequences==7560 && hm6_r5_restores==7560 && !hm6_r5_half);
    printf("PASS fx-hlmenu6 r5 %s schedules=%u restores=%u desktop_pixel_checks=%u half=%u black=%u\n",
        only,hm6_r5_sequences,hm6_r5_restores,hm6_r5_checks,hm6_r5_half,hm6_r5_black);
  } else {
    hm6_r5_mode();
    WNDCLASSA wc={0};wc.lpfnWndProc=hm6_r4_erase_proc;wc.lpszClassName="hlmenu6 r5 erase";CHECK(RegisterClassA(&wc));
    HWND h=CreateWindowExA(0,wc.lpszClassName,"",WS_POPUP|WS_VISIBLE,0,0,640,480,0,0,0,0);CHECK(h);
    SetWindowLongA(h,GWL_USERDATA,0x203040);gm_settle();
    if(strstr(only,"alloc")) {
      HWND probe=CreateWindowExA(0,"gamemenus page","",WS_POPUP,40,40,32,32,0,0,0,0);CHECK(probe);
      BOOL (*saved_surface)(UINT,UINT,struct u32_surface *)=u32_backend.surface;
      u32_backend.surface=hm6_r5_refuse_surface;SetLastError(0);
      CHECK(!GetDC(probe) && GetLastError()==8);
      u32_backend.surface=saved_surface;
      HDC retry=GetDC(probe);CHECK(retry && ReleaseDC(probe,retry));
      CHECK(DestroyWindow(probe));CHECK(!ChangeDisplaySettingsA(0,0));
    } else if(strstr(only,"idle")) {
      struct dd_lease l;CHECK(!w32_user_display_lease(U32_PTR(h),640,480,16,&l));gm_settle();
      w32_user_display_presented(l.token,l.generation);gm_settle();
      memset(gm_scanout,0x77,(size_t)l.pitch*480);
      CHECK(u32_display_primary(u32_window(h)));
      /* An empty BeginPaint draws nothing. Retiring its staging must not
       * repaint the old GDI background over a newer application frame. */
      PAINTSTRUCT ps;HDC dc=BeginPaint(h,&ps);CHECK(dc);
      CHECK(u32_display_primary_release(u32_window(h)) && EndPaint(h,&ps));
      u32_flush_now();gm_settle();CHECK(gm_scan(320,240)==0x7777);
      CHECK(!ChangeDisplaySettingsA(0,0));
    } else if(strstr(only,"legacy")) {
      InvalidateRect(h,0,1);PAINTSTRUCT ps;HDC dc=BeginPaint(h,&ps);CHECK(dc);
      gm_fill(dc,(RECT){0,0,40,40},0x00ff00);
      u32_flush_hold++;CHECK(EndPaint(h,&ps));CHECK(!ChangeDisplaySettingsA(0,0));
      /* An exact v1-sized table has no copy tail for USER to inspect. */
      _Alignas(struct u32_gdi) unsigned char storage[__builtin_offsetof(struct u32_gdi,window_pixel_format)];
      memset(storage,0,sizeof(storage));DWORD version=1;memcpy(storage,&version,sizeof(version));
      u32_set_gdi((const struct u32_gdi *)storage);u32_flush_hold--;u32_flush_now();
      CHECK(hm6_r5_shared(h)==0x00ff00);u32_gdi=&hm6_r5_graphics;
    } else if(strstr(only,"hidden")) {
      DWORD old=hm6_r5_shared(h);
      InvalidateRect(h,0,1);PAINTSTRUCT ps;HDC dc=BeginPaint(h,&ps);CHECK(dc);
      gm_fill(dc,(RECT){0,0,40,40},0xffcc00);
      ShowWindow(h,0);CHECK(hm6_r5_shared(h)==old);
      ui_kernel_pause(201);ShowWindow(h,5);u32_flush_now();CHECK(hm6_r5_shared(h)==old);
      CHECK(EndPaint(h,&ps));u32_flush_now();CHECK(hm6_r5_shared(h)==old);
      SetWindowLongA(h,GWL_USERDATA,0x00ff00);CHECK(UpdateWindow(h));u32_flush_now();
      CHECK(hm6_r5_shared(h)==0x00ff00);CHECK(!ChangeDisplaySettingsA(0,0));
    } else if(strstr(only,"destroy")) {
      InvalidateRect(h,0,1);PAINTSTRUCT ps;HDC dc=BeginPaint(h,&ps),held=GetDC(h);CHECK(dc && held);
      gm_fill(dc,(RECT){0,0,40,40},0x00ff00);
      CHECK(DestroyWindow(h) && !IsWindow(h));h=0;
      DWORD brush=gm_brush(0xff00);RECT patch={0,0,8,8};CHECK(brush);
      CHECK(!u32_gdi->fill(dc,&patch,(HBRUSH)(uintptr_t)brush));
      CHECK(!u32_gdi->fill(held,&patch,(HBRUSH)(uintptr_t)brush));CHECK(gm_delete(brush));
      CHECK(!ChangeDisplaySettingsA(0,0));
    } else if(strstr(only,"resize")) {
      DWORD old=hm6_r5_shared(h);
      InvalidateRect(h,0,1);PAINTSTRUCT ps;HDC dc=BeginPaint(h,&ps),held=GetDC(h);CHECK(dc && held);
      gm_fill(dc,(RECT){0,0,40,40},0xffcc00);
      CHECK(SetWindowPos(h,0,0,0,500,400,0x4));
      struct u32_window *w=u32_window(h);
      UINT configured[]={500,400,1,w->serial+1,0,0,0,0};
      event(w,DESK_CONFIGURE,configured,8);u32_pump();u32_flush_now();
      CHECK(hm6_r5_shared(h)==old);
      const struct u32_surface *image=u32_display_target(u32_window(h));
      CHECK(image && image->width==500 && image->height==400 && image->format==U32_SURFACE_XRGB8888);
      gm_fill(held,(RECT){440,340,460,360},0x00ff00);
      CHECK((w32_u32((uint8_t *)image->pixels+350*image->pitch+450*4)&0xffffff)==0x00ff00);
      CHECK(ReleaseDC(h,held) && EndPaint(h,&ps));
      SetWindowLongA(h,GWL_USERDATA,0x00ff00);CHECK(UpdateWindow(h));u32_flush_now();
      CHECK(hm6_r5_shared(h)==0x00ff00);CHECK(!ChangeDisplaySettingsA(0,0));
    } else if(strstr(only,"scroll")) {
      DWORD old=hm6_r5_shared(h);
      InvalidateRect(h,0,1);PAINTSTRUCT ps;HDC dc=BeginPaint(h,&ps);CHECK(dc);
      gm_fill(dc,(RECT){0,0,40,10},0x00ff00);
      RECT area={0,0,40,40};
      CHECK(ScrollWindowEx(h,0,10,&area,0,0,0,0));u32_flush_now();
      CHECK(hm6_r5_shared(h)==old);
      const struct u32_surface *image=u32_display_target(u32_window(h));
      CHECK(image && image->format==U32_SURFACE_XRGB8888);
      CHECK((w32_u32((uint8_t *)image->pixels+15*image->pitch+5*4)&0xffffff)==0x00ff00);
      CHECK(EndPaint(h,&ps));u32_flush_now();
      CHECK((w32_u32((uint8_t *)u32_window(h)->surface.pixels+15*u32_window(h)->surface.pitch+5*4)&0xffffff)==0x00ff00);
      CHECK(!ChangeDisplaySettingsA(0,0));
    } else if(blit) {
      /* DirectDraw advances the shared front after the last GDI snapshot.
       * Reattach the buffered primary with an entirely stale staging DIB. */
      CHECK(u32_display_primary_release(u32_window(h)));
      struct ciuki_present2d q={.operation=CIUKI_PRESENT2D_CREATE,.width=640,.height=480};
      CHECK(!resident_model_call(&q));q.operation=CIUKI_PRESENT2D_FILL;q.colour=0x1f;CHECK(!resident_model_call(&q));
      q.operation=CIUKI_PRESENT2D_SHOW;CHECK(!resident_model_call(&q));
      struct dd_lease l;CHECK(!w32_user_display_lease(U32_PTR(h),640,480,16,&l));
      w32_user_display_presented(l.token,l.generation);u32_flush_now();
      CHECK(u32_display_primary(u32_window(h)) &&
          u32_display_target(u32_window(h))->format==U32_SURFACE_RGB565);
      HDC dc=GetDC(h);CHECK(dc);
      if(strstr(only,"copy"))gm_fill(dc,(RECT){0,0,40,10},0x00ff00);
      hm6_r5_blit(dc,strstr(only,"copy")!=0);u32_flush_now();
      DWORD expected=resident_model_pixel(5,strstr(only,"copy") ? 15 : 5);
      printf("TRACE fx-hlmenu6 r5 %s copied_pixel=%x reads=%u\n",only,expected,resident_model_reads);fflush(stdout);
      CHECK(expected==0x7e0);CHECK(ReleaseDC(h,dc));
      CHECK(!ChangeDisplaySettingsA(0,0));
    } else {
      DWORD old=hm6_r5_shared(h);CHECK(old);
      InvalidateRect(h,0,1);PAINTSTRUCT ps;HDC dc=BeginPaint(h,&ps);CHECK(dc);
      gm_fill(dc,(RECT){0,0,40,40},0xffcc00);u32_flush_now();
      if(strstr(only,"compose"))resident_model_compose(1);
      else hm6_r5_restore();
      for(UINT step=0;step<5;step++) {
        ui_kernel_pause(100);gm_fill(dc,(RECT){0,0,40,40},0xffcc00+step*0x100);u32_flush_now();
        DWORD seen=hm6_r5_shared(h);hm6_r5_half+=seen!=old;
        printf("TRACE fx-hlmenu6 r5 %s step=%u shared=%x complete=%x half=%u\n",only,step,seen,old,hm6_r5_half);fflush(stdout);
        CHECK(!hm6_r5_half);
      }
      if(strstr(only,"stopped")) {ui_kernel_pause(201);u32_flush_now();CHECK(hm6_r5_shared(h)!=old);}
      CHECK(EndPaint(h,&ps));u32_flush_now();
      if(strstr(only,"compose")) {
        /* Surface recovery queued a fresh paint during the open paint.
         * EndPaint does not validate that newer invalidation. */
        CHECK(hm6_r5_shared(h)==old);
        SetWindowLongA(h,GWL_USERDATA,0x00ff00);CHECK(UpdateWindow(h));u32_flush_now();
        CHECK(hm6_r5_shared(h)==0x00ff00);
        resident_model_compose(0);CHECK(!ChangeDisplaySettingsA(0,0));
      } else CHECK(hm6_r5_shared(h)!=old);
    }
    if(h)DestroyWindow(h);discard();
    printf("PASS fx-hlmenu6 r5 %s complete desktop snapshot and successful coherent blits\n",only);
  }
  u32_gdi=hm6_r5_original;desk_reply_hook=saved_hook;resident_model_enabled=0;resident_model_reset();
}
