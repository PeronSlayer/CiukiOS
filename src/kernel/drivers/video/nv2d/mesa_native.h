/* SPDX-License-Identifier: GPL-2.0-only
 * Private NV04-NV2x native display ownership, inside NVIDIA.CKM.
 * The display service serializes prepare/begin/write/end/complete. begin
 * follows fbdev_change_begin (writer stopped, console/framebuffer revoked).
 * BIOS alone may borrow BAR1 before heap_acquire establishes normal claims.
 */
#ifndef CIUKI_NV_MESA_NATIVE_H
#define CIUKI_NV_MESA_NATIVE_H
#include "nv2d.h"
struct nv2d_mesa_view {
    struct nv2d *engine;
    struct fb_device fb;
    uint32_t bar0, bar1, bar1_bytes, vram_bytes;
    uint16_t device;
};
int nv2d_mesa_native_begin(struct nv2d_mesa_view *);
int nv2d_mesa_native_heap(uint32_t first, uint32_t bytes);
int nv2d_mesa_native_end(void);
int nv2d_mesa_native_publish(uint32_t offset, uint32_t bytes);
int nv2d_mesa_native_reclaim(void);
bool nv2d_mesa_native_ready(const struct fb_device *);
/* Built and tested, not yet advertised in nv2d_driver: the current render
 * owner excludes active KMS scanout and requires an nv2d acceleration pin.
 * Bind only after sharing the native device/presenter lifetime with GL;
 * otherwise selecting a native present lease regresses hardware GL. */
extern const struct display_mode_provider nv2d_native_modes;
#endif
