/* X.Org 1.7.7 DRI1 on the single native server. The platform lends its
 * existing primary file, context and SAREA; it grants no user MMIO map.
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
/* A native read must not allocate a private while checking an absent screen.
 * The upstream accessor assumes its key has already been registered. */
#define dixLookupPrivate xddx_lookup_private

static Bool noXFree86DRIExtension;
static void dri_native_fault(const char *reason)
{
    if (!xddx_current) return;
    if (!xddx_current->fault) xddx_current->fault = reason;
    if (xddx_current->current && !strncmp(reason,"dri1_close_",11) &&
        strcmp(reason,"dri1_close_authority")) xddx_current->current->dri1_quarantined=true;
}
int xddx_dri1_available(void)
{
    const struct xddx_services *s=xddx_current ? xddx_current->sv : NULL;
    return s && s->now_us && s->dri1_authorize && !s->dri1_authorize(s->ctx) && xddx_drm_available();
}
static Bool dri_native_authorized(ScreenPtr screen)
{
    return xddx_dri1_available() && screen && screen->myNum >= 0 &&
        screen->myNum < (int)XDDX_MAX_SCREENS &&
        screen == &xddx_current->screens[screen->myNum].screen;
}
static Bool xf86VGAarbiterAllowDRI(ScreenPtr screen)
{ return dri_native_authorized(screen); }
/* Direct kernel renderer context swaps are synchronous; Linux SIGIO is not
 * a native screen capability. Other swap personalities must fail init. */
int drmInstallSIGIOHandler(int fd, void (*callback)(int, void *, void *))
{ (void)fd; (void)callback; return 0; }
int drmRemoveSIGIOHandler(int fd) { (void)fd; return 0; }
static WindowPtr WindowTable[MAXSCREENS];
#define DRIScreenInit dri_screen_init_core
#define DRIOpenDRMMaster dri_open_master_core
#define DRIMasterFD dri_master_fd_core
#include "gen/dri_native.c.inc"
#undef DRIScreenInit
#undef DRIOpenDRMMaster
#undef DRIMasterFD

int xddx_dri1_resume(struct xddx *server)
{
    if (!server || server!=xddx_current) return -22;
    if (!server->current) return 0;
    /* A client request must wait before attempting the server lock. Retrying
     * that lock against a parked device would turn suspension into a timeout
     * and poison the retained screen. The owner returns through xddx_enter. */
    if (server->current->dri1_vt_retained && !server->recovering) return -11;
    ScreenPtr screen=&server->current->screen;
    DRIScreenPrivPtr dri=DRI_SCREEN_PRIV(screen);
    if (!dri) return 0;
    if (!dri_native_authorized(screen) || server->fault) return -5;
    if (!*dri->pLockRefCount) DRIDoWakeupHandler(screen->myNum,NULL,0,NULL);
    return server->fault ? -5 : 0;
}
int xddx_dri1_pause(struct xddx *server)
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
int xddx_dri1_recover_lock(struct xddx *server)
{
    if (!server || server!=xddx_current || !server->current) return -22;
    ScreenPtr screen=&server->current->screen;
    DRIScreenPrivPtr dri=DRI_SCREEN_PRIV(screen);
    if (!dri) return 0;
    if (!dri_native_authorized(screen) || !dri->pLockRefCount || *dri->pLockRefCount<0 || *dri->pLockRefCount>2) return -5;
    const char *fault=server->fault;
    server->fault=NULL;
    int before=*dri->pLockRefCount;
    if (!*dri->pLockRefCount) DRILock(screen,0);
    bool held=!server->fault && *dri->pLockRefCount &&
        (drm_context_t)*dri->pLockingContext==dri->myContext &&
        (__atomic_load_n(&dri->pLSAREA->lock.lock,__ATOMIC_ACQUIRE)&~_DRM_LOCK_CONT)==(_DRM_LOCK_HELD|dri->myContext);
    if (!held) {
        /* Original void DRILock increments even when the bounded native
         * ioctl refused. No hardware step or fault latch on this refusal. */
        *dri->pLockRefCount=before;
    }
    server->fault=fault;
    return held ? 0 : -16;
}
int xddx_dri1_recover_unlock_ready(struct xddx *server)
{
    if (!server || server!=xddx_current || !server->current) return -22;
    ScreenPtr screen=&server->current->screen;
    DRIScreenPrivPtr dri=DRI_SCREEN_PRIV(screen);
    if (!dri) return 0;
    if (!dri->pLockRefCount || *dri->pLockRefCount<1 || *dri->pLockRefCount>2) return -5;
    if (!dri->pLockingContext || (drm_context_t)*dri->pLockingContext!=dri->myContext || !dri->pLSAREA ||
        (__atomic_load_n(&dri->pLSAREA->lock.lock,__ATOMIC_ACQUIRE)&~_DRM_LOCK_CONT)!=(_DRM_LOCK_HELD|dri->myContext)) return -5;
    return 0;
}
int xddx_dri1_recover_unlock(struct xddx *server)
{
    int e=xddx_dri1_recover_unlock_ready(server);
    if (e) return e;
    ScreenPtr screen=&server->current->screen;
    DRIScreenPrivPtr dri=DRI_SCREEN_PRIV(screen);
    if (!dri) return 0;
    /* Match LeaveVT's retained lock and its native request's wakeup. No
     * client may CAS the lock between prepare and the final certificate. */
    DRIUnlock(screen);
    if (*dri->pLockRefCount) DRIDoBlockHandler(screen->myNum,NULL,NULL,NULL);
    return *dri->pLockRefCount ? -5 : 0;
}
void xddx_dri1_recover_abort_unlock(struct xddx *server)
{
    if (!server || server!=xddx_current || !server->current) return;
    ScreenPtr screen=&server->current->screen;
    DRIScreenPrivPtr dri=DRI_SCREEN_PRIV(screen);
    if (!dri || !dri->pLockRefCount || !dri->pLockingContext || !dri->pLSAREA) return;
    if ((drm_context_t)*dri->pLockingContext!=dri->myContext ||
        (__atomic_load_n(&dri->pLSAREA->lock.lock,__ATOMIC_ACQUIRE)&~_DRM_LOCK_CONT)!=(_DRM_LOCK_HELD|dri->myContext)) return;
    /* A failed preflight may itself be a bad reference count. Admission is
     * now closed and the screen failed: discard its native nesting, then
     * release only the verified server holder through original DRIUnlock. */
    *dri->pLockRefCount=1;
    DRIUnlock(screen);
}

