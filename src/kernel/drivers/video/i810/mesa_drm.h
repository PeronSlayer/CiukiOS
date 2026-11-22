/* SPDX-License-Identifier: MIT */
#ifndef CIUKI_I810_MESA_DRM_H
#define CIUKI_I810_MESA_DRM_H
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "../drm/drm.h"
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
int i8103d_mesa_initialize(struct i8103d_device *,const struct i810_mesa_config *);
#endif
