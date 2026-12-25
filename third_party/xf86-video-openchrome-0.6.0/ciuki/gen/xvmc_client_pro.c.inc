#define XvMCBeginSurface CXP_XvMCBeginSurface
#define XvMCBlendSubpicture CXP_XvMCBlendSubpicture
#define XvMCBlendSubpicture2 CXP_XvMCBlendSubpicture2
#define XvMCClearSubpicture CXP_XvMCClearSubpicture
#define XvMCCompositeSubpicture CXP_XvMCCompositeSubpicture
#define XvMCCreateBlocks CXP_XvMCCreateBlocks
#define XvMCCreateContext CXP_XvMCCreateContext
#define XvMCCreateMacroBlocks CXP_XvMCCreateMacroBlocks
#define XvMCCreateSubpicture CXP_XvMCCreateSubpicture
#define XvMCCreateSurface CXP_XvMCCreateSurface
#define XvMCDestroyBlocks CXP_XvMCDestroyBlocks
#define XvMCDestroyContext CXP_XvMCDestroyContext
#define XvMCDestroyMacroBlocks CXP_XvMCDestroyMacroBlocks
#define XvMCDestroySubpicture CXP_XvMCDestroySubpicture
#define XvMCDestroySurface CXP_XvMCDestroySurface
#define XvMCFlushSubpicture CXP_XvMCFlushSubpicture
#define XvMCFlushSurface CXP_XvMCFlushSurface
#define XvMCGetAttribute CXP_XvMCGetAttribute
#define XvMCGetSubpictureStatus CXP_XvMCGetSubpictureStatus
#define XvMCGetSurfaceStatus CXP_XvMCGetSurfaceStatus
#define XvMCHideSurface CXP_XvMCHideSurface
#define XvMCLoadQMatrix CXP_XvMCLoadQMatrix
#define XvMCPutSlice CXP_XvMCPutSlice
#define XvMCPutSlice2 CXP_XvMCPutSlice2
#define XvMCPutSurface CXP_XvMCPutSurface
#define XvMCQueryAttributes CXP_XvMCQueryAttributes
#define XvMCRenderSurface CXP_XvMCRenderSurface
#define XvMCSetAttribute CXP_XvMCSetAttribute
#define XvMCSetSubpicturePalette CXP_XvMCSetSubpicturePalette
#define XvMCSyncSubpicture CXP_XvMCSyncSubpicture
#define XvMCSyncSurface CXP_XvMCSyncSurface
#define agpFlush CXP_agpFlush
#define cleanupLowLevelBuf CXP_cleanupLowLevelBuf
#define closeXvMCLowLevel CXP_closeXvMCLowLevel
#define computeDownScaling CXP_computeDownScaling
#define computeHQVScaleAndFilter CXP_computeHQVScaleAndFilter
#define debugControl CXP_debugControl
#define defaultQMatrices CXP_defaultQMatrices
#define findOverlap CXP_findOverlap
#define finish_header_agp CXP_finish_header_agp
#define flushPCIXvMCLowLevel CXP_flushPCIXvMCLowLevel
#define flushXvMCLowLevel CXP_flushXvMCLowLevel
#define grabDecoder CXP_grabDecoder
#define hwlLock CXP_hwlLock
#define hwlUnlock CXP_hwlUnlock
#define initHQVShadow CXP_initHQVShadow
#define initXvMCLowLevel CXP_initXvMCLowLevel
#define pciFlush CXP_pciFlush
#define releaseAttribDesc CXP_releaseAttribDesc
#define releaseContextResources CXP_releaseContextResources
#define releaseDecoder CXP_releaseDecoder
#define releaseXvMCLowLevel CXP_releaseXvMCLowLevel
#define setAGPSyncLowLevel CXP_setAGPSyncLowLevel
#define setHQVColorSpaceConversion CXP_setHQVColorSpaceConversion
#define setHQVDeblocking CXP_setHQVDeblocking
#define setHQVDeinterlacing CXP_setHQVDeinterlacing
#define setHQVFetchLine CXP_setHQVFetchLine
#define setHQVHWDeinterlacing CXP_setHQVHWDeinterlacing
#define setHQVScale CXP_setHQVScale
#define setHQVSingleDestination CXP_setHQVSingleDestination
#define setHQVStartAddress CXP_setHQVStartAddress
#define setHQVTripleBuffer CXP_setHQVTripleBuffer
#define setLowLevelLocking CXP_setLowLevelLocking
#define setupAttribDesc CXP_setupAttribDesc
#define setupBackBuffer CXP_setupBackBuffer
#define syncAccel CXP_syncAccel
#define syncDMA CXP_syncDMA
#define syncMpeg CXP_syncMpeg
#define syncVideo CXP_syncVideo
#define syncXvMCLowLevel CXP_syncXvMCLowLevel
#define timeDiff CXP_timeDiff
#define uOffs CXP_uOffs
#define updateLowLevelBuf CXP_updateLowLevelBuf
#define updateXVOverlay CXP_updateXVOverlay
#define uploadHQVDeinterlace CXP_uploadHQVDeinterlace
#define uploadHQVShadow CXP_uploadHQVShadow
#define vOffs CXP_vOffs
#define viaBlit CXP_viaBlit
#define viaDMACleanupTimeStamp CXP_viaDMACleanupTimeStamp
#define viaDMAInitTimeStamp CXP_viaDMAInitTimeStamp
#define viaDMATimeStampLowLevel CXP_viaDMATimeStampLowLevel
#define viaDMAWaitTimeStamp CXP_viaDMAWaitTimeStamp
#define viaMpegBeginPicture CXP_viaMpegBeginPicture
#define viaMpegGetStatus CXP_viaMpegGetStatus
#define viaMpegIsBusy CXP_viaMpegIsBusy
#define viaMpegReset CXP_viaMpegReset
#define viaMpegSetFB CXP_viaMpegSetFB
#define viaMpegSetSurfaceStride CXP_viaMpegSetSurfaceStride
#define viaMpegWriteSlice CXP_viaMpegWriteSlice
#define viaVideoSWFlipLocked CXP_viaVideoSWFlipLocked
#define viaVideoSetSWFLipLocked CXP_viaVideoSetSWFLipLocked
#define viaVideoSubPictureLocked CXP_viaVideoSubPictureLocked
#define viaVideoSubPictureOffLocked CXP_viaVideoSubPictureOffLocked
#define yOffs CXP_yOffs
/*****************************************************************************
 * VIA Unichrome XvMC extension client lib.
 *
 * Copyright (c) 2004 The Unichrome Project. All rights reserved.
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

/*
 * Authors: Thomas Hellström 2004 - 2005.
 */

#ifndef VIA_LOWLEVEL_H
#define VIA_LOWLEVEL_H

/*
 * The below define is cache size sensitive. Increasing the AGP buffer size
 * will enable the library to do deeper pipelining, but will degrade the
 * performance in the drm dma command verifier. 
 */

#define LL_AGP_CMDBUF_SIZE (4096*2)
#define LL_PCI_CMDBUF_SIZE (4096)

#define LL_MODE_DECODER_SLICE 0x01
#define LL_MODE_DECODER_IDLE 0x02
#define LL_MODE_VIDEO   0x04
#define LL_MODE_2D      0x08
#define LL_MODE_3D      0x10

/*
 * Errors
 */

#define LL_DECODER_TIMEDOUT 0x00000001
#define LL_IDCT_FIFO_ERROR  0x00000002
#define LL_SLICE_FIFO_ERROR 0x00000004
#define LL_SLICE_FAULT      0x00000008
#define LL_DMA_TIMEDOUT     0x00000010
#define LL_VIDEO_TIMEDOUT   0x00000020
#define LL_ACCEL_TIMEDOUT   0x00000040
#define LL_PCI_COMMAND_ERR  0x00000080
#define LL_AGP_COMMAND_ERR  0x00000100

#define VIA_SLICEBUSYMASK        0x00000200
#define VIA_BUSYMASK             0x00000207
#define VIA_SLICEIDLEVAL         0x00000200
#define VIA_IDLEVAL              0x00000204


#define setRegion(xx,yy,ww,hh,region) \
    do {                          \
        (region).x = (xx);        \
        (region).y = (yy);        \
        (region).w = (ww);        \
        (region).h = (hh);        \
    } while(0)

#define regionEqual(r1, r2)                             \
    ((r1).x == (r2).x &&                                \
     (r1).y == (r2).y &&                                \
     (r1).w == (r2).w &&                                \
     (r1).h == (r2).h)

extern void
    *initXvMCLowLevel(int fd, drm_context_t * ctx,
    drmLockPtr hwLock, drmAddress mmioAddress,
    drmAddress fbAddress, unsigned fbStride, unsigned fbDepth,
    unsigned width, unsigned height, int useAgp, unsigned chipId);

extern void setLowLevelLocking(void *xlp, int perFormLocking);
extern void closeXvMCLowLevel(void *xlp);
extern void flushPCIXvMCLowLevel(void *xlp);
extern CARD32 viaDMATimeStampLowLevel(void *xlp);
extern void setAGPSyncLowLevel(void *xlp, int val, CARD32 timeStamp);

/*
 * These two functions also return and clear the current error status.
 */

extern unsigned flushXvMCLowLevel(void *xlp);
extern unsigned syncXvMCLowLevel(void *xlp, unsigned int mode,
    unsigned int doSleep, CARD32 timeStamp);

extern void hwlUnlock(void *xlp, int videoLock);
extern void hwlLock(void *xlp, int videoLock);

extern void viaVideoSetSWFLipLocked(void *xlp, unsigned yOffs, unsigned uOffs,
    unsigned vOffs, unsigned yStride, unsigned uvStride);

extern void viaMpegReset(void *xlp);
extern void viaMpegWriteSlice(void *xlp, CARD8 * slice,
    int nBytes, CARD32 sCode);
extern void viaMpegSetSurfaceStride(void *xlp, ViaXvMCContext * ctx);
extern void viaMpegSetFB(void *xlp, unsigned i, unsigned yOffs,
    unsigned uOffs, unsigned vOffs);
extern void viaMpegBeginPicture(void *xlp, ViaXvMCContext * ctx,
    unsigned width, unsigned height, const XvMCMpegControl * control);

/*
 * Low-level Video functions in viaLowLevel.c
 */

extern void viaBlit(void *xlp, unsigned bpp, unsigned srcBase,
    unsigned srcPitch, unsigned dstBase, unsigned dstPitch,
    unsigned w, unsigned h, int xdir, int ydir,
    unsigned blitMode, unsigned color);

extern void viaVideoSWFlipLocked(void *xlp, unsigned flags,
    int progressiveSequence);

extern void viaVideoSubPictureLocked(void *xlp,
    ViaXvMCSubPicture * pViaSubPic);
extern void viaVideoSubPictureOffLocked(void *xlp);

#define PCI_CHIP_VT3204         0x3108 /* K8M800 */
#define PCI_CHIP_VT3259         0x3118 /* PM800/PM880/CN400 */
#define PCI_CHIP_CLE3122        0x3122 /* CLE266 */
#define PCI_CHIP_VT3205         0x7205 /* KM400 */
#define PCI_CHIP_VT3327         0x3343 /* P4M890 */
#define PCI_CHIP_VT3364         0x3371 /* P4M900 */

#endif

Status
XvMCCreateContext(CX_Display * display, XvPortID port,
    int surface_type_id, int width, int height, int flags,
    XvMCContext * context);
Status
XvMCDestroyContext(CX_Display * display, XvMCContext * context);
Status
XvMCCreateSurface(CX_Display * display, XvMCContext * context,
    XvMCSurface * surface);
Status
XvMCDestroySurface(CX_Display * display, XvMCSurface * surface);
Status
XvMCPutSlice2(CX_Display * display, XvMCContext * context, char *slice,
    int nBytes, int sliceCode);
Status
XvMCPutSlice(CX_Display * display, XvMCContext * context, char *slice,
    int nBytes);
Status
XvMCPutSurface(CX_Display * display, XvMCSurface * surface, CX_Drawable draw,
    short srcx, short srcy, unsigned short srcw,
    unsigned short srch, short destx, short desty,
    unsigned short destw, unsigned short desth, int flags);
Status
XvMCBeginSurface(CX_Display * display,
    XvMCContext * context,
    XvMCSurface * target_surface,
    XvMCSurface * past_surface,
    XvMCSurface * future_surface, const XvMCMpegControl * control);
Status
XvMCSyncSurface(CX_Display * display, XvMCSurface * surface);
Status
XvMCLoadQMatrix(CX_Display * display, XvMCContext * context,
    const XvMCQMatrix * qmx);
Status XvMCRenderSurface
    (CX_Display * display,
    XvMCContext * context,
    unsigned int picture_structure,
    XvMCSurface * target_surface,
    XvMCSurface * past_surface,
    XvMCSurface * future_surface,
    unsigned int flags,
    unsigned int num_macroblocks,
    unsigned int first_macroblock,
    XvMCMacroBlockArray * macroblock_array, XvMCBlockArray * blocks);
Status XvMCCreateBlocks
    (CX_Display * display,
    XvMCContext * context, unsigned int num_blocks, XvMCBlockArray * block);
Status
XvMCDestroyBlocks(CX_Display * display, XvMCBlockArray * block);
Status XvMCCreateMacroBlocks
    (CX_Display * display,
    XvMCContext * context,
    unsigned int num_blocks, XvMCMacroBlockArray * blocks);
Status
XvMCDestroyMacroBlocks(CX_Display * display, XvMCMacroBlockArray * block);
Status
XvMCCreateSubpicture(CX_Display * display,
    XvMCContext * context,
    XvMCSubpicture * subpicture,
    unsigned short width, unsigned short height, int xvimage_id);
Status
XvMCSetSubpicturePalette(CX_Display * display, XvMCSubpicture * subpicture,
    unsigned char *palette);
Status
XvMCClearSubpicture(CX_Display * display,
    XvMCSubpicture * subpicture,
    short x,
    short y, unsigned short width, unsigned short height, unsigned int color);
Status
XvMCCompositeSubpicture(CX_Display * display,
    XvMCSubpicture * subpicture,
    CX_Image * image,
    short srcx,
    short srcy,
    unsigned short width, unsigned short height, short dstx, short dsty);
Status
XvMCBlendSubpicture(CX_Display * display,
    XvMCSurface * target_surface,
    XvMCSubpicture * subpicture,
    short subx,
    short suby,
    unsigned short subw,
    unsigned short subh,
    short surfx, short surfy, unsigned short surfw, unsigned short surfh);
Status
XvMCBlendSubpicture2(CX_Display * display,
    XvMCSurface * source_surface,
    XvMCSurface * target_surface,
    XvMCSubpicture * subpicture,
    short subx,
    short suby,
    unsigned short subw,
    unsigned short subh,
    short surfx, short surfy, unsigned short surfw, unsigned short surfh);
Status
XvMCSyncSubpicture(CX_Display * display, XvMCSubpicture * subpicture);
Status
XvMCFlushSubpicture(CX_Display * display, XvMCSubpicture * subpicture);
Status
XvMCDestroySubpicture(CX_Display * display, XvMCSubpicture * subpicture);
Status
XvMCGetSubpictureStatus(CX_Display * display, XvMCSubpicture * subpic, int *stat);
Status
XvMCFlushSurface(CX_Display * display, XvMCSurface * surface);
Status
XvMCGetSurfaceStatus(CX_Display * display, XvMCSurface * surface, int *stat);
XF86AttributeRec *
XvMCQueryAttributes(CX_Display * display, XvMCContext * context, int *number);
Status
XvMCSetAttribute(CX_Display * display,
    XvMCContext * context, Atom attribute, int value);
Status
XvMCGetAttribute(CX_Display * display,
    XvMCContext * context, Atom attribute, int *value);
Status
XvMCHideSurface(CX_Display * display, XvMCSurface * surface);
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

/*
 *Author: Thomas Hellström, 2004.
 *Bugfixes by among others Pascal Brisset and Terry Barnaby.
 *DRI protocol support by Thomas Hellström, 2005.
 */

#undef WAITPAUSE


#define SAREAPTR(ctx) ((ViaXvMCSAreaPriv *)                     \
                       (((CARD8 *)(ctx)->sAreaAddress) +        \
                        (ctx)->sAreaPrivOffset))

typedef struct
{
    int major;
    int minor;
    int patchlevel;
} ViaDRMVersion;

static int error_base;
static int event_base;
#define numContexts (CX_current->context_count)
#define globalFD (CX_current->global_fd)
#define global_sAreaAddress (CX_current->sAreaAddress)
#define global_fbAddress (CX_current->fbAddress)
#define global_mmioAddress (CX_current->mmioAddress)
static const ViaDRMVersion drmExpected = { 2, 0, 0 };
static const ViaDRMVersion drmCompat = { 2, 0, 0 };

#define FOURCC_XVMC (('C' << 24) + ('M' << 16) + ('V' << 8) + 'X')

#define ppthread_mutex_lock(arg)                \
  {                                             \
    pthread_mutex_lock(arg);                    \
  }                                             \

#define ppthread_mutex_unlock(arg)              \
  {                                             \
    pthread_mutex_unlock(arg);                  \
  }                                             \

static unsigned
yOffs(ViaXvMCSurface * srf)
{
    return srf->offsets[0];
}

static unsigned
vOffs(ViaXvMCSurface * srf)
{
    return srf->offsets[0] + srf->yStride * srf->height;
}

static unsigned
uOffs(ViaXvMCSurface * srf)
{
    return srf->offsets[0] + (srf->yStride * srf->height) +
        (srf->yStride >> 1) * (srf->height >> 1);
}

static void
defaultQMatrices(ViaXvMCContext * ctx)
{
    int i;

    static const char intra[64] = {
        8, 16, 19, 22, 26, 27, 29, 34, 16, 16, 22, 24, 27, 29, 34, 37,
        19, 22, 26, 27, 29, 34, 34, 38, 22, 22, 26, 27, 29, 34, 37, 40,
        22, 26, 27, 29, 32, 35, 40, 48, 26, 27, 29, 32, 35, 40, 48, 58,
        26, 27, 29, 34, 38, 46, 56, 69, 27, 29, 35, 38, 46, 56, 69, 83
    };

    for (i = 0; i < 64; ++i) {
        ctx->intra_quantiser_matrix[i] = intra[i];
        ctx->non_intra_quantiser_matrix[i] = 16;
    }
    ctx->intraLoaded = 0;
    ctx->nonIntraLoaded = 0;
}

