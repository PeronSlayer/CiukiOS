/* SPDX-License-Identifier: GPL-2.0-only
 * fx-ddxnouveau Round 4: nv2d_nv61_start is the production DRM/KMS DDX
 * activation, lending this same owner and publishing a pinned front BO.
 * The historical rendering-only probe path described below remains for
 * diagnostics; the production path starts the DDX before publication.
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
 *  - the memory BAR sizes are the registry's (round 7: measured once at
 *    enumeration, core/registry.c pci_size_bars, as Linux
 *    drivers/pci/probe.c __pci_read_base; fx-gpuplat round 5, 14.10);
 *  - the owner's BAR0 claim covers 0x000000-0x80ffff; the rest of BAR0
 *    (nvkm maps the whole BAR, engine/device/base.c:2917-2921; the NV04 USER
 *    area of fifo/dmanv04.c:197 reaches 0x9fffff, the NV40 one of
 *    dmanv40.c:224 0xc1ffff) and, on NV40-class chips, the RAMIN BAR of
 *    instmem/nv40.c:250-256 are claimed for the probe only; round 8: BAR1
 *    is lent to the module whole, as upstream nouveau sees it
 *    (nouveau_bo.c:1128-1139, :1222: the aperture from offset 0,
 *    `mappable` its size), and the CPU reaches only the 3D heap of it (the
 *    VRAM after the scanout, before the owner's tail; D3) - mapped range by
 *    range when the module asks (io_map, as Linux ioremap does) and
 *    inserted in clients' mappings by the layer's rule (linuxdrm map.c
 *    vram_frame, client_bars) - which is also the range the module's VRAM
 *    manager is limited to (nouveau61/device.c reservations); the 2D
 *    owner's scanout, cursor and tail stay refused (its claims and D3);
 *  - round 4: nv61_bind runs nouveau's own module init and PCI probe on the
 *    shared Linux DRM layer (nvkm bring-up, TTM, the kernel channel and its
 *    NV17 fences: nouveau_drm_device_init), nv61_smoke makes one fence round
 *    trip on the kernel channel (DMA fetch from the GART push buffer, PFIFO
 *    reference counter), nv61_unbind runs nouveau_drm_remove; the pages,
 *    time, waits and log are the layer's kernel platform (round 7: the
 *    probe calls linuxdrm_kernel_init, once per boot, before the bind; a
 *    failed initialisation fails the probe with its error);
 *  - the owner takes the engines back (nv2d_mesa_restart: setup and DM9
 *    comparison again), or stays quarantined when the port was lost.
 * Round 8: the render3d backend of these boards (nv2d_nv61_backend, the
 * radeon2d kms_owner.c/vmwgfx_owner.c pattern) is the layer's adapter
 * (linuxdrm_ciuki_driver): a passing probe qualifies the generation, the
 * first client's OPEN binds the module inside one presenter section with
 * the 2D owner lent (reserve), the last CLOSE unbinds it and takes the 2D
 * engine back (unreserve), PRESENT copies the client's colour object to the
 * leased scanout after nouveau's own writers' wait (GEM_CPU_PREP). OpenGL
 * clients get CG_FAMILY_NV30 (ciukigl-nv30.dll). Kernel log records:
 * "[3d] nouveau61 probe ...", "[3d] nouveau61 load/unload ...".
 * Round 10 (directive "Round 10"; design 22.1): the module is bound to the
 * board once, as Linux binds nouveau at boot (nouveau_drm_init's
 * pci_register_driver probes the device once, nouveau_drm.c:762-834 and
 * 1371-1397), and stays bound while the board is the display device in
 * this mode: the 2D owner's start detects the board (nv2d_nv61_detected,
 * with fx-kmod the module's load at the same device binding), the bind runs
 * once after the desktop's first frame in the shared background worker
 * (render3d_probe_worker.h) under a Windows 98 Automatic Skip Driver
 * session marker (attempt.c display_attempt_session), or at the first GL
 * OPEN of the mode if that comes first (prepare). Display create/init,
 * DDC polling and the cursor objects therefore happen once per bind, not
 * per GL program; OPEN and CLOSE only open and close DRM files on the
 * bound device (reserve/unreserve). The bind ends at the 2D owner's stop
 * (a mode change, DOS full screen: the DOS hand-off contract of round 5,
 * since the firmware or a DOS program may reprogram the board) and the next
 * 2D start binds again. While bound the engines stay lent to the module:
 * the desktop draws on the CPU, as it did while a GL client was open
 * (D1/D2: one owner of PFIFO/PGRAPH per board). Records:
 * "[3d] nouveau61 bind ...", "[3d] nouveau61 attempt ...". */
#include <ciuki/kernel.h>
#include <ciuki/display.h>
#include <ciuki/power_source.h>
#include <ciuki/mtrr.h>
#include <ciuki/cpu.h>
#include <ciuki/mm.h>
#include <ciuki/kpages.h>
#include <ciuki/ledger.h>
#include <ciuki/desktop.h>
#include <ciuki/fbdev.h>
#include <ciuki/registry.h>
#include <ciuki/display_driver.h>
#include "nv2d.h"
#include "nouveau61/nv61.h"
#include "../linuxdrm/linuxdrm.h"
#include "../linuxdrm/kernel.h"      /* round 7: linuxdrm_kernel_init */
#include "../linuxdrm/adapter.h"     /* round 8: the render3d backend's wire */
#include "../render3d.h"
#include "../drm/drm.h"              /* round 8: drm_close_excluded (owner stop) */
#include "../render3d_probe_worker.h"  /* round 10: the bind after the desktop's first frame */
#include "../attempt_session.h"        /* round 10: the ASD session marker of the bind */
#include "ddx/nouveau_port.h"
#include "ddx_cursor.h"
#include "ddx/drm_linux.h"

/* adapter.c: the owner's state and lending path (shared with mesa_platform.c). */
struct nv2d_mesa_view { struct nv2d *engine; struct fb_device fb; uint32_t bar0, bar1, bar1_bytes, vram_bytes; uint16_t device; };
int nv2d_mesa_view(struct nv2d_mesa_view *);
int nv2d_mesa_stop(void);
int nv2d_nv61_lend(int (*)(void *), void *);
int nv2d_mesa_restart(void);
void nv2d_mesa_unlend(void);
int nv2d_nv61_heap(uint32_t first, uint32_t bytes);       /* round 8: the heap claim, no whole mapping */
int nv2d_mesa_heap_release(void);
/* Round 8: the kernel's write-combining services for an aperture alias
 * (fx-animfluid round 4; radeon2d kms_host.c uses them the same way). */
extern bool mtrr_framebuffer_extend(uint32_t, uint32_t) __attribute__((weak));
extern void *vmm_alias_write_combined(void *, uint32_t, uint32_t, uint32_t) __attribute__((weak));

#define NV61_RAM_BUDGET (16u * 1024u * 1024u)   /* the module's TT/system pages (linuxdrm_owner ram_budget) */
/* Round 8: the never-mapped ioremap cookie range (D9) is sized from the
 * board. nvkm ioremaps BAR0 whole (engine/device/base.c:2917-2921) once for
 * the detect-only device nouveau_drm_probe creates and deletes first and
 * once for the real one (nouveau_drm.c:773-791), and the NV40 RAMIN BAR
 * whole (instmem/nv40.c:250-256); plus the VBIOS images of the shadow
 * sources (port.c ciuki_nv61_map_ram) within NV61_COOKIE_SLACK. Cookie
 * space is never reused within a bind (a stale cookie stays invalid).
 * Measured by the module test (nv61_stats.cookie_used: NV34 32 MiB + 4 KiB,
 * NV40 48 MiB + 4 KiB with 16 MiB BARs). Reserved once per boot (the
 * kernel's MMIO region never frees, core/vmm.c); before, a fixed 48 MiB. */
#define NV61_COOKIE_SLACK (4u << 20)
/* Round 8: the on-demand mappings of the 3D heap (io_map): one window
 * reserved once per boot, pages handed out with an unmapped guard page
 * each; the largest single mapping is a PRESENT view of a colour buffer
 * (2048x1536x4 = 12 MiB; the layout's limit is the mode). 16 = the layer's
 * LDRM_MAX_IOMAPS (linuxdrm/mem.c). */
#define NV61_PAGE 4096u
#define NV61_IO_WINDOW (16u << 20)
#define NV61_IO_PAGES (NV61_IO_WINDOW / NV61_PAGE)
#define NV61_IO_MAPS 16u
/* include/uapi/drm/nouveau_drm.h (Linux 6.1.100): DRM_NOUVEAU_GEM_CPU_PREP
 * 0x42, DRM_IOW(DRM_COMMAND_BASE + 0x42, struct drm_nouveau_gem_cpu_prep
 * {__u32 handle; __u32 flags;}); flags 0: wait for the writers
 * (nouveau_gem.c nouveau_gem_ioctl_cpu_prep: dma_resv_usage_rw(false),
 * 30 s). include/uapi/drm/drm.h: DRM_COMMAND_BASE 0x40, DRM_IOCTL_BASE 'd'. */
#define NV61_GEM_CPU_PREP 0x40086482u

struct claim { int handle; gen_t generation; void *window; volatile uint8_t *mapping; uint32_t phys, bytes, capacity; };

static struct {
    struct nv2d_mesa_view view;
    const struct pci_func *pci;
    bool heap;                         /* round 8: the heap claim is held (no CPU mapping) */
    uint32_t heap_first, heap_bytes, bar_bytes[6], bar1_bus;
    struct claim bar0_tail, ramin;
    int ramin_bar;
    void *cookie;
    uint32_t cookie_capacity;          /* round 8: reserved once, sized by the first board */
    uint32_t generation;
    bool master, lost, probed;
    int result;
    /* Round 8: the on-demand mappings of the heap (io_map). */
    struct {
        void *window;
        uint32_t used[NV61_IO_PAGES / 32];
        /* Round A6: phys/uncached let a revoked mapping come back on the
         * same pages (pm_io_restore). */
        struct { uint32_t first, pages, bytes, phys; void *address; bool uncached; } maps[NV61_IO_MAPS];
        uint32_t live, total, wc, uc, refusals, leaked, pages_live, peak_pages;
    } io;
    /* Round 8: the render3d backend. qualified: a passing probe in
     * qualified_generation; loaded: the module bound for a client
     * (reserve..unreserve); stopping: inside the owner stop (no presenter
     * section of its own, no take-back). */
    bool qualified, loaded, stopping, registered;
    uint32_t qualified_generation;
    struct linuxdrm_ciuki_owner owner;
    struct nv2d_nv61_backend_stats r3;
    /* Round 5 (DOS hand-off): the module bound beyond the probe and the
     * render3d service on it. Round 8: port is set from the first client's
     * OPEN (reserve) to its last CLOSE (unreserve) and during the probe,
     * which binds and unbinds inside its own presenter section; consumer is
     * the attached render3d service (nv2d_nv61_backend). */
    struct nv61 *port;
    struct render3d_service *consumer;
    bool probing;
    /* Round 10: the bind at detection. detected: the generation whose 2D
     * start found this board (0: none); failed: the generation whose bind
     * failed (no retry in it); binding: a bind at work (the worker's, an
     * OPEN's or the self-test's); queued: the worker holds this generation;
     * retained: diagnostic attempt history or a failed store; it never
     * changes admission (fx-gpugates). */
    uint32_t detected, failed;
    bool binding, queued, retained;
    struct vfs *marker_vfs;
    uint64_t (*now)(void *);
    void *now_ctx;
    /* Production DDX, on this owner's one DRM device (Round 4). */
    bool display, published, ddx_idle;
    struct xddx *ddx;
    struct nouveau_ddx_drm drm;
    struct xddx_services services;
    struct fb_device front;
    uint32_t resident_rows,scanout_offset,scanout_row,scanout_heads;
    bool resident_enabled;
    struct linuxdrm_bo_view present_view;
    void *present_pin;                 /* retained with the view on release failure */
    /* fx-nvops round A6 (docs/design/f7-family-nvidia-nv30.md section 33):
     * Stand by of the KMS display, retained. ddx_layout/ddx_mode: the
     * DDX's screen at its start (EnterVT sets the same again). away: the
     * accelerator's power(false) ran (LeaveVT, the front withdrawn from
     * fbdev); held: the layer device is held across the cycle; suspending/
     * resuming: inside nv61_suspend/nv61_resume, the only time power_ready
     * answers 0; suspended: the module in system sleep (D3hot proven);
     * io_revoked: the module's io mappings have no CPU pages (VA kept). */
    struct xddx_layout ddx_layout;
    struct xddx_mode ddx_mode;
    struct {
        bool away, held, suspending, resuming, suspended, io_revoked;
        uint32_t suspends, resumes, refusals, failures;
        int last_error;
        const char *reason;
        /* fx-gpunv review r1 finding 3: the containment after a failed
         * cycle (pm_contain): its answer and the Command read back. */
        int contain_error;
        uint16_t contain_command;
    } pm;
} nv;

static bool owner_valid(void)
{
    struct nv2d *g = nv.view.engine;
    return g && !g->quarantined && !nv.lost && g->io.valid && g->io.valid(g->io.ctx);
}
static void lose(void) { nv.lost = true; }

