/* SPDX-License-Identifier: MIT
 * fx-gap61 (G5): the transport half of the Linux v4.4 radeon port on a
 * register model: original microcode load, PCI GART and ring setup, CP
 * start/replay/idle/stop per submission, GART heap writes, teardown and
 * restoration of the registers Linux leaves changed, retention after an
 * idle timeout, and the verifier chained to the transport. */
#include "src/kernel/drivers/video/radeon2d/mesa/radeon_mesa.h"
#include "src/kernel/drivers/video/drm/dri1_irq.h"
#include "sdk/mesa/drivers/radeon/wire.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { ME_RAM_ADDR = 0x07d4, ME_RAM_DATAH = 0x07dc, ME_RAM_DATAL = 0x07e0, AIC_CNTL = 0x01d0, AIC_PT_BASE = 0x01d8,
       AIC_LO_ADDR = 0x01dc, AIC_HI_ADDR = 0x01e0, RB_BASE = 0x0700, RB_CNTL = 0x0704, RB_RPTR = 0x0710,
       RB_WPTR = 0x0714, CSQ_CNTL = 0x0740, RBBM_STATUS = 0x0e40, MC_FB_LOCATION = 0x0148, MC_AGP_LOCATION = 0x014c,
       AGP_COMMAND = 0x0f60, BUS_CNTL = 0x0030, GEN_INT_CNTL = 0x0040, SURFACE0_INFO = 0x0b0c,
       SURFACE0_LOWER = 0x0b04, SURFACE0_UPPER = 0x0b08, CLOCK_INDEX = 0x0008, CLOCK_DATA = 0x000c,
       /* fx-legacydrm: Linux v4.4 radeon_drv.h interrupt registers. */
       GEN_INT_STATUS = 0x0044, CRTC_CRNT_FRAME = 0x0214, CRTC2_CRNT_FRAME = 0x0314, LAST_SWI_REG = 0x15ec };
#define CRTC_VBLANK (1u << 0)
#define CRTC2_VBLANK (1u << 9)
#define SW_INT (1u << 25)
#define SW_INT_FIRE (1u << 26)
#define MC 0xe3ffe000u
#define GART 0xe4000000u

struct model {
    uint32_t regs[0x10000 / 4];
    unsigned char pll[32];
    unsigned allocations, dma, microcode, fb_location_writes, wptr_writes, starts, stops, int_acks;
    uint32_t last_high, last_low, ring_words;
    int busy;
    unsigned char *gart;
    uint32_t gart_bus;
    /* fx-legacydrm round 5: a CP that fetches the ring lazily (lazy): it
     * consumes whole packets from rptr when RB_RPTR or RBBM_STATUS is read
     * and it is not stalled, applying the scratch and GEN_INT_STATUS writes
     * of its PACKET0s, as time passing on the real engine. */
    int lazy, stalled;
    uint32_t rptr, consumed;
};
static struct model model;
struct radeon_mesa_cp *radeon_test_retained[3]; /* reachable: not a leak */

static void *allocate(void *ctx, size_t n) { (void)ctx; void *p = calloc(1, n); if (p) model.allocations++; return p; }
static void deallocate(void *ctx, void *p) { (void)ctx; if (p) { assert(model.allocations); model.allocations--; free(p); } }
static void wr(void *ctx, unsigned reg, uint32_t v);
/* One whole packet at rptr, if the writer has committed all of it. */
static int cp_packet(void)
{
    const uint32_t *ring = (const uint32_t *)model.gart, mask = RADEON_MESA_RING_BYTES / 4 - 1;
    uint32_t wptr = model.regs[RB_WPTR / 4] & mask, avail = (wptr - model.rptr) & mask;
    if (!avail) return 0;
    uint32_t h = ring[model.rptr & mask], kind = h >> 30, n = kind == 2 ? 0 : ((h >> 16) & 0x3fffu) + 1;
    if (1 + n > avail) return 0;
    if (kind == 0) {
        unsigned reg = (h & 0x1fffu) * 4;
        for (uint32_t i = 0; i < n; i++) {
            unsigned r = (h & 0x8000u) ? reg : reg + 4 * i;
            uint32_t v = ring[(model.rptr + 1 + i) & mask];
            if ((r >= 0x15e0 && r <= 0x15ec) || r == GEN_INT_STATUS) wr(NULL, r, v);
        }
    }
    model.rptr = (model.rptr + 1 + n) & mask;
    model.consumed += 1 + n;
    return 1;
}
static void cp_consume(uint32_t words)
{
    uint32_t start = model.consumed;
    while (model.consumed - start < words && cp_packet()) {}
}
static uint32_t rd(void *ctx, unsigned reg)
{
    (void)ctx;
    assert(reg < sizeof(model.regs) && !(reg & 3u));
    if (model.lazy && reg == RBBM_STATUS) {
        if (!model.stalled) cp_consume(~0u);
        return model.rptr != (model.regs[RB_WPTR / 4] & (RADEON_MESA_RING_BYTES / 4 - 1)) ? 0x80000000u : 64u;
    }
    if (model.lazy && reg == RB_RPTR) {
        if (!model.stalled) cp_consume(64);
        return model.rptr;
    }
    if (reg == RBBM_STATUS) return model.busy ? 0x80000000u : 64u;
    if (reg == RB_RPTR) return model.busy ? 0 : model.regs[RB_WPTR / 4]; /* instant consumption */
    if (reg == CLOCK_DATA) return model.pll[model.regs[CLOCK_INDEX / 4] & 0x1f];
    return model.regs[reg / 4];
}
static void wr(void *ctx, unsigned reg, uint32_t v)
{
    (void)ctx;
    assert(reg < sizeof(model.regs) && !(reg & 3u));
    if (reg == ME_RAM_DATAH) { model.last_high = v; model.microcode++; }
    if (reg == ME_RAM_DATAL) model.last_low = v;
    if (reg == MC_FB_LOCATION) model.fb_location_writes++;
    if (reg == RB_WPTR) model.wptr_writes++;
    if (reg == CSQ_CNTL) { if (v) model.starts++; else model.stops++; }
    /* fx-legacydrm: GEN_INT_STATUS acknowledges the bits written (the _ACK
     * bits are the status bits) and SW_INT_FIRE raises SW_INT_TEST. */
    if (reg == GEN_INT_STATUS) {
        model.regs[reg / 4] &= ~(v & ~SW_INT_FIRE);
        if (v & SW_INT_FIRE) model.regs[reg / 4] |= SW_INT;
        model.int_acks++;
        return;
    }
    model.regs[reg / 4] = v;
}
static void wr8(void *ctx, unsigned reg, uint8_t v)
{
    (void)ctx;
    assert(reg < sizeof(model.regs));
    ((uint8_t *)model.regs)[reg] = v;
}
static void delay(void *ctx, unsigned us) { (void)ctx; (void)us; }
static void *dma_alloc(void *ctx, uint32_t bytes, uint32_t *bus)
{
    (void)ctx;
    void *p = aligned_alloc(4096, bytes);
    if (!p) return NULL;
    model.dma++;
    *bus = 0x10000000u + model.dma * 0x00200000u;
    if (bytes == RADEON_MESA_GART_BYTES) { model.gart = p; model.gart_bus = *bus; }
    return p;
}
static void dma_free(void *ctx, void *p, uint32_t bytes, uint32_t bus) { (void)ctx; (void)bytes; (void)bus; assert(model.dma); model.dma--; free(p); }
static void barrier(void *ctx) { (void)ctx; }
/* fx-q3cpu round 6: a caller address space of one buffer at 0x1000. */
static unsigned cp_user_reads;
static int cp_user_read(void *ctx, void *dst, uint32_t address, uint32_t bytes)
{
    cp_user_reads++;
    if (address != 0x1000u || bytes > 256) return -14;
    memcpy(dst, ctx, bytes);
    return 0;
}
static const struct radeon_mesa_io io = {.alloc = allocate, .free = deallocate, .read = rd, .write = wr, .write8 = wr8,
    .delay_us = delay, .dma_alloc = dma_alloc, .dma_free = dma_free, .barrier = barrier};

