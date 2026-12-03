/* SPDX-License-Identifier: MIT
 * CiukiOS addition; independent of the client encoder, no floating point.
 * Every rule cites docs/design/i740-3d-commands.md. */
#include "i740_3d_verify.h"
#include <ciuki/abi.h>

/* Register value sets: the values the vendor driver was observed to write for
 * each GL 1.1 state (docs: State registers). Registers whose meaning no scene
 * changed admit only their initialisation value (exact-chip item 3). */
struct reg_rule { uint16_t lo, hi; uint16_t only[3]; uint8_t nonly; };
static const struct reg_rule rules[I740_3D_REGS] = {
    [0x00] = {.only = {0x0000, 0x000f}, .nonly = 2},   /* dither */
    [0x01] = {.only = {0}, .nonly = 1}, [0x02] = {.only = {0}, .nonly = 1},
    [0x03] = {.lo = 0, .hi = 1}, [0x04] = {.lo = 2, .hi = 3}, [0x05] = {.lo = 0, .hi = 1}, [0x06] = {.lo = 0, .hi = 1}, [0x07] = {.lo = 0, .hi = 1},
    [0x08] = {.lo = 0, .hi = 1},                                   /* specular enable (round 5: D3DRENDERSTATE_SPECULARENABLE) */
    [0x09] = {.lo = 0, .hi = 1},
    [0x0a] = {.only = {0, 4}, .nonly = 2},             /* mip mode */
    [0x0b] = {.only = {0}, .nonly = 1}, [0x0c] = {.only = {0}, .nonly = 1},
    [0x0d] = {.lo = 0, .hi = 1},                                   /* texture enable */
    [0x0e] = {.only = {1, 3}, .nonly = 2}, [0x0f] = {.only = {1, 3}, .nonly = 2}, /* wrap, clamp */
    [0x10] = {.lo = 1, .hi = 4}, [0x11] = {.lo = 1, .hi = 2},                  /* min, mag filter */
    [0x12] = {.only = {0, 2, 3}, .nonly = 3},          /* replace, decal, modulate */
    [0x13] = {.lo = 0, .hi = 0x7f},  /* LOD bias, see reg_ok (round 6) */
    [0x14] = {.only = {0}, .nonly = 1},
    [0x15] = {.lo = 1, .hi = 11}, [0x16] = {.lo = 1, .hi = 11},                /* D3DBLEND */
    [0x17] = {.only = {1}, .nonly = 1},
    [0x18] = {.lo = 1, .hi = 8}, [0x19] = {.lo = 0, .hi = 255}, [0x1a] = {.lo = 1, .hi = 8}, /* D3DCMP, alpha ref */
    [0x1b] = {.only = {3}, .nonly = 1}, [0x1c] = {.only = {0}, .nonly = 1},
    [0x1d] = {.only = {0}, .nonly = 1}, [0x1e] = {.only = {2}, .nonly = 1},
    [0x1f] = {.only = {0}, .nonly = 1}, [0x20] = {.only = {1}, .nonly = 1},
    [0x21] = {.only = {0}, .nonly = 1}, [0x22] = {.only = {0}, .nonly = 1},
    [0x23] = {.only = {0}, .nonly = 1}, [0x24] = {.only = {0}, .nonly = 1},
    [0x25] = {.only = {0}, .nonly = 1}, [0x26] = {.only = {0}, .nonly = 1},
};
/* The context initialisation of the vendor raster layer (docs: State registers). */
static const uint16_t defaults[I740_3D_REGS] = {
    [0x00] = 0x000f, [0x04] = 2, [0x0a] = 4, [0x0e] = 1, [0x0f] = 1, [0x10] = 1, [0x11] = 1,
    [0x12] = 3, [0x13] = 0x78, [0x15] = 2, [0x16] = 1, [0x17] = 1, [0x18] = 2, [0x1a] = 8,
    [0x1b] = 3, [0x1e] = 2, [0x20] = 1,
};

static int reg_ok(unsigned rr, unsigned v)
{
    const struct reg_rule *r;
    if (rr >= I740_3D_REGS) return 0;
    /* fx-i740 round 6: register 13 is a signed LOD bias in 1/16 level of
     * which the chip uses bits 6:0 (docs: "Rasterisation and texture LOD").
     * Intel's OpenGL layer writes the 7-bit form (0x70, 0x78), Intel's HAL
     * the sign-extended 16-bit form clamp(16 (bias - 1), -64, 63) & 0xFFFF
     * (gfxdd32 0xB00BFA6A): 0x0000..0x007F and 0xFFC0..0xFFFF. */
    if (rr == 0x13) return v <= 0x7fu || (v >= 0xffc0u && v <= 0xffffu);
    r = &rules[rr];
    if (r->nonly) {
        for (unsigned i = 0; i < r->nonly; ++i)
            if (r->only[i] == v) return 1;
        return 0;
    }
    return v >= r->lo && v <= r->hi;
}

