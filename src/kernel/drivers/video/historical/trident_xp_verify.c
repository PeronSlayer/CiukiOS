/* SPDX-License-Identifier: MIT
 * CiukiOS addition (fx-tridentxp round 2). Independent of the client
 * encoder (sdk/mesa-historical/trident_xp.c) and free of FP. Every field is
 * the one the record grammar of docs/design/trident-blade-3d-commands.md
 * fixes; everything else (texture unit, stipple, 2D engine, partial
 * vertices/strips, DMA engine registers) is refused. Round 3 admits the
 * vendor's one-pixel lines and points and per-vertex fog (C:lines, C:points,
 * C:fog, C:fog2, C:fogexp2). */
#include "trident_xp_verify.h"
#include <ciuki/abi.h>

#define TAG(reg) (0x7f88000fu | (((uint32_t)(reg) - 0x2000u) >> 2) << 4)
#define EN_BASE  0x028400c0u
#define EN_ZTEST (1u << 20)
#define EN_ZMASK (1u << 19)
#define EN_ATEST (1u << 15)
#define EN_BLEND (1u << 1)
#define EN_FOG   (1u << 2)
#define EN_LSTIP (1u << 11)   /* round 4: line stipple (C:linestipple) */
#define EN_PSTIP (1u << 12)   /* round 4: polygon stipple (C:stipple, pstip:) */
#define STRIP_MAX 256u        /* = GPUHIST_TRIDENT_XP_STRIP_MAX of the builder */

static int owned(const struct gpuhist_trident_binding *b, const struct gpuhist_trident_surface *s)
{
    return s->owner == b->owner && s->generation == b->generation &&
        (s->cpp == 2 || s->cpp == 4) && s->pitch % s->cpp == 0 && !(s->pitch & 15) &&
        s->pitch <= 8192 && s->pitch / s->cpp >= b->width && s->bytes &&
        (uint64_t)s->pitch * b->height <= s->bytes && !(s->offset & 15) && s->offset < 0x800000 &&
        b->framebuffer_bytes > 4096 && s->offset <= b->framebuffer_bytes - 4096 &&
        s->bytes <= b->framebuffer_bytes - 4096 - s->offset;
}

static int disjoint(const struct gpuhist_trident_surface *a, const struct gpuhist_trident_surface *c)
{
    return !a->bytes || !c->bytes || (uint64_t)a->offset + a->bytes <= c->offset ||
        (uint64_t)c->offset + c->bytes <= a->offset;
}

static int binding(const struct gpuhist_trident_binding *b)
{
    if (!b || !b->owner || !b->generation) return -EINVAL;
    if (!gpuhist_trident_xp_engine(b->device)) return -EOPNOTSUPP;
    if (!b->width || !b->height || b->width > 2047 || b->height > 2047 ||
        b->x1 >= b->x2 || b->y1 >= b->y2 || b->x2 > b->width || b->y2 > b->height ||
        !owned(b, &b->colour)) return -EINVAL;
    if (b->back.bytes && (!owned(b, &b->back) || b->back.cpp != b->colour.cpp ||
                          b->back.pitch != b->colour.pitch || !disjoint(&b->back, &b->colour)))
        return -EINVAL;
    if (b->depth.bytes && (!owned(b, &b->depth) || !disjoint(&b->depth, &b->colour) ||
                           !disjoint(&b->depth, &b->back)))
        return -EINVAL;
    return 0;
}

/* Nonnegative finite binary32 bound in eighths (bit order = numeric order). */
static uint32_t bound(unsigned eighths)
{
    unsigned bit = 0;
    for (unsigned n = eighths; n >>= 1;) ++bit;
    return ((bit + 124u) << 23) | ((eighths << (23u - bit)) & 0x7fffffu);
}

static int value_in(uint32_t bits, uint32_t limit)
{
    if (bits == 0x80000000u) bits = 0;   /* IEEE -0 */
    return bits <= limit;                /* refuses sign, NaN and Inf too */
}

static int factor(uint32_t code, int source)
{
    switch (code) {
    case 0x0000: case 0x4100: case 0x0820: case 0x4920: case 0x0c40: case 0x4d40: return 1;
    case 0x0420: case 0x4520: return !source;            /* SRC_COLOR family */
    case 0x1040: case 0x5140: case 0x1500: return source; /* DST_COLOR family, SATURATE */
    default: return 0;
    }
}

static int reg(const uint32_t *w, uint32_t r) { return w[0] == TAG(r); }

