/* Native damage/shadow binding with actual pinned packed-copy routines.
 * SPDX-License-Identifier: MIT */
#include "xddx.h"
#include "shadow.h"
#include "xddx_objects.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static struct xddx instance;
static unsigned live, allocations, refuse, reports, destroys, parent_calls, close_calls, windows;
static unsigned chunk = 12, fail_at, failure;
static unsigned begins, ends, access_failure;
static Bool begin_access(ScreenPtr screen)
{ assert(screen && !instance.fault); begins++; return access_failure != 1; }
static void end_access(ScreenPtr screen)
{ assert(screen); ends++; if (access_failure == 2) instance.fault = "end_access_failed"; }
static CARD32 source[7 * 20], target[7 * 20];
static int stride;
static void *allocate(void *ctx, unsigned long bytes)
{ (void)ctx; if (++allocations == refuse) return NULL; void *p = calloc(1, bytes); if (p) live++; return p; }
static void release(void *ctx, void *ptr, unsigned long bytes)
{ (void)ctx; (void)bytes; assert(ptr && live); live--; free(ptr); }
static const struct xddx_services sv = {.alloc = allocate, .free = release};
static void parent_block(int index, pointer data, pointer timeout, pointer mask)
{ (void)index; (void)data; (void)timeout; (void)mask; parent_calls++; }
static Bool parent_close(int index, ScreenPtr screen)
{ assert(!index && !screen->shadow_private && screen->BlockHandler == parent_block); close_calls++; return TRUE; }
static void *window(ScreenPtr screen, CARD32 row, CARD32 offset, int mode, CARD32 *bytes, void *closure)
{
    assert(closure == target && row < 7 && offset < (unsigned)stride && mode == SHADOW_WINDOW_WRITE);
    windows++;
    *bytes = chunk < (unsigned)stride - offset ? chunk : stride - offset;
    void *p = (char *)target + row * stride + offset;
    if (windows == fail_at) {
        if (failure == 0) return NULL;
        if (failure == 1) *bytes = 0;
        if (failure == 2) *bytes = 3;
        if (failure == 3) return (char *)p + 1;
        if (failure == 4) instance.fault = "window_fault";
        if (failure == 5) shadowRemove(screen, shadowGetBuf(screen)->pPixmap);
        if (failure == 6) xddx_free_all();
        if (failure == 7) shadowUpdatePacked(screen, shadowGetBuf(screen));
    }
    return p;
}
static void report(DamagePtr damage, RegionPtr region, void *closure)
{
    assert(damage && REGION_NUM_RECTS(region) && closure == &reports && instance.alloc_owner == 7);
    reports++;
}
static void destroy(DamagePtr damage, void *closure)
{ assert(damage && closure == &reports && instance.alloc_owner == 7); destroys++; }
static void notify(PixmapPtr pixmap, BoxRec box)
{
    RegionRec region; REGION_INIT(NULL, &region, &box, 1);
    DamageDamageRegion(&pixmap->drawable, &region);
    assert(!instance.fault); REGION_UNINIT(NULL, &region);
}
static unsigned rectangles(DamagePtr damage) { return REGION_NUM_RECTS(DamageRegion(damage)); }
int main(void)
{
    instance.sv = &sv; xddx_current = &instance; instance.alloc_owner = 7;
    ScreenPtr native_screen = &instance.screens[0].screen;
#define screen (*native_screen)
    screen = (ScreenRec){.BlockHandler = parent_block, .CloseScreen = parent_close,
        .totalPixmapSize = sizeof(PixmapRec), .CreatePixmap = fbCreatePixmap,
        .DestroyPixmap = fbDestroyPixmap, .ModifyPixmapHeader = miModifyPixmapHeader};
    screenInfo.screens[0] = &screen;
    ScrnInfoRec scrn = {.pScreen = &screen, .vtSema = TRUE}; xf86Screens[0] = &scrn;
    PixmapRec pixmap = {.drawable = {.pScreen = &screen, .type = DRAWABLE_PIXMAP, .width = 19, .height = 7, .depth = 24, .bitsPerPixel = 32},
                        .devKind = 76, .devPrivate.ptr = source};
    /* Pinned report levels and independently accumulated after-op damage. */
    for (int level = DamageReportRawRegion; level <= DamageReportNone; level++) {
        reports = 0;
        DamagePtr d = DamageCreate(level == DamageReportNone ? NULL : report, destroy, level, TRUE, &screen, &reports);
        assert(d); DamageRegister(&pixmap.drawable, d); assert(!instance.fault);
        instance.alloc_owner = 2;
        notify(&pixmap, (BoxRec){1, 1, 5, 4}); notify(&pixmap, (BoxRec){1, 1, 5, 4}); notify(&pixmap, (BoxRec){10, 4, 15, 6});
        unsigned expected[] = {3, 2, 2, 1, 0}; assert(reports == expected[level] && rectangles(d) == 2);
        DamageEmpty(d); assert(!rectangles(d)); reports = 0; DamageSetReportAfterOp(d, TRUE);
        RegionRec region; BoxRec one = {1, 1, 5, 4}; REGION_INIT(NULL, &region, &one, 1);
        DamageRegionAppend(&pixmap.drawable, &region); assert(!reports && !rectangles(d));
        assert(REGION_NUM_RECTS(DamagePendingRegion(d)) == 1);
        DamageRegionProcessPending(&pixmap.drawable); assert(rectangles(d) == 1 && reports == (level != DamageReportNone));
        assert(!REGION_NUM_RECTS(DamagePendingRegion(d)));
        DamageRegionProcessPending(&pixmap.drawable); assert(reports == (level != DamageReportNone));
        DamageUnregister(&pixmap.drawable, d); assert(!rectangles(d)); DamageDestroy(d);
        assert(!live && !instance.damages); instance.alloc_owner = 7;
    }
    assert(destroys == 5);
    /* The void explicit-damage API must preserve accumulated state and
     * suppress callbacks if any growth allocation fails. */
    reports = 0;
    DamagePtr oom = DamageCreate(report, NULL, DamageReportRawRegion, TRUE, &screen, &reports);
    assert(oom); DamageRegister(&pixmap.drawable, oom);
    notify(&pixmap, (BoxRec){1, 1, 3, 2}); assert(reports == 1);
    RegionRec more; BoxRec apart = {9, 4, 12, 6}; REGION_INIT(NULL, &more, &apart, 1);
    refuse = allocations + 1; DamageDamageRegion(&pixmap.drawable, &more); refuse = 0;
    assert(instance.fault && reports == 1 && rectangles(oom) == 1);
    instance.fault = NULL; DamageDamageRegion(&pixmap.drawable, &more);
    assert(reports == 2 && rectangles(oom) == 2); DamageDestroy(oom); assert(!live);

    /* Rejected cross-screen/window/duplicate registration never publishes. */
    DamagePtr d = DamageCreate(NULL, NULL, DamageReportNone, TRUE, &screen, NULL); assert(d);
    pixmap.drawable.type = DRAWABLE_WINDOW; DamageRegister(&pixmap.drawable, d); assert(instance.fault);
    instance.fault = NULL; pixmap.drawable.type = DRAWABLE_PIXMAP; DamageRegister(&pixmap.drawable, d);
    DamageRegister(&pixmap.drawable, d); assert(instance.fault); instance.fault = NULL;
    DamageDestroy(d); assert(!live);
    /* Setup allocations and every refusal unwind without wrapping hooks. */
    for (unsigned fail = 1; fail <= 2; fail++) {
        refuse = allocations + fail; assert(!shadowSetup(&screen)); refuse = 0;
        assert(!live && !screen.shadow_private && screen.BlockHandler == parent_block && screen.CloseScreen == parent_close);
    }
    assert(!shadowSetup(NULL)); assert(shadowSetup(&screen)); assert(!shadowSetup(&screen));
    unsigned held = live;
    assert(!shadowAdd(&screen, &pixmap, shadowUpdatePackedWeak(), window, 90, target));
    assert(!shadowAdd(&screen, &pixmap, shadowUpdatePackedWeak(), NULL, 0, target));
    pixmap.devKind = 75; assert(!shadowAdd(&screen, &pixmap, shadowUpdatePackedWeak(), window, 0, target)); pixmap.devKind = 76;
    pixmap.devPrivate.ptr = (char *)source + 1;
    assert(!shadowAdd(&screen, &pixmap, shadowUpdatePackedWeak(), window, 0, target)); pixmap.devPrivate.ptr = source;
    assert(live == held);
    for (unsigned bpp_index = 0; bpp_index < 6; bpp_index++) {
        unsigned bpps[] = {1, 4, 8, 16, 24, 32}, bpp = bpps[bpp_index];
        stride = ((19 * bpp + 31) / 32) * 4;
        pixmap.devKind = stride; pixmap.drawable.bitsPerPixel = bpp;
        for (unsigned i = 0; i < sizeof(source)/sizeof(*source); i++) { source[i] = 0x12345678u ^ (i * 0x13579u); target[i] = 0xcccccccc; }
        assert(shadowAdd(&screen, &pixmap, shadowUpdatePackedWeak(), window, 0, target));
        assert(!shadowAdd(&screen, &pixmap, shadowUpdatePackedWeak(), window, 0, target));
        notify(&pixmap, (BoxRec){2, 1, 7, 3}); notify(&pixmap, (BoxRec){10, 4, 16, 6});
        unsigned calls = windows; scrn.vtSema = FALSE;
        assert(!xddx_shadow_flush(&screen) && windows == calls);
        shadowUpdatePacked(&screen, shadowGetBuf(&screen)); assert(windows == calls);
        scrn.vtSema = TRUE;
        calls = parent_calls; screen.BlockHandler(0, NULL, NULL, NULL); assert(parent_calls == calls + 1);
        assert(!instance.fault && !rectangles(shadowGetBuf(&screen)->pDamage));
        assert(!REGION_NUM_RECTS(&shadowGetBuf(&screen)->damage));
        for (int y = 0; y < 7; y++) for (int word = 0; word < stride / 4; word++) {
            int dirty = (y >= 1 && y < 3 && word >= (int)(2*bpp/32) && word < (int)((7*bpp+31)/32)) ||
                        (y >= 4 && y < 6 && word >= (int)(10*bpp/32) && word < (int)((16*bpp+31)/32));
            assert(target[y * stride/4 + word] == (dirty ? source[y * stride/4 + word] : 0xcccccccc));
        }
        calls = windows; assert(xddx_shadow_flush(&screen) && windows == calls);
        shadowRemove(&screen, &pixmap); shadowRemove(&screen, &pixmap); assert(!xddx_shadow_flush(&screen));
        assert(live == held);
    }
    pixmap.devKind = stride = 76; pixmap.drawable.bitsPerPixel = 32; chunk = 4;
    assert(shadowAdd(&screen, &pixmap, shadowUpdatePackedWeak(), window, 1, target));
    assert(!xddx_shadow_set_access(&screen, begin_access, NULL));
    assert(xddx_shadow_set_access(&screen, begin_access, end_access));
    assert(!xddx_shadow_set_access(&screen, begin_access, end_access));
    notify(&pixmap, (BoxRec){0, 0, 19, 7});
    unsigned copied = windows;
    access_failure = 1;
    assert(!xddx_shadow_flush(&screen) && begins == 1 && !ends && windows == copied && instance.fault);
    instance.fault = NULL; access_failure = 2;
    assert(!xddx_shadow_flush(&screen) && begins == 2 && ends == 1 && windows > copied && instance.fault);
    instance.fault = NULL; access_failure = 0;
    assert(xddx_shadow_flush(&screen) && begins == 3 && ends == 2);
    assert(xddx_shadow_flush(&screen) && begins == 3 && ends == 2); /* clean damage does not map */
    for (failure = 0; failure < 8; failure++) {
        notify(&pixmap, (BoxRec){0, 0, 19, 7});
        fail_at = windows + 2; unsigned calls = windows;
        unsigned before_end = ends;
        assert(!xddx_shadow_flush(&screen) && instance.fault && windows == calls + 2);
        assert(ends == before_end + 1); /* mapped view unwinds even after a copy fault */
        assert(screen.shadow_private && live == held && rectangles(shadowGetBuf(&screen)->pDamage) == 1);
        calls = windows; assert(!xddx_shadow_flush(&screen) && windows == calls);
        instance.fault = NULL; fail_at = 0; assert(xddx_shadow_flush(&screen));
        for (unsigned i = 0; i < 7*19; i++) assert(target[i] == source[i]);
    }
    /* Copy-of-damage OOM retains both accumulated rectangles and does no I/O. */
    notify(&pixmap, (BoxRec){1, 1, 3, 2}); notify(&pixmap, (BoxRec){9, 4, 12, 6});
    unsigned calls = windows; refuse = allocations + 1;
    assert(!xddx_shadow_flush(&screen) && instance.fault && windows == calls);
    refuse = 0; instance.fault = NULL; assert(rectangles(shadowGetBuf(&screen)->pDamage) == 2);
    assert(xddx_shadow_flush(&screen));
    /* Explicit clipping prevents negative/outside damage from touching memory. */
    notify(&pixmap, (BoxRec){-20, -20, 50, 50}); assert(xddx_shadow_flush(&screen));
    assert(screen.CloseScreen(0, &screen) && close_calls == 1 && !live && !instance.shadows && !instance.damages);
    /* Normal scratch-header destruction unregisters borrowed pixmap state. */
    assert(shadowSetup(&screen));
    PixmapPtr scratch = GetScratchPixmapHeader(&screen, 19, 7, 24, 32, 76, source); assert(scratch);
    scratch->drawable.type = DRAWABLE_PIXMAP;
    assert(shadowAdd(&screen, scratch, shadowUpdatePackedWeak(), window, 0, target));
    FreeScratchPixmapHeader(scratch); assert(!shadowGetBuf(&screen)->pPixmap);
    xddx_shadow_detach(&screen); FreeScratchPixmapsForScreen(0); assert(!live);
    /* Raw release must detach borrowed screen hooks before reclaiming storage. */
    instance.alloc_owner = 7; assert(shadowSetup(&screen));
    assert(shadowAdd(&screen, &pixmap, shadowUpdatePackedWeak(), window, 0, target));
    xddx_free_owner(6); assert(screen.shadow_private);
    xddx_free_owner(7); assert(!screen.shadow_private && !instance.shadows && !instance.damages && !live);
    assert(shadowSetup(&screen)); xddx_free_all(); assert(!screen.shadow_private && !live);
    /* A second instance cannot see, flush or unregister the first instance. */
    assert(shadowSetup(&screen)); struct xddx second = {.sv = &sv}; xddx_current = &second;
    assert(!xddx_shadow_flush(&screen)); xddx_shadow_detach(&screen); assert(screen.shadow_private);
    xddx_free_all(); xddx_current = &instance; xddx_free_all(); assert(!live);
    puts("PASS damage/shadow: report levels/pending/clipping, 6 packed formats, bank splits, callback faults/OOM, VT, close/owner/isolation");
}
