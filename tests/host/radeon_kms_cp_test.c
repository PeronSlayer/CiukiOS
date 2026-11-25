/* SPDX-License-Identifier: GPL-2.0-only
 * fx-r300 round 1 host test: the unchanged Linux v6.1.100 radeon units
 * (CP microcode load, ring start and test, IB pool and test, fences, the
 * CS ioctl with the r300_cs_parse checker) on a register/CP/GART model.
 *
 * The model is written from AMD's "R5xx Acceleration" v1.5 (chapter 5,
 * applicable to R3xx/R4xx per its section 1.4): the MicroEngine RAM write
 * protocol (5.12: CP_ME_RAM_ADDR, then DATAH/DATAL pairs, auto-increment),
 * the ring (5.4, RPTR/WPTR in dwords, RB_BUFSZ, the RPTR copy unless
 * RB_NO_UPDATE), the clean-reset RPTR_WR rule (5.8), scratch registers and
 * their write-back qualified by SCRATCH_UMSK (5.9), indirect buffers started
 * by the CP_IB_BUFSZ write (5.10) and the packet formats (chapter 6). The
 * GART lookups follow the table formats the upstream code writes (PCI GART:
 * one 32-bit bus address per 4 KiB page at AIC_PT_BASE; PCIE GART: the
 * rv370 entry format, table in VRAM at PCIE_TX_GART_BASE). The model checks
 * structure (what the CP would fetch and write), not rendering or timing. */
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "radeon_family.h"
#include "ciuki_radeon_kms.h"
#include "radeon_kms_harness.h"

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

/* registers (radeon_reg.h, r300_reg.h of Linux v6.1.100) */
enum {
    PCIE_INDEX = 0x0030, PCIE_DATA = 0x0034, CLOCK_CNTL_INDEX = 0x0008, CLOCK_CNTL_DATA = 0x000c,
    GEN_INT_CNTL = 0x0040, GEN_INT_STATUS = 0x0044, CRTC_GEN_CNTL = 0x0050, CONFIG_MEMSIZE = 0x00f8,
    MEM_CNTL = 0x0140, MC_FB_LOCATION = 0x0148, MC_STATUS = 0x0150, AIC_CNTL = 0x01d0, AIC_PT_BASE = 0x01d8,
    AIC_LO_ADDR = 0x01dc, AIC_HI_ADDR = 0x01e0, CP_RB_BASE = 0x0700, CP_RB_CNTL = 0x0704, CP_RB_RPTR_ADDR = 0x070c,
    CP_RB_RPTR = 0x0710, CP_RB_WPTR = 0x0714, CP_RB_RPTR_WR = 0x071c, CP_IB_BASE = 0x0738, CP_IB_BUFSZ = 0x073c,
    CP_CSQ_CNTL = 0x0740, SCRATCH_UMSK = 0x0770, SCRATCH_ADDR = 0x0774, CP_ME_RAM_ADDR = 0x07d4,
    CP_ME_RAM_DATAH = 0x07dc, CP_ME_RAM_DATAL = 0x07e0, RBBM_STATUS = 0x0e40, DP_BRUSH_FRGD_CLR = 0x147c,
    SCRATCH_REG0 = 0x15e0, GB_PIPE_SELECT = 0x402c, RB3D_COLOR_CHANNEL_MASK = 0x4e0c, RB3D_COLOROFFSET0 = 0x4e28,
    PCIE_TX_GART_CNTL = 0x10, PCIE_TX_GART_BASE = 0x13, PCIE_TX_GART_START_LO = 0x14, PCIE_TX_GART_END_LO = 0x16,
};
#define RB_NO_UPDATE (1u << 27)
#define RB_RPTR_WR_ENA (1u << 31)
#define SW_INT_FIRE (1u << 26)
#define SW_INT_TEST (1u << 25)
#define PACKET0(reg, n) (((uint32_t)(reg) >> 2) | ((uint32_t)(n) << 16))
#define PACKET2 0x80000000u
#define PACKET3(op, n) (0xc0000000u | ((uint32_t)(op) << 8) | ((uint32_t)(n) << 16))
#define NOP 0x10
#define DRAW_VBUF_2 0x34

