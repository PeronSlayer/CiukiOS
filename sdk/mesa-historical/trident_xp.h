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
#define GPUHIST_TRIDENT_XP_RECORD_MAX 34u

/* Blend factors (GL order of the tokens); 16-bit codes in the source half
 * (bits 31-16) and the destination half (bits 15-0) of register 0x2c3c. */
enum {
    TRIDENT_XP_BF_ZERO, TRIDENT_XP_BF_ONE, TRIDENT_XP_BF_SRC_COLOR, TRIDENT_XP_BF_ONE_MINUS_SRC_COLOR,
    TRIDENT_XP_BF_SRC_ALPHA, TRIDENT_XP_BF_ONE_MINUS_SRC_ALPHA, TRIDENT_XP_BF_DST_ALPHA,
    TRIDENT_XP_BF_ONE_MINUS_DST_ALPHA, TRIDENT_XP_BF_DST_COLOR, TRIDENT_XP_BF_ONE_MINUS_DST_COLOR,
    TRIDENT_XP_BF_SRC_ALPHA_SATURATE
};
struct gpuhist_trident_xp_state {
    unsigned z_test, z_write, z_function;   /* z_function: GL order NEVER..ALWAYS = 0..7 */
    unsigned blend, src_factor, dst_factor; /* TRIDENT_XP_BF_* */
    unsigned alpha_test, alpha_function;    /* GL order 0..7 */
    uint8_t alpha_reference;                /* round(ref * 255) */
};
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
#endif
