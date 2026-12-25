/* Private native front provider, retained by the display worker.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_RADEON2D_KMS_FRONT_H
#define CIUKI_RADEON2D_KMS_FRONT_H
#include <ciuki/fbdev_native.h>
#include "../radeon_kms/ddx_transport.h"
/* The lifecycle worker owns this record and the actual acquired BO/file,
 * module and binding until fbdev_native_withdraw succeeds. Never mutate it
 * during publication, release its BO early, or use an unretained descriptor. */
struct radeon_kms_native_front {
    int fd;
    struct radeon_kms_front bo;
    /* fx-r300 c23 (design 21.38): the CRTC's window of the front a smaller
     * mode on the same screen shows (its top-left width x height at the
     * front's pitch). 0: the whole front. */
    unsigned int view_width, view_height;
};
int radeon_kms_native_front_access(void *ctx, fbdev_native_map_fn map, void *map_ctx);
#endif