/* fx-tridentxp round 4: the polygon-stipple table (C:stipple, pstip:): table 3 from entry 0, 32 entries. The
 * entries are a mask with no addressing side effect. */
static int xp_stipple_table(const uint32_t *w, unsigned left)
{
    if (left < 66 || w[1] != 0x00030000u) return -EINVAL;
    for (unsigned k = 0; k < 32; ++k)
        if (!reg(w + 2 + 2 * k, 0x2cc0)) return -EINVAL;
    return 66;
}

/* fx-tridentxp round 4: the 2D solid fill of glClear (C:clear, C:cleardepth, clearsc:; X.Org xp_xaa.c). The 2D
 * engine does not clip here, so the rectangle must lie inside the binding's clip, on an owned 16- or 32-bit
 * colour, back or Z surface. */
static int xp_fill_record(const struct gpuhist_trident_binding *b, const uint32_t *w, unsigned left)
{
    if (left < 22) return -EINVAL;
    const struct gpuhist_trident_surface *cand[3] = {&b->colour, &b->back, &b->depth}, *s = 0;
    for (unsigned i = 0; i < 3 && !s; ++i)
        if (cand[i]->bytes && owned(b, cand[i]) && cand[i]->pitch < 16384u && cand[i]->offset < 0x400000u &&
            w[1] == (cand[i]->pitch << 18 | cand[i]->offset >> 4)) s = cand[i];
    if (!s) return -EINVAL;
    const uint32_t cmd = s->cpp == 4 ? 0xf0010202u : 0xf0010102u;
    const unsigned x = w[3] >> 16, y = w[3] & 0xffffu, wd = w[5] >> 16, h = w[5] & 0xffffu;
    if (!reg(w + 2, 0x2138) || !reg(w + 4, 0x2140) || !reg(w + 6, 0x2128) || w[7] != 0x00004000u ||
        !reg(w + 8, 0x215c) || w[9] != 0xffffffffu || !reg(w + 10, 0x2158) ||
        !reg(w + 12, 0x2124) || w[13] != cmd ||
        !reg(w + 14, 0x2140) || w[15] != 0x00010001u || !reg(w + 16, 0x2124) || w[17] != cmd ||
        !reg(w + 18, 0x2140) || w[19] != 0x00010001u || !reg(w + 20, 0x2124) || w[21] != cmd)
        return -EINVAL;
    if (s->cpp == 2 && (w[11] >> 16) && (w[11] >> 16) != (w[11] & 0xffffu)) return -EINVAL;
    if (!wd || !h || x < b->x1 || y < b->y1 || x >= b->x2 || y >= b->y2 || wd > b->x2 - x || h > b->y2 - y)
        return -EINVAL;
    return 22;
}

