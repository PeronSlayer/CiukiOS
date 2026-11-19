/* area3d round 2: a full-screen owner-drawn menu over a 16-bit lease, drawn
 * the way the MFC launchers of the period draw theirs (Half-Life 1998's
 * hl.exe main menu, read from its code; nothing of it is copied here).
 *
 * - A dialog of its own class, created hidden from an in-memory
 *   DLGTEMPLATEEX, no WS_CLIPCHILDREN: its WM_PAINT copies a 4-bit DIB
 *   background through a memory DC over the whole client area.
 * - BS_OWNERDRAW buttons (WS_CLIPSIBLINGS, some WS_EX_TRANSPARENT) drawn in
 *   the parent's WM_DRAWITEM: two memory DCs with compatible bitmaps, the
 *   background under the button copied with SetDIBitsToDevice, the button
 *   image from a 24-bit strip, both read back with GetDIBits, combined and
 *   written back with SetDIBitsToDevice, then one SRCCOPY BitBlt into the
 *   DRAWITEMSTRUCT DC.
 * - Subclassed static help texts that paint themselves (BeginPaint, memory
 *   DC, background copy, DrawTextExA, BitBlt, ValidateRect).
 * - A title child created last (the animation control's place) that draws
 *   frames through GetDC from a second thread of the same process.
 * - The layout as the launcher does it: LockWindowUpdate, ShowWindow,
 *   MoveWindow(TRUE), SetWindowText + InvalidateRect + UpdateWindow on each
 *   text, then InvalidateRect(dialog), LockWindowUpdate(NULL) and
 *   RedrawWindow(RDW_UPDATENOW | RDW_ALLCHILDREN).
 * Every button and every text must reach the leased screen at its row. */
