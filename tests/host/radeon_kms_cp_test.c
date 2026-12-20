/* SPDX-License-Identifier: GPL-2.0-only
 * fx-r300 rounds 1-4 host test: the unchanged Linux v6.1.100 radeon units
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
 * decision D7. Round 4: TTM, the page/DMA service, request_irq, the
 * firmware loader and the AGP seam are the layer's (this file is the
 * kernel's struct linuxdrm_platform: page runs, a level-triggered line with
 * the CPU's interrupt masking, the firmware hook, an AGP bridge with its
 * GATT, the revoke hook); D3 mappings are page-frame lists from the
 * upstream fault path; PRESENT, the VRAM heap reservation, the AGP modes
 * and the radeon2d handover owner (owner.c) run on the model.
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
#define _GNU_SOURCE 1   /* memfd_create (round 7: the model VRAM the on-demand aperture mappings alias) */
#include <limits.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <sys/wait.h>
#include <sys/mman.h>
#include <unistd.h>
#include "radeon_family.h"
#include "ciuki_radeon_kms.h"
#include "linuxdrm.h"
#include "owner.h"
#include "provider.h"
#include "ddx_transport.h"
#include "radeon_kms_harness.h"
#include "radeon_kms_r300_model.h"
#include "radeon_kms_classic_model.h"
#include "radeon_kms_backend_glue.h"
#include "../../src/kernel/drivers/video/radeon2d/kms_vram.h"
#include "../../src/kernel/drivers/video/linuxdrm/stolen_rule.h"   /* fx-radeonops row 4 */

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
    MC_AGP_LOCATION = 0x014c, AGP_BASE = 0x0170,
    CP_RESYNC_ADDR = 0x0778, RB3D_DSTCACHE_CTLSTAT = 0x4e4c,   /* round 6: radeon_reg.h 3342, r500_reg.h 65 */
    SRC_PITCH_OFFSET = 0x1428, DST_PITCH_OFFSET = 0x142c, SRC_Y_X = 0x1434, DST_Y_X = 0x1438,
    DST_HEIGHT_WIDTH = 0x143c, DP_GUI_MASTER_CNTL = 0x146c, DP_WRITE_MASK = 0x16cc, DP_CNTL = 0x16c0,
    SC_TOP_LEFT = 0x16ec, SC_BOTTOM_RIGHT = 0x16f0, DEFAULT_SC_BOTTOM_RIGHT = 0x16e8,
};
#define RB3D_DC_FINISH (1u << 4)   /* r500_reg.h 68 */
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
#define DMA_SLOTS 4096
#define GATT_PAGES 16384 /* a 64 MiB AGP aperture */
static int dma_fd = -1;
static struct { void *address; uint32_t pages; } dma_views[128];
static struct {
    uint32_t reg[REG_BYTES / 4];
    uint32_t pcie[256], pll[64];
    uint64_t me_ram[256];
    unsigned me_addr, me_words;
    uint32_t me_hi, rptr;
    uint8_t *vram;
    uint8_t config[256];
    struct { void *cpu; uint64_t bus; size_t bytes; } dma[DMA_SLOTS];
    uint32_t gatt[GATT_PAGES];          /* the AGP bridge's GATT (bus address per aperture page) */
    uint64_t next_bus, clock_us;
    int cp_dead, ib_dead, cp_hung, reset_fails;
    unsigned ring_packets, ib_runs, scratch_writebacks, unmapped, ib_reg_writes, sw_ints;
    unsigned blits, soft_resets, r3d_unsupported;
    unsigned long long blit_bytes;
    unsigned faults, depth;
    unsigned freed_live;                /* round 5: DMA pages freed while the CP was enabled with bus mastering on */
    int hang_at_ib;                     /* round 5: the CP hangs at the next indirect buffer it fetches */
    int cp_pending;
    /* round 6: the R420-family CP errata (r420.c 206-240) as the CP runs
     * them from the ring: RESYNC writes (and the scratch register they
     * name), DSTCACHE finishes */
    unsigned resyncs, dc_finishes, resync_scratch_changes;
    uint32_t resync_scratch;
    char last_fault[160];
    unsigned pll_busy_index, pll_reads, pll_updates, pll_clear_after;
    int pll_stopped_clock;
} m;
/* The CP fetches the ring asynchronously (R5xx Acceleration 5.4): with
 * cp_async the model runs it when time passes (a wait step or a delay of
 * the module), not inside the WPTR write, so fences complete after the
 * module started waiting and their SW interrupt reaches the line (D5). */
static int cp_async;
static uint8_t register_window[REG_BYTES];
static struct r3d *r3d; /* the 3D engine behind the CP (round 3) */
static unsigned classic_family;
static struct r1d *r1d;

/* Continuation 16 (design 21.23): a DDC2B monitor for the KMS display
 * path. VESA E-DDC: an I2C slave at 0x50 (8-bit 0xa0/0xa1) whose word
 * offset is written first and whose EDID bytes are then read with
 * auto-increment; I2C bus protocol per NXP UM10204 3.1 (START: SDA falls
 * while SCL is high; STOP: SDA rises while SCL is high; data sampled while
 * SCL is high, changed while it is low; ACK pulls SDA low during the ninth
 * clock). The master side is Linux v6.1.100 radeon_i2c.c set_clock/
 * set_data/get_clock/get_data over i2c-algo-bit on the GPIO pins: a pin is
 * driven low while its EN bit is set and its A bit is clear. The monitor
 * sits on GPIO_VGA_DDC (0x60), the VGA connector's line in both the
 * COMBIOS generic table (combios_setup_i2c_bus DDC_VGA) and the synthetic
 * ATOM GPIO_I2C_Info entry 0x90. Its EDID is test input, not a monitor
 * qualification. */
#define DDC_MONITOR_LINE 0x60u
static const uint8_t *ddc_edid;
enum ddc_state { DDC_IDLE, DDC_RECEIVE, DDC_SEND, DDC_IGNORE };
static struct {
    int scl, sda, slave_sda;
    enum ddc_state state;
    unsigned bits, byte, phase, offset, received;
    int read;
} ddc = {.scl = 1, .sda = 1, .slave_sda = 1};
static void ddc_reset(void)
{
    memset(&ddc, 0, sizeof(ddc));
    ddc.scl = ddc.sda = ddc.slave_sda = 1;
}
static void ddc_load_bit(void)
{
    uint8_t value = ddc.offset < 128 ? ddc_edid[ddc.offset] : 0xff;
    ddc.slave_sda = (value >> (7 - ddc.bits)) & 1;
}
static void ddc_pins(uint32_t latch)
{
    int scl = !((latch & (1u << 17)) && !(latch & (1u << 1)));
    int master_sda = !((latch & (1u << 16)) && !(latch & 1u));
    int sda = master_sda && ddc.slave_sda;
    if (scl && ddc.scl && sda != ddc.sda) {
        /* START or STOP: the bus phase restarts. */
        ddc.slave_sda = 1;
        ddc.state = sda ? DDC_IDLE : DDC_RECEIVE;
        ddc.bits = ddc.byte = ddc.phase = ddc.received = 0;
        ddc.sda = master_sda;
        return;
    }
    if (scl && !ddc.scl) {                       /* rising edge: sample */
        if (ddc.state == DDC_RECEIVE && ddc.bits < 8) { ddc.byte = (ddc.byte << 1) | (unsigned)sda; ddc.bits++; }
        else if (ddc.state == DDC_SEND && ddc.bits == 8 && sda) ddc.phase = 2; /* master NACK */
    } else if (!scl && ddc.scl) {                /* falling edge: drive */
        if (ddc.state == DDC_RECEIVE) {
            if (ddc.bits == 8 && !ddc.phase) {
                /* the byte ended: acknowledge an address for this slave
                 * (first byte) and every byte after it */
                bool ours = ddc.received || (ddc.byte >> 1) == 0x50;
                if (!ours) ddc.state = DDC_IGNORE;
                else { ddc.slave_sda = 0; ddc.phase = 1; }
            } else if (ddc.phase == 1) {         /* the ACK clock ended */
                ddc.slave_sda = 1; ddc.phase = 0;
                if (!ddc.received) ddc.read = ddc.byte & 1;
                else if (ddc.received == 1) ddc.offset = ddc.byte & 0xff;
                ddc.received++;
                ddc.bits = ddc.byte = 0;
                if (ddc.read) { ddc.state = DDC_SEND; ddc_load_bit(); }
            }
        } else if (ddc.state == DDC_SEND) {
            if (ddc.bits < 8) {
                if (++ddc.bits < 8) ddc_load_bit();
                else ddc.slave_sda = 1;          /* release for the master's ACK */
            } else if (ddc.phase == 2) {
                ddc.state = DDC_IGNORE; ddc.slave_sda = 1;
            } else {
                ddc.offset = (ddc.offset + 1) & 0xff;
                ddc.bits = 0; ddc_load_bit();
            }
        }
    }
    ddc.scl = scl;
    ddc.sda = master_sda && ddc.slave_sda;
}
/* EDID 1.3 of an analog CRT (VESA E-EDID A2 layout): 640x480@60 detailed
 * preferred timing (DMT: 25.175 MHz, 800x525, -H -V), established 640x480,
 * 800x600 and 1024x768 at 60 Hz, range limits 50-85 Hz / 30-70 kHz /
 * 90 MHz and the name "CIUKI CRT". */
static uint8_t ddc_crt_edid[128];
static const uint8_t *ddc_crt(void)
{
    static const uint8_t head[] = {0x00, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x00,
        0x0d, 0x6f, 0x03, 0x16, 0x01, 0x00, 0x00, 0x00, 0x01, 0x0d, 0x01, 0x03,
        0x08, 0x20, 0x18, 0x78, 0x0a, 0xee, 0x91, 0xa3, 0x54, 0x4c, 0x99, 0x26, 0x0f, 0x50, 0x54,
        0x21, 0x08, 0x00};
    static const uint8_t detailed[18] = {0xd5, 0x09, 0x80, 0xa0, 0x20, 0xe0, 0x2d, 0x10,
        0x10, 0x60, 0xa2, 0x00, 0x40, 0xf0, 0x10, 0x00, 0x00, 0x18};
    static const uint8_t range[18] = {0, 0, 0, 0xfd, 0, 50, 85, 30, 70, 9, 0, 0x0a, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20};
    static const uint8_t name[18] = {0, 0, 0, 0xfc, 0, 'C', 'I', 'U', 'K', 'I', ' ', 'C', 'R', 'T', 0x0a, 0x20, 0x20, 0x20};
    static const uint8_t dummy[18] = {0, 0, 0, 0x10, 0};
    memset(ddc_crt_edid, 0, sizeof(ddc_crt_edid));
    memcpy(ddc_crt_edid, head, sizeof(head));
    for (unsigned i = 38; i < 54; i++) ddc_crt_edid[i] = 1;       /* no standard timings */
    memcpy(ddc_crt_edid + 54, detailed, 18);
    memcpy(ddc_crt_edid + 72, range, 18);
    memcpy(ddc_crt_edid + 90, name, 18);
    memcpy(ddc_crt_edid + 108, dummy, 18);
    uint8_t sum = 0;
    for (unsigned i = 0; i < 127; i++) sum = (uint8_t)(sum + ddc_crt_edid[i]);
    ddc_crt_edid[127] = (uint8_t)(0x100 - sum);
    return ddc_crt_edid;
}
/* fx-r300 c25 (design 21.45): the same CRT with two more standard timings
 * (E-EDID A2 3.9: byte 1 = width / 8 - 31, byte 2 = aspect << 6 | refresh
 * - 60): 1152x864@75 (0x71 0x4f, DMT 0x15: 108 MHz, 67.5 kHz) and
 * 1400x1050@60 (0x90 0x40, DMT 0x2a: 121.75 MHz, 65.3 kHz), and its
 * range-limit descriptor's maximum pixel clock raised to 130 MHz so both
 * are inside the monitor's range. Test input, not a monitor qualification. */
static uint8_t ddc_wide_edid[128];
static const uint8_t *ddc_wide(void)
{
    memcpy(ddc_wide_edid, ddc_crt(), sizeof(ddc_wide_edid));
    static const uint8_t std[] = {0x71, 0x4f, 0x90, 0x40};
    memcpy(ddc_wide_edid + 38, std, sizeof(std));
    ddc_wide_edid[72 + 9] = 13;                                    /* max pixel clock / 10 MHz */
    uint8_t sum = 0;
    for (unsigned i = 0; i < 127; i++) sum = (uint8_t)(sum + ddc_wide_edid[i]);
    ddc_wide_edid[127] = (uint8_t)(0x100 - sum);
    return ddc_wide_edid;
}
/* c25: the worker test (radeon_kms_worker_test.c) switches the monitor on
 * the VGA DDC line between the two fixtures. */
void rk_ddc_monitor(int wide);
void rk_ddc_monitor(int wide)
{
    ddc_reset();
    ddc_edid = wide ? ddc_wide() : ddc_crt();
}
static void *mem_ptr(void *ctx, uint64_t addr, size_t bytes);
static const struct r3d_mem r3d_mem = {NULL, mem_ptr};

#define USER_ADDR 0x40000000u
#define USER_BUS 0x00e00000u
static unsigned char user_backing[8192] __attribute__((aligned(4096)));
static unsigned user_pins, user_unpins, user_live;
static int user_fault, user_not_plain;
static void *bus_ptr(uint64_t bus, size_t bytes)
{
    if (bus >= USER_BUS && bus - USER_BUS + bytes <= sizeof(user_backing))
        return user_backing + (bus - USER_BUS);
    for (unsigned i = 0; i < DMA_SLOTS; i++)
        if (m.dma[i].cpu && bus >= m.dma[i].bus && bus - m.dma[i].bus + bytes <= m.dma[i].bytes)
            return (uint8_t *)m.dma[i].cpu + (bus - m.dma[i].bus);
    return NULL;
}

#define AGP_APERTURE 0xe0000000u
static void *gpu_ptr(uint64_t addr, size_t bytes)
{
    uint32_t fb = m.reg[MC_FB_LOCATION / 4];
    uint64_t fb_start = (uint64_t)(fb & 0xffff) << 16, fb_end = ((uint64_t)(fb >> 16) << 16) | 0xffff;
    uint32_t agp = m.reg[MC_AGP_LOCATION / 4];
    uint64_t agp_start = (uint64_t)(agp & 0xffff) << 16, agp_end = ((uint64_t)(agp >> 16) << 16) | 0xffff;
    if (addr >= fb_start && addr + bytes - 1 <= fb_end && addr - fb_start + bytes <= VRAM_BYTES)
        return m.vram + (addr - fb_start);
    /* AGP (r300_mc_program: MC_AGP_LOCATION, AGP_BASE): the GPU address maps
     * to the bridge aperture, which the GATT translates per page. */
    if (agp && agp_end > agp_start && addr >= agp_start && addr <= agp_end) {
        uint64_t aper = addr - agp_start + m.reg[AGP_BASE / 4], index = (aper - AGP_APERTURE) >> 12;
        uint64_t span = ((addr & 0xfff) + bytes + 4095) >> 12;
        if (aper < AGP_APERTURE || index + span > GATT_PAGES || !m.gatt[index]) return NULL;
        for (uint64_t k = 1; k < span; k++)   /* a span over pages the GATT keeps contiguous */
            if (m.gatt[index + k] != m.gatt[index] + 4096u * k) return NULL;
        return bus_ptr((uint64_t)m.gatt[index] + (addr & 0xfff), bytes);
    }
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
/* fx-radeonops round after the final round (row 4): an RS100/RS200/RS300
 * IGP of a 256 MiB machine whose BIOS took the top 64 MiB (VRAM_BYTES) for
 * the frame buffer: NB_TOM (0x15c) names [IGP_STOLEN, IGP_STOLEN + 64 MiB)
 * and the BIOS programmed MC_FB_LOCATION to it. Whether NB_TOM takes the
 * AGP_BASE_2 write of r100_mc_program is a hardware question: the model
 * keeps it unless nb_tom_writable. */
#define NB_TOM_REG 0x015cu
#define IGP_STOLEN 0x0c000000u
#define IGP_NB_TOM ((((IGP_STOLEN + VRAM_BYTES - 1u) >> 16) << 16) | (IGP_STOLEN >> 16))
static bool igp_model, nb_tom_writable;
static uint32_t igp_nb_tom = IGP_NB_TOM;
static unsigned nb_tom_writes;

static uint32_t fetch(uint64_t addr)
{
    uint32_t *p = gpu_ptr(addr, 4);
    if (!p) { m.unmapped++; return PACKET2; }
    return *p;
}

static void execute(uint64_t base, uint32_t dwords, uint32_t mask, uint32_t *rptr, uint32_t wptr, bool ring);

/* The DDX's linear type-0 source-copy path. Register definitions and launch
 * order: pristine ATI 6.14.6 radeon_reg.h/radeon_exa_funcs.c, cross-checked
 * with the independent radeon2d_test.c model. Not a tiling/timing model.
 * The existing kernel parser has already validated every relocation. */
static void ddx_linear_copy(uint32_t dimensions)
{
    unsigned width = dimensions & 0x3fff, height = (dimensions >> 16) & 0x3fff;
    uint32_t gui = m.reg[DP_GUI_MASTER_CNTL/4], direction = m.reg[DP_CNTL/4];
    unsigned format = (gui >> 8) & 15u;
    unsigned cpp = format == 2 ? 1 : format == 3 || format == 4 ? 2 : format == 6 ? 4 : 0;
    uint32_t src_po = m.reg[SRC_PITCH_OFFSET/4], dst_po = m.reg[DST_PITCH_OFFSET/4];
    if (!width || !height) return;
    /* Continuation 16: ATI's RADEONPrepareSolid/Solid (radeon_exa_funcs.c):
     * GMC_BRUSH_SOLID_COLOR (13 << 4), ROP3 P (0xf0), no source, the brush
     * colour DP_BRUSH_FRGD_CLR under DP_WRITE_MASK. */
    bool solid = (gui & 0x00ff0000u) == 0x00f00000u && ((gui >> 4) & 15u) == 13u && !(gui & 0x07000001u);
    if (!cpp || (!solid && ((gui & 0x00ff0000u) != 0x00cc0000u || (gui & 0x07000000u) != 0x02000000u)) ||
        ((src_po | dst_po) & 0xc0000000u) || (direction & 0x18u) || width > 8192 || height > 8192) {
        fprintf(stderr, "unsupported DDX 2D model gui=%08x direction=%08x\n", gui, direction);
        m.faults++; return;
    }
    uint64_t src = (uint64_t)(src_po & 0x3fffffu) << 10, dst = (uint64_t)(dst_po & 0x3fffffu) << 10;
    unsigned sp = ((src_po >> 22) & 0xffu) * 64u, dp = ((dst_po >> 22) & 0xffu) * 64u;
    int sx = m.reg[SRC_Y_X/4] & 0x3fff, sy = (m.reg[SRC_Y_X/4] >> 16) & 0x3fff;
    int dx = m.reg[DST_Y_X/4] & 0x3fff, dy = (m.reg[DST_Y_X/4] >> 16) & 0x3fff;
    uint32_t top = gui & 8 ? m.reg[SC_TOP_LEFT/4] : 0;
    uint32_t bottom = gui & 8 ? m.reg[SC_BOTTOM_RIGHT/4] : m.reg[DEFAULT_SC_BOTTOM_RIGHT/4];
    for (unsigned row = 0; row < height; row++) for (unsigned col = 0; col < width; col++) {
        int ox = direction & 1 ? (int)col : -(int)col;
        int oy = direction & 2 ? (int)row : -(int)row;
        int x = dx + ox, y = dy + oy;
        if (x < (int)(top & 0x3fff) || y < (int)((top >> 16) & 0x3fff) ||
            x > (int)(bottom & 0x3fff) || y > (int)((bottom >> 16) & 0x3fff)) continue;
        if ((!solid && (sx + ox < 0 || sy + oy < 0 || (unsigned)(sx + ox) * cpp + cpp > sp)) || x < 0 || y < 0 ||
            (unsigned)x * cpp + cpp > dp) {
            m.faults++; return;
        }
        uint32_t brush = m.reg[DP_BRUSH_FRGD_CLR/4];
        uint8_t *s = solid ? (uint8_t *)&brush :
            gpu_ptr(src + (uint64_t)(sy + oy) * sp + (unsigned)(sx + ox) * cpp, cpp);
        uint8_t *d = gpu_ptr(dst + (uint64_t)y * dp + (unsigned)x * cpp, cpp);
        if (!s || !d) { m.unmapped++; return; }
        for (unsigned byte = 0; byte < cpp; byte++) {
            uint8_t mask = gui & (1u << 30) ? 0xff : (uint8_t)(m.reg[DP_WRITE_MASK/4] >> (byte * 8));
            d[byte] = (d[byte] & (uint8_t)~mask) | (s[byte] & mask);
        }
    }
}

/* Component-fixture preconditions, not DDX ScreenInit: scissor/write mask
 * as RADEONEngineInit establishes, forward direction as an ATI PrepareCopy
 * establishes. The real copy overwrites pitches, coordinates and ROP. */
void rk_ddx_model_2d_state(void)
{
    m.reg[DP_CNTL/4] = 3;
    m.reg[DP_WRITE_MASK/4] = 0xffffffffu;
    m.reg[DEFAULT_SC_BOTTOM_RIGHT/4] = 0x1fff1fffu;
}
/* Continuation c21 (design 21.33): pixels the 3D engine model wrote, so a
 * fixture can prove its drawing went through the 3D pipeline. */
unsigned rk_ddx_model_3d_pixels(void)
{
    if (classic_family) { unsigned pixels, errors; r1d_stats(r1d, &pixels, &errors); return pixels; }
    struct r3d_stats st;
    r3d_get_stats(r3d, &st);
    return st.pixels;
}
unsigned rk_ddx_model_3d_errors(void)
{
    if (classic_family) { unsigned pixels, errors; r1d_stats(r1d, &pixels, &errors); return errors; }
    struct r3d_stats st;
    r3d_get_stats(r3d, &st);
    if (st.unsupported) fprintf(stderr, "live Gallium model: %s\n", st.last_unsupported);
    return st.unsupported + m.r3d_unsupported;
}
unsigned rk_ddx_model_classic_states(void);
unsigned rk_ddx_model_classic_states(void) { return r1d_states(r1d); }

/* A register write the CP performs (from the ring or an IB). */
static void cp_write(uint32_t reg, uint32_t value, bool from_ib)
{
    if (reg >= REG_BYTES) return;
    if (from_ib) m.ib_reg_writes++;
    if (!from_ib && reg == CP_RESYNC_ADDR) {
        if (m.resyncs && value != m.resync_scratch) m.resync_scratch_changes++;
        m.resync_scratch = value;
        m.resyncs++;
    }
    if (!from_ib && reg == RB3D_DSTCACHE_CTLSTAT && value == RB3D_DC_FINISH) m.dc_finishes++;
    if (reg == GEN_INT_STATUS) { if (value & SW_INT_FIRE) { m.reg[reg / 4] |= SW_INT_TEST; m.sw_ints++; } return; }
    m.reg[reg / 4] = value;
    if (from_ib && reg == DST_HEIGHT_WIDTH) ddx_linear_copy(value);
    if (classic_family) r1d_write(r1d, reg, value);
    else if (r3d) r3d_write(r3d, reg, value);
    if (reg >= SCRATCH_REG0 && reg < SCRATCH_REG0 + 32) {
        unsigned n = (reg - SCRATCH_REG0) / 4;
        if (m.reg[SCRATCH_UMSK / 4] & (1u << n)) {
            uint32_t *p = gpu_ptr((uint64_t)m.reg[SCRATCH_ADDR / 4] + 4 * n, 4);
            if (p) { *p = value; m.scratch_writebacks++; } else m.unmapped++;
        }
    }
    if (reg == CP_IB_BUFSZ && m.hang_at_ib) { m.hang_at_ib = 0; m.cp_hung = 1; return; }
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
    while (*rptr != wptr && guard++ < (1u << 20) && !m.cp_hung) {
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
            } else if (classic_family && n == count) {
                (void)r1d_packet(r1d, op, body, n, &r3d_mem);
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
    case 0x60: case 0x64: case 0x68: case 0x6c: {
        /* Radeon GPIO_DDC Y bits sample open-drain pins, not the output
         * latch. Without a monitor, released SDA/SCL are pulled high
         * (NXP UM10204 3.1.1/3.1.6), so a probe receives NACK. A driven
         * low pin remains low. Masks: Linux radeon_reg.h GPIO_A/Y/EN_0/1.
         * A zero register array falsely holds SCL low forever in a model
         * whose clock advances only on delay, unlike the real timer.
         * Continuation 16: a DDC2B monitor (ddc_edid) on the VGA DDC pins
         * also pulls SDA low while it acknowledges or sends a zero bit. */
        unsigned value = m.reg[reg / 4] & ~0x300u;
        for (unsigned bit = 0; bit < 2; bit++)
            if (!(value & (1u << (16 + bit))) || (value & (1u << bit))) value |= 1u << (8 + bit);
        if (reg == DDC_MONITOR_LINE && ddc_edid && !ddc.slave_sda) value &= ~(1u << 8);
        return value;
    }
    case RBBM_STATUS:                          /* 64 free FIFO entries; GUI idle unless hung */
        return 0x40 | (m.cp_hung ? GUI_ACTIVE : 0) | (m.reset_fails ? GA_BUSY | GUI_ACTIVE : 0);
    case MC_STATUS: return (1u << 4) | (1u << 2); /* R300_MC_IDLE / RADEON_MC_IDLE */
    case CP_RB_RPTR: return m.rptr;
    case PCIE_DATA: return m.pcie[m.reg[PCIE_INDEX / 4] & 0xff];
    case CLOCK_CNTL_DATA: {
        /* Continuation 16: PPLL_REF_DIV (0x03) and P2PLL_REF_DIV (0x2b)
         * bit 15 is ATOMIC_UPDATE_W when written and ATOMIC_UPDATE_R
         * (pending) when read (Linux radeon_reg.h:1523-1581). The model's
         * PLL latches the new dividers at once: the update has completed
         * when software looks (radeon_legacy_crtc.c radeon_pll_write_update
         * has an unbounded upstream poll, supervised in the port view). */
        unsigned index = m.reg[CLOCK_CNTL_INDEX / 4] & 0x3f;
        if (m.pll_busy_index && index == m.pll_busy_index) {
            m.pll_reads++;
            if (!m.pll_clear_after || m.pll_reads <= m.pll_clear_after) return m.pll[index] | 0x8000u;
        }
        if (index == 0x03 || index == 0x2b) m.pll[index] &= ~0x8000u;
        return m.pll[index];
    }
    default: return reg < REG_BYTES ? m.reg[reg / 4] : 0xffffffffu;
    }
}

static void reg_store(unsigned reg, unsigned value);
static void irq_check(void);
/* Every register write of the module (through the owner's lent accessor):
 * the model reacts, then the interrupt line is sampled (decision D5). */
static void reg_write(void *ctx, unsigned reg, unsigned value)
{
    (void)ctx;
    reg_store(reg, value);
    irq_check();
}

static void reg_store(unsigned reg, unsigned value)
{
    if (reg >= REG_BYTES) return;
    switch (reg) {
    case CP_ME_RAM_ADDR: m.me_addr = value; return;
    case CP_ME_RAM_DATAH: m.me_hi = value & 0xff; return;
    case CP_ME_RAM_DATAL: m.me_ram[m.me_addr++ & 255] = (uint64_t)m.me_hi << 32 | value; m.me_words++; return;
    case PCIE_DATA: m.pcie[m.reg[PCIE_INDEX / 4] & 0xff] = value; return;
    case CLOCK_CNTL_DATA:
        if (m.pll_busy_index && (m.reg[CLOCK_CNTL_INDEX / 4] & 0x3f) == m.pll_busy_index &&
            (value & 0x8000u)) m.pll_updates++;
        m.pll[m.reg[CLOCK_CNTL_INDEX / 4] & 0x3f] = value; return;
    case GEN_INT_STATUS: m.reg[reg / 4] &= ~value; return; /* write 1 to clear */
    case NB_TOM_REG:   /* NB_TOM on an IGP, AGP_BASE_2 on the discrete chips */
        if (igp_model && (nb_tom_writes++, !nb_tom_writable)) return;
        m.reg[reg / 4] = value; return;
    case DDC_MONITOR_LINE:
        m.reg[reg / 4] = value;
        if (ddc_edid) ddc_pins(value);
        return;
    case RBBM_SOFT_RESET:
        m.reg[reg / 4] = value;
        if ((value & SOFT_RESET_CP) && !m.reset_fails) { m.cp_hung = 0; m.rptr = 0; m.soft_resets++; }
        return;
    case CP_RB_WPTR:
        m.reg[reg / 4] = value;
        if (m.reg[CP_RB_CNTL / 4] & RB_RPTR_WR_ENA) m.rptr = m.reg[CP_RB_RPTR_WR / 4];
        if (cp_async) m.cp_pending = 1;
        else process_ring();
        return;
    default: m.reg[reg / 4] = value;
    }
}

static unsigned char reg_read8(void *ctx, unsigned reg) { (void)ctx; return ((uint8_t *)m.reg)[reg]; }
static void reg_write8(void *ctx, unsigned reg, unsigned char value) { (void)ctx; ((uint8_t *)m.reg)[reg] = value; }

/* ---- the platform --------------------------------------------------------- */
static unsigned long long live_allocs;
static size_t fail_alloc_bytes, captured_alloc_bytes;
static bool capture_alloc_bytes;
static unsigned fail_alloc_match, fail_alloc_seen;
static unsigned diagnostic_fail_at, diagnostic_allocations;
static void *p_alloc(void *ctx, size_t n)
{
    (void)ctx;
    if (diagnostic_fail_at && ++diagnostic_allocations == diagnostic_fail_at) return NULL;
    if (capture_alloc_bytes) captured_alloc_bytes = n;
    if (n == fail_alloc_bytes && ++fail_alloc_seen == fail_alloc_match) return NULL;
    void *p = malloc(n);
    if (p) live_allocs++;
    return p;
}
static void p_free(void *ctx, void *p) { (void)ctx; if (p) { live_allocs--; free(p); } }
static linuxdrm_u64 p_now(void *ctx) { (void)ctx; return m.pll_stopped_clock ? 0 : (linuxdrm_u64)m.clock_us * 1000u; }
static void irq_check(void);
static void cp_run(void)
{
    if (!m.cp_pending) return;
    m.cp_pending = 0;
    process_ring();
}
static void p_delay(void *ctx, unsigned us) { (void)ctx; m.clock_us += us; cp_run(); irq_check(); }
/* One wait step of the owner: the model's clock advances 1 ms, the CP runs
 * (cp_async), and the line is sampled. */
static void p_step(void *ctx) { (void)ctx; m.clock_us += 1000; cp_run(); irq_check(); }

/* ---- the layer's page service (linuxdrm.h dma_alloc_run, 12.1/12.3):
 * physically contiguous runs, a bus address below the limit, a hole of one
 * page between runs so that a walk past a run's end never lands in another. */
static void *dma_take(size_t bytes, uint32_t limit, uint32_t *bus)
{
    for (unsigned i = 0; i < DMA_SLOTS; i++)
        if (!m.dma[i].cpu) {
            size_t rounded = (bytes + 4095) & ~(size_t)4095;
            if (m.next_bus + rounded - 1 > limit) return NULL;
            if (ftruncate(dma_fd, (off_t)(m.next_bus + rounded))) return NULL;
            void *p = mmap(NULL, rounded, PROT_READ | PROT_WRITE, MAP_SHARED, dma_fd, (off_t)m.next_bus);
            if (p == MAP_FAILED) return NULL;
            memset(p, 0, rounded);
            m.dma[i].cpu = p; m.dma[i].bus = m.next_bus; m.dma[i].bytes = rounded;
            m.next_bus += rounded + 4096;
            *bus = (uint32_t)m.dma[i].bus;
            return p;
        }
    return NULL;
}
static void dma_give(void *cpu, uint64_t bus)
{
    /* Round 5 (review finding 3): a page the CP may still fetch from. */
    if ((m.reg[CP_CSQ_CNTL / 4] >> 28) && (m.config[4] & 4)) m.freed_live++;
    for (unsigned i = 0; i < DMA_SLOTS; i++)
        if (m.dma[i].cpu == cpu && m.dma[i].bus == bus) {
            CHECK(!munmap(cpu, m.dma[i].bytes)); memset(&m.dma[i], 0, sizeof(m.dma[i])); return;
        }
    fprintf(stderr, "dma_free of an unknown block\n");
    failures++;
}
static void *p_dma_alloc(void *ctx, uint32_t *bus) { (void)ctx; return dma_take(4096, 0xffffffffu, bus); }
static void p_dma_free(void *ctx, void *page, uint32_t bus) { (void)ctx; dma_give(page, bus); }
static void *p_dma_alloc_run(void *ctx, uint32_t pages, uint32_t limit, uint32_t *bus)
{ (void)ctx; return dma_take((size_t)pages << 12, limit, bus); }
static void p_dma_free_run(void *ctx, void *virt, uint32_t bus, uint32_t pages) { (void)ctx; (void)pages; dma_give(virt, bus); }
static unsigned dma_live(void) { unsigned n = 0; for (unsigned i = 0; i < DMA_SLOTS; i++) n += m.dma[i].cpu != NULL; return n; }
/* Real virtual aliases of discontiguous DMA pages. Unlike a gather/copyback
 * model this preserves immediately visible writes and independent views. */
static void *p_vmap(void *ctx, void *const *pages, const uint32_t *bus, uint32_t count, int caching)
{
    (void)ctx; (void)caching;
    if (!count || !pages || !bus || count > UINT32_MAX / 4096u) return NULL;
    unsigned slot;
    for (slot = 0; slot < 128 && dma_views[slot].address; slot++) {}
    if (slot == 128) return NULL;
    size_t bytes = (size_t)count * 4096;
    void *view = mmap(NULL, bytes, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (view == MAP_FAILED) return NULL;
    for (uint32_t i = 0; i < count; i++) {
        bool valid = false;
        for (unsigned j = 0; j < DMA_SLOTS; j++) {
            if (!m.dma[j].cpu || bus[i] < m.dma[j].bus || (bus[i] & 4095)) continue;
            uint64_t off = bus[i] - m.dma[j].bus;
            if (off + 4096 <= m.dma[j].bytes && (char *)pages[i] == (char *)m.dma[j].cpu + off) {
                valid = true; break;
            }
        }
        if (!valid || mmap((char *)view + (size_t)i * 4096, 4096, PROT_READ | PROT_WRITE,
                           MAP_SHARED | MAP_FIXED, dma_fd, (off_t)bus[i]) == MAP_FAILED) {
            CHECK(!munmap(view, bytes)); return NULL;
        }
    }
    dma_views[slot].address = view; dma_views[slot].pages = count;
    return view;
}
static void p_vunmap(void *ctx, void *view, uint32_t count)
{
    (void)ctx;
    for (unsigned i = 0; i < 128; i++) if (dma_views[i].address == view && dma_views[i].pages == count) {
        CHECK(!munmap(view, (size_t)count * 4096));
        dma_views[i].address = NULL; dma_views[i].pages = 0;
        return;
    }
    CHECK(false);
}
static void test_dma_views(void)
{
    uint32_t bus[2];
    void *pages[2] = {p_dma_alloc(NULL, &bus[0]), p_dma_alloc(NULL, &bus[1])};
    CHECK(pages[0] && pages[1] && bus[1] != bus[0] + 4096);
    unsigned char *a = p_vmap(NULL, pages, bus, 2, 0), *b = p_vmap(NULL, pages, bus, 2, 0);
    CHECK(a && b && a != b);
    if (a && b) {
        ((unsigned char *)pages[0])[31] = 0x71;
        CHECK(a[31] == 0x71 && b[31] == 0x71);
        a[4096 + 42] = 0x82;
        CHECK(b[4096 + 42] == 0x82 && ((unsigned char *)pages[1])[42] == 0x82);
        p_vunmap(NULL, a, 2);
        CHECK(b[4096 + 42] == 0x82);
        p_vunmap(NULL, b, 2);
    }
    uint32_t wrong[2] = {bus[0], bus[1] + 4096};
    CHECK(!p_vmap(NULL, pages, wrong, 2, 0)); /* partial alias is rolled back */
    for (unsigned i = 0; i < 128; i++) CHECK(!dma_views[i].address);
    p_dma_free(NULL, pages[0], bus[0]); p_dma_free(NULL, pages[1], bus[1]);
    puts("DMA vmap model: two discontiguous page aliases, immediate coherence, independent unmap and refusal PASS");
}
static linuxdrm_u64 p_ram_bytes(void *ctx) { (void)ctx; return 256ull << 20; }

/* ---- decision D5: the PCI line (linuxdrm.h irq_attach, 12.5) ---------------
 * Level-triggered INTx: asserted while GEN_INT_STATUS & GEN_INT_CNTL has a
 * bit (the SW interrupt of the fence, r100_irq_set/r100_irq_ack). The CPU
 * masks interrupts while the layer holds an irqsave lock (irq_save depth);
 * a line asserted then is delivered at the irq_restore that unmasks, as on
 * the i686. mode: 0 the line is attached (interrupt mode), 1 no proven
 * route (-ENODEV: polled mode), 2 the attach fails otherwise. */
static struct {
    int mode, attached, detach_busy;
    unsigned line, depth, delivered, claimed, masked_deliveries, attaches, detaches;
    int pending;
} irq;
static int p_irq_attach(void *ctx, uint32_t line)
{
    (void)ctx;
    if (irq.mode == 1) return -19;
    if (irq.mode == 2) return -16;
    irq.attached = 1; irq.line = line; irq.attaches++;
    return 0;
}
static int p_irq_detach(void *ctx, uint32_t line)
{
    (void)ctx;
    if (irq.detach_busy) { irq.detach_busy--; return -16; }
    if (line == irq.line) { irq.attached = 0; irq.detaches++; }
    return 0;
}
static int line_asserted(void) { return (m.reg[GEN_INT_STATUS / 4] & m.reg[GEN_INT_CNTL / 4] & SW_INT_TEST) != 0; }
static void deliver(void)
{
    struct linuxdrm_device *d = radeon_kms_layer_device();
    if (!d) return;
    irq.depth++;                       /* the CPU masks interrupts for the handler */
    int claimed = linuxdrm_irq(d);
    irq.depth--;
    irq.delivered++;
    irq.claimed += (unsigned)claimed;
}
static void irq_check(void)
{
    if (!irq.attached || irq.mode != 0 || !line_asserted()) return;
    if (irq.depth) { irq.pending = 1; return; }
    deliver();
}
static unsigned long p_irq_save(void *ctx) { (void)ctx; return irq.depth++; }
static void p_irq_restore(void *ctx, unsigned long flags)
{
    (void)ctx;
    irq.depth = (unsigned)flags;
    if (!irq.depth && irq.pending) {
        irq.pending = 0;
        if (irq.attached && irq.mode == 0 && line_asserted()) { irq.masked_deliveries++; deliver(); }
    }
}
static void p_wake(void *ctx) { (void)ctx; }

/* ---- the AGP bridge seam (linuxdrm.h struct linuxdrm_agp, 12.4) ----------- */
static struct {
    int present, acquired, enabled_mode, bound_objects, cant_use_aperture;
    struct { uint32_t pages; int used, bound; uint32_t pg_start; } obj[64];
    unsigned binds, unbinds, flushes;
    /* round 8: the bridge as a test sets it (0: the i845 AGP 2.0 defaults
     * below); gatt_dead: binds succeed but the GATT never translates (an
     * AGP that fails underneath the driver: the CP cannot fetch) */
    uint32_t mode, aperture_bytes, version_major;
    uint16_t vendor, device;
    int gatt_dead;
} agpb;
/* round 8: the chip's AGP_STATUS (0: the model's default) and the
 * function's subsystem IDs given to the module (upstream's quirk list) */
static uint32_t chip_agp_status;
static unsigned subsys_vendor, subsys_device;
static int a_acquire(void *ctx) { (void)ctx; if (agpb.acquired) return -16; agpb.acquired = 1; return 0; }
static void a_release(void *ctx) { (void)ctx; agpb.acquired = 0; }
static int a_info(void *ctx, struct linuxdrm_agp_info *i)
{
    (void)ctx;
    if (!agpb.present) return -19;
    memset(i, 0, sizeof(*i));
    i->mode = agpb.mode ? agpb.mode : 0x1f000207u;   /* AGP 2.0 status: 4x/2x/1x, fast writes, 32 requests */
    i->aperture_base = AGP_APERTURE; i->aperture_bytes = agpb.aperture_bytes ? agpb.aperture_bytes : GATT_PAGES * 4096u;
    i->max_memory_pages = i->aperture_bytes / 4096u;
    i->vendor = agpb.vendor ? agpb.vendor : 0x8086; i->device = agpb.vendor ? agpb.device : 0x1a30;   /* an i845 */
    i->version_major = agpb.version_major ? agpb.version_major : 2;
    i->cant_use_aperture = agpb.cant_use_aperture;
    return 0;
}
static int a_enable(void *ctx, uint32_t mode) { (void)ctx; agpb.enabled_mode = (int)mode; return 0; }
static int a_alloc(void *ctx, uint32_t pages, int cached, uint32_t *handle)
{
    (void)ctx; (void)cached;
    for (unsigned i = 0; i < 64; i++)
        if (!agpb.obj[i].used) { agpb.obj[i].used = 1; agpb.obj[i].pages = pages; *handle = i; return 0; }
    return -12;
}
static int a_bind(void *ctx, uint32_t handle, uint32_t pg_start, const uint32_t *bus, uint32_t pages)
{
    (void)ctx;
    if (handle >= 64 || !agpb.obj[handle].used || pg_start + pages > GATT_PAGES) return -22;
    for (uint32_t i = 0; i < pages; i++) m.gatt[pg_start + i] = agpb.gatt_dead ? 0 : bus[i];
    agpb.obj[handle].bound = 1; agpb.obj[handle].pg_start = pg_start; agpb.binds++;
    return 0;
}
static int a_unbind(void *ctx, uint32_t handle)
{
    (void)ctx;
    if (handle >= 64 || !agpb.obj[handle].bound) return -22;
    for (uint32_t i = 0; i < agpb.obj[handle].pages; i++) m.gatt[agpb.obj[handle].pg_start + i] = 0;
    agpb.obj[handle].bound = 0; agpb.unbinds++;
    return 0;
}
static void a_free(void *ctx, uint32_t handle) { (void)ctx; if (handle < 64) memset(&agpb.obj[handle], 0, sizeof(agpb.obj[0])); }
static int a_flush(void *ctx) { (void)ctx; agpb.flushes++; return 0; }
static const struct linuxdrm_agp agp_seam = {NULL, a_acquire, a_release, a_info, a_enable, a_alloc, a_bind, a_unbind,
                                             a_free, a_flush};
static unsigned agp_live(void) { unsigned n = 0; for (unsigned i = 0; i < 64; i++) n += agpb.obj[i].used; return n; }

/* Decision D3: the layer's revoke of client mappings (drm_vma_node_unmap ->
 * unmap_mapping_range) of the device's address space. */
static struct { unsigned count; unsigned long long offset[64], bytes[64]; } revoked;
/* A revoke of [offset, offset + bytes) among the last 64. */
static int revoked_range(unsigned long long offset, unsigned long long bytes)
{
    for (unsigned i = 0; i < 64 && i < revoked.count; i++)
        if (revoked.offset[i] == offset && revoked.bytes[i] == bytes) return 1;
    return 0;
}
static void p_unmap(void *ctx, const void *mapping, linuxdrm_u64 offset, linuxdrm_u64 bytes)
{
    (void)ctx; (void)mapping;
    revoked.offset[revoked.count % 64] = offset;
    revoked.bytes[revoked.count % 64] = bytes;
    revoked.count++;
}

static enum { FW_OK, FW_MISSING, FW_ODD } firmware_mode;
static char firmware_last[64];
static unsigned firmware_live;
/* The kernel's firmware hook (linuxdrm.h firmware, 12.6): the image's copy
 * of a Linux firmware name, here the vendored linux-firmware files. */
static int p_firmware(void *ctx, const char *name, const void **data, size_t *bytes, void **cookie)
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
    *cookie = buf;
    firmware_live++;
    return 0;
}
static void p_firmware_release(void *ctx, void *cookie) { (void)ctx; if (cookie) { firmware_live--; free(cookie); } }
static int config_fail; /* round 5: the configuration space refuses every access */
static int p_config(void *ctx, int write, unsigned where, unsigned bytes, unsigned *value)
{
    (void)ctx;
    if (config_fail) return -5;
    if (write) memcpy(m.config + where, value, bytes);
    else { *value = 0; memcpy(value, m.config + where, bytes); }
    return 0;
}
static unsigned long p_from_user(void *ctx, void *to, unsigned long long from, unsigned long n)
{ (void)ctx; if (!n) return 0; if (!from) return n; memcpy(to, (const void *)(uintptr_t)from, n); return 0; }
static unsigned long p_to_user(void *ctx, unsigned long long to, const void *from, unsigned long n)
{ (void)ctx; if (!n) return 0; if (!to) return n; memcpy((void *)(uintptr_t)to, from, n); return 0; }
static bool verbose, classic_only;
void rk_warn_observe(const char *file, int line, const char *what);
void rk_warn_observe(const char *file, int line, const char *what)
{
    fprintf(stderr, "[linux-host] WARN device=%04x %s:%d %s\n", *(unsigned short *)(m.config+2), file, line, what);
}
int __real_ldrm_warn(const char *, int, const char *);
void rk_warn_observe(const char *, int, const char *);
int __wrap_ldrm_warn(const char *file, int line, const char *what)
{
    rk_warn_observe(file, line, what);
    return __real_ldrm_warn(file, line, what);
}

/* fx-radeonops row 4: the newest records, bounded, for the IGP checks. */
static char log_tail[16384];
static size_t log_tail_used;
static void log_reset(void) { log_tail_used = 0; log_tail[0] = 0; }
static bool log_seen(const char *text) { return strstr(log_tail, text) != NULL; }
static void p_log(void *ctx, const char *line)
{
    (void)ctx;
    size_t n = strlen(line);
    if (n + 2 > sizeof(log_tail)) n = sizeof(log_tail) - 2;
    if (log_tail_used + n + 2 > sizeof(log_tail)) log_reset();
    memcpy(log_tail + log_tail_used, line, n);
    log_tail_used += n;
    log_tail[log_tail_used++] = '\n';
    log_tail[log_tail_used] = 0;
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

#define REG_BASE 0xe9000000ull
#define APER_BASE 0xd0000000ull
static void model_reset(unsigned device, unsigned bus, unsigned family)
{
    classic_family = family < CHIP_R300;
    if (r1d) {
        r1d_reset(r1d, family >= CHIP_R200);
        r1d_broken_stencil(r1d, family == CHIP_R100);
    }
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
    /* Round 7: the chip's AGP status register (radeon_reg.h RADEON_AGP_STATUS
     * 0x0f5c, read by radeon_agp_init for families up to RV350,
     * radeon_agp.c 254-258): an AGP 2.0 signalling part, 4x/2x/1x, fast
     * writes, 4 GiB, side band, 32 requests. */
    m.reg[0x0f5c / 4] = bus == RK_BUS_AGP ? (chip_agp_status ? chip_agp_status : 0x1f000237u) : 0;
    /* PCI configuration space: vendor/device, command (memory, I/O), status
     * with a capability list holding the bus's capability. */
    m.config[0] = 0x02; m.config[1] = 0x10; m.config[2] = (uint8_t)device; m.config[3] = (uint8_t)(device >> 8);
    m.config[4] = 0x03; m.config[6] = 0x10; m.config[0x34] = 0x50;
    m.config[0x50] = bus == RK_BUS_AGP ? 0x02 : bus == RK_BUS_PCIE ? 0x10 : 0x01; m.config[0x51] = 0;
    m.config[8] = 0x01;                              /* revision */
    /* The scratch registers as the VGA BIOS leaves them. */
    m.reg[BIOS_6_SCRATCH / 4] = 0x00000005;
    m.reg[BIOS_7_SCRATCH / 4] = 0x00000000;
    unsigned igp_family = 0, igp_flags = 0;
    igp_model = !rk_identify(device, &igp_family, &igp_flags) && (igp_flags & RADEON_IS_IGP);
    nb_tom_writes = 0;
    if (igp_model) { m.reg[NB_TOM_REG / 4] = igp_nb_tom; m.reg[MC_FB_LOCATION / 4] = IGP_NB_TOM; }
}

/* ---- synthetic VGA BIOS images ----------------------------------------------
 * COMBIOS (radeon_bios.c radeon_get_bios, radeon_combios.c): signature, the
 * PCI data structure (code type 0 = x86 at +0x14), the header pointer at
 * 0x48 (header +4 neither "ATOM" nor "MOTA"), the header size at +6 and the
 * PLL information table at header +0x30 (combios_get_table_offset,
 * radeon_combios_get_clock_info offsets). ATOM (atom.c atom_parse,
 * atom.h): " 761295520" at 0x30, the ROM header at 0x48 with "ATOM" at +4,
 * the command/data master tables and an empty IIO program. Version-1.1
 * SupportedDevicesInfo and FirmwareInfo metadata follow atombios.h's
 * packed layout; all other entries remain absent. These are synthetic
 * test connectors/clocks, never copied board firmware or monitor evidence. */
static void put16(unsigned off, unsigned v) { rom_image[off] = (uint8_t)v; rom_image[off + 1] = (uint8_t)(v >> 8); }
static void put32(unsigned off, unsigned v) { put16(off, v & 0xffff); put16(off + 2, v >> 16); }
#define COMBIOS_SCLK 32500u /* 325 MHz in 10 kHz units */
#define COMBIOS_MCLK 31000u
#define ATOM_SCLK 50000u
#define ATOM_MCLK 50000u
static bool atom_display_tables = true;
/* fx-radeonops final round: a COMBIOS PowerPlay table (0: none) behind the
 * mobile information table, which radeon_combios_get_power_modes reads for
 * a RADEON_IS_MOBILITY board (radeon_combios.c: header +0x42 the mobile
 * table, its +0x11 the PowerPlay table; rev, misc at +0x5, mclk +0x7, sclk
 * +0xb, the voltage GPIO at +0x10 (rev < 6) or through a voltage table
 * (rev >= 6), misc2 +0x13 (rev > 4), PCIe lanes +0x15 (rev > 6)).
 * Synthetic values, never copied board firmware. */
static unsigned combios_powerplay;
#define PP_SCLK 20000u      /* the battery state's 200 MHz */
#define PP_MCLK 20000u
#define PP_GPIO_REG 0x019cu /* RADEON_GPIOPAD_A */
#define PP_GPIO_BIT 13u
#define PP_MISC (0x4u | 0x8u | 0x100u) /* GPIO voltage drop, active high; reduced-speed SCLK */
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
        /* fx-r300 c22: the memory configuration table at header +0x48
         * (combios_get_table_offset COMBIOS_MEM_CONFIG_TABLE), which every
         * COMBIOS POST uses: a re-post (radeon_combios_asic_init at
         * radeon_resume_kms) writes CONFIG_MEMSIZE from it
         * (combios_write_ram_size: revision 0 at offset - 1, R200 and later:
         * the size in MiB at offset). An empty list follows and the RAM
         * reset table (two bytes after its terminator) is empty (0xff). */
        put16(0x100 + 0x48, 0x281);
        rom_image[0x280] = 0;
        rom_image[0x281] = (uint8_t)(VRAM_BYTES >> 20);
        rom_image[0x282] = 0;
        rom_image[0x285] = 0xff;
        /* COMBIOS_DETECTED_MEM_TABLE: misc (+0x5e), rev 1, detected
         * memory pointer at +7; rev 0, MEM_CNTL at +1, MiB at +5.
         * Pre-R200's fallback memory-config table is a probe list, not
         * the R200 scalar size above. A posted model board supplies its
         * detected size so an actual POST on thaw/reload preserves it. */
        put16(0x100 + 0x5e, 0x2c0); rom_image[0x2c0] = 1;
        put16(0x2c0 + 7, 0x2e0); rom_image[0x2e0] = 0;
        put32(0x2e0 + 1, 1); put16(0x2e0 + 5, VRAM_BYTES >> 20);
        /* This matrix models an external CRT, including on Mobility RV380.
         * Declare that board wiring in COMBIOS instead of triggering the
         * no-table heuristic's unmodelled LVDS panel. Original parser:
         * radeon_combios.c COMBIOS_CONNECTOR_INFO_TABLE at header +0x50;
         * entry type CRT=2, DDC_VGA=3, primary DAC=0, zero terminator. */
        unsigned family = 0, flags = 0;
        unsigned device = m.config[2] | (unsigned)m.config[3] << 8;
        /* Malformed/unknown identities are also intentional refusal inputs
         * elsewhere in this fixture; keep their generic ROM unchanged. */
        if (!rk_identify(device, &family, &flags) && family == CHIP_RV380 &&
            (flags & 0x00010000u)) { /* RADEON_IS_MOBILITY */
            put16(0x100 + 0x50, 0x2a0);
            put16(0x2a2, (2u << 12) | (3u << 8));
        }
        if (combios_powerplay) {
            put16(0x100 + 0x42, 0x340);              /* COMBIOS_MOBILE_INFO_TABLE */
            put16(0x340 + 0x11, 0x360);              /* its PowerPlay table */
            rom_image[0x360] = (uint8_t)combios_powerplay;
            put16(0x360 + 0x5, PP_MISC);
            put32(0x360 + 0x7, PP_MCLK);
            put32(0x360 + 0xb, PP_SCLK);
            if (combios_powerplay < 6) {
                put16(0x360 + 0x10, PP_GPIO_REG / 4);
                rom_image[0x360 + 0x12] = PP_GPIO_BIT;
            } else {
                rom_image[0x360 + 0x10] = 1;         /* one voltage entry */
                put16(0x360 + 0x11, 0x380);
                put16(0x380, PP_GPIO_REG / 4);
                rom_image[0x382] = PP_GPIO_BIT;
            }
            put16(0x360 + 0x13, 1u << 8);            /* misc2: 33 us voltage delay */
            rom_image[0x360 + 0x15] = 4;             /* rev > 6: four PCIe lanes */
        }
    } else {
        memcpy(rom_image + 0x104, "ATOM", 4);
        put16(0x100 + 0x10, 0x180);                  /* ATOM_ROM_MSG_PTR */
        memcpy(rom_image + 0x180, "CIUKI TEST ATOM", 15);
        put16(0x100 + 0x1e, 0x300);                  /* command master table */
        put16(0x100 + 0x20, 0x400);                  /* data master table */
        put16(0x300, 4 + 2 * 81); put16(0x400, 4 + 2 * 34);
        put16(0x400 + 0x32, 0x500);                  /* IndirectIOAccess: empty program */
        rom_image[0x500] = 0;
        /* ATOM_MASTER_LIST_OF_DATA_TABLES: FirmwareInfo is entry 4,
         * SupportedDevicesInfo entry 9 (the common header is four bytes).
         * ATOM_FIRMWARE_INFO 1.1, original atombios.h:2506-2538. */
        put16(0x400 + 4 + 2 * 4, 0x600);
        put16(0x600, 89); rom_image[0x602] = rom_image[0x603] = 1;
        put32(0x600 + 8, ATOM_SCLK); put32(0x600 + 12, ATOM_MCLK);
        put32(0x600 + 24, 55000); put32(0x600 + 28, 55000); put32(0x600 + 32, 35000);
        put16(0x600 + 60, 100); put16(0x600 + 62, 3000); put16(0x600 + 64, 20000);
        put16(0x600 + 66, 100); put16(0x600 + 68, 3000); put16(0x600 + 70, 20000);
        put16(0x600 + 72, 35000); put16(0x600 + 74, 100); put16(0x600 + 76, 3000);
        put16(0x600 + 78, 20000); put16(0x600 + 82, 2700);
        if (atom_display_tables) {
            /* ATOM_SUPPORTED_DEVICES_INFO 1.1: ten connector pairs,
             * CRT1 (bit 0) and DFP1 (bit 3), original header:7448-7501.
             * Connector high nibble/type, low nibble/DAC; distinct muxes
             * prevent the parser from combining VGA and DVI into DVI-I. */
            put16(0x400 + 4 + 2 * 9, 0x700);
            put16(0x700, 26); rom_image[0x702] = rom_image[0x703] = 1;
            put16(0x704, 0x9);
            rom_image[0x706] = 0x11; rom_image[0x707] = 0x90;
            rom_image[0x70c] = 0x30; rom_image[0x70d] = 0x91;
            /* Continuation 16: ATOM_GPIO_I2C_INFO (data table 10, original
             * atombios.h:3204-3231): the two connectors' line muxes 0x90 and
             * 0x91 on GPIO_VGA_DDC (register index 0x18) and GPIO_DVI_DDC
             * (0x19), clock EN_1/Y_1/A_1 (bits 17/9/1), data EN_0/Y_0/A_0
             * (16/8/0); Linux's R4xx quirk (radeon_atombios.c:47-60) moves
             * the unused mask bits to 25/24. Two 27-byte assignments. */
            put16(0x400 + 4 + 2 * 10, 0x780);
            put16(0x780, 4 + 2 * 27); rom_image[0x782] = rom_image[0x783] = 1;
            for (unsigned line = 0; line < 2; line++) {
                unsigned at = 0x784 + line * 27;
                for (unsigned r = 0; r < 8; r++) put16(at + 2 * r, 0x18 + line);
                rom_image[at + 16] = (uint8_t)(0x90 + line);
                const uint8_t shifts[8] = {17, 17, 9, 1, 16, 16, 8, 0};
                memcpy(rom_image + at + 17, shifts, 8);
            }
        }
    }
}

static int p_user_plain(void *ctx, uint32_t pid, linuxdrm_u64 addr, linuxdrm_u64 bytes)
{
    (void)ctx; (void)pid;
    return !user_not_plain && addr >= USER_ADDR && bytes && addr - USER_ADDR + bytes <= sizeof(user_backing);
}
static int p_user_pin(void *ctx, uint32_t pid, linuxdrm_u64 addr, uint32_t pages, int write,
                      uint32_t *bus, void **virt, void **token)
{
    if (user_fault) return -14;
    if (!write || !p_user_plain(ctx,pid,addr,(linuxdrm_u64)pages*4096)) return -14;
    for (unsigned i=0;i<pages;i++) { bus[i]=USER_BUS+(uint32_t)(addr-USER_ADDR)+i*4096;
        virt[i]=user_backing+(addr-USER_ADDR)+i*4096; }
    *token=(void *)(uintptr_t)++user_pins;
    user_live++;
    return 0;
}
static void p_user_unpin(void *ctx, void *token)
{ (void)ctx; CHECK(token && user_live); user_unpins++; user_live--; }

/* fx-radeonops final round: power_supply_is_system_supplied's source
 * (linuxdrm.h power_supplied); the answer and the number of questions. */
static int ac_answer = 1;
static unsigned ac_questions;
static int p_power_supplied(void *ctx) { (void)ctx; ac_questions++; return ac_answer; }
/* fx-radeonops row 4: the kernel platform's stolen_memory over a fixture
 * boot map, with the kernel's rule (linuxdrm/stolen_rule.h). */
static const struct ciuki_e820 *boot_e820;
static uint32_t boot_e820_count;
static unsigned stolen_questions;
static int p_stolen_memory(void *ctx, linuxdrm_u64 base, linuxdrm_u64 bytes, const char **reason)
{
    (void)ctx;
    stolen_questions++;
    return linuxdrm_stolen_rule(boot_e820, boot_e820_count, base, bytes, reason) ? -13 : 0;
}

/* The kernel's shared Linux DRM services (one per boot, 12.1). */
static struct linuxdrm_platform services = {
    .alloc = p_alloc, .free = p_free, .now_ns = p_now, .delay_us = p_delay, .step = p_step, .log = NULL,
    .dma_alloc = p_dma_alloc, .dma_free = p_dma_free, .unmap = p_unmap, .dma_alloc_run = p_dma_alloc_run,
    .dma_free_run = p_dma_free_run, .ram_bytes = p_ram_bytes, .irq_attach = p_irq_attach, .irq_detach = p_irq_detach,
    .irq_save = p_irq_save, .irq_restore = p_irq_restore, .wake = p_wake, .firmware = p_firmware,
    .firmware_release = p_firmware_release, .agp = &agp_seam,
    .user_pin = p_user_pin, .user_unpin = p_user_unpin, .user_plain = p_user_plain,
    .vmap = p_vmap, .vunmap = p_vunmap, .power_supplied = p_power_supplied, .stolen_memory = p_stolen_memory,
};

/* PRESENT (gpu-platform-complete.md 4.8): the owner's scanout copy. */
static struct {
    int refuse;
    unsigned calls, width, height, cpp, pitch;
    void *client;
    uint8_t rows[64 * 64 * 4];
} shown;
static int p_present(void *ctx, void *client, const struct radeon_kms_image *image)
{
    (void)ctx;
    if (shown.refuse) return shown.refuse;
    if (image->width * image->cpp > 256 || image->height > 64) return -22;
    for (unsigned y = 0; y < image->height; y++) {
        int e = image->read_row(image, y, shown.rows + (size_t)y * 256);
        if (e) return e;
    }
    shown.calls++; shown.client = client;
    shown.width = image->width; shown.height = image->height; shown.cpp = image->cpp; shown.pitch = image->pitch;
    return 0;
}

/* The host's retained whole-VRAM mapping and modeled effective cache type.
 * Faults affect metadata only, never the TTM cache request. */
static int iomap_fault;
void rk_iomap_fault(int fault) { iomap_fault = fault; }
static int p_io_query(void *ctx, const void *address, unsigned bytes,
                       unsigned long long *physical, int *applied)
{
    (void)ctx;
    uintptr_t at = (uintptr_t)address, first = (uintptr_t)m.vram;
    if (!first || at < first || at - first >= VRAM_BYTES || bytes > VRAM_BYTES - (at - first)) return -2;
    *physical = APER_BASE + (at - first);
    *applied = iomap_fault == 1 ? LINUXDRM_CACHING_UC :
               iomap_fault == 2 ? LINUXDRM_CACHING_CACHED :
               iomap_fault == 5 ? 99 : LINUXDRM_CACHING_WC;
    if (iomap_fault == 3) return -13;
    if (iomap_fault == 4) (*physical)++;
    if (iomap_fault == 6) return -95;
    return 0;
}

static struct radeon_kms_platform platform = {
    .services = &services, .read = reg_read, .write = reg_write, .read8 = reg_read8, .write8 = reg_write8,
    .config = p_config, .copy_from_user = p_from_user, .copy_to_user = p_to_user, .fault = p_fault,
    .register_base = REG_BASE, .register_window = register_window, .register_bytes = REG_BYTES,
    .aperture_base = APER_BASE, .aperture_bytes = VRAM_BYTES, .rom = p_rom, .rom_release = p_rom_release,
    .present = p_present, .io_query = p_io_query,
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
#define TTM_PL_SYSTEM 0
#define TTM_PL_TT 1
#define TTM_PL_VRAM 2
#define INFO_DEVICE_ID 0x00
#define INFO_NUM_GB_PIPES 0x01
#define INFO_ACCEL_WORKING2 0x05
#define INFO_VRAM_USAGE 0x1e
#define INFO_GTT_USAGE 0x1f
#define CLIENT_A ((void *)0x1a)
#define CLIENT_B ((void *)0x1b)   /* round 7: a primary-minor client (the adapter's) */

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
                                     .bar = {APER_BASE, 0xd000, REG_BASE}, .bar_bytes = {VRAM_BYTES, 256, REG_BYTES},
                                     .subsystem_vendor = subsys_vendor, .subsystem_device = subsys_device};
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
    CHECK(dma_live() == 0 && firmware_live == 0 && agp_live() == 0 && !irq.attached && !agpb.acquired);
    if (dma_live()) fprintf(stderr, "  leak: %u page runs\n", dma_live());
    CHECK(radeon_kms_unbind() == 0);
    CHECK(radeon_kms_bind(&platform) == 0);
}

static void test_diagnostics(void)
{
    static const unsigned devices[] = {0x5144, 0x514c, 0x4150, 0x4a49};
    for (unsigned board = 0; board < sizeof(devices) / sizeof(devices[0]); board++) {
        struct radeon_kms_params p = params();
        /* Runtime diagnostic fixture: enough backing for the entire 32 MiB
         * aperture sweep, including every simultaneously retained test BO.
         * The production defaults and memory budgets stay unchanged. */
        p.gartsize_mib = 32; p.tt_pool_bytes = 64ull << 20; p.agpmode = -1;
        CHECK(!p.testing && !p.benchmarking);
        CHECK(!load_with(devices[board], RK_BUS_AGP, 0, &p));
        struct radeon_kms_status baseline, after;
        radeon_kms_status(&baseline);
        unload_and_check();
        p.testing = 3; p.benchmarking = 2;
        CHECK(!load_with(devices[board], RK_BUS_AGP, 0, &p));
        int test = 0, benchmark = 0;
        rk_diagnostic_options(&test, &benchmark);
        CHECK(test == 3 && benchmark == 2);
        radeon_kms_status(&after);
        CHECK(after.accel_working && !after.quarantined && after.bo_live == baseline.bo_live && !after.bo_delayed);
        CHECK(m.blits > 1024 && m.blit_bytes > (1ull << 30));
        struct linuxdrm_stats stats;
        linuxdrm_get_stats(radeon_kms_layer_device(), &stats);
        CHECK(!stats.warns && !m.faults);
        unload_and_check();
        p.testing = p.benchmarking = 0;
        CHECK(!load_with(devices[board], RK_BUS_AGP, 0, &p));
        rk_diagnostic_options(&test, &benchmark);
        CHECK(!test && !benchmark && !m.blits); /* no option leaks across load */
        if (board == 2) {
            /* Real allocation failures at successive points inside both
             * complete optional routines. Never fake copy/fence success. */
            for (unsigned kind = 0; kind < 2; kind++) for (unsigned at = 1; at <= 12; at++) {
                diagnostic_allocations = 0; diagnostic_fail_at = at;
                CHECK(!rk_diagnostics(kind ? 0 : 1, kind ? 2 : 0));
                diagnostic_fail_at = 0;
                CHECK(diagnostic_allocations >= at);
                radeon_kms_status(&after);
                linuxdrm_get_stats(radeon_kms_layer_device(), &stats);
                CHECK(after.bo_live == baseline.bo_live && !after.bo_delayed && !stats.warns);
            }
            /* Retain every original benchmark selector, size sweep and
             * iteration count. Large allocations may fail within this
             * fixture's real VRAM/GTT capacity; cleanup still owns no
             * unacquired pin and the smaller copies must actually run. */
            for (int selector = 1; selector <= 8; selector++) {
                unsigned before = m.blits;
                CHECK(!rk_diagnostics(0, selector) && m.blits > before);
                radeon_kms_status(&after);
                linuxdrm_get_stats(radeon_kms_layer_device(), &stats);
                CHECK(after.bo_live == baseline.bo_live && !after.bo_delayed && !stats.warns);
            }
            unsigned before = m.blits;
            CHECK(!rk_diagnostics(2, 9) && m.blits == before); /* one ring; unknown benchmark */
        }
        unload_and_check();
    }
    puts("diagnostics: original move/sync + 1024-copy benchmark on R100/R200/R300/R420, all eight selectors/sweeps, whole-aperture cleanup, option reset and 24 allocation failures PASS");
}

static unsigned long long s_vram_start(void)
{
    struct rk_status s;
    return rk_status(&s) ? 0 : s.vram_start;
}

/* Decision D3 (round 4): a mapping is a list of page frames (the layer's
 * fault collector); the test reaches them through the bus addresses of its
 * page runs, as the kernel maps them into a client. */
static unsigned long pfns[4096];
static uint8_t *pfn_ptr(unsigned long pfn) { return bus_ptr((uint64_t)pfn << 12, 4096); }
static int map_copy(struct radeon_kms_file *f, unsigned long long offset, unsigned long long bytes, unsigned at,
                    const void *data, int fill, size_t len)
{
    struct radeon_kms_mapping map;
    int r = radeon_kms_map(f, offset, bytes, pfns, 4096, &map);
    if (r) return r;
    for (size_t done = 0; done < len;) {
        size_t pos = at + done, n = 4096 - (pos & 4095);
        if (n > len - done) n = len - done;
        uint8_t *page = pfn_ptr(pfns[pos >> 12]);
        if (!page) return -14;
        if (data) memcpy(page + (pos & 4095), (const uint8_t *)data + done, n);
        else memset(page + (pos & 4095), fill, n);
        done += n;
    }
    return radeon_kms_unmap(f, offset);
}

/* ---- tests ----------------------------------------------------------------- */
static void test_identity(void)
{
    unsigned accepted = 0, family, flags, per[CHIP_LAST] = {0};
    for (unsigned d = 0; d < 0x10000; d++)
        if (!rk_identify(d, &family, &flags)) { accepted++; per[family]++; }
    CHECK(accepted == 133);   /* fx-radeonops row 4: + the 10 RS100/RS200/RS300 IGP IDs */
    CHECK(per[CHIP_RS100] == 2 && per[CHIP_RS200] == 4 && per[CHIP_RS300] == 4);
    CHECK(!rk_identify(0x4337, &family, &flags) && family == CHIP_RS200 && (flags & RADEON_IS_IGP));
    CHECK(!rk_identify(0x7834, &family, &flags) && family == CHIP_RS300 && (flags & RADEON_NEW_MEMMAP));
    CHECK(rk_identify(0x5a41, &family, &flags) != 0); /* RS400 (own IGP GART) */
    CHECK(per[CHIP_R100] == 4 && per[CHIP_RV100] == 6 && per[CHIP_RV200] == 4);
    CHECK(per[CHIP_R200] == 4 && per[CHIP_RV250] == 5 && per[CHIP_RV280] == 7);
    CHECK(per[CHIP_R300] == 8 && per[CHIP_R350] == 8 && per[CHIP_RV350] == 13 && per[CHIP_RV380] == 15);
    CHECK(per[CHIP_R420] == 15 && per[CHIP_R423] == 22 && per[CHIP_RV410] == 12);
    CHECK(!rk_identify(0x5144, &family, &flags) && family == CHIP_R100);
    CHECK(!rk_identify(0x514c, &family, &flags) && family == CHIP_R200);
    CHECK(rk_identify(0x5954, &family, &flags) != 0); /* RS480 IGP (Xpress 200M) */
    CHECK(rk_identify(0x7140, &family, &flags) != 0); /* RV515 */
    CHECK(!rk_identify(0x4e44, &family, &flags) && family == CHIP_R300);
    CHECK(!rk_identify(0x5b60, &family, &flags) && family == CHIP_RV380);
    CHECK(!rk_identify(0x4a49, &family, &flags) && family == CHIP_R420);
    CHECK(!rk_identify(0x5d52, &family, &flags) && family == CHIP_R423); /* X850 XT (decision D1) */
    printf("identity: %u KMS IDs, discrete R100/R200 and R300/R4xx, RS100/RS200/RS300 IGPs PASS\n", accepted);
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
    {0x5144, RK_BUS_AGP, 0, "R100 Radeon QD (AGP, COMBIOS)", "r100_asic", "R100_cp.bin", false},
    {0x5159, RK_BUS_PCI, 0, "RV100 Radeon QY (PCI, COMBIOS)", "r100_asic", "R100_cp.bin", false},
    {0x5157, RK_BUS_AGP, 0, "RV200 Radeon QW (AGP, COMBIOS)", "r100_asic", "R100_cp.bin", false},
    {0x514c, RK_BUS_AGP, 0, "R200 Radeon QL (AGP, COMBIOS)", "r200_asic", "R200_cp.bin", false},
    {0x4966, RK_BUS_AGP, 0, "RV250 Radeon If (AGP, COMBIOS)", "r200_asic", "R200_cp.bin", false},
    {0x5960, RK_BUS_AGP, 0, "RV280 Radeon 9200 (AGP, COMBIOS)", "r200_asic", "R200_cp.bin", false},
    {0x5965, RK_BUS_AGP, 0, "RV280 5965 (AGP, COMBIOS)", "r200_asic", "R200_cp.bin", false},
    /* Remaining frozen primary IDs; AGP/PCIe capabilities are explicit fixture inputs. */
    {0x3151, RK_BUS_PCIE, 0, "RV380 3151 (PCIe, COMBIOS)", "r300_asic_pcie", "R300_cp.bin", true},
    {0x3152, RK_BUS_PCIE, 0, "RV380 3152 (PCIe, COMBIOS)", "r300_asic_pcie", "R300_cp.bin", true},
    {0x3155, RK_BUS_PCIE, 0, "RV380 3155 (PCIe, COMBIOS)", "r300_asic_pcie", "R300_cp.bin", true},
    {0x4155, RK_BUS_AGP, 0, "RV350 4155 (AGP, COMBIOS)", "r300_asic", "R300_cp.bin", false},
    {0x4a4f, RK_BUS_AGP, 1, "R420 4a4f (AGP, ATOM)", "r420_asic", "R420_cp.bin", false},
    {0x4a54, RK_BUS_AGP, 1, "R420 4a54 (AGP, ATOM)", "r420_asic", "R420_cp.bin", false},
    {0x4b48, RK_BUS_AGP, 1, "R420 4b48 (AGP, ATOM)", "r420_asic", "R420_cp.bin", false},
    {0x4b49, RK_BUS_AGP, 1, "R420 4b49 (AGP, ATOM)", "r420_asic", "R420_cp.bin", false},
    {0x4b4a, RK_BUS_AGP, 1, "R420 4b4a (AGP, ATOM)", "r420_asic", "R420_cp.bin", false},
    {0x4b4b, RK_BUS_AGP, 1, "R420 4b4b (AGP, ATOM)", "r420_asic", "R420_cp.bin", false},
    {0x4b4c, RK_BUS_AGP, 1, "R420 4b4c (AGP, ATOM)", "r420_asic", "R420_cp.bin", false},
    {0x5462, RK_BUS_PCIE, 0, "RV380 5462 (PCIe, COMBIOS)", "r300_asic_pcie", "R300_cp.bin", true},
    {0x554c, RK_BUS_PCIE, 1, "R423 554c (PCIe, ATOM)", "r420_asic", "R420_cp.bin", true},
    {0x554d, RK_BUS_PCIE, 1, "R423 554d (PCIe, ATOM)", "r420_asic", "R420_cp.bin", true},
    {0x554e, RK_BUS_PCIE, 1, "R423 554e (PCIe, ATOM)", "r420_asic", "R420_cp.bin", true},
    {0x554f, RK_BUS_PCIE, 1, "R423 554f (PCIe, ATOM)", "r420_asic", "R420_cp.bin", true},
    {0x5550, RK_BUS_PCIE, 1, "R423 5550 (PCIe, ATOM)", "r420_asic", "R420_cp.bin", true},
    {0x564a, RK_BUS_PCIE, 1, "RV410 564a (PCIe, ATOM)", "r420_asic", "R420_cp.bin", true},
    {0x564b, RK_BUS_PCIE, 1, "RV410 564b (PCIe, ATOM)", "r420_asic", "R420_cp.bin", true},
    {0x564f, RK_BUS_PCIE, 1, "RV410 564f (PCIe, ATOM)", "r420_asic", "R420_cp.bin", true},
    {0x5652, RK_BUS_PCIE, 1, "RV410 5652 (PCIe, ATOM)", "r420_asic", "R420_cp.bin", true},
    {0x5653, RK_BUS_PCIE, 1, "RV410 5653 (PCIe, ATOM)", "r420_asic", "R420_cp.bin", true},
    {0x5657, RK_BUS_PCIE, 1, "RV410 5657 (PCIe, ATOM)", "r420_asic", "R420_cp.bin", true},
    {0x5d48, RK_BUS_PCIE, 1, "R423 5d48 (PCIe, ATOM)", "r420_asic", "R420_cp.bin", true},
    {0x5d49, RK_BUS_PCIE, 1, "R423 5d49 (PCIe, ATOM)", "r420_asic", "R420_cp.bin", true},
    {0x5d4a, RK_BUS_PCIE, 1, "R423 5d4a (PCIe, ATOM)", "r420_asic", "R420_cp.bin", true},
    {0x5d4c, RK_BUS_PCIE, 1, "R423 5d4c (PCIe, ATOM)", "r420_asic", "R420_cp.bin", true},
    {0x5d4d, RK_BUS_PCIE, 1, "R423 5d4d (PCIe, ATOM)", "r420_asic", "R420_cp.bin", true},
    {0x5d4e, RK_BUS_PCIE, 1, "R423 5d4e (PCIe, ATOM)", "r420_asic", "R420_cp.bin", true},
    {0x5d4f, RK_BUS_PCIE, 1, "R423 5d4f (PCIe, ATOM)", "r420_asic", "R420_cp.bin", true},
    {0x5d50, RK_BUS_PCIE, 1, "R423 5d50 (PCIe, ATOM)", "r420_asic", "R420_cp.bin", true},
    {0x5d52, RK_BUS_PCIE, 1, "R423 5d52 (PCIe, ATOM)", "r420_asic", "R420_cp.bin", true},
    {0x5e48, RK_BUS_PCIE, 1, "RV410 5e48 (PCIe, ATOM)", "r420_asic", "R420_cp.bin", true},
    {0x5e4a, RK_BUS_PCIE, 1, "RV410 5e4a (PCIe, ATOM)", "r420_asic", "R420_cp.bin", true},
    {0x5e4b, RK_BUS_PCIE, 1, "RV410 5e4b (PCIe, ATOM)", "r420_asic", "R420_cp.bin", true},
    {0x5e4c, RK_BUS_PCIE, 1, "RV410 5e4c (PCIe, ATOM)", "r420_asic", "R420_cp.bin", true},
    {0x5e4d, RK_BUS_PCIE, 1, "RV410 5e4d (PCIe, ATOM)", "r420_asic", "R420_cp.bin", true},
    {0x5e4f, RK_BUS_PCIE, 1, "RV410 5e4f (PCIe, ATOM)", "r420_asic", "R420_cp.bin", true},
};

static void test_bringup(const struct board *b)
{
    struct rk_status s;
    struct radeon_kms_status st;
    struct radeon_kms_counters k;
    int r = load(b->device, b->bus, b->atom);
    CHECK(r == 0);
    if (r) {
        fprintf(stderr, "bring-up %s failed: %d (%s)\n", b->name, r, radeon_kms_provider_reason());
        return;
    }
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
    else CHECK(s.default_sclk == ATOM_SCLK && s.default_mclk == ATOM_MCLK);
    CHECK(m.reg[BIOS_7_SCRATCH / 4] != 0 || b->atom); /* COMBIOS: RADEON_DRV_LOADED */
    /* Decision D6: 64 MiB of GART by default (radeon.gartsize). */
    CHECK(s.gtt_size == 64ull << 20 && st.gtt_bytes == 64ull << 20 && s.gtt_end - s.gtt_start + 1 == 64ull << 20);
    /* The VRAM objects the kernel itself allocates lie inside the 3D heap. */
    CHECK(s.stolen_vga_offset >= st.heap_first && s.stolen_vga_offset < st.heap_end);
    if (b->pcie_gart) CHECK(s.gart_table_offset >= st.heap_first && s.gart_table_offset < st.heap_end);
    CHECK(!strncmp(firmware_last, "radeon/", 7) && !strcmp(firmware_last + 7, b->firmware));
    CHECK(firmware_matches(b->firmware));
    unsigned family = 0, flags = 0;
    CHECK(!rk_identify(b->device, &family, &flags));
    bool wb = family >= CHIP_R300; /* radeon_wb_init disables unreliable pre-R300 writeback. */
    CHECK(s.wb_enabled == wb && m.reg[SCRATCH_UMSK / 4] == (wb ? 0xffu : 0u));
    CHECK(m.reg[SCRATCH_ADDR / 4] == (uint32_t)s.wb_gpu);
    CHECK(m.reg[CP_RB_BASE / 4] == (uint32_t)s.ring_gpu);
    CHECK((m.reg[CP_RB_CNTL / 4] & 0x3f) == 17 && !!(m.reg[CP_RB_CNTL / 4] & RB_NO_UPDATE) == !wb);
    CHECK(m.reg[CP_CSQ_CNTL / 4] == (4u << 28));                                              /* PRIBM_INDBM */
    CHECK(m.config[4] & 4);                                                                   /* bus master */
    CHECK(s.ring_gpu >= s.gtt_start && s.ring_gpu < s.gtt_end);                                /* fetched through the GART */
    CHECK(m.ring_packets > 20 && m.ib_runs >= 1 && m.scratch_writebacks >= (wb ? 2u : 0u) && m.unmapped == 0 && m.sw_ints >= 1);
    CHECK(s.last_fence_seq >= 1);
    /* Decision D5: the module's request_irq reached the owner's line (the
     * layer's irq_attach); the ring/IB tests' fences were signalled by the
     * (delivery: test_irq, with the CP running asynchronously). */
    CHECK(st.irq_line_claimed && st.irq_mode == LINUXDRM_IRQ_INTERRUPT && irq.attached && irq.line == 11);
    struct linuxdrm_stats ls;
    linuxdrm_get_stats(radeon_kms_layer_device(), &ls);
    radeon_kms_counters(&k);
    /* The CP microcode came through the layer's request_firmware (12.6). */
    CHECK(k.faults == 0 && m.faults == 0 && ls.firmware_loaded >= 1 && ls.firmware_refused == 0 && firmware_live == 1);
    if (m.faults) fprintf(stderr, "  fault: %s\n", m.last_fault);
    printf("bring-up %s: %s, %s BIOS, %s GART %llu MiB, ring %#llx, heap [%#llx,%#llx), sclk %u, fence %llu, pipes %u PASS\n",
           b->name, s.asic, s.is_atom_bios ? "ATOM" : "COM", s.gart_pcie ? "PCIE" : "PCI", s.gtt_size >> 20, s.ring_gpu,
           st.heap_first, st.heap_end, s.default_sclk, s.last_fence_seq, s.num_gb_pipes);
    unload_and_check();
    /* Unload gives the VGA BIOS its scratch registers back. */
    CHECK(m.reg[BIOS_6_SCRATCH / 4] == 0x5 && m.reg[BIOS_7_SCRATCH / 4] == 0);
}

/* The older ASICs use the same upstream AGP backend, without converting
 * a DRI1 offset into a GEM handle. Exercise the bridge/GATT and GEM
 * lifetimes with the real R100/R200 ASIC tables, not only PCI fallback. */
static void test_classic_agp(void)
{
    memset(&agpb, 0, sizeof(agpb));
    agpb.present = 1;
    agpb.cant_use_aperture = 1; /* The CiukiOS bridge maps backing pages, not the aperture. */
    for (unsigned i = 0; i < sizeof(boards) / sizeof(boards[0]); i++) {
        const struct board *b = &boards[i];
        unsigned family = 0, flags = 0;
        CHECK(!rk_identify(b->device, &family, &flags));
        if (family >= CHIP_R300 || b->bus != RK_BUS_AGP) continue;
        struct rk_status s;
        struct radeon_kms_file *file = NULL;
        unsigned handle = 0;
        CHECK(!load(b->device, b->bus, b->atom));
        CHECK(!rk_status(&s) && s.accel_working && s.agp_head && (s.flags & 0x00080000u));
        CHECK(agpb.acquired && agpb.enabled_mode && agp_live());
        CHECK(!radeon_kms_open(CLIENT_A, &file));
        CHECK(!rk_gem_create(file, 8192, GEM_DOMAIN_GTT, 0, &handle));
        unsigned long long offset = 0;
        CHECK(!rk_gem_mmap(file, handle, &offset));
        CHECK(!map_copy(file, offset, 8192, 0, NULL, 0x5a, 8192));
        CHECK(!rk_gem_close(file, handle));
        radeon_kms_close(file);
        unload_and_check();
        CHECK(!agpb.acquired && !agp_live());
    }
    memset(&agpb, 0, sizeof(agpb));
    puts("R100/R200 AGP: upstream ASIC/GART, GATT-backed GEM mapping and complete teardown PASS");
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
    CHECK(radeon_kms_ddx_open(1001, 17) == -13); /* no native DDX on the UMS subheap */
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
    /* the upstream mmap path (radeon_gem_object_mmap -> ttm_bo_mmap_obj) and
     * fault handler (radeon_gem_fault -> ttm_bo_vm_fault_reserved) give the
     * object's own TT page frames to the layer's collector */
    CHECK(radeon_kms_map(f, off_gtt, 64 * 1024, pfns, 4096, &map) == 0 && map.pages == 16 && map.writable &&
          map.caching == LINUXDRM_CACHING_CACHED);
    {
        int seen = 1;
        for (unsigned i = 0; i < 16; i++) {
            uint8_t *page = pfn_ptr(pfns[i]);
            if (!page) { seen = 0; break; }
            memset(page, 0xa5, 4096);
            seen &= gpu_ptr(gpu + 4096ull * i, 4096) == page;   /* the GART maps the same frames */
        }
        CHECK(seen);
    }
    CHECK(radeon_kms_unmap(f, off_gtt) == 0);
    /* A VRAM object moves to GTT when mapped (no aperture for clients). */
    CHECK(rk_gem_mmap(f, h_vram, &off_vram) == 0);
    unsigned blits0 = m.blits;
    CHECK(radeon_kms_map(f, off_vram, 256 * 1024, pfns, 4096, &map) == 0 && map.pages == 64);
    CHECK(rk_bo_where(f, h_vram, &mem, &gpu, &pinned) == 0 && mem == TTM_PL_TT && m.blits > blits0); /* upstream blit move */
    for (unsigned i = 0; i < 256 * 1024; i += 4) {
        uint8_t *page = pfn_ptr(pfns[i >> 12]);
        if (page) memcpy(page + (i & 4095), &(uint32_t){0xc0de0000u + i}, 4);
    }
    /* A CS that wants it in VRAM moves it back: the layer revokes the
     * object's range (ttm_bo_unmap_virtual -> drm_vma_node_unmap). */
    unsigned rev0 = revoked.count;
    struct rk_reloc relocs[] = {{h_vram, 0, GEM_DOMAIN_VRAM, 0}};
    uint32_t ib[] = {PACKET0(RB3D_COLOROFFSET0, 0), 0x100, PACKET3(NOP, 0), 0};
    CHECK(rk_cs(f, ib, 4, relocs, 1) == 0);
    CHECK(rk_gem_wait_idle(f, h_vram) == 0);
    CHECK(rk_bo_where(f, h_vram, &mem, &gpu, &pinned) == 0 && mem == TTM_PL_VRAM);
    CHECK(revoked.count > rev0 && revoked_range(off_vram, 256 * 1024));
    /* The client touches its mapping again: the fault migrates the object
     * back to GTT (D3) and gives the page's new frame. */
    {
        unsigned long frame = 0;
        CHECK(radeon_kms_fault(f, off_vram, 3, &frame) == 0 && pfn_ptr(frame));
        CHECK(rk_bo_where(f, h_vram, &mem, &gpu, &pinned) == 0 && mem == TTM_PL_TT);
        uint8_t *page = pfn_ptr(frame);
        CHECK(page && *(uint32_t *)page == 0xc0de0000u + 3 * 4096);
        CHECK(radeon_kms_unmap(f, off_vram) == 0);
        CHECK(rk_cs(f, ib, 4, relocs, 1) == 0 && rk_gem_wait_idle(f, h_vram) == 0);
        CHECK(rk_bo_where(f, h_vram, &mem, &gpu, &pinned) == 0 && mem == TTM_PL_VRAM);
    }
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
    CHECK(radeon_kms_map(g, off_gtt, 4096, pfns, 4096, &map) == -13);  /* -EACCES: drm_vma_node_is_allowed */
    unsigned hg;
    CHECK(rk_gem_create(g, 4096, GEM_DOMAIN_GTT, 0, &hg) == 0 && hg == 1); /* handles are per client */
    radeon_kms_close(g);
    /* Refusals. */
    CHECK(rk_gem_userptr(f) == 0);        /* registered, lazily pinned by upstream */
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
    CHECK(radeon_kms_map(f, off_gtt, 64 * 1024, pfns, 4096, &map) == 0);
    rev0 = revoked.count;
    struct radeon_kms_status live;
    radeon_kms_status(&live);
    CHECK(live.maps_live == 1);
    CHECK(rk_gem_close(f, h_gtt) == 0 && revoked.count > rev0 && revoked_range(off_gtt, 64 * 1024));
    radeon_kms_status(&live);
    CHECK(live.maps_live == 0);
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
    CHECK(rk_gem_create(f, 1 << 20, GEM_DOMAIN_VRAM, 0, &h[n]) == 0);
    CHECK(rk_gem_mmap(f, h[n], &off) == 0 && map_copy(f, off, 1 << 20, 0, NULL, 0x5c, 1 << 20) == 0);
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

/* Decision D5 (round 4): the PCI line through the layer's IRQ service
 * (request_irq -> irq_attach; the kernel: the display owner's DRI1 slot,
 * gpu-platform-complete.md 12.5); polled delivery when no route is proven. */
static unsigned cs_and_wait(struct radeon_kms_file *f, unsigned h, unsigned rounds)
{
    struct rk_reloc rel[] = {{h, 0, GEM_DOMAIN_GTT, 0}};
    uint32_t ib[] = {PACKET0(RB3D_COLOROFFSET0, 0), 0, PACKET3(NOP, 0), 0};
    unsigned ok = 0;
    for (unsigned i = 0; i < rounds; i++) ok += rk_cs(f, ib, 4, rel, 1) == 0 && rk_gem_wait_idle(f, h) == 0;
    return ok;
}

static void test_irq(void)
{
    struct radeon_kms_file *f = NULL;
    struct radeon_kms_status st0, st;
    unsigned h = 0;
    /* Interrupt mode: the fence of every CS raises SW_INT; the handler
     * (radeon_driver_irq_handler_kms -> r100_irq_process -> radeon_fence_process)
     * runs from the line, in an interrupt frame of the layer. */
    memset(&irq, 0, sizeof(irq));
    cp_async = 1;
    CHECK(load(0x4e48, RK_BUS_AGP, 0) == 0);
    radeon_kms_status(&st0);
    CHECK(st0.irq_mode == LINUXDRM_IRQ_INTERRUPT && st0.irq_line_claimed && irq.attached && irq.line == 11 &&
          rk_irq_line() == 11);
    CHECK(radeon_kms_open(CLIENT_A, &f) == 0 && rk_gem_create(f, 4096, GEM_DOMAIN_GTT, 0, &h) == 0);
    unsigned d0 = irq.delivered;
    CHECK(cs_and_wait(f, h, 8) == 8);
    radeon_kms_status(&st);
    CHECK(irq.delivered > d0 && st.interrupts_handled > st0.interrupts_handled && st.interrupts_polled == 0);
    /* A line asserted while the CPU masked it (the layer's spin_lock_irqsave
     * around radeon_irq_set) is taken at the unmasking irq_restore. */
    CHECK(irq.masked_deliveries >= 1);
    unsigned long long delivered = irq.delivered, handled = st.interrupts_handled;
    unsigned masked = irq.masked_deliveries;
    radeon_kms_close(f);
    /* Unload frees the handler (free_irq): the line is detached, even when
     * the platform first refuses the detach (a callback in flight). */
    irq.detach_busy = 1;
    CHECK(radeon_kms_unload() == 0 && !irq.attached && irq.detaches == 1);
    CHECK(radeon_kms_unbind() == 0 && radeon_kms_bind(&platform) == 0);
    /* No proven route: polled delivery at every wait step (N9). */
    memset(&irq, 0, sizeof(irq));
    irq.mode = 1;
    CHECK(load(0x4e48, RK_BUS_AGP, 0) == 0);
    radeon_kms_status(&st0);
    CHECK(st0.irq_mode == LINUXDRM_IRQ_POLLED && !st0.irq_line_claimed && st0.accel_working && !irq.attached);
    CHECK(radeon_kms_open(CLIENT_A, &f) == 0 && rk_gem_create(f, 4096, GEM_DOMAIN_GTT, 0, &h) == 0);
    CHECK(cs_and_wait(f, h, 4) == 4);
    radeon_kms_status(&st);
    CHECK(st.interrupts_polled > st0.interrupts_polled && irq.delivered == 0);
    radeon_kms_close(f);
    unload_and_check();
    /* An attach that fails otherwise: the module's request_irq fails and
     * upstream radeon_irq_kms_init continues without interrupts; the fences
     * are still signalled by the wait's own polling of the write-back. */
    memset(&irq, 0, sizeof(irq));
    irq.mode = 2;
    int r = load(0x4e48, RK_BUS_AGP, 0);
    radeon_kms_status(&st);
    /* upstream r300_startup returns radeon_irq_kms_init's error (r300.c
     * 1413-1416): r300_init turns acceleration off, the device stays loaded
     * without 3D (bounded) */
    CHECK(r == 0 && st.loaded && !st.accel_working && !st.irq_line_claimed && !irq.attached);
    unload_and_check();
    memset(&irq, 0, sizeof(irq));
    cp_async = 0;
    printf("irq (D5): interrupt mode on line 11 (%llu interrupts, %llu handled, %u taken at unmask), detach retried; "
           "no route -> polled; failed attach -> acceleration off (%d), all released PASS\n", delivered, handled, masked, r);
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
/* CG_DRM_IOCTL_PRESENT of sdk/gallium/cg_drm.h: _IOW('C', 3, 6 x u32).
 * Round 7: the adapter answers type-'C' requests itself (fx-gpuplat round
 * 5); the module's CPU fallback is radeon_kms_present, which the owner's
 * present_bo calls. A 'C' request sent to the module answers -ENOTTY. */
#define CG_PRESENT_CMD ((1u << 30) | (24u << 16) | ((uint32_t)'C' << 8) | 3u)
static int rk_present(struct radeon_kms_file *f, unsigned handle, unsigned offset, unsigned pitch, unsigned w,
                      unsigned h, unsigned cpp)
{
    const struct radeon_kms_present a = {handle, offset, pitch, w, h, cpp};
    return radeon_kms_present(radeon_kms_file_layer(f), &a);
}
/* Round 7: the scanout name the layout gives a whole-mode client (0: the
 * replay's `open` records are refused). */
static unsigned replay_scanout_name;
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
        } else if (!strncmp(line, "open ", 5)) {
            /* open <handle> <bytes> (round 7, gallium_r300_test.c): the
             * client opened the display's front name (the scanout object)
             * with DRM_IOCTL_GEM_OPEN, as Mesa r300 imports the DRI2 front */
            struct replay_bo *b = &bos[(*nbos)++];
            unsigned long long size = 0;
            sscanf(line + 5, "%u %llu", &b->old, &b->size);
            b->domain = 4;
            b->tiling = b->pitch = 0;
            if (!replay_scanout_name) { result = -2; break; }
            result = rk_gem_open(f, replay_scanout_name, &b->handle, &size);
            if (result) break;
            CHECK(size >= b->size);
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
            CHECK(handle && rk_gem_mmap(f, handle, &offset) == 0);
            unsigned long long bytes = 0;
            for (unsigned i = 0; i < *nbos; i++) if (bos[i].handle == handle) bytes = bos[i].size;
            CHECK(bytes && off + 4ull * nd <= bytes);
            CHECK(map_copy(f, offset, bytes, off, words, 0, 4u * nd) == 0);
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
        } else if (!strncmp(line, "present ", 8)) {
            /* present <old-handle> <offset> <pitch> <width> <height> <cpp>
             * (round 4, gallium_r300_test.c): CG_DRM_IOCTL_PRESENT */
            unsigned h, off, pitch, w, hgt, cpp, handle = 0;
            sscanf(line + 8, "%u %u %u %u %u %u", &h, &off, &pitch, &w, &hgt, &cpp);
            for (unsigned i = 0; i < *nbos; i++) if (bos[i].old == h) handle = bos[i].handle;
            result = rk_present(f, handle, off, pitch, w, hgt, cpp);
            if (result) break;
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

/* Round 12: ATI 6.14.6 DRI2 -> EXA CP copy -> libdrm 2.4.110 BO/CS.
 * Byte-oracled by test_radeon_ddx.py. This proves real kernel checker,
 * relocation and CP submission, not 2D pixels or the KMS display lifecycle. */
static void test_ddx_copy_stream(void)
{
    struct radeon_kms_file *f = NULL;
    struct replay_bo bos[4];
    unsigned nbos = 0, n = 0;
    CHECK(load(0x4150, RK_BUS_AGP, 0) == 0 && radeon_kms_open(CLIENT_A, &f) == 0);
    unsigned before = m.ib_runs;
    cp_async = 1;
    int r = replay_file("tests/host/radeon_kms_r300_present_ddx.cs", f, bos, &nbos, 0, &n);
    CHECK(r == 0 && n == 1 && nbos == 2);
    CHECK(m.cp_pending && m.ib_runs == before); /* queued without a per-CS CPU wait */
    p_step(NULL);
    CHECK(rk_idle() == 0 && m.ib_runs == before + 1);
    cp_async = 0;
    for (unsigned i = 0; i < nbos; i++) {
        unsigned mem = 0;
        unsigned long long gpu = 0;
        int pinned = 0;
        CHECK(rk_bo_where(f, bos[i].handle, &mem, &gpu, &pinned) == 0 && mem == 2);
        unsigned reg = i == 0 ? 0x142c : 0x1428; /* DST/SRC_PITCH_OFFSET */
        CHECK((m.reg[reg / 4] & 0x003fffff) == ((unsigned)gpu >> 10));
    }
    CHECK(m.reg[0x143c / 4] == ((32u << 16) | 64)); /* DST_HEIGHT_WIDTH */
    radeon_kms_close(f);
    unload_and_check();
    puts("ATI DRI2/EXA copy stream: real r300_cs_parse, source/destination relocations and CP IB PASS");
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
/* Round 6: the board is the recording's (the RV350 fixtures on 0x4150, the
 * R4xx one on R420 0x4A49 X800 PRO AGP with R420_cp.bin and the r420
 * register table). */
static void test_triangle_on(const char *file, const char *label, unsigned device);
static void test_triangle(const char *file, const char *label) { test_triangle_on(file, label, 0x4150); }
static void test_triangle_on(const char *file, const char *label, unsigned device)
{
    struct radeon_kms_file *f = NULL;
    struct replay_bo bos[16];
    unsigned nbos = 0, n = 0;
    struct r3d_stats st0, st;
    unsigned family = 0, flags = 0;
    CHECK(rk_identify(device, &family, &flags) == 0);
    CHECK(load(device, RK_BUS_AGP, 0) == 0 && radeon_kms_open(CLIENT_A, &f) == 0);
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
    printf("triangle (%s, %04x): Mesa 21.3.9 r300 stream (%u CS, %u objects) accepted by radeon_cs_ioctl/r300_cs_parse, "
           "run from the IB by the CP with %s, rendered by the 3D model: %u red pixels in x %u..%u y %u..%u "
           "(base row %u, %u wide), %u black, %u draws/%u triangles PASS\n", label, device, n, nbos,
           radeon_kms_firmware_name(family), red, minx, maxx, miny, maxy, widest_row, widest, black,
           st.draws - st0.draws, st.triangles - st0.triangles);
    radeon_kms_close(f);
    unload_and_check();
}

/* PRESENT (round 4, gpu-platform-complete.md 4.8): a client's linear colour
 * buffer object shown through the owner's scanout copy. */
static void test_present(void)
{
    struct radeon_kms_file *f = NULL;
    struct radeon_kms_status st;
    unsigned h = 0, h2 = 0, hv = 0, ht = 0, mem = 0;
    unsigned long long off = 0, gpu = 0;
    int pinned;
    static uint32_t img[64 * 32];
    CHECK(load(0x4e48, RK_BUS_AGP, 0) == 0 && radeon_kms_open(CLIENT_A, &f) == 0);
    memset(&shown, 0, sizeof(shown));
    /* XRGB8888 64x32, pitch 256, in GTT: rows written through the D3 mapping */
    for (unsigned y = 0; y < 32; y++) for (unsigned x = 0; x < 64; x++) img[y * 64 + x] = 0x00100000u | y << 8 | x;
    CHECK(rk_gem_create(f, 8192, GEM_DOMAIN_GTT, 0, &h) == 0 && rk_gem_mmap(f, h, &off) == 0);
    CHECK(map_copy(f, off, 8192, 0, img, 0, sizeof(img)) == 0);
    /* a CS that writes the object first: PRESENT waits for its fence */
    struct rk_reloc rel[] = {{h, 0, GEM_DOMAIN_GTT, 0}};
    uint32_t ib[] = {PACKET0(RB3D_COLOROFFSET0, 0), 0, PACKET3(NOP, 0), 0};
    cp_async = 1;
    CHECK(rk_cs(f, ib, 4, rel, 1) == 0 && m.cp_pending);
    unsigned runs = m.ib_runs;
    CHECK(rk_present(f, h, 0, 256, 64, 32, 4) == 0 && !m.cp_pending && m.ib_runs > runs);
    cp_async = 0;
    CHECK(shown.calls == 1 && shown.client == CLIENT_A && shown.width == 64 && shown.height == 32 && shown.cpp == 4 &&
          shown.pitch == 256);
    CHECK(!memcmp(shown.rows, img, sizeof(img)));
    /* RGB565, a window of the object (offset one row, 31 rows) */
    CHECK(rk_gem_create(f, 4096, GEM_DOMAIN_GTT, 0, &h2) == 0 && rk_gem_mmap(f, h2, &off) == 0);
    {
        static uint16_t px[64 * 32];
        for (unsigned i = 0; i < 64 * 32; i++) px[i] = (uint16_t)(i * 7);
        CHECK(map_copy(f, off, 4096, 0, px, 0, sizeof(px)) == 0);
        CHECK(rk_present(f, h2, 128, 128, 64, 31, 2) == 0 && shown.calls == 2 && shown.cpp == 2 && shown.height == 31);
        int same = 1;
        for (unsigned y = 0; y < 31; y++) same &= !memcmp(shown.rows + y * 256, px + (y + 1) * 64, 128);
        CHECK(same);
    }
    /* a VRAM object: rows through the owner's aperture window */
    CHECK(rk_gem_create(f, 8192, GEM_DOMAIN_VRAM, 0, &hv) == 0 && rk_gem_mmap(f, hv, &off) == 0);
    CHECK(map_copy(f, off, 8192, 0, img, 0, sizeof(img)) == 0);     /* D3: moves it to GTT */
    struct rk_reloc relv[] = {{hv, 0, GEM_DOMAIN_VRAM, 0}};
    CHECK(rk_cs(f, ib, 4, relv, 1) == 0);                            /* back to VRAM by the upstream blit */
    CHECK(rk_bo_where(f, hv, &mem, &gpu, &pinned) == 0 && mem == TTM_PL_VRAM);
    CHECK(rk_present(f, hv, 0, 256, 64, 32, 4) == 0 && shown.calls == 3 && !memcmp(shown.rows, img, sizeof(img)));
    /* refusals: never a partial copy */
    CHECK(rk_present(f, h, 0, 256, 64, 32, 3) == -22);              /* cpp */
    CHECK(rk_present(f, h, 0, 200, 64, 32, 4) == -22);              /* pitch < width * cpp */
    CHECK(rk_present(f, h, 256, 256, 64, 32, 4) == -22);            /* past the object */
    CHECK(rk_present(f, h, 0, 256, 0, 32, 4) == -22);               /* empty */
    CHECK(rk_present(f, 99, 0, 256, 64, 32, 4) == -2);              /* handle */
    CHECK(rk_gem_create(f, 8192, GEM_DOMAIN_GTT, 0, &ht) == 0 && rk_gem_set_tiling(f, ht, 1, 256) == 0);
    CHECK(rk_present(f, ht, 0, 256, 64, 32, 4) == -22);             /* macro-tiled: not a linear buffer */
    shown.refuse = -5;
    CHECK(rk_present(f, h, 0, 256, 64, 32, 4) == -5);               /* the owner's answer */
    shown.refuse = 0;
    uint32_t a[6] = {h, 0, 256, 64, 32, 4};
    CHECK(rk_raw(f, (CG_PRESENT_CMD & ~0xffu) | 1u, a) == -25);    /* another 'C' number (MAP is the transport's) */
    CHECK(rk_raw(f, CG_PRESENT_CMD, a) == -25);                   /* round 7: PRESENT too (the adapter's) */
    CHECK(shown.calls == 3);
    /* the Gallium present stream (sdk/gallium/r300.c, recorded by
     * gallium_r300_test.c): the triangle, the util_blitter copy into the
     * linear GTT object (a nearest-sampled textured point), then
     * the PRESENT of that object */
    radeon_kms_close(f);
    unload_and_check();
    CHECK(load(0x4150, RK_BUS_AGP, 0) == 0 && radeon_kms_open(CLIENT_A, &f) == 0);   /* the recording's RV350 */
    struct replay_bo bos[16];
    unsigned nbos = 0, n = 0;
    int r = replay_file("tests/host/radeon_kms_r300_present.cs", f, bos, &nbos, 0, &n);
    if (r) fprintf(stderr, "  present stream: %d after %u CS (%s)\n", r, n, m.last_fault);
    CHECK(r == 0 && n >= 2 && shown.calls == 4 && shown.width == 64 && shown.height == 32 && shown.cpp == 4 &&
          shown.pitch == 256);
    CHECK(!rk_ddx_model_3d_errors());
    unsigned red = 0, black = 0;
    for (unsigned y = 0; y < 32; y++) for (unsigned x = 0; x < 64; x++) {
        uint32_t pixel;
        memcpy(&pixel, shown.rows + y * 256 + x * 4, sizeof(pixel));
        if ((pixel & 0xffffff) == 0xff0000) red++;
        if ((pixel & 0xffffff) == 0) black++;
    }
    CHECK(red == 256 && black == 1792);
    radeon_kms_status(&st);
    CHECK(st.presents == 1 && !st.quarantined);
    radeon_kms_close(f);
    /* without the owner's hook: -EOPNOTSUPP */
    unload_and_check();
    platform.present = NULL;
    CHECK(radeon_kms_unbind() == 0 && radeon_kms_bind(&platform) == 0);
    CHECK(load(0x4e48, RK_BUS_AGP, 0) == 0 && radeon_kms_open(CLIENT_A, &f) == 0);
    CHECK(rk_gem_create(f, 8192, GEM_DOMAIN_GTT, 0, &h) == 0 && rk_present(f, h, 0, 256, 64, 32, 4) == -95);
    radeon_kms_close(f);
    unload_and_check();
    platform.present = p_present;
    CHECK(radeon_kms_unbind() == 0 && radeon_kms_bind(&platform) == 0);
    printf("present: XRGB8888 GTT after its fence, RGB565 window, VRAM through the aperture, 8 refusals, the Gallium "
           "r300 present stream (%u CS: triangle, blit, PRESENT) accepted and shown, no hook -> -EOPNOTSUPP PASS\n", n);
}

/* AGP (round 4; round 7: radeon.agpmode as Linux, decision D15 replaced):
 * the layer's agp_* API over the bridge seam. */
static void test_agp(void)
{
    struct rk_status s;
    struct radeon_kms_status st;
    memset(&agpb, 0, sizeof(agpb));
    agpb.present = 1;
    /* radeon.agpmode=-1 (the v6.1.100 default, radeon_drv.c 150; round 8:
     * no longer CiukiOS's): radeon_agp_head_init reads the bridge
     * (agp_find_bridge, agp_copy_info with the host bridge filled in),
     * radeon_device_init moves the board to the PCI GART. */
    struct radeon_kms_params linux_default = params();
    linux_default.agpmode = -1;
    CHECK(load_with(0x4e48, RK_BUS_AGP, 0, &linux_default) == 0 && rk_status(&s) == 0);
    CHECK(s.agp_head && !(s.flags & 0x00080000u) && (s.flags & 0x00800000u) && s.accel_working);
    CHECK(!agpb.acquired && agpb.binds == 0 && !agpb.enabled_mode);
    unload_and_check();
    /* radeon.agpmode=4 with a bridge whose aperture the CPU may use
     * (agp_kern_info.cant_use_aperture 0, as drivers/char/agp reports for
     * PC chipsets): radeon_agp_init acquires and enables the bridge (4x) and
     * the AGP aperture becomes the GTT; the CPU then reaches GTT objects
     * through the aperture (radeon_ttm_io_mem_reserve: is_iomem =
     * !cant_use_aperture, radeon_agp_head_init copies it, radeon_agp.c 155),
     * which the layer refuses to map (ioremap only inside the owner's BARs):
     * radeon_wb_init fails, r300_init turns acceleration off and releases
     * the bridge (radeon_agp_fini), and upstream radeon_device_init retries
     * on the PCI GART (radeon_device.c 1443-1453), where it works. */
    struct radeon_kms_params p = params();
    p.agpmode = 4;
    int r = load_with(0x4e48, RK_BUS_AGP, 0, &p);
    CHECK(r == 0 && rk_status(&s) == 0);
    radeon_kms_status(&st);
    CHECK(agpb.enabled_mode == 0x1f000204 && st.accel_working && st.loaded);          /* 4x, fast writes off */
    CHECK(!(s.flags & 0x00080000u) && (s.flags & 0x00800000u) && !agpb.acquired);   /* PCI GART, bridge released */
    CHECK(s.ring_gpu >= s.gtt_start && s.ring_gpu < s.gtt_end && s.gtt_start != AGP_APERTURE);
    CHECK(rk_idle() == 0);
    unsigned enabled = (unsigned)agpb.enabled_mode;
    unload_and_check();
    /* The CiukiOS bridge seam reports cant_use_aperture (the CPU reaches
     * AGP pages through the kernel's linear map, never the aperture): the
     * AGP GART runs for agpmode 4, 8 and 0 (the bridge's own mode). The
     * ring, the IB pool and the write-back live in the aperture;
     * ttm_agp_backend binds their pages into the GATT; a client's GTT
     * object is bound too and the CP reaches its pages through the GATT.
     * Round 7 (fx-gpuplat N8): the object then goes TT -> SYSTEM -> TT
     * (radeon_bo_move: radeon_ttm_tt_unbind -> ttm_agp_unbind keeps its
     * agp_memory, ttm_agp_backend.c 91-94; radeon_ttm_tt_bind ->
     * ttm_agp_bind), and the CP must reach the same pages through the GATT
     * again: without the layer's patch 0001 ttm_agp_bind returns 0 with
     * nothing bound (ttm_agp_backend.c 58) and the GATT entries stay 0. */
    unsigned agp_binds = 0, rebinds = 0, modes = 0;
    const int agp_modes[] = {4, 8, 0};
    /* An AGP 2.0 bridge: 4x as asked; 8 is not a 2.0 rate (radeon_agp.c
     * 288-300: "Illegal AGP Mode", the default mode) and 0 is the default
     * mode, both the bridge's best, 4x; fast writes off (radeon_agp.c). */
    for (unsigned k = 0; k < 3; k++) {
        memset(&agpb, 0, sizeof(agpb));
        agpb.present = 1;
        agpb.cant_use_aperture = 1;
        p = params();
        p.agpmode = agp_modes[k];
        r = load_with(0x4e48, RK_BUS_AGP, 0, &p);
        CHECK(r == 0 && rk_status(&s) == 0);
        radeon_kms_status(&st);
        if (!(st.accel_working && (s.flags & 0x00080000u) && agpb.acquired))
            fprintf(stderr, "  agp mode %d: r %d accel %d flags %#x mode %#x binds %u\n", agp_modes[k], r,
                    st.accel_working, s.flags, agpb.enabled_mode, agpb.binds);
        CHECK(st.accel_working && (s.flags & 0x00080000u) && agpb.acquired);
        if ((uint32_t)agpb.enabled_mode != 0x1f000204u)
            fprintf(stderr, "  agp mode %d: bridge mode %#x\n", agp_modes[k], (unsigned)agpb.enabled_mode);
        CHECK((uint32_t)agpb.enabled_mode == 0x1f000204u);
        CHECK(s.gtt_start == AGP_APERTURE && s.gtt_size == GATT_PAGES * 4096ull && s.ring_gpu >= s.gtt_start &&
              s.ring_gpu < s.gtt_end && agpb.binds >= 2 && m.reg[AGP_BASE / 4] == AGP_APERTURE);
        struct radeon_kms_file *f = NULL;
        unsigned h = 0, mem = 0;
        unsigned long long off = 0, gpu = 0;
        int pinned = 0;
        struct radeon_kms_mapping map;
        CHECK(radeon_kms_open(CLIENT_A, &f) == 0 && rk_gem_create(f, 16384, GEM_DOMAIN_GTT, 0, &h) == 0);
        CHECK(rk_gem_mmap(f, h, &off) == 0 && radeon_kms_map(f, off, 16384, pfns, 4096, &map) == 0);
        uint8_t *page = pfn_ptr(pfns[1]);
        if (page) memset(page, 0x6b, 4096);
        struct rk_reloc rel[] = {{h, 0, GEM_DOMAIN_GTT, 0}};
        uint32_t ib[] = {PACKET0(RB3D_COLOROFFSET0, 0), 0, PACKET3(NOP, 0), 0};
        CHECK(rk_cs(f, ib, 4, rel, 1) == 0 && rk_gem_wait_idle(f, h) == 0);
        CHECK(rk_bo_where(f, h, &mem, &gpu, &pinned) == 0 && mem == TTM_PL_TT && gpu >= AGP_APERTURE);
        CHECK(page && gpu_ptr(gpu + 4096, 4096) == page && m.reg[RB3D_COLOROFFSET0 / 4] == (uint32_t)gpu);
        /* TT -> SYSTEM: unbound from the GATT, its pages kept. */
        unsigned unbinds = agpb.unbinds, binds = agpb.binds;
        CHECK(rk_bo_move(f, h, GEM_DOMAIN_CPU) == 0 && rk_bo_where(f, h, &mem, &gpu, &pinned) == 0 &&
              mem == TTM_PL_SYSTEM && agpb.unbinds == unbinds + 1);
        /* SYSTEM -> TT by the next CS's validation: bound again (patch 0001). */
        m.reg[RB3D_COLOROFFSET0 / 4] = 0;
        CHECK(rk_cs(f, ib, 4, rel, 1) == 0 && rk_gem_wait_idle(f, h) == 0);
        CHECK(rk_bo_where(f, h, &mem, &gpu, &pinned) == 0 && mem == TTM_PL_TT && gpu >= AGP_APERTURE);
        uint8_t *again = gpu_ptr(gpu + 4096, 4096);
        if (agpb.binds != binds + 1 || !again || again[17] != 0x6b)
            fprintf(stderr, "  agp rebind (mode %d): binds %u -> %u, GATT page %p\n", agp_modes[k], binds, agpb.binds,
                    (void *)again);
        CHECK(agpb.binds == binds + 1 && again && again[17] == 0x6b && m.reg[RB3D_COLOROFFSET0 / 4] == (uint32_t)gpu);
        rebinds += agpb.binds == binds + 1 && again && again[17] == 0x6b;
        CHECK(radeon_kms_unmap(f, off) == 0);
        radeon_kms_close(f);
        agp_binds += agpb.binds;
        unload_and_check();
        CHECK(!agpb.acquired && agp_live() == 0);
        modes++;
    }
    agpb.present = 0;
    agpb.cant_use_aperture = 0;
    printf("agp (round 7, agpmode as Linux): agpmode -1 (Linux's default) -> head from the bridge (i845 host bridge), PCI "
           "GART; agpmode 4 with an aperture the CPU would use -> bridge enabled (mode %#x), the layer refuses the "
           "aperture mapping, upstream falls back to the PCI GART; agpmode 4/8/0 with cant_use_aperture -> AGP GART "
           "(%u modes, %u GATT binds, ring/IB/client object through the GATT; TT->SYSTEM->TT re-bound %u of 3, "
           "fx-gpuplat N8), all released PASS\n", enabled, modes, agp_binds, rebinds);
}

/* Round 8 (owner decision 2026-11-25 15:32): AGP on by default. The CiukiOS
 * default radeon.agpmode is 0 (radeon_kms_default_params), the highest mode
 * the bridge and the chip report as radeon_agp_init picks it (radeon_agp.c
 * 253-301): families up to RV350 AND the chip's AGP_STATUS (with the v3 bit
 * forced) with the bridge's status, later families take the bridge's status;
 * AGP 3.0 -> 8x when offered, else 4x; AGP 2.0 -> 4x, 2x or 1x; the quirk
 * list (host bridge + chip + subsystem) overrides the default; fast writes
 * off. A failing AGP ends on the PCI (or PCIE) GART through upstream's own
 * paths: radeon_agp_init's errors -> radeon_agp_disable in r300_init/
 * r420_init, and radeon_device_init's retry when acceleration failed on AGP
 * (radeon_device.c 1443-1453). The seam reports cant_use_aperture as the
 * CiukiOS bridge does (TT pages through the kernel's linear map). */
struct agp_case {
    const char *name;
    unsigned device;
    uint32_t bridge_mode, chip_status;
    unsigned bridge_version;
    uint16_t host_vendor, host_device;
    unsigned subsys_vendor, subsys_device;
    int agpmode;                    /* 0: the default */
    int rate;
    uint32_t command;
};
static const struct agp_case agp_cases[] = {
    /* AGP 2.0 i845 (4x/2x/1x), R350 4x/2x/1x: 4x */
    {"R350, AGP 2.0 4x bridge", 0x4e48, 0x1f000207u, 0, 2, 0, 0, 0, 0, 0, 4, 0x1f000204u},
    /* AGP 3.0 bridge offering 8x and 4x (status bit 3), R350: 8x */
    {"R350, AGP 3.0 8x bridge", 0x4e48, 0x1f00021bu, 0, 3, 0x8086, 0x2578, 0, 0, 0, 8, 0x1f00020au},
    /* AGP 3.0 bridge offering 4x only: 4x (AGPv3 4x is rate bit 0) */
    {"R350, AGP 3.0 4x-only bridge", 0x4e48, 0x1f000219u, 0, 3, 0x8086, 0x2578, 0, 0, 0, 4, 0x1f000209u},
    /* the chip limits (RV350 status 2x/1x on a 4x bridge): 2x */
    {"RV350 2x chip, AGP 2.0 4x bridge", 0x4150, 0x1f000207u, 0x1f000233u, 2, 0, 0, 0, 0, 0, 2, 0x1f000202u},
    /* a 1x-only bridge: 1x */
    {"RV350, AGP 2.0 1x-only bridge", 0x4150, 0x1f000201u, 0, 2, 0, 0, 0, 0, 0, 1, 0x1f000201u},
    /* R420 (after RV350): the bridge's status only, the chip register not read */
    {"R420, AGP 3.0 8x bridge, chip register 2x", 0x4a49, 0x1f00021bu, 0x1f000233u, 3, 0x8086, 0x2578, 0, 0, 0, 8,
     0x1f00020au},
    /* the quirk list: Intel E7505 + RV350 AR 9600XT 1458:4038 "Needs AGPMode 4" (deb #515326) */
    {"RV350 AR on E7505 (quirk)", 0x4152, 0x1f00021bu, 0, 3, 0x8086, 0x2550, 0x1458, 0x4038, 0, 4, 0x1f000209u},
    /* another subsystem: no quirk, the bridge's best */
    {"RV350 AR on E7505 (other board)", 0x4152, 0x1f00021bu, 0, 3, 0x8086, 0x2550, 0x1458, 0x4039, 0, 8, 0x1f00020au},
    /* explicit rates: 2 on a 4x AGP 2.0 bridge; 4 on an 8x AGP 3.0 bridge; 8 on AGP 2.0 is "Illegal" -> 4 */
    {"R350 agpmode=2, AGP 2.0", 0x4e48, 0x1f000207u, 0, 2, 0, 0, 0, 0, 2, 2, 0x1f000202u},
    {"R350 agpmode=4, AGP 3.0 8x", 0x4e48, 0x1f00021bu, 0, 3, 0x8086, 0x2578, 0, 0, 4, 4, 0x1f000209u},
    {"R350 agpmode=8, AGP 2.0 (illegal)", 0x4e48, 0x1f000207u, 0, 2, 0, 0, 0, 0, 8, 4, 0x1f000204u},
};

static void agp_bridge(const struct agp_case *c)
{
    memset(&agpb, 0, sizeof(agpb));
    agpb.present = 1;
    agpb.cant_use_aperture = 1;
    agpb.mode = c->bridge_mode;
    agpb.version_major = c->bridge_version;
    agpb.vendor = c->host_vendor;
    agpb.device = c->host_device;
    chip_agp_status = c->chip_status;
    subsys_vendor = c->subsys_vendor;
    subsys_device = c->subsys_device;
}

static void agp_done(void)
{
    memset(&agpb, 0, sizeof(agpb));
    chip_agp_status = 0;
    subsys_vendor = subsys_device = 0;
}

static void test_agp_default(void)
{
    struct radeon_kms_params p = params();
    struct radeon_kms_status st;
    struct rk_status s;
    unsigned selected = 0, fallbacks = 0;
    CHECK(p.agpmode == 0 && RADEON_KMS_AGPMODE_DEFAULT == 0);
    /* Mode selection: every case ends on the AGP GART with acceleration,
     * the rate and the bridge command as upstream computes them. */
    for (unsigned k = 0; k < sizeof(agp_cases) / sizeof(agp_cases[0]); k++) {
        const struct agp_case *c = &agp_cases[k];
        agp_bridge(c);
        p = params();
        if (c->agpmode) p.agpmode = c->agpmode;
        int r = load_with(c->device, RK_BUS_AGP, 0, &p);
        CHECK(r == 0 && rk_status(&s) == 0);
        radeon_kms_status(&st);
        bool ok = st.accel_working && st.gart == RADEON_KMS_GART_AGP && (int)st.agp_rate == c->rate &&
                  st.agp_command == c->command && (uint32_t)agpb.enabled_mode == c->command && agpb.acquired &&
                  s.gtt_start == AGP_APERTURE && s.ring_gpu >= s.gtt_start && s.ring_gpu < s.gtt_end && agpb.binds >= 2;
        if (!ok || verbose)
            fprintf(stderr, "  agp %s: r %d accel %d gart %u rate %u command %#x bridge %#x (want %d/%#x)\n", c->name, r,
                    st.accel_working, st.gart, st.agp_rate, st.agp_command, (unsigned)agpb.enabled_mode, c->rate,
                    c->command);
        CHECK(ok);
        selected += ok;
        unload_and_check();
        CHECK(!agpb.acquired && agp_live() == 0);
        agp_done();
    }
    /* Fallbacks with the default agpmode 0. (1) No bridge (the seam answers
     * -ENODEV): radeon_agp_head_init gives no head, radeon_agp_init answers
     * -ENODEV, r300_init takes the PCI GART. */
    memset(&agpb, 0, sizeof(agpb));
    CHECK(load(0x4e48, RK_BUS_AGP, 0) == 0 && rk_status(&s) == 0);
    radeon_kms_status(&st);
    bool f1 = st.accel_working && st.gart == RADEON_KMS_GART_PCI && !s.agp_head && !agpb.enabled_mode && !agpb.acquired;
    CHECK(f1);
    unload_and_check();
    /* (2) The bridge held by another user (a classic DRI1 owner through
     * ciuki_agp_drm_acquire): agp_backend_acquire NULL, -ENODEV, PCI GART;
     * the other user's bridge untouched. */
    agp_bridge(&agp_cases[0]);
    agpb.acquired = 1;
    CHECK(load(0x4e48, RK_BUS_AGP, 0) == 0 && rk_status(&s) == 0);
    radeon_kms_status(&st);
    bool f2 = st.accel_working && st.gart == RADEON_KMS_GART_PCI && s.agp_head && agpb.acquired && !agpb.enabled_mode &&
              agpb.binds == 0;
    CHECK(f2);
    agpb.acquired = 0;
    unload_and_check();
    agp_done();
    /* (3) An aperture below 32 MiB ("AGP aperture too small", -EINVAL,
     * radeon_agp.c 245-251): the bridge released, PCI GART. */
    agp_bridge(&agp_cases[0]);
    agpb.aperture_bytes = 16u << 20;
    CHECK(load(0x4e48, RK_BUS_AGP, 0) == 0 && rk_status(&s) == 0);
    radeon_kms_status(&st);
    bool f3 = st.accel_working && st.gart == RADEON_KMS_GART_PCI && !agpb.acquired && !agpb.enabled_mode;
    CHECK(f3);
    unload_and_check();
    agp_done();
    /* (4) AGP enabled but failing underneath (the GATT never translates:
     * the CP cannot fetch its ring): the ring test fails, r300_startup
     * turns acceleration off and releases the bridge (radeon_agp_fini),
     * radeon_device_init resets the ASIC, finishes and retries with
     * radeon_agp_disable: PCI GART, acceleration on, no AGP memory left. */
    agp_bridge(&agp_cases[0]);
    agpb.gatt_dead = 1;
    CHECK(load(0x4e48, RK_BUS_AGP, 0) == 0 && rk_status(&s) == 0);
    radeon_kms_status(&st);
    bool f4 = st.accel_working && st.gart == RADEON_KMS_GART_PCI && agpb.enabled_mode == 0x1f000204 && !agpb.acquired &&
              agp_live() == 0 && s.ring_gpu >= s.gtt_start && s.gtt_start != AGP_APERTURE;
    if (!f4)
        fprintf(stderr, "  agp dead GATT: accel %d gart %u bridge %#x acquired %d live %u\n", st.accel_working, st.gart,
                (unsigned)agpb.enabled_mode, agpb.acquired, agp_live());
    CHECK(f4);
    CHECK(rk_idle() == 0);
    unload_and_check();
    agp_done();
    /* (5) RV410 behind an AGP bridge chip, no host bridge: radeon_agp_disable
     * forces such a board to the PCIE GART (radeon_asic.c 161-169). */
    CHECK(load(0x5e4b, RK_BUS_AGP, 1) == 0 && rk_status(&s) == 0);
    radeon_kms_status(&st);
    bool f5 = st.accel_working && st.gart == RADEON_KMS_GART_PCIE && s.gart_pcie;
    CHECK(f5);
    unload_and_check();
    fallbacks = (unsigned)f1 + f2 + f3 + f4 + f5;
    printf("agp default (round 8, owner decision: agpmode 0): %u of %u mode selections as radeon_agp_init (AGP 2.0 "
           "4x/2x/1x, AGP 3.0 8x/4x, chip status up to RV350, bridge status for R420, the E7505 quirk and its "
           "non-match, explicit 2/4/8); %u of 5 fallbacks to the PCI/PCIE GART through upstream's paths (no bridge, "
           "bridge held by another user, 16 MiB aperture, a dead GATT -> radeon_device_init retry, RV410 -> PCIE) "
           "PASS\n", selected, (unsigned)(sizeof(agp_cases) / sizeof(agp_cases[0])), fallbacks);
}

/* The radeon2d handover (owner.c, round 4) with the real module on the model:
 * radeon2d's lent accessors are the model's registers. */
void radeon_kms_owner_reset_for_test(void);
static struct {
    int valid, busy, quarantines, idle_calls, cp_refusals, sections, open, nested, refuse_section;
    unsigned status_reads, revoke_at;   /* round 5: the mapping revoked at the Nth GEN_INT_STATUS read */
    uint32_t memory_location;           /* round 6: radeon2d's admitted MC_FB_LOCATION (engine.c) */
    const char *reason;
} r2d;
static unsigned o_read(void *c, unsigned reg)
{
    if (reg == GEN_INT_STATUS && r2d.revoke_at && ++r2d.status_reads == r2d.revoke_at) {
        r2d.valid = 0;                                  /* radeon2d revoked its mapping ... */
        m.reg[GEN_INT_STATUS / 4] |= SW_INT_TEST;       /* ... as another interrupt came in */
    }
    return reg_read(c, reg);
}
static void o_write(void *c, unsigned reg, unsigned v) { reg_write(c, reg, v); }
static unsigned char o_read8(void *c, unsigned reg) { return reg_read8(c, reg); }
static int o_write8(void *c, unsigned reg, unsigned char v) { reg_write8(c, reg, v); return 0; }
static unsigned firmware_restores;
static int firmware_refused;
static int o_firmware_restore(void *c, const unsigned int scratch[8])
{
    (void)c;
    if (firmware_refused) return -13;
    if (m.config[4] & 4) return -5;
    for (unsigned i = 0; i < 8; i++) reg_write(NULL, 0x10u + 4u * i, scratch[i]);
    firmware_restores++;
    return 0;
}
static int o_valid(void *c) { (void)c; return r2d.valid; }
static int o_mc_relocated(void *c, unsigned int location)
{ (void)c; r2d.memory_location = location; return 0; }
/* radeon2d/engine.c idle_proof: a running CP (CP_CSQ_CNTL nonzero) or a
 * moved MC_FB_LOCATION is not radeon2d's engine any more: -EIO, and
 * radeon_engine_idle quarantines the engine (round 5: the stub refuses as
 * the real proof does). */
static void o_quarantine(void *c, const char *why) { (void)c; r2d.quarantines++; r2d.reason = why; }
static int o_idle(void *c)
{
    r2d.idle_calls++;
    /* round 6: and MC_FB_LOCATION must still be the one radeon2d was
     * admitted with (engine.c idle_proof: memory_location) */
    if (m.reg[CP_CSQ_CNTL / 4] || m.reg[MC_FB_LOCATION / 4] != r2d.memory_location) {
        r2d.cp_refusals++;
        r2d.valid = 0;
        o_quarantine(c, "engine_wait_failed");
        return -5;
    }
    return r2d.busy ? -110 : 0;
}
/* radeon2d's presenter section (fbdev_render3d_enter/leave): balanced, never nested. */
static int o_enter(void *c)
{
    (void)c;
    if (r2d.refuse_section) return -16;
    if (r2d.open) r2d.nested++;
    r2d.open++;
    r2d.sections++;
    return 0;
}
static void o_leave(void *c) { (void)c; if (r2d.open) r2d.open--; else r2d.nested++; }
static const unsigned saved_2d[] = {0x16e0, 0x142c, 0x1428, 0x16e8, 0x16ec, 0x16f0, 0x146c, 0x147c, 0x1478, 0x16cc,
                                    0x16c0, 0x3428, 0x1c3c, 0x172c, 0x0b00};
static struct radeon_kms_owner_host owner_host(unsigned device)
{
    struct radeon_kms_owner_host o = {
        .services = &services, .vendor = 0x1002, .device = device, .irq = 11, .aperture_base = APER_BASE,
        .aperture_bytes = VRAM_BYTES, .register_base = REG_BASE, .aperture_window = m.vram,
        .register_window = register_window, .register_bytes = REG_BYTES, .heap_first = 4ull << 20,
        .heap_end = 12ull << 20, .read = o_read, .write = o_write, .read8 = o_read8, .write8 = o_write8,
        .config = p_config, .copy_from_user = p_from_user, .copy_to_user = p_to_user, .rom = p_rom,
        .rom_release = p_rom_release, .valid = o_valid, .idle = o_idle, .quarantine = o_quarantine,
        .present = p_present, .enter = o_enter, .leave = o_leave, .mc_relocated = o_mc_relocated, .firmware_restore = o_firmware_restore};
    return o;
}
static void owner_board(unsigned device, unsigned bus)
{
    unsigned family = 0, flags = 0;
    rk_identify(device, &family, &flags);
    model_reset(device, bus, family);
    make_rom(0);
    memset(&r2d, 0, sizeof(r2d));
    r2d.valid = 1;
    r2d.memory_location = m.reg[MC_FB_LOCATION / 4];
    config_fail = 0;
    for (unsigned i = 0; i < 15; i++) m.reg[saved_2d[i] / 4] = 0x2d000000u | i;   /* radeon2d's 2D context */
    radeon_kms_owner_reset_for_test();
}
static int saved_2d_intact(void)
{
    for (unsigned i = 0; i < 15; i++) if (m.reg[saved_2d[i] / 4] != (0x2d000000u | i)) return 0;
    return 1;
}

static void test_owner(void)
{
    struct radeon_kms_owner_host o;
    struct radeon_kms_file *f = NULL;
    struct radeon_kms_status st;
    CHECK(radeon_kms_unbind() == 0);   /* the owner binds the port itself */
    /* Unsupported silicon never acquires the shared owner. */
    owner_board(0x7140, RK_BUS_AGP); o = owner_host(0x7140);
    CHECK(radeon_kms_owner_prepare(&o) == -95 && radeon_kms_owner_state() == RADEON_KMS_IDLE);
    /* D8: a BIOS layout with VRAM away from BAR0 is relocated by upstream;
     * the owner rebases its 2D surfaces before its idle proof. */
    owner_board(0x4e44, RK_BUS_AGP); m.reg[MC_FB_LOCATION / 4] = 0xdfffc000u; o = owner_host(0x4e44);
    r2d.memory_location = m.reg[MC_FB_LOCATION / 4];
    CHECK(radeon_kms_owner_prepare(&o) == 0 && radeon_kms_owner_load() == 0);
    CHECK((m.reg[MC_FB_LOCATION / 4] << 16) == APER_BASE && r2d.memory_location == m.reg[MC_FB_LOCATION / 4]);
    CHECK(r2d.quarantines == 0 && radeon_kms_owner_stop() == 0);
    /* no usable microcode through the kernel's firmware service */
    owner_board(0x4e44, RK_BUS_AGP); o = owner_host(0x4e44);
    firmware_mode = FW_MISSING;
    CHECK(radeon_kms_owner_prepare(&o) == -2 && !strcmp(firmware_last, "radeon/R300_cp.bin"));
    firmware_mode = FW_ODD;
    owner_board(0x5549, RK_BUS_PCIE); o = owner_host(0x5549);
    CHECK(radeon_kms_owner_prepare(&o) == -2 && !strcmp(firmware_last, "radeon/R420_cp.bin") && firmware_live == 0);
    firmware_mode = FW_OK;
    /* prepare, then a busy 2D engine refuses the load without touching anything */
    owner_board(0x4150, RK_BUS_AGP); o = owner_host(0x4150);   /* the triangle recording's RV350 */
    CHECK(radeon_kms_owner_prepare(&o) == 0 && radeon_kms_owner_state() == RADEON_KMS_PREPARED && firmware_live == 0);
    r2d.busy = 1;
    CHECK(radeon_kms_owner_load() == -110 && radeon_kms_owner_state() == RADEON_KMS_PREPARED && m.me_words == 0);
    r2d.busy = 0;
    /* load: the module bound to radeon2d's accessors from now until unload;
     * the CP runs, radeon2d's 2D context is back and idle */
    CHECK(radeon_kms_owner_load() == 0 && radeon_kms_owner_state() == RADEON_KMS_LOADED);
    radeon_kms_status(&st);
    CHECK(st.loaded && st.accel_working && st.heap_first == 4ull << 20 && st.heap_end == 12ull << 20 &&
          firmware_matches("R300_cp.bin") && saved_2d_intact() && (m.config[4] & 4) && radeon_kms_layer_device());
    /* a session: a busy 2D engine refuses it; then enter, render, leave */
    r2d.busy = 1;
    CHECK(radeon_kms_owner_enter() == -110 && radeon_kms_owner_state() == RADEON_KMS_LOADED);
    r2d.busy = 0;
    CHECK(radeon_kms_owner_enter() == 0 && radeon_kms_owner_state() == RADEON_KMS_ACTIVE);
    CHECK(radeon_kms_open(CLIENT_A, &f) == 0);
    struct replay_bo bos[16];
    unsigned nbos = 0, n = 0;
    int rr = replay_file("tests/host/radeon_kms_r300_triangle.cs", f, bos, &nbos, 0, &n);
    if (rr) fprintf(stderr, "  owner replay: %d after %u CS\n", rr, n);
    CHECK(rr == 0 && n >= 1);
    uint32_t centre = 0;
    CHECK(r3d_read_color(r3d, &r3d_mem, 32, 16, &centre) == 0 && (centre & 0x00ffffffu) == 0x00ff0000u);
    CHECK(radeon_kms_owner_stop() == -16 && radeon_kms_owner_state() == RADEON_KMS_ACTIVE);  /* stop refused mid-session */
    CHECK(radeon_kms_owner_leave() == 0 && radeon_kms_owner_state() == RADEON_KMS_LOADED && saved_2d_intact());
    CHECK(radeon_kms_owner_stop() == -16 && radeon_kms_owner_state() == RADEON_KMS_LOADED);  /* a client is open */
    radeon_kms_close(f);
    /* stop: unload, radeon2d's 2D context, bus mastering off, nothing held */
    CHECK(radeon_kms_owner_stop() == 0 && radeon_kms_owner_state() == RADEON_KMS_IDLE && r2d.quarantines == 0);
    CHECK(saved_2d_intact() && !(m.config[4] & 4) && !radeon_kms_layer_device() && dma_live() == 0 &&
          firmware_live == 0 && !irq.attached);
    /* the lent mapping lost while loaded: radeon2d quarantined (VESA
     * fallback), every later request refused, stop unloads */
    owner_board(0x5b60, RK_BUS_PCIE); o = owner_host(0x5b60);
    CHECK(radeon_kms_owner_prepare(&o) == 0 && radeon_kms_owner_load() == 0);
    r2d.valid = 0;
    CHECK(radeon_kms_owner_enter() == -5 && radeon_kms_owner_state() == RADEON_KMS_LOST && r2d.quarantines == 1 &&
          !strcmp(r2d.reason, "lent_mapping_invalid"));
    CHECK(radeon_kms_owner_prepare(&o) == -5 && radeon_kms_owner_load() == -5);
    CHECK(radeon_kms_owner_stop() == 0 && !radeon_kms_layer_device() && dma_live() == 0);
    /* an upstream BUG/WARN while loaded: the same quarantine, never a halt */
    owner_board(0x4a49, RK_BUS_AGP); o = owner_host(0x4a49);
    CHECK(radeon_kms_owner_prepare(&o) == 0 && radeon_kms_owner_load() == 0 && radeon_kms_owner_enter() == 0);
    void ciuki_radeon_kms_fault(const char *what, const char *file, int line_no);
    ciuki_radeon_kms_fault("bug", "r100.c", 1);
    CHECK(radeon_kms_owner_state() == RADEON_KMS_LOST && r2d.quarantines == 1 && !strcmp(r2d.reason, "bug"));
    CHECK(radeon_kms_owner_stop() == 0 && !radeon_kms_layer_device() && dma_live() == 0);
    /* Decision D7 under the owner: a lockup that upstream radeon_gpu_reset
     * recovers, beyond the reset limit, quarantines the family; radeon2d's
     * quarantine keeps the display on its VESA fallback. */
    owner_board(0x4150, RK_BUS_AGP); o = owner_host(0x4150);
    struct radeon_kms_params lp = params();
    lp.lockup_timeout_ms = 200;
    lp.reset_limit = 0;
    o.params = &lp;
    unsigned hh = 0;
    CHECK(radeon_kms_owner_prepare(&o) == 0 && radeon_kms_owner_load() == 0 && radeon_kms_owner_enter() == 0);
    CHECK(radeon_kms_open(CLIENT_A, &f) == 0 && rk_gem_create(f, 4096, GEM_DOMAIN_GTT, 0, &hh) == 0);
    int hr = hang_and_wait(f, hh);
    CHECK(hr == -11 && m.soft_resets == 1 && radeon_kms_owner_state() == RADEON_KMS_LOST && r2d.quarantines == 1 &&
          !strcmp(r2d.reason, "gpu reset limit reached"));
    CHECK(radeon_kms_owner_stop() == -16);   /* the client still holds the module */
    radeon_kms_close(f);
    CHECK(radeon_kms_owner_stop() == 0 && !radeon_kms_layer_device() && dma_live() == 0 && !irq.attached);
    m.cp_hung = 0;
    radeon_kms_owner_reset_for_test();
    CHECK(radeon_kms_bind(&platform) == 0);
    printf("owner: R100/R200 refused, FB layout and firmware (through the kernel's firmware service) checks, busy-2D "
           "refusals, load bound to radeon2d's accessors with the 3D heap, session renders the triangle, stop refused "
           "while active or with a client, 15 2D registers restored, unload releases everything, lost mapping and BUG "
           "quarantine radeon2d, a reset over the limit (D7) quarantines radeon2d (VESA fallback) PASS\n");
}

/* Round 5: the findings of build/codex/review-r300-1.md, each with the case
 * that failed before its fix. */
#define CSQ_RUNNING() ((m.reg[CP_CSQ_CNTL / 4] >> 28) != 0)

/* Runs fn in a child with a deadline: a handler that never returns fails the
 * test instead of hanging the suite. 0 when fn returned 0 in time. */
static int bounded(int (*fn)(void), unsigned seconds)
{
    pid_t pid = fork();
    if (pid < 0) return -1;
    if (!pid) {
        alarm(seconds);
        _exit(fn() & 0x7f);
    }
    int status = 0;
    if (waitpid(pid, &status, 0) != pid) return -1;
    if (WIFSIGNALED(status)) {
        fprintf(stderr, "  bounded child: signal %d (no return within %u s)\n", WTERMSIG(status), seconds);
        return -2;
    }
    return WIFEXITED(status) ? WEXITSTATUS(status) : -3;
}

int rk_pll_update(int second);
static int pll_stuck(void)
{
    int before = failures;
    struct linuxdrm_stats stats;
    unsigned long long allocations = live_allocs;
    unsigned long long start = m.clock_us;
    CHECK(rk_pll_update(m.pll_busy_index == 0x2b) == -110);
    linuxdrm_get_stats(radeon_kms_layer_device(), &stats);
    CHECK(stats.quarantined && stats.hangs && !m.pll_updates && live_allocs == allocations);
    CHECK(m.pll_reads && m.pll_reads <= 500000);
    if (m.pll_stopped_clock) CHECK(m.pll_reads >= 100000);
    else CHECK(m.clock_us - start >= 500000 && m.clock_us - start <= 501000);
    /* A timed-out driver stays retained and refuses another entry. */
    unsigned reads = m.pll_reads;
    CHECK(linuxdrm_poll(radeon_kms_layer_device()) < 0 && reads == m.pll_reads);
    return failures != before;
}
static void test_pll_deadlines(void)
{
    CHECK(!load(0x5144, RK_BUS_PCI, 0));
    for (unsigned head = 0; head < 2; head++) {
        m.pll_busy_index = head ? 0x2b : 0x03;
        m.pll[m.pll_busy_index] = 0x123;
        m.pll_clear_after = 3;
        m.pll_reads = m.pll_updates = 0;
        CHECK(!rk_pll_update(head) && m.pll_reads >= 4 && m.pll_updates == 1 &&
              (m.pll[m.pll_busy_index] & ~0x8000u) == 0x123);
        m.pll_clear_after = m.pll_reads = m.pll_updates = 0;
        CHECK(!bounded(pll_stuck, 10));
        m.pll_stopped_clock = 1;
        CHECK(!bounded(pll_stuck, 10));
        m.pll_stopped_clock = 0;
    }
    m.pll_busy_index = 0;
    unload_and_check();
    puts("legacy KMS PLL: both real update loops, delayed completion, 500 ms timeout, stopped-clock ceiling; "
         "no update on failure, real DRM quarantine/retention PASS");
}

/* Finding 2, in the child: the lent mapping is revoked while upstream
 * r100_irq_process runs (at its second RADEON_GEN_INT_STATUS read); the
 * handler must end, and the line is never dispatched to it again. */
static int lost_in_handler(void)
{
    m.reg[GEN_INT_CNTL / 4] |= SW_INT_TEST;
    m.reg[GEN_INT_STATUS / 4] |= SW_INT_TEST;
    r2d.status_reads = 0;
    r2d.revoke_at = 2;
    struct linuxdrm_device *d = radeon_kms_layer_device();
    if (!d) return 1;
    (void)linuxdrm_irq(d);
    (void)linuxdrm_irq_thread(d);
    if (radeon_kms_owner_state() != RADEON_KMS_LOST || strcmp(r2d.reason, "lent_mapping_invalid")) return 2;
    unsigned reads = r2d.status_reads;
    m.reg[GEN_INT_STATUS / 4] |= SW_INT_TEST;
    if (linuxdrm_irq(d) != 0 || r2d.status_reads != reads) return 3;   /* not dispatched again */
    return 0;
}

/* Finding 3, in a child (the layer keeps a quarantined device for the
 * process): failures counted by CHECK, returned. radeon.lockup_timeout 0
 * (upstream: no lockup detection; refused at load since round 5, set here
 * on the loaded module) lets the layer's bound on the drain's unbounded
 * fence wait end it: a hung-wait quarantine of the layer's device. */
extern int radeon_lockup_timeout;
static int lost_with_work_retained(void)
{
    int before = failures;
    struct radeon_kms_file *f = NULL;
    unsigned h = 0;
    radeon_lockup_timeout = 0;
    CHECK(radeon_kms_owner_enter() == 0);
    CHECK(radeon_kms_open(CLIENT_A, &f) == 0 && rk_gem_create(f, 4096, GEM_DOMAIN_GTT, 0, &h) == 0);
    struct rk_reloc rel[] = {{h, 0, GEM_DOMAIN_GTT, 0}};
    uint32_t ib[] = {PACKET0(RB3D_COLOROFFSET0, 0), 0, PACKET3(NOP, 0), 0};
    m.hang_at_ib = 1;
    CHECK(rk_cs(f, ib, 4, rel, 1) == 0 && CSQ_RUNNING());
    r2d.valid = 0;
    CHECK(radeon_kms_owner_leave() == -5 && radeon_kms_owner_state() == RADEON_KMS_LOST && r2d.open == 0);
    CHECK(linuxdrm_owner_lost(radeon_kms_layer_device()));
    radeon_kms_close(f);
    unsigned retained = dma_live();
    int sr = radeon_kms_owner_stop();
    if (sr != -5) fprintf(stderr, "  retained: stop %d reason %s\n", sr, radeon_kms_owner_reason());
    CHECK(sr == -5 && !strcmp(radeon_kms_owner_reason(), "module_retained") && radeon_kms_layer_device() &&
          dma_live() == retained && retained > 0 && !(m.config[4] & 4) && m.freed_live == 0);
    return failures - before;
}

static void test_owner_round5(void)
{
    struct radeon_kms_owner_host o;
    struct radeon_kms_file *f = NULL;
    struct radeon_kms_status st;
    struct radeon_kms_params lp;
    unsigned h = 0;
    CHECK(radeon_kms_unbind() == 0);
    /* Finding 4: no 3D heap, no 3D owner (TTM would get the live scanout). */
    owner_board(0x4150, RK_BUS_AGP); o = owner_host(0x4150);
    o.heap_first = o.heap_end = 0;
    CHECK(radeon_kms_owner_prepare(&o) == -19 && !strcmp(radeon_kms_owner_reason(), "heap_absent") &&
          radeon_kms_owner_state() == RADEON_KMS_IDLE && m.me_words == 0);
    /* Round 7: radeon.agpmode as Linux (D15 replaced): agpmode 4 is admitted
     * by prepare (round 5 refused it with "agpmode_refused"). */
    owner_board(0x4150, RK_BUS_AGP); o = owner_host(0x4150);
    lp = params();
    lp.agpmode = 4;
    o.params = &lp;
    CHECK(radeon_kms_owner_prepare(&o) == 0 && radeon_kms_owner_state() == RADEON_KMS_PREPARED &&
          radeon_kms_owner_stop() == 0 && radeon_kms_owner_state() == RADEON_KMS_IDLE);
    /* Finding 1: the handover idle sees the CP stopped (upstream
     * r100_cp_disable); radeon2d's real idle proof refuses a running CP. */
    owner_board(0x4150, RK_BUS_AGP); o = owner_host(0x4150);
    CHECK(radeon_kms_owner_prepare(&o) == 0 && radeon_kms_owner_load() == 0);
    CHECK(radeon_kms_owner_state() == RADEON_KMS_LOADED && r2d.cp_refusals == 0 && r2d.quarantines == 0 &&
          !CSQ_RUNNING() && radeon_kms_cp_parked() && saved_2d_intact() && r2d.open == 0 && r2d.nested == 0);
    unsigned me_after_load = m.me_words;
    /* An explicit session restarts the CP with upstream r100_cp_init (the
     * microcode again, the ring test) and stops it at the end. */
    CHECK(radeon_kms_owner_enter() == 0 && CSQ_RUNNING() && !radeon_kms_cp_parked() && m.me_words == me_after_load + 256);
    CHECK(radeon_kms_owner_leave() == 0 && !CSQ_RUNNING() && radeon_kms_cp_parked() && r2d.cp_refusals == 0 &&
          saved_2d_intact() && r2d.open == 0);
    /* A client's CS outside any session is a session by itself (the
     * module's engine hook): it renders, and radeon2d gets the engine back
     * with the CP stopped and its 2D context, in a balanced section. */
    CHECK(radeon_kms_open(CLIENT_A, &f) == 0);
    struct replay_bo bos[16];
    unsigned nbos = 0, n = 0, sections = (unsigned)r2d.sections;
    int rr = replay_file("tests/host/radeon_kms_r300_triangle.cs", f, bos, &nbos, 0, &n);
    if (rr) fprintf(stderr, "  round-5 replay: %d after %u CS (%s)\n", rr, n, m.last_fault);
    uint32_t centre = 0;
    CHECK(rr == 0 && n >= 1 && r3d_read_color(r3d, &r3d_mem, 32, 16, &centre) == 0 &&
          (centre & 0x00ffffffu) == 0x00ff0000u);
    CHECK(!CSQ_RUNNING() && r2d.cp_refusals == 0 && r2d.quarantines == 0 && saved_2d_intact() &&
          r2d.sections >= (int)(sections + n) && r2d.open == 0 && r2d.nested == 0 &&
          radeon_kms_owner_state() == RADEON_KMS_LOADED);
    /* A refused presenter section refuses the CS, touching nothing. */
    r2d.refuse_section = 1;
    CHECK(rk_gem_create(f, 4096, GEM_DOMAIN_GTT, 0, &h) == 0);
    struct rk_reloc rel[] = {{h, 0, GEM_DOMAIN_GTT, 0}};
    uint32_t ib[] = {PACKET0(RB3D_COLOROFFSET0, 0), 0, PACKET3(NOP, 0), 0};
    unsigned me_before = m.me_words;
    CHECK(rk_cs(f, ib, 4, rel, 1) == -16 && m.me_words == me_before && !CSQ_RUNNING());
    r2d.refuse_section = 0;
    radeon_kms_close(f);
    CHECK(radeon_kms_owner_stop() == 0 && radeon_kms_owner_state() == RADEON_KMS_IDLE && saved_2d_intact() &&
          !(m.config[4] & 4) && dma_live() == 0 && m.freed_live == 0 && r2d.open == 0);
    /* A lockup found by the session's drain takes the D7 reset (upstream
     * radeon_gpu_reset), then the CP stops as usual. */
    owner_board(0x4150, RK_BUS_AGP); o = owner_host(0x4150);
    for (unsigned i = 0; i < 8; i++) m.reg[(0x10 + 4*i)/4] = 0xb1050000u | i;
    lp = params();
    lp.lockup_timeout_ms = 200;
    o.params = &lp;
    CHECK(radeon_kms_owner_prepare(&o) == 0 && radeon_kms_owner_load() == 0 && radeon_kms_open(CLIENT_A, &f) == 0);
    CHECK(rk_gem_create(f, 4096, GEM_DOMAIN_GTT, 0, &h) == 0);
    rel[0].handle = h;
    m.hang_at_ib = 1;     /* after the session's CP restart and ring test */
    int cr = rk_cs(f, ib, 4, rel, 1);
    radeon_kms_status(&st);
    if (cr || m.soft_resets != 1 || st.resets != 1 || st.quarantined || CSQ_RUNNING() ||
        radeon_kms_owner_state() != RADEON_KMS_LOADED)
        fprintf(stderr, "  drain lockup: cs %d soft %u resets %u q %d (%s) csq %d state %d (%s) refusals %d open %d\n",
                cr, m.soft_resets, st.resets, st.quarantined, st.quarantine_reason ? st.quarantine_reason : "-",
                CSQ_RUNNING(), radeon_kms_owner_state(), radeon_kms_owner_reason(), r2d.cp_refusals, r2d.open);
    CHECK(cr == 0 && m.soft_resets == 1 && st.resets == 1 && !st.quarantined && !CSQ_RUNNING() &&
          radeon_kms_owner_state() == RADEON_KMS_LOADED && r2d.cp_refusals == 0 && r2d.open == 0);
    radeon_kms_close(f);
    CHECK(radeon_kms_owner_stop() == 0 && dma_live() == 0 && m.freed_live == 0);
    /* Finding 2: the mapping revoked inside the interrupt handler; the
     * upstream loop ends and the action is never dispatched again. */
    owner_board(0x4150, RK_BUS_AGP); o = owner_host(0x4150);
    CHECK(radeon_kms_owner_prepare(&o) == 0 && radeon_kms_owner_load() == 0 && irq.attached);
    CHECK(bounded(lost_in_handler, 20) == 0);
    radeon_kms_owner_reset_for_test();
    /* Finding 3 (a): the mapping lost while the CP runs with work queued: bus
     * mastering goes off (read back) before any DMA page is freed. When the
     * layer's own bound on the drain's unbounded fence wait
     * (LINUXDRM_UNBOUNDED_WAIT_MS) ends it, the layer quarantines its device
     * and keeps the module for the process (hence a child): nothing is
     * freed and stop answers -5. */
    owner_board(0x4150, RK_BUS_AGP); o = owner_host(0x4150);
    CHECK(radeon_kms_owner_prepare(&o) == 0 && radeon_kms_owner_load() == 0);
    CHECK(bounded(lost_with_work_retained, 120) == 0);
    radeon_kms_owner_reset_for_test();
    /* With lockup detection (here 200 ms) the drain's lockup reaches the D7
     * path, which refuses to reset a lost device (ciuki_radeon_kms_gpu_reset);
     * the module is unloaded after bus mastering went off. A PCIe board:
     * upstream keeps the fences in write-back memory there (radeon_wb_init
     * disables write-back on AGP boards), so radeon_fence_driver_fini's
     * force completion reaches them without the lost mapping and the
     * client's object is freed too (on AGP its fence register cannot be
     * written: that object stays, design 13.4). */
    owner_board(0x5b60, RK_BUS_PCIE); o = owner_host(0x5b60);
    for (unsigned i = 0; i < 8; i++) m.reg[(0x10 + 4*i)/4] = 0xb1050000u | i;
    lp = params();
    lp.lockup_timeout_ms = 200;
    o.params = &lp;
    CHECK(radeon_kms_owner_prepare(&o) == 0 && radeon_kms_owner_load() == 0 && radeon_kms_owner_enter() == 0);
    CHECK(radeon_kms_open(CLIENT_A, &f) == 0 && rk_gem_create(f, 4096, GEM_DOMAIN_GTT, 0, &h) == 0);
    rel[0].handle = h;
    m.hang_at_ib = 1;
    int cs3 = rk_cs(f, ib, 4, rel, 1);
    if (cs3 || !CSQ_RUNNING()) fprintf(stderr, "  lost with work: cs %d csq %d state %d (%s)\n", cs3, CSQ_RUNNING(),
                                       radeon_kms_owner_state(), radeon_kms_owner_reason());
    CHECK(cs3 == 0 && CSQ_RUNNING());
    r2d.valid = 0;
    CHECK(radeon_kms_owner_leave() == -5 && radeon_kms_owner_state() == RADEON_KMS_LOST && r2d.open == 0);
    radeon_kms_close(f);
    /* A refused firmware-only lease retains the module and DMA resources;
     * retry through a validated fresh lease restores all eight words while
     * the ordinary module mapping is still invalid. */
    unsigned before_restore = firmware_restores, before_dma = dma_live();
    firmware_refused = 1;
    CHECK(radeon_kms_owner_stop() == -13 && dma_live() == before_dma &&
          firmware_restores == before_restore && !strcmp(radeon_kms_owner_reason(), "firmware_lease_refused"));
    firmware_refused = 0;
    {
        struct linuxdrm_stats ls;
        linuxdrm_get_stats(radeon_kms_layer_device(), &ls);
        int sr = radeon_kms_owner_stop();
        if (sr || radeon_kms_layer_device())
            fprintf(stderr, "  lost teardown: stop %d reason %s layer %p dma %u bm %d layer q %u bugs %u hangs %u last %s\n",
                    sr, radeon_kms_owner_reason(), (void *)radeon_kms_layer_device(), dma_live(), m.config[4] & 4,
                    ls.quarantined, ls.bugs, ls.hangs, ls.last_bug);
        CHECK(sr == 0 && !radeon_kms_layer_device() && dma_live() == 0 && !(m.config[4] & 4));
    }
    CHECK(m.freed_live == 0 && firmware_restores == before_restore + 1);
    for (unsigned i = 0; i < 8; i++) CHECK(m.reg[(0x10 + 4*i)/4] == (0xb1050000u | i));
    m.cp_hung = 0;
    /* (b) an upstream BUG with the mapping still radeon2d's: the CP is
     * stopped through it (upstream r100_cp_disable, CP_CSQ_CNTL read back)
     * before the module frees anything. */
    owner_board(0x4a49, RK_BUS_AGP); o = owner_host(0x4a49);
    CHECK(radeon_kms_owner_prepare(&o) == 0 && radeon_kms_owner_load() == 0 && radeon_kms_owner_enter() == 0 &&
          CSQ_RUNNING());
    void ciuki_radeon_kms_fault(const char *what, const char *file, int line_no);
    ciuki_radeon_kms_fault("bug", "r100.c", 1);
    CHECK(radeon_kms_owner_state() == RADEON_KMS_LOST);
    CHECK(linuxdrm_owner_lost(radeon_kms_layer_device()));
    CHECK(radeon_kms_owner_leave() == -5 && r2d.open == 0);
    CHECK(radeon_kms_owner_stop() == 0 && !CSQ_RUNNING() && dma_live() == 0 && m.freed_live == 0 &&
          !(m.config[4] & 4) && !radeon_kms_layer_device());
    /* (c) neither the mapping nor the configuration space answers: nothing
     * is freed (the device may still address it), stop answers -5. */
    owner_board(0x4150, RK_BUS_AGP); o = owner_host(0x4150);
    CHECK(radeon_kms_owner_prepare(&o) == 0 && radeon_kms_owner_load() == 0 && radeon_kms_owner_enter() == 0);
    unsigned live = dma_live();
    r2d.valid = 0;
    config_fail = 1;
    CHECK(radeon_kms_owner_leave() == -5 && radeon_kms_owner_state() == RADEON_KMS_LOST);
    CHECK(radeon_kms_owner_stop() == -5 && radeon_kms_layer_device() && dma_live() == live && m.freed_live == 0 &&
          !strcmp(radeon_kms_owner_reason(), "cp_stop_unproved"));
    config_fail = 0;
    radeon_kms_owner_reset_for_test();   /* the test's own cleanup (frees with the CP enabled) */
    m.freed_live = 0;
    CHECK(radeon_kms_bind(&platform) == 0);
    printf("owner round 5: no heap refused, agpmode 4 admitted (round 7); the CP stopped (r100_cp_disable) for every handover and "
           "restarted (r100_cp_init) per session, radeon2d's real CP refusal never hit, a CS outside a session is "
           "one balanced presenter section, a refused section refuses the CS; a drain lockup reset (D7); the mapping "
           "revoked inside the handler ends the upstream loop and the line is never dispatched again; LOST teardown "
           "stops the CP or bus mastering before freeing, else retains everything PASS\n");
}

/* Finding 5: a PRESENT whose writer hangs runs the D7 reset when its wait
 * (radeon.lockup_timeout, here the 5 s default, plus 1 s) expires, instead
 * of expiring with acceleration admitted and nothing recovered. */
static void test_present_lockup(void)
{
    struct radeon_kms_file *f = NULL;
    struct radeon_kms_status st;
    unsigned h = 0;
    CHECK(load(0x4e48, RK_BUS_AGP, 0) == 0 && radeon_kms_open(CLIENT_A, &f) == 0);
    CHECK(rk_gem_create(f, 8192, GEM_DOMAIN_GTT, 0, &h) == 0);
    struct rk_reloc rel[] = {{h, 0, GEM_DOMAIN_GTT, 0}};
    uint32_t ib[] = {PACKET0(RB3D_COLOROFFSET0, 0), 0, PACKET3(NOP, 0), 0};
    m.cp_hung = 1;
    unsigned long long t0 = m.clock_us;
    CHECK(rk_cs(f, ib, 4, rel, 1) == 0);
    int r = rk_present(f, h, 0, 256, 64, 32, 4);
    radeon_kms_status(&st);
    if (r != -11 || m.soft_resets != 1)
        fprintf(stderr, "  present lockup: r %d soft resets %u resets %u q %d after %llu ms\n", r, m.soft_resets,
                st.resets, st.quarantined, (m.clock_us - t0) / 1000);
    CHECK(r == -11 && m.soft_resets == 1 && st.resets == 1 && !st.quarantined && st.accel_working && !m.cp_hung);
    CHECK(rk_present(f, h, 0, 256, 64, 32, 4) == 0);   /* the restored ring completed the write */
    radeon_kms_close(f);
    unload_and_check();
    printf("present lockup (D7): a hung writer is reset by upstream radeon_gpu_reset inside the PRESENT wait "
           "(%llu ms of model time), the next PRESENT shows the frame PASS\n", (m.clock_us - t0) / 1000);
}

/* Round 5, directive item 2: radeon2d's render3d backend for R300+
 * (radeon2d/kms_owner.c) registered with the layer's adapter
 * (linuxdrm_ciuki_register, adapter.h) drives the real handover owner and
 * module on the model: QUERY layouts, the first OPEN's reserve loads the
 * module in radeon2d's presenter section, a CS is one balanced session, the
 * module's PRESENT reaches the scanout through the backend (D18), the last
 * CLOSE unloads; a lost mapping quarantines radeon2d's engine and the
 * service and keeps 3D off for the boot. */
static int b_idle(void *c) { (void)c; return m.reg[CP_CSQ_CNTL / 4] ? -5 : 0; }
static unsigned long long b_now(void *c) { (void)c; return m.clock_us; }
static void test_backend(void)
{
    static uint8_t scanout[64 * 4 * 32];
    static uint32_t img[64 * 32];
    struct rkb_env env = {
        .ctx = NULL, .verbose = verbose, .device = 0x4150, .irq = 11, .generation = 7, .width = 64, .height = 32,
        .pitch = 256, .bpp = 32, .scanout = scanout, .aperture_base = APER_BASE, .aperture_bytes = VRAM_BYTES,
        .register_base = REG_BASE, .heap_first = 4ull << 20, .heap_end = 12ull << 20, .aperture_window = m.vram,
        .register_window = register_window, .register_bytes = REG_BYTES, .read = o_read, .write = o_write,
        .idle = b_idle, .config = p_config, .rom = p_rom, .rom_release = p_rom_release, .write8 = o_write8,
        .now_us = b_now,
        .copy_from_user = p_from_user, .copy_to_user = p_to_user, .services = &services};
    struct rkb_info info;
    struct rkb_counts c;
    struct rkb_stats bs;
    struct radeon_kms_file *f = NULL;
    unsigned h = 0;
    unsigned long long off = 0;
    CHECK(radeon_kms_unbind() == 0);
    owner_board(0x4150, RK_BUS_AGP);
    /* an ID outside the frozen list is not this backend's */
    env.device = 0x7140;
    rkb_configure(&env);
    CHECK(!rkb_selected());
    env.device = 0x4150;
    rkb_configure(&env);
    CHECK(rkb_selected() && rkb_drm_is_adapter());
    struct rkb_stats b0;   /* round 6: the backend's counters run for the process (test_backend_vram ran first) */
    rkb_stats(&b0);
    /* attach: registered with the adapter, nothing bound; round 7: the
     * present_bo hook is the CPU fallback */
    CHECK(rkb_attach() == 0 && rkb_registered() && !rkb_registered_device() && rkb_present_hook());
    CHECK(rkb_layout(1, 64, 32, 32, 24, &info) == 0 && info.driver == 11 && info.chipset == 0x4150 &&
          info.width == 64 && info.color_bits == 32 && info.depth_bits == 24);
    CHECK(rkb_layout(1, 64, 32, 16, 16, NULL) == -95 && rkb_layout(1, 0, 32, 32, 24, NULL) == -22 &&
          rkb_layout(1, 128, 32, 32, 24, NULL) == -22);
    /* a refused presenter section is transient */
    env.refuse_section = 1;
    CHECK(rkb_reserve() == -13 && rkb_selected() && radeon_kms_owner_state() == RADEON_KMS_PREPARED);
    env.refuse_section = 0;
    /* the first OPEN's reserve: the module loaded in one balanced section,
     * the CP stopped for radeon2d, the adapter bound to the module */
    CHECK(rkb_reserve() == 0 && radeon_kms_owner_state() == RADEON_KMS_LOADED && !CSQ_RUNNING());
    rkb_counts(&c);
    CHECK(rkb_registered_device() && rkb_registered_device() == (void *)radeon_kms_layer_device() &&
          c.kernel_inits >= 1 && c.section_open == 0 && c.nested == 0 && c.engine_quarantines == 0);
    CHECK(rkb_reserve() == -16);
    /* a client: a CS is one session, the PRESENT lands in radeon2d's scanout */
    for (unsigned y = 0; y < 32; y++) for (unsigned x = 0; x < 64; x++) img[y * 64 + x] = 0x00200000u | y << 8 | x;
    memset(scanout, 0, sizeof(scanout));
    CHECK(radeon_kms_open(CLIENT_A, &f) == 0 && rk_gem_create(f, 8192, GEM_DOMAIN_GTT, 0, &h) == 0 &&
          rk_gem_mmap(f, h, &off) == 0 && map_copy(f, off, 8192, 0, img, 0, sizeof(img)) == 0);
    struct rk_reloc rel[] = {{h, 0, GEM_DOMAIN_GTT, 0}};
    uint32_t ib[] = {PACKET0(RB3D_COLOROFFSET0, 0), 0, PACKET3(NOP, 0), 0};
    /* Round 7 (D19 replaced): the CS returns with the CP still running the
     * queued work and the claim parked (presenter free, radeon2d's 2D held
     * off by the claim); the next CS resumes it without a CP restart. */
    struct rkb_counts c0;
    rkb_counts(&c0);
    unsigned me0 = m.me_words;
    CHECK(rk_cs(f, ib, 4, rel, 1) == 0 && CSQ_RUNNING() && radeon_kms_owner_retained() == 2);
    rkb_counts(&c);
    CHECK(c.parks == c0.parks + 1 && c.parked == 1 && c.section_open == 0 && c.park_screen_clear == c0.park_screen_clear + 1);
    unsigned me1 = m.me_words;   /* the one CP start of the request (microcode loaded) */
    CHECK(me1 > me0);
    CHECK(rk_cs(f, ib, 4, rel, 1) == 0 && rk_cs(f, ib, 4, rel, 1) == 0 && CSQ_RUNNING() && m.me_words == me1);
    rkb_counts(&c);
    CHECK(c.resumes == c0.resumes + 2 && c.parks == c0.parks + 3 && c.parked == 1 && c.section_open == 0);
    /* the display worker's poll: nothing before the hold (20 ms) */
    CHECK(rkb_poll() == 0 && radeon_kms_owner_retained() == 2);
    m.clock_us += RADEON_KMS_HOLD_US;
    CHECK(rkb_poll() == 0 && radeon_kms_owner_retained() == 0 && !CSQ_RUNNING() && saved_2d_intact());
    rkb_counts(&c);
    CHECK(c.parked == 0 && c.section_open == 0 && c.nested == 0);
    /* a pending mode change: the request ends with the claim released, not parked */
    env.change_pending = 1;
    CHECK(rk_cs(f, ib, 4, rel, 1) == 0 && radeon_kms_owner_retained() == 0 && !CSQ_RUNNING() && saved_2d_intact());
    rkb_counts(&c);
    CHECK(c.parked == 0 && c.section_open == 0);
    env.change_pending = 0;
    /* parked, then a mode change arrives: the poll releases at once */
    CHECK(rk_cs(f, ib, 4, rel, 1) == 0 && radeon_kms_owner_retained() == 2);
    env.change_pending = 1;
    CHECK(rkb_poll() == 0 && radeon_kms_owner_retained() == 0 && !CSQ_RUNNING());
    env.change_pending = 0;
    /* a claim fbdev no longer holds parked (resume refused): entered afresh */
    CHECK(rk_cs(f, ib, 4, rel, 1) == 0 && radeon_kms_owner_retained() == 2);
    env.refuse_resume = 1;
    CHECK(rk_cs(f, ib, 4, rel, 1) == 0 && radeon_kms_owner_retained() == 2);
    env.refuse_resume = 0;
    rkb_counts(&c);
    CHECK(c.parked >= 1);   /* the glue's count of the refused resume's park stays: fbdev dropped it */
    /* The CPU fallback of PRESENT (present_bo): the retained CP released
     * first (radeon2d's idle proof refuses a running CP), then the rows */
    CHECK(rkb_present_bo(radeon_kms_file_layer(f), h, 0, 256, 64, 32, 4) == 0 && !memcmp(scanout, img, sizeof(img)));
    CHECK(radeon_kms_owner_retained() == 0 && !CSQ_RUNNING() && r2d.quarantines == 0);
    CHECK(rkb_present_bo(radeon_kms_file_layer(f), h, 0, 256, 64, 32, 3) == -22);   /* the adapter's shape check */
    /* a type-'C' request that reaches the module: -ENOTTY (the adapter's) */
    {
        uint32_t a[6] = {h, 0, 256, 64, 32, 4};
        CHECK(rk_raw(f, CG_PRESENT_CMD, a) == -25);
    }
    rkb_counts(&c);
    rkb_stats(&bs);
    CHECK(bs.presents == b0.presents + 1 && bs.loads == b0.loads + 1 && bs.loaded);
    /* a frame wider than the mode is clipped to it */
    {
        unsigned hw = 0;
        static uint32_t wide[128 * 8];
        for (unsigned i = 0; i < 128 * 8; i++) wide[i] = 0x00300000u | i;
        CHECK(rk_gem_create(f, 8192, GEM_DOMAIN_GTT, 0, &hw) == 0 && rk_gem_mmap(f, hw, &off) == 0 &&
              map_copy(f, off, 8192, 0, wide, 0, sizeof(wide)) == 0);
        CHECK(rkb_present_bo(radeon_kms_file_layer(f), hw, 0, 512, 128, 8, 4) == 0);
        int clipped = 1;
        for (unsigned y = 0; y < 8; y++) clipped &= !memcmp(scanout + y * 256, wide + y * 128, 256);
        CHECK(clipped && !memcmp(scanout + 8 * 256, img + 8 * 64, 256));
    }
    /* fx-gpuhist round 24 (lead decision 4): a window drawable's client.
     * Its OPEN of the whole mode's size gets no scanout name (its frame
     * reaches the screen only through the window's boxes); its PRESENT_WINDOW
     * (adapter.h present_window_bo) copies the recorded object box by box with
     * the CPU fallback (the retained CP released, the writers' wait,
     * h_present at the box). Scaled to this 64x32 scanout: the client's 32x24
     * plane (the object's rows from (8,4)) is a window at 16,4, lower right
     * part covered: box 1 (16,4)-(40,28), box 2 (40,4)-(48,16); every scanout
     * pixel compared. */
    {
        struct rkb_info wi;
        CHECK(rkb_window_layout(64, 32, &wi) == 0 && wi.front == 0 && wi.width == 64);
        memset(scanout, 0, sizeof(scanout));
        static const unsigned boxes[2][6] = {{0, 0, 16, 4, 24, 24}, {24, 0, 40, 4, 8, 12}};
        unsigned w0 = rkb_window_presents();
        CHECK(rk_cs(f, ib, 4, rel, 1) == 0 && radeon_kms_owner_retained() == 2);   /* a parked claim to release */
        CHECK(rkb_present_window(radeon_kms_file_layer(f), h, 4 * 256 + 8 * 4, 256, 32, 24, 4, boxes, 2) == 0);
        CHECK(radeon_kms_owner_retained() == 0 && !CSQ_RUNNING() && rkb_window_presents() == w0 + 1);
        unsigned bad = 0;
        for (unsigned y = 0; y < 32; y++)
            for (unsigned x = 0; x < 64; x++) {
                int in = (x >= 16 && x < 40 && y >= 4 && y < 28) || (x >= 40 && x < 48 && y >= 4 && y < 16);
                uint32_t want = in ? img[(y - 4 + 4) * 64 + (x - 16 + 8)] : 0, got;
                memcpy(&got, scanout + y * 256 + x * 4, 4);
                bad += got != want;
            }
        CHECK(!bad);
        /* Refused before any copy: a rectangle beyond the client's plane,
         * another depth; no box is the idle proof alone. */
        static const unsigned beyond[1][6] = {{9, 0, 16, 4, 24, 24}};   /* 9 + 24 > 32 */
        memset(scanout, 0, sizeof(scanout));
        CHECK(rkb_present_window(radeon_kms_file_layer(f), h, 4 * 256 + 8 * 4, 256, 32, 24, 4, beyond, 1) == -22);
        CHECK(rkb_present_window(radeon_kms_file_layer(f), h, 0, 256, 32, 24, 2, boxes, 2) == -13);
        CHECK(rkb_present_window(radeon_kms_file_layer(f), h, 4 * 256 + 8 * 4, 256, 32, 24, 4, boxes, 0) == 0);
        unsigned zero = 0;
        for (unsigned i = 0; i < sizeof(scanout); i++) zero += scanout[i] != 0;
        CHECK(!zero && rkb_window_presents() == w0 + 1);
        /* fx-gpuhist round 25 (lead decision 2): the adapter holds the
         * frame's object, not the handle: a copy of `img` in a new object,
         * held, its handle closed (GEM_CLOSE), still copied box by box from
         * the held object; the put frees it. */
        {
            unsigned hc = 0;
            unsigned long long offc = 0;
            void *frame = NULL;
            CHECK(rk_gem_create(f, 64 * 1024, GEM_DOMAIN_GTT, 0, &hc) == 0 && rk_gem_mmap(f, hc, &offc) == 0 &&
                  map_copy(f, offc, 64 * 1024, 0, img, 0, 64 * 32 * 4) == 0);
            unsigned holds0 = rkb_holds();
            CHECK(rkb_hold(radeon_kms_file_layer(f), 0x7777, &frame) == -2 && !frame);   /* ENOENT */
            CHECK(rkb_hold(radeon_kms_file_layer(f), hc, &frame) == 0 && frame && rkb_holds() == holds0 + 1);
            CHECK(rk_gem_close(f, hc) == 0);
            CHECK(rkb_present_window_frame(radeon_kms_file_layer(f), frame, hc, 4 * 256 + 8 * 4, 256, 32, 24, 4,
                                           boxes, 2) == 0 && rkb_window_presents() == w0 + 2);
            bad = 0;
            for (unsigned y = 0; y < 32; y++)
                for (unsigned x = 0; x < 64; x++) {
                    int in = (x >= 16 && x < 40 && y >= 4 && y < 28) || (x >= 40 && x < 48 && y >= 4 && y < 16);
                    uint32_t want = in ? img[(y - 4 + 4) * 64 + (x - 16 + 8)] : 0, got;
                    memcpy(&got, scanout + y * 256 + x * 4, 4);
                    bad += got != want;
                }
            CHECK(!bad);
            CHECK(rkb_present_window_frame(radeon_kms_file_layer(f), NULL, hc, 0, 256, 32, 24, 4, boxes, 2) == -22);
            rkb_put(radeon_kms_file_layer(f), frame);
            CHECK(rkb_holds() == holds0);
            memset(scanout, 0, sizeof(scanout));
            printf("backend window present (fx-gpuhist round 25): the held frame's handle closed, the object still "
                   "copied box by box (every pixel compared); an unknown handle ENOENT, no frame EINVAL; the put "
                   "releases it PASS\n");
        }
        /* fx-gpuhist round 26 (lead decision 2): the 5:6:5 frame on a 5:5:5 desktop (16 bpp, pitch 128) converted inside the
         * copy: the module's admission and bounded writers' wait first (the parked claim released, the CP drained), then the
         * frame's kernel view read once and the scanout written once with drm_convert_copy (the platform's row copy, one
         * radeon2d present per rectangle, did not run: the presents counter of the plain copy stays); every pixel of the two
         * boxes is drm_pixel_0565_to_1555 of the object's, the rest keeps the old bytes; the reverse mode and an equal layout
         * are refused; the plain 32 bpp present is unchanged (above). */
        {
            unsigned hc = 0;
            unsigned long long offc = 0;
            void *frame16 = NULL;
            static uint8_t pix[64 * 1024];
            for (unsigned i = 0; i < sizeof(pix); i++) pix[i] = (uint8_t)(i * 37u + (i >> 7) + 11u);
            CHECK(rk_gem_create(f, 64 * 1024, GEM_DOMAIN_GTT, 0, &hc) == 0 && rk_gem_mmap(f, hc, &offc) == 0 &&
                  map_copy(f, offc, 64 * 1024, 0, pix, 0, sizeof(pix)) == 0);
            CHECK(rkb_hold(radeon_kms_file_layer(f), hc, &frame16) == 0 && frame16);
            struct radeon_kms_present_stats ps0, ps1;
            radeon_kms_present_stats(&ps0);
            rkb_set_format(16, 128, 5);
            CHECK(rkb_frame_mode() == 1u);   /* DRM_CONVERT_0565_TO_1555 */
            for (unsigned i = 0; i < sizeof(scanout); i++) scanout[i] = 0x5a;
            unsigned char keep[sizeof(scanout)];
            memcpy(keep, scanout, sizeof(keep));
            const unsigned off16 = 4 * 256 + 8 * 4;
            CHECK(rk_cs(f, ib, 4, rel, 1) == 0 && radeon_kms_owner_retained() == 2);   /* a parked claim and a CP to drain */
            w0 = rkb_window_presents();
            CHECK(rkb_present_window_convert(radeon_kms_file_layer(f), frame16, hc, off16, 256, 32, 24, 2, boxes, 2, 1u) == 0);
            CHECK(radeon_kms_owner_retained() == 0 && !CSQ_RUNNING() && rkb_window_presents() == w0 + 1);
            radeon_kms_present_stats(&ps1);
            CHECK(ps1.cpu == ps0.cpu);   /* the platform's row copy (h_present) never ran: no plain CPU present counted */
            CHECK(ps1.prepared == ps0.prepared + 1);   /* the writers' wait passed once, before the CPU read */
            bad = 0;
            for (unsigned y = 0; y < 32; y++)
                for (unsigned x = 0; x < 64; x++) {
                    int in1 = x >= 16 && x < 40 && y >= 4 && y < 28, in2 = x >= 40 && x < 48 && y >= 4 && y < 16;
                    uint16_t got, want, src;
                    memcpy(&got, scanout + y * 128 + x * 2, 2);
                    memcpy(&want, keep + y * 128 + x * 2, 2);
                    if (in1 || in2) {
                        unsigned sx = in1 ? x - 16 : x - 40 + 24, sy = in1 ? y - 4 : y - 4;
                        memcpy(&src, pix + off16 + sy * 256 + sx * 2, 2);
                        want = (uint16_t)rkb_pixel_0565_to_1555(src);
                    }
                    bad += got != want;
                }
            CHECK(!bad);
            /* the mode must be the screen's; an unknown frame, a rectangle beyond the plane, a tiled or scanout object are
             * refused before anything is written */
            memcpy(scanout, keep, sizeof(keep));
            CHECK(rkb_present_window_convert(radeon_kms_file_layer(f), frame16, hc, off16, 256, 32, 24, 2, boxes, 2, 2u) == -22);
            CHECK(rkb_present_window_convert(radeon_kms_file_layer(f), NULL, hc, off16, 256, 32, 24, 2, boxes, 2, 1u) == -22);
            CHECK(rkb_present_window_convert(radeon_kms_file_layer(f), frame16, hc, off16, 256, 32, 24, 2, beyond, 1, 1u) == -22);
            CHECK(rkb_present_window_convert(radeon_kms_file_layer(f), frame16, hc, 64 * 1024, 256, 32, 24, 2, boxes, 2, 1u) == -22);
            radeon_kms_present_stats(&ps1);
            CHECK(!memcmp(scanout, keep, sizeof(keep)) && ps1.prepared == ps0.prepared + 2);   /* only the rectangle beyond the plane passed the wait (the helper then refused it) */
            /* a lease's PRESENT (present_bo, the object by its handle) converts too, from the origin of the screen */
            rkb_set_format(16, 128, 5);
            memcpy(scanout, keep, sizeof(keep));
            CHECK(rkb_present_bo(radeon_kms_file_layer(f), hc, off16, 256, 32, 24, 2) == 0);
            bad = 0;
            for (unsigned y = 0; y < 32; y++)
                for (unsigned x = 0; x < 64; x++) {
                    uint16_t got, want, src;
                    memcpy(&got, scanout + y * 128 + x * 2, 2);
                    memcpy(&want, keep + y * 128 + x * 2, 2);
                    if (x < 32 && y < 24) {
                        memcpy(&src, pix + off16 + y * 256 + x * 2, 2);
                        want = (uint16_t)rkb_pixel_0565_to_1555(src);
                    }
                    bad += got != want;
                }
            CHECK(!bad);
            /* the equal layout (5:6:5 screen, 16 bpp) has no converted copy: the plain present stays the engine's */
            rkb_set_format(16, 128, 6);
            CHECK(rkb_frame_mode() == 0 && rkb_present_window_convert(radeon_kms_file_layer(f), frame16, hc, off16, 256, 32, 24, 2,
                                                                      boxes, 2, 1u) == -22);
            rkb_put(radeon_kms_file_layer(f), frame16);
            CHECK(rk_gem_close(f, hc) == 0);
            rkb_set_format(32, 256, 8);
            memset(scanout, 0, sizeof(scanout));
            printf("backend window present (fx-gpuhist round 26): a 5:6:5 frame converted into the boxes of a 5:5:5 scanout "
                   "after the module's admission and writers' wait (the parked claim released, the CP drained), every pixel "
                   "compared, the platform's row copy not run; a wrong mode, no frame, a rectangle or offset beyond the "
                   "object refused before any write PASS\n");
        }
        printf("backend window present (fx-gpuhist round 24): a window's whole-mode OPEN gets no scanout name; "
               "PRESENT_WINDOW of the recorded object into two boxes of a window at 16,4 on the 64x32 scanout, the "
               "parked CP released first, every pixel compared; a rectangle beyond the plane and another depth refused "
               "before any copy, no box the idle proof PASS\n");
    }
    /* Round 7 (design 15.5, D18 replaced): the GPU present. A whole-mode
     * OPEN's layout names the scanout object; Mesa r300's present stream
     * (sdk/gallium/r300.c, recorded by gallium_r300_test.c: the triangle,
     * then util_blitter's copy into the object it opened by that name) is
     * accepted by r300_cs_parse with the scanout relocated (VRAM write),
     * run by the CP, and its request ends only once the scanout write
     * completed (the CP model runs asynchronously here), so the parked
     * claim has nothing pending for the scanout. QUERY, a smaller client or
     * a closed module get no name. */
    {
        struct rkb_info li;
        CHECK(rkb_layout(1, 64, 32, 32, 24, &li) == 0 && li.front == 0);              /* QUERY */
        CHECK(rkb_layout(0, 32, 32, 32, 24, &li) == 0 && li.front == 0);              /* not the whole mode */
        CHECK(rkb_layout(0, 64, 32, 32, 24, &li) == 0 && li.front && li.color_pitch == 256);
        struct radeon_kms_file *g = NULL;
        struct replay_bo bos[16];
        unsigned nbos = 0, n = 0, mem = 0;
        unsigned long long gpu = 0;
        int pinned = 0;
        struct radeon_kms_present_stats ps0, ps1;
        radeon_kms_present_stats(&ps0);
        CHECK(radeon_kms_open_primary(CLIENT_B, &g) == 0);
        replay_scanout_name = li.front;
        cp_async = 1;
        unsigned ib0 = m.ib_runs;
        rkb_counts(&c0);
        int r = replay_file("tests/host/radeon_kms_r300_present_gpu.cs", g, bos, &nbos, 0, &n);
        replay_scanout_name = 0;
        if (r) fprintf(stderr, "  gpu present stream: %d after %u CS (%s)\n", r, n, m.last_fault);
        radeon_kms_present_stats(&ps1);
        unsigned scanout_handle = 0;
        for (unsigned i = 0; i < nbos; i++) if (bos[i].old == 6) scanout_handle = bos[i].handle;
        CHECK(r == 0 && n == 2 && scanout_handle);
        CHECK(rk_bo_where(g, scanout_handle, &mem, &gpu, &pinned) == 0 && mem == TTM_PL_VRAM && pinned &&
              gpu == APER_BASE);
        CHECK(ps1.gpu == ps0.gpu && ps1.gpu_waits == ps0.gpu_waits && ps1.cpu == ps0.cpu);
        CHECK(radeon_kms_owner_retained() == 2 && m.cp_pending);
        rkb_counts(&c);
        CHECK(c.park_screen_blocked > c0.park_screen_blocked && !c.screen_clear && !c.section_open);
        /* No completion wait, command progress or time step in the snapshot. */
        unsigned runs = m.ib_runs, clock = m.clock_us;
        CHECK(!radeon_kms_scanout_clear() && m.ib_runs == runs && m.clock_us == clock && m.cp_pending);
        p_step(NULL);
        CHECK(!m.cp_pending && m.ib_runs == ib0 + 2 && radeon_kms_scanout_clear() &&
              m.reg[RB3D_COLOROFFSET0 / 4] == (uint32_t)gpu);
        radeon_kms_present_stats(&ps1);
        CHECK(ps1.gpu == ps0.gpu + 1 && ps1.gpu_waits == ps0.gpu_waits);
        /* A snapshot becoming clear does not publish a CPU grant on its
         * own. Only another park under the presenter can do that. */
        rkb_counts(&c);
        CHECK(!c.screen_clear);
        CHECK(radeon_kms_owner_enter() == 0 && radeon_kms_owner_leave() == 0);
        rkb_counts(&c);
        CHECK(c.screen_clear && c.parked && !c.section_open);
        /* CPU writes must exclude scanout READ fences as well. A NOP CS
         * with a read-only relocation installs the upstream shared fence. */
        struct rk_reloc read_scanout[] = {{scanout_handle, GEM_DOMAIN_VRAM, 0, 0}};
        uint32_t nop[] = {PACKET3(NOP, 0), 0};
        CHECK(rk_cs(g, nop, 2, read_scanout, 1) == 0 && m.cp_pending && !radeon_kms_scanout_clear());
        rkb_counts(&c);
        CHECK(!c.screen_clear && c.parked && !c.section_open);
        /* Mode handback drains the outstanding read, stops the CP and
         * restores native 2D before the claim can be released. */
        env.change_pending = 1;
        CHECK(rkb_poll() == 0 && !m.cp_pending && !CSQ_RUNNING() && !radeon_kms_owner_retained() && saved_2d_intact());
        env.change_pending = 0;
        cp_async = 0;
        /* the scanout object cannot be mapped (pinned VRAM, D3) nor be a CPU PRESENT source */
        unsigned long long so = 0;
        struct radeon_kms_mapping sm;
        CHECK(rk_gem_mmap(g, scanout_handle, &so) == 0 && radeon_kms_map(g, so, 8192, pfns, 4096, &sm) != 0);
        CHECK(rkb_present_bo(radeon_kms_file_layer(g), scanout_handle, 0, 256, 64, 32, 4) == -22);
        /* a second primary client is not authenticated: GEM_OPEN refused */
        {
            struct radeon_kms_file *g2 = NULL;
            unsigned h2 = 0;
            unsigned long long sz = 0;
            CHECK(radeon_kms_open_primary(CLIENT_A, &g2) == 0 && rk_gem_open(g2, li.front, &h2, &sz) == -13);
            radeon_kms_close(g2);
        }
        radeon_kms_close(g);
        /* the last handle closed drops the name (drm_gem_object_handle_free);
         * the next whole-mode layout names the object again */
        CHECK(rkb_layout(0, 64, 32, 32, 24, &li) == 0 && li.front);
        rkb_stats(&bs);
        CHECK(bs.scanout_offers >= 2);
    }
    radeon_kms_close(f);
    /* the last CLOSE: unloaded (a retained CP released first), radeon2d's
     * context and bus mastering back */
    rkb_unreserve();
    rkb_stats(&bs);
    CHECK(!bs.loaded && bs.unloads == b0.unloads + 1 && !rkb_registered_device() && !radeon_kms_layer_device() &&
          radeon_kms_owner_state() == RADEON_KMS_PREPARED && saved_2d_intact() && !(m.config[4] & 4) &&
          dma_live() == 0);
    CHECK(rkb_stop() == 0 && !rkb_registered() && radeon_kms_owner_state() == RADEON_KMS_IDLE);
    rkb_forget();
    /* lost: radeon2d revokes its mapping while a client is open */
    owner_board(0x4150, RK_BUS_AGP);
    rkb_configure(&env);
    CHECK(rkb_attach() == 0 && rkb_reserve() == 0 && radeon_kms_open(CLIENT_A, &f) == 0 &&
          rk_gem_create(f, 4096, GEM_DOMAIN_GTT, 0, &h) == 0);
    rel[0].handle = h;
    rkb_engine_invalidate();
    CHECK(rk_cs(f, ib, 4, rel, 1) != 0 && radeon_kms_owner_state() == RADEON_KMS_LOST &&
          !radeon_kms_scanout_clear());
    rkb_stats(&bs);
    CHECK(bs.lost && rkb_service_lost() && rkb_engine_quarantined() && !rkb_selected());
    radeon_kms_close(f);
    rkb_unreserve();
    rkb_stats(&bs);
    CHECK(!bs.loaded && !radeon_kms_layer_device() && !(m.config[4] & 4) && dma_live() == 0 && m.freed_live == 0);
    CHECK(rkb_stop() == 0);
    rkb_configure(&env);
    CHECK(!rkb_selected());   /* 3D stays off for the boot */
    radeon_kms_owner_reset_for_test();
    CHECK(radeon_kms_bind(&platform) == 0);
    printf("backend (radeon2d kms_owner.c via linuxdrm_ciuki_register): ID gate, QUERY layouts and refusals, a refused "
           "section is transient, reserve loads the module in one balanced section with the CP stopped; round 7: CS "
           "pipelined (the claim parked with the CP running, resumed by the next CS without a CP restart, released by "
           "the poll after %llu us or at once for a mode change, re-entered when fbdev dropped it), the CPU PRESENT "
           "fallback through present_bo releases the CP first (clipped), the GPU present: the whole-mode layout names "
           "the scanout object, Mesa r300's blit stream is queued without waiting; scanout readers/writers block "
           "CPU borrowing until a fresh clear park, and mode handback drains before native 2D resumes; "
           "unreserve unloads; a lost mapping quarantines the engine and the service, unloads safely and keeps 3D off "
           "PASS\n", (unsigned long long)RADEON_KMS_HOLD_US);
}

/* Round 6, directive item 1: radeon2d's VRAM for the module through the
 * backend (kms_owner.c vram_hold/vram_release over kms_vram.c, the kernel
 * ops faked by the glue): the heap planned at the first OPEN against the
 * live claims, the module loaded on it with its BAR0 length the window's,
 * every VRAM object inside it, MC_FB_LOCATION never moved; unloaded: the
 * heap unmapped, then released; refused claims leave nothing held. And
 * the MC top check of the handover owner's prepare. */
/* radeon2d's idle proof as engine.c has it: a running CP or a moved
 * MC_FB_LOCATION fails it. */
static int o_idle_backend(void *c)
{
    (void)c;
    return m.reg[CP_CSQ_CNTL / 4] || m.reg[MC_FB_LOCATION / 4] != r2d.memory_location ? -5 : 0;
}
/* Round 7: the kernel side of radeon2d's on-demand aperture mappings over
 * the model: a mapping places the model VRAM's pages at an address the
 * host picks (shared aliases of the memory object, phys - APER_BASE), the
 * unmap removes them (a stray access faults, as the kernel's unmapped pages
 * do). Round 8 (lead decision D24): that is the kernel's freeable ioremap
 * (core/vmm.c vmm_ioremap through kms_host.c), no reserved io window. */
static int vram_fd = -1;
static struct { unsigned maps, revokes, uncached, wc; size_t live; } vio;
static void *vram_io_map(unsigned phys, unsigned bytes, int uncached, int *wc)
{
    uint64_t first = (phys & ~4095u) - APER_BASE, span = ((phys & 4095u) + (uint64_t)bytes + 4095u) & ~4095ull;
    if (phys < APER_BASE || first + span > VRAM_BYTES) return NULL;
    void *v = mmap(NULL, span, PROT_READ | PROT_WRITE, MAP_SHARED, vram_fd, (off_t)first);
    if (v == MAP_FAILED) return NULL;
    vio.maps++;
    vio.live += span;
    if (uncached) vio.uncached++;
    else vio.wc++;
    *wc = !uncached;
    return (char *)v + (phys & 4095u);
}
static void vram_io_unmap(void *mapped, unsigned bytes)
{
    uintptr_t at = (uintptr_t)mapped & ~(uintptr_t)4095u;
    size_t span = (((uintptr_t)mapped & 4095u) + bytes + 4095u) & ~(size_t)4095u;
    CHECK(munmap((void *)at, span) == 0);
    vio.revokes++;
    vio.live -= span;
}

static void test_backend_vram(void)
{
    static uint8_t scanout[64 * 4 * 32];
    /* Round 7: RV380 PCIe, so the PCIE GART table (VRAM, kmapped by
     * radeon_gart_table_vram_pin) goes through the on-demand mappings. */
    struct rkb_env env = {
        .ctx = NULL, .verbose = verbose, .device = 0x5b60, .irq = 11, .generation = 7, .width = 64, .height = 32,
        .pitch = 256, .bpp = 32, .scanout = scanout, .aperture_base = APER_BASE, .aperture_bytes = 0,
        .register_base = REG_BASE, .aperture_window = NULL, .register_window = register_window,
        .register_bytes = REG_BYTES, .read = o_read, .write = o_write, .idle = o_idle_backend, .config = p_config,
        .rom = p_rom, .rom_release = p_rom_release, .write8 = o_write8, .copy_from_user = p_from_user,
        .copy_to_user = p_to_user, .services = &services, .vram_hold = 1, .vram_bytes = VRAM_BYTES,
        .scanout_bytes = 8192, .cursor_offset = VRAM_BYTES - 4096, .busy_count = 2,
        .busy_first = {0, VRAM_BYTES - 4096}, .busy_end = {8192, VRAM_BYTES},
        .io_map = vram_io_map, .io_unmap = vram_io_unmap};
    struct rkb_vram v;
    struct rkb_stats bs;
    struct radeon_kms_file *f = NULL;
    struct radeon_kms_params dp;
    struct rk_status s;
    radeon_kms_default_params(&dp);
    CHECK(dp.gartsize_mib == (int)RADEON_KMS_VRAM_GART_MIB);   /* the PCIE GART table the plan counts (D6) */
    CHECK(radeon_kms_unbind() == 0);
    memset(&vio, 0, sizeof(vio));
    owner_board(0x5b60, RK_BUS_PCIE);
    rkb_configure(&env);
    CHECK(rkb_selected() && rkb_attach() == 0);
    /* a refused claim: nothing held, nothing touched, the next OPEN retries */
    env.fail_claim = 1;
    CHECK(rkb_reserve() == -22 && radeon_kms_owner_state() == RADEON_KMS_IDLE && m.me_words == 0);
    rkb_vram(&v);
    CHECK(!v.held && v.claims == 0 && v.live == 0 && !strcmp(v.reason, "claim"));
    env.fail_claim = 0;
    /* the first OPEN: 2D part [0, 16 KiB) (the 8 KiB scanout and its flip
     * page), the heap is everything up to the cursor page (D21/D22
     * replaced); the module's aperture is the whole VRAM, mapped on demand */
    CHECK(rkb_reserve() == 0 && radeon_kms_owner_state() == RADEON_KMS_LOADED);
    rkb_vram(&v);
    CHECK(v.held && v.first == 16384 && v.end == VRAM_BYTES - 4096 && v.claims == 1 && v.live == 1);
    CHECK(m.reg[MC_FB_LOCATION / 4] == r2d.memory_location && r2d.quarantines == 0 && saved_2d_intact());
    struct radeon_kms_status st;
    radeon_kms_status(&st);
    CHECK(st.heap_first == v.first && st.heap_end == v.end && rk_status(&s) == 0 && s.gart_pcie);
    /* the PCIE GART table: in the heap, written by the CPU through its
     * on-demand WC mapping (the GPU's page entries land in the model VRAM) */
    CHECK(s.gart_table_offset >= v.first && s.gart_table_offset < v.end && v.io_live >= 1 && vio.wc >= 1);
    CHECK(rk_iomap_probe(APER_BASE + 8 * 1024 * 1024 + 17, 0) == LINUXDRM_CACHING_WC);
    CHECK(rk_iomap_probe(APER_BASE + 8 * 1024 * 1024 + 17, 1) == LINUXDRM_CACHING_UC);
    puts("backend aperture query: retained non-NULL grant context through real owner/module/layer, WC/UC and stale-map refusal PASS");
    unsigned io_after_load = v.io_live;
    uint32_t *table = (uint32_t *)(m.vram + s.gart_table_offset);
    unsigned entries = 0;
    for (unsigned i = 0; i < 64; i++) entries += table[i] != 0;
    CHECK(entries > 0);
    /* a client's VRAM objects land in the heap; one moved to GTT for a CPU
     * mapping (D3) while the CP is stopped between sessions: upstream's
     * CPU copy (radeon_bo_move -> ttm_bo_move_memcpy) reads it through an
     * on-demand mapping of exactly that object, content kept */
    CHECK(radeon_kms_open(CLIENT_A, &f) == 0);
    unsigned inside = 0, last = 0;
    unsigned long long last_gpu = 0;
    for (unsigned i = 0; i < 6; i++) {
        unsigned h = 0, mem = 0;
        unsigned long long gpu = 0;
        int pinned = 0;
        CHECK(rk_gem_create(f, 1u << 20, GEM_DOMAIN_VRAM, 0, &h) == 0 && rk_bo_where(f, h, &mem, &gpu, &pinned) == 0);
        inside += gpu >= APER_BASE + v.first && gpu + (1u << 20) <= APER_BASE + v.end;
        last = h;
        last_gpu = gpu;
    }
    CHECK(inside == 6);
    memset(m.vram + (last_gpu - APER_BASE), 0x5a, 1u << 20);
    unsigned maps_before = vio.maps;
    unsigned long long off = 0;
    struct radeon_kms_mapping map;
    CHECK(radeon_kms_cp_parked() && rk_gem_mmap(f, last, &off) == 0 &&
          radeon_kms_map(f, off, 1u << 20, pfns, 4096, &map) == 0);
    uint8_t *page0 = pfn_ptr(pfns[0]), *page255 = pfn_ptr(pfns[255]);
    CHECK(page0 && page255 && page0[0] == 0x5a && page255[4095] == 0x5a && vio.maps > maps_before);
    rkb_vram(&v);
    CHECK(v.io_live == io_after_load && v.io_peak_pages >= 257);   /* the copy's mapping is gone again */
    CHECK(radeon_kms_unmap(f, off) == 0);
    radeon_kms_close(f);
    /* the last CLOSE: unloaded (every io mapping ended), then released */
    rkb_unreserve();
    rkb_vram(&v);
    rkb_stats(&bs);
    CHECK(!bs.loaded && !v.held && v.io_live == 0 && vio.live == 0 && v.releases == 1 && v.live == 0 &&
          v.maps == v.revokes);
    /* a second OPEN maps on demand again (round 8: no io window to reuse);
     * a foreign claim moves the heap */
    env.busy_count = 3;
    env.busy_first[2] = 1u << 20;
    env.busy_end[2] = 2u << 20;
    CHECK(rkb_reserve() == 0);
    rkb_vram(&v);
    CHECK(v.held && v.first == (2u << 20) && v.end == VRAM_BYTES - 4096 && v.io_live >= 1 && vio.live > 0);
    rkb_unreserve();
    CHECK(rkb_stop() == 0 && radeon_kms_owner_state() == RADEON_KMS_IDLE);
    rkb_vram(&v);
    CHECK(!v.held && v.live == 0 && v.claims == v.releases && v.io_live == 0 && vio.live == 0);
    rkb_forget();
    radeon_kms_owner_reset_for_test();
    CHECK(radeon_kms_bind(&platform) == 0);
    printf("backend vram (round 7: kms_vram.c through kms_owner.c, RV380 PCIe): a refused claim holds nothing; the "
           "first OPEN gives the module everything but radeon2d's 16 KiB part and cursor page (no cap) and the whole "
           "64 MiB as its aperture; the PCIE GART table is written through an on-demand WC mapping; a VRAM object "
           "moved to GTT while the CP is stopped is copied through a mapping of only that object (peak %u io pages); "
           "the last CLOSE ends every mapping, then releases; a second OPEN maps on demand again (round 8, D24: the "
           "kernel's freeable ioremap, no io window) PASS\n", v.io_peak_pages);
}

/* Round 7 (lead decision D23): the crash-safe attempt marker of the
 * module's first lifetime per boot (kms_owner.c over the kernel's
 * display_attempt_session, faked here): BEGIN before the first load, END
 * after the clean unload or a bounded refusal; an earlier boot's unfinished
 * attempt or a store failure keeps 3D off for the boot without touching the
 * device; a lost device keeps the marker (the next boot's ASD counts it). */
static struct { unsigned begins, ends; int previous, error; } mk;
static int t_marker(void *c, int clear, int *previous)
{
    (void)c;
    if (clear) { mk.ends++; return 0; }
    mk.begins++;
    *previous = mk.previous;
    return mk.error;
}
static void test_backend_marker(void)
{
    static uint8_t scanout[64 * 4 * 32];
    struct rkb_env env = {
        .ctx = NULL, .verbose = verbose, .device = 0x4150, .irq = 11, .generation = 7, .width = 64, .height = 32,
        .pitch = 256, .bpp = 32, .scanout = scanout, .aperture_base = APER_BASE, .aperture_bytes = VRAM_BYTES,
        .register_base = REG_BASE, .heap_first = 4ull << 20, .heap_end = 12ull << 20, .aperture_window = m.vram,
        .register_window = register_window, .register_bytes = REG_BYTES, .read = o_read, .write = o_write,
        .idle = b_idle, .config = p_config, .rom = p_rom, .rom_release = p_rom_release, .write8 = o_write8,
        .now_us = b_now, .copy_from_user = p_from_user, .copy_to_user = p_to_user, .services = &services,
        .marker = t_marker};
    struct rkb_stats bs;
    struct radeon_kms_file *f = NULL;
    unsigned h = 0;
    CHECK(radeon_kms_unbind() == 0);
    /* 1. a fresh boot: BEGIN before the first load, END after the clean unload; later loads unmarked */
    memset(&mk, 0, sizeof(mk));
    rkb_reset_boot();
    owner_board(0x4150, RK_BUS_AGP);
    rkb_configure(&env);
    CHECK(rkb_attach() == 0 && rkb_reserve() == 0 && mk.begins == 1 && mk.ends == 0);
    rkb_stats(&bs);
    CHECK(bs.loaded && !strcmp(bs.marker, "armed"));
    rkb_unreserve();
    rkb_stats(&bs);
    CHECK(!bs.loaded && mk.ends == 1 && !strcmp(bs.marker, "ended"));
    CHECK(rkb_reserve() == 0 && mk.begins == 1);
    rkb_unreserve();
    CHECK(mk.ends == 1 && rkb_stop() == 0);
    rkb_forget();
    /* 2/3. History and store errors never substitute for this boot's bring-up. */
    for (unsigned failure = 0; failure < 2; failure++) {
        memset(&mk, 0, sizeof(mk));
        mk.previous = !failure;
        mk.error = failure ? -5 : 0;
        rkb_reset_boot();
        owner_board(0x4150, RK_BUS_AGP);
        rkb_configure(&env);
        CHECK(!rkb_attach() && !rkb_reserve() && radeon_kms_layer_device());
        rkb_stats(&bs);
        CHECK(bs.selected && bs.loaded && !bs.lost && !rkb_attempt_retained());
        CHECK(!strcmp(bs.marker, failure ? "failed" : "armed") && !strcmp(bs.reason, "loaded"));
        rkb_unreserve();
        CHECK(!rkb_stop());
        rkb_forget();
    }
    /* 4. the module lost during its first lifetime: the marker stays */
    memset(&mk, 0, sizeof(mk));
    rkb_reset_boot();
    radeon_kms_owner_reset_for_test();
    CHECK(radeon_kms_bind(&platform) == 0 && radeon_kms_unbind() == 0);
    owner_board(0x4150, RK_BUS_AGP);
    rkb_configure(&env);
    CHECK(rkb_attach() == 0 && rkb_reserve() == 0 && radeon_kms_open(CLIENT_A, &f) == 0 &&
          rk_gem_create(f, 4096, GEM_DOMAIN_GTT, 0, &h) == 0);
    struct rk_reloc rel[] = {{h, 0, GEM_DOMAIN_GTT, 0}};
    uint32_t ib[] = {PACKET0(RB3D_COLOROFFSET0, 0), 0, PACKET3(NOP, 0), 0};
    rkb_engine_invalidate();
    CHECK(rk_cs(f, ib, 4, rel, 1) != 0 && radeon_kms_owner_state() == RADEON_KMS_LOST);
    radeon_kms_close(f);
    rkb_unreserve();
    rkb_stats(&bs);
    CHECK(mk.begins == 1 && mk.ends == 0 && !strcmp(bs.marker, "kept") && !rkb_attempt_retained());
    CHECK(rkb_stop() == 0);
    rkb_forget();
    radeon_kms_owner_reset_for_test();
    /* 5. a bounded refusal at load (no microcode): no hang, the attempt ends */
    memset(&mk, 0, sizeof(mk));
    rkb_reset_boot();
    CHECK(radeon_kms_bind(&platform) == 0 && radeon_kms_unbind() == 0);
    owner_board(0x4150, RK_BUS_AGP);
    firmware_mode = FW_MISSING;
    rkb_configure(&env);
    CHECK(rkb_attach() == 0 && rkb_reserve() == -2 && mk.begins == 1 && mk.ends == 1);
    firmware_mode = FW_OK;
    rkb_stats(&bs);
    CHECK(!strcmp(bs.marker, "ended") && !bs.loaded);
    CHECK(rkb_stop() == 0);
    rkb_forget();
    rkb_reset_boot();
    radeon_kms_owner_reset_for_test();
    CHECK(radeon_kms_bind(&platform) == 0);
    printf("attempt marker (D23, display_attempt_session through kms_owner.c): BEGIN before the first load per boot, "
           "END after the clean unload (later loads unmarked); earlier attempts and store failures are diagnostic; "
           "functional bring-up admits; a lost module keeps the marker; a bounded load refusal "
           "ends it PASS\n");
}

static void test_mc_top(void)
{
    struct radeon_kms_owner_host o;
    CHECK(radeon_kms_unbind() == 0);
    /* The BIOS programmed MC_FB_LOCATION for the 64 MiB of VRAM while
     * CONFIG_APER_SIZE says 128 MiB: r300_mc_program would move the top to
     * 128 MiB. D8: update the owner's record before its idle proof. */
    owner_board(0x4150, RK_BUS_AGP);
    m.reg[CONFIG_APER_SIZE / 4] = 128u << 20;
    o = owner_host(0x4150);
    CHECK(radeon_kms_owner_prepare(&o) == 0 && radeon_kms_owner_load() == 0);
    CHECK(r2d.memory_location == m.reg[MC_FB_LOCATION / 4] && r2d.quarantines == 0);
    CHECK(radeon_kms_owner_stop() == 0);
    /* The module's BAR0 length is the owner's window: the full VRAM before
     * round 6, the heap's end since; upstream's top is the BIOS's either way */
    owner_board(0x4150, RK_BUS_AGP);
    o = owner_host(0x4150);
    o.aperture_bytes = o.heap_end;
    CHECK(radeon_kms_owner_prepare(&o) == 0 && radeon_kms_owner_load() == 0);
    CHECK(m.reg[MC_FB_LOCATION / 4] == r2d.memory_location && r2d.quarantines == 0 &&
          radeon_kms_owner_state() == RADEON_KMS_LOADED);
    CHECK(radeon_kms_owner_enter() == 0 && radeon_kms_owner_leave() == 0 && r2d.quarantines == 0);
    CHECK(radeon_kms_owner_stop() == 0);
    radeon_kms_owner_reset_for_test();
    CHECK(radeon_kms_bind(&platform) == 0);
    printf("mc top: a BIOS MC_FB_LOCATION top upstream's r300_mc_program moves updates the 2D owner's record; "
           "with the module's BAR0 length the heap's end the top stays the BIOS's through load and a "
           "session PASS\n");
}

static struct { unsigned begins, ends, fallbacks; int previous, error, persist_error; } agp_mk;
static int t_agp_marker(void *c, int clear, int *previous)
{
    (void)c;
    if (clear) {
        /* Driver rule 1: history and fallback-store errors are diagnostic.
         * A successfully armed attempt clears without persisting fallback
         * (fx-integfix7's expectation, the integration's text). */
        CHECK(!agp_mk.error && agp_mk.fallbacks == 0);
        agp_mk.ends++;
        return 0;
    }
    agp_mk.begins++;
    *previous = agp_mk.previous;
    return agp_mk.error;
}
static int t_agp_fallback(void *c)
{ (void)c; agp_mk.fallbacks++; return agp_mk.persist_error; }
static int t_recovery_marker(void *c, int clear, int *previous)
{
    if (clear) mk.previous = 0;
    return t_marker(c, clear, previous);
}
static void test_agp_durable(void)
{
    static uint8_t scanout[64 * 4 * 32];
    struct rkb_env env = {
        .verbose = verbose, .device = 0x4150, .irq = 11, .generation = 7, .width = 64, .height = 32,
        .pitch = 256, .bpp = 32, .scanout = scanout, .aperture_base = APER_BASE, .aperture_bytes = VRAM_BYTES,
        .register_base = REG_BASE, .heap_first = 4ull << 20, .heap_end = 12ull << 20, .aperture_window = m.vram,
        .register_window = register_window, .register_bytes = REG_BYTES, .read = o_read, .write = o_write,
        .idle = b_idle, .config = p_config, .rom = p_rom, .rom_release = p_rom_release, .write8 = o_write8,
        .now_us = b_now, .copy_from_user = p_from_user, .copy_to_user = p_to_user, .services = &services,
        .marker = t_recovery_marker, .agp_marker = t_agp_marker, .agp_fallback = t_agp_fallback};
    struct radeon_kms_status st;
    CHECK(!radeon_kms_unbind());
    for (unsigned variant = 0; variant < 6; variant++) {
        rkb_reset_boot();
        owner_board(0x4150, RK_BUS_AGP);
        memset(&agpb, 0, sizeof(agpb));
        agpb.present = 1;
        agpb.cant_use_aperture = 1;   /* model maps TT pages linearly; aperture mapping tested by linuxdrm */
        memset(&agp_mk, 0, sizeof(agp_mk));
        memset(&mk, 0, sizeof(mk));
        env.agp_mode = variant == 1 ? 1 : variant == 2 ? 0 : 2;
        agp_mk.previous = variant == 3 || variant == 5;
        mk.previous = agp_mk.previous;   /* an AGP hang also left D23 armed */
        agp_mk.error = variant == 4 ? -5 : 0;
        agp_mk.persist_error = variant == 5 ? -5 : 0;
        rkb_configure(&env);
        CHECK(!rkb_attach() && !rkb_reserve());
        radeon_kms_status(&st);
        CHECK(st.loaded && st.accel_working && !st.quarantined);
        CHECK(st.gart == (variant == 2 ? RADEON_KMS_GART_PCI : RADEON_KMS_GART_AGP));
        CHECK(agp_mk.begins == (variant == 2 ? 0u : 1u));
        CHECK(agp_mk.fallbacks == 0);
        CHECK(agp_mk.ends == (variant == 2 || variant == 4 ? 0u : 1u));
        rkb_unreserve();
        CHECK(!rkb_stop());
        for (unsigned i = 0; i < 8; i++)
            CHECK(m.reg[(0x10u + i * 4u) / 4] == (i == 6 ? 5u : 0u));
        rkb_forget();
        radeon_kms_owner_reset_for_test();
    }
    rkb_reset_boot();
    CHECK(!radeon_kms_bind(&platform));
    printf("round 9: AGP auto/on/off; history and store errors diagnostic, no persisted fallback; "
           "firmware scratch restored on every stop PASS\n");
}

/* Round 6, directive item 3 (R4xx): the module's r420 units on the model.
 *  - The CP between sessions on the families radeon_asic_init binds to
 *    r420_asic (R420, R423, RV410): every restart queues the errata RESYNC
 *    (r420_startup: r100_cp_init then r420_cp_errata_init, r420.c 287-292)
 *    and every stop catches it and frees its scratch register first
 *    (r420_suspend: r420_cp_errata_fini then r100_cp_disable, r420.c
 *    339-343); the R300 families have neither (r300.c 1422, 1472).
 *  - The Mesa 21.3.9 r300 stream recorded on R420 0x4A49 (the R400
 *    fragment shader path: R400_US_CODE_BANK/EXT) is accepted by
 *    r300_cs_parse with the r420 register table and renders the triangle;
 *    the same stream is refused on an R300-family board, whose table
 *    (reg_srcs/r300) has neither R400 register. */
static void r4xx_sessions(unsigned device, unsigned bus, int r420, unsigned sessions)
{
    struct radeon_kms_owner_host o;
    CHECK(radeon_kms_unbind() == 0);
    owner_board(device, bus);
    o = owner_host(device);
    CHECK(radeon_kms_owner_prepare(&o) == 0 && radeon_kms_owner_load() == 0 && !CSQ_RUNNING());
    unsigned resyncs = m.resyncs, finishes = m.dc_finishes;
    /* the load: r420_startup's RESYNC, then the park's finish */
    CHECK(resyncs == (r420 ? 1u : 0u) && finishes == (r420 ? 1u : 0u));
    for (unsigned i = 0; i < sessions; i++) {
        unsigned packets0 = m.ring_packets, unmapped0 = m.unmapped;
        if (getenv("RK_DEBUG_R4XX")) {
            struct radeon_kms_status pre;
            radeon_kms_status(&pre);
            fprintf(stderr, "  %04x before session %u: q %d (%s) accel %d resets %u clock %llu us\n", device, i,
                    pre.quarantined, pre.quarantine_reason ? pre.quarantine_reason : "-", pre.accel_working,
                    pre.resets, (unsigned long long)m.clock_us);
        }
        int en = radeon_kms_owner_enter();
        if (en || !CSQ_RUNNING()) {
            struct radeon_kms_status kst;
            radeon_kms_status(&kst);
            fprintf(stderr, "  %04x session %u: enter %d state %d reason %s CP_CSQ_CNTL %08x quarantines %d (%s); "
                    "module q %d (%s) accel %d; ring packets +%u unmapped +%u rptr %u wptr %u cp_dead %d hung %d "
                    "scratch0 %08x\n",
                    device, i, en, radeon_kms_owner_state(), radeon_kms_owner_reason() ? radeon_kms_owner_reason() : "-",
                    m.reg[CP_CSQ_CNTL / 4], r2d.quarantines, r2d.reason ? r2d.reason : "-", kst.quarantined,
                    kst.quarantine_reason ? kst.quarantine_reason : "-", kst.accel_working, m.ring_packets - packets0,
                    m.unmapped - unmapped0, m.reg[CP_RB_RPTR / 4], m.reg[CP_RB_WPTR / 4], m.cp_dead, m.cp_hung,
                    m.reg[SCRATCH_REG0 / 4]);
        }
        CHECK(en == 0 && CSQ_RUNNING());
        CHECK(m.resyncs == resyncs + (r420 ? i + 1 : 0));
        CHECK(radeon_kms_owner_leave() == 0 && !CSQ_RUNNING());
        CHECK(m.dc_finishes == finishes + (r420 ? i + 1 : 0));
    }
    /* one scratch register, taken and given back each time (a leak would
     * name a new one per restart and exhaust the eight after seven) */
    CHECK(m.resync_scratch_changes == 0);
    if (r420) CHECK(m.resync_scratch >= SCRATCH_REG0 && m.resync_scratch < SCRATCH_REG0 + 32);
    CHECK(radeon_kms_owner_stop() == 0 && radeon_kms_owner_state() == RADEON_KMS_IDLE && saved_2d_intact() &&
          dma_live() == 0 && r2d.cp_refusals == 0 && r2d.quarantines == 0);
    printf("  %04x: load %u RESYNC, %u sessions -> %u RESYNC / %u DSTCACHE finishes, one scratch register %s\n",
           device, resyncs, sessions, m.resyncs, m.dc_finishes, r420 ? "(r420 errata pair)" : "(no errata: R300 family)");
    radeon_kms_owner_reset_for_test();
    CHECK(radeon_kms_bind(&platform) == 0);
}

static void test_r4xx(void)
{
    printf("r4xx: the CP between 3D sessions with the upstream r420 suspend/resume CP pair:\n");
    r4xx_sessions(0x4a49, RK_BUS_AGP, 1, 9);    /* R420 Radeon X800 PRO (AGP, PCI GART) */
    r4xx_sessions(0x5549, RK_BUS_PCIE, 1, 3);   /* R423 Radeon X800 (PCIe GART) */
    r4xx_sessions(0x5e4b, RK_BUS_PCIE, 1, 3);   /* RV410 Radeon X700 PRO */
    r4xx_sessions(0x554d, RK_BUS_PCIE, 1, 2);   /* X800 XL (Mesa R430, Linux CHIP_R423; decision D1) */
    r4xx_sessions(0x5d4d, RK_BUS_PCIE, 1, 2);   /* X850 XT PE (Mesa R480, Linux CHIP_R423; decision D1) */
    /* R300 families: no errata; nine restarts each (round 6: before the
     * write-back page joined the pair, the third RV350 restart failed) */
    r4xx_sessions(0x4150, RK_BUS_AGP, 0, 9);    /* RV350: r300_asic */
    r4xx_sessions(0x5b60, RK_BUS_PCIE, 0, 9);   /* RV380 (X300): r300_asic_pcie */
    /* The R400 stream: accepted and rendered on R420, refused on R300. */
    test_triangle_on("tests/host/radeon_kms_r420_triangle.cs", "R400 fragment shader path, 3D_DRAW_IMMD_2", 0x4a49);
    {
        struct radeon_kms_file *f = NULL;
        struct replay_bo bos[16];
        unsigned nbos = 0, n = 0, ib0;
        CHECK(load(0x4e48, RK_BUS_AGP, 0) == 0 && radeon_kms_open(CLIENT_A, &f) == 0);   /* R350, reg_srcs/r300 */
        ib0 = m.ib_runs;
        int r = replay_file("tests/host/radeon_kms_r420_triangle.cs", f, bos, &nbos, 0, &n);
        CHECK(r == -22 && n == 1 && m.ib_runs == ib0);   /* the first CS refused (replay_file counts it) */
        radeon_kms_close(f);
        unload_and_check();
        printf("  the R420 stream on an R350 board: refused by r300_cs_parse (%d, R400_US_CODE_BANK/EXT outside "
               "r300_reg_safe_bm), nothing reached the CP PASS\n", r);
    }
    printf("r4xx (R420/R423/RV410, X800 XL/X850 of decision D1): r420 errata RESYNC per CP restart and its finish per "
           "stop, one scratch register; the R400 Mesa stream renders on R420 and is refused on R300 PASS\n");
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
    CHECK(load(0x7140, RK_BUS_AGP, 0) == -95);
    /* Round 5: radeon.lockup_timeout must flag a hang inside the layer's
     * bound on unbounded waits (10 s, two 500 ms check periods of margin). */
    {
        struct radeon_kms_params lp = params();
        CHECK(lp.lockup_timeout_ms == 5000);
        lp.lockup_timeout_ms = 0;
        CHECK(load_with(0x4e44, RK_BUS_AGP, 0, &lp) == -22 && !radeon_kms_layer_device());
        lp.lockup_timeout_ms = 8001;
        CHECK(load_with(0x4e44, RK_BUS_AGP, 0, &lp) == -22 && !radeon_kms_layer_device());
        lp.lockup_timeout_ms = 8000;
        CHECK(load_with(0x4e44, RK_BUS_AGP, 0, &lp) == 0);
        unload_and_check();
    }
    printf("failures: missing firmware, odd firmware, dead CP, no BIOS, R100 ID, lockup timeout 0/8001 refused: "
           "bounded, all released PASS\n");
}

static void test_userptr(void)
{
    struct radeon_kms_file *f = NULL;
    struct radeon_kms_params p = params();
    p.agpmode = -1; /* upstream USERPTR uses the non-AGP radeon_ttm_tt */
    CHECK(load_with(0x4150, RK_BUS_AGP, 0, &p)==0 && radeon_kms_open(CLIENT_A,&f)==0);
    unsigned h=0, mem=0; unsigned long long gpu=0; int pinned=0;
    /* REGISTER|ANONONLY|VALIDATE pins the actual two backing frames. */
    CHECK(rk_gem_userptr_at(f,USER_ADDR,8192,14,&h)==0 && h && user_live==1);
    CHECK(rk_bo_where(f,h,&mem,&gpu,&pinned)==0 && mem==TTM_PL_TT);
    if (gpu_ptr(gpu,8192)!=user_backing)
        fprintf(stderr,"userptr gpu %#llx cpu %p expected %p, aic %x base %x low %x high %x pins %u\n",gpu,gpu_ptr(gpu,8192),(void *)user_backing,
            m.reg[AIC_CNTL/4],m.reg[AIC_PT_BASE/4],m.reg[AIC_LO_ADDR/4],m.reg[AIC_HI_ADDR/4],user_live);
    CHECK(gpu_ptr(gpu,8192)==user_backing);
    unsigned h2=0;
    CHECK(!rk_gem_userptr_at(f,USER_ADDR+4096,4096,14,&h2) && user_live==2);
    unsigned pins=user_pins, unpins=user_unpins;
    CHECK(!linuxdrm_user_invalidate(0,USER_ADDR+4096,USER_ADDR+8192) && user_live==0 && user_unpins==unpins+2);
    CHECK(!rk_gem_close(f,h2) && linuxdrm_user_watched());
    CHECK(rk_bo_where(f,h,&mem,&gpu,&pinned)==0 && mem==TTM_PL_SYSTEM);
    CHECK(!rk_bo_move(f,h,GEM_DOMAIN_GTT) && user_pins==pins+1 && user_live==1);
    CHECK(!linuxdrm_user_release(0) && !user_live);
    CHECK(!rk_gem_close(f,h) && !linuxdrm_user_watched());
    /* Invalid flags/alignments and non-anonymous memory never get pins. */
    CHECK(rk_gem_userptr_at(f,USER_ADDR+1,8192,14,&h)==-22);
    CHECK(rk_gem_userptr_at(f,0,8192,14,&h)==-14);
    /* Listed patch 0001 (design 18 and fx-integfix9): CiukiOS process
     * addresses are 32-bit, so an address above 4 GiB is refused before the
     * unsigned-long GUP/notifier arguments could truncate it, on ILP32 too
     * (untagged_addr is Linux's width-preserving identity macro). */
    CHECK(rk_gem_userptr_at(f,0x140000000ull,8192,14,&h)==-14 && !user_live);
    CHECK(rk_gem_userptr_at(f,0xfffff000ull,8192,14,&h)==-14);
    CHECK(rk_gem_userptr_at(f,USER_ADDR,8192,0,&h)==-13);
    CHECK(rk_gem_userptr_at(f,USER_ADDR,8192,15,&h)==-22);
    user_not_plain=1;
    CHECK(rk_gem_userptr_at(f,USER_ADDR,8192,14,&h)<0 && !user_live);
    user_not_plain=0;
    user_fault=1;
    CHECK(rk_gem_userptr_at(f,USER_ADDR,8192,14,&h)<0 && !user_live);
    user_fault=0;
    CHECK(!linuxdrm_user_watched() && user_pins==user_unpins);
    radeon_kms_close(f);
    unload_and_check();
    puts("USERPTR: pinned process frames, GART backing, partial invalidation, rebind, exit, close and negative ranges/flags/pin failure PASS");
}

/* Round 13: the actual modeset graph, never a fake connector provider. */
/* Continuation 16 (design 21.23): what the display shows. Linux v6.1.100
 * radeon_legacy_crtc.c radeon_crtc_do_set_base programs CRTC_OFFSET as the
 * front's VRAM offset relative to DISPLAY_BASE_ADDR (the VRAM start) and
 * CRTC_PITCH in units of 8 pixels; the enabled CRTC (CRTC_GEN_CNTL or
 * CRTC2_GEN_CNTL bit 25, CRTC_EN) scans that linear surface. */
int rk_ddx_activation(unsigned device, int (*scanout)(void *, unsigned, unsigned, uint32_t *), void *ctx);
/* Continuation 19 (design 21.30): RADEON.CKM's KMS scanout worker (radeon_kms_worker_test.c). */
int rk_ddx_activation_worker(unsigned device, const struct radeon_kms_provider_host *tmpl,
                             int (*scanout)(void *, unsigned, unsigned, uint32_t *), void *ctx, bool display_only);
static int scanout_pixel(void *ctx, unsigned x, unsigned y, uint32_t *pixel)
{
    (void)ctx;
    const unsigned crtc_gen_cntl = 0x0050, crtc2_gen_cntl = 0x03f8, crtc_en = 1u << 25;
    unsigned delta = (m.reg[crtc_gen_cntl / 4] & crtc_en) ? 0 : (m.reg[crtc2_gen_cntl / 4] & crtc_en) ? 0x100 : 1;
    if (delta == 1 || !pixel) return -1;
    unsigned format = (m.reg[(delta ? crtc2_gen_cntl : crtc_gen_cntl) / 4] >> 8) & 15;
    unsigned cpp = format == 6 ? 4 : format == 4 ? 2 : 0;
    uint64_t offset = m.reg[(0x0224 + delta) / 4], pitch = (uint64_t)(m.reg[(0x022c + delta) / 4] & 0x7ffu) * 8u * cpp;
    uint64_t at = offset + (uint64_t)y * pitch + (uint64_t)x * cpp;
    if (!cpp || !pitch || at + cpp > VRAM_BYTES) return -1;
    *pixel = 0;
    memcpy(pixel, m.vram + at, cpp);
    return 0;
}

/* fx-r300 c23 (design 21.38): the active CRTC's displayed width, from
 * CRTC_H_TOTAL_DISP / CRTC2_H_TOTAL_DISP (radeon_reg.h 487; bits 16-24 are
 * the displayed width in characters of 8 pixels, minus one), as the module
 * programmed it (radeon_legacy_crtc.c radeon_set_crtc_timing). 0: no CRTC. */
unsigned rk_scanout_width(void);
unsigned rk_scanout_width(void)
{
    const unsigned crtc_gen_cntl = 0x0050, crtc2_gen_cntl = 0x03f8, crtc_en = 1u << 25;
    unsigned delta = (m.reg[crtc_gen_cntl / 4] & crtc_en) ? 0 : (m.reg[crtc2_gen_cntl / 4] & crtc_en) ? 0x100 : 1;
    if (delta == 1) return 0;
    return (((m.reg[(0x0200 + delta) / 4] >> 16) & 0x1ffu) + 1u) * 8u;
}

/* fx-r300 c21 (design 21.34): production Gallium PRESENT on the KMS
 * provider. Called by the worker test (radeon_kms_worker_test.c) while its
 * scanout is attached and its provider record is with the real backend
 * (kms_owner.c, as kms_host.c pw_present gives it). A 3D client as the
 * adapter serves it: the whole-mode OPEN's layout names the activated
 * server's DRI2 back (radeon_ddx_present_acquire); the client's primary
 * file is unauthenticated until the owner's authenticate hook has the
 * server's master accept its magic (drm_getmagic, DRI2Authenticate ->
 * drmAuthMagic); it opens the back by name (upstream drm_gem_open_ioctl,
 * DRM_AUTH), writes a frame, and PRESENT of that handle is the server's GPU
 * copy into the front (radeon_dri2_copy_region): the CRTC scans it out. */
int rk_provider_present(unsigned device, unsigned generation, unsigned frame);
int rk_provider_present(unsigned device, unsigned generation, unsigned frame)
{
#define PCHECK(c) do { if (!(c)) { fprintf(stderr, "provider present (%04x) line %d: %s\n", device, __LINE__, #c); \
    return __LINE__; } } while (0)
    struct rkb_provider_stats ps0, ps;
    rkb_provider_stats(&ps0);
    PCHECK(ps0.provider);
    /* A new boot for the backend: earlier groups of this process latch it
     * LOST on purpose (lost is per boot); a leftover service is detached. */
    rkb_detach();
    rkb_reset_boot();
    int attached = rkb_provider_attach(generation, 640, 480, 32, device);
    if (attached) fprintf(stderr, "provider present (%04x): attach %d\n", device, attached);
    PCHECK(attached == 0 && rkb_authenticate_hook());
    unsigned back = 0, pitch = 0;
    PCHECK(rkb_back_layout(1, 640, 480, &back, &pitch) == 0 && !back);          /* QUERY: nothing acquired */
    PCHECK(rkb_back_layout(0, 320, 240, &back, &pitch) == 0 && !back);          /* not the whole mode */
    PCHECK(rkb_back_layout(0, 640, 480, &back, &pitch) == 0 && back && pitch >= 640u * 4u);
    unsigned again = 0, again_pitch = 0;
    PCHECK(rkb_back_layout(0, 640, 480, &again, &again_pitch) == 0 && again == back && again_pitch == pitch);
    PCHECK(rkb_reserve() == 0 && rkb_registered_device() == (void *)radeon_kms_layer_device());
    struct radeon_kms_file *client = NULL;
    PCHECK(radeon_kms_open_primary(CLIENT_B, &client) == 0);
    unsigned handle = 0;
    unsigned long long size = 0;
    /* DRM_AUTH: refused before the server authenticated the file. */
    struct linuxdrm_file *lf = radeon_kms_file_layer(client);
    int pre = rk_layer_gem_open(lf, back, &handle, &size);
    if (pre != -13) fprintf(stderr, "provider present (%04x): unauthenticated GEM_OPEN answered %d\n", device, pre);
    PCHECK(pre == -13);
    PCHECK(rkb_authenticate(lf) == 0);
    PCHECK(rk_layer_gem_open(lf, back, &handle, &size) == 0 && handle && size >= (unsigned long long)pitch * 480u);
    static uint32_t rows[640 * 480];
    for (unsigned y = 0; y < 480; y++) for (unsigned x = 0; x < 640; x++)
        rows[y * 640 + x] = ((x * 3u + frame * 0x41u) & 0xffu) << 16 | ((y * 5u) & 0xffu) << 8 | ((x ^ y ^ frame) & 0xffu);
    unsigned long long offset = 0;
    PCHECK(rk_layer_gem_mmap(lf, handle, &offset) == 0);
    for (unsigned y = 0; y < 480; y++)
        PCHECK(map_copy(client, offset, size, y * pitch, &rows[y * 640], 0, 640u * 4u) == 0);
    /* Shape refusals touch nothing: another pitch, a smaller frame. */
    PCHECK(rkb_present_back(lf, handle, pitch + 64u, 640, 480, 4, back) == -22);
    PCHECK(rkb_present_back(lf, handle, pitch, 320, 240, 4, back) == -22);
    PCHECK(rkb_present_back(lf, handle + 1000u, pitch, 640, 480, 4, back) == -2);
    PCHECK(rkb_present_back(lf, handle, pitch, 640, 480, 4, 0) == -95);   /* a lease without the back */
    /* PRESENT: the server's GPU copy, inside the presenter section. */
    PCHECK(rkb_present_back(lf, handle, pitch, 640, 480, 4, back) == 0);
    static const unsigned xs[] = {0, 1, 63, 64, 320, 639}, ys[] = {0, 1, 31, 32, 240, 479};
    for (unsigned i = 0; i < 6; i++) for (unsigned j = 0; j < 6; j++) {
        uint32_t shown = 0;
        PCHECK(!scanout_pixel(NULL, xs[i], ys[j], &shown));
        if ((shown & 0xffffffu) != (rows[ys[j] * 640 + xs[i]] & 0xffffffu))
            fprintf(stderr, "provider present (%04x): (%u,%u) frame %06x scanout %06x\n", device, xs[i], ys[j],
                    rows[ys[j] * 640 + xs[i]] & 0xffffffu, shown & 0xffffffu);
        PCHECK((shown & 0xffffffu) == (rows[ys[j] * 640 + xs[i]] & 0xffffffu));
    }
    rkb_provider_stats(&ps);
    PCHECK(ps.provider_presents == ps0.provider_presents + 1 && ps.authentications == ps0.authentications + 1 &&
           ps.back_offers >= ps0.back_offers + 1 && !ps.section_open);
    PCHECK(rk_layer_gem_close(lf, handle) == 0);
    radeon_kms_close(client);
    rkb_unreserve();   /* the last client gone: the back released on the server */
    PCHECK(rkb_back_layout(0, 640, 480, &again, &again_pitch) == 0 && again);   /* acquired afresh */
    rkb_unreserve();
#undef PCHECK
    printf("provider present %04x frame %u: DRI2 back named to a whole-mode client, primary file authenticated by "
           "the server, back opened by name, PRESENT = the server's GPU copy, frame at the CRTC scanout PASS\n",
           device, frame);
    return 0;
}

/* fx-r300 c22 (design 21.36): windowed GL on the KMS provider, as X.Org
 * serves a GL window through DRI2: the window drawable's OPEN gets its own
 * back of the window's size (DRI2GetBuffers BackLeft of a window), the
 * client renders into it, and PRESENT_WINDOW is the server's copy of the
 * back through the window's visible boxes at the window's origin
 * (DRI2CopyRegion for a window): only those boxes change at the CRTC
 * scanout. Called by the worker test while its scanout is attached. */
int rkb_provider_window_layout(int query, unsigned width, unsigned height, unsigned *back, unsigned *pitch);
int rkb_provider_present_window(void *file, unsigned handle, unsigned pitch, unsigned width, unsigned height,
                                unsigned back, const unsigned (*rect)[6], unsigned count, int stale_screen);
int rkb_provider_present_window_frame(void *file, void *frame, unsigned handle, unsigned pitch, unsigned width,
                                      unsigned height, unsigned back, const unsigned (*rect)[6], unsigned count);
void rkb_window_stats(unsigned *offers, unsigned *presents);
int rk_provider_window(unsigned device, unsigned generation, unsigned frame);
int rk_provider_window(unsigned device, unsigned generation, unsigned frame)
{
#define WCHK(c) do { if (!(c)) { fprintf(stderr, "window present (%04x) line %d: %s\n", device, __LINE__, #c); \
    return __LINE__; } } while (0)
    enum { W = 200, H = 120, X = 100, Y = 50 };
    rkb_detach();
    rkb_reset_boot();
    WCHK(rkb_provider_attach(generation, 640, 480, 32, device) == 0);
    unsigned offers0 = 0, presents0 = 0, offers = 0, presents = 0;
    rkb_window_stats(&offers0, &presents0);
    unsigned back = 0, pitch = 0;
    WCHK(rkb_provider_window_layout(1, W, H, &back, &pitch) == 0 && !back);          /* QUERY: nothing acquired */
    WCHK(rkb_provider_window_layout(0, 641, H, &back, &pitch) == -22);               /* larger than the screen */
    WCHK(rkb_provider_window_layout(0, W, H, &back, &pitch) == 0 && back && pitch >= W * 4u);
    unsigned again = 0, again_pitch = 0;
    WCHK(rkb_provider_window_layout(0, W, H, &again, &again_pitch) == 0 && again == back && again_pitch == pitch);
    WCHK(rkb_reserve() == 0);
    struct radeon_kms_file *client = NULL;
    WCHK(radeon_kms_open_primary(CLIENT_B, &client) == 0);
    struct linuxdrm_file *lf = radeon_kms_file_layer(client);
    WCHK(rkb_authenticate(lf) == 0);
    unsigned handle = 0;
    unsigned long long size = 0, offset = 0;
    WCHK(rk_layer_gem_open(lf, back, &handle, &size) == 0 && handle && size >= (unsigned long long)pitch * H);
    WCHK(rk_layer_gem_mmap(lf, handle, &offset) == 0);
    static uint32_t rows[W * H];
    for (unsigned y = 0; y < H; y++) for (unsigned x = 0; x < W; x++)
        rows[y * W + x] = ((x * 5u + frame) & 0xffu) << 16 | ((y * 9u) & 0xffu) << 8 | ((x ^ (y * 3u) ^ frame) & 0xffu);
    for (unsigned y = 0; y < H; y++) WCHK(map_copy(client, offset, size, y * pitch, &rows[y * W], 0, W * 4u) == 0);
    /* The screen before the copy, at the points the checks use. */
    static const unsigned xs[] = {0, 99, 100, 101, 180, 219, 220, 250, 299, 300, 639};
    static const unsigned ys[] = {0, 49, 50, 51, 109, 110, 140, 169, 170, 479};
    enum { NX = sizeof(xs) / sizeof(xs[0]), NY = sizeof(ys) / sizeof(ys[0]) };
    uint32_t before[NX][NY];
    for (unsigned i = 0; i < NX; i++) for (unsigned j = 0; j < NY; j++) WCHK(!scanout_pixel(NULL, xs[i], ys[j], &before[i][j]));
    /* The window's visible region: its top 60 rows whole, the right 80
     * columns of its bottom 60 rows covered (another window). */
    const unsigned rect[2][6] = {{0, 0, X, Y, W, 60}, {0, 60, X, Y + 60, 120, 60}};
    const unsigned skew[2][6] = {{0, 0, X, Y, W, 60}, {0, 60, X + 1, Y + 60, 120, 60}};   /* two origins */
    WCHK(rkb_provider_present_window(lf, handle, pitch, W, H, back, skew, 2, 0) == -22);
    WCHK(rkb_provider_present_window(lf, handle, pitch + 64u, W, H, back, rect, 2, 0) == -22);
    WCHK(rkb_provider_present_window(lf, handle, pitch, W, H, 0, rect, 2, 0) == -95);    /* a lease without the back */
    WCHK(rkb_provider_present_window(lf, handle, pitch, W, H, back, rect, 2, 1) == -13);  /* another screen */
    WCHK(rkb_provider_present_window(lf, handle, pitch, W, H, back, rect, 0, 0) == 0);    /* the idle proof */
    rkb_window_stats(&offers, &presents);
    WCHK(presents == presents0);
    WCHK(rkb_provider_present_window(lf, handle, pitch, W, H, back, rect, 2, 0) == 0);
    for (unsigned i = 0; i < NX; i++) for (unsigned j = 0; j < NY; j++) {
        const unsigned x = xs[i], y = ys[j];
        const bool inside = x >= X && x < X + W && y >= Y && y < Y + H;
        const bool visible = inside && (y < Y + 60 || x < X + 120);
        uint32_t shown = 0;
        WCHK(!scanout_pixel(NULL, x, y, &shown));
        const uint32_t want = visible ? rows[(y - Y) * W + (x - X)] : before[i][j];
        if ((shown & 0xffffffu) != (want & 0xffffffu))
            fprintf(stderr, "window present (%04x): (%u,%u) %s want %06x scanout %06x\n", device, x, y,
                    visible ? "visible" : inside ? "covered" : "outside", want & 0xffffffu, shown & 0xffffffu);
        WCHK((shown & 0xffffffu) == (want & 0xffffffu));
    }
    /* A whole-window swap (one box: the upstream throttle on the front). */
    for (unsigned y = 0; y < H; y++) for (unsigned x = 0; x < W; x++) rows[y * W + x] ^= 0x00ff00ffu;
    for (unsigned y = 0; y < H; y++) WCHK(map_copy(client, offset, size, y * pitch, &rows[y * W], 0, W * 4u) == 0);
    const unsigned whole[1][6] = {{0, 0, X, Y, W, H}};
    WCHK(rkb_provider_present_window(lf, handle, pitch, W, H, back, whole, 1, 0) == 0);
    uint32_t shown = 0;
    WCHK(!scanout_pixel(NULL, X + W - 1, Y + H - 1, &shown) && (shown & 0xffffffu) == (rows[H * W - 1] & 0xffffffu));
    WCHK(!scanout_pixel(NULL, X, Y, &shown) && (shown & 0xffffffu) == (rows[0] & 0xffffffu));
    rkb_window_stats(&offers, &presents);
    WCHK(offers == offers0 + 2 && presents == presents0 + 2);
    /* c24 (design 21.41): the owner reads the object the adapter holds,
     * never the record's handle. No object: refused. Another named object
     * (the screen's DRI2 back) held for the record under the window back's
     * handle number: refused before the server is asked. The back's handle closed while the record
     * holds the object: still the server's copy (a Linux framebuffer's
     * objects outlive their handles). */
    WCHK(rkb_provider_present_window_frame(lf, NULL, handle, pitch, W, H, back, whole, 1) == -22);
    unsigned other = 0, screen_back = 0, screen_pitch = 0;
    unsigned long long other_size = 0;
    WCHK(rkb_back_layout(0, 640, 480, &screen_back, &screen_pitch) == 0 && screen_back && screen_back != back);
    WCHK(rk_layer_gem_open(lf, screen_back, &other, &other_size) == 0 && other && other != handle);
    void *foreign = NULL;
    WCHK(rkb_hold(lf, other, &foreign) == 0 && foreign);
    WCHK(rkb_provider_present_window_frame(lf, foreign, handle, pitch, W, H, back, whole, 1) == -22);
    rkb_put(lf, foreign);
    WCHK(rk_layer_gem_close(lf, other) == 0);
    void *held = NULL;
    WCHK(rkb_hold(lf, handle, &held) == 0 && held);
    WCHK(rk_layer_gem_close(lf, handle) == 0);
    WCHK(rkb_provider_present_window_frame(lf, held, 0x7777, pitch, W, H, back, whole, 1) == 0);
    WCHK(!scanout_pixel(NULL, X + 3, Y + 2, &shown) && (shown & 0xffffffu) == (rows[2 * W + 3] & 0xffffffu));
    rkb_window_stats(&offers, &presents);
    WCHK(presents == presents0 + 3);
    rkb_put(lf, held);
    radeon_kms_close(client);
    rkb_unreserve();   /* the last client gone: the window's back released on the server */
    WCHK(rkb_provider_window_layout(0, W, H, &again, &again_pitch) == 0 && again);   /* acquired afresh */
    rkb_unreserve();
#undef WCHK
    printf("window present %04x: a GL window's own DRI2 back by name, PRESENT_WINDOW = the server's copy through "
           "the visible boxes at the window's origin (covered part and outside unchanged), whole-window swap, "
           "refusals; c24: through the owner's layout and present_window_bo with the adapter's held frame (no "
           "frame, another object refused; the handle closed, the held back still copied) PASS\n", device);
    return 0;
}

/* fx-r300 c24 (design 21.41): the window drawable's GL client end to end
 * through the real shared DRM framework (drm.c) and the real Linux DRM
 * adapter (fx-gpuhist round 24/25), as the transport and
 * core/display_drawable.c drive them: its OPEN (window_open) reaches
 * kms_owner.c's layout and gets the window's own DRI2 back; the adapter
 * opens its primary file and the owner has the server authenticate it; the
 * client opens the back by name and records its frame with
 * CIUKI_DRM_IOCTL_PRESENT (the adapter holds the object); PRESENT_WINDOW
 * of the window's visible screen boxes reaches present_window_bo, then the
 * provider: the server copies the held back through the boxes. Pixels are
 * written through a second authenticated file on the same name (the test's
 * writer: the adapter's file has no CPU map service here). Entry points of
 * radeon_kms_drm_e2e.c: */
int rke_begin(void);
int rke_end(void);
int rke_open(int query, unsigned width, unsigned height, unsigned *back, unsigned *pitch);
int rke_gem_open(unsigned name, unsigned *handle, unsigned long long *size);
int rke_gem_close(unsigned handle);
int rke_present(unsigned handle, unsigned pitch, unsigned width, unsigned height);
int rke_present_window(int x, int y, const int (*box)[4], unsigned count);
int rke_carry(unsigned new_generation);   /* drm.c DRM_CARRY_*: */
enum { RKE_CARRY_NONE, RKE_CARRY_PARKED, RKE_CARRY_MOVED };
int rke_client(int *kept);
int rke_close(void);
unsigned rke_arena_uses(void);
void rkb_display_generation(unsigned generation);
static struct { struct radeon_kms_file *writer; struct linuxdrm_file *wlf; unsigned whandle, handle, back, pitch;
                unsigned long long wsize, woffset; int open; } wd;
static uint32_t wd_rows[200 * 120];
enum { WD_W = 200, WD_H = 120, WD_X = 100, WD_Y = 50 };
#define DCHK(c) do { if (!(c)) { fprintf(stderr, "drm window (%04x) line %d: %s\n", device, __LINE__, #c); \
    return __LINE__; } } while (0)
/* The writer's frame, then the swap through drm.c; every probe point of
 * the screen compared (visible boxes: the frame; covered, outside: as
 * before). */
static int wd_swap(unsigned device, unsigned frame, int boxes)
{
    for (unsigned y = 0; y < WD_H; y++) for (unsigned x = 0; x < WD_W; x++)
        wd_rows[y * WD_W + x] = ((x * 3u + frame * 0x31u) & 0xffu) << 16 | ((y * 5u + frame) & 0xffu) << 8 |
                                ((x ^ y ^ frame) & 0xffu);
    for (unsigned y = 0; y < WD_H; y++)
        DCHK(map_copy(wd.writer, wd.woffset, wd.wsize, y * wd.pitch, &wd_rows[y * WD_W], 0, WD_W * 4u) == 0);
    static const unsigned xs[] = {0, 99, 100, 101, 180, 219, 220, 250, 299, 300, 639};
    static const unsigned ys[] = {0, 49, 50, 51, 109, 110, 140, 169, 170, 479};
    enum { NX = sizeof(xs) / sizeof(xs[0]), NY = sizeof(ys) / sizeof(ys[0]) };
    uint32_t before[NX][NY];
    for (unsigned i = 0; i < NX; i++) for (unsigned j = 0; j < NY; j++) DCHK(!scanout_pixel(NULL, xs[i], ys[j], &before[i][j]));
    /* The top 60 rows whole, the left 120 columns of the bottom 60 (another
     * window covers the rest), or the whole window. */
    const int two[2][4] = {{WD_X, WD_Y, WD_X + WD_W, WD_Y + 60}, {WD_X, WD_Y + 60, WD_X + 120, WD_Y + WD_H}};
    const int whole[1][4] = {{WD_X, WD_Y, WD_X + WD_W, WD_Y + WD_H}};
    DCHK(rke_present(wd.handle, wd.pitch, WD_W, WD_H) == 0);
    int e = boxes == 2 ? rke_present_window(WD_X, WD_Y, two, 2) : rke_present_window(WD_X, WD_Y, whole, 1);
    if (e) fprintf(stderr, "drm window (%04x): PRESENT_WINDOW %d\n", device, e);
    DCHK(e == 0);
    for (unsigned i = 0; i < NX; i++) for (unsigned j = 0; j < NY; j++) {
        const unsigned x = xs[i], y = ys[j];
        const bool inside = x >= WD_X && x < WD_X + WD_W && y >= WD_Y && y < WD_Y + WD_H;
        const bool visible = inside && (boxes != 2 || y < WD_Y + 60 || x < WD_X + 120);
        uint32_t shown = 0;
        DCHK(!scanout_pixel(NULL, x, y, &shown));
        const uint32_t want = visible ? wd_rows[(y - WD_Y) * WD_W + (x - WD_X)] : before[i][j];
        if ((shown & 0xffffffu) != (want & 0xffffffu))
            fprintf(stderr, "drm window (%04x): (%u,%u) %s want %06x scanout %06x\n", device, x, y,
                    visible ? "visible" : inside ? "covered" : "outside", want & 0xffffffu, shown & 0xffffffu);
        DCHK((shown & 0xffffffu) == (want & 0xffffffu));
    }
    return 0;
}
/* Opens the window client through drm.c and the writer; one swap. */
static int wd_open(unsigned device, unsigned generation, unsigned frame)
{
    memset(&wd, 0, sizeof(wd));
    rkb_detach();
    rkb_reset_boot();
    DCHK(rkb_provider_attach(generation, 640, 480, 32, device) == 0);
    DCHK(rke_begin() == 0);
    struct rkb_provider_stats ps0, ps;
    rkb_provider_stats(&ps0);
    unsigned offers0 = 0, presents0 = 0, offers = 0, presents = 0;
    rkb_window_stats(&offers0, &presents0);
    unsigned back = 0, pitch = 0;
    /* QUERY plans the window's layout and acquires nothing; a window larger
     * than the screen is refused by drm.c before the owner. */
    DCHK(rke_open(1, WD_W, WD_H, &back, &pitch) == 0 && !back);
    DCHK(rke_open(0, 641, WD_H, &back, &pitch) == -22 && !rke_client(NULL));
    DCHK(rke_open(0, WD_W, WD_H, &wd.back, &wd.pitch) == 0 && wd.back && wd.pitch >= WD_W * 4u);
    wd.open = 1;
    rkb_provider_stats(&ps);
    rkb_window_stats(&offers, &presents);
    DCHK(ps.authentications == ps0.authentications + 1 && offers == offers0 + 1);   /* the adapter's primary file */
    unsigned long long size = 0;
    DCHK(rke_gem_open(wd.back, &wd.handle, &size) == 0 && wd.handle && size >= (unsigned long long)wd.pitch * WD_H);
    DCHK(radeon_kms_open_primary(CLIENT_B, &wd.writer) == 0);
    wd.wlf = radeon_kms_file_layer(wd.writer);
    DCHK(rkb_authenticate(wd.wlf) == 0);
    DCHK(rk_layer_gem_open(wd.wlf, wd.back, &wd.whandle, &wd.wsize) == 0 && rk_layer_gem_mmap(wd.wlf, wd.whandle, &wd.woffset) == 0);
    int r = wd_swap(device, frame, 2);
    if (r) return r;
    rkb_window_stats(&offers, &presents);
    DCHK(presents == presents0 + 1);
    return 0;
}
static int wd_close(unsigned device)
{
    if (!wd.open) return rke_end();
    if (wd.writer) {
        DCHK(rk_layer_gem_close(wd.wlf, wd.whandle) == 0);
        radeon_kms_close(wd.writer);
        wd.writer = NULL;
    }
    int e = rke_close();
    if (e) fprintf(stderr, "drm window (%04x): CLOSE %d\n", device, e);
    DCHK(e == 0 && !rke_client(NULL));
    wd.open = 0;
    e = rke_end();
    DCHK(e == 0);   /* the adapter's client record freed, the glue's table back */
    return 0;
}
int rk_window_drm(unsigned device, unsigned generation, unsigned frame);
int rk_window_drm(unsigned device, unsigned generation, unsigned frame)
{
    int r = wd_open(device, generation, frame);
    if (r) { wd_close(device); return r; }
    /* A whole-window swap; boxes outside the window refused by the adapter
     * before the owner; the handle closed while the record holds the back
     * (GEM_CLOSE through drm.c): the next swap still copies it. */
    r = wd_swap(device, frame + 1, 1);
    if (r) { wd_close(device); return r; }
    const int outside[1][4] = {{WD_X - 1, WD_Y, WD_X + 10, WD_Y + 10}};
    DCHK(rke_present_window(WD_X, WD_Y, outside, 1) == -22);
    DCHK(rke_gem_close(wd.handle) == 0);
    const int whole[1][4] = {{WD_X, WD_Y, WD_X + WD_W, WD_Y + WD_H}};
    for (unsigned y = 0; y < WD_H; y++) for (unsigned x = 0; x < WD_W; x++) wd_rows[y * WD_W + x] ^= 0x00a5a5a5u;
    for (unsigned y = 0; y < WD_H; y++)
        DCHK(map_copy(wd.writer, wd.woffset, wd.wsize, y * wd.pitch, &wd_rows[y * WD_W], 0, WD_W * 4u) == 0);
    DCHK(rke_present_window(WD_X, WD_Y, whole, 1) == 0);
    uint32_t shown = 0;
    DCHK(!scanout_pixel(NULL, WD_X + 7, WD_Y + 9, &shown) && (shown & 0xffffffu) == (wd_rows[9 * WD_W + 7] & 0xffffffu));
    DCHK(rke_arena_uses() > 0);
    r = wd_close(device);
    if (r) return r;
    /* The last client gone: drm.c's unreserve released the window's back on
     * the server (a new OPEN acquires afresh). */
    unsigned back = 0, pitch = 0;
    DCHK(rkb_provider_window_layout(0, WD_W, WD_H, &back, &pitch) == 0 && back);
    rkb_unreserve();
    printf("drm window %04x: drm.c + linuxdrm adapter + owner + server: QUERY plans nothing, OPEN gets the window's "
           "own back and an authenticated primary file, GEM_OPEN by name, PRESENT records, PRESENT_WINDOW through "
           "two boxes and the whole window (covered part and outside unchanged), a box outside refused, the handle "
           "closed and the held back still copied, CLOSE releases the back PASS\n", device);
    return 0;
}
/* fx-r300 c24 (lead decision 2, design 21.42): a full-screen client of the
 * present lease, through drm.c and the adapter, kept across a mode set
 * through the running server (RandR) as DRI2 keeps a client across
 * DRI2InvalidateBuffers: opened on the 1024x768 desktop's screen back;
 * after the server set 640x480 on the CRTC the carry keeps it (same
 * epoch), its PRESENT of the invalidated back answers ESTALE, BUFFERS at
 * 640x480 gives it a new back by name, and that frame reaches the CRTC
 * scanout. */
int rke_open_as(int query, int lease, unsigned width, unsigned height, unsigned *back, unsigned *pitch);
int rke_buffers(unsigned width, unsigned height, unsigned *back, unsigned *pitch);
void rkb_display_frame(unsigned generation, unsigned width, unsigned height);
void rkb_invalidation_stats(unsigned *invalidates, unsigned *stale_refusals);
static struct { struct radeon_kms_file *writer; struct linuxdrm_file *wlf; unsigned handle, whandle, back, pitch, width,
                height; unsigned long long wsize, woffset; unsigned invalidates0, stale0; int open; } inv;
static uint32_t inv_rows[2048];
#define ICHK(c) do { if (!(c)) { fprintf(stderr, "invalidate (%04x) line %d: %s\n", device, __LINE__, #c); \
    return __LINE__; } } while (0)
/* One frame through the writer and PRESENT of the client's handle; probe
 * points of the frame compared at the CRTC scanout. */
static int inv_frame(unsigned device, unsigned frame)
{
    for (unsigned y = 0; y < inv.height; y++) {
        for (unsigned x = 0; x < inv.width; x++)
            inv_rows[x] = ((x * 7u + frame) & 0xffu) << 16 | ((y * 3u + frame * 5u) & 0xffu) << 8 | ((x ^ y) & 0xffu);
        ICHK(map_copy(inv.writer, inv.woffset, inv.wsize, (unsigned long long)y * inv.pitch, inv_rows, 0, inv.width * 4u) == 0);
    }
    int e = rke_present(inv.handle, inv.pitch, inv.width, inv.height);
    if (e) fprintf(stderr, "invalidate (%04x): PRESENT %d\n", device, e);
    ICHK(e == 0);
    const unsigned xs[] = {0, 3, inv.width / 2, inv.width - 1}, ys[] = {0, 5, inv.height / 2, inv.height - 1};
    for (unsigned i = 0; i < 4; i++) for (unsigned j = 0; j < 4; j++) {
        uint32_t shown = 0, want = ((xs[i] * 7u + frame) & 0xffu) << 16 | ((ys[j] * 3u + frame * 5u) & 0xffu) << 8 |
                                    ((xs[i] ^ ys[j]) & 0xffu);
        ICHK(!scanout_pixel(NULL, xs[i], ys[j], &shown));
        if ((shown & 0xffffffu) != want)
            fprintf(stderr, "invalidate (%04x): (%u,%u) want %06x scanout %06x\n", device, xs[i], ys[j], want, shown & 0xffffffu);
        ICHK((shown & 0xffffffu) == want);
    }
    return 0;
}
static int inv_writer(unsigned device)
{
    if (inv.writer) {
        ICHK(rk_layer_gem_close(inv.wlf, inv.whandle) == 0);
        radeon_kms_close(inv.writer);
        inv.writer = NULL;
    }
    ICHK(radeon_kms_open_primary(CLIENT_B, &inv.writer) == 0);
    inv.wlf = radeon_kms_file_layer(inv.writer);
    ICHK(rkb_authenticate(inv.wlf) == 0);
    ICHK(rk_layer_gem_open(inv.wlf, inv.back, &inv.whandle, &inv.wsize) == 0);
    ICHK(rk_layer_gem_mmap(inv.wlf, inv.whandle, &inv.woffset) == 0);
    return 0;
}
static int inv_close(unsigned device)
{
    if (inv.writer) { rk_layer_gem_close(inv.wlf, inv.whandle); radeon_kms_close(inv.writer); inv.writer = NULL; }
    int e = inv.open ? rke_close() : 0;
    inv.open = 0;
    int r = rke_end();
    ICHK(!e && !r);
    return 0;
}
int rk_invalidate_open(unsigned device, unsigned generation, unsigned width, unsigned height);
int rk_invalidate_open(unsigned device, unsigned generation, unsigned width, unsigned height)
{
    memset(&inv, 0, sizeof(inv));
    rkb_detach();
    rkb_reset_boot();
    ICHK(rkb_provider_attach(generation, width, height, 32, device) == 0);
    ICHK(rke_begin() == 0);
    rkb_invalidation_stats(&inv.invalidates0, &inv.stale0);
    inv.width = width; inv.height = height;
    ICHK(rke_open_as(0, 1, width, height, &inv.back, &inv.pitch) == 0 && inv.back && inv.pitch >= width * 4u);
    inv.open = 1;
    unsigned long long size = 0;
    ICHK(rke_gem_open(inv.back, &inv.handle, &size) == 0 && inv.handle);
    int r = inv_writer(device);
    if (!r) r = inv_frame(device, 1);
    if (r) inv_close(device);
    return r;
}
int rk_invalidate_after(unsigned device, unsigned generation, unsigned width, unsigned height);
int rk_invalidate_after(unsigned device, unsigned generation, unsigned width, unsigned height)
{
    ICHK(inv.open);
    rkb_display_frame(generation, width, height);
    unsigned invalidates = 0, stale = 0;
    rkb_invalidation_stats(&invalidates, &stale);
    ICHK(invalidates == inv.invalidates0 + 1);
    /* Kept: the server's mode set kept the lease epoch, so the carry moves
     * the client (c23 closed it here). */
    int k = rke_carry(generation);
    if (k != RKE_CARRY_MOVED) fprintf(stderr, "invalidate (%04x): carry %d\n", device, k);
    ICHK(k == RKE_CARRY_MOVED && rke_client(NULL));
    /* The notification: the invalidated back's PRESENT answers ESTALE. */
    const unsigned old_handle = inv.handle, old_back = inv.back;
    ICHK(rke_present(old_handle, inv.pitch, inv.width, inv.height) == -116);
    rkb_invalidation_stats(&invalidates, &stale);
    ICHK(stale == inv.stale0 + 1);
    /* DRI2GetBuffers at the drawable's new size: a new back by name. */
    inv.width = width; inv.height = height;
    unsigned back = 0, pitch = 0;
    int e = rke_buffers(width, height, &back, &pitch);
    if (e) fprintf(stderr, "invalidate (%04x): BUFFERS %d\n", device, e);
    ICHK(e == 0 && back && back != old_back && pitch >= width * 4u);
    ICHK(rke_buffers(width + 1u, height, &back, &pitch) == -22);   /* beyond the screen: drm.c refuses */
    inv.back = back; inv.pitch = pitch;
    ICHK(rke_gem_close(old_handle) == 0);
    unsigned long long size = 0;
    ICHK(rke_gem_open(inv.back, &inv.handle, &size) == 0 && inv.handle && size >= (unsigned long long)pitch * height);
    int r = inv_writer(device);
    if (!r) r = inv_frame(device, 2);
    int c = inv_close(device);
    if (r) return r;
    if (c) return c;
    printf("invalidate %04x: a full-screen client through drm.c kept across the server's mode set (same epoch, "
           "carried), ESTALE for its invalidated back, BUFFERS at the new size gives a new back by name, its frame at "
           "the CRTC scanout PASS\n", device);
    return 0;
}
#undef ICHK

/* Kept across a hand-back (design 21.35/21.37 with the window of 21.36):
 * opened and swapped while attached; away: the carry parks it (the device
 * is with the firmware), its PRESENT_WINDOW waits (EAGAIN); after the
 * resume the carry moves it to the new generation and the same file and
 * handle swap again. */
int rk_window_drm_keep(unsigned device, unsigned generation, unsigned frame);
int rk_window_drm_keep(unsigned device, unsigned generation, unsigned frame)
{
    int r = wd_open(device, generation, frame);
    if (r) { wd_close(device); return r; }
    int kept = 0;
    DCHK(rke_client(&kept) && kept);
    return 0;
}
int rk_window_drm_keep_away(unsigned device, unsigned firmware_generation);
int rk_window_drm_keep_away(unsigned device, unsigned firmware_generation)
{
    DCHK(wd.open && rke_client(NULL));
    DCHK(rke_carry(firmware_generation) == RKE_CARRY_PARKED);
    int kept = 0;
    DCHK(rke_client(&kept) && kept);
    const int whole[1][4] = {{WD_X, WD_Y, WD_X + WD_W, WD_Y + WD_H}};
    DCHK(rke_present_window(WD_X, WD_Y, whole, 1) == -11);   /* EAGAIN: libdrm/opengl32 repeat it */
    DCHK(rke_present(wd.handle, wd.pitch, WD_W, WD_H) == 0);  /* the record is the adapter's alone */
    struct radeon_kms_status st;
    radeon_kms_status(&st);
    /* radeon_kms_status counts the module's own client files (the writer's);
     * the adapter's file is the layer's, kept by drm.c (rke_client above). */
    DCHK(st.frozen && st.clients == 1);
    return 0;
}
int rk_window_drm_keep_resume(unsigned device, unsigned generation, unsigned frame);
int rk_window_drm_keep_resume(unsigned device, unsigned generation, unsigned frame)
{
    DCHK(wd.open && rke_client(NULL));
    rkb_display_generation(generation);
    DCHK(rke_carry(generation) == RKE_CARRY_MOVED);
    int r = wd_swap(device, frame, 2);
    if (r) { wd_close(device); return r; }
    r = wd_close(device);
    if (r) return r;
    printf("drm window kept %04x: the window client's file kept across the hand-back, parked while away "
           "(PRESENT_WINDOW EAGAIN), moved to the new generation at the resume, the same file and handle swap "
           "through the server again PASS\n", device);
    return 0;
}
#undef DCHK

/* fx-r300 c22 (design 21.35): a 3D client kept across the worker's
 * hand-back to the firmware, as Linux keeps radeon.ko's clients across a VT
 * switch. rk_provider_keep opens it while the scanout is attached (the c21
 * path: whole-mode back, primary file authenticated by the server, back
 * opened by name, a frame presented); rk_provider_keep_away runs while the
 * module is frozen and the server off its VT: every request waits (EAGAIN,
 * libdrm's drmIoctl repeats it), nothing is closed; rk_provider_keep_resume
 * after the worker's resume: the same file and handle present a new frame
 * (or, after a server restart for another layout, get ENODEV: the back
 * died with its screen), then rk_provider_keep_close ends it. */
void rkb_display_generation(unsigned generation);
void rkb_provider_away_stats(int *away, unsigned *aways, unsigned *resumes, unsigned *refusals);
static struct { struct radeon_kms_file *client; struct linuxdrm_file *lf; unsigned handle, back, pitch;
                unsigned long long size, offset; } keep;
static uint32_t keep_rows[640 * 480];
#define KCHECK(c) do { if (!(c)) { fprintf(stderr, "kept client (%04x) line %d: %s\n", device, __LINE__, #c); \
    return __LINE__; } } while (0)
static int keep_frame(unsigned device, unsigned frame)
{
    for (unsigned y = 0; y < 480; y++) for (unsigned x = 0; x < 640; x++)
        keep_rows[y * 640 + x] = ((x * 7u + frame * 0x29u) & 0xffu) << 16 | ((y * 3u + frame) & 0xffu) << 8 |
                                 ((x + y * frame) & 0xffu);
    for (unsigned y = 0; y < 480; y++)
        KCHECK(map_copy(keep.client, keep.offset, keep.size, y * keep.pitch, &keep_rows[y * 640], 0, 640u * 4u) == 0);
    int e = rkb_present_back(keep.lf, keep.handle, keep.pitch, 640, 480, 4, keep.back);
    if (e) fprintf(stderr, "kept client (%04x): PRESENT %d\n", device, e);
    KCHECK(e == 0);
    static const unsigned xs[] = {0, 2, 63, 64, 333, 639}, ys[] = {0, 3, 31, 32, 251, 479};
    for (unsigned i = 0; i < 6; i++) for (unsigned j = 0; j < 6; j++) {
        uint32_t shown = 0;
        KCHECK(!scanout_pixel(NULL, xs[i], ys[j], &shown));
        if ((shown & 0xffffffu) != (keep_rows[ys[j] * 640 + xs[i]] & 0xffffffu))
            fprintf(stderr, "kept client (%04x): (%u,%u) frame %06x scanout %06x\n", device, xs[i], ys[j],
                    keep_rows[ys[j] * 640 + xs[i]] & 0xffffffu, shown & 0xffffffu);
        KCHECK((shown & 0xffffffu) == (keep_rows[ys[j] * 640 + xs[i]] & 0xffffffu));
    }
    return 0;
}
void rkb_lease(unsigned *epoch, unsigned *kept_stops, int *admitted);   /* c23 */
static unsigned keep_epoch;
int rk_provider_keep(unsigned device, unsigned generation, unsigned frame);
int rk_provider_keep(unsigned device, unsigned generation, unsigned frame)
{
    rkb_detach();
    rkb_reset_boot();
    memset(&keep, 0, sizeof(keep));
    KCHECK(rkb_provider_attach(generation, 640, 480, 32, device) == 0);
    KCHECK(rkb_back_layout(0, 640, 480, &keep.back, &keep.pitch) == 0 && keep.back && keep.pitch >= 640u * 4u);
    KCHECK(rkb_reserve() == 0);
    KCHECK(radeon_kms_open_primary(CLIENT_B, &keep.client) == 0);
    keep.lf = radeon_kms_file_layer(keep.client);
    KCHECK(rkb_authenticate(keep.lf) == 0);
    KCHECK(rk_layer_gem_open(keep.lf, keep.back, &keep.handle, &keep.size) == 0 && keep.handle);
    KCHECK(rk_layer_gem_mmap(keep.lf, keep.handle, &keep.offset) == 0);
    /* c23 (design 21.37): the provider answers a lease epoch, so the shared
     * 3D core keeps this client across the hand-back. */
    unsigned stops = 0; int admitted = 0;
    rkb_lease(&keep_epoch, &stops, &admitted);
    KCHECK(keep_epoch && keep_epoch != 0xffffffffu && admitted);
    return keep_frame(device, frame);
}
int rk_provider_keep_away(unsigned device);
int rk_provider_keep_away(unsigned device)
{
    int away = 0;
    unsigned aways = 0, resumes = 0, refusals = 0, refusals0;
    rkb_provider_away_stats(&away, &aways, &resumes, &refusals0);
    KCHECK(away && keep.client);
    struct radeon_kms_status st;
    radeon_kms_status(&st);
    KCHECK(st.frozen && st.clients == 1);   /* the kept client's file: nothing closed */
    /* Every request waits for the thaw (EAGAIN), the module's and the
     * server's alike; nothing reaches the device. */
    KCHECK(rkb_present_back(keep.lf, keep.handle, keep.pitch, 640, 480, 4, keep.back) == -11);
    unsigned long long offset = 0;
    KCHECK(rk_layer_gem_mmap(keep.lf, keep.handle, &offset) == -11);
    unsigned back = 0, pitch = 0;
    KCHECK(rkb_back_layout(0, 640, 480, &back, &pitch) == -11);
    KCHECK(rkb_authenticate(keep.lf) == -11);
    rkb_provider_away_stats(&away, &aways, &resumes, &refusals);
    KCHECK(away && refusals == refusals0 + 3);
    /* c23: the epoch holds while away; radeon2d's guest stop (the firmware
     * mode's 2D owner leaving before the return) keeps the provider's
     * service and its client. */
    unsigned epoch = 0, stops0 = 0, stops = 0; int admitted = 0;
    rkb_lease(&epoch, &stops0, &admitted);
    KCHECK(epoch == keep_epoch && admitted);
    KCHECK(rkb_stop() == 0);
    rkb_lease(&epoch, &stops, &admitted);
    KCHECK(epoch == keep_epoch && admitted && stops == stops0 + 1);
    radeon_kms_status(&st);
    KCHECK(st.frozen && st.clients == 1);
    /* fx-hostfail round 2 (design 21.35): DROP_MASTER needs no hardware, so
     * the frozen gate passes it to upstream drm_dropmaster_ioctl
     * (drm_auth.c 298-331) and its own answers apply. The kept client was
     * never master and this port grants no CAP_SYS_ADMIN (capable() is
     * false): drm_master_check_perm's -EACCES. The server dropped master at
     * LeaveVT, so a primary file opened now becomes master (drm_master_open);
     * its drop succeeds, and a second drop is CloseScreen's case after
     * LeaveVT: -EINVAL (no longer the current master). Every other DRM
     * request still waits for the thaw: SET_MASTER, CREATE_LEASE (so no
     * lessee is made while frozen; file_clone_open refuses one anyway). */
    KCHECK(rk_layer_drop_master(keep.lf) == -13);   /* -EACCES */
    struct radeon_kms_file *was_master = NULL;
    KCHECK(radeon_kms_open_primary(CLIENT_B, &was_master) == 0);
    struct linuxdrm_file *wlf = radeon_kms_file_layer(was_master);
    int dropped = rk_layer_drop_master(wlf), again = rk_layer_drop_master(wlf);
    int set = rk_layer_set_master(wlf), lease = rk_layer_create_lease(wlf), lease_kept = rk_layer_create_lease(keep.lf);
    radeon_kms_close(was_master);
    if (dropped || again != -22 || set != -11 || lease != -11 || lease_kept != -11)
        fprintf(stderr, "kept client (%04x): frozen DROP_MASTER %d/%d SET_MASTER %d CREATE_LEASE %d/%d\n", device,
                dropped, again, set, lease, lease_kept);
    KCHECK(dropped == 0 && again == -22 && set == -11 && lease == -11 && lease_kept == -11);
    radeon_kms_status(&st);
    KCHECK(st.frozen && st.clients == 1);
    return 0;
}
int rk_provider_keep_resume(unsigned device, unsigned generation, unsigned frame, int dead);
int rk_provider_keep_resume(unsigned device, unsigned generation, unsigned frame, int dead)
{
    int away = 1;
    unsigned aways = 0, resumes = 0, refusals = 0;
    rkb_provider_away_stats(&away, &aways, &resumes, &refusals);
    KCHECK(!away && resumes >= 1 && keep.client);
    rkb_display_generation(generation);
    /* c23: the same screen keeps the epoch (the core carries the client);
     * a new screen answers another one (the core ends it). */
    unsigned epoch = 0, stops = 0; int admitted = 0;
    rkb_lease(&epoch, &stops, &admitted);
    KCHECK(epoch && epoch != 0xffffffffu && admitted && (dead ? epoch != keep_epoch : epoch == keep_epoch));
    if (dead) {
        /* A new screen: the back this client imported went with the old. */
        KCHECK(rkb_present_back(keep.lf, keep.handle, keep.pitch, 640, 480, 4, keep.back) == -19);
        return 0;
    }
    return keep_frame(device, frame);
}
int rk_provider_keep_close(unsigned device);
int rk_provider_keep_close(unsigned device)
{
    if (!keep.client) return 0;
    int e = rk_layer_gem_close(keep.lf, keep.handle);
    radeon_kms_close(keep.client);
    keep.client = NULL;
    rkb_unreserve();
    KCHECK(e == 0);
    return 0;
}
#undef KCHECK

/* Continuation 18 (design 21.29): the module as the display's KMS provider
 * (radeon_kms/provider.c) on every board: the whole VRAM, the BIOS scratch
 * words given back, bus mastering off after the unload, ATI's own KMS
 * activation on it, and the refusals. The caller's register window and
 * on-demand aperture maps are the model's (vram_io_map: real aliases). */
static struct { int valid, quarantines; const char *reason; unsigned maps;
                struct { void *at; unsigned phys, bytes; } live[64]; } pvh;
static int pvh_valid(void *c) { (void)c; return pvh.valid; }
static void pvh_quarantine(void *c, const char *why) { (void)c; pvh.quarantines++; pvh.reason = why; }
static void *pvh_map(void *c, unsigned offset, unsigned bytes, int caching)
{
    (void)c;
    int wc = 0;
    void *v = vram_io_map(APER_BASE + offset, bytes, caching == LINUXDRM_CACHING_UC, &wc);
    if (!v) return NULL;
    for (unsigned i = 0; i < 64; i++) if (!pvh.live[i].at) {
        pvh.live[i].at = v; pvh.live[i].phys = APER_BASE + offset; pvh.live[i].bytes = bytes; pvh.maps++;
        return v;
    }
    vram_io_unmap(v, bytes);
    return NULL;
}
static void pvh_unmap(void *c, void *at, unsigned bytes)
{
    (void)c;
    for (unsigned i = 0; i < 64; i++) if (pvh.live[i].at == at) pvh.live[i].at = NULL;
    vram_io_unmap(at, bytes);
}
static int pvh_query(void *c, const void *at, unsigned bytes, unsigned long long *physical, int *applied)
{
    (void)c;
    for (unsigned i = 0; i < 64; i++) {
        uintptr_t first = (uintptr_t)pvh.live[i].at, a = (uintptr_t)at;
        if (!first || a < first || a - first >= pvh.live[i].bytes || bytes > pvh.live[i].bytes - (a - first)) continue;
        *physical = pvh.live[i].phys + (a - first);
        *applied = LINUXDRM_CACHING_WC;
        return 0;
    }
    return -2;
}
static struct radeon_kms_provider_host provider_host(unsigned device)
{
    return (struct radeon_kms_provider_host){
        .services = &services, .vendor = 0x1002, .device = device, .irq = 11, .aperture_base = APER_BASE,
        .aperture_bytes = VRAM_BYTES, .register_base = REG_BASE, .register_window = register_window,
        .register_bytes = REG_BYTES, .read = reg_read, .write = reg_write, .read8 = o_read8, .write8 = o_write8,
        .config = p_config, .rom = p_rom, .rom_release = p_rom_release, .io_map = pvh_map, .io_unmap = pvh_unmap,
        .io_query = pvh_query, .valid = pvh_valid, .quarantine = pvh_quarantine};
}
static void provider_board(const struct board *board)
{
    unsigned family = 0, flags = 0;
    rk_identify(board->device, &family, &flags);
    model_reset(board->device, board->bus, family);
    make_rom(board->atom);
    memset(&pvh, 0, sizeof(pvh));
    pvh.valid = 1;
    config_fail = 0;
    for (unsigned i = 0; i < 8; i++) m.reg[(0x10u + 4u * i) / 4] = 0x5c000000u | i;   /* the firmware's scratch */
}
static int scratch_back(void)
{
    for (unsigned i = 0; i < 8; i++) if (m.reg[(0x10u + 4u * i) / 4] != (0x5c000000u | i)) return 0;
    return 1;
}
/* Independent injection/observation for the activated worker test. The
 * actual fence timeout, ASIC reset, CP restart and display restoration
 * still run through the pinned Linux module; no success is synthesized. */
void rk_worker_gpu_hang(void) { m.cp_hung = 1; }
unsigned rk_worker_gpu_resets(void) { return m.soft_resets; }

static void test_provider_owner(void)
{
    CHECK(radeon_kms_unbind() == 0);   /* the harness's own binding: the provider binds its platform */
    const unsigned long long before = live_allocs;
    /* Refusals before anything is bound or touched. */
    struct radeon_kms_provider_host h = provider_host(0x4e44);
    CHECK(radeon_kms_provider_load(NULL) == -22);
    h.io_map = NULL;
    CHECK(radeon_kms_provider_load(&h) == -22);
    h = provider_host(0x7140);                          /* R500 remains outside this module's list. */
    CHECK(radeon_kms_provider_load(&h) == -95);
    provider_board(&boards[0]);
    h = provider_host(boards[0].device);
    pvh.valid = 0;
    CHECK(radeon_kms_provider_load(&h) == -19 && !strcmp(radeon_kms_provider_reason(), "register_mapping_invalid"));
    CHECK(radeon_kms_provider_state() == RADEON_KMS_PROVIDER_IDLE && !pvh.maps && !m.faults);
    /* The guest owner's binding excludes the provider. */
    CHECK(radeon_kms_bind(&platform) == 0);
    pvh.valid = 1;
    CHECK(radeon_kms_provider_load(&h) == -16 && radeon_kms_provider_state() == RADEON_KMS_PROVIDER_IDLE);
    CHECK(radeon_kms_unbind() == 0);
    unsigned tested_boards = 0;
    for (unsigned i = 0; i < sizeof(boards) / sizeof(boards[0]); i++) {
        const struct board *board = &boards[i];
        if (classic_only) {
            unsigned family = 0, flags = 0;
            CHECK(!rk_identify(board->device, &family, &flags));
            if (family >= CHIP_R300) continue;
        }
        tested_boards++;
        provider_board(board);
        h = provider_host(board->device);
        int e = radeon_kms_provider_load(&h);
        if (e) fprintf(stderr, "provider %04x: load %d reason=%s\n", board->device, e, radeon_kms_provider_reason());
        CHECK(!e && radeon_kms_provider_state() == RADEON_KMS_PROVIDER_LOADED);
        if (e) continue;
        struct linuxdrm_stats display_stats;
        linuxdrm_get_stats(radeon_kms_layer_device(), &display_stats);
        const unsigned warnings_before = display_stats.warns;
        int accounting = rk_display_pin_accounting();
        if (accounting) fprintf(stderr, "pin accounting failed at harness line %d\n", accounting);
        CHECK(!accounting);
        struct radeon_kms_status st;
        radeon_kms_status(&st);
        CHECK(st.loaded && st.accel_working && st.heap_first == 0 && st.heap_end == VRAM_BYTES);
        CHECK(radeon_kms_provider_load(&h) == -16);
        /* A live DRM file keeps the provider loaded; nothing changes. */
        int fd = radeon_kms_ddx_open(9100 + i, 60 + i);
        CHECK(fd > 0 && radeon_kms_provider_unload() == -16 && radeon_kms_provider_state() == RADEON_KMS_PROVIDER_LOADED);
        CHECK(!radeon_kms_ddx_close(fd) && !radeon_kms_ddx_end(60 + i));
        /* ATI's own KMS PreInit/ScreenInit, the accel ops and the server's
         * exit, on the provider (continuation 16 fixture). */
        rk_ddx_model_2d_state();
        unsigned faults_before = m.faults;
        ddc_reset();
        ddc_edid = ddc_crt();
        int activation = rk_ddx_activation(board->device, scanout_pixel, NULL);
        ddc_edid = NULL;
        if (activation) fprintf(stderr, "provider %04x: activation failed at fixture line %d\n", board->device, activation);
        CHECK(!activation && m.faults == faults_before);
        CHECK(!radeon_kms_provider_unload() && radeon_kms_provider_state() == RADEON_KMS_PROVIDER_IDLE);
        CHECK(scratch_back());                          /* the module's D9 restore (device.c) */
        CHECK(!(m.config[4] & 4));                      /* bus mastering off, read back */
        CHECK(!pvh.quarantines && !m.faults);
        for (unsigned j = 0; j < 64; j++) CHECK(!pvh.live[j].at);
        CHECK(radeon_kms_provider_unload() == 0);       /* idempotent when idle */
        /* Continuation 19: the worker's hand-over/hand-back cycles on the
         * same board (the display transaction's provider). */
        rk_ddx_model_2d_state();
        ddc_reset();
        ddc_edid = ddc_crt();
        unsigned family = 0, flags = 0;
        CHECK(!rk_identify(board->device, &family, &flags));
        int worker = rk_ddx_activation_worker(board->device, &h, scanout_pixel, NULL, family < CHIP_R300);
        ddc_edid = NULL;
        if (worker) fprintf(stderr, "provider %04x: worker failed at fixture line %d\n", board->device, worker);
        CHECK(!worker && radeon_kms_provider_state() == RADEON_KMS_PROVIDER_IDLE);
        CHECK(m.reg[CONFIG_MEMSIZE / 4] == VRAM_BYTES);
        linuxdrm_get_stats(NULL, &display_stats);
        CHECK(display_stats.warns == warnings_before);
        CHECK(scratch_back() && !(m.config[4] & 4) && !pvh.quarantines && !m.faults);
        for (unsigned j = 0; j < 64; j++) CHECK(!pvh.live[j].at);
    }
    CHECK(live_allocs == before);
    CHECK(radeon_kms_bind(&platform) == 0);
    printf("provider owner: whole-VRAM KMS provider on %u boards, ATI KMS activation on it, live-file refusal, "
           "BIOS scratch back, bus mastering off, guest exclusion and identity refusals, KMS scanout worker cycles PASS\n",
           tested_boards);
}

/* fx-radeonops final round: radeon_pm.c whole (PM_METHOD_PROFILE, the
 * pre-R600 path). A desktop COMBIOS board has one power state and no
 * files; a Mobility board with a PowerPlay table has the battery state and
 * the default, and the KMS provider's radeon_modeset_init ->
 * radeon_pm_late_init creates power_profile and power_method, which the
 * owner reads and writes through radeon_kms_device_file. Clock, voltage
 * GPIO, reduced-speed engine clock and PCIe lanes are the upstream
 * radeon_set_power_state/r100_pm_misc/rv370_set_pcie_lanes writes on the
 * model's registers; unload returns to the default (radeon_pm_fini_old). */
int linuxdrm_power_supply_is_system_supplied(void);
/* Linux errno values: ENOENT 2, E2BIG 7, EAGAIN 11, ENODEV 19, EINVAL 22, ENOSPC 28. */
static int pm_read(const char *name, char *out, size_t bytes) { return radeon_kms_device_file(name, NULL, out, bytes); }
static int pm_write(const char *name, const char *text) { return radeon_kms_device_file(name, text, NULL, 0); }
static void test_power_management(void)
{
    static char big[8192];
    char text[64];
    struct radeon_kms_status st;
    struct radeon_kms_params p = params();
    unsigned long long saved_first = platform.vram_heap_first, saved_end = platform.vram_heap_end;
    int line = rk_device_file_glue();
    if (line) fprintf(stderr, "device-file glue failed at harness line %d\n", line);
    CHECK(!line);
    /* power_supply_is_system_supplied through the layer: 0 only for 0. */
    ac_answer = 0; CHECK(linuxdrm_power_supply_is_system_supplied() == 0);
    ac_answer = 1; CHECK(linuxdrm_power_supply_is_system_supplied() == 1);
    ac_answer = 2; CHECK(linuxdrm_power_supply_is_system_supplied() == 1);
    ac_answer = -19; CHECK(linuxdrm_power_supply_is_system_supplied() == 1);
    ac_answer = 1;
    CHECK(pm_read("power_profile", text, sizeof(text)) == -19);   /* nothing loaded */
    CHECK(pm_read(NULL, text, sizeof(text)) == -22 && pm_read("power_profile", NULL, 4) == -22);
    p.kms_provider = 1;
    platform.vram_heap_first = 0;
    platform.vram_heap_end = VRAM_BYTES;
    CHECK(radeon_kms_unbind() == 0 && radeon_kms_bind(&platform) == 0);
    /* A desktop board: one state (the default), no file. */
    CHECK(!load_with(0x4e44, RK_BUS_AGP, 0, &p));
    radeon_kms_status(&st);
    CHECK(st.power_states == 1 && st.pm_method == 0 && st.pm_profile == 0 && st.current_sclk == COMBIOS_SCLK);
    CHECK(pm_read("power_profile", text, sizeof(text)) == -2 && pm_write("power_method", "dynpm") == -2);
    /* One state: the hand-back has no clock to return. */
    CHECK(radeon_kms_freeze() == 0 && radeon_kms_thaw() == 0);
    radeon_kms_status(&st);
    CHECK(st.freeze_default_clocks == 0 && st.current_sclk == COMBIOS_SCLK && !st.stolen_bytes);
    unload_and_check();
    platform.vram_heap_first = 0;   /* unload_and_check rebinds the harness platform */
    platform.vram_heap_end = VRAM_BYTES;
    CHECK(radeon_kms_unbind() == 0 && radeon_kms_bind(&platform) == 0);
    static const struct { unsigned device, bus, rev; } mobile[] = {
        {0x4e50, RK_BUS_AGP, 5},    /* RV350 Mobility 9600: GPIO voltage at +0x10 */
        {0x5462, RK_BUS_PCIE, 7},   /* RV380 Mobility X600: voltage table, four PCIe lanes */
        {0x4c59, RK_BUS_AGP, 5},    /* RV100 Mobility M6: the R100 ASIC table */
    };
    for (unsigned b = 0; b < sizeof(mobile) / sizeof(mobile[0]); b++) {
        const uint32_t gpio = 1u << PP_GPIO_BIT;
        bool pcie = mobile[b].bus == RK_BUS_PCIE;
        combios_powerplay = mobile[b].rev;
        int r = load_with(mobile[b].device, mobile[b].bus, 0, &p);
        CHECK(r == 0);
        if (r) { combios_powerplay = 0; continue; }
        radeon_kms_status(&st);
        CHECK(st.power_states == 2 && st.pm_method == 0 && st.pm_profile == 0 && st.pm_profile_index == 0);
        CHECK(st.current_sclk == COMBIOS_SCLK && st.current_mclk == COMBIOS_MCLK);
        CHECK(pm_read("power_method", text, sizeof(text)) == 8 && !strcmp(text, "profile\n"));
        CHECK(pm_read("power_profile", text, sizeof(text)) == 8 && !strcmp(text, "default\n"));
        CHECK(pm_read("power_profile", text, 8) == -28);
        CHECK(pm_read("power_dpm_state", text, sizeof(text)) == -2);
        /* low: the battery state (index 0, LOW_SH: no CRTC is active). */
        CHECK(pm_write("power_profile", "low") == 0);
        radeon_kms_status(&st);
        CHECK(st.pm_profile == 2 && st.pm_profile_index == 1 && st.current_sclk == PP_SCLK);
        CHECK(st.current_mclk == COMBIOS_MCLK);              /* set_memory_clock is NULL before R420 ATOM */
        CHECK(m.reg[PP_GPIO_REG / 4] & gpio);                /* the voltage drop, active high */
        CHECK(m.pll[0x35] & (1u << 16));                     /* SCLK_MORE_CNTL REDUCED_SPEED_SCLK_EN */
        if (pcie) CHECK((m.pcie[0xa2] & 7u) == 3u);          /* PCIE_LC_LINK_WIDTH x4 */
        uint32_t fb_low = m.pll[0x0a];                       /* M_SPLL_REF_FB_DIV */
        CHECK(pm_read("power_profile", text, sizeof(text)) == 4 && !strcmp(text, "low\n"));
        /* default, as echo writes it. */
        CHECK(pm_write("power_profile", "default\n") == 0);
        radeon_kms_status(&st);
        CHECK(st.pm_profile == 0 && st.pm_profile_index == 0 && st.current_sclk == COMBIOS_SCLK);
        CHECK(!(m.reg[PP_GPIO_REG / 4] & gpio) && !(m.pll[0x35] & (1u << 16)) && m.pll[0x0a] != fb_low);
        if (pcie) CHECK((m.pcie[0xa2] & 7u) == 6u);          /* x16 */
        /* auto asks the layer for the supply: MID on battery, HIGH on mains;
         * with no CRTC on, both pick the state for the display off. */
        unsigned asked = ac_questions;
        ac_answer = 0;
        CHECK(pm_write("power_profile", "auto") == 0);
        radeon_kms_status(&st);
        CHECK(st.pm_profile == 1 && st.pm_profile_index == 2 && st.current_sclk == PP_SCLK && ac_questions > asked);
        ac_answer = 1;
        CHECK(pm_write("power_profile", "auto") == 0);
        radeon_kms_status(&st);
        CHECK(st.pm_profile == 1 && st.pm_profile_index == 3 && st.current_sclk == PP_SCLK);
        /* Refusals: an unknown word (radeon_set_pm_profile), an empty write
         * (sysfs_kf_write: nothing reaches the store), a read-only access
         * the mode refuses, more than one kernfs page. */
        CHECK(pm_write("power_profile", "turbo") == -22);
        CHECK(pm_write("power_profile", "") == 0);
        memset(big, 'a', sizeof(big) - 1);
        CHECK(pm_write("power_profile", big) == -7);
        radeon_kms_status(&st);
        CHECK(st.pm_profile == 1);
        /* dynpm: no active CRTC, so DYNPM_STATE_MINIMUM and the lowest
         * state; a profile write is refused while it runs. */
        CHECK(pm_write("power_method", "dynpm") == 0);
        radeon_kms_status(&st);
        CHECK(st.pm_method == 1 && st.current_sclk == PP_SCLK);
        CHECK(pm_read("power_method", text, sizeof(text)) == 6 && !strcmp(text, "dynpm\n"));
        CHECK(pm_write("power_profile", "high") == -22);
        CHECK(pm_write("power_method", "turbo") == -22);
        CHECK(pm_write("power_method", "profile") == 0);
        CHECK(pm_write("power_profile", "default") == 0);
        radeon_kms_status(&st);
        CHECK(st.pm_method == 0 && st.pm_profile == 0 && st.current_sclk == COMBIOS_SCLK);
        /* The firmware hand-back: refused while frozen; the thaw re-posts
         * the chip (default clocks) and radeon_pm_resume_old applies the
         * profile again. */
        CHECK(pm_write("power_profile", "low") == 0);
        CHECK(m.reg[PP_GPIO_REG / 4] & gpio);
        CHECK(radeon_kms_freeze() == 0);
        /* Lead decision 2 (2026-12-19): the firmware gets the chip at the
         * default state (no voltage drop, no reduced SCLK, x16, the
         * default PLL divider); the user's profile stays chosen. */
        radeon_kms_status(&st);
        CHECK(st.frozen && st.freeze_default_clocks == 1 && st.pm_method == 0 && st.pm_profile == 2);
        CHECK(st.current_sclk == COMBIOS_SCLK && !(m.reg[PP_GPIO_REG / 4] & gpio) && !(m.pll[0x35] & (1u << 16)));
        CHECK(m.pll[0x0a] != fb_low);
        if (pcie) CHECK((m.pcie[0xa2] & 7u) == 6u);
        CHECK(pm_read("power_profile", text, sizeof(text)) == -11 && pm_write("power_profile", "high") == -11);
        CHECK(radeon_kms_thaw() == 0);
        radeon_kms_status(&st);
        CHECK(!st.frozen && st.pm_profile == 2 && st.current_sclk == PP_SCLK && (m.reg[PP_GPIO_REG / 4] & gpio));
        /* dynpm through the hand-back: default state for the firmware and
         * the method kept. No CRTC is active here, so dynpm sat in MINIMUM
         * before the freeze, and radeon_pm_suspend_old (radeon_pm.c
         * 1243-1253) changes only an ACTIVE state. The thaw then does what
         * Linux's does: radeon_pm_resume_old (1274-1309) makes the default
         * state current and radeon_pm_compute_clocks_old's no-CRTC branch
         * (1749-1757) changes nothing in MINIMUM, so the re-posted default
         * clocks stay until a CRTC turns on. */
        CHECK(pm_write("power_method", "dynpm") == 0);
        radeon_kms_status(&st);
        CHECK(st.pm_method == 1 && st.current_sclk == PP_SCLK);
        CHECK(radeon_kms_freeze() == 0);
        radeon_kms_status(&st);
        CHECK(st.frozen && st.freeze_default_clocks == 2 && st.pm_method == 1 && st.pm_profile == 2);
        CHECK(st.current_sclk == COMBIOS_SCLK && !(m.reg[PP_GPIO_REG / 4] & gpio) && !(m.pll[0x35] & (1u << 16)));
        if (pcie) CHECK((m.pcie[0xa2] & 7u) == 6u);
        CHECK(radeon_kms_thaw() == 0);
        radeon_kms_status(&st);
        CHECK(!st.frozen && st.pm_method == 1 && st.current_sclk == COMBIOS_SCLK && !(m.reg[PP_GPIO_REG / 4] & gpio));
        CHECK(pm_read("power_method", text, sizeof(text)) == 6 && !strcmp(text, "dynpm\n"));
        CHECK(pm_write("power_method", "profile") == 0);
        radeon_kms_status(&st);
        CHECK(st.pm_method == 0 && st.pm_profile == 2 && st.current_sclk == PP_SCLK);
        /* The default profile: nothing to change, still counted. */
        CHECK(pm_write("power_profile", "default") == 0);
        CHECK(radeon_kms_freeze() == 0 && radeon_kms_thaw() == 0);
        radeon_kms_status(&st);
        CHECK(st.freeze_default_clocks == 3 && st.pm_profile == 0 && st.current_sclk == COMBIOS_SCLK);
        CHECK(pm_write("power_profile", "low") == 0);
        /* Unload: radeon_pm_fini_old returns to the default state first. */
        unload_and_check();
        CHECK(!(m.reg[PP_GPIO_REG / 4] & gpio) && !(m.pll[0x35] & (1u << 16)));
        if (pcie) CHECK((m.pcie[0xa2] & 7u) == 6u);
        CHECK(pm_read("power_profile", text, sizeof(text)) == -19);
        CHECK(!m.faults);
        combios_powerplay = 0;
        platform.vram_heap_first = 0;
        platform.vram_heap_end = VRAM_BYTES;
        CHECK(radeon_kms_unbind() == 0 && radeon_kms_bind(&platform) == 0);
    }
    ac_answer = 1;
    platform.vram_heap_first = saved_first;
    platform.vram_heap_end = saved_end;
    CHECK(radeon_kms_unbind() == 0 && radeon_kms_bind(&platform) == 0);
    puts("power management: radeon_pm.c profile/dynpm methods, device files, AC source, freeze/thaw and unload "
         "on Mobility COMBIOS PowerPlay boards (AGP, PCIe, R100), desktop single state PASS");
}

static void test_display_provider(void)
{
    struct radeon_kms_params p = params();
    struct radeon_kms_file *primary = NULL, *render = NULL;
    unsigned crtcs = 0, encoders = 0, connectors = 0, a = 0, b = 0, c = 0;
    unsigned long long saved_first = platform.vram_heap_first, saved_end = platform.vram_heap_end;
    CHECK(p.kms_provider == 0);
    p.kms_provider = 1;
    platform.vram_heap_first = 4ull << 20;
    platform.vram_heap_end = 12ull << 20;
    CHECK(radeon_kms_unbind() == 0 && radeon_kms_bind(&platform) == 0);
    CHECK(load_with(0x4e48, RK_BUS_PCI, 0, &p) == -13); /* native owner's heap is never stolen */
    CHECK(!m.faults);
    platform.vram_heap_first = 0;
    platform.vram_heap_end = VRAM_BYTES;
    CHECK(radeon_kms_unbind() == 0 && radeon_kms_bind(&platform) == 0);
    /* A zero-based but truncated heap must also fail before TTM goes live. */
    platform.vram_heap_end = VRAM_BYTES / 2;
    CHECK(radeon_kms_unbind() == 0 && radeon_kms_bind(&platform) == 0);
    CHECK(load_with(0x4e48, RK_BUS_PCI, 0, &p) == -13);
    CHECK(!m.faults);
    platform.vram_heap_end = VRAM_BYTES;
    CHECK(radeon_kms_unbind() == 0 && radeon_kms_bind(&platform) == 0);
    /* Fail either CRTC record or gamma store, including the second CRTC
     * after the first is registered. Measure the platform request so the
     * test does not duplicate the shared allocator header's layout. */
    for (int gamma = 0; gamma <= 1; gamma++) {
        capture_alloc_bytes = true;
        CHECK(rk_display_probe_crtc_alloc(gamma) == 0);
        capture_alloc_bytes = false;
        for (unsigned failed = 1; failed <= 2; failed++) {
            unsigned long long before = live_allocs;
            fail_alloc_bytes = captured_alloc_bytes;
            fail_alloc_match = failed;
            fail_alloc_seen = 0;
            CHECK(load_with(0x4e48, RK_BUS_PCI, 0, &p) == -12);
            fail_alloc_bytes = 0;
            CHECK(fail_alloc_seen == failed);
            CHECK(!m.faults && live_allocs == before);
        }
    }
    /* Missing ATOM display metadata remains a real empty graph; this
     * negative case must not be hidden by the positive fixture below. */
    atom_display_tables = false;
    CHECK(!load_with(0x5549, RK_BUS_PCIE, 1, &p));
    CHECK(!rk_display_counts(&crtcs, &encoders, &connectors));
    CHECK(crtcs == 2 && !encoders && !connectors);
    CHECK(!radeon_kms_unload());
    atom_display_tables = true;
    for (unsigned i = 0; i < sizeof(boards)/sizeof(boards[0]); i++) {
        const struct board *board = &boards[i];
        int result = load_with(board->device, board->bus, board->atom, &p);
        CHECK(result == 0);
        if (result) continue;
        CHECK(rk_display_counts(&crtcs, &encoders, &connectors) == 0);
        unsigned family = 0, flags = 0;
        CHECK(!rk_identify(board->device, &family, &flags));
        CHECK(crtcs == ((flags & 0x00040000u) ? 1u : 2u)); /* RADEON_SINGLE_CRTC */
        if (!board->atom && family == CHIP_RV380 && (flags & 0x00010000u))
            CHECK(encoders == 1 && connectors == 1); /* explicitly declared external CRT */
        if (!i) {
            capture_alloc_bytes = true;
            CHECK(!rk_pid_probe_alloc());
            capture_alloc_bytes = false;
            fail_alloc_bytes = captured_alloc_bytes;
            fail_alloc_match = 1;
            fail_alloc_seen = 0;
            CHECK(radeon_kms_ddx_open(424242, 17) == -12);
            fail_alloc_bytes = 0;
            CHECK(fail_alloc_seen == 1);
        }
        int transport = rk_ddx_transport();
        if (transport) fprintf(stderr, "native DDX transport failed at harness line %d\n", transport);
        CHECK(!transport);
        int native = rk_ddx_libdrm();
        if (native) fprintf(stderr, "native libdrm failed at fixture line %d\n", native);
        CHECK(!native);
        /* Continuation 16: ATI's own KMS PreInit/ScreenInit on this module. */
        rk_ddx_model_2d_state();
        unsigned faults_before = m.faults;
        ddc_reset();
        ddc_edid = ddc_crt();
        int activation = rk_ddx_activation(board->device, scanout_pixel, NULL);
        ddc_edid = NULL;
        if (activation) fprintf(stderr, "activation failed at fixture line %d\n", activation);
        CHECK(!activation && m.faults == faults_before);
        /* COMBIOS uses the generic table; ATOM parses the synthetic 1.1
         * metadata above. No fake connector/encoder provider is installed. */
        CHECK(encoders && connectors);
        if (board->atom) CHECK(encoders == 2 && connectors == 2);
        CHECK(radeon_kms_open_primary(CLIENT_A, &primary) == 0);
        CHECK(radeon_kms_open(CLIENT_B, &render) == 0);
        CHECK(rk_display_resources(primary, &a, &b, &c) == 0);
        CHECK(a == crtcs && b == encoders && c == connectors);
        CHECK(rk_display_resources(render, &a, &b, &c) == -13);
        CHECK(rk_gem_flink(render, 1) == -13); /* render-node names remain forbidden */
        struct radeon_kms_file *other = NULL;
        CHECK(radeon_kms_open_primary(CLIENT_B, &other) == 0);
        CHECK(rk_display_disable(other) == -13);
        CHECK(rk_display_master(primary, 0) == 0);
        CHECK(rk_display_disable(primary) == -13);
        /* Linux permits the former master to reacquire without granting
         * CAP_SYS_ADMIN to unrelated clients. Preserve that boundary. */
        CHECK(rk_display_master(other, 1) == -13);
        CHECK(rk_display_master(primary, 1) == 0);
        /* Continuation 17: "coherent" on the R4xx ATOM boards' legacy TMDS
         * encoders leaves their PLL table intact (listed patch 0003). */
        unsigned coherent_legacy = 0, coherent_atom = 0;
        int coherent = rk_display_coherent(primary, &coherent_legacy, &coherent_atom);
        if (coherent) fprintf(stderr, "coherent property failed at harness line %d\n", coherent);
        CHECK(!coherent);
        if (board->atom) CHECK(coherent_legacy >= 1 && !coherent_atom);
        else CHECK(!coherent_legacy && !coherent_atom);
        CHECK(rk_display_disable(primary) == 0);
        CHECK(rk_display_disable(render) == -13);
        radeon_kms_close(other);
        radeon_kms_close(render);
        radeon_kms_close(primary);
        CHECK(!m.faults);
        unload_and_check();
    }
    platform.vram_heap_first = saved_first;
    platform.vram_heap_end = saved_end;
    CHECK(radeon_kms_unbind() == 0 && radeon_kms_bind(&platform) == 0);
    puts("display: upstream KMS graph, primary resources, render refusal, whole-VRAM ownership and teardown PASS");
}

/* ---- fx-radeonops round after the final round: RS100/RS200/RS300 (row 4) ----
 * Lead decision 2026-12-19: the IGPs run as Linux radeon runs them (VRAM
 * from NB_TOM, the GART on the host bridge or the PCI GART); the NB_TOM
 * range must lie in an E820-reserved or top-of-memory range, else the bind
 * is refused with a record. Boot maps of the modelled 256 MiB machine. */
#define E820_N(a) ((uint32_t)(sizeof(a) / sizeof((a)[0])))
static const struct ciuki_e820 igp_map_reserved[] = {
    {0, 0x9fc00, 1, 1}, {0x9fc00, 0x400, 2, 1}, {0xe0000, 0x20000, 2, 1},
    {0x100000, IGP_STOLEN - 0x10000 - 0x100000, 1, 1}, {IGP_STOLEN - 0x10000, 0xf000, 3, 1},
    {IGP_STOLEN - 0x1000, 0x1000, 4, 1}, {IGP_STOLEN, VRAM_BYTES, 2, 1}, {0xfec00000u, 0x1000, 2, 1},
};
static const struct ciuki_e820 igp_map_unlisted[] = {   /* the BIOS left the frame buffer out of the map */
    {0, 0x9fc00, 1, 1}, {0x100000, IGP_STOLEN - 0x10000 - 0x100000, 1, 1}, {IGP_STOLEN - 0x10000, 0x10000, 4, 1},
};
static const struct ciuki_e820 igp_map_ram[] = {        /* the frame buffer listed as RAM the PMM would lend */
    {0, 0x9fc00, 1, 1}, {0x100000, IGP_STOLEN + VRAM_BYTES - 0x100000, 1, 1},
};
static const struct ciuki_e820 igp_map_acpi[] = {       /* ACPI NVS inside the NB_TOM range */
    {0x100000, IGP_STOLEN - 0x100000, 1, 1}, {IGP_STOLEN, VRAM_BYTES - 0x10000, 2, 1},
    {IGP_STOLEN + VRAM_BYTES - 0x10000, 0x10000, 4, 1},
};
static void igp_expect_refused(unsigned device, unsigned bus, int error, const char *reason)
{
    stolen_questions = 0;
    log_reset();
    CHECK(load(device, bus, 0) == error);
    struct radeon_kms_status st;
    radeon_kms_status(&st);
    CHECK(!st.loaded && !st.stolen_bytes);
    /* Refused before the bind: no ring, no GART, no memory of the device. */
    CHECK(m.ring_packets == 0 && m.me_words == 0 && dma_live() == 0 && firmware_live == 0 && agp_live() == 0 &&
          !irq.attached);
    CHECK(m.reg[MC_FB_LOCATION / 4] == IGP_NB_TOM);
    CHECK(log_seen("[3d] radeon-kms igp refused") && log_seen(reason));
    if (!log_seen(reason)) fprintf(stderr, "  igp refusal: wanted %s in\n%s\n", reason, log_tail);
    CHECK(radeon_kms_unbind() == 0 && radeon_kms_bind(&platform) == 0);
}
static void test_igp(void)
{
    static const struct { unsigned device, bus; const char *name; } igps[] = {
        {0x4137, RK_BUS_AGP, "RS200 (IGP 340), AGP"}, {0x5834, RK_BUS_PCI, "RS300 (IGP 9100), PCI GART"},
        {0x7834, RK_BUS_AGP, "RS350 (IGP 9100, NEW_MEMMAP), AGP"}, {0x4336, RK_BUS_PCI, "RS100 (IGP 320M), PCI GART"},
    };
    char line[160];
    for (unsigned i = 0; i < sizeof(igps) / sizeof(igps[0]); i++) {
        boot_e820 = igp_map_reserved; boot_e820_count = E820_N(igp_map_reserved);
        stolen_questions = 0;
        log_reset();
        int r = load(igps[i].device, igps[i].bus, 0);
        CHECK(r == 0);
        if (r) { fprintf(stderr, "  igp %s: load %d\n%s\n", igps[i].name, r, log_tail); continue; }
        struct radeon_kms_status st;
        struct rk_status s;
        radeon_kms_status(&st);
        CHECK(rk_status(&s) == 0);
        CHECK(st.loaded && st.accel_working && !st.quarantined && s.ring_ready);
        CHECK(stolen_questions == 1 && st.stolen_base == IGP_STOLEN && st.stolen_bytes == VRAM_BYTES);
        /* r100_vram_init_sizes/r100_mc_init: the NB_TOM range is the VRAM,
         * at its system address; r100_mc_program kept MC_FB_LOCATION on it. */
        CHECK(st.vram_bytes == VRAM_BYTES && s.vram_start == IGP_STOLEN && s.vram_end == IGP_STOLEN + VRAM_BYTES - 1u);
        CHECK(m.reg[MC_FB_LOCATION / 4] == IGP_NB_TOM && m.reg[CONFIG_MEMSIZE / 4] == VRAM_BYTES);
        CHECK(m.reg[NB_TOM_REG / 4] == IGP_NB_TOM);
        CHECK(!!(s.flags & RADEON_IS_IGP));
        CHECK(m.ring_packets > 20 && m.ib_runs >= 1 && m.unmapped == 0 && s.last_fence_seq >= 1);
        CHECK(s.ring_gpu >= s.gtt_start && s.ring_gpu < s.gtt_end);
        snprintf(line, sizeof(line), "[linuxdrm] stolen memory accepted module=radeon base=0x%x bytes=%u class=e820_reserved",
                 IGP_STOLEN, VRAM_BYTES);
        CHECK(log_seen(line) && log_seen("[3d] radeon-kms igp stolen memory"));
        /* Review r2 finding 4: the first successful IGP load of the boot
         * reads NB_TOM once more after the bind; later loads do not. */
        snprintf(line, sizeof(line), "[3d] radeon-kms igp nb_tom after load=0x%08x proved=0x%08x changed=0",
                 IGP_NB_TOM, IGP_NB_TOM);
        if (!i) CHECK(log_seen(line));
        else CHECK(!log_seen("[3d] radeon-kms igp nb_tom after load"));
        if (igps[i].bus == RK_BUS_AGP) CHECK(nb_tom_writes >= 1);   /* r100_mc_program's AGP_BASE_2 (family > RV200) */
        printf("igp %s: NB_TOM range [%#x, %#x) proved reserved, ring %#llx in GTT [%#llx, %#llx] PASS\n",
               igps[i].name, IGP_STOLEN, IGP_STOLEN + VRAM_BYTES, s.ring_gpu, s.gtt_start, s.gtt_end);
        unload_and_check();
    }
    /* Provider mode, the kernel's IGP path (radeon2d nominates the KMS
     * provider): the heap is the whole VRAM, which for an IGP is the NB_TOM
     * size; a freeze and thaw re-run r100_startup on the proved range. */
    struct radeon_kms_params pp = params();
    pp.kms_provider = 1;
    platform.vram_heap_first = 0;
    platform.vram_heap_end = VRAM_BYTES;
    CHECK(radeon_kms_unbind() == 0 && radeon_kms_bind(&platform) == 0);
    CHECK(!load_with(0x4137, RK_BUS_AGP, 0, &pp));
    stolen_questions = 0;
    int fr = radeon_kms_freeze(), th = radeon_kms_thaw();
    CHECK(fr == 0 && th == 0);
    if (fr || th) fprintf(stderr, "  igp freeze %d thaw %d\n%s\n", fr, th, log_tail);
    struct radeon_kms_status pst;
    radeon_kms_status(&pst);
    CHECK(pst.loaded && pst.accel_working && pst.freezes == 1 && pst.thaws == 1 && stolen_questions == 0);
    CHECK(m.reg[MC_FB_LOCATION / 4] == IGP_NB_TOM && pst.stolen_base == IGP_STOLEN);
    unload_and_check();
    /* A heap other than the NB_TOM size (the firmware's VBE memory size
     * disagreeing with NB_TOM) is refused before the bind. */
    platform.vram_heap_end = VRAM_BYTES / 2;
    CHECK(radeon_kms_unbind() == 0 && radeon_kms_bind(&platform) == 0);
    log_reset();
    CHECK(load_with(0x4137, RK_BUS_AGP, 0, &pp) == -13);
    radeon_kms_status(&pst);
    CHECK(!pst.loaded && log_seen("reason=vram_size") && dma_live() == 0 && firmware_live == 0);
    platform.vram_heap_first = platform.vram_heap_end = 0;
    CHECK(radeon_kms_unbind() == 0 && radeon_kms_bind(&platform) == 0);
    /* Top of memory: the BIOS left the range out of the map. */
    boot_e820 = igp_map_unlisted; boot_e820_count = E820_N(igp_map_unlisted);
    log_reset();
    CHECK(load(0x4137, RK_BUS_AGP, 0) == 0);
    CHECK(log_seen("class=top_of_memory"));
    unload_and_check();
    /* Non-matching maps: the bind is refused before any device access. */
    boot_e820 = igp_map_ram; boot_e820_count = E820_N(igp_map_ram);
    igp_expect_refused(0x4137, RK_BUS_AGP, -13, "reason=e820_ram");
    CHECK(stolen_questions == 1 && log_seen("reason=stolen_memory error=-13"));
    boot_e820 = igp_map_acpi; boot_e820_count = E820_N(igp_map_acpi);
    igp_expect_refused(0x5834, RK_BUS_PCI, -13, "reason=e820_firmware");
    boot_e820 = NULL; boot_e820_count = 0;
    igp_expect_refused(0x4137, RK_BUS_AGP, -13, "reason=no_e820");
    boot_e820 = igp_map_reserved; boot_e820_count = E820_N(igp_map_reserved);
    /* An NB_TOM whose top lies below its start, and an unreadable one. */
    igp_nb_tom = 0x0c000fffu;
    igp_expect_refused(0x4137, RK_BUS_AGP, -19, "reason=nb_tom_invalid");
    CHECK(stolen_questions == 0);
    igp_nb_tom = 0xffffffffu;
    igp_expect_refused(0x4137, RK_BUS_AGP, -19, "reason=nb_tom_invalid");
    igp_nb_tom = IGP_NB_TOM;
    /* If NB_TOM took r100_mc_program's AGP_BASE_2 write, the next load of
     * the boot reads another value than the proved one: refused. */
    nb_tom_writable = true;
    CHECK(load(0x4237, RK_BUS_AGP, 0) == 0);
    uint32_t left = m.reg[NB_TOM_REG / 4];
    CHECK(left != IGP_NB_TOM);
    unload_and_check();
    igp_nb_tom = left;
    igp_expect_refused(0x4237, RK_BUS_AGP, -19, "reason=nb_tom_changed");
    igp_nb_tom = IGP_NB_TOM;
    nb_tom_writable = false;
    CHECK(load(0x4237, RK_BUS_AGP, 0) == 0);   /* the proved value again */
    unload_and_check();
    boot_e820 = NULL; boot_e820_count = 0;
    printf("igp refusals: E820 RAM, ACPI inside, no map, invalid NB_TOM, NB_TOM changed "
           "since the proved load, provider heap other than the NB_TOM size; top of memory "
           "accepted; provider freeze/thaw keeps the proved range PASS\n");
}

int main(int argc, char **argv)
{
    verbose = argc > 1 && !strcmp(argv[1], "-v");
    setvbuf(stdout, NULL, _IONBF, 0);
    /* Round 7: the model's VRAM is a shared memory object, so radeon2d's
     * on-demand aperture mappings (kms_vram.c; round 8: the kernel's
     * freeable ioremap) map real aliases of it, as the kernel maps BAR0
     * pages (vram_io_map below). */
    vram_fd = memfd_create("radeon-kms-vram", 0);
    if (vram_fd < 0 || ftruncate(vram_fd, VRAM_BYTES)) return 2;
    dma_fd = memfd_create("radeon-kms-dma", 0);
    if (dma_fd < 0) return 2;
    m.vram = mmap(NULL, VRAM_BYTES, PROT_READ | PROT_WRITE, MAP_SHARED, vram_fd, 0);
    if (m.vram == MAP_FAILED) m.vram = NULL;
    if (!m.vram) return 2;
    r3d = r3d_create();
    r1d = r1d_create();
    if (!r3d || !r1d) return 2;
    platform.aperture_window = m.vram;
    services.log = p_log;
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
    /* test_radeon_kms.py passes -t arguments: -tdisplay selects the display
     * provider/libdrm/activation tiers; -tclassic selects connected classic
     * provider boards alone for fragment-state iteration; -tpm the
     * power-management test (fx-radeonops final round). None changes the
     * default complete suite or the production module's options. */
    bool display_only = false, diagnostics_only = false, pm_only = false, igp_only = false;
    for (int i = 1; i < argc; i++) {
        display_only |= !strcmp(argv[i], "-tdisplay");
        classic_only |= !strcmp(argv[i], "-tclassic");
        diagnostics_only |= !strcmp(argv[i], "-tdiagnostics");
        pm_only |= !strcmp(argv[i], "-tpm");
        igp_only |= !strcmp(argv[i], "-tigp");   /* fx-radeonops row 4: the IGP tests alone */
    }
    if (diagnostics_only) { test_diagnostics(); goto done; }
    if (pm_only) { test_power_management(); goto done; }
    if (igp_only) { test_identity(); test_igp(); goto done; }
    if (classic_only) goto provider;
    if (display_only) goto display;
    test_dma_views();
    test_identity();
    /* Before the bring-up loop: the IGP checks read the layer's records,
     * of which a process gets LDRM_RECORDS (512, linuxdrm/port.h); the
     * loop's boards use them up. */
    test_igp();
    for (unsigned i = 0; i < sizeof(boards) / sizeof(boards[0]); i++) test_bringup(&boards[i]);
    test_classic_agp();
    test_gem(&boards[3]); /* RV380, PCIE GART */
    test_gem(&boards[4]); /* R420 AGP board on the PCI GART */
    test_gem(&boards[6]); /* RV410, ATOM */
    test_eviction();
    test_irq();
    test_gartsize();
    test_diagnostics();
    test_reset();
    test_replay();
    test_ddx_copy_stream();
    test_triangle("tests/host/radeon_kms_r300_triangle.cs", "3D_DRAW_IMMD_2");
    test_triangle("tests/host/radeon_kms_r300_triangle_vbuf.cs", "3D_LOAD_VBPNTR + 3D_DRAW_VBUF_2");
    test_present();
    test_present_lockup();
    test_agp();
    test_agp_default();
    test_userptr();
    test_owner();
    test_owner_round5();
    /* round 6 first: test_backend's lost device keeps the backend's 3D off
     * for the rest of this process (for the boot, as in the kernel) */
    test_backend_vram();
    test_backend_marker();
    test_mc_top();
    test_agp_durable();
    test_backend();
    test_r4xx();
    test_failures();
    test_power_management();
display:
    test_pll_deadlines();
    test_display_provider();
provider:
    test_provider_owner();
done:
    CHECK(radeon_kms_unbind() == 0);
    CHECK(live_allocs == layer_allocs);
    CHECK(rk_trap_failures == 0);
    if (live_allocs != layer_allocs)
        fprintf(stderr, "  %llu allocations still live (layer boot state %llu)\n", live_allocs, layer_allocs);
    munmap(m.vram, VRAM_BYTES);
    close(vram_fd);
    for (unsigned i = 0; i < 128; i++) CHECK(!dma_views[i].address);
    close(dma_fd);
    r3d_destroy(r3d);
    r1d_destroy(r1d);
    if (failures) { fprintf(stderr, "radeon_kms_cp_test: %d failure(s)\n", failures); return 1; }
    printf("radeon_kms_cp_test: PASS\n");
    return 0;
}
