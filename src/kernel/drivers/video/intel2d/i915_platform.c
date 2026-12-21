/* SPDX-License-Identifier: GPL-2.0-only
 * fx-i915 (port plan P3; round 4 on the shared Linux DRM layer): platform
 * glue of the Linux v6.1.100 i915 module (intel2d/i915) on the intel2d owner,
 * gen2 (830M, 845G, 852GM/855GM, 865G) and, round 5, gen3 (915G, E7221,
 * 915GM, 945G, 945GM, 945GME). docs/design/f7-family-intel-gen2-gen3.md
 * sections 14, 15 and 16.
 *
 * - Services (i915_port_io): the owner's register, GTT and configuration
 *   leases (driver.c, i915_platform.h), WBINVD and CLFLUSH; on gen3 also
 *   the GTTADR lease, the chipset flush page the owner leases (the
 *   firmware's or the bus page it enabled, driver.c ifp_bus_page) and the
 *   admitted configuration writes. Memory, pages, the clock, waits and the
 *   log are the layer's kernel platform (linuxdrm/kernel.c: zeroed, pinned
 *   PMM runs charged to MM_DMA).
 * - RAM budget (owner decision 2026-11-25 14:35, replacing the round-4
 *   quarter-of-RAM bound): the chip's whole GTT aperture as Linux sizes it
 *   (gt/intel_ggtt.c i915_ggtt_probe_hw: the GGTT is the aperture on
 *   gen2/gen3, intel-gtt.c intel_gtt_mappable_entries and
 *   intel_gtt_total_entries): linuxdrm_owner.ram_budget = cfg.ram_pages.
 * - The module is bound at the render3d reserve of the first client
 *   (drm.c calls it before the client's open; as vmwgfx and radeon KMS):
 *   inside one presenter 3D section the owner hands the engine over
 *   (intel_engine_handover: idle proof, ring stopped, registers and GTT
 *   restored; the window is the part of the aperture Linux's GEM would
 *   manage less what the firmware and this owner keep), and
 *   i915_port_create binds the module on that lease. The adapter
 *   (linuxdrm_ciuki_driver) then serves the clients: OPEN opens a layer
 *   file, CONTROL_REF runs the Linux i915 ioctls through drm_ioctl, CLOSE
 *   releases the file. The unreserve after the last close proves the GT
 *   idle and unbinds (i915_port_destroy), and the owner takes the engine
 *   back through its activation path (fbdev_accel_probe: ring start and the
 *   2D self-check under the presenter). A lost or quarantined module keeps
 *   the owner stopped and everything the layer allocated retained.
 * - PRESENT (CIUKI_DRM_IOCTL_PRESENT, the X server's DRI2SwapBuffers): the
 *   client's colour object is read through the GTT with its fence register
 *   (round 8: i915_port_present_gtt, after the object's rendering; the
 *   owner's write-combined view of the window, driver.c
 *   intel2d_i915_aperture_map) straight into the leased scanout at (0,0),
 *   inside the presenter section; the sink accepts only the scanout's
 *   visible rows.
 * - Client mappings (round 8): the kernel's map hooks
 *   (linuxdrm_kernel_owner_hooks, as the vmwgfx owner): a client's mmap of
 *   an object's GTT mmap offset (libdrm drm_intel_gem_bo_map_gtt) runs the
 *   module's GTT fault handler and maps the aperture frames of the window,
 *   write-combined; a fence steal or an eviction revokes them and the next
 *   access faults again (gem/i915_gem_mman.c, i915_vma_revoke_mmap).
 *   Round 7's private GTT_COPY request is gone (no new ABI).
 * - Admission (fx-gpugates): the ordinary desktop queues an idle worker;
 *   the first OPEN can run bring-up if it arrives first. The generation
 *   pin protects hand-over, two GEM batches, their fence/readback and
 *   take-back. QUERY never starts work. Colour comparisons are diagnostic;
 *   command, guard, wait and restoration failures still refuse the path.
 *   The hardware-check page observes the same admission, without being
 *   a prerequisite. The DIB fallback follows actual unsupported operations
 *   and faults (RSKT wrkc24_3.htm 208, 214).
 * Kernel log records: "[3d] i915 begin|end|probe|declined|load|unload". */
#include <ciuki/kernel.h>
#include <ciuki/mm.h>
#include <ciuki/fbdev.h>
#include <ciuki/display_driver.h>
#include <ciuki/display.h>
#include <ciuki/display_kms.h>
#include <ciuki/biosvm.h>
#include <ciuki/hangdiag.h>
#include "../attempt_session.h"
#include <ciuki/task.h>
#include "intel2d.h"
#include "i915_platform.h"
#include "i915/i915_port.h"
#include "../render3d.h"
#include "../drm/drm.h"
#include "../linuxdrm/adapter.h"
#include "../linuxdrm/kernel.h"
#include "../linuxdrm/native_ddx.h"
#include "../linuxdrm/native_vm_kernel.h"
#include "../xddx/include/xddx_services.h"
const struct render3d_backend *render3d_intel_i915_backend(void);

/* sdk/mesa/drivers/i915/wire.h CM_I915_DRIVER_ID: the classic Mesa 7.11.2
 * i915 driver the client loads for gen2 and (round 6) the E7221
 * (ciuki_drm_info.driver); the other gen3 chips:
 * sdk/gallium/ciuki_gallium.h CG_FAMILY_I915, the Mesa 21.3.9 Gallium i915
 * driver (sdk/gallium/drm_wire.c cm_drivers[]). */
#define INTEL_I915_DRIVER_ID 15u
#define INTEL_I915_GALLIUM_FAMILY 14u

