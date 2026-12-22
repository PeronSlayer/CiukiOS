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
/* Whole 0.6.0 client definitions; native transport only. */
static unsigned
NXF_yOffs(NXF_ViaXvMCSurface * srf)
{
    return srf->offsets[0];
}

static unsigned
NXF_vOffs(NXF_ViaXvMCSurface * srf)
{
    return srf->offsets[0] + srf->yStride * srf->height;
}

static unsigned
NXF_uOffs(NXF_ViaXvMCSurface * srf)
{
    return srf->offsets[0] + (srf->yStride * srf->height) +
        (srf->yStride >> 1) * (srf->height >> 1);
}

static int
NXF_XvMCBeginSurface(NXF_Display * display,
    NXF_XvMCContext * context,
    NXF_XvMCSurface * target_surface,
    NXF_XvMCSurface * past_surface,
    NXF_XvMCSurface * future_surface, const XvMCMpegControl * control)
{
    NXF_ViaXvMCSurface *targS, *futS, *pastS;
    NXF_ViaXvMCContext *pViaXvMC;
    int hadDecoderLast;
    CARD32 timeStamp;

    if ((display == NULL) || (context == NULL) || (target_surface == NULL)) {
        return BadValue;
    }

    pViaXvMC = context->privData;

    NXF_ppthread_mutex_lock(&pViaXvMC->ctxMutex);
    if (NXF_grabDecoder(pViaXvMC, &hadDecoderLast)) {
        NXF_ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
        return BadAlloc;
    }
    pViaXvMC->haveDecoder = 1;

    /*
     * We need to wait for decoder idle at next flush, since hardware doesn't queue 
     * beginsurface requests until the decoder is idle. This is  
     * done by waiting on the last previous timestamp, or if there was another context
     * having the decoder before us, by emitting a new one.
     */

    if (pViaXvMC->useAGP) {
        if (!hadDecoderLast || pViaXvMC->timeStamp == 0) {
            timeStamp = NXF_viaDMATimeStampLowLevel(pViaXvMC->xl);
            if (NXF_flushXvMCLowLevel(pViaXvMC->xl)) {
                NXF_releaseDecoder(pViaXvMC, 0);
                NXF_ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
                return BadAlloc;
            }
            pViaXvMC->timeStamp = timeStamp;
        } else {
            timeStamp = pViaXvMC->timeStamp;
        }
        NXF_setAGPSyncLowLevel(pViaXvMC->xl, 1, timeStamp);
    }

    if (!hadDecoderLast || !pViaXvMC->decoderOn) {
        pViaXvMC->intraLoaded = 0;
        pViaXvMC->nonIntraLoaded = 0;
    }

    NXF_viaMpegReset(pViaXvMC->xl);

    targS = (NXF_ViaXvMCSurface *) target_surface->privData;
    futS = NULL;
    pastS = NULL;

    pViaXvMC->rendSurf[0] = targS->srfNo | VIA_XVMC_VALID;
    if (future_surface) {
        futS = (NXF_ViaXvMCSurface *) future_surface->privData;
        futS->needsSync = 0;
    }
    if (past_surface) {
        pastS = (NXF_ViaXvMCSurface *) past_surface->privData;
        pastS->needsSync = 0;
    }

    targS->progressiveSequence = (control->flags & XVMC_PROGRESSIVE_SEQUENCE);
    targS->topFieldFirst = (control->flags & XVMC_TOP_FIELD_FIRST);
    targS->privSubPic = NULL;

    NXF_viaMpegSetSurfaceStride(pViaXvMC->xl, pViaXvMC);

    NXF_viaMpegSetFB(pViaXvMC->xl, 0, NXF_yOffs(targS), NXF_uOffs(targS), NXF_vOffs(targS));
    if (past_surface) {
        NXF_viaMpegSetFB(pViaXvMC->xl, 1, NXF_yOffs(pastS), NXF_uOffs(pastS),
            NXF_vOffs(pastS));
    } else {
        NXF_viaMpegSetFB(pViaXvMC->xl, 1, NXF_yOffs(targS), NXF_uOffs(targS), NXF_vOffs(targS));
    }

    if (future_surface) {
        NXF_viaMpegSetFB(pViaXvMC->xl, 2, NXF_yOffs(futS), NXF_uOffs(futS), NXF_vOffs(futS));
    } else {
        NXF_viaMpegSetFB(pViaXvMC->xl, 2, NXF_yOffs(targS), NXF_uOffs(targS), NXF_vOffs(targS));
    }

    NXF_viaMpegBeginPicture(pViaXvMC->xl, pViaXvMC, context->width,
        context->height, control);
    NXF_flushPCIXvMCLowLevel(pViaXvMC->xl);
    targS->needsSync = 1;
    targS->syncMode = LL_MODE_DECODER_IDLE;
    pViaXvMC->decoderOn = 1;
    NXF_ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
    return Success;
}

