/* SPDX-License-Identifier: MIT
 * CiukiOS D5 addition. Sources/limits: gpu-historical-ports.md, Round 12.
 * This decoder is independent of the client encoder and uses no FP. */
#include "trident_verify.h"
#include <ciuki/abi.h>

static int surface(const struct gpuhist_trident_binding *b,
                   const struct gpuhist_trident_surface *s)
{
    return s->owner == b->owner && s->generation == b->generation &&
        (s->cpp == 2 || s->cpp == 4) && s->pitch % s->cpp == 0 &&
        s->pitch / s->cpp >= b->width && s->bytes &&
        (uint64_t)s->pitch * b->height <= s->bytes &&
        /* Original native back/depth layout and the physical cursor keep
         * the last page reserved, independently of this descriptor. */
        b->framebuffer_bytes > 4096 &&
        s->offset <= b->framebuffer_bytes - 4096 &&
        s->bytes <= b->framebuffer_bytes - 4096 - s->offset;
}

/* For nonnegative finite IEEE binary32, bit order is numeric order. Build
 * the exact bound in eighths; all accepted dimensions fit in 15 bits. */
static uint32_t float_bound(unsigned eighths)
{
    if (!eighths) return 0;
    unsigned bit = 0;
    for (unsigned n = eighths; n >>= 1;) ++bit;
    return ((bit + 124u) << 23) | ((eighths << (23u - bit)) & 0x7fffffu);
}

static int coordinate(uint32_t bits, unsigned eighths, int64_t *fixed)
{
    if (bits == 0x80000000u) bits = 0; /* IEEE -0 is a valid zero coordinate. */
    if (bits > float_bound(eighths)) return -EINVAL; /* sign, NaN, Inf too */
    unsigned exponent = bits >> 23;
    if (!exponent) { *fixed = 0; return 0; } /* subnormals round down */
    uint32_t mantissa = (bits & 0x7fffffu) | 0x800000u;
    /* floor(x * 65536); exponent <= 138 from the coordinate bound. */
    unsigned shift = 134u - exponent;
    *fixed = exponent > 134 ? (int64_t)mantissa << (exponent - 134u) :
             shift >= 32 ? 0 : mantissa >> shift;
    return 0;
}

static int vertices(const struct gpuhist_trident_binding *b,
                    const struct gpuhist_trident_pair *p, unsigned xp)
{
    int64_t x[3], y[3];
    for (unsigned i = 0; i < 3; ++i) {
        const struct gpuhist_trident_pair *v = p + (xp ? 11 + i * 4 : 6 + i * 3);
        if (coordinate(v[xp ? 0 : 1].value, b->width * 8, &x[i]) ||
            coordinate(v[xp ? 1 : 2].value, b->height * 8 + 1, &y[i]))
            return -EINVAL;
        if (xp && v[2].value != 0x80000000u && v[2].value > 0x3f800000u)
            return -EINVAL; /* Z in [0,1], including IEEE -0 */
    }
    return 0;
}

static int pair(const struct gpuhist_trident_pair *p, uint32_t reg, uint32_t value)
{
    return p->reg == reg && p->value == value && p->width == 32;
}

/* ---- Blade engine (VT8601A rev.1.82 pp.115-133, with the encodings of
 * Trident's Blade 3D ICD where the two differ; docs/design/
 * trident-blade-3d-commands.md) command records ------------------------------
 * One record = destination/clip/command, optional Z, alpha and texture state
 * blocks selected by the command word, the setup-engine attribute and type
 * words, then three vertices in the documented order RGBA, W, UV, Z, XY.
 * Everything not listed here is refused: specular/fog/dither, tiling,
 * palettes, compressed and system-memory textures, texture windows, Z bias,
 * culling, line style, partial vertices, and every environment register
 * that is not a field of the owner's bindings. */
/* Opcode 0101 (polygon) as the vendor ICD issues it; the manual's 1110 is the
 * blit opcode of X.Org blade_xaa.c. Opaque source, surface 0, clipping. */
#define I1_CMD_BASE  0x50080001u
#define I1_CMD_Z     (1u << 26)
#define I1_CMD_ATEST (1u << 25)
#define I1_CMD_TEX   (1u << 24)
#define I1_CMD_BLEND (1u << 23)

