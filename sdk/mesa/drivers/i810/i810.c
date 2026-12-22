/* SPDX-License-Identifier: MIT
 * Static DRI loader and copied SAREA/vertex-buffer personality. */
#include "driver.h"
#include "dri_platform.h"
#include "ciuki_i810.h"
#include "i810_dri.h"
#include "i810context.h"
#define CM_I810_USER 1
#include "wire.h"
#include "glx_wire.h"
#include "main/context.h"
#include "main/framebuffer.h"
#include "drirenderbuffer.h"
#include "i810span.h"
#include "utils.h"
#include "math/m_matrix.h"
#include "main/hash.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>
extern const struct __DriverAPIRec cm_i810_driDriverAPI;
struct shared_area { unsigned refs; drm_sarea_t common; I810SAREARec driver; };
struct texture_group { unsigned refs; driTexHeap *heap; driTextureObject swapped; };
struct loader {
    struct cm_display display;
    struct cm_dri_device platform;
    __DRIscreen screen;
    __DRIcontext context;
    __DRIdrawable drawable;
    I810DRIRec device;
    struct shared_area *area;
    struct texture_group *textures;
    drm_clip_rect_t clip;
    const __DRIconfig **configs;
    unsigned slot,stamp;
    int screen_live,context_live,drawable_live;
    int remote;
    uint32_t remote_context, remote_draw, remote_epoch, remote_connection;
    unsigned char dma[4104];
    struct cm_cost cost;
};
static struct loader *slots[16];
static struct loader *by_fd(int fd) {
    for(unsigned i=0;i<16;i++) if(slots[i] && slots[i]->screen.fd==fd) return slots[i];
    return NULL;
}
/* Each request is copied through the authenticated DRM file. The kernel
 * retains DRI resources; these calls never publish a process address. */
