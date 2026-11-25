/* SPDX-License-Identifier: GPL-2.0-only
 * fx-nv30 rounds 3-4: the nv2d owner's platform for the Linux 6.1.100 nouveau
 * module (nouveau61/, docs/design/f7-family-nvidia-nv30.md decisions D1-D3,
 * D8, D9 and sections 15.4 and 16). nv2d stays the display owner of every
 * NVIDIA board; adapter.c qualify_3d sends a board whose PMC_BOOT_0 names
 * NV30-NV4x or an NV6x IGP here (nv2d_3d_port), never to the v3.3 port, and
 * an NV04-NV2x board never here: one 3D port per board.
 *
 * nv2d_nv61_probe is the hardware probe of the self-test check
 * (display.nouveau_port), as nv2d_mesa_probe is for the v3.3 port:
 *  - inside one fbdev presenter 3D section (mesalock, mesa_platform.c), the
 *    2D owner stops through its own path and lends PFIFO, PGRAPH and RAMIN
 *    (nv2d_mesa_stop: idle proof, cursor hidden, inactive);
 *  - the memory BARs are sized by the PCI procedure (PCI Local Bus 3.0
 *    6.2.5.1, as Linux drivers/pci/probe.c __pci_read_base: memory decoding
 *    off, all ones written, read back, restored) with interrupts off;
 *  - the owner's BAR0 claim covers 0x000000-0x80ffff; the rest of BAR0
 *    (nvkm maps the whole BAR, engine/device/base.c:2917-2921; the NV04 USER
 *    area of fifo/dmanv04.c:197 reaches 0x9fffff, the NV40 one of
 *    dmanv40.c:224 0xc1ffff) and, on NV40-class chips, the RAMIN BAR of
 *    instmem/nv40.c:250-256 are claimed for the probe only; BAR1 reaches only
 *    the 3D heap (the VRAM after the scanout, before the owner's tail; D3),
 *    which is also the shared layer's view of the aperture (struct
 *    linuxdrm_owner: TTM maps VRAM objects only there) and the range the
 *    module's VRAM manager is limited to (nouveau61/device.c reservations);
 *  - round 4: nv61_bind runs nouveau's own module init and PCI probe on the
 *    shared Linux DRM layer (nvkm bring-up, TTM, the kernel channel and its
 *    NV17 fences: nouveau_drm_device_init), nv61_smoke makes one fence round
 *    trip on the kernel channel (DMA fetch from the GART push buffer, PFIFO
 *    reference counter), nv61_unbind runs nouveau_drm_remove; the pages,
 *    time, waits and log are the layer's kernel platform (linuxdrm_init by
 *    the layer's kernel integration, fx-gpuplat); without it the bind
 *    answers -ENODEV and the probe says so;
 *  - the owner takes the engines back (nv2d_mesa_restart: setup and DM9
 *    comparison again), or stays quarantined when the port was lost.
 * The render3d backend of these boards is the layer's adapter
 * (linuxdrm_ciuki_driver) registered by the owner once the layer is in the
 * kernel (lead decision 1 of round 4: kernel link after the DRM units); until
 * then a passing probe reports -EOPNOTSUPP ("drm=bound") and OpenGL keeps
 * the software provider. Kernel log records: "[3d] nouveau61 probe ...". */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/mm.h>
#include <ciuki/ledger.h>
#include <ciuki/desktop.h>
#include <ciuki/fbdev.h>
#include <ciuki/registry.h>
#include <ciuki/display_driver.h>
#include "nv2d.h"
#include "nouveau61/nv61.h"
#include "../linuxdrm/linuxdrm.h"
#include "../render3d.h"

/* adapter.c: the owner's state and lending path (shared with mesa_platform.c). */
struct nv2d_mesa_view { struct nv2d *engine; struct fb_device fb; uint32_t bar0, bar1, bar1_bytes, vram_bytes; uint16_t device; };
int nv2d_mesa_view(struct nv2d_mesa_view *);
int nv2d_mesa_stop(void);
int nv2d_nv61_lend(int (*)(void *), void *);
int nv2d_mesa_restart(void);
void nv2d_mesa_unlend(void);
volatile uint8_t *nv2d_mesa_heap(uint32_t first, uint32_t bytes);
int nv2d_mesa_heap_release(void);

