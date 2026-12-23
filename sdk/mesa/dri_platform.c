/* SPDX-License-Identifier: MIT */
#include <unistd.h> /* Host sysconf enums precede the SDK ABI constants. */
#include "dri_platform.h"
#include <xf86drm.h>
#include <errno.h>
#include "dri_util.h"
#include "vblank.h"
#include <stdlib.h>
#include <time.h>
static struct cm_dri_device *devices[16];
static struct cm_dri_device *lookup(int fd) {
    unsigned i=(unsigned)fd-0x4300u;return i<16?devices[i]:NULL;
}
int cm_dri_open(struct cm_dri_device *d) {
    if(!d || !d->command || !d->display || !d->lock) return -EINVAL;
    for(unsigned i=0;i<16;i++) if(!devices[i]) { devices[i]=d;return 0x4300+(int)i; }
    return -ENOSPC;
}
void cm_dri_close(int fd) { unsigned i=(unsigned)fd-0x4300u;if(i<16) devices[i]=NULL; }
const struct cm_display *cm_dri_display(int fd) {
    const struct cm_dri_device *d=lookup(fd); return d?d->display:NULL;
}
int drmCommandWrite(int fd,unsigned long command,void *data,unsigned long size) {
    struct cm_dri_device *d=lookup(fd);
    return d && d->command?d->command(d->private,(unsigned)command,data,size):-ENODEV;
}
int drmCommandWriteRead(int fd,unsigned long command,void *data,unsigned long size) {
    return drmCommandWrite(fd,command,data,size);
}
/* A real 1 ms wait on both personalities: Linux's DRM_IOCTL_LOCK sleeps
 * until the holder frees the word (v6.1.100 drm_lock.c:209 schedule()), it
 * never spins. PE: pe_runtime.c usleep is kernel32 Sleep(1). */
static void lock_pause(void) {
#ifdef _MSVCR_VER
    (void)usleep(1000);
#else
    struct timespec pause={.tv_nsec=1000000};
    (void)nanosleep(&pause,NULL);
#endif
}
/* CiukiOS has no kernel lock wait queue: a contended or transiently refused
 * lock request waits here for 1 ms and asks again (fx-chromerec Part 7).
 * fx-recland Part 2 (review r1 finding 2): a UniChrome device that follows
 * its lease returns the module's contention answer to a LOCK as it is
 * (sdk/mesa/device.c exchange, lock_wait), so this loop, not a lease pause,
 * handles contention, as Linux's blocking DRM_IOCTL_LOCK does. */
static int lock_ioctl(struct cm_dri_device *d,unsigned command,drm_lock_t *request) {
    int e;
    do {
        e=d->display->ioctl(d->display->opaque,command,request,sizeof(*request));
        if(e==-EAGAIN || e==-EBUSY) lock_pause();
    } while(e==-EAGAIN || e==-EBUSY);
    return e;
}
/* fx-recland (the landing of fx-chromerec Part 7 on fx-chromefin Parts
 * 14-17): a UniChrome device that can follow its lease (cm_driver.rebound)
 * answers 0 for a request it set aside or discarded (sdk/mesa/device.c
 * exchange: paused, lost, or the kernel's EAGAIN/EBUSY/EACCES of a
 * lease-bound request; display.lost then reads nonzero, ciuki_mesa.h). Such
 * a 0 is not the kernel's grant, and Mesa checks the word (via_ioctl.c
 * viaFlushDmaLocked aborts unless it reads DRM_LOCK_HELD|context). Part 2
 * (review r1 findings 3 and 6):
 *  - granted (the LOCK reached the kernel and was answered 0): the kernel's
 *    grant leaves DRM_LOCK_HELD|context in the module's SAREA, read through
 *    this context's view (uc_via_native_lock);
 *  - set aside: the context takes the word itself by the DRI1 rule the
 *    kernel applies (Linux v6.1.100 drm_lock.c:66-76 drm_lock_take: only a
 *    word nobody holds, compare-and-swap). A held word is never taken, also
 *    when it shows this context's own number: the contexts of one area share
 *    the kernel context, so that is another loader context's hold (Mesa's
 *    LOCK_HARDWARE never nests: it calls drmGetLock only when its DRM_CAS
 *    failed). The fast path of Mesa's LOCK_HARDWARE, DRM_CAS
 *    (via_context.h:352-359), takes only its own unheld word; the kernel
 *    rule above is wider.
 * Through a live view that is the module's word, and another holder is
 * waited for; through a view the recovery stop revoked (fx-chromefin part
 * 16: zero pages) the write lands there, never in the module's SAREA. No
 * hardware work reaches the chip while the device sets requests aside. */
