/* Family-neutral copied submission, lifetime and admission service.
 * See docs/design/f7-3d-acceleration-contract.md. GPL-2.0-only. */
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#include <ciuki/fbdev.h>
#include "render3d.h"
_Static_assert(sizeof(struct render3d_request) <= R3D_JOB_BYTES, "job bound");
_Static_assert(sizeof(((struct render3d_service *)0)->ring) == 262144, "ring bound");

/* fx-t34: the backend line that last refused a state (diagnostics). Private
 * since fx-kmod K2: a module never reads or writes kernel data (KM4), so a
 * backend records its line through render3d_note_refusal. */
static unsigned render3d_refusal_line;
void render3d_note_refusal(unsigned line) { render3d_refusal_line=line; }
static unsigned refusal_logs;
/* fx-q3exit round 3: the client close with the DRM lifetime exclusion
 * already held (render3d_close holds it for the whole teardown). */
extern int drm_close_excluded(struct render3d_service *) __attribute__((weak));
extern void render3d_service_revoked(struct render3d_service *) __attribute__((weak));
/* fx-anim3d (drivers/video/drm/drm.c): the desktop's animation client gives
 * the device to a hardware context (weak for the fixtures without DRM). */
extern int drm_yield_desktop(struct render3d_service *, const char *) __attribute__((weak));
/* fx-drmrender (drm.h "client table"): no DRM client, the primary or a
 * render client, is open. Read under the service reservation or the DRM
 * lifetime exclusion, as s->drm. */
static bool drm_none(const struct render3d_service *s)
{
    if (__atomic_load_n(&((struct render3d_service *)s)->drm,__ATOMIC_SEQ_CST)) return false;
    for (unsigned i=0;i<CIUKI_DRM_RENDER_CLIENTS;i++)
        if (__atomic_load_n(&((struct render3d_service *)s)->drm_render[i],__ATOMIC_SEQ_CST)) return false;
    return true;
}
/* fx-trust-hw: the AUTO refusal records (160827ccf) are the only klog use in
 * this service. A weak reference keeps the family host harnesses, which link
 * render3d.c without a log sink, building; the kernel always defines klog. */
extern void klog(const char *fmt, ...) __attribute__((weak));
#define R3D_REFUSAL_LOG(...) do { if (klog && refusal_logs<8) { refusal_logs++; klog(__VA_ARGS__); } } while (0)
static struct render3d_context *context(struct render3d_service *s, uint32_t p, uint32_t h)
{
    for (unsigned i=0;i<R3D_CONTEXTS;i++) {
        struct render3d_context *c=&s->contexts[i];
        if (c->live && c->handle==h && c->process==p) return c;
    }
    return 0;
}
static struct render3d_resource *resource(struct render3d_context *c, uint32_t h)
{
    if (!h || !c || !c->resources) return 0;
    for (unsigned i=0;i<R3D_RESOURCES;i++)
        if (c->resources[i].live && c->resources[i].handle==h) return &c->resources[i];
    return 0;
}
static void *allocate(struct render3d_service *s, uint32_t bytes)
{
    uint32_t backend=s->backend ? s->backend->resident_bytes : 0;
    if (backend>R3D_RAM_LIMIT-sizeof(*s) || s->ram_bytes>R3D_RAM_LIMIT-sizeof(*s)-backend ||
        bytes>R3D_RAM_LIMIT-sizeof(*s)-backend-s->ram_bytes) return 0;
    void *p=s->host.alloc(s->host.ctx,bytes);
    if (p) {
        if (s->allocation_checkpoint) {
            for (uint32_t at=0;at<bytes;at+=65536) {
                if (s->allocation_checkpoint(s->host.ctx)) { s->host.free(s->host.ctx,p); return 0; }
                uint32_t n=bytes-at; if (n>65536) n=65536;
                memset((uint8_t *)p+at,0,n);
            }
        } else memset(p,0,bytes);
        s->ram_bytes+=bytes;
    }
    return p;
}
static void release(struct render3d_service *s, void *p, uint32_t bytes)
{ if (p) { s->host.free(s->host.ctx,p); s->ram_bytes-=bytes; } }
static uint32_t handle(struct render3d_service *s)
{ return s->next_handle==UINT32_MAX ? 0 : ++s->next_handle; }
static bool usable(const struct render3d_service *s)
{
    const struct render3d_backend *b=s->backend;
    return s->admission && !s->quarantined && s->heap_end>s->heap_first && b && b->qualified &&
        b->layout && b->validate && b->enter && b->leave && b->execute &&
        b->idle && b->quarantine && b->qualified(s->device,s->generation);
}
void render3d_init(struct render3d_service *s, const struct render3d_host *h,
    uint32_t generation, const struct render3d_backend *b, void *device, struct render3d_extent heap)
{
    memset(s,0,sizeof(*s)); s->host=*h; s->generation=generation;
    s->backend=b; s->device=device; s->admission=generation && h->alloc && h->free && h->now_us;
    /* Registry owns/proves this heap; a zero/unaligned/wrapped extent admits
     * software only, with no device allocation or implicit scanout overlap. */
    if (heap.first && heap.bytes && !(heap.first&4095u) && !(heap.bytes&4095u) && heap.first<=UINT32_MAX-heap.bytes) {
        s->heap_first=heap.first; s->heap_end=heap.first+heap.bytes;
        if (b && b->texture_pool_bytes) {
            uint32_t n=b->texture_pool_bytes(device);
            if (!n || (n&4095u) || n>=heap.bytes) s->heap_end=s->heap_first;
            else s->texture_first=s->heap_end-n;
        }
    }
}
void render3d_backend_caps(const struct render3d_service *s,struct ciuki_r3d_caps *caps)
{
    *caps=(struct ciuki_r3d_caps){0};
    if (!usable(s)) return;
    if (s->backend->query_caps) s->backend->query_caps(s->device,caps);
    else if (s->backend->capabilities) *caps=*s->backend->capabilities;
    else *caps=(struct ciuki_r3d_caps){.max_size=s->backend->max_size,
        .max_vertices=3,.max_pixel_work=4096};
}
void render3d_query_caps(const struct render3d_service *s, struct render3d_caps *caps)
{
    struct ciuki_r3d_caps hw; render3d_backend_caps(s,&hw);
    *caps=(struct render3d_caps){2,R3D_WIRE_FEATURES,usable(s) ? s->backend->features : 0,
        R3D_MAX_SIZE,2,R3D_JOBS*R3D_JOB_BYTES,R3D_JOB_BYTES,R3D_JOBS,R3D_RAM_LIMIT,hw.max_size, s->texture_first ? s->heap_end-s->texture_first : 0u};
}
void render3d_init_family(struct render3d_service *s, const struct render3d_host *h,
    uint32_t generation, const struct render3d_family *family, void *owner, struct render3d_extent heap)
{
    const struct render3d_backend *b=family && family->status==R3D_UNQUALIFIED && family->backend ? family->backend() : 0;
    render3d_init(s,h,generation,b,owner,heap);
}
int render3d_create_context(struct render3d_service *s, uint32_t p, enum render3d_policy policy, uint32_t *out)
{
    if (!p || !out || policy>R3D_HARDWARE_REQUIRED || policy<R3D_AUTO) return -EINVAL;
    if (s->busy) return -EBUSY;
    if (!s->admission) return -ENODEV;
    /* fx-anim3d: a program's context never loses the hardware to a window
     * animation: the desktop's client is closed first (its motion goes on
     * on the CPU path). */
    /* fx-q3exit round 3: drm_yield_desktop reads the client only under the
     * DRM lifetime exclusion (no other client is touched; a busy exclusion
     * keeps whatever client there is and this context goes on without it). */
    if (s->drm && policy!=R3D_SOFTWARE && drm_yield_desktop)
        (void)drm_yield_desktop(s,"context");
    bool hw=drm_none(s) && policy!=R3D_SOFTWARE && usable(s) && s->heap_end>s->heap_first &&
        (s->backend->features&R3D_FEATURES)==R3D_FEATURES;
    if (!hw && policy==R3D_HARDWARE_REQUIRED) return -EOPNOTSUPP;
    struct render3d_context *free=0; unsigned owned=0;
    for (unsigned i=0;i<R3D_CONTEXTS;i++) {
        if (s->contexts[i].live) owned+=s->contexts[i].process==p;
        else if (!free) free=&s->contexts[i];
    }
    if (owned>=4 || !free) return -EAGAIN;
    uint32_t id=handle(s); if (!id) return -ENOSPC;
    bool first=true;
    for (unsigned i=0;i<R3D_CONTEXTS;i++)
        if (s->contexts[i].live && s->contexts[i].hardware) first=false;
    if (hw && first && s->backend->reserve) {
        int e=s->backend->reserve(s->device);
        if (e && policy==R3D_HARDWARE_REQUIRED) return e;
        if (e) hw=false;
    }
    *free=(struct render3d_context){.handle=id,.process=p,.generation=s->generation,.policy=policy,.live=true,.hardware=hw};
    *out=id; return 0;
}
static void collect(struct render3d_service *s, struct render3d_context *c)
{
    if (c->resources) for (unsigned i=0;i<R3D_RESOURCES;i++) {
        struct render3d_resource *r=&c->resources[i];
        if (!r->live || !r->pending_free || r->references || (s->quarantined && !s->hardware_retired && r->hardware)) continue;
        release(s,r->shadow,r->bytes); memset(r,0,sizeof(*r));
    }
    if (c->dying && !c->queued) {
        if (s->quarantined && !s->hardware_retired && c->hardware) return;
        bool hardware=c->hardware;
        while (c->recovery_receipts) {
            struct render3d_failed_receipt *receipt=c->recovery_receipts;
            c->recovery_receipts=receipt->next;
            release(s,receipt,sizeof(*receipt));
        }
        release(s,c->resources,R3D_RESOURCES*sizeof(*c->resources)); memset(c,0,sizeof(*c));
        bool last=true;
        for (unsigned i=0;i<R3D_CONTEXTS;i++)
            if (s->contexts[i].live && s->contexts[i].hardware) last=false;
        if (hardware && last && s->backend && s->backend->unreserve) s->backend->unreserve(s->device);
    }
}
int render3d_destroy_context(struct render3d_service *s, uint32_t p, uint32_t id)
{
    if (s->busy) return -EBUSY;
    struct render3d_context *c=context(s,p,id); if (!c || c->dying) return -ENOENT;
    c->dying=true;
    if (c->resources) for (unsigned i=0;i<R3D_RESOURCES;i++) c->resources[i].pending_free=true;
    collect(s,c); return 0;
}
static bool overlap(uint32_t a, uint32_t n, uint32_t b, uint32_t m)
{ return (uint64_t)a+n>b && (uint64_t)b+m>a; }
static int reserve_vram(struct render3d_service *s, struct render3d_resource *r)
{
    if (!r->reserved || (r->reserved&4095u)) return -EINVAL;
    uint32_t at=r->kind==R3D_TEXTURE && s->texture_first ? s->texture_first : s->heap_first;
    uint32_t end=r->kind!=R3D_TEXTURE && s->texture_first ? s->texture_first : s->heap_end;
    for (unsigned probes=0;probes<64;probes++) {
        if (at>end || r->reserved>end-at) return -ENOMEM;
        uint32_t next=at;
        for (unsigned i=0;i<R3D_CONTEXTS;i++) {
            struct render3d_context *c=&s->contexts[i]; if (!c->live || !c->resources) continue;
            for (unsigned j=0;j<R3D_RESOURCES;j++) {
                const struct render3d_resource *a=&c->resources[j];
                if (a->live && a->hardware && a->offset && overlap(at,r->reserved,a->offset,a->reserved) && a->offset+a->reserved>next)
                    next=a->offset+a->reserved;
            }
        }
        if (next==at) { r->offset=at; return 0; }
        at=next;
    }
    return -EAGAIN;
}
/* AUTO can select software for a resource/layout unsupported by the first
 * backend, but only before any frame has been submitted. Existing shadows
 * are still canonical initial data; no partially executed work is replayed. */
