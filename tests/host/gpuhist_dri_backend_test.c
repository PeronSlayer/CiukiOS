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
#include "dri_transport.h"
#include "xddx_legacy.h"
#include "dri.h"
#include "sarea.h"
#include "dristruct.h"
#include "dri_protocol.h"
#include "trident_ddx.h"
#include "s3v_ddx.h"
/* This TU deliberately never includes dri1_dma.h: its old private record
 * names and modern libdrm's public names are separate compilation domains. */
extern struct drm_device *backend_device_open(unsigned private_offset);
extern struct drm_device *backend_device_open_s3v(unsigned private_offset);
extern int backend_command(void *, unsigned, const void *, size_t);
extern int backend_master(void *);
extern void backend_master_error(bool);
extern void backend_command_error(bool);
extern int backend_device_close(void);
extern unsigned backend_allocations(void);
extern void backend_busy(bool);
extern void backend_idle_limit(bool, unsigned);
extern unsigned backend_idle_calls(void);
extern void backend_guard_probe(bool);
extern void backend_revoked(bool);
extern void backend_live_fail(unsigned);
extern unsigned backend_live_calls(void);
extern void backend_revoke_error(bool);
extern unsigned backend_revokes(void);
extern int backend_dma_close_attempt(void);
extern void *backend_sarea(void);
extern void backend_sarea_offset(unsigned);
extern void backend_device_quarantined(bool);
extern int backend_context(struct dri1_server *, unsigned, int);
extern int backend_submit_probe(unsigned, int, unsigned);
extern void backend_grant(unsigned, unsigned, unsigned char, bool);
extern void backend_check_grant(unsigned, unsigned, unsigned char);
extern int backend_begin(unsigned);
extern unsigned backend_reclaims(void);
extern unsigned backend_last_revoke_owner(void);

static struct xddx port;
static struct gpuhist_dri_backend backend;
static struct dri1_server server;
static struct gpuhist_dri_transport native_transport;
static bool transport_mode;
static unsigned auth_calls;
static bool auth_failure;
static unsigned native_allocations, caller_id = 91, context_destroys, swaps, ddx_swaps;
static unsigned attempts, fail_at;
static unsigned fail_live_at, setup_live_calls;
static bool busy_on_allocation_failure;
static bool scoped_context;
static unsigned fb_access_changes;
static void fb_access(int screen, Bool enabled)
{
    assert(!screen);
    if (enabled) assert(server.resource_depth && backend_begin(caller_id) < 0);
    fb_access_changes++;
}
static gpuhist_DRIDrawablePrivPtr drawable_private(WindowPtr window)
{
    gpuhist_DRIDrawablePrivPtr result=NULL;
    for (unsigned i=0; i<XDDX_LEGACY_PRIVATES; ++i) if (window->legacyPrivates[i].ptr) {
        assert(!result);
        result=window->legacyPrivates[i].ptr;
    }
    return result;
}
static void *allocate(void *ctx, unsigned long bytes)
{
    (void)ctx;
    if (++attempts == fail_at) {
        if (busy_on_allocation_failure) backend_busy(true);
        return NULL;
    }
    void *p = calloc(1, bytes);
    if (p) native_allocations++;
    return p;
}
static void release(void *ctx, void *p, unsigned long bytes)
{ (void)ctx; (void)bytes; assert(native_allocations && p); native_allocations--; free(p); }
static uint64_t now(void *ctx) { (void)ctx; return 1234; }
static void diagnostic(void *ctx, const char *fmt, va_list ap) { (void)ctx; vfprintf(stderr, fmt, ap); fputc('\n', stderr); }
static const struct xddx_services services = {.alloc=allocate, .free=release, .now_us=now, .log=diagnostic};
static ClientPtr expected_client;
static uint32_t caller(void *ctx)
{
    assert(ctx == &port && xddx_extension_client() == expected_client);
    return native_transport.server ? gpuhist_dri_transport_caller(&native_transport) : caller_id;
}
static int auth(void *ctx, uint32_t magic)
{
    assert(ctx == &port);
    ++auth_calls;
    if (auth_failure) return -5;
    return native_transport.server ? gpuhist_dri_transport_auth(&native_transport, magic) :
        magic == 817 ? 0 : -13;
}
extern int backend_revoke(void *);
extern int backend_reclaim(void *, unsigned);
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
{
    assert(screen == &port.screens[0].screen && context && store);
    context_destroys++;
    if (scoped_context) {
        assert(server.resource_depth && dri1_server_live(&server) < 0 && backend_begin(caller_id) < 0);
        assert(dri1_server_client_close(&server, caller_id) == -16);
        assert(!gpuhist_dri_backend_preclose((int)server.fd));
        drm_context_t invalid=0;
        assert(gpuhist_drmCreateContext((int)server.fd, &invalid) < 0 && !invalid);
        backend_busy(true); /* a second idle AFTER unlink would now fail */
    }
}
static void ddx_swap(ScreenPtr screen, gpuhist_DRISyncType sync, gpuhist_DRIContextType old_type,
                     void *old, gpuhist_DRIContextType next_type, void *next)
{
    assert(screen == &port.screens[0].screen);
    assert(sync == gpuhist_DRI_NO_SYNC || sync == gpuhist_DRI_3D_SYNC);
    assert(old_type >= 0 && next_type >= 0 && (old || next));
    ddx_swaps++;
}

static int native_context(ClientPtr client, unsigned owner, XID xid, drmContext *hardware)
{
    xXF86DRICreateContextReq r={(CARD8)CheckExtension(XF86DRINAME)->base,
        X_XF86DRICreateContext, sizeof(r)/4, 0,
        (CARD32)screenInfo.screens[0]->visuals[0].vid, (CARD32)xid};
    unsigned char reply[32]; unsigned written=0, saved_caller=caller_id;
    assert(!expected_client);
    expected_client=client; caller_id=owner;
    int e=xddx_extension_dispatch(client, &r, sizeof(r), reply, sizeof(reply), &written);
    expected_client=NULL; caller_id=saved_caller;
    if (!e) {
        xXF86DRICreateContextReply response; memcpy(&response, reply, sizeof(response));
        assert(written == sizeof(response) && response.hHWContext);
        *hardware=response.hHWContext;
    } else assert(!written);
    return e;
}
static bool native_auth(ClientPtr client, unsigned owner, unsigned magic)
{
    xXF86DRIAuthConnectionReq r={(CARD8)CheckExtension(XF86DRINAME)->base,
        X_XF86DRIAuthConnection, sizeof(r)/4, 0, magic};
    unsigned char reply[32]; unsigned written=0, saved_caller=caller_id;
    assert(!expected_client);
    expected_client=client; caller_id=owner;
    assert(!xddx_extension_dispatch(client, &r, sizeof(r), reply, sizeof(reply), &written));
    expected_client=NULL; caller_id=saved_caller;
    xXF86DRIAuthConnectionReply response; memcpy(&response, reply, sizeof(response));
    assert(written == sizeof(response));
    return response.authenticated;
}

