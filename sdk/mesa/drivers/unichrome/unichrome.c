/* SPDX-License-Identifier: MIT
 * Static DRI1 loader. The complete UniChrome driver still owns GL state,
 * transformation, clipping, tiling, texture LRU and command generation. */
#if defined(__CIUKIOS__) && !defined(CIUKI_MESA_PE)
#define CM_UC_NATIVE 1
#include <unistd.h>
#else
#include <sched.h>
#endif
#include "driver.h"
#include "dri_platform.h"
#include "dri_util.h"
#include "via_context.h"
#include "via_drm.h"
#include "ciuki_platform.h"
#include <sys/time.h>
#include "via_dri.h"
#include "via_fb.h"
#include "glapi/glapi.h"
#include "main/context.h"
#include "main/renderbuffer.h"
#include "main/framebuffer.h"
#include "math/m_matrix.h"
#include "main/hash.h"
#include "main/simple_list.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>
extern const struct __DriverAPIRec cm_unichrome_api;
#define driDriverAPI cm_unichrome_api
struct cm_uc_texture { struct cm_uc_texture *next; unsigned index,offset,size; unsigned char *copy; };
/* fx-chromefin part 17 (review r8 finding 2): a FREEMEM the device discarded
 * or set aside (sdk/mesa/device.c exchange answers 0 while paused, or for an
 * EAGAIN/EBUSY answer to a lease-bound request), Mesa's record as it sent it.
 * Mesa has forgotten the block (via_fb.c via_do_free_texture); the client the
 * device keeps on a resume still holds it. */
struct cm_uc_free { struct cm_uc_free *next; drm_via_mem_t mem; };
struct cm_sarea {
    unsigned refs;
    drm_sarea_t common;
    drm_via_sarea_t driver;
    struct cm_uc_texture *textures;
    void *mapped_sarea;
    struct cm_uc_free *deferred;   /* fx-chromefin part 17: resent after the resume */
    /* fx-recland: the view belongs to a client the kernel retired (set by
     * unichrome_reopened). Its kernel context went with that client, so its
     * contexts lock through the view (dri_platform.c, no kernel_lock). */
    int view_retired;
    /* fx-recland Part 2 (review r1 finding 1): the device client's ADD_CTX
     * answer. The kernel gives one context per file and ADD_CTX returns
     * that same identity (via_drm/module.c:913, :1014-1016), so every
     * context of the area takes it: asked once, while the device serves
     * requests, and kept while it pauses or loses its lease. 0 until
     * granted; cleared with the view (unichrome_reopened). */
    drm_context_t kernel_context;
    /* fx-recland Part 2 (review r1 finding 3): the context holding the word
     * through drmGetLock (dri_platform.h), the area's contexts sharing
     * kernel_context. */
    struct cm_dri_lock_holder lock;
};
struct unichrome_loader_context {
    struct cm_display display;
    struct cm_dri_device platform;
    __DRIscreen screen;
    __DRIcontext context;
    __DRIdrawable drawable;
    VIADRIRec device;
    struct cm_sarea *area;
    void *mapped_sarea;
    drm_clip_rect_t clip;
    const __DRIconfig **configs;
    unsigned stamp,slot;
    int screen_live,context_live,drawable_live;
    struct cm_cost cost;
};
static void unichrome_loader_destroy(struct unichrome_loader_context *);
static int unichrome_loader_make_current(struct unichrome_loader_context *);
/* fx-chromefin part 16 (review r7 finding 4): the SAREA views this process
 * could not unmap. A context destroyed while its device discards requests
 * (sdk/mesa/device.c exchange: the kernel retired the client, or the lease is
 * paused) sends an UNMAP that never reaches the kernel; the kernel's view
 * (revoked to zero pages, drm/shared_map.c) and its 8 KiB would stay until
 * the process exits, one per such cycle. The address is kept here and the
 * UNMAP goes again through the next live client of the process: a device's
 * reopen (reopened), its final close (retire), or the next context's SAREA
 * (create). The kernel takes the caller's own dead view through any later
 * record (drm_shared_map_control's orphan branch). Process-wide, serialized
 * as slots[] (WGL entry, native GL ownership). */
struct cm_uc_unmap {
    struct cm_uc_unmap *next;
    uintptr_t address;
    int (*ioctl)(void *,unsigned,void *,size_t);
    int (*lost)(void *);
};
static struct cm_uc_unmap *pending_unmaps;
/* WGL serializes entry. Native callers serialize creation and binding as
 * they do GL context ownership; fd slots never designate a host device. */
static struct unichrome_loader_context *slots[16];
/* fx-chromefin part 17 (review r8 finding 1): an address a live area of this
 * process maps now is no longer the dead view. The kernel can run an UNMAP
 * and still answer EACCES (display_present.c display_present_drm_control
 * checks the lease again after the dispatch), so a kept UNMAP may already
 * have run; uaddr.c first_fit then gives the same address to the next view
 * (the next context's SAREA). Sending the kept UNMAP would remove that live
 * view (drm/shared_map.c takes it as the record's own). */
