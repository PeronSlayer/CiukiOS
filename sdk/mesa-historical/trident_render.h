/* SPDX-License-Identifier: MIT
 * CiukiOS additions to the private Mesa 6.5.3 recovery port. Not installed.
 * XP packets are NOT the Blade3D/CyberBlade i1 command interface.
 */
#ifndef CIUKI_GPUHIST_TRIDENT_RENDER_H
#define CIUKI_GPUHIST_TRIDENT_RENDER_H
#include "probe.h"
/* The Trident Blade engine (GEbase 0x2100 3D registers): Blade3D 9880,
 * CyberBlade i7 8400/8420, i1 8500/8520, Ai1 8600/8620. One grammar, from the
 * VT8601A manual and Trident's own Blade 3D ICD
 * (docs/design/trident-blade-3d-commands.md). The XP engine differs. */
static inline int gpuhist_trident_blade_device(unsigned device)
{
    return device == 0x9880 || device == 0x8400 || device == 0x8420 || device == 0x8500 ||
           device == 0x8520 || device == 0x8600 || device == 0x8620;
}
struct gpuhist_trident_target {
    unsigned device;
    unsigned width;
    unsigned height;
    unsigned pitch_pixels;
    unsigned cpp;
    unsigned offset;
    unsigned depth_offset;
    unsigned depth_pitch_pixels;
    unsigned framebuffer_bytes;
    unsigned x1;
    unsigned y1;
    unsigned x2;
    unsigned y2;
    /* i1 scene records only: Z buffer element bytes (2: 16-bit, 4: 24-bit in
     * a 32-bit slot) and the owner's texture heap. Zero when unused. */
    unsigned depth_cpp;
    unsigned texture_offset;
    unsigned texture_bytes;
    /* fx-tridentxp round 6 (lead decision 2): Blade Z encoding of a 32-bit Z slot by the visual's depth, as the
     * vendor programs each format: 0 or 24 the -z=24 path ((1 - z) x 0xffffff / 2), 32 the -z=32 path
     * (z x 0xffffff / 2, clear z x 0x7fffff80). Both program the same 0x21d8; which compare rule the silicon applies
     * is exact-chip. */
    unsigned depth_bits;
};
struct gpuhist_trident_vertex {
    float x;
    float y;
    float z;
    uint32_t argb;
};
/* i1 scene vertex: the colour vertex plus the perspective factor (1/w, scaled
 * by the builder into (0,1]) and the affine texel coordinates of texture unit 0. */
struct gpuhist_trident_scene_vertex {
    float x;
    float y;
    float z;
    uint32_t argb;
    float w;
    float u;
    float v;
};
/* Hardware encodings of VT8601A rev.1.82 p.127 (Z function), p.130 (alpha
 * function) and p.131 (texture control). */
enum {
    TRIDENT_Z_NEVER = 0, TRIDENT_Z_LESS = 1, TRIDENT_Z_EQUAL = 2, TRIDENT_Z_LEQUAL = 3,
    TRIDENT_Z_GREATER = 4, TRIDENT_Z_NOTEQUAL = 5, TRIDENT_Z_GEQUAL = 6, TRIDENT_Z_ALWAYS = 7
};
enum { /* blend factors, p.130; the source and destination tables differ */
    TRIDENT_BF_ZERO = 0, TRIDENT_BF_ONE = 1,
    TRIDENT_BF_SRC_ALPHA = 4, TRIDENT_BF_ONE_MINUS_SRC_ALPHA = 5,
    TRIDENT_BF_DST_ALPHA = 6, TRIDENT_BF_ONE_MINUS_DST_ALPHA = 7,
    TRIDENT_SF_DST_COLOR = 8, TRIDENT_SF_ONE_MINUS_DST_COLOR = 9, TRIDENT_SF_SRC_ALPHA_SATURATE = 10,
    TRIDENT_DF_SRC_COLOR = 2, TRIDENT_DF_ONE_MINUS_SRC_COLOR = 3
};
enum { TRIDENT_TEXEL_565 = 4, TRIDENT_TEXEL_1555 = 5, TRIDENT_TEXEL_4444 = 6, TRIDENT_TEXEL_8888 = 7 };
enum { TRIDENT_WRAP = 0, TRIDENT_MIRROR = 1, TRIDENT_CLAMP = 2 };
/* Colour function 3 (reserved in VT8601A) is GL_DECAL in Trident's Blade 3D ICD (C:texture, second primitive:
 * texture function 0x...07 = colour 3, alpha 1); fx-tridentxp round 3. Colour only: the alpha function never uses it. */
