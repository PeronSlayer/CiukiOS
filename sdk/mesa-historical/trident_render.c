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
/* fx-tridentxp round 3: msvcrt (the PE module's CRT) has no fmaxf; the inputs are finite and positive here. */
static float max3f(float a, float b, float c)
{
    float m = a > b ? a : b;
    return m > c ? m : c;
}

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
    /* fx-tridentxp round 3, lead decision 1: the VT8601A p.110 setup limits
     * are not a gate; Trident's Blade 3D ICD sends larger triangles. */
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
        x->colour_function > TRIDENT_TEXFN_DECAL || x->alpha_function > TRIDENT_TEXFN_MODULATE ||
        (x->colour_key & 0xff000000u) || x->colour_key_enable > 1 ||
        x->magnify_bilinear > 1 || x->minify_bilinear > 1 || x->mip_interpolate > 1 ||
        /* round 3: minify bilinear without mipmaps is what the vendor ICD sends for GL_LINEAR (C:texture) */
        (!x->levels && x->mip_interpolate) ||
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

/* The texture state block (0x21a0 control, 0x21a4 colour, 0x21ac boundary, 0x2150 function, the level bases);
 * returns the pairs written (4 + levels + 1). */
static unsigned i1_texture_pairs(const struct gpuhist_trident_i1_texture *x, struct gpuhist_pair *out)
{
    unsigned n = 0;
    out[n++] = (struct gpuhist_pair){0x21a0, (x->wrap_u << 28) | (x->wrap_v << 26) | ((x->levels ? 1u : 0) << 23) |
                                             (x->minify_bilinear << 22) | (x->mip_interpolate << 21) |
                                             (x->magnify_bilinear << 20) | (x->colour_key_enable << 18) |
                                             (x->texel_format << 12) | (x->levels << 8) |
                                             (x->log2_height << 4) | x->log2_width, 32};
    out[n++] = (struct gpuhist_pair){0x21a4, ((uint32_t)x->constant_alpha << 24) | x->colour_key, 32};
    out[n++] = (struct gpuhist_pair){0x21ac, (((1u << x->log2_height) - 1u) << 22) | 0x20u, 32};
    out[n++] = (struct gpuhist_pair){0x2150, (((1u << x->log2_width) - 1u) << 22) | (x->alpha_function << 2) |
                                             x->colour_function, 32};
    for (unsigned l = 0; l <= x->levels; ++l) out[n++] = (struct gpuhist_pair){0x21dc + l * 4, x->base[l], 32};
    return n;
}

static double blade_zunit(const struct gpuhist_trident_target *t, double z);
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
    /* round 3, lead decision 1: no setup-limit gate (vendor ICD behaviour). */
    float wscale = 1;
    if (tex) {
        if (persp) { /* the engine accepts W in (0,1]; only ratios matter */
            float wmax = max3f(v[0].w, v[1].w, v[2].w);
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
    if (tex) n += i1_texture_pairs(&st->tex, packet + n);
    /* fx-tridentxp round 4: the drawing command after the state it uses. VT8601A p.126 (GEbase+44): writing
     * the command locks in the drawing environment registers; Trident's Blade 3D ICD writes it last, just
     * before the attribute and type (every C:* capture). */
    PAIR(0x2144, 0x50080001u | (z << 26) | (atest << 25) | (tex << 24) | (blend << 23));
    PAIR(0x2130, ((uint32_t)z << 31) | ((uint32_t)tex << 30) | ((uint32_t)persp << 29) |
                 (1u << 28) | 8u);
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
        if (z) { float zz = (float)blade_zunit(t, v[i].z); memcpy(&b, &zz, 4); PAIR(reg, b); reg += 4; }
        memcpy(&b, &v[i].x, 4); PAIR(reg, b); reg += 4;
        memcpy(&b, &v[i].y, 4); PAIR(reg, b); reg += 4;
    }
#undef PAIR
    if (n > capacity) return -ENOSPC;
    memcpy(out, packet, n * sizeof(*packet));
    return (int)n;
}

