/* SPDX-License-Identifier: MIT
 * Original ViRGE kernel dispatch, real upstream primitive, immutable-copy
 * verification and shared ownership against a register/DMA allocator model.
 * No hardware, H1 or runtime admission; the verifier covers the copied
 * colour-state/geometry grammar, not general texture/depth/state packets. */
#define _POSIX_C_SOURCE 200112L
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include "../../src/kernel/drivers/video/historical/s3v_dma.h"
#include "../../src/kernel/drivers/video/historical/s3v_verify.h"
#include "../../src/kernel/drivers/video/drm/dri1_server.h"
#include "../../sdk/mesa-historical/probe.h"
#include "../../src/kernel/drivers/video/historical/s3v_3d_owner.h"
#include "../../src/kernel/drivers/video/historical/dma_pool.h"

static drm_device_t device, other;
static struct dri1_server server;
static unsigned char register_token[65536];
static uint32_t packet[31];
struct allocation { void *ptr; size_t bytes; bool dma; };
struct model {
    struct allocation allocations[80];
    unsigned attempts, fail_at, live, copies, copy_fault, outputs, output_fault;
    uint32_t next_bus, wp, rp;
    unsigned writes, reads, verifies, delays, ports, logs, publications, idles, revokes;
    unsigned revoke_owner, idle_fault_at;
    int publish_error, revoke_error;
    bool revoke_publish;
    unsigned offsets[64];
    uint32_t values[64];
    uint64_t now;
    bool alive, hold, no_fifo, frozen, read_fault, write_fault, mutate, revoke_verify;
    uint32_t expected_dirty;
    int expected_primitive;
    struct gpuhist_s3v_submission *mutate_request;
    drm_s3v_sarea_t expected_sarea;
    bool check_sarea, revoke_copy;
    int context_error;
    bool lose_lock_verify, lose_lock_publish, probe_scope, cursor_overlap;
    unsigned lose_lock_read, lose_lock_write;
    struct gpuhist_s3v_binding resource_targets[16];
    bool resource_held[16];
    unsigned resource_current, resource_pins, resource_unpins;
};
static struct gpuhist_s3v_binding target(unsigned owner, unsigned generation)
{
    return (struct gpuhist_s3v_binding){.owner = owner, .generation = generation,
        .surface_owner = 9, .surface_generation = 7, .device = 0x5631,
        .width = 32, .height = 32, .framebuffer_bytes = 4096,
        .bytes = 2048, .pitch = 64, .cpp = 2, .x2 = 32, .y2 = 32};
}

