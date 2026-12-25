/* SPDX-License-Identifier: MIT
 * fx-tridentxp round 3: ONE Trident owner for every 3D chip. The REAL owner (historical/trident_3d_owner.c:
 * planner, binding, pin/unpin/verify/revoke providers) on the REAL shared DRI1 core (dri1_dma.c, dri1_server.c)
 * and the REAL submissions (trident_submit.c: the Blade pair executor and the new XP command-DMA submission,
 * trident_xp_dma.c), with the client streams built by the CiukiOS Mesa builders (trident_render.c,
 * trident_xp.c) and the XP engine modelled independently (gpuhist_trident_xpmodel.h). Shows: the planner for
 * every Blade-engine and XP-engine ID (8 MiB engine range, alignment, texture heap, XP length shift from the
 * PCI revision), the binding, the verify provider (no longer a refusal: the Blade and XP grammars over the core's
 * immutable copy), the XP submission from the granted bus-master buffer with the vendor padding and kick, faults
 * (refused streams write nothing, a stalled engine quarantines the core), and a bounded single-bit sweep of the
 * XP stream through the provider. Output: counters only. */
#define _POSIX_C_SOURCE 200112L
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../src/kernel/drivers/video/historical/trident_3d_owner.h"
#include "../../src/kernel/drivers/video/historical/trident_submit.h"
#include "../../src/kernel/drivers/video/drm/dri1_server.h"
#include "../../sdk/mesa-historical/trident_render.h"
#include "../../sdk/mesa-historical/trident_xp.h"
#include "gpuhist_trident_xpmodel.h"

#define VRAM (16u << 20)        /* larger than the engines' 8 MiB range */
#define ARENA_WORDS (8u * 65536u / 4u)
#define BUS_BASE 0x20000000u

static drm_device_t device;
static struct dri1_server server;
static unsigned char registers[0x20000];
static struct gpuhist_trident_3d session;
static struct xpm model;
static uint32_t arena[ARENA_WORDS] __attribute__((aligned(65536)));   /* every DMA allocation of the core: one bus extent the model reads */
static unsigned arena_used;
static struct {
    uint64_t clock;
    unsigned allocations, blade_writes, stall, kicks_before, publications;
    uint32_t context;
    bool alive, blade;
} m;

static int live(void *ctx, unsigned generation) { (void)ctx; return m.alive && generation == 7 ? 0 : -EACCES; }
static int context(void *ctx, unsigned owner, int id)
{ (void)ctx; return dri1_server_context_owned(&server, owner, id); }
static void *allocate(void *ctx, size_t bytes, unsigned alignment, bool dma, uint32_t *bus)
{
    (void)ctx;
    if (dma) {
        unsigned words = (unsigned)((bytes + 4095u) & ~(size_t)4095u) / 4u, align = alignment < 4096 ? 4096 : alignment;
        arena_used = (arena_used + align / 4u - 1u) & ~(align / 4u - 1u);
        if (arena_used + words > ARENA_WORDS) return NULL;
        void *p = arena + arena_used;
        *bus = BUS_BASE + arena_used * 4u;
        arena_used += words;
        memset(p, 0, bytes);
        ++m.allocations;
        return p;
    }
    void *p = NULL;
    if (alignment < sizeof(void *)) alignment = sizeof(void *);
    if (posix_memalign(&p, alignment, bytes)) return NULL;
    memset(p, 0, bytes);
    ++m.allocations;
    return p;
}
static void release(void *ctx, void *p, size_t bytes, bool dma)
{
    (void)ctx; (void)bytes;
    assert(p && m.allocations);
    --m.allocations;
    if (!dma) free(p);
}
static int copy_from(void *ctx, void *out, const void *in, size_t bytes) { (void)ctx; memcpy(out, in, bytes); return 0; }
static int copy_to(void *ctx, void *out, const void *in, size_t bytes)
{ (void)ctx; (void)out; (void)in; (void)bytes; assert(!"no client output"); return -EFAULT; }
static uint64_t now(void *ctx) { (void)ctx; return m.clock; }
static int delay(void *ctx, unsigned us) { (void)ctx; m.clock += us; return 0; }
static int read32(void *ctx, unsigned off, uint32_t *value)
{
    (void)ctx;
    ++m.clock;
    if (m.blade) { assert(off == 0x2120); *value = 0; return 0; }
    if (m.stall && off == 0x2800 && model.kicks > m.kicks_before) { *value = 0; return 0; }
    return xpm_read(&model, off, value);
}
static int write32(void *ctx, unsigned off, uint32_t value)
{
    (void)ctx;
    if (m.blade) { ++m.blade_writes; assert(off >= 0x2100 && off < 0x2200); return 0; }
    /* XP: only the vendor kick registers, never a state register through MMIO */
    assert(off == 0x236c || off == 0x234c || off == 0x2350 || off == 0x2354 || off == 0x2368);
    return xpm_write(&model, off, value);
}
static int idle(void *ctx) { (void)ctx; return 0; }
static int publish(void *ctx, const void *p, uint32_t bus, unsigned bytes)
{
    (void)ctx;
    assert(p && bytes && bus >= BUS_BASE && (const uint32_t *)p == arena + (bus - BUS_BASE) / 4u);
    ++m.publications;
    return 0;
}
static int auth(void *ctx, uint32_t magic) { (void)ctx; (void)magic; return -EACCES; }
static int server_revoke(void *ctx) { (void)ctx; return 0; }
static int server_reclaim(void *ctx, unsigned owner) { (void)ctx; return dri1_dma_reclaim(&device, owner); }
static struct dri1_dma_platform platform;

