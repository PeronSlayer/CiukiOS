/* fx-gap61 w32r4: Windows 98 USER32 functions that CiukiOS exported only as
 * W21 stubs, ported from Wine 10.0 (dlls/user32 and the win32u server-side
 * parts) onto the CiukiOS USER internals. Each function names its Wine
 * source; docs/validation/fx-gap61-w32r4-ports.md records what was adapted.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "w32r4.h"

HWND W32API GetForegroundWindow(void);
BOOL W32API IsZoomed(HWND);
BOOL W32API MoveWindow(HWND, int, int, int, int, BOOL);
BOOL W32API DestroyCursor(HCURSOR);
BOOL W32API InvalidateRect(HWND, const RECT *, BOOL);
DWORD W32API GetOEMCP(void);
HANDLE W32API SetWindowsHookExW(int, HOOKPROC, HINSTANCE, DWORD);
BOOL W32API FlashWindow(HWND, BOOL);
LONG W32API ChangeDisplaySettingsExW(const WCHAR *, void *, HWND, DWORD, void *);
BOOL W32API EnumDisplaySettingsExW(const WCHAR *, DWORD, void *, DWORD);
BOOL W32API EnumDisplayDevicesW(const WCHAR *, DWORD, void *, DWORD);
LRESULT W32API SendMessageTimeoutW(HWND, UINT, WPARAM, LPARAM, UINT, UINT, uintptr_t *);
BOOL W32API SendNotifyMessageW(HWND, UINT, WPARAM, LPARAM);
LRESULT W32API SendMessageA(HWND, UINT, WPARAM, LPARAM);
HWND W32API ChildWindowFromPointEx(HWND, POINT, UINT);
HWND W32API GetDesktopWindow(void);
BOOL W32API AppendMenuW(HMENU, UINT, uintptr_t, const WCHAR *);
BOOL W32API InsertMenuW(HMENU, UINT, UINT, uintptr_t, const WCHAR *);
BOOL W32API ModifyMenuW(HMENU, UINT, UINT, uintptr_t, const WCHAR *);

static void pointer_text(char *out, UINT cap, const WCHAR *in) {
  out[0] = 0;
  if (in)
    u32_to_ansi(out, cap, in, -1);
}

/* ---- cursor, thread and window information (Windows 98 Active Accessibility) */
/* Wine 10.0 win32u/input.c NtUserGetCursorInfo: the cursor and show count of
 * the input owner (the foreground thread, which the desktop shows), and the
 * pointer position. Adapted: the desktop owns activation, so while no window
 * of this process is in the foreground (another program's, or none yet) the
 * calling thread's cursor state is reported; Wine reports no cursor and
 * CURSOR_SHOWING when it cannot read the shared input. */
BOOL W32API GetCursorInfo(U32CURSORINFO *info) {
  U32_GUARD;
  if (!info)
    return 0;
  HWND fore = GetForegroundWindow();
  struct u32_window *w = u32_window(fore);
  struct u32_thread *t = w ? u32_existing_thread(w->tid) : u32_thread();
  if (t) {
    info->hCursor = t->cursor;
    info->flags = u32_cursor_count(t) >= 0 ? U32_CURSOR_SHOWING : 0;   /* fx-gamecursor */
  } else {
    info->hCursor = 0;
    info->flags = U32_CURSOR_SHOWING;
  }
  GetCursorPos(&info->ptScreenPos);
  return 1;
}

/* Wine 10.0 win32u/message.c NtUserGetGUIThreadInfo: the input state of a
 * thread (0: the foreground thread). The caret rectangle is in the client
 * coordinates of the caret window. A thread without USER state reports
 * nothing and succeeds, as Wine does. */
BOOL W32API GetGUIThreadInfo(DWORD id, U32GUITHREADINFO *info) {
  U32_GUARD;
  if (!info)
    return u32_fail(998);
  if (info->cbSize != sizeof(*info))
    return u32_fail(87);
  if (!id) {
    HWND fore = GetForegroundWindow();
    id = fore ? GetWindowThreadProcessId(fore, 0) : 0;
  }
  struct u32_thread *t = id ? u32_existing_thread(id) : 0;
  info->flags = 0;
  info->hwndActive = info->hwndFocus = info->hwndCapture = 0;
  info->hwndMenuOwner = info->hwndMoveSize = info->hwndCaret = 0;
  info->rcCaret = (RECT){0, 0, 0, 0};
  if (!t)
    return 1;
  struct u32_window *a = u32_window(t->input->active), *f = u32_window(t->input->focus);
  info->hwndActive = a ? t->input->active : 0;
  info->hwndFocus = f ? t->input->focus : 0;
  struct u32_window *c = u32_window(u32_capture_of(t));   /* fx-deskfocus round 3: the thread input's own capture */
  if (c && u32_input_attached(c->tid, id))
    info->hwndCapture = c->handle;
  struct u32_window *menu = u32_window(u32_menu_owner_tracking());
  if (menu && menu->tid == id) {
    info->hwndMenuOwner = menu->handle;
    info->flags |= U32_GUI_INMENUMODE;
  }
  struct u32_window *moving = u32_window(u32_move_size_window);
  if (moving && moving->tid == id) {
    info->hwndMoveSize = moving->handle;
    info->flags |= U32_GUI_INMOVESIZE;
  }
  if (u32_caret_info(id, &info->hwndCaret, &info->rcCaret))
    info->flags |= U32_GUI_CARETBLINKING;
  return 1;
}

/* Wine 10.0 win32u/defwnd.c NtUserGetTitleBarInfo: the caption band inside
 * the window frame (screen coordinates) and the states of the title bar,
 * the minimize, maximize, help and close buttons (rgstate[1] is reserved). */
