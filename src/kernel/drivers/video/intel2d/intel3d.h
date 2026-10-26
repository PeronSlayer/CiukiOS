/* Contained gen2 command candidate, not a live owner or qualification token.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_INTEL3D_PRIVATE_H
#define CIUKI_INTEL3D_PRIVATE_H
#include "../render3d.h"

#define INTEL3D_WORDS 128u
#define INTEL3D_SAVED_WORDS 256u
#define INTEL3D_LIMIT 64u
#define INTEL3D_TEXTURE_BYTES (256u * 1024u)
#define INTEL3D_WAIT_US 50000u

/* All offsets are GPU aperture offsets inside a separately claimed heap.
 * The owner must provide pinned backing, presenter/engine serialization,
 * generation checks and bounded callbacks. No callback may allocate or log.
 * submit completes publication, gen2 flush, breadcrumb AND engine idle;
 * idle proves CPU access safe. Neither success is inferred from ring empty.
 * save/restore cover every affected state word; failed idle forbids restore.
 * No production owner supplies these hooks until the design gates close. */
struct intel3d_io {
    void *ctx;
    bool (*owns)(void *, uint32_t, struct render3d_extent);
    int (*enter)(void *, uint32_t);
    void (*leave)(void *);
    uint64_t (*now)(void *);
    int (*idle)(void *, uint64_t);
    int (*save)(void *, uint32_t *, unsigned, uint64_t);
    int (*restore)(void *, const uint32_t *, unsigned, uint64_t);
    int (*read)(void *, uint32_t, void *, unsigned);
    int (*write)(void *, uint32_t, const void *, unsigned);
    int (*submit)(void *, const uint32_t *, unsigned, uint64_t);
    void (*quarantine)(void *);
};
struct intel3d_packet {
    unsigned count;
    uint32_t words[INTEL3D_WORDS];
};
struct intel3d_device {
    struct intel3d_io io;
    struct render3d_extent heap;
    uint32_t generation;
    uint16_t pci_device;
    bool qualified, probing, locked, lost;
    bool fullsize_qualified, precision_qualified;
    uint32_t mode_width, mode_height, texture_bytes;
    uint64_t packets, triangles, transfers;
};
/* Pure helpers; no callback, write or application-visible capability. */
uint32_t intel3d_fixed_ieee(int32_t, unsigned);
int intel3d_layout(struct render3d_resource *);
uint32_t intel3d_mip_row(const struct render3d_resource *, unsigned);
int intel3d_validate(const struct intel3d_device *, const struct render3d_request *,
                     struct render3d_resource *const [R3D_REFS]);
int intel3d_encode(const struct intel3d_device *, const struct render3d_request *,
                   struct render3d_resource *const [R3D_REFS], unsigned,
                   struct intel3d_packet *);
const struct render3d_backend *intel3d_backend(void);
#endif
