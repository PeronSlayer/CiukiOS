/* SPDX-License-Identifier: MIT
 * CiukiOS addition (fx-sis315 rounds 2-3): verifier of the copied SiS 315/330 3D command stream.
 * Grammar, register meanings and evidence: docs/design/sis315-3d-commands.md. Independent of the
 * client encoder (sdk/mesa-historical/sis315_emit.c); no floating point, mapping or hardware I/O.
 * Surfaces come from the display owner's binding, never from the stream. */
#ifndef CIUKI_SIS315_3D_VERIFY_H
#define CIUKI_SIS315_3D_VERIFY_H
#include <stdint.h>

#define SIS315_3D_CLASS_325 0x400u
#define SIS315_3D_CLASS_330 0x800u
/* Round 9 (lead decision 3, driver rule 1): the largest vertex packet sisgl.dll sends, 32868 words
 * (2988 eleven-word lit vertices, docs/design/sis315-3d-commands.md Section 4, captures zbig and
 * zbig2); one copied stream holds such a packet with its state block. Round 12: the stream holds
 * the largest packet of the capacity rule below with its records and initialisation block (160 KiB). */
#define SIS315_3D_MAX_WORDS 40960u   /* one copied stream */
/* Vertex words in one packet. Round 12 (spec 4, "Packet capacity"): sisgl.dll closes a packet after
 * the chunk that takes its stream past the 32768-word vertex block, so a packet is at most that
 * block plus the largest chunk, 144 triangles of eleven-word vertices (4752 words); the largest the
 * captures show is 33792 words [C:zcap/c8_apre]. */
#define SIS315_3D_MAX_PACKET 37520u

struct sis315_3d_surface {
    unsigned offset;   /* video-memory offset, bytes (VM base 0, spec Section 8) */
    unsigned pitch;    /* bytes */
    unsigned bpp;      /* 16 or 32 */
};
struct sis315_3d_binding {
    unsigned chip_class;   /* the depth surface's bpp 32 admits both 32-bit layouts (Z32, Z24S8) */
    unsigned width, height;
    unsigned vram_bytes;
    struct sis315_3d_surface colour[2]; /* front and back: either may be the render target */
    struct sis315_3d_surface depth;
    unsigned texture_offset, texture_bytes; /* the session's texture heap */
    /* fx-sis315win: a window drawable's session (docs/design/gpu-historical-ports.md "fx-sis315win").
     * Its one picture is the private back plane (colour[0] and colour[1] the same surface, of the
     * window's width x height); the scanout [screen_offset, screen_offset + screen_bytes) holds the
     * desktop and the other windows, so no surface, the depth surface's one-past tail (spec 7.2) and
     * the texture heap may touch it. 0: a full-screen lease (colour[0] is the scanout). */
    unsigned windowed;
    unsigned screen_offset, screen_bytes;
};

/* Per-stream decoder state (no state crosses streams: every draw carries its whole state). */
#define SIS315_3D_UNITS 2u
#define SIS315_3D_LEVELS 12u
struct sis315_3d_vtex {
    uint32_t format, filter, size;
    uint32_t address[SIS315_3D_LEVELS];
    uint16_t pitch[SIS315_3D_LEVELS];  /* the level's pitch halfword (0: not written) */
    uint32_t seen;                     /* bit l: address of level l written; bits 16..18 format, size, filter */
};
struct sis315_3d_vstate {
    uint32_t enable, state, zctl, zaddr, cctl, caddr, clip_y, clip_x, cmask;
    uint32_t prim, vsize, vmask, vformat, vformat_hi, pretransformed;
    uint32_t light9400, light9a00, light9a04;  /* round 9: spec 5.1 */
    uint32_t comb[2][4];               /* per unit: class 0x400 colour, alpha; class 0x800 two words each */
    uint32_t comb_seen;                /* bit 4*unit + word */
    struct sis315_3d_vtex tex[SIS315_3D_UNITS];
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
/* 1 when the binding is admissible: surfaces inside video memory, aligned and pairwise disjoint (the two
 * colour surfaces may be the same one); fx-sis315win: a windowed binding has one colour surface and leaves
 * the scanout untouched (above). */
int sis315_3d_binding_valid(const struct sis315_3d_binding *);
#endif
