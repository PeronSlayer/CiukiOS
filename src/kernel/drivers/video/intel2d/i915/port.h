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
/* Upstream entry points of units compiled unchanged that have no header
 * declaration the glue can include. */
int i915_pci_register_driver(void);
void i915_pci_unregister_driver(void);
#endif
