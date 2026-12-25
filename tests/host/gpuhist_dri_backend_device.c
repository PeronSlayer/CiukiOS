/* SPDX-License-Identifier: MIT
 * DMA platform fixture in its own compilation domain, as kernel owners
 * never include both the historical kernel and libdrm struct vocabulary. */
#define _POSIX_C_SOURCE 200112L
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include "../../src/kernel/drivers/video/historical/s3v_dma.h"
#include "../../src/kernel/drivers/video/drm/dri1_server.h"
static drm_device_t device;
static unsigned allocations, revokes, last_revoke_owner, reclaims;
static bool busy, revoked, revoke_error;
static bool family, master_error, command_error;
static unsigned idle_calls, idle_budget;
static bool limit_idle, probe_guard;
static bool expect_shared_sarea;
static unsigned char registers[131072];
static unsigned live_calls, fail_live;
static int live(void *ctx, unsigned generation)
{
    (void)ctx;
    if (++live_calls == fail_live) revoked=true;
    return !revoked && generation == 7 ? 0 : -13;
}
void backend_live_fail(unsigned call) { live_calls=0; fail_live=call; }
unsigned backend_live_calls(void) { return live_calls; }
static int context(void *ctx, unsigned owner, int hardware_context)
{ (void)ctx; return dri1_server_context_owned(device.server, owner, hardware_context); }
static void *allocate(void *ctx, size_t bytes, unsigned alignment, bool dma, uint32_t *bus)
{
    (void)ctx;
    void *p=NULL;
    if (alignment < sizeof(void *)) alignment=sizeof(void *);
    if (posix_memalign(&p, alignment, bytes)) return NULL;
    memset(p, 0, bytes); allocations++;
    if (dma) *bus=0x1000000u + allocations * 65536u;
    return p;
}
static void release(void *ctx, void *p, size_t bytes, bool dma)
{ (void)ctx; (void)bytes; (void)dma; assert(p && allocations); allocations--; free(p); }
static int copy(void *ctx, void *out, const void *in, size_t bytes)
{ (void)ctx; memcpy(out, in, bytes); return 0; }
static uint64_t now(void *ctx) { (void)ctx; return 0; }
static int delay(void *ctx, unsigned us) { (void)ctx; (void)us; return 0; }
static int read32(void *ctx, unsigned off, uint32_t *value) { (void)ctx; (void)off; *value=0; return 0; }
static int write32(void *ctx, unsigned off, uint32_t value)
{ (void)ctx; (void)off; (void)value; assert(!"server services must never write a GPU register"); return -5; }
static int idle(void *ctx)
{
    (void)ctx;
    idle_calls++;
    if (probe_guard) {
        struct dri1_server *s = device.server;
        uint32_t id=0;
        assert(s && s->resource_depth && device.resource_guard);
        assert(dri1_dma_begin(&device, 91) < 0 && dri1_server_live(s) < 0);
        assert(dri1_server_context_create(s, 91, &id) < 0 && !id);
        assert(dri1_server_resource_begin(s, 0, 0) < 0); /* no provider reentry */
    }
    if (busy || (limit_idle && !idle_budget)) return -16;
    if (limit_idle) idle_budget--;
    return 0;
}
static int port_read(void *ctx, uint16_t port, uint8_t *v)
{ (void)ctx; (void)port; (void)v; assert(!"DDX setup must not read GPU ports"); return -5; }
static int port_write(void *ctx, uint16_t port, uint8_t v)
{ (void)ctx; (void)port; (void)v; assert(!"DDX setup must not write GPU ports"); return -5; }
static void log_message(void *ctx, const char *format, va_list ap) { (void)ctx; (void)format; (void)ap; }
static int verify(void *ctx, unsigned owner, unsigned generation, const uint32_t *words,
                  unsigned count, const void *sarea, unsigned bytes)
{
    (void)ctx; (void)owner; (void)generation; (void)words; (void)count;
    if (expect_shared_sarea) {
        const drm_s3v_sarea_t *s = sarea;
        assert(bytes == sizeof(*s) && s->dirty == 4 && s->vertex_prim == 7);
        assert(s->nbox == 2 && s->boxes[1].x1 == 3 && s->boxes[1].y2 == 31);
        assert(s->texList[64].next == 0 && s->texList[64].prev == 63);
        assert(s->texList[64].age == -64 && s->texAge == -123);
        assert(s->last_dispatch == 0x12345678 && s->ctxOwner == -1);
    }
    return -95;
}
static int publish(void *ctx, const void *kernel, uint32_t bus, unsigned bytes)
{ (void)ctx; (void)kernel; (void)bus; (void)bytes; assert(!"DDX setup must not publish DMA"); return -5; }
static int revoke_dma(void *ctx, unsigned owner)
{ (void)ctx; last_revoke_owner=owner; revokes++; return revoke_error ? -5 : 0; }
static const struct dri1_dma_platform platform = {.live=live, .alloc=allocate, .free=release,
    .context=context,
    .copy_from=copy, .copy_to=copy, .now_us=now, .delay_us=delay,
    .read32=read32, .write32=write32, .idle=idle, .verify=verify, .publish=publish, .revoke=revoke_dma,
    .port_read8=port_read, .port_write8=port_write, .log=log_message};
