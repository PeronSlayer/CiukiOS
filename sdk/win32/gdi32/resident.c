/* Private DIB-driver seam for a resident exclusive primary. The RAM DIB is
 * a Lock/software-raster staging image, read back only on CPU access.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "internal.h"
#include <ciuki/abi.h>
static struct resident_binding {
  const void *bits;
  gdi_resident_call call;
  void *opaque;
  int stale, cpu, fault;
  int stamp;
} resident_bindings[64];
void gdi_resident_reset(void) {
  w32_fill(resident_bindings,0,sizeof(resident_bindings));
}
void gdi_resident_end_call(void) {
  /* Nested raster helpers share one CPU snapshot until the outer GDI call
   * submits its damage. The next API call must check shared-primary state. */
  for (unsigned i=0;i<64;i++) resident_bindings[i].cpu=0;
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
  /* Private attach notification, under GDI's lock. USER seeds a newly
   * moved window here, after the last CPU draw and before its first engine
   * draw. DirectDraw already owns current VRAM and only binds it. */
  if (call(opaque,0,0,s,0,0)<=0) return 0;
  *b=(struct resident_binding){s->bits,call,opaque,1,0,0,call(opaque,~0u,0,s,0,0)};
  return 1;
}
int gdi_resident_read(const struct w32_dib *s) {
  struct resident_binding *b=binding(s);
  if (!b) return 1;
  if (b->fault) return 0;
  if (b->cpu) return b->cpu>0;
  /* Another consumer's RAM FRAME can update the shared primary while its
   * CPU staging image is idle. The private query carries no pixel data. */
  int stamp=b->call(b->opaque,~0u,0,s,0,0);
  if (stamp!=b->stamp) { b->stamp=stamp; b->stale=1; }
  RECT all={0,0,(LONG)s->width,(LONG)s->height};
  if (b->stale && b->call(b->opaque,CIUKI_PRESENT2D_READ,&all,s,0,0)<=0) {
    b->cpu=-1; /* an aborted CPU primitive must not upload its old staging */
    return 0;
  }
  b->stale=0; b->cpu=1;
  return 1;
}
int gdi_resident_written(const struct w32_dib *s, const RECT *r) {
  struct resident_binding *b=binding(s);
  if (b && b->fault) return 0;
  if (b && b->cpu>0 && r->left<r->right && r->top<r->bottom) {
    int result=b->call(b->opaque,CIUKI_PRESENT2D_WRITE,r,s,0,0);
    if (result<=0) {
      if (result!=-11 && result!=-16) b->fault=1;
      /* The failed CPU draw is not a new resident image. A later access
       * reads the current front instead of replaying this staging damage. */
      b->stale=1;b->cpu=0;
      return 0;
    }
  }
  return 1;
}
int gdi_resident_fill(struct w32_dib *s, const RECT *r, DWORD value) {
  struct resident_binding *b=binding(s);
  if (!b) return 0;
  if (b->fault) return -1;
  int result=b->call(b->opaque,CIUKI_PRESENT2D_FILL,r,0,0,value);
  if (result>0) { b->stale=1; b->cpu=0; }
  else if (result<0) {
    if (result!=-11 && result!=-16) b->fault=1;
    b->stale=1;b->cpu=0;
  }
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
  if (b->fault || (source && source->fault)) return -1;
  int video=source && source->call==b->call;
  if (!video && !gdi_resident_read(s)) return -1;
  int result=b->call(b->opaque,video ? CIUKI_PRESENT2D_COPY : CIUKI_PRESENT2D_WRITE,r,s,&p,0);
  if (result>0) { b->stale=1; b->cpu=0; }
  else if (result<0) {
    if (result!=-11 && result!=-16) b->fault=1;
    b->stale=1;b->cpu=0;
  }
  return result;
}
