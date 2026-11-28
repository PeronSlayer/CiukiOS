/* SPDX-License-Identifier: MIT
 * The kernel side of the Riva 128 3D session's render3d exchange, as a host model (shared by
 * riva_module_test.c and riva_wgl_test.c): the QUERY/OPEN answers of
 * src/kernel/drivers/video/riva128/nv3_3d_drm.c, CONTROL SUBMIT (the D5 verifier, the executor and the
 * chip model of riva_chip_model.h) and IDLE, UPLOAD/READ of the four regions, CLOSE. The production
 * driver has its own adapter test (riva128_adapter_test.c, 64 bit). Include after ciuki_mesa.h,
 * device.h and riva_chip_model.h. */
#ifndef RIVA_KERNEL_MODEL_H
#define RIVA_KERNEL_MODEL_H
#include "riva_wire.h"

static struct { int open; unsigned token, generation, opens, closes, uploads, reads, queries, family, revokes; int force_submit_error; } kernel;
static unsigned plane_base(unsigned region, unsigned *bytes)
{
    switch (region) {
    case CIUKI_DRM_TEXTURE: *bytes = layout.texture_bytes; return layout.texture;
    case CIUKI_DRM_FRONT: *bytes = layout.pitch * HEIGHT; return layout.front;
    case CIUKI_DRM_BACK: *bytes = layout.pitch * HEIGHT; return layout.back;
    case CIUKI_DRM_DEPTH: *bytes = layout.pitch * HEIGHT; return layout.depth;
    }
    *bytes = 0;
    return 0;
}
static void fill_info(struct ciuki_drm_info *info, unsigned generation)
{
    *info = (struct ciuki_drm_info){.version = CIUKI_DRM_VERSION, .driver = kernel.family ? kernel.family : CIUKI_RIVA_DRIVER_ID,
        .chipset = CIUKI_RIVA_CHIPSET, .generation = generation, .width = WIDTH, .height = HEIGHT,
        .color_bits = 16, .depth_bits = 16, .heap_first = layout.back, .heap_bytes = layout.usable_bytes - layout.back,
        .front = layout.front, .back = layout.back, .depth = layout.depth, .color_pitch = layout.pitch,
        .depth_pitch = layout.pitch, .texture = layout.texture, .texture_bytes = layout.texture_bytes};
}
static void reset_model(void)
{
    memset(&vstate, 0, sizeof(vstate));
    memset(&chip, 0, sizeof(chip));
    control_word = 0;
}
/* The display owner ended the 3D session (a revoke, a mode change): nothing of it is kept. Every request
 * of the old session is refused with -EACCES; the video memory it used holds garbage for the next one. */
static void kernel_revoke(void)
{
    kernel.open = 0;
    ++kernel.revokes;
    memset(vram + layout.front, 0xa5, layout.usable_bytes - layout.front);
}
static int kernel_call(void *unused, struct ciuki_w32_render3d_args *a, void *data)
{
    unsigned base, bytes;
    (void)unused;
    assert(a->action == CIUKI_R3D_DRM);
    switch (a->kind) {
    case CIUKI_DRM_QUERY:
        ++kernel.queries;
        if (a->width != WIDTH || a->height != HEIGHT) return -95;
        fill_info(data, 0);
        return 0;
    case CIUKI_DRM_OPEN:
        if (a->width != WIDTH || a->height != HEIGHT) return -95;
        if (kernel.open) return -16;
        assert(a->token && a->bytes >= sizeof(struct ciuki_drm_info));
        fill_info(data, a->generation);
        a->context = 1;
        a->result = 1;
        kernel.open = 1;
        kernel.token = a->token;
        kernel.generation = a->generation;
        ++kernel.opens;
        reset_model();
        return 0;
    case CIUKI_DRM_CLOSE:
        if (!kernel.open || a->context != 1) return -22;
        kernel.open = 0;
        ++kernel.closes;
        return 0;
    case CIUKI_DRM_CONTROL:
        if (!kernel.open || a->token != kernel.token || a->generation != kernel.generation || a->context != 1)
            return -13;
        if (kernel.force_submit_error) return kernel.force_submit_error;
        if (a->resource == CIUKI_RIVA_CMD_IDLE) { assert(!a->bytes); ++idle_calls; return 0; }
        assert(a->resource == CIUKI_RIVA_CMD_SUBMIT && a->bytes && !(a->bytes % 8u) && a->bytes / 8u <= CIUKI_RIVA_MAX_PAIRS);
        return submit(0, data, a->bytes / 8u);
    case CIUKI_DRM_UPLOAD:
    case CIUKI_DRM_READ:
        if (!kernel.open || a->context != 1) return -13;
        base = plane_base(a->format, &bytes);
        if (!bytes || a->resource > bytes || a->bytes > bytes - a->resource || a->bytes > CIUKI_RIVA_TRANSFER_BYTES) return -22;
        if (a->kind == CIUKI_DRM_UPLOAD) { memcpy(vram + base + a->resource, data, a->bytes); ++kernel.uploads; }
        else { memcpy(data, vram + base + a->resource, a->bytes); ++kernel.reads; }
        return 0;
    }
    return -25;
}

#endif
