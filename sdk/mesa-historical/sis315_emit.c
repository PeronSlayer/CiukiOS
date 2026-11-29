/* SPDX-License-Identifier: MIT
 * CiukiOS addition (fx-sis315 rounds 2-3): SiS 315/330 command encoder. Every register, value and
 * sequence below is specified, with its evidence, in docs/design/sis315-3d-commands.md (Sections
 * 3-7); the section numbers are cited at each table. No vendor code or tables are copied: the
 * tables are CiukiOS's own rendering of the documented behaviour.
 */
#include "sis315_emit.h"
#include <errno.h>
#include <math.h>
#include <string.h>

struct reg { uint16_t reg; uint32_t value; };

static uint32_t fbits(float f)
{
    uint32_t u;
    memcpy(&u, &f, 4);
    return u;
}

static int room(const struct sis315_stream *s, unsigned words)
{
    return s && s->words && s->count <= s->capacity && words <= s->capacity - s->count;
}

/* Never writes past capacity; an emitter that overran restores its starting count (commit). */
static void put(struct sis315_stream *s, uint32_t w)
{
    if (s->count < s->capacity) s->words[s->count] = w;
    if (s->count != UINT32_MAX) s->count++;
}
static int commit(struct sis315_stream *s, unsigned start)
{
    if (s->count > s->capacity) {
        s->count = start;
        return -ENOSPC;
    }
    return 0;
}
static void w3d(struct sis315_stream *s, unsigned reg, uint32_t value)
{
    put(s, SIS315_W3D | reg);
    put(s, value);
}
static void table(struct sis315_stream *s, const struct reg *r, unsigned n)
{
    for (unsigned i = 0; i < n; ++i) w3d(s, r[i].reg, r[i].value);
}

static int class_ok(unsigned c) { return c == SIS315_CLASS_325 || c == SIS315_CLASS_330; }

/* ---- spec 6.2 and 6.4 helpers ------------------------------------------------------------ */

unsigned sis315_texel_bytes(enum sis315_texfmt f)
{
    return f == SIS315_TEX_ARGB8888 || f == SIS315_TEX_XRGB8888 ? 4u : 2u;
}

/* Spec 6.4 (round 4): the vendor's texture pitch is the display driver's. sisgrv.dll 6.14.10.3652
 * DdCreateSurface (0x47AC2), the RGB pixel-format path at 0x47FF5-0x48021, sets lPitch to
 * (bits per texel * width / 8 + 15) & ~15; sisgl.dll programs log2 of whatever pitch it is given
 * (the harness proves it down to 4 bytes). For the power-of-two widths of GL 1.x this is the row
 * bytes with a 16-byte minimum. */
unsigned sis315_texture_pitch(enum sis315_texfmt f, unsigned width)
{
    return (width * sis315_texel_bytes(f) + 15u) & ~15u;
}

uint32_t sis315_depth32_encode(float z)
{
    /* Spec 6.2: the binary32 bits shifted right by 4, exponent rebased by 63 (1.0 -> 0x02000000). */
    uint32_t b;
    if (!(z > 0)) return 0;
    if (z >= 1) return 0x02000000u;
    b = fbits(z) >> 4;
    return b <= 0x01f80000u ? 0 : b - 0x01f80000u;
}

float sis315_depth32_decode(uint32_t word)
{
    uint32_t b = ((word & 0x03ffffffu) + 0x01f80000u) << 4;
    float f;
    if (!(word & 0x03ffffffu)) return 0;
    memcpy(&f, &b, 4);
    return f;
}

static unsigned log2u(unsigned v)
{
    unsigned l = 0;
    while (v > 1u) { v >>= 1; ++l; }
    return l;
}

static int surface_ok(unsigned offset, unsigned pitch, unsigned rows, unsigned bpp, unsigned width,
                      unsigned vram)
{
    return (bpp == 16 || bpp == 32) && pitch && !(pitch & 63u) && pitch / 4u <= 0xfffu &&
           pitch >= width * (bpp / 8u) && !(offset & 15u) && offset < vram &&
           (uint64_t)pitch * rows <= vram - offset;
}

static int target_ok(const struct sis315_target *t)
{
    return t && class_ok(t->chip_class) && t->width && t->height && t->width <= 2048 &&
           t->height <= 2048 &&
           t->stencil_layout <= (t->depth_mode == SIS315_Z24S8 ? 1u : 0u) &&
           (t->depth_mode == SIS315_Z16 ? t->depth_bpp == 16 :
            (t->depth_mode == SIS315_Z32 || t->depth_mode == SIS315_Z24S8) && t->depth_bpp == 32) &&
           surface_ok(t->colour_offset, t->colour_pitch, t->height, t->colour_bpp, t->width,
                      t->vram_bytes) &&
           surface_ok(t->depth_offset, t->depth_pitch, t->height, t->depth_bpp, t->width,
                      t->vram_bytes);
}

/* Spec 6.2: 8B08 bits 31:20 of each depth layout. The 24/8 surface stays in the 32-bit layout
 * until the first stencil use, then in the stencil layout (sisgl.dll 0x69077BB4). */
static int zs32(const struct sis315_target *t)
{
    return t->depth_mode == SIS315_Z32 || (t->depth_mode == SIS315_Z24S8 && !t->stencil_layout);
}
static uint32_t zmode(const struct sis315_target *t)
{
    int c325 = t->chip_class == SIS315_CLASS_325;
    if (zs32(t)) return c325 ? 0xf0800000u : 0xf1800000u;
    if (t->depth_mode == SIS315_Z24S8) return c325 ? 0xf0b00000u : 0xf1f00000u;
    return 0xf0000000u;
}

