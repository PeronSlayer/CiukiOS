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
    if (!gpuhist_trident_blade_device(t->device) || (t->cpp != 2 && t->cpp != 4))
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
    /* Polygon (opcode 0101 as Trident's Blade 3D ICD issues it), opaque
     * source, clip, surface 0. */
    PAIR(0x2144, 0x50080001u);
    PAIR(0x2130, 0x10000008u); /* Colour present, sub-pixel precision. */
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

/* CiukiOS addition: the documented i1 scene grammar. Source: VIA VT8601A
 * rev.1.82 pp.107-110 (sequential loading, vertex order RGBA, W, UV, Z, XY,
 * triangle limits), p.116-117 (setup-engine attribute/type), pp.126-133
 * (drawing command, Z function, texture function, alpha function, texture
 * control/colour/boundary, destination/Z/texture base registers). One
 * stateless record per triangle so the kernel executor can verify and drain
 * at record granularity. Where the manual and Trident's own Blade 3D ICD
 * differ, the ICD's encoding is used (docs/design/trident-blade-3d-commands.md,
 * fx-tridentxp round 2): polygon opcode 0101, sub-pixel precision on and Z
 * normalisation off with Z sent in buffer units, alpha reference bits 2-0
 * clear, U/V ranges in the texture function/boundary registers with the map
 * shift on and the cache off. Exact-chip items (hardware-support ledger):
 * units of W, the alpha-reference precision. */
static unsigned texel_bytes(unsigned format) { return format == TRIDENT_TEXEL_8888 ? 4 : 2; }

static int i1_texture_ok(const struct gpuhist_trident_target *t,
                         const struct gpuhist_trident_i1_texture *x)
{
    if (x->log2_width > 8 || x->log2_height > 8 || x->levels > 8 ||
        x->texel_format < TRIDENT_TEXEL_565 || x->texel_format > TRIDENT_TEXEL_8888 ||
        x->wrap_u > TRIDENT_CLAMP || x->wrap_v > TRIDENT_CLAMP ||
        x->colour_function > TRIDENT_TEXFN_MODULATE || x->alpha_function > TRIDENT_TEXFN_MODULATE ||
        (x->colour_key & 0xff000000u) || x->colour_key_enable > 1 ||
        x->magnify_bilinear > 1 || x->minify_bilinear > 1 || x->mip_interpolate > 1 ||
        (!x->levels && (x->minify_bilinear || x->mip_interpolate)) ||
        (x->levels && x->levels > (x->log2_width > x->log2_height ? x->log2_width : x->log2_height)))
        return -EINVAL;
    for (unsigned l = 0; l <= x->levels; ++l) {
        unsigned w = 1u << (x->log2_width > l ? x->log2_width - l : 0);
        unsigned h = 1u << (x->log2_height > l ? x->log2_height - l : 0);
        uint64_t row = ((uint64_t)w * texel_bytes(x->texel_format) + 7) & ~7ull;
        if ((x->base[l] & 7) || x->base[l] < t->texture_offset ||
            (uint64_t)x->base[l] + row * h > (uint64_t)t->texture_offset + t->texture_bytes)
            return -EINVAL;
    }
    return 0;
}

