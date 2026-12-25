/* SPDX-License-Identifier: MIT
 * fx-mesanv: static DRI2 loader and libdrm personality for the complete
 * Mesa 7.11.2 nouveau_vieux driver (NV04-NV2x) and libdrm 2.4.33
 * libdrm_nouveau, both compiled unchanged (one listed upstream backport).
 *
 * What the X server and Linux provide to that driver, and what replaces it:
 *  - DRI2 loader (X server DRI2GetBuffers/DRI2SwapBuffers): getBuffers
 *    hands out the three buffers the kernel creates at OPEN by flink name;
 *    swap flushes like glXSwapBuffers (glFlush) and asks the kernel for the
 *    DDX back-to-front copy (CM_NOUVEAU_SWAP). fx-drmrender: a capability
 *    screen on a render client gets its three buffers from this adapter
 *    instead (local_buffers), named in this process only.
 *  - /dev/dri/card0 (nouveau DRM 0.0.16): every DRM_NOUVEAU_* ioctl and the
 *    core GEM_CLOSE/FLINK/OPEN travel as one copied record (wire.h); the
 *    pointer-bearing GEM_PUSHBUF record is flattened.
 *  - mmap of a GEM object: a private RAM shadow. Blocks the client changed
 *    are copied to the kernel object at GEM_CPU_FINI and before every
 *    GEM_PUSHBUF that references the object; GEM_CPU_PREP of an object
 *    the GPU may have written (a write domain in a submission, or a DRI2
 *    buffer) reads it back after the kernel's own wait. No client maps VRAM,
 *    GART or registers.
 * GL state, texture layout, TNL and command generation stay in Mesa. */
#include "driver.h"
#include "dri_platform.h"
#include <xf86drm.h>
#include "dri_util.h"
#include "nouveau_driver.h"
#include "nouveau_context.h"
#include "nouveau_screen.h"
#include "nouveau_drmif.h"
#include "nouveau_fbo.h"
#include "nouveau_render.h"
#include "tnl/t_context.h"
#include "tnl/t_vertex.h"
#include "wire.h"
#include "glapi/glapi.h"
#include "main/context.h"
#include "main/hash.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>
extern const struct __DriverAPIRec driDriverAPI;
#define BLOCK 4096u
struct bo {
    struct bo *next;
    uint32_t handle,size;
    uint64_t map_handle;
    int named,gpu_written;
    unsigned char *shadow,*image,*stale; /* stale: kernel copy of a block unknown (1 bit per block) */
};
struct device {
    struct device *next;
    unsigned refs;
    struct cm_display display;
    struct cm_dri_device platform;
    __DRIscreen screen;
    const __DRIconfig **configs;
    int screen_live,cleanup_error;
    volatile unsigned lock;
    struct bo *bos;
    unsigned char *wire;
    size_t wire_bytes;
    struct cm_cost cost;
    /* fx-drmrender: a capability screen's own DRI2 buffers (local_buffers):
     * handles, sizes and the GEM_OPEN references libdrm holds on them. */
    uint32_t local[3],local_size[3];
    unsigned local_opens[3];
    int vblank; /* fx-gpunv A9: 0 not asked yet, 1 the kernel counts vblanks, -1 it does not */
};
struct context {
    struct device *device;
    __DRIcontext context;
    __DRIdrawable drawable;
    __DRIbuffer buffers[4];
    int context_live,drawable_live,parked;
};
static struct context *active; /* the context whose channel may hold pending BOs */
static struct device *devices;
static struct device *by_fd(int fd) {
    for(struct device *d=devices;d;d=d->next) if(d->screen.fd==fd) return d;
    return NULL;
}
static struct bo *find(struct device *d,uint32_t handle) {
    for(struct bo *b=d->bos;b;b=b->next) if(b->handle==handle) return b;
    return NULL;
}
static void release_shadow(struct bo *b) {
    free(b->shadow);free(b->image);free(b->stale);b->shadow=b->image=b->stale=NULL;
}
/* One record: payload in, payload (replies) out; data is the BO bytes of
 * BO_WRITE/BO_READ, which the wire encoder names or copies (wire.h
 * cm_nouveau_request; fx-q3cpu round 5). */
