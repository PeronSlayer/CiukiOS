/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* fx-xprocwin: another process's windows.
 *
 * On Windows every HWND is a system-wide handle. Windows 98 keeps the window
 * structures in USER's heap, in the shared arena every process maps
 * (Windows 98 Resource Kit, chapter 28, "Core System Components": "The
 * Windows 98 core components and shared DLLs reside in the shared address
 * space between 2 GB and 3 GB. This makes them available to all
 * applications"; "Much of the window management code in the User
 * components ... remains 16-bit"), so GetWindowRect, GetWindowLong,
 * GetDlgItem, EnumChildWindows and the rest answer for any window. Wine 10.0
 * keeps the tree and the attributes in its server (server/window.c) and each
 * process's win32u asks it for a window it does not own (win32u/window.c
 * get_win_ptr returns WND_OTHER_PROCESS; get_window_long_size,
 * get_window_rects and list_window_children then make a server request),
 * while an operation on such a window is sent to the window's thread
 * (NtUserSetWindowPos: WM_WINE_SETWINDOWPOS, NtUserShowWindow:
 * WM_WINE_SHOWWINDOW, NtUserEnableWindow: WM_WINE_ENABLEWINDOW,
 * set_window_long: WM_WINE_SETWINDOWLONG).
 *
 * CiukiOS USER keeps each process's windows in its own table; w32srv's
 * window directory is the window server: every USER publishes its windows'
 * records there (runtime.c record_of: style, extended style, identifier,
 * instance, rectangles, stacking, owner, title) and reads another process's
 * from it. Operations travel to the owning thread as Wine's do, through the
 * kernel's sent messages, so the kernel's access rules apply to them
 * (src/kernel/proc/win32/message.c: a thread of another credential is
 * refused with ERROR_ACCESS_DENIED). The directory itself serves one logon
 * session: w32srv admits only processes of its own credential
 * (apps/w32srv/main.c peer_admitted), so the logon and credential UI, which
 * are native SYSTEM programs and never Win32 windows, are never listed, and
 * no window of another session is. The text of a password edit control is
 * never published (runtime.c published_title). UIPI does not exist on
 * Windows 98. */
#include "internal.h"

HWND u32_hwnd_of(uint32_t v) { return (HWND)(intptr_t)(int32_t)v; }
/* The directory's UTF-8 text as USER's ANSI (code page 1252) text. */
UINT u32_utf8_ansi(char *out, UINT cap, const char *in) {
  UINT at = 0;
  const uint8_t *p = (const void *)in;
  while (*p && at + 1 < cap) {
    unsigned c = *p++;
    if (c >= 0xe0 && p[0] && p[1]) {
      c &= 15;
      c = (c << 6) | (*p++ & 63);
      c = (c << 6) | (*p++ & 63);
    } else if (c >= 0xc0 && p[0]) {
      c &= 31;
      c = (c << 6) | (*p++ & 63);
    }
    out[at++] = (char)u32_ansi(c);
  }
  if (cap)
    out[at] = 0;
  return at;
}
BOOL u32_foreign(HWND h, struct w32r_window *v) {
  if (!h || h == U32_DESKTOP || h == U32_MESSAGE || u32_is_broadcast(h) || u32_window(h))
    return 0;
  return u32_directory_window(h, v, 0);
}
/* The screen position of H's client area, whichever process owns H and its
 * ancestors (Wine 10.0 server/window.c client_to_screen walks the parents'
 * client rectangles). */
BOOL u32_foreign_origin(HWND h, POINT *o) {
  o->x = o->y = 0;
  for (UINT i = 0; i < 64; i++) {
    if (!h || h == U32_DESKTOP || h == U32_MESSAGE)
      return 1;
    struct u32_window *w = u32_window(h);
    if (w) {
      POINT p = u32_origin(w);
      o->x += p.x;
      o->y += p.y;
      return 1;
    }
    struct w32r_window v;
    if (!u32_directory_window(h, &v, 0))
      return 0;
    o->x += v.client_left;
    o->y += v.client_top;
    h = u32_hwnd_of(v.parent);
  }
  return u32_fail(1400);
}
/* Window and client rectangles of another process's window, in screen
 * coordinates (Wine 10.0 get_window_rects with COORDS_SCREEN). */
