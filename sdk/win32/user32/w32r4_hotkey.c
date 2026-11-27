/* fx-gap61 w32r4: RegisterHotKey / UnregisterHotKey (Windows 95/98 USER), ported from Wine 10.0
 * dlls/win32u/input.c NtUserRegisterHotKey/NtUserUnregisterHotKey and server/queue.c
 * register_hotkey, unregister_hotkey, queue_hotkey_message. The system-wide table lives in the
 * desktop (DESK_HOTKEY, apps/desktop/protocol.h), which owns the keyboard; it turns a matching key
 * press into DESK_HOTKEY_PRESSED for the registering connection, and USER posts WM_HOTKEY (wParam
 * the id, lParam modifiers | virtual key << 16) to the window, or to the thread for a NULL window,
 * with the QS_HOTKEY queue class. This process keeps its own registrations to check the thread rule,
 * to answer ERROR_HOTKEY_NOT_REGISTERED and to free the hot keys of a destroyed window or ended
 * thread (Wine frees them with the window).
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "internal.h"
#define HOTKEYS 64
#define WM_HOTKEY 0x0312u
static struct {
  BOOL used;
  HWND hwnd;
  DWORD tid;
  int id;
  UINT modifiers, vk;
} hotkeys[HOTKEYS];

static BOOL send_hotkey(UINT op, HWND hwnd, int id, UINT modifiers, UINT vk, DWORD tid) {
  uint8_t data[24];
  desk_put32(data, op);
  desk_put32(data + 4, U32_PTR(hwnd));
  desk_put32(data + 8, (DWORD)id);
  desk_put32(data + 12, modifiers);
  desk_put32(data + 16, vk);
  desk_put32(data + 20, tid);
  static struct u32_window context; /* windowless v3 request (as CiukiRegionalSet) */
  w32_fill(&context, 0, sizeof(context));
  return u32_wire(&context, DESK_HOTKEY, data, sizeof(data), -1);
}
/* The window must belong to the calling thread (Wine server: ERROR_WINDOW_OF_OTHER_THREAD). */
static BOOL owned(HWND hwnd) {
  if (!hwnd)
    return 1;
  struct u32_window *w = u32_window(hwnd);
  if (!w)
    return u32_fail(1400);
  return w->tid == u32_tid() ? 1 : u32_fail(1408);
}
static UINT find(HWND hwnd, int id, DWORD tid) {
  for (UINT k = 0; k < HOTKEYS; k++)
    if (hotkeys[k].used && hotkeys[k].hwnd == hwnd && hotkeys[k].id == id && hotkeys[k].tid == tid)
      return k;
  return HOTKEYS;
}
BOOL W32API RegisterHotKey(HWND hwnd, int id, UINT modifiers, UINT vk) {
  U32_GUARD;
  if (!owned(hwnd))
    return 0;
  if ((modifiers & ~0x400fu) || !vk || vk > 254)
    return u32_fail(87);
  DWORD tid = u32_tid();
  UINT k = find(hwnd, id, tid);
  for (UINT j = 0; k == HOTKEYS && j < HOTKEYS; j++)
    if (!hotkeys[j].used)
      k = j;
  if (k == HOTKEYS)
    return u32_fail(8);
  if (!send_hotkey(1, hwnd, id, modifiers, vk, tid)) {
    /* The desktop answers -EEXIST for a key and modifier set already taken (USER maps it to 87). */
    if (GetLastError() == 87)
      SetLastError(1409); /* ERROR_HOTKEY_ALREADY_REGISTERED */
    return 0;
  }
  hotkeys[k].used = 1;
  hotkeys[k].hwnd = hwnd;
  hotkeys[k].tid = tid;
  hotkeys[k].id = id;
  hotkeys[k].modifiers = modifiers;
  hotkeys[k].vk = vk;
  return 1;
}
BOOL W32API UnregisterHotKey(HWND hwnd, int id) {
  U32_GUARD;
  if (!owned(hwnd))
    return 0;
  UINT k = find(hwnd, id, u32_tid());
  if (k == HOTKEYS)
    return u32_fail(1419); /* ERROR_HOTKEY_NOT_REGISTERED */
  w32_fill(&hotkeys[k], 0, sizeof(hotkeys[k]));
  if (!send_hotkey(0, hwnd, id, 0, 0, u32_tid()))
    return GetLastError() == 1400 ? u32_fail(1419) : 0;
  return 1;
}
/* DESK_HOTKEY_PRESSED: WM_HOTKEY for a registration of this process. */
void u32_hotkey_pressed(const struct desk_packet *p) {
  HWND hwnd = (HWND)(uintptr_t)p->index;
  UINT k = find(hwnd, (int)p->values[0], p->count);
  if (k == HOTKEYS)
    return;
  DWORD tid = hotkeys[k].tid;
  if (hwnd) {
    struct u32_window *w = u32_window(hwnd);
    if (!w)
      return;
    tid = w->tid;
  }
  u32_queue(tid, hwnd, WM_HOTKEY, (WPARAM)(DWORD)hotkeys[k].id, (LPARAM)p->values[1], QS_HOTKEY, u32_ticks(),
            u32_pointer);
}
/* The hot keys of a destroyed window (WINDOW) or of an ended thread (TID; 0 with no window: all). */
void u32_hotkeys_cleanup(HWND window, DWORD tid) {
  for (UINT k = 0; k < HOTKEYS; k++) {
    if (!hotkeys[k].used || (window ? hotkeys[k].hwnd != window : tid && hotkeys[k].tid != tid))
      continue;
    HWND hwnd = hotkeys[k].hwnd;
    int id = hotkeys[k].id;
    DWORD owner = hotkeys[k].tid;
    w32_fill(&hotkeys[k], 0, sizeof(hotkeys[k]));
    if (!u32_exiting && !u32_desktop.disconnected)
      send_hotkey(0, hwnd, id, 0, 0, owner);
  }
}
