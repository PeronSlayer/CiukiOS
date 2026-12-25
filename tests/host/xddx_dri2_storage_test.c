/* Native DRI2 registry failure/lifetime tests; storage-only driver model.
 * Real ATI/libdrm/module callbacks are in radeon_kms_ddx_libdrm_test.c.
 * SPDX-License-Identifier: MIT */
#include "xddx_dri2.h"
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

static struct xddx instance;
static unsigned live, attempts, fail_at, names, created, destroyed, copied, auths;
static int master = 1;
static void *allocate(void *ctx, size_t size)
{ (void)ctx; if (++attempts == fail_at) return NULL; void *p = calloc(1, size); if (p) live++; return p; }
static void release(void *ctx, void *p, size_t size)
{ (void)ctx; (void)size; assert(p && live); live--; free(p); }
static const struct xddx_services services = {.alloc = allocate, .free = release};
static int is_master(int fd) { assert(fd == 73); return master; }
static int auth(int fd, unsigned magic) { assert(fd == 73); auths++; return magic == 31 ? 0 : -13; }
static const struct xddx_hooks hooks = {.dri2_master = is_master, .dri2_auth = auth};
static const struct xddx_driver driver = {.hooks = &hooks};
static DRI2BufferPtr create(DrawablePtr draw, unsigned attachment, unsigned format)
{
    DRI2BufferPtr b = xcalloc(1, sizeof(*b));
    if (!b) return NULL;
    *b = (DRI2BufferRec){.attachment = attachment, .format = format, .name = ++names,
        .pitch = draw->width * 4, .cpp = 4, .driverPrivate = draw};
    ((PixmapPtr)draw)->refcnt++; created++; return b;
}
static void destroy(DrawablePtr draw, DRI2BufferPtr b)
{
    assert(b && b->driverPrivate == draw && ((PixmapPtr)draw)->refcnt > 1);
    assert(draw->pScreen->DestroyPixmap((PixmapPtr)draw)); destroyed++; xfree(b);
}
static void copy(DrawablePtr draw, RegionPtr region, DRI2BufferPtr dest, DRI2BufferPtr src)
{
    assert(draw && !REGION_NAR(region) && dest->driverPrivate == draw && src->driverPrivate == draw);
    assert(dest != src); copied++;
}
int main(void)
{
    instance.sv = &services; instance.driver = &driver; instance.state = XDDX_ACTIVE; xddx_current = &instance;
    struct xddx_screen *s = &instance.screens[0];
    ScrnInfoRec scrn = {.vtSema = TRUE}; s->scrn = &scrn; s->open = true;
    ExaDriverRec exa = {0}; s->exa = &exa;
    ScreenPtr screen = &s->screen;
    screen->totalPixmapSize = sizeof(PixmapRec); screen->DestroyPixmap = fbDestroyPixmap;
    screen->pixmap.drawable = (DrawableRec){.type = DRAWABLE_PIXMAP, .pScreen = screen,
        .width = 64, .height = 32, .depth = 24, .bitsPerPixel = 32};
    screen->pixmap.refcnt = 1;
    char driver_name[] = "storage", device_name[] = "native-primary";
    DRI2InfoRec info = {.version = 3, .fd = 73, .driverName = driver_name, .deviceName = device_name,
        .CreateBuffer = create, .DestroyBuffer = destroy, .CopyRegion = copy};
    master = 0; assert(!DRI2ScreenInit(screen, &info)); master = 1;
    for (unsigned cut = 1; cut <= 3; cut++) {
        fail_at = attempts + cut; assert(!DRI2ScreenInit(screen, &info)); fail_at = 0;
        assert(!live && !s->dri2);
    }
    /* ATI registers DRI2 before its EXA initialization in ScreenInit. No
     * operation may use the registered callbacks until EXA is ready. */
    s->exa = NULL;
    assert(DRI2ScreenInit(screen, &info) && !DRI2ScreenInit(screen, &info));
    int refused_fd = -1; const char *refused_driver = NULL, *refused_device = NULL;
    assert(!DRI2Connect(screen, DRI2DriverDRI, &refused_fd, &refused_driver, &refused_device));
    assert(!DRI2Authenticate(screen, 31) && !auths && !created);
    assert(DRI2CreateDrawable(&screen->pixmap.drawable) == BadAccess);
    s->exa = &exa;
    driver_name[0] = device_name[0] = '!';
    int fd = -1; const char *dn = NULL, *dev = NULL;
    assert(DRI2Connect(screen, DRI2DriverDRI, &fd, &dn, &dev));
    assert(fd == 73 && !strcmp(dn, "storage") && !strcmp(dev, "native-primary"));
    assert(!DRI2Connect(screen, DRI2DriverVDPAU, &fd, &dn, &dev));
    assert(DRI2Authenticate(screen, 31) && !DRI2Authenticate(screen, 32) && auths == 2);
    DrawablePtr draw = &screen->pixmap.drawable;
    assert(!DRI2CreateDrawable(draw) && !DRI2CreateDrawable(draw) && screen->pixmap.refcnt == 2);
    DRI2DestroyDrawable(draw); assert(screen->pixmap.refcnt == 2);
    unsigned a[] = {DRI2BufferBackLeft}; int w = -1, h = -1, count = -1;
    DRI2BufferPtr *b = DRI2GetBuffers(draw, &w, &h, a, 1, &count);
    assert(b && count == 2 && w == 64 && h == 32 && created == 2);
    unsigned back_name = b[0]->name, front_name = b[1]->name, baseline = live;
    b = DRI2GetBuffers(draw, &w, &h, a, 1, &count);
    assert(b && created == 2 && live == baseline);
    BoxRec box = {0,0,64,32}; RegionRec region; REGION_INIT(screen, &region, &box, 1);
    for (unsigned cut = 1; cut <= 4; cut++) {
        unsigned replacement[] = {DRI2BufferDepth, DRI2BufferStencil};
        unsigned before = live;
        fail_at = attempts + cut;
        DRI2BufferPtr *next = DRI2GetBuffers(draw, &w, &h, replacement, 2, &count); fail_at = 0;
        if (!next) {
            assert(b[0]->name == back_name && b[1]->name == front_name && live == before);
            assert(!DRI2CopyRegion(draw, &region, DRI2BufferFrontLeft, DRI2BufferBackLeft));
        }
        b = DRI2GetBuffers(draw, &w, &h, a, 1, &count); assert(b && live == baseline);
        back_name = b[0]->name; front_name = b[1]->name;
    }
    unsigned duplicate[] = {DRI2BufferBackLeft, DRI2BufferBackLeft};
    assert(!DRI2GetBuffers(draw, &w, &h, duplicate, 2, &count));
    unsigned formatted[] = {DRI2BufferBackLeft, 16};
    b = DRI2GetBuffersWithFormat(draw, &w, &h, formatted, 1, &count);
    assert(b && count == 2 && b[0]->format == 16 && b[1]->format == 16);
    /* A retained native attachment owns a drawable reference and never
     * exposes driver pointers. Every failed allocation leaves the caller's
     * output unchanged and unwinds only the reference it acquired. */
    struct xddx_dri2_present image = {.token = 0xabcdef};
    for (unsigned cut = 1; cut <= 4; cut++) {
        fail_at = attempts + cut;
        assert(xddx_dri2_present_acquire(draw, 24, &image) == BadAlloc);
        fail_at = 0;
        assert(image.token == 0xabcdef && live == baseline);
    }
    assert(xddx_dri2_present_acquire(NULL, 24, &image) == BadAccess);
    s->open = false;
    assert(xddx_dri2_present_acquire(draw, 24, &image) == BadAccess);
    s->open = true;
    assert(!xddx_dri2_present_acquire(draw, 24, &image));
    assert(image.token && image.name && image.pitch == 256 && image.cpp == 4 &&
           image.format == 24 && image.width == 64 && image.height == 32);
    unsigned token = image.token;
    assert(xddx_dri2_present_acquire(draw, 24, &image) == BadAccess && image.token == token);
    unsigned same[] = {DRI2BufferBackLeft, 24};
    b = DRI2GetBuffersWithFormat(draw, &w, &h, same, 1, &count);
    assert(b && count == 2 && b[0]->name == image.name);
    assert(!DRI2GetBuffersWithFormat(draw, &w, &h, formatted, 1, &count));
    assert(!DRI2GetBuffers(draw, &w, &h, a, 1, &count));
    assert(!xddx_dri2_present_copy(draw, token));
    DrawableRec replacement = *draw;
    assert(xddx_dri2_present_copy(&replacement, token) == BadMatch);
    assert(xddx_dri2_present_copy(NULL, token) == BadValue);
    draw->width++;
    assert(xddx_dri2_present_copy(draw, token) == BadMatch);
    assert(!DRI2GetBuffersWithFormat(draw, &w, &h, same, 1, &count));
    draw->width--;
    draw->depth = 16;
    assert(xddx_dri2_present_copy(draw, token) == BadMatch);
    assert(!DRI2GetBuffersWithFormat(draw, &w, &h, same, 1, &count));
    draw->depth = 24; draw->bitsPerPixel = 16;
    assert(xddx_dri2_present_copy(draw, token) == BadMatch);
    assert(!DRI2GetBuffersWithFormat(draw, &w, &h, same, 1, &count));
    draw->bitsPerPixel = 32;
    master = 0;
    assert(xddx_dri2_present_copy(draw, token) == BadAccess);
    master = 1; scrn.vtSema = FALSE;
    assert(xddx_dri2_present_copy(draw, token) == BadAccess);
    scrn.vtSema = TRUE; instance.state = XDDX_BORROWED_3D;
    assert(xddx_dri2_present_copy(draw, token) == BadAccess);
    instance.state = XDDX_ACTIVE;
    DRI2DestroyDrawable(draw); /* only the presenter's reference remains */
    assert(screen->pixmap.refcnt > 1 && !xddx_dri2_present_copy(draw, token));
    assert(!xddx_dri2_present_release(screen, token));
    assert(xddx_dri2_present_release(screen, token) == BadValue && screen->pixmap.refcnt == 1);
    assert(xddx_dri2_present_copy(draw, token) == BadValue);
    assert(!xddx_dri2_present_acquire(draw, 24, &image) && image.token > token);
    token = image.token;
    instance.fault = "lost";
    assert(xddx_dri2_present_copy(draw, token) == BadAccess);
    xddx_dri2_invalidate(screen); /* cancellation remains possible after loss */
    assert(xddx_dri2_present_release(screen, token) == BadValue && screen->pixmap.refcnt == 1);
    instance.fault = NULL;
    assert(!DRI2CreateDrawable(draw));
    assert(DRI2GetBuffers(draw, &w, &h, a, 1, &count));
    assert(DRI2CopyRegion(draw, &region, DRI2BufferFrontLeft, DRI2BufferDepth) == BadMatch);
    master = 0; unsigned before = copied;
    assert(!DRI2GetBuffers(draw, &w, &h, a, 1, &count));
    assert(DRI2CopyRegion(draw, &region, DRI2BufferFrontLeft, DRI2BufferBackLeft) == BadAccess && copied == before);
    master = 1; scrn.vtSema = FALSE; assert(!DRI2Authenticate(screen, 31)); scrn.vtSema = TRUE;
    instance.state = XDDX_AWAY; assert(!DRI2GetBuffers(draw, &w, &h, a, 1, &count)); instance.state = XDDX_ACTIVE;
    assert(!xddx_dri2_present_acquire(draw, 24, &image) && image.token > token);
    token = image.token;
    /* fx-gpumerge round 4 (lead decision 5): a latched fault retains the screen's DRI2 records and buffers, as EXA
     * retains a faulted driver's objects; the close after the owner's recovery releases them. */
    { struct xddx_dri2 *kept = s->dri2; unsigned c0 = created, d0 = destroyed, refs = screen->pixmap.refcnt;
      instance.fault = "lost"; DRI2CloseScreen(screen);
      assert(s->dri2 == kept && created == c0 && destroyed == d0 && screen->pixmap.refcnt == refs && refs > 1);
      instance.fault = NULL; }
    DRI2CloseScreen(screen); assert(!s->dri2 && created == destroyed);
    assert(screen->pixmap.refcnt == 1);
    assert(DRI2ScreenInit(screen, &info));
    assert(!xddx_dri2_present_acquire(draw, 24, &image) && image.token > token);
    assert(xddx_dri2_present_copy(draw, token) == BadValue);
    DRI2CloseScreen(screen); assert(created == destroyed && screen->pixmap.refcnt == 1);
    REGION_UNINIT(screen, &region);
    xddx_objects_screen_fini(screen); xddx_objects_reset(); xddx_free_all(); assert(!live);
    puts("DRI2 native storage: metadata, references, OOM/reuse, retained attachments, stale tokens, master/VT/loss, fault retention and teardown PASS");
    return 0;
}
