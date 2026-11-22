/* SPDX-License-Identifier: MIT; private MGA owner boundary. */
#ifndef CIUKI_MGA_MESA_DRM_H
#define CIUKI_MGA_MESA_DRM_H
#include <stdint.h>
#include <stddef.h>
struct mga_mesa_drm;
struct mga_mesa_host {
    void *ctx;
    void *(*alloc)(void *,size_t);
    void (*free)(void *,void *);
    int (*submit)(void *,const uint32_t *,unsigned,const void *,unsigned,const void *,unsigned);
};
struct mga_mesa_config {
    uint32_t chipset,width,height,color_bits,depth_bits;
    uint32_t heap_first,heap_bytes,front,back,depth,color_pitch,depth_pitch,texture,texture_bytes;
    uint32_t warp_bus,vertex_bus,primary_bus;
};
struct mga_mesa_stats { uint64_t submissions,words,draws,rejected; };
struct mga_mesa_drm *mga_mesa_create(const struct mga_mesa_host *,const struct mga_mesa_config *);
void mga_mesa_destroy(struct mga_mesa_drm *);
int mga_mesa_control(struct mga_mesa_drm *,unsigned,void *,uint32_t);
/* fx-q3cpu round 5: the bytes of a CONTROL record that go back to the
 * caller (render3d drm.h control_out): header, ioctl argument (SET_FENCE's
 * fence; Mesa mgaioctl.c sends it with drmCommandWriteRead, an _IOWR the
 * Linux v3.3 drm_ioctl copies back by the caller's command direction) and
 * the SAREA copy upstream updated (Linux shares the SAREA with the client). */
uint32_t mga_mesa_reply_bytes(uint32_t,const void *,uint32_t);
int mga_mesa_warp_initialize(struct mga_mesa_drm *,void *,uint32_t (*)(void *,unsigned),void (*)(void *,unsigned,uint32_t));
void mga_mesa_get_stats(const struct mga_mesa_drm *,struct mga_mesa_stats *);
extern const struct drm_driver matrox_mesa_drm_driver;
#endif
