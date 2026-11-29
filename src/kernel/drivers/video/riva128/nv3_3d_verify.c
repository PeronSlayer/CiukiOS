/* SPDX-License-Identifier: MIT
 * CiukiOS D5 addition; independent of the client encoder, no floating point.
 * Sources for each rule: gpu-historical-ports.md, Round 14. */
#include "nv3_3d_verify.h"
#include <ciuki/abi.h>

static int pair(const struct nv3_3d_pair *p, uint32_t offset, uint32_t value)
{ return p->offset == offset && p->value == value; }

static int surface_ok(const struct nv3_3d_binding *b, const struct nv3_3d_surface *s)
{
    return s->pitch && !(s->pitch & 1u) && s->pitch / 2u >= b->width &&
           !(s->offset & 15u) &&
           (uint64_t)s->offset + (uint64_t)s->pitch * b->height <= b->ram_bytes;
}

/* IEEE binary32 to 16.16 fixed, floor and ceiling. Rejects NaN, Inf and
 * |v| >= 16384. Subnormals count as zero (ceiling one unit). */
static int fixed(uint32_t bits, int32_t *lo, int32_t *hi)
{
    unsigned sign = bits >> 31, exponent = (bits >> 23) & 0xffu;
    uint64_t mag, rem = 0;
    if (exponent == 0xffu || (exponent && exponent > 127u + 13u)) return -EINVAL;
    if (!exponent) { *lo = 0; *hi = (bits & 0x7fffffu) ? 1 : 0; return 0; }
    mag = (bits & 0x7fffffu) | 0x800000u;
    if (exponent >= 134u) mag <<= exponent - 134u;
    else {
        unsigned shift = 134u - exponent;
        if (shift >= 40u) { rem = mag; mag = 0; }
        else { rem = mag & ((1ull << shift) - 1u); mag >>= shift; }
    }
    if (!sign) { *lo = (int32_t)mag; *hi = (int32_t)(mag + (rem ? 1u : 0u)); }
    else { *lo = -(int32_t)(mag + (rem ? 1u : 0u)); *hi = -(int32_t)mag; }
    return 0;
}

static int finite(uint32_t bits) { return ((bits >> 23) & 0xffu) != 0xffu; }

static int texture(const struct nv3_3d_binding *b, const struct nv3_3d_pair *p)
{
    uint32_t offset = p[0].value, format = p[1].value;
    unsigned n = format >> 28;
    uint64_t footprint;
    /* NV03 textures are square: Utah mirrors bits 31:28 into 27:24; colour
     * format nibble 2 (ARGB4444) or 3 (RGB565); no other bits (riva_ctx.c,
     * riva_tex.c texFormat values 0x22300000, 0x44200000 ...). */
    if (n > 8 || ((format >> 24) & 0xfu) != n || (((format >> 20) & 0xfu) != 2 &&
        ((format >> 20) & 0xfu) != 3) || (format & 0xfffffu)) return -EINVAL;
    footprint = ((8ull << (2u * n)) + 2u) / 3u + 1u; /* 2 bytes/texel, all mip levels */
    if ((offset & 255u) || offset < b->texture_offset ||
        footprint > b->texture_bytes || offset - b->texture_offset > b->texture_bytes - footprint)
        return -EINVAL;
    return 0;
}

static int vertex(const struct nv3_3d_pair *p, struct nv3_3d_state *s)
{
    int32_t xl, xh, yl, yh;
    unsigned slot = p[0].value & 0xfu;
    for (unsigned i = 0; i < 8; ++i)
        if (p[i].offset != NV3_3D_VERTEX + 4u * i) return -EINVAL;
    if (p[0].value & 0xf000u) return -EINVAL; /* reserved bits 15:12 */
    if (fixed(p[2].value, &xl, &xh) || fixed(p[3].value, &yl, &yh)) return -EINVAL;
    if (p[4].value != 0x80000000u && p[4].value > 0x3f800000u) return -EINVAL; /* Z in [0,1] */
    if (!finite(p[5].value) || !finite(p[6].value) || !finite(p[7].value)) return -EINVAL;
    if ((p[5].value >> 31) && p[5].value != 0x80000000u) return -EINVAL; /* 1/w not negative */
    s->slot_x[slot] = xl; s->slot_x_hi[slot] = xh;
    s->slot_y[slot] = yl; s->slot_y_hi[slot] = yh;
    s->loaded |= (uint16_t)(1u << slot);
    return 0;
}

