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
void uc_mesa_stats(const struct uc_mesa_drm *,struct uc_mesa_stats *);
struct drm_driver;
extern const struct drm_driver unichrome_mesa_drm_driver;
#endif
