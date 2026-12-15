/* Review regressions against round 1, using the production USER lock,
 * synchronous paint dispatch, modal loop and diagnostic transport seam. */
static const char *hm9_r2_case;
static UINT hm9_r2_before,hm9_r2_callbacks,hm9_r2_unlocked;
static BOOL hm9_r2_active;
static BOOL hm9_r2_activation_sent;
static _Thread_local BOOL hm9_r2_peer;
static DWORD hm9_r2_main_tid;
static DWORD hm9_r2_tid(void) {return hm9_r2_peer ? 0x7ffffffdu : hm9_r2_main_tid;}
static void *hm9_r2_other_gui(void *arg) {
  (void)arg;hm9_r2_peer=1;
  /* Serial admission is stalled on the original GUI thread. Another real
   * thread must be able to acquire USER without waiting for that output. */
  CHECK(u32_try_lock());
  u32_unlock(0);return 0;
}
static void hm9_r2_admission(void) {
  CHECK(__atomic_load_n(&u32_lock_owner,__ATOMIC_ACQUIRE)!=u32_tid());
  pthread_t peer;CHECK(!pthread_create(&peer,0,hm9_r2_other_gui,0));
  CHECK(!pthread_join(peer,0));hm9_r2_unlocked++;
  /* Reenter a real USER export while the detached batch is being emitted. */
  CHECK(!IsWindow(0));hm9_clock+=300;SetLastError(999);
}
static void hm9_r2_activation_hook(const struct ciuki_message *m,BOOL after) {
  struct u32_window *w=u32_window(hm9_root);
  if(!after && !hm9_r2_activation_sent && w && m->data[1]==DESK_V3_ACTIVATE &&
      desk_get32(m->data+8)==w->wire && desk_get32(m->data+16)==1) {
    /* The generic transport acknowledges activation without sending the
     * desktop notification. Deliver its actual v3 event while USER waits
     * for the activation result, as on a real initial ShowWindow. */
    hm9_r2_activation_sent=1;
    const UINT active[]={1,1,0};event(w,DESK_V3_ACTIVATE,active,3);
  }
}
static intptr_t W32API hm9_r2_dialog(HWND h,UINT m,WPARAM wp,LPARAM lp) {
  (void)wp;(void)lp;
  if(m==WM_INITDIALOG) {CHECK(PostMessageA(h,WM_CLOSE,0,0));return 1;}
  if(m==WM_CLOSE) {
    /* This runs inside the modal loop, before the position/event callback
     * returns. The fully drawn owner must already be published. */
    u32_flush_now();CHECK(sent_count(DESK_DAMAGE)>hm9_r2_before);
    if(!strcmp(hm9_r2_case,"r2-activate-modal"))CHECK(!u32_window(hm9_root)->paint_first_show);
    else CHECK(!u32_window(hm9_root)->paint_show_pending);
    hm9_r2_callbacks++;EndDialog(h,19);return 1;
  }
  return 0;
}
static void hm9_r2_modal(void) {
  hm9_r2_active=0;
  CHECK(RedrawWindow(hm9_root,0,0,0x100|0x80));u32_flush_now();
  /* Check before dialog damage can make the aggregate counter nonzero. */
  CHECK(sent_count(DESK_DAMAGE)>hm9_r2_before);
  CHECK(DialogBoxIndirectParamA(0,&prompt_template.t,hm9_root,hm9_r2_dialog,0)==19);
}
static LRESULT W32API hm9_r2_proc(HWND h,UINT m,WPARAM wp,LPARAM lp) {
  if(m==WM_PAINT) {
    PAINTSTRUCT ps;HDC dc=BeginPaint(h,&ps);CHECK(dc);
    RECT all;CHECK(GetClientRect(h,&all));gm_fill(dc,all,0x204080);
    CHECK(EndPaint(h,&ps));return 0;
  }
  if(m==WM_ERASEBKGND && hm9_r2_active && !strcmp(hm9_r2_case,"r2-paint-stall")) {
    hm9_r2_active=0;
    PAINTSTRUCT ps;HDC dc=BeginPaint(h,&ps);CHECK(dc);
    RECT all;CHECK(GetClientRect(h,&all));gm_fill(dc,all,0x204080);
    /* Keep BeginPaint AND its synchronous callback open at the bound. */
    hm9_clock+=199;u32_flush_now();
    CHECK(sent_count(DESK_DAMAGE)==hm9_r2_before);
    CHECK(u32_paint_hold_due()==1);
    hm9_clock++;u32_flush_now();
    CHECK(sent_count(DESK_DAMAGE)>hm9_r2_before);
    CHECK(EndPaint(h,&ps));hm9_r2_callbacks++;return 1;
  }
  if(m==WM_ERASEBKGND) {hm9_clock+=60;return 1;}
  if(m==WM_ACTIVATE && wp && hm9_r2_active && !strcmp(hm9_r2_case,"r2-activate-modal")) {
    hm9_r2_modal();return 0;
  }
  if(m==WM_WINDOWPOSCHANGED && hm9_r2_active && !strcmp(hm9_r2_case,"r2-pos-modal")) {
    hm9_r2_modal();return 0;
  }
  return DefWindowProcA(h,m,wp,lp);
}
extern HANDLE W32API SetWinEventHook(DWORD,DWORD,HINSTANCE,void (W32API *)(HANDLE,DWORD,HWND,LONG,LONG,DWORD,DWORD),DWORD,DWORD,DWORD);
extern BOOL W32API UnhookWinEvent(HANDLE);
static void W32API hm9_r2_event(HANDLE hook,DWORD event,HWND h,LONG object,LONG child,DWORD tid,DWORD tick) {
  (void)hook;(void)object;(void)child;(void)tid;(void)tick;
  if(hm9_r2_active && h==hm9_root && event==0x8002)hm9_r2_modal();
}
/* Exercise the actual inline guard's outermost release, including a
 * recursive level that must leave the batch queued. */
