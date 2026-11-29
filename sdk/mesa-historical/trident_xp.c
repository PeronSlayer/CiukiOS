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
#define XP_ENABLE_LSTIP (1u << 11)   /* round 4: C:linestipple, line:..:3:a5c3 */
#define XP_ENABLE_PSTIP (1u << 12)   /* round 4: C:stipple, pstip: */
#define XP_FORMAT_FOG   0x00001000u  /* C:fog: one fog dword after ARGB */
#define XP_DRAW_LINE    0x00088081u  /* C:lines */
#define XP_FORMAT_TRI   0x00032020u  /* C:triangle: fixed bits, ARGB, triangles (0x10 lines, 0x00 points) */
#define XP_FORMAT_Z     0x00008000u  /* C:depth */
#define XP_DRAW_FULL    0x00008081u  /* C:triangle: all three vertices new */
#define XP_ENABLE_TEX   0x00000500u  /* round 5: bits 8 and 10, every tex: capture */
#define XP_FORMAT_W     0x00004000u  /* round 5: C:persp, tex: (W = 1 / clip w) */
#define XP_FORMAT_UV    0x00000c00u  /* round 5: one U/V pair */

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

/* ---- fx-tridentxp round 5: the texture unit ---------------------------------------------------------------- */
/* 0x2d00 format byte (bits 15-8) per TRIDENT_XP_TEX_* (tex: captures, one internal format each). */
static const uint32_t xp_format_byte[TRIDENT_XP_TEX_FORMATS] = {0x8c, 0x84, 0x88, 0x40, 0x20, 0x28, 0x30};
static int xp_format_alpha(unsigned f) { return f != TRIDENT_XP_TEX_RGB565 && f != TRIDENT_XP_TEX_L8; }
/* The combiner word 0x2d04 the ICD writes for each environment and format (the env x format capture matrix of
 * round 5); 0 where the environment is not admitted for that format. */
static uint32_t xp_env_word(unsigned env, unsigned f)
{
    switch (env) {
    case TRIDENT_XP_ENV_MODULATE:
        return f == TRIDENT_XP_TEX_A8 ? 0x04001114u : xp_format_alpha(f) ? 0x00101204u : 0x00101212u;
    case TRIDENT_XP_ENV_DECAL:
        return f == TRIDENT_XP_TEX_RGB565 ? 0x04002212u :
               f == TRIDENT_XP_TEX_ARGB4444 || f == TRIDENT_XP_TEX_ARGB1555 ? 0x0ca82112u : 0;
    case TRIDENT_XP_ENV_REPLACE:
        return f == TRIDENT_XP_TEX_A8 ? 0 : xp_format_alpha(f) ? 0x04002224u : 0x04002212u;
    case TRIDENT_XP_ENV_BLEND:   /* round 6, texenvcolor: x tex: captures */
        /* round 7: also the vendor's own A8L8 and I8 words (bit 28, fragment alpha: the glue uses them only where the
         * alpha result is not observable); A8 stays refused (its colour reads an A8 texel's undefined colour, and
         * GL's BLEND on ALPHA equals MODULATE, which the glue sends instead) */
        return f == TRIDENT_XP_TEX_ARGB4444 || f == TRIDENT_XP_TEX_ARGB1555 ? 0x04d01214u :
               f == TRIDENT_XP_TEX_RGB565 || f == TRIDENT_XP_TEX_L8 || f == TRIDENT_XP_TEX_AL88 ||
               f == TRIDENT_XP_TEX_I8 ? 0x04d01212u : 0;
    default: return 0;
    }
}
/* 0x2d00 bits 31-8: bit 21 for MODULATE with a format that has alpha and for BLEND on 4444/1555 (round 6), bit 28
 * otherwise (round 7: the vendor's BLEND on A8L8 and I8 sets bit 28); the format byte. */