static int live(void *ctx, unsigned generation)
{ struct model *m = ctx; return m->alive && generation == 7 ? 0 : -EACCES; }
static int context(void *ctx, unsigned owner, int hardware_context)
{
    struct model *m = ctx;
    if (device.server && !m->context_error)
        return dri1_server_context_owned(device.server, owner, hardware_context);
    return m->context_error ? m->context_error :
        hardware_context >= 0 && (unsigned)hardware_context == owner + 100 ? 0 : -EACCES;
}
static void *allocate(void *ctx, size_t bytes, unsigned alignment, bool dma, uint32_t *bus)
{
    struct model *m = ctx;
    if (++m->attempts == m->fail_at) return NULL;
    if (alignment < sizeof(void *)) alignment = sizeof(void *);
    void *ptr = NULL;
    if (posix_memalign(&ptr, alignment, bytes)) return NULL;
    memset(ptr, 0xa5, bytes);
    if (dma) { *bus = m->next_bus; m->next_bus += (uint32_t)bytes; }
    for (unsigned i = 0; i < 80; ++i) if (!m->allocations[i].ptr) {
        m->allocations[i] = (struct allocation){ptr, bytes, dma};
        ++m->live;
        return ptr;
    }
    assert(!"allocation ledger exhausted");
    return NULL;
}
static void deallocate(void *ctx, void *ptr, size_t bytes, bool dma)
{
    struct model *m = ctx;
    for (unsigned i = 0; i < 80; ++i) if (m->allocations[i].ptr == ptr) {
        assert(bytes == m->allocations[i].bytes && dma == m->allocations[i].dma);
        m->allocations[i].ptr = NULL;
        --m->live;
        free(ptr);
        return;
    }
    assert(!"unknown/double free");
}
static int copy_from(void *ctx, void *to, const void *from, size_t bytes)
{
    struct model *m = ctx;
    if (++m->copies == m->copy_fault || (!from && bytes)) return -EFAULT;
    memcpy(to, from, bytes);
    if (from == m->mutate_request) {
        assert(bytes == sizeof(*m->mutate_request));
        memset(m->mutate_request, 0xff, bytes);
    }
    if (m->revoke_copy) m->alive = false;
    return 0;
}
static int copy_to(void *ctx, void *to, const void *from, size_t bytes)
{
    struct model *m = ctx;
    if (++m->outputs == m->output_fault || (!to && bytes)) return -EFAULT;
    memcpy(to, from, bytes);
    return 0;
}
static uint64_t now(void *ctx) { return ((struct model *)ctx)->now; }
static int delay(void *ctx, unsigned us)
{
    struct model *m = ctx;
    ++m->delays;
    if (!m->frozen) m->now += us;
    return 0;
}
static int read32(void *ctx, unsigned off, uint32_t *value)
{
    struct model *m = ctx;
    ++m->reads;
    if (m->lose_lock_read == m->reads)
        ((dri1_hw_lock *)device.maps[0].handle)->lock = 0;
    if (m->read_fault) return -EIO;
    switch (off) {
    case 0x8504: *value = m->no_fifo ? 0 : 31u << 8; break;
    case 0x8594: *value = m->wp; break;
    case 0x8598: *value = m->rp; break;
    default: assert(!"unexpected original status register");
    }
    return 0;
}
static int write32(void *ctx, unsigned off, uint32_t value)
{
    struct model *m = ctx;
    assert(m->alive && m->writes < 64);
    assert(m->publications); /* No register write before DMA visibility. */
    assert(m->resource_pins > m->resource_unpins);
    m->offsets[m->writes] = off;
    m->values[m->writes++] = value;
    if (m->lose_lock_write == m->writes)
        ((dri1_hw_lock *)device.maps[0].handle)->lock = 0;
    if (m->write_fault) return -EIO;
    if (off == 0x8594) {
        m->wp = value & 0xfffcu;
        if (!m->hold) m->rp = m->wp;
    } else if (off == 0x8598) m->rp = value;
    return 0;
}
static int port_read(void *ctx, uint16_t port, uint8_t *value)
{ struct model *m = ctx; assert(port == 0x3d5); ++m->ports; *value = 0x20; return 0; }
static int port_write(void *ctx, uint16_t port, uint8_t value)
{ struct model *m = ctx; assert(port == 0x3d4 || port == 0x3d5); (void)value; ++m->ports; return 0; }
static int idle(void *ctx)
{
    struct model *m = ctx;
    ++m->idles;
    return m->hold || m->idles == m->idle_fault_at ? -EBUSY : 0;
}
static int revoke(void *ctx, unsigned owner)
{
    struct model *m = ctx;
    ++m->revokes;
    m->revoke_owner = owner;
    if (!owner) assert((device.closing || (device.server && server.closing)) && !device.drained && m->idles);
    return m->revoke_error;
}
static int publish(void *ctx, const void *kernel, uint32_t bus, unsigned bytes)
{
    struct model *m = ctx;
    assert(m->verifies && !m->writes && bytes == sizeof(packet));
    assert(kernel == device.buffers[0].address && bus == device.buffers[0].bus_address);
    assert(!memcmp(kernel, packet, sizeof(packet))); /* Verified COPY, not staging. */
    ++m->publications;
    if (m->lose_lock_publish) ((dri1_hw_lock *)device.maps[0].handle)->lock = 0;
    if (m->revoke_publish) m->alive = false;
    return m->publish_error;
}
static void module_log(void *ctx, const char *format, va_list ap)
{
    struct model *m = ctx;
    char text[256];
    int n = vsnprintf(text, sizeof(text), format, ap);
    assert(n > 0 && n < (int)sizeof(text));
    ++m->logs;
}
static int verify(void *ctx, unsigned owner, unsigned generation,
                  const uint32_t *words, unsigned count, const void *shared, unsigned bytes)
{
    struct model *m = ctx;
    ++m->verifies;
    assert(!m->writes); /* Every fixture verifies before its first dispatch write. */
    assert(owner && generation == 7 && bytes == sizeof(drm_s3v_sarea_t));
    assert(words != device.buffers[0].staging && words != device.buffers[0].address);
    const drm_s3v_sarea_t *s = shared;
    assert(s != (void *)((unsigned char *)device.maps[0].handle + device.sarea_offset));
    assert(m->resource_held[m->resource_current] &&
        device.buffers[0].resource_pin == &m->resource_targets[m->resource_current]);
    assert(dri1_dma_prepare(&device, 0, count * 4) == -EBUSY);
    if (m->check_sarea) assert(!memcmp(s, &m->expected_sarea, sizeof(*s)));
    if (m->probe_scope) {
        assert(device.submitting);
        assert(!dri1_server_context_locked(&server, owner, device.submission_context));
        assert(dri1_dma_begin(&device, owner) == -EBUSY);
        assert(dri1_server_preclose(&server) == -EBUSY && !server.closing);
        assert(dri1_server_unlock(&server, (unsigned)device.submission_context) == -EBUSY);
    }
    if (s->dirty != m->expected_dirty || s->vertex_prim != m->expected_primitive) return -EINVAL;
    int e = gpuhist_s3v_verify_stream(&m->resource_targets[m->resource_current], words, count);
    if (m->mutate) {
        memset(device.buffers[0].staging, 0xff, sizeof(packet));
        drm_s3v_sarea_t *client = (void *)((unsigned char *)device.maps[0].handle + device.sarea_offset);
        client->dirty = 0xffffffff;
        client->vertex_prim = -123;
        assert(s->dirty == m->expected_dirty && s->vertex_prim == m->expected_primitive);
        assert(!memcmp(words, packet, sizeof(packet)));
    }
    if (m->revoke_verify) m->alive = false;
    if (m->lose_lock_verify) ((dri1_hw_lock *)device.maps[0].handle)->lock = 0;
    return e;
}
static int pin_resources(void *ctx, unsigned owner, unsigned generation, const uint32_t *words,
                         unsigned count, const void *sarea, unsigned bytes, void **pin)
{
    struct model *m = ctx;
    assert(device.resource_callback && device.preparing && !*pin && words && count &&
        sarea && bytes == sizeof(drm_s3v_sarea_t));
    assert(dri1_dma_prepare(&device, 0, count * 4) == -EBUSY);
    if (device.server) assert(dri1_server_preclose(&server) < 0 && !server.closing);
    for (unsigned i = 0; i < 16; ++i) if (!m->resource_held[i]) {
        m->resource_targets[i] = target(owner, generation);
        if (m->cursor_overlap)
            m->resource_targets[i].bytes = m->resource_targets[i].framebuffer_bytes - 1024 + 1;
        m->resource_held[i] = true; m->resource_current = i; ++m->resource_pins;
        *pin = &m->resource_targets[i];
        return 0;
    }
    return -ENOMEM;
}
static int unpin_resources(void *ctx, void *pin)
{
    struct model *m = ctx;
    assert(device.resource_callback && m->idles && !m->hold &&
        (device.preparing || (m->revokes && !m->revoke_error)));
    for (unsigned i = 0; i < 16; ++i) if (pin == &m->resource_targets[i]) {
        assert(m->resource_held[i]); m->resource_held[i] = false; ++m->resource_unpins;
        return 0;
    }
    assert(!"foreign resource token"); return -EINVAL;
}
static struct dri1_dma_platform platform(struct model *m)
{
    return (struct dri1_dma_platform){.ctx = m, .live = live, .context = context, .alloc = allocate,
        .free = deallocate, .copy_from = copy_from, .copy_to = copy_to,
        .now_us = now, .delay_us = delay, .read32 = read32, .write32 = write32,
        .port_read8 = port_read, .port_write8 = port_write, .log = module_log, .idle = idle, .verify = verify,
        .publish = publish, .revoke = revoke,
        .pin_resources = pin_resources, .unpin_resources = unpin_resources};
}
static struct dri1_dma_config config(void)
{
    return (struct dri1_dma_config){.generation = 7, .buffers = 16, .bytes = 65536,
        .sarea_offset = 4096, .sarea_bytes = sizeof(drm_s3v_sarea_t),
        .register_token = register_token, .register_bytes = sizeof(register_token), .register_handle = 0x1234};
}
static drm_s3v_init_t init_record(void)
{
    return (drm_s3v_init_t){.func = S3V_INIT_DMA, .pcimode = 1,
        .sarea_priv_offset = 4096, .mmio_offset = 0x1234,
        .front_width = 32, .front_height = 32, .front_pitch = 128,
        .back_width = 32, .back_height = 32, .back_pitch = 128,
        .depth_width = 32, .depth_height = 32, .depth_pitch = 64};
}
static void start(struct model *m, struct dri1_dma_platform *p)
{
    *m = (struct model){.alive = true, .next_bus = 0x1000000,
        .expected_dirty = 4, .expected_primitive = 7};
    *p = platform(m);
    struct dri1_dma_config c = config();
    drm_s3v_init_t i = init_record();
    assert(gpuhist_s3v_dma_open(&device, p, &c, &i) == 0);
    assert(m->live == 35 && !m->writes && device.dev_private && m->logs);
    /* Round 18: the owner's pool budget is what the real core and the original module charge. The ledger holds
     * the SAREA map (8 KiB, 4 KiB aligned), 17 DMA buffers (aligned to their size), 16 staging copies and the
     * module's one private record; the budget adds the one copied submission that can be in flight. */
    {
        size_t total = 0, family = 0;
        for (unsigned i = 0; i < 80; ++i) {
            const struct allocation *a = &m->allocations[i];
            if (!a->ptr) continue;
            bool known = a->dma ? a->bytes == c.bytes : (a->bytes == 8192 || a->bytes == c.bytes);
            unsigned align = a->dma ? (unsigned)a->bytes : a->bytes == 8192 ? 4096u : 4u;
            if (!known) { assert(!family); family = a->bytes; }
            total += gpuhist_dma_pool_charge(a->bytes, align, a->dma);
        }
        assert(family && family <= GPUHIST_S3V_3D_FAMILY_BYTES);
        size_t submission = gpuhist_dma_pool_charge(c.bytes + c.sarea_bytes, 4, false);
        assert(gpuhist_s3v_3d_budget(c.buffers, c.bytes, c.sarea_bytes, family) == total + submission);
        printf("owner pool budget (16 x 64 KiB buffers, module record %zu bytes): %zu bytes, %zu of them in flight\n",
               family, total + submission, submission);
    }
    assert(device.maps[0].type == 2 && device.maps[0].flags == 0x20);
    const dri1_hw_lock *lock = device.maps[0].handle;
    assert(lock->lock == 0);
    drm_s3v_sarea_t *s = (void *)((unsigned char *)device.maps[0].handle + device.sarea_offset);
    s->dirty = m->expected_dirty;
    s->vertex_prim = m->expected_primitive;
    const uint32_t *table = device.buffers[16].address;
    for (unsigned n = 0; n < 16; ++n) assert(table[n] == (device.buffers[n].bus_address | 2u));
    assert(!dri1_dma_staging(&device, 1, 16)); /* address table never mapped */
}
static int grant(unsigned owner, int count, int *indices, int *sizes)
{
    drm_dma_t r = {.context = (int)owner + 100, .request_count = count, .request_size = 65536,
        .request_indices = indices, .request_sizes = sizes};
    int e = gpuhist_s3v_dma_command(&device, owner, 0x10001, &r);
    return e ? e : r.granted_count;
}
static int send(unsigned owner, int index, int size)
{
    drm_dma_t r = {.context = (int)owner + 100, .send_count = 1,
        .send_indices = &index, .send_sizes = &size};
    return gpuhist_s3v_dma_command(&device, owner, 0x10001, &r);
}
static void finish(struct model *m)
{
    m->hold = false;
    assert(gpuhist_s3v_dma_close(&device) == 0);
    assert(!m->live && !device.platform && !device.dev_private);
    assert(m->resource_pins == m->resource_unpins);
}
static void dispatch(void)
{
    struct model m;
    struct dri1_dma_platform p;
    start(&m, &p);
    struct dri1_dma_config c = config();
    drm_s3v_init_t i = init_record();
    assert(gpuhist_s3v_dma_open(&other, &p, &c, &i) == -EBUSY);
    int indices[16], sizes[16];
    assert(grant(9, 2, indices, sizes) == 2 && indices[0] == 0 && indices[1] == 1);
    assert(sizes[0] == 65536 && sizes[1] == 65536);
    assert(!dri1_dma_staging(&device, 8, 0));
    void *staging = dri1_dma_staging(&device, 9, 0);
    assert(staging && staging != device.buffers[0].address);
    memcpy(staging, packet, sizeof(packet));
    m.mutate = true;
    assert(send(9, 0, sizeof(packet)) == 0);
    assert(m.verifies == 1 && m.publications == 1 && m.writes == 6);
    assert(!memcmp(packet, device.buffers[0].address, sizeof(packet)));
    const unsigned offsets[] = {0x850c, 0x850c, 0x8590, 0x8594, 0x8598, 0x8594};
    const uint32_t values[] = {2, 0, device.buffers[0].bus_address | 2u, 0, 0, sizeof(packet) | 0x10000u};
    assert(!memcmp(offsets, m.offsets, sizeof(offsets)) && !memcmp(values, m.values, sizeof(values)));
    assert(gpuhist_s3v_dma_command(&device, 9, 11, NULL) == 0);
    assert(!device.dma->this_buffer && !device.buffers[0].pending);
    unsigned writes = m.writes;
    assert(gpuhist_s3v_dma_command(&device, 9, 1, NULL) == -EBUSY && m.writes == writes);
    assert(gpuhist_s3v_dma_command(&device, 8, 12, NULL) == -EACCES);
    assert(gpuhist_s3v_dma_command(&device, 9, 12, NULL) == 0);
    assert(gpuhist_s3v_dma_command(&device, 9, 1, NULL) == 0 && m.ports == 4);
    memset(device.buffers[0].staging, 0xab, 65536);
    assert(gpuhist_s3v_dma_reclaim(&device, 9) == 0);
    assert(m.revokes == 1 && m.revoke_owner == 9);
    assert(!device.buffers[0].owner && !device.buffers[1].owner);
    assert(grant(10, 2, indices, sizes) == 2 && indices[0] == 0);
    const uint32_t *fresh = dri1_dma_staging(&device, 10, 0);
    for (unsigned n = 0; n < 65536 / 4; ++n) assert(!fresh[n]);
    finish(&m);
    puts("Original ViRGE DMA: physical table, six ordered dispatch writes, actual upstream colour packet, immutable command/SAREA copies, CPU lock and reset PASS");
}

