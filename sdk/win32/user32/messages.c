/* SPDX-License-Identifier: LGPL-2.1-or-later */
#include "internal.h"
#include <w32/controls.h>
UINT u32_message_calls; /* fx-turncost: W32_MESSAGE calls made (the empty-peek record) */
BOOL u32_message(struct ciuki_w32_message_args *a) {
  u32_message_calls++;
  /* fx-w32first: another thread (possibly another process) may look this
   * window up in w32srv's directory: deferred creation changes go first.
   * Tid 0 names the calling thread itself (queue marks and reads). */
  if (u32_sync_deferred && a->tid && a->tid != u32_tid())
    u32_sync_flush();
  /* fx-xprocwin: the program's own placements reach the window server
   * before a message to a thread of another process, or a reply, can let
   * that process look at the windows (runtime.c u32_geometry_flush). */
  if ((a->tid && a->tid != u32_tid() && !u32_existing_thread(a->tid)) || a->action == W32_MSG_REPLY)
    u32_geometry_flush();
  a->header = K32_HEADER(W32_MESSAGE, *a);
  a->result = a->error = 0;
  UINT saved = u32_suspend();
  int32_t status = u32_backend.call(a, sizeof(*a));
  u32_resume(saved);
  return status ? u32_fail(87) : a->error ? u32_fail(a->error) : 1;
}
/* fx-q3msg: the queue status page, as Wine 10.0 win32u/message.c
 * check_queue_bits reads queue_shm_t: a call whose answer the page shows to
 * be "nothing" is not made (the kernel keeps the page current; a stale value
 * only ever shows something pending). */
const volatile struct ciuki_w32_queue_status *u32_queue_page(void) {
  if (!u32_backend.queue_status)
    return 0;
  const volatile struct ciuki_w32_queue_status *s = u32_backend.queue_status();
  return s && s->version == CIUKI_W32_QUEUE_VERSION ? s : 0;
}
const volatile struct ciuki_w32_queue_thread *u32_queue_record_for(DWORD tid) {
  const volatile struct ciuki_w32_queue_status *s = u32_queue_page();
  for (UINT i = 0; s && tid && i < CIUKI_W32_QUEUE_THREADS; i++)
    if (s->threads[i].tid == tid)
      return &s->threads[i];
  return 0;
}
const volatile struct ciuki_w32_queue_thread *u32_queue_record(void) {
  struct u32_thread *t = u32_thread();
  const volatile struct ciuki_w32_queue_status *s = t && !t->queue_bypass ? u32_queue_page() : 0;
  if (!s)
    return 0;
  UINT i = t->queue_slot;
  if (i && i <= CIUKI_W32_QUEUE_THREADS && s->threads[i - 1].tid == t->id)
    return &s->threads[i - 1];
  for (i = 0; i < CIUKI_W32_QUEUE_THREADS; i++)
    if (s->threads[i].tid == t->id) {
      t->queue_slot = i + 1;
      return &s->threads[i];
    }
  return 0;
}
BOOL u32_pointer_message(UINT m) {
  switch (m) {
  case U32_DESTROY:
  case WM_CREATE:
  case WM_NCCREATE:
  case WM_GETMINMAXINFO:
  case WM_SETTEXT:
  case WM_GETTEXT:
  case WM_COPYDATA:
  case WM_PAINTCLIPBOARD:
  case WM_SIZECLIPBOARD:
  case WM_ASKCBFORMATNAME:
  case WM_MDICREATE:    /* fx-mdi: MDICREATESTRUCT */
  case WM_MDIGETACTIVE: /* fx-mdi: BOOL *maximized */
  case WM_NEXTMENU:     /* fx-mdi: MDINEXTMENU */
  case 0x2b:
  case 0x2c:
  case 0x46:
  case 0x47:
  case 0x83:
    return 1;
  default:
    return 0;
  }
}
/* ---- fx-sshchk round 6: HWND_BROADCAST across processes ------------------
 * Microsoft Learn, SendMessage/PostMessage/SendMessageTimeout: with
 * HWND_BROADCAST "the message is sent to all top-level windows in the
 * system ... but the message is not sent to child windows". Wine 10.0
 * win32u/message.c: is_broadcast (HWND_BROADCAST or HWND_TOPMOST),
 * is_message_broadcastable (a message below WM_USER or a registered one,
 * 0xC000 and up; private WM_USER..0xBFFF messages go nowhere) and
 * broadcast_message (every top-level window, failures ignored, result 1).
 * On CiukiOS each process keeps its own window table, so the windows come
 * from the w32srv window directory (u32_broadcast_targets); native windows
 * (Files, the desktop, other libdeskui programs) are not Win32 windows, and
 * a broadcast of the Explorer settings reaches them through the desktop
 * (u32_broadcast_native). */
BOOL u32_is_broadcast(HWND h) { return h == (HWND)(uintptr_t)0xffff || h == (HWND)(intptr_t)-1; }
/* fx-sshchk round 7: the messages whose parameters carry a pointer, which
 * the asynchronous calls refuse (PostMessage, PostThreadMessage,
 * SendNotifyMessage, SendMessageCallback: FALSE, ERROR_MESSAGE_SYNC_ONLY):
 * Wine 10.0 win32u/message.c message_pointer_flags and is_pointer_message
 * (WM_DEVICECHANGE only with a DEV_BROADCAST_HDR, wParam bit 0x8000), the
 * same table ReactOS uses. Microsoft, PostMessage and SendNotifyMessage: "If
 * you send a message in the range below WM_USER to the asynchronous message
 * functions (PostMessage, SendNotifyMessage, and SendMessageCallback), its
 * message parameters cannot include pointers. Otherwise, the operation will
 * fail." The refusal does not depend on the target: Wine's conformance
 * tests (dlls/user32/tests/msg.c test_message_conversion, which pass on
 * Windows) expect it for a window of the calling thread too. The message
 * number decides, whatever lParam holds (WM_SETTINGCHANGE with lParam NULL
 * is refused as well). Only SendMessage and SendMessageTimeout marshal
 * these parameters (WM_SETTEXT, WM_GETTEXT, WM_COPYDATA, WM_SETTINGCHANGE,
 * WM_DEVMODECHANGE) into another process. u32_pointer_message adds USER's
 * own private requests and the clipboard viewer messages. */
BOOL u32_sync_only_message(UINT m, WPARAM wp) {
  static const unsigned short pointers[] = {
      0x01, 0x0c, 0x0d, 0x1a, 0x1b, 0x24, 0x2b, 0x2c, 0x2d, 0x39, 0x46, 0x47, 0x4a, 0x53, 0x7c, 0x7d,
      0x81, 0x83, 0x87, 0xb0, 0xb2, 0xb3, 0xb4, 0xc2, 0xc4, 0xcb, 0xe1, 0xe9, 0xea, 0xeb,
      0x140, 0x143, 0x145, 0x148, 0x14a, 0x14c, 0x14d, 0x152, 0x158, 0x164,
      0x180, 0x181, 0x189, 0x18c, 0x18d, 0x18f, 0x191, 0x192, 0x196, 0x198, 0x1a2,
      0x213, 0x214, 0x216, 0x220, 0x229, 0x22a, 0x22b, 0x22d, 0x22e, 0x22f, 0x30c};
  if (m == 0x219)
    return (wp & 0x8000) != 0; /* WM_DEVICECHANGE with a DEV_BROADCAST_HDR */
  for (UINT i = 0; i < sizeof(pointers) / sizeof(pointers[0]); i++)
    if (pointers[i] == m)
      return 1;
  return u32_pointer_message(m);
}
/* The pointer messages USER does not copy into another process (WM_SETTEXT,
 * WM_GETTEXT, WM_COPYDATA, WM_SETTINGCHANGE and WM_DEVMODECHANGE are
 * copied by the synchronous sends), and the DDE messages, whose
 * conversations between processes go through USER's authenticated
 * transport (dde.c, progman.c), never raw: a synchronous broadcast skips
 * other processes' windows for these, so no address of this process
 * reaches another one. */
