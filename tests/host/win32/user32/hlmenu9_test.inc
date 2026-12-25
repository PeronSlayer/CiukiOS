/* Boot 176 message order, authored colours, production USER/GDI transport.
 * Per-message timings not recorded by the old trace are explicit stress
 * inputs, never purported measurements of a historical lock owner. */
static DWORD hm9_clock,hm9_erase_ms;
static UINT hm9_erases,hm9_draws;
static UINT hm9_presents;
static DWORD hm9_colour=0x203040,hm9_last[11];
static BOOL hm9_startup,hm9_placing,hm9_reentrant,hm9_expired,hm9_nested_delayed;
static HWND hm9_root;
static DWORD hm9_ticks(void) {return hm9_clock;}
static void hm9_log_pause(void) {
  /* Admission is now outside USER. Painting can complete while the record
   * is delayed; it must not depend on the serial call returning. */
  CHECK(RedrawWindow(hm9_root,0,0,0x100|0x80));
  hm9_clock+=300;
}
static DWORD hm9_lock_until;
static void hm9_lock_pause(DWORD ms) {
  hm9_clock+=ms;
  if(hm9_clock>=hm9_lock_until)__atomic_store_n(&u32_lock_owner,0,__ATOMIC_RELEASE);
}
static void hm9_observe(void) {
  DWORD pixels[11];pixels[0]=hm6_pixel(305,125);
  for(UINT i=0;i<10;i++)pixels[i+1]=hm6_pixel(55,153+32*i);
  if(memcmp(pixels,hm9_last,sizeof(pixels))) {
    hm9_presents++;memcpy(hm9_last,pixels,sizeof(pixels));
  }
}
static LRESULT W32API hm9_proc(HWND h,UINT m,WPARAM wp,LPARAM lp) {
  if(m==WM_ERASEBKGND) {
    PAINTSTRUCT ps;HDC dc=BeginPaint(h,&ps);CHECK(dc);
    hm9_clock+=hm9_erase_ms;hm9_erases++;
    RECT all;CHECK(GetClientRect(h,&all));gm_fill(dc,all,hm9_colour);
    CHECK(EndPaint(h,&ps));
    /* A presenter can run after EndPaint, before this synchronous erase
     * returns. It must still account for the occupied GUI thread. */
    u32_flush_now();return 1;
  }
  if(m==WM_DRAWITEM) {
    DRAWITEMSTRUCT *d=(void *)lp;
    gm_fill(d->hDC,d->rcItem,0x00ff00);hm9_draws++;return 1;
  }
  return DefWindowProcA(h,m,wp,lp);
}
static void hm9_place_hook(const struct ciuki_message *m,BOOL after) {
  if(hm9_startup && !after && m->data[1]==DESK_V3_PLACE && hm9_placing &&
     hm9_reentrant && !hm9_expired && !hm9_nested_delayed &&
     (u32_window(hm9_root)->style&WS_VISIBLE)) {
    /* The nested transaction itself can be slow before it installs
     * updates. The original implementation started its clock too early. */
    hm9_clock+=100;hm9_nested_delayed=1;
  }
  if(hm9_startup && !after && m->data[1]==DESK_V3_PLACE && !hm9_placing) {
    hm9_placing=1;
    /* The log measures 1152 ms to the first desktop paint, without a
     * placement/erase split. Exercise the permitted slow placement here. */
    hm9_clock+=1152;
    if(hm9_reentrant) {
      /* Keep the 250 ms outer delay. Test both the original 250 ms
       * visible stall and a turn with 100 ms in nested placement. */
      ShowWindow(hm9_root,0);
      ShowWindow(hm9_root,5);
      hm9_clock+=hm9_expired?250:150;
    }
    u32_flush_now();
    hm9_placing=0;
  }
}
static void test_hlmenu9(const char *which) {
  host_modules=real_gdi=1;u32_gdi=0;u32_gdi_ensure();
  gm_brush=host_gdi_proc("CreateSolidBrush");gm_delete=host_gdi_proc("DeleteObject");
  DWORD (*saved_ticks)(void)=u32_backend.ticks;
  hm9_clock=u32_ticks()+1;u32_backend.ticks=hm9_ticks;
  if(!strcmp(which,"lock")) {
    void (*saved_pause)(DWORD)=u32_backend.pause;u32_backend.pause=hm9_lock_pause;
    /* Boot 176 records Sleep and WORD separately but lacks USER ownership.
     * Exercise a 52 ms contended USER interval, including suppression. */
    for(UINT i=0;i<4;i++) {
      u32_lock_depth=0;__atomic_store_n(&u32_lock_owner,777,__ATOMIC_RELEASE);
      hm9_lock_until=hm9_clock+52;u32_lock();u32_unlock(0);
    }
    CHECK(hm9_lock_records==2 && strstr(hm9_lock_line,"first_owner=777") && strstr(hm9_lock_line,"wall_ms=52"));
    hm9_clock+=1000;__atomic_store_n(&u32_lock_owner,777,__ATOMIC_RELEASE);
    hm9_lock_until=hm9_clock+52;u32_lock();u32_unlock(0);
    CHECK(hm9_lock_records==3 && strstr(hm9_lock_line,"suppressed=2"));
    u32_backend.pause=saved_pause;u32_backend.ticks=saved_ticks;
    puts("PASS fx-hlmenu9 lock identity and bounded suppression");return;
  }
  BOOL startup=!strncmp(which,"startup",7),native=!strncmp(which,"native",6);
  hm9_expired=!strcmp(which,"startup-reentrant-expired");
  hm9_reentrant=hm9_expired || !strcmp(which,"startup-reentrant");
  resident_model_enabled=!startup;resident_model_reset();resident_model_bpp=16;
  resident_model_refuse_offscreen=!native;
  WNDCLASSA wc={.lpfnWndProc=hm9_proc,.lpszClassName="hlmenu9 replay"};CHECK(RegisterClassA(&wc));
  HWND root=CreateWindowExA(0,wc.lpszClassName,"",WS_POPUP,0,0,640,480,0,0,0,0);CHECK(root);
  hm9_root=root;
  /* boot176 824–870: four initially visible owner draws; 804–823 and
   * 854–866: menu buttons created hidden. Names/resources are authored. */
  HWND initial[4],buttons[10];
  /* Index: new, hazard, configure, load, multiplayer, custom, readme,
   * previews, quit, order. Preserve their creation order relative to the
   * initially visible owner draws: queued selection depends on it. */
  static const int creation[]={0,2,3,4,6,9,7,8,10,11,12,5,1,13};
  for(UINT n=0;n<sizeof(creation)/sizeof(creation[0]);n++) {
    UINT i=(UINT)creation[n];
    if(i>=10) {
      i-=10;
      initial[i]=CreateWindowExA(0,"BUTTON","",WS_CHILD|WS_VISIBLE|BS_OWNERDRAW,
          6+150*i,10,120,26,root,(HMENU)(uintptr_t)(1167+i),0,0);CHECK(initial[i]);
    } else {
      buttons[i]=CreateWindowExA(0,"BUTTON","",WS_CHILD|BS_OWNERDRAW,
          50,148+32*i,196,26,root,(HMENU)(uintptr_t)(1016+i),0,0);CHECK(buttons[i]);
    }
  }
  UINT before=sent_count(DESK_DAMAGE);
  void (*saved_hook)(const struct ciuki_message *,BOOL)=desk_reply_hook;
  if(startup) {hm9_startup=1;desk_reply_hook=hm9_place_hook;hm9_erase_ms=17;}
  if(!strcmp(which,"startup-log-delay"))hm9_show_log_hook=hm9_log_pause;
  ShowWindow(root,5);
  hm9_show_log_hook=0;
  hm9_startup=0;desk_reply_hook=saved_hook;
  if(startup) {
    u32_flush_now();
    if(!strcmp(which,"startup-attribution"))CHECK(hm9_show_records==1);
    printf("TRACE fx-hlmenu9 startup damage_before_owner_draws=%u erases=%u draws=%u\n",
        sent_count(DESK_DAMAGE)-before,hm9_erases,hm9_draws);fflush(stdout);
    BOOL log_delay=!strcmp(which,"startup-log-delay");
    if(log_delay)CHECK(hm9_draws==4 && sent_count(DESK_DAMAGE)>before);
    else if(hm9_expired)CHECK(sent_count(DESK_DAMAGE)>before && hm9_draws==0);
    else CHECK(sent_count(DESK_DAMAGE)==before && hm9_draws==0);
    if(hm9_reentrant && !hm9_expired)CHECK(hm9_nested_delayed);
    unsigned show_ms=0;const char *timing=strstr(hm9_show_line,"wall_ms=");
    CHECK(hm9_show_records==1 && timing && sscanf(timing,"wall_ms=%u",&show_ms)==1 && show_ms>=1152);
    CHECK(strstr(hm9_show_line,"visible=1"));
    for(UINT i=0;i<4;i++) {UpdateWindow(initial[i]);u32_flush_now();
      if(i!=3 && !log_delay && !hm9_expired)CHECK(sent_count(DESK_DAMAGE)==before);}
    gm_settle();CHECK(hm9_draws==4 && sent_count(DESK_DAMAGE)>before);
    CHECK(!u32_window(root)->paint_first_show);
    /* boot176 995,1222: exclusive selection follows the initial draws. */
    struct dd_lease l;CHECK(!w32_user_display_lease(U32_PTR(root),640,480,16,&l));
    w32_user_display_release(U32_PTR(root));
  } else {
    gm_settle();struct dd_lease l;CHECK(!w32_user_display_lease(U32_PTR(root),640,480,16,&l));
    gm_scanout_pitch=l.pitch;gm_scanout_bpp=16;gm_scanout_w=640;gm_scanout_h=480;
    gm_settle();
    /* 1004–1387: an owned intro dialog is shown under the lease. The
     * existing root is re-shown before that dialog is destroyed. */
    HWND intro=CreateWindowExA(0,wc.lpszClassName,"",WS_POPUP,0,0,640,480,root,0,0,0);CHECK(intro);
    ShowWindow(intro,5);gm_settle();
    ShowWindow(root,5);CHECK(DestroyWindow(intro));
    hm9_observe();hm9_presents=0;
    resident_model_observe=hm9_observe;gm_frame_hook=hm9_observe;
    hm9_colour=0x805020;
    /* Intro has ended; the existing top-level page is re-exposed (1382–
     * 1402). The initially visible button stays queued throughout setup. */
    CHECK(InvalidateRect(root,0,1));
    before=sent_count(DESK_DAMAGE);
    hm9_draws=0;hm9_erases=0;
    /* 1402–1420: six validated root erases are individually logged; the
     * page summary counts seven, 163 ms in 235 ms wall. The extra callback
     * and individual durations are not located by the old trace. Exercise
     * that extra callback first and last, preserving observed order. */
    static const UINT erases[]={23,24,23,24,23,23,23};
    static const int first[]={-1,-1,4,9,1,5,-1,-1,2,-1,-1,-1};
    static const int late[]={-1,4,9,1,5,-1,-1,2,-1,-1,-1,-1};
    const int *sequence=strstr(which,"late") ? late : first;
    UINT erase=0;
    for(UINT i=0;i<sizeof(first)/sizeof(first[0]);i++) {
      if(sequence[i]>=0) {ShowWindow(buttons[sequence[i]],5);continue;}
      hm9_clock+=erase ? 10 : 12;
      RECT area={300,120,320,140};
      if(erase)CHECK(InvalidateRect(root,&area,1));
      hm9_erase_ms=erases[erase++];u32_erase_window(root);u32_flush_now();
    }
    CHECK(erase==7);
    printf("TRACE fx-hlmenu9 %s first_fragment damage=%u frames=%u erases=%u elapsed=235\n",
        which,sent_count(DESK_DAMAGE)-before,hm9_presents,hm9_erases);fflush(stdout);
    CHECK(sent_count(DESK_DAMAGE)==before && hm9_presents==0);
    /* 1421–1564: E=validated root erase, S=show, D=owner draw. This is
     * the logged order, including Load's late ShowWindow and repeated
     * erases before Readme. Unknown per-call costs use 20 ms stress input. */
    enum {E=-1,S=10,D=20};
    static const int rest[]={E,S+6,S+7,S+8,S+0,E,D+0,E,E,D+1,E,E,D+2,
      E,E,S+3,E,D+3,E,E,D+4,E,E,D+5,E,E,E,E,D+6,E,E,D+7,E,E,D+8,E};
    for(UINT i=0;i<sizeof(rest)/sizeof(rest[0]);i++) {
      if(rest[i]>=D)UpdateWindow(buttons[rest[i]-D]);
      else if(rest[i]>=S)ShowWindow(buttons[rest[i]-S],5);
      else {
        hm9_erase_ms=20;
        RECT area={300,120,320,140};CHECK(InvalidateRect(root,&area,1));
        u32_erase_window(root);
      }
      u32_flush_now();
      CHECK(sent_count(DESK_DAMAGE)==before && hm9_presents==0);
    }
    /* 1564: late animation window; an authored static child supplies its
     * pending paint here. No proprietary animation or decoder is replayed. */
    CHECK(CreateWindowExA(0,"STATIC","",WS_CHILD|WS_VISIBLE|SS_BLACKRECT,
        300,120,20,20,root,0,0,0));
    hm9_erase_ms=17;CHECK(InvalidateRect(root,0,1));
    CHECK(RedrawWindow(root,0,0,0x100|0x80));u32_flush_now();
    hm9_observe();CHECK(hm9_presents==1);
    for(UINT i=0;i<10;i++)CHECK(hm6_pixel(55,153+32*i)==hl_pack(16,0x00ff00));
    CHECK(hm6_pixel(305,125)==hl_pack(16,0)); /* late child's complete frame */
    CHECK(!u32_window(root)->paint_hold_at && !u32_window(root)->paint_hold_timed_out);
    printf("TRACE fx-hlmenu9 %s completed erases=%u draws=%u damage=%u frames=%u\n",
        which,hm9_erases,hm9_draws,sent_count(DESK_DAMAGE)-before,hm9_presents);
    resident_model_observe=0;gm_frame_hook=0;
    w32_user_display_release(U32_PTR(root));
  }
  hm9_erase_ms=0;CHECK(DestroyWindow(root));u32_backend.ticks=saved_ticks;
  resident_model_enabled=0;resident_model_reset();
  printf("PASS fx-hlmenu9 %s\n",which);
}
