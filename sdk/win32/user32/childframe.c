/* fx-mdi (WM-15): the frame of child windows with a caption, which MDI
 * children are. A top-level frame is drawn and tracked by the desktop; a
 * child's frame lives in its parent's surface, so USER draws it in the
 * Windows 98 classic look (sizing border, caption with the window icon,
 * title and buttons), hit-tests it, tracks its caption buttons, moves and
 * sizes the window interactively (within its WM_GETMINMAXINFO tracking
 * sizes) and gives a minimized child its slot (windows.c min_maximize
 * places minimized and maximized windows, fx-winpos).
 * References: Microsoft Learn, "Window Features" (non-client area),
 * WM_NCHITTEST, WM_SYSCOMMAND (SC_MOVE, SC_SIZE and the low four bits),
 * WM_GETMINMAXINFO, WM_ENTERSIZEMOVE, WM_EXITSIZEMOVE, WM_MOVING,
 * WM_SIZING and ShowWindow; Wine 10.0 dlls/win32u/defwnd.c
 * (handle_nc_lbutton_down, sys_command_size_move, track_min_max_box) and
 * dlls/win32u/window.c (window_min_maximize, get_min_max_info), read for
 * the behaviour; this file is original.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "classic.h"
#define WM_SIZING 0x214u
#define WM_MOVING 0x216u
#define IDI_APPLICATION ((const char *)(uintptr_t)32512u)

/* ---- geometry ---------------------------------------------------------- */
static BOOL child(const struct u32_window *w) {
  return w && (w->style & (WS_CHILD | WS_POPUP)) == WS_CHILD;
}
/* The border drawn around a child (u32_frame without the client edges). */
static int frame_width(const struct u32_window *w) {
  if (w->style & WS_THICKFRAME)
    return U32_CHILD_FRAME;
  return w->style & (WS_BORDER | WS_DLGFRAME) ? 1 : 0;
}
struct buttons {
  RECT close, max, min;
  BOOL close_on, max_on, min_on;
};
/* Caption buttons in the caption bar BAR (window coordinates, the line
 * under the bar excluded): Close on the right after a two-pixel gap, then
 * Maximize/Restore and Minimize/Restore side by side, 16 x 14 pixels as in
 * Windows 98. Without WS_SYSMENU a caption has no buttons. */
static void caption_buttons(const struct u32_window *w, RECT bar, struct buttons *b) {
  w32_fill(b, 0, sizeof(*b));
  if (!(w->style & WS_SYSMENU))
    return;
  int height = bar.bottom - bar.top - 3, width = height + 2;
  int top = bar.top + 2, right = bar.right - 2;
  b->close = (RECT){right - width, top, right, top + height};
  b->close_on = 1;
  if (!(w->style & (WS_MINIMIZEBOX | WS_MAXIMIZEBOX)))
    return;
  right = b->close.left - 2;
  b->max = (RECT){right - width, top, right, top + height};
  b->min = (RECT){b->max.left - width, top, b->max.left, top + height};
  b->max_on = b->min_on = 1;
}
static RECT caption_bar(const struct u32_window *w) {
  int f = frame_width(w);
  return (RECT){f, f, w->rect.right - w->rect.left - f, f + U32_CHILD_CAPTION - 1};
}
static BOOL close_enabled(struct u32_window *w) {
  if (w->cls && (w->cls->c.style & 0x200u)) /* CS_NOCLOSE */
    return 0;
  UINT state = w->system_menu ? GetMenuState(w->system_menu, SC_CLOSE, MF_BYCOMMAND) : 0;
  return state == (UINT)-1 || !(state & (MF_GRAYED | MF_DISABLED));
}
/* The command of a caption button and whether it can be used. */
static UINT button_command(struct u32_window *w, UINT hit, BOOL *enabled) {
  *enabled = 1;
  if (hit == HTCLOSE) {
    *enabled = close_enabled(w);
    return SC_CLOSE;
  }
  if (hit == HTMINBUTTON) {
    if (w->style & WS_MINIMIZE)
      return SC_RESTORE;
    *enabled = !!(w->style & WS_MINIMIZEBOX);
    return SC_MINIMIZE;
  }
  if (w->style & WS_MAXIMIZE)
    return SC_RESTORE;
  *enabled = !!(w->style & WS_MAXIMIZEBOX);
  return SC_MAXIMIZE;
}

