/*
 * Copyright 2002 by Alan Hourihane, Sychdyn, North Wales.
 *
 * Permission to use, copy, modify, distribute, and sell this software and its
 * documentation for any purpose is hereby granted without fee, provided that
 * the above copyright notice appear in all copies and that both that
 * copyright notice and this permission notice appear in supporting
 * documentation, and that the name of Alan Hourihane not be used in
 * advertising or publicity pertaining to distribution of the software without
 * specific, written prior permission.  Alan Hourihane makes no representations
 * about the suitability of this software for any purpose.  It is provided
 * "as is" without express or implied warranty.
 *
 * ALAN HOURIHANE DISCLAIMS ALL WARRANTIES WITH REGARD TO THIS SOFTWARE,
 * INCLUDING ALL IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS, IN NO
 * EVENT SHALL ALAN HOURIHANE BE LIABLE FOR ANY SPECIAL, INDIRECT OR
 * CONSEQUENTIAL DAMAGES OR ANY DAMAGES WHATSOEVER RESULTING FROM LOSS OF USE,
 * DATA OR PROFITS, WHETHER IN AN ACTION OF CONTRACT, NEGLIGENCE OR OTHER
 * TORTIOUS ACTION, ARISING OUT OF OR IN CONNECTION WITH THE USE OR
 * PERFORMANCE OF THIS SOFTWARE.
 *
 * Author:  Alan Hourihane, alanh@fairlite.demon.co.uk
 */

#include "xf86.h"
#include "xf86_OSproc.h"
#include "xf86_ansic.h"
#include "xf86Priv.h"
#include "xf86PciInfo.h"
#include "xf86Pci.h"
#include "fb.h"
#include "miline.h"
#include "GL/glxtokens.h"
#include "trident.h"
#include "trident_dri.h"
#include "trident_dripriv.h"

static char TRIDENTKernelDriverName[] = "trident_dri";
static char TRIDENTClientDriverName[] = "trident";

static Bool TRIDENTCreateContext(ScreenPtr pScreen, VisualPtr visual,
			      drmContext hwContext, void *pVisualConfigPriv,
			      DRIContextType contextStore);
static void TRIDENTDestroyContext(ScreenPtr pScreen, drmContext hwContext,
			       DRIContextType contextStore);
static void TRIDENTDRISwapContext(ScreenPtr pScreen, DRISyncType syncType,
			       DRIContextType readContextType,
			       void *readContextStore,
			       DRIContextType writeContextType,
			       void *writeContextStore);
static Bool TRIDENTDRIOpenFullScreen(ScreenPtr pScreen);
static Bool TRIDENTDRICloseFullScreen(ScreenPtr pScreen);
static void TRIDENTDRIInitBuffers(WindowPtr pWin, RegionPtr prgn, CARD32 index);
static void TRIDENTDRIMoveBuffers(WindowPtr pParent, DDXPointRec ptOldOrg,
			       RegionPtr prgnSrc, CARD32 index);
static void TRIDENTDRITransitionTo2d(ScreenPtr pScreen);
static void TRIDENTDRITransitionTo3d(ScreenPtr pScreen);

