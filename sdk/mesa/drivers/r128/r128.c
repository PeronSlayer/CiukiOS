/* SPDX-License-Identifier: MIT
 * Static DRI1 screen/context and copied-buffer personality. GL state, texture
 * packing, TNL and command generation remain in the complete upstream driver. */
#include "driver.h"
#include "dri_platform.h"
#include "dri_util.h"
#include "r128_context.h"
#include "r128_dri.h"
#include "r128_reg.h"
#include "wire.h"
#include "glapi/glapi.h"
#include "main/context.h"
#include "main/hash.h"
#include "main/simple_list.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>
extern const struct __DriverAPIRec driDriverAPI;
/* flipped (fx-legacydrm round 5): the device's module flipped at least once. */
struct area { unsigned refs,flipped; drm_sarea_t common; drm_r128_sarea_t driver; uint32_t registers[0x4000/4]; };
struct context {
    struct cm_display display;
    struct cm_dri_device platform;
    __DRIscreen screen;
    __DRIcontext context;
    __DRIdrawable drawable;
    R128DRIRec device;
    struct area *area;
    drm_clip_rect_t clip;
    const __DRIconfig **configs;
    unsigned stamp,slot;
    int screen_live,context_live,drawable_live,buffer_busy;
    drmBuf buffer;
    drmBufMap buffers;
    unsigned char vertices[CM_R128_BUFFER_BYTES];
    union {
        struct cm_r128_wire alignment;
        unsigned char bytes[sizeof(struct cm_r128_wire)+CM_R128_BUFFER_BYTES];
    } wire;
    struct cm_cost cost;
};
static struct context *slots[16];
static struct context *by_fd(int fd) {
    for(unsigned i=0;i<16;i++) if(slots[i] && slots[i]->screen.fd==fd) return slots[i];
    return NULL;
}
int cm_r128_map(int fd,drm_handle_t handle,drmSize size,drmAddressPtr out) {
    struct context *c=by_fd(fd);
    if(!c || handle!=1 || size!=sizeof(c->area->registers) || !out) return -EINVAL;
    *out=c->area->registers;return 0;
}
drmBufMapPtr cm_r128_map_buffers(int fd) { struct context *c=by_fd(fd);return c?&c->buffers:NULL; }
int cm_r128_unmap_buffers(drmBufMapPtr b) { (void)b;return 0; }
int cm_r128_dma(int fd,drmDMAReqPtr request) {
    struct context *c=by_fd(fd);
    if(!c || !request || request->send_count || request->request_count!=1 ||
       request->request_size!=CM_R128_BUFFER_BYTES || !request->request_list || !request->request_sizes)
        return -EINVAL;
    if(c->cost.error) return c->cost.error;
    if(c->buffer_busy) return -EBUSY;
    c->buffer_busy=1;request->request_list[0]=0;
    request->request_sizes[0]=CM_R128_BUFFER_BYTES;request->granted_count=1;return 0;
}
static int command(void *opaque,unsigned cmd,void *data,size_t bytes) {
    struct context *c=opaque;
    if(c->cost.error) return c->cost.error;
    unsigned char *storage=c->wire.bytes;
    struct cm_r128_wire *w=(void *)storage;
    if(cmd==DRM_R128_GETPARAM) {
        /* fx-legacydrm round 3: the kernel runs the original r128_getparam
         * (R128_PARAM_IRQ_NR: the line of the owner's installed interrupt,
         * 0 without one). Pointer-free: argument[0] carries the parameter,
         * the value returns in the frame word. A kernel that predates the
         * routing refuses the command (-EOPNOTSUPP): no interrupt, as the
         * local answer used to say. */
        if(bytes!=sizeof(drm_r128_getparam_t) || !data) return -EINVAL;
        drm_r128_getparam_t *g=data;
        if(!g->value) return -EINVAL;
        /* A capability context (cm_display.read_only, device.c
         * cm_device_probe) has no DRM client (the kernel answers EACCES) and
         * r128CreateScreen (r128_screen.c 118-131) fails on any error; it
         * renders and waits for nothing: the no-interrupt answer, locally. */
        if(c->display.read_only) {
            if(g->param!=R128_PARAM_IRQ_NR) return -EINVAL;
            *(int *)g->value=0;return 0;
        }
        memset(w,0,sizeof(*w));w->version=CM_R128_WIRE_VERSION;w->state=c->area->driver;
        w->argument[0]=(uint32_t)g->param;w->vertex_bytes=0;
        int e=c->display.ioctl(c->display.opaque,cmd,w,sizeof(*w));
        if(e==-EOPNOTSUPP && g->param==R128_PARAM_IRQ_NR) { *(int *)g->value=0;return 0; }
        if(!e) *(int *)g->value=(int)w->state.last_frame;
        return e;
    }
    memset(w,0,sizeof(*w));w->version=CM_R128_WIRE_VERSION;w->state=c->area->driver;
    unsigned payload=0;int discard=0;
    switch(cmd) {
    case DRM_R128_VERTEX: {
        if(bytes!=sizeof(drm_r128_vertex_t) || !data) return -EINVAL;
        const drm_r128_vertex_t *v=data;
        if(v->idx || v->count<0 || w->state.vertsize>16 ||
           (uint64_t)v->count*w->state.vertsize*4>CM_R128_BUFFER_BYTES) return -EINVAL;
        w->argument[0]=(uint32_t)v->prim;w->argument[1]=(uint32_t)v->count;
        w->argument[2]=(uint32_t)v->discard;discard=v->discard;
        payload=(unsigned)v->count*w->state.vertsize*4;break;
    }
    case DRM_R128_INDICES: {
        if(bytes!=sizeof(drm_r128_indices_t) || !data) return -EINVAL;
        const drm_r128_indices_t *i=data;
        if(i->idx || i->start<0 || i->end<i->start || i->end>CM_R128_BUFFER_BYTES) return -EINVAL;
        w->argument[0]=(uint32_t)i->prim;w->argument[1]=(uint32_t)i->start;
        w->argument[2]=(uint32_t)i->end;w->argument[3]=(uint32_t)i->discard;discard=i->discard;
        payload=CM_R128_BUFFER_BYTES;break;
    }
    case DRM_R128_BLIT: {
        if(bytes!=sizeof(drm_r128_blit_t) || !data) return -EINVAL;
        const drm_r128_blit_t *b=data;
        if(b->idx) return -EINVAL;
        w->argument[0]=(uint32_t)b->pitch;w->argument[1]=(uint32_t)b->offset;
        w->argument[2]=(uint32_t)b->format;w->argument[3]=b->x;w->argument[4]=b->y;
        w->argument[5]=b->width;w->argument[6]=b->height;
        payload=CM_R128_BUFFER_BYTES;discard=1;break;
    }
    case DRM_R128_CLEAR:
        if(bytes!=sizeof(drm_r128_clear_t) || !data) return -EINVAL;
        memcpy(w->argument,data,bytes);break;
    case DRM_R128_STIPPLE:
        if(bytes!=sizeof(drm_r128_stipple_t) || !data || !((drm_r128_stipple_t *)data)->mask) return -EINVAL;
        payload=128;memcpy(storage+sizeof(*w),((drm_r128_stipple_t *)data)->mask,payload);break;
    case DRM_R128_SWAP:case DRM_R128_CCE_IDLE:
        if(bytes) return -EINVAL;break;
    /* fx-legacydrm round 5 (L.10): r128PageFlip's drmCommandNone, on a
     * device the kernel laid out for flipping only. */
    case DRM_R128_FLIP:
        if(bytes || !c->display.page_flip) return -EINVAL;break;
    default:return -ENOTSUP;
    }
    if((cmd==DRM_R128_VERTEX || cmd==DRM_R128_INDICES || cmd==DRM_R128_BLIT) && payload) {
        if(!c->buffer_busy) return -EINVAL;
        memcpy(storage+sizeof(*w),c->vertices,payload);
    }
    w->vertex_bytes=payload;
    /* Linux can reuse cached clip state when SAREA nbox is zero. Each copied
     * submission instead carries this private drawable's explicit full clip;
     * the driver's ordinary scissor registers still constrain application draws. */
    if((cmd==DRM_R128_VERTEX || cmd==DRM_R128_INDICES) && !w->state.nbox) {
        w->state.nbox=1;w->state.boxes[0]=c->clip;
    }
    int e=c->display.ioctl(c->display.opaque,cmd,w,sizeof(*w)+payload);
    if(e) { c->cost.error=e;return e; }
    /* fx-legacydrm round 4 (mesa-drm-port.md L.8.2): the reply's frame is
     * the SAREA last_frame (swaps dispatched); its second word is the frame
     * the hardware completed (the kernel's LAST_FRAME_REG read on the
     * asynchronous CCE), which r128WaitForFrameCompletion (r128_ioctl.c
     * 226-244) reads from this copied register page, as it reads MMIO
     * upstream. The kernel answers a SWAP only once at most
     * R128_MAX_OUTSTANDING swaps are pending, so that spin, which nothing
     * else updates the page during, always ends; a reply outside that bound
     * (a kernel before round 4 sent last_dispatch here) shows the dispatched
     * frame instead. */
    uint32_t dispatched=w->state.last_frame,completed=w->state.last_dispatch;
    if(dispatched-completed>2u) completed=dispatched;
    c->area->driver.last_frame=dispatched;
    c->area->registers[R128_LAST_FRAME_REG/4]=completed;
    c->area->driver.ctx_owner=0;
    /* fx-legacydrm round 5: the module's r128_cce_dispatch_flip sets
     * pfCurrentPage = current_page = 1 - current_page (its first FLIP runs
     * r128_do_init_pageflip, page 0, first): Mesa then flips its
     * renderbuffers from this SAREA word (r128PageFlip, driFlipRenderbuffers). */
    if(cmd==DRM_R128_FLIP) { c->area->driver.pfCurrentPage^=1;c->area->flipped=1; }
    c->cost.submissions++;c->cost.command_bytes+=sizeof(*w);c->cost.vertex_bytes+=payload;
    if(cmd==DRM_R128_VERTEX || cmd==DRM_R128_INDICES) c->cost.draws++;
    if(cmd==DRM_R128_BLIT) {
        unsigned fmt=w->argument[2],bpp=fmt==6?4:(fmt==8 || fmt==9)?1:2;
        c->cost.upload_bytes+=(uint64_t)w->argument[5]*w->argument[6]*bpp;
    }
    if(discard) c->buffer_busy=0;
    return 0;
}
int cm_r128_command_none(int fd,unsigned long cmd) {
    struct context *c=by_fd(fd);return c?command(c,(unsigned)cmd,NULL,0):-ENODEV;
}
static void destroy(void *opaque);
static int make_current(void *opaque) {
    struct context *c=opaque;
    if(!c) return _mesa_make_current(NULL,NULL,NULL);
    if(_mesa_get_current_context()==((r128ContextPtr)c->context.driverPrivate)->glCtx) return 1;
    c->context.driDrawablePriv=&c->drawable;c->context.driReadablePriv=&c->drawable;
    return driDriverAPI.MakeCurrent(&c->context,&c->drawable,&c->drawable);
}
static void *create(const struct cm_display *d,void *sharing) {
    struct context *share=sharing;
    if(!d || !d->ioctl || !d->framebuffer || !d->width || !d->height ||
       d->width>2048 || d->height>2048 || (d->color_bits!=16 && d->color_bits!=32) ||
       (d->depth_bits!=16 && d->depth_bits!=24) ||
       (d->alpha_bits && (d->alpha_bits!=8 || d->color_bits!=32)) ||
       (d->stencil_bits && (d->stencil_bits!=8 || d->depth_bits!=24)) ||
       d->color_pitch%(d->color_bits/8) || d->depth_pitch%(d->depth_bits==16?2:4) ||
       d->texture>d->framebuffer_bytes || d->texture_bytes>d->framebuffer_bytes-d->texture) return NULL;
    unsigned slot;for(slot=0;slot<16 && slots[slot];slot++) {}
    if(slot==16) return NULL;
    struct context *c=calloc(1,sizeof(*c));if(!c) return NULL;
    c->screen.fd=-1;c->display=*d;c->slot=slot;
    for(unsigned i=0;i<16;i++) if(slots[i] && slots[i]->display.framebuffer==d->framebuffer) { c->area=slots[i]->area;break; }
    if(!c->area) c->area=calloc(1,sizeof(*c->area));
    if(!c->area) { free(c);return NULL; }
    c->area->refs++;slots[slot]=c;
    c->buffer=(drmBuf){.idx=0,.total=CM_R128_BUFFER_BYTES,.address=c->vertices};
    c->buffers=(drmBufMap){.count=1,.list=&c->buffer};
    c->device=(R128DRIRec){.deviceID=d->chipset,.width=d->width,.height=d->height,
        .depth=d->color_bits==32?24:16,.bpp=d->color_bits,.IsPCI=1,
        .frontOffset=d->front,.frontPitch=d->color_pitch/(d->color_bits/8),
        .backOffset=d->back,.backPitch=d->color_pitch/(d->color_bits/8),
        .depthOffset=d->depth,.depthPitch=d->depth_pitch/(d->depth_bits==16?2:4),
        .textureOffset=d->texture,.textureSize=d->texture_bytes,.log2TexGran=16,
        .registerHandle=1,.registerSize=sizeof(c->area->registers),
        .sarea_priv_offset=offsetof(struct area,driver)-offsetof(struct area,common)};
    c->screen.DriverAPI=driDriverAPI;c->screen.ddx_version=(__DRIversion){4,0,0};
    c->screen.dri_version=(__DRIversion){4,0,0};c->screen.drm_version=(__DRIversion){2,5,0};
    c->platform=(struct cm_dri_device){.display=&c->display,.private=c,.command=command,
        .lock=&c->area->common.lock.lock,.major=2,.minor=5,.patch=0};
    c->screen.fd=cm_dri_open(&c->platform);if(c->screen.fd<0) goto fail;
    /* fx-legacydrm round 5 (L.10): R128EnablePageFlip (xf86-video-r128
     * 6.12.1 r128_dri.c) sets the SAREA's pfAllowPageFlip when the screen
     * flips; Mesa's r128UpdatePageFlipping (r128_lock.c 49-57) takes it at
     * the first hardware lock and r128SwapBuffers then calls r128PageFlip. */
    if(d->page_flip && d->double_buffer && !d->read_only) c->area->driver.pfAllowPageFlip=1;
    c->screen.pSAREA=&c->area->common;c->screen.pDevPriv=&c->device;c->screen.devPrivSize=sizeof(c->device);
    c->screen.pFB=d->framebuffer;c->screen.fbSize=d->framebuffer_bytes;c->screen.fbWidth=d->width;
    c->screen.fbHeight=d->height;c->screen.fbStride=d->color_pitch;c->screen.fbBPP=d->color_bits;
    c->configs=driDriverAPI.InitScreen(&c->screen);if(!c->configs) goto fail;c->screen_live=1;
    struct gl_config visual={.rgbMode=GL_TRUE,.doubleBufferMode=d->double_buffer?GL_TRUE:GL_FALSE,
        .redBits=d->color_bits==16?5:8,.greenBits=d->color_bits==16?6:8,.blueBits=d->color_bits==16?5:8,
        .alphaBits=d->alpha_bits,.rgbBits=d->color_bits,.depthBits=d->depth_bits,.stencilBits=d->stencil_bits,
        .haveDepthBuffer=GL_TRUE,.haveStencilBuffer=d->stencil_bits?GL_TRUE:GL_FALSE};
    c->context.driScreenPriv=&c->screen;c->context.hHWContext=slot+1;
    if(!driDriverAPI.CreateContext(API_OPENGL,&visual,&c->context,share?share->context.driverPrivate:NULL)) goto fail;
    c->context_live=1;c->stamp=1;c->clip=(drm_clip_rect_t){0,0,d->width,d->height};
    c->drawable=(__DRIdrawable){.driScreenPriv=&c->screen,.driContextPriv=&c->context,.w=d->width,.h=d->height,
        .pStamp=&c->stamp,.lastStamp=1,.numClipRects=1,.pClipRects=&c->clip,
        .numBackClipRects=1,.pBackClipRects=&c->clip,.swap_interval=0};
    if(!driDriverAPI.CreateBuffer(&c->screen,&c->drawable,&visual,GL_FALSE)) goto fail;
    c->drawable_live=1;if(!make_current(c)) goto fail;
    _mesa_check_init_viewport(((r128ContextPtr)c->context.driverPrivate)->glCtx,d->width,d->height);
    return c;
fail:destroy(c);return NULL;
}
/* Mesa 7.11.2 r128CreateContext creates texture heaps per context, but
 * r128DestroyContext (r128_context.c) destroys them only when
 * Shared->RefCount==1: a context that leaves a live share group loses its
 * heaps, placeholders and memory blocks (upstream leak found by
 * LeakSanitizer). Destroying them with driDestroyTextureHeap would clear the
 * shared objects' DriverData, which the r128 texture paths require. Retire
 * them while the closing context's callbacks are alive instead: resident GL
 * objects are swapped out (their images stay in the share group and upload
 * again on next use), placeholders are destroyed, swapped objects move to a
 * surviving context's list, and peers revalidate texture state. */
