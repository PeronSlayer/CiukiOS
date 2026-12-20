/* The X server's DRI1 screen: xorg-server 1.7.7 hw/xfree86/dri/dri.c compiled
 * whole (gen/dri.c.inc; generate.py, PATCHES.md L2), with the platform
 * answers below. fx-intelops round 5 replaced the refusing DRIScreenInit
 * and the NULL-private entry points that stood here (round 4 and earlier):
 * the module's own definitions now serve every screen.
 * SPDX-License-Identifier: MIT */
#define __CIUKIOS__ 1
#include "xddx_dri.h"
#include <stdio.h>
/* xorg-server 1.7.7 is not -Wsign-compare clean, and dri.c carries a
 * drawable's XID as resource data (a pointer, 1280/1351/1367: widened and
 * narrowed back, the same value); the native fixtures' -Werror is kept for
 * this file's own definitions below (monitor.c does the same for its
 * pinned views). */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wint-to-void-pointer-cast"
#pragma GCC diagnostic ignored "-Wvoid-pointer-to-int-cast"
#include "gen/dri.c.inc"
#pragma GCC diagnostic pop

/* os/utils.c 1.7.7 line 173: the -nodri switch's flag (globals.h 101). The
 * server takes no command line; DRI is enabled, as an Xorg server started
 * without -extension XFree86-DRI. drimodule.c's ExtensionModule points at it. */
Bool noXFree86DRIExtension = FALSE;

/* hw/xfree86/common/xf86Config.c 1.7.7 configDRI 2238-2248 without a DRI
 * section (drip NULL): no device group, mode 0, no buffer list; dri.c's
 * dri_drm_get_perms hands these to libdrm's drmOpen through
 * DRIDRMServerInfo. The server reads no xorg.conf. */
confDRIRec xf86ConfigDRI = {.group = -1, .mode = 0, .bufs_count = 0, .bufs = NULL};

/* hw/xfree86/common/xf86VGAarbiter.c 1.7.7 1105-1113: the build without
 * libpciaccess's VGA arbiter (no HAVE_PCI_DEVICE_VGAARB_INIT). CiukiOS's
 * display core grants one display owner the legacy VGA decode, so no
 * second decoder can contend for it while a DRI screen runs. */
Bool xf86VGAarbiterAllowDRI(ScreenPtr pScreen)
{
    (void)pScreen;
    return TRUE;
}

/* xf86InstallSIGIOHandler/xf86RemoveSIGIOHandler: hw/xfree86/os-support/
 * shared/sigio.c 1.7.7, the Linux server's (events.c, fx-intelops round 6;
 * round 5 used sigiostubs.c's answer, which refused every DRI_SERVER_SWAP
 * screen: "[drm] failed to setup DRM signal handler"). */

/* The native server's request boundary (fx-intelops round 6). xorg-server
 * 1.7.7 os/WaitFor.c WaitForSomething runs the BlockHandler pass before the
 * server waits and the WakeupHandler pass after it; the DRI module's pair
 * gives the DRM lock to direct-rendering clients only while the server
 * waits (DRIDoBlockHandler: SwapContext out, DRIUnlock; DRIDoWakeupHandler:
 * DRILock, SwapContext in; dri.c 1651-1691), and the DDX draws only between
 * them (i810: I810Sync is a no-op unless LockHeld, i810_accel.c 158-163;
 * I810DRISwapContext sets LockHeld and refreshes the ring after client DMA,
 * i810_dri.c 985-1009). The native server waits between native requests,
 * so a port entry runs the DRI module's wakeup first and its block after;
 * the first block after DRIScreenInit releases the lock that DRIScreenInit
 * took (dri.c 525-526), as the first WaitForSomething does. Only screens
 * whose DRIFinishScreenInit completed (pDRIPriv->wrapped) take part: after
 * a failed DRIScreenInit the private stays while the DDX has freed its
 * DRIInfoRec (I810DRIScreenInit: DRIDestroyInfoRec). */
/* The screen's DRI record without allocating: DRI_SCREEN_PRIV's
 * dixLookupPrivate creates a missing private table, and the boundary runs
 * around every request, including the close that freed the screen's
 * privates (native_privates.c xddx_lookup_private). */
pointer xddx_lookup_private(PrivateRec **, const DevPrivateKey);
static DRIScreenPrivPtr dri_record(ScreenPtr s)
{
    return s ? (DRIScreenPrivPtr)xddx_lookup_private(&s->devPrivates, DRIScreenPrivKey) : NULL;
}
static Bool dri_live(ScreenPtr s)
{
    DRIScreenPrivPtr d = dri_record(s);
    return d && d->wrapped && d->pLockRefCount && d->pLSAREA;
}
static Bool dri_any(void)
{
    for (int i = 0; i < screenInfo.numScreens && i < MAXSCREENS; i++)
        if (dri_live(screenInfo.screens[i])) return TRUE;
    return FALSE;
}
int xddx_request_begin(struct xddx *p)
{
    if (!p || p != xddx_current) return 0;
    if (p->dri_requests++ || !dri_any()) return 0;
    /* DRILock waits as drmGetLock does but ignores its result, and the
     * module bounds a contended wait (i810-drm-complete.md section 8): the
     * server takes the lock first and draws only when the lock word names
     * its context. */
    Bool held = TRUE;
    for (int i = 0; i < screenInfo.numScreens && i < MAXSCREENS; i++) {
        ScreenPtr s = screenInfo.screens[i];
        if (!dri_live(s)) continue;
        DRIScreenPrivPtr d = dri_record(s);
        DRILock(s, 0);
        unsigned word = d->pLSAREA->lock.lock;
        if (!(word & DRM_LOCK_HELD) || (word & ~(DRM_LOCK_HELD | DRM_LOCK_CONT)) != (unsigned)d->myContext) held = FALSE;
    }
    if (held) DRIWakeupHandler(NULL, 0, NULL);
    for (int i = 0; i < screenInfo.numScreens && i < MAXSCREENS; i++)
        if (dri_live(screenInfo.screens[i])) DRIUnlock(screenInfo.screens[i]);
    if (held) return 0;
    p->dri_requests--;
    return -EBUSY;
}
void xddx_request_end(struct xddx *p)
{
    if (!p || p != xddx_current || !p->dri_requests || --p->dri_requests) return;
    if (dri_any()) DRIBlockHandler(NULL, NULL, NULL);
}

/* Native DRM providers must set this private errno slot for libdrm-style
 * failures. Host fixtures use their system errno; no TLS/global libc symbol
 * is interposed in the kernel. Calls are serialized by the display lease. */
int *xddx_errno_location(void)
{
    static int unbound_errno;
    return xddx_current ? &xddx_current->libc_errno : &unbound_errno;
}