static int call_data(struct device *d,unsigned command,void *payload,uint32_t bytes,void *data,uint32_t data_bytes) {
    size_t total=sizeof(struct cm_nouveau_wire)+bytes;
    if(total>CM_NOUVEAU_WIRE_LIMIT) return -EINVAL;
    if(total>d->wire_bytes) {
        unsigned char *larger=malloc(total);if(!larger) return -ENOMEM;
        free(d->wire);d->wire=larger;d->wire_bytes=total;
    }
    struct cm_nouveau_wire *w=(void *)d->wire;
    *w=(struct cm_nouveau_wire){CM_NOUVEAU_WIRE_VERSION,command,bytes,0};
    if(bytes) memcpy(w+1,payload,bytes);
    struct cm_nouveau_request request={w,data,data_bytes};
    int e=d->display.ioctl(d->display.opaque,command,&request,sizeof(request));
    /* Upstream's void destructors discard these ioctl results. Remember
     * cleanup loss without stopping subsequent cleanup attempts. Ordinary
     * optional-query refusals must remain usable by upstream's probes. */
    if(e && (command==DRM_NOUVEAU_CHANNEL_FREE || command==DRM_NOUVEAU_GPUOBJ_FREE || command==CM_NOUVEAU_GEM_CLOSE) &&
       !d->cleanup_error) d->cleanup_error=e;
    if(!e && bytes) memcpy(payload,w+1,bytes);
    return e;
}
static int call(struct device *d,unsigned command,void *payload,uint32_t bytes) {
    return call_data(d,command,payload,bytes,NULL,0);
}
static int fatal(struct device *d,int e) { if(e && !d->cost.error) d->cost.error=e; return e; }
static int bo_write(struct device *d,struct bo *b,uint32_t at,uint32_t n) {
    struct cm_nouveau_bo_range range={b->handle,at,n,0};
    int e=call_data(d,CM_NOUVEAU_BO_WRITE,&range,sizeof(range),b->shadow+at,n);
    if(e) return fatal(d,e);
    memcpy(b->image+at,b->shadow+at,n);d->cost.upload_bytes+=n;
    return 0;
}
/* Copy the blocks the client changed (or whose kernel copy is unknown). */
static int flush(struct device *d,struct bo *b) {
    if(!b || !b->shadow) return 0;
    uint32_t start=0,run=0;
    for(uint32_t at=0;at<b->size;at+=BLOCK) {
        uint32_t n=b->size-at<BLOCK?b->size-at:BLOCK,block=at/BLOCK;
        int dirty=(b->stale[block/8]>>(block%8))&1 || memcmp(b->shadow+at,b->image+at,n);
        if(dirty && run && start+run==at && run+n<=CM_NOUVEAU_RANGE_BYTES) { run+=n; }
        else if(dirty) {
            if(run) { int e=bo_write(d,b,start,run);if(e) return e; }
            start=at;run=n;
        }
        if(dirty) b->stale[block/8]&=(unsigned char)~(1u<<(block%8));
    }
    return run?bo_write(d,b,start,run):0;
}
static int refetch(struct device *d,struct bo *b) {
    if(!b->shadow) return 0;
    int e=0;
    for(uint32_t at=0;at<b->size && !e;) {
        uint32_t n=b->size-at<CM_NOUVEAU_RANGE_BYTES?b->size-at:CM_NOUVEAU_RANGE_BYTES;
        struct cm_nouveau_bo_range range={b->handle,at,n,0};
        e=call_data(d,CM_NOUVEAU_BO_READ,&range,sizeof(range),b->shadow+at,n);
        if(!e) { memcpy(b->image+at,b->shadow+at,n);at+=n; }
    }
    if(e) return fatal(d,e);
    memset(b->stale,0,(b->size/BLOCK+8)/8);b->gpu_written=0;
    return 0;
}
static int track(struct device *d,const struct drm_nouveau_gem_info *info,int named) {
    struct bo *b=find(d,info->handle);
    if(!b) {
        b=calloc(1,sizeof(*b));if(!b) return -ENOMEM;
        b->handle=info->handle;b->next=d->bos;d->bos=b;
    }
    if(b->shadow && b->size!=info->size) return -EINVAL;
    b->size=(uint32_t)info->size;b->map_handle=info->map_handle;
    if(named) b->named=1;
    return 0;
}
static void forget(struct device *d,uint32_t handle) {
    for(struct bo **p=&d->bos;*p;p=&(*p)->next) if((*p)->handle==handle) {
        struct bo *b=*p;*p=b->next;release_shadow(b);free(b);return;
    }
}
static int pushbuf(struct device *d,struct drm_nouveau_gem_pushbuf *req) {
    /* libdrm nouveau_pushbuf_init_call sets only channel and nr_push=0; the
     * other fields are uninitialized and Linux v3.3 nouveau_gem_ioctl_pushbuf
     * never reads them then (goto out_next). Send none of them. */
    if(!req->nr_push) { req->nr_buffers=req->nr_relocs=0;req->buffers=req->relocs=req->push=0; }
    if(req->nr_buffers>NOUVEAU_GEM_MAX_BUFFERS || req->nr_relocs>NOUVEAU_GEM_MAX_RELOCS ||
       req->nr_push>NOUVEAU_GEM_MAX_PUSH) return -EINVAL;
    struct drm_nouveau_gem_pushbuf_bo *buffers=(void *)(uintptr_t)req->buffers;
    struct drm_nouveau_gem_pushbuf_reloc *relocs=(void *)(uintptr_t)req->relocs;
    struct drm_nouveau_gem_pushbuf_push *push=(void *)(uintptr_t)req->push;
    if((req->nr_buffers && !buffers) || (req->nr_relocs && !relocs) || (req->nr_push && !push)) return -EFAULT;
    if(req->nr_push) for(uint32_t i=0;i<req->nr_buffers;i++) {
        int e=flush(d,find(d,buffers[i].handle));if(e) return e;
    }
    /* fx-q3cpu round 5: the request with libdrm's own pointers; the wire
     * encoder names them (32-bit CONTROL_REF: the kernel copies the arrays
     * and writes the presumed offsets back) or flattens them (64-bit). */
    struct drm_nouveau_gem_pushbuf h=*req;
    int e=call(d,DRM_NOUVEAU_GEM_PUSHBUF,&h,sizeof(h));
    if(!e) {
        req->suffix0=h.suffix0;req->suffix1=h.suffix1;
        req->vram_available=h.vram_available;req->gart_available=h.gart_available;
        for(uint32_t i=0;i<req->nr_buffers;i++) if(buffers[i].write_domains) {
            struct bo *b=find(d,buffers[i].handle);if(b) b->gpu_written=1;
        }
        /* Linux v3.3 nouveau_gem_ioctl_pushbuf (NV04-NV2x without call
         * support) may rewrite the jump word at offset+length-8 of each
         * pushed range: that block's kernel copy is unknown afterwards. */
        for(uint32_t i=0;i<req->nr_push;i++) {
            struct bo *b=push[i].bo_index<req->nr_buffers?find(d,buffers[push[i].bo_index].handle):NULL;
            uint64_t end=push[i].offset+push[i].length;
            if(b && b->shadow && end>=8 && end<=b->size) { uint32_t block=(uint32_t)((end-8)/BLOCK);b->stale[block/8]|=(unsigned char)(1u<<(block%8)); }
            d->cost.command_bytes+=push[i].length;
        }
        if(req->nr_push) { d->cost.submissions++;d->cost.draws++; }
    }
    return e?fatal(d,e):0;
}
static const size_t record_bytes[0x45]={
    [DRM_NOUVEAU_GETPARAM]=sizeof(struct drm_nouveau_getparam),[DRM_NOUVEAU_SETPARAM]=sizeof(struct drm_nouveau_setparam),
    [DRM_NOUVEAU_CHANNEL_ALLOC]=sizeof(struct drm_nouveau_channel_alloc),[DRM_NOUVEAU_CHANNEL_FREE]=sizeof(struct drm_nouveau_channel_free),
    [DRM_NOUVEAU_GROBJ_ALLOC]=sizeof(struct drm_nouveau_grobj_alloc),[DRM_NOUVEAU_NOTIFIEROBJ_ALLOC]=sizeof(struct drm_nouveau_notifierobj_alloc),
    [DRM_NOUVEAU_GPUOBJ_FREE]=sizeof(struct drm_nouveau_gpuobj_free),[DRM_NOUVEAU_GEM_NEW]=sizeof(struct drm_nouveau_gem_new),
    [DRM_NOUVEAU_GEM_PUSHBUF]=sizeof(struct drm_nouveau_gem_pushbuf),[DRM_NOUVEAU_GEM_CPU_PREP]=sizeof(struct drm_nouveau_gem_cpu_prep),
    [DRM_NOUVEAU_GEM_CPU_FINI]=sizeof(struct drm_nouveau_gem_cpu_fini),[DRM_NOUVEAU_GEM_INFO]=sizeof(struct drm_nouveau_gem_info)};
