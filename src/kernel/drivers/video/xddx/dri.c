/* The X server's DRI1 screen: xorg-server 1.7.7 hw/xfree86/dri/dri.c compiled
 * whole (gen/dri.c.inc; generate.py, PATCHES.md L2), with the platform
 * answers below. fx-intelops round 5 replaced the refusing DRIScreenInit
 * and the NULL-private entry points that stood here (round 4 and earlier):
 * the module's own definitions now serve every screen.
 * fx-vialand: this is also the single DRI1 module of the VIA UniChrome
 * port (fx-chromeops/fx-chromefin DRI-N1, formerly a second view,
 * gen/dri_native.c.inc), whose header follows. */
/* X.Org 1.7.7 DRI1 on the single native server. The platform lends its
 * existing primary file, context and SAREA; it grants no user MMIO map.
 * (services->dri1_authorize, "lent" below.) The DRI-N1 adaptations are
 * patches L13-L26 of the one view, applied to lent screens where they
 * change behaviour.
 * SPDX-License-Identifier: MIT */
#define __CIUKIOS__ 1
#include "xddx_dri.h"
#include "xddx_drm.h"
#include "xddx_objects.h"
#include "xddx_legacy.h"
#include "xddx_protocol.h"
#include "resource.h"
#include "xf86Crtc.h"
#include "dristruct.h"
#include <stdarg.h>
#include <stdint.h>
#include <limits.h>
#include <unistd.h>
#include <sys/time.h>
#include <errno.h>
#include <string.h>
#include <stdio.h>
/* A native read must not allocate a private while checking an absent screen.
 * The upstream accessor assumes its key has already been registered. */
/* (fx-chromefin; native_privates.c xddx_lookup_private.) */
pointer xddx_lookup_private(PrivateRec **, const DevPrivateKey);
#define dixLookupPrivate xddx_lookup_private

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
/* fx-vialand: a lent screen's authority is DRIScreenInit's own first
 * check, L13. */
Bool xf86VGAarbiterAllowDRI(ScreenPtr pScreen)
{
    (void)pScreen;
    return TRUE;
}

/* xf86InstallSIGIOHandler/xf86RemoveSIGIOHandler: hw/xfree86/os-support/
 * shared/sigio.c 1.7.7, the Linux server's (events.c, fx-intelops round 6;
 * round 5 used sigiostubs.c's answer, which refused every DRI_SERVER_SWAP
 * screen: "[drm] failed to setup DRM signal handler"). */
/* fx-vialand: a lent screen is DRI_KERNEL_SWAP (L13): direct kernel
 * renderer context swaps are synchronous and install no SIGIO handler. */

/* The lent master (fx-chromeops): the platform lends its existing primary
 * file, context and SAREA through services->dri1_authorize. Every other
 * DRI1 screen (Intel i810, the gated Radeon UMS path) is the X server's
 * own master, as in xorg-server 1.7.7. */
static Bool dri_lent(void)
{
    return xddx_current && xddx_current->sv && xddx_current->sv->dri1_authorize;
}
static void dri_native_fault(const char *reason)
{
    if (!xddx_current) return;
    if (!xddx_current->fault) xddx_current->fault = reason;
    if (xddx_current->current && !strncmp(reason,"dri1_close_",11) &&
        strcmp(reason,"dri1_close_authority")) xddx_current->current->dri1_quarantined=true;
}
/* The DRM provider (xddx/drm.c, linked into every server build). The
 * reference is weak, as xserver.c's to this unit: the record fixtures that
 * compile this unit with their own libdrm answers and no drm.c
 * (xddx_dri_allocation_test.c, xddx_dri_composition_test.c) have no
 * provider, so no lent master and no DRM-backed screen (fx-vialand). */
extern int xddx_drm_available(void) __attribute__((weak));
static int dri_drm_provider(void)
{
    return xddx_drm_available && xddx_drm_available();
}
int xddx_dri1_available(void)
{
    const struct xddx_services *s=xddx_current ? xddx_current->sv : NULL;
    return s && s->now_us && s->dri1_authorize && !s->dri1_authorize(s->ctx) && dri_drm_provider();
}
/* A screen index the server's tables hold; on a lent master also the
 * platform's current authority over this server's own screen record. */
