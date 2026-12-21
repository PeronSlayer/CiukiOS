/* SPDX-License-Identifier: MIT
 * fx-i915 round 2: static DRI2 loader and libdrm personality for the
 * complete Mesa 7.11.2 classic i915 driver (gen2 runs its i830 context) and
 * libdrm 2.4.33 libdrm_intel, both compiled unchanged.
 *
 * What the X server and Linux provide to that driver, and what replaces it:
 *  - DRI2 loader (X server DRI2GetBuffersWithFormat/DRI2SwapBuffers): the
 *    adapter creates the drawable's buffers as GEM objects of the client
 *    (GEM_CREATE) and names them; getBuffers hands out those names, which
 *    the driver opens (GEM_OPEN, libdrm drm_intel_bo_gem_create_from_name)
 *    as it would the X server's. Swap flushes like glXSwapBuffers (glFlush)
 *    and asks the kernel to present the back buffer (CM_I915_PRESENT, the
 *    shared adapter's PRESENT request since round 4).
 *  - Names (round 3, gpu-platform-complete.md N5): the names live in this
 *    process only. GEM_FLINK gives an object a process-local name and
 *    GEM_OPEN of such a name answers the object's own handle with one more
 *    reference, which GEM_CLOSE drops; only the last close reaches the
 *    kernel. No global name is ever created, so the client also runs on a
 *    kernel that refuses GEM_FLINK/GEM_OPEN (the shared linuxdrm layer).
 *    Linux gives every GEM_OPEN a new handle of the same object
 *    (drm_gem.c drm_gem_open_ioctl); libdrm 2.4.33 opens a name once per
 *    buffer manager (its named list, intel_bufmgr_gem.c 838-870) and Mesa
 *    keeps one region per name (intel_context.c), so no execbuffer lists the
 *    shared handle twice.
 *  - /dev/dri/card0 (Linux v6.1.100 i915): every ioctl travels as one copied
 *    record with the Linux ioctl number (wire.h); drmIoctl's return
 *    convention (-1 and errno) is kept.
 *  - GTT maps (round 8, as Linux): drm_intel_gem_bo_map_gtt's
 *    GEM_MMAP_GTT is the kernel's (the object's mmap offset,
 *    gem/i915_gem_mman.c), and its mmap(2) of that offset on the DRM
 *    descriptor is the adapter's MAP request (CM_I915_MAP; munmap(2) is
 *    UNMAP): the module's GTT fault handler pins the object mappable with a
 *    fence register and the kernel maps the aperture frames into this
 *    process, write-combined, so a tiled object reads and writes as its
 *    linear rows through the fence (contract 19). Round 7's GTT view copy
 *    (the private GTT_COPY request) is gone.
 *  - CPU maps (GEM_MMAP's address): a private RAM copy per object. Linux
 *    maps the object's shmem file (i915_gem_mmap_ioctl); the module's
 *    objects have none (they answer -ENXIO there), so libdrm's
 *    drm_intel_bo_map gets this copy of the raw bytes (PWRITE/PREAD).
 *    Blocks the client changed are copied to the kernel object at
 *    SW_FINISH and before a request that uses it (EXECBUFFER2, SET_DOMAIN,
 *    PREAD, PWRITE); a SET_DOMAIN of an object the GPU or a GTT map may
 *    have written (a relocation write domain, a DRI2 buffer, a live GTT
 *    map) reads it back after the kernel's own wait.
 *  - Tiling (round 7): SET_TILING and GET_TILING are the kernel's
 *    (i915_gem_tiling.c); Mesa's driconf texture_tiling keeps upstream's
 *    default (true): rounds 2-6 answered TILING_NONE locally and round 6
 *    set the option false.
 * GL state, texture layout, TNL and command generation stay in Mesa. */
#include "driver.h"
#include "dri_platform.h"
#include "dri_util.h"
#include "intel_context.h"
#include "intel_screen.h"
#include "intel_bufmgr.h"
#include "i915_drm.h"
#include "wire.h"
#include "glapi/glapi.h"
#include "main/context.h"
#include "main/hash.h"
#include "math/m_matrix.h"
#include "pciaccess.h"
#include <errno.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
extern const struct __DriverAPIRec driDriverAPI;
#define BLOCK 4096u
#define CM_I915_RANGE_BYTES 65536u
/* include/uapi/asm-generic/ioctl.h: the size and the read/write encoding of
 * a Linux ioctl number (the CiukiOS sysroots have no <linux/ioctl.h>). */
