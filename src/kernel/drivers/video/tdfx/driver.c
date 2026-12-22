/* 3dfx Banshee / Velocity / Voodoo3 / Voodoo4 / Voodoo5: CiukiOS display
 * driver on the X.Org xf86-video-tdfx 1.5.0 DDX (fx-gap61, lane tdfxddx;
 * AGENTS.md driver method rule 3). SPDX-License-Identifier: GPL-2.0-only
 *
 * Platform glue only: PCI identity, resource leases and mappings, the
 * activation marker, quarantine, the owner record of the 3D/Mesa tdfx port
 * (struct tdfx_engine) and the display service's mode-provider transaction.
 * Every register is programmed by the upstream driver in
 * third_party/xf86-video-tdfx-1.5.0 (see ddx.h for the event mapping and
 * docs/design/tdfx-ddx-port.md for the port). At boot the firmware's mode
 * stays on the screen (tdfx_port_attach); only an application mode change
 * programs a mode, and LeaveVT gives the firmware's registers back.
 * 3D: the Mesa 7.11.2 tdfx driver over the Linux tdfx DRM module and the
 * f7-28 owner (tdfx3d_owner.c, mesa_platform.c) borrow the DDX's command
 * FIFO through engine.fifo_release/fifo_reclaim.
 * fx-tdfxops: the board binding reserves and relocates slave decodes through
 * Glide's original mapSlavePhysical, with assignment rollback on stop.
 * Mesa's virtual DRI screen submits to independently owned dies and resolves
 * their split scanlines without changing the desktop's mode. */
#include "../pixel_diagnostic.h"
#include "../accel_recovery.h"
#include <ciuki/kernel.h>
#include <ciuki/system_settings.h>
#include <ciuki/cpu.h>
#include <ciuki/display.h>
#include <ciuki/display_driver.h>
#include <ciuki/dos_video_modes.h>
#include <ciuki/hw_delay.h>
#include <ciuki/mm.h>
#include <ciuki/mtrr.h>
#include <ciuki/registry.h>
#include <ciuki/swdib.h>
#include <ciuki/timing.h>
#include <ciuki/vga_ports.h>
#include "../../../fs/vfs.h"
#include "../../../fs/vfs_table_pages.h"
#include "engine.h"
#include "ddx.h"
#include "tdfx3d.h"
#include "registers.h"
#include "../resident_heap.h"
static struct resident_heap resident;
#include "../../../../../third_party/glide3x/ciuki/napalm.h"

static const struct render3d_family render_family = {
    .status=R3D_UNQUALIFIED, .potential_units=2, .potential_texture_size=2048,
    .backend=tdfx3d_backend
};

enum { C_REGS, C_IO, C_COLOUR, C_MONO, C_TOP, C_VGA, C_SLAVE1, C_SLAVE2, C_SLAVE3,
       C_SLAVE_FB, C_SLAVE_FB2, C_SLAVE_FB3, NCLAIMS };
#define IO_BYTES 256u
#define VGA_BYTES 0x10000u
#define TDFXIOMAPSIZE 0x2000000u /* tdfxdefs.h: the register mapping TDFXMapMem asks for */
static struct tdfx_engine engine = {.cpu_safe = true, .reason = "pending"};
static struct tdfx_ddx ddx;
static struct tdfx_arena arena;
static struct xddx_pci xpci;
static struct tdfx_layout layout;
static const struct pci_func *adopted;
static uint32_t vram;
static int claims[NCLAIMS] = {-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1};
static gen_t generations[NCLAIMS];
static void *windows[NCLAIMS];          /* reserved once: stable addresses */
static volatile uint8_t *mapped[NCLAIMS];
static uint32_t window_bytes[NCLAIMS] = {TDFX_MMIO_BYTES, 0, 0, 0, TDFX_PORT_TOP_BYTES, VGA_BYTES,
    TDFX_MMIO_BYTES + 4096u, TDFX_MMIO_BYTES + 4096u, TDFX_MMIO_BYTES + 4096u,
    32u << 20, 32u << 20, 32u << 20};
static int board_release(void);
static int board_idle(struct tdfx_engine *);
static int board_sli_begin(struct tdfx_engine *);
static int board_sli_end(struct tdfx_engine *);
static bool acquired, vga_window, authorized, blocked;
static struct vfs *render_vfs;
static struct vfs_table *marker_table; /* lowmem2: NORMAL pages while open (vfs_table_pages.h) */
static unsigned dropped_ports, logs;
static const char *rom_reason = "none";
static unsigned rom_bytes;
static const struct display_match matches[] = {
    {0x121a, 0x0003, 3, 255}, {0x121a, 0x0004, 3, 255}, {0x121a, 0x0005, 3, 255},
    {0x121a, 0x0007, 3, 255}, {0x121a, 0x0009, 3, 255},
};

/* ---- hardware access (host tests substitute the chip model) ---- */
#ifdef TDFX_HOST
extern uint32_t tdfx_host_config(const struct pci_func *, unsigned);
extern int tdfx_host_config_write(const struct pci_func *, unsigned, uint32_t);
extern uint32_t tdfx_host_mmio_read(uint32_t, unsigned);
extern void tdfx_host_mmio_write(uint32_t, unsigned, uint32_t);
extern uint32_t tdfx_host_port_in(uint16_t, unsigned);
extern void tdfx_host_port_out(uint16_t, unsigned, uint32_t);
extern uint64_t tdfx_host_now(void);
extern void tdfx_host_delay(unsigned);
extern const volatile uint8_t *tdfx_host_bios(void);
#define pci_config tdfx_host_config
#define pci_store tdfx_host_config_write
static uint32_t mmio_read(uint32_t offset, unsigned width) { return mapped[C_REGS] ? tdfx_host_mmio_read(offset, width) : UINT32_MAX; }
static void mmio_write(uint32_t offset, unsigned width, uint32_t value) { if (mapped[C_REGS]) tdfx_host_mmio_write(offset, width, value); }
#define port_read tdfx_host_port_in
#define port_write tdfx_host_port_out
#define clock_us tdfx_host_now
#define wait_us tdfx_host_delay
#define VIDEO_BIOS tdfx_host_bios()
#else
static uint32_t pci_config(const struct pci_func *p, unsigned offset)
{
    uint32_t f = irq_save();
    outl(0xcf8, 0x80000000u | ((uint32_t)p->bus << 16) | ((uint32_t)p->dev << 11) | ((uint32_t)p->fn << 8) | (offset & 0xfcu));
    uint32_t value = inl(0xcfc);
    irq_restore(f);
    return value;
}
static int pci_store(const struct pci_func *p, unsigned offset, uint32_t value)
{
    uint32_t f = irq_save();
    outl(0xcf8, 0x80000000u | ((uint32_t)p->bus << 16) | ((uint32_t)p->dev << 11) |
         ((uint32_t)p->fn << 8) | offset);
    /* COMMAND shares its dword with W1C STATUS. Never acknowledge STATUS
     * as a side effect of moving the slave's decode. */
    if (offset == 4) cpu_outw(0xcfc, (uint16_t)value);
    else outl(0xcfc, value);
    irq_restore(f);
    /* BAR type bits and cfgInitEnable's low FabID byte are read-only.
     * Upstream writes an address/control word, without reproducing them. */
    uint32_t mask = offset == 4 ? 0xffffu : offset == 0x40 ? 0x7fffff00u :
        (offset == 0x10 || offset == 0x14) ? ~15u : offset == 0x18 ? ~3u : UINT32_MAX;
    return (pci_config(p, offset) & mask) == (value & mask) ? 0 : -EIO;
}
static uint32_t mmio_read(uint32_t offset, unsigned width)
{
    volatile uint8_t *p = mapped[C_REGS];
    if (!p) return UINT32_MAX;
    return width == 8 ? *(p + offset) : width == 16 ? *(volatile uint16_t *)(p + offset) : *(volatile uint32_t *)(p + offset);
}
static void mmio_write(uint32_t offset, unsigned width, uint32_t value)
{
    volatile uint8_t *p = mapped[C_REGS];
    if (!p) return;
    if (width == 8) *(p + offset) = (uint8_t)value;
    else if (width == 16) *(volatile uint16_t *)(p + offset) = (uint16_t)value;
    else *(volatile uint32_t *)(p + offset) = value;
}
static uint32_t port_read(uint16_t port, unsigned width) { return width == 32 ? inl(port) : inb(port); }
static void port_write(uint16_t port, unsigned width, uint32_t value)
{ if (width == 32) outl(port, value); else outb(port, (uint8_t)value); }
static uint64_t clock_us(void)
{
    if (!cpu_tsc_available() || !ktime_tsc_per_ms()) return ktime_ticks() * 1000;
    uint64_t c = ktime_cycles();
    return c / ktime_tsc_per_ms() * 1000 + c % ktime_tsc_per_ms() * 1000 / ktime_tsc_per_ms();
}
static void wait_us(unsigned us) { (void)hw_delay_us(us, HW_DELAY_STEP_US, 0); }
#define VIDEO_BIOS ((const volatile uint8_t *)P2V(0xC0000u))
#endif

/* ---- resource leases ---- */
static bool extent(uint32_t base, uint32_t bytes)
{
    uint64_t end = (uint64_t)base + bytes;
    if (base < 0x100000u || !bytes || end > UINT32_MAX || (base < bootinfo_get()->kernel_end && end > bootinfo_get()->kernel_start)) return false;
    for (unsigned n = 0; n < bootinfo_get()->e820_count; n++) {
        const struct ciuki_e820 *e = &bootinfo_get()->e820[n];
        if (e->type == CBI_E820_RAM && base < e->base + e->length && end > e->base) return false;
    }
    return true;
}
static bool lease_idle(int handle, gen_t generation)
{
    (void)handle; (void)generation;
    /* Synchronous CPU access only: no DMA, interrupt or worker to drain once
     * the mappings are revoked (release). */
    for (unsigned i = 0; i < NCLAIMS; i++) if (mapped[i]) return false;
    return true;
}
static int release(void)
{
    /* BAR/decode rollback needs the still-owned register mappings. */
    int rollback = board_release();
    if (rollback) return rollback;
    int e = 0;
    for (unsigned i = 0; i < NCLAIMS; i++) {
        if (mapped[i]) vmm_revoke_mmio((void *)mapped[i], window_bytes[i]);
        mapped[i] = 0;
    }
    for (unsigned i = 0; i < NCLAIMS; i++) {
        if (claims[i] < 0) continue;
        const struct resource *r = registry_get((unsigned)claims[i]);
        int x = r && r->generation == generations[i] && r->state == RS_CLAIMED ? 0 :
            registry_quiesce(claims[i], generations[i], lease_idle);
        if (!x) x = registry_release(claims[i], generations[i]);
        if (x) { (void)registry_quarantine(claims[i], generations[i]); e = -EIO; }
        claims[i] = -1;
    }
    acquired = false; vga_window = false;
    engine.io.read = 0; engine.io.write = 0;
    return e;
}
static int claim(unsigned which, enum res_type type, uint32_t base, uint32_t bytes)
{
    int h = registry_claim(type, base, base + bytes, "tdfx", false);
    if (h < 0) return h;
    claims[which] = h;
    generations[which] = registry_get((unsigned)h)->generation;
    return registry_activate(h, generations[which]);
}
static int window(unsigned which, uint32_t base)
{
    uint32_t bytes = window_bytes[which];
    if (!windows[which]) windows[which] = vmm_reserve_mmio(bytes);
    void *at = windows[which] ? vmm_replace_mmio(windows[which], bytes, base, bytes) : 0;
    if (!at) return -ENOMEM;
    /* The port keeps the addresses across LeaveVT/EnterVT (xddx_services). */
    if (at != windows[which] && ddx.port) tdfx_ddx_close(&ddx);
    mapped[which] = at;
    return 0;
}
/* The register window of BAR0, the I/O register block of BAR2 (with the VGA
 * registers it decodes at B0h-DFh), the legacy VGA ports as Windows assigns
 * them (3BCh-3BFh is a parallel port), the command FIFO and cursor page at
 * the top of video memory, and the A0000h window for vgaHW's font planes. */