static unsigned char *firmware(const char *name, size_t *bytes)
{
    char path[128];
    snprintf(path, sizeof(path), "third_party/linux-firmware/radeon/%s", name);
    FILE *f = fopen(path, "rb");
    assert(f);
    unsigned char *b = malloc(4096);
    *bytes = fread(b, 1, 4096, f);
    fclose(f);
    assert(*bytes == 2048);
    return b;
}

static void reset_model(void)
{
    memset(&model, 0, sizeof(model));
    model.regs[MC_FB_LOCATION / 4] = MC;
    model.regs[MC_AGP_LOCATION / 4] = 0x12345678u;
    model.regs[AGP_COMMAND / 4] = 0x00000f01u;
    model.regs[BUS_CNTL / 4] = 0x40u; /* BUS_MASTER_DIS as the BIOS leaves it */
    model.regs[GEN_INT_CNTL / 4] = 0x4u;
    model.regs[SURFACE0_INFO / 4] = 0x11u;
    model.regs[SURFACE0_LOWER / 4] = 0x1000u;
    model.regs[SURFACE0_UPPER / 4] = 0x1fffu;
}

static void lifecycle(const char *name, uint32_t family, int r200)
{
    reset_model();
    size_t bytes;
    unsigned char *fw = firmware(r200 ? "R200_cp.bin" : "R100_cp.bin", &bytes);
    struct radeon_mesa_chip chip = {.pci_id = r200 ? 0x514c : 0x5157, .family = family, .r200 = (uint32_t)r200,
                                    .mc_fb_location = MC, .config_aper_size = 0x04000000u};
    /* Wrong microcode class and bad lengths are refused before any access. */
    struct radeon_mesa_chip wrong = chip; wrong.r200 = !r200;
    assert(!radeon_mesa_cp_create(&io, &wrong, fw, bytes) && !radeon_mesa_cp_create(&io, &chip, fw, bytes - 1));
    struct radeon_mesa_cp *cp = radeon_mesa_cp_create(&io, &chip, fw, bytes);
    assert(cp && model.dma == 1);
    assert(!radeon_mesa_cp_begin(cp));
    /* Original microcode loader: 256 big-endian high/low pairs. */
    uint32_t hi = (uint32_t)fw[2040] << 24 | (uint32_t)fw[2041] << 16 | (uint32_t)fw[2042] << 8 | fw[2043];
    uint32_t lo = (uint32_t)fw[2044] << 24 | (uint32_t)fw[2045] << 16 | (uint32_t)fw[2046] << 8 | fw[2047];
    assert(model.microcode == 256 && model.last_high == hi && model.last_low == lo);
    /* New memory map: the memory controller window is never rewritten. */
    assert(!model.fb_location_writes && model.regs[MC_FB_LOCATION / 4] == MC);
    /* Forced PCI GART: translation on, table and range programmed, AGP off. */
    assert((model.regs[AIC_CNTL / 4] & 1u) && model.regs[AIC_PT_BASE / 4]);
    assert(model.regs[AIC_LO_ADDR / 4] == GART && model.regs[AIC_HI_ADDR / 4] == GART + RADEON_MESA_GART_BYTES - 1);
    assert(model.regs[MC_AGP_LOCATION / 4] == 0xffffffc0u && !model.regs[AGP_COMMAND / 4]);
    assert(model.regs[RB_BASE / 4] == GART && !(model.regs[BUS_CNTL / 4] & 0x40u));
    /* GART table entries: one per page of the private allocation. */
    assert(model.regs[CSQ_CNTL / 4] == 0);
    uint32_t words[40];
    for (unsigned i = 0; i < 40; i++) words[i] = 0x80000000u; /* type-2 filler */
    unsigned wptr = model.wptr_writes, stops = model.stops;
    unsigned char texture[256];
    memset(texture, 0xab, sizeof(texture));
    struct radeon_mesa_dma dma = {RADEON_MESA_BUFFERS_OFFSET, texture, sizeof(texture)};
    assert(!radeon_mesa_cp_submit(cp, words, 40, &dma, 1));
    assert(model.wptr_writes > wptr && model.stops == stops + 1 && model.regs[CSQ_CNTL / 4] == 0 && model.starts);
    assert(!memcmp(model.gart + RADEON_MESA_BUFFERS_OFFSET, texture, sizeof(texture)));
    struct radeon_mesa_dma bad = {RADEON_MESA_HEAP_OFFSET, texture, sizeof(texture)};
    assert(radeon_mesa_cp_submit(cp, words, 1, &bad, 1) == -22);
    assert(!radeon_mesa_cp_gart_write(cp, 4096, texture, sizeof(texture)));
    assert(!memcmp(model.gart + RADEON_MESA_HEAP_OFFSET + 4096, texture, sizeof(texture)));
    assert(radeon_mesa_cp_gart_write(cp, RADEON_MESA_HEAP_BYTES - 4, texture, 8) == -22);
    /* fx-q3cpu round 6: CONTROL_REF's GART write reads the caller's range
     * straight into the heap (one copy), with the same bounds. */
    memset(texture, 0x5c, sizeof(texture));
    struct radeon_mesa_user user = {texture, cp_user_read};
    unsigned reads = cp_user_reads;
    assert(!radeon_mesa_cp_gart_write_user(cp, 8192, &user, 0x1000u, sizeof(texture)));
    assert(!memcmp(model.gart + RADEON_MESA_HEAP_OFFSET + 8192, texture, sizeof(texture)) && cp_user_reads == reads + 1);
    assert(radeon_mesa_cp_gart_write_user(cp, RADEON_MESA_HEAP_BYTES - 4, &user, 0x1000u, 8) == -22);
    assert(radeon_mesa_cp_gart_write_user(cp, 0, &user, 0x2000u, 4) == -14 && cp_user_reads == reads + 2);
    /* Ring wrap across many submissions: the original BEGIN_RING waits. */
    for (unsigned i = 0; i < 500; i++) assert(!radeon_mesa_cp_submit(cp, words, 40, NULL, 0));
    /* fx-legacydrm round 3 (lead decision 6): a suspend keeps the transport
     * (client, verifier, GART heap); the original radeon_suspend masks every
     * interrupt; the power loss (modelled: microcode RAM, PCI GART, ring and
     * interrupt registers cleared, bus mastering disabled again) is repaired
     * by radeon_resume + radeon_cp_resume -> radeon_do_resume_cp. */
    {
        model.regs[GEN_INT_CNTL / 4] = 0x0201u;   /* vblank + crtc2 vblank enabled by a client */
        assert(radeon_mesa_cp_resume(cp) == -22);  /* not suspended */
        assert(!radeon_mesa_cp_suspend(cp) && !model.regs[GEN_INT_CNTL / 4] && model.regs[CSQ_CNTL / 4] == 0);
        assert(radeon_mesa_cp_suspend(cp) == -22);
        assert(radeon_mesa_cp_submit(cp, words, 40, NULL, 0) == -11 && !radeon_mesa_cp_idle(cp));
        assert(!radeon_mesa_cp_gart_write(cp, 4096, texture, 16));   /* GART RAM survives: CPU writes allowed */
        unsigned microcode = model.microcode;
        model.regs[AIC_CNTL / 4] = model.regs[AIC_PT_BASE / 4] = model.regs[RB_BASE / 4] = 0;
        model.regs[AIC_LO_ADDR / 4] = model.regs[AIC_HI_ADDR / 4] = model.regs[RB_CNTL / 4] = 0;
        model.regs[RB_WPTR / 4] = model.regs[RB_RPTR / 4] = 0;
        model.regs[BUS_CNTL / 4] = 0x40u;
        model.regs[MC_AGP_LOCATION / 4] = 0x12345678u;
        assert(!radeon_mesa_cp_resume(cp));
        assert(model.microcode == microcode + 256 && model.last_high == hi && model.last_low == lo);
        assert((model.regs[AIC_CNTL / 4] & 1u) && model.regs[AIC_PT_BASE / 4] &&
               model.regs[AIC_LO_ADDR / 4] == GART && model.regs[MC_AGP_LOCATION / 4] == 0xffffffc0u);
        assert(model.regs[RB_BASE / 4] == GART && !(model.regs[BUS_CNTL / 4] & 0x40u) && model.regs[RB_CNTL / 4]);
        /* No interrupt installed: radeon_resume wrote irq_enable_reg (0) and
         * radeon_irq_set_state(SW_INT_ENABLE) only records the bit, as
         * Linux does without dev->irq_enabled. */
        assert(!model.regs[GEN_INT_CNTL / 4]);
        assert(model.regs[CSQ_CNTL / 4] == 0);                         /* engine reset: CP stopped */
        unsigned starts = model.starts;
        assert(!radeon_mesa_cp_submit(cp, words, 40, NULL, 0) && model.starts == starts + 1);
        for (unsigned i = 0; i < 100; i++) assert(!radeon_mesa_cp_submit(cp, words, 40, NULL, 0));
        model.regs[GEN_INT_CNTL / 4] = 0x4u;   /* the owner's value for the restoration check below */
    }
    assert(!radeon_mesa_cp_destroy(cp));
    /* Linux leaves these changed; the desktop owner gets them back. */
    assert(!(model.regs[AIC_CNTL / 4] & 1u) && model.regs[MC_AGP_LOCATION / 4] == 0x12345678u &&
           model.regs[AGP_COMMAND / 4] == 0x00000f01u && model.regs[BUS_CNTL / 4] == 0x40u &&
           model.regs[GEN_INT_CNTL / 4] == 0x4u && model.regs[SURFACE0_INFO / 4] == 0x11u &&
           model.regs[SURFACE0_LOWER / 4] == 0x1000u && model.regs[SURFACE0_UPPER / 4] == 0x1fffu);
    assert(!model.allocations && !model.dma);
    /* A CP that never proves idle keeps running and keeps its pages. */
    cp = radeon_mesa_cp_create(&io, &chip, fw, bytes);
    assert(cp && !radeon_mesa_cp_begin(cp));
    model.busy = 1;
    assert(radeon_mesa_cp_submit(cp, words, 40, NULL, 0) < 0 && model.regs[CSQ_CNTL / 4] != 0);
    assert(radeon_mesa_cp_destroy(cp) == -5 && model.dma == 2); /* GART pages and table */
    assert(radeon_mesa_cp_submit(cp, words, 40, NULL, 0) == -22);
    model.busy = 0;
    radeon_test_retained[r200] = cp; /* the owner's quarantine keeps it for the boot */
    printf("radeon transport %s: original microcode, new-memmap PCI GART, ring/scratch setup, per-submission "
           "CP start/idle/stop, DMA buffer and GART heap copies, ring wrap, suspend/resume through the original "
           "radeon_suspend/radeon_resume/radeon_do_resume_cp (fx-legacydrm round 3), register restoration, timeout retention PASS\n",
           name);
    free(fw);
}