static int command(void *opaque,unsigned cmd,void *data,size_t size) {
    struct device *d=opaque;
    if(d->cost.error) return d->cost.error;
    if(cmd>=sizeof(record_bytes)/sizeof(record_bytes[0]) || !record_bytes[cmd] || size!=record_bytes[cmd] || !data) return -EINVAL;
    if(cmd==DRM_NOUVEAU_GEM_PUSHBUF) return pushbuf(d,data);
    if(cmd==DRM_NOUVEAU_GEM_CPU_FINI) { int e=flush(d,find(d,((struct drm_nouveau_gem_cpu_fini *)data)->handle));if(e) return e; }
    int e=call(d,cmd,data,(uint32_t)size);
    if(e) return e;
    if(cmd==DRM_NOUVEAU_GEM_NEW) return track(d,&((struct drm_nouveau_gem_new *)data)->info,0);
    if(cmd==DRM_NOUVEAU_GEM_INFO) return track(d,data,0);
    if(cmd==DRM_NOUVEAU_GEM_CPU_PREP) {
        struct bo *b=find(d,((struct drm_nouveau_gem_cpu_prep *)data)->handle);
        if(b && b->shadow && (b->gpu_written || b->named)) {
            e=flush(d,b);if(!e) e=refetch(d,b);
            if(b->named) d->cost.software_spans++;
        }
    }
    return e;
}
/* fx-drmrender: a capability screen runs on a render client (Linux
 * v6.1.100 render nodes), where the kernel's DRI2 buffers (the lease
 * holder's, by flink name) cannot be opened: GEM_OPEN and GEM_FLINK are not
 * DRM_RENDER_ALLOW. Mesa 7.11.2 nouveau_vieux needs a colour buffer once
 * current (nv04_state_fb.c 62-75 marks its BO), so the adapter creates the
 * three buffers itself with GEM_NEW (DRM_RENDER_ALLOW) as the kernel creates
 * them for the lease holder (nv2d/mesa/device.c drawable_open: VRAM, the
 * 64-byte pitch, page-aligned size) and names them in this process only, as
 * the i915 adapter names its own (sdk/mesa/drivers/i915/i915.c, round 3 N5):
 * GEM_OPEN of such a name answers the object's handle with one more local
 * reference, which GEM_CLOSE drops; the adapter's own handle is closed with
 * the device. */