/* ---- the model ------------------------------------------------------------ */
#define VRAM_BYTES (64u << 20)
#define REG_BYTES 0x10000u
#define DMA_SLOTS 256
static struct {
    uint32_t reg[REG_BYTES / 4];
    uint32_t pcie[256], pll[64];
    uint64_t me_ram[256];
    unsigned me_addr, me_words;
    uint32_t me_hi, rptr;
    uint8_t *vram;
    uint8_t config[256];
    struct { void *cpu; uint64_t bus; size_t bytes; } dma[DMA_SLOTS];
    uint64_t next_bus, clock_us;
    int cp_dead, ib_dead;
    unsigned ring_packets, ib_runs, scratch_writebacks, unmapped, ib_reg_writes, sw_ints;
    unsigned faults, depth;
    char last_fault[160];
} m;
static uint8_t register_window[REG_BYTES];

static void *bus_ptr(uint64_t bus, size_t bytes)
{
    for (unsigned i = 0; i < DMA_SLOTS; i++)
        if (m.dma[i].cpu && bus >= m.dma[i].bus && bus - m.dma[i].bus + bytes <= m.dma[i].bytes)
            return (uint8_t *)m.dma[i].cpu + (bus - m.dma[i].bus);
    return NULL;
}

static void *gpu_ptr(uint64_t addr, size_t bytes)
{
    uint32_t fb = m.reg[MC_FB_LOCATION / 4];
    uint64_t fb_start = (uint64_t)(fb & 0xffff) << 16, fb_end = ((uint64_t)(fb >> 16) << 16) | 0xffff;
    if (addr >= fb_start && addr + bytes - 1 <= fb_end && addr - fb_start + bytes <= VRAM_BYTES)
        return m.vram + (addr - fb_start);
    if ((m.reg[AIC_CNTL / 4] & 1) && addr >= m.reg[AIC_LO_ADDR / 4] && addr <= m.reg[AIC_HI_ADDR / 4]) {
        uint64_t index = (addr - m.reg[AIC_LO_ADDR / 4]) >> 12;
        uint32_t *table = bus_ptr(m.reg[AIC_PT_BASE / 4], (index + 1) * 4);
        if (!table) return NULL;
        return bus_ptr((uint64_t)(table[index] & ~0xfffu) + (addr & 0xfff), bytes);
    }
    if ((m.pcie[PCIE_TX_GART_CNTL] & 1) && addr >= m.pcie[PCIE_TX_GART_START_LO] &&
        addr <= (m.pcie[PCIE_TX_GART_END_LO] | 0xfff)) {
        uint64_t index = (addr - m.pcie[PCIE_TX_GART_START_LO]) >> 12;
        uint32_t base = m.pcie[PCIE_TX_GART_BASE];
        if (base < fb_start || base - fb_start + (index + 1) * 4 > VRAM_BYTES) return NULL;
        uint32_t entry = ((uint32_t *)(m.vram + (base - fb_start)))[index];
        uint64_t page = ((uint64_t)(entry & 0x00fffff0u) << 8) | ((uint64_t)(entry >> 24) << 32);
        return bus_ptr(page + (addr & 0xfff), bytes);
    }
    return NULL;
}

static uint32_t fetch(uint64_t addr)
{
    uint32_t *p = gpu_ptr(addr, 4);
    if (!p) { m.unmapped++; return PACKET2; }
    return *p;
}

static void execute(uint64_t base, uint32_t dwords, uint32_t mask, uint32_t *rptr, uint32_t wptr, bool ring);

/* A register write the CP performs (from the ring or an IB). */
static void cp_write(uint32_t reg, uint32_t value, bool from_ib)
{
    if (reg >= REG_BYTES) return;
    if (from_ib) m.ib_reg_writes++;
    if (reg == GEN_INT_STATUS) { if (value & SW_INT_FIRE) { m.reg[reg / 4] |= SW_INT_TEST; m.sw_ints++; } return; }
    m.reg[reg / 4] = value;
    if (reg >= SCRATCH_REG0 && reg < SCRATCH_REG0 + 32) {
        unsigned n = (reg - SCRATCH_REG0) / 4;
        if (m.reg[SCRATCH_UMSK / 4] & (1u << n)) {
            uint32_t *p = gpu_ptr((uint64_t)m.reg[SCRATCH_ADDR / 4] + 4 * n, 4);
            if (p) { *p = value; m.scratch_writebacks++; } else m.unmapped++;
        }
    }
    if (reg == CP_IB_BUFSZ && !m.ib_dead && m.depth < 2) {
        uint32_t r = 0;
        m.ib_runs++;
        m.depth++;
        execute(m.reg[CP_IB_BASE / 4], value, 0xffffffffu, &r, value, false);
        m.depth--;
    }
}

