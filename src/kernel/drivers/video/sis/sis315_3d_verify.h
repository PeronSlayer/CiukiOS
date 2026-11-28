/* SPDX-License-Identifier: MIT
 * CiukiOS addition (fx-sis315 round 2): verifier of the copied SiS 315/330 3D command stream.
 * Grammar, register meanings and evidence: docs/design/sis315-3d-commands.md. Independent of the
 * client encoder (sdk/mesa-historical/sis315_emit.c); no floating point, mapping or hardware I/O.
 * Surfaces come from the display owner's binding, never from the stream. */
#ifndef CIUKI_SIS315_3D_VERIFY_H
#define CIUKI_SIS315_3D_VERIFY_H
#include <stdint.h>

#define SIS315_3D_CLASS_325 0x400u
#define SIS315_3D_CLASS_330 0x800u
#define SIS315_3D_MAX_WORDS 16384u   /* one copied stream, 64 KiB */
#define SIS315_3D_MAX_PACKET 3072u   /* vertex words in one packet */

struct sis315_3d_surface {
    unsigned offset;   /* video-memory offset, bytes (VM base 0, spec Section 8) */
    unsigned pitch;    /* bytes */
    unsigned bpp;      /* 16 or 32 */
};
struct sis315_3d_binding {
    unsigned chip_class;
    unsigned width, height;
    unsigned vram_bytes;
    struct sis315_3d_surface colour[2]; /* front and back: either may be the render target */
    struct sis315_3d_surface depth;
    unsigned texture_offset, texture_bytes; /* the session's texture heap */
};

/* Per-stream decoder state (no state crosses streams: every draw carries its whole state). */
struct sis315_3d_vstate {
    uint32_t enable, state, zctl, zaddr, cctl, caddr, clip_y, clip_x;
    uint32_t prim, vsize, vmask, vformat;
    uint32_t tex_format, tex_size, tex_addr, tex_filter;
    uint32_t comb[4];
    uint32_t seen;      /* SIS315_3D_SEEN_* of the registers set in this stream */
};

/* Refuses the WHOLE stream (-EINVAL) on any word outside the grammar, any register outside the
 * list, any value outside its rule, a draw whose state is incomplete or whose surfaces, clip or
 * texture are not inside the binding. Zero words is not a stream (-EINVAL). Success grants no
 * execution authority; the caller executes only what it verified, from its own copy. */
int sis315_3d_verify(const struct sis315_3d_binding *, const uint32_t *copy, unsigned words);
/* The same, returning the index of the first refused word (or words on success) for diagnostics. */
int sis315_3d_verify_at(const struct sis315_3d_binding *, const uint32_t *copy, unsigned words,
                        unsigned *refused_at);
int sis315_3d_binding_valid(const struct sis315_3d_binding *);
#endif
