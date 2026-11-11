/* WinEvents (Windows 98 USER with Active Accessibility): SetWinEventHook,
 * UnhookWinEvent, NotifyWinEvent, IsWinEventHookInstalled, and the events
 * USER itself raises (window create/destroy/show/hide/name/location, focus,
 * foreground, menu start/end and popup start/end).
 * References: Microsoft "SetWinEventHook", "WinEventProc", "NotifyWinEvent",
 * "Event Constants"; Wine 10.0 dlls/win32u/hook.c (NtUserSetWinEventHook,
 * NtUserNotifyWinEvent) and dlls/user32/tests/msg.c (event order).
 * CiukiOS runs the hooks of the calling process only: WINEVENT_INCONTEXT
 * hooks and out-of-context hooks are both called on the thread that raised
 * the event, before NotifyWinEvent returns (no cross-process delivery).
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "internal.h"

typedef void(W32API *u32_wineventproc)(HANDLE, DWORD, HWND, LONG, LONG, DWORD, DWORD);
#define WINEVENT_SKIPOWNTHREAD 1u
#define WINEVENT_SKIPOWNPROCESS 2u
#define WINEVENT_INCONTEXT 4u
static struct winevent_hook {
  DWORD id, min, max, pid, tid, flags, owner_tid;
  u32_wineventproc proc;
} hooks[32];
static DWORD serial, depth;

HANDLE W32API SetWinEventHook(DWORD min, DWORD max, HINSTANCE module, u32_wineventproc proc,
                              DWORD pid, DWORD tid, DWORD flags) {
  U32_GUARD;
  /* Microsoft: ERROR_INVALID_HOOK_FILTER for an inverted range, and an
   * in-context hook needs its module (ERROR_HOOK_NEEDS_HMOD). */
  if (!proc || min > max) {
    u32_fail(!proc ? 1427 /* ERROR_INVALID_FILTER_PROC */ : 1426 /* ERROR_INVALID_HOOK_FILTER */);
    return 0;
  }
  if ((flags & WINEVENT_INCONTEXT) && !module) {
    u32_fail(1428 /* ERROR_HOOK_NEEDS_HMOD */);
    return 0;
  }
  for (UINT i = 0; i < 32; i++)
    if (!hooks[i].id) {
      if (!++serial)
        ++serial;
      hooks[i] = (struct winevent_hook){serial, min, max, pid, tid, flags, u32_tid(), proc};
      return (HANDLE)(uintptr_t)serial;
    }
  u32_fail(8);
  return 0;
}
BOOL W32API UnhookWinEvent(HANDLE h) {
  U32_GUARD;
  for (UINT i = 0; i < 32; i++)
    if (hooks[i].id && hooks[i].id == U32_PTR(h)) {
      w32_fill(&hooks[i], 0, sizeof(hooks[i]));
      return 1;
    }
  return u32_fail(6 /* ERROR_INVALID_HANDLE */);
}
BOOL W32API IsWinEventHookInstalled(DWORD event) {
  U32_GUARD;
  for (UINT i = 0; i < 32; i++)
    if (hooks[i].id && event >= hooks[i].min && event <= hooks[i].max)
      return 1;
  return 0;
}
void W32API NotifyWinEvent(DWORD event, HWND h, LONG object, LONG child) {
  U32_GUARD;
  if (!event || depth > 8)
    return;
  DWORD pid = 0, tid = h && IsWindow(h) ? GetWindowThreadProcessId(h, &pid) : u32_tid();
  if (!pid)
    pid = u32_pid();
  DWORD self = u32_tid(), time = u32_ticks();
  depth++;
  for (UINT i = 0; i < 32; i++) {
    struct winevent_hook k = hooks[i];
    if (!k.id || event < k.min || event > k.max || (k.pid && k.pid != pid) || (k.tid && k.tid != tid) ||
        ((k.flags & WINEVENT_SKIPOWNTHREAD) && k.owner_tid == tid) ||
        (k.flags & WINEVENT_SKIPOWNPROCESS))
      continue;
    k.proc((HANDLE)(uintptr_t)k.id, event, h, object, child, self, time);
  }
  depth--;
}
/* USER's own events (Microsoft "Event Constants"): OBJID_WINDOW (0) with
 * CHILDID_SELF (0) for windows; menus use OBJID_MENU/OBJID_SYSMENU and the
 * popup's OBJID_CLIENT. */
void u32_winevent(DWORD event, HWND h, LONG object) {
  for (UINT i = 0; i < 32; i++)
    if (hooks[i].id && event >= hooks[i].min && event <= hooks[i].max) {
      NotifyWinEvent(event, h, object, 0);
      return;
    }
}
