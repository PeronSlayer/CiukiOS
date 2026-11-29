/* SPDX-License-Identifier: MIT
 * CiukiOS addition to the private Mesa 6.5.3 recovery port (fx-tridentxp
 * round 2): the Trident Blade XP engine (BladeXP 9910, CyberBlade XPAi1 8820)
 * scene grammar, as Trident's own Windows 2000 Blade XP OpenGL ICD
 * (tridicdf.dll) emits it to the command DMA engine. Specification and
 * evidence: docs/design/trident-blade-3d-commands.md. Not installed.
 *
 * A stream is a sequence of dwords:
 *   0x7f88000f | ((reg - 0x2000) / 4) << 4, value   register write
 *   0xffc00000 | format                             primitive format
 *   0xffe00000 | draw, vertex dwords                 primitive
 *   0xff800000                                       pad (to 16 bytes)
 */
#ifndef CIUKI_GPUHIST_TRIDENT_XP_H
#define CIUKI_GPUHIST_TRIDENT_XP_H
#include <stdint.h>
#include "trident_render.h"

static inline int gpuhist_trident_xp_device(unsigned device)
{
    return device == 0x9910 || device == 0x8820;
}
#define GPUHIST_TRIDENT_XP_TAG(reg) (0x7f88000fu | (((uint32_t)(reg) - 0x2000u) >> 2) << 4)
#define GPUHIST_TRIDENT_XP_PAD 0xff800000u
#define GPUHIST_TRIDENT_XP_RECORD_MAX 46u  /* 12 + Z 4 + alpha 2 + blend 2 + fog 6 + stipple 2 + 2 + 3 x 5 = 45 */
/* round 5: a textured triangle adds the two texture blocks (52 register writes) and W, U, V per vertex; round 8: the
 * second texture unit adds U1, V1 per vertex (the blocks keep their 52 writes) */
#define GPUHIST_TRIDENT_XP_TEX_BLOCK_WORDS 104u
#define GPUHIST_TRIDENT_XP_TEX_RECORD_MAX (GPUHIST_TRIDENT_XP_RECORD_MAX + GPUHIST_TRIDENT_XP_TEX_BLOCK_WORDS + 15u)
#define GPUHIST_TRIDENT_XP_STIPPLE_WORDS 66u  /* the polygon-stipple table record */
#define GPUHIST_TRIDENT_XP_FILL_WORDS 22u     /* the 2D fill record */
#define GPUHIST_TRIDENT_XP_STRIP_MAX 256u     /* vertices of one strip/fan record */
#define GPUHIST_TRIDENT_XP_FILL_LIMIT 0x1000000u  /* round 5: 2D fill bases below 16 MiB (lead decision 2) */
/* Primitives of the format word's low byte (C:triangle, C:lines, C:points; fx-tridentxp round 3). */
enum { TRIDENT_XP_TRIANGLE = 0, TRIDENT_XP_LINE = 1, TRIDENT_XP_POINT = 2 };

/* Blend factors (GL order of the tokens); 16-bit codes in the source half
 * (bits 31-16) and the destination half (bits 15-0) of register 0x2c3c. */
enum {
    TRIDENT_XP_BF_ZERO, TRIDENT_XP_BF_ONE, TRIDENT_XP_BF_SRC_COLOR, TRIDENT_XP_BF_ONE_MINUS_SRC_COLOR,
    TRIDENT_XP_BF_SRC_ALPHA, TRIDENT_XP_BF_ONE_MINUS_SRC_ALPHA, TRIDENT_XP_BF_DST_ALPHA,
    TRIDENT_XP_BF_ONE_MINUS_DST_ALPHA, TRIDENT_XP_BF_DST_COLOR, TRIDENT_XP_BF_ONE_MINUS_DST_COLOR,
    TRIDENT_XP_BF_SRC_ALPHA_SATURATE
};
/* fx-tridentxp round 5: the XP texture unit as Trident's Blade XP ICD programs it (tex: captures on tridicdf.dll with
 * the harness's mipmap chains; docs/design/trident-blade-3d-commands.md "XP texture unit"). Texel formats in the
 * order of the 0x2d00 format byte (bits 15-8): ARGB4444 0x8c, RGB565 0x84, ARGB1555 0x88, A8 0x40, L8 0x20, A8L8 0x28,
 * I8 0x30; texels row-major at width x bytes per texel per row (the ICD's own packing), one base per level. */
