/* SPDX-License-Identifier: MIT
 * S3 ViRGE databook DB019-B (Aug 1996, S3 Incorporated; bitsavers components/s3/DB019-B_ViRGE_Integrated_3D_
 * Accelerator_Aug1996.pdf, SHA-256 d9caf3430ced5db7b7985b5ef3bc4a283c457c75f78026887e06e47d151cd602):
 * 15.4.5.2 and 19.4: S11.20 edges, bottom-to-top scanlines, 0xb53c..0xb57c colour/s3v_geometry packet;
 * 15.4.6 Z-buffering (16 bits per pixel at Z_BASE, Z_STRIDE bytes apart, compare in CMD_SET bits 22-20);
 * 15.4.8 texturing (TEX_BASE quadword aligned, SOURCE STRIDE in DEST_SRC_STR bits 11-0, level 0 is
 * 2^s square with s in CMD_SET bits 11-8, wrap in bit 26: with wrap off a texel outside the texture
 * comes from TEX_BDR_CLR, 15.4.8.3). Round 19: 15.4.5.1 and 19.4 "3D Line Draw" registers 0xb144..0xb17c
 * (3dGdY_dBdY, 3dAdY_dRdY, 3GS_BS, 3AS_RS, 3dZ, 3ZSTART, 3XEND0_END1, 3dX, 3XSTART, 3YSTART, 3YCNT) and the
 * 3D COMMAND 1000 of CMD_SET; DB019-B has no point primitive, a point is a 3D line of one scanline. Validate
 * every row before a caller may emit anything; no partially validated hardware writes. */
#include "s3v_verify.h"
#include <stdbool.h>

#define BASE_COMMAND 0x83000007u
#define BASE_LINE_COMMAND (BASE_COMMAND | (8u << 27)) /* the same colour-only word with 3D COMMAND 1000 */
#define HDR_LINE_STATE ((0xb0d4u << 14) | 12u)        /* 3DLINE Z_BASE..CMD_SET: the 12 state registers */
#define HDR_LINE_PACKET ((0xb144u << 14) | 15u)       /* 3dGdY_dBdY..3YCNT: the 15 line registers */

/* Fields of CMD_SET (19.4): AE 0, HC 1, DEST FORMAT 4-2, TEX CLR FORMAT 7-5, MIPMAP LEVEL SIZE 11-8,
 * TEX FLTR MODE 14-12, TB 16-15, FE 17, ABC 19-18, ZB COMP 22-20, ZUP 23, ZB MODE 25-24, TWE 26,
 * 3D COMMAND 30-27, 23D 31. */
#define F(cmd, hi, lo) (((cmd) >> (lo)) & ((1u << ((hi) - (lo) + 1u)) - 1u))

static int s3v_geometry(const uint32_t *r, unsigned width, unsigned height, int z_free)
{
    unsigned y = r[15], count = r[16];
    unsigned first = (count >> 16) & 0x7ffu, second = count & 0x7ffu;
    unsigned rows = first + second;
    /* r[6..8] are the Z registers (ZXD, ZYD, ZSTART, 19.4): free data when depth is on, zero otherwise */
    if (y >= height || (count & 0x7800f800u) || !rows || rows > y + 1 ||
        (r[4] & 0x80008000u) || (r[5] & 0x80008000u) ||
        (!z_free && (r[6] || r[7] || r[8])))
        return -22;
    int64_t limit = (int64_t)(width - 1) * 1048576;
    for (unsigned row = 0; row < rows; ++row) {
        int64_t major = (int32_t)r[14] + (int64_t)(int32_t)r[13] * row;
        int64_t minor = row < first ?
            (int32_t)r[12] + (int64_t)(int32_t)r[11] * row :
            (int32_t)r[10] + (int64_t)(int32_t)r[9] * (row - first);
        if (major < 0 || major > limit || minor < 0 || minor > limit)
            return -22;
        if ((count & 0x80000000u) ? major > minor : major < minor)
            return -22;
    }
    return 0;
}

/* r[0..14] are 0xb144..0xb17c. Colour deltas are free data (S8.7 attribute steps), the starts carry S = 0
 * (DB019-B 19.4), the Z registers are values only (the Z address comes from X/Y), 0xb154, 0xb160, 0xb164 and
 * 0xb168 are not line registers and stay zero. The line is drawn bottom to top: Y START is its largest y and Y
 * COUNT the scanlines (bit 31 is the direction); every scanline's X is XSTART + XDELTA * row in S11.20 and
 * the first/last scanline's end pixels are in 3XEND0_END1 (11-bit fields, the sign bits zero). Y is exact. X is
 * allowed to leave the surface by two pixels: Mesa's setup adds the half-pixel extension of an X-major line
 * (s3v_tritmp.h SET_LINE_DIR), and the CLIP registers, which the state block binds to the surface (or to the
 * window's box), are what the chip applies to every pixel it writes. */
