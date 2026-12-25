/* SPDX-License-Identifier: GPL-2.0-only
 * fx-r300 round 6 (directive items 1-2; docs/design/f7-family-radeon-r300.md
 * section 14): radeon2d's kernel side of the R300/R4xx KMS render3d backend.
 * It hands the backend (kms_owner.c) what radeon2d owns: the PCI function,
 * its register window (the whole 64 KiB BAR2, engine.h radeon_register_bytes),
 * the video BIOS shadow, the bus-master bit of its PCI_COMMAND word, and - for
 * each module lifetime - the 3D heap (kms_vram.c) over the kernel's
 * resource registry; round 7: the module's on-demand aperture mappings;
 * round 8 (D24): each one the kernel's freeable ioremap (core/vmm.c). No
 * register is programmed here. The backend lives in the staged
 * radeon_kms_staged.o (scripts/build_kernel.py stage_radeon_kms), which
 * RADEON.CKM links (fx-kmod K2): this file reaches it through its one
 * operation table (kms_owner.h radeon_kms_backend_operations), an ordinary
 * reference inside the module. Before K2 each entry point was a weak symbol
 * that stayed NULL until the object was linked; a module cannot carry a weak
 * undefined reference (docs/design/kernel-modules.md KM2). */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/mm.h>
#include <ciuki/registry.h>
#include <ciuki/display_driver.h>
#include <ciuki/task.h>
#include <ciuki/system_settings.h>
#include "../../../fs/fs_port.h"
#include "../attempt_session.h"
#include "../render3d.h"
#include "../render3d_scanout.h"
#include "../linuxdrm/kernel.h"
#include "engine.h"
#include "kms_owner.h"
#include "kms_vram.h"
#include "kms_host.h"
#include "kms_worker.h"
#include <stdarg.h>

/* The KMS backend's entry points (kms_owner.c). */
static const struct radeon_kms_backend_operations *const kms = &radeon_kms_backend_operations;
/* fx-animfluid round 4 (savage3d_owner.c, vmwaresvga/driver.c use it so);
 * round 8: mtrr.c's PAT state (fx-gpuplat round 4). */
extern bool mtrr_framebuffer_extend(uint32_t, uint32_t) __attribute__((weak));
extern bool mtrr_pat_write_combining(void) __attribute__((weak));
int radeon_kms_display_restore_scratch(void *ctx, const unsigned int scratch[8]);
int radeon_mesa_display_write_byte(unsigned reg, uint8_t value);   /* driver.c */

#define PCI_COMMAND_MASTER 4u
#define VIDEO_BIOS_WINDOW 0x10000u   /* C0000h-CFFFFh, the shadowed VGA BIOS */

static struct {
    bool started;
    struct radeon_engine *engine;
    struct pci_func pci;
    uint32_t fb_phys, vram, scanout, cursor, width, height, pitch, cpp;
    struct radeon_kms_vram_hold hold;
    uint32_t holds, refusals;
    const char *reason;
    int release_error;   /* fx-gpuedges E5: a failed VRAM give-back, owed to the next 2D stop */
} k = {.hold = {.handle = -1}, .reason = "not_started"};

/* ---- the function's configuration space ------------------------------------- */
/* Reads of the function's header; the only write is PCI_COMMAND's
 * bus-master bit (Linux pci_set_master/pci_clear_master: the CP's ring,
 * GART and write-back fetches, radeon_device.c / r100.c), every other
 * write refused. Mechanism #1, interrupts off around the address/data pair
 * as radeon_mesa_display_master does. */
static int config_pci(const struct pci_func *p, int write, unsigned int where, unsigned int bytes,
                      unsigned int *value)
{
    if (!value || (bytes != 1 && bytes != 2 && bytes != 4) || where > 256u - bytes || where % bytes)
        return -EINVAL;
    uint32_t address = 0x80000000u | (uint32_t)p->bus << 16 | (uint32_t)p->dev << 11 | (uint32_t)p->fn << 8;
    uint32_t f = irq_save();
    outl(0xcf8, address | (where & 0xfcu));
    uint32_t dword = inl(0xcfc);
    uint32_t mask = bytes == 4 ? 0xffffffffu : (1u << (bytes * 8u)) - 1u;
    uint32_t old = (dword >> ((where & 3u) * 8u)) & mask;
    int e = 0;
    if (!write) {
        *value = old;
    } else if (where != 4 || bytes != 2 || ((*value ^ old) & 0xffffu & ~PCI_COMMAND_MASTER) || dword == 0xffffffffu) {
        e = -EPERM;
    } else {
        cpu_outw(0xcfc, (uint16_t)*value);
        outl(0xcf8, address | 4u);
        if ((inl(0xcfc) & 0xffffu) != (*value & 0xffffu)) e = -EIO;
    }
    irq_restore(f);
    return e;
}
static int config(void *ctx, int write, unsigned int where, unsigned int bytes, unsigned int *value)
{
    (void)ctx;
    return k.started ? config_pci(&k.pci, write, where, bytes, value) : -EINVAL;
}

