/* SPDX-License-Identifier: MIT
 * File identity/magic and bounded user copies, on the SAME shared server.
 * Research/decisions: gpu-historical-ports.md, Round 13 copied transport. */
#include "dri_transport.h"
#include "../drm/dri1_dma.h"
#include <ciuki/kernel.h>
#include <string.h>

#define SERVER_SCOPE (DRI1_SERVER_CONTEXTS + 1u)

static int retained(const struct gpuhist_dri_transport *t)
{
    return t && t->server && t->server->file_transport == t &&
        t->server->device && t->server->device->platform &&
        t->server->device->server == t->server &&
        t->generation == t->server->config.generation &&
        t->generation == t->server->device->generation ? 0 : -EACCES;
}
static int live(struct gpuhist_dri_transport *t)
{
    int e = retained(t);
    return e ? e : t->closing ? -EACCES : dri1_server_live(t->server);
}
static int active(struct gpuhist_dri_transport *t)
{
    int e = live(t);
    return e ? e : t->server->open && t->server->bus_set ? 0 : -EACCES;
}
static bool busy(const struct gpuhist_dri_transport *t)
{
    return t->copying || t->retiring || t->server->dispatch || t->server->device->submitting ||
        t->server->device->resource_callback || t->server->device->preparing;
}
static struct gpuhist_dri_file *file(struct gpuhist_dri_transport *t,
                                   const void *identity, uint32_t process)
{
    if (!identity || !process) return NULL;
    for (unsigned i = 0; i < t->used; ++i)
        if (t->files[i].identity == identity && t->files[i].process == process)
            return &t->files[i];
    return NULL;
}
static int file_live(struct gpuhist_dri_transport *t, struct gpuhist_dri_file *f)
{
    int e = active(t);
    return e ? e : !f || f->closing || f->closed ? -EACCES :
        dri1_server_owner_live(t->server, f->owner);
}
static uint32_t caller(struct gpuhist_dri_transport *t)
{
    if (active(t)) return 0;
    if (t->current == SERVER_SCOPE) return t->server->config.owner;
    if (!t->current || t->current > t->used) return 0;
    struct gpuhist_dri_file *f = &t->files[t->current - 1u];
    return !f->authenticated || file_live(t, f) ? 0 : f->owner;
}
uint32_t gpuhist_dri_transport_caller(void *ctx) { return caller(ctx); }
int gpuhist_dri_transport_context(void *ctx, unsigned owner, int context)
{
    struct gpuhist_dri_transport *t = ctx;
    return !owner || caller(t) != owner ? -EACCES :
        dri1_server_context_owned(t->server, owner, context);
}

