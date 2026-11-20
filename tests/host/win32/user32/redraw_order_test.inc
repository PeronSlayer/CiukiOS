/* hlmenu2: RedrawWindow and the parent/child paint order, as Wine 10.0
 * does it (server/window.c redraw_window, win32u/dce.c NtUserRedrawWindow,
 * update_now, NtUserValidateRect; the expected results follow Wine's
 * conformance test dlls/user32/tests/msg.c test_paint_messages, which also
 * passes on Windows).
 *
 * A top-level window without WS_CLIPCHILDREN paints its whole client area
 * (erase and paint), over its children, as dialogs of the period do. Its
 * thirty children paint themselves in another colour.
 *  1. InvalidateRect(parent) + RedrawWindow(RDW_UPDATENOW | RDW_ALLCHILDREN):
 *     the parent paints first, every child after it; all children visible.
 *     (Before: each child painted first, then the parent covered them.)
 *  2. The children updated one by one before the parent: the parent's
 *     update region cannot take thirty holes in its 64 rectangles; the
 *     children still end up visible (painted again after the parent).
 *     (Before: the region fell back to its bounding box and the parent
 *     painted over children that were no longer pending.)
 *  3. RedrawWindow(parent, rect, RDW_INVALIDATE | RDW_ALLCHILDREN): a
 *     child's update region is the part of RECT over it, in its own client
 *     coordinates. (Before: RECT itself, in the child's coordinates.)
 *  4. ValidateRect(parent, NULL) validates the children of a parent
 *     without WS_CLIPCHILDREN (RDW_VALIDATE recursion); with
 *     WS_CLIPCHILDREN it leaves them pending. */
