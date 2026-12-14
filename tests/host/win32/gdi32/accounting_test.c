/* Post-store oracle independent of damage bounds and API return status.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "support.h"
#include "../../../../sdk/win32/gdi32/internal.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
extern BOOL W32API GdiAlphaBlend(HDC,int,int,int,int,HDC,int,int,int,int,DWORD);
static unsigned coverage[24][32],writes,damages;
static void stored(void *opaque,const RECT *r) {
  (void)opaque;assert(gdi_lock_held());
  assert(r->left>=0 && r->top>=0 && r->right<=32 && r->bottom<=24);
  writes++;
  for(int y=r->top;y<r->bottom;y++)for(int x=r->left;x<r->right;x++)coverage[y][x]++;
}
static void damaged(void *opaque,const RECT *r) {(void)opaque;(void)r;damages++;}
static void clear(void) {writes=damages=0;memset(coverage,0,sizeof(coverage));}
static int metrics(void *face,unsigned em,struct w32_gdi_font_metrics *m) {
  (void)face;(void)em;*m=(struct w32_gdi_font_metrics){4*64,0,0,4*64};return 1;
}
static int glyph(void *face,unsigned em,DWORD cp,int index,struct w32_gdi_glyph *g) {
  (void)face;(void)em;(void)index;static uint8_t ink[]={255,0,0,255,0,255,255,0};
  static uint8_t blank[8]={0};
  *g=(struct w32_gdi_glyph){4,2,4,0,2,4*64,cp==' ' ? blank : ink};return 1;
}
static void free_glyph(void *face,struct w32_gdi_glyph *g) {(void)face;(void)g;}
static const char *paths[]={"pixel","solid","hatch","stroke","polygon","ellipse","frame","invert","flood",
  "icon","copy","stretch","rop","transparent","mask","plg","alpha","text","opaque","path",
  "null-brush","missed-line","clipped-text","colors","blank-glyph","empty-clip","same-store"};
static void raster(const char *path,HDC dc,HDC source,HBITMAP color,HBITMAP mask,HFONT font) {
  RECT r={0,0,16,16};POINT p[]={{2,2},{16,2},{2,16}};
  if(!strcmp(path,"pixel"))assert(SetPixelV(dc,3,3,RGB(20,40,60)));
  else if(!strcmp(path,"solid"))assert(PatBlt(dc,0,0,16,16,PATCOPY));
  else if(!strcmp(path,"hatch")) {
    HBRUSH b=CreateHatchBrush(HS_DIAGCROSS,RGB(20,40,60));HGDIOBJ old=SelectObject(dc,b);
    SetBkMode(dc,TRANSPARENT);assert(PatBlt(dc,0,0,16,16,PATCOPY));assert(SelectObject(dc,old) && DeleteObject(b));
  } else if(!strcmp(path,"stroke")) {MoveToEx(dc,0,0,0);assert(LineTo(dc,16,16));}
  else if(!strcmp(path,"polygon"))assert(Polygon(dc,p,3));
  else if(!strcmp(path,"ellipse"))assert(Ellipse(dc,0,0,16,16));
  else if(!strcmp(path,"frame"))assert(FrameRect(dc,&r,GetStockObject(BLACK_BRUSH)));
  else if(!strcmp(path,"invert"))assert(InvertRect(dc,&r));
  else if(!strcmp(path,"flood"))assert(ExtFloodFill(dc,4,4,RGB(1,2,3),0));
  else if(!strcmp(path,"icon"))assert(w32_gdi_draw_icon(dc,0,0,16,16,color,mask));
  else if(!strcmp(path,"copy"))assert(BitBlt(dc,0,0,16,16,source,0,0,SRCCOPY));
  else if(!strcmp(path,"stretch"))assert(StretchBlt(dc,0,0,16,16,source,0,0,8,8,SRCCOPY));
  else if(!strcmp(path,"rop"))assert(BitBlt(dc,0,0,16,16,source,0,0,0x00660046));
  else if(!strcmp(path,"transparent"))assert(TransparentBlt(dc,0,0,16,16,source,0,0,16,16,RGB(9,8,7)));
  else if(!strcmp(path,"mask"))assert(MaskBlt(dc,0,0,16,16,source,0,0,mask,0,0,0xaacc0020));
  else if(!strcmp(path,"plg"))assert(PlgBlt(dc,p,source,0,0,16,16,mask,0,0));
  else if(!strcmp(path,"alpha"))assert(GdiAlphaBlend(dc,0,0,16,16,source,0,0,16,16,128u<<16));
  else if(!strcmp(path,"text") || !strcmp(path,"blank-glyph")) {
    assert(SelectObject(dc,font));SetBkMode(dc,TRANSPARENT);SetTextColor(dc,RGB(20,40,60));
    assert(TextOutA(dc,2,2,!strcmp(path,"text") ? "X" : " ",1));
  } else if(!strcmp(path,"opaque"))assert(ExtTextOutA(dc,0,0,ETO_OPAQUE,&r,0,0,0));
  else if(!strcmp(path,"path")) {assert(BeginPath(dc) && MoveToEx(dc,0,0,0) && LineTo(dc,15,15) && EndPath(dc) && StrokePath(dc));}
  else if(!strcmp(path,"null-brush")) {assert(SelectObject(dc,GetStockObject(NULL_BRUSH)));assert(PatBlt(dc,0,0,16,16,PATCOPY));}
  else if(!strcmp(path,"missed-line")) {
    HRGN clip=CreateRectRgn(10,2,14,6);assert(clip && SelectClipRgn(dc,clip));assert(DeleteObject(clip));
    assert(MoveToEx(dc,0,0,0) && LineTo(dc,16,16));
  } else if(!strcmp(path,"clipped-text")) {
    RECT outside={20,20,24,24};HRGN clip=CreateRectRgn(0,0,16,16);
    assert(clip && SelectClipRgn(dc,clip));assert(DeleteObject(clip));
    assert(ExtTextOutA(dc,0,0,ETO_CLIPPED|ETO_OPAQUE,&outside,0,0,0));
  } else if(!strcmp(path,"colors"))assert(UpdateColors(dc));
  else if(!strcmp(path,"empty-clip")) {assert(IntersectClipRect(dc,0,0,0,0));assert(PatBlt(dc,0,0,16,16,PATCOPY));}
  else {assert(!strcmp(path,"same-store"));assert(SetPixelV(dc,3,3,GetPixel(dc,3,3)));}
}
static void raster_test(void) {
  unsigned cases=0;
  for(unsigned engine=0;engine<2;engine++)for(unsigned rows=0;rows<2;rows++)
    for(unsigned depth=16;depth<=32;depth+=16)for(unsigned path=0;path<sizeof(paths)/sizeof(*paths);path++) {
      uint8_t pixels[32*24*4],before[sizeof(pixels)],source[sizeof(pixels)],maskbits[32*4];
      memset(pixels,0x59,sizeof(pixels));memset(source,0x35,sizeof(source));memset(maskbits,0xff,sizeof(maskbits));
      memcpy(before,pixels,sizeof(pixels));
      struct w32_dib surface=test_dib(pixels,32,24,depth,0,1);
      HDC dc=w32_gdi_surface_dc(&surface,(POINT){0,0},damaged,0),memory=CreateCompatibleDC(0);
      HBITMAP bitmap=CreateBitmap(32,24,1,32,source),mask=CreateBitmap(32,24,1,1,maskbits);
      HGDIOBJ old=SelectObject(memory,bitmap);assert(dc && old && mask && w32_gdi_surface_write_hook(dc,stored));
      const struct w32_gdi_font_provider provider={.metrics=metrics,.raster=glyph,.free_glyph=free_glyph};
      HFONT font=w32_gdi_create_font(&provider,0,4*64);assert(font);
      gdi_wine_engine=engine;gdi_text_rows=rows;clear();raster(paths[path],dc,memory,bitmap,mask,font);
      int noop=path>=20 && path<26;
      if(noop)assert(!writes && !memcmp(pixels,before,sizeof(pixels)));
      else assert(writes);
      for(unsigned y=0;y<24;y++)for(unsigned x=0;x<32;x++)
        if(memcmp(pixels+y*surface.pitch+x*(depth/8),before+y*surface.pitch+x*(depth/8),depth/8))assert(coverage[y][x]);
      assert(DeleteDC(dc) && SelectObject(memory,old) && DeleteDC(memory));
      assert(DeleteObject(bitmap) && DeleteObject(mask) && DeleteObject(font));test_reset();cases++;
    }
  printf("PASS fx-hlmenu6 r9 raster audit cases=%u routes=%zu engines=2 text_rows=2 depths=16,32\n",cases,sizeof(paths)/sizeof(*paths));
}
struct failing_native { struct w32_dib vram; unsigned op,n,fail; int buffered; };
static int W32API native(void *opaque,unsigned op,const RECT *r,const void *input,const POINT *p,DWORD value) {
  struct failing_native *m=opaque;const struct w32_dib *src=input;
  if(!op)return m->buffered ? 4 : 2;
  if(op==~0u)return 0;
  if(op==m->op && ++m->n==m->fail)return -11;
  if(op==3) {
    for(int y=r->top;y<r->bottom;y++)for(int x=r->left;x<r->right;x++)w32_dib_put(&m->vram,x,y,value);
  } else if(op==5) {
    if(m->buffered)return 1;
    for(int y=r->top;y<r->bottom;y++)for(int x=r->left;x<r->right;x++)
      w32_dib_put(&m->vram,x,y,w32_dib_raw(src,p ? p->x+x-r->left : x,p ? p->y+y-r->top : y));
  } else if(op==6) {
    for(int y=r->top;y<r->bottom;y++)for(int x=r->left;x<r->right;x++)w32_dib_put((struct w32_dib *)src,x,y,w32_dib_raw(&m->vram,x,y));
  } else return 0;
  return 1;
}
static void partial_test(void) {
  unsigned cases=0;
  for(unsigned buffered=0;buffered<2;buffered++)for(unsigned copy=0;copy<2;copy++)for(unsigned fail=1;fail<=2;fail++) {
    if(buffered && !copy)continue;
    uint8_t staging[32*24*4]={0},video[sizeof(staging)]={0},source[sizeof(staging)];memset(source,0x35,sizeof(source));
    struct w32_dib surface=test_dib(staging,32,24,32,0,1),vram=surface;vram.bits=video;
    HDC dc=w32_gdi_surface_dc(&surface,(POINT){0,0},damaged,0),memory=CreateCompatibleDC(0);
    HBITMAP bitmap=CreateBitmap(32,24,1,32,source);HGDIOBJ old=SelectObject(memory,bitmap);
    assert(dc && old && w32_gdi_surface_write_hook(dc,stored));
    HRGN a=CreateRectRgn(2,2,6,6),b=CreateRectRgn(10,2,14,6);
    assert(a && b && CombineRgn(a,a,b,RGN_OR) && SelectClipRgn(dc,a));assert(DeleteObject(a) && DeleteObject(b));
    struct failing_native model={vram,copy ? 5 : 3,0,fail,(int)buffered};
    assert(w32_gdi_resident_surface(&surface,native,&model));clear();
    assert(!(copy ? BitBlt(dc,0,0,20,20,memory,0,0,SRCCOPY) : PatBlt(dc,0,0,20,20,PATCOPY)));
    assert(model.n==(copy ? fail : 2));
    unsigned stored_rects=copy ? (buffered ? fail : fail-1) : 1;
    assert(writes==stored_rects && damages>=stored_rects);
    for(unsigned y=0;y<24;y++)for(unsigned x=0;x<32;x++) {
      unsigned first=copy ? stored_rects>=1 : fail!=1,second=copy ? stored_rects>=2 : fail!=2;
      unsigned expected=y>=2 && y<6 && ((first && x>=2 && x<6) || (second && x>=10 && x<14));
      assert(coverage[y][x]==expected);
    }
    assert(w32_gdi_resident_surface(&surface,0,0));
    assert(DeleteDC(dc) && SelectObject(memory,old) && DeleteDC(memory) && DeleteObject(bitmap));test_reset();cases++;
  }
  printf("PASS fx-hlmenu6 r9 partial raster cases=%u native fill/copy failures=1,2 buffered staging refusal exact rectangles\n",cases);
}
int main(void) {raster_test();partial_test();return 0;}
