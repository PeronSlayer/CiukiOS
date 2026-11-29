/* SPDX-License-Identifier: MIT
 * Static DRI1 loader. The complete MGA driver still owns GL state,
 * transformation, clipping, tiling, texture LRU and command generation. */
#include "driver.h"
#include "dri_platform.h"
#include "dri_util.h"
#include "drirenderbuffer.h"
#include "mgacontext.h"
#include "mga_xmesa.h"
#include "mga_dri.h"
#include "mgaioctl.h"
#include "mga_wire.h"
#include <xf86drm.h>
#include "glapi/glapi.h"
#include "main/context.h"
#include "main/hash.h"
#include "main/simple_list.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#if defined(__CIUKIOS__) && !defined(__linux__) && !defined(CIUKI_MESA_PE)
#include <ciuki/runtime.h>
int cm_mga_yield(void) { (void)CU_CALL(YIELD,0,0,0,0,0,0);return 0; }
#else
#include <sched.h>
int cm_mga_yield(void) { return sched_yield(); }
#endif
extern const struct __DriverAPIRec cm_mga_DriverAPI;
#define driDriverAPI cm_mga_DriverAPI
struct cm_sarea { unsigned refs; drm_sarea_t common; drm_mga_sarea_t driver; };
struct mga_loader_context {
    struct cm_display display;
    struct cm_dri_device platform;
    __DRIscreen screen;
    __DRIcontext context;
    __DRIdrawable drawable;
    MGADRIRec device;
    drmBufMap buffers;
    drmBuf buffer[4];
    unsigned char vertices[4][CM_MGA_BUFFER_BYTES];
    unsigned occupied;
    struct cm_sarea *area;
    drm_clip_rect_t clip;
    const __DRIconfig **configs;
    unsigned stamp,slot;
    int screen_live,context_live,drawable_live;
    struct cm_cost cost;
    void (*draw_buffer)(struct gl_context *,GLenum);
};
static void mga_loader_destroy(struct mga_loader_context *);
static int mga_loader_make_current(struct mga_loader_context *);
/* WGL serializes entry. Native callers serialize creation and binding as
 * they do GL context ownership; fd slots never designate a host device. */