static void
releaseDecoder(ViaXvMCContext * ctx, int clearCtx)
{
    volatile ViaXvMCSAreaPriv *sAPriv;

    sAPriv = SAREAPTR(ctx);
    UNICHROME_UNLOCK(ctx->fd, UNICHROME_LOCK_DECODER1, sAPriv,
        ctx->drmcontext);
}

static int
grabDecoder(ViaXvMCContext * ctx, int *hadLastLock)
{
    volatile ViaXvMCSAreaPriv *sAPriv = SAREAPTR(ctx);
    int retFtx, lc;

    /*
     * Try to grab the decoder. If it is not available we will sleep until
     * it becomes available or for a maximum of 20 ms. 
     * Then try to grab it again, unless a timeout occured. If the decoder is
     * available, the lock should be reasonably fast.
     */

    if (ctx->haveDecoder) {
        flushXvMCLowLevel(ctx->xl);    /* Ignore errors here. */

        /*fprintf(stderr,"ViaXvMC: ERROR: Trying to re-lock decoder.\n"); */
        *hadLastLock = 1;
        return 0;
    }
    UNICHROME_LOCK(ctx->fd, UNICHROME_LOCK_DECODER1, sAPriv, ctx->drmcontext,
        lc, retFtx);
    *hadLastLock = (ctx->drmcontext == lc);

    return retFtx;
}

static void
setupAttribDesc(CX_Display * display, XvPortID port,
    const ViaXvMCAttrHolder * attrib, XF86AttributeRec attribDesc[])
{
    XF86AttributeRec *XvAttribs, *curAD;
    int num;
    unsigned i, j;

    XLockDisplay(display);
    XvAttribs = XvQueryPortAttributes(display, port, &num);
    for (i = 0; i < attrib->numAttr; ++i) {
        curAD = attribDesc + i;
        curAD->flags = 0;
        curAD->min_value = 0;
        curAD->max_value = 0;
        curAD->name = NULL;
        for (j = 0; j < num; ++j) {
            if (attrib->attributes[i].attribute ==
                XInternAtom(display, XvAttribs[j].name, TRUE)) {
                *curAD = XvAttribs[j];
                curAD->name = strdup(XvAttribs[j].name);
                break;
            }
        }
    }
    if (XvAttribs)
        XFree(XvAttribs);
    XUnlockDisplay(display);

}

static void
releaseAttribDesc(int numAttr, XF86AttributeRec attribDesc[])
{
    int i;

    for (i = 0; i < numAttr; ++i) {
        if (attribDesc[i].name)
            free(attribDesc[i].name);
    }
}

static Status
releaseContextResources(CX_Display * display, XvMCContext * context,
    int freePrivate, Status errType)
{
    ViaXvMCContext *pViaXvMC = (ViaXvMCContext *) context->privData;

    switch (pViaXvMC->resources) {
    case context_drawHash:
        driDestroyHashContents(pViaXvMC->drawHash);
        drmHashDestroy(pViaXvMC->drawHash); pViaXvMC->drawHash=NULL; pViaXvMC->resources=context_lowLevel;
    case context_lowLevel:
        closeXvMCLowLevel(pViaXvMC->xl); if (CX_ll_retained()) return BadAccess; pViaXvMC->xl=NULL; pViaXvMC->resources=context_mutex; if (CX_failed()) return BadAccess;
    case context_mutex:
        pthread_mutex_destroy(&pViaXvMC->ctxMutex); pViaXvMC->resources=context_drmContext;
    case context_drmContext:
        XLockDisplay(display);
        uniDRIDestroyContext(display, pViaXvMC->screen, pViaXvMC->id);
        XUnlockDisplay(display);
        if (CX_current->dri_context) return BadAccess;
        pViaXvMC->resources=context_sAreaMap;
    case context_sAreaMap:
        numContexts--;
        if (numContexts == 0)
            drmUnmap(pViaXvMC->sAreaAddress, pViaXvMC->sAreaSize);
        pViaXvMC->resources=context_fbMap;
    case context_fbMap:
        if (numContexts == 0)
            drmUnmap(pViaXvMC->fbAddress, pViaXvMC->fbSize);
        pViaXvMC->resources=context_mmioMap;
    case context_mmioMap:
        if (numContexts == 0)
            drmUnmap(pViaXvMC->mmioAddress, pViaXvMC->mmioSize);
        pViaXvMC->resources=context_fd;
    case context_fd:
        if (numContexts == 0) {
            if (pViaXvMC->fd >= 0)
                drmClose(pViaXvMC->fd);
        }
        if (CX_current->fd_refs) return BadAccess;
        pViaXvMC->fd = -1;
        pViaXvMC->resources=context_driConnection;
    case context_driConnection:
        if (numContexts == 0) {
            XLockDisplay(display);
            uniDRICloseConnection(display, pViaXvMC->screen);
            XUnlockDisplay(display);
        }
        if (CX_current->connection_refs) return BadAccess;
        pViaXvMC->resources=context_context;
    case context_context:
        XLockDisplay(display);
        if (_xvmc_destroy_context(display, context)) { XUnlockDisplay(display); return BadAccess; }
        XUnlockDisplay(display);
        if (!freePrivate)
            break;
    default:
        if (pViaXvMC->haveXv) { XFree(pViaXvMC->xvImage); XFree(pViaXvMC->gc); }
        releaseAttribDesc(pViaXvMC->attrib.numAttr, pViaXvMC->attribDesc);
        free(pViaXvMC);
        context->privData = NULL;
    }
    return errType;
}

_X_EXPORT Status
XvMCCreateContext(CX_Display * display, XvPortID port,
    int surface_type_id, int width, int height, int flags,
    XvMCContext * context)
{
    ViaXvMCContext *pViaXvMC;
    int priv_count;
    unsigned *priv_data;
    unsigned magic;
    unsigned i;
    Status ret;
    int major, minor;
    ViaXvMCCreateContextRec *tmpComm;
    drmVersionPtr drmVer;
    char *curBusID;
    int isCapable;

    /* 
     * Verify Obvious things first 
     */

    if (context == NULL) {
        return XvMCBadContext;
    }

    if (!(flags & XVMC_DIRECT)) {
        fprintf(stderr, "Indirect Rendering not supported! Using Direct.\n");
    }

    /* 
     *FIXME: Check $DISPLAY for legal values here 
     */

    context->surface_type_id = surface_type_id;
    context->width = (unsigned short)((width + 15) & ~15);
    context->height = (unsigned short)((height + 15) & ~15);
    context->flags = flags;
    context->port = port;

    /* 
     *  Width, Height, and flags are checked against surface_type_id
     *  and port for validity inside the X server, no need to check
     *  here.
     */

    /* Allocate private Context data */
    context->privData = (void *)calloc(1,sizeof(ViaXvMCContext));
    if (!context->privData) {
        fprintf(stderr, "Unable to allocate resources for XvMC context.\n");
        return BadAlloc;
    }

    pViaXvMC = (ViaXvMCContext *) context->privData;
    pViaXvMC->resources = context_none; pViaXvMC->fd=-1;

    /* Verify the XvMC extension exists */

    XLockDisplay(display);
    if (!XvMCQueryExtension(display, &event_base, &error_base)) {
        fprintf(stderr, "XvMC Extension is not available!\n");
        free(pViaXvMC); context->privData=NULL;
        XUnlockDisplay(display);
        return BadAlloc;
    }

    /* Verify XvMC version */
    ret = XvMCQueryVersion(display, &major, &minor);
    if (ret) {
        fprintf(stderr, "XvMCQuery Version Failed, unable to determine "
            "protocol version!\n");
    }
    XUnlockDisplay(display);

    /* FIXME: Check Major and Minor here */

    XLockDisplay(display);
    if ((ret = _xvmc_create_context(display, context, &priv_count,
                &priv_data))) {
        XUnlockDisplay(display);
        fprintf(stderr, "Unable to create XvMC Context!\n");
        return releaseContextResources(display, context, 1, BadAlloc);
    }
    XUnlockDisplay(display);

    /*
     * Check size and version of returned data.
     */

    pViaXvMC->resources = context_context;
    tmpComm = (ViaXvMCCreateContextRec *) priv_data;
    if (priv_count != (sizeof(ViaXvMCCreateContextRec) >> 2)) {
        fprintf(stderr, "_xvmc_create_context() returned incorrect "
            "data size!\n");
        fprintf(stderr, "\tExpected %d, got %d\n",
            ((int)(sizeof(ViaXvMCCreateContextRec) >> 2)), priv_count);
        XFree(priv_data);
        return releaseContextResources(display, context, 1, BadAlloc);
    }


    if ((tmpComm->major != VIAXVMC_MAJOR) ||
        (tmpComm->minor != VIAXVMC_MINOR)) {
        fprintf(stderr, "Version mismatch between the X via driver\n"
            "and the XvMC library. Cannot continue!\n");
        XFree(priv_data);
        return releaseContextResources(display, context, 1, BadAlloc);
    }

    pViaXvMC->ctxNo = tmpComm->ctxNo;
    pViaXvMC->fbOffset = tmpComm->fbOffset;
    pViaXvMC->fbSize = tmpComm->fbSize;
    pViaXvMC->mmioOffset = tmpComm->mmioOffset;
    pViaXvMC->mmioSize = tmpComm->mmioSize;
    pViaXvMC->sAreaSize = tmpComm->sAreaSize;
    pViaXvMC->sAreaPrivOffset = tmpComm->sAreaPrivOffset;
    pViaXvMC->decoderOn = 0;
    pViaXvMC->xvMCPort = tmpComm->xvmc_port;
    pViaXvMC->useAGP = tmpComm->useAGP;
    pViaXvMC->attrib = tmpComm->initAttrs;
    pViaXvMC->screen = tmpComm->screen;
    pViaXvMC->depth = tmpComm->depth;
    pViaXvMC->stride = tmpComm->stride;
    pViaXvMC->chipId = tmpComm->chipId;

    /* 
     * Must free the private data we were passed from X 
     */

    XFree(priv_data);
    priv_data = NULL;

    /*
     * Check for direct rendering capable, establish DRI and DRM connections,
     * map framebuffer, DRI shared area and read-only register areas. 
     * Initial checking for drm has already been done by the server. 
     * Only do this for the first context we create.
     */

    if (numContexts == 0) {
        XLockDisplay(display);
        ret =
            uniDRIQueryDirectRenderingCapable(display, pViaXvMC->screen,
            &isCapable);
        if (!ret || !isCapable) {
            XUnlockDisplay(display);
            fprintf(stderr,
                "Direct Rendering is not available on this system!\n");
            return releaseContextResources(display, context, 1, BadAlloc);
        }

        if (!uniDRIOpenConnection(display, pViaXvMC->screen,
                &pViaXvMC->sAreaOffset, &curBusID)) {
            XUnlockDisplay(display);
            fprintf(stderr, "Could not open DRI connection to X server!\n");
            return releaseContextResources(display, context, 1, BadAlloc);
        }
        XUnlockDisplay(display);

        strncpy(pViaXvMC->busIdString, curBusID, 20);
        pViaXvMC->busIdString[20] = '\0';
        XFree(curBusID);

        pViaXvMC->resources = context_driConnection;

        if ((pViaXvMC->fd = drmOpen("via", pViaXvMC->busIdString)) < 0) {
            fprintf(stderr, "DRM Device for via could not be opened.\n");
            return releaseContextResources(display, context, 1, BadAlloc);
        }
        globalFD = pViaXvMC->fd;
        pViaXvMC->resources = context_fd;

        if (NULL == (drmVer = drmGetVersion(pViaXvMC->fd))) {
            fprintf(stderr, "viaXvMC: Could not get drm version.");
            return releaseContextResources(display, context, 1, BadAlloc);
        }
        if ((drmVer->version_major < drmExpected.major) ||
            (drmVer->version_major > drmCompat.major) ||
            ((drmVer->version_major == drmExpected.major) &&
                (drmVer->version_minor < drmExpected.minor))) {
            fprintf(stderr,
                "viaXvMC: Kernel drm is not compatible with XvMC.\n");
            fprintf(stderr,
                "viaXvMC: Kernel drm version: %d.%d.%d "
                "and I can work with versions %d.%d.x - %d.x.x\n"
                "Please update either this XvMC driver or your kernel DRM.\n",
                drmVer->version_major, drmVer->version_minor,
                drmVer->version_patchlevel, drmExpected.major,
                drmExpected.minor, drmCompat.major);
            drmFreeVersion(drmVer);
            return releaseContextResources(display, context, 1, BadAlloc);
        }
        drmFreeVersion(drmVer);
        drmGetMagic(pViaXvMC->fd, &magic);

        XLockDisplay(display);
        if (!uniDRIAuthConnection(display, pViaXvMC->screen, magic)) {
            XUnlockDisplay(display);
            fprintf(stderr,
                "viaXvMC: X server did not allow DRI. Check permissions.\n");
            return releaseContextResources(display, context, 1, BadAlloc);
        }
        XUnlockDisplay(display);

        /* 
         * Map the register memory 
         */

        if (drmMap(pViaXvMC->fd, pViaXvMC->mmioOffset,
                pViaXvMC->mmioSize, &global_mmioAddress) < 0) {
            fprintf(stderr,
                "Unable to map the display chip mmio registers.\n");
            return releaseContextResources(display, context, 1, BadAlloc);
        }
        pViaXvMC->mmioAddress = global_mmioAddress;
        pViaXvMC->resources = context_mmioMap;

        /* 
         * Map Framebuffer memory 
         */

        if (drmMap(pViaXvMC->fd, pViaXvMC->fbOffset,
                pViaXvMC->fbSize, &global_fbAddress) < 0) {
            fprintf(stderr, "Unable to map XvMC Framebuffer.\n");
            return releaseContextResources(display, context, 1, BadAlloc);
        }
        pViaXvMC->fbAddress = global_fbAddress;
        pViaXvMC->resources = context_fbMap;

        /*
         * Map DRI Sarea.
         */

        if (drmMap(pViaXvMC->fd, pViaXvMC->sAreaOffset,
                pViaXvMC->sAreaSize, &global_sAreaAddress) < 0) {
            fprintf(stderr, "Unable to map DRI SAREA.\n");
            return releaseContextResources(display, context, 1, BadAlloc);
        }
    } else {
        pViaXvMC->fd = globalFD;
        pViaXvMC->mmioAddress = global_mmioAddress;
        pViaXvMC->fbAddress = global_fbAddress;
    }

    pViaXvMC->sAreaAddress = global_sAreaAddress;
    pViaXvMC->resources = context_sAreaMap;
    numContexts++;

    /*
     * Find a matching visual. Important only for direct drawing to the visible
     * frame-buffer.
     */

    XLockDisplay(display);
    ret = XMatchVisualInfo(display, pViaXvMC->screen,
        (pViaXvMC->depth == 32) ? 24 : pViaXvMC->depth, TrueColor,
        &pViaXvMC->visualInfo);
    XUnlockDisplay(display);
    if (!ret) {
        fprintf(stderr,
            "viaXvMC: Could not find a matching TrueColor visual.\n");
        return releaseContextResources(display, context, 1, BadAlloc);
    }

    if (!uniDRICreateContext(display, pViaXvMC->screen,
            pViaXvMC->visualInfo.visual, &pViaXvMC->id,
            &pViaXvMC->drmcontext)) {

        fprintf(stderr, "viaXvMC: Could not create DRI context.\n");
        return releaseContextResources(display, context, 1, BadAlloc);
    }

    pViaXvMC->resources = context_drmContext;

    for (i = 0; i < VIA_MAX_RENDSURF; ++i) {
        pViaXvMC->rendSurf[i] = 0;
    }
    pViaXvMC->lastSrfDisplaying = ~0;
    setupAttribDesc(display, port, &pViaXvMC->attrib, pViaXvMC->attribDesc);
    if(CX_current->allocation_failed)return releaseContextResources(display,context,1,BadAlloc);

    pViaXvMC->hwLock = (drmLockPtr) pViaXvMC->sAreaAddress;
    defaultQMatrices(pViaXvMC);
    pViaXvMC->chromaIntraLoaded = 1;
    pViaXvMC->chromaNonIntraLoaded = 1;
    pViaXvMC->yStride = (width + 31) & ~31;
    pViaXvMC->haveDecoder = 0;
    pViaXvMC->attribChanged = 1;
    pViaXvMC->haveXv = 0;
    pViaXvMC->port = context->port;
    pthread_mutex_init(&pViaXvMC->ctxMutex, NULL);
    pViaXvMC->resources = context_mutex;
    pViaXvMC->timeStamp = 0;
    setRegion(0, 0, -1, -1, pViaXvMC->sRegion);
    setRegion(0, 0, -1, -1, pViaXvMC->dRegion);

    if (NULL == (pViaXvMC->xl =
            initXvMCLowLevel(pViaXvMC->fd, &pViaXvMC->drmcontext,
                pViaXvMC->hwLock, pViaXvMC->mmioAddress,
                pViaXvMC->fbAddress, pViaXvMC->stride, pViaXvMC->depth,
                context->width, context->height,
                pViaXvMC->useAGP, pViaXvMC->chipId))) {

        fprintf(stderr, "ViaXvMC: Could not allocate timestamp blit area.\n");
        return releaseContextResources(display, context, 1, BadAlloc);
    }
    pViaXvMC->resources = context_lowLevel;
    setAGPSyncLowLevel(pViaXvMC->xl, 1, 0);

    if (NULL == (pViaXvMC->drawHash = drmHashCreate())) {
        fprintf(stderr, "ViaXvMC: Could not allocate drawable hash table.\n");
        return releaseContextResources(display, context, 1, BadAlloc);
    }
    pViaXvMC->resources = context_drawHash;

    if (numContexts == 1) {
        hwlLock(pViaXvMC->xl, 1);
        setLowLevelLocking(pViaXvMC->xl, 0);
        viaVideoSubPictureOffLocked(pViaXvMC->xl);
        flushXvMCLowLevel(pViaXvMC->xl);
        setLowLevelLocking(pViaXvMC->xl, 1);
        hwlUnlock(pViaXvMC->xl, 1);
    }

    return Success;
}

