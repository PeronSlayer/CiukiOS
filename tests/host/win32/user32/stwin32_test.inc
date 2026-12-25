/* XF-1 through the production LoadImage -> CreateDIBitmap -> GetDIBits
 * path, not just the DIB parser. SPDX-License-Identifier: MIT */
struct st_pixel {unsigned x,y,rgb;};
struct st_bitmap {const unsigned char *data;unsigned bytes,w,h;const struct st_pixel *pixels;unsigned count;};
#include "stwin32-bitmaps.h"
static void test_stwin32_bitmaps(void)
{
  BOOL(W32API *delete_object)(DWORD)=host_gdi_proc("DeleteObject");
  CHECK(delete_object);
  for (unsigned i=0;i<sizeof(st_bitmaps)/sizeof(*st_bitmaps);i++) {
    const struct st_bitmap *s=&st_bitmaps[i];
    bmp_fixture=s->data;bmp_fixture_bytes=s->bytes;
    HANDLE bitmap=LoadImageA(0,"Graphics\\Background Stuff\\stars.bmp",0,0,0,0x10);
    int w,h,bpp;uint32_t pixels[64*64]={0};
    CHECK(bitmap && host_bitmap(U32_PTR(bitmap),&w,&h,&bpp,pixels,64*64));
    CHECK(w==(int)s->w && h==(int)s->h && bpp>1);
    for(unsigned k=0;k<s->count;k++) {
      const struct st_pixel *p=&s->pixels[k];
      CHECK((pixels[p->y*s->w+p->x]&0xffffffu)==p->rgb);
    }
    CHECK(delete_object(U32_PTR(bitmap)));
    bitmap=LoadImageA(0,"Graphics\\Background Stuff\\stars.bmp",0,0,0,0x11); /* explicit monochrome */
    CHECK(bitmap && host_bitmap(U32_PTR(bitmap),&w,&h,&bpp,pixels,64*64) && bpp==1);
    CHECK(delete_object(U32_PTR(bitmap)));
  }
  /* The unscaled black/white 1-bpp special case also remains monochrome. */
  uint8_t mono[66]={'B','M'};w32_put32(mono+2,sizeof(mono));w32_put32(mono+10,62);
  w32_put32(mono+14,40);w32_put32(mono+18,2);w32_put32(mono+22,1);
  w32_put16(mono+26,1);w32_put16(mono+28,1);mono[58]=mono[59]=mono[60]=255;mono[62]=0x40;
  bmp_fixture=mono;bmp_fixture_bytes=sizeof(mono);
  HANDLE blackwhite=LoadImageA(0,"Graphics\\Background Stuff\\stars.bmp",0,0,0,0x10);
  int mw,mh,mbpp;uint32_t pair[2];
  CHECK(blackwhite && host_bitmap(U32_PTR(blackwhite),&mw,&mh,&mbpp,pair,2) && mw==2 && mh==1 && mbpp==1);
  if ((pair[0]&0xffffffu) || (pair[1]&0xffffffu)!=0xffffffu)
    fprintf(stderr,"fx-stwin32 monochrome RGB: %08x %08x\n",pair[0],pair[1]);
  CHECK((pair[0]&0xffffffu)==0 && (pair[1]&0xffffffu)==0xffffffu && delete_object(U32_PTR(blackwhite)));
  bmp_fixture=0;bmp_fixture_bytes=0;
  puts("PASS fx-stwin32 XF-1 production LoadImage colours: CORE24, CORE4, RLE8, RLE4, bfOffBits gap");
  /* The raw fault fixture must draw before its Enter/UD2 step is armed.
   * Without a class brush DefWindowProc validates an untouched surface. */
  WNDCLASSA cls={.lpfnWndProc=DefWindowProcA,.hbrBackground=(HBRUSH)6,.lpszClassName="stwin32 fault"};
  CHECK(RegisterClassA(&cls));
  UINT presents=sent_count(DESK_DAMAGE);
  HWND fault=CreateWindowExA(0,cls.lpszClassName,"CiukiOS fault check",0x10cf0000u,
                            180,140,340,240,0,0,0,0);
  CHECK(fault);
  discard();u32_flush_now();
  CHECK(sent_count(DESK_DAMAGE)>presents);
  CHECK(DestroyWindow(fault) && UnregisterClassA(cls.lpszClassName,0));discard();
  puts("PASS fx-stwin32 fault witness first frame");
}