uint32_t i740_3d_colour_info(unsigned pitch_bytes, unsigned height)
{
    /* D:10003054..1000308F of the vendor raster layer */
    return ((((height + 3u) & ~3u) << 7) - 0x200u) |
           ((((pitch_bytes + 7u) | 0x1000u) >> 3) << 17) |
           ((((pitch_bytes >> 1) + 3u) >> 2) - 1u);
}

static unsigned format_bits(unsigned format)
{
    switch (format) {
    case I740_3D_TEX_RGB565: case I740_3D_TEX_ARGB4444: return 16;
    case I740_3D_TEX_CI8_565: case I740_3D_TEX_CI8_4444: return 8;
    case I740_3D_TEX_CI4_4444: return 4;
    default: return 0;
    }
}

uint32_t i740_3d_level_bytes(unsigned format, unsigned log2_long, unsigned log2_short, unsigned level)
{
    unsigned bits = format_bits(format);
    uint32_t w, h, row, strips, stride;
    if (!bits || log2_long > 10u || log2_short > log2_long) return 0;
    w = level >= log2_long ? 1u : 1u << (log2_long - level);
    h = level >= log2_short ? 1u : 1u << (log2_short - level);
    row = (w * bits + 7u) / 8u;
    strips = (row + 7u) / 8u;
    stride = (h < 32u ? 32u : h) * 8u;
    return strips * stride;
}

/* IEEE binary32 to 16.16 fixed, floor and ceiling; rejects NaN, Inf, |v| >= 16384. */
static int fixed(uint32_t bits, int64_t *lo, int64_t *hi)
{
    unsigned sign = bits >> 31, exponent = (bits >> 23) & 0xffu;
    uint64_t mag, rem = 0;
    if (exponent == 0xffu || exponent > 127u + 13u) return -EINVAL;
    if (!exponent) { *lo = sign && (bits & 0x7fffffu) ? -1 : 0; *hi = !sign && (bits & 0x7fffffu) ? 1 : 0; return 0; }
    mag = (bits & 0x7fffffu) | 0x800000u;
    if (exponent >= 134u) mag <<= exponent - 134u;
    else {
        unsigned shift = 134u - exponent;
        if (shift >= 40u) { rem = mag; mag = 0; }
        else { rem = mag & ((1ull << shift) - 1u); mag >>= shift; }
    }
    if (!sign) { *lo = (int64_t)mag; *hi = (int64_t)(mag + (rem ? 1u : 0u)); }
    else { *lo = -(int64_t)(mag + (rem ? 1u : 0u)); *hi = -(int64_t)mag; }
    return 0;
}

static int finite_below(uint32_t bits, unsigned max_exponent)
{
    unsigned exponent = (bits >> 23) & 0xffu;
    return exponent != 0xffu && exponent <= max_exponent;
}

/* One D3DTLVERTEX-layout vertex (docs: Primitives). The chip draws inside the
 * colour buffer's info rectangle; a vertex may sit at most one pixel outside
 * the surfaces (the driver's -1/256 y bias). */
static int vertex(const struct i740_3d_binding *b, const uint32_t *v)
{
    int64_t xl, xh, yl, yh;
    if (fixed(v[0], &xl, &xh) || fixed(v[1], &yl, &yh)) return -EINVAL;
    if (xl < -65536 || yl < -65536 || xh > ((int64_t)b->width + 1) * 65536 ||
        yh > ((int64_t)b->height + 1) * 65536) return -EINVAL;
    if (v[2] != 0x80000000u && v[2] > 0x3f800000u) return -EINVAL;   /* z in [0, 1] */
    if ((v[3] >> 31) || !(v[3] & 0x7fffffffu) || !finite_below(v[3], 127u + 24u)) return -EINVAL;
    if (!finite_below(v[6], 127u + 15u) || !finite_below(v[7], 127u + 15u)) return -EINVAL;
    return 0;
}

