/* SPDX-License-Identifier: LGPL-2.1-or-later */
#include "internal.h"
#include "classic.h"
#include "../../../apps/desktop/keymap.h"
#include <w32/controls.h>
static BOOL connected;
static DWORD generation;
static DWORD shell_pid;
static BOOL shell_pending, recovering;
void u32_shell_changed(DWORD pid) {
  if (!pid || pid==shell_pid) return;
  shell_pid=pid; shell_pending=connected;
  if (!shell_pending) for (UINT i=0;i<U32_WINDOWS;i++)
    if (u32_windows[i].handle && !u32_windows[i].parent && u32_windows[i].surface.pixels) { shell_pending=1; break; }
}
/* fx-wormsmouse round 5 (review finding P1): a waiting request is a USER heap
 * block, never the waiting thread's stack. A thread terminated while it waits
 * (TerminateThread, or ExitThread from a procedure the wait pumped) never
 * unlinks its record, and its stack belongs to the kernel once the thread is
 * reaped (fx-exitq3b: no cleanup path reads a thread's stack): the thread
 * cleanup below unlinks and frees its records reading only the heap, and a
 * RESULT read later walks only live records. */
struct request {
  struct request *next;
  DWORD token, window, generation, tid;
  BOOL done;
  int error;
};
static struct request *requests;
void u32_desktop_cleanup(DWORD tid) {
  if (!tid) u32_startup_reset();
  if (!tid) { shell_pid=0; shell_pending=0; }
  struct request **at = &requests;
  while (*at) {
    if (!tid || (*at)->tid == tid) {
      struct request *dead = *at;
      *at = dead->next;
      u32_free(dead);
    } else
      at = &(*at)->next;
  }
  u32_window_at_cleanup(tid); /* round 5: WindowFromPoint's and SetCursorPos's records (input.c) */
  if (!tid && connected) {
    u32_desktop.transport.close(u32_desktop.channel);
    connected = 0;
    w32_fill(&u32_desktop, 0, sizeof(u32_desktop));
    u32_winevent_listeners(-1);
  }
}
static int tx(int fd, const struct ciuki_message *m, uint32_t flags) {
  return (int)u32_backend.gate(CIUKI_SYS_CHANNEL_SEND, fd, U32_PTR(m), flags);
}
static int rx(int fd, struct ciuki_message *m, uint32_t flags) {
  return (int)u32_backend.gate(CIUKI_SYS_CHANNEL_RECV, fd, U32_PTR(m), flags);
}
static int info(int fd, struct ciuki_surface_info *i) {
  i->size = sizeof(*i);
  return (int)u32_backend.gate(CIUKI_SYS_SURFACE_INFO, fd, U32_PTR(i), 0);
}
static int close_fd(int fd) {
  return (int)u32_backend.gate(CIUKI_SYS_CLOSE, fd, 0, 0);
}
/* fx-xprocwin round 2: a query that need not open the connection. */
BOOL u32_connected(void) { return connected && !u32_desktop.disconnected; }
BOOL u32_connect(void) {
  if (connected)
    return !u32_desktop.disconnected;
  struct ciuki_w32_service_args a = {.header = K32_HEADER(W32_SERVICE, a),
                                     .action = W32_SVC_CONNECT,
                                     .service = W32_SERVICE_DESKTOP};
  if (u32_backend.call(&a, sizeof(a)) || a.error || !a.result)
    return u32_fail(a.error ? a.error : 1062);
  struct du3_transport t = {tx, rx, info, close_fd};
  u32_winevent_listeners(-1);   /* fx-t23logs X1: told after HELLO */
  if (du3_connect(&u32_desktop, (int)a.endpoint, &t) < 0)
    return u32_fail(1062);
  connected = 1;
  return 1;
}
/* fx-aboutui round 4: ShellAbout waits for DESK_V3_ABOUT_CLOSED (token of its DESK_LAUNCH request). The desktop sends it
 * after the request's RESULT, which can already be pumped inside u32_wire: a close seen before the caller has registered
 * its wait is kept in a small ring and found by u32_about_register. A registered wait is marked closed and its thread
 * woken (QS_POSTMESSAGE) so that MsgWaitForMultipleObjectsEx returns. */
#define ABOUT_WAITS 8u
static struct about_wait { DWORD token, tid; BOOL closed; } about_waits[ABOUT_WAITS];
static DWORD about_early[ABOUT_WAITS];
static UINT about_early_next;
static void about_closed_event(DWORD token) {
  for (UINT i = 0; i < ABOUT_WAITS; i++)
    if (about_waits[i].token == token) {
      about_waits[i].closed = 1;
      struct ciuki_w32_message_args a = {.action = W32_MSG_MARK,
                                         .tid = about_waits[i].tid,
                                         .bits = QS_POSTMESSAGE,
                                         .message = {.wparam = QS_POSTMESSAGE}};
      u32_message(&a);
      return;
    }
  about_early[about_early_next++ % ABOUT_WAITS] = token;
}
/* Starts waiting for `token`; 1 when its close was already seen (nothing to wait for), 0 registered, -1 no free entry. */
int u32_about_register(DWORD token) {
  for (UINT i = 0; i < ABOUT_WAITS; i++)
    if (about_early[i] == token) {
      about_early[i] = 0;
      return 1;
    }
  for (UINT i = 0; i < ABOUT_WAITS; i++)
    if (!about_waits[i].token) {
      about_waits[i].token = token;
      about_waits[i].tid = u32_tid();
      about_waits[i].closed = 0;
      return 0;
    }
  return -1;
}
BOOL u32_about_closed(DWORD token) {
  for (UINT i = 0; i < ABOUT_WAITS; i++)
    if (about_waits[i].token == token)
      return about_waits[i].closed;
  return 1;
}
void u32_about_release(DWORD token) {
  for (UINT i = 0; i < ABOUT_WAITS; i++)
    if (about_waits[i].token == token)
      w32_fill(&about_waits[i], 0, sizeof(about_waits[i]));
}
BOOL u32_wire(struct u32_window *w, UINT op, const void *data, UINT n, int fd) {
  return u32_wire_token(w, op, data, n, fd, 0);
}
BOOL u32_wire_token(struct u32_window *w, UINT op, const void *data, UINT n, int fd, DWORD *out_token) {
  /* q3exec3: every per-window message names a live wire id and generation.
   * Once DESK_CLOSE is sent the desktop no longer has the window, and the
   * DESK_CLOSED answer clears the id: nothing after the close may name it
   * (a packet with window 0 ended the program's whole connection).
   * fx-os-help: a NULL window is only the authenticated Help broker request;
   * its result is matched by the connection request token, with both IDs zero. */
  if ((!w && op!=DESK_LAUNCH && op!=DESK_ACCESS_SUBSCRIBE && op!=DESK_ACCESS_PUBLISH && op!=DESK_V3_THREAD_INPUT) ||
      (w && ((!w->wire && op!=DESK_INPUT_SETTINGS && op!=DESK_REGIONAL && op!=DESK_HOTKEY &&
              op!=DESK_SETTING_CHANGED /* fx-sshchk round 6 */ && op!=DESK_SYSCOLORS /* round 8 */ &&
              op!=DESK_V3_FOREGROUND && op!=DESK_V3_WINDOW_AT /* fx-xprocwin round 2 */ &&
              op!=DESK_APPEARANCE_SPI /* round 5 */) ||
      (w->wire && !w->generation) || (w->closing && op != DESK_CLOSE))) ||
      !u32_connect())
    return 0;
  /* A lease changes hardware synchronously. The ordinary two-second UI
   * timeout cannot cancel that operation: abandoning it lets CDS/DDraw
   * destroy its carrier while the desktop is still granting it. Wait for
   * this token's definitive reply, pumping and dropping USER between waits.
   * Only an answered transient refusal can be retried. */
  BOOL lease = op == DESK_V3_LEASE;
  BOOL lease_release=lease && data && n>=4 &&
      (!desk_get32(data) || desk_get32(data)==DESK_V3_LEASE_RESTORE);
  /* fx-gap61 w32r4: only an activation (focused != 0) can revoke another
   * owner's full-screen lease (fx-hlmode), so only it waits for the
   * definitive answer. A deactivation (SetActiveWindow(0), sent by
   * DestroyWindow and by SetParent of an active top-level window) grants
   * nothing to this caller and uses the ordinary bounded two-second wait:
   * Windows never lets DestroyWindow block on the activation of another
   * window (riched20 richole stalled here in DestroyWindow). */
  BOOL mode_wait = lease || (op == DESK_V3_ACTIVATE && (!data || n < 4 || desk_get32(data) != 0));
  HWND hwnd = w ? w->handle : 0;
  DWORD wire = w ? w->wire : 0, generation = w ? w->generation : 0;
  UINT retries = 0;
  BOOL nowait = op == DESK_ACCESS_PUBLISH || op == DESK_DAMAGE || op == DESK_V3_SOUND || op == DESK_TEXT_CARET ||
                op == DESK_SCROLL || op == DESK_V3_SIZEMOVE /* fx-w32resize: the step ACK */ ||
                /* fx-xprocwin round 3: the menu-mode notice (u32_menu_mode) does not wait */
                (op == DESK_V3_FOREGROUND && data && n >= 4 && desk_get32(data) == DESK_FG_MENU);
  /* fx-wormsmouse round 5: the record of a request that waits, before it is
   * sent (no request goes out whose RESULT nobody could take). Round 6
   * (review 4, finding 4): one record per attempt; a lease retry frees it
   * before its unlocked sleep, where the thread can be terminated and the
   * cleanup finds only the records still linked. */
  struct request *request = 0;
retry:
  if (nowait) {
    /* fx-instmore: a progress renderer can stay outside GetMessage while
     * unpacking. It has no RESULT waiter, so request no acknowledgement;
     * never pump window procedures merely to drain internal paint replies. */
    if (du3_notify(&u32_desktop, op, w ? w->wire : 0, w ? w->generation : 0, data, n)<0)
      return u32_fail(1062);
    if (out_token) *out_token=0;
    return 1;
  }
  if (!(request = u32_alloc(sizeof(*request))))
    return u32_fail(8);
  DWORD token =
      du3_request(&u32_desktop, op, w ? w->wire : 0, w ? w->generation : 0, data, n, fd);
  if (!token) {
    u32_free(request);
    return u32_fail(1062);
  }
  if (out_token)
    *out_token = token;
  *request = (struct request){requests, token, w ? w->wire : 0, w ? w->generation : 0, u32_tid(), 0, 0};
  requests = request;
  DWORD start = u32_ticks();
  /* win16fix: a thread inside a USER call takes no mouse input while it waits
   * for the desktop (mouse_held below); the events stay queued in order. */
  struct u32_thread *waiter = u32_existing_thread(u32_tid());
  if (waiter)
    waiter->request_wait++;
  while (!request->done && !u32_desktop.disconnected && !u32_exiting &&
         (!mode_wait || (u32_window(hwnd) == w && w->wire == wire &&
                     w->generation == generation && !w->closing)) &&
         (mode_wait || (DWORD)(u32_ticks() - start) < 2000)) {
    u32_pump();
    if (!request->done) {
      UINT saved = u32_suspend();
      u32_backend.pause(1);
      u32_resume(saved);
    }
  }
  if (waiter && waiter->request_wait)
    waiter->request_wait--;
  struct request **at = &requests;
  while (*at && *at != request)
    at = &(*at)->next;
  if (*at)
    *at = request->next;
  BOOL done = request->done;
  int error = request->error;
  if (!done) {
    u32_free(request);
    return u32_fail(u32_desktop.disconnected || u32_exiting ? 1062
                    : mode_wait ? 1400 : 1460);
  }
  if (lease && (error == -110 || error == -11 || error == -4 || error == -16) &&
      u32_window(hwnd) == w && w->wire == wire &&
      w->generation == generation && !w->closing && !u32_exiting &&
      (error != -16 || lease_release || u32_foreground)) {
    /* A release may finish an interrupted restore; a BUSY grant retries
     * only while this application is active (fx-hlvideo: the desktop grants
     * the mode to any window of the active application), never stealing
     * another app's lease.
     * No application callbacks run here. Revalidate after dropping USER. */
    u32_free(request);
    request = 0;
    UINT saved = u32_suspend();
    u32_backend.pause(retries < 4 ? 10u << retries : 100u);
    u32_resume(saved);
    if (u32_window(hwnd) != w || w->wire != wire ||
        w->generation != generation || w->closing || u32_exiting)
      return u32_fail(1400);
    if (retries < 4) retries++;
    goto retry;
  }
  u32_free(request);
  /* Extended FLASH has a successful 0/1 caption-state result. Keep both
   * values distinct from transport failure for FlashWindowEx's caller. */
  if (op==DESK_V3_FLASH && (n==8 || n==12) && (error==0 || error==1)) return error+1;
  if (error)
    return u32_fail(error == -1 || error == -13 ? 5
                    : error == -12                      ? 8
                    : error == -16                      ? 170
                    : error == -2                       ? 1400
                    : error == -5                      ? 31
                    : error == -110                    ? 1460
                    : error == -11 || error == -4 ? 1237
                                                                : 87);
  return 1;
}
/* q3exec3: an owner the desktop no longer has (closing, or no wire id)
 * is not named; the window is created unowned there. */
