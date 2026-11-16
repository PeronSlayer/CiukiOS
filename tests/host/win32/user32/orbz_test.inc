/* fx-orbz: real USER input, thread state and null icon fallback. */
static unsigned orbz_cursor_calls;
static BOOL orbz_override;
static LRESULT W32API orbz_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  if (m==WM_SETCURSOR) {
    orbz_cursor_calls++;
    if (orbz_override) { SetCursor((HCURSOR)(uintptr_t)32650); return 1; }
  }
  return DefWindowProcA(h,m,wp,lp);
}
static void test_orbz_cursor(void) {
  WNDCLASSA c={.lpfnWndProc=orbz_proc,.lpszClassName="orbz-cursor"};
  CHECK(RegisterClassA(&c));
  HWND h=CreateWindowExA(0,c.lpszClassName,"Idle installer",WS_VISIBLE|WS_CAPTION|WS_SYSMENU,
                       20,40,200,150,0,0,0,0);
  CHECK(h);
  struct u32_window *w=u32_window(h);
  u32_activate(w,1,1);discard();
  HCURSOR arrow=LoadCursorA(0,(const char *)(uintptr_t)32512);
  HCURSOR wait=LoadCursorA(0,(const char *)(uintptr_t)32514);
  HCURSOR starting=LoadCursorA(0,(const char *)(uintptr_t)32650);
  CHECK(arrow && wait && starting && wait!=starting);
  SetCursor(wait);orbz_cursor_calls=0;
  struct ciuki_input_event motion={.type=CIUKI_INPUT_MOTION,.value=90,.value2=70};
  u32_input(w,&motion);MSG queued;
  CHECK(PeekMessageA(&queued,h,WM_MOUSEMOVE,WM_MOUSEMOVE,PM_NOREMOVE));
  CHECK(!orbz_cursor_calls && GetCursor()==wait);
  CHECK(PeekMessageA(&queued,h,WM_MOUSEMOVE,WM_MOUSEMOVE,PM_REMOVE));
  CHECK(orbz_cursor_calls==1 && GetCursor()==arrow);
  SetCursor(wait);CHECK(PostMessageA(h,WM_MOUSEMOVE,0,0));
  CHECK(PeekMessageA(&queued,h,WM_MOUSEMOVE,WM_MOUSEMOVE,PM_REMOVE) && GetCursor()==wait);
  SetCursor(wait);
  MSG mouse={.hwnd=h,.message=WM_MOUSEMOVE};
  orbz_cursor_calls=0; u32_mouse_notify(&mouse);
  CHECK(orbz_cursor_calls==1 && GetCursor()==arrow);
  w->cls->c.hCursor=wait; u32_mouse_notify(&mouse); CHECK(GetCursor()==wait);
  mouse.message=WM_NCMOUSEMOVE;mouse.wParam=HTCAPTION;
  u32_mouse_notify(&mouse);CHECK(GetCursor()==arrow);
  orbz_override=1;u32_mouse_notify(&mouse);CHECK(GetCursor()==starting);
  orbz_override=0;
  HWND child=CreateWindowExA(0,"STATIC","Child",WS_CHILD|WS_VISIBLE,0,0,50,30,h,0,0,0);
  CHECK(child);
  mouse.hwnd=child;mouse.message=WM_MOUSEMOVE;mouse.wParam=0;
  u32_mouse_notify(&mouse);CHECK(GetCursor()==arrow); /* default parent leaves child's class rule */
  orbz_override=1;u32_mouse_notify(&mouse);CHECK(GetCursor()==starting);orbz_override=0;
  CHECK(SetCapture(h)==0); unsigned before=orbz_cursor_calls;
  u32_mouse_notify(&mouse);CHECK(orbz_cursor_calls==before);CHECK(ReleaseCapture());
  SetCursor(wait);CHECK(ShowCursor(0)==-1);
  ui_kernel_switch(1);
  CHECK(GetCursor()==arrow && ShowCursor(0)==-1 && ShowCursor(1)==0);
  SetCursor(starting);CHECK(GetCursor()==starting);
  ui_kernel_switch(0);
  CHECK(GetCursor()==wait && ShowCursor(1)==0);
  BOOL is_cursor=1;CHECK(!u32_is_icon(0,&is_cursor));
  CHECK(!DestroyIcon(0) && !DestroyCursor(0));
  CHECK(!(u32_style(w)&DESK_V3_NOICON));
  w->style&=~WS_SYSMENU;CHECK(u32_style(w)&DESK_V3_NOICON);
  CHECK(DestroyWindow(h));
  u32_thread()->cursor_window=0;SetCursor(arrow);discard();
  puts("PASS fx-orbz cursor: real mouse notification, class/arrow/nonclient/parent/override/capture, independent thread handles and visibility, null icons rejected");
}
