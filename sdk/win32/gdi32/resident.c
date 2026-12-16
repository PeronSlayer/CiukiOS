/* Private DIB-driver seam for a resident exclusive primary. The RAM DIB is
 * a Lock/software-raster staging image, read back only on CPU access.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "internal.h"
#include "paint.h"
#ifndef W32_HOST_MODEL
#include "../services/observation.h"
#else
extern void gdi_paint_model(const struct ciuki_w32_paint_call *) __attribute__((weak));
#endif
/* GDI serializes the marker just like the resident damage batch. Only
 * the outer API owns it. A temporary unlock saves it with the lock depth. */
struct ciuki_w32_paint_call gdi_paint;
static void paint_marker(void) {
#ifdef W32_HOST_MODEL
  if (gdi_paint_model) gdi_paint_model(&gdi_paint);
#else
  w32_observe_resident(&gdi_paint,sizeof(gdi_paint),CIUKI_W32_DIAG_PAINT);
#endif
}
void gdi_paint_begin(unsigned kind) {
  static DWORD sequence;
#ifdef W32_HOST_MODEL
  if (!gdi_paint_model) return;
#else
  if (!gdi_paint_enabled()) return;
#endif
  if (!++sequence) sequence=1;
  gdi_paint=(struct ciuki_w32_paint_call){.sequence=sequence,.kind=kind};
  paint_marker();
}
/* fx-hlblack2: STALE is the part of the staging image that VRAM changed
 * and RAM did not follow (empty: the image is current). An engine fill or
 * copy is repeated in the staging image (RAM to RAM), so the next software
 * primitive needs no readback; what cannot be repeated is added to STALE and
 * only that rectangle is read. Trial upd13f, the Half-Life launcher as a
 * resident window: every software primitive after an engine draw read the
 * whole window back from video memory ("syscall-slow ... Display op=513
 * action=9 ... ms=396"). Windows 98 keeps this rule in the DIB engine: a
 * driver that accelerates a primitive on a surface the engine also draws on
 * owns the coherence of both (DDK, "DIB engine" / BeginAccess-EndAccess);
 * DirectDraw's Lock on a video-memory surface is the only whole readback. */
static struct resident_binding {
  const void *bits;
  gdi_resident_call call;
  void *opaque;
  RECT stale;
  RECT dirty;
  struct w32_dib staging;
  int cpu, fault, buffered;
  int stamp;
} resident_bindings[64];
static int stale_any(const struct resident_binding *b) {
  return b->stale.left<b->stale.right && b->stale.top<b->stale.bottom;
}
static void stale_all(struct resident_binding *b, const struct w32_dib *s) {
  b->stale=(RECT){0,0,(LONG)s->width,(LONG)s->height};
}
static void stale_add(struct resident_binding *b, const struct w32_dib *s, const RECT *r) {
  if (!s->top_down) { stale_all(b,s); return; }
  RECT c={r->left<0 ? 0 : r->left,r->top<0 ? 0 : r->top,
      r->right>(LONG)s->width ? (LONG)s->width : r->right,r->bottom>(LONG)s->height ? (LONG)s->height : r->bottom};
  if (c.left>=c.right || c.top>=c.bottom) return;
  if (!stale_any(b)) { b->stale=c; return; }
  if (c.left<b->stale.left) b->stale.left=c.left;
  if (c.top<b->stale.top) b->stale.top=c.top;
  if (c.right>b->stale.right) b->stale.right=c.right;
  if (c.bottom>b->stale.bottom) b->stale.bottom=c.bottom;
}
/* R of the staging image now equals VRAM: a stale part inside it is gone. */
static int covers_stale(const struct resident_binding *b, const RECT *r) {
  return r->left<=b->stale.left && r->top<=b->stale.top &&
      r->right>=b->stale.right && r->bottom>=b->stale.bottom;
}
static void stale_covered(struct resident_binding *b, const RECT *r) {
  if (stale_any(b) && covers_stale(b,r)) b->stale=(RECT){0,0,0,0};
}
static int stale_hits(const struct resident_binding *b, const RECT *r) {
  return stale_any(b) && r->left<b->stale.right && b->stale.left<r->right &&
      r->top<b->stale.bottom && b->stale.top<r->bottom;
}
static int mirrors(const struct w32_dib *s, const RECT *r) {
  return s->top_down && (s->bpp==8 || s->bpp==16 || s->bpp==24 || s->bpp==32) &&
      r->left>=0 && r->top>=0 && r->right<=(LONG)s->width && r->bottom<=(LONG)s->height;
}
/* The engine's solid fill, repeated in RAM: the same device value in every
 * byte the engine wrote. */
