/* Boot 176 conversion workloads, authored pixels, TSC cost per output
 * pixel. No game assets. SPDX-License-Identifier: LGPL-2.1-or-later */
#include "support.h"
#include "../../../../sdk/win32/gdi32/internal.h"
#include "../../../../sdk/win32/gdi32/wine_dib.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint64_t hash(const void *p,size_t n) {
  const unsigned char *b=p;uint64_t v=1469598103934665603ull;
  for (size_t i=0;i<n;i++) v=(v^b[i])*1099511628211ull;
  return v;
}
static void rows(unsigned sbpp,unsigned sw,unsigned sh,unsigned dw,unsigned dh,unsigned dbpp) {
  uint8_t *in=malloc(sw*sh*4),*out=malloc(dw*dh*4);assert(in && out);
  struct w32_dib s=test_dib(in,sw,sh,sbpp,0,0),d=test_dib(out,dw,dh,dbpp,0,1);
  if (dbpp==16) {d.masks[0]=0xf800;d.masks[1]=0x7e0;d.masks[2]=31;}
  if (sbpp==16) {s.masks[0]=0xf800;s.masks[1]=0x7e0;s.masks[2]=31;}
  if (sbpp==8) {s.color_count=256;for (unsigned n=0;n<256;n++) s.colors[n]=(n*65537u)^0x123456;}
  for (unsigned y=0;y<sh;y++) for (unsigned x=0;x<sw;x++)
    w32_dib_put(&s,x,y,sbpp==8 ? (x+y)%256 : ((x*37+y*53)*65793u)&0xffffff);
  memset(out,0,d.size);
  struct gdi_dib_copy c;assert(gdi_dib_copy_prepare(&c,&d,0,0,dw,dh,&s,0,0,sw,sh,3));
  RECT all={0,0,(LONG)dw,(LONG)dh};
  uint64_t best=UINT64_MAX;
  for (unsigned repeat=0;repeat<5;repeat++) {
    uint64_t start=__builtin_ia32_rdtsc();
    for (unsigned n=0;n<64;n++) gdi_dib_copy_rect(&c,&all);
    uint64_t cycles=__builtin_ia32_rdtsc()-start;if (cycles<best) best=cycles;
  }
  for (unsigned y=0;y<dh;y++) for (unsigned x=0;x<dw;x++) {
    unsigned xx=x*sw/dw,yy=y*sh/dh;
    DWORD rgb=sbpp==8 ? (((xx+yy)%256)*65537u)^0x123456 : ((xx*37+yy*53)*65793u)&0xffffff;
    if (sbpp==16) {
      unsigned r=(rgb>>11)&31,g=(rgb>>5)&63,b=rgb&31;
      rgb=((r<<3|r>>2)<<16)|((g<<2|g>>4)<<8)|(b<<3|b>>2);
    }
    DWORD expected=dbpp==16 ? ((rgb>>8)&0xf800)|((rgb>>5)&0x7e0)|((rgb>>3)&31) : rgb;
    assert(w32_dib_raw(&d,x,y)==expected);
  }
  printf("COST rows-%u-to%u %ux%u-to-%ux%u cycles_per_pixel_x1000=%llu hash=%016llx\n",
      sbpp,dbpp,sw,sh,dw,dh,(unsigned long long)(best*1000/(64ull*dw*dh)),(unsigned long long)hash(out,d.size));
  free(in);free(out);
}
static void mono(void) {
  for (unsigned width=1;width<=643;width=width<17 ? width+1 : width+313) {
    unsigned height=7,pitch=(width+31)/32*4;
    uint16_t *in=malloc((width+1)*height*2);uint8_t *out=malloc((pitch+8)*height);assert(in && out);
    for (unsigned top=0;top<2;top++) {
      struct wine_dib s={(uint8_t *)in,(int)width,(int)height,(int)((width+1)*2),top,16,{0xf800,0x7e0,31},0,0};
      /* Odd WORD pitches deliberately use the fallback's alignment rules. */
      if (s.pitch&3) s.pitch+=2;
      free(in);in=malloc((size_t)s.pitch*height);assert(in);s.bits=(uint8_t *)in;
      struct wine_dib d={out,(int)width,(int)height,(int)(pitch+8),!top,1,{0,0,0},0,0};
      for (unsigned y=0;y<height;y++) for (unsigned x=0;x<width;x++) {
        uint16_t pixel=(x+y)%3 ? 0x0419 : 0xf800;
        memcpy(s.bits+(top?y:height-1-y)*s.pitch+x*2,&pixel,2);
      }
      memset(out,0xa5,(pitch+8)*height);
      assert(wine_dib_mono(&d,&s,0x0080c8)); /* key quantised to 565 */
      for (unsigned y=0;y<height;y++) {
        unsigned off=(d.top_down?y:height-1-y)*d.pitch;
        for (unsigned x=0;x<width;x++) assert(((out[off+x/8]>>(7-x%8))&1)==!!((x+y)%3));
        for (unsigned x=pitch;x<pitch+8;x++) assert(out[off+x]==0xa5);
      }
    }
    free(in);free(out);
  }
  /* The legacy helper adjusts Wine's bottom-up view for a destination
   * taller than the source. Preserve its addressing and untouched rows. */
  {
    uint16_t in[8]={0x0419,0xf800,0x0419,0,0xf800,0x0419,0xf800,0};
    uint8_t out[32];memset(out,0xa5,sizeof(out));
    struct wine_dib s={(uint8_t *)in,3,2,8,1,16,{0xf800,0x7e0,31},0,0};
    struct wine_dib d={out,35,4,8,0,1,{0,0,0},0,0};
    assert(wine_dib_mono(&d,&s,0x0080c8));
    assert(out[16]==0x40 && out[24]==0xa0);
    for (unsigned y=2;y<4;y++) {
      for (unsigned x=1;x<4;x++) assert(out[y*8+x]==0);
      for (unsigned x=4;x<8;x++) assert(out[y*8+x]==0xa5);
    }
    for (unsigned i=0;i<16;i++) assert(out[i]==0xa5);
  }
  uint16_t *in=malloc(640*100*2);uint8_t *out=malloc(80*100);assert(in && out);
  for (unsigned i=0;i<640*100;i++) in[i]=i%3 ? 0x0419 : 0xf800;
  struct wine_dib s={(uint8_t *)in,640,100,1280,1,16,{0xf800,0x7e0,31},0,0};
  struct wine_dib d={out,640,100,80,1,1,{0,0,0},0,0};
  uint64_t best=UINT64_MAX;
  for (unsigned r=0;r<5;r++) {
    uint64_t start=__builtin_ia32_rdtsc();
    for (unsigned n=0;n<64;n++) assert(wine_dib_mono(&d,&s,0x0080c8));
    uint64_t cycles=__builtin_ia32_rdtsc()-start;if (cycles<best) best=cycles;
  }
  printf("COST mono565 640x100 cycles_per_pixel_x1000=%llu hash=%016llx\n",
      (unsigned long long)(best*1000/(64ull*640*100)),(unsigned long long)hash(out,80*100));
  free(in);free(out);
}
static void rops(void) {
  enum {W=640,H=100};
  uint16_t *pixels=malloc(W*H*2);uint8_t *mask=malloc(W*H/8);assert(pixels && mask);
  memset(mask,0x73,W*H/8);
  struct w32_dib target=test_dib(pixels,W,H,16,0,1);target.masks[0]=0xf800;target.masks[1]=0x7e0;target.masks[2]=31;
  HDC dest=w32_gdi_surface_dc(&target,(POINT){0},NULL,NULL),source=CreateCompatibleDC(dest);
  HBITMAP mono=CreateBitmap(W,H,1,1,mask),color=CreateCompatibleBitmap(dest,W,H);
  HGDIOBJ old=SelectObject(source,mono);assert(old && color);
  for (unsigned i=0;i<W*H;i++) pixels[i]=(uint16_t)(i*37)^0x4ab1;
  assert(SetBitmapBits(color,W*H*2,pixels)==W*H*2);
  SetBkColor(dest,0xffffff);SetTextColor(dest,0);
  static const DWORD ops[]={SRCAND,SRCAND,SRCPAINT};
  static const char *names[]={"expand1-to565-AND","rop565-AND","rop565-OR"};
  for (unsigned kind=0;kind<3;kind++) {
    if (kind) {assert(SelectObject(source,color));for(unsigned i=0;i<W*H;i++) pixels[i]=(uint16_t)(i*19);}
    else for(unsigned i=0;i<W*H;i++) pixels[i]=0xf30f;
    uint64_t best=UINT64_MAX;
    for (unsigned repeat=0;repeat<5;repeat++) {
      uint64_t start=__builtin_ia32_rdtsc();
      for (unsigned n=0;n<64;n++) assert(BitBlt(dest,0,0,W,H,source,0,0,ops[kind]));
      uint64_t cycles=__builtin_ia32_rdtsc()-start;if (cycles<best) best=cycles;
    }
    printf("COST %s 640x100 cycles_per_pixel_x1000=%llu hash=%016llx\n",names[kind],
        (unsigned long long)(best*1000/(64ull*W*H)),(unsigned long long)hash(pixels,W*H*2));
  }
  assert(SelectObject(source,old) && DeleteObject(mono) && DeleteObject(color) && DeleteDC(source) && DeleteDC(dest));
  free(mask);free(pixels);
}
int main(void) {
  rows(24,320,240,640,480,16);rows(24,640,480,640,480,16);rows(8,640,100,640,100,16);
  rows(16,640,480,640,480,32);rows(24,640,480,640,480,32);
  mono();rops();test_reset();puts("PASS fx-hlmenu8 conversion reference and costs");return 0;
}
