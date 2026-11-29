/* SPDX-License-Identifier: MIT
 * CiukiOS addition (fx-tridentxp round 2). Register sequences from the
 * disassembly of tridxp.dll (Trident Windows 2000 Blade XP display driver):
 *   idle   D:0x862f0 / D:0x863c0
 *   kick   D:0x86510: pad with 0xff800000 to the next 16 bytes (a whole
 *          16 bytes when already aligned), then 0x236c := 0x10000000,
 *          0x234c := (qwords - 1) << shift, 0x2350 := bus address,
 *          0x2354 := 0, 0x2368 := 0xa0000 | agp.
 * No other DMA register is written. */
#include "trident_xp_dma.h"
#include <ciuki/abi.h>

static int expired(const struct gpuhist_trident_xp_io *io, uint64_t start, uint64_t budget)
{
    return io->now_us(io->ctx) - start > budget;
}

int gpuhist_trident_xp_idle(const struct gpuhist_trident_xp_io *io, uint64_t budget_us)
{
    if (!io || !io->read32 || !io->now_us) return -EINVAL;
    const uint64_t start = io->now_us(io->ctx);
    unsigned idle = 0;
    while (idle < 5) {
        uint32_t dma, status;
        int e = io->read32(io->ctx, 0x2370, &dma);
        if (e) return e;
        if (dma & 0x100u) idle = 0;
        else {
            e = io->read32(io->ctx, 0x2800, &status);
            if (e) return e;
            idle = (status & 0x80000001u) == 0x80000001u ? idle + 1 : 0;
        }
        if (idle < 5 && expired(io, start, budget_us)) return -ETIMEDOUT;
    }
    for (;;) {
        uint32_t status;
        int e = io->read32(io->ctx, 0x2800, &status);
        if (e) return e;
        if ((status & 0xffu) == 0xffu) return 0;
        if (expired(io, start, budget_us)) return -ETIMEDOUT;
    }
}

int gpuhist_trident_xp_submit(const struct gpuhist_trident_xp_io *io, const struct gpuhist_trident_xp_dma *d,
                              const struct gpuhist_trident_binding *b, const uint32_t *words,
                              unsigned count, uint64_t budget_us)
{
    if (!io || !io->read32 || !io->write32 || !io->now_us || !d || !d->cpu || (d->bus & 15) ||
        (d->length_shift != 10 && d->length_shift != 13) || d->agp > 1) return -EINVAL;
    int e = gpuhist_trident_xp_verify(b, words, count);
    if (e) return e;
    const unsigned padded = count + 4 - (count & 3);   /* 1..4 pad dwords, as the driver */
    if (padded > d->capacity_words || (uint64_t)d->bus + (uint64_t)padded * 4 > 0x100000000ull)
        return -ENOSPC;
    const uint32_t qwords = padded / 2;
    if ((uint64_t)(qwords - 1) << d->length_shift > 0xffffffffull) return -ENOSPC;
    e = gpuhist_trident_xp_idle(io, budget_us);
    if (e) return e;
    if (words != d->cpu) for (unsigned i = 0; i < count; ++i) d->cpu[i] = words[i];
    for (unsigned i = count; i < padded; ++i) d->cpu[i] = 0xff800000u;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);   /* buffer before the doorbell */
    if (io->publish) e = io->publish(io->ctx, d->cpu, d->bus, padded * 4u);
    if (e) return e < 0 ? e : -EIO;
    if (!e) e = io->write32(io->ctx, 0x236c, 0x10000000u);
    if (!e) e = io->write32(io->ctx, 0x234c, (qwords - 1) << d->length_shift);
    if (!e) e = io->write32(io->ctx, 0x2350, d->bus);
    if (!e) e = io->write32(io->ctx, 0x2354, 0);
    if (!e) e = io->write32(io->ctx, 0x2368, 0xa0000u | d->agp);
    if (e) return e < 0 ? e : -EIO;
    e = gpuhist_trident_xp_idle(io, budget_us);
    return e;
}