#define OD_ROWS 8
#define OD_BUTTON_W 200
#define OD_BUTTON_H 26
static struct {
  struct { DWORD size; LONG width, height; uint16_t planes, bpp; DWORD compression, bytes;
           LONG xppm, yppm; DWORD used, important; uint32_t colors[16]; } bg_info;
  uint8_t bg_bits[640 * 480 / 2];
  struct { DWORD size; LONG width, height; uint16_t planes, bpp; DWORD compression, bytes;
           LONG xppm, yppm; DWORD used, important; } strip_info;
  uint8_t strip_bits[OD_BUTTON_W * 3 * OD_BUTTON_H * 3 * OD_ROWS];
  /* The DIBs actually drawn: the fixtures above, or (CIUKI_OD_ASSETS, a
   * local directory, never part of the tree) a program's own background
   * and button strip for a picture to compare with Windows 98. */
  const void *bg_header, *bg_pixels, *strip_header, *strip_pixels;
  LONG strip_height;
  int button_w;
  const UINT *strip_rows;
  void *assets[2];
  HWND dialog, buttons[OD_ROWS], texts[OD_ROWS], title;
  WNDPROC static_proc;
  UINT drawitems, text_paints, parent_paints;
  volatile int title_run;
} od;
static uint32_t od_bg_color(UINT index) { return 0x101010u * (index + 1) & 0x7f7f7fu; }
static uint32_t od_button_color(UINT row) {
  static const uint32_t c[OD_ROWS] = {0xffcc00, 0xff8800, 0x00ccff, 0x88ff00,
                                      0xff00cc, 0x00ff88, 0xffff00, 0xcc88ff};
  return c[row];
}
static void *od_bmp(const char *dir, const char *name, const void **pixels) {
  char path[512];
  snprintf(path, sizeof(path), "%s/%s", dir, name);
  FILE *f = fopen(path, "rb");
  if (!f) return 0;
  fseek(f, 0, SEEK_END);
  long n = ftell(f);
  fseek(f, 0, SEEK_SET);
  uint8_t *b = n > 54 ? malloc((size_t)n) : 0;
  if (!b || fread(b, 1, (size_t)n, f) != (size_t)n || b[0] != 'B' || b[1] != 'M') {
    free(b);
    fclose(f);
    return 0;
  }
  fclose(f);
  *pixels = b + w32_u32(b + 10);
  return b;
}
static void od_fixtures(void) {
  od.bg_info.size = 40; od.bg_info.width = 640; od.bg_info.height = 480; od.bg_info.planes = 1;
  od.bg_info.bpp = 4; od.bg_info.used = od.bg_info.important = 11;
  for (UINT i = 0; i < 11; i++) od.bg_info.colors[i] = od_bg_color(i);
  for (UINT y = 0; y < 480; y++)
    for (UINT x = 0; x < 640; x += 2) {
      UINT row = 479 - y; /* bottom-up */
      UINT a = ((x / 16) + (y / 16)) % 11, b = (((x + 1) / 16) + (y / 16)) % 11;
      od.bg_bits[row * 320 + x / 2] = (uint8_t)(a << 4 | b);
    }
  od.strip_info.size = 40; od.strip_info.width = OD_BUTTON_W;
  od.strip_info.height = OD_BUTTON_H * 3 * OD_ROWS; od.strip_info.planes = 1; od.strip_info.bpp = 24;
  /* Row R, state S at strip rows (R * 3 + S) * 26 from the top; a bright
   * label band in the middle of a black button, as the launcher's images. */
  for (UINT y = 0; y < (UINT)od.strip_info.height; y++)
    for (UINT x = 0; x < OD_BUTTON_W; x++) {
      UINT row = y / (3 * OD_BUTTON_H), inside = y % OD_BUTTON_H;
      uint32_t c = inside >= 8 && inside < 18 && x >= 4 && x < 180 ? od_button_color(row) : 0;
      uint8_t *p = od.strip_bits + ((UINT)od.strip_info.height - 1 - y) * OD_BUTTON_W * 3 + x * 3;
      p[0] = (uint8_t)c; p[1] = (uint8_t)(c >> 8); p[2] = (uint8_t)(c >> 16);
    }
  static const UINT fixture_rows[OD_ROWS] = {0, 1, 2, 3, 4, 5, 6, 7};
  od.bg_header = &od.bg_info; od.bg_pixels = od.bg_bits;
  od.strip_header = &od.strip_info; od.strip_pixels = od.strip_bits;
  od.strip_height = od.strip_info.height; od.button_w = OD_BUTTON_W; od.strip_rows = fixture_rows;
  const char *assets = getenv("CIUKI_OD_ASSETS");
  const void *bg_pixels = 0, *strip_pixels = 0;
  if (assets && (od.assets[0] = od_bmp(assets, "splash.bmp", &bg_pixels)) &&
      (od.assets[1] = od_bmp(assets, "btns_main.bmp", &strip_pixels))) {
    /* The strip's images of the eight rows, its button width (CIUKI_OD_ROWS
     * "i,i,i,i,i,i,i,i" and CIUKI_OD_WIDTH, the program's own values). */
    static UINT rows[OD_ROWS];
    const char *list = getenv("CIUKI_OD_ROWS");
    for (UINT i = 0; i < OD_ROWS; i++) {
      rows[i] = list ? (UINT)strtoul(list, (char **)&list, 10) : i;
      if (list && *list == ',') list++;
    }
    od.strip_rows = rows;
    od.button_w = getenv("CIUKI_OD_WIDTH") ? atoi(getenv("CIUKI_OD_WIDTH")) : OD_BUTTON_W;
    od.bg_header = (const uint8_t *)od.assets[0] + 14; od.bg_pixels = bg_pixels;
    od.strip_header = (const uint8_t *)od.assets[1] + 14; od.strip_pixels = strip_pixels;
    od.strip_height = (LONG)w32_u32((const uint8_t *)od.strip_header + 8);
  }
}
/* The background of RECT (parent client coordinates) into DC at its origin
 * (the launchers' DIB painter: SetDIBitsToDevice, bottom-up source rows). */
