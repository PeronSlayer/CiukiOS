/* SPDX-License-Identifier: MIT
 * CiukiOS addition to the private Mesa 6.5.3 recovery port (fx-sis315 rounds 2-3): the SiS 315/330
 * command encoder. It builds a copied command stream in the grammar of
 * docs/design/sis315-3d-commands.md; it never maps, opens or writes a GPU. The Mesa 6.5.3 glue
 * (sis315_render.c) fills struct sis315_state from the GL context; the kernel verifier
 * (src/kernel/drivers/video/sis/sis315_3d_verify.c) checks the stream independently.
 */
#ifndef CIUKI_GPUHIST_SIS315_EMIT_H
#define CIUKI_GPUHIST_SIS315_EMIT_H
#include <stdint.h>

/* Chip classes of the vendor ICD (spec Section 2). */
#define SIS315_CLASS_325 0x400u /* 315PRO/325, 650/651/661/741 integrated */
#define SIS315_CLASS_330 0x800u /* 330 (Xabre), 660/760 integrated */

/* Framing words (spec Section 3). */
#define SIS315_NIL 0x168F0000u
#define SIS315_W3D 0x36800000u
#define SIS315_PACKET3D 0xB68A0000u
#define SIS315_PACKET2D_FILL 0x968A0005u
#define SIS315_PACKET_LEN 0x62100000u
#define SIS315_MAX_PACKET_WORDS 3072u /* CiukiOS limit: 384 eight-word vertices */

#define SIS315_UNITS 2u               /* texture units the ICD drives (spec Section 6.3) */
#define SIS315_LEVELS 12u             /* mipmap level addresses per unit: 2048 down to 1 */

enum sis315_prim { SIS315_POINTS, SIS315_LINES, SIS315_TRIANGLES };

/* Texel formats the ICD uploads (spec Section 6.4); every GL format is converted to one of them. */
enum sis315_texfmt { SIS315_TEX_ARGB8888, SIS315_TEX_XRGB8888, SIS315_TEX_ARGB4444, SIS315_TEX_XRGB1555 };
/* Texture combiner of one unit (spec Section 6.5). C is the incoming colour: the fragment colour
 * for unit 0, the output of unit 0 for unit 1; Ct/At the texel, Cc/Ac the environment colour. */
enum sis315_cop {
    SIS315_C_PASS,        /* C */
    SIS315_C_MODULATE,    /* C * Ct */
    SIS315_C_REPLACE,     /* Ct */
    SIS315_C_DECAL,       /* C * (1 - At) + Ct * At */
    SIS315_C_BLEND,       /* C * (1 - Ct) + Cc * Ct */
    SIS315_C_ADD          /* C + Ct */
};
enum sis315_aop {
    SIS315_A_PASS,        /* A */
    SIS315_A_MODULATE,    /* A * At */
    SIS315_A_REPLACE,     /* At */
    SIS315_A_BLEND,       /* A * (1 - At) + Ac * At: class 0x400 only (spec 6.5) */
    SIS315_A_ADD          /* A + At */
};
enum sis315_wrap { SIS315_WRAP_REPEAT, SIS315_WRAP_CLAMP, SIS315_WRAP_MIRROR, SIS315_WRAP_BORDER };
enum sis315_fog { SIS315_FOG_LINEAR, SIS315_FOG_EXP, SIS315_FOG_EXP2 };
/* Depth surface layout (spec Section 6.2). */
enum sis315_depth { SIS315_Z16, SIS315_Z32, SIS315_Z24S8 };

/* Surfaces of one drawable, video-memory offsets (VM base 0, spec Section 8). */
struct sis315_target {
    unsigned chip_class;          /* SIS315_CLASS_325 or SIS315_CLASS_330 */
    unsigned width, height;       /* drawable, pixels */
    unsigned colour_bpp;          /* 32 (A8R8G8B8) or 16 (R5G6B5) */
    unsigned colour_offset, colour_pitch;  /* bytes */
    unsigned depth_bpp;           /* 16 (SIS315_Z16) or 32 (SIS315_Z32, SIS315_Z24S8) */
    enum sis315_depth depth_mode;
    unsigned stencil_layout;      /* SIS315_Z24S8: 0 while the surface is in the 32-bit layout (the
                                   * ICD's state until the first stencil use: 0x8B08 0xF08/0xF18,
                                   * depth cleared with the 2D fill); 1 once the stencil layout
                                   * 0xF0B/0xF1F is programmed (sticky, spec 6.2) */
    unsigned depth_offset, depth_pitch;    /* bytes */
    unsigned vram_bytes;
};

