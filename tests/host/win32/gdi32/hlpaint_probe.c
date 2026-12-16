/* Exercise the GDI lock boundary, the real DIB reader and fresh heap pages.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "support.h"
#include "../../../../sdk/win32/gdi32/internal.h"
#include "../../../../sdk/win32/gdi32/paint.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

extern BOOL W32API GdiAlphaBlend(HDC,int,int,int,int,HDC,int,int,int,int,DWORD);
static struct ciuki_w32_paint_call last;
static DWORD active, completed, allocs, live;
void gdi_paint_model(const struct ciuki_w32_paint_call *q) {
  assert(gdi_lock_held() && q->sequence);
  if (!q->end) {
    assert(!active);
    active=q->sequence;
  } else {
    assert(q->sequence==active);
    last=*q;
    active=0;
    completed++;
  }
}

/* Model Wine's large HeapAlloc. A new demand-zero block starts 64 bytes
 * into a page. mincore observes residency without faulting in any bits. */
enum { LARGE=640*480*2, PAGES=LARGE/4096+1, LENGTH=PAGES*4096 };
static uint8_t *block;
static void check_pages(int present) {
  unsigned char v[PAGES];
  assert(block && mincore(block,LENGTH,v)==0);
  for (int i=0;i<PAGES;i++) assert((v[i]&1)==present);
}
void *W32API HeapCreate(DWORD flags,DWORD init,DWORD max) {
  assert(!flags && !init && !max);
  return &live;
}
BOOL W32API HeapDestroy(void *heap) {
  assert(heap==&live && !live);
  return 1;
}
void *W32API HeapAlloc(void *heap,DWORD flags,DWORD n) {
  assert(heap==&live && flags==8 && n);
  allocs++; live++;
  if (n!=LARGE) return calloc(1,n);
  assert(!block);
  block=mmap(NULL,LENGTH,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
  assert(block!=MAP_FAILED);
  check_pages(0);
  return block+64;
}
BOOL W32API HeapFree(void *heap,DWORD flags,void *p) {
  assert(heap==&live && live && !flags);
  live--;
  if (block && p==block+64) {
    assert(!munmap(block,LENGTH));
    block=NULL;
  } else free(p);
  return 1;
}
static void storage(HDC dc) {
  HBITMAP b=CreateCompatibleBitmap(dc,640,480);
  assert(b && last.kind==CIUKI_W32_GDI_CREATE && last.target==CIUKI_W32_SURF_DDB);
  assert(last.target_format==CIUKI_W32_FMT_RGB565 && last.target_bpp==16 && last.width==640 && last.height==480);
  check_pages(1);
  assert(DeleteObject(b) && !block && last.kind==CIUKI_W32_GDI_DELETE);
  BITMAPINFOHEADER h={40,32,-24,1,16,0,0,0,0,0,0};
  uint8_t mapping[32*24*2+4];
  memset(mapping,0x77,sizeof(mapping));
  void *bits=NULL;
  b=CreateDIBSection(dc,(const BITMAPINFO *)&h,0,&bits,mapping,4);
  assert(b && bits==mapping+4 && last.target==CIUKI_W32_SURF_SECTION);
  for (unsigned i=0;i<sizeof(mapping);i++) assert(mapping[i]==0x77);
  assert(DeleteObject(b));
  b=CreateDIBSection(dc,(const BITMAPINFO *)&h,0,&bits,NULL,0);
  assert(b && bits);
  for (unsigned i=0;i<32*24*2;i++) assert(!((uint8_t *)bits)[i]);
  assert(DeleteObject(b));
}
static uint8_t staging[32*24*4], video[sizeof(staging)];
static unsigned reads,bytes;
static int W32API front(void *ctx,unsigned op,const RECT *r,const void *ptr,const POINT *p,DWORD v) {
  (void)p;(void)v;
  if (!op) return ctx ? 4 : 3;
  if (op==5) return 1;
  if (op!=6) return 0;
  const struct w32_dib *s=ptr;
  assert(!ctx && !r->left && !r->top && (DWORD)r->right==s->width && (DWORD)r->bottom==s->height);
  unsigned row=(s->width*s->bpp+7)/8;
  for (DWORD y=0;y<s->height;y++) memcpy(s->bits+y*s->pitch,video+y*s->pitch,row);
  reads++;bytes+=row*s->height;
  return 1;
}
static void stale(const struct w32_dib *s) {
  memset(staging,0,sizeof(staging));
  memset(video,0xff,sizeof(video));
  assert(w32_gdi_resident_surface(s,front,NULL));
  reads=bytes=0;
}
static int metrics(void *face,unsigned em,struct w32_gdi_font_metrics *m) {
  (void)face;(void)em;*m=(struct w32_gdi_font_metrics){4*64,0,0,4*64};return 1;
}
static int glyph(void *face,unsigned em,DWORD cp,int index,struct w32_gdi_glyph *g) {
  (void)face;(void)em;(void)cp;(void)index;
  static uint8_t ink[]={128,0,255,255,0,255,128,0};
  *g=(struct w32_gdi_glyph){4,2,4,0,2,4*64,ink};return 1;
}
static void release(void *face,struct w32_gdi_glyph *g) {(void)face;(void)g;}
static void paths(void) {
  struct w32_dib s=test_dib(staging,32,24,16,0,1);
  HDC dc=w32_gdi_surface_dc(&s,(POINT){0},NULL,NULL), mem=CreateCompatibleDC(dc);
  assert(dc && mem);
  stale(&s);
  storage(dc);
  HBITMAP b=CreateCompatibleBitmap(dc,32,24), mask=CreateBitmap(32,24,1,1,NULL);
  uint8_t data[32*24*4];
  BITMAPINFOHEADER h={40,32,-24,1,32,0,0,0,0,0,0};
  assert(b && mask && GetDeviceCaps(dc,BITSPIXEL)==16);
  assert(GetNearestColor(dc,RGB(12,13,14))!=CLR_INVALID);
  assert(GetDIBits(dc,b,0,24,data,(BITMAPINFO *)&h,0)==24 && !reads);
  assert(last.kind==CIUKI_W32_GDI_GET && last.source==CIUKI_W32_SURF_DDB);
  HGDIOBJ old=SelectObject(mem,b);
  HBRUSH brush=CreateSolidBrush(0);
  assert(old && brush);
  RECT all={0,0,32,24}, part={1,1,17,17};
  DWORD a=allocs,n=completed;
  assert(FillRect(dc,&all,brush) && !reads && allocs==a && completed==n+1);
  assert(last.kind==CIUKI_W32_GDI_FILL && last.brush==1 && last.clips==1);
  assert(last.target==CIUKI_W32_SURF_PRIMARY && last.rop==PATCOPY);
  POINT p[]={{2,2},{16,2},{2,16}};
#define FETCH(expr) do { stale(&s); assert((expr)); assert(reads==1 && bytes==s.size); } while (0)
  FETCH(GetPixel(dc,1,1)==RGB(255,255,255));
  assert(GetPixel(dc,1,1)==RGB(255,255,255) && reads==1);
  FETCH(FillRect(dc,&part,brush));
  FETCH(BitBlt(dc,0,0,16,16,mem,0,0,0x00660046));
  assert(last.kind==CIUKI_W32_GDI_BLT && last.rop==0x00660046);
  FETCH(TransparentBlt(dc,0,0,16,16,mem,0,0,16,16,0));
  FETCH(MaskBlt(dc,0,0,16,16,mem,0,0,mask,0,0,0xaacc0020));
  FETCH(PlgBlt(dc,p,mem,0,0,16,16,mask,0,0));
  FETCH(GdiAlphaBlend(dc,0,0,16,16,mem,0,0,16,16,128u<<16));
  FETCH(BitBlt(dc,0,1,32,23,dc,0,0,SRCCOPY)); /* ScrollDC */
  FETCH(BitBlt(mem,0,0,32,24,dc,0,0,SRCCOPY));
  assert(last.source==CIUKI_W32_SURF_PRIMARY && last.target==CIUKI_W32_SURF_DDB);
  assert(SelectObject(mem,mask)==b);
  SetBkColor(dc,RGB(255,255,255));
  FETCH(BitBlt(mem,0,0,32,24,dc,0,0,SRCCOPY));
  assert(GetPixel(mem,0,0)==RGB(255,255,255));
  assert(SelectObject(mem,b)==mask);
  const struct w32_gdi_font_provider provider={.metrics=metrics,.raster=glyph,.free_glyph=release};
  HFONT font=w32_gdi_create_font(&provider,0,4*64);
  assert(font && SelectObject(dc,font));
  SetBkMode(dc,TRANSPARENT);
  FETCH(TextOutA(dc,2,2,"X",1));
  assert(last.kind==CIUKI_W32_GDI_TEXT);
  FETCH(ExtTextOutA(dc,0,0,ETO_OPAQUE,&part,0,0,0));
  struct w32_dib from=test_dib(data,32,24,16,0,1);
  FETCH(w32_gdi_copy_surface(&from,&s,&part));
  FETCH(w32_gdi_copy_surface(&s,&from,&all));
  stale(&s);
  assert(w32_gdi_copy_surface(&from,&s,&all) && !reads);
#undef FETCH
  assert(w32_gdi_resident_surface(&s,front,video));
  HRGN clip=CreateRectRgn(1,1,6,6), second=CreateRectRgn(8,8,12,12);
  assert(CombineRgn(clip,clip,second,RGN_OR)==COMPLEXREGION && SelectClipRgn(dc,clip));
  assert(SetStretchBltMode(dc,COLORONCOLOR));
  assert(StretchBlt(dc,0,0,16,16,mem,0,0,8,8,SRCCOPY) && !reads);
  assert(last.kind==CIUKI_W32_GDI_STRETCH && last.source==CIUKI_W32_SURF_DDB);
  assert(last.target==CIUKI_W32_SURF_OFFSCREEN && last.clips==2 && last.stretch==COLORONCOLOR);
  assert(last.source_width==8 && last.width==16 && last.source_bpp==16 && last.target_bpp==16);
  assert(DeleteObject(clip) && DeleteObject(second));
  assert(w32_gdi_resident_surface(&s,NULL,NULL));
  assert(SelectObject(mem,old) && DeleteDC(mem) && DeleteDC(dc));
  assert(DeleteObject(font) && DeleteObject(brush) && DeleteObject(b) && DeleteObject(mask));
  test_reset();
}
static void packed(void) {
  const unsigned depths[]={1,4,8,16,24,32};
  for (unsigned i=0;i<6;i++) {
    unsigned depth=depths[i], row=(13*depth+7)/8;
    struct w32_dib s=test_dib(staging+1,13,7,depth,1,1);
    HDC dc=w32_gdi_surface_dc(&s,(POINT){0},NULL,NULL);
    assert(dc);
    stale(&s);
    assert(SetPixelV(dc,2,2,0) && reads==1 && bytes==row*7);
    assert(w32_dib_raw(&s,1,2)==(depth==32 ? 0xffffffffu : (1u<<depth)-1));
    for (unsigned y=0;y<7;y++) assert(!s.bits[y*s.pitch+row]);
    assert(w32_gdi_resident_surface(&s,NULL,NULL) && DeleteDC(dc));
    test_reset();
  }
}
int main(void) {
  paths();packed();
  assert(!active && !live);
  puts("PASS hlpaint resident CPU reads, shadow, clip metadata, unaligned rows and 151 private DDB pages");
  return 0;
}
