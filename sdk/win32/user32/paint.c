/* SPDX-License-Identifier: LGPL-2.1-or-later */
#include "classic.h"
static struct u32_dc dcs[64];
static DWORD next_frame;
static BOOL ancestor_paints_over(const struct u32_window *w);
HWND u32_dc_window(HDC dc) {
  for (UINT i = 0; i < 64; i++) if (dcs[i].dc == dc) return dcs[i].hwnd;
  return 0;
}
static void piece(struct u32_region *out, RECT r) {
  if (IsRectEmpty(&r))
    return;
  if (out->n < U32_RECTS)
    out->r[out->n++] = r;
  else {
    RECT box = r;
    for (UINT i = 0; i < out->n; i++)
      UnionRect(&box, &box, &out->r[i]);
    out->n = 1;
    out->r[0] = box;
  }
}
void u32_region_sub(struct u32_region *region, RECT cut) {
  struct u32_region result = {0};
  for (UINT i = 0; i < region->n; i++) {
    RECT r = region->r[i], x;
    if (!IntersectRect(&x, &r, &cut)) {
      piece(&result, r);
      continue;
    }
    piece(&result, (RECT){r.left, r.top, r.right, x.top});
    piece(&result, (RECT){r.left, x.bottom, r.right, r.bottom});
    piece(&result, (RECT){r.left, x.top, x.left, x.bottom});
    piece(&result, (RECT){x.right, x.top, r.right, x.bottom});
  }
  *region = result;
}
/* hlmenu2: REGION less CUT when the difference fits in U32_RECTS pieces;
 * 0 and REGION unchanged otherwise (u32_region_sub would merge the pieces
 * into their bounding box, a larger area than REGION less CUT). */
BOOL u32_region_sub_exact(struct u32_region *region, RECT cut) {
  struct u32_region result = {0};
  for (UINT i = 0; i < region->n; i++) {
    RECT r = region->r[i], x;
    RECT pieces[5];
    UINT k = 0;
    if (!IntersectRect(&x, &r, &cut))
      pieces[k++] = r;
    else {
      pieces[k++] = (RECT){r.left, r.top, r.right, x.top};
      pieces[k++] = (RECT){r.left, x.bottom, r.right, r.bottom};
      pieces[k++] = (RECT){r.left, x.top, x.left, x.bottom};
      pieces[k++] = (RECT){x.right, x.top, r.right, x.bottom};
    }
    for (UINT j = 0; j < k; j++) {
      if (IsRectEmpty(&pieces[j]))
        continue;
      if (result.n >= U32_RECTS)
        return 0;
      result.r[result.n++] = pieces[j];
    }
  }
  *region = result;
  return 1;
}
/* fx-uiperf: the pieces of ADD outside the region, subtracted in place in a
 * local list. Before, every existing rectangle cost a whole struct
 * u32_region (1 KB zeroed, then copied back, u32_region_sub): with the 64
 * rectangles an installer's progress bar and text leave between two frames
 * that was some 128 KB of memory traffic in every GDI call that published
 * damage (trial upd13t boot 159, the Half-Life update's Wise installer). The
 * result is the same set of pixels; an overflow takes the pieces' bounding
 * box, as piece() did. */
void u32_region_add(struct u32_region *r, RECT add) {
  if (IsRectEmpty(&add))
    return;
  RECT pend[U32_RECTS];
  UINT n = 1;
  pend[0] = add;
  for (UINT i = 0; i < r->n && n; i++) {
    RECT cut = r->r[i], x;
    for (UINT k = 0; k < n;) {
      if (!IntersectRect(&x, &pend[k], &cut)) {
        k++;
        continue;
      }
      RECT p = pend[k];
      RECT parts[4] = {{p.left, p.top, p.right, x.top},
                       {p.left, x.bottom, p.right, p.bottom},
                       {p.left, x.top, x.left, x.bottom},
                       {x.right, x.top, p.right, x.bottom}};
      pend[k] = pend[--n]; /* the pieces below are outside cut: not seen again for it */
      BOOL boxed = 0;
      for (UINT j = 0; j < 4; j++) {
        if (IsRectEmpty(&parts[j]))
          continue;
        if (n < U32_RECTS) {
          pend[n++] = parts[j];
          continue;
        }
        RECT box = parts[j];
        for (UINT m = 0; m < n; m++)
          UnionRect(&box, &box, &pend[m]);
        pend[0] = box;
        n = 1;
        boxed = 1;
      }
      if (boxed)
        k = 0; /* the box may meet this cut again: every piece is seen anew */
    }
  }
  UINT first = r->n;
  for (UINT i = 0; i < n; i++)
    piece(r, pend[i]);
  if (r->n < first)
    first = 0; /* piece() merged everything into one box */
  /* Merge only exact rectangular unions, never holes between damage; the
   * rectangles already there were merged when they came. */
  for (UINT i = 0; i < r->n; i++)
    for (UINT j = i < first ? (first > i + 1 ? first : i + 1) : i + 1; j < r->n;) {
      RECT a = r->r[i], b = r->r[j];
      BOOL merge = (a.left == b.left && a.right == b.right &&
                    (a.bottom == b.top || b.bottom == a.top)) ||
                   (a.top == b.top && a.bottom == b.bottom &&
                    (a.right == b.left || b.right == a.left));
      if (merge) {
        UnionRect(&r->r[i], &a, &b);
        r->r[j] = r->r[--r->n];
        if (i < first) {
          first = 0; /* an old rectangle grew: it may now join the other old ones */
          j = i + 1;
        }
      } else
        j++;
    }
}
/* fx-uiperf: the rectangles a window publishes in one frame. Each costs the
 * desktop one message (its receive, desk_client_damage and its row checks)
 * and, as a box of its own, one present: trial upd13t boot 159 measured
 * 1,500-1,750 DAMAGE messages per 2 s (0.33 ms each) and 18 presents per
 * frame (0.57 ms each) while the Wise installer's progress bar and file
 * names repainted, the desktop 73 % busy. Windows publishes one update
 * region a paint (WM_PAINT is synthesized once for all invalidations,
 * BeginPaint gets their union). Here at most U32_WIRE_RECTS rectangles
 * leave per frame: beyond that the pair whose bounding box adds the fewest
 * pixels is joined first. A few rectangles still leave exact. The union
 * covers every damaged pixel.
 * fx-uiperf round 2 (D5), the price of the constant on the trial machine:
 * - a rectangle sent costs 0.33 ms (message) + 0.57 ms (its present), 0.90 ms;
 * - a pixel composed and presented costs 132 ns (least-squares fit of
 *   composite_ms + present_ms over the 292 turn-cost records of boot 159:
 *   3.75 ms a frame + 132 ns a scene pixel);
 * - so joining two rectangles pays while their bounding box adds fewer than
 *   0.90 ms / 132 ns, about 6,800 pixels (the progress bar's 1x20 columns
 *   and the file-name runs add a few hundred);
 * - joining everything into one box would add whole dialogs (400 x 300 =
 *   120,000 pixels, 15.8 ms) when the bar and the file name are far apart.
 * Four bounds the per-frame cost of a window's damage at 3.6 ms of messages
 * and presents (the 18 boxes a frame measured cost 16 ms) while the greedy
 * join keeps the pixels added to the fewest. */
#define U32_WIRE_RECTS 4u
static long long rect_area(RECT r) { return (long long)(r.right - r.left) * (long long)(r.bottom - r.top); }
void u32_region_coalesce(struct u32_region *r, UINT max) {
  while (r->n > max && r->n > 1) {
    UINT bi = 0, bj = 0;
    long long best = -1;
    for (UINT i = 0; i < r->n; i++)
      for (UINT j = i + 1; j < r->n; j++) {
        RECT u;
        UnionRect(&u, &r->r[i], &r->r[j]);
        long long extra = rect_area(u) - rect_area(r->r[i]) - rect_area(r->r[j]);
        if (extra < 0)
          extra = 0; /* overlapping (a bounding box from piece()) */
        if (best < 0 || extra < best) {
          best = extra;
          bi = i;
          bj = j;
        }
      }
    UnionRect(&r->r[bi], &r->r[bi], &r->r[bj]);
    r->r[bj] = r->r[--r->n];
    /* The union may now cover others whole: they go with it. */
    for (UINT k = 0; k < r->n;) {
      RECT x;
      if (k != bi && IntersectRect(&x, &r->r[k], &r->r[bi]) && EqualRect(&x, &r->r[k])) {
        r->r[k] = r->r[--r->n];
        if (bi == r->n)
          bi = k;
      } else
        k++;
    }
  }
}
/* ---- fx-bc-w32q round 6: the non-client update region and WM_NCPAINT ----
 * Windows keeps one update region per window, frame included, and marks it
 * "non-client" (Wine 10.0 server/window.c PAINT_NONCLIENT) when the frame
 * was invalidated: RDW_FRAME, the children of an invalidated parent, a
 * window shown, moved, resized or given a new frame (server set_window_pos,
 * "expose the whole non-client area if it changed in any way"). The window
 * then gets WM_NCPAINT from BeginPaint, the erase-now path (RDW_ERASENOW,
 * SetWindowPos, GetUpdateRect/GetUpdateRgn with bErase) or DispatchMessage
 * after a WM_PAINT that left it (Wine 10.0 win32u/dce.c send_ncpaint,
 * erase_now, NtUserBeginPaint; win32u/message.c dispatch_message), and
 * DefWindowProc(WM_NCPAINT) draws the frame. wParam is the update region in
 * screen coordinates, or 1 when it is the whole window rectangle. USER keeps
 * the client part as before and the NC update as disjoint rectangles in
 * window coordinates. */
BOOL u32_needs_paint(const struct u32_window *w) {
  return w->update.n || w->internal_paint || w->nc_pending;
}
void u32_nc_invalidate(struct u32_window *w, const RECT *box) {
  RECT whole;
  if (!w || !GetWindowRect(w->handle, &whole))
    return;
  OffsetRect(&whole, -whole.left, -whole.top);
  RECT r = box ? *box : whole;
  if (!IntersectRect(&r, &r, &whole))
    return;
  if (!w->nc_pending)
    w->nc_update.n = 0;
  u32_region_add(&w->nc_update, r);
  w->nc_pending = 1;
  u32_mark();
}
/* The whole window, client and frame (RDW_INVALIDATE | RDW_ERASE |
 * RDW_FRAME): a surface replaced, a frame changed. */
void u32_invalidate_frame(HWND h) {
  InvalidateRect(h, 0, 1);
  u32_nc_invalidate(u32_window(h), 0);
}
/* fx-w32resize: a top-level window sized without a frame or state change.
 * Windows preserves the old client area at the upper-left corner of the new
 * one (Microsoft Learn, WM_NCCALCSIZE: "If wParam is TRUE and an application
 * returns zero, the old client area is preserved and is aligned with the
 * upper-left corner of the new client area") and invalidates only what is
 * new, unless the class asks for the whole window: CS_HREDRAW "Redraws the
 * entire window if a movement or size adjustment changes the width of the
 * client area", CS_VREDRAW the same for the height (Microsoft Learn, Window
 * Class Styles). The menu bar and scroll bars move with the edges: the
 * non-client bands are repainted. A menu bar that changed height moves the
 * client area inside the surface: the whole window then. Before, every size
 * step invalidated and erased everything, so a program like WinRAR repainted
 * its toolbar, list and status bar whole on each pointer motion. */
void u32_invalidate_resized(struct u32_window *w, RECT old_window, RECT old_client) {
  if (!w)
    return;
  HWND h = w->handle;
  RECT now;
  GetClientRect(h, &now);
  LONG ow = old_client.right - old_client.left, oh = old_client.bottom - old_client.top;
  UINT cs = w->cls ? w->cls->c.style : 0;
  int top0, right0, bottom0, top1, right1, bottom1;
  u32_nonclient_size(w, old_window.right - old_window.left, old_window.bottom - old_window.top, &top0, &right0,
                     &bottom0);
  u32_nonclient(w, &top1, &right1, &bottom1);
  if ((now.right != ow && (cs & 2u /* CS_HREDRAW */)) || (now.bottom != oh && (cs & 1u /* CS_VREDRAW */)) ||
      top0 != top1) {
    u32_invalidate_frame(h);
    return;
  }
  if (now.right > ow) {
    RECT r = {ow > 0 ? ow : 0, 0, now.right, now.bottom};
    InvalidateRect(h, &r, 1);
  }
  if (now.bottom > oh) {
    RECT r = {0, oh > 0 ? oh : 0, now.right, now.bottom};
    InvalidateRect(h, &r, 1);
  }
  u32_nc_invalidate(w, 0);
}
extern HANDLE W32API GetModuleHandleA(const char *);
extern void *W32API GetProcAddress(HANDLE, const char *);
void u32_send_ncpaint(HWND h) {
  struct u32_window *w = u32_window(h);
  /* Nothing is painted in a window that is not visible (Wine
   * get_window_update_flags); its show invalidates it whole. */
  if (!w || !w->nc_pending || !IsWindowVisible(h))
    return;
  RECT whole;
  struct u32_region update = w->nc_update;
  GetWindowRect(h, &whole);
  POINT co = u32_origin(w);
  for (UINT i = 0; i < w->update.n; i++) {
    RECT client = w->update.r[i];
    OffsetRect(&client, co.x - whole.left, co.y - whole.top);
    u32_region_add(&update, client);
  }
  RECT local = {0, 0, whole.right - whole.left, whole.bottom - whole.top};
  WPARAM region = 1;
  HANDLE made = 0;
  if (update.n != 1 || !EqualRect(&update.r[0], &local)) {
    u32_gdi_ensure();
    HANDLE gdi = GetModuleHandleA("gdi32.dll");
    HANDLE(W32API *create)(int, int, int, int) = gdi ? GetProcAddress(gdi, "CreateRectRgn") : 0;
    for (UINT i = 0; i < update.n; i++)
      OffsetRect(&update.r[i], whole.left, whole.top);
    if (!create || !u32_gdi || !u32_gdi->region_set || !(made = create(0, 0, 0, 0)))
      return; /* preserve damage if a shaped update cannot be represented */
    if (!u32_gdi->region_set(made, update.r, update.n)) {
      const struct u32_graphics *g = u32_graphics();
      if (g && g->delete_object) g->delete_object(U32_PTR(made));
      return;
    }
    region = (WPARAM)made;
  }
  w->nc_pending = 0;
  w->nc_update.n = 0;
  SendMessageA(h, 0x0085 /* WM_NCPAINT */, region, 0);
  if (made) {
    const struct u32_graphics *g = u32_graphics();
    if (g && g->delete_object)
      g->delete_object(U32_PTR(made));
  }
}
/* ---- hlmenu2: RedrawWindow's invalidation and validation ---------------
 * Ported from Wine 10.0 server/window.c redraw_window and win32u/dce.c
 * NtUserRedrawWindow, NtUserInvalidateRect, NtUserValidateRect. One call
 * first changes the update regions of the window and, recursively, of its
 * visible children (all of them under RDW_ALLCHILDREN, otherwise only those
 * of a parent without WS_CLIPCHILDREN, none under RDW_NOCHILDREN or below a
 * minimized window); a child gets the part of the area that meets its
 * window rectangle, in its own client coordinates, and an invalidated
 * child is always erased and gets its frame (RDW_ERASE | RDW_FRAME). Only
 * then does RDW_UPDATENOW / RDW_ERASENOW paint, once, from the window named
 * in the call: update_now paints a parent before its children, so a parent
 * that paints over its children (no WS_CLIPCHILDREN) is painted over by
 * them, never the other way round. Before this, RDW_ALLCHILDREN ran the
 * whole RedrawWindow, painting included, on each child before the parent
 * painted (Half-Life's launcher: InvalidateRect(dialog), then
 * RedrawWindow(RDW_UPDATENOW | RDW_ALLCHILDREN): the menu buttons were
 * drawn, then covered by the dialog's background), and handed the parent's
 * rectangle to the children unconverted. */
