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
static unsigned
NXC_yOffs(NXC_ViaXvMCSurface * srf)
{
    return srf->offsets[0];
}

static unsigned
NXC_vOffs(NXC_ViaXvMCSurface * srf)
{
    return srf->offsets[0] + srf->yStride * srf->height;
}

static unsigned
NXC_uOffs(NXC_ViaXvMCSurface * srf)
{
    return srf->offsets[0] + (srf->yStride * srf->height) +
        (srf->yStride >> 1) * (srf->height >> 1);
}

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

static int
NXC_XvMCSetSubpicturePalette(NXC_Display * display, NXC_XvMCSubpicture * subpicture,
    unsigned char *palette)
{
    NXC_ViaXvMCSubPicture *pViaSubPic;
    NXC_ViaXvMCContext *pViaXvMC;
    volatile ViaXvMCSAreaPriv *sAPriv;
    unsigned i;
    CARD32 tmp;

    if ((subpicture == NULL) || (display == NULL)) {
        return BadValue;
    }
    if (subpicture->privData == NULL) {
        return (NXC_error_base + XvMCBadSubpicture);
    }
    pViaSubPic = (NXC_ViaXvMCSubPicture *) subpicture->privData;
    for (i = 0; i < VIA_SUBPIC_PALETTE_SIZE; ++i) {
        tmp = (CARD32)*palette++ << 8;
        tmp |= (CARD32)*palette++ << 16;
        tmp |= (CARD32)*palette++ << 24;
        tmp |= ((i & 0x0f) << 4) | 0x07;
        pViaSubPic->palette[i] = tmp;
    }

    pViaXvMC = pViaSubPic->privContext;
    NXC_ppthread_mutex_lock(&pViaXvMC->ctxMutex);
    sAPriv = NXC_SAREAPTR(pViaXvMC);
    NXC_hwlLock(pViaXvMC->xl, 1);
    NXC_setLowLevelLocking(pViaXvMC->xl, 0);

    /*
     * If the subpicture is displaying, Immeadiately update it with the
     * new palette.
     */

    if (sAPriv->XvMCSubPicOn[pViaXvMC->xvMCPort] ==
        (pViaSubPic->srfNo | VIA_XVMC_VALID)) {
        NXC_viaVideoSubPictureLocked(pViaXvMC->xl, pViaSubPic);
    }
    NXC_flushPCIXvMCLowLevel(pViaXvMC->xl);
    NXC_setLowLevelLocking(pViaXvMC->xl, 1);
    NXC_hwlUnlock(pViaXvMC->xl, 1);
    NXC_ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
    return Success;
}

static int
NXC_XvMCSyncSurface(NXC_Display * display, NXC_XvMCSurface * surface)
{
    NXC_ViaXvMCSurface *pViaSurface;
    NXC_ViaXvMCContext *pViaXvMC;
    unsigned i;

    if ((display == NULL) || (surface == NULL)) {
        return BadValue;
    }
    if (surface->privData == NULL) {
        return (NXC_error_base + XvMCBadSurface);
    }

    pViaSurface = (NXC_ViaXvMCSurface *) surface->privData;
    pViaXvMC = pViaSurface->privContext;

    if (pViaXvMC == NULL) {
        return (NXC_error_base + XvMCBadSurface);
    }

    NXC_ppthread_mutex_lock(&pViaXvMC->ctxMutex);

    if (pViaSurface->needsSync) {
        CARD32 timeStamp = pViaSurface->timeStamp;
        int syncMode = pViaSurface->syncMode;

        if (pViaXvMC->useAGP) {

            syncMode = (pViaSurface->syncMode == LL_MODE_2D ||
                pViaSurface->timeStamp < pViaXvMC->timeStamp) ?
                LL_MODE_2D : LL_MODE_DECODER_IDLE;
            if (pViaSurface->syncMode != LL_MODE_2D)
                timeStamp = pViaXvMC->timeStamp;

        } else if (syncMode != LL_MODE_2D &&
            pViaXvMC->rendSurf[0] != (pViaSurface->srfNo | VIA_XVMC_VALID)) {

            pViaSurface->needsSync = 0;
            NXC_ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
            return Success;
        }

        if (NXC_syncXvMCLowLevel(pViaXvMC->xl, syncMode, 1,
                pViaSurface->timeStamp)) {
            NXC_ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
            return BadValue;
        }
        pViaSurface->needsSync = 0;
    }

    if (pViaXvMC->rendSurf[0] == (pViaSurface->srfNo | VIA_XVMC_VALID)) {
        pViaSurface->needsSync = 0;
        for (i = 0; i < VIA_MAX_RENDSURF; ++i) {
            pViaXvMC->rendSurf[i] = 0;
        }
    }

    NXC_ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
    return Success;
}

