/* The multiple-document interface (fx-mdi, inventory row WM-15): the
 * predefined MDICLIENT class, DefFrameProc, DefMDIChildProc,
 * CreateMDIWindow, TranslateMDISysAccel, CalcChildScroll, ScrollChildren
 * and the "Select Window" dialog behind "More Windows...".
 *
 * References: Microsoft Learn, "About the Multiple Document Interface",
 * "Using the Multiple Document Interface", DefFrameProc, DefMDIChildProc,
 * CreateMDIWindow, TranslateMDISysAccel, CLIENTCREATESTRUCT,
 * MDICREATESTRUCT and the WM_MDI* message pages; the Windows message
 * sequences recorded by Wine's conformance tests (dlls/user32/tests/msg.c,
 * test_mdi_messages). Design record: docs/design/win32-mdi.md.
 *
 * The client logic is adapted from Wine 10.0 dlls/user32/mdi.c:
 *   Copyright 1994, Bob Amstadt
 *             1995,1996 Alex Korobka
 * released under the GNU Lesser General Public License, version 2.1 or
 * later (sdk/win32/COPYING.LIB). The CiukiOS changes keep the client
 * record in the USER window ledger, arrange with this USER's TileWindows
 * and CascadeWindows, keep the active child in the window menu, map
 * Ctrl+F6 to SC_NEXTWINDOW as the child's window menu labels it, and
 * answer WM_MENUCHAR for Alt+Hyphen as Microsoft documents.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "unicode.h"
#include <w32/ui_language.h>

#define MDI_LISTED 9u        /* window-menu entries before "More Windows..." */
#define MDI_TITLE 0xa1u      /* longest merged frame title (MDI_MAXTITLELENGTH) */
#define MDI_LISTBOX 100      /* the "Select Window" list */
#define WM_MDICALCCHILDSCROLL 0x3fu /* the private scroll-bar recalculation */
#define CW_DEFAULT(v) ((v) == (int)0x80000000 || (v) == -32768)
HWND W32API ChildWindowFromPointEx(HWND, POINT, UINT);

/* One record per MDI client window (u32_window.mdi). */
struct mdi {
  HWND client;
  HWND child[U32_WINDOWS]; /* the MDI children, in creation order */
  UINT count, created;
  HWND active, maximized;
  HMENU frame_menu, window_menu;
  UINT first;              /* CLIENTCREATESTRUCT.idFirstChild */
  DWORD bars;              /* WS_HSCROLL/WS_VSCROLL the client was created with */
  char title[256];         /* the frame's own title, without " - [child]" */
  BOOL titled, switching, scroll_pending;
  UINT scroll;             /* SB_HORZ, SB_VERT or SB_BOTH + 1 to recalculate */
};
static struct mdi *mdi_of(HWND client) {
  struct u32_window *w = u32_window(client);
  return w ? w->mdi : 0;
}
static HWND frame_of(struct mdi *ci) { return GetParent(ci->client); }
/* CHILD still exists and is a child of CLIENT. */
static BOOL mdi_child_of(HWND client, HWND child) {
  struct u32_window *c = u32_window(child);
  return c && c->parent == client;
}
static BOOL listed(struct mdi *ci, HWND h) {
  for (UINT i = 0; i < ci->count; i++)
    if (ci->child[i] == h)
      return 1;
  return 0;
}
static void unlist(struct mdi *ci, HWND h) {
  for (UINT i = 0; i < ci->count; i++)
    if (ci->child[i] == h) {
      for (UINT j = i + 1; j < ci->count; j++)
        ci->child[j - 1] = ci->child[j];
      ci->count--;
      return;
    }
}
static BOOL close_enabled(HWND h) {
  struct u32_window *w = u32_window(h);
  if (!w || (w->cls->c.style & 0x200u)) /* CS_NOCLOSE */
    return 0;
  UINT state = w->system_menu ? GetMenuState(w->system_menu, SC_CLOSE, MF_BYCOMMAND) : 0;
  return state == (UINT)-1 ? 0 : !(state & (MF_GRAYED | MF_DISABLED));
}
/* The client's children, topmost first. */
static UINT stacked(HWND client, HWND out[U32_WINDOWS]) {
  UINT n = 0;
  for (UINT i = 0; i < U32_WINDOWS; i++)
    if (u32_windows[i].handle && u32_windows[i].parent == client) {
      UINT at = n++;
      while (at && u32_window(out[at - 1])->z < u32_windows[i].z) {
        out[at] = out[at - 1];
        at--;
      }
      out[at] = u32_windows[i].handle;
    }
  return n;
}
/* MDI_GetWindow: the visible, enabled child that is not SKIP-styled and
 * owns nothing, after FROM in the stacking (NEXT) or the last such before
 * it, wrapping around. */
static HWND neighbour(struct mdi *ci, HWND from, BOOL next, DWORD skip) {
  if (!from)
    from = ci->active;
  HWND list[U32_WINDOWS], last = 0;
  UINT n = stacked(ci->client, list), at = 0;
  while (at < n && list[at] != from)
    at++;
  for (UINT k = 0; k + (at < n) < n; k++) {
    UINT i = at < n ? (at + 1 + k) % n : k;
    struct u32_window *w = u32_window(list[i]);
    if (!w || w->owner || (w->style & (skip | WS_DISABLED | WS_VISIBLE)) != WS_VISIBLE)
      continue;
    last = list[i];
    if (next)
      break;
  }
  return last;
}
/* MDI_CalcDefaultChildPos: the TOTAL-th child's default place, staggered
 * by a caption height, at about two thirds of the client. */
static void default_position(HWND client, UINT total, POINT pos[2], int delta) {
  int spacing = GetSystemMetrics(4) + GetSystemMetrics(33) - 1;
  RECT r = {0, 0, 0, 0};
  GetClientRect(client, &r);
  if (r.bottom - r.top - delta >= spacing)
    r.bottom -= delta;
  int stagger = spacing > 0 ? (r.bottom - r.top) / (3 * spacing) : 0;
  pos[1].x = r.right - r.left - stagger * spacing;
  pos[1].y = r.bottom - r.top - stagger * spacing;
  pos[0].x = pos[0].y = spacing * (int)(total % (UINT)(stagger + 1));
}

/* The client's scroll bars are recalculated once the queue reaches the
 * posted WM_MDICALCCHILDSCROLL (Wine MDI_PostUpdate); BARS is SB_HORZ,
 * SB_VERT or SB_BOTH plus one. */