static int sarea_mapped(uintptr_t address) {
    for(unsigned i=0;i<16;i++)
        if(slots[i] && slots[i]->area && (uintptr_t)slots[i]->area->mapped_sarea==address) return 1;
    return 0;
}
/* One UNMAP of an 8 KiB SAREA view. 1: the kernel answered it (unmapped,
 * or refused for good: that view is not this process's to remove), 0: it
 * did not reach the kernel (the device discarded or set it aside; device.c
 * answers EAGAIN/EBUSY/EACCES of a lease-bound request that way). */
static int sarea_unmap(void *opaque,int (*ioctl)(void *,unsigned,void *,size_t),int (*lost)(void *),uintptr_t address) {
    struct ciuki_drm_unmap map={.address=address,.bytes=8192};
    (void)ioctl(opaque,CIUKI_DRM_IOCTL_UNMAP,&map,sizeof(map));
    return !(lost && lost(opaque));
}
static void sarea_unmap_later(uintptr_t address,int (*ioctl)(void *,unsigned,void *,size_t),int (*lost)(void *)) {
    struct cm_uc_unmap *n=malloc(sizeof(*n));
    if(!n) return;   /* the view stays until exit, as before */
    *n=(struct cm_uc_unmap){pending_unmaps,address,ioctl,lost};
    pending_unmaps=n;
}
/* The kept UNMAPs through the device opaque (a sdk/mesa/device.c device:
 * every kept entry came from one). Stops at the first not delivered. An
 * entry whose address a live area maps now is dropped without a request
 * (part 17, sarea_mapped). */
static void sarea_unmap_pending(void *opaque) {
    for(struct cm_uc_unmap **p=&pending_unmaps;*p;) {
        if(!sarea_mapped((*p)->address) && !sarea_unmap(opaque,(*p)->ioctl,(*p)->lost,(*p)->address)) return;
        struct cm_uc_unmap *n=*p;*p=n->next;free(n);
    }
}
static int64_t get_ust_value(void) { struct timeval t;gettimeofday(&t,NULL);return (int64_t)t.tv_sec*1000000+t.tv_usec; }
static int get_ust(int64_t *out) { *out=get_ust_value();return 0; }
static const __DRIsystemTimeExtension system_time={.base={__DRI_SYSTEM_TIME,1},.getUST=get_ust};
static struct unichrome_loader_context *by_fd(int fd) {
    for(unsigned i=0;i<16;i++) if(slots[i] && slots[i]->screen.fd==fd) return slots[i];
    return NULL;
}
/* fx-chromefin part 17 (review r8 finding 2): 1 while the device discards or
 * sets aside lease-bound requests (its client retired, or the lease paused). */
static int uc_lost(const struct unichrome_loader_context *c)
{ return c->display.lost && c->display.lost(c->display.opaque); }
/* The FREEMEMs set aside, sent again once the device serves requests (after
 * a resume on the same client). Called only from Mesa's entries into the
 * loader (cm_uc_memory, unichrome_command), never inside sdk/mesa/device.c
 * exchange, so it never nests in a resume. An entry set aside again stays
 * and the flush stops; an answer, 0 or an error, ends the entry. */
static void uc_deferred_flush(struct unichrome_loader_context *c) {
    struct cm_sarea *a=c->area;
    while(a->deferred && !uc_lost(c)) {
        struct cm_uc_free *n=a->deferred;
        drm_via_mem_t m=n->mem;
        (void)c->display.ioctl(c->display.opaque,DRM_VIA_FREEMEM,&m,sizeof(m));
        if(uc_lost(c)) return;
        a->deferred=n->next; free(n);
    }
}
/* The list without requests: on a reopen (the indices were the old client's,
 * its blocks went with it, Linux via_reclaim_buffers_locked) and when the
 * area goes with its device (the device's CLOSE reclaims the client's
 * blocks). */
