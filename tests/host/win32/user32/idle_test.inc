/* Production USER + kernel queues, with deterministic scheduler event times. */
static UINT idle_marks, idle_advance, idle_services, idle_noise, idle_probe_wait;
static BOOL idle_ping_armed;
static int32_t idle_backend_call(void *record, DWORD bytes) {
  struct ciuki_w32_header *header=record;
  if(header->operation==W32_WAIT) {
    struct ciuki_w32_wait_args *a=record;
    if(idle_ping_armed && a->timeout && (a->reserved&W32_WAIT_SERVICES)) {
      idle_ping_armed=0;ui_kernel_pause(10);
      for(UINT i=0;i<2;i++) {
        struct u32_window *w=u32_window(windows[i]);
        CHECK(w && w->wire && in_tail-in_head<256);
        struct ciuki_message *m=&incoming[in_tail++%256];
        desk_v3_message(m,DESK_PING,4,0,w->wire,w->generation);
        desk_put32(m->data+16,0xacc100+i);
      }
      a->result=W32_WAIT_SERVICE;return 0;
    }
    if(idle_probe_wait){idle_probe_wait=0;CHECK(a->timeout==0);}
    if(idle_noise && (a->reserved&(W32_WAIT_SERVICES|W32_WAIT_SESSION))) {
      CHECK(++idle_services<32); /* turn a regression spin into a bounded failure */
      ui_kernel_pause(1);a->result=W32_WAIT_SERVICE;return 0;
    }
  }
  int32_t status=ui_kernel_call(record,bytes);
  if(header->operation==W32_MESSAGE &&
     ((struct ciuki_w32_message_args *)record)->action==W32_MSG_MARK &&
     !((struct ciuki_w32_message_args *)record)->tid &&
     ((struct ciuki_w32_message_args *)record)->message.wparam==(QS_PAINT|QS_TIMER) &&
     idle_marks && !--idle_marks) {
    ui_kernel_pause(idle_advance);idle_probe_wait=1;
  }
  if(header->operation==W32_WAIT &&
     ((struct ciuki_w32_wait_args *)record)->result==W32_WAIT_SERVICE)
    CHECK(++idle_services<32);
  return status;
}
static UINT idle_pongs(UINT from,UINT which) {
  struct u32_window *w=u32_window(windows[which]);UINT count=0;
  for(UINT i=from;i<outgoing_count;i++) {
    struct ciuki_message *m=&outgoing[i];
    if(m->data[1]==DESK_PONG && desk_get32(m->data+8)==w->wire) {
      CHECK(desk_get32(m->data+12)==w->generation && desk_get32(m->data+16)==0xacc100+which);
      count++;
    }
  }
  return count;
}
static void test_idle_desktop_ping(void) {
  discard();UINT from=outgoing_count;DWORD start=ui_kernel_ticks();uint64_t deadline;
  u32_backend.call=idle_backend_call;idle_ping_armed=1;
  /* The transport adapter supplies one desktop wake. USER's actual parser,
   * owner-thread deferral and the kernel application wait remain production. */
  ui_kernel_idle_begin(UINT32_MAX);
  CHECK(MsgWaitForMultipleObjectsEx(0,0,6000,QS_ALLINPUT,MWMO_INPUTAVAILABLE)==W32_WAIT_TIMEOUT);
  CHECK(ui_kernel_idle_end(&deadline)==1 && deadline==start+6000);
  CHECK(ui_kernel_ticks()==start+6000 && !idle_ping_armed);
  CHECK(idle_pongs(from,0)==1 && idle_pongs(from,1)==0);
  ui_kernel_switch(1);MSG m;(void)PeekMessageA(&m,0,0,0,PM_NOREMOVE);
  CHECK(idle_pongs(from,1)==1);ui_kernel_switch(0);
  u32_backend.call=ui_kernel_call;discard();
  puts("TRACE fx-acc-q3hung idle PING: owner replies, foreign thread defers, application timeout=6000 ms");
}
static void test_creating_window_ping(void) {
  discard();UINT from=outgoing_count;
  struct u32_window *w=u32_window(windows[0]);CHECK(w && w->wire);
  UINT ping=0xacc100;
  w->creating=1;event(w,DESK_PING,&ping,1);
  MSG m;(void)PeekMessageA(&m,0,0,0,PM_NOREMOVE);
  /* The actual owner thread just retrieved messages, even while its
   * CreateWindow operation is waiting for another desktop round trip. */
  CHECK(idle_pongs(from,0)==1 && !w->ping && !u32_thread()->event_count);
  /* A foreign receiver queues a CONFIGURE ahead of another PING. Only the
   * owner may acknowledge it, including while CONFIGURE remains deferred. */
  UINT configure[]={w->surface.width,w->surface.height,(UINT)w->serial+1,9,0,32,0,0};
  event(w,DESK_CONFIGURE,configure,8);event(w,DESK_PING,&ping,1);
  from=outgoing_count;
  ui_kernel_switch(1);u32_pump();ui_kernel_switch(0);
  CHECK(!idle_pongs(from,0) && u32_thread()->event_count==2);
  (void)PeekMessageA(&m,0,0,0,PM_NOREMOVE);
  CHECK(idle_pongs(from,0)==1 && u32_thread()->event_count==1);
  w->creating=0;u32_pump();discard();
  puts("TRACE fx-acc2-q3 creating window: owning PeekMessage acknowledges its PING");
}
static void test_idle_timer_race(void) {
  discard();
  u32_backend.call=idle_backend_call;
  /* fx-q3msg: the probe advances the clock at the first MARK call, so this
   * race runs with every call made (no queue status page). With the page a
   * MARK that changes no bit is skipped, and the due-timer MARK after it is
   * still made (user32_test.c test_queue_status: a due timer). */
  const volatile struct ciuki_w32_queue_status *(*page)(void)=u32_backend.queue_status;
  u32_backend.queue_status=0;
  const UINT periods[]={10,55,1000};
  for(UINT i=0;i<3;i++) {
    MSG m;uint64_t deadline;DWORD start=ui_kernel_ticks();
    CHECK(SetTimer(windows[0],91,periods[i],0)==91);
    CHECK(!PeekMessageA(&m,0,0,0,PM_REMOVE));
    /* Reach the timer deadline just after the wait publishes an empty queue,
     * in the same wait path used by GetMessage. */
    idle_marks=1;idle_advance=periods[i];
    ui_kernel_idle_begin(UINT32_MAX);
    CHECK(MsgWaitForMultipleObjectsEx(0,0,W32_INFINITE,QS_ALLINPUT,MWMO_INPUTAVAILABLE)==0);
    CHECK(!idle_marks && ui_kernel_ticks()==start+periods[i]);
    CHECK(ui_kernel_idle_end(&deadline)==0); /* never enroll, especially INFINITE */
    CHECK(PeekMessageA(&m,0,0,0,PM_REMOVE) && m.message==WM_TIMER && m.wParam==91);
    CHECK(KillTimer(windows[0],91));
  }
  u32_backend.call=ui_kernel_call;u32_backend.queue_status=page;
  puts("TRACE fx-w32idle-r2 timer publication race: 10/55/1000 ms, no sleep");
}
static struct w32r_reply idle_session_call(UINT action, const DWORD *order, DWORD bytes) {
  struct {struct w32r_request r;char empty[2];uint8_t data[8];} request={
    .r={.version=1,.op=W32R_ENDSESSION,.index=action,.path_bytes=1,.name_bytes=1,
        .flags=action==W32R_SESSION_BEGIN ? W32R_SESSION_HOLD : 0,.data_bytes=bytes}};
  /* Wire tails have no C struct padding. */
  if(bytes)memcpy((char *)&request+sizeof(request.r)+2,order,bytes);
  struct w32r_reply reply;DWORD used;
  CHECK(!w32r_exchange(&request,sizeof(request.r)+2+bytes,&reply,sizeof(reply),&used));
  CHECK(used==sizeof(reply) && !reply.error);
  return reply;
}
static unsigned idle_callbacks, idle_notifications;
static WNDPROC idle_previous_proc;
static void idle_notify_once(uint32_t pid,uint32_t tid) {
  idle_notifications++;ui_kernel_session_notify(pid,tid);
}
static LRESULT W32API idle_session_proc(HWND h,UINT m,WPARAM wp,LPARAM lp) {
  if(m!=0x11 /* WM_QUERYENDSESSION */)return CallWindowProcA(idle_previous_proc,h,m,wp,lp);
  CHECK(++idle_callbacks==1 && u32_thread()->session_active);
  /* A notification published late by the server, after the first latch was
   * consumed, must be drained by this nested loop without recursive dispatch. */
  ui_kernel_session_notify(ui_kernel_pid(),ui_kernel_tid());
  DWORD start=ui_kernel_ticks();uint64_t deadline;
  ui_kernel_idle_begin(UINT32_MAX);
  CHECK(MsgWaitForMultipleObjects(0,0,0,30,QS_ALLINPUT)==W32_WAIT_TIMEOUT);
  CHECK(ui_kernel_idle_end(&deadline)==1 && deadline==start+30);
  CHECK(ui_kernel_ticks()==start+30 && idle_callbacks==1);
  return 1;
}
static void test_idle_nested_session(void) {
  discard();
  uint32_t writer=server.compat_writer_pid;server.compat_writer_pid=ui_kernel_pid();
  CHECK(!wr_tick(&server,ui_kernel_ticks()) && !wr_client_join(&server,ui_kernel_pid()));
  server.session_notify=idle_notify_once;idle_notifications=idle_callbacks=idle_services=0;
  idle_previous_proc=(WNDPROC)(uintptr_t)SetWindowLongA(windows[0],GWL_WNDPROC,(intptr_t)idle_session_proc);
  DWORD order[]={U32_PTR(windows[0]),ui_kernel_pid()};
  idle_session_call(W32R_SESSION_BEGIN,order,sizeof(order));
  CHECK(idle_notifications==1);
  wr_session_wake(&server);wr_session_wake(&server);
  unsigned pending_notifications=idle_notifications;
  u32_backend.call=idle_backend_call;
  u32_session_pump();
  CHECK(idle_callbacks==1 && !u32_thread()->session_active);
  CHECK(pending_notifications==1); /* dispatch and loop tails signal once */
  idle_session_call(W32R_SESSION_RESET,0,0);
  /* Drain any notification of the next window on the other owning thread. */
  ui_kernel_switch(1);u32_session_pump();ui_kernel_switch(0);u32_session_pump();
  SetWindowLongA(windows[0],GWL_WNDPROC,(intptr_t)idle_previous_proc);
  server.compat_writer_pid=writer;server.session_notify=ui_kernel_session_notify;
  u32_backend.call=ui_kernel_call;
  puts("TRACE fx-w32idle-r2 nested session duplicate consumed, callback once, timeout=30 ms");
}
static void test_idle_service_retries(void) {
  discard();u32_backend.call=idle_backend_call;idle_noise=1;idle_services=0;
  DWORD start=ui_kernel_ticks();
  CHECK(MsgWaitForMultipleObjectsEx(0,0,7,QS_ALLINPUT,MWMO_INPUTAVAILABLE)==W32_WAIT_TIMEOUT);
  CHECK(ui_kernel_ticks()==start+7 && idle_services==7);
  idle_services=0;
  CHECK(PostMessageA(windows[0],WM_USER+91,0,0));
  CHECK(MsgWaitForMultipleObjectsEx(0,0,7,QS_ALLINPUT,MWMO_INPUTAVAILABLE)==0);
  CHECK(idle_services==1);
  MSG m;CHECK(PeekMessageA(&m,0,0,0,PM_REMOVE) && m.message==WM_USER+91);
  idle_noise=0;u32_backend.call=ui_kernel_call;
  puts("TRACE fx-w32idle-r2 repeated internal wakes: queue checked, finite timeout=7 ms");
}
static DWORD idle_arrival;
static unsigned idle_kind;
static void idle_deliver(void) {
  if ((int32_t)(ui_kernel_ticks()-idle_arrival)<0) return;
  ui_kernel_schedule(0);
  ui_kernel_switch(1);
  if (idle_kind==0) CHECK(PostMessageA(windows[0],WM_USER+90,7,8));
  else if (idle_kind==1) {
    ui_kernel_schedule(schedule_peer);
    CHECK(SendMessageA(windows[0],WM_USER+7,0,0)==0x103);
    ui_kernel_schedule(0);
  } else if(idle_kind==2) CHECK(InvalidateRect(windows[0],0,0));
  else ui_kernel_session_notify(ui_kernel_pid(),GetWindowThreadProcessId(windows[0],0));
  ui_kernel_switch(0);
}
static void test_idle_wait(void) {
  discard();
  UINT polls=session_polls, requests=exchanges;
  DWORD start=ui_kernel_ticks();uint64_t deadline;
  ui_kernel_idle_begin(UINT32_MAX);
  CHECK(MsgWaitForMultipleObjectsEx(0,0,1000,QS_ALLINPUT,MWMO_INPUTAVAILABLE)==W32_WAIT_TIMEOUT);
  CHECK(ui_kernel_idle_end(&deadline)==1 && deadline==start+1000);
  CHECK(session_polls==polls && exchanges==requests && ui_kernel_ticks()==start+1000);
  printf("TRACE fx-w32idle idle requests=0 elapsed_ms=1000 wait_enrollments=1\n");
  const UINT periods[]={10,55,1000};
  for (UINT i=0;i<3;i++) {
    MSG m;start=ui_kernel_ticks();
    CHECK(SetTimer(windows[0],90,periods[i],0)==90);
    ui_kernel_idle_begin(UINT32_MAX);
    CHECK(GetMessageA(&m,0,0,0) && m.message==WM_TIMER && m.wParam==90);
    CHECK(ui_kernel_idle_end(&deadline)==1 && deadline==start+periods[i]);
    CHECK(ui_kernel_ticks()-start==periods[i]);
    CHECK(KillTimer(windows[0],90));
    printf("TRACE fx-w32idle timer=%u latency_ms=0 wait_enrollments=1\n",periods[i]);
  }
  for (idle_kind=0;idle_kind<3;idle_kind++) {
    MSG m;discard();start=ui_kernel_ticks();idle_arrival=start+77;
    ui_kernel_idle_begin(77);ui_kernel_schedule(idle_deliver);
    CHECK(WaitMessage());
    CHECK(ui_kernel_idle_end(&deadline)==1 && deadline==UINT64_MAX);
    CHECK(ui_kernel_ticks()-idle_arrival<=1);
    if (!idle_kind) CHECK(PeekMessageA(&m,0,0,0,PM_REMOVE) && m.message==WM_USER+90);
    if (idle_kind==2) { CHECK(PeekMessageA(&m,0,0,0,PM_REMOVE) && m.message==WM_PAINT);ValidateRect(windows[0],0); }
    printf("TRACE fx-w32idle %s latency_ms=%u wait_enrollments=1\n",
           idle_kind==0 ? "PostMessage" : idle_kind==1 ? "SendMessage" : "paint",ui_kernel_ticks()-idle_arrival);
  }
  /* WaitMessage needs new input: an already observed due timer must not
   * turn the race fix into a zero-time retry loop. */
  discard();
  CHECK(SetTimer(windows[0],92,10,0)==92);ui_kernel_pause(10);
  CHECK(GetQueueStatus(QS_TIMER)&(QS_TIMER<<16));
  idle_kind=0;idle_arrival=ui_kernel_ticks()+77;
  ui_kernel_idle_begin(77);ui_kernel_schedule(idle_deliver);
  CHECK(WaitMessage());
  CHECK(ui_kernel_idle_end(&deadline)==1 && deadline==UINT64_MAX);
  CHECK(ui_kernel_ticks()==idle_arrival && KillTimer(windows[0],92));
  puts("TRACE fx-w32idle-r2 observed due timer: waits for new input, no spin");
  /* The lost desktop channel must not suppress session notifications or
   * turn its persistent hangup into an application-visible wake/spin. */
  discard();
  BOOL disconnected=u32_desktop.disconnected;u32_desktop.disconnected=1;
  idle_kind=3;idle_arrival=ui_kernel_ticks()+77;polls=session_polls;
  ui_kernel_idle_begin(77);ui_kernel_schedule(idle_deliver);
  CHECK(MsgWaitForMultipleObjectsEx(0,0,1000,QS_ALLINPUT,MWMO_INPUTAVAILABLE)==W32_WAIT_TIMEOUT);
  CHECK(ui_kernel_idle_end(&deadline)==2 && session_polls==polls+1);
  u32_desktop.disconnected=disconnected;
  puts("TRACE fx-w32idle disconnected session wake drained, application timeout preserved");
  discard();
}
/* fx-q3ping: a desktop PING that arrives while the window's owning thread
 * waits for messages is answered from that wait, in every USER wait path
 * (GetMessage, MsgWaitForMultipleObjects with a timeout, a PeekMessage and
 * Sleep loop, a modal DialogBox loop) and, for a window of a second thread,
 * by that thread after the first one routed the packet to it. The
 * acc-quake3 63fa5d2f gaps were not this path: the installer thread was
 * blocked in registry round trips (IPCReceive), not in a message wait. */