static void od_background(DWORD dc, RECT dest, RECT source) {
  int(W32API *to_device)(DWORD, int, int, DWORD, DWORD, int, int, UINT, UINT, const void *,
                         const void *, UINT) = host_gdi_proc("SetDIBitsToDevice");
  CHECK(to_device(dc, dest.left, dest.top, (DWORD)(dest.right - dest.left),
                  (DWORD)(dest.bottom - dest.top), source.left, 480 - source.bottom, 0, 480,
                  od.bg_pixels, od.bg_header, 0) > 0);
}
static RECT od_in_parent(HWND h) {
  RECT r;
  GetWindowRect(h, &r);
  POINT a = {r.left, r.top}, b = {r.right, r.bottom};
  ScreenToClient(GetParent(h), &a);
  ScreenToClient(GetParent(h), &b);
  return (RECT){a.x, a.y, b.x, b.y};
}
static void od_draw_button(const DRAWITEMSTRUCT *d) {
  DWORD(W32API *compatible)(DWORD) = host_gdi_proc("CreateCompatibleDC");
  DWORD(W32API *bitmap)(DWORD, int, int) = host_gdi_proc("CreateCompatibleBitmap");
  DWORD(W32API *select)(DWORD, DWORD) = host_gdi_proc("SelectObject");
  BOOL(W32API *blit)(DWORD, int, int, int, int, DWORD, int, int, DWORD) = host_gdi_proc("BitBlt");
  int(W32API *get_bits)(DWORD, DWORD, UINT, UINT, void *, void *, UINT) = host_gdi_proc("GetDIBits");
  int(W32API *to_device)(DWORD, int, int, DWORD, DWORD, int, int, UINT, UINT, const void *,
                         const void *, UINT) = host_gdi_proc("SetDIBitsToDevice");
  BOOL(W32API *delete_object)(DWORD) = host_gdi_proc("DeleteObject");
  BOOL(W32API *delete_dc)(DWORD) = host_gdi_proc("DeleteDC");
  UINT row = 0;
  while (row < OD_ROWS && od.buttons[row] != d->hwndItem) row++;
  CHECK(row < OD_ROWS);
  int w = d->rcItem.right - d->rcItem.left, h = d->rcItem.bottom - d->rcItem.top;
  DWORD item = U32_PTR(d->hDC);
  DWORD back = compatible(item), image = compatible(item);
  CHECK(back && image);
  DWORD back_bitmap = bitmap(item, w, h), image_bitmap = bitmap(item, w, h);
  CHECK(back_bitmap && image_bitmap);
  DWORD old_back = select(back, back_bitmap), old_image = select(image, image_bitmap);
  od_background(back, (RECT){0, 0, w, h}, od_in_parent(d->hwndItem));
  /* The button image: state 0 (normal), 2 (pressed). */
  UINT state = (d->itemState & 1) ? 2 : 0;
  CHECK(to_device(image, 0, 0, (DWORD)w, (DWORD)h, 0,
                  od.strip_height - (int)((od.strip_rows[row] * 3 + state + 1) * OD_BUTTON_H), 0,
                  (UINT)od.strip_height, od.strip_pixels, od.strip_header, 0) > 0);
  /* Read both back as 24-bit DIBs and keep the brighter channel. */
  struct { DWORD size; LONG width, height; uint16_t planes, bpp; DWORD compression, bytes;
           LONG xppm, yppm; DWORD used, important; } info = {40, w, h, 1, 24, 0, 0, 0, 0, 0, 0};
  UINT stride = ((UINT)w * 3 + 3) & ~3u;
  uint8_t *a = calloc(stride, (size_t)h), *b = calloc(stride, (size_t)h);
  CHECK(a && b);
  select(back, old_back);
  select(image, old_image);
  CHECK(get_bits(back, back_bitmap, 0, (UINT)h, a, &info, 0) == h);
  CHECK(get_bits(image, image_bitmap, 0, (UINT)h, b, &info, 0) == h);
  for (size_t i = 0; i < (size_t)stride * (size_t)h; i++) if (b[i] > a[i]) a[i] = b[i];
  old_back = select(back, back_bitmap);
  CHECK(to_device(back, 0, 0, (DWORD)w, (DWORD)h, 0, 0, 0, (UINT)h, a, &info, 0) == h);
  CHECK(blit(item, 0, 0, w, h, back, 0, 0, 0x00cc0020 /* SRCCOPY */));
  free(a);
  free(b);
  select(back, old_back);
  CHECK(delete_object(back_bitmap) && delete_object(image_bitmap) && delete_dc(back) && delete_dc(image));
  od.drawitems++;
}
static LRESULT W32API od_text_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  /* The launcher's text class paints itself from WM_ERASEBKGND too (its
   * paint routine with its own BeginPaint), and returns TRUE. */
  if (m == WM_ERASEBKGND) {
    od_text_proc(h, WM_PAINT, 0, 0);
    return 1;
  }
  if (m != WM_PAINT)
    return CallWindowProcA(od.static_proc, h, m, wp, lp);
  DWORD(W32API *compatible)(DWORD) = host_gdi_proc("CreateCompatibleDC");
  DWORD(W32API *bitmap)(DWORD, int, int) = host_gdi_proc("CreateCompatibleBitmap");
  DWORD(W32API *select)(DWORD, DWORD) = host_gdi_proc("SelectObject");
  BOOL(W32API *blit)(DWORD, int, int, int, int, DWORD, int, int, DWORD) = host_gdi_proc("BitBlt");
  int(W32API *mode)(DWORD, int) = host_gdi_proc("SetBkMode");
  DWORD(W32API *text_color)(DWORD, DWORD) = host_gdi_proc("SetTextColor");
  BOOL(W32API *delete_object)(DWORD) = host_gdi_proc("DeleteObject");
  BOOL(W32API *delete_dc)(DWORD) = host_gdi_proc("DeleteDC");
  PAINTSTRUCT ps;
  HDC dc = BeginPaint(h, &ps);
  CHECK(dc);
  RECT r;
  GetClientRect(h, &r);
  DWORD memory = compatible(U32_PTR(dc)), bits = bitmap(U32_PTR(dc), r.right, r.bottom);
  CHECK(memory && bits);
  DWORD old = select(memory, bits);
  od_background(memory, r, od_in_parent(h));
  char text[64];
  GetWindowTextA(h, text, sizeof(text));
  mode(memory, 1 /* TRANSPARENT */);
  text_color(memory, 0xffffff);
  /* A solid bar stands for the glyphs: this fixture has no fonts (TextOutA
   * fails), and the glyph rasterizer is not the point. */
  RECT bar = {2, 4, 2 + 6 * (int)strlen(text), 14};
  DWORD(W32API *stock)(int) = host_gdi_proc("GetStockObject");
  FillRect((HDC)(uintptr_t)memory, &bar, (HBRUSH)(uintptr_t)stock(0 /* WHITE_BRUSH */));
  CHECK(blit(U32_PTR(dc), 0, 0, r.right, r.bottom, memory, 0, 0, 0x00cc0020));
  select(memory, old);
  CHECK(delete_object(bits) && delete_dc(memory));
  ValidateRect(h, &r);
  EndPaint(h, &ps);
  od.text_paints++;
  return 0;
}
/* The launcher's owner-drawn button class handles WM_ERASEBKGND with its
 * own BeginPaint: it copies the background bitmap's top-left corner into
 * the whole button and returns TRUE. Inside the WM_PAINT the button class
 * answers with WM_DRAWITEM, that BeginPaint finds nothing left to paint
 * (Windows and Wine validate before WM_ERASEBKGND); the button is drawn by
 * WM_DRAWITEM. */