BOOL W32API GetTitleBarInfo(HWND h, U32TITLEBARINFO *info) {
  U32_GUARD;
  if (!info)
    return u32_fail(998);
  if (info->cbSize != sizeof(*info))
    return u32_fail(87);
  struct u32_window *w = u32_window(h);
  if (!w)
    return u32_fail(1400);
  DWORD style = w->style, ex = w->exstyle;
  int bx, by;
  u32_frame(style, ex, &bx, &by);
  RECT r;
  GetWindowRect(h, &r);
  InflateRect(&r, -bx, -bx);
  info->rcTitleBar = r;
  info->rcTitleBar.bottom = info->rcTitleBar.top;
  if (ex & WS_EX_TOOLWINDOW)
    info->rcTitleBar.bottom += GetSystemMetrics(51 /* SM_CYSMCAPTION */);
  else {
    info->rcTitleBar.bottom += GetSystemMetrics(4 /* SM_CYCAPTION */);
    info->rcTitleBar.left += GetSystemMetrics(30 /* SM_CXSIZE */);
  }
  w32_fill(info->rgstate, 0, sizeof(info->rgstate));
  info->rgstate[0] = U32_STATE_FOCUSABLE;
  if (style & WS_CAPTION) {
    info->rgstate[1] = U32_STATE_INVISIBLE;
    if (style & WS_SYSMENU) {
      if (!(style & (WS_MINIMIZEBOX | WS_MAXIMIZEBOX))) {
        info->rgstate[2] = U32_STATE_INVISIBLE;
        info->rgstate[3] = U32_STATE_INVISIBLE;
      } else {
        if (!(style & WS_MINIMIZEBOX))
          info->rgstate[2] = U32_STATE_UNAVAILABLE;
        if (!(style & WS_MAXIMIZEBOX))
          info->rgstate[3] = U32_STATE_UNAVAILABLE;
      }
      if (!(ex & 0x400u /* WS_EX_CONTEXTHELP */))
        info->rgstate[4] = U32_STATE_INVISIBLE;
      if (w->cls && (w->cls->c.style & 0x200u /* CS_NOCLOSE */))
        info->rgstate[5] = U32_STATE_UNAVAILABLE;
    } else {
      info->rgstate[2] = info->rgstate[3] = U32_STATE_INVISIBLE;
      info->rgstate[4] = info->rgstate[5] = U32_STATE_INVISIBLE;
    }
  } else
    info->rgstate[0] |= U32_STATE_INVISIBLE;
  return 1;
}

/* Wine 10.0 win32u/scroll.c NtUserGetScrollBarInfo: OBJID_CLIENT asks the
 * SCROLLBAR control (SBM_GETSCROLLBARINFO), the window bars are read here. */
BOOL W32API GetScrollBarInfo(HWND h, LONG id, U32SCROLLBARINFO *info) {
  U32_GUARD;
  if (id == U32_OBJID_CLIENT)
    return (BOOL)SendMessageA(h, U32_SBM_GETSCROLLBARINFO, 0, (LPARAM)info);
  if (id != U32_OBJID_HSCROLL && id != U32_OBJID_VSCROLL)
    return 0;
  return u32_scroll_bar_info(h, id == U32_OBJID_HSCROLL ? SB_HORZ : SB_VERT, info);
}

/* Microsoft FLASHWINFO: the desktop owns the count/period and continuous
 * timers, so a busy application need not pump messages to keep flashing.
 * Its reply carries the caption state before this request. Wine's
 * NtUserFlashWindowEx forwards the record to its driver but is partial. */
BOOL W32API FlashWindowEx(U32FLASHWINFO *info) {
  U32_GUARD;
  if (!info)
    return u32_fail(998);
  if (!info->hwnd || info->cbSize != sizeof(*info) || !IsWindow(info->hwnd))
    return u32_fail(87);
  struct u32_window *w = u32_window(info->hwnd);
  if (!w)
    return u32_fail(87);
  if (w->parent) /* a child window has no caption on the desktop */
    return 0;
  if ((info->dwFlags & ~DESK_FLASH_MASK) ||
      ((info->dwFlags & 8u) && !(info->dwFlags & DESK_FLASH_TIMER)))
    return u32_fail(87);
  uint8_t b[12];
  desk_put32(b,info->dwFlags); desk_put32(b+4,info->uCount); desk_put32(b+8,info->dwTimeout);
  BOOL reply=u32_wire(w,DESK_V3_FLASH,b,sizeof(b),-1);
  return reply ? reply-1 : 0;
}

/* ---- messages ------------------------------------------------------------- */
/* Wine 10.0 win32u/message.c send_message_callback / call_sendmsg_callback:
 * a window of the calling thread runs at once and the callback follows; a
 * window of another thread gets an asynchronous send whose result returns to
 * the sending thread, which calls the callback from GetMessage, PeekMessage
 * or WaitMessage (the kernel keeps the started send until it is polled). */
#define U32_CALLBACKS 64
static struct {
  DWORD tid, token;
  HWND hwnd;
  UINT message;
  U32SENDASYNCPROC callback;
  uintptr_t data;
} callbacks[U32_CALLBACKS];
BOOL u32_callbacks_pending(void) {
  DWORD tid = u32_tid();
  for (UINT i = 0; i < U32_CALLBACKS; i++)
    if (callbacks[i].tid == tid)
      return 1;
  return 0;
}
UINT u32_callbacks_dispatch(void) {
  DWORD tid = u32_tid();
  UINT done = 0;
  for (UINT i = 0; i < U32_CALLBACKS; i++) {
    if (callbacks[i].tid != tid)
      continue;
    struct ciuki_w32_message_args a = {.action = W32_MSG_POLL_REPLY, .token = callbacks[i].token};
    BOOL ok = u32_message(&a);
    if (ok && a.token)
      continue; /* not answered yet */
    HWND h = callbacks[i].hwnd;
    UINT m = callbacks[i].message;
    U32SENDASYNCPROC proc = callbacks[i].callback;
    uintptr_t data = callbacks[i].data;
    w32_fill(&callbacks[i], 0, sizeof(callbacks[i]));
    if (ok && proc) {
      proc(h, m, data, (LRESULT)(int32_t)a.result);
      done++;
    }
  }
  return done;
}
void u32_callbacks_cleanup(DWORD tid) {
  for (UINT i = 0; i < U32_CALLBACKS; i++)
    if (callbacks[i].tid && (!tid || callbacks[i].tid == tid)) {
      struct ciuki_w32_message_args cancel = {.action = W32_MSG_CANCEL, .token = callbacks[i].token};
      if (callbacks[i].tid == u32_tid())
        u32_message(&cancel);
      w32_fill(&callbacks[i], 0, sizeof(callbacks[i]));
    }
}
static BOOL callback_send(HWND h, UINT m, WPARAM wp, LPARAM lp, U32SENDASYNCPROC proc,
                          uintptr_t data, BOOL wide);
