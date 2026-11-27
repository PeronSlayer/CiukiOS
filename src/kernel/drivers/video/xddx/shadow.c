/* Native screen binding around pinned X.Org packed shadow copies.
 * SPDX-License-Identifier: MIT */
#include "xddx.h"
#include "shadow.h"
#include "xddx_region_transaction.h"
#include <limits.h>
#include <stdint.h>

typedef CARD32 FbBits;
typedef int FbStride;
#define FB_SHIFT 5
#define FB_MASK 31
#define FB_UNIT 32
/* fb.h's LSBFirst screen bit order, without importing its other services. */
#define FbScrLeft(x,n) ((x) >> (n))
#define FbScrRight(x,n) ((x) << (n))
#define FbBitsMask(x,w) ((UINT32_MAX << ((x) & FB_MASK)) & \
                         (UINT32_MAX >> ((FB_UNIT - ((x) + (w))) & FB_MASK)))
static void xddx_shadow_update_core(ScreenPtr, shadowBufPtr);
static void xddx_shadow_rotate_core(ScreenPtr, shadowBufPtr);
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-but-set-variable"
#include "gen/shpacked.c.inc"
#include "gen/shrotate.c.inc"
#pragma clang diagnostic pop

struct xddx_shadow {
    shadowBufRec buf; /* pinned record prefix, no X registry or GetImage wrapper */
    struct xddx_shadow *next;
    struct xddx *instance;
    ScreenPtr screen;
    unsigned long owner;
    ScreenBlockHandlerProcPtr block;
    Bool updating;
    Bool (*begin)(ScreenPtr);
    void (*end)(ScreenPtr);
};
static void shadow_block(int, pointer, pointer, pointer);
static Bool shadow_close(int, ScreenPtr);
static Bool mutable(void)
{
    if (!xddx_current) return FALSE;
    if (!xddx_current->damage_dispatch) return TRUE;
    if (!xddx_current->fault) xddx_current->fault = "shadow_reentrant_mutation";
    return FALSE;
}
static struct xddx_shadow *state_for(ScreenPtr screen)
{
    struct xddx_shadow *state = screen ? screen->shadow_private : NULL;
    return state && state->instance == xddx_current ? state : NULL;
}
static Bool pixmap_valid(ScreenPtr screen, PixmapPtr pixmap)
{
    if (!pixmap || pixmap->drawable.pScreen != screen || pixmap->drawable.type != DRAWABLE_PIXMAP ||
        pixmap->drawable.x || pixmap->drawable.y || !pixmap->drawable.width || !pixmap->drawable.height ||
        pixmap->drawable.width > SHRT_MAX || pixmap->drawable.height > SHRT_MAX ||
        !pixmap->devPrivate.ptr || (uintptr_t)pixmap->devPrivate.ptr % sizeof(FbBits)) return FALSE;
    unsigned bpp = pixmap->drawable.bitsPerPixel;
    if (bpp != 1 && bpp != 4 && bpp != 8 && bpp != 16 && bpp != 24 && bpp != 32) return FALSE;
    unsigned minimum = ((pixmap->drawable.width * bpp + 31) / 32) * 4;
    return pixmap->devKind > 0 && (unsigned)pixmap->devKind >= minimum &&
        pixmap->devKind % sizeof(FbBits) == 0 &&
        pixmap->devKind <= INT_MAX / pixmap->drawable.height;
}
static Bool copy_valid(ShadowUpdateProc update, int rotation, unsigned bpp)
{
    if (update == shadowUpdatePacked) return rotation == SHADOW_ROTATE_0;
    unsigned turn = rotation & SHADOW_ROTATE_ALL;
    return update == shadowUpdateRotatePacked && bpp != 24 &&
        !(rotation & ~(SHADOW_ROTATE_ALL | SHADOW_REFLECT_ALL)) &&
        turn && !(turn & (turn - 1));
}
static void update(ScreenPtr screen, shadowBufPtr buf, ShadowUpdateProc call)
{
    struct xddx_shadow *state = state_for(screen);
    if (!xddx_current || xddx_current->fault || !state || buf != &state->buf ||
        !pixmap_valid(screen, buf->pPixmap) || buf->update != call ||
        !copy_valid(call, buf->randr, buf->pPixmap->drawable.bitsPerPixel) || !buf->window ||
        screen->myNum < 0 || screen->myNum >= MAXSCREENS) return;
    ScrnInfoPtr scrn = xf86Screens[screen->myNum];
    if (!scrn || scrn->pScreen != screen || !scrn->vtSema) return;
    if (state->updating) { xddx_current->fault = "shadow_recursive_update"; return; }
    RegionPtr dirty = DamageRegion(buf->pDamage);
    if (!REGION_NOTEMPTY(screen, dirty)) return;
    if (dirty->extents.x1 < 0 || dirty->extents.y1 < 0 ||
        dirty->extents.x2 > buf->pPixmap->drawable.width ||
        dirty->extents.y2 > buf->pPixmap->drawable.height) {
        xddx_current->fault = "shadow_damage_out_of_bounds"; return;
    }
    unsigned long owner = xddx_current->alloc_owner;
    xddx_current->alloc_owner = state->owner;
    state->updating = TRUE;
    xddx_current->damage_dispatch++;
    Bool accessed = !state->begin || state->begin(screen);
    if (accessed) {
        if (!xddx_current->fault) {
            if (call == shadowUpdatePacked) xddx_shadow_update_core(screen, buf);
            else xddx_shadow_rotate_core(screen, buf);
        }
        if (state->end) state->end(screen);
    } else if (!xddx_current->fault) xddx_current->fault = "shadow_access_failed";
    xddx_current->damage_dispatch--;
    state->updating = FALSE;
    xddx_current->alloc_owner = owner;
}
void shadowUpdatePacked(ScreenPtr screen, shadowBufPtr buf) { update(screen, buf, shadowUpdatePacked); }
void shadowUpdateRotatePacked(ScreenPtr screen, shadowBufPtr buf) { update(screen, buf, shadowUpdateRotatePacked); }
Bool shadowSetup(ScreenPtr screen)
{
    if (!mutable() || xddx_current->fault || !screen || screen->shadow_private ||
        !screen->BlockHandler || !screen->CloseScreen) return FALSE;
    struct xddx_shadow *state = xcalloc(1, sizeof(*state));
    if (!state) return FALSE;
    state->buf.pDamage = DamageCreate(NULL, NULL, DamageReportNone, TRUE, screen, screen);
    if (!state->buf.pDamage) { xfree(state); return FALSE; }
    state->instance = xddx_current; state->screen = screen; state->owner = xddx_current->alloc_owner;
    REGION_NULL(screen, &state->buf.damage);
    state->block = screen->BlockHandler; state->buf.CloseScreen = screen->CloseScreen;
    state->next = xddx_current->shadows; xddx_current->shadows = state;
    screen->shadow_private = state; screen->BlockHandler = shadow_block; screen->CloseScreen = shadow_close;
    return TRUE;
}
Bool shadowAdd(ScreenPtr screen, PixmapPtr pixmap, ShadowUpdateProc update,
               ShadowWindowProc window, int rotation, void *closure)
{
    struct xddx_shadow *state = state_for(screen);
    /* shadow.c:190-203 accepts legacy degrees as well as RandR flags. */
    switch (rotation) {
    case 0: rotation = SHADOW_ROTATE_0; break;
    case 90: rotation = SHADOW_ROTATE_90; break;
    case 180: rotation = SHADOW_ROTATE_180; break;
    case 270: rotation = SHADOW_ROTATE_270; break;
    }
    if (!mutable() || xddx_current->fault || !state || state->buf.pPixmap ||
        !pixmap_valid(screen, pixmap) || !window ||
        !copy_valid(update, rotation, pixmap->drawable.bitsPerPixel)) return FALSE;
    DamageRegister(&pixmap->drawable, state->buf.pDamage);
    if (xddx_current->fault) return FALSE;
    state->buf.pPixmap = pixmap; state->buf.update = update; state->buf.window = window;
    state->buf.randr = rotation; state->buf.closure = closure;
    return TRUE;
}
Bool xddx_shadow_set_access(ScreenPtr screen, Bool (*begin)(ScreenPtr), void (*end)(ScreenPtr))
{
    struct xddx_shadow *state = state_for(screen);
    if (!mutable() || xddx_current->fault || !state || !state->buf.pPixmap ||
        state->updating || !begin || !end || state->begin || state->end) return FALSE;
    state->begin = begin; state->end = end;
    return TRUE;
}
void shadowRemove(ScreenPtr screen, PixmapPtr pixmap)
{
    struct xddx_shadow *state = state_for(screen);
    if (!mutable() || !state || !state->buf.pPixmap || (pixmap && state->buf.pPixmap != pixmap)) return;
    DamageUnregister(&state->buf.pPixmap->drawable, state->buf.pDamage);
    state->buf.pPixmap = NULL; state->buf.update = NULL; state->buf.window = NULL;
    state->buf.closure = NULL; state->buf.randr = 0;
    state->begin = NULL; state->end = NULL;
    REGION_EMPTY(screen, &state->buf.damage);
}
void xddx_shadow_detach(ScreenPtr screen)
{
    struct xddx_shadow *state = state_for(screen);
    if (!mutable() || !state) return;
    shadowRemove(screen, state->buf.pPixmap);
    struct xddx_shadow **link = &xddx_current->shadows;
    while (*link && *link != state) link = &(*link)->next;
    if (*link) *link = state->next;
    if (screen->BlockHandler == shadow_block) screen->BlockHandler = state->block;
    if (screen->CloseScreen == shadow_close) screen->CloseScreen = state->buf.CloseScreen;
    screen->shadow_private = NULL;
    DamageDestroy(state->buf.pDamage);
    REGION_UNINIT(screen, &state->buf.damage);
    xfree(state);
}
void xddx_shadow_release(unsigned long owner)
{
    if (!mutable()) return;
    struct xddx_shadow *state = xddx_current->shadows;
    while (state) {
        struct xddx_shadow *next = state->next;
        if (owner == ~0ul || owner == state->owner) xddx_shadow_detach(state->screen);
        state = next;
    }
}
void xddx_shadow_forget(DrawablePtr drawable)
{
    if (!mutable()) return;
    for (struct xddx_shadow *state = xddx_current->shadows; state; state = state->next)
        if (state->buf.pPixmap && &state->buf.pPixmap->drawable == drawable) shadowRemove(state->screen, state->buf.pPixmap);
}
Bool xddx_shadow_flush(ScreenPtr screen)
{
    struct xddx_shadow *state = state_for(screen);
    if (!xddx_current || xddx_current->fault || xddx_current->damage_dispatch || !state ||
        !state->buf.pPixmap || !pixmap_valid(screen, state->buf.pPixmap) ||
        !copy_valid(state->buf.update, state->buf.randr, state->buf.pPixmap->drawable.bitsPerPixel) ||
        screen->myNum < 0 || screen->myNum >= MAXSCREENS) return FALSE;
    ScrnInfoPtr scrn = xf86Screens[screen->myNum];
    if (!scrn || scrn->pScreen != screen || !scrn->vtSema) return FALSE;
    RegionPtr dirty = DamageRegion(state->buf.pDamage);
    if (!REGION_NOTEMPTY(screen, dirty)) return TRUE;
    /* The compatibility member owns independent storage too. */
    unsigned long owner = xddx_current->alloc_owner;
    xddx_current->alloc_owner = state->owner;
    Bool ok = REGION_COPY(screen, &state->buf.damage, dirty);
    if (ok) {
        xddx_current->damage_dispatch++;
        state->buf.update(screen, &state->buf);
        xddx_current->damage_dispatch--;
        ok = !xddx_current->fault;
    }
    if (ok) { DamageEmpty(state->buf.pDamage); REGION_EMPTY(screen, &state->buf.damage); }
    xddx_current->alloc_owner = owner;
    return ok;
}
static void shadow_block(int index, pointer data, pointer timeout, pointer mask)
{
    if (index < 0 || index >= MAXSCREENS || !xf86Screens[index]) return;
    ScreenPtr screen = xf86Screens[index]->pScreen;
    struct xddx_shadow *state = state_for(screen);
    if (!state) return;
    /* Preserve chaining even if the parent rewrites its handler. */
    unsigned long owner = xddx_current->alloc_owner;
    xddx_current->alloc_owner = state->owner;
    screen->BlockHandler = state->block;
    state->block(index, data, timeout, mask);
    xddx_current->alloc_owner = owner;
    if (state_for(screen) != state) return;
    state->block = screen->BlockHandler; screen->BlockHandler = shadow_block;
    if (state->buf.pPixmap) (void)xddx_shadow_flush(screen);
}
static Bool shadow_close(int index, ScreenPtr screen)
{
    struct xddx_shadow *state = state_for(screen);
    if (!mutable() || !state) return FALSE;
    CloseScreenProcPtr close = state->buf.CloseScreen;
    xddx_shadow_detach(screen);
    return close ? close(index, screen) : FALSE;
}