/* ---- painting ------------------------------------------------------------ */
HWND u32_move_size_window; /* fx-gap61 w32r4: the window in a move/size loop */
static HWND pressed_window;
static UINT pressed_hit;
static BOOL pressed_in;
static HFONT caption_font(void) {
  static HFONT font;
  const struct u32_graphics *g = u32_graphics();
  if (!font && g && g->font_indirect) {
    struct u32_logfont lf = {0};
    lf.height = -11;
    lf.weight = 700;
    lf.charset = 1;
    u32_strcpy(lf.face, sizeof(lf.face), "MS Sans Serif");
    font = (HFONT)(uintptr_t)g->font_indirect(&lf);
  }
  return font;
}
/* The small icon a caption and an MDI menu bar show: WM_SETICON's small
 * icon, the class's small icon, the big ones, then the system's
 * application icon (Microsoft Learn, WM_GETICON and HBMMENU_SYSTEM). */
HICON u32_window_small_icon(struct u32_window *w) {
  HICON icon = w->icon_small ? w->icon_small : w->cls->c.hIconSm;
  if (!icon)
    icon = w->icon_big ? w->icon_big : w->cls->c.hIcon;
  return icon ? icon : LoadIconA(0, IDI_APPLICATION);
}
static void draw_button(HDC dc, RECT r, UINT glyph, BOOL pressed, BOOL enabled) {
  DrawFrameControl(dc, &r, DFC_CAPTION,
                   glyph | (pressed ? DFCS_PUSHED : 0) | (enabled ? 0 : DFCS_INACTIVE));
}
/* The caption band of W at the top of INSIDE (window coordinates, inside
 * the border): the active or inactive caption colours of the last
 * WM_NCACTIVATE with the Windows 98 gradient, the small icon when the window
 * has a system menu, the title and the buttons; a one-pixel line in the
 * button face colour under it. */
void u32_child_caption(struct u32_window *w, HDC dc, RECT inside) {
  RECT bar = {inside.left, inside.top, inside.right, inside.top + U32_CHILD_CAPTION - 1};
  BOOL active = w->nc_active;
  DWORD from = GetSysColor(active ? COLOR_ACTIVECAPTION : COLOR_INACTIVECAPTION),
        to = GetSysColor(active ? 27 : 28); /* COLOR_GRADIENT(IN)ACTIVECAPTION */
  int width = bar.right - bar.left;
  for (int k = 0, strips = width > 0 ? 16 : 0; k < strips; k++) {
    RECT strip = {bar.left + width * k / strips, bar.top,
                  bar.left + width * (k + 1) / strips, bar.bottom};
    DWORD c = 0;
    for (int shift = 0; shift < 24; shift += 8) {
      int a = (from >> shift) & 255, b = (to >> shift) & 255;
      c |= (DWORD)(a + (b - a) * k / (strips > 1 ? strips - 1 : 1)) << shift;
    }
    u32_color_rect(dc, strip, c);
  }
  u32_color_rect(dc, (RECT){inside.left, bar.bottom, inside.right, inside.top + U32_CHILD_CAPTION},
                 GetSysColor(COLOR_BTNFACE));
  int x = bar.left + 2;
  if (w->style & WS_SYSMENU) {
    DrawIconEx(dc, bar.left + 1, bar.top, u32_window_small_icon(w), 16, 16, 0, 0, 3 /* DI_NORMAL */);
    x = bar.left + 20;
  }
  struct buttons b;
  caption_buttons(w, bar, &b);
  BOOL enabled;
  if (b.close_on) {
    button_command(w, HTCLOSE, &enabled);
    draw_button(dc, b.close, DFCS_CAPTIONCLOSE,
                pressed_window == w->handle && pressed_hit == HTCLOSE && pressed_in, enabled);
  }
  if (b.max_on) {
    button_command(w, HTMAXBUTTON, &enabled);
    draw_button(dc, b.max, w->style & WS_MAXIMIZE ? DFCS_CAPTIONRESTORE : DFCS_CAPTIONMAX,
                pressed_window == w->handle && pressed_hit == HTMAXBUTTON && pressed_in, enabled);
    button_command(w, HTMINBUTTON, &enabled);
    draw_button(dc, b.min, w->style & WS_MINIMIZE ? DFCS_CAPTIONRESTORE : DFCS_CAPTIONMIN,
                pressed_window == w->handle && pressed_hit == HTMINBUTTON && pressed_in, enabled);
  }
  RECT text = {x, bar.top, (b.max_on ? b.min.left : b.close_on ? b.close.left : bar.right) - 2,
               bar.bottom};
  if (text.right > text.left)
    u32_label(dc, text, w->title, caption_font(),
              GetSysColor(active ? COLOR_CAPTIONTEXT : 19 /* COLOR_INACTIVECAPTIONTEXT */),
              0x8824u /* DT_END_ELLIPSIS | DT_NOPREFIX | DT_SINGLELINE | DT_VCENTER */);
}