static bool software_before_submit(struct render3d_context *c)
{
    if (c->policy!=R3D_AUTO || c->submitted || c->queued) return false;
    if (c->resources) for (unsigned i=0;i<R3D_RESOURCES;i++) {
        struct render3d_resource *r=&c->resources[i];
        if (r->resident || r->references) return false;
    }
    if (c->resources) for (unsigned i=0;i<R3D_RESOURCES;i++) {
        struct render3d_resource *r=&c->resources[i];
        r->hardware=false; r->offset=r->reserved=0;
    }
    c->hardware=false; return true;
}
/* A context moved to software holds no device memory: the backend's
 * context reservation (taken for the first hardware context) goes back
 * when no hardware context remains, as collect() does on destruction. */
static void demoted(struct render3d_service *s)
{
    for (unsigned i=0;i<R3D_CONTEXTS;i++) if (s->contexts[i].live && s->contexts[i].hardware) return;
    if (s->backend && s->backend->unreserve) s->backend->unreserve(s->device);
}
/* Only completed, unbound textures can be evicted. Their immutable canonical
 * data remains charged in RAM; the next referencing job reuploads it. */
static int texture_reserve(struct render3d_service *s, struct render3d_resource *r)
{
    if (s->texture_first && r->reserved>s->heap_end-s->texture_first) return -EOPNOTSUPP;
    for (unsigned tries=0;tries<32;tries++) {
        int e=reserve_vram(s,r);
        if (e!=-ENOMEM) return e;
        struct render3d_resource *victim=0;
        for (unsigned i=0;i<R3D_CONTEXTS;i++) {
            struct render3d_context *c=&s->contexts[i];
            if (!c->live || !c->resources) continue;
            for (unsigned j=0;j<R3D_RESOURCES;j++) {
                struct render3d_resource *a=&c->resources[j];
                if (a!=r && a->live && a->hardware && a->kind==R3D_TEXTURE && a->offset && !a->references &&
                    (!victim || a->last_use<victim->last_use)) victim=a;
            }
        }
        if (!victim) return -ENOMEM;
        victim->offset=0; victim->resident=false; victim->transferred=0;
    }
    return -EAGAIN;
}
static unsigned texel_bytes(uint32_t format)
{ return format<=R3D_RGBA8888 ? 4 : format<=R3D_ARGB4444 ? 2 : 1; }
int render3d_texture_shape(const struct render3d_resource *r)
{
    if (!r || r->kind!=R3D_TEXTURE || r->format>R3D_A8 || !r->levels || r->levels>R3D_MIPS ||
        !r->width || !r->height || r->width>1024 || r->height>1024 ||
        (r->width&(r->width-1)) || (r->height&(r->height-1))) return -EINVAL;
    uint32_t w=r->width,h=r->height,bytes=0;
    for (unsigned i=0;i<R3D_MIPS;i++) {
        if (i<r->levels) {
            if (r->level_offset[i]!=bytes) return -EINVAL;
            bytes+=w*h*4;
            if (w==1 && h==1 && i+1<r->levels) return -EINVAL;
            w=w>1 ? w/2 : 1; h=h>1 ? h/2 : 1;
        } else if (r->level_offset[i]) return -EINVAL;
    }
    return r->bytes==bytes && r->pitch==r->width*4 ? 0 : -EINVAL;
}
static int texture_description(const struct render3d_texture_desc *t,struct render3d_resource *r)
{
    if (!t || t->format>R3D_A8 || !t->levels || t->levels>R3D_MIPS) return -EINVAL;
    r->format=t->format; r->levels=t->levels; r->bytes=0;
    unsigned w=r->width,h=r->height,bpp=texel_bytes(t->format);
    uint64_t source_bytes=0;
    for (unsigned i=0;i<R3D_MIPS;i++) {
        const struct render3d_texture_image *im=&t->image[i];
        if (i>=t->levels) { if (im->pixels || im->bytes || im->pitch) return -EINVAL; continue; }
        if (!im->pixels || im->pitch<w*bpp || im->pitch>R3D_RAM_LIMIT ||
            im->bytes!=(uint64_t)im->pitch*h || im->bytes>UINTPTR_MAX-(uintptr_t)im->pixels) return -EINVAL;
        source_bytes+=im->bytes;
        if (source_bytes>R3D_RAM_LIMIT) return -EINVAL;
        r->level_offset[i]=r->bytes; r->bytes+=w*h*4;
        if (w==1 && h==1 && i+1<t->levels) return -EINVAL;
        w=w>1 ? w/2 : 1; h=h>1 ? h/2 : 1;
    }
    return render3d_texture_shape(r);
}
static void texture_decode(const struct render3d_texture_desc *t,struct render3d_resource *r)
{
    unsigned w=r->width,h=r->height,bpp=texel_bytes(t->format);
    for (unsigned i=0;i<t->levels;i++) {
        uint32_t *dst=(void *)((uint8_t *)r->shadow+r->level_offset[i]);
        for (unsigned y=0;y<h;y++) for (unsigned x=0;x<w;x++) {
            const uint8_t *src=(const uint8_t *)t->image[i].pixels+y*t->image[i].pitch+x*bpp;
            uint32_t v=0; memcpy(&v,src,bpp);
            if (t->format==R3D_RGBA8888) v=((uint32_t)src[3]<<24)|((uint32_t)src[0]<<16)|((uint32_t)src[1]<<8)|src[2];
            else if (t->format==R3D_RGB565) {
                unsigned rr=(v>>11)&31,g=(v>>5)&63,b=v&31;
                v=0xff000000u|(((rr<<3)|(rr>>2))<<16)|(((g<<2)|(g>>4))<<8)|((b<<3)|(b>>2));
            } else if (t->format==R3D_ARGB4444) {
                v=((v&0xf000)<<16)|((v&0xf00)<<12)|((v&0xf0)<<8)|((v&15)<<4); v|=v>>4;
            } else if (t->format==R3D_L8) v=0xff000000u|v*0x010101u;
            else if (t->format==R3D_A8) v=(v<<24)|0xffffffu;
            dst[y*w+x]=v;
        }
        w=w>1 ? w/2 : 1; h=h>1 ? h/2 : 1;
    }
}
static void canonicalize_color(struct render3d_resource *r)
{
    if (r->kind!=R3D_COLOR565 && r->kind!=R3D_LINEAR565) return;
    uint32_t *pixels=r->shadow;
    for (unsigned i=0;i<r->width*r->height;i++) pixels[i]=render3d_expand565(render3d_pack565(pixels[i]));
}
static int create_resource(struct render3d_service *s, uint32_t p, uint32_t id,
    enum render3d_kind kind, uint32_t w, uint32_t h, const struct render3d_texture_desc *t, uint32_t *out)
{
    if (s->busy) return -EBUSY;
    struct render3d_context *c=context(s,p,id);
    if (!c || c->dying || c->generation!=s->generation) return -ENOENT;
    if (c->failure) return c->failure;
    if (!out || kind<R3D_COLOR || kind>R3D_LINEAR565 || !w || !h || w>R3D_MAX_SIZE || h>R3D_MAX_SIZE) return -EINVAL;
    if (kind==R3D_TEXTURE && ((w&(w-1)) || (h&(h-1)))) return -EINVAL;
    uint32_t pitch=w*(kind==R3D_D16 ? 2u : 4u), size=pitch*h;
    struct render3d_resource r={.kind=kind,.width=w,.height=h,.pitch=pitch,.bytes=size,.hardware=c->hardware};
    if (kind==R3D_TEXTURE) { int e=texture_description(t,&r); if (e) return e; size=r.bytes; }
    if (!c->resources) {
        c->resources=allocate(s,R3D_RESOURCES*sizeof(*c->resources));
        if (!c->resources) return -ENOMEM;
    }
    struct render3d_resource *slot=0;
    for (unsigned i=0;i<R3D_RESOURCES;i++) if (!c->resources[i].live) { slot=&c->resources[i]; break; }
    if (!slot) return -EAGAIN;
    if (c->hardware) {
        if (!usable(s)) return -EIO;
        int e=s->backend->layout(s->device,&r);
        if (e && (e!=-EOPNOTSUPP || !software_before_submit(c))) return e;
        if (!c->hardware) { r.hardware=false; r.offset=r.reserved=0; }
        /* Layout must not change the canonical RAM extent or kind. */
        if (r.bytes!=size || r.pitch!=pitch || r.width!=w || r.height!=h || r.kind!=(uint32_t)kind) return -EINVAL;
        /* Texture residency is established at submission, after validation.
         * Resource creation never overwrites an in-flight device allocation.
         * fx-m64true round 2: a render target or depth buffer that does not
         * fit the free device heap moves an AUTO context to software before
         * its first frame, as a Direct3D/OpenGL application whose surfaces
         * did not fit video memory went on in software on Windows 98/2000. */
        if (c->hardware && kind!=R3D_TEXTURE) {
            e=reserve_vram(s,&r);
            if (e==-ENOMEM && software_before_submit(c)) { r.hardware=false; r.offset=r.reserved=0; e=0; }
            if (e) return e;
        }
        if (!c->hardware) demoted(s);
    }
    r.handle=handle(s); if (!r.handle) return -ENOSPC;
    r.shadow=allocate(s,size); if (!r.shadow) return -ENOMEM;
    if (t) texture_decode(t,&r);
    canonicalize_color(&r);
    r.live=true; *slot=r; *out=r.handle; return 0;
}
int render3d_create_texture(struct render3d_service *s,uint32_t p,uint32_t c,
    const struct render3d_texture_desc *t,uint32_t *out)
{
    if (!t) return -EINVAL;
    return create_resource(s,p,c,R3D_TEXTURE,t->width,t->height,t,out);
}
int render3d_create_resource(struct render3d_service *s,uint32_t p,uint32_t c,
    enum render3d_kind kind,uint32_t w,uint32_t h,const void *pixels,size_t bytes,uint32_t *out)
{
    if (kind==R3D_TEXTURE) {
        struct render3d_texture_desc t={.width=w,.height=h,.levels=1,
            .image={{pixels,bytes,w<=1024 ? w*4 : 0}}};
        return render3d_create_texture(s,p,c,&t,out);
    }
    if (pixels || bytes) return -EINVAL;
    return create_resource(s,p,c,kind,w,h,0,out);
}
int render3d_validate_state(const struct render3d_request *q)
{
    const struct render3d_state *a=&q->state;
    const struct ciuki_r3d_stencil *t=&q->stencil;
    if (t->function>R3D_GEQUAL || t->reference>255 || t->read_mask>255 ||
        t->write_mask>255 || t->clear>255 || t->fail>CIUKI_R3D_STENCIL_INVERT ||
        t->zfail>CIUKI_R3D_STENCIL_INVERT || t->zpass>CIUKI_R3D_STENCIL_INVERT) return -EINVAL;
    if (a->depth_func>R3D_GEQUAL || a->alpha_func>R3D_GEQUAL || a->alpha_ref>255 ||
        a->alpha_test>1 || a->blend>1 || a->flat>1 || a->source>R3D_INV_DST_ALPHA || a->destination>R3D_INV_DST_ALPHA ||
        a->source==R3D_SRC_COLOR || a->source==R3D_INV_SRC_COLOR ||
        a->destination==R3D_DST_COLOR || a->destination==R3D_INV_DST_COLOR)
        return -EINVAL;
    for (unsigned i=0;i<2;i++) {
        const struct render3d_sampler *t=&a->sampler[i];
        if (t->combine>R3D_DECAL || t->filter>R3D_TRILINEAR || t->repeat_u>1 || t->repeat_v>1) return -EINVAL;
    }
    return 0;
}
static bool deferred_from(const struct render3d_context *,uint32_t);
static int settle(struct render3d_service *,struct render3d_context *,uint32_t);
int render3d_destroy_resource(struct render3d_service *s, uint32_t p, uint32_t id, uint32_t h)
{
    if (s->busy) return -EBUSY;
    struct render3d_context *c=context(s,p,id);
    struct render3d_resource *r=resource(c,h);
    if (!c || c->dying || !r || r->pending_free) return -ENOENT;
    if (deferred_from(c,h)) {
        s->busy=true;
        int e=settle(s,c,h);
        s->busy=false;
        if (e==-EBUSY) return e;
        /* A lost device: the fronts copied from h are undefined. */
        if (e) for (unsigned i=0;i<R3D_RESOURCES;i++)
            if (c->resources[i].copied_from==h) { c->resources[i].front=R3D_FRONT_NONE; c->resources[i].copied_from=0; }
    }
    r->pending_free=true; collect(s,c); return 0;
}
static void resources(struct render3d_context *c, const struct render3d_request *q, struct render3d_resource *r[R3D_REFS])
{ r[0]=resource(c,q->target); r[1]=resource(c,q->depth); r[2]=resource(c,q->texture); r[3]=resource(c,q->copy_target); r[4]=resource(c,q->texture1); }
static int validate(struct render3d_context *c, const struct render3d_request *q, struct render3d_resource *r[R3D_REFS], uint32_t *work)
{
    if (!q->flags || (q->flags&~R3D_WIRE_FEATURES) || q->count>R3D_VERTICES || q->count%3) return -EINVAL;
    if (render3d_validate_state(q)) return -EINVAL;
    resources(c,q,r);
    if (!r[0] || r[0]->pending_free || (r[0]->kind!=R3D_COLOR && r[0]->kind!=R3D_COLOR565)) return -EINVAL;
    /* fx-q3-savage: a non-empty scissor inside the target, else all zero. */
    const struct ciuki_r3d_scissor *box=&q->scissor;
    if ((q->flags&R3D_SCISSOR) ? !box->width || !box->height || box->x>=r[0]->width || box->y>=r[0]->height ||
        box->width>r[0]->width-box->x || box->height>r[0]->height-box->y :
        (box->x || box->y || box->width || box->height)) return -EINVAL;
    if ((q->flags&R3D_DEPTH_FLAGS) ?
        (!r[1] || r[1]->pending_free || (r[1]->kind!=R3D_D16 && r[1]->kind!=R3D_D24S8) || r[1]->width!=r[0]->width || r[1]->height!=r[0]->height) : q->depth!=0) return -EINVAL;
    if ((q->flags&R3D_TEXTURED) ? (!r[2] || r[2]->pending_free || r[2]->kind!=R3D_TEXTURE || !q->count) : q->texture!=0) return -EINVAL;
    if ((q->flags&R3D_TEXTURE1) ? (!(q->flags&R3D_TEXTURED) || !r[4] || r[4]->pending_free ||
        r[4]->kind!=R3D_TEXTURE || !q->count) : q->texture1!=0) return -EINVAL;
    if ((q->flags&R3D_COPY) ? (!r[3] || r[3]->pending_free || r[3]==r[0] ||
        (r[0]->kind==R3D_COLOR565 ? r[3]->kind!=R3D_LINEAR565 :
         (r[3]->kind!=R3D_COLOR && r[3]->kind!=R3D_LINEAR_COLOR)) ||
        r[3]->width!=r[0]->width || r[3]->height!=r[0]->height) : q->copy_target!=0) return -EINVAL;
    uint32_t zmax=r[1] && r[1]->kind==R3D_D24S8 ? 16777215u : 65535u;
    if (q->clear_depth>zmax || ((q->flags&(R3D_STENCIL_TEST|R3D_CLEAR_STENCIL)) &&
        (!r[1] || r[1]->kind!=R3D_D24S8))) return -EINVAL;
    uint64_t pixels=0;
    for (unsigned i=0;i<q->count;i++) {
        const struct render3d_vertex *v=&q->vertices[i];
        if (v->x<0 || v->y<0 || v->x>(int32_t)(r[0]->width<<16) || v->y>(int32_t)(r[0]->height<<16) ||
            v->z>zmax || v->rhw<256 || v->rhw>16777216 || v->u < -16*65536 || v->u>16*65536 || v->v < -16*65536 || v->v>16*65536 ||
            q->uv1[i][0] < -16*65536 || q->uv1[i][0]>16*65536 ||
            q->uv1[i][1] < -16*65536 || q->uv1[i][1]>16*65536) return -EINVAL;
        if (i%3==2) {
            int32_t minx=v->x,maxx=v->x,miny=v->y,maxy=v->y;
            for (unsigned j=i-2;j<i;j++) {
                const struct render3d_vertex *a=&q->vertices[j];
                if (a->x<minx) minx=a->x;
                if (a->x>maxx) maxx=a->x;
                if (a->y<miny) miny=a->y;
                if (a->y>maxy) maxy=a->y;
            }
            pixels+=(uint64_t)((maxx-minx+65535)>>16)*((maxy-miny+65535)>>16);
        }
    }
    for (unsigned i=q->count;i<R3D_VERTICES;i++) {
        static const struct render3d_vertex zero;
        if (memcmp(&q->vertices[i],&zero,sizeof(zero)) || q->uv1[i][0] || q->uv1[i][1]) return -EINVAL;
    }
    /* Reject expensive geometry before side effects; clear/copy split in rows. */
    if (pixels>UINT32_MAX) return -EAGAIN;
    *work=(uint32_t)pixels;
    return 0;
}
static int sync_owned(struct render3d_service *, struct render3d_context *, struct render3d_resource *);
/* fx-glperf2 (one copy per frame, docs/design/savage-async-submission.md
 * Decision 1). Linux v6.1.100 savage_dispatch_swap blits the back buffer
 * to the screen once per box and Mesa 7.11.2 reads GL_FRONT from the
 * screen (savage_xmesa.c 608-613): the presentation needs no second copy.
 * A pure COPY job to a resident linear front is completed without device
 * access when the backend offers present_copy; the scanout presents the
 * colour source. The copy is executed only before its source changes or
 * is released, or when the front itself is read. */