static WNDPROC od_button_proc_old;
static UINT od_button_erases;
static LRESULT W32API od_button_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  if (m != WM_ERASEBKGND)
    return CallWindowProcA(od_button_proc_old, h, m, wp, lp);
  DWORD(W32API *compatible)(DWORD) = host_gdi_proc("CreateCompatibleDC");
  DWORD(W32API *bitmap)(DWORD, int, int) = host_gdi_proc("CreateCompatibleBitmap");
  DWORD(W32API *select)(DWORD, DWORD) = host_gdi_proc("SelectObject");
  BOOL(W32API *blit)(DWORD, int, int, int, int, DWORD, int, int, DWORD) = host_gdi_proc("BitBlt");
  BOOL(W32API *delete_object)(DWORD) = host_gdi_proc("DeleteObject");
  BOOL(W32API *delete_dc)(DWORD) = host_gdi_proc("DeleteDC");
  PAINTSTRUCT ps;
  HDC dc = BeginPaint(h, &ps);
  CHECK(dc);
  RECT r;
  GetClientRect(h, &r);
  DWORD memory = compatible(U32_PTR(dc)), bits = bitmap(U32_PTR(dc), r.right, r.bottom);
  DWORD old = select(memory, bits);
  od_background(memory, r, r);
  CHECK(blit(U32_PTR(dc), 0, 0, r.right, r.bottom, memory, 0, 0, 0x00cc0020));
  select(memory, old);
  CHECK(delete_object(bits) && delete_dc(memory));
  EndPaint(h, &ps);
  od_button_erases++;
  return 1;
}
static intptr_t W32API od_dialog_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  (void)h; (void)wp;
  if (m == WM_INITDIALOG)
    return 1;
  if (m == WM_DRAWITEM) {
    od_draw_button((const DRAWITEMSTRUCT *)lp);
    return 1;
  }
  if (m == WM_ERASEBKGND || m == WM_PAINT) {
    DWORD(W32API *compatible)(DWORD) = host_gdi_proc("CreateCompatibleDC");
    DWORD(W32API *bitmap)(DWORD, int, int) = host_gdi_proc("CreateCompatibleBitmap");
    DWORD(W32API *select)(DWORD, DWORD) = host_gdi_proc("SelectObject");
    BOOL(W32API *blit)(DWORD, int, int, int, int, DWORD, int, int, DWORD) = host_gdi_proc("BitBlt");
    BOOL(W32API *delete_object)(DWORD) = host_gdi_proc("DeleteObject");
    BOOL(W32API *delete_dc)(DWORD) = host_gdi_proc("DeleteDC");
    PAINTSTRUCT ps;
    HDC dc = m == WM_PAINT ? BeginPaint(h, &ps) : (HDC)wp;
    CHECK(dc);
    DWORD memory = compatible(U32_PTR(dc)), bits = bitmap(U32_PTR(dc), 640, 480);
    DWORD old = select(memory, bits);
    od_background(memory, (RECT){0, 0, 640, 480}, (RECT){0, 0, 640, 480});
    CHECK(blit(U32_PTR(dc), 0, 0, 640, 480, memory, 0, 0, 0x00cc0020));
    select(memory, old);
    CHECK(delete_object(bits) && delete_dc(memory));
    if (m == WM_PAINT) EndPaint(h, &ps);
    od.parent_paints++;
    SetWindowLongA(h, DWL_MSGRESULT, 1);
    return 1;
  }
  return 0;
}
/* A DLGTEMPLATEEX in memory: the dialog of class CLASSNAME and its
 * controls (button rows at template places that differ from their final
 * places, the texts beside them, then the small controls). */
