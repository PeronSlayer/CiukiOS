/* SPDX-License-Identifier: MIT
 * Real file transport/server/DMA/Trident submission. Only physical ownership
 * and user address spaces are models. No H1, guest or real MMIO execution. */
#define _POSIX_C_SOURCE 200112L
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../src/kernel/drivers/video/historical/dri_transport.h"
#include "../../src/kernel/drivers/video/historical/trident_submit.h"
#include "../../sdk/mesa-historical/trident_render.h"

#define USER_BASE 0x10000u
static drm_device_t device;
static struct dri1_server server;
static struct gpuhist_dri_transport transport;
static unsigned char registers[0x20000], user_bytes[65536];
static int identities[DRI1_SERVER_CONTEXTS + 2];
static struct model {
    struct gpuhist_trident_binding binding;
    struct gpuhist_trident_pair packet[23];
    uint32_t owners[2], contexts[2], magic[2], next_bus;
    unsigned allocations, attempts, fail_at, reads, outputs, writes, pairs, verifies;
    unsigned idles, revokes, phase;
    int read_error, output_error, idle_error, revoke_error;
    bool alive, lose_read, lose_alloc, pending_read, foreign_read, reenter, mutate;
    bool retire_probe;
} m;

static int live(void *ctx, unsigned gen) { (void)ctx; return m.alive && gen == 7 ? 0 : -EACCES; }
static int context(void *ctx, unsigned owner, int id)
{ (void)ctx; return gpuhist_dri_transport_context(&transport, owner, id); }
static void *allocate(void *ctx, size_t bytes, unsigned alignment, bool dma, uint32_t *bus)
{
    (void)ctx;
    if (++m.attempts == m.fail_at) return NULL;
    if (alignment < sizeof(void *)) alignment = sizeof(void *);
    void *p = NULL;
    assert(!posix_memalign(&p, alignment, bytes));
    memset(p, 0, bytes);
    ++m.allocations;
    if (dma) { *bus = m.next_bus; m.next_bus += 65536; }
    if (m.lose_alloc) m.alive = false;
    return p;
}
static void release(void *ctx, void *p, size_t bytes, bool dma)
{ (void)ctx; (void)bytes; (void)dma; assert(p && m.allocations); --m.allocations; free(p); }
static int copy_from(void *ctx, void *to, const void *from, size_t bytes)
{ (void)ctx; return gpuhist_dri_transport_copy_from(&transport, to, from, bytes); }
static int copy_to(void *ctx, void *to, const void *from, size_t bytes)
{ (void)ctx; return gpuhist_dri_transport_copy_to(&transport, to, from, bytes); }
static uint64_t now(void *ctx) { (void)ctx; return 0; }
static int delay(void *ctx, unsigned us) { (void)ctx; (void)us; return 0; }
static int read32(void *ctx, unsigned off, uint32_t *v)
{
    (void)ctx;
    assert(off == 0x2120 && device.submitting && m.verifies == 1);
    *v = 0; /* i1 command/PCI buffers accept a word; full idle is separate */
    return 0;
}
static int write32(void *ctx, unsigned off, uint32_t value)
{
    (void)ctx;
    assert(m.verifies == 1 && m.writes < m.pairs);
    assert(off == m.packet[m.writes].reg && value == m.packet[m.writes].value);
    ++m.writes;
    return 0;
}
static void retirement_probe(void)
{
    if (!m.retire_probe) return;
    assert(transport.closing && transport.retiring && server.closing && server.dispatch);
    assert(!transport.current && !transport.copying && !server.drained);
    assert(!transport.files[0].authenticated && transport.files[0].closing &&
           !transport.files[0].closed && !transport.files[1].closed);
    assert(gpuhist_dri_transport_retire(&transport) < 0);
    assert(gpuhist_dri_transport_unbind(&transport) < 0);
    assert(gpuhist_dri_file_close(&transport, &identities[0], 101) < 0);
    assert(gpuhist_dri_transport_enter_server(&transport) < 0);
    assert(dri1_server_preclose(&server) < 0 && dri1_server_close(&server) < 0);
    assert(dri1_server_unbind(&server) < 0 && dri1_dma_close(&device) < 0);
    assert(device.resource_callback);
    void *pin = device.buffers[0].resource_pin;
    unsigned allocations = m.allocations;
    assert(dri1_dma_idle(&device) == -EBUSY);
    assert(dri1_dma_reclaim(&device, m.owners[0]) == -EBUSY);
    assert(dri1_dma_revoke(&device, m.owners[0]) == -EBUSY);
    assert(dri1_dma_begin(&device, m.owners[0]) == -EBUSY);
    assert(device.buffers[0].resource_pin == pin && m.allocations == allocations);
    assert(!gpuhist_dri_transport_caller(&transport));
}
static int idle(void *ctx)
{ (void)ctx; ++m.idles; m.phase = 1; retirement_probe(); return m.idle_error; }
static int revoke(void *ctx, unsigned owner)
{
    (void)ctx; (void)owner;
    assert(m.phase == 1); /* full idle MUST precede every alias revoke */
    retirement_probe();
    ++m.revokes;
    m.phase = 2;
    return m.revoke_error;
}
static int verify(void *ctx, unsigned owner, unsigned gen, const uint32_t *copy,
                  unsigned words, const void *sarea, unsigned bytes)
{
    (void)ctx;
    assert(!m.writes && owner == m.owners[0] && gen == 7 && bytes == 616 && sarea);
    assert(words * 4 == m.pairs * sizeof(*m.packet));
    assert(copy != device.buffers[0].staging && copy != device.buffers[0].address);
    ++m.verifies;
    if (m.reenter) {
        uint32_t token=0, magic=0;
        assert(device.submitting && !transport.copying);
        assert(gpuhist_dri_transport_retire(&transport) == -EBUSY);
        assert(gpuhist_dri_transport_leave(&transport) == -EBUSY);
        assert(gpuhist_dri_file_close(&transport, &identities[0], 101) == -EBUSY);
        assert(gpuhist_dri_file_open(&transport, &identities[2], 103, &token) == -EBUSY && !token);
        assert(gpuhist_dri_file_magic(&transport, &identities[0], 101, &magic) == -EBUSY && !magic);
        assert(gpuhist_dri_transport_auth(&transport, m.magic[0]) == -EBUSY);
        assert(gpuhist_dri_transport_upload(&transport, (int)m.contexts[0], 0, 0, USER_BASE, 4) == -EBUSY);
        assert(gpuhist_dri_transport_caller(&transport) == owner);
        assert(!transport.files[0].closing && transport.files[0].authenticated);
    }
    return gpuhist_trident_verify(&m.binding, (const void *)copy, m.pairs);
}
static int publish(void *ctx, const void *copy, uint32_t bus, unsigned bytes)
{
    (void)ctx;
    assert(copy == device.buffers[0].address && bus == device.buffers[0].bus_address);
    assert(bytes == m.pairs * sizeof(*m.packet) && !memcmp(copy, m.packet, bytes));
    return 0;
}
static const struct dri1_dma_platform platform = {.live=live, .context=context,
    .alloc=allocate, .free=release, .copy_from=copy_from, .copy_to=copy_to,
    .now_us=now, .delay_us=delay, .read32=read32, .write32=write32,
    .idle=idle, .revoke=revoke, .verify=verify, .publish=publish};