static bool writes_color(const struct render3d_request *q)
{ return q->count || (q->flags&R3D_CLEAR_COLOR); }
static bool deferrable(const struct render3d_service *s,const struct render3d_request *q,
                       struct render3d_resource *const r[R3D_REFS])
{
    return s->backend->present_copy && q->flags==R3D_COPY && !q->count && r[0] && r[3] && r[3]!=r[0] &&
        r[0]->hardware && r[0]->resident && r[3]->hardware && r[3]->resident &&
        (r[3]->kind==R3D_LINEAR_COLOR || r[3]->kind==R3D_LINEAR565);
}
static bool deferred_from(const struct render3d_context *c,uint32_t h)
{
    if (!h || !c || !c->resources) return false;
    for (unsigned i=0;i<R3D_RESOURCES;i++)
        if (c->resources[i].live && c->resources[i].front==R3D_FRONT_DEFERRED && c->resources[i].copied_from==h) return true;
    return false;
}
/* Inside enter/leave: execute every copy deferred from source h. */
static int settle_entered(struct render3d_service *s,struct render3d_context *c,uint32_t h)
{
    struct render3d_resource *source=resource(c,h);
    if (!source || !deferred_from(c,h)) return 0;
    for (unsigned i=0;i<R3D_RESOURCES;i++) {
        struct render3d_resource *f=&c->resources[i];
        if (!f->live || f->front!=R3D_FRONT_DEFERRED || f->copied_from!=h) continue;
        int e=s->backend->present_copy(s->device,source,f);
        if (e) return e;
        f->front=R3D_FRONT_NONE; s->materialized_copies++;
    }
    return 0;
}
/* The same outside a job (an upload to or the release of the source); the
 * caller holds busy. A passing claim conflict is -EBUSY (retried). */
