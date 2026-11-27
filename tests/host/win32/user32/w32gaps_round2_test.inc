/* Two authenticated kernel process identities, production USER transports. */
static void wg2_schedule(void) {
  if(nesting>4)return;
  nesting++;unsigned before=ui_kernel_current();ui_kernel_switch(before==peer ? 0 : peer);
  MSG m;
  for(unsigned n=0;n<16 && PeekMessageA(&m,0,0,0,PM_NOREMOVE) && m.message!=WM_QUIT &&
      PeekMessageA(&m,0,0,0,PM_REMOVE);n++){TranslateMessage(&m);DispatchMessageA(&m);}
  ui_kernel_switch(before);nesting--;
}
static void wg2_pump(void) {
  for(unsigned i=0;i<8;i++) {
    wg2_schedule();MSG m;
    for(unsigned k=0;k<32 && PeekMessageA(&m,0,0,0,PM_REMOVE);k++){TranslateMessage(&m);DispatchMessageA(&m);}
  }
}
static ATOM wg2_atom(const char *s) {
  struct w32r_reply r;CHECK(u32_directory(W32R_ATOM_ADD,0,0,0,0,s,0,0,&r,0,0));return (ATOM)r.key;
}
static void wg2_atom_drop(ATOM a) {
  if(a){struct w32r_reply r;CHECK(u32_directory(W32R_ATOM_DELETE,(HWND)(uintptr_t)a,0,0,0,"",0,0,&r,0,0));}
}
static BOOL wg2_atom_is(ATOM a,const char *s) {
  char name[256];struct w32r_reply r;
  return u32_directory(W32R_ATOM_NAME,(HWND)(uintptr_t)a,0,0,0,"",0,0,&r,name,sizeof(name)) && !strcmp(name,s);
}
static HWND wg2_client;
static UINT wg2_ack,wg2_raw_data,wg2_status=0x8000,wg2_options;
static HANDLE wg2_sent_data;
static void wg2_post(HWND target,HWND sender,UINT m,uintptr_t lo,uintptr_t hi) {
  LPARAM lp=PackDDElParam(m,lo,hi);CHECK(lp || m==0x3e1);CHECK(PostMessageA(target,m,(WPARAM)sender,lp));
}
static void wg2_send_data(HWND server,HWND client,ATOM atom,UINT flags) {
  HANDLE block=0;
  if(!(wg2_options&0x4000) || (flags&0x1000)) {
    block=GlobalAlloc(2,10);CHECK(block);uint8_t *p=GlobalLock(block);
    w32_put16(p,flags|0x2000);w32_put16(p+2,1);memcpy(p+4,"value",6);GlobalUnlock(block);
    if(flags&0x8000)wg2_sent_data=block;
  }
  wg2_post(client,server,0x3e5,(uintptr_t)block,atom);
}
static LRESULT W32API wg2_raw_server(HWND h,UINT m,WPARAM wp,LPARAM lp) {
  if(m==0x3e0) {
    if(!wg2_atom_is((ATOM)((uintptr_t)lp&65535),"WG2RAW"))return 0;
    ATOM a=wg2_atom("WG2RAW"),b=wg2_atom("System");wg2_client=(HWND)wp;
    SendMessageA((HWND)wp,0x3e4,(WPARAM)h,(LPARAM)((DWORD)a|((DWORD)b<<16)));return 0;
  }
  if(m==0x3e1){wg2_post((HWND)wp,h,m,0,0);return 0;}
  if(m>=0x3e2 && m<=0x3e6) {
    uintptr_t lo=0,hi=0;CHECK(UnpackDDElParam(m,lp,&lo,&hi));
    if(m==0x3e6) {
      if(wg2_status==0x8000)wg2_send_data(h,(HWND)wp,(ATOM)hi,0x9000);
      else wg2_post((HWND)wp,h,0x3e4,wg2_status,hi);
    }
    if(m==0x3e2) {
      CHECK(GlobalSize((HANDLE)lo)==4);uint8_t *p=GlobalLock((HANDLE)lo);wg2_options=w32_u16(p);GlobalUnlock((HANDLE)lo);
      if(wg2_status==0x8000)GlobalFree((HANDLE)lo);
      wg2_post((HWND)wp,h,0x3e4,wg2_status,hi);
    }
    if(m==0x3e3)wg2_post((HWND)wp,h,0x3e4,0x8000,hi);
    if(m==0x3e4) {
      wg2_ack++;
      if(wg2_sent_data && !(lo&0x8000))GlobalFree(wg2_sent_data);
      wg2_sent_data=0;wg2_atom_drop((ATOM)hi);
    }
    FreeDDElParam(m,lp);return 0;
  }
  return DefWindowProcA(h,m,wp,lp);
}
static LRESULT W32API wg2_raw_client(HWND h,UINT m,WPARAM wp,LPARAM lp) {
  if(m==0x3e4) {
    uintptr_t lo=0,hi=0;CHECK(UnpackDDElParam(m,lp,&lo,&hi));
    wg2_ack++;wg2_status=(UINT)lo;
    if(lo>=0xc000 && hi>=0xc000){wg2_atom_drop((ATOM)lo);wg2_atom_drop((ATOM)hi);}
    else wg2_atom_drop((ATOM)hi);
    FreeDDElParam(m,lp);return 0;
  }
  if(m==0x3e5) {
    uintptr_t lo=0,hi=0;CHECK(UnpackDDElParam(m,lp,&lo,&hi));
    UINT flags=0;
    if(lo) {
      uint8_t *p=GlobalLock((HANDLE)lo);CHECK(GlobalSize((HANDLE)lo)==10 && !memcmp(p+4,"value",6));
      flags=w32_u16(p);GlobalUnlock((HANDLE)lo);
      if(flags&0x2000)GlobalFree((HANDLE)lo);
    }
    wg2_raw_data++;
    if(flags&0x8000)wg2_post((HWND)wp,h,0x3e4,0x8000,hi);else wg2_atom_drop((ATOM)hi);
    FreeDDElParam(m,lp);return 0;
  }
  if(m==0x3e1)return 0;
  return DefWindowProcA(h,m,wp,lp);
}
static void test_w32gaps_round2_raw(void) {
  ui_kernel_switch(2);
  WNDCLASSA cls={.lpfnWndProc=wg2_raw_server,.lpszClassName="WG2 raw server"};CHECK(RegisterClassA(&cls));
  HWND raw=CreateWindowExA(0,cls.lpszClassName,"",WS_POPUP,0,0,1,1,0,0,0,0);CHECK(raw);
  ui_kernel_switch(0);DWORD client=0;CHECK(!DdeInitializeA(&client,wg_callback,0x10,0));
  uintptr_t service=DdeCreateStringHandleA(client,"WG2RAW",1004),topic=DdeCreateStringHandleA(client,"System",1004),item=DdeCreateStringHandleA(client,"Item",1004);
  peer=2;ui_kernel_schedule(wg2_schedule);wg2_status=0x8000;wg2_options=0;wg2_ack=0;
  uintptr_t conv=DdeConnect(client,service,topic,0);CHECK(conv && wg2_client);
  DWORD status=0;uintptr_t data=DdeClientTransaction(0,0,conv,item,1,0x20b0,100,&status);
  if(!data)fprintf(stderr,"WG2 request failed status=%08x dde=%08x\n",status,DdeGetLastError(client));
  char text[8];CHECK(data && DdeGetData(data,text,sizeof(text),0)==6 && !strcmp(text,"value"));CHECK(DdeFreeDataHandle(data));
  wg2_status=0x4000;CHECK(!DdeClientTransaction(0,0,conv,item,1,0x20b0,100,&status) && DdeGetLastError(client)==0x4001);
  wg2_status=0;CHECK(!DdeClientTransaction(0,0,conv,item,1,0x1030,100,&status) && DdeGetLastError(client)==0x4009);
  wg2_status=0x8000;CHECK(DdeClientTransaction(0,0,conv,item,1,0x1038,100,&status));
  unsigned advised=wg_advised;
  CHECK(DdeEnableCallback(client,conv,8));
  ui_kernel_switch(2);wg2_send_data(raw,wg2_client,wg2_atom("Item"),0x8000);ui_kernel_switch(0);wg2_pump();
  CHECK(wg_advised==advised && DdeEnableCallback(client,conv,2));
  CHECK(DdeEnableCallback(client,conv,0));wg2_pump();CHECK(wg_advised==advised+1);
  CHECK(DdeClientTransaction(0,0,conv,item,1,0x8040,100,&status));
  CHECK(DdeClientTransaction(0,0,conv,item,1,0x1034,100,&status));
  ui_kernel_switch(2);wg2_send_data(raw,wg2_client,wg2_atom("Item"),0);ui_kernel_switch(0);wg2_pump();
  CHECK(wg_advised==advised+2);
  DWORD transaction=0;unsigned completed=wg_complete;
  CHECK(DdeClientTransaction(0,0,conv,item,1,0x20b0,0xffffffff,&transaction));wg2_pump();
  CHECK(wg_complete==completed+1 && wg_last_id==transaction);
  CHECK(DdeDisconnect(conv));CHECK(DdeFreeStringHandle(client,service) && DdeFreeStringHandle(client,topic) && DdeFreeStringHandle(client,item) && DdeUninitialize(client));
  ui_kernel_schedule(0);ui_kernel_switch(2);CHECK(DestroyWindow(raw));
  /* Reverse direction: a raw client sends real WM_DDE to DDEML. */
  wg_server=0;CHECK(!DdeInitializeA(&wg_server,wg_callback,0,0));
  service=DdeCreateStringHandleA(wg_server,"WG2ML",1004);CHECK(DdeNameService(wg_server,service,0,1));
  HWND server=FindWindowA("Ciuki DDEML service","WG2ML");CHECK(server);
  ui_kernel_switch(0);cls=(WNDCLASSA){.lpfnWndProc=wg2_raw_client,.lpszClassName="WG2 raw client"};CHECK(RegisterClassA(&cls));
  HWND peer_window=CreateWindowExA(0,cls.lpszClassName,"",WS_POPUP,0,0,1,1,0,0,0,0);CHECK(peer_window);
  peer=2;ui_kernel_schedule(wg2_schedule);ATOM a=wg2_atom("WG2ML"),b=wg2_atom("System");
  SendMessageA(server,0x3e0,(WPARAM)peer_window,(LPARAM)((DWORD)a|((DWORD)b<<16)));wg2_atom_drop(a);wg2_atom_drop(b);
  unsigned received=wg2_raw_data;wg2_post(server,peer_window,0x3e6,1,wg2_atom("Item"));wg2_pump();CHECK(wg2_raw_data==received+1);
  ui_kernel_switch(2);CHECK(DdeEnableCallback(wg_server,0,8));ui_kernel_switch(0);
  HANDLE options=GlobalAlloc(2,4);uint8_t *p=GlobalLock(options);w32_put16(p,0x8000);w32_put16(p+2,1);GlobalUnlock(options);
  unsigned ack=wg2_ack;wg2_post(server,peer_window,0x3e2,(uintptr_t)options,wg2_atom("Item"));wg2_pump();CHECK(wg2_ack==ack);
  ui_kernel_switch(2);CHECK(DdeEnableCallback(wg_server,0,0));
  uintptr_t it=DdeCreateStringHandleA(wg_server,"Item",1004);CHECK(DdePostAdvise(wg_server,0,it));ui_kernel_switch(0);wg2_pump();
  CHECK(wg2_ack==ack+1 && wg2_raw_data==received+2);
  wg2_post(server,peer_window,0x3e3,1,wg2_atom("Item"));wg2_pump();CHECK(wg2_ack==ack+2);
  wg2_post(server,peer_window,0x3e1,0,0);wg2_pump();ui_kernel_schedule(0);
  CHECK(DestroyWindow(peer_window));ui_kernel_switch(2);
  CHECK(DdeFreeStringHandle(wg_server,it) && DdeFreeStringHandle(wg_server,service) && DdeUninitialize(wg_server));wg_server=0;
  ui_kernel_switch(0);peer=1;
  puts("PASS fx-w32gaps Round 2 raw DDE: cross-process raw/DDEML peers, REQUEST, ADVISE/UNADVISE, hot/warm DATA, ACK/busy/NACK, async completion and disabled callbacks");
}
static void wg2_broker_key(DWORD source,const struct ciuki_input_event *event) {
  struct ciuki_user_input_event q;
  CHECK(desk_ti_route(wg_input_server,source,event,&q));
  CHECK(in_tail-in_head<256);struct ciuki_message *m=&incoming[in_tail++%256];
  desk_v3_message(m,DESK_V3_THREAD_EVENT,sizeof(q),0,0,0);memcpy(m->data+16,&q,sizeof(q));
}
static HWND wg2_key_target;
static UINT wg2_keys,wg2_characters;
static void wg2_activation_during_read(const struct ciuki_message *m,BOOL after) {
  if(after && m->data[1]==DESK_V3_THREAD_INPUT && desk_get32(m->data+24)==CIUKI_USER_INPUT_GET) {
    desk_reply_hook=0;
    UINT on[2]={1,1};event(u32_window(wg2_key_target),DESK_V3_ACTIVATE,on,2);
  }
}
static LRESULT W32API wg2_input_window(HWND h,UINT m,WPARAM wp,LPARAM lp) {
  if(h==wg2_key_target && m==WM_KEYDOWN && wp=='A')wg2_keys++;
  if(h==wg2_key_target && m==WM_CHAR && wp=='a')wg2_characters++;
  return DefWindowProcA(h,m,wp,lp);
}
static void test_w32gaps_round2_input(void) {
  wg_input_server=calloc(1,sizeof(*wg_input_server));CHECK(wg_input_server);
  peer=2;ui_kernel_schedule(wg2_schedule);
  for(UINT i=0;i<U32_THREADS;i++){struct u32_thread *t=u32_thread_slot(i);if(t)t->input_attempted=t->input_registered=0;}
  WNDCLASSA cls={.lpfnWndProc=wg2_input_window,.lpszClassName="w32gaps cross"};CHECK(RegisterClassA(&cls));
  ui_kernel_switch(0);DWORD first=ui_kernel_tid();(void)GetFocus();
  HWND a=CreateWindowExA(0,cls.lpszClassName,"cross a",WS_POPUP|WS_VISIBLE,0,0,40,30,0,0,0,0);CHECK(a);
  ui_kernel_switch(2);DWORD second=ui_kernel_tid(),pid=ui_kernel_pid();(void)GetFocus();
  HWND b=CreateWindowExA(0,cls.lpszClassName,"cross b",WS_POPUP|WS_VISIBLE,0,0,40,30,0,0,0,0);CHECK(b);
  UINT activation[2]={1,1};event(u32_window(b),DESK_V3_ACTIVATE,activation,2);wg_pump();
  SetFocus(b);SetActiveWindow(b);SetCapture(b);
  ui_kernel_switch(0);CHECK(AttachThreadInput(first,second,1));
  CHECK(GetFocus()==b && GetActiveWindow()==b && GetCapture()==b);
  uint8_t keys[256]={0};keys['A']=129;CHECK(SetKeyboardState(keys));
  ui_kernel_switch(2);CHECK(GetKeyState('A')==(int16_t)0x8001 && GetFocus()==b);
  ui_kernel_switch(0);memset(keys,0,sizeof(keys));CHECK(SetKeyboardState(keys));wg2_key_target=a;
  CHECK(!desk_reply_hook);desk_reply_hook=wg2_activation_during_read;
  CHECK(GetKeyboardState(keys) && !desk_reply_hook && GetActiveWindow()==a && GetFocus()==a);
  ui_kernel_switch(2);u32_pump();
  struct ciuki_input_event key={.type=CIUKI_INPUT_KEY,.code=30,.value=1};
  wg2_broker_key(second,&key);
  key=(struct ciuki_input_event){.type=CIUKI_INPUT_TEXT,.code='a'};wg2_broker_key(second,&key);
  ui_kernel_switch(0);wg2_pump();CHECK(wg2_keys==1 && wg2_characters==1 && GetKeyState('A')<0);
  ui_kernel_switch(2);CHECK(GetKeyState('A')<0);
  key=(struct ciuki_input_event){.type=CIUKI_INPUT_KEY,.code=30,.value=0};wg2_broker_key(second,&key);
  ui_kernel_switch(0);wg2_pump();CHECK(!GetKeyState('A'));SetFocus(b);
  ui_kernel_switch(2);event(u32_window(b),DESK_V3_ACTIVATE,activation,2);wg_pump();ui_kernel_switch(0);
  ui_kernel_switch(0);CHECK(AttachThreadInput(first,second,0));
  CHECK(!GetFocus() && !GetActiveWindow() && !GetCapture() && !GetKeyState('A'));
  CHECK(AttachThreadInput(second,first,1));CHECK(GetFocus()==b);desk_ti_drop(wg_input_server,pid);
  CHECK(!GetFocus() && !GetActiveWindow() && !GetCapture());
  for(UINT i=0;i<U32_THREADS;i++){struct u32_thread *t=u32_thread_slot(i);if(t)t->input_registered=0;}
  free(wg_input_server);wg_input_server=0;
  CHECK(DestroyWindow(a));ui_kernel_switch(2);ReleaseCapture();CHECK(DestroyWindow(b));ui_kernel_switch(0);
  ui_kernel_schedule(0);peer=1;
  puts("PASS fx-w32gaps Round 2 USER cross-process attachment: shared focus/activation/capture/keys, native key/text delivery, detach and peer exit");
}