/* Section 6: context initialisation, class 0x400 then the class 0x800 differences. */
static const struct reg init_common[] = {
    {0x8b64, 0x60000000}, {0x8b08, 0xf0030000}, {0x8b0c, 0xffffffff}, {0x8b24, 0xffffffff},
    {0x8b18, 0x07000000}, {0x8b20, 0x0c000000}, {0x8b38, 0x00008000}, {0x8b3c, 0x04000000},
    {0x8b5c, 0x00010001}, {0x8b60, 0x00000000}, {0x8d30, 0x00000000}, {0x8ba0, 0x00030004},
    {0x8ba4, 0x00000000}, {0x8ba8, 0x00000000}, {0x8d34, 0x60510500}, {0x8d44, 0x18c6a000},
    {0x8c00, 0x00030000}, {0x8c04, 0x00000000}, {0x8c08, 0x00000000}, {0x8d38, 0x14515400},
    {0x8d48, 0x18c6a000}, {0x8c60, 0x00030000}, {0x8c64, 0x00000000}, {0x8c68, 0x00000000},
    {0x8d3c, 0x14515400}, {0x8d4c, 0x18c6a000}, {0x8cc0, 0x00030000}, {0x8cc4, 0x00000000},
    {0x8cc8, 0x00000000}, {0x8d40, 0x14515400}, {0x8d50, 0x18c6a000}, {0x9400, 0x00000000},
};
static const struct reg init_325_tail[] = {
    {0x9404, 0x0002a808}, {0x9a00, 0x00004000}, {0x9a04, 0xfffff000},
    {0x8b90, 0x00f0f0f0}, {0x8b94, 0x0000f0f0}, {0x8b98, 0xf1111f1f},
};
static const struct reg init_330_tail[] = {
    {0x9404, 0x00135008}, {0x9a00, 0x00004000}, {0x9a04, 0xfffff000},
    {0x8b90, 0xfe000000}, {0x8b94, 0x0000f0f0}, {0x8b98, 0xf1111f1f}, {0x8b9c, 0xfe000031},
    {0x8a8c, 0x40000000}, {0x9900, 0x00000000}, {0x8e90, 0xf8000018}, {0x8aa4, 0x0000ffff},
    {0x8d78, 0x3f800000}, {0x8d7c, 0x42800000}, {0x8d80, 0x3f800000}, {0x994c, 0x3f800000},
    {0x9940, 0x3f800000}, {0x9944, 0x00000000}, {0x9948, 0x00000000},
};

/* Section 6: the flush before a packet and the end sequence after it. */
static void flush(struct sis315_stream *s, unsigned c, uint32_t enable, uint32_t state)
{
    if (c == SIS315_CLASS_325) {
        w3d(s, 0x8b04, state | 0x00208000u);
        w3d(s, 0x8b04, state);
        for (unsigned i = 0; i < 8; ++i) w3d(s, 0x8b00, enable | 0x40200040u);
    } else {
        w3d(s, 0x8b04, state);
        for (unsigned i = 0; i < 4; ++i) w3d(s, 0x8b00, enable | 0x00200040u);
    }
    w3d(s, 0x8b00, enable);
}
static void end(struct sis315_stream *s, unsigned c, uint32_t enable, uint32_t state)
{
    if (c == SIS315_CLASS_325) for (unsigned i = 0; i < 4; ++i) w3d(s, 0x8d60, 2);
    else w3d(s, 0x8d60, 3);
    flush(s, c, enable, state);
}

int sis315_emit_init(struct sis315_stream *s, const struct sis315_target *t)
{
    unsigned c, start;
    if (!target_ok(t) || !room(s, 0)) return -EINVAL;
    c = t->chip_class;
    start = s->count;
    w3d(s, 0x8a84, c == SIS315_CLASS_325 ? 0x04000000u : 0x84060000u);
    w3d(s, 0x8b00, c == SIS315_CLASS_325 ? 0x001000a0u : 0x203180a4u);
    w3d(s, 0x8b04, c == SIS315_CLASS_325 ? 0x00592140u : 0x06802040u);
    table(s, init_common, sizeof init_common / sizeof init_common[0]);
    if (c == SIS315_CLASS_325) table(s, init_325_tail, sizeof init_325_tail / sizeof init_325_tail[0]);
    else table(s, init_330_tail, sizeof init_330_tail / sizeof init_330_tail[0]);
    if (c == SIS315_CLASS_325) for (unsigned i = 0; i < 4; ++i) w3d(s, 0x8d60, 2);
    else w3d(s, 0x8d60, 3);
    flush(s, c, 0, 0);
    return commit(s, start);
}

int sis315_emit_pad(struct sis315_stream *s)
{
    unsigned pad;
    if (!s || !s->words || s->count > s->capacity) return -EINVAL;
    pad = (4u - (s->count & 3u)) & 3u;
    if (!room(s, pad)) return -ENOSPC;
    while (pad--) put(s, SIS315_NIL);
    return 0;
}

/* Section 7. */
int sis315_emit_fill(struct sis315_stream *s, const struct sis315_target *t, unsigned depth,
                     unsigned x, unsigned y, unsigned w, unsigned h, uint32_t value)
{
    unsigned offset, pitch, bpp, start;
    if (!target_ok(t) || depth > 1 || !w || !h || x >= t->width || y >= t->height ||
        w > t->width - x || h > t->height - y || (depth && t->depth_mode == SIS315_Z24S8 && t->stencil_layout))
        return -EINVAL;
    offset = depth ? t->depth_offset : t->colour_offset;
    pitch = depth ? t->depth_pitch : t->colour_pitch;
    bpp = depth ? t->depth_bpp : t->colour_bpp;
    if (bpp == 16 && value > 0xffffu) return -EINVAL;
    if (!room(s, 0)) return -EINVAL;
    start = s->count;
    put(s, SIS315_PACKET2D_FILL);
    put(s, SIS315_PACKET_LEN | 6u);
    put(s, (y << 16) | x);
    put(s, offset);
    put(s, (t->height << 16) | pitch);
    put(s, (h << 16) | w);
    put(s, value);
    put(s, 0x0000f000u | (bpp == 32 ? 0x00020000u : 0x00010000u));
    end(s, t->chip_class, 0, 0);
    return commit(s, start);
}

int sis315_clip_rect(const struct sis315_target *t, const struct sis315_state *st,
                     unsigned *x0, unsigned *y0, unsigned *x1, unsigned *y1)
{
    /* GL window coordinates (origin bottom-left), half-open. */
    int64_t lx = st->vp_x, ly = st->vp_y, hx = (int64_t)st->vp_x + st->vp_w,
            hy = (int64_t)st->vp_y + st->vp_h;
    if (st->scissor) {
        if (st->sc_x > lx) lx = st->sc_x;
        if (st->sc_y > ly) ly = st->sc_y;
        if ((int64_t)st->sc_x + st->sc_w < hx) hx = (int64_t)st->sc_x + st->sc_w;
        if ((int64_t)st->sc_y + st->sc_h < hy) hy = (int64_t)st->sc_y + st->sc_h;
    }
    if (lx < 0) lx = 0;
    if (ly < 0) ly = 0;
    if (hx > t->width) hx = t->width;
    if (hy > t->height) hy = t->height;
    if (lx >= hx || ly >= hy) return 0;
    *x0 = (unsigned)lx;
    *x1 = (unsigned)hx - 1u;
    *y0 = t->height - (unsigned)hy;
    *y1 = t->height - 1u - (unsigned)ly;
    return 1;
}

static void multiply(float out[16], const float a[16], const float b[16])
{
    for (unsigned c = 0; c < 4; ++c)
        for (unsigned r = 0; r < 4; ++r) {
            float v = 0;
            for (unsigned k = 0; k < 4; ++k) v += a[k * 4 + r] * b[c * 4 + k];
            out[c * 4 + r] = v;
        }
}