/* Verifier chained to the transport: a CLEAR staged by the original
 * dispatcher lands in the real ring. */
static struct radeon_mesa_cp *chained;
static int submit(void *ctx, const uint32_t *w, unsigned n, const struct radeon_mesa_dma *d, unsigned nd)
{ (void)ctx; return radeon_mesa_cp_submit(chained, w, n, d, nd); }
static int idle(void *ctx) { (void)ctx; return radeon_mesa_cp_idle(chained); }
static int gart_write(void *ctx, uint32_t at, const void *d, uint32_t n) { (void)ctx; return radeon_mesa_cp_gart_write(chained, at, d, n); }

static void chain(void)
{
    reset_model();
    size_t bytes;
    unsigned char *fw = firmware("R100_cp.bin", &bytes);
    struct radeon_mesa_chip chip = {.pci_id = 0x5157, .family = 3, .mc_fb_location = MC, .config_aper_size = 0x04000000u};
    chained = radeon_mesa_cp_create(&io, &chip, fw, bytes);
    assert(chained && !radeon_mesa_cp_begin(chained));
    struct radeon_mesa_config c = {.chip = chip, .width = 64, .height = 64, .color_bits = 32, .depth_bits = 24,
        .heap_first = 0x200000, .heap_bytes = 0x400000, .front = 0x201000, .back = 0x212000, .depth = 0x223000,
        .color_pitch = 256, .depth_pitch = 256, .texture = 0x240000, .texture_bytes = 0x100000};
    struct radeon_mesa_host h = {.alloc = allocate, .free = deallocate, .submit = submit, .idle = idle, .gart_write = gart_write};
    struct radeon_mesa *v = radeon_mesa_create(&h, &c);
    assert(v);
    /* The very first request is a texture upload: its DMA buffer reaches the
     * GART although the original writeback test left 0xdeadbeef in scratch 1. */
    {
        struct { struct cm_radeon_wire w; unsigned char data[1024]; } tex;
        memset(&tex, 0, sizeof(tex));
        tex.w.version = CM_RADEON_WIRE_VERSION;
        uint32_t a[9] = {0xe0000000u + c.texture, 16, 6 /* ARGB8888 */, 256, 1, 0, 0, 256, 1};
        memcpy(tex.w.argument, a, sizeof(a));
        tex.w.payload_bytes = sizeof(tex.data);
        memset(tex.data, 0x3c, sizeof(tex.data));
        /* radeon_freelist_get starts at ++last_buf: buffer 1 of the 4
         * (fx-legacydrm round 5; buffer 0 with the single buffer before). */
        unsigned char *first = model.gart + RADEON_MESA_BUFFERS_OFFSET + 1 * RADEON_MESA_BUFFER_BYTES;
        memset(first, 0, 1024);
        struct radeon_mesa_result tr;
        assert(!radeon_mesa_control(v, 0x0e /* DRM_RADEON_TEXTURE */, &tex, sizeof(tex), &tr));
        assert(!memcmp(first, tex.data, sizeof(tex.data)));
        /* The reply carries the module's SAREA counters (round 5). */
        assert(tr.sarea[1] == 1 && tr.scratch[1] == 1);
    }
    struct { struct cm_radeon_wire w; uint32_t rect[5]; } k;
    memset(&k, 0, sizeof(k));
    k.w.version = CM_RADEON_WIRE_VERSION;
    k.w.argument[0] = 1; /* RADEON_FRONT */
    k.w.argument[1] = 0xff336699u;
    k.w.argument[3] = 0xffffffffu;
    k.w.nbox = 1;
    k.w.boxes[0] = (struct cm_radeon_box){0, 0, 64, 64};
    k.w.payload_bytes = sizeof(k.rect);
    struct radeon_mesa_result r;
    unsigned wptr = model.wptr_writes;
    assert(!radeon_mesa_control(v, 0x08 /* DRM_RADEON_CLEAR */, &k, sizeof(k), &r));
    assert(model.wptr_writes > wptr);
    /* The colour clear is the original 2D PAINT_MULTI into the private front. */
    unsigned found = 0;
    for (unsigned i = 0; i < RADEON_MESA_RING_BYTES / 4; i++) {
        uint32_t x = ((uint32_t *)model.gart)[i];
        if ((x & 0xc000ff00u) == 0xc0009a00u) {
            uint32_t po = ((uint32_t *)model.gart)[i + 2];
            assert(((po & 0x3fffffu) << 10) == 0xe0000000u + c.front);
            assert(((uint32_t *)model.gart)[i + 3] == 0xff336699u);
            found++;
        }
    }
    assert(found == 1);
    struct radeon_mesa_result emitted;
    memset(&k, 0, sizeof(k));
    k.w.version = CM_RADEON_WIRE_VERSION;
    assert(!radeon_mesa_control(v, 0x16 /* DRM_RADEON_IRQ_EMIT */, &k, sizeof(k.w), &emitted) && emitted.value == 1);
    assert(emitted.scratch[3] == 1);
    radeon_mesa_destroy(v);
    assert(!radeon_mesa_cp_destroy(chained));
    assert(!model.allocations && !model.dma);
    free(fw);
    puts("radeon verifier+transport: original CLEAR dispatcher (PAINT_MULTI into the private front) and IRQ_EMIT software-interrupt age replayed through the real ring PASS");
}