#define RDW_F_INVALIDATE 0x0001
#define RDW_F_INTERNALPAINT 0x0002
#define RDW_F_ERASE 0x0004
#define RDW_F_VALIDATE 0x0008
#define RDW_F_NOINTERNALPAINT 0x0010
#define RDW_F_NOERASE 0x0020
#define RDW_F_NOCHILDREN 0x0040
#define RDW_F_ALLCHILDREN 0x0080
#define RDW_F_FRAME 0x0400
#define RDW_F_NOFRAME 0x0800
/* The client area of R (client coordinates; the whole client area when R
 * is null) leaves W's update region; the frame part pending inside the
 * client area too (client validation never validates the frame). */
static void validate_own(struct u32_window *w, const RECT *rect) {
  if (rect)
    u32_region_sub(&w->update, *rect);
  else
    w->update.n = 0;
  if (w->nc_pending) {
    RECT client, whole, valid;
    GetClientRect(w->handle, &client);
    if (IntersectRect(&valid, rect ? rect : &client, &client)) {
      GetWindowRect(w->handle, &whole);
      POINT origin = u32_origin(w);
      OffsetRect(&valid, origin.x - whole.left, origin.y - whole.top);
      u32_region_sub(&w->nc_update, valid);
      if (!w->nc_update.n) w->nc_pending = 0;
    }
  }
  if (!w->update.n)
    w->erase = 0;
}
static void redraw_children(HWND h, const RECT *rects, UINT n, BOOL whole, UINT flags, UINT depth);
/* RECTS: N rectangles in H's client coordinates, or WHOLE for the whole
 * window. No message is sent here. */
static void redraw_tree(HWND h, const RECT *rects, UINT n, BOOL whole, UINT flags, UINT depth) {
  struct u32_window *w = u32_window(h);
  if (!w || depth > 16)
    return;
  RECT client, window;
  GetClientRect(h, &client);
  GetWindowRect(h, &window);
  POINT co = u32_origin(w);
  UINT count = whole ? 1 : n;
  if (flags & RDW_F_INVALIDATE) {
    if (!depth) u32_paint_page_begin(w);
    for (UINT i = 0; i < count; i++) {
      RECT hit;
      if (IntersectRect(&hit, whole ? &client : &rects[i], &client))
        u32_region_add(&w->update, hit);
      if (flags & RDW_F_FRAME) {
        if (whole)
          u32_nc_invalidate(w, 0);
        else {
          RECT box = rects[i]; /* window coordinates, cropped there */
          OffsetRect(&box, co.x - window.left, co.y - window.top);
          u32_nc_invalidate(w, &box);
        }
      }
    }
    if (flags & RDW_F_ERASE)
      w->erase = U32_ERASE_PENDING;
  } else if (flags & RDW_F_VALIDATE) {
    for (UINT i = 0; i < count; i++)
      validate_own(w, whole ? 0 : &rects[i]);
    /* RDW_NOFRAME validates the requested frame patches too (all of the
     * frame for the whole window). */
    if ((flags & RDW_F_NOFRAME) && w->nc_pending) {
      if (whole) {
        w->nc_update.n = 0;
        w->nc_pending = 0;
      } else {
        for (UINT i = 0; i < n; i++) {
          RECT box = rects[i];
          OffsetRect(&box, co.x - window.left, co.y - window.top);
          u32_region_sub(&w->nc_update, box);
        }
        w->nc_pending = w->nc_update.n != 0;
      }
    }
    if (flags & RDW_F_NOERASE)
      w->erase = 0;
  }
  if (flags & RDW_F_INTERNALPAINT)
    w->internal_paint = 1;
  else if (flags & RDW_F_NOINTERNALPAINT)
    w->internal_paint = 0;
  /* now process children recursively */
  if ((flags & RDW_F_NOCHILDREN) || IsIconic(h) ||
      ((w->style & WS_CLIPCHILDREN) && !(flags & RDW_F_ALLCHILDREN)))
    return;
  redraw_children(h, rects, n, whole, flags, depth);
}
static void redraw_children(HWND h, const RECT *rects, UINT n, BOOL whole, UINT flags, UINT depth) {
  struct u32_window *w = u32_window(h);
  if (!w || depth > 16)
    return;
  RECT client;
  GetClientRect(h, &client);
  POINT co = u32_origin(w);
  UINT count = whole ? 1 : n;
  if (flags & RDW_F_INVALIDATE)
    flags |= RDW_F_FRAME | RDW_F_ERASE;
  for (UINT i = 0; i < U32_WINDOWS; i++) {
    struct u32_window *c = &u32_windows[i];
    if (!c->handle || c->parent != h || !(c->style & WS_VISIBLE))
      continue;
    RECT box, part[U32_RECTS];
    UINT k = 0;
    GetWindowRect(c->handle, &box);
    OffsetRect(&box, -co.x, -co.y); /* the parent's client coordinates */
    POINT cco = u32_origin(c);
    for (UINT j = 0; j < count && k < U32_RECTS; j++) {
      RECT area, hit;
      if (!IntersectRect(&area, whole ? &client : &rects[j], &client) || !IntersectRect(&hit, &area, &box))
        continue;
      OffsetRect(&hit, co.x - cco.x, co.y - cco.y);
      part[k++] = hit;
    }
    if (k)
      redraw_tree(c->handle, part, k, 0, flags, depth + 1);
  }
}
/* The rectangles of REGION (client coordinates) into R; 0 and error ERR
 * when they cannot be read. */
static BOOL region_rects(HRGN region, RECT *r, UINT *n) {
  u32_gdi_ensure(); /* fx-bc-w32q: app GDI handles before any DC */
  if (!u32_gdi || !u32_gdi->region_rects)
    return u32_fail(120);
  *n = u32_gdi->region_rects(region, r, U32_RECTS);
  if (*n > U32_RECTS)
    return u32_fail(8);
  return 1;
}
BOOL W32API InvalidateRect(HWND h, const RECT *rect, BOOL erase) {
  U32_GUARD;
  if (!h) {
    for (UINT i = 0; i < U32_WINDOWS; i++)
      if (u32_windows[i].handle)
        InvalidateRect(u32_windows[i].handle, rect, erase);
    return 1;
  }
  if (!u32_window(h))
    return u32_fail(1400);
  /* Wine 10.0 NtUserInvalidateRect: RedrawWindow(RDW_INVALIDATE [| RDW_ERASE]). */
  redraw_tree(h, rect, rect ? 1 : 0, !rect, RDW_F_INVALIDATE | (erase ? RDW_F_ERASE : 0), 0);
  u32_paint_page_invalidate(h,U32_PTR(__builtin_return_address(0)));
  u32_mark();
  return 1;
}
/* R (W's client coordinates) in W's visible children, with their frames
 * and erased, whatever W's WS_CLIPCHILDREN says (the caller decides). */
void u32_invalidate_children(struct u32_window *w, RECT r, BOOL erase) {
  (void)erase; /* children are always erased (Wine redraw_window) */
  redraw_children(w->handle, &r, 1, 0, RDW_F_ALLCHILDREN | RDW_F_INVALIDATE, 0);
}
/* A temporary erase DC also counts as an open painter. Retrying while
 * it is still live can promote a newly exposed window ahead of the
 * queued sibling whose progress clock was paused for this callback. */
static BOOL paint_finished(const struct u32_window *w) {
  if (!w || w->paint_callback_depth) return 0;
  for (UINT i=0; i<64; i++)
    if (dcs[i].dc && dcs[i].hwnd==w->handle && dcs[i].paint) return 0;
  return 1;
}
/* Validation can be the last outstanding work even without WM_PAINT
 * (GetDC drawing followed by ValidateRect, for example). */
static void validated(HWND h) {
  struct u32_window *w=u32_window(h),*root=u32_root(w);
  if (root && paint_finished(w) &&
      (root->paint_hold_at || root->paint_first_show || root->paint_buffered || u32_display_leased()) &&
      (root->damage.n || root->scroll_pending || root->dcs || root->paint_hold_at || root->paint_first_busy))
    u32_flush_now();
}
BOOL W32API ValidateRect(HWND h, const RECT *rect) {
  U32_GUARD;
  if (!u32_window(h))
    return u32_fail(1400);
  /* Wine 10.0 NtUserValidateRect: RedrawWindow(RDW_VALIDATE), which also
   * validates the children of a parent without WS_CLIPCHILDREN. */
  redraw_tree(h, rect, rect ? 1 : 0, !rect, RDW_F_VALIDATE, 0);
  u32_mark();
  validated(h);
  return 1;
}
BOOL W32API InvalidateRgn(HWND h, HRGN region, BOOL erase) {
  U32_GUARD;
  if (!region)
    return InvalidateRect(h, 0, erase);
  if (h && !u32_window(h))
    return u32_fail(1400);
  RECT r[U32_RECTS];
  UINT n;
  if (!region_rects(region, r, &n))
    return 0;
  if (!h) {
    for (UINT i = 0; i < n; i++)
      InvalidateRect(0, &r[i], erase);
    return 1;
  }
  redraw_tree(h, r, n, 0, RDW_F_INVALIDATE | (erase ? RDW_F_ERASE : 0), 0);
  u32_paint_page_invalidate(h,U32_PTR(__builtin_return_address(0)));
  u32_mark();
  return 1;
}
BOOL W32API ValidateRgn(HWND h, HRGN region) {
  U32_GUARD;
  if (!region)
    return ValidateRect(h, 0);
  RECT r[U32_RECTS];
  UINT n;
  if (!region_rects(region, r, &n))
    return 0;
  if (!u32_window(h))
    return u32_fail(1400);
  redraw_tree(h, r, n, 0, RDW_F_VALIDATE, 0);
  u32_mark();
  validated(h);
  return 1;
}
/* fx-wormsmatch round 2: Windows clips a window's update region to its
 * visible region, so a window nothing of which can be seen (a top-level
 * window completely covered by this process's windows above it, or off the
 * leased screen: display.c u32_display_obscured) has an empty update region
 * (GetUpdateRect FALSE and an empty rectangle, GetUpdateRgn NULLREGION) and
 * nothing to erase (Microsoft Learn, GetUpdateRect: "the update region";
 * "The WM_PAINT Message": the update region is clipped to the visible
 * part). USER keeps its pending region so the window paints at once when
 * uncovered; a program asking meanwhile sees what Windows reports. */
static BOOL update_hidden(struct u32_window *w) {
  return u32_display_obscured(w);
}
BOOL W32API GetUpdateRect(HWND h, RECT *rect, BOOL erase) {
  U32_GUARD;
  struct u32_window *w = u32_window(h);
  if (!w)
    return u32_fail(1400);
  if (update_hidden(w)) {
    if (rect)
      *rect = (RECT){0};
    return 0;
  }
  RECT box = {0};
  for (UINT i = 0; i < w->update.n; i++)
    UnionRect(&box, &box, &w->update.r[i]);
  if (rect)
    *rect = box;
  /* The answer is the region as found; an erase handler may validate it
   * (Wine 10.0 win32u/dce.c NtUserGetUpdateRect returns UPDATE_PAINT from
   * before send_erase). */
  BOOL pending = w->update.n != 0;
  if (erase)
    u32_erase_window(h);
  return pending;
}
int W32API GetUpdateRgn(HWND h, HRGN region, BOOL erase) {
  U32_GUARD;
  u32_gdi_ensure(); /* fx-bc-w32q: app GDI handles before any DC */
  struct u32_window *w = u32_window(h);
  if (!w)
    return u32_fail(1400);
  BOOL hidden = update_hidden(w); /* fx-wormsmatch round 2: NULLREGION */
  if (!u32_gdi || !u32_gdi->region_set ||
      !u32_gdi->region_set(region, w->update.r, hidden ? 0 : w->update.n))
    return 0;
  if (hidden)
    return 1;
  if (erase)
    GetUpdateRect(h, 0, 1);
  return w->update.n > 1 ? 3 : w->update.n ? 2 : 1;
}
/* fx-followups8: the exclusion rectangles of acquire(), one per window (8 KiB), live in the USER lock's data
 * instead of the stack: ciuki-cc's 4 KiB frame limit rejected the 10 KiB frame they made. Only acquire() uses
 * them, from its fill to the GDI call that copies them, with the USER lock held (every caller holds U32_GUARD,
 * and nothing between the two releases it or calls acquire again). */
