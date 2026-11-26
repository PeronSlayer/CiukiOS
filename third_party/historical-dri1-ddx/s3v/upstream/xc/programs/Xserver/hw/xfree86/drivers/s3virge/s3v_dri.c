/*
 * Author: Max Lingua <sunmax@libero.it>
 */

#include "xf86.h"
#include "xf86_OSproc.h"
#include "xf86_ansic.h"
#include "xf86Priv.h"

#include "xf86PciInfo.h"
#include "xf86Pci.h"

#include "windowstr.h"

#include "GL/glxtokens.h"

#include "s3v.h"
#include "s3v_dri.h"

static char S3VKernelDriverName[] = "s3v";
static char S3VClientDriverName[] = "s3v";

static int S3VInitVisualConfigs(ScreenPtr pScreen);
static int S3VCreateContext(ScreenPtr pScreen, VisualPtr visual,
			      drmContext hwContext, void *pVisualConfigPriv,
			      DRIContextType contextStore);
static void S3VDestroyContext(ScreenPtr pScreen, drmContext hwContext,
			       DRIContextType contextStore);
static void S3VDRISwapContext(ScreenPtr pScreen, DRISyncType syncType,
			       DRIContextType readContextType,
			       void *readContextStore,
			       DRIContextType writeContextType,
			       void *writeContextStore);
static void S3VDRIInitBuffers(WindowPtr pWin, RegionPtr prgn, CARD32 index);
static void S3VDRIMoveBuffers(WindowPtr pParent, DDXPointRec ptOldOrg,
			       RegionPtr prgnSrc, CARD32 index);

extern void GlxSetVisualConfigs(int nconfigs,
				__GLXvisualConfig *configs,
				void **configprivs);

int S3VCleanupDma(ScrnInfoPtr pScrn)
{
   S3VPtr ps3v = S3VPTR(pScrn);
   int ret_val;
   drmS3VInit info;

   memset( &info, 0, sizeof(drmS3VInit) );

   info.func = S3V_CLEANUP_DMA;

   ret_val = drmCommandWrite( ps3v->drmFD, DRM_S3V_INIT_DMA, 
                          &info, sizeof(drmS3VInit) );

   if (ret_val < 0)
      xf86DrvMsg(pScrn->scrnIndex, X_ERROR, "[dri] S3V Dma Cleanup Failed\n");
   return ret_val;
}

int S3VInitDma(ScrnInfoPtr pScrn)
{
   S3VPtr ps3v = S3VPTR(pScrn);
   S3VDRIPtr ps3vDRI = (S3VDRIPtr) ps3v->pDRIInfo->devPrivate; 
   drmS3VInit info;
   int ret_val = 0;

   memset( &info, 0, sizeof(drmS3VInit) );

   info.pcimode = TRUE;

   info.mmio_offset = (unsigned int)ps3vDRI->registerHandle;
   xf86DrvMsg(pScrn->scrnIndex, X_INFO,
                 "[drm] info.mmio_offset = %x\n", info.mmio_offset);

   if (!info.pcimode)
   {
      info.buffers_offset = (unsigned int)ps3vDRI->dmaBufHandle;
   }
   else
   {
       info.buffers_offset = 0;
   }
   xf86DrvMsg(pScrn->scrnIndex, X_INFO,
              "[drm] info.buffers_offset = %x\n", info.buffers_offset);

   info.sarea_priv_offset = sizeof(XF86DRISAREARec);

   info.func = S3V_INIT_DMA;
   info.front_offset = 0;
   info.back_offset = ps3v->backOffset;
   info.depth_offset = ps3v->depthOffset;
   info.front_width = pScrn->virtualX;
   info.front_height = pScrn->virtualY;
   info.front_pitch = ps3v->frontPitch;

   ret_val = drmCommandWrite( ps3v->drmFD, DRM_S3V_INIT_DMA, 
                          &info, sizeof(drmS3VInit) );

   if(ret_val < 0) {
      xf86DrvMsg(pScrn->scrnIndex, X_ERROR,
      "[drm] S3V Dma Initialization failed.\n");
      return FALSE;
   }
   else
   {
      xf86DrvMsg(pScrn->scrnIndex, X_INFO, "[drm] S3V Dma Initialized\n");
   }
   return TRUE;
}