static void post_scroll(struct mdi *ci, UINT bars) {
  if (!ci->scroll_pending) {
    ci->scroll_pending = 1;
    PostMessageA(ci->client, WM_MDICALCCHILDSCROLL, 0, 0);
  }
  ci->scroll = bars;
}
/* ---- the frame's title and menus ---------------------------------------- */
/* MDI_UpdateFrameText: the frame shows its own title, or "Frame - [Child]"
 * while a child is maximized. TITLE replaces the frame's own title. */
static void frame_text(struct mdi *ci, const char *title) {
  struct u32_window *frame = u32_window(frame_of(ci));
  if (!frame)
    return;
  if (!title && !ci->titled)
    title = frame->title;
  if (title) {
    char copy[256];
    u32_strcpy(copy, sizeof(copy), title);
    u32_strcpy(ci->title, sizeof(ci->title), copy);
    ci->titled = 1;
  }
  char text[MDI_TITLE + 1];
  u32_strcpy(text, MDI_TITLE, ci->title);
  struct u32_window *child = u32_window(ci->maximized);
  UINT n = w32_strlen(text);
  if (child && child->title[0] && n + 6 < MDI_TITLE) {
    u32_strcpy(text + n, MDI_TITLE - n, " - [");
    n += 4;
    u32_strcpy(text + n, MDI_TITLE - n - 1, child->title);
    n = w32_strlen(text);
    text[n] = ']';
    text[n + 1] = 0;
  }
  DefWindowProcA(frame->handle, WM_SETTEXT, 0, (LPARAM)text);
}
/* MDI_RefreshMenu: the list (from the separator followed by idFirstChild
 * to the end of the window menu) is rebuilt: a separator, "&1 Title" ...
 * "&9 Title" with a check on the active child, and "&More Windows..." when
 * more children are visible. The active child is always listed (it takes
 * the ninth place when it comes later). Visible children are renumbered
 * from idFirstChild in that order, hidden ones after them, keeping the
 * identifiers contiguous. */
static HMENU refresh_menu(struct mdi *ci) {
  HMENU menu = ci->window_menu;
  if (!menu || !IsMenu(menu))
    return 0;
  int count = GetMenuItemCount(menu);
  for (int i = 0; i < count; i++) {
    MENUITEMINFOA type = {.cbSize = sizeof(type), .fMask = MIIM_FTYPE};
    MENUITEMINFOA id = {.cbSize = sizeof(id), .fMask = MIIM_ID};
    if (GetMenuItemInfoA(menu, (UINT)i, 1, &type) && (type.fType & MF_SEPARATOR) &&
        GetMenuItemInfoA(menu, (UINT)i + 1, 1, &id) && id.wID == ci->first) {
      while (RemoveMenu(menu, (UINT)i, MF_BYPOSITION)) {
      }
      break;
    }
  }
  HWND order[U32_WINDOWS];
  UINT shown = 0, at = 0;
  for (UINT i = 0; i < ci->count; i++)
    if (IsWindowVisible(ci->child[i]))
      order[shown++] = ci->child[i];
  for (UINT i = 0; i < shown; i++)
    if (order[i] == ci->active && i >= MDI_LISTED) {
      for (UINT j = i; j > MDI_LISTED - 1; j--)
        order[j] = order[j - 1];
      order[MDI_LISTED - 1] = ci->active;
    }
  for (UINT i = 0; i < shown; i++)
    SetWindowLongA(order[i], GWL_ID, (LONG)(ci->first + i));
  at = shown;
  for (UINT i = 0; i < ci->count; i++)
    if (!IsWindowVisible(ci->child[i]))
      SetWindowLongA(ci->child[i], GWL_ID, (LONG)(ci->first + at++));
  if (shown)
    AppendMenuA(menu, MF_SEPARATOR, 0, 0);
  for (UINT i = 0; i < shown && i < MDI_LISTED; i++) {
    char text[MDI_TITLE + 4] = {'&', (char)('1' + i), ' ', 0};
    struct u32_window *w = u32_window(order[i]);
    u32_strcpy(text + 3, MDI_TITLE, w ? w->title : "");
    AppendMenuA(menu, MF_STRING | (order[i] == ci->active ? MF_CHECKED : 0), ci->first + i, text);
  }
  if (shown > MDI_LISTED)
    AppendMenuA(menu, MF_STRING, ci->first + MDI_LISTED, W32_TEXT("&More Windows...", "&Altre finestre..."));
  return ci->frame_menu;
}
/* MDI_AugmentFrameMenu: a maximized child's window menu becomes the first
 * item of the frame's menu bar, shown as the child's small icon
 * (HBMMENU_SYSTEM with the child in the item data), and its Minimize,
 * Restore and Close buttons the last ones, on the right (grayed when the
 * child cannot be minimized or closed). */
static void augment_menu(struct mdi *ci, HWND child) {
  HWND frame = frame_of(ci);
  HMENU bar = GetMenu(frame);
  struct u32_window *w = u32_window(child);
  if (!bar || !w || !(w->style & WS_SYSMENU))
    return;
  HMENU system = GetSystemMenu(child, 0);
  if (!system || GetSubMenu(bar, 0) == system)
    return;
  BOOL close = close_enabled(child), minimize = !!(w->style & WS_MINIMIZEBOX);
  /* Each button is inserted before the ones already there. */
  AppendMenuA(bar, MF_HELP | MF_BITMAP | (close ? 0 : MF_GRAYED), SC_CLOSE,
              (const char *)(close ? HBMMENU_MBAR_CLOSE : HBMMENU_MBAR_CLOSE_D));
  AppendMenuA(bar, MF_HELP | MF_BITMAP, SC_RESTORE, (const char *)HBMMENU_MBAR_RESTORE);
  AppendMenuA(bar, MF_HELP | MF_BITMAP | (minimize ? 0 : MF_GRAYED), SC_MINIMIZE,
              (const char *)(minimize ? HBMMENU_MBAR_MINIMIZE : HBMMENU_MBAR_MINIMIZE_D));
  if (InsertMenuA(bar, 0, MF_BYPOSITION | MF_BITMAP | MF_POPUP, (uintptr_t)system,
                  (const char *)HBMMENU_SYSTEM)) {
    MENUITEMINFOA data = {.cbSize = sizeof(data), .fMask = MIIM_DATA,
                          .dwItemData = (uintptr_t)child};
    SetMenuItemInfoA(bar, 0, 1, &data);
  }
  EnableMenuItem(system, SC_SIZE, MF_BYCOMMAND | MF_GRAYED);
  EnableMenuItem(system, SC_MOVE, MF_BYCOMMAND | MF_GRAYED);
  EnableMenuItem(system, SC_MAXIMIZE, MF_BYCOMMAND | MF_GRAYED);
  EnableMenuItem(system, SC_RESTORE, MF_BYCOMMAND | MF_ENABLED);
  SetMenuDefaultItem(system, SC_CLOSE, 0);
  DrawMenuBar(frame);
}
/* MDI_RestoreFrameMenu: the child's window menu and the buttons leave the
 * frame's menu bar (the child keeps its window menu). */
