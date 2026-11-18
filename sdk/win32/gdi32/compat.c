/* Small public GDI aliases and mapping helpers. SPDX-License-Identifier:
 * LGPL-2.1-or-later */
#include "internal.h"
HDC W32API CreateICA(const char *driver, const char *device, const char *out,
                     const void *mode) {
  return CreateDCA(driver, device, out, mode);
}
HDC W32API CreateICW(const WCHAR *driver, const WCHAR *device, const WCHAR *out,
                     const void *mode) {
  return CreateDCW(driver, device, out, mode);
}
BOOL W32API OffsetViewportOrgEx(HDC h, int x, int y, POINT *old) {
  GDI_GUARD;
  struct dc *d = gdi_dc(h);
  if (!d || (int64_t)d->s.viewport_org.x + x < -GDI_LIMIT ||
      (int64_t)d->s.viewport_org.x + x > GDI_LIMIT ||
      (int64_t)d->s.viewport_org.y + y < -GDI_LIMIT ||
      (int64_t)d->s.viewport_org.y + y > GDI_LIMIT)
    return 0;
  return SetViewportOrgEx(h, d->s.viewport_org.x + x, d->s.viewport_org.y + y,
                          old);
}
BOOL W32API OffsetWindowOrgEx(HDC h, int x, int y, POINT *old) {
  GDI_GUARD;
  struct dc *d = gdi_dc(h);
  if (!d || (int64_t)d->s.window_org.x + x < -GDI_LIMIT ||
      (int64_t)d->s.window_org.x + x > GDI_LIMIT ||
      (int64_t)d->s.window_org.y + y < -GDI_LIMIT ||
      (int64_t)d->s.window_org.y + y > GDI_LIMIT)
    return 0;
  return SetWindowOrgEx(h, d->s.window_org.x + x, d->s.window_org.y + y, old);
}
static int scale(HDC h, int xn, int xd, int yn, int yd, SIZE *old, int window) {
  struct dc *d = gdi_dc(h);
  if (!d || !xd || !yd)
    return 0;
  SIZE s = window ? d->s.window_ext : d->s.viewport_ext;
  if (d->s.map < MM_ISOTROPIC) {
    if (old)
      *old = s;
    return 1;
  }
  int64_t x = (int64_t)s.cx * xn / xd, y = (int64_t)s.cy * yn / yd;
  if (!x || !y || x < -GDI_LIMIT || x > GDI_LIMIT || y < -GDI_LIMIT ||
      y > GDI_LIMIT)
    return 0;
  return window ? SetWindowExtEx(h, (int)x, (int)y, old)
                : SetViewportExtEx(h, (int)x, (int)y, old);
}
BOOL W32API ScaleViewportExtEx(HDC h, int xn, int xd, int yn, int yd,
                               SIZE *old) {
  GDI_GUARD;
  return scale(h, xn, xd, yn, yd, old, 0);
}
BOOL W32API ScaleWindowExtEx(HDC h, int xn, int xd, int yn, int yd, SIZE *old) {
  GDI_GUARD;
  return scale(h, xn, xd, yn, yd, old, 1);
}
BOOL W32API ResizePalette(HPALETTE h, unsigned count) {
  GDI_GUARD;
  struct object *o = gdi_object(h, GDI_PALETTE);
  if (!o || o->stock || !count || count > 256)
    return 0;
  for (unsigned i = o->u.palette.count; i < count; i++)
    o->u.palette.entries[i] = (PALETTEENTRY){0};
  o->u.palette.count = count;
  o->u.palette.dirty = 1;
  return 1;
}
unsigned W32API GetSystemPaletteUse(HDC h) {
  GDI_GUARD;
  return gdi_dc(h) ? 1 : 0;
}
unsigned W32API SetSystemPaletteUse(HDC h, unsigned use) {
  GDI_GUARD;
  return gdi_dc(h) && use == 1 ? 1 : 0;
}
DWORD W32API GdiSetBatchLimit(DWORD limit) {
  (void)limit;
  return 1;
}
BOOL W32API GetTextExtentPointA(HDC h, const char *s, int n, SIZE *out) {
  return GetTextExtentPoint32A(h, s, n, out);
}
BOOL W32API GetTextExtentPointW(HDC h, const WCHAR *s, int n, SIZE *out) {
  return GetTextExtentPoint32W(h, s, n, out);
}
/* fx-inst-sysfacts: LineDDA, a Windows 95/98 GDI32 export (Platform SDK
 * "LineDDA"; Delphi's Graphics unit imports it statically, so every Inno
 * Setup 2-5 setup program was refused at load without it). It calls the
 * callback for each point of the line from the start to the end point,
 * the end point excluded; the integer DDA is Wine 10.0
 * dlls/gdi32/objects.c LineDDA. No device context is involved. */
typedef void(W32API *GDI_LINEDDAPROC)(int, int, intptr_t); /* LINEDDAPROC: x, y, LPARAM */
BOOL W32API LineDDA(int x, int y, int x_end, int y_end, GDI_LINEDDAPROC callback, intptr_t data) {
  int xadd = 1, yadd = 1, dx = x_end - x, dy = y_end - y, err, erradd;
  if (!callback)
    return 0;
  if (dx < 0) { dx = -dx; xadd = -1; }
  if (dy < 0) { dy = -dy; yadd = -1; }
  if (dx > dy) {          /* more horizontal */
    err = 2 * dy - dx; erradd = 2 * dy - 2 * dx;
    for (int n = 0; n < dx; n++) {
      callback(x, y, data);
      if (err > 0) { y += yadd; err += erradd; } else err += 2 * dy;
      x += xadd;
    }
  } else {                /* more vertical */
    err = 2 * dx - dy; erradd = 2 * dx - 2 * dy;
    for (int n = 0; n < dy; n++) {
      callback(x, y, data);
      if (err > 0) { x += xadd; err += erradd; } else err += 2 * dx;
      y += yadd;
    }
  }
  return 1;
}