static uint32_t xp_format_word(const struct gpuhist_trident_xp_texture *x)
{
    const int alpha21 = x->env == TRIDENT_XP_ENV_MODULATE ? xp_format_alpha(x->format) :
                        x->env == TRIDENT_XP_ENV_BLEND &&
                        (x->format == TRIDENT_XP_TEX_ARGB4444 || x->format == TRIDENT_XP_TEX_ARGB1555);
    return (alpha21 ? 0x00200000u : 0x10000000u) | xp_format_byte[x->format] << 8;
}
/* A level's size field in a 16-bit half of 0x2d98.. / 0x2db0..: log2 << 12 | size (16 -> 0x4010, 1 -> 0x0001). */
static uint32_t xp_size_field(unsigned log2) { return log2 << 12 | 1u << log2; }

int gpuhist_trident_xp_texture_block(const struct gpuhist_trident_xp_texture *x, uint32_t *out, unsigned capacity)
{
    if (!x || !out) return -EINVAL;
    if (x->format >= TRIDENT_XP_TEX_FORMATS || x->log2_width > GPUHIST_TRIDENT_XP_TEX_LOG2_MAX ||
        x->log2_height > GPUHIST_TRIDENT_XP_TEX_LOG2_MAX || x->minify_linear > 1 || x->magnify_linear > 1 ||
        x->mipmap > TRIDENT_XP_MIP_LINEAR || x->clamp_s > 1 || x->clamp_t > 1 || !xp_env_word(x->env, x->format))
        return -EINVAL;
    const unsigned chain = (x->log2_width > x->log2_height ? x->log2_width : x->log2_height) + 1;
    if (!x->levels || x->levels > chain || (x->mipmap && x->levels != chain)) return -EINVAL;
    const unsigned bpt = gpuhist_trident_xp_texel_bytes(x->format);
    for (unsigned l = 0; l < x->levels; ++l)
        if ((x->base[l] & 1) || x->base[l] >= 0x1000000u) return -EINVAL;
    if (capacity < GPUHIST_TRIDENT_XP_TEX_BLOCK_WORDS) return -ENOSPC;
    const uint32_t fw = xp_format_word(x), ew = xp_env_word(x->env, x->format);
    /* 0x2d30 (round 5 filter matrix): minify linear 0x90000, magnify linear 0x2400, mip nearest bit 24, mip linear
     * bit 25; bits 31-28 = max(log2 width, log2 height) (the last level of the full chain) when the minification and
     * magnification filters differ, a mip filter always differing (16x16: 4, 32x8 and 32x32: 5, 64x64: 6, 256: 8) */
    const unsigned lmax = x->log2_width > x->log2_height ? x->log2_width : x->log2_height;
    const uint32_t filter = (x->minify_linear ? 0x00090000u : 0) | (x->magnify_linear ? 0x00002400u : 0) |
        (x->mipmap == TRIDENT_XP_MIP_NEAREST ? 1u << 24 : x->mipmap == TRIDENT_XP_MIP_LINEAR ? 1u << 25 : 0) |
        (x->mipmap || x->minify_linear != x->magnify_linear ? (uint32_t)lmax << 28 : 0);
    const uint32_t sizes = x->log2_width << 28 | x->log2_height << 20 | 0xffu;
    const unsigned w0 = 1u << x->log2_width, h0 = 1u << x->log2_height;
    /* 0x2dd4: 4096 / width (at least 4 wide) in 31-16; 4096 / height for heights from 8, else 4 (tex: 1x1, 2x2, 4x4,
     * 8x2, 16x16, 16x64, 128x64, 256x8) */
    const uint32_t recip = (4096u / (w0 < 4 ? 4 : w0)) << 16 | (h0 >= 8 ? 4096u / h0 : 4u);
    unsigned n = 0;
#define REG(r, d) do { out[n++] = GPUHIST_TRIDENT_XP_TAG(r); out[n++] = (d); } while (0)
    /* round 6: wrap in the low byte (0x09 repeat; bit 1 clamps s, bit 4 clamps t: tex:..:0x2900:..), the environment
     * colour in 0x2d08 always and in 0x2d2c for BLEND (texenvcolor: captures) */
    /* round 6: with GL_CLAMP and a linear minification filter (GL_LINEAR, LINEAR_MIPMAP_*) the ICD also sets 0x2d10
     * bit 15 (s) and bit 14 (t) in both blocks (tex: filter x wrap captures; the magnification filter does not) */
    const uint32_t edge = 0xc0000000u | (x->minify_linear ? x->clamp_s << 15 | x->clamp_t << 14 : 0);
    REG(0x2d00, fw | 0x09u | x->clamp_s << 1 | x->clamp_t << 4);
    REG(0x2d94, 0x20002000u);
    REG(0x2d04, ew);
    REG(0x2d08, x->env_colour);
    REG(0x2d0c, 0x30000000u);
    REG(0x2d10, edge);
    REG(0x2d28, 0);
    REG(0x2d2c, x->env == TRIDENT_XP_ENV_BLEND ? x->env_colour : 0);
    REG(0x2d30, filter);
    REG(0x2d38, 0);
    for (unsigned l = 0; l < GPUHIST_TRIDENT_XP_TEX_LEVELS; ++l) REG(0x2d50 + 4 * l, l < x->levels ? x->base[l] : 0);
    for (unsigned k = 0; k < 6; ++k) {
        uint32_t pitch = 0, wf = 0, hf = 0;
        for (unsigned j = 0; j < 2; ++j) {
            const unsigned l = 2 * k + j, sh = j ? 0 : 16;
            if (l >= x->levels) continue;
            const unsigned lw = x->log2_width > l ? x->log2_width - l : 0, lh = x->log2_height > l ? x->log2_height - l : 0;
            pitch |= ((1u << lw) * bpt) << sh;
            wf |= xp_size_field(lw) << sh;
            hf |= xp_size_field(lh) << sh;
        }
        REG(0x2d80 + 4 * k, pitch);
        REG(0x2d98 + 4 * k, wf);
        REG(0x2db0 + 4 * k, hf);
    }
    REG(0x2dc8, sizes);
    REG(0x2dd4, recip);
    REG(0x2d00, fw | 0x80u);
    REG(0x2d04, ew);
    REG(0x2d0c, 0x30000000u);
    REG(0x2d10, edge);
    REG(0x2d14, 0);
    REG(0x2d28, 0);
    REG(0x2d34, 0);
    REG(0x2d38, 0);
    REG(0x2dc8, sizes);
    REG(0x2dd8, 0);
#undef REG
    return n == GPUHIST_TRIDENT_XP_TEX_BLOCK_WORDS ? (int)n : -EINVAL;
}

