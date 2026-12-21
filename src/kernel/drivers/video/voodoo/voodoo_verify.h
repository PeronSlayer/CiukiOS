/* SPDX-License-Identifier: GPL-2.0-only
 * fx-voodoo12: verifier of the client streams of a Voodoo Graphics or
 * Voodoo2 session (decision 1 option (a) of the owner, 2026-11-25).
 *
 * The client runs unmodified Glide3x sst1/cvg except for the CiukiOS seam in
 * its store macros (contract, docs/design/f7-family-3dfx-voodoo.md): every
 * store Glide makes to the board becomes data the kernel checks here before
 * anything reaches the device.
 *   - records: (address, value) pairs, the stores of Glide sst1 (registers,
 *     LFB, texture space) and the LFB/texture stores of Glide cvg inside a
 *     grLfbLock pair. Address = BAR0 byte offset; bit 24 marks a 16-bit
 *     LFB store (SET16).
 *   - packets: the Voodoo2 command FIFO packets Glide cvg writes into its
 *     ring (cvgdefs.h SSTCP_*), checked packet by packet.
 * Upstream has no verifier (Device3Dfx /dev/3dfx granted the board to the
 * process); this is CiukiOS platform code, the device boundary.
 *
 * Rules, all checked against the kernel's session layout:
 *   - init, video, DAC/CLUT, command FIFO, interrupt and TMU init registers
 *     are refused (the kernel owner programs them);
 *   - every drawing command (triangleCMD, FtriangleCMD, fastfillCMD,
 *     sBeginTriCMD/sDrawTriCMD, packet 3) needs rectangle clipping enabled
 *     with a clip inside the screen, a front/back draw buffer and, without an
 *     aux buffer, no aux writes: the memory mapper then keeps every pixel
 *     inside the session's colour/aux buffers, never in the memory FIFO or
 *     command FIFO pages that follow them;
 *   - the only blit is Glide's SGRAM page fill (gglide.c grBufferClear,
 *     GLIDE_BLIT_CLEAR) inside the buffer pages; other blits are refused;
 *   - LFB stores stay inside the visible buffers for the current lfbMode
 *     format; texture stores address an existing TMU;
 *   - command FIFO control packets: NOP, and a final local jump to the
 *     ring start (Glide's wrap), which is consumed here, never replayed.
 * A refused submission changes no state (transactional). */
#ifndef CIUKI_VOODOO_VERIFY_H
#define CIUKI_VOODOO_VERIFY_H
#include <stdbool.h>
#include <stdint.h>
#include "voodoo_hw.h"

#define VOODOO_REC_16BIT (1u << 24)
#define VOODOO_MAX_WORDS 0x8000u          /* one submission */

struct voodoo_layout {
    enum voodoo_chip chip;
    uint32_t width, height, ncol, naux, mem_offset, tmus, fifo_start;
    uint32_t yorigin; /* protected fbiInit3 readback, not always height-1 in original CVG SLI */
    uint32_t peer_yorigin;
    bool sli;
};
struct voodoo_vstats {
    uint64_t submissions, words, draws, fills, blits, swaps, lfb_words, texture_words, refused, jumps;
};
struct voodoo_verifier {
    struct voodoo_layout l;
    uint32_t cur[3][256], next[3][256];   /* FBI, TMU0, TMU1 shadows */
    struct voodoo_vstats stats, pending;
    uint32_t replay_words;                /* words of the last verified packet stream to replay */
    const char *why;                      /* last refusal (diagnostics, host tests) */
};
void voodoo_verify_init(struct voodoo_verifier *, const struct voodoo_layout *);
/* 0 or -EINVAL; verified streams leave `next` pending until commit. */
int voodoo_verify_records(struct voodoo_verifier *, const uint32_t *, uint32_t words);
int voodoo_verify_packets(struct voodoo_verifier *, const uint32_t *, uint32_t words);
void voodoo_verify_commit(struct voodoo_verifier *);
void voodoo_layout_of(const struct voodoo_board *, struct voodoo_layout *);
/* Words of the command-FIFO packet starting at p (header included), 0 for a
 * malformed header or one that does not fit in avail. */
uint32_t voodoo_packet_words(const uint32_t *p, uint32_t avail);
#endif
