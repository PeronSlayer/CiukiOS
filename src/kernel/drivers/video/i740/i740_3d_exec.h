/* SPDX-License-Identifier: MIT
 * CiukiOS addition: ordered execution of a stream that i740_3d_verify already
 * accepted, the way Intel's Windows 98 driver feeds the chip (fx-i740 round 3,
 * lead decision 1; docs/design/i740-3d-commands.md, "Transport" and
 * "Execution in CiukiOS"): the words are copied into kernel-owned 8 KiB batch
 * buffers in contiguous system pages (GFX.vxd _PageAllocate PAGECONTIG|
 * PAGEFIXED), chained with the batch-buffer instruction 0x80020000|(q-1) and
 * the next buffer's bus address (gfxdd32 D:B0107638..B0107673), ended by a
 * pipeline flush and the store-dword fence 0x80000001, address, value (D:B00BA4D0), and started by
 * writing the first batch instruction into the low-priority FIFO window
 * (D:B00BA450). The display owner's reservation covers verify, execute and
 * the idle proof; this unit takes no lock, mapping or PCI authority and never
 * retries a partial stream. Clients never send client 4 words other than the
 * flush: every batch, chain and fence word is the kernel's. */
#ifndef CIUKI_I740_3D_EXEC_H
#define CIUKI_I740_3D_EXEC_H
#include "i740_3d_verify.h"

#define I740_3D_LP_FIFO 0x1000u        /* XFree86 i740_reg.h LP_FIFO */
#define I740_3D_LP_FIFO_COUNT 0x3040u  /* entries in use, 0..15 (WAIT_LP_FIFO) */
#define I740_3D_FIFO_DEPTH 16u
#define I740_3D_BATCH 0x80020000u      /* batch buffer: q qwords at the bus address that follows */
#define I740_3D_STORE 0x80000001u      /* store dword: address, value */
#define I740_3D_BUFFER_DWORDS 2048u    /* the vendor's 8 KiB DMA buffer */
#define I740_3D_BUFFER_TAIL 4u         /* chaining tail (pad, NOP, batch) or fence (3) and pad */
#define I740_3D_BUFFERS 16u            /* one 128 KiB run, the vendor's allocation unit (gfxdd32 D:B00EDE18) */
#define I740_3D_BATCH_BYTES (I740_3D_BUFFERS * I740_3D_BUFFER_DWORDS * 4u)
_Static_assert(I740_3D_MAX_INSN + I740_3D_BUFFER_TAIL == I740_3D_BUFFER_DWORDS, "one instruction fits one buffer");

/* The kernel's batch memory: I740_3D_BUFFERS consecutive buffers at cpu/bus,
 * and one fence dword the chip stores into. Owned by the display owner. */
struct i740_3d_batch {
    uint32_t *cpu;
    uint32_t bus;
    volatile uint32_t *fence_cpu;
    uint32_t fence_bus;
};
struct i740_3d_io {
    void *ctx;
    uint8_t (*read8)(void *ctx, uint32_t mmio_offset);
    void (*write32)(void *ctx, uint32_t mmio_offset, uint32_t value);
    uint64_t (*now_us)(void *ctx);
    int (*idle)(void *ctx);            /* 0 once the parser and both engines drained */
    /* CPU writes to the batch reach memory before the chip fetches it (the
     * uniprocessor cache write-back, as i810_dma_publish/flush_agp_cache). */
    void (*publish)(void *ctx);
    /* The fence dword as memory holds it (CPU caches invalidated first). */
    uint32_t (*fence)(void *ctx);
    /* Optional: one short wait between two polls of the FIFO count or the
     * fence (the platform's microsecond delay); NULL polls back to back. */
    void (*pause)(void *ctx);
};
/* Lays the verified words out as a chain of batch buffers ending with the
 * fence store of `seq`. kick receives the two words that start it. Returns
 * the number of buffers used, 0 when the stream does not fit or an
 * instruction is malformed (nothing is guaranteed about the memory then).
 * Pure: no I/O. */
unsigned i740_3d_batch_build(const struct i740_3d_batch *, const uint32_t *verified, unsigned dwords,
                             uint32_t seq, uint32_t kick[2]);
/* Build, publish, kick, wait for the fence and prove idle. A FIFO that never
 * frees two entries or a fence that never arrives before the deadline stops
 * with -EBUSY (the caller quarantines the engine); an idle proof failure is
 * its error. seq must be nonzero. */
int i740_3d_execute(const struct i740_3d_io *, const struct i740_3d_batch *, const uint32_t *verified,
                    unsigned dwords, uint32_t seq, uint64_t budget_us);
#endif
