/* Real presenter regressions against 3504e4497. No application flush or
 * surrogate worker; native waits only adapt the production word syscall. */
static DWORD hm9_r5_published,hm9_r5_log_blocked,hm9_r5_lock_wait,hm9_r5_binding_wait;
static DWORD hm9_r5_writer_tid,hm9_r5_binding_held,hm9_r5_writer_go;
static BOOL hm9_r5_stall,hm9_r5_binding_test;
static DWORD hm9_r5_colour=0x204080;
static HDC hm9_r5_dc;
static DWORD hm9_r5_main_native;
static DWORD hm9_r5_tid(void) {
  DWORD tid=hm9_r4_tid();return tid==hm9_r5_main_native ? ui_kernel_tid() : tid;
}
static void hm9_r5_sleep(DWORD ms) {
  struct timespec t={.tv_sec=ms/1000,.tv_nsec=(ms%1000)*1000000};CHECK(!nanosleep(&t,0));
}
static BOOL hm9_r5_await(volatile DWORD *word,DWORD value) {
  DWORD start=hm9_r4_ticks();
  while(__atomic_load_n(word,__ATOMIC_ACQUIRE)<value && (DWORD)(hm9_r4_ticks()-start)<1000)hm9_r5_sleep(1);
  return __atomic_load_n(word,__ATOMIC_ACQUIRE)>=value;
}
static DWORD hm9_r5_ticks(void) {
  return hm9_r4_ticks();
}
static void hm9_r5_pause(DWORD ms) {
  if(hm9_r4_tid()==__atomic_load_n(&hm9_r4_worker_tid,__ATOMIC_ACQUIRE)) {
    if(__atomic_load_n(&u32_lock_owner,__ATOMIC_ACQUIRE)==u32_tid())
      __atomic_store_n(&hm9_r5_binding_wait,1,__ATOMIC_RELEASE);
    else __atomic_store_n(&hm9_r5_lock_wait,1,__ATOMIC_RELEASE);
  }
  hm9_r5_sleep(ms);
}
static void hm9_r5_wake(void) {
  volatile DWORD *word=__atomic_load_n(&hm9_r4_word,__ATOMIC_ACQUIRE);CHECK(word);
  __atomic_add_fetch(word,1,__ATOMIC_SEQ_CST);
  syscall(SYS_futex,word,FUTEX_WAKE_PRIVATE,1,0,0,0);
}
static void hm9_r5_stop(void) {
  CHECK(hm9_r5_await(&hm9_r4_waits,1));
  __atomic_store_n(&hm9_r4_quit,1,__ATOMIC_SEQ_CST);hm9_r5_wake();
  CHECK(!pthread_join(hm9_r4_thread,0));CHECK(!munmap(hm9_r4_stack,2u<<20));hm9_r4_enabled=0;
}
static void hm9_r5_output(const char *line) {
  (void)line;
  if(hm9_r4_tid()!=__atomic_load_n(&hm9_r4_worker_tid,__ATOMIC_ACQUIRE))return;
  /* Model serial admission that never completes during the paint bound.
   * Other application threads may log; the presenter may never enter it. */
  __atomic_store_n(&hm9_r5_log_blocked,1,__ATOMIC_RELEASE);
  for(;;)hm9_r5_sleep(1);
}
static void hm9_r5_observe(const struct ciuki_message *m,BOOL after) {
  if(after || m->data[1]!=DESK_DAMAGE || desk_get32(m->data+8)!=u32_window(hm9_root)->wire)return;
  CHECK(hm6_r11_pixel(hm9_root,5,5)==hm9_r5_colour);
  CHECK(hm6_r11_pixel(hm9_root,75,5)==hm9_r5_colour);
  __atomic_add_fetch(&hm9_r5_published,1,__ATOMIC_RELEASE);
}
static LRESULT W32API hm9_r5_proc(HWND h,UINT m,WPARAM wp,LPARAM lp) {
  if(m==WM_ERASEBKGND)return 1;
  if(m==WM_PAINT) {
    PAINTSTRUCT ps;HDC dc=BeginPaint(h,&ps);CHECK(dc);
    RECT all;CHECK(GetClientRect(h,&all));gm_fill(dc,all,hm9_r5_colour);CHECK(EndPaint(h,&ps));
    if(hm9_r5_stall) {
      hm9_r5_stall=0;
      hm9_r5_sleep(350); /* no GUI API, observer lock, callback return or flush */
      CHECK(__atomic_load_n(&hm9_r5_published,__ATOMIC_ACQUIRE));
    }
    return 0;
  }
  return DefWindowProcA(h,m,wp,lp);
}
static intptr_t W32API hm9_r5_dialog(HWND h,UINT m,WPARAM wp,LPARAM lp) {
  (void)wp;(void)lp;
  if(m==WM_INITDIALOG) {CHECK(PostMessageA(h,WM_CLOSE,0,0));return 1;}
  if(m==WM_CLOSE) {hm9_r5_sleep(30);EndDialog(h,19);return 1;}
  return 0;
}
static void *hm9_r5_writer(void *unused) {
  (void)unused;__atomic_store_n(&hm9_r5_writer_tid,hm9_r4_tid(),__ATOMIC_RELEASE);
  extern void u32_host_bindings_hold(void (*)(void));
  extern void hm9_r5_preempt(void);
  hm9_gdi_enter();u32_host_bindings_hold(hm9_r5_preempt);hm9_gdi_leave();return 0;
}
static void *hm9_r5_draw(void *unused) {
  (void)unused;
  DWORD(W32API *select)(DWORD,DWORD)=host_gdi_proc("SelectObject");
  BOOL(W32API *pat)(DWORD,int,int,int,int,DWORD)=host_gdi_proc("PatBlt");
  DWORD brush=gm_brush((hm9_r5_colour&255u)<<16 | (hm9_r5_colour&0xff00u) | (hm9_r5_colour>>16));
  CHECK(brush && select && pat);DWORD old=select(U32_PTR(hm9_r5_dc),brush);CHECK(old);
  CHECK(pat(U32_PTR(hm9_r5_dc),0,0,100,100,0x00f00021));
  CHECK(select(U32_PTR(hm9_r5_dc),old) && gm_delete(brush));return 0;
}
void hm9_r5_preempt(void) {
  CHECK(hm9_r5_binding_test && hm9_gdi_owned());
  __atomic_store_n(&hm9_r5_binding_held,1,__ATOMIC_RELEASE);
  while(!__atomic_load_n(&hm9_r5_writer_go,__ATOMIC_ACQUIRE))hm9_r5_sleep(1);
}
static void test_hlmenu9_r5(const char *which) {
  hm9_r4_case=which;host_modules=real_gdi=host_help=1;u32_gdi=0;u32_gdi_ensure();
  gm_brush=host_gdi_proc("CreateSolidBrush");gm_delete=host_gdi_proc("DeleteObject");
  struct u32_backend saved=u32_backend;hm9_r5_main_native=hm9_r4_tid();u32_backend.tid=hm9_r5_tid;
  hm9_r4_saved_call=u32_backend.call;u32_backend.call=hm9_r4_call;
  u32_backend.ticks=hm9_r5_ticks;u32_backend.pause=hm9_r5_pause;
  WNDCLASSA wc={.lpfnWndProc=hm9_r5_proc,.lpszClassName="hlmenu9 round 5"};CHECK(RegisterClassA(&wc));
  hm9_root=CreateWindowExA(0,wc.lpszClassName,"",WS_POPUP,0,0,100,100,0,0,0,0);CHECK(hm9_root);
  hm9_r4_enabled=1;
  /* Start idle, then let the production worker reach its native word wait. */
  u32_lock();u32_presentation_arm(0);u32_unlock(0);
  CHECK(hm9_r5_await(&hm9_r4_waits,1));
  if(!strcmp(which,"r5-lifetime")) {
    /* The historical worker never registers. Still exercise its actual
     * kernel last-thread path, so the control fails on liveness itself. */
    if(!hm9_r5_await(&hm9_r4_registrations,1))hm9_kernel_background_lifetime();
    CHECK(__atomic_load_n(&hm9_r4_registrations,__ATOMIC_ACQUIRE));
  } else if(!strcmp(which,"r5-diagnostics")) {
    hm9_line_hook=hm9_r5_output;hm9_kernel_observe(hm9_r5_output);
    u32_lock();hm9_r5_wake();CHECK(hm9_r5_await(&hm9_r5_lock_wait,1));
    hm9_r5_sleep(70);DWORD scans=__atomic_load_n(&hm9_r4_waits,__ATOMIC_ACQUIRE);u32_unlock(0);
    DWORD start=hm9_r4_ticks();
    while(__atomic_load_n(&hm9_r4_waits,__ATOMIC_ACQUIRE)==scans &&
          !__atomic_load_n(&hm9_r5_log_blocked,__ATOMIC_ACQUIRE) &&
          (DWORD)(hm9_r4_ticks()-start)<500)hm9_r5_sleep(1);
    desk_reply_hook=hm9_r5_observe;hm9_r5_stall=1;
    ShowWindow(hm9_root,5);CHECK(UpdateWindow(hm9_root));
    CHECK(!__atomic_load_n(&hm9_r5_log_blocked,__ATOMIC_ACQUIRE));
  } else {
    DWORD warm=__atomic_load_n(&hm9_r4_waits,__ATOMIC_ACQUIRE);
    ShowWindow(hm9_root,5);CHECK(UpdateWindow(hm9_root));
    /* Observe a genuinely idle worker after first-show work. Its old
     * 200 ms wake must not accidentally service an ordinary repaint. */
    hm9_r5_sleep(250);
    CHECK(hm9_r5_await(&hm9_r4_waits,warm+1));
    DWORD idle_start=hm9_r4_ticks();
    while((__atomic_load_n(&hm9_r4_wait_delay,__ATOMIC_ACQUIRE)!=0xffffffffu ||
           !__atomic_load_n(&hm9_r4_waiting,__ATOMIC_ACQUIRE)) &&
          (DWORD)(hm9_r4_ticks()-idle_start)<1000)hm9_r5_sleep(1);
    CHECK(__atomic_load_n(&hm9_r4_wait_delay,__ATOMIC_ACQUIRE)==0xffffffffu &&
          __atomic_load_n(&hm9_r4_waiting,__ATOMIC_ACQUIRE));
    hm9_r5_sleep(40);
    if(!strcmp(which,"r5-contention")) {
      hm9_r5_dc=GetDC(hm9_root);CHECK(hm9_r5_dc);hm9_r5_colour=0x408020;desk_reply_hook=hm9_r5_observe;
      u32_lock();pthread_t writer;CHECK(!pthread_create(&writer,0,hm9_r5_draw,0));
      CHECK(!pthread_join(writer,0));u32_unlock(0);
      hm9_r5_sleep(350);CHECK(__atomic_load_n(&hm9_r5_published,__ATOMIC_ACQUIRE));
      CHECK(ReleaseDC(hm9_root,hm9_r5_dc));
    } else if(!strcmp(which,"r5-binding")) {
      hm9_r5_dc=GetDC(hm9_root);CHECK(hm9_r5_dc);
      hm9_r5_binding_test=1;pthread_t writer;CHECK(!pthread_create(&writer,0,hm9_r5_writer,0));
      CHECK(hm9_r5_await(&hm9_r5_binding_held,1));
      hm9_r5_wake();BOOL yielded=hm9_r5_await(&hm9_r5_binding_wait,1);
      __atomic_store_n(&hm9_r5_writer_go,1,__ATOMIC_RELEASE);CHECK(!pthread_join(writer,0));
      CHECK(yielded);CHECK(ReleaseDC(hm9_root,hm9_r5_dc));
    } else if(!strcmp(which,"r5-paced") || !strcmp(which,"r5-held")) {
      CHECK(InvalidateRect(hm9_root,0,0) && UpdateWindow(hm9_root));
      /* A second drawing inside that 17 ms frame follows a published show. */
      hm9_r5_colour=0x408020;desk_reply_hook=hm9_r5_observe;
      if(!strcmp(which,"r5-paced")) {
        hm9_r5_stall=1;CHECK(InvalidateRect(hm9_root,0,0) && UpdateWindow(hm9_root));
      } else {
        HDC dc=GetDC(hm9_root);CHECK(dc);gm_fill(dc,(RECT){0,0,100,100},hm9_r5_colour);
        hm9_r5_sleep(350);CHECK(__atomic_load_n(&hm9_r5_published,__ATOMIC_ACQUIRE));
        CHECK(ReleaseDC(hm9_root,dc));
      }
    } else {
      DWORD scans=__atomic_load_n(&hm9_r4_waits,__ATOMIC_ACQUIRE);
      for(UINT i=0;i<4;i++) {
        /* Real worker remains armed across USER callbacks, surface changes
         * and display ownership transitions; each turn must complete. */
        u32_lock();u32_presentation_arm(0);u32_unlock(0);
        if(!strcmp(which,"r5-menus")) {
          HMENU menu=CreateMenu();CHECK(menu && AppendMenuA(menu,0,77,"Example"));
          CHECK(SetMenu(hm9_root,menu) && DrawMenuBar(hm9_root));
          CHECK(SetMenu(hm9_root,0) && DestroyMenu(menu));
        } else if(!strcmp(which,"r5-dialogs")) {
          CHECK(DialogBoxIndirectParamA(0,&prompt_template.t,hm9_root,hm9_r5_dialog,0)==19);
        } else if(!strcmp(which,"r5-resize")) {
          CHECK(SetWindowPos(hm9_root,0,0,0,100+10*(int)i,100,SWP_NOZORDER|SWP_NOACTIVATE));
        } else if(!strcmp(which,"r5-ddraw")) {
          void *dd=host_ddraw_keep_exclusive((uintptr_t)hm9_root);CHECK(dd);
          hm9_r5_sleep(30);host_hm9_ddraw_release(dd);
        } else if(!strcmp(which,"r5-opengl")) {
#ifdef U32_TEST_GL
          CHECK(SetWindowPos(hm9_root,0,0,0,640,480,SWP_NOZORDER|SWP_NOACTIVATE));
          uint8_t dm[156];q3_devmode(dm,148,0x1c0000,640,480,16);CHECK(!ChangeDisplaySettingsA(dm,4));
          extern void ui_gl_open_hl(DWORD,DWORD);
          HDC dc=GetDC(hm9_root);CHECK(dc);if(!i)ui_gl_open_hl(U32_PTR(dc),16);
          CHECK(SetForegroundWindow(hm9_root) && ui_gl_frame(U32_PTR(dc)));
          hm9_r5_sleep(30);ui_gl_close();CHECK(ReleaseDC(hm9_root,dc) && !ChangeDisplaySettingsA(0,0));
#else
          CHECK(0 && "OpenGL fixture required");
#endif
        } else CHECK(0 && "unknown round 5 case");
        CHECK(InvalidateRect(hm9_root,0,0) && UpdateWindow(hm9_root));hm9_r5_sleep(30);
      }
      CHECK(__atomic_load_n(&hm9_r4_waits,__ATOMIC_ACQUIRE)>scans);
    }
  }
  hm9_r5_stop();desk_reply_hook=0;hm9_line_hook=0;hm9_kernel_observe(0);
  CHECK(DestroyWindow(hm9_root));u32_backend=saved;
  printf("PASS fx-hlmenu9 %s real_worker=1 scans=%u\n",which,hm9_r4_waits);
}