static int
NXC_XvMCBlendSubpicture(NXC_Display * display,
    NXC_XvMCSurface * target_surface,
    NXC_XvMCSubpicture * subpicture,
    int subx,
    int suby,
    unsigned subw,
    unsigned subh,
    int surfx, int surfy, unsigned surfw, unsigned surfh)
{
    NXC_ViaXvMCSurface *pViaSurface;
    NXC_ViaXvMCSubPicture *pViaSubPic;

    if ((display == NULL) || target_surface == NULL) {
        return BadValue;
    }

    if (subx || suby || surfx || surfy || (subw != surfw) || (subh != surfh)) {
        xf86Msg(X_WARNING, "ViaXvMC: Only completely overlapping subpicture "
            "supported.\n");
        return BadValue;
    }

    if (NULL == (pViaSurface = target_surface->privData)) {
        return (NXC_error_base + XvMCBadSurface);
    }

    if (subpicture) {

        if (NULL == (pViaSubPic = subpicture->privData)) {
            return (NXC_error_base + XvMCBadSubpicture);
        }

        pViaSurface->privSubPic = pViaSubPic;
    } else {
        pViaSurface->privSubPic = NULL;
    }
    return Success;
}

static int
NXC_XvMCBlendSubpicture2(NXC_Display * display,
    NXC_XvMCSurface * source_surface,
    NXC_XvMCSurface * target_surface,
    NXC_XvMCSubpicture * subpicture,
    int subx,
    int suby,
    unsigned subw,
    unsigned subh,
    int surfx, int surfy, unsigned surfw, unsigned surfh)
{
    NXC_ViaXvMCSurface *pViaSurface, *pViaSSurface;
    NXC_ViaXvMCSubPicture *pViaSubPic;
    NXC_ViaXvMCContext *pViaXvMC;

    unsigned width, height;

    if ((display == NULL) || target_surface == NULL || source_surface == NULL) {
        return BadValue;
    }

    if (subx || suby || surfx || surfy || (subw != surfw) || (subh != surfh)) {
        xf86Msg(X_WARNING, "ViaXvMC: Only completely overlapping subpicture "
            "supported.\n");
        return BadMatch;
    }

    if (NULL == (pViaSurface = target_surface->privData)) {
        return (NXC_error_base + XvMCBadSurface);
    }

    if (NULL == (pViaSSurface = source_surface->privData)) {
        return (NXC_error_base + XvMCBadSurface);
    }
    pViaXvMC = pViaSurface->privContext;
    width = pViaSSurface->width;
    height = pViaSSurface->height;
    if (width != pViaSurface->width || height != pViaSurface->height) {
        return BadMatch;
    }

    if (NXC_XvMCSyncSurface(display, source_surface)) {
        return BadValue;
    }

    NXC_ppthread_mutex_lock(&pViaXvMC->ctxMutex);
    NXC_viaBlit(pViaXvMC->xl, 8, NXC_yOffs(pViaSSurface), pViaSSurface->yStride,
        NXC_yOffs(pViaSurface), pViaSurface->yStride,
        width, height, 1, 1, VIABLIT_COPY, 0);
    NXC_flushPCIXvMCLowLevel(pViaXvMC->xl);
    if (pViaXvMC->chipId != PCI_CHIP_VT3259) {

        /*
         * YV12 Chroma blit.
         */

        NXC_viaBlit(pViaXvMC->xl, 8, NXC_uOffs(pViaSSurface),
            pViaSSurface->yStride >> 1, NXC_uOffs(pViaSurface),
            pViaSurface->yStride >> 1, width >> 1, height >> 1, 1, 1,
            VIABLIT_COPY, 0);
        NXC_flushPCIXvMCLowLevel(pViaXvMC->xl);
        NXC_viaBlit(pViaXvMC->xl, 8, NXC_vOffs(pViaSSurface),
            pViaSSurface->yStride >> 1, NXC_vOffs(pViaSurface),
            pViaSurface->yStride >> 1, width >> 1, height >> 1, 1, 1,
            VIABLIT_COPY, 0);
    } else {

        /*
         * NV12 Chroma blit.
         */

        NXC_viaBlit(pViaXvMC->xl, 8, NXC_vOffs(pViaSSurface), pViaSSurface->yStride,
            NXC_vOffs(pViaSurface), pViaSurface->yStride,
            width, height >> 1, 1, 1, VIABLIT_COPY, 0);
    }
    pViaSurface->needsSync = 1;
    pViaSurface->syncMode = LL_MODE_2D;
    pViaSurface->timeStamp = NXC_viaDMATimeStampLowLevel(pViaXvMC->xl);
    if (NXC_flushXvMCLowLevel(pViaXvMC->xl)) {
        NXC_ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
        return BadValue;
    }
    if (subpicture) {

        if (NULL == (pViaSubPic = subpicture->privData)) {
            NXC_ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
            return (NXC_error_base + XvMCBadSubpicture);
        }

        pViaSurface->privSubPic = pViaSubPic;
    } else {
        pViaSurface->privSubPic = NULL;
    }
    NXC_ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
    return Success;
}