/* fx-legacydrm round 5 (design L.9): the asynchronous transport under the
 * verifier, on the lazy CP model. */
static unsigned async_waits[5], async_hung;
static int async_queue(void *ctx, const uint32_t *w, unsigned n, const struct radeon_mesa_dma *d, unsigned nd)
{ (void)ctx; return radeon_mesa_cp_queue(chained, w, n, d, nd); }
/* The platform's ages: read; while short of the target, time passes (the
 * CP runs a slice) unless the engine is hung. */
static int async_ages(void *ctx, uint32_t *scratch, unsigned reg, uint32_t target)
{
    (void)ctx;
    int counted = 0;
    for (unsigned pass = 0;; pass++) {
        int e = radeon_mesa_cp_ages(chained, scratch);
        if (e) return e;
        if (reg >= 4 || scratch[reg] >= target) return 0;
        if (!counted++) async_waits[reg]++;
        if (async_hung || pass > 1000) return -16;
        int stalled = model.stalled;
        model.stalled = 0;
        cp_consume(16);
        model.stalled = stalled;
    }
}
static unsigned pauses, pause_unstall_after;
static int test_pause(void *ctx)
{
    (void)ctx;
    if (++pauses >= pause_unstall_after) model.stalled = 0;
    return pauses > 100;
}
static void async_transport(void)
{
    reset_model();
    model.lazy = 1;
    size_t bytes;
    unsigned char *fw = firmware("R100_cp.bin", &bytes);
    struct radeon_mesa_chip chip = {.pci_id = 0x5157, .family = 3, .mc_fb_location = MC, .config_aper_size = 0x04000000u};
    model.regs[0x15ec / 4] = 4242;   /* LAST_SWI left by an earlier client */
    chained = radeon_mesa_cp_create(&io, &chip, fw, bytes);
    assert(chained && !radeon_mesa_cp_begin(chained) && !radeon_mesa_cp_running(chained));
    /* radeon_test_writeback's 0xdeadbeef in LAST_DISPATCH and the earlier
     * LAST_SWI are cleared at begin (all four ages start at 0). */
    for (unsigned i = 0; i < 4; i++) assert(model.regs[0x15e0 / 4 + i] == 0);
    struct radeon_mesa_config c = {.chip = chip, .width = 64, .height = 64, .color_bits = 32, .depth_bits = 24,
        .heap_first = 0x200000, .heap_bytes = 0x400000, .front = 0x201000, .back = 0x212000, .depth = 0x223000,
        .color_pitch = 256, .depth_pitch = 256, .texture = 0x240000, .texture_bytes = 0x100000};
    struct radeon_mesa_host h = {.alloc = allocate, .free = deallocate, .submit = NULL, .idle = idle,
                                 .gart_write = gart_write, .queue = async_queue, .ages = async_ages};
    assert(!radeon_mesa_create(&h, &c));               /* submit is still required */
    h.submit = submit;
    h.ages = NULL;
    assert(!radeon_mesa_create(&h, &c));               /* queue without ages */
    h.ages = async_ages;
    struct radeon_mesa *v = radeon_mesa_create(&h, &c);
    assert(v);
    memset(async_waits, 0, sizeof(async_waits));
    /* A stalled engine: two CLEARs are queued, the CP started once and kept
     * running, nothing waited for; the reply shows the hardware's
     * LAST_CLEAR (0) and the module's SAREA last_clear (2). */
    model.stalled = 1;
    struct { struct cm_radeon_wire w; uint32_t rect[5]; } k;
    memset(&k, 0, sizeof(k));
    k.w.version = CM_RADEON_WIRE_VERSION;
    k.w.argument[0] = 1; k.w.argument[1] = 0xff336699u; k.w.argument[3] = 0xffffffffu;
    k.w.nbox = 1; k.w.boxes[0] = (struct cm_radeon_box){0, 0, 64, 64}; k.w.payload_bytes = sizeof(k.rect);
    struct radeon_mesa_result r;
    unsigned starts = model.starts, stops = model.stops;
    assert(!radeon_mesa_control(v, 0x08 /* CLEAR */, &k, sizeof(k), &r));
    assert(!radeon_mesa_control(v, 0x08 /* CLEAR */, &k, sizeof(k), &r));
    assert(model.starts == starts + 1 && model.stops == stops && radeon_mesa_cp_running(chained));
    assert(!model.consumed && r.scratch[2] == 0 && r.sarea[2] == 2);
    /* Four textures take the four DMA buffers (1, 2, 3, 0; ages 1-4); the
     * fifth waits until the hardware's LAST_DISPATCH frees buffer 1 (the
     * CP fetched its blit), and lands there. */
    struct { struct cm_radeon_wire w; unsigned char data[1024]; } tex;
    memset(&tex, 0, sizeof(tex));
    tex.w.version = CM_RADEON_WIRE_VERSION;
    uint32_t ta[9] = {0xe0000000u + c.texture, 16, 6 /* ARGB8888 */, 256, 1, 0, 0, 256, 1};
    memcpy(tex.w.argument, ta, sizeof(ta));
    tex.w.payload_bytes = sizeof(tex.data);
    for (unsigned i = 0; i < 4; i++) {
        memset(tex.data, 0x10 + i, sizeof(tex.data));
        assert(!radeon_mesa_control(v, 0x0e /* TEXTURE */, &tex, sizeof(tex), &r));
        assert(r.sarea[1] == i + 1 && r.scratch[1] == 0);
    }
    assert(!model.consumed && !async_waits[1]);
    for (unsigned i = 0; i < 4; i++)
        assert(model.gart[RADEON_MESA_BUFFERS_OFFSET + ((i + 1) % 4) * RADEON_MESA_BUFFER_BYTES] == 0x10 + i);
    memset(tex.data, 0x77, sizeof(tex.data));
    assert(!radeon_mesa_control(v, 0x0e /* TEXTURE */, &tex, sizeof(tex), &r));
    assert(async_waits[1] == 1 && model.regs[0x15e4 / 4] >= 1 && r.sarea[1] == 5);
    assert(model.gart[RADEON_MESA_BUFFERS_OFFSET + 1 * RADEON_MESA_BUFFER_BYTES] == 0x77);
    assert(model.gart[RADEON_MESA_BUFFERS_OFFSET + 2 * RADEON_MESA_BUFFER_BYTES] == 0x11); /* still pending: kept */
    /* IRQ_EMIT on the stalled engine: sequence 1, LAST_SWI still 0; IRQ_WAIT
     * (no interrupt installed) is the polled wait, then the original
     * radeon_irq_wait on the snapshot answers 0. */
    struct radeon_mesa_result emitted;
    memset(&k, 0, sizeof(k));
    k.w.version = CM_RADEON_WIRE_VERSION;
    model.stalled = 1;
    assert(!radeon_mesa_control(v, 0x16 /* IRQ_EMIT */, &k, sizeof(k.w), &emitted) && emitted.value == 1);
    assert(emitted.scratch[3] == 0 && model.regs[0x15ec / 4] == 0);
    k.w.argument[0] = 1;
    assert(!radeon_mesa_control(v, 0x17 /* IRQ_WAIT */, &k, sizeof(k.w), &r));
    assert(async_waits[3] == 1 && r.scratch[3] == 1 && (model.regs[GEN_INT_STATUS / 4] & SW_INT));
    /* A hung engine: the bounded wait fails, nothing is waited for again. */
    k.w.argument[0] = 2;
    async_hung = 1;
    assert(radeon_mesa_control(v, 0x17 /* IRQ_WAIT */, &k, sizeof(k.w), &r) == -16);
    async_hung = 0;
    /* CP_IDLE with a running CP: radeon_do_cp_idle, the CP kept running. */
    model.stalled = 0;
    memset(&k, 0, sizeof(k));
    k.w.version = CM_RADEON_WIRE_VERSION;
    assert(!radeon_mesa_control(v, 0x04 /* CP_IDLE */, &k, sizeof(k.w), &r));
    assert(radeon_mesa_cp_running(chained) && r.scratch[1] == 5 && r.scratch[2] == 2);
    /* Suspend idles and stops the CP and keeps the counters; a power loss
     * clears the scratch registers; resume (radeon_do_resume_cp zeroes
     * 0-2) writes them back. */
    uint32_t before[4];
    assert(!radeon_mesa_cp_ages(chained, before));
    assert(!radeon_mesa_cp_suspend(chained) && !radeon_mesa_cp_running(chained));
    for (unsigned i = 0; i < 4; i++) model.regs[0x15e0 / 4 + i] = 0;
    assert(!radeon_mesa_cp_resume(chained));
    uint32_t after[4];
    assert(!radeon_mesa_cp_ages(chained, after) && !memcmp(before, after, sizeof(after)) && after[1] == 5 && after[3] == 1);
    /* The next request starts the CP again; release idles and stops it. */
    memset(&k, 0, sizeof(k));
    k.w.version = CM_RADEON_WIRE_VERSION;
    k.w.argument[0] = 1; k.w.argument[1] = 0xff000000u; k.w.argument[3] = 0xffffffffu;
    k.w.nbox = 1; k.w.boxes[0] = (struct cm_radeon_box){0, 0, 64, 64}; k.w.payload_bytes = sizeof(k.rect);
    starts = model.starts;
    assert(!radeon_mesa_control(v, 0x08 /* CLEAR */, &k, sizeof(k), &r) && model.starts == starts + 1);
    stops = model.stops;
    assert(!radeon_mesa_cp_release(chained) && !radeon_mesa_cp_running(chained) && model.stops == stops + 1);
    assert(!radeon_mesa_cp_release(chained) && model.stops == stops + 1);   /* nothing retained: no-op */
    struct radeon_mesa_async_stats a;
    radeon_mesa_get_async_stats(v, &a);
    assert(a.buffer_waits == 1 && a.irq_waits == 2 && a.queued >= 8);
    radeon_mesa_destroy(v);
    assert(!radeon_mesa_cp_destroy(chained));
    /* Ring space: a stalled CP and no pause refuses the rest of a request
     * longer than the ring (-EBUSY, broken, retained); the words written
     * never reach the unread head (BEGIN_RING's own wait would have). */
    reset_model();
    model.lazy = 1;
    chained = radeon_mesa_cp_create(&io, &chip, fw, bytes);
    assert(chained && !radeon_mesa_cp_begin(chained));
    unsigned n = RADEON_MESA_RING_BYTES / 4 + 4096;
    uint32_t *filler = malloc(n * 4);
    assert(filler);
    for (unsigned i = 0; i < n; i++) filler[i] = 0x80000000u;   /* CP_PACKET2 */
    model.stalled = 1;
    assert(radeon_mesa_cp_queue(chained, filler, n, NULL, 0) == -16);
    uint32_t wptr = model.regs[RB_WPTR / 4];
    assert(wptr != model.rptr && !model.consumed);
    assert(radeon_mesa_cp_destroy(chained) == -5);   /* broken: everything stays pinned */
    radeon_test_retained[2] = chained;
    /* With the platform's pause the CP drains between waits: accepted. */
    reset_model();
    model.lazy = 1;
    struct radeon_mesa_io paused = io;
    paused.pause = test_pause;
    pauses = 0; pause_unstall_after = 3;
    chained = radeon_mesa_cp_create(&paused, &chip, fw, bytes);
    assert(chained && !radeon_mesa_cp_begin(chained));
    model.stalled = 1;
    assert(!radeon_mesa_cp_queue(chained, filler, n, NULL, 0) && pauses >= 3);
    assert(!radeon_mesa_cp_release(chained) && model.rptr == (model.regs[RB_WPTR / 4] & (RADEON_MESA_RING_BYTES / 4 - 1)));
    assert(!radeon_mesa_cp_destroy(chained));
    free(filler);
    free(fw);
    puts("radeon asynchronous CP (fx-legacydrm round 5): requests queued to the running CP without waiting, one start, "
         "hardware ages beside the SAREA counters, 4 DMA buffers reused by LAST_DISPATCH (fifth waits), IRQ_WAIT polled "
         "on LAST_SWI, hung wait bounded, CP_IDLE keeps the CP, suspend/resume keep the counters, release stops, "
         "ring-space wait bounded (refused without pause, nothing over the unread head) PASS");
}