static unsigned i1_texel_bytes(unsigned depth) { return depth == 7 ? 4 : 2; }

static int i1_zsurface(const struct gpuhist_trident_binding *b)
{
    const struct gpuhist_trident_surface *z = &b->depth;
    if (!surface(b, z) || (z->cpp != 2 && z->cpp != 4) || (z->pitch / z->cpp & 7) ||
        z->pitch / z->cpp > 4088 || (z->offset & 7) || z->offset >= 0x800000)
        return -EINVAL;
    const struct gpuhist_trident_surface *c = &b->colour;
    if ((uint64_t)c->offset < (uint64_t)z->offset + z->bytes &&
        (uint64_t)z->offset < (uint64_t)c->offset + c->bytes) return -EINVAL;
    if (b->back.bytes && (uint64_t)b->back.offset < (uint64_t)z->offset + z->bytes &&
        (uint64_t)z->offset < (uint64_t)b->back.offset + b->back.bytes) return -EINVAL;
    return 0;
}

static int i1_tsurface(const struct gpuhist_trident_binding *b)
{
    const struct gpuhist_trident_surface *t = &b->texture;
    if (t->owner != b->owner || t->generation != b->generation || !t->bytes ||
        (t->offset & 7) || b->framebuffer_bytes <= 4096 ||
        t->offset > b->framebuffer_bytes - 4096 ||
        t->bytes > b->framebuffer_bytes - 4096 - t->offset) return -EINVAL;
    const struct gpuhist_trident_surface *o[3] = {&b->colour, &b->depth, &b->back};
    for (unsigned i = 0; i < 3; ++i)
        if (o[i]->bytes && (uint64_t)t->offset < (uint64_t)o[i]->offset + o[i]->bytes &&
            (uint64_t)o[i]->offset < (uint64_t)t->offset + t->bytes) return -EINVAL;
    return 0;
}

/* Signed IEEE binary32 to floor(x*65536) with |x| < 32768, no FP. */
static int i1_fixed(uint32_t bits, int64_t *out)
{
    unsigned sign = bits >> 31, exponent = (bits >> 23) & 255, mantissa = bits & 0x7fffffu;
    if (exponent == 255 || exponent > 127 + 14) return -EINVAL; /* NaN, Inf, >= 32768 */
    int64_t magnitude = 0;
    if (exponent) {
        mantissa |= 0x800000u;
        int shift = 134 - (int)exponent; /* value * 65536 = mantissa * 2^(exponent-134) */
        magnitude = shift > 0 ? (shift >= 32 ? 0 : mantissa >> shift)
                              : (int64_t)mantissa << -shift;
    }
    *out = sign ? -magnitude : magnitude;
    return 0;
}

static int i1_texture_block(const struct gpuhist_trident_binding *b,
                            const struct gpuhist_trident_pair *p, unsigned left,
                            unsigned *used)
{
    if (left < 4 || i1_tsurface(b)) return -EINVAL;
    const uint32_t c = p[0].value;
    const unsigned depth = c >> 12 & 7, tml = c >> 8 & 15, try_ = c >> 4 & 15, trx = c & 15;
    const unsigned mip = c >> 23 & 1;
    if (!pair(p, 0x21a0, c) || (c & 0x80000000u) || (c >> 28 & 3) > 2 || (c >> 26 & 3) > 2 ||
        (c & 0x03000000u) || (c & 0x00080000u) || (c & 0x00020000u) || (c & 0x00018000u) ||
        depth < 4 || tml > 8 || try_ > 8 || trx > 8 ||
        (!mip && (tml || (c & 0x00200000u))) || (mip && !tml) || (mip && tml > (trx > try_ ? trx : try_)))
        return -EINVAL;
    /* Texture boundary and function carry the 1:1 map's U/V ranges with the
     * map shift on and the texture cache off, as the vendor ICD programs them. */
    const uint32_t umax = ((1u << trx) - 1u) << 22, vmax = ((1u << try_) - 1u) << 22;
    if (p[1].reg != 0x21a4 || p[1].width != 32 || !pair(p + 2, 0x21ac, vmax | 0x20u) ||
        !pair(p + 3, 0x2150, p[3].value) || (p[3].value & 0xffc00000u) != umax ||
        (p[3].value & 0x003ffff0u) || (p[3].value >> 2 & 3) > 2)   /* colour function 3: the vendor's DECAL */
        return -EINVAL;
    const unsigned levels = tml + 1;
    if (left < 4 + levels) return -EINVAL;
    for (unsigned l = 0; l < levels; ++l) {
        const struct gpuhist_trident_pair *q = p + 4 + l;
        unsigned w = 1u << (trx > l ? trx - l : 0), h = 1u << (try_ > l ? try_ - l : 0);
        uint64_t row = ((uint64_t)w * i1_texel_bytes(depth) + 7) & ~7ull;
        if (q->reg != 0x21dc + l * 4 || q->width != 32 || (q->value & 7) ||
            q->value < b->texture.offset ||
            (uint64_t)q->value + row * h > (uint64_t)b->texture.offset + b->texture.bytes)
            return -EINVAL;
    }
    *used = 4 + levels;
    return 0;
}

