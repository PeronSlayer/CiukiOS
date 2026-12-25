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
/* Whole OpenChrome 0.6.0 definitions; checked native binding. */
#define NXC_setRegion(xx,yy,ww,hh,region) \
    do {                          \
        (region).x = (xx);        \
        (region).y = (yy);        \
        (region).w = (ww);        \
        (region).h = (hh);        \
    } while(0)

#define NXC_regionEqual(r1, r2)                         \
    ((r1).x == (r2).x &&                                \
     (r1).y == (r2).y &&                                \
     (r1).w == (r2).w &&                                \
     (r1).h == (r2).h)



static int
NXC_updateXVOverlay(NXC_Display * display, NXC_ViaXvMCContext * pViaXvMC,
    NXC_ViaXvMCSurface * pViaSurface, NXC_Drawable draw,
    short srcx, short srcy, unsigned short srcw,
    unsigned short srch, short destx, short desty,
    unsigned short destw, unsigned short desth)
{
    ViaXvMCCommandBuffer buf = {0};
    NXC_ViaXvMCSubPicture *pViaSubPic;
    int ret;

    if (!pViaXvMC->haveXv) {
        pViaXvMC->xvImage =
            NXC_XvCreateImage(display, pViaXvMC->port, FOURCC_XVMC,
            (char *)&buf, pViaSurface->width, pViaSurface->height);
        pViaXvMC->gc = NXC_XCreateGC(display, draw, 0, 0);
        if (!pViaXvMC->xvImage || !pViaXvMC->gc) return BadAlloc;
        pViaXvMC->haveXv = 1;
    }
    pViaXvMC->draw = draw;
    pViaXvMC->xvImage->data = (char *)&buf;

    buf.command = (pViaXvMC->attribChanged) ?
        VIA_XVMC_COMMAND_FDISPLAY : VIA_XVMC_COMMAND_DISPLAY;
    buf.ctxNo = pViaXvMC->ctxNo | VIA_XVMC_VALID;
    buf.srfNo = pViaSurface->srfNo | VIA_XVMC_VALID;
    pViaSubPic = pViaSurface->privSubPic;
    buf.subPicNo = (NULL == pViaSubPic) ? 0 : (pViaSubPic->srfNo | VIA_XVMC_VALID);
    buf.attrib = pViaXvMC->attrib;

    NXC_XLockDisplay(display);

    if ((ret = NXC_XvPutImage(display, pViaXvMC->port, draw, pViaXvMC->gc,
                pViaXvMC->xvImage, srcx, srcy, srcw, srch,
                destx, desty, destw, desth))) {
        NXC_XUnlockDisplay(display);
        return ret;
    }
    NXC_XSync(display, 0);
    NXC_XUnlockDisplay(display);
    pViaXvMC->attribChanged = 0;
    return Success;
}

