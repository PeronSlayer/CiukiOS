/* SPDX-License-Identifier: MIT; private complete-driver platform interface. */
#ifndef CIUKI_UC_MESA_DRM_H
#define CIUKI_UC_MESA_DRM_H
#include <stdint.h>
#include <stddef.h>
struct uc_mesa_drm;
struct uc_mesa_host {
    void *ctx;
    void *(*alloc)(void *,size_t);
    void (*free)(void *,void *);
    /* Verified MMIO register/value pairs, synchronously idle on success. */
    int (*submit)(void *,const uint32_t *,unsigned);
};
struct uc_mesa_config {
    uint32_t chipset,width,height,color_bits,depth_bits;
    uint32_t heap_first,heap_bytes;
    uint32_t front,back,depth,color_pitch,depth_pitch,texture,texture_bytes;
};
struct uc_mesa_stats { uint64_t submissions,writes,draws,rejected; };
struct uc_mesa_drm *uc_mesa_create(const struct uc_mesa_host *,const struct uc_mesa_config *);
void uc_mesa_destroy(struct uc_mesa_drm *);
int uc_mesa_ioctl(struct uc_mesa_drm *,unsigned,void *,size_t);
int uc_mesa_wire(struct uc_mesa_drm *,unsigned,void *,uint32_t);
/* fx-q3cpu round 5: the transport's copy_from_user (drm.h drm_user_copy),
 * declared here so the verifier needs no framework header. */
struct uc_mesa_user { void *ctx; int (*read)(void *,void *,uint32_t,uint32_t); };
/* CONTROL_REF (ciuki_drm_ioctl_ref): argument is the kernel copy of the
 * record head (ALLOCMEM/FREEMEM's four words, nothing for PCICMD/FLUSH);
 * PCICMD's command words are the caller's data range, which upstream's
 * copy_from_user reads once into pci_buf through user. */
int uc_mesa_wire_ref(struct uc_mesa_drm *,unsigned,void *,uint32_t,uint32_t,uint32_t,const struct uc_mesa_user *);
/* Linux drm_ioctl's out_size for the record of command (via_drm.h:
 * DRM_IOCTL_VIA_ALLOCMEM is DRM_IOWR, FREEMEM/PCICMD/CMDBUFFER DRM_IOW,
 * FLUSH DRM_IO): ALLOCMEM's four words go back, nothing else. */
uint32_t uc_mesa_reply_bytes(uint32_t,const void *,uint32_t);
void uc_mesa_stats(const struct uc_mesa_drm *,struct uc_mesa_stats *);
struct drm_driver;
extern const struct drm_driver unichrome_mesa_drm_driver;
#endif
