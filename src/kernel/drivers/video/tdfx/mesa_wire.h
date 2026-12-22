/* SPDX-License-Identifier: MIT. Private copied protocol of the tdfx Mesa
 * port (docs/validation/fx-mesatdfx.md), never installed.
 *
 * The client runs the complete Mesa 7.11.2 tdfx driver over the complete
 * Glide3x h5 DRI library. Glide writes its command FIFO into a RAM ring; the
 * adapter sends each written range of that ring as one CM_TDFX_SUBMIT. The
 * kernel verifies every packet against the client's private extents and
 * replays the result through the owner's command FIFO. */
#ifndef CIUKI_TDFX_MESA_WIRE_H
#define CIUKI_TDFX_MESA_WIRE_H
#include <stdint.h>
#define CM_TDFX_DRIVER 9u
#define CM_TDFX_SUBMIT 0x40u
#define CM_TDFX_TOPOLOGY 0x41u
#define CM_TDFX_CONFIGURE_AA 0x42u
/* gpci.c GLIDE_34GETENV: AA2 X/Y[0..1], AA4 X/Y[0..3],
 * AA8 X/Y[0..7], in that order. Unset variables retain upstream defaults. */
#define CM_TDFX_JITTER_COUNT 28u
struct cm_tdfx_jitter {
    uint32_t present;
    uint32_t value[CM_TDFX_JITTER_COUNT];
};
static inline const char *cm_tdfx_jitter_name(unsigned i)
{
    static const char *const names[CM_TDFX_JITTER_COUNT] = {
        "FX_GLIDE_AA2_OFFSET_X0", "FX_GLIDE_AA2_OFFSET_X1",
        "FX_GLIDE_AA2_OFFSET_Y0", "FX_GLIDE_AA2_OFFSET_Y1",
        "FX_GLIDE_AA4_OFFSET_X0", "FX_GLIDE_AA4_OFFSET_X1", "FX_GLIDE_AA4_OFFSET_X2", "FX_GLIDE_AA4_OFFSET_X3",
        "FX_GLIDE_AA4_OFFSET_Y0", "FX_GLIDE_AA4_OFFSET_Y1", "FX_GLIDE_AA4_OFFSET_Y2", "FX_GLIDE_AA4_OFFSET_Y3",
        "FX_GLIDE_AA8_OFFSET_X0", "FX_GLIDE_AA8_OFFSET_X1", "FX_GLIDE_AA8_OFFSET_X2", "FX_GLIDE_AA8_OFFSET_X3",
        "FX_GLIDE_AA8_OFFSET_X4", "FX_GLIDE_AA8_OFFSET_X5", "FX_GLIDE_AA8_OFFSET_X6", "FX_GLIDE_AA8_OFFSET_X7",
        "FX_GLIDE_AA8_OFFSET_Y0", "FX_GLIDE_AA8_OFFSET_Y1", "FX_GLIDE_AA8_OFFSET_Y2", "FX_GLIDE_AA8_OFFSET_Y3",
        "FX_GLIDE_AA8_OFFSET_Y4", "FX_GLIDE_AA8_OFFSET_Y5", "FX_GLIDE_AA8_OFFSET_Y6", "FX_GLIDE_AA8_OFFSET_Y7"
    };
    return i < CM_TDFX_JITTER_COUNT ? names[i] : (const char *)0;
}
static inline uint32_t cm_tdfx_jitter_get(void *ctx, const char *name, uint32_t fallback)
{
    const struct cm_tdfx_jitter *j = ctx;
    for (unsigned i = 0; i < CM_TDFX_JITTER_COUNT; i++) if (j->present & (1u << i)) {
        const char *a = name, *b = cm_tdfx_jitter_name(i);
        while (*a && *a == *b) { a++; b++; }
        if (*a == *b) return j->value[i];
    }
    return fallback;
}
/* Before the first submission only. Outputs are owned card offsets, never
 * process mappings. The layout is published only after complete validation. */
