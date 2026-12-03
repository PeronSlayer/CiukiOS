/* Private DIB-driver seam for a resident exclusive primary. The RAM DIB is
 * a Lock/software-raster staging image, read back only on CPU access.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "internal.h"
#include <ciuki/abi.h>
static struct resident_binding {
  const void *bits;
  gdi_resident_call call;
  void *opaque;
  int stale, cpu;
} resident_bindings[64];
void gdi_resident_reset(void) {
  w32_fill(resident_bindings,0,sizeof(resident_bindings));
}
static struct resident_binding *binding(const struct w32_dib *s) {
  if (s) for (unsigned i=0;i<64;i++)
    if (resident_bindings[i].bits==s->bits && resident_bindings[i].call) return &resident_bindings[i];
  return 0;
}
BOOL W32API w32_gdi_resident_surface(const void *surface, gdi_resident_call call, void *opaque) {
  GDI_GUARD;
  const struct w32_dib *s=surface;
  if (!s || !w32_dib_validate(s)) return 0;
  struct resident_binding *b=binding(s);
  if (!call) { if (b) *b=(struct resident_binding){0}; return 1; }
  if (!b) for (unsigned i=0;i<64;i++) if (!resident_bindings[i].call) { b=&resident_bindings[i]; break; }
  if (!b) return 0;
  *b=(struct resident_binding){s->bits,call,opaque,1,0};
  return 1;
}
int gdi_resident_read(const struct w32_dib *s) {
  struct resident_binding *b=binding(s);
  if (!b) return 1;
  RECT all={0,0,(LONG)s->width,(LONG)s->height};
  if (b->stale && b->call(b->opaque,CIUKI_PRESENT2D_READ,&all,s,0,0)<=0) return 0;
  b->stale=0; b->cpu=1;
  return 1;
}
void gdi_resident_written(const struct w32_dib *s, const RECT *r) {
  struct resident_binding *b=binding(s);
  if (b && b->cpu && r->left<r->right && r->top<r->bottom)
    (void)b->call(b->opaque,CIUKI_PRESENT2D_WRITE,r,s,0,0);
}
int gdi_resident_fill(struct w32_dib *s, const RECT *r, DWORD value) {
  struct resident_binding *b=binding(s);
  if (!b) return 0;
  int result=b->call(b->opaque,CIUKI_PRESENT2D_FILL,r,0,0,value);
  if (result>0) { b->stale=1; b->cpu=0; }
  return result;
}
int gdi_resident_copy(struct w32_dib *d, const RECT *r, const struct w32_dib *s, POINT p) {
  struct resident_binding *b=binding(d);
  if (!b || !s || s->bpp!=d->bpp || !s->top_down || !d->top_down ||
      s->masks[0]!=d->masks[0] || s->masks[1]!=d->masks[1] || s->masks[2]!=d->masks[2]) return 0;
  if (r->left==r->right || r->top==r->bottom) return 1;
  /* The owner resolves source storage identity; a foreign resident source
   * is materialised before the system-memory WRITE fallback. */
  struct resident_binding *source=binding(s);
  int video=source && source->call==b->call;
  if (!video && !gdi_resident_read(s)) return -1;
  int result=b->call(b->opaque,video ? CIUKI_PRESENT2D_COPY : CIUKI_PRESENT2D_WRITE,r,s,&p,0);
  if (result>0) { b->stale=1; b->cpu=0; }
  return result;
}
