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
LRESULT W32API SendMessageTimeoutW(HWND, UINT, WPARAM, LPARAM, UINT, UINT, uintptr_t *);   /* unicode.c */
BOOL W32API SendNotifyMessageW(HWND, UINT, WPARAM, LPARAM);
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
/* fx-sshchk round 7: every WM_SETTINGCHANGE / WM_SYSCOLORCHANGE while r7_on. */
static BOOL r7_on;
static struct {
  HWND h;
  UINT m;
  WPARAM wp;
  char text[32];
  BOOL null;
} r7_log[16];
static UINT r7_logged;
static LRESULT W32API r4_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  if (r7_on && (m == 0x1a || m == 0x15)) {
    if (r7_logged < 16) {
      r7_log[r7_logged].h = h;
      r7_log[r7_logged].m = m;
      r7_log[r7_logged].wp = wp;
      r7_log[r7_logged].null = !lp;
      r7_log[r7_logged].text[0] = 0;
      if (lp && m == 0x1a)
        strncpy(r7_log[r7_logged].text, (const char *)(uintptr_t)lp, sizeof(r7_log[0].text) - 1);
    }
    r7_logged++;
    return 0;
  }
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
  /* DdeEnableCallback: disabled requests remain queued until enabled or timed out. */
  char command[] = "[w32r4()]";
  DWORD result = 0;
  CHECK(DdeClientTransaction(command, sizeof(command), conv, 0, 0, 0x4050u, 100, &result) && result == 0x8000u);
  CHECK(!DdeEnableCallback(client, conv, 2 /* EC_QUERYWAITING */) && !DdeEnableCallback(client, 0, 2));
  CHECK(!DdeEnableCallback(client, conv, 0x55) && !DdeEnableCallback(0xdead, 0, 0));
  ui_kernel_switch(2);
  CHECK(DdeEnableCallback(server, 0, 8 /* EC_DISABLE */));
  ui_kernel_switch(0);
  unsigned executes = r4_dde_executes;
  CHECK(!DdeClientTransaction(command, sizeof(command), conv, 0, 0, 0x4050u, 100, &result) &&
        DdeGetLastError(client) == 0x4005 /* DMLERR_EXECACKTIMEOUT */ && r4_dde_executes == executes);
  ui_kernel_switch(2);
  CHECK(DdeEnableCallback(server, 0, 0 /* EC_ENABLEALL */));
  ui_kernel_switch(0);
  ui_kernel_switch(2);CHECK(DdeEnableCallback(server, r4_dde_server_conv, 8));ui_kernel_switch(0);
  CHECK(!DdeClientTransaction(command, sizeof(command), conv, 0, 0, 0x4050u, 100, &result));
  ui_kernel_switch(2);
  CHECK(DdeEnableCallback(server, r4_dde_server_conv, 0x80 /* EC_ENABLEONE */) &&
        DdeEnableCallback(server, r4_dde_server_conv, 0));ui_kernel_switch(0);
  CHECK(DdeClientTransaction(command, sizeof(command), conv, 0, 0, 0x4050u, 100, &result) && result == 0x8000u);
  /* These particular conversations have no pending transactions or advise links. */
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
/* fx-sshchk round 6: HWND_BROADCAST reaches the top-level windows of every
 * process (Microsoft Learn, SendMessage; Wine 10.0 win32u/message.c
 * broadcast_message, is_message_broadcastable), here two processes of the
 * production kernel queues: process A (fixture threads 0 and 1) and process
 * B (thread 2), plus a window B's USER published only in the w32srv window
 * directory (another process's table). The WM_SETTINGCHANGE string reaches
 * B as a copy (src/kernel/proc/win32/message.c string_message); the native
 * windows hear "ShellState" through the desktop (DESK_SETTING_CHANGED). */