#define NV61_RAM_BUDGET (16u * 1024u * 1024u)   /* the module's TT/system pages (linuxdrm_owner ram_budget) */
#define NV61_COOKIE_BYTES (48u * 1024u * 1024u)  /* never-mapped ioremap cookie range (D9) */

struct claim { int handle; gen_t generation; void *window; volatile uint8_t *mapping; uint32_t phys, bytes, capacity; };

static struct {
    struct nv2d_mesa_view view;
    const struct pci_func *pci;
    volatile uint8_t *heap;
    uint32_t heap_first, heap_bytes, bar_bytes[6];
    struct claim bar0_tail, ramin;
    int ramin_bar;
    void *cookie;
    uint32_t generation;
    bool master, lost, probed;
    int result;
    /* Round 5 (DOS hand-off): the module bound beyond the probe and the
     * render3d service on it. Both stay NULL until the kernel link attaches
     * the layer's backend (round 4 lead decision 1); the probe binds and
     * unbinds inside its own presenter section. */
    struct nv61 *port;
    struct render3d_service *consumer;
    bool probing;
} nv;

static bool owner_valid(void)
{
    struct nv2d *g = nv.view.engine;
    return g && !g->quarantined && !nv.lost && g->io.valid && g->io.valid(g->io.ctx);
}
static void lose(void) { nv.lost = true; }

/* ---- PCI configuration of the owner's function ---------------------------- */
static uint32_t cfg_address(int where)
{
    const struct pci_func *p = nv.pci;
    return 0x80000000u | (uint32_t)p->bus << 16 | (uint32_t)p->dev << 11 | (uint32_t)p->fn << 8 | ((uint32_t)where & 0xfcu);
}
static uint32_t cfg_read32(int where) { outl(0xcf8, cfg_address(where)); return inl(0xcfc); }
static void cfg_write32(int where, uint32_t v) { outl(0xcf8, cfg_address(where)); outl(0xcfc, v); }
/* The Command register is written as a word (Linux pci_write_config_word):
 * a dword write would also write the Status register, whose error bits are
 * write-1-to-clear (PCI Local Bus 3.0 6.2.3), and clear them. */
static void cfg_write_command(uint16_t v) { outl(0xcf8, cfg_address(4)); cpu_outw(0xcfc, v); }

static int config_read(void *ctx, int where, uint32_t *value, int bytes)
{
    (void)ctx;
    if (!nv.pci || where < 0 || where > 255 || (bytes != 1 && bytes != 2 && bytes != 4) || (where & (bytes - 1)))
        return -EINVAL;
    uint32_t f = irq_save();
    uint32_t d = cfg_read32(where);
    irq_restore(f);
    d >>= 8u * ((uint32_t)where & 3u);
    *value = bytes == 4 ? d : bytes == 2 ? d & 0xffffu : d & 0xffu;
    return 0;
}
/* nvkm writes configuration space only for bus mastering (pci_set_master);
 * anything else is refused and recorded (D9: no write the owner did not
 * review reaches the function). */
static int config_write(void *ctx, int where, uint32_t value, int bytes)
{
    (void)ctx;
    if (!nv.pci || where != 4 || bytes != 2) {
        klog("[3d] nouveau61 config write refused where=%d bytes=%d", where, bytes);
        return -EPERM;
    }
    uint32_t f = irq_save();
    uint32_t d = cfg_read32(4);
    int e = ((d ^ value) & 0xfffbu) ? -EPERM : 0;
    if (!e) cfg_write_command((uint16_t)value);
    irq_restore(f);
    if (e) klog("[3d] nouveau61 command write refused old=%04x new=%04x", d & 0xffffu, value & 0xffffu);
    return e;
}
static int bus_master(void *ctx, int enabled)
{
    uint32_t value;
    int e = config_read(ctx, 4, &value, 2);
    if (!e && (value == 0xffffu || !(value & 2u))) e = -EIO;
    if (!e) e = config_write(ctx, 4, enabled ? value | 4u : value & ~4u, 2);
    nv.master = enabled && !e;
    return e;
}

