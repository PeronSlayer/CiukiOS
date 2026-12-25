/* SPDX-License-Identifier: MIT
 * Actual encoder -> copied shared-core preparation -> independent decoder
 * -> modeled MMIO and pixel check. Real shared-server file/context lookup;
 * no physical owner, public transport, silicon or H1 evidence. */
#define _POSIX_C_SOURCE 200112L
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../src/kernel/drivers/video/historical/trident_submit.h"
#include "../../src/kernel/drivers/video/drm/dri1_server.h"
#include "../../sdk/mesa-historical/trident_render.h"
#include "gpuhist_trident_model.h"
#include "gpuhist_trident_i1model.h"

static drm_device_t device;
static struct dri1_server server;
static unsigned char registers[0x20000];
static struct model {
    struct gpuhist_trident_binding target;
    struct gpuhist_trident_submission request;
    struct gpuhist_trident_pair expected[128], writes[128];
    unsigned pairs, allocations, bus_next, copies, verifies, publications, idles, nwrites;
    unsigned copy_fault, alloc_fault, alloc_calls, write_fault, idle_fault, revoke_at_write;
    unsigned revoke_at_idle, copy_revoke, verify_revoke, publish_revoke;
    unsigned clock_at_write, clock_at_idle;
    unsigned lose_lock_at_write, lose_lock_at_idle;
    bool lose_lock_verify, lose_lock_publish, probe_scope;
    uint64_t clock;
    unsigned revokes, outputs;
    int publish_error, verify_error, context_error, revoke_error;
    bool alive, mutate;
    uint32_t context, other_context;
    struct gpuhist_trident_binding pinned_target;
    bool resources_pinned;
    unsigned resource_pins, resource_unpins;
    unsigned status_reads, delays, busy_at_write, busy_reads, busy_each_word;
    unsigned read_fault, delay_fault, lose_at_read, lose_lock_at_read;
    unsigned lose_at_delay, lose_lock_at_delay, clock_at_read;
    uint32_t buffer_status, observed_status;
    bool frozen_clock, rewind_at_read, reenter_read;
} m;