/* Packets between *rptr and wptr of a stream (chapter 6 formats). */
static void execute(uint64_t base, uint32_t dwords, uint32_t mask, uint32_t *rptr, uint32_t wptr, bool ring)
{
    unsigned guard = 0;
    while (*rptr != wptr && guard++ < (1u << 20)) {
        uint32_t h = fetch(base + 4ull * (*rptr & mask)), type = h >> 30, count = ((h >> 16) & 0x3fff) + 1;
        *rptr = (*rptr + 1) & mask;
        if (ring) m.ring_packets++;
        if (type == 0) {
            uint32_t reg = (h & 0x1fff) << 2;
            bool one = (h >> 15) & 1;
            for (uint32_t i = 0; i < count; i++) {
                uint32_t v = fetch(base + 4ull * (*rptr & mask));
                *rptr = (*rptr + 1) & mask;
                cp_write(one ? reg : reg + 4 * i, v, !ring);
            }
        } else if (type == 1) {
            uint32_t a = fetch(base + 4ull * (*rptr & mask)), b;
            *rptr = (*rptr + 1) & mask;
            b = fetch(base + 4ull * (*rptr & mask));
            *rptr = (*rptr + 1) & mask;
            cp_write((h & 0x7ff) << 2, a, !ring);
            cp_write(((h >> 11) & 0x7ff) << 2, b, !ring);
        } else if (type == 3) {
            *rptr = (*rptr + count) & mask; /* NOP and 3D packets: no register state in the model */
        }
        if (!ring && *rptr >= dwords) break;
    }
}

static void process_ring(void)
{
    if (m.cp_dead || (m.reg[CP_CSQ_CNTL / 4] >> 28) == 0 || m.me_words < 256) return;
    uint32_t cntl = m.reg[CP_RB_CNTL / 4], bufsz = cntl & 0x3f, dwords = 1u << (bufsz + 1);
    execute(m.reg[CP_RB_BASE / 4], dwords, dwords - 1, &m.rptr, m.reg[CP_RB_WPTR / 4] & (dwords - 1), true);
    if (!(m.reg[CP_RB_CNTL / 4] & RB_NO_UPDATE)) {
        uint32_t *p = gpu_ptr(m.reg[CP_RB_RPTR_ADDR / 4] & ~3u, 4);
        if (p) *p = m.rptr; else m.unmapped++;
    }
}

static unsigned reg_read(void *ctx, unsigned reg)
{
    (void)ctx;
    switch (reg) {
    case RBBM_STATUS: return 0x40;             /* 64 free FIFO entries, GUI idle */
    case MC_STATUS: return 1u << 4;            /* R300_MC_IDLE */
    case CP_RB_RPTR: return m.rptr;
    case PCIE_DATA: return m.pcie[m.reg[PCIE_INDEX / 4] & 0xff];
    case CLOCK_CNTL_DATA: return m.pll[m.reg[CLOCK_CNTL_INDEX / 4] & 0x3f];
    default: return reg < REG_BYTES ? m.reg[reg / 4] : 0xffffffffu;
    }
}

static void reg_write(void *ctx, unsigned reg, unsigned value)
{
    (void)ctx;
    if (reg >= REG_BYTES) return;
    switch (reg) {
    case CP_ME_RAM_ADDR: m.me_addr = value; return;
    case CP_ME_RAM_DATAH: m.me_hi = value & 0xff; return;
    case CP_ME_RAM_DATAL: m.me_ram[m.me_addr++ & 255] = (uint64_t)m.me_hi << 32 | value; m.me_words++; return;
    case PCIE_DATA: m.pcie[m.reg[PCIE_INDEX / 4] & 0xff] = value; return;
    case CLOCK_CNTL_DATA: m.pll[m.reg[CLOCK_CNTL_INDEX / 4] & 0x3f] = value; return;
    case GEN_INT_STATUS: m.reg[reg / 4] &= ~value; return; /* write 1 to clear */
    case CP_RB_WPTR:
        m.reg[reg / 4] = value;
        if (m.reg[CP_RB_CNTL / 4] & RB_RPTR_WR_ENA) m.rptr = m.reg[CP_RB_RPTR_WR / 4];
        process_ring();
        return;
    default: m.reg[reg / 4] = value;
    }
}