/* PCI 3.0 6.2.5.1 / Linux __pci_read_base: decoding off, all ones, read,
 * restore. Runs with interrupts off while the 2D owner is stopped, so no
 * CPU access can hit a BAR in between. 64-bit BARs take two slots. */
static void size_bars(void)
{
    uint32_t f = irq_save();
    uint16_t cmd = (uint16_t)cfg_read32(4);
    cfg_write_command(cmd & (uint16_t)~3u);
    for (int b = 0; b < 6; b++) {
        int where = 0x10 + 4 * b;
        uint32_t old = cfg_read32(where);
        nv.bar_bytes[b] = 0;
        if (old & 1u) continue;                     /* I/O BAR */
        cfg_write32(where, 0xffffffffu);
        uint32_t mask = cfg_read32(where) & ~15u;
        cfg_write32(where, old);
        if ((old & 6u) == 4u && b < 5) {            /* 64-bit: the upper half */
            uint32_t hi = cfg_read32(where + 4);
            cfg_write32(where + 4, 0xffffffffu);
            uint32_t hm = cfg_read32(where + 4);
            cfg_write32(where + 4, hi);
            if (hi || hm != 0xffffffffu) mask = 0;  /* above 4 GiB: not reachable here */
            nv.bar_bytes[b] = mask ? ~mask + 1u : 0;
            nv.bar_bytes[++b] = 0;
            continue;
        }
        nv.bar_bytes[b] = mask ? ~mask + 1u : 0;
    }
    cfg_write_command(cmd);
    irq_restore(f);
}

/* The VA window is reserved once per claim slot and reused by every later
 * probe (vmm.h: reserve once, replace after ownership is validated); round 6:
 * before, each probe reserved a new one. */
static int claim_map(struct claim *c, uint32_t phys, uint32_t bytes, const char *name)
{
    if (!c->window) {
        c->window = vmm_reserve_mmio(bytes);
        c->capacity = c->window ? bytes : 0;
    }
    if (!c->window || bytes > c->capacity) return -ENOMEM;
    c->handle = registry_claim(RES_MMIO, phys, phys + bytes, name, false);
    if (c->handle < 0) return -EBUSY;
    c->generation = registry_get((unsigned)c->handle)->generation;
    c->mapping = vmm_replace_mmio(c->window, c->capacity, phys, bytes);
    if (!c->mapping || registry_activate(c->handle, c->generation)) {
        if (c->mapping) vmm_revoke_mmio((void *)c->mapping, bytes);
        registry_quarantine(c->handle, c->generation);
        c->handle = -1;
        c->mapping = NULL;
        return -EIO;
    }
    c->phys = phys;
    c->bytes = bytes;
    return 0;
}
/* fx-nv30 round 6 (claim audit of the DOS hand-off): claim_map activates its
 * claim, and core/registry.c registry_release accepts only a CLAIMED claim
 * or a QUIESCING one whose idle proof passed; the round-3 release of the
 * ACTIVE claim was refused, so every probe's teardown lost the port and the
 * 2D owner was never taken back. The release now quiesces first with this
 * proof: the module is unbound (or never bound), so nothing maps or uses the
 * window any more; the CPU mapping goes before the claim. A lost port keeps
 * its claims quarantined (never released under an unproven writer). */
static struct claim *releasing;
static bool claim_unused(int handle, gen_t generation)
{
    struct claim *c = releasing;
    if (!c || handle != c->handle || generation != c->generation) return false;
    if (c->mapping) { vmm_revoke_mmio((void *)c->mapping, c->bytes); c->mapping = NULL; }
    return true;
}
static void claim_release(struct claim *c, bool unused)
{
    if (c->handle < 0) return;
    int e = -EIO;
    if (unused) {
        releasing = c;
        e = registry_quiesce(c->handle, c->generation, claim_unused);
        releasing = NULL;
        if (!e) e = registry_release(c->handle, c->generation);
    }
    if (e) {
        if (c->mapping) vmm_revoke_mmio((void *)c->mapping, c->bytes);
        registry_quarantine(c->handle, c->generation);
        lose();
    }
    c->handle = -1;
    c->mapping = NULL;
}