/* ---- hit testing ---------------------------------------------------------- */
/* The non-client part of child W under SCREEN that a child's own frame
 * adds (the sizing border, corners within a caption height of the end,
 * the caption, its icon and buttons), or 0. A minimized child is all
 * caption; a minimized or maximized child cannot be sized. */
UINT u32_child_hit(struct u32_window *w, POINT screen) {
  if (!child(w))
    return 0;
  RECT whole;
  GetWindowRect(w->handle, &whole);
  if (!PtInRect(&whole, screen))
    return 0;
  POINT p = {screen.x - whole.left, screen.y - whole.top};
  int width = whole.right - whole.left, height = whole.bottom - whole.top,
      f = frame_width(w);
  if ((w->style & WS_THICKFRAME) && !(w->style & (WS_MINIMIZE | WS_MAXIMIZE)) &&
      (p.x < f || p.y < f || p.x >= width - f || p.y >= height - f)) {
    int grip = U32_CHILD_CAPTION + f;
    BOOL left = p.x < grip, right = p.x >= width - grip, top = p.y < grip,
         bottom = p.y >= height - grip;
    if (p.y < f)
      return left ? HTTOPLEFT : right ? HTTOPRIGHT : HTTOP;
    if (p.y >= height - f)
      return left ? HTBOTTOMLEFT : right ? HTBOTTOMRIGHT : HTBOTTOM;
    if (p.x < f)
      return top ? HTTOPLEFT : bottom ? HTBOTTOMLEFT : HTLEFT;
    return top ? HTTOPRIGHT : bottom ? HTBOTTOMRIGHT : HTRIGHT;
  }
  if ((w->style & WS_CAPTION) != WS_CAPTION)
    return 0;
  RECT bar = caption_bar(w), band = bar;
  band.bottom++;
  if (PtInRect(&band, p)) {
    struct buttons b;
    caption_buttons(w, bar, &b);
    if (b.close_on && PtInRect(&b.close, p))
      return HTCLOSE;
    if (b.max_on && PtInRect(&b.max, p))
      return HTMAXBUTTON;
    if (b.min_on && PtInRect(&b.min, p))
      return HTMINBUTTON;
    if ((w->style & WS_SYSMENU) && p.x < bar.left + 18)
      return HTSYSMENU;
    return HTCAPTION;
  }
  return w->style & WS_MINIMIZE ? HTCAPTION : 0;
}

/* ---- caption buttons and mouse ------------------------------------------- */
/* A pressed caption button stays down while the pointer is over it and
 * acts only when released there (Wine 10.0 win32u/defwnd.c
 * track_min_max_box). The loop reads the pointer from each message, so it
 * also takes the motion and release queued before the capture. */