static unsigned char reg_read8(void *ctx, unsigned reg) { (void)ctx; return ((uint8_t *)m.reg)[reg]; }
static void reg_write8(void *ctx, unsigned reg, unsigned char value) { (void)ctx; ((uint8_t *)m.reg)[reg] = value; }

/* ---- the platform --------------------------------------------------------- */
static unsigned long long live_allocs;
static void *p_alloc(void *ctx, size_t n) { (void)ctx; live_allocs++; return malloc(n); }
static void p_free(void *ctx, void *p) { (void)ctx; if (p) { live_allocs--; free(p); } }
static unsigned long long p_now(void *ctx) { (void)ctx; return m.clock_us; }
static void p_delay(void *ctx, unsigned long us) { (void)ctx; m.clock_us += us; }
static int p_tick(void *ctx) { (void)ctx; m.clock_us += 1000; return 0; }
static void *p_dma_alloc(void *ctx, size_t bytes, unsigned long long *bus)
{
    (void)ctx;
    for (unsigned i = 0; i < DMA_SLOTS; i++)
        if (!m.dma[i].cpu) {
            size_t rounded = (bytes + 4095) & ~(size_t)4095;
            void *p = aligned_alloc(4096, rounded);
            if (!p) return NULL;
            m.dma[i].cpu = p; m.dma[i].bus = m.next_bus; m.dma[i].bytes = rounded;
            m.next_bus += rounded + 4096; /* a hole between allocations */
            *bus = m.dma[i].bus;
            return p;
        }
    return NULL;
}
static void p_dma_free(void *ctx, void *cpu, size_t bytes, unsigned long long bus)
{
    (void)ctx; (void)bytes;
    for (unsigned i = 0; i < DMA_SLOTS; i++)
        if (m.dma[i].cpu == cpu && m.dma[i].bus == bus) { free(cpu); memset(&m.dma[i], 0, sizeof(m.dma[i])); return; }
    fprintf(stderr, "dma_free of an unknown block\n");
    failures++;
}
static unsigned dma_live(void) { unsigned n = 0; for (unsigned i = 0; i < DMA_SLOTS; i++) n += m.dma[i].cpu != NULL; return n; }

static enum { FW_OK, FW_MISSING, FW_ODD } firmware_mode;
static char firmware_last[64];
static int p_firmware(void *ctx, const char *name, const unsigned char **data, size_t *bytes)
{
    (void)ctx;
    snprintf(firmware_last, sizeof(firmware_last), "%s", name);
    if (firmware_mode == FW_MISSING || strncmp(name, "radeon/", 7)) return -2;
    char path[160];
    snprintf(path, sizeof(path), "third_party/linux-firmware/radeon/%s", name + 7);
    FILE *f = fopen(path, "rb");
    if (!f) return -2;
    unsigned char *buf = malloc(4096);
    size_t n = fread(buf, 1, 4096, f);
    fclose(f);
    if (firmware_mode == FW_ODD) n -= 1;
    *data = buf;
    *bytes = n;
    return 0;
}
static void p_firmware_release(void *ctx, const unsigned char *data, size_t bytes) { (void)ctx; (void)bytes; free((void *)data); }
static int p_config(void *ctx, int write, unsigned where, unsigned bytes, unsigned *value)
{
    (void)ctx;
    if (write) memcpy(m.config + where, value, bytes);
    else { *value = 0; memcpy(value, m.config + where, bytes); }
    return 0;
}
static unsigned long p_from_user(void *ctx, void *to, unsigned long long from, unsigned long n)
{ (void)ctx; memcpy(to, (const void *)(uintptr_t)from, n); return 0; }
static unsigned long p_to_user(void *ctx, unsigned long long to, const void *from, unsigned long n)
{ (void)ctx; memcpy((void *)(uintptr_t)to, from, n); return 0; }
static bool verbose;
static void p_vlog(void *ctx, int level, const char *fmt, va_list ap)
{
    (void)ctx;
    if (verbose || level == 0) { fprintf(stderr, "  [linux %d] ", level); vfprintf(stderr, fmt, ap); }
}
static void p_fault(void *ctx, const char *what, const char *file, int line)
{
    (void)ctx;
    m.faults++;
    snprintf(m.last_fault, sizeof(m.last_fault), "%s at %s:%d", what, file, line);
}