static void restore_menu(struct mdi *ci, HWND child) {
  HWND frame = frame_of(ci);
  HMENU bar = GetMenu(frame);
  if (!bar)
    return;
  BOOL changed = 0;
  MENUITEMINFOA first = {.cbSize = sizeof(first), .fMask = MIIM_FTYPE | MIIM_BITMAP | MIIM_DATA};
  if (GetMenuItemInfoA(bar, 0, 1, &first) && (first.fType & MF_BITMAP) &&
      first.hbmpItem == HBMMENU_SYSTEM && (HWND)first.dwItemData == child) {
    RemoveMenu(bar, 0, MF_BYPOSITION);
    changed = 1;
  }
  for (int i = GetMenuItemCount(bar) - 1; i >= 0; i--) {
    MENUITEMINFOA item = {.cbSize = sizeof(item), .fMask = MIIM_FTYPE | MIIM_BITMAP | MIIM_ID};
    uintptr_t b = 0;
    if (GetMenuItemInfoA(bar, (UINT)i, 1, &item) && (item.fType & MF_BITMAP))
      b = (uintptr_t)item.hbmpItem;
    if (b < 2 || b > 7 || (item.wID != SC_CLOSE && item.wID != SC_RESTORE && item.wID != SC_MINIMIZE))
      break;
    RemoveMenu(bar, (UINT)i, MF_BYPOSITION);
    changed = 1;
  }
  if (changed)
    DrawMenuBar(frame);
}
/* WM_MDISETMENU (MDISetMenu). */
static LRESULT set_menu(struct mdi *ci, HMENU frame_menu, HMENU window_menu) {
  HWND client = ci->client;
  if ((frame_menu && !IsMenu(frame_menu)) || (window_menu && !IsMenu(window_menu)))
    return 0;
  if (frame_menu) {
    if (frame_menu == ci->frame_menu)
      return (LRESULT)frame_menu;
    if (ci->maximized) {
      restore_menu(ci, ci->maximized);
      if (!(ci = mdi_of(client)))
        return 0;
    }
  }
  if (window_menu && window_menu != ci->window_menu) {
    if (ci->window_menu && ci->count) {
      UINT keep = ci->count;
      ci->count = 0;
      refresh_menu(ci);
      ci->window_menu = window_menu;
      ci->count = keep;
      refresh_menu(ci);
    } else
      ci->window_menu = window_menu;
  }
  if (!frame_menu)
    return 0;
  SetMenu(frame_of(ci), frame_menu);
  if (!(ci = mdi_of(client)))
    return 0;
  HMENU old = ci->frame_menu;
  ci->frame_menu = frame_menu;
  if (ci->maximized)
    augment_menu(ci, ci->maximized);
  return (LRESULT)old;
}

/* ---- activation ---------------------------------------------------------- */
/* MDI_SwitchActiveChild: TO goes on top; when the active child was
 * maximized, it is restored and TO maximized in its place. ACTIVATE lets
 * SetWindowPos activate TO (WM_CHILDACTIVATE). */