static int
NXC_XvMCSyncSubpicture(NXC_Display * display, NXC_XvMCSubpicture * subpicture)
{
    NXC_ViaXvMCSubPicture *pViaSubPic;
    NXC_ViaXvMCContext *pViaXvMC;
    int retVal = 0;

    if ((display == NULL) || subpicture == NULL) {
        return BadValue;
    }
    if (NULL == (pViaSubPic = subpicture->privData)) {
        return (NXC_error_base + XvMCBadSubpicture);
    }

    pViaXvMC = pViaSubPic->privContext;
    NXC_ppthread_mutex_lock(&pViaXvMC->ctxMutex);
    if (pViaSubPic->needsSync) {
        if (NXC_syncXvMCLowLevel(pViaXvMC->xl, LL_MODE_2D,
                0, pViaSubPic->timeStamp)) {
            retVal = BadValue;
        }
        pViaSubPic->needsSync = 0;
    }
    NXC_ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
    return retVal;
}

static int
NXC_XvMCFlushSubpicture(NXC_Display * display, NXC_XvMCSubpicture * subpicture)
{
    NXC_ViaXvMCSubPicture *pViaSubPic;

    if ((display == NULL) || subpicture == NULL) {
        return BadValue;
    }
    if (NULL == (pViaSubPic = subpicture->privData)) {
        return (NXC_error_base + XvMCBadSubpicture);
    }

    return Success;
}

static int
NXC_XvMCGetSubpictureStatus(NXC_Display * display, NXC_XvMCSubpicture * subpic, int *stat)
{
    NXC_ViaXvMCSubPicture *pViaSubPic;
    NXC_ViaXvMCContext *pViaXvMC;
    volatile ViaXvMCSAreaPriv *sAPriv;

    if ((display == NULL) || subpic == NULL) {
        return BadValue;
    }
    if (NULL == (pViaSubPic = subpic->privData)) {
        return (NXC_error_base + XvMCBadSubpicture);
    }
    if (stat) {
        *stat = 0;
        pViaXvMC = pViaSubPic->privContext;
        sAPriv = NXC_SAREAPTR(pViaXvMC);
        if (sAPriv->XvMCSubPicOn[pViaXvMC->xvMCPort] ==
            (pViaSubPic->srfNo | VIA_XVMC_VALID))
            *stat |= XVMC_DISPLAYING;
    }
    return Success;
}

static int
NXC_XvMCGetSurfaceStatus(NXC_Display * display, NXC_XvMCSurface * surface, int *stat)
{
    NXC_ViaXvMCSurface *pViaSurface;
    NXC_ViaXvMCContext *pViaXvMC;
    volatile ViaXvMCSAreaPriv *sAPriv;
    unsigned i;
    int ret = 0;

    if ((display == NULL) || surface == NULL) {
        return BadValue;
    }
    if (NULL == (pViaSurface = surface->privData)) {
        return (NXC_error_base + XvMCBadSurface);
    }
    if (stat) {
        *stat = 0;
        pViaXvMC = pViaSurface->privContext;
        NXC_ppthread_mutex_lock(&pViaXvMC->ctxMutex);
        sAPriv = NXC_SAREAPTR(pViaXvMC);
        if (sAPriv->XvMCDisplaying[pViaXvMC->xvMCPort]
            == (pViaSurface->srfNo | VIA_XVMC_VALID))
            *stat |= XVMC_DISPLAYING;
        for (i = 0; i < VIA_MAX_RENDSURF; ++i) {
            if (pViaXvMC->rendSurf[i] ==
                (pViaSurface->srfNo | VIA_XVMC_VALID)) {
                *stat |= XVMC_RENDERING;
                break;
            }
        }
        NXC_ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
    }
    return ret;
}