static void imports(void)
{
    assert(!gpuhist_drmAvailable());
    struct drm_device *device = backend_device_open(4096);
    struct dri1_server_config config = {.generation=7, .owner=91,
        .framebuffer=0xe0000000u, .framebuffer_bytes=4*1024*1024,
        .driver="s3v", .busid="pci:0000:01:00.0", .ctx=&port, .auth=auth, .revoke=backend_revoke, .reclaim=backend_reclaim};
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
    assert(dri1_server_resource_end(&server) == -22);
    assert(!gpuhist_dri_backend_resource_begin(fd, c1, 1234) && !server.resource_depth);
    assert(!gpuhist_dri_backend_resource_begin(fd, 1234, 0) && !server.resource_depth);
    assert(!gpuhist_dri_backend_resource_begin(fd, 0, 1234) && !server.resource_depth);
    assert(!gpuhist_drmGetLock(fd, c1, 0));
    *lock |= 0x40000000u; /* DRM contention does not invalidate ownership */
    unsigned idle_before=backend_idle_calls();
    backend_guard_probe(true); backend_idle_limit(true, 1);
    assert(gpuhist_dri_backend_resource_begin(fd, c1, 0));
    assert(server.resource_depth == 1 && !server.locked && !*lock);
    assert(gpuhist_dri_backend_resource_begin(fd, 0, 0) && server.resource_depth == 2);
    assert(backend_idle_calls() == idle_before + 1 && backend_begin(91) < 0);
    assert(!gpuhist_dri_backend_preclose(fd) && dri1_server_unbind(&server) == -16);
    assert(!gpuhist_drmDestroyContext(fd, c1));
    assert(gpuhist_drmGetContextTag(fd, c1) == (void *)0x100); /* remove tag LAST */
    assert(!gpuhist_drmDelContextTag(fd, c1));
    gpuhist_dri_backend_resource_end();
    assert(server.resource_depth == 1 && backend_begin(92) < 0);
    gpuhist_dri_backend_resource_end();
    assert(!server.resource_depth && !backend_begin(92) && !server.closing);
    assert(backend_idle_calls() == idle_before + 1);
    backend_guard_probe(false); backend_idle_limit(false, 0);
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
static void creation_oom(ScreenPtr screen, VisualPtr visual)
{
    /* Fail each reservation/private allocation with teardown now busy.
     * No GPU state may have been created, no idle/rollback may be needed,
     * and retry must have no stale XID, tag or resource reservation. */
    for (unsigned failure=1; failure<=2; ++failure) {
        XID xid=FakeClientID(7);
        unsigned before=native_allocations, next=server.next_context, idle=backend_idle_calls();
        drmContext context=0xdead;
        fail_at=attempts+failure; busy_on_allocation_failure=true;
        assert(!gpuhist_DRICreateContext(screen, visual, xid, &context) && !context);
        fail_at=0; busy_on_allocation_failure=false; backend_busy(false);
        assert(native_allocations == before && server.next_context == next && backend_idle_calls() == idle);
        assert(!xddx_resources_busy());
    }
    struct _WindowStub window={.drawable={.id=FakeClientID(7), .pScreen=screen,
        .width=64, .height=64}, .viewable=TRUE};
    window.clipList.extents=(BoxRec){0,0,64,64};
    assert(xddx_legacy_window_init(&window));
    for (unsigned failure=1; failure<=2; ++failure) {
        unsigned before=native_allocations, next=server.next_drawable, idle=backend_idle_calls();
        drmDrawable drawable=0xdead;
        fail_at=attempts+failure; busy_on_allocation_failure=true;
        assert(!gpuhist_DRICreateDrawable(screen, window.drawable.id, &window.drawable, &drawable) && !drawable);
        fail_at=0; busy_on_allocation_failure=false; backend_busy(false);
        assert(native_allocations == before && server.next_drawable == next && backend_idle_calls() == idle);
        assert(!drawable_private(&window) && !xddx_resources_busy());
    }
    xddx_legacy_window_fini(&window);
    puts("Native DRI creation: all context/drawable tracking allocations precede GPU state, busy-on-OOM PASS");
}

static Bool create_context_oom(ScreenPtr screen, VisualPtr visual, drmContext hw, void *config,
                               gpuhist_DRIContextType store)
{
    (void)screen; (void)visual; (void)hw; (void)config; (void)store;
    fail_at=attempts+1; busy_on_allocation_failure=true;
    assert(!xalloc(64));
    fail_at=0; busy_on_allocation_failure=false;
    return FALSE;
}

static int unexpected_user_read(void *ctx, void *out, uint32_t address, uint32_t bytes)
{ (void)ctx; (void)out; (void)address; (void)bytes; assert(!"native protocol is already copied"); return -14; }
static int unexpected_user_write(void *ctx, uint32_t address, const void *in, uint32_t bytes)
{ (void)ctx; (void)in; (void)address; (void)bytes; assert(!"native protocol is already copied"); return -14; }
static void copied_native_roundtrip(ScreenPtr screen, gpuhist_DRIInfoPtr info)
{
    assert(!gpuhist_dri_transport_leave(&native_transport)); /* ScreenInit server scope */
    int identity=0;
    uint32_t owner=0, magic=0;
    assert(!gpuhist_dri_file_open(&native_transport, &identity, 202, &owner));
    assert(owner != 7 && owner != server.config.owner); /* X index and server differ */
    assert(!gpuhist_dri_file_magic(&native_transport, &identity, 202, &magic));
    const struct drm_user_copy u={.read=unexpected_user_read, .write=unexpected_user_write};
    ClientRec client={.index=7}; assert(InitClientResources(&client));
    unsigned calls=auth_calls;
    assert(!gpuhist_dri_transport_enter_server(&native_transport));
    assert(!native_auth(&client,server.config.owner,magic));
    assert(auth_calls == calls && !native_transport.files[0].authenticated);
    assert(!gpuhist_dri_transport_leave(&native_transport));
    assert(!gpuhist_dri_transport_enter(&native_transport, &identity, 202, &u));
    drmContext hardware=0;
    assert(!native_auth(&client, owner, magic + 1));
    assert(auth_calls == calls && !native_transport.files[0].authenticated);
    /* A rejected native identity must not consume/grant the pending magic.
     * Exercise the ORIGINAL protocol handler and real per-file transport,
     * with actual X client generations; no permissive auth stub. */
    ClientRec peer={.index=8}; assert(InitClientResources(&peer));
    backend.clients[0].client=&peer;
    backend.clients[0].generation=xddx_client_generation((unsigned)peer.index);
    backend.clients[0].owner=owner;
    assert(!native_auth(&client,owner,magic));
    assert(auth_calls == calls && !native_transport.files[0].authenticated &&
        backend.clients[0].client == &peer);
    backend.clients[0].client=&client;
    backend.clients[0].generation=xddx_client_generation((unsigned)client.index)+1;
    assert(!native_auth(&client,owner,magic));
    assert(auth_calls == calls && !native_transport.files[0].authenticated);
    memset(backend.clients,0,sizeof(backend.clients));
    for (unsigned i=0; i<DRI1_SERVER_CONTEXTS; ++i) {
        backend.clients[i].client=&peer;
        backend.clients[i].generation=xddx_client_generation((unsigned)peer.index);
        backend.clients[i].owner=1000+i;
    }
    assert(!native_auth(&client,owner,magic));
    assert(auth_calls == calls && !native_transport.files[0].authenticated);
    for (unsigned i=0; i<DRI1_SERVER_CONTEXTS; ++i)
        assert(backend.clients[i].owner == 1000+i && backend.clients[i].client == &peer);
    memset(backend.clients,0,sizeof(backend.clients));
    FreeClientResources(&peer);
    auth_failure=true;
    assert(!native_auth(&client,owner,magic));
    ++calls;
    assert(auth_calls == calls && !native_transport.files[0].authenticated);
    for (unsigned i=0; i<DRI1_SERVER_CONTEXTS; ++i) assert(!backend.clients[i].owner);
    auth_failure=false;
    assert(native_auth(&client, owner, magic)); /* original XF86DRI dispatch */
    assert(auth_calls == calls+1 && native_transport.files[0].authenticated &&
        backend.clients[0].client == &client && backend.clients[0].owner == owner &&
        backend.clients[0].generation == xddx_client_generation((unsigned)client.index));
    assert(!native_auth(&client, owner, magic)); /* consumed original magic */
    assert(auth_calls == calls+1);
    assert(!native_context(&client, owner, (7u << CLIENTOFFSET) | 1u, &hardware));
    assert(hardware && !backend_context(&server, owner, (int)hardware));
    assert(backend_context(&server, client.index, (int)hardware) == -13);
    assert(!gpuhist_dri_transport_leave(&native_transport));
    unsigned retained=native_allocations, dma_retained=backend_allocations();
    backend_busy(true);
    FreeClientResources(&client);
    assert(xddx_client_closing(&client) && !xddx_client_active(&client) &&
        native_allocations == retained);
    assert(gpuhist_dri_file_close(&native_transport, &identity, 202) == -16);
    assert(!gpuhist_dri_transport_caller(&native_transport) && backend_allocations() == dma_retained);
    backend_busy(false); backend_revoked(true);
    assert(!gpuhist_dri_file_close(&native_transport, &identity, 202));
    FreeClientResources(&client);
    assert(!xddx_client_active(&client));
    gpuhist_DRICloseScreen(screen);
    assert(!server.open && !server.maps && !native_transport.server && !server.file_transport);
    xddx_extensions_close();
    assert(gpuhist_dri_backend_unbind(&backend));
    assert(!dri1_server_unbind(&server) && !backend_device_close());
    gpuhist_DRIDestroyInfoRec(info); xddx_glx_release(~0ul); xddx_free_all();
    assert(!native_allocations && !backend_allocations());
    puts("Original native DRI auth/context -> actual file transport: pre-grant foreign/stale/full-table refusal, magic replay refusal, XID/file separation and retained client death after generation loss PASS");
}

static void whole(const char *name, gpuhist_DRISwapMethod method, unsigned fail_finish)
{
    port=(struct xddx){.sv=&services}; xddx_current=&port;
    context_destroys=ddx_swaps=0;
    backend_revoked(false); backend_device_quarantined(false);
    struct drm_device *device = backend_device_open(sizeof(XF86DRISAREARec));
    struct dri1_server_config config = {.generation=7, .owner=91,
        .framebuffer=0xe0000000u, .framebuffer_bytes=4*1024*1024,
        .driver=name, .busid="pci:0000:01:00.0", .ctx=&port, .auth=auth, .revoke=backend_revoke, .reclaim=backend_reclaim};
    assert(!dri1_server_bind(&server, device, &config));
    if (transport_mode) {
        assert(!gpuhist_dri_transport_bind(&native_transport, &server));
        assert(!gpuhist_dri_transport_enter_server(&native_transport));
    }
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
    if (transport_mode && fail_finish == 6) assert(AllocateScreenPrivateIndex() >= 0);
    unsigned before_init=native_allocations;
    if (transport_mode && fail_finish == 6) {
        /* The native screen private is now reserved BEFORE drmOpen.
         * OOM cannot leave an untracked fd when scope/idle refuse close. */
        fail_at=attempts + 1; busy_on_allocation_failure=true;
        assert(!gpuhist_DRIScreenInit(screen, info, &fd));
        fail_at=0; busy_on_allocation_failure=false;
        assert(!server.open && !server.fd && native_transport.server == &server && fd == -1 &&
            native_allocations == before_init);
        unsigned retained=native_allocations, dma_retained=backend_allocations();
        assert(port.historical_dri_drain(&backend) == -16); /* current scope */
        assert(!gpuhist_dri_transport_leave(&native_transport));
        assert(port.historical_dri_drain(&backend) == -16); /* physical idle */
        assert(native_transport.server == &server && native_allocations == retained &&
            backend_allocations() == dma_retained);
        backend_busy(false); backend_revoked(true);
        assert(!port.historical_dri_drain(&backend));
        assert(!server.open && !native_transport.server && !server.file_transport);
        assert(gpuhist_dri_backend_unbind(&backend));
        assert(!dri1_server_unbind(&server) && !backend_device_close());
        gpuhist_DRIDestroyInfoRec(info); xddx_free_all();
        assert(!native_allocations && !backend_allocations());
        puts("Native DRI failed ScreenInit: OOM precedes open, scope/idle refusal retains transport, native drain retires the pin after loss PASS");
        return;
    }
    if (!transport_mode) {
        backend_sarea_offset(sizeof(XF86DRISAREARec) + 4);
        assert(!gpuhist_DRIScreenInit(screen, info, &fd) && fd == -1 && !server.open);
        assert(native_allocations == before_init);
        backend_sarea_offset(sizeof(XF86DRISAREARec));
    }
    assert(gpuhist_DRIScreenInit(screen, info, &fd));
    assert(gpuhist_driModuleData.setup(NULL, NULL, &major, &minor));
    assert(gpuhist_dri_extension_start());
    if (fail_finish && fail_finish <= 3) fail_at=attempts + fail_finish;
    Bool finished=gpuhist_DRIFinishScreenInit(screen);
    fail_at=0;
    if (fail_finish && fail_finish <= 3) {
        assert(!finished);
        if (transport_mode) {
            assert(!gpuhist_dri_transport_leave(&native_transport));
        }
        gpuhist_DRICloseScreen(screen);
        assert(!native_transport.server && !server.file_transport);
        xddx_extensions_close();
        assert(gpuhist_dri_backend_unbind(&backend));
        assert(!dri1_server_unbind(&server) && !backend_device_close());
        gpuhist_DRIDestroyInfoRec(info); xddx_free_all();
        assert(!native_allocations && !backend_allocations());
        return;
    }
    assert(finished);
    if (fail_finish == 4) {
        /* A constructor's tag rollback can fail independently of OOM.
         * Its private stays discoverable without a recovery allocation. */
        drmContext orphan=0;
        assert(!gpuhist_drmCreateContext(fd, &orphan));
        assert(!gpuhist_drmAddContextTag(fd, orphan, (void *)0x1234));
        unsigned before=native_allocations;
        backend_busy(true);
        assert(!gpuhist_DRICreateContextPrivFromHandle(screen, orphan, 0));
        assert(native_allocations == before + 1 && gpuhist_drmGetContextTag(fd, orphan) == (void *)0x1234);
        gpuhist_DRICloseScreen(screen);
        gpuhist_DRICloseScreen(screen);
        assert(server.open && native_allocations == before + 1);
        backend_busy(false); backend_revoked(true);
        gpuhist_DRICloseScreen(screen);
        assert(!server.open && !server.maps && !gpuhist_drmGetContextTag(fd, orphan));
        xddx_extensions_close();
        assert(gpuhist_dri_backend_unbind(&backend) && !dri1_server_unbind(&server));
        assert(!backend_device_close() && !backend_allocations());
        gpuhist_DRIDestroyInfoRec(info); xddx_free_all();
        assert(!native_allocations);
        puts("Native DRI constructor rollback: busy tag failure retained without allocation, generation-loss close retries PASS");
        return;
    }
    assert(ddx_swaps == (method == gpuhist_DRI_HIDE_X_CONTEXT ? 1u : 0u));
    assert(gpuhist_DRIGetSAREAPrivate(screen) == (char *)backend_sarea() + sizeof(XF86DRISAREARec));
    assert(server.contexts[0].tag); /* REAL reserved kernel context */
    port.alloc_owner=1;
    __GLXvisualConfig glx_config={.vid=9, .class=4, .rgba=TRUE, .bufferSize=16};
    void *private_config=NULL;
    GlxSetVisualConfigs(1, &glx_config, &private_config);
    VisualID visual_id=9;
    assert(xddx_glx_bind(screen, &visual_id, 1));
    if (transport_mode) { copied_native_roundtrip(screen, info); return; }
    ClientRec client={.index=7}; assert(InitClientResources(&client));
    creation_oom(screen, &visual);
    if (fail_finish == 5) {
        unsigned before=native_allocations, destroys=context_destroys;
        info->CreateContext=create_context_oom;
        XID failed_id=FakeClientID(7); drmContext hw=0xdead;
        assert(!gpuhist_DRICreateContext(screen, &visual, failed_id, &hw) && !hw);
        assert(native_allocations == before + 2 && xddx_resources_pending(1));
        assert(gpuhist_drmGetContextTag(fd, server.next_context));
        assert(!gpuhist_DRIDestroyContext(screen, failed_id) && context_destroys == destroys);
        assert(native_allocations == before + 2); /* BOTH private and DIX record retained */
        backend_busy(false); backend_revoked(true);
        assert(gpuhist_DRIDestroyContext(screen, failed_id));
        assert(native_allocations == before && context_destroys == destroys);
        FreeClientResources(&client); xddx_resources_reset();
        gpuhist_DRICloseScreen(screen);
        assert(!server.open && !server.maps);
        xddx_extensions_close();
        assert(gpuhist_dri_backend_unbind(&backend) && !dri1_server_unbind(&server));
        assert(!backend_device_close() && !backend_allocations());
        gpuhist_DRIDestroyInfoRec(info); xddx_glx_release(~0ul); xddx_free_all();
        assert(!native_allocations);
        puts("Native DRI callback OOM: precommitted client registration retained across busy rollback, no duplicate DDX destruction PASS");
        return;
    }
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
    struct _WindowStub a={.drawable={.id=FakeClientID(7), .pScreen=screen,
        .width=64, .height=64}, .viewable=TRUE};
    a.clipList.extents=(BoxRec){0,0,64,64};
    assert(xddx_legacy_window_init(&a));
    drmDrawable drawable_a, duplicate;
    assert(gpuhist_DRICreateDrawable(screen, a.drawable.id, &a.drawable, &drawable_a));
    assert(gpuhist_DRICreateDrawable(screen, a.drawable.id, &a.drawable, &duplicate) && duplicate == drawable_a);
    assert(drawable_private(&a)->refCount == 2);
    unsigned idle_drawable=backend_idle_calls();
    assert(gpuhist_DRIDestroyDrawable(screen, a.drawable.id, &a.drawable));
    assert(drawable_private(&a)->refCount == 1 && backend_idle_calls() == idle_drawable);
    backend_idle_limit(true, 1); backend_guard_probe(true);
    assert(gpuhist_DRIDestroyDrawable(screen, a.drawable.id, &a.drawable));
    assert(!drawable_private(&a) && backend_idle_calls() == idle_drawable + 1 && !server.resource_depth);
    backend_idle_limit(false, 0); backend_guard_probe(false);
    assert(!gpuhist_DRIDestroyDrawable(screen, a.drawable.id, &a.drawable));
    /* Keep a second drawable/fullscreen resource for failure/retry below. */
    a.drawable.id=FakeClientID(7);
    assert(gpuhist_DRICreateDrawable(screen, a.drawable.id, &a.drawable, &drawable_a));
    scrn.frameX1=scrn.frameY1=63; scrn.vtSema=TRUE; scrn.EnableDisableFBAccess=fb_access;
    unsigned accesses=fb_access_changes;
    unsigned before_fullscreen=native_allocations;
    fail_at=attempts+1; busy_on_allocation_failure=true;
    assert(!gpuhist_DRIOpenFullScreen(screen, &a.drawable));
    fail_at=0; busy_on_allocation_failure=false; backend_busy(false);
    assert(native_allocations == before_fullscreen && scrn.vtSema && !port.vt_switch_disabled);
    assert(!((XF86DRISAREAPtr)backend_sarea())->frame.fullscreen && fb_access_changes == accesses);
    assert(gpuhist_DRIOpenFullScreen(screen, &a.drawable));
    assert(!scrn.vtSema && port.vt_switch_disabled && ((XF86DRISAREAPtr)backend_sarea())->frame.fullscreen);
    assert(xddx_leave(&port) == -16);
    assert(xddx_enter(&port, &port.screens[0].layout, &port.mode) == -16);
    backend_idle_limit(true, 1); backend_guard_probe(true);
    assert(gpuhist_DRICloseFullScreen(screen, &a.drawable));
    backend_idle_limit(false, 0); backend_guard_probe(false);
    assert(scrn.vtSema && !port.vt_switch_disabled && !((XF86DRISAREAPtr)backend_sarea())->frame.fullscreen && fb_access_changes == accesses + 2);
    assert(gpuhist_DRIOpenFullScreen(screen, &a.drawable));
    drmContext second, peer, empty;
    XID second_id=(7u << CLIENTOFFSET) | 0x1001;
    assert(!native_context(&client, 93, second_id, &second));
    ClientRec other={.index=8}, no_resources={.index=9};
    assert(InitClientResources(&other) && InitClientResources(&no_resources));
    XID peer_id=(8u << CLIENTOFFSET) | 0x1000;
    assert(native_context(&other, 92, peer_id, &peer) == BadValue); /* cannot share another client's file */
    assert(native_context(&other, 91, peer_id, &peer) == BadValue); /* cannot borrow the server's file */
    assert(!native_context(&other, 94, peer_id, &peer));
    XID empty_id=(9u << CLIENTOFFSET) | 0x1000;
    assert(!native_context(&no_resources, 95, empty_id, &empty));
    backend_grant(92, 0, 0x92, true);
    backend_grant(93, 1, 0x93, false);
    backend_grant(94, 2, 0x94, false);
    backend_grant(95, 3, 0x95, false);
    /* A closing native client may have already deleted its last context.
     * Its file grants and aliases must STILL be reclaimed before reuse. */
    scoped_context=true; backend_guard_probe(true);
    unsigned idle_before=backend_idle_calls();
    assert(gpuhist_DRIDestroyContext(screen, empty_id));
    assert(backend_idle_calls() == idle_before + 1 && !server.resource_depth && !server.closing);
    assert(!gpuhist_drmGetContextTag(fd, empty));
    scoped_context=false; backend_guard_probe(false); backend_busy(false);
    assert(!backend_begin(95)); /* context deletion alone does not close its file */
    volatile uint32_t *lock=backend_sarea(); uint32_t retained_lock=*lock;
    unsigned reclaimed=backend_reclaims();
    FreeClientResources(&no_resources);
    assert(!xddx_client_active(&no_resources) && !xddx_client_closing(&no_resources));
    assert(backend_reclaims() == reclaimed + 1 && backend_last_revoke_owner() == 95);
    backend_check_grant(3, 0, 0); backend_check_grant(2, 94, 0x94);
    assert(*lock == retained_lock && backend_begin(95) == -13 && !server.closing);
    /* Same pointer/index, NEW native generation: old file token is refused,
     * a new authenticated file is accepted and reclaimed independently. */
    assert(InitClientResources(&no_resources));
    assert(native_context(&no_resources, 95, empty_id, &empty) == BadValue);
    assert(!native_auth(&no_resources, 95, 817)); /* old file cannot authenticate again */
    assert(!native_auth(&no_resources, 96, 999)); /* failed magic creates no association */
    assert(native_auth(&no_resources, 96, 817)); /* no context EVER needed for file cleanup */
    backend_grant(96, 3, 0x96, false);
    FreeClientResources(&no_resources);
    assert(backend_reclaims() == reclaimed + 2 && backend_last_revoke_owner() == 96);
    backend_check_grant(3, 0, 0);
    gpuhist_DRIUnlock(screen);
    assert(!gpuhist_drmGetLock(fd, response.hHWContext, 0));
    retained_lock=*lock; assert(retained_lock == (0x80000000u | response.hHWContext));
    unsigned destroys_before=context_destroys;
    unsigned client_retained=native_allocations;
    backend_busy(true);
    gpuhist_DRIDrawablePrivPtr pinned_drawable=drawable_private(&a);
    assert(pinned_drawable && pinned_drawable->refCount == 1);
    assert(!gpuhist_DRIDestroyDrawable(screen, a.drawable.id, &a.drawable));
    assert(drawable_private(&a) == pinned_drawable && pinned_drawable->refCount == 1);
    assert(!gpuhist_DRICloseFullScreen(screen, &a.drawable) && !scrn.vtSema &&
        ((XF86DRISAREAPtr)backend_sarea())->frame.fullscreen);
    assert(!gpuhist_DRIDestroyContext(screen, xid));
    assert(gpuhist_drmGetContextTag(fd, hwcontext) && !server.resource_depth);
    assert(context_destroys == destroys_before && native_allocations == client_retained);
    FreeClientResources(&client);
    assert(xddx_client_closing(&client) && !xddx_client_active(&client));
    assert(context_destroys == destroys_before && native_allocations == client_retained && *lock == retained_lock);
    backend_check_grant(0, 92, 0x92); backend_check_grant(1, 93, 0x93);
    assert(gpuhist_drmGetContextTag(fd, hwcontext));
    ClientRec forged={.index=7}; FreeClientResources(&forged);
    assert(xddx_client_closing(&client) && !InitClientResources(&forged));
    xddx_free_all(); xddx_free_owner(1); xddx_resources_reset();
    assert(native_allocations == client_retained && port.resource_db);
    xddx_extensions_close();
    assert(CheckExtension(XF86DRINAME)); /* drain failed; callbacks stay installed */
    backend_busy(false);
    backend_revoke_error(true);
    FreeClientResources(&client);
    assert(xddx_client_closing(&client) && native_allocations == client_retained && *lock == retained_lock);
    backend_check_grant(0, 92, 0x92); backend_check_grant(1, 93, 0x93);
    backend_revoke_error(false); backend_revoked(true); /* retained cleanup outlives admission */
    /* A corrupt live SHM word must fail BEFORE context unlink, without
     * overwriting the other context's lock or dropping the real tag. */
    *lock=0x80000000u | peer;
    assert(!gpuhist_DRIDestroyContext(screen, request.context));
    assert(*lock == (0x80000000u | peer) && gpuhist_drmGetContextTag(fd, response.hHWContext));
    assert(!server.resource_depth && native_allocations == client_retained && context_destroys == destroys_before);
    *lock=retained_lock;
    FreeClientResources(&client);
    assert(!xddx_client_closing(&client) && !xddx_client_active(&client) && context_destroys == destroys_before + 3);
    assert(!drawable_private(&a) && scrn.vtSema && !((XF86DRISAREAPtr)backend_sarea())->frame.fullscreen);
    xddx_legacy_window_fini(&a);
    assert(!*lock && !server.locked);
    backend_check_grant(0, 0, 0); backend_check_grant(1, 0, 0);
    backend_check_grant(2, 94, 0x94); /* the OTHER native client's grants survive */
    assert(gpuhist_drmGetContextTag(fd, peer));
    reclaimed=backend_reclaims(); FreeClientResources(&client); /* idempotent dead-client retry */
    assert(backend_reclaims() == reclaimed);
    FreeClientResources(&other);
    backend_check_grant(2, 0, 0);
    assert(!gpuhist_drmGetContextTag(fd, peer));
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
    puts("Whole historical DRI: authenticated per-file client death, contextless grants, native generation reuse, dead/foreign locks, idle/revoke retention after generation loss, original DRI cleanup PASS");
}
/* The ORIGINAL family CloseScreen must retire real open files itself.
 * Identities without contexts cover grants that no DIX destructor owns.
 * Idle/revoke are physical models; every native/family destructor is real. */
static void transported_family_close(ScreenPtr screen, void (*close_screen)(ScreenPtr))
{
    assert(gpuhist_dri_extension_start());
    VisualRec visuals[16]; VisualID ids[16];
    unsigned count=(unsigned)port.glx[0].pending;
    bool rgba32=xf86Screens[screen->myNum]->bitsPerPixel == 32;
    assert(count && count <= 16);
    for (unsigned i=0; i<count; ++i) {
        ids[i]=i+1;
        visuals[i]=(VisualRec){.vid=ids[i], .class=4, .nplanes=rgba32 ? 24 : 16,
            .redMask=rgba32 ? 0xff0000 : 0xf800,
            .greenMask=rgba32 ? 0xff00 : 0x7e0, .blueMask=rgba32 ? 0xff : 0x1f};
    }
    screen->visuals=visuals; screen->numVisuals=(int)count;
    assert(xddx_glx_bind(screen,ids,(int)count));
    int identities[2]={0};
    uint32_t owners[2]={0}, magic=0;
    for (unsigned i=0; i<2; ++i)
        assert(!gpuhist_dri_file_open(&native_transport,&identities[i],202+i,&owners[i]));
    assert(!gpuhist_dri_file_magic(&native_transport,&identities[0],202,&magic));
    assert(!gpuhist_dri_transport_enter_server(&native_transport));
    assert(!dri1_server_auth(&server,magic));
    unsigned retained=native_allocations, dma_retained=backend_allocations();
    close_screen(screen); /* no destructor may retire a current server scope */
    assert(server.open && native_transport.current && !native_transport.closing &&
        native_allocations == retained && backend_allocations() == dma_retained);
    assert(!gpuhist_dri_transport_leave(&native_transport));
    const struct drm_user_copy user={.read=unexpected_user_read, .write=unexpected_user_write};
    assert(!gpuhist_dri_transport_enter(&native_transport,&identities[0],202,&user));
    ClientRec client={.index=7}; assert(InitClientResources(&client));
    drmContext hardware=0;
    assert(!native_context(&client,owners[0],(7u << CLIENTOFFSET) | 1u,&hardware));
    assert(hardware && !backend_context(&server,owners[0],(int)hardware));
    retained=native_allocations;
    close_screen(screen); /* nor may it retire a current authenticated client */
    assert(server.open && !native_transport.closing && native_allocations == retained);
    assert(!gpuhist_dri_transport_leave(&native_transport));
    backend_grant(owners[0],0,0x71,true); backend_grant(owners[1],1,0x72,false);
    unsigned before=attempts;
    fail_at=attempts+1; /* successful retirement needs no allocation */
    backend_busy(true);
    close_screen(screen);
    assert(server.open && native_transport.closing && !server.drained &&
        native_transport.files[0].identity == &identities[0] &&
        native_transport.files[1].identity == &identities[1] &&
        native_transport.files[0].magic == magic && !native_transport.files[0].closed &&
        !native_transport.files[1].closed && !native_transport.files[0].authenticated &&
        native_allocations == retained && backend_allocations() == dma_retained);
    backend_check_grant(0,owners[0],0x71); backend_check_grant(1,owners[1],0x72);
    assert(!gpuhist_dri_backend_unbind(&backend) && dri1_server_unbind(&server) == -16);
    backend_busy(false); backend_revoke_error(true);
    close_screen(screen);
    assert(server.open && native_transport.server == &server && !server.drained &&
        native_allocations == retained && backend_allocations() == dma_retained);
    backend_revoke_error(false); backend_revoked(true);
    close_screen(screen);
    /* Files are retired; a real DIX context still pins the native screen.
     * Safe partial teardown must survive another original CloseScreen. */
    assert(server.open && !native_transport.server && !server.file_transport &&
        !server.maps && xddx_client_active(&client) &&
        gpuhist_drmGetContextTag((int)server.fd,hardware));
    FreeClientResources(&client);
    assert(!xddx_client_active(&client) && !gpuhist_drmGetContextTag((int)server.fd,hardware));
    close_screen(screen);
    assert(!server.open &&
        !server.maps && attempts == before && backend_allocations() == dma_retained);
    fail_at=0;
    close_screen(screen); /* original close remains idempotent */
    screen->visuals=NULL; screen->numVisuals=0;
}

static unsigned original_trident_bpp = 16;
static unsigned original_trident(unsigned failure, bool mismatch)
{
    serverGeneration++;
    port=(struct xddx){.sv=&services}; xddx_current=&port;
    backend_revoked(false); backend_device_quarantined(false);
    static const struct dri1_server_version version = {1, 0, 0, "20030403", "Trident CyberBladeXP"};
    static const struct dri1_server_version wrong_version = {2, 0, 0, "20030403", "incompatible test"};
    struct drm_device *device = backend_device_open(sizeof(XF86DRISAREARec));
    struct dri1_server_config config = {.generation=7, .owner=91,
        .framebuffer=0xe0000000u, .framebuffer_bytes=4*1024*1024,
        .registers=0xe1000000u, .register_bytes=0x20000,
        .version=mismatch ? &wrong_version : &version,
        .driver="trident_dri", .busid="PCI:1:0:0", .ctx=&port, .auth=auth, .revoke=backend_revoke, .reclaim=backend_reclaim};
    assert(!dri1_server_bind(&server, device, &config));
    if (transport_mode) {
        assert(!gpuhist_dri_transport_bind(&native_transport,&server));
        assert(!gpuhist_dri_transport_enter_server(&native_transport));
    }
    assert(gpuhist_dri_backend_bind(&backend, &server, caller, &port));
    ScreenPtr screen=&port.screens[0].screen;
    screen->myNum=0; screen->width=screen->height=64;
    const unsigned cpp=original_trident_bpp/8, configs=cpp == 4 ? 8 : 16;
    ScrnInfoRec scrn={.scrnIndex=0, .pScreen=screen, .depth=cpp == 4 ? 24 : 16, .bitsPerPixel=original_trident_bpp,
        .virtualX=64, .virtualY=64, .displayWidth=64, .videoRam=4096};
    xf86Screens[0]=&scrn; screenInfo.screens[0]=screen; screenInfo.numScreens=1;
    struct gpuhist_trident_ddx trident={0};
    int depth=scrn.depth;
    scrn.depth=15;
    assert(!gpuhist_trident_ddx_bind(&trident, &backend, &scrn, 0x9910, 1, 0, 0));
    scrn.depth=depth;
    assert(!gpuhist_trident_ddx_bind(&trident, &backend, &scrn, 0x9910, 2, 0, 0));
    assert(gpuhist_trident_ddx_bind(&trident, &backend, &scrn, 0x9910, 1, 0, 0));
    assert(!gpuhist_dri_backend_unbind(&backend));
    int major=0, minor=0;
    assert(gpuhist_driModuleData.setup(NULL, NULL, &major, &minor));
    assert(gpuhist_dri_loader_loaded() && !CheckExtension(XF86DRINAME));
    assert(!gpuhist_dri_extension_start()); /* no screen in this generation yet */
    assert(gpuhist_dri_loader_symbol("DRIScreenInit") == (void *)&gpuhist_DRIScreenInit);
    assert(gpuhist_dri_loader_symbol("DRIQueryVersion") == (void *)&gpuhist_DRIQueryVersion);
    port.alloc_owner=1;
    unsigned start=attempts;
    if (failure) fail_at=attempts + failure;
    backend_live_fail(fail_live_at);
    Bool initialized=gpuhist_TRIDENTDRIScreenInit(screen);
    Bool finished=initialized && gpuhist_TRIDENTDRIFinishScreenInit(screen);
    setup_live_calls=backend_live_calls(); backend_live_fail(0);
    fail_at=0;
    unsigned used=attempts-start;
    if (transport_mode) assert(!gpuhist_dri_transport_leave(&native_transport));
    if (failure || mismatch || fail_live_at) assert(!finished);
    else assert(finished);
    if (finished && transport_mode) transported_family_close(screen,gpuhist_TRIDENTDRICloseScreen);
    else if (finished) {
        assert(!gpuhist_TRIDENTDRIScreenInit(screen));
        assert(!gpuhist_TRIDENTDRIFinishScreenInit(screen));
        assert(gpuhist_dri_extension_start());
        assert(trident.pDRIInfo && trident.pDRIInfo->SwapContext &&
            trident.pDRIInfo->CreateContext && trident.pDRIInfo->DestroyContext &&
            trident.pDRIInfo->InitBuffers && trident.pDRIInfo->MoveBuffers);
        assert(trident.pDRIInfo->driverSwapMethod == gpuhist_DRI_HIDE_X_CONTEXT);
        assert(trident.numVisualConfigs == (int)configs && port.glx[0].pending == (int)configs);
        if (cpp == 4) for (unsigned i=0; i<configs; ++i) {
            const __GLXvisualConfig *v=&trident.pVisualConfigs[i];
            assert(v->bufferSize == 32 && v->redSize == 8 && v->greenSize == 8 &&
                v->blueSize == 8 && v->alphaSize == 8 && v->alphaMask == 0xff000000u);
            assert(v->doubleBuffer == (i >= 4) && v->depthSize == ((i & 2) ? 24 : 0) &&
                v->stencilSize == ((i & 2) ? 8 : 0) && v->accumRedSize == ((i & 1) ? 16 : 0));
        }
        drmVersionPtr v1=gpuhist_drmGetVersion(trident.drmSubFD);
        drmVersionPtr v2=gpuhist_drmGetVersion(trident.drmSubFD);
        assert(v1 && v2 && v1 != v2 && v1->name != v2->name && v1->version_major == 1);
        assert(!strcmp(v1->name, "trident_dri") && !strcmp(v1->date, "20030403") &&
            !strcmp(v1->desc, "Trident CyberBladeXP"));
        v1->name[0]='X'; v1->version_major=99;
        assert(!strcmp(v2->name, "trident_dri") && v2->version_major == 1 && version.major == 1);
        gpuhist_drmFreeVersion(v1);
        drmVersion forged={0}; gpuhist_drmFreeVersion(&forged); /* never dereference a forged record */
        void *raw=NULL; drm_handle_t handle=999;
        assert(!gpuhist_drmMap(trident.drmSubFD, 1, 8192, &raw));
        assert(gpuhist_drmMap(trident.drmSubFD, 0x1000, 0x20000, &raw) == -13);
        assert(gpuhist_drmAddMap(trident.drmSubFD, 0xe1001000u, 0x20000, DRM_REGISTERS, 0, &handle) == -13 && handle == 999);
        assert(gpuhist_drmAddMap(trident.drmSubFD, 0xe1000000u, 0x10000, DRM_REGISTERS, 0, &handle) == -13);
        assert(gpuhist_drmAddMap(trident.drmSubFD, 0xe1000000u, 0x20000, DRM_REGISTERS, DRM_READ_ONLY, &handle) == -13);
        assert(!gpuhist_drmAddMap(trident.drmSubFD, 0xe1000000u, 0x20000, DRM_REGISTERS, 0, &handle) && handle == 0x1000);
        /* Drop the extra trusted server SAREA alias after preclose below. */
        TRIDENTDRIPtr info=trident.pDRIInfo->devPrivate;
        assert(info->regs == 0x1000 && info->deviceID == 0x9910 && info->cpp == (int)cpp);
        assert(info->frontPitch == 64 && info->backPitch == 64 && info->depthPitch == 64);
        assert(info->backOffset == 4*1024*1024 - 2*64*64*(int)cpp - 4096);
        assert(info->depthOffset == 4*1024*1024 - 64*64*(int)cpp - 4096);
        VisualRec visuals[16]; VisualID ids[16];
        for (unsigned i=0; i<configs; ++i) {
            ids[i]=i+1;
            visuals[i]=(VisualRec){.vid=ids[i], .class=4, .nplanes=cpp == 4 ? 24 : 16,
                .redMask=cpp == 4 ? 0xff0000 : 0xf800,
                .greenMask=cpp == 4 ? 0xff00 : 0x7e0, .blueMask=cpp == 4 ? 0xff : 0x1f};
        }
        screen->visuals=visuals; screen->numVisuals=(int)configs;
        assert(xddx_glx_bind(screen, ids, configs));
        ClientRec client={.index=3}; assert(InitClientResources(&client));
        drmContext hw;
        XID xid=FakeClientID(3);
        assert(gpuhist_DRICreateContext(screen, &visuals[0], xid, &hw));
        assert(!backend_context(&server, caller_id, (int)hw));
        ClientRec departed={.index=4}; assert(InitClientResources(&departed));
        drmContext departed_hw;
        assert(!native_context(&departed, 92, (4u << CLIENTOFFSET) | 1u, &departed_hw));
        unsigned reclaimed=backend_reclaims();
        backend_grant(92, 0, 0x92, true);
        backend_idle_limit(true, 1); /* reclaim proves idle; guards MUST reuse it */
        FreeClientResources(&departed);
        backend_idle_limit(false, 0);
        assert(!xddx_client_active(&departed) && backend_reclaims() == reclaimed + 1);
        assert(!gpuhist_drmGetContextTag(trident.drmSubFD, departed_hw));
        backend_check_grant(0, 0, 0);
        unsigned retained=native_allocations, dma_retained=backend_allocations();
        backend_busy(true);
        gpuhist_TRIDENTDRICloseScreen(screen);
        assert(server.open && trident.pDRIInfo && trident.pVisualConfigs &&
            native_allocations == retained && backend_allocations() == dma_retained);
        assert(!gpuhist_trident_ddx_unbind(&trident));
        backend_busy(false); backend_revoke_error(true);
        gpuhist_TRIDENTDRICloseScreen(screen);
        assert(server.open && trident.pDRIInfo && native_allocations == retained);
        backend_revoke_error(false);
        /* Retained close stopped requests; clean the original client first. */
        assert(gpuhist_DRIDestroyContext(screen, xid));
        FreeClientResources(&client);
        assert(gpuhist_dri_backend_preclose(trident.drmSubFD));
        assert(!gpuhist_drmUnmap(raw, 8192));
        gpuhist_TRIDENTDRICloseScreen(screen);
        /* Version is a self-contained copy, safe to free after fd close. */
        assert(!server.open && backend.versions && !strcmp(v2->name, "trident_dri"));
        backend_revoked(true); /* metadata copies survive lost owner liveness */
        gpuhist_drmFreeVersion(v2);
    } else gpuhist_TRIDENTDRICloseScreen(screen);
    assert(!server.open && !trident.pDRIInfo && !trident.pVisualConfigs && !trident.visual_ptrs);
    gpuhist_TRIDENTDRICloseScreen(screen); /* idempotent */
    assert(gpuhist_trident_ddx_unbind(&trident));
    if (native_transport.server) assert(!port.historical_dri_drain(&backend));
    xddx_extensions_close();
    assert(gpuhist_dri_backend_unbind(&backend));
    assert(!dri1_server_unbind(&server) && !backend_device_close());
    xddx_free_all();
    assert(!native_allocations && !backend_allocations());
    serverGeneration++;
    return used;
}
static unsigned original_s3v(unsigned failure, unsigned fault)
{
    serverGeneration++;
    port=(struct xddx){.sv=&services}; xddx_current=&port;
    backend_revoked(false); backend_device_quarantined(false);
    static const struct dri1_server_version version={2, 0, 0, "20020630", "ViRGE"};
    static const struct dri1_server_version wrong={1, 0, 0, "20020630", "incompatible test"};
    struct drm_device *device=backend_device_open_s3v(sizeof(XF86DRISAREARec));
    struct dri1_server_config config={.generation=7, .owner=91,
        .framebuffer=0xe0000000u, .framebuffer_bytes=4*1024*1024,
        .registers=0xe1000000u, .register_bytes=0x10000,
        .version=fault == 1 ? &wrong : &version, .driver="s3v", .busid="PCI:1:0:0",
        .ctx=&port, .auth=auth, .revoke=backend_revoke, .reclaim=backend_reclaim, .command=backend_command, .bus_master=backend_master};
    assert(!dri1_server_bind(&server, device, &config));
    if (transport_mode) {
        assert(!gpuhist_dri_transport_bind(&native_transport,&server));
        assert(!gpuhist_dri_transport_enter_server(&native_transport));
    }
    assert(gpuhist_dri_backend_bind(&backend, &server, caller, &port));
    ScreenPtr screen=&port.screens[0].screen;
    screen->myNum=0; screen->width=screen->height=64;
    ScrnInfoRec scrn={.scrnIndex=0, .pScreen=screen, .depth=16, .bitsPerPixel=16,
        .virtualX=64, .virtualY=64, .displayWidth=64, .videoRam=4096};
    xf86Screens[0]=&scrn; screenInfo.screens[0]=screen; screenInfo.numScreens=1;
    struct gpuhist_s3v_layout layout={8192, 16384, 24576, 1024*1024};
    struct gpuhist_s3v_ddx s3v={0};
    layout.depth=layout.back;
    assert(!gpuhist_s3v_ddx_bind(&s3v, &backend, &scrn, 0x5631, 1, 0, 0, &layout));
    layout.depth=16384;
    assert(!gpuhist_s3v_ddx_bind(&s3v, &backend, &scrn, 0x5631, 2, 0, 0, &layout));
    unsigned tried=attempts, allocated=native_allocations;
    layout.texture_bytes=config.framebuffer_bytes-layout.texture;
    assert(!gpuhist_s3v_ddx_bind(&s3v, &backend, &scrn, 0x5631, 1, 0, 0, &layout));
    assert(!s3v.backend && !backend.family && attempts == tried && native_allocations == allocated);
    layout.texture=config.framebuffer_bytes-4096; layout.texture_bytes=4096;
    assert(!gpuhist_s3v_ddx_bind(&s3v, &backend, &scrn, 0x5631, 1, 0, 0, &layout));
    assert(!s3v.backend && !backend.family && attempts == tried && native_allocations == allocated);
    layout.texture=24576; layout.texture_bytes=config.framebuffer_bytes-4096-layout.texture;
    assert(gpuhist_s3v_ddx_bind(&s3v, &backend, &scrn, 0x5631, 1, 0, 0, &layout));
    assert(gpuhist_s3v_ddx_unbind(&s3v));
    layout.texture_bytes=1024*1024;
    assert(gpuhist_s3v_ddx_bind(&s3v, &backend, &scrn, 0x5631, 1, 0, 0, &layout));
    assert(!gpuhist_trident_ddx_record(&scrn));
    int major=0, minor=0;
    assert(gpuhist_driModuleData.setup(NULL, NULL, &major, &minor));
    assert(!gpuhist_dri_extension_start());
    port.alloc_owner=1;
    unsigned start=attempts;
    if (failure) fail_at=start+failure;
    backend_command_error(fault == 2); backend_master_error(fault == 3);
    backend_live_fail(fail_live_at);
    Bool initialized=gpuhist_S3VDRIScreenInit(screen);
    Bool finished=initialized && gpuhist_S3VDRIFinishScreenInit(screen);
    setup_live_calls=backend_live_calls(); backend_live_fail(0);
    if (!failure && !fault && !fail_live_at && !finished) fprintf(stderr, "ViRGE init=%d open=%d buffers=%d table=%d mapped=%d info=%p dma=%d fault=%s\n",
        initialized, server.open, server.buffers_added, server.table_added, server.buffers_mapped,
        (void *)s3v.pDRIInfo, s3v.dma_initialized, port.fault ? port.fault : "none");
    unsigned stages=attempts-start;
    fail_at=0; backend_command_error(false); backend_master_error(false);
    if (transport_mode) assert(!gpuhist_dri_transport_leave(&native_transport));
    if (failure || fault || fail_live_at) assert(!finished);
    else if (transport_mode) transported_family_close(screen,gpuhist_S3VDRICloseScreen);
    else {
        assert(finished && s3v.finished && s3v.dma_initialized);
        assert(!gpuhist_S3VDRIScreenInit(screen) && !gpuhist_S3VDRIFinishScreenInit(screen));
        assert(s3v.buffers && s3v.buffers == backend.buffers && s3v.buffers->count == 16);
        for (int i=0; i<s3v.buffers->count; ++i) {
            assert(s3v.buffers->list[i].idx == i && s3v.buffers->list[i].total == 65536 &&
                s3v.buffers->list[i].address && !s3v.buffers->list[i].used);
        }
        drmBufMap forged={0};
        assert(gpuhist_drmUnmapBufs(&forged) < 0 && !gpuhist_drmMapBufs(s3v.drmFD));
        assert(gpuhist_drmAddBufs(s3v.drmFD, 16, 65536, 0, 0) < 0);
        assert(gpuhist_drmCommandWrite(s3v.drmFD + 1, 0, &forged, sizeof(forged)) < 0);
        drmS3VInit invalid={.func=S3V_INIT_DMA};
        assert(gpuhist_drmCommandWrite(s3v.drmFD, 0, &invalid, sizeof(invalid)) < 0);
        assert(gpuhist_drmCommandWrite(s3v.drmFD, 1, &invalid, sizeof(invalid)) < 0);
        drmS3VInit valid={.func=S3V_INIT_DMA, .pcimode=1, .mmio_offset=0x1000,
            .sarea_priv_offset=sizeof(XF86DRISAREARec), .front_width=64, .front_height=64, .front_pitch=128,
            .back_offset=8192, .back_width=64, .back_height=64, .back_pitch=128,
            .depth_offset=16384, .depth_width=64, .depth_height=64, .depth_pitch=128, .texture_offset=24576};
        assert(!gpuhist_drmCommandWrite(s3v.drmFD, 0, &valid, sizeof(valid)));
        for (unsigned word=0; word<sizeof(valid)/sizeof(uint32_t); ++word) {
            uint32_t changed[sizeof(valid)/sizeof(uint32_t)];
            memcpy(changed, &valid, sizeof(changed)); changed[word]^=0x100;
            assert(gpuhist_drmCommandWrite(s3v.drmFD, 0, changed, sizeof(changed)) < 0);
        }
        assert(gpuhist_drmCommandWrite(s3v.drmFD, 0, &valid, sizeof(valid)-1) < 0);
        assert(gpuhist_dri_extension_start());
        assert(s3v.numVisualConfigs == 8 && port.glx[0].pending == 8);
        VisualRec visuals[8]; VisualID ids[8]; memset(visuals, 0, sizeof(visuals));
        for (unsigned i=0; i<8; ++i) {
            ids[i]=i+1; visuals[i]=(VisualRec){.vid=ids[i], .class=4, .nplanes=16,
                .redMask=0xf800, .greenMask=0x7e0, .blueMask=0x1f};
        }
        screen->visuals=visuals; screen->numVisuals=8;
        assert(xddx_glx_bind(screen, ids, 8));
        ClientRec client={.index=3}; assert(InitClientResources(&client));
        drmContext hw; XID xid=FakeClientID(3);
        assert(gpuhist_DRICreateContext(screen, &visuals[0], xid, &hw));
        assert(!backend_context(&server, caller_id, (int)hw));
        assert(backend_submit_probe(caller_id, (int)hw, caller_id) == -95);
        S3VSAREAPtr native_sarea = gpuhist_DRIGetSAREAPrivate(screen);
        assert(native_sarea == (void *)((char *)backend_sarea() + sizeof(XF86DRISAREARec)));
        assert(native_sarea->nbox == 2 && native_sarea->last_dispatch == 0x12345678);
        assert(native_sarea->texList[64].age == -64 && native_sarea->ctxOwner == -1);
        assert(backend_submit_probe(caller_id + 1, (int)hw, caller_id) == -13);
        assert(backend_submit_probe(client.index, (int)hw, caller_id) == -13);
        assert(backend_submit_probe(caller_id, 0, caller_id) == -13);
        assert(backend_submit_probe(caller_id, (int)hw, caller_id + 1) == -22);
        ClientRec departed={.index=4}; assert(InitClientResources(&departed));
        drmContext departed_hw;
        assert(!native_context(&departed, 92, (4u << CLIENTOFFSET) | 1u, &departed_hw));
        unsigned reclaimed=backend_reclaims();
        backend_grant(92, 0, 0x92, true);
        backend_idle_limit(true, 1);
        FreeClientResources(&departed); /* includes the ORIGINAL ViRGE semaphore reclaim */
        backend_idle_limit(false, 0);
        assert(!xddx_client_active(&departed) && backend_reclaims() == reclaimed + 1);
        assert(!gpuhist_drmGetContextTag(s3v.drmFD, departed_hw));
        backend_check_grant(0, 0, 0);
        unsigned retained=native_allocations, dma_retained=backend_allocations();
        backend_busy(true);
        gpuhist_S3VDRICloseScreen(screen);
        assert(server.open && s3v.buffers && s3v.pDRIInfo &&
            native_allocations == retained && backend_allocations() == dma_retained);
        assert(gpuhist_drmUnmapBufs(s3v.buffers) < 0 && backend.buffers && server.buffers_mapped);
        assert(!gpuhist_s3v_ddx_unbind(&s3v) && !gpuhist_dri_backend_unbind(&backend));
        backend_busy(false); backend_revoke_error(true);
        gpuhist_S3VDRICloseScreen(screen);
        assert(server.open && s3v.buffers && native_allocations == retained);
        backend_revoke_error(false);
        assert(gpuhist_DRIDestroyContext(screen, xid)); FreeClientResources(&client);
        retained=native_allocations; dma_retained=backend_allocations();
        backend_command_error(true); /* lower original CLEANUP fails after preflight */
        gpuhist_S3VDRICloseScreen(screen);
        assert(server.open && !server.drained && s3v.buffers && s3v.dma_initialized &&
            native_allocations == retained && backend_allocations() == dma_retained);
        backend_command_error(false);
        /* Teardown owns its storage independently of mutable return fields. */
        s3v.buffers->list=(void *)1; s3v.buffers->count=-1;
        backend_revoked(true);
    }
    gpuhist_S3VDRICloseScreen(screen);
    assert(!server.open && !s3v.pDRIInfo && !s3v.buffers && !backend.buffers && !s3v.visual_ptrs);
    gpuhist_S3VDRICloseScreen(screen);
    assert(gpuhist_s3v_ddx_unbind(&s3v));
    if (native_transport.server) assert(!port.historical_dri_drain(&backend));
    xddx_extensions_close();
    assert(gpuhist_dri_backend_unbind(&backend));
    assert(!dri1_server_unbind(&server) && !backend_device_close());
    xddx_free_all();
    assert(!native_allocations && !backend_allocations());
    return stages;
}
extern void gpuhist_owner_tests(void);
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
    serverGeneration++;
    whole("trident_dri", gpuhist_DRI_HIDE_X_CONTEXT, 4);
    serverGeneration++;
    whole("trident_dri", gpuhist_DRI_HIDE_X_CONTEXT, 5);
    puts("Original Trident HIDE_X_CONTEXT: actual synchronous DRI/DDX swaps, three FinishScreenInit OOM rollbacks and exact allocation ledgers PASS");
    unsigned stages;
    for (original_trident_bpp=16; original_trident_bpp<=32; original_trident_bpp+=16) {
        stages=original_trident(0, false);
        for (unsigned i=1; i<=stages; ++i) original_trident(i, false);
        original_trident(0, true);
        printf("Whole ORIGINAL Trident DDX %u bpp -> whole original DRI -> real shared device: %u allocation failures, version refusal, real visuals/contexts, busy/revoke retention PASS\n", original_trident_bpp, stages);
    }
    stages=original_s3v(0, 0);
    for (unsigned i=1; i<=stages; ++i) original_s3v(i, 0);
    for (unsigned fault=1; fault<=3; ++fault) original_s3v(0, fault);
    printf("Whole ORIGINAL ViRGE DDX -> original DMA -> shared device: %u allocation failures, INIT/PCI/version failures, staging-only maps, retained revoke/close PASS\n", stages);
    serverGeneration++;
    transport_mode=true;
    unsigned live_stages=0;
    for (original_trident_bpp=16; original_trident_bpp<=32; original_trident_bpp+=16) {
        stages=original_trident(0,false);
        unsigned boundaries=setup_live_calls;
        live_stages+=boundaries;
        for (unsigned i=1; i<=boundaries; ++i) {
            fail_live_at=i; original_trident(0,false);
        }
        fail_live_at=0;
        for (unsigned i=1; i<=stages; ++i) original_trident(i,false);
        original_trident(0,true);
    }
    stages=original_s3v(0,0);
    unsigned s3v_live_stages=setup_live_calls;
    for (unsigned i=1; i<=s3v_live_stages; ++i) {
        fail_live_at=i; original_s3v(0,0);
    }
    fail_live_at=0;
    for (unsigned i=1; i<=stages; ++i) original_s3v(i,0);
    for (unsigned fault=1; fault<=3; ++fault) original_s3v(0,fault);
    puts("Original ViRGE/Trident CloseScreen: real file transport, scope/idle/revoke retention, every setup OOM and allocation-free lost-generation retirement PASS");
    printf("Original setup liveness loss: %u Trident and %u ViRGE callback boundaries, retained original records and exact allocation ledgers PASS\n",
        live_stages,s3v_live_stages);
    whole("trident_dri", gpuhist_DRI_HIDE_X_CONTEXT, 0);
    for (unsigned failure=1; failure<=3; ++failure) {
        serverGeneration++;
        whole("trident_dri", gpuhist_DRI_HIDE_X_CONTEXT, failure);
    }
    serverGeneration++;
    whole("trident_dri", gpuhist_DRI_HIDE_X_CONTEXT, 6);
    gpuhist_owner_tests();
    return 0;
}
