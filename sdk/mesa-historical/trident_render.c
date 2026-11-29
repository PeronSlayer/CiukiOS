/* SPDX-License-Identifier: MIT
 * CiukiOS addition. Register sources: Mesa 6.5.3 trident_tris.c:438-549
 * (XP application quad) and :279-413 (independent primitive experiment).
 * DDX trident_dri.c:473-535: pitches in pixels, offsets in bytes.
 * No claim that the VIA i1 manual documents the different XP encoding.
 */
#include "trident_render.h"
#include <errno.h>
#include <math.h>
#include <string.h>

static int extent(unsigned offset, unsigned pitch, unsigned height,
                  unsigned bytes)
{
    /* The original DDX leaves the final page for the hardware cursor.
     * Hidden/software cursor state does not release this reservation. */
    return bytes > 4096 && offset <= bytes - 4096 &&
        (uint64_t)pitch * height <= bytes - 4096 - offset;
}

int gpuhist_trident_xp_packet(const struct gpuhist_trident_target *t,
                            const struct gpuhist_trident_vertex v[3],
                            struct gpuhist_pair *out, unsigned capacity)
{
    enum { WORDS = 23 };
    struct gpuhist_pair packet[WORDS];
    unsigned n = 0;
    /* The recovered unit explicitly targets CyberBladeXP (9910). Other
     * Trident IDs must use their documented, distinct command definitions. */
    if (!t || !v || !out) return -EINVAL;
    if (t->device != 0x9910 || t->cpp != 4) return -EOPNOTSUPP;
    if (!t->width || !t->height || t->width > 2047 || t->height > 2047 ||
        t->pitch_pixels < t->width || t->pitch_pixels > 2047 ||
        t->depth_pitch_pixels < t->width || t->depth_pitch_pixels > 2047 ||
        (t->offset & 15) || (t->depth_offset & 15) ||
        t->offset >= 0x100000 || t->depth_offset >= 0x100000 ||
        !extent(t->offset, t->pitch_pixels * 4, t->height, t->framebuffer_bytes) ||
        !extent(t->depth_offset, t->depth_pitch_pixels * 4, t->height,
                t->framebuffer_bytes) ||
        t->x1 || t->y1 || t->x2 != t->width || t->y2 != t->height)
        return -EINVAL;
    if ((uint64_t)t->offset < (uint64_t)t->depth_offset +
            t->depth_pitch_pixels * 4u * t->height &&
        (uint64_t)t->depth_offset < (uint64_t)t->offset +
            t->pitch_pixels * 4u * t->height)
        return -EINVAL;
    for (unsigned i = 0; i < 3; ++i)
        if (!isfinite(v[i].x) || !isfinite(v[i].y) || !isfinite(v[i].z) ||
            v[i].x < 0 || v[i].x > t->width ||
            v[i].y < 0 || v[i].y > t->height + .125f || v[i].z < 0 || v[i].z > 1)
            return -EINVAL;
    if (capacity < WORDS) return -ENOSPC;
    /* Degenerate primitives are a successful no-op, with no state writes. */
    double area = ((double)v[1].x - v[0].x) * ((double)v[2].y - v[0].y) -
                  ((double)v[1].y - v[0].y) * ((double)v[2].x - v[0].x);
    if (area == 0) return 0;
#define PAIR(r, d) packet[n++] = (struct gpuhist_pair){r, d, 32}
    PAIR(0x2c00, 0x00000010);
    PAIR(0x2c04, 0x029c00c0);
    PAIR(0x2c24, t->depth_offset | 0x00100000u);
    PAIR(0x2c28, 0xe0000000u | t->depth_pitch_pixels * 4);
    PAIR(0x2c50, t->offset);
    PAIR(0x2c54, 0x0c320000u | t->pitch_pixels * 4);
    /* Only the original full-screen clip encoding has recovered XP source.
     * Reject other clips above rather than guessing i1 register fields. */
    PAIR(0x2c80, 0x20008000u | t->height);
    PAIR(0x2c84, 0x20000000u | t->width);
    PAIR(0x2c94, 0xffffffffu);
    PAIR(0x2818, 0x0003a020);
    PAIR(0x281c, 0x00098021);
    for (unsigned i = 0; i < 3; ++i) {
        uint32_t bits[3];
        memcpy(&bits[0], &v[i].x, sizeof(uint32_t));
        memcpy(&bits[1], &v[i].y, sizeof(uint32_t));
        memcpy(&bits[2], &v[i].z, sizeof(uint32_t));
        PAIR(0x2820, bits[0]);
        PAIR(0x2824, bits[1]);
        PAIR(0x2828, bits[2]);
        PAIR(0x282c, v[i].argb);
    }
#undef PAIR
    memcpy(out, packet, sizeof(packet));
    return (int)n;
}