/* ---- register and memory access ------------------------------------------- */
static volatile uint8_t *at(int bar, uint32_t off, uint32_t bytes)
{
    if (!owner_valid()) return NULL;
    if (bar == 0 && off >= NV2D_MMIO_BYTES && nv.bar0_tail.mapping && off - NV2D_MMIO_BYTES + bytes <= nv.bar0_tail.bytes)
        return nv.bar0_tail.mapping + (off - NV2D_MMIO_BYTES);
    if (bar == 1 && nv.heap && off >= nv.heap_first && off - nv.heap_first + bytes <= nv.heap_bytes)
        return nv.heap + (off - nv.heap_first);
    if (bar == nv.ramin_bar && nv.ramin.mapping && off + bytes <= nv.ramin.bytes)
        return nv.ramin.mapping + off;
    return NULL;
}
static uint32_t read32(void *ctx, int bar, uint32_t off)
{
    (void)ctx;
    if (bar == 0 && off < NV2D_MMIO_BYTES && !(off & 3u) && owner_valid())
        return nv.view.engine->io.read(nv.view.engine->io.ctx, off);
    volatile uint8_t *p = (off & 3u) ? NULL : at(bar, off, 4);
    if (!p) { lose(); return UINT32_MAX; }
    return *(volatile uint32_t *)p;
}
static void write32(void *ctx, int bar, uint32_t off, uint32_t value)
{
    (void)ctx;
    if (bar == 0 && off < NV2D_MMIO_BYTES && !(off & 3u) && owner_valid()) {
        nv.view.engine->io.write(nv.view.engine->io.ctx, off, value);
        return;
    }
    volatile uint8_t *p = (off & 3u) ? NULL : at(bar, off, 4);
    if (!p) { lose(); return; }
    *(volatile uint32_t *)p = value;
}
static uint8_t read8(void *ctx, int bar, uint32_t off)
{
    (void)ctx;
    if (bar == 0 && off < NV2D_MMIO_BYTES && owner_valid())
        return nv.view.engine->io.read8(nv.view.engine->io.ctx, off);
    volatile uint8_t *p = at(bar, off, 1);
    if (!p) { lose(); return 0xff; }
    return *p;
}
static void write8(void *ctx, int bar, uint32_t off, uint8_t value)
{
    (void)ctx;
    if (bar == 0 && off < NV2D_MMIO_BYTES && owner_valid()) {
        nv.view.engine->io.write8(nv.view.engine->io.ctx, off, value);
        return;
    }
    volatile uint8_t *p = at(bar, off, 1);
    if (!p) { lose(); return; }
    *p = value;
}
static uint16_t read16(void *ctx, int bar, uint32_t off)
{
    if (bar == 0 && off < NV2D_MMIO_BYTES)
        return (uint16_t)(read8(ctx, bar, off) | read8(ctx, bar, off + 1u) << 8);
    volatile uint8_t *p = (off & 1u) ? NULL : at(bar, off, 2);
    if (!p) { lose(); return 0xffff; }
    return *(volatile uint16_t *)p;
}
static void write16(void *ctx, int bar, uint32_t off, uint16_t value)
{
    if (bar == 0 && off < NV2D_MMIO_BYTES) {
        write8(ctx, bar, off, (uint8_t)value);
        write8(ctx, bar, off + 1u, (uint8_t)(value >> 8));
        return;
    }
    volatile uint8_t *p = (off & 1u) ? NULL : at(bar, off, 2);
    if (!p) { lose(); return; }
    *(volatile uint16_t *)p = value;
}
/* The VGA ports nvkm's disp/vga.c helpers may use; nothing else. */
static uint8_t port_in(void *ctx, uint16_t port)
{
    (void)ctx;
    return port >= 0x3b0 && port <= 0x3df ? inb(port) : 0xff;
}
static void port_out(void *ctx, uint16_t port, uint8_t value)
{
    (void)ctx;
    if (port >= 0x3b0 && port <= 0x3df) outb(port, value);
    else lose();
}
/* Round 4: allocation, time, pages, DMA and the log are the shared layer's
 * kernel platform (struct linuxdrm_platform); the owner gives the module only
 * its function's registers, configuration cycles and VGA ports. */
