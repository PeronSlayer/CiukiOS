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

static int i1(const struct gpuhist_trident_binding *b,
              const struct gpuhist_trident_pair *p)
{
    const struct gpuhist_trident_surface *s = &b->colour;
    /* Surface 0, polygon, source copy, clip enabled; only RGBA and XY.
     * The primitive type ends each operation and loads three NEW vertices. */
    bool window = b->clip.active && !s->offset;
    if (window) {
        /* the screen plane of a windowed client: the corners are inside one of the desktop's boxes */
        uint32_t lo = p[1].value, hi = p[2].value;
        if (p[1].reg != 0x2154 || p[2].reg != 0x2158 || p[1].width != 32 || p[2].width != 32 ||
            (lo & 0xf000f000u) || (hi & 0xf000f000u) || (lo & 0xffffu) > (hi & 0xffffu) || (lo >> 16) > (hi >> 16) ||
            (hi & 0xffffu) >= b->width || (hi >> 16) >= b->height ||
            !gpuhist_clip_contains(&b->clip, lo & 0xffffu, lo >> 16, (int64_t)(hi & 0xffffu) + 1, (int64_t)(hi >> 16) + 1))
            return -EINVAL;
    }
    if (!pair(p, 0x21b8, ((s->cpp == 4 ? 2u : 1u) << 29) |
                          ((s->pitch / s->cpp / 8) << 20) | s->offset / 8) ||
        (!window && (!pair(p + 1, 0x2154, (b->y1 << 16) | b->x1) ||
                     !pair(p + 2, 0x2158, ((b->y2 - 1) << 16) | (b->x2 - 1)))) ||
        !pair(p + 3, 0x2144, 0xe0080001u) ||
        !pair(p + 4, 0x2130, 0x10000000u) ||
        !pair(p + 5, 0x213c, 0x50200002u)) return -EINVAL;
    for (unsigned i = 0; i < 9; ++i)
        if (p[6 + i].reg != 0x2140 + i * 4 || p[6 + i].width != 32)
            return -EINVAL;
    return vertices(b, p, 0);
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

int gpuhist_trident_verify(const struct gpuhist_trident_binding *b,
                          const struct gpuhist_trident_pair *copy, unsigned pairs)
{
    if (!b || !copy || !pairs || pairs > GPUHIST_TRIDENT_MAX_PAIRS ||
        !b->owner || !b->generation || !b->width || !b->height ||
        b->width > 4095 || b->height > 4095 ||
        b->x1 >= b->x2 || b->y1 >= b->y2 ||
        b->x2 > b->width || b->y2 > b->height || !surface(b, &b->colour))
        return -EINVAL;
    unsigned stride;
    if (b->clip.active && !b->colour.offset && b->device != 0x8500) return -EOPNOTSUPP;   /* XP has no clip registers */
    if (b->device == 0x8500) {
        if (b->colour.offset >= 0x800000 || (b->colour.offset & 7) ||
            (b->colour.pitch / b->colour.cpp & 7) ||
            b->colour.pitch / b->colour.cpp > 4088) return -EINVAL;
        stride = 15;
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
        stride = 23;
    } else return -EOPNOTSUPP;
    if (pairs % stride) return -EINVAL;
    for (unsigned at = 0; at < pairs; at += stride) {
        int e = stride == 15 ? i1(b, copy + at) : xp(b, copy + at);
        if (e) return e;
    }
    return 0;
}