_X_EXPORT Status
XvMCDestroyContext(CX_Display * display, XvMCContext * context)
{
    ViaXvMCContext *pViaXvMC;

    if (context == NULL) {
        return (error_base + XvMCBadContext);
    }
    if (NULL == (pViaXvMC = context->privData)) {
        return (error_base + XvMCBadContext);
    }

    /*
     * Release decoder if we have it. In case of crash or termination
     * before XvMCDestroyContext, the X server will take care of this.
     */

    releaseDecoder(pViaXvMC, 1);
    return releaseContextResources(display, context, 1, Success);
}

_X_EXPORT Status
XvMCCreateSurface(CX_Display * display, XvMCContext * context,
    XvMCSurface * surface)
{
    ViaXvMCContext *pViaXvMC;
    ViaXvMCSurface *pViaSurface;
    int priv_count;
    unsigned *priv_data;
    unsigned i;
    Status ret;

    if ((surface == NULL) || (context == NULL) || (display == NULL)) {
        return BadValue;
    }

    pViaXvMC = (ViaXvMCContext *) context->privData;
    ppthread_mutex_lock(&pViaXvMC->ctxMutex);

    if (pViaXvMC == NULL) {
        ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
        return (error_base + XvMCBadContext);
    }

    pViaSurface = surface->privData =
        (ViaXvMCSurface *) malloc(sizeof(ViaXvMCSurface));
    if (!surface->privData) {
        ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
        return BadAlloc;
    }
    XLockDisplay(display);
    if ((ret = _xvmc_create_surface(display, context, surface,
                &priv_count, &priv_data))) {
        XUnlockDisplay(display);
        free(pViaSurface); surface->privData=NULL;
        fprintf(stderr, "Unable to create XvMC Surface.\n");
        ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
        return ret;
    }
    XUnlockDisplay(display);

    pViaSurface->srfNo = priv_data[0];

    /*
     * Store framebuffer offsets to the buffers allocated for this surface.
     * For some chipset revisions, surfaces may be double-buffered.
     */

    pViaSurface->numBuffers = priv_data[1];
    for (i = 0; i < pViaSurface->numBuffers; ++i) {
        pViaSurface->offsets[i] = priv_data[i + 2];
    }
    pViaSurface->curBuf = 0;

    /* Free data returned from xvmc_create_surface */

    XFree(priv_data);

    pViaSurface->width = context->width;
    pViaSurface->height = context->height;
    pViaSurface->yStride = pViaXvMC->yStride;
    pViaSurface->privContext = pViaXvMC;
    pViaSurface->privSubPic = NULL;
    pViaSurface->needsSync = 0;
    ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
    return Success;
}

_X_EXPORT Status
XvMCDestroySurface(CX_Display * display, XvMCSurface * surface)
{
    ViaXvMCSurface *pViaSurface;

    if ((display == NULL) || (surface == NULL)) {
        return BadValue;
    }
    if (surface->privData == NULL) {
        return (error_base + XvMCBadSurface);
    }

    pViaSurface = (ViaXvMCSurface *) surface->privData;

    XLockDisplay(display);
    _xvmc_destroy_surface(display, surface);
    XUnlockDisplay(display);

    free(pViaSurface); surface->privData=NULL;
    surface->privData = NULL;
    return Success;
}

_X_EXPORT Status
XvMCPutSlice2(CX_Display * display, XvMCContext * context, char *slice,
    int nBytes, int sliceCode)
{
    ViaXvMCContext *pViaXvMC;
    CARD32 sCode = 0x00010000 | (sliceCode & 0xFF) << 24;

    if ((display == NULL) || (context == NULL)) {
        return BadValue;
    }
    if (NULL == (pViaXvMC = context->privData)) {
        return (error_base + XvMCBadContext);
    }
    ppthread_mutex_lock(&pViaXvMC->ctxMutex);
    if (!pViaXvMC->haveDecoder) {
        fprintf(stderr, "XvMCPutSlice: This context does not own decoder!\n");
        ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
        return BadAlloc;
    }

    viaMpegWriteSlice(pViaXvMC->xl, (CARD8 *) slice, nBytes, sCode);

    flushPCIXvMCLowLevel(pViaXvMC->xl);
    ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
    return Success;
}

_X_EXPORT Status
XvMCPutSlice(CX_Display * display, XvMCContext * context, char *slice,
    int nBytes)
{
    ViaXvMCContext *pViaXvMC;

    if ((display == NULL) || (context == NULL)) {
        return BadValue;
    }
    if (NULL == (pViaXvMC = context->privData)) {
        return (error_base + XvMCBadContext);
    }
    ppthread_mutex_lock(&pViaXvMC->ctxMutex);

    if (!pViaXvMC->haveDecoder) {
        fprintf(stderr, "XvMCPutSlice: This context does not own decoder!\n");
        ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
        return BadAlloc;
    }

    viaMpegWriteSlice(pViaXvMC->xl, (CARD8 *) slice, nBytes, 0);
    flushPCIXvMCLowLevel(pViaXvMC->xl);
    ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
    return Success;
}

static Status
updateXVOverlay(CX_Display * display, ViaXvMCContext * pViaXvMC,
    ViaXvMCSurface * pViaSurface, CX_Drawable draw,
    short srcx, short srcy, unsigned short srcw,
    unsigned short srch, short destx, short desty,
    unsigned short destw, unsigned short desth)
{
    ViaXvMCCommandBuffer buf;
    ViaXvMCSubPicture *pViaSubPic;
    Status ret;

    if (!pViaXvMC->haveXv) {
        pViaXvMC->xvImage =
            XvCreateImage(display, pViaXvMC->port, FOURCC_XVMC,
            (char *)&buf, pViaSurface->width, pViaSurface->height);
        pViaXvMC->gc = XCreateGC(display, draw, 0, 0);
        pViaXvMC->haveXv = 1;
    }
    pViaXvMC->draw = draw;
    pViaXvMC->xvImage->data = (char *)&buf;

    buf.command = (pViaXvMC->attribChanged) ?
        VIA_XVMC_COMMAND_FDISPLAY : VIA_XVMC_COMMAND_DISPLAY;
    buf.ctxNo = pViaXvMC->ctxNo | VIA_XVMC_VALID;
    buf.srfNo = pViaSurface->srfNo | VIA_XVMC_VALID;
    pViaSubPic = pViaSurface->privSubPic;
    buf.subPicNo = ((NULL == pViaSubPic) ? 0 : pViaSubPic->srfNo)
        | VIA_XVMC_VALID;
    buf.attrib = pViaXvMC->attrib;

    XLockDisplay(display);

    if ((ret = XvPutImage(display, pViaXvMC->port, draw, pViaXvMC->gc,
                pViaXvMC->xvImage, srcx, srcy, srcw, srch,
                destx, desty, destw, desth))) {
        XUnlockDisplay(display);
        return ret;
    }
    XSync(display, 0);
    XUnlockDisplay(display);
    pViaXvMC->attribChanged = 0;
    return Success;
}

_X_EXPORT Status
XvMCPutSurface(CX_Display * display, XvMCSurface * surface, CX_Drawable draw,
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

    ViaXvMCSurface *pViaSurface;
    ViaXvMCContext *pViaXvMC;
    ViaXvMCSubPicture *pViaSubPic;
    volatile ViaXvMCSAreaPriv *sAPriv;
    Status ret;
    unsigned dispSurface, lastSurface;
    int overlayUpdated;
    drawableInfo *drawInfo;
    XvMCRegion sReg, dReg;
    Bool forceUpdate = FALSE;

    if ((display == NULL) || (surface == NULL)) {
        return BadValue;
    }
    if (NULL == (pViaSurface = surface->privData)) {
        return (error_base + XvMCBadSurface);
    }
    if (NULL == (pViaXvMC = pViaSurface->privContext)) {
        return (error_base + XvMCBadContext);
    }

    ppthread_mutex_lock(&pViaXvMC->ctxMutex);
    pViaSubPic = pViaSurface->privSubPic;
    sAPriv = SAREAPTR(pViaXvMC);

    setRegion(srcx, srcy, srcw, srch, sReg);
    setRegion(destx, desty, destw, desth, dReg);

    if ((!regionEqual(sReg, pViaXvMC->sRegion)) ||
        (!regionEqual(dReg, pViaXvMC->dRegion))) {

        /*
         * Force update of the video overlay to match the new format.
         */

        pViaXvMC->sRegion = sReg;
        pViaXvMC->dRegion = dReg;
        forceUpdate = TRUE;
    }

    hwlLock(pViaXvMC->xl, 1);

    if (getDRIDrawableInfoLocked(pViaXvMC->drawHash, display,
            pViaXvMC->screen, draw, 0, pViaXvMC->fd, pViaXvMC->drmcontext,
            pViaXvMC->sAreaAddress, FALSE, &drawInfo, sizeof(*drawInfo))) {

        hwlUnlock(pViaXvMC->xl, 1);
        ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
        return BadAccess;
    }

    setLowLevelLocking(pViaXvMC->xl, 0);

    /*
     * Put a surface ID in the SAREA to "authenticate" to the 
     * X server.
     */

    dispSurface = sAPriv->XvMCDisplaying[pViaXvMC->xvMCPort];
    lastSurface = pViaXvMC->lastSrfDisplaying;
    sAPriv->XvMCDisplaying[pViaXvMC->xvMCPort] =
        pViaXvMC->lastSrfDisplaying = pViaSurface->srfNo | VIA_XVMC_VALID;
    overlayUpdated = 0;

    viaVideoSetSWFLipLocked(pViaXvMC->xl, yOffs(pViaSurface),
        uOffs(pViaSurface), vOffs(pViaSurface), pViaSurface->yStride,
        pViaSurface->yStride >> 1);

    while ((lastSurface != dispSurface) || forceUpdate) {

        forceUpdate = FALSE;
        flushPCIXvMCLowLevel(pViaXvMC->xl);
        setLowLevelLocking(pViaXvMC->xl, 1);
        hwlUnlock(pViaXvMC->xl, 1);

        /*
         * We weren't the last to display. Update the overlay before flipping.
         */

        ret =
            updateXVOverlay(display, pViaXvMC, pViaSurface, draw, srcx, srcy,
            srcw, srch, destx, desty, destw, desth);
        if (ret) {
            ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
            return ret;
        }

        hwlLock(pViaXvMC->xl, 1);

        if (getDRIDrawableInfoLocked(pViaXvMC->drawHash, display,
                pViaXvMC->screen, draw, 0, pViaXvMC->fd, pViaXvMC->drmcontext,
                pViaXvMC->sAreaAddress, FALSE, &drawInfo,
                sizeof(*drawInfo))) {

            hwlUnlock(pViaXvMC->xl, 1);
            ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
            return BadAccess;
        }

        setLowLevelLocking(pViaXvMC->xl, 0);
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
            viaVideoSubPictureLocked(pViaXvMC->xl, pViaSubPic);
        }
    } else {
        if (sAPriv->XvMCSubPicOn[pViaXvMC->xvMCPort] & VIA_XVMC_VALID) {
            viaVideoSubPictureOffLocked(pViaXvMC->xl);
            sAPriv->XvMCSubPicOn[pViaXvMC->xvMCPort] &= ~VIA_XVMC_VALID;
        }
    }

    /*
     * Flip
     */

    viaVideoSWFlipLocked(pViaXvMC->xl, flags,
        pViaSurface->progressiveSequence);
    flushXvMCLowLevel(pViaXvMC->xl);

    setLowLevelLocking(pViaXvMC->xl, 1);
    hwlUnlock(pViaXvMC->xl, 1);

    if (overlayUpdated || !drawInfo->touched) {
        ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
        return Success;
    }

    /*
     * Update overlay
     */

    ret =
        updateXVOverlay(display, pViaXvMC, pViaSurface, draw, srcx, srcy,
        srcw, srch, destx, desty, destw, desth);
    ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
    return ret;

}

void
debugControl(const XvMCMpegControl * control)
{
    printf("BVMV_range: %u\n", control->BVMV_range);
    printf("BHMV_range: %u\n", control->BHMV_range);
    printf("FVMV_range: %u\n", control->FVMV_range);
    printf("FHMV_range: %u\n", control->FHMV_range);
    printf("picture_structure: %u\n", control->picture_structure);
    printf("intra_dc_precision: %u\n", control->intra_dc_precision);
    printf("picture_coding_type: %u\n", control->picture_coding_type);
    printf("mpeg_coding: %u\n", control->mpeg_coding);
    printf("flags: 0x%x\n", control->flags);
}

_X_EXPORT Status
XvMCBeginSurface(CX_Display * display,
    XvMCContext * context,
    XvMCSurface * target_surface,
    XvMCSurface * past_surface,
    XvMCSurface * future_surface, const XvMCMpegControl * control)
{
    ViaXvMCSurface *targS, *futS, *pastS;
    ViaXvMCContext *pViaXvMC;
    int hadDecoderLast;
    CARD32 timeStamp;

    if ((display == NULL) || (context == NULL) || (target_surface == NULL)) {
        return BadValue;
    }

    pViaXvMC = context->privData;

    ppthread_mutex_lock(&pViaXvMC->ctxMutex);
    if (grabDecoder(pViaXvMC, &hadDecoderLast)) {
        ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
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
            timeStamp = viaDMATimeStampLowLevel(pViaXvMC->xl);
            if (flushXvMCLowLevel(pViaXvMC->xl)) {
                releaseDecoder(pViaXvMC, 0);
                ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
                return BadAlloc;
            }
            pViaXvMC->timeStamp = timeStamp;
        } else {
            timeStamp = pViaXvMC->timeStamp;
        }
        setAGPSyncLowLevel(pViaXvMC->xl, 1, timeStamp);
    }

    if (!hadDecoderLast || !pViaXvMC->decoderOn) {
        pViaXvMC->intraLoaded = 0;
        pViaXvMC->nonIntraLoaded = 0;
    }

    viaMpegReset(pViaXvMC->xl);

    targS = (ViaXvMCSurface *) target_surface->privData;
    futS = NULL;
    pastS = NULL;

    pViaXvMC->rendSurf[0] = targS->srfNo | VIA_XVMC_VALID;
    if (future_surface) {
        futS = (ViaXvMCSurface *) future_surface->privData;
        futS->needsSync = 0;
    }
    if (past_surface) {
        pastS = (ViaXvMCSurface *) past_surface->privData;
        pastS->needsSync = 0;
    }

    targS->progressiveSequence = (control->flags & XVMC_PROGRESSIVE_SEQUENCE);
    targS->topFieldFirst = (control->flags & XVMC_TOP_FIELD_FIRST);
    targS->privSubPic = NULL;

    viaMpegSetSurfaceStride(pViaXvMC->xl, pViaXvMC);

    viaMpegSetFB(pViaXvMC->xl, 0, yOffs(targS), uOffs(targS), vOffs(targS));
    if (past_surface) {
        viaMpegSetFB(pViaXvMC->xl, 1, yOffs(pastS), uOffs(pastS),
            vOffs(pastS));
    } else {
        viaMpegSetFB(pViaXvMC->xl, 1, 0, 0, 0);
    }

    if (future_surface) {
        viaMpegSetFB(pViaXvMC->xl, 2, yOffs(futS), uOffs(futS), vOffs(futS));
    } else {
        viaMpegSetFB(pViaXvMC->xl, 2, 0, 0, 0);
    }

    viaMpegBeginPicture(pViaXvMC->xl, pViaXvMC, context->width,
        context->height, control);
    flushPCIXvMCLowLevel(pViaXvMC->xl);
    targS->needsSync = 1;
    targS->syncMode = LL_MODE_DECODER_IDLE;
    pViaXvMC->decoderOn = 1;
    ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
    return Success;
}

_X_EXPORT Status
XvMCSyncSurface(CX_Display * display, XvMCSurface * surface)
{
    ViaXvMCSurface *pViaSurface;
    ViaXvMCContext *pViaXvMC;
    unsigned i;

    if ((display == NULL) || (surface == NULL)) {
        return BadValue;
    }
    if (surface->privData == NULL) {
        return (error_base + XvMCBadSurface);
    }

    pViaSurface = (ViaXvMCSurface *) surface->privData;
    pViaXvMC = pViaSurface->privContext;

    if (pViaXvMC == NULL) {
        return (error_base + XvMCBadSurface);
    }

    ppthread_mutex_lock(&pViaXvMC->ctxMutex);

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
            ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
            return Success;
        }

        if (syncXvMCLowLevel(pViaXvMC->xl, syncMode, 1,
                pViaSurface->timeStamp)) {
            ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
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

    ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
    return Success;
}

_X_EXPORT Status
XvMCLoadQMatrix(CX_Display * display, XvMCContext * context,
    const XvMCQMatrix * qmx)
{
    ViaXvMCContext * pViaXvMC;

    if ((display == NULL) || (context == NULL)) {
        return BadValue;
    }
    if (NULL == (pViaXvMC = context->privData)) {
        return (error_base + XvMCBadContext);
    }

    ppthread_mutex_lock(&pViaXvMC->ctxMutex);
    if (qmx->load_intra_quantiser_matrix) {
        memcpy(pViaXvMC->intra_quantiser_matrix,
            qmx->intra_quantiser_matrix, sizeof(qmx->intra_quantiser_matrix));
        pViaXvMC->intraLoaded = 0;
    }

    if (qmx->load_non_intra_quantiser_matrix) {
        memcpy(pViaXvMC->non_intra_quantiser_matrix,
            qmx->non_intra_quantiser_matrix,
            sizeof(qmx->non_intra_quantiser_matrix));
        pViaXvMC->nonIntraLoaded = 0;
    }

    if (qmx->load_chroma_intra_quantiser_matrix) {
        memcpy(pViaXvMC->chroma_intra_quantiser_matrix,
            qmx->chroma_intra_quantiser_matrix,
            sizeof(qmx->chroma_intra_quantiser_matrix));
        pViaXvMC->chromaIntraLoaded = 0;
    }

    if (qmx->load_chroma_non_intra_quantiser_matrix) {
        memcpy(pViaXvMC->chroma_non_intra_quantiser_matrix,
            qmx->chroma_non_intra_quantiser_matrix,
            sizeof(qmx->chroma_non_intra_quantiser_matrix));
        pViaXvMC->chromaNonIntraLoaded = 0;
    }
    ppthread_mutex_unlock(&pViaXvMC->ctxMutex);

    return Success;
}

