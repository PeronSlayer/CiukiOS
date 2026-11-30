/* SPDX-License-Identifier: MIT
 * Batch-buffer execution, the vendor's sequence (i740_3d_exec.h). */
#include "i740_3d_exec.h"
#include <ciuki/abi.h>

/* The words of one buffer's chaining tail at index n (gfxdd32 D:B0107638):
 * a NOP when n is even, one more NOP, then the batch instruction on a qword
 * boundary. Returns the buffer's total length (n + 4 or n + 3). */
static unsigned chain(uint32_t *b, unsigned n, uint32_t next_qwords, uint32_t next_bus)
{
    if (!(n & 1u)) b[n++] = I740_3D_NOP;
    b[n++] = I740_3D_NOP;
    b[n++] = I740_3D_BATCH | (next_qwords - 1u);
    b[n++] = next_bus;
    return n;
}

/* The vendor's length field: (n + 4) / 2 qwords for n instruction dwords
 * (D:B0107663..B010766C), i.e. the instructions and their chaining tail. The
 * last buffer ends instead with the kernel's pipeline flush (every vendor
 * submission closes with one, C:all) and the fence store, padded to a qword:
 * n + 4 or n + 5 dwords. */
static uint32_t qwords(unsigned n) { return (n + 4u) / 2u; }
static uint32_t last_qwords(unsigned n) { return (n + 5u) / 2u; }

unsigned i740_3d_batch_build(const struct i740_3d_batch *batch, const uint32_t *p, unsigned dwords,
                             uint32_t seq, uint32_t kick[2])
{
    unsigned count[I740_3D_BUFFERS], first[I740_3D_BUFFERS], used = 0, at = 0;
    if (!batch || !batch->cpu || !p || !kick || !dwords || dwords > I740_3D_MAX_DWORDS ||
        (batch->bus & 7u) || (batch->fence_bus & 3u) || !batch->fence_cpu)
        return 0;
    /* Pass 1: whole instructions per buffer, at most I740_3D_MAX_INSN dwords
     * each, so that the tail (chain: <= 4, fence and pad: <= 4) fits. */
    first[0] = 0; count[0] = 0;
    while (at < dwords) {
        unsigned len = i740_3d_insn_dwords(p + at, dwords - at);
        if (!len || len > I740_3D_MAX_INSN) return 0;
        if (count[used] + len > I740_3D_MAX_INSN) {
            if (++used == I740_3D_BUFFERS) return 0;
            first[used] = at; count[used] = 0;
        }
        count[used] += len;
        at += len;
    }
    used++;
    /* Pass 2: copy and chain. */
    for (unsigned b = 0; b < used; ++b) {
        uint32_t *buf = batch->cpu + b * I740_3D_BUFFER_DWORDS;
        unsigned n = count[b];
        for (unsigned i = 0; i < n; ++i) buf[i] = p[first[b] + i];
        if (b + 1u < used) {
            (void)chain(buf, n, b + 2u == used ? last_qwords(count[b + 1u]) : qwords(count[b + 1u]),
                        batch->bus + (b + 1u) * I740_3D_BUFFER_DWORDS * 4u);
        } else {
            buf[n++] = I740_3D_FLUSH;
            buf[n++] = I740_3D_STORE;
            buf[n++] = batch->fence_bus;
            buf[n++] = seq;
            if (n & 1u) buf[n++] = I740_3D_NOP; /* count <= I740_3D_MAX_INSN: at most 2048 dwords */
        }
    }
    kick[0] = I740_3D_BATCH | ((used == 1u ? last_qwords(count[0]) : qwords(count[0])) - 1u);
    kick[1] = batch->bus;
    return used;
}

int i740_3d_execute(const struct i740_3d_io *io, const struct i740_3d_batch *batch, const uint32_t *p,
                    unsigned dwords, uint32_t seq, uint64_t budget_us)
{
    uint32_t kick[2];
    uint64_t start, now;
    if (!io || !io->read8 || !io->write32 || !io->now_us || !io->idle || !io->publish || !io->fence ||
        !p || !dwords || dwords > I740_3D_MAX_DWORDS || !budget_us || !seq)
        return -EINVAL;
    if (!i740_3d_batch_build(batch, p, dwords, seq, kick)) return -EINVAL;
    *batch->fence_cpu = ~seq;
    io->publish(io->ctx);
    start = io->now_us(io->ctx);
    /* XFree86 WAIT_LP_FIFO(2): wait while the in-use count exceeds 15 - 2. */
    for (;;) {
        uint8_t in_use = io->read8(io->ctx, I740_3D_LP_FIFO_COUNT);
        if (in_use <= (I740_3D_FIFO_DEPTH - 1u) - 2u) break;
        now = io->now_us(io->ctx);
        if (now < start || now - start >= budget_us) return -EBUSY;
        if (io->pause) io->pause(io->ctx);
    }
    io->write32(io->ctx, I740_3D_LP_FIFO, kick[0]);
    io->write32(io->ctx, I740_3D_LP_FIFO, kick[1]);
    while (io->fence(io->ctx) != seq) {
        now = io->now_us(io->ctx);
        if (now < start || now - start >= budget_us) return -EBUSY;
        if (io->pause) io->pause(io->ctx);
    }
    return io->idle(io->ctx);
}
