/* Private copied MPEG packet service, not an Xlib/SDK ABI. SPDX-License-Identifier: MIT */
#ifndef CHROME_XVMC_PACKETS_H
#define CHROME_XVMC_PACKETS_H
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "gen/via_xvmc_vld_types.h"
struct chrome_xvmc_packets;
/* Private projection of the original ViaXvMCContext matrix/stride fields.
 * It belongs to one native context; no device pointer or packet storage is
 * retained here. The original functions initialize and selectively load it. */
struct chrome_xvmc_matrices {
    unsigned yStride;
    unsigned char intra_quantiser_matrix[64];
    unsigned char non_intra_quantiser_matrix[64];
    unsigned char chroma_intra_quantiser_matrix[64];
    unsigned char chroma_non_intra_quantiser_matrix[64];
    int intraLoaded;
    int nonIntraLoaded;
    int chromaIntraLoaded;
    int chromaNonIntraLoaded;
};
void chrome_xvmc_matrices_init(struct chrome_xvmc_matrices *);
int chrome_xvmc_matrices_load(struct chrome_xvmc_matrices *, const XvMCQMatrix *);
/* Restore only while this encoder owns no pending commands. The native caller
 * has relinquished the decoder, so its original luma loaded flags reset. */
int chrome_xvmc_packets_restore_matrices(struct chrome_xvmc_packets *, const struct chrome_xvmc_matrices *);
int chrome_xvmc_packets_save_matrices(struct chrome_xvmc_packets *, struct chrome_xvmc_matrices *);
struct chrome_xvmc_packet_io {
    void *ctx;
    void *(*alloc)(void *, size_t);
    void (*free)(void *, void *);
    /* Trusted native caller only: authenticate typed references and hold
     * presenter/owner exclusion before supplying this callback. It consumes
     * a copied batch synchronously; it never retains words, even on failure.
     * wait_flags are the original LL_MODE_* predicates, not an idle proof. */
    /* pci is the original normal library's dedicated video/PCI buffer;
     * false follows the context's original AGP/PCI decoder selection. */
    int (*submit)(void *, const uint32_t *words, unsigned count, unsigned wait_flags, bool pci);
    /* Complete preceding DMA/decoder/video work. Required by the original
     * Pro video-buffer path, independently of copied-batch acceptance. */
    int (*idle)(void *);
    int (*read)(void *, uint32_t offset, uint32_t *value);
};
struct chrome_xvmc_packets *chrome_xvmc_packets_create(bool pro, const struct chrome_xvmc_packet_io *);
void chrome_xvmc_packets_destroy(struct chrome_xvmc_packets *);
int chrome_xvmc_packets_reset(struct chrome_xvmc_packets *);
int chrome_xvmc_packets_stride(struct chrome_xvmc_packets *, unsigned y_stride);
int chrome_xvmc_packets_surface(struct chrome_xvmc_packets *, unsigned index,
                               uint32_t y, uint32_t u, uint32_t v);
/* Trusted caller validates all original plane footprints against owned BOs. */
int chrome_xvmc_packets_video_address(struct chrome_xvmc_packets *, uint32_t y, uint32_t u,
                                      uint32_t v, unsigned pitch);
int chrome_xvmc_packets_video_flip(struct chrome_xvmc_packets *, unsigned flags, bool progressive);
/* Original eight-bit subpicture clear through the complete viaBlit encoder.
 * The native caller must validate the entire destination against its BO. */
int chrome_xvmc_packets_fill(struct chrome_xvmc_packets *, uint32_t destination,
                            unsigned pitch, unsigned width, unsigned height, unsigned color);
int chrome_xvmc_packets_copy(struct chrome_xvmc_packets *, uint32_t source, unsigned source_pitch,
                            uint32_t destination, unsigned destination_pitch,
                            unsigned width, unsigned height);
int chrome_xvmc_packets_subpicture(struct chrome_xvmc_packets *, uint32_t offset, unsigned pitch,
                                  bool ia44, const uint32_t palette[16]);
int chrome_xvmc_packets_subpicture_selected(struct chrome_xvmc_packets *, uint32_t offset, bool *selected);
int chrome_xvmc_packets_subpicture_disabled(struct chrome_xvmc_packets *, bool *disabled);
int chrome_xvmc_packets_subpicture_off(struct chrome_xvmc_packets *);
int chrome_xvmc_packets_picture(struct chrome_xvmc_packets *, unsigned width, unsigned height,
                               const XvMCMpegControl *, const XvMCQMatrix *);
int chrome_xvmc_packets_validate_picture(unsigned width, unsigned height, const XvMCMpegControl *);
/* A zero start_code preserves the supplied stream. Other values are the
 * already encoded start word used by the original viaMpegWriteSlice. */
int chrome_xvmc_packets_slice(struct chrome_xvmc_packets *, const void *, size_t bytes, uint32_t start_code);
int chrome_xvmc_packets_flush(struct chrome_xvmc_packets *);
#endif
