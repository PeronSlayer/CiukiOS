/* Shared render3d provider over the copied W32_RENDER3D wire: the GDI
 * personality (sdk/win32/gdi32/render3d.c) and the native library
 * (sdk/libgl/native/provider.c) include it. The includer defines
 * GL_PROVIDER_ALLOC/FREE/COPY/ZERO and gl_provider_exchange(), which performs
 * one copied kernel exchange and returns negative errno. No device names.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
/* fx-q3-savage: bounded back-pressure (AGENTS.md Driver method). The kernel
 * answers EAGAIN/EBUSY before it queues or creates anything (a busy worker,
 * a full ring, a resource still referenced, a transfer slice to resume) and
 * ETIMEDOUT from WAIT while the job is still running (each WAIT blocks up to
 * 100 ms). Those are retried here, GL_PROVIDER_TRIES times with a 1 ms pause
 * between non-blocking attempts; an idempotent call (WAIT, READ, UPLOAD,
 * PRESENT) also retries ETIMEDOUT. QUERY is never repeated (it runs on
 * every GL call and reports a busy qualification as its selection reason). A SUBMIT, TEXTURE, RESOURCE or
 * OPEN that timed out on the wire may still have been executed, so it is
 * never repeated. Device loss and quarantine (EIO, ENODEV) return at once. */
#define GL_PROVIDER_TRIES 64u
#ifndef GL_PROVIDER_PAUSE
#define GL_PROVIDER_PAUSE() ((void)0)
#endif
static unsigned provider_waits;
static int provider_call(struct ciuki_w32_render3d_args *a,void *payload) {
  const struct ciuki_w32_render3d_args first=*a;
  const int idempotent=a->action==CIUKI_R3D_WAIT || a->action==CIUKI_R3D_READ ||
    a->action==CIUKI_R3D_UPLOAD || a->action==CIUKI_R3D_PRESENT || a->action==CIUKI_R3D_PRESENT_WINDOW;
  int e=0;
  for (unsigned i=0;i<GL_PROVIDER_TRIES;i++) {
    if (i) { *a=first; provider_waits++; }
    e=gl_provider_exchange(a,payload);
    if (e!=-EAGAIN && e!=-EBUSY && (e!=-ETIMEDOUT || !idempotent)) return e;
    /* WAIT and PRESENT already block for up to 100 ms in the kernel. */
    if (e!=-ETIMEDOUT) GL_PROVIDER_PAUSE();
  }
  return e;
}
struct provider_context {
  unsigned id, color, depth, linear, width, height, depth_bits, stencil_bits, rgb565;
  struct ciuki_r3d_caps caps;
  unsigned sequence_lo, sequence_hi, ordinal_lo, ordinal_hi;
};
static struct provider_context contexts[4];
static struct provider_context *lookup(unsigned id) {
  for (unsigned i=0;i<4;i++) if (id && contexts[i].id==id) return contexts+i;
  return 0;
}
/* fx-d3d89 round 4 (lead decision 2): resource 0 asks for the native
 * encoder's formats (the ones OPEN and RESOURCE admit); gdi32's pixel-format
 * ranking asks with CIUKI_R3D_QUERY_SYSTEM_GL for the system OpenGL's (abi.h). */
