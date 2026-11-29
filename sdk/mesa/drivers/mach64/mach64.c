/* SPDX-License-Identifier: MIT
 * Static DRI1 screen/context and copied-buffer personality for the complete
 * Mesa 7.11.2 mach64 driver. GL state, texture packing, TNL and the
 * register-stream vertex emission remain in the upstream driver; this file
 * plays the X server's part (xf86-video-mach64 6.9.6 atidri.c: ATIDRIRec,
 * SAREA, register map) and copies each Linux ioctl record into the private
 * wire (wire.h). */
#include "driver.h"
#include "dri_platform.h"
#include "dri_util.h"
#include "mach64_context.h"
#include "mach64_dri.h"
#include "mach64_tex.h"
#include "wire.h"
#include "glapi/glapi.h"
#include "main/context.h"
#include "main/hash.h"
#include "main/simple_list.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>
extern const struct __DriverAPIRec driDriverAPI;
/* Mesa addresses the private SAREA as pSAREA + sizeof(drm_sarea_t)
 * (mach64_context.c); the DDX's register map is one page (atidri.c
 * ATIDRIMapInit regsSize = getpagesize()). */
struct area { unsigned refs; drm_sarea_t common; drm_mach64_sarea_t driver; uint32_t registers[4096/4]; };
_Static_assert(offsetof(struct area,driver)-offsetof(struct area,common)==sizeof(drm_sarea_t),"Mesa SAREA layout");
struct context {
    struct cm_display display;
    struct cm_dri_device platform;
    __DRIscreen screen;
    __DRIcontext context;
    __DRIdrawable drawable;
    ATIDRIRec device;
    struct area *area;
    drm_clip_rect_t clip;
    const __DRIconfig **configs;
    unsigned stamp,slot;
    int screen_live,context_live,drawable_live;
    drmBufMap buffers;
    union {
        struct cm_mach64_wire alignment;
        unsigned char bytes[sizeof(struct cm_mach64_wire)+CM_MACH64_BUFFER_BYTES];
    } wire;
    struct cm_cost cost;
};
static struct context *slots[16];
static struct context *by_fd(int fd) {
    for(unsigned i=0;i<16;i++) if(slots[i] && slots[i]->screen.fd==fd) return slots[i];
    return NULL;
}
int cm_mach64_map(int fd,drm_handle_t handle,drmSize size,drmAddressPtr out) {
    struct context *c=by_fd(fd);
    if(!c || handle!=1 || size!=sizeof(c->area->registers) || !out) return -EINVAL;
    *out=c->area->registers;return 0;
}
/* mach64_drm.h MACH64_DATATYPE_* texel bytes (the module's blit formats). */
static unsigned texel_bytes(int format) {
    switch(format) {
    case 6:return 4;
    case 3:case 4:case 11:case 12:case 15:return 2;
    case 2:case 7:case 9:return 1;
    default:return 0;
    }
}
static int command(void *opaque,unsigned cmd,void *data,size_t bytes) {
    struct context *c=opaque;
    /* fx-d3dsav round 7: a capability context (cm_display.read_only,
     * sdk/mesa/device.c cm_device_probe; WineD3D's adapter probe) has no DRM
     * client, and opengl32 refuses its rendering and copy commands, so it
     * never queues DMA work. Upstream Mesa 7.11.2 still flushes on every
     * release and glFlush (mach64_dd.c mach64DDFlush -> mach64_ioctl.c
     * mach64FlushDMALocked: DRM_MACH64_FLUSH) and waits on glFinish
     * (mach64DDFinish -> mach64WaitForIdleLocked: DRM_MACH64_IDLE), and
     * exit(-1)s on any error. For the lock holder the Linux module answers
     * both from its descriptor ring (mach64_dma.c mach64_dma_flush ->
     * mach64_do_dma_flush, mach64_dma_idle -> mach64_do_dma_idle, both
     * mach64_ring_idle): 0 at once when the ring holds no work. That is the
     * answer for a context with nothing queued, so it is given here without
     * reaching the device, as the Unichrome (DRM_VIA_FLUSH) and Savage
     * (retirement events) capability clones do. Every other ioctl stays
     * refused. Upstream files are unchanged. */
    if(c->display.read_only) {
        if((cmd==DRM_MACH64_FLUSH || cmd==DRM_MACH64_IDLE) && !bytes) return 0;
        if(cmd!=DRM_MACH64_GETPARAM) return -EACCES;
    }
    if(c->cost.error) return c->cost.error;
    if(cmd==DRM_MACH64_GETPARAM) {
        if(bytes!=sizeof(drm_mach64_getparam_t) || !data) return -EINVAL;
        drm_mach64_getparam_t *g=data;
        if(!g->value) return -EINVAL;
        /* No vblank/IRQ extension is exposed (the module installs none). */
        if(g->param==MACH64_PARAM_IRQ_NR) { *(int *)g->value=0;return 0; }
        if(g->param!=MACH64_PARAM_FRAMES_QUEUED) return -EINVAL;
    }
    unsigned char *storage=c->wire.bytes;
    struct cm_mach64_wire *w=(void *)storage;
    memset(w,0,sizeof(*w));w->version=CM_MACH64_WIRE_VERSION;w->state=c->area->driver;
    const void *source=NULL;unsigned payload=0;
    switch(cmd) {
    case DRM_MACH64_VERTEX: {
        if(bytes!=sizeof(drm_mach64_vertex_t) || !data) return -EINVAL;
        const drm_mach64_vertex_t *v=data;
        if(v->prim<0 || v->used>CM_MACH64_BUFFER_BYTES || (v->used&3u) || (v->used && !v->buf)) return -EINVAL;
        w->argument[0]=(uint32_t)v->prim;w->argument[1]=(uint32_t)v->used;w->argument[2]=v->discard?1u:0u;
        source=v->buf;payload=(unsigned)v->used;break;
    }
    case DRM_MACH64_BLIT: {
        if(bytes!=sizeof(drm_mach64_blit_t) || !data) return -EINVAL;
        const drm_mach64_blit_t *b=data;
        unsigned bpp=texel_bytes(b->format);
        uint64_t n=(uint64_t)b->width*b->height*bpp;
        if(!bpp || !b->buf || b->pitch<=0 || b->offset<0 || !n || n>CM_MACH64_BUFFER_BYTES) return -EINVAL;
        w->argument[0]=(uint32_t)b->pitch;w->argument[1]=(uint32_t)b->offset;w->argument[2]=(uint32_t)b->format;
        w->argument[3]=b->x;w->argument[4]=b->y;w->argument[5]=b->width;w->argument[6]=b->height;
        source=b->buf;payload=(unsigned)n;break;
    }
    case DRM_MACH64_CLEAR: {
        if(bytes!=sizeof(drm_mach64_clear_t) || !data) return -EINVAL;
        const drm_mach64_clear_t *k=data;
        w->argument[0]=k->flags;w->argument[1]=(uint32_t)k->x;w->argument[2]=(uint32_t)k->y;
        w->argument[3]=(uint32_t)k->w;w->argument[4]=(uint32_t)k->h;
        w->argument[5]=k->clear_color;w->argument[6]=k->clear_depth;break;
    }
    case DRM_MACH64_GETPARAM:
        w->argument[0]=((drm_mach64_getparam_t *)data)->param;break;
    case DRM_MACH64_SWAP:case DRM_MACH64_IDLE:case DRM_MACH64_FLUSH:case DRM_MACH64_RESET:
        if(bytes) return -EINVAL;
        break;
    default:return -ENOTSUP;
    }
    if(payload) memcpy(storage+sizeof(*w),source,payload);
    w->payload_bytes=payload;
    int e=c->display.ioctl(c->display.opaque,cmd,w,sizeof(*w)+payload);
    if(e) { c->cost.error=e;return e; }
    if(cmd==DRM_MACH64_GETPARAM) *(int *)((drm_mach64_getparam_t *)data)->value=(int)w->argument[7];
    /* The module consumed the clip list and the dirty flags it emitted
     * (mach64_dma_dispatch_vertex/_clear/_swap/_blit); in MMIO mode it
     * never queues frames. */
    c->area->driver.nbox=0;c->area->driver.frames_queued=0;c->area->driver.ctx_owner=0;
    if(cmd==DRM_MACH64_VERTEX) c->area->driver.dirty&=~MACH64_UPLOAD_CLIPRECTS;
    c->cost.submissions++;c->cost.command_bytes+=sizeof(*w);
    if(cmd==DRM_MACH64_VERTEX) { c->cost.vertex_bytes+=payload;if(payload)c->cost.draws++; }
    if(cmd==DRM_MACH64_BLIT) c->cost.upload_bytes+=payload;
    return 0;
}
static void destroy(void *opaque);
static int make_current(void *opaque) {
    struct context *c=opaque;
    if(!c) return _mesa_make_current(NULL,NULL,NULL);
    if(_mesa_get_current_context()==((mach64ContextPtr)c->context.driverPrivate)->glCtx) return 1;
    c->context.driDrawablePriv=&c->drawable;c->context.driReadablePriv=&c->drawable;
    return driDriverAPI.MakeCurrent(&c->context,&c->drawable,&c->drawable);
}
/* The DDX's local texture granularity: atiscreen.c ATIMinBits((size-1)/64),
 * at least MACH64_LOG_TEX_GRANULARITY. */