#define IOC_SIZE(request) ((uint32_t)(((request) >> 16) & 0x3fffu))
#define IOC_READWRITE(nr, size) ((3u << 30) | ((uint32_t)(size) << 16) | ((uint32_t)'d' << 8) | (uint32_t)(nr))
/* A map's private copy of an object (header): data is what the client
 * sees, image the kernel's bytes as last exchanged, stale one bit per block
 * whose kernel copy is unknown. */
struct view { unsigned char *data, *image, *stale; };
struct bo {
    struct bo *next;
    uint32_t handle, size;
    uint32_t name, opens;                 /* process-local name; GEM_OPEN references */
    int named, gpu_written;
    /* raw: the CPU view (GEM_MMAP, drm_intel_bo_map: PREAD/PWRITE's raw
     * bytes). Round 8: gtt is the object's GTT map (the kernel's mapping
     * of MAP, libdrm's gtt_virtual), gtt_bytes its length. */
    struct view raw;
    void *gtt;
    uint64_t gtt_bytes, gtt_offset;       /* gtt_offset: the kernel's GEM_MMAP_GTT answer */
};
struct device {
    struct device *next;
    unsigned refs;
    struct cm_display display;
    struct cm_dri_device platform;
    __DRIscreen screen;
    const __DRIconfig **configs;
    int screen_live;
    volatile unsigned lock;
    struct bo *bos;
    uint32_t front, back, depth;              /* the DRI2 buffers: handles of the adapter */
    uint32_t front_name, back_name, depth_name;
    uint32_t next_name;
    struct cm_cost cost;
};
struct context {
    struct device *device;
    __DRIcontext context;
    __DRIdrawable drawable;
    __DRIbuffer buffers[4];
    int context_live, drawable_live;
};
static struct device *devices;
static struct device *by_fd(int fd) {
    for(struct device *d=devices;d;d=d->next) if(d->screen.fd==fd) return d;
    return NULL;
}
static struct bo *find(struct device *d,uint32_t handle) {
    for(struct bo *b=d->bos;b;b=b->next) if(b->handle==handle) return b;
    return NULL;
}
static struct bo *track(struct device *d,uint32_t handle,uint32_t size) {
    struct bo *b=find(d,handle);
    if(!b) {
        b=calloc(1,sizeof(*b));if(!b) return NULL;
        b->handle=handle;b->next=d->bos;d->bos=b;
    }
    if(size) b->size=size;
    return b;
}
static void release_view(struct view *v) {
    free(v->data);free(v->image);free(v->stale);v->data=v->image=v->stale=NULL;
}
static void release_shadow(struct bo *b) { release_view(&b->raw); }
static void forget(struct device *d,uint32_t handle) {
    for(struct bo **p=&d->bos;*p;p=&(*p)->next) if((*p)->handle==handle) {
        struct bo *b=*p;*p=b->next;release_shadow(b);free(b);return;
    }
}
/* One copied record (wire.h): the kernel's return value, 0 or -errno. */
static int call(struct device *d,uint32_t command,void *argument,uint32_t bytes) {
    if(bytes>CM_I915_ARGUMENT_MAX) return -EINVAL;
    struct cm_i915_request request={command,bytes,argument};
    return d->display.ioctl(d->display.opaque,command,&request,sizeof(request));
}
static int fatal(struct device *d,int e) { if(e && !d->cost.error) d->cost.error=e; return e; }
/* Bytes of the CPU view to or from the kernel: PWRITE/PREAD. */
static int exchange(struct device *d,struct bo *b,struct view *v,uint32_t at,uint32_t n,int write) {
    int e;
    if(write) {
        struct drm_i915_gem_pwrite w={.handle=b->handle,.offset=at,.size=n,.data_ptr=(uintptr_t)(v->data+at)};
        e=call(d,DRM_IOCTL_I915_GEM_PWRITE,&w,sizeof(w));
    } else {
        struct drm_i915_gem_pread r={.handle=b->handle,.offset=at,.size=n,.data_ptr=(uintptr_t)(v->data+at)};
        e=call(d,DRM_IOCTL_I915_GEM_PREAD,&r,sizeof(r));
    }
    if(e) return fatal(d,e);
    memcpy(v->image+at,v->data+at,n);
    if(write) d->cost.upload_bytes+=n;
    return 0;
}
/* Copy the blocks the client changed (or whose kernel copy is unknown). */
static int flush_view(struct device *d,struct bo *b,struct view *v) {
    if(!v->data) return 0;
    uint32_t start=0,run=0;
    for(uint32_t at=0;at<b->size;at+=BLOCK) {
        uint32_t n=b->size-at<BLOCK?b->size-at:BLOCK,block=at/BLOCK;
        int dirty=((v->stale[block/8]>>(block%8))&1) || memcmp(v->data+at,v->image+at,n);
        if(dirty && run && start+run==at && run+n<=CM_I915_RANGE_BYTES) run+=n;
        else if(dirty) {
            if(run) { int e=exchange(d,b,v,start,run,1);if(e) return e; }
            start=at;run=n;
        }
        if(dirty) v->stale[block/8]&=(unsigned char)~(1u<<(block%8));
    }
    return run?exchange(d,b,v,start,run,1):0;
}
static int refetch_view(struct device *d,struct bo *b,struct view *v) {
    if(!v->data) return 0;
    int e=exchange(d,b,v,0,b->size,0);
    if(e) return e;
    memset(v->stale,0,(b->size/BLOCK+8)/8);
    return 0;
}
/* The CPU view's changes to the kernel (a GTT map writes the object
 * itself). */