static int live(void *ctx, unsigned generation)
{ (void)ctx; return m.alive && generation == 7 ? 0 : -EACCES; }
static int context(void *ctx, unsigned owner, int id)
{ (void)ctx; return m.context_error ? m.context_error : dri1_server_context_owned(&server, owner, id); }
static void *allocate(void *ctx, size_t bytes, unsigned alignment, bool dma, uint32_t *bus)
{
    (void)ctx;
    if (++m.alloc_calls == m.alloc_fault) return NULL;
    void *p = NULL;
    if (alignment < sizeof(void *)) alignment = sizeof(void *);
    if (posix_memalign(&p, alignment, bytes)) return NULL;
    memset(p, 0, bytes);
    ++m.allocations;
    if (dma) { *bus = m.bus_next; m.bus_next += 65536; }
    return p;
}
static void release(void *ctx, void *p, size_t bytes, bool dma)
{ (void)ctx; (void)bytes; (void)dma; assert(p && m.allocations); --m.allocations; free(p); }
static int copy_from(void *ctx, void *out, const void *in, size_t bytes)
{
    (void)ctx;
    if (++m.copies == m.copy_fault) return -EFAULT;
    assert(in);
    memcpy(out, in, bytes);
    if (m.mutate && in == &m.request) memset(&m.request, 0xff, sizeof(m.request));
    if (m.copy_revoke == m.copies) m.alive = false;
    return 0;
}
static int copy_to(void *ctx, void *out, const void *in, size_t bytes)
{ (void)ctx; (void)out; (void)in; (void)bytes; ++m.outputs; assert(!"no client output on submit"); return -EFAULT; }
static uint64_t now(void *ctx) { (void)ctx; return m.clock; }
static int delay(void *ctx, unsigned us)
{
    (void)ctx;
    ++m.delays;
    assert(us == 1 && device.submitting && m.resources_pinned);
    if (!m.frozen_clock) m.clock += us;
    if (m.lose_at_delay == m.delays) m.alive = false;
    if (m.lose_lock_at_delay == m.delays)
        ((dri1_hw_lock *)device.maps[0].handle)->lock = 0;
    return m.delay_fault == m.delays ? -EIO : 0;
}
static int read32(void *ctx, unsigned off, uint32_t *value)
{
    (void)ctx;
    assert(m.target.device == 0x8500 || m.mutate);
    assert(off == 0x2120 && device.submitting && m.resources_pinned);
    ++m.status_reads;
    if (m.reenter_read) {
        assert(dri1_dma_close(&device) == -EBUSY);
        assert(dri1_dma_reclaim(&device, 17) == -EBUSY);
        assert(dri1_server_preclose(&server) == -EBUSY && !server.closing);
        assert(dri1_server_context_destroy(&server, m.context) == -EBUSY);
        assert(dri1_dma_submission_begin(&device, 17, (int)m.context) == -EBUSY);
    }
    *value = 0;
    if (m.busy_at_write == m.nwrites + 1u && m.busy_reads) {
        --m.busy_reads;
        *value = m.buffer_status;
    }
    if (m.busy_each_word &&
        (m.status_reads - 1u) % (m.busy_each_word + 1u) < m.busy_each_word)
        *value = m.buffer_status;
    m.observed_status = *value;
    if (m.lose_at_read == m.status_reads) m.alive = false;
    if (m.lose_lock_at_read == m.status_reads)
        ((dri1_hw_lock *)device.maps[0].handle)->lock = 0;
    if (m.clock_at_read == m.status_reads) m.clock += DRI1_DMA_WAIT_US;
    if (m.rewind_at_read) m.clock = 0;
    return m.read_fault == m.status_reads ? -EIO : 0;
}
static int write32(void *ctx, unsigned off, uint32_t value)
{
    (void)ctx;
    assert(m.alive && m.verifies == 1 && m.publications == 1);
    assert(m.resources_pinned && device.buffers[0].resource_pin == &m.pinned_target);
    assert(device.dma->this_buffer == &device.buffers[0] && device.buffers[0].pending);
    assert(m.nwrites < m.pairs);
    if (m.pinned_target.device == 0x8500) {
        assert(m.status_reads && !(m.observed_status & 0x02800000u));
        assert(!m.busy_reads || m.busy_at_write != m.nwrites + 1u ||
               !(m.buffer_status & 0x02800000u));
    }
    const struct gpuhist_trident_pair *p = &m.expected[m.nwrites];
    assert(off == p->reg && value == p->value);
    m.writes[m.nwrites++] = (struct gpuhist_trident_pair){off, value, 32};
    if (m.clock_at_write == m.nwrites) m.clock = DRI1_DMA_WAIT_US;
    if (m.revoke_at_write == m.nwrites) m.alive = false;
    if (m.lose_lock_at_write == m.nwrites)
        ((dri1_hw_lock *)device.maps[0].handle)->lock = 0;
    return m.write_fault == m.nwrites ? -EIO : 0;
}
static int idle(void *ctx)
{
    (void)ctx;
    ++m.idles;
    if (m.clock_at_idle == m.idles) m.clock = DRI1_DMA_WAIT_US;
    if (m.revoke_at_idle == m.idles) m.alive = false;
    if (m.lose_lock_at_idle == m.idles)
        ((dri1_hw_lock *)device.maps[0].handle)->lock = 0;
    return m.idle_fault == m.idles ? -EBUSY : 0;
}
static int revoke(void *ctx, unsigned owner)
{ (void)ctx; (void)owner; ++m.revokes; return m.revoke_error; }
static int server_revoke(void *ctx) { return revoke(ctx, 0); }
static int server_reclaim(void *ctx, unsigned owner)
{
    (void)ctx;
    assert(dri1_server_owner_live(&server, owner) < 0);
    assert(dri1_dma_begin(&device, owner) < 0); /* no admission during cleanup */
    assert(!dri1_dma_staging(&device, owner, 0));
    return dri1_dma_reclaim(&device, owner);
}
static int auth(void *ctx, uint32_t magic) { (void)ctx; (void)magic; return -EACCES; }
static int verify(void *ctx, unsigned owner, unsigned generation, const uint32_t *words,
                  unsigned count, const void *sarea, unsigned bytes)
{
    (void)ctx;
    ++m.verifies;
    assert(!m.nwrites && owner == 17 && generation == 7);
    assert(words != device.buffers[0].staging && words != device.buffers[0].address);
    assert(sarea != (unsigned char *)device.maps[0].handle + device.sarea_offset && bytes == 616);
    assert(count * 4 == m.pairs * sizeof(struct gpuhist_trident_pair));
    assert(m.resources_pinned && device.buffers[0].resource_pin == &m.pinned_target);
    assert(dri1_dma_prepare(&device, 0, count * 4) == -EBUSY);
    if (m.probe_scope) {
        assert(device.submitting && device.submission_context == (int)m.context);
        assert(dri1_dma_begin(&device, 18) == -EBUSY && device.owner == 17);
        assert(dri1_dma_submission_begin(&device, 17, (int)m.context) == -EBUSY);
        assert(dri1_dma_reclaim(&device, 17) == -EBUSY);
        assert(dri1_dma_close(&device) == -EBUSY);
        assert(dri1_server_preclose(&server) == -EBUSY && !server.closing);
        assert(dri1_server_client_close(&server, 17) == -EBUSY);
        assert(dri1_server_context_destroy(&server, m.context) == -EBUSY);
        assert(dri1_server_resource_begin(&server, m.context, 0) == -EBUSY);
        assert(dri1_server_lock(&server, m.other_context, 0) == -EBUSY);
        assert(dri1_server_unlock(&server, m.context) == -EBUSY);
        assert(!dri1_server_context_locked(&server, 17, (int)m.context));
    }
    int e = gpuhist_trident_verify(&m.pinned_target, (const void *)words, m.pairs);
    if (m.mutate) {
        memset(device.buffers[0].staging, 0xff, m.pairs * sizeof(struct gpuhist_trident_pair));
        memset((unsigned char *)device.maps[0].handle + device.sarea_offset, 0xff, device.sarea_bytes);
        memset(&m.target, 0xff, sizeof(m.target));
    }
    if (m.verify_revoke) m.alive = false;
    if (m.lose_lock_verify) ((dri1_hw_lock *)device.maps[0].handle)->lock = 0;
    return m.verify_error ? m.verify_error : e;
}
static int publish(void *ctx, const void *ptr, uint32_t bus, unsigned bytes)
{
    (void)ctx;
    ++m.publications;
    assert(!m.nwrites && ptr == device.buffers[0].address && bus == device.buffers[0].bus_address);
    assert(bytes == m.pairs * sizeof(struct gpuhist_trident_pair));
    assert(!memcmp(ptr, m.expected, bytes));
    if (m.publish_revoke) m.alive = false;
    if (m.lose_lock_publish) ((dri1_hw_lock *)device.maps[0].handle)->lock = 0;
    return m.publish_error;
}
static int pin_resources(void *ctx, unsigned owner, unsigned generation, const uint32_t *words,
                         unsigned count, const void *sarea, unsigned bytes, void **pin)
{
    (void)ctx;
    assert(device.resource_callback && device.preparing && !m.resources_pinned && !*pin &&
        owner == 17 && generation == 7 && words && count && sarea && bytes == 616);
    assert(dri1_server_preclose(&server) < 0 && !server.closing);
    assert(dri1_server_context_destroy(&server, m.context) < 0);
    assert(dri1_dma_prepare(&device, 0, count * 4) == -EBUSY);
    m.pinned_target = m.target;
    m.resources_pinned = true; ++m.resource_pins;
    *pin = &m.pinned_target;
    return 0;
}
static int unpin_resources(void *ctx, void *pin)
{
    (void)ctx;
    /* a reuse of the slot (device.preparing) or, since fx-gpuhist round 23, the release of a REFUSED stream's pin
     * (also inside the preparation) comes after an idle proof; every other unpin follows the owner's revoke */
    assert(device.resource_callback && pin == &m.pinned_target && m.resources_pinned &&
           ((device.preparing && m.idles) || m.revokes));
    m.resources_pinned = false; ++m.resource_unpins;
    return 0;
}
static struct dri1_dma_platform platform = {
    .live=live, .context=context, .alloc=allocate, .free=release, .copy_from=copy_from,
    .copy_to=copy_to, .now_us=now, .delay_us=delay, .read32=read32, .write32=write32,
    .idle=idle, .verify=verify, .publish=publish, .revoke=revoke,
    .pin_resources=pin_resources, .unpin_resources=unpin_resources
};