#define REG_BASE 0xe9000000ull
#define APER_BASE 0xd0000000ull
static void model_reset(unsigned device, unsigned bus, unsigned family)
{
    uint8_t *vram = m.vram;
    memset(&m, 0, sizeof(m));
    m.vram = vram;
    memset(m.vram, 0, VRAM_BYTES);
    m.next_bus = 0x01000000;
    /* A card the BIOS posted (VBE mode on CRTC 1). */
    m.reg[CRTC_GEN_CNTL / 4] = 1u << 25;            /* RADEON_CRTC_EN */
    m.reg[CONFIG_MEMSIZE / 4] = VRAM_BYTES;
    m.reg[MEM_CNTL / 4] = 1;                        /* 128-bit */
    m.reg[MC_FB_LOCATION / 4] = (uint32_t)(((APER_BASE + VRAM_BYTES - 1) >> 16) << 16 | (APER_BASE >> 16));
    m.reg[GB_PIPE_SELECT / 4] = family >= CHIP_R420 ? (3u << 12) : 0;
    /* PCI configuration space: vendor/device, command (memory, I/O), status
     * with a capability list holding the bus's capability. */
    m.config[0] = 0x02; m.config[1] = 0x10; m.config[2] = (uint8_t)device; m.config[3] = (uint8_t)(device >> 8);
    m.config[4] = 0x03; m.config[6] = 0x10; m.config[0x34] = 0x50;
    m.config[0x50] = bus == RK_BUS_AGP ? 0x02 : bus == RK_BUS_PCIE ? 0x10 : 0x01; m.config[0x51] = 0;
}

static const struct radeon_kms_platform platform = {
    .alloc = p_alloc, .free = p_free, .read = reg_read, .write = reg_write, .read8 = reg_read8, .write8 = reg_write8,
    .now_us = p_now, .delay_us = p_delay, .tick = p_tick, .dma_alloc = p_dma_alloc, .dma_free = p_dma_free,
    .firmware = p_firmware, .firmware_release = p_firmware_release, .config = p_config, .copy_from_user = p_from_user,
    .copy_to_user = p_to_user, .vlog = p_vlog, .fault = p_fault, .register_base = REG_BASE,
    .register_window = register_window, .register_bytes = REG_BYTES,
};

static int init(unsigned device, unsigned bus, struct rk_status *s)
{
    unsigned family = 0, flags = 0;
    if (rk_identify(device, &family, &flags)) return -95;
    model_reset(device, bus, family);
    struct rk_config c = {.device = device, .bus = bus, .aper_base = APER_BASE, .aper_size = VRAM_BYTES,
                          .reg_base = REG_BASE, .reg_size = REG_BYTES, .vram = m.vram, .vram_bytes = VRAM_BYTES};
    return rk_init(&c, s);
}

static int firmware_matches(const char *file)
{
    char path[160];
    snprintf(path, sizeof(path), "third_party/linux-firmware/radeon/%s", file);
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    unsigned char fw[2048];
    size_t n = fread(fw, 1, sizeof(fw), f);
    fclose(f);
    if (n != 2048 || m.me_words != 256) return 0;
    for (unsigned i = 0; i < 256; i++) {
        uint64_t hi = (uint64_t)fw[8 * i] << 24 | fw[8 * i + 1] << 16 | fw[8 * i + 2] << 8 | fw[8 * i + 3];
        uint64_t lo = (uint64_t)fw[8 * i + 4] << 24 | fw[8 * i + 5] << 16 | fw[8 * i + 6] << 8 | fw[8 * i + 7];
        if (m.me_ram[i] != ((hi & 0xff) << 32 | lo)) return 0;
    }
    return 1;
}

static void finish(void)
{
    rk_fini();
    CHECK(rk_live_objects() == 0);
    CHECK(dma_live() == 0);
    CHECK(radeon_kms_unbind() == 0);
    CHECK(radeon_kms_bind(&platform) == 0);
}