static Bool
TRIDENTInitVisualConfigs(ScreenPtr pScreen)
{
  ScrnInfoPtr pScrn = xf86Screens[pScreen->myNum];
  TRIDENTPtr pTrident = TRIDENTPTR(pScrn);
  int numConfigs = 0;
  __GLXvisualConfig *pConfigs = 0;
  TRIDENTConfigPrivPtr pTRIDENTConfigs = 0;
  TRIDENTConfigPrivPtr *pTRIDENTConfigPtrs = 0;
  int i, db, stencil, accum, depth;

  switch (pScrn->bitsPerPixel) {
  case 8:
  case 16:
    numConfigs = 16;

    if (!(pConfigs = (__GLXvisualConfig*)xcalloc(sizeof(__GLXvisualConfig),
						   numConfigs))) {
      return FALSE;
    }
    if (!(pTRIDENTConfigs = (TRIDENTConfigPrivPtr)xcalloc(sizeof(TRIDENTConfigPrivRec),
						     numConfigs))) {
      xfree(pConfigs);
      return FALSE;
    }
    if (!(pTRIDENTConfigPtrs = (TRIDENTConfigPrivPtr*)xcalloc(sizeof(TRIDENTConfigPrivPtr),
							 numConfigs))) {
      xfree(pConfigs);
      xfree(pTRIDENTConfigs);
      return FALSE;
    }
    for (i=0; i<numConfigs; i++)
      pTRIDENTConfigPtrs[i] = &pTRIDENTConfigs[i];

    i=0;
    depth=1;
    for (db = 0; db <=1; db++) {
      for (depth = 0; depth<=1; depth++) {
	for (accum = 0; accum <= 1; accum++) {
	  for (stencil = 0; stencil <= 1; stencil++) {
	    pConfigs[i].vid = -1;
	    pConfigs[i].class = -1;
	    pConfigs[i].rgba = TRUE;
	    pConfigs[i].redSize = 5;
	    pConfigs[i].greenSize = 6;
	    pConfigs[i].blueSize = 5;
	    pConfigs[i].redMask = 0x0000F800;
	    pConfigs[i].greenMask = 0x000007E0;
	    pConfigs[i].blueMask = 0x0000001F;
	    pConfigs[i].alphaMask = 0;
	    if (accum) {
	      pConfigs[i].accumRedSize = 16;
	      pConfigs[i].accumGreenSize = 16;
	      pConfigs[i].accumBlueSize = 16;
	      pConfigs[i].accumAlphaSize = 0;
	    } else {
	      pConfigs[i].accumRedSize = 0;
	      pConfigs[i].accumGreenSize = 0;
	      pConfigs[i].accumBlueSize = 0;
	      pConfigs[i].accumAlphaSize = 0;
	    }
	    if (db)
	      pConfigs[i].doubleBuffer = TRUE;
	    else
	      pConfigs[i].doubleBuffer = FALSE;
	    pConfigs[i].stereo = FALSE;
	    pConfigs[i].bufferSize = 16;
	    if (depth) {
#if 0
	      if (p->cpp>2)
		pConfigs[i].depthSize = 24;
	      else
#endif
		pConfigs[i].depthSize = 16;
	    } else {
	      pConfigs[i].depthSize = 0;
	    }
	    if (stencil)
	      pConfigs[i].stencilSize = 8;
	    else
	      pConfigs[i].stencilSize = 0;
	    pConfigs[i].auxBuffers = 0;
	    pConfigs[i].level = 0;
	    if (stencil || accum)
	      pConfigs[i].visualRating = GLX_SLOW_VISUAL_EXT;
	    else
	      pConfigs[i].visualRating = GLX_NONE_EXT;
	    pConfigs[i].transparentPixel = 0;
	    pConfigs[i].transparentRed = 0;
	    pConfigs[i].transparentGreen = 0;
	    pConfigs[i].transparentBlue = 0;
	    pConfigs[i].transparentAlpha = 0;
	    pConfigs[i].transparentIndex = 0;
	    i++;
	  }
	}
      }
    }
    if (i!=numConfigs) {
      xf86DrvMsg(pScreen->myNum, X_ERROR,
                 "[dri] TRIDENTInitVisualConfigs: wrong number of visuals\n");
      return FALSE;
    }
    break; /* 16bpp */

  case 24:
  case 32:
    numConfigs = 8;

    pConfigs = (__GLXvisualConfig*) xcalloc(sizeof(__GLXvisualConfig), numConfigs);
    if (!pConfigs)
      return FALSE;

    pTRIDENTConfigs = (TRIDENTConfigPrivPtr) xcalloc(sizeof(TRIDENTConfigPrivRec), numConfigs);
    if (!pTRIDENTConfigs) {
      xfree(pConfigs);
      return FALSE;
    }

    pTRIDENTConfigPtrs = (TRIDENTConfigPrivPtr *) xcalloc(sizeof(TRIDENTConfigPrivPtr), numConfigs);
    if (!pTRIDENTConfigPtrs) {
      xfree(pConfigs);
      xfree(pTRIDENTConfigs);
      return FALSE;
    }

    for (i = 0; i < numConfigs; i++)
      pTRIDENTConfigPtrs[i] = &pTRIDENTConfigs[i];

    i=0;
    for (db = 0; db <=1; db++) {
      for (depth = 0; depth<=1; depth++) {
         /*stencil = depth;*/  /* Z and stencil share the same memory */
	for (accum = 0; accum <= 1; accum++) {
           /*for (stencil = 0; stencil <=1; stencil++) {*/
           stencil = depth;
	    pConfigs[i].vid = -1;
	    pConfigs[i].class = -1;
	    pConfigs[i].rgba = TRUE;
	    pConfigs[i].redSize = 8;
	    pConfigs[i].greenSize = 8;
	    pConfigs[i].blueSize = 8;
	    pConfigs[i].alphaSize = (pScrn->bitsPerPixel==32) ? 8 : 0;
	    pConfigs[i].redMask   = 0x00ff0000;
	    pConfigs[i].greenMask = 0x0000ff00;
	    pConfigs[i].blueMask  = 0x000000ff;
	    pConfigs[i].alphaMask = (pScrn->bitsPerPixel==32) ? 0xff000000 : 0;
	    if (accum) {
	      pConfigs[i].accumRedSize = 16;
	      pConfigs[i].accumGreenSize = 16;
	      pConfigs[i].accumBlueSize = 16;
	      pConfigs[i].accumAlphaSize = (pScrn->bitsPerPixel==32) ? 16 : 0;
	    } else {
	      pConfigs[i].accumRedSize = 0;
	      pConfigs[i].accumGreenSize = 0;
	      pConfigs[i].accumBlueSize = 0;
	      pConfigs[i].accumAlphaSize = 0;
	    }
	    if (db)
	      pConfigs[i].doubleBuffer = TRUE;
	    else
	      pConfigs[i].doubleBuffer = FALSE;
	    pConfigs[i].stereo = FALSE;
	    pConfigs[i].bufferSize = 16;
	    pConfigs[i].depthSize = 24;
	    pConfigs[i].stencilSize = 8;
	    pConfigs[i].auxBuffers = 0;
	    pConfigs[i].level = 0;
	    if (accum)
	      pConfigs[i].visualRating = GLX_SLOW_VISUAL_EXT;
	    else
	      pConfigs[i].visualRating = GLX_NONE_EXT;
	    pConfigs[i].transparentPixel = 0;
	    pConfigs[i].transparentRed = 0;
	    pConfigs[i].transparentGreen = 0;
	    pConfigs[i].transparentBlue = 0;
	    pConfigs[i].transparentAlpha = 0;
	    pConfigs[i].transparentIndex = 0;
	    i++;
         /*}*/
	}
      }
    }
    if (i!=numConfigs) {
      xf86DrvMsg(pScreen->myNum, X_ERROR,
                 "[dri] TRIDENTInitVisualConfigs: wrong number of visuals\n");
      return FALSE;
    }
    break;
  }
  pTrident->numVisualConfigs = numConfigs;
  pTrident->pVisualConfigs = pConfigs;
  pTrident->pVisualConfigsPriv = pTRIDENTConfigs;
  GlxSetVisualConfigs(numConfigs, pConfigs, (void**)pTRIDENTConfigPtrs);
  return TRUE;
}