static int acquire(uint32_t frame_bytes)
{
    if (acquired) return 0;
    uint32_t regs = (uint32_t)xpci.bar0, io = (uint32_t)xpci.bar[2], fb = (uint32_t)xpci.bar[1];
    tdfx_port_layout(vram, &layout);
    int e = !extent(regs, TDFX_MMIO_BYTES) || !extent(fb + layout.fifo, TDFX_PORT_TOP_BYTES) || !io || io > 0xffffu - IO_BYTES ||
        frame_bytes > layout.fifo ? -ENODEV : 0;
    if (!e) e = claim(C_REGS, RES_MMIO, regs, TDFX_MMIO_BYTES);
    if (!e) e = window(C_REGS, regs);
    if (!e) e = claim(C_IO, RES_PORT, io, IO_BYTES);
    if (!e) e = claim(C_COLOUR, RES_PORT, CIUKI_VGA_COLOR_FIRST, CIUKI_VGA_COLOR_END - CIUKI_VGA_COLOR_FIRST);
    if (!e) e = claim(C_MONO, RES_PORT, CIUKI_VGA_MONO_FIRST, CIUKI_VGA_MONO_END - CIUKI_VGA_MONO_FIRST);
    if (!e) e = claim(C_TOP, RES_MMIO, fb + layout.fifo, TDFX_PORT_TOP_BYTES);
    if (!e) e = window(C_TOP, fb + layout.fifo);
    if (!e && !claim(C_VGA, RES_MMIO, 0xA0000, VGA_BYTES) && !window(C_VGA, 0xA0000)) vga_window = true;
    else if (!e && claims[C_VGA] >= 0) e = -EBUSY; /* claimed but not mapped */
    if (e) { (void)release(); return e; }
    acquired = true;
    return 0;
}

/* ---- platform services of the port ---- */
static int sv_map(void *ctx, enum xddx_map_kind kind, uint64_t physical, uint32_t bytes, void **out)
{
    (void)ctx;
    if (!acquired) return -EIO;
    if (kind == XDDX_MAP_REGISTERS && physical == xpci.bar0 && bytes == TDFXIOMAPSIZE) {
        /* Only the register window is mapped; reg_read/reg_write bound it. */
        *out = (void *)mapped[C_REGS];
        return 0;
    }
    if (kind == XDDX_MAP_FRAMEBUFFER && physical == xpci.bar[1]) {
        /* TDFXMapMem asks for 2 x video RAM (FbMapSize); the driver
         * dereferences only the command FIFO and the cursor image at the top
         * (tdfx_port_layout). The memory it counted must be what the leases
         * cover. */
        if (bytes != 2 * vram) return -ENODEV;
        *out = (void *)((uintptr_t)mapped[C_TOP] - layout.fifo);
        return 0;
    }
    if (kind == XDDX_MAP_VGA && physical == 0xA0000 && bytes == VGA_BYTES && vga_window) {
        *out = (void *)mapped[C_VGA];
        return 0;
    }
    return -EINVAL;
}
static void sv_unmap(void *ctx, enum xddx_map_kind kind, void *address, uint32_t bytes)
{ (void)ctx; (void)kind; (void)address; (void)bytes; /* leases end in release() */ }
static uint32_t sv_read(void *ctx, uint32_t offset, unsigned width)
{
    (void)ctx;
    if (offset > TDFX_MMIO_BYTES - width / 8 || (offset & (width / 8 - 1))) return UINT32_MAX;
    return mmio_read(offset, width);
}
static void sv_write(void *ctx, uint32_t offset, unsigned width, uint32_t value)
{
    (void)ctx;
    if (offset > TDFX_MMIO_BYTES - width / 8 || (offset & (width / 8 - 1))) return;
    mmio_write(offset, width, value);
}
static bool port_owned(uint16_t port, unsigned bytes)
{
    uint32_t io = (uint32_t)xpci.bar[2];
    return acquired && ((port >= io && (uint32_t)port + bytes <= io + IO_BYTES) ||
        (bytes == 1 && ((port >= CIUKI_VGA_COLOR_FIRST && port < CIUKI_VGA_COLOR_END) ||
                        (port >= CIUKI_VGA_MONO_FIRST && port < CIUKI_VGA_MONO_END))));
}
/* tdfx_priv.h FLUSH_WCB() reads port 80h (the PC's POST diagnostic port, an
 * I/O cycle that drains the CPU's write-combining buffers); read only. */
static uint8_t sv_in(void *ctx, uint16_t port)
{
    (void)ctx;
    if (port == 0x80 || port_owned(port, 1)) return (uint8_t)port_read(port, 8);
    dropped_ports++;
    return 0xff;
}
static void sv_out(void *ctx, uint16_t port, uint8_t value)
{ (void)ctx; if (port_owned(port, 1)) port_write(port, 8, value); else dropped_ports++; }
static uint32_t sv_in32(void *ctx, uint16_t port)
{ (void)ctx; if (port_owned(port, 4)) return port_read(port, 32); dropped_ports++; return UINT32_MAX; }
static void sv_out32(void *ctx, uint16_t port, uint32_t value)
{ (void)ctx; if (port_owned(port, 4)) port_write(port, 32, value); else dropped_ports++; }
static void sv_delay(void *ctx, unsigned us) { (void)ctx; wait_us(us); }
static uint64_t sv_now(void *ctx) { (void)ctx; return clock_us(); }
static void *sv_alloc(void *ctx, size_t bytes) { (void)ctx; return tdfx_arena_alloc(&arena, bytes); }
static void sv_free(void *ctx, void *p, size_t bytes) { (void)ctx; (void)bytes; tdfx_arena_free(&arena, p); }
static int sv_config(void *ctx, unsigned offset, uint32_t *value)
{
    (void)ctx;
    if (!adopted || offset > 252 || (offset & 3)) return -EINVAL;
    *value = pci_config(adopted, offset);
    return 0;
}
static void sv_log(void *ctx, const char *format, va_list args)
{
    (void)ctx;
    if (++logs > 24) return;
    char text[160];
    kvsnprintf(text, sizeof(text), format, args);
    klog("[tdfx] ddx %s", text);
}
/* The video BIOS image: the C0000h shadow the primary adapter's BIOS
 * initialised. Read-only; accepted only with the 55h AAh signature and a
 * PCI data structure ("PCIR" at the pointer in bytes 18h-19h, PCI Firmware
 * Specification 3.0 5.1.1, as Linux drivers/pci/rom.c reads it) naming
 * vendor 121Ah and the display class. xf86-video-tdfx 1.5.0 itself reads it
 * only through int10 (secondary-adapter soft boot) and the disabled
 * TDFXInitWithBIOSData; the service keeps pci_device_read_rom and
 * xddx_video_bios truthful (docs/design/tdfx-ddx-port.md). */
#define VIDEO_BIOS_WINDOW 0x10000u
static int sv_rom(void *ctx, uint8_t *out, unsigned bytes)
{
    (void)ctx;
    const volatile uint8_t *bios = VIDEO_BIOS;
    if (!out || !xpci.primary) { rom_reason = "not_primary"; return -ENODEV; }
    if (!bios || bios[0] != 0x55 || bios[1] != 0xaa || !bios[2]) { rom_reason = "no_signature"; return -ENODEV; }
    unsigned size = (unsigned)bios[2] * 512u, pcir = bios[0x18] | (unsigned)bios[0x19] << 8;
    if (size > VIDEO_BIOS_WINDOW) size = VIDEO_BIOS_WINDOW;
    if (pcir < 0x1c || pcir > size - 0x18 || bios[pcir] != 'P' || bios[pcir + 1] != 'C' || bios[pcir + 2] != 'I' ||
        bios[pcir + 3] != 'R' || (bios[pcir + 4] | (unsigned)bios[pcir + 5] << 8) != 0x121a || bios[pcir + 0x0f] != 3) {
        rom_reason = "not_3dfx_display"; return -ENODEV;
    }
    unsigned n = bytes < size ? bytes : size;
    for (unsigned i = 0; i < n; i++) out[i] = bios[i];
    for (unsigned i = n; i < bytes; i++) out[i] = 0;
    rom_reason = "c0000"; rom_bytes = size;
    return 0;
}
static const struct xddx_services services = {
    .map = sv_map, .unmap = sv_unmap, .reg_read = sv_read, .reg_write = sv_write,
    .port_in = sv_in, .port_out = sv_out, .port_in32 = sv_in32, .port_out32 = sv_out32,
    .delay_us = sv_delay, .now_us = sv_now, .alloc = sv_alloc, .free = sv_free, .rom = sv_rom,
    .config_read = sv_config, .log = sv_log,
};

/* ---- the owner record's register path (tdfx3d_owner.c, mesa_platform.c) ---- */
static uint32_t hw_read(void *ctx, uint32_t offset) { (void)ctx; return sv_read(0, offset, 32); }
static void hw_write(void *ctx, uint32_t offset, uint32_t value) { (void)ctx; sv_write(0, offset, 32, value); }
static uint64_t hw_now(void *ctx) { (void)ctx; return clock_us(); }
static int hw_delay(void *ctx, uint32_t us) { (void)ctx; wait_us(us); return 0; }
static void drain(void *ctx) { (void)ctx; framebuffer_write_drain(); }
static const struct tdfx_io io = {.read = hw_read, .write = hw_write, .now = hw_now, .delay = hw_delay, .drain = drain};

/* ---- board topology (fx-tdfxall) ----
 * xf86-video-tdfx 1.5.0 and Glide3x h5 in its DRI build drive one VSA-100:
 * TDFXFindChips counts the board's functions, then "Disable the secondary
 * chips for now" (tdfx_driver.c:593-616); linhwc.c hwcInitRegisters sets
 * numChips=1 (linhwc.c:317-318). Dies are found as Glide's minihwc.c
 * (configuration of functions 1 and 3 of the master's device,
 * minihwc.c:1779-1811) and TDFXFindChips (functions on the same bus/device)
 * find them. Probing is read-only. Offsets and bits: tdfxdefs.h:234-381
 * (Glide h3defs.h:1861-1922, cfgInitEnable shifted by 8).
 * fx-tdfxfin Part 11: a die of this board that still snoops or takes part in
 * SLI/AA video or LFB paths (the bits TDFXDisableSLI, tdfx_sli.c:17-75, and
 * the disable branch of Glide's hwcSetSLIAAMode clear) is adopted, not
 * refused: start normalizes it with that original disable branch before the
 * DDX runs (board_adopt). Another VSA-100 adapter is still never touched.
 * docs/design/f7-family-3dfx-voodoo.md fx-tdfxall and fx-tdfxfin Part 11. */