static unsigned lock_value(const struct cm_dri_device *d) { return __atomic_load_n(d->lock,__ATOMIC_ACQUIRE); }
static int lock_set_aside(const struct cm_dri_device *d)
{ return d->display->lost && d->display->lost(d->display->opaque); }
/* The area's holder record (dri_platform.h): 1 this context, -1 another
 * loader context of the area, 0 none. It counts only while the word shows
 * the shared context held: a hold Mesa released on its DRM_UNLOCK fast path
 * leaves a stale record, which then names a context that holds nothing. */
static int lock_recorded(const struct cm_dri_device *d,drm_context_t context) {
    if(!d->holder) return 0;
    struct cm_dri_device *h=__atomic_load_n(&d->holder->holder,__ATOMIC_ACQUIRE);
    if(!h || (lock_value(d)&~DRM_LOCK_CONT)!=(DRM_LOCK_HELD|context)) return 0;
    return h==d ? 1 : -1;
}
static int lock_word_take(struct cm_dri_device *d,drm_context_t context,int granted) {
    unsigned old=lock_value(d);
    int mine;
    if(granted) mine=(old&~DRM_LOCK_CONT)==(DRM_LOCK_HELD|context);
    else mine=lock_recorded(d,context)>=0 && !(old&DRM_LOCK_HELD) &&
              __sync_bool_compare_and_swap(d->lock,old,DRM_LOCK_HELD|context);
    if(mine && d->holder) __atomic_store_n(&d->holder->holder,d,__ATOMIC_RELEASE);
    return mine;
}
/* The holder's release. free_word: the UNLOCK was set aside, so the word goes
 * back to its context, CONT cleared, as the kernel's release does
 * (uc_via_native_unlock, Linux drm_legacy_lock_free:138-142); only a word
 * held with this context's number is written. A delivered UNLOCK was freed
 * by the kernel. The record is cleared only when it names this context. */
