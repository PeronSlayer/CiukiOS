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
    uint32_t colour[3];
    for (unsigned i = 0; i < 3; ++i) {
        const struct gpuhist_trident_pair *v = p + (xp ? 11 + i * 4 : 6 + i * 3);
        if (coordinate(v[xp ? 0 : 1].value, b->width * 8, &x[i]) ||
            coordinate(v[xp ? 1 : 2].value, b->height * 8 + 1, &y[i]))
            return -EINVAL;
        if (xp && v[2].value != 0x80000000u && v[2].value > 0x3f800000u)
            return -EINVAL; /* Z in [0,1], including IEEE -0 */
        colour[i] = v[xp ? 3 : 0].value;
    }
    if (xp) return 0;
    int64_t xmin = x[0], xmax = x[0], ymin = y[0], ymax = y[0];
    for (unsigned i = 1; i < 3; ++i) {
        if (x[i] < xmin) xmin = x[i];
        if (x[i] > xmax) xmax = x[i];
        if (y[i] < ymin) ymin = y[i];
        if (y[i] > ymax) ymax = y[i];
    }
    /* Floor differences can differ from exact deltas by less than one
     * fixed unit. Strict integer bounds therefore never admit overflow;
     * a sub-unit interval just below the limit may conservatively refuse. */
    if (!((xmax - xmin < 64 * 65536 && ymax - ymin < 128 * 65536) ||
          (xmax - xmin < 128 * 65536 && ymax - ymin < 64 * 65536)))
        return -EINVAL;
    for (unsigned shift = 0; shift < 32; shift += 8) {
        unsigned low = 255, high = 0;
        for (unsigned i = 0; i < 3; ++i) {
            unsigned c = (colour[i] >> shift) & 255;
            if (c < low) low = c;
            if (c > high) high = c;
        }
        if (high - low >= 128) return -EINVAL;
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
        (p[3].value & 0x003ffff0u) || (p[3].value >> 2 & 3) > 2 || (p[3].value & 3) > 2)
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

static int i1_vertex_values(const struct gpuhist_trident_binding *b,
                            const struct gpuhist_trident_pair *v, unsigned attr)
{
    /* Z in the buffer's units (Z normalisation off): 16-bit Z in
     * [0, 0xffff00], Z in a 32-bit slot in [0, 2^23] (vendor ICD). */
    const uint32_t zmax = b->depth.cpp == 4 ? 0x4b000000u : 0x4b7fff00u;
    const unsigned z = attr >> 31, tex = attr >> 30 & 1, persp = attr >> 29 & 1, col = attr >> 28 & 1;
    const unsigned words = col + persp + 2 * tex + z + 2;
    int64_t x[3], y[3];
    uint32_t colour[3] = {0};
    for (unsigned i = 0; i < 3; ++i) {
        const struct gpuhist_trident_pair *q = v + i * words;
        unsigned k = 0;
        if (col) colour[i] = q[k++].value;
        if (persp) { uint32_t m = q[k++].value;
            if (m < 0x00800000u || m > 0x3f800000u) return -EINVAL; }
        if (tex) {
            int64_t t0, t1;
            if (i1_fixed(q[k].value, &t0) || i1_fixed(q[k + 1].value, &t1)) return -EINVAL;
            k += 2;
        }
        if (z) { uint32_t m = q[k++].value;
            if (m != 0x80000000u && m > zmax) return -EINVAL; }
        if (coordinate(q[k].value, b->width * 8, &x[i]) ||
            coordinate(q[k + 1].value, b->height * 8 + 1, &y[i])) return -EINVAL;
    }
    int64_t xmin = x[0], xmax = x[0], ymin = y[0], ymax = y[0];
    for (unsigned i = 1; i < 3; ++i) {
        if (x[i] < xmin) xmin = x[i];
        if (x[i] > xmax) xmax = x[i];
        if (y[i] < ymin) ymin = y[i];
        if (y[i] > ymax) ymax = y[i];
    }
    if (!((xmax - xmin < 64 * 65536 && ymax - ymin < 128 * 65536) ||
          (xmax - xmin < 128 * 65536 && ymax - ymin < 64 * 65536))) return -EINVAL;
    if (col)
        for (unsigned shift = 0; shift < 32; shift += 8) {
            unsigned low = 255, high = 0;
            for (unsigned i = 0; i < 3; ++i) {
                unsigned c = (colour[i] >> shift) & 255;
                if (c < low) low = c;
                if (c > high) high = c;
            }
            if (high - low >= 128) return -EINVAL;
        }
    if (tex) { /* delta of U and of V across the triangle below 128 (p.110) */
        for (unsigned axis = 0; axis < 2; ++axis) {
            int64_t lo = INT64_MAX, hi = INT64_MIN;
            for (unsigned i = 0; i < 3; ++i) {
                const struct gpuhist_trident_pair *q = v + i * words;
                int64_t t0;
                i1_fixed(q[col + persp + axis].value, &t0);
                if (t0 < lo) lo = t0;
                if (t0 > hi) hi = t0;
            }
            if (hi - lo >= 128 * 65536) return -EINVAL;
        }
    }
    return 0;
}

