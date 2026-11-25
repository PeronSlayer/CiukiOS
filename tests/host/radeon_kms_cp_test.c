/* SPDX-License-Identifier: GPL-2.0-only
 * fx-r300 rounds 1-3 host test: the unchanged Linux v6.1.100 radeon units
 * on a register/CP/GART/BIOS model. Round 3: the units run on the shared
 * Linux DRM layer (src/kernel/drivers/video/linuxdrm: drm_drv/drm_file/
 * drm_ioctl/drm_gem/drm_vma_manager/dma-fence/dma-resv compiled from
 * upstream), the device is bound through the layer (linuxdrm_bind with the
 * module's probe), and the CP hands every register write and type-3 packet
 * to the R300 3D engine model (radeon_kms_r300_model.c), so the Mesa r300
 * triangle streams render pixels after the real radeon_cs_ioctl and
 * r300_cs_parse accepted them. Round 1: CP microcode load, ring start
 * and test, IB pool and test, fences, the CS checker. Round 2: the device
 * loaded through radeon_kms_load (upstream radeon_device_init with the
 * BIOS-table units of decision D4 reading a synthetic COMBIOS or ATOM ROM),
 * every client request a real ioctl through the upstream dispatch, the
 * TTM/GEM adapters (placement, eviction through the upstream blit,
 * delayed destroy), the CPU mappings of decision D3, the interrupt line of
 * decision D5, the GART size of decision D6 and the reset policy of
 * decision D7.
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
 * rv370 entry format, table in VRAM at PCIE_TX_GART_BASE). BITBLT_MULTI
 * (6.2.2.9, the r100_copy_blit TTM move) copies rectangles with the
 * SETTINGS/SETUP_BODY layout of 6.2.2; RBBM_SOFT_RESET clears a hung CP
 * unless the board is set to stay busy (GA_BUSY, r300_asic_reset's failure
 * test). The model checks structure (what the CP would fetch and write),
 * not rendering or timing. */
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "radeon_family.h"
#include "ciuki_radeon_kms.h"
#include "radeon_kms_harness.h"
#include "radeon_kms_r300_model.h"

static int failures;
int rk_trap_failures; /* named trap stubs that ran (radeon_kms_traps.c) */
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
    RBBM_SOFT_RESET = 0x00f0, BIOS_6_SCRATCH = 0x0028, BIOS_7_SCRATCH = 0x002c, CONFIG_APER_SIZE = 0x0108,
    HOST_PATH_CNTL = 0x0130,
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
#define BITBLT_MULTI 0x9b
#define GUI_ACTIVE (1u << 31)
#define GA_BUSY (1u << 26)
#define SOFT_RESET_CP 1u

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
    int cp_dead, ib_dead, cp_hung, reset_fails;
    unsigned ring_packets, ib_runs, scratch_writebacks, unmapped, ib_reg_writes, sw_ints;
    unsigned blits, soft_resets, r3d_unsupported;
    unsigned long long blit_bytes;
    unsigned faults, depth;
    char last_fault[160];
} m;
static uint8_t register_window[REG_BYTES];
static struct r3d *r3d; /* the 3D engine behind the CP (round 3) */
static void *mem_ptr(void *ctx, uint64_t addr, size_t bytes);
static const struct r3d_mem r3d_mem = {NULL, mem_ptr};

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

static void *mem_ptr(void *ctx, uint64_t addr, size_t bytes) { (void)ctx; return gpu_ptr(addr, bytes); }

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
    if (r3d) r3d_write(r3d, reg, value);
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
            /* The packet body as the CP fetches it. */
            static uint32_t body[1u << 16];
            uint32_t op = (h >> 8) & 0xff, n = count < (1u << 16) ? count : (1u << 16);
            for (uint32_t i = 0; i < count; i++) {
                uint32_t v = fetch(base + 4ull * (*rptr & mask));
                *rptr = (*rptr + 1) & mask;
                if (i < n) body[i] = v;
            }
            if (op == BITBLT_MULTI) {
                /* 6.2.2.9: GUI_CONTROL, SETUP_BODY (per its bits 0-3, no brush
                 * for BRUSH_TYPE 15), then (SRC_X|SRC_Y, DST_X|DST_Y, W|H) triples;
                 * X in [31:16], Y in [15:0], W in [29:16], H in [13:0]. */
                uint32_t k = 0, src_po = 0, dst_po = 0;
                uint32_t gui = body[k++];
                if (gui & 1) src_po = body[k++];
                if (gui & 2) dst_po = body[k++];
                if (gui & 4) k++;
                if (gui & 8) k += 2;
                uint32_t bpp = ((gui >> 8) & 0xf) == 6 ? 4 : 2;
                uint64_t src = (uint64_t)(src_po & 0x3fffff) << 10, dst = (uint64_t)(dst_po & 0x3fffff) << 10;
                uint32_t sp = ((src_po >> 22) & 0xff) * 64, dp = ((dst_po >> 22) & 0xff) * 64;
                for (; k + 3 <= n; k += 3) {
                    uint32_t sx = body[k] >> 16, sy = body[k] & 0x3fff, dx = body[k + 1] >> 16, dy = body[k + 1] & 0x3fff;
                    uint32_t w = (body[k + 2] >> 16) & 0x3fff, hgt = body[k + 2] & 0x3fff;
                    for (uint32_t row = 0; row < hgt; row++) {
                        uint8_t *s = gpu_ptr(src + (uint64_t)(sy + row) * sp + sx * bpp, (size_t)w * bpp);
                        uint8_t *d = gpu_ptr(dst + (uint64_t)(dy + row) * dp + dx * bpp, (size_t)w * bpp);
                        if (!s || !d) { m.unmapped++; continue; }
                        memmove(d, s, (size_t)w * bpp);
                        m.blit_bytes += (size_t)w * bpp;
                    }
                    m.blits++;
                }
            } else if (r3d && n == count) {
                /* NOP and the 3D packets: the 3D engine model (round 3). */
                if (r3d_packet3(r3d, op, body, n, &r3d_mem) < 0) m.r3d_unsupported++;
            }
        }
        if (!ring && *rptr >= dwords) break;
    }
}