#define TOPO_ID 0x00u
#define TOPO_CLASS 0x08u
#define TOPO_BAR0 0x10u
#define TOPO_BAR1 0x14u
#define TOPO_SUBSYSTEM 0x2cu
#define TOPO_INIT_ENABLE 0x40u
#define TOPO_PCI_DECODE 0x48u
#define TOPO_VIDEO_CTRL0 0x80u
#define TOPO_VIDEO_CTRL1 0x84u
#define TOPO_VIDEO_CTRL2 0x88u
#define TOPO_SLI_LFB_CTRL 0x8cu
#define TOPO_AA_DEPTH 0x90u
#define TOPO_AA_LFB_CTRL 0x94u
#define TOPO_SLI_AA_MISC 0xacu
#define TOPO_SNOOP 0x00007800u        /* CFG_SNOOP_EN, SNOOP_MEMBASE0_EN, SNOOP_MEMBASE1_EN, SNOOP_SLAVE */
#define TOPO_MULTI_FUNCTION 0x10000000u /* CFG_MULTI_FUNCTION_DEV: exposes the slaves */
#define TOPO_ENHANCED_VIDEO 0x00000003u /* CFG_ENHANCED_VIDEO_EN, CFG_ENHANCED_VIDEO_SLV */
#define TOPO_SLI_LFB 0x1f000000u      /* NUMCHIPS_LOG2, CPU_WR_EN, DPTCH_WR_EN, CFG_SLI_RD_EN */
#define TOPO_AA_LFB 0x1c000000u       /* CFG_AA_LFB_CPU_WR_EN, DPTCH_WR_EN, RD_EN */
/* fx-tdfxfin Part 13 (review r1 finding 10): every cfgInitEnable bit the
 * original disable branch clears (lin_mode.c 1514-1549: SST_ADDRESS_SNOOP_
 * ENABLE ... SST_INIT_REGISTER_SNOOP_ENABLE, h3defs.h 1911-1922, shifted
 * by 8), a superset of TDFXDisableSLI's (tdfx_sli.c:24-28, tdfxdefs.h
 * CFG_SNOOP_* / CFG_SWAP_ALGORITHM / CFG_SWAP_QUICK / CFG_SNOOP_FBIINIT_WR_EN). */
#define TOPO_INIT_DISABLE 0x4ffff800u
/* SST_CFG_DAC_HSYNC_TRISTATE | SST_CFG_DAC_VSYNC_TRISTATE (h3defs.h
 * 2010-2011): what the branch leaves in a slave's cfgVideoCtrl0.
 * TDFXDisableSLI writes 0 there instead, so both are a normalized slave. */
#define TOPO_VIDEO_TRISTATE 0x03000000u
struct topology {
    unsigned dies; uint8_t bus, dev, fn; uint32_t decode, value; const char *reason;
    /* Inherited active state on this board's own dies: function mask and the
     * first die/value found, for the adoption log. */
    unsigned inherited; uint8_t inherited_fn; uint32_t inherited_value; const char *inherited_reason;
};
/* The adopted board's topology: start's and enter's snapshot of probe's
 * reading (adopt), never rewritten by a later eligibility probe (review r1
 * finding 11: start reads it after board_acquire/board_adopt may yield). */
static struct topology board = {.dies = 1}, board_logged;
/* Glide3x h5 IS_NAPALM (minihwc.h:520-524, fxhal.h:51-55): device ids 6..15. */
static bool napalm(uint32_t device) { return device >= 6 && device <= 15; }
/* Active SLI/AA state of a die. Another adapter (own false) is refused only
 * when it snoops or joins an SLI/AA chain. The board's own dies (own true)
 * are inherited when the original disable branch would change any field it
 * writes (Part 13, finding 10): the board is normalized exactly when it is
 * that branch's fixed point, which a committed adoption leaves behind. */
static const char *die_state(const struct pci_func *f, bool own, bool slave, uint32_t *value)
{
    uint32_t init = pci_config(f, TOPO_INIT_ENABLE), video = pci_config(f, TOPO_VIDEO_CTRL0);
    uint32_t sli = pci_config(f, TOPO_SLI_LFB_CTRL), aa = pci_config(f, TOPO_AA_LFB_CTRL);
    if (init & TOPO_SNOOP) { *value = init; return "die_snoop"; }
    if (video & TOPO_ENHANCED_VIDEO) { *value = video; return "die_video"; }
    if (sli & TOPO_SLI_LFB) { *value = sli; return "die_sli"; }
    if (aa & TOPO_AA_LFB) { *value = aa; return "die_aa"; }
    if (!own) return 0;
    if (init & TOPO_INIT_DISABLE) { *value = init; return "die_init"; }
    if (video & ~(slave ? TOPO_VIDEO_TRISTATE : 0u)) { *value = video; return "die_video"; }
    if (sli) { *value = sli; return "die_sli"; }
    if (aa) { *value = aa; return "die_aa"; }
    static const struct { uint16_t offset; const char *why; } other[] = {
        {TOPO_VIDEO_CTRL1, "die_video1"}, {TOPO_VIDEO_CTRL2, "die_video2"}, {TOPO_AA_DEPTH, "die_aa_depth"},
        {TOPO_SLI_AA_MISC, "die_sli_aa_misc"}};
    for (unsigned i = 0; i < ARRAY_SIZE(other); i++)
        if ((*value = pci_config(f, other[i].offset))) return other[i].why;
    return 0;
}
static void inherit(struct topology *t, const char *why, unsigned fn, uint32_t value)
{
    if (!why) return;
    if (!t->inherited) { t->inherited_reason = why; t->inherited_fn = (uint8_t)fn; t->inherited_value = value; }
    t->inherited |= 1u << fn;
}
static bool refuse_topology(struct topology *t, const char *reason, const struct pci_func *at, unsigned fn,
                            uint32_t value)
{
    t->reason = reason; t->bus = at->bus; t->dev = at->dev; t->fn = (uint8_t)fn; t->value = value;
    return false;
}
static bool topology(const struct pci_func *p, struct topology *t)
{
    *t = (struct topology){.dies = 1};
    unsigned found = 0;
    if (napalm(p->device)) {
        uint32_t id = pci_config(p, TOPO_ID), cls = pci_config(p, TOPO_CLASS), bar0 = pci_config(p, TOPO_BAR0),
                 bar1 = pci_config(p, TOPO_BAR1), sub = pci_config(p, TOPO_SUBSYSTEM);
        for (unsigned fn = 1; fn < 4; fn++) {
            struct pci_func f = *p;
            f.fn = (uint8_t)fn;
            uint32_t other = pci_config(&f, TOPO_ID);
            if ((other & 0xffffu) != 0x121au || !napalm(other >> 16)) continue;
            /* A function that repeats function 0's whole identity and
             * assignment is function 0 answering every function number. */
            if (other == id && pci_config(&f, TOPO_CLASS) == cls && pci_config(&f, TOPO_BAR0) == bar0 &&
                pci_config(&f, TOPO_BAR1) == bar1 && pci_config(&f, TOPO_SUBSYSTEM) == sub) continue;
            found |= 1u << fn;
        }
    }
    for (unsigned i = 0; i < pci_count(); i++) {
        const struct pci_func *o = pci_get(i);
        if (!o || o == p || o->vendor != 0x121a || !napalm(o->device)) continue;
        if (o->bus == p->bus && o->dev == p->dev) {
            if (o->fn == p->fn) continue; /* the inventory's own entry of the master */
            if (!napalm(p->device) || o->fn > 3) return refuse_topology(t, "die_topology", o, o->fn, o->device);
            found |= 1u << o->fn;
            continue;
        }
        /* Another VSA-100 adapter is not driven, but none may snoop or
         * join an SLI/AA chain either. */
        uint32_t value = 0;
        const char *why = die_state(o, false, false, &value);
        if (why) return refuse_topology(t, why, o, o->fn, value);
    }
    t->dies = !found ? 1u : found == 2u ? 2u : found == 0xeu ? 4u : 0u;
    if (!t->dies) return refuse_topology(t, "die_topology", p, 0, found);
    /* Banshee and Voodoo3 have no SLI/AA configuration registers. */
    if (!napalm(p->device)) return true;
    uint32_t value = pci_config(p, TOPO_INIT_ENABLE);
    if (t->dies == 1 && (value & TOPO_MULTI_FUNCTION)) return refuse_topology(t, "multifunction", p, 0, value);
    inherit(t, die_state(p, true, false, &value), 0, value);
    for (unsigned fn = 1; fn < 4; fn++) if (found & (1u << fn)) {
        struct pci_func f = *p;
        f.fn = (uint8_t)fn;
        inherit(t, die_state(&f, true, true, &value), fn, value);
    }
    t->decode = pci_config(p, TOPO_PCI_DECODE);
    return true;
}

/* Upstream mapSlavePhysical's resource transaction. Slaves share one BAR1
 * decode and the master's I/O block, but each has its own BAR0. No second
 * display owner or client is allowed to perform these configuration writes. */
static const unsigned board_config[] = {4, 0x10, 0x14, 0x18, 0x40, 0x48,
    0x80, 0x84, 0x88, 0x8c, 0x90, 0x94, 0xac};
static struct {
    uint32_t saved[4][ARRAY_SIZE(board_config)];
    struct tdfx_napalm_state state;
    unsigned chips;
    bool active, reserved, dirty;
} board_binding;
static struct pci_func board_function(unsigned chip)
{
    struct pci_func f = *adopted;
    f.fn = (uint8_t)chip;
    return f;
}
static int board_config_read(void *ctx, unsigned chip, unsigned offset, uint32_t *out)
{
    (void)ctx;
    if (!board_binding.active || chip >= board_binding.chips) return -EACCES;
    struct pci_func f = board_function(chip);
    *out = pci_config(&f, offset);
    return *out == UINT32_MAX ? -EIO : 0;
}
static int board_config_write(void *ctx, unsigned chip, unsigned offset, uint32_t value)
{
    (void)ctx;
    if (!board_binding.active || !board_binding.reserved || chip >= board_binding.chips) return -EACCES;
    bool allowed = false;
    for (unsigned i = 0; i < ARRAY_SIZE(board_config); i++) if (offset == board_config[i]) allowed = true;
    if (!allowed) return -EACCES;
    struct pci_func f = board_function(chip);
    board_binding.dirty = true; /* even a failed write may have reached PCI */
    return pci_store(&f, offset, value);
}
static int board_read(void *ctx, unsigned chip, unsigned offset, uint32_t *out)
{
    (void)ctx;
    if (!board_binding.reserved || chip >= board_binding.chips || offset >= TDFX_MMIO_BYTES + (chip ? 4096u : 0) ||
        (offset & 3u)) return -EACCES;
    if (!chip) *out = mmio_read(offset, 32);
    else {
        volatile uint8_t *p = mapped[C_SLAVE1 + chip-1];
        if (!p) return -EIO;
        *out = *(volatile uint32_t *)(p + offset);
    }
    if (*out != UINT32_MAX) return 0;
    if (offset == 0x200214u) {
        uint32_t status = chip ? *(volatile uint32_t *)mapped[C_SLAVE1+chip-1] : mmio_read(0, 32);
        if (status != UINT32_MAX) return 0; /* SST_CHIP_MASK_ALL_CHIPS */
    }
    return -EIO;
}
static int board_write(void *ctx, unsigned chip, unsigned offset, uint32_t value)
{
    (void)ctx;
    if (!board_binding.reserved || chip >= board_binding.chips || offset >= TDFX_MMIO_BYTES + (chip ? 4096u : 0) ||
        (offset & 3u)) return -EACCES;
    if (!chip) mmio_write(offset, 32, value);
    else {
        volatile uint8_t *p = mapped[C_SLAVE1 + chip-1];
        if (!p) return -EIO;
        *(volatile uint32_t *)(p + offset) = value;
    }
    return 0;
}
static int board_port_read(void *ctx, unsigned chip, unsigned offset, unsigned width, uint32_t *out)
{
    (void)ctx;
    if (!board_binding.reserved || chip >= board_binding.chips || width != 8 || offset >= IO_BYTES) return -EACCES;
    *out = port_read((uint16_t)(xpci.bar[2] + offset), width);
    return 0;
}
static int board_port_write(void *ctx, unsigned chip, unsigned offset, unsigned width, uint32_t value)
{
    (void)ctx;
    if (!board_binding.reserved || chip >= board_binding.chips || (width != 8 && width != 16) ||
        offset > IO_BYTES - width/8) return -EACCES;
    /* The upstream VGA routines use indexed 16-bit writes. The existing
     * service's byte access preserves both parts on every target. */
    port_write((uint16_t)(xpci.bar[2] + offset), 8, value & 255u);
    if (width == 16) port_write((uint16_t)(xpci.bar[2] + offset + 1), 8, value >> 8);
    return 0;
}
static int board_reserve(void *ctx, unsigned chips, uint32_t regs, uint32_t fb, uint32_t slave_fb, uint32_t io_base)
{
    (void)ctx;
    uint32_t bytes = slave_fb - fb;
    if (!acquired || chips != board_binding.chips || regs != xpci.bar0 || fb != xpci.bar[1] ||
        io_base != xpci.bar[2] || !bytes || slave_fb <= fb || !extent(slave_fb, bytes)) return -EACCES;
    if (bytes < vram || vram > (32u << 20)) return -EACCES;
    int e = 0;
    for (unsigned i = 1; !e && i < chips; i++) {
        uint64_t base = (uint64_t)slave_fb + (uint64_t)(i-1)*bytes;
        if (base > UINT32_MAX || !extent((uint32_t)base, bytes)) return -EACCES;
        e = claim(C_SLAVE_FB + i-1, RES_MMIO, (uint32_t)base, bytes);
        window_bytes[C_SLAVE_FB + i-1] = vram;
        if (!e) e = window(C_SLAVE_FB + i-1, (uint32_t)base);
    }
    for (unsigned i = 1; !e && i < chips; i++) {
        uint64_t base = (uint64_t)regs + (uint64_t)i * TDFXIOMAPSIZE;
        unsigned slot = C_SLAVE1 + i-1;
        if (base > UINT32_MAX || !extent((uint32_t)base, TDFXIOMAPSIZE)) return -EACCES;
        e = claim(slot, RES_MMIO, (uint32_t)base, TDFXIOMAPSIZE);
        if (!e) e = window(slot, (uint32_t)base);
    }
    if (!e) board_binding.reserved = true;
    return e;
}
static uint64_t board_now(void *ctx) { (void)ctx; return clock_us(); }
static const struct tdfx_napalm_io board_io = {0, board_config_read, board_config_write, board_read, board_write,
    board_port_read, board_port_write, board_reserve, board_now};