static int
NXC_XvMCPutSurface(NXC_Display * display, NXC_XvMCSurface * surface, NXC_Drawable draw,
    short srcx, short srcy, unsigned short srcw,
    unsigned short srch, short destx, short desty,
    unsigned short destw, unsigned short desth, int flags)
{
    /*
     * This function contains some hairy locking logic. What we really want to
     * do is to flip the picture ASAP, to get a low latency and smooth playback.
     * However, if somebody else used the overlay since we used it last or if it is
     * our first time, we'll have to call X to update the overlay first. Otherwise
     * we'll do the overlay update once we've flipped. Since we release the hardware
     * lock when we call X, X needs to verify using the SAREA that nobody else flipped
     * in a picture between the lock release and the X server control. Similarly
     * when the overlay update returns, we have to make sure that we still own the
     * overlay.
     */

    NXC_ViaXvMCSurface *pViaSurface;
    NXC_ViaXvMCContext *pViaXvMC;
    NXC_ViaXvMCSubPicture *pViaSubPic;
    volatile ViaXvMCSAreaPriv *sAPriv;
    int ret;
    unsigned dispSurface, lastSurface;
    int overlayUpdated;
    NXC_drawableInfo *drawInfo;
    NXC_XvMCRegion sReg, dReg;
    Bool forceUpdate = FALSE;

    if ((display == NULL) || (surface == NULL)) {
        return BadValue;
    }
    if (NULL == (pViaSurface = surface->privData)) {
        return (NXC_error_base + XvMCBadSurface);
    }
    if (NULL == (pViaXvMC = pViaSurface->privContext)) {
        return (NXC_error_base + XvMCBadContext);
    }

    NXC_ppthread_mutex_lock(&pViaXvMC->ctxMutex);
    pViaSubPic = pViaSurface->privSubPic;
    sAPriv = NXC_SAREAPTR(pViaXvMC);

    NXC_setRegion(srcx, srcy, srcw, srch, sReg);
    NXC_setRegion(destx, desty, destw, desth, dReg);

    if ((!NXC_regionEqual(sReg, pViaXvMC->sRegion)) ||
        (!NXC_regionEqual(dReg, pViaXvMC->dRegion))) {

        /*
         * Force update of the video overlay to match the new format.
         */

        pViaXvMC->sRegion = sReg;
        pViaXvMC->dRegion = dReg;
        forceUpdate = TRUE;
    }

    NXC_hwlLock(pViaXvMC->xl, 1);

    if (NXC_getDRIDrawableInfoLocked(pViaXvMC->drawHash, display,
            pViaXvMC->screen, draw, 0, pViaXvMC->fd, pViaXvMC->drmcontext,
            pViaXvMC->sAreaAddress, FALSE, &drawInfo, sizeof(*drawInfo))) {

        NXC_hwlUnlock(pViaXvMC->xl, 1);
        NXC_ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
        return BadAccess;
    }

    NXC_setLowLevelLocking(pViaXvMC->xl, 0);

    /*
     * Put a surface ID in the SAREA to "authenticate" to the
     * X server.
     */

    dispSurface = sAPriv->XvMCDisplaying[pViaXvMC->xvMCPort];
    lastSurface = pViaXvMC->lastSrfDisplaying;
    sAPriv->XvMCDisplaying[pViaXvMC->xvMCPort] =
        pViaXvMC->lastSrfDisplaying = pViaSurface->srfNo | VIA_XVMC_VALID;
    overlayUpdated = 0;

    NXC_viaVideoSetSWFLipLocked(pViaXvMC->xl, NXC_yOffs(pViaSurface),
        NXC_uOffs(pViaSurface), NXC_vOffs(pViaSurface), pViaSurface->yStride,
        pViaSurface->yStride >> 1);

    while ((lastSurface != dispSurface) || forceUpdate) {

        forceUpdate = FALSE;
        NXC_flushPCIXvMCLowLevel(pViaXvMC->xl);
        NXC_setLowLevelLocking(pViaXvMC->xl, 1);
        NXC_hwlUnlock(pViaXvMC->xl, 1);

        /*
         * We weren't the last to display. Update the overlay before flipping.
         */

        ret =
            NXC_updateXVOverlay(display, pViaXvMC, pViaSurface, draw, srcx, srcy,
            srcw, srch, destx, desty, destw, desth);
        if (ret) {
            NXC_ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
            return ret;
        }

        NXC_hwlLock(pViaXvMC->xl, 1);

        if (NXC_getDRIDrawableInfoLocked(pViaXvMC->drawHash, display,
                pViaXvMC->screen, draw, 0, pViaXvMC->fd, pViaXvMC->drmcontext,
                pViaXvMC->sAreaAddress, FALSE, &drawInfo,
                sizeof(*drawInfo))) {

            NXC_hwlUnlock(pViaXvMC->xl, 1);
            NXC_ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
            return BadAccess;
        }

        NXC_setLowLevelLocking(pViaXvMC->xl, 0);
        lastSurface = pViaSurface->srfNo | VIA_XVMC_VALID;
        dispSurface = sAPriv->XvMCDisplaying[pViaXvMC->xvMCPort];
        overlayUpdated = 1;
    }

    /*
     * Subpictures
     */

    if (NULL != pViaSubPic) {
        if (sAPriv->XvMCSubPicOn[pViaXvMC->xvMCPort]
            != (pViaSubPic->srfNo | VIA_XVMC_VALID)) {
            sAPriv->XvMCSubPicOn[pViaXvMC->xvMCPort] =
                pViaSubPic->srfNo | VIA_XVMC_VALID;
            NXC_viaVideoSubPictureLocked(pViaXvMC->xl, pViaSubPic);
        }
    } else {
        if (sAPriv->XvMCSubPicOn[pViaXvMC->xvMCPort] & VIA_XVMC_VALID) {
            NXC_viaVideoSubPictureOffLocked(pViaXvMC->xl);
            sAPriv->XvMCSubPicOn[pViaXvMC->xvMCPort] &= ~VIA_XVMC_VALID;
        }
    }

    /*
     * Flip
     */

    NXC_viaVideoSWFlipLocked(pViaXvMC->xl, flags,
        pViaSurface->progressiveSequence);
    NXC_flushXvMCLowLevel(pViaXvMC->xl);

    NXC_setLowLevelLocking(pViaXvMC->xl, 1);
    NXC_hwlUnlock(pViaXvMC->xl, 1);

    if (overlayUpdated || !drawInfo->touched) {
        NXC_ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
        return Success;
    }

    /*
     * Update overlay
     */

    ret =
        NXC_updateXVOverlay(display, pViaXvMC, pViaSurface, draw, srcx, srcy,
        srcw, srch, destx, desty, destw, desth);
    NXC_ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
    return ret;

}