static void mirror_fill(const struct w32_dib *s, const RECT *r, DWORD value) {
  unsigned bytes=s->bpp/8, w=(unsigned)(r->right-r->left);
  for (LONG y=r->top;y<r->bottom;y++) {
    uint8_t *p=s->bits+(DWORD)y*s->pitch+(DWORD)r->left*bytes;
    if (bytes==1) w32_fill(p,(uint8_t)value,w);
    else if (bytes==2 && !((uintptr_t)p&1u)) { uint16_t *q=(uint16_t *)(void *)p; for (unsigned x=0;x<w;x++) q[x]=(uint16_t)value; }
    else if (bytes==4 && !((uintptr_t)p&3u)) { uint32_t *q=(uint32_t *)(void *)p; for (unsigned x=0;x<w;x++) q[x]=value; }
    else for (unsigned x=0;x<w;x++) for (unsigned c=0;c<bytes;c++) p[x*bytes+c]=(uint8_t)(value>>(c*8));
  }
}
/* The engine's copy, repeated in RAM; rows in the order an overlapping
 * screen-to-screen copy needs. */
static void mirror_copy(const struct w32_dib *d, const RECT *r, const struct w32_dib *s, POINT p) {
  unsigned bytes=d->bpp/8, w=(unsigned)(r->right-r->left)*bytes;
  LONG h=r->bottom-r->top;
  int up=d->bits==s->bits && r->top>p.y;
  for (LONG i=0;i<h;i++) {
    LONG y=up ? h-1-i : i;
    uint8_t *to=d->bits+(DWORD)(r->top+y)*d->pitch+(DWORD)r->left*bytes;
    const uint8_t *from=s->bits+(DWORD)(p.y+y)*s->pitch+(DWORD)p.x*bytes;
    if ((uintptr_t)to>(uintptr_t)from && (uintptr_t)to-(uintptr_t)from<w)
      for (unsigned n=w;n;n--) to[n-1]=from[n-1];
    else w32_copy(to,from,w);
  }
}
void gdi_resident_reset(void) {
  w32_fill(resident_bindings,0,sizeof(resident_bindings));
}
static int upload_pending(struct resident_binding *b);
void gdi_resident_end_call(void) {
  /* Nested raster helpers share one CPU snapshot until the outer GDI call
   * submits its damage. The next API call must check shared-primary state. */
  for (unsigned i=0;i<64;i++) {
    upload_pending(&resident_bindings[i]);
    resident_bindings[i].cpu=0;
  }
  if (gdi_paint.sequence) {
    gdi_paint.end=1;
    paint_marker();
    gdi_paint.sequence=0;
  }
}
static struct resident_binding *binding(const struct w32_dib *s) {
  if (s) for (unsigned i=0;i<64;i++)
    if (resident_bindings[i].bits==s->bits && resident_bindings[i].call) return &resident_bindings[i];
  return 0;
}
/* Only inspect metadata. In particular, never call gdi_target or
 * synchronize a stale primary to describe its colour depth or clip. */