static int settle(struct render3d_service *s,struct render3d_context *c,uint32_t h)
{
    if (!deferred_from(c,h)) return 0;
    if (!usable(s)) return -EIO;
    int e=s->backend->enter(s->device);
    if (e==-EBUSY || e==-EAGAIN) return -EBUSY;
    if (e) { render3d_device_lost(s); return e; }
    e=settle_entered(s,c,h);
    int idle=s->backend->idle(s->device);
    if (!e) e=idle;
    if (e && e!=-EAGAIN && (e!=-ETIMEDOUT || idle)) render3d_device_lost(s);
    s->backend->leave(s->device);
    return e;
}
/* Inside enter/leave, before a front's pixels are read: its deferred copy,
 * or the read-back of the scanout it was presented to. A scanout that is
 * no longer this generation's leaves the pixels undefined (OpenGL 1.1
 * section 4.1.1, pixel ownership), never an error. */
static int front_settle(struct render3d_service *s,struct render3d_context *c,struct render3d_resource *r)
{
    if (r->front==R3D_FRONT_DEFERRED) {
        struct render3d_resource *source=resource(c,r->copied_from);
        if (source && s->backend->present_copy) {
            int e=s->backend->present_copy(s->device,source,r);
            if (e) return e;
            s->materialized_copies++;
        }
    } else if (r->front==R3D_FRONT_SCANOUT) {
        int e=s->backend->capture ? s->backend->capture(s->device,r) : -EOPNOTSUPP;
        if (e && e!=-EOPNOTSUPP) return e;
        if (!e) s->captures++;
    }
    r->front=R3D_FRONT_NONE;
    return 0;
}
#define R3D_SYNC_RETRY_US 20000u
static int sync_owned_until(struct render3d_service *,struct render3d_context *,
                             struct render3d_resource *,uint64_t);