static int board_idle(struct tdfx_engine *e)
{
    if (e != &engine) return -EACCES;
    if (!board_binding.active) return e->dies < 2 ? 0 : -EACCES;
    if (!board_binding.active || !board_binding.reserved || board_binding.chips != e->dies) return -EACCES;
    return tdfx_port_napalm_idle(&board_io, board_binding.chips);
}
/* fx-tdfxfin Part 13 (review r1 finding 9): the slave's two command FIFO
 * controls (h3regs cmdBaseSize0/1, BAR0 + 0x80024/0x80054, SST_EN_CMDFIFO
 * bit 8) read through its firmware BAR0 before mapSlavePhysical moves any
 * decode. An enabled ring belongs to a writer the kernel does not know
 * (state_idle refuses it, but only after the relocation, which
 * board_release then cannot roll back): the board is refused with nothing
 * written. A slave without memory decode, or whose firmware BAR0 is not a
 * device range the kernel can lease, cannot be read without a write; the
 * post-relocation proof (state_idle) stays its only check. */
static bool slot_idle(int handle, gen_t generation)
{
    for (unsigned i = 0; i < NCLAIMS; i++)
        if (claims[i] == handle && generations[i] == generation) return !mapped[i];
    return false;
}
static int unclaim(unsigned which)
{
    if (mapped[which]) vmm_revoke_mmio((void *)mapped[which], window_bytes[which]);
    mapped[which] = 0;
    if (claims[which] < 0) return 0;
    int x = registry_quiesce(claims[which], generations[which], slot_idle);
    if (!x) x = registry_release(claims[which], generations[which]);
    if (x) { (void)registry_quarantine(claims[which], generations[which]); x = -EIO; }
    claims[which] = -1;
    return x;
}
static int slave_rings(unsigned chip)
{
    struct pci_func f = board_function(chip);
    uint32_t command = pci_config(&f, 4), bar0 = pci_config(&f, TOPO_BAR0) & ~15u;
    unsigned slot = C_SLAVE1 + chip-1;
    if (command == UINT32_MAX || !(command & 2u) || !bar0 || !extent(bar0, TDFXIOMAPSIZE) || claims[slot] >= 0)
        return 0;
    if (claim(slot, RES_MMIO, bar0, TDFXIOMAPSIZE)) { (void)unclaim(slot); return 0; }
    int e = window(slot, bar0);
    if (!e) {
        volatile uint8_t *r = mapped[slot];
        uint32_t size0 = *(volatile uint32_t *)(r + 0x80024u), size1 = *(volatile uint32_t *)(r + 0x80054u);
        /* all ones: the die does not answer at this address; no proof */
        e = size0 != UINT32_MAX && size1 != UINT32_MAX && ((size0 | size1) & 0x100u) ? -EBUSY : 0;
        if (e) klog("[tdfx] board refused reason=slave_ring at=%02x:%02x.%u value=%08x/%08x fallback=firmware",
                    f.bus, f.dev, chip, size0, size1);
    } else e = 0;
    int x = unclaim(slot);
    return e ? e : x;
}
static int board_acquire(void)
{
    if (board.dies < 2 && !napalm(adopted->device)) return 0;
    board_binding.chips = board.dies;
    for (unsigned chip = 0; chip < board.dies; chip++) {
        struct pci_func f = board_function(chip);
        for (unsigned i = 0; i < ARRAY_SIZE(board_config); i++) {
            uint32_t v = pci_config(&f, board_config[i]);
            if (v == UINT32_MAX) return -EIO;
            board_binding.saved[chip][i] = v;
        }
    }
    for (unsigned chip = 1; chip < board.dies; chip++) {
        int e = slave_rings(chip);
        if (e) return e;
    }
    board_binding.active = true;
    int e = 0;
    if (board.dies > 1) e = tdfx_port_napalm_map(&board_io, board.dies);
    else board_binding.reserved = true; /* existing master claims, no decode relocation */
    /* Glide's bare-Linux map gives all slaves one CPU aperture. The
     * kernel owns independent rings, so give each slave a disjoint decode
     * reserved above, before any command or CPU access. */
    uint32_t slave = 0, stride = 0;
    if (!e && board.dies > 1) {
        const struct resource *r = registry_get((unsigned)claims[C_SLAVE_FB]);
        slave = (uint32_t)r->start; stride = (uint32_t)(r->end-r->start);
    }
    for (unsigned chip = 1; !e && chip < board.dies; chip++)
        e = board_config_write(0, chip, 0x14, slave + (chip-1)*stride);
    if (!e) {
        engine.board_io = &board_io;
        engine.sli_begin = board_sli_begin;
        engine.sli_end = board_sli_end;
        engine.sli_idle = board_idle;
        engine.sli_masks = tdfx_port_napalm_masks;
        engine.sli_gather = tdfx_port_napalm_gather;
        engine.sli_pack = tdfx_port_napalm_pack;
        engine.aa_plan = tdfx_port_napalm_aa_plan;
        engine.aa_gather = tdfx_port_napalm_gather_samples;
        for (unsigned chip = 1; chip < board.dies; chip++) engine.die_vram[chip] = mapped[C_SLAVE_FB + chip-1];
    }
    return e;
}
static int board_sli_begin(struct tdfx_engine *e)
{
    if (e != &engine || !board_binding.reserved || board_binding.state.valid) return -EACCES;
    bool restored;
    int error = tdfx_port_napalm_offscreen_begin(&board_io, e->dies, &board_binding.state, &restored);
    if (error && !restored) e->cpu_safe = false;
    return error;
}
static int board_sli_end(struct tdfx_engine *e)
{
    if (e != &engine || !board_binding.state.valid) return -EACCES;
    bool restored;
    return tdfx_port_napalm_end(&board_io, &board_binding.state, &restored);
}
/* fx-tdfxfin Part 11: inherited SLI/AA adoption. Glide normalizes a
 * multichip board at every non-SLI window open and at every release with
 * the disable branch of hwcSetSLIAAMode (minihwc.c hwcInitVideo 5283-5297,
 * hwcRestoreVideo 5628-5643; lin_mode.c 1514-1549); its single-chip release
 * clears the same AA/SLI controls and notes that the ROM should leave them
 * cleared after any mode change (minihwc.c 5645-5680). X's TDFXDisableSLI
 * (tdfx_sli.c:17-75) clears the same snoop/SLI/AA/video controls for every
 * chip. Adoption runs that original branch through the checked board path
 * before the DDX reads the master, inside the original capture/rollback
 * transaction (tdfx_port_napalm_begin/end). Until start commits, every
 * rollback restores the inherited configuration exactly. Once the desktop
 * owns the board, handback restores the decodes plus the original branch's
 * result on the captured firmware configuration (baseline): the board is
 * left as Glide's release leaves it, without stale SLI/AA routing that
 * would scan the desktop's frame as another die's bands. */
static struct tdfx_napalm_state adoption;
static uint32_t inherited[4][ARRAY_SIZE(board_config)], baseline[4][ARRAY_SIZE(board_config)];
static bool adopting;
static int config_index(unsigned chip, unsigned offset)
{
    if (chip >= board_binding.chips) return -1;
    for (unsigned i = 0; i < ARRAY_SIZE(board_config); i++) if (board_config[i] == offset) return (int)i;
    return -1;
}
/* The baseline run reads and writes the captured configuration only.
 * Device registers are not part of the restored configuration: reads give
 * zero and writes are dropped, so the branch performs no device access. */
static int baseline_config_read(void *ctx, unsigned chip, unsigned offset, uint32_t *out)
{
    (void)ctx;
    int i = config_index(chip, offset);
    if (i < 0) return -EACCES;
    *out = baseline[chip][i];
    return 0;
}
static int baseline_config_write(void *ctx, unsigned chip, unsigned offset, uint32_t value)
{
    (void)ctx;
    int i = config_index(chip, offset);
    if (i < 0) return -EACCES;
    baseline[chip][i] = value;
    return 0;
}
static int baseline_read(void *ctx, unsigned chip, unsigned offset, uint32_t *out)
{ (void)ctx; (void)chip; (void)offset; *out = 0; return 0; }
static int baseline_write(void *ctx, unsigned chip, unsigned offset, uint32_t value)
{ (void)ctx; (void)chip; (void)offset; (void)value; return 0; }
static int baseline_port_read(void *ctx, unsigned chip, unsigned offset, unsigned width, uint32_t *out)
{ (void)ctx; (void)chip; (void)offset; (void)width; *out = 0; return 0; }
static int baseline_port_write(void *ctx, unsigned chip, unsigned offset, unsigned width, uint32_t value)
{ (void)ctx; (void)chip; (void)offset; (void)width; (void)value; return 0; }
static const struct tdfx_napalm_io baseline_io = {0, baseline_config_read, baseline_config_write, baseline_read,
    baseline_write, baseline_port_read, baseline_port_write, 0, board_now};
