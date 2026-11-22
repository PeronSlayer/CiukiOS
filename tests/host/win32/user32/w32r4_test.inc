/* SPDX-License-Identifier: LGPL-2.1-or-later
 * fx-gap61 w32r4: Windows 98 USER32 functions ported from Wine 10.0
 * (sdk/win32/user32/w32r4_ports.c). Checks follow Wine 10.0's conformance
 * tests where they exist (dlls/user32/tests win.c test_FlashWindowEx,
 * test_GetWindowModuleFileName, scroll.c test_GetScrollBarInfo,
 * broadcast.c test_parameters, monitor.c test_ChangeDisplaySettingsEx,
 * sysparams.c EnumDisplaySettingsExA) and Microsoft's documentation. */
#include "../../../../sdk/win32/user32/w32r4.h"
BOOL W32API GetCursorInfo(U32CURSORINFO *);
BOOL W32API GetGUIThreadInfo(DWORD, U32GUITHREADINFO *);
BOOL W32API GetTitleBarInfo(HWND, U32TITLEBARINFO *);
BOOL W32API GetScrollBarInfo(HWND, LONG, U32SCROLLBARINFO *);
BOOL W32API FlashWindowEx(U32FLASHWINFO *);
BOOL W32API SendMessageCallbackA(HWND, UINT, WPARAM, LPARAM, U32SENDASYNCPROC, uintptr_t);
BOOL W32API SendMessageCallbackW(HWND, UINT, WPARAM, LPARAM, U32SENDASYNCPROC, uintptr_t);
DWORD W32API InSendMessageEx(void *);
LPARAM W32API GetMessageExtraInfo(void);
LPARAM W32API SetMessageExtraInfo(LPARAM);
BOOL W32API GetInputState(void);
BOOL W32API SetMessageQueue(int);
LONG W32API BroadcastSystemMessageA(DWORD, DWORD *, UINT, WPARAM, LPARAM);
LONG W32API BroadcastSystemMessageW(DWORD, DWORD *, UINT, WPARAM, LPARAM);
int W32API EnumPropsExA(HWND, U32PROPENUMPROCEXA, LPARAM);
int W32API EnumPropsExW(HWND, U32PROPENUMPROCEXW, LPARAM);
int W32API EnumPropsA(HWND, U32PROPENUMPROCA);
int W32API EnumPropsW(HWND, U32PROPENUMPROCW);
UINT W32API GetWindowModuleFileNameA(HWND, char *, UINT);
UINT W32API GetWindowModuleFileNameW(HWND, WCHAR *, UINT);
HWND W32API RealChildWindowFromPoint(HWND, POINT);
HWND W32API ChildWindowFromPointEx(HWND, POINT, UINT);
uint16_t W32API GetClassWord(HWND, int);
uint16_t W32API SetClassWord(HWND, int, uint16_t);
void W32API SwitchToThisWindow(HWND, BOOL);
BOOL W32API AnimateWindow(HWND, DWORD, DWORD);
UINT W32API GetInternalWindowPos(HWND, RECT *, POINT *);
void W32API SetInternalWindowPos(HWND, UINT, RECT *, POINT *);
uint16_t W32API CascadeChildWindows(HWND, UINT);
uint16_t W32API TileChildWindows(HWND, UINT);
HANDLE W32API SetWindowsHookW(int, HOOKPROC);
LRESULT W32API EditWndProc(HWND, UINT, WPARAM, LPARAM);
BOOL W32API ChangeMenuA(HMENU, UINT, const char *, UINT, UINT);
BOOL W32API ChangeMenuW(HMENU, UINT, const WCHAR *, UINT, UINT);
int W32API MenuItemFromPoint(HWND, HMENU, POINT);
BOOL W32API DrawCaption(HWND, HDC, const RECT *, UINT);
BOOL W32API DrawCaptionTempA(HWND, HDC, const RECT *, HFONT, HICON, const char *, UINT);
BOOL W32API DrawCaptionTempW(HWND, HDC, const RECT *, HFONT, HICON, const WCHAR *, UINT);
BOOL W32API PaintDesktop(HDC);
BOOL W32API SetDeskWallpaper(const char *);
BOOL W32API SwapMouseButton(BOOL);
UINT W32API GetKBCodePage(void);
void W32API SetLastErrorEx(DWORD, DWORD);
int W32API LookupIconIdFromDirectoryEx(const uint8_t *, BOOL, int, int, UINT);
int W32API LookupIconIdFromDirectory(const uint8_t *, BOOL);
LONG W32API ChangeDisplaySettingsExA(const char *, void *, HWND, DWORD, void *);
BOOL W32API EnumDisplaySettingsExA(const char *, DWORD, void *, DWORD);
BOOL W32API EnumDisplayDevicesA(const char *, DWORD, void *, DWORD);

static UINT r4_calls;
static HWND r4_hwnd;
static UINT r4_msg;
static uintptr_t r4_data;
static LRESULT r4_result;
static void W32API r4_callback(HWND h, UINT m, uintptr_t data, LRESULT result) {
  r4_calls++; r4_hwnd = h; r4_msg = m; r4_data = data; r4_result = result;
}
static DWORD r4_flags_entry, r4_flags_replied;
/* fx-sshchk round 5: WM_SETTINGCHANGE "ShellState" seen by each window. */
static HWND r4_setting_window[8];
static UINT r4_settings;
static LRESULT W32API r4_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  if (m == 0x1a /* WM_SETTINGCHANGE */ && !wp && lp && !strcmp((const char *)(uintptr_t)lp, "ShellState")) {
    if (r4_settings < 8)
      r4_setting_window[r4_settings] = h;
    r4_settings++;
    return 0;
  }
  if (m == WM_USER + 40) {
    r4_flags_entry = InSendMessageEx(0);
    if (wp) {
      CHECK(ReplyMessage(77));
      r4_flags_replied = InSendMessageEx(0);
    }
    return 66;
  }
  if (m == WM_USER + 41)
    return 0x424D5144; /* BROADCAST_QUERY_DENY */
  return DefWindowProcA(h, m, wp, lp);
}
static void r4_drain(UINT m) {
  MSG msg;
  for (UINT guard = 0; guard < 64 && PeekMessageA(&msg, 0, m, m, PM_REMOVE); guard++)
    DispatchMessageA(&msg);
}

/* ---- properties --------------------------------------------------------- */
static UINT r4_props;
static uintptr_t r4_prop_sum;
static BOOL r4_saw_atom;
static HWND r4_prop_window;
static BOOL W32API r4_enum_ex_a(HWND h, char *name, HANDLE value, uintptr_t l) {
  CHECK(h == r4_prop_window && l == 0x1234);
  r4_props++;
  r4_prop_sum += (uintptr_t)value;
  if ((uintptr_t)name == 0x42)
    r4_saw_atom = 1;
  else
    CHECK(!strcmp(name, "alpha") || !strcmp(name, "beta"));
  if ((uintptr_t)value == 2)
    CHECK(RemovePropA(h, "beta") == (HANDLE)2); /* removing the property being enumerated */
  return 1;
}
static BOOL W32API r4_enum_ex_w(HWND h, WCHAR *name, HANDLE value, uintptr_t l) {
  (void)h; (void)l;
  r4_props++;
  if ((uintptr_t)name != 0x42)
    CHECK(name[0] == 'a' && name[1] == 'l' && name[5] == 0 && value == (HANDLE)1);
  return 1;
}
static BOOL W32API r4_enum_a(HWND h, const char *name, HANDLE value) {
  (void)h; (void)name; (void)value;
  r4_props++;
  return 0; /* stops the enumeration */
}
static BOOL W32API r4_enum_w(HWND h, const WCHAR *name, HANDLE value) {
  (void)h; (void)name; (void)value;
  r4_props++;
  return 1;
}

static UINT r4_hook_calls;
static LRESULT W32API r4_hook(int code, WPARAM wp, LPARAM lp) {
  r4_hook_calls++;
  return CallNextHookEx(0, code, wp, lp);
}