static BOOL press(HWND h, UINT hit) {
  pressed_window = h;
  pressed_hit = hit;
  pressed_in = 1;
  u32_paint_frame(h);
  SetCapture(h);
  BOOL result = 0;
  MSG msg;
  for (UINT guard = 0; guard < 1000000; guard++) {
    BOOL got = GetMessageA(&msg, 0, 0, 0);
    if ((int)got <= 0) {
      if (!got)
        PostQuitMessage((int)msg.wParam);
      break;
    }
    struct u32_window *w = u32_window(h);
    if (!w)
      break;
    UINT m = msg.message;
    if (m == WM_MOUSEMOVE || m == WM_NCMOUSEMOVE) {
      BOOL in = u32_child_hit(w, msg.pt) == hit;
      if (in != pressed_in) {
        pressed_in = in;
        u32_paint_frame(h);
      }
      continue;
    }
    if (m == WM_LBUTTONUP || m == WM_NCLBUTTONUP) {
      result = u32_child_hit(w, msg.pt) == hit;
      break;
    }
    if (m == WM_KEYDOWN && msg.wParam == VK_ESCAPE)
      break;
    if ((m >= WM_KEYDOWN && m <= 0x109u) || (m >= WM_MOUSEMOVE && m <= 0x20du) ||
        (m >= WM_NCMOUSEMOVE && m <= 0xadu))
      continue;
    if (GetCapture() != h)
      break;
    TranslateMessage(&msg);
    DispatchMessageA(&msg);
  }
  if (GetCapture() == h)
    ReleaseCapture();
  pressed_window = 0;
  pressed_hit = 0;
  if (IsWindow(h))
    u32_paint_frame(h);
  return result;
}
/* DefWindowProc's non-client mouse of a child window: a press on the
 * caption moves (SC_MOVE | HTCAPTION), on a border sizes (SC_SIZE with the
 * WMSZ_ edge), on the icon opens the system menu (SC_MOUSEMENU |
 * HTSYSMENU); a caption button acts when released over it; a double click
 * on the caption maximizes or restores and on the icon closes; a right
 * click on the caption or the icon opens the system menu there. */
LRESULT u32_child_nc_mouse(HWND h, UINT m, WPARAM wp, LPARAM lp, BOOL *handled) {
  struct u32_window *w = u32_window(h);
  *handled = 0;
  if (!child(w))
    return 0;
  POINT p = {(int16_t)lp, (int16_t)(lp >> 16)};
  BOOL down = m == WM_NCLBUTTONDOWN, twice = m == WM_NCLBUTTONDBLCLK;
  switch (wp) {
  case HTCAPTION:
  case HTSYSMENU:
    *handled = 1;
    if (m == WM_NCRBUTTONUP) {
      if (w->style & WS_SYSMENU)
        u32_menu_system(h, &p);
    } else if (wp == HTSYSMENU && down)
      SendMessageA(h, WM_SYSCOMMAND, SC_MOUSEMENU + HTSYSMENU, lp);
    else if (wp == HTSYSMENU && twice) {
      if (close_enabled(w))
        SendMessageA(h, WM_SYSCOMMAND, SC_CLOSE, lp);
    } else if (down)
      SendMessageA(h, WM_SYSCOMMAND, SC_MOVE + HTCAPTION, lp);
    else if (twice) {
      if (w->style & (WS_MINIMIZE | WS_MAXIMIZE))
        SendMessageA(h, WM_SYSCOMMAND, SC_RESTORE, lp);
      else if (w->style & WS_MAXIMIZEBOX)
        SendMessageA(h, WM_SYSCOMMAND, SC_MAXIMIZE, lp);
    }
    return 0;
  case HTMINBUTTON:
  case HTMAXBUTTON:
  case HTCLOSE: {
    if (!down && !twice)
      return 0;
    *handled = 1;
    BOOL enabled;
    UINT command = button_command(w, (UINT)wp, &enabled);
    if (enabled && press(h, (UINT)wp) && IsWindow(h))
      SendMessageA(h, WM_SYSCOMMAND, command, lp);
    return 0;
  }
  default:
    if (wp >= HTLEFT && wp <= HTBOTTOMRIGHT && down) {
      *handled = 1;
      SendMessageA(h, WM_SYSCOMMAND, SC_SIZE + (wp - HTLEFT + 1), lp);
    }
    return 0;
  }
}

