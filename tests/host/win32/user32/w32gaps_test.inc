/* fx-w32gaps: public behavior on the production USER/kernel queue adapter. */
extern BOOL W32API AttachThreadInput(DWORD, DWORD, BOOL);
extern BOOL W32API ShowWindowAsync(HWND, int);
extern HWND W32API GetShellWindow(void);
extern uintptr_t W32API DdeConnectList(DWORD, uintptr_t, uintptr_t, uintptr_t,
                                       void *);
extern uintptr_t W32API DdeQueryNextServer(uintptr_t, uintptr_t);
extern BOOL W32API DdeDisconnectList(uintptr_t);
extern BOOL W32API DdeEnableCallback(DWORD, uintptr_t, UINT);
extern BOOL W32API DdePostAdvise(DWORD, uintptr_t, uintptr_t);
extern BOOL W32API DdeAbandonTransaction(DWORD, uintptr_t, DWORD);
extern uintptr_t W32API DdeCreateDataHandle(DWORD, const void *, DWORD, DWORD,
                                            uintptr_t, UINT, UINT);
extern BOOL W32API DdeFreeDataHandle(uintptr_t);
static DWORD wg_server;
static unsigned wg_complete, wg_advised, wg_requested;
static DWORD wg_last_id;
static uintptr_t wg_server_conv, wg_topic, wg_other;
static BOOL wg_block_next;
static void *W32API wg_callback(UINT type, UINT format, void *conv,
                                uintptr_t topic, uintptr_t item, void *data,
                                uintptr_t a, uintptr_t b) {
  (void)format;
  (void)topic;
  (void)b;
  if (type == 0x1062u)
    return (void *)1;
  if (type == 0x8072u) {
    wg_server_conv = (uintptr_t)conv;
    return 0;
  }
  if (type == 0x20e2u) {
    uintptr_t pairs[6] = {item, wg_topic, item, wg_other, 0, 0};
    return (void *)DdeCreateDataHandle(wg_server, pairs, sizeof(pairs), 0, 0, 0,
                                       0);
  }
  if (type == 0x20b0u && wg_block_next) {
    wg_block_next = 0;
    return (void *)(uintptr_t)-1;
  }
  if (type == 0x20b0u || type == 0x2022u) {
    wg_requested++;
    return (void *)DdeCreateDataHandle(wg_server, "value", 6, 0, item, 1, 0);
  }
  if ((type & ~0xcu) == 0x1030u)
    return (void *)1;
  if (type == 0x4050u || (type & ~8u) == 0x4010u || type == 0x8080u) {
    if (type == 0x8080u) {
      wg_complete++;
      wg_last_id = (DWORD)a;
      if (wg_complete == 1) {
        uint8_t info[96] = {0};
        w32_put32(info, 96);
        CHECK(DdeQueryConvInfo((uintptr_t)conv, (DWORD)a, info) == 96 &&
              w32_u32(info + 4) == 0x55aa);
      }
    }
    if ((type & ~8u) == 0x4010u)
      wg_advised++;
    if (data && (uintptr_t)data != 1) {
      char text[16] = {0};
      CHECK(DdeGetData((uintptr_t)data, text, sizeof(text), 0) == 6 &&
            !strcmp(text, "value"));
    }
    return (void *)0x8000u;
  }
  return 0;
}
static void wg_pump(void) {
  MSG m;
  for (UINT n = 0; n < 128 && PeekMessageA(&m, 0, 0, 0, PM_REMOVE); n++)
    DispatchMessageA(&m);
}
#include "w32gaps_round2_test.inc"
#include "q3fps30_test.inc" /* fx-q3fps30 */
static void test_w32gaps(void) {
  fg_fixture_error = activate_fixture_error = 0;
  /* Earlier fixtures deliberately lose the native desktop. Reconnect through
   * the production shell-publication path before testing activation. */
  about_drop_after = 0;
  int32_t (*saved_call)(void *, uint32_t) = u32_backend.call;
  u32_backend.call = shell_backend_call;
  u32_shell_changed(0x12349999u);
  u32_pump();
  u32_backend.call = saved_call;
  CHECK(u32_connected());
  WNDCLASSA cls = {.lpfnWndProc = DefWindowProcA, .lpszClassName = "w32gaps"};
  CHECK(RegisterClassA(&cls));
  DWORD first = ui_kernel_tid();
  HWND a = CreateWindowExA(0, cls.lpszClassName, "a",
                           WS_POPUP | WS_VISIBLE | WS_CAPTION, 0, 0, 40, 30, 0,
                           0, 0, 0);
  CHECK(a && u32_window(a)->wire);
  ui_kernel_switch(1);
  DWORD second = ui_kernel_tid();
  HWND b = CreateWindowExA(0, cls.lpszClassName, "b",
                           WS_POPUP | WS_VISIBLE | WS_CAPTION, 0, 0, 40, 30, 0,
                           0, 0, 0);
  CHECK(b && u32_window(b)->wire);
  ui_kernel_switch(0);
  CHECK(!AttachThreadInput(first, first, 1) &&
        !AttachThreadInput(first, 0xfeed, 1));
  uint8_t keys[256] = {0};
  keys['A'] = 128;
  CHECK(SetKeyboardState(keys));
  CHECK(AttachThreadInput(first, second, 1));
  CHECK(!GetKeyState('A'));
  peer = 1;
  ui_kernel_schedule(schedule_peer);
  activate_fixture_error = -13; /* desktop foreground lock: SetActiveWindow
                                  still changes queue state */
  SetFocus(a);
  CHECK(GetFocus() == a);
  SetActiveWindow(a);
  CHECK(GetActiveWindow() == a);
  SetCapture(a);
  CHECK(GetCapture() == a);
  keys['B'] = 129;
  CHECK(SetKeyboardState(keys));
  ui_kernel_switch(1);
  CHECK(GetFocus() == a && GetActiveWindow() == a && GetCapture() == a &&
        GetKeyState('B') < 0);
  ui_kernel_switch(0);
  SetFocus(b); /* the attached peer owns this HWND */
  SetActiveWindow(b);
  CHECK(GetFocus() == b && GetActiveWindow() == b);
  ui_kernel_switch(1);
  CHECK(GetActiveWindow() == b && GetFocus() == b);
  ui_kernel_switch(0);
  CHECK(AttachThreadInput(first, second, 0));
  CHECK(GetFocus() != b && GetActiveWindow() != b && !GetKeyState('B'));
  ui_kernel_switch(1);
  CHECK(GetFocus() == b && GetCapture() == 0 && ReleaseCapture());
  ui_kernel_switch(0);
  CHECK(GetCapture() == a);
  ReleaseCapture();
  ui_kernel_switch(3);
  DWORD third = ui_kernel_tid();
  SetActiveWindow(0);SetFocus(0);CHECK(!GetActiveWindow());
  MSG queue_probe;
  PeekMessageA(&queue_probe, 0, 0, 0, 0);
  ui_kernel_switch(0);
  CHECK(AttachThreadInput(first, second, 1) &&
        AttachThreadInput(second, third, 1) &&
        AttachThreadInput(first, third, 1));
  CHECK(AttachThreadInput(first, second,
                          0)); /* first-third-second still connects them */
  keys['D'] = 128;
  CHECK(SetKeyboardState(keys));
  ui_kernel_switch(1);
  CHECK(GetKeyState('D') < 0);
  ui_kernel_switch(0);
  CHECK(AttachThreadInput(first, third, 0));
  keys['E'] = 128;
  CHECK(SetKeyboardState(keys));
  ui_kernel_switch(1);
  CHECK(!GetKeyState('E'));
  ui_kernel_switch(0);
  CHECK(AttachThreadInput(second, third, 0));
  /* The owning peer later receives native foreground activation. Its caption
   * must consume the shared background-activation marker as well. */
  ui_kernel_switch(1);
  CHECK(!u32_window(b)->nc_active);
  UINT gain[2] = {1, 1};
  event(u32_window(b), DESK_V3_ACTIVATE, gain, 2);
  u32_pump();
  CHECK(u32_window(b)->nc_active);
  ui_kernel_switch(0);
  activate_fixture_error = 0;
  ui_kernel_schedule(0);
  CHECK(IsWindowVisible(b));
  CHECK(ShowWindowAsync(b, 0 /* SW_HIDE */) && IsWindowVisible(b));
  ui_kernel_switch(1);
  wg_pump();
  CHECK(!IsWindowVisible(b));
  ui_kernel_switch(0);
  CHECK(!ShowWindowAsync((HWND)0xfeed, 5 /* SW_SHOW */));
  CHECK(GetShellWindow() == GetDesktopWindow());
  u32_desktop.disconnected = 1;
  CHECK(!GetShellWindow());
  u32_desktop.disconnected = 0;
  ui_kernel_switch(1);
  CHECK(DestroyWindow(b));
  ui_kernel_switch(0);
  CHECK(DestroyWindow(a));
  puts("PASS w32gaps USER: attached focus/activation/capture/keys, detach, "
       "deferred show and shell identity");
  ui_kernel_switch(2);
  CHECK(!DdeInitializeA(&wg_server, wg_callback, 0, 0));
  uintptr_t service = DdeCreateStringHandleA(wg_server, "W32GAPS", 1004);
  CHECK(DdeNameService(wg_server, service, 0, 1));
  wg_topic = DdeCreateStringHandleA(wg_server, "topic", 1004);
  wg_other = DdeCreateStringHandleA(wg_server, "other", 1004);
  ui_kernel_switch(0);
  DWORD client = 0;
  CHECK(!DdeInitializeA(&client, wg_callback, 0x10, 0));
  uintptr_t name = DdeCreateStringHandleA(client, "W32GAPS", 1004),
            topic = DdeCreateStringHandleA(client, "topic", 1004),
            item = DdeCreateStringHandleA(client, "item", 1004);
  peer = 2;
  ui_kernel_schedule(schedule_peer);
  uintptr_t list = DdeConnectList(client, name, topic, 0, 0);
  CHECK(list);
  uintptr_t conv = DdeQueryNextServer(list, 0);
  CHECK(conv && !DdeQueryNextServer(list, conv));
  uintptr_t data = DdeClientTransaction(0, 0, conv, item, 1, 0x20b0, 100, 0);
  char text[16] = {0};
  CHECK(data && DdeGetData(data, text, sizeof(text), 0) == 6 &&
        !strcmp(text, "value") && DdeFreeDataHandle(data));
  DWORD transaction = 0;
  CHECK(DdeEnableCallback(client, conv, 8));
  CHECK(DdeClientTransaction(0, 0, conv, item, 1, 0x20b0, 0xffffffffu,
                             &transaction) &&
        transaction && !wg_complete);
  CHECK(DdeSetUserHandle(conv, transaction, 0x55aa));
  ui_kernel_switch(2);
  wg_pump();
  ui_kernel_switch(0);
  wg_pump();
  CHECK(!wg_complete && DdeEnableCallback(client, conv, 2));
  CHECK(DdeEnableCallback(client, conv, 0x80) && wg_complete == 1 &&
        wg_last_id == transaction);
  CHECK(DdeEnableCallback(client, conv, 0));
  ui_kernel_switch(2);
  CHECK(DdeEnableCallback(wg_server, wg_server_conv, 8));
  ui_kernel_switch(0);
  CHECK(DdeClientTransaction(0, 0, conv, item, 1, 0x20b0, 0xffffffffu,
                             &transaction));
  ui_kernel_switch(2);
  wg_pump();
  CHECK(DdeEnableCallback(wg_server, wg_server_conv, 2));
  CHECK(DdeEnableCallback(wg_server, wg_server_conv, 0));
  ui_kernel_switch(0);
  wg_pump();
  CHECK(wg_complete == 2);
  wg_block_next = 1;
  CHECK(DdeClientTransaction(0, 0, conv, item, 1, 0x20b0, 0xffffffffu,
                             &transaction));
  ui_kernel_switch(2);
  wg_pump();
  CHECK(DdeEnableCallback(wg_server, wg_server_conv, 2));
  CHECK(DdeEnableCallback(wg_server, wg_server_conv, 0));
  ui_kernel_switch(0);
  wg_pump();
  CHECK(wg_complete == 3);
  CHECK(DdeClientTransaction(0, 0, conv, item, 1, 0x1038, 100, 0));
  CHECK(DdeEnableCallback(client, conv, 8));
  unsigned hot_requests = wg_requested;
  ui_kernel_switch(2);
  CHECK(DdePostAdvise(wg_server, topic, item) &&
        DdePostAdvise(wg_server, topic, item));
  CHECK(wg_requested ==
        hot_requests + 1); /* one outstanding acknowledged update */
  ui_kernel_switch(0);
  wg_pump();
  CHECK(!wg_advised && DdeEnableCallback(client, conv, 2));
  CHECK(DdeEnableCallback(client, conv, 0x80) && wg_advised == 1);
  CHECK(DdeEnableCallback(client, conv, 0));
  ui_kernel_switch(2);
  wg_pump();
  ui_kernel_switch(0);
  wg_pump();
  CHECK(wg_advised == 2 && wg_requested == hot_requests + 2);
  CHECK(DdeClientTransaction(0, 0, conv, item, 1, 0x8040, 100, 0));
  CHECK(DdeClientTransaction(0, 0, conv, item, 1, 0x1034, 100, 0));
  unsigned requested = wg_requested;
  ui_kernel_switch(2);
  CHECK(DdePostAdvise(wg_server, topic, item));
  ui_kernel_switch(0);
  wg_pump();
  CHECK(wg_advised == 3 && wg_requested == requested);
  CHECK(DdeClientTransaction(0, 0, conv, item, 1, 0x20b0, 0xffffffffu,
                             &transaction));
  CHECK(DdeAbandonTransaction(client, conv, transaction));
  wg_pump();
  CHECK(wg_complete == 3);
  uintptr_t old_list = list;
  list = DdeConnectList(client, name, 0, list, 0);
  CHECK(list && list != old_list && !DdeQueryNextServer(old_list, 0));
  uintptr_t next = DdeQueryNextServer(list, conv);
  CHECK(next && !DdeQueryNextServer(list, next));
  CHECK(DdeDisconnectList(list) && !DdeQueryNextServer(list, 0) &&
        !DdeDisconnectList(list));
  CHECK(DdeFreeStringHandle(client, name) &&
        DdeFreeStringHandle(client, topic) &&
        DdeFreeStringHandle(client, item) && DdeUninitialize(client));
  ui_kernel_switch(2);
  CHECK(DdeFreeStringHandle(wg_server, wg_topic) &&
        DdeFreeStringHandle(wg_server, wg_other));
  CHECK(DdeFreeStringHandle(wg_server, service) && DdeUninitialize(wg_server));
  wg_server = 0;
  ui_kernel_switch(0);
  ui_kernel_schedule(0);
  peer = 1;
  puts("PASS w32gaps DDE: lists, REQUEST, asynchronous IDs/completion/abandon, "
       "disabled queues and hot/warm advise");
  test_w32gaps_round2_raw();
  test_w32gaps_round2_input();
  test_q3fps30_private_input();
}
