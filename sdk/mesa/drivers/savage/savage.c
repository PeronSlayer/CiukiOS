/* SPDX-License-Identifier: MIT
 * Static DRI1 loader. The complete Savage driver still owns GL state,
 * transformation, clipping, tiling, texture LRU and command generation. */
#include "driver.h"
#include "dri_platform.h"
#include "dri_util.h"
#include "savagecontext.h"
#include "savage_dri.h"
#include "glapi/glapi.h"
#include "main/context.h"
#include "main/extensions.h"
#include "main/hash.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>
extern const struct __DriverAPIRec driDriverAPI;
struct cm_sarea { unsigned refs; drm_sarea_t common; drm_savage_sarea_t driver; };
struct savage_loader_context {
    struct cm_display display;
    struct cm_dri_device platform;
    __DRIscreen screen;
    __DRIcontext context;
    __DRIdrawable drawable;
    SAVAGEDRIRec device;
    struct cm_sarea *area;
    drm_clip_rect_t clip;
    const __DRIconfig **configs;
    unsigned stamp,slot,probe_event;
    int screen_live,context_live,drawable_live;
    struct cm_cost cost;
    unsigned texture_enabled,textured,untextured;
};
static void savage_loader_destroy(struct savage_loader_context *);
static int savage_loader_make_current(struct savage_loader_context *);
/* WGL serializes entry. Native callers serialize creation and binding as
 * they do GL context ownership; fd slots never designate a host device. */
static struct savage_loader_context *slots[16];
static struct savage_loader_context *by_fd(int fd) {
    for(unsigned i=0;i<16;i++) if(slots[i] && slots[i]->screen.fd==fd) return slots[i];
    return NULL;
}
unsigned cm_savage_texture_frame(int fd) {
    struct savage_loader_context *c=by_fd(fd);
    return c ? cm_device_texture_frame(&c->display) : 0;
}
/* fx-q3cpu2 round 2: the leading bytes of a command buffer's vertex range
 * that none of its draws names: everything below its lowest vertex.
 * Mesa keeps the client vertex buffer across a flush while it still holds
 * indexed vertices (savageFlushCmdBufLocked resets it only when
 * !savageHaveIndexedVerts, and savage_run_render releases the last draw's
 * only when the next draw starts), so the next draw's vertices land behind
 * the dead ones and every command buffer names the buffer from its start.
 * The kernel need not copy what no draw names (abi.h CONTROL_REF format).
 * The walk is the one of Linux savage_bci_cmdbuf over Mesa's own commands;
 * anything it does not know ends it with no prefix (everything copied).
 * dma_idx (0 from Mesa: this port has no DMA buffers) carries the result
 * to the wire (savage_wire.c). */
