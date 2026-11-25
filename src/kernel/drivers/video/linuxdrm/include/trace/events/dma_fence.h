/* SPDX-License-Identifier: GPL-2.0-only
 * fx-gpuplat round 2: the dma_fence tracepoints of Linux v6.1.100
 * include/trace/events/dma_fence.h (dma_fence_emit, _init, _destroy,
 * _enable_signal, _signaled, _wait_start, _wait_end) are registration
 * (doc section 3: tracepoints are not compiled); each is a no-op that
 * still type-checks its argument. */
#ifndef CIUKI_LINUXDRM_TRACE_DMA_FENCE_H
#define CIUKI_LINUXDRM_TRACE_DMA_FENCE_H
#include <ciuki_linuxdrm.h>
struct dma_fence;
#define CIUKI_LDRM_FENCE_TRACE(event) static inline void trace_##event(struct dma_fence *fence) { (void)fence; }
CIUKI_LDRM_FENCE_TRACE(dma_fence_emit)
CIUKI_LDRM_FENCE_TRACE(dma_fence_init)
CIUKI_LDRM_FENCE_TRACE(dma_fence_destroy)
CIUKI_LDRM_FENCE_TRACE(dma_fence_enable_signal)
CIUKI_LDRM_FENCE_TRACE(dma_fence_signaled)
CIUKI_LDRM_FENCE_TRACE(dma_fence_wait_start)
CIUKI_LDRM_FENCE_TRACE(dma_fence_wait_end)
#undef CIUKI_LDRM_FENCE_TRACE
#define EXPORT_TRACEPOINT_SYMBOL(name)
#define EXPORT_TRACEPOINT_SYMBOL_GPL(name)
#endif