static WPARAM narrow_char(UINT m, WPARAM wp);
struct callback_broadcast {
  U32SENDASYNCPROC proc;
  uintptr_t data;
};
static void callback_each(HWND h, const struct u32_broadcast_call *c) {
  const struct callback_broadcast *b = c->context;
  callback_send(h, c->m, c->wp, c->lp, b->proc, b->data, c->wide);
}
static BOOL callback_send(HWND h, UINT m, WPARAM wp, LPARAM lp, U32SENDASYNCPROC proc,
                          uintptr_t data, BOOL wide) {
  /* ERROR_MESSAGE_SYNC_ONLY for every pointer message, to any window (Wine 10.0
   * win32u/message.c send_message_callback; fx-sshchk round 7, messages.c). */
  if (u32_sync_only_message(m, wp))
    return u32_fail(1159);
  if (u32_is_broadcast(h)) { /* fx-sshchk round 6: every process's top-level windows */
    struct callback_broadcast b = {proc, data};
    struct u32_broadcast_call c = {.m = m, .wp = wp, .lp = lp, .wide = wide, .context = &b, .each = callback_each};
    return u32_broadcast(&c);
  }
  DWORD pid = 0, tid = GetWindowThreadProcessId(h, &pid);
  if (!tid)
    return u32_fail(1400);
  if (tid == u32_tid()) {
    LRESULT r = wide ? u32_invoke_w(h, m, wp, lp) : u32_invoke(h, m, wp, lp);
    if (proc)
      proc(h, m, data, r);
    return 1;
  }
  UINT slot = U32_CALLBACKS;
  for (UINT i = 0; i < U32_CALLBACKS && slot == U32_CALLBACKS; i++)
    if (!callbacks[i].tid)
      slot = i;
  if (slot == U32_CALLBACKS)
    return u32_fail(8);
  /* The queues hold the ANSI form; wide: the caller's parameters are
   * Unicode (SendMessageCallbackW). No pointer message gets here. */
  if (wide)
    wp = narrow_char(m, wp);
  struct ciuki_w32_message_args a = {
      .action = W32_MSG_START,
      .tid = tid,
      .message = {U32_PTR(h), m, (DWORD)wp, (DWORD)lp, u32_ticks(), u32_pointer.x, u32_pointer.y}};
  if (!u32_message(&a))
    return 0;
  if (!a.token) { /* answered at once */
    if (proc)
      proc(h, m, data, (LRESULT)(int32_t)a.result);
    return 1;
  }
  callbacks[slot].tid = u32_tid();
  callbacks[slot].token = a.token;
  callbacks[slot].hwnd = h;
  callbacks[slot].message = m;
  callbacks[slot].callback = proc;
  callbacks[slot].data = data;
  return 1;
}
/* fx-xprocwin: a WM_COPYDATA request nobody waits for (SetWindowPos with
 * SWP_ASYNCWINDOWPOS of another process's window, foreign.c). The kernel
 * copies the payload when the send starts; the reply is collected and
 * dropped from the calling thread's message loop as a SendMessageCallback
 * without a callback is. */
BOOL u32_send_detached(HWND h, const COPYDATASTRUCT *c) {
  return u32_send_detached_from(h,c,0);
}
BOOL u32_send_detached_from(HWND h, const COPYDATASTRUCT *c, HWND sender) {
  DWORD tid = GetWindowThreadProcessId(h, 0);
  if (!tid)
    return u32_fail(1400);
  if (!c || c->cbData > 65528 || (c->cbData && !c->lpData))
    return u32_fail(87);
  if (tid == u32_tid()) {
    u32_invoke(h, WM_COPYDATA, (WPARAM)sender, (LPARAM)c);
    return 1;
  }
  UINT slot = U32_CALLBACKS;
  for (UINT i = 0; i < U32_CALLBACKS && slot == U32_CALLBACKS; i++)
    if (!callbacks[i].tid)
      slot = i;
  if (slot == U32_CALLBACKS)
    return u32_fail(8);
  DWORD bytes = c->cbData + 8;
  uint8_t *buffer = u32_alloc(bytes);
  if (!buffer)
    return u32_fail(8);
  w32_put32(buffer, (DWORD)c->dwData);
  w32_put32(buffer + 4, c->cbData);
  if (c->cbData)
    w32_copy(buffer + 8, c->lpData, c->cbData);
  struct ciuki_w32_message_args a = {
      .action = W32_MSG_START,
      .tid = tid,
      .buffer = U32_PTR(buffer),
      .bytes = bytes,
      .message = {U32_PTR(h), WM_COPYDATA, U32_PTR(sender), U32_PTR(c), u32_ticks(), u32_pointer.x, u32_pointer.y}};
  BOOL ok = u32_message(&a);
  u32_free(buffer);
  if (!ok)
    return 0;
  if (a.token) {
    callbacks[slot].tid = u32_tid();
    callbacks[slot].token = a.token;
    callbacks[slot].hwnd = h;
    callbacks[slot].message = WM_COPYDATA;
  }
  return 1;
}
BOOL W32API SendMessageCallbackA(HWND h, UINT m, WPARAM wp, LPARAM lp, U32SENDASYNCPROC proc,
                                 uintptr_t data) {
  U32_GUARD;
  return callback_send(h, m, wp, lp, proc, data, 0);
}
/* The queues hold the ANSI form (unicode.c): a Unicode character message
 * for another thread is converted as SendNotifyMessageW converts it. */
static WPARAM narrow_char(UINT m, WPARAM wp) {
  if (m == WM_CHAR || m == 0x106u /* WM_SYSCHAR */ || m == 0x103u || m == 0x105u ||
      m == 0x286u /* WM_IME_CHAR */) {
    WCHAR c = (WCHAR)wp;
    char out[4] = {0};
    u32_to_ansi(out, sizeof(out), &c, 1);
    return (uint8_t)out[0];
  }
  return wp;
}
BOOL W32API SendMessageCallbackW(HWND h, UINT m, WPARAM wp, LPARAM lp, U32SENDASYNCPROC proc,
                                 uintptr_t data) {
  U32_GUARD;
  /* fx-sshchk round 6: Unicode parameters for every target; callback_send
   * narrows them for another thread (and HWND_BROADCAST reaches both). */
  return callback_send(h, m, wp, lp, proc, data, 1);
}

/* Wine 10.0 user32/message.c InSendMessageEx: the receive flags of the
 * message being processed. The kernel delivers sent, notify and callback
 * messages alike, so a message from another thread reports ISMEX_SEND. */
DWORD W32API InSendMessageEx(void *reserved) {
  U32_GUARD;
  (void)reserved;
  struct u32_thread *t = u32_thread();
  if (!t || !t->send)
    return 0; /* ISMEX_NOSEND */
  return 1u /* ISMEX_SEND */ | (t->send->replied ? 8u /* ISMEX_REPLIED */ : 0);
}

/* Wine 10.0 user32/message.c GetMessageExtraInfo / SetMessageExtraInfo: a
 * per-thread value, cleared when a message is retrieved (peek_message);
 * CiukiOS input carries no hardware extra information. */
LPARAM W32API GetMessageExtraInfo(void) {
  U32_GUARD;
  struct u32_thread *t = u32_thread();
  return t ? t->message_extra : 0;
}
LPARAM W32API SetMessageExtraInfo(LPARAM value) {
  U32_GUARD;
  struct u32_thread *t = u32_thread();
  if (!t)
    return 0;
  LPARAM old = t->message_extra;
  t->message_extra = value;
  return old;
}

/* Wine 10.0 win32u/input.c get_input_state: keyboard or mouse-button input
 * is waiting in the calling thread's queue (QS_KEY | QS_MOUSEBUTTON). The
 * queue is observed without consuming its "new since last call" bits. */
BOOL W32API GetInputState(void) {
  U32_GUARD;
  u32_pump();
  struct ciuki_w32_message_args a = {.action = W32_MSG_STATUS, .tid = u32_tid(),
                                     .bits = QS_KEY | QS_MOUSEBUTTON};
  if (!u32_message(&a))
    return 0;
  return (a.result & (QS_KEY | QS_MOUSEBUTTON)) != 0;
}