/* ---- tests ----------------------------------------------------------------- */
static void test_identity(void)
{
    unsigned accepted = 0, family, flags, per[CHIP_LAST] = {0};
    for (unsigned d = 0; d < 0x10000; d++)
        if (!rk_identify(d, &family, &flags)) { accepted++; per[family]++; }
    CHECK(accepted == 93);
    CHECK(per[CHIP_R300] == 8 && per[CHIP_R350] == 8 && per[CHIP_RV350] == 13 && per[CHIP_RV380] == 15);
    CHECK(per[CHIP_R420] == 15 && per[CHIP_R423] == 22 && per[CHIP_RV410] == 12);
    /* R100/R200 stay with the DRI1 port; IGP and R500 are outside the list. */
    CHECK(rk_identify(0x5144, &family, &flags) != 0); /* R100 QD */
    CHECK(rk_identify(0x514c, &family, &flags) != 0); /* R200 QL */
    CHECK(rk_identify(0x5954, &family, &flags) != 0); /* RS480 IGP (Xpress 200M) */
    CHECK(rk_identify(0x7140, &family, &flags) != 0); /* RV515 */
    CHECK(!rk_identify(0x4e44, &family, &flags) && family == CHIP_R300);
    CHECK(!rk_identify(0x5b60, &family, &flags) && family == CHIP_RV380);
    CHECK(!rk_identify(0x4a49, &family, &flags) && family == CHIP_R420);
    printf("identity: %u admitted IDs (R300 8, R350 8, RV350 13, RV380 15, R420 15, R423 22, RV410 12) PASS\n", accepted);
}

struct board { unsigned device, bus; const char *name, *asic, *firmware; bool pcie_gart; };
static const struct board boards[] = {
    {0x4e44, RK_BUS_AGP, "R300 Radeon 9700 (AGP)", "r300_asic", "R300_cp.bin", false},
    {0x4e48, RK_BUS_AGP, "R350 Radeon 9800 (AGP)", "r300_asic", "R300_cp.bin", false},
    {0x4150, RK_BUS_AGP, "RV350 Radeon 9600 (AGP)", "r300_asic", "R300_cp.bin", false},
    {0x5b60, RK_BUS_PCIE, "RV380 Radeon X300 (PCIe)", "r300_asic_pcie", "R300_cp.bin", true},
    {0x4a49, RK_BUS_AGP, "R420 Radeon X800 (AGP)", "r420_asic", "R420_cp.bin", false},
    {0x5549, RK_BUS_PCIE, "R423 Radeon X800 (PCIe)", "r420_asic", "R420_cp.bin", true},
    {0x5e4b, RK_BUS_PCIE, "RV410 Radeon X700 (PCIe)", "r420_asic", "R420_cp.bin", true},
};

static void test_bringup(const struct board *b)
{
    struct rk_status s;
    struct radeon_kms_counters k;
    int r = init(b->device, b->bus, &s);
    CHECK(r == 0 && s.init == 0);
    CHECK(s.accel_working && s.ring_ready && s.ib_tests == 0);
    CHECK(!strcmp(s.asic, b->asic));
    CHECK(s.gart_pcie == b->pcie_gart);
    if (b->bus == RK_BUS_AGP) CHECK(!(s.flags & 0x00080000u) && (s.flags & 0x00800000u)); /* radeon_agp_disable: PCI GART */
    CHECK(!strncmp(firmware_last, "radeon/", 7) && !strcmp(firmware_last + 7, b->firmware));
    CHECK(firmware_matches(b->firmware));
    CHECK(s.wb_enabled && m.reg[SCRATCH_UMSK / 4] == 0xff && m.reg[SCRATCH_ADDR / 4] == (uint32_t)s.wb_gpu);
    CHECK(m.reg[CP_RB_BASE / 4] == (uint32_t)s.ring_gpu);
    CHECK((m.reg[CP_RB_CNTL / 4] & 0x3f) == 17 && !(m.reg[CP_RB_CNTL / 4] & RB_NO_UPDATE)); /* 1 MiB ring */
    CHECK(m.reg[CP_CSQ_CNTL / 4] == (4u << 28));                                              /* PRIBM_INDBM */
    CHECK(m.config[4] & 4);                                                                   /* bus master */
    CHECK(s.ring_gpu >= s.gtt_start && s.ring_gpu < s.gtt_end);                                /* fetched through the GART */
    CHECK(m.ring_packets > 20 && m.ib_runs >= 1 && m.scratch_writebacks >= 2 && m.unmapped == 0 && m.sw_ints >= 1);
    CHECK(s.last_fence_seq >= 1);
    CHECK(m.reg[SCRATCH_REG0 / 4 + (s.scratch_reg_fence - SCRATCH_REG0) / 4] == (uint32_t)s.last_fence_seq);
    radeon_kms_counters(&k);
    CHECK(k.faults == 0 && m.faults == 0 && k.firmware_loads == 1);
    if (m.faults) fprintf(stderr, "  fault: %s\n", m.last_fault);
    printf("bring-up %s: %s, %s GART, ring %#llx, wb %#llx, ME RAM = %s, %u ring packets, %u IBs, fence %llu, pipes %u PASS\n",
           b->name, s.asic, s.gart_pcie ? "PCIE" : "PCI", s.ring_gpu, s.wb_gpu, b->firmware, m.ring_packets, m.ib_runs,
           s.last_fence_seq, s.num_gb_pipes);
}

