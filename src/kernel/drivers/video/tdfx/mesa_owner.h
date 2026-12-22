/* SPDX-License-Identifier: MIT
 * The tdfx Mesa port's view of the existing, qualified tdfx owner. The
 * owner fills it (tdfx3d_owner.c); host tests fake it. */
#ifndef CIUKI_TDFX_MESA_OWNER_H
#define CIUKI_TDFX_MESA_OWNER_H
#include <stdint.h>
#include <stdbool.h>
#include "mesa_drm.h"
#include "../../../../../third_party/glide3x/ciuki/napalm.h"
struct tdfx_mesa_owner {
    int ready;
    uint32_t generation;
    uint16_t device;                  /* PCI device id */
    uint32_t scanout, scanout_pitch;  /* the leased desktop surface in VRAM */
    void *ctx;
    /* Packets that already passed the verifier, or the kernel's own present
     * blit; completes (or fails and is retained) before returning. */
    int (*submit)(void *, const struct tdfx_mesa_config *, const uint32_t *, uint32_t);
    /* Linear VRAM copy inside the owner's heap, after an idle proof. */
    int (*memory)(void *, uint32_t, void *, uint32_t, int);
    void (*lost)(void *);
    unsigned chips; /* zero/one: single die; two/four: virtual DRI screen */
    int (*sli_masks)(unsigned, unsigned, uint32_t, uint32_t [4]);
    int (*sli_enter)(void *);
    int (*sli_leave)(void *, int);
    int (*sli_submit)(void *, const struct tdfx_mesa_config *, const uint32_t *const [4], const uint32_t [4]);
    int (*chip_memory)(void *, unsigned, uint32_t, void *, uint32_t, int);
    int (*resolve)(void *, const struct tdfx_mesa_config *, uint32_t plane,
        uint32_t x, uint32_t y, uint32_t width, uint32_t height, uint16_t *, size_t, void *, uint32_t);
    int (*aa_plan)(const struct tdfx_napalm_aa_request *, struct tdfx_napalm_aa_plan *);
};
struct render3d_service;
struct tdfx_mesa_owner *tdfx3d_mesa_owner(void *device);
/* Pure layout of one client inside [heap_first, heap_end): the RAM ring and
 * command FIFO at heap_first, the linear front buffer, the texture extent,
 * then Glide's tiled back and aux buffers and their LFB view
 * (linhwc.c calcBufferStride/calcBufferSize/calculateLfbStride). */
int tdfx_mesa_layout(uint16_t device, uint32_t width, uint32_t height, uint32_t color_bits, uint32_t depth_bits,
                     uint32_t heap_first, uint32_t heap_end, struct tdfx_mesa_config *);
#endif
