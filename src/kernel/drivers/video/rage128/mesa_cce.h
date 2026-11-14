/* SPDX-License-Identifier: MIT */
#ifndef CIUKI_R128_MESA_CCE_H
#define CIUKI_R128_MESA_CCE_H
#include "mesa_drm.h"
#define R128_CCE_RING_BYTES 262144u
#define R128_CCE_VERTEX_OFFSET (R128_CCE_RING_BYTES + 4096u)
#define R128_CCE_VERTEX_GPU R128_CCE_VERTEX_OFFSET
#define R128_CCE_DMA_BYTES (R128_CCE_VERTEX_OFFSET + 16384u)
struct r128_cce;
struct r128_cce_host {
    struct r128_mesa_host io;
    /* Allocates pinned, coherent, contiguous pages; phys is authoritative. */
    void *(*dma_alloc)(void *,uint32_t,uint32_t *);
    void (*dma_free)(void *,void *,uint32_t,uint32_t);
    int (*write_byte)(void *,unsigned,uint8_t);
    int (*master)(void *,int);
    void (*barrier)(void *);
    void (*delay_us)(void *,unsigned);
};
struct r128_cce *r128_cce_create(const struct r128_cce_host *,const void *,size_t);
int r128_cce_begin(struct r128_cce *);
int r128_cce_submit_private(struct r128_cce *,const uint32_t *,unsigned,const void *,unsigned);
int r128_cce_wait_private(struct r128_cce *);
/* On failure all DMA and GART backing remains pinned. */
int r128_cce_destroy_private(struct r128_cce *);
#endif
