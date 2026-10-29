/* Owner-private VIA PCI backend; no public ABI.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_UNICHROME3D_H
#define CIUKI_UNICHROME3D_H
#include "../render3d.h"
#include "engine.h"

#define UC3D_LEVELS 10u
#define UC3D_MAX_TEXTURE 512u
#define UC3D_MAX_WORDS 15000u /* Linux v6.1 VIA_PCI_BUF_SIZE / 4 */
#define UC3D_TEXTURE_MIN (256u * 1024u)
#define UC3D_HEADER2 0xf210f110u
#define UC3D_NOTEX 0x00010000u
#define UC3D_TEX0 0x00020000u
#define UC3D_TEX1 0x01020000u
#define UC3D_TEXGENERAL 0xfe020000u
#define UC3D_ZTEST 0x2000u
#define UC3D_ZWRITE 0x1000u
#define UC3D_ALPHAWRITE 0x400u
#define UC3D_TEXTURE 0xe0u /* texture mapping, cache and perspective */
enum uc3d_chip { UC3D_UNKNOWN, UC3D_CLE266, UC3D_KM400, UC3D_K8M800, UC3D_PM800 };
struct uc3d_surface {
    uint32_t first, bytes, width, height, pitch;
};
struct uc3d_level {
    uint32_t first, pitch, width, height;
};
struct uc3d_texture {
    uint32_t first, bytes, width, height, levels;
    struct uc3d_level level[UC3D_LEVELS];
};
/* Trusted owner bindings; payload extents exclude their guard pages. A heap
 * is an already claimed region, not an address supplied by a client. */
struct uc3d_bindings {
    struct render3d_extent heap;
    struct uc3d_surface color, depth;
    struct uc3d_texture texture[2];
};
struct uc3d_verified {
    uint32_t words, groups, triangles, texture_units;
};
enum uc3d_chip uc3d_chip_class(uint16_t, uint16_t);
bool uc3d_framebuffer_format(const struct fb_device *);
uint32_t uc3d_fixed_ieee(uint32_t, unsigned);
int uc3d_surface_layout(uint32_t, uint32_t, uint32_t, bool, struct uc3d_surface *);
int uc3d_texture_layout(uint32_t, uint32_t, uint32_t, uint32_t, struct uc3d_texture *);
/* Largest free page-aligned run in measured VRAM. The caller supplies ALL
 * scanout/lease/cursor/firmware/MMIO reservations and claims the result. */
int uc3d_heap_candidate(uint32_t, uint32_t, const struct render3d_extent *, unsigned,
                       uint32_t, struct render3d_extent *);
int uc3d_verify(const uint32_t *, size_t, const struct uc3d_bindings *, struct uc3d_verified *);
/* Pure address/vertex fixtures, not a full fixed-function state encoder.
 * Output is unchanged on failure; success returns the number of words.
 * Target compare is the hardware ordinal (NEVER=0, LT=1, ..., ALWAYS=7),
 * not the public render3d_compare enum. */
int uc3d_target_packet(const struct uc3d_bindings *, unsigned, unsigned, uint32_t *, size_t);
int uc3d_texture_packet(const struct uc3d_texture *, unsigned, uint32_t *, size_t);
int uc3d_triangle_packet(const struct render3d_vertex [3], unsigned,
                         const int32_t [3][2], uint32_t *, size_t);
/* State image has no addresses. Only these finite, audited encodings pass
 * the verifier. Textures in canonical RAM are expanded to local ARGB8888. */
int uc3d_state_packet(const struct render3d_state *, unsigned, uint32_t *, size_t);
bool uc3d_state_word(unsigned, uint32_t);
bool uc3d_sampler_word(unsigned, unsigned, uint32_t);
#define UC3D_COMMAND_WORDS 10000u
struct uc3d_memory {
    void *ctx;
    uint32_t (*read)(void *, uint32_t, unsigned);
    void (*write)(void *, uint32_t, uint32_t, unsigned);
    int (*enter)(void *, uint32_t);
    void (*leave)(void *);
    bool (*valid)(void *);
};
struct uc3d_device {
    struct uc_engine *engine;
    struct uc3d_memory memory;
    struct render3d_extent heap;
    uint32_t generation, mode_width, mode_height, texture_bytes;
    bool qualified, fullsize_qualified, perspective_qualified, probing, locked, lost;
    struct render3d_service *consumer;
    void (*lost_notify)(void *);
    void (*probe_record)(void *, unsigned, unsigned, unsigned, unsigned, uint64_t, int);
    uint32_t commands[UC3D_COMMAND_WORDS], baseline[160];
    unsigned baseline_words;
    struct uc3d_bindings baseline_bindings;
    uint64_t packets, triangles, copies, fragments, started;
    uint32_t failed_phase, expected, actual, guard_offset, precision_phase, samples;
    uint32_t channel_error, depth_error;
    uint32_t filter_levels[2];
};
const struct render3d_backend *uc3d_backend(void);
int uc3d_dispatch(struct uc3d_device *, const uint32_t *, unsigned, const struct uc3d_bindings *);
/* Offscreen self-check, never the scanout activation test. */
int uc3d_selfcheck(struct uc3d_device *);
int uc3d_probe(struct uc3d_device *, const struct render3d_host *);
void uc3d_boot_diagnostic(struct uc_engine *, const struct fb_device *, struct vfs *, uint32_t);
int uc3d_owner_stop(struct uc_engine *);
int uc3d_owner_attach(struct render3d_service *, const struct render3d_host *, uint32_t);
#endif