static int
NXC_XvMCHideSurface(NXC_Display * display, NXC_XvMCSurface * surface)
{

    NXC_ViaXvMCSurface *pViaSurface;
    NXC_ViaXvMCContext *pViaXvMC;
    NXC_ViaXvMCSubPicture *pViaSubPic;
    volatile ViaXvMCSAreaPriv *sAPriv;
    ViaXvMCCommandBuffer buf = {0};
    int ret;

    if ((display == NULL) || (surface == NULL)) {
        return BadValue;
    }
    if (NULL == (pViaSurface = surface->privData)) {
        return (NXC_error_base + XvMCBadSurface);
    }
    if (NULL == (pViaXvMC = pViaSurface->privContext)) {
        return (NXC_error_base + XvMCBadContext);
    }

    NXC_ppthread_mutex_lock(&pViaXvMC->ctxMutex);
    if (!pViaXvMC->haveXv) {
        NXC_ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
        return Success;
    }

    sAPriv = NXC_SAREAPTR(pViaXvMC);
    NXC_hwlLock(pViaXvMC->xl, 1);

    if (sAPriv->XvMCDisplaying[pViaXvMC->xvMCPort] !=
        (pViaSurface->srfNo | VIA_XVMC_VALID)) {
        NXC_hwlUnlock(pViaXvMC->xl, 1);
        NXC_ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
        return Success;
    }
    NXC_setLowLevelLocking(pViaXvMC->xl, 0);
    if (NULL != (pViaSubPic = pViaSurface->privSubPic)) {
        if (sAPriv->XvMCSubPicOn[pViaXvMC->xvMCPort] ==
            (pViaSubPic->srfNo | VIA_XVMC_VALID)) {
            sAPriv->XvMCSubPicOn[pViaXvMC->xvMCPort] &= ~VIA_XVMC_VALID;
            NXC_viaVideoSubPictureOffLocked(pViaXvMC->xl);
        }
    }
    NXC_flushPCIXvMCLowLevel(pViaXvMC->xl);
    NXC_setLowLevelLocking(pViaXvMC->xl, 1);
    NXC_hwlUnlock(pViaXvMC->xl, 1);

    buf.command = VIA_XVMC_COMMAND_UNDISPLAY;
    buf.ctxNo = pViaXvMC->ctxNo | VIA_XVMC_VALID;
    buf.srfNo = pViaSurface->srfNo | VIA_XVMC_VALID;
    pViaXvMC->xvImage->data = (char *)&buf;
    if ((ret = NXC_XvPutImage(display, pViaXvMC->port, pViaXvMC->draw,
                pViaXvMC->gc, pViaXvMC->xvImage, 0, 0, 1, 1, 0, 0, 1, 1))) {
        xf86Msg(X_WARNING, "NXC_XvMCPutSurface: Hiding overlay failed.\n");
        NXC_ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
        return ret;
    }
    NXC_ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
    return Success;
}

static NXC_XvAttribute *
NXC_XvMCQueryAttributes(NXC_Display * display, NXC_XvMCContext * context, int *number)
{
    NXC_ViaXvMCContext *pViaXvMC;
    NXC_XvAttribute *ret;
    unsigned long siz;

    *number = 0;
    if ((display == NULL) || (context == NULL)) {
        return NULL;
    }

    if (NULL == (pViaXvMC = context->privData)) {
        return NULL;
    }

    NXC_query_lock(&pViaXvMC->ctxMutex);
    if (NULL != (ret = (NXC_XvAttribute *)
            malloc(siz = VIA_NUM_XVMC_ATTRIBUTES * sizeof(NXC_XvAttribute)))) {
        memcpy(ret, pViaXvMC->attribDesc, siz);
        *number = VIA_NUM_XVMC_ATTRIBUTES;
    }
    NXC_query_unlock(&pViaXvMC->ctxMutex);

    return ret;
}