static Bool dri_native_authorized(ScreenPtr screen)
{
    if (!screen || screen->myNum < 0 || screen->myNum >= (int)XDDX_MAX_SCREENS) return FALSE;
    if (!dri_lent()) return TRUE;
    return xddx_dri1_available() && screen == &xddx_current->screens[screen->myNum].screen;
}

/* xorg-server 1.7.7 is not -Wsign-compare clean, and dri.c carries a
 * drawable's XID as resource data (a pointer, 1280/1351/1367: widened and
 * narrowed back, the same value); the native fixtures' -Werror is kept for
 * this file's own definitions below (monitor.c does the same for its
 * pinned views). */
/* fx-vialand: L18 casts those through uintptr_t. */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wint-to-void-pointer-cast"
#pragma GCC diagnostic ignored "-Wvoid-pointer-to-int-cast"
#define DRIScreenInit dri_screen_init_core
#include "gen/dri.c.inc"
#undef DRIScreenInit
#pragma GCC diagnostic pop

/* DRIScreenInit's native preconditions (fx-chromeops DRI-N1): the lock
 * SAREA the master maps, a bounded context record and drawable table, no
 * second SAREA and no kept-open master, one live DRI1 screen per record. A
 * failed initialization closes what it left (upstream leaves the private
 * for a CloseScreen the DDX may not run after DRIDestroyInfoRec; L27 clears
 * the server context its failure paths already destroyed). The X
 * server's own master needs the dri module loaded with a DRM provider
 * (xddx_dri_module_load); a lent one the platform's authority. */
Bool DRIScreenInit(ScreenPtr screen, DRIInfoPtr info, int *fd)
{
    if (!xddx_current || !dri_native_authorized(screen) || !info || !fd || !info->busIdString ||
        !info->drmDriverName || info->SAREASize != SAREA_MAX ||
        info->contextSize < 0 || info->contextSize > (long)(INT_MAX - sizeof(DRIContextPrivRec)) ||
        info->maxDrawableTableEntry <= 0 || info->maxDrawableTableEntry > SAREA_MAX_DRAWABLES ||
        info->allocSarea || info->keepFDOpen || xddx_current->screens[screen->myNum].dri1_live) return FALSE;
    if (!dri_lent() && !(xddx_current->dri_module_loaded && dri_drm_provider())) return FALSE;
    xddx_current->screens[screen->myNum].dri1_live=true;
    Bool ok = dri_screen_init_core(screen, info, fd);
    if (!ok && DRI_SCREEN_PRIV(screen)) DRICloseScreen(screen);
    xddx_current->screens[screen->myNum].dri1_live=DRI_SCREEN_PRIV(screen)!=NULL;
    return ok;
}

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
/* fx-vialand: a lent screen's owner brackets its requests itself
 * (xddx_dri1_lent_resume/pause below). */
/* The screen's DRI record without allocating: DRI_SCREEN_PRIV's
 * dixLookupPrivate creates a missing private table, and the boundary runs
 * around every request, including the close that freed the screen's
 * privates (native_privates.c xddx_lookup_private). */