static int xp_record(const struct gpuhist_trident_target *t, const struct gpuhist_trident_xp_state *st,
                     unsigned primitive, const struct gpuhist_trident_vertex *v,
                     const struct gpuhist_trident_xp_texcoord *tc, const uint8_t *fog, uint32_t *out,
                     unsigned capacity);

int gpuhist_trident_xp_prim_words(const struct gpuhist_trident_target *t,
                                  const struct gpuhist_trident_xp_state *st, unsigned primitive,
                                  const struct gpuhist_trident_vertex *v, const uint8_t *fog,
                                  uint32_t *out, unsigned capacity)
{
    if (st && st->texture) return -EINVAL;   /* textured primitives need coordinates: gpuhist_trident_xp_tex_words */
    return xp_record(t, st, primitive, v, NULL, fog, out, capacity);
}

int gpuhist_trident_xp_tex_words(const struct gpuhist_trident_target *t, const struct gpuhist_trident_xp_state *st,
                                 const struct gpuhist_trident_vertex v[3], const struct gpuhist_trident_xp_texcoord tc[3],
                                 const uint8_t *fog, uint32_t *out, unsigned capacity)
{
    if (!st || !st->texture || !tc) return -EINVAL;
    return xp_record(t, st, TRIDENT_XP_TRIANGLE, v, tc, fog, out, capacity);
}

int gpuhist_trident_xp_tex_prim_words(const struct gpuhist_trident_target *t, const struct gpuhist_trident_xp_state *st,
                                      unsigned primitive, const struct gpuhist_trident_vertex *v,
                                      const struct gpuhist_trident_xp_texcoord *tc, const uint8_t *fog, uint32_t *out,
                                      unsigned capacity)
{
    if (!st || !st->texture || !tc) return -EINVAL;
    return xp_record(t, st, primitive, v, tc, fog, out, capacity);
}

static int xp_texcoord_ok(const struct gpuhist_trident_xp_texcoord *c)
{
    return isfinite(c->w) && isfinite(c->u) && isfinite(c->v) && c->w > 0 && fabsf(c->u) < 32768.f &&
           fabsf(c->v) < 32768.f;
}

