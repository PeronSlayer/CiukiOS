/* libdrm/DDX platform transport; no device discovery or chip programming.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "native_ddx.h"
#include <ciuki/kernel.h>

struct native_map {
    struct native_map *next;
    struct linuxdrm_native_file *file;
    struct linuxdrm_mapping *mapping;
    unsigned long address;
    size_t bytes;
    void *token;
    int alias_released;
};
struct linuxdrm_native_file {
    struct linuxdrm_native_file *next;
    struct linuxdrm_native *owner;
    struct linuxdrm_file *layer;
    struct native_map *maps;
    struct xddx_drm_ioctl_map *result;
    int display;
    void *token;
};
/* Kernel-private opaque identities do not alias a recycled heap record or
 * a later owner binding. Zero is reserved; exhaustion refuses another open. */
static uintptr_t owner_serial, token_serial, lease_serial;
static struct linuxdrm_native *owners;
static struct linuxdrm_native *owner_of(void *identity)
{
    for (struct linuxdrm_native *n = owners; n; n = n->next)
        if (n->identity == identity) return n;
    return NULL;
}
void *linuxdrm_native_context(struct linuxdrm_native *n)
{ return n && owner_of(n->identity) == n ? n->identity : NULL; }
static struct linuxdrm_native_file *lookup(struct linuxdrm_native *n, void *token)
{
    for (struct linuxdrm_native_file *f = n ? n->files : NULL; f; f = f->next)
        if (f->token == token) return f;
    return NULL;
}
static int access(struct linuxdrm_native *n)
{
    if (!n || !n->device || !n->access) return -19;
    int e = n->access(n->ctx, n->device, n->generation);
    if (e) return e;
    if (linuxdrm_quarantined(n->device) || linuxdrm_owner_lost(n->device)) return -5;
    return linuxdrm_device_held(n->device) ? -16 : 0;
}
static int completed(struct linuxdrm_native *n, int error)
{ return n->result ? n->result(n->ctx, error) : error; }
int linuxdrm_native_init(struct linuxdrm_native *n, const struct linuxdrm_native *owner)
{
    if (!n || !owner || !owner->device || !owner->driver || !owner->busid || !owner->generation ||
        !owner->access || !owner->alloc || !owner->free || !owner->mapper.map ||
        !owner->mapper.revoke || !owner->mapper.release || owner->files || owner->identity || owner->next ||
        owner->executions) return -22;
    if (n->device || n->files || n->executions) return -16;
    if (owner_serial == UINTPTR_MAX) return -28;
    int e = owner->access(owner->ctx, owner->device, owner->generation);
    if (e) return e;
    struct linuxdrm_stats stats;
    linuxdrm_get_stats(owner->device, &stats);
    if (stats.kms_policy != LINUXDRM_KMS_PROVIDER) return -13;
    *n = *owner;
    n->identity = (void *)++owner_serial;
    n->next = owners; owners = n;
    return 0;
}
int linuxdrm_native_fini(struct linuxdrm_native *n)
{
    if (!n) return -22;
    if (n->files || n->executions) return -16;
    struct linuxdrm_native **link = &owners;
    while (*link && *link != n) link = &(*link)->next;
    if (*link) *link = n->next;
    memset(n, 0, sizeof(*n));
    return 0;
}
struct linuxdrm_file *linuxdrm_native_layer_file(struct linuxdrm_native *n, void *token)
{
    struct linuxdrm_native_file *f = lookup(n, token);
    return f && !access(n) ? f->layer : NULL;
}
static int open_file(void *ctx, const char *driver, const char *busid, void **out)
{
    struct linuxdrm_native *n = owner_of(ctx);
    if (!out) return -22;
    *out = NULL;
    int e = access(n);
    if (e) return e;
    if ((driver && strncmp(driver, n->driver, strlen(n->driver) + 1)) ||
        (busid && strncmp(busid, n->busid, strlen(n->busid) + 1))) return -19;
    if (token_serial == UINTPTR_MAX) return -28;
    struct linuxdrm_native_file *f = n->alloc(n->ctx, sizeof(*f));
    if (!f) return -12;
    memset(f, 0, sizeof(*f));
    f->display = 1;
    for (struct linuxdrm_native_file *old = n->files; old; old = old->next)
        if (old->display && old->layer) f->display = 0;
    e = f->display ? linuxdrm_open_display(n->device, n->pid, &f->layer) :
                     linuxdrm_open(n->device, n->pid, 0, &f->layer);
    if (e) { n->free(n->ctx, f); return e; }
    f->owner = n; f->next = n->files; n->files = f;
    f->token = (void *)++token_serial;
    *out = f->token;
    return completed(n, 0);
}
static int close_file(void *ctx, void *token)
{
    struct linuxdrm_native *n = owner_of(ctx);
    struct linuxdrm_native_file *f = lookup(n, token);
    if (!f) return -9;
    if (f->maps || f->result) return -16;
    if (f->layer) {
        int e = linuxdrm_close(f->layer);
        if (e) return completed(n, e);
        /* release has consumed the Linux file even if the owner's console
         * publication fails afterwards. Keep only a cleanup token on that
         * error; a retry must not call release on a freed file. */
        f->layer = NULL;
        e = completed(n, 0);
        if (e) return e;
    }
    struct linuxdrm_native_file **link = &n->files;
    while (*link != f) link = &(*link)->next;
    *link = f->next; n->free(n->ctx, f);
    return 0;
}
static int copy_read(void *ctx, void *dst, linuxdrm_u64 address, uint32_t bytes)
{
    (void)ctx;
    if (!address || address > UINTPTR_MAX || bytes > UINTPTR_MAX - (uintptr_t)address) return -14;
    memcpy(dst, (const void *)(uintptr_t)address, bytes);
    return 0;
}
static int copy_write(void *ctx, linuxdrm_u64 address, const void *src, uint32_t bytes)
{
    (void)ctx;
    if (!address || address > UINTPTR_MAX || bytes > UINTPTR_MAX - (uintptr_t)address) return -14;
    memcpy((void *)(uintptr_t)address, src, bytes);
    return 0;
}
static int alias_map(void *ctx, struct linuxdrm_mapping *mapping, const void *space,
                      linuxdrm_u64 offset, uint32_t pages, int writable, unsigned long *address)
{
    struct linuxdrm_native_file *f = ctx;
    struct linuxdrm_native *n = f->owner;
    if (!f->result || f->result->lease || !pages || (uint64_t)pages * 4096u > SIZE_MAX) return -22;
    if (lease_serial == UINTPTR_MAX) return -28;
    struct native_map *m = n->alloc(n->ctx, sizeof(*m));
    if (!m) return -12;
    memset(m, 0, sizeof(*m));
    int e = n->mapper.map(n->mapper.ctx, mapping, space, offset, pages, writable, &m->address);
    if (e) { n->free(n->ctx, m); return e; }
    m->file = f; m->mapping = mapping; m->bytes = (size_t)pages * 4096u;
    m->token = (void *)++lease_serial;
    m->next = f->maps; f->maps = m;
    *f->result = (struct xddx_drm_ioctl_map){.address = (void *)(uintptr_t)m->address,
                                           .lease = m->token, .bytes = m->bytes};
    *address = m->address;
    return 0;
}
static void alias_revoke(void *ctx, struct linuxdrm_mapping *mapping, uint32_t first, uint32_t pages)
{
    struct linuxdrm_native_file *f = ctx;
    f->owner->mapper.revoke(f->owner->mapper.ctx, mapping, first, pages);
}
static int alias_release(void *ctx, struct linuxdrm_mapping *mapping)
{
    struct linuxdrm_native_file *f = ctx;
    struct linuxdrm_native *n = f->owner;
    struct native_map **link = &f->maps;
    while (*link && (*link)->mapping != mapping) link = &(*link)->next;
    if (!*link) return -22;
    struct native_map *m = *link;
    if (m->alias_released) return 0;
    int e = n->mapper.release(n->mapper.ctx, mapping);
    if (e) return e;
    m->alias_released = 1;
    /* Upstream may unwind a newly made VMA later in the same ioctl. */
    if (f->result) {
        if (f->result->lease == m->token) memset(f->result, 0, sizeof(*f->result));
        *link = m->next; n->free(n->ctx, m);
    }
    return 0;
}
static struct linuxdrm_file_mapper mapper(struct linuxdrm_native_file *f)
{
    return (struct linuxdrm_file_mapper){.ctx = f, .map = alias_map,
                                        .revoke = alias_revoke, .release = alias_release};
}
static int ioctl_mapped(void *ctx, void *token, uint32_t command, void *arg, uint32_t bytes,
                         struct xddx_drm_ioctl_map *out)
{
    struct linuxdrm_native *n = owner_of(ctx);
    struct linuxdrm_native_file *f = lookup(n, token);
    if (!f || !f->layer) return -9;
    if (!out || bytes != ((command >> 16) & 0x3fffu) || bytes > 4096 || (bytes && !arg)) return -22;
    memset(out, 0, sizeof(*out));
    int e = access(n);
    if (e) return e;
    if (f->result) return -16;
    const struct linuxdrm_file_mapper vm = mapper(f);
    const struct linuxdrm_user user = {.read = copy_read, .write = copy_write};
    f->result = out;
    e = linuxdrm_ioctl_mapped(f->layer, command, arg, bytes, (uintptr_t)arg, &user, &vm);
    f->result = NULL;
    return completed(n, e);
}
/* Plain callers deliberately lack vm_mmap authority. */
static int ioctl_file(void *ctx, void *token, uint32_t command, void *arg, uint32_t bytes)
{
    struct linuxdrm_native *n = owner_of(ctx);
    struct linuxdrm_native_file *f = lookup(n, token);
    if (!f || !f->layer) return -9;
    if (bytes != ((command >> 16) & 0x3fffu) || bytes > 4096 || (bytes && !arg)) return -22;
    int e = access(n);
    if (e) return e;
    const struct linuxdrm_user user = {.read = copy_read, .write = copy_write};
    return completed(n, linuxdrm_ioctl(f->layer, command, arg, bytes, (uintptr_t)arg, &user));
}
static int map_file(void *ctx, void *token, uint64_t offset, size_t bytes, void **address, void **lease)
{
    struct linuxdrm_native *n = owner_of(ctx);
    struct linuxdrm_native_file *f = lookup(n, token);
    if (!f || !f->layer) return -9;
    if (!address || !lease || !bytes) return -22;
    *address = NULL; *lease = NULL;
    int e = access(n);
    if (e) return e;
    if (f->result) return -16;
    const struct linuxdrm_file_mapper vm = mapper(f);
    struct xddx_drm_ioctl_map result = {0};
    unsigned long value;
    f->result = &result;
    e = linuxdrm_map_mapped(f->layer, offset, bytes, 1, &vm, &value);
    f->result = NULL;
    if (result.lease) { *address = result.address; *lease = result.lease; }
    return completed(n, e);
}
static int unmap_file(void *ctx, void *lease)
{
    struct linuxdrm_native *n = owner_of(ctx);
    for (struct linuxdrm_native_file *f = n ? n->files : NULL; f; f = f->next) {
        struct native_map **link = &f->maps;
        while (*link && (*link)->token != lease) link = &(*link)->next;
        if (!*link) continue;
        struct native_map *m = *link;
        if (m->mapping) {
            int e = linuxdrm_unmap(m->mapping);
            /* VM release precedes vm_close/fput inside the layer. The
             * Linux VMA is consumed only when that complete call succeeds;
             * a contained unwind may still require its cleanup retry. */
            if (!e) m->mapping = NULL;
            e = completed(n, e);
            if (e) return e;
        }
        *link = m->next; n->free(n->ctx, m);
        return 0;
    }
    return -22;
}
static long read_file(void *ctx, void *token, void *buffer, size_t bytes)
{
    struct linuxdrm_native *n = owner_of(ctx);
    struct linuxdrm_native_file *f = lookup(n, token);
    if (!f || !f->layer) return -9;
    if (!buffer || !bytes || bytes > 65536) return -22;
    int e = access(n);
    if (e) return e;
    int got = linuxdrm_read_events(f->layer, buffer, (uint32_t)bytes);
    e = completed(n, got < 0 ? got : 0);
    return e ? e : got;
}
int linuxdrm_native_ready(struct linuxdrm_native *n, void *token)
{
    struct linuxdrm_native_file *f = lookup(n, token);
    if (!f || !f->layer) return -9;
    int e = access(n);
    if (e) return e;
    int ready = linuxdrm_events_ready(f->layer);
    e = completed(n, ready < 0 ? ready : 0);
    return e ? e : ready;
}
static int ready_file(void *ctx, void *token) { return linuxdrm_native_ready(owner_of(ctx), token); }
static void __attribute__((noreturn)) fatal_file(void *ctx, int error)
{
    /* Native libraries enter through the same retained execution scope as
     * their CPU faults. No independent reset, teardown or panic path. */
    struct linuxdrm_native *n = owner_of(ctx);
    linuxdrm_execution_fault(n->device, error);
}
const struct xddx_drm_ops linuxdrm_native_ddx_ops = {
    .open = open_file, .close = close_file, .ioctl = ioctl_file, .map = map_file,
    .unmap = unmap_file, .read = read_file, .ioctl_mapped = ioctl_mapped, .ready = ready_file,
    .fatal = fatal_file
};
const struct xddx_drm_ops *linuxdrm_native_ops(void) { return &linuxdrm_native_ddx_ops; }