/* ---- fx-tridentxp round 4: Blade lines, points, strips and fills ------------------------------------- */
/* fx-tridentxp round 5 (lead decision 1): the setup engine's Z value in buffer units, as Trident's Blade 3D ICD
 * sends it. 16-bit Z: z x 0xffff00 (C:depth). 24-bit Z in a 32-bit slot (the ICD's 24-bit pixel format, -z=24
 * captures of ztri:/zline:/clearsc:): (1 - z) x 0xffffff / 2 with the compare codes unchanged. */
/* Round 6 (lead decision 2): a 32-bit Z visual uses the vendor's -z=32 path, z x 0xffffff / 2 (ztri:/zline: -z=32
 * captures: RE Z of z = 1 is 0x3fffffc0, the clear z x 0x7fffff80), on the same registers. */
static double blade_zunit(const struct gpuhist_trident_target *t, double z)
{
    return t->depth_cpp == 4 ? (t->depth_bits == 32 ? z : 1.0 - z) * (16777215.0 / 2.0) : z * 16776960.0;
}
static int blade_target_ok(const struct gpuhist_trident_target *t)
{
    return t->width && t->height && t->width <= 4095 && t->height <= 4095 &&
        t->pitch_pixels >= t->width && t->pitch_pixels <= 4088 && !(t->pitch_pixels & 7) && !(t->offset & 7) &&
        t->offset < 0x800000 && extent(t->offset, t->pitch_pixels * t->cpp, t->height, t->framebuffer_bytes) &&
        t->x1 < t->x2 && t->y1 < t->y2 && t->x2 <= t->width && t->y2 <= t->height;
}

static int blade_depth_ok(const struct gpuhist_trident_target *t)
{
    if ((t->depth_cpp != 2 && t->depth_cpp != 4) || t->depth_pitch_pixels < t->width ||
        t->depth_pitch_pixels > 4088 || (t->depth_pitch_pixels & 7) || (t->depth_offset & 7) ||
        t->depth_offset >= 0x800000 ||
        !extent(t->depth_offset, t->depth_pitch_pixels * t->depth_cpp, t->height, t->framebuffer_bytes))
        return 0;
    return !((uint64_t)t->offset < (uint64_t)t->depth_offset + t->depth_pitch_pixels * t->depth_cpp * t->height &&
             (uint64_t)t->depth_offset < (uint64_t)t->offset + t->pitch_pixels * t->cpp * t->height);
}

static uint32_t blade_dest(const struct gpuhist_trident_target *t)
{
    return ((t->cpp == 4 ? 2u : 1u) << 29) | ((t->pitch_pixels / 8) << 20) | (t->offset / 8);
}

/* 12.4 signed coordinate field of the RE parameters (VT8601A p.120: fraction 0). */
static uint32_t fx4(int v) { return (uint32_t)(v * 16) & 0xffffu; }

/* 16.16 and 4.28 fixed point of the RE texture and perspective parameters (VT8601A p.122), truncated toward zero as
 * the vendor's records are (tline: gradients). */
static uint32_t fx16(double v) { return (uint32_t)(int32_t)(v * 65536.0); }
static uint32_t fx28(double v) { return (uint32_t)(int32_t)(v * 268435456.0); }