static int granularity(uint32_t bytes) {
    uint32_t regions=bytes?(bytes-1u)/MACH64_NR_TEX_REGIONS:0;int l=0;
    while(l<32 && regions>>l) l++;
    return l<MACH64_LOG_TEX_GRANULARITY?MACH64_LOG_TEX_GRANULARITY:l;
}
static void *create(const struct cm_display *d,void *sharing) {
    struct context *share=sharing;
    /* Mach64 has one 16-bit depth buffer format (atidri.c depth_bpp = 16)
     * and no hardware stencil; ARGB8888 screens carry destination alpha. */
    if(!d || !d->ioctl || !d->framebuffer || !d->width || !d->height ||
       d->width>2048 || d->height>2048 || (d->color_bits!=16 && d->color_bits!=32) ||
       d->depth_bits!=16 || d->stencil_bits || (d->alpha_bits && (d->alpha_bits!=8 || d->color_bits!=32)) ||
       d->color_pitch%(d->color_bits/8) || d->depth_pitch%2 ||
       d->color_pitch/(d->color_bits/8)!=d->depth_pitch/2 || (d->color_pitch/(d->color_bits/8))%8 ||
       d->texture>d->framebuffer_bytes || d->texture_bytes>d->framebuffer_bytes-d->texture) return NULL;
    unsigned slot;for(slot=0;slot<16 && slots[slot];slot++) {}
    if(slot==16) return NULL;
    struct context *c=calloc(1,sizeof(*c));if(!c) return NULL;
    c->screen.fd=-1;c->display=*d;c->slot=slot;
    for(unsigned i=0;i<16;i++) if(slots[i] && slots[i]->display.framebuffer==d->framebuffer) { c->area=slots[i]->area;break; }
    if(!c->area) c->area=calloc(1,sizeof(*c->area));
    if(!c->area) { free(c);return NULL; }
    c->area->refs++;slots[slot]=c;
    c->buffers=(drmBufMap){.count=0,.list=NULL};
    unsigned cpp=d->color_bits/8,pitch=d->color_pitch/cpp;
    c->device=(ATIDRIRec){.chipset=(int)d->chipset,.width=(int)d->width,.height=(int)d->height,
        .mem=(int)d->framebuffer_bytes,.cpp=(int)cpp,.IsPCI=1,.AGPMode=0,
        .frontOffset=d->front,.frontPitch=pitch,.backOffset=d->back,.backPitch=pitch,
        .depthOffset=d->depth,.depthPitch=pitch,
        .textureOffset=d->texture,.textureSize=d->texture_bytes,.logTextureGranularity=granularity(d->texture_bytes),
        .regs=1,.regsSize=sizeof(c->area->registers)};
    /* mach64InitScreen requires DDX 6.4, DRI 4.0 and DRM 2.0. */
    c->screen.DriverAPI=driDriverAPI;c->screen.ddx_version=(__DRIversion){6,4,0};
    c->screen.dri_version=(__DRIversion){4,0,0};c->screen.drm_version=(__DRIversion){2,0,0};
    c->platform=(struct cm_dri_device){.display=&c->display,.private=c,.command=command,
        .lock=&c->area->common.lock.lock,.major=2,.minor=0,.patch=0,.buffers=&c->buffers};
    c->screen.fd=cm_dri_open(&c->platform);if(c->screen.fd<0) goto fail;
    c->screen.pSAREA=&c->area->common;c->screen.pDevPriv=&c->device;c->screen.devPrivSize=sizeof(c->device);
    c->screen.pFB=d->framebuffer;c->screen.fbSize=d->framebuffer_bytes;c->screen.fbWidth=d->width;
    c->screen.fbHeight=d->height;c->screen.fbStride=d->color_pitch;c->screen.fbBPP=d->color_bits;
    c->configs=driDriverAPI.InitScreen(&c->screen);if(!c->configs) goto fail;c->screen_live=1;
    struct gl_config visual={.rgbMode=GL_TRUE,.doubleBufferMode=d->double_buffer?GL_TRUE:GL_FALSE,
        .redBits=d->color_bits==16?5:8,.greenBits=d->color_bits==16?6:8,.blueBits=d->color_bits==16?5:8,
        .alphaBits=d->alpha_bits,.rgbBits=d->color_bits,.depthBits=16,.haveDepthBuffer=GL_TRUE};
    c->context.driScreenPriv=&c->screen;c->context.hHWContext=slot+1;
    if(!driDriverAPI.CreateContext(API_OPENGL,&visual,&c->context,share?share->context.driverPrivate:NULL)) goto fail;
    c->context_live=1;c->stamp=1;c->clip=(drm_clip_rect_t){0,0,d->width,d->height};
    c->drawable=(__DRIdrawable){.driScreenPriv=&c->screen,.driContextPriv=&c->context,.w=d->width,.h=d->height,
        .pStamp=&c->stamp,.lastStamp=1,.numClipRects=1,.pClipRects=&c->clip,
        .numBackClipRects=1,.pBackClipRects=&c->clip,.swap_interval=0};
    if(!driDriverAPI.CreateBuffer(&c->screen,&c->drawable,&visual,GL_FALSE)) goto fail;
    c->drawable_live=1;if(!make_current(c)) goto fail;
    _mesa_check_init_viewport(((mach64ContextPtr)c->context.driverPrivate)->glCtx,d->width,d->height);
    return c;
fail:destroy(c);return NULL;
}
/* Mesa 7.11.2 mach64CreateContext creates its texture heaps per context, but
 * mach64DestroyContext (mach64_context.c) releases them only when
 * Shared->RefCount==1, the same defect as r128 (sdk/mesa/drivers/r128/r128.c,
 * docs/validation/fx-mesar128.md): a context leaving a live share group
 * would lose its heap, placeholders and memory blocks while shared texture
 * objects keep pointing at them. Retire them while the closing context's
 * callbacks are alive: resident GL objects are swapped out (their images
 * stay in the share group and upload again on next use), placeholders are
 * destroyed, swapped objects move to a surviving context's list and peers
 * revalidate texture state. Upstream files are unchanged. */