static const struct nv61_io io = {.read = read32, .write = write32, .read16 = read16, .write16 = write16,
    .read8 = read8, .write8 = write8, .config_read = config_read, .config_write = config_write,
    .port_in = port_in, .port_out = port_out, .bus_master = bus_master};

/* D3: the 3D heap is the VRAM from the first 1 MiB boundary after the
 * scanout to the owner's tail (nv2d_tail_bytes); nvkm's RAMIN reservation
 * at the top of VRAM is reached through BAR0 PRAMIN or the RAMIN BAR. */
static int layout(void)
{
    uint32_t first = (nv.view.fb.size + 0xfffffu) & ~0xfffffu;
    uint32_t end = nv.view.vram_bytes - nv2d_tail_bytes(nv2d_architecture(nv.view.device) >= 0x40 ? 0x40 : 0x30);
    if (end <= first || end - first < (4u << 20)) return -ENOSPC;
    if (!nv.heap) {
        nv.heap = nv2d_mesa_heap(first, end - first);
        if (!nv.heap) return -EBUSY;
        nv.heap_first = first;
        nv.heap_bytes = end - first;
    }
    if (!nv.cookie) nv.cookie = vmm_reserve_mmio(NV61_COOKIE_BYTES);
    return nv.cookie ? 0 : -ENOMEM;
}

static int config_of(struct nv61_config *c)
{
    const struct pci_func *p = nv.pci;
    uint32_t status = 0, cap = 0, id;
    *c = (struct nv61_config){.vendor = p->vendor, .device = p->device, .subsystem_vendor = p->sub_vendor,
        .subsystem_device = p->sub_device, .revision = p->revision, .bus = p->bus,
        .devfn = (uint8_t)(p->dev << 3 | p->fn), .irq = p->irq_line,
        .cookie_base = (uintptr_t)nv.cookie, .cookie_bytes = NV61_COOKIE_BYTES};
    /* capabilities list (PCI 3.0 6.7): AGP 0x02, PCI Express 0x10 */
    if (!config_read(NULL, 6, &status, 2) && (status & 0x10u) && !config_read(NULL, 0x34, &cap, 1))
        for (int n = 0; cap >= 0x40 && n < 48; n++) {
            if (config_read(NULL, (int)cap, &id, 2)) break;
            if ((id & 0xff) == 0x02) c->agp = 1;
            if ((id & 0xff) == 0x10) c->pcie = 1;
            cap = (id >> 8) & 0xfcu;
        }
    for (int b = 0; b < 6; b++) {
        c->bar_bus[b] = nv.bar_bytes[b] ? p->bar[b] & ~15u : 0;
        c->bar_bytes[b] = nv.bar_bytes[b];
    }
    if (c->bar_bus[0] != nv.view.bar0 || c->bar_bytes[0] < NV2D_MMIO_BYTES || c->bar_bus[1] != nv.view.bar1)
        return -ENODEV;   /* the owner's view and the function disagree */
    return 0;
}

/* nvkm instmem/nv40.c:250-256: BAR2 when present, else BAR3. */
static int map_windows(const struct nv61_config *c, bool curie)
{
    int e = 0;
    if (c->bar_bytes[0] > NV2D_MMIO_BYTES)
        e = claim_map(&nv.bar0_tail, c->bar_bus[0] + NV2D_MMIO_BYTES, c->bar_bytes[0] - NV2D_MMIO_BYTES, "nouveau61-mmio");
    nv.ramin_bar = -1;
    if (!e && curie) {
        nv.ramin_bar = c->bar_bytes[2] ? 2 : 3;
        e = c->bar_bytes[nv.ramin_bar] ? claim_map(&nv.ramin, c->bar_bus[nv.ramin_bar], c->bar_bytes[nv.ramin_bar],
                                                   "nouveau61-ramin") : -ENODEV;
    }
    return e;
}