static int board_adopt(void)
{
    /* sliEnable = aaEnable = 0 selects the disable branch; the band height,
     * depth and memory size only satisfy the routine's checked contract. */
    const struct tdfx_napalm_mode m = {.chips = board_binding.chips, .band_height = 32, .bpp = 16,
        .memory_bytes = vram};
    memcpy(inherited, board_binding.saved, sizeof(inherited));
    memcpy(baseline, board_binding.saved, sizeof(baseline));
    int e = tdfx_port_napalm_mode(&baseline_io, &m);
    if (e) return e;
    bool restored = true;
    adopting = true;
    e = tdfx_port_napalm_begin(&board_io, &m, &adoption, &restored);
    if (e && !restored) engine.cpu_safe = false;
    return e;
}
/* Before commit: the inherited configuration and device state, exactly. */
static int board_unadopt(void)
{
    if (!adopting) return 0;
    memcpy(board_binding.saved, inherited, sizeof(inherited));
    if (adoption.valid) {
        bool restored;
        int e = tdfx_port_napalm_end(&board_io, &adoption, &restored);
        if (e) { engine.cpu_safe = false; return e; }
    }
    adopting = false;
    return 0;
}
static void board_commit(void)
{
    if (!adopting) return;
    adoption.valid = false; /* the desktop owns the normalized board */
    memcpy(board_binding.saved, baseline, sizeof(baseline));
    adopting = false;
}
static int board_release(void)
{
    if (!board_binding.active) return 0;
    if (board_binding.dirty) {
        /* Prove every die and both command FIFOs before moving any decode.
         * A completed master does not retire a slave's outstanding writer. */
        int idle = tdfx_port_napalm_idle(&board_io, board_binding.chips);
        if (idle) { engine.cpu_safe = false; return idle; }
        if (board_binding.state.valid && board_sli_end(&engine)) { engine.cpu_safe = false; return -EIO; }
        /* Move slaves with I/O and memory decode disabled. The master never
         * moves its BARs, so its scanout and the live frame alias stay put. */
        for (unsigned chip = board_binding.chips; chip-- > 0;) {
            struct pci_func f = board_function(chip);
            const uint32_t *s = board_binding.saved[chip];
            if (chip && pci_store(&f, 4, s[0] & ~3u)) goto failed;
            if (pci_store(&f, 0x40, s[4] | 0x700u)) goto failed;
            if (chip) for (unsigned i = 1; i < 4; i++)
                if (pci_store(&f, board_config[i], s[i])) goto failed;
            for (unsigned i = 6; i < ARRAY_SIZE(board_config); i++)
                if (pci_store(&f, board_config[i], s[i])) goto failed;
            if (pci_store(&f, 0x48, s[5]) || pci_store(&f, 0x40, s[4]) || pci_store(&f, 4, s[0])) goto failed;
        }
    }
    board_binding.active = board_binding.dirty = board_binding.reserved = false;
    engine.board_io = 0; engine.sli_begin = engine.sli_end = 0; engine.sli_masks = 0;
    engine.sli_idle = 0; engine.aa_plan = 0; engine.aa_gather = 0;
    for (unsigned chip = 0; chip < 4; chip++) engine.die_vram[chip] = 0;
    return 0;
failed:
    /* A failed store may already have changed decode/snooping. Retained
     * claims alone do not make a CPU alias safe. */
    engine.cpu_safe = false;
    return -EIO;
}

/* display_driver.h companion: a slave die of a Voodoo4/5 board, as
 * TDFXFindChips counts them (same bus/device) and minihwc.c addresses them
 * (functions 1-3). Counting only; probe's topology proof still decides. */
static bool companion(const struct pci_func *master, const struct pci_func *f)
{
    return master && f && master->vendor == 0x121a && napalm(master->device) && !master->fn &&
        f->vendor == 0x121a && napalm(f->device) && f->bus == master->bus && f->dev == master->dev &&
        f->fn >= 1 && f->fn <= 3;
}

/* ---- identity ---- */
/* The board's identity and topology into the caller's *t (read-only). */
static bool probe_board(const struct pci_func *p, struct topology *t)
{
    if (!p || p->vendor != 0x121a || !tdfx_ddx_device(p->vendor, p->device) || p->class_code != 3 ||
        (p->header_type & 0x7fu) || p->fn || !(p->command & 2) || (p->bar[0] & 7u) || (p->bar[1] & 7u) ||
        (p->bar[2] & 3u) != 1 || !(p->bar[2] & ~3u))
        return false;
    bool ok = topology(p, t);
    /* A multi-function header is the board exposing its slave dies. */
    if (ok && (p->header_type & 0x80u) && t->dies < 2) ok = refuse_topology(t, "multifunction", p, 0, p->header_type);
    if (!ok) {
        /* One line per distinct refusal: probe runs on every eligibility check. */
        if (board_logged.reason != t->reason || board_logged.bus != t->bus || board_logged.dev != t->dev ||
            board_logged.fn != t->fn || board_logged.value != t->value) {
            board_logged = *t;
            klog("[tdfx] board refused reason=%s pci=121a:%04x at=%02x:%02x.%u value=%08x fallback=firmware",
                 t->reason, p->device, t->bus, t->dev, t->fn, t->value);
        }
        return false;
    }
    return true;
}
static bool probe(const struct pci_func *p)
{
    struct topology t;
    return probe_board(p, &t);
}
/* fx-tdfxfin Part 13 (review r1 finding 1): the DOS native-mode provider
 * drives the master with the DDX lease alone, outside the adoption
 * transaction (enter). It is offered only for a normalized board; an
 * inherited SLI/AA board the desktop has not adopted keeps the firmware VBE
 * path, as before Part 11. A committed adoption leaves the board as the
 * original disable branch leaves it, which reads back normalized. */
static bool probe_normalized(const struct pci_func *p)
{
    struct topology t;
    return probe_board(p, &t) && !t.inherited;
}
static bool adopt(const struct pci_func *p, const struct fb_device *f)
{
    uint32_t v = bootinfo_get()->display.vram_bytes;
    struct topology t;
    if (!probe_board(p, &t) || (f && (p->bar[1] & ~15u) != f->phys) || !v || v > 0x4000000u || (v & (PAGE_SIZE - 1)))
        return false;
    board = t; /* the one snapshot start and enter use */
    /* The subsystem ids select the board's maximum pixel clock in upstream
     * tdfx_device_match (Voodoo3 2000 300 MHz, 3000 350 MHz). */
    xpci = (struct xddx_pci){.vendor = p->vendor, .device = p->device, .revision = p->revision,
        .bar0 = p->bar[0] & ~15u, .primary = true};
    ddx.subvendor = p->sub_vendor; ddx.subdevice = p->sub_device;
    xpci.bar[0] = p->bar[0] & ~15u;
    xpci.bar[1] = p->bar[1] & ~15u;
    xpci.bar[2] = p->bar[2] & ~3u;
    xpci.bar_bytes[2] = IO_BYTES;
    vram = v;
    adopted = p;
    ddx.services = &services;
    return true;
}
static const struct pci_func *qualified(const struct fb_device *f)
{
    const char *reason;
    struct xddx_layout l;
    struct xddx_mode m;
    if (display_accel_disabled(&reason)) { engine.reason = reason; return 0; }
    if (blocked || engine.quarantined || !f || !f->mapped) return 0;
    const struct display_driver *table[] = {&tdfx_driver};
    const struct pci_func *p = 0;
    if (display_driver_select(f, table, 1, &p) != &tdfx_driver || !probe(p)) return 0;
    if (!tdfx_ddx_describe(p->device, f, bootinfo_get()->display.vram_bytes, &l, &m)) { engine.reason = "unsupported_format"; return 0; }
    return p;
}
static bool eligible(const struct fb_device *f) { return qualified(f) != 0; }

/* ---- the owner record ---- */
static int fault(const char *reason)
{
    engine.quarantined = true; engine.active = false;
    engine.reason = reason ? reason : "quarantined";
    return -EIO;
}
static bool resetting, reset_pending;
static unsigned reset_successes, reset_failures;
/* Presenter held by the failing 2D request or 3D borrower. Original DDX
 * ResetFifo owns the programming; the platform invalidates consumers and
 * retains authority until the raw idle and context readback proofs pass. */
static int reset_engine(void)
{
    if (resetting || blocked || !acquired || !ddx.screen) return -EPERM;
    resetting = true; reset_pending = false;
    engine.reset_epoch++;
    engine.cpu_safe = false;
    tdfx3d_owner_reset(&engine);
    int e = board_binding.state.valid ? tdfx_port_napalm_reset_slaves(&board_io, engine.dies) : 0;
    if (!e) e = tdfx_ddx_reset(&ddx);
    if (!e && board_binding.state.valid) {
        e = tdfx_ddx_fifo_release(&ddx);
        if (!e) e = board_sli_end(&engine);
        if (!e) e = tdfx_ddx_fifo_reclaim(&ddx);
    }
    if (e) { reset_failures++; (void)fault("engine_reset_failed"); }
    else {
        reset_successes++;
        engine.cpu_safe = engine.active = true;
        engine.quarantined = false;
        engine.reason = "engine_reset_recovered";
        reset_pending = true;
    }
    tdfx3d_owner_reset_complete(&engine, !e);
    resetting = false;
    return e;
}
static int op_recover_engine(void *ctx)
{
    (void)ctx;
    if (!reset_pending || !engine.active || engine.quarantined || !engine.cpu_safe) return -EIO;
    reset_pending = false;
    return 0;
}
/* The presenter's quarantine and the 3D owner's charge: no further 2D; the
 * cursor goes away through the DDX while it still answers. An engine that
 * did not prove idle stays CPU-unsafe. */
void tdfx_engine_quarantine(struct tdfx_engine *e, const char *reason)
{
    if (e != &engine) return;
    if (!resetting && engine.active && reason &&
        (!strncmp(reason, "mesa_fifo_failure", sizeof("mesa_fifo_failure")) ||
         !strncmp(reason, "3d_fifo_failure", sizeof("3d_fifo_failure")))) {
        (void)reset_engine();
        return;
    }
    (void)fault(reason);
    if (!ddx.port || !ddx.screen) return;
    (void)tdfx_ddx_cursor_show(&ddx, false);
    if (tdfx_port_fault(ddx.port)) engine.cpu_safe = false;
}
static int outcome(int e, const char *what)
{
    if (!e) { engine.operations++; reset_pending = false; return 0; }
    if (e == -EOPNOTSUPP || e == -EINVAL) return -EOPNOTSUPP; /* nothing was submitted */
    if (e == -EBUSY) return -EBUSY;                           /* the FIFO is lent to the 3D owner */
    if (e == -ETIMEDOUT) {
        engine.cpu_safe = false;
        (void)reset_engine();
        return -EIO; /* the interrupted operation's pixels are undefined */
    }
    return fault(what);
}
static bool live(void) { return engine.active && !engine.quarantined; }
static int op_sync(void *ctx)
{
    (void)ctx;
    if (!ddx.port || !ddx.screen) return engine.cpu_safe ? 0 : -EIO;
    engine.idle_waits++;
    int e = tdfx_ddx_sync(&ddx);
    if (e == -ETIMEDOUT && live()) {
        engine.cpu_safe = false;
        (void)reset_engine();
    }
    return e ? -EIO : 0;
}
static int op_fill(void *ctx, const struct fb_rect *r, uint32_t colour)
{ (void)ctx; return live() ? outcome(tdfx_ddx_fill(&ddx, r, colour), "engine_timeout") : -EIO; }
static int op_copy(void *ctx, const struct fb_rect *r, int32_t x, int32_t y)
{ (void)ctx; return live() ? outcome(tdfx_ddx_copy(&ddx, r, x, y), "engine_timeout") : -EIO; }
static int op_pattern(void *ctx, const struct fb_rect *r, const uint8_t bits[8], uint32_t fg, uint32_t bg)
{ (void)ctx; return live() ? outcome(tdfx_ddx_pattern(&ddx, r, bits, fg, bg), "engine_timeout") : -EIO; }
static int op_cursor_set(void *ctx, const struct accel_cursor *c)
{
    (void)ctx;
    if (!live()) return -EIO;
    int e = tdfx_ddx_cursor_set(&ddx, c);
    engine.shape = !e;
    return e;
}
static int op_cursor_move(void *ctx, int32_t x, int32_t y) { (void)ctx; return live() ? tdfx_ddx_cursor_move(&ddx, x, y) : -EIO; }
static int op_cursor_show(void *ctx, bool show)
{
    (void)ctx;
    if (show && !live()) return -EIO;
    return tdfx_ddx_cursor_show(&ddx, show);
}
static int op_cursor_off(void *ctx) { (void)ctx; return tdfx_ddx_cursor_show(&ddx, false); }
static int op_dpms(void *ctx, int mode) { (void)ctx; return live() ? tdfx_ddx_dpms(&ddx, mode) : -EOPNOTSUPP; }
static unsigned op_capabilities(void *ctx) { (void)ctx; return live() ? tdfx_ddx_capabilities(&ddx) : 0; }
static bool op_cpu_ready(void *ctx) { (void)ctx; return engine.cpu_safe; }
static void op_set_pause(void *ctx, int (*fn)(void *), void *arg) { (void)ctx; engine.pause = fn; engine.pause_arg = arg; }
/* The 3D owner's register sections (tdfx3d_owner.c enter/leave and
 * mesa_platform.c submissions): the DDX's command FIFO is drained and shut
 * down, and installed again afterwards. */
