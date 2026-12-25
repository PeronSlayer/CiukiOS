/* SPDX-License-Identifier: MIT */
#ifndef CIUKI_I810_MESA_DRM_H
#define CIUKI_I810_MESA_DRM_H
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#ifndef I810_DRM_OWNER_HOST
#include "../drm/drm.h"
#else
struct drm_driver;
#endif
struct i810_mesa_config {
    uint32_t chipset,width,height,pitch,heap_first,heap_bytes;
    uint32_t front,back,depth,texture,texture_bytes;
};
struct i810_mesa_host {
    void *ctx;
    void *(*alloc)(void *,size_t);
    void (*free)(void *,void *);
    int (*submit)(void *,const uint32_t *,unsigned);
};
struct i810_mesa;
int i810_mesa_plan(struct i810_mesa_config *);
struct i810_mesa *i810_mesa_create(const struct i810_mesa_host *,const struct i810_mesa_config *);
void i810_mesa_destroy(struct i810_mesa *);
int i810_mesa_control(struct i810_mesa *,unsigned,void *,uint32_t);
/* fx-q3cpu round 5: the bytes of a CONTROL record that go back to the
 * caller (render3d drm.h control_out): the record's SAREA copy, where the
 * control writes last_enqueue/last_dispatch/last_quiescent (Linux i810_dma.c
 * writes them into the shared SAREA, which the client reads directly). */
uint32_t i810_mesa_reply_bytes(uint32_t,const void *,uint32_t);
extern const struct drm_driver i810_mesa_drm_driver;
struct i8103d_device;
struct fb_device;
int i8103d_mesa_submit(struct i8103d_device *,const uint32_t *,unsigned);
int i8103d_mesa_transfer(struct i8103d_device *,const struct i810_mesa_config *,uint32_t,uint32_t,void *,uint32_t,bool);
int i8103d_mesa_guards(struct i8103d_device *,const struct i810_mesa_config *,bool);
int i8103d_mesa_present(struct i8103d_device *,const struct i810_mesa_config *,const struct fb_device *);
int i8103d_mesa_present_plane(struct i8103d_device *,const struct i810_mesa_config *,const struct fb_device *,uint32_t);
/* fx-gpuhist round 24: the windowed swap on an RGB565 desktop, one GFX_OP_BLT per rectangle rect[i] = {sx, sy in
 * the plane at `offset` (the config's front or back), dx, dy on the scanout, width, height} (Linux i810_dma.c
 * i810_dma_dispatch_swap per cliprect); count 0 proves the guards and the ring idle. */
int i8103d_mesa_present_rects(struct i8103d_device *,const struct i810_mesa_config *,const struct fb_device *,uint32_t,
    const uint32_t (*)[6],unsigned);
int i8103d_mesa_initialize(struct i8103d_device *,const struct i810_mesa_config *);
#endif