/* The layer's view of the owner's function (linuxdrm.h struct
 * linuxdrm_owner): BAR1 is the 3D heap's window of the aperture (TTM maps
 * VRAM objects only there), vram_first/vram_bytes the heap (D3). */
static void owner_of(const struct nv61_config *c, struct linuxdrm_owner *o)
{
    const struct pci_func *p = nv.pci;
    *o = (struct linuxdrm_owner){.size = sizeof(*o), .name = "nv2d", .vendor = p->vendor, .device = p->device,
        .subsystem_vendor = p->sub_vendor, .subsystem_device = p->sub_device, .revision = p->revision,
        .bus = p->bus, .slot = p->dev, .function = p->fn, .pci_class = 0x030000u, .irq = p->irq_line,
        .vram_first = nv.heap_first, .vram_bytes = nv.heap_bytes, .ram_budget = NV61_RAM_BUDGET};
    for (int b = 0; b < 6; b++) {
        o->bar[b] = c->bar_bus[b];
        o->bar_bytes[b] = c->bar_bytes[b];
    }
    o->bar[1] = c->bar_bus[1] + nv.heap_first;
    o->bar_bytes[1] = nv.heap_bytes;
    o->bar_map[1] = (void *)nv.heap;
}

/* The port's teardown, shared by the probe's end and the owner stop: the
 * render3d service closed (its clients' DRM files released:
 * nouveau_drm_postclose idles and frees their channels), nouveau_drm_remove
 * (nv61_unbind), bus mastering off, the probe's claims released.
 * A service quarantined with nothing in flight stays retained and does not
 * block (render3d_close_retained, as the other owners); a busy service or a
 * DRM file still open keeps the refusal (its error, nothing changed). A
 * failed remove or a quarantined layer device loses the port: everything of
 * it stays retained and is never used again (-EIO). */
static int port_down(void)
{
    if (nv.consumer) {
        int c = render3d_close(nv.consumer);
        if (c && !render3d_close_retained(nv.consumer, c)) return c;
        if (c) nv.consumer->admission = false;
        else nv.consumer = NULL;
    }
    int e = 0;
    if (nv.port) {
        e = nv61_unbind(nv.port);
        if (e == -EBUSY && !linuxdrm_quarantined(nv61_device(nv.port)))
            return e;
        if (e) lose();
        else nv.port = NULL;
    }
    if (nv.master) (void)bus_master(NULL, 0);
    claim_release(&nv.ramin, !e && !nv.lost);
    claim_release(&nv.bar0_tail, !e && !nv.lost);
    /* round 6: the heap claim lives with the bind (adapter.c
     * nv2d_mesa_heap_release; a later mode's framebuffer may cover it) */
    if (nv.heap && !e && !nv.lost && nv2d_mesa_heap_release()) lose();
    if (!nv.lost) nv.heap = NULL;
    return e || nv.lost ? -EIO : 0;
}

/* fx-nv30 round 5 (directive item 4; docs/design/f7-family-nvidia-nv30.md
 * section 17.3): the DOS hand-off, the owner-stop/restore contract of the
 * other 3D owners (matrox3d_owner_stop, intel3d_owner_stop,
 * sis3d_owner_stop). nv2d's stop (engine.c) calls it while the engines are
 * lent to this port, under the presenter, before a mode change (DOS full
 * screen, a Win32 present lease, the desktop's own mode set) revokes the 2D
 * owner's mappings: the generation's qualification ends, the render3d
 * service is closed and the module unbound (port_down), and the engines go
 * back to the 2D owner, whose stop then proves PFIFO and PGRAPH stopped (a
 * lost port too: its stop's proof decides, a failed proof quarantines the 2D
 * owner and the mode set falls back to VESA). Restore: the mode set's 2D
 * start (nv2d_engine_init and the DM9 comparison) and a fresh probe and bind
 * in the new generation; nothing of the old generation is reused, since a
 * VBE mode set or a DOS program may write any VRAM below its frame size and
 * the VBIOS may reprogram the board (Windows 98 manages the video memory of
 * a full-screen MS-DOS session itself, Resource Kit wrkc25_3.htm: the PIF
 * settings "Retain video memory" and "video memory usage"). -EBUSY while a
 * probe runs; a busy client's error keeps the refusal with nothing changed. */
