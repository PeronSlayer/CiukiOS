/* SPDX-License-Identifier: GPL-2.0-only
 * fx-nv30 round 3: the nv2d owner's platform for the Linux 6.1.100 nouveau
 * port (nouveau61/, docs/design/f7-family-nvidia-nv30.md decisions D1-D3,
 * D8, D9 and section 15.5). nv2d stays the display owner of every NVIDIA
 * board; adapter.c qualify_3d sends a board whose PMC_BOOT_0 names NV30-NV4x
 * or an NV6x IGP here (nv2d_3d_port), never to the v3.3 port, and an
 * NV04-NV2x board never here: one 3D port per board.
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
 *    the 3D heap (the VRAM after the scanout, before the owner's tail; D3);
 *  - nv61_create runs the original nvkm bring-up; a DMA channel with an M2MF
 *    object then fetches a bind and a NOP (the round-1 harness), proving the
 *    channel switch and DMA fetch on the board; nv61_destroy releases it;
 *  - the owner takes the engines back (nv2d_mesa_restart: setup and DM9
 *    comparison again), or stays quarantined when the port was lost.
 * Until the nouveau DRM units run on the shared GPU platform (section 15.6)
 * no render3d backend exists for these boards: a passing probe reports
 * -EOPNOTSUPP ("nvkm=pass drm=pending") and OpenGL keeps the software
 * provider. Kernel log records: "[3d] nouveau61 probe ...". */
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
#include "../render3d.h"

/* adapter.c: the owner's state and lending path (shared with mesa_platform.c). */
struct nv2d_mesa_view { struct nv2d *engine; struct fb_device fb; uint32_t bar0, bar1, bar1_bytes, vram_bytes; uint16_t device; };
int nv2d_mesa_view(struct nv2d_mesa_view *);
int nv2d_mesa_stop(void);
int nv2d_mesa_restart(void);
void nv2d_mesa_unlend(void);
volatile uint8_t *nv2d_mesa_heap(uint32_t first, uint32_t bytes);

#define NV61_RAM_BUDGET (2u * 1024u * 1024u)    /* pinned pages for nvkm's DMA allocations */
#define NV61_COOKIE_BYTES (48u * 1024u * 1024u)  /* never-mapped ioremap cookie range (D9) */
#define NV61_SMOKE_US 100000u

struct claim { int handle; gen_t generation; void *window; volatile uint8_t *mapping; uint32_t phys, bytes; };