static void switch_child(struct mdi *ci, HWND to, BOOL activate) {
  HWND client = ci->client, previous = ci->active;
  if (!to || to == previous)
    return;
  if (previous && IsZoomed(previous)) {
    ci->switching = 1;
    SendMessageA(previous, WM_SETREDRAW, 0, 0);
    ShowWindow(previous, 9 /* SW_RESTORE */);
    SendMessageA(previous, WM_SETREDRAW, 1, 0);
    SetWindowPos(to, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    ShowWindow(to, 3 /* SW_MAXIMIZE */);
    if ((ci = mdi_of(client)))
      ci->switching = 0;
  }
  if (IsWindow(to))
    SetWindowPos(to, HWND_TOP, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | (activate ? 0 : SWP_NOACTIVATE));
}
/* MDI_ChildActivate (WM_CHILDACTIVATE, or none left): the previous child is
 * deactivated (WM_NCACTIVATE FALSE, WM_MDIACTIVATE), CHILD goes on top,
 * the window menu checks it, and it gets WM_MDIACTIVATE; while the frame
 * is the active window it also gets an active caption and the focus
 * through the client. */
static void child_activate(struct mdi *ci, HWND child) {
  if (ci->active == child)
    return;
  HWND client = ci->client, previous = ci->active;
  BOOL frame_active = GetActiveWindow() == frame_of(ci);
  if (previous && IsWindow(previous)) {
    SendMessageA(previous, WM_NCACTIVATE, 0, 0);
    SendMessageA(previous, WM_MDIACTIVATE, (WPARAM)previous, (LPARAM)child);
  }
  /* MDI review, finding 7: the deactivation callbacks, and the restacking,
   * may destroy CHILD or take it from this client; a gone child is not made
   * active (WM_MDIGETACTIVE would name a dead window). */
  if (!(ci = mdi_of(client)))
    return;
  if (child && !mdi_child_of(client, child))
    child = 0;
  switch_child(ci, child, 0);
  if (!(ci = mdi_of(client)))
    return;
  if (child && !mdi_child_of(client, child))
    child = 0;
  ci->active = child;
  refresh_menu(ci);
  if (!child)
    return;
  if (frame_active) {
    SendMessageA(child, WM_NCACTIVATE, 1, 0);
    /* The client hands the focus on; when it already has it, it gets
     * WM_SETFOCUS anyway (Wine: Windows does the same). */
    if (SetFocus(client) == client)
      SendMessageA(client, WM_SETFOCUS, (WPARAM)client, 0);
  }
  if (IsWindow(child))
    SendMessageA(child, WM_MDIACTIVATE, (WPARAM)previous, (LPARAM)child);
}
/* The maximized CHILD leaves the frame: its menu-bar items and the title
 * go. fx-winpos review, finding 1: DrawMenuBar and the title reach the
 * frame's procedure (WM_WINDOWPOSCHANGING, a desktop round trip), which may
 * destroy the client and so this record; FALSE then. */
static BOOL leave_maximized(struct mdi *ci, HWND child) {
  HWND client = ci->client;
  ci->maximized = 0;
  restore_menu(ci, child);
  if (!(ci = mdi_of(client)))
    return 0;
  frame_text(ci, 0);
  return mdi_of(client) != 0;
}
/* MDIDestroyChild. DESTROY: WM_MDIDESTROY, which activates the next child
 * (keeping a maximized state) before destroying; otherwise the child is
 * being destroyed (WM_PARENTNOTIFY): it is hidden and, as on Windows 98,
 * no child is active afterwards. */
static LRESULT destroy_child(struct mdi *ci, HWND child, BOOL destroy) {
  HWND client = ci->client;
  if (child == ci->active) {
    HWND next = neighbour(ci, child, 1, 0);
    if (destroy && next)
      switch_child(ci, next, 1);
    else {
      ShowWindow(child, 0);
      if (!(ci = mdi_of(client)) || (child == ci->maximized && !leave_maximized(ci, child)) ||
          !(ci = mdi_of(client)))
        return 0;
      if (destroy)
        child_activate(ci, 0);
      else
        ci->active = 0;
    }
  }
  if (!(ci = mdi_of(client)) || (child == ci->maximized && !leave_maximized(ci, child)) ||
      !(ci = mdi_of(client)))
    return 0;
  unlist(ci, child);
  if (destroy) {
    SendMessageA(client, WM_MDIREFRESHMENU, 0, 0);
    if ((ci = mdi_of(client)))
      post_scroll(ci, 3 + 1); /* once the child is gone */
    DestroyWindow(child);
  } else
    refresh_menu(ci);
  return 0;
}

/* ---- arrangement and scroll bars ----------------------------------------- */
/* WM_MDITILE and WM_MDICASCADE: a maximized child is restored, the visible
 * children are arranged with TileWindows or CascadeWindows inside the
 * client (above the rows of minimized children, which are then packed
 * along the bottom). The result is the number of windows arranged. */
static LRESULT arrange(struct mdi *ci, UINT message, WPARAM how) {
  HWND client = ci->client;
  if (ci->maximized)
    SendMessageA(client, WM_MDIRESTORE, (WPARAM)ci->maximized, 0);
  if (!(ci = mdi_of(client)) || !ci->count)
    return 0;
  RECT area;
  GetClientRect(client, &area);
  UINT icons = 0;
  for (UINT i = 0; i < ci->count; i++) {
    struct u32_window *w = u32_window(ci->child[i]);
    if (w && !w->owner && (w->style & WS_MINIMIZE) && IsWindowVisible(w->handle))
      icons++;
  }
  if (icons) {
    int cell_w = GetSystemMetrics(47), cell_h = GetSystemMetrics(48);
    int per_row = cell_w > 0 ? (area.right - area.left) / cell_w : 1;
    if (per_row < 1)
      per_row = 1;
    int reserve = (int)((icons + (UINT)per_row - 1) / (UINT)per_row) * cell_h;
    if (area.bottom - reserve > area.top + cell_h)
      area.bottom -= reserve;
  }
  LRESULT n = message == WM_MDITILE ? TileWindows(client, (UINT)how, &area, 0, 0)
                                    : CascadeWindows(client, (UINT)how, &area, 0, 0);
  if (icons)
    ArrangeIconicWindows(client);
  if ((ci = mdi_of(client)))
    post_scroll(ci, 3 + 1);
  return n;
}
/* CalcChildScroll: the client's scroll bars cover the union of its visible
 * children and its client area; none while a child is maximized. Only a
 * client created with scroll bars gets them. */
void W32API CalcChildScroll(HWND h, int bar) {
  U32_GUARD;
  struct u32_window *w = u32_window(h);
  if (!w)
    return;
  struct mdi *ci = w->mdi;
  DWORD allowed = ci ? ci->bars : w->style & (WS_HSCROLL | WS_VSCROLL);
  RECT client, children = {0, 0, 0, 0};
  GetClientRect(h, &client);
  for (UINT i = 0; i < U32_WINDOWS; i++) {
    struct u32_window *c = &u32_windows[i];
    if (!c->handle || c->parent != h)
      continue;
    if (c->style & WS_MAXIMIZE) {
      ShowScrollBar(h, 3 /* SB_BOTH */, 0);
      return;
    }
    if (c->style & WS_VISIBLE)
      UnionRect(&children, &c->rect, &children);
  }
  UnionRect(&children, &client, &children);
  if (!allowed)
    return;
  SCROLLINFO info = {.cbSize = sizeof(info), .fMask = SIF_POS | SIF_RANGE};
  if (bar == SB_HORZ || bar == 3) {
    info.nMin = children.left;
    info.nMax = children.right - client.right;
    info.nPos = client.left - children.left;
    SetScrollInfo(h, SB_HORZ, &info, 1);
  }
  if (bar == SB_VERT || bar == 3) {
    info.nMin = children.top;
    info.nMax = children.bottom - client.bottom;
    info.nPos = client.top - children.top;
    SetScrollInfo(h, SB_VERT, &info, 1);
  }
}
/* ScrollChildren: WM_HSCROLL and WM_VSCROLL of the client move all its
 * children (ScrollWindowEx with SW_SCROLLCHILDREN). */
void W32API ScrollChildren(HWND h, UINT message, WPARAM wp, LPARAM lp) {
  U32_GUARD;
  RECT r;
  if (!GetClientRect(h, &r) || (message != WM_HSCROLL && message != WM_VSCROLL))
    return;
  int bar = message == WM_VSCROLL ? SB_VERT : SB_HORZ, low, high;
  GetScrollRange(h, bar, &low, &high);
  int position = GetScrollPos(h, bar), target = position;
  int length = (message == WM_VSCROLL ? r.bottom - r.top : r.right - r.left) / 2;
  int step = GetSystemMetrics(message == WM_VSCROLL ? 20 : 21);
  switch (wp & 0xffffu) {
  case SB_LINEUP:
    target = position - step;
    break;
  case SB_LINEDOWN:
    target = position + step;
    break;
  case SB_PAGEUP:
    target = position - length;
    break;
  case SB_PAGEDOWN:
    target = position + length;
    break;
  case SB_THUMBPOSITION:
    target = (int)((wp >> 16) & 0xffffu);
    break;
  case SB_TOP:
    target = low;
    break;
  case SB_BOTTOM:
    target = high;
    break;
  case SB_ENDSCROLL:
    CalcChildScroll(h, bar);
    return;
  default:
    return;
  }
  (void)lp;
  if (target > high)
    target = high;
  if (target < low)
    target = low;
  SetScrollPos(h, bar, target, 1);
  ScrollWindowEx(h, bar == SB_HORZ ? position - target : 0, bar == SB_VERT ? position - target : 0,
                 0, 0, 0, 0, 1 | 2 | 4 /* SW_SCROLLCHILDREN | SW_INVALIDATE | SW_ERASE */);
}

/* ---- "More Windows..." -------------------------------------------------- */
static intptr_t W32API more_proc(HWND dialog, UINT m, WPARAM wp, LPARAM lp) {
  if (m == WM_INITDIALOG) {
    struct mdi *ci = mdi_of((HWND)lp);
    HWND list = GetDlgItem(dialog, MDI_LISTBOX);
    UINT widest = 0;
    for (UINT i = 0; ci && list && i < ci->count; i++) {
      struct u32_window *c = u32_window(ci->child[i]);
      if (!c || !c->title[0])
        continue;
      LRESULT at = SendMessageA(list, LB_ADDSTRING, 0, (LPARAM)c->title);
      if (at >= 0)
        SendMessageA(list, LB_SETITEMDATA, (WPARAM)at, (LPARAM)c->handle);
      if (w32_strlen(c->title) > widest)
        widest = w32_strlen(c->title);
    }
    if (list) {
      SendMessageA(list, LB_SETHORIZONTALEXTENT, widest * 6, 0);
      SendMessageA(list, LB_SETCURSEL, MDI_LISTED, 0);
    }
    return 1;
  }
  if (m == WM_COMMAND) {
    UINT id = (UINT)(wp & 0xffffu);
    if (id == IDOK || (id == MDI_LISTBOX && ((wp >> 16) & 0xffffu) == LBN_DBLCLK)) {
      HWND list = GetDlgItem(dialog, MDI_LISTBOX);
      LRESULT at = SendMessageA(list, LB_GETCURSEL, 0, 0);
      EndDialog(dialog, at < 0 ? 0 : SendMessageA(list, LB_GETITEMDATA, (WPARAM)at, 0));
      return 1;
    }
    if (id == IDCANCEL) {
      EndDialog(dialog, 0);
      return 1;
    }
  }
  return 0;
}
static void item(struct u32_template_item *it, const char *klass, const char *text, DWORD id,
                 DWORD style, int x, int y, int cx, int cy) {
  u32_strcpy(it->klass, sizeof(it->klass), klass);
  u32_strcpy(it->text, sizeof(it->text), text);
  it->id = id;
  it->style = WS_CHILD | WS_VISIBLE | style;
  it->x = x;
  it->y = y;
  it->cx = cx;
  it->cy = cy;
}
/* MDI_MoreWindowsDialog: "Select Window" lists every titled child; OK or a
 * double click returns the chosen one (Wine 10.0 user32.rc
 * MDI_MOREWINDOWS, a modal dialog owned by the frame). */
static HWND more_windows(struct mdi *ci) {
  struct u32_template *t = u32_alloc(sizeof(*t));
  if (!t)
    return 0;
  w32_fill(t, 0, sizeof(*t));
  t->style = DS_MODALFRAME | DS_SETFONT | WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE;
  t->x = t->y = 20;
  t->cx = 232;
  t->cy = 122;
  t->has_font = 1;
  t->point = 8;
  u32_strcpy(t->face, sizeof(t->face), "MS Sans Serif");
  u32_strcpy(t->title, sizeof(t->title), W32_TEXT("Select Window", "Seleziona finestra"));
  item(&t->items[0], "LISTBOX", "", MDI_LISTBOX,
       WS_BORDER | WS_VSCROLL | WS_HSCROLL | WS_TABSTOP | LBS_NOTIFY, 5, 7, 222, 90);
  item(&t->items[1], "BUTTON", "OK", IDOK, BS_DEFPUSHBUTTON | WS_TABSTOP | WS_GROUP, 75, 100, 35, 14);
  item(&t->items[2], "BUTTON", W32_TEXT("Cancel", "Annulla"), IDCANCEL, BS_PUSHBUTTON | WS_TABSTOP, 120, 100, 35, 14);
  t->count = 3;
  HWND frame = frame_of(ci);
  HWND dialog = u32_dialog_create(0, t, frame, more_proc, (LPARAM)ci->client, 1);
  u32_free(t);
  return dialog ? (HWND)u32_dialog_run(dialog, frame) : 0;
}

/* ---- the MDICLIENT class --------------------------------------------------- */
LRESULT W32API u32_mdi_client_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  U32_GUARD;
  struct u32_window *w = u32_window(h);
  struct mdi *ci = w ? w->mdi : 0;
  if (!ci) {
    if (m == WM_NCCREATE && w) {
      ci = u32_alloc(sizeof(*ci));
      if (!ci)
        return 0;
      w32_fill(ci, 0, sizeof(*ci));
      ci->client = h;
      w->mdi = ci;
    }
    return DefWindowProcA(h, m, wp, lp);
  }
  switch (m) {
  case WM_CREATE: {
    const CREATESTRUCTA *cs = (const CREATESTRUCTA *)lp;
    const CLIENTCREATESTRUCT *ccs = cs ? cs->lpCreateParams : 0;
    if (ccs) {
      ci->window_menu = ccs->hWindowMenu;
      ci->first = ccs->idFirstChild;
    }
    ci->frame_menu = cs ? GetMenu(cs->hwndParent) : 0;
    ci->bars = cs ? (DWORD)cs->style & (WS_HSCROLL | WS_VSCROLL) : 0;
    return 0;
  }
  case WM_DESTROY:
    if (ci->maximized)
      restore_menu(ci, ci->maximized);
    if ((ci = mdi_of(h))) {
      ci->count = 0;
      refresh_menu(ci);
    }
    return 0;
  case WM_MDIACTIVATE: {
    struct u32_window *c = u32_window((HWND)wp);
    if (c && c->parent == h && ci->active != (HWND)wp)
      SetWindowPos((HWND)wp, 0, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOMOVE);
    return 0;
  }
  case WM_MDICASCADE:
  case WM_MDITILE:
    return arrange(ci, m, wp);
  case WM_MDICREATE: {
    const MDICREATESTRUCTA *cs = (const MDICREATESTRUCTA *)lp;
    if (!cs)
      return 0;
    return (LRESULT)CreateWindowExA(WS_EX_MDICHILD, cs->szClass, cs->szTitle, cs->style, cs->x,
                                    cs->y, cs->cx, cs->cy, h, 0, cs->hOwner, (void *)cs->lParam);
  }
  case WM_MDIDESTROY: {
    struct u32_window *c = u32_window((HWND)wp);
    if (!c || c->parent != h)
      return 0;
    return destroy_child(ci, (HWND)wp, 1);
  }
  case WM_MDIGETACTIVE:
    if (lp)
      *(BOOL *)lp = ci->active && IsZoomed(ci->active);
    return (LRESULT)ci->active;
  case WM_MDIICONARRANGE:
    ArrangeIconicWindows(h);
    if ((ci = mdi_of(h)))
      CalcChildScroll(h, 3);
    return 0;
  case WM_MDIMAXIMIZE:
    ShowWindow((HWND)wp, 3 /* SW_MAXIMIZE */);
    return 0;
  case WM_MDINEXT: { /* lParam: zero for the next child, nonzero for the previous */
    HWND from = wp ? (HWND)wp : ci->active;
    HWND next = neighbour(ci, from, !lp, 0);
    if (next && next != from) {
      switch_child(ci, next, 1);
      if (!lp && IsWindow(from))
        SetWindowPos(from, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOMOVE | SWP_NOACTIVATE);
    }
    return 0;
  }
  case WM_MDIRESTORE:
    ShowWindow((HWND)wp, 1 /* SW_SHOWNORMAL */);
    return 0;
  case WM_MDISETMENU:
    return set_menu(ci, (HMENU)wp, (HMENU)lp);
  case WM_MDIREFRESHMENU:
    return (LRESULT)refresh_menu(ci);
  case WM_HSCROLL:
  case WM_VSCROLL:
    ScrollChildren(h, m, wp, lp);
    return 0;
  case WM_SETFOCUS:
    if (ci->active && !IsIconic(ci->active))
      SetFocus(ci->active);
    return 0;
  case WM_NCACTIVATE:
    if (ci->active)
      SendMessageA(ci->active, m, wp, lp);
    break;
  case WM_PARENTNOTIFY:
    switch (wp & 0xffffu) {
    case WM_CREATE: {
      struct u32_window *c = u32_window((HWND)lp);
      if (c && (c->exstyle & WS_EX_MDICHILD) && !listed(ci, c->handle) && ci->count < U32_WINDOWS) {
        ci->created++;
        ci->child[ci->count++] = c->handle;
      }
      break;
    }
    case WM_LBUTTONDOWN: {
      POINT p = {(int16_t)lp, (int16_t)(lp >> 16)};
      HWND c = ChildWindowFromPointEx(h, p, 1 /* CWP_SKIPINVISIBLE */);
      if (c && c != h && c != ci->active)
        SetWindowPos(c, 0, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOMOVE);
      break;
    }
    case WM_DESTROY:
      return destroy_child(ci, (HWND)lp, 0);
    }
    return 0;
  case WM_SIZE: {
    struct u32_window *c = u32_window(ci->maximized);
    if (c) {
      RECT r = {0, 0, (int)(lp & 0xffff), (int)((lp >> 16) & 0xffff)};
      AdjustWindowRectEx(&r, c->style, 0, c->exstyle);
      MoveWindow(c->handle, r.left, r.top, r.right - r.left, r.bottom - r.top, 1);
    } else
      post_scroll(ci, 3 + 1);
    break;
  }
  case WM_MDICALCCHILDSCROLL:
    if (ci->scroll_pending && ci->scroll) {
      UINT bars = ci->scroll - 1;
      ci->scroll = 0;
      ci->scroll_pending = 0;
      CalcChildScroll(h, (int)bars);
    } else
      ci->scroll_pending = 0;
    return 0;
  }
  return DefWindowProcA(h, m, wp, lp);
}