static unsigned savage_vertex_skip(const drm_savage_cmdbuf_t *b) {
    if(!b->vb_size || !b->vb_stride || !b->cmd_addr) return 0;
    unsigned lowest=b->vb_size/(b->vb_stride*4u);   /* no draw: nothing is named */
    for(unsigned at=0;at<b->size;) {
        const drm_savage_cmd_header_t *h=b->cmd_addr+at++;
        switch(h->cmd.cmd) {
        case SAVAGE_CMD_STATE: at+=(h->state.count+1u)/2u; break;
        case SAVAGE_CMD_CLEAR: at++; break;
        case SAVAGE_CMD_SWAP: break;
        case SAVAGE_CMD_VB_PRIM:
            if(h->prim.count && h->prim.start<lowest) lowest=h->prim.start;
            break;
        case SAVAGE_CMD_VB_IDX: {
            unsigned n=h->idx.count;
            if(at+(n+3u)/4u>b->size) return 0;
            const uint16_t *index=(const uint16_t *)(b->cmd_addr+at);
            for(unsigned i=0;i<n;i++) if(index[i]<lowest) lowest=index[i];
            at+=(n+3u)/4u;
            break;
        }
        default: return 0;
        }
    }
    uint64_t bytes=(uint64_t)lowest*b->vb_stride*4u;
    return bytes<b->vb_size ? (unsigned)bytes : b->vb_size;
}
static int savage_command(void *ctx,unsigned command,void *data,size_t size) {
    struct savage_loader_context *c=ctx;
    if (!c || !c->display.ioctl) return -ENODEV;
    if(c->display.read_only) {
        /* Constructor state and texture-retirement fences belong only to
         * the capability clone. They never address the real command channel. */
        if(command==DRM_SAVAGE_BCI_EVENT_EMIT && size==sizeof(drm_savage_event_emit_t)) {
            ((drm_savage_event_emit_t *)data)->count=++c->probe_event;return 0;
        }
        if(command==DRM_SAVAGE_BCI_EVENT_WAIT && size==sizeof(drm_savage_event_wait_t))
            return ((drm_savage_event_wait_t *)data)->count<=c->probe_event?0:-EINVAL;
        if(command==DRM_SAVAGE_BCI_CMDBUF && size==sizeof(drm_savage_cmdbuf_t)) return 0;
        return -EACCES;
    }
    if(c->cost.error) return c->cost.error;
    drm_savage_cmdbuf_t trimmed;
    if(command==DRM_SAVAGE_BCI_CMDBUF && size==sizeof(trimmed)) {
        savageContextPtr s=c->context.driverPrivate;
        trimmed=*(drm_savage_cmdbuf_t *)data;
        /* Upstream passes clientVtxBuf.total (capacity). Only used words
         * can be referenced by the primitives it just flushed. Trim the
         * copied wire payload, retaining the original indexed vertices
         * and offsets, and let the kernel verifier check every reference.
         * An empty cursor also removes the allocation copy from buffers
         * containing only state, clears or swaps. */
        if(s && trimmed.vb_addr==s->clientVtxBuf.buf &&
           s->clientVtxBuf.used<=trimmed.vb_size/4)
            trimmed.vb_size=s->clientVtxBuf.used*4;
        /* fx-q3cpu2 round 2: the skipped prefix (savage_vertex_skip). */
        trimmed.dma_idx=(int)savage_vertex_skip(&trimmed);
        data=&trimmed;
    }
    int e=c->display.ioctl(c->display.opaque,(unsigned)command,data,size);
    if (e) c->cost.error=e;
    if (!e && command==DRM_SAVAGE_BCI_CMDBUF && size==sizeof(drm_savage_cmdbuf_t)) {
        const drm_savage_cmdbuf_t *b=data;
        c->cost.submissions++; c->cost.command_bytes+=(uint64_t)b->size*8;
        c->cost.vertex_bytes+=b->vb_size;
        /* Follow the actual STATE packets, including state inherited by
         * later draws. The GL binding alone cannot tell us this. */
        int s4=c->device.chipset>=S3_SAVAGE4;
        unsigned reg=s4 ? SAVAGE_TEXDESCR_S4 : SAVAGE_TEXCTRL_S3D;
        for (unsigned at=0;at<b->size;) {
            const drm_savage_cmd_header_t *h=b->cmd_addr+at++;
            switch(h->cmd.cmd) {
            case SAVAGE_CMD_STATE: {
                unsigned i=reg-h->state.start;
                if(i<h->state.count && i/2<b->size-at) {
                    uint32_t word=((const uint32_t *)(b->cmd_addr+at))[i];
                    c->texture_enabled=word & (s4 ? 0x06000000u : 0x00010000u);
                }
                at+=(h->state.count+1)/2;
                break;
            }
            case SAVAGE_CMD_CLEAR: at++; break;
            case SAVAGE_CMD_VB_IDX:
            case SAVAGE_CMD_VB_PRIM:
                c->cost.draws++;
                if(c->texture_enabled) c->textured++; else c->untextured++;
                if(h->cmd.cmd==SAVAGE_CMD_VB_IDX) at+=(h->idx.count+3)/4;
                break;
            default: break;
            }
        }
    }
    /* fx-q3mesa2: every kernel submission ends by giving the engine back
     * to the 2D owner (shared registers restored, 3D clock back to the
     * firmware value) and PRESENT blits with the 2D engine. For Mesa that is
     * exactly another DRM client holding the hardware lock in between:
     * leave the lock word not owned by this context, so the unchanged
     * LOCK_HARDWARE takes its contended path (savageGetLock), finds
     * ctxOwner != me and re-emits the complete register state at the start
     * of the next command buffer (savageFlushCmdBufLocked lostContext),
     * as on Linux after the X server used the chip. ctxOwner alone was
     * never read: the lock was never contended. */
    c->area->driver.ctxOwner=0;
    c->area->common.lock.lock=0;
    return e;
}
static struct savage_loader_context *savage_loader_create(const struct cm_display *d,struct savage_loader_context *share) {
    if (!d || !d->ioctl || !d->framebuffer || !d->aperture || !d->width || !d->height ||
        d->width>2048 || d->height>2048 || (d->color_bits!=16 && d->color_bits!=32) ||
        (d->depth_bits!=16 && d->depth_bits!=24) ||
        (d->alpha_bits && (d->alpha_bits!=8 || d->color_bits!=32)) ||
        (d->stencil_bits && d->stencil_bits!=8) ||
        d->texture>d->framebuffer_bytes || d->texture_bytes>d->framebuffer_bytes-d->texture ||
        (d->agp_texture_bytes && (!d->agp || !d->agp_texture)))
        return NULL;
    unsigned slot; for(slot=0;slot<16 && slots[slot];slot++) {}
    if (slot==16) return NULL;
    struct savage_loader_context *c=calloc(1,sizeof(*c)); if (!c) return NULL;
    c->display=*d; c->slot=slot; c->screen.fd=-1;
    for(unsigned i=0;i<16;i++) if(slots[i] && slots[i]->display.framebuffer==d->framebuffer) { c->area=slots[i]->area; break; }
    if(!c->area) c->area=calloc(1,sizeof(*c->area));
    if(!c->area) { free(c); return NULL; }
    c->area->refs++; slots[slot]=c;
    c->device=(SAVAGEDRIRec){.chipset=d->chipset,.width=d->width,.height=d->height,
        .mem=d->framebuffer_bytes/1024,.cpp=d->color_bits/8,.zpp=d->depth_bits==16?2:4,
        .sarea_priv_offset=offsetof(struct cm_sarea,driver)-offsetof(struct cm_sarea,common),
        .bufferSize=65536,.frontOffset=d->front,.backOffset=d->back,.depthOffset=d->depth,
        .textureOffset=d->texture,.textureSize=d->texture_bytes,.logTextureGranularity=16,
        .apertureHandle=1,.apertureSize=d->aperture_bytes,.aperturePitch=d->aperture_pitch};
    if(d->agp_texture_bytes) {
        /* fx-agpport: xf86-video-savage 2.3.9 savage_dri.c
         * SAVAGEDRIFinishScreenInit: agpMode (1x, savage_driver.c default),
         * agpTextureHandle = the AGP texture map, logAgpTextureGranularity
         * = max(mylog2(size / SAVAGE_NR_TEX_REGIONS), 16), size truncated
         * to the granularity. */
        unsigned n=d->agp_texture_bytes/SAVAGE_NR_TEX_REGIONS-1u,log2=1;
        while(n>1) { n>>=1; log2++; }
        if(log2<16) log2=16;
        c->device.agpMode=1; c->device.agpTextureHandle=d->agp_texture;
        c->device.logAgpTextureGranularity=(int)log2;
        c->device.agpTextureSize=(d->agp_texture_bytes>>log2)<<log2;
    }
    c->screen.DriverAPI=driDriverAPI;
    c->screen.ddx_version=(__DRIversion){2,0,0};
    c->screen.dri_version=(__DRIversion){4,0,0};
    /* Keep ELTS and batching (2.3+ timestamps and flushes on every bind).
     * The asynchronous owner ages verified texture reads with the existing
     * command-buffer tickets. Mesa orders its unsubmitted draws below. */
    c->screen.drm_version=(__DRIversion){2,2,0};
    c->platform=(struct cm_dri_device){.display=&c->display,.private=c,.command=savage_command,
        .lock=&c->area->common.lock.lock,.major=2,.minor=2,.patch=0};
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
    savageScreenPrivate *screen=c->screen.private;
    /* Transport policy belongs to this family adapter, while the shared
     * option personality reads each driver's original schema defaults. */
    /* fx-agpport: with an AGP heap the upstream default (texture_heaps
     * DRI_CONF_TEXTURE_HEAPS_ALL: card heap, then AGP heap) applies, as on
     * Linux. Without one, only the card heap exists either way. */
    if(!cm_option_set(&screen->optionCache,"enable_vdma",0) ||
        (!d->agp_texture_bytes && !cm_option_set(&screen->optionCache,"texture_heaps",1))) goto fail;
    struct gl_config visual={.rgbMode=GL_TRUE,.doubleBufferMode=d->double_buffer?GL_TRUE:GL_FALSE,
        .redBits=d->color_bits==16?5:8,.greenBits=d->color_bits==16?6:8,
        .blueBits=d->color_bits==16?5:8,.alphaBits=d->alpha_bits,
        .rgbBits=d->color_bits,.depthBits=d->depth_bits,.stencilBits=d->stencil_bits,
        /* _mesa_Clear tests these presence flags independently of the bit
         * counts, as initialized by _mesa_initialize_visual upstream. */
        .haveDepthBuffer=GL_TRUE,.haveStencilBuffer=d->stencil_bits?GL_TRUE:GL_FALSE};
    c->context.driScreenPriv=&c->screen; c->context.hHWContext=slot+1;
    if (!driDriverAPI.CreateContext(API_OPENGL,&visual,&c->context,share?share->context.driverPrivate:NULL)) goto fail;
    c->context_live=1;
    /* The software TNL path decodes normalised BGRA bytes in t_draw.c.
     * Let Wine submit D3DCOLOR without converting the whole stream. */
    _mesa_enable_extension(((savageContextPtr)c->context.driverPrivate)->glCtx,"GL_EXT_vertex_array_bgra");
    c->stamp=1; c->clip=(drm_clip_rect_t){0,0,d->width,d->height};
    c->drawable=(__DRIdrawable){.driScreenPriv=&c->screen,.driContextPriv=&c->context,
        .w=d->width,.h=d->height,.pStamp=&c->stamp,.lastStamp=1,
        .numClipRects=1,.pClipRects=&c->clip,.numBackClipRects=1,.pBackClipRects=&c->clip,
        .swap_interval=0};
    if (!driDriverAPI.CreateBuffer(&c->screen,&c->drawable,&visual,GL_FALSE)) goto fail;
    c->drawable_live=1;
    if (!savage_loader_make_current(c)) goto fail;
    _mesa_check_init_viewport(((savageContextPtr)c->context.driverPrivate)->glCtx,d->width,d->height);
    return c;
fail:
    savage_loader_destroy(c); return NULL;
}
static int savage_loader_make_current(struct savage_loader_context *c) {
    if (!c) return _mesa_make_current(NULL,NULL,NULL);
    if(_mesa_get_current_context()==((savageContextPtr)c->context.driverPrivate)->glCtx) return 1;
    c->context.driDrawablePriv=&c->drawable; c->context.driReadablePriv=&c->drawable;
    return driDriverAPI.MakeCurrent(&c->context,&c->drawable,&c->drawable);
}
static void savage_loader_destroy(struct savage_loader_context *c) {
    if (!c) return;
    if (c->context_live) {
        if (_mesa_get_current_context()==((savageContextPtr)c->context.driverPrivate)->glCtx)
            _mesa_make_current(NULL,NULL,NULL);
        if (c->drawable_live) driDriverAPI.DestroyBuffer(&c->drawable);
        /* Mesa 7.11.2 savageCreateContext fills imesa->optionCache with
         * driParseConfigFiles but savageDestroyContext never calls
         * driDestroyOptionCache (40 bytes per context, upstream leak found by
         * LeakSanitizer); release it here so the upstream file stays unchanged. */
        driDestroyOptionCache(&((savageContextPtr)c->context.driverPrivate)->optionCache);
        driDriverAPI.DestroyContext(&c->context);
    }
    if (c->screen_live) driDriverAPI.DestroyScreen(&c->screen);
    if (c->configs) { for(unsigned i=0;c->configs[i];i++) free((void *)c->configs[i]); free(c->configs); }
    cm_dri_close(c->screen.fd);
    slots[c->slot]=NULL; if(!--c->area->refs) free(c->area); free(c);
}
static int savage_loader_finish(struct savage_loader_context *c) {
    if (!c || !savage_loader_make_current(c)) return -EINVAL;
    ((savageContextPtr)c->context.driverPrivate)->glCtx->Driver.Finish(((savageContextPtr)c->context.driverPrivate)->glCtx);
    return c->cost.error;
}
static int savage_loader_swap(struct savage_loader_context *c) {
    if (!c || !savage_loader_make_current(c)) return -EINVAL;
    driDriverAPI.SwapBuffers(&c->drawable); return c->cost.error;
}
static void savage_loader_get_cost(struct savage_loader_context *c,struct cm_cost *cost) {
    *cost=c->cost; cost->fallback_mask=((savageContextPtr)c->context.driverPrivate)->Fallback;
}