/* Wine 10.0 user32/message.c SetMessageQueue: queues grow as needed. */
BOOL W32API SetMessageQueue(int size) {
  (void)size;
  return 1;
}

/* Wine 10.0 user32/message.c BroadcastSystemMessageExW and bcast_childwindow.
 * CiukiOS has one window station and one desktop, so BSM_ALLDESKTOPS and
 * BSM_ALLCOMPONENTS reach the same top-level windows as BSM_APPLICATIONS. */
struct broadcast {
  DWORD flags;
  UINT m;
  WPARAM wp;
  LPARAM lp;
  BOOL success, wide;
};
static BOOL W32API broadcast_window(HWND h, LPARAM context) {
  struct broadcast *b = (struct broadcast *)context;
  DWORD pid = 0;
  GetWindowThreadProcessId(h, &pid);
  if ((b->flags & 2u /* BSF_IGNORECURRENTTASK */) && pid == u32_pid())
    return 1;
  if (pid != u32_pid() && u32_broadcast_foreign_skip(b->m, b->wp))
    return 1; /* fx-sshchk round 6: no address of this process reaches another */
  if (b->flags & 1u /* BSF_QUERY */) {
    uintptr_t value = 0;
    UINT mode = b->flags & 0x28u /* BSF_FORCEIFHUNG | BSF_NOHANG */ ? 2u /* SMTO_ABORTIFHUNG */
                : b->flags & 0x40u /* BSF_NOTIMEOUTIFNOTHUNG */ ? 8u /* SMTO_NOTIMEOUTIFNOTHUNG */
                                                               : 0u;
    LRESULT sent = b->wide ? SendMessageTimeoutW(h, b->m, b->wp, b->lp, mode, 2000, &value)
                           : SendMessageTimeoutA(h, b->m, b->wp, b->lp, mode, 2000, &value);
    if (!sent && GetLastError() == 1460 /* ERROR_TIMEOUT */ && !(b->flags & 0x20u))
      goto fail;
    if (value == 0x424D5144u /* BROADCAST_QUERY_DENY */)
      goto fail;
    return 1;
  fail:
    b->success = 0;
    return 0;
  }
  if (b->flags & 0x10u /* BSF_POSTMESSAGE */)
    b->wide ? PostMessageW(h, b->m, b->wp, b->lp) : PostMessageA(h, b->m, b->wp, b->lp);
  else
    b->wide ? SendNotifyMessageW(h, b->m, b->wp, b->lp) : SendNotifyMessageA(h, b->m, b->wp, b->lp);
  return 1;
}
static LONG broadcast(DWORD flags, DWORD *recipients, UINT m, WPARAM wp, LPARAM lp, BOOL wide) {
  U32_GUARD;
  if (flags & ~0x7ffu) {
    u32_fail(87);
    return 0;
  }
  DWORD all = 0; /* BSM_ALLCOMPONENTS */
  if (!recipients)
    recipients = &all;
  struct broadcast b = {flags, m, wp, lp, 1, wide};
  if (*recipients & 0x10u /* BSM_ALLDESKTOPS */ || *recipients == 0 || *recipients & 8u /* BSM_APPLICATIONS */) {
    EnumWindows(broadcast_window, (LPARAM)&b);
    /* fx-sshchk round 6: the native windows hear a setting change too; round 7: not a
     * pointer message the windows did not get (SendNotifyMessage/PostMessage refused it). */
    if (b.success && ((flags & 1u /* BSF_QUERY */) || !u32_sync_only_message(m, wp)))
      u32_broadcast_native(m, wp, lp, wide);
    return b.success;
  }
  return 1; /* other components (VxDs, network drivers, installable drivers) take no messages */
}
LONG W32API BroadcastSystemMessageA(DWORD flags, DWORD *recipients, UINT m, WPARAM wp, LPARAM lp) {
  return broadcast(flags, recipients, m, wp, lp, 0);
}
LONG W32API BroadcastSystemMessageW(DWORD flags, DWORD *recipients, UINT m, WPARAM wp, LPARAM lp) {
  return broadcast(flags, recipients, m, wp, lp, 1);
}

/* ---- properties ------------------------------------------------------------ */
/* Wine 10.0 user32/property.c EnumPropsExA/W over a snapshot of the list (a
 * callback may remove properties); -1 when the window has none, else the
 * last callback result. A property set by atom passes the atom in the low
 * word (Microsoft "EnumPropsEx": "This parameter is either a string or an
 * atom"); Wine passes the atom's name. */
struct prop_copy {
  char name[256];
  BOOL named;
  ATOM atom;
  HANDLE value;
};
static int enum_props(HWND h, void *proc, uintptr_t l, BOOL ex, BOOL wide) {
  U32_GUARD;
  struct u32_window *w = u32_window(h);
  if (!w || !proc)
    return -1;
  UINT n = 0;
  for (struct u32_prop *p = w->props; p; p = p->next)
    n++;
  if (!n)
    return -1;
  struct prop_copy *list = u32_alloc(n * sizeof(*list));
  if (!list)
    return -1;
  UINT k = 0;
  for (struct u32_prop *p = w->props; p && k < n; p = p->next, k++) {
    list[k].named = p->name != 0;
    if (p->name)
      w32_copy(list[k].name, p->name, w32_strlen(p->name) + 1);
    list[k].atom = p->atom;
    list[k].value = p->value;
  }
  int result = -1;
  WCHAR text[256];
  for (UINT i = 0; i < k; i++) {
    void *name = (void *)(uintptr_t)list[i].atom;
    if (list[i].named) {
      if (wide) {
        u32_to_wide(text, 256, list[i].name, -1);
        name = text;
      } else
        name = list[i].name;
    }
    if (ex)
      result = wide ? ((U32PROPENUMPROCEXW)proc)(h, name, list[i].value, l)
                    : ((U32PROPENUMPROCEXA)proc)(h, name, list[i].value, l);
    else
      result = wide ? ((U32PROPENUMPROCW)proc)(h, name, list[i].value)
                    : ((U32PROPENUMPROCA)proc)(h, name, list[i].value);
    if (!result)
      break;
  }
  u32_free(list);
  return result;
}
int W32API EnumPropsExA(HWND h, U32PROPENUMPROCEXA proc, LPARAM l) {
  return enum_props(h, (void *)proc, (uintptr_t)l, 1, 0);
}
int W32API EnumPropsExW(HWND h, U32PROPENUMPROCEXW proc, LPARAM l) {
  return enum_props(h, (void *)proc, (uintptr_t)l, 1, 1);
}
int W32API EnumPropsA(HWND h, U32PROPENUMPROCA proc) {
  return enum_props(h, (void *)proc, 0, 0, 0);
}
int W32API EnumPropsW(HWND h, U32PROPENUMPROCW proc) {
  return enum_props(h, (void *)proc, 0, 0, 1);
}