static struct {
    struct intel2d_i915_view view;
    struct intel_handover handed;
    struct render3d_service *service;
    struct linuxdrm_ciuki_owner owner;
    struct i915_port *port;
    uint32_t generation, qualified_generation, attempted_generation;
    int probe_error;
    bool probing;
    bool loaded, lost, probed, qualified, registered;
    bool persistent, stopping, retiring, firmware, bind_attempted;
    /* fx-intelops round 10 (review r3 finding 1): kms_abandon's layer call
     * runs the quarantine even when fbdev's change refuses the console
     * guard; abandon_unguarded records that no guard was taken. */
    bool abandoning, abandon_unguarded;
    int console_error;
    const struct pci_func *pci;
    uint16_t firmware_mode, mode_id;
    uint32_t refresh;
    const void *rom;
    uint32_t rom_bytes;
    uint32_t loads, load_failures, unloads, presents, present_failures, layouts;
    /* fx-i915 round 10 (contract 21.2): the scanout's GTT entries leased to
     * the module with the stolen range (from 0: the plane's page-rounded
     * rows), the first one's value; the rest follow it page by page
     * (driver.c scanout_valid's contiguous stolen scanout). */
    uint32_t lease_pages, lease_pte0;
    uint32_t window_presents;   /* fx-gpuhist round 24 */
    struct linuxdrm_native ddx;
    char ddx_busid[24];
    uint32_t ddx_generation;
} platform;

static struct task *probe_task;
static uint32_t queued_generation;
static bool probe_finished;

static bool valid(void *ctx)
{
    (void)ctx;
    return platform.loaded && !platform.lost && platform.view.engine && !platform.view.engine->quarantined &&
        intel2d_i915_live();
}
static uint32_t mmio_read(void *ctx, uint32_t offset, unsigned bytes)
{
    (void)ctx;
    if (!valid(NULL) || !intel2d_i915_mmio_ok(offset, bytes, false)) return UINT32_MAX;
    return intel2d_i915_mmio_read(offset, bytes);
}
static void mmio_write(void *ctx, uint32_t offset, uint32_t value, unsigned bytes)
{
    (void)ctx;
    if (!valid(NULL) || !intel2d_i915_mmio_ok(offset, bytes, true)) { platform.lost = true; return; }
    intel2d_i915_mmio_write(offset, value, bytes);
}
static int pci_read(void *ctx, unsigned function, unsigned where, uint32_t *value, unsigned bytes)
{
    (void)ctx;
    return intel2d_i915_config_read(function, where, value, bytes);
}
static uint32_t pte_read(void *ctx, unsigned index)
{
    (void)ctx;
    return valid(NULL) ? intel2d_i915_pte_read(index) : 0;
}
/* Round 10: the value the owner leased an entry of the scanout lease with. */
static bool lease_value(unsigned index, uint32_t pte)
{
    return index < platform.lease_pages && pte == platform.lease_pte0 + index * PAGE_SIZE;
}
static void pte_write(void *ctx, unsigned index, uint32_t pte)
{
    (void)ctx;
    /* The module confines its writes to the window and (round 10) the
     * scanout lease with its leased values (glue.c GTT gate); this is the
     * owner's own bound. */
    bool window = platform.persistent || (index >= platform.handed.window_first &&
        index - platform.handed.window_first < platform.handed.window_pages);
    if (!valid(NULL) || (!window && !lease_value(index, pte))) { platform.lost = true; return; }
    intel2d_i915_pte_write(index, pte);
}
/* Round 10: every entry of the scanout lease holds its leased value. */
static bool lease_intact(void)
{
    for (uint32_t i = 0; i < platform.lease_pages; i++)
        if (!lease_value(i, intel2d_i915_pte_read(i))) return false;
    return true;
}
static void do_wbinvd(void *ctx) { (void)ctx; intel2d_i915_wbinvd(); }
static void do_clflush(void *ctx, void *address, unsigned long bytes) { (void)ctx; intel2d_i915_clflush(address, bytes); }
/* Gen3 (round 5): the leased flush page and the configuration writes the
 * owner admits (driver.c intel2d_i915_ifp_write / _config_write); a write
 * outside them loses the lease. */
static void ifp_write(void *ctx, uint32_t offset, uint32_t value)
{
    (void)ctx;
    if (!valid(NULL) || !platform.view.gen3) { platform.lost = true; return; }
    intel2d_i915_ifp_write(offset, value);
}
static int pci_write(void *ctx, unsigned function, unsigned where, uint32_t value, unsigned bytes)
{
    (void)ctx;
    if (!valid(NULL) || (!platform.view.gen3 && !platform.persistent)) return -EPERM;
    return intel2d_i915_config_write(function, where, value, bytes);
}
/* Round 8: the present's view of the window (i915_port_present_gtt): the
 * owner maps it write-combined for the read (driver.c
 * intel2d_i915_aperture_map); nothing outside the leased window. */
static const void *aperture_map(void *ctx, uint32_t offset, uint32_t bytes)
{
    (void)ctx;
    uint64_t first = (uint64_t)platform.handed.window_first * PAGE_SIZE;
    uint64_t end = first + (uint64_t)platform.handed.window_pages * PAGE_SIZE;
    if (!valid(NULL) || !bytes || offset < first || (uint64_t)offset + bytes > end) return NULL;
    return intel2d_i915_aperture_map(offset, bytes);
}
static void aperture_unmap(void *ctx, const void *view, uint32_t bytes)
{
    (void)ctx;
    intel2d_i915_aperture_unmap(view, bytes);
}
/* Gen2 has no chipset flush page (i915_port.h: NULL refuses that path);
 * gen3 has it. fx-intelops final round: gen2's configuration writes go to
 * the owner as gen3's do, where only the persistent display lease admits
 * any (pci_write above; driver.c intel2d_i915_config_write: the 830M's
 * clock-gate bit, I830_GMCH_ENABLED, LBPC), so the display's LBPC write
 * (combination-mode backlight) and the GTT re-enable after a firmware
 * session reach the device. */