int gpuhist_trident_i1_prim_packet(const struct gpuhist_trident_target *t, const struct gpuhist_trident_i1_state *st,
                                   const struct gpuhist_trident_blade_prim *p, struct gpuhist_pair *out,
                                   unsigned capacity)
{
    unsigned n = 0;
    if (!t || !st || !p || !out) return -EINVAL;
    if (!gpuhist_trident_blade_device(t->device) || (t->cpp != 2 && t->cpp != 4)) return -EOPNOTSUPP;
    if (!blade_target_ok(t)) return -EINVAL;
    if (st->z_test > 1 || st->z_write > 1 || st->z_function > 7 || st->alpha_function > 7 || st->src_factor > 10 ||
        st->dst_factor > 7 || !(st->src_factor < 2 || st->src_factor >= 4) || st->alpha_test > 1 ||
        st->blend > 1 || st->texture > 1 || p->primitive > TRIDENT_BLADE_POINT || p->flat > 1 ||
        p->stipple > 1 || p->stipple_reset > 1)
        return -EINVAL;
    const unsigned point = p->primitive == TRIDENT_BLADE_POINT, tex = !!st->texture;
    /* round 6: a point of size n is n one-column records (ps: captures); a line of width n, n parallel records */
    const unsigned width = p->width;
    if (!width || width > GPUHIST_TRIDENT_LINE_WIDTH_MAX) return -EOPNOTSUPP;
    if (point && p->stipple) return -EINVAL;
    if (p->stipple && (p->stipple_factor < 1 || p->stipple_factor > 256)) return -EINVAL;
    /* a continuing style count cannot be shared by the parallel records of a wide line */
    if (p->stipple && !p->stipple_reset && width > 1) return -EOPNOTSUPP;
    const unsigned z = !!st->z_test, atest = !!st->alpha_test, blend = !!st->blend || atest;
    if (z && !blade_depth_ok(t)) return -EINVAL;
    if (tex && (!t->texture_bytes || (t->texture_offset & 7) ||
                !extent(t->texture_offset, 1, t->texture_bytes, t->framebuffer_bytes) || i1_texture_ok(t, &st->tex)))
        return -EINVAL;
    const unsigned nv = point ? 1 : 2;
    for (unsigned i = 0; i < nv; ++i) {
        if (z && (!isfinite(p->z[i]) || p->z[i] < 0 || p->z[i] > 1)) return -EINVAL;
        if (tex && (!isfinite(p->q[i]) || !isfinite(p->u[i]) || !isfinite(p->v[i]) || p->q[i] <= 0)) return -EINVAL;
    }
    /* round 6, textured: W = 0.5 q / max q on a line, q on a point (tline:, tpoint:); U = u W, V = v W in 16.16 */
    double W[2] = {0, 0}, U[2] = {0, 0}, V[2] = {0, 0};
    if (tex) {
        const double qmax = point ? 1.0 : (p->q[0] > p->q[1] ? p->q[0] : p->q[1]);
        for (unsigned i = 0; i < nv; ++i) {
            W[i] = point ? p->q[i] : .5 * p->q[i] / qmax;
            U[i] = p->u[i] * W[i];
            V[i] = p->v[i] * W[i];
            /* 4.28 W below 8 and not vanishing, 16.16 U/V below 32768: else Mesa's software path */
            if (W[i] >= 8.0 || W[i] * 268435456.0 < 1.0 || fabs(U[i]) >= 32768.0 || fabs(V[i]) >= 32768.0)
                return -EOPNOTSUPP;
        }
    }
    const int dx = point ? 0 : p->x[1] - p->x[0], dy = point ? 0 : p->y[1] - p->y[0];
    /* the vendor walks a 45-degree line along y (line:4:4:36:36 capture: end coordinate 27 = 63 - 36) */
    const unsigned xmajor = (dx < 0 ? -dx : dx) > (dy < 0 ? -dy : dy);
    const int dmaj = xmajor ? (dx < 0 ? -dx : dx) : (dy < 0 ? -dy : dy);
    const int dmin = xmajor ? (dy < 0 ? -dy : dy) : (dx < 0 ? -dx : dx);
    if (!point && !dmaj) return 0;          /* zero length: no pixel (diamond exit) */
    if (dmaj > 2047) return -EOPNOTSUPP;     /* the 13-bit Bresenham constants (p.120) */
    const int lo = -GPUHIST_TRIDENT_LINE_MARGIN, xhi = (int)t->width + GPUHIST_TRIDENT_LINE_MARGIN,
        yhi = (int)t->height + GPUHIST_TRIDENT_LINE_MARGIN;
    const int first = -(int)((width - 1) >> 1);
    if (point) {
        /* columns x0 .. x0 + n - 1, rows y0 .. y0 + n - 1 (one row more in the record for n > 1, below) */
        if (p->x[0] < lo || p->x[0] + (int)width >= xhi || p->y[0] < lo || p->y[0] + (int)width + 1 >= yhi)
            return -EOPNOTSUPP;
        if (p->x[0] + (int)width <= 0 || p->y[0] + (int)width <= 0 || p->x[0] >= (int)t->width ||
            p->y[0] >= (int)t->height)
            return 0;                        /* a point outside the window lights nothing */
    } else
        for (unsigned i = 0; i < nv; ++i) {
            const int ox = xmajor ? 0 : first, oy = xmajor ? first : 0;
            const int ex = xmajor ? 0 : first + (int)width - 1, ey = xmajor ? first + (int)width - 1 : 0;
            if (p->x[i] + ox < lo || p->x[i] + ex >= xhi || p->y[i] + oy < lo || p->y[i] + ey >= yhi)
                return -EOPNOTSUPP;
        }
    const unsigned flat = point || p->flat;
    const unsigned words = 3 + (tex ? 9 : 0) + (flat ? 1 : 9) + (z ? 5 : 0);
    const unsigned tex_pairs = tex ? 4 + st->tex.levels + 1 : 0;
    const unsigned per = 3 + (z ? 2 : 0) + (atest || blend ? 2 : 0) + tex_pairs +
                         (point || (p->stipple && !p->stipple_reset) ? 0 : 1) + 3 + words;
    /* every check is above: the loop below cannot fail, so it writes `out` directly (all-or-nothing) */
    if (capacity < per * width) return -ENOSPC;
    /* RE Z: 25.7 fixed point of the value the setup engine takes in buffer units (p.121; vendor zline: 16-bit
     * buffer 0.75 -> 0x5fffa000 = 0.75 x 0xffff00 x 128; round 5: the 24-bit (1 - z) unit likewise, -z=24
     * zline:). Gradient per major-axis step. */
    const uint32_t cmd = (0x40080001u | (z << 26) | (atest << 25) | (tex << 24) | (blend << 23)) ^
                         (p->stipple ? (1u << 27) | (1u << 19) : 0);
#define PAIR(r, d) out[n++] = (struct gpuhist_pair){r, d, 32}
    for (unsigned k = 0; k < width; ++k) {
        const int off = first + (int)k;
        const int x0 = point ? p->x[0] + (int)k : p->x[0] + (xmajor ? 0 : off),
                  y0 = point ? p->y[0] : p->y[0] + (xmajor ? off : 0);
        PAIR(0x21b8, blade_dest(t));
        PAIR(0x2154, (t->y1 << 16) | t->x1);
        PAIR(0x2158, ((t->y2 - 1) << 16) | (t->x2 - 1));
        if (z) {
            PAIR(0x21d8, (t->depth_cpp == 4 ? 1u << 30 : 0) | ((t->depth_pitch_pixels / 8) << 20) |
                         (t->depth_offset / 8));
            PAIR(0x214c, (!st->z_write ? 0x20u : atest ? 0x40u : 0) | st->z_function);
        }
        if (atest || blend) {
            PAIR(0x217c, 0);
            PAIR(0x2180, (t->cpp == 2 ? 1u << 23 : 0) |
                 (atest ? (st->alpha_function << 16) | ((unsigned)(st->alpha_reference & 0xf8u) << 8) : 0) |
                 (st->blend ? (st->dst_factor << 4) | st->src_factor : TRIDENT_BF_ZERO << 4 | TRIDENT_BF_ONE));
        }
        if (tex) n += i1_texture_pairs(&st->tex, out + n);   /* round 6: as the triangle records */
        if (!point && (!p->stipple || p->stipple_reset))
            PAIR(0x216c, p->stipple ? (p->stipple_factor - 1u) << 16 | p->stipple_pattern : 0);
        PAIR(0x2144, cmd);
        /* round 6: texture and perspective parameters with the texture (tline: 0x70000009) */
        PAIR(0x2130, ((uint32_t)z << 31) | (tex ? 3u << 29 : 0) | (1u << 28) | (flat ? 1u << 5 : 0) | 8u | 1u);
        uint32_t w[26];
        unsigned m = 0;
        if (point) {
            /* round 6 (ps: captures): size 1 ends one row below its start with no error term; size n > 1 ends
             * n + 1 rows below with error term 1 (the vendor's records; the row count is an exact-chip item) */
            PAIR(0x213c, 0x12000000u | fx4(y0 + (width > 1 ? (int)width + 1 : 1)));
            w[m++] = fx4(y0) << 16 | fx4(x0);
            w[m++] = 0;
            w[m++] = width > 1 ? 0x00010000u : 0;
        } else {
            const int x1 = p->x[1] + (xmajor ? 0 : off), y1 = p->y[1] + (xmajor ? off : 0);
            const int major0 = xmajor ? x0 : y0, minor0 = xmajor ? y0 : x0;
            const int major1 = xmajor ? x1 : y1, minor1 = xmajor ? y1 : x1;
            PAIR(0x213c, 0x12000000u | fx4(major1));
            w[m++] = fx4(major0) << 16 | fx4(minor0);
            w[m++] = (major1 < major0 ? 1u << 31 : 0) | (minor1 < minor0 ? 1u << 30 : 0) | (xmajor << 29) |
                     ((uint32_t)(2 * (dmaj - dmin)) & 0x1fffu) << 16 | ((uint32_t)(-2 * dmin) & 0x1fffu);
            w[m++] = ((uint32_t)(dmaj - 2 * dmin) & 0x1fffu) << 16;
        }
        if (tex) {
            /* U0, V0, then per axis the X (minor, 0 on a line) and Y (per major step) gradients; W0, X, Y */
            w[m++] = fx16(U[0]);
            w[m++] = fx16(V[0]);
            w[m++] = 0;
            w[m++] = point ? 0 : fx16((U[1] - U[0]) / dmaj);
            w[m++] = 0;
            w[m++] = point ? 0 : fx16((V[1] - V[0]) / dmaj);
            w[m++] = fx28(W[0]);
            w[m++] = 0;
            w[m++] = point ? 0 : fx28((W[1] - W[0]) / dmaj);
        }
        const uint32_t c0 = flat && !point ? p->argb[1] : p->argb[0];
        w[m++] = c0;
        if (!flat) {
            /* blue, green, red, alpha: X-axis (minor) gradient 0, Y-axis (major step) gradient, 20.12 (p.121) */
            for (int sh = 0; sh <= 24; sh += 8) {
                const int d = (int)(p->argb[1] >> sh & 255) - (int)(p->argb[0] >> sh & 255);
                w[m++] = 0;
                w[m++] = (uint32_t)(d * 4096 / dmaj);
            }
        }
        if (z) {
            const double z0 = blade_zunit(t, p->z[0]) * 128.0;
            w[m++] = (uint32_t)(int64_t)z0;
            w[m++] = 0;
            w[m++] = point ? 0 : (uint32_t)(int32_t)((blade_zunit(t, p->z[1]) * 128.0 - z0) / dmaj);
            w[m++] = 0;                      /* minimum Z threshold (vendor) */
            w[m++] = 0xffffffffu;            /* maximum Z threshold (vendor) */
        }
        for (unsigned i = 0; i < m; ++i) PAIR(0x2140 + i * 4, w[i]);
    }
#undef PAIR
    return (int)n;
}

