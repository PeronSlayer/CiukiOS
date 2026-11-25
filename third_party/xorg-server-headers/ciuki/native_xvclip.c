/*
 * XFree86 Xv DDX written by Mark Vojkovich (markv@valinux.com)
 */
/*
 * Copyright (c) 1998-2003 by The XFree86 Project, Inc.
 *
 * Permission is hereby granted, free of charge, to any person obtaining a
 * copy of this software and associated documentation files (the "Software"),
 * to deal in the Software without restriction, including without limitation
 * the rights to use, copy, modify, merge, publish, distribute, sublicense,
 * and/or sell copies of the Software, and to permit persons to whom the
 * Software is furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL
 * THE COPYRIGHT HOLDER(S) OR AUTHOR(S) BE LIABLE FOR ANY CLAIM, DAMAGES OR
 * OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE,
 * ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR
 * OTHER DEALINGS IN THE SOFTWARE.
 *
 * Except as contained in this notice, the name of the copyright holder(s)
 * and author(s) shall not be used in advertising or otherwise to promote
 * the sale, use or other dealings in this Software without prior written
 * authorization from the copyright holder(s) and author(s).
 */


#include "xddx_regions.h"
Bool
xf86XVClipVideoHelper(
    BoxPtr dst,
    INT32 *xa,
    INT32 *xb,
    INT32 *ya,
    INT32 *yb,
    RegionPtr reg,
    INT32 width,
    INT32 height
){
    if (!dst || !xa || !xb || !ya || !yb || !reg || REGION_NIL(reg) || REGION_NAR(reg) ||
        width <= 0 || height <= 0 || width > 32767 || height > 32767 ||
        dst->x1 >= dst->x2 || dst->y1 >= dst->y2 ||
        dst->x2 <= reg->extents.x1 || dst->x1 >= reg->extents.x2 ||
        dst->y2 <= reg->extents.y1 || dst->y1 >= reg->extents.y2 ||
        *xa < -32767 || *ya < -32767 || *xb > 32767 || *yb > 32767 ||
        *xb <= 0 || *yb <= 0 || *xa >= width || *ya >= height ||
        *xb <= *xa || *yb <= *ya ||
        (int64_t)*xb - *xa > 32767 || (int64_t)*yb - *ya > 32767) return FALSE;
    double xsw, xdw, ysw, ydw;
    double delta;
    BoxPtr extents = REGION_EXTENTS(DummyScreen, reg);
    int diff;

    xsw = (*xb - *xa) * 65536;
    xdw = dst->x2 - dst->x1;
    ysw = (*yb - *ya) * 65536;
    ydw = dst->y2 - dst->y1;

    *xa *= 65536; *xb *= 65536;
    *ya *= 65536; *yb *= 65536;

    diff = extents->x1 - dst->x1;
    if (diff > 0) {
	dst->x1 = extents->x1;
	*xa += (diff * xsw) / xdw;
    }
    diff = dst->x2 - extents->x2;
    if (diff > 0) {
	dst->x2 = extents->x2;
	*xb -= (diff * xsw) / xdw;
    }
    diff = extents->y1 - dst->y1;
    if (diff > 0) {
	dst->y1 = extents->y1;
	*ya += (diff * ysw) / ydw;
    }
    diff = dst->y2 - extents->y2;
    if (diff > 0) {
	dst->y2 = extents->y2;
	*yb -= (diff * ysw) / ydw;
    }

    if (*xa < 0) {
	diff = (((-*xa) * xdw) + xsw - 1) / xsw;
	dst->x1 += diff;
	*xa += (diff * xsw) / xdw;
    }
    delta = (double)*xb - (double)width * 65536;
    if (delta > 0) {
	diff = ((delta * xdw) + xsw - 1) / xsw;
	dst->x2 -= diff;
	*xb -= (diff * xsw) / xdw;
    }
    if (*xa >= *xb) return FALSE;

    if (*ya < 0) {
	diff = (((-*ya) * ydw) + ysw - 1) / ysw;
	dst->y1 += diff;
	*ya += (diff * ysw) / ydw;
    }
    delta = (double)*yb - (double)height * 65536;
    if (delta > 0) {
	diff = ((delta * ydw) + ysw - 1) / ysw;
	dst->y2 -= diff;
	*yb -= (diff * ysw) / ydw;
    }
    if (*ya >= *yb) return FALSE;

    if ((dst->x1 > extents->x1) || (dst->x2 < extents->x2) ||
	(dst->y1 > extents->y1) || (dst->y2 < extents->y2))
    {
	RegionRec clipReg;
	REGION_INIT(DummyScreen, &clipReg, dst, 1);
	if (!REGION_INTERSECT(DummyScreen, reg, reg, &clipReg)) {
            REGION_UNINIT(DummyScreen, &clipReg); return FALSE;
        }
	REGION_UNINIT(DummyScreen, &clipReg);
    }
    return REGION_NOTEMPTY(DummyScreen, reg);
}