struct u32_window *u32_wire_owner(struct u32_window *w) {
  struct u32_window *owner = u32_window(w->owner);
  if (owner)
    owner = u32_root(owner);
  return owner && owner->wire && owner->generation && !owner->closing ? owner : 0;
}
/* fx-bc-w32q round 5: WS_EX_TOOLWINDOW gives a window a small caption only
 * when it has one (WS_CAPTION) and keeps it off the taskbar; a pop-up
 * without WS_CAPTION has no frame or caption with or without it
 * (Microsoft Learn, Extended Window Styles: WS_EX_TOOLWINDOW "a floating
 * toolbar ... a title bar that is shorter than a normal title bar"; Wine
 * 10.0 win32u/defwnd.c draws the caption only for WS_CAPTION). comctl32's
 * tooltips are WS_POPUP | WS_BORDER with WS_EX_TOOLWINDOW: framed as tool
 * windows, they were placed one title bar above their position. Such a
 * window is a desktop pop-up; it is owned (its owner's top-level window),
 * so it stays off the taskbar. Round 6 closes the open item of the other
 * captionless pop-ups (WS_BORDER, WS_DLGFRAME): see u32_popup_border. */
BOOL u32_frameless_popup(DWORD style, DWORD ex) {
  return u32_popup_border(style, ex) >= 0;
}
/* Captionless pop-ups keep their constituent border/edge metrics (Wine
 * 10.0 win32u/defwnd.c adjust_window_rect). USER sends the exact frame
 * width and its sizing capability independently; old native encodings
 * retain their 0/1/3/4-pixel frames. -1 means a captioned/non-popup frame. */
int u32_popup_border(DWORD style, DWORD ex) {
  if (!(style & WS_POPUP) || (style & WS_CHILD) || (style & WS_CAPTION) == WS_CAPTION)
    return -1;
  /* Wine adjust_window_rect: outer edge, resize width, constituent border,
   * then the client edge. A bare sizing popup is 3 pixels, not 4. */
  int border = 0;
  if ((ex & (WS_EX_STATICEDGE | WS_EX_DLGMODALFRAME)) == WS_EX_STATICEDGE)
    border = 1;
  else if ((ex & WS_EX_DLGMODALFRAME) || (style & (WS_THICKFRAME | WS_DLGFRAME)))
    border = 2;
  if (style & WS_THICKFRAME) border++;
  if ((style & (WS_BORDER | WS_DLGFRAME)) || (ex & WS_EX_DLGMODALFRAME)) border++;
  if (ex & WS_EX_CLIENTEDGE) border += 2;
  return border;
}
UINT u32_style(struct u32_window *w) {
  int border = u32_popup_border(w->style, w->exstyle);
  return (border >= 0 ? DESK_V3_POPUP |
                            DESK_V3_FRAME_EXACT | ((UINT)border << DESK_V3_FRAME_SHIFT) |
                            ((w->style & WS_THICKFRAME) && (w->style & WS_CAPTION) != WS_DLGFRAME ? DESK_V3_SIZING : 0) |
                            /* fx-bc-w32q round 6: a tool window never shows
                             * on the taskbar, owned or not (Microsoft Learn,
                             * Extended Window Styles, WS_EX_TOOLWINDOW). */
                            (w->exstyle & WS_EX_TOOLWINDOW ? DESK_V3_NOTASK : 0)
          : w->exstyle & WS_EX_TOOLWINDOW ? DESK_V3_TOOL
                                          : DESK_V3_OVERLAPPED |
                                            /* lead 2026-12-10: the caption's sizing border and buttons follow
                                             * WS_THICKFRAME, WS_MINIMIZEBOX and WS_MAXIMIZEBOX (a MessageBox
                                             * or a DS_MODALFRAME dialog has none: Windows 98 neither sizes it
                                             * nor shows minimise/maximise). */
                                            (w->style & WS_THICKFRAME ? 0 : DESK_V3_FIXED) |
                                            (w->style & WS_MINIMIZEBOX ? 0 : DESK_V3_NOMINBOX) |
                                            (w->style & WS_MAXIMIZEBOX ? 0 : DESK_V3_NOMAXBOX)) |
         (w->exstyle & WS_EX_TOPMOST ? DESK_V3_TOPMOST : 0) |
         (u32_dialog_modal(w) && (w->style & DS_SYSMODAL) ? DESK_V3_SYSTEM_MODAL : 0) |
         /* fx-followups1: a tooltip (comctl32's tooltips_class32) fades in and out unless it has TTS_NOFADE
          * (0x20; Microsoft Learn, "Tooltip Control Styles": "Does not use fading effects when displaying
          * or hiding a tooltip"); the desktop applies the Effects setting. */
         (border >= 0 && !(w->style & 0x20) && w->cls && !u32_stricmp(w->cls->name, "tooltips_class32") ? DESK_V3_TIP : 0) |
         (w->exstyle & WS_EX_CONTEXTHELP ? DESK_V3_CONTEXTHELP : 0) |
         /* NOICON is a caption property (protocol.h: caption without WS_SYSMENU): a captionless
          * pop-up carries only its exact frame (fx-redfix2; fx-orbz had set it on every window). */
         (border < 0 && !(w->style & WS_SYSMENU) ? DESK_V3_NOICON : 0) |
         /* a modal dialog's prompt, only with an owner the desktop knows (the protocol requires one) */
         (u32_dialog_modal(w) && u32_wire_owner(w) ? DESK_V3_MODAL : 0);
}
/* q3exec4: CREATE and PLACE name the desktop frame's origin (apps/desktop
 * desk_frame: the frame at x,y, its content at x + DESK_FRAME_BORDER,
 * y + DESK_FRAME_TITLE), while DESK_CONFIGURE answers with the content
 * origin (desk_content). Sending the content origin moved a captioned
 * window by its frame (3, 24) on every placement round trip: the Quake III
 * installer's pages, which reopen where the last one was, crept down the
 * screen until the Finished page's buttons were under the taskbar. */
static POINT u32_frame_origin(struct u32_window *w) {
  POINT p = u32_surface_origin(w);
  int bx, by;
  u32_frame(w->style, w->exstyle, &bx, &by);
  p.x -= bx;
  p.y -= by;
  return p;
}
/* fx-bc-w32q round 4: the desktop answered the CREATE or RESIZE that
 * carried the surface, so it holds its own reference; USER keeps only the
 * mapping (u32_wire waits for that answer, so the message has left). */