static void start(unsigned chip)
{
    assert(!device.platform && !server.device);
    memset(&m, 0, sizeof(m));
    m.alive = true; m.bus_next = 0x100000;
    m.target = (struct gpuhist_trident_binding){.owner=17, .generation=7, .device=chip,
        .width=32, .height=32, .framebuffer_bytes=12288, .x2=32, .y2=32,
        .colour={.owner=17, .generation=7, .bytes=4096, .pitch=128, .cpp=4},
        .depth={.owner=17, .generation=7, .offset=4096, .bytes=4096, .pitch=128, .cpp=4}};
    struct dri1_dma_config c = {.generation=7, .buffers=2, .bytes=65536,
        .sarea_offset=4096, .sarea_bytes=616, .register_token=registers,
        .register_bytes=sizeof(registers), .register_handle=0x1000};
    assert(!dri1_dma_open(&device, &platform, &c));
    struct dri1_server_config s = {.generation=7, .owner=1, .framebuffer=0x1000000,
        .framebuffer_bytes=12288, .driver="trident_dri", .busid="PCI:0:1:0",
        .auth=auth, .revoke=server_revoke, .reclaim=server_reclaim};
    assert(!dri1_server_bind(&server, &device, &s));
    assert(dri1_server_open(&server, "trident_dri", NULL) > 0);
    assert(!dri1_server_busid(&server, "PCI:0:1:0"));
    assert(!dri1_server_context_create(&server, 17, &m.context));
    assert(!dri1_server_context_create(&server, 18, &m.other_context));
    int index = -1, bytes = -1;
    drm_dma_t grant = {.request_count=1, .request_size=65536,
        .request_indices=&index, .request_sizes=&bytes};
    assert(!dri1_dma_begin(&device, 17));
    assert(!dri1_dma_grant(&device, &grant) && grant.granted_count == 1 && index == 0);
    struct gpuhist_trident_target t = {.device=chip, .width=32, .height=32,
        .pitch_pixels=32, .cpp=4, .depth_offset=4096, .depth_pitch_pixels=32,
        .framebuffer_bytes=12288, .x2=32, .y2=32};
    const struct gpuhist_trident_vertex v[3] = {
        {4, 4, .25f, 0xff804040}, {28, 4, .5f, 0xff406040}, {4, 28, .75f, 0xff404080}};
    struct gpuhist_pair pairs[23];
    int n = chip == 0x8500 ? gpuhist_trident_i1_packet(&t, v, pairs, 23) :
                            gpuhist_trident_xp_packet(&t, v, pairs, 23);
    assert(n == (chip == 0x8500 ? 15 : 23));
    m.pairs = (unsigned)n;
    for (unsigned i = 0; i < m.pairs; ++i)
        m.expected[i] = (struct gpuhist_trident_pair){pairs[i].reg, pairs[i].value, pairs[i].width};
    memcpy(m.expected + m.pairs, m.expected, m.pairs * sizeof(*m.expected));
    memcpy(device.buffers[0].staging, m.expected, sizeof(m.expected));
    m.request = (struct gpuhist_trident_submission){.context=(int)m.context, .pairs=m.pairs};
    assert(!dri1_server_lock(&server, m.context, 0));
    m.idles = m.copies = 0;
}
static int submit(void)
{
    int e = gpuhist_trident_dma_submit(&device, 17, &m.target, &m.request);
    assert(!device.submitting && !device.submission_context);
    return e;
}
static void finish(void)
{
    m.idle_fault = m.revoke_at_idle = 0; m.revoke_error = 0;
    assert(!dri1_server_preclose(&server)); /* works after generation loss */
    if (m.context) assert(!dri1_server_context_destroy(&server, m.context));
    assert(!dri1_server_context_destroy(&server, m.other_context));
    assert(!dri1_server_close(&server));
    assert(!dri1_server_unbind(&server));
    assert(!dri1_dma_close(&device));
    assert(!m.allocations && !m.outputs && !m.resources_pinned && m.resource_pins == m.resource_unpins);
}
static float number(uint32_t bits) { float f; memcpy(&f, &bits, 4); return f; }
static void pixels(unsigned chip)
{
    struct gpuhist_trident_model_vertex v[3];
    for (unsigned i = 0; i < 3; ++i) {
        const struct gpuhist_trident_pair *p = m.writes + (chip == 0x8500 ? 6 + 3*i : 11 + 4*i);
        v[i] = (struct gpuhist_trident_model_vertex){
            .x=number(p[chip == 0x8500 ? 1 : 0].value),
            .y=number(p[chip == 0x8500 ? 2 : 1].value), .colour=p[chip == 0x8500 ? 0 : 3].value};
    }
    uint32_t image[32][32] = {{0}};
    assert(gpuhist_trident_raster(v, image) == 276);
    assert(image[5][5] == 0xff784244 && !image[0][0] && !image[31][31]);
}
static void success(unsigned chip)
{
    start(chip);
    m.mutate = true;
    assert(!submit());
    assert(m.copies == 1 && m.verifies == 1 && m.publications == 1 && m.idles == 2);
    assert(m.nwrites == m.pairs && !device.buffers[0].pending && !device.dma->this_buffer);
    assert(!memcmp(m.writes, m.expected, m.pairs * sizeof(*m.expected)));
    assert(m.resources_pinned && m.resource_pins == 1 && !m.resource_unpins);
    pixels(chip);
    finish();
    start(chip);
    m.pairs *= 2; m.request.pairs = m.pairs;
    assert(!submit() && m.idles == 3 && m.nwrites == m.pairs);
    finish();
}
/* i1 scene records: variable-length state+triangle records, one drain per
 * record, ordered writes, the model's pixels. The binding carries a texture
 * heap, so the framebuffer is larger than the default fixture's. */
