/* Actual i386 PE replay, same workload object as the shipped fixture.
 * Only lease/palette/frame transport is supplied here. Independent scalar
 * checks inspect the bytes and palette delivered to the frame boundary.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "../../../../sdk/win32/ddraw/internal.h"
#include "../../../win32/ddraw/scene.h"
DWORD dd8_pe_allocations(void);
DWORD dd8_pe_bytes(void);
static struct dd_lease current;
static uint64_t now;
static DWORD colors[256],frames,palettes,error;
static uint8_t pixels[640*480];
#define CHECK(e) do { if (!(e)) return __LINE__; } while (0)
static BOOL display(struct dd_display *out) {
  *out=(struct dd_display){.width=1024,.height=768,.bpp=32,.vram=4*1024*1024,.count=1,.modes={{640,480,16}}};return 1;
}
static DDRESULT lease(uintptr_t h,DWORD w,DWORD y,DWORD b,struct dd_lease *out) {
  (void)h; current=(struct dd_lease){1,current.token+1,current.generation+1,w,y,b,w,0};*out=current;return 0;
}
static void revoke(uintptr_t h) { (void)h;current.active=0; }
static void poll(uintptr_t h,struct dd_lease *out) { (void)h;*out=current; }
static DDRESULT frame(const struct dd_lease *l,const struct w32_dib *d) {
  if (!l->active || l->token!=current.token || l->generation!=current.generation ||
      d->bpp!=8 || d->width>640 || d->height>480) { error=1;return DDERR_SURFACELOST; }
  for (DWORD y=0;y<d->height;y++) w32_copy(pixels+y*d->width,d->bits+y*d->pitch,d->width);
  frames++;return 0;
}
static DDRESULT palette(const struct dd_lease *l,DWORD first,DWORD count,const DWORD *in) {
  if (!l->active || l->token!=current.token || l->generation!=current.generation || first+count>256) { error=1;return DDERR_SURFACELOST; }
  w32_copy(colors+first,in,count*4);palettes++;return 0;
}
static uint64_t clock_ns(void) { return now; }
static void wait_ns(uint64_t target) { now=target; }
const struct dd_backend dd_native_backend={0};
void dd_native_start(void) {}
void dd_native_stop(void) {}
DDRESULT dd_native_window_mode(uintptr_t h,DWORD w,DWORD y) { (void)h;(void)w;(void)y;return DDERR_UNSUPPORTED; }
/* fx-t23lease native seam: unreachable here (the replay installs its own
 * backend, never dd_native_backend); defined so the PE links. */
DDRESULT dd_native_exclusive_window(uintptr_t h,BOOL changes, BOOL band) { (void)h; (void)band;(void)changes;return DDERR_UNSUPPORTED; }
BOOL dd_native_window_live(uintptr_t h) { return !!h; }
DDRESULT dd_native_fullscreen_window(uintptr_t h,DWORD w,DWORD y) { (void)h;(void)w;(void)y;return DDERR_UNSUPPORTED; }
void dd_native_exclusive_end(uintptr_t o,uintptr_t h,BOOL c) { (void)o;(void)h;(void)c; }
void dd_native_exclusive_primary(uintptr_t h) { (void)h; }
DDRESULT dd_native_exclusive_show(uintptr_t h,BOOL mode) { (void)h;(void)mode;return 0; }
void dd_native_exclusive_shown(uintptr_t h) { (void)h; } /* fx-hlreturn round 7 */
void dd_native_record_modes(DWORD g,DWORD f,DWORD w,DWORD h,DWORD b,DWORD n,DWORD s) { (void)g;(void)f;(void)w;(void)h;(void)b;(void)n;(void)s; }
static const struct dd_backend backend={.display=display,.lease=lease,.release=revoke,.poll=poll,
  .frame=frame,.palette=palette,.clock_ns=clock_ns,.wait_ns=wait_ns};
static int golden(DWORD width,DWORD height,BOOL cycled) {
  CHECK(!error && frames);
  for (DWORD y=0;y<height;y++) for (DWORD x=0;x<width;x++) {
    BOOL opaque=x>=16 && x<80 && y>=16 && y<48 && (((x-16)/8+(y-16)/8)&1);
    CHECK(pixels[y*width+x]==(opaque?2:1));
    CHECK(colors[pixels[y*width+x]]==(cycled?(opaque?0xffff00:0x0000ff):(opaque?0x00ff00:0xff0000)));
  }
  return 0;
}
int W32API entry(void) {
  w32_ddraw_set_backend(&backend);
  const DWORD generations[]={1,2,4,7};
  for (DWORD g=0;g<4;g++) for (DWORD large=0;large<2;large++) {
    DWORD width=large?640:320,height=large?480:200;
    struct dd8_scene s;
    CHECK(dd8_open(&s,1,width,height,generations[g])==0);
    CHECK(golden(width,height,0)==0);
    DWORD before=frames,palette_before=palettes;
    now+=DD_SLOT_NS;
    CHECK(dd8_cycle(&s,1)==0);
    CHECK(frames>before && palettes>palette_before && golden(width,height,1)==0);
    DWORD allocations=dd8_pe_allocations(),bytes=dd8_pe_bytes(),surface_bytes=w32_ddraw_surface_bytes();
    for (DWORD i=0;i<10;i++) {
      current.active=0;current.generation++;
      before=frames;palette_before=palettes;
      CHECK(dd8_loss(&s)==0);
      CHECK(dd8_restore(&s)==-1);
      CHECK(frames==before && palettes==palette_before);
      current.active=1;current.token++;current.generation++;
      CHECK(DD8_LOST(s.primary)==DDERR_SURFACELOST);
      now+=DD_SLOT_NS;
      CHECK(dd8_restore(&s)==0 && golden(width,height,1)==0);
      CHECK(dd8_pe_allocations()==allocations && dd8_pe_bytes()==bytes && w32_ddraw_surface_bytes()==surface_bytes);
    }
    CHECK(dd8_close(&s)==0);
    w32_ddraw_process_exit();w32_gdi_process_exit();
    CHECK(!dd8_pe_allocations() && !dd8_pe_bytes() && !w32_ddraw_surface_bytes());
  }
  return 0;
}