BOOL u32_broadcast_foreign_skip(UINT m, WPARAM wp) {
  if (m >= 0x3e0 && m <= 0x3e8)
    return 0; /* raw DDE is marshalled per recipient */
  if (m == WM_COPYDATA || m == WM_SETTEXT || m == WM_GETTEXT || m == 0x1a || m == 0x1b)
    return 0;
  return u32_sync_only_message(m, wp);
}
BOOL u32_broadcast(const struct u32_broadcast_call *c) {
  if (c->m >= WM_USER && c->m < 0xc000)
    return 1;
  UINT n = 0;
  HWND *hs = u32_broadcast_targets(&n);
  if (!hs)
    return u32_fail(8);
  DWORD self = u32_pid();
  for (UINT i = 0; i < n; i++) {
    DWORD pid = 0;
    if (!IsWindow(hs[i]) || !GetWindowThreadProcessId(hs[i], &pid))
      continue;
    if (pid != self && u32_broadcast_foreign_skip(c->m, c->wp))
      continue;
    DWORD error = GetLastError();
    c->each(hs[i], c);
    SetLastError(error);
  }
  u32_free(hs);
  u32_broadcast_native(c->m, c->wp, c->lp, c->wide);
  return 1;
}
/* fx-sshchk round 6: the copy of a WM_SETTINGCHANGE (WM_WININICHANGE) or
 * WM_DEVMODECHANGE string for a send to another thread, which the kernel
 * hands to the receiver as its lParam (src/kernel/proc/win32/message.c
 * string_message): Windows copies these strings between processes (Wine
 * 10.0 win32u/message.c pack_message). 1 with *buffer and *bytes (both 0
 * when there is nothing to copy), 0 with the last error set. */
BOOL u32_string_copy(UINT m, LPARAM lp, uint8_t **buffer, DWORD *bytes) {
  *buffer = 0;
  *bytes = 0;
  if ((m != 0x1a && m != 0x1b) || !lp)
    return 1;
  const char *text = (const char *)lp;
  DWORD n = 0;
  while (n < 65535 && text[n])
    n++;
  if (text[n])
    return u32_fail(87);
  *buffer = u32_alloc(n + 1);
  if (!*buffer)
    return u32_fail(8);
  w32_copy(*buffer, text, n + 1);
  *bytes = n + 1;
  return 1;
}
static void post_each(HWND h, const struct u32_broadcast_call *c) { PostMessageA(h, c->m, c->wp, c->lp); }
static void send_each(HWND h, const struct u32_broadcast_call *c) { SendMessageA(h, c->m, c->wp, c->lp); }
static void notify_each(HWND h, const struct u32_broadcast_call *c) { SendNotifyMessageA(h, c->m, c->wp, c->lp); }
static void timeout_each(HWND h, const struct u32_broadcast_call *c) {
  uintptr_t ignored = 0;
  SendMessageTimeoutA(h, c->m, c->wp, c->lp, c->flags, c->ms, &ignored);
}
BOOL u32_queue(DWORD tid, HWND h, UINT m, WPARAM wp, LPARAM lp, UINT bits,
               DWORD time, POINT pt) {
  struct ciuki_w32_message_args a = {
      .action = W32_MSG_POST,
      .tid = tid,
      .bits = bits,
      .message = {U32_PTR(h), m, (DWORD)wp, (DWORD)lp, time, pt.x, pt.y}};
  return u32_message(&a);
}
BOOL W32API PostThreadMessageA(DWORD tid, UINT m, WPARAM wp, LPARAM lp) {
  U32_GUARD;
  if (u32_sync_only_message(m, wp)) /* fx-sshchk round 7: Wine NtUserPostThreadMessage */
    return u32_fail(1159);
  return u32_queue(tid, 0, m, wp, lp, QS_POSTMESSAGE, u32_ticks(), u32_pointer);
}
BOOL W32API PostMessageA(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  U32_GUARD;
  LRESULT dde;
  if (u32_progman_message(h,m,wp,lp,&dde)) return 1;
  int raw=u32_dde_wire_send(h,m,wp,lp,0,0,&dde);
  if(raw)return raw>0;
  /* fx-sshchk round 7: a pointer message is never posted, to any window or
   * HWND_BROADCAST (Wine NtUserPostMessage: ERROR_MESSAGE_SYNC_ONLY). */
  if (u32_sync_only_message(m, wp))
    return u32_fail(1159);
  if (u32_is_broadcast(h)) {
    struct u32_broadcast_call c = {.m = m, .wp = wp, .lp = lp, .each = post_each};
    return u32_broadcast(&c);
  }
  DWORD tid = h ? GetWindowThreadProcessId(h, 0) : u32_tid();
  if (!tid)
    return u32_fail(1400);
  return u32_queue(tid, h, m, wp, lp, QS_POSTMESSAGE, u32_ticks(), u32_pointer);
}
/* fx-sshchk round 7: USER's own notifications to the process's windows
 * (the desktop's setting, regional and appearance events, a
 * SystemParametersInfo SPIF_SENDCHANGE), which Windows sends from the
 * system with lParam NULL, an SPI action or a section name. The public
 * asynchronous calls refuse WM_SETTINGCHANGE (u32_sync_only_message), so
 * these use the queue and the notify path directly: a posted message
 * without a pointer, and a notify whose string the kernel copies for a
 * thread of this process (src/kernel/proc/win32/message.c string_message;
 * the kernel refuses the copy towards another process). */
BOOL u32_post_system(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  DWORD tid = GetWindowThreadProcessId(h, 0);
  if (!tid)
    return u32_fail(1400);
  return u32_queue(tid, h, m, wp, lp, QS_POSTMESSAGE, u32_ticks(), u32_pointer);
}
static LRESULT send(HWND h, UINT m, WPARAM wp, LPARAM lp, UINT flags,
                    UINT timeout, uintptr_t *output, BOOL notify);
BOOL u32_notify_system(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  DWORD pid = 0;
  if (!GetWindowThreadProcessId(h, &pid))
    return u32_fail(1400);
  if (pid != u32_pid())
    return u32_fail(1159); /* only this process's windows */
  return !!send(h, m, wp, lp, 0, 0, 0, 1);
}
void W32API PostQuitMessage(int code) {
  U32_GUARD;
  struct ciuki_w32_message_args a = {.action = W32_MSG_QUIT,
                                     .message = {.wparam = code}};
  u32_message(&a);
}
LRESULT W32API CallWindowProcA(WNDPROC proc, HWND h, UINT m, WPARAM wp,
                               LPARAM lp) {
  U32_GUARD;
  /* f5-20B: a 0xFFFFxxxx procedure handle names a Unicode procedure. */
  BOOL wide;
  WNDPROC p = u32_proc_decode((uintptr_t)proc, 0, &wide);
  return u32_call_proc(p, wide, 0, h, m, wp, lp);
}
LRESULT u32_invoke(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  struct u32_child_outline *outline __attribute__((cleanup(u32_child_outline_resume))) =
      u32_child_outline_suspend();
  struct u32_window *w = u32_window(h);
  if (!w)
    return 0;
  LRESULT dde_result;
  if(m==WM_COPYDATA && u32_dde_wire_receive(h,wp,lp,&dde_result))return dde_result;
  if(m==WM_COPYDATA && u32_dde_raw_message(h,wp,lp,&dde_result))return dde_result;
  if (m == WM_COPYDATA && u32_winpos_request(h, lp, &dde_result)) /* fx-xprocwin */
    return dde_result;
  /* fx-hlreturn round 4 (review r3, finding 5): 4, DirectDraw's activation
   * for a mode was refused on another thread; this, the window's thread, ends
   * its own activation of the window (input.c w32_user_display_activate_may).
   * Round 6 (review r5, finding 1): round 5's notice 5 is gone; the window's
   * activation itself ends a background form (input.c activate_thread). */
  if (m == U32_FOREGROUND)
    return wp==4 ? (LRESULT)w32_user_display_activate_may((uintptr_t)h, U32_DISPLAY_NOTICE_END)
           : wp==3 ? ReleaseCapture() : wp==2 ? (LRESULT)SetActiveWindow(h) : u32_foreground_request(h);
  if (m == U32_REFRAME) /* fx-xprocwin round 4 */
    return u32_reframe(h, wp, lp);
  if (U32_FOREIGN_REQUEST(m)) /* fx-xprocwin: another process's ShowWindow, EnableWindow, SetWindowLong */
    return u32_foreign_request(h, m, wp, lp);
  if (m == U32_DESTROY) {
    /* Private, system-range message: an application cannot forge it. */
    if (!w->destroy_request)
      return 0;
    w->destroy_request = 0;
    return u32_destroy(w, U32_NORMAL);
  }
  WNDPROC proc = w->proc;
  struct {
    LPARAM lParam;
    WPARAM wParam;
    UINT message;
    HWND hwnd;
  } call = {lp, wp, m, h};
  u32_hooks(4, 0, 0, (LPARAM)&call);
  BOOL measure=u32_display_leased() && (m==WM_PAINT || m==WM_ERASEBKGND || m==WM_DRAWITEM);
  DWORD started=measure ? u32_ticks() : 0;
  DWORD paint_epoch=measure ? u32_paint_page_message(h,m,0,1,0) : 0;
  LRESULT result=u32_call_proc(proc, w->unicode, 0, h, m, wp, lp);
  DWORD elapsed=measure ? u32_ticks()-started : 0;
  if (measure) (void)u32_paint_page_message(h,m,elapsed,0,paint_epoch);
  return result;
}
/* fx-hlplay: SESSION polls the session notifications first (one W32_SERVICE
 * call). PeekMessage polls them once per call through u32_pump and asks for
 * sent messages without it: an empty PeekMessage made three of these calls
 * (upd12a: Service 512.9 was 8083 of 28082 calls a second of Half-Life's
 * launcher loop). */
