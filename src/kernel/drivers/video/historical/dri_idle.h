/* SPDX-License-Identifier: MIT
 * Bounded physical completion wait, under the display reservation.
 * The family sampler supplies the complete read-only device proof. */
#ifndef CIUKI_GPUHIST_DRI_IDLE_H
#define CIUKI_GPUHIST_DRI_IDLE_H
#include "../drm/dri1_dma.h"
#include <ciuki/abi.h>

static inline int gpuhist_dri_idle_wait(void *ctx, int (*sample)(void *, bool *),
                                      uint64_t (*now_us)(void *), int (*delay_us)(void *, unsigned))
{
    const unsigned step = 10;
    uint64_t start = now_us(ctx), previous = start;
    unsigned waited = 0;
    for (unsigned poll = 0; poll < DRI1_DMA_MAX_POLLS; ++poll) {
        uint64_t now = now_us(ctx);
        if (now < previous || now - start >= DRI1_DMA_WAIT_US || waited >= DRI1_DMA_WAIT_US)
            return -ETIMEDOUT;
        previous = now;
        bool complete = false;
        int e = sample(ctx, &complete);
        if (e) return e < 0 ? e : -EIO;
        now = now_us(ctx);
        if (now < previous || now - start >= DRI1_DMA_WAIT_US) return -ETIMEDOUT;
        previous = now;
        if (complete) return 0;
        e = delay_us(ctx, step);
        if (e) return e < 0 ? e : -EIO;
        waited += step;
    }
    return -ETIMEDOUT;
}
#endif