/* ---- the video BIOS (Linux pci_map_rom of the boot VGA device: the shadow
 * at C0000h, arch/x86/pci/fixup.c pci_fixup_video IORESOURCE_ROM_SHADOW) --- */
static int rom_shadow(const unsigned char **data, size_t *bytes)
{
    const volatile uint8_t *bios = (const volatile uint8_t *)P2V(0xC0000u);
    if (!data || !bytes) return -EINVAL;
    /* radeon2d holds the boot display (display_driver_select proved the
     * firmware frame buffer is this function's BAR0), so the shadowed VGA
     * BIOS is this board's; its PCI data structure must say so. */
    if (bios[0] != 0x55 || bios[1] != 0xaa || !bios[2]) return -ENODEV;
    unsigned size = (unsigned)bios[2] * 512u, pcir = bios[0x18] | (unsigned)bios[0x19] << 8;
    if (size > VIDEO_BIOS_WINDOW) size = VIDEO_BIOS_WINDOW;
    if (pcir < 0x1c || pcir > size - 0x18 || bios[pcir] != 'P' || bios[pcir + 1] != 'C' || bios[pcir + 2] != 'I' ||
        bios[pcir + 3] != 'R' || (bios[pcir + 4] | (unsigned)bios[pcir + 5] << 8) != 0x1002 || bios[pcir + 0x0f] != 3)
        return -ENODEV;
    *data = (const unsigned char *)bios;
    *bytes = size;
    return 0;
}
static int rom(void *ctx, const unsigned char **data, size_t *bytes)
{
    (void)ctx;
    return k.started ? rom_shadow(data, bytes) : -EINVAL;
}
static void rom_release(void *ctx, const unsigned char *data, size_t bytes) { (void)ctx; (void)data; (void)bytes; }

static int write8(void *ctx, unsigned int reg, unsigned char value)
{
    (void)ctx;
    return radeon_mesa_display_write_byte(reg, value);
}

/* ---- the VRAM ops of kms_vram.c ----------------------------------------------- */
static struct registry_inventory_copy inventory;   /* 3 KiB: not on a 4 KiB kernel stack */
static unsigned busy(void *ctx, uint32_t phys, uint32_t vram, struct radeon_kms_vram_busy *out, unsigned max)
{
    (void)ctx;
    registry_inventory(&inventory);
    if (inventory.truncated) return max + 1;
    unsigned n = 0;
    uint64_t end = (uint64_t)phys + vram;
    for (unsigned i = 0; i < inventory.resource_count; i++) {
        const struct resource *r = &inventory.resources[i];
        if (r->type != RES_MMIO || r->state == RS_RELEASED || r->end <= phys || r->start >= end) continue;
        if (n == max) return max + 1;
        out[n++] = (struct radeon_kms_vram_busy){(r->start > phys ? r->start : phys) - phys,
                                                 (uint32_t)((r->end < end ? r->end : end) - phys)};
    }
    return n;
}

static int claim(void *ctx, uint32_t start, uint32_t end, int *handle, uint32_t *generation)
{
    (void)ctx;
    int h = registry_claim(RES_MMIO, start, end, "radeon-kms-3d", false);
    if (h < 0) return h;
    const struct resource *r = registry_get((unsigned)h);
    gen_t g = r ? r->generation : 0;
    if (!r || registry_activate(h, g)) {
        registry_quarantine(h, g);
        return -EIO;
    }
    *handle = h;
    *generation = g;
    return 0;
}

/* The release proof: nothing of this owner maps VRAM any more (round 7:
 * no live io mapping of the module's). */
static bool unmapped(int handle, gen_t generation)
{
    return handle == k.hold.handle && generation == k.hold.generation && !k.hold.held && !k.hold.io.live;
}