static struct gpuhist_dri_physical physical(unsigned device_id, unsigned bpp, unsigned width, unsigned height,
                                            unsigned revision)
{
    return (struct gpuhist_dri_physical){.generation = 7, .registers = 0xe0000000u, .register_bytes = 0x20000,
        .framebuffer = 0xd0000000u, .framebuffer_bytes = VRAM, .visible_bytes = width * height * bpp / 8u,
        .width = width, .height = height, .pitch = width * bpp / 8u, .bpp = bpp, .device = device_id,
        .bus = 1, .revision = revision};
}

static void planner(void)
{
    const unsigned blade[] = {0x9880, 0x8400, 0x8420, 0x8500, 0x8520, 0x8600, 0x8620}, xp[] = {0x9910, 0x8820};
    for (unsigned i = 0; i < 7; ++i)
        for (unsigned bpp = 16; bpp <= 32; bpp += 16) {
            struct gpuhist_trident_3d s;
            memset(&s, 0, sizeof(s));
            struct gpuhist_dri_physical p = physical(blade[i], bpp, 800, 600, 0);
            assert(!gpuhist_trident_3d_plan(&s, &p) && !s.xp);
            const struct gpuhist_trident_layout *l = &s.layout;
            assert(l->depth + l->buffer_bytes == GPUHIST_TRIDENT_3D_RANGE - 4096);   /* the engine's range */
            assert(l->back >= p.visible_bytes && !(l->back & 7) && !(l->depth & 7));
            assert(l->texture_bytes >= GPUHIST_TRIDENT_TEXTURE_MIN && l->texture >= p.visible_bytes &&
                   l->texture + l->texture_bytes <= l->back && !(l->texture & 4095));
            struct gpuhist_trident_binding b;
            assert(!gpuhist_trident_3d_binding(&s, 3, 7, false, &b));
            assert(b.colour.offset == 0 && b.back.offset == l->back && b.depth.offset == l->depth &&
                   b.texture.offset == l->texture && b.device == blade[i]);
            assert(gpuhist_trident_3d_binding(&s, 3, 8, false, &b) == -EACCES);
            assert(gpuhist_trident_3d_binding(&s, 0, 7, false, &b) == -EINVAL);
        }
    for (unsigned i = 0; i < 2; ++i) {
        struct gpuhist_trident_3d s;
        memset(&s, 0, sizeof(s));
        struct gpuhist_dri_physical p = physical(xp[i], 32, 800, 600, 0x0f);   /* 1024x768x32 does not fit 8 MiB */
        assert(!gpuhist_trident_3d_plan(&s, &p) && s.xp && s.xp_shift == 13 && s.xp_agp == 0);
        /* round 5: the XP texture unit is admitted, with the heap between the front and back planes */
        assert(s.layout.texture_bytes >= GPUHIST_TRIDENT_TEXTURE_MIN && s.layout.texture >= p.visible_bytes &&
               s.layout.texture + s.layout.texture_bytes <= s.layout.back && !(s.layout.texture & 4095) &&
               !(s.layout.back & 15) && !(s.layout.depth & 15));
        struct gpuhist_trident_binding xb;
        assert(!gpuhist_trident_3d_binding(&s, 3, 7, true, &xb) && xb.texture.offset == s.layout.texture &&
               xb.texture.bytes == s.layout.texture_bytes && xb.texture.owner == 3 && xb.texture.generation == 7);
        memset(&s, 0, sizeof(s));
        p.revision = 0x10;
        assert(!gpuhist_trident_3d_plan(&s, &p) && s.xp_shift == 10);
        memset(&s, 0, sizeof(s));
        p = physical(xp[i], 16, 2048, 600, 0);   /* beyond the XP's 2047 x 2047 */
        assert(gpuhist_trident_3d_plan(&s, &p) == -EOPNOTSUPP && !s.planned);
    }
    const unsigned other[] = {0x2100, 0x2200, 0x9540, 0x9750};
    for (unsigned i = 0; i < 4; ++i) {
        struct gpuhist_trident_3d s;
        memset(&s, 0, sizeof(s));
        struct gpuhist_dri_physical p = physical(other[i], 16, 640, 480, 0);
        assert(gpuhist_trident_3d_plan(&s, &p) == -EOPNOTSUPP);
    }
    { /* Blade pitch must be whole eight-pixel groups */
        struct gpuhist_trident_3d s;
        memset(&s, 0, sizeof(s));
        struct gpuhist_dri_physical p = physical(0x8500, 16, 804, 600, 0);
        assert(gpuhist_trident_3d_plan(&s, &p) == -EOPNOTSUPP);
    }
    puts("Trident unified planner: 7 Blade-engine and 2 XP-engine IDs, 8 MiB range, alignment, texture heap, "
         "XP length shift by revision, XP4/XP5/other refused PASS");
}

