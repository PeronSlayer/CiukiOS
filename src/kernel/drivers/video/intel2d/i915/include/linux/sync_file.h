/* SPDX-License-Identifier: GPL-2.0-only
 * fx-i915 round 4: linux/sync_file.h on the family overlay
 * (ciuki_i915_overlay.h). It includes the fence headers, as upstream, and
 * declares the record execbuffer names (include/linux/sync_file.h 23-47,
 * v6.1.100); no sync_file is ever created: out-fences are refused before
 * one would be (excluded.c sync_file_create, overlay get_unused_fd_flags). */
#ifndef CIUKI_I915_SYNC_FILE_H
#define CIUKI_I915_SYNC_FILE_H
#include <ciuki_i915_overlay.h>
#include <linux/dma-fence.h>
#include <linux/dma-fence-array.h>
struct sync_file { struct file *file; char user_name[32]; struct list_head sync_file_list; wait_queue_head_t wq;
                   unsigned long flags; struct dma_fence *fence; struct dma_fence_cb cb; };
#endif