static int release(void *ctx, int handle, uint32_t generation)
{
    (void)ctx;
    const struct resource *r = registry_get((unsigned)handle);
    int saved = k.hold.handle;
    uint32_t saved_generation = k.hold.generation;
    k.hold.handle = handle;
    k.hold.generation = generation;
    int e = r && r->state == RS_CLAIMED ? 0 : registry_quiesce(handle, generation, unmapped);
    if (!e) e = registry_release(handle, generation);
    if (e) registry_quarantine(handle, generation);
    k.hold.handle = saved;
    k.hold.generation = saved_generation;
    return e;
}

/* One on-demand mapping of the module's (round 7; round 8, lead decision
 * D24: the kernel's freeable ioremap, no fixed window): write-combined as
 * Linux maps the aperture (radeon_bo_init: arch_io_reserve_memtype_wc +
 * arch_phys_wc_add over the whole aperture, radeon_object.c 390-400) unless
 * the caller asked for uncached. Linux's arch_phys_wc_add adds an MTRR only
 * when the CPU has no PAT (arch/x86/kernel/cpu/mtrr/mtrr.c: "if
 * (pat_enabled() || !mtrr_enabled()) return 0"); so here: without PAT the
 * framebuffer MTRR grows from the scanout's base over the range
 * (mtrr_framebuffer_extend), with PAT vmm_ioremap uses PAT WC. vmm_ioremap
 * keeps the type every existing kernel alias of the frames has (fbdev's
 * scanout alias included): never a mixed alias. */
static void *io_remap(void *ctx, uint32_t phys, uint32_t bytes, bool uncached, bool *wc)
{
    (void)ctx;
    *wc = false;
    bool pat = mtrr_pat_write_combining && mtrr_pat_write_combining();
    if (!uncached && !pat && mtrr_framebuffer_extend && phys >= k.fb_phys)
        (void)mtrr_framebuffer_extend(k.fb_phys, phys + bytes - k.fb_phys);
    int applied = VMM_CACHE_UC;
    void *v = vmm_ioremap(phys, bytes, uncached ? VMM_CACHE_UC : VMM_CACHE_WC, &applied);
    *wc = v && applied == VMM_CACHE_WC;
    return v;
}

static void io_unremap(void *ctx, void *mapped, uint32_t bytes) { (void)ctx; vmm_iounmap(mapped, bytes); }

static const struct radeon_kms_vram_ops vram_ops = {
    .ctx = NULL, .busy = busy, .claim = claim, .release = release, .ioremap = io_remap, .iounmap = io_unremap,
};

/* ---- the backend's VRAM hooks (kms_owner.h vram_hold/vram_release) ---------- */
/* Round 7: the module's ioremap of its aperture (linuxdrm.h io_map through
 * the radeon platform), inside a layer operation. */
static void *io_map(void *ctx, unsigned int offset, unsigned int bytes, int caching)
{
    (void)ctx;
    bool wc = false;
    return radeon_kms_io_map(&k.hold, &vram_ops, offset, bytes, caching, &wc);
}

static void io_unmap(void *ctx, void *address, unsigned int bytes)
{
    (void)ctx;
    radeon_kms_io_unmap(&k.hold, &vram_ops, address, bytes);
}

static int io_query(void *ctx, const void *address, unsigned int bytes,
                     unsigned long long *physical, int *applied)
{
    (void)ctx;
    return radeon_kms_io_query(&k.hold, address, bytes, physical, applied);
}

static int vram_hold(void *ctx, struct radeon_kms_vram_grant *out)
{
    (void)ctx;
    const struct radeon_kms_vram_in in = {
        .vram = k.vram, .scanout = k.scanout, .cursor = k.cursor, .width = k.width, .height = k.height,
        .pitch = k.pitch, .cpp = k.cpp, .gart_mib = RADEON_KMS_VRAM_GART_MIB};
    /* KMS has an independent heap. Its planner must run after the resident
     * 2D lease is retired, and mode revocation stays pinned through the claim. */
    int e = k.engine ? fbdev_render3d_prepare(k.engine->fb.generation) : -ENODEV;
    if (e) { k.refusals++; k.reason = "presenter_refused"; return e; }
    e = radeon_kms_vram_take(&k.hold, &vram_ops, &in, k.fb_phys);
    fbdev_render3d_prepared();
    const struct radeon_kms_vram_plan *p = &k.hold.plan;
    klog("[3d] radeon-kms vram result=%d reason=%s vram=%u reserved=%u heap=%u-%u back=%u depth=%u rest=%u "
         "statics=%u io_maps=%u io_peak_pages=%u", e, e ? k.hold.reason : "held", k.vram, p->reserved, p->first, p->end,
         p->back, p->depth, p->rest, p->statics, k.hold.io.live, k.hold.io.peak_pages);
    if (e) { k.refusals++; k.reason = k.hold.reason; return e; }
    k.holds++;
    k.reason = "held";
    /* Round 7 (D21/D22 replaced): the module's aperture is the whole VRAM
     * (the DDX's FbMapSize), mapped on demand. */
    *out = (struct radeon_kms_vram_grant){.aperture_window = NULL, .aperture_bytes = k.hold.vram,
                                          .heap_first = p->first, .heap_end = p->end, .io_ctx = NULL,
                                          .io_map = io_map, .io_unmap = io_unmap, .io_query = io_query};
    return 0;
}