static void scene_records(void)
{
    start(0x8500);
    m.target.framebuffer_bytes = 20480;
    m.target.depth.cpp = 4;
    m.target.texture = (struct gpuhist_trident_surface){.owner=17, .generation=7, .offset=8192, .bytes=4096};
    struct gpuhist_trident_target t = {.device=0x8500, .width=32, .height=32, .pitch_pixels=32, .cpp=4,
        .depth_offset=4096, .depth_pitch_pixels=32, .depth_cpp=4, .texture_offset=8192,
        .texture_bytes=4096, .framebuffer_bytes=20480, .x2=32, .y2=32};
    struct gpuhist_trident_scene_vertex v[3] = {
        {.x=4, .y=4, .z=.25f, .argb=0xff804040, .w=1}, {.x=28, .y=4, .z=.5f, .argb=0xff406040, .w=1},
        {.x=4, .y=28, .z=.75f, .argb=0xff404080, .w=1}};
    struct gpuhist_trident_i1_state a = {.z_test=1, .z_write=1, .z_function=TRIDENT_Z_LESS};
    struct gpuhist_trident_i1_state b = {.texture=1, .perspective=1, .tex={.log2_width=2, .log2_height=2,
        .texel_format=TRIDENT_TEXEL_8888, .wrap_u=TRIDENT_CLAMP, .wrap_v=TRIDENT_CLAMP, .base={8192}}};
    v[1].u = 4; v[2].v = 4;
    struct gpuhist_pair pairs[128];
    int n1 = gpuhist_trident_i1_scene_packet(&t, &a, v, pairs, 64);
    int n2 = gpuhist_trident_i1_scene_packet(&t, &b, v, pairs + n1, 64);
    assert(n1 == 20 && n2 == 29);
    m.pairs = (unsigned)(n1 + n2);
    for (unsigned i = 0; i < m.pairs; ++i)
        m.expected[i] = (struct gpuhist_trident_pair){pairs[i].reg, pairs[i].value, pairs[i].width};
    memset(device.buffers[0].staging, 0, 65536);
    memcpy(device.buffers[0].staging, m.expected, m.pairs * sizeof(*m.expected));
    m.request.pairs = m.pairs;
    assert(!submit());
    assert(m.nwrites == m.pairs && m.idles == 3 && !device.buffers[0].pending);
    assert(!memcmp(m.writes, m.expected, m.pairs * sizeof(*m.expected)));
    /* The writes drive the independent chip model through both records. */
    struct i1m chip = {.vram = calloc(1, 20480), .vram_bytes = 20480};
    for (unsigned i = 0; i < m.pairs; ++i) i1m_write(&chip, m.writes[i].reg, m.writes[i].value);
    assert(chip.triangles == 2 && chip.pixels > 0);
    free(chip.vram);
    finish();
    /* A hostile second record refuses the whole stream: nothing is written. */
    start(0x8500);
    m.target.framebuffer_bytes = 20480;
    m.target.texture = (struct gpuhist_trident_surface){.owner=17, .generation=7, .offset=8192, .bytes=4096};
    m.pairs = (unsigned)(n1 + n2);
    for (unsigned i = 0; i < m.pairs; ++i)
        m.expected[i] = (struct gpuhist_trident_pair){pairs[i].reg, pairs[i].value, pairs[i].width};
    m.expected[n1 + n2 - 1].reg += 4;
    memset(device.buffers[0].staging, 0, 65536);
    memcpy(device.buffers[0].staging, m.expected, m.pairs * sizeof(*m.expected));
    m.request.pairs = m.pairs;
    assert(submit() == -EINVAL && !m.nwrites);
    finish();
}
static void refusal(unsigned chip)
{
    for (unsigned kind = 0; kind < 22; ++kind) {
        start(chip);
        switch (kind) {
        case 0: m.request.context = 0; break;
        case 1: m.request.context = (int)m.other_context; break;
        case 2: m.request.context = 17; break; /* file token is not HW context */
        case 3: m.request.context = -1; break;
        case 4: m.request.index = device.buffer_count; break;
        case 5: m.request.pairs = 0; break;
        case 6: m.request.pairs = GPUHIST_TRIDENT_MAX_PAIRS + 1; break;
        case 7: m.pairs = m.request.pairs = 14; break;
        case 8: device.buffer_bytes = 4096; m.request.pairs = 4096; break;
        case 9: device.buffers[0].owner = 18; break;
        case 10: device.buffers[0].pending = 1; break;
        case 11: m.target.owner = 18; break;
        case 12: m.target.generation = 8; break;
        case 13: m.verify_error = -EOPNOTSUPP; break;
        case 14: m.context_error = 1; break;
        case 15: device.dma->this_buffer = &device.buffers[1]; break;
        case 16: device.dma->next_buffer = &device.buffers[1]; break;
        case 17: device.maps[1].size = 4096; break;
        case 18: m.target.device = 0x2100; break; /* XP4: no admitted grammar (9880 shares the i1 grammar, round 2) */
        case 19: m.target.colour.owner = 18; break;
        case 20:
            m.pairs *= 2; m.request.pairs = m.pairs;
            ((struct gpuhist_trident_pair *)device.buffers[0].staging)[m.pairs-1].reg = 0x23b0;
            break;
        case 21: m.verify_error = 1; break;
        }
        assert(submit() < 0 && !m.nwrites);
        /* Restore sizes changed solely for input-bound probes. */
        device.buffer_bytes = 65536;
        finish();
    }
}
static void reserved_resources(unsigned chip)
{
    for (unsigned depth = 0; depth < (chip == 0x9910 ? 2u : 1u); ++depth) {
        start(chip);
        /* Keep the otherwise valid command stream and touched pixels.
         * Only the retained descriptor extends into reserved storage. */
        if (chip == 0x9910 && !depth) {
            /* Put depth below colour, so extending colour crosses only
             * the cursor boundary, never another referenced surface. */
            m.target.colour.offset = 4096;
            m.target.depth.offset = 0;
            m.expected[2].value = 0x00100000u;
            m.expected[4].value = 4096;
            memcpy(device.buffers[0].staging, m.expected, sizeof(m.expected));
        }
        struct gpuhist_trident_surface *s = depth ? &m.target.depth : &m.target.colour;
        const unsigned good_bytes = s->bytes;
        s->bytes = m.target.framebuffer_bytes - 4096 - s->offset + 1;
        assert(submit() == -EINVAL && m.verifies == 1 && !m.publications && !m.nwrites);
        assert(!device.buffers[0].pending && !device.dma->this_buffer);
        /* fx-gpuhist round 23 (lead decision 4): the refused stream's pin is let go (after an idle proof) and the device is
         * NOT quarantined; the next, valid stream of the same file is served and its pin is the one the retention
         * checks below hold. */
        assert(!m.resources_pinned && m.resource_pins == 1 && m.resource_unpins == 1 && !device.quarantined &&
               !device.error && !device.buffers[0].resource_pin);
        s->bytes = good_bytes;
        m.verifies = m.publications = m.copies = 0; /* the model counts one stream */
        assert(!submit() && m.nwrites == m.pairs && !device.quarantined);
        assert(m.resources_pinned && m.resource_pins == 2 && m.resource_unpins == 1);
        m.revoke_error = -EIO;
        assert(dri1_server_preclose(&server) == -EIO);
        assert(device.platform && server.device && m.resources_pinned && m.resource_unpins == 1);
        /* Loss prevents new submissions, but cannot discard the pin or
         * keep retained cleanup from retrying without any allocations. */
        m.alive = false;
        m.alloc_fault = m.alloc_calls + 1;
        unsigned allocations = m.alloc_calls;
        finish();
        assert(m.alloc_calls == allocations && m.resource_unpins == 2);
    }
    puts("Trident reserved-tail submission: independent colour/depth bounds, no publication/MMIO, refused stream releases its pin without quarantine, failed revoke retention and allocation-free cleanup after loss PASS");
}

