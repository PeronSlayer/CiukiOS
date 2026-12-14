/* fx-q3fps30: a thread alone in its input group reads and updates its input
 * state in the process. Trial package upd13f, Quake III under the exclusive
 * display lease: 98 % of the messages the desktop received from the game were
 * DESK_V3_THREAD_INPUT (58 a second on average, 116 in play), two for every
 * key message (GET, SET KEYS), each one a desktop turn of about 2 ms. */
static void q30_key(HWND h,UINT scan,UINT down) {
  input_event(u32_window(h),CIUKI_INPUT_KEY,scan,down);
  MSG m;
  for(unsigned k=0;k<32 && PeekMessageA(&m,0,0,0,PM_REMOVE);k++){TranslateMessage(&m);DispatchMessageA(&m);}
}
static void test_q3fps30_private_input(void) {
  wg_input_server=calloc(1,sizeof(*wg_input_server));CHECK(wg_input_server);
  peer=2;ui_kernel_schedule(wg2_schedule);
  for(UINT i=0;i<U32_THREADS;i++){struct u32_thread *t=u32_thread_slot(i);if(t)t->input_attempted=t->input_registered=t->input_private=0;}
  WNDCLASSA cls={.lpfnWndProc=wg2_input_window,.lpszClassName="q3fps30 input"};CHECK(RegisterClassA(&cls));
  ui_kernel_switch(0);DWORD first=ui_kernel_tid();(void)GetFocus();
  HWND a=CreateWindowExA(0,cls.lpszClassName,"game",WS_POPUP|WS_VISIBLE,0,0,40,30,0,0,0,0);CHECK(a);
  UINT activation[2]={1,1};event(u32_window(a),DESK_V3_ACTIVATE,activation,2);wg_pump();
  SetFocus(a);SetActiveWindow(a);
  struct u32_thread *t=u32_existing_thread(first);
  CHECK(t && t->input_registered && t->input_private);
  /* One frame of a game: key messages and input-state reads. */
  unsigned before=wg_input_requests,local=u32_input_local_reads,local_keys=u32_input_local_keys;
  uint8_t keys[256];
  for(unsigned frame=0;frame<64;frame++) {
    q30_key(a,30,1);
    CHECK(GetKeyState('A')<0 && GetFocus()==a && GetActiveWindow()==a && !GetCapture());
    CHECK(GetKeyboardState(keys) && (keys['A']&128));
    q30_key(a,30,0);
    CHECK(GetKeyState('A')>=0 && GetKeyboardState(keys) && !(keys['A']&128));
  }
  unsigned sent=wg_input_requests-before;
  printf("COST fx-q3fps30 thread input: 64 frames (2 key messages, 7 state reads each) sent %u desktop requests "
         "(before: 832), %u reads and %u key updates answered in the process\n",
         sent,u32_input_local_reads-local,u32_input_local_keys-local_keys);
  CHECK(sent==0);
  CHECK(u32_input_local_reads-local>=64*7 && u32_input_local_keys-local_keys>=64*2);
  /* What other threads' routing depends on still reaches the desktop: once. */
  before=wg_input_requests;
  SetCapture(a);CHECK(wg_input_requests==before+1 && GetCapture()==a && wg_input_requests==before+1);
  unsigned q=desk_ti_find(wg_input_server,first);
  CHECK(q<CIUKI_THREAD_MAX && wg_input_server->queue[q].state.capture==U32_PTR(a) &&
        wg_input_server->queue[q].state.focus==U32_PTR(a));
  ReleaseCapture();CHECK(wg_input_requests==before+2 && !wg_input_server->queue[q].state.capture);
  /* A second thread attaches: the record is shared, every read asks again. */
  ui_kernel_switch(2);DWORD second=ui_kernel_tid(),pid=ui_kernel_pid();(void)GetFocus();
  HWND b=CreateWindowExA(0,cls.lpszClassName,"peer",WS_POPUP|WS_VISIBLE,0,0,40,30,0,0,0,0);CHECK(b);
  struct u32_thread *t2=u32_existing_thread(second);CHECK(t2 && t2->input_registered && t2->input_private);
  ui_kernel_switch(0);CHECK(AttachThreadInput(first,second,1));
  CHECK(!t->input_private && !t2->input_private);
  before=wg_input_requests;(void)GetKeyState('A');CHECK(wg_input_requests==before+1);
  memset(keys,0,sizeof(keys));keys['B']=129;CHECK(SetKeyboardState(keys));
  ui_kernel_switch(2);CHECK(GetKeyState('B')==(int16_t)0x8001);
  before=wg_input_requests;q30_key(b,48,0);CHECK(wg_input_requests>before);   /* a shared key update is published */
  ui_kernel_switch(0);CHECK(GetKeyState('B')>=0);
  /* Detached: private again, and the attach/detach reset of the key state arrived. */
  CHECK(AttachThreadInput(first,second,0));
  CHECK(t->input_private && t2->input_private && !GetKeyState('B'));
  before=wg_input_requests;
  q30_key(a,30,1);CHECK(GetKeyState('A')<0 && GetFocus()==a);q30_key(a,30,0);
  CHECK(wg_input_requests==before);
  /* The peer attaches from its side and then leaves: no read is answered
   * from a record the desktop reported as shared, and the first answer after
   * the peer's exit makes the survivor private again. */
  ui_kernel_switch(2);CHECK(AttachThreadInput(second,first,1));
  ui_kernel_switch(0);u32_pump();CHECK(!t->input_private);
  before=wg_input_requests;(void)GetFocus();CHECK(wg_input_requests==before+1);
  /* A request the desktop refuses leaves the record unproven: the next read
   * asks (and that answer proves it again). */
  desk_ti_drop(wg_input_server,pid);   /* the peer exits (this fixture publishes nothing for it) */
  before=wg_input_requests;(void)GetFocus();CHECK(wg_input_requests==before+1 && t->input_private);
  (void)GetFocus();CHECK(wg_input_requests==before+1);
  desk_ti_drop(wg_input_server,ui_kernel_pid());   /* the desktop no longer knows this thread */
  before=wg_input_requests;
  SetCapture(a);CHECK(wg_input_requests==before+1 && !t->input_private);
  (void)GetFocus();CHECK(wg_input_requests==before+2);
  for(UINT i=0;i<U32_THREADS;i++){struct u32_thread *x=u32_thread_slot(i);if(x)x->input_registered=x->input_private=0;}
  free(wg_input_server);wg_input_server=0;
  ReleaseCapture();CHECK(DestroyWindow(a));ui_kernel_switch(2);CHECK(DestroyWindow(b));ui_kernel_switch(0);
  ui_kernel_schedule(0);peer=1;
  puts("PASS fx-q3fps30 USER thread input: a thread alone in its input group reads focus, activation, capture and key state "
       "and applies key messages without a desktop request; capture and focus changes, attached groups, detach, "
       "peer exit and a refused request still go through the desktop");
}