struct drm_device *backend_device_open(unsigned private_offset)
{
    struct dri1_dma_config c={.generation=7, .buffers=4, .bytes=4096,
        .sarea_offset=private_offset, .sarea_bytes=616, .register_token=registers,
        .register_bytes=sizeof(registers), .register_handle=0x1000};
    assert(!dri1_dma_open(&device, &platform, &c));
    return &device;
}
struct drm_device *backend_device_open_s3v(unsigned private_offset)
{
    struct dri1_dma_config c={.generation=7, .buffers=16, .bytes=65536,
        .sarea_offset=private_offset, .sarea_bytes=616, .register_token=registers,
        .register_bytes=65536, .register_handle=0x1000};
    drm_s3v_init_t init={.func=S3V_INIT_DMA, .pcimode=1, .mmio_offset=0x1000,
        .sarea_priv_offset=private_offset, .front_width=64, .front_height=64, .front_pitch=128,
        .back_offset=8192, .back_width=64, .back_height=64, .back_pitch=128,
        .depth_offset=16384, .depth_width=64, .depth_height=64, .depth_pitch=128, .texture_offset=24576};
    assert(!gpuhist_s3v_dma_open(&device, &platform, &c, &init));
    family=true;
    return &device;
}
int backend_device_close(void)
{ int e=family ? gpuhist_s3v_dma_close(&device) : dri1_dma_close(&device); if (!e) family=false; return e; }
int backend_command(void *ctx, unsigned op, const void *record, size_t bytes)
{ (void)ctx; return command_error ? -5 : gpuhist_s3v_dma_server_command(&device, op, record, bytes); }
int backend_master(void *ctx) { (void)ctx; return master_error ? -5 : 0; }
void backend_master_error(bool value) { master_error=value; }
void backend_command_error(bool value) { command_error=value; }
void *backend_staging(unsigned index) { return index < device.buffer_count ? device.buffers[index].staging : NULL; }
int backend_dma_close_attempt(void) { return dri1_dma_close(&device); }
unsigned backend_allocations(void) { return allocations; }
void backend_busy(bool value) { busy=value; }
void backend_idle_limit(bool limit, unsigned budget) { limit_idle=limit; idle_budget=budget; }
unsigned backend_idle_calls(void) { return idle_calls; }
void backend_guard_probe(bool value) { probe_guard=value; }
void backend_revoked(bool value) { revoked=value; }
void backend_revoke_error(bool value) { revoke_error=value; }
unsigned backend_revokes(void) { return revokes; }
void *backend_sarea(void) { return device.maps[0].handle; }
void backend_sarea_offset(unsigned value) { device.sarea_offset=value; }
void backend_device_quarantined(bool value) { device.quarantined=value; }
int backend_revoke(void *ctx) { (void)ctx; revokes++; return revoke_error ? -5 : 0; }
int backend_reclaim(void *ctx, unsigned owner)
{
    (void)ctx;
    reclaims++;
    assert(owner && device.server);
    assert(dri1_server_owner_live(device.server, owner) < 0); /* admission closed first */
    assert(dri1_dma_begin(&device, owner) < 0); /* callbacks cannot reenter */
    return family ? gpuhist_s3v_dma_reclaim(&device, owner) : dri1_dma_reclaim(&device, owner);
}
unsigned backend_reclaims(void) { return reclaims; }
unsigned backend_last_revoke_owner(void) { return last_revoke_owner; }
int backend_begin(unsigned owner) { return dri1_dma_begin(&device, owner); }
void backend_grant(unsigned owner, unsigned expected_index, unsigned char pattern, bool pending)
{
    int index=-1, bytes=-1;
    drm_dma_t r={.request_count=1, .request_size=(int)device.buffer_bytes,
        .request_indices=&index, .request_sizes=&bytes};
    assert(!dri1_dma_begin(&device, owner) && !dri1_dma_grant(&device, &r));
    assert(r.granted_count == 1 && index == (int)expected_index);
    drm_buf_t *b=&device.buffers[index];
    memset(b->address, pattern, device.buffer_bytes);
    memset(b->staging, pattern, device.buffer_bytes);
    b->used=16; b->pending=pending;
    if (pending) { assert(!device.dma->this_buffer); device.dma->this_buffer=b; }
}
void backend_check_grant(unsigned index, unsigned owner, unsigned char pattern)
{
    assert(index < device.buffer_count && device.buffers[index].owner == owner);
    const unsigned char *kernel=device.buffers[index].address, *staging=device.buffers[index].staging;
    for (unsigned i=0; i<device.buffer_bytes; ++i) assert(kernel[i] == pattern && staging[i] == pattern);
}
int backend_context(struct dri1_server *s, unsigned owner, int id)
{ return dri1_server_context_owned(s, owner, id); }
/* Real original-DDX context/file authentication, then the real submission
 * conversion/shared core. This fixture's verifier always refuses; no DMA
 * publication or GPU write is permitted even for the correct caller. */