static void process_ring(void)
{
    if (m.cp_dead || m.cp_hung || (m.reg[CP_CSQ_CNTL / 4] >> 28) == 0 || m.me_words < 256) return;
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
    case RBBM_STATUS:                          /* 64 free FIFO entries; GUI idle unless hung */
        return 0x40 | (m.cp_hung ? GUI_ACTIVE : 0) | (m.reset_fails ? GA_BUSY | GUI_ACTIVE : 0);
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
    case RBBM_SOFT_RESET:
        m.reg[reg / 4] = value;
        if ((value & SOFT_RESET_CP) && !m.reset_fails) { m.cp_hung = 0; m.rptr = 0; m.soft_resets++; }
        return;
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
{ (void)ctx; if (!n) return 0; if (!from) return n; memcpy(to, (const void *)(uintptr_t)from, n); return 0; }
static unsigned long p_to_user(void *ctx, unsigned long long to, const void *from, unsigned long n)
{ (void)ctx; if (!n) return 0; if (!to) return n; memcpy((void *)(uintptr_t)to, from, n); return 0; }
static bool verbose;
static void p_log(void *ctx, const char *line)
{
    (void)ctx;
    /* The layer's bounded records (printk levels in the text); errors and
     * the layer's own BUG/WARN records always, the rest with -v. */
    if (verbose || strstr(line, "BUG") || strstr(line, "WARN") || strstr(line, "<3>") || strstr(line, "error"))
        fprintf(stderr, "  [linux] %s\n", line);
}
static void p_fault(void *ctx, const char *what, const char *file, int line)
{
    (void)ctx;
    m.faults++;
    snprintf(m.last_fault, sizeof(m.last_fault), "%s at %s:%d", what, file, line);
}

static uint8_t rom_image[65536];
static size_t rom_bytes;
static unsigned rom_maps;
static int p_rom(void *ctx, const unsigned char **data, size_t *bytes)
{
    (void)ctx;
    if (!rom_bytes) return -2;
    rom_maps++;
    *data = rom_image;
    *bytes = rom_bytes;
    return 0;
}
static void p_rom_release(void *ctx, const unsigned char *data, size_t bytes) { (void)ctx; (void)data; (void)bytes; }

/* Decision D5: a line the test raises when the model fired SW_INT. */
static struct { int enabled, fail, claimed, released; unsigned line; int (*handler)(void *); void *arg; unsigned delivered; } irq;
static int p_irq_claim(void *ctx, unsigned line, int (*handler)(void *), void *arg)
{
    (void)ctx;
    if (irq.fail) return -16;
    irq.claimed = 1; irq.line = line; irq.handler = handler; irq.arg = arg;
    return 0;
}
static void p_irq_release(void *ctx, unsigned line) { (void)ctx; if (line == irq.line) { irq.claimed = 0; irq.released++; } }
static void raise_line(void) { if (irq.claimed && (m.reg[GEN_INT_STATUS / 4] & SW_INT_TEST)) irq.delivered += (unsigned)irq.handler(irq.arg); }

/* Decision D3: revokes the module asks for. */
static struct { unsigned count; unsigned long long last_offset; void *last_client; } revoked;
static void p_unmap_client(void *ctx, void *client, unsigned long long offset, unsigned pages)
{ (void)ctx; (void)pages; revoked.count++; revoked.last_offset = offset; revoked.last_client = client; }

#define REG_BASE 0xe9000000ull
#define APER_BASE 0xd0000000ull
static void model_reset(unsigned device, unsigned bus, unsigned family)
{
    uint8_t *vram = m.vram;
    memset(&m, 0, sizeof(m));
    m.vram = vram;
    memset(m.vram, 0, VRAM_BYTES);
    if (r3d) r3d_reset(r3d);
    m.next_bus = 0x01000000;
    /* A card the BIOS posted (VBE mode on CRTC 1). */
    m.reg[CRTC_GEN_CNTL / 4] = 1u << 25;            /* RADEON_CRTC_EN */
    m.reg[CONFIG_MEMSIZE / 4] = VRAM_BYTES;
    m.reg[MEM_CNTL / 4] = 1;                        /* 128-bit */
    /* Two apertures of half the BAR each, both enabled by the BIOS
     * (r100_get_accessible_vram: CONFIG_APER_SIZE, HDP_APER_CNTL). */
    m.reg[CONFIG_APER_SIZE / 4] = VRAM_BYTES / 2;
    m.reg[HOST_PATH_CNTL / 4] = 1u << 23;
    m.reg[MC_FB_LOCATION / 4] = (uint32_t)(((APER_BASE + VRAM_BYTES - 1) >> 16) << 16 | (APER_BASE >> 16));
    m.reg[GB_PIPE_SELECT / 4] = family >= CHIP_R420 ? (3u << 12) : 0;
    /* PCI configuration space: vendor/device, command (memory, I/O), status
     * with a capability list holding the bus's capability. */
    m.config[0] = 0x02; m.config[1] = 0x10; m.config[2] = (uint8_t)device; m.config[3] = (uint8_t)(device >> 8);
    m.config[4] = 0x03; m.config[6] = 0x10; m.config[0x34] = 0x50;
    m.config[0x50] = bus == RK_BUS_AGP ? 0x02 : bus == RK_BUS_PCIE ? 0x10 : 0x01; m.config[0x51] = 0;
    m.config[8] = 0x01;                              /* revision */
    /* The scratch registers as the VGA BIOS leaves them. */
    m.reg[BIOS_6_SCRATCH / 4] = 0x00000005;
    m.reg[BIOS_7_SCRATCH / 4] = 0x00000000;
}

/* ---- synthetic VGA BIOS images ----------------------------------------------
 * COMBIOS (radeon_bios.c radeon_get_bios, radeon_combios.c): signature, the
 * PCI data structure (code type 0 = x86 at +0x14), the header pointer at
 * 0x48 (header +4 neither "ATOM" nor "MOTA"), the header size at +6 and the
 * PLL information table at header +0x30 (combios_get_table_offset,
 * radeon_combios_get_clock_info offsets). ATOM (atom.c atom_parse,
 * atom.h): " 761295520" at 0x30, the ROM header at 0x48 with "ATOM" at +4,
 * the command and data master tables (all entries 0) and an empty IIO
 * program, so radeon_atombios_init succeeds and every table lookup falls
 * back as upstream does on a BIOS without that table. */
static void put16(unsigned off, unsigned v) { rom_image[off] = (uint8_t)v; rom_image[off + 1] = (uint8_t)(v >> 8); }
static void put32(unsigned off, unsigned v) { put16(off, v & 0xffff); put16(off + 2, v >> 16); }
#define COMBIOS_SCLK 32500u /* 325 MHz in 10 kHz units */
#define COMBIOS_MCLK 31000u
static void make_rom(int atom)
{
    memset(rom_image, 0, sizeof(rom_image));
    rom_bytes = 0x10000;
    rom_image[0] = 0x55; rom_image[1] = 0xaa; rom_image[2] = 0x80;
    put16(0x18, 0x60); memcpy(rom_image + 0x60, "PCIR", 4); rom_image[0x60 + 0x14] = 0;
    memcpy(rom_image + 0x30, " 761295520", 10);
    put16(0x48, 0x100);
    if (!atom) {
        rom_image[0x100 + 6] = 0x80;                 /* header size */
        put16(0x100 + 0x30, 0x200);                  /* PLL info table */
        rom_image[0x200] = 9;                        /* table revision */
        put16(0x200 + 0x8, COMBIOS_MCLK); put16(0x200 + 0xa, COMBIOS_SCLK);
        put16(0x200 + 0xe, 2700); put16(0x200 + 0x10, 12); put32(0x200 + 0x12, 20000); put32(0x200 + 0x16, 35000);
        put16(0x200 + 0x1a, 2700); put16(0x200 + 0x1c, 12); put32(0x200 + 0x1e, 20000); put32(0x200 + 0x22, 35000);
        put16(0x200 + 0x26, 2700); put16(0x200 + 0x28, 12); put32(0x200 + 0x2a, 20000); put32(0x200 + 0x2e, 35000);
    } else {
        memcpy(rom_image + 0x104, "ATOM", 4);
        put16(0x100 + 0x10, 0x180);                  /* ATOM_ROM_MSG_PTR */
        memcpy(rom_image + 0x180, "CIUKI TEST ATOM", 15);
        put16(0x100 + 0x1e, 0x300);                  /* command master table */
        put16(0x100 + 0x20, 0x400);                  /* data master table */
        put16(0x300, 4 + 2 * 81); put16(0x400, 4 + 2 * 34);
        put16(0x400 + 0x32, 0x500);                  /* IndirectIOAccess: empty program */
        rom_image[0x500] = 0;
    }
}

static struct radeon_kms_platform platform = {
    .alloc = p_alloc, .free = p_free, .read = reg_read, .write = reg_write, .read8 = reg_read8, .write8 = reg_write8,
    .now_us = p_now, .delay_us = p_delay, .tick = p_tick, .dma_alloc = p_dma_alloc, .dma_free = p_dma_free,
    .firmware = p_firmware, .firmware_release = p_firmware_release, .config = p_config, .copy_from_user = p_from_user,
    .copy_to_user = p_to_user, .log = p_log, .fault = p_fault, .register_base = REG_BASE,
    .register_window = register_window, .register_bytes = REG_BYTES,
    .aperture_base = APER_BASE, .aperture_bytes = VRAM_BYTES, .rom = p_rom, .rom_release = p_rom_release,
    .unmap_client = p_unmap_client,
};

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

/* ---- the device through the CiukiOS seam ------------------------------------ */
#define GEM_DOMAIN_CPU 0x1
#define GEM_DOMAIN_GTT 0x2
#define GEM_DOMAIN_VRAM 0x4
#define TTM_PL_TT 1
#define TTM_PL_VRAM 2
#define INFO_DEVICE_ID 0x00
#define INFO_NUM_GB_PIPES 0x01
#define INFO_ACCEL_WORKING2 0x05
#define INFO_VRAM_USAGE 0x1e
#define INFO_GTT_USAGE 0x1f
#define CLIENT_A ((void *)0x1a)

static struct radeon_kms_params params(void)
{
    struct radeon_kms_params p;
    radeon_kms_default_params(&p);
    return p;
}

static int load_with(unsigned device, unsigned bus, int atom, const struct radeon_kms_params *p)
{
    unsigned family = 0, flags = 0;
    if (rk_identify(device, &family, &flags)) return -95;
    model_reset(device, bus, family);
    make_rom(atom);
    struct radeon_kms_identity id = {.device = device, .irq = 11,
                                     .bar = {APER_BASE, 0xd000, REG_BASE}, .bar_bytes = {VRAM_BYTES, 256, REG_BYTES}};
    return radeon_kms_load(&id, p);
}

static int load(unsigned device, unsigned bus, int atom)
{
    struct radeon_kms_params p = params();
    return load_with(device, bus, atom, &p);
}

static void unload_and_check(void)
{
    struct radeon_kms_status st;
    CHECK(radeon_kms_unload() == 0);
    radeon_kms_status(&st);
    CHECK(!st.loaded && st.bo_live == 0 && st.bo_delayed == 0 && st.maps_live == 0 && st.tt_pool_pages == 0);
    if (st.bo_live || st.bo_delayed) fprintf(stderr, "  leak: %llu objects, %llu delayed\n", st.bo_live, st.bo_delayed);
    CHECK(dma_live() == 0);
    CHECK(radeon_kms_unbind() == 0);
    CHECK(radeon_kms_bind(&platform) == 0);
}

static unsigned long long s_vram_start(void)
{
    struct rk_status s;
    return rk_status(&s) ? 0 : s.vram_start;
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
    CHECK(rk_identify(0x5144, &family, &flags) != 0); /* R100 QD */
    CHECK(rk_identify(0x514c, &family, &flags) != 0); /* R200 QL */
    CHECK(rk_identify(0x5954, &family, &flags) != 0); /* RS480 IGP (Xpress 200M) */
    CHECK(rk_identify(0x7140, &family, &flags) != 0); /* RV515 */
    CHECK(!rk_identify(0x4e44, &family, &flags) && family == CHIP_R300);
    CHECK(!rk_identify(0x5b60, &family, &flags) && family == CHIP_RV380);
    CHECK(!rk_identify(0x4a49, &family, &flags) && family == CHIP_R420);
    CHECK(!rk_identify(0x5d52, &family, &flags) && family == CHIP_R423); /* X850 XT (decision D1) */
    printf("identity: %u admitted IDs (R300 8, R350 8, RV350 13, RV380 15, R420 15, R423 22, RV410 12) PASS\n", accepted);
}

struct board { unsigned device, bus; int atom; const char *name, *asic, *firmware; bool pcie_gart; };
static const struct board boards[] = {
    {0x4e44, RK_BUS_AGP, 0, "R300 Radeon 9700 (AGP, COMBIOS)", "r300_asic", "R300_cp.bin", false},
    {0x4e48, RK_BUS_AGP, 0, "R350 Radeon 9800 (AGP, COMBIOS)", "r300_asic", "R300_cp.bin", false},
    {0x4150, RK_BUS_AGP, 0, "RV350 Radeon 9600 (AGP, COMBIOS)", "r300_asic", "R300_cp.bin", false},
    {0x5b60, RK_BUS_PCIE, 0, "RV380 Radeon X300 (PCIe, COMBIOS)", "r300_asic_pcie", "R300_cp.bin", true},
    {0x4a49, RK_BUS_AGP, 0, "R420 Radeon X800 (AGP, COMBIOS)", "r420_asic", "R420_cp.bin", false},
    {0x5549, RK_BUS_PCIE, 1, "R423 Radeon X800 (PCIe, ATOM)", "r420_asic", "R420_cp.bin", true},
    {0x5e4b, RK_BUS_PCIE, 1, "RV410 Radeon X700 (PCIe, ATOM)", "r420_asic", "R420_cp.bin", true},
};

static void test_bringup(const struct board *b)
{
    struct rk_status s;
    struct radeon_kms_status st;
    struct radeon_kms_counters k;
    int r = load(b->device, b->bus, b->atom);
    CHECK(r == 0);
    CHECK(rk_status(&s) == 0);
    radeon_kms_status(&st);
    CHECK(st.loaded && st.accel_working && !st.quarantined);
    CHECK(s.accel_working && s.ring_ready && s.irq_installed);
    CHECK(!strcmp(s.asic, b->asic));
    CHECK(s.gart_pcie == b->pcie_gart);
    if (b->bus == RK_BUS_AGP) CHECK(!(s.flags & 0x00080000u) && (s.flags & 0x00800000u)); /* radeon_agp_disable: PCI GART */
    /* Decision D4: the BIOS-table units ran on the ROM the platform served. */
    CHECK(rom_maps >= 1 && s.have_bios && s.is_atom_bios == b->atom);
    if (!b->atom) CHECK(s.default_sclk == COMBIOS_SCLK && s.default_mclk == COMBIOS_MCLK); /* COMBIOS PLL table */
    CHECK(m.reg[BIOS_7_SCRATCH / 4] != 0 || b->atom); /* COMBIOS: RADEON_DRV_LOADED */
    /* Decision D6: 64 MiB of GART by default (radeon.gartsize). */
    CHECK(s.gtt_size == 64ull << 20 && st.gtt_bytes == 64ull << 20 && s.gtt_end - s.gtt_start + 1 == 64ull << 20);
    /* The VRAM objects the kernel itself allocates lie inside the 3D heap. */
    CHECK(s.stolen_vga_offset >= st.heap_first && s.stolen_vga_offset < st.heap_end);
    if (b->pcie_gart) CHECK(s.gart_table_offset >= st.heap_first && s.gart_table_offset < st.heap_end);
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
    CHECK(!st.irq_line_claimed); /* no claim service: polled delivery (D5 fallback) */
    radeon_kms_counters(&k);
    CHECK(k.faults == 0 && m.faults == 0 && k.firmware_loads == 1);
    if (m.faults) fprintf(stderr, "  fault: %s\n", m.last_fault);
    printf("bring-up %s: %s, %s BIOS, %s GART %llu MiB, ring %#llx, heap [%#llx,%#llx), sclk %u, fence %llu, pipes %u PASS\n",
           b->name, s.asic, s.is_atom_bios ? "ATOM" : "COM", s.gart_pcie ? "PCIE" : "PCI", s.gtt_size >> 20, s.ring_gpu,
           st.heap_first, st.heap_end, s.default_sclk, s.last_fence_seq, s.num_gb_pipes);
    unload_and_check();
    /* Unload gives the VGA BIOS its scratch registers back. */
    CHECK(m.reg[BIOS_6_SCRATCH / 4] == 0x5 && m.reg[BIOS_7_SCRATCH / 4] == 0);
}

/* GEM and CS end to end through the upstream ioctls. */
static void test_gem(const struct board *b)
{
    struct radeon_kms_file *f = NULL, *g = NULL;
    struct radeon_kms_mapping map;
    unsigned long long v, gart, vram, visible, off_vram, off_gtt, gpu;
    unsigned h_vram = 0, h_gtt = 0, mem, dom;
    int major, minor, patch, pinned;
    char name[16];
    CHECK(load(b->device, b->bus, b->atom) == 0);
    CHECK(radeon_kms_open(CLIENT_A, &f) == 0 && f);
    CHECK(rk_version(f, &major, &minor, &patch, name, sizeof(name)) == 0 && major == 2 && minor == 50 && !strcmp(name, "radeon"));
    CHECK(rk_info(f, INFO_DEVICE_ID, &v) == 0 && v == b->device);
    CHECK(rk_info(f, INFO_ACCEL_WORKING2, &v) == 0 && v == 1);
    CHECK(rk_info(f, INFO_NUM_GB_PIPES, &v) == 0 && v >= 1);
    CHECK(rk_gem_info(f, &gart, &vram, &visible) == 0 && gart <= 64ull << 20 && vram > 0 && vram <= VRAM_BYTES);
    /* Objects: VRAM and GTT. */
    CHECK(rk_gem_create(f, 256 * 1024, GEM_DOMAIN_VRAM, 0, &h_vram) == 0 && h_vram == 1);
    CHECK(rk_gem_create(f, 64 * 1024, GEM_DOMAIN_GTT, 0, &h_gtt) == 0 && h_gtt == 2);
    CHECK(rk_bo_where(f, h_vram, &mem, &gpu, &pinned) == 0 && mem == TTM_PL_VRAM && !pinned);
    CHECK(rk_bo_where(f, h_gtt, &mem, &gpu, &pinned) == 0 && mem == TTM_PL_TT);
    /* Decision D3: a GTT object maps its own pages; the GPU sees them
     * through the GART at the object's address. */
    CHECK(rk_gem_mmap(f, h_gtt, &off_gtt) == 0 && off_gtt >= 0x10000000ull);
    CHECK(radeon_kms_map(f, off_gtt, 64 * 1024, &map) == 0 && map.kernel && map.pages == 16 && map.writable);
    memset(map.kernel, 0xa5, 64 * 1024);
    CHECK(gpu_ptr(gpu, 4096) == map.kernel && gpu_ptr(gpu + 15 * 4096, 4096) == (uint8_t *)map.kernel + 15 * 4096);
    /* A VRAM object moves to GTT when mapped (no aperture for clients). */
    CHECK(rk_gem_mmap(f, h_vram, &off_vram) == 0);
    unsigned blits0 = m.blits;
    CHECK(radeon_kms_map(f, off_vram, 256 * 1024, &map) == 0 && map.pages == 64);
    CHECK(rk_bo_where(f, h_vram, &mem, &gpu, &pinned) == 0 && mem == TTM_PL_TT && m.blits > blits0); /* upstream blit move */
    for (unsigned i = 0; i < 256 * 1024; i += 4) ((uint32_t *)map.kernel)[i / 4] = 0xc0de0000u + i;
    /* A CS that wants it in VRAM moves it back: the client's mapping is revoked. */
    unsigned rev0 = revoked.count;
    struct rk_reloc relocs[] = {{h_vram, 0, GEM_DOMAIN_VRAM, 0}};
    uint32_t ib[] = {PACKET0(RB3D_COLOROFFSET0, 0), 0x100, PACKET3(NOP, 0), 0};
    CHECK(rk_cs(f, ib, 4, relocs, 1) == 0);
    CHECK(rk_gem_wait_idle(f, h_vram) == 0);
    CHECK(rk_bo_where(f, h_vram, &mem, &gpu, &pinned) == 0 && mem == TTM_PL_VRAM);
    CHECK(revoked.count == rev0 + 1 && revoked.last_offset == off_vram && revoked.last_client == CLIENT_A);
    CHECK(m.reg[RB3D_COLOROFFSET0 / 4] == (uint32_t)(gpu + 0x100));
    {   /* the data followed the object through both moves (GPU blits) */
        uint32_t *vr = gpu_ptr(gpu, 256 * 1024);
        int same = vr != NULL;
        for (unsigned i = 0; same && i < 256 * 1024; i += 4) same = vr[i / 4] == 0xc0de0000u + i;
        CHECK(same);
    }
    CHECK(rk_gem_busy(f, h_vram, &dom) == 0 && dom == GEM_DOMAIN_VRAM);
    CHECK(rk_gem_set_domain(f, h_gtt, GEM_DOMAIN_GTT, 0) == 0);
    CHECK(rk_info(f, INFO_VRAM_USAGE, &v) == 0 && v >= 256 * 1024);
    CHECK(rk_info(f, INFO_GTT_USAGE, &v) == 0 && v >= 64 * 1024);
    /* Another client cannot map this client's object. */
    CHECK(radeon_kms_open((void *)0x2b, &g) == 0);
    CHECK(radeon_kms_map(g, off_gtt, 4096, &map) == -13);  /* -EACCES: drm_vma_node_is_allowed */
    unsigned hg;
    CHECK(rk_gem_create(g, 4096, GEM_DOMAIN_GTT, 0, &hg) == 0 && hg == 1); /* handles are per client */
    radeon_kms_close(g);
    /* Refusals. */
    CHECK(rk_gem_userptr(f) == -95);      /* GEM_USERPTR: no MMU notifier */
    CHECK(rk_gem_flink(f, h_gtt) == -95); /* global names */
    CHECK(rk_prime_export(f, h_gtt) == -95);
    CHECK(rk_cp_init(f) == -13);          /* DRM_ROOT_ONLY */
    /* Round 3: clients are render-minor files of the layer, so upstream
     * drm_ioctl_permit answers a DRI1 number without DRM_RENDER_ALLOW with
     * -EACCES (drm_ioctl.c 547-549) before drm_invalid_op would run. */
    CHECK(rk_cp_idle(f) == -13);
    CHECK(rk_raw(f, 0x00007a01u, NULL) == -25); /* _IO('z', 1), not a DRM ioctl: drm_ioctl -ENOTTY */
    CHECK(rk_raw(f, 0x12345678u, NULL) == -22); /* a 4660-byte argument: over CIUKI_DRM_IOCTL_ARGUMENT_MAX */
    struct rk_reloc ghost[] = {{9, 0, GEM_DOMAIN_VRAM, 0}};
    CHECK(rk_cs(f, ib, 4, ghost, 1) == -2);
    /* Handle close revokes the client's mapping of it; a second close fails. */
    rev0 = revoked.count;
    CHECK(rk_gem_close(f, h_gtt) == 0 && revoked.count == rev0 + 1);
    CHECK(rk_gem_close(f, h_gtt) == -22);
    CHECK(radeon_kms_unload() == -16); /* a client is open */
    radeon_kms_close(f);
    CHECK(rk_idle() == 0);
    struct radeon_kms_counters k;
    radeon_kms_counters(&k);
    CHECK(k.faults == 0 && m.faults == 0 && m.unmapped == 0);
    if (m.faults) fprintf(stderr, "  fault: %s\n", m.last_fault);
    printf("gem %s: VERSION radeon 2.50, INFO, GEM create/mmap/map (D3 VRAM->GTT->VRAM, %u blits, data kept), CS reloc, "
           "busy/wait/set_domain, per-client handles, 7 refusals PASS\n", b->name, m.blits);
    unload_and_check();
}

/* VRAM pressure: the adapter evicts through upstream radeon_evict_flags and
 * the blit move; the evicted object's content survives. */
static void test_eviction(void)
{
    struct radeon_kms_file *f = NULL;
    struct radeon_kms_status st;
    unsigned h[64], n = 0, mem;
    unsigned long long gpu, off;
    int pinned;
    platform.vram_heap_first = 4ull << 20;   /* scanout and 2D rows below 4 MiB */
    platform.vram_heap_end = 12ull << 20;    /* an 8 MiB 3D heap */
    CHECK(radeon_kms_unbind() == 0 && radeon_kms_bind(&platform) == 0);
    CHECK(load(0x5b60, RK_BUS_PCIE, 0) == 0 && radeon_kms_open(CLIENT_A, &f) == 0);
    radeon_kms_status(&st);
    CHECK(st.heap_first == 4ull << 20 && st.heap_end == 12ull << 20);
    {   /* upstream's own VRAM objects (stolen_vga_memory, the PCIE GART table) are in the heap too */
        struct rk_status s;
        CHECK(rk_status(&s) == 0);
        CHECK(s.stolen_vga_offset >= (4ull << 20) && s.stolen_vga_offset + (256u << 10) <= (12ull << 20));
        CHECK(s.gart_table_offset >= (4ull << 20) && s.gart_table_offset < (12ull << 20));
    }
    struct radeon_kms_mapping map;
    CHECK(rk_gem_create(f, 1 << 20, GEM_DOMAIN_VRAM, 0, &h[n]) == 0);
    CHECK(rk_gem_mmap(f, h[n], &off) == 0 && radeon_kms_map(f, off, 1 << 20, &map) == 0);
    memset(map.kernel, 0x5c, 1 << 20);
    struct rk_reloc rel[] = {{h[n], 0, GEM_DOMAIN_VRAM, 0}};
    uint32_t ib[] = {PACKET0(RB3D_COLOROFFSET0, 0), 0, PACKET3(NOP, 0), 0};
    CHECK(rk_cs(f, ib, 4, rel, 1) == 0 && rk_gem_wait_idle(f, h[n]) == 0);
    CHECK(rk_bo_where(f, h[0], &mem, &gpu, &pinned) == 0 && mem == TTM_PL_VRAM);
    CHECK(gpu - s_vram_start() >= (4ull << 20) && gpu - s_vram_start() < (12ull << 20));
    n++;
    unsigned evict0 = m.blits;
    /* Fill the heap with 1 MiB VRAM objects until the first one is evicted. */
    for (; n < 16; n++) {
        CHECK(rk_gem_create(f, 1 << 20, GEM_DOMAIN_VRAM | GEM_DOMAIN_GTT, 0, &h[n]) == 0);
        struct rk_reloc r2[] = {{h[n], 0, GEM_DOMAIN_VRAM, 0}};
        CHECK(rk_cs(f, ib, 4, r2, 1) == 0 && rk_gem_wait_idle(f, h[n]) == 0);
        CHECK(rk_bo_where(f, h[n], &mem, &gpu, &pinned) == 0);
        CHECK(mem != TTM_PL_VRAM || (gpu - s_vram_start() >= (4ull << 20) && gpu - s_vram_start() + (1 << 20) <= (12ull << 20)));
    }
    CHECK(rk_bo_where(f, h[0], &mem, &gpu, &pinned) == 0 && mem == TTM_PL_TT && m.blits > evict0);
    {
        uint8_t *p = gpu_ptr(gpu, 1 << 20);
        int same = p != NULL;
        for (unsigned i = 0; same && i < (1u << 20); i++) same = p[i] == 0x5c;
        CHECK(same);
    }
    radeon_kms_close(f);
    radeon_kms_status(&st);
    printf("eviction: 8 MiB heap at 4 MiB, 16 x 1 MiB objects, the first evicted to GTT by %u blits, content kept, "
           "nothing outside the heap PASS\n", m.blits - evict0);
    unload_and_check();
    platform.vram_heap_first = platform.vram_heap_end = 0;
    CHECK(radeon_kms_unbind() == 0 && radeon_kms_bind(&platform) == 0);
}

/* Decision D5: the PCI line through a claim service; polled otherwise. */
static void test_irq(void)
{
    struct radeon_kms_file *f = NULL;
    struct radeon_kms_status st;
    struct radeon_kms_counters k0, k1;
    platform.irq_claim = p_irq_claim;
    platform.irq_release = p_irq_release;
    CHECK(radeon_kms_unbind() == 0 && radeon_kms_bind(&platform) == 0);
    memset(&irq, 0, sizeof(irq));
    CHECK(load(0x4e48, RK_BUS_AGP, 0) == 0);
    radeon_kms_status(&st);
    CHECK(st.irq_line_claimed && irq.claimed && irq.line == 11 && rk_irq_line() == 11);
    CHECK(radeon_kms_open(CLIENT_A, &f) == 0);
    unsigned h;
    CHECK(rk_gem_create(f, 4096, GEM_DOMAIN_GTT, 0, &h) == 0);
    struct rk_reloc rel[] = {{h, 0, GEM_DOMAIN_GTT, 0}};
    uint32_t ib[] = {PACKET0(RB3D_COLOROFFSET0, 0), 0, PACKET3(NOP, 0), 0};
    radeon_kms_counters(&k0);
    CHECK(rk_cs(f, ib, 4, rel, 1) == 0);
    raise_line(); /* the device interrupt the SW_INT_FIRE of the fence raised */
    CHECK(irq.delivered >= 1);
    CHECK(rk_gem_wait_idle(f, h) == 0);
    radeon_kms_counters(&k1);
    CHECK(k1.irq_lines > k0.irq_lines && k1.irq_polls == k0.irq_polls); /* the poll no longer calls the handler */
    radeon_kms_close(f);
    CHECK(radeon_kms_unload() == 0 && !irq.claimed && irq.released == 1);
    CHECK(dma_live() == 0);
    /* A claim that fails falls back to polled delivery. */
    memset(&irq, 0, sizeof(irq));
    irq.fail = 1;
    CHECK(radeon_kms_unbind() == 0 && radeon_kms_bind(&platform) == 0);
    CHECK(load(0x4e48, RK_BUS_AGP, 0) == 0);
    radeon_kms_status(&st);
    CHECK(!st.irq_line_claimed && st.accel_working);
    radeon_kms_counters(&k0);
    CHECK(rk_idle() == 0);
    unload_and_check();
    platform.irq_claim = NULL;
    platform.irq_release = NULL;
    CHECK(radeon_kms_unbind() == 0 && radeon_kms_bind(&platform) == 0);
    printf("irq (D5): line 11 claimed, fence signalled from the line, poll not used; failed claim -> polled delivery PASS\n");
}

/* Decision D6: radeon.gartsize through upstream radeon_check_arguments. */
static void test_gartsize(void)
{
    struct rk_status s;
    struct radeon_kms_params p = params();
    p.gartsize_mib = 32;
    CHECK(load_with(0x5b60, RK_BUS_PCIE, 0, &p) == 0 && rk_status(&s) == 0 && s.gtt_size == 32ull << 20 && s.accel_working);
    unload_and_check();
    p.gartsize_mib = 48; /* not a power of two: upstream falls back to radeon_gart_size_auto (512 MiB) */
    CHECK(load_with(0x4150, RK_BUS_AGP, 0, &p) == 0 && rk_status(&s) == 0 && s.gtt_size == 512ull << 20 && s.accel_working);
    unload_and_check();
    printf("gartsize (D6): default 64 MiB, 32 MiB as set, 48 -> 512 MiB as upstream radeon_check_arguments PASS\n");
}

/* Decision D7: lockup -> upstream radeon_gpu_reset (r300_asic_reset,
 * r300_resume) -> -EAGAIN; bounded retries, then quarantine. */
/* Linux v6.1.100 sequence: GEM_WAIT_IDLE waits through
 * dma_resv_wait_timeout -> radeon_fence_default_wait (radeon_fence.c
 * 1058-1098), which the lockup work does not wake (radeon_fence_check_lockup,
 * 267-307, sets needs_reset and wakes fence_queue only): the first wait ends
 * at its 30 s timeout (the model's clock) with -EBUSY and needs_reset set;
 * the next wait sees needs_reset before sleeping (-EDEADLK) and
 * radeon_gem_handle_lockup resets the GPU (-EAGAIN on success). Round 2's
 * service header woke every tick, which hid the first, timed-out wait. */
static int hang_and_wait(struct radeon_kms_file *f, unsigned h)
{
    struct rk_reloc rel[] = {{h, 0, GEM_DOMAIN_GTT, 0}};
    uint32_t ib[] = {PACKET0(RB3D_COLOROFFSET0, 0), 0, PACKET3(NOP, 0), 0};
    m.cp_hung = 1;
    int r = rk_cs(f, ib, 4, rel, 1);
    if (r) return r;
    r = rk_gem_wait_idle(f, h);
    if (r != -16) return r ? r : -1000;
    return rk_gem_wait_idle(f, h);
}

static void test_reset(void)
{
    struct radeon_kms_file *f = NULL;
    struct radeon_kms_status st;
    struct radeon_kms_params p = params();
    unsigned h;
    p.lockup_timeout_ms = 200;
    CHECK(load_with(0x4a49, RK_BUS_AGP, 0, &p) == 0 && radeon_kms_open(CLIENT_A, &f) == 0);
    CHECK(rk_gem_create(f, 4096, GEM_DOMAIN_GTT, 0, &h) == 0);
    unsigned faults0 = m.faults;
    for (unsigned i = 1; i <= RADEON_KMS_RESET_LIMIT_DEFAULT; i++) {
        int r = hang_and_wait(f, h);
        radeon_kms_status(&st);
        if (verbose) fprintf(stderr, "  reset %u: r %d resets %u q %d accel %d soft %u hung %d\n", i, r, st.resets,
                             st.quarantined, st.accel_working, m.soft_resets, m.cp_hung);
        CHECK(r == -11 && st.resets == i && !st.quarantined && st.accel_working); /* -EAGAIN after a good reset */
        CHECK(m.soft_resets == i && !m.cp_hung);
    }
    CHECK(rk_gem_wait_idle(f, h) == 0);
    /* One more: the limit is exceeded, the family is quarantined. */
    int r = hang_and_wait(f, h);
    radeon_kms_status(&st);
    CHECK(r == -11 && st.quarantined && !st.accel_working && st.quarantine_reason &&
          !strcmp(st.quarantine_reason, "gpu reset limit reached"));
    CHECK(m.faults == faults0 + 1);
    unsigned h2;
    CHECK(rk_gem_create(f, 4096, GEM_DOMAIN_GTT, 0, &h2) == -19); /* -ENODEV after quarantine */
    CHECK(rk_gem_close(f, h) == 0);                                /* release still works */
    radeon_kms_close(f);
    unload_and_check();
    /* A reset that fails (GA stays busy) quarantines at once. */
    CHECK(load_with(0x5549, RK_BUS_PCIE, 1, &p) == 0 && radeon_kms_open(CLIENT_A, &f) == 0);
    CHECK(rk_gem_create(f, 4096, GEM_DOMAIN_GTT, 0, &h) == 0);
    m.reset_fails = 1;
    r = hang_and_wait(f, h);
    radeon_kms_status(&st);
    CHECK(r != 0 && st.quarantined && st.quarantine_reason && !strcmp(st.quarantine_reason, "gpu reset failed"));
    radeon_kms_close(f);
    m.reset_fails = 0;
    m.cp_hung = 0;
    CHECK(radeon_kms_unload() == 0);
    struct radeon_kms_status after;
    radeon_kms_status(&after);
    printf("reset (D7): 3 lockups reset by upstream radeon_gpu_reset (-EAGAIN), the 4th quarantines; a failed reset "
           "quarantines at once; retained objects %llu PASS\n", after.bo_live);
    CHECK(radeon_kms_unbind() == 0 && radeon_kms_bind(&platform) == 0);
}

/* The command streams Mesa 21.3.9 r300 submits (recorded by
 * tests/host/gallium_r300_test.c, R300_CS_DUMP), replayed through the real
 * radeon_cs_ioctl and r300_cs_parse with objects of the recorded sizes,
 * domains and tiling; `data` records (round 3) are what the CPU wrote into
 * an object through its mapping, written here through the decision D3
 * mapping (GEM_MMAP offset, radeon_kms_map) before the next CS. */
#define REPLAY_FILE "tests/host/radeon_kms_r300_glclear.cs"
#define ZB_DEPTHOFFSET 0x4f20
struct replay_bo { unsigned old, handle, domain, tiling, pitch; unsigned long long size; };
static int replay_file(const char *file, struct radeon_kms_file *f, struct replay_bo *bos, unsigned *nbos, int shrink,
                       unsigned *submitted)
{
    FILE *fp = fopen(file, "r");
    static char line[4096];
    static uint32_t ib[16384];
    struct rk_reloc relocs[64];
    unsigned ndw = 0, nrel = 0, want_dw = 0, want_rel = 0, fl0 = 0, fl1 = 0;
    int result = 0;
    *submitted = 0;
    if (!fp) return -2;
    while (fgets(line, sizeof(line), fp)) {
        if (line[0] == '#') continue;
        if (!strncmp(line, "bo ", 3)) {
            struct replay_bo *b = &bos[(*nbos)++];
            sscanf(line + 3, "%u %llu %u %u %u", &b->old, &b->size, &b->domain, &b->tiling, &b->pitch);
            if (shrink && b->tiling) b->size /= 2; /* a colour/depth buffer half the size the stream needs */
            CHECK(rk_gem_create(f, b->size, b->domain, 0, &b->handle) == 0);
            if (b->tiling || b->pitch) CHECK(rk_gem_set_tiling(f, b->handle, b->tiling, b->pitch) == 0);
        } else if (!strncmp(line, "data ", 5)) {
            /* data <old-handle> <byte-offset> <hex dwords...> */
            unsigned h, off, handle = 0, nd = 0;
            int used = 0;
            uint32_t words[64];
            char *s, *e;
            if (sscanf(line + 5, "%u %u %n", &h, &off, &used) < 2) { CHECK(0); continue; }
            for (unsigned i = 0; i < *nbos; i++) if (bos[i].old == h) handle = bos[i].handle;
            s = line + 5 + used;
            for (unsigned long v = strtoul(s, &e, 16); e != s && nd < 64; s = e, v = strtoul(s, &e, 16)) words[nd++] = (uint32_t)v;
            unsigned long long offset = 0;
            struct radeon_kms_mapping map;
            CHECK(handle && rk_gem_mmap(f, handle, &offset) == 0);
            unsigned long long bytes = 0;
            for (unsigned i = 0; i < *nbos; i++) if (bos[i].handle == handle) bytes = bos[i].size;
            CHECK(bytes && off + 4ull * nd <= bytes);
            if (radeon_kms_map(f, offset, bytes, &map) == 0) {
                memcpy((uint8_t *)map.kernel + off, words, 4u * nd);
                CHECK(radeon_kms_unmap(f, offset) == 0);
            } else {
                CHECK(!"map of a data record");
            }
        } else if (!strncmp(line, "cs ", 3)) {
            sscanf(line + 3, "%u %u %u %u", &fl0, &fl1, &want_dw, &want_rel);
            ndw = nrel = 0;
        } else if (!strncmp(line, "reloc ", 6)) {
            unsigned h, rd, wr, fl;
            sscanf(line + 6, "%u %u %u %u", &h, &rd, &wr, &fl);
            unsigned mapped = 0;
            for (unsigned i = 0; i < *nbos; i++) if (bos[i].old == h) mapped = bos[i].handle;
            relocs[nrel++] = (struct rk_reloc){mapped, rd, wr, fl};
        } else if (!strncmp(line, "ib ", 3)) {
            char *s = line + 3, *e;
            for (unsigned long v = strtoul(s, &e, 16); e != s; s = e, v = strtoul(s, &e, 16)) ib[ndw++] = (uint32_t)v;
        } else if (!strncmp(line, "end", 3)) {
            CHECK(ndw == want_dw && nrel == want_rel);
            result = rk_cs_flags(f, ib, ndw, relocs, nrel, fl0, fl1);
            (*submitted)++;
            if (result) break;
        }
    }
    fclose(fp);
    return result;
}

static int replay(struct radeon_kms_file *f, struct replay_bo *bos, unsigned *nbos, int shrink, unsigned *submitted)
{
    return replay_file(REPLAY_FILE, f, bos, nbos, shrink, submitted);
}

static void test_replay(void)
{
    struct radeon_kms_file *f = NULL;
    struct replay_bo bos[16];
    unsigned nbos = 0, n = 0, mem;
    unsigned long long gpu;
    int pinned;
    CHECK(load(0x4150, RK_BUS_AGP, 0) == 0 && radeon_kms_open(CLIENT_A, &f) == 0);
    unsigned ib0 = m.ib_runs, writes0 = m.ib_reg_writes;
    int r = replay(f, bos, &nbos, 0, &n);
    CHECK(r == 0 && n >= 1 && nbos >= 2);
    CHECK(rk_idle() == 0 && m.ib_runs == ib0 + n && m.ib_reg_writes > writes0 + 50);
    /* The colour and depth offsets the CP received are the relocated GPU
     * addresses of the recorded buffers (r300_packet0_check). */
    int colour = 0, depth = 0;
    for (unsigned i = 0; i < nbos; i++) {
        CHECK(rk_bo_where(f, bos[i].handle, &mem, &gpu, &pinned) == 0);
        colour |= m.reg[RB3D_COLOROFFSET0 / 4] == (uint32_t)gpu;
        depth |= m.reg[ZB_DEPTHOFFSET / 4] == (uint32_t)gpu;
    }
    CHECK(colour && depth);
    radeon_kms_close(f);
    unload_and_check();
    /* The same stream against buffers half as large: the checker refuses it
     * (r100_cs_track_check bounds the colour/depth footprint), the CP sees
     * nothing. */
    nbos = 0;
    CHECK(load(0x4150, RK_BUS_AGP, 0) == 0 && radeon_kms_open(CLIENT_A, &f) == 0);
    ib0 = m.ib_runs;
    r = replay(f, bos, &nbos, 1, &n);
    CHECK(r == -22 && m.ib_runs == ib0);
    radeon_kms_close(f);
    printf("replay: Mesa 21.3.9 r300 glClear stream (%u CS, %u objects) accepted by radeon_cs_ioctl/r300_cs_parse, "
           "colour and depth relocated, executed; with half-size buffers refused before the CP PASS\n", n, nbos);
    unload_and_check();
}


/* Round 3: the first rendered triangle in the host model. Mesa 21.3.9 r300's
 * glClear + glBegin(GL_TRIANGLES) red triangle on a 64x32 drawable
 * (tests/host/radeon_kms_r300_triangle*.cs, recorded by
 * gallium_r300_test.c), through GEM_CREATE/SET_TILING/GEM_MMAP + the D3
 * mapping for the vertex data, radeon_cs_ioctl with r300_cs_parse, the IB
 * on the CP ring loaded with R300_cp.bin, and the 3D engine model: the
 * colour buffer must hold the black clear and a red triangle covering the
 * clip-space triangle (-0.5,-0.5) (0.5,-0.5) (0,0.5) on a 64x32 viewport,
 * 256 pixels of area. */
#define RB3D_COLORPITCH0 0x4e38
static void test_triangle(const char *file, const char *label)
{
    struct radeon_kms_file *f = NULL;
    struct replay_bo bos[16];
    unsigned nbos = 0, n = 0;
    struct r3d_stats st0, st;
    CHECK(load(0x4150, RK_BUS_AGP, 0) == 0 && radeon_kms_open(CLIENT_A, &f) == 0);
    r3d_get_stats(r3d, &st0);
    unsigned ib0 = m.ib_runs, uns0 = m.r3d_unsupported;
    int r = replay_file(file, f, bos, &nbos, 0, &n);
    CHECK(r == 0 && n >= 1 && nbos >= 2);
    CHECK(rk_idle() == 0 && m.ib_runs == ib0 + n);
    r3d_get_stats(r3d, &st);
    if (st.unsupported != st0.unsupported) fprintf(stderr, "  model: %s\n", st.last_unsupported);
    CHECK(st.unsupported == st0.unsupported && m.r3d_unsupported == uns0);
    CHECK(st.draws > st0.draws && st.triangles > st0.triangles);
    /* The colour buffer the CP received is one of the replayed objects
     * (r300_packet0_check relocated RB3D_COLOROFFSET0). */
    int colour = 0;
    for (unsigned i = 0; i < nbos; i++) {
        unsigned mem;
        unsigned long long gpu;
        int pinned;
        CHECK(rk_bo_where(f, bos[i].handle, &mem, &gpu, &pinned) == 0);
        colour |= m.reg[RB3D_COLOROFFSET0 / 4] == (uint32_t)gpu;
    }
    CHECK(colour);
    unsigned red = 0, black = 0, other = 0, outside = 0, minx = 64, maxx = 0, miny = 32, maxy = 0;
    unsigned widest_row = 0, widest = 0;
    for (unsigned y = 0; y < 32; y++) {
        unsigned row = 0;
        for (unsigned x = 0; x < 64; x++) {
            uint32_t v = 0;
            if (r3d_read_color(r3d, &r3d_mem, x, y, &v)) { other++; continue; }
            if ((v & 0x00ffffffu) == 0x00ff0000u) {
                red++; row++;
                if (x < minx) minx = x;
                if (x > maxx) maxx = x;
                if (y < miny) miny = y;
                if (y > maxy) maxy = y;
                if (x < 15 || x > 48 || y < 7 || y > 24) outside++;
            } else if ((v & 0x00ffffffu) == 0) {
                black++;
            } else {
                other++;
            }
        }
        if (row > widest) { widest = row; widest_row = y; }
    }
    uint32_t centre = 0, corner = 1;
    CHECK(r3d_read_color(r3d, &r3d_mem, 32, 16, &centre) == 0 && (centre & 0x00ffffffu) == 0x00ff0000u);
    CHECK(r3d_read_color(r3d, &r3d_mem, 1, 1, &corner) == 0 && (corner & 0x00ffffffu) == 0);
    /* The analytic area is 256 pixels; the edge pixels decide the rest
     * (pixel-centre sampling of a 32-pixel base and two 16-pixel slopes). */
    CHECK(red >= 200 && red <= 320 && outside == 0 && other == 0 && red + black == 64 * 32);
    CHECK(widest >= 28 && (widest_row <= 9 || widest_row >= 22)); /* the base row is one of the two horizontal edges */
    printf("triangle (%s): Mesa 21.3.9 r300 stream (%u CS, %u objects) accepted by radeon_cs_ioctl/r300_cs_parse, "
           "run from the IB by the CP with R300_cp.bin, rendered by the 3D model: %u red pixels in x %u..%u y %u..%u "
           "(base row %u, %u wide), %u black, %u draws/%u triangles PASS\n", label, n, nbos, red, minx, maxx, miny, maxy,
           widest_row, widest, black, st.draws - st0.draws, st.triangles - st0.triangles);
    radeon_kms_close(f);
    unload_and_check();
}

static void test_failures(void)
{
    struct radeon_kms_file *f = NULL;
    struct radeon_kms_status st;
    /* No firmware: r100_cp_init_microcode fails, acceleration stays off. */
    firmware_mode = FW_MISSING;
    CHECK(load(0x4e44, RK_BUS_AGP, 0) == 0);
    radeon_kms_status(&st);
    CHECK(st.loaded && !st.accel_working && m.me_words == 0);
    CHECK(radeon_kms_open(CLIENT_A, &f) == 0);
    uint32_t ib[] = {PACKET0(DP_BRUSH_FRGD_CLR, 0), 1};
    CHECK(rk_cs(f, ib, 2, NULL, 0) == -16); /* radeon_cs_ioctl: -EBUSY without acceleration */
    unsigned long long v = 9;
    CHECK(rk_info(f, INFO_ACCEL_WORKING2, &v) == 0 && v == 0);
    radeon_kms_close(f);
    unload_and_check();
    /* Odd firmware length (r100.c "Bogus length"). */
    firmware_mode = FW_ODD;
    CHECK(load(0x5b60, RK_BUS_PCIE, 0) == 0);
    radeon_kms_status(&st);
    CHECK(!st.accel_working && m.me_words == 0);
    unload_and_check();
    firmware_mode = FW_OK;
    /* A CP that never fetches, then an IB fetch that never runs. */
    {
        unsigned family = 0, flags = 0;
        rk_identify(0x4a49, &family, &flags);
        model_reset(0x4a49, RK_BUS_AGP, family);
        make_rom(0);
        m.cp_dead = 1;
        struct radeon_kms_identity id = {.device = 0x4a49, .irq = 11, .bar = {APER_BASE, 0xd000, REG_BASE},
                                         .bar_bytes = {VRAM_BYTES, 256, REG_BYTES}};
        CHECK(radeon_kms_load(&id, NULL) == 0);
        radeon_kms_status(&st);
        CHECK(!st.accel_working);
        unload_and_check();
    }
    /* No VGA BIOS image: upstream continues without one on R300/R4xx. */
    {
        unsigned family = 0, flags = 0;
        rk_identify(0x4e48, &family, &flags);
        model_reset(0x4e48, RK_BUS_AGP, family);
        rom_bytes = 0;
        struct radeon_kms_identity id = {.device = 0x4e48, .irq = 0, .bar = {APER_BASE, 0xd000, REG_BASE},
                                         .bar_bytes = {VRAM_BYTES, 256, REG_BYTES}};
        CHECK(radeon_kms_load(&id, NULL) == 0);
        struct rk_status s;
        CHECK(rk_status(&s) == 0 && !s.have_bios && s.accel_working);
        unload_and_check();
    }
    /* An ID outside the list never reaches the module. */
    CHECK(load(0x5144, RK_BUS_AGP, 0) == -95);
    printf("failures: missing firmware, odd firmware, dead CP, no BIOS, R100 ID: bounded, all released PASS\n");
}

int main(int argc, char **argv)
{
    verbose = argc > 1 && !strcmp(argv[1], "-v");
    setvbuf(stdout, NULL, _IONBF, 0);
    m.vram = aligned_alloc(4096, VRAM_BYTES);
    if (!m.vram) return 2;
    r3d = r3d_create();
    if (!r3d) return 2;
    platform.aperture_window = m.vram;
    if (radeon_kms_bind(&platform)) return 2;
    /* The shared layer's own state lives until power-off, as Linux's
     * built-in DRM core does: radix_tree_init's node cache (linuxdrm_init),
     * the per-CPU radix-tree preload pool idr_preload fills in
     * drm_minor_alloc (RADIX_TREE_PRELOAD_SIZE = 11 nodes on ILP32,
     * lib/radix-tree.c) and the current task's pid record of drm_open. One
     * warm-up bind/open/close/unbind cycle reaches that state; after it,
     * everything a bind or a client allocates must be released again. */
    {
        struct radeon_kms_file *warm = NULL;
        if (load(0x4150, RK_BUS_AGP, 0) || radeon_kms_open(CLIENT_A, &warm)) return 2;
        radeon_kms_close(warm);
        unload_and_check();
    }
    const unsigned long long layer_allocs = live_allocs;
    test_identity();
    for (unsigned i = 0; i < sizeof(boards) / sizeof(boards[0]); i++) test_bringup(&boards[i]);
    test_gem(&boards[3]); /* RV380, PCIE GART */
    test_gem(&boards[4]); /* R420 AGP board on the PCI GART */
    test_gem(&boards[6]); /* RV410, ATOM */
    test_eviction();
    test_irq();
    test_gartsize();
    test_reset();
    test_replay();
    test_triangle("tests/host/radeon_kms_r300_triangle.cs", "3D_DRAW_IMMD_2");
    test_triangle("tests/host/radeon_kms_r300_triangle_vbuf.cs", "3D_LOAD_VBPNTR + 3D_DRAW_VBUF_2");
    test_failures();
    CHECK(radeon_kms_unbind() == 0);
    CHECK(live_allocs == layer_allocs);
    CHECK(rk_trap_failures == 0);
    if (live_allocs != layer_allocs)
        fprintf(stderr, "  %llu allocations still live (layer boot state %llu)\n", live_allocs, layer_allocs);
    void *vram = m.vram;
    free(vram);
    r3d_destroy(r3d);
    if (failures) { fprintf(stderr, "radeon_kms_cp_test: %d failure(s)\n", failures); return 1; }
    printf("radeon_kms_cp_test: PASS\n");
    return 0;
}