/*
 * Below, we provide functions unusable for this implementation, but for
 * standard completeness.
 */

_X_EXPORT Status XvMCRenderSurface
    (CX_Display * display,
    XvMCContext * context,
    unsigned int picture_structure,
    XvMCSurface * target_surface,
    XvMCSurface * past_surface,
    XvMCSurface * future_surface,
    unsigned int flags,
    unsigned int num_macroblocks,
    unsigned int first_macroblock,
    XvMCMacroBlockArray * macroblock_array, XvMCBlockArray * blocks)
{
    return (error_base + XvMCBadContext);
}

_X_EXPORT Status XvMCCreateBlocks
    (CX_Display * display,
    XvMCContext * context, unsigned int num_blocks, XvMCBlockArray * block)
{
    return (error_base + XvMCBadContext);
}

_X_EXPORT Status
XvMCDestroyBlocks(CX_Display * display, XvMCBlockArray * block)
{
    return Success;
}

_X_EXPORT Status XvMCCreateMacroBlocks
    (CX_Display * display,
    XvMCContext * context,
    unsigned int num_blocks, XvMCMacroBlockArray * blocks)
{
    return (error_base + XvMCBadContext);
}

_X_EXPORT Status
XvMCDestroyMacroBlocks(CX_Display * display, XvMCMacroBlockArray * block)
{
    return (error_base + XvMCBadContext);
}

_X_EXPORT Status
XvMCCreateSubpicture(CX_Display * display,
    XvMCContext * context,
    XvMCSubpicture * subpicture,
    unsigned short width, unsigned short height, int xvimage_id)
{
    ViaXvMCContext *pViaXvMC;
    ViaXvMCSubPicture *pViaSubPic;
    int priv_count;
    unsigned *priv_data;
    Status ret;

    if ((subpicture == NULL) || (context == NULL) || (display == NULL)) {
        return BadValue;
    }

    pViaXvMC = (ViaXvMCContext *) context->privData;
    if (pViaXvMC == NULL) {
        return (error_base + XvMCBadContext);
    }

    subpicture->privData = (ViaXvMCSubPicture *)
        malloc(sizeof(ViaXvMCSubPicture));
    if (!subpicture->privData) {
        return BadAlloc;
    }

    ppthread_mutex_lock(&pViaXvMC->ctxMutex);
    subpicture->width = context->width;
    subpicture->height = context->height;
    subpicture->xvimage_id = xvimage_id;
    pViaSubPic = (ViaXvMCSubPicture *) subpicture->privData;

    XLockDisplay(display);
    if ((ret = _xvmc_create_subpicture(display, context, subpicture,
                &priv_count, &priv_data))) {
        XUnlockDisplay(display);
        free(pViaSubPic); subpicture->privData=NULL;
        fprintf(stderr, "Unable to create XvMC Subpicture.\n");
        ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
        return ret;
    }
    XUnlockDisplay(display);

    subpicture->num_palette_entries = VIA_SUBPIC_PALETTE_SIZE;
    subpicture->entry_bytes = 3;
    strncpy(subpicture->component_order, "YUV", 4);
    pViaSubPic->srfNo = priv_data[0];
    pViaSubPic->offset = priv_data[1];
    pViaSubPic->stride = (subpicture->width + 31) & ~31;
    pViaSubPic->privContext = pViaXvMC;
    pViaSubPic->ia44 = (xvimage_id == FOURCC_IA44);
    pViaSubPic->needsSync = 0;

    /* Free data returned from _xvmc_create_subpicture */

    XFree(priv_data);
    ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
    return Success;
}

_X_EXPORT Status
XvMCSetSubpicturePalette(CX_Display * display, XvMCSubpicture * subpicture,
    unsigned char *palette)
{
    ViaXvMCSubPicture *pViaSubPic;
    ViaXvMCContext *pViaXvMC;
    volatile ViaXvMCSAreaPriv *sAPriv;
    unsigned i;
    CARD32 tmp;

    if ((subpicture == NULL) || (display == NULL)) {
        return BadValue;
    }
    if (subpicture->privData == NULL) {
        return (error_base + XvMCBadSubpicture);
    }
    pViaSubPic = (ViaXvMCSubPicture *) subpicture->privData;
    for (i = 0; i < VIA_SUBPIC_PALETTE_SIZE; ++i) {
        tmp = *palette++ << 8;
        tmp |= *palette++ << 16;
        tmp |= *palette++ << 24;
        tmp |= ((i & 0x0f) << 4) | 0x07;
        pViaSubPic->palette[i] = tmp;
    }

    pViaXvMC = pViaSubPic->privContext;
    ppthread_mutex_lock(&pViaXvMC->ctxMutex);
    sAPriv = SAREAPTR(pViaXvMC);
    hwlLock(pViaXvMC->xl, 1);
    setLowLevelLocking(pViaXvMC->xl, 0);

    /*
     * If the subpicture is displaying, Immeadiately update it with the
     * new palette.
     */

    if (sAPriv->XvMCSubPicOn[pViaXvMC->xvMCPort] ==
        (pViaSubPic->srfNo | VIA_XVMC_VALID)) {
        viaVideoSubPictureLocked(pViaXvMC->xl, pViaSubPic);
    }
    flushPCIXvMCLowLevel(pViaXvMC->xl);
    setLowLevelLocking(pViaXvMC->xl, 1);
    hwlUnlock(pViaXvMC->xl, 1);
    ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
    return Success;
}