enum { TRIDENT_XP_TEX_ARGB4444, TRIDENT_XP_TEX_RGB565, TRIDENT_XP_TEX_ARGB1555, TRIDENT_XP_TEX_A8, TRIDENT_XP_TEX_L8,
       TRIDENT_XP_TEX_AL88, TRIDENT_XP_TEX_I8, TRIDENT_XP_TEX_FORMATS };
/* GL texture environments with a vendor combiner word (0x2d04) per format: MODULATE (all formats), DECAL (RGB and
 * RGBA formats: 565, 4444, 1555, as OpenGL 1.1 table 3.18 defines it), REPLACE (all but A8, whose vendor word keeps
 * the fragment alpha where GL takes the texel's; Mesa draws that case). Round 6 (texenvcolor: captures): BLEND with
 * the vendor's words 0x04d01214 (4444, 1555) and 0x04d01212 (565, L8) and the environment colour in 0x2d08/0x2d2c.
 * Round 7: BLEND also on A8L8 and I8 with the vendor's own word 0x04d01212 and format bit 28, which keep the fragment
 * alpha where table 3.18 takes A_f A_t (A8L8) or the intensity blend (I8): the glue sends them only where no alpha
 * test, no blend factor and no stored alpha can observe the alpha result. BLEND on A8 is refused here: GL's result
 * equals MODULATE on ALPHA, which the glue sends instead (the vendor's own A8 BLEND word reads an A8 texel's colour). */
enum { TRIDENT_XP_ENV_MODULATE, TRIDENT_XP_ENV_DECAL, TRIDENT_XP_ENV_REPLACE, TRIDENT_XP_ENV_BLEND };
enum { TRIDENT_XP_MIP_NONE, TRIDENT_XP_MIP_NEAREST, TRIDENT_XP_MIP_LINEAR };
#define GPUHIST_TRIDENT_XP_TEX_LEVELS 12u   /* base registers 0x2d50..0x2d7c */
#define GPUHIST_TRIDENT_XP_TEX_LOG2_MAX 8u  /* 256 texels per side (captured up to 256) */
struct gpuhist_trident_xp_texture {
    unsigned format;                        /* TRIDENT_XP_TEX_* */
    unsigned env;                           /* TRIDENT_XP_ENV_* */
    unsigned log2_width, log2_height;       /* level 0 */
    unsigned levels;                        /* 1..; the full chain (max log2 + 1) when mipmap != NONE */
    unsigned minify_linear, magnify_linear; /* GL_LINEAR within a level */
    unsigned mipmap;                        /* TRIDENT_XP_MIP_* (between levels) */
    uint32_t base[GPUHIST_TRIDENT_XP_TEX_LEVELS];   /* framebuffer byte offset of each level, 2-byte aligned */
    /* round 6 (wrap: and tex: captures with GL_CLAMP): 0x2d00 bit 1 clamps s, bit 4 clamps t; GL_REPEAT otherwise.
     * The ICD (OpenGL 1.1) programs nothing for GL_CLAMP_TO_EDGE or GL_MIRRORED_REPEAT: Mesa draws those. */
    unsigned clamp_s, clamp_t;
    /* round 6: GL_TEXTURE_ENV_COLOR as the ICD writes it into 0x2d08 (every environment) and 0x2d2c (BLEND):
     * 16 bpp A8 R5 G6 B5 in bytes 3..0, 32 bpp A8R8G8B8, each channel round(c x max) (texenvcolor: captures). */
    uint32_t env_colour;
};
/* Per vertex of a textured primitive: W (1 / clip w, 1 in an orthographic view) and the texture coordinates s, t
 * as GL gives them (normalised; the vendor sends them unscaled, C:persp). Round 8: u1, v1 are texture unit 1's s, t
 * (read only when gpuhist_trident_xp_state.texture1 is set; the vendor sends them after unit 0's, mtri: captures). */