static void u32_surface_shared(struct u32_surface *s) {
  if (u32_backend.release_descriptor)
    u32_backend.release_descriptor(s);
}
BOOL u32_create_wire(struct u32_window *w) {
  if (!u32_connect())
    return 0;
  /* fx-bc-w32q round 3: one desktop window id per top-level window, 1 to
   * DESK_CLIENT_SLOTS (the desktop's system-wide table, protocol.h). */
  uint8_t used[DESK_CLIENT_SLOTS + 1];
  w32_fill(used, 0, sizeof(used));
  for (UINT i = 0; i < U32_WINDOWS; i++)
    if (u32_windows[i].handle && u32_windows[i].wire && u32_windows[i].wire <= DESK_CLIENT_SLOTS)
      used[u32_windows[i].wire] = 1;
  for (UINT i = 1; i <= DESK_CLIENT_SLOTS; i++)
    if (!used[i]) {
      w->wire = i;
      break;
    }
  if (!w->wire)
    return u32_fail(8);
  w->generation = ++generation;
  if (!generation)
    return u32_fail(8);
  /* The surface holds the client area and the personality-owned bands. */
  UINT width, height;
  u32_surface_size(w, &width, &height);
  BOOL retained=w->surface.pixels!=0;
  if (retained) { width=w->surface.width; height=w->surface.height; }
  if (retained && w->surface.fd<0) {
    int fd=(int)u32_backend.gate(CIUKI_SYS_SURFACE_REOPEN,U32_PTR(w->surface.pixels),0,0);
    if (fd<0) { w->wire=0; return u32_fail(8); }
    w->surface.fd=fd;
  }
  if (!retained && !u32_backend.surface(width, height, &w->surface)) {
    w->wire = 0;
    return 0;
  }
  if (!retained) w->drawn = (RECT){0, 0, 0, 0}; /* fx-hltrain: nothing drawn on it yet */
  uint8_t data[108];
  w32_fill(data, 0, sizeof(data));
  desk_put32(data, u32_style(w));
  struct u32_window *owner = u32_wire_owner(w);
  if (owner) {
    desk_put32(data + 4, owner->wire);
    desk_put32(data + 8, owner->generation);
  }
  POINT p = u32_frame_origin(w);
  desk_put32(data + 12, p.x);
  desk_put32(data + 16, p.y);
  desk_put32(data + 20, width);
  desk_put32(data + 24, height);
  desk_put32(data + 28, 1);
  UINT n = u32_utf8((char *)data + 36, 64, w->title);
  desk_put32(data + 32, n);
  desk_put32(data + 36 + n, DESK_V3_CREATE_STATE_VERSION);
  desk_put32(data + 40 + n, !(w->style & WS_VISIBLE) ? 2 :
             IsIconic(w->handle) ? 1 : IsZoomed(w->handle) ? 3 : 0);
  if (!u32_wire(w, DESK_CREATE_WINDOW, data, 44 + n, w->surface.fd)) {
    if (!retained) u32_backend.drop_surface(&w->surface);
    w->wire = 0;
    return 0;
  }
  u32_surface_shared(&w->surface);
  uint8_t identity[8];desk_put32(identity,U32_PTR(w->handle));desk_put32(identity+4,w->tid);
  if(!u32_wire(w,DESK_V3_WIN32_HWND,identity,8,-1))return 0;
  struct u32_thread *locale_thread=u32_existing_thread(w->tid);
  if(locale_thread && locale_thread->keyboard_layout)u32_layout_publish(locale_thread,0);
  if (w->exstyle&0x10u) {
    desk_put32(identity,1);
    if (!u32_wire(w,DESK_ACCEPT_FILES,identity,4,-1)) return 0;
  }
  (void)u32_window_icon(w); /* fx-exeicons: caption, taskbar and Alt+Tab icon */
  return 1;
}
/* fx-w32resize: the colour a new surface area shows until the program's
 * WM_ERASEBKGND/WM_PAINT reaches it: the class brush when it names a system
 * colour (COLOR_x + 1), the window colour for another brush, the button face
 * without one (the desktop pads a lagging surface with it too). XRGB. */
static DWORD class_paper(const struct u32_window *w) {
  uintptr_t brush = w->cls ? (uintptr_t)w->cls->c.hbrBackground : 0;
  DWORD c = GetSysColor(brush ? 5 /* COLOR_WINDOW */ : 15 /* COLOR_BTNFACE */);
  if (brush && brush <= 31)
    c = GetSysColor((int)brush - 1);
  return (c & 0xff) << 16 | (c & 0xff00) | (c >> 16 & 0xff);
}
/* The old surface's pixels at the top left of the new one (the bits Windows
 * keeps on a resize, WM_NCCALCSIZE), PAPER elsewhere: the desktop shows the
 * new surface as soon as it has it, before the program has painted. A fresh
 * kernel surface is zero, black. */
static void surface_carry(const struct u32_surface *from, struct u32_surface *to, DWORD paper) {
  if (!to->pixels || (to->format != U32_SURFACE_XRGB8888 &&
      to->format != U32_SURFACE_RGB565 && to->format != U32_SURFACE_XRGB1555))
    return;
  UINT bytes=to->format==U32_SURFACE_XRGB8888 ? 4u : 2u;
  if (bytes==2)
    paper=to->format==U32_SURFACE_RGB565 ?
        (paper>>8&0xf800u)|(paper>>5&0x7e0u)|(paper>>3&31u) :
        (paper>>9&0x7c00u)|(paper>>6&0x3e0u)|(paper>>3&31u);
  BOOL same = from->pixels && from->format == to->format;
  DWORD keep_w = same ? (from->width < to->width ? from->width : to->width) : 0,
        keep_h = same ? (from->height < to->height ? from->height : to->height) : 0;
  /* fx-hlperf3: the paper is written pixel by pixel into at most two rows
   * (the first carried row's strip and the first full row) and copied from
   * there. One call per pixel (T23 boot 197: w32_put16 under surface_carry
   * in Half-Life's level transitions) was a full-screen surface's worth,
   * for each of the two or three surfaces a resize carries. */
  const uint8_t *paper_row = 0;
  DWORD paper_from = to->width; /* paper_row holds paper from this column on */
  for (DWORD y = 0; y < to->height; y++) {
    uint8_t *row = (uint8_t *)to->pixels + (size_t)y * to->pitch;
    DWORD x = 0;
    if (y < keep_h) {
      w32_copy(row, (const uint8_t *)from->pixels + (size_t)y * from->pitch, keep_w * bytes);
      x = keep_w;
    }
    if (x >= to->width)
      continue;
    if (paper_row && paper_from <= x) {
      w32_copy(row + x * bytes, paper_row + x * bytes, (to->width - x) * bytes);
      continue;
    }
    for (DWORD p = x; p < to->width; p++)
      if (bytes==4) w32_put32(row+p*bytes,paper);
      else w32_put16(row+p*bytes,(uint16_t)paper);
    paper_row = row;
    paper_from = x;
  }
}
BOOL u32_resize(struct u32_window *w) {
  if (!w || w->destroying || w->creating || !w->serial ||
      (w->dcs && !u32_dcs_movable(w))) /* fx-wormsauto: held DCs move along */
    return 1;
  UINT width, height;
  u32_surface_size(w, &width, &height);
  if (w->surface.width == width && w->surface.height == height)
    return 1;
  struct u32_surface replacement = {.fd = -1};
  struct u32_surface painting = {.fd = -1};
  if (!u32_backend.surface(width, height, &replacement))
    return 0;
  if (!u32_display_primary_release(w) || !u32_display_target(w)) {
    u32_backend.drop_surface(&replacement);
    return 0;
  }
  if (w->paint_surface.pixels) {
    if (!u32_backend.surface(width,height,&painting)) {
      u32_backend.drop_surface(&replacement);return 0;
    }
    if (u32_backend.release_descriptor) u32_backend.release_descriptor(&painting);
  }
  /* The desktop receives the completed picture, never a held live paint. */
  surface_carry(&w->surface, &replacement, class_paper(w)); /* fx-w32resize */
  uint8_t data[12];
  desk_put32(data, width);
  desk_put32(data + 4, height);
  desk_put32(data + 8, w->serial);
  if (!u32_wire(w, DESK_V3_RESIZE, data, 12, replacement.fd)) {
    u32_backend.drop_surface(&painting);
    u32_backend.drop_surface(&replacement);
    return 0;
  }
  u32_surface_shared(&replacement);
  /* fx-hlplay round 2: the DCs leave the screen copy before the surface
   * they return to is replaced (the wire above may have dropped USER). */
  if (!u32_display_primary_release(w) || !u32_display_target(w)) {
    u32_backend.drop_surface(&painting);
    u32_backend.drop_surface(&replacement);
    return 0;
  }
  if (w->paint_surface.pixels && !painting.pixels) {
    if (!u32_backend.surface(width,height,&painting)) {
      u32_backend.drop_surface(&replacement);return 0;
    }
    if (u32_backend.release_descriptor) u32_backend.release_descriptor(&painting);
  }
  /* The wait can admit more drawing. Carry the latest private image too,
   * while keeping the shared image at its own completed publication. */
  surface_carry(&w->surface,&replacement,class_paper(w));
  if (painting.pixels) {
    painting.format=w->paint_surface.format;
    surface_carry(&w->paint_surface,&painting,class_paper(w));
  }
  struct u32_surface old_surface=w->surface,old_paint=w->paint_surface;
  u32_flush_hold++;
  w->surface = replacement;
  w->paint_surface=painting;
  w->drawn = (RECT){0, 0, (LONG)replacement.width, (LONG)replacement.height}; /* fx-hltrain: the carried bits and the paper */
  /* The wire wait can harvest private changes from an open paint. Their
   * pixels were carried above; retain their publication obligation too.
   * A pending scroll belongs to the old surface, so carry it as damage. */
  if (w->scroll_pending) u32_region_add(&w->damage,w->scroll_dest);
  UINT kept=0;
  for (UINT i=0;i<w->damage.n;i++) {
    RECT cut;
    if (IntersectRect(&cut,&w->damage.r[i],&w->drawn)) w->damage.r[kept++]=cut;
  }
  w->damage.n=kept;
  w->scroll_pending = 0;
  if (w->dcs)
    u32_dcs_retarget(w);
  u32_backend.drop_surface(&old_paint);
  u32_backend.drop_surface(&old_surface);
  /* fx-hlmenu3: the window's place on a leased screen changed with its
   * surface (another size, and everything of it drawn). The presenter learns
   * it from placement_check (display.c): the old and the new rectangle are
   * exposed, so the new surface (the carried bits, the paper, and what the
   * damage dropped above had drawn) is composed, and hiding the window later
   * uncovers all of it. A surface that catches up with a SetWindowPos only
   * when a DC is released (paint.c, the erase of a page shown right after
   * MoveWindow) ran no placement_check: the page's background never reached
   * the lease and its closing left it there (host model fx-hlmenu3). */
  u32_display_cache();
  /* fx-w32resize: set_pos invalidates what a plain resize exposed itself. */
  if (!w->resize_keep)
    u32_invalidate_frame(w->handle); /* fx-bc-w32q round 6: the menu bar is in the surface too */
  u32_flush_hold--;
  return 1;
}
/* WM_GETMINMAXINFO: the window procedure may change the smallest and
 * largest track size (outer sizes); the desktop holds the window to them as
 * client-area sizes (DESK_V3_LIMITS) and maximises within the largest. A
 * size the window left at its default (fx-winpos: the window now gets the
 * Windows defaults, u32_minmax) is not sent, as a zero was before. The
 * answer the same SetWindowPos already got is reused. Sent only when they
 * changed. fx-bc-w32q round 5: so is the window's last answer (the one
 * CreateWindow asked for, or a sizing SetWindowPos's): Windows sends
 * WM_GETMINMAXINFO only when it sizes the window (creation, a sizing
 * SetWindowPos through DefWindowProc, maximize, interactive sizing), never
 * when a window is only shown or moved (Wine 10.0 win32u/window.c
 * create_window, handle_window_pos_changing returns at once for
 * SWP_NOSIZE; the Windows-recorded create_parent_window_seq of Wine's
 * comctl32 monthcal test has one WM_GETMINMAXINFO, before WM_NCCREATE).
 * Move/show placements keep the last answer; only the next sizing request
 * asks again, so new tracking limits still reach the desktop (G4). */
