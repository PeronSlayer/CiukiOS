/* A native kernel BO view cannot follow TTM placement changes as Linux
 * process mmap faults do. Keep it only around the packed shadow upload.
 * Register and copy programming stay in the pinned DDX/server.
 * SPDX-License-Identifier: MIT */
#include "config.h"
#include "radeon.h"
#include "radeon_shadow.h"
#include "radeon_bo_gem.h"

static RADEONInfoPtr shadow_info(ScreenPtr screen)
{
    if (!xddx_current || !screen || screen->myNum < 0 || screen->myNum >= (int)XDDX_MAX_SCREENS)
        return NULL;
    struct xddx_screen *s = &xddx_current->screens[screen->myNum];
    return &s->screen == screen && s->scrn && s->scrn->pScreen == screen ? RADEONPTR(s->scrn) : NULL;
}
static Bool begin(ScreenPtr screen)
{
    RADEONInfoPtr info = shadow_info(screen);
    if (!info || !info->kms_enabled || !info->r600_shadow_fb || !info->front_bo ||
        info->front_bo->ptr || radeon_bo_map(info->front_bo, 1)) {
        FatalError("Shadow front map failed\n");
        return FALSE;
    }
    return TRUE;
}
static void end(ScreenPtr screen)
{
    RADEONInfoPtr info = shadow_info(screen);
    if (!info || !info->front_bo || !info->front_bo->ptr || radeon_bo_unmap(info->front_bo))
        FatalError("Shadow front unmap failed\n");
}
Bool radeon_ddx_shadow_access(ScreenPtr screen)
{
    RADEONInfoPtr info = shadow_info(screen);
    if (!info || !info->kms_enabled || !info->r600_shadow_fb || !info->front_bo || info->front_bo->ptr)
        return FALSE;
    return xddx_shadow_set_access(screen, begin, end);
}