static int local_buffers(struct device *d) {
    const struct cm_display *s=&d->display;
    for(unsigned i=0;i<3;i++) {
        uint64_t bytes=((uint64_t)(i==2?s->depth_pitch:s->color_pitch)*s->height+4095u)&~4095ull;
        struct drm_nouveau_gem_new n={.info={.size=bytes,.domain=NOUVEAU_GEM_DOMAIN_VRAM}};
        int e=command(d,DRM_NOUVEAU_GEM_NEW,&n,sizeof(n));
        if(e) return e;
        d->local[i]=n.info.handle;d->local_size[i]=(uint32_t)n.info.size;
    }
    return 0;
}
static int local_open(struct device *d,struct drm_gem_open *o) {
    unsigned i=o->name-CM_NOUVEAU_NAME_FRONT;
    if(o->name<CM_NOUVEAU_NAME_FRONT || i>=3 || !d->local[i]) return -ENOENT;
    struct bo *b=find(d,d->local[i]);
    struct drm_nouveau_gem_info info={.handle=d->local[i],.size=d->local_size[i],.map_handle=b?b->map_handle:0};
    int e=track(d,&info,1);if(e) return e;
    o->handle=d->local[i];o->size=d->local_size[i];d->local_opens[i]++;
    return 0;
}
static void local_release(struct device *d) {
    for(unsigned i=0;i<3;i++) if(d->local[i]) {
        struct drm_gem_close c={.handle=d->local[i]};
        forget(d,c.handle);(void)call(d,CM_NOUVEAU_GEM_CLOSE,&c,sizeof(c));
        d->local[i]=0;d->local_opens[i]=0;
    }
}
int cm_nouveau_drm_ioctl(int fd,unsigned long request,void *arg) {
    struct device *d=by_fd(fd);
    if(!d || !arg) return -EINVAL;
    if(d->cost.error) return d->cost.error;
    if(request==DRM_IOCTL_GEM_CLOSE) {
        struct drm_gem_close *c=arg;
        for(unsigned i=0;i<3;i++)   /* fx-drmrender: a local name's reference (local_open) */
            if(d->local[i] && c->handle==d->local[i] && d->local_opens[i]) { d->local_opens[i]--;return 0; }
        forget(d,c->handle);
        return call(d,CM_NOUVEAU_GEM_CLOSE,c,sizeof(*c));
    }
    if(request==DRM_IOCTL_GEM_FLINK) return call(d,CM_NOUVEAU_GEM_FLINK,arg,sizeof(struct drm_gem_flink));
    if(request==DRM_IOCTL_GEM_OPEN) {
        struct drm_gem_open *o=arg;
        if(d->display.read_only) return local_open(d,o);   /* fx-drmrender */
        int e=call(d,CM_NOUVEAU_GEM_OPEN,o,sizeof(*o));if(e) return e;
        struct drm_nouveau_gem_info info={.handle=o->handle,.size=o->size};
        return track(d,&info,1);
    }
    return -EINVAL;
}
/* nouveau_device_open(busid) is never used: the device is the front end's. */
int cm_nouveau_drm_open(const char *name,const char *busid) { (void)name;(void)busid;return -ENODEV; }
int cm_nouveau_drm_close(int fd) { (void)fd;return -ENODEV; }
int cm_nouveau_drm_create_context(int fd,drm_context_t *handle) { (void)fd;(void)handle;return -ENODEV; }
int cm_nouveau_drm_destroy_context(int fd,drm_context_t handle) { (void)fd;(void)handle;return -ENODEV; }
void *cm_nouveau_mmap(void *address,size_t size,int prot,int flags,int fd,uint64_t offset) {
    (void)address;(void)prot;(void)flags;
    struct device *d=by_fd(fd);struct bo *b=NULL;
    if(d) for(b=d->bos;b && !(b->map_handle==offset && b->map_handle);b=b->next) {}
    if(!b || b->shadow || !size || size>b->size) { errno=EINVAL;return (void *)(uintptr_t)-1; /* MAP_FAILED */ }
    b->shadow=calloc(1,b->size);b->image=calloc(1,b->size);b->stale=calloc(1,(b->size/BLOCK+8)/8);
    if(!b->shadow || !b->image || !b->stale || refetch(d,b)) { release_shadow(b);errno=ENOMEM;return (void *)(uintptr_t)-1; }
    return b->shadow;
}
int cm_nouveau_munmap(void *address,size_t size) {
    (void)size;
    for(struct device *d=devices;d;d=d->next) for(struct bo *b=d->bos;b;b=b->next)
        if(b->shadow && b->shadow==address) { release_shadow(b);return 0; }
    return -1;
}
static __DRIbuffer *buffers(__DRIdrawable *draw,int *width,int *height,unsigned int *attachments,int count,
                            int *out,void *loader,unsigned stride) {
    struct context *c=loader;
    if(!c || count<0 || count>4) return NULL;
    const struct cm_display *s=&c->device->display;
    /* fx-drmrender: on a capability screen the names are the adapter's
     * own (local_buffers, local_open). */
    for(int i=0;i<count;i++) {
        unsigned a=attachments[i*stride];
        int depth=a==__DRI_BUFFER_DEPTH || a==__DRI_BUFFER_DEPTH_STENCIL || a==__DRI_BUFFER_STENCIL;
        unsigned name=a==__DRI_BUFFER_FRONT_LEFT || a==__DRI_BUFFER_FAKE_FRONT_LEFT?CM_NOUVEAU_NAME_FRONT:
            a==__DRI_BUFFER_BACK_LEFT?CM_NOUVEAU_NAME_BACK:depth?CM_NOUVEAU_NAME_DEPTH:0;
        if(!name) return NULL;
        c->buffers[i]=(__DRIbuffer){.attachment=a,.name=name,.pitch=depth?s->depth_pitch:s->color_pitch,
            .cpp=depth?(s->depth_bits==16?2:4):s->color_bits/8};
    }
    *width=(int)s->width;*height=(int)s->height;*out=count;(void)draw;
    return c->buffers;
}
static __DRIbuffer *get_buffers(__DRIdrawable *draw,int *w,int *h,unsigned int *a,int count,int *out,void *loader) {
    return buffers(draw,w,h,a,count,out,loader,1);
}
static __DRIbuffer *get_buffers_format(__DRIdrawable *draw,int *w,int *h,unsigned int *a,int count,int *out,void *loader) {
    return buffers(draw,w,h,a,count,out,loader,2);
}
/* Front-buffer rendering: the client's front buffer is private; the WGL
 * front end presents it (cm_device_present_plane). Copy CPU span writes. */