static RECT acquire_exclude[U32_WINDOWS];
static HDC acquire(HWND h, DWORD flags, const struct u32_region *paint) {
  BOOL frame = !!(flags & 1);
  u32_gdi_ensure();
  if (!h || h == U32_DESKTOP) {
    /* f5-20B: an application has no access to the composed screen; its
     * screen DC (GetDC(NULL), the desktop window) is a device DC with the
     * display's logical bounds and format, for measuring and compatible bitmaps.
     * Drawing on it is discarded. */
    const struct u32_graphics *g = u32_graphics();
    struct u32_dc *slot = 0;
    for (UINT i = 0; i < 64 && !slot; i++)
      if (!dcs[i].dc)
        slot = &dcs[i];
    if (!g || !g->memory_dc || !slot) {
      u32_fail(slot ? 120 : 8);
      return 0;
    }
    /* fx-hlrun: GDI's display DC, so compatible bitmaps take the
     * display's format (a plain memory DC would make them monochrome). */
    HDC dc = (HDC)(uintptr_t)(g->display_dc ? g->display_dc() : g->memory_dc(0));
    if (!dc)
      return 0;
    *slot = (struct u32_dc){.dc = dc, .hwnd = h};
    return dc;
  }
  struct u32_window *w = u32_window(h), *root = u32_root(w);
  if (!w || !root || !root->surface.pixels) {
    u32_fail(1400);
    return 0;
  }
  if (!u32_gdi || !u32_gdi->acquire) {
    u32_fail(120);
    return 0;
  }
  struct u32_dc *slot = 0;
  for (UINT i = 0; i < 64; i++)
    if (!dcs[i].dc) {
      slot = &dcs[i];
      break;
    }
  if (!slot) {
    u32_fail(8);
    return 0;
  }
  /* Wine NtUserGetDCEx: explicit clips are independent of window styles.
   * GetDC/BeginPaint request DCX_USESTYLE; a window DC never clips children. */
  if (flags & 0x10000 /* DCX_USESTYLE */) {
    flags &= ~(0x8u | 0x10u | 0x20u);
    if (w->style & WS_CLIPSIBLINGS) flags |= 0x10;
    if (!frame && (w->style & WS_CLIPCHILDREN)) flags |= 0x8;
    if (!frame && w->cls && (w->cls->c.style & 0x80 /* CS_PARENTDC */)) flags |= 0x20;
  }
  if (frame) flags &= ~0x8u;
  struct u32_window *clip_owner = w;
  if (!w->parent)
    flags = (flags & ~0x20u) | 0x10;
  if (flags & (0x8u | 0x10u)) flags &= ~0x20u;
  struct u32_window *parent_clip = (flags & 0x20u) ? u32_window(w->parent) : 0;
  if (parent_clip && IsWindowVisible(h) && IsWindowVisible(parent_clip->handle))
    clip_owner = parent_clip;
  else
    parent_clip = 0;
  POINT ro = u32_surface_origin(root), o = u32_origin(w);
  RECT client;
  GetClientRect(h, &client);
  /* fx-bc-w32q round 6: a window DC (GetWindowDC, GetDCEx DCX_WINDOW) has
   * its origin at the window's top-left corner and covers the window
   * rectangle, frame included (Microsoft Learn, GetWindowDC); comctl32's
   * pager, rebar and toolbar draw their non-client parts through it in
   * WM_NCPAINT. A child's frame lies in its parent's surface; a top-level
   * window's surface holds its menu bar and scroll bars, the rest of its
   * frame is the desktop's and is clipped away. It used to be a client DC. */
  if (frame) {
    RECT whole;
    GetWindowRect(h, &whole);
    o = (POINT){whole.left, whole.top};
    client = (RECT){0, 0, whole.right - whole.left, whole.bottom - whole.top};
  }
  if (parent_clip) {
    RECT area;
    GetClientRect(parent_clip->handle, &area);
    POINT po = u32_origin(parent_clip);
    OffsetRect(&area, po.x - o.x, po.y - o.y);
    client = area;
  }
  o.x -= ro.x;
  o.y -= ro.y;
  struct u32_region include =
      paint && !(flags & 0x40 /* DCX_EXCLUDERGN */)
          ? *paint : (struct u32_region){.r = {client}, .n = 1};
  /* Exclusion starts from the selected visible area, which may be the
   * parent's client area rather than this window's client rectangle. */
  if (paint && (flags & 0x40))
    for (UINT i = 0; i < paint->n; i++)
      u32_region_sub(&include, paint->r[i]);
  for (UINT i = 0; i < include.n; i++)
    IntersectRect(&include.r[i], &include.r[i], &client);
  /* q3exec4: a hidden child (or the child of a hidden window) has an empty
   * visible region: what it draws is discarded, as on Windows. A hidden
   * top-level window draws into its own surface, which nobody sees until
   * the show repaints it whole (fx-t31-ddraw). fx-wormsmatch: hidden only;
   * a covered window keeps drawing into its surface (u32_paintable decides
   * WM_PAINT, not what a DC may draw). */
  if (w->parent && !IsWindowVisible(w->handle))
    include.n = 0;
  for (UINT i = 0; i < include.n; i++)
    OffsetRect(&include.r[i], o.x, o.y);
  for (struct u32_window *parent = u32_window(w->parent); parent;
       parent = u32_window(parent->parent)) {
    RECT bounds;
    GetClientRect(parent->handle, &bounds);
    POINT po = u32_origin(parent);
    OffsetRect(&bounds, po.x - ro.x, po.y - ro.y);
    for (UINT i = 0; i < include.n; i++) {
      RECT hit;
      IntersectRect(&hit, &include.r[i], &bounds);
      include.r[i] = hit;
    }
  }
  RECT bounds = {0, 0, root->surface.width, root->surface.height};
  for (UINT i = 0; i < include.n; i++) {
    RECT intersection;
    IntersectRect(&intersection, &include.r[i], &bounds);
    include.r[i] = intersection;
  }
  RECT *exclude = acquire_exclude;
  UINT n = 0;
  /* fx-ddrawtop round 4 (review F1): the composition order decides what
   * covers the lease peer (display.c compose_peer): the desktop shows it
   * above the lease holders and the program's other windows of their band
   * (a Storm page owned by the topmost game), so none of those clips it. */
  UINT peer_above = 0;
  const struct u32_window *peer = clip_owner->parent ? 0 : u32_display_peer(&peer_above);
  BOOL lease_peer = peer && peer == clip_owner;
  /* fx-hlreturn round 3 (review r2, finding 3): a window that rose with the
   * peer (a tool window or modeless dialog it owns) is clipped by what is
   * above it in the composition order: a topmost lease holder is below it. */
  BOOL risen = peer && !lease_peer && u32_display_risen(clip_owner, peer, peer_above);
  uint64_t risen_key = 0;
  {
    U32_KEY_PASS(keys, risen); /* fx-hlreturn round 4: closed at this block's end */
    if (risen)
      risen_key = u32_display_key(clip_owner);
    for (UINT i = 0; i < u32_window_end; i++) {
      struct u32_window *q = &u32_windows[i];
      if (!q->handle || !IsWindowVisible(q->handle))
        continue;
      if (q->exstyle & 0x20u /* WS_EX_TRANSPARENT */)
        continue;
      /* DESKTOP raises the foreground GDI peer above the retained drawable.
       * Its local TOPMOST bit must not clip all of the console's DC away. */
      if (lease_peer && !q->parent && q->z <= peer_above) continue;
      if (risen && !q->parent && u32_display_key(q) < risen_key) continue;
      if (((flags & 0x8) && q->parent == h) ||
          (((flags & 0x10) || (parent_clip && (parent_clip->style & WS_CLIPSIBLINGS))) &&
           q->parent == clip_owner->parent && q->z > clip_owner->z)) {
        RECT r;
        GetWindowRect(q->handle, &r);
        OffsetRect(&r, -ro.x, -ro.y);
        exclude[n++] = r;
      }
    }
  }
  /* fx-hlplay round 2: the leased screen's RGB565 surface while ROOT is
   * the primary window (same size and origin as its own surface). */
  /* A GDI paint on a GL drawable still owns an unfinished paint transaction.
   * A completed SwapBuffers cannot publish it. Keep busy window DCs on
   * private backing until the same EndPaint/deadline gate admits it. */
  if (paint && (w->pixel_format || root->pixel_format)) root->paint_buffered=1;
  const struct u32_surface *target=u32_display_target(root);
  if (!target) {u32_fail(8);return 0;}
  HDC dc = u32_window_dc(w, target, o, include.r, include.n, exclude, n);
  if (!dc)
    return 0;
  if (u32_gdi->version >= 2 && u32_gdi->window_pixel_format && !u32_gdi->window_pixel_format(dc, &w->pixel_format)) {
    RECT ignored[U32_RECTS];
    u32_gdi->release(dc, ignored, U32_RECTS);
    return 0;
  }
  *slot = (struct u32_dc){.dc = dc, .hwnd = h, .root = root->handle, .paint = !!paint};
  root->dcs++;
  return dc;
}
HDC W32API GetDC(HWND h) {
  U32_GUARD;
  return acquire(h, 0x10000 /* DCX_USESTYLE */, 0);
}
HDC W32API GetWindowDC(HWND h) {
  U32_GUARD;
  return acquire(h, 0x10001 /* DCX_WINDOW | DCX_USESTYLE */, 0);
}
HDC W32API GetDCEx(HWND h, HRGN region, DWORD flags) {
  U32_GUARD;
  u32_gdi_ensure(); /* fx-bc-w32q: app GDI handles before any DC */
  /* fx-bc-w32q round 6: the clip region applies with DCX_INTERSECTRGN
   * (0x80) or DCX_EXCLUDERGN (0x40) only, and it is in screen coordinates
   * (Wine 10.0 win32u/dce.c update_visible_region combines it with the
   * screen-coordinate visible region; the WM_NCPAINT region goes straight
   * to GetDCEx(hwnd, rgn, DCX_WINDOW | DCX_INTERSECTRGN)). The two flags
   * were swapped and the region was read in client coordinates. (HRGN)1,
   * WM_NCPAINT's "whole window", clips nothing. */
  BOOL frame = !!(flags & 1 /* DCX_WINDOW */);
  if (!(flags & 0xc0) || region == (HRGN)(uintptr_t)1)
    return acquire(h, flags, 0);
  struct u32_window *w = u32_window(h);
  if (!w) {
    u32_fail(1400);
    return 0;
  }
  struct u32_region r = {0};
  if (region) {
    if (!u32_gdi || !u32_gdi->region_rects) {
      u32_fail(120);
      return 0;
    }
    r.n = u32_gdi->region_rects(region, r.r, U32_RECTS);
    if (r.n > U32_RECTS) {
      u32_fail(8);
      return 0;
    }
  }
  RECT whole;
  POINT origin = u32_origin(w);
  if (frame) {
    GetWindowRect(h, &whole);
    origin = (POINT){whole.left, whole.top};
  }
  for (UINT i = 0; i < r.n; i++)
    OffsetRect(&r.r[i], -origin.x, -origin.y);
  HDC dc = acquire(h, flags, &r);
  /* Successful acquisition transfers the region until ReleaseDC. */
  if (dc && region)
    for (UINT i = 0; i < 64; i++)
      if (dcs[i].dc == dc) {
        dcs[i].clip_region = region;
        break;
      }
  return dc;
}
/* Legacy/synthetic adapters have no write callback. Production GDI records
 * progress at the clipped write, never when damage is harvested/released. */
static void paint_progress(struct u32_window *root, HWND hwnd) {
  DWORD progress=u32_ticks();
  if (root->paint_hold_at) root->paint_progress_at=progress ? progress : 1u;
  struct u32_window *painted=u32_window(hwnd);
  if (painted && painted->paint_wait_at)
    painted->paint_wait_progress_at=progress ? progress : 1u;
}
int W32API ReleaseDC(HWND h, HDC dc) {
  U32_GUARD;
  for (UINT i = 0; i < 64; i++)
    if (dcs[i].dc == dc && !dcs[i].root &&
        (dcs[i].hwnd == h || !h || h == U32_DESKTOP)) {
      const struct u32_graphics *g = u32_graphics();
      if (g && g->delete_dc)
        g->delete_dc(U32_PTR(dc));
      if (dcs[i].clip_region) {
        const struct u32_graphics *g = u32_graphics();
        if (g && g->delete_object) g->delete_object(U32_PTR(dcs[i].clip_region));
      }
      w32_fill(&dcs[i], 0, sizeof(dcs[i]));
      return 1;
    }
  for (UINT i = 0; i < 64; i++)
    if (dcs[i].dc == dc && dcs[i].hwnd == h) {
      struct u32_window *root = u32_window(dcs[i].root);
      RECT touched[U32_RECTS];
      UINT n = u32_gdi && u32_gdi->release
                   ? u32_gdi->release(dc, touched, U32_RECTS)
                   : 0;
      if (n > U32_RECTS)
        n = 0;
      for (UINT j = 0; root && j < n; j++)
        u32_region_add(&root->damage, touched[j]);
      if (root && root->dcs)
        root->dcs--;
      /* Completion renews only this window's deadline. A sibling's paint
       * cannot keep a stopped BeginPaint or another GUI thread waiting. */
      if (root && n && !u32_gdi_tracks_writes()) paint_progress(root,dcs[i].hwnd);
      if (dcs[i].clip_region) {
        const struct u32_graphics *g = u32_graphics();
        if (g && g->delete_object) g->delete_object(U32_PTR(dcs[i].clip_region));
      }
      BOOL paint=dcs[i].paint;
      w32_fill(&dcs[i], 0, sizeof(dcs[i]));
      if (root)
        u32_resize(root);
      /* An erase DC can outlive the callback, and BeginPaint may be
       * called directly. Retiring the last DC is itself a paint turn. */
      if (paint && paint_finished(u32_window(h)))
        u32_flush_now();
      else u32_flush();
      return 1;
    }
  return 0;
}
/* fx-hlrun (Half-Life's OpenGL renderer imports it): the window a DC from
 * GetDC/GetWindowDC/GetDCEx/BeginPaint belongs to until ReleaseDC; the
 * screen DC of GetDC(NULL) belongs to the desktop window; any other DC
 * (memory, metafile, printer, released) has none (Windows 98 USER keeps the
 * window in its DCE entry; Wine 10.0 dlls/win32u/dce.c NtUserWindowFromDC). */
HWND W32API WindowFromDC(HDC dc) {
  U32_GUARD;
  for (UINT i = 0; dc && i < 64; i++)
    if (dcs[i].dc == dc)
      return dcs[i].hwnd ? dcs[i].hwnd : U32_DESKTOP;
  return 0;
}
/* fx-hlrun (Half-Life's launcher and Sierra's MFC utilities import it): take
 * the window's pending update region out of the DC's clipping region, so a
 * program drawing outside WM_PAINT leaves to WM_PAINT what it will repaint
 * anyway; the result is the complexity of the new clipping region, ERROR (0)
 * for a bad window. Microsoft ExcludeUpdateRgn; Wine 10.0 win32u/dce.c
 * NtUserExcludeUpdateRgn (ExtSelectClipRgn RGN_DIFF with the update region in
 * the DC's client coordinates; a DC of the window has its origin there). */
int W32API ExcludeUpdateRgn(HDC dc, HWND h) {
  U32_GUARD;
  struct u32_window *w = u32_window(h);
  if (!w || !dc) {
    u32_fail(1400);
    return 0;
  }
  HANDLE gdi = GetModuleHandleA("gdi32.dll");
  int(W32API * exclude)(HDC, int, int, int, int) = gdi ? GetProcAddress(gdi, "ExcludeClipRect") : 0;
  int(W32API * clip_box)(HDC, RECT *) = gdi ? GetProcAddress(gdi, "GetClipBox") : 0;
  if (!exclude || !clip_box) {
    u32_fail(120);
    return 0;
  }
  RECT box;
  int type = clip_box(dc, &box);
  for (UINT i = 0; type && i < w->update.n; i++)
    type = exclude(dc, w->update.r[i].left, w->update.r[i].top, w->update.r[i].right, w->update.r[i].bottom);
  return type;
}
HDC W32API BeginPaint(HWND h, PAINTSTRUCT *ps) {
  U32_GUARD;
  struct u32_window *w = u32_window(h);
  if (!w || !ps) {
    u32_fail(87);
    return 0;
  }
  u32_paint_show_ready(u32_root(w));
  struct u32_region snapshot = w->update;
  u32_caret_paint(h, 0);
  /* fx-bc-w32q round 6: the frame is DefWindowProc(WM_NCPAINT)'s, sent here
   * when the frame is part of the update region (Wine 10.0 win32u/dce.c
   * NtUserBeginPaint: send_ncpaint, then send_erase). The region is taken
   * first: what WM_NCPAINT invalidates stays pending. */
  struct u32_region later = {0};
  if (w->nc_pending) {
    w->update.n = 0;
    u32_send_ncpaint(h);
    if (!(w = u32_window(h))) {
      u32_fail(1400);
      return 0;
    }
    later = w->update;
    w->update = snapshot;
  }
  HDC dc = acquire(h, 0x10000, &snapshot);
  if (!dc) {
    for (UINT i = 0; i < later.n; i++)
      u32_region_add(&w->update, later.r[i]);
    u32_mark();
    u32_caret_paint(h, (HDC)(uintptr_t)1);
    return 0;
  }
  w32_fill(ps, 0, sizeof(*ps));
  ps->hdc = dc;
  for (UINT i = 0; i < snapshot.n; i++)
    UnionRect(&ps->rcPaint, &ps->rcPaint, &snapshot.r[i]);
  w->update = later;
  /* fx-hlrun: what a child paints is no longer pending in the ancestors
   * that draw over their children (no WS_CLIPCHILDREN). Windows removes the
   * child's update region from theirs when the child begins painting (Wine
   * 10.0 server/window.c validate_parents, from get_update_region for
   * BeginPaint), so a dialog that refreshes a child in its WM_PAINT and then
   * paints its whole background leaves the child's pixels alone (Half-Life's
   * launcher dialogs). A child whose whole client area is repainted also
   * takes its frame out of the ancestors' regions. */
  POINT child_origin = u32_origin(w);
  RECT client_area, whole;
  GetClientRect(h, &client_area);
  GetWindowRect(h, &whole);
  BOOL full = snapshot.n && EqualRect(&ps->rcPaint, &client_area), again = 0;
  for (struct u32_window *p = u32_window(w->parent); p && snapshot.n; p = u32_window(p->parent)) {
    if ((p->style & WS_CLIPCHILDREN) || !p->update.n)
      continue;
    POINT po = u32_origin(p);
    /* hlmenu2: the ancestor's region changes only when the difference
     * fits; a region that would collapse to its bounding box would give
     * back the area of children that already painted, and the ancestor
     * would paint over them. Then the ancestor keeps its region and this
     * window stays pending: it paints again after the ancestor (parents
     * paint before their children), which leaves the same pixels as the
     * exact difference would. */
    struct u32_region next = p->update;
    BOOL fits = 1;
    for (UINT i = 0; i < snapshot.n && fits; i++) {
      RECT r = snapshot.r[i];
      OffsetRect(&r, child_origin.x - po.x, child_origin.y - po.y);
      fits = u32_region_sub_exact(&next, r);
    }
    if (fits && full) {
      RECT frame = whole;
      OffsetRect(&frame, -po.x, -po.y);
      fits = u32_region_sub_exact(&next, frame);
    }
    if (fits)
      p->update = next;
    else
      again = 1;
  }
  if (again)
    for (UINT i = 0; i < snapshot.n; i++)
      u32_region_add(&w->update, snapshot.r[i]);
  w->internal_paint = 0;
  /* fx-hlrun: a background still to erase gets WM_ERASEBKGND here; one
   * whose earlier erase (u32_erase_window) was not handled only reports
   * fErase (Wine 10.0 server PAINT_DELAYED_ERASE, win32u send_erase). */
  UINT erase = w->erase;
  w->erase = 0;
  if (erase == U32_ERASE_PENDING)
    ps->fErase = !SendMessageA(h, WM_ERASEBKGND, (WPARAM)dc, 0);
  else if (erase == U32_ERASE_DELAYED)
    ps->fErase = 1;
  /* hlmenu2: a window kept pending for its ancestor (above) is erased
   * again when it repaints after it. */
  if (again && (w = u32_window(h)) && w->update.n)
    w->erase = U32_ERASE_PENDING;
  u32_mark();
  return dc;
}
BOOL W32API EndPaint(HWND h, const PAINTSTRUCT *ps) {
  U32_GUARD;
  if (!ps)
    return u32_fail(87);
  BOOL ok = ReleaseDC(h, ps->hdc);
  u32_caret_paint(h, (HDC)(uintptr_t)1);
  return ok;
}
void u32_destroy_paint(struct u32_window *w) {
  for (UINT i = 0; i < 64; i++)
    if (dcs[i].dc && (dcs[i].hwnd == w->handle || dcs[i].root == w->handle))
      ReleaseDC(dcs[i].hwnd, dcs[i].dc);
}
void u32_damage(struct u32_window *w, RECT r) {
  struct u32_window *root = u32_root(w);
  if (!root)
    return;
  POINT a = u32_origin(w), b = u32_surface_origin(root);
  OffsetRect(&r, a.x - b.x, a.y - b.y);
  RECT bounds = {0, 0, root->surface.width, root->surface.height}, cut;
  if (IntersectRect(&cut, &r, &bounds))
    u32_region_add(&root->damage, cut);
}
/* fx-deskaccel round 2: a scroll within window w's root surface. dest is in
 * w's client coordinates and now holds what was at dest - (dx, dy). The
 * desktop gets it as DESK_SCROLL (protocol.h) at the next flush, before the
 * window's DAMAGE batch, so it can move the pixels it already shows with a
 * screen-to-screen copy (Windows 98 ScrollWindowEx and ScrollDC are a
 * screen-to-screen BitBlt in the display driver) instead of composing the
 * whole rectangle again. One pending scroll per root: a second one of the
 * same rectangle adds up, any other turns the pending one into ordinary
 * damage. A scroll the protocol cannot express is ordinary damage. */
