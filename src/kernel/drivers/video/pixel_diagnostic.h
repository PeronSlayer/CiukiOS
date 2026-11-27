/* Raster oracles never decide device admission. The drawing domain cannot
 * wait for a log sink: the registry drains this counter outside presenter.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_VIDEO_PIXEL_DIAGNOSTIC_H
#define CIUKI_VIDEO_PIXEL_DIAGNOSTIC_H
#include <ciuki/ckm_export.h>
CKM_EXPORT extern void display_pixel_mismatch(void) __attribute__((weak));
static inline void video_pixel_mismatch(void)
{
    if (display_pixel_mismatch) display_pixel_mismatch();
}
#endif
