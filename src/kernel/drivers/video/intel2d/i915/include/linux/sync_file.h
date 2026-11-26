/* SPDX-License-Identifier: GPL-2.0-only
 * fx-i915 round 4, round 6: linux/sync_file.h on the family overlay
 * (ciuki_i915_overlay.h). Round 6: struct sync_file, sync_file_create and
 * sync_file_get_fence are the layer's (ciuki_linuxdrm.h, fx-gpuplat round 6;
 * no sync_file is ever created: get_unused_fd_flags refuses first). This
 * header only keeps upstream's include list (include/linux/sync_file.h
 * 15-21, v6.1.100: the fence and fence-array headers), which the layer's
 * own redirect (linuxdrm/include/linux/sync_file.h) leaves out and
 * gem/i915_gem_execbuffer.c relies on (dma_fence_array_create, 3195). */
#ifndef CIUKI_I915_SYNC_FILE_H
#define CIUKI_I915_SYNC_FILE_H
#include <ciuki_i915_overlay.h>
#include <linux/dma-fence.h>
#include <linux/dma-fence-array.h>
#endif