/* ---- DDEML (w32r4 round 2) ---------------------------------------------------- */
typedef void *(W32API *r4_dde_callback)(UINT, UINT, void *, uintptr_t, uintptr_t, void *, uintptr_t, uintptr_t);
extern UINT W32API DdeInitializeA(DWORD *, r4_dde_callback, DWORD, DWORD);
extern uintptr_t W32API DdeCreateStringHandleA(DWORD, const char *, int);
extern BOOL W32API DdeFreeStringHandle(DWORD, uintptr_t);
extern DWORD W32API DdeQueryStringA(DWORD, uintptr_t, char *, DWORD, int);
extern uintptr_t W32API DdeNameService(DWORD, uintptr_t, uintptr_t, UINT);
extern uintptr_t W32API DdeConnect(DWORD, uintptr_t, uintptr_t, void *);
extern uintptr_t W32API DdeClientTransaction(void *, DWORD, uintptr_t, uintptr_t, UINT, UINT, DWORD, DWORD *);
extern BOOL W32API DdeDisconnect(uintptr_t);
extern BOOL W32API DdeUninitialize(DWORD);
extern UINT W32API DdeGetLastError(DWORD);
extern uintptr_t W32API DdeCreateDataHandle(DWORD, const void *, DWORD, DWORD, uintptr_t, UINT, UINT);
extern DWORD W32API DdeGetData(uintptr_t, void *, DWORD, DWORD);
extern BOOL W32API DdeFreeDataHandle(uintptr_t);
BOOL W32API DdeKeepStringHandle(DWORD, uintptr_t);
uintptr_t W32API DdeAddData(uintptr_t, const void *, DWORD, DWORD);
BOOL W32API DdeSetUserHandle(uintptr_t, DWORD, DWORD);
UINT W32API DdeQueryConvInfo(uintptr_t, DWORD, void *);
BOOL W32API DdeEnableCallback(DWORD, uintptr_t, UINT);
BOOL W32API DdeAbandonTransaction(DWORD, uintptr_t, DWORD);
BOOL W32API DdePostAdvise(DWORD, uintptr_t, uintptr_t);
uintptr_t W32API DdeReconnect(uintptr_t);
static uintptr_t r4_dde_server_conv;
static unsigned r4_dde_executes;
static void *W32API r4_dde_server(UINT type, UINT format, void *conv, uintptr_t a, uintptr_t b, void *data,
                                  uintptr_t x, uintptr_t y) {
  (void)format; (void)a; (void)b; (void)data; (void)x; (void)y;
  if (type == 0x1062u) return (void *)1;                              /* XTYP_CONNECT */
  if (type == 0x8072u) { r4_dde_server_conv = (uintptr_t)conv; return 0; } /* XTYP_CONNECT_CONFIRM */
  if (type == 0x4050u) { r4_dde_executes++; return (void *)(uintptr_t)0x8000u; }
  return 0;
}
static void *W32API r4_dde_client(UINT t, UINT f, void *c, uintptr_t a, uintptr_t b, void *d, uintptr_t x, uintptr_t y) {
  (void)t; (void)f; (void)c; (void)a; (void)b; (void)d; (void)x; (void)y;
  return 0;
}
static DWORD r4_dde_serve(void) {
  ui_kernel_switch(2);
  DWORD server = 0;
  CHECK(!DdeInitializeA(&server, r4_dde_server, 0, 0));
  uintptr_t name = DdeCreateStringHandleA(server, "W32R4SRV", 1004);
  CHECK(name && DdeNameService(server, name, 0, 1) && DdeFreeStringHandle(server, name));
  ui_kernel_switch(0);
  return server;
}
static void test_w32r4_dde(void) {
  DWORD server = r4_dde_serve(), client = 0;
  CHECK(!DdeInitializeA(&client, r4_dde_client, 0x10 /* APPCMD_CLIENTONLY */, 0));
  /* DdeKeepStringHandle: one more reference, released by one more DdeFreeStringHandle. */
  uintptr_t kept = DdeCreateStringHandleA(client, "w32r4 kept string", 1004);
  char text[64];
  CHECK(kept && DdeKeepStringHandle(client, kept) && DdeFreeStringHandle(client, kept));
  CHECK(DdeQueryStringA(client, kept, text, sizeof(text), 1004) == 17 && DdeFreeStringHandle(client, kept));
  CHECK(!DdeQueryStringA(client, kept, text, sizeof(text), 1004) && !DdeKeepStringHandle(client, kept));
  CHECK(!DdeKeepStringHandle(0xdead, kept));
  /* DdeAddData: writes at an offset, growing the object; the handle is unchanged. */
  uintptr_t data = DdeCreateDataHandle(client, "abc", 4, 0, 0, 1, 0);
  uint8_t bytes[16];
  CHECK(data && DdeAddData(data, "XY", 2, 6) == data && DdeGetData(data, 0, 0, 0) == 8);
  CHECK(DdeGetData(data, bytes, sizeof(bytes), 0) == 8 && !memcmp(bytes, "abc\0\0\0XY", 8));
  CHECK(DdeAddData(data, "Q", 1, 0) == data && DdeGetData(data, bytes, sizeof(bytes), 0) == 8 && bytes[0] == 'Q');
  CHECK(!DdeAddData(0x1234, "Q", 1, 0) && DdeFreeDataHandle(data));
  /* A conversation: user handle, CONVINFO. */
  uintptr_t app = DdeCreateStringHandleA(client, "w32r4srv", 1004), topic = DdeCreateStringHandleA(client, "System", 1004);
  peer = 2;
  ui_kernel_schedule(schedule_peer);
  uintptr_t conv = DdeConnect(client, app, topic, 0);
  CHECK(conv && r4_dde_server_conv);
  CHECK(DdeSetUserHandle(conv, 0xffffffffu /* QID_SYNC */, 0x1234));
  CHECK(!DdeSetUserHandle(conv, 5, 1) && DdeGetLastError(client) == 0x4011 /* DMLERR_UNFOUND_QUEUE_ID */);
  CHECK(!DdeSetUserHandle(0x5fffffff, 0xffffffffu, 1));
  uint8_t info[100];
  memset(info, 0x5a, sizeof(info));
  w32_put32(info, 96);
  CHECK(DdeQueryConvInfo(conv, 0xffffffffu, info) == 96 && w32_u32(info) == 96 && w32_u32(info + 4) == 0x1234);
  CHECK((w32_u32(info + 36) & 0x11u) == 0x11u /* ST_CLIENT | ST_CONNECTED */ && w32_u32(info + 40) == 2 /* XST_CONNECTED */);
  CHECK(DdeQueryStringA(client, w32_u32(info + 20), text, sizeof(text), 1004) == 6 && !strcmp(text, "System"));
  CHECK(DdeQueryStringA(client, w32_u32(info + 12), text, sizeof(text), 1004) == 8 && !u32_stricmp(text, "W32R4SRV"));
  CHECK(w32_u32(info + 92) && IsWindow((HWND)(uintptr_t)w32_u32(info + 92)) && info[96] == 0x5a);
  memset(info, 0x5a, sizeof(info));
  w32_put32(info, 8);
  CHECK(DdeQueryConvInfo(conv, 0xffffffffu, info) == 8 && w32_u32(info + 4) == 0x1234 && info[8] == 0x5a);
  CHECK(!DdeQueryConvInfo(conv, 7, info) && !DdeQueryConvInfo(0, 0xffffffffu, info));
  w32_put32(info, 96);
  CHECK(DdeQueryConvInfo(r4_dde_server_conv, 0xffffffffu, info) == 96 && !(w32_u32(info + 36) & 0x10u));
  /* DdeEnableCallback: a disabled server answers busy (this transport cannot queue), EC_QUERYWAITING FALSE. */
  char command[] = "[w32r4()]";
  DWORD result = 0;
  CHECK(DdeClientTransaction(command, sizeof(command), conv, 0, 0, 0x4050u, 100, &result) && result == 0x8000u);
  CHECK(!DdeEnableCallback(client, conv, 2 /* EC_QUERYWAITING */) && !DdeEnableCallback(client, 0, 2));
  CHECK(!DdeEnableCallback(client, conv, 0x55) && !DdeEnableCallback(0xdead, 0, 0));
  CHECK(DdeEnableCallback(server, 0, 8 /* EC_DISABLE */));
  unsigned executes = r4_dde_executes;
  CHECK(!DdeClientTransaction(command, sizeof(command), conv, 0, 0, 0x4050u, 100, &result) &&
        DdeGetLastError(client) == 0x4001 /* DMLERR_BUSY */ && r4_dde_executes == executes);
  CHECK(DdeEnableCallback(server, 0, 0 /* EC_ENABLEALL */));
  CHECK(DdeEnableCallback(server, r4_dde_server_conv, 8) &&
        !DdeClientTransaction(command, sizeof(command), conv, 0, 0, 0x4050u, 100, &result));
  CHECK(DdeEnableCallback(server, r4_dde_server_conv, 0x80 /* EC_ENABLEONE */) &&
        DdeEnableCallback(server, r4_dde_server_conv, 0) &&
        DdeClientTransaction(command, sizeof(command), conv, 0, 0, 0x4050u, 100, &result) && result == 0x8000u);
  /* DdeAbandonTransaction: no asynchronous transactions; DdePostAdvise: no advise links. */
  CHECK(DdeAbandonTransaction(client, conv, 0) && DdeAbandonTransaction(client, 0, 0));
  uintptr_t item = DdeCreateStringHandleA(server, "Item", 1004);
  CHECK(DdePostAdvise(server, 0, item) && !DdePostAdvise(server, 0, 0) && !DdePostAdvise(0xdead, 0, item));
  CHECK(DdeFreeStringHandle(server, item));
  /* DdeReconnect: only after the server went away; the user handle moves to the new conversation. */
  CHECK(!DdeReconnect(conv));
  ui_kernel_switch(2);
  CHECK(DdeUninitialize(server));
  ui_kernel_switch(0);
  CHECK(!DdeReconnect(conv)); /* nobody serves W32R4SRV */
  server = r4_dde_serve();
  uintptr_t again = DdeReconnect(conv);
  CHECK(again && again != conv);
  w32_put32(info, 96);
  CHECK(DdeQueryConvInfo(again, 0xffffffffu, info) == 96 && w32_u32(info + 4) == 0x1234);
  CHECK(DdeClientTransaction(command, sizeof(command), again, 0, 0, 0x4050u, 100, &result) && result == 0x8000u);
  CHECK(DdeDisconnect(again) && DdeDisconnect(conv));
  ui_kernel_schedule(0);
  peer = 1;
  CHECK(DdeFreeStringHandle(client, app) && DdeFreeStringHandle(client, topic) && DdeUninitialize(client));
  ui_kernel_switch(2);
  CHECK(DdeUninitialize(server));
  ui_kernel_switch(0);
  puts("TRACE fx-gap61 w32r4 DDEML: KeepStringHandle, AddData, SetUserHandle, QueryConvInfo, EnableCallback, AbandonTransaction, PostAdvise, Reconnect");
}