static struct {
    struct nv2d_mesa_view view;
    const struct pci_func *pci;
    volatile uint8_t *heap;
    uint32_t heap_first, heap_bytes, bar_bytes[6];
    struct claim bar0_tail, ramin;
    int ramin_bar;
    void *cookie;
    uint32_t pages_phys, pages_count;
    uint8_t *page_used;
    struct mm_pin pin;
    uint32_t generation;
    bool master, lost, probed;
    int result;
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

static int claim_map(struct claim *c, uint32_t phys, uint32_t bytes, const char *name)
{
    c->handle = registry_claim(RES_MMIO, phys, phys + bytes, name, false);
    if (c->handle < 0) return -EBUSY;
    c->generation = registry_get((unsigned)c->handle)->generation;
    c->window = vmm_reserve_mmio(bytes);
    c->mapping = c->window ? vmm_replace_mmio(c->window, bytes, phys, bytes) : NULL;
    if (!c->mapping || registry_activate(c->handle, c->generation)) {
        registry_quarantine(c->handle, c->generation);
        c->handle = -1;
        c->mapping = NULL;
        return -EIO;
    }
    c->phys = phys;
    c->bytes = bytes;
    return 0;
}
static void claim_release(struct claim *c)
{
    if (c->handle >= 0 && registry_release(c->handle, c->generation)) lose();
    c->handle = -1;
    c->mapping = NULL;   /* the reserved window stays reserved (vmm has no unreserve) and is reused */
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
static uint64_t now_ns(void *ctx)
{
    (void)ctx;
    struct nv2d *g = nv.view.engine;
    return g ? g->io.now(g->io.ctx) * 1000u : 0;
}
static void delay_us(void *ctx, unsigned us)
{
    (void)ctx;
    if (nv.view.engine) nv.view.engine->io.delay(nv.view.engine->io.ctx, us);
}
static void *allocate(void *ctx, size_t bytes)
{
    (void)ctx;
    if (!bytes || bytes > 512u * 1024u - 16) return NULL;
    uint32_t *p = desktop_buffer_alloc((uint32_t)bytes + 16, MM_IO_REQUEST);
    if (p) { *p = (uint32_t)bytes + 16; return p + 4; }
    return NULL;
}
static void deallocate(void *ctx, void *pointer)
{
    (void)ctx;
    if (pointer) { uint32_t *p = (uint32_t *)pointer - 4; desktop_buffer_free(p, *p, MM_IO_REQUEST); }
}
/* Pinned DMA pages: one contiguous reservation below 1 GiB (as the v3.3
 * port's mesa_platform.c reserve_pages). */
static void *dma_page(void *ctx, uint32_t *bus)
{
    (void)ctx;
    for (uint32_t i = 0; i < nv.pages_count; i++) if (!nv.page_used[i]) {
        nv.page_used[i] = 1;
        *bus = nv.pages_phys + i * PAGE_SIZE;
        return P2V(*bus);
    }
    return NULL;
}
static void dma_page_free(void *ctx, void *pointer, uint32_t bus)
{
    (void)ctx;
    uint32_t i = (bus - nv.pages_phys) / PAGE_SIZE;
    if (bus < nv.pages_phys || i >= nv.pages_count || !nv.page_used[i] || pointer != P2V(bus)) { lose(); return; }
    nv.page_used[i] = 0;
}
static void log_line(void *ctx, const char *line)
{
    (void)ctx;
    if (line) klog("[3d] nouveau61 %s", line);
}
static const struct nv61_io io = {.alloc = allocate, .free = deallocate, .read = read32, .write = write32,
    .read16 = read16, .write16 = write16, .read8 = read8, .write8 = write8, .config_read = config_read,
    .config_write = config_write, .port_in = port_in, .port_out = port_out, .now_ns = now_ns, .delay_us = delay_us,
    .dma_alloc = dma_page, .dma_free = dma_page_free, .bus_master = bus_master, .log = log_line};

static void release_pages(void)
{
    if (nv.pages_count) {
        if (mm_unpin && mm_unpin(&nv.pin, nv.generation)) { lose(); return; }
        for (uint32_t i = 0; i < nv.pages_count; i++) mm_free(nv.pages_phys + i * PAGE_SIZE, MM_DMA);
    }
    if (nv.page_used) deallocate(NULL, nv.page_used);
    nv.page_used = NULL;
    nv.pages_count = 0;
}
static int reserve_pages(void)
{
    uint32_t pages = NV61_RAM_BUDGET / PAGE_SIZE;
    if (!mm_pin || !mm_unpin) return -EOPNOTSUPP;
    nv.page_used = allocate(NULL, pages);
    if (!nv.page_used) return -ENOMEM;
    memset(nv.page_used, 0, pages);
    uint32_t p = pmm_alloc_contig(pages);
    if (!p) { release_pages(); return -ENOMEM; }
    if ((uint64_t)p + NV61_RAM_BUDGET > 0x40000000ull || !vmm_cache_alias_ok(p, NV61_RAM_BUDGET, 0)) {
        for (uint32_t i = 0; i < pages; i++) pmm_free(p + i * PAGE_SIZE);
        release_pages();
        return -ENOMEM;
    }
    mm_claim(p, pages, MM_DMA);
    nv.pin = (struct mm_pin){.generation = nv.generation, .first_pfn = p / PAGE_SIZE, .pages = pages,
        .address_mask = UINT32_MAX, .alignment = PAGE_SIZE, .direction = MM_PIN_BIDIRECTIONAL};
    if (mm_pin(&nv.pin)) { mm_release(p, pages, MM_DMA); release_pages(); return -ENOMEM; }
    nv.pages_phys = p;
    nv.pages_count = pages;
    return 0;
}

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

/* The round-1 harness on the board: a DMA channel, an M2MF object, a bind
 * and a NOP fetched by the DMA pusher (GET reaches PUT), then teardown. */
static int smoke(struct nv61 *port)
{
    struct nv61_chan *ch = NULL;
    int e = nv61_chan_new(port, 0xbeef0201u, 0xbeef0202u, &ch);
    if (!e) e = nv61_chan_object(ch, 0xbeef3901u, 0x0039u);
    if (!e) {
        const uint32_t w[] = {1u << 18 | 2u << 13 | 0x0000u, 0xbeef3901u, 1u << 18 | 2u << 13 | 0x0100u, 0};
        e = nv61_chan_emit(ch, w, 4);
    }
    if (!e) e = nv61_chan_kick(ch);
    /* GET after the 32 skip words of nouveau_channel_init and our four */
    for (uint32_t waited = 0; !e && nv61_chan_get(ch) != (32u + 4u) * 4u; waited += 100) {
        if (nv61_poll(port)) e = -EIO;
        else if (waited >= NV61_SMOKE_US) e = -ETIMEDOUT;
        else delay_us(NULL, 100);
    }
    if (ch) nv61_chan_del(&ch);
    return e;
}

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
    nv.pci = display_driver_owner();
    nv.bar0_tail.handle = nv.ramin.handle = -1;
    e = nv.pci && !nv.lost ? nv2d_mesa_view(&nv.view) : -ENODEV;
    if (!e && nv2d_3d_port(nv.view.engine->io.read(nv.view.engine->io.ctx, 0)) != NV2D_3D_NV61) e = -ENODEV;
    if (!e) e = layout();
    if (!e) e = reserve_pages();
    bool lent = false;
    if (!e) {
        e = nv2d_mesa_stop();
        lent = !e;
    }
    if (!e) {
        size_bars();
        e = config_of(&cfg);
    }
    if (!e) e = map_windows(&cfg, nv2d_architecture(nv.view.device) >= 0x40 || (nv.view.device & 0xfff0) == 0x00f0);
    if (!e) {
        e = created = nv61_create(&io, &cfg, &port);
        if (!e) {
            nv61_get_stats(port, &st);
            e = smoke(port);
            int d = nv61_destroy(port);
            if (!e) e = d;
        }
    }
    if (nv.master) (void)bus_master(NULL, 0);
    fbdev_render3d_leave();
    claim_release(&nv.ramin);
    claim_release(&nv.bar0_tail);
    if (!nv.lost) release_pages();
    if (lent) {
        if (!nv.lost) {
            int r = nv2d_mesa_restart();
            if (!e) e = r;
        } else {
            nv2d_mesa_unlend();
        }
    }
    nv.probed = true;
    nv.result = e;
    klog("[3d] nouveau61 probe pci=10de:%04x result=%d create=%d chipset=%02x ram=%u ram_user=%u bios=%02x.%02x.%02x.%02x "
         "channels=%u bars=%x/%x/%x/%x lost=%d nvkm=%s drm=pending",
         nv.pci ? nv.pci->device : 0, e, created, st.chipset, (unsigned)(st.ram_size >> 20), (unsigned)(st.ram_user >> 20),
         st.bios_version[0], st.bios_version[1], st.bios_version[2], st.bios_version[3], st.channels_max,
         nv.bar_bytes[0], nv.bar_bytes[1], nv.bar_bytes[2], nv.bar_bytes[3], nv.lost, e ? "fail" : "pass");
    return e ? e : -EOPNOTSUPP;   /* no render3d backend before the DRM units (section 15.6) */
}