static void open_core(unsigned device_id, unsigned bpp, unsigned width, unsigned height)
{
    memset(&m, 0, sizeof(m));
    memset(&session, 0, sizeof(session));
    arena_used = 0;
    m.alive = true;
    m.blade = gpuhist_trident_blade_engine(device_id);
    struct gpuhist_dri_physical p = physical(device_id, bpp, width, height, 0);
    assert(!gpuhist_trident_3d_plan(&session, &p));
    platform = (struct dri1_dma_platform){.live = live, .context = context, .alloc = allocate, .free = release,
        .copy_from = copy_from, .copy_to = copy_to, .now_us = now, .delay_us = delay, .read32 = read32,
        .write32 = write32, .idle = idle, .publish = publish};
    gpuhist_trident_3d_providers(&session, &platform);   /* the REAL pin/unpin/verify/revoke */
    struct dri1_dma_config c = {.generation = 7, .buffers = 2, .bytes = 65536, .sarea_offset = 4096,
        .sarea_bytes = 616, .register_token = registers, .register_bytes = sizeof(registers),
        .register_handle = 0x1000};
    int opened = dri1_dma_open(&device, &platform, &c);
    if (opened) fprintf(stderr, "dri1_dma_open: %d\n", opened);
    assert(!opened);
    struct dri1_server_config s = {.generation = 7, .owner = 1, .framebuffer = 0xd0000000u,
        .framebuffer_bytes = VRAM, .driver = "trident_dri", .busid = "PCI:1:0:0",
        .auth = auth, .revoke = server_revoke, .reclaim = server_reclaim};
    assert(!dri1_server_bind(&server, &device, &s));
    assert(dri1_server_open(&server, "trident_dri", NULL) > 0);
    assert(!dri1_server_busid(&server, "PCI:1:0:0"));
    assert(!dri1_server_context_create(&server, 17, &m.context));
    int index = -1, bytes = -1;
    drm_dma_t grant = {.request_count = 1, .request_size = 65536, .request_indices = &index, .request_sizes = &bytes};
    assert(!dri1_dma_begin(&device, 17));
    assert(!dri1_dma_grant(&device, &grant) && grant.granted_count == 1 && index == 0);
    assert(!dri1_server_lock(&server, m.context, 0));
}
static void close_core(void)
{
    assert(!dri1_server_preclose(&server));
    assert(!dri1_server_context_destroy(&server, m.context));
    assert(!dri1_server_close(&server));
    assert(!dri1_server_unbind(&server));
    assert(!dri1_dma_close(&device));
    assert(!m.allocations && session.pinned == session.unpinned);
    assert(!gpuhist_trident_3d_release(&session));
}