static BOOL u32_limits(struct u32_window *w) {
  if (w->parent || !w->wire || !w->proc)
    return 1;
  MINMAXINFO mmi, defaults;
  if (w->mmi_round) {
    mmi = w->mmi;
    defaults = w->mmi_default;
  } else if (w->mmi_known) {
    mmi = w->mmi_last;
    defaults = w->mmi_last_default;
  } else {
    /* No sizing query yet (a plain popup): move/show must not send one. */
    return 1;
  }
  int bx, by;
  u32_frame(w->style, w->exstyle, &bx, &by);
  uint32_t limits[4] = {0, 0, 0, 0};
  const POINT *track[2] = {&mmi.ptMinTrackSize, &mmi.ptMaxTrackSize},
              *base[2] = {&defaults.ptMinTrackSize, &defaults.ptMaxTrackSize};
  for (UINT k = 0; k < 2; k++) {
    if (track[k]->x > 0 && track[k]->x != base[k]->x) {
      int c = track[k]->x - 2 * bx;
      limits[k * 2] = (uint32_t)(c < 1 ? 1 : c > 2048 ? 2048 : c);
    }
    if (track[k]->y > 0 && track[k]->y != base[k]->y) {
      int c = track[k]->y - by - bx;
      limits[k * 2 + 1] = (uint32_t)(c < 1 ? 1 : c > 2048 ? 2048 : c);
    }
  }
  if (limits[2] && limits[0] > limits[2])
    limits[0] = limits[2];
  if (limits[3] && limits[1] > limits[3])
    limits[1] = limits[3];
  BOOL same = 1;
  for (UINT k = 0; k < 4; k++)
    same &= limits[k] == w->limits[k];
  if (same)
    return 1;
  uint8_t b[16];
  for (UINT k = 0; k < 4; k++)
    desk_put32(b + k * 4, limits[k]);
  if (!u32_wire(w, DESK_V3_LIMITS, b, sizeof(b), -1))
    return 0;
  w32_copy(w->limits, limits, sizeof(limits));
  return 1;
}
/* fx-w32resize: the track sizes of the WM_GETMINMAXINFO a move/size loop
 * just asked (u32_sizemove_event), told to the desktop that tracks the frame. */
BOOL u32_limits_update(struct u32_window *w) { return u32_limits(w); }
BOOL u32_place(struct u32_window *w) {
  if (!w->wire)
    return 1;
  /* fx-b4inst: the placement below is read from the window (its rectangle, WS_VISIBLE, the minimised and
   * maximised states) after u32_limits, which may wait for the desktop's answer to DESK_V3_LIMITS and pump.
   * A DESK_CONFIGURE taken by that pump describes the window as the desktop had it before this placement
   * (the one held behind the window's creation, state hidden, is the first event the pump finds) and must
   * not replace what the program has just set: ShowWindow of a window that answers WM_GETMINMAXINFO with
   * its own track sizes sent "hidden" and the window never appeared (acc-installer-blizzard-diablo, run
   * a8bf328f: `[win32] window ... event=show` with no `[desktop] window ... state=shown`; the program
   * then waited in WaitMessage for input that could not come). Windows applies a ShowWindow or
   * SetWindowPos as the caller asked it; no earlier state of the window comes back in between
   * (Microsoft Learn, ShowWindow: "Sets the specified window's show state"). */
  HWND h = w->handle;
  w->place_unsent++;
  BOOL limits = u32_limits(w);
  if (u32_window(h) != w)
    return 0;
  w->place_unsent--;
  if (!limits)
    return 0;
  UINT width, height;
  u32_surface_size(w, &width, &height);
  POINT p = u32_frame_origin(w);
  uint8_t b[32];
  desk_put32(b, p.x);
  desk_put32(b + 4, p.y);
  desk_put32(b + 8, width);
  desk_put32(b + 12, height);
  desk_put32(b + 16, 1);
  UINT state = !(w->style & WS_VISIBLE) ? 2
               : IsIconic(w->handle)    ? 1
               : IsZoomed(w->handle)    ? 3
                                        : 0;
  /* fx-hlreturn round 6: shown for its display mode (internal.h place_mode).
   * Round 7 (review r6, finding 3): on every shown PLACE while the hold lasts,
   * maximised (state 3) included; hidden or minimised, the hold ends (the
   * desktop ends it at that PLACE too), so a later show of the program's own
   * carries no bit. */
  if (state == 1 || state == 2)
    w->place_mode = 0;
  else if (w->place_mode)
    state |= DESK_V3_PLACE_MODE;
  desk_put32(b + 20, state);
  desk_put32(b + 24, u32_style(w));
  return u32_wire(w, DESK_V3_PLACE, b, 28, -1);
}
BOOL u32_order_wire(struct u32_window *w, HWND after, HWND owner, UINT flags) {
  if (!w->wire) return 1;
  /* q3exec3: a window the desktop no longer has is never named: ordering
   * after it is dropped, and it is no owner there. */
  struct u32_window *named = U32_ORDER_SENTINEL(after) ? 0 : u32_window(after);
  if ((flags & DESK_V3_ORDER_Z) && named && (!named->wire || named->closing))
    flags &= ~DESK_V3_ORDER_Z;
  if (!flags) return 1;
  uint8_t b[20] = {0};
  desk_put32(b, flags);
  if (flags & DESK_V3_ORDER_Z) {
    struct u32_window *a = named;
    DWORD target = after == HWND_BOTTOM ? DESK_V3_ORDER_BOTTOM
                   : after == HWND_TOPMOST ? DESK_V3_ORDER_TOPMOST
                   : after == HWND_NOTOPMOST ? DESK_V3_ORDER_NOTOPMOST
                   : a ? a->wire : DESK_V3_ORDER_TOP;
    desk_put32(b + 4, target);
    desk_put32(b + 8, a ? a->generation : 0);
  }
  if (flags & DESK_V3_ORDER_OWNER) {
    struct u32_window *o = u32_window(owner);
    if (o && (!o->wire || !o->generation || o->closing))
      o = 0;
    desk_put32(b + 12, o ? o->wire : 0);
    desk_put32(b + 16, o ? o->generation : 0);
  }
  return u32_wire(w, DESK_V3_WINDOW_ORDER, b, sizeof(b), -1);
}
static struct u32_window *event_window(const struct desk_packet *p)
{
  if(p->opcode==DESK_V3_THREAD_EVENT)return u32_root(u32_window((HWND)(uintptr_t)p->values[0]));
  for (UINT i = 0; i < U32_WINDOWS; i++)
    if (u32_windows[i].handle && u32_windows[i].wire == p->window_id &&
        u32_windows[i].generation == p->generation)
      return &u32_windows[i];
  return 0;
}
/* win16fix: mouse input reaches a thread only where it retrieves messages,
 * never inside a USER call it is still making. Turning a mouse packet into a
 * message hit-tests the window under the pointer with WM_NCHITTEST (input.c
 * point_transparent), a synchronous call of the window procedure; done from
 * the wait of a desktop request (SetCursor, SetWindowPos, ...) it entered the
 * procedure again from inside its own DefWindowProc, one nested level per
 * queued mouse event. On the trial machine (upd12f worms-2214.log) a burst of
 * pointer motion over the 16-bit InstallShield stub's LgoBitmapCls window
 * nested 20 such levels and ended the Win16 group. Windows hit-tests when the
 * receiving thread retrieves the hardware message (Wine 10.0 dlls/win32u/
 * message.c peek_message -> process_hardware_message -> process_mouse_message
 * -> window_from_point, which sends WM_NCHITTEST), and a thread blocked in a
 * call receives only sent messages. While u32_thread.request_wait is set the
 * thread's mouse packets wait in its pending queue, in arrival order, for
 * the next pump after the call; every other event is unchanged. */
static BOOL mouse_held(const struct desk_packet *p, const struct u32_thread *t) {
  return t && t->request_wait && (p->opcode == DESK_MOTION || p->opcode == DESK_BUTTON);
}
static void event_dispatch_desktop(const struct desk_packet *p, BOOL deferred);
/* fx-xprocwin: what a desktop event places (a drag, a zoom, the desktop's
 * stacking) reaches w32srv at the idle point only (runtime.c). */