static struct mga_loader_context *slots[16];
static int64_t mga_clock;
static int get_ust(int64_t *ust) {
    struct timeval now;if(gettimeofday(&now,NULL)) { *ust=++mga_clock;return 0; }
    *ust=(int64_t)now.tv_sec*1000000+now.tv_usec;return 0;
}
static const __DRIsystemTimeExtension system_time={.base={__DRI_SYSTEM_TIME,1},.getUST=get_ust};
static struct mga_loader_context *by_fd(int fd) {
    for(unsigned i=0;i<16;i++) if(slots[i] && slots[i]->screen.fd==fd) return slots[i];
    return NULL;
}
static void mga_loader_draw_buffer(struct gl_context *ctx,GLenum mode) {
    mgaContextPtr m=MGA_CONTEXT(ctx);
    struct mga_loader_context *c=by_fd(m->driFd);
    if(!c) return;
    /* The retained callback selects setup.dstorg, but its cliprect helper
     * immediately restores drawOffset, which upstream initializes only once.
     * Bind that drawable address before calling the original state handler.
     * Flush pending vertices with their previous address first. */
    if(m->vertex_dma_buffer) mgaFlushVertices(m);
    if(ctx->DrawBuffer->_NumColorDrawBuffers==1) {
        unsigned buffer=ctx->DrawBuffer->_ColorDrawBufferIndexes[0];
        if(buffer==BUFFER_FRONT_LEFT) m->drawOffset=m->mgaScreen->frontOffset;
        else if(buffer==BUFFER_BACK_LEFT) m->drawOffset=m->mgaScreen->backOffset;
    }
    c->draw_buffer(ctx,mode);
}
static int mga_command(void *ctx,unsigned command,void *data,size_t size) {
    struct mga_loader_context *c=ctx;
    if(!c) return -ENODEV;
    if(command==0x10001 && size==sizeof(drmDMAReq)) {
        drmDMAReq *r=data;
        if(r->send_count || r->request_count!=1 || r->request_size>CM_MGA_BUFFER_BYTES || !r->request_list || !r->request_sizes) return -EINVAL;
        unsigned slot;for(slot=0;slot<4 && (c->occupied&(1u<<slot));slot++) {}
        if(slot==4) return -EBUSY;
        c->occupied|=1u<<slot;r->request_list[0]=(int)slot;r->request_sizes[0]=CM_MGA_BUFFER_BYTES;r->granted_count=1;return 0;
    }
    if(command==DRM_MGA_GETPARAM && size==sizeof(drm_mga_getparam_t)) {
        /* fx-legacydrm: the kernel runs the original mga_getparam (IRQ_NR is
         * the line of the owner's installed interrupt, 0 without one). The
         * copied protocol is pointer-free: {param, value} as two 32-bit
         * words, the value coming back in the reply. */
        drm_mga_getparam_t *p=data;if(!p->value) return -EINVAL;
        /* fx-legacydrm round 3: a capability context (cm_display.read_only,
         * device.c cm_device_probe) has no DRM client, so the kernel refuses
         * it (EACCES), and mgaInitDriver (mga_xmesa.c 210-225) fails the
         * screen on any GETPARAM error. It renders and waits for nothing:
         * answer as a module without an interrupt (IRQ_NR 0) and the
         * chipset, as this file did before the routing; likewise when the
         * kernel predates the routing (EOPNOTSUPP). */
        if(c->display.read_only) {
            if(p->param==MGA_PARAM_IRQ_NR) { *(int *)p->value=0;return 0; }
            if(p->param==MGA_PARAM_CARD_TYPE) { *(int *)p->value=(int)c->display.chipset;return 0; }
            return -EINVAL;
        }
        const size_t bytes=sizeof(struct cm_mga_wire)+8+sizeof(c->area->driver);
        unsigned char *wire=malloc(bytes);if(!wire) return -ENOMEM;
        struct cm_mga_wire header={8,sizeof(c->area->driver),0,0};
        uint32_t words[2]={(uint32_t)p->param,0};
        memcpy(wire,&header,sizeof(header));memcpy(wire+sizeof(header),words,sizeof(words));
        memcpy(wire+sizeof(header)+sizeof(words),&c->area->driver,sizeof(c->area->driver));
        int e=c->display.ioctl(c->display.opaque,command,wire,bytes);
        if(!e) { memcpy(words,wire+sizeof(header),sizeof(words));*(int *)p->value=(int)words[1]; }
        free(wire);
        if(e==-EOPNOTSUPP && p->param==MGA_PARAM_IRQ_NR) { *(int *)p->value=0;return 0; }
        if(e==-EOPNOTSUPP && p->param==MGA_PARAM_CARD_TYPE) { *(int *)p->value=(int)c->display.chipset;return 0; }
        return e;
    }
    if(c->cost.error) return c->cost.error;
    unsigned payload=0,index=0,discard=0;
    if(command==DRM_MGA_VERTEX && size==sizeof(drm_mga_vertex_t)) {
        const drm_mga_vertex_t *v=data;
        if(v->idx<0 || v->idx>=4 || v->used<0 || (unsigned)v->used>CM_MGA_BUFFER_BYTES) return -EINVAL;
        payload=(unsigned)v->used;index=(unsigned)v->idx;discard=(unsigned)v->discard;
    } else if(command==DRM_MGA_ILOAD && size==sizeof(drm_mga_iload_t)) {
        const drm_mga_iload_t *v=data;if(v->idx<0 || v->idx>=4 || v->length>CM_MGA_BUFFER_BYTES) return -EINVAL;
        payload=v->length;index=(unsigned)v->idx;discard=1;
    }
    /* Clear/swap may precede the first vertex batch. Linux restores the
     * context after these commands; publish the real upstream setup now
     * rather than sending a zero/unrelated SAREA restore state. */
    if(command==DRM_MGA_CLEAR || command==DRM_MGA_SWAP)
        mgaEmitHwStateLocked((mgaContextPtr)c->context.driverPrivate);
    size_t bytes=sizeof(struct cm_mga_wire)+size+sizeof(c->area->driver)+payload;
    unsigned char *wire=malloc(bytes);if(!wire) return -ENOMEM;
    struct cm_mga_wire header={(uint32_t)size,sizeof(c->area->driver),payload,0};
    memcpy(wire,&header,sizeof(header));
    if(size) memcpy(wire+sizeof(header),data,size);
    if(command==DRM_MGA_VERTEX || command==DRM_MGA_ILOAD) {
        unsigned zero=0;memcpy(wire+sizeof(header),&zero,4);
    }
    memcpy(wire+sizeof(header)+size,&c->area->driver,sizeof(c->area->driver));
    if(payload) memcpy(wire+sizeof(header)+size+sizeof(c->area->driver),c->vertices[index],payload);
    int e=c->display.ioctl(c->display.opaque,command,wire,bytes);
    if(!e) {
        if(size) memcpy(data,wire+sizeof(header),size);
        memcpy(&c->area->driver,wire+sizeof(header)+size,sizeof(c->area->driver));
        c->cost.submissions++;c->cost.command_bytes+=bytes-payload;c->cost.vertex_bytes+=payload;
        if(command==DRM_MGA_VERTEX && payload) c->cost.draws++;
        if(command==DRM_MGA_ILOAD) c->cost.upload_bytes+=payload;
    } else c->cost.error=e;
    if(discard) c->occupied&=~(1u<<index);
    free(wire);return e;
}
static struct mga_loader_context *mga_loader_create(const struct cm_display *d,struct mga_loader_context *share) {
    if (!d || !d->ioctl || !d->framebuffer || !d->aperture || !d->width || !d->height ||
        d->width>2048 || d->height>2048 || (d->color_bits!=16 && d->color_bits!=32) ||
        (d->depth_bits!=16 && d->depth_bits!=24) || (d->color_bits==16 && d->depth_bits!=16) ||
        (d->alpha_bits && (d->alpha_bits!=8 || d->color_bits!=32)) ||
        (d->stencil_bits && d->stencil_bits!=8) ||
        d->texture>d->framebuffer_bytes || d->texture_bytes>d->framebuffer_bytes-d->texture)
        return NULL;
    unsigned slot; for(slot=0;slot<16 && slots[slot];slot++) {}
    if (slot==16) return NULL;
    struct mga_loader_context *c=calloc(1,sizeof(*c)); if (!c) return NULL;
    c->display=*d; c->slot=slot; c->screen.fd=-1;
    for(unsigned i=0;i<16;i++) if(slots[i] && slots[i]->display.framebuffer==d->framebuffer) { c->area=slots[i]->area; break; }
    if(!c->area) c->area=calloc(1,sizeof(*c->area));
    if(!c->area) { free(c); return NULL; }
    c->area->refs++; slots[slot]=c;
    for(unsigned i=0;i<4;i++) c->buffer[i]=(drmBuf){.idx=(int)i,.total=CM_MGA_BUFFER_BYTES,.address=c->vertices[i]};
    c->buffers=(drmBufMap){.count=4,.list=c->buffer};
    c->device=(MGADRIRec){.chipset=d->chipset,.cpp=d->color_bits/8,
        .sarea_priv_offset=offsetof(struct cm_sarea,driver)-offsetof(struct cm_sarea,common),
        .frontOffset=d->front,.backOffset=d->back,.depthOffset=d->depth,
        .frontPitch=d->color_pitch,.backPitch=d->color_pitch,.depthPitch=d->depth_pitch,
        .textureOffset=d->texture,.textureSize=d->texture_bytes};
    c->screen.DriverAPI=driDriverAPI;
    c->screen.systemTime=&system_time;
    c->screen.ddx_version=(__DRIversion){1,2,0};
    c->screen.dri_version=(__DRIversion){4,0,0};
    c->screen.drm_version=(__DRIversion){3,2,1};
    c->platform=(struct cm_dri_device){.display=&c->display,.private=c,.command=mga_command,
        .lock=&c->area->common.lock.lock,.major=3,.minor=2,.patch=1,.buffers=&c->buffers};
    c->screen.fd=cm_dri_open(&c->platform);
    if(c->screen.fd<0) goto fail;
    c->screen.pSAREA=&c->area->common;
    c->screen.pDevPriv=&c->device; c->screen.devPrivSize=sizeof(c->device);
    c->screen.pFB=d->framebuffer; c->screen.fbSize=d->framebuffer_bytes;
    c->screen.fbWidth=d->width; c->screen.fbHeight=d->height;
    c->screen.fbStride=d->color_pitch; c->screen.fbBPP=d->color_bits;
    c->configs=driDriverAPI.InitScreen(&c->screen);
    if (!c->configs) goto fail;
    c->screen_live=1;
    /* The original screen allocator leaves the optional AGP mapping
     * uninitialized when its size is zero. This port has no AGP mapping. */
    ((mgaScreenPrivate *)c->screen.private)->texVirtual[MGA_AGP_HEAP]=NULL;
    struct gl_config visual={.rgbMode=GL_TRUE,.doubleBufferMode=d->double_buffer?GL_TRUE:GL_FALSE,
        .redBits=d->color_bits==16?5:8,.greenBits=d->color_bits==16?6:8,
        .blueBits=d->color_bits==16?5:8,.alphaBits=d->alpha_bits,
        .rgbBits=d->color_bits,.depthBits=d->depth_bits,.stencilBits=d->stencil_bits,
        .haveDepthBuffer=d->depth_bits?GL_TRUE:GL_FALSE,
        .haveStencilBuffer=d->stencil_bits?GL_TRUE:GL_FALSE};
    c->context.driScreenPriv=&c->screen; c->context.hHWContext=slot+1;
    if (!driDriverAPI.CreateContext(API_OPENGL,&visual,&c->context,share?share->context.driverPrivate:NULL)) goto fail;
    c->context_live=1;
    mgaContextPtr m=c->context.driverPrivate;
    c->draw_buffer=m->glCtx->Driver.DrawBuffer;
    m->glCtx->Driver.DrawBuffer=mga_loader_draw_buffer;
    c->stamp=1; c->clip=(drm_clip_rect_t){0,0,d->width,d->height};
    c->drawable=(__DRIdrawable){.driScreenPriv=&c->screen,.driContextPriv=&c->context,
        .w=d->width,.h=d->height,.pStamp=&c->stamp,.lastStamp=1,
        .numClipRects=1,.pClipRects=&c->clip,.numBackClipRects=1,.pBackClipRects=&c->clip,
        .swap_interval=0};
    if (!driDriverAPI.CreateBuffer(&c->screen,&c->drawable,&visual,GL_FALSE)) goto fail;
    c->drawable_live=1;
    if (!mga_loader_make_current(c)) goto fail;
    /* glClear returns before taking the driver's first drawable lock if
     * Width/Height are still zero. Initialize storage before the first GL
     * call, using the same upstream helper as mgaGetLock. */
    driUpdateFramebufferSize(m->glCtx, &c->drawable);
    _mesa_check_init_viewport(((mgaContextPtr)c->context.driverPrivate)->glCtx,d->width,d->height);
    return c;
fail:
    mga_loader_destroy(c); return NULL;
}
static int mga_loader_make_current(struct mga_loader_context *c) {
    if (!c) return _mesa_make_current(NULL,NULL,NULL);
    if(_mesa_get_current_context()==((mgaContextPtr)c->context.driverPrivate)->glCtx) return 1;
    c->context.driDrawablePriv=&c->drawable; c->context.driReadablePriv=&c->drawable;
    return driDriverAPI.MakeCurrent(&c->context,&c->drawable,&c->drawable);
}
static void mga_loader_destroy(struct mga_loader_context *c) {
    if (!c) return;
    if (c->context_live) {
        if (_mesa_get_current_context()==((mgaContextPtr)c->context.driverPrivate)->glCtx)
            _mesa_make_current(NULL,NULL,NULL);
        if (c->drawable_live) driDriverAPI.DestroyBuffer(&c->drawable);
        mgaContextPtr closing=c->context.driverPrivate;
        if(closing->glCtx->Shared->RefCount>1) {
            /* Upstream allocates texture heaps per context but only frees
             * the final shared context's heaps. Retire this context's own
             * heaps while its callbacks are alive. GL images remain in the
             * share group and are uploaded again on the next bind. */
            for(unsigned i=0;i<16;i++) if(slots[i] && slots[i]->context_live) {
                mgaContextPtr peer=slots[i]->context.driverPrivate;
                if(peer->glCtx->Shared==closing->glCtx->Shared) peer->glCtx->Driver.Flush(peer->glCtx);
            }
            mgaContextPtr survivor=NULL;
            for(unsigned i=0;i<16;i++) if(slots[i] && slots[i]!=c && slots[i]->context_live) {
                mgaContextPtr peer=slots[i]->context.driverPrivate;
                if(peer->glCtx->Shared==closing->glCtx->Shared) { survivor=peer;break; }
            }
            if(survivor) {
                for(unsigned i=0;i<closing->nr_heaps;i++) {
                    driTexHeap *heap=closing->texture_heaps[i];
                    if(!heap) continue;
                    while(!is_empty_list(&heap->texture_objects)) {
                        driTextureObject *texture=heap->texture_objects.next;
                        if(texture->tObj) driSwapOutTextureObject(texture);
                        else driDestroyTextureObject(texture);
                    }
                }
                while(!is_empty_list(&closing->swapped)) {
                    driTextureObject *texture=closing->swapped.next;
                    move_to_tail(&survivor->swapped,texture);
                }
                for(unsigned i=0;i<closing->nr_heaps;i++) {
                    driDestroyTextureHeap(closing->texture_heaps[i]);closing->texture_heaps[i]=NULL;
                }
            }
            for(unsigned i=0;i<16;i++) if(slots[i] && slots[i]!=c && slots[i]->context_live) {
                mgaContextPtr peer=slots[i]->context.driverPrivate;
                if(peer->glCtx->Shared==closing->glCtx->Shared) {
                    peer->CurrentTexObj[0]=peer->CurrentTexObj[1]=NULL;
                    peer->glCtx->NewState|=_NEW_TEXTURE;
                    peer->glCtx->Driver.UpdateState(peer->glCtx,_NEW_TEXTURE);
                }
            }
        }
        if(closing->glCtx->Shared->RefCount==1) {
            /* Upstream destroys glCtx before destroying heap placeholders;
             * their callback still reads glCtx->Const. Retire the heaps
             * while both the callback context and GL objects are alive. */
            closing->glCtx->Driver.Flush(closing->glCtx);
            for(unsigned i=0;i<closing->nr_heaps;i++) {
                driDestroyTextureHeap(closing->texture_heaps[i]);closing->texture_heaps[i]=NULL;
            }
        }
        driDriverAPI.DestroyContext(&c->context);
    }
    if (c->screen_live) driDriverAPI.DestroyScreen(&c->screen);
    if (c->configs) { for(unsigned i=0;c->configs[i];i++) free((void *)c->configs[i]); free(c->configs); }
    cm_dri_close(c->screen.fd);
    slots[c->slot]=NULL; if(!--c->area->refs) free(c->area); free(c);
}
static int mga_loader_finish(struct mga_loader_context *c) {
    if (!c || !mga_loader_make_current(c)) return -EINVAL;
    ((mgaContextPtr)c->context.driverPrivate)->glCtx->Driver.Finish(((mgaContextPtr)c->context.driverPrivate)->glCtx);
    return c->cost.error;
}
static int mga_loader_swap(struct mga_loader_context *c) {
    if (!c || !mga_loader_make_current(c)) return -EINVAL;
    driDriverAPI.SwapBuffers(&c->drawable); return c->cost.error;
}
static void mga_loader_get_cost(struct mga_loader_context *c,struct cm_cost *cost) {
    *cost=c->cost; cost->fallback_mask=((mgaContextPtr)c->context.driverPrivate)->Fallback;
}

