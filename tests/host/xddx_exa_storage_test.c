/* Native EXA storage invariants with independent byte-pattern checks.
 * The storage driver models memory, never Radeon hardware/admission.
 * SPDX-License-Identifier: MIT */
#include "xddx_objects.h"
#include "xddx_fb.h"
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

static struct xddx instance;
static ScrnInfoRec scrn;
static unsigned live, attempts, fail_at, bos, maps, unmaps, uploads, downloads;
static Bool map_ok = TRUE, upload_ok = TRUE, download_ok = TRUE, create_ok = TRUE;
struct buffer { unsigned char *bytes; int pitch, index; };
static void *allocate(void *ctx, size_t n)
{ (void)ctx; if (++attempts == fail_at) return NULL; void *p = calloc(1, n); if (p) live++; return p; }
static void release(void *ctx, void *p, size_t n)
{ (void)ctx; (void)n; assert(p && live); live--; free(p); }
static const struct xddx_services services = {.alloc = allocate, .free = release};
static struct buffer *buffer(PixmapPtr p) { return exaGetPixmapDriverPrivate(p); }
static void *create(ScreenPtr screen, int w, int h, int depth, int usage, int bpp, int *pitch)
{
    (void)screen; (void)depth; (void)usage;
    if (!create_ok) return NULL;
    struct buffer *b = xcalloc(1, sizeof(*b));
    if (!b) return NULL;
    b->pitch = *pitch = ((w * bpp + 255) / 256) * 32;
    if (w && h && !(b->bytes = xcalloc(h, b->pitch))) { xfree(b); return NULL; }
    bos++; return b;
}
static void destroy(ScreenPtr screen, void *private)
{ (void)screen; struct buffer *b = private; assert(bos); bos--; xfree(b->bytes); xfree(b); }
static Bool offscreen(PixmapPtr p) { return buffer(p) && buffer(p)->bytes; }
static Bool prepare(PixmapPtr p, int index)
{
    assert(buffer(p) && !p->devPrivate.ptr);
    if (!map_ok) return FALSE;
    p->devPrivate.ptr = buffer(p)->bytes; p->devKind = buffer(p)->pitch;
    maps++; buffer(p)->index = index; return TRUE;
}
static void finish(PixmapPtr p, int index)
{ assert(buffer(p) && index == buffer(p)->index); unmaps++; p->devPrivate.ptr = NULL; }
static Bool upload(PixmapPtr p, int x, int y, int w, int h, char *src, int pitch)
{
    assert(!x && !y); uploads++; if (!upload_ok) return FALSE;
    for (int row = 0; row < h; row++) memcpy(buffer(p)->bytes + row * buffer(p)->pitch,
        src + row * pitch, (unsigned)w * p->drawable.bitsPerPixel / 8);
    return TRUE;
}
static Bool download(PixmapPtr p, int x, int y, int w, int h, char *dst, int pitch)
{
    assert(!x && !y); downloads++; if (!download_ok) return FALSE;
    for (int row = 0; row < h; row++) memcpy(dst + row * pitch,
        buffer(p)->bytes + row * buffer(p)->pitch, (unsigned)w * p->drawable.bitsPerPixel / 8);
    return TRUE;
}
static Bool solid_prepare(PixmapPtr p, int alu, Pixel mask, Pixel value)
{ (void)p; (void)alu; (void)mask; (void)value; return TRUE; }
static void solid(PixmapPtr p, int a, int b, int c, int d)
{ (void)p; (void)a; (void)b; (void)c; (void)d; }
static void done(PixmapPtr p) { (void)p; }
static Bool copy_prepare(PixmapPtr a, PixmapPtr b, int x, int y, int alu, Pixel mask)
{ (void)a; (void)b; (void)x; (void)y; (void)alu; (void)mask; return TRUE; }
static void copy(PixmapPtr p, int a, int b, int c, int d, int w, int h)
{ (void)p; (void)a; (void)b; (void)c; (void)d; (void)w; (void)h; }
static void wait(ScreenPtr s, int marker) { (void)s; (void)marker; }
static ExaDriverRec exa = {.exa_major = EXA_VERSION_MAJOR, .exa_minor = EXA_VERSION_MINOR,
    .flags = EXA_OFFSCREEN_PIXMAPS | EXA_HANDLES_PIXMAPS | EXA_MIXED_PIXMAPS | EXA_SUPPORTS_PREPARE_AUX,
    .pixmapOffsetAlign = 4096, .pixmapPitchAlign = 32, .maxX = 8192, .maxY = 8192,
    .PrepareSolid = solid_prepare, .Solid = solid, .DoneSolid = done,
    .PrepareCopy = copy_prepare, .Copy = copy, .DoneCopy = done, .WaitMarker = wait,
    .CreatePixmap2 = create, .DestroyPixmap = destroy, .PixmapIsOffscreen = offscreen,
    .PrepareAccess = prepare, .FinishAccess = finish, .UploadToScreen = upload, .DownloadFromScreen = download};