/* ---- windows and classes ------------------------------------------------------ */
/* Wine 10.0 user32/win.c GetWindowModuleFileNameA/W: the module file of the
 * window's instance; windows of other processes fail. */
UINT W32API GetWindowModuleFileNameA(HWND h, char *module, UINT size) {
  U32_GUARD;
  struct u32_window *w = u32_window(h);
  if (!w || w->pid != u32_pid())
    return u32_fail(1400);
  typedef DWORD(W32API * module_fn)(HANDLE, char *, DWORD);
  module_fn get = (module_fn)u32_kernel("GetModuleFileNameA");
  return get ? get(w->instance, module, size) : 0;
}
UINT W32API GetWindowModuleFileNameW(HWND h, WCHAR *module, UINT size) {
  U32_GUARD;
  char path[261];
  UINT n = GetWindowModuleFileNameA(h, path, sizeof(path));
  if (!n || !module || !size)
    return 0;
  path[n < sizeof(path) ? n : sizeof(path) - 1] = 0;
  return u32_to_wide(module, size, path, -1);
}

/* Wine 10.0 win32u/window.c NtUserRealChildWindowFromPoint: the child under
 * the point, skipping transparent and invisible children. */
HWND W32API RealChildWindowFromPoint(HWND parent, POINT p) {
  return ChildWindowFromPointEx(parent, p, 4u /* CWP_SKIPTRANSPARENT */ | 1u /* CWP_SKIPINVISIBLE */);
}

/* Wine 10.0 win32u/class.c get_class_word / NtUserSetClassWord: a WORD of
 * the class extra bytes, or a class field for a negative index (GCW_*). */
uint16_t W32API GetClassWord(HWND h, int offset) {
  U32_GUARD;
  if (offset < 0)
    return (uint16_t)GetClassLongA(h, offset);
  struct u32_window *w = u32_window(h);
  if (!w) {
    u32_fail(1400);
    return 0;
  }
  if (offset > w->cls->c.cbClsExtra - 2) {
    u32_fail(1413);
    return 0;
  }
  return w32_u16(w->cls->extra + offset);
}
uint16_t W32API SetClassWord(HWND h, int offset, uint16_t value) {
  U32_GUARD;
  if (offset < 0)
    return (uint16_t)SetClassLongA(h, offset, value);
  struct u32_window *w = u32_window(h);
  if (!w) {
    u32_fail(1400);
    return 0;
  }
  if (offset > w->cls->c.cbClsExtra - 2) {
    u32_fail(1413);
    return 0;
  }
  uint16_t old = w32_u16(w->cls->extra + offset);
  w32_put16(w->cls->extra + offset, value);
  return old;
}

/* Wine 10.0 user32/win.c SwitchToThisWindow. */
void W32API SwitchToThisWindow(HWND h, BOOL alt_tab) {
  (void)alt_tab;
  if (IsIconic(h))
    ShowWindow(h, 9 /* SW_RESTORE */);
  else
    BringWindowToTop(h);
}

/* Wine 10.0 user32/win.c AnimateWindow ("partial stub"): the show or hide
 * without the animation. */
BOOL W32API AnimateWindow(HWND h, DWORD time, DWORD flags) {
  (void)time;
  if (!IsWindow(h) || (!(flags & 0x10000u /* AW_HIDE */)) == !!IsWindowVisible(h))
    return u32_fail(87);
  ShowWindow(h, flags & 0x10000u ? 0 /* SW_HIDE */ : flags & 0x20000u /* AW_ACTIVATE */ ? 5 /* SW_SHOW */ : 8 /* SW_SHOWNA */);
  return 1;
}

/* Wine 10.0 win32u/window.c NtUserGetInternalWindowPos: the restored
 * rectangle and minimized position of GetWindowPlacement, and its showCmd. */
struct w32r4_placement {
  UINT length, flags, show;
  POINT minimum, maximum;
  RECT normal;
};
BOOL W32API GetWindowPlacement(HWND, struct w32r4_placement *);
UINT W32API GetInternalWindowPos(HWND h, RECT *rect, POINT *p) {
  struct w32r4_placement placement = {.length = sizeof(placement)};
  if (!GetWindowPlacement(h, &placement))
    return 0;
  if (rect)
    *rect = placement.normal;
  if (p)
    *p = placement.minimum;
  return placement.show;
}
/* Wine 10.0 win32u/window.c NtUserSetInternalWindowPos -> set_window_placement
 * (PLACE_RECT, PLACE_MIN): the restored rectangle is set (a minimized or
 * maximized window keeps it for its restore); USER keeps no separate
 * minimized position (the desktop places icons). The show command is not
 * applied, as in Wine. */
void W32API SetInternalWindowPos(HWND h, UINT show, RECT *rect, POINT *p) {
  U32_GUARD;
  (void)show;
  (void)p;
  struct u32_window *w = u32_window(h);
  if (!w || !rect)
    return;
  RECT r = *rect, area;
  if (!w->parent && SystemParametersInfoA(48 /* SPI_GETWORKAREA */, 0, &area, 0))
    OffsetRect(&r, area.left, area.top);
  if (w->style & (WS_MINIMIZE | WS_MAXIMIZE))
    w->normal = r;
  else
    MoveWindow(h, r.left, r.top, r.right - r.left, r.bottom - r.top, 1);
}

/* Wine 10.0 user32/mdi.c CascadeChildWindows / TileChildWindows. */
uint16_t W32API CascadeChildWindows(HWND parent, UINT flags) {
  return CascadeWindows(parent, flags, 0, 0, 0);
}
uint16_t W32API TileChildWindows(HWND parent, UINT flags) {
  return TileWindows(parent, flags, 0, 0, 0);
}

/* Wine 10.0 user32/hook.c SetWindowsHookW. */
HANDLE W32API SetWindowsHookW(int kind, HOOKPROC proc) {
  return SetWindowsHookExW(kind, proc, 0, u32_tid());
}

/* Wine 10.0 user32/winproc.c EditWndProcA (USER32 EditWndProc): the window
 * procedure of the system EDIT class. */
LRESULT W32API EditWndProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  WNDCLASSA c;
  if (!GetClassInfoA(0, "Edit", &c) || !c.lpfnWndProc)
    return 0;
  return CallWindowProcA(c.lpfnWndProc, h, m, wp, lp);
}

