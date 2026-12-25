/* Pinned DIX/FB lifetimes on the real shared heap, no GEM success stubs.
 * SPDX-License-Identifier: MIT */
#include "xddx_objects.h"
#include "intel_ddx_model.h"
#include <limits.h>
static struct model chip;
static int storage_key, pointer_key, keys[256];
static unsigned initialized, deleted;
static const uint32_t cookie = 0xc1a0babe;
static void private_init(CallbackListPtr *list, pointer data, pointer call)
{
    (void)list; (void)data;
    PrivateCallbackRec *c = call;
    uint32_t *value = *c->value;
    assert(c->key == &storage_key && value && !*value);
    *value = cookie; initialized++;
}
static void private_delete(CallbackListPtr *list, pointer data, pointer call)
{
    (void)list; (void)data;
    PrivateCallbackRec *c = call;
    assert(c->key == &storage_key && *(uint32_t *)*c->value == cookie);
    deleted++;
}
static struct xddx *open_port(bool enter)
{
    init(&chip);
    struct xddx_services sv = services(&chip);
    /* The port keeps the service record; static lifetime is mandatory. */
    static struct xddx_services saved;
    saved = sv;
    struct xddx_pci pci = {.vendor=0x8086, .device=0x7121,
        .bar0=FB_PHYS, .bar={FB_PHYS, REG_PHYS}, .bar_bytes={APERTURE, REGS}};
    struct xddx *p = NULL;
    assert(intel_ddx_open(&pci, &saved, NULL, 0, &p) == 0);
    if (enter) {
        assert(intel_ddx_enter(p, &(struct xddx_layout){16,16,640}, &(struct xddx_mode){640,480,60}) == 0);
    } else {
        ScreenPtr s = &p->screens[0].screen;
        s->myNum = 0; s->totalPixmapSize = sizeof(PixmapRec);
        s->CreatePixmap = fbCreatePixmap; s->DestroyPixmap = fbDestroyPixmap;
        s->ModifyPixmapHeader = miModifyPixmapHeader;
        screenInfo.screens[0] = s;
        p->alloc_owner = 1;
    }
    return p;
}
static void finish(struct xddx *p)
{
    assert(intel_ddx_destroy(p) == 0);
    assert(!storage_key && !pointer_key);
    for (unsigned n = 0; n < 256; n++) assert(!keys[n]);
    fini(&chip);
}
static void pixels(void)
{
    struct xddx *p = open_port(true);
    ScreenPtr s = &p->current->screen;
    PixmapPtr frame = s->GetScreenPixmap(s);
    XF86VideoAdaptorPtr *adaptors = (void *)(uintptr_t)1;
    assert(!xf86XVListGenericAdaptors(p->current->scrn, &adaptors) && !adaptors);
    assert(frame->drawable.pScreen == s && frame->drawable.width == 640);
    assert(frame->drawable.height == 480 && frame->drawable.depth == 16);
    /* fx-intelops round 6 (R5-3): i810 with HAVE_DRI1 gives a 640-wide
     * screen the pitch 1024 of i810_pitches (xf86Mode.c 1366-1372). */
    assert(intel_ddx_display_width(p) == 1024);
    assert(frame->drawable.bitsPerPixel == 16 && frame->devKind == 2048);
    unsigned live = chip.live;
    const int depths[] = {1,4,8,15,16,24,32};
    for (unsigned n = 0; n < sizeof(depths)/sizeof(depths[0]); n++) {
        int bpp = BitsPerPixel(depths[n]);
        PixmapPtr a = s->CreatePixmap(s, 13, 7, depths[n], 17);
        PixmapPtr b = s->CreatePixmap(s, 13, 7, depths[n], 0);
        assert(a && b && a->refcnt == 1 && a->usage_hint == 17);
        assert(a->drawable.type == DRAWABLE_PIXMAP && a->drawable.pScreen == s);
        assert(a->drawable.width == 13 && a->drawable.height == 7);
        assert(a->devKind == ((13 * bpp + 31) / 32) * 4);
        assert(a->drawable.serialNumber != b->drawable.serialNumber);
        memset(a->devPrivate.ptr, 0xa5, (size_t)a->devKind * 7);
        memset(b->devPrivate.ptr, 0x5a, (size_t)b->devKind * 7);
        assert(*(uint8_t *)a->devPrivate.ptr == 0xa5);
        assert(*(uint8_t *)b->devPrivate.ptr == 0x5a);
        a->refcnt++;
        assert(s->DestroyPixmap(a) && a->refcnt == 1);
        assert(*(uint8_t *)a->devPrivate.ptr == 0xa5);
        assert(s->DestroyPixmap(a) && s->DestroyPixmap(b));
    }
    assert(chip.live == live);
    assert(!s->CreatePixmap(s, -1, 1, 16, 0));
    assert(!s->CreatePixmap(s, INT_MAX, 1, 16, 0));
    assert(!s->CreatePixmap(s, 1, -1, 16, 0));
    assert(!s->CreatePixmap(s, 1, INT_MAX, 16, 0));
    assert(!s->CreatePixmap(s, 1, 1, 0, 0));
    assert(!s->CreatePixmap(s, 1, 1, 33, 0));
    assert(!s->CreatePixmap(s, 32767, 32767, 32, 0));
    assert(!fbCreatePixmapBpp(s, 10, 10, 16, 8, 0));
    assert(!fbCreatePixmapBpp(s, 10, 10, 16, 17, 0));
    assert(!AllocatePixmap(s, -1));
    assert(!PixmapBytePad(INT_MAX, 32) && !PixmapBytePad(-1, 16));
    uint8_t external[128] = {0};
    PixmapPtr a = fbCreatePixmapBpp(s, 8, 4, 24, 24, 0);
    assert(a && a->devKind == 24);
    assert(s->ModifyPixmapHeader(a, 8, 4, 24, 24, 24, external));
    *(uint8_t *)a->devPrivate.ptr = 0x37;
    PixmapRec before = *a;
    assert(!s->ModifyPixmapHeader(a, INT_MAX, 4, 24, 24, 24, external));
    assert(!memcmp(a, &before, sizeof(before)));
    assert(!s->ModifyPixmapHeader(a, 8, 4, 24, 24, 1, external));
    assert(!memcmp(a, &before, sizeof(before)));
    assert(s->ModifyPixmapHeader(a, -1, -1, 16, -1, -1, NULL));
    assert(a->drawable.depth == 16 && a->drawable.bitsPerPixel == 16 && a->devKind == 16);
    assert(s->DestroyPixmap(a) && external[0] == 0x37);
    /* External/framebuffer pointers survive end-of-generation cleanup. */
    frame->devPrivate.ptr = chip.fb;
    chip.fb[0] = 0x92;
    assert(s->DestroyPixmap(frame) && frame->refcnt == 0 && frame->devPrivate.ptr == chip.fb);
    assert(!s->DestroyPixmap(frame));
    assert(intel_ddx_close(p) == 0 && chip.fb[0] == 0x92);
    finish(p);
}
static void scratch(void)
{
    struct xddx *p = open_port(false); ScreenPtr s = &p->screens[0].screen;
    uint8_t bits[256];
    unsigned live = chip.live;
    PixmapPtr a = GetScratchPixmapHeader(s, 8, 8, 16, 16, 16, bits);
    assert(a && a->drawable.width == 8 && a->devPrivate.ptr == bits);
    FreeScratchPixmapHeader(a);
    assert(s->pScratchPixmap == a && !a->devPrivate.ptr);
    PixmapPtr b = GetScratchPixmapHeader(s, 4, 4, 16, 16, 8, bits);
    assert(b == a && !s->pScratchPixmap && b->drawable.width == 4 && b->devKind == 8);
    a = GetScratchPixmapHeader(s, 4, 4, 16, 16, 8, bits);
    assert(a && a != b);
    FreeScratchPixmapHeader(a); FreeScratchPixmapHeader(b);
    assert(s->pScratchPixmap == a);
    assert(!GetScratchPixmapHeader(s, INT_MAX, 4, 16, 16, 8, bits));
    assert(!s->pScratchPixmap && chip.live == live);
    a = GetScratchPixmapHeader(s, 8, 8, 16, 16, 16, bits);
    assert(a); FreeScratchPixmapHeader(a);
    FreeScratchPixmapsForScreen(0);
    assert(!s->pScratchPixmap && chip.live == live);
    FreeScratchPixmapsForScreen(0);
    finish(p);
}
static void privates(void)
{
    struct xddx *p = open_port(false); ScreenPtr s = &p->screens[0].screen;
    initialized = deleted = 0;
    assert(dixRequestPrivate(&storage_key, sizeof(uint32_t)));
    assert(dixRegisterPrivateInitFunc(&storage_key, private_init, NULL));
    assert(dixRegisterPrivateDeleteFunc(&storage_key, private_delete, NULL));
    PixmapPtr a = fbCreatePixmap(s, 10, 10, 16, 0);
    assert(a);
    uint32_t *v = dixLookupPrivate(&a->devPrivates, &storage_key);
    assert(v && *v == cookie && initialized == 1);
    assert(*dixAllocatePrivate(&a->devPrivates, &storage_key) == v && initialized == 1);
    assert(dixSetPrivate(&a->devPrivates, &pointer_key, s));
    for (unsigned n = 0; n < 200; n++) assert(dixSetPrivate(&a->devPrivates, &keys[n], &keys[n]));
    assert(dixLookupPrivate(&a->devPrivates, &storage_key) == v);
    for (unsigned n = 0; n < 200; n++) assert(dixLookupPrivate(&a->devPrivates, &keys[n]) == &keys[n]);
    int bad = -1, fake = storage_key;
    assert(!dixRequestPrivate(NULL, 1) && !dixRequestPrivate(&bad, 1));
    assert(!dixSetPrivate(&a->devPrivates, &fake, s));
    assert(!dixLookupPrivate(NULL, &storage_key));
    /* Exhaust the original 255 usable keys, then refuse without corruption. */
    unsigned n = 200;
    while (n < 256 && dixRequestPrivate(&keys[n], 0)) n++;
    assert(n == 253 && !keys[253]);
    assert(dixLookupPrivateOffset(RT_PIXMAP) == offsetof(PixmapRec, devPrivates));
    assert(dixLookupPrivateOffset(RT_GC) == offsetof(GC, devPrivates));
    assert(dixLookupPrivateOffset(1 | RC_DRAWABLE) == -1);
    assert(dixRegisterPrivateOffset(32, 72) && dixLookupPrivateOffset(32) == 72);
    assert(dixRegisterPrivateOffset(100, 24) && dixLookupPrivateOffset(100) == 24);
    assert(!dixRegisterPrivateOffset(4096, 1) && dixLookupPrivateOffset(4096) == -1);
    assert(fbDestroyPixmap(a) && deleted == 1);
    finish(p);
    /* A reused key has no stale size or callbacks from the last instance. */
    p = open_port(false); s = &p->screens[0].screen;
    assert(dixSetPrivate(&s->devPrivates, &storage_key, s));
    assert(dixLookupPrivate(&s->devPrivates, &storage_key) == s && initialized == 1);
    finish(p); assert(deleted == 1);
}
static CallbackListPtr callbacks;
static unsigned called[4];
static void callback(CallbackListPtr *list, pointer data, pointer call)
{
    unsigned n = (unsigned)(uintptr_t)data;
    called[n]++;
    if (n == 3) {
        assert(DeleteCallback(list, callback, (pointer)(uintptr_t)1));
        assert(!DeleteCallback(list, callback, (pointer)(uintptr_t)1));
        DeleteCallbackList(list); /* Deferred until this dispatch exits. */
    }
    (void)call;
}
static void callback_mutation(void)
{
    struct xddx *p = open_port(false);
    memset(called, 0, sizeof(called));
    for (unsigned n = 1; n <= 3; n++) assert(AddCallback(&callbacks, callback, (pointer)(uintptr_t)n));
    CallCallbacks(&callbacks, NULL);
    assert(!callbacks && called[3] == 1 && called[2] == 1 && !called[1]);
    finish(p);
}
static unsigned nested;
static void recursive_callback(CallbackListPtr *list, pointer data, pointer call)
{
    (void)call;
    unsigned n = (unsigned)(uintptr_t)data;
    called[n]++;
    if (n == 2 && !nested) {
        nested++;
        assert(DeleteCallback(list, recursive_callback, (pointer)(uintptr_t)1));
        CallCallbacks(list, NULL);
    }
}
static void recursive_callbacks(void)
{
    struct xddx *p = open_port(false);
    memset(called, 0, sizeof(called)); nested = 0;
    assert(AddCallback(&callbacks, recursive_callback, (pointer)(uintptr_t)1));
    assert(AddCallback(&callbacks, recursive_callback, (pointer)(uintptr_t)2));
    CallCallbacks(&callbacks, NULL);
    assert(called[2] == 2 && !called[1]);
    DeleteCallbackList(&callbacks);
    finish(p);
}
static void failure_atomic(void)
{
    struct xddx *p = open_port(false); ScreenPtr s = &p->screens[0].screen;
    PixmapPtr a = fbCreatePixmap(s, 4, 4, 16, 0); assert(a);
    assert(dixRequestPrivate(&storage_key, sizeof(uint32_t)));
    /* Array allocation succeeds but requested storage allocation fails. */
    chip.fail_alloc = (int)chip.allocations + 2;
    assert(!dixLookupPrivate(&a->devPrivates, &storage_key));
    chip.fail_alloc = 0;
    uint32_t *value = dixLookupPrivate(&a->devPrivates, &storage_key);
    assert(value && !*value); *value = cookie;
    for (unsigned n = 0; n < 13; n++) assert(dixSetPrivate(&a->devPrivates, &keys[n], &keys[n]));
    /* Key 16 needs a table resize; its failed allocation retains all slots. */
    assert(dixSetPrivate(&a->devPrivates, &pointer_key, p));
    PrivateRec *before = a->devPrivates;
    chip.fail_alloc = (int)chip.allocations + 1;
    assert(!dixSetPrivate(&a->devPrivates, &keys[13], &keys[13]));
    assert(a->devPrivates == before && dixLookupPrivate(&a->devPrivates, &storage_key) == value);
    assert(*value == cookie && dixLookupPrivate(&a->devPrivates, &pointer_key) == p);
    chip.fail_alloc = 0;
    assert(dixSetPrivate(&a->devPrivates, &keys[13], &keys[13]));
    assert(dixRegisterPrivateOffset(20, 15));
    chip.fail_alloc = (int)chip.allocations + 1;
    assert(!dixRegisterPrivateOffset(100, 16));
    assert(dixLookupPrivateOffset(20) == 15 && dixLookupPrivateOffset(100) == -1);
    chip.fail_alloc = 0;
    assert(dixRegisterPrivateOffset(100, 16));
    finish(p);
}
static void generations(void)
{
    struct xddx *p = open_port(true);
    initialized = deleted = 0;
    assert(dixRequestPrivate(&storage_key, sizeof(uint32_t)));
    assert(dixRegisterPrivateInitFunc(&storage_key, private_init, NULL));
    assert(dixRegisterPrivateDeleteFunc(&storage_key, private_delete, NULL));
    const struct xddx_layout layouts[] = {
        {8,8,640}, {16,15,640}, {16,16,640}, {24,24,640},
        {8,8,704}, {16,15,704}, {16,16,704}, {24,24,704}
    };
    for (unsigned n = 0; n < sizeof(layouts)/sizeof(layouts[0]); n++) {
        chip.cpp = layouts[n].bpp / 8;
        assert(intel_ddx_enter(p, &layouts[n], &(struct xddx_mode){640,480,60}) == 0);
        ScreenPtr s = &p->current->screen;
        assert(dixLookupPrivate(&s->devPrivates, &storage_key));
        assert(dixLookupPrivate(&s->pixmap.devPrivates, &storage_key));
        PixmapPtr a = fbCreatePixmap(s, 4, 4, 16, 0); assert(a);
        assert(dixLookupPrivate(&a->devPrivates, &storage_key));
        assert(intel_ddx_close(p) == 0);
        assert(!s->devPrivates && !s->pixmap.devPrivates && !p->screens[s->myNum].pixmaps);
        assert(storage_key && initialized == (n + 1) * 3 && deleted == initialized);
    }
    finish(p);
}
static bool scenario(struct xddx *p)
{
    ScreenPtr s = &p->screens[0].screen;
    if (!dixRequestPrivate(&storage_key, sizeof(uint32_t)) ||
        !dixRegisterPrivateInitFunc(&storage_key, private_init, NULL) ||
        !dixRegisterPrivateDeleteFunc(&storage_key, private_delete, NULL)) return false;
    PixmapPtr a = fbCreatePixmap(s, 13, 7, 16, 0);
    if (!a) return false;
    if (!dixLookupPrivate(&a->devPrivates, &storage_key) ||
        !dixSetPrivate(&a->devPrivates, &pointer_key, s)) return false;
    for (unsigned n = 0; n < 40; n++)
        if (!dixSetPrivate(&a->devPrivates, &keys[n], &keys[n])) return false;
    if (!dixRegisterPrivateOffset(20, 15) || !dixRegisterPrivateOffset(70, 16)) return false;
    uint8_t bits[256];
    PixmapPtr b = GetScratchPixmapHeader(s, 8, 8, 16, 16, 16, bits);
    if (!b) return false;
    FreeScratchPixmapHeader(b);
    /* Leave both pixmaps, one with an extra reference, to generation cleanup. */
    a->refcnt++;
    return true;
}
static void allocation_failures(void)
{
    struct xddx *p = open_port(false);
    unsigned base = chip.allocations;
    assert(scenario(p));
    unsigned count = chip.allocations - base;
    finish(p);
    for (unsigned ordinal = 1; ordinal <= count; ordinal++) {
        p = open_port(false); chip.fail_alloc = (int)(chip.allocations + ordinal);
        assert(!scenario(p));
        chip.fail_alloc = 0;
        /* Retry a failed slot without discarding its existing table. */
        PixmapPtr a = fbCreatePixmap(&p->screens[0].screen, 4, 4, 16, 0);
        assert(a && dixSetPrivate(&a->devPrivates, &pointer_key, p));
        assert(dixLookupPrivate(&a->devPrivates, &pointer_key) == p);
        finish(p);
        p = open_port(false); assert(scenario(p)); finish(p);
    }
    printf("xddx objects: %u allocation ordinals, retry and reopen PASS\n", count);
}
int main(void)
{
    pixels(); scratch(); privates(); callback_mutation(); recursive_callbacks();
    failure_atomic(); generations(); allocation_failures();
    puts("xddx CPU pixmap/private/callback lifetime PASS"); return 0;
}