static BOOL sent_message(BOOL session) {
  if (session)
    u32_session_pump();
  struct u32_thread *t = u32_thread();
  if (!t)
    return 0;
  /* fx-q3msg: no sent record queued and no QS_SENDMESSAGE change to clear. */
  const volatile struct ciuki_w32_queue_thread *q = u32_queue_record();
  if (q && !((q->queued | q->changed) & QS_SENDMESSAGE))
    return 0;
  struct ciuki_w32_message_args a = {.action = W32_MSG_GET,
                                     .bits = QS_SENDMESSAGE};
  /* First query discovers payload length without removing a short-buffer send.
   */
  if (!u32_message(&a) && GetLastError() != 122)
    return 0;
  if (a.error == 122) {
    a.buffer = 0;
    void *data = u32_alloc(a.bytes);
    if (!data)
      return 0;
    a.buffer = U32_PTR(data);
    a.error = a.result = 0;
    if (!u32_message(&a)) {
      u32_free(data);
      return 0;
    }
  }
  if (!a.result || !a.token)
    return 0;
  void *data = (void *)(uintptr_t)a.buffer;
  /* fx-exitq3b: the frame is published in the thread record, so it lives
   * in the USER heap and never on this stack. The record is cleaned up by
   * another thread when this one is terminated (w32_user_thread_cleanup),
   * and the kernel may have reclaimed this stack by then. */
  struct u32_send_frame *frame = u32_alloc(sizeof(*frame));
  if (!frame) {
    struct ciuki_w32_message_args r = {.action = W32_MSG_REPLY,
                                       .token = a.token,
                                       .buffer = U32_PTR(data),
                                       .bytes = a.bytes};
    u32_message(&r); /* the sender gets 0 instead of waiting forever */
    u32_free(data);
    return 1;
  }
  *frame = (struct u32_send_frame){t->send, a.token, data, a.bytes, 0};
  t->send = frame;
  LPARAM lp = a.message.lparam;
  COPYDATASTRUCT copy;
  if (a.message.message == WM_COPYDATA && a.bytes >= 8) {
    copy.dwData = w32_u32(data);
    copy.cbData = w32_u32((uint8_t *)data + 4);
    copy.lpData = (uint8_t *)data + 8;
    if (copy.cbData > a.bytes - 8) {
      ReplyMessage(0);
      goto done;
    }
    lp = (LPARAM)&copy;
  }
  LRESULT result = u32_invoke((HWND)(uintptr_t)a.message.window,
                              a.message.message, a.message.wparam, lp);
  if (!frame->replied)
    ReplyMessage(result);
done:
  t->send = frame->prev;
  u32_free(data);
  u32_free(frame);
  return 1;
}
BOOL u32_sent(void) { return sent_message(1); }
BOOL W32API InSendMessage(void) {
  U32_GUARD;
  struct u32_thread *t = u32_thread();
  return t && t->send;
}
BOOL W32API ReplyMessage(LRESULT result) {
  U32_GUARD;
  struct u32_thread *t = u32_thread();
  if (!t || !t->send || t->send->replied)
    return 0;
  struct u32_send_frame *f = t->send;
  struct ciuki_w32_message_args a = {.action = W32_MSG_REPLY,
                                     .token = f->token,
                                     .buffer = U32_PTR(f->data),
                                     .bytes = f->bytes,
                                     .message = {.lparam = (DWORD)result}};
  if (!u32_message(&a))
    return 0;
  f->replied = 1;
  return 1;
}
static LRESULT send(HWND h, UINT m, WPARAM wp, LPARAM lp, UINT flags,
                    UINT timeout, uintptr_t *output, BOOL notify) {
  LRESULT display_result=0;
  int display=notify ? 0 : u32_clip_display_send(h,m,wp,lp,&display_result);
  if (display) {
    if (output) *output=display_result; return display>0;
  }
  DWORD pid = 0, tid = GetWindowThreadProcessId(h, &pid);
  if (!tid)
    return u32_fail(1400);
  LRESULT raw_result=0;
  int raw=u32_dde_wire_send(h,m,wp,lp,!notify,timeout,&raw_result);
  if(raw){if(output)*output=raw_result;return raw>0;}
  if (tid == u32_tid()) {
    LRESULT r = u32_invoke(h, m, wp, lp);
    if (output)
      *output = r;
    return 1;
  }
  if ((pid != u32_pid() && u32_pointer_message(m) && m != WM_COPYDATA &&
       m != WM_GETTEXT && m != WM_SETTEXT) ||
      (notify && u32_pointer_message(m)))
    return u32_fail(87);
  uint8_t *buffer = 0;
  DWORD bytes = 0;
  if (m == WM_SETTEXT) {
    if (!lp)
      return u32_fail(87);
    bytes = w32_strlen((char *)lp) + 1;
    if (bytes > 65536)
      return u32_fail(87);
    buffer = u32_alloc(bytes);
    if (buffer)
      w32_copy(buffer, (void *)lp, bytes);
  } else if (m == WM_GETTEXT) {
    if (!lp || !wp || wp > 65536)
      return u32_fail(87);
    bytes = wp;
    buffer = u32_alloc(bytes);
  } else if (m == WM_COPYDATA) {
    const COPYDATASTRUCT *c = (void *)lp;
    if (!c || c->cbData > 65528 || (c->cbData && !c->lpData))
      return u32_fail(87);
    bytes = c->cbData + 8;
    buffer = u32_alloc(bytes);
    if (buffer) {
      w32_put32(buffer, c->dwData);
      w32_put32(buffer + 4, c->cbData);
      if (c->cbData)
        w32_copy(buffer + 8, c->lpData, c->cbData);
    }
  } else if (!u32_string_copy(m, lp, &buffer, &bytes)) { /* fx-sshchk round 6 */
    return 0;
  }
  if (bytes && !buffer)
    return 0;
  struct ciuki_w32_message_args a = {
      .action = notify ? W32_MSG_NOTIFY : W32_MSG_START,
      .tid = tid,
      .buffer = U32_PTR(buffer),
      .bytes = bytes,
      .message = {U32_PTR(h), m, (DWORD)wp, (DWORD)lp, u32_ticks(),
                  u32_pointer.x, u32_pointer.y}};
  if (!u32_message(&a)) {
    u32_free(buffer);
    return 0;
  }
  if (notify) {
    u32_free(buffer);
    return 1;
  }
  DWORD start = u32_ticks();
  while (a.token) {
    if (!(flags & 1))
      while (u32_sent()) {
      }
    a.action = W32_MSG_POLL_REPLY;
    if (!u32_message(&a)) {
      u32_free(buffer);
      return 0;
    }
    if (!a.token)
      break;
    if (timeout != W32_INFINITE && (DWORD)(u32_ticks() - start) >= timeout) {
      struct ciuki_w32_message_args cancel = {.action = W32_MSG_CANCEL,
                                              .token = a.token};
      u32_message(&cancel);
      u32_free(buffer);
      return u32_fail(1460);
    }
    UINT saved = u32_suspend();
    const struct u32_wait_hooks *hooks = u32_block_begin();
    u32_backend.pause(1);
    u32_block_end(hooks);
    u32_resume(saved);
  }
  if (m == WM_GETTEXT && bytes) {
    DWORD copied = a.result < bytes ? a.result : bytes - 1;
    w32_copy((void *)lp, buffer, copied + 1);
  }
  if (output)
    *output = (int32_t)a.result;
  u32_free(buffer);
  return 1;
}
LRESULT W32API SendMessageTimeoutA(HWND h, UINT m, WPARAM wp, LPARAM lp,
                                   UINT flags, UINT ms, uintptr_t *r) {
  U32_GUARD;
  LRESULT dde;
  if(u32_progman_message(h,m,wp,lp,&dde)){if(r)*r=dde;return 1;}
  if (flags & ~0x2bu)
    return u32_fail(87);
  if (u32_is_broadcast(h)) { /* fx-sshchk round 6: each window in turn; Wine: result 1 */
    struct u32_broadcast_call c = {.m = m, .wp = wp, .lp = lp, .flags = flags, .ms = ms, .each = timeout_each};
    if (!u32_broadcast(&c))
      return 0;
    if (r)
      *r = 1;
    return 1;
  }
  return send(h, m, wp, lp, flags, ms, r, 0);
}
LRESULT W32API SendMessageA(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  U32_GUARD;
  LRESULT dde;
  if (u32_progman_message(h,m,wp,lp,&dde)) return dde;
  if (u32_is_broadcast(h)) {
    struct u32_broadcast_call c = {.m = m, .wp = wp, .lp = lp, .each = send_each};
    return u32_broadcast(&c);
  }
  uintptr_t r = 0;
  send(h, m, wp, lp, 0, W32_INFINITE, &r, 0);
  return (LRESULT)r;
}
BOOL W32API SendNotifyMessageA(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  U32_GUARD;
  if (u32_sync_only_message(m, wp)) /* fx-sshchk round 7: Wine send_notify_message */
    return u32_fail(1159);
  if (u32_is_broadcast(h)) {
    struct u32_broadcast_call c = {.m = m, .wp = wp, .lp = lp, .each = notify_each};
    return u32_broadcast(&c);
  }
  return !!send(h, m, wp, lp, 0, 0, 0, 1);
}
static BOOL filter(HWND h, UINT m, HWND wanted, UINT lo, UINT hi) {
  return m == WM_QUIT ||
         ((!wanted || (wanted == (HWND)(intptr_t)-1
                           ? !h
                           : h == wanted || IsChild(wanted, h))) &&
          ((!lo && !hi) || (m >= lo && m <= hi)));
}
/* fx-bc-w32q round 6: which of two windows waiting for WM_PAINT Windows
 * paints first: an ancestor before its descendants, otherwise the one on
 * the branch higher in the stacking order (Wine 10.0 server/window.c
 * find_child_to_repaint walks the children top to bottom). Siblings that do
 * not clip each other overlap as on Windows: the lower one paints last. */