/* ---- interactive move and size -------------------------------------------- */
/* fx-winpos: the tracking sizes come from WM_GETMINMAXINFO (u32_minmax). */
static MINMAXINFO limits(struct u32_window *w) {
  MINMAXINFO mmi;
  u32_minmax(w, &mmi, 0);
  return mmi;
}
/* START moved by (DX, DY), or its EDGE (WMSZ_LEFT 1 ... WMSZ_BOTTOMRIGHT 8)
 * dragged, within the track sizes. */
static RECT proposed(RECT start, int dx, int dy, UINT edge, const MINMAXINFO *mmi) {
  RECT r = start;
  if (!edge) {
    OffsetRect(&r, dx, dy);
    return r;
  }
  BOOL left = edge == 1 || edge == 4 || edge == 7, right = edge == 2 || edge == 5 || edge == 8,
       top = edge >= 3 && edge <= 5, bottom = edge >= 6;
  if (left)
    r.left += dx;
  if (right)
    r.right += dx;
  if (top)
    r.top += dy;
  if (bottom)
    r.bottom += dy;
  int min_x = mmi->ptMinTrackSize.x, min_y = mmi->ptMinTrackSize.y,
      max_x = mmi->ptMaxTrackSize.x > 0 ? mmi->ptMaxTrackSize.x : 2048,
      max_y = mmi->ptMaxTrackSize.y > 0 ? mmi->ptMaxTrackSize.y : 2048;
  if (max_x > 2048)
    max_x = 2048;
  if (max_y > 2048)
    max_y = 2048;
  int width = r.right - r.left, height = r.bottom - r.top;
  int fix_x = width < min_x ? min_x : width > max_x ? max_x : width,
      fix_y = height < min_y ? min_y : height > max_y ? max_y : height;
  if (left)
    r.left = r.right - fix_x;
  else
    r.right = r.left + fix_x;
  if (top)
    r.top = r.bottom - fix_y;
  else
    r.bottom = r.top + fix_y;
  return r;
}
/* WM_MOVING/WM_SIZING lets the program adjust the proposed rectangle
 * in screen coordinates; retain it in parent client coordinates. */
static RECT track_proposal(HWND h, RECT r, UINT edge, BOOL size) {
  struct u32_window *w = u32_window(h);
  if (!w)
    return r;
  POINT o = u32_origin(u32_window(w->parent));
  OffsetRect(&r, o.x, o.y);
  SendMessageA(h, size ? WM_SIZING : WM_MOVING, size ? edge : 0, (LPARAM)&r);
  OffsetRect(&r, -o.x, -o.y);
  return r;
}
static void track_place(HWND h, RECT r, BOOL size) {
  if (IsWindow(h))
    SetWindowPos(h, 0, r.left, r.top, r.right - r.left, r.bottom - r.top,
                 SWP_NOZORDER | SWP_NOACTIVATE | (size ? 0 : SWP_NOSIZE));
}
/* A band DC intentionally includes the parent's children: the tracking
 * outline must remain visible over their captions and client contents. */
static void track_outline(HWND parent, RECT r) {
  struct u32_window *w = u32_window(parent), *root;
  if (!w)
    return;
  RECT client;
  GetClientRect(parent, &client);
  RECT window;
  GetWindowRect(parent, &window);
  /* A child's band DC starts at its window origin, including client edges.
   * A root band's origin is the surface (below its desktop-owned frame). */
  POINT co = u32_origin(w), bo = w == u32_root(w) ? u32_surface_origin(w)
                                                : (POINT){window.left, window.top};
  OffsetRect(&client, co.x - bo.x, co.y - bo.y);
  OffsetRect(&r, co.x - bo.x, co.y - bo.y);
  HDC dc = u32_band_dc(w, client, &root);
  if (dc) {
    DrawFocusRect(dc, &r);
    u32_band_release(root, dc);
  }
}
/* GetMessage/PeekMessage may dispatch sent messages while the outline is
 * visible. Hide it across window procedures (including hooks and nested
 * sends), then redraw over their new pixels. Each owning thread keeps its
 * own stack record so a callback can enter a nested move/size loop. */
