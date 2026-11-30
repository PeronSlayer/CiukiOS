/* Pinned EXA source helpers: render eligibility, memory records and refusal.
 * Fixture pixmap services are not a native EXA/DRM rendering provider.
 * SPDX-License-Identifier: MIT */
#include "config.h"
#undef malloc
#undef calloc
#undef realloc
#undef free
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "radeon.h"
#include "radeon_reg.h"
#define malloc xddx_malloc
#define calloc xddx_calloc
#define realloc xddx_realloc_c
#define free xddx_free
#include "../../third_party/xf86-video-ati-6.14.6/ciuki/gen/radeon_exa.c"
#undef malloc
#undef calloc
#undef realloc
#undef free
_Static_assert(__builtin_types_compatible_p(__typeof__(&PictureSetSubpixelOrder), Bool (*)(ScreenPtr, int)),
               "pinned picturestr.h subpixel signature");
static struct xddx instance;
static unsigned attempts, refuse, live, moves, destroys, waits, engine_inits, driver_refusals;
static Bool create_fail, is_offscreen;
static PixmapRec pixel;
static unsigned char fb[16];
extern int xf86CrtcConfigPrivateIndex;
static void *allocate(void *ctx, unsigned long bytes)
{ (void)ctx; if (++attempts == refuse) return NULL; void *p = calloc(1, bytes); if (p) live++; return p; }
static void release(void *ctx, void *ptr, unsigned long bytes)
{ (void)ctx; (void)bytes; assert(ptr && live); live--; free(ptr); }
static const struct xddx_services sv = {.alloc = allocate, .free = release};
static PixmapPtr create_pixmap(ScreenPtr screen, int w, int h, int d, unsigned usage)
{ assert(w == 1 && h == 1 && d == 32 && !usage); pixel.drawable.pScreen = screen; return create_fail ? NULL : &pixel; }
static Bool destroy_pixmap(PixmapPtr p) { assert(p == &pixel); destroys++; return TRUE; }
/* fx-ddxnouveau: the unified server defines exaMoveInPixmap and PictureTransformPoint (xddx/exa.c,
 * native_helpers.c); the DDX's calls are wrapped at link time (test_radeon_ddx.py). */
void __wrap_exaMoveInPixmap(PixmapPtr p) { assert(p == &pixel); moves++; }
Bool exaDrawableIsOffscreen(DrawablePtr p) { assert(p == &pixel.drawable); return is_offscreen; }
unsigned long __wrap_exaGetPixmapOffset(PixmapPtr p) { assert(p == &pixel); return 4; }
static void wait_marker(ScreenPtr screen, int marker) { assert(screen == pixel.drawable.pScreen && marker == 0); waits++; }
__attribute__((noreturn)) void forbidden_drm(void) { abort(); }
__asm__(".globl RADEONDRIAllocatePCIGARTTable\n.set RADEONDRIAllocatePCIGARTTable, forbidden_drm\n");
/* This is an explicit failure-injection endpoint, never an EXA success. */
Bool __wrap_exaDriverInit(ScreenPtr screen, ExaDriverPtr exa)
{
    assert(screen && exa && exa->PrepareSolid && exa->PrepareCopy && exa->CheckComposite);
    driver_refusals++; return FALSE;
}
void RADEONEngineInit(ScrnInfoPtr scrn) { assert(scrn); engine_inits++; }
#define FORBID(name) __asm__(".globl " #name "\n.set " #name ", forbidden_drm\n")
FORBID(RADEONCPFlushIndirect); FORBID(RADEONWaitForIdleMMIO); FORBID(RADEONWaitForFifoFunction);
FORBID(RADEONInit3DEngine); FORBID(__wrap_exaMarkSync); FORBID(__wrap_exaWaitSync);