static int xp_submit(unsigned words)
{
    struct gpuhist_trident_binding b;
    assert(!gpuhist_trident_3d_binding(&session, 17, 7, false, &b));
    struct gpuhist_trident_xp_submission r = {.context = (int)m.context, .index = 0, .words = words};
    int e = gpuhist_trident_xp_dma_submit(&device, 17, &b, &r, session.xp_shift, session.xp_agp);
    assert(!device.submitting);
    return e;
}

static unsigned build_xp(uint32_t *out, unsigned capacity, unsigned target_offset)
{
    const struct gpuhist_trident_layout *l = &session.layout;
    const unsigned cpp = l->cpp, w = session.physical.width, h = session.physical.height;
    struct gpuhist_trident_target t = {.device = session.physical.device, .width = w, .height = h,
        .pitch_pixels = l->pitch / cpp, .cpp = cpp, .offset = target_offset, .depth_offset = l->depth,
        .depth_pitch_pixels = l->pitch / cpp, .framebuffer_bytes = VRAM, .x2 = w, .y2 = h, .depth_cpp = cpp};
    struct gpuhist_trident_xp_state st = {.z_test = 1, .z_write = 1, .z_function = 7};
    const struct gpuhist_trident_vertex v[3] = {{10, 10, .5f, 0xffff0000u}, {300, 20, .5f, 0xff00ff00u},
                                                {40, 220, .5f, 0xff0000ffu}};
    int n = gpuhist_trident_xp_scene_words(&t, &st, v, out, capacity);
    assert(n > 0);
    return (unsigned)n;
}

static void xp_owner(unsigned device_id, unsigned bpp)
{
    static unsigned char vram[VRAM];
    open_core(device_id, bpp, 320, 240);
    memset(&model, 0, sizeof(model));
    memset(vram, 0, sizeof(vram));
    model.vram = vram; model.vram_bytes = VRAM;
    model.bus_view = arena; model.bus_base = BUS_BASE; model.bus_words = ARENA_WORDS;
    uint32_t words[64];
    /* a triangle into the back plane, then one into the front plane */
    unsigned n = build_xp(words, 64, session.layout.back);
    memcpy(device.buffers[0].staging, words, n * 4u);
    assert(!xp_submit(n) && model.kicks == 1 && model.triangles == 1 && model.pixels > 1000);
    assert(model.write_lo >= session.layout.back && model.write_hi <= session.layout.depth + session.layout.buffer_bytes);
    uint32_t px = 0;
    memcpy(&px, vram + session.layout.back + 60u * session.layout.pitch + 60u * session.layout.cpp, session.layout.cpp);
    assert(px);
    /* the vendor padding: 1..4 pad dwords to the next 16 bytes, in the granted buffer itself */
    const uint32_t *buf = device.buffers[0].address;
    unsigned padded = n + 4 - (n & 3);
    for (unsigned i = n; i < padded; ++i) assert(buf[i] == 0xff800000u);
    assert(session.verified == 1 && session.refused == 0 && m.publications >= 2);
    n = build_xp(words, 64, 0);
    memcpy(device.buffers[0].staging, words, n * 4u);
    assert(!xp_submit(n) && model.kicks == 2);
    /* refusals write nothing: a foreign surface, a truncated record, a stream too long for its padding */
    unsigned kicks = model.kicks;
    n = build_xp(words, 64, session.layout.back);
    words[1] = session.layout.depth;      /* colour base onto the depth plane */
    memcpy(device.buffers[0].staging, words, n * 4u);
    assert(xp_submit(n) == -EINVAL && model.kicks == kicks && session.refused == 1);
    n = build_xp(words, 64, session.layout.back);
    memcpy(device.buffers[0].staging, words, n * 4u);
    assert(xp_submit(n - 1) == -EINVAL && model.kicks == kicks);
    assert(xp_submit(65536 / 4 - 3) == -EINVAL && model.kicks == kicks);
    /* bounded single-bit sweep through the provider and the submission: an accepted mutant writes only inside
     * the owned planes */
    unsigned refused = 0, accepted = 0;
    n = build_xp(words, 64, session.layout.back);
    for (unsigned i = 0; i < n; ++i)
        for (unsigned bit = 0; bit < 32; ++bit) {
            uint32_t mutant[64];
            memcpy(mutant, words, n * 4u);
            mutant[i] ^= 1u << bit;
            memcpy(device.buffers[0].staging, mutant, n * 4u);
            model.write_lo = UINT32_MAX; model.write_hi = 0;
            kicks = model.kicks;
            int e = xp_submit(n);
            if (e) { assert(e == -EINVAL && model.kicks == kicks); ++refused; continue; }
            ++accepted;
            assert(model.kicks == kicks + 1);
            assert(model.write_hi == 0 ||
                   (model.write_lo < session.layout.buffer_bytes ? model.write_hi <= session.physical.pitch *
                    session.physical.height : model.write_lo >= session.layout.back &&
                    model.write_hi <= session.layout.depth + session.layout.buffer_bytes));
        }
    assert(refused && accepted);
    /* a stalled engine after the kick: the core is quarantined, the error is a stall */
    n = build_xp(words, 64, session.layout.back);
    memcpy(device.buffers[0].staging, words, n * 4u);
    m.stall = 1;
    m.kicks_before = model.kicks;
    assert(xp_submit(n) == -EBUSY && device.quarantined);
    m.stall = 0;
    printf("Trident XP %04x/%u through the unified owner: provider-verified, padded and kicked from the granted "
           "bus-master buffer, %u refused / %u accepted single-bit mutants, stall quarantines PASS\n",
           device_id, bpp, refused, accepted);
    device.quarantined = false; device.error = 0;
    close_core();
}