static void scroll_surface(struct u32_window *root, RECT dest, int dx, int dy);
void u32_scroll_damage(struct u32_window *w, RECT dest, int dx, int dy) {
  struct u32_window *root = u32_root(w);
  if (!root)
    return;
  POINT a = u32_origin(w), b = u32_surface_origin(root);
  OffsetRect(&dest, a.x - b.x, a.y - b.y);
  scroll_surface(root, dest, dx, dy);
}
/* dest in root-surface coordinates. */
static void scroll_surface(struct u32_window *root, RECT dest, int dx, int dy) {
  RECT bounds = {0, 0, (LONG)root->surface.width, (LONG)root->surface.height}, source = dest;
  if (dx < -DESK_SCROLL_MAX || dx > DESK_SCROLL_MAX || dy < -DESK_SCROLL_MAX || dy > DESK_SCROLL_MAX) {
    /* Beyond any surface: nothing moved inside it; whatever changed is damage. */
    if (IntersectRect(&dest, &dest, &bounds))
      u32_region_add(&root->damage, dest);
    return;
  }
  OffsetRect(&source, -dx, -dy);
  /* Only pixels whose source lies in the surface were moved. */
  if (!IntersectRect(&dest, &dest, &bounds) || !IntersectRect(&source, &source, &bounds))
    return;
  OffsetRect(&source, dx, dy);
  RECT moved;
  if (!IntersectRect(&moved, &dest, &source))
    return;
  if (root->scroll_pending && EqualRect(&root->scroll_dest, &moved)) {
    /* The second scroll keeps old pixels only where its own source lies in
     * the first one's rectangle: moved & (moved + (dx, dy)), which now
     * holds what was at itself - the summed translation. The rest of the
     * rectangle is damage. */
    int sx = root->scroll_dx + dx, sy = root->scroll_dy + dy;
    RECT shifted = moved, keep;
    OffsetRect(&shifted, dx, dy);
    if ((sx || sy) && sx >= -DESK_SCROLL_MAX && sx <= DESK_SCROLL_MAX && sy >= -DESK_SCROLL_MAX &&
        sy <= DESK_SCROLL_MAX && IntersectRect(&keep, &moved, &shifted)) {
      struct u32_region rest = {.r = {moved}, .n = 1};
      u32_region_sub(&rest, keep);
      for (UINT i = 0; i < rest.n; i++)
        u32_region_add(&root->damage, rest.r[i]);
      root->scroll_dest = keep;
      root->scroll_dx = sx;
      root->scroll_dy = sy;
      return;
    }
  }
  if (root->scroll_pending)
    u32_region_add(&root->damage, root->scroll_dest);
  root->scroll_pending = 0;
  if (!dx && !dy) {
    u32_region_add(&root->damage, moved);
    return;
  }
  root->scroll_pending = 1;
  root->scroll_dest = moved;
  root->scroll_dx = dx;
  root->scroll_dy = dy;
}
/* The pending scroll of root w as DESK_SCROLL; FALSE leaves it as damage.
 * The desktop clips a combined scroll to the part whose source is still in
 * the surface; the message itself must name a source inside it. */
static BOOL send_scroll(struct u32_window *w) {
  RECT dest = w->scroll_dest, source = dest, bounds = {0, 0, (LONG)w->surface.width, (LONG)w->surface.height};
  w->scroll_pending = 0;
  OffsetRect(&source, -w->scroll_dx, -w->scroll_dy);
  if (IntersectRect(&source, &source, &bounds)) {
    OffsetRect(&source, w->scroll_dx, w->scroll_dy);
    RECT moved;
    if (IntersectRect(&moved, &dest, &source)) {
      uint8_t data[DESK_SCROLL_BYTES];
      desk_put32(data, (uint32_t)moved.left);
      desk_put32(data + 4, (uint32_t)moved.top);
      desk_put32(data + 8, (uint32_t)(moved.right - moved.left));
      desk_put32(data + 12, (uint32_t)(moved.bottom - moved.top));
      desk_put32(data + 16, (uint32_t)w->scroll_dx);
      desk_put32(data + 20, (uint32_t)w->scroll_dy);
      if (u32_wire(w, DESK_SCROLL, data, sizeof(data), -1)) {
        /* The rest of the rectangle (no source in the surface) is damage. */
        struct u32_region rest = {.r = {dest}, .n = 1};
        u32_region_sub(&rest, moved);
        for (UINT i = 0; i < rest.n; i++)
          u32_region_add(&w->damage, rest.r[i]);
        u32_display_drawn(w, moved); /* fx-hltrain */
        u32_display_gdi_damage(w, moved);
        return 1;
      }
    }
  }
  u32_region_add(&w->damage, dest);
  return 0;
}
/* fx-claude-w32ui: the pacing (one DESK_DAMAGE batch per 17 ms) only
 * coalesces frames while the thread keeps drawing. Windows 98 USER/GDI puts
 * the bits of a released DC on screen at once; here the desktop composes
 * the shared surface at its own frame rate, so holding damage buys nothing
 * once the thread stops drawing. A thread about to block in its message
 * wait, or finding its queue empty, publishes what it has (u32_flush_now):
 * before, the controls of a dialog painted within 17 ms of its first frame
 * stayed invisible until the next event (a pointer move) woke the thread. */
/* fx-hlplay: what the DCs a program still holds on ROOT have drawn joins
 * its damage. Windows 98 GDI writes a window DC's output to the screen at
 * once; Wine 10.0 publishes a window surface while its DC stays held
 * (dibdrv/dc.c unlock_surface after FLUSH_PERIOD, dce.c
 * flush_window_surfaces when the thread is idle). Quake-lineage engines
 * (Half-Life's software renderer through SciTech MGL's windowed DC) and
 * CS_OWNDC windows keep one DC for the whole session: without this their
 * frames never reached the screen except through unrelated repaints.
 * FALSE when a DC of ROOT holds drawing that could not be taken. */
static BOOL painting(const struct u32_window *root) {
  for (UINT i = 0; i < 64; i++)
    if (dcs[i].dc && dcs[i].root == root->handle && dcs[i].paint)
      return 1;
  return 0;
}
static BOOL harvest_held(struct u32_window *root) {
  if (!root->dcs)
    return 1;
  if (!u32_gdi || u32_gdi->version < 5 || !u32_gdi->touched)
    return 0;
  BOOL all = 1;
  for (UINT i = 0; i < 64; i++) {
    if (!dcs[i].dc || dcs[i].root != root->handle)
      continue;
    RECT r[U32_RECTS];
    UINT n = u32_gdi->touched(dcs[i].dc, r, U32_RECTS, 0);
    if (n > U32_RECTS) {
      all = 0;
      continue;
    }
    for (UINT k = 0; k < n; k++)
      u32_region_add(&root->damage, r[k]);
    /* A long WM_PAINT can complete several blits before EndPaint. Harvest
     * them into held damage, never the front, and renew only on new pixels. */
    if (n && !u32_gdi_tracks_writes()) paint_progress(root,dcs[i].hwnd);
  }
  return all;
}
/* fx-w32resize: while a move/size step paints (u32_sizemove_step) nothing is
 * published: the window's erase and its children's paints reach the desktop
 * as one update, never a frame with the background erased and the controls
 * not yet drawn. */
UINT u32_flush_hold;
/* fx-hlmenu4 (T23 upd13r boot 151, Half-Life's launcher under its
 * 640x480x16 lease: "the menu flashes while it is drawn after a switch and
 * while it is used"). A page of the launcher is a 640x480 dialog whose
 * background, owner-drawn buttons (one WM_DRAWITEM each, loading their
 * bitmaps: "[user32] resource module=... type=6" per button), list and
 * scroll bar paint in separate WM_PAINT dispatches; a hovered button is
 * erased (WM_ERASEBKGND, also outside BeginPaint: u32_erase_window) and
 * painted in its own WM_PAINT. Each EndPaint or held DC published its piece
 * at the next 17 ms frame, so the leased screen showed the page assembling
 * piece by piece and a hovered button erased before it was drawn again.
 * Windows 98 has no such intermediate picture worth a frame: the erase and
 * the paint of one update run back to back in the application's thread
 * (BeginPaint: "If the update region is marked for erasing, BeginPaint
 * sends a WM_ERASEBKGND message to the window"; "BeginPaint sets the update
 * region of a window to NULL"; "The system sends the message only if there
 * are no other messages in the application message queue", so every
 * pending paint of a window tree runs before the thread waits again:
 * learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-beginpaint
 * and .../win32/gdi/the-wm-paint-message). While this process holds the lease, a top-level window's
 * pieces are therefore published once no visible window of its tree has
 * an update region, an internal paint or a frame left to paint, so a whole
 * update reaches the screen as one frame. A paint that makes no progress
 * for PAINT_HOLD_MS still escapes (including an open, blocked BeginPaint).
 * A page completing successive control paints keeps the previous picture. */
#define PAINT_HOLD_MS 200u
static UINT paint_hold_records, paint_stall_records;
/* Holds that delayed a publication by at least one frame (17 ms), those that
 * ran out, and the longest (host fixtures read them). */
UINT u32_paint_holds, u32_paint_hold_expired, u32_paint_hold_max_ms;
/* Tick zero uses 1 as the nonzero hold sentinel. Do not interpret that
 * one-tick future value as a hold lasting UINT_MAX milliseconds. */
static DWORD paint_hold_elapsed(DWORD now, DWORD start) {
  DWORD elapsed=now-start;
  return (int32_t)elapsed<0 ? 0 : elapsed;
}
/* fx-hlfps: whether some window may have a paint wait. Only
 * tree_paint_pending starts one (paint_wait_at from zero; the progress and
 * pause stamps are set only while it is nonzero, and every clear zeroes the
 * three together); a pass that finds none left clears it. Without a wait,
 * the clears and the deadline scans below have nothing to visit. */
static BOOL paint_waits;
static void paint_wait_clear(struct u32_window *root) {
  /* fx-hlfps: only a window with a wait to clear needs its root (boot 190:
   * u32_root was user32's largest bucket; every unpaintable top-level
   * window ran this for every slot at every presenter pass). */
  if (paint_waits) {
    BOOL left=0;
    U32_EACH_WINDOW(i) {
      struct u32_window *w=&u32_windows[i];
      if (!w->paint_wait_at && !w->paint_wait_progress_at && !w->paint_wait_paused_at) continue;
      if (u32_root(w)==root) w->paint_wait_at=w->paint_wait_progress_at=w->paint_wait_paused_at=0;
      else left=1;
    }
    paint_waits=left;
  }
  root->paint_build_since=0;
}
/* fx-hlreturn: a page under construction. A program can build a page inside
 * one handler: it erases the background again (RedrawWindow with
 * RDW_ERASENOW, outside WM_PAINT) for each control it shows and draws, and
 * returns to its message loop only at the end. A control whose WM_PAINT is
 * still queued then is not a stopped paint: its thread has not asked for a
 * message yet, and what is on the surface under it was just replaced. Its
 * 200 ms bound released that page in pieces for the 1.3 s the program still
 * needed (trial hl184.log 1586-1812: paint-stall hwnd=77844 at hold 583 ms,
 * complete at 1913 ms; background with empty bands, then row after row).
 * The GDI primary of Windows 98 shows the same order of drawing, in a
 * fraction of that time; the previous picture stays here, as it does for a
 * page painted from the message loop.
 * Only a window erased again while its tree still waits is being built: one
 * erase (a show, an invalidation) leaves the 200 ms bound as it is. Each
 * further erase keeps its queued descendants waiting PAINT_BUILD_MS, never
 * longer than PAINT_BUILD_MAX_MS after the first one since the tree
 * was complete (a control that is never painted under an animated
 * background), and never an open BeginPaint, a window's own drawing or the
 * absolute first-show bound (paint_hold). */
#define PAINT_BUILD_MS 500u
#define PAINT_BUILD_MAX_MS 3000u
static void paint_build_mark(struct u32_window *w) {
  struct u32_window *root=u32_root(w);
  DWORD now=u32_ticks();
  if (!root) return;
  BOOL held=0;
  for (UINT i=0;i<u32_window_end && !held;i++)
    held=u32_windows[i].handle && u32_windows[i].paint_wait_at && u32_root(&u32_windows[i])==root;
  if (!held || !root->paint_build_since) root->paint_build_since=now ? now : 1u;
  w->paint_build_at=w->paint_build_seen==root->paint_build_since ? (now ? now : 1u) : 0;
  w->paint_build_seen=root->paint_build_since;
}
/* Milliseconds the queued window W may still wait for its page, or 0. */
static DWORD paint_build_left(const struct u32_window *w, DWORD now) {
  const struct u32_window *root=u32_root((struct u32_window *)w);
  if (!root || !root->paint_build_since) return 0;
  DWORD total=paint_hold_elapsed(now,root->paint_build_since),left=0;
  if (total>=PAINT_BUILD_MAX_MS) return 0;
  for (const struct u32_window *p=u32_window(w->parent);p;p=u32_window(p->parent)) {
    DWORD quiet=p->paint_build_at ? paint_hold_elapsed(now,p->paint_build_at) : PAINT_BUILD_MS;
    if (quiet<PAINT_BUILD_MS && PAINT_BUILD_MS-quiet>left) left=PAINT_BUILD_MS-quiet;
  }
  return left<PAINT_BUILD_MAX_MS-total ? left : PAINT_BUILD_MAX_MS-total;
}
/* A GUI thread paints its page serially. Time spent queued behind its
 * current paint is not a stalled control. Track every open paint and the
 * first queued window of each GUI thread independently. All queued windows
 * wait for an open paint on their own thread, including other top-level
 * trees. Readiness is per tree, but scheduling belongs to the GUI thread.
 * Advancing to the next window starts its bound; repainting a sibling
 * never renews the window which already blocks that thread's page. */