int gpuhist_trident_i1_strip_packet(const struct gpuhist_trident_target *t, const struct gpuhist_trident_i1_state *st,
                                    const struct gpuhist_trident_scene_vertex *v, unsigned count, unsigned fan,
                                    struct gpuhist_pair *out, unsigned capacity)
{
    if (!t || !st || !v || !out || fan > 1) return -EINVAL;
    if (count < 3 || count > GPUHIST_TRIDENT_STRIP_MAX) return -EINVAL;
    const unsigned z = !!st->z_test, tex = !!st->texture, persp = tex && st->perspective;
    float wmax = 0;
    for (unsigned i = 0; i < count; ++i) {
        if (!isfinite(v[i].x) || !isfinite(v[i].y) || !isfinite(v[i].z) || v[i].x < 0 || v[i].x > t->width ||
            v[i].y < 0 || v[i].y > t->height + .125f || v[i].z < 0 || v[i].z > 1)
            return -EINVAL;
        if (tex && (!isfinite(v[i].u) || !isfinite(v[i].v) || fabsf(v[i].u) >= 32768.f ||
                    fabsf(v[i].v) >= 32768.f)) return -EINVAL;
        if (persp && (!isfinite(v[i].w) || v[i].w <= 0)) return -EINVAL;
        if (persp && v[i].w > wmax) wmax = v[i].w;
    }
    /* one W scale for the whole record, so the first triangle's own scale is 1 */
    const float wscale = persp && wmax > 1 ? 1.f / wmax : 1.f;
    for (unsigned i = 0; persp && i < count; ++i)
        if (v[i].w * wscale < 1.1754944e-38f) return -EOPNOTSUPP;
    struct gpuhist_trident_scene_vertex sv[3] = {v[0], v[1], v[2]};
    for (unsigned i = 0; persp && i < 3; ++i) sv[i].w = v[i].w * wscale;
    const unsigned words = 1 + persp + 2 * tex + z + 2;
    struct gpuhist_pair head[48];
    int n = gpuhist_trident_i1_scene_packet(t, st, sv, head, 48);
    if (n <= 0) return n ? n : -EOPNOTSUPP;  /* a degenerate first triangle: independent triangles */
    const unsigned total = (unsigned)n + (count - 3) * (1 + words);
    if (capacity < total) return -ENOSPC;
    memcpy(out, head, (size_t)n * sizeof(*head));
    unsigned at = (unsigned)n;
    if (count > 3) {
        /* the type pair sits before the 3 x words vertex dwords: more primitives follow (L = 0) */
        out[at - 3 * words - 1].value = 0x40200002u;
        for (unsigned i = 3; i < count; ++i) {
            /* p.117 bits 20-19: the working vertex replaced (C:stripn: 0,1,2,0..; C:fann: 1,2,1,..) */
            const unsigned slot = fan ? 1 + ((i - 3) & 1) : i % 3;
            out[at++] = (struct gpuhist_pair){0x213c, (i + 1 == count ? 0x50000000u : 0x40000000u) |
                                                      slot << 19 | slot, 32};
            unsigned reg = 0x2140;
            uint32_t b;
            out[at++] = (struct gpuhist_pair){reg, v[i].argb, 32}; reg += 4;
            if (persp) { const float w = v[i].w * wscale; memcpy(&b, &w, 4);
                         out[at++] = (struct gpuhist_pair){reg, b, 32}; reg += 4; }
            if (tex) {
                memcpy(&b, &v[i].u, 4); out[at++] = (struct gpuhist_pair){reg, b, 32}; reg += 4;
                memcpy(&b, &v[i].v, 4); out[at++] = (struct gpuhist_pair){reg, b, 32}; reg += 4;
            }
            if (z) {
                const float zz = (float)blade_zunit(t, v[i].z);
                memcpy(&b, &zz, 4); out[at++] = (struct gpuhist_pair){reg, b, 32}; reg += 4;
            }
            memcpy(&b, &v[i].x, 4); out[at++] = (struct gpuhist_pair){reg, b, 32}; reg += 4;
            memcpy(&b, &v[i].y, 4); out[at++] = (struct gpuhist_pair){reg, b, 32};
        }
    }
    return (int)at;
}