/* ---- menus ----------------------------------------------------------------- */
/* Wine 10.0 user32/menu.c ChangeMenuA/W: the Windows 3.0 menu editor. */
BOOL W32API ChangeMenuA(HMENU h, UINT pos, const char *data, UINT id, UINT flags) {
  if (flags & 0x100u /* MF_APPEND */)
    return AppendMenuA(h, flags & ~0x100u, id, data);
  if (flags & 0x200u /* MF_DELETE */)
    return DeleteMenu(h, pos, flags & ~0x200u);
  if (flags & 0x80u /* MF_CHANGE */)
    return ModifyMenuA(h, pos, flags & ~0x80u, id, data);
  if (flags & 0x1000u /* MF_REMOVE */)
    return RemoveMenu(h, flags & 0x400u /* MF_BYPOSITION */ ? pos : id, flags & ~0x1000u);
  return InsertMenuA(h, pos, flags, id, data); /* MF_INSERT */
}
BOOL W32API ChangeMenuW(HMENU h, UINT pos, const WCHAR *data, UINT id, UINT flags) {
  if (flags & 0x100u)
    return AppendMenuW(h, flags & ~0x100u, id, data);
  if (flags & 0x200u)
    return DeleteMenu(h, pos, flags & ~0x200u);
  if (flags & 0x80u)
    return ModifyMenuW(h, pos, flags & ~0x80u, id, data);
  if (flags & 0x1000u)
    return RemoveMenu(h, flags & 0x400u ? pos : id, flags & ~0x1000u);
  return InsertMenuW(h, pos, flags, id, data);
}

/* Wine 10.0 win32u/menu.c NtUserMenuItemFromPoint / find_item_by_coords:
 * the position of the displayed item under a screen point, or -1. The item
 * rectangles are those GetMenuItemRect reports (the menu bar of HWND, or of
 * the window whose bar the menu is, or an open popup level). */
BOOL u32_menu_item_rect(HWND, HMENU, UINT, RECT *);
int W32API MenuItemFromPoint(HWND h, HMENU menu, POINT p) {
  U32_GUARD;
  if (!IsMenu(menu))
    return -1;
  DWORD saved = GetLastError();
  int count = GetMenuItemCount(menu), found = -1;
  HWND owner = h;
  struct u32_window *w = u32_window(h);
  if (!w || w->menu != menu)
    for (UINT i = 0; i < U32_WINDOWS; i++)
      if (u32_windows[i].handle && u32_windows[i].menu == menu) {
        owner = u32_windows[i].handle;
        break;
      }
  for (int i = 0; i < count && found < 0; i++) {
    RECT r;
    if (u32_menu_item_rect(owner, menu, (UINT)i, &r) && PtInRect(&r, p))
      found = i;
  }
  SetLastError(saved);
  return found;
}

/* ---- drawing --------------------------------------------------------------- */
/* Wine 10.0 win32u/defwnd.c NtUserDrawCaptionTemp and draw_caption_bar: the
 * caption band (solid, or with DC_GRADIENT the active/inactive gradient in
 * CiukiOS's 16 strips, as the child caption), the small icon and the text in
 * the caption font of SPI_GETNONCLIENTMETRICS. DC_INBUTTON draws the
 * button-face version with the 55AA pattern when active. Returns nonzero
 * (Microsoft "DrawCaption"; Wine returns FALSE). */
static void caption_bar(HDC dc, RECT r, DWORD style, BOOL active, BOOL gradient) {
  DWORD left = GetSysColor(active ? COLOR_ACTIVECAPTION : COLOR_INACTIVECAPTION);
  if (!gradient) {
    u32_color_rect(dc, r, left);
    return;
  }
  DWORD right = GetSysColor(active ? 27 : 28); /* COLOR_GRADIENT(IN)ACTIVECAPTION */
  int buttons = GetSystemMetrics(4 /* SM_CYCAPTION */) - 1;
  if ((style & WS_SYSMENU) && (style & (WS_MAXIMIZEBOX | WS_MINIMIZEBOX)))
    buttons += 2 * (GetSystemMetrics(30 /* SM_CXSIZE */) + 1);
  int from = style & WS_SYSMENU ? r.left + GetSystemMetrics(49 /* SM_CXSMICON */) : r.left;
  if (from > r.right)
    from = r.right;
  int to = r.right - buttons > from ? r.right - buttons : from;
  u32_color_rect(dc, (RECT){r.left, r.top, from, r.bottom}, left);
  u32_color_rect(dc, (RECT){to, r.top, r.right, r.bottom}, right);
  int width = to - from;
  for (int k = 0, strips = width > 0 ? 16 : 0; k < strips; k++) {
    RECT strip = {from + width * k / strips, r.top, from + width * (k + 1) / strips, r.bottom};
    DWORD c = 0;
    for (int shift = 0; shift < 24; shift += 8) {
      int a = (left >> shift) & 255, b = (right >> shift) & 255;
      c |= (DWORD)(a + (b - a) * k / (strips > 1 ? strips - 1 : 1)) << shift;
    }
    u32_color_rect(dc, strip, c);
  }
}
static BOOL draw_caption(HWND h, HDC dc, const RECT *rect, HFONT font, HICON icon,
                         const char *text, UINT flags) {
  if (!rect)
    return 0;
  RECT r = *rect;
  const struct u32_graphics *g = u32_graphics();
  if (flags & 0x10u /* DC_INBUTTON */) {
    u32_color_rect(dc, r, GetSysColor(COLOR_BTNFACE));
    HBRUSH pattern = u32_dither_brush();
    if ((flags & 1u /* DC_ACTIVE */) && g && pattern) {
      DWORD old = g->select(U32_PTR(dc), U32_PTR(pattern));
      g->patblt(U32_PTR(dc), r.left, r.top, r.right - r.left, r.bottom - r.top, 0xfa0089u);
      g->select(U32_PTR(dc), old);
    }
  } else
    caption_bar(dc, r, (DWORD)GetWindowLongA(h, GWL_STYLE), flags & 1u, flags & 0x20u /* DC_GRADIENT */);
  if ((flags & 4u /* DC_ICON */) && !(flags & 2u /* DC_SMALLCAP */)) {
    int cx = GetSystemMetrics(49 /* SM_CXSMICON */), cy = GetSystemMetrics(50 /* SM_CYSMICON */);
    POINT at = {r.left + 2, (r.bottom + r.top - cy) / 2};
    struct u32_window *w = u32_window(h);
    if (!icon && w)
      icon = u32_window_small_icon(w);
    DrawIconEx(dc, at.x, at.y, icon, cx, cy, 0, 0, 3 /* DI_NORMAL */);
    r.left = at.x + cx;
  }
  if (flags & 8u /* DC_TEXT */) {
    DWORD color = GetSysColor(flags & 0x10u ? COLOR_BTNTEXT : flags & 1u ? COLOR_CAPTIONTEXT
                                                                         : 19 /* COLOR_INACTIVECAPTIONTEXT */);
    HFONT made = 0;
    if (!font && g && g->font_indirect) {
      uint8_t metrics[340] = {0};
      w32_put32(metrics, sizeof(metrics));
      if (SystemParametersInfoA(41 /* SPI_GETNONCLIENTMETRICS */, sizeof(metrics), metrics, 0))
        made = font = (HFONT)(uintptr_t)g->font_indirect(
            (const struct u32_logfont *)(metrics + (flags & 2u ? 92 : 24)));
    }
    char title[256];
    if (!text) {
      if (GetWindowTextA(h, title, sizeof(title)) <= 0)
        title[0] = 0;
      text = title;
    }
    r.left += 2;
    u32_label(dc, r, text, font, color,
              (flags & 0x4000u ? 1u /* DT_CENTER */ : 0u) | 0x8824u /* SINGLELINE VCENTER NOPREFIX END_ELLIPSIS */);
    if (made && g)
      g->delete_object(U32_PTR(made));
  }
  return 1;
}
BOOL W32API DrawCaptionTempA(HWND h, HDC dc, const RECT *rect, HFONT font, HICON icon,
                             const char *text, UINT flags) {
  U32_GUARD;
  return draw_caption(h, dc, rect, font, icon, flags & 8u ? text : 0, flags);
}
BOOL W32API DrawCaptionTempW(HWND h, HDC dc, const RECT *rect, HFONT font, HICON icon,
                             const WCHAR *text, UINT flags) {
  U32_GUARD;
  char narrow[256];
  pointer_text(narrow, sizeof(narrow), text);
  return draw_caption(h, dc, rect, font, icon, (flags & 8u) && text ? narrow : 0, flags);
}
/* Wine 10.0 user32/nonclient.c DrawCaption. */
BOOL W32API DrawCaption(HWND h, HDC dc, const RECT *rect, UINT flags) {
  U32_GUARD;
  return draw_caption(h, dc, rect, 0, 0, 0, flags & 0x103fu);
}