static int draw(const struct nv3_3d_binding *b, struct nv3_3d_state *s, uint32_t index)
{
    unsigned v[3] = {index & 0xfu, (index >> 4) & 0xfu, (index >> 8) & 0xfu};
    int64_t xmin, xmax, ymin, ymax;
    if (!s->surf3d || !s->texture) return -EINVAL;
    if (v[0] == v[1] || v[0] == v[2] || v[1] == v[2]) return -EINVAL;
    for (unsigned i = 0; i < 3; ++i)
        if (!(s->loaded & (1u << v[i]))) return -EINVAL;
    xmin = s->slot_x[v[0]]; ymin = s->slot_y[v[0]];
    xmax = s->slot_x_hi[v[0]]; ymax = s->slot_y_hi[v[0]];
    for (unsigned i = 1; i < 3; ++i) {
        if (s->slot_x[v[i]] < xmin) xmin = s->slot_x[v[i]];
        if (s->slot_x_hi[v[i]] > xmax) xmax = s->slot_x_hi[v[i]];
        if (s->slot_y[v[i]] < ymin) ymin = s->slot_y[v[i]];
        if (s->slot_y_hi[v[i]] > ymax) ymax = s->slot_y_hi[v[i]];
    }
    /* The drawn area is the bounding box clipped by the hardware clip; the
     * clip and the surface edge are the only limits the chip applies (the
     * unknown clip at stream start is the widest one). */
    {
        int64_t x1 = xmin < (int64_t)s->clip_x1 * 65536 ? (int64_t)s->clip_x1 * 65536 : xmin;
        int64_t y1 = ymin < (int64_t)s->clip_y1 * 65536 ? (int64_t)s->clip_y1 * 65536 : ymin;
        int64_t x2 = xmax > (int64_t)s->clip_x2 * 65536 ? (int64_t)s->clip_x2 * 65536 : xmax;
        int64_t y2 = ymax > (int64_t)s->clip_y2 * 65536 ? (int64_t)s->clip_y2 * 65536 : ymax;
        if (x1 >= x2 || y1 >= y2) return 0; /* nothing reaches the surface */
        /* the screen plane of a windowed client: floor/ceil of the clipped box inside one of the desktop's boxes */
        if (b->clip.active && s->colour_offset == b->front.offset &&
            !gpuhist_clip_contains(&b->clip, x1 >> 16, y1 >> 16, (x2 + 65535) >> 16, (y2 + 65535) >> 16))
            return -EINVAL;
        /* Pixel centres sit on half-integers; allow one pixel of guard. */
        if (x1 < -(int64_t)65536 || y1 < -(int64_t)65536 ||
            x2 > ((int64_t)b->width + 1) * 65536 || y2 > ((int64_t)b->height + 1) * 65536)
            return -EINVAL;
    }
    return 0;
}

static int rect_ok(const struct nv3_3d_binding *b, uint32_t xy, uint32_t wh)
{
    unsigned x = xy & 0xffffu, y = xy >> 16;
    unsigned w = wh & 0xffffu, h = wh >> 16;
    return w && h && x < b->width && y < b->height && w <= b->width - x && h <= b->height - y;
}