static int S3VDRIBufInit(S3VPtr info, ScreenPtr pScreen)
{
		/*	info->bufNumBufs = drmAddBufs(info->drmFD,
			xf86ConfigDRI.bufs[i].count,
			xf86ConfigDRI.bufs[i].size,
			...
		 */
#if 0
		info->bufNumBufs = drmAddBufs(info->drmFD,
						2, /* S3V_DMA_BUF_NR, */
						16, /* S3V_DMA_BUF_SZ, */
						0, /* DRM_SG_BUFFER, */
						/* FIXME only if I set 0 (vs. DRM_SG_BUFFER) I will *
						 * get dmabufs instead of mappings when I do		*
						 * "cat /proc/dri/0/mem"							*/
						0 /* info->bufMapStart*/ ); /* dmaBufOffset */

		if (info->bufNumBufs <= 0) {
				xf86DrvMsg(pScreen->myNum, X_ERROR,
								"[drm] Could not create DMA buffers list\n");
/*				return FALSE; */ 
		}

		xf86DrvMsg(pScreen->myNum, X_INFO,
						"[drm] Added %d %d byte DMA buffers\n",
						info->bufNumBufs, S3V_DMA_BUF_SZ);

		info->buffers = drmMapBufs(info->drmFD);

		if (!info->buffers) {
				xf86DrvMsg(pScreen->myNum, X_ERROR,
								"[drm] Failed to map DMA buffers list\n");
				return FALSE;
		}

		xf86DrvMsg(pScreen->myNum, X_INFO,
						"[drm] Mapped %d DMA buffers with %p\n",
						info->buffers->count, info->buffers);
#endif
		xf86EnablePciBusMaster(info->PciInfo, TRUE);

		return TRUE;
}

#if 0
static int
S3VControlInit(int drmSubFD, int irq)
{
    int retcode;

    if ((retcode = drmCtlInstHandler(drmSubFD, irq))) return 1;
    return 0;
}
#endif