static void uc_deferred_drop(struct cm_sarea *a) {
    while(a->deferred) { struct cm_uc_free *n=a->deferred; a->deferred=n->next; free(n); }
}
static int unichrome_command(void *ctx,unsigned command,void *data,size_t size) {
    struct unichrome_loader_context *c=ctx;
    if (!c || !c->display.ioctl) return -ENODEV;
    /* A capability context may retire constructor state / breadcrumb writes
     * locally. It has no drawable rendering authority or hardware client. */
    if(c->display.read_only && (command==DRM_VIA_PCICMD || command==DRM_VIA_CMDBUFFER || command==DRM_VIA_FLUSH)) return 0;
    if(c->cost.error) return c->cost.error;
    /* fx-chromefin part 17: the frees set aside during a pause go first. */
    if(command==DRM_VIA_PCICMD || command==DRM_VIA_CMDBUFFER || command==DRM_VIA_FLUSH) uc_deferred_flush(c);
    /* fx-viadrm: via_fb.c asks VIA_DMA_INITIALIZED once to choose the AGP
     * ring (useAgp). A kernel without the complete module, or with the ring
     * down, refuses it: Mesa then uses PCICMD, and the refusal is an answer,
     * not the context's sticky error. */
    if(command==DRM_VIA_DMA_INIT || command==CIUKI_DRM_IOCTL_MAP || command==CIUKI_DRM_IOCTL_UNMAP) {
        int e=c->display.ioctl(c->display.opaque,(unsigned)command,data,size);
        /* fx-recland Part 2: a VIA_DMA_INITIALIZED answered 0 while the
         * device sets requests aside (a context created during a pause or
         * a loss, review r1 finding 1) is not the module's answer. Mesa
         * would take it as an initialized AGP ring (via_fb.c:88-91 useAgp)
         * and abort at its first DRM_VIA_CMDBUF_SIZE on a client without
         * one (via_ioctl.c:691-702; Linux via_dma.c refuses it). Answered
         * as a refusal: Mesa uses PCICMD, which the module serves with or
         * without the ring (via_drm/module.c pio_wire; ring_submit falls
         * back to it). */
        return !e && command==DRM_VIA_DMA_INIT && uc_lost(c) ? -EAGAIN : e;
    }
    if(command==DRM_VIA_PCICMD || command==DRM_VIA_CMDBUFFER) {
        for(struct cm_uc_texture *t=c->area->textures;t;t=t->next) {
            unsigned at=t->offset,n=t->size;
            if(c->display.upload && (!t->copy || memcmp(t->copy,c->display.framebuffer+at,n))) {
                int e=c->display.upload(c->display.opaque,at,c->display.framebuffer+at,n);
                if(e) { if(e!=-EAGAIN && e!=-EBUSY)c->cost.error=e;return e; }
                if(!t->copy) t->copy=malloc(n);
                if(!t->copy) { c->cost.error=-12;return -12; }
                memcpy(t->copy,c->display.framebuffer+at,n);c->cost.upload_bytes+=n;
            }
        }
    }
    int e=c->display.ioctl(c->display.opaque,(unsigned)command,data,size);
    if (e && e!=-EAGAIN && e!=-EBUSY) c->cost.error=e;
    if(!e && (command==DRM_VIA_PCICMD || command==DRM_VIA_CMDBUFFER) && size==sizeof(drm_via_cmdbuffer_t)) {
        const drm_via_cmdbuffer_t *b=data;
        c->cost.submissions++;c->cost.command_bytes+=b->size;
        if(c->context_live && ((struct via_context *)c->context.driverPrivate)->dmaCliprectAddr!=~0u)
            c->cost.draws++; /* upstream 3D batches, not inferred pixels */
    }
    ((drm_via_sarea_t *)((char *)c->screen.pSAREA+c->device.sarea_priv_offset))->ctxOwner=0;
    return e;
}
/* fx-recland Part 2: the interrupt answer another context of c's area had
 * (the same device client); 0 when there is none. */