struct gpuhist_trident_xp_texcoord { float w, u, v, u1, v1; };
/* Bytes per texel of a format. */
static inline unsigned gpuhist_trident_xp_texel_bytes(unsigned format)
{
    return format == TRIDENT_XP_TEX_A8 || format == TRIDENT_XP_TEX_L8 || format == TRIDENT_XP_TEX_I8 ? 1u : 2u;
}
struct gpuhist_trident_xp_state {
    unsigned z_test, z_write, z_function;   /* z_function: GL order NEVER..ALWAYS = 0..7 */
    unsigned blend, src_factor, dst_factor; /* TRIDENT_XP_BF_* */
    unsigned alpha_test, alpha_function;    /* GL order 0..7 */
    uint8_t alpha_reference;                /* round(ref * 255) */
    /* round 3 (C:fog, C:fog2, C:fogexp2): per-vertex fog. The vertex carries the blend factor (Mesa's
     * tnl vertex fog, upstream's specular alpha) in the top byte of its fog dword; the record also loads
     * 0x2c0c colour (ARGB), 0x2c10 start and 0x2c14 the linear scale 1/(end - start) (0 for EXP/EXP2), as
     * the vendor ICD does. Both are IEEE single bit patterns. */
    unsigned fog;
    uint32_t fog_colour, fog_start, fog_scale;
    /* round 4 (line:..:factor:pattern, slines: captures): line stipple, 0x2c04 bit 11 and 0x2c8c = pattern << 16 |
     * factor; draw word bit 20 restarts the pattern (the vendor sets it on the first segment of a strip only). */
    unsigned line_stipple, stipple_reset, stipple_factor;   /* factor 1..256 */
    uint16_t stipple_pattern;                               /* bit 0 = first pixel */
    /* round 4 (pstip: captures): polygon stipple, 0x2c04 bit 12, triangles only, with the table that
     * gpuhist_trident_xp_stipple_words loads. */
    unsigned polygon_stipple;
    /* round 5: texture unit 0 on triangles (and strips/fans); the primitive then needs texture coordinates.
     * Round 7: also on lines (stippled too) and points (gpuhist_trident_xp_tex_prim_words, _point_grid_words). */
    unsigned texture;
    struct gpuhist_trident_xp_texture tex;
    /* round 6 (lead decision 3; C:texture, texquad: captures): the ICD loads the texture blocks once per texture
     * state change and its later triangles carry none. Set when the blocks of `tex` were already sent earlier in
     * the same submission: the record then omits them (the kernel verifier admits that only after a verified
     * texture load in the same stream, as it tracks the polygon-stipple table). */
    unsigned texture_resident;
    /* fx-tridentxp round 8 (mexts:, texdef:, mtri:, mprim: captures on tridicdf.dll; design record "Round 8
     * admissions"): GL_ARB_multitexture's second unit, as the ICD drives it. Requires `texture`. The two units share
     * the twelve level slots (unit 1 after unit 0, gpuhist_trident_xp_unit_slots), 0x2c04 bit 9, format word 0x0300
     * (U1, V1 after U, V), draw word bit 4; unit 1's format byte in 0x2d0c, alpha bit in 0x2d10, combiner in 0x2d14,
     * filter in 0x2d34, slot offset and edge bits in 0x2d38, wrap in the second block's 0x2d00, reciprocals in
     * 0x2dd8. tex1.env_colour is not programmed by the vendor (0x2d2c carries unit 0's colour for either unit's
     * BLEND): the glue sends unit 1 BLEND only where both units' colours are equal. */
    unsigned texture1;
    struct gpuhist_trident_xp_texture tex1;
};
/* fx-tridentxp round 8: the vendor's level-slot sharing of two units (texdef: x mtri: captures, 81 size pairs). With
 * either unit mipmapped or with different minification and magnification filters ("full"), unit 0 reserves slots
 * 0..a and unit 1 slots a+1..a+1+b, a and b the largest log2 side of each; when a + b > 10 (more than 12 slots) both
 * shrink: e = a + b - 9, each loses e / 2, and for odd e the larger loses one more (equal: neither). Otherwise
 * unit 0 takes slot 0 and unit 1 slot 1. Gives the slot of unit 1's level 0 (0x2d38 bits 27-24), the last slot each
 * unit's sampler may reach (0x2d30 / 0x2d34 bits 31-28) and how many levels of each unit are placed (the smallest
 * levels beyond a shrunk chain are dropped, as the vendor drops them). -EINVAL for an invalid pair. */
struct gpuhist_trident_xp_slots { unsigned offset, last0, last1, keep0, keep1; };
int gpuhist_trident_xp_unit_slots(const struct gpuhist_trident_xp_texture *x0, const struct gpuhist_trident_xp_texture *x1,
                                  struct gpuhist_trident_xp_slots *out);