static void retire_shared_heaps(struct context *c) {
    mach64ContextPtr closing=c->context.driverPrivate;
    struct gl_shared_state *group=closing->glCtx->Shared;
    if(group->RefCount<2) return;
    mach64ContextPtr survivor=NULL;
    for(unsigned i=0;i<16 && !survivor;i++) if(slots[i] && slots[i]!=c && slots[i]->context_live) {
        mach64ContextPtr peer=slots[i]->context.driverPrivate;
        if(peer->glCtx->Shared==group) survivor=peer;
    }
    if(!survivor) return;
    struct gl_context *current=_mesa_get_current_context();
    if(current && current->Shared==group) current->Driver.Flush(current);
    for(int h=closing->firstTexHeap;h<closing->lastTexHeap;h++) {
        driTexHeap *heap=closing->texture_heaps[h];
        if(!heap) continue;
        while(!is_empty_list(&heap->texture_objects)) {
            driTextureObject *t=heap->texture_objects.next;
            if(!t->tObj) { driDestroyTextureObject(t);continue; }
            driSwapOutTextureObject(t);
            if(heap->texture_objects.next==t) move_to_tail(&closing->swapped,t);
        }
    }
    for(unsigned i=0;i<16;i++) if(slots[i] && slots[i]->context_live) {
        mach64ContextPtr member=slots[i]->context.driverPrivate;
        if(member->glCtx->Shared!=group) continue;
        for(unsigned u=0;u<2;u++) if(member->CurrentTexObj[u]) {
            member->CurrentTexObj[u]->base.bound&=~(1u<<u);member->CurrentTexObj[u]=NULL;
        }
        if(member!=closing) member->new_state|=MACH64_NEW_TEXTURE;
    }
    while(!is_empty_list(&closing->swapped)) {
        driTextureObject *t=closing->swapped.next;
        move_to_tail(&survivor->swapped,t);
    }
    for(int h=closing->firstTexHeap;h<closing->lastTexHeap;h++) {
        driDestroyTextureHeap(closing->texture_heaps[h]);closing->texture_heaps[h]=NULL;
    }
}
/* Mesa 7.11.2 mach64DestroyContext and mach64DestroyScreen never release
 * the option cache/info that mach64CreateContext (driParseConfigFiles) and
 * mach64CreateScreen (driParseOptionInfo) allocate, unlike r128
 * (r128_context.c, r128_screen.c); LeakSanitizer reports them. The adapter
 * releases them just before the upstream destructors run. */
