/* SPDX-License-Identifier: MIT
 * CiukiOS addition (fx-sis315 round 2): SiS 315/330 command encoder. Every register, value and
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
           surface_ok(t->colour_offset, t->colour_pitch, t->height, t->colour_bpp, t->width,
                      t->vram_bytes) &&
           surface_ok(t->depth_offset, t->depth_pitch, t->height, t->depth_bpp, t->width,
                      t->vram_bytes);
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
        w > t->width - x || h > t->height - y)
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

static int state_ok(const struct sis315_target *t, const struct sis315_state *st)
{
    if (!st || !st->vp_w || !st->vp_h || st->vp_w > 4096 || st->vp_h > 4096 ||
        st->vp_x < -4096 || st->vp_x > 4096 || st->vp_y < -4096 || st->vp_y > 4096 ||
        st->depth_func > 7 || st->alpha_func > 7 || st->alpha_ref > 255 ||
        st->blend_src > 10 || st->blend_dst > 10 ||
        !(st->depth_near >= 0 && st->depth_near <= 1 && st->depth_far >= 0 && st->depth_far <= 1))
        return 0;
    for (unsigned i = 0; i < 16; ++i)
        if (!isfinite(st->matrix[i])) return 0;
    if (st->textured) {
        const struct sis315_texture *x = &st->tex;
        unsigned bpp = x->format == SIS315_TEX_ARGB8888 ? 4u : 2u;
        if ((x->format != SIS315_TEX_ARGB8888 && x->format != SIS315_TEX_RGB565) ||
            !x->width || !x->height || (x->width & (x->width - 1u)) ||
            (x->height & (x->height - 1u)) || x->width > 2048 || x->height > 2048 ||
            x->width * bpp < 64 || x->clamp_s != x->clamp_t || x->linear > 1 ||
            (x->offset & 63u) || x->offset >= t->vram_bytes ||
            (uint64_t)x->width * bpp * x->height > t->vram_bytes - x->offset ||
            (x->env != SIS315_ENV_MODULATE && x->env != SIS315_ENV_REPLACE &&
             x->env != SIS315_ENV_DECAL) ||
            (x->alpha != SIS315_ALPHA_FRAGMENT && x->alpha != SIS315_ALPHA_MODULATE &&
             x->alpha != SIS315_ALPHA_TEXTURE) ||
            /* R5G6B5 has no alpha; only its captured combination (MODULATE, fragment alpha). */
            (x->format == SIS315_TEX_RGB565 &&
             (x->env != SIS315_ENV_MODULATE || x->alpha != SIS315_ALPHA_FRAGMENT)))
            return 0;
    }
    (void)t;
    return 1;
}

