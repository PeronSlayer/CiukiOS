/* SPDX-License-Identifier: MIT */
#include <unistd.h> /* Host sysconf enums precede the SDK ABI constants. */
#include "dri_platform.h"
#include <xf86drm.h>
#include <errno.h>
#include "dri_util.h"
#include "vblank.h"
#include <stdlib.h>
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
int drmCommandWrite(int fd,unsigned long command,void *data,unsigned long size) {
    struct cm_dri_device *d=lookup(fd);
    return d && d->command?d->command(d->private,(unsigned)command,data,size):-ENODEV;
}
int drmCommandWriteRead(int fd,unsigned long command,void *data,unsigned long size) {
    return drmCommandWrite(fd,command,data,size);
}
int drmGetLock(int fd,drm_context_t context,drmLockFlags flags) {
    (void)flags;struct cm_dri_device *d=lookup(fd);
    if(!d || !d->lock) return -ENODEV;
    *d->lock=DRM_LOCK_HELD|context;return 0;
}
int drmUnlock(int fd,drm_context_t context) {
    (void)context;struct cm_dri_device *d=lookup(fd);
    if(!d || !d->lock) return -ENODEV;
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
int drmWaitVBlank(int fd,drmVBlankPtr vbl) {
    struct cm_dri_device *d=lookup(fd);
    if(!d) return -ENODEV;
    if(!vbl) return -EINVAL;
    unsigned type=(unsigned)vbl->request.type;
    if(type!=DRM_VBLANK_ABSOLUTE && type!=DRM_VBLANK_RELATIVE) return -ENOTSUP;
    if(d->display->read_only || !d->display->wait_vblank) return -ENOTSUP;
    uint32_t sequence=0;
    int e=d->display->wait_vblank(d->display->opaque,type==DRM_VBLANK_RELATIVE,
                                vbl->request.sequence,&sequence);
    d->vblank_error=e;
    if(e) return e;
    vbl->reply.type=(drmVBlankSeqType)type;
    vbl->reply.sequence=sequence;
    vbl->reply.tval_sec=0; vbl->reply.tval_usec=0;
    return 0;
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

/* Mesa 7.11.2 driSwapControlExtension stores the per-drawable interval;
 * classic SwapBuffers calls driWaitForVBlank before issuing the swap.
 * Enable its interval path without claiming that DMA IRQs are installed. */
int cm_dri_swap_interval(const struct cm_display *display,__DRIdrawable *drawable,int interval) {
    if(display->read_only || !display->double_buffer || !display->wait_vblank) return -ENOTSUP;
    if(interval==-1) return 0;
    if(interval<0) return -EINVAL;
    if(interval && !(drawable->vblFlags & VBLANK_FLAG_INTERVAL)) {
        drmVBlank vbl={0}; vbl.request.type=DRM_VBLANK_RELATIVE;
        int e=drmWaitVBlank(drawable->driScreenPriv->fd,&vbl);
        if(e) return e;
        drawable->vblSeq=vbl.reply.sequence;
    }
    driSwapControlExtension.setSwapInterval(drawable,(unsigned)interval);
    drawable->vblFlags=interval?VBLANK_FLAG_INTERVAL:0;
    return 0;
}

int cm_dri_wait_swap(struct cm_dri_device *device,__DRIdrawable *drawable) {
    GLboolean missed;
    device->vblank_error=0;
    if(driWaitForVBlank(drawable,&missed)) return device->vblank_error?device->vblank_error:-EIO;
    return 0;
}