static void
TRIDENTDoWakeupHandler(int screenNum, pointer wakeupData, unsigned long result,
		    pointer pReadmask)
{
  ScreenPtr pScreen = screenInfo.screens[screenNum];
  ScrnInfoPtr pScrn = xf86Screens[pScreen->myNum];

#if 0
  TridentNeedSync(pScrn);
#endif
}

static void
TRIDENTDoBlockHandler(int screenNum, pointer blockData, pointer pTimeout,
		  pointer pReadmask)
{
  ScreenPtr pScreen = screenInfo.screens[screenNum];
  ScrnInfoPtr pScrn = xf86Screens[pScreen->myNum];

#if 0
  TDFXCheckSync(pScrn);
#endif
}

Bool TRIDENTDRIScreenInit(ScreenPtr pScreen)
{
  ScrnInfoPtr pScrn = xf86Screens[pScreen->myNum];
  TRIDENTPtr pTrident = TRIDENTPTR(pScrn);
  DRIInfoPtr pDRIInfo;
  TRIDENTDRIPtr pTridentDRI;
  Bool bppOk = FALSE;

#if 0
  switch (pScrn->bitsPerPixel) {
  case 16:
    bppOk = TRUE;
    break;
  case 32:
    if (pTrident->ChipType > PCI_CHIP_VOODOO3) {
      bppOk = TRUE;
    }
    break;
  }
  if (!bppOk) {
    xf86DrvMsg(pScreen->myNum, X_ERROR,
            "[dri] trident DRI not supported in %d bpp mode, disabling DRI.\n",
            (pScrn->bitsPerPixel));
    if (prident->ChipType <= PCI_CHIP_VOODOO3) {
      xf86DrvMsg(pScreen->myNum, X_INFO,
              "[dri] To use DRI, invoke the server using 16 bpp\n"
	      "\t(-depth 15 or -depth 16).\n");
    } else {
      xf86DrvMsg(pScreen->myNum, X_INFO,
              "[dri] To use DRI, invoke the server using 16 bpp\n"
	      "\t(-depth 15 or -depth 16) or 32 bpp (-depth 24 -fbbpp 32).\n");
    }
    return FALSE;
  }
#endif

    /* Check that the GLX, DRI, and DRM modules have been loaded by testing
       for canonical symbols in each module. */
    if (!xf86LoaderCheckSymbol("GlxSetVisualConfigs")) return FALSE;
    if (!xf86LoaderCheckSymbol("DRIScreenInit"))       return FALSE;
    if (!xf86LoaderCheckSymbol("drmAvailable"))        return FALSE;
    if (!xf86LoaderCheckSymbol("DRIQueryVersion")) {
      xf86DrvMsg(pScreen->myNum, X_ERROR,
                 "TRIDENTDRIScreenInit failed (libdri.a too old)\n");
      return FALSE;
    }

  /* Check the DRI version */
  {
    int major, minor, patch;
    DRIQueryVersion(&major, &minor, &patch);
    if (major != 4 || minor < 0) {
      xf86DrvMsg(pScreen->myNum, X_ERROR,
                 "[dri] TRIDENTDRIScreenInit failed because of a version mismatch.\n"
                 "[dri] libDRI version is %d.%d.%d but version 4.0.x is needed.\n"
                 "[dri] Disabling the DRI.\n",
                 major, minor, patch);
      return FALSE;
    }
  }

  pDRIInfo = DRICreateInfoRec();
  if (!pDRIInfo) {
    xf86DrvMsg(pScreen->myNum, X_ERROR,
               "[dri] DRICreateInfoRect() failed, disabling DRI.\n");
    return FALSE;
  }

  pTrident->pDRIInfo = pDRIInfo;

  pDRIInfo->drmDriverName = TRIDENTKernelDriverName;
  pDRIInfo->clientDriverName = TRIDENTClientDriverName;
  pDRIInfo->busIdString = xalloc(64);
  sprintf(pDRIInfo->busIdString, "PCI:%d:%d:%d",
	  ((pciConfigPtr)pTrident->PciInfo->thisCard)->busnum,
	  ((pciConfigPtr)pTrident->PciInfo->thisCard)->devnum,
	  ((pciConfigPtr)pTrident->PciInfo->thisCard)->funcnum);
  pDRIInfo->ddxDriverMajorVersion = TRIDENT_MAJOR_VERSION;
  pDRIInfo->ddxDriverMinorVersion = TRIDENT_MINOR_VERSION;
  pDRIInfo->ddxDriverPatchVersion = TRIDENT_PATCHLEVEL;
  pDRIInfo->frameBufferPhysicalAddress = pTrident->FbAddress;
  pDRIInfo->frameBufferSize = pTrident->FbMapSize;
  pDRIInfo->frameBufferStride = pScrn->displayWidth;
  pDRIInfo->ddxDrawableTableEntry = TRIDENT_MAX_DRAWABLES;

#if 0
  pDRIInfo->wrap.ValidateTree = 0;
  pDRIInfo->wrap.PostValidateTree = 0;
  pDRIInfo->wrap.BlockHandler = TRIDENTDoBlockHandler;
  pDRIInfo->wrap.WakeupHandler = TRIDENTDoWakeupHandler;
#endif

  if (SAREA_MAX_DRAWABLES < TRIDENT_MAX_DRAWABLES)
    pDRIInfo->maxDrawableTableEntry = SAREA_MAX_DRAWABLES;
  else
    pDRIInfo->maxDrawableTableEntry = TRIDENT_MAX_DRAWABLES;

#ifdef NOT_DONE
  /* FIXME need to extend DRI protocol to pass this size back to client
   * for SAREA mapping that includes a device private record
   */
  pDRIInfo->SAREASize =
    ((sizeof(XF86DRISAREARec) + 0xfff) & 0x1000); /* round to page */
  /* + shared memory device private rec */
#else
  /* For now the mapping works by using a fixed size defined
   * in the SAREA header
   */
  if (sizeof(XF86DRISAREARec)+sizeof(TRIDENTSAREAPriv)>SAREA_MAX) {
    xf86DrvMsg(pScreen->myNum, X_ERROR, "Data does not fit in SAREA\n");
    return FALSE;
  }
  pDRIInfo->SAREASize = SAREA_MAX;
#endif

  if (!(pTridentDRI = (TRIDENTDRIPtr)xcalloc(sizeof(TRIDENTDRIRec),1))) {
    xf86DrvMsg(pScreen->myNum, X_ERROR,
               "[dri] DRI memory allocation failed, disabling DRI.\n");
    DRIDestroyInfoRec(pTrident->pDRIInfo);
    pTrident->pDRIInfo=0;
    return FALSE;
  }
  pDRIInfo->devPrivate = pTridentDRI;
  pDRIInfo->devPrivateSize = sizeof(TRIDENTDRIRec);
  pDRIInfo->contextSize = sizeof(TRIDENTDRIContextRec);

  pDRIInfo->CreateContext = TRIDENTCreateContext;
  pDRIInfo->DestroyContext = TRIDENTDestroyContext;
  pDRIInfo->SwapContext = TRIDENTDRISwapContext;
  pDRIInfo->InitBuffers = TRIDENTDRIInitBuffers;
  pDRIInfo->MoveBuffers = TRIDENTDRIMoveBuffers;
  pDRIInfo->OpenFullScreen = TRIDENTDRIOpenFullScreen;
  pDRIInfo->CloseFullScreen = TRIDENTDRICloseFullScreen;
#if 0
  pDRIInfo->TransitionTo2d = TRIDENTDRITransitionTo2d;
  pDRIInfo->TransitionTo3d = TRIDENTDRITransitionTo3d;
#endif
  pDRIInfo->bufferRequests = DRI_ALL_WINDOWS;

  pDRIInfo->createDummyCtx = FALSE;
  pDRIInfo->createDummyCtxPriv = FALSE;

  if (!DRIScreenInit(pScreen, pDRIInfo, &pTrident->drmSubFD)) {
    xfree(pDRIInfo->devPrivate);
    pDRIInfo->devPrivate=0;
    DRIDestroyInfoRec(pTrident->pDRIInfo);
    pTrident->pDRIInfo=0;
    xf86DrvMsg(pScreen->myNum, X_ERROR,
               "[dri] DRIScreenInit failed, disabling DRI.\n");

    return FALSE;
  }

  /* Check the Trident DRM version */
  {
     drmVersionPtr version = drmGetVersion(pTrident->drmSubFD);
     if (version) {
        if (version->version_major != 1 ||
            version->version_minor < 0) {
           /* incompatible drm version */
           xf86DrvMsg(pScreen->myNum, X_ERROR,
                      "[dri] TRIDENTDRIScreenInit failed because of a version mismatch.\n"
                      "[dri] trident.o kernel module version is %d.%d.%d but version 1.0.x is needed.\n"
                      "[dri] Disabling the DRI.\n",
                      version->version_major,
                      version->version_minor,
                      version->version_patchlevel);
           TRIDENTDRICloseScreen(pScreen);
           drmFreeVersion(version);
           return FALSE;
        }
        drmFreeVersion(version);
     }
  }

  if (drmAddMap(pTrident->drmSubFD, (drmHandle)pTrident->IOAddress,
		0x20000, DRM_REGISTERS, 0, &pTridentDRI->regs)<0) {
    TRIDENTDRICloseScreen(pScreen);
    xf86DrvMsg(pScreen->myNum, X_ERROR, "drmAddMap failed, disabling DRI.\n");
    return FALSE;
  }
  xf86DrvMsg(pScreen->myNum, X_INFO, "[drm] Registers = 0x%08lx\n",
	       pTridentDRI->regs);

  if (!(TRIDENTInitVisualConfigs(pScreen))) {
    TRIDENTDRICloseScreen(pScreen);
    xf86DrvMsg(pScreen->myNum, X_ERROR, "TRIDENTInitVisualConfigs failed, disabling DRI.\n");
    return FALSE;
  }
  xf86DrvMsg(pScrn->scrnIndex, X_INFO, "visual configs initialized\n" );

  pTridentDRI->backOffset = pScrn->videoRam * 1024 - 
      ((pScrn->displayWidth * pScrn->bitsPerPixel / 8 * pScrn->virtualY) * 2) - 4096;
  pTridentDRI->backPitch = pScrn->displayWidth;

  pTridentDRI->depthOffset = pScrn->videoRam * 1024 -
      (pScrn->displayWidth * pScrn->bitsPerPixel / 8 * pScrn->virtualY) - 4096;
  pTridentDRI->depthPitch = pScrn->displayWidth;

  return TRUE;
}