struct cm_tdfx_aa {
    uint32_t version;
    uint32_t samples;
    uint32_t force_old;
    uint32_t legacy_offsets;
    uint32_t texture_bytes;
    uint32_t front;
    uint32_t back;
    uint32_t depth;
    struct cm_tdfx_jitter jitter;
};
struct cm_tdfx_topology {
    uint32_t version;
    uint32_t chips;
    uint32_t band_height;
    uint32_t samples;
};
/* The client's RAM command ring sits at heap_first (card offset) and is
 * CM_TDFX_FIFO_BYTES long; Glide's grDRIOpen fifoOffset/fifoSize. One
 * submission carries at most the whole ring. */
#define CM_TDFX_FIFO_BYTES 0x20000u
#define CM_TDFX_MAX_WORDS (CM_TDFX_FIFO_BYTES / 4u)
/* Register window handed to Glide as the DRI register map (drmMap of
 * TDFXDRIRec.regs): IO, command-AGP, 2D and 3D register spaces up to the
 * last TMU chip select (h3defs.h SST_*_OFFSET). A RAM model, never MMIO. */
#define CM_TDFX_REGS_BYTES 0x220000u
struct cm_tdfx_submit { uint32_t words, flags; uint32_t data[]; };

/* Command FIFO packet headers, glide3x/h5/incsrc/h3gdefs.h (SSTCP_*).
 * cm_tdfx_packet_words returns the number of words of the packet that
 * starts at p (header included), 0 for a malformed or unknown header and
 * for one that does not fit in avail words. Packet 3 vertex sizes follow
 * the setup-mode parameter mask (h3defs.h SST_SETUP_*, the order Glide's
 * _grValidateState builds in gc->state.vData and xdraw2/gxdraw emits). */
#define CM_TDFX_PKT(h) ((h) & 7u)
#define CM_TDFX_PKT0_FUNC(h) (((h) >> 3) & 7u)
#define CM_TDFX_PKT0_NOP 0u
#define CM_TDFX_PKT0_JMP_LOCAL 3u
#define CM_TDFX_PKT0_ADDR(h) (((h) >> 6) & 0x7fffffu)
static inline uint32_t cm_tdfx_pkt3_vertex_words(uint32_t h)
{
    uint32_t mask = (h >> 10) & 0xfffu, n = 2;      /* X, Y */
    /* gglide.c _grValidateState: a packed colour is one ARGB word for
     * RGB and/or A; float colour is R, G, B and A words. */
    if (h & (1u << 28)) n += (mask & 3u) ? 1u : 0u;
    else n += ((mask & 1u) ? 3u : 0u) + ((mask & 2u) ? 1u : 0u);
    if (mask & 4u) n += 1u;                          /* Z */
    if (mask & 8u) n += 1u;                          /* Wb (Q) */
    if (mask & 16u) n += 1u;                         /* W0 */
    if (mask & 32u) n += 2u;                         /* S0, T0 */
    if (mask & 64u) n += 1u;                         /* W1 */
    if (mask & 128u) n += 2u;                        /* S1, T1 */
    return n;
}
static inline uint32_t cm_tdfx_popcount(uint32_t v)
{
    uint32_t n = 0;
    for (; v; v &= v - 1u) n++;
    return n;
}
static inline uint32_t cm_tdfx_packet_words(const uint32_t *p, uint32_t avail)
{
    if (!avail) return 0;
    uint32_t h = p[0], n;
    switch (CM_TDFX_PKT(h)) {
    case 0: n = 1; break;
    case 1: n = 1u + (h >> 16); if (n == 1) return 0; break;
    case 2: n = 1u + cm_tdfx_popcount(h >> 3); if (n == 1) return 0; break;
    case 3: {
        uint32_t vertices = (h >> 6) & 15u;
        if (!vertices) return 0;
        n = 1u + vertices * cm_tdfx_pkt3_vertex_words(h);
        break;
    }
    case 4: n = 1u + cm_tdfx_popcount((h >> 15) & 0x3fffu); if (n == 1) return 0; break;
    case 5: {
        if (avail < 2) return 0;
        n = 2u + ((h >> 3) & 0x7ffffu);
        if (n == 2) return 0;
        break;
    }
    default: return 0; /* packet 6 (AGP move) and 7 are never accepted */
    }
    return n <= avail ? n : 0;
}
#endif
