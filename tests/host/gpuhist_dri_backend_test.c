/* SPDX-License-Identifier: MIT
 * Whole retained DRI module -> actual 22 native imports -> same DRI1 DMA
 * device. Only the platform's memory/idle/auth/revoke are modeled. */
#define _POSIX_C_SOURCE 200112L
#define _XF86DRI_SERVER_
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include "dri_backend.h"
#include "dri.h"
#include "sarea.h"
#include "dri_protocol.h"
/* This TU deliberately never includes dri1_dma.h: its old private record
 * names and modern libdrm's public names are separate compilation domains. */
extern struct drm_device *backend_device_open(unsigned private_offset);
extern int backend_device_close(void);
extern unsigned backend_allocations(void);
extern void backend_busy(bool);
extern void backend_revoked(bool);
extern void backend_revoke_error(bool);
extern unsigned backend_revokes(void);
extern int backend_dma_close_attempt(void);
extern void *backend_sarea(void);
extern void backend_sarea_offset(unsigned);
extern void backend_device_quarantined(bool);
extern int backend_context(struct dri1_server *, unsigned, int);

static struct xddx port;
static struct gpuhist_dri_backend backend;
static struct dri1_server server;
static unsigned native_allocations, caller_id = 91, context_destroys, swaps, ddx_swaps;
static unsigned attempts, fail_at;
static void *allocate(void *ctx, unsigned long bytes)
{ (void)ctx; if (++attempts == fail_at) return NULL; void *p = calloc(1, bytes); if (p) native_allocations++; return p; }
static void release(void *ctx, void *p, unsigned long bytes)
{ (void)ctx; (void)bytes; assert(native_allocations && p); native_allocations--; free(p); }
static uint64_t now(void *ctx) { (void)ctx; return 1234; }
static const struct xddx_services services = {.alloc=allocate, .free=release, .now_us=now};
static ClientPtr expected_client;
static uint32_t caller(void *ctx)
{ assert(ctx == &port && xddx_extension_client() == expected_client); return caller_id; }
static int auth(void *ctx, uint32_t magic) { assert(ctx == &port); return magic == 817 ? 0 : -13; }
extern int backend_revoke(void *);
static void swap(int fd, void *old, void *next)
{
    assert(fd > 0 && next == (void *)0x200);
    assert(old == NULL || old == (void *)0x100);
    swaps++;
    drm_context_t invalid = 0;
    assert(gpuhist_drmCreateContext(fd, &invalid) < 0); /* no callback reentry */
    int count=-1;
    assert(!gpuhist_drmGetReservedContextList(fd, &count) && !count);
}
static void destroy_context(ScreenPtr screen, drmContext context, gpuhist_DRIContextType store)
{ assert(screen == &port.screens[0].screen && context && store); context_destroys++; }
static void ddx_swap(ScreenPtr screen, gpuhist_DRISyncType sync, gpuhist_DRIContextType old_type,
                     void *old, gpuhist_DRIContextType next_type, void *next)
{
    assert(screen == &port.screens[0].screen);
    assert(sync == gpuhist_DRI_NO_SYNC || sync == gpuhist_DRI_3D_SYNC);
    assert(old_type >= 0 && next_type >= 0 && (old || next));
    ddx_swaps++;
}
Bool xf86EnableVTSwitch(Bool enable) { return enable; }
void miPointerPosition(int *x, int *y) { *x = port.cursor_x; *y = port.cursor_y; }