int render3d_submit(struct render3d_service *s, uint32_t p, uint32_t id,
    const struct render3d_request *input, size_t bytes, struct render3d_fence *out)
{
    if (s->busy) return -EBUSY;
    if (!input || !out || bytes!=sizeof(*input)) return -EINVAL;
    struct render3d_context *c=context(s,p,id);
    if (!c || c->dying || c->generation!=s->generation) return -ENOENT;
    if (!s->admission) return -ENODEV;
    if (c->failure) return c->failure;
    if (s->queued==R3D_JOBS || c->queued>=2 || s->sequence==UINT64_MAX) return -EAGAIN;
    /* Internal caller owns stable copied bytes until return. Snapshot before
     * validation; the same bytes are then immutable until fence completion. */
    unsigned slot=(s->head+s->queued)%R3D_JOBS;
    memcpy(s->ring[slot],input,bytes);
    struct render3d_request *q=(void *)s->ring[slot];
    struct render3d_resource *r[R3D_REFS]; uint32_t work;
    int e=validate(c,q,r,&work); if (e) return e;
    bool software=!c->hardware;
    if (software && work>R3D_PIXEL_BUDGET) return -EAGAIN;
    if (c->hardware) {
        if (!usable(s)) return -EIO;
        struct ciuki_r3d_caps hw; render3d_backend_caps(s,&hw);
        /* One outstanding hardware job, including after full-size qualification.
         * Dynamic limits belong to the qualified generation, never the PCI ID. */
        if (s->queued || q->count>hw.max_vertices || work>hw.max_pixel_work ||
            r[0]->width>hw.max_size || r[0]->height>hw.max_size) return -EAGAIN;
        if (q->flags&~s->backend->features) {
            if (c->policy!=R3D_AUTO) return -EOPNOTSUPP;
            software=true;
            R3D_REFUSAL_LOG("[3d] runtime refused features flags=%08x unsupported=%08x count=%u",
                q->flags,q->flags&~s->backend->features,q->count);
        }
        if (!software) {
            /* Pin both selected textures before eviction; a bound/in-flight
             * texture is never a victim, including a second stage. */
            for (unsigned i=0;i<R3D_REFS;i++) if (r[i]) r[i]->references++;
            for (unsigned i=0;i<R3D_REFS && !e;i++) if (r[i] && r[i]->kind==R3D_TEXTURE && !r[i]->offset)
                e=texture_reserve(s,r[i]);
            for (unsigned i=0;i<R3D_REFS;i++) if (r[i]) r[i]->references--;
            render3d_refusal_line=0;
            if (!e) e=s->backend->validate(s->device,q,r);
            if (e==-EOPNOTSUPP && c->policy==R3D_AUTO) {
                software=true; e=0;
                R3D_REFUSAL_LOG("[3d] runtime refused state flags=%08x count=%u line=%u blend=%u alpha_test=%u filter0=%u filter1=%u width=%u height=%u",
                    q->flags,q->count,render3d_refusal_line,q->state.blend,q->state.alpha_test,
                    q->state.sampler[0].filter,q->state.sampler[1].filter,r[0]->width,r[0]->height);
            }
            if (e) return e;
        }
    }
    /* fx-gl-fallback (Mesa classic-driver Fallback, Direct3D HAL per-command
     * error offset): an AUTO refusal draws this job on the scalar path and
     * the context keeps its hardware residency. render3d_step synchronizes
     * the job's device-resident attachments before the scalar slice and
     * marks the written ones non-resident, so the next hardware job uploads
     * the canonical shadows; no other attachment moves. A hardware context's
     * scalar job is bounded by the hardware work limit checked above and
     * executes in the usual bounded slices. */
    for (unsigned i=0;i<R3D_REFS;i++) if (r[i]) {
        r[i]->references++;
        r[i]->last_use=s->sequence+1;
    }
    struct render3d_fence f={s->generation,id,++s->sequence,++c->ordinal_submitted};
    s->jobs[slot]=(struct render3d_job){.context=id,.fence=f,.occupied=true,.software=software};
    c->queued++; c->submitted=f.sequence; s->queued++; *out=f; return 0;
}
/* GPU-resident attachments (f7-15 lead decision): the shadow is read back
 * only when the CPU needs it (READ, a scalar job of a hardware context, a
 * CPU presentation copy). Caller owns s->busy. A passing presenter conflict
 * is retried for at most R3D_SYNC_RETRY_US; a download timeout fails only the
 * context after proven idle, any other error loses the device. */
