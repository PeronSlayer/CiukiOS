/* Private source-backed RGB565 planner, backend and qualification interface.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_I810_3D_H
#define CIUKI_I810_3D_H
#include "../render3d.h"
#include "../render3d_qualify.h"
#define I8103D_WORDS 7168u
#define I8103D_GUARD 4096u
#define I8103D_TEXTURE_MIN (256u * 1024u)
/* GPU offsets, never CPU physical addresses. Only the common 2D owner may
 * supply a heap after proving existing BIOS backing and registry exclusion. */
struct i8103d_heap {
    struct render3d_extent range;
    uint32_t texture_first;
    uint32_t device_id;
};
struct i8103d_image {
    uint32_t pitch, payload, reserved, fence_bytes;
    uint32_t level_offset[R3D_MIPS];
};
int i8103d_image_layout(const struct render3d_resource *, struct i8103d_image *);
int i8103d_validate(const struct i8103d_heap *, const struct render3d_request *,
                    struct render3d_resource *const [R3D_REFS]);
/* No partial output, including on insufficient capacity. Clear/copy flags
 * are serialized as state only; the runtime performs those CPU operations. */
int i8103d_encode(const struct i8103d_heap *, const struct render3d_request *,
                  struct render3d_resource *const [R3D_REFS], uint32_t *, size_t, size_t *);
/* Texture destinations contain both guards. Only the payload is modified. */
int i8103d_pack_texture(const struct render3d_resource *, void *, size_t);
uint32_t i8103d_base(const struct render3d_resource *);
uint32_t i8103d_fence(const struct render3d_resource *);
uint16_t i8103d_rgb565(uint32_t);
uint32_t i8103d_expand565(uint16_t);
const struct render3d_backend *i8103d_backend(void);
/* All offsets are GTT offsets within a positively reserved heap. Aperture
 * callbacks see the source-backed CPU fence view, never arbitrary host RAM.
 * submit must consume a complete qword-aligned plan and prove completion.
 * finish re-emits the baseline and restores borrowed rings/fences. */
struct i8103d_io {
    void *ctx;
    int (*enter)(void *, uint32_t);
    void (*leave)(void *);
    int (*begin)(void *);
    int (*fence)(void *, unsigned, uint32_t);
    uint32_t (*read)(void *, uint32_t, unsigned);
    void (*write)(void *, uint32_t, uint32_t, unsigned);
    int (*submit)(void *, const uint32_t *, size_t);
    int (*finish)(void *, const uint32_t *, size_t);
    int (*idle)(void *);
    int (*check2d)(void *);
    void (*fault)(void *);
};
struct i8103d_device {
    struct render3d_qualification *qualification;
    struct i8103d_heap heap;
    struct i8103d_io io;
    uint32_t generation, width, height;
    bool qualified, probing, locked, lost;
    struct render3d_service *consumer;
    uint32_t commands[I8103D_WORDS];
    uint32_t baseline[I8103D_WORDS];
    struct render3d_request baseline_request;
    uint64_t triangles, submissions;
    uint32_t max_color_error, max_depth_error, failed_phase;
};
int i8103d_probe(struct i8103d_device *, const struct render3d_host *);
int i8103d_owner_attach(struct render3d_service *, const struct render3d_host *, uint32_t);
struct i810_engine;
void i8103d_boot_diagnostic(struct i810_engine *);
#endif