static void destroy(void *opaque) {
    struct context *c=opaque;if(!c) return;
    if(c->context_live) {
        mach64ContextPtr mmesa=c->context.driverPrivate;
        if(_mesa_get_current_context()==mmesa->glCtx) _mesa_make_current(NULL,NULL,NULL);
        if(c->drawable_live) driDriverAPI.DestroyBuffer(&c->drawable);
        retire_shared_heaps(c);
        driDestroyOptionCache(&mmesa->optionCache);
        driDriverAPI.DestroyContext(&c->context);
    }
    if(c->screen_live) {
        driDestroyOptionInfo(&((mach64ScreenPtr)c->screen.private)->optionCache);
        driDriverAPI.DestroyScreen(&c->screen);
    }
    if(c->configs) { for(unsigned i=0;c->configs[i];i++) free((void *)c->configs[i]);free(c->configs); }
    cm_dri_close(c->screen.fd);slots[c->slot]=NULL;if(!--c->area->refs) free(c->area);free(c);
}
static int finish(void *opaque) {
    struct context *c=opaque;if(!c || !make_current(c)) return -EINVAL;
    _mesa_Finish();return c->cost.error;
}
static int swap(void *opaque) {
    struct context *c=opaque;if(!c || !make_current(c)) return -EINVAL;
    driDriverAPI.SwapBuffers(&c->drawable);return c->cost.error;
}
static void cost(void *opaque,struct cm_cost *out) {
    struct context *c=opaque;*out=c->cost;out->fallback_mask=((mach64ContextPtr)c->context.driverPrivate)->Fallback;
}
void cm_mach64_span_access(int fd,int write) {
    struct context *c=by_fd(fd);if(!c || c->cost.error) return;
    if(!write) c->cost.software_spans++;
    if(c->display.span) {
        int e=c->display.span(c->display.opaque,write);
        if(e)c->cost.error=e;
    }
}
/* Copied linear aliases of the private attachments (sdk/mesa/device.c
 * spans): plane 0 front, 1 back, 2 the 16-bit depth buffer. */