static BOOL paints_first(struct u32_window *a, struct u32_window *b) {
  struct u32_window *ca[24], *cb[24];
  UINT na = 0, nb = 0;
  for (struct u32_window *p = a; p && na < 24; p = u32_window(p->parent))
    ca[na++] = p;
  for (struct u32_window *p = b; p && nb < 24; p = u32_window(p->parent))
    cb[nb++] = p;
  while (na && nb && ca[na - 1] == cb[nb - 1])
    na--, nb--;
  if (!na)
    return 1;
  if (!nb)
    return 0;
  struct u32_window *x = ca[na - 1], *y = cb[nb - 1];
  BOOL tx = !!(x->exstyle & WS_EX_TOPMOST), ty = !!(y->exstyle & WS_EX_TOPMOST);
  if (!x->parent && !y->parent && tx != ty)
    return tx;
  return x->z > y->z;
}
/* fx-turncost: u32_suspends when the last u32_mark began its scan; a later
 * value means the USER lock was released since (another thread may have
 * changed a window or a timer), PeekMessage then scans again itself. */
static UINT mark_serial;
/* Returns this thread's QS_PAINT and QS_TIMER as found by its scan.
 * fx-turncost: one pass over the windows finds this thread's paint and the
 * other threads' (two passes before: each window slot is a 4.4 KB record,
 * one cache line and one TLB entry per slot visited). The predicates and
 * the order of the MARK calls are those of the two passes. */
UINT u32_mark(void) {
  UINT bits = 0;
  DWORD tid = u32_tid(), now = u32_ticks();
  mark_serial = u32_suspends;
  DWORD others[U32_WINDOWS]; UINT count = 0;
  u32_paint_scan(1); /* fx-wormsmatch: this loop makes no call that releases USER */
  for (UINT i = 0; i < u32_window_end; i++) {
    struct u32_window *w = &u32_windows[i];
    if (!w->handle || !w->redraw || !u32_needs_paint(w) || IsIconic(w->handle) || !u32_paintable(w))
      continue;
    if (w->tid == tid) {
      bits |= QS_PAINT;
      continue;
    }
    /* A different GUI thread can invalidate our windows while we are blocked.
     * Publish its paint readiness now; the owner still synthesizes WM_PAINT. */
    UINT j = 0;
    while (j < count && others[j] != w->tid) j++;
    if (j == count)
      others[count++] = w->tid;
  }
  u32_paint_scan(0);
  for (UINT i = 0; i < U32_TIMERS; i++)
    if (u32_timers[i].tid == tid && (int32_t)(now - u32_timers[i].due) >= 0)
      bits |= QS_TIMER;
  struct ciuki_w32_message_args a = {
      .action = W32_MSG_MARK,
      .bits = bits,
      .message = {.wparam = QS_PAINT | QS_TIMER}};
  /* fx-q3msg: a MARK that changes no bit is not made. */
  const volatile struct ciuki_w32_queue_thread *q = u32_queue_record();
  if (!q || (q->synthetic & (QS_PAINT | QS_TIMER)) != bits)
    u32_message(&a);
  for (UINT j = 0; j < count; j++) {
    const volatile struct ciuki_w32_queue_thread *other = u32_queue_page() ? u32_queue_record_for(others[j]) : 0;
    if (other && (other->synthetic & QS_PAINT)) continue;   /* fx-q3msg: already marked */
    struct ciuki_w32_message_args paint={.action=W32_MSG_MARK,.tid=others[j],
        .bits=QS_PAINT,.message={.wparam=QS_PAINT}};
    u32_message(&paint);
  }
  return bits;
}
static void msg_from(MSG *m, const struct ciuki_w32_message *n) {
  *m = (MSG){(HWND)(uintptr_t)n->window, n->message, n->wparam,
             (int32_t)n->lparam,         n->time,    {n->x, n->y}};
}
/* fx-turncost: the per-process empty-peek record (Half-Life's launcher
 * menu, trial upd12t: hl.exe's main thread 470-480 ms a second in user mode
 * in its MFC idle loop, PeekMessage(PM_NOREMOVE) and OnIdle). Every 2 s
 * window with 200 or more PeekMessage calls that found nothing writes
 * "[user32] empty-peek pid= window_ms= peeks= empty= polls= yields= calls=
 * work_us= yield_us= max_us=": the PeekMessage calls of the process, those
 * that found nothing, the empty internal peeks (GetMessage, modal loops),
 * the yields, the W32_MESSAGE calls the empty PeekMessage calls made, the
 * time those spent in USER before their yield, in the yield
 * (W32_S_YIELD_PROCESS: the kernel call, and any thread of the process it
 * let run) and the longest one. The time-stamp counter, converted with the
 * window's own milliseconds (no calibration constant). At most 300 records
 * a process (10 minutes of such a loop). USER's lock makes it one writer. */