/* fx-hlslow: a resident object keeps its allocation. Before overwriting
 * it, submit any buffered use of that address. savageEmitOldState saves
 * all texture addresses at base, including those inherited from the last
 * buffer. Count even disabled addresses conservatively. A fresh allocation
 * may overlap part of an evicted object whose base differs, so the caller
 * always submits before reuse. This is only Mesa's local ordering check.
 * The DRM validates the actual stream and tracks the full footprints. */
int cm_savage_pending_texture(savageContextPtr s,uint32_t address)
{
    const drm_savage_cmd_header_t *cmd=s->cmdBuf.base;
    unsigned size=s->cmdBuf.write-s->cmdBuf.base;
    unsigned first=s->savageScreen->chipset<S3_SAVAGE4 ? 0x1a : 0x22;
    unsigned last=first==0x1a ? first : 0x23;
    if(s->cmdBuf.write==s->cmdBuf.start) return 0;
    for(unsigned at=0;at<size;) {
        const drm_savage_cmd_header_t *h=cmd+at++;
        switch(h->cmd.cmd) {
        case SAVAGE_CMD_STATE: {
            unsigned start=h->state.start,n=h->state.count;
            if((n+1)/2>size-at) return 1;
            const uint32_t *regs=(const uint32_t *)(h+1);
            for(unsigned r=first;r<=last;r++)
                if(r>=start && r-start<n && (regs[r-start]&~7u)==address) return 1;
            at+=(n+1)/2;
            break;
        }
        case SAVAGE_CMD_CLEAR: at++; break;
        case SAVAGE_CMD_SWAP: case SAVAGE_CMD_VB_PRIM: break;
        case SAVAGE_CMD_VB_IDX: at+=(h->idx.count+3u)/4u; break;
        default: return 1;
        }
        if(at>size) return 1;
    }
    return 0;
}