BOOL u32_foreign_rects(HWND h, RECT *window, RECT *client, struct w32r_window *record) {
  struct w32r_window v;
  if (!u32_foreign(h, &v))
    return 0;
  POINT o = {0, 0};
  if (v.parent && !u32_foreign_origin(u32_hwnd_of(v.parent), &o))
    return 0;
  if (window)
    *window = (RECT){v.window_left + o.x, v.window_top + o.y, v.window_right + o.x, v.window_bottom + o.y};
  if (client)
    *client = (RECT){v.client_left + o.x, v.client_top + o.y, v.client_right + o.x, v.client_bottom + o.y};
  if (record)
    *record = v;
  return 1;
}

/* ---- the window server's tree --------------------------------------------- */
/* PARENT's children (U32_TREE_DESCENDANTS: all its descendants, depth first)
 * from W32R_WINDOW_CHILDREN, every page of the reply. Wine 10.0
 * win32u/window.c list_window_children (get_window_children request). */
void u32_tree_free(struct u32_tree *t) {
  for (UINT i = 0; i < t->pages; i++)
    u32_free(t->page[i]);
  u32_free(t->items);
  w32_fill(t, 0, sizeof(*t));
}
BOOL u32_tree_read(HWND parent, UINT flags, struct u32_tree *t) {
  w32_fill(t, 0, sizeof(*t));
  UINT index = 0, total = 0;
  for (;;) {
    if (t->pages == U32_TREE_PAGES)
      break;
    uint8_t *page = u32_alloc(W32R_DATA);
    if (!page)
      goto fail;
    struct w32r_reply r;
    if (!u32_directory(W32R_WINDOW_CHILDREN, parent, index, 0, flags, "", 0, 0, &r, page, W32R_DATA)) {
      u32_free(page);
      goto fail;
    }
    t->page[t->pages++] = page;
    if (!t->items) {
      total = r.type;
      t->items = u32_alloc((total ? total : 1) * sizeof(*t->items));
      if (!t->items)
        goto fail;
    }
    const uint8_t *p = page, *end = page + r.data_bytes;
    for (UINT k = 0; k < r.count; k++) {
      if ((DWORD)(end - p) < sizeof(struct w32r_window) + 2)
        goto broken;
      struct u32_tree_item item;
      w32_copy(&item.v, p, sizeof(item.v));
      const char *title = (const char *)p + sizeof(item.v), *klass = title;
      while ((const uint8_t *)klass < end && *klass)
        klass++;
      if ((const uint8_t *)klass >= end)
        goto broken;
      klass++;
      const char *stop = klass;
      while ((const uint8_t *)stop < end && *stop)
        stop++;
      if ((const uint8_t *)stop >= end)
        goto broken;
      item.title = title;
      item.klass = klass;
      if (t->count < total)
        t->items[t->count++] = item;
      p = (const uint8_t *)stop + 1;
    }
    index += r.count;
    if (!r.count || index >= r.type)
      break;
  }
  return 1;
broken:
  u32_tree_free(t);
  return u32_fail(13);
fail:
  u32_tree_free(t);
  return 0;
}
/* The tree lists every process's windows in the window server's order;
 * this process's own windows take their places in its USER's stacking
 * order (fresher than the published z values). LOCAL is that order. A
 * record of this process that USER no longer keeps there (reparented, not
 * yet republished) is dropped (fx-wormsauto: listed once). */
void u32_tree_local_order(struct u32_tree *t, const HWND *local, UINT n) {
  struct u32_tree_item *mine = n ? u32_alloc(n * sizeof(*mine)) : 0;
  if (n && !mine)
    return;
  UINT found = 0;
  for (UINT j = 0; j < n; j++)
    for (UINT i = 0; i < t->count; i++)
      if (u32_hwnd_of(t->items[i].v.hwnd) == local[j]) {
        mine[found++] = t->items[i];
        break;
      }
  UINT next = 0, kept = 0;
  for (UINT i = 0; i < t->count; i++) {
    if (!u32_window(u32_hwnd_of(t->items[i].v.hwnd)))
      t->items[kept++] = t->items[i];
    else if (next < found)
      t->items[kept++] = mine[next++];
  }
  t->count = kept;
  u32_free(mine);
}
const char *u32_tree_title(const struct u32_tree_item *item, char *buffer, UINT cap) {
  struct u32_window *w = u32_window(u32_hwnd_of(item->v.hwnd));
  if (w)
    return w->title;
  u32_utf8_ansi(buffer, cap, item->title);
  return buffer;
}
const char *u32_tree_class(const struct u32_tree_item *item, char *buffer, UINT cap) {
  struct u32_window *w = u32_window(u32_hwnd_of(item->v.hwnd));
  if (w && w->cls)
    return w->cls->name;
  u32_utf8_ansi(buffer, cap, item->klass);
  return buffer;
}