/* ---- frame and child defaults --------------------------------------------- */
LRESULT W32API DefFrameProcA(HWND h, HWND client, UINT m, WPARAM wp, LPARAM lp) {
  U32_GUARD;
  struct mdi *ci = client ? mdi_of(client) : 0;
  if (!ci)
    return DefWindowProcA(h, m, wp, lp);
  switch (m) {
  case WM_COMMAND: {
    UINT id = (UINT)(wp & 0xffffu);
    if (id < ci->first || id >= ci->first + ci->count) {
      /* the merged window menu and buttons of a maximized child */
      if ((id & 0xf00fu) != 0xf000u || !ci->maximized)
        break;
      switch (id & 0xfff0u) {
      case SC_CLOSE:
        if (!close_enabled(ci->maximized))
          break;
        /* fall through */
      case SC_SIZE:
      case SC_MOVE:
      case SC_MINIMIZE:
      case SC_MAXIMIZE:
      case SC_NEXTWINDOW:
      case SC_PREVWINDOW:
      case SC_RESTORE:
        return SendMessageA(ci->maximized, WM_SYSCOMMAND, wp, lp);
      }
      break;
    }
    HWND child = 0;
    if (id - ci->first == MDI_LISTED && ci->count > MDI_LISTED)
      child = more_windows(ci);
    else
      for (UINT i = 0; i < ci->count && !child; i++)
        if ((UINT)GetWindowLongA(ci->child[i], GWL_ID) == id)
          child = ci->child[i];
    if (child && IsWindow(child))
      SendMessageA(client, WM_MDIACTIVATE, (WPARAM)child, 0);
    break;
  }
  case WM_NCACTIVATE:
    SendMessageA(client, m, wp, lp);
    break;
  case WM_SETTEXT:
    frame_text(ci, (const char *)lp);
    return 1;
  case WM_SETFOCUS:
    SetFocus(client);
    break;
  case WM_SIZE:
    MoveWindow(client, 0, 0, (int)(lp & 0xffff), (int)((lp >> 16) & 0xffff), 1);
    break;
  case WM_MENUCHAR:
    /* Alt+Hyphen: the active child's window menu, once the frame's menu
     * mode has ended (Microsoft Learn, DefFrameProc). */
    if ((wp & 0xffffu) == '-' && ci->active) {
      PostMessageA(ci->active, WM_SYSCOMMAND, SC_KEYMENU, '-');
      return (LRESULT)((DWORD)MNC_CLOSE << 16);
    }
    break;
  case WM_NEXTMENU: {
    /* The active child's window menu lies between the frame's window
     * menu and its menu bar. */
    MDINEXTMENU *next = (MDINEXTMENU *)lp;
    if (next && !IsIconic(h) && ci->active && !IsZoomed(ci->active) &&
        ((wp == VK_LEFT && GetMenu(h) == next->hmenuIn) ||
         (wp == VK_RIGHT && GetSystemMenu(h, 0) == next->hmenuIn))) {
      next->hmenuNext = GetSystemMenu(ci->active, 0);
      next->hwndNext = ci->active;
    }
    return 0;
  }
  }
  return DefWindowProcA(h, m, wp, lp);
}
LRESULT W32API DefMDIChildProcA(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  U32_GUARD;
  HWND client = GetParent(h);
  struct mdi *ci = mdi_of(client);
  if (!ci)
    return DefWindowProcA(h, m, wp, lp);
  switch (m) {
  case WM_SETTEXT: {
    DefWindowProcA(h, m, wp, lp);
    if ((ci = mdi_of(client)) && ci->maximized == h)
      frame_text(ci, 0);
    if ((ci = mdi_of(client)))
      refresh_menu(ci); /* the window menu shows the new title */
    return 1;
  }
  case WM_GETMINMAXINFO: {
    /* A maximized child's client area is the client's (MDI_ChildGetMinMaxInfo). */
    MINMAXINFO *mmi = (MINMAXINFO *)lp;
    struct u32_window *w = u32_window(h);
    RECT r;
    if (mmi && w && GetClientRect(client, &r)) {
      AdjustWindowRectEx(&r, w->style, 0, w->exstyle);
      mmi->ptMaxSize = (POINT){r.right - r.left, r.bottom - r.top};
      mmi->ptMaxPosition = (POINT){r.left, r.top};
    }
    return 0;
  }
  case WM_MENUCHAR:
    return SendMessageA(GetParent(client), m, wp, lp);
  case WM_CLOSE:
    SendMessageA(client, WM_MDIDESTROY, (WPARAM)h, 0);
    return 0;
  case WM_SETFOCUS:
    if (ci->active != h)
      child_activate(ci, h);
    break;
  case WM_CHILDACTIVATE:
    if (!ci->switching && IsWindowEnabled(h))
      child_activate(ci, h);
    return 0;
  case WM_SYSCOMMAND:
    switch (wp & 0xfff0u) {
    case SC_MOVE:
      if (ci->maximized == h)
        return 0;
      break;
    case SC_MAXIMIZE:
      if (ci->maximized == h)
        return SendMessageA(GetParent(client), m, wp, lp);
      break;
    case SC_NEXTWINDOW:
      SendMessageA(client, WM_MDINEXT, (WPARAM)ci->active, 0);
      return 0;
    case SC_PREVWINDOW:
      SendMessageA(client, WM_MDINEXT, (WPARAM)ci->active, 1);
      return 0;
    }
    break;
  case WM_SHOWWINDOW:
  case WM_MOVE:
    if (!ci->maximized)
      post_scroll(ci, 3 + 1);
    break;
  case WM_SIZE:
    /* The one place a child enters or leaves the maximized state. */
    /* fx-winpos review, finding 1: every menu, frame and title change below
     * may reach the frame's procedure, which may destroy the client: the
     * record is looked up again after each. */
    if (ci->maximized == h && wp != SIZE_MAXIMIZED)
      leave_maximized(ci, h);
    ci = mdi_of(client);
    if (ci && wp == SIZE_MAXIMIZED && ci->maximized != h) {
      HWND old = ci->maximized;
      if (old) {
        /* MDI review, finding 1: the previous child's procedure may destroy
         * the client (and so this record) in WM_SETREDRAW. */
        SendMessageA(old, WM_SETREDRAW, 0, 0);
        if (!(ci = mdi_of(client)))
          break;
        restore_menu(ci, old);
        ShowWindow(old, 4 /* SW_SHOWNOACTIVATE */);
        if (IsWindow(old))
          SendMessageA(old, WM_SETREDRAW, 1, 0);
      }
      if ((ci = mdi_of(client))) {
        ci->maximized = h;
        augment_menu(ci, h);
        if ((ci = mdi_of(client)))
          frame_text(ci, 0);
        ci = mdi_of(client);
      }
    }
    if (ci && wp == SIZE_MINIMIZED && ci->active == h) {
      /* the active child minimized: the next one that is not takes over */
      HWND to = neighbour(ci, h, 1, WS_MINIMIZE);
      SendMessageA(to ? to : h, WM_CHILDACTIVATE, 0, 0);
    }
    if ((ci = mdi_of(client)))
      post_scroll(ci, 3 + 1);
    break;
  case WM_NEXTMENU: {
    MDINEXTMENU *next = (MDINEXTMENU *)lp;
    HWND frame = GetParent(client);
    if (next) {
      if (wp == VK_LEFT)
        next->hmenuNext = GetSystemMenu(frame, 0);
      if (wp == VK_RIGHT)
        next->hmenuNext = GetMenu(frame);
      next->hwndNext = frame;
    }
    return 0;
  }
  case WM_SYSCHAR:
    if (wp == '-') { /* Alt+Hyphen: this child's window menu */
      SendMessageA(h, WM_SYSCOMMAND, SC_KEYMENU, '-');
      return 0;
    }
    break;
  case WM_DESTROY:
    refresh_menu(ci); /* it leaves the window menu */
    break;
  }
  return DefWindowProcA(h, m, wp, lp);
}
HWND W32API CreateMDIWindowA(const char *klass, const char *title, DWORD style, int x, int y,
                             int cx, int cy, HWND parent, HINSTANCE instance, LPARAM lp) {
  U32_GUARD;
  return CreateWindowExA(WS_EX_MDICHILD, klass, title, style, x, y, cx, cy, parent, 0, instance,
                         (void *)lp);
}
/* TranslateMDISysAccel: with Ctrl down and Alt up, F4 closes the active
 * child (when it can close), F6 or Tab activates the next child and with
 * Shift the previous one; the command goes to the active child as
 * WM_SYSCOMMAND with the key in lParam. The child's window menu labels
 * SC_NEXTWINDOW with Ctrl+F6, so Ctrl+F6 is "Next" (Wine maps it to
 * SC_PREVWINDOW; see docs/design/win32-mdi.md). */