void cm_texture_update(int fd,uint32_t offset,uint32_t bytes)
{
    struct savage_loader_context *c=by_fd(fd);
    if(!c || c->cost.error) return;
    const unsigned char *image;
    if(offset>=c->display.texture && bytes<=c->display.texture_bytes &&
       offset-c->display.texture<=c->display.texture_bytes-bytes) image=c->display.framebuffer+offset;
    else if(c->display.agp_texture_bytes && offset>=c->display.agp_texture && bytes<=c->display.agp_texture_bytes &&
       offset-c->display.agp_texture<=c->display.agp_texture_bytes-bytes)
        image=c->display.agp+(offset-c->display.agp_texture);  /* fx-agpport: SAVAGE_AGP_HEAP */
    else { c->cost.error=-EINVAL; return; }
    if(c->display.upload) {
        int e=c->display.upload(c->display.opaque,offset,image,bytes);
        if(e) c->cost.error=e; else c->cost.upload_bytes+=bytes;
    }
}
void cm_span_access(int fd,int write)
{
    struct savage_loader_context *c=by_fd(fd);
    if(!c || c->cost.error) return;
    if(!write) c->cost.software_spans++;
    if(c->display.span) {
        int e=c->display.span(c->display.opaque,write);
        if(e) c->cost.error=e;
    }
}
static void *create(const struct cm_display *d,void *share) { return savage_loader_create(d,share); }
static void destroy(void *p) { savage_loader_destroy(p); }
static int make_current(void *p) { return savage_loader_make_current(p); }
static int swap(void *p) { return savage_loader_swap(p); }
static int finish(void *p) { return savage_loader_finish(p); }
static void cost(void *p,struct cm_cost *out) { savage_loader_get_cost(p,out); }
static void texture_stats(void *p,struct cm_texture_stats *out) {
    struct savage_loader_context *c=p;
    savageContextPtr s=c->context.driverPrivate;
    *out=(struct cm_texture_stats){.textured=c->textured,.untextured=c->untextured};
    for(unsigned i=0;i<2 && i<(unsigned)s->lastTexHeap;i++) {
        const driTexHeap *h=s->textureHeaps[i];
        if(!h) continue;
        out->lru+=h->evicted_lru;
        out->mru+=h->evicted_mru;
        unsigned other=h->swapped-h->evicted_lru-h->evicted_mru;
        out->nonalloc+=other;
        /* On Savage, 0018 is the sole direct caller. The other
         * non-allocation swaps are DRI invalidations (TexturesGone). */
        out->parameters+=other-h->displaced;
        out->heap[i].size=out->heap[i].used=h->size;
        const struct mem_block *head=h->memory_heap;
        for(const struct mem_block *b=head->next_free;b!=head;b=b->next_free) {
            out->heap[i].used-=b->size;
            if(b->size>out->heap[i].largest) out->heap[i].largest=b->size;
        }
        /* fx-hllight: an evictable placeholder (no texture, not reserved)
         * is not texture memory in use: upstream's first contended lock on
         * a zeroed SAREA leaves one over the whole heap (texmem.c
         * driAgeTextures -> driTexturesGone(heap, 0, size, 0)), which the
         * AGP heap keeps until the card heap is full. */
        for(const driTextureObject *t=h->texture_objects.next;t!=&h->texture_objects;t=t->next)
            if(!t->tObj && !t->reserved && t->memBlock) out->heap[i].placeholder+=t->memBlock->size;
        out->heap[i].used-=out->heap[i].placeholder;
    }
}
static int share(void *a,void *b) {
    struct savage_loader_context *d=a,*s=b;
    struct gl_context *dst=((savageContextPtr)d->context.driverPrivate)->glCtx;
    struct gl_context *src=((savageContextPtr)s->context.driverPrivate)->glCtx;
    if(dst->Shared==src->Shared) return 1;
    if(dst->Shared->RefCount!=1 || _mesa_HashFirstEntry(dst->Shared->TexObjects) ||
        _mesa_HashFirstEntry(dst->Shared->DisplayList)) return 0;
    return _mesa_share_state(dst,src);
}
extern int cm_savage_wire_control(void *,cm_exchange,unsigned,void *,size_t);
/* q3vid: the device is admitted again (sdk/mesa/device.c): resumed on the
 * client it kept after a paused lease, or reopened on a new client
 * (cm_device_follow, after reopened below). Another user may have driven
 * the engine meanwhile: the next LOCK_HARDWARE is contended and re-emits all
 * of the register state (savageGetLock, ctxOwner != me). */
