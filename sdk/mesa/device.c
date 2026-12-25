/* SPDX-License-Identifier: MIT
 * No client GPU mapping: texture dirtiness uploads only the changed object;
 * software span access synchronizes attachments only when Mesa requests it. */
#include "device.h"
#include "driver.h"
#include <ciuki/present_abi.h>
#include <stdlib.h>
#include <string.h>
#include <sched.h>
#include <time.h>
#ifndef CIUKI_MESA_PE
#include <sys/mman.h>
#endif
struct cm_device {
    struct cm_device *retained_next;
    int retained;
    const struct cm_driver *driver;
    cm_exchange exchange;
    void *opaque;
    struct ciuki_w32_render3d_args request;
    struct ciuki_drm_info info;
    struct cm_display display;
    unsigned char *scratch;
    unsigned char *staging; /* fx-q3mesa3: retained wire record (cm_device_staging) */
    size_t staging_bytes;
    int error,probe;
    /* fx-drmrender: a capability device's render client is open (request
     * carries its token, generation and handle). */
    int render;
    int bootstrapped;
    /* q3vid: the lease this device was opened on is gone (cm_device_follow). */
    int lost;
    int paused,restoring;
    int replaying; /* fx-intelops round 9: inside a claimed heap's replay */
    unsigned rebinds;
    uint32_t refused_token,refused_generation; /* a lease whose layout differs: not reopened again */
    int last_follow_error;
    uint64_t replayed_bytes;
    unsigned presents;
    unsigned char *touched[2]; /* 64 KiB granules of the card / AGP texture heaps ever uploaded */
    /* fx-anim3d: lazily committed RAM images (cm_device_open_lazy): their
     * mapping sizes, and whether the aperture became accessible. */
    int lazy,aperture_ready;
    size_t framebuffer_map,aperture_map;
    /* fx-i740 round 5: the sparse AGP image (cm_driver.agp_sparse): which
     * granules are backed, how many bytes, and (native) the backed prefix. */
    int agp_sparse;
    unsigned char *agp_backed;
    uint64_t agp_backed_bytes;
    size_t agp_prefix;
    /* fx-recland Part 2 (review r1 finding 2): inside control() for the
     * family's DRM core LOCK (1) or UNLOCK (2) (cm_driver.lock_word). */
    unsigned lock_request;
};
static struct cm_device *retained_devices;
static void drain_retained(struct cm_device *except);
/* fx-anim3d: the RAM images of a lazy device. Native: one anonymous mapping,
 * inaccessible (no backing reserved, CiukiOS execution ABI: PROT_NONE may
 * omit backing until access is enabled) except [rw_first, bytes). */