/* One setup-engine vertex (the documented order RGBA, W, UV, Z, XY). */
static int i1_vertex(const struct gpuhist_trident_binding *b, const struct gpuhist_trident_pair *q, unsigned attr)
{
    /* Z in the buffer's units (Z normalisation off): 16-bit Z in
     * [0, 0xffff00], Z in a 32-bit slot in [0, 2^23] (vendor ICD). */
    const uint32_t zmax = b->depth.cpp == 4 ? 0x4b000000u : 0x4b7fff00u;
    const unsigned z = attr >> 31, tex = attr >> 30 & 1, persp = attr >> 29 & 1, col = attr >> 28 & 1;
    int64_t x, y;
    unsigned k = col;
    if (persp) { uint32_t m = q[k++].value;
        if (m < 0x00800000u || m > 0x3f800000u) return -EINVAL; }
    if (tex) {
        int64_t t0, t1;
        if (i1_fixed(q[k].value, &t0) || i1_fixed(q[k + 1].value, &t1)) return -EINVAL;
        k += 2;
    }
    if (z) { uint32_t m = q[k++].value;
        if (m != 0x80000000u && m > zmax) return -EINVAL; }
    if (coordinate(q[k].value, b->width * 8, &x) ||
        coordinate(q[k + 1].value, b->height * 8 + 1, &y)) return -EINVAL;
    /* fx-tridentxp round 3, lead decision 1: the VT8601A p.110 setup limits
     * (64x128 extent, colour and U/V deltas below 128) are not a gate. Trident's
     * Blade 3D ICD sends larger triangles (17 of its captured records); a real
     * engine fault is a stalled idle proof, which quarantines the device. */
    return 0;
}

/* Colour target of a record: the colour surface or, when it is what the destination names, the back buffer
 * (same format and pitch, owned, disjoint). */
static const struct gpuhist_trident_surface *i1_colour_target(const struct gpuhist_trident_binding *b,
                                                              const struct gpuhist_trident_pair *p)
{
    if (b->back.bytes && p[0].reg == 0x21b8 &&
        p[0].value == (((b->back.cpp == 4 ? 2u : 1u) << 29) |
                       ((b->back.pitch / (b->back.cpp ? b->back.cpp : 1) / 8) << 20) | b->back.offset / 8)) {
        const struct gpuhist_trident_surface *c = &b->colour, *z = &b->depth, *t = &b->texture;
        if (!surface(b, &b->back) || b->back.cpp != c->cpp || b->back.pitch != c->pitch ||
            (b->back.offset & 7) || b->back.offset >= 0x800000 ||
            ((uint64_t)b->back.offset < (uint64_t)c->offset + c->bytes &&
             (uint64_t)c->offset < (uint64_t)b->back.offset + b->back.bytes) ||
            (z->bytes && (uint64_t)b->back.offset < (uint64_t)z->offset + z->bytes &&
             (uint64_t)z->offset < (uint64_t)b->back.offset + b->back.bytes) ||
            (t->bytes && (uint64_t)b->back.offset < (uint64_t)t->offset + t->bytes &&
             (uint64_t)t->offset < (uint64_t)b->back.offset + b->back.bytes)) return (void *)0;
        return &b->back;
    }
    return &b->colour;
}

static uint32_t i1_dest(const struct gpuhist_trident_surface *s)
{
    return ((s->cpp == 4 ? 2u : 1u) << 29) | ((s->pitch / s->cpp / 8) << 20) | s->offset / 8;
}

