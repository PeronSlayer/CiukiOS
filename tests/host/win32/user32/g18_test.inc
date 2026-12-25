/* G18 uses production USER and kernel queues; peer packets are inspected. */
#include <w32/ntdll.h>
extern _Thread_local struct w32_teb *w32_model_teb;
extern BOOL W32API CiukiShellNotify(DWORD,void *,BOOL);
extern BOOL W32API FlashWindow(HWND,BOOL);
static void test_g18_shell(void) {
  struct u32_window *w=u32_window(windows[0]); CHECK(w && w->wire);
  uint8_t a[488]={0};
  w32_put32(a,88); w32_put32(a+4,U32_PTR(w->handle)); w32_put32(a+8,0xfedcba98u);
  w32_put32(a+12,7); w32_put32(a+16,WM_USER+70); w32_put32(a+20,0);
  memcpy(a+24,"Player \x80",9);
  UINT begin=outgoing_count;
  CHECK(CiukiShellNotify(0,a,0)); CHECK(outgoing_count>begin);
  const struct ciuki_message *sent=&outgoing[outgoing_count-1];
  CHECK(sent->data[1]==DESK_V3_TRAY_ICON && sent->fd_count==1);
  CHECK(desk_get32(sent->data+20)==0xfedcba98u && desk_get32(sent->data+28)==WM_USER+70);
  CHECK(!memcmp(sent->data+36,"Player \xe2\x82\xac",10));
  CHECK(!CiukiShellNotify(3,a,0));
  w32_put32(a,87); CHECK(!CiukiShellNotify(0,a,0)); w32_put32(a,88);
  w32_put32(a+12,4); memset(a+24,'x',64); CHECK(!CiukiShellNotify(1,a,0));
  memset(a+24,0,64); a[24]='x';
  CHECK(CiukiShellNotify(1,a,0));
  w32_put32(a,488); w32_put32(a+12,16); memcpy(a+160,"Download complete",18); memcpy(a+420,"Player",7);
  w32_put32(a+416,500); CHECK(CiukiShellNotify(1,a,0));
  sent=&outgoing[outgoing_count-1]; CHECK(sent->data[1]==DESK_V3_TRAY_BALLOON && desk_get32(sent->data+28)==10000);
  uint8_t wide[152]={0}; w32_put32(wide,152); w32_put32(wide+4,U32_PTR(w->handle)); w32_put32(wide+8,6); w32_put32(wide+12,4);
  w32_put16(wide+24,0x03a9); CHECK(CiukiShellNotify(0,wide,1));
  sent=&outgoing[outgoing_count-1]; CHECK(!memcmp(sent->data+36,"\xce\xa9",2));
  w32_put16(wide+24,0x85); CHECK(CiukiShellNotify(1,wide,1));
  CHECK(outgoing[outgoing_count-1].data[36]==' ');
  discard();
  struct desk_packet event={.opcode=DESK_V3_TRAY_EVENT,.window_id=w->wire,.generation=w->generation,.serial=WM_USER+70,.index=0xfedcba98u,.flags=0x205,.x=700,.y=14};
  u32_event(&event);
  MSG message; CHECK(PeekMessageA(&message,w->handle,WM_USER+70,WM_USER+70,1));
  CHECK(message.wParam==0xfedcba98u && message.lParam==0x205);
  POINT tray_point; CHECK(GetCursorPos(&tray_point) && tray_point.x==700 && tray_point.y==14);
  event.generation++; u32_event(&event); CHECK(!PeekMessageA(&message,w->handle,WM_USER+70,WM_USER+70,1));
  BOOL prior=(u32_foreground==w->handle);
  CHECK(FlashWindow(w->handle,1)==prior && w->flash);
  CHECK(FlashWindow(w->handle,1)==!prior && !w->flash);
  CHECK(FlashWindow(w->handle,0)==prior && !w->flash);
  CHECK(outgoing[outgoing_count-1].data[1]==DESK_V3_FLASH);
  CHECK(outgoing[outgoing_count-1].length==DESK_V3_HEADER+8 &&
        !desk_get32(outgoing[outgoing_count-1].data+16) &&
        !desk_get32(outgoing[outgoing_count-1].data+20));
  SetWindowLongA(w->handle,GWL_EXSTYLE,(LONG)(w->exstyle|0x10u));
  CHECK(w->exstyle&0x10u);
  int accepted=0; for(UINT k=begin;k<outgoing_count;k++) accepted|=outgoing[k].data[1]==DESK_ACCEPT_FILES; CHECK(accepted);
  discard();
  char first_drag[]="X\nF/Documents/song.txt\nF/mnt/d/music/tune.mid\n";
  int first_fd=g18_snapshot(first_drag);
  /* A later publication must not replace the first event's open snapshot. */
  memcpy(first_drag,"Y\n",2);
  int second_fd=g18_snapshot("X\nF/Documents/second.txt\n");
  unsigned closed=g18_snapshot_closes,mapped=g18_snapshot_maps,unmapped=g18_snapshot_unmaps;
  u32_drop_files(w,12,34,first_fd);
  CHECK(g18_snapshot_closes==closed+1);
  CHECK(PeekMessageA(&message,w->handle,0x233,0x233,1) && !message.lParam);
  HANDLE drop=(HANDLE)message.wParam; uint8_t *bytes=GlobalLock(drop);
  CHECK(bytes && w32_u32(bytes)==20 && w32_u32(bytes+4)==12 && w32_u32(bytes+8)==34 && w32_u32(bytes+16)==1);
  const char *expected[]={"C:\\Documents\\song.txt","D:\\music\\tune.mid"}; UINT at=20;
  for (unsigned k=0;k<2;k++) { for (unsigned j=0;expected[k][j];j++,at+=2) CHECK(w32_u16(bytes+at)==(uint8_t)expected[k][j]); CHECK(!w32_u16(bytes+at)); at+=2; }
  CHECK(!w32_u16(bytes+at)); GlobalUnlock(drop); GlobalFree(drop);
  u32_drop_files(w,56,78,second_fd);
  CHECK(g18_snapshot_closes==closed+2);
  CHECK(PeekMessageA(&message,w->handle,0x233,0x233,1));
  drop=(HANDLE)message.wParam;bytes=GlobalLock(drop);CHECK(bytes && w32_u32(bytes+4)==56 && w32_u32(bytes+8)==78);
  const char *second="C:\\Documents\\second.txt";at=20;
  for(unsigned j=0;second[j];j++,at+=2)CHECK(w32_u16(bytes+at)==(uint8_t)second[j]);
  CHECK(!w32_u16(bytes+at) && !w32_u16(bytes+at+2));GlobalUnlock(drop);GlobalFree(drop);
  u32_drop_files(w,0,0,g18_snapshot("X\nF/Documents/good\nFrelative\n"));
  CHECK(!PeekMessageA(&message,w->handle,0x233,0x233,1));
  u32_drop_files(w,0,0,g18_snapshot("X\nF/Documents/bad\xff\n"));
  CHECK(!PeekMessageA(&message,w->handle,0x233,0x233,1));
  CHECK(g18_snapshot_closes==closed+4);
  w->exstyle&=~0x10u;
  u32_drop_files(w,0,0,g18_snapshot("X\nF/Documents/declined.txt\n"));
  CHECK(g18_snapshot_closes==closed+5 && !PeekMessageA(&message,w->handle,0x233,0x233,1));
  w->exstyle|=0x10u;
  /* A valid transport packet transfers its native descriptor to USER. */
  CHECK(in_head==in_tail);
  struct ciuki_message *wire_drop=&incoming[in_tail++%256];
  desk_v3_message(wire_drop,DESK_DROP_FILES,12,0,w->wire,w->generation);
  desk_put32(wire_drop->data+16,1);desk_put32(wire_drop->data+20,91);desk_put32(wire_drop->data+24,92);
  int wire_fd=g18_snapshot("X\nF/Documents/wire.txt\n");wire_drop->fd_count=1;wire_drop->fds[0]=wire_fd;
  struct desk_packet drop_packet;
  CHECK(du3_next(&u32_desktop,&drop_packet)==1 && drop_packet.attachment_fd==wire_fd && g18_snapshot_closes==closed+5);
  u32_event(&drop_packet);
  CHECK(g18_snapshot_closes==closed+6 && PeekMessageA(&message,w->handle,0x233,0x233,1));
  drop=(HANDLE)message.wParam;bytes=GlobalLock(drop);
  CHECK(bytes && w32_u32(bytes+4)==91 && w32_u32(bytes+8)==92);GlobalUnlock(drop);GlobalFree(drop);
  drop_packet.attachment_fd=g18_snapshot("X\nF/Documents/stale.txt\n");drop_packet.generation++;
  u32_event(&drop_packet);
  CHECK(g18_snapshot_closes==closed+7 && !PeekMessageA(&message,w->handle,0x233,0x233,1));
  /* Malformed packets do not leak any of their received attachments. */
  wire_drop=&incoming[in_tail++%256];
  desk_v3_message(wire_drop,DESK_DROP_FILES,12,0,w->wire,w->generation);
  desk_put32(wire_drop->data+16,2);wire_drop->fd_count=2;
  wire_drop->fds[0]=g18_snapshot("X\nF/Documents/one.txt\n");
  wire_drop->fds[1]=g18_snapshot("X\nF/Documents/two.txt\n");
  struct du3_connection isolated=u32_desktop;
  CHECK(du3_next(&isolated,&drop_packet)<0 && isolated.disconnected && !u32_desktop.disconnected && g18_snapshot_closes==closed+9);
  int bad_length=g18_snapshot("X\nF/Documents/bad-length.txt\n");
  g18_snapshot_length(bad_length,4093);u32_drop_files(w,0,0,bad_length);
  CHECK(g18_snapshot_closes==closed+10 && !PeekMessageA(&message,w->handle,0x233,0x233,1));
  bad_length=g18_snapshot("X\nF/Documents/overflow.txt\n");
  g18_snapshot_length(bad_length,0xffffffffu);u32_drop_files(w,0,0,bad_length);
  CHECK(g18_snapshot_closes==closed+11 && !PeekMessageA(&message,w->handle,0x233,0x233,1));
  const char *bad_paths[]={"X\nF/Documents/../secret\n","X\nF/Documents/./secret\n",
    "X\nF/Documents//secret\n","X\nF/Documents/secret/\n","X\nF/Documents/a\\b\n","X\nF/Documents/a:b\n"};
  for(unsigned k=0;k<sizeof(bad_paths)/sizeof(*bad_paths);k++) {
    u32_drop_files(w,0,0,g18_snapshot(bad_paths[k]));
    CHECK(!PeekMessageA(&message,w->handle,0x233,0x233,1));
  }
  u32_drop_files(w,0,0,g18_snapshot("X\nF/Documents/.name.txt\nD/mnt/d\nF/Documents/nested/path.txt\nD/\n"));
  CHECK(PeekMessageA(&message,w->handle,0x233,0x233,1));drop=(HANDLE)message.wParam;bytes=GlobalLock(drop);
  const char *identity[]={"C:\\Documents\\.name.txt","D:\\","C:\\Documents\\nested\\path.txt","C:\\"};at=20;
  for(unsigned k=0;k<4;k++) {
    for(unsigned j=0;identity[k][j];j++,at+=2)CHECK(w32_u16(bytes+at)==(uint8_t)identity[k][j]);
    CHECK(!w32_u16(bytes+at));at+=2;
  }
  CHECK(!w32_u16(bytes+at));GlobalUnlock(drop);GlobalFree(drop);
  CHECK(g18_snapshot_closes==closed+18 && g18_snapshot_maps==mapped+14 && g18_snapshot_unmaps==unmapped+14);
  /* Startup flag overrides the first call once; SW_SHOWDEFAULT rereads it. */
  struct w32_process_parameters params={.WindowFlags=1,.ShowWindowFlags=7};
  struct w32_peb peb={.ProcessParameters=&params}; struct w32_teb teb={.ProcessEnvironmentBlock=&peb};
  struct u32_window main_window={.style=WS_CAPTION|0x80000u};
  w32_model_teb=&teb; u32_startup_reset();
  CHECK(u32_startup_show(&main_window,1)==7 && u32_startup_show(&main_window,3)==3 && u32_startup_show(&main_window,10)==7);
  params.ShowWindowFlags=3; u32_startup_reset(); CHECK(u32_startup_show(&main_window,5)==3);
  /* fx-hlis5: only a window that can be the main one takes it (top-level,
   * unowned, captioned, not system-modal, SW_SHOW/SW_SHOWNORMAL); the
   * others keep their command and leave the override for that window. */
  struct u32_window popup={.style=WS_POPUP},owned={.style=WS_CAPTION,.owner=(HWND)(uintptr_t)8},
    child={.style=WS_CHILD|WS_CAPTION,.parent=(HWND)(uintptr_t)8},
    system_box={.style=WS_POPUP|WS_CAPTION|DS_SYSMODAL,.dialog=(void *)&params};
  params.ShowWindowFlags=0; u32_startup_reset(); /* SW_HIDE, as Half-Life's AUTORUN.EXE starts SETUP.EXE */
  CHECK(u32_startup_show(&popup,5)==5 && u32_startup_show(&owned,1)==1 && u32_startup_show(&child,5)==5);
  CHECK(u32_startup_show(&system_box,5)==5 && u32_startup_show(&main_window,3)==3 && u32_startup_show(&main_window,0)==0);
  CHECK(u32_startup_show(&main_window,1)==0 && u32_startup_show(&main_window,1)==1);
  params.WindowFlags=0; u32_startup_reset(); CHECK(u32_startup_show(&main_window,1)==1 && u32_startup_show(&main_window,10)==1);
  w32_model_teb=NULL; u32_startup_reset();
  CHECK(CiukiShellNotify(2,a,0));
  discard();
  puts("PASS G18 USER: ANSI/Unicode tray packets, flags, callbacks/generation, balloons, flash return, startup show, native file list to HDROP and atomic malformed refusal");
}
/* fx-q3vise: the shell's folder window asks the desktop to open Files on a
 * folder (DESK_V3_LAUNCH "files" <path>); the ANSI path goes out as UTF-8,
 * the desktop's refusal is the call's failure, nothing is ever truncated. */