static int primitive(const struct i740_3d_binding *b, const struct i740_3d_state *s,
                     const uint32_t *p, unsigned len)
{
    unsigned kind = (p[0] >> 16) & 0x1fffu, n = p[0] & 0xffffu, per;
    if (kind == I740_3D_KIND_TRIANGLES) per = 24u;
    else if (kind == I740_3D_KIND_LINES) per = 16u;
    else return -EINVAL;
    if (!n || n % per || len != n + 2u || p[1] != n / per - 1u) return -EINVAL;
    if (!s->colour) return -EINVAL;
    if ((s->reg[0x03] || (s->reg[0x04] & 1u)) && !s->depth) return -EINVAL;
    if (s->reg[0x0d] && (!s->texture || (s->texture_paletted && !s->palette))) return -EINVAL;
    for (unsigned i = 0; i < n; i += 8u)
        if (vertex(b, p + 2u + i)) return -EINVAL;
    return 0;
}

static int in_texture_range(const struct i740_3d_binding *b, uint32_t at, uint32_t bytes)
{
    return bytes && !(at & 7u) && at >= b->texture_bus && bytes <= b->texture_bytes &&
           at - b->texture_bus <= b->texture_bytes - bytes;
}

static int texture(const struct i740_3d_binding *b, struct i740_3d_state *s, const uint32_t *p, unsigned len)
{
    unsigned levels = p[1], format = p[2] >> 16, layout = p[2] & 0xffffu;
    unsigned s2 = p[3] >> 16, l2 = p[3] & 0xffffu;
    if (!levels || levels > I740_3D_MAX_LEVELS || len != 4u + levels) return -EINVAL;
    if (!format_bits(format) || (layout != I740_3D_TEX_WIDE && layout != I740_3D_TEX_TALL)) return -EINVAL;
    if (l2 > 10u || s2 > l2 || levels > l2 + 1u) return -EINVAL;
    for (unsigned l = 0; l < levels; ++l)
        if (!in_texture_range(b, p[4u + l], i740_3d_level_bytes(format, l2, s2, l))) return -EINVAL;
    s->texture = 1;
    s->texture_paletted = format_bits(format) < 16u;
    return 0;
}

static int surface_rect(const struct i740_3d_binding *b, unsigned base, uint32_t at, uint32_t hw)
{
    unsigned h = hw >> 16, wbytes = hw & 0xffffu, x2, y;
    uint64_t end = (uint64_t)b->pitch * b->height;
    if (!h || !wbytes || (wbytes & 1u) || at < base || at - base >= end || (at & 1u)) return 0;
    y = (at - base) / b->pitch;
    x2 = (at - base) % b->pitch;
    if (x2 > b->width * 2u || wbytes > b->width * 2u - x2) return 0;
    return h <= b->height - y;
}

static int blt(const struct i740_3d_binding *b, const uint32_t *p)
{
    if (p[3] || p[4] || p[6] || p[9] || p[10]) return -EINVAL;
    if (p[5] == I740_3D_BLT_FILL || p[5] == I740_3D_BLT_FILL_2D) {
        /* BR00: destination pitch; the source half is 0 (vendor GL clear) or the same pitch (XFree86) */
        if ((p[1] >> 16) != b->pitch || ((p[1] & 0xffffu) && (p[1] & 0xffffu) != b->pitch) ||
            p[2] > 0xffffu || p[7]) return -EINVAL;
        if (!surface_rect(b, b->front, p[8], p[11]) && !surface_rect(b, b->back, p[8], p[11]) &&
            !surface_rect(b, b->depth, p[8], p[11])) return -EINVAL;
        return 0;
    }
    if (p[5] == I740_3D_BLT_COPY) {
        /* the swap: back to front, the same rectangle, top-down left-to-right */
        if (p[1] != ((b->pitch << 16) | b->pitch) || p[2]) return -EINVAL;
        if (p[7] < b->back || p[8] < b->front || p[7] - b->back != p[8] - b->front) return -EINVAL;
        if (!surface_rect(b, b->back, p[7], p[11]) || !surface_rect(b, b->front, p[8], p[11])) return -EINVAL;
        return 0;
    }
    return -EINVAL;
}

static int binding_ok(const struct i740_3d_binding *b)
{
    uint64_t size;
    if (!b->owner || !b->generation || !b->width || !b->height || b->width > 1600u || b->height > 1200u ||
        !b->pitch || (b->pitch & 7u) || b->pitch < b->width * 2u || b->pitch > 4088u || !b->local_bytes)
        return 0;
    size = (uint64_t)b->pitch * b->height;
    if ((b->front & 7u) || (b->back & 7u) || (b->depth & 7u) ||
        b->front + size > b->local_bytes || b->back + size > b->local_bytes || b->depth + size > b->local_bytes)
        return 0;
    /* No texture range (no AGP): every texture record is refused (in_texture_range). */
    if ((b->texture_bus & 7u) || (uint64_t)b->texture_bus + b->texture_bytes > 0x100000000ull)
        return 0;
    return 1;
}