static void flush_front(__DRIdrawable *draw,void *loader) {
    (void)draw;struct context *c=loader;
    for(struct bo *b=c->device->bos;b;b=b->next) if(b->named) (void)flush(c->device,b);
}
static const __DRIdri2LoaderExtension loader={{__DRI_DRI2_LOADER,__DRI_DRI2_LOADER_VERSION},
    get_buffers,flush_front,get_buffers_format};
static struct gl_context *gl(struct context *c) { return c->context.driverPrivate; }
/* libdrm 2.4.33 tracks one pending validation entry per BO (nvbo->pending,
 * nouveau_bo_emit_buffer), and Mesa's flush callback
 * (nouveau_channel_flush_notify, nv04_channel_flush_notify) re-emits every
 * bound BO into the ring right after each submission, so a context's
 * textures and surfaces always stay pending in its own channel's list. When
 * a second context of the share group emits the same texture, libdrm
 * returns the first channel's entry and computes an index into the wrong
 * list (found by the WGL share-group test: bo_index 0xcccccc03). DRI2 on
 * Linux has the same exposure; this glue keeps the invariant that only the
 * current context has pending BOs: switching away flushes the outgoing
 * context's vertices, then submits its ring with the re-emission suppressed
 * (every pending entry is released); the driver's own flush_notify runs
 * when that context is current again, emitting exactly what it would have
 * emitted after that submission. */
