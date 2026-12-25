/* Real shared-server resource callbacks, OOM, client/screen teardown and
 * reentry. No DRM mocks can grant hardware admission through this test.
 * SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "xddx_objects.h"
#include "resource.h"
#include "xddx_legacy.h"
#include "xddx_protocol.h"

static struct xddx port, other;
static unsigned live, attempts, fail, deleted, nested;
static RESTYPE type_a, type_b;
static XID nested_id;
static unsigned events[8192], count;
static void *allocate(void *ctx, unsigned long bytes)
{
    (void)ctx;
    if (++attempts == fail) return NULL;
    void *p = calloc(1, bytes);
    if (p) live++;
    return p;
}
static void release(void *ctx, void *p, unsigned long bytes)
{ (void)ctx; assert(p && bytes && live); live--; free(p); }
static const struct xddx_services services = {.alloc = allocate, .free = release};
static int destroy(pointer value, XID id)
{
    assert(!value || LookupIDByType(id, type_a) != value); /* unlinked, or refused registration */
    events[count++] = (unsigned)(uintptr_t)value;
    deleted++;
    if (nested) {
        nested = 0;
        FreeResourceByType(nested_id, type_b, FALSE);
        FreeResourceByType(id, type_a, FALSE);
        /* A destructor cannot free the database/allocator under dispatch. */
        xddx_resources_reset();
        assert(xddx_close(&port) == -16 && xddx_destroy(&port) == -16);
        xddx_free_all();
        assert(port.resource_db && port.fault);
        port.fault = NULL;
    }
    return 1;
}
static int destroy_b(pointer value, XID id)
{ (void)id; events[count++] = (unsigned)(uintptr_t)value; deleted++; return 1; }
static Bool guard_allowed;
static unsigned scope_depth, scope_begins, scope_ends;
static Bool scope_guard(pointer value, XID id)
{
    assert(xddx_resources_busy() &&
        (LookupIDByType(id, type_a) == value || LookupIDByType(id, type_b) == value));
    if (!guard_allowed) return FALSE;
    scope_depth++; scope_begins++;
    return TRUE;
}
static void scope_finish(void)
{
    assert(scope_depth && xddx_resources_busy());
    scope_depth--; scope_ends++;
    xddx_resources_reset(); /* completion still pins the database */
    assert(port.resource_db);
}
static int destroy_refuses(pointer value, XID id)
{
    assert(scope_depth);
    destroy_b(value, id);
    return 0; /* finish pairs even when an extension destructor refuses */
}
static Bool guard(pointer value, XID id)
{
    assert(LookupIDByType(id, type_a) == value && xddx_resources_busy());
    FreeResource(id, RT_NONE); /* mutation during preflight is refused */
    assert(LookupIDByType(id, type_a) == value);
    return guard_allowed;
}
static void reset(void)
{
    xddx_current = &port;
    xddx_free_all();
    assert(!port.blocks && !port.resource_db && !port.legacy_dix && !live);
    port = (struct xddx){.sv = &services};
    count = deleted = nested = attempts = fail = 0;
}
static unsigned visits, action;
static WindowPtr suppress;
static int visit(WindowPtr window, pointer data)
{
    assert(data == (pointer)9);
    visits++;
    if (window == suppress) return (int)action;
    return WT_WALKCHILDREN;
}
static void wake(pointer data, int result, pointer mask)
{ assert(result == 42 && mask == (pointer)3); events[count++] = 100 + (unsigned)(uintptr_t)data; }
static void block(pointer data, OSTimePtr timeout, pointer mask)
{
    assert(!timeout && mask == (pointer)3);
    events[count++] = (unsigned)(uintptr_t)data;
    if (nested) {
        nested = 0;
        RemoveBlockAndWakeupHandlers(block, wake, (pointer)2);
        assert(RegisterBlockAndWakeupHandlers(block, wake, (pointer)4));
        xddx_legacy_reset();
        assert(xddx_close(&port) == -16 && xddx_destroy(&port) == -16);
        xddx_free_all();
        assert(port.legacy_dix && port.fault);
        port.fault = NULL;
        xddx_legacy_block(NULL, (pointer)3); /* no recursive dispatch */
    }
}
static void legacy(void)
{
    struct _WindowStub a = {0}, b = {0}, c = {0};
    ScreenPtr s = &port.screens[0].screen, t = &port.screens[1].screen;
    s->myNum = 0; t->myNum = 1;
    a.drawable.pScreen = b.drawable.pScreen = s; c.drawable.pScreen = t;
    assert(AllocateScreenPrivateIndex() == 0 && AllocateWindowPrivateIndex() == 0);
    assert(AllocateWindowPrivate(s, 0, 0) && !AllocateWindowPrivate(s, -1, 0));
    assert(!AllocateWindowPrivate(s, 1, 0) && !AllocateWindowPrivate(s, 0, 65537));
    assert(xddx_legacy_window_init(&a) && xddx_legacy_window_init(&b) && xddx_legacy_window_init(&c));
    assert(!xddx_legacy_window_init(&a));
    unsigned retained = live;
    fail = attempts + 2;
    assert(!AllocateWindowPrivate(s, 0, 64));
    assert(!a.legacyPrivates[0].ptr && !b.legacyPrivates[0].ptr && live == retained);
    fail = 0;
    assert(AllocateWindowPrivate(s, 0, 64) && a.legacyPrivates[0].ptr && b.legacyPrivates[0].ptr);
    assert(!c.legacyPrivates[0].ptr && !AllocateWindowPrivate(s, 0, 32));
    assert(AllocateWindowPrivate(s, 0, 64));
    assert(AllocateWindowPrivateIndex() == 1 && AllocateWindowPrivate(s, 1, 32));
    struct _WindowStub d = {.drawable = {.pScreen = s}};
    retained = live;
    for (unsigned fault = 1; fault <= 3; fault++) {
        fail = attempts + fault;
        assert(!xddx_legacy_window_init(&d));
        assert(live == retained && !d.legacyPrivates[0].ptr && !d.legacyPrivates[1].ptr);
    }
    fail = 0;
    assert(xddx_legacy_window_init(&d));
    a.firstChild = &b; b.parent = &a; b.nextSib = &d; d.parent = &a;
    visits = 0; suppress = NULL;
    /* xorg-server 1.7.7 dix/window.c TraverseTree (224-248): a complete
     * walk returns WT_NOMATCH, only the visitor's WT_STOPWALKING stops it. */
    assert(TraverseTree(&a, visit, (pointer)9) == WT_NOMATCH && visits == 3);
    visits = 0; suppress = &a; action = WT_DONTWALKCHILDREN;
    assert(TraverseTree(&a, visit, (pointer)9) == WT_NOMATCH && visits == 1);
    visits = 0; suppress = &b; action = WT_STOPWALKING;
    assert(TraverseTree(&a, visit, (pointer)9) == WT_STOPWALKING && visits == 2);
    suppress = NULL; b.parent = NULL; b.nextSib = NULL;
    assert(TraverseTree(&a, visit, (pointer)9) == WT_NOMATCH); /* malformed parent terminates */
    a.firstChild = &a;
    assert(TraverseTree(&a, visit, (pointer)9) == WT_STOPWALKING); /* bounded cyclic tree */
    a.firstChild = NULL;
    port.alloc_owner = 1;
    assert(RegisterBlockAndWakeupHandlers(block, wake, (pointer)1));
    assert(RegisterBlockAndWakeupHandlers(block, wake, (pointer)2));
    port.alloc_owner = 2;
    assert(RegisterBlockAndWakeupHandlers(block, wake, (pointer)3));
    count = 0; nested = 1;
    xddx_legacy_block(NULL, (pointer)3);
    assert(count == 2 && events[0] == 1 && events[1] == 3);
    count = 0;
    xddx_legacy_wakeup(42, (pointer)3);
    assert(count == 3 && events[0] == 104 && events[1] == 103 && events[2] == 101);
    xddx_legacy_release(1);
    assert(!a.legacyPrivates[0].ptr && !b.legacyPrivates[0].ptr && !d.legacyPrivates[0].ptr);
    count = 0; xddx_legacy_block(NULL, (pointer)3);
    assert(count == 2 && events[0] == 3 && events[1] == 4);
    for (unsigned i = 2; i < XDDX_LEGACY_PRIVATES; i++) assert(AllocateWindowPrivateIndex() == (int)i);
    assert(AllocateWindowPrivateIndex() == -1);
    for (unsigned i = 1; i < XDDX_LEGACY_PRIVATES; i++) assert(AllocateScreenPrivateIndex() == (int)i);
    assert(AllocateScreenPrivateIndex() == -1);
    port.alloc_owner = 0;
    xddx_legacy_window_fini(&c);
    reset();
    puts("Shared legacy DIX: private rollback, retained windows, bounded tree and reentrant handlers PASS");
}
static int request_handler(ClientPtr client)
{
    assert(xddx_extensions_busy());
    assert(xddx_close(&port) == -16 && xddx_destroy(&port) == -16);
    xddx_extensions_close(); assert(port.extensions);
    xddx_free_owner(1); assert(port.fault); port.fault = NULL;
    xddx_free_all(); assert(port.fault); port.fault = NULL;
    unsigned ignored = 123;
    assert(xddx_extension_dispatch(client, client->requestBuffer, 4, NULL, 0, &ignored) == BadAccess && !ignored);
    char bytes[] = "xyz";
    WriteToClient(client, 3, bytes);
    return client->noClientException;
}
static void protocol_and_visuals(void)
{
    ClientRec client = {.index = 7}, alien = {.index = 8};
    assert(InitClientResources(&client) && InitClientResources(&alien));
    ScreenPtr screen = &port.screens[0].screen; screen->myNum = 0;
    struct _WindowStub window = {.drawable = {.id = FakeClientID(7), .pScreen = screen}};
    window.drawable.id &= ~SERVER_BIT; /* actual frontend-created client XID */
    assert(xddx_legacy_window_init(&window));
    assert(!LegalNewID(window.drawable.id, &client));
    WindowPtr found = NULL;
    assert(dixLookupWindow(&found, window.drawable.id, &client, DixGetAttrAccess) == Success && found == &window);
    assert(dixLookupWindow(&found, window.drawable.id, &alien, DixGetAttrAccess) == BadWindow && !found);
    assert(dixLookupWindow(&found, window.drawable.id, &client, 0) == BadAccess && !found);
    ClientRec forged = client;
    assert(!xddx_client_active(&forged)); FreeClientResources(&forged); assert(xddx_client_active(&client));
    struct _WindowStub duplicate = window; memset(duplicate.legacyPrivates, 0, sizeof(duplicate.legacyPrivates));
    assert(xddx_legacy_window_init(&duplicate));
    assert(!xddx_legacy_lookup(window.drawable.id, &client));
    xddx_legacy_window_fini(&duplicate);
    assert(xddx_legacy_lookup(window.drawable.id, &client) == &window);
    FreeClientResources(&client); assert(InitClientResources(&client));
    assert(!xddx_legacy_lookup(window.drawable.id, &client)); /* a recycled index inherits no windows */
    assert(!LegalNewID(window.drawable.id, &client));
    xddx_legacy_window_fini(&window);
    assert(LegalNewID(window.drawable.id, &client));
    assert(xddx_legacy_window_init(&window));
    assert(xddx_legacy_lookup(window.drawable.id, &client) == &window);
    ExtensionEntry *extension = AddExtension("native-test", 3, 2, request_handler, request_handler, NULL, StandardMinorOpcode);
    assert(extension && extension->eventBase == 64 && extension->eventLast == 67 &&
           extension->errorBase == 128 && extension->errorLast == 130);
    assert(!AddExtension("native-test", 0, 0, request_handler, request_handler, NULL, StandardMinorOpcode));
    assert(!AddExtension("bad", -1, 0, request_handler, request_handler, NULL, StandardMinorOpcode));
    xReq request = {(CARD8)extension->base, 0, 1}; unsigned written;
    char reply[4] = {1, 1, 1, 1};
    assert(xddx_extension_dispatch(&client, &request, 4, reply, 4, &written) == BadRequest && !written);
    assert(xddx_extension_enable("native-test"));
    assert(xddx_extension_dispatch(&client, &request, 4, reply, 4, &written) == Success && written == 4);
    assert(!memcmp(reply, "xyz\0", 4) && !client.requestBuffer && !client.req_len);
    assert(xddx_extension_dispatch(&client, &request, 4, reply, 3, &written) == BadAlloc && !written);
    fail = attempts + 1;
    assert(xddx_extension_dispatch(&client, &request, 4, reply, 4, &written) == BadAlloc && !written);
    fail = 0;
    xddx_current = &other;
    assert(xddx_extension_dispatch(&client, &request, 4, reply, 4, &written) == BadAccess);
    xddx_current = &port;
    request.length = 2;
    assert(xddx_extension_dispatch(&client, &request, 4, reply, 4, &written) == BadLength);
    request.length = 1; request.reqType = 127;
    assert(xddx_extension_dispatch(&client, &request, 4, reply, 4, &written) == BadRequest);
    VisualRec visual = {.vid = 9, .class = 4, .nplanes = 16, .redMask = 0xf800, .greenMask = 0x7e0, .blueMask = 31};
    screen->visuals = &visual; screen->numVisuals = 1;
    __GLXvisualConfig config = {.vid = (VisualID)-1, .class = 4, .rgba = TRUE, .bufferSize = 16,
                               .redMask = 0xf800, .greenMask = 0x7e0, .blueMask = 31};
    void *private = &window;
    unsigned baseline = live;
    port.alloc_owner = 1;
    for (unsigned i = 1; i <= 2; i++) {
        fail = attempts + i; GlxSetVisualConfigs(1, &config, &private);
        assert(!port.glx[0].pGlxVisual && live == baseline);
    }
    fail = 0; GlxSetVisualConfigs(1, &config, &private);
    VisualID id = 10;
    assert(!xddx_glx_bind(screen, &id, 1) && !port.glx[0].numVisuals && port.glx[0].pending == 1);
    id = 9; visual.redMask = 0;
    assert(!xddx_glx_bind(screen, &id, 1)); visual.redMask = 0xf800;
    assert(xddx_glx_bind(screen, &id, 1) && port.glx[0].numVisuals == 1);
    assert(port.glx[0].pGlxVisual != &config && port.glx[0].pVisualPriv[0] == &window);
    assert(!xddx_glx_bind(screen, &id, 1));
    serverGeneration++; assert(port.glx[0].generation != serverGeneration);
    xddx_free_owner(1); assert(!port.glx[0].pGlxVisual);
    /* GLX RGBA8 has 32 colour-buffer bits on a depth-24 X visual. Alpha
     * accounts for the entire difference; RGB masks still match exactly. */
    visual=(VisualRec){.vid=9, .class=4, .nplanes=24,
        .redMask=0xff0000, .greenMask=0xff00, .blueMask=0xff};
    config=(__GLXvisualConfig){.vid=(VisualID)-1, .class=4, .rgba=TRUE,
        .bufferSize=32, .alphaSize=8, .redMask=0xff0000, .greenMask=0xff00, .blueMask=0xff};
    GlxSetVisualConfigs(1, &config, &private);
    __GLXvisualConfig *copy=port.glx[0].pGlxVisual;
    assert(copy && port.glx[0].pending == 1);
    for (int alpha=-1; alpha<=33; ++alpha) if (alpha != 8) {
        copy->alphaSize=alpha;
        assert(!xddx_glx_bind(screen,&id,1) && !port.glx[0].numVisuals &&
            copy->vid == (VisualID)-1);
    }
    copy->alphaSize=8; copy->blueMask=0x1f;
    assert(!xddx_glx_bind(screen,&id,1)); copy->blueMask=0xff;
    assert(xddx_glx_bind(screen,&id,1));
    xddx_free_owner(1);
    /* Existing depth-32 visuals retain their exact-depth binding. */
    visual.nplanes=32;
    GlxSetVisualConfigs(1, &config, &private);
    assert(xddx_glx_bind(screen,&id,1));
    xddx_free_owner(1);
    FreeClientResources(&client);
    assert(!xddx_legacy_lookup(window.drawable.id, &client));
    FreeClientResources(&alien);
    reset();
    assert(!port.extensions && !port.extension_dispatch);
    puts("Native extension/GLX frontend: client identity, bounded copies/padding, reentry, OOM, visuals and namespace isolation PASS");
}
int main(void)
{
    port.sv = other.sv = &services;
    xddx_current = NULL;
    assert(!CreateNewResourceType(destroy) && !AddResource(1, 10, NULL));
    assert(!FakeClientID(0) && !LookupIDByType(1, 10));
    xddx_current = &port;
    fail = 1;
    assert(!CreateNewResourceType(destroy) && !live && !port.resource_db);
    fail = 0;
    type_a = CreateNewResourceType(destroy);
    type_b = CreateNewResourceType(destroy_b);
    assert(type_a == 10 && type_b == 11);
    ClientRec client = {.index = 7}, alien = {.index = 255}, invalid = {.index = 256};
    assert(InitClientResources(&client) && InitClientResources(&alien));
    assert(!InitClientResources(&client) && !InitClientResources(&invalid));
    XID id = FakeClientID(7), other_id = FakeClientID(255);
    assert(CLIENT_ID(id) == 7 && CLIENT_ID(other_id) == 255 && id != other_id);
    /* Creation tickets pin their owner even across OOM/client death.
     * They cannot be looked up/deleted, forged, or committed cross-server.
     * Commit has no allocation and never invokes a destructor on failure. */
    assert(!xddx_resource_commit((pointer)1, (pointer)1) && !xddx_resource_cancel((pointer)1));
    fail=attempts+1;
    assert(!xddx_resource_reserve(id, type_a) && !count);
    fail=0;
    port.alloc_owner=1;
    pointer ticket=xddx_resource_reserve(id, type_a);
    assert(ticket && xddx_resources_busy() && xddx_resources_pending(1));
    assert(!xddx_resource_reserve(id, type_a) && !AddResource(id, type_a, (pointer)1));
    /* As upstream AddResource, the refused registration consumed its value
     * (once); the pending ticket is untouched. */
    assert(count == 1 && events[0] == 1); count = 0;
    assert(!LookupIDByType(id, type_a));
    FreeResourceByType(id, type_a, TRUE); FreeResource(id, RT_NONE); xddx_resources_release(1);
    assert(xddx_resources_busy() && !count);
    xddx_current=&other;
    assert(!xddx_resource_commit(ticket, (pointer)1) && !xddx_resource_cancel(ticket));
    xddx_current=&port;
    unsigned allocations=attempts;
    assert(!xddx_resource_commit(ticket, NULL));
    assert(xddx_resource_commit(ticket, (pointer)1) && attempts == allocations);
    assert(!xddx_resource_commit(ticket, (pointer)2) && !xddx_resource_cancel(ticket));
    assert(LookupIDByType(id, type_a) == (pointer)1 && !xddx_resources_busy());
    FreeResourceByType(id, type_a, TRUE);
    ticket=xddx_resource_reserve(id, type_a);
    assert(ticket && xddx_resource_cancel(ticket) && !xddx_resources_busy());
    ticket=xddx_resource_reserve(id, type_a);
    FreeClientResources(&client);
    assert(xddx_client_active(&client) && !xddx_client_closing(&client) && xddx_resources_pending(1) && !count);
    assert(xddx_resource_cancel(ticket));
    FreeClientResources(&client);
    assert(!xddx_client_active(&client) && !xddx_resources_pending(1));
    assert(InitClientResources(&client));
    port.alloc_owner=0;
    assert(AddResource(id, type_a, (pointer)1) && AddResource(id, type_b, (pointer)2));
    assert(!AddResource(id, type_a, (pointer)3));
    assert(count == 1 && events[0] == 3); count = 0;
    assert(LookupIDByType(id, type_a) == (pointer)1 && LookupIDByType(id, type_b) == (pointer)2);
    assert(!LookupIDByType(id, type_a | RC_DRAWABLE));
    assert(!AddResource(id | ((XID)1 << 29), type_a, NULL));
    if (sizeof(XID) > 4) assert(!AddResource(id | ((XID)0x10000 << 16), type_a, NULL));
    assert(!AddResource(0, type_a, NULL) && !AddResource(SERVER_BIT, type_a, NULL));
    assert(!AddResource(id, 63, NULL) && !AddResource(id, type_a | ((RESTYPE)1 << 31), NULL));
    count=0; /* malformed registrations consumed their supplied values too */
    xddx_current = &other;
    assert(!LookupIDByType(id, type_a));
    xddx_current = &port;
    FreeResourceByType(id, type_b, TRUE);
    assert(!count && !LookupIDByType(id, type_b));
    FreeResourceByType(id, type_a, FALSE);
    assert(count == 1 && events[0] == 1);

    /* Every allocation of AddResource has the X resource.c OOM contract. */
    fail = attempts + 1;
    assert(!AddResource(id, type_a, (pointer)4) && count == 2 && events[1] == 4);
    fail = 0;
    assert(!LookupIDByType(id, type_a));
    assert(AddResource(id, type_a, (pointer)5));
    assert(AddResource(other_id, type_b, (pointer)6));
    nested_id = other_id; nested = 1;
    FreeResourceByType(id, type_a, FALSE);
    assert(count == 4 && events[2] == 5 && events[3] == 6);
    assert(!xddx_resources_busy() && !LookupIDByType(other_id, type_b));

    assert(AddResource(id, type_a, (pointer)7) && AddResource(id, type_b, (pointer)8));
    FreeResource(id, type_b);
    assert(count == 5 && events[4] == 7 && !LookupIDByType(id, type_b));
    assert(!xddx_resources_busy());
    port.alloc_owner = 1;
    assert(AddResource(id, type_a, (pointer)9));
    port.alloc_owner = 2;
    assert(AddResource(other_id, type_b, (pointer)10));
    xddx_resources_release(1);
    assert(!LookupIDByType(id, type_a) && LookupIDByType(other_id, type_b) == (pointer)10);
    port.alloc_owner = 0;
    assert(AddResource(id, type_a, (pointer)11));
    FreeClientResources(&client);
    assert(!LookupIDByType(id, type_a) && !FakeClientID(7));
    assert(!AddResource(id, type_a, (pointer)12));
    assert(InitClientResources(&client) && FakeClientID(7) != id);
    FreeClientResources(&alien);
    reset();

    type_a = CreateNewResourceType(destroy);
    assert(type_a == 10);
    assert(InitClientResources(&client));
    /* Bounded native table never panics or retains the failing record. */
    for (unsigned i = 0; i < 4096; i++) assert(AddResource(FakeClientID(7), type_a, (pointer)(uintptr_t)(i + 1)));
    XID overflow = FakeClientID(7);
    assert(!AddResource(overflow, type_a, (pointer)777) && deleted == 1);
    assert(!LookupIDByType(overflow, type_a));
    FreeClientResources(&client);
    assert(deleted == 4097 && !xddx_resources_busy());
    for (unsigned i = 11; i < 64; i++) assert(CreateNewResourceType(destroy) == i);
    assert(!CreateNewResourceType(destroy));
    reset();
    type_a=CreateNewResourceType(destroy);
    assert(InitClientResources(&client) && xddx_resource_guard(type_a, guard));
    XID guarded=FakeClientID(7);
    port.alloc_owner=1;
    assert(AddResource(guarded, type_a, (pointer)99));
    unsigned pinned=live;
    FreeResource(guarded, RT_NONE);
    xddx_free_owner(1); xddx_free_all();
    assert(live == pinned && !deleted && LookupIDByType(guarded, type_a) == (pointer)99);
    FreeClientResources(&client);
    assert(xddx_client_closing(&client) && !InitClientResources(&client));
    guard_allowed=TRUE;
    FreeClientResources(&client);
    assert(!xddx_client_closing(&client) && deleted == 1 && !xddx_resources_pending(1));
    reset();
    type_a=CreateNewResourceType(destroy);
    type_b=CreateNewResourceType(destroy_refuses);
    assert(InitClientResources(&client));
    assert(!xddx_resource_guard_scope(type_a, NULL, scope_finish));
    assert(xddx_resource_guard_scope(type_a, scope_guard, scope_finish) &&
           xddx_resource_guard_scope(type_b, scope_guard, scope_finish));
    id=FakeClientID(7); other_id=FakeClientID(7);
    assert(AddResource(id, type_a, (pointer)1) && AddResource(other_id, type_b, (pointer)2));
    guard_allowed=FALSE;
    FreeResource(id, RT_NONE);
    assert(!scope_begins && !scope_ends && !deleted && LookupIDByType(id, type_a));
    guard_allowed=TRUE; nested=1; nested_id=other_id;
    FreeResource(id, RT_NONE);
    assert(!scope_depth && scope_begins == 2 && scope_ends == 2 && deleted == 2);
    id=FakeClientID(7);
    assert(AddResource(id, type_a, (pointer)3));
    FreeResourceByType(id, type_a, TRUE); /* skipped destructors skip both hooks */
    assert(scope_begins == 2 && scope_ends == 2 && deleted == 2);
    assert(xddx_resource_guard(type_a, NULL)); /* legacy setter clears finish */
    id=FakeClientID(7); assert(AddResource(id, type_a, (pointer)4));
    FreeResource(id, RT_NONE);
    assert(scope_begins == 2 && scope_ends == 2 && deleted == 3);
    reset();
    protocol_and_visuals();
    legacy();
    xddx_current = NULL;
    puts("Shared native DIX resources: clients, types, mutation, OOM, limits and teardown PASS");
    return 0;
}