/* Returns the record length or a negative errno. */
static int i1_record(const struct gpuhist_trident_binding *b,
                     const struct gpuhist_trident_pair *p, unsigned left)
{
    const struct gpuhist_trident_surface *s = &b->colour;
    if (left < 4 + 2 + 9) return -EINVAL; /* the smallest record is 15 pairs */
    if (b->back.bytes && p[0].reg == 0x21b8 &&
        p[0].value == (((b->back.cpp == 4 ? 2u : 1u) << 29) |
                       ((b->back.pitch / (b->back.cpp ? b->back.cpp : 1) / 8) << 20) | b->back.offset / 8)) {
        /* Second colour target: same format and pitch, owned, disjoint. */
        const struct gpuhist_trident_surface *c = &b->colour, *z = &b->depth, *t = &b->texture;
        if (!surface(b, &b->back) || b->back.cpp != c->cpp || b->back.pitch != c->pitch ||
            (b->back.offset & 7) || b->back.offset >= 0x800000 ||
            ((uint64_t)b->back.offset < (uint64_t)c->offset + c->bytes &&
             (uint64_t)c->offset < (uint64_t)b->back.offset + b->back.bytes) ||
            (z->bytes && (uint64_t)b->back.offset < (uint64_t)z->offset + z->bytes &&
             (uint64_t)z->offset < (uint64_t)b->back.offset + b->back.bytes) ||
            (t->bytes && (uint64_t)b->back.offset < (uint64_t)t->offset + t->bytes &&
             (uint64_t)t->offset < (uint64_t)b->back.offset + b->back.bytes)) return -EINVAL;
        s = &b->back;
    }
    if (!pair(p, 0x21b8, ((s->cpp == 4 ? 2u : 1u) << 29) |
                          ((s->pitch / s->cpp / 8) << 20) | s->offset / 8) ||
        !pair(p + 1, 0x2154, (b->y1 << 16) | b->x1) ||
        !pair(p + 2, 0x2158, ((b->y2 - 1) << 16) | (b->x2 - 1)) ||
        p[3].reg != 0x2144 || p[3].width != 32) return -EINVAL;
    const uint32_t cmd = p[3].value;
    const uint32_t flags = I1_CMD_Z | I1_CMD_ATEST | I1_CMD_TEX | I1_CMD_BLEND;
    if ((cmd & ~(I1_CMD_BASE | flags)) || (cmd & I1_CMD_BASE) != I1_CMD_BASE) return -EINVAL;
    unsigned at = 4;
    if (cmd & I1_CMD_Z) {
        if (i1_zsurface(b) || left < at + 2) return -EINVAL;
        const struct gpuhist_trident_surface *z = &b->depth;
        if (!pair(p + at, 0x21d8, (z->cpp == 4 ? 1u << 30 : 0) |
                                   ((z->pitch / z->cpp / 8) << 20) | z->offset / 8) ||
            p[at + 1].reg != 0x214c || p[at + 1].width != 32 || (p[at + 1].value & ~0x67u) ||
            /* Z-write mode (bits 6-5, vendor ICD): 00 write, 01 no write,
             * 10 write where alpha passed, used exactly when alpha testing. */
            (p[at + 1].value & 0x60u) == 0x60u ||
            !!(p[at + 1].value & 0x40u) != (!!(cmd & I1_CMD_ATEST) && !(p[at + 1].value & 0x20u)))
            return -EINVAL;
        at += 2;
    }
    if (cmd & (I1_CMD_ATEST | I1_CMD_BLEND)) {
        if (left < at + 2) return -EINVAL;
        const uint32_t f = p[at + 1].value;
        const unsigned src = f & 15, dst = f >> 4 & 15;
        if (p[at].reg != 0x217c || p[at].width != 32 || (p[at].value & 0xffff0000u) ||
            p[at + 1].reg != 0x2180 || p[at + 1].width != 32 || (f & 0xff000700u) ||
            (f >> 16 & 15) > 7 || dst > 7 ||
            !(src < 2 || (src >= 4 && src <= 10))) return -EINVAL;
        at += 2;
    }
    unsigned texture_words = 0;
    if (cmd & I1_CMD_TEX) {
        int e = i1_texture_block(b, p + at, left - at, &texture_words);
        if (e) return e;
        at += texture_words;
    }
    if (left < at + 2) return -EINVAL;
    const uint32_t attr = p[at].value;
    const unsigned z = attr >> 31, tex = attr >> 30 & 1, persp = attr >> 29 & 1, col = attr >> 28 & 1;
    /* Sub-pixel precision (bit 3) on and Z normalisation (bit 6) off, as the
     * vendor ICD sets them; nothing else besides the four parameters. */
    if (!pair(p + at, 0x2130, attr) || (attr & 0x0ffffff7u) != 0 || !(attr & 8u) ||
        z != !!(cmd & I1_CMD_Z) || tex != !!(cmd & I1_CMD_TEX) || (persp && !tex) || !(col | tex) ||
        ((cmd & (I1_CMD_ATEST | I1_CMD_BLEND)) && !(col | tex)) ||
        !pair(p + at + 1, 0x213c, 0x50200002u)) return -EINVAL;
    at += 2;
    const unsigned words = col + persp + 2 * tex + z + 2;
    if (left < at + 3 * words) return -EINVAL;
    for (unsigned i = 0; i < 3 * words; ++i)
        if (p[at + i].reg != 0x2140 + i * 4 || p[at + i].width != 32) return -EINVAL;
    if (i1_vertex_values(b, p + at, attr)) return -EINVAL;
    return (int)(at + 3 * words);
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
