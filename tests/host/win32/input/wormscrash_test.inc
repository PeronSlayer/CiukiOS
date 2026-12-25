/* Worms unloads its front-end samples for a match: their handlers must
 * receive no captured game click. No private binary or game code is used.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "../../wormscrash_wire.h"
static HWND wcr_front, wcr_game;
static unsigned wcr_bad_clicks, wcr_game_clicks, wcr_capture_lost;
static LRESULT W32API wcr_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
  if (m==WM_CAPTURECHANGED && h==wcr_game) wcr_capture_lost++;
  if (m==WM_RBUTTONDOWN) {
    if (h==wcr_front) wcr_bad_clicks++; /* the absent sample would be dereferenced here */
    if (h==wcr_game) wcr_game_clicks++;
    return 0;
  }
  return DefWindowProcA(h,m,wp,lp);
}
static void wormscrash_session(HWND previous)
{
  struct ciuki_input_event events[4][32]; unsigned counts[4];
  if (!wormscrash_load(events,counts)) return;
  WNDCLASSA cls={.lpfnWndProc=wcr_proc,.lpszClassName="wormscrash fixture"};
  CHECK(RegisterClassA(&cls));
  for (unsigned v=0; v<4; v++) {
    u32_clear_input();
    wcr_front=CreateWindowExA(WS_EX_TOPMOST,cls.lpszClassName,"Front end",WS_POPUP|WS_VISIBLE,
                            0,0,640,480,0,0,0,0);
    wcr_game=CreateWindowExA(0,cls.lpszClassName,"Match",WS_POPUP|WS_VISIBLE,0,0,640,480,0,0,0,0);
    CHECK(wcr_front && wcr_game);
    UINT on[]={1,1}; event(u32_window(wcr_game),DESK_V3_ACTIVATE,on,2); u32_pump();
    IDirectInput *input=0;
    CHECK(DirectInputCreateA(0,0x700,&input,0)==DI_OK);
    IDirectInputDevice *keyboard=device(input,&GUID_SysKeyboard,&c_dfDIKeyboard,wcr_game,
                                        DISCL_NONEXCLUSIVE|DISCL_FOREGROUND);
    IDirectInputDevice *mouse=device(input,&GUID_SysMouse,&c_dfDIMouse2,wcr_game,
                                     DISCL_NONEXCLUSIVE|DISCL_FOREGROUND);
    CHECK(keyboard->lpVtbl->Acquire(keyboard)==DI_OK && mouse->lpVtbl->Acquire(mouse)==DI_OK);
    SetCapture(wcr_game);
    RECT clip={10,10,600,450}; CHECK(ClipCursor(&clip));
    unsigned lost=wcr_capture_lost, bad=wcr_bad_clicks, clicks=wcr_game_clicks;
    for (unsigned k=0; k<counts[v]; k++) {
      const struct ciuki_input_event *e=&events[v][k];
      di_event(wcr_game,e->type==CIUKI_INPUT_BUTTON ? DESK_BUTTON : DESK_KEY,
               e->type,e->code,e->value,0,(DWORD)(e->monotonic_ns/1000000));
    }
    /* GetKeyState is the calling thread's dequeued keyboard snapshot. */
    unsigned ups=0; MSG message;
    while (PeekMessageA(&message,0,0,0,PM_REMOVE)) {
      if (message.message==WM_KEYUP && message.wParam=='W') ups++;
      TranslateMessage(&message); DispatchMessageA(&message);
    }
    RECT actual; CHECK(GetCapture()==wcr_game && GetClipCursor(&actual) && EqualRect(&actual,&clip));
    CHECK(wcr_capture_lost==lost && (GetAsyncKeyState(0x01)&0x8000) && /* VK_LBUTTON */
          (GetAsyncKeyState(0x04)&0x8000) && /* VK_MBUTTON */
          (GetKeyState(0x14)&1) && !(GetAsyncKeyState('W')&0x8000)); /* VK_CAPITAL */
    uint8_t keys[256], mouse_state[20];
    CHECK(keyboard->lpVtbl->GetDeviceState(keyboard,sizeof(keys),keys)==DI_OK &&
          !keys[0x11] && keys[0x1e]==128 && keys[0x1d]==128);
    CHECK(mouse->lpVtbl->GetDeviceState(mouse,sizeof(mouse_state),mouse_state)==DI_OK &&
          mouse_state[12]==128 && mouse_state[14]==128);
    /* Even an old desktop target of this same input follows capture. */
    CHECK(SetCursorPos(431,479));
    di_event(wcr_front,DESK_BUTTON,CIUKI_INPUT_BUTTON,2,1,0,1100);
    di_event(wcr_front,DESK_BUTTON,CIUKI_INPUT_BUTTON,2,0,0,1101);
    while (PeekMessageA(&message,0,0,0,PM_REMOVE)) {
      if (message.message==WM_KEYUP && message.wParam=='W') ups++;
      TranslateMessage(&message); DispatchMessageA(&message);
    }
    CHECK(ups==1 && wcr_game_clicks==clicks+1 && wcr_bad_clicks==bad && wcr_capture_lost==lost);
    CHECK(keyboard->lpVtbl->Release(keyboard)==0 && mouse->lpVtbl->Release(mouse)==0);
    CHECK(input->lpVtbl->Release(input)==0);
    CHECK(ReleaseCapture() && !GetCapture() && wcr_capture_lost==lost+1);
    ClipCursor(0);
    CHECK(DestroyWindow(wcr_game) && DestroyWindow(wcr_front));
    discard();
  }
  CHECK(UnregisterClassA(cls.lpszClassName,0));
  UINT on[]={1,1}; event(u32_window(previous),DESK_V3_ACTIVATE,on,2); u32_pump();
  u32_clear_input();
  puts("PASS fx-wormscrash USER/DirectInput: raw keyboard errors keep GetCapture/GetClipCursor, mouse and keyboard acquisition, USB-held keys, buttons and toggles; right-click avoids unloaded front end; explicit ReleaseCapture works");
}