static int remote_call(struct loader *c,unsigned op,struct cm_i810_glx_wire *reply) {
    struct cm_i810_glx_wire w={.version=CM_I810_GLX_VERSION,.op=op,.context=c->remote_context,
        .draw=c->remote_draw,.read=c->remote_draw,.width=c->display.width,.height=c->display.height,.format=(c->display.double_buffer?1u:0u)|(c->display.stencil_bits<<8)};
    int e=c->display.ioctl(c->display.opaque,CM_I810_GLX_COMMAND,&w,sizeof(w));
    if(!e && reply)*reply=w;
    return e;
}
static int remote_configs(struct loader *c) {
        unsigned n=0;while(c->configs[n])n++;
        if(!n || n>256)return -EINVAL;
        unsigned bytes=sizeof(struct cm_i810_glx_wire)+n*sizeof(struct cm_i810_glx_config);
        struct cm_i810_glx_wire *w=calloc(1,bytes);if(!w)return -ENOMEM;
        w->version=CM_I810_GLX_VERSION;w->op=CM_GLX_CONFIG;w->config_count=n;
        struct cm_i810_glx_config *configs=(void *)(w+1);
        for(unsigned i=0;i<n;i++) {
            const struct gl_config *v=&c->configs[i]->modes;
            configs[i]=(struct cm_i810_glx_config){.red=v->redBits,.green=v->greenBits,.blue=v->blueBits,.alpha=v->alphaBits,
                .depth=v->depthBits,.stencil=v->stencilBits,.double_buffer=v->doubleBufferMode,
                .accum_red=v->accumRedBits,.accum_green=v->accumGreenBits,.accum_blue=v->accumBlueBits,.accum_alpha=v->accumAlphaBits,
                .rating=v->visualRating,.transparent=v->transparentPixel};
        }
        int e=c->display.ioctl(c->display.opaque,CM_I810_GLX_COMMAND,w,bytes);free(w);if(e)return e;
    return 0;
}
static int command(void *ctx,unsigned cmd,void *data,size_t bytes) {
    struct loader *c=ctx;
    if(cmd==DRM_I810_GETBUF && bytes==sizeof(drmI810DMA) && data) {
        *(drmI810DMA *)data=(drmI810DMA){.virtual=c->dma,.request_idx=0,.request_size=4096,.granted=1};
        return 0;
    }
    if(cmd==DRM_I810_DOCOPY && !bytes) return 0;
    unsigned vb=0;
    if(cmd==DRM_I810_VERTEX) {
        if(bytes!=sizeof(drmI810Vertex) || !data) return -EINVAL;
        drmI810Vertex *v=data;
        if(v->idx || v->used<0 || v->used>4096 || (v->used&3)) return -EINVAL;
        vb=(unsigned)v->used;
    } else if(cmd==DRM_I810_CLEAR) {
        if(bytes!=sizeof(drmI810Clear) || !data) return -EINVAL;
    } else if((cmd!=DRM_I810_SWAP && cmd!=DRM_I810_GETAGE && cmd!=DRM_I810_FLUSH && cmd!=DRM_I810_FLIP) || bytes) return -EINVAL;
    unsigned size=sizeof(struct cm_i810_wire)+vb;
    struct cm_i810_wire *w=calloc(1,size);
    if(!w) { fputs("Out of memory.\n",stderr); exit(1); }
    _Static_assert(sizeof(w->state)==sizeof(c->area->driver),"original SAREA layout");
    memcpy(&w->state,&c->area->driver,sizeof(w->state));
    if(cmd==DRM_I810_VERTEX) {
        memcpy(&w->vertex,data,sizeof(w->vertex));w->vertex_bytes=vb;
        memcpy(w+1,c->dma,vb);
    }
    if(cmd==DRM_I810_CLEAR) memcpy(&w->clear,data,sizeof(w->clear));
    int e=c->display.ioctl(c->display.opaque,cmd,w,size);
    if(!e) {
        c->area->driver.last_dispatch=w->state.last_dispatch;
        c->area->driver.last_enqueue=w->state.last_enqueue;
        c->area->driver.last_quiescent=w->state.last_quiescent;
        /* fx-intelops round 4: I810_FLIP's page, read by i810PageFlip from the SAREA. */
        c->area->driver.pf_active=w->state.pf_active;
        c->area->driver.pf_current_page=w->state.pf_current_page;
        if(vb) { c->cost.draws++;c->cost.vertex_bytes+=vb; }
        if(cmd==DRM_I810_VERTEX || cmd==DRM_I810_CLEAR || cmd==DRM_I810_SWAP || cmd==DRM_I810_FLIP) {
            c->cost.submissions++;c->cost.command_bytes+=size;
        }
    }
    free(w);
    if(e) { c->cost.error=e;fprintf(stderr,"copied submission returned %d\n",e);exit(1); }
    return e;
}
int cm_i810_command_none(int fd,unsigned long cmd) {
    struct loader *c=by_fd(fd);return c?command(c,(unsigned)cmd,NULL,0):-ENODEV;
}
int cm_i810_map(int fd,drm_handle_t handle,drmSize bytes,drmAddressPtr out) {
    struct loader *c=by_fd(fd);if(!c || !out) return -EINVAL;
    unsigned plane=c->display.aperture_pitch*c->display.height;
    if(handle==1 && bytes<=plane) *out=c->display.aperture+plane;
    else if(handle==2 && bytes<=plane) *out=c->display.aperture+2*plane;
    else if(handle==3 && bytes<=c->display.texture_bytes) *out=c->display.framebuffer+c->display.texture;
    else return -EINVAL;
    return 0;
}
void cm_i810_texture(int fd,unsigned at,unsigned bytes) {
    struct loader *c=by_fd(fd);
    if(!c || at<c->display.texture || bytes>c->display.texture_bytes ||
       at-c->display.texture>c->display.texture_bytes-bytes) { fputs("Invalid texture upload\n",stderr);exit(1); }
    if(c->display.upload) {
        int e=c->display.upload(c->display.opaque,at,c->display.framebuffer+at,bytes);
        if(e) { c->cost.error=e;exit(1); }
        c->cost.upload_bytes+=bytes;
    }
}
void cm_i810_span(int fd,int write) {
    struct loader *c=by_fd(fd);if(!c) return;
    if(!write)c->cost.software_spans++;
    if(c->display.span && (c->cost.error=c->display.span(c->display.opaque,write))) exit(1);
}
static int make_current(void *ctx) {
    struct loader *c=ctx;
    struct gl_context *old=_mesa_get_current_context();
    struct loader *previous=NULL;
    for(unsigned i=0;i<16;i++)if(slots[i] && slots[i]->context_live &&
        ((i810ContextPtr)slots[i]->context.driverPrivate)->glCtx==old)previous=slots[i];
    if(previous && previous!=c) {
        if(!cm_i810_driDriverAPI.UnbindContext(&previous->context))return 0;
        if(previous->remote && remote_call(previous,CM_GLX_UNBIND,NULL)) {
            if(!c)_mesa_make_current(NULL,NULL,NULL);return 0;
        }
    }
    if(!c)return _mesa_make_current(NULL,NULL,NULL);
    if(c->textures)c->textures->heap->driverContext=c->context.driverPrivate;
    if(old==((i810ContextPtr)c->context.driverPrivate)->glCtx)return 1;
    c->context.driDrawablePriv=&c->drawable;c->context.driReadablePriv=&c->drawable;
    if(!cm_i810_driDriverAPI.MakeCurrent(&c->context,&c->drawable,&c->drawable))return 0;
    if(c->remote && remote_call(c,CM_GLX_BIND,NULL)) {
        cm_i810_driDriverAPI.UnbindContext(&c->context);_mesa_make_current(NULL,NULL,NULL);return 0;
    }
    return 1;
}
static void destroy(void *ctx) {
    struct loader *c=ctx;if(!c)return;
    if(c->context_live) {
        if(_mesa_get_current_context()==((i810ContextPtr)c->context.driverPrivate)->glCtx) (void)make_current(NULL);
        if(c->drawable_live)cm_i810_driDriverAPI.DestroyBuffer(&c->drawable);
        i810ContextPtr driver=c->context.driverPrivate;
        driTexHeap *heap=driver->texture_heaps[0];
        /* DRI1 ties texture heap ownership to a context, but WGL groups can
         * outlive that context. Keep one heap and stable swapped-list head
         * per shared group, with a live callback context. */
        /* A failed create before the group was installed still owns a
         * heap whose swapped-list head is embedded in this driver context.
         * Retire that unpublished heap while its original head is alive. */
        if(!c->textures) {driDestroyTextureHeap(heap);driver->texture_heaps[0]=NULL;heap=NULL;}
        driver->nr_heaps=0;
        /* Mesa 7.11.2 i810CreateContext calls _math_matrix_ctr on
         * imesa->ViewportMatrix, but i810DestroyContext frees imesa without
         * _math_matrix_dtr (64 bytes per context, upstream leak found by
         * LeakSanitizer). Free the storage after the original teardown. */
        GLmatrix viewport=driver->ViewportMatrix;
        cm_i810_driDriverAPI.DestroyContext(&c->context);
        _math_matrix_dtr(&viewport);
        if(c->textures && --c->textures->refs) {
            for(unsigned i=0;i<16;i++) if(slots[i] && slots[i]!=c && slots[i]->textures==c->textures)
                heap->driverContext=slots[i]->context.driverPrivate;
        } else if(c->textures) {
            heap->driverContext=NULL;driDestroyTextureHeap(heap);free(c->textures);
        }
    }
    if(c->remote) {
        /* Real Mesa destruction completed above; pending failed creations
         * use the same path to roll the native DRI records back. */
        if(c->remote_context)(void)remote_call(c,CM_GLX_CONTEXT_DESTROY,NULL);
        if(c->remote_draw)(void)remote_call(c,CM_GLX_DRAWABLE_DESTROY,NULL);
    }
    /* Upstream never frees its aligned DMA-buffer descriptor array. */
    if(c->screen.private) {
        i810ScreenPrivate *s=c->screen.private;
        if(s->bufs) { _mesa_align_free(s->bufs->list);_mesa_align_free(s->bufs);s->bufs=NULL; }
    }
    if(c->screen.private)cm_i810_driDriverAPI.DestroyScreen(&c->screen);
    if(c->configs) { for(unsigned i=0;c->configs[i];i++)free((void *)c->configs[i]);free(c->configs); }
    cm_dri_close(c->screen.fd);slots[c->slot]=NULL;
    if(c->area && !--c->area->refs)free(c->area);
    free(c);
}
static void *create(const struct cm_display *d,void *shared) {
    if(!d || !d->ioctl || !d->framebuffer || !d->aperture || !d->width || !d->height ||
       d->width>2048 || d->height>2048 || d->color_bits!=16 || d->depth_bits!=16 || d->alpha_bits ||
       (d->stencil_bits && d->stencil_bits!=8) ||
       (d->color_pitch!=512 && d->color_pitch!=1024 && d->color_pitch!=2048 && d->color_pitch!=4096) ||
       d->depth_pitch!=d->color_pitch || d->texture>d->framebuffer_bytes ||
       d->texture_bytes>d->framebuffer_bytes-d->texture) return NULL;
    unsigned slot;for(slot=0;slot<16 && slots[slot];slot++){} if(slot==16)return NULL;
    struct loader *c=calloc(1,sizeof(*c));if(!c)return NULL;
    c->display=*d;c->slot=slot;c->screen.fd=-1;
    for(unsigned i=0;i<16;i++)if(slots[i] && slots[i]->display.framebuffer==d->framebuffer)c->area=slots[i]->area;
    if(!c->area)c->area=calloc(1,sizeof(*c->area));
    if(!c->area){free(c);return NULL;}c->area->refs++;slots[slot]=c;
    unsigned pitch_bits=d->color_pitch==512?0:d->color_pitch==1024?1:d->color_pitch==2048?2:3;
    unsigned plane=d->aperture_pitch*d->height;
    c->device=(I810DRIRec){.deviceID=d->chipset,.width=d->width,.height=d->height,
        .mem=d->framebuffer_bytes/1024,.cpp=2,.bitsPerPixel=16,.fbOffset=d->front,.fbStride=d->color_pitch,
        .backOffset=d->back,.depthOffset=d->depth,.auxPitch=d->color_pitch,.auxPitchBits=pitch_bits,
        .textureOffset=d->texture,.textureSize=d->texture_bytes,.logTextureGranularity=16,
        .backbuffer=1,.backbufferSize=plane,.depthbuffer=2,.depthbufferSize=plane,.textures=3,
        .sarea_priv_offset=offsetof(struct shared_area,driver)-offsetof(struct shared_area,common)};
    c->screen.DriverAPI=cm_i810_driDriverAPI;
    c->screen.ddx_version=(__DRIversion){1,0,0};c->screen.dri_version=(__DRIversion){4,0,0};c->screen.drm_version=(__DRIversion){1,4,0};
    c->platform=(struct cm_dri_device){.display=&c->display,.private=c,.command=command,.lock=&c->area->common.lock.lock,.major=1,.minor=4};
    c->screen.fd=cm_dri_open(&c->platform);if(c->screen.fd<0)goto fail;
    c->screen.pSAREA=&c->area->common;c->screen.pDevPriv=&c->device;c->screen.devPrivSize=sizeof(c->device);
    c->screen.pFB=d->aperture;c->screen.fbSize=plane;c->screen.fbWidth=d->width;c->screen.fbHeight=d->height;c->screen.fbStride=d->color_pitch;c->screen.fbBPP=16;
    c->configs=cm_i810_driDriverAPI.InitScreen(&c->screen);if(!c->configs)goto fail;c->screen_live=1;
    ((i810ScreenPrivate *)c->screen.private)->backPitch=d->aperture_pitch;
    struct gl_config visual={.rgbMode=GL_TRUE,.haveDepthBuffer=GL_TRUE,.haveStencilBuffer=d->stencil_bits?GL_TRUE:GL_FALSE,.doubleBufferMode=d->double_buffer?GL_TRUE:GL_FALSE,.redBits=5,.greenBits=6,.blueBits=5,.rgbBits=16,.depthBits=16,.stencilBits=d->stencil_bits};
    struct loader *share=shared;c->context.driScreenPriv=&c->screen;c->context.hHWContext=slot+1;
    struct cm_i810_glx_wire reply;
    /* A QUERY capability context has no DRM file and may perform no
     * hardware operation. It still uses the real Mesa visual/context API. */
    int hello=d->read_only?-EOPNOTSUPP:remote_call(c,CM_GLX_HELLO,&reply);
    if(hello && hello!=-EOPNOTSUPP)goto fail;
    c->remote=!hello;
    if(c->remote) {c->remote_epoch=reply.epoch;c->remote_connection=reply.connection;}
    if(c->remote && reply.hardware && remote_configs(c))goto fail;
    if(c->remote) {
        if(remote_call(c,CM_GLX_CONTEXT,&reply))goto fail;
        c->remote_context=reply.context;c->context.hHWContext=reply.hardware;
    }
    if(!cm_i810_driDriverAPI.CreateContext(API_OPENGL,&visual,&c->context,share?share->context.driverPrivate:NULL))goto fail;c->context_live=1;
    if(c->remote && remote_call(c,CM_GLX_CONTEXT_COMMIT,NULL))goto fail;
    i810ContextPtr driver=c->context.driverPrivate;
    if(share) {
        driDestroyTextureHeap(driver->texture_heaps[0]);c->textures=share->textures;
    } else {
        c->textures=calloc(1,sizeof(*c->textures));if(!c->textures)goto fail;
        c->textures->heap=driver->texture_heaps[0];make_empty_list(&c->textures->swapped);
    }
    c->textures->refs++;driver->texture_heaps[0]=c->textures->heap;
    c->textures->heap->driverContext=driver;c->textures->heap->swapped_objects=&c->textures->swapped;
    c->stamp=1;c->clip=(drm_clip_rect_t){0,0,d->width,d->height};
    c->drawable=(__DRIdrawable){.driScreenPriv=&c->screen,.driContextPriv=&c->context,.w=d->width,.h=d->height,.pStamp=&c->stamp,.lastStamp=1,
        .numClipRects=1,.pClipRects=&c->clip,.numBackClipRects=1,.pBackClipRects=&c->clip,.swap_interval=0};
    if(c->remote) {
        if(remote_call(c,CM_GLX_DRAWABLE,&reply))goto fail;
        c->remote_draw=reply.draw;c->drawable.index=reply.hardware;
    }
    if(!cm_i810_driDriverAPI.CreateBuffer(&c->screen,&c->drawable,&visual,GL_FALSE))goto fail;c->drawable_live=1;
    if(c->remote && remote_call(c,CM_GLX_DRAWABLE_COMMIT,NULL))goto fail;
    /* driNewRenderbuffer resolves cpp=2 to GL_RGB/RGB565, but the original
     * i810 span installer only recognizes GL_RGBA for its RGB565 callbacks.
     * Install those upstream callbacks without changing the actual format. */
    struct gl_framebuffer *fb=c->drawable.driverPrivate;
    for(unsigned i=BUFFER_FRONT_LEFT;i<=BUFFER_BACK_LEFT;i++) {
        struct gl_renderbuffer *rb=fb->Attachment[i].Renderbuffer;
        if(rb && rb->Format==MESA_FORMAT_RGB565 && !rb->GetRow) {
            GLenum format=rb->InternalFormat;rb->InternalFormat=GL_RGBA;
            i810SetSpanFunctions((driRenderbuffer *)rb,&visual);
            rb->InternalFormat=format;
        }
    }
    if(!make_current(c))goto fail;
    _mesa_check_init_viewport(((i810ContextPtr)c->context.driverPrivate)->glCtx,d->width,d->height);
    return c;
fail:destroy(c);return NULL;
}
static int finish(void *ctx) { struct loader *c=ctx;if(!make_current(c))return -EINVAL;glFinish();return c->cost.error; }
static int swap(void *ctx) { struct loader *c=ctx;if(!make_current(c))return -EINVAL;cm_i810_driDriverAPI.SwapBuffers(&c->drawable);
    if(!c->cost.error && c->remote)c->cost.error=remote_call(c,CM_GLX_SWAP,NULL);
    return c->cost.error; }
