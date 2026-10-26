/* GDI's optional process-local OpenGL provider. Copied native wire only.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "internal.h"
#include "../opengl32/encode.h"
#include "../opengl32/admission.h"
struct provider_context {
  unsigned id, color, depth, linear, width, height, rgb565;
  struct ciuki_r3d_caps caps;
  unsigned sequence_lo, sequence_hi, ordinal_lo, ordinal_hi;
};
static struct provider_context contexts[4];
static int exchange(struct ciuki_w32_render3d_args *a, void *payload) {
  a->header=(struct ciuki_w32_header){1,sizeof(*a),W32_RENDER3D,0};
  a->result=a->error=0;
#ifdef W32_HOST_MODEL
  extern int w32_render3d_host_exchange(struct ciuki_w32_render3d_args *,void *) __attribute__((weak));
  if (!w32_render3d_host_exchange) return -ENOSYS;
  return w32_render3d_host_exchange(a,payload);
#else
  extern DWORD w32r_gate(DWORD,DWORD,DWORD,DWORD);
  a->address=(DWORD)(uintptr_t)payload;
  int e=(int)w32r_gate(CIUKI_SYS_W32,(DWORD)(uintptr_t)a,sizeof(*a),0);
  return e<0 ? e : a->error ? -(int)a->error : a->result ? 0 : -EIO;
#endif
}
static struct provider_context *lookup(unsigned id) {
  for (unsigned i=0;i<4;i++) if (id && contexts[i].id==id) return contexts+i;
  return 0;
}
static int query_caps(const struct gl_hw_format *f,struct ciuki_r3d_caps *c) {
  if (!gl_hw_format_supported(f)) return 0;
  struct ciuki_w32_render3d_args a={.action=CIUKI_R3D_QUERY,.width=f->width,
    .height=f->height,.kind=CIUKI_R3D_D16,.format=f->rgb565 ? CIUKI_R3D_RGB565 : CIUKI_R3D_ARGB8888,.bytes=sizeof(*c)};
  return !exchange(&a,c) && c->version==CIUKI_R3D_VERSION && c->features &&
    c->max_size>=f->width && c->max_size>=f->height;
}
static int query(unsigned dc,const struct gl_hw_format *f,struct gl_hw_caps *out) {
  (void)dc;
  struct ciuki_r3d_caps c={0};
  if (!query_caps(f,&c)) return 0;
  *out=(struct gl_hw_caps){GL_HW_VERSION,c.generation,c.max_size,c.max_vertices,c.texture_units,c.texture_bytes,c.max_pixel_work};
  return 1;
}
static struct ciuki_w32_render3d_args args(struct provider_context *c,unsigned action) {
  struct ciuki_w32_render3d_args a={.action=action,.context=c->id,.generation=c->caps.generation};
  return a;
}
static int close_context(unsigned id) {
  struct provider_context *c=lookup(id);
  if (!c) return -EINVAL;
  struct ciuki_w32_render3d_args a=args(c,CIUKI_R3D_CLOSE);
  int e=exchange(&a,0); w32_fill(c,0,sizeof(*c)); return e;
}
static void close_provider(unsigned id) { (void)close_context(id); }
static int open_provider(unsigned dc,const struct gl_hw_format *f,unsigned *out) {
  (void)dc;
  struct provider_context *c=0;
  for (unsigned i=0;i<4;i++) if (!contexts[i].id) { c=contexts+i; break; }
  if (!c || !query_caps(f,&c->caps)) return -EOPNOTSUPP;
  struct ciuki_w32_render3d_args a=args(c,CIUKI_R3D_OPEN);
  int e=exchange(&a,0);
  if (e) return e;
  c->id=a.context; c->width=f->width; c->height=f->height; c->rgb565=f->rgb565;
  unsigned *handles[]={&c->color,&c->depth,&c->linear};
  const unsigned kinds[]={f->rgb565 ? R3D_COLOR565 : R3D_COLOR,R3D_D16,
    f->rgb565 ? R3D_LINEAR565 : R3D_LINEAR_COLOR};
  for (unsigned i=0;i<3;i++) {
    a=args(c,CIUKI_R3D_RESOURCE); a.kind=kinds[i]; a.width=f->width; a.height=f->height;
    e=exchange(&a,0);
    if (e) { close_provider(c->id); return e; }
    *handles[i]=a.resource;
  }
  *out=c->id; return 0;
}
static int accept(unsigned id,const struct sw_state *s,unsigned mask,const struct sw_vertex *v,unsigned count) {
  struct provider_context *c=lookup(id);
  if (!c || count>3) return 0;
  struct gl_hw_command *g=gdi_alloc(sizeof(*g));
  struct render3d_request *r=gdi_alloc(sizeof(*r));
  if (!g || !r) { gdi_free(g,sizeof(*g)); gdi_free(r,sizeof(*r)); return 0; }
  g->state=*s; g->clear_mask=mask; g->count=count; g->clear_depth=65535;
  if (v && count) w32_copy(g->vertices,v,count*sizeof(*v));
  int e=gl_hw_encode(&c->caps,g,c->color,c->depth,0,r);
  gdi_free(g,sizeof(*g)); gdi_free(r,sizeof(*r)); return e ? -1 : 1;
}
static int transfer(unsigned id,struct sw_state *s,unsigned action) {
  struct provider_context *c=lookup(id);
  if (!c || s->width!=c->width || s->height!=c->height || !s->color || !s->depth ||
      s->depth24 || s->color2 || !!s->rgb565!=!!c->rgb565 || s->stencil) return -EOPNOTSUPP;
  unsigned n=c->width*c->height;
  struct ciuki_w32_render3d_args a=args(c,action);
  a.resource=c->color; a.bytes=n*4;
  int e=exchange(&a,s->color);
  if (e) return e;
  a=args(c,action); a.resource=c->depth; a.bytes=n*2;
  return exchange(&a,s->depth);
}
static int load(unsigned id,const struct sw_state *s) {
  struct sw_state copy=*s; return transfer(id,&copy,CIUKI_R3D_UPLOAD);
}
static int read_provider(unsigned id,struct sw_state *s) { return transfer(id,s,CIUKI_R3D_READ); }
static int texture(unsigned id,const struct sw_texture *s,unsigned *out) {
  struct provider_context *c=lookup(id);
  if (!c || !s || !s->image[0].pixels) return -EINVAL;
  unsigned w=s->image[0].w,h=s->image[0].h,bytes=0,levels=0;
  if (!w || !h || w>c->caps.max_texture_size || h>c->caps.max_texture_size) return -EOPNOTSUPP;
  for (unsigned i=0;i<R3D_MIPS;i++) {
    const struct sw_image *m=s->image+i;
    if (!m->pixels || m->w!=w || m->h!=h) break;
    bytes+=w*h*4; levels++;
    if (w==1 && h==1) break;
    w=w>1?w/2:1; h=h>1?h/2:1;
  }
  if (!bytes || bytes>c->caps.texture_bytes) return -ENOMEM;
  void *data=gdi_alloc(bytes);
  if (!data) return -ENOMEM;
  unsigned at=0;
  for (unsigned i=0;i<levels;i++) {
    unsigned n=s->image[i].w*s->image[i].h*4;
    uint32_t *pixels=(void *)((uint8_t *)data+at);
    w32_copy(pixels,s->image[i].pixels,n);
    if (gl_hw_texture_rgb(s->image[i].internal))
      for (unsigned j=0;j<n/4;j++) pixels[j]|=0xff000000u;
    at+=n;
  }
  unsigned format=R3D_ARGB8888,wire_bytes=bytes;
  if (!(c->caps.texture_formats&(1u<<format))) {
    /* Select only lossless conversions, once at immutable texture upload.
     * Unsupported precision makes GL retain the whole software context. */
    unsigned possible=c->caps.texture_formats&~(1u<<R3D_A8);
    /* Preserve declared alpha semantics as well as pixels. RGBA REPLACE
     * replaces incoming alpha even when all texels happen to be opaque;
     * RGB565 would instead preserve it. A8 likewise has different combiners. */
    for (unsigned i=0;i<levels;i++) if (!gl_hw_texture_rgb(s->image[i].internal))
      possible&=~(1u<<R3D_RGB565);
    const uint32_t *pixels=data;
    for (unsigned i=0;i<bytes/4;i++) {
      uint32_t p=pixels[i];
      if (render3d_expand565(render3d_pack565(p))!=p) possible&=~(1u<<R3D_RGB565);
      uint32_t reduced=p&0xf0f0f0f0u;
      if ((reduced|(reduced>>4))!=p) possible&=~(1u<<R3D_ARGB4444);
    }
    if (possible&(1u<<R3D_RGB565)) format=R3D_RGB565;
    else if (possible&(1u<<R3D_ARGB4444)) format=R3D_ARGB4444;
    else { gdi_free(data,bytes); return -EOPNOTSUPP; }
    unsigned texel_bytes=2;
    wire_bytes=bytes/4*texel_bytes;
    for (unsigned i=0;i<bytes/4;i++) {
      uint32_t p=pixels[i];
      unsigned packed=format==R3D_RGB565 ? render3d_pack565(p) :
        ((p>>16)&0xf000)|((p>>12)&0xf00)|((p>>8)&0xf0)|((p>>4)&15);
      uint8_t *to=(uint8_t *)data+i*texel_bytes;
      to[0]=(uint8_t)packed; if (texel_bytes==2) to[1]=(uint8_t)(packed>>8);
    }
  }
  struct ciuki_w32_render3d_args a=args(c,CIUKI_R3D_TEXTURE);
  a.width=s->image[0].w; a.height=s->image[0].h; a.levels=levels;
  a.format=format; a.bytes=wire_bytes;
  int e=exchange(&a,data); gdi_free(data,bytes);
  if (!e) *out=a.resource;
  return e;
}
static void free_texture(unsigned id,unsigned handle) {
  struct provider_context *c=lookup(id);
  if (!c) return;
  struct ciuki_w32_render3d_args a=args(c,CIUKI_R3D_FREE); a.resource=handle;
  (void)exchange(&a,0);
}
static int finish_provider(unsigned id) {
  struct provider_context *c=lookup(id);
  if (!c) return -EINVAL;
  if (!c->ordinal_lo && !c->ordinal_hi) return 0;
  struct ciuki_w32_render3d_args a=args(c,CIUKI_R3D_WAIT);
  a.sequence_lo=c->sequence_lo; a.sequence_hi=c->sequence_hi;
  a.ordinal_lo=c->ordinal_lo; a.ordinal_hi=c->ordinal_hi; a.timeout_ms=100;
  return exchange(&a,0);
}
static int submit_request(struct provider_context *c,struct render3d_request *r) {
  /* Keep the probed one-outstanding-job admission; journal still owns recovery. */
  int e=finish_provider(c->id);
  if (e) return e;
  struct ciuki_w32_render3d_args a=args(c,CIUKI_R3D_SUBMIT); a.bytes=sizeof(*r);
  e=exchange(&a,r);
  if (!e) { c->sequence_lo=a.sequence_lo; c->sequence_hi=a.sequence_hi;
    c->ordinal_lo=a.ordinal_lo; c->ordinal_hi=a.ordinal_hi; }
  return e;
}
static int submit(unsigned id,const struct gl_hw_command *g) {
  struct provider_context *c=lookup(id);
  if (!c) return -EINVAL;
  struct render3d_request *r=gdi_alloc(sizeof(*r));
  if (!r) return -ENOMEM;
  int e=gl_hw_encode(&c->caps,g,c->color,c->depth,0,r);
  if (!e) e=submit_request(c,r);
  gdi_free(r,sizeof(*r)); return e;
}
static int present(unsigned id,unsigned token,unsigned generation,unsigned width,unsigned height,unsigned bpp,unsigned pitch) {
  struct provider_context *c=lookup(id);
  if (!c || generation!=c->caps.generation || width!=c->width || height!=c->height ||
      bpp!=32 || pitch!=width*4) return 0;
  struct render3d_request *r=gdi_alloc(sizeof(*r));
  if (!r) return -ENOMEM;
  r->flags=R3D_COPY; r->target=c->color; r->copy_target=c->linear;
  int e=submit_request(c,r); gdi_free(r,sizeof(*r));
  if (e) return e;
  struct ciuki_w32_render3d_args a=args(c,CIUKI_R3D_PRESENT);
  a.resource=c->linear; a.token=token; a.width=width; a.height=height; a.pitch=pitch; a.bytes=pitch*height;
  a.sequence_lo=c->sequence_lo; a.sequence_hi=c->sequence_hi;
  a.ordinal_lo=c->ordinal_lo; a.ordinal_hi=c->ordinal_hi;
  e=exchange(&a,0);
  return e ? e : 1;
}
static const struct gl_hw_driver provider={GL_HW_VERSION,sizeof(provider),query,open_provider,
  close_provider,accept,load,read_provider,texture,free_texture,submit,finish_provider,present};
#ifdef W32_HOST_MODEL
const struct gl_hw_driver *w32_gdi_render3d_native(unsigned version) {
  return version==GL_HW_VERSION ? &provider : 0;
}
__attribute__((weak))
#endif
const struct gl_hw_driver *W32API w32_gdi_render3d(unsigned version) {
  return version==GL_HW_VERSION ? &provider : 0;
}
