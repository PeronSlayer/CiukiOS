/* Actual pinned DRI1 initializer refuses absent provider without DRM work.
 * Tests do not emulate a successful DRM/GLX/3D owner.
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

/* Keep the full source; static visual generation is tested independently
 * of the refused screen registration. Function sections discard unused code. */
#define malloc xddx_malloc
#define calloc xddx_calloc
#define realloc xddx_realloc_c
#define free xddx_free
#include "../../third_party/xf86-video-ati-6.14.6/ciuki/gen/radeon_dri.c"
#undef malloc
#undef calloc
#undef realloc
#undef free

static struct xddx instance, other;
static unsigned attempts, refuse, live, visual_calls;
static __GLXvisualConfig *visuals;
static void **visual_private;
static unsigned visual_count;
static Bool legacy_bus_id;
extern Bool __real_xf86LoaderCheckSymbol(const char *);
Bool __wrap_xf86LoaderCheckSymbol(const char *name)
{
    if (legacy_bus_id && name && !strcmp(name, "DRICreatePCIBusID")) return FALSE;
    return __real_xf86LoaderCheckSymbol(name);
}
static void *allocate(void *ctx, unsigned long bytes)
{
    (void)ctx;
    if (++attempts == refuse) return NULL;
    void *p = calloc(1, bytes); if (p) live++; return p;
}
static void release(void *ctx, void *ptr, unsigned long bytes)
{ (void)ctx; (void)bytes; assert(ptr && live); live--; free(ptr); }
static const struct xddx_services sv = {.alloc = allocate, .free = release};

/* No actual DRM or hardware function is allowed on refused registration.
 * Link aliases are traps, deliberately never successful fake implementations.
 * Any reached alias terminates the test. */
__attribute__((noreturn)) void radeon_forbidden_drm(void)
{ fputs("unexpected DRM/hardware call on DRI refusal\n", stderr); abort(); }
#define FORBID(name) __asm__(".globl " #name "\n.set " #name ", radeon_forbidden_drm\n")
/* The server's DRI1 entry points without a DRI1 screen (design 21.21) are
 * real now; the DDX's references are wrapped (test_radeon_ddx.py) so the
 * refused registration still reaches none of them. no_screen_tests() calls
 * the actual definitions through __real_. */
FORBID(__wrap_DRICloseScreen); FORBID(__wrap_DRIFinishScreenInit); FORBID(__wrap_DRIGetContext);
FORBID(__wrap_DRIGetDeviceInfo); FORBID(__wrap_DRIGetSAREAPrivate);
FORBID(__wrap_DRILock); FORBID(__wrap_DRIUnlock);

/* fx-gpumerge round 3: the shared server's libdrm personality (xddx/drm.c,
 * fx-ddxnouveau) defines drmOpen, drmClose, drmIoctl, drmCommand*, drm
 * [Free]GetVersion and drmGetLibVersion; the DDX's references to those are
 * wrapped (test_radeon_ddx.py) and their wrappers trapped. */
/* fx-chromefin: whole legacy wrappers now belong to that same shared core.
 * Linker wraps retain every refusal trap without duplicate definitions. */