static int sync_owned_until(struct render3d_service *s,struct render3d_context *c,
                             struct render3d_resource *r,uint64_t until)
{
    if (!r || !r->stale || !r->hardware || !r->resident || r->kind==R3D_TEXTURE) return 0;
    if (!usable(s) || !s->backend->download) return -EIO;
    int e=-EBUSY;
    for (unsigned attempt=0;attempt<1024 && e==-EBUSY;attempt++) {
        if (s->host.now_us(s->host.ctx)>=until) break;
        if (attempt) {
            if (s->host.yield) s->host.yield(s->host.ctx);
            if (s->host.now_us(s->host.ctx)>=until) break;
        }
        e=s->backend->enter(s->device);
        if (e==-EBUSY || e==-EAGAIN) { e=-EBUSY; continue; }
        if (e) { render3d_device_lost(s); return e; }
        r->references++;
        e=front_settle(s,c,r);
        if (!e) e=s->backend->download(s->device,r);
        int idle=s->backend->idle(s->device);
        if (!e || e==-EAGAIN) e=idle ? idle : e;
        if (e && e!=-EAGAIN && (e!=-ETIMEDOUT || idle)) render3d_device_lost(s);
        s->backend->leave(s->device);
        if (!s->quarantined) r->references--;
    }
    /* fx-q3-savage: -EAGAIN is a download slice that reached the transfer
     * bound on a proven-idle engine with its progress kept (back-pressure,
     * never a context failure); the caller retries and the next slice
     * resumes where this one stopped. */
    if (!e) { r->stale=false; r->transferred=0; }
    else if (c && !c->failure && e!=-EBUSY && e!=-EAGAIN) c->failure=e;
    return e;
}
static int sync_owned(struct render3d_service *s,struct render3d_context *c,struct render3d_resource *r)
{
    return sync_owned_until(s,c,r,s->host.now_us(s->host.ctx)+R3D_SYNC_RETRY_US);
}
void render3d_device_lost(struct render3d_service *s)
{
    /* Retain every reference until physical retirement or the explicit
     * owner recovery certificate. Ordinary idle/fault clearing does neither. */
    if (!s->quarantined && s->backend && s->backend->quarantine) s->backend->quarantine(s->device);
    s->quarantined=true; s->faulted=true;   /* A generic close requalification cannot clear a device fault. */
    for (unsigned i=0;i<R3D_CONTEXTS;i++) if (s->contexts[i].live && s->contexts[i].hardware) s->contexts[i].failure=-EIO;
}
static void rotate(struct render3d_service *s)
{
    unsigned slot=s->head, tail=(slot+s->queued)%R3D_JOBS;
    if (tail!=slot) {
        memcpy(s->ring[tail],s->ring[slot],sizeof(struct render3d_request));
        s->jobs[tail]=s->jobs[slot];
        memset(s->ring[slot],0,sizeof(struct render3d_request));
        s->jobs[slot].occupied=false;
    }
    s->head=(slot+1)%R3D_JOBS;
}
int render3d_step(struct render3d_service *s)
{
    if (s->recovery_pending) return s->recovery_failed && !s->recovery_attempting ? -EIO : -EAGAIN;
    if (s->busy) return -EBUSY;
    /* fx-glperf2: retire a retained submission claim (backend-owned). */
    if (s->backend && s->backend->maintain && !s->quarantined) {
        s->busy=true;
        int m=s->backend->maintain(s->device);
        s->busy=false;
        if (m) render3d_device_lost(s);
    }
    if (!s->queued) return 0;
    unsigned slot=s->head; struct render3d_job *j=&s->jobs[slot];
    struct render3d_context *c=0;
    for (unsigned i=0;i<R3D_CONTEXTS;i++) if (s->contexts[i].live && s->contexts[i].handle==j->context) c=&s->contexts[i];
    if (!c) return -EIO; /* internal inconsistency, never panic or touch MMIO */
    /* A context's later job cannot overtake its own partial clear/draw/copy. */
    for (unsigned i=0;i<R3D_JOBS;i++) if (s->jobs[i].occupied &&
        s->jobs[i].context==j->context && s->jobs[i].fence.sequence<j->fence.sequence) {
        rotate(s); return 1;
    }
    struct render3d_request *q=(void *)s->ring[slot]; struct render3d_resource *r[R3D_REFS]; resources(c,q,r);
    int e=0,done=1; s->busy=true;
    bool deferred=false;
    if (c->dying) e=-ECANCELED;
    else if (c->failure) e=c->failure;
    else if (c->hardware && !j->software) {
        if (!usable(s)) e=-EIO;
        else if (deferrable(s,q,r)) { deferred=true; s->deferred_copies++; }
        else {
            e=s->backend->enter(s->device);
            if (!e) {
                /* A deferred presentation copy reads this target first. */
                if (writes_color(q)) e=settle_entered(s,c,q->target);
                if (!e) e=s->backend->execute(s->device,q,r);
                int idle=s->backend->idle(s->device);
                if (!e || e==-EAGAIN) e=idle ? idle : e;
                /* A bounded CPU transfer can time out after completed engine
                 * work and successful restoration. Fail that context without
                 * quarantining an owner that still proves idle. fx-q3-savage:
                 * -EAGAIN is a transfer slice that reached its bound before
                 * any engine command, registers restored and the engine
                 * proven idle: the job stays queued and resumes (sliced
                 * upload), neither a loss nor a context failure. */
                if (e && e!=-EAGAIN && (e!=-ETIMEDOUT || idle)) render3d_device_lost(s);
                s->backend->leave(s->device);
            } else if (e!=-EAGAIN && e!=-EBUSY) render3d_device_lost(s);
        }
    } else {
        /* A scalar job of a hardware context reads and writes the shadows:
         * synchronize device-resident attachments first (no-op when fresh). */
        if (c->hardware && writes_color(q)) e=settle(s,c,q->target);
        if (c->hardware) for (unsigned i=0;!e && i<R3D_REFS;i++) e=sync_owned(s,c,r[i]);
        if (!e) done=render3d_scalar_slice(q,r,j,&s->host);
    }
    s->busy=false;
    if (e==-EAGAIN || e==-EBUSY) return e;
    /* Device-resident result: shadows of written attachments are now stale. */
    if (!e && c->hardware && !j->software && s->backend && s->backend->download) {
        if (r[0] && (q->count || (q->flags&R3D_CLEAR_COLOR))) { r[0]->stale=true; r[0]->transferred=0; }
        if (r[1] && ((q->flags&(R3D_CLEAR_DEPTH|R3D_CLEAR_STENCIL)) ||
            (q->count && (q->flags&(R3D_DEPTH_WRITE|R3D_STENCIL_TEST))))) { r[1]->stale=true; r[1]->transferred=0; }
        if (r[3] && (q->flags&R3D_COPY)) { r[3]->stale=true; r[3]->transferred=0; }
    }
    if (!done && !e) {
        /* Round-robin at every bounded scalar slice, without a second ring
         * or a large stack copy. A full ring rotates by changing head only. */
        rotate(s);
        return 1;
    }
    if (!e && (q->count || (q->flags&R3D_CLEAR_COLOR)))
        for (unsigned i=0;i<R3D_RESOURCES;i++)
            if (c->resources[i].copied_from==q->target) c->resources[i].copied_from=0;
    if (!e && (q->flags&R3D_COPY)) {
        r[3]->copied_from=j->software ? 0 : q->target;
        r[3]->front=deferred ? R3D_FRONT_DEFERRED : R3D_FRONT_NONE;
    }
    if (!e && j->software && c->hardware) for (unsigned i=0;i<R3D_REFS;i++)
        if (r[i] && r[i]->kind!=R3D_TEXTURE) { r[i]->resident=false; r[i]->transferred=0; }
    if (e && !c->failure) c->failure=e;
    if (e && c->hardware) {
        if (!c->recovery_failed_first) {
            c->recovery_failed_first=j->fence.ordinal;
            c->recovery_failed_error=c->failure;
        }
        c->recovery_failed_last=j->fence.ordinal;
    }
    c->completed=j->fence.sequence; c->ordinal_completed=j->fence.ordinal; c->queued--;
    if (!(s->quarantined && c->hardware)) for (unsigned i=0;i<R3D_REFS;i++) if (r[i]) r[i]->references--;
    j->result=e; j->occupied=false; j->complete=true;
    memset(s->ring[slot],0,sizeof(s->ring[slot])); s->head=(s->head+1)%R3D_JOBS; s->queued--;
    collect(s,c); return e ? e : 1;
}
bool render3d_client_owned(const struct render3d_service *s, uint32_t p)
{
    if (!s || !p) return false;
    for (unsigned i=0;i<R3D_CONTEXTS;i++) {
        const struct render3d_context *c=&s->contexts[i];
        if (c->live && !c->dying && c->process==p && c->generation==s->generation) return true;
    }
    return false;
}
int render3d_wait(struct render3d_service *s, uint32_t p, uint32_t id, struct render3d_fence f, uint32_t timeout_ms)
{
    if (s->busy) return -EBUSY;
    struct render3d_context *c=context(s,p,id);
    if (!c || c->dying || f.context!=id || f.generation!=s->generation || f.generation!=c->generation ||
        !f.ordinal || f.ordinal>c->ordinal_submitted) return -EINVAL;
    if (c->recovery_failed_first && f.ordinal>=c->recovery_failed_first &&
        f.ordinal<=c->recovery_failed_last) return c->recovery_failed_error;
    for (const struct render3d_failed_receipt *r=c->recovery_receipts;r;r=r->next)
        if (f.ordinal>=r->first && f.ordinal<=r->last) return r->result;
    /* Every ordinal <= ordinal_submitted identifies an actual context job.
     * Completed receipts are ordinal-only: sequence is informational once
     * complete. Pending pairs must match the immutable submission snapshot. */
    if (f.ordinal>c->ordinal_completed) {
        bool owned=false;
        for (unsigned i=0;i<R3D_JOBS;i++) if (s->jobs[i].occupied && s->jobs[i].context==id &&
            s->jobs[i].fence.ordinal==f.ordinal && s->jobs[i].fence.sequence==f.sequence) owned=true;
        if (!owned) return -EINVAL;
    }
    if (timeout_ms>100) timeout_ms=100;
    uint64_t start=s->host.now_us(s->host.ctx);
    /* Frozen clock/worker: bounded observations, timeout is not device loss. */
    for (unsigned i=0;i<1024;i++) {
        if (c->failure) return c->failure;
        if (c->ordinal_completed>=f.ordinal) return 0;
        if (!timeout_ms || s->host.now_us(s->host.ctx)-start>=(uint64_t)timeout_ms*1000) break;
        if (s->host.yield) s->host.yield(s->host.ctx);
    }
    return -ETIMEDOUT;
}
int render3d_readback(struct render3d_service *s, uint32_t p, uint32_t id, uint32_t h, void *out, size_t bytes)
{
    if (s->busy) return -EBUSY;
    struct render3d_context *c=context(s,p,id); struct render3d_resource *r=resource(c,h);
    if (!c || c->dying || !r || r->pending_free) return -ENOENT;
    if (c->failure) return c->failure;
    if (!out || bytes!=r->bytes) return -EINVAL;
    if (r->references) return -EAGAIN;
    /* A device-resident attachment is downloaded now, on demand. Otherwise
     * the shadow is current (backends without download synchronize it in
     * execute); a new resource's zero/texture shadow is its initial data. */
    if (r->stale) {
        s->busy=true;
        int e=sync_owned(s,c,r);
        s->busy=false;
        if (e) return e;
    }
    memcpy(out,r->shadow,bytes); return 0;
}
int render3d_upload(struct render3d_service *s, uint32_t p, uint32_t id,
    uint32_t h, const void *input, size_t bytes)
{
    if (s->busy) return -EBUSY;
    struct render3d_context *c=context(s,p,id); struct render3d_resource *r=resource(c,h);
    if (!c || c->dying || !r || r->pending_free) return -ENOENT;
    if (!s->admission || c->failure) return c->failure ? c->failure : -ENODEV;
    if (!input || bytes!=r->bytes || r->kind==R3D_TEXTURE) return -EINVAL;
    if (r->references) return -EAGAIN;
    if (deferred_from(c,h)) {
        s->busy=true;
        int e=settle(s,c,h);
        s->busy=false;
        if (e) return e;
    }
    r->front=R3D_FRONT_NONE;
    for (unsigned i=0;i<R3D_RESOURCES;i++)
        if (c->resources[i].copied_from==h) c->resources[i].copied_from=0;
    r->copied_from=0;
    memcpy(r->shadow,input,bytes); canonicalize_color(r); r->resident=false; r->stale=false; r->transferred=0; return 0;
}
/* Only the lease presenter calls this, after its authority/gamma/scale
 * checks. A retained linear shadow is not proof that its former tiled source
 * still has those pixels; the receipt is invalidated by writes/uploads. */