static void vram_release(void *ctx)
{
    (void)ctx;
    int e = radeon_kms_vram_give(&k.hold, &vram_ops);
    if (e) klog("[3d] radeon-kms vram release error=%d io_live=%u (claim %s)", e, k.hold.io.live,
                e == -EBUSY ? "kept" : "quarantined");
    k.reason = e ? "release_failed" : "released";
    if (e) k.release_error = e;   /* fx-gpuedges E5: reported by radeon_kms_host_stop */
}

/* ---- D23: the attempt marker of the module's first lifetime per boot -------------
 * display_attempt_session (attempt.c: fx-glacc's ASD record and two-failure
 * rule, fx-savagefam's 3D session) under a bounded background VFS request,
 * on the store radeon2d's attempt_begin bound (driver.c), as
 * s3savage/savage3d_owner.c savage_family_marker does. */
#define RADEON_KMS_MARKER_US 2000000u
static struct vfs *marker_vfs;
void radeon_kms_host_bind_vfs(struct vfs *vfs) { marker_vfs = vfs; }
static uint64_t marker_now(void *ctx)
{
    struct radeon_engine *e = ctx;
    return e && e->io.now ? e->io.now(e->io.ctx) : 0;
}
static void marker_pause(void *ctx) { (void)ctx; task_sleep_ms(1); }
static int marker(void *ctx, bool clear, bool *previous)
{
    (void)ctx;
    if (!k.started || !marker_vfs || !k.engine || !k.engine->io.now) return -ENODEV;
    struct vfs_request request = {.arg = k.engine, .deadline = marker_now(k.engine) + RADEON_KMS_MARKER_US,
                                  .now = marker_now, .pause = marker_pause, .operation = "3d-r300kms-marker",
                                  .site = "native", .background = true};
    struct fs_request_scope scope;
    fs_request_enter(&scope, &request);
    int e = display_attempt_session(marker_vfs, "3d-r300kms", &k.pci, clear, previous);
    fs_request_leave(&scope);
    klog("[3d] radeon-kms attempt %s pci=%04x:%04x previous=%u error=%d", clear ? "end" : "begin", k.pci.vendor,
         k.pci.device, previous && *previous ? 1u : 0u, e);
    return e;
}

static int agp_marker(void *ctx, bool clear, bool *previous)
{
    (void)ctx;
    if (!k.started || !marker_vfs || !k.engine || !k.engine->io.now) return -ENODEV;
    struct vfs_request request = {.arg = k.engine, .deadline = marker_now(k.engine) + RADEON_KMS_MARKER_US,
        .now = marker_now, .pause = marker_pause, .operation = "agp-r300kms-marker", .site = "native", .background = true};
    struct fs_request_scope scope;
    fs_request_enter(&scope, &request);
    int e = display_attempt_marker(marker_vfs, "agp-r300kms", k.pci.vendor, k.pci.device, NULL, clear, previous, NULL);
    fs_request_leave(&scope);
    klog("[agp] r300kms attempt %s previous=%u error=%d", clear ? "end" : "begin", previous && *previous ? 1u : 0u, e);
    return e;
}

extern int sysvc_system_edit(const char *, size_t,
    size_t (*)(void *, const char *, size_t, bool, char *, size_t), void *, char *, size_t) __attribute__((weak));
static size_t agp_off_apply(void *ctx, const char *current, size_t length, bool readable, char *out, size_t size)
{
    (void)ctx;
    struct system_display3d d;
    if (!readable || !system_display3d_parse(current, length, &d))
        d = (struct system_display3d){system_agp_mode(), system_present_overlap_switch(), system_shadow_switch(),
            system_agp_force_1x() ? SYSTEM_AGP_RATE_1X : SYSTEM_AGP_RATE_AUTO,   /* fx-i740 round 5: agp_rate kept */
            system_panel_center_switch() ? SYSTEM_PANEL_CENTER : SYSTEM_PANEL_EXPAND};   /* fx-hlshell: panel kept */
    d.agp = SYSTEM_AGP_OFF;
    return system_display3d_format(&d, "AGP bring-up failed; retry: ciuki-update display3d agp=auto",
                                    true, out, size);
}

