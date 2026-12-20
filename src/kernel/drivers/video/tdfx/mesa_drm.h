/* SPDX-License-Identifier: MIT. Existing tdfx owner only; no PCI or MMIO
 * mapping. The copied command-FIFO verifier of the tdfx Mesa port. */
#ifndef CIUKI_TDFX_MESA_DRM_H
#define CIUKI_TDFX_MESA_DRM_H
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include "mesa_wire.h"
/* The client's private extents in card memory (mesa_owner.c layout). The
 * front buffer is linear (color_pitch bytes); back and aux are tiled with
 * tile_stride tiles of 128 bytes x 32 lines per row of tiles, the layout
 * glide3x/h5/minihwc/linhwc.c calcBufferStride/calcBufferSize give them. */
struct tdfx_mesa_config {
    uint32_t device;                 /* PCI device id (tdfx_PCI_IDS) */
    uint32_t width, height, color_bits, depth_bits;
    uint32_t fifo, front, color_pitch;
    uint32_t back, depth, tile_stride, buffer_bytes;
    uint32_t texture, texture_bytes;
    /* Physical sample storage is private to the checked platform adapter.
     * The client verifier continues to accept the logical primary bases. */
    uint32_t samples, sli_count, samples_per_chip;
    uint32_t second_front, second_back, second_depth;
    bool force_old, legacy_offsets;
    struct cm_tdfx_jitter jitter;
};
struct tdfx_mesa_host {
    void *ctx;
    void *(*alloc)(void *, size_t);
    void (*free)(void *, void *);
    /* Verified packets, whole packets only; completes before returning. */
    int (*submit)(void *, const uint32_t *, uint32_t);
    int (*idle)(void *);
};
struct tdfx_mesa_stats {
    uint64_t submissions, words, draws, fills, blits, texture_words, dropped, refused;
};
struct tdfx_mesa;
struct tdfx_mesa *tdfx_mesa_create(const struct tdfx_mesa_host *, const struct tdfx_mesa_config *);
void tdfx_mesa_destroy(struct tdfx_mesa *);
int tdfx_mesa_control(struct tdfx_mesa *, unsigned, void *, uint32_t);
void tdfx_mesa_stats(const struct tdfx_mesa *, struct tdfx_mesa_stats *);
/* Pure: the verifier's verdict on one packet stream, nothing submitted and
 * no state kept (tests and the boundary audit). */
int tdfx_mesa_check(struct tdfx_mesa *, const uint32_t *, uint32_t);
bool tdfx_mesa_napalm(uint32_t device);
/* The Linux tdfx module (third_party/linux-dri1-drm/tdfx, mesa_linux.c). */
bool tdfx_linux_device(uint16_t vendor, uint16_t device);
void tdfx_linux_version(int *major, int *minor, int *patch, const char **name);
struct drm_driver;
extern const struct drm_driver tdfx_mesa_drm_driver;
#endif