void *cm_mach64_span_pointer(int fd,unsigned offset,unsigned x,unsigned y) {
    struct context *c=by_fd(fd);
    if(!c || x>=c->display.width || y>=c->display.height)return NULL;
    const struct cm_display *d=&c->display;
    unsigned plane=offset==d->front?0:offset==d->back?1:2;
    unsigned bpp=plane==2?2:d->color_bits/8;
    if(d->aperture) return d->aperture+plane*d->height*d->aperture_pitch+y*d->aperture_pitch+x*bpp;
    return d->framebuffer+offset+y*(plane==2?d->depth_pitch:d->color_pitch)+x*bpp;
}
static int share(void *a,void *b) {
    struct context *d=a,*s=b;
    struct gl_context *dst=((mach64ContextPtr)d->context.driverPrivate)->glCtx;
    struct gl_context *src=((mach64ContextPtr)s->context.driverPrivate)->glCtx;
    if(dst->Shared==src->Shared) return 1;
    if(dst->Shared->RefCount!=1 || _mesa_HashFirstEntry(dst->Shared->TexObjects) || _mesa_HashFirstEntry(dst->Shared->DisplayList)) return 0;
    return _mesa_share_state(dst,src);
}
extern int cm_mach64_wire_control(void *,cm_exchange,unsigned,void *,size_t);
/* No rebound (sdk/mesa/device.c cm_device_follow): Mach64 texture images
 * reach the card by the module's HOSTDATA blit (DRM_MACH64_BLIT), not through
 * display.upload, so the device cannot write them again on a new lease. */
const struct cm_driver cm_mach64_driver={CM_MACH64_DRIVER_ID,create,destroy,make_current,swap,finish,cost,cm_mach64_wire_control,share,65536,0,
    .window_present=1 /* fx-gpuhist round 24: the kernel's mesa_owner.c present_window */};