BOOL W32API TranslateMDISysAccel(HWND client, MSG *msg) {
  U32_GUARD;
  if (!msg || (msg->message != WM_KEYDOWN && msg->message != WM_SYSKEYDOWN))
    return 0;
  struct mdi *ci = mdi_of(client);
  if (!ci || !ci->active || !IsWindowEnabled(ci->active))
    return 0;
  if (!(GetKeyState(VK_CONTROL) & 0x8000) || (GetKeyState(VK_MENU) & 0x8000))
    return 0;
  WPARAM command;
  switch (msg->wParam) {
  case VK_F6:
  case VK_TAB:
    command = (GetKeyState(VK_SHIFT) & 0x8000) ? SC_PREVWINDOW : SC_NEXTWINDOW;
    break;
  case VK_F4:
  case 2: /* VK_RBUTTON */
    if (!close_enabled(ci->active))
      return 0;
    command = SC_CLOSE;
    break;
  default:
    return 0;
  }
  SendMessageA(ci->active, WM_SYSCOMMAND, command, (LPARAM)msg->wParam);
  return 1;
}

/* ---- Unicode entry points (the ANSI core converts, as DefWindowProcW) ----- */
struct frame_call {
  HWND client;
};
static LRESULT frame_ansi(void *context, HWND h, UINT m, WPARAM wp, LPARAM lp) {
  return DefFrameProcA(h, ((struct frame_call *)context)->client, m, wp, lp);
}
LRESULT W32API DefFrameProcW(HWND h, HWND client, UINT m, WPARAM wp, LPARAM lp) {
  U32_GUARD;
  struct frame_call call = {client};
  return u32_convert(0, frame_ansi, &call, h, m, wp, lp);
}
static LRESULT child_ansi(void *unused, HWND h, UINT m, WPARAM wp, LPARAM lp) {
  (void)unused;
  return DefMDIChildProcA(h, m, wp, lp);
}
LRESULT W32API DefMDIChildProcW(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  U32_GUARD;
  return u32_convert(0, child_ansi, 0, h, m, wp, lp);
}
HWND W32API CreateMDIWindowW(const WCHAR *klass, const WCHAR *title, DWORD style, int x, int y,
                             int cx, int cy, HWND parent, HINSTANCE instance, LPARAM lp) {
  U32_GUARD;
  return CreateWindowExW(WS_EX_MDICHILD, klass, title, style, x, y, cx, cy, parent, 0, instance,
                         (void *)lp);
}