static int xp_record(const struct gpuhist_trident_target *t, const struct gpuhist_trident_xp_state *st,
                     unsigned primitive, const struct gpuhist_trident_vertex *v,
                     const struct gpuhist_trident_xp_texcoord *tc, const uint8_t *fog, uint32_t *out,
                     unsigned capacity)
{
    uint32_t w[GPUHIST_TRIDENT_XP_TEX_RECORD_MAX];
    unsigned n = 0;
    if (!t || !st || !v || !out || primitive > TRIDENT_XP_POINT || st->fog > 1 || (st->fog && !fog))
        return -EINVAL;
    /* round 7 (tline:, tpoint: on tridicdf.dll): textured lines and points too, the triangle's vertex layout */
    if (st->texture > 1 || st->texture_resident > 1 || (st->texture && !tc)) return -EINVAL;
    if (st->line_stipple > 1 || st->stipple_reset > 1 || st->polygon_stipple > 1 ||
        (st->line_stipple && (primitive != TRIDENT_XP_LINE || st->stipple_factor < 1 || st->stipple_factor > 256)) ||
        (st->polygon_stipple && primitive != TRIDENT_XP_TRIANGLE))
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
        /* round 5: no packed 24-bit Z. The ICD's 24-bit pixel format in a 16-bit mode (-z=24) programs the 16-bit Z
         * unit (0x2c28 bit 17 clear) with a 3 x width pitch, 1 - z vertices and a 24-bit clear value through a
         * 16-bit fill over 2 x width bytes per row: no consistent storage format (design record "Depth formats") */
        if ((t->depth_cpp != 2 && t->depth_cpp != 4) || t->depth_pitch_pixels < t->width ||
            zpitch > 8192 || (zpitch & 15) || (t->depth_offset & 15) || t->depth_offset >= 0x800000 ||
            !extent(t->depth_offset, zpitch, t->height, t->framebuffer_bytes) ||
            ((uint64_t)t->offset < (uint64_t)t->depth_offset + (uint64_t)zpitch * t->height &&
             (uint64_t)t->depth_offset < (uint64_t)t->offset + (uint64_t)pitch * t->height))
            return -EINVAL;
    }
    if (st->fog && (!isfinite(xp_float(st->fog_start)) || !isfinite(xp_float(st->fog_scale))))
        return -EINVAL;
    /* round 5: y up to height + 1/8, where upstream's viewport (tridentCalcViewport: h - y + SUBPIXEL_Y) puts the
     * window's top row, as the Blade grammar already allows; before, every XP triangle touching the top edge fell
     * back to Mesa's software path. Round 6 (lead decision 4): triangles carry the vendor's positions, half a pixel
     * below GL's, so they reach -0.5. */
    const float lo = primitive == TRIDENT_XP_TRIANGLE ? GPUHIST_TRIDENT_XP_TRI_MIN : 0.f;
    for (unsigned i = 0; i < nv; ++i)
        if (!isfinite(v[i].x) || !isfinite(v[i].y) || !isfinite(v[i].z) ||
            v[i].x < lo || v[i].x > t->width || v[i].y < lo || v[i].y > t->height + .125f ||
            v[i].z < 0 || v[i].z > 1)
            return -EINVAL;
    const unsigned tex = st->texture, block_words = tex && !st->texture_resident ? GPUHIST_TRIDENT_XP_TEX_BLOCK_WORDS : 0;
    for (unsigned i = 0; tex && i < nv; ++i)
        if (!xp_texcoord_ok(&tc[i])) return -EINVAL;
    uint32_t block[GPUHIST_TRIDENT_XP_TEX_BLOCK_WORDS];
    if (tex) {
        const int b = gpuhist_trident_xp_texture_block(&st->tex, block, GPUHIST_TRIDENT_XP_TEX_BLOCK_WORDS);
        if (b < 0) return b;
    }
    const unsigned per = 3 + (z ? 1 : 0) + (st->fog ? 1 : 0) + (tex ? 3 : 0);
    const unsigned words = 12 + (z ? 4 : 0) + (st->alpha_test ? 2 : 0) + (st->blend ? 2 : 0) + (st->fog ? 6 : 0) +
                           (st->line_stipple ? 2 : 0) + block_words + 2 + nv * per;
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
                (st->fog ? XP_ENABLE_FOG : 0) | (st->line_stipple ? XP_ENABLE_LSTIP : 0) |
                (st->polygon_stipple ? XP_ENABLE_PSTIP : 0) | (tex ? XP_ENABLE_TEX : 0));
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
    if (st->line_stipple) REG(0x2c8c, (uint32_t)st->stipple_pattern << 16 | st->stipple_factor);   /* round 4 */