/* ---- spec 6.5: combiner words ------------------------------------------------------------ */

/* Class 0x400: one colour and one alpha word per unit (unit 0: 0x8D34/0x8D44, unit 1:
 * 0x8D38/0x8D48), indexed [unit][operation]. 0 marks a combination the ICD never emits. */
static const uint32_t c325_colour[2][6] = {
    {0x50510500, 0x50560500, 0x60510500, 0x61469401, 0x21461401, 0x51810500},
    {0x50510500, 0x50570500, 0x70510500, 0x71479401, 0x21471401, 0x51c10500}};
static const uint32_t c325_alpha[2][5] = {
    {0x50c43000, 0x50d83000, 0x60c43000, 0x2298a001, 0x50c4c000},
    {0x50c43000, 0x50dc3000, 0x70c43000, 0x229ca001, 0x50c4d000}};
/* Class 0x800: two words each (unit 0: 0x8DB0/0x8DB4 colour, 0x8DF0/0x8DF4 alpha; unit 1:
 * 0x8DB8/0x8DBC, 0x8DF8/0x8DFC). */
static const uint32_t c330_colour[2][6][2] = {
    {{0x01002101, 0x0a008080}, {0x00002101, 0x0a068080}, {0x01002101, 0x0c008080},
     {0x01006101, 0x0ae686a6}, {0x01006101, 0x0ac68692}, {0x01016101, 0x0ac08680}},
    {{0x01002101, 0x0a008080}, {0x00002101, 0x0a078080}, {0x01002101, 0x0e008080},
     {0x01006101, 0x0ae787a7}, {0x01006101, 0x0ac78793}, {0x01016101, 0x0ac08780}}};
static const uint32_t c330_alpha[2][5][2] = {
    {{0x01002101, 0x0a008080}, {0x00002101, 0x0a068080}, {0x01002101, 0x0c008080}, {0, 0},
     {0x01016101, 0x0ac08680}},
    {{0x01002101, 0x0a008080}, {0x00002101, 0x0a078080}, {0x01002101, 0x0e008080}, {0, 0},
     {0x01016101, 0x0ac08780}}};

static int texture_ok(const struct sis315_target *t, const struct sis315_texture *x, unsigned unit)
{
    unsigned bpp, lw, lh, max_levels;
    if ((unsigned)x->format > SIS315_TEX_XRGB1555 || !x->width || !x->height ||
        (x->width & (x->width - 1u)) || (x->height & (x->height - 1u)) || x->width > 2048 ||
        x->height > 2048 || x->min_linear > 1 || x->mag_linear > 1 || x->mip > 2 ||
        (unsigned)x->wrap_s > SIS315_WRAP_BORDER || (unsigned)x->wrap_t > SIS315_WRAP_BORDER ||
        (unsigned)x->colour > SIS315_C_ADD || (unsigned)x->alpha > SIS315_A_ADD)
        return 0;
    if (x->alpha == SIS315_A_BLEND && t->chip_class != SIS315_CLASS_325) return 0;
    if (unit >= SIS315_UNITS) return 0;
    max_levels = log2u(x->width > x->height ? x->width : x->height) + 1u;
    if (!x->levels || x->levels > max_levels || (x->mip && x->levels < 1)) return 0;
    bpp = sis315_texel_bytes(x->format);
    lw = x->width;
    lh = x->height;
    for (unsigned l = 0; l < x->levels; ++l) {
        uint64_t bytes = (uint64_t)sis315_texture_pitch(x->format, lw) * lh;
        if ((x->offset[l] & 15u) || x->offset[l] >= t->vram_bytes || bytes > t->vram_bytes - x->offset[l])
            return 0;
        lw = lw > 1 ? lw / 2 : 1;
        lh = lh > 1 ? lh / 2 : 1;
    }
    (void)bpp;
    return 1;
}

/* Spec 6.2: bits [23:0] of 0x8B0C are all set or all clear in every word the ICD sends. */
static int zs_ok(uint32_t word) { return (word & 0x00ffffffu) == 0 || (word & 0x00ffffffu) == 0x00ffffffu; }

uint32_t sis315_zs_validate(uint32_t shadow, int derive, unsigned stencil_write, int stencil_on, int depth_writes)
{
    /* sisgl.dll: the stencil derive (0x690778D0, writing the shadow at 0x69077953-0x69077967) keeps
     * bits [23:0] and puts the write mask in [31:24]; the depth validation that follows it in the
     * same pass (0x69070E74, called at 0x69097757) writes 0xFF000000 when stencil is enabled and
     * depth is not written (0x69070F4A-0x69070F7F) and otherwise leaves the word alone. */
    if (derive) shadow = (shadow & 0x00ffffffu) | (stencil_write & 0xffu) << 24;
    if (stencil_on && !depth_writes) shadow = 0xff000000u;
    return shadow;
}

/* The 0x8B0C word of a draw: the context's shadow when the caller keeps it (the Mesa glue), else
 * what a fresh context sends for the state. */
static uint32_t zs_word(const struct sis315_target *t, const struct sis315_state *st)
{
    if (st->zs_tracked) return st->zs_word;
    if (t->depth_mode != SIS315_Z24S8 || !st->stencil) return SIS315_ZS_INIT;
    return sis315_zs_validate(SIS315_ZS_INIT, 1, st->stencil_write, 1, st->depth_test && st->depth_write);
}

static int state_ok(const struct sis315_target *t, const struct sis315_state *st)
{
    if (!st || !st->vp_w || !st->vp_h || st->vp_w > 4096 || st->vp_h > 4096 ||
        st->vp_x < -4096 || st->vp_x > 4096 || st->vp_y < -4096 || st->vp_y > 4096 ||
        st->depth_func > 7 || st->alpha_func > 7 || st->alpha_ref > 255 ||
        st->blend_src > 10 || st->blend_dst > 10 || st->textures > SIS315_UNITS ||
        (st->fog && ((unsigned)st->fog_mode > SIS315_FOG_EXP2 || !isfinite(st->fog_start) ||
                     !isfinite(st->fog_end) || !isfinite(st->fog_density) || st->fog_colour > 0xffffffu ||
                     (st->fog_mode == SIS315_FOG_LINEAR && st->fog_end == st->fog_start))) ||
        (st->stencil && (t->depth_mode != SIS315_Z24S8 || st->stencil_func > 7 || st->stencil_ref > 255 ||
                         st->stencil_mask > 255 || st->stencil_write > 255 || st->stencil_fail > 7 ||
                         st->stencil_zfail > 7 || st->stencil_zpass > 7)) ||
        !(st->depth_near >= 0 && st->depth_near <= 1 && st->depth_far >= 0 && st->depth_far <= 1) ||
        (st->zs_tracked && !zs_ok(st->zs_word)))
        return 0;
    for (unsigned i = 0; i < 16; ++i)
        if (!isfinite(st->matrix[i]) || !isfinite(st->modelview[i])) return 0;
    for (unsigned i = 0; i < 9; ++i)
        if (!isfinite(st->normal[i])) return 0;
    for (unsigned u = 0; u < st->textures; ++u)
        if (!texture_ok(t, &st->tex[u], u)) return 0;
    /* Class 0x400 has one environment colour for both units (spec 6.5). */
    if (t->chip_class == SIS315_CLASS_325 && st->textures == 2 &&
        (st->tex[0].colour == SIS315_C_BLEND || st->tex[0].alpha == SIS315_A_BLEND) &&
        (st->tex[1].colour == SIS315_C_BLEND || st->tex[1].alpha == SIS315_A_BLEND) &&
        st->env_colour[0] != st->env_colour[1])
        return 0;
    return 1;
}

