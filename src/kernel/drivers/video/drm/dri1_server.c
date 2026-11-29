/* SPDX-License-Identifier: MIT
 * drm_context.h, drm_bufs.h, drm_lock.h and libdrm's context tags, on the
 * SAME DRI1 DMA device. See gpu-historical-ports.md for the pinned sources
 * and deliberately bounded native substitutions. No register writes. */
#include "dri1_server.h"
#include "dri1_dma.h"
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#include <string.h>

static int retained(struct dri1_server *s)
{
    return s && s->device && s->device->platform &&
        s->device->generation == s->config.generation && !s->dispatch &&
        !s->device->resource_callback ? 0 : -EINVAL;
}
int dri1_server_live(struct dri1_server *s)
{
    int e = retained(s);
    if (e) return e;
    return s->closing || s->resource_depth ? -EACCES : dri1_dma_live(s->device);
}
static bool submission_busy(const struct dri1_server *s)
{
    return s->device->submitting || s->device->preparing || s->device->resource_callback;
}
int dri1_server_sarea_layout(struct dri1_server *s, uint32_t offset)
{
    int e = dri1_server_live(s);
    return e ? e : offset == s->device->sarea_offset ? 0 : -EINVAL;
}
static int active(struct dri1_server *s)
{
    int e = dri1_server_live(s);
    return e ? e : s->open && s->bus_set ? 0 : -EACCES;
}
static int idle(struct dri1_server *s)
{
    int e = dri1_dma_idle(s->device);
    if (e) {
        s->closing = true;
        s->device->quarantined = true;
    }
    return e > 0 ? -EIO : e;
}
int dri1_server_quiescent(struct dri1_server *s)
{
    int e = retained(s);
    return e ? e : s->drained || s->resource_depth ? 0 : idle(s);
}
int dri1_server_bind(struct dri1_server *s, struct drm_device *d, const struct dri1_server_config *c)
{
    if (!s || s->device || !d || !c || !c->generation || !c->owner ||
        !c->driver || !*c->driver || !c->busid || !*c->busid || !c->auth || !c->revoke || !c->reclaim ||
        !c->framebuffer_bytes || (c->framebuffer & 4095u) || (c->framebuffer_bytes & 4095u) ||
        c->framebuffer > UINT32_MAX - c->framebuffer_bytes ||
        c->generation != d->generation || d->server || dri1_dma_live(d)) return -EINVAL;
    if (c->version && (c->version->major < 0 || c->version->minor < 0 ||
        c->version->patchlevel < 0 || !c->version->date || !c->version->description ||
        strlen(c->driver) > 63 || strlen(c->version->date) > 31 ||
        strlen(c->version->description) > 127)) return -EINVAL;
    if (c->register_bytes && ((c->registers & 4095u) ||
        (c->register_bytes & 4095u) || c->registers > UINT32_MAX - c->register_bytes ||
        c->register_bytes != d->maps[1].size || d->maps[1].offset <= 2 ||
        d->maps[1].offset > UINT32_MAX)) return -EINVAL;
    memset(s, 0, sizeof(*s));
    s->device = d;
    s->config = *c;
    /* Kernel context zero is reserved, as DRM_RESERVED_CONTEXTS == 1. */
    s->contexts[0] = (struct dri1_server_context){.owner = c->owner, .live = true};
    d->server = s;
    d->owner_live = dri1_server_owner_live;
    d->context_locked = dri1_server_context_locked;
    return 0;
}
int dri1_server_unbind(struct dri1_server *s)
{
    if (retained(s)) return -EINVAL;
    if (s->resource_depth || s->file_transport || submission_busy(s)) return -EBUSY;
    if (s->open || s->maps || s->buffers_mapped || s->swap || s->locked) return -EBUSY;
    for (unsigned i = 0; i < DRI1_SERVER_CONTEXTS; ++i)
        if (s->contexts[i].tag || (i && s->contexts[i].live)) return -EBUSY;
    for (unsigned i = 0; i < DRI1_SERVER_DRAWABLES; ++i)
        if (s->drawables[i].id) return -EBUSY;
    s->device->server = NULL;
    s->device->owner_live = NULL;
    s->device->context_locked = NULL;
    memset(s, 0, sizeof(*s));
    return 0;
}
int dri1_server_open(struct dri1_server *s, const char *name, const char *bus)
{
    int e = dri1_server_live(s);
    if (e) return e;
    if (!name || strcmp(name, s->config.driver) || (bus && strcmp(bus, s->config.busid))) return -ENODEV;
    if (s->open) return -EBUSY;
    if (s->fd == INT32_MAX) return -EOVERFLOW;
    s->fd++;
    s->open = true;
    return (int)s->fd;
}
int dri1_server_busid(struct dri1_server *s, const char *bus)
{
    int e = dri1_server_live(s);
    if (e) return e;
    if (!s->open || !bus || strcmp(bus, s->config.busid)) return -EACCES;
    s->bus_set = true;
    return 0;
}
int dri1_server_addmap(struct dri1_server *s, uint32_t offset, uint32_t bytes,
                       unsigned type, unsigned flags, uint32_t *handle)
{
    int e = active(s);
    if (e) return e;
    if (!handle) return -EINVAL;
    if (type == 2 && !offset && flags == 0x20 && bytes == DRI1_DMA_MAX_SAREA) {
        s->shm_added = true;
        *handle = 1; /* opaque token, NOT a physical or virtual address */
    } else if (!type && !flags && offset == s->config.framebuffer && bytes == s->config.framebuffer_bytes) {
        s->frame_added = true;
        *handle = 2; /* descriptor only: raw framebuffer MAP is refused */
    } else if (type == 1 && !flags && s->config.register_bytes &&
        offset == s->config.registers && bytes == s->config.register_bytes) {
        *handle = (uint32_t)s->device->maps[1].offset;
        /* Descriptor only. No client register alias or new mapping. */
    } else return -EACCES;
    return 0;
}
int dri1_server_map(struct dri1_server *s, uint32_t handle, uint32_t bytes, void **out)
{
    int e = active(s);
    if (e) return e;
    if (!out || handle != 1 || bytes != DRI1_DMA_MAX_SAREA || !s->shm_added) return -EACCES;
    if (s->maps == UINT32_MAX) return -EOVERFLOW;
    *out = s->device->maps[0].handle;
    s->maps++;
    return 0;
}
int dri1_server_preclose(struct dri1_server *s)
{
    int e = retained(s);
    if (e) return e;
    if (s->resource_depth || submission_busy(s)) return -EBUSY;
    if (s->drained) return 0;
    s->closing = true; /* No new work, even if idle or revoke fails. */
    s->dispatch = true; /* callbacks cannot erase/rebind the retained owner */
    e = idle(s);
    if (!e) {
        s->device->resource_callback = true;
        e = s->config.revoke(s->config.ctx);
        s->device->resource_callback = false;
    }
    s->dispatch = false;
    if (e) { s->device->quarantined = true; return e < 0 ? e : -EIO; }
    /* Cleanup authority now proves DMA idle AND all client aliases gone.
     * Only here may a corrupt/dead client's lock word be discarded. */
    __atomic_store_n(&((dri1_hw_lock *)s->device->maps[0].handle)->lock, 0, __ATOMIC_RELEASE);
    s->locked = s->current = 0;
    s->drained = true;
    return 0;
}
int dri1_server_unmap(struct dri1_server *s, void *address, uint32_t bytes)
{
    int e = retained(s);
    if (e) return e;
    if (!s->open || !s->maps || address != s->device->maps[0].handle || bytes != DRI1_DMA_MAX_SAREA) return -EINVAL;
    e = dri1_server_preclose(s);
    if (e) return e;
    --s->maps; /* allocation stays with dri1_dma_close, never this alias */
    return 0;
}
int dri1_server_close(struct dri1_server *s)
{
    int e = retained(s);
    if (e) return e;
    if (!s->open) return -EINVAL;
    e = dri1_server_preclose(s);
    if (e) return e;
    /* Preclose can drain all files first. Their transport must retire its
     * retained identities before close erases the global drain proof. */
    if (s->file_transport) return -EBUSY;
    if (s->maps || s->buffers_mapped || s->locked || s->swap) return -EBUSY;
    for (unsigned i = 0; i < DRI1_SERVER_CONTEXTS; ++i)
        if (s->contexts[i].tag || (i && s->contexts[i].live)) return -EBUSY;
    for (unsigned i = 0; i < DRI1_SERVER_DRAWABLES; ++i)
        if (s->drawables[i].id) return -EBUSY;
    s->open = s->bus_set = s->shm_added = s->frame_added = false;
    s->buffers_added = s->table_added = false;
    /* A failed init can retry with the same owner; quarantine cannot. */
    s->closing = s->drained = false;
    return 0;
}
int dri1_server_addbufs(struct dri1_server *s, int count, int bytes, unsigned flags, unsigned long start)
{
    int e = active(s);
    if (e) return e;
    if (flags || s->buffers_mapped) return -EINVAL;
    drm_device_t *d = s->device;
    if (!s->buffers_added && !start && count == (int)d->buffer_count && bytes == (int)d->buffer_bytes) {
        s->buffers_added = true;
        return count;
    }
    /* The old DDX passes DRM_RESTRICTED as agp_offset, not flags. This
     * describes the existing kernel-only address table; never remap it. */
    if (s->buffers_added && !s->table_added && count == 1 && bytes == 8192 && start == 1 &&
        d->buffers[d->buffer_count].total >= bytes) {
        s->table_added = true;
        return 1;
    }
    return -EINVAL;
}
int dri1_server_buffer(struct dri1_server *s, unsigned index, int *bytes, void **staging)
{
    int e = active(s);
    if (e) return e;
    if (!s->buffers_added || !s->table_added || !bytes || !staging ||
        index >= s->device->buffer_count || !s->device->buffers[index].staging) return -EINVAL;
    *bytes = s->device->buffers[index].total;
    *staging = s->device->buffers[index].staging;
    return 0;
}
int dri1_server_buffer_count(struct dri1_server *s)
{
    int e = active(s);
    if (e) return e;
    if (!s->buffers_added || !s->table_added || s->buffers_mapped) return -EINVAL;
    return (int)s->device->buffer_count; /* hardware address table excluded */
}
int dri1_server_mapbufs(struct dri1_server *s, unsigned expected_count)
{
    int count = dri1_server_buffer_count(s);
    if (count < 0) return count;
    if (!expected_count || expected_count != (unsigned)count) return -EINVAL;
    s->buffers_mapped = true;
    return 0;
}
int dri1_server_unmapbufs(struct dri1_server *s)
{
    int e = retained(s);
    if (e) return e;
    if (!s->open || !s->buffers_mapped) return -EINVAL;
    e = dri1_server_preclose(s);
    if (!e) s->buffers_mapped = false;
    return e;
}
int dri1_server_command(struct dri1_server *s, unsigned op, const void *record, size_t bytes)
{
    /* A retained family CLEANUP may run after revoke. The owner callback
     * must refuse INIT after liveness loss and never free shared storage. */
    int e = s && s->closing && s->drained ? retained(s) : active(s);
    if (e) return e;
    if (!s->open || !s->bus_set || !record || !bytes || !s->config.command) return -EINVAL;
    s->dispatch = true;
    e = s->config.command(s->config.ctx, op, record, bytes);
    s->dispatch = false;
    if (e && s->closing) {
        s->device->quarantined = true;
        s->drained = false; /* lower cleanup fault invalidates the proof */
    }
    return e > 0 ? -EIO : e;
}
int dri1_server_bus_master(struct dri1_server *s)
{
    int e = active(s);
    if (e) return e;
    if (!s->config.bus_master) return -ENODEV;
    s->dispatch = true;
    e = s->config.bus_master(s->config.ctx);
    s->dispatch = false;
    return e > 0 ? -EIO : e;
}
int dri1_server_auth(struct dri1_server *s, uint32_t magic)
{
    int e = active(s);
    return e ? e : s->config.auth(s->config.ctx, magic);
}
static struct dri1_server_context *context(struct dri1_server *s, uint32_t id)
{
    for (unsigned i = 0; i < DRI1_SERVER_CONTEXTS; ++i)
        if (s->contexts[i].id == id && (s->contexts[i].live || s->contexts[i].tag)) return &s->contexts[i];
    return NULL;
}
int dri1_server_owner_live(void *server, unsigned owner)
{
    struct dri1_server *s = server;
    int e = active(s);
    if (e) return e;
    if (!owner) return -EACCES;
    for (unsigned i = 0; i < DRI1_SERVER_CONTEXTS; ++i)
        if (s->closed_files[i].owner == owner) return -EACCES;
    return 0;
}
static bool client_drained(struct dri1_server *s, uint32_t owner)
{
    if (s->drained) return true;
    for (unsigned i = 0; i < DRI1_SERVER_CONTEXTS; ++i)
        if (s->closed_files[i].owner == owner) return s->closed_files[i].drained;
    return false;
}
int dri1_server_client_close(struct dri1_server *s, uint32_t owner)
{
    int e = retained(s);
    if (e) return e;
    if (s->resource_depth || submission_busy(s)) return -EBUSY;
    if (!s->open || !owner) return -EINVAL;
    /* Global preclose has already stopped admission and proved full
     * idle/revocation. Do not repeat a fallible callback after that proof. */
    if (s->drained) return 0;
    unsigned slot = DRI1_SERVER_CONTEXTS;
    for (unsigned i = 0; i < DRI1_SERVER_CONTEXTS; ++i) {
        if (s->closed_files[i].owner == owner) { slot = i; break; }
        if (!s->closed_files[i].owner && slot == DRI1_SERVER_CONTEXTS) slot = i;
    }
    if (slot == DRI1_SERVER_CONTEXTS) {
        s->closing = true; /* cannot retain another file's admission tombstone */
        s->device->quarantined = true;
        return -ENOMEM;
    }
    if (s->closed_files[slot].drained) return 0;
    s->closed_files[slot].owner = owner; /* stop admission BEFORE callbacks */
    s->dispatch = true;
    e = s->config.reclaim(s->config.ctx, owner);
    s->dispatch = false;
    if (e) {
        s->device->quarantined = true;
        return e < 0 ? e : -EIO;
    }
    /* The dead file can no longer write its SHM aliases. Only its own
     * context's lock may be discarded; another file's lock is preserved. */
    uint32_t *word = &((dri1_hw_lock *)s->device->maps[0].handle)->lock;
    uint32_t value = __atomic_load_n(word, __ATOMIC_ACQUIRE);
    struct dri1_server_context *c = context(s, value & 0x3fffffffu);
    if ((value & 0x80000000u) && c && c->owner == owner &&
        !__atomic_compare_exchange_n(word, &value, 0, false, __ATOMIC_RELEASE, __ATOMIC_RELAXED)) {
        /* Other clients still have their OWN SHM aliases. Never overwrite
         * a lock value changed after the ownership check. */
        s->device->quarantined = true;
        return -EBUSY;
    }
    c = context(s, s->locked);
    if (c && c->owner == owner) s->locked = 0;
    c = context(s, s->current);
    if (c && c->owner == owner) s->current = 0;
    s->closed_files[slot].drained = true;
    return 0;
}
int dri1_server_resource_end(struct dri1_server *s)
{
    int e = retained(s);
    if (e) return e;
    if (!s->resource_depth || !s->device->resource_guard) return -EINVAL;
    if (!--s->resource_depth) s->device->resource_guard = false;
    return 0;
}
int dri1_server_resource_begin(struct dri1_server *s, uint32_t id, uint32_t drawable)
{
    int e = retained(s);
    if (e) return e;
    if (submission_busy(s)) return -EBUSY;
    if (!s->open || (id && drawable)) return -EINVAL;
    struct dri1_server_context *c = id ? context(s, id) : NULL;
    if (id && (!c || !c->live)) return -EINVAL;
    uint32_t owner = c ? c->owner : 0;
    if (drawable) {
        for (unsigned i = 0; i < DRI1_SERVER_DRAWABLES; ++i)
            if (s->drawables[i].id == drawable) { owner = s->drawables[i].owner; break; }
        if (!owner) return -EINVAL;
    }
    if (s->resource_depth == DRI1_SERVER_CONTEXTS + DRI1_SERVER_DRAWABLES) return -EBUSY;
    bool outer = !s->resource_depth;
    ++s->resource_depth;
    s->device->resource_guard = true; /* stop even raw DMA admission FIRST */
    if (outer && !client_drained(s, owner)) {
        s->dispatch = true; /* provider cannot reenter native cleanup */
        e = idle(s);
        s->dispatch = false;
    }
    if (!e && id) {
        uint32_t *word = &((dri1_hw_lock *)s->device->maps[0].handle)->lock;
        uint32_t value = __atomic_load_n(word, __ATOMIC_ACQUIRE);
        bool held = (value & 0x80000000u) && (value & 0x3fffffffu) == id;
        /* Prepare the only remaining fallible context operation BEFORE
         * unlink. Accept the DRM contention bit; preserve every other lock.
         * A live client can change SHM without the display reservation. */
        if ((s->locked == id && !held) || (held &&
            !__atomic_compare_exchange_n(word, &value, 0, false, __ATOMIC_RELEASE, __ATOMIC_RELAXED))) {
            s->closing = true;
            s->device->quarantined = true;
            e = -EBUSY;
        } else if (s->locked == id) s->locked = 0;
    }
    if (e) (void)dri1_server_resource_end(s);
    return e;
}
static int context_create(struct dri1_server *s, uint32_t owner, uint32_t *id, bool kernel);
int dri1_server_context_create(struct dri1_server *s, uint32_t owner, uint32_t *id)
{ return context_create(s, owner, id, false); }
int dri1_server_context_create_kernel(struct dri1_server *s, uint32_t owner, uint32_t *id)
{ return context_create(s, owner, id, true); }
static int context_create(struct dri1_server *s, uint32_t owner, uint32_t *id, bool kernel)
{
    int e = active(s);
    if (e) return e;
    if (!owner || !id) return -EINVAL;
    e = dri1_server_owner_live(s, owner);
    if (e) return e;
    e = idle(s); /* a failed DIX allocation can unwind this new context */
    if (e) return e;
    if (s->next_context == 0x3fffffffu) return -EOVERFLOW; /* DRM_LOCK_CONTEXT mask */
    for (unsigned i = 1; i < DRI1_SERVER_CONTEXTS; ++i) if (!s->contexts[i].live && !s->contexts[i].tag) {
        *id = ++s->next_context; /* no reuse/ABA within this binding */
        s->contexts[i] = (struct dri1_server_context){.id = *id, .owner = owner, .live = true, .kernel = kernel};
        return 0;
    }
    return -ENOMEM;
}
int dri1_server_context_owned(struct dri1_server *s, uint32_t owner, int id)
{
    int e = dri1_server_owner_live(s, owner);
    if (e) return e;
    struct dri1_server_context *c = id > 0 ? context(s, (uint32_t)id) : NULL;
    return c && c->live && owner && c->owner == owner ? 0 : -EACCES;
}
int dri1_server_context_locked(void *server, unsigned owner, int id)
{
    struct dri1_server *s = server;
    if (retained(s) || !s->open || !s->bus_set || s->closing || s->resource_depth ||
        !owner || id <= 0 || s->locked != (uint32_t)id || s->current != (uint32_t)id)
        return -EACCES;
    struct dri1_server_context *c = context(s, (uint32_t)id);
    if (!c || !c->live || c->owner != owner) return -EACCES;
    for (unsigned i = 0; i < DRI1_SERVER_CONTEXTS; ++i)
        if (s->closed_files[i].owner == owner) return -EACCES;
    uint32_t word = __atomic_load_n(&((dri1_hw_lock *)s->device->maps[0].handle)->lock, __ATOMIC_ACQUIRE);
    return (word & 0xbfffffffu) == (0x80000000u | (uint32_t)id) ? 0 : -EACCES;
}
int dri1_server_context_destroy(struct dri1_server *s, uint32_t id)
{
    int e = retained(s);
    if (e) return e;
    if (submission_busy(s)) return -EBUSY;
    struct dri1_server_context *c = id ? context(s, id) : NULL;
    if (!s->open || !c || !c->live) return -EINVAL;
    /* A closed file cannot submit again or retain aliases. Do not insert
     * a second fallible idle inside an already guarded DIX destructor. */
    e = s->resource_depth || client_drained(s, c->owner) ? 0 : idle(s);
    if (e) return e;
    if (s->locked == id) {
        e = dri1_server_unlock(s, id);
        if (e) return e;
    }
    c->live = false; /* retain tag until drmDelContextTag, upstream order */
    if (s->current == id) s->current = 0;
    return 0;
}
int dri1_server_context_flags(struct dri1_server *s, uint32_t id, unsigned flags)
{
    int e = active(s);
    if (e) return e;
    struct dri1_server_context *c = context(s, id);
    if (!c || !c->live || flags & ~3u) return -EINVAL;
    c->flags = flags;
    return 0;
}
int dri1_server_context_tag(struct dri1_server *s, uint32_t id, void *tag, bool remove)
{
    int e = remove ? retained(s) : active(s);
    if (e) return e;
    if (submission_busy(s)) return -EBUSY;
    struct dri1_server_context *c = context(s, id);
    if (!s->open || !c || (remove ? !c->tag : !c->live || !tag || (c->tag && c->tag != tag))) return -EINVAL;
    c->tag = remove ? NULL : tag;
    return 0;
}
void *dri1_server_context_gettag(struct dri1_server *s, uint32_t id)
{
    if (retained(s) || !s->open) return NULL;
    struct dri1_server_context *c = context(s, id);
    return c ? c->tag : NULL;
}
int dri1_server_drawable_create(struct dri1_server *s, uint32_t owner, uint32_t *id)
{
    int e = active(s);
    if (e) return e;
    if (!owner || !id) return -EINVAL;
    e = dri1_server_owner_live(s, owner);
    if (e) return e;
    e = idle(s);
    if (e) return e;
    if (s->next_drawable == UINT32_MAX) return -EOVERFLOW;
    for (unsigned i = 0; i < DRI1_SERVER_DRAWABLES; ++i) if (!s->drawables[i].id) {
        *id = ++s->next_drawable;
        s->drawables[i] = (struct dri1_server_drawable){*id, owner};
        return 0;
    }
    return -ENOMEM;
}
int dri1_server_drawable_destroy(struct dri1_server *s, uint32_t id)
{
    int e = retained(s);
    if (e) return e;
    if (submission_busy(s)) return -EBUSY;
    if (!s->open || !id) return -EINVAL;
    for (unsigned i = 0; i < DRI1_SERVER_DRAWABLES; ++i) if (s->drawables[i].id == id) {
        e = s->resource_depth || client_drained(s, s->drawables[i].owner) ? 0 : idle(s);
        if (e) return e;
        s->drawables[i] = (struct dri1_server_drawable){0};
        return 0;
    }
    return -EINVAL;
}
int dri1_server_lock(struct dri1_server *s, uint32_t id, unsigned flags)
{
    int e = active(s);
    if (e) return e;
    if (submission_busy(s)) return -EBUSY;
    struct dri1_server_context *c = context(s, id);
    if (!c || !c->live || !id || flags & ~15u) return -EINVAL;
    e = dri1_server_owner_live(s, c->owner);
    if (e) return e;
    if (s->swap && !c->tag && !c->kernel) return -EINVAL; /* original DRISwapContext needs a new-context tag */
    if (s->locked && s->locked != id) return -EBUSY;
    if (flags) { e = idle(s); if (e) return e; }
    volatile uint32_t *word = &((dri1_hw_lock *)s->device->maps[0].handle)->lock;
    uint32_t expected = 0, value = 0x80000000u | id;
    if (!s->locked && !__atomic_compare_exchange_n(word, &expected, value, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED))
        return -EBUSY; /* bounded refusal: never steal a client lock */
    if (s->locked && (__atomic_load_n(word, __ATOMIC_RELAXED) & 0xbfffffffu) != value) return -EACCES;
    s->locked = id;
    if (s->current != id && s->swap && !c->kernel) {   /* a kernel client's context never reaches the DRI module's swap */
        s->dispatch = true;
        struct dri1_server_context *old = context(s, s->current);
        s->swap((int)s->fd, old ? old->tag : NULL, c->tag);
        s->dispatch = false;
    }
    s->current = id;
    return 0;
}
int dri1_server_unlock(struct dri1_server *s, uint32_t id)
{
    int e = retained(s);
    if (e) return e;
    if (submission_busy(s)) return -EBUSY;
    /* Original CloseScreen unlocks again after destroying its context. */
    if (s->drained && !s->locked) return 0;
    if (!s->open || !id || s->locked != id) return -EACCES;
    volatile uint32_t *word = &((dri1_hw_lock *)s->device->maps[0].handle)->lock;
    uint32_t expected = __atomic_load_n(word, __ATOMIC_ACQUIRE);
    if ((expected & 0xbfffffffu) != (0x80000000u | id)) return -EACCES;
    if (!__atomic_compare_exchange_n(word, &expected, 0, false, __ATOMIC_RELEASE, __ATOMIC_RELAXED)) return -EACCES;
    s->locked = 0;
    return 0;
}
int dri1_server_handler(struct dri1_server *s, void (*handler)(int, void *, void *))
{
    if (handler ? active(s) : retained(s)) return 0;
    if (submission_busy(s)) return 0;
    if (!s->open || (handler && s->swap) || (!handler && !s->swap)) return 0;
    s->swap = handler;
    return 1;
}
