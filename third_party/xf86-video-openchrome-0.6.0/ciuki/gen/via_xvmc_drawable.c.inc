/*****************************************************************************
 * driDrawable.h: Lean Version of DRI utilities.
 *
 * Copyright (c) 2005 Thomas Hellstrom. All rights reserved.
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
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHOR(S) OR COPYRIGHT HOLDER(S) BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
 * FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
 * DEALINGS IN THE SOFTWARE.
 */

#ifndef _DRIDRAWABLE_H
#define _DRIDRAWABLE_H

typedef struct NXD__drawableInfo
{
    drm_drawable_t drmDraw;
    unsigned stamp;
    unsigned index;
    drm_clip_rect_t *clipFront;
    drm_clip_rect_t *clipBack;
    int x;
    int y;
    int w;
    int h;
    int backX;
    int backY;
    int numClipFront;
    int numClipBack;
    Bool touched;
} NXD_drawableInfo;

/*
 * Get updated info about the drawable "draw". The NXD_drawableInfo record returned is malloced
 * and administrated internally. Never free it unless you know exactly what you are doing.
 * The drm hash table "drawHash" needs to be initialized externally.
 */

extern int
NXD_getDRIDrawableInfoLocked(void *drawHash, NXD_Display * display, int screen,
    NXD_Drawable draw, unsigned lockFlags, int drmFD, drm_context_t drmContext,
    drmAddress sarea, Bool updateInfo, NXD_drawableInfo ** info,
    unsigned long infoSize);

/*
 * Free all resources created by the above function. Typically done on exit.
 */

extern void NXD_driDestroyHashContents(void *drawHash);

#endif

/*****************************************************************************
 * driDrawable.c: Lean Version of DRI utilities.
 *
 * Copyright (c) 2005 Thomas Hellstrom. All rights reserved.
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
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHOR(S) OR COPYRIGHT HOLDER(S) BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
 * FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
 * DEALINGS IN THE SOFTWARE.
 */


static unsigned
NXD_drawStamp(volatile drm_sarea_t * pSarea, int index)
{
    return index >= 0 && index < SAREA_MAX_DRAWABLES ? pSarea->drawableTable[index].stamp : 0;
}

int
NXD_getDRIDrawableInfoLocked(void *drawHash, NXD_Display * display, int screen,
    NXD_Drawable draw, unsigned lockFlags, int drmFD, drm_context_t drmContext,
    drmAddress sarea, Bool updateInfo, NXD_drawableInfo ** info,
    unsigned long infoSize)
{
    NXD_drawableInfo *drawInfo;
    void *res;
    drm_drawable_t drmDraw = 0;
    volatile drm_sarea_t *pSarea = (drm_sarea_t *) sarea;
    drm_clip_rect_t *clipFront, *clipBack;

    int ret; unsigned attempts = 0;

    if (NXD_drmHashLookup(drawHash, (unsigned long)draw, &res)) {

        /*
         * The drawable is unknown to us. Create it and put it in the
         * hash table.
         */

        DRM_UNLOCK(drmFD, &pSarea->lock, drmContext);
        if (!NXD_uniDRICreateDrawable(display, screen, draw, &drmDraw)) {
            DRM_LOCK(drmFD, &pSarea->lock, drmContext, lockFlags);
            return 1;
        }
        DRM_LOCK(drmFD, &pSarea->lock, drmContext, lockFlags);

        drawInfo = (NXD_drawableInfo *) calloc(1, infoSize);
        if (!drawInfo) {
            NXD_uniDRIDestroyDrawable(display, screen, draw); return 1;
        }

        drawInfo->drmDraw = drmDraw;
        drawInfo->stamp = 0;
        drawInfo->clipFront = 0;
        drawInfo->clipBack = 0;

        if (NXD_drmHashInsert(drawHash, (unsigned long)draw, drawInfo)) {
            free(drawInfo); NXD_uniDRIDestroyDrawable(display, screen, draw); return 1;
        }

    } else {
        drawInfo = res;
    }

    drawInfo->touched = FALSE;
    if (drawInfo->index >= SAREA_MAX_DRAWABLES) return 1;
    while (!drawInfo->clipFront
        || drawInfo->stamp != NXD_drawStamp(pSarea, drawInfo->index)) {

        /*
         * The drawable has been touched since we last got info about it.
         * obtain new info from the X server.
         */

        if (++attempts > 50000 || !NXD_ready(display)) return 1;
        drawInfo->touched = TRUE;

        if (updateInfo || !drawInfo->clipFront) {
            DRM_UNLOCK(drmFD, &pSarea->lock, drmContext);

            ret = NXD_uniDRIGetDrawableInfo(display, screen, draw,
                &drawInfo->index, &drawInfo->stamp, &drawInfo->x,
                &drawInfo->y, &drawInfo->w, &drawInfo->h,
                &drawInfo->numClipFront, &clipFront,
                &drawInfo->backX, &drawInfo->backY,
                &drawInfo->numClipBack, &clipBack);

            DRM_LIGHT_LOCK(drmFD, &pSarea->lock, drmContext);

            /*
             * Error. Probably the drawable is destroyed. Return error and old values.
             */

            if (!ret) {
                if (drawInfo->clipFront && drawInfo->clipFront != (void *)~0UL) XFree(drawInfo->clipFront);
                if (drawInfo->clipBack) XFree(drawInfo->clipBack);
                free(drawInfo);
                drawInfo = NULL;
                NXD_drmHashDelete(drawHash, (unsigned long)draw);

                DRM_UNLOCK(drmFD, &pSarea->lock, drmContext);
                NXD_uniDRIDestroyDrawable(display, screen, draw);
                DRM_LOCK(drmFD, &pSarea->lock, drmContext, lockFlags);

                return 1;
            }

            if (drawInfo->stamp != NXD_drawStamp(pSarea, drawInfo->index)) {

                /*
                 * The info is already outdated. Sigh. Have another go.
                 */

                XFree(clipFront);
                XFree(clipBack);
                continue;
            }

            if (drawInfo->clipFront && drawInfo->clipFront != (void *)~0UL)
                XFree(drawInfo->clipFront);
            drawInfo->clipFront = clipFront;
            if (drawInfo->clipBack)
                XFree(drawInfo->clipBack);
            drawInfo->clipBack = clipBack;
        } else {
            if (!drawInfo->clipFront)
                drawInfo->clipFront = (drm_clip_rect_t *) ~ 0UL;
            drawInfo->stamp = NXD_drawStamp(pSarea, drawInfo->index);
        }
    }
    if (!NXD_ready(display)) return 1;
    *info = drawInfo;
    return 0;
}

void
NXD_driDestroyHashContents(void *drawHash)
{
    unsigned long key;
    void *content;
    NXD_drawableInfo *drawInfo;

    if (NXD_drmHashFirst(drawHash, &key, &content) < 1)
        return;
    drawInfo = (NXD_drawableInfo *) content;
    if (drawInfo->clipBack)
        XFree(drawInfo->clipBack);
    if (drawInfo->clipFront && drawInfo->clipFront != (void *)~0UL)
        XFree(drawInfo->clipFront);
    free(drawInfo);
    while (NXD_drmHashNext(drawHash, &key, &content) == 1) {
        drawInfo = (NXD_drawableInfo *) content;
        if (drawInfo->clipBack)
            XFree(drawInfo->clipBack);
        if (drawInfo->clipFront && drawInfo->clipFront != (void *)~0UL)
            XFree(drawInfo->clipFront);
        free(drawInfo);
    }

    return;
}
