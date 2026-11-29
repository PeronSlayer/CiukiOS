/* SPDX-License-Identifier: MIT
 * One lifetime transaction for the existing pool/family/core/native server.
 * Research and boundaries: gpu-historical-ports.md, retained owner section. */
#include "dri_owner.h"
#include <ciuki/abi.h>
#include <ciuki/kernel.h>
#include "../linuxdrm/linuxdrm.h"

static struct gpuhist_dri_owner *owners;
static unsigned in_range(const void *p, uint32_t lo, uint32_t hi)
{
    uint32_t a = (uint32_t)(uintptr_t)p; /* K2 target address vocabulary */
    return p && a >= lo && a < hi;
}
unsigned gpuhist_dri_owner_references(uint32_t lo, uint32_t hi)
{
    unsigned count = 0;
    if (lo >= hi) return 0;
    for (const struct gpuhist_dri_owner *o = owners; o; o = o->next) {
#define REF(p) (count += in_range((const void *)(p), lo, hi))
        REF(o); REF(o->hardware.ctx); REF(o->native.ctx); REF(o->master_ctx);
        REF(o->bus_master);
        REF(o->family.open); REF(o->family.close); REF(o->family.reclaim); REF(o->family.command);
        REF(o->native.attach); REF(o->native.detach); REF(o->native.restore2d);
#define HW(member) REF(o->hardware.member)
        HW(live); HW(context); HW(alloc); HW(free); HW(copy_from); HW(copy_to);
        HW(now_us); HW(delay_us); HW(read32); HW(write32); HW(port_read8); HW(port_write8);
        HW(log); HW(idle); HW(verify); HW(publish); HW(revoke);
        HW(pin_resources); HW(unpin_resources);
#undef HW
        const struct linuxdrm_platform *p = o->pool.platform;
        REF(p);
        if (p) {
            REF(p->ctx); REF(p->alloc); REF(p->free); REF(p->dma_alloc_run); REF(p->dma_free_run);
        }
        REF(o->transport.user.ctx); REF(o->transport.user.read); REF(o->transport.user.write);
        for (unsigned i = 0; i < o->transport.used; ++i) REF(o->transport.files[i].identity);
        REF(o->device.maps[1].handle);
        for (unsigned i = 0; i < o->device.buffer_count; ++i) REF(o->device.buffers[i].resource_pin);
#undef REF
    }
    return count;
}

static int result(int e) { return e > 0 ? -EIO : e; }
static int text_copy(char *out, size_t cap, const char *in)
{
    if (!in || !*in) return -EINVAL;
    for (size_t i = 0; i < cap; ++i) {
        out[i] = in[i];
        if (!in[i]) return 0;
    }
    return -EINVAL;
}
static int live(void *ctx, unsigned generation)
{
    struct gpuhist_dri_owner *o = ctx;
    if (!o->generation || generation != o->generation || o->closing) return -EACCES;
    ++o->callbacks;
    int e = o->hardware.live(o->hardware.ctx, generation);
    --o->callbacks;
    return result(e);
}
static int context(void *ctx, unsigned owner, int hardware_context)
{
    struct gpuhist_dri_owner *o = ctx;
    return gpuhist_dri_transport_context(&o->transport, owner, hardware_context);
}
static void *allocate(void *ctx, size_t bytes, unsigned alignment, bool dma, uint32_t *bus)
{
    struct gpuhist_dri_owner *o = ctx;
    ++o->callbacks;
    void *p = gpuhist_dma_pool_alloc(&o->pool, bytes, alignment, dma, bus);
    --o->callbacks;
    return p;
}
static void release(void *ctx, void *p, size_t bytes, bool dma)
{
    struct gpuhist_dri_owner *o = ctx;
    ++o->callbacks;
    gpuhist_dma_pool_free(&o->pool, p, bytes, dma);
    --o->callbacks;
}
static int publish(void *ctx, const void *p, uint32_t bus, unsigned bytes)
{
    struct gpuhist_dri_owner *o = ctx;
    return gpuhist_dma_pool_publish(&o->pool, p, bus, bytes);
}
static int copy_from(void *ctx, void *out, const void *in, size_t bytes)
{
    struct gpuhist_dri_owner *o = ctx;
    return gpuhist_dri_transport_copy_from(&o->transport, out, in, bytes);
}
static int copy_to(void *ctx, void *out, const void *in, size_t bytes)
{
    struct gpuhist_dri_owner *o = ctx;
    return gpuhist_dri_transport_copy_to(&o->transport, out, in, bytes);
}
static uint64_t now_us(void *ctx)
{
    struct gpuhist_dri_owner *o = ctx;
    ++o->callbacks;
    uint64_t value = o->hardware.now_us(o->hardware.ctx);
    --o->callbacks;
    return value;
}
#define FORWARD(name, params, args) \
static int name params { \
    struct gpuhist_dri_owner *o = ctx; \
    ++o->callbacks; \
    int e = o->hardware.name args; \
    --o->callbacks; \
    return result(e); \
}
FORWARD(delay_us, (void *ctx, unsigned us), (o->hardware.ctx, us))
FORWARD(read32, (void *ctx, unsigned off, uint32_t *v), (o->hardware.ctx, off, v))
FORWARD(write32, (void *ctx, unsigned off, uint32_t v), (o->hardware.ctx, off, v))
FORWARD(port_read8, (void *ctx, uint16_t port, uint8_t *v), (o->hardware.ctx, port, v))
FORWARD(port_write8, (void *ctx, uint16_t port, uint8_t v), (o->hardware.ctx, port, v))
FORWARD(idle, (void *ctx), (o->hardware.ctx))
FORWARD(revoke, (void *ctx, unsigned owner), (o->hardware.ctx, owner))
FORWARD(verify, (void *ctx, unsigned owner, unsigned generation, const uint32_t *words,
                 unsigned count, const void *sarea, unsigned bytes),
                (o->hardware.ctx, owner, generation, words, count, sarea, bytes))
