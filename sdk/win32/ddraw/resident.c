/* Lease-resident DirectDraw HAL storage. SPDX-License-Identifier: LGPL-2.1-or-later */
#include "internal.h"
#include <ciuki/present_abi.h>
#pragma weak dd_native_surface
#pragma weak dd_native_presented
extern void *API GetModuleHandleA(const char *);
extern void *API GetProcAddress(void *,const char *);
static DDRESULT resident_submit(struct dd_surface *s, struct ciuki_present2d *q) {
  return dd_native_surface ? dd_native_surface(&s->device->lease,q) : DDERR_UNSUPPORTED;
}
BOOL dd_resident_ensure(struct dd_surface *s) {
  struct dd_device *d=s->device;
  if (s->resident_id && (s->resident_token!=d->lease.token || s->resident_generation!=d->lease.generation))
    s->resident_id=s->resident_stale=0;
  if (s->resident_id) return 1;
  if (dd_backend!=&dd_native_backend || !(d->coop&DDSCL_EXCLUSIVE) || d->windowed_shim || !d->lease.active ||
      d->provider_ops || d->provider_busy || (s->caps&(DDSCAPS_SYSTEMMEMORY|DDSCAPS_TEXTURE|DDSCAPS_ZBUFFER)) ||
      s->dib.bpp!=d->lease.bpp || (s->dib.bpp==16 && (s->dib.masks[0]==0x7c00)!=dd_lease_555(&d->lease))) return 0;
  struct ciuki_present2d q={.size=sizeof(q),.operation=CIUKI_PRESENT2D_CREATE,
      .source=(s->caps&DDSCAPS_PRIMARYSURFACE) ? CIUKI_PRESENT2D_PRIMARY : CIUKI_PRESENT2D_OFFSCREEN,
      .width=s->dib.width,.height=s->dib.height};
  if (resident_submit(s,&q) || !q.id) return 0;
  s->resident_id=q.id; s->resident_token=d->lease.token; s->resident_generation=d->lease.generation;
  /* The primary may already contain USER/GDI pixels. Attaching another
   * consumer must not replace the shared image with its new RAM staging. */
  if (s->caps&DDSCAPS_PRIMARYSURFACE) {
    s->resident_stale=1;
    /* fx-hlblack2: a primary that becomes resident late (the accelerator
     * finished after the program's first RAM frames: trial upd13f,
     * "first-frame ... path=direct"). The kernel starts a new primary as a
     * copy of the screen (display_present.c), but what the program drew in
     * RAM since its last frame is only in this staging image, and after a
     * RAM page flip the screen copy can be a frame old (display_present.c
     * flip_stop). A program that then blits only parts of its primary kept
     * cleared or old rows around them, and the readback of its next Lock
     * replaced its own picture. A primary the program drew in RAM during
     * this lease generation is therefore uploaded whole, as its next whole
     * RAM frame would have been (surface.c dd_present, DD_WHOLE_REFRESH_NS).
     * A primary it never drew in RAM stays as the screen (USER/GDI) left it. */
    if (s->resident_ram && d->primary==s && s->resident_ram_token==d->lease.token &&
        s->resident_ram_generation==d->lease.generation && dd_resident_write(s,0)<0) { dd_resident_forget(s); return 0; }
    s->resident_ram=0;
    return 1;
  }
  if (dd_resident_write(s,0)<0) { dd_resident_forget(s); return 0; }
  return 1;
}
static DDRESULT resident_transfer(struct dd_surface *s, const RECT *area, unsigned operation) {
  RECT all={0,0,(LONG)s->dib.width,(LONG)s->dib.height};
  const RECT *r=area ? area : &all;
  struct ciuki_present2d q={.size=sizeof(q),.operation=operation,.id=s->resident_id,
      .x=r->left,.y=r->top,.width=(DWORD)(r->right-r->left),.height=(DWORD)(r->bottom-r->top),
      .address=(DWORD)(uintptr_t)(s->dib.bits+(DWORD)r->top*s->dib.pitch+(DWORD)r->left*(s->dib.bpp/8)),.pitch=s->dib.pitch};
  return resident_submit(s,&q);
}
DDRESULT dd_resident_read(struct dd_surface *s) {
  if (!s || !s->resident_id || (!s->resident_stale && !(s->caps&DDSCAPS_PRIMARYSURFACE))) return 0;
  DDRESULT r=resident_transfer(s,0,CIUKI_PRESENT2D_READ);
  if (!r) s->resident_stale=0;
  return r;
}
DDRESULT dd_resident_write(struct dd_surface *s, const RECT *area) {
  if (!s->resident_id) return 0;
  return resident_transfer(s,area,CIUKI_PRESENT2D_WRITE);
}
DDRESULT dd_resident_show(struct dd_surface *s, DWORD flags) {
  if (!s->resident_id) return 1; /* legacy/system-memory FRAME */
  struct ciuki_present2d q={.size=sizeof(q),.operation=CIUKI_PRESENT2D_SHOW,.id=s->resident_id,
      .width=s->dib.width,.height=s->dib.height,.flags=flags};
  DDRESULT r=resident_submit(s,&q);
  if (!r && dd_native_presented) dd_native_presented(&s->device->lease);
  return r;
}
DDRESULT dd_resident_blt(struct dd_surface *d, const RECT *dr, struct dd_surface *s, const RECT *sr, BOOL fill, DWORD colour) {
  if (!dd_rect_valid(*dr,&d->dib) || !dd_resident_ensure(d)) return 1;
  if (!fill && (!s || !dd_rect_valid(*sr,&s->dib) || dr->right-dr->left!=sr->right-sr->left ||
      dr->bottom-dr->top!=sr->bottom-sr->top || s->dib.bpp!=d->dib.bpp ||
      s->dib.masks[0]!=d->dib.masks[0] || s->dib.masks[1]!=d->dib.masks[1] || s->dib.masks[2]!=d->dib.masks[2])) return 1;
  struct ciuki_present2d q={.size=sizeof(q),.operation=CIUKI_PRESENT2D_FILL,.id=d->resident_id,
      .x=dr->left,.y=dr->top,.width=(DWORD)(dr->right-dr->left),.height=(DWORD)(dr->bottom-dr->top),.colour=colour};
  if (!fill && dd_resident_ensure(s)) {
    q.operation=CIUKI_PRESENT2D_COPY; q.source=s->resident_id; q.source_x=sr->left; q.source_y=sr->top;
  } else if (!fill) {
    DDRESULT r=dd_resident_read(s);
    if (r<0) return r;
    q.operation=CIUKI_PRESENT2D_WRITE;
    q.address=(DWORD)(uintptr_t)(s->dib.bits+(DWORD)sr->top*s->dib.pitch+(DWORD)sr->left*(s->dib.bpp/8)); q.pitch=s->dib.pitch;
  }
  DDRESULT r=resident_submit(d,&q);
  if (!r) d->resident_stale=1;
  return r;
}
typedef BOOL (API *resident_bind_fn)(const void *,
    int (API *)(void *,unsigned,const RECT *,const void *,const POINT *,DWORD),void *);
