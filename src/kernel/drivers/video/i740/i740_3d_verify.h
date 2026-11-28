/* SPDX-License-Identifier: MIT
 * CiukiOS addition: command-copy verifier for the Intel740 3D instruction stream.
 * No public ABI, mapping or hardware I/O. The surfaces and the texture range come
 * from the display owner, never from the client stream. Grammar, evidence and the
 * exact-chip items: docs/design/i740-3d-commands.md. */
#ifndef CIUKI_I740_3D_VERIFY_H
#define CIUKI_I740_3D_VERIFY_H
#include <stdint.h>

#define I740_3D_MAX_DWORDS 8192u
/* The largest single instruction: one vendor DMA buffer (8 KiB) less its
 * four-dword chaining tail (docs: Transport; fx-i740 round 3). */
#define I740_3D_MAX_INSN 2044u
#define I740_3D_FLUSH 0x80080000u
#define I740_3D_NOP 0xA0000000u
#define I740_3D_BLT 0x6000000Au      /* 2D packet, 12 dwords (XFree86 i740_accel.c) */
#define I740_3D_BLT_FILL 0x010C00F0u /* DYN_DEPTH_16BPP|SOLID_PAT_SELECT|PAT_IS_MONO|ROP F0 */
#define I740_3D_BLT_FILL_2D 0x000C00F0u /* the XFree86 solid fill (no depth field) */
#define I740_3D_BLT_COPY 0x000000CCu /* SRC_IS_IN_COLOR|SRC_USE_SRC_ADDR|ROP CC, top-down */
#define I740_3D_STATE(rr, v) (0x20000000u | ((uint32_t)(rr) << 16) | ((v) & 0xffffu))
#define I740_3D_RECORD(rr, dwords) (0x20000000u | ((uint32_t)(rr) << 16) | ((dwords) - 2u))
#define I740_3D_BULK(rr, dwords) (0x40000000u | ((uint32_t)(rr) << 16) | ((dwords) - 2u))
#define I740_3D_PRIM(kind, n) (((uint32_t)(kind) << 16) | (n))
#define I740_3D_KIND_TRIANGLES 0u
#define I740_3D_KIND_LINES 1u
#define I740_3D_REC_TEXTURE 0x80u
#define I740_3D_REC_COLOUR 0x81u
#define I740_3D_REC_DEPTH 0x83u
#define I740_3D_REC_FOG 0x84u
#define I740_3D_BULK_STIPPLE 0x00u
#define I740_3D_BULK_PALETTE 0x01u
#define I740_3D_REGS 0x27u
#define I740_3D_MAX_LEVELS 11u /* 1024 x 1024 */
/* Texture formats (bits 31:16 of the record's second word). */
#define I740_3D_TEX_RGB565 0x028Cu
#define I740_3D_TEX_ARGB4444 0x0294u
#define I740_3D_TEX_CI8_565 0x028Bu
#define I740_3D_TEX_CI8_4444 0x0293u
#define I740_3D_TEX_CI4_4444 0x0312u
#define I740_3D_TEX_WIDE 0x0100u
#define I740_3D_TEX_TALL 0x0300u

struct i740_3d_binding {
    unsigned owner;
    unsigned generation;
    unsigned width, height;          /* the surfaces' size in pixels, 16 bits per pixel */
    unsigned pitch;                  /* bytes, colour and depth alike; qword multiple */
    unsigned front, back, depth;     /* local-memory byte offsets, qword aligned */
    unsigned local_bytes;
    uint32_t texture_bus;            /* the texture range the owner granted (bus addresses) */
    uint32_t texture_bytes;
};
/* What the verifier tracks across the streams of ONE binding. Start zeroed;
 * updated only when a whole stream verifies. */
struct i740_3d_state {
    uint8_t started;                 /* reg[] holds the documented defaults */
    uint8_t colour, depth, texture, palette;
    uint8_t texture_paletted;
    uint16_t reg[I740_3D_REGS];
    unsigned colour_offset;
};
/* Expected colour-buffer info word for a binding (docs: State records, 81). */
uint32_t i740_3d_colour_info(unsigned pitch_bytes, unsigned height);
/* Bytes one mip level occupies in the strip layout (docs: texture memory layout). */
uint32_t i740_3d_level_bytes(unsigned format, unsigned log2_long, unsigned log2_short, unsigned level);
/* The dword length of the instruction at p (left dwords available) by its
 * client header alone, 0 when the header names no instruction or it does not
 * fit. Grammar only: a nonzero length is not a verification. */
unsigned i740_3d_insn_dwords(const uint32_t *p, unsigned left);
/* copy is immutable kernel storage. An invalid instruction anywhere refuses the
 * WHOLE stream and leaves *state untouched. Zero dwords is not a submission.
 * Success grants no lease or execution authority. */
int i740_3d_verify(const struct i740_3d_binding *, struct i740_3d_state *,
                   const uint32_t *copy, unsigned dwords);
#endif