static void cost(void *ctx,struct cm_cost *out) { struct loader *c=ctx;*out=c->cost;out->fallback_mask=((i810ContextPtr)c->context.driverPrivate)->Fallback; }
static int share(void *a,void *b) {
    struct gl_context *dst=((i810ContextPtr)((struct loader *)a)->context.driverPrivate)->glCtx;
    struct gl_context *src=((i810ContextPtr)((struct loader *)b)->context.driverPrivate)->glCtx;
    if(dst->Shared==src->Shared)return 1;
    if(dst->Shared->RefCount!=1 || _mesa_HashFirstEntry(dst->Shared->TexObjects) || _mesa_HashFirstEntry(dst->Shared->DisplayList))return 0;
    if(!_mesa_share_state(dst,src))return 0;
    struct loader *d=a,*s=b;
    i810ContextPtr driver=d->context.driverPrivate;
    struct texture_group *old=d->textures;
    if(!--old->refs) {old->heap->driverContext=NULL;driDestroyTextureHeap(old->heap);free(old);}
    d->textures=s->textures;d->textures->refs++;driver->texture_heaps[0]=d->textures->heap;
    d->textures->heap->driverContext=driver;
    return 1;
}
extern int cm_i810_wire_control(void *,cm_exchange,unsigned,void *,size_t);
/* q3vid: admitted again (sdk/mesa/device.c): a paused lease resumed on the
 * client it kept, or reopened on the program's next lease
 * (cm_device_follow). Textures reach the device through display.upload
 * (cm_i810_texture) and were written again from the RAM image; the SAREA
 * dispatch ages are copied from each kernel answer, so they follow the new
 * device. The next submission's contended lock re-emits the state.
 * fx-chromefin part 16 (review r7 finding 1): all of it holds for a resume
 * as for a reopen; nothing belongs to a new client only (no reopened). */
