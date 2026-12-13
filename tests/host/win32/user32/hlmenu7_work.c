/* Count actual clipped production row work, not requested blit extents.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define _POSIX_C_SOURCE 200809L
#include "../../../../sdk/win32/gdi32/internal.h"
#include "hlmenu7_work.h"
#include <string.h>
#include <time.h>
struct hm7_work hm7_work[HM7_PATHS];
unsigned hm7_path;
uint64_t hm7_scalar;
const void *hm7_shared;
void (*hm7_charge)(uint64_t);
void hm7_reset(void) { memset(hm7_work,0,sizeof(hm7_work));hm7_scalar=0; }
unsigned hm7_slow_total(void) {
  unsigned total=0;
  for(unsigned i=0;i<GDI_SLOW_COUNT;i++)total+=gdi_slow_calls(i);
  return total;
}
unsigned hm7_dc_bpp(uint32_t h) {
  struct w32_dib *d=gdi_target_raw(gdi_dc(h));return d ? d->bpp : 0;
}
static uint64_t clock_ns(void) {
  struct timespec t;clock_gettime(CLOCK_THREAD_CPUTIME_ID,&t);
  return (uint64_t)t.tv_sec*1000000000ull+t.tv_nsec;
}
void __real_gdi_dib_copy_rect(void *,const RECT *);
void __wrap_gdi_dib_copy_rect(void *opaque,const RECT *rect) {
  const struct gdi_dib_copy *c=opaque;
  RECT r=*rect;
  if(r.left<c->dx)r.left=c->dx;
  if(r.top<c->dy)r.top=c->dy;
  if(r.right>c->dx+c->dw)r.right=c->dx+c->dw;
  if(r.bottom>c->dy+c->dh)r.bottom=c->dy+c->dh;
  if(r.left<0)r.left=0;
  if(r.top<0)r.top=0;
  if(r.right>(LONG)c->d->width)r.right=(LONG)c->d->width;
  if(r.bottom>(LONG)c->d->height)r.bottom=(LONG)c->d->height;
  uint64_t pixels=r.left<r.right && r.top<r.bottom ? (uint64_t)(r.right-r.left)*(r.bottom-r.top) : 0;
  BOOL same=c->s->bpp==c->d->bpp && !memcmp(c->s->masks,c->d->masks,sizeof(c->s->masks));
  struct hm7_work *w=&hm7_work[hm7_path];
  w->calls++;if(same)w->copied+=pixels;else w->converted+=pixels;
  if(c->s->bpp==16 && c->s->masks[0]==0xf800 && c->d->bpp==32)w->from565_to32+=pixels;
  uint64_t began=clock_ns(),scalar=hm7_scalar;
  __real_gdi_dib_copy_rect(opaque,rect);
  w->ns+=clock_ns()-began;w->scalar+=hm7_scalar-scalar;
  /* Explicit synthetic budget: 100 ns/scalar pixel, 5 ns/row-copy pixel.
   * 307200 scalar pixels cost 30.72 ms, within the trial's 13-62 ms erase
   * range. This is a work model, never measured T23 CPU time. */
  if(hm7_charge)hm7_charge(pixels*(same && hm7_scalar==scalar ? 5u : 100u));
}
BOOL W32API __real_w32_gdi_copy_surface(const struct w32_dib *,const struct w32_dib *,const RECT *);
BOOL W32API __wrap_w32_gdi_copy_surface(const struct w32_dib *a,const struct w32_dib *b,const RECT *r) {
  unsigned saved=hm7_path;hm7_path=b->bits==hm7_shared ? HM7_SNAPSHOT : HM7_COMPOSE;
  BOOL ok=__real_w32_gdi_copy_surface(a,b,r);hm7_path=saved;return ok;
}
int __real_gdi_resident_copy_written(struct w32_dib *,const RECT *,const struct w32_dib *,POINT,int *);
int __wrap_gdi_resident_copy_written(struct w32_dib *d,const RECT *r,const struct w32_dib *s,POINT p,int *stored) {
  uint64_t began=clock_ns();
  int result=__real_gdi_resident_copy_written(d,r,s,p,stored);
  if(result>0 && r->left<r->right && r->top<r->bottom) {
    uint64_t pixels=(uint64_t)(r->right-r->left)*(r->bottom-r->top);
    hm7_work[hm7_path].calls++;hm7_work[hm7_path].copied+=pixels;
    hm7_work[hm7_path].ns+=clock_ns()-began;
    if(hm7_charge)hm7_charge(pixels*5u);
  }
  return result;
}
BOOL W32API __real_w32_gdi_move_surface(const struct w32_dib *,const struct w32_dib *);
BOOL W32API __wrap_w32_gdi_move_surface(const struct w32_dib *a,const struct w32_dib *b) {
  unsigned saved=hm7_path;hm7_path=HM7_MOVE;
  BOOL ok=__real_w32_gdi_move_surface(a,b);hm7_path=saved;return ok;
}