enum { TRIDENT_TEXFN_TEXEL = 0, TRIDENT_TEXFN_SOURCE = 1, TRIDENT_TEXFN_MODULATE = 2, TRIDENT_TEXFN_DECAL = 3 };
struct gpuhist_trident_i1_texture {
    unsigned log2_width, log2_height;   /* TRX, TRY: 0..8 of the 1:1 map */
    unsigned texel_format;              /* TRIDENT_TEXEL_* */
    unsigned levels;                    /* mip maps beyond the first (TML); 0 = no mipmap */
    unsigned wrap_u, wrap_v;            /* TRIDENT_WRAP/MIRROR/CLAMP */
    unsigned magnify_bilinear, minify_bilinear, mip_interpolate;
    unsigned colour_key_enable;
    uint32_t colour_key;                /* 888 RGB */
    uint8_t constant_alpha;             /* alpha when the format has none */
    unsigned colour_function, alpha_function; /* TRIDENT_TEXFN_* */
    unsigned base[9];                   /* absolute framebuffer byte address per level */
};
struct gpuhist_trident_i1_state {
    unsigned z_test, z_write, z_function;      /* z_function: TRIDENT_Z_* */
    unsigned blend, src_factor, dst_factor;    /* TRIDENT_BF_* */
    unsigned alpha_test, alpha_function;       /* TRIDENT_Z_* encoding on alpha */
    uint8_t alpha_reference;
    unsigned texture;                          /* use .texture below */
    unsigned perspective;                      /* send W and let the engine divide */
    struct gpuhist_trident_i1_texture tex;
};
/* One command record (state blocks and one triangle) for the documented i1
 * scene grammar: Z test/write, alpha test, blending, texture unit 0 with
 * optional mipmaps and perspective correction. All-or-nothing; 0 for a
 * degenerate triangle; -EOPNOTSUPP when the primitive exceeds the setup
 * engine's documented limits (the caller uses Mesa's software path). */
int gpuhist_trident_i1_scene_packet(const struct gpuhist_trident_target *,
                            const struct gpuhist_trident_i1_state *,
                            const struct gpuhist_trident_scene_vertex[3],
                            struct gpuhist_pair *, unsigned);
/* fx-tridentxp round 4: Blade rasterization-engine lines and points (VT8601A rev.1.82 p.119 RE primitive type,
 * p.120 Bresenham edge, p.121 colour and Z parameters, p.126 line style command bit, p.128 pattern and style;
 * Trident's Blade 3D ICD captures C:lines, C:points and the round-4 line:/point:/zline:/lw:/slines: scenes,
 * docs/design/trident-blade-3d-commands.md "Round 4"). Positions are the vendor's integer pixels: x and
 * height - 1 - y of the truncated GL window position; a line lights its pixels from the first vertex up to,
 * not including, the second along the major axis. */
enum { TRIDENT_BLADE_LINE = 0, TRIDENT_BLADE_POINT = 1 };
#define GPUHIST_TRIDENT_LINE_WIDTH_MAX 8u     /* wide lines: one record per minor-axis offset (vendor) */
#define GPUHIST_TRIDENT_LINE_MARGIN 16        /* pixels outside the window a wide line's record may start */
#define GPUHIST_TRIDENT_PRIM_PAIRS 56u        /* pairs of one line or point record (round 6: textured, 50) */
struct gpuhist_trident_blade_prim {
    unsigned primitive;           /* TRIDENT_BLADE_LINE or _POINT */
    int x[2], y[2];               /* vendor pixels (see above); a point uses [0]; round 6: a point wider than one
                                   * pixel gives its top-left pixel (gpuhist_trident_blade_point_origin) */
    uint32_t argb[2];
    float z[2];                   /* window Z in [0,1], used when the state tests Z */
    unsigned flat;                /* lines: one colour, argb[1] (GL's provoking vertex); points are always flat */
    unsigned width;               /* lines: 1..GPUHIST_TRIDENT_LINE_WIDTH_MAX; points (round 6): the size, 1..same */
    unsigned stipple;             /* lines: style line (command bit 27) */
    unsigned stipple_reset;       /* write the pattern (p.128: writing it restarts the style count) */
    unsigned stipple_factor;      /* 1..256 */
    uint16_t stipple_pattern;     /* bit 0 = first pixel */
    /* round 6 (tline:, tpoint: captures), textured lines and points (st->texture): per vertex q = 1 / clip w and the
     * texel coordinates u = s x width, v = t x height of level 0 (as gpuhist_trident_scene_vertex). The record carries
     * the RE texture (U, V in 16.16) and perspective (W in 4.28) parameters, VT8601A p.122, with the vendor's
     * normalisation: W = 0.5 q / max q on a line, W = q on a point, U = u W and V = v W. */
    float q[2], u[2], v[2];
};
/* round 6 (ps: captures): the top-left vendor pixel of a point of `size` pixels at GL window position (x, y_down),
 * y_down = drawable height - GL y: the square OpenGL 1.1 section 3.3 defines (odd sizes around the pixel centre,
 * even sizes around the nearest pixel corner), rows counted from the top. */
