/* SPDX-License-Identifier: MIT
 * Actual shared DRI1 core; heap-backed BO/reference and hardware providers
 * are models. No family grammar, physical mappings or runtime admission. */
#define _POSIX_C_SOURCE 200112L
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../src/kernel/drivers/video/drm/dri1_dma.h"

static drm_device_t device;
static uint32_t registers[64];
struct surface { unsigned references; uint32_t pixel; };
struct pin { struct surface *surface; unsigned owner; uint32_t word, sarea; };
static struct {
    struct surface *handles[2];
    unsigned allocations, surfaces, pins, pin_calls, unpins, verifies, publications;
    unsigned idles, revokes, sequence, idle_sequence, revoke_sequence;
    unsigned unpin_fault;
    int pin_error, unpin_error, idle_error, revoke_error, verify_error, publish_error;
    bool alive, empty_pin, lose_pin, lose_verify, lose_publish, lose_idle;
    bool partial_pin, mutate, deny_alloc, cleanup;
    uintptr_t copied_words, copied_sarea;
} m;

static int live(void *ctx, unsigned generation)
{ assert(ctx == &m); return m.alive && generation == 7 ? 0 : -EACCES; }
static int context(void *ctx, unsigned owner, int id)
{ assert(ctx == &m); return (owner == 9 || owner == 10) && id == 3 ? 0 : -EACCES; }
static void *allocate(void *ctx, size_t bytes, unsigned alignment, bool dma, uint32_t *bus)
{
    assert(ctx == &m && !m.deny_alloc);
    if (alignment < sizeof(void *)) alignment = sizeof(void *);
    void *p = NULL;
    if (posix_memalign(&p, alignment, bytes)) return NULL;
    memset(p, 0, bytes);
    if (dma) *bus = 0x100000u + ++m.sequence * 65536u;
    ++m.allocations;
    return p;
}
static void release(void *ctx, void *p, size_t bytes, bool dma)
{ assert(ctx == &m && p && m.allocations); (void)bytes; (void)dma; --m.allocations; free(p); }
static int copy_from(void *ctx, void *out, const void *in, size_t bytes)
{ assert(ctx == &m); memcpy(out, in, bytes); return 0; }
static int copy_to(void *ctx, void *out, const void *in, size_t bytes)
{ return copy_from(ctx, out, in, bytes); }
static uint64_t now(void *ctx) { assert(ctx == &m); return 0; }
static int delay(void *ctx, unsigned us) { assert(ctx == &m); (void)us; return 0; }
static int read32(void *ctx, unsigned off, uint32_t *out)
{ assert(ctx == &m && off < sizeof(registers)); *out = 0; return 0; }
static int write32(void *ctx, unsigned off, uint32_t value)
{ assert(ctx == &m && off < sizeof(registers)); (void)value; return 0; }
static void reentry(void);
static int idle(void *ctx)
{
    assert(ctx == &m); ++m.idles; m.idle_sequence = ++m.sequence;
    reentry();
    if (m.lose_idle) m.alive = false;
    return m.idle_error;
}
static int revoke(void *ctx, unsigned owner)
{
    assert(ctx == &m && (owner == 0 || owner == 9 || owner == 10));
    assert(m.idle_sequence && !m.idle_error);
    reentry();
    ++m.revokes; m.revoke_sequence = ++m.sequence;
    return m.revoke_error;
}
static void put(struct surface *s)
{
    assert(s && s->references && m.surfaces);
    if (!--s->references) { --m.surfaces; free(s); }
}
static void reentry(void)
{
    assert(device.resource_callback);
    unsigned owner = device.owner, allocations = m.allocations;
    bool submitting = device.submitting;
    int context = device.submission_context;
    int error = device.error;
    drm_buf_t *pending = device.dma->this_buffer;
    assert(dri1_dma_close(&device) == -EBUSY);
    assert(dri1_dma_quiesce(&device) == -EBUSY);
    assert(dri1_dma_reclaim(&device, 9) == -EBUSY);
    assert(dri1_dma_revoke(&device, 9) == -EBUSY);
    assert(dri1_dma_idle(&device) == -EBUSY);
    assert(dri1_dma_begin(&device, 10) == -EBUSY);
    assert(dri1_dma_prepare(&device, 0, 4) == -EBUSY);
    assert(dri1_dma_submission_end(&device, 0) < 0);
    dri1_dma_complete(&device);
    assert(device.owner == owner && device.submitting == submitting &&
        device.submission_context == context && device.dma->this_buffer == pending &&
        m.allocations == allocations && device.error == error);
}
static int pin_resources(void *ctx, unsigned owner, unsigned generation,
                         const uint32_t *words, unsigned count, const void *sarea,
                         unsigned bytes, void **out)
{
    assert(ctx == &m && owner && generation == 7 && count == 1 && bytes == 4 && !*out);
    ++m.pin_calls; reentry();
    if (m.pin_error && !m.partial_pin) return m.pin_error;
    if (m.empty_pin) return 0;
    unsigned id = words[0];
    if (id > 1 || owner != id + 9 || !m.handles[id]) return -EACCES;
    struct pin *pin = malloc(sizeof(*pin)); assert(pin);
    ++m.handles[id]->references; ++m.pins;
    *pin = (struct pin){m.handles[id], owner, words[0], *(const uint32_t *)sarea};
    *out = pin;
    m.copied_words = (uintptr_t)words; m.copied_sarea = (uintptr_t)sarea;
    assert(words != device.buffers[id].staging && words != device.buffers[id].address);
    if (m.mutate) {
        memset(device.buffers[id].staging, 0xff, 4);
        memset((char *)device.maps[0].handle + device.sarea_offset, 0xff, 4);
    }
    if (m.lose_pin) m.alive = false;
    return m.pin_error;
}
static int unpin_resources(void *ctx, void *token)
{
    assert(ctx == &m && token && m.pins); reentry();
    assert(m.idle_sequence && !m.idle_error);
    if (m.cleanup) assert(m.revoke_sequence > m.idle_sequence && !m.revoke_error);
    ++m.unpins;
    if (m.unpin_error || m.unpin_fault == m.unpins) return m.unpin_error ? m.unpin_error : -EBUSY;
    struct pin *pin = token;
    assert(pin->surface->references && pin->surface->pixel == 0x1234u);
    put(pin->surface); free(pin); --m.pins;
    return 0;
}
static int verify(void *ctx, unsigned owner, unsigned generation, const uint32_t *words,
                  unsigned count, const void *sarea, unsigned bytes)
{
    assert(ctx == &m && owner >= 9 && owner <= 10 && generation == 7 && count == 1 && bytes == 4);
    struct pin *pin = device.buffers[owner - 9].resource_pin;
    assert(pin && pin->owner == owner && pin->surface->references);
    /* Verifier reentry must not replace the retained token, including
     * preparation outside a family submission scope. */
    assert(dri1_dma_prepare(&device, owner - 9, 4) == -EBUSY);
    assert(dri1_dma_reclaim(&device, owner) == -EBUSY);
    assert(dri1_dma_close(&device) == -EBUSY);
    assert(dri1_dma_revoke(&device, owner) == -EBUSY);
    assert(dri1_dma_idle(&device) == -EBUSY);
    assert(dri1_dma_begin(&device, owner) == -EBUSY);
    assert(dri1_dma_submission_end(&device, 0) < 0);
    assert(device.buffers[owner - 9].resource_pin == pin);
    assert((uintptr_t)words == m.copied_words && (uintptr_t)sarea == m.copied_sarea);
    assert(words[0] == pin->word && *(const uint32_t *)sarea == pin->sarea);
    ++m.verifies;
    if (m.lose_verify) m.alive = false;
    return m.verify_error;
}
static int publish(void *ctx, const void *data, uint32_t bus, unsigned bytes)
{
    assert(ctx == &m && bus && bytes == 4 && m.verifies);
    unsigned id = *(const uint32_t *)data;
    assert(id <= 1 && device.buffers[id].resource_pin);
    ++m.publications;
    if (m.lose_publish) m.alive = false;
    return m.publish_error;
}
static struct dri1_dma_platform platform = {
    .ctx=&m, .live=live, .context=context, .alloc=allocate, .free=release,
    .copy_from=copy_from, .copy_to=copy_to,
    .now_us=now, .delay_us=delay, .read32=read32, .write32=write32, .idle=idle,
    .revoke=revoke, .verify=verify, .publish=publish,
    .pin_resources=pin_resources, .unpin_resources=unpin_resources
};
static const struct dri1_dma_config config = {
    .generation=7, .buffers=2, .bytes=4096, .sarea_offset=64, .sarea_bytes=4,
    .register_token=registers, .register_bytes=sizeof(registers), .register_handle=4096
};
static void setup(void)
{
    assert(!device.platform && !m.pins && !m.allocations && !m.surfaces);
    memset(&m, 0, sizeof(m)); m.alive = true;
    assert(!dri1_dma_open(&device, &platform, &config));
    for (unsigned i = 0; i < 2; ++i) {
        m.handles[i] = malloc(sizeof(*m.handles[i])); assert(m.handles[i]);
        *m.handles[i] = (struct surface){1, 0x1234}; ++m.surfaces;
        assert(!dri1_dma_begin(&device, 9 + i));
        int index = -1, bytes = 0;
        drm_dma_t r = {.request_count=1, .request_size=4096,
                       .request_indices=&index, .request_sizes=&bytes};
        assert(!dri1_dma_grant(&device, &r) && index == (int)i && bytes == 4096);
    }
}
static int prepare_copy(unsigned id)
{
    *(uint32_t *)device.buffers[id].staging = id;
    *(uint32_t *)((char *)device.maps[0].handle + device.sarea_offset) = 0x4321;
    return dri1_dma_prepare(&device, id, 4);
}
static int prepare(unsigned id)
{
    int e = dri1_dma_begin(&device, 9 + id);
    return e ? e : prepare_copy(id);
}
static int submit(unsigned id)
{
    int e = dri1_dma_submission_begin(&device, 9 + id, 3);
    return e ? e : dri1_dma_submission_end(&device, prepare_copy(id));
}
static void cleanup(void)
{
    m.alive = false; m.cleanup = true; m.deny_alloc = true;
    m.idle_error = m.revoke_error = m.unpin_error = 0;
    assert(!dri1_dma_close(&device) && !m.pins && !m.allocations);
    for (unsigned i = 0; i < 2; ++i)
        if (m.handles[i]) { put(m.handles[i]); m.handles[i] = NULL; }
    assert(!m.surfaces);
}
static void retention(void)
{
    setup(); m.mutate = true;
    assert(!submit(0) && !device.submitting && m.pins == 1 && m.verifies == 1 && m.publications == 1);
    void *token = device.buffers[0].resource_pin;
    device.buffers[0].pending = 1; device.dma->this_buffer = &device.buffers[0];
    dri1_dma_complete(&device);
    assert(!device.buffers[0].pending && device.buffers[0].resource_pin == token && !m.unpins);
    put(m.handles[0]); m.handles[0] = NULL;
    assert(((struct pin *)token)->surface->references == 1 && m.surfaces == 2);
    assert(!prepare(1) && m.pins == 2); /* independent file and buffer */
    unsigned allocations = m.allocations;
    m.cleanup = true; m.deny_alloc = true; m.revoke_error = -EIO;
    assert(dri1_dma_reclaim(&device, 9) == -EIO && m.pins == 2 && !m.unpins &&
        device.buffers[0].owner == 9 && m.allocations == allocations);
    m.revoke_error = 0;
    assert(!dri1_dma_reclaim(&device, 9) && m.pins == 1 && m.surfaces == 1 &&
        !device.buffers[0].owner && device.buffers[1].owner == 10 && device.buffers[1].resource_pin);
    cleanup();
    setup(); assert(!submit(0) && !submit(1));
    m.cleanup = true; m.deny_alloc = true; m.alive = false; m.unpin_fault = 2;
    void *second = device.buffers[1].resource_pin;
    assert(dri1_dma_close(&device) == -EBUSY && !device.drained && m.pins == 1 &&
        !device.buffers[0].resource_pin && device.buffers[1].resource_pin == second);
    cleanup();
}
static void reuse(void)
{
    setup(); assert(!prepare(0));
    assert(!prepare(0) && m.idles == 1 && m.unpins == 1 && m.pins == 1 && !m.revokes);
    void *token = device.buffers[0].resource_pin;
    unsigned pins = m.pin_calls, verifies = m.verifies;
    m.idle_error = -EBUSY;
    assert(prepare(0) == -EBUSY && m.pin_calls == pins && m.verifies == verifies &&
        device.buffers[0].resource_pin == token && m.unpins == 1);
    cleanup();
    setup(); assert(!prepare(0)); token = device.buffers[0].resource_pin;
    m.lose_idle = true;
    assert(prepare(0) == -EACCES && device.buffers[0].resource_pin == token && !m.unpins);
    cleanup();
}
static void failures(void)
{
    for (unsigned kind = 0; kind < 8; ++kind) {
        setup();
        switch (kind) {
        case 0: m.pin_error = -ENOMEM; break;
        case 1: m.empty_pin = true; break;
        case 2: m.pin_error = -ENOMEM; m.partial_pin = true; break;
        case 3: m.pin_error = 1; m.partial_pin = true; break;
        case 4: m.lose_pin = true; break;
        case 5: m.verify_error = -EINVAL; break;
        case 6: m.lose_verify = true; break;
        case 7: m.publish_error = -EIO; break;
        }
        assert(prepare(0) < 0 && m.publications == (kind == 7 ? 1u : 0u));
        /* round 23: a verifier refusal (-EINVAL, kind 5) lets its pin go; every other failure keeps it */
        assert(m.pins == (kind >= 2 && kind != 5 ? 1u : 0u));
        assert(m.verifies == (kind >= 5 ? 1u : 0u));
        cleanup();
    }
    setup(); m.lose_publish = true;
    assert(prepare(0) == -EACCES && m.pins == 1); cleanup();
    for (unsigned kind = 0; kind < 4; ++kind) {
        setup(); assert(!prepare(0) && !prepare(1));
        unsigned allocations = m.allocations;
        void *first = device.buffers[0].resource_pin, *second = device.buffers[1].resource_pin;
        m.alive = false; m.cleanup = true; m.deny_alloc = true;
        if (kind == 0) m.idle_error = -EBUSY;
        if (kind == 1) m.revoke_error = -EIO;
        if (kind == 2) m.unpin_error = -EBUSY;
        if (kind == 3) m.unpin_error = 1;
        assert(dri1_dma_close(&device) < 0 && m.pins == 2 && m.allocations == allocations &&
            device.buffers[0].resource_pin == first && device.buffers[1].resource_pin == second);
        if (kind < 2) assert(!m.unpins);
        else assert(m.unpins == 1 && m.revokes == 1);
        cleanup();
    }
}
/* fx-gpuhist round 23 (lead decision 4): a refused stream fails that request and nothing else. */
static void refused(void)
{
    static const int codes[] = {-EINVAL, -EPERM, -ERANGE, -EOVERFLOW, -ENOSPC, -EOPNOTSUPP};
    for (unsigned c = 0; c < sizeof(codes) / sizeof(codes[0]); ++c) {
        for (unsigned stage = 0; stage < 2; ++stage) {   /* 0: refused by the pin provider (token retained), 1: by the verifier */
            setup();
            assert(!prepare(1));                                   /* another file's earlier stream: its pin is untouched */
            void *other = device.buffers[1].resource_pin;
            unsigned idles = m.idles;
            if (stage == 0) { m.pin_error = codes[c]; m.partial_pin = true; } else m.verify_error = codes[c];
            assert(prepare(0) == codes[c]);
            assert(!device.quarantined && !device.error && !device.closing && !device.drained);
            assert(!device.buffers[0].resource_pin && m.pins == 1 && m.unpins == 1 && m.publications == 1);
            assert(m.idles == idles + 1);                           /* the unpin contract's idle proof, nothing more */
            assert(device.buffers[1].resource_pin == other && !device.buffers[0].pending);
            assert(m.verifies == (stage ? 2u : 1u));
            /* the very next request from the same file is served */
            m.pin_error = m.verify_error = 0; m.partial_pin = false;
            assert(!prepare(0) && m.pins == 2 && m.publications == 2 && !device.quarantined);
            cleanup();
        }
    }
    /* A real fault still ends the device: an unknown error code at the pin stage keeps the token and quarantines */
    setup(); m.pin_error = -EIO; m.partial_pin = true;
    assert(prepare(0) == -EIO && device.quarantined && m.pins == 1 && !m.unpins);
    assert(prepare(0) == -EIO);   /* every later request fails */
    cleanup();
    setup(); m.pin_error = 1; m.partial_pin = true;
    assert(prepare(0) < 0 && device.quarantined && m.pins == 1);
    cleanup();
    /* a non-refusal verifier error keeps the pin attached as before (and does not quarantine on its own) */
    setup(); m.verify_error = -EIO;
    assert(prepare(0) == -EIO && m.pins == 1 && !m.unpins && device.buffers[0].resource_pin);
    cleanup();
    /* the release of a refused stream's pin proves idle first: a failing proof or unpin is a real fault */
    for (unsigned stage = 0; stage < 2; ++stage) {
        setup(); m.verify_error = -EINVAL;
        m.idle_error = -EBUSY;
        assert(prepare(0) == -EBUSY && device.quarantined && m.pins == 1 && !m.unpins && device.buffers[0].resource_pin);
        cleanup();
        setup(); m.verify_error = -EINVAL;
        m.unpin_error = stage ? 1 : -EBUSY;
        assert(prepare(0) < 0 && device.quarantined && m.pins == 1 && m.unpins == 1 && device.buffers[0].resource_pin);
        cleanup();
    }
    /* authority lost while the refusal is handled: the loss, not the refusal, is reported and the pin stays */
    setup(); m.verify_error = -EINVAL; m.lose_verify = true;
    assert(prepare(0) == -EACCES && m.pins == 1 && !m.unpins);
    cleanup();
}
int main(void)
{
    assert(dri1_dma_idle(NULL) == -EINVAL && dri1_dma_idle(&device) == -EINVAL);
    struct dri1_dma_platform bad = platform;
    bad.pin_resources = NULL;
    assert(dri1_dma_open(&device, &bad, &config) == -EINVAL);
    bad = platform; bad.unpin_resources = NULL;
    assert(dri1_dma_open(&device, &bad, &config) == -EINVAL);
    retention(); reuse(); failures(); refused();
    puts("DRI1 resource pins: immutable inputs, backing references, per-file retention, full idle/revoke/unpin retry, callback exclusion, allocation-free cleanup and refused streams failing only their own request PASS");
}
