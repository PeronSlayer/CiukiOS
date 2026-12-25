/* SPDX-License-Identifier: GPL-2.0-only
 * fx-i915: private state of the Linux v6.1.100 i915 module port, shared by
 * the family glue (glue.c: the overlay's services; device.c: the module
 * record, the drm_driver and the seam; probe.c, region.c, verifier.c,
 * selftest.c, excluded.c). Never exported from the module object
 * (build.py: combine_module keeps only i915_port_* global).
 *
 * Round 4: the module is a whole module of the shared Linux DRM layer
 * (src/kernel/drivers/video/linuxdrm, fx-gpuplat): memory, pages, the DRM
 * core (drm_drv.c, drm_file.c, drm_ioctl.c, drm_gem.c, drm_managed.c, ...),
 * dma-fence/dma-resv, the library code, waits, timers, work items, RCU,
 * user copies, the polled interrupt service and the quarantine are the
 * layer's; round 1-3's own copies (port.c services, drm.c, the local
 * rbtree.c/drm_mm.c, the allocation arena) are gone. */
#ifndef CIUKI_I915_PRIVATE_PORT_H
#define CIUKI_I915_PRIVATE_PORT_H
/* The upstream headers select their kernel branch (include/uapi/drm/drm.h
 * 37-55) from __KERNEL__, which the recipe also passes; defined here too so
 * that any tool preprocessing the glue alone sees the same branch. */
#ifndef __KERNEL__
#define __KERNEL__ 1
#endif
/* The i915 headers are system headers of the recipe (-isystem); the
 * layer's vendored DRM headers are not, and one of them
 * (drm/ttm/ttm_resource.h 312, an int counter against the unsigned
 * TTM_MAX_BO_PRIORITY) does not clear the glue's -Wextra: upstream builds
 * it without -Wsign-compare. */
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wsign-compare"
#include "i915_drv.h"
#pragma clang diagnostic pop
#include <drm/drm_client.h>
#include "i915_port.h"

/* The register BAR is 512 KiB on gen2/gen3 (intel-gtt.c maps
 * KB(512) at I810_MMADR_BAR / I915_MMADR_BAR). The cookies that ioremap
 * hands out are never dereferenced: readl/writel give them to the gate. */
#define CIUKI_I915_MMIO_BYTES 0x00080000ul
#define CIUKI_I915_MMIO_COOKIE 0x40000000ul
#define CIUKI_I915_MAPS 4u
enum ciuki_i915_map_kind { CIUKI_MAP_REGS = 1, CIUKI_MAP_GTT = 2, CIUKI_MAP_IFP = 3 };
struct ciuki_i915_map { uintptr_t cookie; u32 bus, bytes; enum ciuki_i915_map_kind kind; };

