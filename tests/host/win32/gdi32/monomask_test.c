/* fx-hlmenu: colour-to-monochrome BitBlt of a bitmap compatible with a
 * 16-bit window DC.
 *
 * Since fx-hlplay round 2 a window that covers a 16-bit full-screen lease
 * draws into a surface in the mode's own layout (RGB565 or XRGB1555), so
 * CreateCompatibleBitmap on its DC makes a 16-bit bitmap, as on a Windows 98
 * 16-bit desktop. The classic transparent-bitmap sequence (Microsoft KB
 * article "How To Draw a Transparent Bitmap", MFC and comctl32 animate's
 * ANIMATE_TransparentBlt) builds its mask with SetBkColor(source, key) and a
 * SRCCOPY BitBlt into a monochrome bitmap: Windows maps the key to the
 * source device's physical colour and every pixel equal to it becomes 1
 * (Wine 10.0 dlls/win32u/dibdrv/bitblt.c get_pixel_color, primitives.c
 * convert_to_mono). gdi32 compared the expanded pixel with the exact
 * COLORREF instead: a key that 5/6-bit channels cannot hold, or that an
 * 8-bit palette holds only approximately, matched no pixel at all.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "support.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
extern LONG W32API GetBitmapBits(HBITMAP, LONG, void *);

static void no_damage(void *unused, const RECT *r) {
  (void)unused;
  (void)r;
}
/* Bits of a 16x4 monochrome bitmap, row y, column x. */
static int bit(const uint8_t *rows, int x, int y) { return (rows[y * 2 + x / 8] >> (7 - x % 8)) & 1; }
static void check_layout(DWORD r, DWORD g, DWORD b, const char *name) {
  static uint16_t screen[64 * 64];
  struct w32_dib target = test_dib(screen, 64, 64, 16, 0, 1);
  target.masks[0] = r;
  target.masks[1] = g;
  target.masks[2] = b;
  HDC window = w32_gdi_surface_dc(&target, (POINT){0, 0}, no_damage, 0);
  assert(window);
  HDC colour = CreateCompatibleDC(window), mono = CreateCompatibleDC(window);
  HBITMAP image = CreateCompatibleBitmap(window, 16, 4);
  HBITMAP mask = CreateBitmap(16, 4, 1, 1, 0);
  assert(colour && mono && image && mask);
  BITMAP info;
  assert(GetObjectA(image, sizeof(info), &info) == sizeof(info) && info.bmBitsPixel == 16);
  HGDIOBJ old_image = SelectObject(colour, image), old_mask = SelectObject(mono, mask);
  /* A key no 5-bit channel holds exactly (128 and 200 are not x*255/31). */
  const COLORREF key = 0x00c88000u /* RGB(0, 128, 200) */, ink = 0x0000ccffu;
  for (int y = 0; y < 4; y++)
    for (int x = 0; x < 16; x++)
      SetPixel(colour, x, y, (x + y) % 3 ? key : ink);
  SetBkColor(colour, key);
  assert(BitBlt(mono, 0, 0, 16, 4, colour, 0, 0, 0x00cc0020 /* SRCCOPY */));
  uint8_t rows[8];
  assert(GetBitmapBits(mask, sizeof(rows), rows) == (LONG)sizeof(rows));
  unsigned wrong = 0;
  for (int y = 0; y < 4; y++)
    for (int x = 0; x < 16; x++)
      wrong += bit(rows, x, y) != ((x + y) % 3 ? 1 : 0);
  printf("monomask %s: %u of 64 mask bits wrong\n", name, wrong);
  assert(!wrong);
  SelectObject(colour, old_image);
  SelectObject(mono, old_mask);
  DeleteObject(image);
  DeleteObject(mask);
  DeleteDC(colour);
  DeleteDC(mono);
  DeleteDC(window);
}
/* An 8-bit section whose palette holds the key only approximately: the
 * key's nearest palette index is the background (Wine rgb_to_pixel_colortable). */