int backend_submit_probe(unsigned owner, int context_id, unsigned buffer_owner)
{
    unsigned retained = allocations;
    int index = -1, bytes = 0;
    drm_dma_t grant = {.request_count=1, .request_size=65536,
        .request_indices=&index, .request_sizes=&bytes};
    assert(!dri1_dma_begin(&device, buffer_owner));
    assert(!dri1_dma_grant(&device, &grant) && grant.granted_count == 1);
    struct gpuhist_s3v_submission r = {.context=context_id,
        .index=(unsigned)index, .bytes=124, .dirty=4, .vertex_prim=7};
    struct dri1_server *s = device.server;
    unsigned previous = s->locked;
    if (previous) assert(!dri1_server_unlock(s, previous));
    bool owned = !dri1_server_context_owned(s, owner, context_id);
    if (owned) assert(!dri1_server_lock(s, (unsigned)context_id, 0));
    int e = gpuhist_s3v_dma_submit(&device, owner, &r);
    assert(!device.submitting && !device.submission_context);
    if (owned && buffer_owner == owner) {
        assert(e == -95);
        struct gpuhist_s3v_client_sarea native = {.nbox=2, .texAge=-123,
            .last_dispatch=0x12345678, .ctxOwner=-1};
        native.boxes[1] = (drm_clip_rect_t){3, 4, 30, 31};
        native.texList[64].prev=63; native.texList[64].age=-64;
        unsigned char *shared = (unsigned char *)device.maps[0].handle + device.sarea_offset;
        memcpy(shared, &native, sizeof(native));
        unsigned char before[616]; memcpy(before, shared, sizeof(before));
        const struct gpuhist_s3v_shared_submission request = {.context=context_id,
            .index=(unsigned)index, .bytes=124, .dirty=4, .vertex_prim=7};
        expect_shared_sarea=true;
        assert(gpuhist_s3v_dma_submit_shared(&device, owner, &request) == -95);
        expect_shared_sarea=false;
        assert(!memcmp(before, shared, sizeof(before)) && !device.submitting);
    }
    if (owned) assert(!dri1_server_unlock(s, (unsigned)context_id));
    if (previous) assert(!dri1_server_lock(s, previous, 0));
    assert(e < 0 && !device.buffers[index].pending && allocations == retained);
    device.buffers[index].owner=0; /* No aliases/dispatch in this fixture. */
    return e;
}