/* fx-tridentxp round 4: the Blade fill (glClear) of a colour, back or Z rectangle, as Trident's Blade 3D ICD
 * issues it (C:clear, C:cleardepth, clearsc:; X.Org blade_xaa.c fill): destination, 0x2180, foreground,
 * command 0010 with a constant source and no clipping, inclusive corners. The fill is not clipped by the
 * engine, so its rectangle must lie inside the operation's clip (the binding's, or one desktop box of a
 * windowed screen plane). */
static int i1_fill(const struct gpuhist_trident_binding *b, const struct gpuhist_trident_pair *p, unsigned left)
{
    if (left < 6) return -EINVAL;
    const struct gpuhist_trident_surface *s = (void *)0;
    if (b->depth.bytes && p[0].reg == 0x21b8 && !i1_zsurface(b) &&
        p[0].value == (((b->depth.cpp == 4 ? 2u : 1u) << 29) |
                       ((b->depth.pitch / b->depth.cpp / 8) << 20) | b->depth.offset / 8))
        s = &b->depth;
    else s = i1_colour_target(b, p);
    if (!s || !pair(p, 0x21b8, s == &b->depth ? p[0].value : i1_dest(s)) ||
        !pair(p + 1, 0x2180, b->colour.cpp == 2 ? 1u << 23 : 0) ||
        p[2].reg != 0x2160 || p[2].width != 32 ||
        (s->cpp == 2 && (p[2].value >> 16) != (p[2].value & 0xffffu)) ||
        !pair(p + 3, 0x2144, 0x20080008u) || p[4].reg != 0x2108 || p[4].width != 32 ||
        p[5].reg != 0x210c || p[5].width != 32 || ((p[4].value | p[5].value) & 0xf000f000u))
        return -EINVAL;
    const unsigned x1 = p[4].value & 0xffffu, y1 = p[4].value >> 16, x2 = p[5].value & 0xffffu, y2 = p[5].value >> 16;
    if (x1 > x2 || y1 > y2 || x2 >= b->width || y2 >= b->height) return -EINVAL;
    if (b->clip.active && s == &b->colour && !s->offset) {
        if (!gpuhist_clip_contains(&b->clip, x1, y1, (int64_t)x2 + 1, (int64_t)y2 + 1)) return -EINVAL;
    } else if (x1 < b->x1 || y1 < b->y1 || x2 >= b->x2 || y2 >= b->y2) return -EINVAL;
    return 6;
}

/* fx-tridentxp round 4: 13-bit two's complement and 12.4 coordinate fields of the RE parameters (VT8601A
 * p.119 end coordinate, p.120 Bresenham edge: start fraction 0). */
static int i1_s13(uint32_t v) { v &= 0x1fffu; return (v & 0x1000u) ? (int)v - 0x2000 : (int)v; }
static int i1_c12(uint32_t v, int *out)
{
    v &= 0xffffu;
    if (v & 15u) return -EINVAL;
    *out = (v & 0x8000u) ? (int)(v >> 4) - 4096 : (int)(v >> 4);
    return 0;
}
#define I1_LINE_MARGIN 16   /* = GPUHIST_TRIDENT_LINE_MARGIN of the builder: wide-line offsets */
#define I1_POINT_MAX 8      /* = GPUHIST_TRIDENT_LINE_WIDTH_MAX: round 6, the columns of a wide point */

/* The RE data of a line or point record (Bresenham edge, round 6 texture and perspective, colour, Z), p.119-122;
 * returns 0 or -EINVAL. */