static int
S3VInitVisualConfigs(ScreenPtr pScreen)
{
   ScrnInfoPtr pScrn = xf86Screens[pScreen->myNum];
   S3VPtr ps3v = S3VPTR(pScrn);
   int numConfigs = 0;
   __GLXvisualConfig *pConfigs = NULL; /* 0; */
   S3VConfigPrivPtr ps3vConfigs = NULL; /* 0; */
   S3VConfigPrivPtr *ps3vConfigPtrs = NULL; /* 0; */
   int accum, stencil, db, depth;
   int i;

   switch (pScrn->bitsPerPixel) {
      case 8:
      case 32:
         break;
      case 15:
      case 16:
      case 24:
         numConfigs = 8;
         pConfigs = (__GLXvisualConfig *)
            xcalloc(sizeof(__GLXvisualConfig), numConfigs);
         if (!pConfigs)
	    return FALSE;
         ps3vConfigs = (S3VConfigPrivPtr)
            xcalloc(sizeof(S3VConfigPrivRec), numConfigs);
         if (!ps3vConfigs) {
            xfree(pConfigs);
            return FALSE;
         }
         ps3vConfigPtrs = (S3VConfigPrivPtr *)
         xcalloc(sizeof(S3VConfigPrivPtr), numConfigs);
         if (!ps3vConfigPtrs) {
            xfree(pConfigs);
            xfree(ps3vConfigs);
            return FALSE;
         }

         for (i=0; i<numConfigs; i++)
            ps3vConfigPtrs[i] = &ps3vConfigs[i];
	    
         i = 0;
         depth = 1;
         for (accum = 0; accum <= 1; accum++) {
            for (stencil = 0; stencil <= 1; stencil++) {
               for (db = 1; db >= 0; db--) {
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
                     pConfigs[i].accumAlphaSize = 16;
                  }
                  else {
                     pConfigs[i].accumRedSize = 0;
                     pConfigs[i].accumGreenSize = 0;
                     pConfigs[i].accumBlueSize = 0;
                     pConfigs[i].accumAlphaSize = 0;
                  }
		  
                  pConfigs[i].doubleBuffer = db ? TRUE : FALSE;
                  pConfigs[i].stereo = FALSE;
                  pConfigs[i].bufferSize = 16;
		
                  if (depth)
		     pConfigs[i].depthSize = 16;
                  else
                     pConfigs[i].depthSize = 0;
		     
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

      assert(i == numConfigs);
      break;
   }

   ps3v->numVisualConfigs = numConfigs;
   ps3v->pVisualConfigs = pConfigs;
   ps3v->pVisualConfigsPriv = ps3vConfigs;
   GlxSetVisualConfigs(numConfigs, pConfigs, (void**)ps3vConfigPtrs);
   return TRUE;
}

static int S3VDRIPciInit(S3VPtr info, ScreenPtr pScreen)
{
   unsigned int total;
   /* int ret; */
   /* FIXME: lightmap buf hack */
   info->dmaBufSize = S3V_DMA_BUF_NR * S3V_DMA_BUF_SZ;
   
   return TRUE;

   total = S3V_DMA_BUF_NR * S3V_DMA_BUF_SZ;

#if 0
   ret = drmScatterGatherAlloc(info->drmFD, total, &info->pciMemHandle);
   if (ret < 0) {
      xf86DrvMsg(pScreen->myNum, X_ERROR,
      "[pci] Out of memory (%d)\n", ret);
      return FALSE;
   }

   xf86DrvMsg(pScreen->myNum, X_INFO,
      "[pci] %d kB allocated with handle 0x%08x\n", total, info->pciMemHandle);
#endif

#if 1
   xf86DrvMsg(pScreen->myNum, X_INFO,
      "info->backOffset = 0x%x\n", info->backOffset);
   xf86DrvMsg(pScreen->myNum, X_INFO,
      "info->bufferSize = %i kb\n", info->bufferSize);
      
   info->backMapStart  = info->backOffset;/* 0; */
   info->depthMapStart = info->backMapStart + info->bufferSize;
   info->texMapStart   = info->depthMapStart + info->bufferSize;
   info->bufMapStart   = info->texMapStart + info->texSize;
   info->dmaBufSize    = S3V_DMA_BUF_NR * S3V_DMA_BUF_SZ;
#else
   xf86DrvMsg(pScreen->myNum, X_INFO,
      "info->bufferSize = %i kb\n", info->bufferSize);
   info->frontMapStart = 0; /* info->frontOffset; */
   info->backMapStart  = info->frontMapStart + info->bufferSize;
   /* info->backMapStartinfo->backOffset; */
   info->depthMapStart = info->depthOffset;
   info->texMapStart   = info->texOffset;
   info->bufMapStart   = info->texOffset + info->texSize;
   info->dmaBufSize    = S3V_DMA_BUF_NR * S3V_DMA_BUF_SZ;
#endif

   xf86DrvMsg(pScreen->myNum, X_INFO,
      "[pci] DONE\n");

   return TRUE;
}

static int S3VDRIMapInit(S3VPtr info, ScreenPtr pScreen)
{
   int bufs;

   /* FIXME: info ??? */

   /* Map IO registers */
   ScrnInfoPtr pScrn = xf86Screens[pScreen->myNum];
   S3VPtr ps3v = S3VPTR(pScrn);
   S3VDRIPtr ps3vDRI = (S3VDRIPtr) ps3v->pDRIInfo->devPrivate;

   ps3vDRI->regsSize=S3_NEWMMIO_REGSIZE;
   
   if (drmAddMap(ps3v->drmFD,
      (drmHandle)(ps3v->PciInfo->memBase[0]+S3_NEWMMIO_REGBASE),
      ps3vDRI->regsSize, DRM_REGISTERS, 0, &ps3vDRI->registerHandle) <0 )
      
      /* FIXME: 0 = DRM_READ_ONLY? do we need that flag? */
      /* NOTE: other drv split regs in read and write ones:gamma_dri.c,
         472-... */
      {
         xf86DrvMsg(pScreen->myNum, X_ERROR,
            "[drm] drmAddMap(regs) failed\n");
         DRICloseScreen(pScreen);
         return FALSE;
      }
      xf86DrvMsg(pScreen->myNum, X_INFO,
         "[drm] Registers = 0x%08lx\n",	ps3vDRI->registerHandle);

   bufs = drmAddBufs(info->drmFD,
                     S3V_DMA_BUF_NR,
                     S3V_DMA_BUF_SZ,
                     0, /* DRM_SG_BUFFER, */
                        /* FIXME only if I set 0 (vs. DRM_SG_BUFFER) I will *
                         * get dmabufs instead of mappings when I do        *
                         * "cat /proc/dri/0/mem"                            */
                     0 /* info->bufMapStart*/ ); /* dmaBufOffset */

   xf86DrvMsg(pScreen->myNum, X_INFO,
      "*** bufs(0) = %i\n", bufs);

#if 1
   bufs = drmAddBufs(info->drmFD,
                     1,
                     8192, /* 4K = 4MB physical memory */
                     0,
                     DRM_RESTRICTED /* flags */);

   xf86DrvMsg(pScrn->scrnIndex, X_INFO, "*** bufs(1) = %i\n", bufs);

   if (bufs <= 0) {
      xf86DrvMsg(pScrn->scrnIndex, X_INFO,
         "[drm] 0x%x failure adding page table buffer\n", bufs);
      DRICloseScreen(pScreen);
      return FALSE;
   }
#endif 
   info->buffers = drmMapBufs(info->drmFD);
   
   xf86DrvMsg(pScrn->scrnIndex, X_INFO,
      "[drm] buffers mapped with %p\n", info->buffers);
   xf86DrvMsg(pScrn->scrnIndex, X_INFO,
      "[drm] %d DMA buffers mapped\n", info->buffers->count);
		
   return TRUE;
}

int S3VDRIScreenInit(ScreenPtr pScreen)
{
   ScrnInfoPtr pScrn = xf86Screens[pScreen->myNum];
   S3VPtr ps3v = S3VPTR(pScrn);
   DRIInfoPtr pDRIInfo;
   S3VDRIPtr ps3vDRI;
   
   if (pScrn->depth != 16 && pScrn->depth !=15 && pScrn->depth !=24)
      return FALSE;

   /* Check that the GLX, DRI, and DRM modules have been loaded by testing
    * for known symbols in each module. */

   if (!xf86LoaderCheckSymbol("GlxSetVisualConfigs")) {
      xf86DrvMsg(pScreen->myNum, X_ERROR,
         "CheckSymbol: GlxSetVisualConfigs failed\n");
      return FALSE;
   }

   xf86DrvMsg(pScreen->myNum, X_INFO,
      "CheckSymbol: GlxSetVisualConfigs OK\n");

   if (!xf86LoaderCheckSymbol("DRIScreenInit")) {
      xf86DrvMsg(pScreen->myNum, X_ERROR,
         "CheckSymbol: DRIScreenInit failed\n");
      return FALSE;
   }

   xf86DrvMsg(pScreen->myNum, X_INFO,
      "CheckSymbol: DRIScreenInit OK\n");

   if (!xf86LoaderCheckSymbol("drmAvailable")) {
      xf86DrvMsg(pScreen->myNum, X_ERROR,
         "CheckSymbol: drmAvailable failed\n");
      return FALSE;
   }

   xf86DrvMsg(pScreen->myNum, X_INFO,
      "CheckSymbol: drmAvailable OK\n");

   if (!xf86LoaderCheckSymbol("DRIQueryVersion")) {
      xf86DrvMsg(pScreen->myNum, X_ERROR,
         "[dri] S3VDRIScreenInit failed (libdri.a too old)\n");
      return FALSE;
   }

   /* Check the DRI version */
   {
      int major, minor, patch;
      DRIQueryVersion(&major, &minor, &patch);
      if (major != 4 || minor < 0) {
         xf86DrvMsg(pScreen->myNum, X_ERROR,
            "[dri] S3VDRIScreenInit failed because of a version mismatch.\n"
            "[dri] libDRI version is %d.%d.%d but version 4.0.x is needed.\n"
            "[dri] Disabling DRI.\n", major, minor, patch);
         return FALSE;
      }
   }

   /* Create the DRI data structure, and fill it in before calling the
      DRIScreenInit(). */

   pDRIInfo = DRICreateInfoRec();
   if (!pDRIInfo) {
      xf86DrvMsg(pScreen->myNum, X_ERROR,
         "[dri] DRICreateInfoRec failed.  Disabling DRI.\n");
            return FALSE;
   }

   ps3v->pDRIInfo = pDRIInfo;
   ps3v->LockHeld = 0; /* FIXME: do we need it? */

   pDRIInfo->drmDriverName = S3VKernelDriverName;
   pDRIInfo->clientDriverName = S3VClientDriverName;
   pDRIInfo->busIdString = xalloc(64);

   sprintf(pDRIInfo->busIdString, "PCI:%d:%d:%d",
      ((pciConfigPtr)ps3v->PciInfo->thisCard)->busnum,
      ((pciConfigPtr)ps3v->PciInfo->thisCard)->devnum,
      ((pciConfigPtr)ps3v->PciInfo->thisCard)->funcnum);

   pDRIInfo->ddxDriverMajorVersion = S3VIRGE_VERSION_MAJOR;
   pDRIInfo->ddxDriverMinorVersion = S3VIRGE_VERSION_MINOR;
   pDRIInfo->ddxDriverPatchVersion = S3VIRGE_PATCHLEVEL;
   pDRIInfo->frameBufferPhysicalAddress = ps3v->PciInfo->memBase[0];
   
   pDRIInfo->frameBufferSize = ps3v->videoRambytes;

   pDRIInfo->frameBufferStride = pScrn->displayWidth*ps3v->cpp;
   pDRIInfo->ddxDrawableTableEntry = S3V_MAX_DRAWABLES;

   if (SAREA_MAX_DRAWABLES < S3V_MAX_DRAWABLES)
      pDRIInfo->maxDrawableTableEntry = SAREA_MAX_DRAWABLES;
   else
      pDRIInfo->maxDrawableTableEntry = S3V_MAX_DRAWABLES;

   /* For now the mapping works by using a fixed size defined
    * in the SAREA header
    */
   
   if (sizeof(XF86DRISAREARec)+sizeof(S3VSAREARec)>SAREA_MAX) {
      xf86DrvMsg(pScreen->myNum, X_ERROR, "[dri] Data does not fit in SAREA\n");
      return FALSE;
   }
   
   pDRIInfo->SAREASize = SAREA_MAX;

   if (!(ps3vDRI = (S3VDRIPtr)xcalloc(sizeof(S3VDRIRec),1))) {
      DRIDestroyInfoRec(ps3v->pDRIInfo);
      ps3v->pDRIInfo=0;
      return FALSE;
   }
   
   pDRIInfo->devPrivate = ps3vDRI;
   pDRIInfo->devPrivateSize = sizeof(S3VDRIRec);
   pDRIInfo->contextSize = sizeof(S3VDRIContextRec);

   pDRIInfo->CreateContext = S3VCreateContext;
   pDRIInfo->DestroyContext = S3VDestroyContext;
   pDRIInfo->SwapContext = S3VDRISwapContext;
   pDRIInfo->InitBuffers = S3VDRIInitBuffers;
   pDRIInfo->MoveBuffers = S3VDRIMoveBuffers;
   pDRIInfo->bufferRequests = DRI_ALL_WINDOWS;

   pDRIInfo->createDummyCtx = TRUE;
   pDRIInfo->createDummyCtxPriv = FALSE;
   
   if (!DRIScreenInit(pScreen, pDRIInfo, &ps3v->drmFD)) {
      xf86DrvMsg(pScreen->myNum, X_ERROR,
      "[dri] DRIScreenInit failed.  Disabling DRI.\n");
      
      xfree(pDRIInfo->devPrivate);
      pDRIInfo->devPrivate=0;
      DRIDestroyInfoRec(ps3v->pDRIInfo);
      ps3v->pDRIInfo=0;
      return FALSE;
   }

   /* Check the s3v DRM version */
   {
      drmVersionPtr version = drmGetVersion(ps3v->drmFD);
      if (version) {
         if (version->version_major != 2 ||
            version->version_minor < 0) {

            /* incompatible drm version */
            xf86DrvMsg(pScreen->myNum, X_ERROR,
            "[dri] S3VDRIScreenInit failed because of a version mismatch.\n"
            "[dri] s3v.o kernel module version is %d.%d.%d "
			"but version 2.0 or greater is needed.\n"
            "[dri] Disabling DRI.\n",
            version->version_major,
            version->version_minor,
            version->version_patchlevel);
	 
            S3VDRICloseScreen(pScreen);
            drmFreeVersion(version);
            return FALSE;
         }
   
         drmFreeVersion(version);
      }
   }

   /* Map MMIO regs */
   xf86DrvMsg(pScrn->scrnIndex, X_INFO, "Going to S3VDRIMapInit\n");

   if (!S3VDRIMapInit(ps3v, pScreen)) {
      S3VDRICloseScreen(pScreen);
      return FALSE;
   }

   xf86DrvMsg(pScrn->scrnIndex, X_INFO, "Coming from S3VDRIMapInit\n");

   /* Map buffers */
   xf86DrvMsg(pScrn->scrnIndex, X_INFO, "Going to S3VDRIPciInit\n");   
#if 1
   if (!S3VDRIPciInit(ps3v, pScreen)) {
      S3VDRICloseScreen(pScreen);
      return FALSE;
   }
#endif
   xf86DrvMsg(pScrn->scrnIndex, X_INFO, "Coming from S3VDRIPciInit\n");

   /* Init IRQ */
#if 0
   xf86DrvMsg(pScrn->scrnIndex, X_INFO, "Trying to set IRQ\n");

   ps3v->irq = -1;

   if (ps3v->irq <= 0) {
      ps3v->irq = drmGetInterruptFromBusID(ps3v->drmFD,
                           ((pciConfigPtr)ps3v->PciInfo
                        ->thisCard)->busnum,
                           ((pciConfigPtr)ps3v->PciInfo
                        ->thisCard)->devnum,
                           ((pciConfigPtr)ps3v->PciInfo
                        ->thisCard)->funcnum);
   }

   xf86DrvMsg(pScrn->scrnIndex, X_INFO, "IRQ = %i\n", ps3v->irq);

   if ( (ps3v->irq <= 0) ||
      S3VControlInit(ps3v->drmFD, ps3v->irq) ) {
      xf86DrvMsg(pScrn->scrnIndex, X_INFO,
         "[drm] cannot initialize dma with IRQ %d\n",
         ps3v->irq);
      DRICloseScreen(pScreen);
      return FALSE;
    }
#endif

   /* Init visual */
   xf86DrvMsg(pScrn->scrnIndex, X_INFO, "Going to S3VInitVisualConfigs\n");

   if (!(S3VInitVisualConfigs(pScreen))) {
      xf86DrvMsg(pScreen->myNum, X_ERROR,
      "[dri] S3VInitVisualConfigs failed.  Disabling DRI.\n");
      DRICloseScreen(pScreen);
      return FALSE;
   }

   xf86DrvMsg(pScrn->scrnIndex, X_INFO, "Coming from S3VInitVisualConfigs\n");
   xf86DrvMsg(pScrn->scrnIndex, X_INFO, "[dri] Visual configs initialized\n");

   return TRUE;
}

void S3VDRICloseScreen(ScreenPtr pScreen)
{
   ScrnInfoPtr pScrn = xf86Screens[pScreen->myNum];
   S3VPtr ps3v = S3VPTR(pScrn);

   S3VCleanupDma(pScrn);

   /* De-allocate vertex buffers */
   if (ps3v->buffers) {
      drmUnmapBufs(ps3v->buffers);
      ps3v->buffers = NULL;
   }
/*
   if (ps3v->pciMemHandle) {
      drmScatterGatherFree(ps3v->drmFD, ps3v->pciMemHandle);
         ps3v->pciMemHandle = 0;
   }
*/

   DRICloseScreen(pScreen);

   if (ps3v->pDRIInfo) {
      if (ps3v->pDRIInfo->devPrivate) {
         xfree(ps3v->pDRIInfo->devPrivate);
         ps3v->pDRIInfo->devPrivate=0;
      }
      DRIDestroyInfoRec(ps3v->pDRIInfo);
      ps3v->pDRIInfo=0;
   }
   if (ps3v->pVisualConfigs) xfree(ps3v->pVisualConfigs);
   if (ps3v->pVisualConfigsPriv) xfree(ps3v->pVisualConfigsPriv);
}

static int
S3VCreateContext(ScreenPtr pScreen, VisualPtr visual,
                 drmContext hwContext, void *pVisualConfigPriv,
                 DRIContextType contextStore)
{
   return TRUE;
}

static void
S3VDestroyContext(ScreenPtr pScreen, drmContext hwContext,
                  DRIContextType contextStore)
{
}

int
S3VDRIFinishScreenInit(ScreenPtr pScreen)
{
   ScrnInfoPtr pScrn = xf86Screens[pScreen->myNum];
   S3VPtr      ps3v  = S3VPTR(pScrn);
   S3VDRIPtr   ps3vDRI;

   S3VSAREARec *sPriv = (S3VSAREARec *)DRIGetSAREAPrivate(pScreen);
   memset( sPriv, 0, sizeof(sPriv) );

   /* NOTE: DRIFinishScreenInit must be called before *DRIKernelInit
      because *DRIKernelInit requires that the hardware lock is held by
      the X server, and the first time the hardware lock is grabbed is
      in DRIFinishScreenInit. */

   if (!DRIFinishScreenInit(pScreen)) {
      S3VDRICloseScreen(pScreen);
      return FALSE;
   }

   /* Initialize the vertex buffers list */

   /* init some values */
   ps3vDRI = (S3VDRIPtr)ps3v->pDRIInfo->devPrivate;

   ps3vDRI->deviceID=ps3v->PciInfo->chipType;
   ps3vDRI->width=pScrn->virtualX;
   ps3vDRI->height=pScrn->virtualY;
   ps3vDRI->mem=pScrn->videoRam*1024;
   ps3vDRI->cpp=ps3v->cpp;

   ps3vDRI->fbOffset=ps3v->FBOffset;
   ps3vDRI->fbStride=ps3v->Stride;

   ps3vDRI->bitsPerPixel = pScrn->bitsPerPixel;

   ps3vDRI->buffers = ps3v->buffers;
   ps3vDRI->dmaBufHandle = ps3v->dmaBufHandle;

/* ps3vDRI->backHandle = ps3v->backHandle; */
   ps3vDRI->backOffset=ps3v->backOffset;
   ps3vDRI->backSize = ps3v->bufferSize;
/* ps3vDRI->back = ps3v->back; */

/* ps3vDRI->depthHandle = ps3v->depthHandle; */
   ps3vDRI->depthOffset=ps3v->depthOffset;
   ps3vDRI->depthSize = ps3v->bufferSize;
/* ps3vDRI->depth = ps3v->depth; */

/* ps3vDRI->texHandle = ps3v->texHandle; */
   ps3vDRI->texOffset=ps3v->texOffset;
   ps3vDRI->texSize = ps3v->texSize;
/* ps3vDRI->tex = ps3v->tex; */
   ps3vDRI->logTextureGranularity = S3V_LOG_TEX_GRANULARITY;

   ps3vDRI->sarea_priv_offset = sizeof(XF86DRISAREARec);

   /* FIXME: still missing: ps3v->FBStride, textureSize, logTextureGranularity 
    * buffers */

   if (!S3VInitDma(pScrn)) {
      S3VDRICloseScreen(pScreen);
      return FALSE;
   }

   /* Initialize the vertex buffers list */

   if (!S3VDRIBufInit(ps3v, pScreen)) {
      S3VDRICloseScreen(pScreen);
      return FALSE;
   }

   return TRUE;
}

void
S3VDRISwapContext(ScreenPtr pScreen, DRISyncType syncType,
		   DRIContextType oldContextType, void *oldContext,
		   DRIContextType newContextType, void *newContext)
{
   ScrnInfoPtr pScrn = xf86Screens[pScreen->myNum];
   S3VPtr ps3v = S3VPTR(pScrn);

   if (syncType == DRI_3D_SYNC &&
       oldContextType == DRI_2D_CONTEXT &&
       newContextType == DRI_2D_CONTEXT)
   {
      if (DEBUG_VERBOSE_DRI)
	 ErrorF("S3VDRISwapContext (in)\n");

      ps3v->LockHeld = 1;
   }
   else if (syncType == DRI_2D_SYNC &&
	    oldContextType == DRI_NO_CONTEXT &&
	    newContextType == DRI_2D_CONTEXT)
   {
      ps3v->LockHeld = 0;
      if (DEBUG_VERBOSE_DRI)
	 ErrorF("S3VDRISwapContext (out)\n");
   }
   else if (DEBUG_VERBOSE_DRI)
      ErrorF("S3VDRISwapContext (other)\n");
}

/*******************************/
/* toys in the attic to follow */
/*******************************/

static void
S3VDRIInitBuffers(WindowPtr pWin, RegionPtr prgn, CARD32 index)
{
#if 0
   ScreenPtr pScreen = pWin->drawable.pScreen;
   ScrnInfoPtr pScrn = xf86Screens[pScreen->myNum];
   S3VPtr ps3v = S3VPTR(pScrn);
   BoxPtr pbox = REGION_RECTS(prgn);
   int nbox = REGION_NUM_RECTS(prgn);
#endif

   if (DEBUG_VERBOSE_DRI)
      ErrorF( "S3VDRIInitBuffers\n");
      
#if 0
   S3VSetupForSolidFill(pScrn, 0, GXcopy, -1);
   while (nbox--) {
      S3VSelectBuffer(pScrn, S3V_BACK);
      S3VSubsequentSolidFillRect(pScrn, pbox->x1, pbox->y1,
				  pbox->x2-pbox->x1, pbox->y2-pbox->y1);
      pbox++;
   }

   /* Clear the depth buffer - uses 0xffff rather than 0.
    */
   pbox = REGION_RECTS(prgn);
   nbox = REGION_NUM_RECTS(prgn);
   S3VSelectBuffer(pScrn, S3V_DEPTH);
   S3VSetupForSolidFill(pScrn, 0xffff, GXcopy, -1);
   while (nbox--) {
      S3VSubsequentSolidFillRect(pScrn, pbox->x1, pbox->y1,
				  pbox->x2-pbox->x1, pbox->y2-pbox->y1);
      pbox++;
   }
   S3VSelectBuffer(pScrn, S3V_FRONT);
   ps3v->AccelInfoRec->NeedToSync = TRUE;
#endif
}

static void
S3VDRIMoveBuffers(WindowPtr pParent, DDXPointRec ptOldOrg,
		   RegionPtr prgnSrc, CARD32 index)
{
#if 0
   ScreenPtr pScreen = pParent->drawable.pScreen;
   ScrnInfoPtr pScrn = xf86Screens[pScreen->myNum];
   S3VPtr ps3v = S3VPTR(pScrn);
   BoxPtr pboxTmp, pboxNext, pboxBase;
   DDXPointPtr pptTmp, pptNew2;
   int xdir, ydir;

   int screenwidth = pScrn->virtualX;
   int screenheight = pScrn->virtualY;

   BoxPtr pbox = REGION_RECTS(prgnSrc);
   int nbox = REGION_NUM_RECTS(prgnSrc);

   BoxPtr pboxNew1 = 0;
   BoxPtr pboxNew2 = 0;
   DDXPointPtr pptNew1 = 0;
   DDXPointPtr pptSrc = &ptOldOrg;

   int dx = pParent->drawable.x - ptOldOrg.x;
   int dy = pParent->drawable.y - ptOldOrg.y;

   /* If the copy will overlap in Y, reverse the order */
   if (dy>0) {
      ydir = -1;

      if (nbox>1) {
	 /* Keep ordering in each band, reverse order of bands */
	 pboxNew1 = (BoxPtr)ALLOCATE_LOCAL(sizeof(BoxRec)*nbox);
	 if (!pboxNew1) return;
	 pptNew1 = (DDXPointPtr)ALLOCATE_LOCAL(sizeof(DDXPointRec)*nbox);
	 if (!pptNew1) {
	    DEALLOCATE_LOCAL(pboxNew1);
	    return;
	 }
	 pboxBase = pboxNext = pbox+nbox-1;
	 while (pboxBase >= pbox) {
	    while ((pboxNext >= pbox) && (pboxBase->y1 == pboxNext->y1))
	       pboxNext--;
	    pboxTmp = pboxNext+1;
	    pptTmp = pptSrc + (pboxTmp - pbox);
	    while (pboxTmp <= pboxBase) {
	       *pboxNew1++ = *pboxTmp++;
	       *pptNew1++ = *pptTmp++;
	    }
	    pboxBase = pboxNext;
	 }
	 pboxNew1 -= nbox;
	 pbox = pboxNew1;
	 pptNew1 -= nbox;
	 pptSrc = pptNew1;
      }
   } else {
      /* No changes required */
      ydir = 1;
   }

   /* If the regions will overlap in X, reverse the order */
   if (dx>0) {
      xdir = -1;

      if (nbox > 1) {
	 /*reverse orderof rects in each band */
	 pboxNew2 = (BoxPtr)ALLOCATE_LOCAL(sizeof(BoxRec)*nbox);
	 pptNew2 = (DDXPointPtr)ALLOCATE_LOCAL(sizeof(DDXPointRec)*nbox);
	 if (!pboxNew2 || !pptNew2) {
	    if (pptNew2) DEALLOCATE_LOCAL(pptNew2);
	    if (pboxNew2) DEALLOCATE_LOCAL(pboxNew2);
	    if (pboxNew1) {
	       DEALLOCATE_LOCAL(pptNew1);
	       DEALLOCATE_LOCAL(pboxNew1);
	    }
	    return;
	 }
	 pboxBase = pboxNext = pbox;
	 while (pboxBase < pbox+nbox) {
	    while ((pboxNext < pbox+nbox) && (pboxNext->y1 == pboxBase->y1))
	       pboxNext++;
	    pboxTmp = pboxNext;
	    pptTmp = pptSrc + (pboxTmp - pbox);
	    while (pboxTmp != pboxBase) {
	       *pboxNew2++ = *--pboxTmp;
	       *pptNew2++ = *--pptTmp;
	    }
	    pboxBase = pboxNext;
	 }
	 pboxNew2 -= nbox;
	 pbox = pboxNew2;
	 pptNew2 -= nbox;
	 pptSrc = pptNew2;
      }
   } else {
      /* No changes are needed */
      xdir = 1;
   }

   /* SelectBuffer isn't really a good concept for the s3v.
    */
/* S3VEmitFlush(pScrn); */
   S3VSetupForScreenToScreenCopy(pScrn, xdir, ydir, GXcopy, -1, -1);
   for ( ; nbox-- ; pbox++ ) {

      int x1 = pbox->x1;
      int y1 = pbox->y1;
      int destx = x1 + dx;
      int desty = y1 + dy;
      int w = pbox->x2 - x1 + 1;
      int h = pbox->y2 - y1 + 1;

      if ( destx < 0 ) x1 -= destx, w += destx, destx = 0;
      if ( desty < 0 ) y1 -= desty, h += desty, desty = 0;
      if ( destx + w > screenwidth ) w = screenwidth - destx;
      if ( desty + h > screenheight ) h = screenheight - desty;
      if ( w <= 0 ) continue;
      if ( h <= 0 ) continue;


      if (S3V_DEBUG & DEBUG_VERBOSE_DRI)
	 ErrorF( "MoveBuffers %d,%d %dx%d dx: %d dy: %d\n",
		 x1, y1, w, h, dx, dy);

      S3VSelectBuffer(pScrn, S3V_BACK);
      S3VSubsequentScreenToScreenCopy(pScrn, x1, y1, destx, desty, w, h);
      S3VSelectBuffer(pScrn, S3V_DEPTH);
      S3VSubsequentScreenToScreenCopy(pScrn, x1, y1, destx, desty, w, h);
   }
   S3VSelectBuffer(pScrn, S3V_FRONT);
/* S3VEmitFlush(pScrn); */

   if (pboxNew2) {
      DEALLOCATE_LOCAL(pptNew2);
      DEALLOCATE_LOCAL(pboxNew2);
   }
   if (pboxNew1) {
      DEALLOCATE_LOCAL(pptNew1);
      DEALLOCATE_LOCAL(pboxNew1);
   }

   ps3v->AccelInfoRec->NeedToSync = TRUE;
#endif
}