static DRIScreenPrivPtr dri_record(ScreenPtr s)
{
    return s ? (DRIScreenPrivPtr)xddx_lookup_private(&s->devPrivates, DRIScreenPrivKey) : NULL;
}
static Bool dri_live(ScreenPtr s)
{
    DRIScreenPrivPtr d = dri_record(s);
    if (dri_lent()) return FALSE;   /* fx-vialand: the owner brackets a lent screen */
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

/* The lent screen's request bracket (fx-chromeops): the owner's native
 * request runs between the screen's DRIDoWakeupHandler and
 * DRIDoBlockHandler, the pass the X server's select loop makes. */
/* fx-vialand: named xddx_dri1_lent_resume/pause, formerly
 * xddx_dri1_resume/pause. The kernel's xddx/dri1.c (dri1.h, CKM_EXPORT) also
 * defines xddx_dri1_resume(struct xddx_dri1 *, uint32_t) for the Savage
 * owner; build_kernel.py keeps a kernel object's global and localizes the
 * server's copy of the same name, so UNICHROM.CKM's import bound to the
 * Savage function. */
int xddx_dri1_lent_resume(struct xddx *server)
{
    if (!server || server!=xddx_current) return -22;
    if (!server->current) return 0;
    ScreenPtr screen=&server->current->screen;
    DRIScreenPrivPtr dri=DRI_SCREEN_PRIV(screen);
    if (!dri) return 0;
    if (!dri_native_authorized(screen) || server->fault) return -5;
    if (!*dri->pLockRefCount) DRIDoWakeupHandler(screen->myNum,NULL,0,NULL);
    return server->fault ? -5 : 0;
}
int xddx_dri1_lent_pause(struct xddx *server)
{
    if (!server || server!=xddx_current) return -22;
    if (!server->current) return 0;
    ScreenPtr screen=&server->current->screen;
    DRIScreenPrivPtr dri=DRI_SCREEN_PRIV(screen);
    if (!dri) return 0;
    if (!dri_native_authorized(screen) || server->fault) return -5;
    /* LeaveVT deliberately retains the server lock until EnterVT restores
     * the screen. A native request return must not undo that exclusion. */
    if (server->current->scrn->vtSema && *dri->pLockRefCount)
        DRIDoBlockHandler(screen->myNum,NULL,NULL,NULL);
    return server->fault ? -5 : 0;
}
int xddx_dri1_busy(void)
{
    if (!xddx_current) return 0;
    for (unsigned i=0;i<XDDX_MAX_SCREENS;i++) {
        struct xddx_screen *s=&xddx_current->screens[i];
        if (s->used && s->dri1_live) return 1;
    }
    return 0;
}
/* X.Org 1.7.7 hw/xfree86/dri/xf86dri.c XFree86DRIExtensionInit calls
 * DRIExtensionInit once per server generation, before any XF86DRI request.
 * The in-kernel XF86DRI client (OpenChrome XvMC) makes that call on first
 * use; the xf86dri.c request handlers themselves are not imported. */
/* fx-vialand: unless the loaded dri module's XFree86-DRI extension already
 * made it this generation (dri_ext.c, xddx_init_extensions); the resource
 * types then exist and are kept. */
static Bool dri_extension_live;
Bool xddx_dri1_extension_init(void)
{
    if (!dri_extension_live) {
        dri_extension_live = (DRIContextPrivResType != RT_NONE && DRIDrawablePrivResType != RT_NONE) ||
            DRIExtensionInit();
        /* The native owner brackets requests with resume/pause; it does
         * not use the X server select loop's additional unlock/lock pass. */
        /* (L26 registers none on a lent master; nothing to remove then.) */
        if (dri_extension_live)
            RemoveBlockAndWakeupHandlers(DRIBlockHandler, DRIWakeupHandler, NULL);
    }
    return dri_extension_live && DRIContextPrivResType != RT_NONE;
}
/* TRUE while an XF86DRI context resource of this name is still listed
 * (DRIDestroyContext's free was refused inside a pre-unlink guard). */
Bool xddx_dri1_context_listed(XID id)
{ return DRIContextPrivResType != RT_NONE && LookupIDByType(id, DRIContextPrivResType) != NULL; }
/* The module's process statics end with the server run (xserver.c
 * xddx_reset_server), as an exiting X server's do: the next run allocates
 * its entity private index and resource types again. WindowTable is the
 * server's (xserver.c: every root NULL). */
void xddx_dri1_reset(void)
{
    if (xddx_dri1_busy()) return;
    dri_extension_live=FALSE;
    DRIEntPrivIndex=-1;
    DRIGeneration=0;
    DRIDrawableValidationStamp=0;
    DRIDrawablePrivResType=DRIContextPrivResType=RT_NONE;
}

/* Native DRM providers must set this private errno slot for libdrm-style
 * failures. Host fixtures use their system errno; no TLS/global libc symbol
 * is interposed in the kernel. Calls are serialized by the display lease. */
int *xddx_errno_location(void)
{
    static int unbound_errno;
    return xddx_current ? &xddx_current->libc_errno : &unbound_errno;
}