static void event_dispatch(const struct desk_packet *p, BOOL deferred) {
  u32_geometry_lazy++;
  event_dispatch_desktop(p, deferred);
  u32_geometry_lazy--;
}
static void event_dispatch_desktop(const struct desk_packet *p, BOOL deferred) {
  /* fx-hlperf: in channel order, before any deferral to the window's thread:
   * the desktop changed or confirmed a pointer state (input.c pointer_wire). */
  if (!deferred && p->opcode == DESK_V3_POINTER_STATE) u32_pointer_state_seen(p->window_id, p->flags);
  if (p->opcode==DESK_ACCESS_EVENT) { u32_winevent_receive(p->access_event); return; }
  if (p->opcode==DESK_ACCESS_LISTENERS) { u32_winevent_listeners((int)p->flags); return; }   /* fx-t23logs X1 */
  if (p->opcode==DESK_V3_SHELL_READY) return; /* restore completes before TaskbarCreated */
  if(p->opcode==DESK_V3_CONTRAST) { u32_contrast_load(p->flags,p->index,1); return; }
  if(p->opcode==DESK_REGIONAL_CHANGED) { u32_regional_changed(); return; }
  if(p->opcode==DESK_SETTING_CHANGED) { u32_setting_changed(p->index,p->values[0]); return; } /* fx-sshchk round 5/7 */
  if(p->opcode==DESK_SYSCOLORS) { u32_syscolors_load(p); return; } /* fx-sshchk round 8: the session's colours */
  if(p->opcode==DESK_HOTKEY_PRESSED) { u32_hotkey_pressed(p); return; } /* fx-gap61 w32r4 */
  if(p->opcode==DESK_V3_ABOUT_CLOSED) { about_closed_event(p->request); return; }
  if(p->opcode==DESK_V3_FOREGROUND) { u32_foreground_state(p); return; }   /* fx-xprocwin round 2 */
  if(p->opcode==DESK_V3_WINDOW_AT) { u32_window_at_answer(p); return; }   /* fx-xprocwin round 2 */
  if(p->opcode==DESK_V3_THREAD_INPUT) { u32_shared_input_answer(&p->thread_input,p->request); return; }
  if(p->opcode==DESK_INPUT_STATE) {
    BOOL changed=0;
    if(p->index<=DESK_INPUT_VALUES)for(UINT k=1;k<=p->count;k++)
      if((!p->index || p->index>=DESK_INPUT_STICKY || k==p->index) && u32_input_value(k)!=p->input_settings[k-1])changed=1;
    UINT values[DESK_INPUT_VALUES];
    for(UINT k=0;k<DESK_INPUT_VALUES;k++)values[k]=k<p->count ? p->input_settings[k] : u32_input_value(k+1);
    /* A per-window locale is not a new global default. Applying it as the
     * global snapshot erased every other GUI thread's HKL on focus changes. */
    if(p->flags&DESK_INPUT_THREAD_LAYOUT)values[0]=values[DESK_INPUT_DEFAULT_LAYOUT-1];
    u32_input_snapshot(values);
    if(p->flags&DESK_INPUT_THREAD_LAYOUT) {
      struct u32_window *locale_window=event_window(p);
      struct u32_thread *t=locale_window ? u32_existing_thread(locale_window->tid) : 0;
      UINT layout=p->input_settings[0];
      if(t && layout<CIUKI_LAYOUT_COUNT && (values[DESK_INPUT_INSTALLED-1]&(1u<<layout)) &&
         u32_thread_layout(t)!=layout) {
        t->keyboard_layout=layout+1;t->dead_accent=t->dead_layout=0;
        for(UINT i=0;i<U32_WINDOWS;i++)if(u32_windows[i].handle && !u32_windows[i].parent && u32_windows[i].tid==t->id)
          SendNotifyMessageA(u32_windows[i].handle,0x51,0,ciuki_keymap_info(layout)->hkl);
      }
    }
    if(p->appearance_serial) u32_appearance_snapshot(p);
    if(changed && (p->flags&2)) {
      static const UINT actions[DESK_INPUT_VALUES+1]={0,0,23,11,0,33,93,105,87,113,32,91,
          0,0,0,57,65,65,65,63,63,63,59,51,51,51,51,51,53,55,55,55,55,61,61,4,4,4};
      for(UINT i=0;i<U32_WINDOWS;i++)if(u32_windows[i].handle && !u32_windows[i].parent)
        u32_notify_system(u32_windows[i].handle,0x1a,p->index<sizeof(actions)/sizeof(actions[0]) ? actions[p->index] : 0,0);
    }
    return;
  }
  if (p->opcode==DESK_V3_CLIPBOARD_EVENT) { u32_clip_event(p); return; }
  if (p->opcode == DESK_V3_RESULT) {
    /* fx-wormsmouse round 5 (review finding 2): a SetCursorPos takes effect
     * here, in the channel's order (input.c u32_warp_result). */
    if (p->index == DESK_V3_WARP)
      u32_warp_result(p);
    for (struct request *r = requests; r; r = r->next)
      if (r->token == p->request && r->window == p->window_id &&
          r->generation == p->generation) {
        r->done = 1;
        r->error = p->result;
        break;
      }
    return;
  }
  struct u32_window *w = event_window(p);
  if (!w) {
    u32_event_release(p);
    return;
  }
  /* q3exec3: DestroyWindow flushes the window's queue; while it runs, only
   * the desktop's DESK_CLOSED answer still concerns the window (a PING
   * taken here was answered after DESK_CLOSED had cleared the wire id).
   * A PING is still taken until DESK_CLOSE is sent: the destruction may
   * fail (a dependent on another thread cannot be reached) and the window
   * then lives on, and the desktop pings again only after an answer. */
  if (w->destroying && p->opcode != DESK_CLOSED &&
      (p->opcode != DESK_PING || w->closing)) {
    u32_event_release(p);
    return;
  }
  /* Owner-thread pings need no completed window procedure. Other events
   * retain FIFO order behind creation and previously deferred input. */
  struct u32_thread *t = u32_thread_for(w->tid);
  if (w->tid != u32_tid() || (p->opcode != DESK_PING &&
      (w->creating || (!deferred && t && t->events) || mouse_held(p, t)))) {
    /* win16fix: held pointer motion is coalesced with a held motion of the
     * same window at the queue's tail, as Windows keeps one WM_MOUSEMOVE: a
     * long wait cannot fill the 256-event queue with motion. */
    if (t && w->tid == u32_tid() && mouse_held(p, t) && p->opcode == DESK_MOTION &&
        p->event.type == CIUKI_INPUT_MOTION && t->events_tail &&
        t->events_tail->packet.opcode == DESK_MOTION &&
        t->events_tail->packet.event.type == CIUKI_INPUT_MOTION &&
        t->events_tail->packet.window_id == p->window_id &&
        t->events_tail->packet.generation == p->generation) {
      t->events_tail->packet = *p;
      return;
    }
    /* fx-w32resize: a placement waiting behind another for the same window
     * in the same state replaces it (the desktop coalesces the same way in
     * its transmit ring): a busy thread applies the newest size once. */
    if (t && p->opcode == DESK_CONFIGURE && t->events_tail && t->events_tail->packet.opcode == DESK_CONFIGURE &&
        t->events_tail->packet.window_id == p->window_id && t->events_tail->packet.generation == p->generation &&
        t->events_tail->packet.flags == p->flags && t->events_tail->packet.style == p->style) {
      t->events_tail->packet = *p;
      return;
    }
    /* fx-gamekeys: a thread that is not pumping (creating a window, a long
     * frame) folds a key's autorepeat into the held autorepeat of the same
     * window and key at the tail, raising its count (Microsoft "About
     * Keyboard Input", Repeat Count); the folded repeat's TEXT is in that
     * count. A key press, release or RESYNC is never refused for a full
     * queue: the reserve above the 256 events is theirs alone. */
    if (t && (p->opcode == DESK_KEY || p->opcode == DESK_V3_THREAD_EVENT)) {
      UINT folded = t->key_folded;
      t->key_folded = 0;
      if (folded && p->event.type == CIUKI_INPUT_TEXT) {
        u32_event_release(p);
        return;
      }
      /* The newest held event, or the one before it when the newest is the
       * TEXT of that autorepeat. The list is bounded (256 + 64). */
      struct u32_pending_event *repeat = 0, *before = 0;
      if (p->event.type == CIUKI_INPUT_KEY && p->event.value == 2 && t->events_tail) {
        for (struct u32_pending_event *e = t->events; e && e != t->events_tail; e = e->next) before = e;
        struct u32_pending_event *tail = t->events_tail;
        repeat = tail->packet.opcode == p->opcode && tail->packet.event.type == CIUKI_INPUT_TEXT ? before : tail;
        if (repeat && repeat != tail && repeat->next != tail) repeat = 0;
      }
      if (repeat && repeat->packet.opcode == p->opcode && repeat->packet.event.type == CIUKI_INPUT_KEY &&
          repeat->packet.event.value == 2 && repeat->packet.event.code == p->event.code &&
          repeat->packet.window_id == p->window_id && repeat->packet.generation == p->generation && repeat->packet.values[0] == p->values[0] &&
          (repeat == t->events_tail || t->events_tail->packet.window_id == p->window_id)) {
        int64_t n = (int64_t)(repeat->packet.event.value2 > 0 ? repeat->packet.event.value2 : 0) + 1 +
                    (p->event.value2 > 0 ? p->event.value2 : 0);
        repeat->packet.event.value2 = (int32_t)(n > 0xfffe ? 0xfffe : n);
        t->key_folded = 1;
        return;
      }
    }
    BOOL edge = p->opcode == DESK_BUTTON ||
                ((p->opcode == DESK_KEY || p->opcode == DESK_V3_THREAD_EVENT) && (p->event.type == CIUKI_INPUT_RESYNC ||
                 (p->event.type == CIUKI_INPUT_KEY && p->event.value != 2)));
    /* fx-q3stab: the shell's control events (close request, closed, focus,
     * activation, configure, lease) are never refused for a full queue of
     * input: only pointer motion and key autorepeat may be (trial d44cde08,
     * End Task's close to Quake III left no trace). A refusal is recorded. */
    BOOL control = p->opcode != DESK_MOTION && p->opcode != DESK_V3_RELATIVE_EVENT && p->opcode != DESK_KEY && p->opcode != DESK_V3_THREAD_EVENT &&
                   p->opcode != DESK_BUTTON;
    if (!t || t->event_count >= (edge || control ? 256u + 64u : 256u)) {
      static DWORD dropped;
      if (!dropped++ || control) {
        extern int wsprintfA(char *, const char *, ...);
        char line[160];
        wsprintfA(line, "[user32] shell event refused opcode=%u window=%u queued=%u refused=%u",
                  (UINT)p->opcode, (UINT)p->window_id, t ? t->event_count : 0u, dropped);
        u32_debug_line(line);
      }
      u32_event_release(p);
      u32_fail(1816);
      return;
    }
    struct u32_pending_event *e = u32_alloc(sizeof(*e));
    if (!e) {
      u32_event_release(p);
      return;
    }
    e->packet = *p;
    if (t->events_tail)
      t->events_tail->next = e;
    else
      t->events = e;
    t->events_tail = e;
    t->event_count++;
    struct ciuki_w32_message_args a = {.action = W32_MSG_MARK,
                                       .tid = t->id,
                                       .bits = QS_POSTMESSAGE,
                                       .message = {.wparam = QS_POSTMESSAGE}};
    u32_message(&a);
    return;
  }
  HWND h = w->handle;
  switch (p->opcode) {
  case DESK_V3_SYSTEM_MENU: {
    POINT at={p->x,p->y};
    u32_menu_system(h,&at);
    break;
  }
  case DESK_V3_TRAY_EVENT:
    u32_pointer=(POINT){p->x,p->y};
    u32_queue(w->tid,h,p->serial,p->index,p->flags,QS_POSTMESSAGE,u32_ticks(),u32_pointer);
    break;
  case DESK_DROP_FILES:
    u32_drop_files(w,p->x,p->y,p->attachment_fd);
    break;
  case DESK_PING:
    w->ping = p->serial;
    break;
  case DESK_CLOSE_REQUEST: {
    /* T23 c42f556e: the desktop's title button, Alt+F4 and the task
     * button's Close are Windows' close button: WM_SYSCOMMAND SC_CLOSE,
     * which DefWindowProc turns into WM_CLOSE. A program that grays Close in
     * its system menu, has CS_NOCLOSE or ignores SC_CLOSE (the Quake III
     * installer's background window does both) is not closed, as on Windows
     * 98; the old direct WM_CLOSE destroyed that window and the installer
     * went on copying files with no window. A grayed or CS_NOCLOSE close
     * declines at once; End Task stays the way to end such a program. */
    UINT state = w->system_menu ? GetMenuState(w->system_menu, SC_CLOSE, MF_BYCOMMAND) : (UINT)-1;
    BOOL refuse = (w->cls && (w->cls->c.style & 0x200u)) || (state != (UINT)-1 && (state & (MF_GRAYED | MF_DISABLED)));
    {
      /* fx-q3stab: which program got the close and whether a full-screen
       * lease was held (trial d44cde08: End Task to Quake III, no end). */
      extern int wsprintfA(char *, const char *, ...);
      char line[160];
      wsprintfA(line, "[user32] close phase=%s hwnd=%u lease=%u", refuse ? "declined-noclose" : "request",
                U32_PTR(h), (UINT)(w->lease.active != 0));
      u32_debug_line(line);
    }
    if (refuse) {
      static const uint8_t declined[4];
      u32_wire(w, DESK_CLOSE_ACK, declined, sizeof(declined), -1);
      break;
    }
    w->desktop_close = 1;
    u32_queue(w->tid, h, WM_SYSCOMMAND, SC_CLOSE, 0, QS_POSTMESSAGE, u32_ticks(),
              u32_pointer);
    break;
  }
  case DESK_V3_HELP:
    /* G15: the "?" caption button: DefWindowProc turns SC_CONTEXTHELP into What's This? */
    u32_queue(w->tid, h, WM_SYSCOMMAND, 0xf180u /* SC_CONTEXTHELP */, 0, QS_POSTMESSAGE, u32_ticks(),
              u32_pointer);
    break;
  case DESK_V3_THREAD_EVENT: {
    struct u32_thread *input=u32_existing_thread(p->index);
    if(input && input->id==u32_tid() && input->input_registered &&
       input->input->focus==(HWND)(uintptr_t)p->values[0])u32_input(w,&p->event);
    break;
  }
  case DESK_V3_ACTIVATE:
    /* Owner thread only (foreign events were queued above): a deactivation
     * clears the cached lease before any WndProc observes WM_ACTIVATEAPP. */
    u32_display_event(w, p);
    u32_activate_thread(w, p->focused, p->flags, p->index);
    break;
  case DESK_V3_LEASE_EVENT:
    u32_display_event(w, p);
    break;
  case DESK_GPU_WINDOW_EVENT:
    /* fx-glwindow: granted (or the new framebuffer generation after a mode
     * change), or withdrawn; opengl32 reads it through w32_user_gl_window. */
    w->gl_granted = p->flags == 1;
    w->gl_handle = p->flags == 1 ? p->index : 0;
    w->gl_generation = p->flags == 1 ? p->values[0] : 0;
    break;
  case DESK_V3_POINTER_STATE:
    if (!u32_pointer_changing)
      u32_pointer_state_lost(w, p->flags);   /* fx-deskfocus: clip, relative, exclusive */
    if (!u32_pointer_changing && !(p->flags & DESK_V3_CAPTURE) && u32_capture &&
        u32_root(u32_window(u32_capture)) == w) {
      HWND old = u32_capture;
      u32_capture = 0;
      SendMessageA(old, WM_CAPTURECHANGED, 0, 0);
    }
    break;
  case DESK_CONFIGURE:
    u32_configure(w, p); /* fx-winpos: windows.c */
    break;
  case DESK_V3_SIZEMOVE:
    u32_sizemove_event(w, p); /* fx-w32resize: windows.c */
    break;
  case DESK_V3_RELATIVE_EVENT:
    u32_input_notify(w->handle, &p->event, 1);
    break;
  case DESK_MOTION:
  case DESK_BUTTON:
    /* fx-wormsmouse round 3: a move the desktop sent before a SetCursorPos
     * is delivered as sent, but GetCursorPos stays the position the call
     * set (Wine 10.0 win32u/input.c get_cursor_pos reads the desktop's
     * current cursor, not the last message's). Round 4 (review finding 4):
     * the cursor is not saved and restored around the dispatch, which runs
     * application callbacks (WM_NCHITTEST, WH_MOUSE); the event's own
     * position goes with it (input.c u32_input_at): a move's point, a
     * button's or wheel's the point stamped at the warp. */
    if (p->flags & U32_INPUT_BEFORE_WARP) {
      POINT at = {p->x, p->y};
      u32_input_at(w, &p->event, &at);
      break;
    }
    u32_input(w, &p->event);
    break;
  case DESK_KEY:
    u32_input(w, &p->event);
    break;
  case DESK_CLOSED:
    w->wire = 0;
    w->ping = 0;
    w->lease_wanted = 0;
    w->gl_granted = 0; w->gl_handle = w->gl_generation = 0;
    u32_display_event(w, p);
    break;
  default:
    break;
  }
}
void u32_event(const struct desk_packet *p) { event_dispatch(p, 0); }
void u32_event_release(const struct desk_packet *p)
{
  if (p->opcode==DESK_DROP_FILES && p->attachment_fd>=0)
    u32_backend.gate(CIUKI_SYS_CLOSE,(DWORD)p->attachment_fd,0,0);
}
/* Leave an unready head in place. Popping and appending it again rotated
 * creation-time typeahead on every nested pump and let newer events pass
 * it. Request RESULT packets bypass this queue so creation can finish. */