static const struct i915_port_io io_gen2 = {.mmio_read = mmio_read, .mmio_write = mmio_write, .pci_read = pci_read,
    .pte_read = pte_read, .pte_write = pte_write, .wbinvd = do_wbinvd, .clflush = do_clflush, .valid = valid,
    .ifp_write = NULL, .pci_write = pci_write, .aperture_map = aperture_map, .aperture_unmap = aperture_unmap};
static const struct i915_port_io io_gen3 = {.mmio_read = mmio_read, .mmio_write = mmio_write, .pci_read = pci_read,
    .pte_read = pte_read, .pte_write = pte_write, .wbinvd = do_wbinvd, .clflush = do_clflush, .valid = valid,
    .ifp_write = ifp_write, .pci_write = pci_write, .aperture_map = aperture_map, .aperture_unmap = aperture_unmap};

/* Owner decision 2026-11-25 14:35 (replaces the round-4 bound of a quarter
 * of physical RAM): the 3D memory is the chip's whole GTT aperture as Linux
 * sizes it, in pages (gen2 64 or 128 MiB from I830_GMCH_CTRL, gen3 the
 * GMADR length, 128 or 256 MiB: intel-gtt.c intel_gtt_mappable_entries). */
static uint32_t i915_ram_budget(uint32_t aperture_bytes)
{
    return aperture_bytes / PAGE_SIZE;
}

/* Round 10 (contract 21.1; round 9 lent the scanout's pages only): the
 * whole stolen range the owner decoded (driver.c stolen_valid, the
 * early-quirks.c rule), as Linux's i915 uses it: the initial plane object,
 * the ring and the scratch (i915_adjust_stolen keeps the GTT out when it
 * lies inside). The owner itself holds nothing in stolen memory but the
 * scanout (its ring, status page and DMA pages are a PMM run). */
static uint32_t i915_stolen_lent(const struct intel2d_i915_view *v)
{
    return v->stolen_bus && (uint64_t)v->stolen_bus + v->stolen_bytes <= 0x100000000ull ? v->stolen_bytes : 0;
}
/* Round 10 (contract 21.2): the scanout's entries leased to the module
 * (the plane at GGTT 0, driver.c scanout_valid), when they still map the
 * contiguous stolen pages the owner admitted at its start; 0: no lease (no
 * takeover: PRESENT reads through the GTT). */
static uint32_t i915_scan_lease(const struct intel2d_i915_view *v)
{
    uint64_t bytes = (uint64_t)v->fb.pitch * v->fb.height;
    uint32_t pages = (uint32_t)((bytes + PAGE_SIZE - 1) / PAGE_SIZE);
    if (!bytes || !v->stolen_bus || bytes > v->stolen_bytes || pages >= intel2d_i915_pte_count()) return 0;
    uint32_t pte0 = intel2d_i915_pte_read(0);
    platform.lease_pte0 = pte0;
    platform.lease_pages = pages;
    if (!(pte0 & 1u) || (pte0 & 0xffeu) || !lease_intact()) { platform.lease_pages = 0; return 0; }
    return pages;
}

/* ---- the owner: hand-over and take-back ------------------------------------ */
static int begin(struct i915_port_config *cfg)
{
    if (platform.loaded || platform.lost) return -EBUSY;
    int e = intel2d_i915_view(&platform.view);
    if (e) return e;
    e = intel2d_i915_handover(&platform.handed);
    if (e) {
        klog("[3d] i915 begin pci=8086:%04x result=%d", platform.view.device, e);
        return e;
    }
    platform.loaded = true;
    bool leased = i915_scan_lease(&platform.view) != 0;
    /* Gen3: the GTTADR BAR and the flush page the owner leases (the module
     * finds I915_IFPADDR enabled with it; cfg.ifp_bus names the same page
     * should it ever take intel-gtt.c's allocation branch). */
    *cfg = (struct i915_port_config){.pci_device = platform.view.device, .bridge_device = platform.view.bridge_device,
        .subsystem_vendor = platform.view.subsystem_vendor, .subsystem_device = platform.view.subsystem_device,
        .revision = platform.view.revision, .mmio_bus = platform.view.mmio_bus,
        .aperture_bus = platform.view.aperture_bus, .aperture_bytes = platform.view.aperture_bytes,
        .gtt_bus = platform.view.gtt_bus,
        .gtt_first = platform.handed.window_first, .gtt_count = platform.handed.window_pages,
        .ram_pages = i915_ram_budget(platform.view.aperture_bytes),
        .hws_pga = platform.handed.hws, .hwstam = platform.handed.hwstam, .ifp_bus = platform.view.ifp_bus,
        /* Round 9 (port plan P4; contract 20.2): the module takes the
         * firmware scanout over as the initial plane object (the plane
         * driver.c's scanout_valid admitted: plane A, linear, base 0).
         * Round 10 (contract 21): the whole stolen range, and the scanout's
         * entries leased so the object keeps its fixed GGTT address. */
        .stolen_bus = platform.view.stolen_bus,
        .stolen_bytes = i915_stolen_lent(&platform.view),
        .scan_gtt = 0, .scan_pitch = leased ? platform.view.fb.pitch : 0, .scan_width = platform.view.fb.width,
        .scan_height = platform.view.fb.height, .scan_cpp = platform.view.fb.bpp / 8u,
        .scan_pipe = platform.view.plane_pipe};
    klog("[3d] i915 begin pci=8086:%04x gen=%u result=0 window_first=%u window_pages=%u ram_pages=%u "
         "ram_total_pages=%u ifp=%x stolen_pages=%u lease_pages=%u", platform.view.device,
         platform.view.gen3 ? 3u : 2u, cfg->gtt_first, cfg->gtt_count, cfg->ram_pages, pmm_total_usable(),
         cfg->ifp_bus, cfg->stolen_bytes / PAGE_SIZE, platform.lease_pages);
    return 0;
}
static int end(int lost)
{
    if (!platform.loaded) return 0;
    int e = lost || platform.lost ? -EIO : 0;
    /* Round 10: the module put the scanout lease back as leased. */
    if (!e && !lease_intact()) { e = -EBUSY; intel2d_i915_quarantine("i915_lease_not_restored"); }
    /* fx-intelops round 2 addendum: inside the owner's stop (which holds
     * the presenter the take-back would take) the engine comes back
     * stopped. */
    else if (!e) e = platform.stopping ? intel2d_i915_release() : intel2d_i915_takeback();
    else intel2d_i915_quarantine("i915_port_lost");   /* the layer keeps the module's pages retained */
    platform.lease_pages = 0;
    klog("[3d] i915 end result=%d lost=%d", e, lost || platform.lost);
    if (e) platform.lost = true;
    platform.loaded = false;
    return e;
}
/* As nv2d's mesalock: the hand-over, the bind, the unbind and the present
 * run inside one presenter 3D section; end's take-back takes the
 * presenter itself, after the section. */
