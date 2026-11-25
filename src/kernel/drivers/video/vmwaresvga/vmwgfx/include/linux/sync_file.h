/* SPDX-License-Identifier: GPL-2.0-only
 * sync_file (Linux v6.1.100 include/linux/sync_file.h): declared for
 * vmwgfx_drv.h. Out-fences as file descriptors are an execbuf feature of a
 * later round; no sync_file is created in round 1. */
#ifndef CIUKI_VMW_SYNC_FILE_H
#define CIUKI_VMW_SYNC_FILE_H
#include <ciuki_vmwgfx_linux.h>
struct sync_file { struct file *file; struct dma_fence *fence; };
struct sync_file *sync_file_create(struct dma_fence *);
struct dma_fence *sync_file_get_fence(int);
#endif