static int auth(void *ctx, uint32_t magic)
{ (void)ctx; return gpuhist_dri_transport_auth(&transport, magic); }
static int server_revoke(void *ctx) { return revoke(ctx, 0); }
static int reclaim(void *ctx, unsigned owner)
{
    (void)ctx;
    assert(dri1_server_owner_live(&server, owner) < 0);
    assert(!gpuhist_dri_transport_caller(&transport));
    return dri1_dma_reclaim(&device, owner);
}
static void *user_range(uint32_t address, unsigned bytes)
{
    assert(address >= USER_BASE && bytes <= sizeof(user_bytes) &&
           address - USER_BASE <= sizeof(user_bytes) - bytes);
    return user_bytes + (address - USER_BASE);
}
static int user_read(void *ctx, void *out, uint32_t address, uint32_t bytes)
{
    assert(ctx == &m);
    ++m.reads;
    if (address < USER_BASE || bytes > sizeof(user_bytes) ||
        address - USER_BASE > sizeof(user_bytes) - bytes) return -EFAULT;
    if (m.reenter) {
        assert(gpuhist_dri_transport_retire(&transport) == -EBUSY);
        assert(gpuhist_dri_transport_leave(&transport) == -EBUSY);
        assert(gpuhist_dri_transport_enter_server(&transport) == -EBUSY);
        assert(gpuhist_dri_file_close(&transport, &identities[0], 101) == -EBUSY);
        assert(gpuhist_dri_transport_unbind(&transport) == -EBUSY);
        unsigned char value;
        assert(copy_from(NULL, &value, (void *)(uintptr_t)USER_BASE, 1) == -EBUSY);
        assert(gpuhist_dri_transport_auth(&transport, m.magic[0]) == -EBUSY);
    }
    if (m.read_error) { memset(out, 0xcc, bytes); return m.read_error; }
    memcpy(out, user_range(address, bytes), bytes);
    if (m.mutate) memset(user_range(address, bytes), 0xff, bytes);
    if (m.lose_read) m.alive = false;
    if (m.pending_read) device.buffers[0].pending = 1;
    if (m.foreign_read) device.buffers[0].owner = m.owners[1];
    return 0;
}
static int user_write(void *ctx, uint32_t address, const void *in, uint32_t bytes)
{
    assert(ctx == &m);
    ++m.outputs;
    if (address < USER_BASE || bytes > sizeof(user_bytes) ||
        address - USER_BASE > sizeof(user_bytes) - bytes) return -EFAULT;
    if (m.output_error) return m.output_error;
    memcpy(user_range(address, bytes), in, bytes);
    if (m.lose_read) m.alive = false;
    return 0;
}
static const struct drm_user_copy user = {.ctx=&m, .read=user_read, .write=user_write};
static void enter(unsigned file_index)
{ assert(!gpuhist_dri_transport_enter(&transport, &identities[file_index], 101 + file_index, &user)); }
static void leave(void) { assert(!gpuhist_dri_transport_leave(&transport)); }
static void start(unsigned chip)
{
    assert(!m.allocations && !transport.server && !device.platform && !server.device);
    memset(&m, 0, sizeof(m));
    memset(user_bytes, 0, sizeof(user_bytes));
    m.alive = true; m.next_bus = 0x100000u;
    const struct dri1_dma_config c = {.generation=7, .buffers=2, .bytes=65536,
        .sarea_offset=4096, .sarea_bytes=616, .register_token=registers,
        .register_bytes=sizeof(registers), .register_handle=0x1000};
    assert(!dri1_dma_open(&device, &platform, &c));
    const struct dri1_server_config sc = {.generation=7, .owner=1, .framebuffer=0x1000000,
        .framebuffer_bytes=12288, .driver="trident_dri", .busid="PCI:0:1:0",
        .auth=auth, .revoke=server_revoke, .reclaim=reclaim};
    assert(!dri1_server_bind(&server, &device, &sc));
    assert(!gpuhist_dri_transport_bind(&transport, &server));
    assert(dri1_server_open(&server, "trident_dri", NULL) > 0);
    assert(!dri1_server_busid(&server, "PCI:0:1:0"));
    for (unsigned i = 0; i < 2; ++i) {
        assert(!gpuhist_dri_file_open(&transport, &identities[i], 101+i, &m.owners[i]));
        assert(m.owners[i] && m.owners[i] != server.config.owner);
        assert(!gpuhist_dri_file_magic(&transport, &identities[i], 101+i, &m.magic[i]));
    }
    assert(m.owners[0] != m.owners[1] && m.magic[0] != m.magic[1]);
    assert(!gpuhist_dri_transport_caller(NULL));
    assert(!gpuhist_dri_transport_caller(&transport));
    m.binding = (struct gpuhist_trident_binding){.owner=m.owners[0], .generation=7, .device=chip,
        .width=32, .height=32, .framebuffer_bytes=12288, .x2=32, .y2=32,
        .colour={.owner=m.owners[0], .generation=7, .bytes=4096, .pitch=128, .cpp=4},
        .depth={.owner=m.owners[0], .generation=7, .offset=4096, .bytes=4096, .pitch=128, .cpp=4}};
    const struct gpuhist_trident_target t = {.device=chip, .width=32, .height=32,
        .pitch_pixels=32, .cpp=4, .depth_offset=4096, .depth_pitch_pixels=32,
        .framebuffer_bytes=12288, .x2=32, .y2=32};
    const struct gpuhist_trident_vertex vertices[3] = {
        {4,4,.25f,0xff804040}, {28,4,.5f,0xff406040}, {4,28,.75f,0xff404080}};
    struct gpuhist_pair packet[23];
    int pairs = chip == 0x8500 ? gpuhist_trident_i1_packet(&t, vertices, packet, 23) :
                                 gpuhist_trident_xp_packet(&t, vertices, packet, 23);
    assert(pairs == (chip == 0x8500 ? 15 : 23));
    m.pairs = (unsigned)pairs;
    for (unsigned i = 0; i < m.pairs; ++i)
        m.packet[i] = (struct gpuhist_trident_pair){packet[i].reg, packet[i].value, packet[i].width};
}
static void authenticate(void)
{
    for (unsigned i = 0; i < 2; ++i) {
        enter(i);
        assert(!gpuhist_dri_transport_caller(&transport));
        assert(!dri1_server_auth(&server, m.magic[i]));
        assert(gpuhist_dri_transport_caller(&transport) == m.owners[i]);
        assert(!dri1_server_context_create(&server, m.owners[i], &m.contexts[i]));
        int index=-1, bytes=-1;
        drm_dma_t request = {.request_count=1, .request_size=65536,
            .request_indices=&index, .request_sizes=&bytes};
        assert(!dri1_dma_begin(&device, m.owners[i]));
        assert(!dri1_dma_grant(&device, &request));
        assert(request.granted_count == 1 && index == (int)i && bytes == 65536);
        leave();
    }
}
static void finish(void)
{
    m.idle_error = m.revoke_error = 0;
    assert(!dri1_server_preclose(&server));
    /* A bound transport preserves the global proof instead of permitting
     * server close to erase it and strand a retained per-open identity. */
    assert(dri1_server_close(&server) == -EBUSY);
    for (unsigned i = 0; i < transport.used; ++i)
        assert(!gpuhist_dri_file_close(&transport, transport.files[i].identity, transport.files[i].process));
    for (unsigned i = 0; i < 2; ++i)
        if (m.contexts[i]) assert(!dri1_server_context_destroy(&server, m.contexts[i]));
    assert(!gpuhist_dri_transport_unbind(&transport));
    assert(!dri1_server_close(&server));
    assert(!dri1_server_unbind(&server));
    assert(!dri1_dma_close(&device));
    assert(!m.allocations);
}
static void identity_and_auth(void)
{
    start(0x8500);
    uint32_t out=0xdeadbeefu;
    struct gpuhist_dri_transport other = {0};
    assert(gpuhist_dri_transport_bind(&other, &server) == -EBUSY);
    assert(gpuhist_dri_transport_bind(&transport, &server) == -EBUSY);
    assert(dri1_server_unbind(&server) == -EBUSY);
    assert(gpuhist_dri_transport_unbind(&transport) == -EBUSY);
    assert(gpuhist_dri_file_open(&transport, &identities[0], 999, &out) == -EACCES && out == 0xdeadbeefu);
    assert(gpuhist_dri_file_magic(&transport, &identities[0], 102, &out) == -EACCES);
    assert(gpuhist_dri_file_close(&transport, &identities[0], 102) == -EACCES);
    assert(gpuhist_dri_transport_enter(&transport, &identities[1], 101, &user) == -EACCES);
    assert(gpuhist_dri_transport_enter(&transport, &identities[0], 101, NULL) == -EINVAL);
    assert(gpuhist_dri_transport_auth(&transport, m.magic[0]) == -EACCES);
    uint32_t pending=0xdeadbeefu;
    assert(gpuhist_dri_transport_auth_caller(&transport,m.magic[0],&pending) == -EACCES &&
        pending == 0xdeadbeefu && !transport.files[0].authenticated);
    assert(gpuhist_dri_transport_server_scope(&transport) == -EACCES);
    enter(0);
    assert(gpuhist_dri_transport_server_scope(&transport) == -EACCES);
    assert(gpuhist_dri_transport_enter_server(&transport) == -EBUSY);
    assert(gpuhist_dri_transport_auth(&transport, m.magic[1]) == -EACCES);
    assert(gpuhist_dri_transport_auth_caller(&transport,m.magic[1],&pending) == -EACCES &&
        pending == 0xdeadbeefu);
    assert(gpuhist_dri_transport_auth_caller(&transport,m.magic[0],NULL) == -EINVAL);
    assert(!gpuhist_dri_transport_auth_caller(&transport,m.magic[0],&pending) &&
        pending == m.owners[0] && !transport.files[0].authenticated &&
        !gpuhist_dri_transport_caller(&transport));
    /* An auth preflight is never sufficient for copies, contexts or DMA. */
    assert(gpuhist_dri_transport_context(&transport,pending,0) == -EACCES);
    assert(gpuhist_dri_file_magic(&transport, &identities[1], 102, &out) == -EACCES);
    unsigned char byte;
    assert(copy_from(NULL, &byte, (void *)(uintptr_t)USER_BASE, 1) == -EACCES && !m.reads);
    assert(gpuhist_dri_transport_auth(&transport, 0) == -EACCES);
    assert(gpuhist_dri_transport_auth(&transport, 999) == -EINVAL);
    assert(!dri1_server_auth(&server, m.magic[0]));
    assert(dri1_server_auth(&server, m.magic[0]) == -EINVAL); /* consumed */
    pending=0xdeadbeefu;
    assert(gpuhist_dri_transport_auth_caller(&transport,m.magic[0],&pending) == -EINVAL &&
        pending == 0xdeadbeefu);
    assert(!gpuhist_dri_file_magic(&transport, &identities[0], 101, &out) && out == m.magic[0]);
    assert(gpuhist_dri_transport_caller(&transport) == m.owners[0]);
    assert(gpuhist_dri_transport_context(&transport, m.owners[1], 0) == -EACCES);
    assert(gpuhist_dri_file_close(&transport, &identities[0], 101) == -EBUSY);
    leave();
    assert(!gpuhist_dri_transport_enter_server(&transport));
    assert(!gpuhist_dri_transport_server_scope(&transport));
    assert(gpuhist_dri_transport_caller(&transport) == server.config.owner);
    assert(!gpuhist_dri_transport_auth_caller(&transport,m.magic[1],&pending) &&
        pending == server.config.owner && !transport.files[1].authenticated);
    assert(!dri1_server_auth(&server, m.magic[1]));
    assert(copy_from(NULL, &byte, (void *)(uintptr_t)USER_BASE, 1) == -EACCES);
    leave();
    assert(gpuhist_dri_transport_leave(&transport) == -EINVAL);
    finish();
}
static void copy_ranges(void)
{
    start(0x8500); authenticate(); enter(0);
    unsigned char bytes[4] = {1,2,3,4};
    memcpy(user_bytes, bytes, 4);
    m.reenter = true;
    unsigned char result[4] = {0};
    assert(!copy_from(NULL, result, (void *)(uintptr_t)USER_BASE, 4));
    assert(!memcmp(result, bytes, 4) && m.reads == 1);
    assert(!copy_to(NULL, (void *)(uintptr_t)(USER_BASE+4), bytes, 4) && m.outputs == 1);
    assert(!memcmp(user_bytes+4, bytes, 4));
    const uintptr_t bad[] = {0, UINT32_MAX-1u, (uintptr_t)user_bytes,
        (uintptr_t)device.buffers[0].staging, (uintptr_t)device.maps[0].handle};
    for (unsigned i = 0; i < sizeof(bad)/sizeof(*bad); ++i) {
        assert(copy_from(NULL, result, (void *)bad[i], 4) == -EFAULT);
        assert(copy_to(NULL, (void *)bad[i], result, 4) == -EFAULT);
    }
    assert(copy_from(NULL, result, (void *)(uintptr_t)USER_BASE, 65537) == -EFAULT);
    assert(m.reads == 1 && m.outputs == 1); /* NO memcpy/kernel fallback */
    /* Target kernel aliases fit in 32 bits: the actual user-copy service
     * must reject them, not treat them as privileged snapshot addresses. */
    assert(copy_from(NULL, result, (void *)(uintptr_t)0xc0100000u, 4) == -EFAULT && m.reads == 2);
    assert(copy_to(NULL, (void *)(uintptr_t)0xc0100000u, result, 4) == -EFAULT && m.outputs == 2);
    m.read_error = 1;
    assert(copy_from(NULL, result, (void *)(uintptr_t)USER_BASE, 4) == -EFAULT);
    m.read_error = -EIO;
    assert(copy_from(NULL, result, (void *)(uintptr_t)USER_BASE, 4) == -EIO);
    m.read_error = 0; m.output_error = 1;
    assert(copy_to(NULL, (void *)(uintptr_t)USER_BASE, result, 4) == -EFAULT);
    m.output_error = 0; m.lose_read = true;
    assert(copy_to(NULL, (void *)(uintptr_t)USER_BASE, result, 4) == -EACCES);
    assert(!gpuhist_dri_transport_caller(&transport));
    leave(); finish();
}
static int upload(unsigned context, unsigned index, unsigned offset, unsigned bytes)
{ return gpuhist_dri_transport_upload(&transport, (int)context, index, offset, USER_BASE, bytes); }
static void pipeline(unsigned chip)
{
    start(chip); authenticate(); enter(0);
    unsigned bytes = m.pairs * sizeof(*m.packet);
    memcpy(user_bytes, m.packet, bytes);
    m.mutate = m.reenter = true;
    assert(!upload(m.contexts[0], 0, 0, bytes));
    assert(!memcmp(device.buffers[0].staging, m.packet, bytes) && m.reads == 1 && !m.writes);
    const struct gpuhist_trident_submission request = {.context=(int)m.contexts[0], .index=0, .pairs=m.pairs};
    memcpy(user_bytes+4096, &request, sizeof(request));
    assert(!dri1_server_lock(&server, m.contexts[0], 0));
    assert(!gpuhist_trident_dma_submit(&device, gpuhist_dri_transport_caller(&transport), &m.binding,
        (const void *)(uintptr_t)(USER_BASE+4096)));
    assert(!device.submitting && !device.submission_context);
    /* Only the client request uses user_copy. Kernel staging and SAREA
     * snapshots never enter the strict 32-bit user address service. */
    assert(m.reads == 2 && m.verifies == 1 && m.writes == m.pairs && !m.outputs);
    assert(!device.buffers[0].pending && !device.dma->this_buffer);
    assert(!memcmp(device.buffers[0].address, m.packet, bytes));
    leave(); finish();
}
static void upload_failures(void)
{
    for (unsigned kind = 0; kind < 13; ++kind) {
        start(0x8500); authenticate(); enter(0);
        memset(device.buffers[0].staging, 0x77, 65536);
        memset(user_bytes, 0xab, 65536);
        unsigned context_id=m.contexts[0], index=0, offset=0, bytes=16;
        switch (kind) {
        case 0: context_id=m.contexts[1]; break;
        case 1: context_id=0; break;
        case 2: index=1; break;
        case 3: index=device.buffer_count; break; /* physical address table */
        case 4: offset=65536; break;
        case 5: bytes=0; break;
        case 6: device.buffers[0].pending=1; break;
        case 7: m.fail_at=m.attempts+1; break;
        case 8: m.read_error=1; break; /* partial copy never commits */
        case 9: m.lose_read=true; break;
        case 10: m.lose_alloc=true; break;
        case 11: m.pending_read=true; break;
        case 12: m.foreign_read=true; break;
        }
        unsigned allocations=m.allocations;
        assert(upload(context_id,index,offset,bytes) < 0 && m.allocations == allocations);
        for (unsigned i=0; i<65536; ++i) assert(((unsigned char *)device.buffers[0].staging)[i] == 0x77);
        assert(!m.writes && !m.verifies);
        leave(); finish();
    }
    start(0x8500); authenticate(); enter(0);
    assert(gpuhist_dri_transport_upload(&transport, (int)m.contexts[0], 0, 0, UINT32_MAX, 2) == -EFAULT);
    assert(!m.reads);
    memset(user_bytes, 0xfe, sizeof(user_bytes));
    assert(!upload(m.contexts[0],0,65532,4));
    assert(((unsigned char *)device.buffers[0].staging)[65531] == 0 &&
           ((unsigned char *)device.buffers[0].staging)[65535] == 0xfe);
    leave(); finish();
}
static void close_retention(void)
{
    for (unsigned kind=0; kind<2; ++kind) {
        start(0x8500); authenticate();
        unsigned allocations=m.allocations;
        uint32_t owner=m.owners[0];
        if (kind) m.revoke_error=-EIO; else m.idle_error=-EBUSY;
        assert(gpuhist_dri_file_close(&transport,&identities[0],101) < 0);
        assert(transport.files[0].closing && !transport.files[0].closed &&
               transport.files[0].owner == owner && m.allocations == allocations);
        assert(m.revokes == kind);
        assert(gpuhist_dri_transport_unbind(&transport) == -EBUSY);
        assert(gpuhist_dri_transport_enter(&transport,&identities[0],101,&user) < 0);
        m.alive=false; m.idle_error=m.revoke_error=0;
        assert(!gpuhist_dri_file_close(&transport,&identities[0],101));
        assert(!gpuhist_dri_file_close(&transport,&identities[0],101));
        assert(transport.files[0].closed && device.buffers[0].owner == 0 &&
               device.buffers[1].owner == m.owners[1] && m.allocations == allocations);
        finish();
    }
    start(0x8500);
    assert(!gpuhist_dri_file_close(&transport,&identities[0],101)); /* pending magic dies too */
    uint32_t owner=999;
    assert(gpuhist_dri_file_open(&transport,&identities[0],999,&owner) == -EACCES && owner == 999);
    assert(!gpuhist_dri_transport_enter_server(&transport));
    assert(gpuhist_dri_transport_auth(&transport,m.magic[0]) == -EACCES);
    leave(); finish();
}
static void exhaustion(void)
{
    start(0x8500);
    uint32_t owner=0;
    transport.next_magic=UINT32_MAX;
    assert(!gpuhist_dri_file_open(&transport,&identities[2],103,&owner));
    uint32_t magic=0;
    assert(!gpuhist_dri_file_magic(&transport,&identities[2],103,&magic) && magic == UINT32_MAX);
    for (unsigned i=3; i<DRI1_SERVER_CONTEXTS; ++i) {
        assert(!gpuhist_dri_file_open(&transport,&identities[i],1000+i,&owner));
        assert(gpuhist_dri_file_magic(&transport,&identities[i],1000+i,&magic) == -EOVERFLOW);
        assert(!gpuhist_dri_file_close(&transport,&identities[i],1000+i));
    }
    owner=999;
    assert(gpuhist_dri_file_open(&transport,&identities[DRI1_SERVER_CONTEXTS],999,&owner) == -ENOMEM && owner == 999);
    finish();
    start(0x8500);
    transport.next_owner=UINT32_MAX;
    assert(!gpuhist_dri_file_open(&transport,&identities[2],103,&owner) && owner == UINT32_MAX);
    owner=999;
    assert(gpuhist_dri_file_open(&transport,&identities[3],104,&owner) == -EOVERFLOW && owner == 999);
    finish();
}
static void retire_transport(void)
{
    for (unsigned kind=0; kind<3; ++kind) {
        start(0x8500); authenticate();
        unsigned allocations=m.allocations, attempts=m.attempts;
        unsigned idles=m.idles, revokes=m.revokes;
        enter(0);
        assert(gpuhist_dri_transport_retire(&transport) == -EBUSY);
        assert(!transport.closing && !server.closing);
        leave();
        assert(!gpuhist_dri_transport_enter_server(&transport));
        assert(gpuhist_dri_transport_retire(&transport) == -EBUSY);
        assert(m.idles == idles && m.revokes == revokes);
        leave();
        assert(!dri1_server_resource_begin(&server,0,0));
        assert(gpuhist_dri_transport_retire(&transport) == -EBUSY);
        assert(!transport.closing && !server.closing);
        assert(!dri1_server_resource_end(&server));
        assert(!dri1_server_lock(&server, m.contexts[0], 0));
        uint32_t *lock=&((dri1_hw_lock *)device.maps[0].handle)->lock;
        uint32_t held=*lock;
        m.retire_probe=true;
        m.fail_at=m.attempts+1; /* retirement must never need allocation */
        if (!kind) m.idle_error=-EBUSY;
        else m.revoke_error=kind == 1 ? -EIO : 1; /* normalize provider errors */
        assert(gpuhist_dri_transport_retire(&transport) == (!kind ? -EBUSY : -EIO));
        assert(transport.server == &server && server.file_transport == &transport &&
               transport.closing && !transport.retiring && server.closing && !server.drained);
        assert(transport.used == 2 && m.allocations == allocations && m.attempts == attempts);
        assert(transport.files[0].identity == &identities[0] &&
               transport.files[0].process == 101 && transport.files[0].owner == m.owners[0] &&
               transport.files[0].magic == m.magic[0] && !transport.files[0].closed &&
               !transport.files[1].closed && *lock == held);
        assert(m.revokes == revokes + (kind != 0));
        assert(gpuhist_dri_transport_unbind(&transport) == -EBUSY);
        assert(gpuhist_dri_transport_enter(&transport,&identities[0],101,&user) < 0);
        uint32_t token=0;
        assert(gpuhist_dri_file_open(&transport,&identities[2],103,&token) < 0 && !token);
        assert(gpuhist_dri_transport_auth(&transport,m.magic[0]) < 0);
        m.alive=false; m.idle_error=m.revoke_error=0;
        assert(!gpuhist_dri_transport_retire(&transport));
        m.retire_probe=false;
        assert(!transport.server && !transport.used && !server.file_transport &&
               server.drained && !*lock && !server.dispatch);
        assert(m.allocations == allocations && m.attempts == attempts);
        /* Retiring files never frees original context/tag or DMA storage. */
        for (unsigned i=0; i<2; ++i) {
            assert(server.contexts[i+1].live);
            assert(!dri1_server_context_destroy(&server,m.contexts[i]));
        }
        m.fail_at=0;
        assert(!dri1_server_close(&server) && !dri1_server_unbind(&server));
        assert(!dri1_dma_close(&device) && !m.allocations);
    }
    /* A preexisting successful global drain needs no new fallible proof. */
    start(0x8500);
    assert(!dri1_server_preclose(&server));
    unsigned idles=m.idles, revokes=m.revokes;
    m.idle_error=m.revoke_error=-EIO;
    assert(!gpuhist_dri_transport_retire(&transport));
    assert(m.idles == idles && m.revokes == revokes && !server.file_transport);
    m.idle_error=m.revoke_error=0;
    assert(!dri1_server_close(&server) && !dri1_server_unbind(&server));
    assert(!dri1_dma_close(&device) && !m.allocations);
    puts("Historical file retirement: global proof, scope/reentry refusal, all identities retained on failure, no-allocation generation-loss retry PASS");
}
int main(void)
{
    identity_and_auth(); copy_ranges(); pipeline(0x8500); pipeline(0x9910);
    upload_failures(); close_retention(); exhaustion(); retire_transport();
    puts("Historical copied transport: per-open identity/magic, strict user-copy, real Trident DMA, OOM/loss/revoke retention and bounded tombstones PASS");
    return 0;
}