static unsigned paint_format(const struct w32_dib *s) {
  if (!s) return CIUKI_W32_FMT_NONE;
  if (s->bpp<=8) return CIUKI_W32_FMT_INDEXED;
  if (s->bpp==16 && s->masks[2]==31) {
    if (s->masks[0]==0xf800 && s->masks[1]==0x7e0) return CIUKI_W32_FMT_RGB565;
    if (s->masks[0]==0x7c00 && s->masks[1]==0x3e0) return CIUKI_W32_FMT_RGB555;
  }
  if (s->masks[0]==0xff0000 && s->masks[1]==0xff00 && s->masks[2]==0xff)
    return s->bpp==24 ? CIUKI_W32_FMT_BGR24 : CIUKI_W32_FMT_BGRX32;
  return CIUKI_W32_FMT_BITFIELDS;
}
static DWORD bitmap_kind(const struct bitmap *b) {
  return b->external_dc ? CIUKI_W32_SURF_MEMORY :
         b->dib_section ? CIUKI_W32_SURF_SECTION : CIUKI_W32_SURF_DDB;
}
static DWORD surface_kind(const struct w32_dib *s) {
  const struct resident_binding *b=binding(s);
  return !b ? CIUKI_W32_SURF_WINDOW :
         b->opaque ? CIUKI_W32_SURF_OFFSCREEN : CIUKI_W32_SURF_PRIMARY;
}
static DWORD dc_kind(struct dc *d,const struct w32_dib *s) {
  if (!d) return s ? CIUKI_W32_SURF_DIB : CIUKI_W32_SURF_NONE;
  if (d->display) return CIUKI_W32_SURF_DISPLAY;
  if (!d->memory) return surface_kind(s);
  const struct object *o=gdi_object(d->s.bitmap,GDI_BITMAP);
  return o ? bitmap_kind(&o->u.bitmap) : CIUKI_W32_SURF_MEMORY;
}
void gdi_paint_source(struct dc *d) {
  if (!gdi_paint.sequence || !d) return;
  const struct w32_dib *s=gdi_target_raw(d);
  gdi_paint.source=dc_kind(d,s);
  gdi_paint.source_bpp=s ? s->bpp : 0;
  gdi_paint.source_format=paint_format(s);
}
static void count_clip(void *opaque,const RECT *r) {
  (void)r;
  (*(DWORD *)opaque)++;
}
void gdi_paint_raster(struct dc *d,RECT r,struct dc *source,const struct w32_dib *input,
                      int sw,int sh,DWORD rop,HBRUSH brush) {
  if (!gdi_paint.sequence || !d || gdi_paint.target) return;
  const struct w32_dib *dst=gdi_target_raw(d), *src=source ? gdi_target_raw(source) : input;
  const struct object *o=brush ? gdi_object(brush,GDI_BRUSH) : 0;
  if (!gdi_paint.source) {
    gdi_paint.source_format=paint_format(src);
    gdi_paint.source=dc_kind(source,src);gdi_paint.source_bpp=src ? src->bpp : 0;
  }
  gdi_paint.target_format=paint_format(dst);
  gdi_paint.target=dc_kind(d,dst);gdi_paint.target_bpp=dst ? dst->bpp : 0;
  gdi_paint.source_width=sw;gdi_paint.source_height=sh;
  gdi_paint.width=(LONG)((DWORD)r.right-(DWORD)r.left);
  gdi_paint.height=(LONG)((DWORD)r.bottom-(DWORD)r.top);
  gdi_paint.rop=rop;gdi_paint.stretch=d->s.stretch;
  gdi_paint.brush=o ? o->u.brush.log.lbStyle+1 : 0;
  if (r.left>r.right) {LONG t=r.left;r.left=r.right;r.right=t;}
  if (r.top>r.bottom) {LONG t=r.top;r.top=r.bottom;r.bottom=t;}
  gdi_clip_rects(d,r,count_clip,&gdi_paint.clips);
}
void gdi_paint_bitmap(const struct bitmap *b,const struct w32_dib *dib,int get) {
  if (!gdi_paint.sequence || !b) return;
  DWORD kind=bitmap_kind(b);
  gdi_paint.source=get ? kind : dib ? CIUKI_W32_SURF_DIB : 0;
  gdi_paint.target=get ? (dib ? CIUKI_W32_SURF_DIB : 0) : kind;
  const struct w32_dib *src=get ? &b->dib : dib, *dst=get ? dib : &b->dib;
  gdi_paint.source_format=paint_format(src);gdi_paint.target_format=paint_format(dst);
  gdi_paint.source_bpp=src ? src->bpp : 0;gdi_paint.target_bpp=dst ? dst->bpp : 0;
  gdi_paint.source_width=src ? src->width : 0;gdi_paint.source_height=src ? src->height : 0;
  gdi_paint.width=dst ? dst->width : 0;gdi_paint.height=dst ? dst->height : 0;
  if (dib) {gdi_paint.rop=SRCCOPY;gdi_paint.clips=1;}
}
void gdi_paint_surface(const struct w32_dib *a,const struct w32_dib *b,RECT r) {
  if (!gdi_paint.sequence || gdi_paint.target) return;
  gdi_paint.source_format=paint_format(a);gdi_paint.target_format=paint_format(b);
  gdi_paint.source=surface_kind(a);gdi_paint.source_bpp=a->bpp;
  gdi_paint.target=surface_kind(b);gdi_paint.target_bpp=b->bpp;
  gdi_paint.source_width=gdi_paint.width=r.right-r.left;
  gdi_paint.source_height=gdi_paint.height=r.bottom-r.top;
  gdi_paint.rop=SRCCOPY;gdi_paint.clips=1;
}
/* Raster helpers (text, bitmap conversion and clipped primitives) report
 * many pieces inside one public GDI call. Upload their union once at that
 * call's unlock, before USER can publish or another thread can use it. */