/* Scoped to a completed software-GL frame's GDI transaction below. The
 * application's queued client WM_PAINT remains queued, but does not make
 * that already-complete client image unfinished. */
static const struct u32_window *gl_completed_frame;
static BOOL tree_paint_pending(struct u32_window *root, DWORD now, BOOL *holding, BOOL *expired) {
  /* These flags only hold 0/1. Keep scratch private to this invocation
   * (including reentrant publication) without four DWORDs per window. */
  uint8_t open[U32_WINDOWS], pending_window[U32_WINDOWS];
  uint8_t waiting[U32_WINDOWS], paused[U32_WINDOWS];
  struct { DWORD tid; UINT next; } threads[U32_THREADS];
  UINT count=0;
  /* fx-hlfps: the slots in use only (every index below is a live window's,
   * under u32_window_end), and the loops visit live windows only. */
  UINT used=u32_window_end<U32_WINDOWS ? u32_window_end : U32_WINDOWS;
  w32_fill(open,0,used);w32_fill(pending_window,0,used);w32_fill(waiting,0,used);w32_fill(paused,0,used);
  /* A synchronous erase often calls BeginPaint/EndPaint itself. Its
   * complete lifetime must be visible even when no presenter ran while
   * the DC was open, and until the callback has returned to USER. */
  U32_EACH_WINDOW(i) {
    struct u32_window *w=&u32_windows[i];
    if (w->handle && w->paint_callback_depth && w->redraw && u32_paintable(w) && !IsIconic(w->handle)) open[i]=1;
  }
  for (UINT i=0;i<64;i++) if (dcs[i].dc && dcs[i].paint && dcs[i].root) {
    struct u32_window *w=u32_window(dcs[i].hwnd);
    if (w && w->redraw && u32_paintable(w) && !IsIconic(w->handle)) open[w-u32_windows]=1;
  }
  BOOL pending=0,any_open=0;
  U32_EACH_WINDOW(i) any_open|=open[i];
  U32_EACH_WINDOW(i) {
    struct u32_window *w=&u32_windows[i];
    if (!w->handle || w->destroying || !w->redraw || (!open[i] && !u32_needs_paint(w)) ||
        !u32_paintable(w) || IsIconic(w->handle)) continue;
    if (w==gl_completed_frame && !open[i]) {
      RECT insets;u32_client_insets(w,&insets);
      if (!w->nc_pending || (!insets.left && !insets.top && !insets.right && !insets.bottom)) continue;
    }
    pending_window[i]=1;
    if (u32_root(w)==root) pending=1;
    if (open[i]) {waiting[i]=1;continue;}
    BOOL behind=0;
    if (any_open)
      U32_EACH_WINDOW(j)
        if (open[j] && u32_windows[j].tid==w->tid) {behind=1;break;}
    if (behind) {paused[i]=1;continue;}
    UINT t=0;
    while (t<count && threads[t].tid!=w->tid) t++;
    if (t==count) {
      if (count==U32_THREADS) {waiting[i]=1;continue;} /* still bounded for malformed identities */
      threads[count].tid=w->tid;threads[count].next=i;count++;
    } else if (w->paint_wait_at && !u32_windows[threads[t].next].paint_wait_at)
      threads[t].next=i; /* a newly invalidated sibling cannot displace the stopped window */
  }
  for (UINT t=0;t<count;t++) waiting[threads[t].next]=1;
  U32_EACH_WINDOW(i) {
    struct u32_window *w=&u32_windows[i];
    if (!w->handle) continue;
    /* fx-hlfps: the exchange only when GDI wrote (a locked exchange per
     * window per pass otherwise; a write after the load is taken by the next
     * pass, as one after the exchange would be). */
    DWORD written=__atomic_load_n(&w->paint_write_at,__ATOMIC_ACQUIRE) ?
        __atomic_exchange_n(&w->paint_write_at,0,__ATOMIC_ACQ_REL) : 0;
    if (written) {
      struct u32_window *owner=u32_root(w);
      if (owner && owner->paint_hold_at) owner->paint_progress_at=written;
      if (w->paint_wait_at) w->paint_wait_progress_at=written;
    }
    if (paused[i]) {
      if (w->paint_wait_at && !w->paint_wait_paused_at) w->paint_wait_paused_at=now ? now : 1u;
      continue;
    }
    if (!waiting[i]) {
      /* fx-hlfps: no store to a record with no wait (every window, every pass) */
      if (w->paint_wait_at || w->paint_wait_progress_at || w->paint_wait_paused_at)
        w->paint_wait_at=w->paint_wait_progress_at=w->paint_wait_paused_at=0;
      continue;
    }
    if (w->paint_wait_paused_at) {
      DWORD pause=paint_hold_elapsed(now,w->paint_wait_paused_at);
      w->paint_wait_at+=pause;
      if (!w->paint_wait_at) w->paint_wait_at=1u;
      /* Harvest can already have seen new pixels from a paint which just
       * resumed this thread. Those pixels start a fresh bound at NOW. */
      if (w->paint_wait_progress_at &&
          (int32_t)(w->paint_wait_progress_at-w->paint_wait_paused_at)<=0) {
        w->paint_wait_progress_at+=pause;
        if (!w->paint_wait_progress_at) w->paint_wait_progress_at=1u;
      }
      w->paint_wait_paused_at=0;
    }
    if (!w->paint_wait_at) {
      w->paint_wait_at=now ? now : 1u;
      paint_waits=1; /* fx-hlfps */
      w->paint_wait_progress_at=0;
    }
  }
  /* A queued page in another tree cannot run while this thread's painter
   * runs. It inherits that scheduling dependency, never its deadline: once
   * it can run, its own remaining no-progress bound resumes. Inspect every
   * blocker so a stopped painter cannot release a progressing peer. */
  if (pending) U32_EACH_WINDOW(i) {
    struct u32_window *w=&u32_windows[i];
    if (!pending_window[i] || u32_root(w)!=root) continue;
    U32_EACH_WINDOW(j) {
      struct u32_window *blocker=&u32_windows[j];
      if (!waiting[j] || blocker->tid!=w->tid) continue;
      DWORD idle=paint_hold_elapsed(now,blocker->paint_wait_progress_at ?
          blocker->paint_wait_progress_at : blocker->paint_wait_at);
      if (idle>=PAINT_HOLD_MS && !open[j] && paint_build_left(blocker,now)) {
        *holding=1;
      } else if (idle>=PAINT_HOLD_MS) {
        if (!*expired && !root->paint_hold_timed_out && paint_stall_records<16) {
          extern int wsprintfA(char *,const char *,...);
          char line[160];paint_stall_records++;
          wsprintfA(line,"[user32] paint-stall hwnd=%u root=%u tid=%u idle_ms=%u open=%u",
              U32_PTR(blocker->handle),U32_PTR(root->handle),blocker->tid,idle,open[j] ? 1u : 0u);
          u32_debug_line(line);
        }
        *expired=1;
      } else *holding=1;
    }
  }
  return pending;
}
/* Check both sides of synchronous paint calls. A queued sibling cannot
 * run during them. Observing only ReleaseDC charged all of a short erase
 * against that sibling, since the DC was already gone by then.
 * On return retry publication after retiring the callback. EndPaint's
 * own attempt still saw the callback, and the caller need never pump. */
void u32_paint_callback(HWND h, BOOL enter) {
  U32_GUARD;
  struct u32_window *w=u32_window(h);
  if (!w && enter) return;
  /* A callback may destroy its own window. Its return still resumes
   * eligible paints on the executing thread; the dead handle owns none. */
  DWORD tid=w ? w->tid : u32_tid();
  struct u32_window *root=u32_root(w);
  if (enter) u32_paint_show_ready(root);
  if (enter) w->paint_callback_depth++;
  else if (w && w->paint_callback_depth) w->paint_callback_depth--;
  DWORD now=u32_ticks();
  BOOL active=0,open[U32_WINDOWS]={0};
  U32_EACH_WINDOW(i)
    if (u32_windows[i].handle && u32_windows[i].tid==tid && u32_windows[i].paint_callback_depth)
      open[i]=active=1;
  for (UINT i=0;i<64;i++) if (dcs[i].dc && dcs[i].paint) {
    struct u32_window *p=u32_window(dcs[i].hwnd);
    if (p && p->tid==tid) open[p-u32_windows]=active=1;
  }
  U32_EACH_WINDOW(i) {
    struct u32_window *p=&u32_windows[i];
    if (!paint_waits) break; /* fx-hlfps: no window waits */
    if (!p->handle || p->tid!=tid || !p->paint_wait_at || open[i]) continue;
    if (active) {
      if (!p->paint_wait_paused_at) p->paint_wait_paused_at=now ? now : 1u;
    } else if (p->paint_wait_paused_at) {
      DWORD pause=paint_hold_elapsed(now,p->paint_wait_paused_at);
      p->paint_wait_at+=pause;
      if (!p->paint_wait_at) p->paint_wait_at=1u;
      if (p->paint_wait_progress_at && (int32_t)(p->paint_wait_progress_at-p->paint_wait_paused_at)<=0) {
        p->paint_wait_progress_at+=pause;
        if (!p->paint_wait_progress_at) p->paint_wait_progress_at=1u;
      }
      p->paint_wait_paused_at=0;
    }
  }
  if (!enter && (!w || !open[w-u32_windows]) &&
      (!root || root->damage.n || root->scroll_pending || root->paint_hold_at || root->dcs || root->paint_first_busy)) {
    DWORD saved=GetLastError();
    u32_flush_now();
    SetLastError(saved);
  }
}
void u32_paint_show_ready(struct u32_window *w) {
  if (!w || !w->paint_first_show || !(w->style&WS_VISIBLE)) return;
  w->paint_show_ready=1;
  if (!w->paint_first_show_at) {
    DWORD now=u32_ticks();
    w->paint_first_show_at=now ? now : 1u;
  }
  /* A paced flush may not run at all during this callback. Starting the
   * eligible show itself schedules the independent deadline scan. */
  DWORD elapsed=paint_hold_elapsed(u32_ticks(),w->paint_first_show_at);
  u32_presentation_arm(elapsed<PAINT_HOLD_MS ? PAINT_HOLD_MS-elapsed : 0);
}
void u32_paint_show_done(HWND *h) {
  struct u32_window *w=*h ? u32_window(*h) : 0;
  *h=0; /* an explicit completion also disarms the scope cleanup */
  if (!w) return;
  DWORD now=u32_ticks(),start=w->paint_show_at;
  w->paint_show_pending=0;
  /* Freeze the scope before position/WinEvent callbacks, without renewing
   * its paint deadline or performing serial admission under USER. */
  u32_defer_first_show(w->handle,w->tid,start,now,!!(w->style&WS_VISIBLE));
}
static BOOL paint_hold(struct u32_window *root, DWORD now) {
  BOOL first_due=root->paint_first_show && root->paint_first_show_at &&
      paint_hold_elapsed(now,root->paint_first_show_at)>=PAINT_HOLD_MS;
  if (!first_due && !root->paint_first_busy && root->paint_batch_depth &&
      paint_hold_elapsed(now,root->paint_batch_at)<PAINT_HOLD_MS) {
    u32_presentation_arm(PAINT_HOLD_MS-paint_hold_elapsed(now,root->paint_batch_at));
    return 1;
  }
  BOOL expired=0, holding=0;
  BOOL leased=u32_display_leased() || root->paint_buffered || root->paint_first_show;
  /* A retained page can still depend on this thread's ordinary windows
   * after CDS(NULL). They publish normally, but must not erase the queue
   * scheduler's per-window selection while that page is waiting. */
  if (!leased) return 0;
  /* A placement pump can offer a surface before any update exists. Bound
   * that hold from the first attempt too. No zero-clock early return and
   * no charging the preceding desktop transaction to a queued child. */
  BOOL setup=root->paint_first_show && root->paint_show_pending && !root->paint_show_ready;
  /* Placement has not installed its initial update regions yet. There is
   * no eligible paint turn to time. A nested show or actual paint entry
   * sets readiness itself; a completed callback can never remain here.
   * Do not charge a slow desktop RPC against the following first paint. */
  if (setup) return 1;
  BOOL pending=tree_paint_pending(root,now,&holding,&expired);
  /* Wine 10.0 dce.c:748-764 also flushes a busy client. The desktop copy
   * retires paint_first_show before the lease presenter checks readiness
   * again. Let that same busy paint through until its tree drains, even
   * if it writes again between the copy and the screen transfer. */
  root->paint_first_busy=pending && (first_due || root->paint_first_busy) &&
      (root->paint_buffered || u32_display_leased());
  if (!pending || first_due || root->paint_first_busy) {
    /* Publication does not validate the window. A sibling tree on this
     * thread still waits behind the selected painter, including across
     * lease release. Retire its queue position only when it drains. */
    if (pending) root->paint_hold_timed_out=1;
    else paint_wait_clear(root);
    DWORD held = root->paint_hold_at ? paint_hold_elapsed(now,root->paint_hold_at) : 0;
    BOOL expired = root->paint_hold_timed_out;
    if (held >= 17) {
      u32_paint_holds++;
      if (expired) u32_paint_hold_expired++;
      if (held > u32_paint_hold_max_ms) u32_paint_hold_max_ms = held;
      /* Trial evidence, bounded: the first 16 holds, then only expired ones (16 more). */
      if (paint_hold_records < 16 || (expired && paint_hold_records < 32)) {
        paint_hold_records++;
        extern int wsprintfA(char *, const char *, ...);
        char line[160];
        DWORD idle=paint_hold_elapsed(now,root->paint_progress_at ? root->paint_progress_at : root->paint_hold_at);
        wsprintfA(line, "[user32] paint-hold hwnd=%u ms=%u expired=%u holds=%u idle_ms=%u", U32_PTR(root->handle), (UINT)held,
                  expired ? 1u : 0u, u32_paint_holds,(UINT)idle);
        u32_debug_line(line);
      }
    }
    u32_paint_page_hold(root,held);
    root->paint_hold_at = 0;
    root->paint_progress_at = 0;
    root->paint_hold_timed_out = 0;
    return 0;
  }
  if (!root->paint_hold_at) {
    root->paint_hold_at = now ? now : 1u;
    root->paint_progress_at = 0;
    root->paint_hold_timed_out = 0;
  }
  if (expired) root->paint_hold_timed_out=1;
  /* A stopped window ceases to hold only itself. Another window can still
   * be making progress, or have a fresh queued paint, in this same tree. */
  if (holding) u32_presentation_arm(u32_paint_hold_due());
  return holding;
}
/* Placement damage and another GUI thread can also invoke the presenter.
 * They must not publish the live surface between erase and WM_PAINT.
 * fx-hlmenu5 review H1: an open BeginPaint holds the presenter for at most
 * PAINT_HOLD_MS too, like a pending update. A WM_PAINT handler that blocks
 * between BeginPaint and EndPaint must not stop every other window of the
 * process (an MCI video, a finished page) for good. The independent USER
 * presenter and message waits share that deadline. */