static struct {
  DWORD since;
  uint64_t tsc, work, yield, max;
  UINT peeks, empty, polls, yields, calls, records;
} peek_cost;
int64_t u32_div64(int64_t, int64_t); /* classic.c */
static uint64_t peek_tsc(void) { return __builtin_ia32_rdtsc(); }
static DWORD peek_us(uint64_t cycles, uint64_t window_cycles, DWORD window_ms) {
  return window_cycles ? (DWORD)u32_div64((int64_t)(cycles * 1000u * window_ms), (int64_t)window_cycles) : 0;
}
static void peek_account(DWORD now, BOOL pub, BOOL empty, BOOL yielded, uint64_t work, uint64_t yield_cycles, UINT calls) {
  uint64_t tsc = peek_tsc();
  if (!peek_cost.since) {
    peek_cost.since = now ? now : 1;
    peek_cost.tsc = tsc;
  }
  if (pub) {
    peek_cost.peeks++;
    if (empty) {
      peek_cost.empty++;
      peek_cost.yields += yielded;
      peek_cost.calls += calls;
      peek_cost.work += work;
      peek_cost.yield += yield_cycles;
      if (work > peek_cost.max)
        peek_cost.max = work;
    }
  } else if (empty)
    peek_cost.polls++;
  DWORD window = now - peek_cost.since;
  if ((int32_t)window < 2000)
    return;
  if (peek_cost.empty >= 200 && peek_cost.records < 300) {
    uint64_t cycles = tsc - peek_cost.tsc;
    extern int wsprintfA(char *, const char *, ...);
    char line[220];
    wsprintfA(line, "[user32] empty-peek pid=%u window_ms=%u peeks=%u empty=%u polls=%u yields=%u calls=%u "
                    "work_us=%u yield_us=%u max_us=%u",
              u32_pid(), window, peek_cost.peeks, peek_cost.empty, peek_cost.polls, peek_cost.yields, peek_cost.calls,
              peek_us(peek_cost.work, cycles, window), peek_us(peek_cost.yield, cycles, window),
              peek_us(peek_cost.max, cycles, window));
    peek_cost.records++;
    u32_debug_line(line);
    /* fx-q3fps30: the same window's thread-input traffic: reads and key
     * updates answered in the process, and requests sent to the desktop. */
    static UINT seen_reads, seen_keys, seen_trips;
    wsprintfA(line, "[user32] thread-input pid=%u window_ms=%u local_reads=%u local_keys=%u round_trips=%u",
              u32_pid(), window, u32_input_local_reads - seen_reads, u32_input_local_keys - seen_keys,
              u32_input_round_trips - seen_trips);
    seen_reads = u32_input_local_reads; seen_keys = u32_input_local_keys; seen_trips = u32_input_round_trips;
    u32_debug_line(line);
  }
  UINT records = peek_cost.records;
  w32_fill(&peek_cost, 0, sizeof(peek_cost));
  peek_cost.records = records;
  peek_cost.since = now ? now : 1;
  peek_cost.tsc = tsc;
}
static BOOL peek_message(MSG *out, HWND h, UINT lo, UINT hi, UINT flags,BOOL own_windows,BOOL pub) {
  U32_GUARD;
  if (!out || lo > hi || (h && h != (HWND)(intptr_t)-1 && !IsWindow(h)))
    return u32_fail(1400);
  struct u32_thread *t = u32_thread();
  if (!t)
    return 0;
  uint64_t begin = peek_tsc();   /* fx-turncost */
  UINT calls = u32_message_calls;
  /* fx-q3msg: Wine 10.0 peek_message goes to the server when the last real
   * get_message is 3000 ms old ("avoid hung queue"); here every call of a
   * PeekMessage at least every 3 s is made, whatever the page shows. */
  DWORD now = u32_ticks();
  t->queue_bypass = (DWORD)(now - t->queue_checked) >= 3000;
  if (t->queue_bypass)
    t->queue_checked = now;
  UINT mask = flags >> 16;
  if (!mask)
    mask = QS_ALLINPUT;
  /* fx-hlplay: the session notifications are polled once, by u32_pump. */
  u32_session_pump();
  if (mask & QS_SENDMESSAGE) {
    while (sent_message(0)) {
    }
    u32_callbacks_dispatch(); /* fx-gap61 w32r4: SendMessageCallback results */
  }
  u32_pump_without_session();
  u32_winevent_dispatch();
  UINT marked = u32_mark();
  DWORD windows[U32_WINDOWS], count = 0;
  BOOL hardware = 0, key_input = 0;
  if (own_windows || (h && h != (HWND)(intptr_t)-1))
    for (UINT i = 0; i < u32_window_end; i++)
      if (u32_windows[i].handle &&
          (own_windows?u32_windows[i].tid==t->id:
          (u32_windows[i].handle == h || IsChild(h, u32_windows[i].handle))))
        windows[count++] = U32_PTR(u32_windows[i].handle);
  struct ciuki_w32_message_args a = {
      .action = W32_MSG_SELECT,
      .bits = mask & ~QS_SENDMESSAGE,
      .token = flags & PM_REMOVE ? 1 : 0,
      .message = {.window = U32_PTR(h), .message = lo, .wparam = hi},
      .buffer = U32_PTR(windows),
      .bytes = count * 4};
  /* fx-q3msg: SELECT returns a queued record of a.bits' classes (WM_QUIT as
   * QS_POSTMESSAGE) and clears a.bits' changed bits; neither: not made. */
  const volatile struct ciuki_w32_queue_thread *q = u32_queue_record();
  if ((!own_windows || count) && (mask & (QS_POSTMESSAGE | QS_INPUT | QS_HOTKEY)) &&
      (!q || ((q->queued | q->changed) & a.bits))) {
    if (!u32_message(&a))
      return 0;
    if (a.result) {
      msg_from(out, &a.message);
      /* MDI review, finding 3: only real input (the kernel's queue class,
       * not QS_POSTMESSAGE) is a hardware message. */
      hardware = !(a.bits & (QS_POSTMESSAGE | QS_HOTKEY)) && (a.bits & QS_INPUT);
      key_input = hardware && (a.bits & QS_KEY);
      goto found;
    }
  }
  BOOL sent = 0;
  if (mask & QS_SENDMESSAGE)
    while (sent_message(0)) {
      sent = 1;
    }
  /* fx-turncost: nothing ran since u32_mark's scan that could change a
   * window or a timer (no sent message, the USER lock never released: no
   * SELECT or MARK call let another thread in), so its answer stands: no
   * window of this thread needs painting, no timer of it is due. The paint
   * and timer selections below would find nothing; they are not run
   * (Wine 10.0 win32u peek_message: no server request when the shared
   * queue bits say nothing is pending). A timer that comes due meanwhile is
   * found by the next call. */
  BOOL settled = !sent && mark_serial == u32_suspends;
  struct u32_window *paint = 0;
  u32_paint_scan(1); /* fx-wormsmatch: the paint selection calls no window procedure */
  for (UINT i = 0; (mask & QS_PAINT) && (!settled || (marked & QS_PAINT)) && i < u32_window_end; i++) {
    struct u32_window *w = &u32_windows[i];
    if (w->handle && w->tid == t->id && w->redraw &&
        u32_needs_paint(w) && !IsIconic(w->handle) &&
        u32_paintable(w) && filter(w->handle, WM_PAINT, h, lo, hi)) {
      /* Parents paint before their children (f5-10C classic painting). */
      for (struct u32_window *p = u32_window(w->parent); p;
           p = u32_window(p->parent))
        if (p->tid == t->id && p->redraw && u32_needs_paint(p) &&
            filter(p->handle, WM_PAINT, h, lo, hi))
          w = p;
      if (!paint || paints_first(w, paint))
        paint = w;
    }
  }
  if (paint && (paint->exstyle & 0x20u /* WS_EX_TRANSPARENT */)) {
    struct u32_window *under = 0;
    for (UINT i = 0; i < u32_window_end; i++) {
      struct u32_window *w = &u32_windows[i];
      if (w->handle && w->parent == paint->parent && w->tid == paint->tid &&
          w->z < paint->z && !(w->exstyle & 0x20u /* WS_EX_TRANSPARENT */) &&
          w->redraw && u32_needs_paint(w) && u32_paintable(w) &&
          !IsIconic(w->handle) && filter(w->handle, WM_PAINT, h, lo, hi) &&
          (!under || w->z > under->z))
        under = w;
    }
    if (under) paint = under;
  }
  u32_paint_scan(0);
  if (paint) {
    *out = (MSG){paint->handle, WM_PAINT, 0, 0, u32_ticks(), u32_pointer};
    if (!paint->update.n && !paint->nc_pending && (flags & 1))
      paint->internal_paint = 0;
    goto found;
  }
  for (UINT i = 0; (mask & QS_TIMER) && (!settled || (marked & QS_TIMER)) && i < U32_TIMERS; i++) {
    struct u32_timer *timer = &u32_timers[i];
    if ((mask & QS_TIMER) && timer->tid == t->id &&
        (int32_t)(u32_ticks() - timer->due) >= 0 &&
        filter(timer->hwnd, timer->system ? 0x118u : WM_TIMER, h, lo, hi)) {
      *out = (MSG){timer->hwnd,
                   timer->system ? 0x118u : WM_TIMER, /* WM_SYSTIMER */
                   timer->id,
                   (LPARAM)timer->proc,
                   u32_ticks(),
                   u32_pointer};
      if (flags & PM_REMOVE)
        timer->due = u32_ticks() + timer->period;
      goto found;
    }
  }
  /* fx-q3msg: once the latch is set the kernel's answer never changes. */
  const volatile struct ciuki_w32_queue_status *page = u32_queue_record() ? u32_queue_page() : 0;
  if (!(flags & 2u /* PM_NOYIELD */) && !(page && (page->flags & CIUKI_W32_QUEUE_IDLE))) {
    struct ciuki_w32_message_args idle = {.action = W32_MSG_INPUT_IDLE, .tid = t->id};
    u32_message(&idle);
  }
  /* fx-claude-w32ui: an empty queue is an idle point: the frames painted
   * since the last paced batch go to the desktop now, whether the thread
   * blocks next or keeps polling (a PeekMessage loop). */
  u32_flush_now();
  u32_geometry_due(); /* fx-xprocwin: still geometry goes to w32srv */
  /* fx-hlaccel: a poll never gives away the caller's remaining quantum.
   * PM_NOYIELD controls WaitForInputIdle publication above, independently
   * of scheduling. GetMessage and MsgWait block at their actual wait.
   * Wine's NtYieldExecution here is not part of our polling policy. */
  uint64_t worked = peek_tsc();
  peek_account(now, pub, 1, 0, worked - begin, 0,
               u32_message_calls - calls);   /* fx-turncost */
  if (!(flags & PM_REMOVE) && !h) { /* fx-wormsplay: an idle check that found the queue empty */
    t->idle_checks++;
    u32_dialog_hidden_check(t);
  }
  return 0;
found:
  peek_account(now, pub, 0, 0, 0, 0, 0);
  if (!(flags & PM_REMOVE) && !h) { /* fx-wormsplay: an idle check that found a message */
    t->idle_checks++;
    t->idle_last[++t->idle_found % 4] = out->message;
    u32_dialog_hidden_check(t);
  }
  t->last = *out;
  t->message_extra = 0; /* fx-gap61 w32r4: GetMessageExtraInfo (no hardware extra info) */
  if ((flags & PM_REMOVE) &&
      (out->message == WM_KEYDOWN || out->message == WM_SYSKEYDOWN ||
       out->message == WM_KEYUP || out->message == WM_SYSKEYUP)) {
    UINT vk = out->wParam & 255;
    BOOL down = out->message == WM_KEYDOWN || out->message == WM_SYSKEYDOWN;
    UINT code=((DWORD)out->lParam>>16)&255;
    if ((DWORD)out->lParam&(1u<<24)) code|=0x100;
    u32_input_current(t);   /* fx-q3load */
    u32_key_state(t->input->keys,vk,code,down,!!((DWORD)out->lParam&(1u<<30)));
    u32_shared_input_set(t,CIUKI_USER_INPUT_KEYS);

  }
  if ((flags & PM_REMOVE) && hardware) {
    u32_mouse_notify(out); /* fx-mdi: WM_PARENTNOTIFY for a button press */
    u32_click_retrieved(out); /* fx-wormsmatch: the click-delay record */
  }
  /* fx-bksp round 2: which key down this is (input.c u32_key_retrieved),
   * for TranslateMessage of the MSG the program now holds (after the
   * WH_GETMESSAGE hooks, which may change it). */
  BOOL key_down = out->message == WM_KEYDOWN || out->message == WM_SYSKEYDOWN;
  UINT key_seq = key_down && key_input ? u32_key_retrieved(t, out, flags & PM_REMOVE) : 0;
  u32_hooks(3, 0, flags & 1, (LPARAM)out);
  if (key_down) {
    t->last_key = *out;
    t->last_key_seq = key_seq;
  }
  u32_mark();
  return 1;
}
BOOL W32API PeekMessageA(MSG *out, HWND h, UINT lo, UINT hi, UINT flags)
{return peek_message(out,h,lo,hi,flags,0,1);}
BOOL u32_peek(MSG *out, HWND h, UINT lo, UINT hi, UINT flags)
{return peek_message(out,h,lo,hi,flags,0,0);}
BOOL u32_modal_peek(MSG *out,UINT flags)
{return peek_message(out,0,0,0,flags,1,0);}
/* The process's launch feedback ends once, not once per retrieved message.
 * Protected by USER; a failed transport can be retried on the next call. */