static void retire_shared_heaps(struct context *c) {
    r128ContextPtr closing=c->context.driverPrivate;
    struct gl_shared_state *group=closing->glCtx->Shared;
    if(group->RefCount<2) return; /* upstream releases the last context's heaps */
    r128ContextPtr survivor=NULL;
    for(unsigned i=0;i<16 && !survivor;i++) if(slots[i] && slots[i]!=c && slots[i]->context_live) {
        r128ContextPtr peer=slots[i]->context.driverPrivate;
        if(peer->glCtx->Shared==group) survivor=peer;
    }
    if(!survivor) return;
    struct gl_context *current=_mesa_get_current_context();
    if(current && current->Shared==group) current->Driver.Flush(current);
    for(unsigned h=0;h<closing->nr_heaps;h++) {
        driTexHeap *heap=closing->texture_heaps[h];
        if(!heap) continue;
        while(!is_empty_list(&heap->texture_objects)) {
            driTextureObject *t=heap->texture_objects.next;
            if(!t->tObj) { driDestroyTextureObject(t);continue; }
            driSwapOutTextureObject(t);
            if(heap->texture_objects.next==t) move_to_tail(&closing->swapped,t);
        }
    }
    /* A swapped-out object loses its memory block, so a later delete skips
     * r128DestroyTexObj and cannot clear CurrentTexObj. Unbind every unit
     * of the group (as r128DestroyTexObj would) and let r128UpdateTextureState
     * rebind and upload again on each peer's next validation. */
    for(unsigned i=0;i<16;i++) if(slots[i] && slots[i]->context_live) {
        r128ContextPtr member=slots[i]->context.driverPrivate;
        if(member->glCtx->Shared!=group) continue;
        for(unsigned u=0;u<2;u++) if(member->CurrentTexObj[u]) {
            member->CurrentTexObj[u]->base.bound&=~(1u<<u);member->CurrentTexObj[u]=NULL;
        }
        if(member!=closing) member->NewGLState|=_NEW_TEXTURE;
    }
    while(!is_empty_list(&closing->swapped)) {
        driTextureObject *t=closing->swapped.next;
        move_to_tail(&survivor->swapped,t);
    }
    for(unsigned h=0;h<closing->nr_heaps;h++) {
        driDestroyTextureHeap(closing->texture_heaps[h]);closing->texture_heaps[h]=NULL;
    }
}
static void destroy(void *opaque) {
    struct context *c=opaque;if(!c) return;
    if(c->context_live) {
        if(_mesa_get_current_context()==((r128ContextPtr)c->context.driverPrivate)->glCtx) _mesa_make_current(NULL,NULL,NULL);
        if(c->drawable_live) driDriverAPI.DestroyBuffer(&c->drawable);
        retire_shared_heaps(c);
        driDriverAPI.DestroyContext(&c->context);
    }
    if(c->screen_live) driDriverAPI.DestroyScreen(&c->screen);
    if(c->configs) { for(unsigned i=0;c->configs[i];i++) free((void *)c->configs[i]);free(c->configs); }
    cm_dri_close(c->screen.fd);slots[c->slot]=NULL;if(!--c->area->refs) free(c->area);free(c);
}
static int finish(void *opaque) {
    struct context *c=opaque;if(!c || !make_current(c)) return -EINVAL;
    _mesa_Finish();return c->cost.error;
}
static int wait_swap(void *opaque) {
    struct context *c=opaque;
    return cm_dri_wait_swap(&c->platform,&c->drawable);
}
static int swap_interval(void *opaque,int interval) {
    struct context *c=opaque;
    /* fx-legacydrm round 5: r128_context.c 348 keys vblank waits on the
     * screen's IRQ_NR (the kernel's r128_getparam answer). */
    if(!c || !c->screen_live) return -EINVAL;
    return cm_dri_swap_interval(&c->platform,&c->drawable,((r128ScreenPtr)c->screen.private)->irq,interval);
}
static int swap(void *opaque) {
    struct context *c=opaque;if(!c || !make_current(c)) return -EINVAL;
    c->platform.vblank_error=0;
    driDriverAPI.SwapBuffers(&c->drawable);return c->platform.vblank_error?c->platform.vblank_error:c->cost.error;
}
static int flipped(void *opaque) { struct context *c=opaque;return c && c->area->flipped; }
static void cost(void *opaque,struct cm_cost *out) {
    struct context *c=opaque;*out=c->cost;out->fallback_mask=((r128ContextPtr)c->context.driverPrivate)->Fallback;
}
void cm_r128_span_access(int fd,int write) {
    struct context *c=by_fd(fd);if(!c || c->cost.error) return;
    if(!write) c->cost.software_spans++;
    if(c->display.span) {
        int e=c->display.span(c->display.opaque,write);
        if(e)c->cost.error=e;
    }
}
void *cm_r128_span_pointer(int fd,unsigned offset,unsigned x,unsigned y) {
    struct context *c=by_fd(fd);
    if(!c || x>=c->display.width || y>=c->display.height)return NULL;
    const struct cm_display *d=&c->display;
    unsigned plane=offset==d->front?0:offset==d->back?1:2;
    unsigned bpp=plane==2?(d->depth_bits==16?2:4):d->color_bits/8;
    if(d->aperture) return d->aperture+plane*d->height*d->aperture_pitch+y*d->aperture_pitch+x*bpp;
    return d->framebuffer+offset+y*(plane==2?d->depth_pitch:d->color_pitch)+x*bpp;
}