static struct {
  HWND h;
  UINT m;
  WPARAM wp;
  LPARAM lp;
  unsigned thread;
  char text[96];
} bc_log[64];
static UINT bc_logged, bc_registered;
static LRESULT W32API bc_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  if (m == 0x1a || m == 0x15 || m == 0x2d || m == WM_USER + 77 || (bc_registered && m == bc_registered)) {
    if (bc_logged < 64) {
      bc_log[bc_logged].h = h;
      bc_log[bc_logged].m = m;
      bc_log[bc_logged].wp = wp;
      bc_log[bc_logged].lp = lp;
      bc_log[bc_logged].thread = ui_kernel_current();
      bc_log[bc_logged].text[0] = 0;
      if (m == 0x1a && lp)
        strncpy(bc_log[bc_logged].text, (const char *)lp, sizeof(bc_log[0].text) - 1);
    }
    bc_logged++;
    return 0;
  }
  return DefWindowProcA(h, m, wp, lp);
}
static UINT bc_count(HWND h, UINT m) {
  UINT n = 0;
  for (UINT i = 0; i < bc_logged && i < 64; i++)
    n += bc_log[i].h == h && bc_log[i].m == m;
  return n;
}
static int bc_last(HWND h, UINT m) {
  int at = -1;
  for (UINT i = 0; i < bc_logged && i < 64; i++)
    if (bc_log[i].h == h && bc_log[i].m == m)
      at = (int)i;
  return at;
}
/* The kernel records naming the directory-only window. */
static HWND bc_watch;
static struct {
  UINT action, message, bytes, error;
  char text[96];
} bc_kernel[16];
static UINT bc_kernel_count;
static int32_t bc_backend(void *record, DWORD bytes) {
  struct ciuki_w32_header *header = record;
  struct ciuki_w32_message_args *a = record;
  int watched = header->operation == W32_MESSAGE && bc_watch && a->message.window == U32_PTR(bc_watch) &&
                (a->action == W32_MSG_START || a->action == W32_MSG_NOTIFY || a->action == W32_MSG_POST ||
                 a->action == W32_MSG_SEND) && bc_kernel_count < 16;
  UINT at = bc_kernel_count;
  if (watched) {
    bc_kernel[at].action = a->action;
    bc_kernel[at].message = a->message.message;
    bc_kernel[at].bytes = a->bytes;
    bc_kernel[at].text[0] = 0;
    if (a->bytes && a->bytes <= sizeof(bc_kernel[0].text))
      memcpy(bc_kernel[at].text, (const void *)(uintptr_t)a->buffer, a->bytes);
    bc_kernel_count++;
  }
  int32_t r = ui_kernel_call(record, bytes);
  if (watched)
    bc_kernel[at].error = a->error;
  return r;
}
/* Every other fixture thread answers its sent messages while thread 0 waits. */
static unsigned bc_nesting;
static void bc_pump(void) {
  if (bc_nesting)
    return;
  bc_nesting++;
  unsigned before = ui_kernel_current();
  for (unsigned t = 0; t < 5; t++)
    if (t != before) {
      ui_kernel_switch(t);
      MSG m;
      PeekMessageA(&m, 0, 0, 0, QS_SENDMESSAGE << 16);
    }
  ui_kernel_switch(before);
  bc_nesting--;
}
/* The DESK_SETTING_CHANGED requests USER32 sent since from: all of them
 * (section 0), or those of one section; *value the last one's value.
 * fx-sshchk round 7: every topic, not only the Explorer settings. */
