/* SPDX-License-Identifier: MIT
 * CiukiOS addition (no upstream Mesa i740 driver exists): Intel740 instruction
 * encoder, vertex packing and texture strip layout for the Mesa 6.5.3 i740
 * renderer, from docs/design/i740-3d-commands.md. Header-only so the renderer,
 * its host probes and the kernel verifier tests encode identically. */
#ifndef CIUKI_I740_HW_H
#define CIUKI_I740_HW_H
#include <stdint.h>
#include <string.h>

#define I740_FLUSH 0x80080000u
#define I740_NOP 0xA0000000u
#define I740_BLT 0x6000000Au
#define I740_BLT_FILL 0x010C00F0u
#define I740_BLT_COPY 0x000000CCu
#define I740_REC_TEXTURE 0x80u
#define I740_REC_COLOUR 0x81u
#define I740_REC_DEPTH 0x83u
#define I740_REC_FOG 0x84u
#define I740_KIND_TRIANGLES 0u
#define I740_KIND_LINES 1u
#define I740_VERTEX_DWORDS 8u
#define I740_NREGS 0x27u

/* registers (docs: State registers) */
enum {
    I740_R_DITHER = 0x00, I740_R_ZTEST = 0x03, I740_R_ZMODE = 0x04, I740_R_ATEST = 0x05,
    I740_R_BLEND = 0x06, I740_R_FOG = 0x07, I740_R_SPECULAR = 0x08, I740_R_STIPPLE = 0x09, I740_R_MIPMODE = 0x0a,
    I740_R_TEXTURE = 0x0d, I740_R_ADDRU = 0x0e, I740_R_ADDRV = 0x0f, I740_R_MINF = 0x10,
    I740_R_MAGF = 0x11, I740_R_TEXBLEND = 0x12, I740_R_MIPAUX = 0x13, I740_R_SRCBLEND = 0x15,
    I740_R_DSTBLEND = 0x16, I740_R_ZFUNC = 0x18, I740_R_AREF = 0x19, I740_R_AFUNC = 0x1a
};
/* D3D-numbered values the chip takes (docs) */
enum { I740_CMP_NEVER = 1, I740_CMP_LESS, I740_CMP_EQUAL, I740_CMP_LEQUAL, I740_CMP_GREATER,
       I740_CMP_NOTEQUAL, I740_CMP_GEQUAL, I740_CMP_ALWAYS };
enum { I740_BF_ZERO = 1, I740_BF_ONE, I740_BF_SRCCOLOR, I740_BF_INVSRCCOLOR, I740_BF_SRCALPHA,
       I740_BF_INVSRCALPHA, I740_BF_DSTALPHA, I740_BF_INVDSTALPHA, I740_BF_DSTCOLOR,
       I740_BF_INVDSTCOLOR, I740_BF_SRCALPHASAT };
enum { I740_TB_REPLACE = 0, I740_TB_DECAL = 2, I740_TB_MODULATE = 3 };
enum { I740_ADDR_WRAP = 1, I740_ADDR_CLAMP = 3 };
enum { I740_FILT_NEAREST = 1, I740_FILT_LINEAR = 2, I740_FILT_MIP_NEAREST = 3, I740_FILT_MIP_LINEAR = 4 };
/* texture formats (record word 2, bits 31:16) and layouts (bits 15:0) */
#define I740_TF_RGB565 0x028Cu
#define I740_TF_ARGB4444 0x0294u
#define I740_TF_CI8_565 0x028Bu
#define I740_TF_CI8_4444 0x0293u
#define I740_TF_CI4_4444 0x0312u
#define I740_TL_WIDE 0x0100u
#define I740_TL_TALL 0x0300u

static const uint16_t i740_default_regs[I740_NREGS] = {
    [0x00] = 0x000f, [0x04] = 2, [0x0a] = 4, [0x0e] = 1, [0x0f] = 1, [0x10] = 1, [0x11] = 1,
    [0x12] = 3, [0x13] = 0x78, [0x15] = 2, [0x16] = 1, [0x17] = 1, [0x18] = 2, [0x1a] = 8,
    [0x1b] = 3, [0x1e] = 2, [0x20] = 1,
};