static int upload_pending(struct resident_binding *b) {
  RECT r=b->dirty;
  if (r.left>=r.right || r.top>=r.bottom) return !b->fault;
  b->dirty=(RECT){0};
  int result=b->call(b->opaque,CIUKI_PRESENT2D_WRITE,&r,&b->staging,0,0);
  if (result>0) return 1;
  if (result!=-11 && result!=-16) b->fault=1;
  stale_all(b,&b->staging); b->cpu=0;
  return 0;
}
int gdi_resident_flush(const struct w32_dib *s) {
  struct resident_binding *b=binding(s);
  return !b || upload_pending(b);
}
void gdi_resident_damage(const struct w32_dib *s, const RECT *r) {
  struct resident_binding *b=binding(s);
  if (!b || b->fault || b->cpu<=0 || r->left>=r->right || r->top>=r->bottom) return;
  if (b->dirty.left>=b->dirty.right || b->dirty.top>=b->dirty.bottom) {
    b->dirty=*r; b->staging=*s;
  } else {
    if (r->left<b->dirty.left) b->dirty.left=r->left;
    if (r->top<b->dirty.top) b->dirty.top=r->top;
    if (r->right>b->dirty.right) b->dirty.right=r->right;
    if (r->bottom>b->dirty.bottom) b->dirty.bottom=r->bottom;
  }
}
BOOL W32API w32_gdi_resident_surface(const void *surface, gdi_resident_call call, void *opaque) {
  GDI_GUARD;
  const struct w32_dib *s=surface;
  if (!s || !w32_dib_validate(s)) return 0;
  struct resident_binding *b=binding(s);
  if (b) (void)upload_pending(b);
  if (!call) { if (b) *b=(struct resident_binding){0}; return 1; }
  if (!b) for (unsigned i=0;i<64;i++) if (!resident_bindings[i].call) { b=&resident_bindings[i]; break; }
  if (!b) return 0;
  /* Private attach notification, under GDI's lock. USER seeds a newly
   * moved window here, after the last CPU draw and before its first engine
   * draw, and answers 2: VRAM is a copy of this staging image, nothing is
   * stale. DirectDraw already owns current VRAM and only binds it (1): the
   * staging image is unknown until its first readback. */
  int attached=call(opaque,0,0,s,0,0);
  if (attached<=0) return 0;
  /* 3/4: the owner buffers writes in this CPU DIB (stale/current).
   * Native bitmap copies stay in staging; overlapping sources go through
   * the DIB snapshot path before any clipped piece can be changed. */
  *b=(struct resident_binding){.bits=s->bits,.call=call,.opaque=opaque,.stamp=call(opaque,~0u,0,s,0,0),
      .buffered=attached==3 || attached==4};
  if (attached!=2 && attached!=4) stale_all(b,s);
  return 1;
}
/* Another consumer's RAM FRAME can update the shared primary while its
 * CPU staging image is idle. The private query carries no pixel data. */
static void stamp_check(struct resident_binding *b, const struct w32_dib *s) {
  int stamp=b->call(b->opaque,~0u,0,s,0,0);
  if (stamp!=b->stamp) { b->stamp=stamp; stale_all(b,s); }
}
int gdi_resident_read(const struct w32_dib *s) {
  struct resident_binding *b=binding(s);
  if (!b) return 1;
  if (b->fault) return 0;
  if (b->cpu) return b->cpu>0;
  stamp_check(b,s);
  /* Only what VRAM holds and RAM does not. */
  if (stale_any(b) && b->call(b->opaque,CIUKI_PRESENT2D_READ,&b->stale,s,0,0)<=0) {
    b->cpu=-1; /* an aborted CPU primitive must not upload its old staging */
    return 0;
  }
  b->stale=(RECT){0,0,0,0}; b->cpu=1;
  return 1;
}
/* A caller proved a complete, destination-independent store after all
 * fallible preparation. No CPU readback is needed for overwritten pixels.
 * Sources overlapping this backing never use this entry point. */