static int agp_fallback(void *ctx)
{
    (void)ctx;
    char path[96], text[192];
    if (!sysvc_system_edit || !system_settings_path(path, sizeof(path), "", SYSTEM_DISPLAY3D_FILE)) return -ENODEV;
    struct vfs_request request = {.arg = k.engine, .deadline = marker_now(k.engine) + RADEON_KMS_MARKER_US,
        .now = marker_now, .pause = marker_pause, .operation = "agp-r300kms-fallback", .site = "native", .background = true};
    struct fs_request_scope scope;
    fs_request_enter(&scope, &request);
    int e = sysvc_system_edit(path, 1023, agp_off_apply, NULL, text, sizeof(text));
    fs_request_leave(&scope);
    return e;
}

/* ---- radeon2d's side ------------------------------------------------------------ */
void radeon_kms_host_start(struct radeon_engine *engine, const struct fb_device *fb, const struct pci_func *pci,
                           void *registers, uint32_t register_bytes, uint32_t vram)
{
    if (!kms->configure || !engine || !fb || !pci || !registers) return;
    if (k.hold.held) { k.reason = "vram_still_held"; return; }   /* the previous start's module retained it */
    uint32_t bar0 = pci->bar[0] & ~15u;
    /* The module places VRAM at BAR0 (r300_mc_init radeon_vram_location
     * with base = aper_base) and its window addresses BAR0 from offset 0:
     * the scanout radeon2d serves must start there (CRTC_OFFSET 0). */
    if (fb->phys != bar0 || register_bytes < radeon_register_bytes(engine->group_id) || fb->bpp < 16) {
        k.reason = "layout";
        return;
    }
    k.started = true;
    k.engine = engine;
    k.pci = *pci;
    k.fb_phys = fb->phys;
    k.vram = vram;
    k.scanout = render3d_scanout_bytes(fb);
    k.cursor = engine->cursor ? engine->cursor_offset : 0;
    k.width = fb->width;
    k.height = fb->height;
    k.pitch = fb->pitch;
    k.cpp = fb->bpp / 8u;
    k.reason = "configured";
    const struct radeon_kms_backend_host host = {
        .firmware_restore = radeon_kms_display_restore_scratch,
        .ctx = NULL, .engine = engine, .generation = fb->generation, .vendor = pci->vendor, .device = pci->device,
        .irq = pci->irq_line, .aperture_base = bar0, .register_base = pci->bar[2] & ~15u,
        .register_window = registers, .register_bytes = register_bytes, .config = config, .rom = rom,
        .rom_release = rom_release, .write8 = write8, .services = linuxdrm_kernel_platform(),
        .vram_hold = vram_hold, .vram_release = vram_release, .marker = marker,
        .subsystem_vendor = pci->sub_vendor, .subsystem_device = pci->sub_device,
        .agp_mode = system_agp_mode(), .agp_marker = agp_marker, .agp_fallback = agp_fallback};
    kms->configure(&host);
}

bool radeon_kms_host_attempt_retained(void)
{
    return k.started && kms->attempt_retained && kms->attempt_retained();
}

const struct render3d_backend *radeon_kms_host_backend(void)
{
    if (!k.started || !kms->selected || !kms->backend || !kms->selected()) return 0;
    return kms->backend();
}

int radeon_kms_host_stop(void)
{
    int e = 0;
    if (kms->stop) e = kms->stop();
    if (e) return e == -EBUSY ? -EBUSY : -EIO;
    /* The backend gave the VRAM back with the module; a hold left here
     * belongs to a module that never loaded. */
    if (k.hold.held && !e) vram_release(NULL);
    /* fx-gpuedges E5: a give-back that failed (here, inside the backend's stop or
     * at its last close) is the stop's failure, not a success. It is contained
     * where it happened: a claim still mapped stays held (the next start refuses
     * with vram_still_held), any other failure is quarantined by release() and
     * never reused. radeon2d's stop returns the error before its own releases, as
     * every failed step of runtime_stop does, and fbdev records it (the
     * fx-accellost rule: a CPU-safe accelerator whose stop failed is abandoned
     * for the boot). Reported once. */
    if (k.release_error) {
        k.release_error = 0;
        return -EIO;
    }
    return 0;
}

