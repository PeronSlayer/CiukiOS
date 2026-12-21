/* SPDX-License-Identifier: GPL-2.0-only
 * include/linux/swiotlb.h without CONFIG_SWIOTLB (Linux 6.1.100 lines
 * 164-180): CiukiOS has no bounce buffering; every DMA address the layer
 * gives is the page's own bus address (doc 4.6). */
#ifndef CIUKI_CHROME9_SWIOTLB_H
#define CIUKI_CHROME9_SWIOTLB_H
#include <ciuki_chrome9_overlay.h>
static inline bool is_swiotlb_force_bounce(struct device *dev) { (void)dev; return false; }
static inline bool is_swiotlb_active(struct device *dev) { (void)dev; return false; }
/* include/linux/scatterlist.h (Linux 7.2) without CONFIG_NEED_SG_DMA_FLAGS. */
static inline bool sg_dma_is_swiotlb(struct scatterlist *sg) { (void)sg; return false; }
#endif
