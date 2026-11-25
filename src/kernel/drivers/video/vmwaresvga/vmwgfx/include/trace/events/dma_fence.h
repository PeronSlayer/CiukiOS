/* SPDX-License-Identifier: GPL-2.0-only
 * Tracepoints of drivers/dma-buf/dma-fence.c (Linux v6.1.100
 * include/trace/events/dma_fence.h): no tracing in CiukiOS. */
#ifndef CIUKI_VMW_TRACE_DMA_FENCE_H
#define CIUKI_VMW_TRACE_DMA_FENCE_H
struct dma_fence;
#define EXPORT_TRACEPOINT_SYMBOL(name) extern int ciuki_vmw_tracepoint_##name
#define EXPORT_TRACEPOINT_SYMBOL_GPL(name) extern int ciuki_vmw_tracepoint_##name
static inline void trace_dma_fence_emit(struct dma_fence *f) { (void)f; }
static inline void trace_dma_fence_init(struct dma_fence *f) { (void)f; }
static inline void trace_dma_fence_destroy(struct dma_fence *f) { (void)f; }
static inline void trace_dma_fence_enable_signal(struct dma_fence *f) { (void)f; }
static inline void trace_dma_fence_signaled(struct dma_fence *f) { (void)f; }
static inline void trace_dma_fence_wait_start(struct dma_fence *f) { (void)f; }
static inline void trace_dma_fence_wait_end(struct dma_fence *f) { (void)f; }
#endif