static int s3v_line_geometry(const uint32_t *r, unsigned width, unsigned height)
{
    unsigned ystart = r[13], count = r[14] & 0x7ffu;
    if ((r[2] & 0x80008000u) || (r[3] & 0x80008000u) || r[4] || r[7] || r[8] || r[9] ||
        (r[6] & 0x80000000u) || (r[10] & 0xf800f800u) || (r[12] & 0x80000000u) ||
        (r[14] & 0x7ffff800u) || ystart >= height || ystart >= 0x800u || !count || count > ystart + 1)
        return -22;
    unsigned end0 = (r[10] >> 16) & 0x7ffu, end1 = r[10] & 0x7ffu;
    if (end0 > width || end1 > width) return -22;
    int64_t low = -(int64_t)2 * 1048576, high = ((int64_t)width + 2) * 1048576;
    for (unsigned row = 0; row < count; ++row) {
        int64_t x = (int64_t)(int32_t)r[12] + (int64_t)(int32_t)r[11] * row;
        if (x < low || x >= high) return -22;
    }
    return 0;
}

int gpuhist_s3v_verify_triangle(const uint32_t *copy, unsigned words,
                                unsigned width, unsigned height)
{
    if (!copy || words != 18 || !width || width > 1024 ||
        !height || height > 1024 || copy[0] != ((0xb53cu << 14) | 17u))
        return -22;
    return s3v_geometry(copy + 1, width, height, 0);
}

struct s3v_current {
    uint32_t cmd, tex_base, stride;  /* the live CMD_SET and the state registers a command reads */
    unsigned gw, gh;                 /* the destination extent geometry is relative to (DEST_BASE's corner) */
};

static bool s3v_overlaps(unsigned a, unsigned an, unsigned b, unsigned bn)
{
    return an && bn && a < b + bn && b < a + an;
}

/* The hardware reads texels only inside the 2^s square of level 0 (and the chain below it, whose levels
 * the chip stacks at SOURCE STRIDE rows apart, as Mesa's s3vSetTexImages lays them out); outside it a
 * wrap-off access returns TEX_BDR_CLR and a wrap-on one repeats the texture. The bound is the whole
 * chain of 2^(s+1) rows (one more than the levels need, for the neighbour texel of the last one). */
static int s3v_texture_extent(const struct gpuhist_s3v_binding *b, const struct s3v_current *c)
{
    unsigned s = F(c->cmd, 11, 8), format = F(c->cmd, 7, 5), filter = F(c->cmd, 14, 12);
    unsigned texel_bits = format == 0 ? 32 : format <= 2 ? 16 : 0;
    if (!b->texture_bytes || !texel_bits || s > 9 || filter == 5 || filter == 7) return -22;
    unsigned side = 1u << s, row = side * texel_bits / 8u;
    unsigned rows = filter <= 3 ? side * 2u : side;       /* M*TPP: a chain; 1TPP/4TPP: one level */
    if (!c->stride || c->stride < row || (c->stride & 7)) return -22;
    if (!c->tex_base || (c->tex_base & 7) || c->tex_base < b->texture_offset) return -22;
    uint64_t end = (uint64_t)c->tex_base + (uint64_t)rows * c->stride;
    if (end > (uint64_t)b->texture_offset + b->texture_bytes) return -22;
    return 0;
}

/* One CMD_SET value against the pinned grants; sets *textured and *z. */
static int s3v_command(const struct gpuhist_s3v_binding *b, uint32_t cmd, struct s3v_current *c, int *z)
{
    bool extended = b->depth_bytes || b->texture_bytes;
    if (!extended) {                       /* the colour-only grammar of round 13, exactly */
        *z = 0;
        c->cmd = cmd;
        return cmd == BASE_COMMAND || cmd == BASE_LINE_COMMAND ? 0 : -22;
    }
    unsigned op = F(cmd, 30, 27), zmode = F(cmd, 25, 24), abc = F(cmd, 19, 18);
    bool textured = op == 1 || op == 2 || op == 5 || op == 6;
    bool line = op == 8;                   /* 3D line: Gouraud colour, no texture (DB019-B 15.4.5.1) */
    if (!(cmd & 0x80000000u) || (cmd & 3u) != 3u || F(cmd, 4, 2) != 1 ||
        !(op == 0 || line || textured) ||
        (zmode != 0 && zmode != 3) ||                  /* MUX buffering (1, 2) keeps z in the colour words */
        (zmode == 0 && !b->depth_bytes) ||
        (F(cmd, 17, 17) && (op == 0 || line || abc == 3)))   /* DB019-B 19.4 FE: no fog with Gouraud or source alpha */
        return -22;
    c->cmd = cmd;
    *z = zmode == 0;
    if (textured) return s3v_texture_extent(b, c);
    return 0;
}

