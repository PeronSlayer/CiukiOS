/* SPDX-License-Identifier: MIT
 * CiukiOS addition to the private Mesa 6.5.3 recovery port (fx-sis315 round 2): the SiS 315/330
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
#define SIS315_MAX_PACKET_WORDS 3072u /* CiukiOS limit: 512 six-word vertices */

enum sis315_prim { SIS315_POINTS, SIS315_LINES, SIS315_TRIANGLES };
/* Colour and alpha combiner of texture unit 0 (spec Section 6). The colour and alpha words are
 * separate registers; CiukiOS uses only words that the captures show. */
enum sis315_env { SIS315_ENV_MODULATE, SIS315_ENV_REPLACE, SIS315_ENV_DECAL };
enum sis315_alpha { SIS315_ALPHA_FRAGMENT, SIS315_ALPHA_MODULATE, SIS315_ALPHA_TEXTURE };
enum sis315_texfmt { SIS315_TEX_ARGB8888, SIS315_TEX_RGB565 };

/* Surfaces of one drawable, video-memory offsets (VM base 0, spec Section 8). */
struct sis315_target {
    unsigned chip_class;          /* SIS315_CLASS_325 or SIS315_CLASS_330 */
    unsigned width, height;       /* drawable, pixels */
    unsigned colour_bpp;          /* 32 (A8R8G8B8) or 16 (R5G6B5) */
    unsigned colour_offset, colour_pitch;  /* bytes */
    unsigned depth_bpp;           /* 16 or 32 */
    unsigned depth_offset, depth_pitch;    /* bytes */
    unsigned vram_bytes;
};

struct sis315_texture {
    unsigned offset;              /* video-memory offset, bytes */
    unsigned width, height;       /* powers of two; width * bytes per texel >= 64 */
    enum sis315_texfmt format;
    unsigned linear, clamp_s, clamp_t;
    enum sis315_env env;          /* colour: Cf*Ct, Ct, or Cf*(1-At)+Ct*At */
    enum sis315_alpha alpha;      /* alpha: Af, Af*At, or At */
};

struct sis315_state {
    float matrix[16];             /* object -> clip (P * MV), column-major */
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
    unsigned textured;
    struct sis315_texture tex;
};

struct sis315_vertex {
    float x, y, z;                /* object coordinates */
    uint32_t argb;
    float s, t;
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
 * surface with value (A8R8G8B8 / R5G6B5 colour, or the raw depth value). */
int sis315_emit_fill(struct sis315_stream *, const struct sis315_target *, unsigned depth,
                     unsigned x, unsigned y, unsigned w, unsigned h, uint32_t value);
/* One batch: the complete state block, the flush, one vertex packet and the end sequence. count is
 * a multiple of the primitive's vertex count and at most SIS315_MAX_PACKET_WORDS / vertex words. */
int sis315_emit_draw(struct sis315_stream *, const struct sis315_target *,
                     const struct sis315_state *, enum sis315_prim,
                     const struct sis315_vertex *, unsigned count);
/* Pads the stream with NIL words to a multiple of four words (128-bit queue writes). */
int sis315_emit_pad(struct sis315_stream *);
/* The hardware clip rectangle of a state (viewport ∩ scissor ∩ drawable), top-left origin,
 * inclusive; returns 0 when it is empty. */
int sis315_clip_rect(const struct sis315_target *, const struct sis315_state *,
                     unsigned *x0, unsigned *y0, unsigned *x1, unsigned *y1);
#endif