static int
NXC_XvMCSetAttribute(NXC_Display * display,
    NXC_XvMCContext * context, Atom attribute, int value)
{
    int found;
    unsigned i;
    NXC_ViaXvMCContext *pViaXvMC;
    ViaXvMCCommandBuffer buf = {0};

    if ((display == NULL) || (context == NULL)) {
        return (NXC_error_base + XvMCBadContext);
    }

    if (NULL == (pViaXvMC = context->privData)) {
        return (NXC_error_base + XvMCBadContext);
    }

    NXC_ppthread_mutex_lock(&pViaXvMC->ctxMutex);

    found = 0;
    for (i = 0; i < pViaXvMC->attrib.numAttr; ++i) {
        if (attribute == pViaXvMC->attrib.attributes[i].attribute) {
            if ((!(pViaXvMC->attribDesc[i].flags & XvSettable)) ||
                value < pViaXvMC->attribDesc[i].min_value ||
                value > pViaXvMC->attribDesc[i].max_value) {
                NXC_ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
                return BadValue;
            }
            pViaXvMC->attrib.attributes[i].value = value;
            found = 1;
            pViaXvMC->attribChanged = 1;
            break;
        }
    }
    if (!found) {
        NXC_ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
        return BadMatch;
    }
    if (pViaXvMC->haveXv) {
        buf.command = VIA_XVMC_COMMAND_ATTRIBUTES;
        pViaXvMC->xvImage->data = (char *)&buf;
        buf.ctxNo = pViaXvMC->ctxNo | VIA_XVMC_VALID;
        buf.attrib = pViaXvMC->attrib;
        NXC_XLockDisplay(display);
        pViaXvMC->attribChanged =
            NXC_XvPutImage(display, pViaXvMC->port, pViaXvMC->draw,
            pViaXvMC->gc, pViaXvMC->xvImage, 0, 0, 1, 1, 0, 0, 1, 1);
        NXC_XUnlockDisplay(display);
    }
    NXC_ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
    return Success;
}

static int
NXC_XvMCGetAttribute(NXC_Display * display,
    NXC_XvMCContext * context, Atom attribute, int *value)
{
    int found;
    unsigned i;
    NXC_ViaXvMCContext *pViaXvMC;

    if ((display == NULL) || (context == NULL)) {
        return (NXC_error_base + XvMCBadContext);
    }

    if (NULL == (pViaXvMC = context->privData)) {
        return (NXC_error_base + XvMCBadContext);
    }

    NXC_ppthread_mutex_lock(&pViaXvMC->ctxMutex);
    found = 0;
    for (i = 0; i < pViaXvMC->attrib.numAttr; ++i) {
        if (attribute == pViaXvMC->attrib.attributes[i].attribute) {
            if (pViaXvMC->attribDesc[i].flags & XvGettable) {
                *value = pViaXvMC->attrib.attributes[i].value;
                found = 1;
                break;
            }
        }
    }
    NXC_ppthread_mutex_unlock(&pViaXvMC->ctxMutex);

    if (!found)
        return BadMatch;
    return Success;
}

static void
NXC_setupAttribDesc(NXC_Display * display, NXC_XvPortID port,
    const ViaXvMCAttrHolder * attrib, NXC_XvAttribute attribDesc[])
{
    NXC_XvAttribute *XvAttribs, *curAD;
    int num;
    unsigned i, j;

    NXC_XLockDisplay(display);
    XvAttribs = NXC_XvQueryPortAttributes(display, port, &num);
    for (i = 0; i < attrib->numAttr; ++i) {
        curAD = attribDesc + i;
        curAD->flags = 0;
        curAD->min_value = 0;
        curAD->max_value = 0;
        curAD->name = NULL;
        for (j = 0; j < num; ++j) {
            if (attrib->attributes[i].attribute ==
                NXC_XInternAtom(display, XvAttribs[j].name, TRUE)) {
                *curAD = XvAttribs[j];
                curAD->name = NXC_strdup(XvAttribs[j].name);
                break;
            }
        }
    }
    if (XvAttribs)
        NXC_XFree(XvAttribs);
    NXC_XUnlockDisplay(display);

}

static void
NXC_releaseAttribDesc(int numAttr, NXC_XvAttribute attribDesc[])
{
    int i;

    for (i = 0; i < numAttr; ++i) {
        if (attribDesc[i].name)
            free(attribDesc[i].name);
    }
}