unsigned i740_3d_insn_dwords(const uint32_t *p, unsigned left)
{
    unsigned len;
    if (!p || !left) return 0;
    switch (p[0] >> 29) {
    case 0: len = 2u + (p[0] & 0xffffu); break;
    case 1: len = (p[0] >> 16) & 0x80u ? 2u + (p[0] & 0xffffu) : 1u; break;
    case 2: len = 2u + (p[0] & 0xffffu); break;
    case 3: len = 12u; break;
    case 4: len = p[0] == 0x80000001u ? 3u : (p[0] >> 16) == 0x8002u ? 2u : 1u; break;
    case 5: len = 1u; break;
    default: return 0;
    }
    return len <= left ? len : 0;
}

int i740_3d_verify(const struct i740_3d_binding *b, struct i740_3d_state *state,
                   const uint32_t *p, unsigned dwords)
{
    struct i740_3d_state s;
    unsigned at = 0;
    if (!b || !state || !p || !dwords || dwords > I740_3D_MAX_DWORDS || !binding_ok(b)) return -EINVAL;
    s = *state;
    if (!s.started) {
        for (unsigned i = 0; i < I740_3D_REGS; ++i) s.reg[i] = defaults[i];
        s.started = 1;
    }
    while (at < dwords) {
        uint32_t w = p[at];
        unsigned left = dwords - at, client = w >> 29, len;
        switch (client) {
        case 0:                                         /* primitive */
            if (left < 2) return -EINVAL;
            len = 2u + (w & 0xffffu);
            if (len > left || primitive(b, &s, p + at, len)) return -EINVAL;
            break;
        case 1: {                                       /* state */
            unsigned rr = (w >> 16) & 0xffu;
            if ((w >> 24) & 0x1fu) return -EINVAL;      /* bits 28:24 reserved */
            if (!(rr & 0x80u)) {
                if (!reg_ok(rr, w & 0xffffu)) return -EINVAL;
                s.reg[rr] = (uint16_t)(w & 0xffffu);
                len = 1;
                break;
            }
            len = 2u + (w & 0xffffu);
            if (len > left) return -EINVAL;
            if (rr == I740_3D_REC_COLOUR) {
                if (len != 3 || (p[at + 1] != b->back && p[at + 1] != b->front) ||
                    p[at + 2] != i740_3d_colour_info(b->pitch, b->height)) return -EINVAL;
                s.colour = 1; s.colour_offset = p[at + 1];
            } else if (rr == I740_3D_REC_DEPTH) {
                if (len != 3 || p[at + 1] != b->depth || p[at + 2] != b->pitch / 8u) return -EINVAL;
                s.depth = 1;
            } else if (rr == I740_3D_REC_FOG) {
                if (len != 2 || (p[at + 1] >> 24)) return -EINVAL;
            } else if (rr == I740_3D_REC_TEXTURE) {
                if (len < 5 || texture(b, &s, p + at, len)) return -EINVAL;
            } else return -EINVAL;
            break;
        }
        case 2: {                                       /* bulk load */
            unsigned rr = (w >> 16) & 0x1fffu;
            len = 2u + (w & 0xffffu);
            if (len > left || p[at + 1]) return -EINVAL; /* the first word (start index) is 0 */
            if (rr == I740_3D_BULK_STIPPLE) {
                if (len != 34) return -EINVAL;
            } else if (rr == I740_3D_BULK_PALETTE) {
                if (len < 3 || len - 2u > 256u) return -EINVAL;
                for (unsigned i = 2; i < len; ++i)
                    if (p[at + i] >> 16) return -EINVAL;
                s.palette = 1;
            } else return -EINVAL;
            break;
        }
        case 3:                                         /* 2D packet */
            len = 12;
            if (w != I740_3D_BLT || len > left || blt(b, p + at)) return -EINVAL;
            break;
        case 4:                                         /* parser: the flush only */
            if (w != I740_3D_FLUSH) return -EINVAL;
            len = 1;
            break;
        case 5:
            if (w != I740_3D_NOP) return -EINVAL;
            len = 1;
            break;
        default:
            return -EINVAL;
        }
        if (len > I740_3D_MAX_INSN) return -EINVAL; /* must fit one 8 KiB batch buffer */
        at += len;
    }
    *state = s;
    return 0;
}