void
TRIDENTDRICloseScreen(ScreenPtr pScreen)
{
  ScrnInfoPtr pScrn = xf86Screens[pScreen->myNum];
  TRIDENTPtr pTrident = TRIDENTPTR(pScrn);

  DRICloseScreen(pScreen);

  if (pTrident->pDRIInfo) {
    if (pTrident->pDRIInfo->devPrivate) {
      xfree(pTrident->pDRIInfo->devPrivate);
      pTrident->pDRIInfo->devPrivate=0;
    }
    DRIDestroyInfoRec(pTrident->pDRIInfo);
    pTrident->pDRIInfo=0;
  }
  if (pTrident->pVisualConfigs) xfree(pTrident->pVisualConfigs);
  if (pTrident->pVisualConfigsPriv) xfree(pTrident->pVisualConfigsPriv);
}

static Bool
TRIDENTCreateContext(ScreenPtr pScreen, VisualPtr visual,
		  drmContext hwContext, void *pVisualConfigPriv,
		  DRIContextType contextStore)
{
  return TRUE;
}

static void
TRIDENTDestroyContext(ScreenPtr pScreen, drmContext hwContext,
		   DRIContextType contextStore)
{
}

Bool
TRIDENTDRIFinishScreenInit(ScreenPtr pScreen)
{
  ScrnInfoPtr pScrn = xf86Screens[pScreen->myNum];
  TRIDENTPtr pTrident = TRIDENTPTR(pScrn);
  TRIDENTDRIPtr pTridentDRI;
  FBAreaPtr fbarea;
  int width_bytes = pScrn->displayWidth * pScrn->bitsPerPixel / 8;

  pTrident->pDRIInfo->driverSwapMethod = DRI_HIDE_X_CONTEXT;

  pTridentDRI=(TRIDENTDRIPtr)pTrident->pDRIInfo->devPrivate;

  pTridentDRI->deviceID=pTrident->PciInfo->chipType;
  pTridentDRI->frontOffset = 0;
  pTridentDRI->frontPitch = pScrn->displayWidth;
  pTridentDRI->width=pScrn->virtualX;
  pTridentDRI->height=pScrn->virtualY;
  pTridentDRI->mem=pScrn->videoRam*1024;
  pTridentDRI->cpp = pScrn->bitsPerPixel / 8;

  pTridentDRI->sarea_priv_offset = sizeof(XF86DRISAREARec);

  return DRIFinishScreenInit(pScreen);
}