static int uc_area_irq(const struct unichrome_loader_context *c) {
    for(unsigned i=0;i<16;i++)
        if(slots[i] && slots[i]!=c && slots[i]->area==c->area && slots[i]->screen_live) return slots[i]->device.irqEnabled;
    return 0;
}
static struct unichrome_loader_context *unichrome_loader_create(const struct cm_display *d,struct unichrome_loader_context *share) {
    if (!d || !d->ioctl || !d->framebuffer || !d->aperture || !d->width || !d->height ||
        d->width>2048 || d->height>2048 || (d->color_bits!=16 && d->color_bits!=32) ||
        (d->depth_bits!=16 && d->depth_bits!=24) ||
        (d->depth_bits==24 && d->stencil_bits!=8) ||
        (d->alpha_bits && (d->alpha_bits!=8 || d->color_bits!=32)) ||
        (d->stencil_bits && d->stencil_bits!=8) ||
        d->front<12288 || d->aperture_bytes<4096 ||
        d->color_pitch<d->width*(d->color_bits/8) ||
        d->depth_pitch<d->width*(d->depth_bits==16?2:4) ||
        d->aperture_pitch<d->width*4u ||
        5ull*d->aperture_pitch*d->height>d->aperture_bytes ||
        (uint64_t)d->front+(uint64_t)d->color_pitch*d->height>d->framebuffer_bytes ||
        (uint64_t)d->back+(uint64_t)d->color_pitch*d->height>d->framebuffer_bytes ||
        (uint64_t)d->depth+(uint64_t)d->depth_pitch*d->height>d->framebuffer_bytes ||
        d->texture>d->framebuffer_bytes || d->texture_bytes>d->framebuffer_bytes-d->texture)
        return NULL;
    unsigned slot; for(slot=0;slot<16 && slots[slot];slot++) {}
    if (slot==16) return NULL;
    struct unichrome_loader_context *c=calloc(1,sizeof(*c)); if (!c) return NULL;
    c->display=*d; c->slot=slot; c->screen.fd=-1;
    /* fx-recland Part 2 (review r1 finding 5): an area whose view belongs
     * to a client the kernel retired (unichrome_reopened) is joined only
     * - by a share peer's context: texture lists are per area (an ALLOCMEM
     *   is recorded on the area of the context that sent it, cm_uc_memory,
     *   and uploaded by that area's commands, unichrome_command), so the
     *   contexts of one share group stay on one area; and
     * - while the device serves no request (paused or lost): a fresh area
     *   needs the kernel's MAP and ADD_CTX, which are set aside then
     *   (fx-chromefin part 16's join, as before the landing).
     * Otherwise the context maps the live SAREA and takes the live client's
     * kernel context, so it arbitrates with the module's lock word. */
    struct cm_sarea *retired=NULL;
    if(share && share->display.framebuffer==d->framebuffer) c->area=share->area;
    else for(unsigned i=0;i<16;i++) if(slots[i] && slots[i]->display.framebuffer==d->framebuffer) {
        if(!slots[i]->area->view_retired) { c->area=slots[i]->area; break; }
        if(!retired) retired=slots[i]->area;
    }
    if(!c->area && retired && d->lost && d->lost(d->opaque)) c->area=retired;
    if(!c->area) c->area=calloc(1,sizeof(*c->area));
    if(!c->area) { free(c); return NULL; }
    c->area->refs++; slots[slot]=c;
    c->device=(VIADRIRec){.deviceID=d->chipset,.width=d->width,.height=d->height,
        .mem=d->framebuffer_bytes/1024,.bytesPerPixel=d->color_bits/8,
        .sarea_priv_offset=offsetof(struct cm_sarea,driver)-offsetof(struct cm_sarea,common),
        .fbSize=d->framebuffer_bytes,.backOffset=d->back,.depthOffset=d->depth,
        .textureOffset=d->texture,.textureSize=d->texture_bytes,.regs={1,4096}};
    c->screen.systemTime=&system_time;
    c->screen.DriverAPI=driDriverAPI;
    c->screen.ddx_version=(__DRIversion){5,0,0};
    c->screen.dri_version=(__DRIversion){4,0,0};
    c->screen.drm_version=(__DRIversion){2,11,1};
    c->platform=(struct cm_dri_device){.display=&c->display,.private=c,.command=unichrome_command,
        .lock=&c->area->common.lock.lock,.major=2,.minor=11,.patch=1,.holder=&c->area->lock};
    c->screen.fd=cm_dri_open(&c->platform);
    if(c->screen.fd<0) goto fail;
    c->screen.pSAREA=&c->area->common;
    if(!d->read_only) {
        struct ciuki_drm_map map={.bytes=8192,.prot=PROT_READ|PROT_WRITE};
        int mapped=c->area->mapped_sarea ? 0 : d->ioctl(d->opaque,CIUKI_DRM_IOCTL_MAP,&map,sizeof(map));
        if(!mapped) {
            if(!c->area->mapped_sarea) {
                if(!map.address || map.address>UINTPTR_MAX) goto fail;
                c->area->mapped_sarea=(void *)(uintptr_t)map.address;
            }
            c->mapped_sarea=c->area->mapped_sarea;
            c->screen.pSAREA=c->mapped_sarea;
            c->device.sarea_priv_offset=sizeof(drm_sarea_t);
            c->platform.lock=&((drm_sarea_t *)c->mapped_sarea)->lock.lock;
            if(!c->area->view_retired) {
                /* fx-recland Part 2 (review r1 finding 1): ADD_CTX once per
                 * area (kernel_context above). A second context created
                 * while the device pauses (a covered lease, VIA live
                 * recovery) or is lost takes the cached identity: the
                 * device would set its ADD_CTX aside and answer 0. */
                if(!c->area->kernel_context) {
                    drm_ctx_t kernel_context={0};
                    if(d->ioctl(d->opaque,DRM_IOCTL_ADD_CTX,&kernel_context,sizeof(kernel_context)) ||
                        !kernel_context.handle || kernel_context.handle>=DRM_LOCK_HELD) goto fail;
                    c->area->kernel_context=kernel_context.handle;
                }
                c->context.hHWContext=c->area->kernel_context;
                c->platform.kernel_lock=1;
            }
        }
        else if(mapped!=-EOPNOTSUPP && mapped!=-ENOTTY && mapped!=-EINVAL) goto fail;
        /* fx-chromefin part 16: views kept from a lost device go through
         * this live client. */
        if(!mapped && d->lost && pending_unmaps) sarea_unmap_pending(d->opaque);
        if(d->wait_vblank) {
            struct ciuki_drm_wait_vblank v={.type=1};
            int e=d->wait_vblank(d->opaque,&v);
            /* fx-recland Part 2: answered 0 while the device sets requests
             * aside, not the kernel's answer (ciuki_mesa.h lost): another
             * context of this area asked the same client; without one, no
             * interrupt (Mesa's VBLANK_FLAG_NO_IRQ path never waits). */
            c->device.irqEnabled=!e && d->lost && d->lost(d->opaque) ? uc_area_irq(c) : !e;
        }
    }
    c->screen.pDevPriv=&c->device; c->screen.devPrivSize=sizeof(c->device);
    c->screen.pFB=d->framebuffer; c->screen.fbSize=d->framebuffer_bytes;
    c->screen.fbWidth=d->width; c->screen.fbHeight=d->height;
    c->screen.fbStride=d->color_pitch; c->screen.fbBPP=d->color_bits;
    c->configs=driDriverAPI.InitScreen(&c->screen);
    if (!c->configs) goto fail;
    c->screen_live=1;
    struct gl_config visual={.rgbMode=GL_TRUE,.doubleBufferMode=d->double_buffer?GL_TRUE:GL_FALSE,
        .redBits=d->color_bits==16?5:8,.greenBits=d->color_bits==16?6:8,
        .blueBits=d->color_bits==16?5:8,.alphaBits=d->alpha_bits,
        .rgbBits=d->color_bits,.depthBits=d->depth_bits,.stencilBits=d->stencil_bits,
        .haveDepthBuffer=GL_TRUE,.haveStencilBuffer=d->stencil_bits?GL_TRUE:GL_FALSE};
    c->context.driScreenPriv=&c->screen;
    if(!c->platform.kernel_lock) c->context.hHWContext=slot+1;
    if (!driDriverAPI.CreateContext(API_OPENGL,&visual,&c->context,share?share->context.driverPrivate:NULL)) goto fail;
    c->context_live=1;
    ((struct via_context *)c->context.driverPrivate)->allowPageFlip=0;
    c->stamp=1; c->clip=(drm_clip_rect_t){0,0,d->width,d->height};
    c->drawable=(__DRIdrawable){.driScreenPriv=&c->screen,.driContextPriv=&c->context,
        .w=d->width,.h=d->height,.pStamp=&c->stamp,.lastStamp=1,
        .numClipRects=1,.pClipRects=&c->clip,.numBackClipRects=1,.pBackClipRects=&c->clip,
        .swap_interval=0};
    if (!driDriverAPI.CreateBuffer(&c->screen,&c->drawable,&visual,GL_FALSE)) goto fail;
    c->drawable_live=1;
    if (!unichrome_loader_make_current(c)) goto fail;
    _mesa_check_init_viewport(((struct via_context *)c->context.driverPrivate)->glCtx,d->width,d->height);
    return c;
fail:
    unichrome_loader_destroy(c); return NULL;
}
static int unichrome_loader_make_current(struct unichrome_loader_context *c) {
    if (!c) return _mesa_make_current(NULL,NULL,NULL);
    if(_mesa_get_current_context()==((struct via_context *)c->context.driverPrivate)->glCtx) return 1;
    /* Logical GL contexts can share a client file's hardware identity.
     * Switching them still loses cached device state, exactly as ctxOwner
     * loss does in viaGetLock. Keep the kernel identity for lock ownership. */
    ((struct via_context *)c->context.driverPrivate)->newEmitState=~0u;
    c->context.driDrawablePriv=&c->drawable; c->context.driReadablePriv=&c->drawable;
    int result=driDriverAPI.MakeCurrent(&c->context,&c->drawable,&c->drawable);
    /* viaMakeCurrent attaches its embedded renderbuffers after the initial
     * framebuffer resize. Give those new attachments their real dimensions;
     * otherwise swrast readback clips every row against a zero-sized buffer. */
    if(result) _mesa_resize_framebuffer(((struct via_context *)c->context.driverPrivate)->glCtx,
        c->drawable.driverPrivate,c->drawable.w,c->drawable.h);
    return result;
}
static void unichrome_loader_destroy(struct unichrome_loader_context *c) {
    if (!c) return;
    if (c->context_live) {
        struct via_context *v=c->context.driverPrivate;
        /* The DRI driver stores shared texture residency in a context's
         * intrusive lists. Rehome those nodes before that context dies;
         * the Mesa shared objects and private device allocations survive. */
        for(unsigned i=0;i<16;i++) if(slots[i] && slots[i]!=c && slots[i]->context_live) {
            struct via_context *peer=slots[i]->context.driverPrivate;
            if(peer->glCtx->Shared!=v->glCtx->Shared) continue;
            v->glCtx->Driver.Finish(v->glCtx);
            for(unsigned heap=0;heap<=VIA_MEM_SYSTEM;heap++) {
                while(!is_empty_list(&v->tex_image_list[heap])) {
                    struct via_tex_buffer *t=v->tex_image_list[heap].next;
                    move_to_tail(&peer->tex_image_list[heap],t);
                    t->lastUsed=peer->lastBreadcrumbRead-1;
                }
                v->total_alloc[heap]=0;peer->total_alloc[heap]=0;
                struct via_tex_buffer *t;
                foreach(t,&peer->tex_image_list[heap]) peer->total_alloc[heap]+=t->size;
            }
            break;
        }
        if (_mesa_get_current_context()==((struct via_context *)c->context.driverPrivate)->glCtx)
            _mesa_make_current(NULL,NULL,NULL);
        /* VIA embeds its hardware renderbuffers inside v, while the drawable
         * retains its framebuffer after DestroyContext frees v. Drop the
         * attachment references while v is alive. Keep the framebuffer shell
         * and drawable available for upstream texture/breadcrumb retirement. */
        if(c->drawable_live) {
            struct gl_framebuffer *fb=c->drawable.driverPrivate;
            for(unsigned i=0;i<BUFFER_COUNT;i++)
                if(fb->Attachment[i].Renderbuffer) _mesa_remove_renderbuffer(fb,i);
            _mesa_reference_renderbuffer(&fb->_DepthBuffer,NULL);
            _mesa_reference_renderbuffer(&fb->_StencilBuffer,NULL);
        }
        /* Mesa 7.11.2 viaCreateContext calls _math_matrix_ctr on
         * vmesa->ViewportMatrix, but viaDestroyContext frees vmesa without
         * _math_matrix_dtr (64 bytes per context, upstream leak found by
         * LeakSanitizer). Free the storage after the original teardown. */
        GLmatrix viewport=v->ViewportMatrix;
        driDriverAPI.DestroyContext(&c->context);
        _math_matrix_dtr(&viewport);
        if (c->drawable_live) driDriverAPI.DestroyBuffer(&c->drawable);
    }
    if (c->screen_live) driDriverAPI.DestroyScreen(&c->screen);
    if (c->configs) { for(unsigned i=0;c->configs[i];i++) free((void *)c->configs[i]); free(c->configs); }
    cm_dri_close(c->screen.fd);
    slots[c->slot]=NULL;
    if(c->area->lock.holder==&c->platform) c->area->lock.holder=NULL;   /* fx-recland Part 2 */
    if(!--c->area->refs) {
        if(c->area->mapped_sarea) {
            /* fx-chromefin part 16: a device that discards requests (its
             * client retired: lost, or paused) cannot unmap now; the UNMAP
             * goes through the next client of this process. */
            uintptr_t at=(uintptr_t)c->area->mapped_sarea;
            if(!sarea_unmap(c->display.opaque,c->display.ioctl,c->display.lost,at))
                sarea_unmap_later(at,c->display.ioctl,c->display.lost);
        }
        while(c->area->textures) {
            struct cm_uc_texture *t=c->area->textures;c->area->textures=t->next;
            free(t->copy);free(t);
        }
        uc_deferred_drop(c->area);   /* fx-chromefin part 17: the device's CLOSE reclaims them */
        free(c->area);
    }
    free(c);
}
static int unichrome_loader_finish(struct unichrome_loader_context *c) {
    if (!c || !unichrome_loader_make_current(c)) return -EINVAL;
    ((struct via_context *)c->context.driverPrivate)->glCtx->Driver.Finish(((struct via_context *)c->context.driverPrivate)->glCtx);
    return c->cost.error;
}
static int unichrome_loader_swap(struct unichrome_loader_context *c) {
    if (!c || !unichrome_loader_make_current(c)) return -EINVAL;
    c->platform.vblank_error=0;
    driDriverAPI.SwapBuffers(&c->drawable); return c->platform.vblank_error ? c->platform.vblank_error : c->cost.error;
}
static void unichrome_loader_get_cost(struct unichrome_loader_context *c,struct cm_cost *cost) {
    *cost=c->cost; cost->fallback_mask=((struct via_context *)c->context.driverPrivate)->Fallback;
}