/* ---- CreateWindowEx and DestroyWindow hooks ------------------------------- */
/* An MDI child (WS_EX_MDICHILD) needs an MDI client as parent. Its
 * WM_NCCREATE/WM_CREATE lpCreateParams is an MDICREATESTRUCT with the
 * values as given; it gets the MDI child styles (all styles with
 * MDIS_ALLCHILDSTYLES, never WS_POPUP), the identifier after the last
 * child and the default place for CW_USEDEFAULT; a visible child restores
 * a maximized one first (Wine 10.0 user32/win.c WIN_CreateWindowEx;
 * Microsoft Learn, WM_MDICREATE and MDICREATESTRUCT). */
BOOL u32_mdi_prepare(struct u32_mdi_create *m, HWND client, DWORD *style, int *x, int *y,
                     int *cx, int *cy, HANDLE *id, void **param, const char *klass,
                     const char *title, HINSTANCE instance) {
  struct mdi *ci = mdi_of(client);
  struct u32_window *cw = u32_window(client);
  if (!ci || !cw)
    return u32_fail(87);
  m->client = client;
  m->cs = (MDICREATESTRUCTA){klass, title, instance, *x, *y, *cx, *cy, *style, (LPARAM)*param};
  *param = &m->cs;
  if (cw->style & MDIS_ALLCHILDSTYLES) {
    if (*style & WS_POPUP)
      return u32_fail(87);
    *style |= WS_CHILD | WS_CLIPSIBLINGS;
  } else {
    *style &= ~WS_POPUP;
    *style |= WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | WS_CLIPCHILDREN | WS_CAPTION |
              WS_SYSMENU | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX;
  }
  HWND top = GetWindow(client, 5 /* GW_CHILD */);
  if (top && (*style & WS_VISIBLE) && IsZoomed(top)) {
    if (*style & WS_MAXIMIZE)
      SendMessageA(top, WM_SETREDRAW, 0, 0);
    ShowWindow(top, 1 /* SW_SHOWNORMAL */);
    if ((*style & WS_MAXIMIZE) && IsWindow(top))
      SendMessageA(top, WM_SETREDRAW, 1, 0);
    if (!(ci = mdi_of(client)))
      return u32_fail(1400);
  }
  POINT pos[2];
  default_position(client, ci->created, pos, 0);
  *id = (HANDLE)(uintptr_t)(ci->first + ci->count);
  if (CW_DEFAULT(*x)) {
    *x = pos[0].x;
    *y = pos[0].y;
  }
  if (CW_DEFAULT(*cx) || !*cx)
    *cx = pos[1].x;
  if (CW_DEFAULT(*cy) || !*cy)
    *cy = pos[1].y;
  return 1;
}
/* A visible new child joins the window menu and is activated (SetWindowPos
 * without SWP_NOACTIVATE: WM_CHILDACTIVATE), as CreateWindowEx does on
 * Windows. */
void u32_mdi_created(HWND child, HWND client) {
  if (!mdi_of(client))
    return;
  SendMessageA(client, WM_MDIREFRESHMENU, 0, 0);
  if (IsWindow(child))
    SetWindowPos(child, HWND_TOP, 0, 0, 0, 0, SWP_SHOWWINDOW | SWP_NOMOVE | SWP_NOSIZE);
}
/* Window teardown (u32_classic_destroy): an MDI client's record goes, and
 * a child that leaves without its WM_PARENTNOTIFY (thread or process exit)
 * leaves its client's list. */
void u32_mdi_destroyed(HWND h) {
  struct u32_window *w = u32_window(h);
  if (!w)
    return;
  if (w->mdi) {
    u32_free(w->mdi);
    w->mdi = 0;
    return;
  }
  HWND client = w->parent;
  struct mdi *ci = mdi_of(client);
  if (!ci)
    return;
  if (ci->maximized == h) {
    ci->maximized = 0;
    if (!u32_exiting) {
      restore_menu(ci, h);
      if (!(ci = mdi_of(client)))
        return;
    }
  }
  if (ci->active == h)
    ci->active = 0;
  unlist(ci, h);
}