/* The 16-bit hardware code of a blend factor, or 0xffffffff. */
uint32_t gpuhist_trident_xp_factor(unsigned factor);
/* One stateless record (state registers, format, one triangle) for target
 * `t` (device 9910/8820, cpp 2 or 4, depth_cpp 2 or 4 when Z is used).
 * Vertex x/y in window pixels, z in [0,1], argb. All-or-nothing: returns the
 * dword count, 0 for a degenerate triangle, -EINVAL/-EOPNOTSUPP/-ENOSPC with
 * `out` untouched. Builds a copied stream; never maps or writes a GPU. */
int gpuhist_trident_xp_scene_words(const struct gpuhist_trident_target *t,
                                   const struct gpuhist_trident_xp_state *st,
                                   const struct gpuhist_trident_vertex v[3],
                                   uint32_t *out, unsigned capacity);
/* round 3: one record of any XP primitive (TRIDENT_XP_TRIANGLE: 3 vertices, _LINE: 2, _POINT: 1), with
 * optional fog (`fog`: one blend factor 0..255 per vertex, required when st->fog). Lines and points are
 * one pixel wide; their coordinates follow the vendor's convention (C:lines, C:points: x and
 * height - 1 - y of the GL window position). Same contract as gpuhist_trident_xp_scene_words, which is
 * this call for one triangle without fog. */
int gpuhist_trident_xp_prim_words(const struct gpuhist_trident_target *t,
                                  const struct gpuhist_trident_xp_state *st, unsigned primitive,
                                  const struct gpuhist_trident_vertex *v, const uint8_t *fog,
                                  uint32_t *out, unsigned capacity);
/* fx-tridentxp round 5: one textured triangle (st->texture set): the record of gpuhist_trident_xp_prim_words with the
 * two texture blocks before the format word, format bits W (0x4000) and U/V (0x0c00), and per vertex X Y [Z] W ARGB
 * [fog] U V. `tc` gives W, s, t per vertex. The texture levels are not checked against any heap here (the kernel
 * verifier does that against the owner's texture surface). Capacity GPUHIST_TRIDENT_XP_TEX_RECORD_MAX. */
int gpuhist_trident_xp_tex_words(const struct gpuhist_trident_target *t, const struct gpuhist_trident_xp_state *st,
                                 const struct gpuhist_trident_vertex v[3], const struct gpuhist_trident_xp_texcoord tc[3],
                                 const uint8_t *fog, uint32_t *out, unsigned capacity);
/* fx-tridentxp round 7 (tline:, tpoint: captures on tridicdf.dll): any textured primitive (TRIDENT_XP_TRIANGLE,
 * _LINE, _POINT; lines may be stippled), the vertex layout X Y [Z] W ARGB [fog] U V of the textured triangle, lines and
 * points placed as the untextured ones (x and height - 1 - y of the truncated window position). */
int gpuhist_trident_xp_tex_prim_words(const struct gpuhist_trident_target *t, const struct gpuhist_trident_xp_state *st,
                                      unsigned primitive, const struct gpuhist_trident_vertex *v,
                                      const struct gpuhist_trident_xp_texcoord *tc, const uint8_t *fog, uint32_t *out,
                                      unsigned capacity);
/* fx-tridentxp round 7 (ps:N,point: and ps:3,tpoint: on tridicdf.dll): a point of `size` pixels (1..8) as the XP ICD
 * draws it, the state once and then size x size one-pixel points, each its own format word, draw word and vertex,
 * rows top to bottom (vendor y ascending), each row left to right, every point with the same Z, colour, fog and
 * texture words. `v` holds the square's top-left pixel in the vendor's point coordinates (the square of OpenGL 1.1
 * section 3.3, as gpuhist_trident_blade_point_origin computes it). `tc` (one) exactly when st->texture. Capacity
 * GPUHIST_TRIDENT_XP_POINT_GRID_MAX words. */
#define GPUHIST_TRIDENT_XP_POINT_SIZE_MAX 8u
#define GPUHIST_TRIDENT_XP_POINT_GRID_MAX \
    (GPUHIST_TRIDENT_XP_TEX_RECORD_MAX + (GPUHIST_TRIDENT_XP_POINT_SIZE_MAX * GPUHIST_TRIDENT_XP_POINT_SIZE_MAX - 1u) * 12u)
int gpuhist_trident_xp_point_grid_words(const struct gpuhist_trident_target *t,
                                        const struct gpuhist_trident_xp_state *st,
                                        const struct gpuhist_trident_vertex *v,
                                        const struct gpuhist_trident_xp_texcoord *tc, const uint8_t *fog,
                                        unsigned size, uint32_t *out, unsigned capacity);
