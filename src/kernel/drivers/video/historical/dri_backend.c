/* SPDX-License-Identifier: MIT */
#include "dri_backend.h"
#include "dri_transport.h"
#include "dri.h"
#include "xddx_protocol.h"
#include "resource.h"
#include <string.h>
struct gpuhist_dri_version {
    struct gpuhist_dri_version *next;
    drmVersion value;
    char name[64], date[32], description[128];
};
static struct gpuhist_dri_backend *bound(void)
{
    struct gpuhist_dri_backend *b = xddx_current ? xddx_current->historical_dri_backend : NULL;
    return b && b->port == xddx_current && b->generation == serverGeneration ? b : NULL;
}
static struct dri1_server *device(int fd, Bool cleanup)
{
    struct gpuhist_dri_backend *b = bound();
    if (!b || !b->server || !b->server->device || b->server->dispatch || !b->server->open || fd <= 0 ||
        b->server->fd != (unsigned)fd || (!cleanup && (xddx_current->fault || dri1_server_live(b->server)))) return NULL;
    return b->server;
}
static int live(void *ctx)
{
    struct gpuhist_dri_backend *b = ctx;
    return bound() == b ? dri1_server_live(b->server) : -13;
}
static void *resolve(void *ctx, const char *name)
{
    if (live(ctx) || !name) return NULL;
    if (!strcmp(name, "GlxSetVisualConfigs")) return (void *)&GlxSetVisualConfigs;
    if (!strcmp(name, "DRIScreenInit")) return (void *)&gpuhist_DRIScreenInit;
    if (!strcmp(name, "DRIQueryVersion")) return (void *)&gpuhist_DRIQueryVersion;
#define IMPORT(n) if (!strcmp(name, #n)) return (void *)&gpuhist_##n
    IMPORT(drmAddContextTag); IMPORT(drmAddMap); IMPORT(drmAuthMagic); IMPORT(drmAvailable);
    IMPORT(drmClose); IMPORT(drmCreateContext); IMPORT(drmCreateDrawable); IMPORT(drmDelContextTag);
    IMPORT(drmDestroyContext); IMPORT(drmDestroyDrawable); IMPORT(drmFreeReservedContextList);
    IMPORT(drmGetContextTag); IMPORT(drmGetLock); IMPORT(drmGetReservedContextList);
    IMPORT(drmInstallSIGIOHandler); IMPORT(drmMap); IMPORT(drmOpen); IMPORT(drmRemoveSIGIOHandler);
    IMPORT(drmGetVersion); IMPORT(drmFreeVersion);
    IMPORT(drmAddBufs); IMPORT(drmMapBufs); IMPORT(drmUnmapBufs); IMPORT(drmCommandWrite);
    IMPORT(drmSetBusid); IMPORT(drmSetContextFlags); IMPORT(drmUnlock); IMPORT(drmUnmap);
#undef IMPORT
    return NULL;
}
static int retire(struct dri1_server *s)
{
    return s->file_transport ? gpuhist_dri_transport_retire(s->file_transport) :
        s->open ? dri1_server_preclose(s) : 0;
}
static int drain(void *ctx)
{
    struct gpuhist_dri_backend *b = ctx;
    return bound() != b ? -13 : b->reserved ? -16 : retire(b->server);
}
static int detach(void *ctx)
{ return gpuhist_dri_backend_unbind(ctx) ? 0 : -16; }
static int client_drain(void *ctx, const void *client, uint64_t generation)
{
    struct gpuhist_dri_backend *b = ctx;
    if (!b || bound() != b || !client || !generation) return -13;
    for (unsigned i = 0; i < DRI1_SERVER_CONTEXTS; ++i) {
        if (b->clients[i].client != client || b->clients[i].generation != generation) continue;
        int e = dri1_server_client_close(b->server, b->clients[i].owner);
        if (e) return e;
        memset(&b->clients[i], 0, sizeof(b->clients[i]));
    }
    return 0;
}
struct client_association {
    ClientPtr client;
    uint64_t generation;
    unsigned slot;
};
static int client_prepare(struct gpuhist_dri_backend *b, uint32_t owner,
                          struct client_association *association)
{
    *association = (struct client_association){.slot=DRI1_SERVER_CONTEXTS};
    int e = dri1_server_owner_live(b->server, owner);
    if (e) return e;
    ClientPtr client = xddx_extension_client();
    if (!client) return 0; /* trusted original DDX/server call */
    if (!xddx_client_active(client) || owner == b->server->config.owner) return -13;
    uint64_t generation = xddx_client_generation((unsigned)client->index);
    if (!generation) return -13;
    unsigned empty = DRI1_SERVER_CONTEXTS;
    for (unsigned i = 0; i < DRI1_SERVER_CONTEXTS; ++i) {
        if (!b->clients[i].owner) { if (empty == DRI1_SERVER_CONTEXTS) empty = i; continue; }
        if (b->clients[i].owner != owner) continue;
        return b->clients[i].client == client && b->clients[i].generation == generation ? 0 : -13;
    }
    if (empty == DRI1_SERVER_CONTEXTS) return -12;
    *association = (struct client_association){.client=client, .generation=generation, .slot=empty};
    return 0;
}
static void client_associate(struct gpuhist_dri_backend *b, uint32_t owner,
                             const struct client_association *association)
{
    unsigned slot = association->slot;
    if (slot == DRI1_SERVER_CONTEXTS) return; /* existing association or server */
    b->clients[slot].client = association->client;
    b->clients[slot].generation = association->generation;
    b->clients[slot].owner = owner;
}
static int caller_owner(struct gpuhist_dri_backend *b, uint32_t *owner)
{
    *owner = b->caller(b->ctx); /* the authenticated transport, exactly once */
    struct client_association association;
    int e = client_prepare(b, *owner, &association);
    if (e) return e;
    client_associate(b, *owner, &association);
    return 0;
}
Bool gpuhist_dri_backend_bind(struct gpuhist_dri_backend *b, struct dri1_server *s,
                              uint32_t (*caller)(void *), void *ctx)
{
    if (!xddx_current || xddx_extensions_busy() || xddx_resources_busy() || xddx_legacy_busy() ||
        xddx_current->historical_dri_backend || !b || b->server || !caller ||
        dri1_server_live(s)) return FALSE;
    *b = (struct gpuhist_dri_backend){.server = s, .port = xddx_current,
        .generation = serverGeneration, .ctx = ctx, .caller = caller};
    b->loader = (struct gpuhist_dri_loader){.ctx=b, .live=live, .resolve=resolve, .defer_extension=TRUE};
    xddx_current->historical_dri_backend = b;
    xddx_current->historical_dri_drain = drain;
    xddx_current->historical_dri_client_drain = client_drain;
    xddx_current->historical_dri_detach = detach;
    if (!gpuhist_dri_loader_bind(&b->loader)) {
        xddx_current->historical_dri_backend = NULL;
        xddx_current->historical_dri_drain = NULL;
        xddx_current->historical_dri_client_drain = NULL;
        xddx_current->historical_dri_detach = NULL;
        memset(b, 0, sizeof(*b));
        return FALSE;
    }
    return TRUE;
}
Bool gpuhist_dri_backend_unbind(struct gpuhist_dri_backend *b)
{
    if (!b || bound() != b || xddx_extensions_busy() || xddx_resources_busy() || xddx_legacy_busy() ||
        b->family || b->versions || b->buffers || b->buffer_list || b->reserved || b->server->file_transport ||
        b->server->open || b->server->maps ||
        b->server->swap || b->server->locked) return FALSE;
    xddx_current->historical_dri_backend = NULL;
    xddx_current->historical_dri_drain = NULL;
    xddx_current->historical_dri_client_drain = NULL;
    xddx_current->historical_dri_detach = NULL;
    if (xddx_current->historical_dri_loader == &b->loader) {
        xddx_current->historical_dri_extension = NULL;
        xddx_current->historical_dri_loader = NULL;
        xddx_current->historical_dri_loaded = false;
        xddx_current->historical_dri_generation = 0;
    }
    memset(b, 0, sizeof(*b));
    return TRUE;
}
Bool gpuhist_dri_backend_preclose(int fd)
{
    struct dri1_server *s = device(fd, TRUE);
    return s && !bound()->reserved && !retire(s);
}
Bool gpuhist_dri_backend_quiescent(int fd)
{
    struct dri1_server *s = device(fd, TRUE);
    return s && !dri1_server_quiescent(s);
}
Bool gpuhist_dri_backend_resource_begin(int fd, uint32_t context, uint32_t drawable)
{
    struct dri1_server *s = device(fd, TRUE);
    return s && !dri1_server_resource_begin(s, context, drawable);
}
void gpuhist_dri_backend_resource_end(void)
{
    struct gpuhist_dri_backend *b = bound();
    if (b) (void)dri1_server_resource_end(b->server);
}
Bool gpuhist_dri_backend_sarea_layout(unsigned offset)
{
    struct gpuhist_dri_backend *b = bound();
    return b && !live(b) && !dri1_server_sarea_layout(b->server, offset);
}
int gpuhist_drmAvailable(void) { struct gpuhist_dri_backend *b = bound(); return b && !live(b); }
int gpuhist_drmOpen(const char *name, const char *bus)
{ struct gpuhist_dri_backend *b = bound(); return b && !live(b) ? dri1_server_open(b->server, name, bus) : -13; }
int gpuhist_drmClose(int fd)
{
    struct gpuhist_dri_backend *b = bound();
    struct dri1_server *s = device(fd, TRUE);
    if (!s) return -13;
    if (b->reserved || b->buffers) return -16;
    int e = retire(s);
    return e ? e : dri1_server_close(s);
}
int gpuhist_drmAddBufs(int fd, int count, int bytes, drmBufDescFlags flags, int start)
{
    struct dri1_server *s = device(fd, FALSE);
    return !s ? -13 : start < 0 ? -22 : dri1_server_addbufs(s, count, bytes, flags, (unsigned)start);
}
drmBufMapPtr gpuhist_drmMapBufs(int fd)
{
    struct dri1_server *s = device(fd, FALSE);
    struct gpuhist_dri_backend *b = bound();
    if (!s || b->buffers) return NULL;
    int count = dri1_server_buffer_count(s);
    if (count <= 0) return NULL;
    drmBufMapPtr map = xcalloc(1, sizeof(*map));
    if (!map) return NULL;
    map->list = xcalloc((unsigned)count, sizeof(*map->list));
    if (!map->list) { xfree(map); return NULL; }
    for (int i = 0; i < count; ++i) {
        int bytes;
        void *staging;
        if (dri1_server_buffer(s, (unsigned)i, &bytes, &staging)) {
            xfree(map->list); xfree(map); return NULL;
        }
        map->list[i].idx = i;
        map->list[i].total = bytes;
        map->list[i].address = staging;
    }
    if (dri1_server_mapbufs(s, (unsigned)count)) {
        xfree(map->list); xfree(map); return NULL;
    }
    map->count = count;
    b->buffer_list = map->list;
    b->buffers = map;
    return map;
}
int gpuhist_drmUnmapBufs(drmBufMapPtr map)
{
    struct gpuhist_dri_backend *b = bound();
    if (!b || !map || map != b->buffers) return -22;
    int e = dri1_server_unmapbufs(b->server);
    if (!e) { xfree(b->buffer_list); xfree(map); b->buffers = NULL; b->buffer_list = NULL; }
    return e;
}
int gpuhist_drmCommandWrite(int fd, unsigned long op, void *record, unsigned long bytes)
{
    struct dri1_server *s = device(fd, TRUE);
    return !s || (!s->closing && !device(fd, FALSE)) ? -13 : op > UINT32_MAX ? -22 :
        dri1_server_command(s, (unsigned)op, record, bytes);
}
drmVersionPtr gpuhist_drmGetVersion(int fd)
{
    struct dri1_server *s = device(fd, FALSE);
    struct gpuhist_dri_backend *b = bound();
    if (!s || !s->config.version) return NULL;
    struct gpuhist_dri_version *v = xalloc(sizeof(*v));
    if (!v) return NULL;
    memset(v, 0, sizeof(*v));
    const struct dri1_server_version *source = s->config.version;
    /* Bounds were checked at server bind; the owner pins these strings. */
    memcpy(v->name, s->config.driver, strlen(s->config.driver) + 1);
    memcpy(v->date, source->date, strlen(source->date) + 1);
    memcpy(v->description, source->description, strlen(source->description) + 1);
    v->value = (drmVersion){source->major, source->minor, source->patchlevel,
        (int)strlen(v->name), v->name, (int)strlen(v->date), v->date,
        (int)strlen(v->description), v->description};
    v->next = b->versions;
    b->versions = v;
    return &v->value;
}
void gpuhist_drmFreeVersion(drmVersionPtr version)
{
    struct gpuhist_dri_backend *b = bound();
    if (!b || !version) return;
    struct gpuhist_dri_version **slot = &b->versions;
    while (*slot && &(*slot)->value != version) slot = &(*slot)->next;
    if (*slot) { struct gpuhist_dri_version *v = *slot; *slot = v->next; xfree(v); }
}
int gpuhist_drmSetBusid(int fd, const char *bus)
{ struct dri1_server *s = device(fd, FALSE); return s ? dri1_server_busid(s, bus) : -13; }
int gpuhist_drmAddMap(int fd, drm_handle_t offset, drmSize bytes, drmMapType type, drmMapFlags flags, drm_handle_t *handle)
{
    struct dri1_server *s = device(fd, FALSE);
    uint32_t h;
    if (!s) return -13;
    if (!handle || offset > UINT32_MAX || bytes > UINT32_MAX) return -22;
    int e = dri1_server_addmap(s, (uint32_t)offset, (uint32_t)bytes, type, flags, &h);
    if (!e) *handle = h;
    return e;
}
int gpuhist_drmMap(int fd, drm_handle_t handle, drmSize bytes, drmAddressPtr out)
{
    struct dri1_server *s = device(fd, FALSE);
    return !s ? -13 : handle > UINT32_MAX || bytes > UINT32_MAX ? -22 :
        dri1_server_map(s, (uint32_t)handle, (uint32_t)bytes, out);
}
int gpuhist_drmUnmap(drmAddress address, drmSize bytes)
{
    struct gpuhist_dri_backend *b = bound();
    return !b ? -13 : bytes > UINT32_MAX ? -22 : dri1_server_unmap(b->server, address, (uint32_t)bytes);
}
drm_context_t *gpuhist_drmGetReservedContextList(int fd, int *count)
{
    struct gpuhist_dri_backend *b = bound();
    if (count) *count = 0;
    if (!device(fd, TRUE) || !count || b->reserved) return NULL;
    b->reserved = b->reserved_storage;
    b->reserved[0] = 0; *count = 1;
    return b->reserved;
}
void gpuhist_drmFreeReservedContextList(drm_context_t *list)
{
    struct gpuhist_dri_backend *b = bound();
    if (b && list && list == b->reserved) b->reserved = NULL;
}
int gpuhist_drmCreateContext(int fd, drm_context_t *id)
{
    struct dri1_server *s = device(fd, FALSE);
    struct gpuhist_dri_backend *b = bound();
    if (!s) return -13;
    uint32_t owner;
    int e = caller_owner(b, &owner);
    return e ? e : dri1_server_context_create(s, owner, id);
}
int gpuhist_drmDestroyContext(int fd, drm_context_t id)
{ struct dri1_server *s = device(fd, TRUE); return s ? dri1_server_context_destroy(s, id) : -13; }
int gpuhist_drmSetContextFlags(int fd, drm_context_t id, drm_context_tFlags flags)
{ struct dri1_server *s = device(fd, FALSE); return s ? dri1_server_context_flags(s, id, flags) : -13; }
int gpuhist_drmAddContextTag(int fd, drm_context_t id, void *tag)
{ struct dri1_server *s = device(fd, FALSE); return s ? dri1_server_context_tag(s, id, tag, false) : -13; }
int gpuhist_drmDelContextTag(int fd, drm_context_t id)
{ struct dri1_server *s = device(fd, TRUE); return s ? dri1_server_context_tag(s, id, NULL, true) : -13; }
void *gpuhist_drmGetContextTag(int fd, drm_context_t id)
{ struct dri1_server *s = device(fd, TRUE); return s ? dri1_server_context_gettag(s, id) : NULL; }
int gpuhist_drmCreateDrawable(int fd, drm_drawable_t *id)
{
    struct dri1_server *s = device(fd, FALSE);
    struct gpuhist_dri_backend *b = bound();
    if (!s) return -13;
    uint32_t owner;
    int e = caller_owner(b, &owner);
    return e ? e : dri1_server_drawable_create(s, owner, id);
}
int gpuhist_drmDestroyDrawable(int fd, drm_drawable_t id)
{ struct dri1_server *s = device(fd, TRUE); return s ? dri1_server_drawable_destroy(s, id) : -13; }
int gpuhist_drmAuthMagic(int fd, drm_magic_t magic)
{
    struct dri1_server *s = device(fd, FALSE);
    if (!s) return -13;
    struct gpuhist_dri_backend *b = bound();
    uint32_t owner;
    int e = 0;
    if (s->file_transport)
        e = gpuhist_dri_transport_auth_caller(s->file_transport, magic, &owner);
    else owner = b->caller(b->ctx);
    if (e) return e;
    struct client_association association;
    e = client_prepare(b, owner, &association);
    if (e) return e;
    /* Authentication consumes the pending magic. Every fallible identity
     * and capacity check belongs BEFORE that lasting grant. The existing
     * native dispatch/display reservation retains the checked slot/client. */
    e = dri1_server_auth(s, magic);
    if (!e) client_associate(b, owner, &association);
    return e;
}
int gpuhist_drmGetLock(int fd, drm_context_t id, drmLockFlags flags)
{ struct dri1_server *s = device(fd, FALSE); return s ? dri1_server_lock(s, id, flags) : -13; }
int gpuhist_drmUnlock(int fd, drm_context_t id)
{ struct dri1_server *s = device(fd, TRUE); return s ? dri1_server_unlock(s, id) : -13; }
int gpuhist_drmInstallSIGIOHandler(int fd, void (*handler)(int, void *, void *))
{ struct dri1_server *s = device(fd, FALSE); return s && handler ? dri1_server_handler(s, handler) : 0; }
int gpuhist_drmRemoveSIGIOHandler(int fd)
{ struct dri1_server *s = device(fd, TRUE); return s ? dri1_server_handler(s, NULL) : 0; }