FORWARD(pin_resources, (void *ctx, unsigned owner, unsigned generation, const uint32_t *words,
                 unsigned count, const void *sarea, unsigned bytes, void **pin),
                (o->hardware.ctx, owner, generation, words, count, sarea, bytes, pin))
FORWARD(unpin_resources, (void *ctx, void *pin), (o->hardware.ctx, pin))
#undef FORWARD
static void log_message(void *ctx, const char *format, va_list args)
{
    struct gpuhist_dri_owner *o = ctx;
    ++o->callbacks;
    o->hardware.log(o->hardware.ctx, format, args);
    --o->callbacks;
}
static int auth(void *ctx, uint32_t magic)
{
    struct gpuhist_dri_owner *o = ctx;
    return gpuhist_dri_transport_auth(&o->transport, magic);
}
static int revoke_all(void *ctx) { return revoke(ctx, 0); }
static int reclaim(void *ctx, unsigned owner)
{
    struct gpuhist_dri_owner *o = ctx;
    ++o->callbacks;
    int e = o->family.reclaim(&o->device, owner);
    --o->callbacks;
    return result(e);
}
static int command(void *ctx, unsigned op, const void *record, size_t bytes)
{
    struct gpuhist_dri_owner *o = ctx;
    ++o->callbacks;
    int e = o->family.command(&o->device, op, record, bytes);
    --o->callbacks;
    return result(e);
}
static int master(void *ctx)
{
    struct gpuhist_dri_owner *o = ctx;
    ++o->callbacks;
    int e = o->bus_master(o->master_ctx);
    --o->callbacks;
    return result(e);
}
static bool busy(const struct gpuhist_dri_owner *o)
{
    return o->operating || o->callbacks || o->transport.current || o->transport.copying ||
        o->transport.retiring || o->device.submitting || o->device.preparing ||
        o->device.resource_callback || o->device.resource_guard ||
        o->server.resource_depth || o->server.dispatch;
}
static int close_owned(struct gpuhist_dri_owner *o)
{
    o->closing = true;
    int e;
    if (o->transport.server) {
        e = gpuhist_dri_transport_retire(&o->transport);
        if (e) return e;
    }
    if (o->native_pending) {
        e = result(o->native.detach(o->native.ctx));
        if (e) return e;
        o->native_pending = false;
    }
    if (o->server.device) {
        e = dri1_server_unbind(&o->server);
        if (e) return e;
    }
    if (o->device.platform) {
        e = result(o->family.close(&o->device));
        if (e) return e;
        if (o->device.platform) return -EBUSY;
    }
    if (o->restore_pending) {
        e = result(o->native.restore2d(o->native.ctx));
        if (e) return e;
        o->restore_pending = false;
    }
    if (o->pool.platform) {
        e = gpuhist_dma_pool_unbind(&o->pool);
        if (e) return e;
    }
    struct gpuhist_dri_owner **link = &owners;
    while (*link && *link != o) link = &(*link)->next;
    if (!*link) return -EIO; /* retain a broken transaction, never retire silently */
    *link = o->next;
    memset(o, 0, sizeof(*o));
    return 0;
}
int gpuhist_dri_owner_close(struct gpuhist_dri_owner *o)
{
    if (!o) return -EINVAL;
    if (busy(o)) return -EBUSY;
    if (!o->generation) return 0;
    o->operating = true;
    int e = close_owned(o);
    o->operating = false;
    return e;
}
int gpuhist_dri_owner_open(struct gpuhist_dri_owner *o, const struct gpuhist_dri_owner_config *c)
{
    if (!o || !c) return -EINVAL;
    if (busy(o) || o->generation || o->pool.platform || o->device.platform ||
        o->server.device || o->transport.server) return -EBUSY;
    /* Provider entry may reuse the caller's transient config storage.
     * Capture every scalar/callback before the first such entry. */
    const struct gpuhist_dri_owner_config input = *c;
    c = &input;
    const struct dri1_dma_platform *h = &c->hardware;
    if (!c->budget || !c->dma.generation || c->server.generation != c->dma.generation ||
        !h->live || !h->now_us || !h->delay_us || !h->read32 || !h->write32 ||
        !h->idle || !h->verify || !h->revoke || !h->pin_resources || !h->unpin_resources ||
        !c->family.open || !c->family.close ||
        !c->family.reclaim || !c->native.attach || !c->native.detach || !c->native.restore2d ||
        !c->server.version) return -EINVAL;
    int e = text_copy(o->driver, sizeof(o->driver), c->server.driver);
    if (!e) e = text_copy(o->busid, sizeof(o->busid), c->server.busid);
    if (!e) e = text_copy(o->date, sizeof(o->date), c->server.version->date);
    if (!e) e = text_copy(o->description, sizeof(o->description), c->server.version->description);
    if (e) { memset(o, 0, sizeof(*o)); return e; }
    o->generation = c->dma.generation;
    o->hardware = *h;
    o->family = c->family;
    o->native = c->native;
    o->bus_master = c->server.bus_master;
    o->master_ctx = c->server.ctx;
    o->version = *c->server.version;
    o->version.date = o->date;
    o->version.description = o->description;
    o->platform = (struct dri1_dma_platform){.ctx=o, .live=live, .context=context,
        .alloc=allocate, .free=release, .publish=publish, .copy_from=copy_from, .copy_to=copy_to,
        .now_us=now_us, .delay_us=delay_us, .read32=read32, .write32=write32,
        .port_read8=h->port_read8 ? port_read8 : NULL,
        .port_write8=h->port_write8 ? port_write8 : NULL, .log=h->log ? log_message : NULL,
        .idle=idle, .verify=verify, .revoke=revoke,
        .pin_resources=pin_resources, .unpin_resources=unpin_resources};
    o->operating = true;
    o->next = owners;
    owners = o; /* before storage/liveness/provider entry, including failed open */
    e = c->storage ? gpuhist_dma_pool_bind_platform(&o->pool, c->storage, c->budget) :
        gpuhist_dma_pool_bind(&o->pool, c->budget);
    if (!e) {
        o->restore_pending = true; /* family open can partially touch hardware */
        e = result(o->family.open(&o->device, &o->platform, &c->dma, c->init));
        if (!e && (o->device.platform != &o->platform || o->device.generation != o->generation)) e = -EIO;
    }
    if (!e) {
        struct dri1_server_config server = c->server;
        server.ctx = o;
        server.driver = o->driver;
        server.busid = o->busid;
        server.version = &o->version;
        server.auth = auth;
        server.revoke = revoke_all;
        server.reclaim = reclaim;
        server.command = o->family.command ? command : NULL;
        server.bus_master = o->bus_master ? master : NULL;
        e = dri1_server_bind(&o->server, &o->device, &server);
    }
    if (!e) e = gpuhist_dri_transport_bind(&o->transport, &o->server);
    if (!e) e = gpuhist_dri_transport_enter_server(&o->transport);
    if (!e) {
        o->native_pending = true;
        e = result(o->native.attach(o->native.ctx, &o->server, &o->transport));
        /* A retained native setup may have refused its own rollback because
         * this scope was live. Leave it here, never in a destructor. */
        int leave = gpuhist_dri_transport_leave(&o->transport);
        if (!e) e = leave;
    }
    if (!e && (!o->server.open || !o->server.bus_set)) e = -EIO;
    if (!e) e = live(o, o->generation);
    o->operating = false;
    if (e) {
        /* Original open error is preserved; retained generation is the
         * explicit signal that cleanup must retry with this SAME owner. */
        (void)gpuhist_dri_owner_close(o);
        return e;
    }
    return 0;
}