int cm_uc_memory(int fd,unsigned long command,void *data)
{
    struct unichrome_loader_context *c=by_fd(fd);
    if(!c) return -19;
    drm_via_mem_t *m=data;
    unsigned op=command==DRM_IOCTL_VIA_ALLOCMEM?DRM_VIA_ALLOCMEM:
                command==DRM_IOCTL_VIA_FREEMEM?DRM_VIA_FREEMEM:~0u;
    if(op==~0u || m->type!=VIA_MEM_VIDEO) return -95;
    uc_deferred_flush(c);   /* fx-chromefin part 17 */
    int e=c->display.ioctl(c->display.opaque,op,m,sizeof(*m));if(e) return e;
    /* fx-chromefin part 17 (review r8 finding 2): a FREEMEM answered 0 while
     * the device discards or sets aside requests did not reach the kernel
     * (device.c exchange: paused, or EAGAIN/EBUSY before the dispatch).
     * Mesa forgets the block either way; the request goes again after the
     * resume (uc_deferred_flush), or is dropped with its client on a reopen
     * (unichrome_reopened) and with the device (unichrome_loader_destroy). */
    if(op==DRM_VIA_FREEMEM && uc_lost(c)) {
        struct cm_uc_free *n=malloc(sizeof(*n));
        if(n) { n->mem=*m; n->next=c->area->deferred; c->area->deferred=n; }
        /* no memory: the block stays the client's until its CLOSE, as before */
    }
    if(op==DRM_VIA_ALLOCMEM) {
        struct cm_uc_texture *t=calloc(1,sizeof(*t));
        if(!t || m->offset<c->display.texture || m->size>c->display.texture_bytes ||
           m->offset-c->display.texture>c->display.texture_bytes-m->size) {
            free(t);(void)c->display.ioctl(c->display.opaque,DRM_VIA_FREEMEM,m,sizeof(*m));return -12;
        }
        t->index=m->index;t->offset=m->offset;t->size=m->size;
        t->next=c->area->textures;c->area->textures=t;
    } else {
        struct cm_uc_texture **p=&c->area->textures;
        while(*p && (*p)->index!=m->index) p=&(*p)->next;
        if(*p) { struct cm_uc_texture *t=*p;*p=t->next;free(t->copy);free(t); }
    }
    return 0;
}
int cm_uc_draw(struct via_context *v,struct via_renderbuffer *b)
{
    struct unichrome_loader_context *c=by_fd(v->driFd);if(!c) return 0;
    const struct cm_display *d=&c->display;
    if(b==&v->front) { b->offset=d->front;b->pitch=d->color_pitch; }
    else if(b==&v->back) { b->offset=d->back;b->pitch=d->color_pitch; }
    else if(b==&v->depth) { b->offset=d->depth;b->pitch=d->depth_pitch; }
    else if(b==&v->breadcrumb) { b->offset=d->front-8192;b->pitch=256; }
    else return 0;
    b->size=b->pitch*(b==&v->breadcrumb?1:d->height);
    b->map=(char *)d->framebuffer+b->offset;b->index=0;return 1;
}
void cm_uc_front(struct via_context *v) { if(!cm_uc_draw(v,&v->front)) abort(); }
int cm_uc_idle(int fd)
{
    struct unichrome_loader_context *c=by_fd(fd);if(!c) return -19;
    return unichrome_command(c,DRM_VIA_FLUSH,NULL,0);
}
void cm_uc_yield(void) {
#ifdef CM_UC_NATIVE
    (void)usleep(1);
#else
    (void)sched_yield();
#endif
}
void cm_uc_span(struct via_context *v,int write)
{
    struct unichrome_loader_context *c=by_fd(v->driFd);if(!c) abort();
    if(!write) c->cost.software_spans++;
    if(c->display.span) {
        if(write) for(unsigned i=0;i<3;i++) {
            unsigned bpp=i==2?(c->display.depth_bits==16?2:4):c->display.color_bits/8;
            unsigned offset=i==0?c->display.front:i==1?c->display.back:c->display.depth;
            unsigned pitch=i==2?c->display.depth_pitch:c->display.color_pitch;
            for(unsigned y=0;y<c->display.height;y++)
                memcpy(c->display.aperture+(i*c->display.height+y)*c->display.aperture_pitch,
                       c->display.framebuffer+offset+y*pitch,c->display.width*bpp);
        }
        int e=c->display.span(c->display.opaque,write);if(e) { c->cost.error=e;abort(); }
        if(!write) for(unsigned i=0;i<3;i++) {
            unsigned bpp=i==2?(c->display.depth_bits==16?2:4):c->display.color_bits/8;
            unsigned offset=i==0?c->display.front:i==1?c->display.back:c->display.depth;
            unsigned pitch=i==2?c->display.depth_pitch:c->display.color_pitch;
            for(unsigned y=0;y<c->display.height;y++)
                memcpy(c->display.framebuffer+offset+y*pitch,
                       c->display.aperture+(i*c->display.height+y)*c->display.aperture_pitch,c->display.width*bpp);
        }
    }
}
static void *create(const struct cm_display *d,void *share) { return unichrome_loader_create(d,share); }
static void destroy(void *p) { unichrome_loader_destroy(p); }
static int make_current(void *p) { return unichrome_loader_make_current(p); }
static int swap(void *p) { return unichrome_loader_swap(p); }
static int finish(void *p) { return unichrome_loader_finish(p); }
static void cost(void *p,struct cm_cost *out) { unichrome_loader_get_cost(p,out); }
static int share(void *a,void *b) {
    struct unichrome_loader_context *d=a,*s=b;
    struct gl_context *dst=((struct via_context *)d->context.driverPrivate)->glCtx;
    struct gl_context *src=((struct via_context *)s->context.driverPrivate)->glCtx;
    if(dst->Shared==src->Shared) return 1;
    /* fx-recland Part 2 (review r1 finding 5): texture lists are per area
     * (unichrome_loader_create); contexts on two areas (one retired by a
     * reopen) never share objects. */
    if(d->area!=s->area) return 0;
    if(dst->Shared->RefCount!=1 || _mesa_HashFirstEntry(dst->Shared->TexObjects) ||
        _mesa_HashFirstEntry(dst->Shared->DisplayList)) return 0;
    return _mesa_share_state(dst,src);
}
extern int cm_unichrome_wire_control(void *,cm_exchange,unsigned,void *,size_t);
/* fx-chromefin part 14: the lost-device path (sdk/mesa/device.c
 * cm_device_follow; the common layer the other families use). Part 16
 * (review r7 finding 1): this is the `reopened` hook, called only after a
 * reopen; a resume of the same client (device.c resume) keeps every
 * allocation and calls only `rebound` below. The device was
 * reopened on a new kernel client: on its own lease after the kernel retired
 * the old client (an accelerator recovery stop, a mode change), or on the
 * next lease after a revoke. UniChrome texture memory is allocated by the
 * kernel DRM per client (DRM_VIA_ALLOCMEM, Linux via_mm.c on the client's
 * file); the old client's allocations ended with it (via_reclaim_buffers_
 * locked) and the new client's allocator knows none of them. So, as upstream
 * Mesa 7.11.2 via_tex.c viaSwapOutWork evicts a texture (viaMoveTexBuffers
 * to VIA_MEM_SYSTEM, the object VIA_MEM_MIXED), every card/AGP buffer of
 * the device's contexts becomes a system copy of the texels Mesa wrote (its
 * bufAddr is the device's RAM image), without a FREEMEM to the new client
 * for an index it never gave; the next use swaps it in through a new
 * ALLOCMEM (viaSwapInTexObject), which the loader uploads. Buffers waiting
 * for a breadcrumb (freed_tex_buffers) belonged to the old client: dropped
 * without FREEMEM. The old allocation records go. A context whose copy
 * cannot be allocated records -ENOMEM (its next command fails, as an
 * upload's). Hardware state is re-emitted by every command already
 * (unichrome_command clears ctxOwner), and the SAREA view stays this
 * process's (after a retirement the kernel's revoked view, a private zero
 * page: drm/shared_map.c). */