int nv2d_nv61_owner_stop(void)
{
    if (nv.probing) return -EBUSY;
    nv.probed = false;                 /* the qualification of this generation ends */
    int e = port_down();
    if (e && e != -EIO) {
        klog("[3d] nouveau61 stop refused=%d", e);
        return e;
    }
    nv2d_mesa_unlend();                /* the 2D stop proves the engines stopped */
    klog("[3d] nouveau61 stop result=%d lost=%d", e, nv.lost);
    return 0;
}
static int owner_stop(void *ctx) { (void)ctx; return nv2d_nv61_owner_stop(); }

int nv2d_nv61_probe(uint32_t generation)
{
    struct nv61_config cfg;
    struct nv61_stats st = {0};
    struct nv61 *port = NULL;
    int e = fbdev_render3d_enter(generation), created = -1;
    if (e) {
        klog("[3d] nouveau61 probe refused=%d", e);
        return e;
    }
    nv.generation = generation;
    nv.probing = true;
    nv.pci = display_driver_owner();
    nv.bar0_tail.handle = nv.ramin.handle = -1;
    e = nv.pci && !nv.lost ? nv2d_mesa_view(&nv.view) : -ENODEV;
    if (!e && nv2d_3d_port(nv.view.engine->io.read(nv.view.engine->io.ctx, 0)) != NV2D_3D_NV61) e = -ENODEV;
    if (!e) e = layout();
    bool lent = false;
    if (!e) {
        e = nv2d_nv61_lend(owner_stop, NULL);
        lent = !e;
    }
    if (!e) {
        size_bars();
        e = config_of(&cfg);
    }
    if (!e) e = map_windows(&cfg, nv2d_architecture(nv.view.device) >= 0x40 || (nv.view.device & 0xfff0) == 0x00f0);
    if (!e) {
        struct linuxdrm_owner owner;
        owner_of(&cfg, &owner);
        e = created = nv61_bind(&io, &cfg, &owner, &port);
        if (!e) {
            nv.port = port;
            e = nv61_smoke(port);
            nv61_get_stats(port, &st);
        }
    }
    {
        int d = port_down();           /* the same teardown as the owner stop */
        if (!e) e = d;
    }
    fbdev_render3d_leave();
    if (lent) {
        if (!nv.lost) {
            int r = nv2d_mesa_restart();
            if (!e) e = r;
        } else {
            nv2d_mesa_unlend();
        }
    }
    nv.probed = true;
    nv.probing = false;
    nv.result = e;
    klog("[3d] nouveau61 probe pci=10de:%04x result=%d bind=%d chipset=%02x ram=%u ram_user=%u bios=%02x.%02x.%02x.%02x "
         "channels=%u heap=%x+%x bars=%x/%x/%x/%x lost=%d drm=%s",
         nv.pci ? nv.pci->device : 0, e, created, st.chipset, (unsigned)(st.ram_size >> 20), (unsigned)(st.ram_user >> 20),
         st.bios_version[0], st.bios_version[1], st.bios_version[2], st.bios_version[3], st.channels_max,
         nv.heap_first, nv.heap_bytes, nv.bar_bytes[0], nv.bar_bytes[1], nv.bar_bytes[2], nv.bar_bytes[3], nv.lost,
         created == -ENODEV ? "layer-absent" : e ? "fail" : "bound");
    return e ? e : -EOPNOTSUPP;   /* no render3d backend before the kernel link (round 4 decision 1) */
}