/* ---- PCI configuration: the shared bound-owner backend ---------------- */
#include "mesa_pci.h"
static int config_peer_read(void *ctx, uint16_t bdf, unsigned offset, unsigned width, uint32_t *value)
{
    (void)ctx;
    return nv2d_pci_read(nv.lost, bdf, offset, width, value);
}
static int config_read(void *ctx, int where, uint32_t *value, int bytes)
{
    (void)ctx;
    if (!nv.pci) return -ENODEV;
    /* Configuration remains reachable for DMA disable after MMIO loss. */
    return nv2d_pci_read(false, (uint16_t)nv.pci->bus << 8 | nv.pci->dev << 3 | nv.pci->fn,
                        (unsigned)where, (unsigned)bytes, value);
}
static int config_write(void *ctx, int where, uint32_t value, int bytes)
{
    (void)ctx;
    if (!nv.pci) return -ENODEV;
    if (nv.lost) {
        /* Loss never authorizes other writes or another DMA enable. */
        if (where != 4 || bytes != 2 || (value & 4u)) return -EIO;
        int e = nv2d_pci_master_command(0);
        if (!e) nv.master = false;
        return e;
    }
    uint16_t bdf = (uint16_t)nv.pci->bus << 8 | nv.pci->dev << 3 | nv.pci->fn;
    int e = nv2d_pci_write(nv.lost, bdf, (unsigned)where, (unsigned)bytes, value);
    if (!e && where == 4 && bytes == 2) {
        uint32_t got;
        e = config_read(NULL, where, &got, bytes);
        if (!e && got != (value & 0xffffu)) e = -EIO;
        /* Clearing DMA ownership requires verified Command readback. */
        if (!e) nv.master = !!(value & 4u);
    }
    return e;
}
static int bus_master(void *ctx, int enabled)
{
    uint32_t value;
    int e = config_read(ctx, 4, &value, 2);
    if (e || value == 0xffffu) {
        /* An inaccessible bound function cannot prove DMA is disabled. */
        if (nv.pci) nv.master = true;
        return e ? e : -EIO;
    }
    if (value & 4u) nv.master = true;
    /* Disabling DMA must also work after memory decode was withdrawn.
     * Only enabling a new writer requires a live MMIO decoder. */
    if (enabled && !(value & 2u)) e = -EIO;
    if (!e) {
        /* An enable may have reached hardware even when its readback
         * fails. Keep that possible writer until a verified disable. */
        if (enabled || (value & 4u)) nv.master = true;
        e = config_write(ctx, 4, enabled ? value | 4u : value & ~4u, 2);
        if (!e) nv.master = enabled != 0;
    }
    return e;
}

/* Round 7 (fx-gpuplat round 5, gpu-platform-complete.md 14.10): the BAR
 * sizes are the registry's, measured once at enumeration as Linux
 * drivers/pci/probe.c __pci_read_base does (core/registry.c pci_size_bars);
 * the probe no longer sizes them itself (its own sizing writes ran with the
 * 2D owner stopped, rounds 3-6). I/O BARs stay 0 here: the module reaches
 * the VGA ports through the owner (nv61_io port_in/port_out), never an I/O
 * BAR; the upper half of a 64-bit BAR is 0 in the registry too. */