int gpuhist_trident_i1_fill_packet(const struct gpuhist_trident_target *t, unsigned surface, uint32_t value,
                                   unsigned x1, unsigned y1, unsigned x2, unsigned y2,
                                   struct gpuhist_pair *out, unsigned capacity)
{
    if (!t || !out || surface > 1) return -EINVAL;
    if (!gpuhist_trident_blade_device(t->device) || (t->cpp != 2 && t->cpp != 4)) return -EOPNOTSUPP;
    if (!blade_target_ok(t) || (surface && !blade_depth_ok(t))) return -EINVAL;
    if (x1 > x2 || y1 > y2 || x2 >= t->width || y2 >= t->height) return -EINVAL;
    if (capacity < 6) return -ENOSPC;
    const unsigned cpp = surface ? t->depth_cpp : t->cpp;
    if (cpp == 2 && (value >> 16)) return -EINVAL;
    out[0] = (struct gpuhist_pair){0x21b8, surface ?
        (t->depth_cpp == 4 ? 2u << 29 : 1u << 29) | ((t->depth_pitch_pixels / 8) << 20) | (t->depth_offset / 8) :
        blade_dest(t), 32};
    out[1] = (struct gpuhist_pair){0x2180, t->cpp == 2 ? 1u << 23 : 0, 32};   /* C:clear: alpha write, no test */
    out[2] = (struct gpuhist_pair){0x2160, cpp == 2 ? value << 16 | value : value, 32};
    /* opcode 0010 fill, opaque, constant source (bits 3-2 = 10), surface 0, no clip (C:clear 0x200d0008 with
     * the vendor's surface 2) */
    out[3] = (struct gpuhist_pair){0x2144, 0x20080008u, 32};
    out[4] = (struct gpuhist_pair){0x2108, y1 << 16 | x1, 32};
    out[5] = (struct gpuhist_pair){0x210c, y2 << 16 | x2, 32};
    return 6;
}