FORBID(__wrap_drmAddBufs); FORBID(__wrap_drmAddMap); FORBID(__wrap_drmAgpAcquire);
FORBID(__wrap_drmAgpAlloc); FORBID(__wrap_drmAgpBase); FORBID(__wrap_drmAgpBind);
FORBID(__wrap_drmAgpDeviceId); FORBID(__wrap_drmAgpEnable); FORBID(__wrap_drmAgpFree);
FORBID(__wrap_drmAgpGetMode); FORBID(__wrap_drmAgpRelease); FORBID(__wrap_drmAgpUnbind);
FORBID(__wrap_drmAgpVendorId); FORBID(__wrap_drmClose); FORBID(__wrap_drmCommandNone);
FORBID(__wrap_drmCommandWrite); FORBID(__wrap_drmCommandWriteRead); FORBID(__wrap_drmCtlInstHandler);
FORBID(__wrap_drmCtlUninstHandler); FORBID(__wrap_drmFreeVersion); FORBID(__wrap_drmGetInterruptFromBusID);
FORBID(__wrap_drmGetLibVersion); FORBID(__wrap_drmGetVersion); FORBID(__wrap_drmMap);
FORBID(__wrap_drmMapBufs); FORBID(__wrap_drmOpen); FORBID(__wrap_drmScatterGatherAlloc);
FORBID(__wrap_drmScatterGatherFree); FORBID(__wrap_drmUnmap); FORBID(__wrap_drmUnmapBufs);
FORBID(__wrap_drmDMA); FORBID(__wrap_drmIoctl);
FORBID(RADEONEngineInit); FORBID(RADEONCPGetBuffer); FORBID(RADEONCPFlushIndirect);
FORBID(RADEONCPStop); FORBID(RADEONCPStart); FORBID(RADEONSelectBuffer);
FORBID(RADEONEnableBackBuffer); FORBID(RADEONDisableBackBuffer);
FORBID(RADEONWaitForIdleMMIO); FORBID(RADEONWaitForFifoFunction);
/* Design 21.22: xf86ForceHWCursor is the shared ramdac service now; the
 * DDX's TransitionTo3d/To2d references stay trapped through --wrap. */
FORBID(__wrap_xf86ForceHWCursor); FORBID(RADEONCPReleaseIndirect);
FORBID(RADEONChangeSurfaces); FORBID(RADEONOUTMC); FORBID(RADEONMinBits);
/* fx-gpuhist round 23: the unified server defines the real GlxSetVisualConfigs now (xddx/glx.c, round 12), so the capture is a
 * linker wrap of the DDX's call (-Wl,--wrap=GlxSetVisualConfigs in test_radeon_ddx.py), no longer a second definition. */
