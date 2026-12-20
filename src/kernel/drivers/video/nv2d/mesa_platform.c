/* SPDX-License-Identifier: GPL-2.0-only
 * fx-mesanv stage 2: platform glue of the Linux v3.3 nouveau DRM port on the
 * existing nv2d owner (NV04-NV2x only).
 *
 * - Services (nv_mesa_io): BAR0 through the owner's bounded MMIO accessors,
 *   its clock and delay, the kernel allocator, pinned DMA pages from one
 *   contiguous reservation of ram_budget bytes made at begin (the port's
 *   contract, nv_mesa.h), PCI bus mastering (Linux pci_set_master) only
 *   while the port is loaded.
 * - Hand-off: begin stops the 2D owner through its own stop path (idle,
 *   cursor hidden, inactive: the desktop draws in software meanwhile) before
 *   nouveau_load reprograms PFIFO, PGRAPH and instance memory; end runs the
 *   owner's setup and DM9 comparison again after nouveau_unload.
 * - DOS hand-off (fx-nv30 round 6): a mode change while a client is open
 *   runs this port's owner stop (nv2d_mesa_owner_stop, called by nv2d's
 *   stop while the engines are lent) instead of refusing: the client is
 *   closed and the port unloaded, the engines go back to the 2D owner, whose
 *   stop proves them stopped; the qualification of the generation ends.
 * - The VRAM heap claim, the DMA pages and bus mastering live from begin to
 *   end (the heap claim since round 6: a later mode's framebuffer may cover
 *   it).
 * - Admission: the first DRM OPEN is provisional, under a durable session
 *   attempt. Original channel/fence bring-up and the native/PE disposable
 *   Mesa triangle precede the client-bound result; PRESENT is refused until
 *   success. Failed checks disable further attempts for the boot. The copy
 *   probe is a diagnostic, never a prerequisite or rendered qualification.
 * Kernel log records: "[3d] nouveau-mesa begin|end|probe|declined". */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/mm.h>
#include <ciuki/kpages.h>
#include <ciuki/ledger.h>
#include <ciuki/desktop.h>
#include <ciuki/fbdev.h>
#include <ciuki/display_driver.h>
#include <ciuki/display.h>
#include <ciuki/pci_aperture.h>
#include <ciuki/power_source.h>
#include <ciuki/backlight.h>
#include "nv2d.h"
#include "mesa_owner.h"
#include "mesa_native.h"
#include "mesa_pci.h"
#include "ddx_vieux.h"
#include "ddx/nouveau_port.h"
#include "ddx_cursor.h"
#include "rom.h"
#include "../linuxdrm/agp_kernel.h"
#include "../linuxdrm/irq_kernel.h"
#include "../render3d.h"
#include "../drm/drm.h"
#include "../attempt_session.h"
#include "../../../fs/fs_port.h"
#include <ciuki/task.h>
#include <ciuki/dos_video_modes.h>
#include <ciuki/mtrr.h>
#include "../linuxdrm/linuxdrm.h"
const struct render3d_backend *render3d_nouveau_backend(void);

/* adapter.c: this owner's state for the port. */
int nv2d_mesa_view(struct nv2d_mesa_view *);
int nv2d_mesa_lend(int (*)(void *), void *);
int nv2d_mesa_restart(void);
void nv2d_mesa_unlend(void);
volatile uint8_t *nv2d_mesa_heap(uint32_t first, uint32_t bytes);
int nv2d_mesa_heap_release(void);
int nv2d_mesa_owner_stop(void);

#define NV_MESA_RAM_BUDGET (8u * 1024u * 1024u)
#define NV_MESA_COOKIE_BYTES (16u * 1024u * 1024u)

static struct {
    struct nv_mesa_owner owner;
    struct nv2d_mesa_view view;
    volatile uint8_t *heap;
    uint32_t heap_first, heap_bytes;
    void *cookie;
    uint32_t pages_phys, pages_count;
    uint8_t *page_used;
    struct mm_pin pin;
    bool loaded, master, lost, probed, qualified;
    uint32_t qualified_generation;
    /* fx-nv30 round 6 (DOS hand-off): the attached render3d service
     * (attach..detach); stopping while the owner stop closes the client
     * under the 2D stop's presenter; probing while the hardware probe runs;
     * ended once an owner stop ended the generation's qualification. */
    struct render3d_service *consumer;
    bool stopping, probing, ended, binding;
    struct vfs *marker_vfs;
    struct pci_func marker_pci;
    bool attempt, pending_end, failed;
    struct linuxdrm_kernel_agp_binding agp;
    unsigned agp_maps;
    unsigned cpu_views;
    int (*irq_service)(void *);
    void *irq_context;
    bool irq_attached;
    bool native;
} platform;

static struct {
    struct dos_video_mode requested;
    struct fb_device desktop;
    struct nv_mesa *nv;
    struct nv_mesa_scanout scanout;
    struct xddx *ddx;
    struct nv2d_vieux_drm drm;
    struct xddx_pci pci;
    struct xddx_services services;
    struct nouveau_ddx_surface front;
    bool ddx_paused;
    uint32_t output, generation;
    bool prepared, touched, restored, published, idle, bios_restore_required, suspended;
} native;
static int native_poll(void);
static int native_sync(void *);
/* No generation pin is taken while queued: adoption itself must revoke
 * the old fbdev generation. unbind_ready and K2's task/stack scans retain
 * the module until this bounded task has exited and been reaped. */
static struct {
    struct task *task;
    uint32_t generation, attempted;
    bool finished;
} boot_adoption;
static void boot_adoption_reap(void)
{
    if (!boot_adoption.task || !__atomic_load_n(&boot_adoption.finished,__ATOMIC_ACQUIRE)) return;
    struct task *t=__atomic_exchange_n(&boot_adoption.task,(struct task *)0,__ATOMIC_ACQ_REL);
    if (!t) return;
    if (t!=task_current() && t->state==T_ZOMBIE) {
        task_reap(t);
    } else __atomic_store_n(&boot_adoption.task,t,__ATOMIC_RELEASE);
}


/* The durable record covers initialization, provisional Mesa rendering and
 * the entire open lifetime. Never issue VFS work under the presenter. */
#define NV_MESA_MARKER_US 2000000u
static void marker_pause(void *ctx) { (void)ctx; task_sleep_ms(1); }
static uint64_t marker_now(void *ctx)
{
    (void)ctx;
    return platform.view.engine->io.now(platform.view.engine->io.ctx);
}
static int marker(bool clear, bool *previous)
{
    if (!platform.marker_vfs || !platform.view.engine) return -ENODEV;
    struct vfs_request request = {.deadline = marker_now(NULL) + NV_MESA_MARKER_US, .now = marker_now,
        .pause = marker_pause, .operation = "3d-nvvieux-marker", .site = "native", .background = true};
    struct fs_request_scope scope;
    fs_request_enter(&scope, &request);
    int e = display_attempt_session(platform.marker_vfs, "3d-nvvieux", &platform.marker_pci, clear, previous);
    fs_request_leave(&scope);
    klog("[3d] nouveau-mesa attempt %s pci=%04x:%04x previous=%u error=%d", clear ? "end" : "begin",
        platform.marker_pci.vendor, platform.marker_pci.device, previous && *previous ? 1u : 0u, e);
    return e;
}
void nv2d_mesa_bind_vfs(struct vfs *vfs) { if (vfs) platform.marker_vfs = vfs; }
void nv2d_mesa_maintain(void)
{
    boot_adoption_reap();
    /* Called by desktop_presented, outside the presenter, after a clean
     * owner-stop close. OPEN flushes the same pending completion first. */
    if (!__atomic_exchange_n(&platform.pending_end, false, __ATOMIC_ACQ_REL)) return;
    if (platform.failed || platform.lost || marker(true, NULL)) platform.failed = true;
    else platform.attempt = false;
}
static int session_begin(void *ctx)
{
    (void)ctx;
    nv2d_mesa_maintain();
    if (platform.failed || platform.lost) return -ENODEV;
    /* A native display BEGIN covers the entire KMS device lifetime. GL
     * borrows keep that record live until display restore/unload. */
    if (platform.attempt) return platform.native && platform.owner.ready ? 0 : -EBUSY;
    const struct pci_func *pci = display_driver_owner();
    if (!pci) return -ENODEV;
    platform.marker_pci = *pci;
    bool previous = false;
    int e = marker(false, &previous);
    if (e || previous) {
        platform.failed = true;
        platform.qualified = false;
        return e ? e : -EOPNOTSUPP;
    }
    platform.attempt = true;
    platform.qualified = false;
    return 0;
}
static int session_end(void *ctx, int success)
{
    (void)ctx;
    platform.qualified = false;
    if (!success || platform.lost) { platform.failed = true; return 0; }
    if (platform.native) return 0;
    if (!platform.attempt) return 0;
    __atomic_store_n(&platform.pending_end, true, __ATOMIC_RELEASE);
    if (!platform.stopping) nv2d_mesa_maintain();
    return platform.failed ? -EIO : 0;
}
static void session_checked(void *ctx, int result)
{
    (void)ctx;
    /* A stop may have revoked the owner while this CONTROL was in flight.
     * Its result must never restore qualification after that revocation. */
    platform.qualified = !result && !platform.failed && !platform.lost && platform.owner.ready && !platform.ended;
    platform.qualified_generation = platform.owner.generation;
    if (result) platform.failed = true;
    klog("[3d] nouveau-mesa admission generation=%u result=%d qualified=%u", platform.owner.generation,
        result, (unsigned)platform.qualified);
}

