/* Original unit plus native partial-initialization unwind.
 * SPDX-License-Identifier: MIT */
#include "config.h"
#include "nv_include.h"
static void native_device_del(struct nouveau_device **);
void nouveau_ddx_kms_dispose(ScrnInfoPtr);
/* NVFreeScreen also runs on every PreInit failure. Intercept its device
 * destructor to release the client/DRM utility records it otherwise omits.
 * Probe's temporary device has no matching screen and passes through. */
#define nouveau_device_del native_device_del
/* NVOpenDRMMaster's DRIOpenDRMMaster/DRIMasterFD: the server's KMS master
 * (xddx/drm.c xddx_kms_open_master), which is the 1.7.7 DRI1 module's
 * without the lock SAREA that this kernel's DRM layer has no legacy map
 * for (CONFIG_DRM_LEGACY off). PATCHES.md N-DRIMASTER. */
#define DRIOpenDRMMaster xddx_kms_open_master
#define DRIMasterFD xddx_kms_master_fd
#include "../src/nv_driver.c"
#undef DRIMasterFD
#undef DRIOpenDRMMaster
#undef nouveau_device_del
static void native_device_del(struct nouveau_device **device)
{
    if (device && *device && xddx_current)
        for (unsigned i = 0; i < XDDX_MAX_SCREENS; i++) {
            ScrnInfoPtr s = xddx_current->screens[i].scrn;
            NVPtr n = s ? NVPTR(s) : NULL;
            if (n && n->dev == *device) {
                nouveau_ddx_kms_dispose(s);
                nouveau_client_del(&n->client); n->client = NULL;
                drmFreeVersion(n->pLibDRMVersion); n->pLibDRMVersion = NULL;
                xddx_current->screens[i].drm_master_fd = 0;
                break;
            }
        }
    nouveau_device_del(device);
}
void nouveau_ddx_generation_cleanup(ScrnInfoPtr scrn, Bool failed)
{
    if (!failed) return; /* normal NVCloseScreen already ran */
    NVPtr n = NVPTR(scrn);
    if (!n) return;
    ScreenPtr screen = scrn->pScreen;
    if (n->CloseScreen && screen->CloseScreen == NVCloseScreen) {
        NVCloseScreen(scrn->scrnIndex, screen);
        return;
    }
    /* Failure before the CloseScreen wrapper was installed. The native
     * owner proved idle before entering here. Delete partially built
     * acceleration objects even if upstream selected NoAccel on failure. */
    nouveau_dri2_fini(screen);
    Bool noaccel = n->NoAccel; n->NoAccel = FALSE;
    NVAccelFree(scrn); n->NoAccel = noaccel;
    NVTakedownVideo(scrn);
    NVTakedownDma(scrn);
    NVUnmapMem(scrn);
    if (n->EXADriverPtr) {
        exaDriverFini(screen); free(n->EXADriverPtr); n->EXADriverPtr = NULL;
    }
    DeleteCallback(&FlushCallback, NVFlushCallback, scrn);
    free(n->ShadowPtr); n->ShadowPtr = NULL;
    free(n->overlayAdaptor); n->overlayAdaptor = NULL;
    free(n->blitAdaptor); n->blitAdaptor = NULL;
    free(n->textureAdaptor[0]); n->textureAdaptor[0] = NULL;
    free(n->textureAdaptor[1]); n->textureAdaptor[1] = NULL;
    scrn->vtSema = FALSE;
}