static BOOL launch_idle_published;
BOOL W32API GetMessageA(MSG *out, HWND h, UINT lo, UINT hi) {
  U32_GUARD;
  if (!out || lo > hi || (h && h != (HWND)(intptr_t)-1 && !IsWindow(h))) {
    u32_fail(1400);
    return -1;
  }
  if (!launch_idle_published) {
    struct ciuki_w32_system_args idle = {.action = W32_S_LAUNCH_IDLE};
    idle.header = (struct ciuki_w32_header){1, sizeof(idle), W32_SYSTEM, 0};
    if (!u32_backend.call(&idle, sizeof(idle)) && !idle.error && idle.result)
      launch_idle_published = 1;
  }
  while (!u32_peek(out, h, lo, hi, 1)) {
    /* fx-gap61 w32r4: a SendMessageCallback answer wakes no queue; poll it. */
    DWORD r = MsgWaitForMultipleObjectsEx(0, 0, u32_callbacks_pending() ? 10 : W32_INFINITE,
                                          QS_ALLINPUT, MWMO_INPUTAVAILABLE);
    if (r == W32_WAIT_FAILED)
      return -1;
  }
  return out->message != WM_QUIT;
}
BOOL W32API TranslateMessage(const MSG *m) {
  U32_GUARD;
  if (!m)
    return 0;
  if (m->message != WM_KEYDOWN && m->message != WM_SYSKEYDOWN)
    return m->message == WM_KEYUP || m->message == WM_SYSKEYUP;
  u32_pump();
  struct u32_thread *t = u32_thread();
  if (!t)
    return 0;
  /* fx-bksp round 2: the key down this MSG is: the one PeekMessage or
   * GetMessage just returned, or the record it matches (input.c). Only that
   * key's characters are posted, so a filtered retrieval that translates a
   * later key first leaves an unread key's characters in place, and two
   * identical key downs of one millisecond stay two keys. */
  UINT seq = t->last_key_seq && t->last_key.hwnd == m->hwnd && t->last_key.message == m->message &&
             t->last_key.wParam == m->wParam && (DWORD)t->last_key.lParam == (DWORD)m->lParam &&
             t->last_key.time == m->time ? t->last_key_seq : u32_key_lookup(t, m);
  struct u32_key_record *key = u32_key_record(t, seq);
  if (key)
    key->translated = 1;
  for (UINT i = 0; i < t->text_count;) {
    MSG text = t->text[i];
    UINT text_seq = t->text_seq[i];
    struct u32_key_record *owner = u32_key_record(t, text_seq);
    /* Legacy/untracked input can match by window, time and scan code. A
     * missing owner is never evidence that some other key was consumed. */
    BOOL mine = seq ? text_seq == seq
                    : !owner && text.hwnd == m->hwnd && text.time == m->time &&
                          !(((DWORD)text.lParam ^ (DWORD)m->lParam) & 0x01ff0000u);
    /* Stale: the text of a key down retrieved before this one and never
     * translated (IsDialogMessage's Tab, a game's keys); a key still queued
     * keeps its text. */
    BOOL stale = !mine && key && key->removed && owner && owner->removed &&
                 !owner->translated && (int)(owner->removed - key->removed) < 0;
    if (mine)
      u32_queue(t->id, m->hwnd, text.message, text.wParam, text.lParam,
                QS_POSTMESSAGE, u32_ticks(), text.pt);
    if (mine || stale) {
      u32_text_remove(t, i);
    } else
      i++;
  }
  return 1;
}
/* fx-wormsmatch: a WM_PAINT that leaves the window's update region in place
 * is followed by another at once (Microsoft Learn, "The WM_PAINT Message":
 * "the application continues to receive WM_PAINT messages as long as the
 * region is not empty"; R. Chen, The Old New Thing 2014-12-03, "What
 * happens if I don't paint when I get a WM_PAINT message?"), so a program
 * that answers WM_PAINT with 0 while it waits for something else spins in
 * its message loop: trial upd12r, Worms Armageddon's game window, 95 % of a
 * CPU in user32 and a black screen, nothing else in the log. One record per
 * window when 256 such WM_PAINT follow one another, at most 8 per process:
 * the window, its class, the milliseconds since the first, what is still
 * due, and whether the window is visible and covered (Wine logged
 * "BeginPaint not called on WM_PAINT" for the same case until 2004). */