static void lock_word_free(struct cm_dri_device *d,drm_context_t context,int free_word) {
    if(free_word)
        for(unsigned old=lock_value(d);(old&~DRM_LOCK_CONT)==(DRM_LOCK_HELD|context);old=lock_value(d))
            if(__sync_bool_compare_and_swap(d->lock,old,context)) break;
    if(d->holder) {
        struct cm_dri_device *mine=d;
        (void)__atomic_compare_exchange_n(&d->holder->holder,&mine,NULL,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
    }
}
int drmGetLock(int fd,drm_context_t context,drmLockFlags flags) {
    struct cm_dri_device *d=lookup(fd);
    if(!d || !d->lock) return -ENODEV;
    if(d->kernel_lock) {
        drm_lock_t request={.context=(int)context,.flags=(drm_lock_flags_t)flags};
        for(;;) {
            /* fx-recland Part 2: another loader context of this area holds
             * the word (the kernel would refuse: the word is held). Waited
             * for here, without a request. */
            if(lock_recorded(d,context)<0) { lock_pause(); continue; }
            int e=lock_ioctl(d,DRM_IOCTL_LOCK,&request);
            /* Classic viaGetLock ignores the return value. Match fire_buffer's
             * terminal-error policy rather than execute with somebody else's lock. */
            if(e) abort();
            if(lock_word_take(d,context,!lock_set_aside(d))) return 0;   /* fx-recland: granted, or taken as above */
            lock_pause();
        }
    }
    *d->lock=DRM_LOCK_HELD|context;return 0;
}
int drmUnlock(int fd,drm_context_t context) {
    struct cm_dri_device *d=lookup(fd);
    if(!d || !d->lock) return -ENODEV;
    if(d->kernel_lock) {
        drm_lock_t request={.context=(int)context};
        /* fx-chromerec Part 7: a transient kernel refusal of the holder's
         * own release is retried like a contended acquire; the release itself
         * is admitted by identity, so this loop ends with the holder's
         * session (Linux drm_legacy_unlock, DRM_AUTH only). */
        int e=lock_ioctl(d,DRM_IOCTL_UNLOCK,&request);
        if(!e) lock_word_free(d,context,lock_set_aside(d));   /* fx-recland: a release set aside (above) */
        return e;
    }
    *d->lock=0;return 0;
}
int drmMap(int fd,drm_handle_t handle,drmSize size,drmAddressPtr address) {
    struct cm_dri_device *d=lookup(fd);
    if(!d || !address) return -EINVAL;
    /* fx-agpport: the AGP texture map (agpTextureHandle) is the RAM image
     * of the client's AGP heap; the aperture handle stays 1. */
    if(d->display->agp_texture_bytes && handle==d->display->agp_texture) {
        if(size>d->display->agp_texture_bytes || !d->display->agp) return -EINVAL;
        *address=d->display->agp; return 0;
    }
    if(handle!=1 || size>d->display->aperture_bytes) return -EINVAL;
    *address=d->display->aperture;return 0;
}
int drmUnmap(drmAddress address,drmSize size) { (void)address;(void)size;return 0; }
drmBufMapPtr drmMapBufs(int fd) {
    struct cm_dri_device *d=lookup(fd);return d?d->buffers:NULL;
}
int drmUnmapBufs(drmBufMapPtr bufs) { (void)bufs;return 0; }
int drmDMA(int fd,drmDMAReqPtr request) {
    struct cm_dri_device *d=lookup(fd);
    return d && d->buffers?drmCommandWrite(fd,0x10001,request,sizeof(*request)):-ENOTSUP;
}
/* fx-legacydrm + fx-cxwglswap: libdrm drmWaitVBlank is DRM_IOCTL_WAIT_VBLANK
 * on the union (request in, reply out), one hook (cm_display.wait_vblank,
 * CIUKI_DRM_WAIT_VBLANK). The kernel's DRM core answers it from the family
 * module's installed interrupt and validates the type bits as Linux
 * drm_wait_vblank_ioctl does (SIGNAL and EVENT refused, SECONDARY/high-CRTC
 * per the module's CRTC count); without an interrupt it answers
 * -EOPNOTSUPP, and Mesa's driWaitForVBlank reports it once. Linux drm_ioctl
 * copies the _IOWR record back whatever the handler returned (the reply is
 * filled also after EBUSY), and libdrm clears DRM_VBLANK_RELATIVE after
 * each ioctl; libdrm's EINTR retry loop has no case here (CiukiOS kernel
 * waits are not interrupted). A read-only capability context has no DRM
 * client: answered locally. vblank_error keeps the last answer for the
 * family's swap (fx-cxwglswap). A wait the kernel ended after its 3 s bound
 * (-EBUSY) marks the device's vblank broken: Mesa still swaps that frame
 * (its driWaitForVBlank result is ignored upstream), later waits answer
 * -ENOTSUP locally and swap control is withdrawn, instead of a 3 s stall per
 * frame (Mesa's own advice: "IRQs don't seem to be working correctly").
 * QEMU's ati-vga rv100 is such a device (no CRTC_CRNT_FRAME, design L.4). */
int drmWaitVBlank(int fd,drmVBlankPtr vbl) {
    struct cm_dri_device *d=lookup(fd);
    if(!d) return -ENODEV;
    if(!vbl) return -EINVAL;
    if(!d->display || d->display->read_only || !d->display->wait_vblank || d->vblank_broken) return -ENOTSUP;
    struct ciuki_drm_wait_vblank w={.type=(uint32_t)vbl->request.type,.sequence=vbl->request.sequence};
    int e=d->display->wait_vblank(d->display->opaque,&w);
    vbl->reply.type=(drmVBlankSeqType)(w.type&~(uint32_t)DRM_VBLANK_RELATIVE); vbl->reply.sequence=w.sequence;
    vbl->reply.tval_sec=(long)w.tval_sec; vbl->reply.tval_usec=(long)w.tval_usec;
    if(e==-EBUSY) { d->vblank_broken=1; return e; }
    d->vblank_error=e;
    return e;
}
void drmCloseOnce(int fd) { (void)fd; }
drmVersionPtr drmGetVersion(int fd) {
    struct cm_dri_device *d=lookup(fd);if(!d) return NULL;
    drmVersionPtr v=calloc(1,sizeof(*v));
    if(v) { v->version_major=d->major;v->version_minor=d->minor;v->version_patchlevel=d->patch; }
    return v;
}
void drmFreeVersion(drmVersionPtr version) { free(version); }

int drmCommandNone(int fd,unsigned long command) { return drmCommandWrite(fd,command,NULL,0); }

/* Mesa 6 uses __DRIdrawablePrivate and its own vblank utility; it reuses
 * the device/libdrm services above, without Mesa 7's drawable wrappers. */
#ifndef CIUKI_MESA_DRI6
/* Mesa 7.11.2 driSwapControlExtension stores the per-drawable interval;
 * classic SwapBuffers calls driWaitForVBlank before issuing the swap.
 * Upstream (r128_context.c 347-352, radeon_common_context.c 840-848) gives
 * a drawable VBLANK_FLAG_NO_IRQ when the screen's IRQ_NR is 0, and then
 * driWaitForVBlank never waits: swap control exists only with an installed
 * interrupt (fx-legacydrm round 5). The CiukiOS drawable starts with
 * swap_interval 0, so MakeCurrent never runs driDrawableInitVBlank: the
 * first nonzero interval reads the counter as driDrawableInitVBlank does,
 * and the interval flags are set without touching NO_IRQ/SECONDARY. */
int cm_dri_swap_interval(struct cm_dri_device *device,__DRIdrawable *drawable,unsigned irq,int interval) {
    const struct cm_display *display=device->display;
    if(!display || display->read_only || !display->double_buffer || !display->wait_vblank || !irq ||
       device->vblank_broken || (drawable->vblFlags & VBLANK_FLAG_NO_IRQ)) return -ENOTSUP;
    if(interval==-1) return 0;
    if(interval<0) return -EINVAL;
    if(interval && !(drawable->vblFlags & VBLANK_FLAG_INTERVAL)) {
        drmVBlank vbl={0}; vbl.request.type=DRM_VBLANK_RELATIVE;
        if(drawable->vblFlags & VBLANK_FLAG_SECONDARY) vbl.request.type|=DRM_VBLANK_SECONDARY;
        int e=drmWaitVBlank(drawable->driScreenPriv->fd,&vbl);
        if(e) return device->vblank_broken?-ENOTSUP:e;
        drawable->vblSeq=vbl.reply.sequence;
    }
    driSwapControlExtension.setSwapInterval(drawable,(unsigned)interval);
    drawable->vblFlags=(drawable->vblFlags&~(unsigned)(VBLANK_FLAG_INTERVAL|VBLANK_FLAG_THROTTLE|VBLANK_FLAG_SYNC))|
                       (interval?VBLANK_FLAG_INTERVAL:0u);
    return 0;
}

/* The selected-plane present's wait (no DRI buffer swap). A device whose
 * vblank broke during this wait presents the frame (vblank_error stays 0). */
int cm_dri_wait_swap(struct cm_dri_device *device,__DRIdrawable *drawable) {
    GLboolean missed;
    device->vblank_error=0;
    if(driWaitForVBlank(drawable,&missed)) return device->vblank_error;
    return 0;
}
#endif
