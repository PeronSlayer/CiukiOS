/* SPDX-License-Identifier: MIT
 * fx-intelops round 4 item 3: the Mesa 7.11.2 i810 client transport over the
 * Linux v6.1.100 i810 DRM module (docs/design/i810-drm-complete.md section 9).
 * A client is a DRM file of the live module (the X DRI1 server opened it,
 * drm_owner.h); each call of the SDK's copied wire (sdk/mesa/drivers/i810
 * wire.h) runs as the client's own ioctls do on Linux, under the DRM lock:
 * the SAREA image is copied in, GETBUF/VERTEX/CLEAR/SWAP/FLIP/GETAGE/FLUSH
 * go through ci810_ioctl, the SAREA is copied back. Private kernel
 * interface (INTEL.CKM). */
#ifndef CIUKI_I810_MESA_MODULE_H
#define CIUKI_I810_MESA_MODULE_H
#include <stdint.h>
#include <stdbool.h>
struct i810_mesa_module;
/* The screen the X DRI1 master published (I810DRIRec). */
struct i810_mesa_module_screen {
    uint32_t chipset, width, height, pitch, front, back, depth, texture, texture_bytes;
};
/* Published metadata only: no DRM file, allocation, GTT or engine work. */
int i810_mesa_module_query(struct i810_mesa_module_screen *);
/* -ENODEV without a live module with a published screen; -ENOMEM. */
int i810_mesa_module_open(struct i810_mesa_module **, struct i810_mesa_module_screen *);
/* -EBUSY while an i8103d borrow holds the module (retry). */
int i810_mesa_module_close(struct i810_mesa_module *);
/* Round 11: close an opened client the caller will not use; a refused
 * close parks it on the owner's orphan list (retried by its reap). */
void i810_mesa_module_discard(struct i810_mesa_module *);
/* One wire call: command DRM_I810_*, data a struct cm_i810_wire followed by
 * vertex_bytes of vertices; the wire's state is the SAREA copy returned. */
int i810_mesa_module_control(struct i810_mesa_module *, unsigned command, void *data, uint32_t bytes);
/* CPU access to [offset, offset + bytes) of the client's planes/texture
 * region through the owner's aperture mapping, under the DRM lock. */
int i810_mesa_module_access(struct i810_mesa_module *, uint32_t offset, void *data, uint32_t bytes, bool write);
/* CPU publication of a retired offscreen plane. Rectangle words are
 * source x/y, destination x/y, width/height; all are checked before writes.
 * Target is a kernel-owned RGB565 or XRGB8888 display view, never user VA. */
struct i810_mesa_surface { void *pixels; uint32_t width, height, pitch, bytes, bpp; };
int i810_mesa_module_present(struct i810_mesa_module *, bool back,
    const struct i810_mesa_surface *, const uint32_t (*rects)[6], unsigned count);
#endif