#undef REG
    if (block_words) { memcpy(w + n, block, sizeof(block)); n += block_words; }   /* round 5; round 6: once per change */
    static const uint32_t prim_bits[3] = {0x20, 0x10, 0x00};          /* C:triangle, C:lines, C:points */
    w[n++] = 0xffc00000u | (XP_FORMAT_TRI & ~0xf0u) | prim_bits[primitive] | (z ? XP_FORMAT_Z : 0) |
             (st->fog ? XP_FORMAT_FOG : 0) | (tex ? XP_FORMAT_W | XP_FORMAT_UV : 0);
    w[n++] = 0xffe00000u | (primitive == TRIDENT_XP_LINE ? XP_DRAW_LINE : XP_DRAW_FULL) |
             (st->line_stipple && st->stipple_reset ? 1u << 20 : 0);   /* round 4: restart the pattern */
    for (unsigned i = 0; i < nv; ++i) {
        uint32_t b;
        memcpy(&b, &v[i].x, 4); w[n++] = b;
        memcpy(&b, &v[i].y, 4); w[n++] = b;
        if (z) { memcpy(&b, &v[i].z, 4); w[n++] = b; }
        if (tex) { memcpy(&b, &tc[i].w, 4); w[n++] = b; }             /* round 5: C:persp, tex: */
        w[n++] = v[i].argb;
        if (st->fog) w[n++] = (uint32_t)fog[i] << 24;                /* C:fog: factor in bits 31-24 */
        if (tex) { memcpy(&b, &tc[i].u, 4); w[n++] = b; memcpy(&b, &tc[i].v, 4); w[n++] = b; }
    }
    if (n != words) return -EINVAL;
    memcpy(out, w, n * sizeof(*w));
    return (int)n;
}

/* ---- fx-tridentxp round 7: points wider than one pixel ------------------------------------------------------ */
int gpuhist_trident_xp_point_grid_words(const struct gpuhist_trident_target *t,
                                        const struct gpuhist_trident_xp_state *st,
                                        const struct gpuhist_trident_vertex *v,
                                        const struct gpuhist_trident_xp_texcoord *tc, const uint8_t *fog,
                                        unsigned size, uint32_t *out, unsigned capacity)
{
    if (!t || !st || !v || !out || !size || size > GPUHIST_TRIDENT_XP_POINT_SIZE_MAX || (st->texture && !tc) ||
        (!st->texture && tc) || !isfinite(v->x) || !isfinite(v->y) || v->x < 0 || v->y < 0 ||
        v->x + (float)(size - 1) > (float)t->width || v->y + (float)(size - 1) > (float)t->height + .125f)
        return -EINVAL;
    uint32_t head[GPUHIST_TRIDENT_XP_TEX_RECORD_MAX];
    int n = xp_record(t, st, TRIDENT_XP_POINT, v, tc, fog, head, GPUHIST_TRIDENT_XP_TEX_RECORD_MAX);
    if (n <= 0) return n ? n : -EINVAL;
    /* the point record ends with the format word, the draw word and the vertex */
    const unsigned per = 3 + (st->z_test ? 1 : 0) + (st->fog ? 1 : 0) + (tc ? 3 : 0), group = 2 + per;
    const unsigned total = (unsigned)n + (size * size - 1) * group;
    if ((unsigned)n < group || capacity < total) return -ENOSPC;
    memcpy(out, head, (size_t)n * sizeof(*head));
    const uint32_t *tmpl = head + n - group;
    unsigned at = (unsigned)n;
    /* ps:N,point: on tridicdf.dll: the rows of the square top to bottom (vendor y ascending), each row left to
     * right; every point carries the same Z, colour, fog and W/U/V (ps:3,tpoint:) */
    for (unsigned k = 1; k < size * size; ++k) {
        const float x = v->x + (float)(k % size), y = v->y + (float)(k / size);
        memcpy(out + at, tmpl, group * sizeof(*tmpl));
        memcpy(out + at + 2, &x, 4);
        memcpy(out + at + 3, &y, 4);
        at += group;
    }
    return (int)at;
}