/* fx-tridentxp round 5: the two texture blocks alone (104 words), as the ICD writes them; for tests and the
 * kernel-side comparison. -EINVAL for a texture the vendor grammar cannot express. */
/* Round 6 (lead decision 4; C:triangle, texquad:: GL (8, 8) -> (7.5, 55.5 - 2^-11) in a 64-row window): triangle,
 * strip and fan vertices are the vendor's positions, the GL window position minus half a pixel, y also minus 2^-11
 * (x - 0.5, height - y - 0.5 - 2^-11), so they may reach -0.5 - 2^-11. */
#define GPUHIST_TRIDENT_XP_Y_BIAS (1.f / 2048.f)
#define GPUHIST_TRIDENT_XP_TRI_MIN (-0.5f - GPUHIST_TRIDENT_XP_Y_BIAS)
int gpuhist_trident_xp_texture_block(const struct gpuhist_trident_xp_texture *x, uint32_t *out, unsigned capacity);
/* fx-tridentxp round 8: nonzero for a unit-1 filter pair for which the ICD also sets the minify-linear bits of both
 * units (GL_NEAREST minification without mipmaps, GL_LINEAR magnification). */
static inline int gpuhist_trident_xp_filter_quirk(const struct gpuhist_trident_xp_texture *x1)
{
    return !x1->minify_linear && !x1->mipmap && x1->magnify_linear;
}
/* fx-tridentxp round 8: the two blocks for unit 0 and, when `x1` is not NULL, unit 1 (the same 52 writes, in the same
 * order: mtri: captures); `x1` NULL is gpuhist_trident_xp_texture_block. */
int gpuhist_trident_xp_texture_blocks(const struct gpuhist_trident_xp_texture *x0,
                                      const struct gpuhist_trident_xp_texture *x1, uint32_t *out, unsigned capacity);
/* fx-tridentxp round 4: the polygon-stipple table as Trident's Blade XP ICD loads it (C:stipple, pstip:inc,
 * pstip:one): 0x2cbc = 0x00030000 (table 3, entry 0), then 32 entries through 0x2cc0, entry k = GL mask row
 * 31 - k packed most significant byte first (the GL row's first byte in bits 31-24, its leftmost pixel in
 * bit 31). `mask` is the 128-byte glPolygonStipple pattern (rows bottom to top, 4 bytes each). */
int gpuhist_trident_xp_stipple_words(const uint8_t mask[128], uint32_t *out, unsigned capacity);
/* fx-tridentxp round 4: a triangle strip or fan as one record (stripn:, fann: captures): the state and the
 * first triangle as gpuhist_trident_xp_prim_words, then per further vertex one draw word, 0xffe07081 /
 * 0xffe03881 alternating for a strip and 0xffe03881 for a fan, and the vertex. 3..256 vertices; `fog` as
 * there (one factor per vertex). */
int gpuhist_trident_xp_strip_words(const struct gpuhist_trident_target *t,
                                   const struct gpuhist_trident_xp_state *st,
                                   const struct gpuhist_trident_vertex *v, const uint8_t *fog, unsigned count,
                                   unsigned fan, uint32_t *out, unsigned capacity);
/* round 5: the same with texture coordinates (st->texture set; `tc` one per vertex). */
int gpuhist_trident_xp_tex_strip_words(const struct gpuhist_trident_target *t,
                                       const struct gpuhist_trident_xp_state *st,
                                       const struct gpuhist_trident_vertex *v,
                                       const struct gpuhist_trident_xp_texcoord *tc, const uint8_t *fog,
                                       unsigned count, unsigned fan, uint32_t *out, unsigned capacity);
/* fx-tridentxp round 4: glClear of a rectangle of the colour target (surface 0) or the Z surface (1) with the XP
 * 2D engine through the command DMA, as the ICD does (C:clear, C:cleardepth, clearsc:; X.Org xp_xaa.c solid
 * fill): 0x2150 pitch << 18 | base >> 4, 0x2138 x << 16 | y, 0x2140 w << 16 | h, 0x2128 solid fill, 0x215c,
 * 0x2158 colour, 0x2124 command, then the vendor's two 1x1 repeats. 16- and 32-bit surfaces. */
int gpuhist_trident_xp_fill_words(const struct gpuhist_trident_target *t, unsigned surface, uint32_t value,
                                  unsigned x, unsigned y, unsigned w, unsigned h, uint32_t *out, unsigned capacity);
#endif
