/* GDI half of hlmenu6_bench.inc, using its authored pixels, boot 179's
 * child bounds, the hlmenu9 solid erase and hlmenu8 stretch workloads.
 * Host CPU time only. SPDX-License-Identifier: LGPL-2.1-or-later */
#include "support.h"
#include "../../../../sdk/win32/gdi32/internal.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

enum { W = 640, H = 480, BW = 196, BH = 26, BMP_OFFSET = 14 + 40 };
static const RECT controls[] = {
    {50,180,246,206}, {50,212,246,238}, {50,244,246,270},
    {50,276,246,302}, {50,308,246,334}, {50,340,246,366},
    {50,372,246,398}, {50,404,246,430}, {50,436,246,462},
    {6,41,168,67}, {592,10,611,29}, {611,10,630,29}};
static const BITMAPINFOHEADER bg = {40,W,H,1,24,0,0,0,0,0,0};
static const BITMAPINFOHEADER row = {40,BW,BH,1,24,0,0,0,0,0,0};
static const BITMAPINFOHEADER half = {40,320,240,1,24,0,0,0,0,0,0};
static struct { BITMAPINFOHEADER h; RGBQUAD colors[256]; } palette;
static _Alignas(4) uint8_t background[W*H*3], button[BW*BH*3], banner[W*100];
static _Alignas(4) uint8_t file_bg[BMP_OFFSET+sizeof(background)], file_row[BMP_OFFSET+sizeof(button)];
static _Alignas(4) uint8_t pixels[W*H*4], before[sizeof(pixels)];
static _Alignas(4) uint8_t video[sizeof(pixels)];
static unsigned read_bytes,uploaded;
static struct w32_dib surface;
static HDC window, memory, screen;
static HBITMAP image, row_image;
static HGDIOBJ original;
static HBRUSH brush;
static unsigned damaged, writes, reads;
static uint64_t ns(void) {
  struct timespec t;
  assert(!clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t));
  return (uint64_t)t.tv_sec*1000000000ull+t.tv_nsec;
}
static void damage(void *unused, const RECT *r) {
  (void)unused;
  damaged += (r->right-r->left)*(r->bottom-r->top);
}
static void written(void *unused, const RECT *r) {
  (void)unused;
  writes += (r->right-r->left)*(r->bottom-r->top);
}
static void solid(void) {
  assert(FillRect(window, &(RECT){0,0,W,H}, brush));
}
static void solid_item(void) {
  HBRUSH b = CreateSolidBrush(RGB(0,255,0));
  assert(b && FillRect(window,controls,b) && DeleteObject(b));
}
static void solid_page(void) {
  HBRUSH b = CreateSolidBrush(RGB(32,48,64));
  assert(b && FillRect(window,&(RECT){0,0,W,H},b) && DeleteObject(b));
}
static HBITMAP create(HDC dc, const BITMAPINFOHEADER *info, const void *bits) {
  HBITMAP b = CreateDIBitmap(dc, info, CBM_INIT, bits, (const BITMAPINFO *)info, DIB_RGB_COLORS);
  assert(b);
  return b;
}
static void load_bg(void) { assert(DeleteObject(create(screen, &bg, background))); }
static void load_row(void) { assert(DeleteObject(create(screen, &row, button))); }
static void file_load_bg(void) { assert(DeleteObject(create(screen, &bg, file_bg+BMP_OFFSET))); }
static void file_load_row(void) { assert(DeleteObject(create(screen, &row, file_row+BMP_OFFSET))); }
static void set_bg(void) {
  assert(SetDIBits(screen, image, 0, H, background, (const BITMAPINFO *)&bg, 0) == H);
}
static void set_row(void) {
  assert(SetDIBits(screen, row_image, 0, BH, button, (const BITMAPINFO *)&row, 0) == BH);
}
static void compatible_bg(void) { assert(DeleteObject(CreateCompatibleBitmap(window,W,H))); }
static void compatible_row(void) { assert(DeleteObject(CreateCompatibleBitmap(window,BW,BH))); }
static void display_dc(void) { assert(DeleteDC(CreateDCA("DISPLAY",0,0,0))); }
static void memory_dc(void) { assert(DeleteDC(CreateCompatibleDC(window))); }
static void select_pair(void) {
  HGDIOBJ saved = SelectObject(memory, row_image);
  assert(saved && SelectObject(memory, saved));
}
static void copy(HDC dc, const RECT *r) {
  if (!r) assert(StretchBlt(window,0,0,W,H,dc,0,0,W,H,SRCCOPY));
  else assert(BitBlt(window,r->left,r->top,r->right-r->left,r->bottom-r->top,dc,0,0,SRCCOPY));
}
static void copy_bg(void) { copy(memory,0); }
static void bitblt_bg(void) { assert(BitBlt(window,0,0,W,H,memory,0,0,SRCCOPY)); }
static void copy_row(void) { copy(memory, controls); }
static void copy_short(void) { copy(memory, controls+9); }
static void copy_icon(void) { copy(memory, controls+10); }
static void title(void) {
  assert(SetDIBitsToDevice(window,0,70,W,100,0,0,0,100,banner,(const BITMAPINFO *)&palette,0)==100);
}
static void stretch(void) {
  assert(StretchDIBits(window,0,0,W,H,0,0,320,240,background,(const BITMAPINFO *)&half,0,SRCCOPY)==240);
}
static void stretch_indexed(void) {
  /* The sampled copy_row arm includes indexed magnification. Its source
   * dimensions were not logged. Exercise it with hm6's authored banner. */
  assert(StretchDIBits(window,0,70,W,100,0,0,320,50,banner,(const BITMAPINFO *)&palette,0,SRCCOPY)==50);
}
static void double_buffer(void) {
  HDC target=CreateCompatibleDC(window);
  HBITMAP buffer=CreateCompatibleBitmap(window,W,H);
  HGDIOBJ old=SelectObject(target,buffer);
  assert(target && buffer && old);
  assert(BitBlt(target,0,0,W,H,memory,0,0,SRCCOPY));
  assert(BitBlt(window,0,0,W,H,target,0,0,SRCCOPY));
  assert(SelectObject(target,old) && DeleteObject(buffer) && DeleteDC(target));
}
/* Same application calls and resources in both binaries. The aligned
 * RT_BITMAP and packed BMP variants differ only in the first BYTE address.
 * Include the display and memory DC lifetimes from dialog.c and hm6_bitmap_draw. */
