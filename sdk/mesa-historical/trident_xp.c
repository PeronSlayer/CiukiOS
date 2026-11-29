/* SPDX-License-Identifier: MIT
 * CiukiOS addition (fx-tridentxp round 2): Blade XP scene records in the
 * command-DMA grammar of Trident's Blade XP ICD. Every field below is cited
 * to a capture or disassembly item of docs/design/trident-blade-3d-commands.md
 * ("XP engine"); nothing is copied from the vendor driver.
 *
 * Record (fixed order, one triangle, stateless so the kernel can verify and
 * drain at record granularity):
 *   0x2c50 colour base, 0x2c54 colour format|pitch, 0x2c80/0x2c84 clip,
 *   0x2c94 write mask, 0x2c04 enables,
 *   [Z: 0x2c24 Z base, 0x2c28 Z function|size|pitch], [alpha test: 0x2c34],
 *   [blend: 0x2c3c], [fog: 0x2c0c colour, 0x2c10 start, 0x2c14 scale],
 *   format word, draw word, three vertices X Y [Z] ARGB [fog] (round 3: or
 *   two for a line, one for a point).
 * Conservative limits that no source defines (base range, pitch range,
 * clip field width) are exact-chip items in the hardware-support ledger. */
#include "trident_xp.h"
#include <errno.h>
#include <math.h>
#include <string.h>

#define XP_ENABLE_BASE  0x028400c0u  /* C:triangle with dither off (C:dither) */
#define XP_ENABLE_ZTEST (1u << 20)   /* C:depth, C:funcs */
#define XP_ENABLE_ZMASK (1u << 19)   /* C:depth (glDepthMask(0) clears it) */
#define XP_ENABLE_ATEST (1u << 15)   /* C:alphatest */
#define XP_ENABLE_BLEND (1u << 1)    /* C:blend */
#define XP_ENABLE_FOG   (1u << 2)    /* C:fog */
#define XP_FORMAT_FOG   0x00001000u  /* C:fog: one fog dword after ARGB */
#define XP_DRAW_LINE    0x00088081u  /* C:lines */
#define XP_FORMAT_TRI   0x00032020u  /* C:triangle: fixed bits, ARGB, triangles (0x10 lines, 0x00 points) */
#define XP_FORMAT_Z     0x00008000u  /* C:depth */
#define XP_DRAW_FULL    0x00008081u  /* C:triangle: all three vertices new */

uint32_t gpuhist_trident_xp_factor(unsigned f)
{
    /* C:blend, C:blendall; DST_ALPHA alone is the one-minus code without
     * 0x4100, the rule every captured pair follows. */
    static const uint32_t code[] = {0x0000, 0x4100, 0x0420, 0x4520, 0x0820, 0x4920,
                                    0x0c40, 0x4d40, 0x1040, 0x5140, 0x1500};
    return f < sizeof(code) / sizeof(*code) ? code[f] : 0xffffffffu;
}

static float xp_float(uint32_t b) { float f; memcpy(&f, &b, 4); return f; }

static int extent(unsigned offset, unsigned pitch, unsigned height, unsigned bytes)
{
    return bytes > 4096 && offset <= bytes - 4096 &&
        (uint64_t)pitch * height <= bytes - 4096 - offset;
}

int gpuhist_trident_xp_scene_words(const struct gpuhist_trident_target *t,
                                   const struct gpuhist_trident_xp_state *st,
                                   const struct gpuhist_trident_vertex v[3],
                                   uint32_t *out, unsigned capacity)
{
    return gpuhist_trident_xp_prim_words(t, st, TRIDENT_XP_TRIANGLE, v, NULL, out, capacity);
}