extern BOOL W32API CiukiShellOpenFolder(HWND,const char *);
static void test_shell_folder(void) {
  struct u32_window *w=u32_window(windows[0]); CHECK(w && w->wire);
  discard();
  UINT begin=outgoing_count;
  CHECK(CiukiShellOpenFolder(w->handle,"/WINDOWS/Start Menu/Programs/Quake 3 Arena Demo"));
  CHECK(outgoing_count==begin+1);
  struct desk_packet p;
  CHECK(desk_parse(&outgoing[begin],1,0,&p) && p.opcode==DESK_V3_LAUNCH && p.window_id==w->wire &&
        !strcmp(p.title,"files") && !strcmp(p.argument,"/WINDOWS/Start Menu/Programs/Quake 3 Arena Demo"));
  CHECK(CiukiShellOpenFolder(w->handle,"/Documents/Caf\xe9"));
  CHECK(desk_parse(&outgoing[outgoing_count-1],1,0,&p) && !strcmp(p.argument,"/Documents/Caf\xc3\xa9"));
  reject_opcode=DESK_V3_LAUNCH;
  CHECK(!CiukiShellOpenFolder(w->handle,"/Documents") && GetLastError()==8);
  begin=outgoing_count;
  char long_path[200]="/"; memset(long_path+1,'a',160); long_path[161]=0;
  CHECK(!CiukiShellOpenFolder(w->handle,long_path) && GetLastError()==206);
  long_path[160]=0; CHECK(CiukiShellOpenFolder(w->handle,long_path));   /* exactly DESK_ARG_MAX bytes */
  CHECK(!CiukiShellOpenFolder(w->handle,"Documents") && GetLastError()==87);
  CHECK(!CiukiShellOpenFolder(w->handle,"/") && GetLastError()==87);
  CHECK(!CiukiShellOpenFolder((HWND)(uintptr_t)0x7777,"/Documents") && GetLastError()==1400);
  CHECK(outgoing_count==begin+1);
  discard();
  puts("PASS fx-q3vise USER: folder launch request to the desktop, UTF-8 path, refusal, length and window checks");
}