struct i740_emit {
    uint32_t *buf;
    unsigned room, n;
    int overflow;
};
static inline void i740_emit_init(struct i740_emit *e, uint32_t *buf, unsigned room)
{ e->buf = buf; e->room = room; e->n = 0; e->overflow = 0; }
static inline uint32_t *i740_emit_reserve(struct i740_emit *e, unsigned dwords)
{
    if (e->overflow || dwords > e->room - e->n) { e->overflow = 1; return 0; }
    e->n += dwords;
    return e->buf + e->n - dwords;
}
static inline void i740_emit_word(struct i740_emit *e, uint32_t w)
{ uint32_t *p = i740_emit_reserve(e, 1); if (p) *p = w; }
static inline void i740_emit_flush(struct i740_emit *e) { i740_emit_word(e, I740_FLUSH); }
static inline void i740_emit_reg(struct i740_emit *e, unsigned rr, unsigned v)
{ i740_emit_word(e, 0x20000000u | (rr & 0x7fu) << 16 | (v & 0xffffu)); }
static inline uint32_t i740_colour_info(unsigned pitch, unsigned height)
{
    return ((((height + 3u) & ~3u) << 7) - 0x200u) | ((((pitch + 7u) | 0x1000u) >> 3) << 17) |
           ((((pitch >> 1) + 3u) >> 2) - 1u);
}
static inline void i740_emit_colour(struct i740_emit *e, uint32_t offset, unsigned pitch, unsigned height)
{
    uint32_t *p = i740_emit_reserve(e, 3);
    if (p) { p[0] = 0x20810001u; p[1] = offset; p[2] = i740_colour_info(pitch, height); }
}
static inline void i740_emit_depth(struct i740_emit *e, uint32_t offset, unsigned pitch)
{
    uint32_t *p = i740_emit_reserve(e, 3);
    if (p) { p[0] = 0x20830001u; p[1] = offset; p[2] = (pitch + 7u) >> 3; }
}
static inline void i740_emit_fog_colour(struct i740_emit *e, uint32_t rgb)
{
    uint32_t *p = i740_emit_reserve(e, 2);
    if (p) { p[0] = 0x20840000u; p[1] = rgb & 0xffffffu; }
}
static inline void i740_emit_texture(struct i740_emit *e, unsigned levels, unsigned format, unsigned layout,
                                     unsigned log2_long, unsigned log2_short, const uint32_t *bus)
{
    uint32_t *p = i740_emit_reserve(e, 4u + levels);
    if (!p) return;
    p[0] = 0x20800000u | (levels + 2u);
    p[1] = levels;
    p[2] = (uint32_t)format << 16 | layout;
    p[3] = (uint32_t)log2_short << 16 | log2_long;
    for (unsigned i = 0; i < levels; ++i) p[4 + i] = bus[i];
}
static inline void i740_emit_palette(struct i740_emit *e, const uint16_t *entries, unsigned n)
{
    uint32_t *p = i740_emit_reserve(e, 2u + n);
    if (!p) return;
    p[0] = 0x40010000u | n;
    p[1] = 0;
    for (unsigned i = 0; i < n; ++i) p[2 + i] = entries[i];
}
static inline void i740_emit_stipple(struct i740_emit *e, const uint32_t rows[32])
{
    uint32_t *p = i740_emit_reserve(e, 34);
    if (!p) return;
    p[0] = 0x40000020u;
    p[1] = 0;
    memcpy(p + 2, rows, 32 * 4);
}
/* 16-bit colour or depth fill of w x h pixels at dst (a byte offset in a surface). */
static inline void i740_emit_fill(struct i740_emit *e, unsigned pitch, uint32_t dst, uint16_t value,
                                  unsigned w, unsigned h)
{
    uint32_t *p = i740_emit_reserve(e, 12);
    if (!p) return;
    memset(p, 0, 48);
    p[0] = I740_BLT; p[1] = (uint32_t)pitch << 16; p[2] = value; p[5] = I740_BLT_FILL;
    p[8] = dst; p[11] = (uint32_t)h << 16 | (w * 2u);
}
static inline void i740_emit_copy(struct i740_emit *e, unsigned pitch, uint32_t src, uint32_t dst,
                                  unsigned w, unsigned h)
{
    uint32_t *p = i740_emit_reserve(e, 12);
    if (!p) return;
    memset(p, 0, 48);
    p[0] = I740_BLT; p[1] = (uint32_t)pitch << 16 | pitch; p[5] = I740_BLT_COPY;
    p[7] = src; p[8] = dst; p[11] = (uint32_t)h << 16 | (w * 2u);
}
/* Opens a primitive of `count` triangles or lines; returns the vertex area. */
static inline uint32_t *i740_emit_prim(struct i740_emit *e, unsigned kind, unsigned count)
{
    unsigned per = kind == I740_KIND_LINES ? 16u : 24u, n = per * count;
    uint32_t *p;
    if (!count || n > 0xffffu) { e->overflow = 1; return 0; }
    p = i740_emit_reserve(e, 2u + n);
    if (!p) return 0;
    p[0] = (uint32_t)kind << 16 | n;
    p[1] = count - 1u;
    return p + 2;
}
static inline uint32_t i740_f2u(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }
/* fx-i740 round 6: register 13 for an OpenGL LOD bias (levels) over the GL
 * layer's base (-16 for linear mip filters, -8 otherwise), as Intel's HAL
 * computes D3DRENDERSTATE_MIPMAPLODBIAS (gfxdd32 PV4.0 0xB00BFA6A:
 * ftol(16 (bias - 1)), i.e. truncation toward zero, clamped to -64..63),
 * sent in the GL layer's 7-bit form (0x70, 0x78). NaN keeps the base. */