/* ---- RegisterHotKey (w32r4 round 2): USER side over the fixture desktop ----------------------- */
BOOL W32API RegisterHotKey(HWND, int, UINT, UINT);
BOOL W32API UnregisterHotKey(HWND, int);
static BOOL r4_hotkey_reject;
static void r4_hotkey_hook(const struct ciuki_message *sent, BOOL after_result) {
  if (after_result && sent->data[1] == DESK_HOTKEY && r4_hotkey_reject)
    desk_put32(incoming[(in_tail - 1) % 256].data + 20, (DWORD)-17 /* -EEXIST */);
}
static const struct ciuki_message *r4_last_hotkey(UINT from) {
  const struct ciuki_message *found = 0;
  for (UINT k = from; k < outgoing_count; k++)
    if (outgoing[k].data[0] == DESK_V3_VERSION && outgoing[k].data[1] == DESK_HOTKEY)
      found = &outgoing[k];
  return found;
}
static void r4_hotkey_event(HWND window, UINT id, UINT lparam, DWORD tid) {
  CHECK(in_tail - in_head < 256);
  struct ciuki_message *m = &incoming[in_tail++ % 256];
  desk_v3_message(m, DESK_HOTKEY_PRESSED, 16, 0, 0, 0);
  desk_put32(m->data + 16, U32_PTR(window));
  desk_put32(m->data + 20, id);
  desk_put32(m->data + 24, lparam);
  desk_put32(m->data + 28, tid);
}
/* fx-sshchk round 5: Files' Folder Options changed; the desktop's
 * SETTING_CHANGED(SHELLSTATE) becomes WM_SETTINGCHANGE(0, "ShellState") for
 * every top-level window of the process (Wine's file dialog lists its folder
 * again), once each, never for a child. desk_parse refuses a malformed
 * record before USER32 sees it (tests/host/desktop/v3_test.c). */
static void r4_setting_event(UINT section, UINT flags, UINT value) {
  CHECK(in_tail - in_head < 256);
  struct ciuki_message *m = &incoming[in_tail++ % 256];
  desk_v3_message(m, DESK_SETTING_CHANGED, 12, 0, 0, 0);
  desk_put32(m->data + 16, section);
  desk_put32(m->data + 20, flags);
  desk_put32(m->data + 24, value);
}
static void test_w32r4_setting_changed(HWND top) {
  MSG msg;
  HWND popup = CreateWindowExA(0, "w32r4 ports", "", WS_POPUP, 0, 0, 10, 10, 0, 0, 0, 0);
  HWND child = CreateWindowExA(0, "w32r4 ports", "", WS_CHILD, 0, 0, 10, 10, top, 0, 0, 0);
  CHECK(popup && child);
  r4_settings = 0;
  r4_setting_event(DESK_SETTING_SHELLSTATE, DESK_SETTING_NOTIFY,
                   DESK_SHELLSTATE_KNOWN | DESK_SHELLSTATE_SHOW_HIDDEN);
  for (UINT i = 0; i < 4; i++)
    if (PeekMessageA(&msg, 0, 0, 0, PM_REMOVE))
      DispatchMessageA(&msg);
  UINT saw_top = 0, saw_popup = 0, saw_child = 0;
  CHECK(r4_settings <= 8);
  for (UINT i = 0; i < r4_settings; i++) {
    saw_top += r4_setting_window[i] == top;
    saw_popup += r4_setting_window[i] == popup;
    saw_child += r4_setting_window[i] == child;
  }
  CHECK(saw_top == 1 && saw_popup == 1 && !saw_child);
  CHECK(DestroyWindow(child) && DestroyWindow(popup));
  puts("TRACE fx-sshchk round 5 SETTING_CHANGED -> WM_SETTINGCHANGE \"ShellState\" to top-level windows only");
}
static void test_w32r4_hotkeys(HWND top) {
  MSG msg;
  r4_drain(0x312);
  UINT from = outgoing_count;
  CHECK(RegisterHotKey(top, 5, 2 | 4 /* MOD_CONTROL | MOD_SHIFT */, 'K'));
  const struct ciuki_message *sent = r4_last_hotkey(from);
  CHECK(sent && desk_get32(sent->data + 16) == 1 && desk_get32(sent->data + 20) == U32_PTR(top) &&
        desk_get32(sent->data + 24) == 5 && desk_get32(sent->data + 28) == 6 && desk_get32(sent->data + 32) == 'K' &&
        desk_get32(sent->data + 36) == GetCurrentThreadId() && !desk_get32(sent->data + 8));
  /* The desktop's HOTKEY_PRESSED becomes WM_HOTKEY in the window's queue (QS_HOTKEY). */
  r4_hotkey_event(top, 5, 6 | ('K' << 16), GetCurrentThreadId());
  CHECK(PeekMessageA(&msg, top, 0x312, 0x312, PM_REMOVE) && msg.hwnd == top && msg.wParam == 5 &&
        (DWORD)msg.lParam == (6u | ('K' << 16)));
  /* A thread hot key (NULL window) is posted to the registering thread. */
  CHECK(RegisterHotKey(0, 9, 1 /* MOD_ALT */, 0x7b /* VK_F12 */));
  r4_hotkey_event(0, 9, 1 | (0x7b << 16), GetCurrentThreadId());
  CHECK(PeekMessageA(&msg, 0, 0x312, 0x312, PM_REMOVE) && !msg.hwnd && msg.wParam == 9);
  r4_hotkey_event(top, 77, 2 | ('Z' << 16), GetCurrentThreadId()); /* not registered here: nothing */
  CHECK(!PeekMessageA(&msg, 0, 0x312, 0x312, PM_REMOVE));
  /* Registering the same window and id again replaces it (Wine register_hotkey). */
  CHECK(RegisterHotKey(top, 5, 2, 'L'));
  /* Refusals: a key another registration holds, another thread's window, no window, bad arguments. */
  r4_hotkey_reject = 1;
  desk_reply_hook = r4_hotkey_hook;
  SetLastError(0);
  CHECK(!RegisterHotKey(top, 6, 2, 'J') && GetLastError() == 1409 /* ERROR_HOTKEY_ALREADY_REGISTERED */);
  desk_reply_hook = 0;
  r4_hotkey_reject = 0;
  CHECK(!RegisterHotKey(windows[1], 1, 2, 'Q') && GetLastError() == 1408 /* ERROR_WINDOW_OF_OTHER_THREAD */);
  CHECK(!RegisterHotKey((HWND)(uintptr_t)0xdead0, 1, 2, 'Q') && GetLastError() == 1400);
  CHECK(!RegisterHotKey(top, 1, 0x10, 'Q') && GetLastError() == 87);
  CHECK(!RegisterHotKey(top, 1, 2, 0) && GetLastError() == 87);
  /* Unregister: once; then ERROR_HOTKEY_NOT_REGISTERED. */
  from = outgoing_count;
  CHECK(UnregisterHotKey(top, 5));
  sent = r4_last_hotkey(from);
  CHECK(sent && !desk_get32(sent->data + 16) && desk_get32(sent->data + 24) == 5);
  CHECK(!UnregisterHotKey(top, 5) && GetLastError() == 1419);
  CHECK(!UnregisterHotKey(top, 6) && GetLastError() == 1419);
  r4_hotkey_event(top, 5, 2 | ('L' << 16), GetCurrentThreadId());
  CHECK(!PeekMessageA(&msg, 0, 0x312, 0x312, PM_REMOVE));
  CHECK(UnregisterHotKey(0, 9));
  /* A destroyed window's hot keys are unregistered at the desktop. */
  HWND owner = CreateWindowExA(0, "w32r4 ports", "", WS_POPUP, 0, 0, 10, 10, 0, 0, 0, 0);
  CHECK(owner && RegisterHotKey(owner, 3, 8 /* MOD_WIN */, 'E'));
  from = outgoing_count;
  CHECK(DestroyWindow(owner));
  sent = r4_last_hotkey(from);
  CHECK(sent && !desk_get32(sent->data + 16) && desk_get32(sent->data + 20) == U32_PTR(owner) && desk_get32(sent->data + 24) == 3);
  puts("TRACE fx-gap61 w32r4 RegisterHotKey/UnregisterHotKey: desktop request, WM_HOTKEY to window and thread, replace, refusals, destroy");
}