static void test_cs(const struct board *b)
{
    struct rk_status s;
    CHECK(init(b->device, b->bus, &s) == 0 && s.accel_working);
    unsigned long long fence0 = s.last_fence_seq;
    unsigned ib0 = m.ib_runs;
    /* 1. An accepted register write (reg_srcs/r300: 0x147C DP_BRUSH_FRGD_CLR). */
    uint32_t ib1[] = {PACKET0(DP_BRUSH_FRGD_CLR, 0), 0x12345678, PACKET2, PACKET2};
    CHECK(rk_cs(ib1, 4, NULL, 0) == 0);
    CHECK(rk_idle(&s) == 0);
    CHECK(m.reg[DP_BRUSH_FRGD_CLR / 4] == 0x12345678 && m.ib_runs == ib0 + 1 && s.last_fence_seq > fence0);
    /* 2. A colour buffer offset relocated by the checker (r300_packet0_check
     *    0x4E28: ib[idx] = idx_value + reloc->gpu_offset). */
    unsigned handle;
    unsigned long long gpu;
    CHECK(rk_bo_create(1u << 20, 0x4 /* RADEON_GEM_DOMAIN_VRAM */, &handle, &gpu) == 0);
    struct rk_reloc relocs[] = {{handle, 0, 0x4, 0}};
    uint32_t ib2[] = {PACKET0(RB3D_COLOROFFSET0, 0), 0x100, PACKET3(NOP, 0), 0};
    CHECK(rk_cs(ib2, 4, relocs, 1) == 0);
    CHECK(rk_idle(&s) == 0);
    CHECK(m.reg[RB3D_COLOROFFSET0 / 4] == (uint32_t)(gpu + 0x100));
    unsigned before = m.ib_runs, writes = m.ib_reg_writes;
    uint32_t ring_base = m.reg[CP_RB_BASE / 4];
    /* 3. Rejections: nothing reaches the CP. */
    uint32_t forbidden[] = {PACKET0(CP_RB_BASE, 0), 0xdead0000};                         /* CP register */
    CHECK(rk_cs(forbidden, 2, NULL, 0) == -22);
    uint32_t noreloc[] = {PACKET0(RB3D_COLOROFFSET0, 0), 0x100, PACKET2, PACKET2};      /* no reloc NOP */
    CHECK(rk_cs(noreloc, 4, relocs, 1) == -22);
    uint32_t badreloc[] = {PACKET0(RB3D_COLOROFFSET0, 0), 0x100, PACKET3(NOP, 0), 4};   /* index past the chunk */
    CHECK(rk_cs(badreloc, 4, relocs, 1) == -22);
    uint32_t draw[] = {PACKET0(RB3D_COLOR_CHANNEL_MASK, 0), 0xf, PACKET3(DRAW_VBUF_2, 0), 0x00010004}; /* no colour buffer */
    CHECK(rk_cs(draw, 4, NULL, 0) == -22);
    uint32_t overrun[] = {PACKET0(DP_BRUSH_FRGD_CLR, 3), 1};                             /* packet past the IB end */
    CHECK(rk_cs(overrun, 2, NULL, 0) == -22);
    struct rk_reloc ghost[] = {{9, 0, 0x4, 0}};
    CHECK(rk_cs(ib2, 4, ghost, 1) == -2);                                                /* unknown handle */
    CHECK(m.ib_runs == before && m.ib_reg_writes == writes && m.reg[CP_RB_BASE / 4] == ring_base);
    /* 4. The device still works after the rejections. */
    uint32_t ib3[] = {PACKET0(DP_BRUSH_FRGD_CLR, 0), 0x0badcafe};
    CHECK(rk_cs(ib3, 2, NULL, 0) == 0 && rk_idle(&s) == 0 && m.reg[DP_BRUSH_FRGD_CLR / 4] == 0x0badcafe);
    struct radeon_kms_counters k;
    radeon_kms_counters(&k);
    CHECK(k.faults == 0 && m.unmapped == 0);
    printf("cs %s: accepted write, relocated colour buffer (%#llx), 6 rejections with no CP effect, fence %llu PASS\n",
           b->name, gpu + 0x100, s.last_fence_seq);
    finish();
}