static int share(void *a,void *b) {
    struct context *d=a,*s=b;
    struct gl_context *dst=((r128ContextPtr)d->context.driverPrivate)->glCtx;
    struct gl_context *src=((r128ContextPtr)s->context.driverPrivate)->glCtx;
    if(dst->Shared==src->Shared) return 1;
    if(dst->Shared->RefCount!=1 || _mesa_HashFirstEntry(dst->Shared->TexObjects) || _mesa_HashFirstEntry(dst->Shared->DisplayList)) return 0;
    return _mesa_share_state(dst,src);
}
extern int cm_r128_wire_control(void *,cm_exchange,unsigned,void *,size_t);
/* q3vid: no rebound (sdk/mesa/device.c cm_device_follow): Rage 128 texture images reach the card by the kernel blit (DRM_R128_TEXTURE), not through display.upload: the device cannot write them again on a new lease; a context keeps its lease, as before. */
const struct cm_driver cm_r128_driver={CM_R128_DRIVER_ID,create,destroy,make_current,swap,finish,cost,cm_r128_wire_control,share,65536,0, .swap_interval=swap_interval, .wait_swap=wait_swap, .flipped=flipped,
    .window_present=1 /* fx-gpuhist round 24: the kernel's rage128/mesa_owner.c present_window */};
