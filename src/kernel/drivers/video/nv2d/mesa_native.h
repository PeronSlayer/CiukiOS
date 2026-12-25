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
int nv2d_mesa_native_pause(void);
int nv2d_mesa_native_publish(uint32_t offset, uint32_t bytes);
int nv2d_mesa_native_reclaim(void);
/* A published DDX keeps CPU pointers at the retained heap VA. Delegate
 * only the exact live fbdev front into that VA, with a registry view;
 * close/revoke it from stop before fbdev quiesces its parent claim. */
int nv2d_mesa_native_cpu_begin(const struct fb_device *);
int nv2d_mesa_native_cpu_end(void);
bool nv2d_mesa_native_ready(const struct fb_device *);
const struct accel_ops *nv2d_mesa_native_accel(const struct fb_device *);
bool nv2d_mesa_native_matches(const struct fb_device *);
const struct accel_ops *nv2d_mesa_native_guard(void);
/* First completed classic desktop frame queues ordinary console adoption. */
void nv2d_mesa_desktop_presented(uint32_t generation);
/* Shared native display/GL lifetime. Indexed/legacy modes retain the
 * provider's software refusal and the display service's firmware path. */
extern const struct display_mode_provider nv2d_native_modes;
#endif