static struct gpuhist_s3v_submission client_record(struct model *m)
{
    struct gpuhist_s3v_submission r;
    memset(&r, 0xa5, sizeof(r)); /* Nonzero input padding must be discarded. */
    r.context = 109;
    r.index = 0;
    r.bytes = sizeof(packet);
    r.dirty = m->expected_dirty;
    r.vertex_prim = m->expected_primitive;
    drm_s3v_sarea_t *s = &m->expected_sarea;
    memset(s, 0, sizeof(*s));
    s->dirty = r.dirty;
    s->vertex_prim = r.vertex_prim;
    s->nbox = r.sarea.nbox = 8;
    for (unsigned i = 0; i < 8; ++i) {
        r.sarea.boxes[i] = (drm_clip_rect_t){i, i + 1, i + 2, i + 3};
        s->boxes[i] = r.sarea.boxes[i];
    }
    for (unsigned i = 0; i <= 64; ++i) {
        s->texList[i].next = r.sarea.texList[i].next = (i + 1) % 65;
        s->texList[i].prev = r.sarea.texList[i].prev = (i + 64) % 65;
        s->texList[i].in_use = r.sarea.texList[i].in_use = i & 1;
        s->texList[i].age = r.sarea.texList[i].age = -(int)i;
    }
    s->texAge = r.sarea.texAge = -123;
    s->last_enqueue = r.sarea.last_enqueue = 0x12345678;
    s->last_dispatch = r.sarea.last_dispatch = -32768;
    s->last_quiescent = r.sarea.last_quiescent = 0x456789ab;
    s->ctxOwner = r.sarea.ctxOwner = -1; /* Never the authenticated file/context. */
    m->check_sarea = true;
    return r;
}

