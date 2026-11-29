/* SPDX-License-Identifier: GPL-2.0-only
 * fx-svga: seam of the Linux stable v6.1.100 vmwgfx port.
 * Design and every adaptation: docs/design/f7-family-vmware-svga3d.md,
 * section "fx-svga" (round 4: S15); third_party/linux-vmwgfx-6.1.100/PATCHES.md.
 *
 * Round 4: vmwgfx is a whole module of the shared Linux DRM layer
 * (src/kernel/drivers/video/linuxdrm, fx-gpuplat; docs/design/
 * gpu-platform-complete.md sections 4 and 12). Its upstream units are
 * compiled against the layer's service header (include/ciuki_linuxdrm.h)
 * plus the family overlay of this directory (include/: the PCI function of
 * the SVGA II device, its I/O-port BAR, dma_pool, the hashtable and
 * scatterlist page iterators the layer does not provide yet), and linked
 * by scripts/linuxdrm_combine.py combine_module against the layer
 * (build.py). TTM, the DRM core, GEM, fences, pages/DMA, IRQ (interrupt or
 * polled), the entry frames and the quarantine are the layer's; the port's
 * own copies are gone.
 *
 * Lifecycle. vmw_port_preflight reads the device without writing anything
 * and refuses before any side effect when the upstream module itself would
 * refuse to load (vmw_detect_version, the pitchlock check of
 * vmw_driver_load) or when the device has no SVGA3D (stock QEMU); it needs
 * only the I/O ports (no layer). vmw_port_create needs the layer
 * initialised with the kernel's platform (linuxdrm_init) and no other
 * module bound; it binds the module (linuxdrm_bind with the owner's BARs,
 * line and budget): the module_init of vmwgfx_drv.c registers
 * vmw_pci_driver and the module's probe glue calls its probe (vmw_probe)
 * once with the owner's pci_dev view, as the Linux PCI core would;
 * vmw_probe allocates the drm_device, runs vmw_driver_load (TTM device,
 * VRAM/GMR/MOB managers, IRQ, fences, devcaps, command buffers, otables,
 * the dummy query BO) and registers the device. The owner's scanout at
 * VRAM offset 0 is then reserved as a pinned TTM buffer object, as the
 * Linux legacy display unit pins its framebuffer. The display owner must
 * have stopped its own FIFO user (the DDX lend, vmwaresvga/ddx.c) before
 * create; vmw_port_destroy runs the module's remove (vmw_remove:
 * drm_dev_unregister, vmw_driver_unload) through linuxdrm_unbind and
 * restores ENABLE, CONFIG_DONE and TRACES as the module found them.
 *
 * Clients are files of the layer: linuxdrm_open/close/ioctl on
 * vmw_port_device(port) (the kernel: linuxdrm_ciuki_driver, the adapter of
 * V/drm/drm.h). vmw_port_present and vmw_port_map take such a file.
 *
 * Lost device (design S14.5 as the layer runs it, S15): an upstream BUG()
 * or an untimed wait that reaches the layer's bound (10 s,
 * LINUXDRM_UNBOUNDED_WAIT_MS) quarantines the device: the request that
 * found it answers the layer's code (-EIO for a BUG, -ETIMEDOUT for the
 * hung wait), every later entry -EIO, and everything allocated stays
 * retained (gpu-platform-complete.md section 6). No restart code reaches a
 * caller: the layer delivers no signals. */
#ifndef CIUKI_VMW_PORT_H
#define CIUKI_VMW_PORT_H
#ifndef CIUKI_LINUXDRM_LINUX_H   /* the module side has the Linux types */
#include <stdint.h>
#include <stdbool.h>
#endif
#include <stddef.h>

#include "../../linuxdrm/linuxdrm.h"

/* The family services the shared layer does not provide: the SVGA I/O BAR
 * (absolute port numbers, inside [io_base, io_base + 16)), read by
 * vmw_read/vmw_write (vmwgfx_drv.h: SVGA_INDEX_PORT/SVGA_VALUE_PORT through
 * inl/outl), and PCI bus mastering of the function (pci_set_master; NULL:
 * the owner already enabled it). Memory, DMA, clock, log, interrupts and
 * client-mapping revocation are the layer's platform (linuxdrm_init). */
struct vmw_port_io {
    void *ctx;
    uint32_t (*port_read)(void *, uint32_t port);
    void (*port_write)(void *, uint32_t port, uint32_t value);
    void (*bus_master)(void *);
};

/* The adapter as the owner found and claimed it (15ad:0405, BAR layout of
 * vmw_setup_pci_resources for VMWGFX_PCI_ID_SVGA2). fifo is the owner's
 * mapping of BAR2 (fifo_bytes long). scanout_in_vram: the owner's
 * framebuffer lives in VRAM at offset 0 (the firmware/VBE mode), so the
 * port calls the vmw_svga_enable equivalent after vmw_device_init, as the
 * Linux legacy display unit / fbdev console does. */