static HWND qping_target;
static UINT qping_post, qping_serial;
static BOOL qping_armed;
static DWORD qping_wire, qping_generation, qping_sent_tick, qping_pong_tick;
/* The deterministic clock at the PONG: the answer is due in the same turn. */
static void qping_pong_hook(const struct ciuki_message *m, BOOL after_result) {
  if(!after_result && m->data[0]==DESK_V3_VERSION && m->data[1]==DESK_PONG &&
     desk_get32(m->data+8)==qping_wire && desk_get32(m->data+16)==qping_serial)
    qping_pong_tick=ui_kernel_ticks();
}
static void qping_inject(HWND target) {
  struct u32_window *w=u32_window(target);
  CHECK(w && w->wire && in_tail-in_head<256);
  qping_wire=w->wire;qping_generation=w->generation;
  qping_sent_tick=ui_kernel_ticks();qping_pong_tick=0;
  struct ciuki_message *m=&incoming[in_tail++%256];
  desk_v3_message(m,DESK_PING,4,0,w->wire,w->generation);
  desk_put32(m->data+16,++qping_serial);
}
static int32_t qping_backend_call(void *record, DWORD bytes) {
  struct ciuki_w32_header *header=record;
  if(header->operation==W32_WAIT && qping_armed) {
    struct ciuki_w32_wait_args *a=record;
    /* The kernel ends a message wait when the desktop channel has a packet
     * (W32_WAIT_SERVICES, w32_service_ready): model that wake. */
    if(a->timeout && (a->reserved&W32_WAIT_SERVICES)) {
      qping_armed=0;ui_kernel_pause(10);qping_inject(qping_target);
      if(qping_post) CHECK(PostMessageA(qping_target,qping_post,0,0));
      a->result=W32_WAIT_SERVICE;return 0;
    }
  }
  return ui_kernel_call(record,bytes);
}
static UINT qping_pongs(UINT from) {
  UINT count=0;
  for(UINT i=from;i<outgoing_count;i++) {
    const struct ciuki_message *m=&outgoing[i];
    if(m->data[0]==DESK_V3_VERSION && m->data[1]==DESK_PONG && desk_get32(m->data+8)==qping_wire &&
       desk_get32(m->data+12)==qping_generation && desk_get32(m->data+16)==qping_serial) count++;
  }
  return count;
}
static intptr_t W32API qping_dialog_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  (void)wp;(void)lp;
  if(m==WM_INITDIALOG){qping_target=h;qping_post=WM_USER+96;qping_armed=1;return 1;}
  if(m==WM_USER+96){EndDialog(h,5);return 1;}
  return 0;
}
static void test_ping_waits(void) {
  discard();u32_backend.call=qping_backend_call;desk_reply_hook=qping_pong_hook;
  MSG m;UINT from;uint64_t deadline;DWORD start;
  /* GetMessage: the wait ends on the desktop packet, the PONG leaves before
   * GetMessage returns the next application message. */
  from=outgoing_count;qping_target=windows[0];qping_post=WM_USER+95;qping_armed=1;
  CHECK(GetMessageA(&m,0,0,0) && m.message==WM_USER+95 && !qping_armed);
  CHECK(qping_pongs(from)==1 && qping_pong_tick==qping_sent_tick);
  /* MsgWaitForMultipleObjects with a timeout: answered, timeout kept. */
  from=outgoing_count;qping_post=0;qping_armed=1;start=ui_kernel_ticks();
  ui_kernel_idle_begin(UINT32_MAX);
  CHECK(MsgWaitForMultipleObjectsEx(0,0,500,QS_ALLINPUT,MWMO_INPUTAVAILABLE)==W32_WAIT_TIMEOUT);
  CHECK(ui_kernel_idle_end(&deadline)==1 && ui_kernel_ticks()==start+500);
  CHECK(!qping_armed && qping_pongs(from)==1 && qping_pong_tick==qping_sent_tick);
  /* PeekMessage and Sleep: no USER wait at all; the next PeekMessage answers. */
  from=outgoing_count;qping_inject(windows[0]);
  for(UINT i=0;i<3;i++){
    while(PeekMessageA(&m,0,0,0,PM_REMOVE))DispatchMessageA(&m);
    CHECK(qping_pongs(from)==1 && qping_pong_tick==qping_sent_tick);
    ui_kernel_pause(10);   /* the program's Sleep(10) */
  }
  /* A modal DialogBox loop: the dialog's own PING, answered in the loop. */
  from=outgoing_count;
  CHECK(DialogBoxIndirectParamA(0,&prompt_template.t,windows[0],qping_dialog_proc,0)==5);
  CHECK(!qping_armed && qping_pongs(from)==1 && qping_pong_tick==qping_sent_tick);
  /* A window of a second thread: the waiting first thread routes the PING
   * to its owner (QS_POSTMESSAGE mark); the owner answers on entering its
   * message wait, which then keeps its own timeout. The first thread never
   * answers for it. */
  while(PeekMessageA(&m,0,0,0,PM_REMOVE))DispatchMessageA(&m);   /* the dialog's end activated the owner */
  from=outgoing_count;qping_target=windows[1];qping_post=0;qping_armed=1;
  ui_kernel_idle_begin(UINT32_MAX);
  CHECK(MsgWaitForMultipleObjectsEx(0,0,50,QS_ALLINPUT,MWMO_INPUTAVAILABLE)==W32_WAIT_TIMEOUT);
  (void)ui_kernel_idle_end(&deadline);
  CHECK(!qping_armed && qping_pongs(from)==0);
  ui_kernel_switch(1);start=ui_kernel_ticks();
  ui_kernel_idle_begin(UINT32_MAX);
  CHECK(MsgWaitForMultipleObjectsEx(0,0,500,QS_ALLINPUT,MWMO_INPUTAVAILABLE)==W32_WAIT_TIMEOUT);
  (void)ui_kernel_idle_end(&deadline);
  CHECK(ui_kernel_ticks()==start+500 && qping_pongs(from)==1 && qping_pong_tick==start);
  while(PeekMessageA(&m,0,0,0,PM_REMOVE))DispatchMessageA(&m);
  ui_kernel_switch(0);
  u32_backend.call=ui_kernel_call;desk_reply_hook=0;discard();
  puts("TRACE fx-q3ping PING in a message wait: GetMessage, MsgWait timeout=500, PeekMessage+Sleep, DialogBox, second thread answered");
}
/* fx-claude-w32ui: damage painted within the 17 ms pacing window after a
 * published frame is published before the thread blocks in its message
 * wait, not held until the next event. Windows 98 USER/GDI puts the bits of
 * a released DC on screen at once; the pacing only coalesces frames while
 * the thread keeps drawing. The last control of a dialog painted within
 * 17 ms of the first stayed invisible until the pointer moved. */