/* Wine 10.0 user32/desktop.c PaintDesktop: the desktop pattern brush over
 * the desktop window's client area. The native desktop draws the CiukiOS
 * wallpaper; USER has no wallpaper bitmap, so the COLOR_BACKGROUND brush
 * (the desktop class background) is painted, as Wine paints without one. */
BOOL W32API PaintDesktop(HDC dc) {
  U32_GUARD;
  RECT r;
  GetClientRect(GetDesktopWindow(), &r);
  FillRect(dc, &r, GetSysColorBrush(1 /* COLOR_BACKGROUND */));
  return 1;
}
/* Wine 10.0 user32/desktop.c SetDeskWallpaper. */
BOOL W32API SetDeskWallpaper(const char *file) {
  return SystemParametersInfoA(20 /* SPI_SETDESKWALLPAPER */, 260, (void *)file, 1 /* SPIF_UPDATEINIFILE */);
}

/* ---- input, errors and resources ------------------------------------------- */
/* Wine 10.0 user32/sysparams.c SwapMouseButton: the previous state. */
BOOL W32API SwapMouseButton(BOOL swap) {
  BOOL previous = GetSystemMetrics(23 /* SM_SWAPBUTTON */) != 0;
  SystemParametersInfoA(33 /* SPI_SETMOUSEBUTTONSWAP */, (UINT)!!swap, 0, 0);
  return previous;
}
/* Wine 10.0 user32/input.c GetKBCodePage. */
UINT W32API GetKBCodePage(void) {
  return GetOEMCP();
}
/* Wine 10.0 user32/misc.c SetLastErrorEx: the error code; the type is not kept. */
void W32API SetLastErrorEx(DWORD error, DWORD type) {
  (void)type;
  SetLastError(error);
}

/* Wine 10.0 user32/cursoricon.c LookupIconIdFromDirectoryEx with
 * CURSORICON_FindBestIcon / CURSORICON_FindBestCursor over the resource
 * group directory (NEWHEADER + 14-byte RESDIR entries): the resource
 * identifier of the closest image. */
static BOOL res_entry(const uint8_t *dir, int n, BOOL cursor, int *cx, int *cy, int *bits) {
  if (n >= (int)w32_u16(dir + 4))
    return 0;
  const uint8_t *e = dir + 6 + n * 14;
  if (cursor) {
    *cx = w32_u16(e);
    *cy = w32_u16(e + 2);
    if (*cy == *cx * 2)
      *cy /= 2;
  } else {
    *cx = e[0];
    *cy = e[1];
    if (!*cx && !*cy)
      *cx = *cy = 256;
  }
  *bits = w32_u16(e + 6);
  return 1;
}
static int absolute(int v) { return v < 0 ? -v : v; }
static int best_icon(const uint8_t *dir, int width, int height, int depth) {
  UINT total = 0xffffffffu, color = 0xffffffffu, dx = 0, dy = 0;
  int cx, cy, bits, best = -1;
  if (!width)
    width = GetSystemMetrics(11 /* SM_CXICON */);
  if (!height)
    height = GetSystemMetrics(12 /* SM_CYICON */);
  for (int i = 0; total && res_entry(dir, i, 0, &cx, &cy, &bits); i++) {
    UINT x = absolute(width - cx), y = absolute(height - cy);
    if (total > x + y) {
      dx = x;
      dy = y;
      total = x + y;
    }
  }
  for (int i = 0; res_entry(dir, i, 0, &cx, &cy, &bits); i++)
    if ((UINT)absolute(width - cx) == dx && (UINT)absolute(height - cy) == dy &&
        color > (UINT)absolute(depth - bits)) {
      best = i;
      color = absolute(depth - bits);
    }
  return best;
}
static int best_cursor(const uint8_t *dir, int width, int height) {
  int cx, cy, bits, best = -1, mw = 0, mh = 0, mb = 0;
  if (!width)
    width = GetSystemMetrics(13 /* SM_CXCURSOR */);
  if (!height)
    height = GetSystemMetrics(14 /* SM_CYCURSOR */);
  for (int i = 0; res_entry(dir, i, 1, &cx, &cy, &bits); i++) {
    if (cx > width || cy > height || cx < mw || cy < mh)
      continue;
    if (cx == mw && cy == mh && bits <= mb)
      continue;
    best = i;
    mw = cx;
    mh = cy;
    mb = bits;
  }
  if (best != -1)
    return best;
  mw = mh = 255;
  for (int i = 0; res_entry(dir, i, 1, &cx, &cy, &bits); i++) {
    if (cx > mw || cy > mh)
      continue;
    if (cx == mw && cy == mh && bits <= mb)
      continue;
    best = i;
    mw = cx;
    mh = cy;
    mb = bits;
  }
  return best == -1 ? 0 : best;
}
int W32API LookupIconIdFromDirectoryEx(const uint8_t *dir, BOOL icon, int width, int height, UINT flags) {
  if (!dir || w32_u16(dir) || !(w32_u16(dir + 2) & 3))
    return 0;
  int depth = 1;
  if (!(flags & 1u /* LR_MONOCHROME */)) {
    HDC dc = GetDC(0);
    const struct u32_graphics *g = u32_graphics();
    depth = dc && g && g->device_caps ? g->device_caps(U32_PTR(dc), 12 /* BITSPIXEL */) : 32;
    if (dc)
      ReleaseDC(0, dc);
  }
  int n = icon ? best_icon(dir, width, height, depth) : best_cursor(dir, width, height);
  return n < 0 ? 0 : w32_u16(dir + 6 + n * 14 + 12);
}
int W32API LookupIconIdFromDirectory(const uint8_t *dir, BOOL icon) {
  return LookupIconIdFromDirectoryEx(dir, icon, 0, 0, icon ? 0 : 1u /* LR_MONOCHROME */);
}

