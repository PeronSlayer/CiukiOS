/* Native borrowed XVideo image requests. Private server API.
 * SPDX-License-Identifier: MIT */
#ifndef XDDX_XV_H
#define XDDX_XV_H
#include "xddx.h"
struct xddx_xv_image {
    unsigned adaptor, port;
    int format;
    const void *data;
    size_t bytes;
    int width, height;
    int src_x, src_y, src_w, src_h;
    int dst_x, dst_y, dst_w, dst_h;
};
int xddx_xv_put_image(PixmapPtr, const struct xddx_xv_image *, RegionPtr);
int xddx_xv_stop(ScreenPtr, unsigned adaptor, unsigned port);
int xddx_xv_set_attribute(ScreenPtr, unsigned adaptor, unsigned port, Atom, int32_t);
int xddx_xv_get_attribute(ScreenPtr, unsigned adaptor, unsigned port, Atom, int32_t *);
#endif