BOOL u32_paint_tree_ready(struct u32_window *w, DWORD now) {
  if (!w->handle || w->parent || w->destroying) return 1;
  if (!w->redraw || !u32_paintable(w) || IsIconic(w->handle)) {
    paint_wait_clear(w);
    w->paint_hold_at=0;
    w->paint_progress_at=0;
    w->paint_hold_timed_out=0;
    w->paint_first_busy=0;
    return 1;
  }
  /* A GDI thread can finish drawing while another thread owns USER, so its
   * post-unlock flush cannot run. Harvest before inspecting deadlines, also
   * for painters in other trees: their GUI thread may hold this tree too.
   * This collects damage only; it neither publishes nor dispatches paint. */
  U32_EACH_WINDOW(i) {
    struct u32_window *p=&u32_windows[i];
    if (p->handle && !p->parent && p->dcs && !harvest_held(p)) return 0;
  }
  return !paint_hold(w,now);
}
BOOL u32_paint_ready(void) {
  DWORD now=u32_ticks();
  BOOL ready=1;
  /* fx-hlfps: one paint scan for the whole pass (display.c
   * u32_display_obscured answers each top-level window once): the pass
   * harvests GDI damage and times holds, it never places, restacks, shows
   * or activates a window, releases USER or runs a window procedure, so
   * no window is covered or uncovered while it lasts. Every child window
   * of every tree asked again for its root before (boot 190, Half-Life:
   * 2.2 million obscured tests in a host replay of 100,000 frames). */
  BOOL scan=!u32_paint_scanning();
  if (scan) u32_paint_scan(1);
  U32_EACH_WINDOW(i) /* fx-hlfps: an empty slot is ready */
    if (!u32_paint_tree_ready(&u32_windows[i],now)) ready=0;
  if (scan) u32_paint_scan(0);
  return ready;
}
/* Milliseconds until the first running hold runs out, or 0xffffffff when
 * none runs. Both the independent presenter and message waits use this
 * schedule. A busy or blocked painter needs no further GUI call. An expired
 * window's wait no longer bounds the message wait; other live blockers in
 * that tree still hold publication and contribute their own deadlines. */
DWORD u32_paint_hold_due(void) {
  DWORD now = u32_ticks(), due = 0xffffffffu;
  U32_EACH_WINDOW(i) {
    const struct u32_window *w=&u32_windows[i];
    BOOL batch=w->paint_batch_depth && (w->damage.n || w->scroll_pending || w->dcs);
    if (w->handle && batch && !w->destroying && IsWindowVisible(w->handle) && !IsIconic(w->handle)) {
      DWORD elapsed=paint_hold_elapsed(now,w->paint_batch_at);
      if (elapsed<PAINT_HOLD_MS && PAINT_HOLD_MS-elapsed<due) due=PAINT_HOLD_MS-elapsed;
    }
    if (!w->handle || w->parent || w->destroying || !w->paint_first_show ||
        (!w->paint_hold_at && !batch) || !w->paint_first_show_at ||
        !IsWindowVisible(w->handle) || IsIconic(w->handle)) continue;
    DWORD elapsed=paint_hold_elapsed(now,w->paint_first_show_at);
    DWORD remaining=elapsed>=PAINT_HOLD_MS ? 0 : PAINT_HOLD_MS-elapsed;
    if (remaining<due) due=remaining;
  }
  U32_EACH_WINDOW(i) {
    const struct u32_window *w = &u32_windows[i];
    if (!paint_waits) break; /* fx-hlfps: no window waits */
    if (!w->handle || w->destroying || !w->paint_wait_at || w->paint_wait_paused_at)
      continue;
    const struct u32_window *root=u32_root((struct u32_window *)w);
    if (!root || !IsWindowVisible(w->handle) || IsIconic(root->handle)) continue;
    DWORD held = paint_hold_elapsed(now,w->paint_wait_progress_at ? w->paint_wait_progress_at : w->paint_wait_at);
    DWORD left = held >= PAINT_HOLD_MS ? paint_build_left(w,now) : PAINT_HOLD_MS - held;
    if (left && left < due)
      due = left;
  }
  return due;
}
DWORD u32_presentation_due(void) {
  BOOL pending=0;
  U32_EACH_WINDOW(i) {
    const struct u32_window *w=&u32_windows[i];
    if (w->handle && !w->parent && !w->destroying && w->redraw &&
        !(w->paint_first_show && w->paint_show_pending && !w->paint_show_ready) &&
        (w->damage.n || w->scroll_pending) &&
        IsWindowVisible(w->handle) && !IsIconic(w->handle)) {pending=1;break;}
  }
  DWORD due=u32_paint_hold_due();
  DWORD display=u32_display_gdi_due();
  if (display<due) due=display;
  if (!pending && due==0xffffffffu) return due;
  /* Exact holds sleep until their boundary. GDI busy, a retained DC, a
   * guarded backing-store replacement or failed transport retries at one
   * frame, rather than losing its last notification or spinning at zero. */
  return due==0xffffffffu ? 17u : due ? due : 1u;
}
static void flush(BOOL force) {
  if (u32_flush_hold)
    return;
  DWORD now = u32_ticks();
  if (!force && (int32_t)(now - next_frame) < 0) {
    /* A callback can EndPaint and then block before the next paced frame.
     * Do not leave its first deadline unobserved until another GUI call. */
    U32_EACH_WINDOW(i) {
      const struct u32_window *w=&u32_windows[i];
      if (w->handle && !w->parent && !w->destroying &&
          !(w->paint_first_show && w->paint_show_pending && !w->paint_show_ready) &&
          (w->damage.n || w->scroll_pending || w->dcs) && w->redraw &&
          IsWindowVisible(w->handle) && !IsIconic(w->handle)) {
        DWORD hold=u32_paint_hold_due(),frame=(DWORD)(next_frame-now);
        u32_presentation_arm(hold<frame ? hold : frame);break;
      }
    }
    return;
  }
  /* Observe queued work even when it has no damage yet. After CDS(NULL)
   * there is no leased presenter to do this scan: a hide/show can otherwise
   * lose an eligible wait behind another tree's open paint. */
  U32_EACH_WINDOW(i) if (u32_windows[i].handle &&
      (u32_windows[i].paint_buffered || u32_windows[i].paint_first_show)) {
    (void)u32_paint_ready();
    break;
  }
  BOOL any = 0;
  U32_EACH_WINDOW(i) {
    struct u32_window *w = &u32_windows[i];
    /* fx-turncost: a window with no update, no scroll and no DC (nothing to
     * harvest) sends nothing whatever its visibility; PeekMessage flushes
     * on every empty call, and IsWindowVisible walks the parents. */
    if (!w->handle || (!w->damage.n && !w->scroll_pending && !w->dcs))
      continue;
    /* q3exec2: a window being destroyed sends nothing more. DestroyWindow
     * waits for the desktop's DESK_CLOSE answer while pumping, and a frame
     * update flushed during that wait reached the desktop after the window
     * was gone: the desktop then dropped the program's whole connection. */
    if (!w->handle || !w->wire || w->destroying || !w->redraw ||
        !IsWindowVisible(w->handle) || IsIconic(w->handle))
      continue;
    /* A leased BeginPaint is bounded by its own deadline below. Harvest
     * first, so new pixels extend only that paint's bound; after expiry
     * its damage must reach the presenter even while the DC stays open. */
    if (w->dcs && (!harvest_held(w) || (!u32_display_leased() && !w->paint_buffered && !w->paint_first_show && painting(w))))
      continue;
    if (paint_hold(w, now)) /* fx-hlmenu4: the tree's pending paints first */
      continue;
    if ((w->damage.n || w->scroll_pending) && !u32_display_publish(w)) continue;
    UINT sent = 0;
    if (w->scroll_pending && send_scroll(w))
      any = 1;
    /* fx-hlvideo: while this process holds the full-screen lease, the same
     * GDI updates also reach the leased screen (display.c). */
    for (UINT k = 0; k < w->damage.n; k++) {
      u32_display_drawn(w, w->damage.r[k]); /* fx-hltrain */
      u32_display_gdi_damage(w, w->damage.r[k]);
    }
    /* fx-hlplay round 2: a primary window draws on the screen copy, not on
     * its window surface; the desktop gets the whole surface when it stops
     * (display.c primary_leave). */
    if (u32_display_primary(w)) {
      if (w->damage.n)
        any = 1; /* the same 17 ms pacing as a published frame */
      w->damage.n = 0;
      if (!w->paint_hold_at && w->paint_first_show) {
        w->paint_first_show=0;w->paint_first_show_at=0;(void)u32_display_target(w);
      }
      continue;
    }
    u32_region_coalesce(&w->damage, U32_WIRE_RECTS); /* fx-uiperf */
    for (; sent < w->damage.n; sent++) {
      RECT r = w->damage.r[sent];
      uint8_t data[16];
      desk_put32(data, r.left);
      desk_put32(data + 4, r.top);
      desk_put32(data + 8, r.right - r.left);
      desk_put32(data + 12, r.bottom - r.top);
      if (!u32_wire(w, DESK_DAMAGE, data, 16, -1))
        break;
      any = 1;
    }
    if (sent) {
      for (UINT j = sent; j < w->damage.n; j++)
        w->damage.r[j - sent] = w->damage.r[j];
      w->damage.n -= sent;
      if (!w->damage.n) {
        if (!w->paint_hold_at && w->paint_first_show) {
          w->paint_first_show=0;w->paint_first_show_at=0;(void)u32_display_target(w);
        }
        u32_paint_page_desktop(w);
      }
    }
  }
  if (any)
    next_frame = now + 17;
  u32_display_gdi_present();
  DWORD due=u32_presentation_due();
  if (due!=0xffffffffu) u32_presentation_arm(due);
}
void u32_flush(void) { flush(0); }
void u32_flush_now(void) { flush(1); }
/* fx-hlplay: GDI drew on a window DC (gdi_bridge.c drawn, run after the GDI
 * call released its lock). The drawing thread publishes it at the paced
 * frame interval, as Wine's windrv unlock_surface does after FLUSH_PERIOD;
 * never from inside USER (USER's own GDI calls publish at ReleaseDC and
 * EndPaint). FALSE: nothing was published, keep the request. */
BOOL u32_held_drawn(void) {
  /* Any GDI caller runs this (a DllMain under the loader lock, a thread
   * another USER call waits for): take USER only if it is free. */
  if (!u32_try_lock()) {
    if (__atomic_load_n(&u32_lock_owner,__ATOMIC_ACQUIRE)!=u32_tid())
      u32_presentation_drawn();
    return 0;
  }
  DWORD now=u32_ticks();
  BOOL due = (int32_t)(now - next_frame) >= 0;
  if (due)
    flush(0);
  else U32_EACH_WINDOW(i) {
    const struct u32_window *w=&u32_windows[i];
    if (w->handle && !w->parent && w->dcs && !w->destroying && w->redraw &&
        IsWindowVisible(w->handle) && !IsIconic(w->handle)) {
      DWORD hold=u32_paint_hold_due(),frame=(DWORD)(next_frame-now);
      u32_presentation_arm(hold<frame ? hold : frame);break;
    }
  }
  u32_unlock(0);
  return due;
}
/* fx-hlrun: erasing before painting. Windows sends WM_ERASEBKGND outside
 * WM_PAINT when a window is shown, resized or uncovered (SetWindowPos
 * without SWP_DEFERERASE, RDW_ERASENOW, WM_SYNCPAINT): the DC is clipped to
 * the update region, the erase flag is cleared first and the update region
 * stays pending, so a WM_ERASEBKGND handler that calls BeginPaint itself
 * (MFC programs: Half-Life's launcher and CD menu draw their whole
 * background that way) still paints the region and validates it. An erase
 * the window did not handle (FALSE) is reported later as fErase. Wine 10.0
 * dlls/win32u/dce.c erase_now/send_erase and window.c set_window_pos;
 * server/window.c get_update_region (UPDATE_ERASE clears PAINT_ERASE only)
 * and get_child_update_flags (children only below parents that clip them,
 * unless RDW_ALLCHILDREN). */
void u32_erase_window(HWND h) {
  struct u32_window *w = u32_window(h);
  /* fx-t31-ddraw: no synchronous WM_ERASEBKGND for a window that is not
   * visible (GetUpdateRect/GetUpdateRgn with bErase, RDW_ERASENOW): Wine
   * 10.0 dlls/win32u/dce.c erase_now/send_ncpaint get no region from
   * server/window.c get_window_update_flags unless is_visible(). */
  if (!w || !IsWindowVisible(h) || IsIconic(h) || ancestor_paints_over(w))
    return;
  /* fx-bc-w32q round 6: a pending frame first (Wine erase_now: send_ncpaint,
   * then send_erase). */
  if (w->nc_pending) {
    u32_send_ncpaint(h);
    if (!(w = u32_window(h)))
      return;
  }
  if (w->erase != U32_ERASE_PENDING || !w->update.n)
    return;
  w->erase = 0;
  struct u32_region region = w->update;
  HDC dc = acquire(h, 0x10000, &region);
  if (!dc) {
    w->erase = U32_ERASE_PENDING;
    return;
  }
  BOOL handled = SendMessageA(h, WM_ERASEBKGND, (WPARAM)dc, 0) != 0;
  if ((w = u32_window(h)))
    paint_build_mark(w); /* fx-hlreturn: before the DC's release can publish */
  ReleaseDC(h, dc);
  /* area3d round 2: a WM_ERASEBKGND handler that called BeginPaint itself
   * (MFC programs) painted and validated the window here: it gets no
   * WM_PAINT for this update, so an owner-drawn control gets no
   * WM_DRAWITEM. Windows does the same for erase-now; the record says when
   * it happened (bounded, 48 per process). */
  if ((w = u32_window(h)) && !w->update.n && region.n) {
    static UINT records;
    if (records < 48) {
      records++;
      extern int wsprintfA(char *, const char *, ...);
      char line[120];
      wsprintfA(line, "[user32] erase-validated hwnd=%u parent=%u handled=%u", U32_PTR(h), U32_PTR(w->parent),
                (UINT)handled);
      u32_debug_line(line);
    }
  }
  if ((w = u32_window(h)) && !handled && !w->erase && w->update.n)
    w->erase = U32_ERASE_DELAYED;
}
/* fx-bc-w32q round 6: erasing and frame painting outside WM_PAINT wait
 * while an ancestor that does not clip its children still has to paint:
 * its WM_PAINT will paint over the window, which repaints after it (Wine
 * 10.0 server/window.c get_window_update_flags, "non-client painting must
 * be delayed if one of the parents is going to be repainted and doesn't
 * clip children"). comctl32's pager test: a child moved inside a pager of
 * an unpainted window gets no WM_NCPAINT or WM_ERASEBKGND (Windows
 * sequence set_child_seq). */