static void copied_client_submission(void)
{
    struct model m;
    struct dri1_dma_platform p;
    start(&m, &p);
    int index, bytes;
    assert(grant(9, 1, &index, &bytes) == 1);
    memcpy(device.buffers[0].staging, packet, sizeof(packet));
    struct gpuhist_s3v_submission r = client_record(&m);
    unsigned char *shared = (unsigned char *)device.maps[0].handle + device.sarea_offset;
    memset(shared, 0xab, sizeof(drm_s3v_sarea_t));
    m.mutate_request = &r;
    unsigned copies = m.copies, outputs = m.outputs;
    assert(!gpuhist_s3v_dma_submit(&device, 9, &r));
    assert(m.copies == copies + 1); /* Only the outer CLIENT snapshot is user-copy. */
    assert(m.outputs == outputs); /* Successful hardware submit has no client output. */
    assert(m.verifies == 1 && m.publications == 1 && m.writes == 6);
    assert(!memcmp(device.buffers[0].address, packet, sizeof(packet)));
    assert(r.context == -1 && r.index == UINT32_MAX); /* Changed after the ONE read. */
    for (unsigned i = 0; i < sizeof(drm_s3v_sarea_t); ++i) assert(shared[i] == 0xab);
    finish(&m);

    start(&m, &p);
    assert(grant(9, 1, &index, &bytes) == 1);
    memcpy(device.buffers[0].staging, packet, sizeof(packet));
    r = client_record(&m);
    m.mutate = true; /* Verifier changes both shared SAREA and client staging. */
    assert(!gpuhist_s3v_dma_submit(&device, 9, &r));
    assert(!memcmp(device.buffers[0].address, packet, sizeof(packet)) && m.writes == 6);
    finish(&m);

    start(&m, &p);
    assert(grant(9, 1, &index, &bytes) == 1);
    memcpy(device.buffers[0].staging, packet, sizeof(packet));
    r = client_record(&m);
    assert(gpuhist_s3v_dma_submit(NULL, 9, &r) == -EINVAL);
    assert(gpuhist_s3v_dma_submit(&other, 9, &r) == -EINVAL);
    assert(gpuhist_s3v_dma_submit(&device, 0, &r) == -EINVAL);
    assert(gpuhist_s3v_dma_submit(&device, 9, NULL) == -EFAULT);
    assert(gpuhist_s3v_dma_submit(&device, 8, &r) == -EACCES);
    for (unsigned kind = 0; kind < 10; ++kind) {
        struct gpuhist_s3v_submission bad = r;
        switch (kind) {
        case 0: bad.context = -1; break;
        case 1: bad.context = 9; break; /* File owner is not the HW context. */
        case 2: bad.index = 16; break; /* Kernel-only physical table. */
        case 3: bad.index = UINT32_MAX; break;
        case 4: bad.index = 1; break; /* Ungranted buffer. */
        case 5: bad.bytes = 0; break;
        case 6: bad.bytes = 3; break;
        case 7: bad.bytes = 65537; break;
        case 8: bad.dirty ^= 1; m.check_sarea = false; break;
        case 9: bad.vertex_prim = -1; m.check_sarea = false; break;
        }
        assert(gpuhist_s3v_dma_submit(&device, 9, &bad) == (kind == 1 ? -EACCES : -EINVAL));
        assert(!m.writes && !m.publications && !device.buffers[0].pending);
    }
    m.check_sarea = true;
    for (unsigned fault = 1; fault <= 1; ++fault) {
        m.copy_fault = m.copies + fault;
        assert(gpuhist_s3v_dma_submit(&device, 9, &r) == -EFAULT);
        assert(!m.writes && !m.publications);
    }
    m.copy_fault = 0;
    m.fail_at = m.attempts + 1;
    assert(gpuhist_s3v_dma_submit(&device, 9, &r) == -ENOMEM && !m.writes);
    m.fail_at = 0;
    unsigned attempts = m.attempts;
    assert(dri1_dma_prepare_sarea(&device, 0, sizeof(packet), NULL, 616) == -EINVAL);
    assert(dri1_dma_prepare_sarea(&device, 0, sizeof(packet), &m.expected_sarea, 608) == -EINVAL);
    assert(m.attempts == attempts);
    assert(!gpuhist_s3v_dma_submit(&device, 9, &r));
    assert(gpuhist_s3v_dma_submit(&device, 9, &r) == -EINVAL); /* Pending DMA is immutable. */
    finish(&m);

    for (unsigned kind = 0; kind < 5; ++kind) {
        start(&m, &p);
        assert(grant(9, 1, &index, &bytes) == 1);
        memcpy(device.buffers[0].staging, packet, sizeof(packet));
        r = client_record(&m);
        if (kind == 0) m.context_error = 1;
        if (kind == 1) m.revoke_copy = true;
        if (kind == 2) m.revoke_verify = true;
        if (kind == 3) m.revoke_publish = true;
        if (kind == 4) m.publish_error = 1;
        assert(gpuhist_s3v_dma_submit(&device, 9, &r) == (kind == 4 ? -EIO : -EACCES));
        assert(!m.writes);
        assert(m.publications == (kind >= 3 ? 1u : 0u));
        finish(&m);
    }
    puts("ViRGE serialized client submission: exact 608-to-616 conversion, every field/sentinel/padding, single record read, immutable paired snapshots, hostile input/copy/OOM/generation/publication refusal and original dispatch PASS");
}
static int shared_auth(void *ctx, uint32_t magic) { (void)ctx; (void)magic; return -EACCES; }
static int shared_revoke(void *ctx) { return revoke(ctx, 0); }
static int shared_reclaim(void *ctx, unsigned owner) { (void)ctx; return gpuhist_s3v_dma_reclaim(&device, owner); }
static struct gpuhist_s3v_shared_submission shared_start(struct model *m, struct dri1_dma_platform *p)
{
    start(m, p);
    struct dri1_server_config c = {.generation=7, .owner=1, .framebuffer=0x1000000,
        .framebuffer_bytes=4096, .driver="s3v", .busid="PCI:0:1:0", .ctx=m,
        .auth=shared_auth, .revoke=shared_revoke, .reclaim=shared_reclaim};
    assert(!dri1_server_bind(&server, &device, &c));
    assert(dri1_server_open(&server, "s3v", NULL) > 0);
    assert(!dri1_server_busid(&server, c.busid));
    uint32_t context_id=0;
    assert(!dri1_server_context_create(&server, 9, &context_id));
    int index=-1, bytes=0;
    drm_dma_t grant = {.request_count=1, .request_size=65536,
        .request_indices=&index, .request_sizes=&bytes};
    assert(!dri1_dma_begin(&device, 9) && !dri1_dma_grant(&device, &grant));
    assert(grant.granted_count == 1 && index == 0);
    assert(!dri1_server_lock(&server, context_id, 0));
    memcpy(device.buffers[0].staging, packet, sizeof(packet));
    struct gpuhist_s3v_submission r = client_record(m);
    unsigned char *shared = (unsigned char *)device.maps[0].handle + device.sarea_offset;
    memset(shared, 0xcd, device.sarea_bytes);
    memcpy(shared, &r.sarea, sizeof(r.sarea)); /* the NATIVE original layout */
    return (struct gpuhist_s3v_shared_submission){.context=(int)context_id,
        .index=0, .bytes=sizeof(packet), .dirty=r.dirty, .vertex_prim=r.vertex_prim};
}
static void shared_finish(struct model *m, unsigned context_id)
{
    m->hold = false;
    m->idle_fault_at = 0;
    m->revoke_error = 0;
    assert(!device.submitting && !device.submission_context);
    assert(!dri1_server_preclose(&server));
    assert(!dri1_server_context_destroy(&server, context_id));
    assert(!dri1_server_close(&server));
    assert(!dri1_server_unbind(&server) && !device.context_locked);
    finish(m);
}
static void shared_sarea_submission(void)
{
    struct model m;
    struct dri1_dma_platform p;
    for (unsigned mutate=0; mutate<2; ++mutate) {
        struct gpuhist_s3v_shared_submission r = shared_start(&m, &p);
        unsigned char before[DRI1_DMA_MAX_SAREA];
        memcpy(before, device.maps[0].handle, sizeof(before));
        m.mutate = mutate;
        m.probe_scope = true;
        ((dri1_hw_lock *)device.maps[0].handle)->lock |= 0x40000000u;
        uint32_t lock_word = ((dri1_hw_lock *)device.maps[0].handle)->lock;
        memcpy(before, &lock_word, sizeof(lock_word));
        assert(!gpuhist_s3v_dma_submit_shared(&device, 9, &r));
        assert(!device.submitting && !device.submission_context);
        assert(m.copies == 1 && m.verifies == 1 && m.publications == 1 && m.writes == 6);
        assert(!memcmp(device.buffers[0].address, packet, sizeof(packet)));
        if (!mutate) assert(!memcmp(before, device.maps[0].handle, sizeof(before)));
        assert(!dri1_server_unlock(&server, (unsigned)r.context));
        shared_finish(&m, (unsigned)r.context);
    }
    for (unsigned kind=0; kind<8; ++kind) {
        struct gpuhist_s3v_shared_submission r = shared_start(&m, &p);
        unsigned id=(unsigned)r.context;
        uint32_t *word = &((dri1_hw_lock *)device.maps[0].handle)->lock;
        switch (kind) {
        case 0: assert(!dri1_server_unlock(&server, id)); break;
        case 1: *word = id; break;
        case 2: *word = 0x80000000u | (id+1); break;
        case 3: server.locked=0; break;
        case 4: server.current=0; break;
        case 5: m.copy_fault=1; break;
        case 6: m.fail_at=m.attempts+1; break;
        case 7: r.index=device.buffer_count; break;
        }
        assert(gpuhist_s3v_dma_submit_shared(&device, 9, &r) < 0);
        assert(!m.verifies && !m.publications && !m.writes && !device.buffers[0].pending);
        assert(!device.submitting && !device.submission_context);
        shared_finish(&m, id);
    }
    for (unsigned kind=0; kind<9; ++kind) {
        struct gpuhist_s3v_shared_submission r = shared_start(&m, &p);
        unsigned retained=m.live;
        if (kind == 0) m.lose_lock_verify=true;
        else if (kind == 1) m.lose_lock_publish=true;
        else if (kind == 2) m.lose_lock_read=1;
        else m.lose_lock_write=kind-2;
        assert(gpuhist_s3v_dma_submit_shared(&device, 9, &r) == -EACCES);
        assert(!device.submitting && !device.submission_context && m.live == retained);
        assert(m.writes == (kind < 3 ? 0 : kind-2));
        if (m.writes) {
            assert(device.quarantined && device.buffers[0].pending);
            assert(device.dma->this_buffer == &device.buffers[0]);
            m.hold=true;
            assert(dri1_server_preclose(&server) == -EBUSY && m.live == retained);
            assert(device.buffers[0].pending && device.dma->this_buffer == &device.buffers[0]);
        }
        shared_finish(&m, (unsigned)r.context);
    }
    struct gpuhist_s3v_shared_submission r = shared_start(&m, &p);
    int index=0, bytes=sizeof(packet);
    drm_dma_t raw = {.context=r.context, .send_count=1, .send_indices=&index, .send_sizes=&bytes};
    assert(gpuhist_s3v_dma_command(&device, 9, 0x10001, &raw) == -EACCES);
    assert(!m.verifies && !m.publications && !m.writes);
    shared_finish(&m, (unsigned)r.context);
    assert(gpuhist_s3v_dma_submit_shared(NULL, 9, &r) == -EINVAL);
    puts("ViRGE native shared SAREA: original 608-byte mapping retained, all fields converted to immutable 616-byte verifier copy, kernel lock/CONT/reentry/lock-loss and raw-layout bypass refusal PASS");
}
static void refusals(void)
{
    struct model m;
    struct dri1_dma_platform p;
    start(&m, &p);
    int indices[16], sizes[16];
    device.owner = 0;
    drm_dma_t unowned = {.request_count = 1, .request_size = 65536,
        .request_indices = indices, .request_sizes = sizes};
    assert(dri1_dma_grant(&device, &unowned) == -EINVAL);
    assert(dri1_dma_prepare(&device, 0, sizeof(packet)) == -EINVAL);
    assert(grant(9, 16, indices, sizes) == 16);
    assert(grant(10, 1, indices, sizes) == 0); /* no uninitialised grant read */
    memcpy(device.buffers[0].staging, packet, sizeof(packet));
    assert(send(8, 0, sizeof(packet)) == -EINVAL);
    for (int index = -2; index <= 18; ++index) if (index < 0 || index >= 16)
        assert(send(9, index, sizeof(packet)) == -EINVAL);
    const int bad_sizes[] = {-1, 0, 1, 3, 65537, 0x7fffffff};
    for (unsigned j = 0; j < sizeof(bad_sizes) / sizeof(*bad_sizes); ++j)
        assert(send(9, 0, bad_sizes[j]) == -EINVAL);
    drm_dma_t r = {.context = 9, .send_count = 2, .granted_count = -99};
    assert(gpuhist_s3v_dma_command(&device, 9, 0x10001, &r) == -EINVAL && r.granted_count == -99);
    r.send_count = 0; r.flags = 4;
    assert(gpuhist_s3v_dma_command(&device, 9, 0x10001, &r) == -EINVAL);
    r.flags = 0; r.context = 9; /* A process/file ID is not the HW context. */
    assert(gpuhist_s3v_dma_command(&device, 9, 0x10001, &r) == -EACCES);
    r.context = 109;
    assert(gpuhist_s3v_dma_command(&device, 9, 0x10001, &r) == 0);
    ((uint32_t *)device.buffers[0].staging)[0] ^= 1;
    assert(send(9, 0, sizeof(packet)) == -EINVAL && !m.writes);
    memcpy(device.buffers[0].staging, packet, sizeof(packet));
    drm_s3v_sarea_t *s = (void *)((unsigned char *)device.maps[0].handle + device.sarea_offset);
    s->dirty = 0xffffffff;
    assert(send(9, 0, sizeof(packet)) == -EINVAL && !m.writes);
    s->dirty = 4; s->vertex_prim = -1;
    assert(send(9, 0, sizeof(packet)) == -EINVAL && !m.writes);
    s->vertex_prim = 7;
    for (unsigned fault = 1; fault <= 3; ++fault) {
        m.copy_fault = m.copies + fault;
        assert(send(9, 0, sizeof(packet)) == -EFAULT && !m.writes);
    }
    m.copy_fault = 0;
    m.fail_at = m.attempts + 1;
    assert(send(9, 0, sizeof(packet)) == -ENOMEM && !m.writes);
    m.fail_at = 0;
    assert(send(9, 0, sizeof(packet)) == 0);
    finish(&m);
    for (unsigned fault = 1; fault <= 3; ++fault) {
        start(&m, &p);
        m.output_fault = fault;
        assert(grant(9, 2, indices, sizes) == -EFAULT);
        assert(m.revokes == 1 && m.revoke_owner == 9);
        assert(!device.buffers[0].owner && !device.buffers[1].owner);
        m.output_fault = 0;
        assert(grant(10, 2, indices, sizes) == 2);
        finish(&m);
    }
    puts("Original ViRGE DMA: hostile indices/counts/sizes/context/flags, corrupt commands/client state, five copy faults, snapshot OOM and three grant-output rollbacks PASS");
}
static void faults(void)
{
    struct model m;
    struct dri1_dma_platform p;
    for (unsigned kind = 0; kind < 6; ++kind) {
        start(&m, &p);
        int index, size;
        assert(grant(9, 1, &index, &size) == 1);
        memcpy(device.buffers[0].staging, packet, sizeof(packet));
        if (kind == 0) m.revoke_verify = true;
        if (kind == 1 || kind == 2) { m.no_fifo = true; m.frozen = kind == 2; }
        if (kind == 3) m.read_fault = true;
        if (kind == 4) m.write_fault = true;
        if (kind == 5) m.hold = true;
        int e = send(9, 0, sizeof(packet));
        if (kind == 5) {
            assert(!e && device.buffers[0].pending);
            e = gpuhist_s3v_dma_command(&device, 9, 11, NULL);
        }
        assert(e < 0 && m.delays <= DRI1_DMA_MAX_POLLS);
        if (kind < 4) assert(!m.writes);
        if (kind == 4) assert(m.writes == 1); /* stop after failed first write */
        unsigned writes = m.writes, allocations = m.live;
        assert(gpuhist_s3v_dma_command(&device, 9, 2, NULL) < 0 && m.writes == writes);
        m.hold = true;
        assert(gpuhist_s3v_dma_close(&device) == -EBUSY);
        assert(m.live == allocations && device.quarantined && device.dev_private);
        assert(gpuhist_s3v_dma_command(&device, 9, 2, NULL) < 0);
        finish(&m); /* idle proof, even after generation revocation */
    }
    puts("Original ViRGE DMA: post-verifier revoke, timed/stalled-clock FIFO, read/write faults and busy deferred completion; quarantine retains all storage until idle PASS");
}
static void allocations(void)
{
    struct model m;
    struct dri1_dma_platform p;
    for (unsigned fault = 1; fault <= 35; ++fault) {
        m = (struct model){.alive = true, .next_bus = 0x1000000, .fail_at = fault};
        p = platform(&m);
        struct dri1_dma_config c = config();
        drm_s3v_init_t i = init_record();
        assert(gpuhist_s3v_dma_open(&device, &p, &c, &i) == -ENOMEM);
        assert(!m.live && !m.writes && !device.platform && !device.dev_private);
    }
    m = (struct model){.alive = true, .next_bus = 0x1000000}; p = platform(&m);
    struct dri1_dma_config c = config();
    drm_s3v_init_t i = init_record();
    p.verify = NULL;
    assert(gpuhist_s3v_dma_open(&device, &p, &c, &i) == -EINVAL && !m.attempts);
    p.verify = verify; p.publish = NULL;
    assert(gpuhist_s3v_dma_open(&device, &p, &c, &i) == -EINVAL && !m.attempts);
    p.publish = publish; p.revoke = NULL;
    assert(gpuhist_s3v_dma_open(&device, &p, &c, &i) == -EINVAL && !m.attempts);
    p.revoke = revoke;
    p.verify = verify; c.sarea_offset = 8190;
    assert(gpuhist_s3v_dma_open(&device, &p, &c, &i) == -EINVAL && !m.attempts);
    c = config(); i.mmio_offset++;
    assert(gpuhist_s3v_dma_open(&device, &p, &c, &i) == -EINVAL && !m.live && !m.writes);
    puts("Shared DRI1 DMA: all 35 constructor allocation failures, mandatory verifier/publication/revoke and SAREA/MMIO admission cleanup PASS");
}
static void publication_and_lifetime(void)
{
    struct model m;
    struct dri1_dma_platform p;
    int indices[16], sizes[16];
    for (unsigned kind = 0; kind < 3; ++kind) {
        start(&m, &p);
        assert(grant(9, 1, indices, sizes) == 1);
        memcpy(device.buffers[0].staging, packet, sizeof(packet));
        m.publish_error = kind == 0 ? -EIO : kind == 1 ? 7 : 0;
        m.revoke_publish = kind == 2;
        assert(send(9, 0, sizeof(packet)) == (kind == 2 ? -EACCES : -EIO));
        assert(m.publications == 1 && m.verifies == 1 && !m.writes && m.live == 35);
        assert(device.buffers[0].owner == 9 && device.dev_private);
        assert(!device.buffers[0].pending && !device.dma->this_buffer);
        assert(send(9, 0, sizeof(packet)) < 0 && m.publications == 1);
        finish(&m);
    }
    for (unsigned kind = 0; kind < 3; ++kind) {
        start(&m, &p);
        assert(grant(9, 1, indices, sizes) == 1);
        memcpy(device.buffers[0].staging, packet, sizeof(packet));
        assert(!send(9, 0, sizeof(packet)));
        assert(device.buffers[0].pending && device.dma->this_buffer == &device.buffers[0]);
        m.hold = kind == 0;
        m.revoke_error = kind == 1 ? -EIO : kind == 2 ? 7 : 0;
        assert(gpuhist_s3v_dma_reclaim(&device, 9) == (kind == 0 ? -EBUSY : -EIO));
        assert(m.revokes == (kind == 0 ? 0u : 1u)); /* idle MUST precede revoke */
        assert(m.live == 35 && device.dev_private && device.quarantined);
        assert(device.buffers[0].pending && device.dma->this_buffer == &device.buffers[0]);
        assert(device.buffers[0].owner == 9);
        assert(device.buffers[0].resource_pin && m.resource_pins == 1 && !m.resource_unpins);
        assert(!memcmp(device.buffers[0].staging, packet, sizeof(packet)));
        assert(!memcmp(device.buffers[0].address, packet, sizeof(packet)));
        assert(grant(10, 1, indices, sizes) < 0);
        m.hold = false; m.revoke_error = 0; m.alive = false;
        assert(!gpuhist_s3v_dma_reclaim(&device, 9)); /* cleanup authority after revoke */
        assert(!device.buffers[0].owner && !device.buffers[0].pending && !device.dma->this_buffer);
        assert(!device.buffers[0].resource_pin && m.resource_unpins == 1);
        for (unsigned j = 0; j < device.buffer_bytes / 4; ++j) {
            assert(!((uint32_t *)device.buffers[0].staging)[j]);
            assert(!((uint32_t *)device.buffers[0].address)[j]);
        }
        finish(&m);
    }
    for (unsigned fault = 1; fault <= 3; ++fault) {
        start(&m, &p);
        m.output_fault = fault; m.revoke_error = -EIO;
        assert(grant(9, 2, indices, sizes) == -EIO);
        assert(m.revokes == 1 && m.revoke_owner == 9 && device.quarantined);
        assert(device.buffers[0].owner == 9 && device.buffers[1].owner == 9);
        assert(m.live == 35 && !m.writes && grant(10, 1, indices, sizes) < 0);
        m.revoke_error = 0; m.alive = false;
        assert(!gpuhist_s3v_dma_reclaim(&device, 9));
        assert(!device.buffers[0].owner && !device.buffers[1].owner);
        finish(&m);
    }
    start(&m, &p);
    assert(grant(9, 1, indices, sizes) == 1);
    void *private_state = device.dev_private;
    m.revoke_error = -EIO;
    assert(gpuhist_s3v_dma_close(&device) == -EIO);
    assert(m.idles == 1 && m.revokes == 1 && m.revoke_owner == 0);
    assert(device.closing && !device.drained && device.quarantined && m.live == 35);
    assert(device.dev_private == private_state && device.buffers[0].owner == 9);
    assert(grant(10, 1, indices, sizes) < 0);
    m.revoke_error = 0; m.hold = true;
    assert(gpuhist_s3v_dma_close(&device) == -EBUSY && m.revokes == 1);
    assert(device.dev_private == private_state && m.live == 35);
    m.hold = false; m.alive = false;
    /* A second idle call after destroying private_state would fail. There
     * is exactly one stable drain while admission remains closed. */
    m.idle_fault_at = m.idles + 2;
    unsigned before = m.idles;
    finish(&m);
    assert(m.idles == before + 1 && m.revokes == 2);
    start(&m, &p);
    /* Also cover direct core close: it must not poison a live family when
     * refusing dev_private, or destroy it before a successful drain. */
    assert(dri1_dma_close(&device) == -EBUSY && !device.closing && !m.idles && !m.revokes);
    assert(!dri1_dma_quiesce(&device) && device.closing && device.drained);
    assert(dri1_dma_begin(&device, 9) == -EACCES);
    assert(!dri1_dma_staging(&device, 9, 0) && !dri1_dma_sarea(&device));
    before = m.idles;
    m.idle_fault_at = before + 1; /* stable proof is not repeated */
    finish(&m);
    assert(m.idles == before && m.revokes == 1);
    for (unsigned kind = 0; kind < 2; ++kind) {
        m = (struct model){.alive = true, .next_bus = 0x1000000, .revoke_error = -EIO,
            .fail_at = kind ? 35 : 0};
        p = platform(&m);
        struct dri1_dma_config c = config();
        drm_s3v_init_t i = init_record();
        if (!kind) ++i.mmio_offset;
        assert(gpuhist_s3v_dma_open(&device, &p, &c, &i) == (kind ? -ENOMEM : -EINVAL));
        assert(m.live == 34 && !device.dev_private && device.closing && device.platform);
        assert(gpuhist_s3v_dma_open(&other, &p, &c, &i) == -EBUSY);
        m.revoke_error = 0; m.alive = false;
        finish(&m); /* Rejected INIT must retain a reachable family close. */
    }
    puts("Shared DMA publication/lifetime: exact verified extent before writes, callback failure/revoke, idle-before-alias-revoke, retained reclaim/grant/close, post-generation cleanup and single stable final drain PASS");
}
static void reserved_cursor_submission(void)
{
    struct model m;
    struct dri1_dma_platform p;
    start(&m,&p);
    int index, size;
    assert(grant(9,1,&index,&size) == 1 && index == 0);
    memcpy(device.buffers[0].staging,packet,sizeof(packet));
    m.cursor_overlap=true;
    assert(send(9,0,sizeof(packet)) == -EINVAL);
    /* fx-gpuhist round 23 (lead decision 4): the refused stream's pin is let go after an idle proof and the device is not
     * quarantined (Linux DRM fails that ioctl with -EINVAL and keeps the device). The retention rule is checked on the
     * next, valid stream of the same file. */
    assert(m.verifies == 1 && !m.writes && !m.publications &&
        m.resource_pins == 1 && m.resource_unpins == 1 && !device.buffers[0].resource_pin &&
        !device.quarantined && !device.error);
    m.cursor_overlap=false;
    memcpy(device.buffers[0].staging,packet,sizeof(packet));
    assert(send(9,0,sizeof(packet)) == 0 && m.publications == 1 && !device.quarantined);
    assert(m.resource_pins == 2 && m.resource_unpins == 1 && device.buffers[0].resource_pin);
    /* Verification and publication keep the retained token and never bypass
     * revocation. Cleanup still needs that SAME backing after owner loss. */
    m.alive=false; m.revoke_error=-EBUSY;
    assert(gpuhist_s3v_dma_close(&device) == -EBUSY);
    assert(m.resource_unpins == 1 &&
        device.buffers[0].resource_pin && device.dev_private);
    m.revoke_error=0;
    finish(&m);
    puts("ViRGE cursor-overlap submission: no publication/MMIO, refused stream releases its pin without quarantine, retained pin through failed revoke and generation-loss cleanup PASS");
}
static void state_verifier(void)
{
    struct gpuhist_s3v_binding b = target(9, 7), saved = b;
    uint32_t copy[64];
    assert(!gpuhist_s3v_verify_stream(&b, packet, 31));
    assert(gpuhist_s3v_verify_stream(&b, packet + 13, 18) == -EINVAL);
    assert(gpuhist_s3v_verify_stream(NULL, packet, 31) == -EINVAL);
    assert(gpuhist_s3v_verify_stream(&b, NULL, 31) == -EINVAL);
    assert(gpuhist_s3v_verify_stream(&b, packet, 16385) == -EINVAL);
    /* round 28: the 13-word prefix is a whole state block with no primitive (upstream's state block before a triangle the
     * setup dropped), admitted and drawing nothing; every other prefix (a partial state block or a partial triangle) is
     * refused */
    for (unsigned i = 0; i < 31; ++i)
        assert(gpuhist_s3v_verify_stream(&b, packet, i) == (i == 13 ? 0 : -EINVAL));
    for (unsigned i = 0; i < 13; ++i) for (unsigned bit = 0; bit < 32; ++bit) {
        memcpy(copy, packet, sizeof(packet)); copy[i] ^= 1u << bit;
        /* round 19: header bit 24 turns 0xb4d4 into 0xb0d4, the 3D-line alias of the very same twelve state
         * registers (DB019-B Table 19-1); with the colour-only triangle command it is the same stream */
        assert(gpuhist_s3v_verify_stream(&b, copy, 31) == (i == 0 && bit == 24 ? 0 : -EINVAL));
    }
    memcpy(copy, packet, sizeof(packet));
    copy[31] = (0xb500u << 14) | 1; copy[32] = packet[12];
    memcpy(copy + 33, packet + 13, 18 * 4);
    assert(!gpuhist_s3v_verify_stream(&b, copy, 51));
    copy[32] ^= 0x00800000; /* Z update cannot escape the colour grammar. */
    assert(gpuhist_s3v_verify_stream(&b, copy, 51) == -EINVAL);
    copy[32] = packet[12]; copy[50] |= 0x08000000; /* hostile suffix */
    assert(gpuhist_s3v_verify_stream(&b, copy, 51) == -EINVAL);
#define BAD(field, val) do { b = saved; b.field = (val); \
    assert(gpuhist_s3v_verify_stream(&b, packet, 31) == -EINVAL); } while (0)
    BAD(owner, 0); BAD(owner, 8); BAD(generation, 0); BAD(generation, 8);
    BAD(surface_owner, 8); BAD(surface_generation, 8); BAD(device, 0x8a01);
    BAD(cpp, 4); BAD(pitch, 0); BAD(pitch, 63); BAD(pitch, UINT32_MAX);
    BAD(offset, 1); BAD(offset, 0x400000); BAD(bytes, 2047); BAD(bytes, UINT32_MAX);
    BAD(framebuffer_bytes, 2047); BAD(framebuffer_bytes, UINT32_MAX);
    BAD(width, 0); BAD(width, 1025); BAD(height, 0); BAD(height, 1025);
    BAD(x1, 32); BAD(y1, 32); BAD(x2, 33); BAD(y2, 33);