struct vmw_port_config {
    uint16_t pci_device, subsystem_vendor, subsystem_device;
    uint32_t io_base;
    uint64_t vram_base, vram_bytes;
    uint64_t fifo_base;
    uint32_t fifo_bytes;
    volatile uint32_t *fifo;
    uint32_t irq;
    uint32_t ram_budget;
    bool scanout_in_vram;   /* ram_budget: linuxdrm_owner.ram_budget (TT and DMA pages) */
    /* round 2: the owner's CPU mapping of BAR1 (vram_bytes long; TTM maps
     * VRAM buffer objects through it, ioremap of the VRAM range) and the
     * bytes at VRAM offset 0 its scanout occupies (reserved as a pinned
     * TTM buffer object; 0 when scanout_in_vram is false). */
    volatile void *vram;
    uint32_t scanout_bytes;
    /* round 4: the function's PCI address and revision (struct
     * linuxdrm_owner; Linux's pci_dev). */
    uint8_t bus, slot, function, revision;
};

/* What the device offers, read without any device write (preflight), and
 * the first upstream refusal that applies (NULL: the module would load). */
struct vmw_port_caps {
    uint32_t svga_id, capabilities, capabilities2, fifo_caps, mem_regs, fifo_min;
    uint32_t hwversion;
    uint32_t fifo_mem_size;  /* SVGA_REG_MEM_SIZE (read only when everything else qualifies) */
    bool pitchlock, extended_fifo, svga3d, gbobjects, command_buffers, irqmask;
    const char *refusal;     /* "pci_resources", "svga_id", "no_pitchlock", "no_svga3d", "fifo_mapping" */
};

struct vmw_port_stats {
    uint32_t capabilities, capabilities2, fifo_caps, fifo_min, fifo_max;
    uint32_t irq_mask;
    uint32_t cmdbuf_contexts;
    bool cmdbuf, cmdbuf_pool, has_fences, irq_installed, supports_3d, lost;
    uint32_t last_seqno, marker_seqno;
    /* round 2 */
    bool has_gmr, has_mob, scanout_reserved;
    uint32_t sm_type, display_unit, max_gmr_ids, max_gmr_pages, max_mob_pages;
    uint64_t vram_bytes;
    /* round 3 */
    uint32_t presents;
    /* round 4: the family glue's own counters (the layer's are
     * linuxdrm_get_stats): calls into units later rounds port (pending.c),
     * the lockup bound of SVGA_REG_BUSY reads. (The dma_pool block count
     * went with the pools into the layer, fx-gpuplat round 5: upstream
     * mm/dmapool.c keeps no count.) */
    uint32_t pending_calls, busy_lockups;
};

struct vmw_port;
int vmw_port_preflight(const struct vmw_port_io *, const struct vmw_port_config *, struct vmw_port_caps *);
/* 0, or the upstream load error (-ENOSYS no pitchlock / unsupported ID,
 * -ENOMEM, -ENXIO unusable FIFO, ...), the layer's (-ENODEV not
 * initialised, -EBUSY another module bound, -EOPNOTSUPP a service the
 * platform lacks) or -EIO (a BUG during the probe: the device stays
 * quarantined and retained by the layer). A failure after the device was
 * touched restores what vmw_device_fini restores. */
int vmw_port_create(const struct vmw_port_io *, const struct vmw_port_config *, struct vmw_port **);
/* linuxdrm_unbind: -EBUSY while a file is open; -EIO for a quarantined
 * device (everything retained, the port record stays valid for stats). */
int vmw_port_destroy(struct vmw_port *);
/* The bound layer device: linuxdrm_open/linuxdrm_ciuki_register take it. */
struct linuxdrm_device *vmw_port_device(const struct vmw_port *);
/* Polled progress (linuxdrm_poll): nonzero once quarantined. */
int vmw_port_poll(struct vmw_port *);
/* Transport: copy bytes of SVGA commands into space reserved with the
 * original vmw_cmd_ctx_reserve and commit them (vmw_cmd_commit, or
 * vmw_cmd_commit_flush when flush), ctx_id as upstream
 * (SVGA3D_INVALID_ID = the device context of the FIFO/command buffers). */
int vmw_port_submit(struct vmw_port *, const void *cmds, uint32_t bytes, uint32_t ctx_id, bool flush);
/* The original vmw_cmd_send_fence; then vmw_port_wait waits for it with
 * vmw_fallback_wait semantics through the fence manager (timeout in ms). */
int vmw_port_fence(struct vmw_port *, uint32_t *seqno);
int vmw_port_wait(struct vmw_port *, uint32_t seqno, unsigned timeout_ms);
bool vmw_port_seqno_passed(struct vmw_port *, uint32_t seqno);
/* vmw_cmd_flush, then vmw_fallback_wait(fifo_idle) as vmw_device_fini's
 * callers use it: everything submitted has completed. */