static void test_w32r4(void) {
  test_w32r4_dde();
  ui_kernel_switch(0);
  ui_kernel_schedule(0);
  WNDCLASSA cls = {.lpfnWndProc = r4_proc, .cbClsExtra = 6, .lpszClassName = "w32r4 ports"};
  CHECK(RegisterClassA(&cls));
  HWND top = CreateWindowExA(0, cls.lpszClassName, "w32r4 caption",
                             WS_VISIBLE | WS_CAPTION | WS_SYSMENU | WS_VSCROLL, 120, 120, 200, 150, 0, 0, 0, 0);
  CHECK(top);

  /* GetCursorInfo: the foreground thread's cursor and show count, the pointer
   * (the calling thread's while the desktop has not activated a window of it). */
  CHECK(SetForegroundWindow(top));
  CHECK(!GetForegroundWindow() || GetWindowThreadProcessId(GetForegroundWindow(), 0) == GetCurrentThreadId());
  U32CURSORINFO ci = {.cbSize = sizeof(ci)};
  CHECK(GetCursorInfo(&ci) && ci.hCursor == GetCursor() && (ci.flags & U32_CURSOR_SHOWING));
  POINT pointer;
  CHECK(GetCursorPos(&pointer) && ci.ptScreenPos.x == pointer.x && ci.ptScreenPos.y == pointer.y);
  int count = ShowCursor(0);
  CHECK(GetCursorInfo(&ci) && !!(ci.flags & U32_CURSOR_SHOWING) == (count >= 0));
  while (ShowCursor(0) >= 0)
    ;
  CHECK(GetCursorInfo(&ci) && !(ci.flags & U32_CURSOR_SHOWING));
  while (ShowCursor(1) < count + 1)
    ;
  CHECK(!GetCursorInfo(0));
  puts("TRACE fx-gap61 w32r4 GetCursorInfo: foreground thread cursor, show count, pointer");
  /* fx-gamecursor: an exclusive DirectInput mouse is Wine 10.0's
   * ShowCursor(FALSE) at acquire and ShowCursor(TRUE) at unacquire
   * (dinput/mouse.c mouse_acquire/mouse_unacquire) for the window's thread:
   * ShowCursor's result, GetCursorInfo and the count USER publishes to the
   * desktop (DESK_SET_CURSOR third word) are one lower while it lasts. */
  {
    HWND saved_exclusive = u32_input_exclusive, saved_owner = u32_thread()->cursor_window;
    u32_thread()->cursor_window = top;   /* the pointer is over the game's window (WM_SETCURSOR owner) */
    ShowCursor(1);
    int base = ShowCursor(0);
    CHECK(base == 0);
    UINT before = sent_count(DESK_SET_CURSOR);
    CHECK(CiukiUserInputPointer(top, 3));   /* DirectInput: exclusive, relative */
    CHECK(GetCursorInfo(&ci) && !(ci.flags & U32_CURSOR_SHOWING));
    const struct ciuki_message *m = last_sent(DESK_SET_CURSOR);
    CHECK(sent_count(DESK_SET_CURSOR) == before + 1 && m && (int32_t)desk_get32(m->data + 16 + 8) == -1);
    CHECK(ShowCursor(0) == -2 && ShowCursor(1) == -1 && sent_count(DESK_SET_CURSOR) == before + 1);
    /* a game that forces the pointer back on during the acquisition */
    CHECK(ShowCursor(1) == 0 && sent_count(DESK_SET_CURSOR) == before + 2);
    CHECK(ShowCursor(0) == -1 && sent_count(DESK_SET_CURSOR) == before + 3);
    CHECK(CiukiUserInputPointer(top, 0));   /* unacquire */
    m = last_sent(DESK_SET_CURSOR);
    CHECK(sent_count(DESK_SET_CURSOR) == before + 4 && m && (int32_t)desk_get32(m->data + 16 + 8) == 0);
    CHECK(GetCursorInfo(&ci) && (ci.flags & U32_CURSOR_SHOWING));
    CHECK(ShowCursor(0) == -1 && ShowCursor(1) == 0);
    /* a nonexclusive reader leaves the count alone */
    CHECK(CiukiUserInputPointer(top, 1) && ShowCursor(0) == -1 && ShowCursor(1) == 0);
    CHECK(CiukiUserInputPointer(top, 0));
    u32_input_exclusive = saved_exclusive; u32_thread()->cursor_window = saved_owner;
    puts("PASS fx-gamecursor DirectInput exclusive: ShowCursor result, GetCursorInfo and the published count one lower while acquired");
  }

  /* GetGUIThreadInfo (Wine win.c: wrong cbSize fails). */
  U32GUITHREADINFO gi = {.cbSize = sizeof(gi) - 1};
  SetLastError(0);
  CHECK(!GetGUIThreadInfo(GetCurrentThreadId(), &gi) && GetLastError() == 87);
  gi.cbSize = sizeof(gi);
  SetFocus(top);
  CHECK(GetGUIThreadInfo(GetCurrentThreadId(), &gi) && gi.hwndFocus == GetFocus() &&
        gi.hwndActive == GetActiveWindow() && !gi.hwndCapture && !gi.hwndMenuOwner && !gi.hwndCaret);
  CHECK(CreateCaret(top, 0, 2, 10) && SetCaretPos(5, 6));
  SetCapture(top);
  CHECK(GetGUIThreadInfo(GetCurrentThreadId(), &gi) && gi.hwndCapture == top && gi.hwndCaret == top &&
        gi.rcCaret.left == 5 && gi.rcCaret.top == 6 && gi.rcCaret.right == 7 && gi.rcCaret.bottom == 16 &&
        (gi.flags & U32_GUI_CARETBLINKING));
  ReleaseCapture();
  CHECK(DestroyCaret());
  CHECK(GetGUIThreadInfo(GetCurrentThreadId(), &gi) && !gi.hwndCaret && !gi.hwndCapture);
  CHECK(GetGUIThreadInfo(0xdead, &gi) && !gi.hwndFocus && !gi.flags); /* Wine: no queue, empty and 1 */
  puts("TRACE fx-gap61 w32r4 GetGUIThreadInfo: focus, active, capture, caret, size check");

  /* GetTitleBarInfo (Wine win32u NtUserGetTitleBarInfo states). */
  U32TITLEBARINFO ti = {.cbSize = sizeof(ti) + 1};
  CHECK(!GetTitleBarInfo(top, &ti) && GetLastError() == 87);
  ti.cbSize = sizeof(ti);
  CHECK(GetTitleBarInfo(top, &ti));
  CHECK(ti.rgstate[0] == U32_STATE_FOCUSABLE && ti.rgstate[1] == U32_STATE_INVISIBLE &&
        ti.rgstate[2] == U32_STATE_INVISIBLE && ti.rgstate[3] == U32_STATE_INVISIBLE &&
        ti.rgstate[4] == U32_STATE_INVISIBLE && ti.rgstate[5] == 0);
  CHECK(ti.rcTitleBar.bottom - ti.rcTitleBar.top == GetSystemMetrics(4 /* SM_CYCAPTION */));
  RECT whole;
  GetWindowRect(top, &whole);
  CHECK(ti.rcTitleBar.top > whole.top && ti.rcTitleBar.left > whole.left && ti.rcTitleBar.right < whole.right);
  HWND boxes = CreateWindowExA(0x400 /* WS_EX_CONTEXTHELP */, cls.lpszClassName, "boxes",
                               WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, 0, 0, 100, 80, 0, 0, 0, 0);
  CHECK(boxes && GetTitleBarInfo(boxes, &ti) && ti.rgstate[2] == 0 &&
        ti.rgstate[3] == U32_STATE_UNAVAILABLE && ti.rgstate[4] == 0);
  CHECK(DestroyWindow(boxes));
  HWND bare = CreateWindowExA(0, cls.lpszClassName, "", WS_POPUP, 0, 0, 50, 50, 0, 0, 0, 0);
  CHECK(bare && GetTitleBarInfo(bare, &ti) && ti.rgstate[0] == (U32_STATE_FOCUSABLE | U32_STATE_INVISIBLE));
  puts("TRACE fx-gap61 w32r4 GetTitleBarInfo: caption band and button states");

  /* FlashWindowEx (Wine win.c test_FlashWindowEx). */
  U32FLASHWINFO fi = {.cbSize = sizeof(fi), .dwFlags = 2 /* FLASHW_TRAY */ | 4 /* FLASHW_TIMER */, .uCount = 3,
                      .dwTimeout = 200};
  SetLastError(0);
  CHECK(!FlashWindowEx(&fi) && GetLastError() == 87); /* hwnd NULL */
  fi.hwnd = bare;
  CHECK(!FlashWindowEx(0) && GetLastError() == 998);
  fi.cbSize = sizeof(fi) - 1;
  CHECK(!FlashWindowEx(&fi) && GetLastError() == 87);
  fi.cbSize = sizeof(fi) + 1;
  CHECK(!FlashWindowEx(&fi) && GetLastError() == 87);
  fi.cbSize = sizeof(fi);
  CHECK(!FlashWindowEx(&fi)); /* not flashing before */
  CHECK(FlashWindowEx(&fi));  /* flashing now */
  fi.dwFlags = 0;             /* FLASHW_STOP */
  FlashWindowEx(&fi);
  CHECK(fi.cbSize == sizeof(fi) && fi.hwnd == bare && fi.uCount == 3 && fi.dwTimeout == 200);
  CHECK(DestroyWindow(bare));
  CHECK(!FlashWindowEx(&fi) && GetLastError() == 87);
  puts("TRACE fx-gap61 w32r4 FlashWindowEx: Wine conformance cases");

  /* GetScrollBarInfo (Wine scroll.c test_GetScrollBarInfo). */
  CHECK(SetScrollRange(top, SB_VERT, 0, 100, 0));
  U32SCROLLBARINFO si = {.cbSize = sizeof(si)};
  CHECK(GetScrollBarInfo(top, U32_OBJID_VSCROLL, &si));
  RECT client;
  GetClientRect(top, &client);
  POINT origin = {0, 0};
  ClientToScreen(top, &origin);
  CHECK(si.rcScrollBar.left == origin.x + client.right && si.rcScrollBar.top == origin.y &&
        si.rcScrollBar.bottom == origin.y + client.bottom && si.rcScrollBar.right > si.rcScrollBar.left);
  CHECK(si.rgstate[0] == 0 && si.rgstate[2] == U32_STATE_INVISIBLE && si.rgstate[4] == 0);
  CHECK(si.xyThumbTop > 0 && si.dxyLineButton > 0 && si.xyThumbBottom == si.xyThumbTop + si.dxyLineButton);
  CHECK(SetScrollPos(top, SB_VERT, 100, 0) == 0 && GetScrollBarInfo(top, U32_OBJID_VSCROLL, &si) &&
        si.rgstate[2] == 0 && si.rgstate[4] == U32_STATE_INVISIBLE);
  CHECK(GetScrollBarInfo(top, U32_OBJID_HSCROLL, &si) && (si.rgstate[0] & U32_STATE_INVISIBLE));
  CHECK(!GetScrollBarInfo(top, 0 /* OBJID_WINDOW */, &si));
  si.cbSize = 0;
  CHECK(!GetScrollBarInfo(top, U32_OBJID_VSCROLL, &si));
  HWND bar = CreateWindowExA(0, "ScrollBar", "", WS_CHILD | WS_VISIBLE, 4, 4, 120, 16, top, 0, 0, 0);
  CHECK(bar);
  si.cbSize = sizeof(si);
  RECT bar_rect;
  GetWindowRect(bar, &bar_rect);
  CHECK(GetScrollBarInfo(bar, U32_OBJID_CLIENT, &si) && EqualRect(&bar_rect, &si.rcScrollBar) &&
        !(si.rgstate[0] & (U32_STATE_INVISIBLE | U32_STATE_OFFSCREEN)));
  CHECK(MoveWindow(bar, 9, 9, 120, 16, 1));
  OffsetRect(&bar_rect, 5, 5);
  CHECK(GetScrollBarInfo(bar, U32_OBJID_CLIENT, &si) && EqualRect(&bar_rect, &si.rcScrollBar));
  CHECK(DestroyWindow(bar));
  puts("TRACE fx-gap61 w32r4 GetScrollBarInfo: window bars and SCROLLBAR control, screen coordinates, states");

  /* SendMessageCallback: same thread at once; another thread from the next
   * message retrieval; pointer messages refused. */
  r4_calls = 0;
  CHECK(SendMessageCallbackA(top, WM_USER + 40, 0, 0, r4_callback, 0x55));
  CHECK(r4_calls == 1 && r4_hwnd == top && r4_msg == WM_USER + 40 && r4_data == 0x55 && r4_result == 66);
  CHECK(r4_flags_entry == 0); /* ISMEX_NOSEND */
  CHECK(SendMessageCallbackW(top, WM_USER + 40, 0, 0, r4_callback, 0x56) && r4_calls == 2 && r4_result == 66);
  CHECK(!SendMessageCallbackA(top, WM_SETTEXT, 0, (LPARAM) "x", r4_callback, 0) && GetLastError() == 1159);
  CHECK(!SendMessageCallbackA((HWND)(uintptr_t)0xdead0, WM_USER, 0, 0, r4_callback, 0) && GetLastError() == 1400);
  MSG msg;
  CHECK(SendMessageCallbackA(windows[1], WM_USER + 3, 0, 0, r4_callback, 0x77));
  CHECK(r4_calls == 2);
  CHECK(!PeekMessageA(&msg, 0, WM_USER + 200, WM_USER + 200, PM_REMOVE) && r4_calls == 2); /* not answered yet */
  ui_kernel_switch(1);
  PeekMessageA(&msg, 0, 0, 0, QS_SENDMESSAGE << 16); /* the fixture procedure replies 33 early */
  ui_kernel_switch(0);
  CHECK(!PeekMessageA(&msg, 0, WM_USER + 200, WM_USER + 200, PM_REMOVE));
  CHECK(r4_calls == 3 && r4_hwnd == windows[1] && r4_msg == WM_USER + 3 && r4_data == 0x77 && r4_result == 33);
  CHECK(SendMessageCallbackA(windows[1], WM_USER + 7, 0, 0, r4_callback, 0x78));
  ui_kernel_switch(1);
  PeekMessageA(&msg, 0, 0, 0, QS_SENDMESSAGE << 16);
  ui_kernel_switch(0);
  CHECK(WaitMessage() && r4_calls == 4 && r4_result == 0x103 && r4_data == 0x78);
  puts("TRACE fx-gap61 w32r4 SendMessageCallback: same thread at once, other thread from PeekMessage/WaitMessage");

  /* InSendMessageEx: ISMEX_SEND from another thread, ISMEX_REPLIED after ReplyMessage. */
  ui_kernel_switch(1);
  HWND remote = CreateWindowExA(0, cls.lpszClassName, "", WS_POPUP, 0, 0, 10, 10, 0, 0, 0, 0);
  CHECK(remote);
  ui_kernel_switch(0);
  ui_kernel_schedule(schedule_peer);
  r4_flags_entry = r4_flags_replied = 0xffff;
  CHECK(SendMessageA(remote, WM_USER + 40, 1, 0) == 77);
  ui_kernel_schedule(0);
  CHECK(r4_flags_entry == 1 /* ISMEX_SEND */ && r4_flags_replied == 9 /* ISMEX_SEND | ISMEX_REPLIED */);
  CHECK(SendMessageA(top, WM_USER + 40, 0, 0) == 66 && r4_flags_entry == 0);
  puts("TRACE fx-gap61 w32r4 InSendMessageEx: NOSEND, SEND, SEND|REPLIED");

  /* Message extra information. */
  SetMessageExtraInfo(0);
  CHECK(SetMessageExtraInfo(0x1357) == 0 && GetMessageExtraInfo() == 0x1357);
  CHECK(PostMessageA(top, WM_USER + 202, 0, 0) && PeekMessageA(&msg, top, WM_USER + 202, WM_USER + 202, PM_REMOVE));
  CHECK(GetMessageExtraInfo() == 0);
  CHECK(SetMessageQueue(100));

  /* GetInputState: keyboard input waiting in the queue, not consumed by the query. */
  r4_drain(0);
  CHECK(!GetInputState());
  SetFocus(top);
  input_event(u32_window(top), CIUKI_INPUT_KEY, 0x1e, 1);
  CHECK(GetInputState() && GetInputState());
  input_event(u32_window(top), CIUKI_INPUT_KEY, 0x1e, 0);
  for (UINT guard = 0; guard < 100 && PeekMessageA(&msg, 0, 0, 0, PM_REMOVE); guard++)
    ;
  CHECK(!GetInputState());
  puts("TRACE fx-gap61 w32r4 Get/SetMessageExtraInfo, GetInputState, SetMessageQueue");

  /* BroadcastSystemMessage (Wine broadcast.c test_parameters). */
  DWORD recipients = 8; /* BSM_APPLICATIONS */
  SetLastError(0);
  CHECK(!BroadcastSystemMessageA(0x80000000u, &recipients, WM_NULL, 0, 0) && GetLastError() == 87);
  CHECK(!BroadcastSystemMessageW(0x80000000u, &recipients, WM_NULL, 0, 0) && GetLastError() == 87);
  UINT posted = RegisterWindowMessageA("fx-gap61 w32r4 broadcast");
  CHECK(BroadcastSystemMessageA(0x10u /* BSF_POSTMESSAGE */, &recipients, posted, 7, 8) == 1);
  CHECK(PeekMessageA(&msg, top, posted, posted, PM_REMOVE) && msg.wParam == 7 && msg.lParam == 8);
  for (UINT t = 1; t < 3; t++) {
    ui_kernel_switch(t);
    r4_drain(posted);
    ui_kernel_switch(0);
  }
  r4_drain(posted);
  /* BSF_QUERY: a window answering BROADCAST_QUERY_DENY fails the broadcast; skipping this
   * process (BSF_IGNORECURRENTTASK) it succeeds. BSF_FORCEIFHUNG: the fixture's windows of
   * threads that do not run here time out and are passed over. */
  CHECK(BroadcastSystemMessageA(0x1u | 0x20u, &recipients, WM_USER + 41, 0, 0) == 0);
  CHECK(BroadcastSystemMessageA(0x1u | 0x2u | 0x20u, &recipients, WM_USER + 41, 0, 0) == 1);
  CHECK(BroadcastSystemMessageW(0x1u | 0x2u | 0x20u, 0, WM_USER + 41, 0, 0) == 1);
  puts("TRACE fx-gap61 w32r4 BroadcastSystemMessage: flags, posted to top-level windows, query");

  /* Properties: EnumPropsEx order-independent contents, atoms, removal while enumerating. */
  r4_prop_window = top;
  CHECK(EnumPropsExA(top, r4_enum_ex_a, 0x1234) == -1); /* no properties */
  CHECK(SetPropA(top, "alpha", (HANDLE)1) && SetPropA(top, "beta", (HANDLE)2) &&
        SetPropA(top, (const char *)(uintptr_t)0x42, (HANDLE)4));
  r4_props = 0; r4_prop_sum = 0; r4_saw_atom = 0;
  CHECK(EnumPropsExA(top, r4_enum_ex_a, 0x1234) == 1 && r4_props == 3 && r4_prop_sum == 7 && r4_saw_atom);
  CHECK(!GetPropA(top, "beta"));
  r4_props = 0;
  CHECK(EnumPropsExW(top, r4_enum_ex_w, 0) == 1 && r4_props == 2);
  r4_props = 0;
  CHECK(EnumPropsA(top, r4_enum_a) == 0 && r4_props == 1);
  r4_props = 0;
  CHECK(EnumPropsW(top, r4_enum_w) == 1 && r4_props == 2);
  CHECK(EnumPropsA((HWND)(uintptr_t)0xdead0, r4_enum_a) == -1);
  RemovePropA(top, "alpha");
  RemovePropA(top, (const char *)(uintptr_t)0x42);
  puts("TRACE fx-gap61 w32r4 EnumProps(Ex)A/W: names, atoms, stop, removal during enumeration");

  /* GetWindowModuleFileName (Wine win.c test_GetWindowModuleFileName); the fixture's kernel32
   * GetModuleFileNameA (absent when the modules are external). */
#ifndef U32_TEST_EXTERNAL_MODULES
  BOOL saved_help = host_help;
  const char *saved_file = host_module_file;
  host_help = 1;
  host_module_file = "C:\\GAMES\\W32R4.EXE";
  char path[64];
  CHECK(GetWindowModuleFileNameA(top, path, sizeof(path)) == 18 && !strcmp(path, "C:\\GAMES\\W32R4.EXE"));
  WCHAR wpath[64];
  CHECK(GetWindowModuleFileNameW(top, wpath, 64) == 18 && wpath[0] == 'C' && wpath[17] == 'E' && !wpath[18]);
  SetLastError(0xdeadbeef);
  CHECK(!GetWindowModuleFileNameA((HWND)(uintptr_t)0xdeadbeef, path, sizeof(path)) && GetLastError() == 1400);
  host_help = saved_help;
  host_module_file = saved_file;
  puts("TRACE fx-gap61 w32r4 GetWindowModuleFileNameA/W");
#endif

  /* RealChildWindowFromPoint skips invisible children; ChildWindowFromPointEx(CWP_ALL) does not. */
  HWND hidden = CreateWindowExA(0, cls.lpszClassName, "", WS_CHILD, 60, 10, 30, 30, top, 0, 0, 0);
  HWND shown = CreateWindowExA(0, cls.lpszClassName, "", WS_CHILD | WS_VISIBLE, 10, 60, 30, 30, top, 0, 0, 0);
  CHECK(hidden && shown);
  CHECK(RealChildWindowFromPoint(top, (POINT){70, 20}) == top);
  CHECK(ChildWindowFromPointEx(top, (POINT){70, 20}, 0) == hidden);
  CHECK(RealChildWindowFromPoint(top, (POINT){20, 70}) == shown);
  CHECK(!RealChildWindowFromPoint(top, (POINT){-5, -5}));
  CHECK(DestroyWindow(hidden));

  /* GetClassWord/SetClassWord: class extra bytes, GCW_* fields, ERROR_INVALID_INDEX. */
  CHECK(SetClassWord(top, 2, 0x1234) == 0 && GetClassWord(top, 2) == 0x1234 &&
        SetClassWord(top, 4, 0xbeef) == 0 && GetClassWord(top, 4) == 0xbeef);
  CHECK(GetClassLongA(top, 2) == 0xbeef1234u);
  SetLastError(0);
  CHECK(!GetClassWord(top, 5) && GetLastError() == 1413);
  CHECK(!SetClassWord(top, 5, 1) && GetLastError() == 1413);
  CHECK(GetClassWord(top, -32 /* GCW_ATOM */) == (uint16_t)GetClassLongA(top, -32) && GetClassWord(top, -32));
  CHECK(!GetClassWord((HWND)(uintptr_t)0xdead0, 0) && GetLastError() == 1400);
  puts("TRACE fx-gap61 w32r4 RealChildWindowFromPoint, Get/SetClassWord");

  /* Placement: Get/SetInternalWindowPos, AnimateWindow, SwitchToThisWindow. */
  RECT normal;
  POINT minimum;
  CHECK(GetInternalWindowPos(shown, &normal, &minimum) == 1 /* SW_SHOWNORMAL */ &&
        normal.left == 10 && normal.top == 60 && normal.right == 40 && normal.bottom == 90);
  RECT moved = {12, 50, 52, 70};
  SetInternalWindowPos(shown, 1, &moved, 0);
  RECT now;
  GetWindowRect(shown, &now);
  POINT corner = {now.left, now.top};
  ScreenToClient(top, &corner);
  CHECK(corner.x == 12 && corner.y == 50 && now.right - now.left == 40 && now.bottom - now.top == 20);
  CHECK(!AnimateWindow(hidden = CreateWindowExA(0, cls.lpszClassName, "", WS_CHILD, 0, 0, 5, 5, top, 0, 0, 0),
                       200, 0x10000u /* AW_HIDE */) && GetLastError() == 87);
  CHECK(AnimateWindow(hidden, 200, 0x40000u /* AW_SLIDE */) && IsWindowVisible(hidden));
  CHECK(!AnimateWindow(hidden, 200, 0) && GetLastError() == 87);
  CHECK(AnimateWindow(hidden, 200, 0x10000u) && !IsWindowVisible(hidden));
  CHECK(!AnimateWindow((HWND)(uintptr_t)0xdead0, 0, 0) && GetLastError() == 87);
  CHECK(DestroyWindow(hidden));
  HWND kid = CreateWindowExA(0, cls.lpszClassName, "kid", WS_CHILD | WS_VISIBLE | WS_CAPTION | WS_MINIMIZEBOX,
                             0, 0, 80, 60, top, 0, 0, 0);
  CHECK(kid);
  ShowWindow(kid, 6 /* SW_MINIMIZE */);
  CHECK(IsIconic(kid));
  SwitchToThisWindow(kid, 1);
  CHECK(!IsIconic(kid));
  puts("TRACE fx-gap61 w32r4 Get/SetInternalWindowPos, AnimateWindow, SwitchToThisWindow");

  /* Tile/CascadeChildWindows are TileWindows/CascadeWindows of the parent. */
  HWND second = CreateWindowExA(0, cls.lpszClassName, "kid 2", WS_CHILD | WS_VISIBLE | WS_CAPTION, 20, 20, 80, 60,
                                top, 0, 0, 0);
  CHECK(second);
  DestroyWindow(shown);
  UINT tiled = TileChildWindows(top, 0);
  CHECK(tiled == TileWindows(top, 0, 0, 0, 0) && tiled >= 2);
  UINT cascaded = CascadeChildWindows(top, 0);
  CHECK(cascaded == CascadeWindows(top, 0, 0, 0, 0) && cascaded >= 2);
  CHECK(DestroyWindow(second) && DestroyWindow(kid));
  puts("TRACE fx-gap61 w32r4 TileChildWindows, CascadeChildWindows");

  /* SetWindowsHookW: a thread hook of the calling thread. */
  r4_hook_calls = 0;
  HANDLE hook = SetWindowsHookW(3 /* WH_GETMESSAGE */, r4_hook);
  CHECK(hook);
  CHECK(PostMessageA(top, WM_USER + 203, 0, 0) && PeekMessageA(&msg, top, WM_USER + 203, WM_USER + 203, PM_REMOVE));
  CHECK(r4_hook_calls >= 1 && UnhookWindowsHookEx(hook));

  /* EditWndProc is the EDIT class procedure. */
  HWND edit = CreateWindowExA(0, "EDIT", "", WS_CHILD, 0, 0, 80, 20, top, 0, 0, 0);
  CHECK(edit && EditWndProc(edit, WM_SETTEXT, 0, (LPARAM) "edit text"));
  char text[32];
  CHECK(GetWindowTextA(edit, text, sizeof(text)) == 9 && !strcmp(text, "edit text"));
  CHECK(EditWndProc(edit, 0x0e /* WM_GETTEXTLENGTH */, 0, 0) == 9);
  CHECK(DestroyWindow(edit));
  puts("TRACE fx-gap61 w32r4 SetWindowsHookW, EditWndProc");

  /* Menus: ChangeMenuA/W in each mode, MenuItemFromPoint on the menu bar. */
  HMENU menu = CreateMenu();
  CHECK(menu);
  CHECK(ChangeMenuA(menu, 0, "&File", 10, 0x100u /* MF_APPEND */) && GetMenuItemCount(menu) == 1);
  CHECK(ChangeMenuA(menu, 0, "&Edit", 11, 0x100u) && GetMenuItemCount(menu) == 2);
  CHECK(ChangeMenuA(menu, 0, "&Open", 12, 0x400u /* MF_INSERT | MF_BYPOSITION */) && GetMenuItemID(menu, 0) == 12);
  CHECK(ChangeMenuA(menu, 11, "&Change", 13, 0x80u /* MF_CHANGE */) && GetMenuItemID(menu, 2) == 13);
  GetMenuStringA(menu, 13, text, sizeof(text), 0);
  CHECK(!strcmp(text, "&Change"));
  static const WCHAR view[] = {'&', 'V', 'i', 'e', 'w', 0};
  CHECK(ChangeMenuW(menu, 0, view, 14, 0x100u) && GetMenuItemCount(menu) == 4);
  CHECK(ChangeMenuA(menu, 0, 0, 0, 0x200u | 0x400u /* MF_DELETE | MF_BYPOSITION */) && GetMenuItemCount(menu) == 3);
  CHECK(ChangeMenuA(menu, 99, 0, 14, 0x1000u /* MF_REMOVE, by command */) && GetMenuItemCount(menu) == 2);
  CHECK(SetMenu(top, menu));
  RECT item;
  CHECK(GetMenuItemRect(top, menu, 1, &item));
  CHECK(MenuItemFromPoint(top, menu, (POINT){(item.left + item.right) / 2, (item.top + item.bottom) / 2}) == 1);
  CHECK(MenuItemFromPoint(0, menu, (POINT){item.left, item.top}) == 1);
  CHECK(MenuItemFromPoint(top, menu, (POINT){item.left - 1000, item.top}) == -1);
  CHECK(MenuItemFromPoint(top, (HMENU)(uintptr_t)0xdead0, (POINT){0, 0}) == -1);
  puts("TRACE fx-gap61 w32r4 ChangeMenuA/W, MenuItemFromPoint");

  /* Captions and the desktop. */
  HDC dc = GetDC(top);
  CHECK(dc);
  RECT band = {0, 0, 150, 18};
  CHECK(DrawCaption(top, dc, &band, 1u | 4u | 8u | 0x20u /* DC_ACTIVE | DC_ICON | DC_TEXT | DC_GRADIENT */));
  CHECK(DrawCaptionTempA(top, dc, &band, 0, 0, "temp caption", 8u | 0x10u /* DC_TEXT | DC_INBUTTON */));
  static const WCHAR caption[] = {'w', 'i', 'd', 'e', 0};
  CHECK(DrawCaptionTempW(top, dc, &band, 0, 0, caption, 8u | 2u /* DC_TEXT | DC_SMALLCAP */));
  CHECK(!DrawCaption(top, dc, 0, 8u));
  CHECK(PaintDesktop(dc));
  ReleaseDC(top, dc);
  CHECK(SetDeskWallpaper(""));
  puts("TRACE fx-gap61 w32r4 DrawCaption, DrawCaptionTempA/W, PaintDesktop, SetDeskWallpaper");

  /* Input and error helpers. */
  BOOL swapped = GetSystemMetrics(23 /* SM_SWAPBUTTON */) != 0;
  CHECK(SwapMouseButton(1) == swapped && GetSystemMetrics(23) == 1);
  CHECK(SwapMouseButton(swapped) == 1 && (GetSystemMetrics(23) != 0) == swapped);
  CHECK(GetKBCodePage() == GetOEMCP());
  SetLastErrorEx(0x1234, 1 /* SLE_ERROR */);
  CHECK(GetLastError() == 0x1234);

  /* LookupIconIdFromDirectory(Ex): Wine's best-size, best-depth choice. */
  static const uint8_t icons[6 + 4 * 14] = {
      0, 0, 1, 0, 4, 0,
      16, 16, 16, 0, 1, 0, 4, 0, 0, 1, 0, 0, 1, 0,
      32, 32, 16, 0, 1, 0, 4, 0, 0, 2, 0, 0, 2, 0,
      32, 32, 0, 0, 1, 0, 8, 0, 0, 4, 0, 0, 3, 0,
      48, 48, 0, 0, 1, 0, 8, 0, 0, 8, 0, 0, 4, 0};
  int display_bpp = 0;
  {
    HDC screen = GetDC(0);
    const struct u32_graphics *g = u32_graphics();
    display_bpp = screen && g && g->device_caps ? g->device_caps(U32_PTR(screen), 12) : 32;
    if (screen)
      ReleaseDC(0, screen);
  }
  CHECK(LookupIconIdFromDirectoryEx(icons, 1, 32, 32, 0) == (display_bpp >= 6 ? 3 : 2));
  CHECK(LookupIconIdFromDirectoryEx(icons, 1, 32, 32, 1 /* LR_MONOCHROME */) == 2);
  CHECK(LookupIconIdFromDirectoryEx(icons, 1, 16, 16, 0) == 1);
  CHECK(LookupIconIdFromDirectoryEx(icons, 1, 44, 44, 0) == 4);
  /* 40x40: 32x32 and 48x48 are equally close; the depth closest to the display decides, a tie
   * keeps the first entry (Wine CURSORICON_FindBestIcon). */
  CHECK(LookupIconIdFromDirectoryEx(icons, 1, 40, 40, 0) == (display_bpp >= 6 ? 3 : 2));
  CHECK(LookupIconIdFromDirectory((uint8_t *)icons, 1) == LookupIconIdFromDirectoryEx(icons, 1, 0, 0, 0));
  static const uint8_t cursors[6 + 2 * 14] = {
      0, 0, 2, 0, 2, 0,
      32, 0, 64, 0, 1, 0, 1, 0, 0, 1, 0, 0, 7, 0,
      48, 0, 96, 0, 1, 0, 1, 0, 0, 1, 0, 0, 8, 0};
  CHECK(LookupIconIdFromDirectory((uint8_t *)cursors, 0) == 7);
  CHECK(LookupIconIdFromDirectoryEx(cursors, 0, 64, 64, 0) == 8);
  CHECK(LookupIconIdFromDirectoryEx(cursors, 0, 16, 16, 0) == 7); /* smallest larger one */
  uint8_t bad[sizeof(icons)];
  memcpy(bad, icons, sizeof(bad));
  bad[0] = 1;
  CHECK(!LookupIconIdFromDirectoryEx(bad, 1, 32, 32, 0) && !LookupIconIdFromDirectory(0, 1));
  puts("TRACE fx-gap61 w32r4 SwapMouseButton, GetKBCodePage, SetLastErrorEx, LookupIconIdFromDirectory(Ex)");

  /* Display settings, ANSI forms (Wine monitor.c, sysparams.c), over the fixture display
   * (800x600x32, test_quake3). */
  BOOL saved_modules = host_modules;
  host_modules = 1;
  uint8_t mode[156] = {0};
  w32_put16(mode + 36, sizeof(mode));
  CHECK(EnumDisplaySettingsA(0, 0xffffffffu, mode));
  uint8_t ex[156] = {0};
  w32_put16(ex + 36, sizeof(ex));
  CHECK(EnumDisplaySettingsExA(0, 0xffffffffu, ex, 0) && w32_u16(ex + 36) == 124);
  CHECK(w32_u32(ex + 104) == 32 && w32_u32(ex + 108) == 800 && w32_u32(ex + 112) == 600 && w32_u32(ex + 120) == 60);
  CHECK(w32_u32(ex + 104) == w32_u32(mode + 104) && w32_u32(ex + 108) == w32_u32(mode + 108) &&
        w32_u32(ex + 112) == w32_u32(mode + 112) && (w32_u32(ex + 40) & 0x1c0000u) == 0x1c0000u);
  CHECK(!strcmp((char *)ex, "DISPLAY"));
  CHECK(ChangeDisplaySettingsExA("invalid", mode, 0, 2 /* CDS_TEST */, 0) == -5 /* DISP_CHANGE_BADPARAM */);
  CHECK(ChangeDisplaySettingsExA("\\\\.\\DISPLAY1\\Monitor0", mode, 0, 2, 0) == -5);
  w32_put16(mode + 38, 1); /* dmDriverExtra, not changed by the Ex form */
  uint8_t with_extra[160] = {0};
  memcpy(with_extra, mode, sizeof(mode));
  CHECK(ChangeDisplaySettingsExA(0, with_extra, 0, 2, 0) == 0 && w32_u16(with_extra + 38) == 1);
  w32_put16(with_extra + 36, 0);
  CHECK(ChangeDisplaySettingsExA(0, with_extra, 0, 2, 0) == 0); /* dmSize 0 reports success */
  uint8_t device[424] = {0};
  w32_put32(device, sizeof(device));
  CHECK(EnumDisplayDevicesA(0, 0, device, 0) && !strcmp((char *)device + 4, "\\\\.\\DISPLAY1") &&
        w32_u32(device + 164) == 5 && device[36] && device[168]);
  CHECK(!EnumDisplayDevicesA(0, 1, device, 0));
  uint8_t short_record[424];
  memset(short_record, 0x5a, sizeof(short_record));
  w32_put32(short_record, 168);
  CHECK(EnumDisplayDevicesA(0, 0, short_record, 0) && short_record[168] == 0x5a); /* no DeviceID */
  CHECK(EnumDisplayDevicesA("\\\\.\\DISPLAY1", 0, device, 0) && !strcmp((char *)device + 4, "\\\\.\\DISPLAY1\\Monitor0"));
  host_modules = saved_modules;
  puts("TRACE fx-gap61 w32r4 EnumDisplaySettingsExA, ChangeDisplaySettingsExA, EnumDisplayDevicesA");

  test_w32r4_hotkeys(top);
  test_w32r4_setting_changed(top);
  CHECK(DestroyWindow(top));
  ui_kernel_switch(1);
  CHECK(DestroyWindow(remote));
  ui_kernel_switch(0);
  CHECK(UnregisterClassA(cls.lpszClassName, 0));
  puts("PASS fx-gap61 w32r4 Windows 98 USER32 ports from Wine 10.0");
}