static void *image_map(size_t bytes,size_t rw_first)
{
#ifndef CIUKI_MESA_PE
    void *p=mmap(NULL,bytes,PROT_NONE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
    if(p==MAP_FAILED) return NULL;
    rw_first&=~(size_t)4095u;
    if(rw_first<bytes && mprotect((unsigned char *)p+rw_first,bytes-rw_first,PROT_READ|PROT_WRITE)) { munmap(p,bytes); return NULL; }
    return p;
#else
    (void)rw_first; return calloc(1,bytes);
#endif
}
static void image_unmap(void *p,size_t bytes)
{
    if(!p) return;
#ifndef CIUKI_MESA_PE
    munmap(p,bytes);
#else
    (void)bytes; free(p);
#endif
}
#define CM_GRANULE 65536u
/* fx-i740 round 5 (lead decision 2026-11-28 round 5 item 3): the AGP heap's
 * RAM image of a family that writes it only through display.upload
 * (cm_driver.agp_sparse) is sparse, so a heap as large as Intel's budget
 * (RAM less 12 MiB, i740_agp_texture_budget) costs nothing until textures
 * use it. The address space of the whole heap is reserved at open; a 64 KiB
 * granule (the replay bitmap's) is backed before its first upload:
 *  - PE modules (the Gallium PE profile, ciukigl-*.dll): VirtualAlloc
 *    MEM_RESERVE for the heap, MEM_COMMIT per granule; the kernel coalesces
 *    adjacent committed extents of one allocation (proc/uaddr.c
 *    w32_coalesce) and Win32 extents are outside the native mapping cap;
 *  - native processes: an anonymous PROT_NONE mapping (execution-abi.md F2:
 *    PROT_NONE may omit backing until mprotect), whose backed part is a
 *    prefix grown geometrically (at least doubling, granule-rounded): native
 *    extents are never merged and a process has at most CIUKI_MAPPING_MAX
 *    (256) of them, so per-granule protections would exhaust them; the
 *    doubling keeps a heap to about a dozen extents at less than twice the
 *    highest granule written (the textures' first-fit allocator keeps the
 *    used part low);
 *  - the classic WGL PE build (CIUKI_MESA_PE, no sparse family): calloc. */
#if defined(CIUKI_GALLIUM_PE)
typedef unsigned long cm_dword;
__declspec(dllimport) void *__stdcall VirtualAlloc(void *,size_t,cm_dword,cm_dword);
__declspec(dllimport) int __stdcall VirtualFree(void *,size_t,cm_dword);
#endif
static unsigned char *agp_sparse_reserve(size_t bytes)
{
#if defined(CIUKI_GALLIUM_PE)
    return VirtualAlloc(NULL,bytes,0x2000u /* MEM_RESERVE */,0x01u /* PAGE_NOACCESS */);
#elif !defined(CIUKI_MESA_PE)
    void *p=mmap(NULL,bytes,PROT_NONE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
    return p==MAP_FAILED?NULL:p;
#else
    return calloc(1,bytes);
#endif
}
static void agp_sparse_release(unsigned char *p,size_t bytes)
{
    if(!p) return;
#if defined(CIUKI_GALLIUM_PE)
    (void)bytes; VirtualFree(p,0,0x8000u /* MEM_RELEASE */);
#elif !defined(CIUKI_MESA_PE)
    munmap(p,bytes);
#else
    (void)bytes; free(p);
#endif
}
/* Backs every granule of [offset, offset+bytes) of the heap; -12 (the
 * kernel's ENOMEM, as every device error) when the process has no memory
 * left for it, nothing marked then. */
static int agp_sparse_back(struct cm_device *d,uint32_t offset,uint32_t bytes)
{
    uint32_t size=d->info.agp_texture_bytes;
    if(!bytes) return 0;
    uint32_t first=offset/CM_GRANULE,last=(offset+bytes-1)/CM_GRANULE;
#if !defined(CIUKI_GALLIUM_PE) && !defined(CIUKI_MESA_PE)
    size_t want=(size_t)(last+1)*CM_GRANULE;
    if(want>size) want=size;
    if(want>d->agp_prefix) {
        size_t grow=d->agp_prefix*2;
        if(grow<want) grow=want;
        grow=(grow+CM_GRANULE-1)&~(size_t)(CM_GRANULE-1);
        if(grow>size) grow=size;
        if(mprotect(d->display.agp+d->agp_prefix,grow-d->agp_prefix,PROT_READ|PROT_WRITE)) return -12;
        d->agp_prefix=grow;
    }
#endif
    for(uint32_t g=first;g<=last;g++) {
        if(d->agp_backed[g/8]&(1u<<(g%8))) continue;
        uint32_t at=g*CM_GRANULE,n=size-at<CM_GRANULE?size-at:CM_GRANULE;
#if defined(CIUKI_GALLIUM_PE)
        if(!VirtualAlloc(d->display.agp+at,n,0x1000u /* MEM_COMMIT */,0x04u /* PAGE_READWRITE */)) return -12;
#endif
        d->agp_backed[g/8]|=(unsigned char)(1u<<(g%8));
        d->agp_backed_bytes+=n;
    }
    return 0;
}
uint64_t cm_device_agp_backed(const struct cm_device *d)
{
    if(!d) return 0;
    return d->agp_sparse?d->agp_backed_bytes:(d->display.agp?d->info.agp_texture_bytes:0);
}
static int aperture_access(struct cm_device *d)
{
    if(!d->lazy || d->aperture_ready) return 0;
#ifndef CIUKI_MESA_PE
    if(mprotect(d->display.aperture,d->aperture_map,PROT_READ|PROT_WRITE)) return -12;
#endif
    d->aperture_ready=1; return 0;
}
/* q3vid: a DRM operation on a lease that is no longer the display's (the
 * kernel's EACCES: w32_render3d_call display_present_drm_live, drm_dispatch
 * token/generation) is lock contention, not a device failure. On Linux a DRI1
 * client never reaches the DRM without the hardware lock: while the X server
 * is switched away (VT switch) it holds the lock and the client sleeps in
 * drmGetLock (libdrm xf86drm.c, Mesa 7.11.2 savage_xmesa.c savageGetLock),
 * so the upstream drivers treat every ioctl error as fatal and call exit(1)
 * (savageioctl.c savageFlushCmdBufLocked "cmdbuf ioctl returned",
 * savageEmitEventLocked, savageWaitEvent). A Win32 game cannot sleep there:
 * its activation (the lease's return) comes through its own message loop.
 * So while the lease is gone the device does no hardware work and reports
 * success, as a DRI1 client whose work never reached the chip; the program's
 * next lease of the same layout reopens it (cm_device_follow). Only for a
 * family that can restore its device memory on the new lease
 * (cm_driver.rebound); the others keep the error, as before. */
static int lease_bound(unsigned kind) {
    return kind!=CIUKI_DRM_OPEN && kind!=CIUKI_DRM_QUERY && kind!=CIUKI_DRM_CLOSE;
}
static int replay(struct cm_device *d);
/* fx-recland Part 2 (review r1 finding 2): Linux include/uapi/drm/drm.h
 * DRM_IOCTL_LOCK DRM_IOW(0x2a, struct drm_lock), DRM_IOCTL_UNLOCK
 * DRM_IOW(0x2b, struct drm_lock), _DRM_LOCK_HELD, _DRM_LOCK_CONT. */
#define CM_DRM_CORE_LOCK 0x4008642au
#define CM_DRM_CORE_UNLOCK 0x4008642bu
#define CM_LOCK_HELD 0x80000000u
#define CM_LOCK_CONT 0x40000000u
/* An EAGAIN/EBUSY answer to the family's DRM core LOCK or UNLOCK that is not
 * the lease's (cm_driver.lock_word). The kernel uses EAGAIN both for a lease
 * that refuses requests (display_present.c admission: transfer, composing,
 * blacked; render3d_transport.c service and drm.c service_pause_error) and
 * for the module's lock rule (via_drm/module.c uc_via_native_lock: a
 * non-master never sleeps there and is refused while another context holds
 * the word). The two are told apart by where the answer comes from:
 *  - LOCK: the module's refusal follows drm_lock_take (Linux v6.1.100
 *    drm_lock.c:66-76): a held word gets _DRM_LOCK_CONT before the caller
 *    waits, and uc_via_native_lock publishes it before it refuses. The
 *    lease layer refuses before the dispatch and never writes the word. So
 *    a word held and contended after the answer is the module's contention:
 *    the loader waits and asks again (dri_platform.c lock_ioctl), as
 *    Linux's blocking DRM_IOCTL_LOCK sleeps (drm_lock.c:209), with no lease
 *    pause, AGES probe or replay. Any other EAGAIN/EBUSY (a covered lease,
 *    an unheld word) keeps the pause below, and EACCES the loss.
 *  - UNLOCK: the holder's release is admitted by file identity ahead of the
 *    lease (render3d_transport.c direct_control drm_holder_unlock, Linux
 *    drm_legacy_unlock is DRM_AUTH only), so its EAGAIN/EBUSY (a racing
 *    CONT publication in uc_via_native_unlock, drm.c drm_use exclusion) is
 *    never the lease's: retried by the loader (fx-chromerec Part 7).
 * A word the client sees only through its view: the family names it. */
static int lock_wait(struct cm_device *d,const struct ciuki_w32_render3d_args *a) {
    if(!d->lock_request || (a->kind!=CIUKI_DRM_CONTROL && a->kind!=CIUKI_DRM_CONTROL_REF)) return 0;
    if(d->lock_request==2) return a->resource==CM_DRM_CORE_UNLOCK;
    if(a->resource!=CM_DRM_CORE_LOCK) return 0;
    const volatile unsigned *word=d->driver->lock_word(d);
    return word && (__atomic_load_n(word,__ATOMIC_ACQUIRE)&(CM_LOCK_HELD|CM_LOCK_CONT))==(CM_LOCK_HELD|CM_LOCK_CONT);
}
/* A composed CDS lease keeps its DRM client and tuple. Unlike a lost lease
 * it resumes without OPEN. Probe using a read-only request before allowing
 * commands through; restore textures changed while covered and invalidate
 * the driver's cached registers/fences before its next hardware lock. */
static int resume(struct cm_device *d) {
    if(!d->paused || d->restoring) return 0;
    struct ciuki_drm_ages ages={0};
    struct ciuki_w32_render3d_args q=d->request;
    q.header=(struct ciuki_w32_header){1,sizeof(q),W32_RENDER3D,0};
    q.action=CIUKI_R3D_DRM; q.kind=CIUKI_DRM_AGES; q.bytes=sizeof(ages);
    int e=d->exchange(d->opaque,&q,&ages);
    if(e==-11 || e==-16) return 0;
    if(e==-13) { d->paused=0; d->lost=1; return 0; }
    /* Unsupported ages still proves admission succeeded: the callback only
     * sees this read-only request after the presentation fence admitted it. */
    if(e && e!=-95) return e;
    d->paused=0; d->restoring=1;
    e=replay(d);
    d->restoring=0;
    if(!e && !d->paused) d->driver->rebound(d);
    return e;
}
/* fx-drmrender (abi.h CIUKI_DRM_RENDER_TOKEN): what a capability device's
 * render client sends: the family's ioctls (the kernel applies the
 * family's DRM_RENDER_ALLOW permission) and its CLOSE. Upload, span, read,
 * present, buffers, vblank and ages stay refused on a probe. */
static int render_kind(unsigned kind) {
    return kind==CIUKI_DRM_CONTROL_REF || kind==CIUKI_DRM_CONTROL || kind==CIUKI_DRM_CLOSE;
}
static int exchange(struct cm_device *d,struct ciuki_w32_render3d_args *a,void *data) {
    /* No hardware operation on capability contexts, except a render
     * client's (fx-drmrender). */
    if(d->probe && !(d->render && render_kind(a->kind))) return -13;
    if(d->error && a->kind!=CIUKI_DRM_CLOSE) return d->error;
    if(d->lost && a->kind!=CIUKI_DRM_CLOSE) return 0;
    if(d->paused && lease_bound(a->kind)) {
        int e=resume(d); if(e) return e;
        if(d->lost) return 0;
        if(d->paused && !d->restoring) {
            if(a->kind==CIUKI_DRM_READ && data) memset(data,0,a->bytes);
            return 0;
        }
    }
    a->header=(struct ciuki_w32_header){1,sizeof(*a),W32_RENDER3D,0};
    a->action=CIUKI_R3D_DRM; a->context=d->request.context;
    a->token=d->request.token; a->generation=d->request.generation;
    a->width=d->request.width; a->height=d->request.height;
    int e=d->exchange(d->opaque,a,data);
    /* fx-intelops round 9 item 14 (i810/mesa_module.c texture_claim): -116
     * (ESTALE) means a heap shared with other clients was claimed for this
     * one and emptied, nothing else done. Write every uploaded granule again
     * from the RAM image, as a DRI1 client re-uploads the textures another
     * context kicked out of the shared heap, then retry. Bounded: another
     * client may claim the heap back between the replay and the retry.
     * fx-intelops round 10 (review r3 finding 5): after four replays the
     * -ESTALE goes back to the driver, and Mesa 7.11.2 i810's
     * i810FlushPrimsLocked ignores DRM_I810_VERTEX's result (i810ioctl.c
     * 407-409 and 454-456), so that one batch of primitives is dropped
     * (missing from the frame, no error). It takes four claims by other
     * processes, each between this replay and its retry; the bound keeps a
     * process from spinning against them.
     * Lead fix 2026-12-24: the replay is the classic DRI1 device's. A
     * buffer-object family (cm_driver.buffer_objects) keeps no RAM image
     * and nothing to replay; its -ESTALE is the DRI2 invalidation that the
     * driver answers itself by asking for its buffers again
     * (drivers/radeon/kms.c present, d->buffers), so it goes back
     * unchanged. Retrying it here hid the requery (the i386 production tier
     * of tests/host/test_mesa_radeon_kms_wgl.py). */
    for(unsigned tries=0;e==-116 && !d->replaying && !(d->driver && d->driver->buffer_objects) && tries<4;tries++) {
        d->replaying=1;
        int r=replay(d);
        d->replaying=0;
        e=r ? r : d->exchange(d->opaque,a,data);
    }
    if(!e && (a->kind==CIUKI_DRM_PRESENT || a->kind==CIUKI_DRM_PRESENT_PLANE ||
              a->kind==CIUKI_DRM_PRESENT_WINDOW || a->kind==CIUKI_DRM_PRESENT_BOXES))
        d->presents++;
    if((e==-11 || e==-16) && lock_wait(d,a)) return e;   /* fx-recland Part 2 */
    if((e==-11 || e==-16) && d->request.context && lease_bound(a->kind) && d->driver && d->driver->rebound) {
        d->paused=1;
        if(a->kind==CIUKI_DRM_READ && data) memset(data,0,a->bytes);
        return 0;
    }
    if(e==-13 && d->request.context && lease_bound(a->kind) && d->driver && d->driver->rebound) { d->lost=1; return 0; }
    return e;
}
static void touch(struct cm_device *d,unsigned heap,uint32_t offset,uint32_t bytes) {
    if(!d->touched[heap] || !bytes) return;
    for(uint32_t g=offset/CM_GRANULE;g<=(offset+bytes-1)/CM_GRANULE;g++) d->touched[heap][g/8]|=(unsigned char)(1u<<(g%8));
}
/* fx-q3mesa3: each record is one W32_RENDER3D system call, one display
 * worker job and, on Savage, one engine barrier and drawing claim. Records
 * use the family's kernel bound (Savage 256 KiB: a 256x256 RGBA8888 mip
 * chain is 2 records instead of 6); 64 KiB for every other family. */
static int transfer(struct cm_device *d,unsigned plane,unsigned offset,void *data,unsigned bytes,int write) {
    unsigned char *p=data;
    unsigned limit=d->driver->transfer_bytes;
    if(limit<4096 || limit>262144) limit=65536;
    while(bytes) {
        unsigned n=bytes>limit?limit:bytes;
        struct ciuki_w32_render3d_args a={.kind=write?CIUKI_DRM_UPLOAD:CIUKI_DRM_READ,
            .resource=offset,.format=plane,.bytes=n};
        int e=exchange(d,&a,p); if(e) return e;
        offset+=n; p+=n; bytes-=n;
    }
    return 0;
}
static int upload(void *opaque,uint32_t offset,const void *data,uint32_t bytes) {
    struct cm_device *d=opaque;
    const struct ciuki_drm_info *i=&d->info;
    if(offset>=i->texture && bytes<=i->texture_bytes && offset-i->texture<=i->texture_bytes-bytes) {
        touch(d,0,offset-i->texture,bytes);
        return transfer(d,CIUKI_DRM_TEXTURE,offset-i->texture,(void *)data,bytes,1);
    }
    /* fx-agpport: a texture Mesa placed in its AGP heap (SAVAGE_AGP_HEAP). */
    if(i->agp_texture_bytes && offset>=i->agp_texture && bytes<=i->agp_texture_bytes &&
       offset-i->agp_texture<=i->agp_texture_bytes-bytes) {
        /* fx-i740 round 5: a sparse image is backed here and keeps the
         * family's bytes for the replay. */
        if(d->agp_sparse) {
            uint32_t at=offset-i->agp_texture;
            int e=agp_sparse_back(d,at,bytes); if(e) return e;
            if(data!=d->display.agp+at) memmove(d->display.agp+at,data,bytes);
            data=d->display.agp+at;
        }
        touch(d,1,offset-i->agp_texture,bytes);
        return transfer(d,CIUKI_DRM_AGP_TEXTURE,offset-i->agp_texture,(void *)data,bytes,1);
    }
    return -22;
}
static int spans_planes(void *opaque,int write,unsigned planes) {
    struct cm_device *d=opaque;
    int ready=aperture_access(d); if(ready) return ready;
    unsigned width=d->info.width,height=d->info.height,pitch=d->info.aperture_pitch;
    unsigned plane_bytes=height*pitch;
    for(unsigned plane=0;plane<3;plane++) {
        if(!(planes&(1u<<plane))) continue;
        unsigned bpp=plane==2?(d->info.depth_bits==16?2:4):d->info.color_bits/8;
        unsigned row=width*bpp,rows_per=65536/row;
        for(unsigned y=0;y<height;) {
            unsigned rows=height-y<rows_per?height-y:rows_per;
            unsigned char *alias=d->display.aperture+plane*plane_bytes+y*pitch;
            if(write) for(unsigned i=0;i<rows;i++) memcpy(d->scratch+i*row,alias+i*pitch,row);
            int e=transfer(d,CIUKI_DRM_FRONT+plane,y*row,d->scratch,rows*row,write);
            if(e) return e;
            if(!write) for(unsigned i=0;i<rows;i++) memcpy(alias+i*pitch,d->scratch+i*row,row);
            y+=rows;
        }
    }
    return 0;
}
static int spans(void *opaque,int write) { return spans_planes(opaque,write,7u); }
/* fx-q3mesa3: a family's wire encoder copies each command buffer into one
 * record (Savage: ~22 a frame in Quake III, up to 320 KiB). The record is
 * retained and grown to the largest size used instead of a malloc/free
 * pair per control through Wine msvcrt's private heap. Controls of one
 * device are serialized by its caller (WGL lock / native GL ownership). */
void *cm_device_staging(void *opaque,size_t bytes) {
    struct cm_device *d=opaque;
    if(!d || !bytes) return NULL;
    if(bytes>d->staging_bytes) {
        unsigned char *larger=malloc(bytes); if(!larger) return NULL;
        free(d->staging); d->staging=larger; d->staging_bytes=bytes;
    }
    return d->staging;
}
static int control_exchange(void *opaque,struct ciuki_w32_render3d_args *a,void *data)
{ return exchange(opaque,a,data); }
/* fx-chromefin part 16 (ciuki_mesa.h lost): exchange() answers 0 for a
 * lease-bound request it discarded (lost) or set aside (paused). */
static int device_lost(void *opaque)
{ const struct cm_device *d=opaque; return d && (d->lost || d->paused); }
/* fx-legacydrm: DRM_IOCTL_WAIT_VBLANK of the client (drmWaitVBlank). */
static int wait_vblank(void *opaque,struct ciuki_drm_wait_vblank *w)
{
    struct ciuki_w32_render3d_args a={.kind=CIUKI_DRM_WAIT_VBLANK,.bytes=sizeof(*w)};
    return exchange(opaque,&a,w);
}
/* fx-legacydrm round 5: CIUKI_DRM_AGES (pointer-free, copied out). */
static int ages(void *opaque,struct ciuki_drm_ages *g)
{
    struct ciuki_w32_render3d_args a={.kind=CIUKI_DRM_AGES,.bytes=sizeof(*g)};
    return exchange(opaque,&a,g);
}
static int control(void *opaque,unsigned command,void *data,size_t bytes)
{
    struct cm_device *d=opaque;
    /* fx-recland Part 2: the family's DRM core LOCK/UNLOCK, marked for
     * exchange (lock_wait) while its wire sends it. */
    unsigned outer=d->lock_request;
    d->lock_request=!d->driver->lock_word ? 0u : command==CM_DRM_CORE_LOCK ? 1u : command==CM_DRM_CORE_UNLOCK ? 2u : 0u;
    int e=d->driver->wire_control(d,control_exchange,command,data,bytes);
    d->lock_request=outer;
    return e;
}
/* fx-r300 c24 (ciuki_mesa.h buffers, abi.h CIUKI_DRM_BUFFERS): the open
 * client's layout asked again at the drawable's current size after an
 * invalidation (exchange() would send the OPEN's size: this request names
 * the new one, and later requests carry it). */
static int buffers(void *opaque,uint32_t width,uint32_t height,uint32_t *front,uint32_t *back,uint32_t *color_pitch)
{
    struct cm_device *d=opaque;
    if(!d || !front || !back || !color_pitch || !width || !height || width>2048 || height>2048) return -22;
    if(d->probe) return -13;
    if(d->error) return d->error;
    struct ciuki_drm_info info={0};
    struct ciuki_w32_render3d_args a={.header={1,sizeof(a),W32_RENDER3D,0},.action=CIUKI_R3D_DRM,
        .kind=CIUKI_DRM_BUFFERS,.context=d->request.context,.token=d->request.token,
        .generation=d->request.generation,.width=width,.height=height,.format=d->request.format,
        .levels=d->request.levels,.bytes=sizeof(info)};
    int e=d->exchange(d->opaque,&a,&info);
    if(e) return e;
    if(info.version!=CIUKI_DRM_VERSION || info.width!=width || info.height!=height ||
       info.color_bits!=d->info.color_bits || info.driver!=d->info.driver) return -5;
    d->info=info;
    d->request.width=width; d->request.height=height;
    d->display.width=width; d->display.height=height;
    d->display.front=info.front; d->display.back=info.back; d->display.color_pitch=info.color_pitch;
    *front=info.front; *back=info.back; *color_pitch=info.color_pitch;
    return 0;
}
/* fx-gpuplat round 2: a buffer-object family (cm_driver.buffer_objects).
 * The lease is checked as for every family; the layout must carry no heap,
 * texture heap, AGP heap or aperture, so nothing is allocated besides the
 * device: the GEM objects live in the kernel module and the libdrm
 * personality reaches them through display.ioctl. */
static struct cm_device *bo_device_open(struct cm_device *d,const struct ciuki_w32_render3d_args *request,int probe) {
    const struct ciuki_drm_info *i=&d->info;
    if(i->version!=CIUKI_DRM_VERSION || (!probe && i->generation!=request->generation) ||
        i->width!=request->width || i->height!=request->height || i->color_bits!=request->format ||
        i->depth_bits!=request->levels || !i->width || !i->height || i->width>2048 || i->height>2048 ||
        i->heap_first || i->heap_bytes || i->texture || i->texture_bytes || i->agp_texture || i->agp_texture_bytes ||
        i->aperture_pitch) { cm_device_close(d); return NULL; }
    /* fx-r300 round 7: front and color_pitch are the family's own words
     * (no heap offset here): for CG_FAMILY_R300 the GEM flink name of the
     * owner's scanout object and its pitch, which the family imports for
     * its GPU present (sdk/gallium/r300.c); 0 when not offered (svga's
     * layout leaves both 0). fx-r300 c21: back instead names the KMS
     * provider's DRI2 back buffer (the X server's BackLeft, presented by
     * the server's GPU copy, design f7-family-radeon-r300.md 21.34). */
    d->display=(struct cm_display){.driver=i->driver,.chipset=i->chipset,.width=i->width,.height=i->height,
        .color_bits=i->color_bits,.depth_bits=i->depth_bits,.read_only=probe,.front=i->front,.back=i->back,
        .color_pitch=i->color_pitch,.opaque=d,.ioctl=control,
        .buffers=probe?NULL:buffers,   /* fx-r300 c24 */
        .render=(uint32_t)d->render};   /* fx-drmrender */
    return d;
}
/* fx-drmrender (abi.h CIUKI_DRM_RENDER_TOKEN; Linux v6.1.100 render
 * nodes): a capability device of a family with a render node opens a
 * render client after its QUERY, as a Linux process opens
 * /dev/dri/renderD128 to create a screen without the display server. The
 * request is the QUERY's (size, format, levels) at the generation the
 * QUERY's reply names; the reply must describe the same family and layout.
 * A transient refusal (another client's OPEN or CLOSE at work) is asked
 * again a bounded number of times. Without a render client the device
 * stays what a probe was before: no device request reaches the kernel. */
#define CM_RENDER_OPEN_TRIES 64
static void device_close_yield(void);
static void render_open(struct cm_device *d) {
    struct ciuki_drm_info info={0};
    struct ciuki_w32_render3d_args a={.header={1,sizeof(a),W32_RENDER3D,0},.action=CIUKI_R3D_DRM,
        .kind=CIUKI_DRM_OPEN,.token=CIUKI_DRM_RENDER_TOKEN,.generation=d->info.generation,
        .width=d->request.width,.height=d->request.height,.format=d->request.format,.levels=d->request.levels,
        .bytes=sizeof(info)};
    int e;
    for(unsigned n=0;;n++) {
        a.context=0;
        e=d->exchange(d->opaque,&a,&info);
        if((e!=-11 && e!=-16) || n+1>=CM_RENDER_OPEN_TRIES) break;
        device_close_yield();
    }
    if(e) return;
    if(!a.context || info.version!=CIUKI_DRM_VERSION || info.driver!=d->info.driver ||
       info.width!=d->info.width || info.height!=d->info.height || info.color_bits!=d->info.color_bits ||
       info.depth_bits!=d->info.depth_bits) {
        struct ciuki_w32_render3d_args c={.header={1,sizeof(c),W32_RENDER3D,0},.action=CIUKI_R3D_DRM,
            .kind=CIUKI_DRM_CLOSE,.context=a.context,.token=a.token,.generation=a.generation,
            .width=a.width,.height=a.height};
        if(a.context) { int r; do { r=d->exchange(d->opaque,&c,NULL); if(r==-11 || r==-16) device_close_yield(); } while(r==-11 || r==-16); }
        return;
    }
    d->request.token=CIUKI_DRM_RENDER_TOKEN; d->request.generation=a.generation; d->request.context=a.context;
    d->render=1;
}
static struct cm_device *device_open(cm_exchange call,void *opaque,const struct ciuki_w32_render3d_args *request,int probe,int lazy) {
    if(!call || !request) return NULL;
    drain_retained(NULL);
    struct cm_device *d=calloc(1,sizeof(*d)); if(!d) return NULL;
    d->exchange=call; d->opaque=opaque; d->request=*request; d->lazy=lazy && !probe;
    struct ciuki_w32_render3d_args a=*request;
    a.kind=probe?CIUKI_DRM_QUERY:CIUKI_DRM_OPEN; a.bytes=sizeof(d->info);
    if(exchange(d,&a,&d->info)) { free(d); return NULL; }
    d->request.context=a.context; d->probe=probe;
    const struct ciuki_drm_info *i=&d->info;
    for(unsigned n=0;cm_drivers[n];n++) if(cm_drivers[n]->id==i->driver) d->driver=cm_drivers[n];
    if(probe && d->driver && d->driver->render_node) render_open(d);   /* fx-drmrender */
    if(d->driver && d->driver->buffer_objects) return bo_device_open(d,request,probe);
    uint64_t end=(uint64_t)i->heap_first+i->heap_bytes;
    uint64_t alias=(uint64_t)i->aperture_pitch*i->height*5;
    if(i->version!=CIUKI_DRM_VERSION || !d->driver || (!probe && i->generation!=request->generation) ||
        i->width!=request->width || i->height!=request->height || i->color_bits!=request->format ||
        i->depth_bits!=request->levels || !i->width || !i->height || i->width>2048 || i->height>2048 ||
        !i->aperture_pitch || i->aperture_pitch<i->width*4u || end>32u*1024u*1024u ||
        alias>80u*1024u*1024u || i->agp_texture_bytes>256u*1024u*1024u ||
        (!i->agp_texture_bytes && i->agp_texture) || ((i->agp_texture|i->agp_texture_bytes)&4095u) ||
        (uint64_t)i->agp_texture+i->agp_texture_bytes>0x100000000ull) { cm_device_close(d); return NULL; }
    d->display=(struct cm_display){.driver=i->driver,.chipset=i->chipset,.width=i->width,.height=i->height,
        .color_bits=i->color_bits,.depth_bits=i->depth_bits,.front=i->front,.back=i->back,.depth=i->depth,
        .color_pitch=i->color_pitch,.depth_pitch=i->depth_pitch,.texture=i->texture,.texture_bytes=i->texture_bytes,
        .framebuffer_bytes=(uint32_t)end,.aperture_bytes=(uint32_t)alias,.aperture_pitch=i->aperture_pitch,
        .read_only=probe,.opaque=d,.ioctl=control,.upload=probe?NULL:upload,.span=probe?NULL:spans,.span_planes=probe?NULL:spans_planes,
        .wait_vblank=probe?NULL:wait_vblank,.ages=probe?NULL:ages,
        .agp_texture=i->agp_texture,.agp_texture_bytes=i->agp_texture_bytes,
        .page_flip=!probe && (i->flags&CIUKI_DRM_INFO_PAGE_FLIP),   /* fx-legacydrm round 5 */
        .render=(uint32_t)d->render,   /* fx-drmrender */
        .lost=probe?NULL:device_lost};   /* fx-chromefin part 16 */
    if(d->lazy) {
        d->framebuffer_map=(size_t)end; d->aperture_map=(size_t)alias;
        d->display.framebuffer=image_map((size_t)end,i->texture);
        d->display.aperture=image_map((size_t)alias,(size_t)alias);
    } else {
        d->display.framebuffer=calloc(1,(size_t)end);
        d->display.aperture=calloc(1,(size_t)alias);
    }
    d->scratch=malloc(65536);
    if(!probe) {
        d->touched[0]=calloc(1,i->texture_bytes/CM_GRANULE/8+1);
        d->touched[1]=calloc(1,i->agp_texture_bytes/CM_GRANULE/8+1);
        if(!d->touched[0] || !d->touched[1]) { cm_device_close(d); return NULL; }
    }
    /* The RAM image of the AGP heap Mesa writes textures into; only
     * dirty texture objects are copied to the kernel (cm_texture_update).
     * fx-i740 round 5: sparse for a cm_driver.agp_sparse family. */
    d->agp_sparse=d->driver->agp_sparse!=0;
    if(i->agp_texture_bytes && d->agp_sparse) {
        d->display.agp=agp_sparse_reserve(i->agp_texture_bytes);
        d->agp_backed=calloc(1,i->agp_texture_bytes/CM_GRANULE/8+1);
        if(!d->agp_backed) { cm_device_close(d); return NULL; }
    } else if(i->agp_texture_bytes) d->display.agp=calloc(1,i->agp_texture_bytes);
    if(!d->display.framebuffer || !d->display.aperture || !d->scratch ||
       (i->agp_texture_bytes && !d->display.agp)) { cm_device_close(d); return NULL; }
    return d;
}
/* fx-d3dsav round 2: the nominated family presents device gamma on its lease. */
int cm_device_lease_gamma(const struct cm_device *d) { return d && d->driver && d->driver->lease_gamma; }
/* fx-d3dsav round 4: the family's kernel driver presents windowed clients. */
int cm_device_window_present(const struct cm_device *d) { return d && d->driver && d->driver->window_present; }
struct cm_device *cm_device_open(cm_exchange call,void *opaque,const struct ciuki_w32_render3d_args *r) { return device_open(call,opaque,r,0,0); }
struct cm_device *cm_device_probe(cm_exchange call,void *opaque,const struct ciuki_w32_render3d_args *r) { return device_open(call,opaque,r,1,0); }
struct cm_device *cm_device_open_lazy(cm_exchange call,void *opaque,const struct ciuki_w32_render3d_args *r) { return device_open(call,opaque,r,0,1); }
const struct ciuki_drm_info *cm_device_info(const struct cm_device *d) { return d ? &d->info : NULL; }
/* upd13c: the native POSIX subset has no sched_yield (the PE runtime maps it
 * to Sleep(0), pe_runtime.c); natively a 1 ms nanosleep lets the presenter
 * transition finish before CLOSE is retried. */
static void device_close_yield(void) {
#ifdef _MSVCR_VER
    (void)sched_yield();
#else
    struct timespec pause={.tv_sec=0,.tv_nsec=1000000};
    (void)nanosleep(&pause,NULL);
#endif
}
static void dispose_device(struct cm_device *d) {
    struct ciuki_w32_render3d_args a={.kind=CIUKI_DRM_CLOSE};
    /* fx-drmrender: a capability device closes its render client too (the
     * kernel also closes it at the process's exit, as drm_release). */
    if(!d->probe || d->render) {
        /* CLOSE retains the client while a presenter transition/frame or
         * another DRM user owns admission. Do not lose the only owner of
         * that authenticated handle on a transient refusal. The transition
         * runs independently of the caller's GL lock; yield until it ends.
         * A definitive revoke (EACCES) leaves teardown to the kernel reap. */
        int e;
        do {
            e=exchange(d,&a,NULL);
            if(e==-11 || e==-16) device_close_yield();
        } while(e==-11 || e==-16);
    }
    free(d->touched[0]); free(d->touched[1]);
    free(d->staging); free(d->scratch);
    if(d->agp_sparse) agp_sparse_release(d->display.agp,d->info.agp_texture_bytes); else free(d->display.agp);
    free(d->agp_backed);
    if(d->lazy) { image_unmap(d->display.aperture,d->aperture_map); image_unmap(d->display.framebuffer,d->framebuffer_map); }
    else { free(d->display.aperture); free(d->display.framebuffer); }
    free(d);
}
static void drain_retained(struct cm_device *except) {
    for(struct cm_device **p=&retained_devices;*p;) {
        struct cm_device *d=*p;
        if(d==except || d->driver->retire(d)) { p=&d->retained_next; continue; }
        *p=d->retained_next;
        dispose_device(d);
    }
}
void cm_device_close(struct cm_device *d) {
    if(!d) return;
    drain_retained(d);
    if(d->driver && d->driver->retire && d->driver->retire(d)) {
        /* WGL releases its pointer after this void boundary. Keep an
         * internal retry owner, including the authenticated kernel client,
         * until a later open/close can actually unmap every retained view. */
        if(!d->retained) {
            d->retained=1; d->retained_next=retained_devices; retained_devices=d;
        }
        return;
    }
    if(d->retained) for(struct cm_device **p=&retained_devices;*p;p=&(*p)->retained_next)
        if(*p==d) { *p=d->retained_next; break; }
    dispose_device(d);
}
struct cm_context *cm_device_context(struct cm_device *d,struct cm_context *share,int double_buffer,unsigned alpha,unsigned stencil) {
    if(!d || d->error) return NULL;
    struct cm_display display=d->display; display.double_buffer=double_buffer;
    display.alpha_bits=alpha;display.stencil_bits=stencil;
    if(!d->probe && !d->bootstrapped && d->driver->bootstrap) {
        int e=d->driver->bootstrap(&display);
        if(e) { d->error=e; return NULL; }
        d->bootstrapped=1;
    }
    return cm_create(&display,share);
}
/* The Savage heap may also be driven by a raw cm_display. Only a
 * display using our upload callback has a cm_device as its opaque. */
unsigned cm_device_texture_frame(const struct cm_display *display) {
    if(display->upload!=upload) return 0;
    return ((struct cm_device *)display->opaque)->presents+1;
}
int cm_device_present(struct cm_device *d) {
    struct ciuki_w32_render3d_args a={.kind=CIUKI_DRM_PRESENT}; return exchange(d,&a,NULL);
}
/* fx-glwindow: the windowed DRI1 swap: the named intact plane (the private
 * front after Mesa's SAVAGE_CMD_SWAP) copied by the kernel into the
 * window's visible boxes. out (optional): boxes copied, drawable stamp,
 * drawable width, height. */
int cm_device_present_window(struct cm_device *d,unsigned plane,unsigned out[4]) {
    if(plane!=CIUKI_DRM_FRONT && plane!=CIUKI_DRM_BACK) return -22;
    struct ciuki_w32_render3d_args a={.kind=CIUKI_DRM_PRESENT_WINDOW,.resource=plane};
    int e=exchange(d,&a,NULL);
    if(!e && out) { out[0]=a.levels; out[1]=a.ordinal_lo; out[2]=a.width; out[3]=a.height; }
    return e;
}
/* fx-anim3d: the desktop client's plane into screen boxes (the kernel checks
 * the record: inside the screen, pairwise disjoint, the client's size). */
int cm_device_present_boxes(struct cm_device *d,unsigned plane,const int32_t (*boxes)[4],unsigned count,unsigned *copied) {
    return cm_device_present_boxes_async(d,plane,boxes,count,copied,NULL);
}
/* fx-anim3d round 3: queued (optional) asks for CIUKI_DRM_PRESENT_ASYNC and
 * says whether the copies stay queued (1) or completed (0); no box is the
 * finish (abi.h). */
int cm_device_present_boxes_async(struct cm_device *d,unsigned plane,const int32_t (*boxes)[4],unsigned count,unsigned *copied,
                                  int *queued) {
    if(copied) *copied=0;
    if(queued) *queued=0;
    if(!d || (plane!=CIUKI_DRM_FRONT && plane!=CIUKI_DRM_BACK) || count>CIUKI_DRAWABLE_BOXES || (count && !boxes)) return -22;
    struct ciuki_present_drawable r={.version=CIUKI_DRAWABLE_VERSION,.size=sizeof(r),
        .width=d->info.width,.height=d->info.height,.count=count};
    for(unsigned i=0;i<count;i++) r.boxes[i]=(struct ciuki_drawable_box){boxes[i][0],boxes[i][1],boxes[i][2],boxes[i][3]};
    struct ciuki_w32_render3d_args a={.kind=CIUKI_DRM_PRESENT_BOXES,.resource=plane,.bytes=sizeof(r),
        .format=queued && count ? CIUKI_DRM_PRESENT_ASYNC : 0};
    int e=exchange(d,&a,&r);
    if(!e && copied) *copied=a.levels;
    if(!e && queued) *queued=(a.format&CIUKI_DRM_PRESENT_ASYNC)!=0;
    return e;
}
int cm_device_present_plane(struct cm_device *d,unsigned plane) {
    if(plane!=CIUKI_DRM_FRONT && plane!=CIUKI_DRM_BACK) return -22;
    struct ciuki_w32_render3d_args a={.kind=CIUKI_DRM_PRESENT_PLANE,.resource=plane};
    return exchange(d,&a,NULL);
}
/* q3vid: the device's memory as the client last wrote it. The kernel frees
 * a lease's card and AGP texture memory when it is revoked (the desktop's
 * own offscreen use reclaims it); every texture granule ever uploaded is
 * written again from the RAM images the driver keeps (display.framebuffer at
 * the card heap, display.agp), so the driver finds its textures where it
 * left them, as a DRI1 client does after the X server returns the lock.
 * Colour and depth buffers are redrawn by the next frame. */
static int replay(struct cm_device *d) {
    const struct ciuki_drm_info *i=&d->info;
    for(unsigned heap=0;heap<2;heap++) {
        uint32_t size=heap?i->agp_texture_bytes:i->texture_bytes;
        const unsigned char *image=heap?d->display.agp:d->display.framebuffer+i->texture;
        for(uint32_t at=0;at<size;at+=CM_GRANULE) {
            uint32_t g=at/CM_GRANULE;
            if(!(d->touched[heap][g/8]&(1u<<(g%8)))) continue;
            uint32_t n=size-at<CM_GRANULE?size-at:CM_GRANULE;
            int e=transfer(d,heap?CIUKI_DRM_AGP_TEXTURE:CIUKI_DRM_TEXTURE,at,(void *)(image+at),n,1);
            if(e) return e;
            d->replayed_bytes+=n;
        }
    }
    return 0;
}
static int same_layout(const struct ciuki_drm_info *a,const struct ciuki_drm_info *b) {
    struct ciuki_drm_info x=*a,y=*b; x.generation=y.generation=0;
    return !memcmp(&x,&y,sizeof(x));
}
int cm_device_follow(struct cm_device *d,const struct ciuki_w32_render3d_args *a) {
    if(!d || !a || d->probe) return -1;
    /* A family whose device memory cannot be written again (no rebound
     * hook) keeps the lease it opened with, as before. */
    if(!d->driver || !d->driver->rebound) return cm_device_matches(d,a)?1:-1;
    if(d->request.width!=a->width || d->request.height!=a->height || d->request.format!=a->format ||
       d->request.levels!=a->levels) return -1;
    if(d->request.token==a->token && d->request.generation==a->generation) {
        int e=resume(d); if(e) { d->last_follow_error=e; return 0; }
        if(!d->lost) return 1;
        /* fx-chromefin part 16 (review r7 finding 3): its own tuple answered
         * another layout once (below); not opened again, as another lease's. */
        if(d->refused_token==a->token && d->refused_generation==a->generation) return -1;
        /* fx-chromefin part 14: the kernel retired this device's client on
         * the lease it still holds (an accelerator recovery or mode stop
         * closes every DRM client, drm_close_excluded; the next request
         * answers EACCES). The lease is the program's: open it again, as
         * another lease of the same layout below. The old handle is closed
         * first (gone: EACCES; a client the kernel kept, for example on a
         * quarantined service, ends here); a transient refusal keeps the
         * device lost and the next present asks again. */
        struct ciuki_w32_render3d_args c=d->request;
        c.header=(struct ciuki_w32_header){1,sizeof(c),W32_RENDER3D,0};
        c.action=CIUKI_R3D_DRM; c.kind=CIUKI_DRM_CLOSE; c.bytes=0;
        e=d->exchange(d->opaque,&c,NULL);
        if(e==-11 || e==-16) { d->last_follow_error=e; return 0; }
    }
    else if(d->refused_token==a->token && d->refused_generation==a->generation) return -1;
    /* Another lease of the same layout (or the device's own, above): open
     * it (DRM_OPEN on the tuple). Until that succeeds the device keeps its
     * own lease; an operation the kernel refuses for it marks it lost
     * (exchange). */
    struct ciuki_drm_info info={0};
    struct ciuki_w32_render3d_args o=*a;
    o.header=(struct ciuki_w32_header){1,sizeof(o),W32_RENDER3D,0};
    o.action=CIUKI_R3D_DRM; o.kind=CIUKI_DRM_OPEN; o.context=0; o.bytes=sizeof(info);
    int e=d->exchange(d->opaque,&o,&info);
    d->last_follow_error=e;
    if(e) return d->lost?0:1;   /* still activating (EBUSY/ETIMEDOUT) or already gone: the next call asks again */
    if(info.version!=CIUKI_DRM_VERSION || info.generation!=a->generation || !same_layout(&info,&d->info)) {
        struct ciuki_w32_render3d_args c=o; c.kind=CIUKI_DRM_CLOSE; c.context=o.context; c.bytes=0;
        (void)d->exchange(d->opaque,&c,NULL);
        d->refused_token=a->token; d->refused_generation=a->generation; d->last_follow_error=-22;
        return -1;
    }
    d->request.token=a->token; d->request.generation=a->generation; d->request.context=o.context;
    d->info.generation=info.generation;
    d->lost=0; d->paused=0;
    e=replay(d);
    /* fx-chromefin part 16 (review r7 finding 2): the new client holds only
     * what the replay wrote. A replay the kernel refused (its CPU transfer
     * deadline, an engine fault, a dropped qualification: ETIMEDOUT, EIO,
     * EINVAL) or that found the client retired again (EACCES, exchange set
     * lost) leaves the device lost: nothing reaches the half-restored client,
     * the family is not told, and the next present closes it and reopens. */
    if(e || d->lost) { d->last_follow_error=e?e:-13; d->lost=1; return 0; }
    d->rebinds++;
    if(d->driver->reopened) d->driver->reopened(d);   /* a new kernel client */
    d->driver->rebound(d);
    return 2;
}
int cm_device_can_follow(const struct cm_device *d) { return d && !d->probe && d->driver && d->driver->rebound; }
void cm_device_state(const struct cm_device *d,struct cm_device_status *out) {
    *out=(struct cm_device_status){0};
    if(!d) return;
    out->lost=d->lost; out->rebinds=d->rebinds; out->token=d->request.token; out->generation=d->request.generation;
    out->replayed_bytes=d->replayed_bytes; out->error=d->error ? d->error : d->last_follow_error;
}
int cm_device_matches(const struct cm_device *d,const struct ciuki_w32_render3d_args *a) {
    return d && d->request.token==a->token && d->request.generation==a->generation &&
        d->request.width==a->width && d->request.height==a->height && d->request.format==a->format && d->request.levels==a->levels;
}
