/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Raw desktop input -> USER system menu -> top-level tracking and custom commands. */
static uint16_t w98_ui_language=0x409;
__attribute__((weak)) uint16_t W32API GetUserDefaultUILanguage(void) {return w98_ui_language;}
static BOOL w98_manual,w98_full;
static RECT w98_start;
static UINT w98_checks;
#define W98_TRACK_CHECK (WM_USER+117)
static POINT w98_next;
static UINT w98_pointer_finish,w98_pointer_phase;
static void w98_move(HWND,POINT);
static UINT w98_menu_char,w98_edge,w98_finish,w98_popups,w98_commands,w98_custom,w98_steps;
static LRESULT W32API w98_proc(HWND h,UINT m,WPARAM wp,LPARAM lp)
{
  if(m==WM_INITMENUPOPUP && (lp>>16)) {
    w98_popups++;
    CHECK((HMENU)wp==GetSystemMenu(h,0));
    CHECK(!(GetMenuState((HMENU)wp,SC_MOVE,MF_BYCOMMAND)&MF_GRAYED));
    CHECK(!(GetMenuState((HMENU)wp,SC_SIZE,MF_BYCOMMAND)&MF_GRAYED));
    PostMessageA(h,WM_CHAR,w98_menu_char,0);
  }
  if(!w98_manual && m==WM_SYSCOMMAND && ((wp&0xfff0u)==SC_MOVE || (wp&0xfff0u)==SC_SIZE)) {
    w98_commands++;
    for(UINT k=0;k<w98_steps;k++)PostMessageA(h,WM_KEYDOWN,w98_edge,0);
    PostMessageA(h,WM_KEYDOWN,w98_finish,0);
  }
  if(m==WM_SYSCOMMAND && wp==0x1234) {w98_custom++;return 0;}
  if(m==WM_SETCURSOR && w98_pointer_phase==1) {
    w98_pointer_phase=2;w98_move(h,w98_next);
  }
  if(m==0x214u /* WM_SIZING */ && w98_pointer_phase==2) {
    w98_pointer_phase=0;PostMessageA(h,WM_KEYDOWN,w98_pointer_finish,0);
  }
  if(m==W98_TRACK_CHECK) {
    RECT actual;GetWindowRect(h,&actual);w98_checks++;
    if(!w98_full)CHECK(EqualRect(&actual,&w98_start));
    else CHECK(!EqualRect(&actual,&w98_start));
    BOOL visible=0;
    for(UINT k=(UINT)wp;k<outgoing_count;k++)if(outgoing[k].data[1]==DESK_V3_TRACK_OUTLINE)
      visible|=desk_get32(outgoing[k].data+16);
    CHECK(visible==!w98_full);
    return 0;
  }
  return DefWindowProcA(h,m,wp,lp);
}
static void w98_pump(void)
{
  MSG m;
  for(UINT guard=0;guard<500 && PeekMessageA(&m,0,0,0,PM_REMOVE);guard++) {
    TranslateMessage(&m);DispatchMessageA(&m);
  }
}
static void w98_move(HWND h,POINT screen)
{
  POINT origin=u32_surface_origin(u32_window(h));
  UINT data[10]={0,0,0,CIUKI_INPUT_MOTION,0,0,0,(UINT)(screen.x-origin.x),(UINT)(screen.y-origin.y),0};
  event(u32_window(h),DESK_MOTION,data,10);
}
static void w98_tracking(HWND h)
{
  BOOL saved;CHECK(SystemParametersInfoA(38,0,&saved,0));
  w98_manual=1;
  for(UINT full=0;full<2;full++) {
    struct appearance policy;ap_default(&policy,5);policy.effects=(policy.effects&~AP_FULL_DRAG)|(full?AP_FULL_DRAG:0);
    char encoded[AP_HEX_BYTES+1];ap_encode(&policy,encoded);u32_appearance_load(encoded);w98_full=full;
    for(UINT size=0;size<2;size++)for(UINT cancel=0;cancel<2;cancel++) {
      CHECK(SetWindowPos(h,0,100,100,240,180,SWP_NOZORDER|SWP_NOACTIVATE));w98_pump();
      GetWindowRect(h,&w98_start);UINT begin=outgoing_count;w98_checks=0;
      if(size)PostMessageA(h,WM_KEYDOWN,VK_RIGHT,0);
      PostMessageA(h,WM_KEYDOWN,VK_RIGHT,0);
      PostMessageA(h,W98_TRACK_CHECK,begin,0);
      PostMessageA(h,WM_KEYDOWN,cancel?VK_ESCAPE:VK_RETURN,0);
      SendMessageA(h,WM_SYSCOMMAND,size?SC_SIZE:SC_MOVE,0);
      RECT actual,expected=w98_start;GetWindowRect(h,&actual);
      if(!cancel) {if(size)expected.right+=8;else OffsetRect(&expected,8,0);}
      CHECK(w98_checks==1 && EqualRect(&actual,&expected) && !GetCapture());
      BOOL visible=0;UINT places=0;
      for(UINT k=begin;k<outgoing_count;k++) {
        if(outgoing[k].data[1]==DESK_V3_TRACK_OUTLINE)visible=desk_get32(outgoing[k].data+16);
        if(outgoing[k].data[1]==DESK_V3_PLACE)places++;
      }
      CHECK(!visible);
      if(!full)CHECK(places==(cancel?0u:1u));
    }
    for(UINT edge=1;edge<=8;edge++)for(UINT cancel=0;cancel<2;cancel++) {
      CHECK(SetWindowPos(h,0,100,100,240,180,SWP_NOZORDER|SWP_NOACTIVATE));w98_pump();
      RECT before;GetWindowRect(h,&before);
      BOOL left=edge==1 || edge==4 || edge==7,right=edge==2 || edge==5 || edge==8;
      BOOL top=edge>=3 && edge<=5,bottom=edge>=6;
      POINT at={left?before.left+1:right?before.right-2:(before.left+before.right)/2,
                top?before.top+1:bottom?before.bottom-2:(before.top+before.bottom)/2};
      w98_next=(POINT){at.x+(left?-12:right?12:0),at.y+(top?-10:bottom?10:0)};
      w98_pointer_finish=cancel?VK_ESCAPE:VK_RETURN;
      w98_pointer_phase=1;w98_move(h,at);
      SendMessageA(h,WM_SYSCOMMAND,SC_SIZE,0);
      RECT actual,expected=before;GetWindowRect(h,&actual);
      if(!cancel) {if(left)expected.left-=12;if(right)expected.right+=12;if(top)expected.top-=10;if(bottom)expected.bottom+=10;}
      if(!EqualRect(&actual,&expected))fprintf(stderr,"pointer Size full=%u edge=%u cancel=%u actual=%d,%d,%d,%d expected=%d,%d,%d,%d\n",
          full,edge,cancel,actual.left,actual.top,actual.right,actual.bottom,expected.left,expected.top,expected.right,expected.bottom);
      CHECK(EqualRect(&actual,&expected) && !GetCapture());w98_pump();
    }
  }
  w98_manual=0;u32_appearance_load("");
  BOOL restored;CHECK(SystemParametersInfoA(38,0,&restored,0) && restored==saved);
  puts("PASS revfix 3 Size chooses an edge before changing geometry, keyboard and all eight pointer borders");
  puts("PASS revfix 4 top-level Move/Size honors full drag, previews without placement and erases on Enter/Esc");
}
static void test_w98func2(void)
{
  WNDCLASSEXA cls={.cbSize=sizeof(cls),.lpfnWndProc=w98_proc,.lpszClassName="Windows 98 behaviour"};
  CHECK(RegisterClassExA(&cls));
  HWND h=CreateWindowExA(0,cls.lpszClassName,"Top-level move and size",WS_VISIBLE|WS_CAPTION|WS_SYSMENU|WS_THICKFRAME,
                         100,100,240,180,0,0,0,0);
  CHECK(h);SetFocus(h);u32_clear_input();w98_pump();
  if(getenv("CIUKI_REVFIX_CASE") && !strcmp(getenv("CIUKI_REVFIX_CASE"),"4"))w98_tracking(h);
  const UINT edges[]={VK_LEFT,VK_UP,VK_RIGHT,VK_DOWN};
  for(UINT language=0;language<2;language++) {
    w98_ui_language=language?0x410:0x409;GetSystemMenu(h,1);
    HMENU menu=GetSystemMenu(h,0);char text[80];
    GetMenuStringA(menu,SC_MOVE,text,sizeof(text),MF_BYCOMMAND);CHECK(!strcmp(text,language?"&Sposta":"&Move"));
    GetMenuStringA(menu,SC_SIZE,text,sizeof(text),MF_BYCOMMAND);CHECK(!strcmp(text,language?"Ri&dimensiona":"&Size"));
    for(UINT size=0;size<2;size++) for(UINT edge=0;edge<4;edge++) for(UINT cancel=0;cancel<2;cancel++) for(UINT steps=1;steps<=2;steps++) {
      CHECK(SetWindowPos(h,0,100,100,240,180,SWP_NOZORDER|SWP_NOACTIVATE));w98_pump();
      RECT before,after;GetWindowRect(h,&before);
      w98_steps=steps;w98_edge=edges[edge];w98_finish=cancel?VK_ESCAPE:VK_RETURN;
      w98_menu_char=size?(language?'d':'s'):(language?'s':'m');
      struct u32_window *w=u32_window(h);
      input_event(w,CIUKI_INPUT_KEY,0x38,1);input_event(w,CIUKI_INPUT_KEY,0x39,1);input_event(w,CIUKI_INPUT_TEXT,' ',0);
      input_event(w,CIUKI_INPUT_KEY,0x39,0);input_event(w,CIUKI_INPUT_KEY,0x38,0);
      UINT commands=w98_commands;w98_pump();GetWindowRect(h,&after);CHECK(w98_commands==commands+1);
      RECT expected=before;
      if(!cancel && (!size || steps==2)) {
        if(!size)OffsetRect(&expected,edge==0?-8*(int)steps:edge==2?8*(int)steps:0,edge==1?-8*(int)steps:edge==3?8*(int)steps:0);
        else if(edge==0)expected.left-=8;
        else if(edge==1)expected.top-=8;
        else if(edge==2)expected.right+=8;
        else expected.bottom+=8;
      }
      CHECK(EqualRect(&expected,&after) && !GetCapture());
    }
    CHECK(AppendMenuA(menu,MF_STRING,0x1234,"&Quality command"));
    CHECK(AppendMenuA(menu,MF_STRING|MF_GRAYED,0x1235,"&Blocked command"));
    w98_menu_char='q';UINT custom=w98_custom,popups=w98_popups;
    UINT at[]={20,500};event(u32_window(h),DESK_V3_SYSTEM_MENU,at,2);w98_pump();
    CHECK(w98_popups==popups+1 && w98_custom==custom+1);
    CHECK(GetMenuState(menu,0x1235,MF_BYCOMMAND)&MF_GRAYED);
  }
  w98_tracking(h);
  w98_ui_language=0x409;CHECK(DestroyWindow(h));w98_pump();CHECK(UnregisterClassA(cls.lpszClassName,0));
  puts("PASS fx-w98func2 USER raw Alt+Space Move/Size every edge, Enter/Esc, English/Italian and task-menu customized commands");
}