int gpuhist_trident_i1_scene_packet(const struct gpuhist_trident_target *t,
                            const struct gpuhist_trident_i1_state *st,
                            const struct gpuhist_trident_scene_vertex v[3],
                            struct gpuhist_pair *out, unsigned capacity)
{
    struct gpuhist_pair packet[48];
    unsigned n = 0;
    if (!t || !st || !v || !out) return -EINVAL;
    if (!gpuhist_trident_blade_device(t->device) || (t->cpp != 2 && t->cpp != 4)) return -EOPNOTSUPP;
    if (!t->width || !t->height || t->width > 4095 || t->height > 4095 ||
        t->pitch_pixels < t->width || t->pitch_pixels > 4088 ||
        (t->pitch_pixels & 7) || (t->offset & 7) || t->offset >= 0x800000 ||
        !extent(t->offset, t->pitch_pixels * t->cpp, t->height, t->framebuffer_bytes) ||
        t->x1 >= t->x2 || t->y1 >= t->y2 || t->x2 > t->width || t->y2 > t->height)
        return -EINVAL;
    const unsigned z = !!st->z_test, tex = !!st->texture, persp = tex && st->perspective;
    /* The vendor ICD runs the blend unit (ONE, ZERO) whenever it alpha-tests. */
    const unsigned atest = !!st->alpha_test, blend = !!st->blend || atest;
    if (st->perspective > 1 || st->z_write > 1 || st->z_test > 1 || st->z_function > 7 ||
        st->alpha_function > 7 || st->src_factor > 10 || st->dst_factor > 7 ||
        !(st->src_factor < 2 || st->src_factor >= 4) || st->texture > 1 || st->alpha_test > 1 ||
        st->blend > 1) return -EINVAL;
    if (z) {
        if ((t->depth_cpp != 2 && t->depth_cpp != 4) || t->depth_pitch_pixels < t->width ||
            t->depth_pitch_pixels > 4088 || (t->depth_pitch_pixels & 7) || (t->depth_offset & 7) ||
            t->depth_offset >= 0x800000 ||
            !extent(t->depth_offset, t->depth_pitch_pixels * t->depth_cpp, t->height,
                    t->framebuffer_bytes))
            return -EINVAL;
        if ((uint64_t)t->offset < (uint64_t)t->depth_offset + t->depth_pitch_pixels * t->depth_cpp * t->height &&
            (uint64_t)t->depth_offset < (uint64_t)t->offset + t->pitch_pixels * t->cpp * t->height)
            return -EINVAL;
    }
    if (tex) {
        if (!t->texture_bytes || (t->texture_offset & 7) ||
            !extent(t->texture_offset, 1, t->texture_bytes, t->framebuffer_bytes) ||
            i1_texture_ok(t, &st->tex)) return -EINVAL;
    }
    for (unsigned i = 0; i < 3; ++i) {
        if (!isfinite(v[i].x) || !isfinite(v[i].y) || !isfinite(v[i].z) ||
            v[i].x < 0 || v[i].x > t->width ||
            v[i].y < 0 || v[i].y > t->height + .125f || v[i].z < 0 || v[i].z > 1)
            return -EINVAL;
        if (tex && (!isfinite(v[i].u) || !isfinite(v[i].v) || fabsf(v[i].u) >= 32768.f ||
                    fabsf(v[i].v) >= 32768.f)) return -EINVAL;
        if (persp && (!isfinite(v[i].w) || v[i].w <= 0)) return -EINVAL;
    }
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
    float wscale = 1;
    if (tex) {
        float umin = v[0].u, umax = umin, vmin = v[0].v, vmax = vmin;
        for (unsigned i = 1; i < 3; ++i) {
            if (v[i].u < umin) umin = v[i].u;
            if (v[i].u > umax) umax = v[i].u;
            if (v[i].v < vmin) vmin = v[i].v;
            if (v[i].v > vmax) vmax = v[i].v;
        }
        if (umax - umin >= 128 || vmax - vmin >= 128) return -EOPNOTSUPP;
        if (persp) { /* the engine accepts W in (0,1]; only ratios matter */
            float wmax = fmaxf(v[0].w, fmaxf(v[1].w, v[2].w));
            if (wmax > 1) wscale = 1.f / wmax;
            for (unsigned i = 0; i < 3; ++i)
                if (v[i].w * wscale < 1.1754944e-38f) return -EOPNOTSUPP;
        }
    }
    if (capacity < 48) return -ENOSPC;
    double area = ((double)v[1].x - v[0].x) * ((double)v[2].y - v[0].y) -
                  ((double)v[1].y - v[0].y) * ((double)v[2].x - v[0].x);
    if (area == 0) return 0;
#define PAIR(r, d) packet[n++] = (struct gpuhist_pair){r, d, 32}
    PAIR(0x21b8, ((t->cpp == 4 ? 2u : 1u) << 29) |
                 ((t->pitch_pixels / 8) << 20) | (t->offset / 8));
    PAIR(0x2154, (t->y1 << 16) | t->x1);
    PAIR(0x2158, ((t->y2 - 1) << 16) | (t->x2 - 1));
    PAIR(0x2144, 0x50080001u | (z << 26) | (atest << 25) | (tex << 24) | (blend << 23));
    if (z) {
        PAIR(0x21d8, (t->depth_cpp == 4 ? 1u << 30 : 0) |
                     ((t->depth_pitch_pixels / 8) << 20) | (t->depth_offset / 8));
        /* Z-write mode in bits 6-5 as Trident's Blade 3D ICD programs it
         * (the manual's bit-5 polarity is the opposite): 00 write, 01 no
         * write (glDepthMask(GL_FALSE)), 10 write where the alpha test passed. */
        PAIR(0x214c, (!st->z_write ? 0x20u : atest ? 0x40u : 0) | st->z_function);
    }
    if (atest || blend) {
        PAIR(0x217c, 0);
        PAIR(0x2180, (t->cpp == 2 ? 1u << 23 : 0) |
             /* Without alpha testing the vendor leaves the function at 0. */
             (atest ? (st->alpha_function << 16) | ((unsigned)(st->alpha_reference & 0xf8u) << 8) : 0) |
             (st->blend ? (st->dst_factor << 4) | st->src_factor : TRIDENT_BF_ZERO << 4 | TRIDENT_BF_ONE));
    }
    if (tex) {
        const struct gpuhist_trident_i1_texture *x = &st->tex;
        PAIR(0x21a0, (x->wrap_u << 28) | (x->wrap_v << 26) | ((x->levels ? 1u : 0) << 23) |
                     (x->minify_bilinear << 22) | (x->mip_interpolate << 21) |
                     (x->magnify_bilinear << 20) | (x->colour_key_enable << 18) |
                     (x->texel_format << 12) | (x->levels << 8) |
                     (x->log2_height << 4) | x->log2_width);
        PAIR(0x21a4, ((uint32_t)x->constant_alpha << 24) | x->colour_key);
        PAIR(0x21ac, (((1u << x->log2_height) - 1u) << 22) | 0x20u);
        PAIR(0x2150, (((1u << x->log2_width) - 1u) << 22) | (x->alpha_function << 2) | x->colour_function);
        for (unsigned l = 0; l <= x->levels; ++l) PAIR(0x21dc + l * 4, x->base[l]);
    }
    PAIR(0x2130, ((uint32_t)z << 31) | ((uint32_t)tex << 30) | ((uint32_t)persp << 29) |
                 (1u << 28) | 8u);
    const float zscale = t->depth_cpp == 4 ? 8388608.f : 16776960.f;
    PAIR(0x213c, 0x50200002u);
    unsigned reg = 0x2140;
    for (unsigned i = 0; i < 3; ++i) {
        uint32_t b;
        PAIR(reg, v[i].argb); reg += 4;
        if (persp) { float w = v[i].w * wscale; memcpy(&b, &w, 4); PAIR(reg, b); reg += 4; }
        if (tex) {
            memcpy(&b, &v[i].u, 4); PAIR(reg, b); reg += 4;
            memcpy(&b, &v[i].v, 4); PAIR(reg, b); reg += 4;
        }
        if (z) { float zz = v[i].z * zscale; memcpy(&b, &zz, 4); PAIR(reg, b); reg += 4; }
        memcpy(&b, &v[i].x, 4); PAIR(reg, b); reg += 4;
        memcpy(&b, &v[i].y, 4); PAIR(reg, b); reg += 4;
    }
#undef PAIR
    if (n > capacity) return -ENOSPC;
    memcpy(out, packet, n * sizeof(*packet));
    return (int)n;
}