static void rebound(void *device) {
    for(unsigned i=0;i<16;i++) {
        struct savage_loader_context *c=slots[i];
        if(!c || c->display.opaque!=device || c->display.read_only) continue;
        c->cost.error=0;
        c->area->driver.ctxOwner=0; c->area->common.lock.lock=0;
    }
}
/* fx-chromefin part 16 (review r7 finding 1): reopened on a new kernel
 * client (cm_device_follow). The new kernel DRM numbers its events from its
 * own counter (s3savage/mesa_drm.c event_counter, per client):
 * savageSwapBuffers would wait for the last swap event of the old client
 * (savageWaitEvent: count beyond the issued ones, EINVAL, exit(1)), so it
 * starts again from "no swap pending", as after savageCreateContext. On a
 * resume of the same client that event stays valid and the swap throttle
 * (savageioctl.c savageSwapBuffers) keeps it. */
static void reopened(void *device) {
    for(unsigned i=0;i<16;i++) {
        struct savage_loader_context *c=slots[i];
        if(!c || c->display.opaque!=device || c->display.read_only || !c->context_live) continue;
        ((savageContextPtr)c->context.driverPrivate)->lastSwap=0;
    }
}
/* fx-d3dsav round 2: lease_gamma=1. xf86-video-savage 2.3.9 enables the
 * CLUT in the 32 bpp pixel path (savage_driver.c SavageWriteMode SR1B = 18h,
 * "Enable gamma correction"; SavageModeInit: SR1B = 18h at depth 24) and
 * xf86HandleColormaps(..., CMAP_PALETTED_TRUECOLOR) loads gamma ramps through
 * SavageLoadPalette; the kernel's s3savage provider does the same on the
 * lease (platform.c savage_display_lease_gamma). 16 bpp keeps SR1B = 10h
 * (CLUT bypassed) upstream, so the kernel refuses ramps there. */
/* fx-d3dsav round 4: window_present=1. The kernel's Savage owner copies a
 * windowed client's plane into the window's visible boxes
 * (src/kernel/drivers/video/s3savage/savage3d_owner.c mesa_present_window,
 * one EXA copy per box, fx-glwindow), the DRI1 savage_dispatch_swap of
 * Linux drivers/gpu/drm/savage/savage_state.c; no other family's kernel
 * driver has a present_window. */
const struct cm_driver cm_savage_driver={1,create,destroy,make_current,swap,finish,cost,cm_savage_wire_control,share,262144,rebound,1,1,
    .texture_stats=texture_stats,
    .reopened=reopened /* fx-chromefin part 16 */};