/* Spec 6.4: 0x8BA0 per unit (format, wrap, levels and the stage word). */
static uint32_t texformat(unsigned c, const struct sis315_texture *x, unsigned unit, unsigned units)
{
    static const uint32_t fmt[4] = {0x73000000u, 0x74000000u, 0x63000000u, 0x60000000u};
    static const uint32_t ws[4] = {0x01u, 0x10u, 0x04u, 0x44u}, wt[4] = {0x02u, 0x20u, 0x08u, 0x88u};
    uint32_t stage = unit ? 0u : units == 2 ? 0x0001u : c == SIS315_CLASS_325 ? 0x0004u : 0x0001u;
    uint32_t levels = x->mip ? (x->levels - 1u) << 8 : 0;
    return fmt[x->format] | (ws[x->wrap_s] | wt[x->wrap_t]) << 16 | levels | stage;
}
static uint32_t texfilter(const struct sis315_texture *x)
{
    return (x->mag_linear ? 0x40000u : 0) | (uint32_t)x->mip << 16 | (x->min_linear ? 0x8000u : 0);
}

static void texture_unit(struct sis315_stream *s, unsigned c, const struct sis315_texture *x,
                         unsigned unit, unsigned units)
{
    unsigned base = 0x8ba0 + 0x60 * unit, levels = x->mip ? x->levels : 1u, lw = x->width;
    uint32_t pitchword[SIS315_LEVELS] = {0};
    w3d(s, base, texformat(c, x, unit, units));
    w3d(s, base + 0x04, texfilter(x));
    w3d(s, base + 0x08, (c == SIS315_CLASS_330 ? 0x01000000u : 0u) | (x->width << 12) | x->height);
    w3d(s, base + 0x14, x->fresh ? 0xffffffffu : 0u);
    for (unsigned l = 0; l < levels; ++l) {
        pitchword[l] = (log2u(sis315_texture_pitch(x->format, lw)) << 9) | 1u;
        lw = lw > 1 ? lw / 2 : 1;
    }
    /* The ICD writes the level addresses from the last level down, each pitch word after the
     * address of its even level (spec 6.4). */
    for (unsigned l = levels; l-- > 0;) {
        w3d(s, base + 0x18 + 4 * l, x->offset[l]);
        if (!(l & 1u))
            w3d(s, base + 0x48 + 2 * l, pitchword[l] << 16 | (l + 1 < SIS315_LEVELS ? pitchword[l + 1] : 0));
    }
}

static void combiners(struct sis315_stream *s, unsigned c, const struct sis315_state *st)
{
    unsigned i;
    if (c == SIS315_CLASS_325) {
        uint32_t env = 0;
        for (unsigned u = 0; u < st->textures; ++u)
            if (st->tex[u].colour == SIS315_C_BLEND || st->tex[u].alpha == SIS315_A_BLEND) env = st->env_colour[u];
        w3d(s, 0x8d30, env);
        if (!st->textures) {
            w3d(s, 0x8d34, 0x60510500);
            w3d(s, 0x8d44, 0x18c6a000);
            return;
        }
        w3d(s, 0x8d34, c325_colour[0][st->tex[0].colour]);
        w3d(s, 0x8d44, c325_alpha[0][st->tex[0].alpha]);
        if (st->textures == 2) {
            w3d(s, 0x8d38, c325_colour[1][st->tex[1].colour]);
            w3d(s, 0x8d48, c325_alpha[1][st->tex[1].alpha]);
        }
        return;
    }
    for (i = 0; i < 8; ++i) w3d(s, 0x8d90 + 4 * i, i < st->textures ? st->env_colour[i] : 0);
    if (!st->textures) return;
    w3d(s, 0x8db0, c330_colour[0][st->tex[0].colour][0]);
    w3d(s, 0x8db4, c330_colour[0][st->tex[0].colour][1]);
    w3d(s, 0x8df0, c330_alpha[0][st->tex[0].alpha][0]);
    w3d(s, 0x8df4, c330_alpha[0][st->tex[0].alpha][1]);
    if (st->textures == 2) {
        w3d(s, 0x8db8, c330_colour[1][st->tex[1].colour][0]);
        w3d(s, 0x8dbc, c330_colour[1][st->tex[1].colour][1]);
        w3d(s, 0x8df8, c330_alpha[1][st->tex[1].alpha][0]);
        w3d(s, 0x8dfc, c330_alpha[1][st->tex[1].alpha][1]);
    } else {
        w3d(s, 0x8db8, 0);
        w3d(s, 0x8dbc, 0x00008080);
        w3d(s, 0x8df8, 0);
        w3d(s, 0x8dfc, 0x00008080);
    }
}

static unsigned vertex_words(unsigned textures) { return 4u + 2u * textures; }

/* The per-draw enable (0x8B00) and state (0x8B04) words of spec 6.1. */
static void words(const struct sis315_target *t, const struct sis315_state *st, uint32_t *enable,
                  uint32_t *state)
{
    unsigned c = t->chip_class;
    uint32_t e = c == SIS315_CLASS_325 ? 0x000000a0u : 0x20210084u, v;
    if (st->blend) e |= 0x2u;
    if (st->fog) e |= 0x8u;
    if (st->cull) e |= 0x800u;
    if (st->textures == 1) e |= 0x1600u;
    if (st->textures == 2) e |= 0x2600u;
    if (st->alpha_test) e |= 0x20000u;
    if (st->depth_test) e |= 0x80000u | (st->depth_write ? 0x100000u : 0u);
    if (st->stencil) e |= 0x400000u | 0x100000u;
    v = c == SIS315_CLASS_325 ? 0x02592140u : 0x06802040u;
    if (st->textures) v |= 0x20000u;
    if (st->colour_mask != 0xffffffffu) v |= 0x4000u;
    if (st->stencil && !(st->depth_test && st->depth_write)) v |= 0x800u;
    *enable = e;
    *state = v;
}