static int section_enter(void)
{
    if (platform.lost) return -EACCES;
    return fbdev_render3d_enter(platform.generation);
}
static void section_leave(void) { fbdev_render3d_leave(); }

static void lose(const char *why)
{
    if (!platform.lost) klog("[3d] i915 lost reason=%s", why);
    platform.lost = true;
    platform.qualified = false;
    if (platform.service && !platform.service->quarantined) render3d_device_lost(platform.service);
}

/* The engine handed over and the module bound (reserve, probe). A
 * destroy that cannot prove the engine idle keeps the module bound and
 * the owner stopped (lost). */
static int module_load(void)
{
    int e = linuxdrm_kernel_init();
    if (e) return e;
    e = section_enter();
    if (e) return e;
    struct i915_port_config cfg;
    e = begin(&cfg);
    int lost = 0;
    if (!e) {
        e = i915_port_create(platform.view.gen3 ? &io_gen3 : &io_gen2, &cfg, &platform.port);
        if (e == -EIO && platform.port) lost = 1;           /* an unwound probe: quarantined, retained */
        if (e) platform.port = NULL;
    }
    section_leave();
    if (e) {
        platform.load_failures++;
        if (platform.loaded && (end(lost) || lost)) lose("load_failed");
        klog("[3d] i915 load result=%d", e);
        return e;
    }
    platform.loads++;
    return 0;
}
static int module_unload(void)
{
    if (!platform.port) return 0;
    /* fx-intelops round 2 addendum: under the owner's stop the caller's
     * presenter section is this one (nouveau61_platform.c module_down). */
    int e = platform.stopping ? 0 : section_enter();
    if (e) return e;                                        /* refused: the module stays bound, untouched */
    int d = i915_port_destroy(platform.port);
    if (d == -ENODEV) (void)i915_port_abandon(platform.port);
    if (!platform.stopping) section_leave();
    if (d == -EBUSY) {
        klog("[3d] i915 unload refused: not proven idle");
        return -EBUSY;
    }
    platform.port = NULL;
    platform.unloads++;
    int r = end(d != 0);
    if (d || r) { lose(d ? "unload_lost" : "takeback_failed"); return d ? d : r; }
    return 0;
}

/* ---- the adapter's owner hooks --------------------------------------------- */
/* The client's ciuki_drm_info for QUERY/OPEN: the DRI2 buffers are GEM
 * objects of the client (the SDK creates them with these pitches). */