/* CiukiOS addition for exactly the documented VT8601A CyberBlade i1.
 * VIA rev. 1.82 pp. 115-118: SE attributes/type, ARGB/XY sequential load;
 * pp. 126,128: polygon command and inclusive clipping;
 * p. 133: format, stride in eight-pixel units and base in quadwords.
 * X.Org blade_xaa.c:147-177 confirms GEbase=0x2100 and stride/format bits.
 * The command disables depth/textures/blending; no Z/texture map is touched.
 */
int gpuhist_trident_i1_packet(const struct gpuhist_trident_target *t,
                            const struct gpuhist_trident_vertex v[3],
                            struct gpuhist_pair *out, unsigned capacity)
{
    enum { WORDS = 15 };
    struct gpuhist_pair packet[WORDS];
    unsigned n = 0;
    if (!t || !v || !out) return -EINVAL;
    if (t->device != 0x8500 || (t->cpp != 2 && t->cpp != 4))
        return -EOPNOTSUPP;
    if (!t->width || !t->height || t->width > 4095 || t->height > 4095 ||
        t->pitch_pixels < t->width || t->pitch_pixels > 4088 ||
        (t->pitch_pixels & 7) || (t->offset & 7) || t->offset >= 0x800000 ||
        !extent(t->offset, t->pitch_pixels * t->cpp, t->height,
                t->framebuffer_bytes) ||
        t->x1 >= t->x2 || t->y1 >= t->y2 ||
        t->x2 > t->width || t->y2 > t->height)
        return -EINVAL;
    for (unsigned i = 0; i < 3; ++i)
        if (!isfinite(v[i].x) || !isfinite(v[i].y) || !isfinite(v[i].z) ||
            v[i].x < 0 || v[i].x > t->width ||
            v[i].y < 0 || v[i].y > t->height + .125f || v[i].z < 0 || v[i].z > 1)
            return -EINVAL;
    /* VT8601A p.110: the setup engine accepts only small primitives and
     * attribute deltas below 128. Larger/steeper primitives use Mesa swrast;
     * never send them and hope that the chip's overflow status is harmless. */
    float xmin = v[0].x, xmax = xmin, ymin = v[0].y, ymax = ymin;
    for (unsigned i = 1; i < 3; ++i) {
        if (v[i].x < xmin) xmin = v[i].x;
        if (v[i].x > xmax) xmax = v[i].x;
        if (v[i].y < ymin) ymin = v[i].y;
        if (v[i].y > ymax) ymax = v[i].y;
    }
    if (!((xmax - xmin < 64 && ymax - ymin < 128) ||
          (xmax - xmin < 128 && ymax - ymin < 64))) return -EOPNOTSUPP;
    for (unsigned shift = 0; shift < 32; shift += 8) {
        unsigned low = 255, high = 0;
        for (unsigned i = 0; i < 3; ++i) {
            unsigned c = (v[i].argb >> shift) & 255;
            if (c < low) low = c;
            if (c > high) high = c;
        }
        if (high - low >= 128) return -EOPNOTSUPP;
    }
    if (capacity < WORDS) return -ENOSPC;
    double area = ((double)v[1].x - v[0].x) * ((double)v[2].y - v[0].y) -
                  ((double)v[1].y - v[0].y) * ((double)v[2].x - v[0].x);
    if (area == 0) return 0;
#define PAIR(r, d) packet[n++] = (struct gpuhist_pair){r, d, 32}
    PAIR(0x21b8, ((t->cpp == 4 ? 2u : 1u) << 29) |
                 ((t->pitch_pixels / 8) << 20) | (t->offset / 8));
    PAIR(0x2154, (t->y1 << 16) | t->x1);
    PAIR(0x2158, ((t->y2 - 1) << 16) | (t->x2 - 1));
    PAIR(0x2144, 0xe0080001u); /* Polygon, opaque source, clip, surface 0. */
    PAIR(0x2130, 0x10000000u); /* Colour present; no Z/W/texture/specular/fog. */
    PAIR(0x213c, 0x50200002u); /* SE, last, three new vertices, provoking 2. */
    for (unsigned i = 0; i < 3; ++i) {
        uint32_t x, y;
        memcpy(&x, &v[i].x, sizeof(x));
        memcpy(&y, &v[i].y, sizeof(y));
        /* SE owns the ascending window now, even when an address aliases
         * the environment register set. Never repeat the XP vertex ports. */
        PAIR(0x2140 + i * 12, v[i].argb);
        PAIR(0x2144 + i * 12, x);
        PAIR(0x2148 + i * 12, y);
    }
#undef PAIR
    memcpy(out, packet, sizeof(packet));
    return (int)n;
}