int gpuhist_trident_xp_record_words(const struct gpuhist_trident_binding *b,
                                    const uint32_t *w, unsigned left)
{
    int e = binding(b);
    if (e) return e;
    if (!w || left < 2) return -EINVAL;
    if (reg(w, 0x2cbc)) return xp_stipple_table(w, left);
    if (reg(w, 0x2150)) return xp_fill_record(b, w, left);
    if (left < 14) return -EINVAL;
    const struct gpuhist_trident_surface *s = &b->colour;
    if (b->back.bytes && w[1] == b->back.offset) s = &b->back;
    const uint32_t mask = s->cpp == 4 ? 0xffffffffu : 0x00f8fcf8u;
    if (!reg(w, 0x2c50) || w[1] != s->offset ||
        !reg(w + 2, 0x2c54) || w[3] != (0x0c000000u | (s->cpp == 4 ? 0x330000u : 0x110000u) | s->pitch) ||
        !reg(w + 4, 0x2c80) || w[5] != (0x20008000u | b->y1 << 16 | b->y2) ||
        !reg(w + 6, 0x2c84) || w[7] != (b->x1 << 16 | b->x2) ||
        !reg(w + 8, 0x2c94) || w[9] != mask || !reg(w + 10, 0x2c04))
        return -EINVAL;
    const uint32_t en = w[11];
    if ((en & ~(EN_ZTEST | EN_ZMASK | EN_ATEST | EN_BLEND | EN_FOG | EN_LSTIP | EN_PSTIP)) != EN_BASE ||
        ((en & EN_ZMASK) && !(en & EN_ZTEST)) || ((en & EN_LSTIP) && (en & EN_PSTIP))) return -EINVAL;
    const unsigned z = !!(en & EN_ZTEST);
    unsigned at = 12;
    if (z) {
        const struct gpuhist_trident_surface *d = &b->depth;
        if (!d->bytes || left < at + 4 || !reg(w + at, 0x2c24) || w[at + 1] != d->offset ||
            !reg(w + at + 2, 0x2c28) ||
            (w[at + 3] & 0x1fffffffu) != ((d->cpp == 4 ? 0x20000u : 0) | d->pitch))
            return -EINVAL;
        at += 4;
    }
    if (en & EN_ATEST) {
        if (left < at + 2 || !reg(w + at, 0x2c34) || (w[at + 1] & 0x1f00ffffu)) return -EINVAL;
        at += 2;
    }
    if (en & EN_BLEND) {
        if (left < at + 2 || !reg(w + at, 0x2c3c) ||
            !factor(w[at + 1] >> 16, 1) || !factor(w[at + 1] & 0xffffu, 0)) return -EINVAL;
        at += 2;
    }
    const unsigned fog = !!(en & EN_FOG);
    if (fog) {
        /* colour, start, linear scale: plain values with no addressing side effect; start and scale must be
         * finite (exponent field not all ones) as the vendor's floats are */
        if (left < at + 6 || !reg(w + at, 0x2c0c) || !reg(w + at + 2, 0x2c10) || !reg(w + at + 4, 0x2c14) ||
            (w[at + 3] & 0x7f800000u) == 0x7f800000u || (w[at + 5] & 0x7f800000u) == 0x7f800000u)
            return -EINVAL;
        at += 6;
    }
    const unsigned lstip = !!(en & EN_LSTIP);
    if (lstip) {
        /* round 4: pattern << 16 | factor 1..256 (line:..:3:a5c3 -> 0xa5c30003) */
        if (left < at + 2 || !reg(w + at, 0x2c8c) || !(w[at + 1] & 0xffffu) || (w[at + 1] & 0xffffu) > 256)
            return -EINVAL;
        at += 2;
    }
    const unsigned per = 3 + z + fog;
    if (left < at + 2) return -EINVAL;
    const uint32_t format = 0xffc32000u | (z ? 0x8000u : 0) | (fog ? 0x1000u : 0);
    unsigned vertices;
    if (w[at] == (format | 0x20u) && w[at + 1] == 0xffe08081u && !lstip) vertices = 3;   /* triangle */
    else if (w[at] == (format | 0x10u) && !(en & EN_PSTIP) &&
             (w[at + 1] == 0xffe88081u || (lstip && w[at + 1] == 0xfff88081u))) vertices = 2;   /* line */
    else if (w[at] == format && w[at + 1] == 0xffe08081u && !lstip && !(en & EN_PSTIP)) vertices = 1;  /* point */
    else return -EINVAL;
    if (left < at + 2 + vertices * per) return -EINVAL;
    at += 2;
    const uint32_t xmax = bound(b->width * 8), ymax = bound(b->height * 8);
    for (unsigned i = 0; i < vertices; ++i, at += per) {
        if (!value_in(w[at], xmax) || !value_in(w[at + 1], ymax) ||
            (z && !value_in(w[at + 2], 0x3f800000u)) ||
            (fog && (w[at + per - 1] & 0x00ffffffu))) return -EINVAL;   /* fog factor only, no specular */
    }
    /* round 4: strip/fan continuations after a triangle (stripn:, fann:), each one draw word and one vertex */
    for (unsigned k = 3; vertices == 3 && k < STRIP_MAX && left > at &&
                         (w[at] == 0xffe07081u || w[at] == 0xffe03881u); ++k) {
        if (left < at + 1 + per) return -EINVAL;
        const uint32_t *q = w + at + 1;
        if (!value_in(q[0], xmax) || !value_in(q[1], ymax) || (z && !value_in(q[2], 0x3f800000u)) ||
            (fog && (q[per - 1] & 0x00ffffffu))) return -EINVAL;
        at += 1 + per;
    }
    return (int)at;
}

int gpuhist_trident_xp_verify(const struct gpuhist_trident_binding *b,
                              const uint32_t *words, unsigned count)
{
    int e = binding(b);
    if (e) return e;
    if (!words || !count || count > GPUHIST_TRIDENT_XP_MAX_WORDS) return -EINVAL;
    for (unsigned at = 0; at < count;) {
        int n = gpuhist_trident_xp_record_words(b, words + at, count - at);
        if (n < 0) return n;
        at += (unsigned)n;
    }
    return 0;
}
