/* SPDX-License-Identifier: MIT
 * LP FIFO flow control as XFree86 WAIT_LP_FIFO(n): wait while the in-use count
 * exceeds 15 - n, then write n dwords to LP_FIFO. */
#include "i740_3d_exec.h"
#include <ciuki/abi.h>

int i740_3d_execute(const struct i740_3d_io *io, const uint32_t *p, unsigned dwords, uint64_t budget_us)
{
    uint64_t start;
    unsigned at = 0;
    if (!io || !io->read8 || !io->write32 || !io->now_us || !io->idle || !p || !dwords ||
        dwords > I740_3D_MAX_DWORDS || !budget_us)
        return -EINVAL;
    start = io->now_us(io->ctx);
    while (at < dwords) {
        unsigned n = dwords - at < I740_3D_CHUNK ? dwords - at : I740_3D_CHUNK;
        for (;;) {
            uint64_t now;
            uint8_t used = io->read8(io->ctx, I740_3D_LP_FIFO_COUNT);
            if (used <= (I740_3D_FIFO_DEPTH - 1u) - n) break;
            now = io->now_us(io->ctx);
            if (now < start || now - start >= budget_us) return -EBUSY;
        }
        for (unsigned i = 0; i < n; ++i) io->write32(io->ctx, I740_3D_LP_FIFO, p[at + i]);
        at += n;
    }
    return io->idle(io->ctx);
}