static void unichrome_reopened(void *device) {
    for(unsigned i=0;i<16;i++) {
        struct unichrome_loader_context *c=slots[i];
        if(!c || c->display.opaque!=device) continue;
        /* fx-recland Part 2 (review r1 finding 5): every area of the device
         * goes with the old client, not only the last one seen (a context
         * created after an earlier reopen has its own area, mapped and
         * ADD_CTX'd on the client retired now). Idempotent per area. */
        struct cm_sarea *area=c->area;
        if(area->mapped_sarea) area->view_retired=1;
        area->kernel_context=0;
        while(area->textures) {
            struct cm_uc_texture *t=area->textures;area->textures=t->next;
            free(t->copy);free(t);
        }
        /* fx-chromefin part 17: frees set aside for the old client name its
         * indices; its blocks went with it. */
        uc_deferred_drop(area);
        /* fx-recland: fx-chromefin part 16 keeps the retired client's view
         * (zero pages) until the context goes; fx-chromerec Part 7's kernel
         * context (ADD_CTX) went with that client, and the new client's
         * LOCK names another one (uc_via_native_lock: -EINVAL). The
         * context locks through its view from now on. */
        c->platform.kernel_lock=0;
        if(!c->context_live) continue;
        struct via_context *v=c->context.driverPrivate;
        for(unsigned heap=0;heap<VIA_MEM_SYSTEM;heap++) {
            struct via_tex_buffer *t,*next;
            foreach_s(t,next,&v->tex_image_list[heap]) {
                struct via_tex_buffer *copy=t->image ? via_alloc_texture(v,t->size,VIA_MEM_SYSTEM) : NULL;
                if(t->image && !copy) { c->cost.error=-12; continue; }
                if(copy) {
                    memcpy(copy->bufAddr,t->bufAddr,t->size);
                    copy->image=t->image; copy->image->texMem=copy;
                    copy->image->image.Data=copy->bufAddr; copy->lastUsed=t->lastUsed;
                    ((struct via_texture_object *)copy->image->image.TexObject)->memType=VIA_MEM_MIXED;
                }
                remove_from_list(t); v->total_alloc[heap]-=t->size; free(t);
            }
        }
        struct via_tex_buffer *t,*next;
        foreach_s(t,next,&v->freed_tex_buffers) {
            remove_from_list(t);
            if(t->memType==VIA_MEM_SYSTEM) free(t->bufAddr);
            v->total_alloc[t->memType]-=t->size; free(t);
        }
    }
    sarea_unmap_pending(device);   /* fx-chromefin part 16: through the new client */
}
/* fx-chromefin part 16 (review r7 finding 1): the device is admitted again on
 * the client it kept (a paused lease resumed, sdk/mesa/device.c resume) or
 * after `reopened`. Nothing to drop: every command already re-emits the
 * hardware state (unichrome_command clears ctxOwner), breadcrumbs are
 * synchronous (via_ioctl.c viaCheckBreadcrumb), the client's ALLOCMEM ranges
 * stay valid on a resume and the replay has written back the texels the
 * kernel's memory lost while covered. The FREEMEMs set aside while paused go
 * at Mesa's next entry into the loader (part 17, uc_deferred_flush), not
 * here: this hook runs inside device.c exchange. Non-NULL: the capability
 * flag of the lost-device path. */
