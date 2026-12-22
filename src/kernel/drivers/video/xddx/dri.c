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
    if (!strcmp(reason,"dri1_lock_failed") &&
        (xddx_current->libc_errno==11 || xddx_current->libc_errno==16 || xddx_current->libc_errno==4)) {
        xddx_current->dri1_lock_busy=true;return;
    }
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
/* fx-chromerec Part 7 (review r4 finding 1): the lock holder's identity.
 * Linux v6.1.100 drm_legacy_unlock is DRM_AUTH only: releasing the lock this
 * server holds needs its own screen and primary file, not the current
 * display generation (dri1_authorize) that taking it needs. */
static Bool dri_native_holder(ScreenPtr screen)
{
    const struct xddx_services *s=xddx_current ? xddx_current->sv : NULL;
    return s && s->dri1_authorize && xddx_drm_available() && screen && screen->myNum >= 0 &&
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
    if (server->current->dri1_vt_retained && !server->recovering && !server->dri1_return_deferred) return -11;
    ScreenPtr screen=&server->current->screen;
    DRIScreenPrivPtr dri=DRI_SCREEN_PRIV(screen);
    if (!dri) return 0;
    if (!dri_native_authorized(screen) || server->fault) return -5;
    server->dri1_lock_busy=false;
    if (!*dri->pLockRefCount) DRIDoWakeupHandler(screen->myNum,NULL,0,NULL);
    return server->fault ? -5 : server->dri1_lock_busy ? -11 : 0;
}
int xddx_dri1_pause(struct xddx *server)
{
    if (!server || server!=xddx_current) return -22;
    if (!server->current) return 0;
    ScreenPtr screen=&server->current->screen;
    DRIScreenPrivPtr dri=DRI_SCREEN_PRIV(screen);
    if (!dri) return 0;
    /* fx-chromerec Part 7: the release needs the holder's identity only; a
     * display generation that moved under the request is still reported. */
    if (!dri_native_holder(screen) || server->fault) return -5;
    /* LeaveVT deliberately retains the server lock until EnterVT restores
     * the screen. A native request return must not undo that exclusion. */
    if (server->current->scrn->vtSema && *dri->pLockRefCount && !server->dri1_return_deferred)
        DRIDoBlockHandler(screen->myNum,NULL,NULL,NULL);
    return server->fault || !dri_native_authorized(screen) ? -5 : 0;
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
    server->dri1_lock_busy=false;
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
    if (!dri_native_authorized(screen) || !dri->pLockRefCount || *dri->pLockRefCount<1 || *dri->pLockRefCount>2) return -5;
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
/* fx-chromerec Part 7 (review r4 finding 5): the server's DRI lock nesting
 * (pLockRefCount) before a recovery takes the lock; 0 without a DRI screen. */
int xddx_dri1_lock_depth(struct xddx *server)
{
    if (!server || server!=xddx_current || !server->current) return -22;
    DRIScreenPrivPtr dri=DRI_SCREEN_PRIV(&server->current->screen);
    return dri && dri->pLockRefCount ? *dri->pLockRefCount : 0;
}
/* The rollback of a recover_lock that no recovery used releases only the
 * reference that lock added: original DRIUnlock while the nesting is above
 * the depth recorded before it. LeaveVT's retained exclusion (refcount 1 on
 * a retained return, which recover_lock does not add to) stays held, as
 * xddx_recover's own PREPARE refusal keeps it for dri1_vt_retained. */
int xddx_dri1_recover_rollback(struct xddx *server,int depth)
{
    if (!server || server!=xddx_current || !server->current || depth<0) return -22;
    ScreenPtr screen=&server->current->screen;
    DRIScreenPrivPtr dri=DRI_SCREEN_PRIV(screen);
    if (!dri || !dri->pLockRefCount) return 0;
    for (unsigned i=0;i<2 && *dri->pLockRefCount>depth;i++) {
        int was=*dri->pLockRefCount;
        DRIUnlock(screen);
        if (*dri->pLockRefCount>=was) break;   /* refused: the fault is latched */
    }
    return *dri->pLockRefCount>depth ? -5 : 0;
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

/* Extend the ordinary VT exclusion through the native owner's lease and
 * scanout postconditions. These calls run under its session transaction. */
int xddx_dri1_return_lock(struct xddx *server)
{
    if (!server || server!=xddx_current || !server->current) return -22;
    int e=xddx_dri1_recover_lock(server);
    if (e) return e;
    ScreenPtr screen=&server->current->screen;
    DRIScreenPrivPtr dri=DRI_SCREEN_PRIV(screen);
    if (dri && *dri->pLockRefCount==1) DRILock(screen,0);
    return 0;
}
int xddx_dri1_return_begin(struct xddx *server)
{
    if (!server || server!=xddx_current || !server->current) return -22;
    if (server->dri1_return_deferred) return 0;
    /* Away clients can still write their SAREA alias. ENTER_PREPARE restores
     * the trusted retained lock before return_lock may inspect it. */
    if (server->state!=XDDX_AWAY) {
        int e=xddx_dri1_return_lock(server);
        if (e) return e;
    }
    server->dri1_return_deferred=true;
    return 0;
}
int xddx_dri1_return_commit(struct xddx *server)
{
    if (!server || server!=xddx_current || !server->current || !server->dri1_return_deferred) return -22;
    int e=xddx_dri1_recover_unlock_ready(server);
    if (e) return e;
    unsigned event=server->dri1_return_recovery ? XDDX_DRI1_RECOVER_COMMIT : XDDX_DRI1_ENTER_COMMIT;
    if (server->sv->dri1_vt) e=server->sv->dri1_vt(server->sv->drm_ctx,event);
    if (e) return e;
    e=xddx_dri1_recover_unlock(server);
    server->dri1_return_deferred=server->dri1_return_recovery=false;
    server->current->dri1_vt_retained=false;
    if (e) server->fault="xddx_recover_unlock_failed";
    return e;
}
int xddx_dri1_return_abort(struct xddx *server)
{
    if (!server || server!=xddx_current || !server->current || !server->dri1_return_deferred) return -22;
    int e=0;
    if (server->sv->dri1_vt) {
        if (!server->dri1_return_recovery)
            e=server->sv->dri1_vt(server->sv->drm_ctx,XDDX_DRI1_RECOVER_PREPARE);
        if (!e) e=server->sv->dri1_vt(server->sv->drm_ctx,XDDX_DRI1_RECOVER_ABORT);
    }
    if (e) return e;
    xddx_dri1_recover_abort_unlock(server);
    server->dri1_return_deferred=server->dri1_return_recovery=false;
    server->recovery_failed=true;
    server->fault="dri1_vt_return_failed";
    return 0;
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
