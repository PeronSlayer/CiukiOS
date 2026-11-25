/* SPDX-License-Identifier: MIT */
#include "dri_platform.h"
#include <xf86drm.h>
#include <errno.h>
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
/* fx-legacydrm: libdrm drmWaitVBlank is DRM_IOCTL_WAIT_VBLANK on the
 * union (request in, reply out). The kernel's DRM core answers it from the
 * family module's installed interrupt; without one the device answers
 * -EOPNOTSUPP, as Linux drm_wait_vblank_ioctl for a legacy driver with
 * dev->irq_enabled clear, and Mesa's driWaitForVBlank reports it once.
 * Linux drm_ioctl copies the _IOWR record back whatever the handler
 * returned (the reply is filled also after EBUSY), and libdrm clears
 * DRM_VBLANK_RELATIVE after each ioctl; the kernel's EINTR retry loop of
 * libdrm has no case here (CiukiOS kernel waits are not interrupted). */
int drmWaitVBlank(int fd,drmVBlankPtr vbl) {
    struct cm_dri_device *d=lookup(fd);
    if(!d || !vbl) return -EINVAL;
    if(!d->display || !d->display->wait_vblank) return -ENOTSUP;
    struct ciuki_drm_wait_vblank w={.type=(uint32_t)vbl->request.type,.sequence=vbl->request.sequence};
    int e=d->display->wait_vblank(d->display->opaque,&w);
    vbl->reply.type=(drmVBlankSeqType)(w.type&~(uint32_t)DRM_VBLANK_RELATIVE); vbl->reply.sequence=w.sequence;
    vbl->reply.tval_sec=(long)w.tval_sec; vbl->reply.tval_usec=(long)w.tval_usec;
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