void cm_mga_span_access(int fd,int write) {
    struct mga_loader_context *c=by_fd(fd);if(!c || c->cost.error) return;
    if(!write) c->cost.software_spans++;
    const struct cm_display *d=&c->display;
    uint32_t offsets[3]={d->front,d->back,d->depth};
    if(write) for(unsigned plane=0;plane<3;plane++) {
        unsigned bpp=plane==2?(d->depth_bits==16?2:4):d->color_bits/8;
        unsigned pitch=plane==2?d->depth_pitch:d->color_pitch;
        for(unsigned y=0;y<d->height;y++) memcpy(d->aperture+(plane*d->height+y)*d->aperture_pitch,
            d->framebuffer+offsets[plane]+y*pitch,d->width*bpp);
    }
    if(d->span) c->cost.error=d->span(d->opaque,write);
    if(!write && !c->cost.error) for(unsigned plane=0;plane<3;plane++) {
        unsigned bpp=plane==2?(d->depth_bits==16?2:4):d->color_bits/8;
        unsigned pitch=plane==2?d->depth_pitch:d->color_pitch;
        for(unsigned y=0;y<d->height;y++) memcpy(d->framebuffer+offsets[plane]+y*pitch,
            d->aperture+(plane*d->height+y)*d->aperture_pitch,d->width*bpp);
    }
}
static void *create(const struct cm_display *d,void *share) { return mga_loader_create(d,share); }
static void destroy(void *p) { mga_loader_destroy(p); }
static int make_current(void *p) { return mga_loader_make_current(p); }
static int swap(void *p) { return mga_loader_swap(p); }
static int finish(void *p) { return mga_loader_finish(p); }
static void cost(void *p,struct cm_cost *out) { mga_loader_get_cost(p,out); }
static int share(void *a,void *b) {
    struct mga_loader_context *d=a,*s=b;
    struct gl_context *dst=((mgaContextPtr)d->context.driverPrivate)->glCtx;
    struct gl_context *src=((mgaContextPtr)s->context.driverPrivate)->glCtx;
    if(dst->Shared==src->Shared) return 1;
    if(dst->Shared->RefCount!=1 || _mesa_HashFirstEntry(dst->Shared->TexObjects) ||
        _mesa_HashFirstEntry(dst->Shared->DisplayList)) return 0;
    return _mesa_share_state(dst,src);
}
extern int cm_mga_wire_control(void *,cm_exchange,unsigned,void *,size_t);
/* q3vid: no rebound (sdk/mesa/device.c cm_device_follow): MGA texture images reach the card by DMA (DRM_MGA_ILOAD), not through display.upload: the device cannot write them again on a new lease; a context keeps its lease, as before. */
const struct cm_driver cm_mga_driver={CM_MGA_FAMILY,create,destroy,make_current,swap,finish,cost,cm_mga_wire_control,share,65536,0,
    .window_present=1 /* fx-gpuhist round 24: the kernel's matrox/mesa_owner.c present_window */};