/* ---- operations: requests to the window's thread -------------------------- */
/* SetWindowPos of another process's window: Wine 10.0 NtUserSetWindowPos
 * sends WM_WINE_SETWINDOWPOS with the WINDOWPOS (copied between processes
 * by pack_message); a notify for SWP_ASYNCWINDOWPOS. The kernel copies a
 * payload for WM_COPYDATA only (message.c pointer_message), so the request
 * is a WM_COPYDATA with USER's private marker, which the receiving USER
 * takes before any hook or window procedure (as dde.c's raw DDE packets). */
#define U32_WINPOS_COPYDATA 0x53505743u /* "CWPS" */
struct u32_winpos_wire {
  uint32_t version, after, flags;
  int32_t x, y, cx, cy;
};
BOOL u32_foreign_set_window_pos(HWND h, HWND after, int x, int y, int cx, int cy, UINT flags) {
  struct u32_winpos_wire wire = {1, U32_PTR(after), flags, x, y, cx, cy};
  COPYDATASTRUCT c = {U32_WINPOS_COPYDATA, sizeof(wire), &wire};
  if (flags & SWP_ASYNCWINDOWPOS)
    return u32_send_detached(h, &c);
  uintptr_t result = 0;
  if (!SendMessageTimeoutA(h, WM_COPYDATA, 0, (LPARAM)&c, 0, W32_INFINITE, &result))
    return 0;
  return result != 0;
}
BOOL u32_winpos_request(HWND h, LPARAM lp, LRESULT *result) {
  const COPYDATASTRUCT *c = (const void *)lp;
  if (!c || c->dwData != U32_WINPOS_COPYDATA)
    return 0;
  *result = 0;
  struct u32_winpos_wire wire;
  if (c->cbData != sizeof(wire) || !c->lpData || !u32_window(h))
    return 1;
  w32_copy(&wire, c->lpData, sizeof(wire));
  if (wire.version != 1)
    return 1;
  *result = SetWindowPos(h, u32_hwnd_of(wire.after), wire.x, wire.y, wire.cx, wire.cy,
                         wire.flags & ~SWP_ASYNCWINDOWPOS);
  return 1;
}
/* GetWindowLong/SetWindowLong of another process's window: the window
 * procedure is refused with ERROR_ACCESS_DENIED (Wine 10.0
 * get_window_long_size and set_window_long for WND_OTHER_PROCESS), as is
 * the window's instance data (GWL_USERDATA, the extra window bytes and the
 * dialog's DWL_ values in them: addresses of the owning process). */
int u32_foreign_long_index(int index) {
  switch (index) {
  case GWL_STYLE:
  case GWL_EXSTYLE:
  case GWL_ID:
  case GWL_HINSTANCE:
  case GWL_HWNDPARENT:
    return 0;
  case GWL_WNDPROC:
  case GWL_USERDATA:
    return 5;
  default:
    return index >= 0 ? 5 : 1413;
  }
}
LONG u32_foreign_long(const struct w32r_window *v, int index) {
  switch (index) {
  case GWL_STYLE:
    return (LONG)v->flags;
  case GWL_EXSTYLE:
    return (LONG)v->exstyle;
  case GWL_ID:
    return (LONG)v->id;
  case GWL_HINSTANCE:
    return (LONG)v->instance;
  case GWL_HWNDPARENT: /* the parent, or a top-level window's owner */
    return (LONG)(v->parent ? v->parent : v->owner);
  }
  return 0;
}
/* The private requests (internal.h U32_SHOWWINDOW, U32_ENABLE, U32_SETLONG)
 * carry no pointer, so a notify can carry them too. The receiving thread
 * runs the call as its own. */
LRESULT u32_foreign_request(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  if (!u32_window(h))
    return 0;
  if (m == U32_SHOWWINDOW)
    return u32_show_window(h, (int)wp, 0);
  if (m == U32_ENABLE)
    return EnableWindow(h, wp != 0);
  if (m == U32_SETLONG && !u32_foreign_long_index((int)wp))
    return SetWindowLongA(h, (int)wp, (LONG)lp);
  return 0;
}