static void draw(const RECT *r, const void *bits) {
  HDC display = CreateDCA("DISPLAY",0,0,0);
  assert(display);
  HBITMAP b = create(display, r ? &row : &bg, bits);
  assert(DeleteDC(display));
  HDC mem = CreateCompatibleDC(window);
  HGDIOBJ old = SelectObject(mem,b);
  assert(mem && old);
  copy(mem,r);
  assert(SelectObject(mem,old) && DeleteDC(mem) && DeleteObject(b));
}
static void erase(void) { draw(NULL,background); }
static void owner(void) { draw(controls,button); }
static void paint(const uint8_t *full, const uint8_t *small) {
  draw(NULL,full); /* WM_ERASEBKGND in the bitmap fixture */
  for (unsigned i=0; i<sizeof(controls)/sizeof(*controls); i++) draw(controls+i,small);
  title();
}
static void resource_paint(void) { paint(background,button); }
static void file_paint(void) { paint(file_bg+BMP_OFFSET,file_row+BMP_OFFSET); }
static void plain(void) {
  memset(pixels,0,W*H*2);
  __asm__ volatile("" : : "r"(pixels) : "memory");
}
static void measure(const char *name, void (*fn)(void), unsigned count) {
  uint64_t best = UINT64_MAX;
  fn();
  for (unsigned r=0; r<5; r++) {
    uint64_t start=ns();
    for (unsigned i=0; i<count; i++) fn();
    uint64_t elapsed=ns()-start;
    if (elapsed<best) best=elapsed;
  }
  printf("COST %s ns=%llu\n",name,(unsigned long long)(best/count));
}
static void init(unsigned depth) {
  surface=test_dib(pixels,W,H,depth,0,1);
  memset(pixels,0xa5,sizeof(pixels));
  assert(w32_gdi_set_desktop(&surface));
  window=w32_gdi_surface_dc(&surface,(POINT){0},damage,0);
  assert(window && w32_gdi_surface_write_hook(window,written));
  screen=CreateDCA("DISPLAY",0,0,0);
  memory=CreateCompatibleDC(window);
  assert(screen && memory);
  image=create(screen,&bg,background);
  row_image=create(screen,&row,button);
  BITMAP b;
  assert(GetObjectA(image,sizeof(b),&b)==sizeof(b) && b.bmBitsPixel==depth && !b.bmBits);
  original=SelectObject(memory,image);
  assert(original);
  brush=CreateSolidBrush(RGB(32,48,64));
  assert(brush);
}
static void finish(void) {
  assert(SelectObject(memory,original) && DeleteObject(image) && DeleteObject(row_image));
  assert(DeleteObject(brush) && DeleteDC(memory) && DeleteDC(window) && DeleteDC(screen));
  test_reset();
}
static void check_owner(void) {
  memset(pixels,0x53,sizeof(pixels));
  memcpy(before,pixels,sizeof(pixels));
  damaged=writes=0;
  long bytes=test_bytes;
  owner();
  assert(test_bytes==bytes && damaged==BW*BH && writes==BW*BH);
  unsigned stride=surface.bpp/8;
  for (unsigned y=0;y<H;y++) for (unsigned x=0;x<W;x++)
    if (x<50 || x>=50+BW || y<180 || y>=180+BH)
      assert(!memcmp(pixels+(y*W+x)*stride,before+(y*W+x)*stride,stride));
}
/* USER's buffered primary (3) and shadowed resident window (4). A read
 * really fetches the requested region from independent front storage.
 * WRITE acknowledges staging. USER publishes the union after painting. */