/* fx-legacydrm: the original radeon_irq.c of the transport on the shared
 * DRI1 core, with a simulated CRTC raising its vblank interrupt every
 * refresh into the register model, and the platform's line binding. */
static struct dri1_device irq_core;
static uint64_t irq_now;
static int irq_attached, irq_attach_error, irq_detach_error;
static unsigned irq_line, irq_lock_depth;
static int ip_attach(void *c, unsigned slot, unsigned irq) { (void)c; (void)slot; if (irq_attach_error) return irq_attach_error; irq_attached = 1; irq_line = irq; return 0; }
static int ip_detach(void *c, unsigned slot, unsigned irq) { (void)c; (void)slot; assert(irq == irq_line); if (irq_detach_error) return irq_detach_error; irq_attached = 0; return 0; }
static uint64_t ip_now(void *c) { (void)c; return irq_now; }
static uint32_t ip_lock(void *c) { (void)c; irq_lock_depth++; return 0; }
static void ip_unlock(void *c, uint32_t f) { (void)c; (void)f; assert(irq_lock_depth); irq_lock_depth--; }
static void ip_wake(void *c, unsigned slot, unsigned q) { (void)c; (void)slot; (void)q; }
/* The interrupt line: the chain callback runs while the source is pending. */
static void line(void)
{
    if (irq_attached && (model.regs[GEN_INT_STATUS / 4] & model.regs[GEN_INT_CNTL / 4]))
        assert(dri1_irq_dispatch(&irq_core));
}
static void crtc_refresh(void)
{
    irq_now += 16667;
    model.regs[CRTC_CRNT_FRAME / 4] = (model.regs[CRTC_CRNT_FRAME / 4] + 1) & 0x1fffffu;
    model.regs[CRTC2_CRNT_FRAME / 4] = (model.regs[CRTC2_CRNT_FRAME / 4] + 1) & 0x1fffffu;
    model.regs[GEN_INT_STATUS / 4] |= CRTC_VBLANK | CRTC2_VBLANK;
    line();
}
static int ip_wait(void *c, unsigned slot, unsigned q, const volatile uint32_t *word, uint32_t seen, uint32_t ms)
{
    (void)c; (void)slot; (void)q;
    assert(!irq_lock_depth);
    uint64_t end = irq_now + (uint64_t)ms * 1000u;
    while (*word == seen && irq_now < end) crtc_refresh();
    return 0;
}
static const struct dri1_platform irq_platform = {NULL, ip_attach, ip_detach, ip_now, ip_lock, ip_unlock, ip_wait, ip_wake};