static void park(struct context *c) {
    struct gl_context *ctx=gl(c);
    struct nouveau_channel *chan=context_chan(ctx);
    if(!chan) return;
    if(_mesa_get_current_context()==ctx) { FLUSH_VERTICES(ctx,0);FIRE_RING(chan); }
    void (*notify)(struct nouveau_channel *)=chan->flush_notify;
    chan->flush_notify=NULL;FIRE_RING(chan);chan->flush_notify=notify;
    c->parked=1;
}
static int make_current(void *opaque) {
    struct context *c=opaque;
    if(active && active!=c && active->context_live) park(active);
    active=c;
    if(!c) return _mesa_make_current(NULL,NULL,NULL);
    if(_mesa_get_current_context()==gl(c)) return 1;
    c->context.driDrawablePriv=&c->drawable;c->context.driReadablePriv=&c->drawable;
    if(!driDriverAPI.MakeCurrent(&c->context,&c->drawable,&c->drawable)) return 0;
    struct nouveau_channel *chan=context_chan(gl(c));
    if(c->parked && chan && chan->flush_notify) chan->flush_notify(chan);
    c->parked=0;
    return 1;
}
static int release_device(struct device *d) {
    if(--d->refs) return d->cleanup_error ? d->cleanup_error : d->cost.error;
    if(d->screen_live) driDriverAPI.DestroyScreen(&d->screen);
    if(d->configs) { for(unsigned i=0;d->configs[i];i++) free((void *)d->configs[i]);free(d->configs); }
    if(d->screen.fd>=0) local_release(d);   /* fx-drmrender */
    while(d->bos) { struct bo *b=d->bos;d->bos=b->next;release_shadow(b);free(b); }
    if(d->screen.fd>=0) cm_dri_close(d->screen.fd);
    for(struct device **p=&devices;*p;p=&(*p)->next) if(*p==d) { *p=d->next;break; }
    int e=d->cleanup_error ? d->cleanup_error : d->cost.error;
    free(d->wire);free(d);
    return e;
}
static struct device *acquire_device(const struct cm_display *s) {
    for(struct device *d=devices;d;d=d->next) if(d->display.opaque==s->opaque) {
        if(d->display.chipset!=s->chipset || d->display.width!=s->width || d->display.height!=s->height) return NULL;
        d->refs++;return d;
    }
    struct device *d=calloc(1,sizeof(*d));if(!d) return NULL;
    d->refs=1;d->display=*s;d->screen.fd=-1;d->next=devices;devices=d;
    d->platform=(struct cm_dri_device){.display=&d->display,.private=d,.command=command,.lock=&d->lock,
        .major=0,.minor=0,.patch=16}; /* nouveau DRM 0.0.16, libdrm nouveau_device_open_existing */
    d->screen.fd=cm_dri_open(&d->platform);
    d->screen.DriverAPI=driDriverAPI;d->screen.dri2.enabled=1;
    d->screen.dri2.loader=(__DRIdri2LoaderExtension *)&loader;
    d->screen.dri_version=(__DRIversion){4,0,0};d->screen.drm_version=(__DRIversion){0,0,16};
    if(d->screen.fd<0 || !driDriverAPI.InitScreen2 || (s->read_only && local_buffers(d))) { release_device(d);return NULL; }
    d->configs=driDriverAPI.InitScreen2(&d->screen);
    if(!d->configs) { release_device(d);return NULL; }
    d->screen_live=1;
    return d;
}
static void destroy(void *opaque);
static void *create(const struct cm_display *s,void *sharing) {
    struct context *share=sharing;
    /* fx-drmrender: a read_only (capability) display is refused unless it
     * is a render client's (sdk/mesa/device.c render_open). */
    if(!s || !s->ioctl || (s->read_only && !s->render) || !s->width || !s->height || s->width>2048 || s->height>2048 ||
       /* nouveau_get_configs: RGB565, XRGB8888 and ARGB8888 with Z16, Z24 or Z24S8 */
       (s->color_bits!=16 && s->color_bits!=32) || (s->depth_bits!=16 && s->depth_bits!=24) ||
       (s->stencil_bits && (s->stencil_bits!=8 || s->depth_bits!=24)) ||
       (s->alpha_bits && (s->alpha_bits!=8 || s->color_bits!=32)) ||
       s->color_pitch<s->width*(s->color_bits/8) || s->depth_pitch<s->width*(s->depth_bits==16?2:4) ||
       (s->color_pitch|s->depth_pitch)%64) return NULL;
    struct context *c=calloc(1,sizeof(*c));if(!c) return NULL;
    c->device=acquire_device(s);
    if(!c->device || (share && share->device!=c->device)) { if(c->device) release_device(c->device);free(c);return NULL; }
    struct gl_config visual={.rgbMode=GL_TRUE,.doubleBufferMode=s->double_buffer?GL_TRUE:GL_FALSE,
        .redBits=s->color_bits==16?5:8,.greenBits=s->color_bits==16?6:8,.blueBits=s->color_bits==16?5:8,
        .alphaBits=s->alpha_bits,.rgbBits=s->color_bits,.depthBits=s->depth_bits,.stencilBits=s->stencil_bits,
        .haveDepthBuffer=GL_TRUE,.haveStencilBuffer=s->stencil_bits?GL_TRUE:GL_FALSE};
    c->context.driScreenPriv=&c->device->screen;c->context.loaderPrivate=c;
    if(!driDriverAPI.CreateContext(API_OPENGL,&visual,&c->context,share?share->context.driverPrivate:NULL)) goto fail;
    c->context_live=1;
    c->drawable=(__DRIdrawable){.driScreenPriv=&c->device->screen,.driContextPriv=&c->context,.loaderPrivate=c,
        .w=(int)s->width,.h=(int)s->height,.refcount=1};
    c->drawable.dri2.stamp=1;c->drawable.pStamp=&c->drawable.dri2.stamp;c->drawable.lastStamp=0;
    if(!driDriverAPI.CreateBuffer(&c->device->screen,&c->drawable,&visual,GL_FALSE)) goto fail;
    c->drawable_live=1;
    if(!make_current(c) || c->device->cost.error) goto fail;
    _mesa_check_init_viewport(gl(c),s->width,s->height);
    return c;
fail:destroy(c);return NULL;
}
/* Mesa 7.11.2 nouveau_vieux teardown leaks (LeakSanitizer), closed here
 * without editing upstream files, as the Radeon port does:
 *  - nv04_render_init and nouveau_swtnl_t.c swtnl_init allocate the TNL
 *    vertex store with _tnl_init_vertices; neither nv04_render_destroy nor
 *    swtnl_destroy calls _tnl_free_vertices (_tnl_DestroyContext does not);
 *  - nouveau_vbo_t.c vbo_destroy is empty: in VBO mode render->attrs[] and
 *    render->ib keep the references vbo_bind_vertices took (scratch BOs and
 *    the vbo module's buffer object) for its dirty check;
 *  - nv10_state_fb.c/nv20_state_fb.c setup_hierz_buffer keeps the
 *    hierarchical-Z BO in the window-system framebuffer, which the default
 *    framebuffer destructor frees without releasing it.
 * Called with the context no longer current, before DestroyBuffer and
 * DestroyContext. Each context owns its drawable and window-system
 * framebuffer (no other context binds it), so its hierarchical-Z buffer
 * dies with it; the unbound context's own references go in DestroyContext. */