static int
findOverlap(unsigned width, unsigned height,
    short *dstX, short *dstY,
    short *srcX, short *srcY, unsigned short *areaW, unsigned short *areaH)
{
    int w, h;
    unsigned mWidth, mHeight;

    w = *areaW;
    h = *areaH;

    if ((*dstX >= width) || (*dstY >= height))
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

_X_EXPORT Status
XvMCClearSubpicture(CX_Display * display,
    XvMCSubpicture * subpicture,
    short x,
    short y, unsigned short width, unsigned short height, unsigned int color)
{

    ViaXvMCContext *pViaXvMC;
    ViaXvMCSubPicture *pViaSubPic;
    short dummyX, dummyY;
    unsigned long bOffs;

    if ((subpicture == NULL) || (display == NULL)) {
        return BadValue;
    }
    if (subpicture->privData == NULL) {
        return (error_base + XvMCBadSubpicture);
    }
    pViaSubPic = (ViaXvMCSubPicture *) subpicture->privData;
    pViaXvMC = pViaSubPic->privContext;
    ppthread_mutex_lock(&pViaXvMC->ctxMutex);

    /* Clip clearing area so that it fits inside subpicture. */

    if (findOverlap(subpicture->width, subpicture->height, &x, &y,
            &dummyX, &dummyY, &width, &height)) {
        ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
        return Success;
    }

    bOffs = pViaSubPic->offset + y * pViaSubPic->stride + x;
    viaBlit(pViaXvMC->xl, 8, 0, pViaSubPic->stride, bOffs, pViaSubPic->stride,
        width, height, 1, 1, VIABLIT_FILL, color);
    pViaSubPic->needsSync = 1;
    pViaSubPic->timeStamp = viaDMATimeStampLowLevel(pViaXvMC->xl);
    if (flushXvMCLowLevel(pViaXvMC->xl)) {
        ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
        return BadValue;
    }
    ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
    return Success;
}

_X_EXPORT Status
XvMCCompositeSubpicture(CX_Display * display,
    XvMCSubpicture * subpicture,
    CX_Image * image,
    short srcx,
    short srcy,
    unsigned short width, unsigned short height, short dstx, short dsty)
{

    unsigned i;
    ViaXvMCContext *pViaXvMC;
    ViaXvMCSubPicture *pViaSubPic;
    CARD8 *dAddr, *sAddr;

    if ((subpicture == NULL) || (display == NULL) || (image == NULL)) {
        return BadValue;
    }
    if (NULL == (pViaSubPic = (ViaXvMCSubPicture *) subpicture->privData)) {
        return (error_base + XvMCBadSubpicture);
    }

    pViaXvMC = pViaSubPic->privContext;

    if (image->id != subpicture->xvimage_id)
        return BadMatch;

    ppthread_mutex_lock(&pViaXvMC->ctxMutex);

    /*
     * Clip copy area so that it fits inside subpicture and image.
     */

    if (findOverlap(subpicture->width, subpicture->height,
            &dstx, &dsty, &srcx, &srcy, &width, &height)) {
        ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
        return Success;
    }
    if (findOverlap(image->width, image->height,
            &srcx, &srcy, &dstx, &dsty, &width, &height)) {
        ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
        return Success;
    }

    if (pViaSubPic->needsSync) {
        if (syncXvMCLowLevel(pViaXvMC->xl, LL_MODE_2D, 0,
                pViaSubPic->timeStamp)) {
            ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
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

    ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
    return Success;
}

_X_EXPORT Status
XvMCBlendSubpicture(CX_Display * display,
    XvMCSurface * target_surface,
    XvMCSubpicture * subpicture,
    short subx,
    short suby,
    unsigned short subw,
    unsigned short subh,
    short surfx, short surfy, unsigned short surfw, unsigned short surfh)
{
    ViaXvMCSurface *pViaSurface;
    ViaXvMCSubPicture *pViaSubPic;

    if ((display == NULL) || target_surface == NULL) {
        return BadValue;
    }

    if (subx || suby || surfx || surfy || (subw != surfw) || (subh != surfh)) {
        fprintf(stderr, "ViaXvMC: Only completely overlapping subpicture "
            "supported.\n");
        return BadValue;
    }

    if (NULL == (pViaSurface = target_surface->privData)) {
        return (error_base + XvMCBadSurface);
    }

    if (subpicture) {

        if (NULL == (pViaSubPic = subpicture->privData)) {
            return (error_base + XvMCBadSubpicture);
        }

        pViaSurface->privSubPic = pViaSubPic;
    } else {
        pViaSurface->privSubPic = NULL;
    }
    return Success;
}

_X_EXPORT Status
XvMCBlendSubpicture2(CX_Display * display,
    XvMCSurface * source_surface,
    XvMCSurface * target_surface,
    XvMCSubpicture * subpicture,
    short subx,
    short suby,
    unsigned short subw,
    unsigned short subh,
    short surfx, short surfy, unsigned short surfw, unsigned short surfh)
{
    ViaXvMCSurface *pViaSurface, *pViaSSurface;
    ViaXvMCSubPicture *pViaSubPic;
    ViaXvMCContext *pViaXvMC;

    unsigned width, height;

    if ((display == NULL) || target_surface == NULL || source_surface == NULL) {
        return BadValue;
    }

    if (subx || suby || surfx || surfy || (subw != surfw) || (subh != surfh)) {
        fprintf(stderr, "ViaXvMC: Only completely overlapping subpicture "
            "supported.\n");
        return BadMatch;
    }

    if (NULL == (pViaSurface = target_surface->privData)) {
        return (error_base + XvMCBadSurface);
    }

    if (NULL == (pViaSSurface = source_surface->privData)) {
        return (error_base + XvMCBadSurface);
    }
    pViaXvMC = pViaSurface->privContext;
    width = pViaSSurface->width;
    height = pViaSSurface->height;
    if (width != pViaSurface->width || height != pViaSSurface->height) {
        return BadMatch;
    }

    if (XvMCSyncSurface(display, source_surface)) {
        return BadValue;
    }

    ppthread_mutex_lock(&pViaXvMC->ctxMutex);
    viaBlit(pViaXvMC->xl, 8, yOffs(pViaSSurface), pViaSSurface->yStride,
        yOffs(pViaSurface), pViaSurface->yStride,
        width, height, 1, 1, VIABLIT_COPY, 0);
    flushPCIXvMCLowLevel(pViaXvMC->xl);
    if (pViaXvMC->chipId != PCI_CHIP_VT3259) {

        /*
         * YV12 Chroma blit.
         */

        viaBlit(pViaXvMC->xl, 8, uOffs(pViaSSurface),
            pViaSSurface->yStride >> 1, uOffs(pViaSurface),
            pViaSurface->yStride >> 1, width >> 1, height >> 1, 1, 1,
            VIABLIT_COPY, 0);
        flushPCIXvMCLowLevel(pViaXvMC->xl);
        viaBlit(pViaXvMC->xl, 8, vOffs(pViaSSurface),
            pViaSSurface->yStride >> 1, vOffs(pViaSurface),
            pViaSurface->yStride >> 1, width >> 1, height >> 1, 1, 1,
            VIABLIT_COPY, 0);
    } else {

        /*
         * NV12 Chroma blit.
         */

        viaBlit(pViaXvMC->xl, 8, vOffs(pViaSSurface), pViaSSurface->yStride,
            vOffs(pViaSurface), pViaSurface->yStride,
            width, height >> 1, 1, 1, VIABLIT_COPY, 0);
    }
    pViaSurface->needsSync = 1;
    pViaSurface->syncMode = LL_MODE_2D;
    pViaSurface->timeStamp = viaDMATimeStampLowLevel(pViaXvMC->xl);
    if (flushXvMCLowLevel(pViaXvMC->xl)) {
        ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
        return BadValue;
    }
    if (subpicture) {

        if (NULL == (pViaSubPic = subpicture->privData)) {
            ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
            return (error_base + XvMCBadSubpicture);
        }

        pViaSurface->privSubPic = pViaSubPic;
    } else {
        pViaSurface->privSubPic = NULL;
    }
    ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
    return Success;
}

_X_EXPORT Status
XvMCSyncSubpicture(CX_Display * display, XvMCSubpicture * subpicture)
{
    ViaXvMCSubPicture *pViaSubPic;
    ViaXvMCContext *pViaXvMC;
    Status retVal = 0;

    if ((display == NULL) || subpicture == NULL) {
        return BadValue;
    }
    if (NULL == (pViaSubPic = subpicture->privData)) {
        return (error_base + XvMCBadSubpicture);
    }

    pViaXvMC = pViaSubPic->privContext;
    ppthread_mutex_lock(&pViaXvMC->ctxMutex);
    if (pViaSubPic->needsSync) {
        if (syncXvMCLowLevel(pViaXvMC->xl, LL_MODE_2D,
                0, pViaSubPic->timeStamp)) {
            retVal = BadValue;
        }
        pViaSubPic->needsSync = 0;
    }
    ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
    return retVal;
}

_X_EXPORT Status
XvMCFlushSubpicture(CX_Display * display, XvMCSubpicture * subpicture)
{
    ViaXvMCSubPicture *pViaSubPic;

    if ((display == NULL) || subpicture == NULL) {
        return BadValue;
    }
    if (NULL == (pViaSubPic = subpicture->privData)) {
        return (error_base + XvMCBadSubpicture);
    }

    return Success;
}

_X_EXPORT Status
XvMCDestroySubpicture(CX_Display * display, XvMCSubpicture * subpicture)
{
    ViaXvMCSubPicture *pViaSubPic;
    ViaXvMCContext *pViaXvMC;
    volatile ViaXvMCSAreaPriv *sAPriv;

    if ((display == NULL) || subpicture == NULL) {
        return BadValue;
    }
    if (NULL == (pViaSubPic = subpicture->privData)) {
        return (error_base + XvMCBadSubpicture);
    }
    pViaXvMC = pViaSubPic->privContext;
    ppthread_mutex_lock(&pViaXvMC->ctxMutex);

    sAPriv = SAREAPTR(pViaXvMC);
    hwlLock(pViaXvMC->xl, 1);
    setLowLevelLocking(pViaXvMC->xl, 0);
    if (sAPriv->XvMCSubPicOn[pViaXvMC->xvMCPort] ==
        (pViaSubPic->srfNo | VIA_XVMC_VALID)) {
        viaVideoSubPictureOffLocked(pViaXvMC->xl);
        sAPriv->XvMCSubPicOn[pViaXvMC->xvMCPort] = 0;
    }
    flushPCIXvMCLowLevel(pViaXvMC->xl);
    setLowLevelLocking(pViaXvMC->xl, 1);
    hwlUnlock(pViaXvMC->xl, 1);

    XLockDisplay(display);
    _xvmc_destroy_subpicture(display, subpicture);
    XUnlockDisplay(display);

    free(pViaSubPic); subpicture->privData=NULL;
    subpicture->privData = NULL;
    ppthread_mutex_unlock(&pViaXvMC->ctxMutex);

    return Success;
}

_X_EXPORT Status
XvMCGetSubpictureStatus(CX_Display * display, XvMCSubpicture * subpic, int *stat)
{
    ViaXvMCSubPicture *pViaSubPic;
    ViaXvMCContext *pViaXvMC;
    volatile ViaXvMCSAreaPriv *sAPriv;

    if ((display == NULL) || subpic == NULL) {
        return BadValue;
    }
    if (NULL == (pViaSubPic = subpic->privData)) {
        return (error_base + XvMCBadSubpicture);
    }
    if (stat) {
        *stat = 0;
        pViaXvMC = pViaSubPic->privContext;
        sAPriv = SAREAPTR(pViaXvMC);
        if (sAPriv->XvMCSubPicOn[pViaXvMC->xvMCPort] ==
            (pViaSubPic->srfNo | VIA_XVMC_VALID))
            *stat |= XVMC_DISPLAYING;
    }
    return Success;
}

_X_EXPORT Status
XvMCFlushSurface(CX_Display * display, XvMCSurface * surface)
{
    ViaXvMCSurface *pViaSurface;
    ViaXvMCContext *pViaXvMC;
    Status ret;

    if ((display == NULL) || surface == NULL) {
        return BadValue;
    }
    if (NULL == (pViaSurface = surface->privData)) {
        return (error_base + XvMCBadSurface);
    }

    pViaXvMC = pViaSurface->privContext;
    ppthread_mutex_lock(&pViaXvMC->ctxMutex);
    if (pViaSurface->needsSync)
        pViaSurface->timeStamp = pViaXvMC->timeStamp =
            viaDMATimeStampLowLevel(pViaXvMC->xl);
    ret = (flushXvMCLowLevel(pViaXvMC->xl)) ? BadValue : Success;
    if (pViaXvMC->rendSurf[0] == (pViaSurface->srfNo | VIA_XVMC_VALID)) {
        hwlLock(pViaXvMC->xl, 0);
        pViaXvMC->haveDecoder = 0;
        releaseDecoder(pViaXvMC, 0);
        hwlUnlock(pViaXvMC->xl, 0);
    }
    ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
    return ret;
}

_X_EXPORT Status
XvMCGetSurfaceStatus(CX_Display * display, XvMCSurface * surface, int *stat)
{
    ViaXvMCSurface *pViaSurface;
    ViaXvMCContext *pViaXvMC;
    volatile ViaXvMCSAreaPriv *sAPriv;
    unsigned i;
    int ret = 0;

    if ((display == NULL) || surface == NULL) {
        return BadValue;
    }
    if (NULL == (pViaSurface = surface->privData)) {
        return (error_base + XvMCBadSurface);
    }
    if (stat) {
        *stat = 0;
        pViaXvMC = pViaSurface->privContext;
        ppthread_mutex_lock(&pViaXvMC->ctxMutex);
        sAPriv = SAREAPTR(pViaXvMC);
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
        ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
    }
    return ret;
}

_X_EXPORT XF86AttributeRec *
XvMCQueryAttributes(CX_Display * display, XvMCContext * context, int *number)
{
    ViaXvMCContext *pViaXvMC;
    XF86AttributeRec *ret;
    unsigned long siz;

    *number = 0;
    if ((display == NULL) || (context == NULL)) {
        return NULL;
    }

    if (NULL == (pViaXvMC = context->privData)) {
        return NULL;
    }

    ppthread_mutex_lock(&pViaXvMC->ctxMutex);
    if (NULL != (ret = (XF86AttributeRec *)
            malloc(siz = VIA_NUM_XVMC_ATTRIBUTES * sizeof(XF86AttributeRec)))) {
        memcpy(ret, pViaXvMC->attribDesc, siz);
        *number = VIA_NUM_XVMC_ATTRIBUTES;
    }
    ppthread_mutex_unlock(&pViaXvMC->ctxMutex);

    return ret;
}

_X_EXPORT Status
XvMCSetAttribute(CX_Display * display,
    XvMCContext * context, Atom attribute, int value)
{
    int found;
    unsigned i;
    ViaXvMCContext *pViaXvMC;
    ViaXvMCCommandBuffer buf;

    if ((display == NULL) || (context == NULL)) {
        return (error_base + XvMCBadContext);
    }

    if (NULL == (pViaXvMC = context->privData)) {
        return (error_base + XvMCBadContext);
    }

    ppthread_mutex_lock(&pViaXvMC->ctxMutex);

    found = 0;
    for (i = 0; i < pViaXvMC->attrib.numAttr; ++i) {
        if (attribute == pViaXvMC->attrib.attributes[i].attribute) {
            if ((!(pViaXvMC->attribDesc[i].flags & XvSettable)) ||
                value < pViaXvMC->attribDesc[i].min_value ||
                value > pViaXvMC->attribDesc[i].max_value) {
                ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
                return BadValue;
            }
            pViaXvMC->attrib.attributes[i].value = value;
            found = 1;
            pViaXvMC->attribChanged = 1;
            break;
        }
    }
    if (!found) {
        ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
        return BadMatch;
    }
    if (pViaXvMC->haveXv) {
        buf.command = VIA_XVMC_COMMAND_ATTRIBUTES;
        pViaXvMC->xvImage->data = (char *)&buf;
        buf.ctxNo = pViaXvMC->ctxNo | VIA_XVMC_VALID;
        buf.attrib = pViaXvMC->attrib;
        XLockDisplay(display);
        pViaXvMC->attribChanged =
            XvPutImage(display, pViaXvMC->port, pViaXvMC->draw,
            pViaXvMC->gc, pViaXvMC->xvImage, 0, 0, 1, 1, 0, 0, 1, 1);
        XUnlockDisplay(display);
    }
    ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
    return Success;
}

_X_EXPORT Status
XvMCGetAttribute(CX_Display * display,
    XvMCContext * context, Atom attribute, int *value)
{
    int found;
    unsigned i;
    ViaXvMCContext *pViaXvMC;

    if ((display == NULL) || (context == NULL)) {
        return (error_base + XvMCBadContext);
    }

    if (NULL == (pViaXvMC = context->privData)) {
        return (error_base + XvMCBadContext);
    }

    ppthread_mutex_lock(&pViaXvMC->ctxMutex);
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
    ppthread_mutex_unlock(&pViaXvMC->ctxMutex);

    if (!found)
        return BadMatch;
    return Success;
}

_X_EXPORT Status
XvMCHideSurface(CX_Display * display, XvMCSurface * surface)
{

    ViaXvMCSurface *pViaSurface;
    ViaXvMCContext *pViaXvMC;
    ViaXvMCSubPicture *pViaSubPic;
    volatile ViaXvMCSAreaPriv *sAPriv;
    ViaXvMCCommandBuffer buf;
    Status ret;

    if ((display == NULL) || (surface == NULL)) {
        return BadValue;
    }
    if (NULL == (pViaSurface = surface->privData)) {
        return (error_base + XvMCBadSurface);
    }
    if (NULL == (pViaXvMC = pViaSurface->privContext)) {
        return (error_base + XvMCBadContext);
    }

    ppthread_mutex_lock(&pViaXvMC->ctxMutex);
    if (!pViaXvMC->haveXv) {
        ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
        return Success;
    }

    sAPriv = SAREAPTR(pViaXvMC);
    hwlLock(pViaXvMC->xl, 1);

    if (sAPriv->XvMCDisplaying[pViaXvMC->xvMCPort] !=
        (pViaSurface->srfNo | VIA_XVMC_VALID)) {
        hwlUnlock(pViaXvMC->xl, 1);
        ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
        return Success;
    }
    setLowLevelLocking(pViaXvMC->xl, 0);
    if (NULL != (pViaSubPic = pViaSurface->privSubPic)) {
        if (sAPriv->XvMCSubPicOn[pViaXvMC->xvMCPort] ==
            (pViaSubPic->srfNo | VIA_XVMC_VALID)) {
            sAPriv->XvMCSubPicOn[pViaXvMC->xvMCPort] &= ~VIA_XVMC_VALID;
            viaVideoSubPictureOffLocked(pViaXvMC->xl);
        }
    }
    flushPCIXvMCLowLevel(pViaXvMC->xl);
    setLowLevelLocking(pViaXvMC->xl, 1);
    hwlUnlock(pViaXvMC->xl, 1);

    buf.command = VIA_XVMC_COMMAND_UNDISPLAY;
    buf.ctxNo = pViaXvMC->ctxNo | VIA_XVMC_VALID;
    buf.srfNo = pViaSurface->srfNo | VIA_XVMC_VALID;
    pViaXvMC->xvImage->data = (char *)&buf;
    if ((ret = XvPutImage(display, pViaXvMC->port, pViaXvMC->draw,
                pViaXvMC->gc, pViaXvMC->xvImage, 0, 0, 1, 1, 0, 0, 1, 1))) {
        fprintf(stderr, "XvMCPutSurface: Hiding overlay failed.\n");
        ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
        return ret;
    }
    ppthread_mutex_unlock(&pViaXvMC->ctxMutex);
    return Success;
}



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
drawStamp(volatile drm_sarea_t * pSarea, int index)
{
    return index >= 0 && index < SAREA_MAX_DRAWABLES ? pSarea->drawableTable[index].stamp : 0;
}

int
getDRIDrawableInfoLocked(void *drawHash, CX_Display * display, int screen,
    CX_Drawable draw, unsigned lockFlags, int drmFD, drm_context_t drmContext,
    drmAddress sarea, Bool updateInfo, drawableInfo ** info,
    unsigned long infoSize)
{
    drawableInfo *drawInfo;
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
        if (!uniDRICreateDrawable(display, screen, draw, &drmDraw)) {
            DRM_LOCK(drmFD, &pSarea->lock, drmContext, lockFlags);
            return 1;
        }
        DRM_LOCK(drmFD, &pSarea->lock, drmContext, lockFlags);

        drawInfo = (drawableInfo *) calloc(1, infoSize);
        if (!drawInfo) {
            uniDRIDestroyDrawable(display, screen, draw); return 1;
        }

        drawInfo->drmDraw = drmDraw;
        drawInfo->stamp = 0;
        drawInfo->clipFront = 0;
        drawInfo->clipBack = 0;

        if (NXD_drmHashInsert(drawHash, (unsigned long)draw, drawInfo)) {
            free(drawInfo); uniDRIDestroyDrawable(display, screen, draw); return 1;
        }

    } else {
        drawInfo = res;
    }

    drawInfo->touched = FALSE;
    if (drawInfo->index >= SAREA_MAX_DRAWABLES) return 1;
    while (!drawInfo->clipFront
        || drawInfo->stamp != drawStamp(pSarea, drawInfo->index)) {

        /*
         * The drawable has been touched since we last got info about it.
         * obtain new info from the X server.
         */

        if (++attempts > 50000 || !CX_draw_ready(display)) return 1;
        drawInfo->touched = TRUE;

        if (updateInfo || !drawInfo->clipFront) {
            DRM_UNLOCK(drmFD, &pSarea->lock, drmContext);

            ret = uniDRIGetDrawableInfo(display, screen, draw,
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
                uniDRIDestroyDrawable(display, screen, draw);
                DRM_LOCK(drmFD, &pSarea->lock, drmContext, lockFlags);

                return 1;
            }

            if (drawInfo->stamp != drawStamp(pSarea, drawInfo->index)) {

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
            drawInfo->stamp = drawStamp(pSarea, drawInfo->index);
        }
    }
    if (!CX_draw_ready(display)) return 1;
    *info = drawInfo;
    return 0;
}

void
driDestroyHashContents(void *drawHash)
{
    unsigned long key;
    void *content;
    drawableInfo *drawInfo;

    if (NXD_drmHashFirst(drawHash, &key, &content) < 1)
        return;
    drawInfo = (drawableInfo *) content;
    if (drawInfo->clipBack)
        XFree(drawInfo->clipBack);
    if (drawInfo->clipFront && drawInfo->clipFront != (void *)~0UL)
        XFree(drawInfo->clipFront);
    free(drawInfo);
    while (NXD_drmHashNext(drawHash, &key, &content) == 1) {
        drawInfo = (drawableInfo *) content;
        if (drawInfo->clipBack)
            XFree(drawInfo->clipBack);
        if (drawInfo->clipFront && drawInfo->clipFront != (void *)~0UL)
            XFree(drawInfo->clipFront);
        free(drawInfo);
    }

    return;
}

/*****************************************************************************
 * VIA Unichrome XvMC extension client lib.
 *
 * Copyright (c) 2004 Thomas Hellström. All rights reserved.
 * Copyright (c) 2003 Andreas Robinson. All rights reserved.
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

/*
 * Low-level functions that deal directly with the hardware. In the future,
 * these functions might be implemented in a kernel module. Also, some of them
 * would benefit from DMA.
 *
 * Authors:
 *  Andreas Robinson 2003. (Initial decoder interface functions).
 *  Thomas Hellstrom 2004, 2005 (Blitting functions, AGP and locking, Unichrome Pro Video AGP).
 *  Ivor Hewitt 2005 (Unichrome Pro modifications and merging).
 */

/* IH
 * I've left the proReg or-ing in case we need/want to implement the V1/V3
 * register toggle too, which also moves the register locations.
 * The CN400 has dual mpeg decoders, not sure at the moment whether these
 * are also operated through independent registers also.
 */

#undef VIDEO_DMA
#define HQV_USE_IRQ
#define UNICHROME_PRO


typedef enum
{ ll_init, ll_agpBuf, ll_pciBuf, ll_timeStamp, ll_llBuf }
LLState;

typedef struct
{
    drm_via_mem_t mem;
    unsigned offset;
    unsigned stride;
    unsigned height;
} LowLevelBuffer;

struct _XvMCLowLevel;

typedef struct CX__ViaCommandBuffer
{
    CARD32 *buf;
    CARD32 waitFlags;
    unsigned pos;
    unsigned bufSize;
    int mode;
    int header_start;
    int rindex;
    void (*flushFunc) (struct CX__ViaCommandBuffer * cb,
        struct _XvMCLowLevel * xl);
} CX_ViaCommandBuffer;

typedef struct _XvMCLowLevel
{
    CX_ViaCommandBuffer agpBuf, pciBuf, *videoBuf;
    int use_agp;
    int fd;
    drm_context_t *drmcontext;
    drmLockPtr hwLock;
    drmAddress mmioAddress;
    drmAddress fbAddress;
    unsigned fbStride;
    unsigned fbDepth;
    unsigned width;
    unsigned height;
    int performLocking;
    unsigned errors;
    drm_via_mem_t tsMem;
    CARD32 tsOffset;
    volatile CARD32 *tsP;
    CARD32 curTimeStamp;
    CARD32 lastReadTimeStamp;
    int agpSync;
    CARD32 agpSyncTimeStamp;
    unsigned chipId;

    /*
     * Data for video-engine less display
     */

    XvMCRegion sRegion;
    XvMCRegion dRegion;
    LowLevelBuffer scale;
    LowLevelBuffer back;
    Bool downScaling;
    CARD32 downScaleW;
    CARD32 downScaleH;
    CARD32 upScaleW;
    CARD32 upScaleH;
    unsigned fetch;
    unsigned line;
    LLState state;
} XvMCLowLevel;

/*
 * For Other architectures than i386 these might have to be modified for
 * bigendian etc.
 */

#define MPEGIN(xl, reg) CX_read((xl), 0xc00+(reg))

#define VIDIN(xl, reg) CX_read((xl), (reg))

#define REGIN(xl, reg) CX_read((xl), (reg))

#define HQV_CONTROL             0x3D0
#define HQV_SRC_OFFSET          0x3CC
#define HQV_SRC_STARTADDR_Y     0x3D4
#define HQV_SRC_STARTADDR_U     0x3D8
#define HQV_SRC_STARTADDR_V     0x3DC
#define HQV_MINIFY_DEBLOCK      0x3E8

#define REG_HQV1_INDEX      0x00001000

#define HQV_SW_FLIP         0x00000010
#define HQV_FLIP_STATUS     0x00000001
#define HQV_SUBPIC_FLIP     0x00008000
#define HQV_FLIP_ODD        0x00000020
#define HQV_DEINTERLACE     0x00010000
#define HQV_FIELD_2_FRAME   0x00020000
#define HQV_FRAME_2_FIELD   0x00040000
#define HQV_FIELD_UV        0x00100000
#define HQV_DEBLOCK_HOR     0x00008000
#define HQV_DEBLOCK_VER     0x80000000
#define HQV_YUV420          0xC0000000
#define HQV_YUV422          0x80000000
#define HQV_ENABLE          0x08000000
#define HQV_GEN_IRQ         0x00000080

#define HQV_SCALE_ENABLE    0x00000800
#define HQV_SCALE_DOWN      0x00001000

#define V_COMPOSE_MODE          0x298
#define V1_COMMAND_FIRE         0x80000000
#define V3_COMMAND_FIRE         0x40000000

/* SUBPICTURE Registers */
#define SUBP_CONTROL_STRIDE     0x3C0
#define SUBP_STARTADDR          0x3C4
#define RAM_TABLE_CONTROL       0x3C8
#define RAM_TABLE_READ          0x3CC

/* SUBP_CONTROL_STRIDE              0x3c0 */
#define SUBP_HQV_ENABLE             0x00010000
#define SUBP_IA44                   0x00020000
#define SUBP_AI44                   0x00000000
#define SUBP_STRIDE_MASK            0x00001fff
#define SUBP_CONTROL_MASK           0x00070000

/* RAM_TABLE_CONTROL                0x3c8 */
#define RAM_TABLE_RGB_ENABLE        0x00000007

#define VIA_REG_STATUS          0x400
#define VIA_REG_GEMODE          0x004
#define VIA_REG_SRCBASE         0x030
#define VIA_REG_DSTBASE         0x034
#define VIA_REG_PITCH           0x038
#define VIA_REG_SRCCOLORKEY     0x01C
#define VIA_REG_KEYCONTROL      0x02C
#define VIA_REG_SRCPOS          0x008
#define VIA_REG_DSTPOS          0x00C
#define VIA_REG_GECMD           0x000
#define VIA_REG_DIMENSION       0x010  /* width and height */
#define VIA_REG_FGCOLOR         0x018

#define VIA_VR_QUEUE_BUSY       0x00020000      /* Virtual Queue is busy */
#define VIA_CMD_RGTR_BUSY       0x00000080      /* Command Regulator is busy */
#define VIA_2D_ENG_BUSY         0x00000002      /* 2D Engine is busy */
#define VIA_3D_ENG_BUSY         0x00000001      /* 3D Engine is busy */
#define VIA_GEM_8bpp            0x00000000
#define VIA_GEM_16bpp           0x00000100
#define VIA_GEM_32bpp           0x00000300
#define VIA_GEC_BLT             0x00000001
#define VIA_PITCH_ENABLE        0x80000000
#define VIA_GEC_INCX            0x00000000
#define VIA_GEC_DECY            0x00004000
#define VIA_GEC_INCY            0x00000000
#define VIA_GEC_DECX            0x00008000
#define VIA_GEC_FIXCOLOR_PAT    0x00002000

#define VIA_BLIT_CLEAR 0x00
#define VIA_BLIT_COPY 0xCC
#define VIA_BLIT_FILL 0xF0
#define VIA_BLIT_SET 0xFF

#define VIA_SYNCWAITTIMEOUT 50000      /* Might be a bit conservative */
#define VIA_DMAWAITTIMEOUT 150000
#define VIA_VIDWAITTIMEOUT 50000
#define VIA_XVMC_DECODERTIMEOUT 50000  /*(microseconds) */

#define VIA_AGP_HEADER5 0xFE040000
#define VIA_AGP_HEADER6 0xFE050000

typedef struct
{
    CARD32 data;
    Bool set;
} HQVRegister;

#define H1_ADDR(val) (((val) >> 2) | 0xF0000000)
#define WAITFLAGS(cb, flags)                    \
    (cb)->waitFlags |= (flags)
#define BEGIN_RING_AGP(cb, xl, size)                                    \
    do {                                                                \
        if ((cb)->pos > ((cb)->bufSize-(size))) {                       \
            cb->flushFunc(cb, xl); if(CX_failed())return;                                       \
        }                                                               \
    } while(0)
#define OUT_RING_AGP(cb, val) do{                       \
        if(CX_failed() || (cb)->pos >= (cb)->bufSize){CX_fail();return;} (cb)->buf[(cb)->pos++] = (val);        \
  } while(0);

#define OUT_RING_QW_AGP(cb, val1, val2)                 \
    do {                                                \
        if(CX_failed() || (cb)->pos > (cb)->bufSize-2){CX_fail();return;} (cb)->buf[(cb)->pos++] = (val1);      \
        (cb)->buf[(cb)->pos++] = (val2);        \
    } while (0)

#define BEGIN_HEADER5_AGP(cb, xl, index)        \
    do {                                        \
        BEGIN_RING_AGP(cb, xl, 8);              \
        (cb)->mode = VIA_AGP_HEADER5;           \
        (cb)->rindex = (index);                 \
        (cb)->header_start = (cb)->pos;         \
        (cb)->pos += 4;                         \
    } while (0)

#define BEGIN_HEADER6_AGP(cb, xl)               \
    do {                                        \
        BEGIN_RING_AGP(cb, xl, 8);              \
        (cb)->mode = VIA_AGP_HEADER6;   \
        (cb)->header_start = (cb)->pos; \
        (cb)->pos += 4;                 \
    } while (0)

#define BEGIN_HEADER5_DATA(cb, xl, size, index)                         \
    do {                                                                \
        if ((cb)->pos > ((cb)->bufSize - ((size) + 16))) {              \
            cb->flushFunc(cb, xl); if(CX_failed())return;                                       \
            BEGIN_HEADER5_AGP(cb, xl, index);                           \
        } else if ((cb)->mode && (((cb)->mode != VIA_AGP_HEADER5) ||    \
                                  ((cb)->rindex != index))) {           \
            finish_header_agp(cb);                                      \
            BEGIN_HEADER5_AGP((cb), xl, (index));                       \
        } else if (cb->mode != VIA_AGP_HEADER5) {                       \
            BEGIN_HEADER5_AGP((cb), xl, (index));                       \
        }                                                               \
    }while(0)

#define BEGIN_HEADER6_DATA(cb, xl, size)                                \
    do{                                                                 \
        if ((cb)->pos > (cb->bufSize-(((size) << 1) + 16))) {           \
            cb->flushFunc(cb, xl); if(CX_failed())return;                                       \
            BEGIN_HEADER6_AGP(cb, xl);                                  \
        } else  if ((cb)->mode && ((cb)->mode != VIA_AGP_HEADER6)) {    \
            finish_header_agp(cb);                                      \
            BEGIN_HEADER6_AGP(cb, xl);                                  \
        }                                                               \
        else if ((cb->mode != VIA_AGP_HEADER6)) {                       \
            BEGIN_HEADER6_AGP(cb, (xl));                                \
        }                                                               \
    }while(0)

#define HQV_SHADOW_BASE 0x3CC
#define HQV_SHADOW_SIZE 13

#define SETHQVSHADOW(shadow, offset, value)                             \
    do {                                                                \
        HQVRegister *r = (shadow) + (((offset) - HQV_SHADOW_BASE) >> 2); \
        r->data = (value);                                              \
        r->set = TRUE;                                                  \
    } while(0)

#define GETHQVSHADOW(shadow, offset)  ((shadow)[(offset - HQV_SHADOW_BASE) >> 2].data)

#define LL_HW_LOCK(xl)                                                  \
    do {                                                                \
        DRM_LOCK((xl)->fd,(xl)->hwLock,*(xl)->drmcontext,0);            \
    } while(0);
#define LL_HW_UNLOCK(xl)                                        \
    do {                                                        \
        DRM_UNLOCK((xl)->fd,(xl)->hwLock,*(xl)->drmcontext);    \
    } while(0);

static HQVRegister hqvShadow[HQV_SHADOW_SIZE];

static void
initHQVShadow(HQVRegister * r)
{
    int i;

    for (i = 0; i < HQV_SHADOW_SIZE; ++i) {
        r->data = 0;
        r++->set = FALSE;
    }
}

#if 0
static void
setHQVHWDeinterlacing(HQVRegister * shadow, Bool on, Bool motionDetect,
    CARD32 stride, CARD32 height)
{
    CARD32 tmp = GETHQVSHADOW(shadow, 0x3E4);

    if (!on) {
        tmp &= ~((1 << 0) | (1 << 12) | (1 << 27) | (1 << 31));
        SETHQVSHADOW(shadow, 0x3E4, tmp);
        return;
    }

    tmp = (1 << 31) |
        (4 << 28) |
        (1 << 27) |
        (3 << 25) | (1 << 18) | (2 << 14) | (8 << 8) | (8 << 1) | (1 << 0);

    if (motionDetect)
        tmp |= (1 << 12);

    SETHQVSHADOW(shadow, 0x3E4, tmp);

    tmp = GETHQVSHADOW(shadow, 0x3DC);
    tmp |= (stride * height * 1536) / 1024 & 0x7ff;

    SETHQVSHADOW(shadow, 0x3DC, tmp);

    tmp = GETHQVSHADOW(shadow, 0x3D0);
    tmp |= (1 << 23);

    SETHQVSHADOW(shadow, 0x3D0, tmp);
}

#endif

static void
setHQVDeblocking(HQVRegister * shadow, Bool on, Bool lowPass)
{
    CARD32 tmp = GETHQVSHADOW(shadow, 0x3DC);

    if (!on) {
        tmp &= ~(1 << 27);
        SETHQVSHADOW(shadow, 0x3DC, tmp);
        return;
    }

    tmp |= (8 << 16) | (1 << 27);
    if (lowPass)
        tmp |= (1 << 26);
    SETHQVSHADOW(shadow, 0x3DC, tmp);

    tmp = GETHQVSHADOW(shadow, 0x3D4);
    tmp |= (6 << 27);
    SETHQVSHADOW(shadow, 0x3D4, tmp);

    tmp = GETHQVSHADOW(shadow, 0x3D8);
    tmp |= ((CARD32)19 << 27);
    SETHQVSHADOW(shadow, 0x3D8, tmp);
}

static void
setHQVStartAddress(HQVRegister * shadow, unsigned yOffs, unsigned uOffs,
    unsigned stride, unsigned format)
{
    CARD32 tmp = GETHQVSHADOW(shadow, 0x3D4);

    tmp |= yOffs & 0x03FFFFF0;
    SETHQVSHADOW(shadow, 0x3D4, tmp);
    tmp = GETHQVSHADOW(shadow, 0x3D8);
    tmp |= uOffs & 0x03FFFFF0;
    SETHQVSHADOW(shadow, 0x3D8, tmp);
    tmp = GETHQVSHADOW(shadow, 0x3F8);
    tmp |= (stride & 0x1FF8);
    SETHQVSHADOW(shadow, 0x3F8, tmp);
    tmp = GETHQVSHADOW(shadow, 0x3D0);

    if (format == 0) {
        /*
         * NV12
         */
        tmp |= ((CARD32)0x0C << 28);
    } else if (format == 1) {
        /*
         * RGB16
         */
        tmp |= (0x02 << 28);
    } else if (format == 2) {
        /*
         * RGB32
         */
        ;
    }
    SETHQVSHADOW(shadow, 0x3D0, tmp);
}

#if 0

static void
setHQVColorSpaceConversion(HQVRegister * shadow, unsigned depth, Bool on)
{
    CARD32 tmp = GETHQVSHADOW(shadow, 0x3DC);

    if (!on) {
        tmp &= ~(1 << 28);
        SETHQVSHADOW(shadow, 0x3DC, tmp);
        return;
    }

    if (depth == 32)
        tmp |= (1 << 29);
    tmp |= (1 << 28);
    tmp &= ~(1 << 15);
    SETHQVSHADOW(shadow, 0x3DC, tmp);
}

static void
setHQVFetchLine(HQVRegister * shadow, unsigned fetch, unsigned lines)
{
    SETHQVSHADOW(shadow, 0x3E0,
        ((lines - 1) & 0x7FF) | (((fetch - 1) & 0x1FFF) << 16));
}

static void
setHQVScale(HQVRegister * shadow, unsigned horizontal, unsigned vertical)
{
    SETHQVSHADOW(shadow, 0x3E8,
        (horizontal & 0xFFFF) | ((vertical & 0xFFFF) << 16));
}

static void
setHQVSingleDestination(HQVRegister * shadow, unsigned offset,
    unsigned stride)
{
    CARD32 tmp = GETHQVSHADOW(shadow, 0x3D0);

    tmp |= (1 << 6);

    SETHQVSHADOW(shadow, 0x3D0, tmp);
    SETHQVSHADOW(shadow, 0x3EC, offset & 0x03FFFFF8);
    SETHQVSHADOW(shadow, 0x3F4, stride & 0x1FF8);
}
#endif

static void
setHQVDeinterlacing(HQVRegister * shadow, CARD32 frameType)
{
    CARD32 tmp = GETHQVSHADOW(shadow, 0x3D0);

    if ((frameType & XVMC_FRAME_PICTURE) == XVMC_TOP_FIELD) {
        tmp |= HQV_FIELD_UV |
            HQV_DEINTERLACE | HQV_FIELD_2_FRAME | HQV_FRAME_2_FIELD;
    } else if ((frameType & XVMC_FRAME_PICTURE) == XVMC_BOTTOM_FIELD) {
        tmp |= HQV_FIELD_UV |
            HQV_DEINTERLACE |
            HQV_FIELD_2_FRAME | HQV_FRAME_2_FIELD | HQV_FLIP_ODD;
    }
    SETHQVSHADOW(shadow, 0x3D0, tmp);
}

static void
setHQVTripleBuffer(HQVRegister * shadow, Bool on)
{
    CARD32 tmp = GETHQVSHADOW(shadow, 0x3D0);

    if (on)
        tmp |= (1 << 26);
    else
        tmp &= ~(1 << 26);
    SETHQVSHADOW(shadow, 0x3D0, tmp);
}

static void
finish_header_agp(CX_ViaCommandBuffer * cb)
{
    int numDWords, i;

    CARD32 *hb;

    if (!cb->mode)
        return;
    numDWords = cb->pos - cb->header_start - 4;
    hb = cb->buf + cb->header_start;
    switch (cb->mode) {
    case VIA_AGP_HEADER5:
        hb[0] = VIA_AGP_HEADER5 | cb->rindex;
        hb[1] = numDWords;
        hb[2] = 0x00F50000;            /* SW debug flag. (?) */
        break;
    default:
        hb[0] = VIA_AGP_HEADER6;
        hb[1] = numDWords >> 1;
        hb[2] = 0x00F60000;            /* SW debug flag. (?) */
        break;
    }
    hb[3] = 0;
    if (numDWords & 3) {
        for (i = 0; i < (4 - (numDWords & 3)); ++i)
            OUT_RING_AGP(cb, 0x00000000);
    }
    cb->mode = 0;
}

void
hwlLock(void *xlp, int videoLock)
{
    XvMCLowLevel *xl = (XvMCLowLevel *) xlp;

    LL_HW_LOCK(xl);
}

void
hwlUnlock(void *xlp, int videoLock)
{
    XvMCLowLevel *xl = (XvMCLowLevel *) xlp;

    LL_HW_UNLOCK(xl);
}

static unsigned
timeDiff(struct timeval *now, struct timeval *then)
{
    return (now->tv_usec >= then->tv_usec) ?
        now->tv_usec - then->tv_usec :
        1000000 - (then->tv_usec - now->tv_usec);
}

void
setAGPSyncLowLevel(void *xlp, int val, CARD32 timeStamp)
{
    XvMCLowLevel *xl = (XvMCLowLevel *) xlp;

    xl->agpSync = val;
    xl->agpSyncTimeStamp = timeStamp;
}

CARD32
viaDMATimeStampLowLevel(void *xlp)
{
    XvMCLowLevel *xl = (XvMCLowLevel *) xlp;

    if (xl->use_agp) {
        viaBlit(xl, 32, xl->tsOffset, 1, xl->tsOffset, 1, 1, 1, 0, 0,
            VIABLIT_FILL, xl->curTimeStamp);
        return xl->curTimeStamp++;
    }
    return 0;
}

static void
viaDMAWaitTimeStamp(XvMCLowLevel * xl, CARD32 timeStamp, int doSleep)
{
    struct timeval now, then;
    struct timezone here;
    struct timespec sleep, rem;

    if (xl->use_agp && (xl->lastReadTimeStamp - timeStamp > (1 << 23))) {
        sleep.tv_nsec = 1;
        sleep.tv_sec = 0;
        here.tz_minuteswest = 0;
        here.tz_dsttime = 0;
        gettimeofday(&then, &here); CX_wait_begin();

        while (((xl->lastReadTimeStamp = *xl->tsP) - timeStamp) > (1 << 23)) {
            gettimeofday(&now, &here); if (!CX_retry()) { xl->errors|=LL_DMA_TIMEDOUT; break; }
            if (timeDiff(&now, &then) > VIA_DMAWAITTIMEOUT) {
                if (((xl->lastReadTimeStamp =
                            *xl->tsP) - timeStamp) > (1 << 23)) {
                    xl->errors |= LL_DMA_TIMEDOUT;
                    break;
                }
            }
            if (doSleep)
                nanosleep(&sleep, &rem);
        }
    }
}

static int
viaDMAInitTimeStamp(XvMCLowLevel * xl)
{
    int ret = 0;

    if (xl->use_agp) {
        xl->tsMem.context = *(xl->drmcontext);
        xl->tsMem.size = 64;
        xl->tsMem.type = VIA_MEM_VIDEO;
        if ((ret = drmCommandWriteRead(xl->fd, DRM_VIA_ALLOCMEM,
                    &xl->tsMem, sizeof(xl->tsMem))) < 0)
            return ret;
        if (xl->tsMem.size != 64)
            return -1;
        xl->tsOffset = (xl->tsMem.offset + 31) & ~31;
        xl->tsP = (CARD32 *) xl->fbAddress + (xl->tsOffset >> 2);
        xl->curTimeStamp = 1;
        *xl->tsP = 0; __sync_synchronize();
    }
    return 0;
}

static int
viaDMACleanupTimeStamp(XvMCLowLevel * xl)
{

    if (!(xl->tsMem.size) || !xl->use_agp)
        return 0;
    return drmCommandWrite(xl->fd, DRM_VIA_FREEMEM, &xl->tsMem,
        sizeof(xl->tsMem));
}

static CARD32
viaMpegGetStatus(XvMCLowLevel * xl)
{
    return MPEGIN(xl, 0x54);
}

static int
viaMpegIsBusy(XvMCLowLevel * xl, CARD32 mask, CARD32 idle)
{
    CARD32 tmp = viaMpegGetStatus(xl);

    /*
     * Error detected.
     * FIXME: Are errors really shown when error concealment is on?
     */

    if (tmp & 0x70)
        return 0;

    return (tmp & mask) != idle;
}

static void
syncDMA(XvMCLowLevel * xl, unsigned int doSleep)
{

    /*
     * Ideally, we'd like to have an interrupt wait here, but, according to second hand
     * information, the hardware does not support this, although earlier S3 chips do that.
     * It is therefore not implemented into the DRM, and we'll do a user space wait here.
     */

    struct timeval now, then;
    struct timezone here;
    struct timespec sleep, rem;

    sleep.tv_nsec = 1;
    sleep.tv_sec = 0;
    here.tz_minuteswest = 0;
    here.tz_dsttime = 0;
    gettimeofday(&then, &here); CX_wait_begin();
    while (!(REGIN(xl, VIA_REG_STATUS) & VIA_VR_QUEUE_BUSY)) {
        gettimeofday(&now, &here); if (!CX_retry()) { xl->errors|=LL_DMA_TIMEDOUT; break; }
        if (timeDiff(&now, &then) > VIA_DMAWAITTIMEOUT) {
            if (!(REGIN(xl, VIA_REG_STATUS) & VIA_VR_QUEUE_BUSY)) {
                xl->errors |= LL_DMA_TIMEDOUT;
                break;
            }
        }
        if (doSleep)
            nanosleep(&sleep, &rem);
    }
    while (REGIN(xl, VIA_REG_STATUS) & VIA_CMD_RGTR_BUSY) {
        gettimeofday(&now, &here); if (!CX_retry()) { xl->errors|=LL_DMA_TIMEDOUT; break; }
        if (timeDiff(&now, &then) > VIA_DMAWAITTIMEOUT) {
            if (REGIN(xl, VIA_REG_STATUS) & VIA_CMD_RGTR_BUSY) {
                xl->errors |= LL_DMA_TIMEDOUT;
                break;
            }
        }
        if (doSleep)
            nanosleep(&sleep, &rem);
    }
}

#ifdef HQV_USE_IRQ
static void
syncVideo(XvMCLowLevel * xl, unsigned int doSleep)
{
    int proReg = REG_HQV1_INDEX;

    /*
     * Wait for HQV completion using completion interrupt. Nothing strange here.
     * Note that the interrupt handler clears the HQV_FLIP_STATUS bit, so we 
     * can't wait on that one.
     */

    if ((VIDIN(xl, HQV_CONTROL | proReg) & (HQV_SW_FLIP | HQV_SUBPIC_FLIP))) {
        drm_via_irqwait_t irqw;

        irqw.request.irq = 1;
        irqw.request.type = VIA_IRQ_ABSOLUTE;
        if (drmCommandWriteRead(xl->fd, DRM_VIA_WAIT_IRQ, &irqw,
                sizeof(irqw)) < 0)
            xl->errors |= LL_VIDEO_TIMEDOUT;
    }
}
#else
static void
syncVideo(XvMCLowLevel * xl, unsigned int doSleep)
{
    /*
     * Wait for HQV completion. Nothing strange here. We assume that the HQV
     * Handles syncing to the V1 / V3 engines by itself. It should be safe to
     * always wait for SUBPIC_FLIP completion although subpictures are not
     * always used.
     */

    struct timeval now, then;
    struct timezone here;
    struct timespec sleep, rem;

    int proReg = REG_HQV1_INDEX;

    sleep.tv_nsec = 1;
    sleep.tv_sec = 0;
    here.tz_minuteswest = 0;
    here.tz_dsttime = 0;
    gettimeofday(&then, &here); CX_wait_begin();
    while ((VIDIN(xl,
                HQV_CONTROL | proReg) & (HQV_SW_FLIP | HQV_SUBPIC_FLIP))) {
        gettimeofday(&now, &here); if (!CX_retry()) { xl->errors|=LL_DMA_TIMEDOUT; break; }
        if (timeDiff(&now, &then) > VIA_SYNCWAITTIMEOUT) {
            if ((VIDIN(xl,
                        HQV_CONTROL | proReg) & (HQV_SW_FLIP |
                        HQV_SUBPIC_FLIP))) {
                xl->errors |= LL_VIDEO_TIMEDOUT;
                break;
            }
        }
        if (doSleep)
            nanosleep(&sleep, &rem);
    }
}
#endif

static void
syncAccel(XvMCLowLevel * xl, unsigned int mode, unsigned int doSleep)
{
    struct timeval now, then;
    struct timezone here;
    struct timespec sleep, rem;
    CARD32 mask = ((mode & LL_MODE_2D) ? VIA_2D_ENG_BUSY : 0) |
        ((mode & LL_MODE_3D) ? VIA_3D_ENG_BUSY : 0);

    sleep.tv_nsec = 1;
    sleep.tv_sec = 0;
    here.tz_minuteswest = 0;
    here.tz_dsttime = 0;
    gettimeofday(&then, &here); CX_wait_begin();
    while (REGIN(xl, VIA_REG_STATUS) & mask) {
        gettimeofday(&now, &here); if (!CX_retry()) { xl->errors|=LL_DMA_TIMEDOUT; break; }
        if (timeDiff(&now, &then) > VIA_SYNCWAITTIMEOUT) {
            if (REGIN(xl, VIA_REG_STATUS) & mask) {
                xl->errors |= LL_ACCEL_TIMEDOUT;
                break;
            }
        }
        if (doSleep)
            nanosleep(&sleep, &rem);
    }
}

static void
syncMpeg(XvMCLowLevel * xl, unsigned int mode, unsigned int doSleep)
{
    /*
     * Ideally, we'd like to have an interrupt wait here, but from information from VIA
     * at least the MPEG completion interrupt is broken on the CLE266, which was
     * discovered during validation of the chip.
     */

    struct timeval now, then;
    struct timezone here;
    struct timespec sleep, rem;
    CARD32 busyMask = 0;
    CARD32 idleVal = 0;
    CARD32 ret;

    sleep.tv_nsec = 1;
    sleep.tv_sec = 0;
    here.tz_minuteswest = 0;
    here.tz_dsttime = 0;
    gettimeofday(&then, &here); CX_wait_begin();
    if (mode & LL_MODE_DECODER_SLICE) {
        busyMask = VIA_SLICEBUSYMASK;
        idleVal = VIA_SLICEIDLEVAL;
    }
    if (mode & LL_MODE_DECODER_IDLE) {
        busyMask |= VIA_BUSYMASK;
        idleVal = VIA_IDLEVAL;
    }
    while (viaMpegIsBusy(xl, busyMask, idleVal)) {
        gettimeofday(&now, &here); if (!CX_retry()) { xl->errors|=LL_DMA_TIMEDOUT; break; }
        if (timeDiff(&now, &then) > VIA_XVMC_DECODERTIMEOUT) {
            if (viaMpegIsBusy(xl, busyMask, idleVal)) {
                xl->errors |= LL_DECODER_TIMEDOUT;
            }
            break;
        }
        if (doSleep)
            nanosleep(&sleep, &rem);
    }

    ret = viaMpegGetStatus(xl);
    if (ret & 0x70) {
        xl->errors |= ((ret & 0x70) >> 3);
    }
    return;
}

static void
pciFlush(CX_ViaCommandBuffer * cb, XvMCLowLevel * xl)
{
    int ret;
    drm_via_cmdbuffer_t b;
    unsigned mode = cb->waitFlags;

    finish_header_agp(cb);
    b.buf = (char *)cb->buf;
    b.size = cb->pos * sizeof(CARD32);
    if (xl->performLocking)
        hwlLock(xl, 0);
    if (((mode == LL_MODE_VIDEO) && (xl->videoBuf == &xl->agpBuf)) ||
        ((mode != LL_MODE_VIDEO) && (mode != 0)))
        syncDMA(xl, 0);
    if ((mode & LL_MODE_2D) || (mode & LL_MODE_3D)) {
        syncAccel(xl, mode, 0);
    }
    if (mode & LL_MODE_VIDEO) {
        syncVideo(xl, 1);
    }
    if (mode & (LL_MODE_DECODER_SLICE | LL_MODE_DECODER_IDLE)) {
        syncMpeg(xl, mode, 0);
    }
    ret = drmCommandWrite(xl->fd, DRM_VIA_PCICMD, &b, sizeof(b));
    if (xl->performLocking)
        hwlUnlock(xl, 0);
    if (ret) {
        xl->errors |= LL_PCI_COMMAND_ERR;
    }
    cb->pos = 0;
    cb->waitFlags = 0;
}

static void
agpFlush(CX_ViaCommandBuffer * cb, XvMCLowLevel * xl)
{
    drm_via_cmdbuffer_t b;
    int ret;
    int i;

    finish_header_agp(cb);
    if (xl->use_agp) {
        b.buf = (char *)cb->buf;
        b.size = cb->pos * sizeof(CARD32);
        if (xl->agpSync) {
            syncXvMCLowLevel(xl, LL_MODE_DECODER_IDLE, 1,
                xl->agpSyncTimeStamp);
            xl->agpSync = 0;
        }
        if (xl->performLocking)
            hwlLock(xl, 0);
        do {
            ret = drmCommandWrite(xl->fd, DRM_VIA_CMDBUFFER, &b, sizeof(b));
        } while (-EAGAIN == ret && CX_retry());
        if (xl->performLocking)
            hwlUnlock(xl, 0);

        if (ret) {
            xl->errors |= LL_AGP_COMMAND_ERR;
            for (i = 0; i < cb->pos && i < 16; i += 2) {
                printf("0x%x, 0x%x\n", (unsigned)cb->buf[i],
                    (unsigned)cb->buf[i + 1]);
            }
            CX_fail(); return;
        } else {
            cb->pos = 0;
        }
        cb->waitFlags &= LL_MODE_VIDEO; /* FIXME: Check this! */
    } else {
        unsigned mode = cb->waitFlags;

        b.buf = (char *)cb->buf;
        b.size = cb->pos * sizeof(CARD32);
        if (xl->performLocking)
            hwlLock(xl, 0);
        if (((mode == LL_MODE_VIDEO) && (cb == &xl->agpBuf)) ||
            ((mode != LL_MODE_VIDEO) && (mode != 0)))
            syncDMA(xl, 0);
        if ((mode & LL_MODE_2D) || (mode & LL_MODE_3D))
            syncAccel(xl, mode, 0);
        if (mode & LL_MODE_VIDEO)
            syncVideo(xl, 1);
        if (mode & (LL_MODE_DECODER_SLICE | LL_MODE_DECODER_IDLE))
            syncMpeg(xl, mode, 0);
        ret = drmCommandWrite(xl->fd, DRM_VIA_PCICMD, &b, sizeof(b));
        if (xl->performLocking)
            hwlUnlock(xl, 0);
        if (ret) {
            xl->errors |= LL_PCI_COMMAND_ERR;
        }
        cb->pos = 0;
        cb->waitFlags = 0;
    }
}

#if 0                                  /* Needs debugging */
static void
uploadHQVDeinterlace(XvMCLowLevel * xl, unsigned offset, HQVRegister * shadow,
    CARD32 cur_offset, CARD32 prev_offset, CARD32 stride,
    Bool top_field_first, CARD32 height)
{
    CARD32 tmp;
    CX_ViaCommandBuffer *cb = &xl->agpBuf;

    BEGIN_HEADER6_DATA(cb, xl, 9);
    tmp = GETHQVSHADOW(shadow, 0x3F8);
    tmp &= ~(3 << 30);
    tmp |= (1 << 30);
    OUT_RING_QW_AGP(cb, 0x3F8 + offset, tmp);
    OUT_RING_QW_AGP(cb, 0x3D4 + offset, prev_offset +
        ((top_field_first) ? stride : 0));
    OUT_RING_QW_AGP(cb, 0x3D8 + offset, prev_offset + stride * height);
    tmp &= ~(3 << 30);
    tmp |= (2 << 30);
    OUT_RING_QW_AGP(cb, 0x3F8 + offset, tmp);
    OUT_RING_QW_AGP(cb, 0x3D4 + offset, cur_offset +
        ((top_field_first) ? 0 : stride));
    OUT_RING_QW_AGP(cb, 0x3D8 + offset, cur_offset + stride * height);
    tmp |= (3 << 30);
    OUT_RING_QW_AGP(cb, 0x3F8 + offset, tmp);
    OUT_RING_QW_AGP(cb, 0x3D4 + offset, cur_offset +
        ((top_field_first) ? stride : 0));
    OUT_RING_QW_AGP(cb, 0x3D8 + offset, cur_offset + stride * height);
}

#endif

static void
uploadHQVShadow(XvMCLowLevel * xl, unsigned offset, HQVRegister * shadow,
    Bool flip)
{
    int i;
    CARD32 tmp;
    CX_ViaCommandBuffer *cb = xl->videoBuf;

    BEGIN_HEADER6_DATA(cb, xl, HQV_SHADOW_SIZE);
    WAITFLAGS(cb, LL_MODE_VIDEO);

    if (shadow[0].set)
        OUT_RING_QW_AGP(cb, 0x3CC + offset, 0);

    for (i = 2; i < HQV_SHADOW_SIZE; ++i) {
        if (shadow[i].set) {
            OUT_RING_QW_AGP(cb, offset + HQV_SHADOW_BASE + (i << 2),
                shadow[i].data);
            shadow[i].set = FALSE;
        }
    }

    /*
     * Finally the control register for flip.
     */

    if (flip) {
        tmp = GETHQVSHADOW(shadow, 0x3D0);
        OUT_RING_QW_AGP(cb, offset + HQV_CONTROL,
            HQV_ENABLE | HQV_GEN_IRQ | HQV_SUBPIC_FLIP | HQV_SW_FLIP | tmp);
    }
    shadow[0].set = FALSE;
    shadow[1].set = FALSE;
}

unsigned
flushXvMCLowLevel(void *xlp)
{
    unsigned errors;
    XvMCLowLevel *xl = (XvMCLowLevel *) xlp;

    if (xl->pciBuf.pos)
        pciFlush(&xl->pciBuf, xl);
    if (xl->agpBuf.pos)
        agpFlush(&xl->agpBuf, xl);
    errors = xl->errors;
    if (errors)
        printf("Error 0x%x\n", errors);
    xl->errors = 0;
    return errors;
}

void
flushPCIXvMCLowLevel(void *xlp)
{
    XvMCLowLevel *xl = (XvMCLowLevel *) xlp;

    if (xl->pciBuf.pos)
        pciFlush(&xl->pciBuf, xl);
    if ((!xl->use_agp && xl->agpBuf.pos))
        agpFlush(&xl->agpBuf, xl);
}

void
viaMpegSetSurfaceStride(void *xlp, ViaXvMCContext * ctx)
{
    CARD32 y_stride = ctx->yStride;
    CARD32 uv_stride = y_stride >> 1;
    XvMCLowLevel *xl = (XvMCLowLevel *) xlp;
    CX_ViaCommandBuffer *cb = &xl->agpBuf;

    BEGIN_HEADER6_DATA(cb, xl, 1);
    OUT_RING_QW_AGP(cb, 0xc50, (y_stride >> 3) | ((uv_stride >> 3) << 16));
    WAITFLAGS(cb, LL_MODE_DECODER_IDLE);
}

void
viaVideoSetSWFLipLocked(void *xlp, unsigned yOffs, unsigned uOffs,
    unsigned vOffs, unsigned yStride, unsigned uvStride)
{
    XvMCLowLevel *xl = (XvMCLowLevel *) xlp;

    initHQVShadow(hqvShadow);
    setHQVStartAddress(hqvShadow, yOffs, vOffs, yStride, 0);
    if (xl->videoBuf == &xl->agpBuf)
        syncDMA(xl, 1);
    syncVideo(xl, 1);
    uploadHQVShadow(xl, REG_HQV1_INDEX, hqvShadow, FALSE);
    xl->videoBuf->flushFunc(xl->videoBuf, xl);
}

void
viaVideoSWFlipLocked(void *xlp, unsigned flags, Bool progressiveSequence)
{
    XvMCLowLevel *xl = (XvMCLowLevel *) xlp;

    setHQVDeinterlacing(hqvShadow, flags);
    setHQVDeblocking(hqvShadow,
        ((flags & XVMC_FRAME_PICTURE) == XVMC_FRAME_PICTURE), TRUE);
    setHQVTripleBuffer(hqvShadow, TRUE);
    if (xl->videoBuf == &xl->agpBuf)
        syncDMA(xl, 1);
    syncVideo(xl, 1);
    uploadHQVShadow(xl, REG_HQV1_INDEX, hqvShadow, TRUE);
    xl->videoBuf->flushFunc(xl->videoBuf, xl);
}

void
viaMpegSetFB(void *xlp, unsigned i,
    unsigned yOffs, unsigned uOffs, unsigned vOffs)
{
    XvMCLowLevel *xl = (XvMCLowLevel *) xlp;
    CX_ViaCommandBuffer *cb = &xl->agpBuf;

    i *= (4 * 2);
    BEGIN_HEADER6_DATA(cb, xl, 2);
    OUT_RING_QW_AGP(cb, 0xc28 + i, yOffs >> 3);
    OUT_RING_QW_AGP(cb, 0xc2c + i, vOffs >> 3);

    WAITFLAGS(cb, LL_MODE_DECODER_IDLE);
}

void
viaMpegBeginPicture(void *xlp, ViaXvMCContext * ctx,
    unsigned width, unsigned height, const XvMCMpegControl * control)
{

    unsigned j, mb_width, mb_height;
    XvMCLowLevel *xl = (XvMCLowLevel *) xlp;
    CX_ViaCommandBuffer *cb = &xl->agpBuf;

    mb_width = (width + 15) >> 4;

    mb_height =
        ((control->mpeg_coding == XVMC_MPEG_2) &&
        (control->flags & XVMC_PROGRESSIVE_SEQUENCE)) ?
        2 * ((height + 31) >> 5) : (((height + 15) >> 4));

    BEGIN_HEADER6_DATA(cb, xl, 72);
    WAITFLAGS(cb, LL_MODE_DECODER_IDLE);

    OUT_RING_QW_AGP(cb, 0xc00,
        ((control->picture_structure & XVMC_FRAME_PICTURE) << 2) |
        ((control->picture_coding_type & 3) << 4) |
        ((control->flags & XVMC_ALTERNATE_SCAN) ? (1 << 6) : 0));

    if (!(ctx->intraLoaded)) {
        OUT_RING_QW_AGP(cb, 0xc5c, 0);
        for (j = 0; j < 64; j += 4) {
            OUT_RING_QW_AGP(cb, 0xc60,
                ctx->intra_quantiser_matrix[j] |
                (ctx->intra_quantiser_matrix[j + 1] << 8) |
                (ctx->intra_quantiser_matrix[j + 2] << 16) |
                (((CARD32)ctx->intra_quantiser_matrix[j + 3]) << 24));
        }
        ctx->intraLoaded = 1;
    }

    if (!(ctx->nonIntraLoaded)) {
        OUT_RING_QW_AGP(cb, 0xc5c, 1);
        for (j = 0; j < 64; j += 4) {
            OUT_RING_QW_AGP(cb, 0xc60,
                ctx->non_intra_quantiser_matrix[j] |
                (ctx->non_intra_quantiser_matrix[j + 1] << 8) |
                (ctx->non_intra_quantiser_matrix[j + 2] << 16) |
                (((CARD32)ctx->non_intra_quantiser_matrix[j + 3]) << 24));
        }
        ctx->nonIntraLoaded = 1;
    }

    if (!(ctx->chromaIntraLoaded)) {
        OUT_RING_QW_AGP(cb, 0xc5c, 2);
        for (j = 0; j < 64; j += 4) {
            OUT_RING_QW_AGP(cb, 0xc60,
                ctx->chroma_intra_quantiser_matrix[j] |
                (ctx->chroma_intra_quantiser_matrix[j + 1] << 8) |
                (ctx->chroma_intra_quantiser_matrix[j + 2] << 16) |
                (((CARD32)ctx->chroma_intra_quantiser_matrix[j + 3]) << 24));
        }
        ctx->chromaIntraLoaded = 1;
    }

    if (!(ctx->chromaNonIntraLoaded)) {
        OUT_RING_QW_AGP(cb, 0xc5c, 3);
        for (j = 0; j < 64; j += 4) {
            OUT_RING_QW_AGP(cb, 0xc60,
                ctx->chroma_non_intra_quantiser_matrix[j] |
                (ctx->chroma_non_intra_quantiser_matrix[j + 1] << 8) |
                (ctx->chroma_non_intra_quantiser_matrix[j + 2] << 16) |
                (((CARD32)ctx->chroma_non_intra_quantiser_matrix[j + 3]) << 24));
        }
        ctx->chromaNonIntraLoaded = 1;
    }

    OUT_RING_QW_AGP(cb, 0xc90,
        ((mb_width * mb_height) & 0x3fff) |
        ((control->flags & XVMC_PRED_DCT_FRAME) ? (1 << 14) : 0) |
        ((control->flags & XVMC_TOP_FIELD_FIRST) ? (1 << 15) : 0) |
        ((control->mpeg_coding == XVMC_MPEG_2) ? (1 << 16) : 0) |
        ((mb_width & 0xff) << 18));

    OUT_RING_QW_AGP(cb, 0xc94,
        ((control->flags & XVMC_CONCEALMENT_MOTION_VECTORS) ? 1 : 0) |
        ((control->flags & XVMC_Q_SCALE_TYPE) ? 2 : 0) |
        ((control->intra_dc_precision & 3) << 2) |
        (((1 + 0x100000 / mb_width) & 0xfffff) << 4) |
        ((control->flags & XVMC_INTRA_VLC_FORMAT) ? (1 << 24) : 0));

    OUT_RING_QW_AGP(cb, 0xc98,
        (((control->FHMV_range) & 0xf) << 0) |
        (((control->FVMV_range) & 0xf) << 4) |
        (((control->BHMV_range) & 0xf) << 8) |
        (((control->BVMV_range) & 0xf) << 12) |
        ((control->flags & XVMC_SECOND_FIELD) ? (1 << 20) : 0) |
        (0x0a6 << 16));

}

void
viaMpegReset(void *xlp)
{
    int i, j;
    XvMCLowLevel *xl = (XvMCLowLevel *) xlp;
    CX_ViaCommandBuffer *cb = &xl->agpBuf;

    BEGIN_HEADER6_DATA(cb, xl, 99);
    WAITFLAGS(cb, LL_MODE_DECODER_IDLE);

    OUT_RING_QW_AGP(cb, 0xcf0, 0);

    for (i = 0; i < 6; i++) {
        OUT_RING_QW_AGP(cb, 0xcc0, 0);
        OUT_RING_QW_AGP(cb, 0xc0c, 0x43 | 0x20);
        for (j = 0xc10; j < 0xc20; j += 4)
            OUT_RING_QW_AGP(cb, j, 0);
    }

    OUT_RING_QW_AGP(cb, 0xc0c, 0x1c3);
    for (j = 0xc10; j < 0xc20; j += 4)
        OUT_RING_QW_AGP(cb, j, 0);

    for (i = 0; i < 19; i++)
        OUT_RING_QW_AGP(cb, 0xc08, 0);

    OUT_RING_QW_AGP(cb, 0xc98, 0x400000);

    for (i = 0; i < 6; i++) {
        OUT_RING_QW_AGP(cb, 0xcc0, 0);
        OUT_RING_QW_AGP(cb, 0xc0c, 0x1c3 | 0x20);
        for (j = 0xc10; j < 0xc20; j += 4)
            OUT_RING_QW_AGP(cb, j, 0);
    }
    OUT_RING_QW_AGP(cb, 0xcf0, 0);

}

void
viaMpegWriteSlice(void *xlp, CARD8 * slice, int nBytes, CARD32 sCode)
{
    int i, n, r;
    const unsigned char *buf;
    int count;
    XvMCLowLevel *xl = (XvMCLowLevel *) xlp;
    CX_ViaCommandBuffer *cb = &xl->agpBuf;

    if (xl->errors & (LL_DECODER_TIMEDOUT |
            LL_IDCT_FIFO_ERROR | LL_SLICE_FIFO_ERROR | LL_SLICE_FAULT))
        return;

    n = nBytes >> 2;
    if (sCode)
        nBytes += 4;
    r = nBytes & 3;
    buf = slice;

    if (r)
        nBytes += 4 - r;

    nBytes += 8;

    BEGIN_HEADER6_DATA(cb, xl, 2);
    WAITFLAGS(cb, LL_MODE_DECODER_IDLE);
    OUT_RING_QW_AGP(cb, 0xc9c, nBytes);

    if (sCode)
        OUT_RING_QW_AGP(cb, 0xca0, sCode);

    i = 0;
    count = 0;

    do {
        count += (LL_AGP_CMDBUF_SIZE - 20);
        count = (count > n) ? n : count;
        BEGIN_HEADER5_DATA(cb, xl, (count - i), 0xca0);

        for (; i < count; i++) {
            OUT_RING_AGP(cb, CX_take_word(&buf));
        }
        finish_header_agp(cb);
    } while (i < n);

    BEGIN_HEADER5_DATA(cb, xl, 3, 0xca0);

    if (r) {
        OUT_RING_AGP(cb, CX_tail_word(buf,r));
    }
    OUT_RING_AGP(cb, 0);
    OUT_RING_AGP(cb, 0);
    finish_header_agp(cb);
}

void
viaVideoSubPictureOffLocked(void *xlp)
{

    CARD32 stride;
    int proReg = REG_HQV1_INDEX;
    XvMCLowLevel *xl = (XvMCLowLevel *) xlp;
    CX_ViaCommandBuffer *cb = xl->videoBuf;

    if (xl->videoBuf == &xl->agpBuf)
        syncDMA(xl, 1);
    stride = VIDIN(xl, proReg | SUBP_CONTROL_STRIDE);
    WAITFLAGS(cb, LL_MODE_VIDEO);
    BEGIN_HEADER6_DATA(cb, xl, 1);
    OUT_RING_QW_AGP(cb, proReg | SUBP_CONTROL_STRIDE,
        stride & ~SUBP_HQV_ENABLE);
}

void
viaVideoSubPictureLocked(void *xlp, ViaXvMCSubPicture * pViaSubPic)
{

    unsigned i;
    CARD32 cWord;
    XvMCLowLevel *xl = (XvMCLowLevel *) xlp;
    int proReg = REG_HQV1_INDEX;
    CX_ViaCommandBuffer *cb = xl->videoBuf;

    if (xl->videoBuf == &xl->agpBuf)
        syncDMA(xl, 1);
    WAITFLAGS(cb, LL_MODE_VIDEO);
    BEGIN_HEADER6_DATA(cb, xl, VIA_SUBPIC_PALETTE_SIZE + 2);
    for (i = 0; i < VIA_SUBPIC_PALETTE_SIZE; ++i) {
        OUT_RING_QW_AGP(cb, proReg | RAM_TABLE_CONTROL,
            pViaSubPic->palette[i]);
    }

    cWord = (pViaSubPic->stride & SUBP_STRIDE_MASK) | SUBP_HQV_ENABLE;
    cWord |= (pViaSubPic->ia44) ? SUBP_IA44 : SUBP_AI44;
    OUT_RING_QW_AGP(cb, proReg | SUBP_STARTADDR, pViaSubPic->offset);
    OUT_RING_QW_AGP(cb, proReg | SUBP_CONTROL_STRIDE, cWord);
}

void
viaBlit(void *xlp, unsigned bpp, unsigned srcBase,
    unsigned srcPitch, unsigned dstBase, unsigned dstPitch,
    unsigned w, unsigned h, int xdir, int ydir, unsigned blitMode,
    unsigned color)
{

    CARD32 dwGEMode = 0, srcY = 0, srcX, dstY = 0, dstX;
    CARD32 cmd;
    XvMCLowLevel *xl = (XvMCLowLevel *) xlp;
    CX_ViaCommandBuffer *cb = &xl->agpBuf;

    if (!w || !h)
        return;

    finish_header_agp(cb);

    switch (bpp) {
    case 16:
        dwGEMode |= VIA_GEM_16bpp;
        break;
    case 32:
        dwGEMode |= VIA_GEM_32bpp;
        break;
    default:
        dwGEMode |= VIA_GEM_8bpp;
        break;
    }

    srcX = srcBase & 31;
    dstX = dstBase & 31;
    switch (bpp) {
    case 16:
        dwGEMode |= VIA_GEM_16bpp;
        srcX >>= 2;
        dstX >>= 2;
        break;
    case 32:
        dwGEMode |= VIA_GEM_32bpp;
        srcX >>= 4;
        dstX >>= 4;
        break;
    default:
        dwGEMode |= VIA_GEM_8bpp;
        break;
    }

    BEGIN_RING_AGP(cb, xl, 20);
    WAITFLAGS(cb, LL_MODE_2D);

    OUT_RING_QW_AGP(cb, H1_ADDR(VIA_REG_GEMODE), dwGEMode);
    cmd = 0;

    if (xdir < 0) {
        cmd |= VIA_GEC_DECX;
        srcX += (w - 1);
        dstX += (w - 1);
    }
    if (ydir < 0) {
        cmd |= VIA_GEC_DECY;
        srcY += (h - 1);
        dstY += (h - 1);
    }

    switch (blitMode) {
    case VIABLIT_TRANSCOPY:
        OUT_RING_QW_AGP(cb, H1_ADDR(VIA_REG_SRCCOLORKEY), color);
        OUT_RING_QW_AGP(cb, H1_ADDR(VIA_REG_KEYCONTROL), 0x4000);
        cmd |= VIA_GEC_BLT | ((CARD32)VIA_BLIT_COPY << 24);
        break;
    case VIABLIT_FILL:
        OUT_RING_QW_AGP(cb, H1_ADDR(VIA_REG_FGCOLOR), color);
        cmd |= VIA_GEC_BLT | VIA_GEC_FIXCOLOR_PAT | ((CARD32)VIA_BLIT_FILL << 24);
        break;
    default:
        OUT_RING_QW_AGP(cb, H1_ADDR(VIA_REG_KEYCONTROL), 0x0);
        cmd |= VIA_GEC_BLT | ((CARD32)VIA_BLIT_COPY << 24);
    }

    OUT_RING_QW_AGP(cb, H1_ADDR(VIA_REG_SRCBASE), (srcBase & ~31) >> 3);
    OUT_RING_QW_AGP(cb, H1_ADDR(VIA_REG_DSTBASE), (dstBase & ~31) >> 3);
    OUT_RING_QW_AGP(cb, H1_ADDR(VIA_REG_PITCH), VIA_PITCH_ENABLE |
        (srcPitch >> 3) | (((dstPitch) >> 3) << 16));
    OUT_RING_QW_AGP(cb, H1_ADDR(VIA_REG_SRCPOS), ((srcY << 16) | srcX));
    OUT_RING_QW_AGP(cb, H1_ADDR(VIA_REG_DSTPOS), ((dstY << 16) | dstX));
    OUT_RING_QW_AGP(cb, H1_ADDR(VIA_REG_DIMENSION),
        (((h - 1) << 16) | (w - 1)));
    OUT_RING_QW_AGP(cb, H1_ADDR(VIA_REG_GECMD), cmd);
}

unsigned
syncXvMCLowLevel(void *xlp, unsigned int mode, unsigned int doSleep,
    CARD32 timeStamp)
{
    unsigned errors;
    XvMCLowLevel *xl = (XvMCLowLevel *) xlp;

    if (mode == 0) {
        errors = xl->errors;
        xl->errors = 0;
        return errors;
    }

    if ((mode & (LL_MODE_VIDEO | LL_MODE_3D)) || !xl->use_agp) {
        if (xl->performLocking)
            hwlLock(xl, 0);
        if ((xl->videoBuf == &xl->agpBuf) || (mode != LL_MODE_VIDEO))
            syncDMA(xl, doSleep);
        if (mode & LL_MODE_3D)
            syncAccel(xl, mode, doSleep);
        if (mode & LL_MODE_VIDEO)
            syncVideo(xl, doSleep);
        if (xl->performLocking)
            hwlUnlock(xl, 0);
    } else {
        viaDMAWaitTimeStamp(xl, timeStamp, doSleep);
    }

    if (mode & (LL_MODE_DECODER_SLICE | LL_MODE_DECODER_IDLE))
        syncMpeg(xl, mode, doSleep);

    errors = xl->errors;
    xl->errors = 0;

    return errors;
}

static int
updateLowLevelBuf(XvMCLowLevel * xl, LowLevelBuffer * buf,
    unsigned width, unsigned height)
{
    unsigned stride, size;
    drm_via_mem_t *mem = &buf->mem;
    int ret;

    stride = (width + 31) & ~31;
    size = stride * height + (xl->fbDepth >> 3);

    if (size != mem->size) {
        if (mem->size)
            drmCommandWrite(xl->fd, DRM_VIA_FREEMEM, mem, sizeof(*mem));
        mem->context = *(xl->drmcontext);
        mem->size = size;
        mem->type = VIA_MEM_VIDEO;

        if (((ret = drmCommandWriteRead(xl->fd, DRM_VIA_ALLOCMEM, mem,
                        sizeof(*mem))) < 0) || mem->size != size) {
            if (CX_failed()) return -1;
            mem->size = 0;
            return -1;
        }
    }

    buf->offset = (mem->offset + 31) & ~31;
    buf->stride = stride;
    buf->height = height;
    return 0;
}

static void
cleanupLowLevelBuf(XvMCLowLevel * xl, LowLevelBuffer * buf)
{
    drm_via_mem_t *mem = &buf->mem;

    if (mem->size)
        drmCommandWrite(xl->fd, DRM_VIA_FREEMEM, mem, sizeof(*mem));
    if (CX_failed()) return;
    mem->size = 0;
}

static void *
releaseXvMCLowLevel(XvMCLowLevel * xl)
{
    switch (xl->state) {
    case ll_llBuf:
        cleanupLowLevelBuf(xl, &xl->scale); if(CX_failed())return xl; xl->state=ll_timeStamp;
    case ll_timeStamp:
        if (viaDMACleanupTimeStamp(xl)) { CX_fail(); return xl; }
    case ll_pciBuf:
        free(xl->pciBuf.buf);
    case ll_agpBuf:
        free(xl->agpBuf.buf);
    case ll_init:
        free(xl);
    default:
        ;
    }
    return NULL;
}

void *
initXvMCLowLevel(int fd, drm_context_t * ctx,
    drmLockPtr hwLock, drmAddress mmioAddress,
    drmAddress fbAddress, unsigned fbStride, unsigned fbDepth,
    unsigned width, unsigned height, int useAgp, unsigned chipId)
{
    XvMCLowLevel *xl;
    
    if (chipId != PCI_CHIP_VT3259 && chipId != PCI_CHIP_VT3364) {
        fprintf(stderr, "You are using an XvMC driver for the wrong chip.\n");
        fprintf(stderr, "Chipid is 0x%04x.\n", chipId);
        return NULL;
    }

    xl = (XvMCLowLevel *) calloc(1,sizeof(XvMCLowLevel));
    if (!xl)
        return NULL;
    xl->state = ll_init;

    xl->agpBuf.buf = (CARD32 *) malloc(LL_AGP_CMDBUF_SIZE * sizeof(CARD32));
    if (!xl->agpBuf.buf)
        return releaseXvMCLowLevel(xl);
    xl->state = ll_agpBuf;
    xl->agpBuf.bufSize = LL_AGP_CMDBUF_SIZE;
    xl->agpBuf.flushFunc = &agpFlush;
    xl->agpBuf.pos = 0;
    xl->agpBuf.mode = 0;
    xl->agpBuf.waitFlags = 0;

    xl->pciBuf.buf = (CARD32 *) malloc(LL_PCI_CMDBUF_SIZE * sizeof(CARD32));
    if (!xl->pciBuf.buf)
        return releaseXvMCLowLevel(xl);
    xl->state = ll_pciBuf;
    xl->pciBuf.bufSize = LL_PCI_CMDBUF_SIZE;
    xl->pciBuf.flushFunc = &pciFlush;
    xl->pciBuf.pos = 0;
    xl->pciBuf.mode = 0;
    xl->pciBuf.waitFlags = 0;

    xl->use_agp = useAgp;
    xl->fd = fd;
    xl->drmcontext = ctx;
    xl->hwLock = hwLock;
    xl->mmioAddress = mmioAddress;
    xl->fbAddress = fbAddress;
    xl->fbDepth = fbDepth;
    xl->fbStride = fbStride;
    xl->width = width;
    xl->height = height;
    xl->performLocking = 1;
    xl->errors = 0;
    xl->agpSync = 0;
    xl->chipId = chipId;

    if (viaDMAInitTimeStamp(xl))
        return releaseXvMCLowLevel(xl);
    xl->state = ll_timeStamp;

    xl->scale.mem.size = 0;
    xl->back.mem.size = 0;

    if (updateLowLevelBuf(xl, &xl->scale, width, height))
        return releaseXvMCLowLevel(xl);
    xl->state = ll_llBuf;

#ifdef VIDEO_DMA
    xl->videoBuf = &xl->agpBuf;
#else
    xl->videoBuf = &xl->pciBuf;
#endif

    return xl;
}

void
setLowLevelLocking(void *xlp, int performLocking)
{
    XvMCLowLevel *xl = (XvMCLowLevel *) xlp;

    xl->performLocking = performLocking;
}

void
closeXvMCLowLevel(void *xlp)
{
    XvMCLowLevel *xl = (XvMCLowLevel *) xlp;

    CX_ll_retain(releaseXvMCLowLevel(xl) != NULL);
}

#if 0                                  /* Under development */
static CARD32
computeDownScaling(int dst, int *src)
{
    CARD32 value = 0x800;

    while (*src > dst) {
        *src >>= 1;
        value--;
    }
    return value;
}

static void
computeHQVScaleAndFilter(XvMCLowLevel * xl)
{
    int srcW, srcH;
    const XvMCRegion *src = &xl->sRegion, *back = &xl->dRegion;

    xl->downScaling = FALSE;

    if (back->w < src->w || back->h < src->h) {

        xl->downScaling = TRUE;
        srcW = src->w;
        srcH = src->h;

        xl->downScaleW = (back->w >= srcW) ? 0 :
            HQV_SCALE_ENABLE | HQV_SCALE_DOWN |
            (computeDownScaling(back->w, &srcW));

        xl->downScaleH = (back->h >= srcH) ? 0 :
            HQV_SCALE_ENABLE | HQV_SCALE_DOWN |
            (computeDownScaling(back->h, &srcH));

    }

    xl->upScaleW =
        (back->w == srcW) ? 0 : (0x800 * srcW / back->w) | HQV_SCALE_ENABLE;
    xl->upScaleH =
        (back->h == srcH) ? 0 : (0x800 * srcH / back->h) | HQV_SCALE_ENABLE;
}

static int
setupBackBuffer(XvMCLowLevel * xl)
{
    return updateLowLevelBuf(xl, &xl->back, xl->dRegion.w, xl->dRegion.h);
}

#endif