static void test_failures(void)
{
    struct rk_status s;
    /* No firmware: r100_cp_init_microcode fails, r300_init disables acceleration. */
    firmware_mode = FW_MISSING;
    CHECK(init(0x4e44, RK_BUS_AGP, &s) == 0 && !s.accel_working && !s.ring_ready && m.me_words == 0);
    uint32_t ib[] = {PACKET0(DP_BRUSH_FRGD_CLR, 0), 1};
    CHECK(rk_cs(ib, 2, NULL, 0) == -16); /* radeon_cs_ioctl: -EBUSY without acceleration */
    finish();
    /* A firmware file that is not a multiple of 8 bytes (r100.c "Bogus length"). */
    firmware_mode = FW_ODD;
    CHECK(init(0x5b60, RK_BUS_PCIE, &s) == 0 && !s.accel_working && m.me_words == 0);
    finish();
    firmware_mode = FW_OK;
    /* A CP that never fetches: the ring test fails, everything is released. */
    {
        struct rk_config c = {.device = 0x4a49, .bus = RK_BUS_AGP, .aper_base = APER_BASE, .aper_size = VRAM_BYTES,
                              .reg_base = REG_BASE, .reg_size = REG_BYTES, .vram = m.vram, .vram_bytes = VRAM_BYTES};
        model_reset(0x4a49, RK_BUS_AGP, CHIP_R420);
        m.cp_dead = 1;
        CHECK(rk_init(&c, &s) == 0 && !s.accel_working && !s.ring_ready);
    }
    finish();
    /* The ring works but indirect buffers never run: radeon_ib_ring_tests fails. */
    {
        struct rk_config c = {.device = 0x5549, .bus = RK_BUS_PCIE, .aper_base = APER_BASE, .aper_size = VRAM_BYTES,
                              .reg_base = REG_BASE, .reg_size = REG_BYTES, .vram = m.vram, .vram_bytes = VRAM_BYTES};
        model_reset(0x5549, RK_BUS_PCIE, CHIP_R423);
        m.ib_dead = 1;
        CHECK(rk_init(&c, &s) == 0 && s.ib_tests != 0 && !s.accel_working);
    }
    finish();
    /* An ID outside the list never reaches the module. */
    CHECK(init(0x5144, RK_BUS_AGP, &s) == -95);
    printf("failures: missing firmware, odd firmware, dead CP, dead IB fetch, R100 ID: acceleration off, all released PASS\n");
}

int main(int argc, char **argv)
{
    verbose = argc > 1 && !strcmp(argv[1], "-v");
    setvbuf(stdout, NULL, _IONBF, 0);
    m.vram = aligned_alloc(4096, VRAM_BYTES);
    if (!m.vram || radeon_kms_bind(&platform)) return 2;
    test_identity();
    for (unsigned i = 0; i < sizeof(boards) / sizeof(boards[0]); i++) {
        test_bringup(&boards[i]);
        finish();
    }
    test_cs(&boards[3]); /* RV380, PCIE GART */
    test_cs(&boards[4]); /* R420 AGP board on the PCI GART */
    test_failures();
    CHECK(radeon_kms_unbind() == 0);
    CHECK(live_allocs == 0);
    void *vram = m.vram;
    free(vram);
    if (failures) { fprintf(stderr, "radeon_kms_cp_test: %d failure(s)\n", failures); return 1; }
    printf("radeon_kms_cp_test: PASS\n");
    return 0;
}