/* s[0] is the 0xb4d4 header, s[1..12] the twelve registers */
static int s3v_state(const struct gpuhist_s3v_binding *b, const uint32_t *s, struct s3v_current *c, int *z)
{
    bool extended = b->depth_bytes || b->texture_bytes;
    uint32_t zbase = b->depth_bytes ? b->depth_offset : 0;
    uint32_t stride = s[5] & 0xfffu;
    c->gw = b->width;
    c->gh = b->height;
    if (b->clip.active && !b->offset) {
        /* A windowed client drawing on the screen plane: DEST_BASE is the byte address of the window's corner
         * pixel, the clip registers are relative to it (DB019-B 19.4), and the screen rectangle they select
         * has to be inside one of the desktop's boxes. */
        uint32_t dest = s[2], l = s[3] >> 16, r = s[3] & 0xffffu, t = s[4] >> 16, bt = s[4] & 0xffffu;
        unsigned bx = (dest % b->pitch) / 2u, by = dest / b->pitch;
        if (s[1] != zbase || (dest % b->pitch) & 1u || bx >= b->width || by >= b->height ||
            l > r || t > bt || (s[5] >> 16) != b->pitch || (s[5] & 0xf000u) || s[6] != b->pitch ||
            !gpuhist_clip_contains(&b->clip, (int64_t)bx + l, (int64_t)by + t, (int64_t)bx + r + 1,
                                   (int64_t)by + bt + 1) ||
            (uint64_t)bx + r + 1 > b->width || (uint64_t)by + bt + 1 > b->height)
            return -22;
        c->gw = b->width - bx;
        c->gh = b->height - by;
    } else if (b->clip.active) {
        /* A windowed client's own back buffer: DEST_BASE is the pinned plane and the clip any rectangle of it
         * (Mesa programs the window's size, 0..w-1 by 0..h-1). Nothing here reaches the screen: the kernel's
         * copy into the window's boxes is the swap. */
        uint32_t l = s[3] >> 16, r = s[3] & 0xffffu, t = s[4] >> 16, bt = s[4] & 0xffffu;
        if (s[1] != zbase || s[2] != b->offset || l > r || t > bt || r >= b->x2 || bt >= b->y2 ||
            l < b->x1 || t < b->y1 || (s[5] >> 16) != b->pitch || (s[5] & 0xf000u) || s[6] != b->pitch)
            return -22;
    } else if (s[1] != zbase || s[2] != b->offset || s[3] != ((b->x1 << 16) | (b->x2 - 1)) ||
        s[4] != ((b->y1 << 16) | (b->y2 - 1)) || (s[5] >> 16) != b->pitch || (s[5] & 0xf000u) ||
        s[6] != b->pitch)
        return -22;
    if (!extended) {
        if (s[5] & 0xffffu) return -22;
        for (unsigned i = 7; i < 12; ++i) if (s[i]) return -22;
        return s3v_command(b, s[12], c, z);
    }
    /* Border/fog/colour registers carry colours (24 bits, bits 31-24 reserved), never addresses. */
    if ((s[8] | s[9] | s[10] | s[11]) & 0xff000000u) return -22;
    if (!b->texture_bytes) {
        if (s[5] & 0xffffu || s[7] || s[8]) return -22;
    } else {
        /* TEX_BASE is an address: zero (unused) or a quadword inside the pinned heap; the SOURCE STRIDE
         * is a multiple of eight. Both are bounded again whenever a textured command is live. */
        if ((stride & 7) || (s[7] && ((s[7] & 7) || s[7] < b->texture_offset ||
                                       s[7] >= b->texture_offset + b->texture_bytes)))
            return -22;
    }
    c->tex_base = s[7];
    c->stride = stride;
    return s3v_command(b, s[12], c, z);
}