static int i1_re_data(const struct gpuhist_trident_binding *b, const struct gpuhist_trident_pair *p,
                      uint32_t type, uint32_t attr, uint32_t cmd)
{
    const unsigned flat = attr >> 5 & 1, z = attr >> 31, tex = attr >> 30 & 1, tw = tex ? 9 : 0;
    const unsigned words = 3 + tw + (flat ? 1 : 9) + (z ? 5 : 0);
    for (unsigned i = 0; i < words; ++i)
        if (p[i].reg != 0x2140 + i * 4 || p[i].width != 32) return -EINVAL;
    const uint32_t d0 = p[0].value, d1 = p[1].value, d2 = p[2].value;
    int ys, xs, end;
    if (i1_c12(d0 >> 16, &ys) || i1_c12(d0, &xs) || i1_c12(type, &end)) return -EINVAL;
    const int point = !d1 && (!d2 || d2 == 0x00010000u);
    if (point) {
        /* point: one pixel (no error term, end one row below) or, round 6 (ps: captures), one column of a point of
         * size n = end - ys - 1 in 2..8 (error term 1); flat colour, no style. The RE clips to the binding's clip. */
        if (!flat || (cmd & (1u << 27)) || (!d2 && end != ys + 1) ||
            (d2 && (end - ys < 3 || end - ys > I1_POINT_MAX + 1)) ||
            xs < -I1_LINE_MARGIN || ys < -I1_LINE_MARGIN || xs >= (int)b->width + I1_LINE_MARGIN ||
            end >= (int)b->height + I1_LINE_MARGIN || (!d2 && (xs < 0 || ys < 0 || xs >= (int)b->width ||
                                                               ys >= (int)b->height))) return -EINVAL;
    } else {
        const unsigned swap = d1 >> 29 & 1;
        const int k1 = i1_s13(d1 >> 16), k2 = i1_s13(d1), e = i1_s13(d2 >> 16);
        if ((d1 & 0x0000e000u) || (d2 & 0xe000ffffu) || k2 > 0 || (k2 & 1) || k1 < 0 || (k1 & 1)) return -EINVAL;
        const int dmin = -k2 / 2, dmaj = k1 / 2 + dmin;
        const int major_end = ys + ((d1 >> 31) ? -dmaj : dmaj), minor_end = xs + ((d1 >> 30 & 1) ? -dmin : dmin);
        const int majlim = (int)(swap ? b->width : b->height), minlim = (int)(swap ? b->height : b->width);
        if (dmaj < 1 || dmin > dmaj || e != dmaj - 2 * dmin || end != major_end ||
            (!dmin && (d1 >> 30 & 1)) ||
            ys < -I1_LINE_MARGIN || ys >= majlim + I1_LINE_MARGIN || end < -I1_LINE_MARGIN ||
            end >= majlim + I1_LINE_MARGIN || xs < -I1_LINE_MARGIN || xs >= minlim + I1_LINE_MARGIN ||
            minor_end < -I1_LINE_MARGIN || minor_end >= minlim + I1_LINE_MARGIN) return -EINVAL;
    }
    if (tex) {
        /* round 6 (tline:, tpoint:): U0, V0, dU/dx, dU/dy, dV/dx, dV/dy in 16.16, W0, dW/dx, dW/dy in 4.28 (p.122).
         * The texture unit wraps, mirrors or clamps every coordinate into the verified levels, so U and V are free;
         * no minor-axis gradient on a line, none at all on a point, and W positive at both ends. */
        const struct gpuhist_trident_pair *t = p + 3;
        const int64_t w0 = (int32_t)t[6].value, wg = (int32_t)t[8].value;
        int dmaj = end - ys;
        if (dmaj < 0) dmaj = -dmaj;
        if (t[2].value || t[4].value || t[7].value || w0 <= 0 ||
            (point && (t[3].value || t[5].value || t[8].value)) || (!point && w0 + wg * dmaj <= 0))
            return -EINVAL;
    }
    if (!flat)
        for (unsigned i = 4 + tw; i < 12 + tw; i += 2)
            if (p[i].value) return -EINVAL;          /* minor-axis (X) gradients: none on a line */
    if (z) {
        const struct gpuhist_trident_pair *q = p + tw + (flat ? 4 : 12);
        const uint32_t zmax = b->depth.cpp == 4 ? 0x40000000u : 0x7fff8000u;   /* 25.7 of the SE ranges */
        if (q[0].value > zmax || q[1].value || q[3].value || q[4].value != 0xffffffffu) return -EINVAL;
        if (point && q[2].value) return -EINVAL;
    }
    return 0;
}