static inline uint16_t i740_lod_bias(int base, float bias)
{
    float v = (float)base + bias * 16.0f;
    int r = base;
    if (v == v) r = v <= -64.0f ? -64 : v >= 63.0f ? 63 : (int)v;
    return (uint16_t)(r & 0x7f);
}
static inline void i740_vertex(uint32_t *v, float x, float y, float z, float rhw, uint32_t argb,
                               uint32_t specular, float s, float t)
{
    v[0] = i740_f2u(x); v[1] = i740_f2u(y); v[2] = i740_f2u(z); v[3] = i740_f2u(rhw);
    v[4] = argb; v[5] = specular; v[6] = i740_f2u(s); v[7] = i740_f2u(t);
}

/* Texture strip layout (docs: Texture memory layout). bits: 16, 8 or 4.
 * The stored image is long x short with the longer side horizontal. */
static inline uint32_t i740_tex_level_bytes(unsigned bits, unsigned log2_long, unsigned log2_short, unsigned level)
{
    uint32_t w = level >= log2_long ? 1u : 1u << (log2_long - level);
    uint32_t h = level >= log2_short ? 1u : 1u << (log2_short - level);
    uint32_t row = (w * bits + 7u) / 8u, strips = (row + 7u) / 8u;
    return strips * (h < 32u ? 32u : h) * 8u;
}
static inline uint32_t i740_tex_byte(unsigned bits, unsigned h, unsigned x, unsigned y)
{
    unsigned bitx = x * bits, stride = (h < 32u ? 32u : h) * 8u;
    return (bitx / 64u) * stride + y * 8u + (bitx % 64u) / 8u;
}
static inline unsigned i740_format_bits(unsigned format)
{
    return format == I740_TF_RGB565 || format == I740_TF_ARGB4444 ? 16u :
           format == I740_TF_CI8_565 || format == I740_TF_CI8_4444 ? 8u : format == I740_TF_CI4_4444 ? 4u : 0u;
}
/* Stores one level from a row-major image of w x h texels (16-bit words, or
 * 8-bit indices for CI formats; 4-bit indices one per byte). A tall image is
 * transposed. dst must hold i740_tex_level_bytes(). */
static inline void i740_tex_store(unsigned format, unsigned w, unsigned h, const void *src, uint8_t *dst)
{
    unsigned bits = i740_format_bits(format), tall = h > w, sw = tall ? h : w, sh = tall ? w : h;
    for (unsigned y = 0; y < h; ++y)
        for (unsigned x = 0; x < w; ++x) {
            unsigned X = tall ? y : x, Y = tall ? x : y;
            uint32_t at = i740_tex_byte(bits, sh, X, Y);
            (void)sw;
            if (bits == 16) {
                uint16_t v = ((const uint16_t *)src)[y * w + x];
                dst[at] = (uint8_t)v; dst[at + 1] = (uint8_t)(v >> 8);
            } else if (bits == 8) dst[at] = ((const uint8_t *)src)[y * w + x];
            else {
                uint8_t v = ((const uint8_t *)src)[y * w + x] & 15u;
                dst[at] = (X & 1u) ? (uint8_t)((dst[at] & 15u) | v << 4) : (uint8_t)((dst[at] & 0xf0u) | v);
            }
        }
}
#endif