static void hm9_r2_inline_release(void) {
  U32_GUARD;
  u32_defer_first_show((HWND)(uintptr_t)123,u32_tid(),hm9_clock-60,hm9_clock,1);
  {U32_GUARD;CHECK(!hm9_show_records);}
  CHECK(!hm9_show_records);
}
static void test_hlmenu9_r2(const char *which) {
  hm9_r2_case=which;
  host_modules=real_gdi=1;u32_gdi=0;u32_gdi_ensure();
  gm_brush=host_gdi_proc("CreateSolidBrush");gm_delete=host_gdi_proc("DeleteObject");
  DWORD (*saved_ticks)(void)=u32_backend.ticks;
  DWORD (*saved_tid)(void)=u32_backend.tid;
  void (*saved_pause)(DWORD)=u32_backend.pause;
  hm9_r2_main_tid=u32_tid();u32_backend.tid=hm9_r2_tid;
  hm9_clock=u32_ticks()+2000;u32_backend.ticks=hm9_ticks;
  if(!strcmp(which,"r2-lock-log")) {
    hm9_lock_log_hook=hm9_r2_admission;u32_backend.pause=hm9_lock_pause;
    __atomic_store_n(&u32_lock_owner,777,__ATOMIC_RELEASE);hm9_lock_until=hm9_clock+52;
    u32_lock();CHECK(!hm9_lock_records);
    u32_lock();u32_unlock(0);CHECK(!hm9_lock_records);
    SetLastError(123);u32_unlock(0);
    CHECK(GetLastError()==123 && hm9_lock_records==1 && hm9_r2_unlocked==1);
    CHECK(strstr(hm9_lock_line,"wall_ms=52"));hm9_lock_log_hook=0;
  } else if(!strcmp(which,"r2-release-budget")) {
    hm9_show_log_hook=hm9_r2_admission;
    hm9_r2_inline_release();CHECK(hm9_show_records==1 && hm9_r2_unlocked==1);
    hm9_clock+=1000;u32_lock();u32_lock();
    for(UINT i=0;i<8;i++)u32_defer_first_show((HWND)(uintptr_t)(i+1),u32_tid(),hm9_clock-60,hm9_clock,1);
    CHECK(hm9_show_records==1 && u32_deferred_count==2);
    /* Advance across budgets without releasing USER; the finite queue
     * still caps the release batch and carries its overflow suppression. */
    hm9_clock+=1000;
    for(UINT i=0;i<8;i++)u32_defer_first_show((HWND)(uintptr_t)(i+1),u32_tid(),hm9_clock-60,hm9_clock,1);
    CHECK(u32_deferred_count==4);
    hm9_clock+=1000;
    u32_defer_first_show((HWND)(uintptr_t)9,u32_tid(),hm9_clock-60,hm9_clock,1);
    CHECK(u32_deferred_count==4);
    SetLastError(456);UINT depth=u32_suspend();
    CHECK(depth==2 && !u32_deferred_count && hm9_show_records==5 && GetLastError()==456);
    u32_resume(depth);CHECK(u32_lock_depth==2);
    u32_defer_first_show((HWND)(uintptr_t)10,u32_tid(),hm9_clock-60,hm9_clock,1);
    u32_unlock(0);CHECK(hm9_show_records==5);u32_unlock(0);
    CHECK(hm9_show_records==6 && strstr(hm9_show_line,"suppressed=7"));
    CHECK(hm9_r2_unlocked==6);hm9_show_log_hook=0;
  } else {
    WNDCLASSA wc={.lpfnWndProc=hm9_r2_proc,.lpszClassName="hlmenu9 review"};CHECK(RegisterClassA(&wc));
    hm9_root=CreateWindowExA(0,wc.lpszClassName,"",WS_POPUP,0,0,100,100,0,0,0,0);CHECK(hm9_root);
    hm9_r2_before=sent_count(DESK_DAMAGE);hm9_r2_active=1;
    HANDLE hook=0;
    if(!strcmp(which,"r2-event-modal")) {
      hook=SetWinEventHook(0x8002,0x8002,(HINSTANCE)(uintptr_t)1,hm9_r2_event,0,0,4);CHECK(hook);
    }
    if(!strcmp(which,"r2-first-show-log"))hm9_show_log_hook=hm9_r2_admission;
    void (*saved_hook)(const struct ciuki_message *,BOOL)=desk_reply_hook;
    if(!strcmp(which,"r2-activate-modal"))desk_reply_hook=hm9_r2_activation_hook;
    ShowWindow(hm9_root,5);
    desk_reply_hook=saved_hook;
    if(hook)CHECK(UnhookWinEvent(hook));
    if(!strcmp(which,"r2-first-show-log")) {
      CHECK(hm9_show_records==1 && hm9_r2_unlocked==1);
      CHECK(strstr(hm9_show_line,"wall_ms=60"));hm9_show_log_hook=0;
    } else CHECK(hm9_r2_callbacks==1);
    CHECK(DestroyWindow(hm9_root));
  }
  u32_backend.pause=saved_pause;u32_backend.tid=saved_tid;u32_backend.ticks=saved_ticks;
  printf("PASS fx-hlmenu9 %s\n",which);
}
