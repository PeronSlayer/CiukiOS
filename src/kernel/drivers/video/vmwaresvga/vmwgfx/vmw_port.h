/* SPDX-License-Identifier: GPL-2.0-only
 * fx-svga: seam of the Linux stable v6.1.100 vmwgfx port. The whole port
 * (vmwgfx_drv.c and every vmwgfx unit except the KMS display units and the
 * hypervisor backdoor, the TTM core, drm_gem.c, drm_vma_manager.c,
 * drm_gem_ttm_helper.c, drm_mm.c, dma-fence/-array/-chain.c, dma-resv.c,
 * lib/rbtree.c, all unmodified, plus the CiukiOS glue) is linked into one
 * object that exports only vmw_port_* (build.py).
 * Design and every adaptation: docs/design/f7-family-vmware-svga3d.md,
 * section "fx-svga"; third_party/linux-vmwgfx-6.1.100/PATCHES.md.
 *
 * Lifecycle (round 2). vmw_port_preflight reads the device without writing
 * anything and refuses before any side effect when the upstream module
 * itself would refuse to load (vmw_detect_version, the pitchlock check of
 * vmw_driver_load) or when the device has no SVGA3D (stock QEMU).
 * vmw_port_create runs the module's own registration and probe: the
 * module_init of vmwgfx_drv.c registers vmw_pci_driver, and the port calls
 * its probe (vmw_probe) once with the owner's pci_dev view, exactly as the
 * Linux PCI core would; vmw_probe allocates the drm_device, runs
 * vmw_driver_load (TTM device, VRAM/GMR/MOB managers, IRQ, fences, devcaps,
 * command buffers, otables, the dummy query BO) and registers the device.
 * The owner's scanout at VRAM offset 0 is then reserved as a pinned TTM
 * buffer object, as the Linux legacy display unit pins its framebuffer.
 * The display owner must have stopped its own FIFO user
 * (vmwaresvga/engine.c) before create; vmw_port_destroy runs the module's
 * remove (vmw_remove: drm_dev_unregister, vmw_driver_unload) and restores
 * ENABLE, CONFIG_DONE and TRACES as the module found them.
 *
 * Clients (round 2): vmw_port_open/close are the DRM file open/release,
 * vmw_port_ioctl one ioctl with Linux v6.1.100 drm_ioctl semantics on the
 * module's vmw_ioctls[] (through its own vmw_unlocked_ioctl), and
 * vmw_port_map resolves a buffer object's mmap offset to its pages for the
 * owner's client mapping (fx-gpuplat decision D2). These mirror
 * linuxdrm_open/close/ioctl of src/kernel/drivers/video/linuxdrm/linuxdrm.h
 * (fx-gpuplat round 2) and are the thin adapter that goes away when the
 * port binds through linuxdrm (PATCHES.md, "linuxdrm adapter"). */
#ifndef CIUKI_VMW_PORT_H
#define CIUKI_VMW_PORT_H
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

/* Owner services. port_read/port_write reach the SVGA I/O BAR (absolute port
 * numbers, inside [io_base, io_base + 16)). dma_alloc returns pinned,
 * physically contiguous, coherent memory below 4 GiB and its bus address
 * (the SVGA device reads command buffers and headers there by guest
 * physical address); the owner reserves at least ram_budget bytes for it.
 * irq_attach wires the PCI interrupt line to vmw_port_interrupt (optional:
 * without it the port delivers interrupts by polling SVGA_IRQSTATUS_PORT at
 * its wait points, which is only safe on an unshared, masked line).
 * step is one wait step of the owner (on the host: the device model runs). */
struct vmw_port_io {
    void *ctx;
    void *(*alloc)(void *, size_t);
    void (*free)(void *, void *);
    uint32_t (*port_read)(void *, uint32_t port);
    void (*port_write)(void *, uint32_t port, uint32_t value);
    uint64_t (*now_ns)(void *);
    void (*delay_us)(void *, unsigned);
    void *(*dma_alloc)(void *, size_t bytes, uint64_t *bus);
    void (*dma_free)(void *, void *, size_t bytes, uint64_t bus);
    int (*irq_attach)(void *, uint32_t irq);
    void (*irq_detach)(void *, uint32_t irq);
    void (*step)(void *);
    void (*log)(void *, const char *);
    /* round 2 (TTM): map `pages` DMA pages (bus addresses, each from
     * dma_alloc) into one contiguous kernel range and undo it (vmap/vunmap
     * of multi-page buffer objects); NULL vmap refuses multi-page kernel
     * maps. unmap revokes every client mapping of [offset, offset + bytes)
     * of the device's mmap address space (TTM eviction and BO release,
     * unmap_mapping_range; linuxdrm_platform.unmap); NULL while no client
     * mapping exists. bus_master enables PCI bus mastering on the function
     * (pci_set_master; NULL: the owner already did). */
    void *(*vmap)(void *, const uint64_t *bus, unsigned pages);
    void (*vunmap)(void *, void *addr, unsigned pages);
    void (*unmap)(void *, uint64_t offset, uint64_t bytes);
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
    bool scanout_in_vram;
    /* round 2: the owner's CPU mapping of BAR1 (vram_bytes long; TTM maps
     * VRAM buffer objects through it, ioremap of the VRAM range) and the
     * bytes at VRAM offset 0 its scanout occupies (reserved as a pinned
     * TTM buffer object; 0 when scanout_in_vram is false). */
    volatile void *vram;
    uint32_t scanout_bytes;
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
    uint32_t irq_mask, irqs, irq_threads, works, wait_steps, warnings;
    uint32_t pending_calls;  /* calls into units later rounds port (pending.c) */
    uint32_t cmdbuf_contexts;
    bool cmdbuf, cmdbuf_pool, has_fences, irq_installed, supports_3d, lost;
    uint32_t last_seqno, marker_seqno;
    uint64_t heap_bytes, dma_bytes, dma_retained;
    const char *fault;       /* first BUG/lockup site, NULL when healthy */
    /* round 2 */
    bool has_gmr, has_mob, scanout_reserved;
    uint32_t sm_type, display_unit, max_gmr_ids, max_gmr_pages, max_mob_pages;
    uint32_t files_open, ioctls, vmaps, dma_pages, bo_count;
    uint64_t vram_bytes, tt_pages;
    /* round 3 */
    uint32_t presents;
};

