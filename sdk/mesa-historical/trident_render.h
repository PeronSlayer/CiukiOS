/* SPDX-License-Identifier: MIT
 * CiukiOS additions to the private Mesa 6.5.3 recovery port. Not installed.
 * XP packets are NOT the Blade3D/CyberBlade i1 command interface.
 */
#ifndef CIUKI_GPUHIST_TRIDENT_RENDER_H
#define CIUKI_GPUHIST_TRIDENT_RENDER_H
#include "probe.h"
struct gpuhist_trident_target {
    unsigned device;
    unsigned width;
    unsigned height;
    unsigned pitch_pixels;
    unsigned cpp;
    unsigned offset;
    unsigned depth_offset;
    unsigned depth_pitch_pixels;
    unsigned framebuffer_bytes;
    unsigned x1;
    unsigned y1;
    unsigned x2;
    unsigned y2;
};
struct gpuhist_trident_vertex {
    float x;
    float y;
    float z;
    uint32_t argb;
};
/* All-or-nothing construction: on error, output remains untouched. This
 * builds a copied stream; it never maps/writes a GPU or grants execution. */
int gpuhist_trident_xp_packet(const struct gpuhist_trident_target *,
                            const struct gpuhist_trident_vertex[3],
                            struct gpuhist_pair *, unsigned);
int gpuhist_trident_i1_packet(const struct gpuhist_trident_target *,
                            const struct gpuhist_trident_vertex[3],
                            struct gpuhist_pair *, unsigned);
#endif
