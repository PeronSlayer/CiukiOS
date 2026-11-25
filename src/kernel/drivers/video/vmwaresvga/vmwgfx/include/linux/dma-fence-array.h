/* SPDX-License-Identifier: GPL-2.0-only
 * vmwgfx_fence.h includes Linux v6.1.100 dma-fence-array.h; none of the
 * port's units creates a fence array (drivers/dma-buf/dma-fence-array.c is
 * not compiled), so only the base fence header is needed. */
#include <linux/dma-fence.h>