Bool DRIOpenDRMMaster(ScrnInfoPtr scrn, unsigned long size, const char *bus, const char *name)
{
    return xddx_dri1_available() ? dri_open_master_core(scrn,size,bus,name) :
        xddx_drm_master_open(scrn,size,bus,name);
}
int DRIMasterFD(ScrnInfoPtr scrn)
{ return xddx_dri1_available() && DRI_ENT_PRIV(scrn) ? dri_master_fd_core(scrn) : xddx_drm_master_fd(scrn); }
int xddx_dri1_busy(void)
{
    if (!xddx_current) return 0;
    for (unsigned i=0;i<XDDX_MAX_SCREENS;i++) {
        struct xddx_screen *s=&xddx_current->screens[i];
        if (s->used && s->dri1_live) return 1;
    }
    return 0;
}

Bool DRIScreenInit(ScreenPtr screen, DRIInfoPtr info, int *fd)
{
    if (!dri_native_authorized(screen) || !info || !fd || !info->busIdString ||
        !info->drmDriverName || info->SAREASize != SAREA_MAX ||
        info->contextSize < 0 || info->contextSize > (long)(INT_MAX - sizeof(DRIContextPrivRec)) ||
        info->maxDrawableTableEntry <= 0 || info->maxDrawableTableEntry > SAREA_MAX_DRAWABLES ||
        info->allocSarea || info->keepFDOpen || xddx_current->screens[screen->myNum].dri1_live) return FALSE;
    xddx_current->screens[screen->myNum].dri1_live=true;
    Bool ok = dri_screen_init_core(screen, info, fd);
    if (!ok && DRI_SCREEN_PRIV(screen)) DRICloseScreen(screen);
    xddx_current->screens[screen->myNum].dri1_live=DRI_SCREEN_PRIV(screen)!=NULL;
    return ok;
}
void xddx_dri1_reset(void)
{
    if (xddx_dri1_busy()) return;
    DRIEntPrivIndex=-1;
    DRIGeneration=0;
    DRIDrawableValidationStamp=0;
    DRIDrawablePrivResType=DRIContextPrivResType=RT_NONE;
    memset(WindowTable,0,sizeof(WindowTable));
}
int *xddx_errno_location(void)
{
    static int unbound_errno;
    return xddx_current ? &xddx_current->libc_errno : &unbound_errno;
}