/* fx-hlnew: input held by a pending USER call (win16fix mouse_held) holds
 * back only input. Windows retrieves a thread's messages in the order sent
 * messages, posted messages, then input (Microsoft Learn, "About Messages and
 * Message Queues", GetMessage/PeekMessage processing order); activation and a
 * display-mode change complete inside the call that asked for them
 * (SetForegroundWindow, ChangeDisplaySettings). Here the desktop's ACTIVATE
 * and LEASE_EVENT packets are that state change, and the RESULT that ends the
 * request bypasses the queue. Queued FIFO behind pointer motion the thread
 * may not hit-test inside the call, they were still pending when the RESULT
 * arrived: Half-Life's CDS carrier got its grant with an empty lease tuple
 * and GetForegroundWindow still named the launcher (upd12o trial,
 * phase=cds-lease result=-1 foreground=31745 after the owner had moved the
 * mouse during the 5 s hw.dll load). With a held pointer event at the head,
 * the oldest queued non-input event behind it is dispatched; every input
 * event (pointer and key) keeps its place and order behind the held one, and
 * an event of a window still being created still stops the scan. Returns
 * whether an event was dispatched (the queue may have changed). */
static BOOL input_packet(const struct desk_packet *p) {
  return p->opcode == DESK_MOTION || p->opcode == DESK_BUTTON || (p->opcode == DESK_KEY || p->opcode == DESK_V3_THREAD_EVENT) ||
         p->opcode == DESK_V3_RELATIVE_EVENT;
}
static BOOL control_past_held(struct u32_thread *t) {
  struct u32_pending_event **at = &t->events, *previous = 0;
  for (UINT scanned = 0; *at && scanned < 256u + 64u; scanned++) {
    struct u32_pending_event *e = *at;
    struct u32_window *w = event_window(&e->packet);
    if (w && w->creating) return 0;
    if (input_packet(&e->packet)) { previous = e; at = &e->next; continue; }
    *at = e->next;
    if (t->events_tail == e) t->events_tail = previous;
    t->event_count--;
    struct desk_packet packet = e->packet;
    u32_free(e);
    event_dispatch(&packet, 1);
    return 1;
  }
  return 0;
}
static void deferred_drain(struct u32_thread *t) {
  /* A creating window can hold application events at the head. Heartbeats
   * are transport bookkeeping, so service them on their owner even behind
   * that event; keep every application event in its existing FIFO order. */
  struct u32_pending_event **at=t ? &t->events : 0, *previous=0;
  while (at && *at) {
    struct u32_pending_event *e=*at;
    if (e->packet.opcode!=DESK_PING) {previous=e;at=&e->next;continue;}
    *at=e->next;
    if(t->events_tail==e)t->events_tail=previous;
    t->event_count--;
    struct desk_packet packet=e->packet;
    u32_free(e);
    u32_event(&packet);
  }
  while (t && t->events) {
    struct u32_pending_event *e = t->events;
    struct u32_window *w = event_window(&e->packet);
    if (w && w->creating) break;
    if (mouse_held(&e->packet, t)) {   /* win16fix: after the request */
      if (control_past_held(t)) continue;   /* fx-hlnew */
      break;
    }
    t->events = e->next;
    if (!t->events)
      t->events_tail = 0;
    t->event_count--;
    struct desk_packet packet = e->packet;
    u32_free(e);
    event_dispatch(&packet, 1);
  }
}
/* fx-wormsmouse: SetCursorPos on the desktop's path, as Wine 10.0's
 * set_cursor_pos: a WM_MOUSEMOVE at the new position, merged into the newest
 * queued one (server/queue.c merge_mousemove). The desktop applied the warp
 * in its own order, but the motion it sent before the warp can still wait in
 * this thread's pending events (held while the request waited, win16fix
 * mouse_held); delivered after the call, each carried the old origin (a
 * recentring game counted the motion before the recentre twice). Round 3
 * (review finding 2): the receiver is resolved first, as Wine's
 * queue_hardware_message finds the receiving thread's input queue before
 * merge_message: the capture's window, else this process's window on top
 * at the point (round 5: named by the desktop). When another process's window, or
 * none of this process, is there, nothing here is touched: the move the
 * desktop sent before the warp stays as sent (the desktop gives the warp's
 * point to whoever is there). In the receiving thread the newest pending
 * input event, when it is a position, takes the new position; otherwise a
 * position event at it is queued behind the pending events, so it keeps
 * their order. The kernel's merge of a WM_MOUSEMOVE still queued
 * (proc/win32/message.c merge_mousemove) does the rest.
 * Round 4: resolving the receiver can wait for the desktop with USER
 * released, so the events pending at the call are marked first and the
 * merge or insertion looks only at them: input read during that wait was
 * sent after the warp and stays behind the warp's move (Wine queues the
 * set_cursor_pos message at once, later input after it). The marked buttons
 * and wheel turns get the position the pointer had when the desktop sent
 * them (review finding 4, message coordinates apart from the cursor): per
 * thread, FROM and then each pending move's point in order, as Wine stamps
 * a hardware message with the cursor when it is queued.
 * Round 5 (review findings 2 and 1-partial): the call is made where the
 * desktop's RESULT of the DESK_V3_WARP is read (input.c u32_warp_result),
 * with ROOT, the receiver the desktop named for that point (round 6: in
 * the turn that applied the warp, answered with the WARP's token before its
 * RESULT, protocol.h DESK_V3_WINDOW_AT). No wait separates
 * the RESULT from the merge: the packets read before it are exactly the
 * ones the desktop sent before the warp, later ones are read after the
 * warp's move is queued, and two SetCursorPos calls take effect in the
 * order the desktop applied them, whichever thread reads their RESULTs
 * (Wine 10.0 server/queue.c set_cursor_pos runs inside the set_cursor
 * request: cursor, receiver and queued message change at once). */
