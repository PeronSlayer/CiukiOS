/* SPDX-License-Identifier: MIT
 * Include the complete original unit once to reach its static primitive
 * emitter. build.py does not also compile s3v_tris.c. No replacement setup
 * arithmetic or software triangle is supplied here. */
#include "probe.h"
#include <errno.h>
#include <math.h>
#include <string.h>
#include "s3v_tris.c"

int gpuhist_s3v_triangle(unsigned width, unsigned height,
                         const struct gpuhist_vertex vertices[3],
                         uint32_t *words, unsigned capacity)
{
    if (!vertices || !words || capacity < 18 || !width || width > 1024 ||
        !height || height > 1024)
        return -EINVAL;
    for (unsigned i = 0; i < 3; ++i)
        if (!isfinite(vertices[i].x) || !isfinite(vertices[i].y) ||
            vertices[i].x < 0 || vertices[i].x >= width ||
            vertices[i].y < 0 || vertices[i].y >= height)
            return -EINVAL;
    GLcontext context;
    s3vContextRec driver;
    __DRIdrawablePrivate drawable;
    s3vVertex v[3];
    GLfloat matrix[16] = {1, 0, 0, 0, 0, 1, 0, 0,
                          0, 0, 1, 0, 0, 0, 0, 1};
    memset(&context, 0, sizeof(context));
    memset(&driver, 0, sizeof(driver));
    memset(&drawable, 0, sizeof(drawable));
    memset(v, 0, sizeof(v));
    context.Viewport._WindowMap.m = matrix;
    driver.glCtx = &context;
    driver.driDrawable = &drawable;
    driver.buf = words;
    driver._buf[0] = words;
    driver.bufSize = capacity > 19 ? 19 : (int)capacity;
    drawable.w = width;
    drawable.h = height;
    for (unsigned i = 0; i < 3; ++i) {
        v[i].v.x = vertices[i].x;
        v[i].v.y = vertices[i].y;
        v[i].v.w = 1;
        v[i].v.color.red = vertices[i].argb >> 16;
        v[i].v.color.green = vertices[i].argb >> 8;
        v[i].v.color.blue = vertices[i].argb;
        v[i].v.color.alpha = vertices[i].argb >> 24;
    }
    s3v_triangle(&driver, &v[0], &v[1], &v[2]);
    return driver.bufCount;
}