struct sis315_texture {
    unsigned offset[SIS315_LEVELS];        /* video-memory offset of each level, 16-byte aligned */
    unsigned levels;              /* 1 .. log2(max(width, height)) + 1 */
    unsigned width, height;       /* level 0, powers of two up to 2048 */
    enum sis315_texfmt format;
    unsigned min_linear, mag_linear;
    unsigned mip;                 /* 0 no mipmapping, 1 nearest level, 2 linear between levels */
    enum sis315_wrap wrap_s, wrap_t;
    enum sis315_cop colour;
    enum sis315_aop alpha;
    unsigned fresh;               /* texels new to the chip since the last draw that used them: the
                                   * unit's +0x14 register gets 0xFFFFFFFF, as the ICD's first draw
                                   * after an upload (spec 6.4, E13); 0 otherwise */
};

struct sis315_state {
    float matrix[16];             /* object -> clip (P * MV), column-major */
    float modelview[16];          /* object -> eye (MV), column-major: fog distance (spec 5) */
    float normal[9];              /* inverse transpose of MV's upper 3x3, column-major */
    int vp_x, vp_y;               /* GL viewport, origin bottom-left */
    unsigned vp_w, vp_h;
    float depth_near, depth_far;
    unsigned scissor;
    int sc_x, sc_y;
    unsigned sc_w, sc_h;
    unsigned depth_test, depth_write, depth_func; /* GL_NEVER..GL_ALWAYS minus 0x200 */
    unsigned alpha_test, alpha_func, alpha_ref;   /* ref 0..255 */
    unsigned blend, blend_src, blend_dst;          /* factor codes 0..10 (spec 0x8B5C) */
    uint32_t colour_mask;                          /* A, R, G, B bytes, 0xFF writes */
    unsigned cull, cull_ccw;      /* cull_ccw: the GL counter-clockwise orientation is culled */
    unsigned fog;
    enum sis315_fog fog_mode;
    float fog_start, fog_end, fog_density;
    uint32_t fog_colour;          /* R8G8B8 */
    unsigned stencil;             /* SIS315_Z24S8 only */
    unsigned stencil_func, stencil_ref, stencil_mask, stencil_write;
    unsigned stencil_fail, stencil_zfail, stencil_zpass; /* 0 KEEP .. 7 DECR_WRAP (spec 6.2) */
    unsigned textures;            /* 0, 1 or 2 units */
    struct sis315_texture tex[SIS315_UNITS];
    uint32_t env_colour[SIS315_UNITS];             /* A8R8G8B8; class 0x400 has one shared register */
    /* 0x8B0C (spec 6.2, round 5). zs_tracked = 1: zs_word is the context's shadow of the register
     * as sisgl.dll keeps it across draws (sis315_zs_validate; the Mesa glue tracks it); 0: the word
     * a fresh context sends for this state. Bits [23:0] are 0 or 0xFFFFFF. */
    unsigned zs_tracked;
    uint32_t zs_word;
};

struct sis315_vertex {
    float x, y, z;                /* object coordinates */
    uint32_t argb;
    float s[SIS315_UNITS], t[SIS315_UNITS];
};

struct sis315_stream {
    uint32_t *words;
    unsigned count, capacity;
};

/* Every function appends whole records or nothing: on error (-EINVAL, -ENOSPC) the stream is
 * unchanged. */
/* The context initialisation block; the first records of every submission. */
int sis315_emit_init(struct sis315_stream *, const struct sis315_target *);
/* A 2D fill of a rectangle (top-left origin) of the colour (depth = 0) or depth (depth = 1)
 * surface with value (A8R8G8B8 / R5G6B5 colour, or the raw depth word). Never for SIS315_Z24S8
 * depth once stencil_layout is set (spec 7.2: the ICD then clears that surface with the 3D
 * engine); before, the 24/8 surface is filled with the 32-bit word as SIS315_Z32. */
int sis315_emit_fill(struct sis315_stream *, const struct sis315_target *, unsigned depth,
                     unsigned x, unsigned y, unsigned w, unsigned h, uint32_t value);
/* The 3D clear of spec Section 7.2 (SIS315_Z24S8 with stencil_layout set): depth (clear_depth != 0, value z in [0, 1])
 * and/or stencil (clear_stencil != 0, value s under write mask smask) over the rectangle. zs is the
 * 0x8B0C word in force (the context's shadow, SIS315_ZS_INIT for a fresh context): the ICD's
 * combined depth and stencil clear writes no 0x8B0C of its own and runs under it (round 5). Round 7:
 * the clip words name the rectangle's end, one column and one row past it, as the ICD's. */
int sis315_emit_clear3d(struct sis315_stream *, const struct sis315_target *, unsigned x, unsigned y,
                        unsigned w, unsigned h, int clear_depth, float z, int clear_stencil,
                        unsigned s, unsigned smask, uint32_t zs);
/* One batch: the complete state block, the flush, one vertex packet and the end sequence. count is
 * a multiple of the primitive's vertex count and at most SIS315_MAX_PACKET_WORDS / vertex words. */