static int layout(void *ctx, const struct render3d_service *s, const struct ciuki_w32_render3d_args *a,
                  struct ciuki_drm_info *i)
{
    (void)ctx;
    const struct fb_device *fb = &platform.view.fb;
    if (!platform.qualified || platform.lost || s->generation != platform.generation) return -ENODEV;
    /* Gen3's Gallium client allocates its own buffers and may run without
     * depth (as the other Gallium families: vmwgfx_owner.c). Round 6: the
     * E7221's client is the classic Mesa 7.11.2 i915 driver (its i915
     * context; i915/device.c classic_client), which takes the DRI2 buffers
     * of the gen2 layout. */
    bool gen3 = platform.view.gen3 && platform.view.device != 0x258a;
    /* fx-intelops round 5: the Gallium client renders no 16-bit depth
     * buffer. Mesa 21.3.9's i915 screen lists only Z24X8 and Z24S8 as depth
     * formats (src/gallium/drivers/i915/i915_screen.c i915_is_format_supported,
     * depth_supported: "XXX why not? PIPE_FORMAT_Z16_UNORM"), and both
     * upstream frontends offer only the depths the screen supports: the DRI
     * frontend's visuals (src/gallium/frontends/dri/dri_screen.c
     * dri_fill_in_modes, 196-218: depth 16 only with pf_z16) and the WGL
     * frontend's pixel formats (src/gallium/frontends/wgl/stw_pixelformat.c
     * add_color_format_variants, 277-296). The QUERY answers which formats
     * the family's GL renders (gdi32 pixelformat.c accelerated_formats), so
     * a D16 format is not the Gallium family's: before this, every D16
     * format was reported accelerated and its context failed to create
     * (sdk/gallium/frontend.c visual_of). The classic client (gen2, the
     * E7221) renders Z16 (Mesa 7.11.2 intel_screen.c intelCreateBuffer,
     * 447-451: MESA_FORMAT_Z16). */
    if ((a->format != 16 && a->format != 32) || (a->levels != 24 && !(gen3 ? !a->levels : a->levels == 16)) ||
        !a->width || !a->height || a->width > 2048 || a->height > 2048) return -EOPNOTSUPP;
    if (!fb->mapped || fb->bpp != a->format || fb->width < a->width || fb->height < a->height) return -EOPNOTSUPP;
    uint32_t cpp = a->format / 8u, zcpp = a->levels == 16 ? 2u : 4u;
    /* fx-intelops round 5: the Gallium family's reply is the buffer-object
     * layout of every Gallium owner (vmwgfx_owner.c, nouveau61_platform.c,
     * radeon2d/kms_owner.c): the client creates its own objects, so no
     * plane pitch and no aperture image (sdk/mesa/device.c bo_device_open
     * refuses a reply that names one; the classic layout's aperture_pitch
     * made every gen3 OPEN through opengl32 fail). The classic client
     * (gen2, the E7221) takes the DRI2 buffers' pitches and its aperture. */
    *i = gen3 ? (struct ciuki_drm_info){.version = CIUKI_DRM_VERSION, .driver = INTEL_I915_GALLIUM_FAMILY,
                    .chipset = platform.view.device, .generation = s->generation, .width = a->width,
                    .height = a->height, .color_bits = a->format, .depth_bits = a->levels}
              : (struct ciuki_drm_info){.version = CIUKI_DRM_VERSION, .driver = INTEL_I915_DRIVER_ID,
                    .chipset = platform.view.device, .generation = s->generation, .width = a->width,
                    .height = a->height, .color_bits = a->format, .depth_bits = a->levels,
                    .color_pitch = (a->width * cpp + 63u) & ~63u, .depth_pitch = (a->width * zcpp + 63u) & ~63u,
                    .aperture_pitch = a->width * 4u};
    platform.layouts++;
    return 0;
}

/* PRESENT: the module writes the object's rows straight into the leased
 * scanout; this "user" accepts only addresses inside its visible rows. */
struct scan_sink { const struct fb_device *fb; };
static int sink_read(void *ctx, void *dst, linuxdrm_u64 address, uint32_t bytes)
{
    (void)ctx; (void)dst; (void)address; (void)bytes;
    return -EFAULT;
}
static int sink_write(void *ctx, linuxdrm_u64 address, const void *src, uint32_t bytes)
{
    const struct scan_sink *k = ctx;
    uintptr_t first = (uintptr_t)k->fb->mapped, end = first + (uintptr_t)k->fb->pitch * k->fb->height;
    if (address < first || address > end || bytes > end - (uintptr_t)address) return -EFAULT;
    memcpy((void *)(uintptr_t)address, src, bytes);
    return 0;
}
/* fx-intelops round 4: the provider's X server (i915_uxa.inc). */
static bool uxa_master(void);
static bool uxa_waiting(void);
static int uxa_present_frame(struct linuxdrm_file *, uint32_t handle, struct drm_gem_object *held,
                             const struct ciuki_drm_present *, const uint32_t (*rect)[6], unsigned count);
static int present_bo(void *ctx, struct linuxdrm_file *file, const struct ciuki_drm_present *r,
                      const struct ciuki_drm_info *lease)
{
    (void)ctx;
    const struct fb_device *fb = &platform.view.fb;
    if (!platform.port || platform.lost) return -ENODEV;
    if (uxa_waiting()) return -EAGAIN;
    if (uxa_master()) {
        /* The master presents its clients (DRI2): the server's copy. */
        if (!r->width || !r->height || r->width > lease->width || r->height > lease->height) return -EINVAL;
        int e = uxa_present_frame(file, r->handle, NULL, r, NULL, 0);
        if (!e) platform.presents++;
        else platform.present_failures++;
        return e;
    }
    if (!r->width || !r->height || r->width > lease->width || r->height > lease->height || r->width > fb->width ||
        r->height > fb->height || r->cpp * 8u != fb->bpp || (uint64_t)r->width * r->cpp > r->pitch) return -EINVAL;
    struct scan_sink sink = {fb};
    const struct linuxdrm_user user = {&sink, sink_read, sink_write};
    int e = section_enter();
    if (e) return e;                                        /* a refused section touched nothing */
    /* Round 9 (port plan P4): the X server's copy, by the blitter into the
     * initial plane object the module took over (i915_port_present_blt:
     * I830DRI2CopyRegion's scan-line wait and intel_uxa_copy's
     * XY_SRC_COPY_BLT, the tiled colour buffer through its fence). Round
     * 8's path when the module holds no initial plane object: the rows
     * through the GTT with the object's fence register
     * (i915_port_present_gtt). Mesa 21.3.9's Gallium i915 tiles window
     * colour buffers X (i9x5_display_target_layout,
     * i915_resource_texture.c 226-253), Mesa 7.11.2 every renderbuffer
     * below gen 4 (intel_fbo.c 162-172). */
    e = i915_port_present_blt(file, r->handle, r->offset, r->pitch, r->width, r->height, r->cpp);
    if (e == -ENODEV)
        e = i915_port_present_gtt(file, r->handle, r->offset, r->pitch, r->width * r->cpp, r->height,
                                  (linuxdrm_u64)(uintptr_t)fb->mapped, fb->pitch, &user);
    section_leave();
    if (!e) platform.presents++;
    else {
        platform.present_failures++;
        if (e == -EIO) lose("present_lost");
    }
    return e;
}