struct i915_port {
    struct i915_port_io io;
    struct i915_port_config cfg;
    struct linuxdrm_device *ldev;            /* the layer's bound device (linuxdrm_bind) */
    struct pci_dev gpu, bridge;
    struct pci_bus bus0;
    struct pci_driver *pci_driver;           /* registered by i915_pci.c */
    /* The window entries the port found (restored at destroy, as the owner
     * leased them). */
    u32 *saved_pte;
    struct drm_i915_private *i915;
    const struct pci_device_id *id;
    /* probe.c: the GGTT clear of the vm and the ballooned ranges (round
     * 10: up to three, the window and the scanout lease kept apart). */
    void (*clear_range)(struct i915_address_space *, u64, u64);
    struct drm_mm_node balloon[3];
    u16 saved_imr;
    /* Gen3: the chipset flush page upstream found (the firmware's I915_IFPADDR)
     * or was given (pci_bus_alloc_resource: cfg.ifp_bus); 0 until then. */
    u32 ifp_page;
    int probe_error;                         /* the module probe's result (device.c) */
    enum { CIUKI_I915_PROBE_IDLE, CIUKI_I915_PROBE_ENTERED, CIUKI_I915_PROBE_RETURNED } probe_state;
    bool probed_early, probed_mmio, ggtt_probed, ggtt_init, regions, gem_init, gt_init, irq;
    bool rpm_init;                      /* round 8: intel_runtime_pm_init_early ran */
    bool gmch_probed, window_touched, abandoned, registered, devres;
    const char *fault;
    struct i915_port_stats stats;
    /* Round 9 (P4): the initial plane object (the firmware scanout taken
     * over, intel_plane_initial.c), the present client's DRM file (the X
     * server's role), its handles of the front object and of the batch
     * object, and the drm_file the verifier admits the scan-line wait for. */
    struct drm_i915_gem_object *front;
    struct linuxdrm_file *present_file;
    struct drm_file *present_drm_file;
    u32 front_handle, batch_handle;
    /* Round 10 (contract 21.2): the scanout's GGTT entries the owner
     * leases with the stolen range ([lease_first, lease_first +
     * lease_count), the plane's page-rounded rows from scan_gtt; 0 entries:
     * no lease), their leased values (written back at every clear of them
     * and at the GGTT cleanup) and the initial plane object's vma, pinned
     * at its fixed GGTT address (initial_plane_vma's PIN_OFFSET_FIXED). */
    u32 lease_first, lease_count;
    u32 *saved_lease;
    struct i915_vma *front_vma;
    /* Round 11 (port plan P4a; contract section 22): the display the owner
     * lent (cfg.display). The stages of upstream's probe that ran (each
     * undone in reverse by the teardown), the upstream interrupt handler
     * intel_irq_install registered (the polled service's wrapper calls it:
     * display.c), the owner's ROM image (io.rom) the VBT search reads
     * through the MMIO accessors, and the backlight class devices. */
    bool display_early, display_noirq, display_irq, display_nogem, display_init, display_registered;
    bool irq_routed;
    bool render_wedged;
    irq_handler_t upstream_irq;
    void *upstream_irq_arg;
    const u8 *rom;
    u32 rom_bytes;
    /* Round 11 (contract 22.2 P4.1a): with the display, the present client
     * is an internal DRM client (drm_client_init: a file on
     * dev->filelist_internal, no open count, never the master), released
     * by its unregister callback at drm_dev_unregister. */
    struct drm_client_dev present_client;
    bool present_internal;
    /* The pipe and visible lines of the scanout the running present copies
     * into (contract 22.2 P4.10a): what the verifier admits the present
     * client's scan-line wait for (ciuki_i915_present_scanout). */
    u32 present_pipe, present_lines;
    /* fx-intelops round 4: the owner's X server (xf86-video-intel 2.21.15
     * UXA, intel2d/i915_uxa.inc): its primary file, recorded by
     * i915_port_scanout while it is the DRM master and its front is
     * published, and the pipes (bit per pipe) whose active CRTC scans that
     * front out with their visible lines: what the verifier admits the
     * server's scan-line wait for (I830DRI2CopyRegion, intel_dri.c
     * 427-545). Forgotten by i915_port_server_clear (LeaveVT, CloseScreen). */
    struct drm_file *server_drm_file;
    u32 server_pipes, server_lines[2];
    /* Round 11 (contract 22.2 P4.7a): the display is handed to the
     * firmware (between i915_port_display_suspend and _resume); the VGA
     * plane state the firmware had before the module's first
     * intel_vga_disable (VGACNTRL, sequencer SR01); the CRTCs that were
     * active when the hand-over began. */
    bool display_suspended, vga_saved;
    u32 fw_vgacntrl, suspended_crtcs;
    u8 fw_sr01;
    /* The early half of the return ran (display.c resume_fn: a return
     * that stopped at the GTT enable is called again). firmware_turn: from
     * the end of `begin` to the GTT enable of `end`, when the module itself
     * runs nothing on the device (the polled interrupt service included;
     * display_suspended lasts until `end` has committed the saved state). */
    bool resume_early, firmware_turn;
    /* Round 11 (port plan P4b): the console framebuffer upstream's fbdev
     * emulation registered (fbdev.c register_framebuffer). */
    struct fb_info *console;
    struct i915_port_mode_result mode_result;
    void *retired_console;
    /* The last Display Properties selection committed (fbdev.c; 0: the
     * outputs' own preferred modes, the bind's configuration). */
    struct mode_args { u32 width, height, refresh, bpp, millihz; } console_mode;
};
/* The one port (one display owner and one bound layer device per boot). */
extern struct i915_port *ciuki_i915_current;
void ciuki_i915_log(const char *fmt, ...) __printf(1, 2);
/* ioremap tokens (glue.c): module lifetime, as intel-gtt.c's own state.
 * The gen3 chipset flush page intel-gtt configured (0: none yet). */
void __iomem *ciuki_i915_map(u32 bus, u32 bytes, enum ciuki_i915_map_kind);
u32 ciuki_i915_module_ifp_page(void);
/* The module's page runs (glue.c): every run the module allocated, for
 * pfn_to_page; the count of pages it holds. */
u32 ciuki_i915_pages_held(void);
u32 ciuki_i915_runs_held(void);
/* The aperture's io_mapping (glue.c): GTT entries of the window back to
 * the module's pages, or (round 10) a range of stolen pages through the
 * owner's write-combined view of the aperture, kept until io_mapping_unmap
 * (the views still live at teardown are released there). */
void __iomem *ciuki_i915_aperture_map(struct io_mapping *, unsigned long offset, unsigned long size, bool atomic);
void ciuki_i915_aperture_release_all(struct i915_port *);
/* Round 10: whether a GTT entry index lies in the scanout lease. */
static inline bool ciuki_i915_in_lease(const struct i915_port *p, u32 index)
{
    return p->lease_count && index >= p->lease_first && index - p->lease_first < p->lease_count;
}
/* probe.c: the upstream probe sequence (i915_driver_probe's GEM/GT subset)
 * and its teardown, run by the module's probe/remove glue (device.c). */
