/* SPDX-License-Identifier: MIT
 * One shared libdrm personality. Families register copied-control callbacks;
 * fake fd numbers never name host or guest device descriptors. */
#ifndef CIUKI_MESA_DRI_PLATFORM_H
#define CIUKI_MESA_DRI_PLATFORM_H
#include "device.h"
struct cm_dri_device {
    const struct cm_display *display;
    void *private;
    int (*command)(void *,unsigned,void *,size_t);
    volatile unsigned *lock;
    int kernel_lock; /* Private DRI personality: original DRM lock ioctls. */
    unsigned major,minor,patch;
    int vblank_error; /* Last swap wait error, propagated by the family. */
    /* fx-legacydrm round 5: a wait the kernel ended after its 3 s bound
     * (drm_wait_vblank_ioctl -EBUSY: the interrupt does not deliver
     * vblanks). Sticky for the device: no further waits, no swap control. */
    int vblank_broken;
    void *buffers; /* Optional family-owned RAM buffer map, never device mmap. */
};
int cm_dri_open(struct cm_dri_device *);
void cm_dri_close(int);
/* Private descriptor lookup for BO transports; never a host descriptor. */
const struct cm_display *cm_dri_display(int);
struct __DRIdrawableRec;
int cm_dri_wait_swap(struct cm_dri_device *,struct __DRIdrawableRec *);
/* irq: the screen's GETPARAM IRQ_NR answer (Mesa's r128Screen->irq /
 * radeonScreen->irq); 0 means no installed interrupt, no swap control. */
int cm_dri_swap_interval(struct cm_dri_device *,struct __DRIdrawableRec *,unsigned irq,int);

#endif