/* fx-gpuhist round 26 (lead decision 2), no conversion hook here (adapter.h present_window_convert): the gen3 Gallium
 * client renders R5G6B5 at 16 bpp and this owner's 2D engine admits a 16 bpp mode only as R5G6B5 (engine.c
 * intel_mode_valid: red 5 at 11, green 6, blue 5), so a 16 bpp desktop of this owner never has the other layout and
 * drm_frame_conversion is DRM_CONVERT_NONE for every frame it presents; were it ever not, the adapter refuses the
 * window present (-EOPNOTSUPP) instead of letting the blitter put an unconverted frame on the screen. The test
 * (tests/host/gallium_i915_port_kernel.c platform_open) asserts both facts. */
/* fx-gpuhist round 24 (lead decision 4): PRESENT_WINDOW of a window
 * drawable's client (adapter.h present_window_bo; round 25: from the object
 * the adapter holds, `frame`, never the record's handle): present_bo's X server
 * copy, through the window's clip: I830DRI2CopyRegion's scan-line wait over
 * the region's extents, then one XY_SRC_COPY_BLT per box into the initial
 * plane object (i915_port_present_blt_rects, as UXA runs CopyArea through a
 * clip list); without that object round 8's GTT read per box into the
 * scanout. The screen the kernel names must be this owner's scanout. No box:
 * nothing of this owner is in flight (every copy is awaited). */
static int present_window_bo(void *ctx, struct linuxdrm_file *file, struct drm_gem_object *frame,
                             const struct ciuki_drm_present *r, const struct ciuki_drm_info *lease,
                             const struct fb_device *screen, const uint32_t (*rect)[6], unsigned count)
{
    (void)ctx;
    if (!frame) return -EINVAL;
    const struct fb_device *fb = &platform.view.fb;
    if (!platform.port || platform.lost) return -ENODEV;
    if (uxa_waiting()) return -EAGAIN;
    if (!screen || screen->width != fb->width || screen->height != fb->height || screen->bpp != fb->bpp ||
        screen->generation != fb->generation || r->cpp * 8u != fb->bpp) return -EACCES;
    if (!r->width || !r->height || r->width > lease->width || r->height > lease->height || count > I915_PORT_PRESENT_RECTS ||
        (uint64_t)r->width * r->cpp > r->pitch) return -EINVAL;
    for (unsigned i = 0; i < count; i++)
        if (rect[i][0] + (uint64_t)rect[i][4] > r->width || rect[i][1] + (uint64_t)rect[i][5] > r->height ||
            rect[i][2] + (uint64_t)rect[i][4] > fb->width || rect[i][3] + (uint64_t)rect[i][5] > fb->height)
            return -EINVAL;
    if (!count) return 0;
    if (uxa_master()) {
        int e = uxa_present_frame(file, 0, frame, r, rect, count);
        if (!e) platform.window_presents++;
        else platform.present_failures++;
        return e;
    }
    struct scan_sink sink = {fb};
    const struct linuxdrm_user user = {&sink, sink_read, sink_write};
    int e = section_enter();
    if (e) return e;                                        /* a refused section touched nothing */
    e = i915_port_present_blt_rects(file, frame, r->offset, r->pitch, r->width, r->height, r->cpp, rect, count);
    if (e == -ENODEV) {
        e = 0;
        for (unsigned i = 0; !e && i < count; i++)
            e = i915_port_present_gtt_object(file, frame,
                                      r->offset + (uint64_t)rect[i][1] * r->pitch + (uint64_t)rect[i][0] * r->cpp,
                                      r->pitch, rect[i][4] * r->cpp, rect[i][5],
                                      (linuxdrm_u64)(uintptr_t)(fb->mapped + (size_t)rect[i][3] * fb->pitch +
                                                                (size_t)rect[i][2] * r->cpp),
                                      fb->pitch, &user);
    }
    section_leave();
    if (!e) platform.window_presents++;
    else {
        platform.present_failures++;
        if (e == -EIO) lose("present_lost");
    }
    return e;
}