int gpuhist_s3v_verify_stream(const struct gpuhist_s3v_binding *b,
                            const uint32_t *copy, unsigned words)
{
    /* Original s3vRenderPrimitive: twelve contiguous state registers from
     * 0xb4d4 to 0xb500. S3 databook 19.4; s3v_regs.h command definitions.
     * Without grants: colour-only, autoexecute, hardware clip, 1555, no texture/fog/alpha/Z and
     * all disabled address registers zero instead of inherited state. With grants: the extents
     * of the pinned depth buffer and texture heap bind the same registers (s3v_state() and s3v_command()). */
    if (!b || !copy || words < 29 || words > 16384 ||   /* state block + one 3D line (16) is the shortest stream */
        !b->owner || !b->generation || b->owner != b->surface_owner ||
        b->generation != b->surface_generation || b->device != 0x5631 ||
        !b->width || !b->height || b->width > 1024 || b->height > 1024 ||
        b->cpp != 2 || b->pitch < b->width * 2 || b->pitch > 4096 ||
        (b->pitch & 7) || (b->offset & 7) || b->offset >= 0x400000 ||
        !b->bytes || (uint64_t)b->pitch * b->height > b->bytes ||
        /* Original DDX/physical cursor owns the final 1 KiB of VRAM.
         * A retained surface descriptor cannot grant those bytes to 3D. */
        b->framebuffer_bytes <= 1024 || b->framebuffer_bytes > 0x400000 ||
        b->offset > b->framebuffer_bytes - 1024 ||
        b->bytes > b->framebuffer_bytes - 1024 - b->offset ||
        b->x1 >= b->x2 || b->y1 >= b->y2 || b->x2 > b->width || b->y2 > b->height)
        return -22;
    unsigned limit = b->framebuffer_bytes - 1024;
    if (b->depth_bytes) {
        /* 16 bits per pixel, Z_STRIDE equal to the colour stride at 16 bpp (DB019-B 19.4 Z_STRIDE) */
        if ((b->depth_offset & 7) || b->depth_offset >= limit ||
            (uint64_t)b->pitch * b->height > b->depth_bytes || b->depth_bytes > limit - b->depth_offset ||
            s3v_overlaps(b->depth_offset, b->depth_bytes, b->offset, b->bytes))
            return -22;
    } else if (b->depth_offset) return -22;
    if (b->texture_bytes) {
        if ((b->texture_offset & 7) || b->texture_offset >= limit || b->texture_bytes > limit - b->texture_offset ||
            s3v_overlaps(b->texture_offset, b->texture_bytes, b->offset, b->bytes) ||
            s3v_overlaps(b->texture_offset, b->texture_bytes, b->depth_offset, b->depth_bytes))
            return -22;
    } else if (b->texture_offset) return -22;
    struct s3v_current c = {0, 0, 0, 0, 0};
    int z = 0;
    if ((copy[0] != ((0xb4d4u << 14) | 12u) && copy[0] != HDR_LINE_STATE) || s3v_state(b, copy, &c, &z)) return -22;
    unsigned triangles = 0;
    for (unsigned at = 13; at < words;) {
        if (copy[at] == ((0xb500u << 14) | 1u)) {
            /* The original CMDCHANGE emits this complete command record. */
            if (words - at < 2) return -22;
            if (b->depth_bytes || b->texture_bytes) {
                if (s3v_command(b, copy[at + 1], &c, &z)) return -22;
            } else if (copy[at + 1] != BASE_COMMAND && copy[at + 1] != BASE_LINE_COMMAND) return -22;
            c.cmd = copy[at + 1];
            at += 2;
        } else if (copy[at] == ((0xb4d4u << 14) | 12u) || copy[at] == HDR_LINE_STATE) {
            /* A new state block (s3vStartPrimitive after a state change): the same checks, in full. */
            if (words - at < 13 || s3v_state(b, copy + at, &c, &z)) return -22;
            at += 13;
        } else if (copy[at] == HDR_LINE_PACKET) {
            /* A 3D line, or a point (a line of one scanline), under a live 3D LINE command only: the engine
             * reads the line registers for that command (DB019-B 15.4.3), never under a triangle's. */
            if (words - at < 16 || F(c.cmd, 30, 27) != 8 || s3v_line_geometry(copy + at + 1, c.gw, c.gh))
                return -22;
            ++triangles;
            at += 16;
        } else if (copy[at] == ((0xb504u << 14) | 31u) && (b->texture_bytes)) {
            /* Textured packet: BASEV..USTART (14 UV/W/D registers, values only) then the colour and
             * s3v_geometry registers of the plain triangle. */
            if (words - at < 32 || F(c.cmd, 30, 27) == 8 ||
                s3v_geometry(copy + at + 1 + 14, c.gw, c.gh, z)) return -22;
            ++triangles;
            at += 32;
        } else {
            if (words - at < 18 || copy[at] != ((0xb53cu << 14) | 17u) || F(c.cmd, 30, 27) == 8 ||
                s3v_geometry(copy + at + 1, c.gw, c.gh, z))
                return -22;
            ++triangles;
            at += 18;
        }
    }
    return triangles ? 0 : -22;
}