static size_t od_template(uint8_t *t, const char *classname) {
  size_t at = 0;
  #define OD_W16(v) do { w32_put16(t + at, (uint16_t)(v)); at += 2; } while (0)
  #define OD_W32(v) do { w32_put32(t + at, (uint32_t)(v)); at += 4; } while (0)
  #define OD_STR(s) do { for (const char *q = (s); ; q++) { OD_W16(*q); if (!*q) break; } } while (0)
  #define OD_ALIGN() do { while (at & 3) t[at++] = 0; } while (0)
  OD_W16(1); OD_W16(0xffff); OD_W32(0); OD_W32(0); OD_W32(0x80000840u /* WS_POPUP | DS_SETFONT | DS_CENTER */);
  OD_W16(2 * OD_ROWS); OD_W16(0); OD_W16(0); OD_W16(380); OD_W16(247);
  OD_W16(0); OD_STR(classname); OD_STR("");
  OD_W16(8); OD_W16(400); OD_W16(0); OD_STR("MS Sans Serif");
  for (UINT i = 0; i < OD_ROWS; i++) {
    OD_ALIGN();
    OD_W32(0); OD_W32(i < 4 ? 0x20u /* WS_EX_TRANSPARENT */ : 0);
    OD_W32(0x4001000bu /* WS_CHILD | WS_TABSTOP | BS_OWNERDRAW, hidden */);
    OD_W16(40); OD_W16(4 + i * 26); OD_W16(108); OD_W16(15); OD_W32(1000 + i);
    OD_W16(0xffff); OD_W16(0x80); OD_STR("Button"); OD_W16(0);
  }
  for (UINT i = 0; i < OD_ROWS; i++) {
    OD_ALIGN();
    OD_W32(0); OD_W32(0); OD_W32(0x50020000u /* WS_CHILD | WS_VISIBLE | WS_GROUP | SS_LEFT */);
    OD_W16(161); OD_W16(8 + i * 26); OD_W16(96); OD_W16(8); OD_W32(1100 + i);
    OD_W16(0xffff); OD_W16(0x82); OD_STR("HELP"); OD_W16(0);
  }
  #undef OD_W16
  #undef OD_W32
  #undef OD_STR
  #undef OD_ALIGN
  return at;
}
/* One title frame as comctl32's animation thread draws it (Wine 10.0
 * animate.c ANIMATE_DrawFrame/ANIMATE_PaintFrame): GetDC on the control,
 * the frame into a compatible bitmap with SetDIBits, a SRCCOPY BitBlt,
 * ReleaseDC; here interleaved with the menu's own painting. */