static void rebound(void *device) {
    for(unsigned i=0;i<16;i++) {
        struct loader *c=slots[i];
        if(!c || c->display.opaque!=device || c->display.read_only) continue;
        c->cost.error=0; c->area->common.lock.lock=0;
        if(c->remote) {
            struct cm_i810_glx_wire reply;
            int e=remote_call(c,CM_GLX_HELLO,&reply);
            if(e){c->cost.error=e;continue;}
            if(reply.epoch==c->remote_epoch && reply.connection==c->remote_connection)continue;
            c->remote_context=c->remote_draw=0;
            if(reply.hardware && (e=remote_configs(c)))goto refused;
            uint32_t epoch=reply.epoch,connection=reply.connection;
            if((e=remote_call(c,CM_GLX_CONTEXT,&reply)))goto refused;
            c->remote_context=reply.context;c->context.hHWContext=reply.hardware;
            ((i810ContextPtr)c->context.driverPrivate)->hHWContext=reply.hardware;
            if((e=remote_call(c,CM_GLX_CONTEXT_COMMIT,NULL)))goto refused;
            if((e=remote_call(c,CM_GLX_DRAWABLE,&reply)))goto refused;
            c->remote_draw=reply.draw;c->drawable.index=reply.hardware;
            if((e=remote_call(c,CM_GLX_DRAWABLE_COMMIT,NULL)))goto refused;
            if(_mesa_get_current_context()==((i810ContextPtr)c->context.driverPrivate)->glCtx) {
                if(!cm_i810_driDriverAPI.UnbindContext(&c->context) ||
                   !cm_i810_driDriverAPI.MakeCurrent(&c->context,&c->drawable,&c->drawable)){e=-EIO;goto refused;}
                if((e=remote_call(c,CM_GLX_BIND,NULL)))goto refused;
            }
            c->remote_epoch=epoch;c->remote_connection=connection;
            continue;
refused:
            if(c->remote_context)(void)remote_call(c,CM_GLX_CONTEXT_DESTROY,NULL);
            if(c->remote_draw)(void)remote_call(c,CM_GLX_DRAWABLE_DESTROY,NULL);
            c->remote_context=c->remote_draw=0;c->cost.error=e;
        }
    }
}
const struct cm_driver cm_i810_driver={4,create,destroy,make_current,swap,finish,cost,cm_i810_wire_control,share,65536,rebound,
    .window_present=1 /* fx-gpuhist round 24: the kernel's i810/mesa_drm.c present_window */};