static BOOL ancestor_paints_over(const struct u32_window *w) {
  for (struct u32_window *p = u32_window(w->parent); p; p = u32_window(p->parent))
    if (!(p->style & WS_CLIPCHILDREN) && p->redraw && u32_needs_paint(p) && IsWindowVisible(p->handle))
      return 1;
  return 0;
}
static void erase_tree(HWND h, UINT flags, UINT depth) {
  struct u32_window *w = u32_window(h);
  if (!w || depth > 16 || !IsWindowVisible(h) || IsIconic(h))
    return;
  if (!depth && ancestor_paints_over(w))
    return;
  u32_erase_window(h);
  if (!(w = u32_window(h)) || (flags & 0x40 /* RDW_NOCHILDREN */) ||
      (!(flags & 0x80 /* RDW_ALLCHILDREN */) && !(w->style & WS_CLIPCHILDREN)))
    return;
  DWORD below = UINT32_MAX;
  for (UINT round = 0; round < U32_WINDOWS; round++) {
    struct u32_window *next = 0;
    for (UINT i = 0; i < u32_window_end; i++) {
      struct u32_window *c = &u32_windows[i];
      if (c->handle && c->parent == h && (c->style & WS_VISIBLE) && c->z < below && (!next || c->z > next->z))
        next = c;
    }
    if (!next)
      break;
    below = next->z;
    erase_tree(next->handle, flags, depth + 1);
    if (!u32_window(h))
      return;
  }
}
void u32_erase_now(HWND h, UINT flags) { erase_tree(h, flags, 0); }
/* fx-hlrun: RDW_UPDATENOW. The window gets its WM_PAINT first, then its
 * descendants that still need one, top of the z-order first: all of them
 * for RDW_ALLCHILDREN (UpdateWindow), otherwise only below windows that clip
 * their children (the others wait for their parent's WM_PAINT); none for
 * RDW_NOCHILDREN. Wine 10.0 dlls/win32u/dce.c update_now and
 * server/window.c get_child_update_flags; dlls/user32/win.c UpdateWindow is
 * RedrawWindow(RDW_UPDATENOW | RDW_ALLCHILDREN). */
static void update_now(HWND h, UINT flags, UINT depth) {
  struct u32_window *w = u32_window(h);
  /* fx-t31-ddraw: nothing is painted now in a window that is not visible
   * (it or an ancestor lacks WS_VISIBLE): Wine 10.0 server/window.c
   * get_window_update_flags returns no update flags unless is_visible(),
   * and redraw_window ("nothing to do") keeps no update region for it;
   * Microsoft UpdateWindow sends WM_PAINT only when the update region is
   * not empty. Hidden top-level windows still paint their own surface
   * from the queue (q3exec4 below), never synchronously from UpdateWindow,
   * RedrawWindow(RDW_UPDATENOW) or MoveWindow(TRUE): Half-Life's video
   * options dialog moves itself in WM_INITDIALOG, before it creates the
   * slider its WM_PAINT reads (img31c, hl.exe+00036900). */
  if (!w || depth > 16 || !IsWindowVisible(h))
    return;
  if (w->redraw && (w->update.n || w->nc_pending) && u32_paintable(w))
    SendMessageA(h, WM_PAINT, 0, 0);
  w = u32_window(h);
  if (!w || (flags & 0x40 /* RDW_NOCHILDREN */) || IsIconic(h) ||
      (!(flags & 0x80 /* RDW_ALLCHILDREN */) && !(w->style & WS_CLIPCHILDREN)))
    return;
  /* Each child once, highest z first; a callback may create or destroy
   * windows, so the next one is looked up again every time. */
  DWORD below = UINT32_MAX;
  for (UINT round = 0; round < U32_WINDOWS; round++) {
    struct u32_window *next = 0;
    for (UINT i = 0; i < u32_window_end; i++) {
      struct u32_window *c = &u32_windows[i];
      if (c->handle && c->parent == h && (c->style & WS_VISIBLE) && c->z < below && (!next || c->z > next->z))
        next = c;
    }
    if (!next)
      break;
    below = next->z;
    update_now(next->handle, flags, depth + 1);
    if (!u32_window(h))
      return;
  }
}
BOOL W32API UpdateWindow(HWND h) {
  U32_GUARD;
  struct u32_window *w = u32_window(h);
  if (!w)
    return u32_fail(1400);
  update_now(h, 0x80 /* RDW_ALLCHILDREN */, 0);
  return 1;
}
/* q3exec4: Windows paints only visible windows; a child that is hidden, or
 * whose parent is, keeps no pixels in the parent's surface.
 * fx-t31-ddraw (lead decision): the same holds for top-level windows. No
 * WM_PAINT is generated (queue, QS_PAINT, UpdateWindow) for a window that
 * is not visible: Wine 10.0 server/window.c get_window_update_flags returns
 * no flags unless is_visible(); Microsoft "Window Visibility": the system
 * does not draw a hidden window. The update region is kept, and showing the
 * window (ShowWindow, SetWindowPos SWP_SHOWWINDOW) invalidates it whole, so
 * its first WM_PAINT follows the show. A top-level window used to paint
 * here while hidden (its first frame ready at the show); Half-Life's video
 * options dialog then got WM_PAINT before its WM_INITDIALOG had created
 * what its WM_PAINT reads.
 * fx-wormsmatch: nor for a window nothing of which can be seen (a top-level
 * window completely covered by this process's windows above it, or off the
 * leased screen): Windows clips the update region to the visible region
 * (display.c u32_display_obscured). The update region is kept; the first
 * WM_PAINT follows what uncovers the window. */
/* fx-hlfps: IsWindowVisible's walk over this process's own records, without
 * the API's USER lock re-entry and its lookup of the window asked about
 * (u32_paintable's callers hold USER: the obscured test below reads the
 * window table unguarded). Every pass of the presenter and of the paint
 * selection asks it for every window still to paint (a host replay of a
 * GoldSrc frame with 26 hidden helper windows that keep their update
 * regions: 416 of its 571 handle lookups and a USER lock entry each). A
 * record whose handle is set is the one u32_window finds for it (runtime.c
 * enters it in the index when CreateWindowEx sets the handle and removes it
 * before u32_destroy clears it; host fixtures check that below). A parent
 * that is not one of these records (another process's window, the desktop
 * handle) is answered by the API itself, for the window asked about. */
static BOOL record_visible(const struct u32_window *w) {
  const struct u32_window *p = w;
  for (UINT i = 0; i < U32_WINDOWS; i++) {
    if (!(p->style & WS_VISIBLE))
      return 0;
    if (!p->parent)
      return 1;
    p = u32_window(p->parent);
    if (!p)
      break;
  }
  return IsWindowVisible(w->handle);
}
BOOL u32_paintable(struct u32_window *w) {
  if (!w->handle)
    return 0; /* IsWindowVisible(NULL) */
#ifdef W32_HOST_MODEL
  {
    extern BOOL u32_window_index_verify __attribute__((weak));
    if (&u32_window_index_verify && u32_window_index_verify && u32_window(w->handle) != w)
      __builtin_trap();
  }
#endif
  return record_visible(w) && !u32_display_obscured(w);
}
/* Invalidate, in WINDOW's client coordinates, every visible child of
 * WINDOW but SKIP that meets R, and their children, whatever their parents'
 * WS_CLIPCHILDREN says (a clipped parent does not repaint under them). */
static void expose_children(struct u32_window *window, RECT r, struct u32_window *skip) {
  POINT po = u32_origin(window);
  for (UINT i = 0; i < U32_WINDOWS; i++) {
    struct u32_window *c = &u32_windows[i];
    if (!c->handle || c == skip || c->parent != window->handle || !(c->style & WS_VISIBLE))
      continue;
    RECT box, hit;
    GetWindowRect(c->handle, &box);
    OffsetRect(&box, -po.x, -po.y);
    if (!IntersectRect(&hit, &r, &box))
      continue;
    RECT frame_hit = hit; /* fx-bc-w32q round 6: with its frame */
    OffsetRect(&frame_hit, -box.left, -box.top);
    POINT co = u32_origin(c);
    OffsetRect(&hit, po.x - co.x, po.y - co.y);
    InvalidateRect(c->handle, &hit, 1);
    u32_nc_invalidate(u32_window(c->handle), &frame_hit);
    expose_children(c, hit, skip);
  }
}
/* fx-wormsauto: Windows resizes a window whatever DCs a program holds on
 * it; the DCs then draw into the resized window (Microsoft Learn,
 * SetWindowPos; Wine 10.0 win32u/dce.c invalidate_dce recomputes busy DCs'
 * visible regions). USER used to defer the surface resize while any DC of the
 * window was out (u32_resize), and a program that keeps a DC (the Visual
 * Basic 5 runtime keeps one on each form) never got it: a form shrunk in
 * Form_Load kept its larger surface, whose lower part nobody painted (the
 * black band under the Worms Armageddon autorun's buttons). A resize may
 * proceed when every DC on the window is one USER can move to the new
 * surface: GetDC/GetDCEx/GetWindowDC/BeginPaint DCs tracked here; the
 * transient band DCs of USER's own drawing still defer it. */
BOOL u32_dcs_movable(struct u32_window *root) {
  if (!u32_gdi || u32_gdi->version < 4 || !u32_gdi->retarget || !u32_gdi->visible)
    return 0;
  UINT tracked = 0;
  for (UINT i = 0; i < 64; i++)
    if (dcs[i].dc && dcs[i].root == root->handle)
      tracked++;
  return tracked == root->dcs;
}
void u32_dcs_retarget(struct u32_window *root) {
  RECT bounds = {0, 0, (LONG)root->surface.width, (LONG)root->surface.height};
  const struct u32_surface *target=root->paint_surface.pixels ? &root->paint_surface : &root->surface;
  POINT ro = u32_surface_origin(root);
  for (UINT i = 0; i < 64; i++) {
    if (!dcs[i].dc || dcs[i].root != root->handle)
      continue;
    struct u32_window *w = u32_window(dcs[i].hwnd);
    u32_gdi->retarget(dcs[i].dc, target);
    if (!w || (w->parent && !IsWindowVisible(w->handle))) { /* fx-wormsmatch: hidden, not covered */
      u32_gdi->visible(dcs[i].dc, 0, 0);
      continue;
    }
    /* The window's client area in the new surface, as GetDC gives it. */
    RECT client;
    GetClientRect(w->handle, &client);
    POINT o = u32_origin(w);
    OffsetRect(&client, o.x - ro.x, o.y - ro.y);
    RECT visible;
    if (!IntersectRect(&visible, &client, &bounds))
      u32_gdi->visible(dcs[i].dc, 0, 0);
    else
      u32_gdi->visible(dcs[i].dc, &visible, 1);
  }
}
/* q3exec4 review: a DC acquired before its window (or an ancestor) was
 * hidden draws nothing more, as Windows updates busy DCs' visible regions;
 * a WM_PAINT handler that hides its window keeps its DC. */
static void hide_dcs(struct u32_window *w) {
  if (!u32_gdi || u32_gdi->version < 3 || !u32_gdi->visible)
    return;
  for (UINT i = 0; i < 64; i++)
    if (dcs[i].dc && dcs[i].hwnd &&
        ((w->parent && dcs[i].hwnd == w->handle) || IsChild(w->handle, dcs[i].hwnd)))
      u32_gdi->visible(dcs[i].dc, 0, 0);
}
/* Hiding a visible child exposes what lies beneath the rectangle it
 * occupied (OLD, in its parent's client coordinates; SetWindowPos may move
 * it in the same call): the parent and the siblings there repaint. Hiding
 * any window also empties the DCs it and its children still hold.
 * fx-winpos (MDI review, finding 2): without REDRAW (SWP_NOREDRAW) nothing
 * is repainted, "including any part of the parent window uncovered"
 * (Microsoft Learn, SetWindowPos); the DCs are emptied all the same. */
void u32_child_hidden(struct u32_window *w, RECT old, BOOL redraw) {
  struct u32_window *parent = u32_window(w->parent);
  if (parent && redraw) {
    struct u32_region exposed=u32_child_old_visible(w,old);
    for (UINT i=0;i<exposed.n;i++) {
      InvalidateRect(parent->handle,&exposed.r[i],1);
      expose_children(parent,exposed.r[i],w);
    }
  }
  hide_dcs(w);
}
/* fx-mdi: a visible child that moved, was resized or changed its place in
 * the stacking: what lay under its old rectangle BEFORE (parent client
 * coordinates) repaints, the parent and the siblings there, and the window
 * repaints whole at its new place, frame and children included. */
void u32_child_moved(struct u32_window *w, RECT before) {
  struct u32_window *parent = u32_window(w->parent);
  if (parent) {
    /* fx-bc-w32q round 6: the parent repaints only what the window no
     * longer covers, its old rectangle minus the new one (Wine 10.0
     * server/window.c expose_window: the old visible region minus the new
     * one, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN on the parent). A
     * change of stacking alone uncovers nothing of the parent; the
     * siblings under the old rectangle repaint, the window itself repaints
     * whole (USER does not move its bits). */
    RECT now = w->rect;
    struct u32_region exposed = w->paint_old_visible ? *w->paint_old_visible : u32_child_old_visible(w,before);
    u32_region_sub(&exposed, now);
    for (UINT i = 0; i < exposed.n; i++) {
      InvalidateRect(parent->handle, &exposed.r[i], 1);
      expose_children(parent, exposed.r[i], w);
    }
    if (EqualRect(&before, &now))
      expose_children(parent, before, w);
  }
  u32_child_shown(w);
}
/* A child that becomes visible is painted whole, its children too (Windows
 * invalidates a window when it is shown). */
