/*****************************************************************************
 * VIA Unichrome XvMC extension client lib.
 *
 * Copyright (c) 2004-2005 Thomas Hellström. All rights reserved.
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
/* Whole OpenChrome 0.6.0 client definitions, native bounds/lifetime only. */
static int
NXC_findOverlap(unsigned width, unsigned height,
    int *dstX, int *dstY,
    int *srcX, int *srcY, unsigned *areaW, unsigned *areaH)
{
    int w, h;
    unsigned mWidth, mHeight;

    w = *areaW;
    h = *areaH;

    if ((*dstX >= 0 && (unsigned)*dstX >= width) || (*dstY >= 0 && (unsigned)*dstY >= height))
        return 1;
    if (*dstX < 0) {
        w += *dstX;
        *srcX -= *dstX;
        *dstX = 0;
    }
    if (*dstY < 0) {
        h += *dstY;
        *srcY -= *dstY;
        *dstY = 0;
    }
    if ((w <= 0) || ((h <= 0)))
        return 1;
    mWidth = width - *dstX;
    mHeight = height - *dstY;
    *areaW = (w <= mWidth) ? w : mWidth;
    *areaH = (h <= mHeight) ? h : mHeight;
    return 0;
}

static int
NXC_XvMCClearSubpicture(NXC_Display * display,
    NXC_XvMCSubpicture * subpicture,
    int x,
    int y, unsigned width, unsigned height, unsigned int color)
{

    NXC_ViaXvMCContext *pViaXvMC;
    NXC_ViaXvMCSubPicture *pViaSubPic;
    int dummyX = 0, dummyY = 0;
    unsigned long bOffs;

    if ((subpicture == NULL) || (display == NULL)) {
        return BadValue;
    }
    if (subpicture->privData == NULL) {
        return (NXC_error_base + XvMCBadSubpicture);
    }
    pViaSubPic = (NXC_ViaXvMCSubPicture *) subpicture->privData;
    pViaXvMC = pViaSubPic->privContext;
    NXC_ppthread_mutex_lock(&pViaXvMC->ctxMutex);

    /* Clip clearing area so that it fits inside subpicture. */

    if (NXC_findOverlap(subpicture->width, subpicture->height, &x, &y,
            &dummyX, &dummyY, &width, &height)) {
        NXC_ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
        return Success;
    }

    bOffs = pViaSubPic->offset + y * pViaSubPic->stride + x;
    NXC_viaBlit(pViaXvMC->xl, 8, 0, pViaSubPic->stride, bOffs, pViaSubPic->stride,
        width, height, 1, 1, VIABLIT_FILL, color);
    pViaSubPic->needsSync = 1;
    pViaSubPic->timeStamp = NXC_viaDMATimeStampLowLevel(pViaXvMC->xl);
    if (NXC_flushXvMCLowLevel(pViaXvMC->xl)) {
        NXC_ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
        return BadValue;
    }
    NXC_ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
    return Success;
}

static int
NXC_XvMCCompositeSubpicture(NXC_Display * display,
    NXC_XvMCSubpicture * subpicture,
    NXC_XvImage * image,
    int srcx,
    int srcy,
    unsigned width, unsigned height, int dstx, int dsty)
{

    unsigned i;
    NXC_ViaXvMCContext *pViaXvMC;
    NXC_ViaXvMCSubPicture *pViaSubPic;
    CARD8 *dAddr, *sAddr;

    if ((subpicture == NULL) || (display == NULL) || (image == NULL)) {
        return BadValue;
    }
    if (NULL == (pViaSubPic = (NXC_ViaXvMCSubPicture *) subpicture->privData)) {
        return (NXC_error_base + XvMCBadSubpicture);
    }

    pViaXvMC = pViaSubPic->privContext;

    if (image->id != subpicture->xvimage_id)
        return BadMatch;

    NXC_ppthread_mutex_lock(&pViaXvMC->ctxMutex);

    /*
     * Clip copy area so that it fits inside subpicture and image.
     */

    if (NXC_findOverlap(subpicture->width, subpicture->height,
            &dstx, &dsty, &srcx, &srcy, &width, &height)) {
        NXC_ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
        return Success;
    }
    if (NXC_findOverlap(image->width, image->height,
            &srcx, &srcy, &dstx, &dsty, &width, &height)) {
        NXC_ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
        return Success;
    }

    if (pViaSubPic->needsSync) {
        if (NXC_syncXvMCLowLevel(pViaXvMC->xl, LL_MODE_2D, 0,
                pViaSubPic->timeStamp)) {
            NXC_ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
            return BadValue;
        }
        pViaSubPic->needsSync = 0;
    }

    for (i = 0; i < height; ++i) {
        dAddr = (((CARD8 *) pViaXvMC->fbAddress) +
            (pViaSubPic->offset + (dsty + i) * pViaSubPic->stride + dstx));
        sAddr = (((CARD8 *) image->data) +
            (image->offsets[0] + (srcy + i) * image->pitches[0] + srcx));
        memcpy(dAddr, sAddr, width);
    }

    NXC_ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
    return Success;
}