/* ---- fx-tridentxp round 4 -------------------------------------------------------------------------- */
int gpuhist_trident_xp_stipple_words(const uint8_t mask[128], uint32_t *out, unsigned capacity)
{
    if (!mask || !out) return -EINVAL;
    if (capacity < GPUHIST_TRIDENT_XP_STIPPLE_WORDS) return -ENOSPC;
    unsigned n = 0;
    out[n++] = GPUHIST_TRIDENT_XP_TAG(0x2cbc);
    out[n++] = 0x00030000u;                                          /* C:stipple: table 3, entry 0 */
    for (unsigned k = 0; k < 32; ++k) {
        const uint8_t *row = mask + 4 * (31 - k);                    /* pstip:inc: entry 0 = row 31 */
        out[n++] = GPUHIST_TRIDENT_XP_TAG(0x2cc0);
        out[n++] = (uint32_t)row[0] << 24 | (uint32_t)row[1] << 16 | (uint32_t)row[2] << 8 | row[3];
    }
    return (int)n;
}

static int xp_strip(const struct gpuhist_trident_target *t, const struct gpuhist_trident_xp_state *st,
                    const struct gpuhist_trident_vertex *v, const struct gpuhist_trident_xp_texcoord *tc,
                    const uint8_t *fog, unsigned count, unsigned fan, uint32_t *out, unsigned capacity);
int gpuhist_trident_xp_strip_words(const struct gpuhist_trident_target *t,
                                   const struct gpuhist_trident_xp_state *st,
                                   const struct gpuhist_trident_vertex *v, const uint8_t *fog, unsigned count,
                                   unsigned fan, uint32_t *out, unsigned capacity)
{
    if (st && st->texture) return -EINVAL;
    return xp_strip(t, st, v, NULL, fog, count, fan, out, capacity);
}
int gpuhist_trident_xp_tex_strip_words(const struct gpuhist_trident_target *t,
                                       const struct gpuhist_trident_xp_state *st,
                                       const struct gpuhist_trident_vertex *v,
                                       const struct gpuhist_trident_xp_texcoord *tc, const uint8_t *fog,
                                       unsigned count, unsigned fan, uint32_t *out, unsigned capacity)
{
    if (!st || !st->texture || !tc) return -EINVAL;
    return xp_strip(t, st, v, tc, fog, count, fan, out, capacity);
}
static int xp_strip(const struct gpuhist_trident_target *t, const struct gpuhist_trident_xp_state *st,
                    const struct gpuhist_trident_vertex *v, const struct gpuhist_trident_xp_texcoord *tc,
                    const uint8_t *fog, unsigned count, unsigned fan, uint32_t *out, unsigned capacity)
{
    if (!t || !st || !v || !out || fan > 1 || count < 3 || count > GPUHIST_TRIDENT_XP_STRIP_MAX ||
        (st->fog && !fog))
        return -EINVAL;
    for (unsigned i = 3; tc && i < count; ++i)
        if (!xp_texcoord_ok(&tc[i])) return -EINVAL;
    for (unsigned i = 3; i < count; ++i)
        if (!isfinite(v[i].x) || !isfinite(v[i].y) || !isfinite(v[i].z) || v[i].x < GPUHIST_TRIDENT_XP_TRI_MIN ||
            v[i].x > t->width || v[i].y < GPUHIST_TRIDENT_XP_TRI_MIN || v[i].y > t->height + .125f ||
            v[i].z < 0 || v[i].z > 1)
            return -EINVAL;
    uint32_t head[GPUHIST_TRIDENT_XP_TEX_RECORD_MAX];
    int n = xp_record(t, st, TRIDENT_XP_TRIANGLE, v, tc, fog, head, GPUHIST_TRIDENT_XP_TEX_RECORD_MAX);
    if (n <= 0) return n ? n : -EOPNOTSUPP;  /* a degenerate first triangle: independent triangles */
    const unsigned per = 3 + (st->z_test ? 1 : 0) + (st->fog ? 1 : 0) + (tc ? 3 : 0);
    const unsigned total = (unsigned)n + (count - 3) * (1 + per);
    if (capacity < total) return -ENOSPC;
    memcpy(out, head, (size_t)n * sizeof(*head));
    unsigned at = (unsigned)n;
    for (unsigned i = 3; i < count; ++i) {
        /* stripn: 0x7081 for the 4th, 6th, .. vertex, 0x3881 for the 5th, 7th, ..; fann: always 0x3881 */
        out[at++] = 0xffe00000u | (fan || !(i & 1) ? 0x3881u : 0x7081u);
        uint32_t b;
        memcpy(&b, &v[i].x, 4); out[at++] = b;
        memcpy(&b, &v[i].y, 4); out[at++] = b;
        if (st->z_test) { memcpy(&b, &v[i].z, 4); out[at++] = b; }
        if (tc) { memcpy(&b, &tc[i].w, 4); out[at++] = b; }
        out[at++] = v[i].argb;
        if (st->fog) out[at++] = (uint32_t)fog[i] << 24;
        if (tc) { memcpy(&b, &tc[i].u, 4); out[at++] = b; memcpy(&b, &tc[i].v, 4); out[at++] = b; }
    }
    return (int)at;
}

