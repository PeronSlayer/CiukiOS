/* SPDX-License-Identifier: MIT
 * CiukiOS addition: ordered, flow-controlled execution of a stream that
 * i740_3d_verify already accepted, through the low-priority instruction FIFO
 * (LP_FIFO, the window the XFree86 2D path writes; docs/design/i740-3d-commands.md,
 * "Execution in CiukiOS"). The display owner's reservation covers verify, execute
 * and the idle proof; this unit takes no lock, mapping or PCI authority and never
 * retries a partial stream. */
#ifndef CIUKI_I740_3D_EXEC_H
#define CIUKI_I740_3D_EXEC_H
#include "i740_3d_verify.h"

#define I740_3D_LP_FIFO 0x1000u        /* XFree86 i740_reg.h LP_FIFO */
#define I740_3D_LP_FIFO_COUNT 0x3040u  /* entries in use, 0..15 (WAIT_LP_FIFO) */
#define I740_3D_FIFO_DEPTH 16u
#define I740_3D_CHUNK 8u               /* dwords written per free-space proof */
struct i740_3d_io {
    void *ctx;
    uint8_t (*read8)(void *ctx, uint32_t mmio_offset);
    void (*write32)(void *ctx, uint32_t mmio_offset, uint32_t value);
    uint64_t (*now_us)(void *ctx);
    int (*idle)(void *ctx);            /* 0 once the parser and both engines drained */
};
/* A FIFO that does not free a chunk before the deadline stops the stream with
 * -EBUSY after exactly the writes already made (the caller quarantines the
 * engine). Success includes the idle proof. */
int i740_3d_execute(const struct i740_3d_io *, const uint32_t *verified, unsigned dwords,
                    uint64_t budget_us);
#endif