/* The state block of a draw (everything before the primitive words, spec 5 and 6). */
static void state_block(struct sis315_stream *s, const struct sis315_target *t, const struct sis315_state *st,
                        uint32_t enable, uint32_t state, unsigned x0, unsigned y0, unsigned x1, unsigned y1)
{
    static const float s325[16] = {.5f, 0, 0, 0, 0, .5f, 0, 0, 0, 0, .5f, 0, .5f, .5f, .5f, 1};
    static const float s330[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, .5f, 0, 0, 0, .5f, 1};
    static const struct reg light[] = {
        {0x9a10, 0x434c0000}, {0x9a14, 0x434c0000}, {0x9a18, 0x434c0000}, {0x9a1c, 0x000000ff},
        {0x9a20, 0x424c0000}, {0x9a24, 0x424c0000}, {0x9a28, 0x424c0000}, {0x9a2c, 0x000000ff},
        {0x9a30, 0}, {0x9a34, 0}, {0x9a38, 0}, {0x9a3c, 0x000000ff},
        {0x9a40, 0}, {0x9a44, 0}, {0x9a48, 0}, {0x9a4c, 0x000000ff}, {0x9a50, 0},
    };
    unsigned c = t->chip_class, i;
    uint32_t zc, cc, fogmode = 0;
    float m[16], sx, ox, sy, oy, fe = 0, fs = 0, fd = 0;

    zc = zmode(t) | ((st->depth_test ? st->depth_func : 3u) << 16) | (t->depth_pitch / 4u);
    cc = 0x0c000000u | (t->colour_bpp == 32 ? 0x00330000u : 0u) | (t->colour_pitch / 4u);
    multiply(m, c == SIS315_CLASS_325 ? s325 : s330, st->matrix);
    if (c == SIS315_CLASS_325) {
        sx = (float)st->vp_w;
        ox = (float)st->vp_x - .5f;
        sy = -(float)st->vp_h;
        oy = (float)((double)t->height - st->vp_y - .5 - 1.0 / 2048.0);
    } else {
        const double bias = 786432.0; /* 1.5 * 2^19 */
        sx = (float)st->vp_w / 2;
        ox = (float)(bias + st->vp_x + st->vp_w / 2.0 - .5);
        sy = -(float)st->vp_h / 2;
        oy = (float)(bias + (double)t->height - st->vp_y - st->vp_h / 2.0 - .5);
    }
    if (st->fog) {
        /* Spec 6.6: linear end and 1/(end - start); EXP/EXP2: -density (squared) * log2(e). */
        fogmode = st->fog_mode == SIS315_FOG_LINEAR ? 0x000e0000u : st->fog_mode == SIS315_FOG_EXP ? 0x00060000u
                                                                                                   : 0x000a0000u;
        fe = st->fog_end;
        fs = 1.0f / (st->fog_end - st->fog_start);
        fd = -(st->fog_mode == SIS315_FOG_EXP2 ? st->fog_density * st->fog_density : st->fog_density) *
             1.44269504f;
    }

    if (c == SIS315_CLASS_330) {
        static const struct reg pre[] = {
            {0x8b90, 0xfe000000}, {0x8b94, 0x0000f0f0}, {0x8b98, 0xf1111f1f}, {0x8b9c, 0xfe000031},
            {0x8d78, 0x3f800000}, {0x8d7c, 0x42800000}, {0x8d80, 0x3f800000}, {0x8e90, 0xf8000018},
            {0x9900, 0}, {0x8ad4, 0}, {0x8ad8, 0}, {0x8a8c, 0x40000000},
        };
        table(s, pre, sizeof pre / sizeof pre[0]);
    } else {
        w3d(s, 0x8b90, 0x00f0f0f0);
        w3d(s, 0x8b94, 0x0000f0f0);
        w3d(s, 0x8b98, 0xf1111f1f);
    }
    w3d(s, 0x8b00, enable);
    w3d(s, 0x8b04, state);
    w3d(s, 0x8ae4, 0);
    w3d(s, 0x8b08, zc);
    w3d(s, 0x8b0c, zs_word(t, st));
    w3d(s, 0x8b14, t->depth_offset >> 2);
    w3d(s, 0x8b0c, zs_word(t, st));
    w3d(s, 0x8b18, st->alpha_test ? (st->alpha_func << 24) | (st->alpha_ref << 16) : 0x07000000u);
    w3d(s, 0x8b20, cc);
    w3d(s, 0x8b24, st->colour_mask);
    w3d(s, 0x8b28, t->colour_offset >> 1);
    if (st->fog) {
        w3d(s, 0x8b3c, 0x04000000u | st->fog_colour);
        w3d(s, 0x8b44, 0);
        w3d(s, 0x8b40, 0);
        w3d(s, 0x8b48, 0);
    }
    if (st->stencil) {
        w3d(s, 0x8b50, st->stencil_func << 24 | st->stencil_ref << 8 | st->stencil_mask);
        w3d(s, 0x8b54, st->stencil_write << 24 | st->stencil_fail << 20 | st->stencil_zfail << 16 |
                           st->stencil_zpass << 12);
    }
    w3d(s, 0x8b5c, st->blend ? 0x00100000u | (st->blend_src << 4) | st->blend_dst : 0x00010001u);
    w3d(s, 0x8b60, 0);
    w3d(s, 0x8b64, (y0 << 13) | y1);
    w3d(s, 0x8b68, (x0 << 13) | x1);
    if (c == SIS315_CLASS_330) {
        w3d(s, 0x8d68, fbits((float)y0));
        w3d(s, 0x8d6c, fbits((float)y1));
        w3d(s, 0x8d70, fbits((float)x0));
        w3d(s, 0x8d74, fbits((float)x1));
        w3d(s, 0x8a84, 0x84060000);
    } else {
        w3d(s, 0x8a84, 0x04000000);
    }
    w3d(s, 0x8a88, 0x3f800000);
    for (unsigned u = 0; u < st->textures; ++u) texture_unit(s, c, &st->tex[u], u, st->textures);
    combiners(s, c, st);
    w3d(s, 0x9408, fbits(sx));
    w3d(s, 0x940c, fbits(ox));
    w3d(s, 0x9410, fbits(sy));
    w3d(s, 0x9414, fbits(oy));
    w3d(s, 0x9418, fbits(st->depth_far - st->depth_near));
    w3d(s, 0x941c, fbits(st->depth_near));
    for (i = 0; i < 16; ++i) w3d(s, 0x95a0 + 4 * i, fbits(m[i]));
    /* Spec 5: the model-view's upper three rows (12 words, column-major), then the normal matrix. */
    for (i = 0; i < 12; ++i) w3d(s, 0x95e0 + 4 * i, fbits(st->modelview[(i / 3) * 4 + i % 3]));
    for (i = 0; i < 9; ++i) w3d(s, 0x9610 + 4 * i, fbits(st->normal[i]));
    table(s, light, sizeof light / sizeof light[0]);
    w3d(s, 0x9400, c == SIS315_CLASS_325 ? 0x20u : 0u);
    w3d(s, 0x9404, (c == SIS315_CLASS_325 ? 0x0002a808u : 0x00135008u) & ~(st->cull ? 0x8u : 0u));
    w3d(s, 0x9a00, 0x00004000 | fogmode);
    w3d(s, 0x9a04, 0xfffff000);
    w3d(s, 0x9a54, fbits(fe));
    w3d(s, 0x9a58, fbits(fs));
    w3d(s, 0x9a5c, fbits(fd));
    w3d(s, 0x9aa4, 0x3e4cccce);
    w3d(s, 0x9aa8, 0x3e4cccce);
    w3d(s, 0x9aac, 0x3e4cccce);
}