static void irq_path(void)
{
    reset_model();
    irq_now = 5000000; irq_attached = 0; irq_attach_error = 0; irq_detach_error = 0;
    size_t bytes;
    unsigned char *fw = firmware("R100_cp.bin", &bytes);
    struct radeon_mesa_chip chip = {.pci_id = 0x5157, .family = 3, .mc_fb_location = MC, .config_aper_size = 0x04000000u};
    struct radeon_mesa_cp *cp = radeon_mesa_cp_create(&io, &chip, fw, bytes);
    assert(cp && !radeon_mesa_cp_begin(cp));
    assert(radeon_mesa_cp_irq_install(cp, 11) == -22);           /* no core yet */
    assert(!radeon_mesa_cp_irq(cp) && radeon_mesa_cp_wait_vblank(cp, &(struct dri1_wait_vblank){1, 1, 0, 0}) == -95);
    assert(!radeon_mesa_cp_irq_init(cp, &irq_core, &irq_platform, 0));
    /* radeon_driver_load's drm_vblank_init(dev, 2) chose the CRTC count. */
    assert(irq_core.num_crtcs == 2 && radeon_mesa_cp_irq_init(cp, &irq_core, &irq_platform, 0) == -22);
    /* Stale status from before: radeon_driver_irq_preinstall acknowledges
     * it with all interrupts off; postinstall enables the SW interrupt and
     * sets max_vblank_count (CRTC_CRNT_FRAME's 21 bits). */
    model.regs[GEN_INT_STATUS / 4] = CRTC_VBLANK | SW_INT;
    model.regs[CRTC_CRNT_FRAME / 4] = 0x1ffff0u;
    assert(!radeon_mesa_cp_irq_install(cp, 11));
    assert(irq_attached && irq_line == 11 && radeon_mesa_cp_irq(cp) == 11);
    assert(!(model.regs[GEN_INT_STATUS / 4] & (CRTC_VBLANK | SW_INT)) && model.regs[GEN_INT_CNTL / 4] == SW_INT);
    assert(irq_core.max_vblank_count == 0x1fffffu && irq_core.queues == 1);
    /* Another device's interrupt on the shared line: IRQ_NONE. */
    assert(!dri1_irq_dispatch(&irq_core) && irq_core.stats.unclaimed == 1);
    /* The ring's SW_INT_FIRE (radeon_emit_irq) raises the interrupt; the
     * original handler acknowledges it and wakes swi_queue. */
    uint32_t woken = irq_core.wakes[DRI1_CRTCS];
    wr(NULL, GEN_INT_STATUS, SW_INT_FIRE);
    line();
    assert(irq_core.stats.handled == 1 && !(model.regs[GEN_INT_STATUS / 4] & SW_INT) &&
           irq_core.wakes[DRI1_CRTCS] == woken + 1);
    /* A vblank while vblank interrupts are off: not enabled in GEN_INT_CNTL,
     * the line stays quiet (no dispatch) and the count does not move. */
    uint64_t interrupts = irq_core.stats.interrupts;
    crtc_refresh();
    assert(irq_core.stats.interrupts == interrupts && !irq_core.vblank[0].enabled);
    model.regs[GEN_INT_STATUS / 4] = 0;
    /* drm_wait_vblank_ioctl, relative 2 on CRTC 1: radeon_enable_vblank sets
     * CRTC_VBLANK_MASK, the counter starts from CRTC_CRNT_FRAME and wraps
     * at 21 bits, the reply is the target sequence. */
    struct dri1_wait_vblank w = {DRI1_VBLANK_RELATIVE, 2, 0, 0};
    uint32_t start = model.regs[CRTC_CRNT_FRAME / 4];
    assert(!radeon_mesa_cp_wait_vblank(cp, &w));
    assert(model.regs[GEN_INT_CNTL / 4] == (SW_INT | CRTC_VBLANK) && irq_core.vblank[0].enabled);
    assert(w.sequence == start + 2 && irq_core.stats.vblanks[0] >= 2);
    for (unsigned i = 0; i < 20; i++) crtc_refresh();                 /* across the 21-bit wrap */
    assert(model.regs[CRTC_CRNT_FRAME / 4] < 0x100u);
    w = (struct dri1_wait_vblank){DRI1_VBLANK_RELATIVE, 0, 0, 0};
    assert(!radeon_mesa_cp_wait_vblank(cp, &w) && w.sequence == start + 2 + 20);
    /* CRTC 2 (_DRM_VBLANK_SECONDARY): CRTC2_VBLANK_MASK. */
    w = (struct dri1_wait_vblank){DRI1_VBLANK_RELATIVE | DRI1_VBLANK_SECONDARY, 1, 0, 0};
    assert(!radeon_mesa_cp_wait_vblank(cp, &w) && (model.regs[GEN_INT_CNTL / 4] & CRTC2_VBLANK));
    /* An owner whose register hooks read all ones (no longer valid, or the
     * device gone): IRQ_NONE, nothing acknowledged or counted, so the chain
     * can mask a stuck line instead of passes reported handled forever. */
    uint32_t saved_status = model.regs[GEN_INT_STATUS / 4];
    uint64_t handled = irq_core.stats.handled, vblanks = irq_core.stats.vblanks[0];
    model.regs[GEN_INT_STATUS / 4] = 0xffffffffu;
    assert(!dri1_irq_dispatch(&irq_core) && model.regs[GEN_INT_STATUS / 4] == 0xffffffffu);
    assert(irq_core.stats.handled == handled && irq_core.stats.vblanks[0] == vblanks);
    model.regs[GEN_INT_STATUS / 4] = saved_status;
    /* fx-legacydrm round 3: across a suspend the interrupt stays installed;
     * radeon_suspend masks every source, radeon_resume writes
     * irq_enable_reg back (the SW interrupt and both vblank enables of the
     * waits above), radeon_do_resume_cp's radeon_irq_set_state writes it
     * again; vblank waits work after the resume. */
    {
        uint32_t enabled = model.regs[GEN_INT_CNTL / 4];
        assert(enabled == (SW_INT | CRTC_VBLANK | CRTC2_VBLANK));
        assert(!radeon_mesa_cp_suspend(cp) && !model.regs[GEN_INT_CNTL / 4] && irq_attached);
        crtc_refresh();
        assert(!(model.regs[GEN_INT_CNTL / 4]));
        model.regs[GEN_INT_STATUS / 4] = 0;
        model.regs[0x0700 / 4] = 0;            /* power loss: ring base */
        assert(!radeon_mesa_cp_resume(cp) && model.regs[GEN_INT_CNTL / 4] == enabled && model.regs[0x0700 / 4] == GART);
        w = (struct dri1_wait_vblank){DRI1_VBLANK_RELATIVE, 1, 0, 0};
        uint32_t before = irq_core.stats.vblanks[0];
        assert(!radeon_mesa_cp_wait_vblank(cp, &w) && irq_core.stats.vblanks[0] > before);
    }
    /* Teardown: the original lastclose's radeon_do_cleanup_cp uninstalls the
     * interrupt (all off, the line freed) before the GART goes; the saved
     * GEN_INT_CNTL is restored for the desktop owner afterwards. */
    assert(!radeon_mesa_cp_destroy(cp));
    assert(!irq_attached && !irq_core.irq_enabled && !irq_core.vblank[0].enabled && !irq_core.vblank[1].enabled);
    assert(model.regs[GEN_INT_CNTL / 4] == 0x4u && !model.allocations && !model.dma);
    /* A line the platform cannot attach: the module keeps its no-IRQ path. */
    reset_model();
    cp = radeon_mesa_cp_create(&io, &chip, fw, bytes);
    assert(cp && !radeon_mesa_cp_begin(cp) && !radeon_mesa_cp_irq_init(cp, &irq_core, &irq_platform, 0));
    irq_attach_error = -16;
    assert(radeon_mesa_cp_irq_install(cp, 11) == -16 && !radeon_mesa_cp_irq(cp) && !irq_attached);
    assert(radeon_mesa_cp_wait_vblank(cp, &(struct dri1_wait_vblank){1, 1, 0, 0}) == -95);
    assert(!radeon_mesa_cp_destroy(cp) && !model.allocations && !model.dma);
    irq_attach_error = 0;
    /* A free_irq the platform refuses during the original lastclose: the
     * module's uninstall masked GEN_INT_CNTL, the core no longer enters the
     * transport, which the original cleanup frees as in Linux; the member
     * stays bound until the platform's retry succeeds (dri1_kernel_release). */
    reset_model();
    cp = radeon_mesa_cp_create(&io, &chip, fw, bytes);
    assert(cp && !radeon_mesa_cp_begin(cp) && !radeon_mesa_cp_irq_init(cp, &irq_core, &irq_platform, 0));
    assert(!radeon_mesa_cp_irq_install(cp, 11) && irq_attached);
    irq_detach_error = -22;
    assert(!radeon_mesa_cp_destroy(cp) && !model.allocations && !model.dma);
    assert(irq_attached && irq_core.irq == 11 && irq_core.sources_masked && !irq_core.irq_enabled);
    model.regs[GEN_INT_STATUS / 4] = SW_INT | CRTC_VBLANK;           /* another device's pass on the line */
    assert(!dri1_irq_dispatch(&irq_core));                              /* ASan: the freed transport is never read */
    assert(dri1_irq_detach(&irq_core) == -16 && irq_attached);
    irq_detach_error = 0;
    assert(!dri1_irq_detach(&irq_core) && !irq_attached && !irq_core.irq);
    free(fw);
    puts("radeon interrupt (fx-legacydrm): original radeon_driver_irq_preinstall/postinstall/handler/uninstall, "
         "enable/disable_vblank and get_vblank_counter on the shared DRI1 core; SW interrupt wake, shared-line "
         "IRQ_NONE, all-ones status IRQ_NONE, vblank waits on CRTC 1 and 2 across the 21-bit counter wrap, "
         "uninstall in the original lastclose, refused free_irq (gated member, transport freed, retry), "
         "no-IRQ fallback PASS");
}