struct u32_child_outline {
  HWND child, parent;
  RECT rect;
  BOOL visible;
};
static void outline_visible(struct u32_child_outline *o, BOOL visible) {
  if (o->visible != visible) {
    o->visible = visible;
    if(o->parent)track_outline(o->parent, o->rect);
    else {
      struct u32_window *w=u32_window(o->child);
      if(w && w->wire) {
        uint8_t b[20];desk_put32(b,visible);desk_put32(b+4,o->rect.left);desk_put32(b+8,o->rect.top);
        desk_put32(b+12,o->rect.right-o->rect.left);desk_put32(b+16,o->rect.bottom-o->rect.top);
        u32_wire(w,DESK_V3_TRACK_OUTLINE,b,sizeof(b),-1);
      }
    }
  }
}
struct u32_child_outline *u32_child_outline_suspend(void) {
  struct u32_thread *t = u32_existing_thread(u32_tid());
  struct u32_child_outline *o = t ? t->child_outline : 0;
  if (!o || !o->visible || !o->parent)
    return 0;
  outline_visible(o, 0);
  return o;
}
void u32_child_outline_resume(struct u32_child_outline **saved) {
  struct u32_child_outline *o = *saved;
  if (o && IsWindow(o->child) && IsWindow(o->parent) && GetCapture() == o->child)
    outline_visible(o, 1);
}
/* DefWindowProc SC_MOVE and SC_SIZE of a child window, following the
 * SPI_GETDRAGFULLWINDOWS preference. From the mouse (SC_MOVE | HTCAPTION,
 * SC_SIZE | WMSZ_x with the pointer in lParam) the window follows the pointer, held inside the
 * parent's client area, until the button is released; from the keyboard
 * (the system menu) the arrow keys move it by 8 pixels or pick the edge to
 * size, Enter or a click accept, and Esc puts the window back. A maximized
 * window does not move or size, a minimized one does not size. */