static const struct sis315_state *identity_state(const struct sis315_target *t, struct sis315_state *st)
{
    static const float id[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    static const float n3[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    memset(st, 0, sizeof *st);
    memcpy(st->matrix, id, sizeof id);
    memcpy(st->modelview, id, sizeof id);
    memcpy(st->normal, n3, sizeof n3);
    st->vp_w = t->width;
    st->vp_h = t->height;
    st->depth_far = 1;
    st->colour_mask = 0xffffffffu;
    return st;
}

int sis315_emit_clear3d(struct sis315_stream *s, const struct sis315_target *t, unsigned x, unsigned y,
                        unsigned w, unsigned h, int clear_depth, float z, int clear_stencil, unsigned value,
                        unsigned smask, uint32_t zs)
{
    struct sis315_state st;
    unsigned c, start, x1, y1;
    uint32_t enable, state;
    if (!target_ok(t) || t->depth_mode != SIS315_Z24S8 || !t->stencil_layout || !w || !h || x >= t->width || y >= t->height ||
        w > t->width - x || h > t->height - y || (!clear_depth && !clear_stencil) || value > 255 ||
        smask > 255 || !(z >= 0 && z <= 1) || !zs_ok(zs))
        return -EINVAL;
    if (!room(s, 0)) return -EINVAL;
    c = t->chip_class;
    start = s->count;
    identity_state(t, &st);
    st.zs_tracked = 1;
    st.zs_word = zs;
    words(t, &st, &enable, &state);
    state_block(s, t, &st, enable, state, 0, 0, t->width - 1u, t->height - 1u);
    /* Spec 7.2: the clear block (pre-transformed quad, depth/stencil writes only). */
    if (c == SIS315_CLASS_330) {
        w3d(s, 0x8a8c, 0x40000000);
        w3d(s, 0x8a84, 0x84060000);
    }
    w3d(s, 0x8b00, 0x00500000);
    /* Round 5 [C:zso_clr, zso_clr0, zso_clrmask]: bit 11 unless both are cleared. */
    w3d(s, 0x8b04, (c == SIS315_CLASS_325 ? 0x00596140u : 0x06006040u) | (clear_depth && clear_stencil ? 0u : 0x800u));
    w3d(s, 0x8b20, 0x0c000000u | (t->colour_bpp == 32 ? 0x00330000u : 0u) | (t->colour_pitch / 4u));
    w3d(s, 0x8b28, t->colour_offset >> 1);
    w3d(s, 0x8b08, zmode(t) | 0x00030000u | (t->depth_pitch / 4u));
    w3d(s, 0x8b14, t->depth_offset >> 2);
    w3d(s, 0x8b24, 0);
    /* Round 5: a stencil-only clear writes the GL write mask over no depth bytes, a depth-only clear
     * the depth bytes alone (whatever the mask); the combined clear writes no 0x8B0C and runs under
     * the shadow word of the state block above [C:zso_clrmask/h_st0, h_zs0, h_z]. */
    if (!(clear_depth && clear_stencil)) w3d(s, 0x8b0c, clear_stencil ? smask << 24 : 0x00ffffffu);
    w3d(s, 0x8b50, 0x07000000u | value << 8 | 0xffu);
    w3d(s, 0x8b54, 0x00222000);
    /* Round 7: the ICD's clip words for its 3D clear name the end of the rectangle, one column
     * and one row past its last pixel, in 0x8B64/0x8B68 and in class 0x800's floats
     * [C:zclip/x_full, x_sc, x_sc_edge, x_sc_neg, x_sc_1; stencil/s_clear; zpop/r_sclear]. The
     * verifier admits that on this quad only (spec 7.2). */
    x1 = x + w;
    y1 = y + h;
    w3d(s, 0x8b64, (y << 13) | y1);
    w3d(s, 0x8b68, (x << 13) | x1);
    if (c == SIS315_CLASS_330) {
        w3d(s, 0x8d68, fbits((float)y));
        w3d(s, 0x8d6c, fbits((float)y1));
        w3d(s, 0x8d70, fbits((float)x));
        w3d(s, 0x8d74, fbits((float)x1));
        w3d(s, 0x8aa8, 0);
    }
    w3d(s, 0x8aac, 0xf);
    w3d(s, 0x8ab0, 0x00006210);
    w3d(s, 0x8ae8, c == SIS315_CLASS_325 ? 0x300000a8u : 0x30000428u);
    w3d(s, 0x8adc, 0x48);
    w3d(s, 0x8ae0, 0x00400000);
    {
        const float px[6] = {(float)(x + w), (float)x, (float)x, (float)(x + w), (float)(x + w), (float)x};
        const float py[6] = {(float)y, (float)y, (float)(y + h), (float)y, (float)(y + h), (float)(y + h)};
        put(s, SIS315_PACKET3D);
        put(s, SIS315_PACKET_LEN | 24u);
        for (unsigned i = 0; i < 6; ++i) {
            put(s, fbits(px[i]));
            put(s, fbits(py[i]));
            put(s, fbits(z));
            put(s, 0);
        }
    }
    end(s, c, enable, state);
    return commit(s, start);
}

/* ---- spec 7.3: the hardware glBitmap (round 7) -------------------------------------------- */

unsigned sis315_bitmap_extent(unsigned n, int is_width)
{
    unsigned p = 1;
    while (p < n && p < 4096u) p <<= 1;
    return is_width && p < 8u ? 8u : p;
}

unsigned sis315_bitmap_pitch(unsigned width) { return 2u * width; }

void sis315_bitmap_row(const uint8_t *bits, unsigned bytes, unsigned tex_w, uint16_t *row)
{
    for (unsigned x = 0; x < tex_w; ++x) {
        unsigned byte = x / 8u;
        row[x] = bits && byte < bytes && (bits[byte] & (0x80u >> (x & 7u))) ? 0xffffu : 0u;
    }
}

/* The ICD quantises the raster colour of its bitmap quad as v * 255 rounded to single precision,
 * then to the nearest integer with ties to even; v = 0.5 (127.5) alone gives 0x7F, which that rule
 * does not explain (the conversion routine was not traced) and CiukiOS copies as observed
 * [C:zbm/bm_qc, 1021 values per class; bm_colour]. (Its vertex colours use another rule, spec 7.3.) */
static unsigned raster_channel(float v)
{
    volatile float x;
    unsigned i;
    double d;
    if (!(v > 0)) return 0;
    if (v >= 1) return 255;
    x = v * 255.0f;
    if (x == 127.5f) return 127;
    i = (unsigned)x;            /* x is in [0, 255): truncation is floor */
    d = (double)x - (double)i;
    return d > 0.5 || (d == 0.5 && (i & 1u)) ? i + 1u : i;
}

uint32_t sis315_raster_colour(const float rgba[4])
{
    return raster_channel(rgba[3]) << 24 | raster_channel(rgba[0]) << 16 | raster_channel(rgba[1]) << 8 |
           raster_channel(rgba[2]);
}

/* Round 8 (spec 7.4): the vertex colour packer of sisgl.dll, 0x6901B39C (A8R8G8B8 from four floats;
 * its sibling 0x6901B300 packs red, green and blue the same way with alpha 0xFF). Per channel the
 * ICD adds a constant on the x87 (fadd) and stores the sum as a float (fstp DWORD), then compares
 * the stored word unsigned: >= 0x40000000 gives 0xFF, <= 0x3F800000 gives 0, otherwise its bits
 * 22..15 [D:0x6901B3A0-0x6901B45B; C:zvc, every entry path, both classes]. The constants are 1.0f
 * (0x6900583C) for red, green and blue and 0x3F7FFFEF (0x69005840) for alpha. The rounding of the
 * sum to single precision is the only rounding, also on the x87 (the sum of two floats is exact in
 * its 64-bit significand whenever it can matter), so a volatile float store reproduces it. */
static unsigned vertex_channel(float v, uint32_t add)
{
    float a;
    volatile float t;
    uint32_t u;
    memcpy(&a, &add, 4);
    t = v + a;
    u = fbits(t);
    if (u >= 0x40000000u) return 0xffu;
    if (u <= 0x3f800000u) return 0;
    return (u >> 15) & 0xffu;
}

uint32_t sis315_vertex_colour(const float rgba[4])
{
    return vertex_channel(rgba[3], 0x3f7fffefu) << 24 | vertex_channel(rgba[0], 0x3f800000u) << 16 |
           vertex_channel(rgba[1], 0x3f800000u) << 8 | vertex_channel(rgba[2], 0x3f800000u);
}

int sis315_emit_bitmap(struct sis315_stream *s, const struct sis315_target *t, const struct sis315_state *st,
                       const struct sis315_bitmap *b)
{
    static const uint32_t format[3] = {0x00006210u, 0x00986210u, 0xba986210u};
    unsigned c, vw, start, x0, y0, x1, y1, tw, th;
    uint32_t enable, state, prim_word, bitmap_enable;
    float px[2], py[2], ss, tt;
    if (!target_ok(t) || !state_ok(t, st) || !b || !b->width || !b->height || b->width > 2048 ||
        b->height > 2048 || (b->offset & 15u) || !isfinite(b->x) || !isfinite(b->y) || !isfinite(b->z) ||
        !isfinite(b->w) || b->w == 0)
        return -EINVAL;
    tw = sis315_bitmap_extent(b->width, 1);
    th = sis315_bitmap_extent(b->height, 0);
    if (b->offset >= t->vram_bytes || (uint64_t)sis315_bitmap_pitch(tw) * th > t->vram_bytes - b->offset)
        return -EINVAL;
    if (!sis315_clip_rect(t, st, &x0, &y0, &x1, &y1)) return 0;
    c = t->chip_class;
    vw = vertex_words(st->textures);
    words(t, st, &enable, &state);
    prim_word = c == SIS315_CLASS_325 ? 0x41b06088u : 0x41b02008u;
    if (st->cull && st->cull_ccw) prim_word |= 0x80000000u;
    /* Spec 7.3 [C:zbm]: texture unit 0 without bit 9, no culling; unit 1 keeps its bit. */
    bitmap_enable = (enable | 0x1400u) & ~(0x0200u | 0x0800u);
    /* The quad in the engine's window coordinates: x minus 0.5, y from the top with the class 0x400
     * viewport's offset (H - 0.5 - 2^-11) [C:zbm/bm_basic, bm_orig, bm_int, bm_600x40]. */
    px[0] = b->x - 0.5f;
    px[1] = px[0] + (float)b->width;
    py[0] = (float)((double)t->height - (double)b->y - 0.5 - 1.0 / 2048.0);
    py[1] = py[0] - (float)b->height;
    ss = (float)b->width / (float)tw;
    tt = (float)b->height / (float)th;

    if (!room(s, 0)) return -EINVAL;
    start = s->count;
    state_block(s, t, st, enable, state, x0, y0, x1, y1);
    if (c == SIS315_CLASS_330) w3d(s, 0x8a84, 0x84060000);
    w3d(s, 0x8ae8, prim_word);
    if (c == SIS315_CLASS_330) w3d(s, 0x8aa8, 0);
    w3d(s, 0x8adc, 0);
    w3d(s, 0x8ae0, vw << 20);
    w3d(s, 0x8aac, (1u << vw) - 1u);
    w3d(s, 0x8ab0, st->textures == 2 && c == SIS315_CLASS_330 ? 0xdc986210u : format[st->textures]);
    w3d(s, 0x8ab4, 0);
    flush(s, c, enable, state);
    /* The bitmap block [C:zbm, zpx_bitmap/w_op, both classes]. */
    w3d(s, 0x8b00, bitmap_enable);
    w3d(s, 0x8b04, state | 0x10000000u);
    w3d(s, 0x8b20, 0x0c000000u | (t->colour_bpp == 32 ? 0x00330000u : 0u) | (t->colour_pitch / 4u));
    w3d(s, 0x8b28, t->colour_offset >> 1);
    w3d(s, 0x8a84, c == SIS315_CLASS_325 ? 0x04000000u : 0x84060000u);
    w3d(s, 0x8ba0, 0x62030000u | (c == SIS315_CLASS_325 ? 0x4u : 0x1u));
    w3d(s, 0x8ba4, 0);
    w3d(s, 0x8ba8, (c == SIS315_CLASS_330 ? 0x01000000u : 0u) | tw << 12 | th);
    w3d(s, 0x8aac, 0x7f);
    w3d(s, 0x8ab0, 0x09863210);
    w3d(s, 0x8ae8, c == SIS315_CLASS_325 ? 0x300000a8u : 0x30000428u);
    w3d(s, 0x8adc, 0);
    w3d(s, 0x8ae0, 0x00700000);
    w3d(s, 0x8bb4, 0);
    w3d(s, 0x8bb8, b->offset);
    w3d(s, 0x8be8, ((log2u(sis315_bitmap_pitch(tw)) << 9) | 1u) << 16);
    w3d(s, 0x8bac, 0x80808080);
    w3d(s, 0x8bb0, 0);
    put(s, SIS315_PACKET3D);
    put(s, SIS315_PACKET_LEN | 42u);
    {
        /* (left, bottom), (left, top), (right, top), (left, bottom), (right, top), (right, bottom);
         * t = 0 is the bitmap's first row, at the bottom. */
        static const uint8_t corner[6][2] = {{0, 0}, {0, 1}, {1, 1}, {0, 0}, {1, 1}, {1, 0}};
        for (unsigned i = 0; i < 6; ++i) {
            put(s, fbits(px[corner[i][0]]));
            put(s, fbits(py[corner[i][1]]));
            put(s, fbits(b->z));
            put(s, fbits(1.0f / b->w));
            put(s, b->argb);
            put(s, fbits(corner[i][0] ? ss : 0.0f));
            put(s, fbits(corner[i][1] ? tt : 0.0f));
        }
    }
    end(s, c, enable, state);
    /* The draw's words again and unit 0 as the state left it [C:zbm/bm_tex, bm_mip, bm_mt; zpx_bitmap]. */
    w3d(s, 0x8b00, enable);
    w3d(s, 0x8b04, state);
    w3d(s, 0x8a84, c == SIS315_CLASS_325 ? 0x04000000u : 0x84060000u);
    if (st->textures) {
        const struct sis315_texture *x = &st->tex[0];
        unsigned levels = x->mip ? x->levels : 1u;
        uint32_t p0 = (log2u(sis315_texture_pitch(x->format, x->width)) << 9) | 1u, p1 = 0;
        if (levels > 1)
            p1 = (log2u(sis315_texture_pitch(x->format, x->width > 1 ? x->width / 2 : 1)) << 9) | 1u;
        w3d(s, 0x8ba0, texformat(c, x, 0, st->textures));
        w3d(s, 0x8ba4, texfilter(x));
        w3d(s, 0x8ba8, (c == SIS315_CLASS_330 ? 0x01000000u : 0u) | (x->width << 12) | x->height);
        w3d(s, 0x8bb4, x->fresh ? 0xffffffffu : 0u);
        w3d(s, 0x8bb8, x->offset[0]);
        w3d(s, 0x8be8, p0 << 16 | p1);
    } else {
        w3d(s, 0x8ba0, 0xffffffffu);
        w3d(s, 0x8ba4, 0xffffffffu);
        w3d(s, 0x8ba8, 0xffffffffu);
        w3d(s, 0x8bb4, 0xffffffffu);
    }
    return commit(s, start);
}

int sis315_emit_draw(struct sis315_stream *s, const struct sis315_target *t,
                     const struct sis315_state *st, enum sis315_prim prim,
                     const struct sis315_vertex *v, unsigned count)
{
    static const uint32_t format[3] = {0x00006210u, 0x00986210u, 0xba986210u};
    unsigned c, per, vw, start, x0, y0, x1, y1, i;
    uint32_t enable, state, prim_word;
    if (!target_ok(t) || !state_ok(t, st) || !v || !count ||
        (prim != SIS315_POINTS && prim != SIS315_LINES && prim != SIS315_TRIANGLES))
        return -EINVAL;
    c = t->chip_class;
    per = prim == SIS315_TRIANGLES ? 3u : prim == SIS315_LINES ? 2u : 1u;
    vw = vertex_words(st->textures);
    if (count % per || count > SIS315_MAX_PACKET_WORDS / vw) return -EINVAL;
    for (i = 0; i < count; ++i) {
        if (!isfinite(v[i].x) || !isfinite(v[i].y) || !isfinite(v[i].z)) return -EINVAL;
        for (unsigned u = 0; u < st->textures; ++u)
            if (!isfinite(v[i].s[u]) || !isfinite(v[i].t[u])) return -EINVAL;
    }
    if (!sis315_clip_rect(t, st, &x0, &y0, &x1, &y1)) return 0; /* nothing visible: no records */

    words(t, st, &enable, &state);
    if (c == SIS315_CLASS_325)
        prim_word = prim == SIS315_TRIANGLES ? 0x41b06088u : prim == SIS315_LINES ? 0x41b060a4u : 0x11b060a0u;
    else
        prim_word = prim == SIS315_TRIANGLES ? 0x41b02008u : prim == SIS315_LINES ? 0x41b02024u : 0x11b02020u;
    if (prim == SIS315_TRIANGLES && st->cull && st->cull_ccw) prim_word |= 0x80000000u; /* spec 4 */

    if (!room(s, 0)) return -EINVAL;
    start = s->count;
    state_block(s, t, st, enable, state, x0, y0, x1, y1);
    if (c == SIS315_CLASS_330) w3d(s, 0x8a84, 0x84060000);
    w3d(s, 0x8ae8, prim_word);
    if (c == SIS315_CLASS_330) w3d(s, 0x8aa8, 0);
    w3d(s, 0x8adc, 0);
    w3d(s, 0x8ae0, vw << 20);
    w3d(s, 0x8aac, (1u << vw) - 1u);
    w3d(s, 0x8ab0, st->textures == 2 && c == SIS315_CLASS_330 ? 0xdc986210u : format[st->textures]);
    w3d(s, 0x8ab4, 0);
    flush(s, c, enable, state);
    put(s, SIS315_PACKET3D);
    put(s, SIS315_PACKET_LEN | (count * vw));
    for (i = 0; i < count; ++i) {
        put(s, fbits(v[i].x));
        put(s, fbits(v[i].y));
        put(s, fbits(v[i].z));
        put(s, v[i].argb);
        for (unsigned u = 0; u < st->textures; ++u) {
            put(s, fbits(v[i].s[u]));
            put(s, fbits(v[i].t[u]));
        }
    }
    end(s, c, enable, state);
    return commit(s, start);
}
