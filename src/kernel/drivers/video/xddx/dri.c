/* Pinned DRI1 record helpers and the entry points of a server without a DRI1
 * screen; the full screen/GLX provider is absent.
 * SPDX-License-Identifier: MIT */
#define __CIUKIOS__ 1
#include "xddx_dri.h"
#include <stdio.h>
#include "gen/dri.c.inc"

/* This refusal precedes all Radeon DRM/GART/CP work. No fd, screen hook,
 * SAREA, GLX visual or ownership is published. Do not advertise a full DRI
 * module merely because its version/record utilities are present. */
Bool DRIScreenInit(ScreenPtr screen, DRIInfoPtr info, int *fd)
{
    (void)screen; (void)info; (void)fd;
    return FALSE;
}

/* The DRI1 module's other entry points with no DRI1 screen private
 * (f7-family-radeon-r300.md 21.21). DRIScreenInit above never reaches the
 * pinned dixSetPrivate(DRIScreenPrivKey) (xorg-server 1.7.7
 * hw/xfree86/dri/dri.c 362-366), so DRI_SCREEN_PRIV is NULL on every screen
 * and these are the branches upstream takes for a NULL private. A KMS
 * screen never initializes DRI1 (xf86-video-ati 6.14.6 radeon_kms.c
 * 660-679, 941-943): Linux resolves these names from the loaded DRI module
 * without creating a DRI1 screen for it. No DRM, SAREA, lock or GLX is
 * reached; xf86LoaderCheckSymbol keeps reporting GLX absent. */
static void dri1_screen_absent(void)
{
    if (xddx_current && !xddx_current->fault) xddx_current->fault = "dri1_screen_absent";
}
drm_context_t DRIGetContext(ScreenPtr pScreen)       /* dri.c 2246-2253: !pDRIPriv -> 0 */
{
    (void)pScreen;
    return 0;
}
void *DRIGetSAREAPrivate(ScreenPtr pScreen)          /* dri.c 2237-2244: !pDRIPriv -> 0 */
{
    (void)pScreen;
    return NULL;
}
void DRILock(ScreenPtr pScreen, int flags)           /* dri.c 2191-2197: !pDRIPriv returns */
{
    (void)pScreen; (void)flags;
}
void DRIUnlock(ScreenPtr pScreen)                    /* dri.c 2212-2218: !pDRIPriv returns */
{
    (void)pScreen;
}
void DRICloseScreen(ScreenPtr pScreen)               /* dri.c 640-763: body inside if (pDRIPriv) */
{
    (void)pScreen;
}
/* Upstream dereferences the private unchecked (dri.c 597-598, 1569); it is
 * reached only after a successful DRIScreenInit. Without one this is a
 * driver error: latch a bounded server fault, write no output, never panic. */
Bool DRIFinishScreenInit(ScreenPtr pScreen)
{
    (void)pScreen;
    dri1_screen_absent();
    return FALSE;
}
Bool DRIGetDeviceInfo(ScreenPtr pScreen, drm_handle_t *hFrameBuffer, int *fbOrigin, int *fbSize,
                      int *fbStride, int *devPrivateSize, void **pDevPrivate)
{
    (void)pScreen; (void)hFrameBuffer; (void)fbOrigin; (void)fbSize;
    (void)fbStride; (void)devPrivateSize; (void)pDevPrivate;
    dri1_screen_absent();
    return FALSE;
}
/* xorg-server 1.7.7 glx/glxscreens.c 228-233: "We keep this stub around for
 * the DDX drivers that still call it." Visuals come from the GLX provider,
 * which is absent here, so the DDX's RADEONDRIGetVersion still stops at
 * xf86LoaderCheckSymbol("GlxSetVisualConfigs") (radeon_dri.c 1348). */
void GlxSetVisualConfigs(int nconfigs, __GLXvisualConfig *configs, void **privates)
{
    (void)nconfigs; (void)configs; (void)privates;
}

/* Native DRM providers must set this private errno slot for libdrm-style
 * failures. Host fixtures use their system errno; no TLS/global libc symbol
 * is interposed in the kernel. Calls are serialized by the display lease. */
int *xddx_errno_location(void)
{
    static int unbound_errno;
    return xddx_current ? &xddx_current->libc_errno : &unbound_errno;
}