static int query_caps_as(const struct gl_hw_format *f,struct ciuki_r3d_caps *c,uint32_t resource) {
  if (!gl_hw_format_supported(f)) return 0;
  struct ciuki_w32_render3d_args a={.action=CIUKI_R3D_QUERY,.resource=resource,.width=f->width,
    .height=f->height,.kind=f->depth_bits==24 ? CIUKI_R3D_D24S8 : CIUKI_R3D_D16,
    .levels=f->stencil_bits,.format=f->rgb565 ? CIUKI_R3D_RGB565 : CIUKI_R3D_ARGB8888,.bytes=sizeof(*c)};
  /* QUERY runs on every GL call: never paced here (qualification busy). */
  int e=gl_provider_exchange(&a,c);
  if (e) return e;
  return c->version==CIUKI_R3D_VERSION && c->features &&
    c->max_size>=f->width && c->max_size>=f->height;
}
static int query_caps(const struct gl_hw_format *f,struct ciuki_r3d_caps *c) { return query_caps_as(f,c,0); }
static int query_as(unsigned dc,const struct gl_hw_format *f,struct gl_hw_caps *out,uint32_t resource) {
  (void)dc;
  struct ciuki_r3d_caps c={0};
  *out=(struct gl_hw_caps){0};
  int result=query_caps_as(f,&c,resource);
  if (result<=0) {
    out->query_error=result==-ETIMEDOUT ? GL_HW_QUERY_TIMEOUT :
      result==-EBUSY || result==-EAGAIN ? GL_HW_QUERY_BUSY : result<0 ? GL_HW_QUERY_FAILED : GL_HW_QUERY_OK;
    return 0;
  }
  *out=(struct gl_hw_caps){GL_HW_VERSION,c.generation,c.max_size,c.max_vertices,c.texture_units,c.texture_bytes,c.max_pixel_work,0,
    c.polygon_offset};
  return 1;
}
static int query(unsigned dc,const struct gl_hw_format *f,struct gl_hw_caps *out) { return query_as(dc,f,out,0); }
static struct ciuki_w32_render3d_args args(struct provider_context *c,unsigned action) {
  struct ciuki_w32_render3d_args a={.action=action,.context=c->id,.generation=c->caps.generation};
  return a;
}
static int close_context(unsigned id) {
  struct provider_context *c=lookup(id);
  if (!c) return -EINVAL;
  struct ciuki_w32_render3d_args a=args(c,CIUKI_R3D_CLOSE);
  int e=provider_call(&a,0); GL_PROVIDER_ZERO(c,sizeof(*c)); return e;
}
static void close_provider(unsigned id) { (void)close_context(id); }
static int open_provider(unsigned dc,const struct gl_hw_format *f,unsigned *out) {
  (void)dc;
  struct provider_context *c=0;
  for (unsigned i=0;i<4;i++) if (!contexts[i].id) { c=contexts+i; break; }
  if (!c) return -EOPNOTSUPP;
  int result=query_caps(f,&c->caps);
  /* This timeout precedes OPEN, so retrying cannot create a second context.
   * Keep a wire OPEN's own ETIMEDOUT distinct: it may have executed. */
  if (result==-ETIMEDOUT) return -EAGAIN;
  if (result<=0) return result<0 ? result : -EOPNOTSUPP;
  struct ciuki_w32_render3d_args a=args(c,CIUKI_R3D_OPEN);
  int e=provider_call(&a,0);
  if (e) return e;
  c->id=a.context; c->width=f->width; c->height=f->height;
  c->depth_bits=f->depth_bits; c->stencil_bits=f->stencil_bits; c->rgb565=f->rgb565;
  unsigned *handles[]={&c->color,&c->depth,&c->linear};
  const unsigned kinds[]={f->rgb565 ? R3D_COLOR565 : R3D_COLOR,
    f->depth_bits==24 ? R3D_D24S8 : R3D_D16,f->rgb565 ? R3D_LINEAR565 : R3D_LINEAR_COLOR};
  for (unsigned i=0;i<3;i++) {
    a=args(c,CIUKI_R3D_RESOURCE); a.kind=kinds[i]; a.width=f->width; a.height=f->height;
    e=provider_call(&a,0);
    if (e) {
      /* A later probe may retry an admission refusal only once the
       * partially opened context is known to have been reclaimed. */
      int closed=close_context(c->id);
      return closed ? -EIO : e;
    }
    *handles[i]=a.resource;
  }
  *out=c->id; return 0;
}
static int accept(unsigned id,const struct sw_state *s,unsigned mask,const struct sw_vertex *v,unsigned count) {
  struct provider_context *c=lookup(id);
  if (!c || count>3) return 0;
  struct gl_hw_command *g=GL_PROVIDER_ALLOC(sizeof(*g));
  struct render3d_request *r=GL_PROVIDER_ALLOC(sizeof(*r));
  if (!g || !r) { GL_PROVIDER_FREE(g,sizeof(*g)); GL_PROVIDER_FREE(r,sizeof(*r)); return 0; }
  g->state=*s; g->clear_mask=mask; g->count=count; g->clear_depth=s->depth24 ? 16777215u : 65535u;
  if (v && count) GL_PROVIDER_COPY(g->vertices,v,count*sizeof(*v));
  int e=gl_hw_encode(&c->caps,g,c->color,c->depth,0,r);
  GL_PROVIDER_FREE(g,sizeof(*g)); GL_PROVIDER_FREE(r,sizeof(*r)); return e ? -1 : 1;
}
static int transfer(unsigned id,struct sw_state *s,unsigned action) {
  struct provider_context *c=lookup(id);
  if (!c || s->width!=c->width || s->height!=c->height || !s->color ||
      (c->depth_bits==24 ? !s->depth24 || s->depth : !s->depth || s->depth24) ||
      !!s->stencil!=!!c->stencil_bits || s->color2 || !!s->rgb565!=!!c->rgb565) return -EOPNOTSUPP;
  unsigned n=c->width*c->height;
  struct ciuki_w32_render3d_args a=args(c,action);
  a.resource=c->color; a.bytes=n*4;
  int e=provider_call(&a,s->color);
  if (e) return e;
  a=args(c,action); a.resource=c->depth;
  if (c->depth_bits==16) { a.bytes=n*2; return provider_call(&a,s->depth); }
  a.bytes=n*4;
  uint32_t *packed=GL_PROVIDER_ALLOC(a.bytes);
  if (!packed) return -ENOMEM;
  if (action==CIUKI_R3D_UPLOAD) for (unsigned i=0;i<n;i++)
    packed[i]=(s->depth24[i]&0xffffffu)|(s->stencil ? (unsigned)s->stencil[i]<<24 : 0);
  e=provider_call(&a,packed);
  if (!e && action==CIUKI_R3D_READ) for (unsigned i=0;i<n;i++) {
    s->depth24[i]=packed[i]&0xffffffu;
    if (s->stencil) s->stencil[i]=packed[i]>>24;
  }
  GL_PROVIDER_FREE(packed,a.bytes); return e;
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
  void *data=GL_PROVIDER_ALLOC(bytes);
  if (!data) return -ENOMEM;
  unsigned at=0;
  for (unsigned i=0;i<levels;i++) {
    unsigned n=s->image[i].w*s->image[i].h*4;
    uint32_t *pixels=(void *)((uint8_t *)data+at);
    GL_PROVIDER_COPY(pixels,s->image[i].pixels,n);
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
    else { GL_PROVIDER_FREE(data,bytes); return -EOPNOTSUPP; }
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
  int e=provider_call(&a,data); GL_PROVIDER_FREE(data,bytes);
  if (!e) *out=a.resource;
  return e;
}
static void free_texture(unsigned id,unsigned handle) {
  struct provider_context *c=lookup(id);
  if (!c) return;
  struct ciuki_w32_render3d_args a=args(c,CIUKI_R3D_FREE); a.resource=handle;
  (void)provider_call(&a,0);
}
static int finish_provider(unsigned id) {
  struct provider_context *c=lookup(id);
  if (!c) return -EINVAL;
  if (!c->ordinal_lo && !c->ordinal_hi) return 0;
  struct ciuki_w32_render3d_args a=args(c,CIUKI_R3D_WAIT);
  a.sequence_lo=c->sequence_lo; a.sequence_hi=c->sequence_hi;
  a.ordinal_lo=c->ordinal_lo; a.ordinal_hi=c->ordinal_hi; a.timeout_ms=100;
  return provider_call(&a,0);
}
static int submit_request(struct provider_context *c,struct render3d_request *r) {
  /* Keep the probed one-outstanding-job admission; journal still owns recovery. */
  int e=finish_provider(c->id);
  if (e) return e;
  struct ciuki_w32_render3d_args a=args(c,CIUKI_R3D_SUBMIT); a.bytes=sizeof(*r);
  e=provider_call(&a,r);
  if (!e) { c->sequence_lo=a.sequence_lo; c->sequence_hi=a.sequence_hi;
    c->ordinal_lo=a.ordinal_lo; c->ordinal_hi=a.ordinal_hi; }
  return e;
}
static int submit(unsigned id,const struct gl_hw_command *g) {
  struct provider_context *c=lookup(id);
  if (!c) return -EINVAL;
  struct render3d_request *r=GL_PROVIDER_ALLOC(sizeof(*r));
  if (!r) return -ENOMEM;
  int e=gl_hw_encode(&c->caps,g,c->color,c->depth,0,r);
  if (!e) e=submit_request(c,r);
  GL_PROVIDER_FREE(r,sizeof(*r)); return e;
}
static int present(unsigned id,unsigned token,unsigned generation,unsigned width,unsigned height,unsigned bpp,unsigned pitch) {
  struct provider_context *c=lookup(id);
  if (!c || generation!=c->caps.generation || width!=c->width || height!=c->height ||
      bpp!=32 || pitch!=width*4) return 0;
  struct render3d_request *r=GL_PROVIDER_ALLOC(sizeof(*r));
  if (!r) return -ENOMEM;
  r->flags=R3D_COPY; r->target=c->color; r->copy_target=c->linear;
  int e=submit_request(c,r); GL_PROVIDER_FREE(r,sizeof(*r));
  if (e) return e;
  struct ciuki_w32_render3d_args a=args(c,CIUKI_R3D_PRESENT);
  a.resource=c->linear; a.token=token; a.width=width; a.height=height; a.pitch=pitch; a.bytes=pitch*height;
  a.sequence_lo=c->sequence_lo; a.sequence_hi=c->sequence_hi;
  a.ordinal_lo=c->ordinal_lo; a.ordinal_hi=c->ordinal_hi;
  e=provider_call(&a,0);
  return e ? e : 1;
}
/* fx-glwindow: the same completed copy, swapped by the kernel into the
 * desktop window region `handle` (one copy per visible clip box). */
static int present_window(unsigned id,unsigned handle,unsigned generation,unsigned width,unsigned height,
                          unsigned out[4]) {
  struct provider_context *c=lookup(id);
  if (!c || !handle || generation!=c->caps.generation || width!=c->width || height!=c->height || c->rgb565)
    return 0;
  struct render3d_request *r=GL_PROVIDER_ALLOC(sizeof(*r));
  if (!r) return -ENOMEM;
  r->flags=R3D_COPY; r->target=c->color; r->copy_target=c->linear;
  int e=submit_request(c,r); GL_PROVIDER_FREE(r,sizeof(*r));
  if (e) return e;
  struct ciuki_w32_render3d_args a=args(c,CIUKI_R3D_PRESENT_WINDOW);
  a.resource=c->linear; a.token=handle; a.width=width; a.height=height; a.pitch=width*4;
  a.sequence_lo=c->sequence_lo; a.sequence_hi=c->sequence_hi;
  a.ordinal_lo=c->ordinal_lo; a.ordinal_hi=c->ordinal_hi;
  e=provider_call(&a,0);
  if (e) return e;
  if (out) { out[0]=a.kind; out[1]=a.levels; out[2]=a.width; out[3]=a.height; }
  return 1;
}
/* f7-15: the owned linear copy of the last present is the front buffer of a
 * GPU swap. The kernel reads it back from VRAM only on this request. */
static int read_presented(unsigned id,uint32_t *pixels,unsigned width,unsigned height) {
  struct provider_context *c=lookup(id);
  if (!c || !pixels || width!=c->width || height!=c->height || c->rgb565) return -EOPNOTSUPP;
  struct ciuki_w32_render3d_args a=args(c,CIUKI_R3D_READ);
  a.resource=c->linear; a.bytes=width*height*4;
  return provider_call(&a,pixels);
}
static unsigned waits_provider(void) { return provider_waits; }
static const struct gl_hw_driver provider={GL_HW_VERSION,sizeof(provider),query,open_provider,
  close_provider,accept,load,read_provider,texture,free_texture,submit,finish_provider,present,
  read_presented,waits_provider,present_window};
