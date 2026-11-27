/* fx-q3perf4: zeroing of large driver allocations with kernel safe points.
 *
 * Linux allocates AGP backing pages one by one with
 * alloc_page(GFP_KERNEL | GFP_DMA32 | __GFP_ZERO) (drivers/char/agp/generic.c
 * agp_generic_alloc_page, v6.1); a GFP_KERNEL allocation may sleep and
 * might_sleep() is a voluntary reschedule point, so a 16 MiB AGP heap is
 * never one uninterrupted stretch. CiukiOS's kernel is non-preemptible: the
 * agpgart platform cleared each page (and each contiguous run) with one
 * memset and no safe point, and Quake III's 16 MiB AGP texture heap held the
 * display worker for 61 ms (trial [kernel] stretch_max_ms=61 eip=memset).
 * kzero_preemptible clears in KZERO_CHUNK pieces (64 KiB, about 0.25 ms on
 * the slowest baseline) and offers kpreempt_point() after every piece, a
 * no-op with IF=0 or under a preemption hold (f0-42 R1: <= 1 ms between
 * safe points). */
#ifndef CIUKI_KZERO_H
#define CIUKI_KZERO_H
#include <stddef.h>
#include <stdint.h>
#include "task.h"
#define KZERO_CHUNK 65536u
static inline void kzero_preemptible(void *p, size_t bytes)
{
    uint8_t *at = p;
    while (bytes) {
        size_t n = bytes > KZERO_CHUNK ? KZERO_CHUNK : bytes;
        __builtin_memset(at, 0, n);
        at += n; bytes -= n;
        kpreempt_point();
    }
}
#endif