static void od_title_frame(UINT k) {
  DWORD(W32API *compatible)(DWORD) = host_gdi_proc("CreateCompatibleDC");
  DWORD(W32API *bitmap)(DWORD, int, int) = host_gdi_proc("CreateCompatibleBitmap");
  DWORD(W32API *select)(DWORD, DWORD) = host_gdi_proc("SelectObject");
  BOOL(W32API *blit)(DWORD, int, int, int, int, DWORD, int, int, DWORD) = host_gdi_proc("BitBlt");
  int(W32API *set_bits)(DWORD, DWORD, UINT, UINT, const void *, const void *, UINT) = host_gdi_proc("SetDIBits");
  BOOL(W32API *delete_object)(DWORD) = host_gdi_proc("DeleteObject");
  BOOL(W32API *delete_dc)(DWORD) = host_gdi_proc("DeleteDC");
  static uint8_t rows[640 * 100];
  struct { DWORD size; LONG width, height; uint16_t planes, bpp; DWORD compression, bytes;
           LONG xppm, yppm; DWORD used, important; uint32_t colors[2]; } info = {
      40, 640, 100, 1, 8, 0, 0, 0, 0, 2, 2, {0x303030, 0xc0c0c0}};
  for (UINT y = 0; y < 100; y++) memset(rows + y * 640, (y / 10 + k) % 2, 640);
  HDC dc = GetDC(od.title);
  CHECK(dc);
  DWORD memory = compatible(U32_PTR(dc)), frame = bitmap(U32_PTR(dc), 640, 100);
  DWORD old = select(memory, frame);
  CHECK(set_bits(memory, frame, 0, 100, rows, &info, 0) == 100);
  CHECK(blit(U32_PTR(dc), 0, 0, 640, 100, memory, 0, 0, 0x00cc0020));
  select(memory, old);
  CHECK(delete_object(frame) && delete_dc(memory));
  CHECK(ReleaseDC(od.title, dc));
}
static void od_dump(const char *path, const uint8_t *front, DWORD pitch) {
  FILE *f = fopen(path, "wb");
  if (!f) return;
  fprintf(f, "P6\n640 480\n255\n");
  for (UINT y = 0; y < 480; y++)
    for (UINT x = 0; x < 640; x++) {
      uint32_t c = expand565(w32_u16(front + y * pitch + x * 2));
      uint8_t p[3] = {(uint8_t)(c >> 16), (uint8_t)(c >> 8), (uint8_t)c};
      fwrite(p, 1, 3, f);
    }
  fclose(f);
}
/* The desktop answers the dialog's placement as apps/desktop v3_place does
 * (winpos_test.inc wp_desktop). */
