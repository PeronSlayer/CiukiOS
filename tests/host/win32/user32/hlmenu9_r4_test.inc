/* Round 4: a real production presenter thread, with only the native word
 * wait mapped to pthreads. Nothing in these replays calls a flush. */
extern void hm9_gdi_enter(void),hm9_gdi_leave(void),hm9_gdi_slow(void),hm9_gdi_lookup(void);
extern int hm9_gdi_owned(void),hm9_gdi_try(void);
static pthread_t hm9_r4_thread;
static void *hm9_r4_stack;
static volatile DWORD *hm9_r4_word;
static BOOL hm9_r4_enabled,hm9_r4_started,hm9_r4_quit,hm9_r4_nested,hm9_r4_stall;
static DWORD(W32API *hm9_r4_entry)(void *);
static void *hm9_r4_arg;
static UINT hm9_r4_before,hm9_r4_outputs;
static UINT hm9_r4_priorities;
static DWORD hm9_r4_published,hm9_r4_wait_at;
static DWORD hm9_r4_reply_at;
static const char *hm9_r4_case;
static DWORD hm9_r4_worker_tid,hm9_r4_waits;
static DWORD hm9_r4_wait_delay,hm9_r4_waiting;
static DWORD hm9_r4_registrations;
static int32_t (*hm9_r4_saved_call)(void *,DWORD);
extern void hm9_kernel_background_lifetime(void);
static int32_t hm9_r4_call(void *record,DWORD bytes) {
  struct ciuki_w32_header *h=record;
  if(h->operation==W32_SYSTEM && ((struct ciuki_w32_system_args *)record)->action==W32_S_THREAD_BACKGROUND) {
    /* A native pthread has no slot in this deterministic kernel adapter.
     * Exercise registration/last-thread teardown on real kernel processes. */
    if(hm9_r4_case && !strcmp(hm9_r4_case,"r5-lifetime"))hm9_kernel_background_lifetime();
    __atomic_add_fetch(&hm9_r4_registrations,1,__ATOMIC_RELEASE);return 0;
  }
  return hm9_r4_saved_call(record,bytes);
}
static DWORD hm9_r4_tid(void) {return (DWORD)syscall(SYS_gettid);}
BOOL W32API hm9_thread_priority(HANDLE thread,int priority) {
  CHECK(thread==PACING_WORKER && priority==2);
  CHECK(!hm9_gdi_owned());CHECK(__atomic_load_n(&u32_lock_owner,__ATOMIC_ACQUIRE)!=u32_tid());
  hm9_r4_priorities++;SetLastError(999);return 1;
}
static DWORD hm9_r4_ticks(void) {
  struct timespec t;CHECK(!clock_gettime(CLOCK_MONOTONIC,&t));
  return (DWORD)((uint64_t)t.tv_sec*1000+t.tv_nsec/1000000);
}
static void hm9_r4_pause(DWORD ms) {
  if(hm9_r4_reply_at && (int32_t)(hm9_r4_ticks()-hm9_r4_reply_at)>=0) {
    hm9_r4_reply_at=0;desk_stall_release();
  }
  struct timespec delay={.tv_sec=ms/1000,.tv_nsec=(ms%1000)*1000000};
  CHECK(!nanosleep(&delay,0));
}
static void *hm9_r4_run(void *arg) {
  (void)arg;__atomic_store_n(&hm9_r4_worker_tid,hm9_r4_tid(),__ATOMIC_RELEASE);
  hm9_r4_entry(hm9_r4_arg);return 0;
}
BOOL u32_host_thread_start(DWORD(W32API *entry)(void *),void *arg) {
  if(hm9_r4_case) {
    CHECK(!hm9_gdi_owned());CHECK(__atomic_load_n(&u32_lock_owner,__ATOMIC_ACQUIRE)!=u32_tid());
  }
  if(!hm9_r4_enabled)return 0;
  if(hm9_r4_started)return 0; /* existing DirectDraw pacer remains a separate fixture handle */
  hm9_r4_started=1;hm9_r4_entry=entry;hm9_r4_arg=arg;
  /* The production syscall records carry 32-bit addresses. Match the
   * harness's existing low-address ucontext stacks for this real thread. */
  hm9_r4_stack=mmap(0,2u<<20,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS|MAP_32BIT,-1,0);
  CHECK(hm9_r4_stack!=MAP_FAILED);
  pthread_attr_t attr;CHECK(!pthread_attr_init(&attr));
  CHECK(!pthread_attr_setstack(&attr,hm9_r4_stack,2u<<20));
  CHECK(!pthread_create(&hm9_r4_thread,&attr,hm9_r4_run,0));CHECK(!pthread_attr_destroy(&attr));return 1;
}
void u32_host_presentation_wait(volatile DWORD *word,DWORD expected,DWORD delay) {
  __atomic_store_n(&hm9_r4_word,word,__ATOMIC_SEQ_CST);
  __atomic_store_n(&hm9_r4_wait_delay,delay,__ATOMIC_RELEASE);
  __atomic_add_fetch(&hm9_r4_waits,1,__ATOMIC_RELEASE);
  if(__atomic_load_n(&hm9_r4_quit,__ATOMIC_SEQ_CST))pthread_exit(0);
  struct timespec timeout={.tv_sec=delay/1000,.tv_nsec=(delay%1000)*1000000};
  __atomic_store_n(&hm9_r4_waiting,1,__ATOMIC_RELEASE);
  syscall(SYS_futex,word,FUTEX_WAIT_PRIVATE,expected,delay==0xffffffffu ? 0 : &timeout,0,0);
  __atomic_store_n(&hm9_r4_waiting,0,__ATOMIC_RELEASE);
  if(__atomic_load_n(&hm9_r4_quit,__ATOMIC_SEQ_CST))pthread_exit(0);
}
static void hm9_r4_snapshot(BOOL published) {
  /* The painting thread only reads the independent transport observer.
   * Even an oracle's USER acquire/release must not help the mechanism. */
  if(published)CHECK(__atomic_load_n(&hm9_r4_published,__ATOMIC_ACQUIRE));
  else CHECK(!__atomic_load_n(&hm9_r4_published,__ATOMIC_ACQUIRE));
}
static void hm9_r4_wait(void) {
  DWORD start=hm9_r4_ticks();
  hm9_r4_wait_at=start;
  /* The application either computes, sleeps, or blocks on an unrelated
   * condition. There is no message pump, GUI API, timer callback or flush. */
  if(!strcmp(hm9_r4_case,"r4-compute")) {
    while((DWORD)(hm9_r4_ticks()-start)<110) __builtin_ia32_pause();
  } else {struct timespec t={.tv_nsec=110000000};CHECK(!nanosleep(&t,0));}
  hm9_r4_snapshot(0);
  if(!strcmp(hm9_r4_case,"r4-compute")) {
    while((DWORD)(hm9_r4_ticks()-start)<350) __builtin_ia32_pause();
  } else if(!strcmp(hm9_r4_case,"r4-wait")) {
    pthread_mutex_t mutex=PTHREAD_MUTEX_INITIALIZER;pthread_cond_t cond=PTHREAD_COND_INITIALIZER;
    struct timespec at;CHECK(!clock_gettime(CLOCK_REALTIME,&at));at.tv_nsec+=240000000;
    if(at.tv_nsec>=1000000000){at.tv_sec++;at.tv_nsec-=1000000000;}
    CHECK(!pthread_mutex_lock(&mutex));CHECK(pthread_cond_timedwait(&cond,&mutex,&at)==110);
    CHECK(!pthread_mutex_unlock(&mutex));CHECK(!pthread_cond_destroy(&cond));CHECK(!pthread_mutex_destroy(&mutex));
  } else {struct timespec t={.tv_nsec=240000000};CHECK(!nanosleep(&t,0));}
  hm9_r4_snapshot(1);
  CHECK(hm9_r4_started);
}
static LRESULT W32API hm9_r4_proc(HWND h,UINT m,WPARAM wp,LPARAM lp) {
  if(m==WM_ERASEBKGND)return 1;
  if(m==WM_PAINT) {
    PAINTSTRUCT ps;HDC dc=BeginPaint(h,&ps);CHECK(dc);
    if(!strcmp(hm9_r4_case,"r4-startup")) {
      gm_fill(dc,(RECT){0,0,50,100},0x204080);
      struct timespec delay={.tv_nsec=10000000};CHECK(!nanosleep(&delay,0));
      gm_fill(dc,(RECT){50,0,100,100},0x204080);
    } else gm_fill(dc,(RECT){0,0,100,100},0x204080);
    BOOL open=!strcmp(hm9_r4_case,"r4-open");
    if(!open)CHECK(EndPaint(h,&ps));
    if(hm9_r4_stall && strcmp(hm9_r4_case,"r4-batch-complete")) {
      hm9_r4_stall=0;
      if(hm9_r4_nested)CHECK(u32_window(h)->paint_show_pending);
      hm9_r4_wait();
    }
    if(open)CHECK(EndPaint(h,&ps));
    return 0;
  }
  if(m==WM_WINDOWPOSCHANGED && hm9_r4_stall && !strcmp(hm9_r4_case,"r4-batch-complete")) {
    CHECK(UpdateWindow(h));CHECK(u32_window(h)->paint_batch_depth);
    hm9_r4_stall=0;hm9_r4_wait();return 0;
  }
  if(m==WM_WINDOWPOSCHANGED && hm9_r4_nested) {CHECK(UpdateWindow(h));return 0;}
  return DefWindowProcA(h,m,wp,lp);
}
static void hm9_r4_place(const struct ciuki_message *m,BOOL after) {
  if(!after && m->data[1]==DESK_DAMAGE && desk_get32(m->data+8)==u32_window(hm9_root)->wire) {
    CHECK(hm6_r11_pixel(hm9_root,5,5)==0x204080);
    CHECK(hm6_r11_pixel(hm9_root,75,5)==0x204080);
    DWORD now=hm9_r4_ticks();
    __atomic_store_n(&hm9_r4_published,now ? now : 1,__ATOMIC_RELEASE);
    printf("TRACE fx-hlmenu9 %s present_after_wait_ms=%u\n",hm9_r4_case,now-hm9_r4_wait_at);
  }
  if(!strstr(hm9_r4_case,"nested"))return;
  if(after || hm9_r4_nested || m->data[1]!=DESK_V3_PLACE)return;
  hm9_r4_nested=1;ShowWindow(hm9_root,0);ShowWindow(hm9_root,5);
}
static void *hm9_r4_log_peer(void *arg) {
  (void)arg;CHECK(u32_try_lock());CHECK(hm9_gdi_try());u32_unlock(0);return 0;
}
static void hm9_r4_output(const char *line) {
  if(!strstr(line,"[gdi32]") && !strstr(line,"r4 copied") && !strstr(line,"[win32] window "))return;
  CHECK(!hm9_gdi_owned());CHECK(__atomic_load_n(&u32_lock_owner,__ATOMIC_ACQUIRE)!=u32_tid());
  pthread_t peer;CHECK(!pthread_create(&peer,0,hm9_r4_log_peer,0));CHECK(!pthread_join(peer,0));
  hm9_r4_outputs++;SetLastError(999);
}
static void test_hlmenu9_r4(const char *which) {
  hm9_r4_case=which;hm9_r3_case=which;
  host_modules=real_gdi=1;host_help=1;u32_gdi=0;u32_gdi_ensure();
  gm_brush=host_gdi_proc("CreateSolidBrush");gm_delete=host_gdi_proc("DeleteObject");
  struct u32_backend saved=u32_backend;u32_backend.tid=hm9_r4_tid;
  hm9_r4_saved_call=u32_backend.call;u32_backend.call=hm9_r4_call;
  WNDCLASSA wc={.lpfnWndProc=hm9_r4_proc,.lpszClassName="hlmenu9 independent"};CHECK(RegisterClassA(&wc));
  hm9_root=CreateWindowExA(0,wc.lpszClassName,"",WS_POPUP,0,0,100,100,0,0,0,0);CHECK(hm9_root);
  if(strstr(which,"gdi")) {
    hm9_kernel_observe(hm9_r4_output);hm9_line_hook=hm9_r4_output;
    if(strstr(which,"unbound")) {
      void(W32API *hook)(BOOL(W32API *)(const char *,const char *))=host_gdi_proc("w32_gdi_diagnostic_hook");
      CHECK(hook);hook(0);
    }
    CHECK(__atomic_load_n(&u32_lock_owner,__ATOMIC_ACQUIRE)!=u32_tid());
    hm9_gdi_enter();CHECK(hm9_gdi_owned());
    UINT starts=pacing_starts;
    BOOL control=strstr(which,"start")!=0;
    if(control) {
      /* Older GDI has no queue. Its negative control must reach the
       * missed startup, rather than fail on the absent private export. */
      for(UINT i=0;i<8;i++)(void)gdi_defer_diagnostic("r4 copied control pressure",0);
      u32_lock();u32_presentation_arm(200);u32_unlock(0);
      u32_lock(); /* reacquire USER before GDI releases its control work */
    } else if(strstr(which,"conversion") || strstr(which,"unbound") || strstr(which,"lookup")) {
      int path=gdi_conversion_begin(0);ui_kernel_pause(1100);gdi_conversion_end(&path);
    } else if(strstr(which,"slow")) {
      hm9_gdi_slow();ui_kernel_pause(1100);hm9_gdi_slow();
    } else {
      /* USER release under a still-held GDI transaction, typed and text
       * snapshots, recursion, overflow, and reverse release ordering. */
      u32_lock();u32_ui_log(u32_window(hm9_root),CIUKI_W32_UI_SHOW,0,0,"copied");
      for(UINT i=0;i<12;i++) {char line[32];snprintf(line,sizeof(line),"r4 copied %u",i);u32_debug_line(line);}
      u32_unlock(0);
    }
    CHECK(!hm9_r4_outputs);
    hm9_gdi_enter();hm9_gdi_leave();CHECK(!hm9_r4_outputs);
    if(strstr(which,"lookup")) {hm9_gdi_lookup();CHECK(hm9_r4_outputs==1 && hm9_gdi_owned());}
    SetLastError(123);hm9_gdi_leave();
    if(control) {
      CHECK(!hm9_r4_outputs && pacing_starts==starts);
      u32_unlock(0);CHECK(pacing_starts==starts+1 && hm9_r4_priorities==1);
      CHECK(hm9_r4_outputs==8);
    }
    CHECK(hm9_r4_outputs && GetLastError()==123);
    CHECK(hm9_r4_outputs<=10);
  } else {
    u32_backend.ticks=hm9_r4_ticks;u32_backend.pause=hm9_r4_pause;
    hm9_r4_enabled=1;hm9_r4_stall=1;
    if(!strcmp(which,"r4-startup")) {
      /* The real RPC pump runs for the logged 1152 ms before placement
       * installs its initial update tree. This time belongs to placement,
       * not to a painting callback's following 200 ms deadline. */
      desk_stall_op=DESK_V3_PLACE;hm9_r4_reply_at=hm9_r4_ticks()+1152;
    }
    if(!strcmp(which,"r4-paced")) {
      hm9_r4_stall=0;ShowWindow(hm9_root,5);CHECK(UpdateWindow(hm9_root));
      CHECK(DestroyWindow(hm9_root));
      hm9_root=CreateWindowExA(0,wc.lpszClassName,"",WS_POPUP,0,0,100,100,0,0,0,0);CHECK(hm9_root);
      hm9_r4_stall=1;
    }
    hm9_r4_before=sent_count(DESK_DAMAGE);
    desk_reply_hook=hm9_r4_place;
    if(strstr(which,"nested")) {
      ShowWindow(hm9_root,5);
      CHECK(hm9_r4_nested && !hm9_r4_stall);
    } else if(strstr(which,"batch")) {
      HANDLE list=BeginDeferWindowPos(1);CHECK(list);
      list=DeferWindowPos(list,hm9_root,0,0,0,100,100,SWP_SHOWWINDOW|SWP_NOACTIVATE|SWP_NOZORDER);
      CHECK(list && EndDeferWindowPos(list) && !hm9_r4_stall);
    } else {
      ShowWindow(hm9_root,5);CHECK(UpdateWindow(hm9_root));CHECK(!hm9_r4_stall);
      if(!strcmp(which,"r4-rearm")) {
        /* The first job is now idle. A new top-level lifetime must wake
         * that same worker, not rely on its creation or an idle poll. */
        CHECK(DestroyWindow(hm9_root));
        hm9_root=CreateWindowExA(0,wc.lpszClassName,"",WS_POPUP,0,0,100,100,0,0,0,0);CHECK(hm9_root);
        __atomic_store_n(&hm9_r4_published,0,__ATOMIC_RELEASE);
        hm9_r4_before=sent_count(DESK_DAMAGE);hm9_r4_stall=1;
        ShowWindow(hm9_root,5);CHECK(UpdateWindow(hm9_root));CHECK(!hm9_r4_stall);
      }
    }
    desk_reply_hook=0;
    __atomic_store_n(&hm9_r4_quit,1,__ATOMIC_SEQ_CST);
    volatile DWORD *word=__atomic_load_n(&hm9_r4_word,__ATOMIC_SEQ_CST);CHECK(word);
    __atomic_add_fetch(word,1,__ATOMIC_SEQ_CST);
    syscall(SYS_futex,word,FUTEX_WAKE_PRIVATE,1,0,0,0);
    CHECK(!pthread_join(hm9_r4_thread,0));CHECK(!munmap(hm9_r4_stack,2u<<20));hm9_r4_enabled=0;
    CHECK(hm9_r4_priorities==1);
  }
  hm9_line_hook=0;hm9_kernel_observe(0);
  CHECK(DestroyWindow(hm9_root));u32_backend=saved;
  printf("PASS fx-hlmenu9 %s\n",which);
}