static int resident_release(void *ctx);   /* fx-gpuedges E2: a published heap goes back through it */
static uint32_t resident_rows(void *ctx,uint32_t *first)
{
    (void)ctx;
    if(!live() || !ddx.screen || ddx.released)return 0;
    const bool published=resident_heap_live(&resident);
    uint32_t begin=0,end=resident_heap_rows(&resident,&begin);
    if(end && tdfx_port_resident_rows(ddx.port,end)) {
        /* fx-gpuedges E2: a heap the DDX accepted at an earlier query may hold the scanout (flip): it goes
         * back only through resident_release (sync, display homed to row 0, retrace, then the release), as
         * upstream homes the frame before off-screen memory returns (xorg-server 1.7.7 xf86DGA.c
         * xf86SetDGAMode: SetMode(NULL) -> AdjustFrame before EnableDisableFBAccess(TRUE)); a give-back
         * that cannot be proved quarantines the claim (never offered or reused). A heap claimed by this
         * query and refused at once was never published: released as before. */
        if(!published)(void)resident_heap_release(&resident,engine.cpu_safe);
        else if(resident_release(ctx))(void)resident_heap_release(&resident,false);
        end=begin=0;
    }
    ddx.resident_first=begin;ddx.resident_end=end;
    if(first)*first=begin;
    return end;
}
static uint8_t *resident_cpu(void *ctx,uint32_t *first,uint32_t *end,uint32_t *pitch)
{
    if(!resident_rows(ctx,first))return NULL;
    return resident_heap_cpu(&resident,first,end,pitch);
}
/* TDFXAdjustFrame writes VIDDESKTOPSTARTADDR (byte address). The emergency
 * reset bypasses the X server scope and performs that single MMIO store. */
static void scanout_home(void *ctx)
{
    (void)ctx;
    if(mapped[C_REGS])hw_write(NULL,VIDEO_DESKTOP_START_ADDR,0);
}
static int wait_vblank(void *ctx)
{ (void)ctx;return live() && ddx.port && !ddx.released?tdfx_port_wait_vblank(ddx.port):-EOPNOTSUPP; }
static int flip(void *ctx,uint32_t row,bool wait)
{
    (void)ctx;
    if(!live() || !ddx.port || ddx.released)return -EIO;
    if(row && (!resident_heap_live(&resident) || row<ddx.resident_first ||
       (uint64_t)row+engine.fb.height>ddx.resident_end))return -EINVAL;
    int e=tdfx_port_adjust_frame(ddx.port,row);
    return e?e:wait?wait_vblank(&engine):0;
}
static int resident_release(void *ctx)
{
    if(!resident.initialized || resident.claim<0)return 0;
    int e=op_sync(ctx);
    if(!e)scanout_home(ctx);
    if(!e)e=wait_vblank(ctx);
    if(!e && ddx.port)e=tdfx_port_resident_rows(ddx.port,0);
    if(e)return e;
    ddx.resident_first=ddx.resident_end=0;
    return resident_heap_release(&resident,engine.cpu_safe);
}
static int fifo_release(struct tdfx_engine *e)
{
    if (e != &engine || !live() || !ddx.screen) return -EIO;
    int x = tdfx_ddx_fifo_release(&ddx);
    if (x == -ETIMEDOUT) (void)reset_engine();
    else if (x) (void)fault("fifo_release");
    if (!x && board_idle(e)) {
        e->cpu_safe = false;
        (void)fault("board_idle");
        return -EIO;
    }
    return x ? -EIO : 0;
}
static int fifo_reclaim(struct tdfx_engine *e)
{
    if (e != &engine || !ddx.screen) return -EIO;
    if (board_idle(e)) {
        e->cpu_safe = false;
        (void)fault("board_idle");
        return -EIO;
    }
    int x = tdfx_ddx_fifo_reclaim(&ddx);
    if (x == -ETIMEDOUT) (void)reset_engine();
    else if (x) (void)fault("fifo_reclaim");
    return x ? -EIO : 0;
}
static int op_stop(void *ctx)
{
    (void)ctx;
    int e = 0;
    if (ddx.screen) {
        (void)tdfx_ddx_cursor_show(&ddx, false);
        e = tdfx3d_owner_stop(&engine);
        if (!e) e = resident_release(&engine);
        if (!e) e = tdfx_ddx_stop(&ddx); /* LeaveVT: the engine state and FIFO; the firmware's mode stays */
        if (e == -ETIMEDOUT) engine.cpu_safe = false;
    } else if (!tdfx_ddx_quiet(&ddx) && !ddx.lease) e = -EIO;
    if (!e && !engine.cpu_safe) e = -EIO;
    if (!e && !ddx.lease) e = release();
    if (e) { blocked = true; (void)fault("stop_failed"); return e; }
    engine.active = false; engine.shape = false;
    return 0;
}

/* Activation reference: every primitive against swdib on a saved 16x16
 * block, then the cursor register path. Raster differences are diagnostics
 * only (pixel_diagnostic.h); engine faults decide. */
static int activation_probe(void *arg)
{
    const struct fb_device *f = arg;
    const unsigned bytes = f->bpp / 8, pitch = 16 * bytes;
    uint8_t saved[16 * 16 * 4], reference[sizeof(saved)];
    struct fb_device ref = *f;
    ref.width = ref.height = 16; ref.pitch = pitch; ref.size = 16 * pitch; ref.mapped = reference;
    if (f->width < 16 || f->height < 16) return -EOPNOTSUPP;
    int e = op_sync(0);
    if (e) return e;
    for (unsigned y = 0; y < 16; y++) memcpy(saved + y * pitch, f->mapped + y * f->pitch, pitch);
    memcpy(reference, saved, ref.size);
    for (unsigned step = 0; step < 5 && !e; step++) {
        struct fb_rect r = {0, 0, 16, 16};
        if (step < 2) {
            if (step) r = (struct fb_rect){0, 0, 6, 6};
            uint32_t c = swdib_pack(f, step ? 0xce7312 : 0x39a6e7);
            e = op_fill(0, &r, c);
            if (!e) swdib_fill(&ref, &r, c);
        } else if (step < 4) {
            r = (struct fb_rect){step == 2 ? 0 : 4, step == 2 ? 0 : 4, 12, 12};
            int dst = step == 2 ? 4 : 0;
            e = op_copy(0, &r, dst, dst);
            if (!e) swdib_copy(&ref, &r, dst, dst);
        } else {
            const uint8_t bits[8] = {0x81, 0x42, 0x24, 0x18, 0x18, 0x24, 0x42, 0x81};
            uint32_t fg = swdib_pack(f, 0x57ad23), bg = swdib_pack(f, 0xcc318a);
            e = op_pattern(0, &r, bits, fg, bg);
            if (!e) swdib_pattern(&ref, &r, bits, fg, bg);
        }
        if (!e) e = op_sync(0);
        if (!e) for (unsigned y = 0; y < 16; y++)
            if (memcmp(reference + y * pitch, f->mapped + y * f->pitch, pitch)) { video_pixel_mismatch(); break; }
    }
    if (!e && (op_capabilities(0) & 2)) e = tdfx_cursor_check(&engine.ops, ktime_ticks() + 100, 0, 0);
    int quiet = op_sync(0);
    if (!quiet && engine.cpu_safe) {
        for (unsigned y = 0; y < 16; y++) memcpy(f->mapped + y * f->pitch, saved + y * pitch, pitch);
        framebuffer_write_drain();
    }
    if (e || quiet) { (void)fault("activation_failed"); return e ? e : quiet; }
    engine.operations = 0;
    return 0;
}
static void start_log(int e, const struct fb_device *f)
{
    struct tdfx_info info;
    tdfx_port_info(ddx.port, &info);
    klog("[tdfx] start result=%d reason=%s pci=121a:%04x sub=%04x:%04x mode=%ux%ux%u pitch=%u kept=%u vram=%u "
         "ddx_vram_kb=%u maxclock=%u fifo=%x cursor=%x accel=%u hw_cursor=%u vga_window=%u config_writes_refused=%u "
         "bios=%u/%s arena_peak=%u dies=%u pci_decode=%08x",
         e, ddx.reason ? ddx.reason : "none", xpci.device, ddx.subvendor, ddx.subdevice, f->width, f->height, f->bpp,
         f->pitch, (unsigned)info.scanout_kept, vram, info.video_ram_kb, info.max_clock_khz, layout.fifo, layout.cursor,
         (unsigned)info.accel, (unsigned)info.hw_cursor, (unsigned)vga_window, info.config_writes, rom_bytes, rom_reason,
         arena.peak, board.dies, board.decode);
}
static const struct accel_ops *start(const struct fb_device *f, struct vfs *unused)
{
    (void)unused;
    const struct pci_func *p = qualified(f);
    if (!p || !authorized || acquired || f != fbdev_get() || !adopt(p, f)) return 0;
    authorized = false; /* consume exactly one durable authorization */
    engine.fb = *f; engine.cpu_safe = true; engine.reason = "resource_unavailable";
    /* lowmem2: the X server records live in NORMAL pages taken now, before
     * any lease or register access; without them the firmware path stays. */
    if (tdfx_arena_reserve(&arena)) {
        engine.reason = "arena_no_memory";
        klog("[tdfx] start result=%d reason=arena_no_memory fallback=firmware", -ENOMEM);
        return 0;
    }
    if (acquire(f->size)) { tdfx_arena_trim(&arena); return 0; }
    xpci.primary = vga_window; /* without the A0000h window: mode-only save, as for a secondary head */
    {
        uint8_t probe_rom[64];
        (void)sv_rom(0, probe_rom, sizeof(probe_rom)); /* records whether the image reaches the port */
    }
    engine.io = io;
    engine.dies = board.dies;
    engine.cursor_offset = layout.fifo;
    engine.fifo_release = fifo_release; engine.fifo_reclaim = fifo_reclaim;
    engine.ops = (struct accel_ops){.ctx = &engine, .sync = op_sync, .copy_rect = op_copy, .fill_rect = op_fill,
        .pattern_rect = op_pattern, .cursor_set = op_cursor_set, .cursor_move = op_cursor_move,
        .cursor_show = op_cursor_show, .stop = op_stop, .capabilities = op_capabilities, .cpu_ready = op_cpu_ready,
         .set_pause = op_set_pause, .cursor_off = op_cursor_off, .dpms = op_dpms,
        .offscreen=resident_rows,.offscreen_cpu=resident_cpu,.resident_release=resident_release,
        .flip=flip,.wait_vblank=wait_vblank,.panic_home=scanout_home, .recover_engine = op_recover_engine};
    if (board.inherited) {
        /* fx-tdfxfin Part 11: normalize inherited SLI/AA before the DDX
         * reads the master (board_adopt). */
        int a = board_acquire();
        if (!a) a = board_adopt();
        klog("[tdfx] board adopted result=%d reason=%s at=%02x:%02x.%u value=%08x dies=%u inherited=%x",
             a, board.inherited_reason, p->bus, p->dev, board.inherited_fn, board.inherited_value, board.dies,
             board.inherited);
        if (a) {
            /* A failed rollback leaves decodes unproven: the guard
             * (fallback) keeps CPU access off until the next boot. */
            if (board_unadopt() || board_release() || release()) {
                blocked = true; engine.touched = true; engine.cpu_safe = false; (void)fault("board_rollback_failed");
            } else engine.reason = "board_adoption_refused";
            tdfx_arena_trim(&arena);
            return 0;
        }
    }
    int e = tdfx_ddx_start(&ddx, &xpci, f, vram);
    start_log(e, f);
    if (e) {
        /* The port left the adapter in the firmware's mode (a refused frame
         * never wrote a display register; a failed ScreenInit after the mode
         * was kept ran LeaveVT). Only an engine that stopped answering leaves
         * an unproved state. */
        if (e == -ETIMEDOUT) { engine.touched = true; engine.cpu_safe = false; (void)fault("engine_timeout"); blocked = true; return 0; }
        engine.reason = ddx.reason ? ddx.reason : "mode_refused";
        /* Part 13 (review r1 finding 2): release() begins with the board's
         * decode rollback (board_release), which can fail; a failure keeps
         * the claims and mappings, blocks the driver and is recorded. */
        if (board_unadopt() || release()) {
            blocked = true; engine.touched = true; engine.cpu_safe = false; (void)fault("board_rollback_failed");
            return 0;
        }
        tdfx_arena_trim(&arena); /* lowmem2: no live port block, no backing */
        return 0;
    }
    engine.touched = true; engine.active = true; engine.quarantined = false;
    if (!(tdfx_ddx_capabilities(&ddx) & 1) || fbdev_accel_probe(f, activation_probe, (void *)f)) {
        blocked = true;
        if (!engine.quarantined) (void)fault("no_primitive");
        if (engine.cpu_safe && !tdfx_ddx_stop(&ddx)) {
            if (board_unadopt() || release()) { engine.cpu_safe = false; (void)fault("board_rollback_failed"); }
        }
        return 0;
    }
    e = board_binding.active ? 0 : board_acquire(); /* an adopted board is already bound */
    if (e) {
        /* A partial PCI transaction is rolled back by release only while
         * every lease is still ours. Failed rollback keeps the mappings. */
        /* Stop the master's DDX FIFO before the whole-board idle proof and
         * assignment rollback. Its empty but enabled ring is still owned. */
        if (tdfx_ddx_stop(&ddx) || board_release() || release()) {
            blocked = true; engine.cpu_safe = false; (void)fault("board_rollback_failed");
        } else { engine.active = false; engine.reason = "board_resources_refused"; }
        return 0;
    }
    resident_heap_init(&resident,f,layout.fifo,4096,"tdfx-resident");
    board_commit();
    engine.reason = "active";
    return &engine.ops;
}
static const struct accel_ops *fallback(void)
{
    if (!engine.touched) return 0;
    (void)op_sync(0);
    if (engine.cpu_safe && !engine.active) return 0;
    return &engine.ops;
}