static struct u32_window *od_desktop_window;
static UINT od_serial = 900;
static void od_desktop(const struct ciuki_message *sent, BOOL after_result) {
  if (after_result || sent->data[1] != DESK_V3_PLACE || !od_desktop_window ||
      desk_get32(sent->data + 8) != od_desktop_window->wire)
    return;
  const uint8_t *b = sent->data + 16;
  UINT values[] = {desk_get32(b + 8), desk_get32(b + 12), 1, ++od_serial, desk_get32(b), desk_get32(b + 4),
                   desk_get32(b + 20), 0};
  event(od_desktop_window, DESK_CONFIGURE, values, 8);
}
static void test_ownerdraw_menu(void) {
  od_fixtures();
  WNDCLASSA cls = {.lpfnWndProc = DefDlgProcA, .cbWndExtra = 30 /* DLGWINDOWEXTRA */,
                   .lpszClassName = "OD menu fixture"};
  CHECK(RegisterClassA(&cls));
  static uint8_t t[4096];
  CHECK(od_template(t, "OD menu fixture") < sizeof(t));
  HWND g = CreateDialogIndirectParamA(0, (const DLGTEMPLATE *)t, 0, od_dialog_proc, 0);
  CHECK(g && !IsWindowVisible(g));
  od.dialog = g;
  for (UINT i = 0; i < OD_ROWS; i++) {
    od.buttons[i] = GetDlgItem(g, 1000 + (int)i);
    od.texts[i] = GetDlgItem(g, 1100 + (int)i);
    CHECK(od.buttons[i] && od.texts[i]);
    /* MFC CWnd::PreCreateWindow of the owner-drawn button class adds
     * WS_CLIPSIBLINGS; SubclassDlgItem replaces the texts' procedure. */
    SetWindowLongA(od.buttons[i], GWL_STYLE, GetWindowLongA(od.buttons[i], GWL_STYLE) | WS_CLIPSIBLINGS);
    od_button_proc_old = (WNDPROC)(uintptr_t)SetWindowLongA(od.buttons[i], GWL_WNDPROC, (LONG)(uintptr_t)od_button_proc);
    CHECK(od_button_proc_old);
    WNDPROC old = (WNDPROC)(uintptr_t)SetWindowLongA(od.texts[i], GWL_WNDPROC, (LONG)(uintptr_t)od_text_proc);
    CHECK(old);
    od.static_proc = old;
  }
  od_desktop_window = u32_window(g);
  desk_reply_hook = od_desktop;
  CHECK(SetWindowPos(g, 0, 0, 0, 640, 480, SWP_NOZORDER));
  ShowWindow(g, 5 /* SW_SHOW */);
  UpdateWindow(g);
  for (UINT i = 0; i < 20 && u32_window(g)->surface.width != 640; i++) {
    u32_pump();
    MsgWaitForMultipleObjects(0, 0, 0, 10, QS_ALLINPUT);
    discard();
  }
  struct u32_window *w = u32_window(g);
  CHECK(w && w->surface.pixels);
  w->redraw = 1;
  struct dd_lease l;
  CHECK(w32_user_display_lease((uintptr_t)g, 640, 480, 16, &l) == 0 && l.active && l.bpp == 16);
  CHECK(MsgWaitForMultipleObjects(0, 0, 0, 1000, QS_ALLINPUT) == W32_WAIT_TIMEOUT);
  {
    RECT wr; GetWindowRect(g, &wr); POINT so = u32_surface_origin(w);
    printf("TRACE od-menu dialog rect %ld,%ld-%ld,%ld surface %ux%u at %ld,%ld fmt=%u\n", (long)wr.left, (long)wr.top,
           (long)wr.right, (long)wr.bottom, (unsigned)w->surface.width, (unsigned)w->surface.height, (long)so.x, (long)so.y,
           (unsigned)w->surface.format);
  }
  CHECK(u32_display_primary(w));
  const uint8_t *front = (const uint8_t *)(uintptr_t)frame_address;
  CHECK(front);
  /* What precedes the menu on the trial machine: a hidden modeless dialog
   * of the program, two centred modal prompts above the full-screen
   * window (each one makes it leave and re-enter the primary surface), and
   * a hidden child the MCI device creates for its video. */
  HWND helper = CreateWindowExA(0, "#32770", "", WS_POPUP, 0, 0, 100, 100, 0, 0, 0, 0);
  CHECK(helper);
  for (UINT k = 0; k < 2; k++) {
    HWND prompt = CreateWindowExA(0, "#32770", "", WS_POPUP | WS_VISIBLE, 161, 153, 318, 174, g, 0, 0, 0);
    CHECK(prompt);
    discard();
    ui_kernel_pause(20);
    u32_flush_now();
    CHECK(!u32_display_primary(w));
    CHECK(DestroyWindow(prompt));
    discard();
    ui_kernel_pause(20);
    u32_flush_now();
    if (!k) {
      HWND video = CreateWindowExA(0, "Static", "", WS_CHILD, 0, 0, 640, 480, g, 0, 0, 0);
      CHECK(video);
    }
  }
  CHECK(DestroyWindow(helper));
  discard();
  CHECK(u32_display_primary(w));
  /* The title child below every control, created after them. */
  od.title = CreateWindowExA(0, "Static", "", WS_CHILD | WS_VISIBLE, 0, 70, 640, 100, g, 0, 0, 0);
  CHECK(od.title);
  discard();
  /* The launcher's layout. */
  LockWindowUpdate(g);
  for (UINT i = 0; i < OD_ROWS; i++) {
    int y = 180 + (int)i * 32;
    EnableWindow(od.buttons[i], 1);
    ShowWindow(od.buttons[i], 9 /* SW_RESTORE */);
    MoveWindow(od.buttons[i], 50, y, od.button_w, OD_BUTTON_H, 1);
    SetWindowTextA(od.buttons[i], "Row");
    ShowWindow(od.texts[i], 9 /* SW_RESTORE */);
    MoveWindow(od.texts[i], 50 + od.button_w + 10, y + 6, 370, 20, 1);
    SetWindowTextA(od.texts[i], "Help text of the row");
    InvalidateRect(od.texts[i], 0, 1);
    UpdateWindow(od.texts[i]);
    od_title_frame(i);
  }
  InvalidateRect(g, 0, 1);
  LockWindowUpdate(0);
  RedrawWindow(g, 0, 0, 0x180 /* RDW_UPDATENOW | RDW_ALLCHILDREN */);
  discard();
  for (UINT k = 0; k < 4; k++) {
    od_title_frame(k);
    ui_kernel_pause(20);
    u32_flush_now();
  }
  /* The launcher's WM_ACTIVATE moves its window to the place and size it
   * already has, with repaint (hl.exe centres itself on every activation). */
  MoveWindow(g, 0, 0, 640, 480, 1);
  discard();
  ui_kernel_pause(20);
  u32_flush_now();
  const char *dump = getenv("CIUKI_OD_DUMP");
  if (dump) od_dump(dump, front, l.pitch);
  printf("TRACE od-menu parent_paints=%u drawitems=%u text_paints=%u button_erases=%u\n", od.parent_paints,
         od.drawitems, od.text_paints, od_button_erases);
  UINT missing_buttons = 0, missing_texts = 0;
  for (UINT i = 0; i < OD_ROWS && !od.assets[0]; i++) {
    int y = 180 + (int)i * 32;
    uint32_t want = od_button_color(i), got = expand565(w32_u16(front + (y + 12) * l.pitch + (50 + 20) * 2));
    /* The image is combined with the background by the brighter channel:
     * each bright channel of the button colour must be there. */
    BOOL drawn = 1;
    for (UINT k = 0; k < 24; k += 8)
      if (((want >> k) & 0xff) >= 0xcc && ((got >> k) & 0xff) < 0xc0)
        drawn = 0;
    if (!drawn) {
      printf("TRACE od-menu row %u button pixel %06x expected %06x\n", i, got, want);
      missing_buttons++;
    }
    uint32_t text = expand565(w32_u16(front + (y + 6 + 8) * l.pitch + (260 + 6) * 2));
    if ((text & 0xf8f8f8) != 0xf8f8f8) {
      printf("TRACE od-menu row %u text pixel %06x\n", i, text);
      missing_texts++;
    }
  }
  CHECK(!missing_buttons && !missing_texts);
  desk_reply_hook = 0;
  od_desktop_window = 0;
  w32_user_display_release((uintptr_t)g);
  u32_flush_now();
  CHECK(DestroyWindow(g));
  discard();
  CHECK(UnregisterClassA("OD menu fixture", 0));
  free(od.assets[0]);
  free(od.assets[1]);
  od.assets[0] = od.assets[1] = 0;
  puts("PASS area3d owner-drawn menu over a 16-bit lease: every button and text at its row");
}
