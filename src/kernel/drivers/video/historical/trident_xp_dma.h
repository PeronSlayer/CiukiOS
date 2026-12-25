/* SPDX-License-Identifier: MIT
 * CiukiOS: the Trident Blade XP command-DMA executor (fx-tridentxp round 2).
 * The submission and idle sequences are those of Trident's own Windows 2000
 * display driver (tridxp.dll; docs/design/trident-blade-3d-commands.md,
 * "XP command DMA"). The caller owns the display reservation, the register
 * I/O and a bus-master buffer the engine can read; this unit owns no mapping
 * and no lock. A stream is verified whole (trident_xp_verify.c) before the
 * first register write. */
#ifndef CIUKI_HISTORICAL_TRIDENT_XP_DMA_H
#define CIUKI_HISTORICAL_TRIDENT_XP_DMA_H
#include <stdint.h>
#include "trident_xp_verify.h"

struct gpuhist_trident_xp_io {
    void *ctx;
    int (*read32)(void *ctx, unsigned offset, uint32_t *value);
    int (*write32)(void *ctx, unsigned offset, uint32_t value);
    uint64_t (*now_us)(void *ctx);
    /* Optional (round 3): publish the CPU stores of the padded stream to the device before the doorbell
     * (the DRI1 core's publish provider); 0 or a negative errno. */
    int (*publish)(void *ctx, const void *cpu, uint32_t bus, unsigned bytes);
};
struct gpuhist_trident_xp_dma {
    uint32_t *cpu;            /* kernel view of the bus-master buffer */
    uint32_t bus;             /* its bus address, 16-byte aligned */
    unsigned capacity_words;  /* whole buffer */
    unsigned length_shift;    /* 13 or 10: tridxp.dll derives it from the chip revision */
    unsigned agp;             /* 0x2368 bit 0: 1 when the buffer is reached through AGP */
};
/* Idle as tridxp.dll proves it: the DMA engine not busy (0x2370 bit 8 clear)
 * and five consecutive idle engine reads (0x2800 & 0x80000001 ==
 * 0x80000001), then the FIFO drained (0x2800 & 0xff == 0xff). 0, -ETIMEDOUT
 * after budget_us, or the I/O error. */
int gpuhist_trident_xp_idle(const struct gpuhist_trident_xp_io *, uint64_t budget_us);
/* Verify the whole stream, prove idle, copy it with the driver's 16-byte
 * padding into the buffer, start the engine on it and prove idle again.
 * `words` may be the buffer itself (the DRI1 core's immutable copy: the
 * stream is then padded in place).
 * -EINVAL/-EOPNOTSUPP: refused (nothing written); -ENOSPC: does not fit;
 * -ETIMEDOUT/-EIO: after the kick (the caller quarantines). */
int gpuhist_trident_xp_submit(const struct gpuhist_trident_xp_io *, const struct gpuhist_trident_xp_dma *,
                              const struct gpuhist_trident_binding *, const uint32_t *words,
                              unsigned count, uint64_t budget_us);
#endif
