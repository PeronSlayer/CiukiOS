/* Round 2 review. Observe the actual desktop damage and the kernel log
 * sink. No post-paint PeekMessage, settle or test flush in completion cases. */
extern void hm9_kernel_observe(void (*)(const char *));
extern void hm9_kernel_wait(void);
extern void hm9_kernel_word(void);
extern int gdi_conversion_begin(unsigned);
extern void gdi_conversion_end(int *);
extern BOOL gdi_defer_diagnostic(const char *,const char *);
extern HANDLE W32API BeginDeferWindowPos(int);
extern HANDLE W32API DeferWindowPos(HANDLE,HWND,HWND,int,int,int,int,UINT);
extern BOOL W32API EndDeferWindowPos(HANDLE);
static HWND hm9_r3_peer;
static const char *hm9_r3_case;
static UINT hm9_r3_before,hm9_r3_draws,hm9_r3_modal,hm9_r3_lines,hm9_r3_seen;
static BOOL hm9_r3_nested,hm9_r3_pumped;
void hm9_gdi_marker(const char *phase) {
  if(!hm9_r3_case || (strcmp(hm9_r3_case,"r3-conversion") && strncmp(hm9_r3_case,"r4-",3)))return;
  struct ciuki_w32_diagnostic a={.header={1,sizeof(a),W32_DIAGNOSTIC,0},.kind=1};
  snprintf((char *)a.payload,sizeof(a.payload),"gdi-cpu check=%s module=gdi32.dll",phase);
  CHECK(!u32_backend.call(&a,sizeof(a)));
}
static void hm9_r3_published(void) {
  CHECK(sent_count(DESK_DAMAGE)>hm9_r3_before);
  CHECK(!u32_window(hm9_root)->paint_first_show);
  CHECK(hm6_r11_pixel(hm9_root,5,5)==0x204080);
}
static intptr_t W32API hm9_r3_dialog(HWND h,UINT m,WPARAM wp,LPARAM lp) {
  (void)wp;(void)lp;
  if(m==WM_INITDIALOG) {CHECK(PostMessageA(h,WM_CLOSE,0,0));return 1;}
  if(m==WM_CLOSE) {
    CHECK(hm9_r3_nested && u32_window(hm9_root)->paint_show_pending);
    hm9_r3_published();hm9_r3_modal++;EndDialog(h,23);return 1;
  }
  return 0;
}
static LRESULT W32API hm9_r3_proc(HWND h,UINT m,WPARAM wp,LPARAM lp) {
  if(m==WM_ERASEBKGND) return 1;
  if(m==WM_PAINT) {
    PAINTSTRUCT ps;HDC dc=BeginPaint(h,&ps);CHECK(dc);
    gm_fill(dc,(RECT){0,0,100,100},0x204080);
    hm9_r3_draws++;
    if(hm9_r3_nested && !strcmp(hm9_r3_case,"r3-nested-stall")) {
      hm9_clock+=199;u32_flush_now();
      CHECK(sent_count(DESK_DAMAGE)==hm9_r3_before);
      CHECK(u32_paint_hold_due()==1);
      hm9_clock++;u32_flush_now();
      CHECK(sent_count(DESK_DAMAGE)>hm9_r3_before);
    }
    CHECK(EndPaint(h,&ps));
    SetLastError(123);
    return 0;
  }
  if(h==hm9_root && m==WM_WINDOWPOSCHANGED && hm9_r3_peer &&
     (((WINDOWPOS *)lp)->flags&SWP_SHOWWINDOW)) {
    CHECK(UpdateWindow(h));CHECK(sent_count(DESK_DAMAGE)==hm9_r3_before);
    if(!strcmp(hm9_r3_case,"r3-batch-stall")) {
      hm9_clock+=199;u32_flush_now();
      CHECK(sent_count(DESK_DAMAGE)==hm9_r3_before && u32_paint_hold_due()==1);
      hm9_clock++;u32_flush_now();hm9_r3_published();
    } else {
      ShowWindow(hm9_r3_peer,5);CHECK(UpdateWindow(hm9_r3_peer));
      CHECK(sent_count(DESK_DAMAGE)>hm9_r3_before);
      CHECK(!u32_window(hm9_r3_peer)->paint_first_show && u32_window(h)->paint_first_show);
      hm9_r3_before=sent_count(DESK_DAMAGE);
    }
    hm9_r3_pumped=1;return 0;
  }
  if(h==hm9_root && m==WM_WINDOWPOSCHANGED && hm9_r3_nested &&
     (((WINDOWPOS *)lp)->flags&SWP_SHOWWINDOW)) {
    CHECK(u32_window(h)->paint_show_pending);
    CHECK(RedrawWindow(h,0,0,0x100|0x80));
    if(!strcmp(hm9_r3_case,"r3-nested-modal")) {
      /* Even the modal pump's forced flush was blocked by the outer
       * placement's zero deadline in round 2. Check before dialog damage. */
      u32_flush_now();hm9_r3_published();
      CHECK(DialogBoxIndirectParamA(0,&prompt_template.t,h,hm9_r3_dialog,0)==23);
    }
    return 0;
  }
  return DefWindowProcA(h,m,wp,lp);
}
static void hm9_r3_place(const struct ciuki_message *m,BOOL after) {
  if(after || hm9_r3_pumped || m->data[1]!=DESK_V3_PLACE)return;
  hm9_r3_pumped=hm9_r3_nested=1;
  hm9_clock+=1152;
  ShowWindow(hm9_root,0);ShowWindow(hm9_root,5);
  hm9_r3_nested=0;
}
static void hm9_r3_output(const char *line) {
  UINT kind=strstr(line,"[user32] paint-time ") ? 1 :
      strstr(line,"[user32] paint-wait ") ? 2 : strstr(line,"[user32] paint-page ") ? 4 :
      strstr(line,"[win32] window ") ? 8 : strstr(line,"[user32] paint-hold ") ? 16 :
      strstr(line,"[gdi32] conversion ") ? 32 : strstr(line,"[win32] wait-object ") ? 64 :
      strstr(line,"[user32] paint-stall ") ? 128 : 0;
  if(!kind)return;
  CHECK(!(hm9_r3_seen&kind));hm9_r3_seen|=kind;
  hm9_r2_admission();
}
static void hm9_r3_text(const char *line) {
  if(!strncmp(line,"captured ",9)) {
    CHECK(__atomic_load_n(&u32_lock_owner,__ATOMIC_ACQUIRE)!=u32_tid());
    CHECK((UINT)atoi(line+9)==hm9_r3_lines++);
  } else if(!strncmp(line,"[user32] diagnostics suppressed=",32)) {
    CHECK(hm9_r3_lines==8 && strstr(line,"suppressed=4"));hm9_r3_lines++;
  } else hm9_r3_output(line);
}
static void test_hlmenu9_r3(const char *which) {
  hm9_r3_case=which;
  host_modules=real_gdi=1;u32_gdi=0;u32_gdi_ensure();
  gm_brush=host_gdi_proc("CreateSolidBrush");gm_delete=host_gdi_proc("DeleteObject");
  struct u32_backend saved=u32_backend;
  hm9_r2_main_tid=u32_tid();u32_backend.tid=hm9_r2_tid;
  hm9_clock=u32_ticks()+2000;u32_backend.ticks=hm9_ticks;
  WNDCLASSA wc={.lpfnWndProc=hm9_r3_proc,.lpszClassName="hlmenu9 completion"};CHECK(RegisterClassA(&wc));
  hm9_root=CreateWindowExA(0,wc.lpszClassName,"",WS_POPUP,0,0,100,100,0,0,0,0);CHECK(hm9_root);
  if(!strncmp(which,"r3-batch",8)) {
    hm9_r3_peer=CreateWindowExA(0,wc.lpszClassName,"",WS_POPUP,150,0,100,100,0,0,0,0);CHECK(hm9_r3_peer);
    hm9_r3_before=sent_count(DESK_DAMAGE);
    HANDLE list=BeginDeferWindowPos(1);CHECK(list);
    list=DeferWindowPos(list,hm9_root,0,0,0,100,100,SWP_SHOWWINDOW|SWP_NOZORDER|SWP_NOACTIVATE);
    CHECK(list && EndDeferWindowPos(list) && hm9_r3_pumped);
    hm9_r3_published();CHECK(DestroyWindow(hm9_r3_peer));
  } else if(!strcmp(which,"r3-text")) {
    hm9_line_hook=hm9_r3_text;
    u32_lock();u32_lock();
    for(UINT i=0;i<12;i++) {
      char line[40];snprintf(line,sizeof(line),"captured %u",i);
      u32_debug_line(line);memset(line,'x',sizeof(line));
    }
    u32_unlock(0);CHECK(!hm9_r3_lines);
    SetLastError(123);u32_unlock(0);CHECK(hm9_r3_lines==9 && GetLastError()==123);
  } else if(!strcmp(which,"r3-conversion") || !strcmp(which,"r3-word")) {
    BOOL word=!strcmp(which,"r3-word");
    hm9_kernel_observe(hm9_r3_output);
    u32_lock();
    if(word) {
      gdi_defer_diagnostic(0,"wait");
      ui_kernel_pause(70);hm9_kernel_word();
    } else {
      int path=gdi_conversion_begin(0);
      ui_kernel_pause(1100);gdi_conversion_end(&path);
    }
    CHECK(!hm9_r3_seen);u32_unlock(0);
    CHECK(hm9_r3_seen==(word?64u:32u) && hm9_r2_unlocked==1);
  } else if(!strcmp(which,"r3-ui")) {
    hm9_kernel_observe(hm9_r3_output);
    u32_lock();u32_ui_log(u32_window(hm9_root),CIUKI_W32_UI_SHOW,0,0,"copied");
    CHECK(!hm9_r3_seen);UINT depth=u32_suspend();
    CHECK(depth==1 && hm9_r3_seen==8 && hm9_r2_unlocked==1);
    u32_resume(depth);u32_unlock(0);
  } else if(!strcmp(which,"r3-page")) {
    struct dd_lease l;CHECK(!w32_user_display_lease(U32_PTR(hm9_root),640,480,16,&l));
    struct u32_window *w=u32_window(hm9_root);
    u32_paint_page_end(w,0);ui_kernel_pause(1100);
    hm9_kernel_observe(hm9_r3_output);
    u32_lock();u32_lock();u32_paint_page_begin(w);CHECK(w->paint_measuring);
    hm9_clock+=235;ui_kernel_pause(235);hm9_kernel_wait();
    u32_paint_page_end(w,1);u32_unlock(0);
    CHECK(!hm9_r3_seen && !w->paint_measuring);
    /* A new live slot of the same HWND cannot overwrite the frozen one. */
    u32_paint_page_begin(w);u32_paint_page_end(w,0);
    SetLastError(123);u32_unlock(0);
    CHECK(hm9_r3_seen==7 && hm9_r2_unlocked==3 && GetLastError()==123);
    hm9_kernel_observe(0);w32_user_display_release(U32_PTR(hm9_root));
  } else {
    hm9_r3_before=sent_count(DESK_DAMAGE);
    void (*old_hook)(const struct ciuki_message *,BOOL)=desk_reply_hook;
    if(strstr(which,"nested"))desk_reply_hook=hm9_r3_place;
    ShowWindow(hm9_root,5);
    desk_reply_hook=old_hook;
    if(strstr(which,"nested")) {
      CHECK(hm9_r3_pumped && hm9_r3_draws==1);
      if(strstr(which,"modal"))CHECK(hm9_r3_modal==1);
    } else if(!strcmp(which,"r3-hold")) {
      hm9_line_hook=hm9_r3_output;
      u32_lock();u32_flush_now();hm9_clock+=201;u32_flush_now();
      CHECK(!hm9_r3_seen);u32_unlock(0);
      CHECK((hm9_r3_seen&16) && hm9_r2_unlocked);
    } else if(!strcmp(which,"r3-validated")) {
      HDC dc=GetDC(hm9_root);CHECK(dc);
      gm_fill(dc,(RECT){0,0,100,100},0x204080);
      CHECK(ReleaseDC(hm9_root,dc));
      CHECK(sent_count(DESK_DAMAGE)==hm9_r3_before);
      CHECK(ValidateRect(hm9_root,0));hm9_r3_published();
    } else {
      CHECK(sent_count(DESK_DAMAGE)==hm9_r3_before);
      hm9_clock+=23;
      if(!strcmp(which,"r3-paced") || !strcmp(which,"r3-direct")) {
        /* Prime the ordinary 17 ms frame limiter with a completed first
         * frame. No tick or extra GUI call after the second paint. */
        CHECK(UpdateWindow(hm9_root));u32_flush_now();hm9_r3_published();
        hm9_r3_before=sent_count(DESK_DAMAGE);hm9_r3_draws=0;
        CHECK(InvalidateRect(hm9_root,0,0));
      }
      if(!strcmp(which,"r3-wide"))SendMessageW(hm9_root,WM_PAINT,0,0);
      else if(!strcmp(which,"r3-redraw"))CHECK(RedrawWindow(hm9_root,0,0,0x100|0x80));
      else if(!strcmp(which,"r3-direct")) {
        PAINTSTRUCT ps;HDC dc=BeginPaint(hm9_root,&ps);CHECK(dc);
        gm_fill(dc,(RECT){0,0,100,100},0x204080);hm9_r3_draws++;
        CHECK(EndPaint(hm9_root,&ps));
      }
      else CHECK(UpdateWindow(hm9_root));
      CHECK(hm9_r3_draws==1);
      hm9_r3_published();
    }
  }
  hm9_line_hook=0;hm9_kernel_observe(0);
  CHECK(DestroyWindow(hm9_root));u32_backend=saved;
  printf("PASS fx-hlmenu9 %s\n",which);
}