static void warp_mark(POINT from) {
  for (UINT i = 0; i < U32_THREADS; i++) {
    struct u32_thread *pending = u32_thread_slot(i);
    POINT at = from;
    for (struct u32_pending_event *e = pending ? pending->events : 0; e; e = e->next) {
      struct desk_packet *q = &e->packet;
      if (!input_packet(q))
        continue;
      if (q->opcode == DESK_MOTION && q->event.type == CIUKI_INPUT_MOTION) {
        struct u32_window *w = event_window(q);
        if (w) {
          POINT origin = u32_surface_origin(w);
          at = (POINT){q->event.value + origin.x, q->event.value2 + origin.y};
        }
      } else if (q->opcode == DESK_MOTION || q->opcode == DESK_BUTTON) {
        if (q->flags & U32_INPUT_BEFORE_WARP)
          at = (POINT){q->x, q->y}; /* stamped at an earlier warp */
        else
          q->x = at.x, q->y = at.y;
      }
      q->flags |= U32_INPUT_BEFORE_WARP;
    }
  }
}
void u32_pointer_warp_event(POINT from, POINT screen, struct u32_window *root) {
  warp_mark(from);
  struct u32_thread *t = root ? u32_existing_thread(root->tid) : 0;
  if (!t || !root->wire || !root->generation || root->destroying)
    return;
  /* Round 3 (review finding 3): the warp's time, merged or appended, as
   * Wine's set_cursor_pos stamps its message (alloc_hardware_message with
   * get_tick_count()) and merge_mousemove copies it (prev->time =
   * msg->time): MSG.time and GetMessageTime describe the warp. */
  uint64_t now = (uint64_t)u32_ticks() * 1000000u;
  struct u32_pending_event *last = 0;
  for (struct u32_pending_event *e = t->events; e; e = e->next)
    if (input_packet(&e->packet) && (e->packet.flags & U32_INPUT_BEFORE_WARP))
      last = e;
  if (last && last->packet.opcode == DESK_MOTION && last->packet.event.type == CIUKI_INPUT_MOTION) {
    struct u32_window *w = event_window(&last->packet);
    if (w) {
      POINT origin = u32_surface_origin(w);
      last->packet.event.value = screen.x - origin.x;
      last->packet.event.value2 = screen.y - origin.y;
      last->packet.event.monotonic_ns = now;
      last->packet.flags &= ~U32_INPUT_BEFORE_WARP; /* it is the warp's move now */
      return;
    }
  }
  if (t->event_count >= 256u)
    return;
  struct u32_pending_event *e = u32_alloc(sizeof(*e));
  if (!e)
    return;
  w32_fill(e, 0, sizeof(*e));
  POINT origin = u32_surface_origin(root);
  e->packet.opcode = DESK_MOTION;
  e->packet.window_id = root->wire;
  e->packet.generation = root->generation;
  e->packet.event.type = CIUKI_INPUT_MOTION;
  e->packet.event.value = screen.x - origin.x;
  e->packet.event.value2 = screen.y - origin.y;
  e->packet.event.monotonic_ns = now;
  /* Right after the last marked input event, else before the first input
   * event (all of it newer than the warp), else at the end. */
  struct u32_pending_event **link = &t->events;
  if (last)
    link = &last->next;
  else
    while (*link && !input_packet(&(*link)->packet))
      link = &(*link)->next;
  e->next = *link;
  *link = e;
  if (!e->next)
    t->events_tail = e;
  t->event_count++;
  struct ciuki_w32_message_args a = {.action = W32_MSG_MARK, .tid = t->id, .bits = QS_POSTMESSAGE,
                                     .message = {.wparam = QS_POSTMESSAGE}};
  u32_message(&a);
}
static void restore_shell(void) {
  if (!shell_pending || recovering) return;
  shell_pending=0; /* one attempt per publication; a failed connection never starts polling */
  recovering=1;
  struct ciuki_w32_service_args a={.header=K32_HEADER(W32_SERVICE,a),
      .action=W32_SVC_RECONNECT,.service=W32_SERVICE_DESKTOP};
  if (u32_backend.call(&a,sizeof(a)) || a.error || !a.result) {
    u32_notice("warning","desktop-reconnect-failed"); recovering=0; return;
  }
  /* Complete old waiters before any new request can reuse their tokens. */
  for (struct request *r=requests;r;r=r->next) { r->done=1; r->error=-EPIPE; }
  if (connected) u32_desktop.transport.close(u32_desktop.channel);
  struct du3_transport transport={tx,rx,info,close_fd};
  connected=0;
  u32_winevent_listeners(-1);   /* fx-t23logs X1: the new desktop tells it after HELLO */
  if (du3_connect(&u32_desktop,(int)a.endpoint,&transport)<0) {
    close_fd((int)a.endpoint); recovering=0; return;
  }
  connected=1;
  shell_pending=0;
  u32_capture=0;
  for (UINT i=0;i<U32_WINDOWS;i++) {
    struct u32_window *w=&u32_windows[i];
    if (!w->handle) continue;
    struct u32_thread *t=u32_existing_thread(w->tid);
    if (t) {
      while (t->events) {
        struct u32_pending_event *e=t->events; t->events=e->next;
        u32_event_release(&e->packet); u32_free(e);
      }
      t->events_tail=0; t->event_count=0;
    }
    w->wire=w->generation=w->serial=w->ping=0;
    w32_fill(w->limits,0,sizeof(w->limits));
    w32_fill(&w->lease,0,sizeof(w->lease));
  }
  BOOL complete=1;
  for (UINT i=0;i<U32_WINDOWS;i++) {
    struct u32_window *w=&u32_windows[i];
    if (w->handle && !w->parent && !w->destroying && !w->closing &&
        !u32_create_wire(w)) complete=0;
  }
  if (complete) {
    UINT message=RegisterWindowMessageA("TaskbarCreated");
    for (UINT i=0;i<U32_WINDOWS;i++) {
      struct u32_window *w=&u32_windows[i];
      if (w->handle && !w->parent && !w->destroying && !w->closing) {
        (void)u32_order_wire(w,0,w->owner,DESK_V3_ORDER_OWNER);
        if (message) PostMessageA(w->handle,message,0,0);
      }
    }
  } else u32_notice("warning","desktop-window-restore-failed");
  u32_winevent_reconnect();
  recovering=0;
}
/* fx-dinputdirect: while this program holds the full-screen display lease
 * with the pointer captured, the kernel routes the mouse to it directly
 * (proc/lease_input.c), as Windows 98's mouse VxD feeds DirectInput and
 * USER's raw input queue without the shell. The records already have the
 * desktop's form (raw delta for DirectInput, client position, button,
 * wheel), so they enter the same dispatch as the desktop's
 * RELATIVE_EVENT/MOTION/BUTTON packets, for the window that holds the
 * pointer (exclusive DirectInput window, capture, foreground). */