/* fx-aboutui: ShellAbout's request to the desktop (CiukiShellAboutA/W, used by shell32 ShellAboutA/W):
 * the argument "ciukiabout:<name>[\n<text>]" built by u32_about_argument ("title#first line" split, szOtherStuff
 * lines (at most two), control characters, fallbacks for a missing name, UTF-8 for ANSI and UTF-16 input, cuts on
 * character boundaries, never above DESK_ARG_MAX) and its delivery as DESK_LAUNCH from the root window. */
extern BOOL W32API CiukiShellAboutA(HWND,const char *,const char *,HICON);
extern BOOL W32API CiukiShellAboutW(HWND,const WCHAR *,const WCHAR *,HICON);
extern UINT u32_about_argument(const struct u32_window *,const void *,const void *,BOOL,char *);
static void about_case(const struct u32_window *root,BOOL wide,const void *app,const void *other,const char *expected) {
  char got[DESK_ARG_MAX+1]; memset(got,0xaa,sizeof(got));
  UINT n=u32_about_argument(root,app,other,wide,got);
  if (!n || n>DESK_ARG_MAX || n!=strlen(got) || strcmp(got,expected)) {
    printf("ciukiabout: got [%s] (%u) want [%s]\n",n ? got : "",n,expected); CHECK(0);
  }
}
static void about_sent(BOOL ok,const char *argument,UINT window) {
  CHECK(ok);
  struct desk_packet p;
  struct ciuki_surface_info icon32={sizeof(icon32),32,32,128,CIUKI_SURFACE_XRGB8888,4096};   /* a hWnd NULL request carries hIcon */
  CHECK(desk_parse(&outgoing[outgoing_count-1],1,&icon32,&p) && p.opcode==DESK_LAUNCH && p.window_id==window);
  CHECK(!strcmp(p.argument,argument));
}
static void test_shell_about(void) {
  struct u32_window *w=u32_window(windows[0]); CHECK(w && w->wire);
  char saved_title[256]; memcpy(saved_title,w->title,sizeof(saved_title));
  discard();
  /* "title#first line", then szOtherStuff: two lines in all; an empty line and the third line are dropped. */
  about_case(w,0,"Phone Dialer#Version 1","Line one\nLine two","ciukiabout:Phone Dialer\nVersion 1\nLine one");
  about_case(w,0,"My App","Copyright 1\r\n\r\nLine two\nLine three","ciukiabout:My App\nCopyright 1\nLine two");
  about_case(w,0,"My App",0,"ciukiabout:My App");
  about_case(w,0,"My App","","ciukiabout:My App");
  about_case(w,0,"My App#","Only other","ciukiabout:My App\nOnly other");
  about_case(w,0,"  Padded  #  first  "," second  ","ciukiabout:Padded\nfirst\nsecond");
  about_case(w,0,"A#B#C",0,"ciukiabout:A\nB#C");   /* only the first '#' divides */
  /* A child window asks as its top-level window. */
  about_case(u32_root(u32_window(child)),0,"From child",0,"ciukiabout:From child");
  /* Control characters: dropped; a tab is a space; a line break inside the name is a space; C1 dropped. */
  about_case(w,0,"Ab\x01\x7f""c\td\ne","x\x02y\tz","ciukiabout:Abc d e\nxy z");
  /* ANSI is code page 1252: 0xe9 is U+00E9, 0x80 is the euro sign. */
  about_case(w,0,"Caf\xe9","\x80 5","ciukiabout:Caf\xc3\xa9\n\xe2\x82\xac 5");
  /* The name stops at 62 bytes; a two-byte character that would cross it is not split. */
  char longname[200],expect[400];
  memset(longname,'n',70); longname[70]=0;
  strcpy(expect,"ciukiabout:"); memset(expect+11,'n',62); expect[73]=0;
  about_case(w,0,longname,0,expect);
  memset(longname,'n',61); longname[61]=(char)0xe9; longname[62]=0;
  strcpy(expect,"ciukiabout:"); memset(expect+11,'n',61); expect[72]=0;
  about_case(w,0,longname,0,expect);
  /* The text stops at 99 bytes; with a 62-byte name only 86 bytes are left of the 160-byte argument. */
  char longtext[300]; memset(longtext,'x',200); longtext[200]=0;
  strcpy(expect,"ciukiabout:N\n"); memset(expect+13,'x',99); expect[112]=0;
  about_case(w,0,"N",longtext,expect);
  memset(longname,'n',62); longname[62]=0;
  strcpy(expect,"ciukiabout:"); memset(expect+11,'n',62); expect[73]='\n'; memset(expect+74,'x',86); expect[160]=0;
  about_case(w,0,longname,longtext,expect);
  /* Cut on a character boundary: 0xe9 is two bytes in UTF-8; 49 fit 99 bytes, 43 fit 86. */
  memset(longtext,(char)0xe9,120); longtext[120]=0;
  strcpy(expect,"ciukiabout:N\n"); for (UINT i=0;i<49;i++) memcpy(expect+13+2*i,"\xc3\xa9",2); expect[13+98]=0;
  about_case(w,0,"N",longtext,expect);
  strcpy(expect,"ciukiabout:"); memset(expect+11,'n',62); expect[73]='\n'; for (UINT i=0;i<43;i++) memcpy(expect+74+2*i,"\xc3\xa9",2); expect[74+86]=0;
  about_case(w,0,longname,longtext,expect);
  /* The rest of a line cut at the 99-byte limit is ignored; no room is left for a second line. */
  memset(longtext,'y',150); strcpy(longtext+150,"\nnext");
  strcpy(expect,"ciukiabout:N\n"); memset(expect+13,'y',99); expect[112]=0;
  about_case(w,0,"N",longtext,expect);
  /* Fallbacks for a missing name: the window's title, then the program's file name without its extension. */
  strcpy(w->title,"Calculator");
  about_case(w,0,0,"Text","ciukiabout:Calculator\nText");
  about_case(w,0,"","Text","ciukiabout:Calculator\nText");
  about_case(w,0,"#Only text",0,"ciukiabout:Calculator\nOnly text");
  w->title[0]=0; host_help=1; host_module_file="C:\\Tools\\Notes.v2.EXE";
  about_case(w,0,0,0,"ciukiabout:Notes.v2");
  host_module_file=0;
  CHECK(!CiukiShellAboutA(w->handle,0,0,0) && GetLastError()==87);
  host_help=0;
  memcpy(w->title,saved_title,sizeof(saved_title));
  /* NULL window: the connection-scoped request, as for WinHelp. */
  about_case(NULL,0,"No window",0,"ciukiabout:No window");
  /* UTF-16: surrogate pairs become one four-byte scalar, an unpaired one a '?', U+0085 and U+2028 as in ANSI. */
  const WCHAR wapp[]={'W','i','d','e',0xe9,'#',0x20ac,' ','1',0};
  const WCHAR wother[]={0xd83d,0xdc15,'!',0xd800,'a',0xdc00,'b',0x85,'c',0x2028,'d',0};
  about_case(w,1,wapp,wother,"ciukiabout:Wide\xc3\xa9\n\xe2\x82\xac 1\n\xf0\x9f\x90\x95!?a?bc");
  const WCHAR wlong[]={0x3042,0x3044,0x3046,0};   /* three-byte scalars */
  WCHAR many[100]; for (UINT i=0;i<60;i++) many[i]=0x3042; many[60]=0;
  strcpy(expect,"ciukiabout:"); for (UINT i=0;i<20;i++) memcpy(expect+11+3*i,"\xe3\x81\x82",3); expect[71]=0;   /* 20 x 3 = 60 bytes; a 21st would reach 63 */
  about_case(w,1,many,0,expect);
  about_case(w,1,wlong,0,"ciukiabout:\xe3\x81\x82\xe3\x81\x84\xe3\x81\x86");
  /* A handle that is not a window fails before anything is sent. */
  UINT begin=outgoing_count;
  CHECK(!CiukiShellAboutA((HWND)(uintptr_t)0x7777,"X",0,0) && GetLastError()==1400 && outgoing_count==begin);
  CHECK(!CiukiShellAboutW((HWND)(uintptr_t)0x7777,wapp,0,0) && GetLastError()==1400 && outgoing_count==begin);
  /* Delivery: the request carries a line feed between the name and the text, which the desktop's parser
   * (apps/desktop/protocol.c, desk_parse v3 DESK_LAUNCH, title "about") must accept for the call to reach the wire. */
  about_sent(CiukiShellAboutA(w->handle,"Phone Dialer#Version 1","Line one",0),"ciukiabout:Phone Dialer\nVersion 1\nLine one",w->wire);
  about_sent(CiukiShellAboutA(child,"From child",0,0),"ciukiabout:From child",u32_root(u32_window(child))->wire);
  about_sent(CiukiShellAboutA(0,"No window",0,0),"ciukiabout:No window",0);   /* connection-scoped, as for WinHelp */
  about_sent(CiukiShellAboutW(w->handle,wapp,wother,0),"ciukiabout:Wide\xc3\xa9\n\xe2\x82\xac 1\n\xf0\x9f\x90\x95!?a?bc",w->wire);
  { struct desk_packet q; CHECK(desk_parse(&outgoing[outgoing_count-1],1,0,&q) && !strcmp(q.title,"about")); }
  /* hIcon: a one-shot 32 x 32 About icon (size field 32|DESK_V3_ICON_ABOUT, one surface) goes first, then the request;
   * a NULL or invalid handle and a request without a window send no icon. */
  {
    HICON icon=LoadIconA(0,(const char *)(uintptr_t)32512u);
    UINT mark=outgoing_count;
    CHECK(icon);
    about_sent(CiukiShellAboutA(w->handle,"With icon",0,icon),"ciukiabout:With icon",w->wire);
    CHECK(outgoing_count==mark+2 && outgoing[mark].data[0]==DESK_V3_VERSION && outgoing[mark].data[1]==DESK_V3_WINDOW_ICON &&
          outgoing[mark].fd_count==1 && desk_get32(outgoing[mark].data+16)==(32u|DESK_V3_ICON_ABOUT));
    mark=outgoing_count;
    about_sent(CiukiShellAboutW(w->handle,wapp,0,icon),"ciukiabout:Wide\xc3\xa9\n\xe2\x82\xac 1",w->wire);
    CHECK(outgoing_count==mark+2 && outgoing[mark].data[1]==DESK_V3_WINDOW_ICON);
    mark=outgoing_count;
    about_sent(CiukiShellAboutA(w->handle,"Bad icon",0,(HICON)(uintptr_t)0x1234),"ciukiabout:Bad icon",w->wire);
    CHECK(outgoing_count==mark+1);
    mark=outgoing_count;
    about_sent(CiukiShellAboutA(0,"No window",0,icon),"ciukiabout:No window",0);
    CHECK(outgoing_count==mark+1);
    for (UINT k=mark-1;k<outgoing_count;k++) CHECK(outgoing[k].data[1]!=DESK_V3_WINDOW_ICON || desk_get32(outgoing[k].data+16)==(32u|DESK_V3_ICON_ABOUT));   /* the window's own icons (16, 32) are never touched */
  }
  /* Round 4: the call returns when the user closes the About window, not when the desktop accepted the request.
   * The fake desktop closes it after 6 empty polls; a message posted before the call is dispatched by the wait loop
   * while the owner is disabled (as Windows' modal dialog); the owner is enabled again afterwards. */
  {
    UINT closes=about_closes,requests=about_requests;
    about_close_after=6;
    CHECK(IsWindowEnabled(w->handle));
    CHECK(PostMessageA(w->handle,ABOUT_PROBE,0,0));
    BOOL ok=CiukiShellAboutA(w->handle,"Blocking",0,0);
    CHECK(ok && about_requests==requests+1 && about_closes==closes+1 && !about_token && about_polls_left==0);
    CHECK(about_probes==1 && about_probe_disabled==1 && about_probe_polls>0);   /* dispatched during the wait, owner disabled */
    CHECK(IsWindowEnabled(w->handle));
    /* hWnd NULL: nothing to disable, still blocks until the close and carries the icon. */
    HICON icon=LoadIconA(0,(const char *)(uintptr_t)32512u);
    UINT mark=outgoing_count;
    CHECK(CiukiShellAboutA(0,"No owner",0,icon) && about_closes==closes+2 && about_polls_left==0);
    CHECK(outgoing_count==mark+1 && outgoing[mark].data[1]==DESK_LAUNCH && outgoing[mark].fd_count==1);
    { struct ciuki_surface_info si={sizeof(si),32,32,128,CIUKI_SURFACE_XRGB8888,4096}; struct desk_packet q;
      CHECK(desk_parse(&outgoing[mark],1,&si,&q) && !strcmp(q.title,"about") && !q.window_id);
      si.width=16; CHECK(!desk_parse(&outgoing[mark],1,&si,&q)); }   /* only a 32 x 32 surface is accepted */
    /* The close can precede the caller's wait: it arrives with the RESULT inside the request. */
    about_close_after=0; closes=about_closes;
    CHECK(CiukiShellAboutA(w->handle,"At once",0,0) && about_closes==closes+1 && IsWindowEnabled(w->handle));
    /* A window that never closes: the desktop connection ending (or the process exiting) ends the wait. */
    about_never=1;
    CHECK(CiukiShellAboutA(w->handle,"Never",0,0) && u32_desktop.disconnected && IsWindowEnabled(w->handle));
    u32_desktop.disconnected=0; about_never=0; about_drop_after=0;
  }
  reject_opcode=DESK_LAUNCH;
  CHECK(!CiukiShellAboutA(w->handle,"Refused",0,0) && GetLastError()==8 && IsWindowEnabled(w->handle));
  puts("PASS fx-aboutui USER: ShellAbout request built (split, lines, control characters, UTF-8/UTF-16, limits, fallbacks) and delivered as DESK_LAUNCH");
  discard();
}