int gpuhist_dri_transport_bind(struct gpuhist_dri_transport *t, struct dri1_server *s)
{
    if (!t || !s) return -EINVAL;
    if (t->server || t->used || t->current || t->copying || t->closing || t->retiring ||
        s->file_transport || s->fd)
        return -EBUSY; /* sole token issuer, before the server's first open */
    int e = dri1_server_live(s);
    if (e) return e;
    *t = (struct gpuhist_dri_transport){.server=s, .generation=s->config.generation,
        .next_owner=1, .next_magic=1};
    s->file_transport = t;
    return 0;
}
int gpuhist_dri_transport_unbind(struct gpuhist_dri_transport *t)
{
    int e = retained(t);
    if (e) return e;
    if (t->current || busy(t)) return -EBUSY;
    if (t->closing && !t->server->drained) return -EBUSY;
    for (unsigned i = 0; i < t->used; ++i) if (!t->files[i].closed) return -EBUSY;
    t->server->file_transport = NULL;
    memset(t, 0, sizeof(*t));
    return 0;
}
int gpuhist_dri_transport_retire(struct gpuhist_dri_transport *t)
{
    int e = retained(t);
    if (e) return e;
    if (t->current || busy(t) || t->server->resource_depth) return -EBUSY;
    t->closing = t->retiring = true;
    for (unsigned i = 0; i < t->used; ++i) {
        t->files[i].closing = true;
        t->files[i].authenticated = false;
    }
    e = dri1_server_preclose(t->server);
    t->retiring = false;
    if (e) return e;
    /* The global proof already covers every file, including contextless
     * grants. Keep original DIX contexts/tags for their native destructors;
     * do not invent another fallible reclaim after that proof. */
    for (unsigned i = 0; i < t->used; ++i) t->files[i].closed = true;
    return gpuhist_dri_transport_unbind(t);
}
int gpuhist_dri_file_open(struct gpuhist_dri_transport *t, const void *identity,
                         uint32_t process, uint32_t *owner)
{
    int e = active(t);
    if (e) return e;
    if (!identity || !process || !owner) return -EINVAL;
    if (t->current || busy(t)) return -EBUSY;
    for (unsigned i = 0; i < t->used; ++i)
        if (t->files[i].identity == identity) return -EACCES;
    if (t->used == DRI1_SERVER_CONTEXTS) return -ENOMEM;
    uint32_t token = t->next_owner;
    if (token == t->server->config.owner) ++token;
    if (!token) return -EOVERFLOW;
    t->next_owner = token + 1u; /* zero means exhausted, never wrap */
    t->files[t->used++] = (struct gpuhist_dri_file){.identity=identity,
        .process=process, .owner=token};
    *owner = token;
    return 0;
}
int gpuhist_dri_file_close(struct gpuhist_dri_transport *t, const void *identity, uint32_t process)
{
    int e = retained(t); /* cleanup authority survives generation revocation */
    if (e) return e;
    if (t->current || busy(t)) return -EBUSY;
    struct gpuhist_dri_file *f = file(t, identity, process);
    if (!f) return -EACCES;
    if (f->closed) return 0;
    f->closing = true; /* stop scope/auth/copy admission BEFORE callbacks */
    f->authenticated = false;
    e = dri1_server_client_close(t->server, f->owner);
    if (e) return e;
    f->closed = true;
    return 0;
}
int gpuhist_dri_file_magic(struct gpuhist_dri_transport *t, const void *identity,
                          uint32_t process, uint32_t *magic)
{
    int e = active(t);
    if (e) return e;
    if (!magic) return -EINVAL;
    if (busy(t)) return -EBUSY;
    struct gpuhist_dri_file *f = file(t, identity, process);
    e = file_live(t, f);
    if (e) return e;
    if (t->current && t->current != SERVER_SCOPE &&
        t->current != (unsigned)(f - t->files) + 1u) return -EACCES;
    if (!f->magic) {
        if (!t->next_magic) return -EOVERFLOW;
        f->magic = t->next_magic++;
    }
    *magic = f->magic; /* stable GETMAGIC, consumed lookup never reappears */
    return 0;
}
static int auth_file(struct gpuhist_dri_transport *t, uint32_t magic,
                     struct gpuhist_dri_file **out)
{
    int e = active(t);
    if (e) return e;
    if (busy(t)) return -EBUSY;
    if (!magic || !t->current) return -EACCES;
    for (unsigned i = 0; i < t->used; ++i) {
        struct gpuhist_dri_file *f = &t->files[i];
        if (f->magic != magic || f->authenticated) continue;
        if (t->current != SERVER_SCOPE && t->current != i + 1u) return -EACCES;
        e = file_live(t, f);
        if (e) return e;
        *out = f;
        return 0;
    }
    return -EINVAL;
}
int gpuhist_dri_transport_auth_caller(void *ctx, uint32_t magic, uint32_t *owner)
{
    struct gpuhist_dri_transport *t = ctx;
    if (!owner) return -EINVAL;
    struct gpuhist_dri_file *f;
    int e = auth_file(t, magic, &f);
    if (!e) *owner = t->current == SERVER_SCOPE ? t->server->config.owner : f->owner;
    return e;
}
int gpuhist_dri_transport_auth(void *ctx, uint32_t magic)
{
    struct gpuhist_dri_transport *t = ctx;
    struct gpuhist_dri_file *f;
    int e = auth_file(t, magic, &f);
    if (!e) f->authenticated = true;
    return e;
}
int gpuhist_dri_transport_enter(struct gpuhist_dri_transport *t, const void *identity,
                               uint32_t process, const struct drm_user_copy *u)
{
    int e = active(t);
    if (e) return e;
    if (t->current || busy(t)) return -EBUSY;
    if (!u || !u->read || !u->write) return -EINVAL;
    struct gpuhist_dri_file *f = file(t, identity, process);
    e = file_live(t, f);
    if (e) return e;
    t->user = *u;
    t->current = (unsigned)(f - t->files) + 1u;
    return 0;
}
int gpuhist_dri_transport_enter_server(struct gpuhist_dri_transport *t)
{
    /* Original ScreenInit opens the native fd inside this scope. Caller
     * still returns zero until that server has opened and set its busid. */
    int e = live(t);
    if (e) return e;
    if (t->current || busy(t)) return -EBUSY;
    t->current = SERVER_SCOPE;
    return 0;
}
int gpuhist_dri_transport_server_scope(struct gpuhist_dri_transport *t)
{
    /* ScreenInit has not opened the server yet, so caller() deliberately
     * returns zero. Validate the real kernel scope without fabricating an
     * authenticated client or accepting a caller-supplied owner token. */
    int e = live(t);
    return e ? e : t->current != SERVER_SCOPE || busy(t) ? -EACCES : 0;
}
int gpuhist_dri_transport_leave(struct gpuhist_dri_transport *t)
{
    int e = retained(t);
    if (e) return e;
    if (busy(t)) return -EBUSY;
    if (!t->current) return -EINVAL;
    t->current = 0;
    memset(&t->user, 0, sizeof(t->user));
    return 0;
}
static int client(struct gpuhist_dri_transport *t, uint32_t *owner)
{
    *owner = caller(t);
    return !*owner || t->current == SERVER_SCOPE ? -EACCES : 0;
}
static int range(uintptr_t address, size_t bytes)
{
    return !address || address > UINT32_MAX || bytes > DRI1_DMA_MAX_BYTES ||
        (uint64_t)address + bytes > (uint64_t)UINT32_MAX + 1u ? -EFAULT : 0;
}
static int user_read(struct gpuhist_dri_transport *t, uint32_t owner, void *out,
                     uint32_t address, unsigned bytes)
{
    int e = t->user.read(t->user.ctx, out, address, bytes);
    if (e) return e < 0 ? e : -EFAULT;
    /* A copy may sleep. Never publish a copied record after loss/close. */
    return caller(t) == owner ? 0 : -EACCES;
}
int gpuhist_dri_transport_copy_from(void *ctx, void *out, const void *in, size_t bytes)
{
    struct gpuhist_dri_transport *t = ctx;
    uint32_t owner;
    int e = client(t, &owner);
    if (e) return e;
    if (t->copying) return -EBUSY;
    if (!out || range((uintptr_t)in, bytes)) return -EFAULT;
    t->copying = true;
    e = bytes ? user_read(t, owner, out, (uint32_t)(uintptr_t)in, (unsigned)bytes) : 0;
    t->copying = false;
    return e;
}
int gpuhist_dri_transport_copy_to(void *ctx, void *out, const void *in, size_t bytes)
{
    struct gpuhist_dri_transport *t = ctx;
    uint32_t owner;
    int e = client(t, &owner);
    if (e) return e;
    if (t->copying) return -EBUSY;
    if (!in || range((uintptr_t)out, bytes)) return -EFAULT;
    t->copying = true;
    e = bytes ? t->user.write(t->user.ctx, (uint32_t)(uintptr_t)out, in, (unsigned)bytes) : 0;
    if (e > 0) e = -EFAULT;
    if (!e && caller(t) != owner) e = -EACCES;
    t->copying = false;
    return e;
}
static int target(struct gpuhist_dri_transport *t, uint32_t owner, int context,
                  unsigned index, unsigned offset, unsigned bytes, void **staging)
{
    if (caller(t) != owner) return -EACCES;
    int e = dri1_server_context_owned(t->server, owner, context);
    if (e) return e;
    drm_device_t *d = t->server->device;
    if (index >= d->buffer_count || !bytes || offset > d->buffer_bytes ||
        bytes > d->buffer_bytes - offset || d->buffers[index].pending) return -EINVAL;
    *staging = dri1_dma_staging(d, owner, index);
    return *staging ? 0 : -EACCES;
}
int gpuhist_dri_transport_upload(struct gpuhist_dri_transport *t, int context,
                                unsigned index, unsigned offset, uint32_t address, unsigned bytes)
{
    uint32_t owner;
    int e = client(t, &owner);
    if (e) return e;
    if (busy(t)) return -EBUSY;
    void *staging;
    e = target(t, owner, context, index, offset, bytes, &staging);
    if (e) return e;
    if (range(address, bytes)) return -EFAULT;
    drm_device_t *d = t->server->device;
    const struct dri1_dma_platform *p = d->platform;
    uint32_t ignored = 0;
    t->copying = true;
    void *copy = p->alloc(p->ctx, bytes, 4, false, &ignored);
    if (!copy) { t->copying = false; return -ENOMEM; }
    e = caller(t) == owner ? user_read(t, owner, copy, address, bytes) : -EACCES;
    void *current;
    if (!e) e = target(t, owner, context, index, offset, bytes, &current);
    if (!e && current != staging) e = -EACCES;
    if (!e) memcpy((unsigned char *)staging + offset, copy, bytes);
    p->free(p->ctx, copy, bytes, false);
    t->copying = false;
    return e;
}