static void
TRIDENTDRISwapContext(ScreenPtr pScreen, DRISyncType syncType,
		   DRIContextType oldContextType, void *oldContext,
		   DRIContextType newContextType, void *newContext)
{
}

static void
TRIDENTDRIInitBuffers(WindowPtr pWin, RegionPtr prgn, CARD32 index)
{
  ScreenPtr pScreen = pWin->drawable.pScreen;
  ScrnInfoPtr pScrn = xf86Screens[pScreen->myNum];
  TRIDENTPtr pTrident = TRIDENTPTR(pScrn);
  BoxPtr pbox;
  int nbox;

  /* It looks nicer if these start out black */
  pbox = REGION_RECTS(prgn);
  nbox = REGION_NUM_RECTS(prgn);

#if 0
  TridentSetupForSolidFill(pScrn, 0, GXcopy, -1);
  while (nbox--) {
    TDFXSelectBuffer(pTDFX, TDFX_BACK);
    TDFXSubsequentSolidFillRect(pScrn, pbox->x1, pbox->y1,
				pbox->x2-pbox->x1, pbox->y2-pbox->y1);
    TDFXSelectBuffer(pTDFX, TDFX_DEPTH);
    TDFXSubsequentSolidFillRect(pScrn, pbox->x1, pbox->y1,
				pbox->x2-pbox->x1, pbox->y2-pbox->y1);
    pbox++;
  }
  TRIDENTSelectBuffer(pTrident, TRIDENT_FRONT);

  pTrident->AccelInfoRec->NeedToSync = TRUE;
#endif
}