int ciuki_i915_probe(struct i915_port *, struct device *parent);
void ciuki_i915_teardown(struct i915_port *);
bool ciuki_i915_engine_stopped(struct i915_port *);
/* The polled interrupt service (probe.c): the breadcrumb signalling of the
 * render engine, the layer's polled handler (request_irq on line 0). */
irqreturn_t ciuki_i915_irq_handler(int irq, void *arg);
/* device.c: the i915 struct drm_driver (i915_driver.c 1835-1925). */
extern const struct drm_driver ciuki_i915_drm_driver;
/* verifier.c (decision D5): the CiukiOS gen2/gen3 batch verifier around the
 * engine's emit_bb_start. */
int ciuki_i915_verifier_install(struct intel_engine_cs *);
void ciuki_i915_verifier_fini(struct intel_engine_cs *);
/* present.c (round 9, port plan P4): stolen memory from the lease, the
 * initial plane object (the firmware scanout taken over in the probe), the
 * present client (a DRM file of the module) and whether a drm_file is it. */
void ciuki_i915_stolen_resource(const struct i915_port_config *);
void ciuki_i915_takeover(struct i915_port *);
void ciuki_i915_takeover_release(struct i915_port *);
int ciuki_i915_present_open(struct i915_port *);
void ciuki_i915_present_close(struct i915_port *);
bool ciuki_i915_present_client(const struct drm_file *);
/* fx-intelops round 4: whether a drm_file is the owner's X server's
 * (server_drm_file) and still the current DRM master. */
bool ciuki_i915_server_client(struct drm_file *);
/* The pipe and visible lines the present client's scan-line wait may name:
 * the firmware plane's on the window lease (cfg.scan_*), the committed
 * scanout's of the running present with the display (round 11). */
static inline void ciuki_i915_present_scanout(const struct i915_port *p, u32 *pipe, u32 *lines)
{
    *pipe = p->cfg.display ? p->present_pipe : p->cfg.scan_pipe;
    *lines = p->cfg.display ? p->present_lines : p->cfg.scan_height;
}
/* display.c (round 11, port plan P4a): whether the owner lent the display;
 * the display halves of the probe and of the teardown in upstream's order
 * (i915_driver.c i915_driver_probe 873-970, i915_driver_remove 972-1001);
 * a ROM address answered from the owner's image (the MMIO read gate asks
 * for addresses no register cookie names); the interrupt registration that
 * keeps the breadcrumb signalling behind upstream's handler. */
static inline bool ciuki_i915_has_display(const struct i915_port *p) { return p->cfg.display != 0; }
void ciuki_i915_display_early(struct i915_port *);
int ciuki_i915_display_early_late(struct i915_port *);
void ciuki_i915_mark_works(struct i915_port *);
/* fbdev.c: the console's part of a hotplug event (the panel's scaled mode
 * put back after the fbdev emulation probed again). */
int ciuki_i915_console_hotplug(struct i915_port *);
int ciuki_i915_display_noirq(struct i915_port *);
int ciuki_i915_display_irq(struct i915_port *);
int ciuki_i915_display_nogem(struct i915_port *);
int ciuki_i915_display_init(struct i915_port *);
/* fx-intelops final round: intel_opregion_setup at i915_driver_hw_probe's
 * place, and the teardown's last resort for an OpRegion still mapped. */
void ciuki_i915_display_opregion(struct i915_port *);
void ciuki_i915_display_opregion_fini(struct i915_port *);
void ciuki_i915_display_register(struct i915_port *);
void ciuki_i915_display_unregister(struct i915_port *);
void ciuki_i915_display_remove(struct i915_port *);
void ciuki_i915_display_remove_noirq(struct i915_port *);
void ciuki_i915_display_remove_nogem(struct i915_port *);
void ciuki_i915_display_late_release(struct i915_port *);
/* display.c: whether the display is handed to the firmware now; the
 * request gate of the hand-over (true: refuse the request, counted). */
static inline bool ciuki_i915_display_suspended(const struct i915_port *p) { return p->display_suspended; }
bool ciuki_i915_handover_refuses(struct i915_port *);
bool ciuki_i915_rom_read(const volatile void __iomem *address, unsigned bytes, u32 *value);
int ciuki_i915_request_irq(unsigned int irq, irq_handler_t handler, unsigned long flags, const char *name, void *dev);
/* Upstream entry points of units compiled unchanged that have no header
 * declaration the glue can include. */
int i915_pci_register_driver(void);
void i915_pci_unregister_driver(void);
#endif
