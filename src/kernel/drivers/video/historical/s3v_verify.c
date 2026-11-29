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
/* Round 21 (lead decision 4): the client's own hardware clear, a 2D Rectangle Fill (DB019-B 15.4.4.2) as the 16-word packet
 * 0xa4d4 .. 0xa50c that Mesa 6.5.3's s3vDDClear emits. AE | HC | DEST FORMAT 001 (16 bpp) | DE | MP (bit 8, "must be set to 1
 * for a rectangle fill") | ROP 0xF0 (P: no source; "the pattern value is forced to a 1", the pattern foreground colour is the
 * fill) | XP | YP (BitBLT directions, ignored by a fill) | 2D COMMAND 0010 (CMD_SET, 19.4). */
#define HDR_FILL ((0xa4d4u << 14) | 15u)
#define FILL_COMMAND (0x01u | 0x02u | 0x04u | 0x20u | 0x100u | (0xF0u << 17) | (0x3u << 25) | (0x2u << 27))
#define FILL_WORDS 16u

/* Fields of CMD_SET (19.4): AE 0, HC 1, DEST FORMAT 4-2, TEX CLR FORMAT 7-5, MIPMAP LEVEL SIZE 11-8,
 * TEX FLTR MODE 14-12, TB 16-15, FE 17, ABC 19-18, ZB COMP 22-20, ZUP 23, ZB MODE 25-24, TWE 26,
 * 3D COMMAND 30-27, 23D 31. */
#define F(cmd, hi, lo) (((cmd) >> (lo)) & ((1u << ((hi) - (lo) + 1u)) - 1u))

/* Round 26 (lead decision 1), the edge rule upstream sends and relies on. Mesa 6.5.3's s3v driver places every vertex at
 * x = win.x * 2^20 and y = drawable height - win.y (s3v_tritmp.h SET_VERT, SET_LINE_VERT: integer y, truncated), so a
 * primitive that reaches the right edge of the drawable has an edge at x = width and one that reaches its bottom has
 * Y START = height, one past the last row; it always sets HW_CLIP_ON in CMD_SET (s3v_context.c, vmesa->CMD) and binds
 * CLIP_L_R/CLIP_T_B to the drawable, 0..w-1 by 0..h-1 (s3v_state.c s3vUpdateClipping, written by s3v_render.c/
 * s3v_tris.c in every state block). The X.Org s3virge DDX relies on the same registers: it programs CLIP_L_R/CLIP_T_B
 * for the whole screen (s3v_accel.c, xf86-video-s3virge 1.10.4, CLIP_L_R = 0 << 16 | Width) and cuts the leading pixels
 * of CPU-to-screen transfers with CLIP_L_R = (x + skipleft) << 16 | 0xffff (LEFT_EDGE_CLIPPING). DB019-B 19.4: CLIP_L_R
 * bits 10-0 "pixel position of the last pixel to be drawn on each line", CLIP_T_B bits 10-0 "line position of the last
 * line to be drawn", effective when CMD_SET bit 1 (HC) is set; 15.4.5.2: rendering starts "at the first scan line at or
 * above the starting (bottom) vertex". Every stream this verifier admits has HC set (BASE_COMMAND and the extended
 * grammar's (cmd & 3) == 3) and a state block whose CLIP registers are the surface, the window's box inside the
 * desktop's boxes, or a rectangle of the client's own plane (s3v_state), so the one column/row past the surface that
 * upstream sends is clipped by the hardware: X up to width (the right edge is exclusive: a span ends before it) and
 * Y START up to height are admitted, nothing further. `clipped` says a verified state block bound CLIP; the standalone
 * packet check (gpuhist_s3v_verify_triangle, no state block) keeps the strict surface bound. Exact-chip item in
 * docs/design/hardware-support-ledger.md. */