int gdi_resident_overwrite(const struct w32_dib *s) {
  struct resident_binding *b=binding(s);
  if (!b) return 1;
  if (b->fault || !upload_pending(b)) return 0;
  stamp_check(b,s);
  b->stale=(RECT){0};b->cpu=1;
  return 1;
}
int gdi_resident_written(const struct w32_dib *s, const RECT *r) {
  struct resident_binding *b=binding(s);
  if (b && (!upload_pending(b) || b->fault)) return 0;
  if (b && b->cpu>0 && r->left<r->right && r->top<r->bottom) {
    int result=b->call(b->opaque,CIUKI_PRESENT2D_WRITE,r,s,0,0);
    if (result<=0) {
      if (result!=-11 && result!=-16) b->fault=1;
      /* The failed CPU draw is not a new resident image. A later access
       * reads the current front instead of replaying this staging damage. */
      stale_all(b,s);b->cpu=0;
      return 0;
    }
  }
  return 1;
}
int gdi_resident_fill(struct w32_dib *s, const RECT *r, DWORD value) {
  struct resident_binding *b=binding(s);
  if (!b) return 0;
  if (b->fault || !upload_pending(b)) return -1;
  int result=b->call(b->opaque,CIUKI_PRESENT2D_FILL,r,0,0,value);
  if (result>0) {
    if (mirrors(s,r)) { mirror_fill(s,r,value); stale_covered(b,r); }
    else stale_add(b,s,r);
    b->cpu=0;
  }
  else if (result<0) {
    if (result!=-11 && result!=-16) b->fault=1;
    stale_all(b,s);b->cpu=0;
  }
  return result;
}
int gdi_resident_copy_written(struct w32_dib *d, const RECT *r, const struct w32_dib *s, POINT p, int *stored) {
  if (stored) *stored=0;
  struct resident_binding *b=binding(d);
  if (!b || !s || s->bpp!=d->bpp || !s->top_down || !d->top_down ||
      s->masks[0]!=d->masks[0] || s->masks[1]!=d->masks[1] || s->masks[2]!=d->masks[2]) return 0;
  /* The DIB engine snapshots overlapping sources across all clip pieces. */
  if (b->buffered && (uintptr_t)s->bits<(uintptr_t)d->bits+d->size &&
      (uintptr_t)d->bits<(uintptr_t)s->bits+s->size) return 0;
  if (r->left==r->right || r->top==r->bottom) return 1;
  /* The owner resolves source storage identity; a foreign resident source
   * is materialised before the system-memory WRITE fallback. */
  struct resident_binding *source=binding(s);
  if (!upload_pending(b) || (source && !upload_pending(source))) return -1;
  if (b->fault || (source && source->fault)) return -1;
  if (b->buffered) {
    RECT from={p.x,p.y,p.x+(r->right-r->left),p.y+(r->bottom-r->top)};
    if (!mirrors(d,r) || !mirrors(s,&from) || !gdi_resident_read(s)) return -1;
    stamp_check(b,d);
    /* A full native bitmap overwrite needs no old pixels. A partial copy
     * must reconcile stale front pixels first, so later readback cannot
     * overwrite its successful patch. Neither operation writes scanout. */
    if (stale_any(b) && !covers_stale(b,r)) {
      b->cpu=0; /* a front stamp can advance between clipped pieces */
      if (!gdi_resident_read(d)) return -1;
    }
    mirror_copy(d,r,s,p);stale_covered(b,r);b->cpu=1;
    if (stored) *stored=1;
    return gdi_resident_written(d,r) ? 1 : -1;
  }
  int video=source && source->call==b->call;
  if (!video && !gdi_resident_read(s)) return -1;
  int result=b->call(b->opaque,video ? CIUKI_PRESENT2D_COPY : CIUKI_PRESENT2D_WRITE,r,s,&p,0);
  if (result>0) {
    if (stored) *stored=1;
    /* The source's staging image is the copied picture unless VRAM moved
     * ahead of it inside the source rectangle. */
    RECT from={p.x,p.y,p.x+(r->right-r->left),p.y+(r->bottom-r->top)};
    if (video && source!=b) stamp_check(source,s);
    if (mirrors(d,r) && mirrors(s,&from) && !(video && stale_hits(source,&from))) {
      mirror_copy(d,r,s,p); stale_covered(b,r);
    } else stale_add(b,d,r);
    b->cpu=0;
  }
  else if (result<0) {
    if (result!=-11 && result!=-16) b->fault=1;
    stale_all(b,d);b->cpu=0;
  }
  return result;
}

int gdi_resident_copy(struct w32_dib *d,const RECT *r,const struct w32_dib *s,POINT p) {
  return gdi_resident_copy_written(d,r,s,p,0);
}