static void paint_unvalidated(HWND h) {
  struct u32_window *w = u32_window(h);
  if (!w)
    return;
  if (!u32_needs_paint(w)) {
    w->paint_repeats = 0;
    return;
  }
  if (!w->paint_repeats++)
    w->paint_repeat_since = u32_ticks();
  static UINT reported;
  if (w->paint_repeats != 256 || reported >= 8)
    return;
  reported++;
  extern int wsprintfA(char *, const char *, ...);
  char line[384];
  wsprintfA(line,
            "[user32] paint-unvalidated hwnd=%u class=%.64s count=%u ms=%u update=%u nc=%u internal=%u "
            "visible=%u obscured=%u style=%08x exstyle=%08x",
            U32_PTR(h), w->cls ? w->cls->name : "-", w->paint_repeats,
            (UINT)(u32_ticks() - w->paint_repeat_since), w->update.n, (UINT)!!w->nc_pending,
            (UINT)!!w->internal_paint, (UINT)!!IsWindowVisible(h), (UINT)!!u32_display_obscured(w),
            (UINT)w->style, (UINT)w->exstyle);
  u32_debug_line(line);
}
/* What DispatchMessage does after the window procedure returned, for both
 * DispatchMessageA and DispatchMessageW (fx-sfix-r7, review P2: the W path
 * skipped it, so a Unicode window that validated only part of itself got
 * WM_PAINT again and again, and a declined close left the desktop's
 * "Closing..." state). */
void u32_dispatch_after(const MSG *m) {
  if(m->hwnd==GetFocus() && (m->message==WM_KEYDOWN || m->message==WM_CHAR ||
      m->message==WM_SYSKEYDOWN || m->message==WM_SYSCHAR))u32_caret_input();
  /* fx-bc-w32q round 6: a WM_PAINT handler that did not call BeginPaint
   * leaves the frame and the erase pending: DispatchMessage sends
   * WM_NCPAINT and WM_ERASEBKGND now (Wine 10.0 win32u/message.c
   * dispatch_message: NtUserGetUpdateRgn(hwnd, rgn, TRUE)), so the frame
   * is not left unpainted and WM_PAINT does not repeat for it alone. */
  if (m->message == WM_PAINT && u32_window(m->hwnd)) {
    u32_erase_window(m->hwnd);
    paint_unvalidated(m->hwnd);
  }
  if (m->message == WM_CLOSE ||
      (m->message == WM_SYSCOMMAND && (m->wParam & 0xfff0u) == SC_CLOSE)) {
    /* G3: the desktop's close was handled and the window lives on (the
     * program's "Save changes?" was cancelled, or it ignored SC_CLOSE):
     * decline, so the desktop ends its "Closing..." state. A destroyed
     * window sent CLOSE instead. */
    struct u32_window *w = u32_window(m->hwnd);
    /* fx-gamesquit: a dialog that called EndDialog while handling the close
     * is ending, not declining (trial upd12n: Worms Armageddon's main menu,
     * "declined-by-program" logged after its EndDialog(15)); its CLOSED
     * follows when its owner destroys it. */
    if (w && w->desktop_close && !w->destroying && !u32_dialog_ended(m->hwnd)) {
      static const uint8_t declined[4];
      w->desktop_close = 0;
      u32_wire(w, DESK_CLOSE_ACK, declined, sizeof(declined), -1);
      extern int wsprintfA(char *, const char *, ...);
      char line[160];   /* fx-q3stab: the program handled the close and lives on */
      wsprintfA(line, "[user32] close phase=declined-by-program hwnd=%u message=%u lease=%u",
                U32_PTR(m->hwnd), m->message, (UINT)(w->lease.active != 0));
      u32_debug_line(line);
    }
  }
  u32_flush();
}
LRESULT W32API DispatchMessageA(const MSG *m) {
  U32_GUARD;
  if (!m)
    return 0;
  if ((m->message == WM_TIMER || m->message == 0x118u) && m->lParam) {
    UINT saved = u32_suspend();
    ((TIMERPROC)m->lParam)(m->hwnd, m->message, m->wParam, u32_ticks());
    u32_resume(saved);
    return 0;
  }
  if (!m->hwnd || m->message == WM_QUIT)
    return 0;
  LRESULT r = u32_invoke(m->hwnd, m->message, m->wParam, m->lParam);
  u32_dispatch_after(m);
  return r;
}
/* fx-inst-msi: later headers widen QS_ALLINPUT with input classes Windows 98
 * lacks: QS_RAWINPUT (0x400, Windows XP), QS_TOUCH (0x800) and QS_POINTER
 * (0x1000, Windows 8), so QS_ALLINPUT is 0x4FF in XP-era programs and
 * 0x1CFF in the reused Wine 10.0 DLLs (include/winuser.h; MSI's custom
 * action waits in dialog.c msi_dialog_check_messages, COMBASE's
 * CoWaitForMultipleHandles). Those classes select nothing here and are
 * accepted, not refused; QS_ALLPOSTMESSAGE (0x100) wakes for posted
 * messages as QS_POSTMESSAGE does. */