static void unichrome_rebound(void *device) { (void)device; }
/* fx-chromefin part 16: the device's final close (sdk/mesa/device.c
 * cm_device_close, before its CLOSE): kept views go through it while its
 * client lives. Never retains the device (the entries stay process-wide). */
static int unichrome_retire(void *device) {
    if(pending_unmaps && cm_device_can_follow(device)) sarea_unmap_pending(device);
    return 0;
}
/* fx-recland Part 2 (review r1 finding 2, driver.h lock_word): the module's
 * lock word as the device's client sees it, through a context that locks
 * through the kernel (its area's live view of the client's SAREA). Every
 * live area of the device maps the same client's SAREA. */
static const volatile unsigned *unichrome_lock_word(void *device) {
    for(unsigned i=0;i<16;i++)
        if(slots[i] && slots[i]->display.opaque==device && slots[i]->platform.kernel_lock)
            return slots[i]->platform.lock;
    return NULL;
}
static int swap_interval(void *p,int interval) {
    struct unichrome_loader_context *c=p;
    if(!c || !c->screen_live) return -EINVAL;
    return cm_dri_swap_interval(&c->platform,&c->drawable,c->device.irqEnabled,interval);
}
static int wait_swap(void *p) {
    struct unichrome_loader_context *c=p;
    return cm_dri_wait_swap(&c->platform,&c->drawable);
}
const struct cm_driver cm_unichrome_driver={5,create,destroy,make_current,swap,finish,cost,cm_unichrome_wire_control,share,65536,
    unichrome_rebound, /* fx-chromefin part 14; part 16: resume and reopen */
    .swap_interval=swap_interval,.wait_swap=wait_swap,
    .retire=unichrome_retire,.reopened=unichrome_reopened, /* fx-chromefin part 16 */
    .lock_word=unichrome_lock_word, /* fx-recland Part 2 */
    .window_present=1 /* fx-gpuhist round 24: the kernel's unichrome/mesa_owner.c present_window */};
