#!/usr/bin/env python3
"""Reproduce exact-match compilation views without modifying the release."""
from pathlib import Path
import hashlib, json, sys
import re
import runpy
HERE = Path(__file__).resolve().parent
TREE = HERE.parent
generate_mono = runpy.run_path(str(HERE / 'mono_view.py'))['generate']
generate_xvmc_sync = runpy.run_path(str(HERE / 'xvmc_sync_view.py'))['generate']
generate_xvmc_packets = runpy.run_path(str(HERE / 'xvmc_packets_view.py'))['generate']
generate_xvmc_subpicture = runpy.run_path(str(HERE / 'xvmc_subpicture_view.py'))['generate']
generate_xvmc_present = runpy.run_path(str(HERE / 'xvmc_present_view.py'))['generate']
generate_xvmc_drawable = runpy.run_path(str(HERE / 'xvmc_drawable_view.py'))['generate']
generate_xvmc_client = runpy.run_path(str(HERE / 'xvmc_client_view.py'))['generate']
PATCHES = {
    'via_memmgr.h': [
        ('    int             domain;', '    int             domain;\n    Bool native_front;\n    Bool native_claimed;\n    Bool native_allocator_released;'),
    ],
    'via_xvmc.c': [
        ('            free(vXvMC->cPrivs[i]);', '            if (vXvMC->cPrivs[i]->native_connection) {\n                int e = vXvMC->cPrivs[i]->native_client_pro ? chrome_xvmc_pro_destroy(vXvMC->cPrivs[i]->native_connection) : chrome_xvmc_normal_destroy(vXvMC->cPrivs[i]->native_connection);\n                if (e) return;\n                vXvMC->cPrivs[i]->native_connection=NULL;\n            }\n            chrome_xvmc_drawables_destroy(vXvMC->cPrivs[i]->native_drawables);\n            free(vXvMC->cPrivs[i]);'),
        ('    if (vx->xvmc_port > 0) {',
         '''    if (!vx) return BadAccess;
    if (vx->xvmc_port < 0) return 0; /* Original unassigned-port no-op. */
    if (!sAPriv) return BadAccess;
    if (vx->xvmc_port >= 0) {
        if ((unsigned)vx->xvmc_port >= sizeof(sAPriv->XvMCSubPicOn)/sizeof(sAPriv->XvMCSubPicOn[0])) return BadAccess;'''),
        ('        if (vXvMC->surfaces[i] == pSubp->subpicture_id) {',
         '''        if (vXvMC->surfaces[i] == pSubp->subpicture_id) {
            struct buffer_object *native_bo = vXvMC->sPrivs[i] ? vXvMC->sPrivs[i]->memory_ref : NULL;
            uint32_t native_offset = native_bo ? native_bo->offset : 0;
            if (!native_bo || native_bo->offset > pVia->videoRambytes ||
                native_bo->size > pVia->videoRambytes - native_bo->offset ||
                viaNativeXvMCVideoOff(pScrn, &native_offset)) {
                pVia->native_vt_failed = TRUE;
                viaNativeVideoFail(pVia, "openchrome_xvmc_decode_retained"); return;
            }'''),
        ('                    VIASETREG(SUBP_CONTROL_STRIDE,\n                            VIAGETREG(SUBP_CONTROL_STRIDE) & ~SUBP_HQV_ENABLE);',
         '                    /* Original normal/Pro client disable completed above. */'),
        ('        if (sAPriv->XvMCSubPicOn[vx->xvmc_port] & VIA_XVMC_VALID) {',
         '        if (sAPriv->XvMCSubPicOn[vx->xvmc_port] & VIA_XVMC_VALID) {\n            if (viaNativeXvMCVideoOff(pScrn, NULL)) return BadAccess;'),
        ('            VIASETREG(SUBP_CONTROL_STRIDE,\n                    VIAGETREG(SUBP_CONTROL_STRIDE) & ~SUBP_HQV_ENABLE);',
         '            /* Whole original normal/Pro disable completed before SAREA changes. */'),
        ('#endif /* HAVE_DRI */', '#include "via_xvmc_copy.h"\n#include "via_xvmc_decode.h"\n#include "via_xvmc_subpicture.h"\n#include "via_xvmc_present.h"\n\n#endif /* HAVE_DRI */'),
        ('    contextRec->chipId = pVia->ChipId;',
         '    cPriv->native_drawables = chrome_xvmc_drawables_create();\n    if (!cPriv->native_drawables) { free(cPriv); free(*priv); *priv=NULL; *num_priv=0; return BadAlloc; }\n    cPriv->native_use_agp = contextRec->useAGP;\n    chrome_xvmc_matrices_init(&cPriv->native_matrices);\n    cPriv->native_attributes = contextRec->initAttrs;\n    cPriv->native_attributes_changed = TRUE;\n    contextRec->chipId = pVia->ChipId;'),
        ('#include "dristruct.h"', '/* Unused DRI server internals; public DRI records are in dri.h. */'),
        ('#include "via_xv.h"', '#include "via_xv.h"\n#include "via_screen.h"\n#include "xddx_xvmc.h"\n#include "via_xvmc_drawable.h"\n#include "via_xvmc_client.h"'),
        ('initViaXvMC(ViaXvMCPtr vXvMC)\n{\n    unsigned i;',
         'initViaXvMC(ViaXvMCPtr vXvMC)\n{\n    unsigned i;\n    vXvMC->nContexts = vXvMC->nSurfaces = vXvMC->activePorts = 0;'),
        ('        drmRmMap(pVia->drmmode.fd, vXvMC->mmioBase);',
         '        if (drmRmMap(pVia->drmmode.fd, vXvMC->fbBase)) {\n            viaNativeVideoFail(pVia,"openchrome_xvmc_map_retained"); return;\n        }'),
        ('    int i, j;\n\n    if (pVia->XvMCEnabled)',
         '    int i, j;\n\n    if (!viaNativeVideoReady(pVia)) return;\n    if (xddx_xvmc_busy(pScrn->pScreen)) {\n        viaNativeVideoFail(pVia,"openchrome_xvmc_live_resources"); return;\n    }\n\n    if (pVia->XvMCEnabled)'),
        ('        mpegDisable(pVia, 0);',
         '        mpegDisable(pVia, 0);\n        if (!viaNativeVideoReady(pVia)) return;'),
        ('            if (pPriv->xvmc_priv)\n                free(pPriv->xvmc_priv);',
         '            if (pPriv->xvmc_priv) {\n                free(pPriv->xvmc_priv);\n                pPriv->xvmc_priv = NULL;\n            }'),
        ('    pVia->XvMCEnabled = 0;\n}\n\nstatic int\nViaXvMCCreateContext',
         '    pVia->XvMCEnabled = 0;\n    if (xddx_xvmc_unbind(pScrn->pScreen))\n        viaNativeVideoFail(pVia,"openchrome_xvmc_retained");\n}\n\nstatic int\nViaXvMCCreateContext'),
        ('    sAPriv = (ViaXvMCSAreaPriv *) DRIGetSAREAPrivate(pScrn->pScreen);\n\n    if (-1 == vx->xvmc_port) {\n        vx->xvmc_port = (vXvMC->activePorts++);\n        sAPriv->XvMCSubPicOn[vx->xvmc_port] = 0;\n        sAPriv->XvMCDisplaying[vx->xvmc_port] = 0;\n    }',
         '    sAPriv = (ViaXvMCSAreaPriv *) DRIGetSAREAPrivate(pScrn->pScreen);\n    if (!sAPriv || !vx || !viaNativeVideoReady(pVia)) return BadAccess;\n    if (vx->xvmc_port < 0 && vXvMC->activePorts >=\n        sizeof(sAPriv->XvMCDisplaying)/sizeof(sAPriv->XvMCDisplaying[0])) return BadAlloc;'),
        ('    /* Export framebuffer and mmio to non-root clients. */',
         '    if (vx->xvmc_port < 0) {\n        vx->xvmc_port = vXvMC->activePorts++;\n        sAPriv->XvMCSubPicOn[vx->xvmc_port] = 0;\n        sAPriv->XvMCDisplaying[vx->xvmc_port] = 0;\n    }\n\n    /* Legacy map names only; the native client mapper refuses hardware. */'),
        ('    buf = drm_bo_map(pScrn, sPriv->memory_ref);',
         '''    buf = drm_bo_map(pScrn, sPriv->memory_ref);
    if (!buf) {
        drm_bo_free(pScrn, sPriv->memory_ref);
        if (pVia->native_vt_failed || (xddx_current && xddx_current->fault)) {
            /* The unpublished BO still has an allocator/registry lease.
             * Keep its record reachable in this quarantined generation. */
            vXvMC->sPrivs[srfNo] = sPriv;
            vXvMC->surfaces[srfNo] = pSurf->surface_id;
            vXvMC->nSurfaces++;
            free(*priv); *priv = NULL; *num_priv = 0;
            return BadAccess;
        }
        free(*priv); *priv = NULL; *num_priv = 0; free(sPriv);
        return BadAlloc;
    }'''),
        ('    unsigned i, j;\n\n    for (j = 0; j < XvAdapt->nPorts;',
         '''    unsigned i, j;
    if (!XvAdapt || XvAdapt->nPorts <= 0 || !XvAdapt->pPortPrivates ||
        !XvAdapt->GetPortAttribute || !XvAdapt->SetPortAttribute || !XvAdapt->PutImage)
        return BadMatch;
    /* Install the adaptor wrappers once, only after every port succeeds.
     * Later ports must retain the original callbacks, never the wrapper. */
    for (j = 0; j < XvAdapt->nPorts; j++) {
        pPriv = XvAdapt->pPortPrivates[j].ptr;
        if (!pPriv || pPriv->xvmc_priv) return BadMatch;
    }
    for (j = 0; j < XvAdapt->nPorts;'''),
        ('        if (NULL == (pPriv->xvmc_priv = calloc(1, sizeof(ViaXvMCXVPriv))))\n            return BadAlloc;',
         '''        if (NULL == (pPriv->xvmc_priv = calloc(1, sizeof(ViaXvMCXVPriv)))) {
            while (j) {
                pPriv = XvAdapt->pPortPrivates[--j].ptr;
                free(pPriv->xvmc_priv); pPriv->xvmc_priv = NULL;
            }
            return BadAlloc;
        }'''),
        ('        XvAdapt->GetPortAttribute = viaXvMCInterceptXvGetAttribute;\n        XvAdapt->SetPortAttribute = viaXvMCInterceptXvAttribute;\n        XvAdapt->PutImage = viaXvMCInterceptPutImage;\n', ''),
        ('    return Success;\n}\n\nstatic int\nviaXvMCInterceptXvAttribute',
         '    XvAdapt->GetPortAttribute = viaXvMCInterceptXvGetAttribute;\n    XvAdapt->SetPortAttribute = viaXvMCInterceptXvAttribute;\n    XvAdapt->PutImage = viaXvMCInterceptPutImage;\n    return Success;\n}\n\nstatic int\nviaXvMCInterceptXvAttribute'),
    ],
    'via_eng_regs.h': [
        ('#define MPGOutD(port, data)     *((volatile CARD32 *)(pVia->MpegMapBase +(port))) = (data)',
         '#define MPGOutD(port, data)     MMIO_OUT32(pVia->MapBase, 0xc00 + (port), (data))'),
        ('#define MPGInD(port)            *((volatile CARD32 *)(pVia->MpegMapBase +(port)))',
         '#define MPGInD(port)            MMIO_IN32(pVia->MapBase, 0xc00 + (port))'),
    ],
    'via_dri.c': [
        ('#include "via_driver.h"', '#include "via_driver.h"\n#include "via_dri_lifetime.h"'),
        ('    VIADRIRingBufferCleanup(pScrn);\n    if (pVia->agpSize)',
         '    if (!viaNativeDRIRetireReady(pScrn)) return;\n    VIADRIRingBufferCleanup(pScrn);\n    if (pVia->agpSize)'),
        ('                       "[drm] Failed to clean up DMA ring-buffer: %d\\n", errno);',
         '''                       "[drm] Failed to clean up DMA ring-buffer: %d\\n", errno);
            viaNativeDRIFail(pVia, "openchrome_dri_ring_stop");
            return;'''),
        ('    GlxSetVisualConfigs(numConfigs, pConfigs, (void **)pVIAConfigPtrs);',
         '    GlxSetVisualConfigs(numConfigs, pConfigs, (void **)pVIAConfigPtrs);\n'
         '#ifndef CIUKI_VIA_DRI_MASTER\n    free(pVIAConfigPtrs); /* native registry copied the vector */\n'
         '    if (!xddx_current || xddx_current->glx[pScreen->myNum].pending != numConfigs) return FALSE;\n#endif'),
        ('                   "[dri] DRIScreenInit failed.  Disabling DRI.\\n");',
         '                   "[dri] DRIScreenInit failed.  Disabling DRI.\\n");\n'
         '        if (DRIGetSAREAPrivate(pScreen)) { viaNativeDRIFail(pVia,"openchrome_dri_init_retained"); return FALSE; }'),
        ('    if (pVia->DRIIrqEnable)\n        VIADRIIrqInit(pScrn, pVIADRI);',
         '    if (pVia->DRIIrqEnable && (!pVia->native_dri_borrowed || !pVIADRI->irqEnabled))\n        VIADRIIrqInit(pScrn, pVIADRI);'),
        ('        if (drmCtlUninstHandler(pVia->drmmode.fd)) {',
         '        if (!drmCtlUninstHandler(pVia->drmmode.fd)) {\n            pVIADRI->irqEnabled=0;'),
        ('                       "[drm] Could not uninstall IRQ handler.\\n");',
         '                       "[drm] Could not uninstall IRQ handler.\\n");\n'
         '            viaNativeDRIFail(pVia,"openchrome_dri_irq_stop");'),
        ('            VIADRIIrqExit(pScrn, pVIADRI);\n            free(pVIADRI);',
         '            VIADRIIrqExit(pScrn, pVIADRI);\n'
         '            if ((pVia->native_vt_failed && (!xddx_current || !xddx_current->retiring_failed)) || (xddx_current && xddx_current->fault)) return;\n'
         '            free(pVIADRI);'),
        ('    pDRIInfo = pVia->pDRIInfo;',
         '    pDRIInfo = pVia->pDRIInfo;\n    pDRIInfo->driverSwapMethod = DRI_KERNEL_SWAP; /* native synchronous ioctl context preservation */'),
        ('    drm_via_init_t drmInfo;\n\n    pVia->IsPCI',
         '    drm_via_init_t drmInfo;\n#ifndef CIUKI_VIA_DRI_MASTER\n'
         '    if (xddx_current && xddx_current->sv->dri1_attach) {\n'
         '        int error=xddx_current->sv->dri1_attach(xddx_current->sv->drm_ctx,pVia,sizeof(*pVia));\n'
         '        if (error) viaNativeDRIFail(pVia,"openchrome_dri_attach_failed");\n'
         '        return error == 0;\n    }\n#endif\n\n    pVia->IsPCI'),
        ('    pVia->pDRIInfo->driverSwapMethod = DRI_HIDE_X_CONTEXT;',
         '    pVia->pDRIInfo->driverSwapMethod = DRI_KERNEL_SWAP;'),
        ('    pVIADRI->ringBufActive = 0;\n    VIADRIRingBufferInit(pScrn);',
         '    if (!pVia->native_dri_borrowed) pVIADRI->ringBufActive = 0;\n    VIADRIRingBufferInit(pScrn);'),
        ('    if (pVia->agpSize) {', '    if (pVia->agpSize && !pVia->native_dri_borrowed) {'),
        ('    DRICloseScreen(pScreen);\n    drm_bo_free(pScrn, pVia->driOffScreenMem);',
         '    if ((pVia->native_vt_failed && (!xddx_current || !xddx_current->retiring_failed)) || (xddx_current && xddx_current->fault)) return;\n'
         '    if (pVia->driOffScreenSave) {\n        if (!viaNativeDRISnapshotFree(pVia)) return;\n        pVia->driOffScreenSave=NULL;\n        pVia->native_dri_snapshot_bo=NULL;\n        pVia->native_dri_snapshot_bytes=0;\n        pVia->native_dri_snapshot_offset=0;\n    }\n'
         '    drm_bo_free(pScrn, pVia->driOffScreenMem);\n    pVia->driOffScreenMem=NULL;'),
        ('        DRIDestroyInfoRec(pVia->pDRIInfo);\n        pVia->pDRIInfo = NULL;\n    }\n\n    if (pVia->pVisualConfigs)',
         '        DRICloseScreen(pScreen);\n        if (xddx_current && xddx_current->fault) return;\n'
         '        DRIDestroyInfoRec(pVia->pDRIInfo);\n        pVia->pDRIInfo = NULL;\n    }\n\n    if (pVia->pVisualConfigs)'),
        ('    DRIFinishScreenInit(pScreen);', '    if (!pVia->driOffScreenMem || !DRIFinishScreenInit(pScreen)) return FALSE;'),
        ('    unsigned long fbOffset = vram->offset, size = vram->size, curSize;',
         '''    if (!vram || !addr || !vram->size || vram->size > UINT32_MAX ||
        vram->offset > UINT32_MAX - vram->size) return -EINVAL;
    unsigned long fbOffset = vram->offset, size = vram->size, curSize;
    struct via_dri_transfer transfer;
    if (!viaNativeDRITransferBegin(&transfer)) return -EIO;'''),
        ('        } while (-EAGAIN == err);',
         '        } while (-EAGAIN == err && viaNativeDRITransferRetry(&transfer));'),
        ('            err = drmCommandWriteRead(fd, DRM_VIA_DMA_BLIT,',
         '            if (!viaNativeDRITransferCheck(&transfer)) return -EIO;\n            err = drmCommandWriteRead(fd, DRM_VIA_DMA_BLIT,'),
        ('            err = drmCommandWriteRead(fd, DRM_VIA_BLIT_SYNC,',
         '            if (!viaNativeDRITransferCheck(&transfer)) return -EIO;\n            err = drmCommandWriteRead(fd, DRM_VIA_BLIT_SYNC,'),
        ('        if (err)\n            return err;',
         '        if (err)\n            return err;\n        if (!viaNativeDRITransferCheck(&transfer)) return -EIO;'),
        ('    unsigned long srcSize = pVia->driOffScreenMem->size;\n    int err;',
         '''    if (!viaNativeDRIOffscreenReady(pScrn)) return;
    unsigned long srcSize = pVia->driOffScreenMem->size;
    int err;'''),
        ('    if (pVia->driOffScreenSave)\n        free(pVia->driOffScreenSave);',
         '''    /* A retained image belongs to one BO/VT transaction. */
    if (pVia->driOffScreenSave) {
        viaNativeDRIFail(pVia, "openchrome_dri_snapshot_live");
        return;
    }'''),
        ('    pVia->driOffScreenSave = malloc(srcSize + 16);',
         '    pVia->driOffScreenSave = viaNativeDRISnapshotAlloc(pVia, srcSize + 16);'),
        ('        dst = (void *) ALIGN_TO((unsigned long) pVia->driOffScreenSave, 16);',
         '''        if (!src) {
            if (!viaNativeDRISnapshotFree(pVia)) return;
            pVia->driOffScreenSave = NULL;
            viaNativeDRIFail(pVia, "openchrome_dri_offscreen_map");
            return;
        }
        pVia->native_dri_snapshot_bo = pVia->driOffScreenMem;
        pVia->native_dri_snapshot_bytes = srcSize;
        pVia->native_dri_snapshot_offset = pVia->driOffScreenMem->offset;
        dst = (void *) ALIGN_TO((unsigned long) pVia->driOffScreenSave, 16);'''),
        ('            if (!err)\n                return;',
         '''            if (!err) {
                drm_bo_unmap(pScrn, pVia->driOffScreenMem);
                return;
            }'''),
        # Linux v6.1 via_dmablit returns an error only before it queues the
        # blit; every earlier chunk was synced. Such a refused submission
        # leaves nothing in flight, so upstream's software backup stays.
        # Only an uncertain completion (sync failure, lost authority, -EIO)
        # retains the storage for the owner (review r1 finding 10).
        ('            return err;\n        if (!viaNativeDRITransferCheck(&transfer)) return -EIO;\n\n        do {\n'
         '            if (!viaNativeDRITransferCheck(&transfer)) return -EIO;\n            err = drmCommandWriteRead(fd, DRM_VIA_BLIT_SYNC,',
         '            return err != -EIO && viaNativeDRITransferCheck(&transfer) ? VIA_DRI_BLIT_REFUSED : -EIO;\n'
         '        if (!viaNativeDRITransferCheck(&transfer)) return -EIO;\n\n        do {\n'
         '            if (!viaNativeDRITransferCheck(&transfer)) return -EIO;\n            err = drmCommandWriteRead(fd, DRM_VIA_BLIT_SYNC,'),
        ('                       "\\tUsing slow software backup instead.\\n",\n                       strerror(-err));',
         '''                       "\\t%s.\\n", err == VIA_DRI_BLIT_REFUSED ? "Submission refused" : strerror(-err),
                       err == VIA_DRI_BLIT_REFUSED ? "Using slow software backup instead" :
                       "Retaining offscreen storage for owner recovery");
            /* A failed asynchronous operation may still own dst. Never
             * CPU-copy, free or overwrite it without a device stop proof. */
            if (err != VIA_DRI_BLIT_REFUSED &&
                (!xddx_current || !xddx_current->retiring_failed)) {
                viaNativeDRIFail(pVia, "openchrome_dri_offscreen_dma");
                return;
            }
            /* A refused submission queued nothing (review r1 finding 10).
             * fx-chromerec: in the retirement of a failed server the lost
             * transport refused before submission, the owner proved idle
             * and all clients closed. Both take the original CPU fallback. */'''),
        ('    } else {\n        xf86DrvMsg(pScrn->scrnIndex, X_ERROR,\n                   "Out of memory trying to backup DRI offscreen memory.\\n");',
         '''    } else {
        viaNativeDRIFail(pVia, "openchrome_dri_offscreen_alloc");
        xf86DrvMsg(pScrn->scrnIndex, X_ERROR,
                   "Out of memory trying to backup DRI offscreen memory.\\n");'''),
        ('    if (pVia->driOffScreenSave) {\n        void *src, *dst = drm_bo_map(pScrn, pVia->driOffScreenMem);',
         '''    if (!viaNativeDRIOffscreenReady(pScrn)) return;
    if (pVia->driOffScreenSave) {
        if (pVia->native_dri_snapshot_bo != pVia->driOffScreenMem ||
            pVia->native_dri_snapshot_bytes != pVia->driOffScreenMem->size ||
            pVia->native_dri_snapshot_offset != pVia->driOffScreenMem->offset) {
            viaNativeDRIFail(pVia, "openchrome_dri_snapshot_changed");
            return;
        }
        void *src, *dst = drm_bo_map(pScrn, pVia->driOffScreenMem);
        if (!dst) {
            viaNativeDRIFail(pVia, "openchrome_dri_offscreen_map");
            return;
        }'''),
        ('        src = pVia->driOffScreenSave;',
         '        src = (void *) ALIGN_TO((unsigned long) pVia->driOffScreenSave, 16);'),
        ('        free(pVia->driOffScreenSave);',
         '''        if (!viaNativeDRISnapshotFree(pVia)) {
            drm_bo_unmap(pScrn, pVia->driOffScreenMem);
            return;
        }'''),
        ('        pVia->driOffScreenSave = NULL;\n\n        drm_bo_unmap',
         '''        pVia->driOffScreenSave = NULL;
        pVia->native_dri_snapshot_bo = NULL;
        pVia->native_dri_snapshot_bytes = 0;
        pVia->native_dri_snapshot_offset = 0;

        drm_bo_unmap'''),
    ],
    'via_xv.c': [
        ('#include "via_driver.h"', '#include "via_driver.h"\n#include "via_screen.h"\n#include <stddef.h>'),
        ('    viaVidEng->snd_color_key = 0x821;\n}\n\nvoid\nviaSaveVideo(ScrnInfoPtr pScrn)', '''    viaVidEng->snd_color_key = 0x821;
}

void
viaNativeRecoverVideo(ScrnInfoPtr pScrn)
{
    viaResetVideo(pScrn);
    viaRestoreVideo(pScrn);
}

void
viaSaveVideo(ScrnInfoPtr pScrn)'''),
        ('static XF86VideoAdaptorPtr viaAdaptPtr[XV_ADAPT_NUM];\nstatic XF86VideoAdaptorPtr *allAdaptors;',
         'typedef char via_adaptor_count_is_one[(XV_ADAPT_NUM == 1) ? 1 : -1];'),
        ('    int i, j, usedPorts, numPorts;\n', '    VIAPtr pVia = VIAPTR(pScrn);\n    int i, j, usedPorts, numPorts;\n'),
        ('    usedPorts = 0;', '''    usedPorts = 0;
    if (!xvBrightness || !xvContrast || !xvColorKey || !xvHue ||
        !xvSaturation || !xvAutoPaint) return 0;'''),
        ('            (viaPortPrivPtr) xnfcalloc(numPorts, sizeof(viaPortPrivRec));\n        pdevUnion = (DevUnion *) xnfcalloc(numPorts, sizeof(DevUnion));',
         '''            (viaPortPrivPtr) xcalloc(numPorts, sizeof(viaPortPrivRec));
        pdevUnion = (DevUnion *) xcalloc(numPorts, sizeof(DevUnion));
        if (!viaPortPriv || !pdevUnion) {
            free(viaPortPriv);
            free(pdevUnion);
            free(pVia->xv_adaptors[i]);
            pVia->xv_adaptors[i] = NULL;
            return 0;
        }'''),
        ('        num_adaptors = 0;\n        memset(viaAdaptPtr, 0, sizeof(viaAdaptPtr));',
         '        num_adaptors = 0;\n        memset(pVia->xv_adaptors, 0, sizeof(pVia->xv_adaptors));'),
        ('    allAdaptors = NULL;\n    newAdaptors = NULL;',
         '''    if (!viaNativeVideoReady(pVia) || pVia->xv_adaptors[0] || pVia->xv_all_adaptors)
        return;
    pVia->xv_all_adaptors = NULL;
    newAdaptors = NULL;'''),
        ('            num_adaptors += num_new;\n        }\n    }\n\n    if (num_adaptors) {\n        xf86XVScreenInit(pScreen, allAdaptors, num_adaptors);',
         '''            num_adaptors += num_new;
        } else {
            viaFreeAdaptors(pScrn);
            return;
        }
    } else if (num_adaptors) {
        /* No private adaptors; the generic list is owned by the server. */
        xf86XVScreenInit(pScreen, adaptors, num_adaptors);
        return;
    }

    if (num_adaptors) {
        if (!viaNativeVideoReady(pVia) ||
            !xf86XVScreenInit(pScreen, pVia->xv_all_adaptors, num_adaptors)) {
            viaFreeAdaptors(pScrn);
            return;
        }'''),
        ('    REGION_EMPTY(pScrn->pScreen, &pPriv->clip);\n    ViaOverlayHide(pScrn);\n    if (exit) {',
         '''    if (!viaNativeVideoReady(pVia)) return;
    REGION_EMPTY(pScrn->pScreen, &pPriv->clip);
    ViaOverlayHide(pScrn);
    if (!viaNativeVideoReady(pVia)) return;
    if (exit) {'''),
        ('    unsigned count = 50000;\n', '''    if (!viaNativeVideoReady(pVia) || DisplayBufferIndex > 1) return;
'''),
        ('            if ((pPriv->old_src_w != src_w) || (pPriv->old_src_h != src_h)) {\n                ViaSwovSurfaceDestroy(pScrn, pPriv);\n            }',
         '''            if (pPriv->FourCC && (pPriv->FourCC != id ||
                pVia->swov.overlayRecordV1.dwV1OriWidth != width ||
                pVia->swov.overlayRecordV1.dwV1OriHeight != height)) {
                viaStopVideo(pScrn, pPriv, TRUE);
                if (!viaNativeVideoReady(pVia)) return BadAlloc;
            }'''),
        ('                Flip(pVia, pPriv, id, pVia->dwFrameNum & 1);',
         '''                Flip(pVia, pPriv, id, pVia->dwFrameNum & 1);
                if (!viaNativeVideoReady(pVia)) return BadAlloc;'''),
        ('                        (" via_xv.c : call v4l updateoverlay fail. \\n"));',
         '''                        (" via_xv.c : call v4l updateoverlay fail. \\n"));
                viaXvError(pScrn, pPriv, xve_general);
                return BadAlloc;'''),
    ],
    'via_xv_overlay.c': [
        ('#include "via_driver.h"', '#include "via_driver.h"\n#include "via_screen.h"\n#include <limits.h>'),
        ('    while (num-- > 0)\n#if X_BYTE_ORDER', '    for (; num >= 2; num -= 2)\n#if X_BYTE_ORDER'),
        ('    if (pVia->ChipId == PCI_CHIP_VT3259 &&\n        !(pVia->swov.gdwVideoFlagSW & VIDEO_1_INUSE))\n        proReg = PRO_HQV1_OFFSET;\n\n    isplanar =',
         '''    if (numbuf < 1 || numbuf > 3 || pVia->swov.HQVMem)
        return BadValue;
    if (pVia->ChipId == PCI_CHIP_VT3259 &&
        !(pVia->swov.gdwVideoFlagSW & VIDEO_1_INUSE))
        proReg = PRO_HQV1_OFFSET;

    isplanar ='''),
        ('    fbsize = pitch * height * (isplanar ? 2 : 1);',
         '''    if (!width || !height || !pitch || height > INT_MAX / pitch / (isplanar ? 2 : 1))
        return BadValue;
    fbsize = pitch * height * (isplanar ? 2 : 1);
    if (numbuf > INT_MAX / fbsize) return BadAlloc;'''),
        ('    buf = drm_bo_map(pScrn, pVia->swov.HQVMem);\n\n    ViaYUVFillBlack(pVia, buf, fbsize);',
         '''    buf = drm_bo_map(pScrn, pVia->swov.HQVMem);
    if (!buf) {
        drm_bo_free(pScrn, pVia->swov.HQVMem);
        pVia->swov.HQVMem = NULL;
        return BadAlloc;
    }
    ViaYUVFillBlack(pVia, buf, pVia->swov.HQVMem->size);'''),
        ('    drm_bo_unmap(pScrn, pVia->swov.HQVMem);\n    return Success;',
         '''#ifndef HAVE_DRI
    if (!viaNativeScreenReady(pScrn)) {
        pVia->xv_surface_quarantined = TRUE;
        return BadAlloc;
    }
#endif
    drm_bo_unmap(pScrn, pVia->swov.HQVMem);
    return Success;'''),
        ('    pVia->swov.SrcFourCC = FourCC;\n    pVia->swov.gdwVideoFlagSW = ViaInitVideoStatusFlag(pVia);',
         '''    if (!Width || !Height || pVia->swov.SWfbMem) return BadValue;
#ifndef HAVE_DRI
    if (FourCC == FOURCC_XVMC) return BadMatch;
#endif
    pVia->swov.SrcFourCC = FourCC;
    pVia->swov.gdwVideoFlagSW = ViaInitVideoStatusFlag(pVia);'''),
        ('            isplanar = TRUE;\n            pitch = ALIGN_TO(Width, 32);\n            fbsize = pitch * Height * 1.5;',
         '''            if ((Width | Height) & 1) return BadValue;
            isplanar = TRUE;
            pitch = ALIGN_TO(Width, 32);
            if (Height > INT_MAX / pitch / 3) return BadValue;
            fbsize = (unsigned long) pitch * Height + (unsigned long) (pitch >> 1) * (Height >> 1) * 2;'''),
        ('        case FOURCC_RV32:\n            pitch = ALIGN_TO(Width << 2, 32);\n            fbsize = pitch * Height;',
         '        case FOURCC_RV32:\n            pitch = ALIGN_TO(Width << 2, 32);\n            if (Height > INT_MAX / pitch / 2) return BadValue;\n            fbsize = pitch * Height;'),
        ('        default:\n            pitch = ALIGN_TO(Width << 1, 32);',
         '        case FOURCC_YUY2:\n        case FOURCC_RV15:\n        case FOURCC_RV16:\n            pitch = ALIGN_TO(Width << 1, 32);'),
        ('            fbsize = pitch * Height;\n            break;\n    }\n\n    if (doalloc)',
         '''            if (Height > INT_MAX / pitch / 2) return BadValue;
            fbsize = pitch * Height;
            break;
        default:
            return BadMatch;
    }
    if (fbsize > INT_MAX / 2) return BadValue;

    if (doalloc)'''),
        ('        buf = drm_bo_map(pScrn, pVia->swov.SWfbMem);\n\n        ViaYUVFillBlack(pVia, buf, fbsize);',
         '''        buf = drm_bo_map(pScrn, pVia->swov.SWfbMem);
        if (!buf) {
            drm_bo_free(pScrn, pVia->swov.SWfbMem);
            pVia->swov.SWfbMem = NULL;
            return BadAlloc;
        }
        ViaYUVFillBlack(pVia, buf, pVia->swov.SWfbMem->size);'''),
        ('    if ((pVia->VideoStatus & VIDEO_SWOV_SURFACE_CREATED)\n        && (FourCC == pPriv->FourCC))\n        return Success;',
         '''#ifndef HAVE_DRI
    if (!viaNativeScreenReady(pScrn)) return BadAlloc;
#endif
    if (pVia->VideoStatus & VIDEO_SWOV_SURFACE_CREATED)
        return FourCC == pPriv->FourCC && Width == pVia->swov.overlayRecordV1.dwV1OriWidth &&
               Height == pVia->swov.overlayRecordV1.dwV1OriHeight ? Success : BadMatch;
    if (pVia->swov.SWfbMem || pVia->swov.HQVMem) return BadAlloc;
    typeof(pVia->swov) saved_swov = pVia->swov;
    CARD32 saved_fourcc = pPriv->FourCC;'''),
        ('        default:\n            break;\n    }\n\n    if (retCode == Success)',
         '        default:\n            retCode = BadMatch;\n            break;\n    }\n\n    if (retCode == Success)'),
        ('    return retCode;\n}\n\n/*\n *  Destroy Surface',
         '''    if (retCode != Success && !pVia->xv_surface_quarantined) {
        drm_bo_free(pScrn, pVia->swov.SWfbMem);
        drm_bo_free(pScrn, pVia->swov.HQVMem);
        pVia->swov = saved_swov;
        pPriv->FourCC = saved_fourcc;
    }
    return retCode;
}

/*
 *  Destroy Surface'''),
        ('        pVia->VideoStatus |= VIDEO_SWOV_SURFACE_CREATED | VIDEO_SWOV_ON;',
         '''#ifdef HAVE_DRI
        pVia->VideoStatus |= VIDEO_SWOV_SURFACE_CREATED | VIDEO_SWOV_ON;
#else
        pVia->VideoStatus |= VIDEO_SWOV_SURFACE_CREATED;
#endif'''),
        ('    DBG_DD(ErrorF("ViaSwovSurfaceDestroy: FourCC =0x%08lx\\n", pPriv->FourCC));',
         '''    if (!viaNativeVideoReady(pVia)) return;
    if ((pVia->VideoStatus & VIDEO_SWOV_ON) || pVia->swov.SWVideo_ON) {
        viaNativeVideoFail(pVia, "openchrome_video_stop_required");
        return;
    }
    DBG_DD(ErrorF("ViaSwovSurfaceDestroy: FourCC =0x%08lx\\n", pPriv->FourCC));'''),
        ('        pPriv->FourCC = 0;\n        pVia->VideoStatus &= ~VIDEO_SWOV_SURFACE_CREATED;',
         '''        pVia->swov.SWfbMem = pVia->swov.HQVMem = NULL;
        memset(&pVia->swov.SWDevice, 0, sizeof(pVia->swov.SWDevice));
        memset(&pVia->swov.overlayRecordV1, 0, sizeof(pVia->swov.overlayRecordV1));
        pPriv->FourCC = 0;
        pVia->VideoStatus &= ~(VIDEO_SWOV_SURFACE_CREATED | VIDEO_SWOV_ON);'''),
    ],
    'via_display.c': [
        ('    dst = drm_bo_map(pScrn, iga->cursor_bo);\n    memset(dst, 0x00, iga->cursor_bo->size);\n    memcpy(dst, image, iga->cursor_bo->size);',
         '''    if (!image || !iga || !iga->cursor_bo || iga->cursor_bo->size < 64 * 64 * sizeof(CARD32))
        return;
    dst = drm_bo_map(pScrn, iga->cursor_bo);
    if (!dst) return;
    memset(dst, 0x00, iga->cursor_bo->size);
    memcpy(dst, image, 64 * 64 * sizeof(CARD32));'''),
    ],
    'via_memmgr.c': [
        ('                    if (domain == TTM_PL_FLAG_VRAM)\n                        drm.offset -= pVia->FBFreeStart;', '                    /* Linux returns an absolute framebuffer offset. */'),

        ('#include "via_driver.h"', '#include "via_driver.h"\n#include "via_screen.h"'),
        ('#include <sys/mman.h>', '#include <sys/mman.h>\n#include <limits.h>'),
        ('                   unsigned long size)', '                   unsigned long size, unsigned int alignment)'),
        ('    int depth = pScrn->bitsPerPixel >> 3;\n    FBLinearPtr linear;',
         '''    int depth = pScrn->bitsPerPixel >> 3;
    unsigned int granularity = 32, divisor;
    unsigned long pixels;
    FBLinearPtr linear;

    if (pScrn->bitsPerPixel < 8 || pScrn->bitsPerPixel > 32 ||
        (pScrn->bitsPerPixel & 7) || !size)
        return BadAlloc;
    pixels = size / depth + !!(size % depth);
    if (pixels > INT_MAX) return BadAlloc;
    /* alignment is a power of two; depth may be three bytes. */
    divisor = depth & -depth;
    if (alignment / divisor > granularity) granularity = alignment / divisor;'''),
        ('                                        (size + depth - 1) / depth,\n                                        32, NULL, NULL, NULL);',
         '                                        pixels,\n                                        granularity, NULL, NULL, NULL);'),
        ('    obj->offset = linear->offset * depth;', '    obj->offset = (unsigned long) linear->offset * depth;'),
        ('    int pitch;\n\n    switch (format)',
         '''    unsigned int pitch, cpp;

    if (!width || !height || !alignment || (alignment & (alignment - 1)) || alignment > INT_MAX)
        return NULL;
    switch (format)'''),
        ('        pitch = width;', '        cpp = 1;'),
        ('        pitch = width * 2;', '        cpp = 2;'),
        ('        pitch = width * 3;', '        cpp = 3;'),
        ('        pitch = width * 4;', '        cpp = 4;'),
        ('        cpp = 4;\n        break;\n    }', '        cpp = 4;\n        break;\n    default:\n        return NULL;\n    }'),
        ('    pitch = ALIGN_TO(pitch, alignment);',
         '''    if (width > (INT_MAX - (alignment - 1)) / cpp) return NULL;
    /* RGB888 rows must also contain complete pixels (LCM(alignment, 3)). */
    if (cpp == 3) {
        if (alignment > INT_MAX / 3 || width > INT_MAX / 3 - (alignment - 1)) return NULL;
        pitch = ALIGN_TO(width, alignment) * 3;
    } else {
        pitch = ALIGN_TO(width * cpp, alignment);
    }
    if (height > UINT_MAX / pitch) return NULL;'''),
        ('    if (!obj->pitch)', '    if (obj && !obj->pitch)'),
        ('    obj = xnfcalloc(1, sizeof(*obj));',
         '''    if (!size || !alignment || (alignment & (alignment - 1)) || alignment > INT_MAX)
        return NULL;
#ifndef HAVE_DRI
    if (pVia->directRenderingType != DRI_NONE) return NULL;
#endif
    obj = xnfcalloc(1, sizeof(*obj));'''),
        ('viaOffScreenLinear(obj, pScrn, size)', 'viaOffScreenLinear(obj, pScrn, size, alignment)'),
        ('    }\n    return obj;\n}\n\nvoid*', '''    }
    if (obj && pVia->directRenderingType == DRI_NONE && !viaNativeBoClaim(pScrn, obj)) {
        /* Unpublished UMS allocation: no GPU can yet reference it. */
        if (pVia->directRenderingType == DRI_NONE)
            xf86FreeOffscreenLinear((FBLinearPtr)obj->handle);
        free(obj);
        obj = NULL;
    }
    return obj;
}

void*'''),
        ('    if (pVia->directRenderingType == DRI_2) {\n        obj->ptr = mmap',
         '''#ifndef HAVE_DRI
    if (pVia->directRenderingType != DRI_NONE) return NULL;
#endif
    if (!obj || !obj->size) return NULL;
    if (obj->ptr) return obj->ptr;
    if (pVia->directRenderingType == DRI_2) {
        obj->ptr = mmap'''),
        ('            obj->ptr = (pVia->FBBase + obj->offset);',
         '''            if (!pVia->FBBase || obj->offset > pVia->videoRambytes ||
                obj->size > pVia->videoRambytes - obj->offset)
                return NULL;
            obj->ptr = (pVia->FBBase + obj->offset);'''),
        ('    if (pVia->directRenderingType == DRI_2) {\n        munmap(obj->ptr, obj->size);',
         '    if (!obj || !obj->ptr) return;\n    if (pVia->directRenderingType == DRI_2) {\n        munmap(obj->ptr, obj->size);'),
        ('    if (obj) {\n        DEBUG(ErrorF("Freed',
         '    if (obj) {\n        if (pVia->directRenderingType == DRI_NONE && !viaNativeBoRelease(pScrn, obj)) return;\n        drm_bo_unmap(pScrn, obj);\n        DEBUG(ErrorF("Freed'),
        ('    Bool ret = TRUE;\n\n    if (pVia->directRenderingType == DRI_2)',
         '''    Bool ret = TRUE;

#ifndef HAVE_DRI
    if (pVia->directRenderingType != DRI_NONE) return FALSE;
#endif
    if (pVia->directRenderingType == DRI_2)'''),
    ],
    'via_driver.c': [
        ('        VIADRICloseScreen(pScreen);\n\n    if (pVia->KMS)',
         '        VIADRICloseScreen(pScreen);\n    if (!viaNativeScreenReady(pScrn)) return FALSE;\n\n    if (pVia->KMS)'),
        ('#include "via_driver.h"', '#include "via_driver.h"\n#include "via_cursor.h"\n#include "via_screen.h"\n#include "xddx.h"\n#include <limits.h>'),
        ('    viaExitAccel(pScreen);', '''    if (!viaNativeScreenReady(pScrn)) return FALSE;
    viaExitAccel(pScreen);
    if (!viaNativeScreenReady(pScrn)) return FALSE;'''),
        ('    if (pScrn->vtSema)\n        VIALeaveVT(VT_FUNC_ARGS(0));',
         '''    if (pScrn->vtSema)
        VIALeaveVT(VT_FUNC_ARGS(0));
    if (!viaNativeScreenReady(pScrn)) return FALSE;'''),
        ('    xf86CrtcConfigPtr xf86_config = XF86_CRTC_CONFIG_PTR(scrn);\n    xf86CrtcPtr crtc = NULL;',
         '''#ifndef HAVE_DRI
    return viaNativeResize(scrn, width, height, map_legacy_formats(scrn->bitsPerPixel, scrn->depth));
#else
    xf86CrtcConfigPtr xf86_config = XF86_CRTC_CONFIG_PTR(scrn);
    xf86CrtcPtr crtc = NULL;'''),
        ('    return FALSE;\n}\n\nstatic const\nxf86CrtcConfigFuncsRec via_xf86crtc_config_funcs',
         '    return FALSE;\n#endif /* HAVE_DRI: original DRI/KMS resize, not admitted. */\n}\n\nstatic const\nxf86CrtcConfigFuncsRec via_xf86crtc_config_funcs'),
        ('    if (!(*pScreen->CreateScreenResources)(pScreen))\n        return FALSE;\n    pScreen->CreateScreenResources = VIACreateScreenResources;',
         '''    Bool chained = pScreen->CreateScreenResources &&
                   (*pScreen->CreateScreenResources)(pScreen);
    pScreen->CreateScreenResources = VIACreateScreenResources;
    if (!chained) return FALSE;'''),
        ('    PixmapPtr rootPixmap;\n    void *surface;',
         '''    PixmapPtr rootPixmap;
    void *surface;
#ifndef HAVE_DRI
    if (!viaNativeScreenReady(pScrn)) return FALSE;
#endif'''),
        ('    if (!pScreen->ModifyPixmapHeader(rootPixmap, pScrn->virtualX,',
         '    PixmapRec saved_root = *rootPixmap;\n    if (!pScreen->ModifyPixmapHeader(rootPixmap, pScrn->virtualX,'),
        ('                                        surface))\n        return FALSE;',
         '                                        surface)) {\n        *rootPixmap = saved_root;\n        return FALSE;\n    }'),
        ('                        viaShadowWindow, 0, NULL))\n            return FALSE;',
         '''                        viaShadowWindow, 0, NULL)) {
            *rootPixmap = saved_root;
            return FALSE;
        }
        if (!xddx_shadow_set_access(pScreen, viaShadowAccess, viaShadowAccessEnd)) {
            shadowRemove(pScreen, rootPixmap);
            *rootPixmap = saved_root;
            return FALSE;
        }'''),
        ('static void *\nviaShadowWindow(', '''static Bool
viaShadowAccess(ScreenPtr screen)
{
    ScrnInfoPtr scrn = xf86ScreenToScrn(screen);
    VIAPtr via = scrn ? VIAPTR(scrn) : NULL;
    return via && via->NoAccel && scrn->vtSema &&
        viaNativeScreenReady(scrn);
}
static void viaShadowAccessEnd(ScreenPtr screen) { (void)screen; }

static void *
viaShadowWindow('''),
        ('    rootPixmap = pScreen->GetScreenPixmap(pScreen);',
         '''    if (!pScreen->GetScreenPixmap || !pScreen->ModifyPixmapHeader ||
        !pVia->drmmode.front_bo) return FALSE;
    rootPixmap = pScreen->GetScreenPixmap(pScreen);
    if (!rootPixmap) return FALSE;'''),
        ('    if (pVia->shadowFB)\n        surface = pVia->ShadowPtr;',
         '    if (pVia->shadowFB) {\n        if (!pVia->ShadowPtr) return FALSE;\n        surface = pVia->ShadowPtr;\n    }'),
        ('    DEBUG(xf86DrvMsg(pScrn->scrnIndex, X_INFO, "VIACloseScreen\\n"));',
         '''    DEBUG(xf86DrvMsg(pScrn->scrnIndex, X_INFO, "VIACloseScreen\\n"));
    if (!viaNativeScreenReady(pScrn) || !viaNativeVTDRIReady(pScrn)) return FALSE;
#ifdef HAVE_DRI
    /* LeaveVT uses the live sync/VQ/offscreen storage. Stop/save before
     * retiring any of it; the later original vtSema test then skips it. */
    if (pVia->directRenderingType == DRI_1 && pScrn->vtSema) {
        VIALeaveVT(VT_FUNC_ARGS(0));
        if (!viaNativeScreenReady(pScrn)) return FALSE;
    }
#endif'''),
        ('    pScrn->pScreen = pScreen;\n    pScrn->displayWidth = pScrn->virtualX;',
         '''#ifndef HAVE_DRI
    /* Shadow/Damage is provided by the single native server. */
    if (!viaNativeScreenReady(pScrn) || pVia->ShadowPtr ||
        (pVia->shadowFB && !pVia->NoAccel) ||
        pVia->directRenderingType != DRI_NONE || pVia->KMS ||
        pScrn->virtualX <= 0 || pScrn->virtualY <= 0 ||
        pScrn->virtualX > 32767 || pScrn->virtualY > 32767 ||
        pScrn->bitsPerPixel < 8 || pScrn->bitsPerPixel > 32 || (pScrn->bitsPerPixel & 7))
        return FALSE;
#endif
    pScrn->pScreen = pScreen;
    pScrn->displayWidth = pScrn->virtualX;'''),
        ('    if (pVia->shadowFB) {\n        int pitch = BitmapBytePad(pScrn->bitsPerPixel * pScrn->virtualX);\n\n        pVia->shadowFB = FALSE;\n        pVia->ShadowPtr = malloc(pitch * pScrn->virtualY);\n        if (pVia->ShadowPtr) {\n            if (shadowSetup(pScreen))\n                pVia->shadowFB = TRUE;\n        }\n    }',
         '''    if (pVia->shadowFB) {
        /* The root header uses the BO pitch, including complete RGB888
         * pixels. The shadow must cover exactly that same extent. */
        unsigned pitch = pVia->drmmode.front_bo->pitch;
        if (!pVia->NoAccel || !pitch || pitch > INT_MAX / pScrn->virtualY)
            return FALSE;
        pVia->ShadowPtr = calloc(pScrn->virtualY, pitch);
        if (!pVia->ShadowPtr) return FALSE;
        if (!shadowSetup(pScreen)) {
            free(pVia->ShadowPtr);
            pVia->ShadowPtr = NULL;
            return FALSE;
        }
    }'''),
        ('    stride = (pScrn->displayWidth * pScrn->bitsPerPixel) / 8;\n    *size = stride;\n    return ((uint8_t *) drm_bo_map(pScrn, pVia->drmmode.front_bo) + row * stride + offset);',
         '''    if (!size) return NULL;
    *size = 0;
    if (!viaNativeScreenReady(pScrn) || !pScrn->vtSema ||
        !pVia->shadowFB || !pVia->ShadowPtr || !pVia->drmmode.front_bo)
        return NULL;
    stride = pVia->drmmode.front_bo->pitch;
    if (stride <= 0 || row >= (unsigned)pScrn->virtualY ||
        offset >= (unsigned)stride ||
        (uint64_t)row * stride + stride > pVia->drmmode.front_bo->size)
        return NULL;
    uint8_t *base = drm_bo_map(pScrn, pVia->drmmode.front_bo);
    if (!base) return NULL;
    *size = stride - offset;
    return base + row * stride + offset;'''),
        ('    if (!pVia->drmmode.front_bo)\n        return FALSE;',
         '''    if (!pVia->drmmode.front_bo)
        return FALSE;
    pScrn->displayWidth = pVia->drmmode.front_bo->pitch / (pScrn->bitsPerPixel / 8);
    pVia->Bpl = pVia->drmmode.front_bo->pitch;'''),
        ('        }\n    }\n    return ret;\n} /* VIAGetRec */',
         '        } else {\n            free(pVia);\n        }\n    }\n    return ret;\n} /* VIAGetRec */'),
        ('    xf86_cursors_fini(pScreen);\n\n    for (i = 0; i < xf86_config->num_crtc; i++) {\n        xf86CrtcPtr crtc = xf86_config->crtc[i];\n        drmmode_crtc_private_ptr iga = crtc->driver_private;\n\n        if (iga->cursor_bo)\n            drm_bo_free(pScrn, iga->cursor_bo);\n    }',
         '    viaCursorExit(pScrn);'),
        ('    if (pVia->ShadowPtr) {\n        shadowRemove(pScreen, pScreen->GetScreenPixmap(pScreen));\n        free(pVia->ShadowPtr);\n        pVia->ShadowPtr = NULL;\n    }\n\n    /* Is the display currently visible? */',
         '    /* Keep shadow storage live until VT restore succeeds. */\n\n    /* Is the display currently visible? */'),
        ('    viaCursorExit(pScrn);', '''    if (pVia->ShadowPtr) {
        shadowRemove(pScreen, pScreen->GetScreenPixmap(pScreen));
        free(pVia->ShadowPtr);
        pVia->ShadowPtr = NULL;
    }
    viaCursorExit(pScrn);'''),
        ('        drm_bo_free(pScrn, pVia->drmmode.front_bo);\n    }',
         '        drm_bo_free(pScrn, pVia->drmmode.front_bo);\n        pVia->drmmode.front_bo = NULL;\n    }'),
    ],
    'via_fp.c': [
        ('    if (!Panel)\n        return;',
         '    if (!Panel || !Options) {\n        free(Panel);\n        free(Options);\n        return;\n    }'),
        ('    if (!cr3b) {\n        return;\n    }',
         '    if (!cr3b) {\n        free(Panel);\n        free(Options);\n        return;\n    }'),
        ('    /* The code to dynamically designate a particular FP',
         '    free(Options);\n\n    /* The code to dynamically designate a particular FP'),
    ],
    'via_exa.c': [
        ('#include "via_rop.h"', '#include "via_rop.h"\n#include "via_accel.h"'),
        ('    ExaDriverPtr pExa = exaDriverAlloc();', '    ExaDriverPtr pExa;'),
        ('    Bool nPOTSupported = TRUE;\n    VIAPtr pVia = VIAPTR(pScrn);',
         '''    Bool nPOTSupported = TRUE;
    VIAPtr pVia = VIAPTR(pScrn);
    if (!viaNativeAccelReady(pVia) || pVia->cb.buf || pVia->exaDriverPtr) return FALSE;
    pExa = exaDriverAlloc();'''),
        ('    viaAccelSync(pScrn);\n    viaTearDownCBuffer(&pVia->cb);',
         '''    if (!viaNativeAccelIdle(pScrn, TRUE)) return;
    if (pVia->exaDriverPtr) {
        struct xddx_screen *screen = xddx_screen(pScrn);
        exaDriverFini(pScreen);
        if (!screen || screen->exa || xddx_current->fault) {
            viaNativeAccelFail(pVia, "openchrome_exa_stop_failed");
            return;
        }
    }
    viaTearDownCBuffer(&pVia->cb);'''),
        ('            exaDriverFini(pScreen);',
         '            /* EXA was drained/detached before releasing any engine BO. */'),
        ('void\nviaExitAccel(ScreenPtr pScreen)', '''/* Future production boundary idle_2d hook; does not enable 3D ownership. */
int
viaNativeHandoffIdle(ScrnInfoPtr pScrn)
{
    if (!xddx_current || xddx_current->state != XDDX_ACTIVE ||
        !xddx_current->current || xddx_current->current->scrn != pScrn)
        return -22;
    if (viaNativeAccelIdle(pScrn, TRUE)) return 0;
    return xddx_current->engine_timeouts ? -110 : -5;
}

void
viaExitAccel(ScreenPtr pScreen)'''),
        ('    if (Success != viaSetupCBuffer(pScrn, &pVia->cb, 0)) {\n        pVia->NoAccel = TRUE;\n        return FALSE;\n    }\n\n    if (!pExa)\n        return FALSE;',
         '''    if (!pExa)
        return FALSE;
    if (Success != viaSetupCBuffer(pScrn, &pVia->cb, 0)) {
        free(pExa);
        pVia->NoAccel = TRUE;
        return FALSE;
    }'''),
        ('    if (!exaDriverInit(pScreen, pExa)) {\n        free(pExa);',
         '    if (!exaDriverInit(pScreen, pExa)) {\n        viaTearDownCBuffer(&pVia->cb);\n        free(pExa);'),
        ('            drm_bo_free(pScrn, pVia->vq_bo);',
         '            drm_bo_free(pScrn, pVia->vq_bo);\n            pVia->vq_bo = NULL;\n            pVia->VQStart = pVia->VQEnd = 0;'),
        ('            drm_bo_free(pScrn, pVia->exa_sync_bo);',
         '            drm_bo_free(pScrn, pVia->exa_sync_bo);\n            pVia->exa_sync_bo = NULL;\n            pVia->markerBuf = NULL;\n            pVia->markerOffset = 0;'),
    ],
    'via_ums.c': [
        ('#include "via_driver.h"', '#include "via_driver.h"\n#include "via_accel.h"'),
        ('Bool\numsAccelInit(ScreenPtr pScreen)', '''/* Native recovery composes the complete original initialization bodies.
 * It keeps the existing VQ/sync BOs and every mode/scanout allocation. */
void
viaNativeRecoverEngines(ScrnInfoPtr pScrn)
{
    VIAPtr pVia=VIAPTR(pScrn);
    viaInitialize2DEngine(pScrn);
    viaInitialize3DEngine(pScrn);
    viaInit3DState(&pVia->v3d);
    /* A failed request has already reported loss; never replay its prefix. */
    pVia->cb.pos=pVia->cb.mode=pVia->cb.header_start=pVia->cb.rindex=0;
    pVia->cb.has3dState=FALSE;
}

Bool
umsAccelInit(ScreenPtr pScreen)'''),
        ('    Bool ret = FALSE;\n',
         '''    Bool ret = FALSE;
    if (!viaNativeAccelReady(pVia) || pVia->vq_bo || pVia->exa_sync_bo) return FALSE;
'''),
        ('    /* Sync marker space. */\n    pVia->exa_sync_bo = drm_bo_alloc(pScrn, 32, 32, TTM_PL_FLAG_VRAM);\n    if (!pVia->exa_sync_bo)\n        goto err;\n',
         '    /* Sync marker space uses the BO just allocated above. */\n'),
        ('        if (pVia->exa_sync_bo)\n            drm_bo_free(pScrn, pVia->exa_sync_bo);\n        if (pVia->vq_bo)\n            drm_bo_free(pScrn, pVia->vq_bo);',
         '''        if (pVia->exa_sync_bo)
            drm_bo_free(pScrn, pVia->exa_sync_bo);
        pVia->exa_sync_bo = NULL;
        if (pVia->vq_bo)
            drm_bo_free(pScrn, pVia->vq_bo);
        pVia->vq_bo = NULL;
        pVia->VQStart = pVia->VQEnd = pVia->markerOffset = 0;'''),
        ('    clockRanges->next = NULL;', '    if (!clockRanges) return FALSE;\n    clockRanges->next = NULL;'),
        ('    int maxY;\n\n#ifdef HAVE_DRI',
         '''    int maxY;

    /* Native EXA owns all its BOs, including the front buffer, through the
     * shared nonmoving manager. No independent X pixmap heap is present. */
    if (pVia->directRenderingType == DRI_NONE) {
        if (pScrn->bitsPerPixel < 8 || pScrn->bitsPerPixel > 32 ||
            (pScrn->bitsPerPixel & 7) || pVia->Bpp != pScrn->bitsPerPixel / 8 ||
            pVia->Bpl <= 0 || pVia->FBFreeStart < 0 || pVia->FBFreeStart >= pVia->FBFreeEnd ||
            pVia->FBFreeEnd > pVia->videoRambytes)
            return FALSE;
        offset = pVia->FBFreeStart / pVia->Bpp + !!(pVia->FBFreeStart % pVia->Bpp);
        size = pVia->FBFreeEnd / pVia->Bpp - offset;
        if (size <= 0) return FALSE;
        return xf86InitFBManagerLinear(pScreen, offset, size);
    }

#ifdef HAVE_DRI'''),
        ('    int bMemSize = 0;\n\n    if (!xf86LoadSubModule',
         '''    int bMemSize = 0;

#ifdef HAVE_PCIACCESS
    /* Required UMA functions must exist before the upstream ID dereference. */
    switch (pVia->Chipset) {
    case VIA_CLE266:
        if (!bridge) return FALSE;
        break;
    case VIA_KM400:
        if (!bridge || (DEVICE_ID(bridge) == 0x0296 && !vgaDevice)) return FALSE;
        break;
    case VIA_PM800: case VIA_P4M800PRO: case VIA_K8M800:
    case VIA_P4M890: case VIA_K8M890: case VIA_P4M900:
    case VIA_CX700: case VIA_VX800: case VIA_VX855: case VIA_VX900:
        if (!vgaDevice) return FALSE;
        break;
    }
#endif

    if (!xf86LoadSubModule''')],
    'via_kms.c': [
        ('    mode->name = strdup(kmode->name);',
         '    mode->name = xstrdup(kmode->name); /* native server-owned string */'),
        ('#include <xf86drm.h>', '#ifdef HAVE_DRI\n#include <xf86drm.h>\n#endif'),
        ('                area = largest;', '                largest = area;'),
        ('static void\ndrmmode_ConvertFromKMode', '#ifdef HAVE_DRI\nstatic void\ndrmmode_ConvertFromKMode'),
    ],
    'via_rop.h': [('(VIAROP[vRop].copy << 24)', '((CARD32)VIAROP[vRop].copy << 24)'),
                  ('(VIAROP[vRop].pattern << 24)', '((CARD32)VIAROP[vRop].pattern << 24)')],
    'via_regs.h': [
        ('#define VIASETREG(addr, data)   *(volatile unsigned int *)(pVia->MapBase + (addr)) = (data)',
         '#define VIASETREG(addr, data)   MMIO_OUT32(pVia->MapBase, (addr), (data))'),
        ('#define VIAGETREG(addr)         *(volatile unsigned int *)(pVia->MapBase + (addr))',
         '#define VIAGETREG(addr)         MMIO_IN32(pVia->MapBase, (addr))')],
    'via_exa_h2.c': [('(0xF0 << 24)', '((CARD32)0xF0 << 24)'),
                     ('CARD32 modeMask = (1 << ((1 << tdc->bytesPPShift) << 3)) - 1;',
                      'CARD32 modeMask = (CARD32)((1ULL << ((1u << tdc->bytesPPShift) << 3)) - 1u);')],
    'via_exa_h6.c': [('(0xF0 << 24)', '((CARD32)0xF0 << 24)'),
                     ('OUT_RING_H1(VIA_REG_DSTBASE_M1, pVia->curMarker >> 3);',
                      'OUT_RING_H1(VIA_REG_DSTBASE_M1, pVia->markerOffset >> 3);'),
                     ('CARD32 modeMask = (1 << ((1 << tdc->bytesPPShift) << 3)) - 1;',
                      'CARD32 modeMask = (CARD32)((1ULL << ((1u << tdc->bytesPPShift) << 3)) - 1u);')],
    'via_sii164.h': [('const xf86OutputFuncsRec via_sii164_funcs;', 'extern const xf86OutputFuncsRec via_sii164_funcs;')],
    'via_driver.h': [('const xf86CrtcFuncsRec iga1_crtc_funcs;', 'extern const xf86CrtcFuncsRec iga1_crtc_funcs;'), ('const xf86CrtcFuncsRec iga2_crtc_funcs;', 'extern const xf86CrtcFuncsRec iga2_crtc_funcs;'),
                     ('    unsigned long offsets[VIA_XVMC_MAX_BUFFERS];',
                      '    unsigned long offsets[VIA_XVMC_MAX_BUFFERS];\n    void *native_client_child;\n    Bool native_child_pro;\n    CARD32 native_palette[16];\n    XID native_subpicture;\n    Bool native_progressive;'),
                     ('#define VIA_XVMC_MAX_BUFFERS 2', '#include "via_xvmc.h"\n#include "via_xvmc_packets.h"\n#define VIA_XVMC_MAX_BUFFERS 2'),
                     ('    drm_context_t drmCtx;', '''    drm_context_t drmCtx;
    Bool native_use_agp;
    struct chrome_xvmc_matrices native_matrices;
    ViaXvMCAttrHolder native_attributes;
    Bool native_attributes_changed;
    Bool native_have_xv;
    struct chrome_xvmc_drawables *native_drawables;
    struct chrome_xvmc_connection *native_connection;
    Bool native_client_pro;
    unsigned native_last_displayed;
    int native_source[4], native_destination[4];'''),
                     ('    drmmode_rec         drmmode;', '    drmmode_rec         drmmode;\n    struct buffer_object *resize_retained_bo; /* failed native scanout restore */\n    Bool xv_surface_quarantined;\n    Bool accel_quarantined;\n    Bool video_regs_valid;\n    Bool native_vt_entering; /* scoped to the actual owned EnterVT call */\n    Bool native_vt_failed; /* survives clearing the transport fault */\n    unsigned native_bo_frees; /* actual drm_bo_free releases; retention proof */\n    XF86VideoAdaptorPtr xv_adaptors[1];\n    XF86VideoAdaptorPtr *xv_all_adaptors;'),
                     ('#include "xf86Cursor.h"', '#include "xf86Cursor.h"\n#include "xf86xv.h"'),
                     ('int viaOffScreenLinear(struct buffer_object *obj, ScrnInfoPtr pScrn, unsigned long size);',
                      'int viaOffScreenLinear(struct buffer_object *obj, ScrnInfoPtr pScrn, unsigned long size, unsigned int alignment);')],
    'via_vt1632.h': [('const xf86OutputFuncsRec via_vt1632_funcs;', 'extern const xf86OutputFuncsRec via_vt1632_funcs;')],
    'via_memcpy.c': [('#ifdef __i386__\n', '#if defined(__i386__) && !defined(CIUKI_NO_FPU)\n')],
}
def main():
    record = json.loads((TREE / 'UPSTREAM.json').read_text())
    inventory = {str(p.relative_to(TREE)) for p in (TREE / 'upstream').rglob('*') if p.is_file()}
    inventory.add('xf86-video-openchrome-0.6.0.tar.bz2')
    if inventory != set(record['files']):
        raise SystemExit('upstream file inventory changed')
    sums = ''.join(f'{digest}  {name}\n' for name, digest in record['files'].items())
    if (TREE / 'SHA256SUMS').read_text() != sums:
        raise SystemExit('upstream checksum manifest changed')
    for name, digest in record['files'].items():
        if hashlib.sha256((TREE / name).read_bytes()).hexdigest() != digest:
            raise SystemExit('upstream integrity failure: ' + name)
    mono = generate_mono(TREE)
    mono_path = HERE / 'gen/via_cursor_mono.c'
    if '--check' in sys.argv:
        if not mono_path.exists() or mono_path.read_text() != mono:
            raise SystemExit('mono cursor compilation view changed')
    else:
        mono_path.write_text(mono)
    generated = {p.name for p in (TREE / 'upstream/src').glob('*') if p.suffix in ('.c', '.h')}
    generated.add('via_cursor_mono.c')
    generated.add('via_xvmc_sync.h')
    packet_views = generate_xvmc_packets(TREE)
    packet_views['via_xvmc_subpicture_client.h'] = generate_xvmc_subpicture(TREE)
    packet_views['via_xvmc_present_client.h'] = generate_xvmc_present(TREE)
    packet_views.update(generate_xvmc_drawable(TREE))
    packet_views.update(generate_xvmc_client(TREE))
    generated.update(packet_views)
    if '--check' in sys.argv and {p.name for p in (HERE / 'gen').iterdir()} != generated:
        raise SystemExit('compilation view inventory changed')
    for path in sorted((TREE / 'upstream/src').glob('*')):
        if path.suffix not in ('.c', '.h'): continue
        name = path.name
        patches = PATCHES.get(name, [])
        text = (TREE / 'upstream/src' / name).read_bytes().decode('utf-8')
        for old, new in patches:
            expected = 2 if name == 'via_display.c' or (name == 'via_xvmc.c' and old == '            free(vXvMC->cPrivs[i]);') or (name == 'via_dri.c' and old in (
                '        } while (-EAGAIN == err);', '        if (err)\n            return err;')) else 1
            if text.count(old) != expected:
                raise SystemExit('compilation view anchor changed: ' + name)
            text = text.replace(old, new)
        if name == 'via_driver.h':
            text = text.replace('    struct buffer_object *resize_retained_bo;',
                '    struct via_mono_cursor *native_mono;\n    Bool native_vt_saved;\n    Bool native_aborting;\n    struct buffer_object *native_dri_snapshot_bo;\n    unsigned long native_dri_snapshot_bytes;\n    unsigned long native_dri_snapshot_offset;\n    Bool native_dri_snapshot_dma;\n    Bool native_dri_borrowed;\n    unsigned long native_dri_snapshot_allocation;\n    struct buffer_object *resize_retained_bo;')
        if name == 'via_xvmc.c':
            match = re.search(r'(?m)^static int\nviaXvMCInterceptPutImage\([^;{]*\)\n\{.*?^\}', text, re.S)
            assert match
            original = match[0]
            checked = original.replace('{\n', '{\n    int native_attribute_error;\n', 1)
            checked, changes = re.subn(r'(?m)^(\s*)viaXvMCDisplayAttributes\(([^;]+)\);',
                r'\1if ((native_attribute_error = viaXvMCDisplayAttributes(\2)) != Success) return native_attribute_error;', checked)
            assert changes == 5
            text = text[:match.start()] + checked + text[match.end():]
            assert text.count('INT32 ** priv') == 6
            text = text.replace('INT32 ** priv', 'CARD32 ** priv')
            assert text.count('(INT32 *) calloc') == 2
            text = text.replace('(INT32 *) calloc', '(CARD32 *) calloc')
            for indent, result in ((20, ''), (12, ' BadAccess')):
                old = ' ' * indent + 'while (VIAGETREG(V_COMPOSE_MODE) &\n' + \
                    ' ' * (indent + 7) + '(V1_COMMAND_FIRE | V3_COMMAND_FIRE)) ;'
                assert text.count(old) == 1
                text = text.replace(old, ' ' * indent +
                    'if (!viaNativeVideoWait(pVia, V_COMPOSE_MODE,\n' + ' ' * (indent + 8) +
                    'V1_COMMAND_FIRE | V3_COMMAND_FIRE, 0, 0, 50000, FALSE)) {\n' +
                    ' ' * (indent + 4) + 'pVia->native_vt_failed = TRUE; return' + result + ';\n' +
                    ' ' * indent + '}')
            text = text.replace('            viaXvMCSetDisplayLock(pScrn, vx);',
                                '            if (viaXvMCSetDisplayLock(pScrn, vx)) return BadAccess;')
            old = '            drm_bo_free(pScrn, vXvMC->sPrivs[i]->memory_ref);'
            assert text.count(old) == 2
            text = text.replace(old, '''            if (vXvMC->sPrivs[i]->native_client_child) {
                int e = vXvMC->sPrivs[i]->native_child_pro ? chrome_xvmc_pro_child_destroy(vXvMC->sPrivs[i]->native_client_child) : chrome_xvmc_normal_child_destroy(vXvMC->sPrivs[i]->native_client_child);
                if (e) { viaNativeVideoFail(pVia,"openchrome_xvmc_client_retained"); return; }
                vXvMC->sPrivs[i]->native_client_child=NULL;
            }
''' + old + '\n            if ((pVia->native_vt_failed && (!xddx_current || !xddx_current->retiring_failed)) || (xddx_current && xddx_current->fault)) return;')
            old = '            free(vXvMC->sPrivs[i]);'
            assert text.count(old) == 3
            split = text.index('static void\nViaXvMCDestroySurface')
            before, after = text[:split], text[split:]
            assert after.count(old) == 2
            text = before + after.replace(old, '''            /* Association is an owned DIX name, never an escaping pointer.
             * Clear it only after successful device/BO retirement, before
             * the name can be reused by this client. */
            for (unsigned j = 0; j < VIA_XVMC_MAX_SURFACES; j++)
                if (vXvMC->sPrivs[j] &&
                    vXvMC->sPrivs[j]->native_subpicture == vXvMC->surfaces[i])
                    vXvMC->sPrivs[j]->native_subpicture = 0;
''' + old)
        if name == 'via_xv_overlay.c':
            start = text.index('void\nViaSwovSurfaceDestroy(')
            end = text.index('\nstatic void', start)
            body = text[start:end]
            pattern = r'drm_bo_free\(pScrn, (pVia->swov\.(?:SWfbMem|HQVMem))\);'
            assert len(re.findall(pattern, body)) == 5
            body = re.sub(pattern, lambda m: m[0] +
                '\n                if (!viaNativeVideoReady(pVia)) return;\n                ' + m[1] + ' = NULL;', body)
            text = text[:start] + body + text[end:]
        if name == 'via_memmgr.c':
            text=text.replace('#include "via_screen.h"', '#include "via_screen.h"\n#include "xddx.h"')
            old = '''                size = ALIGN_TO(size, alignment);
                drm.context = DRIGetContext(pScrn->pScreen);
                drm.size = size;'''
            assert text.count(old) == 1
            text = text.replace(old, '''                /* The legacy module has no alignment argument. Reserve the
                 * leading alignment gap as well as the complete logical BO;
                 * rounding only its returned offset can overlap a neighbour. */
                if (size > UINT_MAX - 2 * (alignment - 1)) { free(obj); return NULL; }
                size = ALIGN_TO(size, alignment);
                unsigned int native_allocation = size + alignment - 1;
                drm.context = DRIGetContext(pScrn->pScreen);
                drm.size = native_allocation;''')
            old = '                if (!ret && (size == drm.size)) {'
            assert text.count(old) == 1
            text = text.replace(old, '                if (!ret && (native_allocation == drm.size)) {')
            old = '                    obj->size = drm.size;'
            assert text.count(old) == 1
            text = text.replace(old, '                    obj->size = size;')
            anchor = '    obj = drm_bo_alloc(pScrn, pitch * height, alignment, domain);'
            assert text.count(anchor) == 1
            text = text.replace(anchor, '''    VIAPtr via=VIAPTR(pScrn);
    const struct xddx_services *sv=xddx_current ? xddx_current->sv : NULL;
    if (via->directRenderingType==DRI_1 && via->native_dri_borrowed &&
        sv && sv->vram_claim && !via->drmmode.front_bo &&
        width==(unsigned)pScrn->virtualX && height==(unsigned)pScrn->virtualY &&
        domain==TTM_PL_FLAG_VRAM)
        obj=viaNativeFrontBo(pScrn,pitch*height);
    else
        obj = drm_bo_alloc(pScrn, pitch * height, alignment, domain);''')
            start=text.index('    if (obj && pVia->directRenderingType == DRI_NONE && !viaNativeBoClaim')
            end=text.index('    return obj;',start)
            text=text[:start]+'''    if (obj && obj->domain==TTM_PL_FLAG_VRAM && pVia->directRenderingType!=DRI_2) {
        if (viaNativeBoClaim(pScrn,obj)) obj->native_claimed=TRUE;
        else {
            /* Unpublished allocation. Keep backing if the actual allocator
             * refuses its release; a generic fault cannot make it reusable. */
            drm_bo_free(pScrn,obj);
            obj=NULL;
        }
    }
'''+text[end:]
            text=text.replace('if (pVia->directRenderingType == DRI_NONE && !viaNativeBoRelease(pScrn, obj)) return;',
                              '''if (obj->native_claimed && (obj->native_front || pVia->directRenderingType!=DRI_1)) {
            if (!viaNativeBoRelease(pScrn,obj)) return;
            obj->native_claimed=FALSE;
        } else if (obj->native_claimed && !viaNativeBoIdle(pScrn)) return;''')
            anchor='        switch (obj->domain) {'
            # The second occurrence is free, after drm_bo_unmap.
            pos=text.index(anchor,text.index('void\ndrm_bo_free('))
            text=text[:pos]+'''        if (obj->native_front) { pVia->native_bo_frees++; free(obj); return; }
'''+text[pos:]
            anchor='                    ErrorF("DRM failed to free for handle %lu.\\n", obj->handle);'
            assert text.count(anchor)==2
            text=text.replace(anchor, '''                {
                    if (xddx_current && !xddx_current->fault)
                        xddx_current->fault="openchrome_bo_free_failed";
                    pVia->native_vt_failed=TRUE;
                    return;
                }''')
            anchor='                drm.index = obj->handle;'
            assert text.count(anchor)==1
            text=text.replace(anchor,'                if (!obj->native_allocator_released) {\n'+anchor)
            anchor='            } else  if (pVia->directRenderingType == DRI_2) {'
            assert text.count(anchor)==1
            text=text.replace(anchor,'''                obj->native_allocator_released=TRUE;
                }
'''+anchor)
            start=text.index('void\ndrm_bo_free(')
            pos=text.index('        free(obj);',text.index('        default:',start))
            text=text[:pos]+'''        if (obj->native_claimed) {
            if (!viaNativeBoRelease(pScrn,obj)) return;
            obj->native_claimed=FALSE;
        }
        pVia->native_bo_frees++;
'''+text[pos:]
            text=text.replace('    if (!obj || !obj->size) return NULL;',
                              '    if (!obj || !obj->size || obj->native_allocator_released) return NULL;')
        if name == 'via_fp.c':
            text += '''
/* Typed adaptation of the old driver's single panel record. No register
 * sequence here: mode/scale programming remains in via_lvds_mode_set. */
Bool viaCursorPanel(ScrnInfoPtr scrn, int *height, int *source)
{
    xf86CrtcConfigPtr config = XF86_CRTC_CONFIG_PTR(scrn);
    if (!config || !height || !source) return FALSE;
    *height = *source = 0;
    for (int i = 0; i < config->num_output; i++) {
        xf86OutputPtr output = config->output[i];
        if (output->funcs != &via_lvds_funcs || !output->crtc || !output->crtc->enabled)
            continue;
        ViaPanelInfoPtr panel = output->driver_private;
        if (!panel) return FALSE;
        if (!panel->Scale) continue;
        int h = panel->NativeHeight, s = output->crtc->mode.VDisplay;
        if (*height && (*height != h || *source != s)) return FALSE;
        *height = h; *source = s;
    }
    return TRUE;
}
'''
        if name == 'via_exa.c':
            # The entire release file was authenticated above. Replace only
            # these completion loops, keeping the release's public callbacks.
            start = text.index('void\nviaFlushPCI(ViaCommandBuffer *cb)\n{')
            end = text.index('\n#ifdef HAVE_DRI', start)
            text = text[:start] + '''void
viaFlushPCI(ViaCommandBuffer *cb)
{
    viaNativeFlushPCI(cb);
}
''' + text[end:]
            start = text.index('void\nviaAccelSync(ScrnInfoPtr pScrn)\n{')
            end = text.index('\n/*\n * Wait for the value', start)
            text = text[:start] + '''void
viaAccelSync(ScrnInfoPtr pScrn)
{
    (void)viaNativeAccelIdle(pScrn, TRUE);
}
''' + text[end:]
            start = text.index('static void\nviaAccelWaitMarker(ScreenPtr pScreen, int marker)\n{')
            end = text.index('\n#ifdef HAVE_DRI', start)
            text = text[:start] + '''static void
viaAccelWaitMarker(ScreenPtr pScreen, int marker)
{
    (void)viaNativeAccelWaitMarker(xf86ScreenToScrn(pScreen), (CARD32)marker);
}
''' + text[end:]
        if name == 'via_driver.c':
            anchor='    if (!viaNativeScreenReady(pScrn) || !viaNativeVTDRIReady(pScrn)) return FALSE;'
            assert text.count(anchor)==1
            text=text.replace(anchor,anchor+'\n    if (!viaNativeDRIRetireReady(pScrn)) return FALSE;')
            anchor = 'static Bool\nVIAEnterVT_internal('
            assert text.count(anchor) == 1
            text = text.replace(anchor, '''static Bool viaNativeVTDRIReady(ScrnInfoPtr scrn)
{
#ifdef HAVE_DRI
    VIAPtr via = VIAPTR(scrn);
    if (via->directRenderingType == DRI_1 &&
        (!via->pDRIInfo || !via->pDRIInfo->devPrivate ||
         !DRIGetSAREAPrivate(scrn->pScreen) || !DRIGetContext(scrn->pScreen))) {
        via->native_vt_failed = TRUE;
        if (!xddx_current->fault) xddx_current->fault = "openchrome_dri_screen_missing";
        return FALSE;
    }
#endif
    return TRUE;
}

static Bool
VIAEnterVT_internal(''', 1)
            start = text.index('static Bool\nVIAEnterVT_internal(')
            end = text.index('\nstatic Bool\nVIAEnterVT(', start)
            body = text[start:end].replace('VIAEnterVT_internal(', 'VIAEnterVT_core(', 1)
            for callback in ('crtc->funcs->save(crtc);', 'output->funcs->save(output);'):
                assert body.count(callback) == 1
                body = body.replace(callback, callback + '\n        if (!viaNativeScreenReady(pScrn)) return FALSE;')
            body = body.replace('            viaRestoreVideo(pScrn);',
                '            viaRestoreVideo(pScrn);\n        if (!viaNativeScreenReady(pScrn)) return FALSE;')
            for callback in ('VIADRIRingBufferInit(pScrn);', 'viaDRIOffscreenRestore(pScrn);'):
                assert body.count(callback) == 1
                body = body.replace(callback, callback + '\n            if (!viaNativeScreenReady(pScrn)) return FALSE;')
            body = body.replace('    if (!xf86SetDesiredModes(pScrn))',
                '    pVia->native_vt_saved = TRUE; /* complete upstream snapshot */\n    if (!xf86SetDesiredModes(pScrn))')
            body = body.replace('        /* Restore video status. */', '''        /* 0.2.903 ordering: cursor before video restore. */
        if (pVia->native_mono) {
            viaMonoCursorRestore(pScrn);
            if (!viaNativeScreenReady(pScrn)) return FALSE;
        }
        /* Restore video status. */''')
            text = text[:start] + body + '''
static Bool
VIAEnterVT_internal(ScrnInfoPtr pScrn, int flags)
{
    VIAPtr via = pScrn ? VIAPTR(pScrn) : NULL;
    if (!via || !xddx_current || xddx_current->fault || via->native_vt_entering ||
        xddx_current->state == XDDX_BORROWED_3D) return FALSE;
    /* The server publishes ACTIVE only after EnterVT returns. Permit the
     * original video/engine callbacks during this one owned AWAY call. */
    via->native_vt_entering = TRUE;
    Bool ok = viaNativeScreenReady(pScrn) && viaNativeVTDRIReady(pScrn) && VIAEnterVT_core(pScrn, flags);
    via->native_vt_entering = FALSE;
    if (!ok || xddx_current->fault) via->native_vt_failed = TRUE;
    return ok && !xddx_current->fault;
}
''' + text[end:]
            start = text.index('static void\nVIALeaveVT(')
            end = text.index('\nstatic void\nVIAFreeRec(', start)
            body = text[start:end].replace('VIALeaveVT(', 'VIALeaveVT_core(', 1)
            anchor = '    DEBUG(xf86DrvMsg(pScrn->scrnIndex, X_INFO, "VIALeaveVT\\n"));'
            assert body.count(anchor) == 1
            body = body.replace(anchor, anchor + '\n    if (!viaNativeScreenReady(pScrn)) return;')
            for callback in ('viaSaveVideo(pScrn);', 'output->funcs->restore(output);', 'crtc->funcs->restore(crtc);',
                             'DRILock(xf86ScrnToScreen(pScrn), 0);', 'viaAccelSync(pScrn);',
                             'VIADRIRingBufferCleanup(pScrn);', 'viaDRIOffscreenSave(pScrn);'):
                assert body.count(callback) == 1
                body = body.replace(callback, callback + '\n        if (!viaNativeScreenReady(pScrn)) return;')
            body = body.replace('        saPriv->ctxOwner = ~0;', '''        if (!saPriv) {
            pVia->native_vt_failed = TRUE;
            xddx_current->fault = "openchrome_dri_sarea_missing";
            return;
        }
        saPriv->ctxOwner = ~0;''')
            body = body.replace('    for (i = 0; i < xf86_config->num_output; i++) {', '''    /* 0.2.903 ordering: cursor after video save. */
    if (pVia->native_mono) {
        viaMonoCursorStore(pScrn);
        if (!viaNativeScreenReady(pScrn)) return;
    }
    for (i = 0; i < xf86_config->num_output; i++) {''')
            text = text[:start] + body + '''
static void
VIALeaveVT(VT_FUNC_ARGS_DECL)
{
    SCRN_INFO_PTR(arg);
    VIAPtr via = pScrn ? VIAPTR(pScrn) : NULL;
    if (!via || !viaNativeScreenReady(pScrn) || !viaNativeVTDRIReady(pScrn)) return;
    VIALeaveVT_core(VT_FUNC_ARGS(0));
    if (xddx_current->fault) via->native_vt_failed = TRUE;
    else via->native_vt_saved = FALSE;
}
''' + text[end:]
            start = text.index('    if (pVia->drmmode.hwcursor) {', text.index('VIAScreenInit(SCREEN_INIT_ARGS_DECL)\n{'))
            end = text.index('\n    pScrn->vtSema = TRUE;', start)
            original = (TREE / 'upstream/src/via_driver.c').read_text()
            # Authenticate the full replaced block, rather than accepting a
            # nearby matching label after an upstream change.
            assert hashlib.sha256(original.encode()).hexdigest() == record['files']['upstream/src/via_driver.c']
            text = text[:start] + '''    if (pVia->drmmode.hwcursor && !viaCursorInit(pScrn)) {
        pVia->drmmode.hwcursor = FALSE;
        xf86DrvMsg(pScrn->scrnIndex, X_WARNING,
                   "Hardware cursor unavailable; using software cursor.\\n");
    }
''' + text[end:]
            old = '    return (*pScreen->CloseScreen) (CLOSE_SCREEN_ARGS);'
            assert text.count(old) == 1
            text = text.replace(old, '''    /* A failed start before fbScreenInit has no lower screen to close. */
    if (pVia->native_aborting && !pScreen->CloseScreen) return TRUE;
    return (*pScreen->CloseScreen) (CLOSE_SCREEN_ARGS);''')
            text += '''
/* Abort only after the existing owner proves all engines stopped. Keep the
 * release CloseScreen body, including every resource and checked VT step.
 * vtSema is not evidence that ScreenInit reached its firmware snapshot. */
int viaNativeAbortStart(ScrnInfoPtr scrn)
{
    VIAPtr via = scrn ? VIAPTR(scrn) : NULL;
    ScreenPtr screen = scrn ? scrn->pScreen : NULL;
    if (!via || !screen || !viaNativeScreenReady(scrn) ||
        !xddx_current->sv->gpu_quiesce ||
        xddx_current->sv->gpu_quiesce(xddx_current->sv->ctx)) return -16;
    if (screen->CloseScreen != VIACloseScreen)
        via->CloseScreen = screen->CloseScreen;
    scrn->vtSema = via->native_vt_saved;
    via->native_aborting = TRUE;
    Bool ok = VIACloseScreen(scrn->scrnIndex, screen);
    via->native_aborting = FALSE;
    return ok && !xddx_current->fault ? 0 : -5;
}
'''
        if name == 'via_kms.c':
            anchor='#ifdef HAVE_UDEV\nstatic void\ndrmmode_handle_uevents'
            assert text.count(anchor)==1
            text=text.replace(anchor,'\n#else /* Native UMS: no DRM modesetting provider. */\nBool KMSCrtcInit(ScrnInfoPtr scrn, drmmode_ptr drmmode)\n{ return FALSE; }\n#endif /* HAVE_DRI */\n\n'+anchor)
        if name == 'via_xv.c':
            old='        viaXvMCInitXv(pScrn, viaAdaptPtr[i]);'
            assert text.count(old)==1
            text=text.replace(old, '        if (viaXvMCInitXv(pScrn, pVia->xv_adaptors[i]) != Success) {\n            viaFreeAdaptors(pScrn); return 0;\n        }')
            text = text.replace('viaAdaptPtr', 'pVia->xv_adaptors').replace('allAdaptors', 'pVia->xv_all_adaptors')
            text = text.replace('    vmmtr viaVidEng = (vmmtr) (pVia->MapBase + 0x200);\n', '')
            text = text.replace('    memcpy(pVia->VideoRegs, (void*)viaVidEng, sizeof(video_via_regs));', '''    if (!viaNativeVideoReady(pVia)) return;
    pVia->video_regs_valid = FALSE;
    if (!pVia->VideoRegs) {
        viaNativeVideoFail(pVia, "openchrome_video_save_missing");
        return;
    }
    for (unsigned i = 0; i < sizeof(video_via_regs) / sizeof(CARD32); i++) {
        ((CARD32 *)pVia->VideoRegs)[i] = VIAGETREG(0x200 + i * sizeof(CARD32));
        if (!viaNativeVideoReady(pVia)) return;
    }''')
            text = re.sub(r'viaVidEng->(\w+)\s*=\s*([^;]+);',
                lambda m: 'VIASETREG(0x200 + offsetof(video_via_regs, ' + m[1] + '), ' + m[2] + ');', text)
            text = re.sub(r'\(\(vmmtr\) viaVidEng\)->(\w+)',
                lambda m: 'VIAGETREG(0x200 + offsetof(video_via_regs, ' + m[1] + '))', text)
            start = text.index('void\nviaSaveVideo(', text.index('static void\nviaResetVideo('))
            end = text.index('\nvoid\nviaRestoreVideo(', start)
            save = text[start:end]
            save = save[:save.rindex('}')] + '    pVia->video_regs_valid = viaNativeVideoReady(pVia);\n}\n'
            text = text[:start] + save + text[end:]
            text = text.replace('    video_via_regs  *localVidEng = pVia->VideoRegs;', '''    video_via_regs  *localVidEng = pVia->VideoRegs;
    if (!viaNativeVideoReady(pVia)) return;
    if (!localVidEng || !pVia->video_regs_valid) {
        viaNativeVideoFail(pVia, "openchrome_video_save_invalid");
        return;
    }''')
            start = text.index('void\nviaExitVideo(', text.index('static void\nviaResetVideo('))
            end = text.index('\nvoid\nviaInitVideo(', start)
            text = text[:start] + '''#include "via_xv_lifetime.h"

void
viaExitVideo(ScrnInfoPtr pScrn)
{
    VIAPtr pVia = VIAPTR(pScrn);
    if (!viaNativeVideoReady(pVia)) return;
#ifdef HAVE_DRI
    /* Still unadmitted: the shared provider must prove DMA/XvMC stop. */
    ViaCleanupXVMC(pScrn, pVia->xv_adaptors, XV_ADAPT_NUM);
#endif
    VIASETREG(V1_CONTROL, 0);
    VIASETREG(V3_CONTROL, 0);
    VIASETREG(V_COMPOSE_MODE, V1_COMMAND_FIRE);
    VIASETREG(V_COMPOSE_MODE, V3_COMMAND_FIRE);
    if (!viaNativeVideoWait(pVia, V_COMPOSE_MODE,
            V1_COMMAND_FIRE | V3_COMMAND_FIRE, 0, 0, 50000, FALSE)) return;
    for (int i = 0; i < XV_ADAPT_NUM; i++) {
        XF86VideoAdaptorPtr a = pVia->xv_adaptors[i];
        if (!a || !a->pPortPrivates || !a->pPortPrivates[0].ptr) continue;
        for (int j = 0; j < a->nPorts; j++) {
            viaStopVideo(pScrn, (viaPortPrivPtr)a->pPortPrivates[0].ptr + j, TRUE);
            if (!viaNativeVideoReady(pVia)) return;
        }
    }
    viaFreeAdaptors(pScrn);
    free(pVia->VidRegBuffer);
    pVia->VidRegBuffer = NULL;
    pVia->VidRegCursor = 0;
}
''' + text[end:]
            text = text.replace('    viaResetVideo(pScrn);\n    *adaptors = pVia->xv_adaptors;', '''    viaResetVideo(pScrn);
    if (!viaNativeVideoReady(pVia)) {
        viaFreeAdaptors(pScrn);
        return 0;
    }
    *adaptors = pVia->xv_adaptors;''')
            old = '''            while ((VIAGETREG(HQV_CONTROL + proReg) & HQV_SW_FLIP)
                    && --count);'''
            assert text.count(old) == 2
            text = text.replace(old, '''            if (!viaNativeVideoWait(pVia, HQV_CONTROL + proReg,
                    HQV_SW_FLIP, 0, 0, 50000, FALSE)) return;''')
            text = text.replace('    /* Find out which CRTC the surface will belong to */', '''    if (!viaNativeVideoReady(pVia)) return BadAlloc;
#ifndef HAVE_DRI
    if (!pPriv || !buf || !clipBoxes || !pDraw || !pScrn->currentMode ||
        !viaFastVidCpy || width <= 0 || height <= 0 ||
        width > VIA_MAX_XVIMAGE_X || height > VIA_MAX_XVIMAGE_Y ||
        src_x < 0 || src_y < 0 || src_w <= 0 || src_h <= 0 ||
        src_x > width - src_w || src_y > height - src_h ||
        drw_w <= 0 || drw_h <= 0 || drw_x > 32767 - drw_w ||
        drw_y > 32767 - drw_h) return BadValue;
    switch (id) {
    case FOURCC_YV12: case FOURCC_I420:
        if ((width | height) & 1) return BadValue;
        break;
    case FOURCC_YUY2: case FOURCC_RV15: case FOURCC_RV16: case FOURCC_RV32:
        break;
    default: return BadMatch;
    }
#endif

    /* Find out which CRTC the surface will belong to */''')
            text = text.replace('    /* Color Key */\n    if (attribute == xvColorKey)',
                '    if (!viaNativeVideoReady(pVia)) return BadAlloc;\n\n    /* Color Key */\n    if (attribute == xvColorKey)')
            start = text.index('void\nviaRestoreVideo(', text.index('static void\nviaResetVideo('))
            end = text.index('\n}\n', start)
            text = text[:end] + '\n    viaNativeVideoReady(pVia); /* retain live BOs on an access failure */' + text[end:]
            # All remaining functions with a final success return must check
            # access faults rather than report the driver's former success.
            for symbol in ('viaSetPortAttribute', 'viaPutImage'):
                start = text.index('\n' + symbol + '(', text.index('static void\nviaResetVideo('))
                end = text.index('\n}\n', start)
                body = text[start:end]
                body = body.replace('    return Success;',
                    '    return viaNativeVideoReady(pVia) ? Success : BadAlloc;')
                text = text[:start] + body + text[end:]
            assert 'viaVidEng' not in text
        if name == 'via_xv_overlay.c':
            text = text.replace('if (!viaNativeScreenReady(pScrn)) return BadAlloc;',
                'if (!viaNativeVideoReady(pVia)) return BadAlloc;')
            # Full original file authenticated above. Replace only transport
            # helpers; offsets/predicates and the chipset algorithms remain.
            start = text.index('static void\nviaWaitVideoCommandFire(')
            end = text.index('/*\n * HW Difference Flag', start)
            text = text[:start] + '#include "via_overlay.h"\n\n' + text[end:]
            text = text.replace('#define IN_VIDEO_DISPLAY (*((unsigned long volatile *)(pVia->MapBase + V_FLAGS)) & VBI_STATUS)\n', '')
            text = text.replace('    ResetVidRegBuffer(pVia);', '    if (!ResetVidRegBuffer(pVia)) return FALSE;', 1)
            # Hide has a void signature; it must leave status/backing intact
            # on failure, including a completed disable with a failed drain.
            hide = text.index('void\nViaOverlayHide(')
            text = text[:hide] + text[hide:].replace('    ResetVidRegBuffer(pVia);', '    if (!ResetVidRegBuffer(pVia)) return;')
            text = text[:hide] + text[hide:].replace('    FlushVidRegBuffer(pVia);',
                '    if (!FlushVidRegBuffer(pVia) || !viaWaitVideoStopped(pVia, videoFlag)) return;')
            before, after = text[:hide], text[hide:]
            before = before.replace('FlushVidRegBuffer(pVia);', 'if (!FlushVidRegBuffer(pVia)) return FALSE;')
            before = before.replace('viaWaitHQVDone(pVia);', 'if (!viaWaitHQVDone(pVia)) return FALSE;')
            before = before.replace('viaWaitHQVFlip(pVia);', 'if (!viaWaitHQVFlip(pVia)) return FALSE;')
            before = before.replace('viaWaitVBI(pVia);', 'if (!viaWaitVBI(pVia)) return FALSE;')
            before = before.replace('                    viaWaitHQVFlipClear(pVia,', '                    if (!viaWaitHQVFlipClear(pVia,')
            before = before.replace('HQV_FLIP_STATUS) & ~HQV_ENABLE);', 'HQV_FLIP_STATUS) & ~HQV_ENABLE)) return FALSE;')
            start = before.index('                CARD32 volatile *HQVCtrl =')
            end = before.index('                VIASETREG(HQV_CONTROL + proReg, hqvCtl & ~HQV_SW_FLIP);', start)
            before = before[:start] + '''                if (!viaNativeVideoWait(pVia, HQV_CONTROL + proReg,
                        HQV_IDLE, HQV_IDLE, 0, 50000, TRUE)) return FALSE;

''' + before[end:]
            start = before.index('                    for (i = 0; (i < 50) && !(*HQVCtrl & HQV_FLIP_STATUS);')
            end = before.index('                } else {', start)
            before = before[:start] + '''                    if (!viaNativeVideoWait(pVia, HQV_CONTROL + proReg,
                            HQV_FLIP_STATUS, HQV_FLIP_STATUS,
                            HQV_SW_FLIP | HQV_FLIP_STATUS, 50, TRUE)) return FALSE;
''' + before[end:]
            before = before.replace('*HQVCtrl', 'VIAGETREG(HQV_CONTROL + proReg)')
            before = before.replace('    pVia->swov.SWVideo_ON = TRUE;',
                '    if (!viaNativeVideoReady(pVia)) return FALSE;\n    pVia->swov.SWVideo_ON = TRUE;')
            text = before + after
        out = HERE / 'gen' / name
        if '--check' in sys.argv:
            if not out.is_file() or out.read_bytes() != text.encode('utf-8'):
                raise SystemExit('stale compilation view: ' + name)
        else:
            out.parent.mkdir(exist_ok=True)
            out.write_text(text)
    sync = generate_xvmc_sync(TREE)
    out = HERE / 'gen/via_xvmc_sync.h'
    if '--check' in sys.argv:
        if not out.is_file() or out.read_bytes() != sync.encode('utf-8'):
            raise SystemExit('stale compilation view: via_xvmc_sync.h')
    else:
        out.write_text(sync)
    for name, packet_view in packet_views.items():
        out = HERE / 'gen' / name
        if '--check' in sys.argv:
            if not out.is_file() or out.read_bytes() != packet_view.encode('utf-8'):
                raise SystemExit('stale compilation view: ' + name)
        else:
            out.write_text(packet_view)
    print('OpenChrome 0.6.0: upstream integrity and compilation views verified')
if __name__ == '__main__':
    main()