static int flush(struct device *d,struct bo *b) {
    return b?flush_view(d,b,&b->raw):0;
}
static int refetch(struct device *d,struct bo *b) {
    int e=refetch_view(d,b,&b->raw);
    if(!e) b->gpu_written=0;
    return e;
}
static void *view_of(struct device *d,uint32_t handle) {
    struct bo *b=find(d,handle);
    if(!b || !b->size) return NULL;
    struct view *v=&b->raw;
    if(!v->data) {
        v->data=calloc(1,b->size);v->image=calloc(1,b->size);v->stale=calloc(1,(b->size/BLOCK+8)/8);
        if(!v->data || !v->image || !v->stale || refetch_view(d,b,v)) { release_view(v);return NULL; }
    }
    return v->data;
}
static int execbuffer(struct device *d,struct drm_i915_gem_execbuffer2 *eb) {
    struct drm_i915_gem_exec_object2 *objs=(void *)(uintptr_t)eb->buffers_ptr;
    if(eb->buffer_count && !objs) return -EFAULT;
    for(uint32_t i=0;i<eb->buffer_count;i++) { int e=flush(d,find(d,objs[i].handle));if(e) return e; }
    int e=call(d,DRM_IOCTL_I915_GEM_EXECBUFFER2,eb,sizeof(*eb));
    if(e) return fatal(d,e);
    /* What the GPU may have written: every relocation target with a write
     * domain (the render and depth buffers, blit destinations). */
    for(uint32_t i=0;i<eb->buffer_count;i++) {
        struct drm_i915_gem_relocation_entry *r=(void *)(uintptr_t)objs[i].relocs_ptr;
        for(uint32_t k=0;r && k<objs[i].relocation_count;k++) if(r[k].write_domain) {
            struct drm_i915_gem_exec_object2 *t=NULL;
            for(uint32_t j=0;j<eb->buffer_count && !t;j++) if(objs[j].handle==r[k].target_handle) t=&objs[j]; /* libdrm 2.4.33: handles, no LUT */
            struct bo *b=t?find(d,t->handle):NULL;
            if(b) b->gpu_written=1;
        }
    }
    d->cost.submissions++;d->cost.command_bytes+=eb->batch_len;d->cost.draws++;
    return 0;
}
static int dispatch(struct device *d,unsigned long request,void *arg) {
    if(d->cost.error) return d->cost.error;
    switch(request) {
    case DRM_IOCTL_I915_GEM_MMAP: {
        struct drm_i915_gem_mmap *m=arg;
        void *s=view_of(d,m->handle);
        if(!s || m->offset>find(d,m->handle)->size || m->size>find(d,m->handle)->size-m->offset) return -EINVAL;
        m->addr_ptr=(uintptr_t)s+m->offset;
        return 0;
    }
    /* Round 8: GEM_MMAP_GTT (the object's mmap offset), SET_TILING and
     * GET_TILING are the kernel's (default below); a tiling change revokes
     * the object's GTT maps in the kernel (i915_gem_object_set_tiling ->
     * i915_gem_object_release_mmap_gtt) and its CPU view's changes go
     * first. */
    case DRM_IOCTL_I915_GEM_SET_TILING: {
        int e=flush(d,find(d,((struct drm_i915_gem_set_tiling *)arg)->handle));if(e) return e;
        return call(d,request,arg,IOC_SIZE(request));
    }
    case DRM_IOCTL_I915_GEM_MMAP_GTT: {
        struct drm_i915_gem_mmap_gtt *m=arg;
        int e=call(d,request,arg,IOC_SIZE(request));if(e) return e;
        struct bo *b=find(d,m->handle);
        if(b) b->gtt_offset=m->offset;
        return 0;
    }
    case DRM_IOCTL_I915_GEM_EXECBUFFER2: return execbuffer(d,arg);
    case DRM_IOCTL_I915_GEM_CREATE: {
        int e=call(d,request,arg,IOC_SIZE(request));if(e) return e;
        struct drm_i915_gem_create *c=arg;
        return track(d,c->handle,(uint32_t)c->size)?0:-ENOMEM;
    }
    case DRM_IOCTL_GEM_FLINK: {
        struct drm_gem_flink *f=arg;struct bo *b=find(d,f->handle);
        if(!b) return -ENOENT;
        if(!b->name) b->name=++d->next_name;
        f->name=b->name;return 0;
    }
    case DRM_IOCTL_GEM_OPEN: {
        struct drm_gem_open *o=arg;struct bo *b=NULL;
        for(struct bo *i=d->bos;o->name && i && !b;i=i->next) if(i->name==o->name) b=i;
        if(!b) return -ENOENT;                 /* drm_gem_open_ioctl: an unknown name */
        b->opens++;b->named=1;
        o->handle=b->handle;o->size=b->size;return 0;
    }
    case DRM_IOCTL_GEM_CLOSE: {
        struct drm_gem_close *c=arg;struct bo *b=find(d,c->handle);
        if(b && b->opens) { b->opens--;return 0; }   /* a GEM_OPEN reference: the object stays */
        forget(d,c->handle);
        return call(d,request,arg,IOC_SIZE(request));
    }
    case DRM_IOCTL_I915_GEM_SW_FINISH: {
        int e=flush(d,find(d,((struct drm_i915_gem_sw_finish *)arg)->handle));if(e) return e;
        return call(d,request,arg,IOC_SIZE(request));
    }
    case DRM_IOCTL_I915_GEM_SET_DOMAIN: {
        struct bo *b=find(d,((struct drm_i915_gem_set_domain *)arg)->handle);
        int e=b?flush(d,b):0;if(e) return e;
        e=call(d,request,arg,IOC_SIZE(request));if(e) return e;
        if(b && b->raw.data && (b->gpu_written || b->named || b->gtt)) { e=refetch(d,b);if(b->named) d->cost.software_spans++; }
        return e;
    }
    case DRM_IOCTL_I915_GEM_PREAD: {
        int e=flush(d,find(d,((struct drm_i915_gem_pread *)arg)->handle));if(e) return e;
        return call(d,request,arg,IOC_SIZE(request));
    }
    case DRM_IOCTL_I915_GEM_PWRITE: {
        struct drm_i915_gem_pwrite *w=arg;struct bo *b=find(d,w->handle);
        int e=b?flush(d,b):0;if(e) return e;
        e=call(d,request,arg,IOC_SIZE(request));if(e) return e;
        if(b && b->raw.data && w->offset<=b->size && w->size<=b->size-w->offset) {
            memcpy(b->raw.data+w->offset,(const void *)(uintptr_t)w->data_ptr,w->size);
            memcpy(b->raw.image+w->offset,b->raw.data+w->offset,w->size);
        }
        return e;
    }
    default:
        return call(d,(uint32_t)request,arg,IOC_SIZE(request));
    }
}
int cm_i915_drm_ioctl(int fd,unsigned long request,void *arg) {
    struct device *d=by_fd(fd);
    int e=!d || !arg?-EINVAL:dispatch(d,request,arg);
    if(e) { errno=-e;return -1; }
    return 0;
}
/* Round 6: the raw ioctl(2) of libdrm 2.4.33 libdrm_intel is GEM
 * SET_TILING, in drm_intel_gem_bo_set_tiling_internal (intel_bufmgr_gem.c
 * 2229-2264: open-coded instead of drmIoctl because "set_tiling is slightly
 * broken and overwrites the input on the error path"), which every tiled
 * allocation reaches: Mesa 7.11.2 asks I915_TILING_X for every texture at
 * least 64 texels wide (intel_mipmap_tree.c 121-131, use_texture_tiling).
 * It takes the personality's answer like drmIoctl (TILING_NONE, header);
 * rounds 2-5 answered ENOSYS, so such textures failed to allocate (and
 * libdrm's error path, 721-724, freed a buffer whose lists were never
 * initialised). Any other raw request fails with ENOSYS. */