#define RO_COLS 6
#define RO_ROWS 5
#define RO_CHILDREN (RO_COLS * RO_ROWS)
#define RO_PARENT_COLOR 0x00000080u /* COLORREF: dark red */
#define RO_CHILD_COLOR 0x00008000u  /* COLORREF: green */
static struct {
  HWND parent, child[RO_CHILDREN];
  UINT sequence, parent_paint, child_paint[RO_CHILDREN];
  DWORD parent_brush, child_brush;
} ro;
static void ro_fill(HWND h, HDC dc, DWORD brush) {
  RECT r;
  GetClientRect(h, &r);
  FillRect(dc, &r, (HBRUSH)(uintptr_t)brush);
}
static LRESULT W32API ro_parent_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  if (m == WM_ERASEBKGND) {
    ro_fill(h, (HDC)wp, ro.parent_brush);
    return 1;
  }
  if (m == WM_PAINT) {
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(h, &ps);
    CHECK(dc);
    ro_fill(h, dc, ro.parent_brush);
    EndPaint(h, &ps);
    ro.parent_paint = ++ro.sequence;
    return 0;
  }
  return DefWindowProcA(h, m, wp, lp);
}
static LRESULT W32API ro_child_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  if (m == WM_PAINT) {
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(h, &ps);
    CHECK(dc);
    ro_fill(h, dc, ro.child_brush);
    EndPaint(h, &ps);
    for (UINT i = 0; i < RO_CHILDREN; i++)
      if (ro.child[i] == h)
        ro.child_paint[i] = ++ro.sequence;
    return 0;
  }
  return DefWindowProcA(h, m, wp, lp);
}
/* The colour at the centre of child I on the parent's surface (0xRRGGBB). */
static uint32_t ro_child_pixel(UINT i) {
  struct u32_window *w = u32_window(ro.parent);
  RECT r;
  GetWindowRect(ro.child[i], &r);
  POINT so = u32_surface_origin(w);
  int x = (r.left + r.right) / 2 - so.x, y = (r.top + r.bottom) / 2 - so.y;
  return w32_u32((const uint8_t *)w->surface.pixels + y * w->surface.pitch + x * 4) & 0xffffffu;
}
static UINT ro_hidden_children(void) {
  UINT hidden = 0;
  for (UINT i = 0; i < RO_CHILDREN; i++)
    if (ro_child_pixel(i) != 0x008000u) /* RO_CHILD_COLOR as 0xRRGGBB */
      hidden++;
  return hidden;
}
static void ro_clean(void) {
  UpdateWindow(ro.parent);
  discard();
  ValidateRect(ro.parent, 0);
  for (UINT i = 0; i < RO_CHILDREN; i++)
    ValidateRect(ro.child[i], 0);
  ro.sequence = ro.parent_paint = 0;
  memset(ro.child_paint, 0, sizeof(ro.child_paint));
}
static void test_redraw_order(void) {
  DWORD(W32API *solid)(DWORD) = host_gdi_proc("CreateSolidBrush");
  BOOL(W32API *delete_object)(DWORD) = host_gdi_proc("DeleteObject");
  CHECK(solid && delete_object);
  ro.parent_brush = solid(RO_PARENT_COLOR);
  ro.child_brush = solid(RO_CHILD_COLOR);
  CHECK(ro.parent_brush && ro.child_brush);
  WNDCLASSA parent_class = {.lpfnWndProc = ro_parent_proc, .lpszClassName = "RO parent"};
  WNDCLASSA child_class = {.lpfnWndProc = ro_child_proc, .lpszClassName = "RO child"};
  CHECK(RegisterClassA(&parent_class) && RegisterClassA(&child_class));
  ro.parent = CreateWindowExA(0, "RO parent", "", WS_POPUP, 0, 0, 640, 480, 0, 0, 0, 0);
  CHECK(ro.parent);
  for (UINT i = 0; i < RO_CHILDREN; i++) {
    /* Staggered rows and columns: their holes do not line up, so the
     * parent's region outgrows its rectangles from the 14th child on. */
    int x = 20 + (int)(i % RO_COLS) * 100 + (int)(i / RO_COLS) * 7, y = 20 + (int)(i / RO_COLS) * 85 + (int)(i % RO_COLS) * 9;
    ro.child[i] = CreateWindowExA(0, "RO child", "", WS_CHILD | WS_VISIBLE, x, y, 48, 30, ro.parent, 0, 0, 0);
    CHECK(ro.child[i]);
  }
  od_desktop_window = u32_window(ro.parent);
  desk_reply_hook = od_desktop;
  ShowWindow(ro.parent, 5 /* SW_SHOW */);
  UpdateWindow(ro.parent);
  for (UINT i = 0; i < 20 && u32_window(ro.parent)->surface.width != 640; i++) {
    u32_pump();
    MsgWaitForMultipleObjects(0, 0, 0, 10, QS_ALLINPUT);
    discard();
  }
  struct u32_window *w = u32_window(ro.parent);
  CHECK(w && w->surface.pixels && w->surface.width >= 640 && !(w->style & WS_CLIPCHILDREN));
  w->redraw = 1;
  ro_clean();

  /* 1. The launcher's final repaint. */
  CHECK(InvalidateRect(ro.parent, 0, 1));
  CHECK(RedrawWindow(ro.parent, 0, 0, 0x0100 /* RDW_UPDATENOW */ | 0x0080 /* RDW_ALLCHILDREN */));
  UINT early = 0, unpainted = 0;
  for (UINT i = 0; i < RO_CHILDREN; i++) {
    if (!ro.child_paint[i]) unpainted++;
    else if (ro.child_paint[i] < ro.parent_paint) early++;
  }
  UINT hidden = ro_hidden_children();
  printf("TRACE hlmenu2 RDW_UPDATENOW|RDW_ALLCHILDREN: parent paint #%u, children before it %u, unpainted %u, hidden %u\n",
         ro.parent_paint, early, unpainted, hidden);
  CHECK(ro.parent_paint && !early && !unpainted && !hidden);

  /* 2. Children updated before their parent, more holes than its region holds. */
  ro_clean();
  CHECK(InvalidateRect(ro.parent, 0, 1));
  for (UINT i = 0; i < RO_CHILDREN; i++)
    CHECK(UpdateWindow(ro.child[i]));
  CHECK(UpdateWindow(ro.parent));
  hidden = ro_hidden_children();
  printf("TRACE hlmenu2 children updated first: parent paint #%u, hidden %u\n", ro.parent_paint, hidden);
  CHECK(ro.parent_paint && !hidden);

  /* 3. The area handed to the children, in their coordinates (child 0 is at
   * 20,20 48x30: the rectangle 0,0-60,50 meets its 0,0-40,30). */
  ro_clean();
  RECT area = {0, 0, 60, 50}, got;
  CHECK(RedrawWindow(ro.parent, &area, 0, 0x0001 /* RDW_INVALIDATE */ | 0x0080 /* RDW_ALLCHILDREN */));
  CHECK(GetUpdateRect(ro.child[0], &got, 0));
  printf("TRACE hlmenu2 child update %ld,%ld-%ld,%ld\n", (long)got.left, (long)got.top, (long)got.right, (long)got.bottom);
  CHECK(got.left == 0 && got.top == 0 && got.right == 40 && got.bottom == 30);
  CHECK(!GetUpdateRect(ro.child[1], &got, 0)); /* 120,29: outside */
  CHECK(GetUpdateRect(ro.parent, &got, 0) && got.right == 60 && got.bottom == 50);

  /* 4. Validation reaches the children of a parent that does not clip them. */
  ro_clean();
  CHECK(InvalidateRect(ro.parent, 0, 1));
  CHECK(GetUpdateRect(ro.child[3], &got, 0));
  CHECK(ValidateRect(ro.parent, 0));
  CHECK(!GetUpdateRect(ro.parent, &got, 0) && !GetUpdateRect(ro.child[3], &got, 0));
  SetWindowLongA(ro.parent, GWL_STYLE, GetWindowLongA(ro.parent, GWL_STYLE) | WS_CLIPCHILDREN);
  CHECK(RedrawWindow(ro.parent, 0, 0, 0x0001 | 0x0004 | 0x0080 /* RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN */));
  CHECK(ValidateRect(ro.parent, 0));
  CHECK(!GetUpdateRect(ro.parent, &got, 0) && GetUpdateRect(ro.child[3], &got, 0));
  SetWindowLongA(ro.parent, GWL_STYLE, GetWindowLongA(ro.parent, GWL_STYLE) & ~WS_CLIPCHILDREN);
  ro_clean();

  desk_reply_hook = 0;
  od_desktop_window = 0;
  CHECK(DestroyWindow(ro.parent));
  discard();
  CHECK(UnregisterClassA("RO parent", 0) && UnregisterClassA("RO child", 0));
  CHECK(delete_object(ro.parent_brush) && delete_object(ro.child_brush));
  memset(&ro, 0, sizeof(ro));
  puts("PASS hlmenu2 RedrawWindow: the tree is invalidated first, then painted parent first; children painted "
       "before a parent that cannot record their holes paint again after it; areas reach the children in their "
       "coordinates; ValidateRect follows WS_CLIPCHILDREN");
}
