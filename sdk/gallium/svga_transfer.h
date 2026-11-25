/* SPDX-License-Identifier: MIT
 * fx-svga round 3: the linear buffer object behind a finished READ transfer
 * of the svga pipe driver (svga_transfer.c). Private to the Gallium module;
 * not an installed SDK header. */
#ifndef CG_SVGA_TRANSFER_H
#define CG_SVGA_TRANSFER_H
#include <stdint.h>
struct pipe_transfer;
/* The GEM handle and byte offset of the buffer object that holds the whole
 * mapped box of `transfer` (the driver's DMA path), 0; -EOPNOTSUPP when the
 * transfer has no such object (direct map of a guest-backed surface, or a
 * split transfer through a malloc'ed buffer). */
int cg_svga_transfer_bo(struct pipe_transfer *transfer, uint32_t *handle, uint32_t *offset);
#endif
