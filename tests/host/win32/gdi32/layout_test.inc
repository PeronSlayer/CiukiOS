/* Independent device-coordinate expectations for RTL mapping and transfers. */
DWORD W32API SetLayout(HDC, DWORD);
DWORD W32API GetLayout(HDC);
static int rtl_metrics(void *face, unsigned em,
                       struct w32_gdi_font_metrics *m) {
  (void)face;
  (void)em;
  *m = (struct w32_gdi_font_metrics){64, 0, 0, 128};
  return 1;
}
static int rtl_raster(void *face, unsigned em, DWORD cp, int index,
                      struct w32_gdi_glyph *g) {
  (void)face;
  (void)em;
  (void)index;
  static uint8_t a[2] = {255, 0}, b[2] = {0, 255};
  *g = (struct w32_gdi_glyph){2, 1, 2, 0, 1, 128, cp == 'A' ? a : b};
  return 1;
}
static void rtl_free(void *face, struct w32_gdi_glyph *g) {
  (void)face;
  (void)g;
}
static void rtl_layout(void) {
  uint32_t pixels[12 * 8] = {0},
                       source[4] = {0x110000, 0x220000, 0x330000, 0x440000};
  struct w32_dib surface = test_dib(pixels, 12, 8, 32, 0, 1),
                 src = test_dib(source, 4, 1, 32, 0, 1);
  HDC dc = dc_for(&surface), from = dc_for(&src);
  assert(SetLayout(0, 1) == 0xffffffffu && GetLayout(0) == 0xffffffffu);
  assert(SetLayout(dc, 1) == 0 && GetLayout(dc) == 1 &&
         GetMapMode(dc) == MM_ANISOTROPIC);
  POINT p = {2, 3};
  assert(LPtoDP(dc, &p, 1) && p.x == 9 && p.y == 3);
  assert(DPtoLP(dc, &p, 1) && p.x == 2 && p.y == 3);
  assert(SetPixelV(dc, 2, 3, 0x0000ff) && pixels[3 * 12 + 9] == 0xff0000);
  assert(IntersectClipRect(dc, 1, 1, 4, 5) == SIMPLEREGION);
  RECT box;
  assert(GetClipBox(dc, &box) == SIMPLEREGION && box.left == 1 &&
         box.right == 4 && box.top == 1 && box.bottom == 5);
  assert(PtVisible(dc, 1, 1) && PtVisible(dc, 3, 4) && !PtVisible(dc, 4, 4));
  int saved = SaveDC(dc);
  assert(saved);
  assert(SetLayout(dc, 0) == 1 && RestoreDC(dc, saved) && GetLayout(dc) == 1);
  assert(SelectClipRgn(dc, 0));
  assert(BitBlt(dc, 0, 0, 4, 1, from, 0, 0, SRCCOPY));
  for (int i = 0; i < 4; i++)
    assert(pixels[11 - i] == source[i]);
  assert(SetLayout(dc, 9) == 1);
  assert(StretchBlt(dc, 0, 1, 4, 1, from, 0, 0, 4, 1, SRCCOPY));
  for (int i = 0; i < 4; i++)
    assert(pixels[12 + 8 + i] == source[i]);
  assert(SetLayout(dc, 0) == 9 && SetLayout(from, 1) == 0);
  assert(BitBlt(dc, 0, 2, 4, 1, from, 0, 0, SRCCOPY));
  for (int i = 0; i < 4; i++)
    assert(pixels[24 + i] == source[3 - i]);
  assert(SetLayout(from, 9) == 1 &&
         BitBlt(dc, 0, 3, 4, 1, from, 0, 0, SRCCOPY));
  for (int i = 0; i < 4; i++)
    assert(pixels[36 + i] == source[i]);
  assert(SetLayout(dc, 1) == 0);
  HRGN r = CreateRectRgn(1, 1, 3, 4), out = CreateRectRgn(0, 0, 0, 0);
  assert(SelectClipRgn(dc, r) == SIMPLEREGION && GetClipRgn(dc, out) == 1 &&
         EqualRgn(r, out));
  assert(DeleteObject(r) && DeleteObject(out));
  assert(SelectClipRgn(dc, 0));
  struct w32_gdi_font_provider provider = {
      .metrics = rtl_metrics, .raster = rtl_raster, .free_glyph = rtl_free};
  HFONT font = w32_gdi_create_font(&provider, 0, 64);
  assert(font && SelectObject(dc, font));
  SetTextColor(dc, 0x0000ff);
  SetBkMode(dc, TRANSPARENT);
  assert(TextOutA(dc, 0, 6, "AB", 2));
  assert(pixels[6 * 12 + 8] == 0xff0000 && pixels[6 * 12 + 9] == 0 &&
         pixels[6 * 12 + 10] == 0 && pixels[6 * 12 + 11] == 0xff0000);
  assert(SelectObject(dc, GetStockObject(SYSTEM_FONT)) && DeleteObject(font));
  assert(SetMapMode(dc, MM_ANISOTROPIC));
  assert(SetWindowExtEx(dc, 2, 2, 0) && SetViewportExtEx(dc, 4, 4, 0));
  assert(SetWindowOrgEx(dc, 1, 1, 0) && SetViewportOrgEx(dc, 2, 1, 0));
  p = (POINT){3, 2};
  assert(LPtoDP(dc, &p, 1) && p.x == 5 && p.y == 3);
  assert(DPtoLP(dc, &p, 1) && p.x == 3 && p.y == 2);
  assert(DeleteDC(dc) && DeleteDC(from));
  test_reset();
  puts("PASS RTL layout: inverse transforms, pixels, clipping, saved state, "
       "source/destination blits and bitmap preservation");
}
