/* Synchronous native pixmap acceleration. Private server API.
 * SPDX-License-Identifier: MIT */
#ifndef XDDX_ACCEL_H
#define XDDX_ACCEL_H
#include "xddx.h"
int xddx_exa_copy_pixmaps(PixmapPtr, PixmapPtr, int, int, int, int, int, int, int, uint32_t);
/* exaCopyNtoN: destination boxes in miCopyRegion order, source = box + (dx, dy). */
int xddx_exa_copy_boxes(PixmapPtr src, PixmapPtr dst, const BoxRec *, int, int dx, int dy,
                        Bool reverse, Bool upsidedown, int alu, uint32_t mask);
int xddx_exa_composite(int, PicturePtr, PicturePtr, PicturePtr,
                       int, int, int, int, int, int, int, int);
int xddx_exa_prepare_cpu(PixmapPtr, int, void **saved);
void xddx_exa_finish_cpu(PixmapPtr, int, void *saved);
int xddx_exa_sync_pixmap(PixmapPtr);
#endif
