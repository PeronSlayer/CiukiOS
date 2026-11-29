/* SPDX-License-Identifier: MIT
 * FifoFree polling as riva_hw.h RIVA_FIFO_FREE: the 16-bit field at +0x10 of
 * each sub-channel counts free bytes; one 32-bit method needs four. */
#include "nv3_3d_exec.h"
#include <ciuki/abi.h>

int nv3_3d_execute(const struct nv3_3d_io *io, const struct nv3_3d_pair *p,
                   unsigned pairs, uint64_t budget_us)
{
    uint64_t start;
    if (!io || !io->read16 || !io->write32 || !io->now_us || !io->idle || !p || !pairs ||
        pairs > NV3_3D_MAX_PAIRS || !budget_us)
        return -EINVAL;
    for (unsigned i = 0; i < pairs; ++i)
        if ((p[i].offset & 3u) || p[i].offset >= NV3_3D_FIFO_BYTES) return -EINVAL;
    start = io->now_us(io->ctx);
    for (unsigned i = 0; i < pairs; ++i) {
        uint32_t channel = NV3_3D_FIFO_BASE + (p[i].offset & ~0x1fffu);
        for (;;) {
            uint64_t now;
            if ((io->read16(io->ctx, channel + 0x10u) >> 2) >= 1u) break;
            now = io->now_us(io->ctx);
            if (now < start || now - start >= budget_us) return -EBUSY;
        }
        io->write32(io->ctx, NV3_3D_FIFO_BASE + p[i].offset, p[i].value);
    }
    return io->idle(io->ctx);
}