int vmw_port_idle(struct vmw_port *, unsigned timeout_ms);
/* The original vmw_devcap_get (legacy FIFO caps block or SVGA_REG_DEV_CAP). */
uint32_t vmw_port_devcap(struct vmw_port *, uint32_t index);
/* The original vmw_devcaps_size/vmw_devcaps_copy, the bytes the
 * DRM_VMW_GET_3D_CAP ioctl returns (legacy hosts: the FIFO 3D caps block;
 * guest-backed hosts: the devcap array, or its compatibility record when
 * !gb_aware). size receives the byte count; dst may be NULL. */
int vmw_port_devcaps(struct vmw_port *, bool gb_aware, void *dst, uint32_t bytes, uint32_t *size);
bool vmw_port_supports_3d(struct vmw_port *);

/* ---- client mappings -----------------------------------------------------
 * The client mapping of a buffer object (fx-gpuplat D2; the steps of
 * vmw_bo_vm_lookup and ttm_bo_vm_fault_reserved for the whole object,
 * without Linux page tables): offset is the map_handle the module returned
 * (drm_vma_node_offset_addr: the object's first page), the file must hold
 * a handle of the object (drm_vma_node_is_allowed, else -EACCES), pending
 * moves are waited for, a system/TT/GMR/MOB object is populated and its
 * pages' bus addresses are returned (at most max_pages; *pages receives the
 * object's page count). A VRAM-resident object returns its own aperture
 * range with *iomem set (decision S11.7: the client maps the BO's BAR1
 * range, revoked on every move). The mapping stays valid until the
 * layer's unmap revokes it (TTM move/eviction or release:
 * ttm_bo_unmap_virtual -> linuxdrm_platform.unmap). */
int vmw_port_map(struct linuxdrm_file *, linuxdrm_u64 offset, linuxdrm_u64 *bus, uint32_t max_pages,
                 uint32_t *pages, bool *iomem);
/* ---- presentation (round 3; decision S11.2, fx-gpuplat 4.8) ----------------
 * The module side of CG_DRM_IOCTL_PRESENT: show width x height pixels of a
 * linear colour buffer object of the file (the client's record: GEM handle,
 * byte offset of the first pixel, pitch, bytes per pixel, as struct
 * cg_drm_present) at (dst_x, dst_y) of screen 0, the mode the display owner
 * set. The destination is the owner's (the client's lease or drawable),
 * never the client's. The device copies the pixels (SVGA_CMD_DEFINE_GMRFB +
 * SVGA_CMD_BLIT_GMRFB_TO_SCREEN, the upstream screen-object path); the call
 * returns after the device has read them. -EOPNOTSUPP on a host without
 * screen objects (the client keeps its CPU path), -EINVAL for a pixel size
 * other than the mode's or a rectangle outside the screen or the object,
 * -ESRCH for a handle the file does not hold, -EIO on a lost device. */
struct vmw_port_present {
    uint32_t handle, offset, pitch, width, height, cpp;
    int32_t dst_x, dst_y;
};
int vmw_port_present(struct linuxdrm_file *, const struct vmw_port_present *);
/* fx-gpuhist round 24 (lead decision 4): a window's present. Round 25 (lead
 * decision 2): the object is `frame`, which the caller holds
 * (linuxdrm_bo_hold: the adapter's window frame), never plane->handle (NULL:
 * -EINVAL); `plane` gives its geometry as for vmw_port_present (offset of
 * pixel (0,0), pitch, width x height of the client's plane, cpp; handle,
 * dst_x/dst_y unused); each rect
 * copies width x height pixels from (src_x, src_y) of that plane to (dst_x,
 * dst_y) of screen 0, inside both: one DEFINE_GMRFB and one
 * BLIT_GMRFB_TO_SCREEN per rect (srcOrigin = the rect's source), fenced
 * once and waited for, as vmw_kms_sou_do_bo_dirty sends a framebuffer's
 * clips. 1..VMW_PORT_PRESENT_RECTS rects; the errors of vmw_port_present. */
#define VMW_PORT_PRESENT_RECTS 32u
struct vmw_port_rect { uint32_t src_x, src_y; int32_t dst_x, dst_y; uint32_t width, height; };
struct drm_gem_object;
int vmw_port_present_rects(struct linuxdrm_file *, struct drm_gem_object *frame, const struct vmw_port_present *plane,
                           const struct vmw_port_rect *rects, unsigned count);
/* fx-gpuhist round 26 (lead decision 2): the CPU access of a frame the owner converts instead of blitting
 * (device.c vmw_port_frame_prep: the rows of `plane` inside the object `frame`, or plane->handle when NULL, then the
 * wait for the object's GPU work as vmw_user_bo_synccpu_grab; 0 or -errno) and the device told of the CPU's writes to
 * screen 0 (vmw_port_update: one SVGA_CMD_UPDATE per rect's destination, fenced and waited for). */
int vmw_port_frame_prep(struct linuxdrm_file *, struct drm_gem_object *frame, const struct vmw_port_present *plane);
int vmw_port_update(struct vmw_port *, const struct vmw_port_rect *rects, unsigned count);
void vmw_port_get_stats(const struct vmw_port *, struct vmw_port_stats *);
#ifdef CIUKI_VMW_HOST_TEST
int vmw_port_test_bug(struct vmw_port *);
#endif
#endif
