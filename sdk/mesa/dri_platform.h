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
    unsigned major,minor,patch;
    int vblank_error; /* Last swap wait error, propagated by the family. */
    void *buffers; /* Optional family-owned RAM buffer map, never device mmap. */
};
int cm_dri_open(struct cm_dri_device *);
void cm_dri_close(int);
struct __DRIdrawableRec;
int cm_dri_wait_swap(struct cm_dri_device *,struct __DRIdrawableRec *);
int cm_dri_swap_interval(const struct cm_display *,struct __DRIdrawableRec *,int);

#endif