int sis315_emit_draw(struct sis315_stream *s, const struct sis315_target *t,
                     const struct sis315_state *st, enum sis315_prim prim,
                     const struct sis315_vertex *v, unsigned count)
{
    static const float s325[16] = {.5f, 0, 0, 0, 0, .5f, 0, 0, 0, 0, .5f, 0, .5f, .5f, .5f, 1};
    static const float s330[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, .5f, 0, 0, 0, .5f, 1};
    static const struct reg light[] = {
        {0x9a10, 0x434c0000}, {0x9a14, 0x434c0000}, {0x9a18, 0x434c0000}, {0x9a1c, 0x000000ff},
        {0x9a20, 0x424c0000}, {0x9a24, 0x424c0000}, {0x9a28, 0x424c0000}, {0x9a2c, 0x000000ff},
        {0x9a30, 0}, {0x9a34, 0}, {0x9a38, 0}, {0x9a3c, 0x000000ff},
        {0x9a40, 0}, {0x9a44, 0}, {0x9a48, 0}, {0x9a4c, 0x000000ff}, {0x9a50, 0},
    };
    unsigned c, per, vw, start, x0, y0, x1, y1, i;
    uint32_t enable, state, zc, cc, prim_word;
    float m[16], sx, ox, sy, oy;
    if (!target_ok(t) || !state_ok(t, st) || !v || !count ||
        (prim != SIS315_POINTS && prim != SIS315_LINES && prim != SIS315_TRIANGLES))
        return -EINVAL;
    c = t->chip_class;
    per = prim == SIS315_TRIANGLES ? 3u : prim == SIS315_LINES ? 2u : 1u;
    vw = st->textured ? 6u : 4u;
    if (count % per || count > SIS315_MAX_PACKET_WORDS / vw) return -EINVAL;
    for (i = 0; i < count; ++i)
        if (!isfinite(v[i].x) || !isfinite(v[i].y) || !isfinite(v[i].z) ||
            (st->textured && (!isfinite(v[i].s) || !isfinite(v[i].t))))
            return -EINVAL;
    if (!sis315_clip_rect(t, st, &x0, &y0, &x1, &y1)) return 0; /* nothing visible: no records */

    enable = c == SIS315_CLASS_325 ? 0x000000a0u : 0x20210084u;
    if (st->blend) enable |= 0x2u;
    if (st->textured) enable |= 0x1600u;
    if (st->alpha_test) enable |= 0x20000u;
    if (st->depth_test) enable |= 0x80000u | (st->depth_write ? 0x100000u : 0u);
    state = c == SIS315_CLASS_325 ? 0x02592140u : 0x06802040u;
    if (st->textured) state |= 0x20000u;
    if (st->colour_mask != 0xffffffffu) state |= 0x4000u;
    zc = 0xf0000000u | (t->depth_bpp == 32 ? 0x00800000u : 0u) |
         ((st->depth_test ? st->depth_func : 3u) << 16) | (t->depth_pitch / 4u);
    cc = 0x0c000000u | (t->colour_bpp == 32 ? 0x00330000u : 0u) | (t->colour_pitch / 4u);
    if (c == SIS315_CLASS_325)
        prim_word = prim == SIS315_TRIANGLES ? 0x41b06088u : prim == SIS315_LINES ? 0x41b060a4u : 0x11b060a0u;
    else
        prim_word = prim == SIS315_TRIANGLES ? 0x41b02008u : prim == SIS315_LINES ? 0x41b02024u : 0x11b02020u;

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

    if (!room(s, 0)) return -EINVAL;
    start = s->count;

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
    w3d(s, 0x8b0c, 0xffffffff);
    w3d(s, 0x8b14, t->depth_offset >> 2);
    w3d(s, 0x8b0c, 0xffffffff);
    w3d(s, 0x8b18, st->alpha_test ? (st->alpha_func << 24) | (st->alpha_ref << 16) : 0x07000000u);
    w3d(s, 0x8b20, cc);
    w3d(s, 0x8b24, st->colour_mask);
    w3d(s, 0x8b28, t->colour_offset >> 1);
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
    if (st->textured) {
        const struct sis315_texture *x = &st->tex;
        int rgba = x->format == SIS315_TEX_ARGB8888;
        w3d(s, 0x8ba0, (rgba ? 0x73000000u : 0x60000000u) | (x->clamp_s ? 0x00300000u : 0x00030000u) |
                       (c == SIS315_CLASS_325 ? 0x0004u : 0x0001u));
        w3d(s, 0x8ba4, x->linear ? 0x00048000u : 0u);
        w3d(s, 0x8ba8, (c == SIS315_CLASS_330 ? 0x01000000u : 0u) | (x->width << 12) | x->height);
        w3d(s, 0x8bb4, 0);
        w3d(s, 0x8bb8, x->offset);
        w3d(s, 0x8be8, 0x0c010000);
        if (c == SIS315_CLASS_325) {
            static const uint32_t colour[3] = {0x50560500, 0x60510500, 0x61469401};
            static const uint32_t alpha[3] = {0x50c43000, 0x50d83000, 0x60c43000};
            w3d(s, 0x8d30, 0);
            w3d(s, 0x8d34, colour[x->env]);
            w3d(s, 0x8d44, alpha[x->alpha]);
        } else {
            static const uint32_t colour[3][2] = {
                {0x00002101, 0x0a068080}, {0x01002101, 0x0c008080}, {0x01006101, 0x0ae686a6}};
            static const uint32_t alpha[3][2] = {
                {0x01002101, 0x0a008080}, {0x00002101, 0x0a068080}, {0x01002101, 0x0c008080}};
            for (i = 0; i < 8; ++i) w3d(s, 0x8d90 + 4 * i, 0);
            w3d(s, 0x8db0, colour[x->env][0]);
            w3d(s, 0x8db4, colour[x->env][1]);
            w3d(s, 0x8df0, alpha[x->alpha][0]);
            w3d(s, 0x8df4, alpha[x->alpha][1]);
            w3d(s, 0x8db8, 0);
            w3d(s, 0x8dbc, 0x00008080);
            w3d(s, 0x8df8, 0);
            w3d(s, 0x8dfc, 0x00008080);
        }
    } else if (c == SIS315_CLASS_325) {
        w3d(s, 0x8d30, 0);
        w3d(s, 0x8d34, 0x60510500);
        w3d(s, 0x8d44, 0x18c6a000);
    } else {
        for (i = 0; i < 8; ++i) w3d(s, 0x8d90 + 4 * i, 0);
    }
    w3d(s, 0x9408, fbits(sx));
    w3d(s, 0x940c, fbits(ox));
    w3d(s, 0x9410, fbits(sy));
    w3d(s, 0x9414, fbits(oy));
    w3d(s, 0x9418, fbits(st->depth_far - st->depth_near));
    w3d(s, 0x941c, fbits(st->depth_near));
    for (i = 0; i < 16; ++i) w3d(s, 0x95a0 + 4 * i, fbits(m[i]));
    for (i = 0; i < 21; ++i) w3d(s, 0x95e0 + 4 * i, i % 4 == 0 ? 0x3f800000u : 0u);
    table(s, light, sizeof light / sizeof light[0]);
    w3d(s, 0x9400, c == SIS315_CLASS_325 ? 0x20u : 0u);
    w3d(s, 0x9404, c == SIS315_CLASS_325 ? 0x0002a808u : 0x00135008u);
    w3d(s, 0x9a00, 0x00004000);
    w3d(s, 0x9a04, 0xfffff000);
    w3d(s, 0x9a54, 0);
    w3d(s, 0x9a58, 0);
    w3d(s, 0x9a5c, 0);
    w3d(s, 0x9aa4, 0x3e4cccce);
    w3d(s, 0x9aa8, 0x3e4cccce);
    w3d(s, 0x9aac, 0x3e4cccce);
    if (c == SIS315_CLASS_330) w3d(s, 0x8a84, 0x84060000);
    w3d(s, 0x8ae8, prim_word);
    if (c == SIS315_CLASS_330) w3d(s, 0x8aa8, 0);
    w3d(s, 0x8adc, 0);
    w3d(s, 0x8ae0, vw << 20);
    w3d(s, 0x8aac, st->textured ? 0x3fu : 0xfu);
    w3d(s, 0x8ab0, st->textured ? 0x00986210u : 0x00006210u);
    w3d(s, 0x8ab4, 0);
    flush(s, c, enable, state);
    put(s, SIS315_PACKET3D);
    put(s, SIS315_PACKET_LEN | (count * vw));
    for (i = 0; i < count; ++i) {
        put(s, fbits(v[i].x));
        put(s, fbits(v[i].y));
        put(s, fbits(v[i].z));
        put(s, v[i].argb);
        if (st->textured) {
            put(s, fbits(v[i].s));
            put(s, fbits(v[i].t));
        }
    }
    end(s, c, enable, state);
    return commit(s, start);
}
