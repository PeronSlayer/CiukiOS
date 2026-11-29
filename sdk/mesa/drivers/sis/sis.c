/* SPDX-License-Identifier: MIT
 * Static DRI1 glue. Original Mesa owns all GL state and register ordering.
 * No address returned here maps MMIO or device memory. */
#include "driver.h"
#include "dri_platform.h"
#include "dri_util.h"
#include "main/context.h"
#include "main/texobj.h"
#include "sis_context.h"
#include "sis_alloc.h"
#include "sis_common.h"
#include "../../../../src/kernel/drivers/video/sis/mesa_wire.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>
extern const struct __DriverAPIRec cm_sis_driDriverAPI;
struct area { drm_sarea_t common; SISSAREAPriv driver; };
struct loader {
    struct cm_display display;
    struct cm_dri_device platform;
    __DRIscreen screen;
    __DRIcontext context;
    __DRIdrawable drawable;
    SISDRIRec device;
    struct area area;
    drm_clip_rect_t clip;
    const __DRIconfig **configs;
    unsigned stamp,count,frame;
    int screen_live,context_live,drawable_live;
    struct cm_cost cost;
    struct { unsigned offset,size; } probe_memory[64];
    struct { uint32_t count,reserved; struct cm_sis_pair pairs[CM_SIS_MAX_PAIRS]; } buffer;
};
static struct loader *slots[16];
static struct loader *lookup(sisContextPtr smesa) {
    for(unsigned i=0;i<16;i++) if(slots[i] && slots[i]->screen.fd==smesa->driFd) return slots[i];
    abort();
}
static void failed(struct loader *c,int e) { c->cost.error=e; exit(1); }
void cm_sis_flush(sisContextPtr smesa) {
    struct loader *c=lookup(smesa);
    if(c->display.read_only) { c->buffer.count=0;return; } /* Discard constructor register setup; queries grant no rendering. */
    if(!c->buffer.count) return;
    unsigned bytes=8+c->buffer.count*sizeof(struct cm_sis_pair);
    int e=c->display.ioctl(c->display.opaque,CM_SIS_SUBMIT,&c->buffer,bytes);
    if(e) failed(c,e);
    c->cost.submissions++;c->cost.command_bytes+=bytes;
    c->buffer.count=0;
}
void cm_sis_reserve(sisContextPtr smesa,unsigned n) {
    struct loader *c=lookup(smesa);
    if(n>CM_SIS_MAX_PAIRS) failed(c,-EINVAL);
    if(n>CM_SIS_MAX_PAIRS-c->buffer.count) cm_sis_flush(smesa);
}
void cm_sis_write(sisContextPtr smesa,unsigned reg,unsigned value) {
    struct loader *c=lookup(smesa);
    if(c->buffer.count==CM_SIS_MAX_PAIRS) cm_sis_flush(smesa);
    c->buffer.pairs[c->buffer.count++]=(struct cm_sis_pair){reg,value};
    if(reg==0x8a2c) c->frame=value;
    if(reg==0x8870) c->cost.draws++;
}
unsigned cm_sis_read(sisContextPtr smesa,unsigned reg) {
    struct loader *c=lookup(smesa);cm_sis_flush(smesa);
    /* Submissions finish on the bounded owner before acknowledgement. */
    if(reg==0x8240) return 0xe000ffffu;
    if(reg==0x8a2c) return c->frame;
    failed(c,-EINVAL);return 0;
}
unsigned cm_sis_front(sisContextPtr smesa) { return lookup(smesa)->display.front; }
void *cm_sis_attachment(sisContextPtr smesa,unsigned plane,unsigned bytes,void **handle) {
    struct loader *c=lookup(smesa);
    unsigned pitch=plane==2?c->display.depth_pitch:c->display.color_pitch;
    if(bytes>(uint64_t)pitch*c->display.height+20u) return NULL;
    *handle=(void *)(uintptr_t)(plane==2?(uintptr_t)-2:(uintptr_t)-1);
    return c->display.framebuffer+(plane==2?c->display.depth:c->display.back);
}
void cm_sis_texture(sisContextPtr smesa,const void *p,unsigned bytes) {
    struct loader *c=lookup(smesa);
    uintptr_t at=(uintptr_t)p-(uintptr_t)c->display.framebuffer;
    if(at<c->display.texture || bytes>c->display.texture_bytes ||
       at-c->display.texture>c->display.texture_bytes-bytes) failed(c,-EINVAL);
    if(c->display.upload) {
        int e=c->display.upload(c->display.opaque,(uint32_t)at,p,bytes);
        if(e) failed(c,e);
        c->cost.upload_bytes+=bytes;
    }
}
void cm_sis_span(sisContextPtr smesa,int write) {
    struct loader *c=lookup(smesa);
    if(!write) c->cost.software_spans++;
    if(!c->display.span) return;
    unsigned offsets[]={c->display.front,c->display.back,c->display.depth};
    unsigned plane_bytes=c->display.aperture_pitch*c->display.height;
    /* The common device owns linear attachment aliases; original SiS spans
     * use the framebuffer shadow instead. Copy only during actual swrast. */
    if(write) for(unsigned plane=0;plane<3;plane++) {
        unsigned pitch=plane==2?c->display.depth_pitch:c->display.color_pitch;
        for(unsigned y=0;y<c->display.height;y++)
            memcpy(c->display.aperture+plane*plane_bytes+y*c->display.aperture_pitch,
                   c->display.framebuffer+offsets[plane]+y*pitch,pitch);
    }
    int e=c->display.span(c->display.opaque,write);if(e) failed(c,e);
    if(!write) for(unsigned plane=0;plane<3;plane++) {
        unsigned pitch=plane==2?c->display.depth_pitch:c->display.color_pitch;
        for(unsigned y=0;y<c->display.height;y++)
            memcpy(c->display.framebuffer+offsets[plane]+y*pitch,
                   c->display.aperture+plane*plane_bytes+y*c->display.aperture_pitch,pitch);
    }
}
unsigned long cm_sis_agp_base(int fd) { (void)fd;return 0; }
/* Mesa 7.11.2 sisDeleteTexture (sis_tex.c) returns early when DriverData is
 * NULL, so _mesa_delete_texture_object never runs for the shared default
 * textures, the per-context proxy textures or any object never given an
 * image (LeakSanitizer: 8 + 8 objects per context/share group). Run the
 * original callback unchanged, then perform the core free it skipped. */