static int W32API resident(void *ctx,unsigned op,const RECT *r,const void *src,const POINT *p,DWORD v) {
  (void)p; (void)v;
  if (!op) return ctx ? 4 : 3;
  if (op!=5 && op!=6) return 0;
  assert(((const struct w32_dib *)src)->bits==pixels);
  if (op==5) return 1;
  assert(!ctx && r->left>=0 && r->right<=W && r->top>=0 && r->bottom<=H);
  reads++;
  unsigned bytes=surface.bpp/8, row_bytes=(r->right-r->left)*bytes;
  for (int y=r->top;y<r->bottom;y++) {
    unsigned offset=y*surface.pitch+r->left*bytes;
    memcpy(pixels+offset,video+offset,row_bytes);
    read_bytes+=row_bytes;
  }
  return 1;
}
/* The trial counts three erases and fourteen owner draws. The identities
 * of the two repeats and the contents of the other WM_PAINTs are unknown. */
static void trial_page(void) {
  erase(); erase(); resource_paint(); owner(); owner();
  memcpy(video,pixels,surface.size);
  uploaded+=surface.size;
}
static void trial(int shadow,int timing) {
  memset(video,0x53,sizeof(video));
  memset(pixels,shadow ? 0x53 : 0xa5,sizeof(pixels));
  assert(w32_gdi_resident_surface(&surface,resident,shadow ? video : NULL));
  reads=read_bytes=uploaded=0;
  trial_page();
  assert(uploaded==surface.size && (!shadow || !read_bytes));
  if (timing) {
    const char *name=shadow ? "resident-window" : "resident-primary";
    printf("TRANSFER %s reads=%u read_bytes=%u uploaded=%u\n",name,reads,read_bytes,uploaded);
    measure(name,trial_page,8);
  } else assert(fwrite(video,1,sizeof(video),stdout)==sizeof(video));
  assert(w32_gdi_resident_surface(&surface,NULL,NULL));
}
static void check_resident(void) {
  reads=read_bytes=0;
  assert(w32_gdi_resident_surface(&surface,resident,NULL));
  compatible_row();
  assert(!reads);
  solid();
  assert(!reads);
  assert(w32_gdi_resident_surface(&surface,resident,NULL));
  assert(FillRect(window,controls,brush) && reads==1);
  assert(read_bytes==surface.size);
  assert(w32_gdi_resident_surface(&surface,NULL,NULL));
}
/* The two islands in hm7_dib cover 104 pixels of a full-size request.
 * The second pass changes the selected section directly. */
static void islands(int timing) {
  BITMAPINFOHEADER h={40,W,-H,1,32,0,0,0,0,0,0};
  void *bits=NULL;
  HBITMAP b=CreateDIBSection(memory,(const BITMAPINFO *)&h,0,&bits,NULL,0);
  HRGN a=CreateRectRgn(300,320,312,326), c=CreateRectRgn(400,420,408,424);
  assert(b && bits && a && c && CombineRgn(a,a,c,RGN_OR)==COMPLEXREGION);
  assert(SelectClipRgn(window,a)==COMPLEXREGION);
  assert(DeleteObject(a) && DeleteObject(c));
  if (timing) measure("clipped-ddb",bitblt_bg,128);
  HGDIOBJ old=SelectObject(memory,b);
  assert(old);
  memset(bits,0x80,W*H*4);
  damaged=writes=0;
  bitblt_bg();
  assert(damaged==104 && writes==104);
  if (timing) measure("clipped-section",bitblt_bg,128);
  DWORD first=w32_dib_raw(&surface,300,320);
  ((DWORD *)bits)[320*W+300]=0x123456;
  bitblt_bg();
  assert(w32_dib_raw(&surface,300,320)!=first);
  assert(SelectObject(memory,old) && DeleteObject(b) && SelectClipRgn(window,0));
}
/* Clipped left/top phase, DWORD padding, repeats, bottom-up destinations
 * and OOM before the first store, against the scalar row oracle. */