static ScreenPtr setup(void)
{
    memset(&instance, 0, sizeof(instance)); instance.sv = &services; instance.state = XDDX_ACTIVE;
    xddx_current = &instance;
    struct xddx_screen *s = &instance.screens[0];
    s->scrn = &scrn; scrn.scrnIndex = 0; scrn.vtSema = TRUE;
    s->screen.myNum = 0; s->screen.totalPixmapSize = sizeof(PixmapRec);
    s->screen.CreatePixmap = fbCreatePixmap; s->screen.DestroyPixmap = fbDestroyPixmap;
    s->screen.ModifyPixmapHeader = miModifyPixmapHeader;
    s->screen.pixmap.drawable = (DrawableRec){.type = DRAWABLE_PIXMAP, .pScreen = &s->screen,
        .width = 16, .height = 8, .depth = 24, .bitsPerPixel = 32};
    s->screen.pixmap.devKind = 64; s->screen.pixmap.refcnt = 1;
    instance.current = s; xf86Screens[0] = &scrn; screenInfo.screens[0] = &s->screen;
    return &s->screen;
}
static void teardown(ScreenPtr s)
{
    exaDriverFini(s);
    assert(!instance.screens[0].exa && !bos);
    assert(s->CreatePixmap == fbCreatePixmap && s->DestroyPixmap == fbDestroyPixmap);
    xddx_objects_screen_fini(s); xddx_objects_reset(); xddx_free_all();
    assert(!live); xddx_current = NULL;
}
static void pattern(PixmapPtr p, Bool write)
{
    assert(p->devPrivate.ptr);
    for (unsigned y = 0; y < p->drawable.height; y++)
        for (unsigned x = 0; x < p->drawable.width * 4u; x++) {
            unsigned char *v = (unsigned char *)p->devPrivate.ptr + y * p->devKind + x;
            unsigned char expected = (unsigned char)(x * 17u + y * 37u);
            if (write) *v = expected; else assert(*v == expected);
        }
}
int main(void)
{
    ScreenPtr s = setup();
    assert(exaDriverInit(s, &exa));
    PixmapPtr p = s->CreatePixmap(s, 13, 7, 24, 0); assert(p && !exaPixmapIsOffscreen(p));
    assert(xddx_exa_prepare_access(p, EXA_PREPARE_DEST)); pattern(p, TRUE);
    exaFinishAccess(&p->drawable, EXA_PREPARE_DEST); assert(!p->devPrivate.ptr);
    upload_ok = FALSE; exaMoveInPixmap(p); assert(!exaPixmapIsOffscreen(p)); upload_ok = TRUE;
    assert(xddx_exa_prepare_access(p, EXA_PREPARE_SRC)); pattern(p, FALSE);
    exaFinishAccess(&p->drawable, EXA_PREPARE_SRC);
    exaMoveInPixmap(p); assert(exaPixmapIsOffscreen(p) && !p->devPrivate.ptr && p->devKind == 64);
    unsigned before = maps;
    assert(xddx_exa_prepare_access(p, EXA_PREPARE_SRC));
    assert(xddx_exa_prepare_access(p, EXA_PREPARE_DEST) && maps == before + 1);
    pattern(p, FALSE); assert(!s->DestroyPixmap(p));
    exaDriverFini(s); assert(instance.screens[0].exa == &exa);
    exaFinishAccess(&p->drawable, EXA_PREPARE_DEST); assert(p->devPrivate.ptr);
    instance.fault = "injected_after_prepare";
    exaFinishAccess(&p->drawable, EXA_PREPARE_SRC); assert(!p->devPrivate.ptr && maps == unmaps);
    assert(!xddx_exa_prepare_access(p, EXA_PREPARE_SRC)); instance.fault = NULL;
    for (unsigned away = 0; away < 2; away++) {
        instance.state = away ? XDDX_AWAY : XDDX_BORROWED_3D;
        assert(!xddx_exa_prepare_access(p, EXA_PREPARE_SRC));
        unsigned old_bos = bos; exaMoveOutPixmap(p); assert(bos == old_bos);
    }
    instance.state = XDDX_ACTIVE;
    map_ok = FALSE; download_ok = FALSE;
    assert(!xddx_exa_prepare_access(p, EXA_PREPARE_SRC) && exaPixmapIsOffscreen(p));
    download_ok = TRUE;
    assert(xddx_exa_prepare_access(p, EXA_PREPARE_SRC) && !exaPixmapIsOffscreen(p)); pattern(p, FALSE);
    exaFinishAccess(&p->drawable, EXA_PREPARE_SRC); map_ok = TRUE;
    exaMoveInPixmap(p); assert(exaPixmapIsOffscreen(p));
    assert(!xddx_fb_fill(p, NULL, 1, 2, 4, 3, 0xabcdef, GXcopy, 0xffffff));
    assert(!p->devPrivate.ptr && maps == unmaps);
    assert(xddx_exa_prepare_access(p, EXA_PREPARE_SRC));
    for (unsigned y = 2; y < 5; y++)
        for (unsigned x = 1; x < 5; x++)
            assert((((uint32_t *)((char *)p->devPrivate.ptr + y * p->devKind))[x] & 0xffffff) == 0xabcdef);
    exaFinishAccess(&p->drawable, EXA_PREPARE_SRC);
    p->refcnt++; assert(s->DestroyPixmap(p) && p->refcnt == 1 && buffer(p));
    assert(s->DestroyPixmap(p));
    /* Six distinct driver mappings use distinct slots. A seventh refuses
     * without changing an existing mapping; destruction also refuses. */
    PixmapPtr slots[7];
    for (unsigned i = 0; i < 7; i++) {
        slots[i] = s->CreatePixmap(s, 8, 4, 24, 0); assert(slots[i]);
        exaMoveInPixmap(slots[i]); assert(exaPixmapIsOffscreen(slots[i]));
        assert(xddx_exa_prepare_access(slots[i], EXA_PREPARE_DEST) == (i < 6));
    }
    for (unsigned i = 0; i < 7; i++) {
        if (i < 6) exaFinishAccess(&slots[i]->drawable, EXA_PREPARE_DEST);
        assert(s->DestroyPixmap(slots[i]));
    }
    unsigned char external[128]; memset(external, 0x5a, sizeof(external));
    p = GetScratchPixmapHeader(s, 8, 4, 24, 32, 32, external); assert(p);
    assert(!exaPixmapIsOffscreen(p) && xddx_exa_prepare_access(p, EXA_PREPARE_DEST));
    ((unsigned char *)p->devPrivate.ptr)[0] = 0x31;
    exaFinishAccess(&p->drawable, EXA_PREPARE_DEST);
    FreeScratchPixmapHeader(p); FreeScratchPixmapsForScreen(0);
    assert(external[0] == 0x31);
    assert(uploads >= 2 && downloads >= 2 && maps == unmaps);
    teardown(s);
    /* Every allocation cut during root registration and managed creation
     * returns its original live-object count, including DIX private OOM. */
    for (unsigned cut = 1; cut <= 12; cut++) {
        s = setup(); fail_at = attempts + cut;
        Bool registered = exaDriverInit(s, &exa); fail_at = 0;
        if (registered) {
            unsigned baseline = live, base_bos = bos;
            exa.flags &= ~EXA_MIXED_PIXMAPS;
            for (unsigned nth = 1; nth <= 12; nth++) {
                fail_at = attempts + nth; p = s->CreatePixmap(s, 16, 4, 24, 0); fail_at = 0;
                if (p) assert(s->DestroyPixmap(p));
                assert(live == baseline && bos == base_bos);
            }
            exa.flags |= EXA_MIXED_PIXMAPS;
        }
        teardown(s);
    }
    puts("EXA storage: driver/mixed lifetimes, byte-preserving migration, nested CPU access, VT/loss/OOM and teardown PASS");
    return 0;
}
