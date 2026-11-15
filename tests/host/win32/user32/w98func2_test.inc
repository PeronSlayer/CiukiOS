/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Raw desktop input -> USER system menu -> top-level tracking and custom commands. */
static uint16_t w98_ui_language=0x409;
__attribute__((weak)) uint16_t W32API GetUserDefaultUILanguage(void) {return w98_ui_language;}
static UINT w98_menu_char,w98_edge,w98_finish,w98_popups,w98_commands,w98_custom;
static LRESULT W32API w98_proc(HWND h,UINT m,WPARAM wp,LPARAM lp)
{
  if(m==WM_INITMENUPOPUP && (lp>>16)) {
    w98_popups++;
    CHECK((HMENU)wp==GetSystemMenu(h,0));
    CHECK(!(GetMenuState((HMENU)wp,SC_MOVE,MF_BYCOMMAND)&MF_GRAYED));
    CHECK(!(GetMenuState((HMENU)wp,SC_SIZE,MF_BYCOMMAND)&MF_GRAYED));
    PostMessageA(h,WM_CHAR,w98_menu_char,0);
  }
  if(m==WM_SYSCOMMAND && ((wp&0xfff0u)==SC_MOVE || (wp&0xfff0u)==SC_SIZE)) {
    w98_commands++;
    PostMessageA(h,WM_KEYDOWN,w98_edge,0);
    PostMessageA(h,WM_KEYDOWN,w98_finish,0);
  }
  if(m==WM_SYSCOMMAND && wp==0x1234) {w98_custom++;return 0;}
  return DefWindowProcA(h,m,wp,lp);
}
static void w98_pump(void)
{
  MSG m;
  for(UINT guard=0;guard<500 && PeekMessageA(&m,0,0,0,PM_REMOVE);guard++) {
    TranslateMessage(&m);DispatchMessageA(&m);
  }
}
static void test_w98func2(void)
{
  WNDCLASSEXA cls={.cbSize=sizeof(cls),.lpfnWndProc=w98_proc,.lpszClassName="Windows 98 behaviour"};
  CHECK(RegisterClassExA(&cls));
  HWND h=CreateWindowExA(0,cls.lpszClassName,"Top-level move and size",WS_VISIBLE|WS_CAPTION|WS_SYSMENU|WS_THICKFRAME,
                         100,100,240,180,0,0,0,0);
  CHECK(h);SetFocus(h);u32_clear_input();w98_pump();
  const UINT edges[]={VK_LEFT,VK_UP,VK_RIGHT,VK_DOWN};
  for(UINT language=0;language<2;language++) {
    w98_ui_language=language?0x410:0x409;GetSystemMenu(h,1);
    HMENU menu=GetSystemMenu(h,0);char text[80];
    GetMenuStringA(menu,SC_MOVE,text,sizeof(text),MF_BYCOMMAND);CHECK(!strcmp(text,language?"&Sposta":"&Move"));
    GetMenuStringA(menu,SC_SIZE,text,sizeof(text),MF_BYCOMMAND);CHECK(!strcmp(text,language?"Ri&dimensiona":"&Size"));
    for(UINT size=0;size<2;size++) for(UINT edge=0;edge<4;edge++) for(UINT cancel=0;cancel<2;cancel++) {
      CHECK(SetWindowPos(h,0,100,100,240,180,SWP_NOZORDER|SWP_NOACTIVATE));w98_pump();
      RECT before,after;GetWindowRect(h,&before);
      w98_edge=edges[edge];w98_finish=cancel?VK_ESCAPE:VK_RETURN;
      w98_menu_char=size?(language?'d':'s'):(language?'s':'m');
      struct u32_window *w=u32_window(h);
      input_event(w,CIUKI_INPUT_KEY,0x38,1);input_event(w,CIUKI_INPUT_KEY,0x39,1);input_event(w,CIUKI_INPUT_TEXT,' ',0);
      input_event(w,CIUKI_INPUT_KEY,0x39,0);input_event(w,CIUKI_INPUT_KEY,0x38,0);
      UINT commands=w98_commands;w98_pump();GetWindowRect(h,&after);CHECK(w98_commands==commands+1);
      RECT expected=before;
      if(!cancel) {
        if(!size)OffsetRect(&expected,edge==0?-8:edge==2?8:0,edge==1?-8:edge==3?8:0);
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
  w98_ui_language=0x409;CHECK(DestroyWindow(h));w98_pump();CHECK(UnregisterClassA(cls.lpszClassName,0));
  puts("PASS fx-w98func2 USER raw Alt+Space Move/Size every edge, Enter/Esc, English/Italian and task-menu customized commands");
}
