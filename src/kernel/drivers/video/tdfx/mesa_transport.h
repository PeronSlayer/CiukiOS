/* SPDX-License-Identifier: MIT
 * Command-FIFO transport of the tdfx Mesa port: replays verified packets
 * through the chip's command FIFO 0 in the client's ring, following
 * xf86-video-tdfx 1.5.0 src/tdfx_priv.c InstallFifo, TDFXSendNOPFifo,
 * TDFXSyncFifo and TDFXShutdownFifo. No interrupt, AGP or bus mastering. */
#ifndef CIUKI_TDFX_MESA_TRANSPORT_H
#define CIUKI_TDFX_MESA_TRANSPORT_H
#include <stdint.h>
#include <stdbool.h>
#include "mesa_drm.h"
struct tdfx_fifo_io {
    void *ctx;
    uint32_t (*read)(void *, uint32_t);            /* MMIO register (BAR0 offset) */
    void (*write)(void *, uint32_t, uint32_t);
    void (*vram_write)(void *, uint32_t, uint32_t); /* card offset, 32-bit store */
    uint32_t (*vram_read)(void *, uint32_t);
    uint64_t (*now)(void *);                        /* microseconds */
    void (*barrier)(void *);                        /* stores reach the chip before MMIO */
};
#define TDFX_FIFO_TIMEOUT_US 2000000u /* TDFXSyncFifo resets after 3 s; never reset here */
#define TDFX_FIFO_POLL_LIMIT 1000000u /* finite even with a stopped clock */
struct tdfx_fifo_stats { uint64_t chunks, words, waits; uint32_t last_read_pointer, last_status; };
/* A board transaction carries a separately owned FIFO and a complete,
 * already verified stream for each die. The caller excludes snooping of
 * chip-local FIFO controls and supplies the original Glide per-die state.
 * Completion of one die never authorizes reuse of another die's storage.
 * No allocation or address translation happens in the transport. */
struct tdfx_fifo_submission {
    const struct tdfx_fifo_io *io;
    const struct tdfx_mesa_config *config;
    const uint32_t *words;
    uint32_t count;
    struct tdfx_fifo_stats *stats;
};
int tdfx_fifo_submit_group(const struct tdfx_fifo_submission *, unsigned chips);
/* Saves and restores what the client's stream changes outside its own
 * private state: the Y origin of miscInit0 and the 2D owner's registers. */
int tdfx_fifo_submit(const struct tdfx_fifo_io *, const struct tdfx_mesa_config *, const uint32_t *, uint32_t,
                     struct tdfx_fifo_stats *);
/* True when command FIFO 0 is enabled or holds words (another producer). */
bool tdfx_fifo_busy(const struct tdfx_fifo_io *);
/* Back/aux buffers use Glide's tile layout: 4 KiB tiles of 128 bytes x 32
 * lines, tile_stride tiles per row (linhwc.c hwcBufferLfbAddr). */
uint32_t tdfx_tile_address(uint32_t base, uint32_t tile_stride, uint32_t x_byte, uint32_t y);
#endif