static UINT damage_at_wait,damage_waits;
static int32_t damage_backend_call(void *record,DWORD bytes) {
  struct ciuki_w32_header *header=record;
  if(header->operation==W32_WAIT && ((struct ciuki_w32_wait_args *)record)->timeout) {
    damage_at_wait=sent_count(DESK_DAMAGE);damage_waits++;
  }
  return ui_kernel_call(record,bytes);
}
/* A second synchronous UpdateWindow must already be on the wire when
 * it returns, even if the caller now computes indefinitely. Keep the
 * original paced damage test with an ordinary drawing DC in that frame. */
static UINT damage_within_frame(UINT first,const RECT *b) {
  ui_kernel_pause(5);
  CHECK(InvalidateRect(windows[0],b,0) && UpdateWindow(windows[0]));
  /* B intersects the child at (5,5) as in test_paint. Its synchronous
   * redraw may share the parent's damage packet or send its own. */
  UINT completed=sent_count(DESK_DAMAGE);
  CHECK(completed==first+1 || completed==first+2);
  HDC dc=GetDC(windows[0]);CHECK(dc);
  CHECK(fill(dc,b,(HBRUSH)1) && ReleaseDC(windows[0],dc));
  CHECK(sent_count(DESK_DAMAGE)==completed);
  return completed;
}
static void test_damage_before_wait(void) {
  discard();u32_flush();ui_kernel_pause(40);
  u32_backend.call=damage_backend_call;damage_waits=0;
  UINT before=sent_count(DESK_DAMAGE);
  RECT a={1,2,4,6},b={10,10,12,12};
  CHECK(InvalidateRect(windows[0],&a,0) && UpdateWindow(windows[0]));
  UINT first=sent_count(DESK_DAMAGE);
  CHECK(first==before+1); /* the pacing window has passed: published at EndPaint */
  first=damage_within_frame(first,&b);
  uint64_t deadline;
  ui_kernel_idle_begin(UINT32_MAX);
  CHECK(MsgWaitForMultipleObjectsEx(0,0,30,QS_ALLINPUT,MWMO_INPUTAVAILABLE)==W32_WAIT_TIMEOUT);
  CHECK(ui_kernel_idle_end(&deadline)==1);
  CHECK(damage_waits>=1 && damage_at_wait==first+1);
  /* The same before a PeekMessage that finds nothing: the thread is idle. */
  ui_kernel_pause(40);
  CHECK(InvalidateRect(windows[0],&a,0) && UpdateWindow(windows[0]));
  UINT again=sent_count(DESK_DAMAGE);
  again=damage_within_frame(again,&b);
  MSG m;
  CHECK(!PeekMessageA(&m,0,0,0,PM_REMOVE) && sent_count(DESK_DAMAGE)==again+1);
  u32_backend.call=ui_kernel_call;discard();
  puts("TRACE fx-claude-w32ui paced damage published before the message wait and an empty PeekMessage");
}
/* fx-claude-w32ui: a placement that changes nothing the directory holds (a
 * move or a resize: the record has no position) sends no W32R_WINDOW_SET;
 * one that changes the style (hide, show) sends one. A window dragged at
 * the desktop (DESK_CONFIGURE per pointer motion) no longer waits for a
 * w32srv round trip per motion. */