/* fx-legacydrm: GETPARAM RADEON_PARAM_IRQ_NR (Linux pdev->irq) is the line
 * the transport installed, 0 without one; Mesa takes its no-IRQ path then. */
static int null_submit(void *c, const uint32_t *w, unsigned n, const struct radeon_mesa_dma *d, unsigned nd)
{ (void)c; (void)w; (void)n; (void)d; (void)nd; return 0; }
static int null_idle(void *c) { (void)c; return 0; }
static int null_gart(void *c, uint32_t at, const void *d, uint32_t n) { (void)c; (void)at; (void)d; (void)n; return 0; }
static void irq_nr(void)
{
    reset_model();
    struct radeon_mesa_chip chip = {.pci_id = 0x5157, .family = 3, .mc_fb_location = MC, .config_aper_size = 0x04000000u};
    struct radeon_mesa_host h = {.alloc = allocate, .free = deallocate, .submit = null_submit, .idle = null_idle,
                                 .gart_write = null_gart};
    for (unsigned want = 0; want <= 16; want += 11) {
        struct radeon_mesa_config c = {.chip = chip, .width = 64, .height = 64, .color_bits = 32, .depth_bits = 24,
            .heap_first = 0x200000, .heap_bytes = 0x400000, .front = 0x201000, .back = 0x212000, .depth = 0x223000,
            .color_pitch = 256, .depth_pitch = 256, .texture = 0x240000, .texture_bytes = 0x100000, .irq = want};
        struct radeon_mesa *v = radeon_mesa_create(&h, &c);
        if (want > 15) { assert(!v); continue; }   /* not a PIC line: refused */
        assert(v);
        struct cm_radeon_wire g;
        memset(&g, 0, sizeof(g));
        g.version = CM_RADEON_WIRE_VERSION;
        g.argument[0] = 5; /* RADEON_PARAM_IRQ_NR */
        struct radeon_mesa_result r;
        assert(!radeon_mesa_control(v, 0x11 /* DRM_RADEON_GETPARAM */, &g, sizeof(g), &r) && r.value == want);
        radeon_mesa_destroy(v);
    }
    assert(!model.allocations);
    puts("radeon GETPARAM IRQ_NR (fx-legacydrm): the transport's installed line, 0 without, line > 15 refused PASS");
}

int main(void)
{
    setbuf(stdout, NULL);
    lifecycle("R100 (RV200)", 3, 0);
    lifecycle("R200", 5, 1);
    model.dma = 0;
    chain();
    irq_path();
    irq_nr();
    async_transport();
    return 0;
}