int gpuhist_trident_xp_prim_words(const struct gpuhist_trident_target *t,
                                  const struct gpuhist_trident_xp_state *st, unsigned primitive,
                                  const struct gpuhist_trident_vertex *v, const uint8_t *fog,
                                  uint32_t *out, unsigned capacity)
{
    uint32_t w[GPUHIST_TRIDENT_XP_RECORD_MAX];
    unsigned n = 0;
    if (!t || !st || !v || !out || primitive > TRIDENT_XP_POINT || st->fog > 1 || (st->fog && !fog))
        return -EINVAL;
    const unsigned nv = primitive == TRIDENT_XP_TRIANGLE ? 3 : primitive == TRIDENT_XP_LINE ? 2 : 1;
    if (!gpuhist_trident_xp_device(t->device) || (t->cpp != 2 && t->cpp != 4)) return -EOPNOTSUPP;
    const unsigned pitch = t->pitch_pixels * t->cpp;
    if (!t->width || !t->height || t->width > 2047 || t->height > 2047 ||
        t->pitch_pixels < t->width || pitch > 8192 || (pitch & 15) ||
        (t->offset & 15) || t->offset >= 0x800000 ||
        !extent(t->offset, pitch, t->height, t->framebuffer_bytes) ||
        t->x1 >= t->x2 || t->y1 >= t->y2 || t->x2 > t->width || t->y2 > t->height)
        return -EINVAL;
    if (st->z_test > 1 || st->z_write > 1 || st->z_function > 7 || st->blend > 1 ||
        st->alpha_test > 1 || st->alpha_function > 7 ||
        gpuhist_trident_xp_factor(st->src_factor) == 0xffffffffu ||
        gpuhist_trident_xp_factor(st->dst_factor) == 0xffffffffu ||
        /* GL 1.1: SRC_COLOR family is destination-only, DST_COLOR family and
         * SATURATE source-only. */
        st->src_factor == TRIDENT_XP_BF_SRC_COLOR || st->src_factor == TRIDENT_XP_BF_ONE_MINUS_SRC_COLOR ||
        st->dst_factor == TRIDENT_XP_BF_DST_COLOR || st->dst_factor == TRIDENT_XP_BF_ONE_MINUS_DST_COLOR ||
        st->dst_factor == TRIDENT_XP_BF_SRC_ALPHA_SATURATE)
        return -EINVAL;
    const unsigned z = st->z_test;
    unsigned zpitch = 0;
    if (z) {
        zpitch = t->depth_pitch_pixels * t->depth_cpp;
        if ((t->depth_cpp != 2 && t->depth_cpp != 4) || t->depth_pitch_pixels < t->width ||
            zpitch > 8192 || (zpitch & 15) || (t->depth_offset & 15) || t->depth_offset >= 0x800000 ||
            !extent(t->depth_offset, zpitch, t->height, t->framebuffer_bytes) ||
            ((uint64_t)t->offset < (uint64_t)t->depth_offset + (uint64_t)zpitch * t->height &&
             (uint64_t)t->depth_offset < (uint64_t)t->offset + (uint64_t)pitch * t->height))
            return -EINVAL;
    }
    if (st->fog && (!isfinite(xp_float(st->fog_start)) || !isfinite(xp_float(st->fog_scale))))
        return -EINVAL;
    for (unsigned i = 0; i < nv; ++i)
        if (!isfinite(v[i].x) || !isfinite(v[i].y) || !isfinite(v[i].z) ||
            v[i].x < 0 || v[i].x > t->width || v[i].y < 0 || v[i].y > t->height ||
            v[i].z < 0 || v[i].z > 1)
            return -EINVAL;
    const unsigned per = 3 + (z ? 1 : 0) + (st->fog ? 1 : 0);
    const unsigned words = 12 + (z ? 4 : 0) + (st->alpha_test ? 2 : 0) + (st->blend ? 2 : 0) + (st->fog ? 6 : 0) +
                           2 + nv * per;
    if (capacity < words) return -ENOSPC;
    if (primitive == TRIDENT_XP_TRIANGLE) {
        double area = ((double)v[1].x - v[0].x) * ((double)v[2].y - v[0].y) -
                      ((double)v[1].y - v[0].y) * ((double)v[2].x - v[0].x);
        if (area == 0) return 0;
    }
#define REG(r, d) do { w[n++] = GPUHIST_TRIDENT_XP_TAG(r); w[n++] = (d); } while (0)
    REG(0x2c50, t->offset);                                          /* C:triangle */
    REG(0x2c54, 0x0c000000u | (t->cpp == 4 ? 0x330000u : 0x110000u) | pitch); /* C:triangle, C:fz16 */
    REG(0x2c80, 0x20008000u | t->y1 << 16 | t->y2);                   /* C:triangle, C:scissor */
    REG(0x2c84, t->x1 << 16 | t->x2);
    REG(0x2c94, t->cpp == 4 ? 0xffffffffu : 0x00f8fcf8u);             /* C:triangle, C:fz16 */
    REG(0x2c04, XP_ENABLE_BASE | (z ? XP_ENABLE_ZTEST : 0) | (z && st->z_write ? XP_ENABLE_ZMASK : 0) |
                (st->alpha_test ? XP_ENABLE_ATEST : 0) | (st->blend ? XP_ENABLE_BLEND : 0) |
                (st->fog ? XP_ENABLE_FOG : 0));
    if (z) {
        REG(0x2c24, t->depth_offset);                                 /* C:depth */
        REG(0x2c28, st->z_function << 29 | (t->depth_cpp == 4 ? 0x20000u : 0) | zpitch); /* C:funcs, C:fz32 */
    }
    if (st->alpha_test) REG(0x2c34, st->alpha_function << 29 | (uint32_t)st->alpha_reference << 16); /* C:funcs */
    if (st->blend)
        REG(0x2c3c, gpuhist_trident_xp_factor(st->src_factor) << 16 | gpuhist_trident_xp_factor(st->dst_factor));
    if (st->fog) {                                                    /* C:fog, C:fog2, C:fogexp2 */
        REG(0x2c0c, st->fog_colour);
        REG(0x2c10, st->fog_start);
        REG(0x2c14, st->fog_scale);
    }
#undef REG
    static const uint32_t prim_bits[3] = {0x20, 0x10, 0x00};          /* C:triangle, C:lines, C:points */
    w[n++] = 0xffc00000u | (XP_FORMAT_TRI & ~0xf0u) | prim_bits[primitive] | (z ? XP_FORMAT_Z : 0) |
             (st->fog ? XP_FORMAT_FOG : 0);
    w[n++] = 0xffe00000u | (primitive == TRIDENT_XP_LINE ? XP_DRAW_LINE : XP_DRAW_FULL);
    for (unsigned i = 0; i < nv; ++i) {
        uint32_t b;
        memcpy(&b, &v[i].x, 4); w[n++] = b;
        memcpy(&b, &v[i].y, 4); w[n++] = b;
        if (z) { memcpy(&b, &v[i].z, 4); w[n++] = b; }
        w[n++] = v[i].argb;
        if (st->fog) w[n++] = (uint32_t)fog[i] << 24;                /* C:fog: factor in bits 31-24 */
    }
    if (n != words) return -EINVAL;
    memcpy(out, w, n * sizeof(*w));
    return (int)n;
}
