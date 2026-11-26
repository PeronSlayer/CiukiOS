/* Whole original DRI module, actual shared DIX services, modeled DRM owner.
 * No hardware, X socket, target adapter or production registration.
 * SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include "dri_native.h"
#include "dri.h"
#include "sarea.h"
#define _XF86DRI_SERVER_
#include "dri_protocol.h"

static struct xddx port;
static unsigned allocations, attempts, fail_alloc, drm_live, contexts, drawables;
static unsigned stage, fail_stage, created, destroyed, init_buffers, transitions[4];
static unsigned context_next, drawable_next;
static void *tags[64];
static void *sarea;
static unsigned long sarea_size;
static Bool vt_enabled = TRUE;
static int tick;
static unsigned clock_calls;
static Bool clock_stopped, lock_failure, unlock_failure;
static void *allocate(void *ctx, unsigned long bytes)
{
    (void)ctx;
    if (++attempts == fail_alloc) return NULL;
    void *p = calloc(1, bytes); if (p) allocations++; return p;
}
static void release(void *ctx, void *p, unsigned long bytes)
{ (void)ctx; assert(p && bytes && allocations); allocations--; free(p); }
static uint64_t now(void *ctx) { (void)ctx; clock_calls++; return (uint64_t)(clock_stopped ? tick : ++tick) * 1000; }
static const struct xddx_services services = {.alloc = allocate, .free = release, .now_us = now};
static Bool next_stage(void) { return ++stage == fail_stage; }
int drmAvailable(void) { return 1; }
int drmOpen(const char *name, const char *bus)
{ assert(!strcmp(name, "historical-model") && !bus && !drm_live); if (next_stage()) return -5; drm_live++; return 17; }
int drmClose(int fd) { assert(fd == 17 && drm_live == 1); drm_live--; return 0; }
int drmSetBusid(int fd, const char *bus)
{ assert(fd == 17 && !strcmp(bus, "pci:0000:01:00.0")); return next_stage() ? -5 : 0; }
int drmAddMap(int fd, drm_handle_t offset, drmSize bytes, drmMapType type, drmMapFlags flags, drm_handle_t *handle)
{
    assert(fd == 17 && drm_live);
    if (next_stage()) return -5;
    if (type == DRM_SHM) { assert(!offset && flags == DRM_CONTAINS_LOCK && bytes == 8192); *handle = 1; }
    else { assert(type == DRM_FRAME_BUFFER && offset == 0xe0000000u && !flags && bytes == 4*1024*1024); *handle = 2; }
    return 0;
}
int drmMap(int fd, drm_handle_t handle, drmSize bytes, drmAddressPtr address)
{
    assert(fd == 17 && handle == 1 && bytes == 8192 && !sarea);
    if (next_stage()) return -5;
    sarea = calloc(1, bytes); assert(sarea); sarea_size = bytes; *address = sarea; return 0;
}
int drmUnmap(drmAddress address, drmSize bytes)
{ assert(address == sarea && bytes == sarea_size); free(sarea); sarea = NULL; sarea_size = 0; return 0; }
drm_context_t *drmGetReservedContextList(int fd, int *count)
{ assert(fd == 17); *count = 0; return NULL; }
void drmFreeReservedContextList(drm_context_t *list) { assert(!list); }
int drmCreateContext(int fd, drm_context_t *context)
{ assert(fd == 17); *context = ++context_next; assert(*context < 64); contexts++; return 0; }
int drmDestroyContext(int fd, drm_context_t context)
{ assert(fd == 17 && context && context < 64 && contexts); contexts--; return 0; }
int drmSetContextFlags(int fd, drm_context_t context, drm_context_tFlags flags)
{ assert(fd == 17 && context && (flags == DRM_CONTEXT_2DONLY || flags == DRM_CONTEXT_PRESERVED)); return 0; }
int drmAddContextTag(int fd, drm_context_t context, void *tag)
{ assert(fd == 17 && context < 64); tags[context] = tag; return 0; }
int drmDelContextTag(int fd, drm_context_t context)
{ assert(fd == 17 && context < 64 && tags[context]); tags[context] = NULL; return 0; }
void *drmGetContextTag(int fd, drm_context_t context) { assert(fd == 17 && context < 64); return tags[context]; }
int drmCreateDrawable(int fd, drm_drawable_t *drawable)
{ assert(fd == 17); *drawable = ++drawable_next; drawables++; return 0; }
int drmDestroyDrawable(int fd, drm_drawable_t drawable)
{ assert(fd == 17 && drawable && drawables); drawables--; return 0; }
int drmAuthMagic(int fd, drm_magic_t magic) { assert(fd == 17); return magic == 23 ? 0 : -13; }
int drmGetLock(int fd, drm_context_t context, drmLockFlags flags)
{ assert(fd == 17 && context && !(flags & ~(DRM_LOCK_QUIESCENT|DRM_LOCK_FLUSH_ALL))); return lock_failure ? -5 : 0; }
int drmUnlock(int fd, drm_context_t context) { assert(fd == 17 && context); return unlock_failure ? -5 : 0; }
/* The model has no asynchronous SIGIO transport: this mode refuses. */
int drmInstallSIGIOHandler(int fd, void (*handler)(int, void *, void *)) { (void)fd; (void)handler; return -95; }
int drmRemoveSIGIOHandler(int fd) { (void)fd; return -95; }
Bool xf86EnableVTSwitch(Bool enable) { Bool old = vt_enabled; vt_enabled = enable; return old; }
void miPointerPosition(int *x, int *y) { *x = port.cursor_x; *y = port.cursor_y; }
static Bool create_context(ScreenPtr screen, VisualPtr visual, drmContext context, void *config, gpuhist_DRIContextType store)
{ assert(screen == &port.screens[0].screen && visual->vid == 9 && context && config == (void *)0x1234 && store); created++; return TRUE; }
static void destroy_context(ScreenPtr screen, drmContext context, gpuhist_DRIContextType store)
{ assert(screen == &port.screens[0].screen && context && store); destroyed++; }
static void buffers(WindowPtr window, RegionPtr region, CARD32 index)
{ assert(window && region && index < 2); init_buffers++; }
static void transition3(ScreenPtr screen) { assert(screen); transitions[0]++; }
static void transition2(ScreenPtr screen) { assert(screen); transitions[1]++; }
static void shared(ScreenPtr screen) { assert(screen); transitions[2]++; }
static void single(ScreenPtr screen) { assert(screen); transitions[3]++; }
static Bool loader_dead;
static const char *missing_import;
static int loader_live(void *ctx) { assert(ctx == &port); return loader_dead ? -5 : 0; }
static void *loader_resolve(void *ctx, const char *name)
{
    assert(ctx == &port);
    if (missing_import && !strcmp(name, missing_import)) return NULL;
#define IMPORT(symbol) if (!strcmp(name, #symbol)) return (void *)&symbol
    IMPORT(drmAddContextTag); IMPORT(drmAddMap); IMPORT(drmAuthMagic); IMPORT(drmAvailable);
    IMPORT(drmClose); IMPORT(drmCreateContext); IMPORT(drmCreateDrawable); IMPORT(drmDelContextTag);
    IMPORT(drmDestroyContext); IMPORT(drmDestroyDrawable); IMPORT(drmFreeReservedContextList);
    IMPORT(drmGetContextTag); IMPORT(drmGetLock); IMPORT(drmGetReservedContextList);
    IMPORT(drmInstallSIGIOHandler); IMPORT(drmMap); IMPORT(drmOpen); IMPORT(drmRemoveSIGIOHandler);
    IMPORT(drmSetBusid); IMPORT(drmSetContextFlags); IMPORT(drmUnlock); IMPORT(drmUnmap);
#undef IMPORT
    return NULL;
}
static void protocol(ClientPtr client, WindowPtr window)
{
    ExtensionEntry *extension = CheckExtension(XF86DRINAME); assert(extension);
    unsigned char reply[8192]; unsigned written = 999;
    unsigned char opcode = (unsigned char)extension->base;
    xXF86DRIQueryVersionReq version = {opcode, X_XF86DRIQueryVersion, 1};
    assert(xddx_extension_dispatch(client, &version, sizeof(version), reply, sizeof(reply), &written) == Success);
    assert(written == 32);
    xXF86DRIQueryVersionReply result; memcpy(&result, reply, sizeof(result));
    assert(result.majorVersion == 4 && result.minorVersion == 1 && !result.patchVersion && !result.pad3);
    client->swapped = TRUE; version.length = 0x100;
    assert(xddx_extension_dispatch(client, &version, sizeof(version), reply, sizeof(reply), &written) == Success);
    assert(written == 32 && reply[8] == 0 && reply[9] == 4 && reply[10] == 0 && reply[11] == 1);
    assert(version.length == 0x100); /* swapped handler modified its private copy */
    client->swapped = FALSE;
    version.driReqType = 255; version.length = 1;
    assert(xddx_extension_dispatch(client, &version, sizeof(version), reply, sizeof(reply), &written) == BadRequest && !written);
    xXF86DRIOpenConnectionReq open = {opcode, X_XF86DRIOpenConnection, sizeof(open)/4, 0};
    assert(xddx_extension_dispatch(client, &open, sizeof(open), reply, sizeof(reply), &written) == Success);
    xXF86DRIOpenConnectionReply connection; memcpy(&connection, reply, sizeof(connection));
    assert(connection.hSAREALow == 1 && !connection.hSAREAHigh);
    assert(connection.busIdStringLength == strlen("pci:0000:01:00.0") && written == 48);
    assert(!memcmp(reply + 32, "pci:0000:01:00.0", 16));
    open.screen = 1;
    assert(xddx_extension_dispatch(client, &open, sizeof(open), reply, sizeof(reply), &written) == BadValue && !written);
    open.screen = 0;
    xXF86DRIAuthConnectionReq auth = {opcode, X_XF86DRIAuthConnection, sizeof(auth)/4, 0, 23};
    assert(xddx_extension_dispatch(client, &auth, sizeof(auth), reply, sizeof(reply), &written) == Success);
    xXF86DRIAuthConnectionReply authenticated; memcpy(&authenticated, reply, sizeof(authenticated));
    assert(authenticated.authenticated);
    auth.magic = 24;
    assert(xddx_extension_dispatch(client, &auth, sizeof(auth), reply, sizeof(reply), &written) == Success);
    memcpy(&authenticated, reply, sizeof(authenticated)); assert(!authenticated.authenticated);
    XID id = ((XID)(unsigned)client->index << CLIENTOFFSET) | 0x1000;
    xXF86DRICreateContextReq create = {opcode, X_XF86DRICreateContext, sizeof(create)/4, 0, 9, (CARD32)id};
    unsigned before = contexts;
    assert(xddx_extension_dispatch(client, &create, sizeof(create), reply, sizeof(reply), &written) == Success);
    assert(written == 32 && contexts == before + 1);
    assert(xddx_extension_dispatch(client, &create, sizeof(create), reply, sizeof(reply), &written) == BadIDChoice && !written);
    xXF86DRIDestroyContextReq destroy = {opcode, X_XF86DRIDestroyContext, sizeof(destroy)/4, 0, (CARD32)id};
    ClientRec alien = {.index = 8}; assert(InitClientResources(&alien));
    assert(xddx_extension_dispatch(&alien, &destroy, sizeof(destroy), reply, sizeof(reply), &written) == BadAccess);
    assert(contexts == before + 1);
    FreeClientResources(&alien);
    assert(xddx_extension_dispatch(client, &destroy, sizeof(destroy), reply, sizeof(reply), &written) == Success);
    assert(!written && contexts == before);
    xXF86DRIGetDrawableInfoReq drawable = {opcode, X_XF86DRIGetDrawableInfo, sizeof(drawable)/4, 0, (CARD32)window->drawable.id};
    assert(xddx_extension_dispatch(client, &drawable, sizeof(drawable), reply, sizeof(reply), &written) == Success);
    xXF86DRIGetDrawableInfoReply geometry; memcpy(&geometry, reply, sizeof(geometry));
    assert(geometry.drawableWidth == 32 && geometry.drawableHeight == 32 && geometry.numClipRects == 1);
    ClientRec forged = *client;
    assert(xddx_extension_dispatch(&forged, &drawable, sizeof(drawable), reply, sizeof(reply), &written) == BadAccess && !written);
    FreeClientResources(&forged); assert(xddx_client_active(client));
    assert(xddx_extension_dispatch(client, &drawable, sizeof(drawable), reply, 4, &written) == BadAlloc && !written);
    drawable.length--;
    assert(xddx_extension_dispatch(client, &drawable, sizeof(drawable), reply, sizeof(reply), &written) == BadLength && !written);
    assert(!client->requestBuffer && !client->req_len);
}
static void generation(void)
{
    allocations = attempts = fail_alloc = drm_live = contexts = drawables = 0;
    stage = fail_stage = created = destroyed = init_buffers = context_next = drawable_next = 0;
    memset(transitions, 0, sizeof(transitions));
    port = (struct xddx){0};
    port.sv = &services; xddx_current = &port;
    ScreenPtr screen = &port.screens[0].screen;
    ScrnInfoRec scrn = {.scrnIndex = 0, .pScreen = screen};
    xf86Screens[0] = &scrn;
    screen->myNum = 0; screen->width = 64; screen->height = 64;
    VisualRec visual = {.vid = 9, .class = 4, .nplanes = 16};
    screen->visuals = &visual; screen->numVisuals = 1;
    screenInfo.screens[0] = screen; screenInfo.numScreens = 1;
    gpuhist_DRIInfoPtr info = gpuhist_DRICreateInfoRec(); assert(info);
    assert(info->wrap.ValidateTree && info->wrap.ClipNotify && info->wrap.CopyWindow);
    info->drmDriverName = "historical-model";
    info->clientDriverName = "historical-model";
    info->busIdString = xddx_strdup("pci:0000:01:00.0"); assert(info->busIdString);
    info->SAREASize = 8192; info->frameBufferPhysicalAddress = 0xe0000000u;
    info->frameBufferSize = 4*1024*1024; info->frameBufferStride = 128;
    info->contextSize = 64; info->maxDrawableTableEntry = 2;
    info->ddxDrawableTableEntry = 1; info->driverSwapMethod = gpuhist_DRI_KERNEL_SWAP;
    info->bufferRequests = gpuhist_DRI_3D_WINDOWS_ONLY;
    info->CreateContext = create_context; info->DestroyContext = destroy_context;
    info->InitBuffers = buffers; info->TransitionTo3d = transition3; info->TransitionTo2d = transition2;
    info->TransitionSingleToMulti3D = shared; info->TransitionMultiToSingle3D = single;
    /* The server's index registry survives a failed screen and is reset at
     * generation teardown. Include it in the retained baseline. */
    assert(AllocateScreenPrivateIndex() == 0);
    unsigned retained = allocations;
    int fd = -1;
    /* All original screen-init transport failure stages unwind mappings,
     * descriptor and native private allocations, without publishing fd. */
    for (fail_stage = 1; fail_stage <= 5; fail_stage++) {
        stage = 0; fd = -1;
        assert(!gpuhist_DRIScreenInit(screen, info, &fd));
        assert(fd == -1 && !drm_live && !sarea && allocations == retained);
    }
    fail_stage = 0; stage = 0;
    fail_alloc = attempts + 1;
    assert(!gpuhist_DRIScreenInit(screen, info, &fd) && !drm_live && allocations == retained);
    fail_alloc = 0;
    info->maxDrawableTableEntry = 257; stage = 0;
    assert(!gpuhist_DRIScreenInit(screen, info, &fd) && !stage);
    info->maxDrawableTableEntry = 2;
    assert(gpuhist_DRIScreenInit(screen, info, &fd) && fd == 17 && drm_live && sarea);
    assert(gpuhist_DRIGetSAREAPrivate(screen) == (char *)sarea + sizeof(XF86DRISAREARec));
    int major = 0, minor = 0;
    assert(!gpuhist_driModuleData.setup(NULL, NULL, &major, &minor) && major == LDR_NOSUBENT);
    struct gpuhist_dri_loader loader = {.ctx=&port, .live=loader_live, .resolve=loader_resolve};
    loader_dead = TRUE; assert(!gpuhist_dri_loader_bind(&loader)); loader_dead = FALSE;
    assert(gpuhist_dri_loader_bind(&loader) && !gpuhist_dri_loader_bind(&loader));
    missing_import = "drmGetLock";
    assert(!gpuhist_driModuleData.setup(NULL, NULL, &major, &minor) && !CheckExtension(XF86DRINAME));
    missing_import = NULL;
    fail_alloc = attempts + 2; /* resource database succeeds; AddExtension fails */
    assert(!gpuhist_driModuleData.setup(NULL, NULL, &major, &minor) && !CheckExtension(XF86DRINAME));
    fail_alloc = 0;
    assert(gpuhist_driModuleData.setup(NULL, NULL, &major, &minor) && gpuhist_dri_loader_loaded());
    assert(!gpuhist_driModuleData.setup(NULL, NULL, &major, &minor) && major == LDR_ONCEONLY);
    assert(gpuhist_DRIExtensionInit()); /* retry/idempotence never duplicates handlers */
    assert(gpuhist_DRIFinishScreenInit(screen) && contexts == 1);
    Bool capable = FALSE;
    assert(gpuhist_DRIQueryDirectRenderingCapable(screen, &capable) && capable);
    assert(gpuhist_DRIAuthConnection(screen, 23) && !gpuhist_DRIAuthConnection(screen, 24));
    ClientRec client = {.index = 7}; assert(InitClientResources(&client));
    XID context_id = FakeClientID(7); drmContext hardware_context;
    assert(!gpuhist_DRICreateContext(screen, &visual, context_id, &hardware_context)); /* no GLX visual */
    port.alloc_owner = 1;
    __GLXvisualConfig config = {.vid = 9, .class = 4, .rgba = TRUE, .bufferSize = 16};
    void *config_private = (void *)0x1234;
    GlxSetVisualConfigs(1, &config, &config_private);
    VisualID vid = 9;
    assert(xddx_glx_bind(screen, &vid, 1));
    fail_alloc = attempts + 1;
    assert(!gpuhist_DRICreateContext(screen, &visual, context_id, &hardware_context) && contexts == 1);
    fail_alloc = 0;
    fail_alloc = attempts + 2; /* native AddResource, after DRI context */
    assert(!gpuhist_DRICreateContext(screen, &visual, context_id, &hardware_context) && contexts == 1);
    fail_alloc = 0;
    assert(gpuhist_DRICreateContext(screen, &visual, context_id, &hardware_context) && contexts == 2);
    struct _WindowStub a = {.drawable = {.id = FakeClientID(7), .pScreen = screen, .width = 32, .height = 32}, .viewable = TRUE};
    struct _WindowStub b = a; b.drawable.id = FakeClientID(7);
    a.clipList.extents = b.clipList.extents = (BoxRec){0, 0, 32, 32};
    assert(xddx_legacy_window_init(&a) && xddx_legacy_window_init(&b));
    drmDrawable drawable_a, drawable_b;
    assert(gpuhist_DRICreateDrawable(screen, a.drawable.id, &a.drawable, &drawable_a));
    gpuhist_DRIClipNotify(&a, 0, 0); /* not assigned a drawable table index */
    assert(gpuhist_DRICreateDrawable(screen, b.drawable.id, &b.drawable, &drawable_b));
    assert(drawables == 2 && transitions[0] == 1 && transitions[2] == 1);
    unsigned index, stamp; int x, y, w, h, count, bx, by, back_count;
    XF86DRIClipRectPtr clips, back_clips;
    assert(gpuhist_DRIGetDrawableInfo(screen, &a.drawable, &index, &stamp, &x, &y, &w, &h,
                                    &count, &clips, &bx, &by, &back_count, &back_clips));
    assert(index < 2 && w == 32 && h == 32 && count == 1 && init_buffers == 1);
    gpuhist_DRIClipNotify(&a, 0, 0);
    assert(gpuhist_DRIGetDrawableStamp(screen, index) != stamp);
    protocol(&client, &a);
    FreeClientResources(&client); /* real DIX calls original extension destructors */
    assert(!drawables && contexts == 1 && transitions[1] == 1 && transitions[3] == 1);
    assert(created == 3 && destroyed == 3); /* OOM resource creation also destroys */
    volatile unsigned held = 7;
    clock_stopped = TRUE; clock_calls = 0;
    assert(!gpuhist_dri_try_lock(&held, 1, 10000) && held == 7 && clock_calls <= 4097);
    clock_stopped = FALSE;
    held = 0;
    assert(gpuhist_dri_try_lock(&held, 2, 0) && held == 2);
    assert(!gpuhist_dri_unlock(&held, 1) && held == 2);
    assert(gpuhist_dri_unlock(&held, 2) && !held);
    assert(!gpuhist_dri_try_lock(NULL, 1, 1) && !gpuhist_dri_unlock(NULL, 1));
    XF86DRISAREAPtr shared_area = sarea;
    shared_area->drawable_lock.lock = 7;
    assert(!gpuhist_DRIValidateTree(&a, NULL, VTOther) && port.fault);
    assert(shared_area->drawable_lock.lock == 7); /* never force takeover */
    gpuhist_DRIPostValidateTree(&a, NULL, VTOther);
    assert(shared_area->drawable_lock.lock == 7);
    /* Explicit model-only recovery for cleanup. A real owner must retain
     * mappings/BOs and prove drain; clearing this latch is not a runtime API. */
    port.fault = NULL; shared_area->drawable_lock.lock = 0;
    gpuhist_DRILock(screen, 0);
    lock_failure = TRUE; gpuhist_DRILock(screen, DRM_LOCK_QUIESCENT); assert(port.fault);
    lock_failure = FALSE; port.fault = NULL;
    unlock_failure = TRUE; gpuhist_DRIUnlock(screen); assert(port.fault);
    unlock_failure = FALSE; port.fault = NULL;
    gpuhist_DRIUnlock(screen); assert(!port.fault); /* failed unlock retained its reference */
    gpuhist_DRILock(screen, 0);
    xddx_legacy_window_fini(&a); xddx_legacy_window_fini(&b);
    xddx_extensions_close();
    assert(!CheckExtension(XF86DRINAME) && !gpuhist_dri_loader_loaded());
    gpuhist_DRICloseScreen(screen);
    assert(!contexts && !drm_live && !sarea);
    gpuhist_DRIDestroyInfoRec(info); gpuhist_DRIDestroyInfoRec(NULL);
    xddx_free_all();
    assert(!allocations && !port.blocks && !port.resource_db && !port.legacy_dix);
    for (unsigned i = 0; i < 64; i++) assert(!tags[i]);
}
int main(void)
{
    generation(); serverGeneration++; generation();
    xddx_current = NULL;
    puts("Whole original DRI server/loader/protocol: native visual registration, copied requests/replies, namespace isolation, OOM retry, callbacks and two generations PASS (modeled DRM only)");
    return 0;
}