static UINT bc_topic(UINT from, UINT section, UINT *value) {
  UINT n = 0;
  for (UINT k = from; k < outgoing_count; k++)
    if (outgoing[k].data[0] == DESK_V3_VERSION && outgoing[k].data[1] == DESK_SETTING_CHANGED) {
      CHECK(desk_get32(outgoing[k].data + 4) && !desk_get32(outgoing[k].data + 8) && !desk_get32(outgoing[k].data + 12));
      UINT got = desk_get32(outgoing[k].data + 16), v = desk_get32(outgoing[k].data + 24);
      CHECK(got >= 1 && got <= DESK_SETTING_LAST && desk_get32(outgoing[k].data + 20) == DESK_SETTING_NOTIFY &&
            desk_setting_value_valid(got, v) && (got != DESK_SETTING_SHELLSTATE || !v));
      if (section && got != section)
        continue;
      if (value)
        *value = v;
      n++;
    }
  return n;
}
static UINT bc_forwards(UINT from) { return bc_topic(from, DESK_SETTING_SHELLSTATE, 0); }
static void bc_drain_all(void);
static void bc_drain(unsigned thread) {
  unsigned before = ui_kernel_current();
  ui_kernel_switch(thread);
  MSG msg;
  for (UINT guard = 0; guard < 64 && PeekMessageA(&msg, 0, 0, 0, PM_REMOVE); guard++)
    DispatchMessageA(&msg);
  ui_kernel_switch(before);
}
/* Posted broadcasts also reach the fixture's other windows (threads 1, 3, 4). */
static void bc_drain_all(void) {
  for (unsigned t = 0; t < 5; t++)
    bc_drain(t);
}
static void test_broadcast_processes(void) {
  const HWND all = (HWND)(uintptr_t)0xffff;
  WNDCLASSA c = {.lpfnWndProc = bc_proc, .lpszClassName = "fx-sshchk bcast"};
  CHECK(RegisterClassA(&c));
  bc_registered = RegisterWindowMessageA("fx-sshchk round 6 broadcast");
  CHECK(bc_registered >= 0xc000);
  HWND a = CreateWindowExA(0, c.lpszClassName, "A", WS_POPUP, 0, 0, 10, 10, 0, 0, 0, 0);
  HWND ac = CreateWindowExA(0, c.lpszClassName, "A child", WS_CHILD, 0, 0, 5, 5, a, 0, 0, 0);
  ui_kernel_switch(2);
  CHECK(RegisterClassA(&c) || GetLastError() == 1410);
  HWND b = CreateWindowExA(0, c.lpszClassName, "B", WS_POPUP, 0, 0, 10, 10, 0, 0, 0, 0);
  HWND bc = CreateWindowExA(0, c.lpszClassName, "B child", WS_CHILD, 0, 0, 5, 5, b, 0, 0, 0);
  struct w32r_reply r;
  CHECK(u32_directory(W32R_WINDOW_ALLOC, 0, u32_tid(), 1, WS_POPUP | WS_VISIBLE, "B foreign", 0, 0, &r, 0, 0));
  HWND f = (HWND)(uintptr_t)r.key;
  DWORD pid_b = u32_pid(), tid_b = u32_tid();
  ui_kernel_switch(0);
  CHECK(a && ac && b && bc && f && !u32_window(f) && IsWindow(f));
  DWORD pid = 0;
  CHECK(GetWindowThreadProcessId(b, &pid) == tid_b && pid == pid_b && pid_b != u32_pid());
  CHECK(GetWindowThreadProcessId(f, &pid) == tid_b && pid == pid_b);
  int32_t (*saved)(void *, DWORD) = u32_backend.call;
  u32_backend.call = bc_backend;
  bc_watch = f;
  ui_kernel_schedule(bc_pump);
  static const char shell[] = "ShellState";

  /* SendMessageTimeout: every process's top-level windows, never a child; B gets its own copy of the
   * string; the directory-only window's thread gets the copied string from the kernel; result 1
   * (Wine); the native windows hear it through the desktop, once. */
  bc_logged = bc_kernel_count = 0;
  UINT from = outgoing_count;
  uintptr_t result = 0;
  CHECK(SendMessageTimeoutA(all, 0x1a, 0, (LPARAM)shell, 2 /* SMTO_ABORTIFHUNG */, 500, &result) && result == 1);
  CHECK(bc_count(a, 0x1a) == 1 && bc_count(b, 0x1a) == 1 && !bc_count(ac, 0x1a) && !bc_count(bc, 0x1a));
  int at = bc_last(a, 0x1a);
  CHECK(bc_log[at].lp == (LPARAM)shell && bc_log[at].thread == 0);
  at = bc_last(b, 0x1a);
  CHECK(bc_log[at].lp != (LPARAM)shell && !strcmp(bc_log[at].text, shell) && bc_log[at].thread == 2);
  CHECK(bc_kernel_count == 1 && bc_kernel[0].message == 0x1a && bc_kernel[0].bytes == sizeof(shell) &&
        !strcmp(bc_kernel[0].text, shell) && !bc_kernel[0].error);
  CHECK(bc_forwards(from) == 1);

  /* SendMessage (A and W), SendNotifyMessage, SendMessageCallbackW, BroadcastSystemMessage (BSF_QUERY):
   * the same windows; the Explorer key's full path forwards too, "Environment" does not. */
  static const WCHAR advanced[] = u"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced";
  bc_logged = 0;
  from = outgoing_count;
  CHECK(SendMessageA(all, 0x1a, 0, (LPARAM) "Environment") == 1);
  CHECK(SendMessageW(all, 0x1a, 0, (LPARAM)advanced) == 1);
  CHECK(bc_count(a, 0x1a) == 2 && bc_count(b, 0x1a) == 2 && !bc_count(bc, 0x1a));
  CHECK(!strcmp(bc_log[bc_last(b, 0x1a)].text, "Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced"));
  CHECK(bc_forwards(from) == 1 && bc_topic(from, DESK_SETTING_ENVIRONMENT, 0) == 1 && bc_topic(from, 0, 0) == 2);
  /* fx-sshchk round 7: asynchronous sends of a pointer message fail (ERROR_MESSAGE_SYNC_ONLY) and reach no
   * window and no native one; BroadcastSystemMessage with BSF_QUERY sends synchronously and does reach them,
   * without it the notifications are refused for every window (Wine bcast_childwindow) and nothing forwards. */
  bc_logged = 0;
  from = outgoing_count;
  SetLastError(0);
  CHECK(!SendNotifyMessageA(all, 0x1a, 0, (LPARAM)shell) && GetLastError() == 1159);
  SetLastError(0);
  CHECK(!SendMessageCallbackW(all, 0x1a, 0, (LPARAM)u"ShellState", r4_callback, 0x99) && GetLastError() == 1159);
  bc_drain(2);
  CHECK(!bc_count(a, 0x1a) && !bc_count(b, 0x1a) && !bc_topic(from, 0, 0));
  DWORD recipients = 8; /* BSM_APPLICATIONS */
  CHECK(BroadcastSystemMessageA(0x1u | 0x20u /* BSF_QUERY | BSF_FORCEIFHUNG */, &recipients, 0x1a, 0, (LPARAM)shell) == 1);
  CHECK(bc_count(b, 0x1a) == 1 && bc_count(a, 0x1a) == 1 && !bc_count(bc, 0x1a));
  CHECK(bc_forwards(from) == 1);
  CHECK(BroadcastSystemMessageA(0, &recipients, 0x1a, 0, (LPARAM)shell) == 1);
  CHECK(BroadcastSystemMessageA(0x10u /* BSF_POSTMESSAGE */, &recipients, 0x1a, 0, (LPARAM)shell) == 1);
  bc_drain_all();
  CHECK(bc_count(b, 0x1a) == 1 && bc_count(a, 0x1a) == 1 && bc_forwards(from) == 1);
  bc_drain_all();

  /* fx-sshchk round 7: every topic a program can broadcast reaches the native windows through the desktop
   * (Microsoft Learn, WM_SETTINGCHANGE: "intl", "Policy" with wParam 1 or 0, "Environment"; the registry leaf
   * or full path; SetSysColors' WM_SYSCOLORCHANGE; wParam an SPI action with lParam NULL or "", as Wine's
   * SystemParametersInfo broadcasts); a string naming nothing the native side keeps is not forwarded. */
  static const struct {
    UINT m;
    WPARAM wp;
    const char *text;
    BOOL wide;
    UINT section, value;
  } topics[] = {{0x1a, 0, "intl", 0, DESK_SETTING_INTL, 0},
                {0x1a, 0, "Environment", 1, DESK_SETTING_ENVIRONMENT, 0},
                {0x1a, 1, "Policy", 0, DESK_SETTING_POLICY, 1},
                {0x1a, 0, "Policy", 1, DESK_SETTING_POLICY, 0},
                {0x1a, 0, "Control Panel\\Desktop\\WindowMetrics", 1, DESK_SETTING_METRICS, 0},
                {0x1a, 0, "WindowMetrics", 0, DESK_SETTING_METRICS, 0},
                {0x15, 0, 0, 0, DESK_SETTING_COLORS, 0},
                {0x1a, 20, "", 1, DESK_SETTING_SPI, 20},
                {0x1a, 42, 0, 0, DESK_SETTING_SPI, 42},
                {0x1a, 47, "Windows", 0, DESK_SETTING_SPI, 47},
                {0x1a, 0, "Unrelated", 0, 0, 0},
                {0x1a, 0, "", 0, 0, 0}};
  for (UINT i = 0; i < sizeof(topics) / sizeof(topics[0]); i++) {
    WCHAR wide[64] = {0};
    LPARAM lp = (LPARAM)topics[i].text;
    if (topics[i].text && topics[i].wide) {
      for (UINT k = 0; topics[i].text[k]; k++)
        wide[k] = (WCHAR)(unsigned char)topics[i].text[k];
      lp = (LPARAM)wide;
    }
    bc_logged = 0;
    from = outgoing_count;
    if (i % 2)
      CHECK((topics[i].wide ? SendMessageW : SendMessageA)(all, topics[i].m, topics[i].wp, lp) == 1);
    else
      CHECK((topics[i].wide ? SendMessageTimeoutW : SendMessageTimeoutA)(all, topics[i].m, topics[i].wp, lp, 2, 500, &result));
    CHECK(bc_count(a, topics[i].m) == 1 && bc_count(b, topics[i].m) == 1);
    if (topics[i].m == 0x1a && topics[i].text)
      CHECK(!strcmp(bc_log[bc_last(b, 0x1a)].text, topics[i].text));
    UINT value = 0xdead;
    if (topics[i].section)
      CHECK(bc_topic(from, 0, 0) == 1 && bc_topic(from, topics[i].section, &value) == 1 && value == topics[i].value);
    else
      CHECK(!bc_topic(from, 0, 0));
  }
  /* A non-pointer message goes by every route: posted, notified, BroadcastSystemMessage without BSF_QUERY. */
  bc_logged = 0;
  from = outgoing_count;
  CHECK(PostMessageA(all, 0x15, 0, 0) && SendNotifyMessageW(all, 0x15, 0, 0));
  CHECK(BroadcastSystemMessageW(0, &recipients, 0x15, 0, 0) == 1);
  bc_drain_all();
  CHECK(bc_count(a, 0x15) == 3 && bc_count(b, 0x15) == 3 && bc_topic(from, DESK_SETTING_COLORS, 0) == 3);

  /* fx-sshchk round 8: SetSysColors applies to the whole session (Microsoft Learn, SetSysColors: "sends a
   * WM_SYSCOLORCHANGE message to all windows ... affects only the current session"; Wine 10.0 NtUserSetSysColors).
   * USER32 hands the change to the desktop (one DESK_SYSCOLORS request: the set and clear masks and the values;
   * tests/host/desktop/v3_test.c covers the desktop's overlay, its two-process fan-out and that nothing is
   * saved), answers GetSysColor from it at once and notifies the top-level windows once; the desktop's copy of
   * the same overlay changes nothing. */
  {
    DWORD durable5 = GetSysColor(5), durable1 = GetSysColor(1), durable13 = GetSysColor(13);
    int idx[3] = {5, 1, 5};
    DWORD val[3] = {0x00ff00, 0x0000ff, 0x0000fe};   /* the last value for 5 wins */
    DWORD red = val[2];
    CHECK(durable5 != red && durable1 != 0x0000ff && durable13 != 0x445566);
    bc_logged = 0;
    HBRUSH kept = GetSysColorBrush(5);   /* fx-syscolor: the handle a program kept follows SetSysColors */
    from = outgoing_count;
    CHECK(SetSysColors(3, idx, val));
    CHECK(GetSysColor(5) == red && GetSysColor(1) == 0x0000ff && GetSysColor(13) == durable13);
    {
      int(W32API *get_object)(DWORD, int, void *) = host_gdi_proc("GetObjectA");
      struct syscolor_brush lb;
      memset(&lb, 0, sizeof(lb));
      CHECK(kept && get_object && get_object(U32_PTR(kept), (int)sizeof(lb), &lb) && lb.lbColor == red &&
            GetSysColorBrush(5) == kept);
    }
    UINT requests = 0;
    for (UINT k = from; k < outgoing_count; k++)
      if (outgoing[k].data[0] == DESK_V3_VERSION && outgoing[k].data[1] == DESK_SYSCOLORS) {
        struct desk_packet q;
        CHECK(desk_parse(&outgoing[k], 1, 0, &q) && q.request && !q.window_id);
        CHECK(q.flags == ((1u << 5) | (1u << 1)) && !q.index && q.input_settings[5] == red && q.input_settings[1] == 0x0000ff);
        requests++;
      }
    CHECK(requests == 1 && !bc_topic(from, 0, 0));
    bc_drain_all();
    CHECK(bc_count(a, 0x15) == 1 && !bc_count(ac, 0x15));
    /* The desktop's event with the same overlay: nothing changes, nobody hears it twice. */
    CHECK(in_tail - in_head < 256);
    struct ciuki_message *e = &incoming[in_tail++ % 256];
    desk_v3_message(e, DESK_SYSCOLORS, DESK_SYSCOLORS_BYTES, 0, 0, 0);
    desk_put32(e->data + 16, (1u << 5) | (1u << 1));
    desk_put32(e->data + 24 + 4 * 1, 0x0000ff);
    desk_put32(e->data + 24 + 4 * 5, red);
    bc_pump();
    bc_drain_all();
    CHECK(bc_count(a, 0x15) == 1 && GetSysColor(5) == red);
    /* Another process changed COLOR_HIGHLIGHT and restored COLOR_WINDOW: the desktop's overlay reaches the
     * top-level windows of both fixture processes (posted, once each, never a child), GetSysColor follows. */
    bc_logged = 0;
    e = &incoming[in_tail++ % 256];
    desk_v3_message(e, DESK_SYSCOLORS, DESK_SYSCOLORS_BYTES, 0, 0, 0);
    desk_put32(e->data + 16, (1u << 13) | (1u << 1));
    desk_put32(e->data + 24 + 4 * 1, 0x0000ff);
    desk_put32(e->data + 24 + 4 * 13, 0x445566);
    bc_pump();
    bc_drain_all();
    CHECK(GetSysColor(13) == 0x445566 && GetSysColor(5) == durable5 && GetSysColor(1) == 0x0000ff);
    CHECK(bc_count(a, 0x15) == 1 && bc_count(b, 0x15) == 1 && !bc_count(ac, 0x15) && !bc_count(bc, 0x15));
    /* Restoring what it read: an index set back to the session's durable colour is cleared, not overlaid. */
    int restore[2] = {13, 1};
    DWORD old[2] = {durable13, durable1};
    from = outgoing_count;
    bc_logged = 0;
    CHECK(SetSysColors(2, restore, old));
    requests = 0;
    for (UINT k = from; k < outgoing_count; k++)
      if (outgoing[k].data[0] == DESK_V3_VERSION && outgoing[k].data[1] == DESK_SYSCOLORS) {
        struct desk_packet q;
        CHECK(desk_parse(&outgoing[k], 1, 0, &q) && !q.flags && q.index == ((1u << 13) | (1u << 1)));
        for (UINT c = 0; c < DESK_SYSCOLORS_COUNT; c++) CHECK(!q.input_settings[c]);
        requests++;
      }
    CHECK(requests == 1 && GetSysColor(13) == durable13 && GetSysColor(1) == durable1);
    bc_drain_all();
    CHECK(bc_count(a, 0x15) == 1);
    /* Invalid arguments fail before anything is sent; n == 0 sends nothing; a refusal changes nothing. */
    from = outgoing_count;
    int wrong[1] = {29};
    SetLastError(0);
    CHECK(!SetSysColors(1, wrong, old) && GetLastError() == 87);
    SetLastError(0);
    CHECK(!SetSysColors(-1, idx, val) && GetLastError() == 87 && !SetSysColors(1, 0, val) && GetLastError() == 87);
    CHECK(SetSysColors(0, 0, 0));
    CHECK(outgoing_count == from);
    reject_opcode = DESK_SYSCOLORS;
    SetLastError(0);
    CHECK(!SetSysColors(1, idx, val) && GetLastError() == 8);
    CHECK(GetSysColor(5) == durable5 && !reject_opcode);
    bc_drain_all();
  }

  /* A registered message is broadcast and posted to B and to the directory-only window; a private one
   * (WM_USER..0xBFFF) goes nowhere (Wine is_message_broadcastable). */
  bc_logged = bc_kernel_count = 0;
  from = outgoing_count;
  CHECK(PostMessageA(all, bc_registered, 5, 6));
  CHECK(SendMessageA(all, WM_USER + 77, 0, 0) == 1 && PostMessageA(all, WM_USER + 77, 0, 0));
  bc_drain_all();
  CHECK(bc_count(a, bc_registered) == 1 && bc_count(b, bc_registered) == 1 && !bc_count(ac, bc_registered));
  CHECK(!bc_count(a, WM_USER + 77) && !bc_count(b, WM_USER + 77));
  CHECK(bc_kernel_count == 1 && bc_kernel[0].action == W32_MSG_POST && bc_kernel[0].message == bc_registered &&
        !bc_kernel[0].error);
  CHECK(!bc_forwards(from));

  /* No address of A reaches B: a string is never posted to another process (Microsoft, PostMessage;
   * Wine ERROR_MESSAGE_SYNC_ONLY), in USER and in the kernel, while A's own windows still get it; a
   * pointer message USER does not copy skips B's windows; the kernel refuses a raw string pointer and
   * an unterminated copy. */
  bc_logged = bc_kernel_count = 0;
  from = outgoing_count;
  SetLastError(0);
  CHECK(!PostMessageA(b, 0x1a, 0, (LPARAM)shell) && GetLastError() == 1159);
  SetLastError(0);
  CHECK(!u32_queue(tid_b, f, 0x1a, 0, (LPARAM)shell, QS_POSTMESSAGE, u32_ticks(), u32_pointer) &&
        GetLastError() == 1159);
  CHECK(bc_kernel_count == 1 && bc_kernel[0].error == 1159);
  /* fx-sshchk round 7: the asynchronous calls refuse every pointer message by its number, whatever lParam holds
   * and whichever window, the caller's own thread included (Microsoft, PostMessage/SendNotifyMessage; Wine 10.0
   * is_pointer_message, conformance test_message_conversion passing on Windows); WM_DEVICECHANGE only with a
   * DEV_BROADCAST_HDR (wParam bit 0x8000). The synchronous sends marshal. */
  static const struct {
    UINT m;
    WPARAM wp;
  } sync_only[] = {{0x1a, 0}, {0x1b, 0}, {WM_SETTEXT, 0}, {WM_GETTEXT, 8}, {WM_COPYDATA, 0}, {0x2d, 0},
                   {0x158 /* CB_FINDSTRINGEXACT */, 0}, {0x180 /* LB_ADDSTRING */, 0}, {0x219, 0x8000}};
  for (UINT i = 0; i < sizeof(sync_only) / sizeof(sync_only[0]); i++) {
    UINT m = sync_only[i].m;
    WPARAM wp = sync_only[i].wp;
    SetLastError(0);
    CHECK(!PostMessageA(a, m, wp, 0) && GetLastError() == 1159);
    SetLastError(0);
    CHECK(!PostMessageW(all, m, wp, 0) && GetLastError() == 1159);
    SetLastError(0);
    CHECK(!PostThreadMessageA(u32_tid(), m, wp, 0) && GetLastError() == 1159);
    SetLastError(0);
    CHECK(!SendNotifyMessageA(a, m, wp, 0) && GetLastError() == 1159);
    SetLastError(0);
    CHECK(!SendNotifyMessageW(b, m, wp, 0) && GetLastError() == 1159);
    SetLastError(0);
    CHECK(!SendMessageCallbackA(a, m, wp, 0, r4_callback, 0) && GetLastError() == 1159);
  }
  CHECK(PostMessageA(a, 0x219, 7 /* DBT_DEVNODES_CHANGED */, 0) && SendNotifyMessageA(a, 0x219, 7, 0));
  bc_drain_all();
  CHECK(!bc_count(a, 0x1a) && !bc_count(b, 0x1a) && !bc_topic(from, 0, 0));
  /* USER's own notifications with a string (the desktop's topics) stay in its process: to A's window the
   * string arrives; to B's USER32 and the kernel refuse a notify carrying one (ERROR_MESSAGE_SYNC_ONLY). */
  CHECK(u32_notify_system(a, 0x1a, 0, (LPARAM) "intl"));
  CHECK(bc_count(a, 0x1a) == 1 && !strcmp(bc_log[bc_last(a, 0x1a)].text, "intl"));
  SetLastError(0);
  CHECK(!u32_notify_system(b, 0x1a, 0, (LPARAM) "intl") && GetLastError() == 1159);
  static const char intl_copy[] = "intl";
  struct ciuki_w32_message_args n = {.action = W32_MSG_NOTIFY, .tid = tid_b, .buffer = U32_PTR(intl_copy),
                                     .bytes = sizeof(intl_copy), .message = {U32_PTR(b), 0x1a, 0, U32_PTR(intl_copy), 0, 0, 0}};
  SetLastError(0);
  CHECK(!u32_message(&n) && GetLastError() == 1159);
  n = (struct ciuki_w32_message_args){.action = W32_MSG_NOTIFY, .tid = tid_b,
                                      .message = {U32_PTR(b), 0x1a, 0, U32_PTR(intl_copy), 0, 0, 0}};
  SetLastError(0);
  CHECK(!u32_message(&n) && GetLastError() == 1159);
  bc_drain_all();
  CHECK(!bc_count(b, 0x1a));
  uint8_t item[24] = {0};
  CHECK(SendMessageTimeoutA(all, 0x2d /* WM_DELETEITEM */, 0, (LPARAM)item, 2, 500, &result));
  CHECK(bc_count(a, 0x2d) == 1 && !bc_count(b, 0x2d));
  struct ciuki_w32_message_args k = {.action = W32_MSG_START, .tid = tid_b,
                                     .message = {U32_PTR(b), 0x1a, 0, U32_PTR(shell), 0, 0, 0}};
  SetLastError(0);
  CHECK(!u32_message(&k) && GetLastError() == 87);
  static const char unterminated[3] = {'a', 'b', 'c'};
  k = (struct ciuki_w32_message_args){.action = W32_MSG_START, .tid = tid_b, .buffer = U32_PTR(unterminated), .bytes = 3,
                                      .message = {U32_PTR(b), 0x1a, 0, U32_PTR(unterminated), 0, 0, 0}};
  SetLastError(0);
  CHECK(!u32_message(&k) && GetLastError() == 87);

  ui_kernel_schedule(0);
  bc_watch = 0;
  u32_backend.call = saved;
  CHECK(DestroyWindow(ac) && DestroyWindow(a));
  ui_kernel_switch(2);
  CHECK(DestroyWindow(bc) && DestroyWindow(b));
  CHECK(u32_directory(W32R_WINDOW_FREE, f, 0, 0, 0, "", 0, 0, &r, 0, 0));
  ui_kernel_switch(0);
  bc_drain_all();
  UnregisterClassA(c.lpszClassName, 0);
  puts("TRACE fx-sshchk round 6 HWND_BROADCAST: top-level windows of every process (directory), strings copied, "
       "never posted across processes, private messages not broadcast, native windows through the desktop");
  puts("TRACE fx-sshchk round 7 async pointer messages: ERROR_MESSAGE_SYNC_ONLY for Post/SendNotify/SendMessageCallback "
       "to any window; topics intl, Environment, Policy, WindowMetrics, colours, SPI forwarded to the native windows");
  puts("TRACE fx-sshchk round 8 SetSysColors: one DESK_SYSCOLORS request (set/clear masks, last value wins), "
       "GetSysColor at once, WM_SYSCOLORCHANGE once to top-level windows, desktop overlay to both processes, restore clears, bounds");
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
  /* fx-sshchk round 7: each topic the desktop announces (a change made on the native side) becomes the message
   * Windows sends (Microsoft Learn, WM_SETTINGCHANGE and SetSysColors): "intl" with wParam 0, "Environment",
   * "Policy" with wParam 1 (computer) or 0 (user), the leaf "WindowMetrics", WM_SYSCOLORCHANGE, and wParam the
   * SPI action with lParam NULL; to every top-level window of the process, once each, never to a child. USER's
   * own delivery is not refused by the asynchronous rule (u32_notify_system, u32_post_system). */
  static const struct {
    UINT section, value, m;
    WPARAM wp;
    const char *text;
  } topics[] = {{DESK_SETTING_INTL, 0, 0x1a, 0, "intl"},
                {DESK_SETTING_ENVIRONMENT, 0, 0x1a, 0, "Environment"},
                {DESK_SETTING_POLICY, 1, 0x1a, 1, "Policy"},
                {DESK_SETTING_POLICY, 0, 0x1a, 0, "Policy"},
                {DESK_SETTING_METRICS, 0, 0x1a, 0, "WindowMetrics"},
                {DESK_SETTING_COLORS, 0, 0x15, 0, 0},
                {DESK_SETTING_SPI, DESK_SPI_SETDESKWALLPAPER, 0x1a, DESK_SPI_SETDESKWALLPAPER, 0}};
  r7_on = 1;
  for (UINT i = 0; i < sizeof(topics) / sizeof(topics[0]); i++) {
    r7_logged = 0;
    r4_setting_event(topics[i].section, DESK_SETTING_NOTIFY, topics[i].value);
    for (UINT k = 0; k < 8; k++)
      if (PeekMessageA(&msg, 0, 0, 0, PM_REMOVE))
        DispatchMessageA(&msg);
    UINT seen_top = 0, seen_popup = 0, seen_child = 0;
    CHECK(r7_logged <= 16);
    for (UINT k = 0; k < r7_logged; k++) {
      CHECK(r7_log[k].m == topics[i].m && r7_log[k].wp == topics[i].wp);
      CHECK(topics[i].text ? !strcmp(r7_log[k].text, topics[i].text) : r7_log[k].null);
      seen_top += r7_log[k].h == top;
      seen_popup += r7_log[k].h == popup;
      seen_child += r7_log[k].h == child;
    }
    CHECK(seen_top == 1 && seen_popup == 1 && !seen_child);
  }
  r7_on = 0;
  CHECK(DestroyWindow(child) && DestroyWindow(popup));
  puts("TRACE fx-sshchk round 5 SETTING_CHANGED -> WM_SETTINGCHANGE \"ShellState\" to top-level windows only");
  puts("TRACE fx-sshchk round 7 SETTING_CHANGED topics -> intl, Environment, Policy, WindowMetrics, WM_SYSCOLORCHANGE, SPI");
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
  const struct ciuki_message *flashed=last_sent(DESK_V3_FLASH);
  CHECK(flashed && flashed->length==DESK_V3_HEADER+12 &&
        desk_get32(flashed->data+16)==fi.dwFlags && desk_get32(flashed->data+20)==3 &&
        desk_get32(flashed->data+24)==200);
  CHECK(!FlashWindowEx(&fi)); /* tray-only leaves the caption inactive */
  fi.dwFlags = 0;             /* FLASHW_STOP */
  flash_fixture_previous=1;
  CHECK(FlashWindowEx(&fi)); /* a positive state reply is success, not ERROR_INVALID_PARAMETER */
  flash_fixture_previous=0;
  fi.dwFlags=2|12; fi.uCount=0; fi.dwTimeout=0;
  CHECK(!FlashWindowEx(&fi));
  flashed=last_sent(DESK_V3_FLASH);
  CHECK(flashed && desk_get32(flashed->data+16)==14 && !desk_get32(flashed->data+20) && !desk_get32(flashed->data+24));
  fi.dwFlags=0; fi.uCount=3; fi.dwTimeout=200; CHECK(!FlashWindowEx(&fi));
  fi.dwFlags=0x100;
  CHECK(!FlashWindowEx(&fi) && GetLastError()==87);
  fi.dwFlags=0;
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
  test_broadcast_processes();
  CHECK(DestroyWindow(top));
  ui_kernel_switch(1);
  CHECK(DestroyWindow(remote));
  ui_kernel_switch(0);
  CHECK(UnregisterClassA(cls.lpszClassName, 0));
  puts("PASS fx-gap61 w32r4 Windows 98 USER32 ports from Wine 10.0");
}