static void
TRIDENTDRIMoveBuffers(WindowPtr pParent, DDXPointRec ptOldOrg,
		   RegionPtr prgnSrc, CARD32 index)
{
  ScreenPtr pScreen = pParent->drawable.pScreen;
  ScrnInfoPtr pScrn = xf86Screens[pScreen->myNum];
  TRIDENTPtr pTrident = TRIDENTPTR(pScrn);
  int dx, dy, xdir, ydir, i, x, y, nbox;
  BoxPtr pbox;

  dx = pParent->drawable.x - ptOldOrg.x;
  dy = pParent->drawable.y - ptOldOrg.y;

  DRIMoveBuffersHelper(pScreen, dx, dy, &xdir, &ydir, prgnSrc);

  pbox = REGION_RECTS(prgnSrc);
  nbox = REGION_NUM_RECTS(prgnSrc);

#if 0
  TDFXSetupForScreenToScreenCopy(pScrn, xdir, ydir, GXcopy, ~0, -1);

  TDFXSelectBuffer(pTDFX, TDFX_BACK);
  for(i = 0; i < nbox; i++) {
     x = pbox[i].x1;
     y = pbox[i].y1;
     TDFXSubsequentScreenToScreenCopy(pScrn, x, y, x+dx, y+dy, 
                                      pbox[i].x2 - x, pbox[i].y2 - y);
  }

  TDFXSelectBuffer(pTDFX, TDFX_DEPTH);
  for(i = 0; i < nbox; i++) {
     x = pbox[i].x1;
     y = pbox[i].y1;
     TDFXSubsequentScreenToScreenCopy(pScrn, x, y, x+dx, y+dy, 
                                      pbox[i].x2 - x, pbox[i].y2 - y);
  }

  TDFXSelectBuffer(pTDFX, TDFX_FRONT);

  pTrident->AccelInfoRec->NeedToSync = TRUE;
#endif
}