static void release_upstream_leaks(struct context *c) {
    struct gl_context *ctx=gl(c);
    struct nouveau_render_state *render=to_render_state(ctx);
    nouveau_bo_ref(NULL,&render->ib.bo);
    for(unsigned i=0;i<VERT_ATTRIB_MAX;i++) nouveau_bo_ref(NULL,&render->attrs[i].bo);
    if(TNL_CONTEXT(ctx)) _tnl_free_vertices(ctx);
    struct gl_framebuffer *fb=c->drawable.driverPrivate;
    if(c->drawable_live && fb) nouveau_bo_ref(NULL,&to_nouveau_framebuffer(fb)->hierz.bo);
}
static void destroy(void *opaque) {
    struct context *c=opaque;if(!c) return;
    if(c->context_live) {
        struct gl_context *ctx=gl(c);
        if(_mesa_get_current_context()==ctx) _mesa_make_current(NULL,NULL,NULL);
        if(active==c) active=NULL;
        release_upstream_leaks(c);
        if(c->drawable_live) driDriverAPI.DestroyBuffer(&c->drawable);
        /* Mesa 7.11.2 nv04_context_destroy frees the 3D objects with
         * nouveau_grobj_free, which clears the pointer and then fires the
         * ring; the flush callback (nv04_channel_flush_notify) re-emits
         * TEX_OBJ state through nv04_context_engine and dereferences the
         * freed engine (NULL). libdrm's own nouveau_channel_free clears
         * flush_notify before its final flush; nothing is re-emitted for a
         * context being destroyed, so the notification ends here. */
        struct nouveau_channel *chan=context_chan(ctx);
        if(chan) chan->flush_notify=NULL;
        driDriverAPI.DestroyContext(&c->context);
    }
    release_device(c->device);free(c);
}
static int finish(void *opaque) {
    struct context *c=opaque;if(!c || !make_current(c)) return -EINVAL;
    _mesa_Finish();return c->device->cost.error;
}
/* fx-gpunv A9: swap control. Upstream the DRI2 swap interval is the X
 * server's: DRI2SwapInterval stores it and DRI2SwapBuffers (xserver
 * 1.11.0 hw/xfree86/dri2/dri2.c 845-887) schedules the swap at
 * last_swap_target + swap_interval, re-based on the CRTC's current MSC,
 * through the DDX's drmWaitVBlank (xf86-video-nouveau 1.0.1
 * nouveau_dri2.c nouveau_dri2_schedule_swap). Here the kernel performs
 * the DRI2 copy (CM_NOUVEAU_SWAP), so the client waits before it with
 * Mesa 7.11.2's own driWaitForVBlank (common/vblank.c 369-437: deadline =
 * last vblank + interval, the same arithmetic) on DRM_IOCTL_WAIT_VBLANK
 * of the Linux 3.3 port (drm_irq.c drm_wait_vblank). Linux 3.3 nouveau
 * installs its interrupt at load (nouveau_irq.c 117 drm_irq_install,
 * nouveau_display.c 320 drm_vblank_init). */