FORBID(__wrap_PictureTransformPoint); FORBID(radeonGetPixmapOffset);
FORBID(radeon_pick_best_crtc); FORBID(RADEONWaitForVLineMMIO);
static void predicates(ScreenPtr screen, RADEONInfoPtr info)
{
    const unsigned bpps[] = {8, 16, 24, 32};
    const uint32_t types[] = {ATI_DATATYPE_CI8, ATI_DATATYPE_RGB565, ATI_DATATYPE_CI8, ATI_DATATYPE_ARGB8888};
    for (unsigned k = 0; k < 4; k++) { uint32_t type = 0; assert(RADEONGetDatatypeBpp(bpps[k], &type) && type == types[k]); }
    uint32_t type = 123; assert(!RADEONGetDatatypeBpp(15, &type) && type == 123);
    assert(!RADEONCheckBPP(24) && RADEONCheckBPP(8) && RADEONCheckBPP(16) && RADEONCheckBPP(32));
    for (unsigned m = 0; m < 65536; m++) {
        Bool valid16 = ((m & 0xf800) == 0 || (m & 0xf800) == 0xf800) &&
            ((m & 0x7e0) == 0 || (m & 0x7e0) == 0x7e0) && ((m & 31) == 0 || (m & 31) == 31);
        assert(RADEONValidPM(m, 16) == valid16);
        assert(RADEONValidPM(m, 8) == ((m & 255) == 0 || (m & 255) == 255));
    }
    assert(RADEONValidPM(0xff00ff00, 32) && !RADEONValidPM(0x00fe0000, 32));
    PictTransform transform = {{{65536, 0, 0}, {0, 65536, 0}, {0, 0, 65536}}};
    assert(radeon_transform_is_affine_or_scaled(NULL) && radeon_transform_is_affine_or_scaled(&transform));
    transform.matrix[0][0] = 32768; assert(radeon_transform_is_affine_or_scaled(&transform));
    transform.matrix[2][1] = 1; assert(!radeon_transform_is_affine_or_scaled(&transform));
    PixmapRec src = {.drawable = {.pScreen = screen, .type = DRAWABLE_PIXMAP, .width = 128, .height = 128}};
    PixmapRec dst = src;
    struct _PictureStub source = {.pDrawable = &src.drawable, .format = PICT_a8r8g8b8, .filter = PictFilterNearest};
    struct _PictureStub target = {.pDrawable = &dst.drawable, .format = PICT_a8r8g8b8};
    struct _PictureStub mask = source;
    Bool (*checks[])(int, PicturePtr, PicturePtr, PicturePtr) = {R100CheckComposite, R200CheckComposite, R300CheckComposite};
    for (unsigned k = 0; k < 3; k++) {
        info->ChipFamily = k == 2 ? CHIP_FAMILY_R300 : k == 1 ? CHIP_FAMILY_R200 : CHIP_FAMILY_RADEON;
        for (int op = 0; op <= 12; op++) assert(checks[k](op, &source, NULL, &target));
        assert(!checks[k](13, &source, NULL, &target)); assert(!checks[k](-1, &source, NULL, &target));
        source.filter = PictFilterConvolution; assert(!checks[k](PictOpSrc, &source, NULL, &target)); source.filter = PictFilterNearest;
        source.format = 0; assert(!checks[k](PictOpSrc, &source, NULL, &target)); source.format = PICT_a8r8g8b8;
        mask.componentAlpha = TRUE; assert(!checks[k](PictOpOver, &source, &mask, &target));
        assert(checks[k](PictOpSrc, &source, &mask, &target));
        src.drawable.width = k == 2 ? 2049 : 2048; assert(!checks[k](PictOpSrc, &source, NULL, &target)); src.drawable.width = 128;
        dst.drawable.width = k == 2 ? 2561 : 2048; assert(!checks[k](PictOpSrc, &source, NULL, &target)); dst.drawable.width = 128;
    }
    info->ChipFamily = CHIP_FAMILY_R420;
    dst.drawable.width = 4021; assert(R300CheckComposite(PictOpSrc, &source, NULL, &target));
    dst.drawable.width = 4022; assert(!R300CheckComposite(PictOpSrc, &source, NULL, &target));
}
int main(void)
{
    xf86CrtcConfigPrivateIndex = 0;
    instance.sv = &sv; xddx_current = &instance;
    ScreenRec screen = {.myNum = 0, .CreatePixmap = create_pixmap, .DestroyPixmap = destroy_pixmap};
    xf86CrtcConfigRec config = {0}; DevUnion privates[] = {{.ptr = &config}};
    struct radeon_accel_state state = {0};
    RADEONInfoRec info = {.accel_state = &state, .FB = fb, .FbMapSize = 16 * 1024 * 1024};
    ScrnInfoRec scrn = {.pScreen = &screen, .driverPrivate = &info, .privates = privates,
        .displayWidth = 640, .virtualY = 480}; xf86Screens[0] = &scrn;
    instance.screens[0].used = TRUE; instance.screens[0].scrn = &scrn;
    info.CurrentLayout.pixel_bytes = 4;
    attempts = 0; refuse = 1; assert(!RADEONSetupMemEXA(&screen) && !state.exa && !live);
    refuse = 0; assert(RADEONSetupMemEXA(&screen) && state.exa);
    assert(state.exa->offScreenBase == 640u * 480u * 4u && state.exa->memorySize == info.FbMapSize);
    assert(!RADEONSetupMemEXA(&screen));
    state.exa->WaitMarker = wait_marker;
    create_fail = TRUE; assert(!RADEONSolidPixmap(&screen, 0x12345678) && !moves && !destroys);
    create_fail = FALSE; is_offscreen = FALSE;
    assert(!RADEONSolidPixmap(&screen, 0x12345678) && moves == 1 && destroys == 1 && !waits);
    is_offscreen = TRUE; memset(fb, 0xa5, sizeof(fb));
    assert(RADEONSolidPixmap(&screen, 0x12345678) == &pixel && waits == 1);
    uint32_t value; memcpy(&value, fb + 4, 4); assert(value == 0x12345678);
    for (unsigned i = 0; i < sizeof(fb); i++) if (i < 4 || i >= 8) assert(fb[i] == 0xa5);
    xddx_free(state.exa); state.exa = NULL; assert(!live);
    predicates(&screen, &info);
    info.ChipFamily = CHIP_FAMILY_RADEON;
    info.RenderAccel = TRUE;
    for (unsigned n = 0; n < 32; n++) {
        assert(RADEONSetupMemEXA(&screen));
        assert(!RADEONDrawInitMMIO(&screen) && !state.exa && !live);
    }
    assert(engine_inits == 32 && driver_refusals == 32);
    xddx_free_all(); assert(!live && !instance.fault);
    puts("Radeon EXA source helpers: 131072 planemask cases, R100/R200/R300/R4xx render eligibility, OOM/refusal PASS");
    return 0;
}