#undef BAD
    /* Exact retained colour extent before the hardware cursor, including
     * nonzero destinations. The state packet must match that destination. */
    b=saved; b.framebuffer_bytes=b.bytes+1024;
    assert(!gpuhist_s3v_verify_stream(&b,packet,31));
    --b.framebuffer_bytes;
    assert(gpuhist_s3v_verify_stream(&b,packet,31) == -EINVAL);
    b=saved; b.offset=b.framebuffer_bytes-1024-b.bytes;
    memcpy(copy,packet,sizeof(packet)); copy[2]=b.offset;
    assert(!gpuhist_s3v_verify_stream(&b,copy,31));
    ++b.bytes; /* even one byte of a pinned descriptor may not own the cursor */
    assert(gpuhist_s3v_verify_stream(&b,copy,31) == -EINVAL);
    --b.bytes; b.offset+=8; copy[2]=b.offset;
    assert(gpuhist_s3v_verify_stream(&b,copy,31) == -EINVAL);
    b=saved; b.framebuffer_bytes=1024;
    assert(gpuhist_s3v_verify_stream(&b,packet,31) == -EINVAL);
    b.framebuffer_bytes=0;
    assert(gpuhist_s3v_verify_stream(&b,packet,31) == -EINVAL);
    b=saved; b.offset=b.framebuffer_bytes-1024; copy[2]=b.offset;
    assert(gpuhist_s3v_verify_stream(&b,copy,31) == -EINVAL);
    puts("ViRGE complete colour-state stream: all 416 state-bit mutations, mandatory state, owner/surface/extents, CMDCHANGE and hostile suffix refusal PASS");
    puts("ViRGE reserved cursor: exact allocation end, shifted destination, single-byte crossing and underflow refusal PASS");
}
int main(void)
{
    struct gpuhist_vertex v[3] = {{4,4,0xffff8040}, {28,4,0xffff8040}, {4,28,0xffff8040}};
    const uint32_t state[13] = {(0xb4d4u << 14) | 12, 0, 0, 31, 31,
        64u << 16, 64, 0, 0, 0, 0, 0, 0x83000007u};
    memcpy(packet, state, sizeof(state));
    assert(gpuhist_s3v_triangle(32, 32, v, packet + 13, 18) == 18);
    state_verifier();
    reserved_cursor_submission();
    dispatch();
    copied_client_submission();
    shared_sarea_submission();
    refusals();
    faults();
    allocations();
    publication_and_lifetime();
    return 0;
}