/* Linux 3.3 nouveau has no IRQ_NR GETPARAM; the DDX learns it from its
 * first drmWaitVBlank (nouveau_dri2.c nouveau_dri2_schedule_swap "first
 * get vblank counter failed", then the swap blits unsynchronised), which
 * drm_wait_vblank answers -EINVAL without an installed interrupt
 * (drm_irq.c 1160) and the CiukiOS owner -EOPNOTSUPP without a vblank
 * path. The same RELATIVE 0 query decides here, once per DRI screen; a
 * transient refusal is asked again. */
static unsigned vblank_irq(struct device *d) {
    if(!d->vblank) {
        drmVBlank vbl={0}; vbl.request.type=DRM_VBLANK_RELATIVE;
        int e=d->display.wait_vblank && !d->display.read_only ? drmWaitVBlank(d->screen.fd,&vbl) : -ENOTSUP;
        if(!e) d->vblank=1;
        else if(e==-ENOTSUP || e==-EINVAL || e==-ENODEV || e==-EBUSY) d->vblank=-1;
    }
    return d->vblank>0;
}
static int wait_swap(void *opaque) {
    struct context *c=opaque;
    return c ? cm_dri_wait_swap(&c->device->platform,&c->drawable) : -EINVAL;
}
static int swap_interval(void *opaque,int interval) {
    struct context *c=opaque;
    return c ? cm_dri_swap_interval(&c->device->platform,&c->drawable,vblank_irq(c->device),interval) : -EINVAL;
}
static int swap(void *opaque) {
    struct context *c=opaque;if(!c || !make_current(c)) return -EINVAL;
    _mesa_Flush(); /* Mesa 7.11.2 src/glx/dri2_glx.c dri2SwapBuffers: glFlush, then the server swap */
    struct device *d=c->device;
    if(d->cost.error) return d->cost.error;
    flush_front(&c->drawable,c);
    int waited=cm_dri_wait_swap(&d->platform,&c->drawable);   /* fx-gpunv A9: no-op at interval 0 */
    struct cm_nouveau_bo_range plane={CM_NOUVEAU_NAME_BACK,0,0,0};
    int e=call(d,CM_NOUVEAU_SWAP,&plane,sizeof(plane));
    return e?fatal(d,e):waited?waited:d->cost.error;
}
static void cost(void *opaque,struct cm_cost *out) {
    struct context *c=opaque;*out=c->device->cost;
    out->fallback_mask=(uint32_t)to_nouveau_context(gl(c))->fallback;
}
static int share(void *a,void *b) {
    struct context *d=a,*s=b;
    if(d->device!=s->device) return 0;
    struct gl_context *dst=gl(d),*src=gl(s);
    if(dst->Shared==src->Shared) return 1;
    if(dst->Shared->RefCount!=1 || _mesa_HashFirstEntry(dst->Shared->TexObjects) || _mesa_HashFirstEntry(dst->Shared->DisplayList)) return 0;
    return _mesa_share_state(dst,src);
}
extern int cm_nouveau_wire_control(void *,cm_exchange,unsigned,void *,size_t);
extern int cm_nouveau_admission_bootstrap(const struct cm_display *);
static int bootstrap(const struct cm_display *s) {
    cm_platform_initialize();
    /* Hold the original DRI screen while the disposable GL context is
     * destroyed, so late channel/BO cleanup errors remain observable. */
    struct device *d=acquire_device(s);
    int e=d ? cm_nouveau_admission_bootstrap(s) : -EIO;
    int cleanup=d ? release_device(d) : 0;
    if(cleanup) e=cleanup;
    /* The DRI screen is gone before committing: its void destructors may
     * have failed a last channel/BO ioctl. Use the still-live transport,
     * not a freed screen. A failed result is sticky for this boot. */
    struct { struct cm_nouveau_wire header; int32_t result; } result={
        {CM_NOUVEAU_WIRE_VERSION,CM_NOUVEAU_ADMISSION,sizeof(int32_t),0},e};
    struct cm_nouveau_request request={&result.header,NULL,0};
    int committed=s->ioctl(s->opaque,CM_NOUVEAU_ADMISSION,&request,sizeof(request));
    return e ? e : committed;
}
/* No rebound: GEM objects live in the kernel client; a new lease would need
 * the kernel to recreate them (cm_device_follow keeps the original lease). */
const struct cm_driver cm_nouveau_driver={CM_NOUVEAU_DRIVER_ID,create,destroy,make_current,swap,finish,cost,
    cm_nouveau_wire_control,share,CM_NOUVEAU_RANGE_BYTES,0,.bootstrap=bootstrap,
    .swap_interval=swap_interval,.wait_swap=wait_swap, /* fx-gpunv A9 */
    .window_present=1 /* fx-gpuhist round 24: the kernel's nv2d/mesa_owner.c present_window */,
    /* fx-drmrender: a capability device asks for a render client; the
     * kernel's nv2d/mesa_owner.c (Linux 3.3 nouveau, one borrowed client)
     * has no render minor yet and answers EOPNOTSUPP, so the probe stays
     * refused there until it has one. */
    .render_node=1};