void radeon_kms_host_forget(void)
{
    if (kms->forget) kms->forget();
    if (k.hold.held) return;
    k.started = false;
    k.engine = 0;
    k.reason = "forgotten";
}

void radeon_kms_host_get_stats(struct radeon_kms_host_stats *out)
{
    *out = (struct radeon_kms_host_stats){.started = k.started, .held = k.hold.held, .reason = k.reason,
        .heap_first = k.hold.plan.first, .heap_end = k.hold.plan.end,
        .io_live = k.hold.io.live, .io_total = k.hold.io.total, .io_wc = k.hold.io.wc, .io_refusals = k.hold.io.refusals,
        .io_peak_pages = k.hold.io.peak_pages, .holds = k.holds, .refusals = k.refusals};
}

/* ---- fx-r300 continuation 19 (design 21.30): the KMS scanout worker's
 * kernel environment. After radeon2d's stop (the display's change begin)
 * nothing of the guest start above is live: the worker claims BAR2 itself,
 * maps it, and gives the provider (provider.h) the function's
 * configuration space and video BIOS shadow (the guest's own helpers), the
 * module's io maps over the aperture lease the worker took (kms_vram.c's
 * on-demand ioremap with that lease as the hold), and the X server's
 * memory, clock and log services. The KMS DDX never maps a BAR, touches a
 * register or a port (radeon_kms.c PreInit_KMS: info->MMIO = NULL): those
 * services refuse. ---- */
static struct radeon_kms_worker worker;
static struct {
    struct pci_func pci;
    int claim;
    gen_t generation;
    void *window;
    uint32_t base, bytes;
    volatile uint8_t *regs;
    struct radeon_kms_vram_hold hold;
    bool registered;
    const char *reason;
} pw = {.claim = -1, .reason = "not_registered"};