static void (*sis_upstream_delete)(struct gl_context *,struct gl_texture_object *);
static void sis_delete_texture(struct gl_context *ctx,struct gl_texture_object *t) {
    int skipped=!t->DriverData;
    sis_upstream_delete(ctx,t);
    if(skipped) _mesa_delete_texture_object(ctx,t);
}
static int command(void *p,unsigned cmd,void *data,size_t bytes) {
    struct loader *c=p;
    if(c->display.read_only) {
        /* Format probing needs only process-local texture storage. These
         * offsets address the cloned RAM framebuffer, never the device. */
        if((cmd!=DRM_SIS_FB_ALLOC && cmd!=DRM_SIS_FB_FREE) || bytes!=sizeof(drm_sis_mem_t)) return -EINVAL;
        drm_sis_mem_t *m=data;
        if(cmd==DRM_SIS_FB_FREE) {
            uintptr_t key=(uintptr_t)m->free;
            if(!key || key>64 || !c->probe_memory[key-1].size) return -EINVAL;
            c->probe_memory[key-1].size=0;return 0;
        }
        if(!m->size || m->size>c->display.texture_bytes) return -ENOMEM;
        unsigned n=((unsigned)m->size+15u)&~15u,slot,at=c->display.texture;
        for(slot=0;slot<64 && c->probe_memory[slot].size;slot++) {}
        if(slot==64) return -ENOMEM;
        for(unsigned pass=0;pass<65;pass++) {
            unsigned next=at;
            for(unsigned i=0;i<64;i++) if(c->probe_memory[i].size &&
                at<c->probe_memory[i].offset+c->probe_memory[i].size && at+n>c->probe_memory[i].offset)
                next=c->probe_memory[i].offset+c->probe_memory[i].size;
            if(next==at) break;
            at=next;
        }
        if(at-c->display.texture>c->display.texture_bytes-n) return -ENOMEM;
        c->probe_memory[slot].offset=at;c->probe_memory[slot].size=n;
        m->offset=at;m->size=n;m->free=(void *)(uintptr_t)(slot+1);return 0;
    }
    return c->display.ioctl(c->display.opaque,cmd,data,bytes);
}
static int make_current(void *p) {
    struct loader *c=p;
    if(!c) return _mesa_make_current(NULL,NULL,NULL);
    if(_mesa_get_current_context()==((sisContextPtr)c->context.driverPrivate)->glCtx) return 1;
    c->context.driDrawablePriv=&c->drawable;c->context.driReadablePriv=&c->drawable;
    return cm_sis_driDriverAPI.MakeCurrent(&c->context,&c->drawable,&c->drawable);
}
static void destroy(void *p) {
    struct loader *c=p;if(!c) return;
    if(c->context_live) {
        sisContextPtr s=c->context.driverPrivate;
        if(_mesa_get_current_context()==s->glCtx) _mesa_make_current(NULL,NULL,NULL);
        if(c->drawable_live) cm_sis_driDriverAPI.DestroyBuffer(&c->drawable);
        if(s->back.handle) sisFreeBackbuffer(s);
        if(s->depth.handle) sisFreeZStencilBuffer(s);
        driDestroyOptionCache(&s->optionCache);
        if(!s->using_agp) { free(s->vb);s->vb=NULL; }
        cm_sis_driDriverAPI.DestroyContext(&c->context);
    }
    if(c->screen_live) {
        sisScreenPtr s=c->screen.private;driDestroyOptionInfo(&s->optionCache);
        cm_sis_driDriverAPI.DestroyScreen(&c->screen);
    }
    if(c->configs) { for(unsigned i=0;c->configs[i];i++) free((void *)c->configs[i]);free(c->configs); }
    for(unsigned i=0;i<16;i++) if(slots[i]==c) slots[i]=NULL;
    cm_dri_close(c->screen.fd);free(c);
}
static void *create(const struct cm_display *d,void *share) {
    struct loader *peer=share;
    if(!d || !d->ioctl || !d->framebuffer || !d->aperture || !d->width || !d->height ||
       d->width>1024 || d->height>1024 || (d->color_bits!=16 && d->color_bits!=32) ||
       (d->depth_bits!=16 && d->depth_bits!=24) || (d->stencil_bits && d->stencil_bits!=8) ||
       (d->depth_bits==16 && d->stencil_bits) || (d->depth_bits==24 && d->stencil_bits!=8)) return NULL;
    unsigned slot;for(slot=0;slot<16 && slots[slot];slot++) {} if(slot==16) return NULL;
    struct loader *c=calloc(1,sizeof(*c));if(!c) return NULL;
    c->display=*d;c->screen.fd=-1;slots[slot]=c;
    c->device=(SISDRIRec){.regs={1,65536},.deviceID=d->chipset,.width=d->width,.height=d->height,.bytesPerPixel=d->color_bits/8};
    c->screen.DriverAPI=cm_sis_driDriverAPI;
    c->screen.ddx_version=(__DRIversion){0,8,0};c->screen.dri_version=(__DRIversion){4,0,0};
    c->screen.drm_version=(__DRIversion){1,3,0};c->screen.pSAREA=&c->area.common;
    c->screen.pDevPriv=&c->device;c->screen.devPrivSize=sizeof(c->device);
    c->screen.pFB=d->framebuffer;c->screen.fbSize=d->framebuffer_bytes;
    c->screen.fbWidth=d->width;c->screen.fbHeight=d->height;c->screen.fbStride=d->color_pitch;c->screen.fbBPP=d->color_bits;
    c->platform=(struct cm_dri_device){.display=&c->display,.private=c,.command=command,
        .lock=&c->area.common.lock.lock,.major=1,.minor=3,.patch=0};
    c->screen.fd=cm_dri_open(&c->platform);if(c->screen.fd<0) goto fail;
    c->configs=cm_sis_driDriverAPI.InitScreen(&c->screen);if(!c->configs) goto fail;c->screen_live=1;
    struct gl_config visual={.rgbMode=GL_TRUE,.doubleBufferMode=d->double_buffer,
        .redBits=d->color_bits==16?5:8,.greenBits=d->color_bits==16?6:8,.blueBits=d->color_bits==16?5:8,
        .alphaBits=d->alpha_bits,.rgbBits=d->color_bits,.depthBits=d->depth_bits,.stencilBits=d->stencil_bits,
        .haveDepthBuffer=d->depth_bits?GL_TRUE:GL_FALSE,
        .haveStencilBuffer=d->stencil_bits?GL_TRUE:GL_FALSE};
    c->context.driScreenPriv=&c->screen;c->context.hHWContext=slot+1;
    if(!cm_sis_driDriverAPI.CreateContext(API_OPENGL,&visual,&c->context,peer?peer->context.driverPrivate:NULL)) goto fail;
    c->context_live=1;
    {
        struct gl_context *gl=((sisContextPtr)c->context.driverPrivate)->glCtx;
        if(gl->Driver.DeleteTexture!=sis_delete_texture) {
            sis_upstream_delete=gl->Driver.DeleteTexture;gl->Driver.DeleteTexture=sis_delete_texture;
        }
    }
    c->stamp=1;c->clip=(drm_clip_rect_t){0,0,d->width,d->height};
    c->drawable=(__DRIdrawable){.driScreenPriv=&c->screen,.driContextPriv=&c->context,.w=d->width,.h=d->height,
        .pStamp=&c->stamp,.lastStamp=1,.numClipRects=1,.pClipRects=&c->clip,.numBackClipRects=1,.pBackClipRects=&c->clip};
    if(!cm_sis_driDriverAPI.CreateBuffer(&c->screen,&c->drawable,&visual,GL_FALSE)) goto fail;
    c->drawable_live=1;if(!make_current(c)) goto fail;
    _mesa_check_init_viewport(((sisContextPtr)c->context.driverPrivate)->glCtx,d->width,d->height);
    return c;
fail: destroy(c);return NULL;
}
static int finish(void *p) {
    struct loader *c=p;if(!c || !make_current(c)) return -EINVAL;
    sisContextPtr s=c->context.driverPrivate;s->glCtx->Driver.Finish(s->glCtx);cm_sis_flush(s);return c->cost.error;
}
static int swap(void *p) {
    struct loader *c=p;if(!c || !make_current(c)) return -EINVAL;
    cm_sis_driDriverAPI.SwapBuffers(&c->drawable);return finish(c);
}
static void cost(void *p,struct cm_cost *out) {
    struct loader *c=p;*out=c->cost;out->fallback_mask=((sisContextPtr)c->context.driverPrivate)->Fallback;
}
static int wire(void *p,cm_exchange call,unsigned cmd,void *data,size_t bytes) {
    struct ciuki_w32_render3d_args a={.kind=CIUKI_DRM_CONTROL,.resource=cmd};
    if(cmd==CM_SIS_SUBMIT) { a.bytes=bytes;return bytes<=8+CM_SIS_MAX_PAIRS*8?call(p,&a,data):-EINVAL; }
    if((cmd!=DRM_SIS_FB_ALLOC && cmd!=DRM_SIS_FB_FREE) || bytes!=sizeof(drm_sis_mem_t)) return -EINVAL;
    drm_sis_mem_t *m=data;
    if((cmd==DRM_SIS_FB_ALLOC && m->size>UINT32_MAX) || (cmd==DRM_SIS_FB_FREE && (uintptr_t)m->free>UINT32_MAX)) return -EINVAL;
    struct cm_sis_memory w={.context=m->context,.size=cmd==DRM_SIS_FB_ALLOC?m->size:0,.key=cmd==DRM_SIS_FB_FREE?(uintptr_t)m->free:0};
    a.bytes=sizeof(w);int e=call(p,&a,&w);
    if(!e && cmd==DRM_SIS_FB_ALLOC) { m->offset=a.sequence_hi;m->size=(m->size+15u)&~15ul;m->free=(void *)(uintptr_t)a.sequence_lo; }return e;
}
static int share(void *a,void *b) {
    struct loader *x=a,*y=b;return _mesa_share_state(((sisContextPtr)x->context.driverPrivate)->glCtx,((sisContextPtr)y->context.driverPrivate)->glCtx);
}
/* q3vid: no rebound (sdk/mesa/device.c cm_device_follow): SiS texture memory is allocated by the kernel DRM (SIS_FB_ALLOC): its allocator state does not move to a new lease; a context keeps its lease, as before. */
const struct cm_driver cm_sis_driver={CM_SIS_DRIVER,create,destroy,make_current,swap,finish,cost,wire,share,65536,0,
    .window_present=1 /* fx-gpuhist round 24: the kernel's sis/mesa_owner.c present_window */};