void u32_child_shown(struct u32_window *w) {
  RECT client;
  GetClientRect(w->handle, &client);
  HWND h = w->handle;
  /* fx-bc-w32q round 6: client and frame (RDW_FRAME): a child's frame is
   * drawn in its parent's surface, a top-level window's menu bar and
   * scroll bars in its own; the rest of a top-level frame is the
   * desktop's (fx-t31-ddraw review: shown top-level windows come here). */
  u32_invalidate_frame(h);
  if (!(w = u32_window(h)))
    return;
  expose_children(w, client, 0);
}
BOOL W32API RedrawWindow(HWND h, const RECT *r, HRGN region, UINT flags) {
  U32_GUARD;
  if (!u32_window(h))
    return u32_fail(1400);
  /* hlmenu2: Wine 10.0 NtUserRedrawWindow: the whole tree's update
   * regions first (redraw_tree), then one paint from H. An empty region or
   * rectangle changes no update region but still paints what is pending. */
  if (flags & (RDW_F_INVALIDATE | RDW_F_VALIDATE | RDW_F_INTERNALPAINT | RDW_F_NOINTERNALPAINT)) {
    RECT rects[U32_RECTS];
    UINT n = 0;
    BOOL whole = 0;
    if (region) {
      if (!region_rects(region, rects, &n))
        return 0;
    } else if (r) {
      rects[0] = *r;
      if (rects[0].left > rects[0].right) { LONG t = rects[0].left; rects[0].left = rects[0].right; rects[0].right = t; }
      if (rects[0].top > rects[0].bottom) { LONG t = rects[0].top; rects[0].top = rects[0].bottom; rects[0].bottom = t; }
      n = !IsRectEmpty(&rects[0]);
    } else
      whole = 1;
    redraw_tree(h, rects, n, whole, flags, 0);
    if (flags&RDW_F_INVALIDATE) u32_paint_page_invalidate(h,U32_PTR(__builtin_return_address(0)));
  }
  if (!u32_window(h))
    return 1;
  /* fx-hlrun: RDW_UPDATENOW paints (BeginPaint erases first); RDW_ERASENOW
   * alone erases now and leaves WM_PAINT to the queue (Microsoft
   * RedrawWindow; Wine 10.0 dlls/win32u/dce.c NtUserRedrawWindow). */
  if (flags & 256)
    update_now(h, flags, 0); /* fx-hlrun: RDW_ALLCHILDREN/RDW_NOCHILDREN apply */
  else if (flags & 512)
    u32_erase_now(h, flags);
  u32_mark();
  if (flags & (RDW_F_VALIDATE | RDW_F_NOINTERNALPAINT)) validated(h);
  return 1;
}
BOOL W32API LockWindowUpdate(HWND h) {
  U32_GUARD;
  (void)h;
  return 1;
}
int W32API ScrollWindowEx(HWND h, int dx, int dy, const RECT *scroll,
                          const RECT *clip, HRGN region, RECT *update,
                          UINT flags) {
  U32_GUARD;
  u32_gdi_ensure(); /* fx-bc-w32q: app GDI handles before any DC */
  struct u32_window *w = u32_window(h), *root = u32_root(w);
  if (!w || !root || !root->surface.pixels)
    return u32_fail(1400);
  /* The CPU move uses private backing, including a held private paint. A
   * scroll inside WM_PAINT must work without exposing that paint. */
  if (!u32_display_primary_release(root)) return u32_fail(31);
  const struct u32_surface *image=u32_display_target(root);
  if (!image) return u32_fail(8);
  RECT client, area;
  GetClientRect(h, &client);
  if (!IntersectRect(&area, scroll ? scroll : &client, clip ? clip : &client)) {
    if (update)
      SetRectEmpty(update);
    return 1;
  }
  IntersectRect(&area, &area, &client);
  POINT o = u32_origin(w), ro = u32_surface_origin(root);
  o.x -= ro.x;
  o.y -= ro.y;
  RECT backing = {-o.x, -o.y, (LONG)root->surface.width - o.x,
                  (LONG)root->surface.height - o.y};
  IntersectRect(&area, &area, &backing);
  for (struct u32_window *parent = u32_window(w->parent); parent;
       parent = u32_window(parent->parent)) {
    RECT bounds;
    GetClientRect(parent->handle, &bounds);
    POINT origin = u32_origin(parent);
    OffsetRect(&bounds, origin.x - ro.x - o.x, origin.y - ro.y - o.y);
    IntersectRect(&area, &area, &bounds);
  }
  if (IsRectEmpty(&area)) {
    if (update)
      SetRectEmpty(update);
    return 1;
  }
  RECT dest = area;
  if (dx >= area.right - area.left || dx <= -(area.right - area.left) ||
      dy >= area.bottom - area.top || dy <= -(area.bottom - area.top))
    SetRectEmpty(&dest);
  else {
    OffsetRect(&dest, dx, dy);
    IntersectRect(&dest, &dest, &area);
  }
  uint8_t *pixels = image->pixels;
  UINT bytes=image->format==U32_SURFACE_XRGB8888 ? 4u : 2u;
  int start = dy > 0 ? dest.bottom - 1 : dest.top,
      end = dy > 0 ? dest.top - 1 : dest.bottom, step = dy > 0 ? -1 : 1;
  for (int y = start; y != end; y += step) {
    __builtin_memmove(pixels+(y+o.y)*image->pitch+(dest.left+o.x)*bytes,
        pixels+(y-dy+o.y)*image->pitch+(dest.left-dx+o.x)*bytes,
        (UINT)(dest.right-dest.left)*bytes);
  }
  /* This CPU scroll is the one USER write outside the GDI raster engine. */
  if (!IsRectEmpty(&dest)) {
    DWORD now=u32_ticks();
    __atomic_store_n(&w->paint_write_at,now ? now : 1u,__ATOMIC_RELEASE);
  }
  struct u32_region exposed = {.r = {area}, .n = 1};
  u32_region_sub(&exposed, dest);
  RECT box = {0};
  for (UINT i = 0; i < exposed.n; i++) {
    UnionRect(&box, &box, &exposed.r[i]);
    if (flags & 2)
      InvalidateRect(h, &exposed.r[i], flags & 4);
  }
  if (update)
    *update = box;
  if (region && u32_gdi && u32_gdi->region_set)
    u32_gdi->region_set(region, exposed.r, exposed.n);
  u32_scroll_damage(w, dest, dx, dy); /* fx-deskaccel: DESK_SCROLL, not whole damage */
  if (flags & 1)
    for (UINT i = 0; i < U32_WINDOWS; i++)
      if (u32_windows[i].handle && u32_windows[i].parent == h) {
        RECT r = u32_windows[i].rect;
        MoveWindow(u32_windows[i].handle, r.left + dx, r.top + dy,
                   r.right - r.left, r.bottom - r.top, 1);
      }
  return exposed.n > 1 ? 3 : exposed.n ? 2 : 1;
}
/* fx-deskaccel round 3: logical <-> device coordinates of a DC through
 * gdi32 (LPtoDP / DPtoLP), normalised; without gdi32's entry points the DC
 * is MM_TEXT (identity). */
static BOOL dc_rect(HDC dc, RECT *r, BOOL to_device) {
  HANDLE gdi = GetModuleHandleA("gdi32.dll");
  BOOL(W32API * map)(HDC, POINT *, int) = gdi ? GetProcAddress(gdi, to_device ? "LPtoDP" : "DPtoLP") : 0;
  POINT p[2] = {{r->left, r->top}, {r->right, r->bottom}};
  if (map && !map(dc, p, 2))
    return 0;
  *r = (RECT){p[0].x < p[1].x ? p[0].x : p[1].x, p[0].y < p[1].y ? p[0].y : p[1].y,
              p[0].x < p[1].x ? p[1].x : p[0].x, p[0].y < p[1].y ? p[1].y : p[0].y};
  return 1;
}
/* fx-deskaccel round 2/3: ScrollDC on a DC of a window (GetDC, BeginPaint,
 * GetWindowDC, GetDCEx) is a scroll of its root surface too: `dest` and
 * (dx, dy) are device units, the DC's device origin in the surface
 * (GetDCOrgEx) places them. The bitblt's own damage still reaches the
 * desktop at ReleaseDC; the desktop proves the rows it copies either way.
 * Other DCs only draw. */
static void scroll_dc_hint(HDC dc, RECT dest, int dx, int dy) {
  struct u32_window *root = 0;
  for (UINT i = 0; i < 64 && !root; i++)
    if (dcs[i].dc == dc && dcs[i].hwnd && dcs[i].root)
      root = u32_window(dcs[i].root);
  HANDLE gdi = GetModuleHandleA("gdi32.dll");
  BOOL(W32API * dc_origin)(HDC, POINT *) = gdi ? GetProcAddress(gdi, "GetDCOrgEx") : 0;
  POINT origin;
  if (!root || !dc_origin || !dc_origin(dc, &origin))
    return;
  OffsetRect(&dest, origin.x, origin.y);
  scroll_surface(root, dest, dx, dy);
}
/* fx-hlrun (MFC's CDC::ScrollDC imports it): scroll the bits of a rectangle
 * of a DC by (dx, dy). The source is lprcScroll, or the DC's visible clip
 * box; only what lies inside the clip rectangle (lprcClip, or the clip box)
 * and inside the visible area is written. The part of the clipped area the
 * scroll did not refill is reported as the update rectangle and region
 * (Wine 10.0 dlls/win32u/painting.c NtUserScrollDC: source limited to the
 * visible region, update = clipped area minus the scrolled destination).
 * fx-deskaccel round 3, units as Microsoft documents ScrollDC
 * (learn.microsoft.com .../nf-winuser-scrolldc): dx and dy are "in device
 * units"; lprcUpdate is returned "in client coordinates, regardless of the
 * mapping mode" (device units of the DC). lprcScroll and lprcClip are the
 * DC's logical coordinates (Wine converts them with LPtoDP too). So the
 * geometry is computed in device units and the copy is an SRCCOPY BitBlt of
 * the same rectangles mapped back to logical units (DPtoLP); GDI snapshots
 * overlapping source bits. (Wine instead maps dx and dy through LPtoDP as
 * logical offsets; the documented device units are followed here. Under
 * MM_TEXT both are the same.) */
BOOL W32API ScrollDC(HDC dc, int dx, int dy, const RECT *scroll,
                     const RECT *clip, HRGN region, RECT *update) {
  U32_GUARD;
  u32_gdi_ensure(); /* fx-bc-w32q: app GDI handles before any DC */
  const struct u32_graphics *g = u32_graphics();
  if (!dc || !g || !g->clip_box || !g->bitblt)
    return u32_fail(6);
  RECT visible;
  if (!g->clip_box(U32_PTR(dc), &visible))
    return u32_fail(6);
  RECT source = scroll ? *scroll : visible, bound = clip ? *clip : visible,
       area, moved, dest;
  if (!dc_rect(dc, &visible, 1) || !dc_rect(dc, &source, 1) || !dc_rect(dc, &bound, 1))
    return u32_fail(87);
  if (!IntersectRect(&bound, &bound, &visible))
    SetRectEmpty(&bound);
  if (!IntersectRect(&area, &source, &bound))
    SetRectEmpty(&area);
  if (!IntersectRect(&moved, &source, &visible))
    SetRectEmpty(&moved);
  OffsetRect(&moved, dx, dy);
  if (!IntersectRect(&dest, &moved, &bound))
    SetRectEmpty(&dest);
  if (!IsRectEmpty(&dest)) {
    RECT to = dest, from = dest;
    OffsetRect(&from, -dx, -dy);
    if (!dc_rect(dc, &to, 0) || !dc_rect(dc, &from, 0) ||
        !g->bitblt(U32_PTR(dc), to.left, to.top, to.right - to.left, to.bottom - to.top, U32_PTR(dc),
                   from.left, from.top, 0x00cc0020u /* SRCCOPY */))
      return 0;
    scroll_dc_hint(dc, dest, dx, dy);
  }
  struct u32_region exposed = {.r = {area}, .n = IsRectEmpty(&area) ? 0 : 1};
  if (!IsRectEmpty(&dest))
    u32_region_sub(&exposed, dest);
  RECT box = {0};
  for (UINT i = 0; i < exposed.n; i++)
    UnionRect(&box, &box, &exposed.r[i]);
  if (update)
    *update = box;
  if (region && (!u32_gdi || !u32_gdi->region_set || !u32_gdi->region_set(region, exposed.r, exposed.n)))
    return 0;
  return 1;
}
BOOL W32API ScrollWindow(HWND h, int x, int y, const RECT *r,
                         const RECT *clip) {
  U32_GUARD;
  return ScrollWindowEx(h, x, y, r, clip, 0, 0, 6) != 0;
}

int W32API FillRect(HDC dc, const RECT *rect, HBRUSH brush) {
  U32_GUARD;
  u32_gdi_ensure();
  return rect && u32_gdi && u32_gdi->fill ? u32_gdi->fill(dc, rect, brush)
                                          : u32_fail(120);
}
int W32API FrameRect(HDC dc, const RECT *rect, HBRUSH brush) {
  U32_GUARD;
  if (!rect)
    return u32_fail(87);
  RECT sides[4] = {
      {rect->left, rect->top, rect->right, rect->top + 1},
      {rect->left, rect->bottom - 1, rect->right, rect->bottom},
      {rect->left, rect->top + 1, rect->left + 1, rect->bottom - 1},
      {rect->right - 1, rect->top + 1, rect->right, rect->bottom - 1}};
  for (UINT i = 0; i < 4; i++)
    if (!IsRectEmpty(&sides[i]) && !FillRect(dc, &sides[i], brush))
      return 0;
  return 1;
}

/* Value-only GL target query. No GDI lock is held by the caller. */
BOOL W32API w32_user_gl_target(DWORD dc,DWORD *values) {
 U32_GUARD;
 HWND hwnd=u32_dc_window((HDC)(uintptr_t)dc);
 if(!hwnd)return 0;
 struct u32_window *w=u32_window(hwnd);
 if(!w||!values||w->destroying)return -1;
 if(w->pixel_format && !u32_display_gpu_handoff()) return -1;
 RECT r;GetClientRect(w->handle,&r);values[0]=r.right;values[1]=r.bottom;values[2]=U32_PTR(w->handle);
 /* fx-hlplay-gl: also the hidden window of the full-screen mode (display.c). */
 values[3]=u32_gl_lease_eligible(w,r.right,r.bottom);
 /* A window target must never fall through to a generic GDI swap when its
  * owner cannot service the synchronous presentation transport. */
 return w->tid==u32_tid()?1:-1;
}
/* fx-glwindow: the GPU window region of the DC's window (the X.Org DRI1
 * drawable: the desktop publishes its visible boxes, the kernel swaps the
 * GL back buffer into them). action 1 asks for the window's client area
 * (or follows its new place/size in the top-level surface) and fills out:
 * drawable handle, framebuffer generation, width, height; 2 says the first
 * GPU swap happened (the desktop stops presenting the region from RAM);
 * 0 gives the region back. 0 on success, -1 otherwise. */
int32_t W32API w32_user_gl_window(DWORD dc, DWORD action, DWORD *out) {
 U32_GUARD;
 HWND hwnd=u32_dc_window((HDC)(uintptr_t)dc);
 struct u32_window *w=hwnd?u32_window(hwnd):0, *root=w?u32_root(w):0;
 if(!w||!root||!root->wire||w->destroying||root->destroying||root->closing||w->tid!=u32_tid()||action>2)return -1;
 uint8_t b[20]={0};desk_put32(b,action);
 if(action==1){
  RECT r;GetClientRect(w->handle,&r);
  POINT o={0,0};if(w!=root)MapWindowPoints(w->handle,root->handle,&o,1);
  if(r.right<=0||r.bottom<=0||o.x<0||o.y<0||(DWORD)(o.x+r.right)>root->surface.width||
     (DWORD)(o.y+r.bottom)>root->surface.height)return -1;
  if(root->gl_granted&&root->gl_x==o.x&&root->gl_y==o.y&&root->gl_w==r.right&&root->gl_h==r.bottom){
   if(out){out[0]=root->gl_handle;out[1]=root->gl_generation;out[2]=(DWORD)r.right;out[3]=(DWORD)r.bottom;}
   return 0;
  }
  desk_put32(b+4,(DWORD)o.x);desk_put32(b+8,(DWORD)o.y);desk_put32(b+12,(DWORD)r.right);desk_put32(b+16,(DWORD)r.bottom);
  root->gl_x=o.x;root->gl_y=o.y;root->gl_w=r.right;root->gl_h=r.bottom;
 }
 /* The desktop answers with GPU_WINDOW_EVENT, then the RESULT this waits for. */
 BOOL ok=u32_wire(root,DESK_GPU_WINDOW,b,sizeof(b),-1);
 if(u32_window(hwnd)!=w||u32_root(w)!=root)return -1;
 if(action==0){root->gl_granted=0;root->gl_handle=root->gl_generation=0;return ok?0:-1;}
 if(!ok||(action==1&&!root->gl_granted))return -1;
 if(action==1&&out){out[0]=root->gl_handle;out[1]=root->gl_generation;out[2]=(DWORD)root->gl_w;out[3]=(DWORD)root->gl_h;}
 return 0;
}
/* GL has finished its private frame before publishing damage. The desktop
 * clips the copied surface through the existing v3 compositor path. */
struct gl_publication { struct u32_window *drawable, *root; BOOL held; };
static BOOL gl_publish(void *opaque) {
 struct gl_publication *frame=opaque;
 const struct u32_window *previous=gl_completed_frame;
 /* Swap completion belongs to this DC's drawable, never its ancestor. */
 if(frame->drawable->pixel_format)gl_completed_frame=frame->drawable;
 BOOL result=1;
 if(!u32_paint_tree_ready(frame->root,u32_ticks())) {
  /* The completed swap's GDI damage stays queued until the other paint
   * completes or stalls. Deferral is a successful swap, not a GL error. */
  frame->held=1;
 } else result=u32_display_publish(frame->root);
 gl_completed_frame=previous;
 return result;
}
BOOL W32API w32_user_gl_damage(DWORD dc) {
 U32_GUARD;struct u32_window *drawable=u32_window(u32_dc_window((HDC)(uintptr_t)dc));
 struct u32_window *w=drawable ? u32_root(drawable) : 0;
 if(!w||!w->wire||w->destroying||drawable->destroying)return 0;
 /* The completed software swap can still target private GDI backing from
  * an earlier lease. Publish it before telling the desktop to consume the
  * shared surface, under the same drawing/publication transaction as GDI. */
 struct gl_publication frame={drawable,w,0};
 if(!u32_gdi_transaction(gl_publish,&frame))return 0;
 if(frame.held)return 1;
 uint8_t b[16]={0};desk_put32(b+8,w->surface.width);desk_put32(b+12,w->surface.height);
 return u32_wire(w,DESK_V3_PRESENT,b,sizeof(b),-1);
}