int cm_i915_raw_ioctl(int fd,unsigned long request,...) {
    va_list ap;
    va_start(ap,request);
    void *arg=va_arg(ap,void *);
    va_end(ap);
    if(request==DRM_IOCTL_I915_GEM_SET_TILING) return cm_i915_drm_ioctl(fd,request,arg);
    errno=ENOSYS;return -1;
}
/* Mesa's drmCommandWriteRead(DRM_I915_GETPARAM) etc. (dri_platform.c):
 * the driver-private index becomes the Linux ioctl number. */
static int command(void *opaque,unsigned cmd,void *data,size_t size) {
    struct device *d=opaque;
    if(!data || size>CM_I915_ARGUMENT_MAX) return -EINVAL;
    unsigned long request=IOC_READWRITE(DRM_COMMAND_BASE+cmd,size);
    return d->cost.error?d->cost.error:dispatch(d,request,data);
}
/* Round 8: libdrm 2.4.33's one mmap(2) is drm_intel_gem_bo_map_gtt's, of
 * the offset GEM_MMAP_GTT gave (intel_bufmgr_gem.c 1084-1129): the
 * adapter's MAP request, whose answer is the kernel's mapping of the
 * object through the aperture. The mapping is the object's until libdrm's
 * munmap (drm_intel_gem_bo_free, before GEM_CLOSE). */