void u32_child_track(HWND h, UINT command, LPARAM lp) {
  struct u32_window *w = u32_window(h);
  if (!w || (w->style & WS_MAXIMIZE))
    return;
  BOOL size = (command & 0xfff0u) == SC_SIZE;
  UINT low = command & 0x0fu, edge = size ? low : 0;
  BOOL mouse = size ? edge >= 1 && edge <= 8 : low == HTCAPTION;
  if (size && ((w->style & WS_MINIMIZE) || !(w->style & WS_THICKFRAME)))
    return;
  MINMAXINFO mmi = limits(w);
  if (!(w = u32_window(h)))
    return;
  struct u32_thread *thread = u32_thread();
  if (!thread)
    return;
  HWND parent = child(w) ? w->parent : 0;
  RECT start = w->rect, pending = start, area;
  if (!child(w)) { GetWindowRect(h,&start); pending=start; }
  BOOL full = 1, changed = 0, accept = 0;
  SystemParametersInfoA(38 /* SPI_GETDRAGFULLWINDOWS */, 0, &full, 0);
  if (child(w)) GetClientRect(w->parent, &area);
  else SystemParametersInfoA(48 /* SPI_GETWORKAREA */,0,&area,0);
  POINT po = child(w) ? u32_origin(u32_window(w->parent)) : (POINT){0,0};
  OffsetRect(&area, po.x, po.y);
  /* fx-w32resize: a pointer loop starts where the message that started it
   * was (Wine 10.0 defwnd.c sys_command_size_move: the thread's message_pos,
   * not lParam). A program that drags a window without a caption sends
   * WM_NCLBUTTONDOWN(HTCAPTION) or WM_SYSCOMMAND(SC_MOVE | HTCAPTION) with
   * lParam 0 from its WM_LBUTTONDOWN; that press's position is the anchor. */
  (void)lp;
  POINT anchor;
  if (mouse) {
    DWORD at = GetMessagePos();
    anchor = (POINT){(int16_t)(at & 0xffff), (int16_t)(at >> 16)};
  } else
    GetCursorPos(&anchor);
  int kx = 0, ky = 0;
  /* Wine: "repaint the window before moving it around". */
  RedrawWindow(h, 0, 0, 0x100 /* RDW_UPDATENOW */ | 0x80 /* RDW_ALLCHILDREN */);
  if (!IsWindow(h))
    return;
  SendMessageA(h, WM_ENTERSIZEMOVE, 0, 0);
  if (!IsWindow(h))
    return;
  SetCapture(h);
  struct u32_child_outline outline = {.child = h, .parent = parent};
  struct u32_child_outline *previous = thread->child_outline;
  thread->child_outline = &outline;
  HWND outer_move_size = u32_move_size_window;
  u32_move_size_window = h; /* fx-gap61 w32r4: GetGUIThreadInfo hwndMoveSize */
  MSG msg;
  for (UINT guard = 0; guard < 1000000; guard++) {
    if (!IsWindow(h) || GetCapture() != h)
      break;
    outline.rect = pending;
    if (!full && changed)
      outline_visible(&outline, 1);
    BOOL got = GetMessageA(&msg, 0, 0, 0);
    outline_visible(&outline, 0);
    if ((int)got <= 0) {
      if (!got)
        PostQuitMessage((int)msg.wParam);
      break;
    }
    if (!IsWindow(h) || GetCapture() != h)
      break;
    UINT m = msg.message;
    if (m == 0x1fu /* WM_CANCELMODE */ && msg.hwnd == h)
      break;
    if (m == WM_MOUSEMOVE || m == WM_NCMOUSEMOVE) {
      POINT at = msg.pt;
      if (at.x < area.left)
        at.x = area.left;
      if (at.x >= area.right)
        at.x = area.right - 1;
      if (at.y < area.top)
        at.y = area.top;
      if (at.y >= area.bottom)
        at.y = area.bottom - 1;
      if(size && !edge) {
        if(at.x<start.left)at.x=start.left;
        if(at.x>=start.right)at.x=start.right-1;
        if(at.y<start.top)at.y=start.top;
        if(at.y>=start.bottom)at.y=start.bottom-1;
        LRESULT hit=SendMessageA(h,WM_NCHITTEST,0,(LPARAM)((uint16_t)at.x | ((UINT)(uint16_t)at.y<<16)));
        if(hit>=HTLEFT && hit<=HTBOTTOMRIGHT) {
          edge=(UINT)(hit-HTLEFT+1);anchor=at;kx=ky=0;
          SetCursorPos(at.x,at.y);
          SendMessageA(h,WM_SETCURSOR,(WPARAM)h,(LPARAM)(hit | (WM_MOUSEMOVE<<16)));
        }
        continue;
      }
      if (!size || edge) {
        pending = track_proposal(h, proposed(start, at.x - anchor.x, at.y - anchor.y, edge, &mmi), edge, size);
        changed = 1;
        if (full)
          track_place(h, pending, size);
      }
      continue;
    }
    if (m == WM_LBUTTONUP || m == WM_NCLBUTTONUP) {
      if (mouse) {
        accept = 1;
        break;
      }
      continue;
    }
    if (m == WM_LBUTTONDOWN || m == WM_NCLBUTTONDOWN || m == WM_RBUTTONDOWN) {
      if (!mouse) {
        accept = 1;
        break;
      }
      continue;
    }
    if (m == WM_KEYDOWN || m == WM_SYSKEYDOWN) {
      UINT vk = (UINT)msg.wParam;
      if (vk == VK_ESCAPE)
        break;
      if (vk == VK_RETURN) {
        accept = 1;
        break;
      }
      if (vk >= VK_LEFT && vk <= VK_DOWN) {
        if (size && !edge) {
          edge = vk == VK_LEFT ? 1 : vk == VK_RIGHT ? 2 : vk == VK_UP ? 3 : 6;
          anchor=(POINT){(start.left+start.right)/2,(start.top+start.bottom)/2};
          if(edge==1)anchor.x=start.left+GetSystemMetrics(32)/2;
          if(edge==2)anchor.x=start.right-GetSystemMetrics(32)/2;
          if(edge==3)anchor.y=start.top+GetSystemMetrics(33)/2;
          if(edge==6)anchor.y=start.bottom-GetSystemMetrics(33)/2;
          SetCursorPos(anchor.x,anchor.y);
          SendMessageA(h,WM_SETCURSOR,(WPARAM)h,(LPARAM)((edge+HTLEFT-1) | (WM_MOUSEMOVE<<16)));
          continue;
        }
        kx += vk == VK_LEFT ? -8 : vk == VK_RIGHT ? 8 : 0;
        ky += vk == VK_UP ? -8 : vk == VK_DOWN ? 8 : 0;
        pending = track_proposal(h, proposed(start, kx, ky, edge, &mmi), edge, size);
        changed = 1;
        if (full)
          track_place(h, pending, size);
      }
      continue;
    }
    if ((m >= WM_KEYDOWN && m <= 0x109u) || (m >= WM_MOUSEMOVE && m <= 0x20du) ||
        (m >= WM_NCMOUSEMOVE && m <= 0xadu))
      continue;
    if (GetCapture() != h)
      break;
    TranslateMessage(&msg);
    DispatchMessageA(&msg);
  }
  thread->child_outline = previous;
  u32_move_size_window = outer_move_size;
  if (GetCapture() == h)
    ReleaseCapture();
  /* fx-w32resize: Wine 10.0 sys_command_size_move's end: WH_CBT
   * HCBT_MOVESIZE (a hook that answers nonzero keeps the window where the
   * loop left it), WM_EXITSIZEMOVE, then the outline's placement or Esc's
   * restoration. Before, the placement came before WM_EXITSIZEMOVE. */
  if (IsWindow(h)) {
    RECT final = pending;
    if (u32_hooks(5 /* WH_CBT */, 0 /* HCBT_MOVESIZE */, (WPARAM)h, (LPARAM)&final))
      changed = 0;
  }
  if (IsWindow(h))
    SendMessageA(h, WM_EXITSIZEMOVE, 0, 0);
  if (changed && IsWindow(h)) {
    if (!accept && full)
      track_place(h, start, size);
    else if (accept && !full)
      track_place(h, pending, size);
  }
}