static bool valid(void)
{
    return platform.view.engine && !platform.view.engine->quarantined && !platform.lost &&
        platform.view.engine->io.valid && platform.view.engine->io.valid(platform.view.engine->io.ctx);
}
static uint32_t read32(void *ctx, uint32_t reg)
{
    (void)ctx;
    /* The original NV04 analog detector reads input status 1 with readl
     * at 0x6013da. Linux/x86 permits this unaligned MMIO transaction. */
    if (!valid() || reg > NV2D_MMIO_BYTES - sizeof(uint32_t)) return UINT32_MAX;
    return platform.view.engine->io.read(platform.view.engine->io.ctx, reg);
}
static void write32(void *ctx, uint32_t reg, uint32_t value)
{
    (void)ctx;
    if (!valid() || reg > NV2D_MMIO_BYTES - sizeof(uint32_t)) { platform.lost = true; return; }
    platform.view.engine->io.write(platform.view.engine->io.ctx, reg, value);
}
static uint8_t read8(void *ctx, uint32_t reg)
{
    (void)ctx;
    if (!valid() || reg >= NV2D_MMIO_BYTES) return 0xff;
    return platform.view.engine->io.read8(platform.view.engine->io.ctx, reg);
}
static void write8(void *ctx, uint32_t reg, uint8_t value)
{
    (void)ctx;
    if (!valid() || reg >= NV2D_MMIO_BYTES) { platform.lost = true; return; }
    platform.view.engine->io.write8(platform.view.engine->io.ctx, reg, value);
}
static uint64_t now_ns(void *ctx)
{
    (void)ctx;
    return platform.view.engine ? platform.view.engine->io.now(platform.view.engine->io.ctx) * 1000u : 0;
}
static void delay_us(void *ctx, unsigned us)
{
    (void)ctx;
    if (platform.view.engine) platform.view.engine->io.delay(platform.view.engine->io.ctx, us);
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
/* One page of the contiguous, pinned reservation (below 1 GiB). */
static void *dma_page(void *ctx, uint32_t *bus)
{
    (void)ctx;
    for (uint32_t i = 0; i < platform.pages_count; i++) if (!platform.page_used[i]) {
        platform.page_used[i] = 1;
        *bus = platform.pages_phys + i * PAGE_SIZE;
        return P2V(*bus);
    }
    return NULL;
}
static void dma_page_free(void *ctx, void *pointer, uint32_t bus)
{
    (void)ctx;
    uint32_t i = (bus - platform.pages_phys) / PAGE_SIZE;
    if (bus < platform.pages_phys || i >= platform.pages_count || !platform.page_used[i] || pointer != P2V(bus)) {
        platform.lost = true;
        return;
    }
    platform.page_used[i] = 0;
}
#include "mesa_cpu_views.h"
/* Linux pci_set_master: the NV04 push-buffer fetch over PCI and every GART
 * object are bus-master cycles. */
static int bus_master(void *ctx, int enabled)
{
    (void)ctx;
    if (enabled && platform.lost) return -EIO;
    int e = nv2d_pci_master_command(enabled);
    /* A failed write/read-back proves neither state. Keep possible DMA
     * ownership until a successful disable; the owner must retain pages. */
    if (!e) platform.master = enabled;
    else { platform.master = true; platform.lost = true; }
    return e;
}
/* fx-gpunv review r1 finding 3 (the class of the NV30/NV40 port's failed
 * resume, nouveau61_platform.c pm_contain): a failed suspend or resume of
 * the retained native display (nv_mesa_suspend/nv_mesa_resume answered
 * -EIO) leaves the function's interrupt enable unknown, and irq_pending
 * stops acknowledging it once the platform is lost. Bus mastering off and
 * INTx disabled in one Command write (mesa_pci.h nv2d_pci_contain), before
 * the loss is published; nothing is freed. */
static int pm_contain(void)
{
    uint16_t command;
    int e = nv2d_pci_contain(&command);
    platform.master = e != 0;   /* a possible writer until a verified disable */
    klog("[3d] nouveau-v3.3 power lost contain=%d command=%04x", e, command);
    return e;
}
static void log_line(void *ctx, const char *line)
{
    (void)ctx;
    if (line && line[0] == '<' && line[1] <= '4') klog("[3d] nouveau-mesa linux %s", line + 3);
}
static int config_read(void *ctx, uint16_t bdf, unsigned offset, unsigned width, uint32_t *value)
{
    (void)ctx;
    return nv2d_pci_read(platform.lost,bdf,offset,width,value);
}
static int config_write(void *ctx, uint16_t bdf, unsigned offset, unsigned width, uint32_t value)
{
    (void)ctx;
    int e = nv2d_pci_write(platform.lost,bdf,offset,width,value);
    if (!e && offset == 4) platform.master = (value & 4u) != 0;
    return e;
}
/* Cached platform facts only. The same bound-owner guard used for GPU
 * access prevents a stale device/module from publishing another function's
 * state; the kernel retains all ACPI/APM/backlight method ownership. */
static int environment_snapshot(void *ctx, struct nv_mesa_environment *out)
{
    (void)ctx;
    if (!out || !valid()) return -ENODEV;
    struct power_source_snapshot power;
    struct ciuki_backlight light;
    power_source_snapshot(&power);
    backlight_snapshot(&light);
    *out = (struct nv_mesa_environment){.power_provider = power.active ? power.provider : POWER_SOURCE_NONE,
        .ac = power.active ? power.status.ac : POWER_SOURCE_UNKNOWN,
        .power_events = power.events, .power_error = power.error,
        .backlight_method = light.method, .backlight_current = light.current,
        .backlight_percent = light.percent, .backlight_sequence = light.sequence,
        .backlight_error = light.error, .lid = power_source_lid()};
    return 0;
}
/* The kernel ACPI inventory owns _DDC evaluation; the port's original
 * nouveau_acpi_edid reads the cached LCD copy through the same guard. */
static int acpi_panel_edid(void *ctx, uint8_t *out, unsigned bytes)
{
    (void)ctx;
    if (!out || !valid()) return -ENODEV;
    return display_monitor_acpi_panel_edid(out, bytes);
}
static int agp_status(void *ctx) { (void)ctx; return platform.agp.error; }
static int heap_release_sleep(void *ctx)
{
    (void)ctx;
    if (!platform.native || !native.nv || native.published || !platform.heap || platform.agp_maps) return -EBUSY;
    int e = nv2d_mesa_heap_release();
    if (!e) { platform.heap = NULL; e = nv2d_mesa_native_pause(); }
    if (e) { (void)bus_master(NULL, 0); platform.lost = true; }
    return e;
}
static int heap_acquire(void *ctx, uint32_t first, uint32_t bytes, volatile uint8_t **out)
{
    (void)ctx;
    if (!out || !platform.native || !platform.loaded || platform.heap ||
        first!=platform.heap_first || bytes!=platform.heap_bytes) return -EINVAL;
    *out=NULL;
    if (pci_bios_aperture_idle()) return -EIO;
    int e=nv2d_mesa_native_heap(first,bytes);
    if (e) return e;
    platform.heap=nv2d_mesa_heap(first,bytes);
    if (!platform.heap) return -ENOMEM;
    *out=platform.heap;
    return 0;
}
static void *bios_fb_map(void *ctx, uint32_t bytes)
{
    (void)ctx;
    if (!platform.loaded || !valid() || bytes != pci_bar_bytes(display_driver_owner(), 1)) return NULL;
    return pci_bios_aperture_map(display_driver_owner(), 1, bytes);
}
static void bios_fb_unmap(void *ctx, void *mapping, uint32_t bytes)
{
    (void)ctx;
    if (pci_bios_aperture_unmap(display_driver_owner(), mapping, bytes)) platform.lost = true;
}
static int bios_fb_status(void *ctx)
{
    (void)ctx;
    int e = pci_bios_aperture_status(display_driver_owner());
    if (platform.lost) e = -EIO;
    if (e) { (void)bus_master(NULL, 0); platform.lost = true; }
    return e;
}
static int irq_pending(void *ctx)
{
    (void)ctx;
    if (!platform.loaded || !valid()) return 0;
    uint32_t status = read32(NULL, 0x100);
    if (!status) return 0;
    /* Hard IRQ: no Linux private context, work list, allocator or presenter.
     * Mask this device and flush before deferring the original handler. */
    write32(NULL, 0x140, 0);
    (void)read32(NULL, 0x140);
    return 1; /* all-ones is also delivered, for the original fault checks */
}
static int irq_service(void *ctx)
{
    (void)ctx;
    if (!platform.irq_attached || !platform.irq_service) return -ENODEV;
    /* The shared route holds w32_render3d_locked. A native display can
     * exist without a GL service; use its lifetime reservation as well.
     * begin/end own binding across their complete revoked transaction. */
    if (__atomic_exchange_n(&platform.binding, true, __ATOMIC_ACQ_REL)) return -EAGAIN;
    int e = fbdev_render3d_enter(platform.owner.generation);
    bool entered = !e;
    if (!e) e = platform.irq_service(platform.irq_context);
    if (e == -EBUSY) e = -EAGAIN; /* retry after dropping the service lock */
    if (e != -EAGAIN) {
        if (e >= 0 && valid() && platform.loaded) {
            write32(NULL, 0x140, 1);
            if (read32(NULL, 0x140) != 1) e = -EIO;
        } else e = -EIO;
        if (e < 0) { (void)bus_master(NULL, 0); platform.lost = true; }
    }
    /* Rearm/readback and fault containment belong to the same section and
     * lifetime reservation as the original handler. */
    /* The hard half already observed this device's asserted source. A
     * presenter's sync/fence drain can service it before this callback;
     * that still completes a recognized interrupt, never a spurious one. */
    if (!e) e = 1;
    if (entered) { if (platform.native) native.idle = false; fbdev_render3d_leave(); }
    __atomic_store_n(&platform.binding, false, __ATOMIC_RELEASE);
    return e;
}
static int irq_attach(void *ctx, int (*service)(void *), void *private_context)
{
    (void)ctx;
    if (!platform.loaded || platform.irq_attached || !service || !private_context) return -EINVAL;
    platform.irq_service = service;
    platform.irq_context = private_context;
    const struct linuxdrm_irq_personality p = {.ctx = &platform, .pending = irq_pending, .service = irq_service};
    int e = linuxdrm_kernel_irq_personality_bind(display_driver_owner(), "nouveau-v3.3", &p);
    platform.irq_attached = !e;
    if (e) { platform.irq_service = NULL; platform.irq_context = NULL; }
    return e;
}
static int irq_detach(void *ctx)
{
    (void)ctx;
    if (!platform.irq_attached) return 0;
    int e = linuxdrm_kernel_irq_personality_unbind(&platform);
    if (e) return e;
    platform.irq_attached = false;
    platform.irq_service = NULL;
    platform.irq_context = NULL;
    return 0;
}
static int irq_status(void *ctx)
{
    (void)ctx;
    return platform.irq_attached ? linuxdrm_kernel_irq_personality_status(&platform) : 0;
}
static int rom_copy(void *ctx, void *buffer, uint32_t capacity)
{
    (void)ctx;
    if (!platform.loaded || !valid()) return -ENODEV;
    int e = nv2d_rom_copy(display_driver_owner(), buffer, capacity);
    if (e == -EIO) {
        /* Restore failure may leave shared ROM/MMIO decoding uncertain.
         * PCI config remains accessible; cease DMA before invalidating MMIO. */
        (void)bus_master(NULL, 0);
        platform.lost = true;
    }
    return e;
}
static void *agp_map(void *ctx, uint32_t bus, uint32_t bytes)
{
    (void)ctx;
    struct linuxdrm_agp_info i;
    if (!valid() || !platform.agp.acquired || platform.agp.error || !bytes ||
        platform.agp.ops.info(platform.agp.ops.ctx, &i) || bus < i.aperture_base ||
        (uint64_t)bus + bytes > (uint64_t)i.aperture_base + i.aperture_bytes) return NULL;
    int applied = VMM_CACHE_UC;
    void *p = vmm_ioremap(bus, bytes, VMM_CACHE_WC, &applied);
    if (p) platform.agp_maps++;
    return p;
}
static void agp_unmap(void *ctx, void *ptr, uint32_t bytes)
{
    (void)ctx;
    if (!platform.agp.acquired || platform.agp.error || !platform.agp_maps) {
        platform.lost = true;
        return;
    }
    vmm_iounmap(ptr, bytes);
    platform.agp_maps--;
}
static const struct nv_mesa_io io = {.alloc = allocate, .free = deallocate, .read = read32, .write = write32,
    .read8 = read8, .write8 = write8, .now_ns = now_ns, .delay_us = delay_us, .dma_alloc = dma_page,
    .dma_free = dma_page_free, .bus_master = bus_master, .log = log_line, .rom_copy = rom_copy,
    .agp = &platform.agp.ops, .agp_status = agp_status, .agp_map = agp_map, .agp_unmap = agp_unmap,
    .bios_fb_map = bios_fb_map, .bios_fb_unmap = bios_fb_unmap, .bios_fb_status = bios_fb_status,
    .irq_attach = irq_attach, .irq_detach = irq_detach, .irq_status = irq_status, .heap_acquire = heap_acquire,
    .pci_read = config_read, .pci_write = config_write, .environment = environment_snapshot,
    .acpi_panel_edid = acpi_panel_edid, .heap_release = heap_release_sleep,
    .cpu_reserve = cpu_reserve, .cpu_bind = cpu_bind, .cpu_release = cpu_release};

static void release_pages(void)
{
    if (platform.pages_count) {
        if (mm_unpin && mm_unpin(&platform.pin, platform.pin.generation)) { platform.lost = true; return; }
        for (uint32_t i = 0; i < platform.pages_count; i++) mm_free(platform.pages_phys + i * PAGE_SIZE, MM_DMA);
    }
    if (platform.page_used) deallocate(NULL, platform.page_used);
    platform.page_used = NULL;
    platform.pages_count = 0;
}

static int reserve_pages(void)
{
    uint32_t pages = NV_MESA_RAM_BUDGET / PAGE_SIZE;
    if (!mm_pin || !mm_unpin) return -EOPNOTSUPP;
    platform.page_used = allocate(NULL, pages);
    if (!platform.page_used) return -ENOMEM;
    memset(platform.page_used, 0, pages);
    uint32_t p = pmm_alloc_contig(pages);
    if (!p) { release_pages(); return -ENOMEM; }
    if ((uint64_t)p + NV_MESA_RAM_BUDGET > 0x40000000ull || !vmm_cache_alias_ok(p, NV_MESA_RAM_BUDGET, 0)) {
        for (uint32_t i = 0; i < pages; i++) pmm_free(p + i * PAGE_SIZE);
        release_pages();
        return -ENOMEM;
    }
    mm_claim(p, pages, MM_DMA);
    platform.pin = (struct mm_pin){.generation = platform.owner.generation, .first_pfn = p / PAGE_SIZE, .pages = pages,
        .address_mask = UINT32_MAX, .alignment = PAGE_SIZE, .direction = MM_PIN_BIDIRECTIONAL};
    if (mm_pin(&platform.pin)) { mm_release(p, pages, MM_DMA); release_pages(); return -ENOMEM; }
    platform.pages_phys = p;
    platform.pages_count = pages;
    return 0;
}

/* The heap: VRAM from the first 1 MiB boundary after the scanout to below
 * the 512 KiB of instance memory nouveau keeps at the top (nv04_instmem.c),
 * which also holds the owner's 128 KiB tail. Claimed by every begin, in the
 * current mode, and released by end after a clean unload (round 6). */
static int layout(struct nv_mesa_config *c)
{
    const struct pci_func *pci=display_driver_owner();
    if (!pci) return -ENODEV;
    c->pci_device=pci->device;
    c->engine_device=platform.view.device;
    c->pci_bdf=(unsigned)pci->bus<<8 | (unsigned)pci->dev<<3 | pci->fn;
    c->pci_subsystem_vendor=pci->sub_vendor;
    c->pci_subsystem_device=pci->sub_device;
    uint32_t first = (platform.view.fb.size + 0xfffffu) & ~0xfffffu;
    uint32_t end = platform.view.vram_bytes - (1u << 20);
    if (end <= first || end - first < (4u << 20)) return -ENOSPC;
    if (!platform.heap) {
        if (!platform.native) {
            platform.heap = nv2d_mesa_heap(first, end - first);
            if (!platform.heap) return -EBUSY;
        }
        platform.heap_first = first;
        platform.heap_bytes = end - first;
    }
    if (!platform.cookie) platform.cookie = vmm_reserve_mmio(NV_MESA_COOKIE_BYTES);
    if (!platform.cookie) return -ENOMEM;
    c->bar0 = platform.view.bar0;
    c->bar1 = platform.view.bar1;
    /* The BIOS maps pci_resource_len(BAR1), not the 2D CPU window clamped
     * to installed VRAM. A larger decoding aperture may alias that VRAM. */
    c->bar1_bytes = pci_bar_bytes(display_driver_owner(), 1);
    if (!c->bar1_bytes) return -ENODEV;
    c->vram_bytes = platform.view.vram_bytes;
    c->irq = display_driver_owner() ? display_driver_owner()->irq_line : 0;
    if (!c->irq) c->irq = 0xff; /* drm_irq_install needs a line number; none is requested */
    c->mmio_cookie = (uintptr_t)platform.cookie;
    c->heap = platform.heap;
    c->heap_first = platform.heap_first;
    c->heap_bytes = platform.heap_bytes;
    c->ram_budget = NV_MESA_RAM_BUDGET;
    c->scanout_offset = 0;
    c->scanout_pitch = platform.view.fb.pitch;
    return 0;
}

static int owner_stop(void *ctx) { (void)ctx; return nv2d_mesa_owner_stop(); }
/* A claim of a begin that did not load (or of a clean end) goes. */
static void release_heap(void)
{
    if (platform.heap && nv2d_mesa_heap_release()) platform.lost = true;   /* quarantined: retained */
    platform.heap = NULL;
}
static int begin(void *ctx, struct nv_mesa_config *c)
{
    (void)ctx;
    if (platform.loaded || platform.lost) return -EBUSY;
    int e = nv2d_mesa_view(&platform.view);
    if (!e && (platform.view.device < 0x0020 || nv2d_architecture(platform.view.device) >= 0x30)) e = -EOPNOTSUPP;
    if (!e) {
        /* Binding installs callbacks only; original nouveau_mem_init_agp does
         * the first bridge request. No v6.1 active-device singleton is used. */
        int a = linuxdrm_kernel_agp_bind(display_driver_owner(), &platform.agp);
        if (a && (platform.agp.acquired || platform.agp.error)) e = -EIO;
        else if (a) memset(&platform.agp, 0, sizeof(platform.agp));
        /* No registered requester leaves an empty group: original PCI GART. */
    }
    if (!e) e = layout(c);
    if (!e) e = reserve_pages();
    if (!e) {
        /* round 6: lent with this port's owner stop (the DOS hand-off) */
        e = nv2d_mesa_lend(owner_stop, NULL);
        if (e) release_pages();
    }
    if (e) release_heap();
    platform.loaded = !e;
    klog("[3d] nouveau-mesa begin pci=10de:%04x result=%d heap_first=%u heap_bytes=%u ram=%u",
         platform.view.device, e, platform.heap_first, platform.heap_bytes, NV_MESA_RAM_BUDGET);
    return e;
}

/* Inside the owner stop (stopping) the take-back is the mode set's: the
 * engines go back unlent and nv2d's stop proves them stopped; a lost port
 * likewise gives them back without a take-back, its memory and claims
 * retained. */
static int end(void *ctx, int lost)
{
    (void)ctx;
    if (!platform.loaded) return 0;
    int e = lost || platform.lost || platform.agp.error || platform.agp.acquired || platform.agp_maps ||
        platform.irq_attached ? -EIO : 0;
    if (platform.master && bus_master(NULL, 0)) e = -EIO;
    if (!e) release_pages();
    bool clean = !e && !platform.lost;
    /* nouveau is unloaded: the heap claim goes (a failed release
     * quarantines it, no 3D for the boot; the 2D take-back still runs) */
    if (clean) release_heap();
    if (platform.lost) { e = -EIO; clean = false; }
    if (clean && !platform.stopping) e = nv2d_mesa_restart();
    else nv2d_mesa_unlend();
    platform.loaded = false;
    klog("[3d] nouveau-mesa end result=%d lost=%d stop=%d", e, lost || platform.lost, platform.stopping);
    if (e) platform.lost = true;
    return e;
}

/* mesalock (docs/validation/mesalock.md): while the port is loaded nouveau
 * owns PFIFO, PGRAPH and instance memory, and the stopped 2D owner (lent,
 * nv2d.h) answers its own stop with this port's owner stop (round 6; before,
 * it refused). The hand-off (begin: the owner's stop path),
 * nouveau_load, every ioctl, the DRI2 present, the poll and nouveau_unload
 * still run beside the desktop's cursor, LeaveVT and the DOS mode provider,
 * all of which run under the fbdev presenter, and a Mesa DRM operation runs
 * under the render3d service reservation (the display worker's poll, or
 * since fx-q3cpu round 4 a CONTROL in the calling thread) without it
 * (display_present_drm_control releases lease_lock before dispatching). So the dispatcher client (mesa_owner.c)
 * and the hardware probe run each of them inside one presenter 3D section
 * (fbdev_render3d_enter), as the Savage owner brackets its BCI. end's
 * take-back (nv2d_mesa_restart: fbdev_accel_probe takes the presenter
 * itself) runs after the section. A refused section touched nothing. */
static int section_enter(void *ctx)
{
    (void)ctx;
    if (platform.lost) return -EACCES;
    /* round 6: the client's close inside the owner stop, which holds the
     * presenter (nv2d's stop) and the service's DRM exclusion with no
     * request at work: no other DRM operation can run, the probe enters
     * the presenter itself (probe_enter), so nothing else takes this path. */
    if (platform.stopping) return 0;
    return fbdev_render3d_enter(platform.owner.generation);
}
static void section_leave(void *ctx)
{
    (void)ctx;
    if (platform.native) native.idle = false;
    if (!platform.stopping) fbdev_render3d_leave();
}

/* fx-nv30 round 6 (directive "Round 6"; docs/design/f7-family-nvidia-nv30.md
 * section 18.1): the DOS hand-off, the owner-stop/restore contract of the
 * other 3D owners (matrox3d_owner_stop, intel3d_owner_stop, sis3d_owner_stop,
 * the 6.1.100 port's nv2d_nv61_owner_stop; design 17.3), adopted by this port
 * instead of refusing a mode change while a client is open. nv2d's stop
 * (engine.c) calls it while the engines are lent to this port, under the
 * presenter, before a mode change (DOS full screen, a Win32 present lease,
 * the desktop's own mode set) revokes the 2D owner's mappings:
 *  - the qualification of this generation ends (no attach, no OPEN);
 *  - the open client is closed as its CLOSE closes it (mesa_owner.c
 *    close_device: nv_mesa_destroy, i.e. nouveau's lastclose and
 *    module_exit), under the service's DRM lifetime exclusion with no
 *    request at work (drm.c drm_use), so nothing else reaches the port
 *    meanwhile: its sections run under the stop's presenter and end skips
 *    the take-back (stopping); bus mastering, the pages and the heap claim
 *    go and the engines go back unlent;
 *  - the render3d service is closed (render3d_close). A service quarantined
 *    with nothing in flight stays retained and does not block
 *    (render3d_close_retained); anything at work keeps the refusal, with
 *    the client and the port untouched;
 *  - a lost port is never called again: bus mastering off, its memory and
 *    claims retained for the boot, the engines go back unlent.
 * nv2d's stop then proves PFIFO and PGRAPH stopped (pfifo_off; a failed
 * proof quarantines the 2D owner and the mode set falls back to VESA).
 * Restore: the new mode's 2D start (nv2d_engine_init, DM9) and a fresh
 * provisional GL OPEN and rendered check in the new generation;
 * nothing of the old generation is reused: a VBE mode set or a DOS program
 * may write any VRAM below its frame size and the VBIOS may reprogram the
 * board (Windows 98 manages the video memory of a full-screen MS-DOS session
 * itself, Resource Kit wrkc25_3.htm: "Retain video memory", "video memory
 * usage"). -EBUSY while the probe runs. */
static int stop_refused(int e)
{
    klog("[3d] nouveau-mesa stop refused=%d", e);
    return e;
}
int nv2d_mesa_owner_stop(void)
{
    if (platform.probing || __atomic_load_n(&platform.binding, __ATOMIC_ACQUIRE)) return stop_refused(-EBUSY);
    struct render3d_service *s = platform.consumer;
    platform.qualified = false;        /* the qualification of this generation ends */
    platform.ended = true;
    platform.owner.ready = 0;
    if (platform.lost) {
        if (s) {
            if (!s->quarantined) render3d_device_lost(s);
            if (!render3d_close_retained(s, -EIO)) return stop_refused(-EBUSY);
            s->admission = false;
        }
        if (platform.master) (void)bus_master(NULL, 0);
        nv2d_mesa_unlend();
        klog("[3d] nouveau-mesa stop result=%d lost=1 loaded=%d", -EIO, platform.loaded);
        return 0;
    }
    int closed = 0;
    if (s) {
        if (!render3d_drm_exclude(s)) return stop_refused(-EBUSY);   /* an OPEN, a CLOSE or a teardown at work */
        int e = __atomic_load_n(&s->drm_users, __ATOMIC_SEQ_CST) ? -EBUSY : 0;   /* a request at work */
        if (!e) {
            platform.stopping = true;
            e = drm_close_excluded(s);     /* the client's CLOSE; 0 without a client */
            platform.stopping = false;
        }
        render3d_drm_unexclude(s);
        if (e && !render3d_close_retained(s, e)) return stop_refused(e);
        if (e) {
            /* The close lost the port (end gave the engines back unlent,
             * bus mastering off): retained for the boot. */
            s->admission = false;
        } else {
            closed = render3d_close(s);    /* no client: the admission closes, the backend detaches */
            if (closed && render3d_close_retained(s, closed)) s->admission = false;
        }
    }
    if (platform.loaded && !platform.native) return stop_refused(-EBUSY);   /* no client of this service holds the port */
    nv2d_mesa_unlend();                /* the 2D stop proves the engines stopped */
    klog("[3d] nouveau-mesa stop result=0 lost=%d service=%d", platform.lost, closed);
    return 0;
}

/* ---- DRM-only backend ------------------------------------------------------ */
static bool qualified(void *device, uint32_t generation)
{
    (void)device;
    return platform.qualified && !platform.lost && platform.owner.ready && !platform.ended &&
        platform.qualified_generation == generation;
}
static void quarantine(void *device)
{
    (void)device;
    platform.lost = true;
    platform.owner.ready = 0;
}
static bool provisional(void *device, uint32_t generation)
{
    (void)device;
    /* A failed provisional client may still clean up and CLOSE. Fresh
     * OPEN is separately refused by session_begin's boot-wide latch. */
    return !platform.lost && platform.owner.ready && platform.owner.generation == generation &&
        (!platform.failed || platform.loaded);
}
static int native_borrow(void *ctx, struct nv_mesa_config *c, struct nv_mesa **out)
{
    (void)ctx;
    if (!platform.native || !native.published || !native.nv || platform.failed || !valid()) return -ENODEV;
    int e = native_sync(NULL);
    if (!e) e = nv_mesa_drawable_acquire(native.nv, c);
    if (!e) *out = native.nv;
    return e;
}
static int native_return(void *ctx, struct nv_mesa *nv)
{
    (void)ctx;
    if (!platform.native || nv != native.nv || !valid()) return -EIO;
    return nv_mesa_drawable_release(nv);
}
/* fx-gpunv render minor (mesa_owner.h render_device): a render client's
 * file opens on the published native device, under the same conditions as
 * a borrow, without a drawable or the DDX's sync (it touches no scanout).
 * The owner stop closes every render client with the service's other
 * clients (drm.c drm_close_excluded) before the native display pauses,
 * switches or ends, all of which refuse while the service is attached. */
static int native_render_device(void *ctx, struct nv_mesa **out)
{
    (void)ctx;
    if (!platform.native || !native.published || !native.nv || platform.failed || !valid()) return -ENODEV;
    *out = native.nv;
    return 0;
}
static int attach_locked(struct render3d_service *s, const struct render3d_host *host, uint32_t generation)
{
    if (!generation || platform.lost || platform.failed || platform.probing || platform.stopping) {
        klog("[3d] nouveau-mesa declined reason=unavailable");
        return -ENODEV;
    }
    if (platform.consumer && platform.consumer != s) {
        klog("[3d] nouveau-mesa declined reason=consumer_busy");   /* another service's client holds the port */
        return -ENODEV;
    }
    if (platform.consumer == s) return s->generation == generation ? 0 : -EBUSY;
    struct nv2d_mesa_view view;
    int e;
    if (platform.native) {
        const struct fb_device *fb = fbdev_get();
        if (!native.published || !native.nv || !valid() || !fb || !fb->present || fb->generation != generation ||
            fb->phys != platform.view.bar1 + native.scanout.offset[native.scanout.front] ||
            fb->pitch != native.scanout.pitch || fb->bpp != native.scanout.cpp * 8u) return -ENODEV;
        view = platform.view; view.fb = *fb; e = 0;
    } else e = nv2d_mesa_view(&view);
    if (e || view.fb.generation != generation || view.device < 0x0020 ||
        nv2d_architecture(view.device) >= 0x30 || view.vram_bytes <= (1u << 20)) return -ENODEV;
    uint32_t first = platform.native ? platform.heap_first : (view.fb.size + 0xfffffu) & ~0xfffffu;
    uint32_t heap_end = platform.native ? first + platform.heap_bytes : view.vram_bytes - (1u << 20);
    if (first >= heap_end || heap_end - first < (4u << 20)) return -ENOSPC;
    platform.view = view;
    platform.heap_first = first;
    platform.heap_bytes = heap_end - first;
    platform.ended = false;
    platform.owner = (struct nv_mesa_owner){.io = &io, .generation = generation, .ready = 1,
        .pci_device = view.device, .begin = begin, .end = end, .enter = section_enter, .leave = section_leave,
        .session_begin = session_begin, .session_end = session_end, .checked = session_checked};
    /* A metadata service may precede console adoption. It can never load a
     * second device under live scanout claims: OPEN always borrows the
     * native owner, and refuses until that owner has been published. */
    platform.owner.borrow = native_borrow; platform.owner.return_device = native_return;
    platform.owner.render_device = native_render_device;   /* fx-gpunv render minor */
    platform.owner.pause = marker_pause;                    /* fx-gpunv A9 vblank wait */
    render3d_init(s, host, generation, render3d_nouveau_backend(), &platform.owner,
                  (struct render3d_extent){platform.heap_first, platform.heap_bytes});
    platform.consumer = s;
    return 0;
}
static int attach(struct render3d_service *s, const struct render3d_host *host, uint32_t generation)
{
    if (__atomic_exchange_n(&platform.binding, true, __ATOMIC_ACQ_REL)) return -EBUSY;
    int e = attach_locked(s, host, generation);
    __atomic_store_n(&platform.binding, false, __ATOMIC_RELEASE);
    return e;
}
static void detach(struct render3d_service *s, void *device)
{
    (void)device;
    if (platform.consumer == s) platform.consumer = NULL;
}
/* OPEN preparation runs before the wire worker/service reservation. A
 * console adoption revokes the old generation; it never rewrites the
 * caller's token. Unsupported/refused adoption must not leave a previously
 * queried ordinary service able to initialize under live BAR1 claims. */
static int prepare_render_serialized(void *arg)
{
    uint32_t generation=(uint32_t)(uintptr_t)arg;
    if (platform.lost || platform.failed) return -ENODEV;
    const struct fb_device *f=fbdev_get();
    if (!f || !f->present || f->generation!=generation) return -ENODEV;
    if (platform.native) return native.published && nv2d_mesa_native_matches(f) ? 0 : -EBUSY;
    if (platform.binding || platform.probing || platform.stopping || platform.loaded) return -EBUSY;
    int e=display_render3d_adopt(generation);
    if (!platform.native || !native.published) {
        platform.owner.ready=0;
        return e ? e : -EOPNOTSUPP;
    }
    return e;
}
static int prepare_render(uint32_t generation)
{ return w32_render3d_locked(prepare_render_serialized,(void *)(uintptr_t)generation); }
static void boot_adoption_run(void *arg)
{
    (void)arg;
    uint32_t generation=boot_adoption.generation;
    struct display_binding_ref token;
    int e=-ENODEV;
    /* A stopped/unbinding owner cannot lend its old framebuffer. K2 keeps
     * this task's text resident until it returns, including this refusal. */
    if (display_driver_enter(&token)) {
        const struct display_driver *d=display_driver_bound();
        const struct fb_device *f=fbdev_get();
        if (d && d->modes==&nv2d_native_modes && f && f->present &&
            f->generation==generation && nv2d_mesa_native_ready(f)) {
            e=prepare_render(generation);
            if (e!=-EBUSY) {
                /* A failed transaction can itself publish a fresh fallback
                 * generation. Do not retry POST on that frame either. */
                boot_adoption.attempted=fbdev_get()->generation;
            }
        }
        display_driver_leave(&token);
    }
    klog("[accel] nouveau_ddx boot_adopt generation=%u result=%d",generation,e);
    __atomic_store_n(&boot_adoption.finished,true,__ATOMIC_RELEASE);
}
void nv2d_mesa_desktop_presented(uint32_t generation)
{
    boot_adoption_reap();
    const struct fb_device *f=fbdev_get();
    if (!generation || boot_adoption.task || boot_adoption.attempted==generation ||
        platform.native || platform.lost || platform.failed || !f || !f->present ||
        f->generation!=generation || !nv2d_mesa_native_ready(f)) return;
    boot_adoption.generation=generation;
    __atomic_store_n(&boot_adoption.finished,false,__ATOMIC_RELEASE);
    boot_adoption.task=task_create_kernel("nouveau-ddx",boot_adoption_run,NULL,P_IDLE);
    if (boot_adoption.task) task_start(boot_adoption.task);
}
static const struct render3d_backend backend = {.drm = &nv_mesa_drm_driver, .features = 0, .qualified = qualified,
    .quarantine = quarantine, .attach = attach, .detach = detach, .drm_qualified = provisional,.prepare=prepare_render};
const struct render3d_backend *render3d_nouveau_backend(void) { return &backend; }

/* ---- hardware probe (self-test check display.nouveau_port) ------------------- */
/* The probe's presenter section, never the owner stop's bypass. */
static int probe_enter(void)
{
    return platform.lost ? -EACCES : fbdev_render3d_enter(platform.owner.generation);
}
/* The previous per-open cleanup regression is still exercised directly by
 * the host fixture. Production diagnostics use the native borrow below. */
static int __attribute__((unused)) probe_board(uint32_t generation)
{
    struct nv_mesa_config c = {.width = 64, .height = 64, .cpp = 4, .zcpp = 4};
    if (platform.lost || platform.loaded || platform.stopping || platform.probing || platform.consumer) {
        int e = platform.lost ? -EACCES : -EBUSY;   /* a lost port is never probed again */
        klog("[3d] nouveau-mesa probe refused=%d", e);
        return e;
    }
    /* A diagnostic must never overwrite the provisional service's owner
     * callbacks, even when its client is not open yet. Claim it before
     * the marker can sleep, so attachment cannot race that interval. */
    platform.probing = true;
    platform.owner = (struct nv_mesa_owner){.io = &io, .generation = generation, .ready = 1, .begin = begin, .end = end,
        .enter = section_enter, .leave = section_leave};
    int armed = nv2d_mesa_view(&platform.view);
    if (!armed) armed = session_begin(NULL);
    if (armed) { platform.probing = false; return armed; }
    /* The hand-off, load, swap and unload in one section; end after it. */
    int e = probe_enter();
    if (e) {
        (void)session_end(NULL, 1); /* presenter refused; no hardware access */
        platform.probing = false;
        klog("[3d] nouveau-mesa probe refused=%d", e);
        return e;
    }
    e = begin(NULL, &c);
    bool loaded = !e;
    if (!e && c.cpp * 8u != platform.view.fb.bpp) e = -EOPNOTSUPP;
    struct nv_mesa *nv = NULL;
    if (!e) {
        platform.owner.pci_device = platform.view.device;
        e = nv_mesa_create(&io, &c, &nv);
        if (!e) {
            struct nv_mesa_stats st;
            e = nv_mesa_swap(nv);
            nv_mesa_get_stats(nv, &st);
            klog("[3d] nouveau-mesa probe load chipset=%02x vram=%u fb=%u gart=%u swap=%d interrupts=%u",
                 st.chipset, st.vram_bytes, st.fb_available, st.gart_bytes, e, (unsigned)st.interrupts);
            int d = nv_mesa_destroy(nv);
            if (d) e = d; /* teardown loss outranks an earlier request refusal */
        }
    }
    fbdev_render3d_leave();
    if (loaded) {
        int r = end(NULL, e == -EIO);
        if (r) e = r;
    }
    platform.probing = false;
    platform.probed = true;
    /* This diagnostic only tests a copy: it never replaces rendered
     * admission. Its clean teardown may retire its own fresh marker. */
    int finished = session_end(NULL, !e);
    if (finished) e = finished;
    platform.qualified = false;
    platform.qualified_generation = generation;
    platform.ended = false;
    klog("[3d] nouveau-mesa probe result=%d qualified=%d", e, platform.qualified);
    return e;
}
int nv2d_mesa_probe(uint32_t generation)
{
    if (platform.lost) return -EACCES;
    if (platform.consumer || platform.probing || platform.stopping || platform.binding) return -EBUSY;
    int ready=prepare_render(generation);
    if (ready) return ready;
    if (__atomic_exchange_n(&platform.binding, true, __ATOMIC_ACQ_REL)) return -EBUSY;
    /* The diagnostic shares the same already-POSTed display device as GL.
     * It never creates an original device under the old firmware owner. */
    platform.probing=true;
    platform.owner.generation=fbdev_get()->generation;
    int e=probe_enter();
    if (!e) {
        struct nv_mesa_config c={.width=64,.height=64,.cpp=native.scanout.cpp,.zcpp=4};
        e=nv_mesa_drawable_acquire(native.nv,&c);
        if (!e) {
            e=nv_mesa_swap(native.nv);
            int drained=nv_mesa_drawable_release(native.nv);
            if (drained) e=drained;
        }
        fbdev_render3d_leave();
    }
    if (e==-EIO) { (void)bus_master(NULL,0);platform.lost=true; }
    platform.probing=false;platform.probed=true;
    __atomic_store_n(&platform.binding, false, __ATOMIC_RELEASE);
    return e;
}

int nv2d_mesa_unload_ready(void)
{
    boot_adoption_reap();
    if (boot_adoption.task) return -EBUSY;
    if (platform.native || platform.consumer || platform.probing || platform.binding || platform.stopping || platform.loaded || platform.lost || platform.failed ||
        platform.attempt || platform.pending_end || platform.agp.acquired || platform.agp.error || platform.agp_maps ||
        platform.master || platform.heap || platform.pages_count || platform.page_used || platform.pin.ticket || platform.cpu_views)
        return -EBUSY;
    if (platform.irq_attached || platform.irq_service || platform.irq_context) return -EBUSY;
    int e = nv2d_rom_unload_ready();
    if (!e) e = pci_bios_aperture_idle();
    return e ? e : nv_mesa_unload_ready();
}

int nv2d_mesa_fini(void)
{
    int e = nv2d_mesa_unload_ready();
    if (e) return e; /* No release or state reset on a refusal. */
    e = linuxdrm_kernel_agp_unbind(&platform.agp);
    if (e) return e;
    if (platform.cookie) vmm_release_mmio(platform.cookie, NV_MESA_COOKIE_BYTES);
    memset(&platform, 0, sizeof(platform));
    memset(&boot_adoption,0,sizeof(boot_adoption));
    return 0;
}

/* K2 exit uses the same complete idle proof as the v3.3 sub-owner. */
void nv2d_mesa_module_release(void)
{
    (void)nv2d_mesa_fini();
}

/* Native fullscreen uses the display service's admitted mode transaction:
 * fbdev/console have no framebuffer alias and no 2D/3D entry can run.
 * Its separate adapter grant stays valid across that revoked generation.
 * The KMS port owns the two pinned buffers; no Linux object escapes. */

static bool native_format(const struct dos_video_mode *m)
{
    if (!m || !m->width || !m->height || m->width>2048 || m->height>2048 ||
        (m->bpp!=16 && m->bpp!=32) || m->pitch<m->width*(m->bpp/8u)) return false;
    /* VBE reports RGB555 in a 16-bit storage unit as well. KMS currently
     * creates RGB565/XRGB8888 only; preserve the inventory's mask contract. */
    const struct ciuki_boot_display *display=&bootinfo_get()->display;
    if (m->bpp==16) for (unsigned i=0; i<display->mode_count && i<CBI_DISPLAY_MAX; i++) {
        const struct ciuki_boot_display_mode *b=&display->modes[i];
        if ((b->id==m->number || (m->firmware_mode && b->id==m->firmware_mode)) && b->green_size && b->green_size!=6)
            return false;
    }
    return true;
}
static bool native_supported(const struct fb_device *f, uint16_t id)
{
    const struct dos_video_mode *m=dos_video_mode(id);
    return m && m->width && m->height && m->width<=2048 && m->height<=2048 &&
        native_format(m) &&
        !platform.native && !platform.lost && !platform.failed && nv2d_mesa_native_ready(f);
}
/* fx-modeseam round 2 (review H3): the begun, published lease's next mode
 * (display.c switch_admitted). native_supported's mode qualification; its
 * session test (!platform.native, nv2d_mesa_native_ready's free grant) is
 * replaced by the session's own state, which native_set then reclaims. */
static bool native_switch_supported(const struct fb_device *f, uint16_t id)
{
    const struct dos_video_mode *m=dos_video_mode(id);
    return f && f->present && m && m->width && m->height && m->width<=2048 && m->height<=2048 &&
        native_format(m) && platform.native && native.nv && native.published &&
        !platform.lost && !platform.failed;
}
static int native_prepare(const struct fb_device *f, uint16_t id)
{
    if (!native_supported(f,id)) return -EOPNOTSUPP;
    native.requested=*dos_video_mode(id);
    native.requested.pitch=(native.requested.width*(native.requested.bpp/8u)+63u)&~63u;
    native.desktop=*f;
    native.prepared=true;
    return 0;
}
/* The complete KMS DDX uses DRM only. Direct register/VGA mappings are
 * outside its native service contract and become contained driver faults. */
static int native_ddx_map(void *ctx, enum xddx_map_kind k, uint64_t phys, uint32_t bytes, void **out)
{ (void)ctx; (void)k; (void)phys; (void)bytes; *out=NULL; return -EOPNOTSUPP; }
static void native_ddx_unmap(void *ctx, enum xddx_map_kind k, void *map, uint32_t bytes)
{ (void)ctx; (void)k; (void)map; (void)bytes; }
static uint32_t native_ddx_read(void *ctx, uint32_t at, unsigned width)
{ (void)ctx; (void)at; (void)width; platform.lost=true; return UINT32_MAX; }
static void native_ddx_write(void *ctx, uint32_t at, unsigned width, uint32_t value)
{ (void)ctx; (void)at; (void)width; (void)value; platform.lost=true; }
static uint8_t native_ddx_in(void *ctx, uint16_t at)
{ (void)ctx; (void)at; platform.lost=true; return UINT8_MAX; }
static void native_ddx_out(void *ctx, uint16_t at, uint8_t value)
{ (void)ctx; (void)at; (void)value; platform.lost=true; }
static void native_ddx_delay(void *ctx, unsigned us) { delay_us(ctx,us); }
static void *native_ddx_alloc(void *ctx, size_t bytes)
{ (void)ctx; return bytes<=KHEAP_MAX_REQUEST ? kmalloc(bytes) : kpages_alloc(bytes); }
static void native_ddx_free(void *ctx, void *ptr, size_t bytes)
{ (void)ctx; if (bytes<=KHEAP_MAX_REQUEST) kfree(ptr); else kpages_free(ptr,bytes); }
static int native_ddx_quiesce(void *ctx) { (void)ctx; return nv_mesa_idle(native.nv); }
static uint64_t native_ddx_now(void *ctx)
{ (void)ctx; return platform.view.engine->io.now(platform.view.engine->io.ctx); }
static int native_ddx_result(int e)
{
    if (platform.lost || native.drm.failed || (native.ddx && nouveau_ddx_fault(native.ddx)) ||
        e==-EIO || e==-ETIMEDOUT) {
        (void)bus_master(NULL,0); platform.lost=true; native.idle=false; return -EIO;
    }
    return e;
}
static int native_ddx_cpu(void)
{
    if (!native.ddx_paused) return 0;
    int e=native.published ? nv2d_mesa_native_cpu_begin(fbdev_get()) : 0;
    if (!e) e=nv_mesa_display_cpu(native.nv,1);
    if (!e) native.ddx_paused=false;
    return native_ddx_result(e);
}
static int native_ddx_pause(void)
{
    int e=0;
    if (!native.ddx_paused) {
        e=nouveau_ddx_sync(native.ddx);
        if (!e) e=nv_mesa_display_cpu(native.nv,0);
        if (!e) native.ddx_paused=true;
    }
    if (!e) e=nv2d_mesa_native_cpu_end();
    return native_ddx_result(e);
}
static int native_set_impl(uint16_t id)
{
    const struct dos_video_mode *m=dos_video_mode(id);
    if (!platform.native || !native.nv || platform.lost || native.published) return -ENODEV;
    if (!native_format(m)) return -EOPNOTSUPP;
    int e=native_ddx_cpu();
    if (!e && native.ddx) {
        e=nouveau_ddx_destroy(native.ddx);
        if (!e) native.ddx=NULL;
    }
    struct xddx_layout l={.bpp=m->bpp,.depth=m->bpp==32 ? 24 : 16,.pitch_pixels=m->width};
    struct xddx_mode mode={.width=m->width,.height=m->height,.refresh=60};
    if (!e) e=nouveau_ddx_start(&native.pci,&native.services,&l,&mode,&native.ddx,&native.front);
    struct nv_mesa_scanout next;
    if (!e) e=nv_mesa_display_scanout(native.nv,&next);
    if (!e && (next.width!=m->width || next.height!=m->height || next.cpp!=m->bpp/8u ||
        next.pitch!=native.front.pitch || next.offset[0]!=native.front.offset ||
        native.front.bytes>UINT32_MAX)) e=-EIO;
    if (!e) {
        next.pixels[0]=native.front.pixels;
        native.scanout=next; native.requested=*m; native.requested.pitch=next.pitch;
        native.generation=next.hotplug_generation;
        struct nv_mesa_stats stats; nv_mesa_get_stats(native.nv,&stats);
        for (uint32_t index=0;index<stats.kms_connectors;index++) {
            struct linuxdrm_kms_output output;
            if (!nv_mesa_kms_output(native.nv,index,&output,NULL,0) && output.connector_id==next.connector_id) {
                native.output=index; break;
            }
        }
    }
    return native_ddx_result(e);
}
static int native_switch_serialized(void *arg)
{
    if (platform.consumer || platform.probing || platform.stopping ||
        __atomic_exchange_n(&platform.binding,true,__ATOMIC_ACQ_REL)) return -EBUSY;
    int e=nv2d_mesa_native_reclaim();
    /* native_set_impl reacquires the DDX's display-file maps. The private
     * scanout CPU API refuses a device owned by those display files. */
    if (!e) { native.published=false; e=native_set_impl((uint16_t)(uintptr_t)arg); }
    __atomic_store_n(&platform.binding,false,__ATOMIC_RELEASE);
    return e;
}
static int native_set(uint16_t id)
{
    return native.published ? w32_render3d_locked(native_switch_serialized,(void *)(uintptr_t)id) : native_set_impl(id);
}
/* Publish original monitor/platform facts through the native driver's
 * ordinary diagnostics. Read once at bind, outside the frame hot path;
 * optional sensor/cache failures never become a GPU admission gate. */
static void native_attribute_diagnostics(void)
{
    struct nv_mesa_attribute a;
    uint32_t after = 0;
    while (!nv_mesa_attribute_next(native.nv, after, &a)) {
        after = a.id;
        size_t length = strlen(a.name);
        bool temperature = length >= 11 && !strncmp(a.name, "temp", 4) &&
            !strncmp(a.name + length - 6, "_input", sizeof("_input"));
        if (!temperature && strncmp(a.name, "platform_ac", sizeof("platform_ac")) &&
            strncmp(a.name, "platform_brightness_percent", sizeof("platform_brightness_percent"))) continue;
        char value[64];
        int e = nv_mesa_attribute_read(native.nv, a.id, value, sizeof(value));
        if (e >= 0) {
            if (e && value[e - 1] == '\n') value[e - 1] = 0;
            klog("[display] nouveau attribute device=%s name=%s value=%s", a.device, a.name, value);
        } else klog("[display] nouveau attribute device=%s name=%s error=%d", a.device, a.name, e);
    }
}
static int native_begin_serialized(void *arg)
{
    uint16_t id=(uint16_t)(uintptr_t)arg;
    if (!native.prepared || id!=native.requested.number || platform.native || platform.loaded ||
        platform.lost || platform.failed || platform.probing || platform.stopping || platform.binding) return -EBUSY;
    /* QUERY may have attached a metadata service without lending the 2D
     * engine. The old framebuffer is now revoked, and this call holds the
     * global DRM reservation: drain that service before taking any BAR1
     * ownership. Failed software preflight leaves it untouched. */
    if (platform.consumer) {
        int closed=nv2d_mesa_owner_stop();
        if (closed) return closed;
        if (platform.consumer) return -EBUSY; /* retained service still names this owner */
    }
    if (__atomic_exchange_n(&platform.binding,true,__ATOMIC_ACQ_REL)) return -EBUSY;
    native.restored=false;
    native.touched=false;
    int e=nv2d_mesa_native_begin(&platform.view);
    if (e) { if (e==-EIO) platform.lost=true; goto done; }
    platform.native=true;
    platform.owner.generation=native.desktop.generation;
    e=session_begin(NULL); /* durable record, outside every presenter lock */
    if (e) goto done;
    int a=linuxdrm_kernel_agp_bind(display_driver_owner(),&platform.agp);
    if (a && (platform.agp.acquired || platform.agp.error)) e=-EIO;
    else if (a) memset(&platform.agp,0,sizeof(platform.agp));
    struct nv_mesa_config c={.pci_device=platform.view.device,.width=native.requested.width,
        .height=native.requested.height,.cpp=native.requested.bpp/8u,.zcpp=4,.display_only=1};
    if (!e) e=layout(&c); /* planned geometry only: BAR1 still unclaimed */
    c.scanout_pitch=native.requested.pitch;
    if (!e) e=reserve_pages();
    if (!e) {
        platform.loaded=true;
        native.touched=true;
        e=nv_mesa_create(&io,&c,&native.nv);
    }
    if (!e) {
        struct nv_mesa_stats stats;
        nv_mesa_get_stats(native.nv,&stats);
        native.bios_restore_required=stats.bios_restore_required!=0;
        const struct pci_func *p=display_driver_owner();
        native.drm=(struct nv2d_vieux_drm){.device=native.nv};
        (void)ksnprintf(native.drm.busid,sizeof(native.drm.busid),"pci:0000:%02x:%02x.%u",p->bus,p->dev,p->fn);
        native.pci=(struct xddx_pci){.vendor=p->vendor,.device=p->device,.revision=p->revision,
            .bus=p->bus,.dev=p->dev,.func=p->fn,.primary=true,.bar0=platform.view.bar0};
        for (unsigned i=0;i<6;i++) { native.pci.bar[i]=p->bar[i]&~15u;native.pci.bar_bytes[i]=pci_bar_bytes(p,i); }
        native.services=(struct xddx_services){.map=native_ddx_map,.unmap=native_ddx_unmap,
            .reg_read=native_ddx_read,.reg_write=native_ddx_write,.port_in=native_ddx_in,.port_out=native_ddx_out,
            .delay_us=native_ddx_delay,.now_us=native_ddx_now,.alloc=native_ddx_alloc,.free=native_ddx_free,
            .gpu_quiesce=native_ddx_quiesce,.drm=&nv2d_vieux_drm_ops,.drm_ctx=&native.drm};
        e=native_set(id); /* original DDX probes and routes its own KMS outputs */
    }
    if (!e) native_attribute_diagnostics();
    if (e==-EIO) { (void)bus_master(NULL,0); platform.lost=true; }
done:
    __atomic_store_n(&platform.binding,false,__ATOMIC_RELEASE);
    return e;
}
static int native_begin(uint16_t id)
{ return w32_render3d_locked(native_begin_serialized,(void *)(uintptr_t)id); }
static int native_poll(void)
{
    if (!platform.native || !native.nv || platform.lost || !valid()) return -ENODEV;
    int e=nv_mesa_poll(native.nv);
    struct nv_mesa_stats stats;
    nv_mesa_get_stats(native.nv,&stats);
    if (!e && stats.kms_hotplug_generation!=native.generation) {
        struct linuxdrm_kms_output output;
        e=nv_mesa_kms_output(native.nv,native.output,&output,NULL,0);
        if (!e && (output.connector_id!=native.scanout.connector_id || output.status==2)) e=-ENODEV;
        if (!e) native.generation=stats.kms_hotplug_generation;
        klog("[display] nouveau-native hotplug=%u result=%d",stats.kms_hotplug_generation,e);
    }
    if (e==-EIO) { (void)bus_master(NULL,0); platform.lost=true; }
    return e;
}
static int native_write(uint32_t offset, const void *data, uint32_t bytes)
{
    if (native.published) return -EBUSY;
    if ((!data && bytes) || offset>native.scanout.bytes || bytes>native.scanout.bytes-offset) return -EINVAL;
    int e=native_poll();
    if (e) return e;
    volatile uint8_t *dst=native.scanout.pixels[native.scanout.front];
    const uint8_t *src=data;
    for (uint32_t i=0; i<bytes; i++) dst[offset+i]=src[i];
    framebuffer_write_drain();
    return 0;
}
static int native_lfb(struct display_lfb *out)
{
    if (!out) return -EINVAL;
    if (native.published) return -EBUSY;
    int e=native_poll();
    if (e) return e;
    uint32_t phys=platform.view.bar1+native.scanout.offset[native.scanout.front];
    uint32_t cache=0;
    if (!vmm_cache_alias_ok(phys,native.scanout.bytes,cache)) {
        cache=PTE_PCD|PTE_PWT;
        if (!vmm_cache_alias_ok(phys,native.scanout.bytes,cache)) return -EOPNOTSUPP;
    }
    *out=(struct display_lfb){.physical=phys,.bytes=native.scanout.bytes,.pitch=native.scanout.pitch,
        .width=native.scanout.width,.height=native.scanout.height,.bpp=native.scanout.cpp*8u,
        .cache_flags=cache,.mapped=native.scanout.pixels[native.scanout.front]};
    return 0;
}
static int native_publish(struct fb_device *out)
{
    if (!out || !platform.native || !native.nv || native.published || platform.lost) return -EINVAL;
    int e=native_poll();
    if (!e) e=native_ddx_cpu();
    if (!e) e=nouveau_ddx_sync(native.ddx);
    struct nv_mesa_scanout frame;
    if (!e) e=nv_mesa_display_scanout(native.nv,&frame);
    if (!e) e=native_ddx_pause();
    if (e) return native_ddx_result(e);
    native.scanout=frame;
    native.published=true;
    native.idle=false; /* re-enabled only after the new fbdev view is delegated */
    uint32_t bytes=((uint32_t)native.front.bytes+PAGE_SIZE-1)&~(PAGE_SIZE-1);
    e=nv2d_mesa_native_publish(frame.offset[frame.front],bytes);
    if (e) { (void)bus_master(NULL,0);platform.lost=true;return -EIO; }
    *out=(struct fb_device){.width=frame.width,.height=frame.height,.pitch=frame.pitch,.size=bytes,
        .phys=platform.view.bar1+frame.offset[frame.front],.bpp=frame.cpp*8u,
        .red_size=frame.cpp==4 ? 8 : 5,.red_pos=frame.cpp==4 ? 16 : 11,
        .green_size=frame.cpp==4 ? 8 : 6,.green_pos=frame.cpp==4 ? 8 : 5,
        .blue_size=frame.cpp==4 ? 8 : 5,.mode_id=native.requested.number};
    return 0;
}
static int native_end_serialized(void *arg)
{
    (void)arg;
    if (!platform.native) return platform.lost ? -EIO : 0;
    if (platform.lost) return -EIO;
    if (platform.consumer || platform.probing || platform.stopping ||
        __atomic_exchange_n(&platform.binding,true,__ATOMIC_ACQ_REL)) return -EBUSY;
    int e=0;
    if (native.published) {
        e=native_ddx_pause();
        if (!e) e=nv2d_mesa_native_reclaim();
        if (!e) native.published=false;
        if (!e) e=native_ddx_cpu();
    }
    if (!e && native.nv) {
        if (native.ddx) {
            e=nouveau_ddx_destroy(native.ddx);
            if (!e) native.ddx=NULL;
        }
        if (!e) e=nv_mesa_destroy(native.nv); /* original display destroy restores saved graph */
        if (!e) { native.nv=NULL; native.restored=true; }
    }
    if (!e) {
        /* Clean unload before returning pages/heap; no 2D take-back inside
         * an admitted display change. The next committed mode starts it. */
        platform.stopping=true;
        if (platform.loaded) e=end(NULL,0);
        else { release_pages(); release_heap(); if (platform.lost) e=-EIO; }
        platform.stopping=false;
        if (!e) e=nv2d_mesa_native_end();
    }
    if (e) { (void)bus_master(NULL,0); platform.lost=true; }
    else platform.native=false;
    if (platform.attempt) (void)session_end(NULL,!e);
    __atomic_store_n(&platform.binding,false,__ATOMIC_RELEASE);
    /* Failed original initialization has no complete saved output graph.
     * Require mediated firmware restoration instead of claiming it restored. */
    return e ? e : native.touched && (!native.restored || native.bios_restore_required) ? -ENODEV : 0;
}
static int native_end(void) { return w32_render3d_locked(native_end_serialized,NULL); }
static void native_complete(bool recovered)
{
    if (recovered && !platform.native) memset(&native,0,sizeof(native));
}
static int native_suspend_serialized(void *arg)
{
    (void)arg;
    if (!platform.native || !native.nv || platform.lost || native.suspended) return -ENODEV;
    if (platform.consumer || platform.probing || platform.stopping ||
        __atomic_exchange_n(&platform.binding, true, __ATOMIC_ACQ_REL)) return -EBUSY;
    int e = 0;
    if (native.published) {
        e = native_ddx_pause();
        if (!e) e = nv2d_mesa_native_reclaim();
        if (!e) native.published = false;
    }
    if (!e) e = native_ddx_pause();
    if (!e) e = nv_mesa_suspend(native.nv);
    if (!e) native.suspended = true;
    if (e == -EIO) { (void)pm_contain(); platform.lost = true; }
    __atomic_store_n(&platform.binding, false, __ATOMIC_RELEASE);
    return e;
}
static int native_suspend(void) { return w32_render3d_locked(native_suspend_serialized, NULL); }
static int native_resume_serialized(void *arg)
{
    struct fb_device *out = arg;
    if (!out || !platform.native || !native.nv || platform.lost) return -EIO;
    if (platform.consumer || platform.probing || platform.stopping ||
        __atomic_exchange_n(&platform.binding, true, __ATOMIC_ACQ_REL)) return -EBUSY;
    int e = 0;
    /* An early suspend refusal can precede reclaim; an allocation refusal
     * can follow it. Both aborts republish the same retained BO with a fresh
     * framebuffer claim, never restore old grants. */
    if (native.published) {
        e = native_ddx_pause();
        if (!e) e = nv2d_mesa_native_reclaim();
        if (!e) native.published = false;
    }
    if (!e && native.suspended) {
        e = nv_mesa_resume(native.nv, &native.scanout);
        if (!e) native.suspended = false;
    }
    if (!e) e = native_ddx_cpu();
    if (!e) e = native_publish(out);
    if (e == -EIO) { (void)pm_contain(); platform.lost = true; }
    __atomic_store_n(&platform.binding, false, __ATOMIC_RELEASE);
    return e;
}
static int native_resume(struct fb_device *out) { return w32_render3d_locked(native_resume_serialized, out); }
const struct display_mode_provider nv2d_native_modes={.supported=native_supported,.prepare=native_prepare,
    .begin=native_begin,.set_mode=native_set,.write=native_write,.lfb=native_lfb,
    .end=native_end,.complete=native_complete,.publish=native_publish,.bios_modes=true,
    .suspend=native_suspend,.resume=native_resume,.switch_supported=native_switch_supported};

/* Native KMS owns PFIFO/PGRAPH for the whole display lease, including the
 * interval without GL. fbdev retains these synchronous presenter hooks;
 * ordinary CPU drawing uses the published front only after sync. */
static bool native_cpu_ready(void *ctx)
{ (void)ctx; return platform.native && native.idle && !native.ddx_paused && !native.suspended && !platform.lost; }
static unsigned native_caps(void *ctx)
{ (void)ctx; return native_cpu_ready(NULL) ? 1u | (nouveau_ddx_cursor_capable(native.ddx) ? 2u : 0) : 0; }
static int native_sync(void *ctx)
{
    (void)ctx;
    int e = native_poll();
    if (!e) e = native_ddx_cpu();
    if (!e) e = native_ddx_result(nouveau_ddx_sync(native.ddx));
    native.idle = !e;
    if (e == -EIO) { (void)bus_master(NULL,0); platform.lost=true; }
    return e;
}
static int native_stop(void *ctx)
{
    (void)ctx;
    /* Called with the presenter held, as the ordinary 2D owner's stop. */
    int e = nv2d_mesa_owner_stop();
    if (!e) e = native_ddx_pause();
    native.idle=false;
    return e;
}
static int native_fill(void *ctx, const struct fb_rect *r, uint32_t pixel)
{
    (void)ctx;
    if (!r || !native_cpu_ready(NULL) || native.ddx_paused) return -EIO;
    native.idle=false;
    int e=native_ddx_result(nouveau_ddx_fill(native.ddx,r->x,r->y,r->width,r->height,pixel));
    native.idle=!e || e==-EINVAL || e==-EOPNOTSUPP;
    return e;
}
static int native_copy(void *ctx, const struct fb_rect *r, int32_t x, int32_t y)
{
    (void)ctx;
    if (!r || !native_cpu_ready(NULL) || native.ddx_paused) return -EIO;
    native.idle=false;
    int e=native_ddx_result(nouveau_ddx_copy(native.ddx,r->x,r->y,x,y,r->width,r->height));
    native.idle=!e || e==-EINVAL || e==-EOPNOTSUPP;
    return e;
}
static int native_cursor_set(void *ctx, const struct accel_cursor *c)
{
    (void)ctx;
    if (!native_cpu_ready(NULL)) return -EIO;
    native.idle=false;
    int e=native_ddx_result(nv2d_ddx_cursor_set(native.ddx,c,fbdev_get()));
    native.idle=!e || e==-EINVAL || e==-EOPNOTSUPP;
    return e;
}
static int native_cursor_move(void *ctx, int32_t x, int32_t y)
{
    (void)ctx;
    if (!native_cpu_ready(NULL)) return -EIO;
    return native_ddx_result(nouveau_ddx_cursor_move(native.ddx,x,y));
}
static int native_cursor_show(void *ctx, bool show)
{
    (void)ctx;
    if (!native_cpu_ready(NULL)) return -EIO;
    return native_ddx_result(nouveau_ddx_cursor_show(native.ddx,show));
}
static int native_cursor_off(void *ctx) { return native_cursor_show(ctx,false); }
static const struct accel_ops native_ops = {.sync=native_sync,.stop=native_stop,
    .fill_rect=native_fill,.copy_rect=native_copy,
    .cursor_set=native_cursor_set,.cursor_move=native_cursor_move,.cursor_show=native_cursor_show,
    .cursor_off=native_cursor_off,
    .capabilities=native_caps,.cpu_ready=native_cpu_ready};
bool nv2d_mesa_native_matches(const struct fb_device *f)
{
    const struct fb_device *current=fbdev_get();
    if (!platform.native || !native.published || !native.nv || !valid() || !f || !f->present ||
        !current || !current->present || f->handle!=current->handle || f->generation!=current->generation ||
        f->phys != platform.view.bar1 + native.scanout.offset[native.scanout.front] ||
        f->size < native.scanout.bytes || f->width != native.scanout.width ||
        f->height != native.scanout.height || f->pitch != native.scanout.pitch ||
        f->bpp != native.scanout.cpp * 8u) return false;
    return true;
}
const struct accel_ops *nv2d_mesa_native_guard(void)
{
    /* Even a refused 2D activation needs a correctly stamped synchronous
     * guard/IRQ owner for the already published native display. This does
     * not grant rendered admission or revive a failed client. */
    const struct fb_device *f=fbdev_get();
    if (nv2d_mesa_native_matches(f)) platform.owner.generation=f->generation;
    return platform.native ? &native_ops : NULL;
}
const struct accel_ops *nv2d_mesa_native_accel(const struct fb_device *f)
{
    if (!nv2d_mesa_native_matches(f)) return NULL;
    platform.owner.generation = f->generation;
    if (native_ddx_cpu() || native_sync(NULL)) return NULL;
    return &native_ops;
}