static UINT window_sets;
static DWORD counting_rpc(const void *in,DWORD n,void *out,DWORD cap,DWORD *used) {
  const struct w32r_request *r=in;
  if(n>=sizeof(*r) && r->op==W32R_WINDOW_SET) window_sets++;
  return w32r_exchange(in,n,out,cap,used);
}
static void test_placement_directory_traffic(void) {
  discard();
  RECT r;CHECK(GetWindowRect(windows[0],&r) && IsWindowVisible(windows[0]));
  u32_backend.rpc=counting_rpc;window_sets=0;
  CHECK(SetWindowPos(windows[0],0,r.left+8,r.top+8,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE));
  CHECK(SetWindowPos(windows[0],0,0,0,r.right-r.left+8,r.bottom-r.top+8,SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE));
  CHECK(window_sets==0);
  CHECK(SetWindowPos(windows[0],0,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE|SWP_HIDEWINDOW));
  CHECK(window_sets==1);
  CHECK(SetWindowPos(windows[0],0,r.left,r.top,r.right-r.left,r.bottom-r.top,SWP_NOZORDER|SWP_NOACTIVATE|SWP_SHOWWINDOW));
  CHECK(window_sets==2 && IsWindowVisible(windows[0]));
  u32_backend.rpc=w32r_exchange;discard();
  puts("TRACE fx-claude-w32ui placement directory traffic: move/resize 0 W32R_WINDOW_SET, hide 1, show 1");
}
/* fx-claude-w32ui review P2: an unchanged directory record is told apart
 * from a changed one by its bytes, never by a hash alone. The test finds
 * two titles whose records collide under the FNV-1a the first version used
 * (a birthday search over "Document " + 10 characters, about 2^16 hashes)
 * and expects the change between them to reach w32srv. */
