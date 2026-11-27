/* Native pixmap registrations around pinned X server damage report algorithms.
 * Writes must explicitly notify damage; no X window/GC endpoint is present.
 * SPDX-License-Identifier: MIT */
#include "xddx.h"
#include "damage.h"
#include "xddx_region_transaction.h"
#include <limits.h>

struct _damage {
    struct _damage *next;
    struct xddx *instance;
    unsigned long owner;
    ScreenPtr pScreen;
    DrawablePtr pDrawable;
    RegionRec damage, pendingDamage;
    DamageReportLevel damageLevel;
    DamageReportFunc damageReport;
    DamageDestroyFunc damageDestroy;
    void *closure;
    Bool reportAfter, isInternal;
};
static void damageRegionAppend(DrawablePtr, RegionPtr, Bool, int);
static void damageRegionProcessPending(DrawablePtr);
#define BOX_SAME(a,b) (memcmp((a), (b), sizeof(BoxRec)) == 0)
#include <string.h>
#include "gen/damage.c.inc"
#undef BOX_SAME

static Bool mutable(void)
{
    if (!xddx_current) return FALSE;
    if (!xddx_current->damage_dispatch) return TRUE;
    if (!xddx_current->fault) xddx_current->fault = "damage_reentrant_mutation";
    return FALSE;
}
DamagePtr DamageCreate(DamageReportFunc report, DamageDestroyFunc destroy, DamageReportLevel level,
                       Bool internal, ScreenPtr screen, void *closure)
{
    if (!mutable() || xddx_current->fault || !screen || level < DamageReportRawRegion ||
        level > DamageReportNone || (level != DamageReportNone && !report)) return NULL;
    DamagePtr damage = xcalloc(1, sizeof(*damage));
    if (!damage) return NULL;
    damage->instance = xddx_current; damage->owner = xddx_current->alloc_owner;
    damage->pScreen = screen; damage->damageLevel = level; damage->isInternal = internal;
    damage->damageReport = report; damage->damageDestroy = destroy; damage->closure = closure;
    REGION_NULL(screen, &damage->damage); REGION_NULL(screen, &damage->pendingDamage);
    damage->next = xddx_current->damages; xddx_current->damages = damage;
    return damage;
}
void DamageRegister(DrawablePtr drawable, DamagePtr damage)
{
    if (!mutable() || !damage || damage->instance != xddx_current) return;
    if (!drawable || damage->pDrawable || drawable->pScreen != damage->pScreen ||
        drawable->type != DRAWABLE_PIXMAP) {
        if (!xddx_current->fault) xddx_current->fault = "damage_registration_failed";
        return;
    }
    damage->pDrawable = drawable;
}
void DamageUnregister(DrawablePtr drawable, DamagePtr damage)
{
    if (!mutable() || !damage || damage->instance != xddx_current) return;
    if (damage->pDrawable != drawable) {
        if (!xddx_current->fault) xddx_current->fault = "damage_registration_mismatch";
        return;
    }
    damage->pDrawable = NULL;
    REGION_EMPTY(damage->pScreen, &damage->damage);
    REGION_EMPTY(damage->pScreen, &damage->pendingDamage);
}
void DamageDestroy(DamagePtr damage)
{
    if (!damage || !mutable() || damage->instance != xddx_current) return;
    DamagePtr *link = &xddx_current->damages;
    while (*link && *link != damage) link = &(*link)->next;
    if (!*link) return;
    *link = damage->next;
    if (damage->damageDestroy) {
        unsigned long owner = xddx_current->alloc_owner;
        xddx_current->alloc_owner = damage->owner;
        xddx_current->damage_dispatch++;
        damage->damageDestroy(damage, damage->closure);
        xddx_current->damage_dispatch--;
        xddx_current->alloc_owner = owner;
    }
    REGION_UNINIT(damage->pScreen, &damage->damage);
    REGION_UNINIT(damage->pScreen, &damage->pendingDamage);
    xfree(damage);
}
void xddx_damage_release(unsigned long owner)
{
    if (!mutable()) return;
    DamagePtr damage = xddx_current->damages;
    while (damage) {
        DamagePtr next = damage->next;
        if (owner == ~0ul || owner == damage->owner) DamageDestroy(damage);
        damage = next;
    }
}
void xddx_damage_forget(DrawablePtr drawable)
{
    if (!mutable()) return;
    for (DamagePtr damage = xddx_current->damages, next; damage; damage = next) {
        next = damage->next;
        if (damage->pDrawable == drawable) DamageDestroy(damage);
    }
}
static Bool valid_drawable(DrawablePtr drawable)
{
    return drawable && drawable->type == DRAWABLE_PIXMAP && drawable->pScreen &&
        drawable->width && drawable->height && drawable->x + (int)drawable->width <= SHRT_MAX &&
        drawable->y + (int)drawable->height <= SHRT_MAX;
}
static void damageRegionAppend(DrawablePtr drawable, RegionPtr region, Bool clip, int subwindow)
{
    (void)clip; (void)subwindow;
    if (!xddx_current || xddx_current->fault || !region) return;
    if (!valid_drawable(drawable) || xddx_current->damage_dispatch) {
        xddx_current->fault = "damage_drawable_refused"; return;
    }
    RegionRec bounded, bounds;
    BoxRec box = {drawable->x, drawable->y, drawable->x + drawable->width, drawable->y + drawable->height};
    REGION_NULL(drawable->pScreen, &bounded); REGION_INIT(drawable->pScreen, &bounds, &box, 1);
    if (!REGION_INTERSECT(drawable->pScreen, &bounded, region, &bounds)) return;
    REGION_TRANSLATE(drawable->pScreen, &bounded, -drawable->x, -drawable->y);
    if (!REGION_NOTEMPTY(drawable->pScreen, &bounded)) { REGION_UNINIT(drawable->pScreen, &bounded); return; }
    unsigned long owner = xddx_current->alloc_owner;
    xddx_current->damage_dispatch++;
    for (DamagePtr damage = xddx_current->damages; damage && !xddx_current->fault; damage = damage->next) {
        if (damage->pDrawable != drawable) continue;
        xddx_current->alloc_owner = damage->owner;
        if (damage->reportAfter) REGION_UNION(drawable->pScreen, &damage->pendingDamage, &damage->pendingDamage, &bounded);
        else damageReportDamage(damage, &bounded);
    }
    xddx_current->damage_dispatch--;
    xddx_current->alloc_owner = owner;
    REGION_UNINIT(drawable->pScreen, &bounded);
}
static void damageRegionProcessPending(DrawablePtr drawable)
{
    if (!xddx_current || xddx_current->fault || !valid_drawable(drawable) || xddx_current->damage_dispatch) return;
    unsigned long owner = xddx_current->alloc_owner;
    xddx_current->damage_dispatch++;
    for (DamagePtr damage = xddx_current->damages; damage && !xddx_current->fault; damage = damage->next) {
        if (damage->pDrawable != drawable || !damage->reportAfter || !REGION_NOTEMPTY(drawable->pScreen, &damage->pendingDamage)) continue;
        xddx_current->alloc_owner = damage->owner;
        damageReportDamage(damage, &damage->pendingDamage);
        if (!xddx_current->fault) REGION_EMPTY(drawable->pScreen, &damage->pendingDamage);
    }
    xddx_current->damage_dispatch--;
    xddx_current->alloc_owner = owner;
}
void DamageRegionAppend(DrawablePtr drawable, RegionPtr region) { damageRegionAppend(drawable, region, FALSE, -1); }
void DamageRegionProcessPending(DrawablePtr drawable) { damageRegionProcessPending(drawable); }