/* Returns the record length or a negative errno. */
static int i1_record(const struct gpuhist_trident_binding *b,
                     const struct gpuhist_trident_pair *p, unsigned left)
{
    if (left >= 2 && p[1].reg == 0x2180) return i1_fill(b, p, left);
    if (left < 3 + 3 + 4) return -EINVAL; /* the smallest record (a point) is 10 pairs */
    const struct gpuhist_trident_surface *s = i1_colour_target(b, p);
    if (!s) return -EINVAL;
    /* Round 19 (fx-gpuhist): the screen plane of a windowed client may clip
     * to any rectangle inside one of the desktop's boxes; otherwise the
     * binding's x1..y2 is the one clip. A back buffer is never windowed. */
    bool window = b->clip.active && !s->offset;
    if (window) {
        uint32_t lo = p[1].value, hi = p[2].value;
        if (p[1].reg != 0x2154 || p[2].reg != 0x2158 || p[1].width != 32 || p[2].width != 32 ||
            (lo & 0xf000f000u) || (hi & 0xf000f000u) || (lo & 0xffffu) > (hi & 0xffffu) || (lo >> 16) > (hi >> 16) ||
            (hi & 0xffffu) >= b->width || (hi >> 16) >= b->height ||
            !gpuhist_clip_contains(&b->clip, lo & 0xffffu, lo >> 16, (int64_t)(hi & 0xffffu) + 1, (int64_t)(hi >> 16) + 1))
            return -EINVAL;
    }
    if (!pair(p, 0x21b8, i1_dest(s)) ||
        (!window && (!pair(p + 1, 0x2154, (b->y1 << 16) | b->x1) ||
                     !pair(p + 2, 0x2158, ((b->y2 - 1) << 16) | (b->x2 - 1)))))
        return -EINVAL;
    /* fx-tridentxp round 4: the state blocks precede the drawing command, which locks them in (VT8601A p.126;
     * Trident's Blade 3D ICD writes the command last). Each block is optional, in this fixed order, and must
     * agree with the command's enables. */
    unsigned at = 3, zat = 0, aat = 0, tex = 0, style = 0;
    if (left > at && p[at].reg == 0x21d8) {
        if (i1_zsurface(b) || left < at + 2) return -EINVAL;
        const struct gpuhist_trident_surface *z = &b->depth;
        if (!pair(p + at, 0x21d8, (z->cpp == 4 ? 1u << 30 : 0) |
                                   ((z->pitch / z->cpp / 8) << 20) | z->offset / 8) ||
            p[at + 1].reg != 0x214c || p[at + 1].width != 32 || (p[at + 1].value & ~0x67u) ||
            (p[at + 1].value & 0x60u) == 0x60u)
            return -EINVAL;
        zat = at + 1;
        at += 2;
    }
    if (left > at && p[at].reg == 0x217c) {
        if (left < at + 2) return -EINVAL;
        const uint32_t f = p[at + 1].value;
        const unsigned src = f & 15, dst = f >> 4 & 15;
        if (p[at].width != 32 || (p[at].value & 0xffff0000u) ||
            p[at + 1].reg != 0x2180 || p[at + 1].width != 32 || (f & 0xff000700u) ||
            (f >> 16 & 15) > 7 || dst > 7 ||
            !(src < 2 || (src >= 4 && src <= 10))) return -EINVAL;
        aat = at + 1;
        at += 2;
    }
    if (left > at && p[at].reg == 0x21a0) {
        unsigned texture_words = 0;
        int e = i1_texture_block(b, p + at, left - at, &texture_words);
        if (e) return e;
        tex = 1;
        at += texture_words;
    }
    if (left > at && p[at].reg == 0x216c) {
        /* p.128 pattern and style: step (23-16) and mask (15-0) only; the pattern-fill bits stay clear */
        if (p[at].width != 32 || (p[at].value & 0xff000000u)) return -EINVAL;
        style = at + 1;
        at += 1;
    }
    if (left < at + 3 || p[at].reg != 0x2144 || p[at].width != 32) return -EINVAL;
    const uint32_t cmd = p[at].value;
    const unsigned re = cmd >> 28 == 4;
    if (cmd >> 28 == 5) {
        const uint32_t flags = I1_CMD_Z | I1_CMD_ATEST | I1_CMD_TEX | I1_CMD_BLEND;
        if ((cmd & ~(I1_CMD_BASE | flags)) || (cmd & I1_CMD_BASE) != I1_CMD_BASE || style) return -EINVAL;
    } else if (re) {
        /* RE line/point (C:lines, C:points): opaque source with clipping, or a style line (bit 27) with the
         * transparent source p.128 requires for shaded/Z lines (C:linestipple). Round 6: textured (tline:,
         * tpoint:: command bit 24 with the texture block). */
        const uint32_t base = (cmd & (1u << 27)) ? 0x48000001u : 0x40080001u;
        if ((cmd & ~(base | I1_CMD_Z | I1_CMD_ATEST | I1_CMD_TEX | I1_CMD_BLEND)) || (cmd & base) != base)
            return -EINVAL;
        if (style && !(cmd & (1u << 27)) && p[style - 1].value) return -EINVAL;   /* plain line: pattern 0 */
    } else return -EINVAL;
    if (!!(cmd & I1_CMD_Z) != !!zat || !!(cmd & (I1_CMD_ATEST | I1_CMD_BLEND)) != !!aat ||
        !!(cmd & I1_CMD_TEX) != tex)
        return -EINVAL;
    /* Z-write mode (bits 6-5, vendor ICD): 00 write, 01 no write, 10 write where alpha passed, used exactly
     * when alpha testing. */
    if (zat && !!(p[zat].value & 0x40u) != (!!(cmd & I1_CMD_ATEST) && !(p[zat].value & 0x20u))) return -EINVAL;
    at += 1;
    const uint32_t attr = p[at].value;
    if (p[at].reg != 0x2130 || p[at].width != 32 || p[at + 1].reg != 0x213c || p[at + 1].width != 32)
        return -EINVAL;
    const uint32_t type = p[at + 1].value;
    if (re) {
        /* attribute: colour, sub-pixel, Bresenham walking (p.118), optional flat and Z (C:lines, C:points,
         * zline:); type: RE target, last, major edge parameters present, line opcode, end (p.119) */
        if ((attr & ~(0x80000000u | 0x60000000u | 0x20u)) != 0x10000009u || (attr >> 31) != !!(cmd & I1_CMD_Z) ||
            (attr >> 29 & 3) != (tex ? 3u : 0) || (type & 0xffff0000u) != 0x12000000u)
            return -EINVAL;
        at += 2;
        const unsigned words = 3 + (tex ? 9 : 0) + ((attr & 0x20u) ? 1 : 9) + ((attr >> 31) ? 5 : 0);
        if (left < at + words || i1_re_data(b, p + at, type, attr, cmd)) return -EINVAL;
        return (int)(at + words);
    }
    const unsigned z = attr >> 31, atex = attr >> 30 & 1, persp = attr >> 29 & 1, col = attr >> 28 & 1;
    /* Sub-pixel precision (bit 3) on and Z normalisation (bit 6) off, as the
     * vendor ICD sets them; nothing else besides the four parameters. */
    if ((attr & 0x0ffffff7u) != 0 || !(attr & 8u) ||
        z != !!(cmd & I1_CMD_Z) || atex != !!(cmd & I1_CMD_TEX) || (persp && !atex) || !(col | atex) ||
        ((cmd & (I1_CMD_ATEST | I1_CMD_BLEND)) && !(col | atex)) ||
        /* one triangle (last), or the head of a strip/fan whose continuations follow (round 4) */
        (type != 0x50200002u && type != 0x40200002u)) return -EINVAL;
    at += 2;
    const unsigned words = col + persp + 2 * atex + z + 2;
    if (left < at + 3 * words) return -EINVAL;
    for (unsigned i = 0; i < 3 * words; ++i)
        if (p[at + i].reg != 0x2140 + i * 4 || p[at + i].width != 32) return -EINVAL;
    for (unsigned i = 0; i < 3; ++i)
        if (i1_vertex(b, p + at + i * words, attr)) return -EINVAL;
    at += 3 * words;
    if (type == 0x50200002u) return (int)at;
    /* fx-tridentxp round 4: strip/fan continuations (VT8601A p.117: partial vertex information, working
     * vertex index in bits 20-19; C:stripn:, C:fann:), each one new vertex, the final one marked last. */
    for (unsigned k = 3; k < GPUHIST_TRIDENT_STRIP_MAX_VERTICES; ++k) {
        if (left < at + 1 + words || p[at].reg != 0x213c || p[at].width != 32) return -EINVAL;
        const uint32_t t = p[at].value, slot = t >> 19 & 3;
        if ((t & ~0x10180003u) != 0x40000000u || slot > 2 || (t & 3u) != slot) return -EINVAL;
        for (unsigned i = 0; i < words; ++i)
            if (p[at + 1 + i].reg != 0x2140 + i * 4 || p[at + 1 + i].width != 32) return -EINVAL;
        if (i1_vertex(b, p + at + 1, attr)) return -EINVAL;
        at += 1 + words;
        if (t & 0x10000000u) return (int)at;
    }
    return -EINVAL;
}

