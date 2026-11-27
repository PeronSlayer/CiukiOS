/* Native key fill/payload binding/XvMC missing-provider contract.
 * SPDX-License-Identifier: MIT */
#include "xddx.h"
#include "damage.h"
#include "xf86xvmc.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct xddx instance, other;
static unsigned live, allocations, refuse, reports;
static void *allocate(void *ctx, unsigned long size)
{ (void)ctx; if (++allocations == refuse) return NULL; void *p = calloc(1, size); if (p) live++; return p; }
static void release(void *ctx, void *ptr, unsigned long size)
{ (void)ctx; (void)size; assert(ptr && live); live--; free(ptr); }
static const struct xddx_services sv = {.alloc = allocate, .free = release};
static void report(DamagePtr damage, RegionPtr region, void *closure)
{
    (void)damage; PixmapPtr pixmap = closure;
    assert(REGION_NOTEMPTY(pixmap->drawable.pScreen, region));
    /* Damage is reported after the CPU write. */
    assert(((unsigned char *)pixmap->devPrivate.ptr)[pixmap->devKind + 2 * (pixmap->drawable.bitsPerPixel / 8)] != 0xa5);
    reports++;
}
static void fill_tests(unsigned depth, unsigned bpp)
{
    unsigned char buffer[1024]; memset(buffer, 0xa5, sizeof(buffer));
    unsigned bytes = bpp / 8, stride = 8 * bytes + 4;
    ScreenRec screen = {.myNum = 0};
    ScrnInfoRec scrn = {.pScreen = &screen, .vtSema = TRUE};
    xf86Screens[0] = &scrn; instance.screens[0].used = TRUE; instance.screens[0].scrn = &scrn;
    PixmapRec pixmap = {.drawable = {.pScreen = &screen, .type = DRAWABLE_PIXMAP, .width = 8, .height = 4,
        .depth = depth, .bitsPerPixel = bpp, .x = 3, .y = 5}, .devKind = stride, .devPrivate.ptr = buffer + 16};
    int payload = 7;
    assert(!exaGetPixmapDriverPrivate(&pixmap));
    assert(xddx_bind_pixmap_driver_private(&pixmap, &payload));
    assert(exaGetPixmapDriverPrivate(&pixmap) == &payload);
    xddx_current = &other; assert(!exaGetPixmapDriverPrivate(&pixmap));
    assert(!xddx_bind_pixmap_driver_private(&pixmap, NULL)); xddx_current = &instance;
    assert(exaGetPixmapDriverPrivate(&pixmap) == &payload && xddx_bind_pixmap_driver_private(&pixmap, NULL));
    assert(!exaGetPixmapDriverPrivate(&pixmap));
    RegionRec region; BoxRec box = {5, 6, 9, 8}; REGION_INIT(&screen, &region, &box, 1);
    DamagePtr damage = DamageCreate(report, NULL, DamageReportRawRegion, FALSE, &screen, &pixmap); assert(damage);
    DamageRegister(&pixmap.drawable, damage); unsigned previous = reports;
    xf86XVFillKeyHelperDrawable(&pixmap.drawable, 0x12345678u, &region);
    assert(!instance.fault && reports == previous + 1);
    assert(region.extents.x1 == 2 && region.extents.y1 == 1 && region.extents.x2 == 6 && region.extents.y2 == 3);
    CARD32 mask = depth == 32 ? 0xffffffffu : (1u << depth) - 1;
    for (unsigned y = 0; y < 4; y++) for (unsigned x = 0; x < 8; x++) {
        CARD32 old = 0, actual = 0;
        for (unsigned b = 0; b < bytes; b++) {
            old |= 0xa5u << (b * 8);
            actual |= (CARD32)buffer[16 + y * stride + x * bytes + b] << (b * 8);
        }
        CARD32 want = x >= 2 && x < 6 && y >= 1 && y < 3 ? (old & ~mask) | (0x12345678u & mask) : old;
        if (bytes < 4) want &= (1u << (8 * bytes)) - 1;
        assert(actual == want);
    }
    for (unsigned i = 0; i < 16; i++) assert(buffer[i] == 0xa5);
    for (unsigned y = 0; y < 4; y++) for (unsigned b = 8 * bytes; b < stride; b++)
        assert(buffer[16 + y * stride + b] == 0xa5);
    for (unsigned i = 16 + stride * 4; i < sizeof(buffer); i++) assert(buffer[i] == 0xa5);
    DamageDestroy(damage); REGION_UNINIT(&screen, &region);
    /* VT refusal, unsupported drawable and invalid layout do not write. */
    memset(buffer, 0xa5, sizeof(buffer)); box = (BoxRec){-10, -10, 20, 20}; REGION_INIT(&screen, &region, &box, 1);
    scrn.vtSema = FALSE; xf86XVFillKeyHelperDrawable(&pixmap.drawable, 0, &region);
    assert(!instance.fault && region.extents.x1 == -10); scrn.vtSema = TRUE;
    pixmap.drawable.type = DRAWABLE_WINDOW; xf86XVFillKeyHelperDrawable(&pixmap.drawable, 0, &region);
    assert(instance.fault); instance.fault = NULL; pixmap.drawable.type = DRAWABLE_PIXMAP;
    pixmap.devKind = 1; xf86XVFillKeyHelperDrawable(&pixmap.drawable, 0, &region);
    assert(instance.fault); instance.fault = NULL; pixmap.devKind = stride;
    for (unsigned i = 0; i < sizeof(buffer); i++) assert(buffer[i] == 0xa5);
    /* Clips extending outside the pixmap never touch row padding or guards. */
    xf86XVFillKeyHelperDrawable(&pixmap.drawable, 0, &region); assert(!instance.fault);
    for (unsigned i = 0; i < 16; i++) assert(buffer[i] == 0xa5);
    for (unsigned i = 16 + stride * 4; i < sizeof(buffer); i++) assert(buffer[i] == 0xa5);
    REGION_UNINIT(&screen, &region);
    xddx_free_all(); assert(!live);
}
static void allocation_tests(void)
{
    ScreenRec screen = {.myNum = 0};
    ScrnInfoRec scrn = {.pScreen = &screen, .vtSema = TRUE};
    xf86Screens[0] = &scrn; instance.screens[0].used = TRUE; instance.screens[0].scrn = &scrn;
    unsigned char pixels[128];
    PixmapRec pixmap = {.drawable = {.pScreen = &screen, .type = DRAWABLE_PIXMAP, .width = 8, .height = 4,
        .depth = 32, .bitsPerPixel = 32}, .devKind = 32, .devPrivate.ptr = pixels};
    unsigned count = 0;
    for (unsigned n = 0; n <= count; n++) {
        memset(pixels, 0xa5, sizeof(pixels));
        BoxRec a = {1, 1, 3, 3}, b = {5, 1, 7, 3};
        RegionRec region, extra;
        REGION_INIT(&screen, &region, &a, 1); REGION_INIT(&screen, &extra, &b, 1);
        assert(REGION_UNION(&screen, &region, &region, &extra));
        unsigned held = live, start = allocations;
        if (n) refuse = allocations + n;
        xf86XVFillKeyHelperDrawable(&pixmap.drawable, 0, &region); refuse = 0;
        if (!n) { count = allocations - start; assert(count && !instance.fault); }
        else {
            assert(instance.fault && live == held);
            /* The first region allocation precedes all writes. */
            if (n == 1) for (unsigned i = 0; i < sizeof(pixels); i++) assert(pixels[i] == 0xa5);
        }
        instance.fault = NULL;
        REGION_UNINIT(&screen, &region); REGION_UNINIT(&screen, &extra);
        xddx_free_all(); assert(!live);
    }
}
int main(void)
{
    instance.sv = other.sv = &sv; instance.alloc_owner = 3; xddx_current = &instance;
    for (unsigned f = 0; f < 6; f++) {
        static const unsigned depths[] = {8, 15, 16, 24, 24, 32};
        static const unsigned formats[] = {8, 16, 16, 24, 32, 32};
        fill_tests(depths[f], formats[f]);
    }
    allocation_tests();
    XF86MCAdaptorPtr adaptor = xf86XvMCCreateAdaptorRec(); assert(adaptor);
    assert(!adaptor->name && !adaptor->num_surfaces && !adaptor->CreateContext);
    unsigned held = live;
    assert(!xf86XvMCScreenInit(NULL, 1, &adaptor) && live == held && !instance.fault);
    xf86XvMCDestroyAdaptorRec(adaptor); assert(!live);
    refuse = allocations + 1; assert(!xf86XvMCCreateAdaptorRec()); refuse = 0;
    xddx_free_all(); assert(!live);
    puts("video helpers: six native key formats/clipping/origin/depth/padding/damage, payload isolation and XvMC refusal pass");
    return 0;
}