/* fx-phantomclick: the program never reads a transition out of order or
 * loses one the kernel already handed over.
 * - Order: the desktop forwards a transition that was queued before it armed
 *   the route on its channel, and the kernel routes every later one here.
 *   The ring is read first and the channel is drained after that, so a
 *   channel message older than any record read is always delivered before
 *   it (the desktop writes the channel before it arms; a record exists only
 *   after the arm). A channel still not empty after its turn's budget holds
 *   the records back for the next pump.
 * - Loss: records already read from the kernel (its read state includes
 *   them, nothing hands them back) wait in lease_stash while the target
 *   window has no wire yet (creation, desktop reconnection) and go out in
 *   order once it has; they are dropped only when no target window exists
 *   any more. */
/* fx-scperf round 3: the kernel also routes the mouse of a full-screen
 * window that covers the leased screen without a capture (COVER route,
 * proc/lease_input.c): Windows 98's USER queues mouse messages to the window
 * under the cursor, and that window is under it everywhere on the leased
 * screen. Each record names the desktop's target window (its generation
 * field: the window's wire id, as a DESK_MOTION packet names it). Without a
 * capture USER reads through CIUKI_INPUT_LEASE_COVER_FD, which the kernel
 * answers only while the route is a COVER route, and delivers each record
 * using the named window as the coordinate origin; input.c hit-tests the
 * process's top-level windows and children. A GDI process route can therefore
 * keep COVER while its pages and video windows change. With a capture or exclusive DirectInput the
 * fx-dinputdirect path is unchanged. lease_stash_cover: the stash was read
 * without a capture, so a released capture does not clear it. */
#ifdef CIUKI_INPUT_LEASE_FD
static struct ciuki_input_event lease_stash[16];
static int lease_stash_n, lease_stash_k, lease_stash_cover;
#endif
#ifdef CIUKI_INPUT_LEASE_COVER_FD
static struct u32_window *lease_wire_window(DWORD wire) {
  if (wire)
    U32_EACH_WINDOW(i) /* fx-hlfps */
      if (u32_windows[i].handle && !u32_windows[i].parent && !u32_windows[i].destroying &&
          u32_windows[i].wire == wire)
        return &u32_windows[i];
  return 0;
}
#endif
/* fx-q3msg: the kernel publishes whether a read of this endpoint could
 * return anything (a message or the hang-up). */
static BOOL channel_quiet(void) {
  const volatile struct ciuki_w32_queue_status *s = u32_queue_record() ? u32_queue_page() : 0;
  return s && u32_desktop.channel >= 0 && s->desktop == (DWORD)u32_desktop.channel + 1 &&
         !(s->flags & CIUKI_W32_QUEUE_DESKTOP);
}
static int u32_drain_channel(struct u32_thread *t) {
  struct desk_packet p;
  if (channel_quiet())
    return 1;
  for (UINT i = 0; i < 256; i++) {
    int r = du3_next(&u32_desktop, &p);
    if (r != 1)
      return 1;
    u32_event(&p);
    /* A window procedure run by that event releases the USER lock; another
     * thread may have deferred a key down to this thread meanwhile. It is
     * older than the next packet: take it first (Codex review P2). */
    deferred_drain(t);
  }
  return 0;
}
static void lease_input_drain(int channel_empty) {
#ifndef CIUKI_INPUT_LEASE_FD
  (void)channel_empty;
#else
  struct u32_thread *t = u32_thread();
  if (!u32_input_exclusive && !u32_capture && !lease_stash_cover)
    lease_stash_n = lease_stash_k = 0;   /* the pointer was released: the program's device state is cleared */
  if (lease_stash_n && !channel_empty)
    return;   /* older channel messages first */
  for (UINT round = 0; round < 64; round++) {
    if (!lease_stash_n) {
      BOOL taken = u32_input_exclusive || u32_capture;
      /* fx-q3msg: no routed record waits. */
      const volatile struct ciuki_w32_queue_status *s = u32_queue_record() ? u32_queue_page() : 0;
#ifdef CIUKI_INPUT_LEASE_COVER_FD
      /* fx-scperf: without a capture only a COVER route's records. */
      if (!taken && !(s && (s->flags & CIUKI_W32_QUEUE_LEASE_COVER)))
        return;
#else
      if (!taken)
        return;
#endif
      /* fx-turncost: the page's answer first (no routed record waits: most
       * calls of a game's message loop), then the window scan. */
      if (s && !(s->flags & CIUKI_W32_QUEUE_LEASE))
        return;
      BOOL leased = 0;
      U32_EACH_WINDOW(i) /* fx-hlfps */
        if (u32_windows[i].handle && u32_windows[i].lease.active) {
          leased = 1;
          break;
        }
      if (!leased)
        return;
#ifdef CIUKI_INPUT_LEASE_COVER_FD
      int fd = taken ? CIUKI_INPUT_LEASE_FD : CIUKI_INPUT_LEASE_COVER_FD;
#else
      int fd = CIUKI_INPUT_LEASE_FD;
#endif
      int n = (int)u32_backend.gate(CIUKI_SYS_INPUT_READ, (DWORD)fd, U32_PTR(lease_stash), 16);
      if (n <= 0 || n > 16)
        return;
      lease_stash_n = n; lease_stash_k = 0; lease_stash_cover = !taken;
      if (!u32_drain_channel(t))
        return;   /* the channel is not empty yet: the records wait for the next pump */
    }
    HWND target = u32_input_exclusive ? u32_input_exclusive : u32_capture ? u32_capture : u32_foreground;
    struct u32_window *w = u32_root(u32_window(target));
#ifdef CIUKI_INPUT_LEASE_COVER_FD
    /* fx-scperf: without a capture, the window the record names. */
    if (!u32_input_exclusive && !u32_capture && lease_stash_k < lease_stash_n) {
      struct u32_window *named = lease_wire_window(lease_stash[lease_stash_k].generation);
      if (named) w = named;
    }
#endif
    if (!w) {
      lease_stash_n = lease_stash_k = 0;   /* nothing left to deliver to */
      return;
    }
    while (lease_stash_k < lease_stash_n) {
      if (!w->wire || !w->generation)
        return;   /* the window is being (re)created: keep the rest in order */
      struct ciuki_input_event e = lease_stash[lease_stash_k++];   /* consumed before the dispatch: another thread must not repeat it */
      e.generation = 0;   /* fx-scperf: the window stamp is the kernel's; the desktop's packets carry none */
      struct desk_packet p;
      w32_fill(&p, 0, sizeof(p));
      p.window_id = w->wire;
      p.generation = w->generation;
      p.event = e;
      if (e.type == CIUKI_INPUT_MOTION) {
        p.opcode = e.code == 1 ? DESK_V3_RELATIVE_EVENT : DESK_MOTION;
        p.event.code = 0;
      } else
        p.opcode = e.type == CIUKI_INPUT_BUTTON ? DESK_BUTTON : DESK_MOTION;
      u32_event(&p);
      w = u32_root(u32_window(target));   /* the procedure may have destroyed it */
#ifdef CIUKI_INPUT_LEASE_COVER_FD
      /* fx-scperf: the next record's window (it may name another one). */
      if (!u32_input_exclusive && !u32_capture && lease_stash_k < lease_stash_n) {
        struct u32_window *named = lease_wire_window(lease_stash[lease_stash_k].generation);
        if (named) w = named;
      }
#endif
      if (!w) {
        lease_stash_n = lease_stash_k = 0;
        return;
      }
    }
    int full = lease_stash_n == 16;
    lease_stash_n = lease_stash_k = 0;
    if (!full)
      return;
  }
#endif
}
static void pump(BOOL session) {
  if (session)
    u32_session_pump();
  restore_shell();
  u32_palette_deliver();
  if (!connected)
    return;
  u32_settings();   /* resident desktop snapshot before retrieving packets */
  /* Events another thread of the program drained for this thread's windows
   * (u32_event defers them) are older than anything still in the channel:
   * they go first, or a key down deferred by the second thread of Quake III
   * came after the key up and the character its owner drained itself (the
   * WM_CHAR then stayed pending with the previous key's time: every other
   * keystroke lost in the console, QEMU 2026-10-26). */
  struct u32_thread *t = u32_thread();
  deferred_drain(t);
  lease_input_drain(u32_drain_channel(t));
  /* fx-hostred2c round 2: a deactivation held for the activation that
   * follows it in the same read waits no longer (input.c). */
  u32_activate_drained(t);
  /* q3exec2: every window of the program is gone with the connection and
   * no new one can be shown; record it once on the serial log. */
  static BOOL lost;
  if (u32_desktop.disconnected && !lost) {
    lost = 1;
    u32_notice("warning","desktop-connection-lost");
  }
  struct ciuki_w32_message_args wake = {.action = W32_MSG_MARK,
                                        .bits =
                                            t && t->events ? QS_POSTMESSAGE : 0,
                                        .message = {.wparam = QS_POSTMESSAGE}};
  /* fx-q3msg: a MARK that changes no bit is not made. */
  const volatile struct ciuki_w32_queue_thread *q = u32_queue_record();
  if (!q || (q->synthetic & QS_POSTMESSAGE) != wake.bits)
    u32_message(&wake);
  u32_caret_sync();
  u32_flush();
  DWORD me = u32_tid();   /* fx-turncost: once, not a backend call per window slot */
  U32_EACH_WINDOW(i) { /* fx-hlfps: the windows in use only */
    struct u32_window *w = &u32_windows[i];
    if (w->handle && w->tid == me && w->ping) {
      /* q3exec3: the answer names a live window, as u32_wire requires:
       * until its DESK_CLOSE (a destruction may still fail), never after. */
      if (!w->wire || !w->generation || w->closing)
        w->ping = 0;
      else if (!du3_ui_progress(&u32_desktop, w->wire, w->generation, w->ping))
        w->ping = 0;
    }
  }
}
void u32_pump(void) { pump(1); }
/* fx-hlplay: PeekMessage polls the session notifications itself, once. */
void u32_pump_without_session(void) { pump(0); }