static void check_palette(void) {
  struct {
    BITMAPINFOHEADER h;
    RGBQUAD colors[3];
  } info = {{40, 16, -4, 1, 8, 0, 0, 0, 0, 3, 0},
            {{0, 0, 0, 0}, {200, 130, 2, 0} /* blue 200, green 130, red 2 */, {255, 255, 255, 0}}};
  void *bits = 0;
  HDC colour = CreateCompatibleDC(0), mono = CreateCompatibleDC(0);
  HBITMAP image = CreateDIBSection(colour, (const BITMAPINFO *)&info, 0, &bits, 0, 0);
  HBITMAP mask = CreateBitmap(16, 4, 1, 1, 0);
  assert(colour && mono && image && bits && mask);
  for (int i = 0; i < 64; i++)
    ((uint8_t *)bits)[i] = i % 5 ? 1 : 2;
  HGDIOBJ old_image = SelectObject(colour, image), old_mask = SelectObject(mono, mask);
  SetBkColor(colour, 0x00c88000u /* RGB(0, 128, 200) */);
  assert(BitBlt(mono, 0, 0, 16, 4, colour, 0, 0, 0x00cc0020));
  uint8_t rows[8];
  assert(GetBitmapBits(mask, sizeof(rows), rows) == (LONG)sizeof(rows));
  unsigned wrong = 0;
  for (int y = 0; y < 4; y++)
    for (int x = 0; x < 16; x++)
      wrong += bit(rows, x, y) != ((y * 16 + x) % 5 ? 1 : 0);
  printf("monomask 8-bit palette: %u of 64 mask bits wrong\n", wrong);
  assert(!wrong);
  SelectObject(colour, old_image);
  SelectObject(mono, old_mask);
  DeleteObject(image);
  DeleteObject(mask);
  DeleteDC(colour);
  DeleteDC(mono);
}
/* Review regression: Wine's nine-bit packing gives 0x7f80, whereas
 * the established spare-bit fallback encodes red 255 as 0x7fc0. */
static void check_spare_bits(void) {
  for (int top=0;top<2;top++) {
    struct { BITMAPINFOHEADER h; DWORD masks[3]; } info={
      {40,16,top?-4:4,1,16,3,0,0,0,0,0},{0x7fc0,0x0038,0x0007}};
    HDC colour=CreateCompatibleDC(0),mono=CreateCompatibleDC(0);
    void *raw=0;
    HBITMAP image=CreateDIBSection(colour,(const BITMAPINFO *)&info,0,&raw,0,0);
    HBITMAP mask=CreateBitmap(16,4,1,1,0);
    assert(image && mask && raw);
    HGDIOBJ old_image=SelectObject(colour,image),old_mask=SelectObject(mono,mask);
    for (unsigned i=0;i<64;i++) {
      static const uint16_t values[]={0x7fc0,0xffc0,0x7f80,0xff80};
      ((uint16_t *)raw)[i]=values[i%4];
    }
    SetBkColor(colour,RGB(255,0,0));
    assert(BitBlt(mono,0,0,16,4,colour,0,0,SRCCOPY));
    uint8_t rows[8];assert(GetBitmapBits(mask,sizeof(rows),rows)==sizeof(rows));
    for (int y=0;y<4;y++) for (int x=0;x<16;x++)
      assert(bit(rows,x,y)==(x%4<2));
    assert(SelectObject(colour,old_image) && SelectObject(mono,old_mask));
    assert(DeleteObject(image) && DeleteObject(mask) && DeleteDC(colour) && DeleteDC(mono));
  }
  puts("PASS monomask spare-bit BI_BITFIELDS: both orientations, ignored spare bit, exact key");
}
int main(void) {
  setbuf(stdout, 0);
  check_layout(0xf800, 0x7e0, 0x1f, "RGB565");
  check_layout(0x7c00, 0x3e0, 0x1f, "XRGB1555");
  check_palette();
  check_spare_bits();
  puts("PASS monomask: SetBkColor key matches 16-bit and palette sources in their own encoding");
  return 0;
}