/* ---- the activation marker (DM8) ---- */
/* fx-folderids: tdfx<device>.cfg in the SETTINGS folder (system_settings_path). */
static bool marker_path(const struct pci_func *p, char out[80])
{
    static const char prefix[] = "tdfx", hex[] = "0123456789abcdef";
    char leaf[16];
    unsigned n = 0;
    for (; prefix[n]; n++) leaf[n] = prefix[n];
    for (int s = 12; s >= 0; s -= 4) leaf[n++] = hex[p->device >> s & 15];
    leaf[n++] = '.'; leaf[n++] = 'c'; leaf[n++] = 'f'; leaf[n++] = 'g'; leaf[n] = 0;
    return system_settings_path(out, 80, "C:", leaf);
}
static int marker(struct vfs *vfs, const struct pci_func *p, bool clear)
{
    if (!vfs || !vfs->volumes[2] || !vfs->volumes[2]->mounted) return -EIO;
    char path[80];
    if (!marker_path(p, path)) return -EINVAL;
    int err = vfs_table_open(vfs, &marker_table, 2);
    if (err) return err;
    if (!clear) {
        struct fat_entry entry;
        err = vfs_stat(marker_table, path, &entry);
        if (!err && entry.size) { engine.reason = "previous_attempt"; err = -EIO; goto out; }
        if (err && err != -FS_ENOENT) goto out;
    }
    if (vfs->volumes[2]->readonly) { err = -FS_EROFS; goto out; }
    int fd = vfs_open(marker_table, path, VFS_WRITE | VFS_CREATE, VFS_DENY_ALL, 0);
    if (fd < 0) { err = fd; goto out; }
    if (clear) err = vfs_truncate(marker_table, fd, 0);
    else {
        char text[] = "driver=tdfx pci=121a:0000 attempt\n";
        static const char hex[] = "0123456789abcdef";
        for (int i = 0; i < 4; i++) text[21 + i] = hex[p->device >> (12 - 4 * i) & 15];
        size_t done = 0;
        err = vfs_write(marker_table, fd, text, strlen(text), &done);
        if (!err && done != strlen(text)) err = -EIO;
    }
    if (!err) err = vfs_commit(marker_table, fd);
    int closed = vfs_close(marker_table, fd);
    if (!err) err = closed;
out:
    vfs_table_close(&marker_table);
    return err;
}
static int attempt_begin(struct vfs *vfs)
{
    authorized = false; render_vfs = vfs;
    const struct pci_func *p = qualified(fbdev_get());
    if (!p) return -EOPNOTSUPP;
    int err = marker(vfs, p, false);
    if (err) {
        blocked = true;
        if (!engine.reason || strncmp(engine.reason, "previous_attempt", sizeof("previous_attempt"))) engine.reason = "marker_unavailable";
    } else authorized = true;
    return err;
}
static int attempt_end(struct vfs *vfs)
{
    const struct pci_func *p = display_driver_owner();
    if (!p || !engine.active || engine.quarantined) return -EIO;
    return marker(vfs, p, true);
}
static int attempt_failed(struct vfs *vfs) { (void)vfs; authorized = false; blocked = true; return 0; /* retain committed marker */ }
/* Only a shared-3D-owner charge earns a bounded fresh production activation.
 * fbdev calls recover only after our stop has proved idle and released access. */
static unsigned recoveries;
static bool recoverable(const char *trigger, const char **why)
{
    (void)trigger;
    return accel_recovery_allowed(engine.quarantined, engine.reason, "3d_fault", blocked, recoveries, why);
}
static int recover(const char **why)
{
    if (!recoverable("mode_change", why)) return -EPERM;
    if (!engine.cpu_safe || acquired || ddx.screen) { *why = "unproven_stop"; return -EIO; }
    recoveries++;
    engine.quarantined = false; engine.active = false; engine.reason = 0;
    *why = "render3d_fault";
    return 0;
}
static bool summary(bool *ready, bool *used, const char **reason)
{
    *ready = engine.active && !engine.quarantined; *used = false;
    *reason = engine.reason; return true;
}
static void snapshot(struct ciuki_accel_info *out)
{
    *out = (struct ciuki_accel_info){.driver = CIUKI_ACCEL_DRIVER_LEGACY_NATIVE};
    out->capabilities = op_capabilities(0);
    out->quarantined = engine.quarantined; out->generation = engine.fb.generation;
    out->operations = engine.operations; out->idle_waits = engine.idle_waits; out->fallbacks = engine.fallbacks;
}
extern void tdfx3d_desktop_presented(uint32_t) __attribute__((weak));
static void record(void)
{
    tdfx3d_boot_diagnostic(&engine, render_vfs);
    static bool recorded;
    static unsigned last_state;
    static unsigned last_reset_successes, last_reset_failures;
    static const char *last_reason;
    unsigned state = (engine.active ? 1u : 0u) | (engine.quarantined ? 2u : 0u) | (engine.cpu_safe ? 4u : 0u);
    /* fbdev calls this after ordinary presentation too. Report state
     * changes only; serial logging must not dominate every desktop frame. */
    if (recorded && state == last_state && last_reason == engine.reason &&
        last_reset_successes == reset_successes && last_reset_failures == reset_failures) return;
    recorded = true; last_state = state; last_reason = engine.reason;
    last_reset_successes = reset_successes; last_reset_failures = reset_failures;
    struct tdfx_info info;
    tdfx_port_info(ddx.port, &info);
    klog("[accel] driver=tdfx ready=%u quarantine=%u cpu_ready=%u reason=%s ops=%llu engine_timeouts=%u "
         "retrace_timeouts=%u fifo_releases=%llu fifo_reclaims=%llu kept=%u dropped_ports=%u resets=%u reset_failures=%u",
         engine.active && !engine.quarantined, engine.quarantined, engine.cpu_safe, engine.reason, engine.operations,
         info.engine_timeouts, info.retrace_timeouts, info.fifo_releases, info.fifo_reclaims,
         (unsigned)info.scanout_kept, dropped_ports, reset_successes, reset_failures);
}
static void quarantine(const char *why) { tdfx_engine_quarantine(&engine, why); }
int tdfx_cursor_check(const struct accel_ops *ops, uint64_t deadline, bool (*cancel)(void *), void *ctx)
{
    if (!ops || !ops->cursor_set || !ops->cursor_move || !ops->cursor_show) return -EOPNOTSUPP;
    struct accel_cursor c = {.foreground = 0xffffff, .background = 0};
    c.mask[0] = 0x80000000u; c.image[0] = 0x80000000u;
    int err = 0;
    for (unsigned step = 0; step < 4 && !err; step++) {
        if (ktime_ticks() >= deadline || (cancel && cancel(ctx))) { err = ktime_ticks() >= deadline ? -ETIMEDOUT : -EINTR; break; }
        if (!step) err = ops->cursor_show(ops->ctx, false);
        else if (step == 1) err = ops->cursor_set(ops->ctx, &c);
        else if (step == 2) err = ops->cursor_move(ops->ctx, 0, 0);
        else err = ops->cursor_show(ops->ctx, true);
    }
    int hidden = ops->cursor_show(ops->ctx, false);
    return err ? err : hidden;
}

/* ---- application modes: the display service's mode-provider transaction ----
 * The shell screen's engine is stopped (LeaveVT) before begin; the service
 * restores and repaints the shell screen after end. The legacy VBE tuples
 * (640x480 and 800x600 at 8 and 16 bpp) are VESA DMT modes of the driver's
 * default list, programmed by TDFXModeInit. */
#define NATIVE_STRIKES 3u
static unsigned strikes;
static const struct pci_func *mode_pci;
static void *linear_window;
static volatile uint8_t *linear;
static uint32_t linear_phys;
static uint16_t linear_mode;
static int frame_handle;
static gen_t frame_generation;
static bool published, restore_failed;