static int xp(const struct gpuhist_trident_binding *b,
              const struct gpuhist_trident_pair *p)
{
    const unsigned regs[11] = {0x2c00, 0x2c04, 0x2c24, 0x2c28,
        0x2c50, 0x2c54, 0x2c80, 0x2c84, 0x2c94, 0x2818, 0x281c};
    const uint32_t values[11] = {0x10, 0x029c00c0,
        b->depth.offset | 0x00100000u, 0xe0000000u | b->depth.pitch,
        b->colour.offset, 0x0c320000u | b->colour.pitch,
        0x20008000u | b->height, 0x20000000u | b->width,
        0xffffffffu, 0x0003a020, 0x00098021};
    for (unsigned i = 0; i < 11; ++i)
        if (!pair(p + i, regs[i], values[i])) return -EINVAL;
    for (unsigned i = 0; i < 12; ++i)
        if (p[11 + i].reg != 0x2820 + (i % 4) * 4 || p[11 + i].width != 32)
            return -EINVAL;
    return vertices(b, p, 1);
}

static int check_binding(const struct gpuhist_trident_binding *b)
{
    if (!b || !b->owner || !b->generation || !b->width || !b->height ||
        b->width > 4095 || b->height > 4095 ||
        b->x1 >= b->x2 || b->y1 >= b->y2 ||
        b->x2 > b->width || b->y2 > b->height || !surface(b, &b->colour))
        return -EINVAL;
    if (b->clip.active && !b->colour.offset && !gpuhist_trident_blade_engine(b->device))
        return -EOPNOTSUPP;   /* the XP grammar has no clip registers */
    if (gpuhist_trident_blade_engine(b->device)) {
        if (b->colour.offset >= 0x800000 || (b->colour.offset & 7) ||
            (b->colour.pitch / b->colour.cpp & 7) ||
            b->colour.pitch / b->colour.cpp > 4088) return -EINVAL;
    } else if (b->device == 0x9910) {
        if (b->width > 2047 || b->height > 2047 || b->colour.cpp != 4 ||
            b->colour.pitch / 4 > 2047 || (b->colour.offset & 15) ||
            b->colour.offset >= 0x100000 || !surface(b, &b->depth) ||
            b->depth.cpp != 4 || b->depth.pitch / 4 > 2047 ||
            (b->depth.offset & 15) || b->depth.offset >= 0x100000 ||
            b->x1 || b->y1 || b->x2 != b->width || b->y2 != b->height ||
            ((uint64_t)b->colour.offset < (uint64_t)b->depth.offset + b->depth.bytes &&
             (uint64_t)b->depth.offset < (uint64_t)b->colour.offset + b->colour.bytes))
            return -EINVAL;
    } else return -EOPNOTSUPP;
    return 0;
}

int gpuhist_trident_record_pairs(const struct gpuhist_trident_binding *b,
                                 const struct gpuhist_trident_pair *copy, unsigned left)
{
    if (!copy || !left || left > GPUHIST_TRIDENT_MAX_PAIRS) return -EINVAL;
    int e = check_binding(b);
    if (e) return e;
    if (gpuhist_trident_blade_engine(b->device)) return i1_record(b, copy, left);
    if (left < 23) return -EINVAL;
    e = xp(b, copy);
    return e ? e : 23;
}

int gpuhist_trident_verify(const struct gpuhist_trident_binding *b,
                          const struct gpuhist_trident_pair *copy, unsigned pairs)
{
    if (!b || !copy || !pairs || pairs > GPUHIST_TRIDENT_MAX_PAIRS) return -EINVAL;
    int e = check_binding(b);
    if (e) return e;
    for (unsigned at = 0; at < pairs;) {
        int n = gpuhist_trident_blade_engine(b->device) ? i1_record(b, copy + at, pairs - at) :
                (pairs - at >= 23 ? xp(b, copy + at) ? -EINVAL : 23 : -EINVAL);
        if (n < 0) return n;
        at += (unsigned)n;
    }
    return 0;
}
