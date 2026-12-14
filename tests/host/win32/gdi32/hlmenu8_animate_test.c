/* Production patched Wine mask/cache functions over production GDI.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "support.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
typedef uint8_t BYTE;
typedef size_t SIZE_T;
typedef unsigned UINT;
typedef uintptr_t UINT_PTR;
typedef BITMAPINFO *LPBITMAPINFO;
static int fail_snapshot;
static void *snapshot_alloc(size_t n) {return fail_snapshot ? NULL : malloc(n);}
#define Alloc snapshot_alloc
#define Free free
#define BI_RGB 0
#define BITSPIXEL 12
extern int W32API GetDeviceCaps(HDC,int);
extern COLORREF W32API GetNearestColor(HDC,COLORREF);
extern int W32API SetDIBits(HDC,HBITMAP,unsigned,unsigned,const void *,const BITMAPINFO *,unsigned);
extern LONG W32API GetBitmapBits(HBITMAP,LONG,void *);
extern DWORD W32API GetTickCount(void);
#define ACS_CENTER 1
#define ACS_TRANSPARENT 2
#define ANIMATE_COLOR_NONE 0xffffffffu
typedef struct {
  BITMAPINFOHEADER *inbih,*outbih;
  const void *indata,*outdata;
  void *hic;
  struct {DWORD dwSuggestedBufferSize;} ash;
  DWORD dwStyle,hwndSelf;
  HBITMAP hbmPrevFrame;
  HBRUSH hbrushBG;
  COLORREF transparentColor;
  HBITMAP maskBitmap;
  BYTE *maskInput;
  SIZE_T maskBytes;
  COLORREF maskKey,maskPrecision,maskPrecisionLow;
  BOOL maskReady,maskSnapshotValid;
  DWORD frameCount,frameMs,frameMax,frameReport,maskHits,frameWidth,frameHeight,frameBpp,frameDecodeMs;
} ANIMATE_INFO;
#include "animate_production.inc"
static unsigned reported_frames,reported_ms;
static int wsprintfA(char *out,const char *format,...) {
  va_list ap;va_start(ap,format);int n=vsnprintf(out,128,format,ap);va_end(ap);assert(n>0 && n<128);return n;
}
static int __wine_dbg_output(const char *line) {
  unsigned v[8];assert(sscanf(line,"ciuki-frame:%u:%u:%u:%u:%u:%u:%u:%u",
      &v[0],&v[1],&v[2],&v[3],&v[4],&v[5],&v[6],&v[7])==8);
  assert(v[0]==74800 && v[5]==640 && v[6]==100 && v[7]==8);
  reported_frames+=v[1];reported_ms+=v[2];return (int)strlen(line);
}
static int SetRect(RECT *r,int l,int t,int right,int bottom) {*r=(RECT){l,t,right,bottom};return 1;}
static int GetWindowRect(DWORD hwnd,RECT *r) {(void)hwnd;*r=(RECT){0,0,640,100};return 1;}
#include "animate_frame_production.inc"
static unsigned masks;
static void check_mask(HBITMAP bitmap,unsigned char ordinary,unsigned char last) {
  unsigned char bits[640*100/8];assert(GetBitmapBits(bitmap,sizeof(bits),bits)==(LONG)sizeof(bits));
  for (unsigned i=0;i<sizeof(bits)-1;i++) assert(bits[i]==ordinary);
  assert(bits[sizeof(bits)-1]==last);
}
struct wine_dib;
int __real_wine_dib_mono(const struct wine_dib *,const struct wine_dib *,uint32_t);
int __wrap_wine_dib_mono(const struct wine_dib *d,const struct wine_dib *s,uint32_t k) {
  masks++;return __real_wine_dib_mono(d,s,k);
}
int main(void) {
  enum {W=640,H=100};
  struct {BITMAPINFOHEADER h;RGBQUAD colors[256];} info={.h={40,W,H,1,8,0,0,0,0,256,0}};
  for (unsigned i=0;i<256;i++) info.colors[i]=(RGBQUAD){i,128,64,0};
  uint8_t *frame=malloc(W*H);uint16_t *pixels=malloc(W*H*2);assert(frame && pixels);
  memset(frame,0,W*H);
  struct w32_dib target=test_dib(pixels,W,H,16,0,1);target.masks[0]=0xf800;target.masks[1]=0x7e0;target.masks[2]=31;
  HDC device=w32_gdi_surface_dc(&target,(POINT){0},NULL,NULL);
  HDC source=CreateCompatibleDC(device),dest=CreateCompatibleDC(device);
  HBITMAP image=CreateCompatibleBitmap(device,W,H),final=CreateCompatibleBitmap(device,W,H);
  HGDIOBJ old=SelectObject(source,image),old_dest=SelectObject(dest,final);assert(old && old_dest);
  ANIMATE_INFO a={.inbih=&info.h,.transparentColor=RGB(64,128,0)};
  for (unsigned n=0;n<3;n++) {
    assert(SetDIBits(source,image,0,H,frame,(const BITMAPINFO *)&info,0)==H);
    BOOL same=ANIMATE_SameMask(&a,source,(const BITMAPINFO *)&info,frame,W*H);
    assert(same==(n!=0));
    ANIMATE_TransparentBlt(&a,dest,source,same);
    assert(masks==1 && a.maskReady && a.maskHits==n);
    check_mask(a.maskBitmap,255,255);
  }
  /* The decoded DIB is bottom-up: this is its logical bottom-right pixel. */
  frame[W-1]=64;assert(!ANIMATE_SameMask(&a,source,(const BITMAPINFO *)&info,frame,W*H));
  assert(SetDIBits(source,image,0,H,frame,(const BITMAPINFO *)&info,0)==H);
  ANIMATE_TransparentBlt(&a,dest,source,FALSE);assert(masks==2);
  check_mask(a.maskBitmap,255,254);
  info.colors[64].rgbRed=192;assert(!ANIMATE_SameMask(&a,source,(const BITMAPINFO *)&info,frame,W*H));
  assert(SetDIBits(source,image,0,H,frame,(const BITMAPINFO *)&info,0)==H);
  ANIMATE_TransparentBlt(&a,dest,source,FALSE);assert(masks==3);
  a.transparentColor=0xffffff;assert(!ANIMATE_SameMask(&a,source,(const BITMAPINFO *)&info,frame,W*H));
  assert(SetDIBits(source,image,0,H,frame,(const BITMAPINFO *)&info,0)==H);
  ANIMATE_TransparentBlt(&a,dest,source,FALSE);assert(masks==4);
  check_mask(a.maskBitmap,0,0);
  /* A -> B through a rejected snapshot -> A: B's successful mask blit
   * must not revalidate the retained snapshot of A. */
  for (unsigned fallback=0;fallback<4;fallback++) {
    info.h.biClrUsed=256;info.h.biCompression=0;
    memset(frame,0,W*H);a.transparentColor=RGB(64,128,0);
    assert(SetDIBits(source,image,0,H,frame,(const BITMAPINFO *)&info,0)==H);
    BOOL same=ANIMATE_SameMask(&a,source,(const BITMAPINFO *)&info,frame,W*H);
    assert(ANIMATE_TransparentBlt(&a,dest,source,same));
    check_mask(a.maskBitmap,255,255);
    memset(frame,64,W*H);
    assert(SetDIBits(source,image,0,H,frame,(const BITMAPINFO *)&info,0)==H);
    if (fallback==0) info.h.biCompression=1;
    if (fallback==1) {info.h.biClrUsed=2;fail_snapshot=1;}
    HBITMAP indexed=0;
    if (fallback==3) {
      indexed=CreateBitmap(W,H,1,8,NULL);assert(indexed && SelectObject(source,indexed));
    }
    assert(!ANIMATE_SameMask(&a,source,(const BITMAPINFO *)&info,frame,fallback==2?1:W*H));
    assert(ANIMATE_TransparentBlt(&a,dest,source,FALSE) && a.maskReady);
    if (indexed) assert(SelectObject(source,image) && DeleteObject(indexed));
    info.h.biCompression=0;info.h.biClrUsed=256;fail_snapshot=0;
    memset(frame,0,W*H);
    assert(SetDIBits(source,image,0,H,frame,(const BITMAPINFO *)&info,0)==H);
    unsigned before=masks;
    assert(!ANIMATE_SameMask(&a,source,(const BITMAPINFO *)&info,frame,W*H));
    assert(ANIMATE_TransparentBlt(&a,dest,source,FALSE) && masks==before+1);
    check_mask(a.maskBitmap,255,255);
    assert(SetDIBits(source,image,0,H,frame,(const BITMAPINFO *)&info,0)==H);
    assert(ANIMATE_SameMask(&a,source,(const BITMAPINFO *)&info,frame,W*H));
    assert(ANIMATE_TransparentBlt(&a,dest,source,TRUE) && masks==before+1);
  }
  /* Restore the prior frame and key for the device-precision checks. */
  frame[W-1]=64;a.transparentColor=0xffffff;
  unsigned prior_masks=masks;
  /* Same input and key, different device quantisation must not hit. */
  HBITMAP other=CreateBitmap(W,H,1,16,NULL);assert(other && SelectObject(source,other));
  assert(SetDIBits(source,other,0,H,frame,(const BITMAPINFO *)&info,0)==H);
  assert(!ANIMATE_SameMask(&a,source,(const BITMAPINFO *)&info,frame,W*H));
  ANIMATE_TransparentBlt(&a,dest,source,FALSE);assert(masks==prior_masks+1);
  /* Seven- and nine-bit channels share the half-intensity probe but have
   * different equality buckets. The low probe must invalidate this hit. */
  struct {BITMAPINFOHEADER h;DWORD masks[3];} format={.h={40,W,H,1,32,3,0,0,0,0,0},.masks={0x7f0000,0xff00,0xff}};
  void *raw;
  HBITMAP seven=CreateDIBSection(source,(const BITMAPINFO *)&format,0,&raw,0,0);assert(seven);
  format.masks[0]=0x1ff0000;
  HBITMAP nine=CreateDIBSection(source,(const BITMAPINFO *)&format,0,&raw,0,0);assert(nine);
  assert(SelectObject(source,seven));
  assert(SetDIBits(source,seven,0,H,frame,(const BITMAPINFO *)&info,0)==H);
  COLORREF half=GetNearestColor(source,RGB(127,127,127));
  COLORREF low=GetNearestColor(source,RGB(2,2,2));
  assert(!ANIMATE_SameMask(&a,source,(const BITMAPINFO *)&info,frame,W*H));
  assert(ANIMATE_TransparentBlt(&a,dest,source,FALSE));
  assert(SelectObject(source,nine));
  assert(SetDIBits(source,nine,0,H,frame,(const BITMAPINFO *)&info,0)==H);
  assert(GetNearestColor(source,RGB(127,127,127))==half && GetNearestColor(source,RGB(2,2,2))!=low);
  assert(!ANIMATE_SameMask(&a,source,(const BITMAPINFO *)&info,frame,W*H));
  assert(ANIMATE_TransparentBlt(&a,dest,source,FALSE));
  assert(SelectObject(source,other) && DeleteObject(seven) && DeleteObject(nine));
  uint8_t short_frame=0;
  assert(!ANIMATE_SameMask(&a,source,(const BITMAPINFO *)&info,&short_frame,1) && !a.maskReady);
  info.h.biClrUsed=2;fail_snapshot=1;
  assert(!ANIMATE_SameMask(&a,source,(const BITMAPINFO *)&info,frame,W*H) && !a.maskReady);
  fail_snapshot=0;assert(!ANIMATE_SameMask(&a,source,(const BITMAPINFO *)&info,frame,W*H));
  assert(!ANIMATE_SameMask(&a,source,(const BITMAPINFO *)&info,frame,W*H-1) && !a.maskReady);
  info.h.biCompression=1;assert(!ANIMATE_SameMask(&a,source,(const BITMAPINFO *)&info,frame,W*H));
  info.h.biCompression=0;info.h.biClrUsed=256;
  HBRUSH background=CreateSolidBrush(RGB(16,32,48));assert(background);
  ANIMATE_INFO stream={.inbih=&info.h,.indata=frame,.ash={W*H},.dwStyle=ACS_TRANSPARENT,
      .hwndSelf=74800,.hbrushBG=background,.transparentColor=ANIMATE_COLOR_NONE};
  memset(pixels,0x5a,W*H*2);test_fail_after=0;
  assert(!ANIMATE_PaintFrame(&stream,device));test_fail_after=-1;
  assert(!stream.frameCount && pixels[0]==0x5a5a && pixels[W*H-1]==0x5a5a);
  unsigned previous_masks=masks;
  for (unsigned n=0;n<3;n++) {
    stream.frameDecodeMs=3;assert(ANIMATE_PaintFrame(&stream,device));
    assert(!stream.frameDecodeMs && masks==previous_masks+1);
    assert(pixels[0]==0x1106 && pixels[W*H-1]==0xc408);
  }
  ANIMATE_FrameReport(&stream);assert(reported_frames==3 && reported_ms>=9);
  assert(DeleteObject(stream.hbmPrevFrame) && DeleteObject(stream.maskBitmap) && DeleteObject(background));
  free(stream.maskInput);
  free(a.maskInput);assert(DeleteObject(a.maskBitmap));
  assert(SelectObject(source,old) && SelectObject(dest,old_dest));
  assert(DeleteObject(image) && DeleteObject(other) && DeleteObject(final));
  assert(DeleteDC(source) && DeleteDC(dest) && DeleteDC(device));
  free(frame);free(pixels);test_reset();
  puts("PASS fx-hlmenu8 production Animate mask/frame: hits, mutation, palette, key, precision, short buffer, allocation failure, composed pixels, numeric timing");
  return 0;
}