#define QS_NEWER_INPUT 0x1c00u
#define QS_ALLPOSTMESSAGE_BIT 0x100u
static DWORD u32_queue_mask(DWORD mask) {
  if (mask & QS_ALLPOSTMESSAGE_BIT)
    mask = (mask & ~QS_ALLPOSTMESSAGE_BIT) | QS_POSTMESSAGE;
  return mask & ~QS_NEWER_INPUT;
}
DWORD W32API MsgWaitForMultipleObjectsEx(DWORD n, const HANDLE *handles,
                                         DWORD ms, DWORD mask, DWORD flags) {
  U32_GUARD;
  mask = u32_queue_mask(mask);
  if (n > 63 || (n && !handles) || (mask & ~QS_ALLINPUT) || (flags & ~7u)) {
    u32_fail(87);
    return W32_WAIT_FAILED;
  }
  DWORD values[63];
  for (UINT i = 0; i < n; i++)
    values[i] = U32_PTR(handles[i]);
  DWORD start = u32_ticks();
  BOOL check_only = 0;
  for (;;) {
    u32_pump();
    DWORD mark_time = u32_ticks();
    u32_mark();
    DWORD now = u32_ticks(), elapsed = now - start;
    DWORD slice = ms == W32_INFINITE ? W32_INFINITE : elapsed >= ms ? 0 : ms - elapsed;
    BOOL timer_due = 0;
    for (UINT i = 0; i < U32_TIMERS; i++)
      if ((mask & QS_TIMER) && u32_timers[i].tid == u32_tid()) {
        int32_t left = (int32_t)(u32_timers[i].due - now);
        if (left <= 0 && (int32_t)(u32_timers[i].due - mark_time) > 0) {
          slice = 0;
          timer_due = 1;
        } else if (left > 0 && (DWORD)left < slice)
          slice = left;
      }
    /* Publication can precede the deadline while the clock read above has
     * already reached it. Publish the due timer and never sleep in that gap. */
    if (timer_due)
      u32_mark();
    /* fx-claude-w32ui: never block with a paced frame still unpublished. */
    if (slice && !check_only)
      u32_flush_now();
    /* fx-hlfix: the full-screen GDI presenter's grace composition or frame
     * retry falls due without any message: bound the wait by it, read after
     * the flush (which may have just started a lease's presenter). At least
     * 1 ms, so the next pass flushes and the retry delay paces the loop. */
    if (slice && !check_only) {
      DWORD due = u32_display_gdi_due();
      if (due != 0xffffffffu && (due ? due : 1) < slice)
        slice = due ? due : 1;
      /* fx-xprocwin: still geometry is published here; moving geometry
       * bounds the wait until it is due. */
      due = u32_geometry_due();
      if (due != 0xffffffffu && (due ? due : 1) < slice)
        slice = due ? due : 1;
      /* fx-hlmenu4 round 4 (review F1): a lease's paint hold publishes at
       * its 200 ms deadline even when no message wakes this thread. */
      due = u32_paint_hold_due();
      if (due != 0xffffffffu && (due ? due : 1) < slice)
        slice = due ? due : 1;
      /* fx-hlreturn round 7 (review r6, finding 3): the thread blocks for
       * input with nothing pending (the WaitForInputIdle condition): a window
       * it holds for a display mode no request is waiting for enters the
       * desktop's scene first (display.c u32_display_mode_idle); its PLACE
       * pumps, so the wait is prepared again. */
      if (u32_display_mode_idle(mask))
        continue;
    }
    struct ciuki_w32_wait_args a = {
        .header = K32_HEADER(W32_WAIT, a),
        .handles = U32_PTR(values),
        .count = n,
        .all = !!(flags & MWMO_WAITALL),
        .alertable = !!(flags & MWMO_ALERTABLE),
        .timeout = check_only ? 0 : slice,
        .wake_mask = mask,
        .reserved = (flags & MWMO_INPUTAVAILABLE ? 0 : W32_WAIT_NEW_INPUT) |
                    (check_only ? 0 : u32_desktop.disconnected ? W32_WAIT_SESSION : W32_WAIT_SERVICES)};
    UINT saved = u32_suspend();
    const struct u32_wait_hooks *hooks = a.timeout ? u32_block_begin() : 0;
    int32_t status = u32_backend.call(&a, sizeof(a));
    u32_block_end(hooks);
    u32_resume(saved);
    if (status || a.error) {
      u32_fail(a.error ? a.error : 87);
      return W32_WAIT_FAILED;
    }
    if (a.result == W32_WAIT_SERVICE) {
      /* Drain on the next pump, then query application readiness without
       * services. A repeated internal wake cannot hide input or the timeout. */
      check_only = 1;
      continue;
    }
    if (a.result != W32_WAIT_TIMEOUT)
      return a.result;
    if (ms != W32_INFINITE && (DWORD)(u32_ticks() - start) >= ms)
      return W32_WAIT_TIMEOUT;
    check_only = 0;
  }
}
DWORD W32API MsgWaitForMultipleObjects(DWORD n, const HANDLE *h, BOOL all,
                                       DWORD ms, DWORD mask) {
  U32_GUARD;
  return MsgWaitForMultipleObjectsEx(n, h, ms, mask, all ? MWMO_WAITALL : 0);
}
DWORD W32API GetQueueStatus(UINT mask) {
  U32_GUARD;
  UINT all_post = mask & QS_ALLPOSTMESSAGE, requested = mask & ~QS_NEWER_INPUT;
  mask = u32_queue_mask(mask);
  if (!mask)
    return 0;
  u32_pump();
  u32_mark();
  struct ciuki_w32_message_args a = {.action = W32_MSG_STATUS, .bits = mask};
  if (mask & ~QS_ALLINPUT || !u32_message(&a))
    return 0;
  DWORD now = a.result & mask, added = a.message.wparam & mask;
  if (all_post) {   /* QS_ALLPOSTMESSAGE reports a posted message as such */
    now |= now & QS_POSTMESSAGE ? QS_ALLPOSTMESSAGE : 0;
    added |= added & QS_POSTMESSAGE ? QS_ALLPOSTMESSAGE : 0;
    now &= requested;
    added &= requested;
  }
  return (now << 16) | added;
}
BOOL W32API WaitMessage(void) {
  U32_GUARD;
  /* fx-gap61 w32r4: WaitMessage also delivers SendMessageCallback results. */
  for (;;) {
    if (u32_callbacks_dispatch())
      return 1;
    BOOL pending = u32_callbacks_pending();
    DWORD r = MsgWaitForMultipleObjectsEx(0, 0, pending ? 10 : W32_INFINITE, QS_ALLINPUT, 0);
    if (r != W32_WAIT_TIMEOUT || !pending)
      return r != W32_WAIT_FAILED;
  }
}
LONG W32API GetMessageTime(void) {
  U32_GUARD;
  struct u32_thread *t = u32_thread();
  return t ? (LONG)t->last.time : 0;
}
DWORD W32API GetMessagePos(void) {
  U32_GUARD;
  struct u32_thread *t = u32_thread();
  return t ? (uint16_t)t->last.pt.x | ((uint32_t)(uint16_t)t->last.pt.y << 16)
           : 0;
}
/* f5-20B: application timers and system timers (SetSystemTimer, delivered
 * as WM_SYSTIMER) live in one table with separate identifier spaces. */
uintptr_t u32_set_timer(HWND h, uintptr_t id, UINT ms, TIMERPROC proc,
                        BOOL system) {
  if (h && GetWindowThreadProcessId(h, 0) != u32_tid())
    return u32_fail(5);
  static uintptr_t next = 1;
  struct u32_timer *free_timer = 0;
  for (UINT i = 0; i < U32_TIMERS; i++) {
    struct u32_timer *t = &u32_timers[i];
    if (!t->tid && !free_timer)
      free_timer = t;
    if (t->tid == u32_tid() && t->hwnd == h && id && t->id == id &&
        !t->system == !system) {
      free_timer = t;
      break;
    }
  }
  if (!free_timer)
    return u32_fail(8);
  if (!h && !id)
    id = next++;
  if (!id && !h)
    return u32_fail(8);
  if (ms < 10)
    ms = 10;
  if (ms > 0x7fffffff)
    ms = 0x7fffffff;
  *free_timer = (struct u32_timer){u32_tid(), h,    id, ms, u32_ticks() + ms,
                                   proc,      !!system};
  u32_mark();
  return id;
}
BOOL u32_kill_timer(HWND h, uintptr_t id, BOOL system) {
  for (UINT i = 0; i < U32_TIMERS; i++) {
    struct u32_timer *t = &u32_timers[i];
    if (t->tid == u32_tid() && t->hwnd == h && t->id == id &&
        !t->system == !system) {
      w32_fill(t, 0, sizeof(*t));
      u32_mark();
      return 1;
    }
  }
  return 0;
}
uintptr_t W32API SetTimer(HWND h, uintptr_t id, UINT ms, TIMERPROC proc) {
  U32_GUARD;
  return u32_set_timer(h, id, ms, proc, 0);
}
BOOL W32API KillTimer(HWND h, uintptr_t id) {
  U32_GUARD;
  return u32_kill_timer(h, id, 0);
}
static UINT taskbar_created_message;
UINT W32API RegisterWindowMessageA(const char *name) {
  U32_GUARD;
  if (!name || w32_strlen(name) > 255)
    return u32_fail(87);
  static const char taskbar_name[]="TaskbarCreated";
  UINT at=0;
  while (at<sizeof(taskbar_name) && name[at]==taskbar_name[at]) at++;
  BOOL taskbar=at==sizeof(taskbar_name);
  /* The application already knows this durable global atom. Recovery can
   * notify it while the replacement registry broker is still starting. */
  if (taskbar && taskbar_created_message) return taskbar_created_message;
  struct w32r_reply r;
  UINT message=u32_directory(W32R_ATOM_ADD, 0, 0, 0, 0, name, 0, 0, &r, 0, 0) ? r.key : 0;
  if (taskbar && message) taskbar_created_message=message;
  return message;
}