int render3d_scanout(struct render3d_service *s,uint32_t p,const struct ciuki_w32_render3d_args *a,
                     const struct fb_device *fb)
{
    if (!s || !a || !fb || !usable(s) || !s->backend->scanout) return -EOPNOTSUPP;
    if (s->busy) return -EBUSY;
    struct render3d_context *c=context(s,p,a->context);
    struct render3d_resource *linear=resource(c,a->resource);
    struct render3d_resource *source=linear ? resource(c,linear->copied_from) : 0;
    if (!c || c->dying || c->failure || !c->hardware || !linear || !source ||
        !linear->hardware || !linear->resident || linear->pending_free || linear->references ||
        !source->hardware || !source->resident || source->pending_free || source->references ||
        (linear->kind!=R3D_LINEAR_COLOR && linear->kind!=R3D_LINEAR565) ||
        (source->kind!=R3D_COLOR && source->kind!=R3D_COLOR565) ||
        source->width!=a->width || source->height!=a->height || linear->width!=source->width ||
        linear->height!=source->height || fb->generation!=s->generation || a->generation!=s->generation)
        return -EOPNOTSUPP;
    s->busy=true; source->references++; linear->references++;
    int e=s->backend->enter(s->device);
    if (!e) {
        e=s->backend->scanout(s->device,source,fb);
        int idle=s->backend->idle(s->device);
        if (!e) e=idle;
        /* fx-glperf2: the presented pixels of a deferred front are now the
         * screen's; its own copy is executed only if it is ever read. */
        if (!e && linear->front==R3D_FRONT_DEFERRED) linear->front=R3D_FRONT_SCANOUT;
        if (e && e!=-EOPNOTSUPP && (e!=-ETIMEDOUT || idle)) render3d_device_lost(s);
        s->backend->leave(s->device);
    } else if (e!=-EBUSY && e!=-EAGAIN) render3d_device_lost(s);
    if (!s->quarantined) { source->references--; linear->references--; }
    s->busy=false; collect(s,c);
    return e;
}
/* fx-glwindow: the windowed swap. Same ownership, receipt and generation
 * proof as the lease scanout; the windowed source can be smaller or larger
 * than the drawable after a resize, so every box is clipped to the source
 * placed at (x,y) and to the framebuffer (X.Org DRI1 publishes the window's
 * clipList already clipped to the screen; the copy never leaves either). */
int render3d_scanout_window(struct render3d_service *s,uint32_t p,const struct ciuki_w32_render3d_args *a,
                            const struct fb_device *fb,const struct render3d_window *w,unsigned *copied)
{
    if (copied) *copied=0;
    if (!s || !a || !fb || !w || !usable(s) || !s->backend->scanout_window || w->count>R3D_WINDOW_BOXES)
        return -EOPNOTSUPP;
    if (s->busy) return -EBUSY;
    struct render3d_context *c=context(s,p,a->context);
    struct render3d_resource *linear=resource(c,a->resource);
    struct render3d_resource *source=linear ? resource(c,linear->copied_from) : 0;
    if (!c || c->dying || c->failure || !c->hardware || !linear || !source ||
        !linear->hardware || !linear->resident || linear->pending_free || linear->references ||
        !source->hardware || !source->resident || source->pending_free || source->references ||
        (linear->kind!=R3D_LINEAR_COLOR && linear->kind!=R3D_LINEAR565) ||
        (source->kind!=R3D_COLOR && source->kind!=R3D_COLOR565) ||
        source->width!=a->width || source->height!=a->height || linear->width!=source->width ||
        linear->height!=source->height || fb->generation!=s->generation || a->generation!=s->generation)
        return -EOPNOTSUPP;
    struct render3d_window clip={.x=w->x,.y=w->y};
    int64_t sx2=(int64_t)w->x+source->width, sy2=(int64_t)w->y+source->height;
    for (unsigned i=0;i<w->count;i++) {
        int64_t x1=w->box[i].x1, y1=w->box[i].y1, x2=w->box[i].x2, y2=w->box[i].y2;
        if (x1<w->x) x1=w->x;
        if (y1<w->y) y1=w->y;
        if (x1<0) x1=0;
        if (y1<0) y1=0;
        if (x2>sx2) x2=sx2;
        if (y2>sy2) y2=sy2;
        if (x2>fb->width) x2=fb->width;
        if (y2>fb->height) y2=fb->height;
        if (x1>=x2 || y1>=y2) continue;
        clip.box[clip.count].x1=(int32_t)x1; clip.box[clip.count].y1=(int32_t)y1;
        clip.box[clip.count].x2=(int32_t)x2; clip.box[clip.count].y2=(int32_t)y2;
        clip.count++;
    }
    if (!clip.count) return 0;
    s->busy=true; source->references++; linear->references++;
    int e=s->backend->enter(s->device);
    if (!e) {
        e=s->backend->scanout_window(s->device,source,fb,&clip);
        int idle=s->backend->idle(s->device);
        if (!e) e=idle;
        if (e && e!=-EOPNOTSUPP && e!=-EINVAL && (e!=-ETIMEDOUT || idle)) render3d_device_lost(s);
        s->backend->leave(s->device);
    } else if (e!=-EBUSY && e!=-EAGAIN) render3d_device_lost(s);
    if (!s->quarantined) { source->references--; linear->references--; }
    s->busy=false; collect(s,c);
    if (!e && copied) *copied=clip.count;
    return e;
}
void render3d_process_exit(struct render3d_service *s, uint32_t p)
{
    for (unsigned i=0;i<R3D_CONTEXTS;i++) {
        struct render3d_context *c=&s->contexts[i]; if (!c->live || c->process!=p) continue;
        c->dying=true;
        if (c->resources) for (unsigned j=0;j<R3D_RESOURCES;j++) {
            c->resources[j].pending_free=true;
            if (s->hardware_retired) c->resources[j].references=0;
        }
        if (!s->busy) collect(s,c);
    }
}
/* fx-q3exit: render3d_close failed only because the service is quarantined
 * for the boot (render3d_device_lost, or a DRM reap whose close failed its
 * idle proof), with no job executing or queued and no DRM close or client
 * request at work in another thread. Its memory stays retained (an unproven writer is never
 * freed), but nothing of it can reach the engine any more: once the 2D owner
 * proves the engine idle, the 3D owner releases its own claims, so a mode set
 * (the desktop's return, the VESA fallback) never finds the framebuffer
 * held by a dead service. Linux v6.1.100 drm_lastclose always reaches
 * drm_client_dev_restore; X.Org savage SavageLeaveVT always writes the saved
 * mode back: a failed 3D teardown never keeps the console from its display. */
bool render3d_close_retained(const struct render3d_service *s,int error)
{
    return s && error==-EIO && s->quarantined && !s->busy && !s->queued &&
        !__atomic_load_n(&s->drm_exclusive,__ATOMIC_SEQ_CST) && !__atomic_load_n(&s->drm_users,__ATOMIC_SEQ_CST);
}