static void blade_owner(unsigned device_id, unsigned bpp)
{
    open_core(device_id, bpp, 320, 240);
    const struct gpuhist_trident_layout *l = &session.layout;
    const unsigned cpp = l->cpp;
    struct gpuhist_trident_target t = {.device = device_id, .width = 320, .height = 240, .pitch_pixels = l->pitch / cpp,
        .cpp = cpp, .offset = l->back, .depth_offset = l->depth, .depth_pitch_pixels = l->pitch / cpp,
        .framebuffer_bytes = VRAM, .x2 = 320, .y2 = 240, .depth_cpp = cpp,
        .texture_offset = l->texture, .texture_bytes = l->texture_bytes};
    struct gpuhist_trident_i1_state st = {.z_test = 1, .z_write = 1, .z_function = 3};
    /* larger than the manual's setup limits: sent, as the vendor ICD (lead decision 1) */
    const struct gpuhist_trident_scene_vertex v[3] = {
        {.x = 4, .y = 4, .z = .5f, .argb = 0xffff0000u}, {.x = 300, .y = 10, .z = .5f, .argb = 0xff00ff00u},
        {.x = 20, .y = 230, .z = .5f, .argb = 0xff0000ffu}};
    struct gpuhist_pair packet[64];
    int n = gpuhist_trident_i1_scene_packet(&t, &st, v, packet, 64);
    assert(n > 0);
    struct gpuhist_trident_pair pairs[64];
    for (int i = 0; i < n; ++i) pairs[i] = (struct gpuhist_trident_pair){packet[i].reg, packet[i].value, packet[i].width};
    memcpy(device.buffers[0].staging, pairs, (size_t)n * sizeof(*pairs));
    struct gpuhist_trident_binding b;
    assert(!gpuhist_trident_3d_binding(&session, 17, 7, false, &b));
    struct gpuhist_trident_submission r = {.context = (int)m.context, .index = 0, .pairs = (unsigned)n};
    assert(!gpuhist_trident_dma_submit(&device, 17, &b, &r) && m.blade_writes == (unsigned)n);
    assert(session.verified == 1 && !session.refused);
    pairs[0].value ^= 0x100u;   /* destination off the owned planes: the provider refuses, nothing is written */
    memcpy(device.buffers[0].staging, pairs, (size_t)n * sizeof(*pairs));
    assert(gpuhist_trident_dma_submit(&device, 17, &b, &r) == -EINVAL && m.blade_writes == (unsigned)n);
    assert(session.refused == 1);
    printf("Trident Blade %04x/%u through the unified owner: verify provider admits the vendor-size record, "
           "refuses a foreign destination before any write PASS\n", device_id, bpp);
    close_core();
}

int main(void)
{
    planner();
    xp_owner(0x9910, 32);
    xp_owner(0x8820, 16);
    blade_owner(0x8500, 16);
    blade_owner(0x9880, 32);
    blade_owner(0x8620, 16);
    puts("gpuhist_trident_unified_test PASS");
    return 0;
}