static unsigned pw_read(void *ctx, unsigned reg)
{ (void)ctx; return pw.regs && reg <= pw.bytes - 4u ? *(volatile uint32_t *)(pw.regs + reg) : 0xffffffffu; }
static void pw_write(void *ctx, unsigned reg, unsigned value)
{ (void)ctx; if (pw.regs && reg <= pw.bytes - 4u) *(volatile uint32_t *)(pw.regs + reg) = value; }
static unsigned char pw_read8(void *ctx, unsigned reg)
{ (void)ctx; return pw.regs && reg < pw.bytes ? pw.regs[reg] : 0xffu; }
static int pw_write8(void *ctx, unsigned reg, unsigned char value)
{ (void)ctx; if (!pw.regs || reg >= pw.bytes) return -EINVAL; pw.regs[reg] = value; return 0; }
static int pw_config(void *ctx, int write, unsigned where, unsigned bytes, unsigned *value)
{ (void)ctx; return pw.claim >= 0 ? config_pci(&pw.pci, write, where, bytes, value) : -EINVAL; }
static int pw_rom(void *ctx, const unsigned char **data, size_t *bytes)
{ (void)ctx; return pw.claim >= 0 ? rom_shadow(data, bytes) : -EINVAL; }
static void *pw_io_map(void *ctx, unsigned offset, unsigned bytes, int caching)
{ (void)ctx; bool wc = false; return radeon_kms_io_map(&pw.hold, &vram_ops, offset, bytes, caching, &wc); }
static void pw_io_unmap(void *ctx, void *address, unsigned bytes)
{ (void)ctx; radeon_kms_io_unmap(&pw.hold, &vram_ops, address, bytes); }
static int pw_io_query(void *ctx, const void *address, unsigned bytes, unsigned long long *physical, int *applied)
{ (void)ctx; return radeon_kms_io_query(&pw.hold, address, bytes, physical, applied); }
static int pw_valid(void *ctx)
{ (void)ctx; return pw.claim >= 0 && registry_valid(pw.claim, pw.generation) && pw.regs; }
static void pw_quarantine(void *ctx, const char *reason)
{
    (void)ctx;
    pw.reason = reason ? reason : "quarantined";
    if (pw.claim >= 0) (void)registry_quarantine(pw.claim, pw.generation);
    klog("[display] radeon-kms provider lost reason=%s", pw.reason);
}
static bool pw_unmapped(int handle, gen_t generation) { (void)handle; (void)generation; return !pw.regs; }
static void pw_host_release(void *ctx)
{
    (void)ctx;
    if (pw.claim < 0) return;
    if (pw.regs) { vmm_revoke_mmio(pw.window, pw.bytes); pw.regs = 0; }
    if (!registry_quiesce(pw.claim, pw.generation, pw_unmapped)) (void)registry_release(pw.claim, pw.generation);
    pw.claim = -1;
}
static int pw_host(void *ctx, struct radeon_kms_provider_host *out)
{
    (void)ctx;
    if (pw.claim >= 0) return -EBUSY;
    uint32_t regs = RADEON_REGSIZE_R300;
    int h = registry_claim(RES_MMIO, pw.base, pw.base + regs, "radeon-kms", false);
    if (h < 0) return h;
    gen_t g = registry_get((unsigned)h)->generation;
    if (registry_activate(h, g)) { registry_quarantine(h, g); return -EIO; }
    if (!pw.window) pw.window = vmm_reserve_mmio(regs);
    pw.regs = pw.window ? vmm_replace_mmio(pw.window, regs, pw.base, regs) : 0;
    pw.claim = h; pw.generation = g; pw.bytes = regs;
    if (!pw.regs) { pw_host_release(NULL); return -ENOMEM; }
    *out = (struct radeon_kms_provider_host){.ctx = NULL, .services = linuxdrm_kernel_platform(),
        .vendor = pw.pci.vendor, .device = pw.pci.device, .irq = pw.pci.irq_line,
        .subsystem_vendor = pw.pci.sub_vendor, .subsystem_device = pw.pci.sub_device,
        .register_base = pw.base, .register_window = (void *)pw.regs, .register_bytes = regs,
        .read = pw_read, .write = pw_write, .read8 = pw_read8, .write8 = pw_write8, .config = pw_config,
        .rom = pw_rom, .rom_release = rom_release, .io_map = pw_io_map, .io_unmap = pw_io_unmap,
        .io_query = pw_io_query, .valid = pw_valid, .quarantine = pw_quarantine, .params = NULL};
    return 0;
}
static void pw_aperture(void *ctx, const struct fbdev_aperture_lease *lease)
{
    (void)ctx;
    if (!lease) { pw.hold.held = false; return; }
    /* The lease is the module's whole VRAM claim (no kms_vram_take: the
     * provider owns [0, VRAM), provider.h); io maps address it. */
    pw.hold.phys = lease->start; pw.hold.vram = lease->end - lease->start;
    pw.hold.handle = lease->handle; pw.hold.generation = lease->generation; pw.hold.held = true;
}
/* The X server's services (xddx_port.h): memory, clock and log only. */
static int sv_map(void *ctx, enum xddx_map_kind kind, uint64_t physical, uint32_t bytes, void **out)
{ (void)ctx; (void)kind; (void)physical; (void)bytes; if (out) *out = NULL; return -EPERM; }
static void sv_unmap(void *ctx, enum xddx_map_kind kind, void *address, uint32_t bytes)
{ (void)ctx; (void)kind; (void)address; (void)bytes; }
static uint32_t sv_reg_read(void *ctx, uint32_t offset, unsigned width) { (void)ctx; (void)offset; (void)width; return 0; }
static void sv_reg_write(void *ctx, uint32_t offset, unsigned width, uint32_t value)
{ (void)ctx; (void)offset; (void)width; (void)value; }
static uint8_t sv_port_in(void *ctx, uint16_t port) { (void)ctx; (void)port; return 0xff; }
static void sv_port_out(void *ctx, uint16_t port, uint8_t value) { (void)ctx; (void)port; (void)value; }
static void sv_delay(void *ctx, unsigned us) { (void)ctx; uint64_t end = ktime_ticks() + (us + 999u) / 1000u; while (ktime_ticks() < end) task_sleep_ms(1); }
static uint64_t sv_now(void *ctx) { (void)ctx; return ktime_ticks() * 1000u; }
/* fx-gpumerge round 3: RADEON.CKM links this unit, and modules import only
 * CKM_EXPORT names (mm.h: kmalloc is one, kzalloc is not); the build's module
 * import check refused kzalloc. Same zeroed allocation through kmalloc. */
