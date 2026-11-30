/* xddx_render_oracle.c's plain interface. SPDX-License-Identifier: MIT */
#ifndef XDDX_RENDER_ORACLE_H
#define XDDX_RENDER_ORACLE_H
#include <stdint.h>
struct oracle_image {
    uint32_t format; int w, h; void *bits; int stride;
    const int32_t *transform; int filter; int repeat; int component_alpha;
    int is_solid; uint32_t solid;
};
int oracle_composite(int op, const struct oracle_image *s, const struct oracle_image *m, const struct oracle_image *d,
                     int xs, int ys, int xm, int ym, int xd, int yd, int w, int h);
#endif