int render3d_recovery_begin(struct render3d_service *s)
{
    if (!s || s->busy || s->hardware_retired || !render3d_drm_exclude(s)) return -EBUSY;
    if (__atomic_load_n(&s->drm_users,__ATOMIC_ACQUIRE)) {
        render3d_drm_unexclude(s); return -EBUSY;
    }
    if (!s->recovery_pending) s->recovery_admission=s->admission;
    s->recovery_pending=true;
    s->recovery_attempting=true;
    s->recovery_failed=false;
    s->admission=false;
    render3d_device_lost(s);
    /* Cancel queued requests with failed receipts. Their references remain
     * retained until the physical completion certificate, exactly like the
     * references of the request that detected the original hang. */
    for (unsigned i=0;i<R3D_JOBS;i++) if (s->jobs[i].occupied) {
        struct render3d_job *j=&s->jobs[i];
        for (unsigned k=0;k<R3D_CONTEXTS;k++) {
            struct render3d_context *c=&s->contexts[k];
            if (!c->live || c->handle!=j->context) continue;
            if (!c->recovery_failed_first) c->recovery_failed_error=c->failure ? c->failure : -EIO;
            if (!c->recovery_failed_first || j->fence.ordinal<c->recovery_failed_first)
                c->recovery_failed_first=j->fence.ordinal;
            if (j->fence.ordinal>c->recovery_failed_last) c->recovery_failed_last=j->fence.ordinal;
            if (j->fence.ordinal>c->ordinal_completed) {
                c->ordinal_completed=j->fence.ordinal; c->completed=j->fence.sequence;
            }
            if (c->queued) c->queued--;
        }
        j->result=-EIO; j->occupied=false; j->complete=true;
        memset(s->ring[i],0,sizeof(s->ring[i]));
    }
    s->queued=0;
    /* Reserve the receipt history before device reinitialization. It grows
     * with actual failures and is released with the original context; no
     * fixed retry count can turn a failed receipt into success. */
    for (unsigned i=0;i<R3D_CONTEXTS;i++) {
        struct render3d_context *c=&s->contexts[i];
        if (!c->live || !c->recovery_failed_first) continue;
        struct render3d_failed_receipt *r=c->recovery_receipts;
        while (r && r->first!=c->recovery_failed_first) r=r->next;
        if (!r) {
            r=allocate(s,sizeof(*r));
            if (!r) { s->recovery_failed=true;s->recovery_attempting=false;render3d_drm_unexclude(s); return -ENOMEM; }
            *r=(struct render3d_failed_receipt){.next=c->recovery_receipts,
                .first=c->recovery_failed_first,.result=c->recovery_failed_error};
            c->recovery_receipts=r;
        }
        r->last=c->recovery_failed_last;
    }
    return 0;
}
int render3d_recovery_end(struct render3d_service *s,bool certified)
{
    if (!s || !s->recovery_pending || !s->drm_exclusive || s->drm_users || s->busy || s->queued)
        return -EBUSY;
    if (certified) {
        for (unsigned i=0;i<R3D_CONTEXTS;i++) {
            struct render3d_context *c=&s->contexts[i];
            if (!c->live) continue;
            if (c->failure==-EIO || c->failure==-ETIMEDOUT) c->failure=0;
            c->recovery_failed_first=c->recovery_failed_last=0;
            c->recovery_failed_error=0;
            if (c->resources) for (unsigned k=0;k<R3D_RESOURCES;k++)
                c->resources[k].references=0;
        }
        s->quarantined=s->faulted=s->close_refused=false;
        s->admission=s->recovery_admission;
        s->recovery_pending=false;
    }
    s->recovery_failed=!certified;
    s->recovery_attempting=false;
    render3d_drm_unexclude(s);
    return 0;
}
/* fx-q3exit round 2 (lead decision 2026-11-23 11:16 item 3): the stop's
 * close ended the DRM client (s->drm is gone) and only the quarantine of a
 * close the driver had refused earlier (the reap's, its idle proof failed
 * then: an event still pending, an engine still busy) stands, with no
 * device fault and no failed poll recorded. The owner adds the 2D idle proof
 * and the absence of any hardware fault before calling
 * render3d_close_requalified. */
bool render3d_close_refused_only(const struct render3d_service *s,int error)
{
    return render3d_close_retained(s,error) && s->close_refused && !s->faulted && drm_none(s);
}
static int close_excluded(struct render3d_service *);
/* The quarantine lifted, a normal close: the hardware contexts and
 * resources the quarantined close kept are collected, the backend detached.
 * 0, or render3d_close's error (a request that raced in: transient).
 * fx-q3exit round 3: lifted under the DRM lifetime exclusion, so another
 * holder (-EBUSY) never sees the service lifted but not closed. */
int render3d_close_requalified(struct render3d_service *s)
{
    if (!render3d_drm_exclude(s)) return -EBUSY;
    s->quarantined=false; s->close_refused=false;
    int e=close_excluded(s);
    render3d_drm_unexclude(s);
    return e;
}
int render3d_reset_retire(struct render3d_service *s)
{
    if (!s || !s->quarantined || !s->faulted || s->admission || s->busy) return -EINVAL;
    if (!render3d_drm_exclude(s)) return -EBUSY;
    if (__atomic_load_n(&s->drm_users,__ATOMIC_SEQ_CST)) { render3d_drm_unexclude(s); return -EBUSY; }
    /* Cancel even software jobs: an old request must not execute while
     * the owner's heap is being retired. Complete its fence with loss. */
    for (unsigned i=0;i<R3D_JOBS;i++) if (s->jobs[i].occupied) {
        struct render3d_job *j=&s->jobs[i];
        for (unsigned k=0;k<R3D_CONTEXTS;k++) {
            struct render3d_context *c=&s->contexts[k];
            if (!c->live || c->handle!=j->context) continue;
            c->failure=-EIO;
            if (j->fence.sequence>c->completed) c->completed=j->fence.sequence;
            if (j->fence.ordinal>c->ordinal_completed) c->ordinal_completed=j->fence.ordinal;
            if (c->queued) c->queued--;
        }
        j->result=-EIO; j->occupied=false; j->complete=true;
        memset(s->ring[i],0,sizeof(s->ring[i]));
    }
    s->queued=0; s->head=0;
    int error=s->drm && drm_close_excluded ? drm_close_excluded(s) : s->drm ? -EOPNOTSUPP : 0;
    if (!error) {
        if (render3d_service_revoked) render3d_service_revoked(s);
        bool hardware=false;
        for (unsigned i=0;i<R3D_CONTEXTS;i++) {
            struct render3d_context *c=&s->contexts[i];
            if (c->live && c->hardware) hardware=true;
            if (c->resources) for (unsigned k=0;k<R3D_RESOURCES;k++) {
                struct render3d_resource *r=&c->resources[k];
                release(s,r->shadow,r->bytes);
            }
            release(s,c->resources,R3D_RESOURCES*sizeof(*c->resources));
            memset(c,0,sizeof(*c));
        }
        if (hardware && s->backend && s->backend->unreserve) s->backend->unreserve(s->device);
        if (s->backend && s->backend->detach) s->backend->detach(s,s->device);
        s->backend=0; s->device=0; s->heap_first=s->heap_end=s->texture_first=0;
        s->allocation_checkpoint=0; s->flip_lease=s->window_open=false;
        s->keep_rows=0; s->quarantined=s->faulted=s->close_refused=false;
    }
    render3d_drm_unexclude(s);
    return error;
}
/* fx-q3exit round 3 (lead decision 2026-11-23 12:14, review finding 2): the
 * teardown holds the DRM lifetime exclusion from the client's close to the
 * backend's detach, also when no client is open. An OPEN in flight holds it
 * from before its reserve to its publication or rollback, while s->drm is
 * still null: before, this close skipped the DRM step on the null client,
 * closed the admission and detached (the owner released its claims), and
 * the OPEN resumed against the retired heap and published its client into
 * the closed service. Now the close is refused (-EBUSY, transient: the mode
 * set's retry) while an OPEN runs, and an OPEN after it re-checks the
 * admission under the exclusion and is refused. Linux v6.1 drm_open and
 * drm_release (drm_file.c) both take drm_global_mutex for a legacy driver,
 * and the device's last close (drm_lastclose) runs under it. */
int render3d_close(struct render3d_service *s)
{
    if (s->recovery_attempting) return -EBUSY;
    if (!render3d_drm_exclude(s)) return -EBUSY;
    int e=close_excluded(s);
    render3d_drm_unexclude(s);
    return e;
}
static int close_excluded(struct render3d_service *s)
{
    if(!drm_none(s) && drm_close_excluded) { int e=drm_close_excluded(s); if(e) return e; }
    s->admission=false; /* synchronous close, no later enqueue */
    if (s->busy) return -EBUSY;
    /* Pending offscreen jobs are cancelled; an executing hook is synchronous
     * and must have returned with idle proof before this worker can close. */
    for (unsigned i=0;i<R3D_CONTEXTS;i++) if (s->contexts[i].live) {
        struct render3d_context *c=&s->contexts[i];
        c->dying=true;
        /* A cancelled last job can collect the whole context. Mark shadows
         * before draining so that collection cannot discard their pointers. */
        if (c->resources) for (unsigned j=0;j<R3D_RESOURCES;j++) {
            c->resources[j].pending_free=true;
            if (s->hardware_retired) c->resources[j].references=0;
        }
    }
    for (unsigned i=0;s->queued && i<R3D_JOBS*R3D_JOBS;i++) (void)render3d_step(s);
    if (s->queued) return -EIO;
    for (unsigned i=0;i<R3D_CONTEXTS;i++) if (s->contexts[i].live) {
        struct render3d_context *c=&s->contexts[i];
        collect(s,c);
    }
    if (!s->quarantined && s->backend && s->backend->detach) s->backend->detach(s,s->device);
    return s->quarantined && !s->hardware_retired ? -EIO : 0;
}