static DWORD resident_query_serial;
static int API resident_gdi(void *opaque,unsigned op,const RECT *r,const void *input,const POINT *p,DWORD colour) {
  if (!op) return 1; /* private GDI attach: this surface already owns VRAM */
  struct dd_surface *s=opaque;
  /* USER/GDI can change a shared primary while this DC remains held. A
   * primary CPU primitive refreshes at its first access; offscreen images retain
   * their ordinary local dirty tracking. This query moves no pixel data. */
  if (op==~0u) return (s->caps&DDSCAPS_PRIMARYSURFACE) ? (int)++resident_query_serial : 0;
  const struct w32_dib *src=input;
  DDRESULT result;
  if (op==CIUKI_PRESENT2D_READ) result=dd_resident_read(s);
  else if (op==CIUKI_PRESENT2D_WRITE && !p) result=dd_resident_write(s,r);
  else if (op==CIUKI_PRESENT2D_FILL) result=dd_resident_blt(s,r,0,0,1,colour);
  else {
    struct ciuki_present2d q={.size=sizeof(q),.operation=op,.id=s->resident_id,
        .x=r->left,.y=r->top,.width=(DWORD)(r->right-r->left),.height=(DWORD)(r->bottom-r->top)};
    if (op==CIUKI_PRESENT2D_COPY) {
      for (struct dd_device *device=dd_devices;device && !q.source;device=device->next)
        for (struct dd_surface *source=device->surfaces;source;source=source->next)
          if (source->dib.bits==src->bits) { q.source=source->resident_id; break; }
      if (!q.source) return -1;
      q.source_x=p->x; q.source_y=p->y;
    }
    else { q.address=(DWORD)(uintptr_t)(src->bits+(DWORD)p->y*src->pitch+(DWORD)p->x*(src->bpp/8)); q.pitch=src->pitch; }
    result=resident_submit(s,&q);
    if (!result) s->resident_stale=1;
  }
  return result ? -1 : 1;
}
void dd_resident_dc(struct dd_surface *s, BOOL bind) {
  if (!s->resident_id) return;
  void *m=GetModuleHandleA("gdi32.dll");
  resident_bind_fn fn=m ? GetProcAddress(m,"w32_gdi_resident_surface") : 0;
  s->resident_dc=fn && fn(&s->dib,bind ? resident_gdi : 0,bind ? s : 0) && bind;
}
void dd_resident_forget(struct dd_surface *s) {
  if (!s->resident_id) return;
  dd_resident_dc(s,0);
  struct ciuki_present2d q={.size=sizeof(q),.operation=CIUKI_PRESENT2D_DESTROY,.id=s->resident_id};
  (void)resident_submit(s,&q);
  s->resident_id=s->resident_stale=0;
}