struct vmw_port;
int vmw_port_preflight(const struct vmw_port_io *, const struct vmw_port_config *, struct vmw_port_caps *);
/* 0, or the upstream load error (-ENOSYS no pitchlock / unsupported ID,
 * -ENOMEM, -ENXIO unusable FIFO, ...) with nothing left allocated or
 * armed. A failure after the device was touched restores what
 * vmw_device_fini restores. */
int vmw_port_create(const struct vmw_port_io *, const struct vmw_port_config *, struct vmw_port **);
/* Releases everything; a lost device (lockup, BUG) is torn down as far as
 * no further device access is needed and reported with -EIO. */
int vmw_port_destroy(struct vmw_port *);
/* Interrupt entry (top half: the original vmw_irq_handler); the thread
 * part runs at the next poll or wait step. Callable from IRQ context. */
int vmw_port_interrupt(struct vmw_port *);
/* Deliver pending interrupts and due work; nonzero after a lost device. */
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

/* ---- clients (round 2) -----------------------------------------------------
 * The calling process's memory for one ioctl (linuxdrm_user; address is
 * 64-bit so host tests can pass their own pointers, a CiukiOS client's is
 * zero-extended): read is copy_from_user, write is copy_to_user, 0 or
 * -EFAULT. */
struct vmw_port_user {
    void *ctx;
    int (*read)(void *ctx, void *dst, uint64_t address, uint32_t bytes);
    int (*write)(void *ctx, uint64_t address, const void *src, uint32_t bytes);
};
struct vmw_port_file;
/* The DRM file open of Linux (drm_open: drm_file, GEM handle table,
 * vmw_driver_open's TTM object file) for a client, with linuxdrm_open's
 * flag (round 3): render nonzero opens the render minor (DRM_RENDER_ALLOW
 * ioctls only), zero the primary minor, where upstream drm_master_open
 * makes the first client the device's master (drm_is_current_master,
 * DRM_MASTER ioctls) and later ones hold a reference of it. */
int vmw_port_open(struct vmw_port *, uint32_t pid, int render, struct vmw_port_file **);
/* drm_release: vmw_postclose, every GEM handle and TTM base object of the
 * file. */
int vmw_port_close(struct vmw_port_file *);
/* One ioctl through the module's vmw_unlocked_ioctl/drm_ioctl, Linux
 * v6.1.100 semantics. argument is the kernel's copy of the caller's
 * argument (bytes must equal _IOC_SIZE(cmd)) taken from address; the
 * _IOC_OUT bytes are written back into argument (also after a handler
 * error, as drm_ioctl does); every other user pointer goes through user.
 * Returns 0 or the upstream -errno. */
int vmw_port_ioctl(struct vmw_port_file *, uint32_t cmd, void *argument, uint32_t bytes, uint64_t address,
                   const struct vmw_port_user *user);
/* The client mapping of a buffer object (fx-gpuplat D2; the steps of
 * vmw_bo_vm_lookup and ttm_bo_vm_fault_reserved for the whole object,
 * without Linux page tables): offset is the map_handle the module returned
 * (drm_vma_node_offset_addr: the object's first page), the file must hold
 * a handle of the object (drm_vma_node_is_allowed, else -EACCES), pending
 * moves are waited for, a system/TT/GMR/MOB object is populated and its
 * pages' bus addresses are returned (at most max_pages; *pages receives the
 * object's page count). A VRAM-resident object returns its own aperture
 * range with *iomem set: whether a client may map VRAM is the owner's
 * policy (fx-gpuplat D2, decision S11.7). The mapping stays valid until the
 * owner's unmap callback revokes it (TTM move/eviction or release:
 * ttm_bo_unmap_virtual); the owner calls vmw_port_map again on the
 * client's next access, as Linux faults the pages in again. */
int vmw_port_map(struct vmw_port_file *, uint64_t offset, uint64_t *bus, uint32_t max_pages, uint32_t *pages,
                 bool *iomem);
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
int vmw_port_present(struct vmw_port_file *, const struct vmw_port_present *);
void vmw_port_get_stats(const struct vmw_port *, struct vmw_port_stats *);
#ifdef CIUKI_VMW_HOST_TEST
int vmw_port_test_bug(struct vmw_port *);
void vmw_port_test_debug(int on);
#endif
#endif