static int s3v_geometry(const uint32_t *r, unsigned width, unsigned height, int z_free, bool clipped)
{
    unsigned y = r[15], count = r[16];
    unsigned first = (count >> 16) & 0x7ffu, second = count & 0x7ffu;
    unsigned rows = first + second;
    /* r[6..8] are the Z registers (ZXD, ZYD, ZSTART, 19.4): free data when depth is on, zero otherwise */
    unsigned edge = clipped ? 0u : 1u;   /* one past the surface only under a verified CLIP */
    if (y > height - edge || (count & 0x7800f800u) || !rows || rows > y + 1 ||
        (r[4] & 0x80008000u) || (r[5] & 0x80008000u) ||
        (!z_free && (r[6] || r[7] || r[8])))
        return -22;
    int64_t limit = (int64_t)(width - edge) * 1048576;   /* round 26: the right edge is exclusive, clipped by CLIP_L_R */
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
 * the first/last scanline's end pixels are in 3XEND0_END1 (11-bit fields, the sign bits zero). Y is exact. Round 20
 * (lead decision 4): X is STRICT. DB019-B 15.4.5.1 and the 3D line registers of 19.4 (3XEND0_END1: "x coordinate
 * (in pixels) of the first/last pixel to be drawn ... Bits 15-11 are sign bits and must be 0's"; 3XSTART: "S must
 * be 0") state no margin around the surface for a 3D line: the half-pixel extension of an X-major line appears in
 * the databook only for the 2D line (MMA9xx, X START = (x1 << 20) + (X DELTA/2)), which the driver programs. So
 * every scanline's X and both end pixels must lie inside the surface, as the triangle's do; a line Mesa 6.5.3
 * (s3v_tritmp.h SET_LINE_DIR) extends past the edge is refused whole (hardware item in the ledger). The CLIP
 * registers, bound to the surface (or the window's box) by the state block, still apply to every pixel.
 * Round 26 (lead decision 1, above s3v_geometry): the same one column and row past the surface that SET_LINE_VERT sends
 * for a line touching the right or bottom edge (x = width, end pixel = width, Y START = height) is admitted and left
 * to CLIP_L_R/CLIP_T_B; nothing beyond it (the half-pixel X-major extension past that column stays refused). */
static int s3v_line_geometry(const uint32_t *r, unsigned width, unsigned height)
{
    unsigned ystart = r[13], count = r[14] & 0x7ffu;
    if ((r[2] & 0x80008000u) || (r[3] & 0x80008000u) || r[4] || r[7] || r[8] || r[9] ||
        (r[6] & 0x80000000u) || (r[10] & 0xf800f800u) || (r[12] & 0x80000000u) ||
        (r[14] & 0x7ffff800u) || ystart > height || ystart >= 0x800u || !count || count > ystart + 1)
        return -22;
    unsigned end0 = (r[10] >> 16) & 0x7ffu, end1 = r[10] & 0x7ffu;
    if (end0 > width || end1 > width) return -22;
    int64_t limit = (int64_t)width * 1048576;
    for (unsigned row = 0; row < count; ++row) {
        int64_t x = (int64_t)(int32_t)r[12] + (int64_t)(int32_t)r[11] * row;
        if (x < 0 || x > limit) return -22;
    }
    return 0;
}

int gpuhist_s3v_verify_triangle(const uint32_t *copy, unsigned words,
                                unsigned width, unsigned height)
{
    if (!copy || words != 18 || !width || width > 1024 ||
        !height || height > 1024 || copy[0] != ((0xb53cu << 14) | 17u))
        return -22;
    return s3v_geometry(copy + 1, width, height, 0, false);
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
static int s3v_command_checked(const struct gpuhist_s3v_binding *b, uint32_t cmd, struct s3v_current *c, int *z,
                               bool texture_extent);
static int s3v_command(const struct gpuhist_s3v_binding *b, uint32_t cmd, struct s3v_current *c, int *z)
{
    return s3v_command_checked(b, cmd, c, z, true);
}
static int s3v_command_checked(const struct gpuhist_s3v_binding *b, uint32_t cmd, struct s3v_current *c, int *z,
                               bool texture_extent)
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
    if (textured && texture_extent) return s3v_texture_extent(b, c);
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

/* A rectangle fill of the client's OWN surfaces (DB019-B 15.4.4.2, 19.4): the colour plane this binding draws to or its
 * depth plane (the same pitch, 16 bits per pixel), never the screen plane of a windowed client (those pixels are the
 * desktop's, inside its boxes only: the kernel's own copy is the swap) and never any other address. The source is not
 * read by a ROP without source, so SRC_BASE and the source XY stay zero; the hardware clip (HC) is the memory bound,
 * so its rectangle must lie inside the surface's own extent; the strides are the plane's pitch; the pattern registers
 * and the colours are data ("forced to a 1": the foreground colour, bits 15-0, is the fill); RWIDTH_HEIGHT and RDEST_XY
 * keep their reserved bits clear. p[0] is the header. */
static int s3v_fill(const struct gpuhist_s3v_binding *b, const uint32_t *p)
{
    uint32_t dest = p[2], l = p[3] >> 16, r = p[3] & 0xffffu, t = p[4] >> 16, bt = p[4] & 0xffffu;
    bool colour = dest == b->offset, depth = b->depth_bytes && dest == b->depth_offset;
    if (p[0] != HDR_FILL || p[1] || p[12] != FILL_COMMAND || (p[13] & 0xf800f800u) || p[14] || (p[15] & 0xf800f800u) ||
        (!colour && !depth) || (colour && !b->offset && b->clip.active) ||
        l > r || t > bt || l < b->x1 || t < b->y1 || r >= b->x2 || bt >= b->y2 ||
        (p[5] >> 16) != b->pitch || (p[5] & 0xffffu) != b->pitch)
        return -22;
    return 0;
}

int gpuhist_s3v_verify_stream(const struct gpuhist_s3v_binding *b,
                            const uint32_t *copy, unsigned words)
{
    /* Original s3vRenderPrimitive: twelve contiguous state registers from
     * 0xb4d4 to 0xb500. S3 databook 19.4; s3v_regs.h command definitions.
     * Without grants: colour-only, autoexecute, hardware clip, 1555, no texture/fog/alpha/Z and
     * all disabled address registers zero instead of inherited state. With grants: the extents
     * of the pinned depth buffer and texture heap bind the same registers (s3v_state() and s3v_command()). */
    if (!b || !copy || words < 2 || words > 16384 ||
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
    /* Round 20: Mesa 6.5.3's s3vDDUpdateHWState writes a changed command word as a record of its own before the
     * next primitive's state block (CMDCHANGE, s3v_state.c), so a real stream may begin with such records. The
     * 3D command register only selects what the NEXT triangle packet does and nothing draws until one is written,
     * which this grammar admits only after a state block; the state block then restates the register (its last
     * word), so the prologue is dead state, but each value still has to be a command word of the grammar (its
     * texture extent is judged with the state block that carries the texture base). */
    unsigned first = 0;
    for (;;) {
        if (first + 2 <= words && copy[first] == ((0xb500u << 14) | 1u)) {
            struct s3v_current scratch = {0, 0, 0, 0, 0};
            int zscratch = 0;
            if (b->depth_bytes || b->texture_bytes) {
                if (s3v_command_checked(b, copy[first + 1], &scratch, &zscratch, false)) return -22;
            } else if (copy[first + 1] != BASE_COMMAND && copy[first + 1] != BASE_LINE_COMMAND) return -22;
            first += 2;
        } else if (first < words && copy[first] == HDR_FILL) {
            /* round 21: the hardware clears of glClear come first in a frame's stream */
            if (words - first < FILL_WORDS || s3v_fill(b, copy + first)) return -22;
            first += FILL_WORDS;
        } else break;
    }
    /* a stream of command records only (a flush at the boundary of a software clear) draws nothing */
    if (first == words) return 0;
    /* fx-gpuhist round 28: a state block with no primitive after it is admitted too (dead state, checked in full). Mesa
     * 6.5.3's s3vStartPrimitive (s3v_render.c, s3v_tris.c) writes the state block before the triangle function runs, and
     * that function drops the triangles it cannot describe after it (s3v_tritmp.h `if (dy02 == 0) return;`, the backface
     * cull, and the client's crossed-edge drop of round 28), so a flush can end a stream with a state block and no
     * primitive. It draws nothing: the grammar requires AE in the CMD_SET word that ends every state block, and with AE
     * set a 3D command runs only when the highest register of its set is written, TY01_Y12 for a triangle and 3YCNT for a
     * line (DB019-B 15.4.3 "Autoexecute" and 19.4 CMD_SET bit 0, p. 19-29/19-30); the next stream that draws begins with
     * its own state block, as before. Round 19 refused such a stream ("a stream of state only is not a submission");
     * the round 27 WineD3D run's dropped sliver showed the upstream case. */
    if (words - first < 13 ||      /* a whole state block */
        (copy[first] != ((0xb4d4u << 14) | 12u) && copy[first] != HDR_LINE_STATE) ||
        s3v_state(b, copy + first, &c, &z))
        return -22;
    /* Round 20: Mesa 6.5.3's triangle template writes the three Z registers of every primitive (ZXD, ZYD, ZSTART,
     * DB019-B 19.4: values only, the Z address comes from the pixel's X/Y and Z_BASE) whatever the Z mode, a
     * disabled one (ZBM 11) included, and the chip ignores them then. With a depth buffer or a texture heap
     * granted they are data in every mode; the colour-only grammar of round 13 keeps its zero rule. */
    for (unsigned at = first + 13; at < words;) {
        int z_regs = z || b->depth_bytes || b->texture_bytes;
        if (copy[at] == ((0xb500u << 14) | 1u)) {
            /* The original CMDCHANGE emits this complete command record. */
            if (words - at < 2) return -22;
            if (b->depth_bytes || b->texture_bytes) {
                if (s3v_command(b, copy[at + 1], &c, &z)) return -22;
            } else if (copy[at + 1] != BASE_COMMAND && copy[at + 1] != BASE_LINE_COMMAND) return -22;
            c.cmd = copy[at + 1];
            at += 2;
        } else if (copy[at] == HDR_FILL) {
            /* a clear between two primitives (a glClear after the frame's last draw): the 3D state is not touched by a 2D command */
            if (words - at < FILL_WORDS || s3v_fill(b, copy + at)) return -22;
            at += FILL_WORDS;
        } else if (copy[at] == ((0xb4d4u << 14) | 12u) || copy[at] == HDR_LINE_STATE) {
            /* A new state block (s3vStartPrimitive after a state change): the same checks, in full. */
            if (words - at < 13 || s3v_state(b, copy + at, &c, &z)) return -22;
            at += 13;
        } else if (copy[at] == HDR_LINE_PACKET) {
            /* A 3D line, or a point (a line of one scanline), under a live 3D LINE command only: the engine
             * reads the line registers for that command (DB019-B 15.4.3), never under a triangle's. */
            if (words - at < 16 || F(c.cmd, 30, 27) != 8 || s3v_line_geometry(copy + at + 1, c.gw, c.gh))
                return -22;
            at += 16;
        } else if (copy[at] == ((0xb504u << 14) | 31u) && (b->texture_bytes)) {
            /* Textured packet: BASEV..USTART (14 UV/W/D registers, values only) then the colour and
             * s3v_geometry registers of the plain triangle. */
            if (words - at < 32 || F(c.cmd, 30, 27) == 8 ||
                s3v_geometry(copy + at + 1 + 14, c.gw, c.gh, z_regs, true)) return -22;
            at += 32;
        } else {
            if (words - at < 18 || copy[at] != ((0xb53cu << 14) | 17u) || F(c.cmd, 30, 27) == 8 ||
                s3v_geometry(copy + at + 1, c.gw, c.gh, z_regs, true))
                return -22;
            at += 18;
        }
    }
    return 0;
}

/* ---- the kernel-composed swap (round 20, decision 6) ----------------------------------------------------- */
#define HDR_SWAP ((0xa4d4u << 14) | 15u)   /* the same packet shape as HDR_FILL (the owner repeats this spelling) */
/* AE | HC | DEST FORMAT 001 (16 bpp) | DE | ROP 0xCC (SRCCOPY) | XP | YP, 2D COMMAND 0000 (BitBLT): DB019-B
 * 19.x CMD_SET bits 0, 1, 4-2, 5, 24-17, 25, 26. Mesa's s3vSwapBuffers also sets ITA/FDO (bits 10-12), which
 * DB019-B restricts to image transfers: they are left clear (the source is video memory, IDS = 0). */
#define SWAP_COMMAND (0x01u | 0x02u | 0x04u | 0x20u | (0xCCu << 17) | (0x3u << 25))

static bool s3v_swap_binding(const struct gpuhist_s3v_binding *b)
{
    if (!b || !b->swap_source || !b->owner || !b->generation || b->owner != b->surface_owner ||
        b->generation != b->surface_generation || b->device != 0x5631 || !b->width || !b->height ||
        b->width > 1024 || b->height > 1024 || b->cpp != 2 || b->pitch < b->width * 2 || b->pitch > 4096 ||
        (b->pitch & 7) || b->offset || (b->swap_source & 7) || b->framebuffer_bytes <= 1024 ||
        b->framebuffer_bytes > 0x400000 || (uint64_t)b->pitch * b->height > b->bytes ||
        b->swap_source < b->bytes || b->swap_source > b->framebuffer_bytes - 1024 ||
        (uint64_t)b->pitch * b->height > b->framebuffer_bytes - 1024 - b->swap_source)
        return false;
    return true;
}

int gpuhist_s3v_swap_compose(const struct gpuhist_s3v_binding *b, const int32_t box[4],
                             uint32_t out[GPUHIST_S3V_SWAP_WORDS])
{
    if (!out || !box || !s3v_swap_binding(b)) return -22;
    if (box[0] < 0 || box[1] < 0 || box[0] >= box[2] || box[1] >= box[3] ||
        (int64_t)box[2] > (int64_t)b->width || (int64_t)box[3] > (int64_t)b->height ||
        !gpuhist_clip_contains(&b->clip, box[0], box[1], box[2], box[3]))
        return -22;
    /* the source rectangle (the box minus the window's origin) must lie inside the back plane */
    int64_t sx = (int64_t)box[0] - b->swap_x, sy = (int64_t)box[1] - b->swap_y;
    if (sx < 0 || sy < 0 || sx + (box[2] - box[0]) > (int64_t)b->width || sy + (box[3] - box[1]) > (int64_t)b->height)
        return -22;
    uint32_t x1 = (uint32_t)box[0], y1 = (uint32_t)box[1], x2 = (uint32_t)box[2], y2 = (uint32_t)box[3];
    uint32_t w[GPUHIST_S3V_SWAP_WORDS] = {HDR_SWAP,
        b->swap_source,                         /* SRC_BASE: the back plane's 0,0 pixel */
        0,                                      /* DEST_BASE: the screen */
        (x1 << 16) | (x2 - 1),                  /* CLIP_L_R: first and last pixel */
        (y1 << 16) | (y2 - 1),                  /* CLIP_T_B */
        (b->pitch << 16) | b->pitch,            /* DEST_SRC_STR */
        0xffffffffu, 0xffffffffu, 0, 0, 0, 0,   /* patterns and colours (ROP 0xCC reads none of them) */
        SWAP_COMMAND,
        ((x2 - x1 - 1) << 16) | (y2 - y1),      /* RWIDTH_HEIGHT: width - 1, height (DB019-B) */
        ((uint32_t)sx << 16) | (uint32_t)sy,    /* RSRC_XY: the back plane's own pixel (window origin 0,0) */
        (x1 << 16) | y1};                       /* RDEST_XY */
    for (unsigned i = 0; i < GPUHIST_S3V_SWAP_WORDS; ++i) out[i] = w[i];
    return 0;
}

int gpuhist_s3v_verify_swap(const struct gpuhist_s3v_binding *b, const uint32_t *words, unsigned count)
{
    if (!words || !count || count > GPUHIST_S3V_SWAP_MAX_WORDS || count % GPUHIST_S3V_SWAP_WORDS ||
        !s3v_swap_binding(b))
        return -22;
    for (unsigned at = 0; at < count; at += GPUHIST_S3V_SWAP_WORDS) {
        const uint32_t *p = words + at;
        /* The rectangle the packet names, from its own registers; the canonical packet of that box must be
         * the packet, word for word (no reserved bit, no other register, no other base, no other command). */
        uint32_t x1 = p[15] >> 16, y1 = p[15] & 0xffffu, wm1 = p[13] >> 16, h = p[13] & 0xffffu;
        if (x1 >= 0x800u || y1 >= 0x800u || wm1 >= 0x800u || !h || h >= 0x800u) return -22;
        int32_t box[4] = {(int32_t)x1, (int32_t)y1, (int32_t)(x1 + wm1 + 1), (int32_t)(y1 + h)};
        uint32_t expect[GPUHIST_S3V_SWAP_WORDS];
        if (gpuhist_s3v_swap_compose(b, box, expect)) return -22;
        for (unsigned i = 0; i < GPUHIST_S3V_SWAP_WORDS; ++i) if (p[i] != expect[i]) return -22;
    }
    return 0;
}