void __wrap_GlxSetVisualConfigs(int count, __GLXvisualConfig *configs, void **privates)
{
    assert(count > 0 && configs && privates && !visual_private);
    visuals = configs; visual_private = privates; visual_count = (unsigned)count; visual_calls++;
}
static Bool close_screen(int index, ScreenPtr screen)
{ (void)index; (void)screen; return TRUE; }
static void setup(ScreenPtr screen, ScrnInfoPtr scrn)
{
    xddx_current = &instance; instance.sv = &sv; instance.fault = NULL;
    xf86Screens[0] = scrn;
    instance.screens[0].used = TRUE; instance.screens[0].scrn = scrn;
    scrn->pScreen = screen;
}
static void record_tests(void)
{
    int major = 0, minor = 0, patch = -1;
    DRIQueryVersion(&major, &minor, &patch);
    assert(major == 5 && minor == 4 && patch == 0);
    assert(xf86LoaderCheckSymbol("DRIQueryVersion") && xf86LoaderCheckSymbol("DRICreatePCIBusID"));
    assert(!xf86LoaderCheckSymbol("GlxSetVisualConfigs") && !xf86LoaderCheckSymbol("drmAvailable"));
    for (unsigned n = 1; n <= 2; n++) {
        attempts = 0; refuse = n;
        DRIInfoPtr info = DRICreateInfoRec();
        if (n == 1) assert(!info && !live);
        else {
            /* The shared server now uses the complete 1.7.7 constructor,
             * whose original defaults are real wrappers, not zero stubs. */
            assert(info && info->wrap.BlockHandler==DRIDoBlockHandler &&
                   info->wrap.WakeupHandler==DRIDoWakeupHandler &&
                   info->wrap.CopyWindow==DRICopyWindow &&
                   info->wrap.WindowExposures==DRIWindowExposures &&
                   info->wrap.ValidateTree==DRIValidateTree &&
                   info->wrap.PostValidateTree==DRIPostValidateTree &&
                   info->wrap.ClipNotify==DRIClipNotify && info->wrap.AdjustFrame==DRIAdjustFrame);
            assert(!info->TransitionTo2d && !info->TransitionTo3d && !info->SetDrawableIndex);
            info->busIdString = DRICreatePCIBusID(&instance.dev); assert(!info->busIdString);
            DRIDestroyInfoRec(info); assert(!live);
        }
    }
    refuse = 0; attempts = 0;
    struct pci_device dev = {.domain = 0xabcd, .bus = 0xef, .dev = 31, .func = 7};
    char *bus = DRICreatePCIBusID(&dev); assert(bus && !strcmp(bus, "pci:abcd:ef:1f.7")); xddx_free(bus);
    DRIInfoPtr info = DRICreateInfoRec(); assert(info); info->busIdString = DRICreatePCIBusID(&dev);
    assert(info->busIdString); DRIDestroyInfoRec(info); DRIDestroyInfoRec(NULL); assert(!live);
    *xddx_errno_location() = 16; xddx_current = &other; other.sv = &sv;
    assert(*xddx_errno_location() == 0); *xddx_errno_location() = 5; xddx_current = &instance;
    assert(*xddx_errno_location() == 16);
}
static void initializer_tests(void)
{
    ScreenRec screen = {.myNum = 0, .CloseScreen = close_screen};
    ScrnInfoRec scrn = {.scrnIndex = 0, .displayWidth = 640, .virtualX = 640, .virtualY = 480};
    RADEONInfoRec info = {0}; struct radeon_dri dri = {0};
    setup(&screen, &scrn); scrn.driverPrivate = &info;
    info.dri = &dri; info.CurrentLayout.pixel_bytes = 4; info.FbMapSize = 16 * 1024 * 1024;
    info.PciInfo = &instance.dev;
    assert(!RADEONDRIGetVersion(&scrn)); assert(!live && !instance.fault);
    const int unsupported[] = {8, 15, 24};
    for (unsigned k = 0; k < sizeof(unsupported) / sizeof(*unsupported); k++) {
        info.CurrentLayout.pixel_code = unsupported[k]; attempts = 0;
        assert(!RADEONDRIScreenInit(&screen)); assert(!attempts && !live && !dri.pDRIInfo);
    }
    for (unsigned bus_style = 0; bus_style < 2; bus_style++)
    for (unsigned depth = 16; depth <= 32; depth += 16) {
        legacy_bus_id = (Bool)bus_style;
        info.CurrentLayout.pixel_code = (int)depth;
        for (unsigned n = 1; n <= 5; n++) {
            attempts = 0; refuse = n;
            assert(!RADEONDRIScreenInit(&screen));
            assert(!dri.pDRIInfo && !live && !dri.DRICloseScreen);
            assert(screen.CloseScreen == close_screen && !instance.fault && !visual_calls);
        }
        refuse = 0;
        for (unsigned n = 0; n < 100; n++) {
            assert(!RADEONDRIScreenInit(&screen)); assert(!dri.pDRIInfo && !live);
        }
    }
    legacy_bus_id = FALSE;
    int descriptor = 123;
    assert(!DRIScreenInit(&screen, NULL, &descriptor) && descriptor == 123);
    assert(!DRIScreenInit(NULL, NULL, NULL));
}
static void visual_tests(void)
{
    ScreenRec screen = {.myNum = 0}; ScrnInfoRec scrn = {.scrnIndex = 0};
    RADEONInfoRec info = {0}; struct radeon_dri dri = {0};
    setup(&screen, &scrn); scrn.driverPrivate = &info; info.dri = &dri;
    for (unsigned depth = 16; depth <= 32; depth += 16) for (unsigned z = 16; z <= 24; z += 8)
        for (unsigned back = 0; back < 2; back++) {
            info.CurrentLayout.pixel_code = (int)depth; dri.depthBits = (int)z; dri.noBackBuffer = (Bool)back;
            for (unsigned fail = 1; fail <= 3; fail++) {
                attempts = 0; refuse = fail; unsigned calls = visual_calls;
                assert(!RADEONInitVisualConfigs(&screen));
                assert(!live && visual_calls == calls && !dri.pVisualConfigs && !dri.pVisualConfigsPriv);
            }
            attempts = 0; refuse = 0;
            assert(RADEONInitVisualConfigs(&screen)); assert(visuals == dri.pVisualConfigs);
            assert(visual_count == (back ? 4u : 8u));
            for (unsigned k = 0; k < visual_count; k++) {
                __GLXvisualConfig *v = &visuals[k];
                assert(v->rgba && v->bufferSize == (int)depth && v->depthSize == (int)z && !v->stereo);
                assert(v->redMask == (depth == 16 ? 0xf800ul : 0xff0000ul));
                assert(v->greenMask == (depth == 16 ? 0x07e0ul : 0x00ff00ul));
                assert(v->blueMask == (depth == 16 ? 0x001ful : 0x0000fful));
                assert(!back || !v->doubleBuffer); assert(visual_private[k]);
                assert(v->visualRating == (v->accumRedSize || (v->stencilSize && z == 16) ? GLX_SLOW_CONFIG : GLX_NONE));
            }
            xddx_free(visual_private); visual_private = NULL;
            xddx_free(dri.pVisualConfigs); xddx_free(dri.pVisualConfigsPriv);
            dri.pVisualConfigs = NULL; dri.pVisualConfigsPriv = NULL; assert(!live);
        }
}
static void region_tests(void)
{
    RegionPtr region; BoxRec boxes[] = {{0, 0, 2, 2}, {4, 0, 6, 2}, {0, 4, 2, 6}, {4, 4, 6, 6}};
    for (int dy = -1; dy <= 7; dy++) for (int dx = -1; dx <= 7; dx++) {
        region = REGION_CREATE(NULL, NULL, 0); assert(region);
        for (unsigned n = 0; n < 4; n++) {
            RegionRec r; REGION_INIT(NULL, &r, &boxes[n], 1);
            assert(REGION_UNION(NULL, region, region, &r)); REGION_UNINIT(NULL, &r);
        }
        assert(REGION_NUM_RECTS(region) == 4); int xd = 0, yd = 0;
        DRIMoveBuffersHelper(NULL, dx, dy, &xd, &yd, region);
        assert(xd == (dx > 0 && dx < 6 ? -1 : 1)); assert(yd == (dy > 0 && dy < 6 ? -1 : 1));
        BoxPtr out = REGION_RECTS(region);
        for (unsigned k = 0; k < 4; k++) {
            unsigned row = k / 2, col = k % 2;
            if (yd == -1) row = 1 - row;
            if ((xd == -1) != (yd == -1)) col = 1 - col;
            assert(!memcmp(&out[k], &boxes[row * 2 + col], sizeof(BoxRec)));
        }
        REGION_DESTROY(NULL, region); assert(!live);
    }
    /* The pinned MI API returns its static broken sentinel on OOM; unlike
     * the former standalone wrapper, it does not promise NULL destruction. */
    attempts = 0; refuse = 1; region = REGION_CREATE(NULL, NULL, 0);
    assert(region && REGION_NAR(region) && !live); refuse = 0;
    REGION_DESTROY(NULL, region);
}
drm_context_t __real_DRIGetContext(ScreenPtr);
void *__real_DRIGetSAREAPrivate(ScreenPtr);
void __real_DRILock(ScreenPtr, int);
void __real_DRIUnlock(ScreenPtr);
void __real_DRICloseScreen(ScreenPtr);
Bool __real_DRIFinishScreenInit(ScreenPtr);
Bool __real_DRIGetDeviceInfo(ScreenPtr, drm_handle_t *, int *, int *, int *, int *, void **);
void __real_GlxSetVisualConfigs(int, __GLXvisualConfig *, void **);
/* xorg-server 1.7.7 dri.c/glxscreens.c branches for a NULL DRI screen
 * private; DRIScreenInit never publishes one (design 21.21). */