/* ---- DRM-only backend ------------------------------------------------------ */
static bool qualified(void *device, uint32_t generation)
{
    (void)device;
    return platform.qualified && !platform.lost && platform.qualified_generation == generation;
}
static void quarantine(void *device)
{
    (void)device;
    platform.qualified = false;
}
static int no_layout(void *dev, struct render3d_resource *r) { (void)dev; (void)r; return -EOPNOTSUPP; }
static int no_validate(void *dev, const struct render3d_request *q, struct render3d_resource *const r[R3D_REFS])
{ (void)dev; (void)q; (void)r; return -EOPNOTSUPP; }
static int unavailable(void *dev) { (void)dev; return -EOPNOTSUPP; }
static void leave(void *dev) { (void)dev; }
static int no_execute(void *dev, const struct render3d_request *q, struct render3d_resource *const r[R3D_REFS])
{ (void)dev; (void)q; (void)r; return -EOPNOTSUPP; }
static void caps(void *dev, struct ciuki_r3d_caps *out) { (void)dev; *out = (struct ciuki_r3d_caps){0}; }
/* OPEN may run before the desktop's idle worker. QUERY never starts work. */
static int prepare(uint32_t generation)
{
    if (qualified(NULL, generation)) return 0;
    return intel_i915_probe(generation);
}
static bool admission_pending(uint32_t generation)
{
    return generation && !platform.lost && !qualified(NULL, generation) &&
        platform.attempted_generation != generation && !fbdev_render3d_mode_refused(generation);
}
static int attach(struct render3d_service *s, const struct render3d_host *host, uint32_t generation)
{
    if (!platform.qualified || platform.lost || platform.qualified_generation != generation) {
        klog("[3d] i915 declined reason=%s", platform.lost ? "lost" : platform.probed ? "probe_failed" :
             "functional_bringup_pending");
        return -ENODEV;
    }
    if (platform.service) return -EBUSY;
    platform.generation = generation;
    /* No VRAM heap: GEM objects live in the layer's pages, bound in the window. */
    render3d_init(s, host, generation, render3d_intel_i915_backend(), &platform, (struct render3d_extent){0, 0});
    platform.owner = (struct linuxdrm_ciuki_owner){.service = s, .device = NULL, .ctx = &platform, .layout = layout,
                                                   .present_bo = present_bo,
                                                   .present_window_bo = present_window_bo};   /* fx-gpuhist round 24 */
    /* Round 8: the client mappings of the GTT mmap path (the kernel's
     * device areas over core/vmm.c and proc/uaddr.c, lead decision D2). */
    linuxdrm_kernel_owner_hooks(&platform.owner);
    int e = linuxdrm_ciuki_register(&platform.owner);
    if (e) { s->backend = NULL; s->admission = false; return e; }
    platform.registered = true;
    platform.service = s;
    return 0;
}
static void detach(struct render3d_service *s, void *dev)
{
    (void)dev;
    if (platform.service != s || (platform.port && !platform.persistent)) return;
    if (platform.registered) linuxdrm_ciuki_unregister(&platform.owner);
    platform.registered = false;
    platform.service = NULL;
}
/* drm.c: before the first client's open, and after its close. */
static bool uxa_render_refused(void);
static int reserve(void *dev)
{
    (void)dev;
    if (!platform.qualified || platform.lost) return -ENODEV;
    if (uxa_render_refused()) return uxa_waiting() ? -EAGAIN : -EIO;
    if (platform.port) {
        if (!platform.persistent) return -EBUSY;
        platform.owner.device=i915_port_device(platform.port);
        return 0;
    }
    int e = module_load();
    if (!e) platform.owner.device = i915_port_device(platform.port);
    return e;
}
static void unreserve(void *dev)
{
    (void)dev;
    platform.owner.device = NULL;
    if (platform.persistent) return;
    if (module_unload() == -EBUSY && platform.port) platform.owner.device = i915_port_device(platform.port);
}
/* fx-intelops round 2 addendum (the lead, 2026-12-19 17:20): the 2D
 * owner's stop (driver.c runtime_stop: a mode change, a recovery, the
 * power or shutdown stop, all under the presenter) while the module holds
 * the engine for a render client and no KMS provider runs, in the
 * sequence of the Linux 6.1.100 nouveau port's owner stop
 * (nv2d/nouveau61_platform.c nv2d_nv61_owner_stop): new DRM work excluded,
 * a request at work refuses (-EBUSY: the caller retries, as for any busy
 * owner), the client's CLOSE under `stopping` (drm.c's unreserve unloads
 * the module inside the caller's presenter section and the engine comes
 * back stopped, intel2d_i915_release), then the admission closes
 * (render3d_close: the next OPEN attaches and reserves again). A close or
 * unload that loses the port keeps it retained for the boot
 * (render3d_close_retained; the owner stays quarantined). */
static int owner_stop_refused(int e)
{
    klog("[3d] i915 owner stop refused error=%d", e);
    return e;
}
int intel_i915_owner_stop(void)
{
    if (platform.persistent) return -EBUSY;                 /* the KMS provider: intel_i915_shutdown */
    if (__atomic_load_n(&platform.probing, __ATOMIC_ACQUIRE)) return owner_stop_refused(-EBUSY);
    struct render3d_service *s = platform.service;
    bool client = false;
    if (s && platform.lost) {
        if (!s->quarantined) render3d_device_lost(s);
        if (!render3d_close_retained(s, -EIO)) return owner_stop_refused(-EBUSY);
        s->admission = false;
    } else if (s) {
        if (!render3d_drm_exclude(s)) return owner_stop_refused(-EBUSY);   /* an OPEN, a CLOSE or a teardown at work */
        int e = __atomic_load_n(&s->drm_users, __ATOMIC_SEQ_CST) ? -EBUSY : 0;   /* a request at work */
        if (!e) {
            client = platform.port != NULL;
            platform.stopping = true;
            e = drm_close_excluded(s);   /* the client's CLOSE (unreserve: the module's unload); 0 without one */
            platform.stopping = false;
        }
        render3d_drm_unexclude(s);
        if (e && !render3d_close_retained(s, e)) return owner_stop_refused(e);
        if (e) {
            s->admission = false;        /* the close lost the port: retained for the boot */
        } else {
            int c = render3d_close(s);   /* the admission closes, the backend detaches */
            if (c && !render3d_close_retained(s, c)) return owner_stop_refused(c);
            if (c) s->admission = false;
        }
    }
    int e = 0;
    if (platform.port) {                 /* no client closed it (or its close kept it): unload here */
        platform.stopping = true;
        e = module_unload();
        platform.stopping = false;
        if (e == -EBUSY) return owner_stop_refused(e);
    }
    klog("[3d] i915 owner stop client=%d result=%d lost=%d", client, e, platform.lost);
    return platform.lost ? -EIO : 0;
}

static const struct render3d_backend backend = {
    .drm = &linuxdrm_ciuki_driver, .features = 0, .qualified = qualified, .layout = no_layout,
    .validate = no_validate, .enter = unavailable, .leave = leave, .execute = no_execute, .idle = unavailable,
    .quarantine = quarantine, .attach = attach, .detach = detach, .query_caps = caps,
    .prepare = prepare, .admission_pending = admission_pending, .reserve = reserve, .unreserve = unreserve,
};
const struct render3d_backend *render3d_intel_i915_backend(void) { return &backend; }