int nv3_3d_verify(const struct nv3_3d_binding *b, struct nv3_3d_state *state,
                  const struct nv3_3d_pair *p, unsigned pairs)
{
    struct nv3_3d_state s;
    unsigned at = 0;
    if (!b || !state || !p || !pairs || pairs > NV3_3D_MAX_PAIRS) return -EINVAL;
    if (!b->owner || !b->generation || b->bpp != 15 || !b->width || !b->height ||
        b->width > 1600 || b->height > 1200 || !b->ram_bytes || !surface_ok(b, &b->front) ||
        !surface_ok(b, &b->back) || !surface_ok(b, &b->depth) ||
        b->texture_offset >= b->ram_bytes || b->texture_bytes > b->ram_bytes - b->texture_offset)
        return -EINVAL;
    s = *state;
    if (!s.clip_known) {
        s.clip_x1 = s.clip_y1 = 0; s.clip_x2 = s.clip_y2 = 0x7fffu; s.clip_known = 1;
    }
    while (at < pairs) {
        unsigned left = pairs - at;
        const struct nv3_3d_pair *q = p + at;
        if (q->offset == NV3_3D_CLIP_TOPLEFT) {
            uint32_t tl, wh;
            if (left < 2 || q[1].offset != NV3_3D_CLIP_WIDTHHEIGHT) return -EINVAL;
            tl = q[0].value; wh = q[1].value;
            if ((tl & 0x80008000u) || (wh & 0x80008000u)) return -EINVAL;
            s.clip_x1 = tl & 0xffffu; s.clip_y1 = tl >> 16;
            s.clip_x2 = s.clip_x1 + (wh & 0xffffu); s.clip_y2 = s.clip_y1 + (wh >> 16);
            at += 2;
        } else if (q->offset == NV3_3D_ROP3) {
            if (!pair(q, NV3_3D_ROP3, 0xccu)) return -EINVAL; /* GXcopy only */
            at += 1;
        } else if (q->offset == NV3_3D_SET_OBJECT) {
            unsigned first = q->value;
            if (left < 5 || q[2].offset != NV3_3D_SET_OBJECT || q[1].offset != NV3_3D_SURFACE_OFFSET ||
                q[3].offset != NV3_3D_SURFACE_OFFSET || !pair(q + 4, NV3_3D_SET_OBJECT, NV3_3D_OBJ_TRIANGLE))
                return -EINVAL;
            if (first == NV3_3D_OBJ_SURF3D_COLOUR && q[2].value == NV3_3D_OBJ_SURF3D_DEPTH) {
                if ((q[1].value != b->front.offset && q[1].value != b->back.offset) ||
                    q[3].value != b->depth.offset) return -EINVAL;
                s.surf3d = 1; s.colour_offset = q[1].value; s.depth_offset = q[3].value;
            } else if (first == NV3_3D_OBJ_SURF2D_DST && q[2].value == NV3_3D_OBJ_SURF2D_SRC) {
                if ((q[1].value != b->front.offset && q[1].value != b->back.offset) ||
                    (q[3].value != b->front.offset && q[3].value != b->back.offset)) return -EINVAL;
                s.surf2d = 1; s.dst_offset = q[1].value; s.src_offset = q[3].value;
            } else return -EINVAL;
            at += 5;
        } else if (q->offset == NV3_3D_STATE) {
            if (left < 6) return -EINVAL;
            for (unsigned i = 0; i < 6; ++i)
                if (q[i].offset != NV3_3D_STATE + 4u * i) return -EINVAL;
            if (texture(b, q)) return -EINVAL;
            s.texture = 1;
            at += 6;
        } else if (q->offset == NV3_3D_VERTEX) {
            if (left < 8 || vertex(q, &s)) return -EINVAL;
            if (q[0].value & 0xff0u) {
                if (draw(b, &s, q[0].value)) return -EINVAL;
            }
            at += 8;
        } else if (q->offset == NV3_3D_BLT_SRC) {
            if (left < 3 || q[1].offset != NV3_3D_BLT_DST || q[2].offset != NV3_3D_BLT_SIZE ||
                !s.surf2d || s.dst_offset == s.src_offset) return -EINVAL;
            if (!rect_ok(b, q[0].value, q[2].value) ||
                !rect_ok(b, q[1].value, q[2].value)) return -EINVAL;
            if (b->clip.active && s.dst_offset == b->front.offset) {
                /* the blit goes through the clip object: the destination rectangle clipped by it */
                int64_t dx = q[1].value & 0xffffu, dy = q[1].value >> 16, dw = q[2].value & 0xffffu, dh = q[2].value >> 16;
                int64_t x1 = dx > (int64_t)s.clip_x1 ? dx : s.clip_x1, y1 = dy > (int64_t)s.clip_y1 ? dy : s.clip_y1;
                int64_t x2 = dx + dw < (int64_t)s.clip_x2 ? dx + dw : s.clip_x2, y2 = dy + dh < (int64_t)s.clip_y2 ? dy + dh : s.clip_y2;
                if (!gpuhist_clip_contains(&b->clip, x1, y1, x2, y2)) return -EINVAL;
            }
            at += 3;
        } else return -EINVAL;
    }
    *state = s;
    return 0;
}