static void no_screen_tests(void)
{
    ScreenRec screen = {.myNum = 0, .CloseScreen = close_screen};
    ScrnInfoRec scrn = {.scrnIndex = 0};
    setup(&screen, &scrn);
    int descriptor = 77;
    assert(!DRIScreenInit(&screen, NULL, &descriptor) && descriptor == 77);
    unsigned calls = visual_calls, before = live;
    for (int round = 0; round < 3; round++) {
        assert(__real_DRIGetContext(&screen) == 0 && __real_DRIGetContext(NULL) == 0);
        assert(!__real_DRIGetSAREAPrivate(&screen) && !__real_DRIGetSAREAPrivate(NULL));
        __real_DRILock(&screen, 0); __real_DRILock(&screen, 1); __real_DRIUnlock(&screen);
        __real_DRIUnlock(&screen); __real_DRICloseScreen(&screen); __real_DRICloseScreen(NULL);
        __GLXvisualConfig config = {0}; void *private_config = &config;
        __real_GlxSetVisualConfigs(1, &config, &private_config);
        __real_GlxSetVisualConfigs(0, NULL, NULL);
        assert(private_config == &config && !instance.fault && live == before && visual_calls == calls);
        assert(screen.CloseScreen == close_screen && descriptor == 77);
    }
    for (int index = -1; index <= (int)XDDX_MAX_SCREENS; index += (int)XDDX_MAX_SCREENS + 1) {
        ScreenRec invalid = {.myNum = index};
        __real_DRICloseScreen(&invalid);
        __real_DRILock(&invalid, 0); __real_DRIUnlock(&invalid);
        assert(!__real_DRIGetContext(&invalid) && !__real_DRIGetSAREAPrivate(&invalid));
        assert(!instance.fault && live == before && screen.CloseScreen == close_screen);
    }
    __real_DRILock(NULL, 0); __real_DRIUnlock(NULL);
    assert(!instance.fault && live == before);
    /* GLX and the DRM library remain absent to the DDX's version gate. */
    assert(!xf86LoaderCheckSymbol("GlxSetVisualConfigs") && !xf86LoaderCheckSymbol("drmAvailable"));
    /* Unchecked upstream dereferences become a bounded refusal. */
    drm_handle_t handle = 0x1234; int origin = 5, size = 6, stride = 7, private_size = 8;
    void *private_record = &handle;
    assert(!__real_DRIGetDeviceInfo(&screen, &handle, &origin, &size, &stride, &private_size, &private_record));
    assert(instance.fault && !strcmp(instance.fault, "dri1_screen_absent"));
    assert(handle == 0x1234 && origin == 5 && size == 6 && stride == 7 && private_size == 8 &&
           private_record == &handle);
    instance.fault = "earlier";
    assert(!__real_DRIFinishScreenInit(&screen) && !strcmp(instance.fault, "earlier"));
    instance.fault = NULL;
    assert(!__real_DRIFinishScreenInit(&screen) && instance.fault && !strcmp(instance.fault, "dri1_screen_absent"));
    assert(screen.CloseScreen == close_screen && live == before);
    instance.fault = NULL;
    assert(!__real_DRIGetDeviceInfo(NULL, &handle, &origin, &size, &stride, &private_size, &private_record));
    assert(instance.fault && handle == 0x1234 && origin == 5 && size == 6 && stride == 7 &&
           private_size == 8 && private_record == &handle);
    instance.fault = NULL;
    assert(!__real_DRIFinishScreenInit(NULL) && instance.fault);
    instance.fault = NULL;
    xddx_current = NULL;                  /* no bound server: still no write */
    assert(!__real_DRIFinishScreenInit(&screen));
    assert(!__real_DRIGetDeviceInfo(&screen, &handle, &origin, &size, &stride, &private_size, &private_record));
    assert(handle == 0x1234 && private_record == &handle);
    xddx_current = &instance;
    assert(!instance.fault);
}
int main(void)
{
    xddx_current = &instance; instance.sv = &sv;
    record_tests(); initializer_tests(); visual_tests(); region_tests(); no_screen_tests();
    xddx_free_all(); assert(!live);
    puts("Radeon DRI1: pinned init refusal/OOM/retry, records/visuals/regions/errno, no-DRI1-screen entry points PASS; no DRM admission");
    return 0;
}