static void *sv_alloc(void *ctx, size_t bytes)
{
    (void)ctx;
    void *p = (kmalloc)(bytes);
    if (p) memset(p, 0, bytes);
    return p;
}
static void sv_free(void *ctx, void *p, size_t bytes) { (void)ctx; (void)bytes; if (p) kfree(p); }
static void sv_log(void *ctx, const char *format, va_list args)
{
    (void)ctx;
    char line[160];
    kvsnprintf(line, sizeof(line), format, args);
    klog("[display] radeon-kms server: %s", line);
}
static const struct xddx_services worker_services = {
    .map = sv_map, .unmap = sv_unmap, .reg_read = sv_reg_read, .reg_write = sv_reg_write,
    .port_in = sv_port_in, .port_out = sv_port_out, .delay_us = sv_delay, .now_us = sv_now,
    .alloc = sv_alloc, .free = sv_free, .log = sv_log,
};
/* Lead decision 1 of Continuation 20: the worker is switched on in the same
 * change that completes production Gallium PRESENT (fx-r300 c21, design
 * 21.34): while its scanout is attached, the 3D backend serves clients on
 * the provider's module through the activated server's DRI2 (pw_present),
 * so R300/R4xx 3D does not fall back to software. */
static bool scanout_admitted(void) { return true; }
/* c21: the server's PRESENT operations to the 3D backend (kms_owner.c). */
static void pw_present(void *ctx, const struct radeon_kms_backend_provider *provider)
{
    (void)ctx;
    kms->provide(provider);
    /* c22 (design 21.35): the same record again with `away` at a kept hand-back. */
    klog("[3d] radeon-kms provider %s", !provider ? "withdrawn" : provider->away ? "away" : "attached");
}

void radeon_kms_host_worker_start(const struct fb_device *fb, const struct pci_func *pci)
{
    struct xddx_layout layout;
    struct xddx_mode mode;
    if (pw.registered || !fb || !pci) return;
    if (!k.started) { pw.reason = "kms_not_selected"; return; }
    if (radeon_kms_worker_layout(fb, &layout, &mode)) { pw.reason = "layout"; return; }
    if (!scanout_admitted()) { pw.reason = "not_admitted"; return; }
    pw.pci = *pci;
    pw.base = pci->bar[2] & ~15u;
    const uint32_t bar0 = pci->bar[0] & ~15u;
    const struct radeon_kms_worker_env env = {.ctx = NULL, .host = pw_host, .aperture = pw_aperture,
        .host_release = pw_host_release, .services = &worker_services,
        .pci = {.vendor = pci->vendor, .device = pci->device, .revision = pci->revision, .primary = true,
                .bus = pci->bus, .dev = pci->dev, .func = pci->fn, .bar0 = bar0, .bar = {bar0, pci->bar[1] & ~3u, pw.base}, .bar_bytes = {k.vram, 256, RADEON_REGSIZE_R300}},
        .aperture_base = bar0, .aperture_bytes = k.vram, .pid = 0, .present = pw_present};
    int e = radeon_kms_worker_register(&worker, &env);
    pw.registered = !e;
    pw.reason = e ? "register_refused" : "registered";
    klog("[display] radeon-kms worker register result=%d", e);
}
int radeon_kms_host_nominate(const struct fb_device *fb, const struct pci_func *pci, uint32_t vram)
{
    if (!fb || !pci || !fb->generation || !fb->present || !kms->configure || !kms->provide ||
        !kms->selected || !kms->backend) return -ENODEV;
    if (k.started || k.hold.held || pw.registered) return -EBUSY;
    uint32_t bar0 = pci->bar[0] & ~15u;
    uint32_t aperture = pci_bar_bytes(pci, 0);
    if (fb->phys != bar0 || !vram || fb->size > vram || vram > UINT32_MAX - bar0 ||
        !aperture || vram > aperture) return -EINVAL;
    /* This is an ownership candidate, not an accelerated native engine.
     * The provider obtains and validates its own PCI/MMIO/BO graph. */
    k.started = true;
    k.engine = NULL;
    k.pci = *pci;
    k.fb_phys = fb->phys;
    k.vram = vram;
    k.reason = "nominated";
    const struct radeon_kms_backend_host host = {.generation = fb->generation,
        .vendor = pci->vendor, .device = pci->device, .services = linuxdrm_kernel_platform()};
    kms->configure(&host);
    radeon_kms_host_worker_start(fb, pci);
    if (pw.registered) return 0;
    radeon_kms_host_forget();
    return -EOPNOTSUPP;
}
/* RADEON.CKM's exit: the display holds the worker's record until here. */
int radeon_kms_host_worker_stop(void)
{
    if (!pw.registered) return 0;
    int e = radeon_kms_worker_unregister(&worker);
    if (!e) pw.registered = false;
    return e;
}
const char *radeon_kms_host_worker_reason(void) { return pw.reason; }