void *cm_i915_mmap(void *address,size_t size,int prot,int flags,int fd,uint64_t offset) {
    (void)address;(void)flags;
    struct device *d=by_fd(fd);
    struct bo *b=NULL;
    if(d && offset) for(struct bo *i=d->bos;i && !b;i=i->next) if(i->gtt_offset==offset) b=i;
    if(!b || !size || b->gtt) { errno=EINVAL;return (void *)(uintptr_t)-1; /* MAP_FAILED */ }
    struct cm_i915_map m={.offset=offset,.bytes=size,.prot=(uint32_t)prot};
    int e=call(d,CM_I915_MAP,&m,sizeof(m));
    if(!e && (!m.address || m.address!=(uint64_t)(uintptr_t)m.address)) e=-EINVAL;
    if(e) { errno=-e;return (void *)(uintptr_t)-1; }
    b->gtt=(void *)(uintptr_t)m.address;b->gtt_bytes=size;
    return b->gtt;
}
int cm_i915_munmap(void *address,size_t size) {
    for(struct device *d=devices;d;d=d->next) for(struct bo *b=d->bos;b;b=b->next)
        if(b->gtt && b->gtt==address) {
            if(b->gtt_bytes!=size) { errno=EINVAL;return -1; }
            struct cm_i915_unmap u={(uint64_t)(uintptr_t)address,size};
            int e=call(d,CM_I915_UNMAP,&u,sizeof(u));
            b->gtt=NULL;b->gtt_bytes=0;
            if(e) { errno=-e;return -1; }
            return 0;
        }
    for(struct device *d=devices;d;d=d->next) for(struct bo *b=d->bos;b;b=b->next)
        if(b->raw.data && b->raw.data==address) return 0;
    errno=EINVAL;return -1;
}
int pci_system_init(void) { return ENOSYS; }
void pci_system_cleanup(void) { }
struct pci_device *pci_device_find_by_slot(uint32_t domain,uint32_t bus,uint32_t dev,uint32_t func) {
    (void)domain;(void)bus;(void)dev;(void)func;return NULL;
}
int pci_device_probe(struct pci_device *p) { (void)p;return ENOSYS; }

