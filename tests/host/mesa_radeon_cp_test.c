/* SPDX-License-Identifier: MIT
 * fx-gap61 (G5): the transport half of the Linux v4.4 radeon port on a
 * register model: original microcode load, PCI GART and ring setup, CP
 * start/replay/idle/stop per submission, GART heap writes, teardown and
 * restoration of the registers Linux leaves changed, retention after an
 * idle timeout, and the verifier chained to the transport. */
#include "src/kernel/drivers/video/radeon2d/mesa/radeon_mesa.h"
#include "sdk/mesa/drivers/radeon/wire.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { ME_RAM_ADDR = 0x07d4, ME_RAM_DATAH = 0x07dc, ME_RAM_DATAL = 0x07e0, AIC_CNTL = 0x01d0, AIC_PT_BASE = 0x01d8,
       AIC_LO_ADDR = 0x01dc, AIC_HI_ADDR = 0x01e0, RB_BASE = 0x0700, RB_CNTL = 0x0704, RB_RPTR = 0x0710,
       RB_WPTR = 0x0714, CSQ_CNTL = 0x0740, RBBM_STATUS = 0x0e40, MC_FB_LOCATION = 0x0148, MC_AGP_LOCATION = 0x014c,
       AGP_COMMAND = 0x0f60, BUS_CNTL = 0x0030, GEN_INT_CNTL = 0x0040, SURFACE0_INFO = 0x0b0c,
       SURFACE0_LOWER = 0x0b04, SURFACE0_UPPER = 0x0b08, CLOCK_INDEX = 0x0008, CLOCK_DATA = 0x000c };
#define MC 0xe3ffe000u
#define GART 0xe4000000u

struct model {
    uint32_t regs[0x10000 / 4];
    unsigned char pll[32];
    unsigned allocations, dma, microcode, fb_location_writes, wptr_writes, starts, stops;
    uint32_t last_high, last_low, ring_words;
    int busy;
    unsigned char *gart;
    uint32_t gart_bus;
};
static struct model model;
struct radeon_mesa_cp *radeon_test_retained[2]; /* reachable: not a leak */

static void *allocate(void *ctx, size_t n) { (void)ctx; void *p = calloc(1, n); if (p) model.allocations++; return p; }
static void deallocate(void *ctx, void *p) { (void)ctx; if (p) { assert(model.allocations); model.allocations--; free(p); } }
static uint32_t rd(void *ctx, unsigned reg)
{
    (void)ctx;
    assert(reg < sizeof(model.regs) && !(reg & 3u));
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
           "CP start/idle/stop, DMA buffer and GART heap copies, ring wrap, register restoration, timeout retention PASS\n",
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
        memset(model.gart + RADEON_MESA_BUFFERS_OFFSET, 0, 1024);
        struct radeon_mesa_result tr;
        assert(!radeon_mesa_control(v, 0x0e /* DRM_RADEON_TEXTURE */, &tex, sizeof(tex), &tr));
        assert(!memcmp(model.gart + RADEON_MESA_BUFFERS_OFFSET, tex.data, sizeof(tex.data)));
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

int main(void)
{
    setbuf(stdout, NULL);
    lifecycle("R100 (RV200)", 3, 0);
    lifecycle("R200", 5, 1);
    model.dma = 0;
    chain();
    return 0;
}