/* ---- fx-i740win: the window present (i740_3d_verify.h) ---------------- */
static int disjoint(uint64_t a, uint64_t a_end, uint64_t b, uint64_t b_end) { return a_end <= b || b_end <= a; }

static int screen_ok(const struct i740_3d_binding *b, const struct i740_3d_screen *s)
{
    uint64_t end, size = (uint64_t)b->pitch * b->height;
    if (!s->width || s->width > I740_3D_BLT_FIELD / 2u || !s->height || (s->offset & 1u) || (s->pitch & 1u) ||
        s->pitch < s->width * 2u ||
        s->pitch > I740_3D_BLT_FIELD || s->height > I740_3D_BLT_FIELD) return 0;
    end = (uint64_t)s->offset + (uint64_t)s->pitch * s->height;
    if (end > b->local_bytes) return 0;
    /* the screen is never one of the client's planes */
    return disjoint(s->offset, end, b->front, b->front + size) && disjoint(s->offset, end, b->back, b->back + size) &&
           disjoint(s->offset, end, b->depth, b->depth + size);
}

/* Byte offset of pixel (x, y) of a surface at base with pitch, as the packet carries it
 * (i740_accel.c: y * displayWidth * cpp + x * cpp); x, y already inside the surface. */
static int at_pixel(uint32_t word, unsigned base, unsigned pitch, uint64_t x, uint64_t y)
{
    return (uint64_t)word == (uint64_t)base + y * pitch + x * 2u;
}

int i740_3d_verify_window(const struct i740_3d_binding *b, const struct i740_3d_screen *s, unsigned plane,
                          const int32_t (*boxes)[4], unsigned count, int32_t ox, int32_t oy,
                          const uint32_t *p, unsigned dwords)
{
    if (!b || !s || !p || !binding_ok(b) || !screen_ok(b, s) || count > I740_3D_WINDOW_BOXES || (count && !boxes))
        return -EINVAL;
    if (plane != b->front && plane != b->back) return -EINVAL;
    if (dwords != 2u + 12u * count || p[0] != I740_3D_FLUSH || p[dwords - 1u] != I740_3D_FLUSH) return -EINVAL;
    for (unsigned i = 0; i < count; ++i) {
        const uint32_t *q = p + 1u + 12u * i;
        int64_t x1 = boxes[i][0], y1 = boxes[i][1], x2 = boxes[i][2], y2 = boxes[i][3];
        int64_t sx = x1 - ox, sy = y1 - oy;
        /* the box: non-empty, on the screen, inside the window's client area (the plane) */
        if (x1 < 0 || y1 < 0 || x1 >= x2 || y1 >= y2 || x2 > (int64_t)s->width || y2 > (int64_t)s->height ||
            sx < 0 || sy < 0 || sx + (x2 - x1) > (int64_t)b->width || sy + (y2 - y1) > (int64_t)b->height)
            return -EINVAL;
        /* the packet: the 12-dword 2D client header, GXcopy from a colour source address, top-down left-to-right */
        if (q[0] != I740_3D_BLT || q[2] || q[3] || q[4] || q[5] != I740_3D_BLT_COPY || q[6] || q[9] || q[10]) return -EINVAL;
        /* BR00: the destination pitch is the screen's, the source pitch the plane's, no other bit */
        if ((q[1] & ~((I740_3D_BLT_FIELD << 16) | I740_3D_BLT_FIELD)) || ((q[1] >> 16) & I740_3D_BLT_FIELD) != s->pitch ||
            (q[1] & I740_3D_BLT_FIELD) != b->pitch) return -EINVAL;
        /* BR08: the box's height and width in bytes */
        if ((q[11] & ~((I740_3D_BLT_FIELD << 16) | I740_3D_BLT_FIELD)) || (int64_t)(q[11] >> 16) != y2 - y1 ||
            (int64_t)(q[11] & I740_3D_BLT_FIELD) != (x2 - x1) * 2) return -EINVAL;
        /* BR06 source, BR07 destination */
        if (!at_pixel(q[7], plane, b->pitch, (uint64_t)sx, (uint64_t)sy) ||
            !at_pixel(q[8], s->offset, s->pitch, (uint64_t)x1, (uint64_t)y1)) return -EINVAL;
    }
    return 0;
}