int intel_i915_stats(struct i915_port_stats *out)
{
    if (!platform.port || !out) return -ENODEV;
    i915_port_stats(platform.port, out);
    return 0;
}

#include "i915_kms.inc"
#include "i915_uxa.inc"

/* ---- functional bring-up (desktop, first OPEN and self-test) ----------------------------------- */
int intel_i915_probe(uint32_t generation)
{
    if (!generation || platform.lost) return -ENODEV;
    if (qualified(NULL, generation)) return 0;
    if (platform.attempted_generation == generation)
        return platform.probe_error ? platform.probe_error : -ENODEV;
    if (__atomic_exchange_n(&platform.probing, true, __ATOMIC_ACQ_REL)) return -EBUSY;
    /* Another caller may have settled admission before we took the claim. */
    if (platform.lost || qualified(NULL, generation) || platform.attempted_generation == generation) {
        int settled = platform.lost ? -ENODEV : qualified(NULL, generation) ? 0 :
            platform.probe_error ? platform.probe_error : -ENODEV;
        __atomic_store_n(&platform.probing, false, __ATOMIC_RELEASE);
        return settled;
    }
    int e;
    bool prepared = false;
    if (platform.persistent && platform.port) {
        e = w32_render3d_locked(kms_probe_locked, NULL);
        goto settled;
    }
    if (platform.port || platform.service) {
        __atomic_store_n(&platform.probing, false, __ATOMIC_RELEASE);
        return -EBUSY;   /* a client holds the module */
    }
    e = fbdev_render3d_prepare(generation);
    if (e) {
        __atomic_store_n(&platform.probing, false, __ATOMIC_RELEASE);
        return e; /* a busy or stale presenter touched nothing; retry later */
    }
    prepared = true;
    platform.generation = generation;
    e = module_load();
    if (!e) {
        e = i915_port_selftest(platform.port, 0, 0x00c0ffeeu);
        struct i915_port_stats st;
        i915_port_stats(platform.port, &st);
        klog("[3d] i915 probe platform=%s ver=%u window=%u ram=%u pages_peak=%u batches=%u refused=%u layer_bugs=%u "
             "selftest=%d", st.platform ? st.platform : "-", st.graphics_ver, st.window_pages, st.ram_pages,
             st.pages_peak, st.verified_batches, st.refused_batches, st.layer_bugs, e);
        int d = module_unload();
        if (!e) e = d;
        if (d && platform.port) lose("probe_stop_unproved");
    }
settled:
    platform.probed = true;
    platform.qualified = !e && !platform.lost;
    platform.qualified_generation = generation;
    /* Transient ownership contention is not a failed functional attempt. */
    if (e != -EBUSY && e != -EINTR && e != -EACCES) {
        platform.attempted_generation = generation;
        platform.probe_error = e;
    }
    klog("[3d] i915 probe generation=%u result=%d qualified=%d lost=%d", generation, e,
         platform.qualified, platform.lost);
    if (prepared) fbdev_render3d_prepared();
    __atomic_store_n(&platform.probing, false, __ATOMIC_RELEASE);
    return e;
}

static void probe_worker(void *arg)
{
    uint32_t generation = (uint32_t)(uintptr_t)arg;
    (void)intel_i915_probe(generation);
    __atomic_store_n(&probe_finished, true, __ATOMIC_RELEASE);
}
static int view_release_locked(void *arg) { (void)arg; uxa_view_release(); return 0; }
/* Called after a frame, outside the presenter. Never programs hardware here. */
void intel_i915_desktop_presented(uint32_t generation)
{
    /* fx-intelops round 10 (review r3 finding 7): a frame of a new fbdev
     * view; the stopped X server's front view, kept mapped while fbdev
     * still showed it, is released when fbdev no longer maps it. */
    if (uxa.view && !uxa.server) (void)w32_render3d_try_locked(view_release_locked, NULL);
    if (probe_task && __atomic_load_n(&probe_finished, __ATOMIC_ACQUIRE) && probe_task->state == T_ZOMBIE) {
        task_reap(probe_task);
        probe_task = NULL;
    }
    if (probe_task || !admission_pending(generation)) return;
    queued_generation = generation;
    probe_finished = false;
    probe_task = task_create_kernel("i915-probe", probe_worker, (void *)(uintptr_t)generation, P_IDLE);
    if (!probe_task) {
        klog("[3d] i915 probe deferred generation=%u reason=worker_memory", generation);
        return; /* the first OPEN can still run the functional bring-up */
    }
    klog("[3d] i915 probe queued generation=%u after=desktop_frame", queued_generation);
    task_start(probe_task);
}
/* fx-intelops round 11 (review r4 finding 3): the unbind's last check
 * (display_driver.unbind_ready, fbdev.c display_ops_stop), after the ladder
 * ran the stop and replaced fbdev's view and the module's tasks were joined.
 * No desktop frame follows an unbind, so what intel_i915_desktop_presented
 * would release is released here, or the unbind refuses (-EBUSY: the binding
 * stays quarantined and the module loaded): the stopped X server's front
 * view (its vmm_ioremap range would be lost with the module's data), and the
 * functional probe worker, which runs module code until it finishes and is
 * a zombie for its reaper afterwards. */
int intel_i915_unbind_ready(void)
{
    if (probe_task) {
        if (!__atomic_load_n(&probe_finished, __ATOMIC_ACQUIRE) || probe_task->state != T_ZOMBIE) return -EBUSY;
        task_reap(probe_task);
        probe_task = NULL;
    }
    if (uxa.view) (void)w32_render3d_try_locked(view_release_locked, NULL);
    return uxa.view ? -EBUSY : 0;
}