static void indexed_clips(void) {
  _Alignas(4) uint8_t input[32*17], actual[52*4*33], expect[sizeof(actual)];
  for (unsigned i=0;i<sizeof(input);i++) input[i]=(uint8_t)(i*11u+77u);
  const unsigned depths[] = {1, 4, 8};
  for (unsigned i=0;i<3;i++) {
    unsigned bpp=depths[i];
    for (unsigned top=0;top<2;top++) for (unsigned dst=16;dst<=24;dst+=8) {
      struct w32_dib s=test_dib(input,32,17,bpp,0,!top),d=test_dib(expect,52,33,dst,0,top);
      for (int width=27;width<=47;width+=5) {
        RECT clip={3,1,width-4,25};
        struct gdi_dib_copy q;
        memset(expect,0xa5,sizeof(expect));
        assert(gdi_dib_copy_prepare(&q,&d,-2,-1,width,29,&s,3,1,27,15,COLORONCOLOR));
        gdi_wine_engine=0;
        gdi_dib_copy_rect(&q,&clip);
        gdi_wine_engine=1;
        d.bits=actual;
        for (int fail=-1;fail<=0;fail++) {
          memset(actual,0xa5,sizeof(actual));
          test_fail_after=fail;
          gdi_dib_copy_rect(&q,&clip);
          test_fail_after=-1;
          assert(!memcmp(expect,actual,sizeof(actual)));
        }
        d.bits=expect;
      }
    }
  }
}
static void output(void) {
  assert(fwrite(pixels,1,sizeof(pixels),stdout)==sizeof(pixels));
}
int main(int argc, char **argv) {
  for (unsigned i=0;i<sizeof(background);i++) background[i]=(uint8_t)((i+40)*13u);
  for (unsigned i=0;i<sizeof(button);i++) button[i]=(uint8_t)((i+40)*13u);
  memcpy(file_bg+BMP_OFFSET,background,sizeof(background));
  memcpy(file_row+BMP_OFFSET,button,sizeof(button));
  palette.h=(BITMAPINFOHEADER){40,640,100,1,8,0,0,0,0,256,0};
  for (unsigned i=0;i<256;i++) palette.colors[i]=(RGBQUAD){i,i,i,0};
  for (unsigned i=0;i<sizeof(banner);i++) banner[i]=(uint8_t)(i*7);
  if (argc>1) {
    if (!strcmp(argv[1],"resident")) {
      init(16); check_resident(); indexed_clips(); finish(); return 0;
    }
    const unsigned depths[]={8,16,24,32};
    for (unsigned i=0;i<4;i++) {
      init(depths[i]);
      if (!strcmp(argv[1],"trial")) {
        trial(0,0); trial(1,0); finish(); continue;
      }
      check_owner(); output();
      solid(); output();
      resource_paint(); output();
      solid(); file_paint(); output();
      stretch(); output();
      stretch_indexed(); output();
      islands(0); output();
      finish();
    }
    return 0;
  }
  init(16);
  measure("solid-erase",solid,128);
  measure("memset",plain,128);
  measure("solid-page",solid_page,128);
  measure("solid-item",solid_item,128);
  measure("display-dc",display_dc,256);
  measure("memory-dc",memory_dc,256);
  measure("select-pair",select_pair,256);
  measure("compatible-bg",compatible_bg,32);
  measure("compatible-row",compatible_row,128);
  measure("load-bg",load_bg,16);
  measure("load-row",load_row,64);
  measure("file-bg",file_load_bg,6);
  measure("file-row",file_load_row,32);
  measure("set-bg",set_bg,16);
  measure("set-row",set_row,64);
  measure("background-copy",copy_bg,64);
  measure("background-bitblt",bitblt_bg,64);
  measure("double-buffer",double_buffer,32);
  islands(1);
  assert(SelectObject(memory,row_image));
  measure("button-copy",copy_row,128);
  measure("short-copy",copy_short,128);
  measure("icon-copy",copy_icon,128);
  measure("banner",title,64);
  measure("stretch24",stretch,32);
  measure("stretch-indexed",stretch_indexed,32);
  measure("bitmap-erase",erase,16);
  measure("owner",owner,64);
  measure("resource-paint",resource_paint,16);
  measure("file-paint",file_paint,6);
  trial(0,1); trial(1,1);
  check_owner();
  finish();
  puts("PASS hlpaint bounded button and replay");
  return 0;
}