/* ---- the DRI2 drawable buffers ------------------------------------------ */
static int named_buffer(struct device *d,uint32_t bytes,uint32_t *handle,uint32_t *name) {
    struct drm_i915_gem_create c={.size=bytes};
    int e=dispatch(d,DRM_IOCTL_I915_GEM_CREATE,&c);if(e) return e;
    struct drm_gem_flink f={.handle=c.handle};
    e=dispatch(d,DRM_IOCTL_GEM_FLINK,&f);
    if(e) { struct drm_gem_close cl={.handle=c.handle};dispatch(d,DRM_IOCTL_GEM_CLOSE,&cl);return e; }
    *handle=c.handle;*name=f.name;
    return 0;
}
static __DRIbuffer *buffers(__DRIdrawable *draw,int *width,int *height,unsigned int *attachments,int count,
                            int *out,void *loader,unsigned stride) {
    struct context *c=loader;
    if(!c || count<0 || count>4) return NULL;
    const struct cm_display *s=&c->device->display;
    struct device *d=c->device;
    /* fx-drmrender: a capability screen on a render client has no
     * window-system buffers (a Linux render node has no DRI2 drawable);
     * Mesa 7.11.2 intel_update_renderbuffers returns at a NULL getBuffers
     * (intel_context.c 311-312) and the context renders nowhere. */
    if(s->read_only) return NULL;
    for(int i=0;i<count;i++) {
        unsigned a=attachments[i*stride];
        int depth=a==__DRI_BUFFER_DEPTH || a==__DRI_BUFFER_DEPTH_STENCIL || a==__DRI_BUFFER_STENCIL;
        unsigned name=a==__DRI_BUFFER_FRONT_LEFT || a==__DRI_BUFFER_FAKE_FRONT_LEFT?d->front_name:
            a==__DRI_BUFFER_BACK_LEFT?d->back_name:depth?d->depth_name:0;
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
/* Front-buffer rendering: the client's front buffer is private; the
 * front end presents it. Copy CPU span writes. */
static void flush_front(__DRIdrawable *draw,void *loader) {
    (void)draw;struct context *c=loader;
    for(struct bo *b=c->device->bos;b;b=b->next) if(b->named) (void)flush(c->device,b);
}
static const __DRIdri2LoaderExtension loader={{__DRI_DRI2_LOADER,__DRI_DRI2_LOADER_VERSION},
    get_buffers,flush_front,get_buffers_format};
static struct gl_context *gl(struct context *c) { return c->context.driverPrivate; }
static int make_current(void *opaque) {
    struct context *c=opaque;
    if(!c) return _mesa_make_current(NULL,NULL,NULL);
    if(_mesa_get_current_context()==gl(c)) return 1;
    c->context.driDrawablePriv=&c->drawable;c->context.driReadablePriv=&c->drawable;
    return driDriverAPI.MakeCurrent(&c->context,&c->drawable,&c->drawable)?1:0;
}
static void close_handle(struct device *d,uint32_t *h) {
    if(!*h) return;
    struct drm_gem_close cl={.handle=*h};dispatch(d,DRM_IOCTL_GEM_CLOSE,&cl);*h=0;
}
static void release_device(struct device *d) {
    if(--d->refs) return;
    if(d->screen_live) driDriverAPI.DestroyScreen(&d->screen);
    if(d->configs) { for(unsigned i=0;d->configs[i];i++) free((void *)d->configs[i]);free(d->configs); }
    d->cost.error=0;
    close_handle(d,&d->front);close_handle(d,&d->back);close_handle(d,&d->depth);
    while(d->bos) { struct bo *b=d->bos;d->bos=b->next;release_shadow(b);free(b); }
    if(d->screen.fd>=0) cm_dri_close(d->screen.fd);
    for(struct device **p=&devices;*p;p=&(*p)->next) if(*p==d) { *p=d->next;break; }
    free(d);
}
static struct device *acquire_device(const struct cm_display *s) {
    for(struct device *d=devices;d;d=d->next) if(d->display.opaque==s->opaque) {
        if(d->display.chipset!=s->chipset || d->display.width!=s->width || d->display.height!=s->height) return NULL;
        d->refs++;return d;
    }
    struct device *d=calloc(1,sizeof(*d));if(!d) return NULL;
    d->refs=1;d->display=*s;d->screen.fd=-1;d->next=devices;devices=d;
    /* i915 DRM 1.6 (the version libdrm 2.4.33 and Mesa 7.11.2 expect). */
    d->platform=(struct cm_dri_device){.display=&d->display,.private=d,.command=command,.lock=&d->lock,
        .major=1,.minor=6,.patch=0};
    d->screen.fd=cm_dri_open(&d->platform);
    uint32_t zcpp=s->depth_bits==16?2:4;
    /* fx-drmrender: no DRI2 buffers for a capability screen (buffers()). */
    if(d->screen.fd<0 || (!s->read_only &&
       (named_buffer(d,s->color_pitch*s->height,&d->front,&d->front_name) ||
        named_buffer(d,s->color_pitch*s->height,&d->back,&d->back_name) ||
        named_buffer(d,s->depth_pitch*s->height,&d->depth,&d->depth_name)))) { (void)zcpp;release_device(d);return NULL; }
    d->screen.DriverAPI=driDriverAPI;d->screen.dri2.enabled=1;
    d->screen.dri2.loader=(__DRIdri2LoaderExtension *)&loader;
    d->screen.dri_version=(__DRIversion){4,0,0};d->screen.drm_version=(__DRIversion){1,6,0};
    if(!driDriverAPI.InitScreen2) { release_device(d);return NULL; }
    d->configs=driDriverAPI.InitScreen2(&d->screen);
    if(!d->configs) { release_device(d);return NULL; }
    d->screen_live=1;
    /* Round 7 (lead directive: upstream's default): the driconf options keep
     * Mesa 7.11.2's defaults, texture_tiling true (intel_screen.c 54-56;
     * the release ships no drirc, and its driconf has no chip-specific
     * default: intel_context.c 866-867 reads the option for every chip).
     * Mesa then asks X tiling for every texture at least 64 texels wide and
     * every framebuffer-object renderbuffer (intel_mipmap_tree.c 124-130,
     * intel_fbo.c 162-172); the kernel answers SET_TILING, Mesa maps those
     * objects through the GTT (intel_regions.c 121-122) and the GTT view is
     * the kernel's fence emulation (GTT_COPY, header). Round 6 set the
     * option false. */
    if(!d->screen.private) { release_device(d);return NULL; }
    return d;
}
static void destroy(void *opaque);
static void *create(const struct cm_display *s,void *sharing) {
    struct context *share=sharing;
    /* fx-drmrender: a read_only (capability) display is refused unless it
     * is a render client's (sdk/mesa/device.c render_open), on which the
     * screen is created as on a Linux render node. */
    if(!s || !s->ioctl || (s->read_only && !s->render) || !s->width || !s->height || s->width>2048 || s->height>2048 ||
       /* intel_screen.c intelInitScreen2 configs: RGB565 and XRGB/ARGB8888 with Z16 or Z24S8 */
       (s->color_bits!=16 && s->color_bits!=32) || (s->depth_bits!=16 && s->depth_bits!=24) ||
       (s->stencil_bits && (s->stencil_bits!=8 || s->depth_bits!=24)) ||
       /* fx-intelops round 6: Z24 only with S8 (intelCreateBuffer 424
        * asserts it); a Z24 visual without stencil aborted the process. */
       (s->depth_bits==24 && s->stencil_bits!=8) ||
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
    /* dri_util.c dri2CreateNewDrawable: one clip rectangle, the drawable. */
    c->drawable.pClipRects=&c->drawable.dri2.clipRect;c->drawable.pBackClipRects=&c->drawable.dri2.clipRect;
    if(!driDriverAPI.CreateBuffer(&c->device->screen,&c->drawable,&visual,GL_FALSE)) goto fail;
    c->drawable_live=1;
    if(!make_current(c) || c->device->cost.error) goto fail;
    _mesa_check_init_viewport(gl(c),s->width,s->height);
    return c;
fail:destroy(c);return NULL;
}
static void destroy(void *opaque) {
    struct context *c=opaque;if(!c) return;
    if(c->context_live) {
        struct gl_context *ctx=gl(c);
        if(_mesa_get_current_context()==ctx) _mesa_make_current(NULL,NULL,NULL);
        if(c->drawable_live) driDriverAPI.DestroyBuffer(&c->drawable);
        /* Mesa 7.11.2 teardown leak (LeakSanitizer), closed here without
         * editing upstream files, as the nouveau and radeon adapters do:
         * i830_context.c:71 and i915_context.c:118 construct
         * intel->ViewportMatrix with _math_matrix_ctr; intelDestroyContext
         * never calls _math_matrix_dtr on it. */
        _math_matrix_dtr(&intel_context(ctx)->ViewportMatrix);
        driDriverAPI.DestroyContext(&c->context);
    }
    release_device(c->device);free(c);
}
/* The X server's half (round 4): the kernel copies one of the drawable's
 * GEM buffers into the client's leased scanout (CM_I915_PRESENT, the shared
 * adapter's PRESENT request). */
static int present(struct context *c,uint32_t handle) {
    struct device *d=c->device;
    if(d->cost.error) return d->cost.error;
    flush_front(&c->drawable,c);
    const struct cm_display *s=&d->display;
    struct cm_i915_present plane={handle,0,s->color_pitch,s->width,s->height,s->color_bits/8};
    int e=call(d,CM_I915_PRESENT,&plane,sizeof(plane));
    return e?fatal(d,e):d->cost.error;
}
/* A single-buffered drawable is its front buffer: the flush that ends a
 * frame (opengl32's present of a single-buffered context finishes it) shows
 * it, as the X server shows a DRI2 front-buffer drawable after
 * flushFrontBuffer. */
static int finish(void *opaque) {
    struct context *c=opaque;if(!c || !make_current(c)) return -EINVAL;
    _mesa_Finish();
    if(!c->device->display.double_buffer) return present(c,c->device->front);
    return c->device->cost.error;
}
static int swap(void *opaque) {
    struct context *c=opaque;if(!c || !make_current(c)) return -EINVAL;
    _mesa_Flush(); /* Mesa 7.11.2 src/glx/dri2_glx.c dri2SwapBuffers: glFlush, then the server swap */
    return present(c,c->device->back);
}
/* Every swap and single-buffer flush shows its frame itself (the PRESENT
 * request above), so opengl32 sends no dispatcher PRESENT after it (the
 * cm_driver.flipped contract: the kernel's adapter has no present hook for
 * this family). fx-gpuhist round 24 (window_present below): for a window
 * drawable that PRESENT names the window's picture (the kernel's linuxdrm
 * adapter records it) and opengl32's PRESENT_WINDOW shows it in the window's
 * visible boxes (linuxdrm/adapter.h). */
static int flipped(void *opaque) { return opaque!=NULL; }
static void cost(void *opaque,struct cm_cost *out) {
    struct context *c=opaque;*out=c->device->cost;
    out->fallback_mask=(uint32_t)intel_context(gl(c))->Fallback;
}
static int share(void *a,void *b) {
    struct context *d=a,*s=b;
    if(d->device!=s->device) return 0;
    struct gl_context *dst=gl(d),*src=gl(s);
    if(dst->Shared==src->Shared) return 1;
    if(dst->Shared->RefCount!=1 || _mesa_HashFirstEntry(dst->Shared->TexObjects) || _mesa_HashFirstEntry(dst->Shared->DisplayList)) return 0;
    return _mesa_share_state(dst,src);
}
extern int cm_i915_wire_control(void *,cm_exchange,unsigned,void *,size_t);
/* No rebound: GEM objects live in the kernel client. */
const struct cm_driver cm_i915_driver={.id=CM_I915_DRIVER_ID,.create=create,.destroy=destroy,.make_current=make_current,
    .swap=swap,.finish=finish,.cost=cost,.wire_control=cm_i915_wire_control,.share=share,
    .transfer_bytes=CM_I915_RANGE_BYTES,.rebound=NULL,.lease_gamma=0,.window_present=1,.flipped=flipped,
    .render_node=1};   /* fx-drmrender: the i915 port's render minor (DRIVER_RENDER) */