/* ---- minimized and maximized children ------------------------------------- */
/* The first free minimized-window slot along the bottom of the parent's
 * client area, left to right and then upwards (SM_CXMINSPACING x
 * SM_CYMINSPACING cells; ArrangeIconicWindows packs them the same way). */
RECT u32_child_icon_slot(struct u32_window *w) {
  RECT client = {0, 0, 0, 0};
  GetClientRect(w->parent, &client);
  int cell_w = GetSystemMetrics(47), cell_h = GetSystemMetrics(48),
      cx = GetSystemMetrics(57), cy = GetSystemMetrics(58);
  int per_row = cell_w > 0 ? (client.right - client.left) / cell_w : 1;
  if (per_row < 1)
    per_row = 1;
  RECT first = {0, 0, 0, 0};
  for (int slot = 0; slot < 2 * U32_WINDOWS; slot++) {
    int col = slot % per_row, row = slot / per_row;
    RECT cell = {client.left + col * cell_w, client.bottom - (row + 1) * cell_h, 0, 0};
    cell.right = cell.left + cx;
    cell.bottom = cell.top + cy;
    if (!slot)
      first = cell;
    BOOL taken = 0;
    for (UINT i = 0; i < U32_WINDOWS && !taken; i++) {
      struct u32_window *q = &u32_windows[i];
      RECT hit;
      if (q->handle && q != w && q->parent == w->parent && (q->style & WS_MINIMIZE) &&
          (q->style & WS_VISIBLE) && IntersectRect(&hit, &q->rect, &cell))
        taken = 1;
    }
    if (!taken)
      return cell;
  }
  return first;
}
