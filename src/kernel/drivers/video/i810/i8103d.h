/* Private source-backed packet planner. No device ownership or public ABI.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_I810_3D_H
#define CIUKI_I810_3D_H
#include "../render3d.h"
#define I8103D_WORDS 7168u
#define I8103D_GUARD 4096u
#define I8103D_TEXTURE_MIN (256u * 1024u)
/* GPU offsets, never CPU physical addresses. The eventual owner must prove
 * GTT backing and render-buffer tiling separately before emitting a plan. */
struct i8103d_heap {
    struct render3d_extent range;
    uint32_t texture_first;
    uint32_t device_id;
};
struct i8103d_image {
    uint32_t pitch, payload, reserved;
    uint32_t level_offset[R3D_MIPS];
};
int i8103d_image_layout(const struct render3d_resource *, struct i8103d_image *);
int i8103d_validate(const struct i8103d_heap *, const struct render3d_request *,
                    struct render3d_resource *const [R3D_REFS]);
/* No partial output, including on insufficient capacity. These plans are
 * research/test data until the production owner/layout gate is closed. */
int i8103d_encode(const struct i8103d_heap *, const struct render3d_request *,
                  struct render3d_resource *const [R3D_REFS], uint32_t *, size_t, size_t *);
/* Texture destinations contain both guards. Only the payload is modified. */
int i8103d_pack_texture(const struct render3d_resource *, void *, size_t);
uint16_t i8103d_rgb565(uint32_t);
uint32_t i8103d_expand565(uint16_t);
const struct render3d_backend *i8103d_backend(void);
struct i810_engine;
void i8103d_boot_diagnostic(struct i810_engine *);
#endif