static inline void gpuhist_trident_blade_point_origin(float x, float y_down, unsigned size, int *px, int *py)
{
    const float fx = size & 1 ? x : x + .5f, fy = size & 1 ? y_down : y_down - .5f;
    const int cx = (int)(fx >= 0 ? (float)(int)fx : (float)(int)fx - ((float)(int)fx != fx));   /* floor */
    const float cy_f = fy;
    int cy = (int)cy_f;                                                                         /* ceil */
    if ((float)cy < cy_f) ++cy;
    *px = cx - (int)(size & 1 ? (size - 1) / 2 : size / 2);
    *py = cy - (int)(size & 1 ? (size + 1) / 2 : size / 2);
}
/* Lines/points with Z, alpha test, blending and (round 6) texture unit 0 of `st`. One record per minor offset of
 * a wide line and per column of a wide point. All-or-nothing; -EOPNOTSUPP for what the grammar cannot express (a
 * line longer than 2047 pixels, a start outside the margin, a W or U/V outside the fixed-point ranges), the caller
 * using Mesa's software path. */
int gpuhist_trident_i1_prim_packet(const struct gpuhist_trident_target *, const struct gpuhist_trident_i1_state *,
                                   const struct gpuhist_trident_blade_prim *, struct gpuhist_pair *, unsigned);
/* fx-tridentxp round 4: a triangle strip or fan as one record (VT8601A p.117 SE primitive type bits 21 and
 * 20-19; Trident's Blade 3D ICD C:strip, stripn:, fann:): the first triangle, then one continuation (type
 * 0x40000000 | working vertex index << 19, last on the final one) per further vertex. 3..256 vertices. */
#define GPUHIST_TRIDENT_STRIP_MAX 256u
int gpuhist_trident_i1_strip_packet(const struct gpuhist_trident_target *, const struct gpuhist_trident_i1_state *,
                                    const struct gpuhist_trident_scene_vertex *, unsigned count, unsigned fan,
                                    struct gpuhist_pair *, unsigned);
/* fx-tridentxp round 4: glClear of a rectangle of the colour target (surface 0) or the Z surface (1) with the
 * Blade fill as Trident's Blade 3D ICD does it (C:clear, C:cleardepth, clearsc:; X.Org blade_xaa.c fill):
 * destination, alpha function, foreground colour (replicated in 16-bit surfaces), command 0010 with a
 * constant source, inclusive corners. `value` is the pixel (565, ARGB8888, or the Z bits). */
int gpuhist_trident_i1_fill_packet(const struct gpuhist_trident_target *, unsigned surface, uint32_t value,
                                   unsigned x1, unsigned y1, unsigned x2, unsigned y2,
                                   struct gpuhist_pair *, unsigned);
/* All-or-nothing construction: on error, output remains untouched. This
 * builds a copied stream; it never maps/writes a GPU or grants execution. */
int gpuhist_trident_xp_packet(const struct gpuhist_trident_target *,
                            const struct gpuhist_trident_vertex[3],
                            struct gpuhist_pair *, unsigned);
int gpuhist_trident_i1_packet(const struct gpuhist_trident_target *,
                            const struct gpuhist_trident_vertex[3],
                            struct gpuhist_pair *, unsigned);
#endif