static void failures(unsigned chip)
{
    for (unsigned kind = 0; kind < 8; ++kind) {
        start(chip);
        unsigned allocations = m.allocations;
        switch (kind) {
        case 0: m.copy_fault = 1; break;
        case 1: m.alloc_fault = m.alloc_calls + 1; break;
        case 2: m.verify_revoke = 1; break;
        case 3: m.publish_revoke = 1; break;
        case 4: m.publish_error = 1; break;
        case 5: m.idle_fault = 1; break;
        case 6: m.revoke_at_idle = 1; break;
        case 7: m.copy_revoke = 1; break;
        }
        assert(submit() < 0 && !m.nwrites && m.allocations == allocations);
        assert(!device.buffers[0].pending && !device.dma->this_buffer);
        finish();
    }
    for (unsigned at = 1; at <= (chip == 0x8500 ? 15u : 23u); ++at) {
        for (unsigned revoked = 0; revoked < 2; ++revoked) {
            start(chip);
            if (revoked) m.revoke_at_write = at; else m.write_fault = at;
            assert(submit() < 0 && m.nwrites == at && device.quarantined);
            assert(device.buffers[0].pending && device.dma->this_buffer == &device.buffers[0]);
            unsigned allocations = m.allocations;
            assert(submit() < 0 && m.allocations == allocations && m.nwrites == at);
            m.idle_fault = m.idles + 1;
            assert(dri1_dma_reclaim(&device, 17) == -EBUSY);
            assert(m.allocations == allocations && device.buffers[0].pending);
            assert(m.resources_pinned && device.buffers[0].resource_pin == &m.pinned_target);
            m.idle_fault = 0; m.revoke_error = -EIO;
            assert(dri1_dma_reclaim(&device, 17) == -EIO);
            assert(m.allocations == allocations && device.buffers[0].pending);
            assert(m.resources_pinned && !m.resource_unpins);
            m.revoke_error = 0;
            assert(!dri1_dma_reclaim(&device, 17));
            assert(!device.buffers[0].pending && !device.dma->this_buffer && !device.buffers[0].owner);
            assert(!m.resources_pinned && m.resource_unpins == 1);
            finish();
        }
    }
    for (unsigned kind = 0; kind < 3; ++kind) {
        start(chip);
        m.pairs *= 2; m.request.pairs = m.pairs;
        if (kind < 2) m.idle_fault = kind + 2;
        else m.revoke_at_idle = 3;
        assert(submit() < 0 && device.quarantined);
        assert(device.buffers[0].pending && device.dma->this_buffer == &device.buffers[0]);
        assert(m.nwrites == (kind == 0 ? m.pairs / 2 : m.pairs));
        finish();
    }
    for (unsigned kind = 0; kind < 4; ++kind) {
        start(chip);
        if (kind == 0) m.clock_at_idle = 1;
        else if (kind == 1) m.clock_at_write = 1;
        else if (kind == 2) m.clock_at_idle = 2;
        else { m.clock = UINT64_MAX; m.clock_at_idle = 1; }
        assert(submit() == -EBUSY);
        assert(m.nwrites == (kind == 0 || kind == 3 ? 0 : kind == 1 ? 1 : m.pairs));
        assert(!!device.buffers[0].pending == !!m.nwrites);
        finish();
    }
}
static void lock_scope(unsigned chip)
{
    for (unsigned kind = 0; kind < 5; ++kind) {
        start(chip);
        uint32_t *word = &((dri1_hw_lock *)device.maps[0].handle)->lock;
        switch (kind) {
        case 0: assert(!dri1_server_unlock(&server, m.context)); break;
        case 1: *word = 0x80000000u | m.other_context; break;
        case 2: *word = m.context; break; /* context bits without HELD */
        case 3: server.locked = 0; break; /* forged SHM is not authority */
        case 4: server.current = m.other_context; break;
        }
        assert(submit() == -EACCES && !m.verifies && !m.publications && !m.nwrites);
        assert(!device.error && !device.quarantined && !device.buffers[0].pending);
        finish();
    }
    start(chip);
    m.probe_scope = true;
    ((dri1_hw_lock *)device.maps[0].handle)->lock |= 0x40000000u;
    assert(!submit()); /* real DRM contention bit preserves lock ownership */
    assert(!dri1_server_unlock(&server, m.context));
    finish();
    for (unsigned kind = 0; kind < 4; ++kind) {
        start(chip);
        if (kind == 0) m.lose_lock_verify = true;
        else if (kind == 1) m.lose_lock_publish = true;
        else m.lose_lock_at_idle = kind - 1;
        assert(submit() == -EACCES);
        assert(m.nwrites == (kind == 3 ? m.pairs : 0));
        assert(!!device.buffers[0].pending == !!m.nwrites);
        assert(!device.submitting && !device.submission_context);
        finish();
    }
    for (unsigned at = 1; at <= (chip == 0x8500 ? 15u : 23u); ++at) {
        start(chip);
        m.lose_lock_at_write = at;
        assert(submit() == -EACCES && m.nwrites == at && device.quarantined);
        assert(device.buffers[0].pending && device.dma->this_buffer == &device.buffers[0]);
        unsigned retained = m.allocations;
        m.idle_fault = m.idles + 1;
        assert(dri1_server_preclose(&server) == -EBUSY && m.allocations == retained);
        assert(device.buffers[0].pending && device.dma->this_buffer == &device.buffers[0]);
        finish();
    }
    puts("Trident lock scope: kernel/SHM/current agreement, contention, provider reentry and every post-write lock loss retained PASS");
}
static void client_files(unsigned chip)
{
    for (unsigned fault=0; fault<2; ++fault) {
        start(chip);
        int index=-1, bytes=-1;
        drm_dma_t grant={.request_count=1, .request_size=65536,
            .request_indices=&index, .request_sizes=&bytes};
        assert(!dri1_dma_begin(&device, 18) && !dri1_dma_grant(&device, &grant));
        assert(grant.granted_count == 1 && index == 1);
        memset(device.buffers[0].address, 0x17, 65536);
        memset(device.buffers[0].staging, 0x17, 65536);
        memset(device.buffers[1].address, 0x18, 65536);
        memset(device.buffers[1].staging, 0x18, 65536);
        uint32_t drawable=0;
        assert(!dri1_server_drawable_create(&server, 17, &drawable) && drawable);
        /* A retained pending buffer need not be this_buffer. A full idle
         * proof must clear this file's pending flag before its reuse. */
        device.buffers[0].pending=1;
        dri1_hw_lock *lock=device.maps[0].handle;
        lock->lock=0xc0000000u | m.context; /* held + contended */
        server.locked=server.current=m.context;
        unsigned allocations=m.allocations;
        if (fault) {
            m.idle_fault=m.idles+1;
            assert(dri1_server_client_close(&server, 17) == -EBUSY);
            assert(device.buffers[0].owner == 17 && device.buffers[0].pending);
            assert(lock->lock == (0xc0000000u | m.context) && m.allocations == allocations);
            m.idle_fault=0; m.revoke_error=-EIO;
            assert(dri1_server_client_close(&server, 17) == -EIO);
            assert(device.buffers[0].owner == 17 && device.buffers[0].pending);
            assert(lock->lock == (0xc0000000u | m.context) && m.allocations == allocations);
            m.revoke_error=0; m.alive=false; /* cleanup authority survives revocation */
        }
        assert(!dri1_server_client_close(&server, 17));
        assert(!device.buffers[0].owner && !device.buffers[0].pending && !lock->lock);
        assert(!server.locked && !server.current && m.allocations == allocations);
        for (unsigned i=0; i<65536; ++i) {
            assert(!((unsigned char *)device.buffers[0].address)[i]);
            assert(!((unsigned char *)device.buffers[0].staging)[i]);
            assert(((unsigned char *)device.buffers[1].address)[i] == 0x18);
            assert(((unsigned char *)device.buffers[1].staging)[i] == 0x18);
        }
        unsigned idles=m.idles, revokes=m.revokes;
        assert(!dri1_server_client_close(&server, 17) && m.idles == idles && m.revokes == revokes);
        if (!fault) {
            assert(dri1_dma_begin(&device, 17) == -EACCES);
            assert(dri1_server_context_owned(&server, 17, (int)m.context) == -EACCES);
            assert(!dri1_server_context_owned(&server, 18, (int)m.other_context));
            uint32_t out=0;
            assert(dri1_server_context_create(&server, 17, &out) == -EACCES && !out);
            assert(dri1_server_drawable_create(&server, 17, &out) == -EACCES && !out);
            assert(dri1_server_lock(&server, m.context, 0) == -EACCES);
            assert(!dri1_dma_begin(&device, 18));
        }
        /* DIX already proved this file idle/revoked before unlinking.
         * A later fallible engine check must not break its destructor. */
        idles=m.idles; m.idle_fault=idles+1;
        assert(!dri1_server_context_destroy(&server, m.context)); m.context=0;
        assert(!dri1_server_drawable_destroy(&server, drawable) && m.idles == idles);
        finish();
    }
}
static void file_capacity(void)
{
    start(0x8500);
    for (unsigned i=0; i<DRI1_SERVER_CONTEXTS; ++i)
        assert(!dri1_server_client_close(&server, i+1000));
    unsigned revokes=m.revokes;
    assert(dri1_server_client_close(&server, 17) == -ENOMEM);
    assert(server.closing && device.quarantined && m.revokes == revokes);
    assert(device.buffers[0].owner == 17); /* no unrecorded file reuse */
    finish(); /* global idle/revoke still closes an exhausted table */
}
static void blocked_io(void)
{
    for (unsigned closing=0; closing<2; ++closing) {
        start(0x8500);
        device.closing=closing; device.quarantined=!closing;
        assert(!device.error);
        /* A lifecycle refusal can exist before an error is latched. No
         * offset, MMIO read/write or FIFO loop may interpret it as success. */
        assert(!dri1_dma_read(&device, (uintptr_t)registers));
        assert(device.error == (closing ? -EACCES : -EIO));
        dri1_dma_write(&device, (uintptr_t)registers, 1);
        assert(dri1_dma_fifo(&device, 0, 1) == device.error && !m.nwrites);
        finish();
        start(0x8500);
        device.closing=closing; device.quarantined=!closing;
        dri1_dma_delay(&device, 1);
        assert(device.error == (closing ? -EACCES : -EIO));
        finish();
    }
}
static void cpu_buffer_flow(void)
{
    /* The model independently exposes each documented blocking condition
     * before EVERY word, including partial-vertex writes and triangle 2.
     * A write while either condition remains set is a fixture failure. */
    const uint32_t masks[] = {0x02000000u, 0x00800000u, 0x02800000u};
    for (unsigned k = 0; k < 3; ++k) {
        for (unsigned at = 1; at <= 30; ++at) {
            start(0x8500);
            m.pairs *= 2; m.request.pairs = m.pairs;
            m.busy_at_write = at; m.busy_reads = 3; m.buffer_status = masks[k];
            m.reenter_read = true;
            assert(!submit() && m.nwrites == 30 && m.status_reads == 33 && m.delays == 3);
            assert(m.idles == 3 && !device.buffers[0].pending && m.resources_pinned);
            finish();
        }
    }
    start(0x8500);
    m.busy_at_write = 7; m.busy_reads = 1; m.buffer_status = 0xfd7fffffu;
    assert(!submit() && m.status_reads == 15 && !m.delays);
    /* Setup-engine busy while receiving vertices must NOT deadlock them. */
    assert(m.nwrites == 15);
    finish();

    for (unsigned at = 1; at <= 15; ++at) {
        for (unsigned kind = 0; kind < 5; ++kind) {
            start(0x8500);
            if (kind == 0) m.read_fault = at;
            else if (kind == 1) m.lose_at_read = at;
            else if (kind == 2) m.lose_lock_at_read = at;
            else if (kind == 3) m.clock_at_read = at;
            else { m.clock = 1; m.rewind_at_read = true; }
            int expected = kind == 0 ? -EIO : kind == 1 || kind == 2 ? -EACCES : -EBUSY;
            assert(submit() == expected && m.nwrites == (kind == 4 ? 0 : at - 1));
            assert(!!device.buffers[0].pending == !!m.nwrites && m.resources_pinned);
            if (m.nwrites) assert(device.quarantined);
            unsigned retained = m.allocations;
            m.idle_fault = m.idles + 1;
            assert(dri1_dma_reclaim(&device, 17) == -EBUSY);
            assert(m.resources_pinned && m.allocations == retained && !m.resource_unpins);
            finish();
        }
    }
    for (unsigned at = 1; at <= 15; ++at) {
        for (unsigned kind = 0; kind < 3; ++kind) {
            start(0x8500);
            m.busy_at_write = at; m.busy_reads = 3; m.buffer_status = 0x02800000;
            if (kind == 0) m.delay_fault = 1;
            else if (kind == 1) m.lose_at_delay = 1;
            else m.lose_lock_at_delay = 1;
            assert(submit() == (kind ? -EACCES : -EIO) && m.nwrites == at - 1 && m.delays == 1);
            assert(!!device.buffers[0].pending == !!m.nwrites && m.resources_pinned);
            finish();
        }
    }
    for (unsigned k = 0; k < 3; ++k) {
        for (unsigned wrote = 0; wrote < 2; ++wrote) {
            start(0x8500);
            m.busy_at_write = wrote ? 7 : 1;
            m.busy_reads = UINT32_MAX; m.buffer_status = masks[k]; m.frozen_clock = true;
            assert(submit() == -EBUSY && m.nwrites == (wrote ? 6 : 0));
            assert(m.delays == DRI1_DMA_MAX_POLLS && device.polls == DRI1_DMA_MAX_POLLS + 1);
            assert(!!device.buffers[0].pending == !!wrote && m.resources_pinned);
            finish();
        }
    }
    /* Last permitted unsuccessful poll can still be followed by success. */
    start(0x8500);
    m.busy_at_write = 1; m.busy_reads = DRI1_DMA_MAX_POLLS - 1;
    m.buffer_status = 0x02000000; m.frozen_clock = true;
    assert(!submit() && m.delays == DRI1_DMA_MAX_POLLS - 1);
    finish();
    /* The budget is shared across separate words and separate primitives;
     * 25 writes consume it, the 26th cannot restart a fresh poll budget. */
    start(0x8500);
    m.pairs *= 2; m.request.pairs = m.pairs;
    m.busy_each_word = 4000; m.buffer_status = 0x02800000; m.frozen_clock = true;
    assert(submit() == -EBUSY && m.nwrites == 25 && m.idles == 2);
    assert(m.delays == DRI1_DMA_MAX_POLLS && device.polls == DRI1_DMA_MAX_POLLS + 1);
    assert(device.buffers[0].pending && device.quarantined && m.resources_pinned);
    finish();
    start(0x9910);
    assert(!submit() && !m.status_reads && !m.delays);
    finish();
    puts("Trident i1 CPU flow: every word/second triangle stalls, real core read/delay/loss/deadline/poll budget, retained pins, XP isolation PASS");
}
int main(void)
{
    for (unsigned i = 0; i < 2; ++i) {
        unsigned chip = i ? 0x9910 : 0x8500;
        success(chip); refusal(chip); failures(chip); lock_scope(chip); client_files(chip);
        reserved_resources(chip);
    }
    scene_records();
    file_capacity();
    blocked_io();
    cpu_buffer_flow();
    puts("Trident shared-core submission: actual encoder/context ownership, copied inputs, whole-stream refusal, ordered MMIO/pixels, every write failure/revoke, retained idle/revoke cleanup PASS");
    return 0;
}