static void bar_sizes(void)
{
    for (unsigned b = 0; b < 6; b++)
        nv.bar_bytes[b] = (nv.pci->bar[b] & 1u) ? 0 : pci_bar_bytes(nv.pci, b);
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
    /* Round 8: BAR1 is never mapped whole; nvkm reaches VRAM through BAR1
     * only in devinit's meminit of an unPOSTed board (devinit/fbmem.h), never
     * on the POSTed boot display: refused (the port is lost, recorded). */
    if (bar == 1) {
        klog("[3d] nouveau61 BAR1 access %x+%u refused (no CPU window)", off, bytes);
        return NULL;
    }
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
static int panel_edid(void *ctx,uint8_t *out,unsigned bytes)
{
    (void)ctx;
    if (!out || !owner_valid()) return -ENODEV;
    return display_monitor_acpi_panel_edid(out,bytes);
}
static int lid_open(void *ctx)
{
    (void)ctx;
    if (!owner_valid()) return -ENODEV;
    uint32_t lid=power_source_lid();
    return lid<=1 ? (int)lid : -ENODEV;
}
static int system_supplied(void *ctx)
{
    (void)ctx;
    if (!owner_valid()) return -ENODEV;
    struct power_source_snapshot source;
    power_source_snapshot(&source);
    if (source.error) return source.error;
    if (!source.active) return 1; /* Linux: no supply class devices, mains */
    if (source.status.ac == POWER_SOURCE_UNKNOWN) return -ENODEV;
    return source.status.ac == 0 ? 0 : source.status.ac <= 2 ? 1 : -ENODEV;
}
/* Round 4: allocation, time, pages, DMA and the log are the shared layer's
 * kernel platform (struct linuxdrm_platform); the owner gives the module only
 * its function's registers, configuration cycles and VGA ports. */
static int power_ready(void *ctx, int state);   /* round A6, after the io mappings below */
static const struct nv61_io io = {.read = read32, .write = write32, .read16 = read16, .write16 = write16,
    .read8 = read8, .write8 = write8, .config_read = config_read, .config_write = config_write, .peer_read = config_peer_read,
    .port_in = port_in, .port_out = port_out, .bus_master = bus_master,
    .panel_edid = panel_edid, .lid_open = lid_open, .system_supplied = system_supplied,
    .power_ready = power_ready};

/* D3: the 3D heap is the VRAM from the first 1 MiB boundary after the
 * scanout to the owner's tail (nv2d_tail_bytes); nvkm's RAMIN reservation
 * at the top of VRAM is reached through BAR0 PRAMIN or the RAMIN BAR.
 * Round 9 (design 21.2): the heap also ends at nouveau's ram_user (nvkm's
 * instance memory at the end of VRAM is outside its TTM range manager,
 * nouveau_ttm.c:317, user.c:158-162): 6.5-8 MiB on NV40-class boards,
 * 512 KiB on NV3x, more than the owner's tail, so a heap ending at the tail
 * failed ciuki_nv61_reserve_vram on every board. nv.view.vram_bytes is the
 * owner's 2D window (adapter.c start: VRAM, the BAR1 aperture and the
 * firmware's figure, the smallest), so on a board with more VRAM than BAR1
 * the heap stays inside the CPU-reachable aperture, where upstream's
 * mappable range is (nouveau_bo.c:1222). */
static int layout(void)
{
    uint32_t first = (nv.view.fb.size + 0xfffffu) & ~0xfffffu;
    uint32_t end = nv.view.vram_bytes - nv2d_tail_bytes(nv2d_architecture(nv.view.device) >= 0x40 ? 0x40 : 0x30);
    uint64_t ram_user = nv61_ram_user(read32(NULL, 0, 0), read32(NULL, 0, 0x10020c), read32(NULL, 0, 0x1540));
    if (ram_user < end) end = (uint32_t)ram_user & ~(NV61_PAGE - 1u);
    if (end <= first || end - first < (4u << 20)) return -ENOSPC;
    if (!nv.heap) {
        int e = nv2d_nv61_heap(first, end - first);   /* round 8: claimed, mapped on demand (io_map) */
        if (e) return e;
        nv.heap = true;
        nv.heap_first = first;
        nv.heap_bytes = end - first;
    }
    return 0;
}

/* Round 8: the cookie range a bind of this board needs (NV61_COOKIE_SLACK). */
static uint32_t cookie_need(const struct nv61_config *c)
{
    uint64_t need = 2u * (uint64_t)c->bar_bytes[0] + NV61_COOKIE_SLACK;
    if (nv.ramin_bar >= 0) need += c->bar_bytes[nv.ramin_bar];
    need = (need + NV61_PAGE - 1u) & ~(uint64_t)(NV61_PAGE - 1u);
    return need > UINT32_MAX ? 0 : (uint32_t)need;
}
static int cookie_reserve(struct nv61_config *c)
{
    uint32_t need = cookie_need(c);
    if (!need) return -ENOMEM;
    if (!nv.cookie) {
        nv.cookie = vmm_reserve_mmio(need);
        nv.cookie_capacity = nv.cookie ? need : 0;
    }
    if (!nv.cookie || need > nv.cookie_capacity) return -ENOMEM;
    c->cookie_base = (uintptr_t)nv.cookie;
    c->cookie_bytes = nv.cookie_capacity;
    return 0;
}

static int config_of(struct nv61_config *c)
{
    const struct pci_func *p = nv.pci;
    uint32_t status = 0, cap = 0, id;
    *c = (struct nv61_config){.vendor = p->vendor, .device = p->device, .subsystem_vendor = p->sub_vendor,
        .subsystem_device = p->sub_device, .revision = p->revision, .bus = p->bus,
        .devfn = (uint8_t)(p->dev << 3 | p->fn), .irq = p->irq_line};   /* round 8: cookie_reserve */
    /* capabilities list (PCI 3.0 6.7): AGP 0x02, PCI Express 0x10 */
    if (!config_read(NULL, 6, &status, 2) && (status & 0x10u) && !config_read(NULL, 0x34, &cap, 1))
        /* Linux __pci_find_next_cap_ttl normalizes every pointer, also
         * the first one, before reading its header. */
        for (int n = 0; (cap &= 0xfcu) >= 0x40 && n < 48; n++) {
            if (config_read(NULL, (int)cap, &id, 2)) break;
            if ((id & 0xff) == 0xff) break; /* inaccessible header, as Linux */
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

/* ---- round 8: the heap's on-demand mappings (linuxdrm_owner.io_map) --------
 * TTM's ioremap of a VRAM object (ttm_bo_util.c ttm_bo_ioremap,
 * ttm_bo_vmap: BAR1 + the object's VRAM offset, write-combined) and the
 * layer's PRESENT view reach here through linuxdrm/mem.c ldrm_ioremap. Only
 * the 3D heap of BAR1 is mapped: the 2D owner's scanout, cursor and tail
 * (outside [heap_first, heap_first + heap_bytes)) and every other BAR are
 * refused, recorded. Write-combined as upstream nouveau maps the aperture
 * (nouveau_ttm.c:319-329 arch_io_reserve_memtype_wc/arch_phys_wc_add over
 * BAR1): the framebuffer's MTRR write-combining range grown over the range
 * and a PAT-index-0 alias of it (Intel SDM Vol. 3A 12.11-12.12; the
 * radeon2d kms_host.c map rule); where the kernel cannot, uncached; an
 * uncached request stays uncached; never write-back. */
static bool io_page_used(uint32_t p) { return nv.io.used[p >> 5] & (1u << (p & 31u)); }
static void io_pages_mark(uint32_t first, uint32_t count, bool used)
{
    for (uint32_t p = first; p < first + count; p++) {
        if (used) nv.io.used[p >> 5] |= 1u << (p & 31u);
        else nv.io.used[p >> 5] &= ~(1u << (p & 31u));
    }
}
static void *io_window_map(void *at, uint32_t capacity, uint32_t phys, uint32_t bytes, bool uncached, bool *wc)
{
    *wc = false;
    if (!uncached && mtrr_framebuffer_extend && vmm_alias_write_combined &&
        mtrr_framebuffer_extend(nv.bar1_bus, phys + bytes - nv.bar1_bus) && vmm_cache_alias_ok(phys, bytes, 0)) {
        void *v = vmm_alias_write_combined(at, capacity, phys, bytes);
        if (v) { *wc = true; return v; }
    }
    if (!vmm_cache_alias_ok(phys, bytes, PTE_PCD | PTE_PWT)) return NULL;
    return vmm_replace_mmio(at, capacity, phys, bytes);
}
static void *io_map(void *ctx, uint32_t bar, uint32_t offset, uint32_t bytes, int caching)
{
    (void)ctx;
    uint32_t rel = offset - nv.heap_first;
    if (bar != 1 || !nv.heap || !bytes || offset < nv.heap_first || rel >= nv.heap_bytes ||
        bytes > nv.heap_bytes - rel || (caching != LINUXDRM_CACHING_CACHED && caching != LINUXDRM_CACHING_WC &&
        caching != LINUXDRM_CACHING_UC) || !owner_valid() || nv.pm.io_revoked) {
        nv.io.refusals++;
        klog("[3d] nouveau61 io_map bar=%u %x+%x refused (outside the 3D heap %x+%x)", bar, offset, bytes,
             nv.heap_first, nv.heap_bytes);
        return NULL;
    }
    if (!nv.io.window) nv.io.window = vmm_reserve_mmio(NV61_IO_WINDOW);   /* once per boot */
    unsigned slot = NV61_IO_MAPS;
    for (unsigned i = 0; i < NV61_IO_MAPS; i++) if (!nv.io.maps[i].pages) { slot = i; break; }
    uint32_t phys = nv.bar1_bus + offset;
    uint64_t span = ((uint64_t)(phys & (NV61_PAGE - 1u)) + bytes + NV61_PAGE - 1u) & ~(uint64_t)(NV61_PAGE - 1u);
    uint64_t need = span / NV61_PAGE + 1u;   /* + an unmapped guard page */
    uint32_t first = NV61_IO_PAGES, run = 0;
    for (uint32_t p = 0; nv.io.window && slot < NV61_IO_MAPS && need <= NV61_IO_PAGES && p < NV61_IO_PAGES; p++) {
        if (io_page_used(p)) { run = 0; continue; }
        if (++run == need) { first = p + 1u - (uint32_t)need; break; }
    }
    if (first == NV61_IO_PAGES) {
        nv.io.refusals++;
        klog("[3d] nouveau61 io_map %x+%x refused (window full: %u maps, %u pages)", offset, bytes, nv.io.live,
             nv.io.pages_live);
        return NULL;
    }
    char *at = (char *)nv.io.window + (uint64_t)first * NV61_PAGE;
    bool wc = false;
    void *v = io_window_map(at, (uint32_t)span, phys, bytes, caching == LINUXDRM_CACHING_UC, &wc);
    if (v != at + (phys & (NV61_PAGE - 1u))) {
        if (v) vmm_revoke_mmio(v, bytes);
        nv.io.refusals++;
        klog("[3d] nouveau61 io_map %x+%x refused (kernel mapping)", offset, bytes);
        return NULL;
    }
    io_pages_mark(first, (uint32_t)need, true);
    nv.io.maps[slot].first = first;
    nv.io.maps[slot].pages = (uint32_t)need;
    nv.io.maps[slot].bytes = bytes;
    nv.io.maps[slot].phys = phys;
    nv.io.maps[slot].uncached = caching == LINUXDRM_CACHING_UC;
    nv.io.maps[slot].address = v;
    nv.io.live++;
    nv.io.total++;
    if (wc) nv.io.wc++;
    else nv.io.uc++;
    nv.io.pages_live += (uint32_t)need;
    if (nv.io.pages_live > nv.io.peak_pages) nv.io.peak_pages = nv.io.pages_live;
    return v;
}
static void io_drop(unsigned i)
{
    vmm_revoke_mmio(nv.io.maps[i].address, nv.io.maps[i].bytes);
    io_pages_mark(nv.io.maps[i].first, nv.io.maps[i].pages, false);
    nv.io.pages_live -= nv.io.maps[i].pages;
    nv.io.maps[i].pages = 0;
    nv.io.maps[i].address = NULL;
    nv.io.live--;
}
static void io_unmap(void *ctx, void *address, uint32_t bytes)
{
    (void)ctx;
    for (unsigned i = 0; i < NV61_IO_MAPS; i++)
        if (nv.io.maps[i].pages && nv.io.maps[i].address == address && nv.io.maps[i].bytes == bytes) {
            io_drop(i);
            return;
        }
    klog("[3d] nouveau61 io_unmap of an unknown mapping");
}
/* After a clean unbind nothing of the module maps the heap; a mapping left
 * (a module that never iounmapped) is revoked before the heap claim goes. */
static void io_revoke_all(void)
{
    for (unsigned i = 0; i < NV61_IO_MAPS; i++)
        if (nv.io.maps[i].pages) {
            nv.io.leaked++;
            io_drop(i);
        }
    nv.pm.io_revoked = false;
}

/* ---- fx-nvops round A6: the retained power cycle's CPU boundary --------
 * (docs/design/f7-family-nvidia-nv30.md section 33). In D3hot a function
 * answers configuration cycles only (PCI Bus Power Management Interface
 * Specification 1.2, the D3hot state: memory and I/O space disabled), so no
 * CPU view of BAR1 may stay usable. What nouveau_do_suspend leaves mapped
 * are the persistent kernel views of pinned objects (the NV17 fence page,
 * nv17_fence.c:131-141; the DDX's views, ddx/drm_linux.c map_file: pinned
 * before vmap). Their PTEs go (the VA stays reserved in the io window) and
 * come back on the same pages: a pinned object does not move
 * (ttm_resource_manager_evict_all skips pinned objects, ttm_bo.c v6.1.100
 * ttm_bo_pin). A later access between the two faults instead of reading a
 * powered-down aperture. */
static void pm_io_revoke(void)
{
    for (unsigned i = 0; i < NV61_IO_MAPS; i++)
        if (nv.io.maps[i].pages) vmm_revoke_mmio(nv.io.maps[i].address, nv.io.maps[i].bytes);
    nv.pm.io_revoked = true;
}
static int pm_io_restore(void)
{
    if (!nv.pm.io_revoked) return 0;
    for (unsigned i = 0; i < NV61_IO_MAPS; i++) {
        if (!nv.io.maps[i].pages) continue;
        char *at = (char *)nv.io.window + (uint64_t)nv.io.maps[i].first * NV61_PAGE;
        bool wc = false;
        void *v = io_window_map(at, (nv.io.maps[i].pages - 1u) * NV61_PAGE, nv.io.maps[i].phys,
                                nv.io.maps[i].bytes, nv.io.maps[i].uncached, &wc);
        if (v != nv.io.maps[i].address) {
            if (v) vmm_revoke_mmio(v, nv.io.maps[i].bytes);
            klog("[3d] nouveau61 power io_map %x+%x not restored", nv.io.maps[i].phys, nv.io.maps[i].bytes);
            return -EIO;
        }
    }
    nv.pm.io_revoked = false;
    return 0;
}
static int pm_refuse(const char *why, int e)
{
    nv.pm.refusals++;
    nv.pm.last_error = e;
    nv.pm.reason = why;
    klog("[3d] nouveau61 power refused=%d reason=%s", e, why);
    return e;
}
/* nv61_io power_ready (nv61.h): the proof nouveau61/pci.c asks before the
 * PMCSR write. D3hot only inside this owner's nv61_suspend, with the DDX
 * away (LeaveVT ran, fbdev's alias withdrawn), no render3d client or
 * present view, and the layer device held with exactly the DDX's pinned
 * views (no client file can map or ioctl, no layer poll or deferred work
 * runs); then the function's interrupt dispatch is suspended and the io
 * mappings revoked. D0 only inside nv61_resume, the mappings already back
 * (pm_resume_locked restores them before). Every other request: -EBUSY. */
#define NV61_PM_D0 0
#define NV61_PM_D3HOT 3
static int power_ready(void *ctx, int state)
{
    (void)ctx;
    struct linuxdrm_device *dev = nv.port ? nv61_device(nv.port) : NULL;
    if (state == NV61_PM_D0)
        return nv.pm.resuming && !nv.pm.io_revoked ? 0 : pm_refuse("d0_outside_resume", -EBUSY);
    if (state != NV61_PM_D3HOT) return pm_refuse("state", -EINVAL);
    const char *why = !nv.pm.suspending ? "d3_outside_suspend" : !nv.pm.away || nv.published ? "front_published" :
        nv.consumer ? "client" : nv.present_pin || nv.present_view.pixels ? "present_view" :
        !dev || !linuxdrm_device_held(dev) ? "not_held" : NULL;
    if (why) return pm_refuse(why, -EBUSY);
    int e = linuxdrm_irq_suspend(dev);
    if (e) return pm_refuse("irq_thread", e);
    pm_io_revoke();
    return 0;
}

/* The layer's view of the owner's function (linuxdrm.h struct
 * linuxdrm_owner). Round 8 (directive "Round 8"; design 20.2): BAR1 is the
 * whole aperture, as upstream nouveau addresses it (nouveau_bo.c:1128-1139:
 * BAR1 + the object's VRAM offset; :1222 mappable = the BAR's size), with no
 * whole CPU mapping: the module's ioremaps of it are the owner's io_map
 * above (the heap only); vram_first/vram_bytes the heap (D3), the only VRAM
 * a client may map (linuxdrm map.c vram_frame), and only through BAR1
 * (client_bars: never at vram_first of BAR0's registers or the RAMIN BAR). */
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
    nv.bar1_bus = c->bar_bus[1];
    o->io_ctx = NULL;
    o->io_map = io_map;
    o->io_unmap = io_unmap;
    o->client_bars = 1u << 1;
}

/* The module's teardown, shared by the probe's end, the last client's CLOSE
 * (unreserve) and the owner stop: nouveau_drm_remove (nv61_unbind), bus
 * mastering off, the heap's io mappings and the probe's claims released.
 * A DRM file still open keeps the refusal (-EBUSY, nothing changed). A
 * failed remove or a quarantined layer device loses the port: everything of
 * it stays retained (claims, io mappings: the module may still reach them)
 * and is never used again (-EIO). */
static int module_down(void)
{
    if (nv.ddx) return -EBUSY; /* its files/maps must end before device remove */
    int e = 0;
    if (nv.port) {
        e = nv61_unbind(nv.port);
        if (e == -EBUSY && !linuxdrm_quarantined(nv61_device(nv.port)))
            return e;
        if (e) lose();
        else nv.port = NULL;
    }
    if (nv.master && bus_master(NULL, 0)) { lose(); e = -EIO; }
    if (!e && !nv.lost) io_revoke_all();   /* round 8: nothing of the module maps the heap any more */
    claim_release(&nv.ramin, !e && !nv.lost);
    claim_release(&nv.bar0_tail, !e && !nv.lost);
    /* round 6: the heap claim lives with the bind (adapter.c
     * nv2d_mesa_heap_release; a later mode's framebuffer may cover it) */
    if (nv.heap && !e && !nv.lost && nv2d_mesa_heap_release()) lose();
    if (!nv.lost) nv.heap = false;
    return e || nv.lost ? -EIO : 0;
}

static int owner_stop(void *ctx);
static int ddx_withdraw(void);

/* The module bound to the board (round 10: bind_board, once per mode
 * generation), inside the caller's presenter section: the 2D owner
 * lends PFIFO, PGRAPH and RAMIN (*lent), the heap is claimed, BAR0's rest and
 * the RAMIN BAR are claimed, the cookie range sized and the layer's view of
 * the function built; then nouveau's module init and PCI probe (nv61_bind).
 * *created is nv61_bind's answer (-1 when it was not reached). On an error
 * the caller tears down with module_down. */
static int port_up(struct nv61_config *cfg, bool *lent, int *created)
{
    *lent = false;
    *created = -1;
    nv.pci = display_driver_owner();
    if (nv.port) return -EBUSY;
    int e = nv.pci && !nv.lost ? nv2d_mesa_view(&nv.view) : -ENODEV;
    if (!e && nv2d_3d_port(nv.view.engine->io.read(nv.view.engine->io.ctx, 0)) != NV2D_3D_NV61) e = -ENODEV;
    if (!e) {
        /* Stop retires the 2D resident lease before the 3D heap planner
         * inspects free VRAM. Failure cleanup restarts the lent 2D owner. */
        e = nv2d_nv61_lend(owner_stop, NULL);
        *lent = !e;
    }
    if (!e) e = layout();
    if (!e) {
        bar_sizes();
        e = config_of(cfg);
    }
    /* engine.device is already resolved through the donor's PCX identity
     * register. nvkm selects nv04 versus nv40 instance memory from that
     * GPU, not from the bridge's 00f-series PCI alias. */
    if (!e) e = map_windows(cfg, nv2d_architecture(nv.view.device) >= 0x40);
    if (!e) e = cookie_reserve(cfg);
    if (!e) {
        struct linuxdrm_owner owner;
        struct nv61 *port = NULL;
        owner_of(cfg, &owner);
        /* Round 7: the layer's kernel platform, once per boot (linuxdrm/
         * kernel.c; fx-gpuplat round 5, one platform for every module): the
         * module's bind needs it (-ENODEV, "layer-absent", without). */
        e = linuxdrm_kernel_init();
        if (!e) e = *created = nv.display ? nv61_bind_display(&io, cfg, &owner, &port) :
                                           nv61_bind(&io, cfg, &owner, &port);
        if (!e) nv.port = port;
        else if (e == -EIO || e == -ETIMEDOUT) lose();
    }
    return e;
}

/* fx-nv30 round 5 (directive item 4; docs/design/f7-family-nvidia-nv30.md
 * section 17.3): the DOS hand-off, the owner-stop/restore contract of the
 * other 3D owners (matrox3d_owner_stop, intel3d_owner_stop,
 * sis3d_owner_stop). nv2d's stop (engine.c) calls it while the engines are
 * lent to this port, under the presenter, before a mode change (DOS full
 * screen, a Win32 present lease, the desktop's own mode set) revokes the 2D
 * owner's mappings: the generation's qualification ends; round 8: the open
 * client is closed as its CLOSE closes it (the adapter's drm_release, then
 * unreserve: nv61_unbind without a presenter section of its own and without
 * the take-back, stopping), under the service's DRM lifetime exclusion with
 * no request at work (drm.c drm_use), as the v3.3 port's owner stop
 * (mesa_platform.c nv2d_mesa_owner_stop); the render3d service is closed
 * (render3d_close); what is left of the module goes (module_down); the
 * engines go back to the 2D owner, whose stop then proves PFIFO and PGRAPH
 * stopped (a lost port too: its stop's proof decides, a failed proof
 * quarantines the 2D owner and the mode set falls back to VESA). Restore:
 * the mode set's 2D start (nv2d_engine_init and the DM9 comparison) and a
 * fresh probe and bind in the new generation; nothing of the old generation
 * is reused, since a VBE mode set or a DOS program may write any VRAM below
 * its frame size and the VBIOS may reprogram the board (Windows 98 manages
 * the video memory of a full-screen MS-DOS session itself, Resource Kit
 * wrkc25_3.htm: the PIF settings "Retain video memory" and "video memory
 * usage"). -EBUSY while a probe runs; a busy client's error keeps the
 * refusal with nothing changed. */
static int stop_refused(int e)
{
    klog("[3d] nouveau61 stop refused=%d", e);
    return e;
}
int nv2d_nv61_owner_stop(void)
{
    /* Round 10: a bind holds the presenter for everything it lends, so a
     * stop (under the presenter) never meets a half-bound port; only the
     * self-test's smoke (probing) refuses. */
    if (nv.probing) return stop_refused(-EBUSY);
    struct render3d_service *s = nv.consumer;
    nv.probed = false;                 /* the qualification of this generation ends */
    nv.qualified = false;
    nv.detected = 0;                   /* round 10: the next 2D start detects the board again */
    if (s && nv.lost) {
        if (!s->quarantined) render3d_device_lost(s);
        if (!render3d_close_retained(s, -EIO)) return stop_refused(-EBUSY);
        s->admission = false;
    } else if (s) {
        if (!render3d_drm_exclude(s)) return stop_refused(-EBUSY);   /* an OPEN, a CLOSE or a teardown at work */
        int e = __atomic_load_n(&s->drm_users, __ATOMIC_SEQ_CST) ? -EBUSY : 0;   /* a request at work */
        if (!e) {
            nv.stopping = true;
            e = drm_close_excluded(s);     /* the client's CLOSE; 0 without a client */
            nv.stopping = false;
        }
        render3d_drm_unexclude(s);
        if (e && !render3d_close_retained(s, e)) return stop_refused(e);
        if (e) {
            s->admission = false;          /* the close lost the port: retained for the boot */
        } else {
            int c = render3d_close(s);     /* no client: the admission closes, the backend detaches */
            if (c && !render3d_close_retained(s, c)) return stop_refused(c);
            if (c) s->admission = false;
        }
    }
    if (nv.display) {
        int c = ddx_withdraw();
        if (c) return stop_refused(c);
    }
    nv.stopping = true;
    int e = module_down();             /* round 10: the module bound since the detection */
    nv.stopping = false;
    if (e && e != -EIO) return stop_refused(e);
    /* A legacy rendering-only owner may prove its engines idle below,
     * but cannot take them back while PCI DMA disable is unproved. */
    if (e && (nv.display || nv.master)) return stop_refused(e);
    if (nv.loaded) nv.r3.unloads++;
    nv.loaded = false;
    nv.owner.device = NULL;
    nv.display = false;
    nv2d_mesa_unlend();                /* the 2D stop proves the engines stopped */
    klog("[3d] nouveau61 stop result=%d lost=%d", e, nv.lost);
    (void)bg_exit_request();           /* fx-kmod K2: a settled stop ends a bind worker still waiting for its frame */
    return 0;
}
static int owner_stop(void *ctx) { (void)ctx; return nv2d_nv61_owner_stop(); }

/* No legacy register access is needed by the KMS DDX. Required X service
 * callbacks refuse access; the actual KMS/channel/mapping calls use DRM. */
static int ddx_map(void *ctx, enum xddx_map_kind kind, uint64_t phys, uint32_t bytes, void **out)
{ (void)ctx; (void)kind; (void)phys; (void)bytes; *out=NULL; return -EOPNOTSUPP; }
static void ddx_unmap(void *ctx, enum xddx_map_kind kind, void *p, uint32_t bytes)
{ (void)ctx; (void)kind; (void)p; (void)bytes; }
static uint32_t ddx_read(void *ctx, uint32_t at, unsigned width)
{ (void)ctx; (void)at; (void)width; lose(); return UINT32_MAX; }
static void ddx_write(void *ctx, uint32_t at, unsigned width, uint32_t value)
{ (void)ctx; (void)at; (void)width; (void)value; lose(); }
static uint8_t ddx_in(void *ctx, uint16_t p) { (void)ctx; (void)p; lose(); return 255; }
static void ddx_out(void *ctx, uint16_t p, uint8_t v) { (void)ctx; (void)p; (void)v; lose(); }
static void ddx_delay(void *ctx, unsigned us)
{ (void)ctx; nv.view.engine->io.delay(nv.view.engine->io.ctx,us); }
static uint64_t ddx_now(void *ctx) { (void)ctx; return nv.now ? nv.now(nv.now_ctx) : 0; }
static void *ddx_alloc(void *ctx, size_t bytes)
{ (void)ctx; return bytes<=KHEAP_MAX_REQUEST ? kmalloc(bytes) : kpages_alloc(bytes); }
static void ddx_free(void *ctx, void *p, size_t bytes)
{ (void)ctx; if (bytes<=KHEAP_MAX_REQUEST) kfree(p); else kpages_free(p,bytes); }
static int ddx_quiesce(void *ctx) { (void)ctx; return nv.port && !nv.lost ? nv61_smoke(nv.port) : -EIO; }
static int ddx_result(int e)
{
    if (e && e!=-EOPNOTSUPP && e!=-EINVAL) {
        if (!nv.lost) klog("[accel] driver=nv2d nouveau_ddx fault=%d backing=retained",e);
        lose();
        nv.r3.last_error=e; nv.r3.reason="ddx_fault";
        nv.view.engine->cpu_safe=false;
        if (nv.consumer && !nv.consumer->quarantined) render3d_device_lost(nv.consumer);
    }
    return e;
}
static int ddx_sync(void *ctx)
{
    (void)ctx;
    if (nv.view.engine) nv.view.engine->waits++;
    nv.ddx_idle=false;
    int e=nv.ddx && owner_valid() ? ddx_result(nouveau_ddx_sync(nv.ddx)) : -EIO;
    nv.ddx_idle=!e;
    return e;
}
static bool ddx_cpu(void *ctx) { (void)ctx; return nv.published && nv.ddx_idle && owner_valid(); }
static unsigned ddx_caps(void *ctx)
{ (void)ctx; return nv.published && owner_valid() ? 1u | (nouveau_ddx_cursor_capable(nv.ddx) ? 2u : 0) : 0; }
/* One GEM scanout BO holds the primary and its resident rows. The kernel
 * GEM allocator owns/excludes the whole BO inside the existing heap claim;
 * neither the legacy 2D heap nor a second MMIO claim may alias that storage. */
static bool ddx_band(int32_t y,int32_t h)
{
    return y>=0 && h>=0 && ((uint64_t)(uint32_t)y+(uint32_t)h<=nv.front.height ||
        (nv.resident_enabled && (uint32_t)y>=nv.front.height &&
         (uint64_t)(uint32_t)y+(uint32_t)h<=nv.resident_rows));
}
static bool ddx_rect(const struct fb_rect *r)
{
    return r && r->x>=0 && r->width>=0 &&
        (uint64_t)(uint32_t)r->x+(uint32_t)r->width<=nv.front.width && ddx_band(r->y,r->height);
}
static uint32_t ddx_resident_rows(void *ctx,uint32_t *first)
{
    (void)ctx;if(first)*first=0;
    if(!ddx_cpu(NULL) || nv.resident_rows<=nv.front.height)return 0;
    if(!nv.resident_enabled) {
        if(nouveau_ddx_resident_rows(nv.ddx,nv.resident_rows))return 0;
        nv.resident_enabled=true;
    }
    if(first)*first=nv.front.height;return nv.resident_rows;
}
static int ddx_vblank(void *ctx)
{
    (void)ctx;struct nv2d *g=nv.view.engine;
    if(!owner_valid() || nv.pm.away || !g || !nv.scanout_heads || !g->io.read8 || !g->io.now || !g->io.delay)return -EOPNOTSUPP;
    uint32_t head=(nv.scanout_heads&1u)?0:0x2000u;
    uint64_t start=g->io.now(g->io.ctx);bool left=false;
    for(unsigned n=0;n<65536;n++) {
        uint8_t v=g->io.read8(g->io.ctx,NV2D_PCIO+head+0x3da);
        if(v==255)return -EIO;
        if(!(v&8u))left=true;else if(left)return 0;
        if(g->io.now(g->io.ctx)-start>=20000u)break;
        g->io.delay(g->io.ctx,1);
    }
    return -ETIMEDOUT;
}
static void ddx_panic_home(void *ctx)
{
    (void)ctx;struct nv2d *g=nv.view.engine;
    if(!g || !g->io.write || !nv.published)return;
    /* Linux dispnv04 hw.h nv_set_crtc_base: register-only display start.
     * Row 0 is this GEM BO's offset, not the original firmware VRAM base. */
    for(unsigned head=0;head<2;head++)if(nv.scanout_heads&(1u<<head))
        g->io.write(g->io.ctx,0x600800u+head*0x2000u,nv.scanout_offset);
    nv.scanout_row=0;
}
static int ddx_flip(void *ctx,uint32_t row,bool wait)
{
    (void)ctx;struct nv2d *g=nv.view.engine;
    if(!ddx_cpu(NULL) || !g || !nv.scanout_heads || !g->io.write || !g->io.read)return -EOPNOTSUPP;
    if(row && (!nv.resident_enabled || row<nv.front.height || (uint64_t)row+nv.front.height>nv.resident_rows))return -EINVAL;
    uint64_t offset=(uint64_t)nv.scanout_offset+(uint64_t)row*nv.front.pitch;
    if((offset&7u) || offset>UINT32_MAX)return -EINVAL;
    int e=ddx_sync(NULL);if(e)return e;
    for(unsigned head=0;head<2;head++)if(nv.scanout_heads&(1u<<head)) {
        g->io.write(g->io.ctx,0x600800u+head*0x2000u,(uint32_t)offset);
        if(g->io.read(g->io.ctx,0x600800u+head*0x2000u)!=(uint32_t)offset)return -EIO;
    }
    nv.scanout_row=row;return wait?ddx_vblank(NULL):0;
}
static int ddx_resident_release(void *ctx)
{
    (void)ctx;if(!nv.ddx)return 0;
    int e=ddx_sync(NULL);if(e)return e;
    if(nv.resident_enabled){e=ddx_flip(NULL,0,true);if(e)return e;}
    e=nouveau_ddx_resident_rows(nv.ddx,0);
    if(!e)nv.resident_enabled=false;return e;
}
static int ddx_write_rows(void *ctx,const struct fb_rect *dst,const struct fb_rect *clip,const void *rows,uint32_t stride)
{
    (void)ctx;
    if(!ddx_cpu(NULL) || !dst || !clip || !rows || dst->width<=0 || dst->height<=0 ||
        !ddx_rect(clip) || clip->x<dst->x || clip->y<dst->y ||
        (int64_t)clip->x+clip->width>(int64_t)dst->x+dst->width ||
        (int64_t)clip->y+clip->height>(int64_t)dst->y+dst->height ||
        (uint64_t)(uint32_t)dst->width*(nv.front.bpp/8u)>stride)return -EOPNOTSUPP;
    uint64_t extent=(uint64_t)((uint32_t)dst->height-1)*stride+(uint64_t)(uint32_t)dst->width*(nv.front.bpp/8u);
    if(extent>UINTPTR_MAX || (uintptr_t)rows>UINTPTR_MAX-(uintptr_t)extent)return -EINVAL;
    uintptr_t source=(uintptr_t)rows,base=(uintptr_t)nv.front.mapped;
    uint64_t video_bytes=(uint64_t)nv.front.pitch*nv.resident_rows;
    if(video_bytes>UINTPTR_MAX-base || (source<base+(uintptr_t)video_bytes && source+(uintptr_t)extent>base))return -EOPNOTSUPP;
    int e=ddx_sync(NULL);if(e)return e;
    size_t bytes=(size_t)(uint32_t)clip->width*(nv.front.bpp/8u);
    for(int32_t y=0;y<clip->height;y++) {
        uint8_t *out=nv.front.mapped+(size_t)(uint32_t)(clip->y+y)*nv.front.pitch+(uint32_t)clip->x*(nv.front.bpp/8u);
        const uint8_t *in=(const uint8_t *)rows+(size_t)(clip->y-dst->y+y)*stride+(uint32_t)(clip->x-dst->x)*(nv.front.bpp/8u);
        memcpy(out,in,bytes);
    }
    framebuffer_write_drain();return 0;
}
static int ddx_fill(void *ctx, const struct fb_rect *r, uint32_t pixel)
{
    (void)ctx;
    if (!ddx_cpu(NULL)) return -EIO;
    if (!ddx_rect(r)) return -EOPNOTSUPP;
    nv.ddx_idle=false; /* panic/console readers must see the in-flight writer */
    int e=ddx_result(nouveau_ddx_fill(nv.ddx,r->x,r->y,r->width,r->height,pixel));
    nv.ddx_idle=!e || e==-EOPNOTSUPP || e==-EINVAL;
    if (!e) nv.view.engine->operations++;
    return e;
}
static int ddx_copy(void *ctx, const struct fb_rect *r, int32_t x, int32_t y)
{
    (void)ctx;
    if (!ddx_cpu(NULL)) return -EIO;
    if (!ddx_rect(r)) return -EOPNOTSUPP;
    struct fb_rect dst={x,y,r->width,r->height};if(!ddx_rect(&dst))return -EOPNOTSUPP;
    nv.ddx_idle=false;
    int e=ddx_result(nouveau_ddx_copy(nv.ddx,r->x,r->y,x,y,r->width,r->height));
    nv.ddx_idle=!e || e==-EOPNOTSUPP || e==-EINVAL;
    if (!e) nv.view.engine->operations++;
    return e;
}
static int ddx_cursor_set(void *ctx, const struct accel_cursor *c)
{
    (void)ctx;
    if (!ddx_cpu(NULL)) return -EIO;
    nv.ddx_idle=false;
    int e=ddx_result(nv2d_ddx_cursor_set(nv.ddx,c,fbdev_get()));
    nv.ddx_idle=!e || e==-EINVAL || e==-EOPNOTSUPP;
    return e;
}
static int ddx_cursor_move(void *ctx, int32_t x, int32_t y)
{ (void)ctx; return ddx_cpu(NULL) ? ddx_result(nouveau_ddx_cursor_move(nv.ddx,x,y)) : -EIO; }
static int ddx_cursor_show(void *ctx, bool show)
{ (void)ctx; return ddx_cpu(NULL) ? ddx_result(nouveau_ddx_cursor_show(nv.ddx,show)) : -EIO; }
static int ddx_cursor_off(void *ctx) { return ddx_cursor_show(ctx,false); }
/* ---- fx-nvops round A6: Stand by, retained (design section 33) ----------
 * Linux keeps the bound nouveau device across system sleep
 * (nouveau_pmops_suspend/resume, nouveau_drm.c:960-1005) and X.Org's
 * xf86PM.c, without a driver PMEvent (xf86-video-nouveau 1.0.1 registers
 * none), suspends the server with LeaveVT and resumes it with EnterVT
 * (nv_driver.c:328-367 NVLeaveVT: drmDropMaster; NVEnterVT: drmSetMaster,
 * xf86SetDesiredModes on the same front). display.c's kept path
 * (power_suspend_kept) runs the cycle inside fbdev's power transaction,
 * the mode and generation kept:
 *   suspend: this accelerator's power(false) under the presenter (the
 *     engine idle, the cursor hidden, LeaveVT, fbdev's alias of the front
 *     withdrawn), then the display driver's power(false) outside it
 *     (nv2d_driver -> nv2d_nv61_power: the layer device held, nouveau's
 *     own suspend to D3hot through power_ready above);
 *   resume: the driver's power(true) (the io mappings back, nouveau's own
 *     resume, the hold released), then power(true) here (EnterVT, the
 *     DDX's same pinned front checked, published again).
 * VRAM has no power in S3: the front's content and the desktop's resident
 * cache are regenerated (fbdev invalidates its video cache at the resume,
 * the desktop repaints after display.c's change). A render3d client, a
 * flipped scanout row, a probe or a bind in progress refuse with -EBUSY:
 * display.c then takes the stop path (the device stopped and set again at
 * the resume, the client's device lost) as before this round. */
static int pm_reenter(void)
{
    int e = nouveau_ddx_enter(nv.ddx, &nv.ddx_layout, &nv.ddx_mode);
    /* xddx_leave forgets the resident rows (server.c); the BO keeps them. */
    if (!e && nv.resident_enabled) e = nouveau_ddx_resident_rows(nv.ddx, nv.resident_rows);
    struct nouveau_ddx_surface front = {0};
    if (!e) e = nouveau_ddx_surface(nv.ddx, &front);
    /* The DDX's mappings keep the front pinned, so EnterVT shows the same
     * object at the same place (nv04_display_init re-pins it, :147-160). */
    if (!e && (front.pixels != nv.front.mapped || front.offset != nv.scanout_offset ||
        front.pitch != nv.front.pitch || front.height != nv.resident_rows)) e = -EIO;
    if (e) return ddx_result(e == -EINVAL || e == -EOPNOTSUPP ? -EIO : e);
    nv.scanout_row = 0;
    nv.scanout_heads = 0;
    struct nv2d *g = nv.view.engine;
    if (g && g->io.read)
        for (unsigned head = 0; head < 2; head++)
            if (g->io.read(g->io.ctx, 0x600800u + head * 0x2000u) == nv.scanout_offset) nv.scanout_heads |= 1u << head;
    return 0;
}
static int ddx_power(void *ctx, bool resume)
{
    (void)ctx;
    if (!resume) {
        if (nv.pm.away) return 0;
        /* Lost, or not this owner's published front: as before this round
         * (no power op), display.c's stop path. */
        if (!nv.display || !nv.ddx || !nv.published || !nv.port || !owner_valid()) return -EOPNOTSUPP;
        if (nv.consumer) return pm_refuse("client", -EBUSY);
        if (nv.probing || nv.binding) return pm_refuse("bind", -EBUSY);
        if (nv.scanout_row) return pm_refuse("flipped", -EBUSY);
        if (nv.present_pin || nv.present_view.pixels) return pm_refuse("present_view", -EBUSY);
        int e = ddx_sync(NULL);
        if (e) return e;
        if (nouveau_ddx_cursor_capable(nv.ddx)) {
            e = ddx_result(nouveau_ddx_cursor_show(nv.ddx, false));
            if (e && e != -EOPNOTSUPP) return e;
        }
        e = nouveau_ddx_leave(nv.ddx);
        if (e) return ddx_result(e == -EBUSY ? -EIO : e);
        e = fbdev_accel_scanout(nv.generation, NULL);
        if (e) {
            int r = pm_reenter();
            klog("[3d] nouveau61 power withdraw=%d reenter=%d", e, r);
            return r ? r : e;
        }
        nv.published = false;
        nv.ddx_idle = false;
        nv.pm.away = true;
        return 0;
    }
    if (!nv.pm.away) return 0;
    /* The driver's resume did not run or failed: the device is lost. */
    if (nv.pm.suspended || nv.pm.held || nv.lost || !nv.ddx || !owner_valid()) return -EIO;
    int e = pm_reenter();
    if (!e) e = fbdev_accel_scanout(nv.generation, &nv.front);
    if (e) {
        klog("[3d] nouveau61 power resume publish=%d", e);
        return ddx_result(e == -EINVAL || e == -EOPNOTSUPP || e == -EBUSY ? -EIO : e);
    }
    nv.published = true;
    nv.ddx_idle = true;
    nv.pm.away = false;
    return 0;
}
static const struct accel_ops ddx_accel = {
    .sync=ddx_sync, .copy_rect=ddx_copy, .fill_rect=ddx_fill, .stop=owner_stop,
    .cpu_ready=ddx_cpu, .capabilities=ddx_caps, .offscreen=ddx_resident_rows,
    .cursor_set=ddx_cursor_set, .cursor_move=ddx_cursor_move, .cursor_show=ddx_cursor_show, .cursor_off=ddx_cursor_off,
    .resident_release=ddx_resident_release,.flip=ddx_flip,.wait_vblank=ddx_vblank,.panic_home=ddx_panic_home,.write_rect=ddx_write_rows,
    .power=ddx_power
};

/* The display driver's power (nv2d_driver.power -> nv2d_nv61_power),
 * outside the presenter, under the render3d service reservation (as the
 * v3.3 port's native_suspend/native_resume, mesa_platform.c): no client
 * OPEN, attach or request runs beside it. 1: not this owner's cycle (the
 * accelerator did not leave the DDX); the firmware's state save applies. */
/* fx-gpunv review r1 finding 3 (2026-12-20): a failed resume, or a suspend
 * that faulted after the owner's proof, leaves a function whose state is
 * unknown (nouveau_pmops_resume set bus mastering and nvkm re-armed PMC
 * interrupts, or the function stopped half way to D3hot). The quarantine
 * stops the layer's handler (linuxdrm/irq.c dispatchable), so before it
 * the function is contained through configuration space, which answers in
 * D3hot too: bus mastering off and INTx disabled in one Command write
 * (mesa_pci.h nv2d_pci_contain). config_write's lost branch admits only
 * the bus-master-off write, so this owner helper writes Command itself.
 * Nothing is freed: the claims, the port, the DDX and the backing stay. */
static void pm_contain(void)
{
    uint16_t command = 0xffffu;
    int e = nv.pci ? nv2d_pci_contain(&command) : -ENODEV;
    if (!e) nv.master = false;
    else nv.master = true;   /* a possible writer until a verified disable */
    nv.pm.contain_error = e;
    nv.pm.contain_command = command;
}
static int pm_suspend_locked(void *arg)
{
    (void)arg;
    if (!nv.pm.away) return 1;
    if (nv.pm.suspended || nv.pm.held) return -EBUSY;
    struct linuxdrm_device *dev = nv.port ? nv61_device(nv.port) : NULL;
    if (nv.lost || !dev || !owner_valid()) return pm_refuse("lost", -EIO);
    if (nv.consumer) return pm_refuse("client", -EBUSY);
    if (nv.probing || nv.binding) return pm_refuse("bind", -EBUSY);
    /* A layer operation (the IRQ thread's worker, a deferred run) may be
     * at work: bounded retries, then the stop path decides. */
    int e = -EBUSY;
    for (unsigned n = 0; n < 100 && e == -EBUSY; n++) {
        e = linuxdrm_device_hold_views(dev, nv.drm.views);
        if (e == -EBUSY) task_sleep_ms(1);
    }
    if (e) return pm_refuse("hold", e == -EIO ? -EIO : -EBUSY);
    nv.pm.held = true;
    nv.pm.suspending = true;
    e = nv61_suspend(nv.port);
    nv.pm.suspending = false;
    if (!e) {
        nv.pm.suspended = true;
        nv.pm.suspends++;
        klog("[3d] nouveau61 power phase=suspend result=0 views=%u io=%u", nv.drm.views, nv.io.live);
        return 0;
    }
    if (e != -EIO && !linuxdrm_quarantined(dev) && !linuxdrm_device_release(dev)) {
        nv.pm.held = false;
        return pm_refuse("module", e == -EOPNOTSUPP ? e : -EBUSY);   /* nouveau runs again in D0 */
    }
    /* A PCI fault or a failed undo: out of service, everything retained. */
    nv.pm.failures++;
    nv.pm.last_error = e;
    nv.pm.reason = "suspend_failed";
    lose();
    nv.r3.last_error = e; nv.r3.reason = "power_suspend_failed";
    if (nv.view.engine) nv.view.engine->cpu_safe = false;
    pm_contain();
    (void)linuxdrm_quarantine_by_owner(dev, "power-suspend");
    nv.pm.held = false;
    klog("[3d] nouveau61 power phase=suspend result=%d lost=1 contain=%d command=%04x", e, nv.pm.contain_error,
         nv.pm.contain_command);
    return -EIO;
}
static int pm_resume_locked(void *arg)
{
    (void)arg;
    if (!nv.pm.suspended) return 1;
    struct linuxdrm_device *dev = nv.port ? nv61_device(nv.port) : NULL;
    int e = dev ? pm_io_restore() : -EIO;
    if (!e) {
        nv.pm.resuming = true;
        e = nv61_resume(nv.port);
        nv.pm.resuming = false;
    }
    if (!e) e = linuxdrm_device_release(dev);
    nv.pm.suspended = false;
    if (!e) {
        nv.pm.held = false;
        nv.pm.resumes++;
        klog("[3d] nouveau61 power phase=resume result=0");
        return 0;
    }
    /* nouveau's resume has no unwind: the device is quarantined for the
     * boot, its claims and backing retained, as any loss of this owner. */
    nv.pm.failures++;
    nv.pm.last_error = e;
    nv.pm.reason = "resume_failed";
    lose();
    nv.r3.last_error = e; nv.r3.reason = "power_resume_failed";
    if (nv.view.engine) nv.view.engine->cpu_safe = false;
    pm_contain();
    if (dev) (void)linuxdrm_quarantine_by_owner(dev, "power-resume");
    nv.pm.held = false;
    klog("[3d] nouveau61 power phase=resume result=%d lost=1 contain=%d command=%04x", e, nv.pm.contain_error,
         nv.pm.contain_command);
    return -EIO;
}
int nv2d_nv61_power(bool resume)
{ return w32_render3d_locked(resume ? pm_resume_locked : pm_suspend_locked, NULL); }
static const struct accel_ops *ddx_fallback(void)
{ return nv.display && (nv.ddx || nv.lost) ? &ddx_accel : NULL; }

/* Caller owns fbdev_accel_probe's presenter and drawing claim. KMS changes
 * scanout only here; the original firmware view remains reserved for stop. */
const struct accel_ops *nv2d_nv61_start(const struct fb_device *fb)
{
    if (!fb || nv.port || nv.ddx || nv.lost) return NULL;
    nv.display=true; nv.generation=fb->generation;
    /* Round A6: a new bind starts outside any power cycle (the stop of the
     * old mode ended it; a lost one never gets here). */
    nv.pm.away=nv.pm.held=nv.pm.suspending=nv.pm.resuming=nv.pm.suspended=nv.pm.io_revoked=false;
    nv.bar0_tail.handle=nv.ramin.handle=-1;
    struct nv61_config cfg;
    int created=-1; bool lent=false;
    int e=port_up(&cfg,&lent,&created);
    if (!e) {
        nv.now=nv.view.engine->io.now; nv.now_ctx=nv.view.engine->io.ctx;
        nv.drm=(struct nouveau_ddx_drm){.device=nv.port,.pci={.vendor=nv.pci->vendor,
            .device=nv.pci->device,.revision=nv.pci->revision,.bus=nv.pci->bus,
            .dev=nv.pci->dev,.func=nv.pci->fn,.primary=true,.bar0=nv.view.bar0}};
        for (unsigned i=0;i<6;i++) { nv.drm.pci.bar[i]=cfg.bar_bus[i]; nv.drm.pci.bar_bytes[i]=cfg.bar_bytes[i]; }
        nv.services=(struct xddx_services){.map=ddx_map,.unmap=ddx_unmap,.reg_read=ddx_read,
            .reg_write=ddx_write,.port_in=ddx_in,.port_out=ddx_out,.delay_us=ddx_delay,
            .now_us=ddx_now,.alloc=ddx_alloc,.free=ddx_free,.gpu_quiesce=ddx_quiesce,
            .drm=&nouveau_ddx_drm_ops,.drm_ctx=&nv.drm};
    }
    struct nouveau_ddx_surface front={0};
    if (!e) {
        struct xddx_layout l={.bpp=fb->bpp,.depth=fb->red_size+fb->green_size+fb->blue_size,.pitch_pixels=fb->width};
        struct xddx_mode m={.width=fb->width,.height=fb->height,.refresh=60};
        nv.ddx_layout=l; nv.ddx_mode=m;   /* round A6: EnterVT's screen after Stand by */
        e=nouveau_ddx_start(&nv.drm.pci,&nv.services,&l,&m,&nv.ddx,&front);
        if(!e) {
            uint32_t rows=fb->height<=1024?fb->height*4u:4096u;
            if(rows>4096)rows=4096;
            /* An allocation refusal preserves the original valid scanout;
             * try the application's flip pair, then keep primary-only. */
            int extra=nouveau_ddx_reserve_rows(nv.ddx,rows,&front);
            if(extra==-ENOMEM && fb->height*2u<rows)extra=nouveau_ddx_reserve_rows(nv.ddx,fb->height*2u,&front);
            if(extra && extra!=-ENOMEM && extra!=-EOPNOTSUPP)e=extra;
            if(extra && !e)e=nouveau_ddx_surface(nv.ddx,&front);
        }
    }
    if (!e && (nv.lost || front.width!=fb->width || front.height<fb->height || front.bpp!=fb->bpp ||
        front.depth!=(uint32_t)(fb->red_size+fb->green_size+fb->blue_size) ||
        front.offset<nv.heap_first || front.offset+front.bytes<front.offset ||
        front.offset+front.bytes>(uint64_t)nv.heap_first+nv.heap_bytes ||
        (uint64_t)nv.bar1_bus+front.offset+front.bytes>UINT32_MAX)) e=-EIO;
    if (!e) {
        nv.front=*fb; nv.front.phys=nv.bar1_bus+(uint32_t)front.offset;
        nv.front.mapped=front.pixels; nv.front.pitch=front.pitch; nv.front.size=front.pitch*fb->height;
        nv.resident_rows=front.height;nv.resident_enabled=front.height>fb->height;
        nv.scanout_offset=(uint32_t)front.offset;nv.scanout_row=0;nv.scanout_heads=0;
        struct nv2d *g=nv.view.engine;
        if(g && g->io.read)for(unsigned head=0;head<2;head++)
            if(g->io.read(g->io.ctx,0x600800u+head*0x2000u)==nv.scanout_offset)nv.scanout_heads|=1u<<head;
        for (unsigned y=0;y<fb->height;y++)
            memcpy(nv.front.mapped+(size_t)y*nv.front.pitch,fb->mapped+(size_t)y*fb->pitch,fb->width*(fb->bpp/8));
        e=fbdev_accel_scanout(fb->generation,&nv.front);
        nv.published=!e;
    }
    if (!e) {
        nv.ddx_idle=true;
        nv.loaded=nv.qualified=nv.probed=true; nv.result=0;
        nv.qualified_generation=nv.generation; nv.detected=nv.generation;
        nv.owner.device=nv61_device(nv.port); nv.r3.loads++; nv.r3.reason="ddx_bound";
        return &ddx_accel;
    }
    nv.result=e; nv.r3.last_error=e; nv.r3.load_failures++; nv.failed=nv.generation;
    if (nv.ddx && nouveau_ddx_destroy(nv.ddx)) lose();
    else nv.ddx=NULL;
    if (!nv.lost && !module_down()) { nv.display=false; nv2d_mesa_unlend(); }
    else { lose(); if (nv.view.engine) nv.view.engine->cpu_safe=false; }
    return NULL;
}

static int ddx_withdraw(void)
{
    if (!nv.ddx) return nv.lost ? -EIO : 0;
    int e=ddx_resident_release(NULL);
    if (e) return e;
    if (nv.published) {
        const struct fb_device *old=&nv.view.fb;
        for (unsigned y=0;y<old->height;y++)
            memcpy(old->mapped+(size_t)y*old->pitch,nv.front.mapped+(size_t)y*nv.front.pitch,old->width*(old->bpp/8));
        e=fbdev_accel_scanout(nv.generation,NULL);
        if (e) return e;
        nv.published=false;
    }
    e=nouveau_ddx_destroy(nv.ddx);
    if (e) return ddx_result(e);
    nv.ddx=NULL;nv.resident_rows=nv.scanout_offset=nv.scanout_row=nv.scanout_heads=0;nv.resident_enabled=false;
    return 0;
}

/* ---- round 10: the bind at detection (design 22.1) -------------------------
 * Linux binds nouveau once, when its PCI driver is registered and the
 * device found (nouveau_drm_init -> pci_register_driver ->
 * nouveau_drm_probe), and keeps it bound until the device goes; the display
 * (nv04_display_create/init: CRTC and encoder state saved, the cursor
 * objects pinned, crtc.c:1320-1345), the output polling
 * (drm_kms_helper_poll_enable, nouveau_display.c:706-718) and the kernel
 * channel live as long as the binding. CiukiOS's device binding of the
 * display is the 2D owner's start (adapter.c start -> nv2d_nv61_detected);
 * fx-kmod loads the module there (kernel-modules.md: a display module loads
 * when its provider is nominated). The bind itself runs once per mode
 * generation, after the desktop's first frame, in the shared idle-priority
 * worker (render3d_probe_worker.h, as the other 3D owners' boot work), or at
 * the first GL OPEN of the mode if that comes first; the self-test's probe
 * uses the same bind. */

/* Windows 98 Automatic Skip Driver (Resource Kit ch. 27; attempt.c fx-glacc
 * and its session variant): the bind runs under a durable session marker of
 * its own key, so a bind that hangs the machine (nvkm's devinit, PGRAPH and
 * PFIFO bring-up, the display's probe, the first fence) leaves the marker
 * for the next boot's diagnostics; history never vetoes functional admission. A
 * BEGIN records the attempt; END follows the bind and its fence round
 * trip. Bounded background VFS request, as radeon2d kms_host.c marker. */
#define NV61_MARKER_KEY "3d-nouveau61"
#define NV61_MARKER_US 2000000u
static void marker_pause(void *ctx) { (void)ctx; task_sleep_ms(1); }
static uint64_t marker_now(void *ctx) { (void)ctx; return nv.now ? nv.now(nv.now_ctx) : 0; }
static int marker(bool clear, bool *previous)
{
    if (!nv.marker_vfs || !nv.now || !nv.pci) return -ENODEV;
    struct vfs_request request = {.deadline = marker_now(NULL) + NV61_MARKER_US, .now = marker_now,
                                  .pause = marker_pause, .operation = "3d-nouveau61-marker", .site = "native",
                                  .background = true};
    struct fs_request_scope scope;
    fs_request_enter(&scope, &request);
    int e = display_attempt_session(nv.marker_vfs, NV61_MARKER_KEY, nv.pci, clear, previous);
    fs_request_leave(&scope);
    klog("[3d] nouveau61 attempt %s pci=%04x:%04x previous=%u error=%d", clear ? "end" : "begin", nv.pci->vendor,
         nv.pci->device, previous && *previous ? 1u : 0u, e);
    return e;
}

/* fbdev_render3d_enter refuses while the desktop draws or a mode change
 * starts; the bind waits for a free section (1 ms steps, bounded), never
 * across a mode change. */
#define NV61_SECTION_TRIES 2000u
static int section_enter(uint32_t generation)
{
    int e = -EBUSY;
    for (unsigned i = 0; i < NV61_SECTION_TRIES; i++) {
        e = fbdev_render3d_enter(generation);
        if (e != -EBUSY || fbdev_get()->generation != generation) break;
        task_sleep_ms(1);
    }
    return e;
}

/* The one bind of the generation, shared by the worker, the first OPEN
 * (prepare) and the self-test's probe: in one presenter section the 2D
 * owner lends PFIFO, PGRAPH and RAMIN, the claims are taken, nouveau's
 * module init and PCI probe run (nv61_bind) and one fence round trip on the
 * kernel channel (nv61_smoke); a failure tears down and gives the engines
 * back (or keeps everything retained when the port was lost). 0 when the
 * module is bound for generation; -EBUSY: another bind at work or no free
 * section (nothing changed, retry); another -errno: live bring-up failed
 * for this generation. Session records are diagnostic (fx-gpugates). */
/* The answer for a caller that finds no bind to make (0: bound for
 * generation), or 1 when this caller may bind. */
static int bind_state(uint32_t generation)
{
    if (nv.lost) return -ENODEV;
    if (nv.loaded) return nv.qualified && nv.qualified_generation == generation ? 0 : -ENODEV;
    if (!generation || generation != nv.detected) return -ENODEV;   /* not this mode's device binding */
    if (nv.failed == generation) return -ENODEV;                      /* failed in this mode: no retry */
    return nv.probing ? -EBUSY : 1;
}
/* fx-nvops final round: the sensors nouveau_hwmon.c registered at the bind
 * (its hwmon device, the module's hwmon.c), as the v3.3 port's bind logs
 * its temperatures (mesa_platform.c native_attribute_diagnostics): every
 * *_input of the temperature, fan and voltage channels and pwm1, bounded. */
static bool attribute_logged(const char *name)
{
    size_t n = strlen(name);
    if (!strncmp(name, "pwm1", sizeof("pwm1"))) return true;
    if (n < 8 || strncmp(name + n - 6, "_input", sizeof("_input"))) return false;
    return !strncmp(name, "temp", 4) || !strncmp(name, "fan", 3) || !strncmp(name, "in", 2);
}
static void attribute_diagnostics(struct nv61 *port)
{
    struct nv61_attribute a;
    uint32_t after = 0;
    unsigned logged = 0;
    int e;
    while (logged < 16 && !(e = nv61_attribute_next(port, after, &a))) {
        after = a.id;
        if (!attribute_logged(a.name)) continue;
        char value[48];
        int r = nv61_attribute_read(port, a.id, value, sizeof(value));
        if (r >= 0) {
            if (r && value[r - 1] == '\n') value[r - 1] = 0;
            klog("[3d] nouveau61 attribute device=%s name=%s value=%s", a.device, a.name, value);
        } else klog("[3d] nouveau61 attribute device=%s name=%s error=%d", a.device, a.name, r);
        logged++;
    }
    struct nv61_hwmon_stats hs;
    nv61_hwmon_get_stats(port, &hs);
    klog("[3d] nouveau61 hwmon devices=%u files=%u registered=%u refused=%u logged=%u", hs.devices, hs.files,
         hs.registered, hs.refused, logged);
}
static int bind_board(uint32_t generation, const char *why)
{
    int state = bind_state(generation);
    if (state != 1) return state;
    /* One bind at a time (the worker, an OPEN, the self-test), claimed
     * atomically; the state is read again under the claim, since another
     * caller's bind may have ended in between. */
    if (__atomic_exchange_n(&nv.binding, true, __ATOMIC_ACQ_REL)) return -EBUSY;
    state = bind_state(generation);
    if (state != 1) {
        __atomic_store_n(&nv.binding, false, __ATOMIC_RELEASE);
        return state;
    }
    nv.pci = display_driver_owner();
    bool previous = false;
    int e = marker(false, &previous);
    if (e == -ECANCELED) {
        __atomic_store_n(&nv.binding, false, __ATOMIC_RELEASE);
        return e;
    }
    nv.retained = e || previous; /* diagnostic only; no fault on this machine */
    if (nv.retained)
        klog("[3d] nouveau61 attempt diagnostic why=%s previous=%u error=%d admission=unchanged", why,
             (unsigned)previous, e);
    e = section_enter(generation);
    if (e) {
        /* No section: nothing was touched; END the attempt so the retry
         * (the next OPEN, or the worker after a mode change) begins fresh. */
        int c = marker(true, NULL);
        if (c) klog("[3d] nouveau61 attempt end error=%d admission=unchanged", c);
        nv.r3.reason = "section_refused";
        __atomic_store_n(&nv.binding, false, __ATOMIC_RELEASE);
        klog("[3d] nouveau61 bind why=%s section refused=%d", why, e);
        return e;
    }
    struct nv61_config cfg;
    struct nv61_stats st = {0};
    int created = -1;
    bool lent = false;
    nv.generation = generation;
    nv.bar0_tail.handle = nv.ramin.handle = -1;
    e = port_up(&cfg, &lent, &created);
    if (!e && !nv.port) e = -EIO;
    if (!e) e = nv61_smoke(nv.port);
    if (nv.port) nv61_get_stats(nv.port, &st);
    if (!e) attribute_diagnostics(nv.port);
    if (e) (void)module_down();
    nv.probed = true;
    nv.result = e;
    if (!e && !nv.lost) {
        /* Published inside the section: the 2D owner's stop (under the
         * presenter) sees either nothing lent or a bound module. */
        nv.loaded = true;
        nv.qualified = true;
        nv.qualified_generation = generation;
        nv.owner.device = nv61_device(nv.port);
        nv.r3.loads++;
        nv.r3.reason = "bound";
    }
    fbdev_render3d_leave();
    if (e && lent) {
        if (!nv.lost) (void)nv2d_mesa_restart();
        else nv2d_mesa_unlend();
    }
    if (e || nv.lost) {
        nv.failed = generation;
        nv.qualified = false;
        nv.r3.load_failures++;
        nv.r3.last_error = e ? e : -EIO;
        nv.r3.reason = nv.lost ? "lost" : "bind_failed";
        if (nv.lost && nv.consumer && !nv.consumer->quarantined) render3d_device_lost(nv.consumer);
    }
    /* END: the bind and its first fence completed (or failed bounded, the
     * port kept); a lost port keeps the marker, so the next boot counts it. */
    if (!nv.lost) {
        int c = marker(true, NULL);
        nv.retained = c != 0;
        if (c) klog("[3d] nouveau61 attempt end error=%d admission=unchanged", c);
    }
    __atomic_store_n(&nv.binding, false, __ATOMIC_RELEASE);
    klog("[3d] nouveau61 bind why=%s pci=10de:%04x result=%d bind=%d chipset=%02x ram=%u ram_user=%u gpu_only=%u "
         "bios=%02x.%02x.%02x.%02x channels=%u heap=%x+%x bars=%x/%x/%x/%x cookie=%u/%u lost=%d 2d=%s",
         why, nv.pci ? nv.pci->device : 0, e, created, st.chipset, (unsigned)(st.ram_size >> 20),
         (unsigned)(st.ram_user >> 20), (unsigned)(st.vram_gpu_bytes >> 20), st.bios_version[0], st.bios_version[1],
         st.bios_version[2], st.bios_version[3], st.channels_max, nv.heap_first, nv.heap_bytes, nv.bar_bytes[0],
         nv.bar_bytes[1], nv.bar_bytes[2], nv.bar_bytes[3], st.cookie_used, nv.cookie_capacity, nv.lost,
         nv.loaded ? "lent" : nv.lost ? "retained" : "owner");
    return e;
}

/* The worker's run (render3d_probe_worker.h bg_main, after the desktop's
 * first frame of the generation, with the mode pinned). */
static void bind_worker(void *arg)
{
    (void)arg;
    int e = bind_board(bg.generation, "detection");
    for (unsigned i = 0; e == -EBUSY && nv.binding && i < NV61_SECTION_TRIES; i++) {
        task_sleep_ms(1);              /* an OPEN's bind at work: wait for its answer */
        e = bind_board(bg.generation, "detection");
    }
    bg.control.result = e;
    if (e) bg.control.reason = nv.r3.reason;
    nv.queued = false;
}

/* adapter.c start, after the 2D owner's activation of an NV30-NV4x/NV6x
 * board passed (round 10: the device binding). Queues the bind; nothing is
 * touched here (start runs before fbdev publishes the accelerator). */
void nv2d_nv61_detected(uint32_t generation, uint64_t (*now)(void *), void *ctx)
{
    if (!generation || !now) return;
    nv.now = now;
    nv.now_ctx = ctx;
    if (nv.loaded || nv.lost) return;  /* a start without the previous stop: keep the running record */
    nv.detected = generation;
    nv.probed = false;
    nv.queued = bg_queue("nouveau61", generation, bind_worker, NULL, now, ctx);
    if (!nv.queued) klog("[3d] nouveau61 bind deferred to the first OPEN generation=%u", generation);
}
/* The worker holds this generation and has not finished. */
static bool worker_pending(uint32_t generation)
{
    return nv.queued && bg.generation == generation && !__atomic_load_n(&bg.finished, __ATOMIC_ACQUIRE);
}
/* adapter.c desktop_presented: the desktop's first frame releases the
 * worker; a worker that could not be queued at the start (the previous
 * mode's was still finishing) is queued now. */
void nv2d_nv61_desktop_presented(uint32_t generation)
{
    bg_presented(generation);
    if (generation && generation == nv.detected && !nv.loaded && !nv.lost &&
        !worker_pending(generation) && !nv.binding && nv.failed != generation && nv.now)
        nv.queued = bg_queue("nouveau61", generation, bind_worker, NULL, nv.now, nv.now_ctx);
}
/* adapter.c attempt_begin: the store the session marker is kept on. */
void nv2d_nv61_bind_vfs(struct vfs *vfs) { if (vfs) nv.marker_vfs = vfs; }

/* The self-test's hardware probe (display.3d_qualification; adapter.c
 * qualify_3d): round 10: the module stays bound. A bound module of this
 * generation gets one more fence round trip in a presenter section; an
 * unbound one is bound now (the same bind as the worker's). */
int nv2d_nv61_probe(uint32_t generation)
{
    if (nv.lost) return -ENODEV;       /* a lost port is never probed again (its module retained) */
    int e = bind_board(generation, "selftest");
    if (e == -EBUSY && nv.binding) {
        for (unsigned i = 0; e == -EBUSY && nv.binding && i < NV61_SECTION_TRIES; i++) {
            task_sleep_ms(1);
            e = bind_board(generation, "selftest");
        }
    }
    if (!e && nv.loaded) {
        nv.probing = true;
        e = section_enter(generation);
        if (!e) {
            e = nv61_smoke(nv.port);
            fbdev_render3d_leave();
            if (e) {
                lose();
                nv.qualified = false;
                if (nv.consumer && !nv.consumer->quarantined) render3d_device_lost(nv.consumer);
            }
        }
        nv.probing = false;
    }
    klog("[3d] nouveau61 probe generation=%u result=%d bound=%d lost=%d drm=%s", generation, e, nv.loaded, nv.lost,
         !e ? "qualified" : "fail");
    return e;
}

/* ---- round 8: the render3d backend (directive "Round 8"; design 20.4) -------
 * The radeon2d kms_owner.c / vmwgfx_owner.c pattern on the layer's adapter
 * (linuxdrm/adapter.h): buffers are the module's GEM objects, the native
 * render3d contexts stay software (no heap extent), the DRM wire is
 * linuxdrm_ciuki_driver's, the client's family CG_FAMILY_NV30. */
#define NV61_GALLIUM_FAMILY 12u   /* CG_FAMILY_NV30, sdk/gallium/ciuki_gallium.h; GL_MODULE_FAMILY_NV30 */
#define NV61_LAYOUT_MAX 4096u     /* NV30/NV40 render targets: Mesa nv30_screen.c MAX_TEXTURE_2D_LEVELS 13 */

static bool r3_qualified(uint32_t generation)
{
    return nv.qualified && nv.loaded && !nv.lost && nv.qualified_generation == generation;
}

/* The client's ciuki_drm_info for QUERY/OPEN: a buffer-object family
 * (sdk/mesa/device.c bo_device_open): the client's size and bits; the GEM
 * objects live in the module (no heap, texture, AGP or aperture fields). */
static int lease_layout(void *ctx, const struct render3d_service *s, const struct ciuki_w32_render3d_args *a,
                        struct ciuki_drm_info *info)
{
    (void)ctx;
    const struct fb_device *fb = &nv.view.fb;
    if (!r3_qualified(s->generation) || !fb->width || fb->generation != s->generation) return -ENODEV;
    if (!a->width || !a->height || a->width > fb->width || a->height > fb->height ||
        a->width > NV61_LAYOUT_MAX || a->height > NV61_LAYOUT_MAX) return -EINVAL;
    /* PRESENT copies only the mode's pixel size. */
    if ((a->format != 32 && a->format != 16) || a->format != fb->bpp ||
        (a->format == 16 && fb->green_size != 6) ||
        (a->levels != 0 && a->levels != 16 && a->levels != 24)) return -EOPNOTSUPP;
    *info = (struct ciuki_drm_info){ .version = CIUKI_DRM_VERSION, .driver = NV61_GALLIUM_FAMILY,
                                     .chipset = nv.view.device, .generation = s->generation,
                                     .width = a->width, .height = a->height, .color_bits = a->format,
                                     .depth_bits = a->levels };
    nv.r3.layouts++;
    return 0;
}

/* CIUKI_DRM_IOCTL_PRESENT: the client's linear colour object on its lease,
 * origin (0,0) of the leased scanout. nouveau's own writers' wait first
 * (GEM_CPU_PREP, flags 0: nouveau_gem.c nouveau_gem_ioctl_cpu_prep waits
 * for the object's write fences, 30 s, the layer's bounded wait); round 10:
 * then upstream's CPU access rule (nv61_cpu_reach: an object above BAR1's
 * size moved below it, pinned while it is read), then the object's kernel
 * view (linuxdrm_ciuki_present_view: the module's vmap, for a VRAM object
 * an io_map of its heap range) and the rows copied in one presenter
 * section; the 2D engine is lent to this port, so the CPU is the scanout's
 * only writer meanwhile. */
/* fx-gpuhist round 24: the copy of present_bo generalised to rectangles
 * (adapter.h present_window_bo): rect[i] = {source x, y in the object's
 * plane, destination x, y on the scanout, width, height}, every rectangle
 * inside the plane (r) and the scanout (checked here again). The lease's
 * present is the one rectangle {0, 0, 0, 0, min(width), min(height)}. */
/* The lease's object, through the client's handle (present_bo). */
static int reach_handle(struct linuxdrm_file *file, const struct ciuki_drm_present *r, void **out,
                        struct linuxdrm_bo_view *view)
{
    struct { uint32_t handle, flags; } prep = { r->handle, 0 };
    int e = linuxdrm_ioctl(file, NV61_GEM_CPU_PREP, &prep, sizeof(prep), (uintptr_t)&prep, NULL);
    void *pin = NULL;
    if (!e) e = nv61_cpu_reach(nv.port, file, r->handle, &pin);
    if (!e) e = linuxdrm_ciuki_present_view(file, r, view);
    *out = pin;
    return e;
}

/* fx-gpuhist round 25 (lead decision 2): the window's frame, the object the
 * adapter holds (adapter.h present_window_bo), never the record's handle:
 * GEM_CPU_PREP's writers' wait and the CPU access rule on the object itself
 * (nv61_cpu_reach_object), then its kernel view (linuxdrm_bo_vmap_object),
 * every row of the record inside it (as linuxdrm_ciuki_present_view). */
static int reach_frame(struct linuxdrm_file *file, struct drm_gem_object *frame, const struct ciuki_drm_present *r,
                       void **out, struct linuxdrm_bo_view *view)
{
    void *pin = NULL;
    int e = nv61_cpu_reach_object(nv.port, frame, &pin);
    if (!e) e = linuxdrm_bo_vmap_object(file, frame, view);
    if (!e && (uint64_t)r->offset + (uint64_t)(r->height - 1) * r->pitch + (uint64_t)r->width * r->cpp > view->bytes) {
        int u = linuxdrm_bo_vunmap(file, view);   /* a failed release keeps the view (present_rects contains it) */
        e = u ? u : -EINVAL;
    }
    *out = pin;
    return e;
}

/* fx-gpuhist round 26 (lead decision 2): `mode` is the DRM_CONVERT_* of a frame whose 16-bit layout is not the
 * screen's (drm.h drm_frame_conversion; 0: the copy below, unchanged). The writers' wait and the CPU access rule
 * (reach_*) already ran, nouveau's own idle proof for a CPU read (nouveau_gem_ioctl_cpu_prep, nouveau_gem.c
 * v6.1.100 l.949-979); the CPU then reads the frame's view once and drm_convert_copy writes the screen once,
 * never reading it. */
static int present_rects(struct linuxdrm_file *file, struct drm_gem_object *frame, const struct ciuki_drm_present *r,
                         uint32_t generation, const struct fb_device *fb, const uint32_t (*rect)[6], unsigned count,
                         unsigned mode)
{
    for (unsigned i = 0; i < count; i++)
        if (rect[i][0] + (uint64_t)rect[i][4] > r->width || rect[i][1] + (uint64_t)rect[i][5] > r->height ||
            rect[i][2] + (uint64_t)rect[i][4] > fb->width || rect[i][3] + (uint64_t)rect[i][5] > fb->height)
            return -EINVAL;
    void *pin = NULL;
    struct linuxdrm_bo_view local_view = {0}, *view = &local_view;
    int e = frame ? reach_frame(file, frame, r, &pin, view) : reach_handle(file, r, &pin, view);
    int view_error = e;
    if (!e) {
        e = fbdev_render3d_enter(generation);
        if (!e) {
            /* fx-ddxnouveau: the DDX's 2D writes to the front are complete before the CPU's. */
            if (nv.ddx) e = ddx_sync(NULL);
            if (!e && mode) {
                e = drm_convert_copy(fb, (const volatile uint8_t *)view->pixels + r->offset, r->pitch,
                                     view->bytes - r->offset, rect, count, mode);
            } else if (!e) {
                const uint8_t *src = (const uint8_t *)view->pixels + r->offset;
                for (unsigned i = 0; i < count; i++) {
                    size_t bytes = (size_t)rect[i][4] * r->cpp;
                    const uint8_t *from = src + (size_t)rect[i][1] * r->pitch + (size_t)rect[i][0] * r->cpp;
                    uint8_t *to = fb->mapped + (size_t)rect[i][3] * fb->pitch + (size_t)rect[i][2] * r->cpp;
                    for (uint32_t y = 0; y < rect[i][5]; y++)
                        memcpy(to + (size_t)y * fb->pitch, from + (size_t)y * r->pitch, bytes);
                }
            }
            fbdev_render3d_leave();
        }
    }
    int release_error = 0;
    if (view_error && (view->pixels || view->priv[0])) release_error = view_error;
    else if (view->pixels)
        release_error = frame ? linuxdrm_bo_vunmap(file, view) : linuxdrm_ciuki_present_view_end(file, view);
    else if (view->priv[0]) release_error = -EIO;
    if (!release_error && pin) {
        release_error = nv61_cpu_release_checked(nv.port, pin);
        if (!release_error) pin = NULL;
    }
    if (release_error) {
        /* An uncompleted release keeps the record and backing for containment. */
        nv.present_view = *view;
        nv.present_pin = pin;
        e = release_error;
        nv.r3.last_error = e;
        lose();
    } else if (e == -EIO || e == -ETIMEDOUT) {
        nv.r3.last_error = e;
        lose();
    }
    if (e) nv.r3.present_failures++;
    else nv.r3.presents++;
    return e;
}

/* The scanout this owner presents into: the DDX's published front
 * (fx-ddxnouveau Round 4) or the 2D owner's view. */
static const struct fb_device *present_target(void) { return nv.published ? &nv.front : &nv.view.fb; }

static int present_bo(void *ctx, struct linuxdrm_file *file, const struct ciuki_drm_present *r,
                      const struct ciuki_drm_info *lease)
{
    (void)ctx;
    const struct fb_device *fb = present_target();
    if (!nv.loaded || nv.lost || !nv.port || !fb->mapped || fb->windowed || fb->generation != lease->generation)
        return -ENODEV;
    if (!r->width || !r->height || r->width > lease->width || r->height > lease->height || r->cpp * 8u != fb->bpp)
        return -EINVAL;
    const uint32_t whole[1][6] = { { 0, 0, 0, 0, r->width < fb->width ? r->width : fb->width,
                                     r->height < fb->height ? r->height : fb->height } };
    return present_rects(file, NULL, r, lease->generation, fb, whole, 1, drm_frame_conversion(fb, false));
}

/* fx-gpuhist round 24 (lead decision 4): PRESENT_WINDOW of a window
 * drawable's client (adapter.h present_window_bo; round 25: `frame`, the
 * object the adapter holds, never the record's handle): the recorded object's
 * rectangles into the window's visible boxes with present_bo's CPU copy
 * (the 2D engine is lent to the module; the CPU is the scanout's only writer
 * inside the presenter section), the same writers' wait and pin. The screen
 * the kernel names must be this owner's scanout. No box: nothing of this
 * owner is in flight (every copy completed inside its request). */
static int present_window_bo(void *ctx, struct linuxdrm_file *file, struct drm_gem_object *frame,
                             const struct ciuki_drm_present *r, const struct ciuki_drm_info *lease,
                             const struct fb_device *screen, const uint32_t (*rect)[6], unsigned count)
{
    (void)ctx;
    const struct fb_device *fb = present_target();
    if (!nv.loaded || nv.lost || !nv.port || !fb->mapped || fb->windowed || fb->generation != lease->generation)
        return -ENODEV;
    if (!screen || screen->generation != fb->generation || screen->width != fb->width || screen->height != fb->height ||
        screen->bpp != fb->bpp || r->cpp * 8u != fb->bpp) return -EACCES;
    if (!r->width || !r->height || r->width > lease->width || r->height > lease->height || count > R3D_WINDOW_BOXES)
        return -EINVAL;
    if (!frame) return -EINVAL;
    if (!count) return 0;
    return present_rects(file, frame, r, lease->generation, fb, rect, count, 0);
}

/* fx-gpuhist round 26 (lead decision 2): the window's R5G6B5 frame on a 5:5:5 desktop (or the reverse): the same
 * wait, pin and kernel view, then the conversion instead of the row copy (present_rects). */
static int present_window_convert(void *ctx, struct linuxdrm_file *file, struct drm_gem_object *frame,
                                  const struct ciuki_drm_present *r, const struct ciuki_drm_info *lease,
                                  const struct fb_device *screen, const uint32_t (*rect)[6], unsigned count,
                                  unsigned mode)
{
    (void)ctx;
    if (mode != drm_frame_conversion(screen, false)) return -EINVAL;
    const struct fb_device *fb = present_target();
    if (!nv.loaded || nv.lost || !nv.port || !fb->mapped || fb->windowed || fb->generation != lease->generation)
        return -ENODEV;
    if (!screen || screen->generation != fb->generation || screen->width != fb->width || screen->height != fb->height ||
        screen->bpp != fb->bpp || r->cpp * 8u != fb->bpp) return -EACCES;
    if (!r->width || !r->height || r->width > lease->width || r->height > lease->height || count > R3D_WINDOW_BOXES)
        return -EINVAL;
    if (!frame) return -EINVAL;
    if (!count) return 0;
    return present_rects(file, frame, r, lease->generation, fb, rect, count, mode);
}

static bool qualified(void *dev, uint32_t generation) { (void)dev; return r3_qualified(generation); }
static int no_layout(void *dev, struct render3d_resource *r) { (void)dev; (void)r; return -EOPNOTSUPP; }
static int no_validate(void *dev, const struct render3d_request *q, struct render3d_resource *const r[R3D_REFS])
{ (void)dev; (void)q; (void)r; return -EOPNOTSUPP; }
static int unavailable(void *dev) { (void)dev; return -EOPNOTSUPP; }
static void leave(void *dev) { (void)dev; }
static int no_execute(void *dev, const struct render3d_request *q, struct render3d_resource *const r[R3D_REFS])
{ (void)dev; (void)q; (void)r; return -EOPNOTSUPP; }
/* render3d_device_lost: the service is quarantined for the boot. */
static void quarantine(void *dev)
{
    (void)dev;
    nv.qualified = false;
}
static void caps(void *dev, struct ciuki_r3d_caps *out) { (void)dev; *out = (struct ciuki_r3d_caps){0}; }
static const struct render3d_backend *backend(void);

static int attach(struct render3d_service *s, const struct render3d_host *host, uint32_t generation)
{
    if (!r3_qualified(generation)) {
        klog("[3d] nouveau61 declined reason=%s", nv.lost ? "lost" :
             nv.failed == generation ? "bind_failed" : nv.detected == generation ? "bind_pending" :
             "not_detected");
        return -ENODEV;
    }
    if (nv.consumer) return -EBUSY;
    if (nv.pm.away) return -EBUSY;    /* round A6: no client joins a Stand by cycle */
    render3d_init(s, host, generation, backend(), &nv, (struct render3d_extent){0, 0});
    nv.owner = (struct linuxdrm_ciuki_owner){ .service = s, .device = nv61_device(nv.port), .ctx = NULL,
                                              .layout = lease_layout, .present_bo = present_bo,
                                              .present_window_bo = present_window_bo,   /* fx-gpuhist round 24 */
                                              .present_window_convert = present_window_convert };   /* round 26 */
    /* The clients' MAP/UNMAP of the module's buffer objects (libdrm
     * nouveau_bo_map: drm_mmap of the GEM fake offset) as device areas of
     * the calling process (linuxdrm/kernel.c, lead decision D2 as amended):
     * GART pages and, since round 7, the heap's BAR1 frames. */
    linuxdrm_kernel_owner_hooks(&nv.owner);
    int e = linuxdrm_ciuki_register(&nv.owner);
    if (e) { s->backend = NULL; s->admission = false; return e; }
    nv.registered = true;
    nv.consumer = s;
    nv.r3.attaches++;
    return 0;
}
static void detach(struct render3d_service *s, void *dev)
{
    (void)dev;
    if (nv.consumer != s) return;
    if (nv.registered) linuxdrm_ciuki_unregister(&nv.owner);
    nv.registered = false;
    nv.consumer = NULL;
}
/* Round 10: OPEN and CLOSE are files on the bound device; nothing binds
 * or unbinds here (drm.c reserve/unreserve around the client's open). */
static int reserve(void *dev)
{
    (void)dev;
    if (!r3_qualified(nv.qualified_generation) || nv.probing || !nv.port) return -ENODEV;
    if (nv.pm.away) return -EBUSY;    /* round A6: the device is in a Stand by cycle */
    nv.r3.opens++;
    return 0;
}
static void unreserve(void *dev)
{
    (void)dev;
    nv.r3.closes++;
}
/* render3d_native_prepare (each GL OPEN, before the lease is published):
 * bound for this generation, or bound now when the detection's worker has
 * not run yet; -EBUSY while another bind is at work (the client retries). */
static int prepare(uint32_t generation)
{
    if (r3_qualified(generation)) return 0;
    if (nv.lost || nv.detected != generation || nv.failed == generation) return -ENODEV;
    return bind_board(generation, "open");
}
/* fx-glqual: a QUERY of this mode answers "pending" while its bind is
 * queued or at work and nothing refused it (read-only). */
static bool admission_pending(uint32_t generation)
{
    return !nv.lost && !nv.loaded && generation && nv.detected == generation &&
           nv.failed != generation && (worker_pending(generation) || nv.binding);
}

static const struct render3d_backend nv61_backend = {
    .drm = &linuxdrm_ciuki_driver, .features = 0, .qualified = qualified, .layout = no_layout,
    .validate = no_validate, .enter = unavailable, .leave = leave, .execute = no_execute, .idle = unavailable,
    .quarantine = quarantine, .attach = attach, .detach = detach, .query_caps = caps,
    .prepare = prepare, .admission_pending = admission_pending, .reserve = reserve, .unreserve = unreserve,
};
static const struct render3d_backend *backend(void) { return &nv61_backend; }
const struct render3d_backend *nv2d_nv61_backend(void) { return backend(); }

void nv2d_nv61_get_backend_stats(struct nv2d_nv61_backend_stats *out)
{
    *out = nv.r3;
    if (!out->reason) out->reason = nv.qualified ? "qualified" : "unqualified";
    out->qualified = nv.qualified;
    out->loaded = nv.loaded;
    out->lost = nv.lost;
    out->io_live = nv.io.live;
    out->io_total = nv.io.total;
    out->io_wc = nv.io.wc;
    out->io_uc = nv.io.uc;
    out->io_refusals = nv.io.refusals;
    out->io_leaked = nv.io.leaked;
    out->io_peak_pages = nv.io.peak_pages;
    out->cookie_bytes = nv.cookie_capacity;
    out->detected = nv.detected;
    out->retained = nv.retained;
}
/* fx-kmod K2 (KM2; nv2d.h): the port's entry points for the 2D owner, and the
 * one name adapter.c links against. nv2d_nv61_module_release is below. */
void nv2d_nv61_module_release(void);
static const struct nv2d_nv61_operations nv61_operations = {
    .backend = nv2d_nv61_backend, .detected = nv2d_nv61_detected, .desktop_presented = nv2d_nv61_desktop_presented,
    .bind_vfs = nv2d_nv61_bind_vfs, .probe = nv2d_nv61_probe, .module_release = nv2d_nv61_module_release,
    .start = nv2d_nv61_start, .fallback = ddx_fallback, .power = nv2d_nv61_power,
};
const struct nv2d_nv61_operations *const nv2d_nv61_port = &nv61_operations;
/* fx-kmod K2 (KM10.5): NVIDIA.CKM's exit returns the port's kernel MMIO windows (claim slots, the
 * cookie range, the io_map window) once the port is down: no claim, mapping or heap is live. */
void nv2d_nv61_module_release(void)
{
    struct claim *slots[] = {&nv.bar0_tail, &nv.ramin};
    (void)bg_join(1000);   /* fx-kmod K2 (lane unbind): the bind worker has left and is reaped */
    if (nv.port || nv.ddx || nv.published || nv.loaded || nv.heap || nv.io.live) return;
    for (unsigned i = 0; i < 2; i++) if (slots[i]->handle >= 0 && slots[i]->mapping) return;
    for (unsigned i = 0; i < 2; i++) {
        if (slots[i]->window) vmm_release_mmio(slots[i]->window, slots[i]->capacity);
        slots[i]->window = 0; slots[i]->capacity = 0;
    }
    if (nv.cookie) vmm_release_mmio(nv.cookie, nv.cookie_capacity);
    if (nv.io.window) vmm_release_mmio(nv.io.window, NV61_IO_WINDOW);
    nv.cookie = 0; nv.cookie_capacity = 0; nv.io.window = 0;
}