/* ---- display settings, ANSI forms -------------------------------------------- */
/* Wine 10.0 user32/sysparams.c ChangeDisplaySettingsExA (gdi32/dc.c
 * GdiConvertToDevmodeW): DEVMODEA widened to DEVMODEW (the device and form
 * names convert, the rest moves by 32 and 64 bytes), then the Unicode call.
 * A DEVMODEA shorter than dmFields cannot convert and reports success. */
static LONG change_ex_a(const char *device, void *mode, HWND h, DWORD flags, void *param) {
  WCHAR name[64];
  if (device)
    u32_to_wide(name, 64, device, -1);
  if (!mode)
    return ChangeDisplaySettingsExW(device ? name : 0, 0, h, flags, param);
  const uint8_t *a = mode;
  UINT size = w32_u16(a + 36), extra = w32_u16(a + 38);
  if (size < 40)
    return 0; /* DISP_CHANGE_SUCCESSFUL */
  if (size > 156)
    size = 156;
  UINT wide_size = size + 32 + (size >= 70 + 32 ? 32 : 0);
  uint8_t *w = u32_alloc(wide_size + extra);
  if (!w)
    return 0;
  w32_fill(w, 0, wide_size + extra);
  char text[33];
  w32_copy(text, a, 32);
  text[32] = 0;
  u32_to_wide((WCHAR *)w, 32, text, -1);
  w32_copy(w + 64, a + 32, size - 32); /* "copy slightly more", as Wine */
  if (size >= 102) {
    w32_fill(w + 102, 0, 64);
    if (w32_u32(a + 40) & 0x10000u /* DM_FORMNAME */) {
      w32_copy(text, a + 70, 32);
      u32_to_wide((WCHAR *)(w + 102), 32, text, -1);
    }
    if (size > 102)
      w32_copy(w + 166, a + 102, size - 102);
  }
  w32_put16(w + 68, (uint16_t)wide_size);
  if (extra)
    w32_copy(w + wide_size, a + size, extra);
  LONG r = ChangeDisplaySettingsExW(device ? name : 0, w, h, flags, param);
  u32_free(w);
  return r;
}
/* fx-modeseam round 2 (review L6): the ANSI entry records its own return,
 * including the early success of a DEVMODEA too short to convert. */
LONG W32API ChangeDisplaySettingsExA(const char *device, void *mode, HWND h, DWORD flags, void *param) {
  extern int wsprintfA(char *,const char *,...);
  char record[192];DWORD saved=GetLastError(),caller=(DWORD)(uintptr_t)__builtin_return_address(0);
  wsprintfA(record,"[user32] display-call api=ChangeDisplaySettingsExA flags=%u null=%u caller=%u tick_ms=%u phase=request",
      flags,!mode,caller,GetTickCount());
  u32_debug_line(record);SetLastError(saved);
  LONG r=change_ex_a(device,mode,h,flags,param);
  saved=GetLastError();
  wsprintfA(record,"[user32] display-call api=ChangeDisplaySettingsExA flags=%u null=%u caller=%u result=%d tick_ms=%u phase=return",
      flags,!mode,caller,r,GetTickCount());
  u32_debug_line(record);SetLastError(saved);
  return r;
}
/* Wine 10.0 user32/sysparams.c EnumDisplaySettingsExA: the DEVMODEW answer
 * narrowed into DEVMODEA up to dmICMMethod (dmSize 124). */
BOOL W32API EnumDisplaySettingsExA(const char *device, DWORD index, void *mode, DWORD flags) {
  WCHAR name[64];
  if (device)
    u32_to_wide(name, 64, device, -1);
  _Alignas(WCHAR) uint8_t w[220] = {0};
  w32_put16(w + 68, sizeof(w));
  if (!EnumDisplaySettingsExW(device ? name : 0, index, w, flags))
    return 0;
  uint8_t *a = mode;
  if (!a)
    return u32_fail(87);
  w32_put16(a + 36, 124); /* FIELD_OFFSET(DEVMODEA, dmICMMethod) */
  w32_put16(a + 32, w32_u16(w + 64));
  w32_put16(a + 34, w32_u16(w + 66));
  char text[33];
  u32_to_ansi(text, sizeof(text), (const WCHAR *)w, 32);
  text[32] = 0;
  w32_fill(a, 0, 32);
  w32_copy(a, text, w32_strlen(text) < 32 ? w32_strlen(text) + 1 : 32);
  w32_put16(a + 38, 0);
  w32_put32(a + 104, w32_u32(w + 168)); /* dmBitsPerPel */
  w32_put32(a + 112, w32_u32(w + 176)); /* dmPelsHeight */
  w32_put32(a + 108, w32_u32(w + 172)); /* dmPelsWidth */
  w32_put32(a + 116, w32_u32(w + 180)); /* dmDisplayFlags */
  w32_put32(a + 120, w32_u32(w + 184)); /* dmDisplayFrequency */
  w32_put32(a + 40, w32_u32(w + 72));   /* dmFields */
  w32_put32(a + 44, w32_u32(w + 76));   /* dmPosition */
  w32_put32(a + 48, w32_u32(w + 80));
  w32_put32(a + 52, w32_u32(w + 84));   /* dmDisplayOrientation */
  w32_put32(a + 56, w32_u32(w + 88));   /* dmDisplayFixedOutput */
  return 1;
}
/* Wine 10.0 user32/sysparams.c EnumDisplayDevicesA: DISPLAY_DEVICEW (840
 * bytes) narrowed into DISPLAY_DEVICEA (424); DeviceID and DeviceKey only as
 * far as the caller's cb reaches. */
BOOL W32API EnumDisplayDevicesA(const char *device, DWORD index, void *record, DWORD flags) {
  WCHAR name[64];
  if (device)
    u32_to_wide(name, 64, device, -1);
  _Alignas(WCHAR) uint8_t w[840] = {0};
  w32_put32(w, sizeof(w));
  if (!EnumDisplayDevicesW(device ? name : 0, index, w, flags))
    return 0;
  uint8_t *a = record;
  if (!a)
    return u32_fail(87);
  DWORD cb = w32_u32(a);
  u32_to_ansi((char *)a + 4, 32, (const WCHAR *)(w + 4), -1);
  u32_to_ansi((char *)a + 36, 128, (const WCHAR *)(w + 68), -1);
  w32_put32(a + 164, w32_u32(w + 324));
  if (cb >= 168 + 128)
    u32_to_ansi((char *)a + 168, 128, (const WCHAR *)(w + 328), -1);
  if (cb >= 296 + 128)
    u32_to_ansi((char *)a + 296, 128, (const WCHAR *)(w + 584), -1);
  return 1;
}