int sis315_emit_draw(struct sis315_stream *, const struct sis315_target *,
                     const struct sis315_state *, enum sis315_prim,
                     const struct sis315_vertex *, unsigned count);
/* Spec 7.3 (round 7): sisgl.dll's hardware glBitmap. The bitmap's texels live in the texture heap as
 * a 16-bit texture of format 0x62 (sis315_bitmap_row), tex_w x tex_h (sis315_bitmap_extent), at the
 * pitch sis315_bitmap_pitch. x and y are the GL raster position minus the bitmap origin (window
 * coordinates, origin bottom-left), z the raster position's window depth, w its clip w. */
struct sis315_bitmap {
    unsigned offset;              /* video-memory offset of the texels, 16-byte aligned */
    unsigned width, height;       /* the bitmap, 1..2048 */
    float x, y, z, w;
    uint32_t argb;                /* the raster colour, sis315_raster_colour */
};
/* The draw sisgl.dll sends for one glBitmap: the state block and flush of a triangle draw of the
 * state, the bitmap block (pre-transformed textured quad), the end sequence, then the enable and
 * state words again and unit 0's words restored (or invalidated with 0xFFFFFFFF when the state has
 * no texture). Nothing is emitted (0) when the clip rectangle is empty. */
int sis315_emit_bitmap(struct sis315_stream *, const struct sis315_target *, const struct sis315_state *,
                       const struct sis315_bitmap *);
/* The texture side of a bitmap (spec 7.3): width max(8, next power of two), height the next power
 * of two; the pitch is two bytes per texel. */
unsigned sis315_bitmap_extent(unsigned n, int is_width);
unsigned sis315_bitmap_pitch(unsigned width);
/* One texel row of a bitmap: every bit of the row's bytes, most significant first, as 0xFFFF (set)
 * or 0 (clear), then zeros up to the texture width. bits may be NULL (a padding row). */
void sis315_bitmap_row(const uint8_t *bits, unsigned bytes, unsigned tex_w, uint16_t *row);
/* The raster colour word of a bitmap (spec 7.3): each channel of float v in [0, 1] is v * 255 in
 * single precision rounded to nearest, ties to even, 0.5 giving 0x7F as the ICD; A8R8G8B8. */
uint32_t sis315_raster_colour(const float rgba[4]);
/* The vertex colour word (spec 7.4, round 8): sisgl.dll's packer for every vertex colour. Each
 * channel t = v + 1.0f (alpha: v + 0x3F7FFFEF, 1 - 17 * 2^-24) rounded to single precision; as an
 * unsigned word t >= 0x40000000 (t >= 2, negative t and NaN included) gives 255, t <= 0x3F800000
 * gives 0, otherwise bits 22..15 of t; A8R8G8B8. */
uint32_t sis315_vertex_colour(const float rgba[4]);
/* Pads the stream with NIL words to a multiple of four words (128-bit queue writes). */
int sis315_emit_pad(struct sis315_stream *);
/* The hardware clip rectangle of a state (viewport ∩ scissor ∩ drawable), top-left origin,
 * inclusive; returns 0 when it is empty. */
int sis315_clip_rect(const struct sis315_target *, const struct sis315_state *,
                     unsigned *x0, unsigned *y0, unsigned *x1, unsigned *y1);

/* The 0x8B0C shadow sisgl.dll keeps per context (spec 6.2, round 5): SIS315_ZS_INIT at context
 * creation; at each validation (every draw and every glClear in GL_RENDER), derive != 0 when a
 * stencil call (glStencilFunc/Op/Mask, glClearStencil, glEnable/glDisable(GL_STENCIL_TEST),
 * glPopAttrib; redundant calls included) came since the last one: the write mask goes to bits
 * [31:24]; then stencil enabled without depth writes (depth test off or depth mask off) sets the
 * word to 0xFF000000. Bits [23:0] never return to 0xFFFFFF in that context. */
#define SIS315_ZS_INIT 0xFFFFFFFFu
uint32_t sis315_zs_validate(uint32_t shadow, int derive, unsigned stencil_write, int stencil_on,
                            int depth_writes);

/* Spec 6.4 and 6.2 helpers shared with the renderer, the spans and the host model. */
unsigned sis315_texel_bytes(enum sis315_texfmt);
/* Row pitch of a texture level in video memory: the row bytes rounded up to 16 (the display
 * driver's surface rule, spec 6.4 / E9). */
unsigned sis315_texture_pitch(enum sis315_texfmt, unsigned width);
/* 26-bit floating depth of SIS315_Z32 (spec 6.2): z in [0, 1]. */
uint32_t sis315_depth32_encode(float z);
float sis315_depth32_decode(uint32_t word);
#endif
