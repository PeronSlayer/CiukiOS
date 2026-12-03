/* SPDX-License-Identifier: MIT. Existing owner only; no PCI or MMIO mapping. */
#ifndef CIUKI_SIS_MESA_DRM_H
#define CIUKI_SIS_MESA_DRM_H
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include "mesa_wire.h"
struct sis_mesa;
struct sis_mesa_config {
    uint32_t width,height,color_bits,depth_bits;
    uint32_t heap_first,heap_bytes,front,back,depth,color_pitch,depth_pitch,texture,texture_bytes;
};
struct sis_mesa_host {
    void *ctx;
    void *(*alloc)(void *,size_t);
    void (*free)(void *,void *);
    int (*submit)(void *,const struct cm_sis_pair *,unsigned);
    int (*idle)(void *);
};
struct sis_mesa *sis_mesa_create(const struct sis_mesa_host *,const struct sis_mesa_config *);
void sis_mesa_destroy(struct sis_mesa *);
/* fx-legacydrm: drm_mm_takedown calls that found allocated nodes (Linux WARNs
 * "Memory manager not clean during takedown"); 0 after every clean close. */
unsigned sis_mesa_unclean_takedowns(void);
int sis_mesa_control(struct sis_mesa *,unsigned,void *,uint32_t);
bool sis_mesa_register(unsigned);
struct drm_driver;
extern const struct drm_driver sis_mesa_drm_driver;
struct sis3d_device;
struct fb_device;
int sis3d_mesa_submit(struct sis3d_device *,const struct cm_sis_pair *,unsigned);
int sis3d_mesa_memory(struct sis3d_device *,const struct sis_mesa_config *,bool,bool);
int sis3d_mesa_transfer(struct sis3d_device *,const struct sis_mesa_config *,unsigned,uint32_t,void *,uint32_t,bool);
int sis3d_mesa_present(struct sis3d_device *,const struct sis_mesa_config *,const struct fb_device *);
/* fx-gpuhist round 24: the windowed swap, one 2D blit per rectangle rect[i] =
 * {sx, sy in the plane at `offset` (the config's front or back), dx, dy on
 * the scanout, width, height} (Mesa 7.11.2 sis_screen.c sisCopyBuffer per
 * cliprect); count 0 proves the engine idle and the guards intact. */
int sis3d_mesa_present_rects(struct sis3d_device *,const struct sis_mesa_config *,const struct fb_device *,uint32_t,
    const uint32_t (*)[6],unsigned);
/* fx-gpuhist round 26 (lead decision 2): the CPU copy of a 16-bit frame of the other layout than the desktop's
 * (sis3d.c sis3d_mesa_present_cpu): after the engine's completion wait the plane is read through the owner's linear
 * window and `copy(ctx, plane, plane_pitch, plane_bytes)` writes it converted onto the screen for the same rectangles
 * the engine copy takes (rect[i] = {sx, sy, dx, dy, w, h}); no 2D register is written. */
typedef int (*sis3d_cpu_copy)(void *ctx,const volatile void *plane,uint32_t pitch,uint64_t plane_bytes);
int sis3d_mesa_present_cpu(struct sis3d_device *,const struct sis_mesa_config *,const struct fb_device *,uint32_t,
                           const uint32_t (*)[6],unsigned,sis3d_cpu_copy,void *);
#endif