/* fx-tdfxall: the inventory function 0 of f's device, when f is one of its
 * slave dies (companion); the board counts as one display. */
static bool slave_die(const struct pci_func *f)
{
    for (unsigned i = 0; f && f->fn && i < pci_count(); i++) {
        const struct pci_func *master = pci_get(i);
        if (master && master->class_code == 3 && companion(master, f)) return true;
    }
    return false;
}
static const struct pci_func *single_adapter(void)
{
    const struct pci_func *found = 0;
    unsigned displays = 0;
    for (unsigned i = 0; i < pci_count(); i++) {
        const struct pci_func *p = pci_get(i);
        if (p && p->class_code == 3 && !slave_die(p)) { displays++; found = p; }
    }
    return displays == 1 && probe_normalized(found) ? found : 0;
}
static bool mode_adapter(const struct pci_func *p) { return probe_normalized(p); }
static bool supported(const struct fb_device *f, uint16_t mode)
{
    const struct dos_video_mode *m = dos_video_mode(mode);
    const struct pci_func *p = single_adapter();
    struct xddx_layout l;
    struct xddx_mode want;
    uint32_t v = bootinfo_get()->display.vram_bytes;
    return strikes < NATIVE_STRIKES && !engine.quarantined && !blocked && dos_video_native_legacy(mode) && m && p &&
        f && f->present && (p->bar[1] & ~15u) == f->phys && f->size >= DOS_VBE_LEGACY_BYTES && v && v <= 0x4000000u &&
        !(v & (PAGE_SIZE - 1)) && tdfx_ddx_app_mode(p->device, m->width, m->height, m->bpp, m->pitch, v, &l, &want);
}
static int prepare(const struct fb_device *f, uint16_t mode)
{
    if (!supported(f, mode)) return -EOPNOTSUPP;
    if (ddx.lease || linear) return -EBUSY;
    mode_pci = single_adapter();
    linear_phys = f->phys;
    frame_handle = f->handle; frame_generation = f->generation;
    if (!linear_window) linear_window = vmm_reserve_mmio(DOS_VBE_LEGACY_BYTES);
    return linear_window ? 0 : -ENOMEM;
}
static bool frame_leased(void)
{
    /* fbdev_change_begin stopped the engine, revoked the screen aliases and
     * proved this lease idle; it is borrowed for the transaction only. */
    const struct resource *r = registry_get(frame_handle);
    return r && r->generation == frame_generation && r->state == RS_QUIESCING && r->type == RES_MMIO &&
        r->start == linear_phys && r->end - linear_phys >= DOS_VBE_LEGACY_BYTES;
}
static int enter(uint16_t mode)
{
    const struct dos_video_mode *m = dos_video_mode(mode);
    if (!m || !mode_pci || !adopt(mode_pci, 0) || board.inherited) return -EOPNOTSUPP;
    if (tdfx_arena_reserve(&arena)) {
        klog("[display] native_tdfx phase=enter mode=%x result=%d reason=arena_no_memory", mode, -ENOMEM);
        return -ENOMEM;
    }
    int e = acquire(DOS_VBE_LEGACY_BYTES);
    if (e) {
        tdfx_arena_trim(&arena);
        return e == -EINVAL ? -EOPNOTSUPP : e; /* an overlapping owner: the firmware path decides */
    }
    xpci.primary = vga_window;
    e = tdfx_ddx_lease_begin(&ddx, &xpci, m->width, m->height, m->bpp, m->pitch, vram);
    if (e) tdfx_arena_trim(&arena);
    klog("[display] native_tdfx phase=enter mode=%x result=%d", mode, e);
    return e;
}
static int provider_begin(uint16_t mode)
{
    linear_mode = 0; published = false; restore_failed = false;
    if (strikes >= NATIVE_STRIKES) return -EOPNOTSUPP;
    if (!mode_pci || !linear_window || ddx.lease || ddx.screen) return -EBUSY;
    int e = display_fullscreen_checkpoint("native-claim", 0);
    if (e) return e;
    if (!frame_leased()) return -EIO;
    e = enter(mode);
    if (e) {
        if (e != -EOPNOTSUPP) strikes++;
        return e; /* display_fullscreen_end owns the rollback (provider end) */
    }
    linear = vmm_replace_framebuffer(linear_window, DOS_VBE_LEGACY_BYTES, linear_phys, DOS_VBE_LEGACY_BYTES);
    if (!linear) return -ENOMEM;
    linear_mode = mode;
    return 0;
}
static int provider_set_mode(uint16_t mode)
{
    if (published) {
        /* fx-modeseam round 2: adopt only the presenter's next change lease of the frame fbdev
         * committed after this publication (fbdev_change_begin: not presented, quiescing, a new
         * claim); any other call is refused with no side effect. */
        const struct fb_device *f=fbdev_get();
        if (!f || f->present || f->phys!=linear_phys || (f->handle==frame_handle && f->generation==frame_generation))
            return -EIO;
        int kept_handle=frame_handle; gen_t kept_generation=frame_generation;
        frame_handle=f->handle; frame_generation=f->generation;
        if (!frame_leased()) { frame_handle=kept_handle; frame_generation=kept_generation; return -EIO; }
        published=false;
    }
    if (!ddx.lease || published) return -EIO;
    if (!dos_video_native_legacy(mode)) return -EOPNOTSUPP;
    if (!frame_leased()) return -EIO;
    linear_mode = 0;
    int e = enter(mode); /* SwitchMode inside one layout, else CloseScreen + ScreenInit */
    if (e) { if (e != -EOPNOTSUPP) strikes++; return e; }
    if (!linear) linear=vmm_replace_framebuffer(linear_window,DOS_VBE_LEGACY_BYTES,linear_phys,DOS_VBE_LEGACY_BYTES);
    if (!linear) return -ENOMEM;
    linear_mode = mode;
    return 0;
}
static int provider_end(void)
{
    linear_mode = 0;
    if (linear) vmm_revoke_mmio((void *)linear, DOS_VBE_LEGACY_BYTES);
    linear = 0;
    if (!ddx.lease && !acquired) return 0; /* begin never reached the adapter */
    int e = 0;
    if (ddx.lease) {
        /* After a published mode the engine's stop released the leases. */
        e = acquire(DOS_VBE_LEGACY_BYTES);
        if (!e) e = tdfx_ddx_lease_end(&ddx); /* LeaveVT: the shell screen's firmware mode */
    }
    klog("[display] native_tdfx phase=restore result=%d", e);
    restore_failed = e != 0;
    int released = release();
    return e ? e : released;
}
static void provider_complete(bool recovered)
{
    if (restore_failed && !recovered) strikes++;
    if (!recovered) return;
    restore_failed = false; published = false;
}
static int provider_write(uint32_t offset, const void *data, uint32_t bytes)
{
    if (!linear || offset > DOS_VBE_LEGACY_BYTES || bytes > DOS_VBE_LEGACY_BYTES - offset) return -EIO;
    const uint8_t *p = data;
    for (unsigned i = 0; i < bytes; i++) linear[offset + i] = p[i];
    return 0;
}
static int provider_lfb(struct display_lfb *out)
{
    const struct dos_video_mode *m = dos_video_mode(linear_mode);
    if (!out || !m || !linear || !frame_leased() || (linear_phys & (PAGE_SIZE - 1))) return -EOPNOTSUPP;
    uint32_t cache = 0;
    if (!vmm_cache_alias_ok(linear_phys, DOS_VBE_LEGACY_BYTES, cache)) {
        cache = PTE_PCD | PTE_PWT;
        if (!vmm_cache_alias_ok(linear_phys, DOS_VBE_LEGACY_BYTES, cache)) return -EOPNOTSUPP;
    }
    *out = (struct display_lfb){.physical = linear_phys, .bytes = DOS_VBE_LEGACY_BYTES, .pitch = m->pitch,
        .width = m->width, .height = m->height, .bpp = m->bpp, .cache_flags = cache, .mapped = linear};
    return 0;
}
static int provider_publish(struct fb_device *out)
{
    const struct dos_video_mode *m = dos_video_mode(linear_mode);
    struct display_lfb lfb;
    if (!out || !m || m->bpp != 16 || provider_lfb(&lfb)) return -EOPNOTSUPP;
    *out = (struct fb_device){.phys = lfb.physical, .size = m->pitch * m->height, .pitch = m->pitch,
        .width = m->width, .height = m->height, .bpp = m->bpp, .red_size = 5, .red_pos = 11,
        .green_size = 6, .green_pos = 5, .blue_size = 5, .mode_id = m->number};
    vmm_revoke_mmio((void *)linear, DOS_VBE_LEGACY_BYTES);
    linear = 0;
    published = true;
    /* fbdev claims the layout next; the engine's start takes the leases again. */
    return release();
}
static const struct display_mode_provider modes = {
    .supported = supported, .prepare = prepare, .begin = provider_begin,
    .write = provider_write, .end = provider_end, .complete = provider_complete,
    .lfb = provider_lfb, .publish = provider_publish,
    .indexed_dac_bits = 8, /* TDFXScreenInit: xf86HandleColormaps(pScreen, 256, 8, ...) */
    .set_mode = provider_set_mode
};

/* fx-kmod K2 (KM3, KM10.5, section 11): TDFX.CKM's exit returns the kernel MMIO windows this load
 * reserved once and kept across stops: the register, FIFO-top and VGA windows of window(), the DOS
 * full-screen window (prepare) and the 3D owner's heap windows. The settled stop revoked the
 * aliases and released the claims; an unsettled stop is QUARANTINED and never reaches exit. */
extern void tdfx3d_module_release(void);
/* KM10.4 step 4.3, KM10.5 step 9: the 3D qualification worker has left and is reaped before
 * anything else (lane unbind's join; never under a guard, so no unload leaves a zombie task). */
extern int tdfx3d_probe_join(void);
void tdfx_module_exit(void)
{
    resident_heap_destroy(&resident);
    (void)tdfx3d_probe_join();
    bool live = acquired || ddx.lease || ddx.screen || linear;
    for (unsigned i = 0; i < NCLAIMS && !live; i++) live = mapped[i] || claims[i] >= 0;
    if (!live) {
        for (unsigned i = 0; i < NCLAIMS; i++) {
            if (windows[i]) vmm_release_mmio(windows[i], window_bytes[i]);
            windows[i] = 0;
        }
        if (linear_window) vmm_release_mmio(linear_window, DOS_VBE_LEGACY_BYTES);
        linear_window = 0;
    }
    tdfx3d_module_release();
}
const struct display_driver tdfx_driver = {
    .render3d = &render_family,
    .id = "tdfx", .attempt_files = {"tdfx%04x.cfg", "accel-3d-tdfx-121a-%04x.cfg"},
    .attempt_3d_mask = 1u << 1, .name = "3dfx Banshee / Voodoo3 / VSA-100", .matches = matches,
    .match_count = ARRAY_SIZE(matches), .framebuffer_bar = 1,
    .probe = probe, .eligible = eligible, .start = start, .fallback = fallback,
    .attempt_retire = tdfx3d_owner_retire_marker,
    .attempt_begin = attempt_begin, .attempt_end = attempt_end, .attempt_failed = attempt_failed,
    .desktop_presented = tdfx3d_desktop_presented, .record = record, .quarantine = quarantine,
    .recoverable = recoverable, .recover = recover, .summary = summary, .snapshot = snapshot,
    .modes = &modes, .mode_adapter = mode_adapter, .cursor_test = tdfx_cursor_check,
    .companion = companion
};