int gpuhist_trident_xp_fill_words(const struct gpuhist_trident_target *t, unsigned surface, uint32_t value,
                                  unsigned x, unsigned y, unsigned w, unsigned h, uint32_t *out, unsigned capacity)
{
    if (!t || !out || surface > 1) return -EINVAL;
    if (!gpuhist_trident_xp_device(t->device) || (t->cpp != 2 && t->cpp != 4)) return -EOPNOTSUPP;
    const unsigned cpp = surface ? t->depth_cpp : t->cpp, pitch = (surface ? t->depth_pitch_pixels : t->pitch_pixels) * cpp,
        base = surface ? t->depth_offset : t->offset;
    if ((cpp != 2 && cpp != 4) || !t->width || !t->height || t->width > 2047 || t->height > 2047 ||
        /* 0x2150 = pitch bytes << 18 | base >> 4 (vendor, X.Org xp_xaa.c, upstream tridentDDClear). Round 5 (lead
         * decision 2, driver rule 1): any base inside the card's 16 MiB; the pitch is a multiple of 16 bytes, so its
         * field starts at bit 22 and the base field (bits 21-0) cannot reach it. The field widths are an exact-chip
         * item; an engine fault is detected and contained by the executor. */
        pitch > 8192 || (pitch & 15) || (base & 15) || base >= GPUHIST_TRIDENT_XP_FILL_LIMIT ||
        !extent(base, pitch, t->height, t->framebuffer_bytes) || !w || !h ||
        x >= t->width || y >= t->height || w > t->width - x || h > t->height - y)
        return -EINVAL;
    if (cpp == 2 && (value >> 16) && (value >> 16) != (value & 0xffffu)) return -EINVAL;
    if (capacity < GPUHIST_TRIDENT_XP_FILL_WORDS) return -ENOSPC;
    const uint32_t cmd = cpp == 4 ? 0xf0010202u : 0xf0010102u;      /* clearsc: z32 / colour and z16 */
    unsigned n = 0;
#define REG(r, d) do { out[n++] = GPUHIST_TRIDENT_XP_TAG(r); out[n++] = (d); } while (0)
    REG(0x2150, pitch << 18 | base >> 4);
    REG(0x2138, x << 16 | y);
    REG(0x2140, w << 16 | h);
    REG(0x2128, 0x00004000u);                                        /* X.Org SOLIDFILL */
    REG(0x215c, 0xffffffffu);
    REG(0x2158, value);
    REG(0x2124, cmd);
    REG(0x2140, 0x00010001u);                                        /* the vendor's 1x1 repeats */
    REG(0x2124, cmd);
    REG(0x2140, 0x00010001u);
    REG(0x2124, cmd);
#undef REG
    return (int)n;
}