static Bool
TRIDENTDRIOpenFullScreen(ScreenPtr pScreen)
{
  return TRUE;
}

static Bool
TRIDENTDRICloseFullScreen(ScreenPtr pScreen)
{
  return TRUE;
}

#if 0
static void
TDFXDRITransitionTo2d(ScreenPtr pScreen)
{
  ScrnInfoPtr pScrn = xf86Screens[pScreen->myNum];
  TDFXPtr pTDFX = TDFXPTR(pScrn);

  xf86FreeOffscreenArea(pTDFX->reservedArea); 
}

static void
TDFXDRITransitionTo3d(ScreenPtr pScreen)
{
  ScrnInfoPtr pScrn = xf86Screens[pScreen->myNum];
  TDFXPtr pTDFX = TDFXPTR(pScrn);
  FBAreaPtr pArea;

  if(pTDFX->overlayBuffer) {
	xf86FreeOffscreenLinear(pTDFX->overlayBuffer);
	pTDFX->overlayBuffer = NULL;
  }

  if(pTDFX->textureBuffer) {
	xf86FreeOffscreenArea(pTDFX->textureBuffer);
	pTDFX->textureBuffer = NULL;
  }

  xf86PurgeUnlockedOffscreenAreas(pScreen);
  
  pArea = xf86AllocateOffscreenArea(pScreen, pScrn->displayWidth,
				    pTDFX->pixmapCacheLinesMin,
				    pScrn->displayWidth, NULL, NULL, NULL);
  pTDFX->reservedArea = xf86AllocateOffscreenArea(pScreen, pScrn->displayWidth,
			pTDFX->pixmapCacheLinesMax - pTDFX->pixmapCacheLinesMin,
			pScrn->displayWidth, NULL, NULL, NULL);
  xf86FreeOffscreenArea(pArea);
}
#endif