static DWORD record_fnv(const struct u32_window *w,const char *title) {
  uint8_t data[sizeof(struct w32r_window)+1021];
  struct w32r_window v={.hwnd=U32_PTR(w->handle),.pid=w->pid,.tid=w->tid,.parent=U32_PTR(w->parent),.class_atom=w->cls->atom,.flags=w->style,.owner=U32_PTR(w->owner)};
  w32_copy(data,&v,sizeof(v));
  UINT n=u32_utf8((char *)data+sizeof(v),1021,title);
  DWORD hash=2166136261u;
  for(UINT i=0;i<sizeof(v)+1+n;i++)hash=(hash^data[i])*16777619u;
  return hash;
}
static void test_record_collision(void) {
  discard();
  struct u32_window *w=u32_window(windows[0]);CHECK(w && IsWindowVisible(windows[0]));
  enum {SLOTS=1u<<18};
  static DWORD seen_hash[SLOTS];static DWORD seen_seed[SLOTS];static uint8_t seen_used[SLOTS];
  memset(seen_used,0,sizeof(seen_used));
  char first[32]="",second[32]="";
  static const char alphabet[]="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789";
  for(DWORD seed=1;seed<4000000u && !first[0];seed++) {
    char title[32];DWORD x=seed*2654435761u;
    memcpy(title,"Document ",9);
    for(UINT i=0;i<10;i++){title[9+i]=alphabet[x%62];x=x/62+seed*(i+7);}
    title[19]=0;
    DWORD h=record_fnv(w,title);
    for(DWORD slot=h&(SLOTS-1);;slot=(slot+1)&(SLOTS-1)) {
      if(!seen_used[slot]){seen_used[slot]=1;seen_hash[slot]=h;seen_seed[slot]=seed;break;}
      if(seen_hash[slot]==h) {
        DWORD y=seen_seed[slot]*2654435761u;
        memcpy(first,"Document ",9);
        for(UINT i=0;i<10;i++){first[9+i]=alphabet[y%62];y=y/62+seen_seed[slot]*(i+7);}
        first[19]=0;memcpy(second,title,20);break;
      }
    }
  }
  CHECK(first[0] && second[0] && strcmp(first,second) && record_fnv(w,first)==record_fnv(w,second));
  u32_backend.rpc=counting_rpc;window_sets=0;
  CHECK(SetWindowTextA(windows[0],first) && window_sets==1);
  CHECK(SetWindowTextA(windows[0],second) && window_sets==2);
  CHECK(SetWindowTextA(windows[0],second) && window_sets==2);
  u32_backend.rpc=w32r_exchange;discard();
  puts("TRACE fx-claude-w32ui directory record compared by bytes: colliding titles both sent, unchanged title not");
}