static void imports(void)
{
    assert(!gpuhist_drmAvailable());
    struct drm_device *device = backend_device_open(4096);
    struct dri1_server_config config = {.generation=7, .owner=91,
        .framebuffer=0xe0000000u, .framebuffer_bytes=4*1024*1024,
        .driver="s3v", .busid="pci:0000:01:00.0", .ctx=&port, .auth=auth, .revoke=backend_revoke};
    assert(!dri1_server_bind(&server, device, &config));
    assert(backend_dma_close_attempt() == -16); /* core cannot free its server's SHM */
    assert(gpuhist_dri_backend_bind(&backend, &server, caller, &port));
    assert(!gpuhist_dri_backend_sarea_layout(sizeof(XF86DRISAREARec)));
    assert(!gpuhist_dri_backend_bind(&backend, &server, caller, &port));
    assert(gpuhist_drmAvailable());
    assert(gpuhist_drmOpen("trident", NULL) < 0);
    assert(gpuhist_drmOpen("s3v", "pci:forged") < 0);
    int fd = gpuhist_drmOpen("s3v", NULL); assert(fd > 0);
    assert(gpuhist_drmOpen("s3v", NULL) == -16);
    assert(gpuhist_drmSetBusid(fd, "pci:forged") == -13);
    assert(!gpuhist_drmSetBusid(fd, "pci:0000:01:00.0"));
    assert(gpuhist_drmSetBusid(fd + 1, "pci:0000:01:00.0") < 0);
    assert(!gpuhist_drmAuthMagic(fd, 817) && gpuhist_drmAuthMagic(fd, 91) == -13);
    drm_handle_t handle = 999;
    assert(gpuhist_drmAddMap(fd, 0xe0000000u, 8192, DRM_REGISTERS, 0, &handle) == -13 && handle == 999);
    assert(!gpuhist_drmAddMap(fd, 0, 8192, DRM_SHM, DRM_CONTAINS_LOCK, &handle) && handle == 1);
    void *mapping = NULL;
    assert(!gpuhist_drmMap(fd, handle, 8192, &mapping) && mapping == backend_sarea());
    assert(!gpuhist_drmAddMap(fd, 0xe0000000u, 4*1024*1024, DRM_FRAME_BUFFER, 0, &handle) && handle == 2);
    assert(gpuhist_drmMap(fd, handle, 8192, &mapping) == -13); /* no raw VRAM */
    int count = -1;
    drm_context_t *reserved = gpuhist_drmGetReservedContextList(fd, &count);
    assert(reserved && count == 1 && reserved[0] == 0);
    gpuhist_drmFreeReservedContextList(reserved);
    drm_context_t c1, c2;
    caller_id = 0;
    assert(gpuhist_drmCreateContext(fd, &c1) < 0);
    caller_id = 91;
    assert(!gpuhist_drmCreateContext(fd, &c1) && c1);
    assert(!backend_context(&server, 91, (int)c1));
    assert(backend_context(&server, 92, (int)c1) == -13);
    caller_id = 92;
    assert(!gpuhist_drmCreateContext(fd, &c2) && c2 != c1);
    assert(!gpuhist_drmSetContextFlags(fd, c1, DRM_CONTEXT_2DONLY));
    assert(gpuhist_drmSetContextFlags(fd, c1, 4) < 0);
    assert(!gpuhist_drmAddContextTag(fd, c1, (void *)0x100));
    assert(!gpuhist_drmAddContextTag(fd, c2, (void *)0x200));
    assert(gpuhist_drmGetContextTag(fd, c1) == (void *)0x100);
    assert(!gpuhist_drmGetLock(fd, c1, DRM_LOCK_QUIESCENT));
    assert(gpuhist_drmGetLock(fd, c2, 0) == -16);
    assert(gpuhist_drmUnlock(fd, c2) == -13);
    assert(!gpuhist_drmUnlock(fd, c1));
    assert(gpuhist_drmInstallSIGIOHandler(fd, swap) == 1);
    assert(!gpuhist_drmGetLock(fd, c2, 0) && swaps == 1);
    assert(!gpuhist_drmUnlock(fd, c2));
    volatile uint32_t *lock=mapping;
    *lock=7;
    assert(gpuhist_drmGetLock(fd, c2, 0) == -16 && *lock == 7); /* never steal */
    *lock=0;
    assert(gpuhist_drmRemoveSIGIOHandler(fd) == 1);
    assert(gpuhist_drmRemoveSIGIOHandler(fd) == 0); /* historical boolean, never -errno */
    assert(!gpuhist_drmDestroyContext(fd, c1));
    assert(gpuhist_drmGetContextTag(fd, c1) == (void *)0x100); /* remove tag LAST */
    assert(!gpuhist_drmDelContextTag(fd, c1));
    assert(!gpuhist_drmDestroyContext(fd, c2)); assert(!gpuhist_drmDelContextTag(fd, c2));
    drm_drawable_t drawable;
    assert(!gpuhist_drmCreateDrawable(fd, &drawable) && drawable);
    assert(!gpuhist_drmDestroyDrawable(fd, drawable));
    assert(!server.closing); /* ordinary deletion does not stop other clients */
    unsigned retained = backend_allocations();
    *lock=7;
    backend_busy(true);
    assert(!gpuhist_dri_backend_preclose(fd) && server.closing && !server.drained);
    assert(backend_allocations() == retained && *lock == 7 && gpuhist_drmCreateContext(fd, &c1) < 0);
    assert(gpuhist_drmUnmap(mapping, 8192) < 0 && server.maps == 1);
    backend_busy(false); backend_revoke_error(true);
    assert(!gpuhist_dri_backend_preclose(fd) && !server.drained && server.maps == 1);
    backend_revoke_error(false); backend_revoked(true); /* generation already lost */
    assert(gpuhist_dri_backend_preclose(fd) && server.drained && !*lock && backend_revokes() >= 2);
    assert(!gpuhist_drmUnmap(mapping, 8192) && !server.maps);
    assert(!gpuhist_drmClose(fd));
    assert(gpuhist_dri_backend_unbind(&backend));
    assert(!dri1_server_unbind(&server));
    assert(!backend_device_close() && !backend_allocations());
    caller_id = 91;
    puts("Native DRI imports: all 22, SAME kernel SAREA/DMA device, context/file identity, maps, bounded locks, synchronous swap, idle/revoke retention PASS");
}
static void whole(const char *name, gpuhist_DRISwapMethod method, unsigned fail_finish)
{
    port=(struct xddx){.sv=&services}; xddx_current=&port;
    context_destroys=ddx_swaps=0;
    backend_revoked(false); backend_device_quarantined(false);
    struct drm_device *device = backend_device_open(sizeof(XF86DRISAREARec));
    struct dri1_server_config config = {.generation=7, .owner=91,
        .framebuffer=0xe0000000u, .framebuffer_bytes=4*1024*1024,
        .driver=name, .busid="pci:0000:01:00.0", .ctx=&port, .auth=auth, .revoke=backend_revoke};
    assert(!dri1_server_bind(&server, device, &config));
    assert(gpuhist_dri_backend_bind(&backend, &server, caller, &port));
    assert(gpuhist_dri_backend_sarea_layout(sizeof(XF86DRISAREARec)));
    assert(!gpuhist_dri_backend_sarea_layout(sizeof(XF86DRISAREARec) + 4));
    ScreenPtr screen = &port.screens[0].screen;
    VisualRec visual = {.vid=9, .class=4, .nplanes=16};
    screen->visuals=&visual; screen->numVisuals=1;
    ScrnInfoRec scrn = {.scrnIndex=0, .pScreen=screen}; xf86Screens[0] = &scrn;
    screen->myNum=0; screen->width=screen->height=64;
    screenInfo.screens[0]=screen; screenInfo.numScreens=1;
    gpuhist_DRIInfoPtr info = gpuhist_DRICreateInfoRec(); assert(info);
    info->drmDriverName=(char *)name; info->clientDriverName=(char *)name;
    info->busIdString=xddx_strdup(config.busid);
    info->SAREASize=8192; info->frameBufferPhysicalAddress=config.framebuffer;
    info->frameBufferSize=config.framebuffer_bytes; info->frameBufferStride=128;
    info->contextSize=64; info->maxDrawableTableEntry=2; info->ddxDrawableTableEntry=1;
    info->driverSwapMethod=method; info->bufferRequests=gpuhist_DRI_3D_WINDOWS_ONLY;
    info->SwapContext=ddx_swap;
    info->DestroyContext=destroy_context;
    int fd=-1, major=0, minor=0;
    unsigned before_init=native_allocations;
    backend_sarea_offset(sizeof(XF86DRISAREARec) + 4);
    assert(!gpuhist_DRIScreenInit(screen, info, &fd) && fd == -1 && !server.open);
    assert(native_allocations == before_init);
    backend_sarea_offset(sizeof(XF86DRISAREARec));
    assert(gpuhist_DRIScreenInit(screen, info, &fd));
    assert(gpuhist_driModuleData.setup(NULL, NULL, &major, &minor));
    if (fail_finish) fail_at=attempts + fail_finish;
    Bool finished=gpuhist_DRIFinishScreenInit(screen);
    fail_at=0;
    if (fail_finish) {
        assert(!finished);
        gpuhist_DRICloseScreen(screen);
        xddx_extensions_close();
        assert(gpuhist_dri_backend_unbind(&backend));
        assert(!dri1_server_unbind(&server) && !backend_device_close());
        gpuhist_DRIDestroyInfoRec(info); xddx_free_all();
        assert(!native_allocations && !backend_allocations());
        return;
    }
    assert(finished);
    assert(ddx_swaps == (method == gpuhist_DRI_HIDE_X_CONTEXT ? 1u : 0u));
    assert(gpuhist_DRIGetSAREAPrivate(screen) == (char *)backend_sarea() + sizeof(XF86DRISAREARec));
    assert(server.contexts[0].tag); /* REAL reserved kernel context */
    port.alloc_owner=1;
    __GLXvisualConfig glx_config={.vid=9, .class=4, .rgba=TRUE, .bufferSize=16};
    void *private_config=NULL;
    GlxSetVisualConfigs(1, &glx_config, &private_config);
    VisualID visual_id=9;
    assert(xddx_glx_bind(screen, &visual_id, 1));
    ClientRec client={.index=7}; assert(InitClientResources(&client));
    XID xid=FakeClientID(7); drmContext hwcontext;
    assert(gpuhist_DRICreateContext(screen, &visual, xid, &hwcontext));
    assert(!backend_context(&server, caller_id, (int)hwcontext));
    xXF86DRICreateContextReq request={(CARD8)CheckExtension(XF86DRINAME)->base,
        X_XF86DRICreateContext, sizeof(request)/4, 0, 9, (7u << CLIENTOFFSET) | 0x1000};
    unsigned char reply[32]; unsigned written=0;
    port.alloc_owner=0; caller_id=92; expected_client=&client;
    assert(xddx_extension_dispatch(&client, &request, sizeof(request), reply, sizeof(reply), &written) == Success);
    expected_client=NULL; caller_id=91;
    xXF86DRICreateContextReply response; memcpy(&response, reply, sizeof(response));
    assert(written == sizeof(response) && !port.alloc_owner && !xddx_extension_client());
    assert(!backend_context(&server, 92, (int)response.hHWContext));
    assert(backend_context(&server, 7, (int)response.hHWContext) == -13); /* X index is not a process */
    assert(xddx_resources_pending(1));
    gpuhist_DRIUnlock(screen);
    assert(!gpuhist_drmGetLock(fd, hwcontext, 0));
    assert(!gpuhist_drmUnlock(fd, hwcontext));
    gpuhist_DRILock(screen, 0);
    assert(ddx_swaps == (method == gpuhist_DRI_HIDE_X_CONTEXT ? 3u : 0u));
    unsigned client_retained=native_allocations;
    backend_busy(true);
    FreeClientResources(&client);
    assert(xddx_client_closing(&client) && !xddx_client_active(&client));
    assert(!context_destroys && native_allocations == client_retained);
    assert(gpuhist_drmGetContextTag(fd, hwcontext));
    ClientRec forged={.index=7}; FreeClientResources(&forged);
    assert(xddx_client_closing(&client) && !InitClientResources(&forged));
    xddx_free_all(); xddx_free_owner(1); xddx_resources_reset();
    assert(native_allocations == client_retained && port.resource_db);
    xddx_extensions_close();
    assert(CheckExtension(XF86DRINAME)); /* drain failed; callbacks stay installed */
    backend_busy(false);
    FreeClientResources(&client);
    assert(!xddx_client_closing(&client) && !xddx_client_active(&client) && context_destroys == 2);
    assert(!gpuhist_drmGetContextTag(fd, hwcontext));
    unsigned retained=backend_allocations(), native_retained=native_allocations;
    backend_busy(true);
    gpuhist_DRICloseScreen(screen);
    assert(server.open && server.maps == 1 && server.contexts[0].tag);
    assert(retained == backend_allocations() && native_retained == native_allocations);
    assert(!gpuhist_dri_backend_unbind(&backend) && backend_dma_close_attempt() == -16);
    backend_busy(false); backend_revoked(true);
    gpuhist_DRICloseScreen(screen); /* cleanup authority survives generation loss */
    assert(!server.open && !server.maps && !server.contexts[0].tag);
    xddx_extensions_close();
    assert(gpuhist_dri_backend_unbind(&backend));
    assert(!dri1_server_unbind(&server));
    assert(!backend_device_close() && !backend_allocations());
    gpuhist_DRIDestroyInfoRec(info);
    xddx_glx_release(~0ul);
    xddx_free_all();
    assert(!native_allocations);
    puts("Whole historical DRI: REAL kernel-context list/tags, loader imports, FinishScreenInit, shared SAREA, failed CloseScreen pins all records then retries after revoke PASS");
}
int main(void)
{
    port.sv=&services; xddx_current=&port;
    imports(); whole("s3v", gpuhist_DRI_KERNEL_SWAP, 0);
    serverGeneration++;
    whole("trident_dri", gpuhist_DRI_HIDE_X_CONTEXT, 0);
    for (unsigned failure=1; failure<=3; ++failure) {
        serverGeneration++;
        whole("trident_dri", gpuhist_DRI_HIDE_X_CONTEXT, failure);
    }
    puts("Original Trident HIDE_X_CONTEXT: actual synchronous DRI/DDX swaps, three FinishScreenInit OOM rollbacks and exact allocation ledgers PASS");
    return 0;
}