static int
NXF_XvMCPutSlice(NXF_Display * display, NXF_XvMCContext * context, char *slice,
    int nBytes)
{
    NXF_ViaXvMCContext *pViaXvMC;

    if ((display == NULL) || (context == NULL)) {
        return BadValue;
    }
    if (NULL == (pViaXvMC = context->privData)) {
        return (NXF_error_base + XvMCBadContext);
    }
    NXF_ppthread_mutex_lock(&pViaXvMC->ctxMutex);

    if (!pViaXvMC->haveDecoder) {
        xf86Msg(X_WARNING, "NXF_XvMCPutSlice: This context does not own decoder!\n");
        NXF_ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
        return BadAlloc;
    }

    NXF_viaMpegWriteSlice(pViaXvMC->xl, (CARD8 *) slice, nBytes, 0);
    NXF_flushPCIXvMCLowLevel(pViaXvMC->xl);
    NXF_ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
    return Success;
}

static int
NXF_XvMCPutSlice2(NXF_Display * display, NXF_XvMCContext * context, char *slice,
    int nBytes, int sliceCode)
{
    NXF_ViaXvMCContext *pViaXvMC;
    CARD32 sCode = 0x00010000 | ((CARD32)sliceCode & 0xFF) << 24;

    if ((display == NULL) || (context == NULL)) {
        return BadValue;
    }
    if (NULL == (pViaXvMC = context->privData)) {
        return (NXF_error_base + XvMCBadContext);
    }
    NXF_ppthread_mutex_lock(&pViaXvMC->ctxMutex);
    if (!pViaXvMC->haveDecoder) {
        xf86Msg(X_WARNING, "NXF_XvMCPutSlice: This context does not own decoder!\n");
        NXF_ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
        return BadAlloc;
    }

    NXF_viaMpegWriteSlice(pViaXvMC->xl, (CARD8 *) slice, nBytes, sCode);

    NXF_flushPCIXvMCLowLevel(pViaXvMC->xl);
    NXF_ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
    return Success;
}

static int
NXF_XvMCFlushSurface(NXF_Display * display, NXF_XvMCSurface * surface)
{
    NXF_ViaXvMCSurface *pViaSurface;
    NXF_ViaXvMCContext *pViaXvMC;
    NXF_Status ret;

    if ((display == NULL) || surface == NULL) {
        return BadValue;
    }
    if (NULL == (pViaSurface = surface->privData)) {
        return (NXF_error_base + XvMCBadSurface);
    }

    pViaXvMC = pViaSurface->privContext;
    NXF_ppthread_mutex_lock(&pViaXvMC->ctxMutex);
    if (pViaSurface->needsSync)
        pViaSurface->timeStamp = pViaXvMC->timeStamp =
            NXF_viaDMATimeStampLowLevel(pViaXvMC->xl);
    ret = (NXF_flushXvMCLowLevel(pViaXvMC->xl)) ? BadValue : Success;
    if (pViaXvMC->rendSurf[0] == (pViaSurface->srfNo | VIA_XVMC_VALID)) {
        NXF_hwlLock(pViaXvMC->xl, 0);
        pViaXvMC->haveDecoder = 0;
        NXF_releaseDecoder(pViaXvMC, 0);
        NXF_hwlUnlock(pViaXvMC->xl, 0);
    }
    NXF_ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
    return ret;
}

static int
NXF_XvMCSyncSurface(NXF_Display * display, NXF_XvMCSurface * surface)
{
    NXF_ViaXvMCSurface *pViaSurface;
    NXF_ViaXvMCContext *pViaXvMC;
    unsigned i;

    if ((display == NULL) || (surface == NULL)) {
        return BadValue;
    }
    if (surface->privData == NULL) {
        return (NXF_error_base + XvMCBadSurface);
    }

    pViaSurface = (NXF_ViaXvMCSurface *) surface->privData;
    pViaXvMC = pViaSurface->privContext;

    if (pViaXvMC == NULL) {
        return (NXF_error_base + XvMCBadSurface);
    }

    NXF_ppthread_mutex_lock(&pViaXvMC->ctxMutex);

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
            NXF_ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
            return Success;
        }

        if (NXF_syncXvMCLowLevel(pViaXvMC->xl, syncMode, 1,
                pViaSurface->timeStamp)) {
            NXF_ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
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

    NXF_ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
    return Success;
}
