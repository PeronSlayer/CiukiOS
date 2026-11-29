/* SPDX-License-Identifier: MIT
 * CiukiOS addition: ordered, flow-controlled execution of a stream that
 * nv3_3d_verify already accepted, on an abstract NV03 BAR0 view. The display
 * owner reservation covers verify, execute and the idle proof; this unit
 * takes no lock, mapping or PCI authority and never retries a partial stream. */
#ifndef CIUKI_NV3_3D_EXEC_H
#define CIUKI_NV3_3D_EXEC_H
#include "nv3_3d_verify.h"

/* NV3_FIFO of nv3.h: the USER (FIFO) area inside BAR0. */
#define NV3_3D_FIFO_BASE 0x800000u
#define NV3_3D_FIFO_BYTES 0x10000u
struct nv3_3d_io {
    void *ctx;
    uint16_t (*read16)(void *ctx, uint32_t bar0_offset);
    void (*write32)(void *ctx, uint32_t bar0_offset, uint32_t value);
    uint64_t (*now_us)(void *ctx);
    int (*idle)(void *ctx); /* 0 once the engine drained everything accepted */
};
/* Whole-stream precheck (offsets aligned and inside the FIFO area) before the
 * first write. A sub-channel with no free FIFO slot before the deadline stops
 * the stream: -EBUSY, after exactly the writes already made (the caller
 * quarantines the engine). Success includes the idle proof. */
int nv3_3d_execute(const struct nv3_3d_io *, const struct nv3_3d_pair *verified,
                   unsigned pairs, uint64_t budget_us);
#endif
