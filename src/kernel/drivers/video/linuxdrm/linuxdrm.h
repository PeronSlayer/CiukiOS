/* SPDX-License-Identifier: GPL-2.0-only
 * fx-gpuplat round 2: the seam of the shared Linux v6.1.100 DRM service
 * layer (docs/design/gpu-platform-complete.md, sections 4.1, 4.2 and 5).
 *
 * The layer (the upstream DRM core units of third_party/linux-drm-6.1.100,
 * compiled unchanged against include/ciuki_linuxdrm.h, plus port.c and
 * device.c) is linked into one relocatable object by
 * scripts/linuxdrm_combine.py: the seam below keeps its names; every
 * Linux name the layer defines (drm_gem_*, drm_mm_*, dma_fence_*, idr_*,
 * ...) is renamed into the linuxdrm__ namespace in that object and in each
 * whole-module object that links against it, so no Linux name ever meets
 * a kernel symbol or another port's private copy.
 *
 * This header is freestanding and names no Linux type except as an
 * incomplete struct: it is included by the CiukiOS adapter (adapter.c,
 * the V/drm/drm.h driver) as well as by the Linux side. The Linux
 * struct drm_driver is struct drm_driver_linux here (the shared headers
 * rename it; CiukiOS owns struct drm_driver in V/drm/drm.h).
 *
 * Execution model: one layer operation at a time (the render3d service
 * reservation, or a host test). Every seam function below is an entry: it
 * establishes the unwind frame of BUG()/hung waits, checks the bound
 * device's quarantine, and on leaving runs due timers, work items and RCU
 * callbacks (include/ciuki_linuxdrm.h, header comment). */
#ifndef CIUKI_LINUXDRM_H
#define CIUKI_LINUXDRM_H
#ifndef CIUKI_LINUXDRM_LINUX_H   /* the Linux side has the kernel's uintN_t */
#include <stdint.h>
#endif
#include <stddef.h>

/* 64-bit values of the seam: the same C type on both sides (the Linux
 * side's 64-bit type is unsigned long long, a host libc's may be unsigned
 * long), so calls through the platform pointers match exactly. */
typedef unsigned long long linuxdrm_u64;

/* Platform services, installed once by linuxdrm_init. alloc returns memory
 * aligned to at least 8 bytes or NULL (never sleeps on the frame path);
 * now_ns is monotonic; delay_us busy-waits; step is one wait step of the
 * owner (its polled interrupt service; on the host: the device model
 * advances), may be NULL; log takes one bounded record line. dma_alloc and
 * dma_free (round 3: TTM pages, doc 4.6) give one pinned, coherent 4 KiB
 * page below 4 GiB and its bus address; NULL until the DMA service lands.
 * unmap revokes every client mapping of [offset, offset + bytes) of the
 * address space `mapping` (doc 4.3; drm_vma_node_unmap), may be NULL while
 * no client mapping exists. */
struct linuxdrm_agp;
/* fx-intelops round 2: the kernel's ACPI device node and WMI block
 * (ciuki/acpi_nodes.h struct acpi_node and struct acpi_wmi_block, restated
 * with the same fields and LINUXDRM_ACPI_NODE_* values; kernel.c copies
 * them) and one PCI function of the kernel's list. */
#define LINUXDRM_ACPI_NODE_DEVICE 1u
#define LINUXDRM_ACPI_NODE_ADR 2u
#define LINUXDRM_ACPI_NODE_ROOT_BRIDGE 4u
#define LINUXDRM_ACPI_NODE_PRESENT 8u
#define LINUXDRM_ACPI_NODE_ENABLED 16u
#define LINUXDRM_ACPI_NODE_HAS_STA 32u
#define LINUXDRM_ACPI_NODE_STA_FAILED 64u
#define LINUXDRM_ACPI_M_DOD (1u << 0)
#define LINUXDRM_ACPI_M_DOS (1u << 1)
#define LINUXDRM_ACPI_M_ROM (1u << 2)
#define LINUXDRM_ACPI_M_VPO (1u << 3)
#define LINUXDRM_ACPI_M_GPD (1u << 4)
#define LINUXDRM_ACPI_M_SPD (1u << 5)
#define LINUXDRM_ACPI_M_BCM (1u << 6)
#define LINUXDRM_ACPI_M_BCL (1u << 7)
#define LINUXDRM_ACPI_M_DSM (1u << 8)
#define LINUXDRM_ACPI_M_WDG (1u << 9)
struct linuxdrm_acpi_node {
    const char *path, *hid;
    const char (*cid)[32];
    unsigned cid_count, parent, flags, methods;
    uint32_t adr;
    uint8_t bbn;
};
struct linuxdrm_acpi_wmi {
    unsigned node;
    uint8_t guid[16];
    char object_id[2];
    uint8_t instance_count, flags;
};
struct linuxdrm_pci_function {
    uint16_t vendor, device;
    uint8_t bus, devfn;
    uint8_t bridge, secondary;         /* a PCI-PCI bridge (header type 1) and its secondary bus */
    uint32_t class_code;               /* class << 16 | subclass << 8 | prog-if */
};
struct linuxdrm_platform {
    void *ctx;
    void *(*alloc)(void *ctx, size_t bytes);
    void (*free)(void *ctx, void *p);
    linuxdrm_u64 (*now_ns)(void *ctx);
    void (*delay_us)(void *ctx, unsigned us);
    void (*step)(void *ctx);
    void (*log)(void *ctx, const char *line);
    void *(*dma_alloc)(void *ctx, uint32_t *bus);
    void (*dma_free)(void *ctx, void *page, uint32_t bus);
    void (*unmap)(void *ctx, const void *mapping, linuxdrm_u64 offset, linuxdrm_u64 bytes);
    /* ---- round 3 (appended; every hook optional, NULL is a bounded
     * refusal recorded by the layer) ---------------------------------------
     * Page service (doc 4.6). dma_alloc_run gives `pages` physically
     * contiguous, pinned, zeroed 4 KiB pages, aligned to the next power of
     * two of `pages` as alloc_pages/dma_alloc_coherent require, whose bus addresses all lie
     * below `limit` (the device's DMA mask, 0xffffffff for 32 bits) and
     * which the kernel addresses linearly from the returned pointer; NULL
     * when no such run exists (the layer then tries smaller runs, as
     * ttm_pool does). Without it, dma_alloc serves single pages. alloc,
     * free, log, wake and these two may be called with interrupts disabled
     * (from linuxdrm_irq); the kernel heap and PMM are IRQ-safe. */
    void *(*dma_alloc_run)(void *ctx, uint32_t pages, uint32_t limit, uint32_t *bus);
    void (*dma_free_run)(void *ctx, void *virt, uint32_t bus, uint32_t pages);
    /* vmap of pages that are not one linear run (ttm_bo_kmap of a TT
     * object made of several runs): one kernel mapping of `count` pages,
     * caching LINUXDRM_CACHING_*; NULL when the kernel cannot map them. */
    void *(*vmap)(void *ctx, void *const *pages, const uint32_t *bus, uint32_t count, int caching);
    void (*vunmap)(void *ctx, void *mapping, uint32_t count);
    /* x86 set_pages_array_wc/uc/wb (ttm_pool_apply_caching): 0 or -errno.
     * NULL: the pages stay write-back (recorded once; doc 4.6). Round 6
     * (lead decision N7): LINUXDRM_CACHING_KEPT_WB when a write-combining
     * request leaves the pages write-back because the CPU has no PAT
     * (never UC- instead; fx-patwc round 2: the kernel makes them UC- and
     * answers 0 on the PAT-erratum CPUs, as Linux); the layer then records them as cached (client
     * mappings and views follow, no mixed alias) and writes the CPU caches
     * back before each request while such pages are bound in the AGP
     * aperture (doc 16.3). */
    int (*set_caching)(void *ctx, void *virt, uint32_t bus, uint32_t pages, int caching);
    /* si_meminfo totalram (ttm_global_init sizes TTM's pools from it). */
    linuxdrm_u64 (*ram_bytes)(void *ctx);
    /* Interrupts (doc 4.7), the shape of fx-legacydrm's dri1_platform
     * (src/kernel/drivers/video/drm/dri1_irq.h): irq_attach binds the
     * owner's routed PCI line to linuxdrm_irq (the kernel: the display
     * owner's DRI1 slot, dri1_kernel_claim + dri1_irq_install); -ENODEV
     * (no proven route) makes the module's request_irq a polled
     * registration. irq_detach may refuse (-EBUSY, a callback in flight):
     * the layer stops dispatching at once and retries at linuxdrm_poll and
     * unbind, as dri1_irq_uninstall/dri1_irq_detach do. irq_save/irq_restore
     * exclude the interrupt callback (spin_lock_irqsave: interrupt masking
     * on the uniprocessor kernel); wake ends the thread's current wait step
     * early (wake_up from the handler). */
    int (*irq_attach)(void *ctx, uint32_t irq);
    int (*irq_detach)(void *ctx, uint32_t irq);
    unsigned long (*irq_save)(void *ctx);
    void (*irq_restore)(void *ctx, unsigned long flags);
    void (*wake)(void *ctx);
    /* Firmware (doc 4.9): the image's copy of `name` (a Linux firmware
     * name such as "radeon/R300_cp.bin"), already checked against the
     * image manifest's SHA-256 by the kernel; 0 with data, bytes and a
     * cookie for firmware_release, -ENOENT when the image has no such
     * file, -EBADMSG when its hash does not match, other -errno. */
    int (*firmware)(void *ctx, const char *name, const void **data, size_t *bytes, void **cookie);
    void (*firmware_release)(void *ctx, void *cookie);
    /* AGP (doc 4.6): the bridge seam of the agpgart port; NULL: no AGP. */
    const struct linuxdrm_agp *agp;
    /* ---- round 4 (appended, optional) ----------------------------------------
     * A KMS module's hotplug uevent (drm_sysfs_hotplug_event: connector 0;
     * drm_sysfs_connector_hotplug_event: that connector's object id): the
     * mode provider probes again (doc 13.2). Called inside a layer
     * operation; it must not enter the layer. */
    void (*hotplug)(void *ctx, uint32_t connector_id);
    /* ---- fx-r300 round 8 (appended, optional; lead decision D24; listed
     * for fx-gpuplat's review, f7-family-radeon-r300.md 16.2) ----------------
     * A freeable kernel mapping of device memory, as Linux ioremap_wc/
     * ioremap_uc and iounmap (arch/x86/mm/ioremap.c __ioremap_caller:
     * get_vm_area, then free_vm_area): bytes at bus address `bus`, caching
     * LINUXDRM_CACHING_WC or _UC (a cached request is refused: device memory
     * is never write-back); *applied the type the mapping got (an existing
     * alias decides, Linux's memtype rule: WC may become UC, never the
     * reverse); NULL when refused. iounmap takes the address and bytes
     * ioremap gave/took. The layer calls them only for a range inside one of
     * the owner's BARs that the owner neither maps whole (bar_map) nor maps
     * itself (io_map), thread context, never with interrupts disabled. NULL:
     * such ranges are refused as before. Round 9 also maps an acquired AGP
     * bridge's reported aperture here (cant_use_aperture=0, Linux x86). */
    void *(*ioremap)(void *ctx, linuxdrm_u64 bus, uint32_t bytes, int caching, int *applied);
    void (*iounmap)(void *ctx, void *mapping, uint32_t bytes);
    /* ---- fx-i915 round 8 (appended, optional; listed for fx-gpuplat): the
     * user memory of a buffer object (Linux mm/gup.c pin_user_pages_fast,
     * as gem/i915_gem_userptr.c takes it). user_pin pins `pages` pages of
     * process `pid` from user address `address` (write: the pages may be
     * written, FOLL_WRITE) and gives each page's bus address and kernel
     * address; they stay resident and are not reused until user_unpin with
     * *token. 0 or -errno (-EFAULT: not ordinary memory of the process: a
     * hole, a device area, an address past the user range). user_plain: 1
     * when [address, address + bytes) is ordinary memory of process `pid`
     * (I915_USERPTR_PROBE's VMA walk), 0 otherwise. The platform calls
     * linuxdrm_user_invalidate before it removes or changes user memory
     * that may be pinned (Linux's mmu notifiers: munmap, mprotect, the
     * process's exit). NULL user_pin: no USERPTR (the interval notifier
     * cannot be inserted: -ENODEV, Linux's answer without
     * CONFIG_MMU_NOTIFIER). */
    int (*user_pin)(void *ctx, uint32_t pid, linuxdrm_u64 address, uint32_t pages, int write, uint32_t *bus,
                    void **virt, void **token);
    void (*user_unpin)(void *ctx, void *token);
    int (*user_plain)(void *ctx, uint32_t pid, linuxdrm_u64 address, linuxdrm_u64 bytes);
    /* ---- fx-i915 round 9 (appended, optional; listed for fx-gpuplat) ------
     * x86 pat_enabled() (arch/x86/mm/pat/memtype.c): 1 when the kernel
     * programmed PAT with a write-combining entry (CiukiOS: core/mtrr.c at
     * boot, gpu-platform-complete.md 14.6), 0 otherwise. NULL: 0. A module
     * then makes write-combined and uncached CPU views of its RAM pages
     * (i915: MMAP_OFFSET WC/UC, I915_MMAP_WC, pin_map WC); the layer gives
     * such a request the type by changing the page run's (set_caching, as
     * set_pages_array_wc/uc does for TTM's pages), so every alias keeps one
     * type (doc 13.1); a run goes back to write-back when freed. */
    int (*pat_enabled)(void *ctx);
    /* Threaded IRQ wake under a shared level-line hold. Queue a real
     * worker which enters linuxdrm_irq_thread under the DRM reservation;
     * complete ends the hold after its action has drained. Never calls
     * a module directly. NULL: host/polled deferred-work service. */
    int (*irq_thread_queue)(void *ctx, uint32_t irq);
    void (*irq_thread_complete)(void *ctx, uint32_t irq, int recognized);
    /* Read-only system firmware bytes for Linux's original DMI scanner.
     * The kernel validates physical coverage; no pointer escapes this copy.
     * Absent firmware returns negative errno. No GPU lease is acquired. */
    int (*dmi_read)(void *ctx, linuxdrm_u64 physical, void *out, size_t bytes);
    /* ---- fx-patwc (appended, optional) -------------------------------------
     * x86 arch_phys_wc_add/arch_phys_wc_del (arch/x86/kernel/cpu/mtrr/
     * mtrr.c): a write-combining variable MTRR over [base, base + size)
     * when the PAT gives no WC (no PAT, or the PAT-erratum CPUs Linux turns
     * PAT off for). The answer is the handle: 0 nothing needed, >= 1000 a
     * pair to give back with phys_wc_del, negative a refusal (the range
     * stays UC-, which is UC there). phys_wc_del ignores 0 and negative
     * handles. NULL: 0, nothing done (Linux without MTRRs). */
    int (*phys_wc_add)(void *ctx, linuxdrm_u64 base, linuxdrm_u64 size);
    void (*phys_wc_del)(void *ctx, int handle);
    /* ---- fx-radeonops final round (appended, optional) ---------------------
     * power_supply_is_system_supplied (v6.1 drivers/power/supply/
     * power_supply_core.c): 1 while a system-scope non-battery supply is
     * online (an ACPI AC adapter), 0 when supplies exist and none is
     * online, 1 when there is no supply at all ("most probably we are
     * running on a desktop system"). radeon_pm.c's PM_PROFILE_AUTO reads
     * it. NULL: 1. */
    int (*power_supplied)(void *ctx);
    /* ---- fx-radeonops round after the final round (appended, optional) ---
     * Lead decision 2026-12-19 (row 4, shared with fx-nvops): may an
     * integrated device take [base, base + bytes) of system RAM as its
     * frame buffer (radeon's NB_TOM range on RS100/RS200/RS300, nouveau's
     * nForce IGP range)? 0 when the platform proves that its memory manager
     * never hands the range out and that no kernel alias of it is cached
     * (stolen_rule.h: the top of memory, E820-reserved or unlisted, never
     * RAM, ACPI or a hole), that no PCI BAR lies in it, and after it has
     * reserved the range for the boot so no other allocator hands its
     * addresses out (review r2 finding 1); a negative errno otherwise
     * (-EBUSY: the range or another one is already claimed). *reason names the class
     * or the refusal, a static string. NULL: refused (-ENODEV, reason
     * "no_platform_check"): a platform that cannot prove it never lends
     * the range. Modules ask through linuxdrm_stolen_memory. */
    int (*stolen_memory)(void *ctx, linuxdrm_u64 base, linuxdrm_u64 bytes, const char **reason);
    /* ---- fx-intelops final round (appended, optional) ----------------------
     * kernel/iomem.c memremap(MEMREMAP_WB) of memory outside the owner's
     * BARs: arch_memremap_wb, ioremap_cache of memory that is not RAM
     * (v6.1.100 memremap 71-127). A kernel, write-back, writable view of
     * [physical, physical + bytes) when every page of it is firmware memory
     * (the BIOS area, or E820 reserved, ACPI or NVS pages, never RAM), NULL
     * otherwise; firmware_unmap gives one back (with the address and bytes
     * firmware_map answered for). The i915 OpRegion (ASLS) and its RVDA.
     * NULL: memremap of such memory fails. */
    void *(*firmware_map)(void *ctx, linuxdrm_u64 physical, size_t bytes);
    void (*firmware_unmap)(void *ctx, void *mapping, size_t bytes);
    /* The ACPI facts outside the namespace that drivers/acpi/video_detect.c
     * (v6.1.100) reads, as LINUXDRM_ACPI_* bits: acpi_osi_is_win8
     * (drivers/acpi/osi.c). NULL: none. (fx-intelops round 2: the namespace
     * facts, find_video's walk, come from acpi_nodes below; the former
     * bit 1, an output with _BCL and _BCM, is gone.) */
    unsigned (*acpi_video)(void *ctx);
    /* ---- fx-intelops round 2 (appended, optional) --------------------------
     * The kernel's ACPI device nodes (src/kernel/include/ciuki/acpi_nodes.h),
     * which the layer's Linux ACPI glue (acpi.c, ciuki_linuxdrm_acpi.h)
     * serves the modules' and video_detect.c's acpi_walk_namespace,
     * acpi_fetch_acpi_dev, ACPI companions and evaluations from.
     * acpi_nodes answers the counts (0, -EAGAIN before the inventory
     * settled: the kernel platform waits for it, bounded, before the first
     * probe, linuxdrm_kernel_init); acpi_node and acpi_wmi fill one record (0, -EINVAL past the
     * end). acpi_evaluate runs method `method` of node `node` in the
     * kernel's ACPI worker and waits for it (a bounded wait): `args` holds
     * `nargs` ACPICA external objects (union acpi_object, object_size its
     * sizeof, which the kernel checks against ACPICA's; every pointer
     * inside [args, args + args_bytes), one package level), the result is
     * copied to out (*used bytes, relocated to out; 0 when the method
     * returned nothing). Answer 0 with *status the ACPI status, or -EAGAIN
     * (the OS does not own ACPI), -EBUSY (another evaluation stayed
     * pending past the bound), -ETIMEDOUT (the worker did not answer in
     * the bound; the request is cancelled), -ENOSPC (*used is the size
     * needed), -EINVAL. Never called with a module lock held by the layer
     * (the callers are probe and work paths). NULL: the kernel has no
     * ACPI nodes (an empty namespace). pci_function enumerates the kernel's
     * PCI functions (0, -ENOENT past the end) for pci_get_device and the
     * companions' PCI devices. */
    int (*acpi_nodes)(void *ctx, unsigned *nodes, unsigned *wmi_blocks);
    int (*acpi_node)(void *ctx, unsigned index, struct linuxdrm_acpi_node *out);
    int (*acpi_wmi)(void *ctx, unsigned index, struct linuxdrm_acpi_wmi *out);
    int (*acpi_evaluate)(void *ctx, unsigned node, const char method[4], const void *args, size_t args_bytes,
                         unsigned nargs, size_t object_size, void *out, size_t out_bytes, size_t *used,
                         uint32_t *status);
    int (*pci_function)(void *ctx, unsigned index, struct linuxdrm_pci_function *out);
    /* ---- fx-intelops round 2, addendum 2 (appended, optional): the
     * backlight class (linuxdrm/backlight.c, ciuki_linuxdrm_backlight.h) ----
     * The class device a module registers on its binding
     * (drivers/video/backlight/backlight.c backlight_device_register) is
     * published to the kernel's backlight service: backlight_publish with
     * its max_brightness, brightness and type (enum backlight_type:
     * BACKLIGHT_RAW 1, PLATFORM 2, FIRMWARE 3); 0, or -errno when the
     * kernel keeps another method (the device stays registered,
     * unpublished, recorded). One device is published at a time: the first
     * registered; at its unregister the next registered one, if any.
     * backlight_report gives the published device's brightness
     * (actual_brightness: get_brightness, else props.brightness) after a
     * request of linuxdrm_backlight_request was applied (its tag, error the
     * answer of backlight_device_set_brightness) or after
     * backlight_force_update (tag 0, the module's hotkey or firmware
     * change). backlight_withdraw: the published device is gone
     * (unregistered, or its binding ended). Called inside a layer
     * operation, interrupts enabled; they must not enter the layer.
     * NULL backlight_publish: nothing is published. */
    int (*backlight_publish)(void *ctx, uint32_t max_brightness, uint32_t brightness, uint32_t type);
    void (*backlight_report)(void *ctx, uint32_t brightness, uint32_t tag, int error);
    void (*backlight_withdraw)(void *ctx);
};
#define LINUXDRM_ACPI_OSI_WIN8 2u

/* fx-intelops round 2, addendum 2: a brightness for the published backlight
 * class device (the sysfs brightness_store of backlight.c 253-267): applied
 * with backlight_device_set_brightness in the owner's context at its next
 * deferred-work point without a held lock (the end of the next operation
 * of the bound device: linuxdrm_poll, an ioctl), then reported through
 * backlight_report with `tag`. A request not yet applied is replaced by a
 * newer one. Any context but an interrupt; never waits. 0; -ENODEV when no
 * device is published; -EIO when its binding is quarantined or its owner
 * lost; -EINVAL for a tag outside 1..LINUXDRM_BACKLIGHT_TAG_MAX or a
 * brightness of LINUXDRM_BACKLIGHT_LIMIT or more. */
#define LINUXDRM_BACKLIGHT_TAG_MAX 3u
#define LINUXDRM_BACKLIGHT_LIMIT (1u << 30)
int linuxdrm_backlight_request(uint32_t brightness, uint32_t tag);

/* fx-intelops final round: an ACPI notification for the modules' ACPI
 * notifier chain (drivers/acpi/event.c acpi_notifier_call_chain: the
 * device's class and bus id, the notification value, its data). Called by
 * the kernel's ACPI worker, never from an interrupt; the event is queued
 * (LINUXDRM_ACPI_EVENTS, a full queue drops the newest and counts it) and
 * delivered in the owner's context at its next deferred-work point. 0, or
 * -ENODEV when no notifier is registered, -ENOSPC when the queue is full,
 * -EINVAL for a missing class. */
#define LINUXDRM_ACPI_EVENTS 16u
int linuxdrm_acpi_event(const char *device_class, const char *bus_id, uint32_t type, uint32_t data);

/* Caching modes of vmap and set_caching (ttm_caching values renamed). */
#define LINUXDRM_CACHING_CACHED 0
#define LINUXDRM_CACHING_WC     1
#define LINUXDRM_CACHING_UC     2
#define LINUXDRM_CACHING_KEPT_WB 1   /* set_caching's answer: write-combining unavailable, write-back kept (N7) */

/* The AGP bridge as the agpgart port exports it (doc 4.6; the kernel:
 * ciuki_agp_* of src/kernel/include/ciuki/agp.h). The upstream agp_*
 * entry points the modules and ttm_agp_backend.c call are the layer's,
 * over these. acquire/release are agp_backend_acquire/release (one bridge
 * user at a time, shared with the classic DRI1 users of the same port);
 * info fills agp_kern_info's fields; enable is agp_enable; alloc creates
 * an AGP_USER_MEMORY (cached: AGP_USER_CACHED_MEMORY) object whose pages
 * the caller supplies at bind (agp_allocate_memory with type
 * >= AGP_USER_TYPES, agp_generic_alloc_user); bind enters the bus
 * addresses into the GATT at page pg_start (agp_bind_memory; the port
 * writes back the CPU caches and pins the pages); unbind and free undo.
 * flush is asm/agp.h flush_agp_cache() (wbinvd): the pages stay
 * write-back on CiukiOS (no PAT change of the linear map), so a module
 * whose CPU writes into bound pages after the bind must flush before the
 * device reads them (doc 12.4). */
struct linuxdrm_agp_info {
    uint32_t mode;                     /* bridge AGP status (agp_kern_info.mode) */
    uint32_t aperture_base, aperture_bytes;
    uint32_t max_memory_pages, current_memory_pages;
    uint16_t vendor, device;           /* host bridge */
    uint32_t version_major, version_minor;
    int cant_use_aperture;
};
struct linuxdrm_agp {
    void *ctx;
    int (*acquire)(void *ctx);
    void (*release)(void *ctx);
    int (*info)(void *ctx, struct linuxdrm_agp_info *);
    int (*enable)(void *ctx, uint32_t mode);
    int (*alloc)(void *ctx, uint32_t pages, int cached, uint32_t *handle);
    int (*bind)(void *ctx, uint32_t handle, uint32_t pg_start, const uint32_t *bus, uint32_t pages);
    int (*unbind)(void *ctx, uint32_t handle);
    void (*free)(void *ctx, uint32_t handle);
    int (*flush)(void *ctx);
};

/* The calling process's memory for one ioctl (V/drm/drm.h drm_user_copy,
 * restated so this header needs no framework header): read is
 * copy_from_user, write is copy_to_user, 0 or -EFAULT. Addresses are
 * 64-bit, as the upstream uapi carries user pointers (__u64,
 * u64_to_user_ptr): a CiukiOS client's 32-bit address is zero-extended;
 * the LP64 host tiers pass their own pointers (fx-svga round 4, lead
 * decision N-S1). */
struct linuxdrm_user {
    void *ctx;
    int (*read)(void *ctx, void *dst, linuxdrm_u64 address, uint32_t bytes);
    int (*write)(void *ctx, linuxdrm_u64 address, const void *src, uint32_t bytes);
};

/* The display owner's view of the device the module drives (doc 4.1).
 * size is sizeof(struct linuxdrm_owner) of the caller (later rounds only
 * append fields). bar[]/bar_bytes[] are the PCI bus addresses and sizes,
 * bar_map[] the owner's CPU mappings of them (NULL: not mapped; the
 * module's ioremap of a BAR returns this mapping). vram_first/vram_bytes
 * is the VRAM range the owner reserved for 3D (render3d heap_first ..
 * heap_end, TTM_PL_VRAM, doc 4.4); scanout, cursor and 2D reservations stay
 * outside it. ram_budget bounds the module's system/TT pages. irq is the
 * PCI INTx line (0: none; polled mode is a full mode, doc 4.7). */
struct linuxdrm_owner {
    uint32_t size;
    const char *name;
    uint16_t vendor, device, subsystem_vendor, subsystem_device;
    uint8_t revision, bus, slot, function;
    uint32_t pci_class;
    uint32_t bar[6], bar_bytes[6];
    void *bar_map[6];
    uint32_t irq;
    uint32_t vram_first, vram_bytes;
    uint32_t ram_budget;
    /* fx-r300 round 7 (appended, optional; f7-family-radeon-r300.md 15.3):
     * on-demand io mappings of a BAR the owner does not map whole
     * (bar_map[b] NULL), as Linux ioremap maps only the range a caller asks
     * for (TTM: ttm_bo_util.c ttm_bo_ioremap, ttm_kmap_iter_linear_io_init;
     * the module's own ioremap of the PCIE GART table). io_map returns a
     * CPU mapping of [offset, offset + bytes) of BAR `bar` with `caching`
     * (LINUXDRM_CACHING_*; the owner may give a stronger type, never a
     * weaker one), NULL when refused; io_unmap ends it (the address io_map
     * returned and the same bytes). Both run inside a layer operation and
     * never re-enter the layer. NULL: only bar_map[] mappings exist. */
    void *io_ctx;
    void *(*io_map)(void *ctx, uint32_t bar, uint32_t offset, uint32_t bytes, int caching);
    void (*io_unmap)(void *ctx, void *address, uint32_t bytes);
    /* Per-device progress, thread context. The platform step remains the
     * fallback for owners predating this field. No layer re-entry. */
    void (*step)(void *ctx);
    void *step_ctx;
    /* fx-nv30 listed layer change 19 (doc section 21; the D2 amendment of
     * 2026-11-25, fx-gpuplat round 6 decision 5): the BARs whose VRAM a
     * client may MAP (map.c vram_frame: bar[b] + vram_first .. + vram_bytes,
     * write-combined or uncached only). Bit b set names BAR b; 0 (every
     * owner before this field) keeps the layer's rule for every BAR. An
     * owner whose register BARs are larger than vram_first (nouveau: BAR0,
     * the NV40 RAMIN BAR) names its aperture only. */
    uint32_t client_bars;
    /* Thread operations, including deferred hotplug and lastclose. An
     * outer operation excludes CPU console drawing before upstream entry
     * and republishes the pinned view afterwards. Never called by IRQs. */
    int (*operation_begin)(void *);
    void (*operation_end)(void *, int error);
    void *operation_ctx;
    /* Optional authoritative query of a retained owner mapping (including
     * bar_map). 0 with actual physical/type outputs, else -errno. Never
     * infer applied caching from io_map's request. Runs inside the layer;
     * must not re-enter it. Missing: iomap_query refuses this mapping. */
    int (*io_query)(void *ctx, const void *address, uint32_t bytes,
                    linuxdrm_u64 *physical, int *applied);
};

/* Describe a live I/O mapping, inside a serialized linuxdrm_call/module
 * operation only. Does not acquire a reference or authorize access. The
 * caller retains mapping/device/display exclusion through use. Contained
 * intervals accepted; no crossing, overflow, lost/quarantined device,
 * unknown provenance or WB type. Outputs unchanged on failure. */
int linuxdrm_iomap_query(const void *address, linuxdrm_u64 bytes,
                         linuxdrm_u64 *physical, int *applied);

/* Services a module needs (struct linuxdrm_module.services). Round 2
 * provides GEM, files, ioctl dispatch, fences and the KUnit-tested core
 * libraries; a bind that names a service still missing fails with
 * -EOPNOTSUPP and a record, never a partial bind. */
#define LINUXDRM_SVC_GEM     0x0001u
#define LINUXDRM_SVC_FENCE   0x0002u
#define LINUXDRM_SVC_TTM     0x0004u   /* round 3 */
#define LINUXDRM_SVC_AGP     0x0008u   /* round 3 */
#define LINUXDRM_SVC_IRQ     0x0010u   /* round 3 */
#define LINUXDRM_SVC_VBLANK  0x0020u   /* round 3 */
#define LINUXDRM_SVC_KMS     0x0040u   /* decision D3, lanes */
#define LINUXDRM_SVC_FIRMWARE 0x0080u  /* round 3 */
#define LINUXDRM_SVC_ROUND2  (LINUXDRM_SVC_GEM | LINUXDRM_SVC_FENCE)
/* Round 3 provides TTM (with the page and DMA service), the AGP seam,
 * IRQ (interrupt or polled), vblank (upstream drm_vblank.c; its CRTCs come
 * from the KMS objects, LINUXDRM_SVC_KMS) and firmware. A bind that names
 * AGP or FIRMWARE without the platform hook is refused (-EOPNOTSUPP). */
#define LINUXDRM_SVC_ROUND3  (LINUXDRM_SVC_ROUND2 | LINUXDRM_SVC_TTM | LINUXDRM_SVC_AGP | LINUXDRM_SVC_IRQ | \
                              LINUXDRM_SVC_VBLANK | LINUXDRM_SVC_FIRMWARE)
/* Round 4 adds the KMS object core (LINUXDRM_SVC_KMS: provided to every
 * DRIVER_MODESET module) with a mode policy per module (struct
 * linuxdrm_module.kms, lead decision D3). */
#define LINUXDRM_SVC_ROUND4  (LINUXDRM_SVC_ROUND3 | LINUXDRM_SVC_KMS)
/* struct linuxdrm_module.kms (doc 13.2): the mode policy of a
 * DRIVER_MODESET module, checked before its probe and enforced by the
 * layer. NONE (the zero of every record written before round 4) gives such
 * a module OBJECTS, the policy that never commits; PROVIDER must be
 * declared, with LINUXDRM_SVC_KMS; a policy on a driver without
 * DRIVER_MODESET, or an unknown value, is refused (-EINVAL).
 * - OBJECTS: the family's DDX release is UMS (ati 6.14.6, vmware 13.4.0
 *   where UMS works): the module creates its mode objects (its CS checker
 *   and fences need them) but nothing ever commits them: the commit ioctls
 *   (SETCRTC, SETPLANE, CURSOR/CURSOR2, SETGAMMA, PAGE_FLIP, DIRTYFB,
 *   SETPROPERTY, OBJ_SETPROPERTY, CREATE_LEASE, ATOMIC without TEST_ONLY)
 *   answer -EACCES, and the module's own commit entry points (the mode
 *   config's atomic_commit, each CRTC's set_config/page_flip/cursor/gamma,
 *   each plane's update/disable) are wrapped to refuse (-EACCES, recorded),
 *   so no in-kernel path commits either; linuxdrm_kms_open answers
 *   -EACCES. The existing native or DDX owner keeps scanout.
 * - PROVIDER: the family's DDX release requires KMS (xf86-video-intel
 *   2.21.15, nouveau 1.0.1): the module is the family's mode provider. The
 *   CiukiOS owner sets modes through linuxdrm_kms_* (an in-kernel client,
 *   upstream drm_client.c), a KMS DDX as the DRM master through the
 *   upstream ioctls; one display owner (doc 4.8). */
#define LINUXDRM_KMS_NONE     0u
#define LINUXDRM_KMS_OBJECTS  1u
#define LINUXDRM_KMS_PROVIDER 2u

struct drm_driver_linux;   /* upstream struct drm_driver (6.1.100) */
struct drm_device;
struct linuxdrm_device;
struct linuxdrm_file;
struct linuxdrm_mapping;
/* A trusted native file/VMA transport. map must reserve a distinct, lazy
 * alias of the supplied mapping; its fault service uses map_pages, so
 * later protection changes and revocations are observed. It owns no GEM
 * object or GPU device. release revokes/releases only its CPU alias and
 * may refuse, retaining the VMA for retry. A failed map owns no alias;
 * revoke only removes CPU PTEs, never re-enters DRM or releases the VMA.
 * The record is copied per VMA. */
struct linuxdrm_file_mapper {
    void *ctx;
    int (*map)(void *, struct linuxdrm_mapping *, const void *space,
               linuxdrm_u64 offset, uint32_t pages, int writable, unsigned long *address);
    void (*revoke)(void *, struct linuxdrm_mapping *, uint32_t first, uint32_t pages);
    int (*release)(void *, struct linuxdrm_mapping *);
};

/* One whole Linux module (doc 4.1). family is ciuki_drm_info.driver
 * (CG_FAMILY_* of sdk/gallium/ciuki_gallium.h). probe is the module's
 * own probe for the owner's function, through the family lane's glue
 * (radeon_pci_probe, vmw_probe, ...): it allocates and registers its
 * drm_device with the upstream drm_dev_alloc/devm_drm_dev_alloc and
 * drm_dev_register, which the layer runs unchanged (drm_drv.c); remove
 * undoes it (drm_dev_unregister, drm_dev_put). A NULL probe makes the
 * layer allocate and register a device for `driver` itself, for modules
 * whose probe is only that. */
struct linuxdrm_module {
    const char *name;
    uint32_t family;
    const struct drm_driver_linux *driver;
    const char *const *firmware;
    uint32_t services;
    int (*probe)(struct linuxdrm_device *, const struct linuxdrm_owner *);
    void (*remove)(struct linuxdrm_device *);
    uint32_t kms;                       /* round 4: LINUXDRM_KMS_* (doc 13.2) */
    /* fx-r300 round 7 (appended, optional; the rule of open item N5 this
     * lane proposes, f7-family-radeon-r300.md 15.5): clients never create
     * global names (GEM_FLINK stays -EOPNOTSUPP); a name exists only when
     * the module made one for an object of its own, and a client's
     * GEM_OPEN reaches upstream drm_gem_open_ioctl (DRM_AUTH: the master
     * client) only when name_open admits that name for that file (0; else
     * its -errno, nothing copied back). NULL: GEM_OPEN -EOPNOTSUPP as
     * before. Called inside the ioctl's layer operation. */
    int (*name_open)(struct linuxdrm_file *, uint32_t name);
    /* Explicit Linux DRI2 sharing for a full KMS provider. The upstream
     * ioctl still enforces DRM_AUTH and denies render-node FLINK/OPEN.
     * Zero keeps the existing name_open/FLINK-refusal policy. */
    int gem_names;
};

/* Once, before the first bind: installs the platform and runs the core's
 * own initialisation (radix_tree_init, drm_core_init). 0 or -errno. */
int linuxdrm_init(const struct linuxdrm_platform *);
/* fx-i915 round 8: user memory of process `pid` in [start, end) is about
 * to be removed or changed (munmap, mprotect, exit): every interval
 * notifier of that range runs its invalidate (mm/mmu_notifier.c
 * mn_itree_invalidate; i915: the object's sequence advanced and its GPU
 * work awaited, gem/i915_gem_userptr.c 60-95), as one operation of the
 * bound device. Thread context. 0, or -EIO for a quarantined device. */
int linuxdrm_user_invalidate(uint32_t pid, linuxdrm_u64 start, linuxdrm_u64 end);
/* fx-i915 round 9 (listed for fx-gpuplat): the process's address space goes
 * (Linux exit_mmap -> mmu_notifier_release -> mn_itree_release: every
 * interval notifier of the mm invalidated, the task PF_EXITING, so a module
 * does not wait for its GPU work: i915_gem_userptr_invalidate 75-77). */
int linuxdrm_user_release(uint32_t pid);
/* Nonzero while some process has interval notifiers (a lock-free hint the
 * kernel reads before it takes the DRM reservation for a notification). */
uint32_t linuxdrm_user_watched(void);
/* x86 pat_enabled() for the modules: 1 or 0 (the platform's pat_enabled). */
int linuxdrm_pat_enabled(void);
/* fx-patwc: x86 arch_phys_wc_add/arch_phys_wc_del for the modules (the
 * platform's phys_wc_add/phys_wc_del; 0 and nothing without them). */
int linuxdrm_phys_wc_add(linuxdrm_u64 base, linuxdrm_u64 size);
void linuxdrm_phys_wc_del(int handle);
/* Binds the module to the owner's device: the module's probe (or the
 * generic device), which must leave exactly one registered drm_device.
 * One bound device at a time (one display owner per boot). */
int linuxdrm_bind(const struct linuxdrm_module *, const struct linuxdrm_owner *, struct linuxdrm_device **);
/* -EBUSY while a file is open; otherwise remove, devres release, the
 * device's last reference and every allocation of the bind. */
int linuxdrm_unbind(struct linuxdrm_device *);
/* The bound device (NULL: none), for the adapter's control_out. */
struct linuxdrm_device *linuxdrm_bound(void);
/* Round 6: the device whose module runs now: the one being bound (its
 * probe, which requests its interrupt and may wait for it, as Linux's
 * probe does), else the bound one; NULL when neither. For the platform's
 * interrupt route (linuxdrm/irq_kernel.c): linuxdrm_irq serves this device. */
struct linuxdrm_device *linuxdrm_active(void);
/* For the module's probe glue: the drm_device it registered (NULL before). */
struct drm_device *linuxdrm_drm_device(const struct linuxdrm_device *);
/* The owner's function as Linux's struct device (the probe's &pdev->dev:
 * the parent of devm_drm_dev_alloc/drm_dev_alloc; its devres actions run
 * at unbind). */
struct device;
struct device *linuxdrm_parent_device(struct linuxdrm_device *);
/* The owner the device was bound with (for the module's probe glue). */
const struct linuxdrm_owner *linuxdrm_owner_of(const struct linuxdrm_device *);
/* For module glue that serves a request of the file outside drm_ioctl (the
 * private 'C' requests the adapter routes, doc 4.3/4.8: fx-svga round 4
 * vmw_port_present/vmw_port_map): the file's struct drm_file (the
 * private_data drm_open set), NULL before. */
struct drm_file;
struct drm_file *linuxdrm_drm_file(const struct linuxdrm_file *);

/* A client file: the chrdev open of Linux (drm_stub_open: the minor, the
 * driver's file_operations, their open, i.e. drm_open) on the primary
 * minor, or on the render minor when render is nonzero and the driver has
 * DRIVER_RENDER. pid names the client in drm_file.pid.
 * fx-drmrender: render LINUXDRM_OPEN_RENDER_ONLY opens the render minor or
 * nothing (-EOPNOTSUPP without DRIVER_RENDER, as a driver without it has no
 * /dev/dri/renderD node in Linux v6.1.100 drm_drv.c drm_dev_init). Such a
 * file is a CiukiOS render client (abi.h CIUKI_DRM_RENDER_TOKEN): its
 * ioctls get upstream drm_ioctl_permit's answer before the CiukiOS GEM name
 * policy (GEM_FLINK and GEM_OPEN, which are not DRM_RENDER_ALLOW, answer
 * -EACCES from drm_ioctl as on a Linux render node). */
#define LINUXDRM_OPEN_RENDER_ONLY 2
int linuxdrm_open(struct linuxdrm_device *, uint32_t pid, int render, struct linuxdrm_file **);
/* Kernel DDX only: one primary current master on a KMS PROVIDER device.
 * Its GEM_FLINK names may be imported by authenticated files belonging to
 * the same master. Client opens never receive export authority. */
int linuxdrm_open_display(struct linuxdrm_device *, uint32_t pid, struct linuxdrm_file **);
/* Nonblocking upstream DRM event read, with nested copies through user.
 * Returns bytes or negative errno. The buffer address belongs to user. */
long linuxdrm_read(struct linuxdrm_file *, linuxdrm_u64 address, uint32_t bytes,
                   const struct linuxdrm_user *user);
/* The file's release (fops->release, i.e. drm_release: postclose, GEM
 * handles, master). A failure (an unwound release) keeps the file. */
int linuxdrm_close(struct linuxdrm_file *);
/* Native, serialized display clients: query actual current-master state
 * and consume complete DRM events without blocking the display worker. */
int linuxdrm_file_is_master(struct linuxdrm_file *);
int linuxdrm_read_events(struct linuxdrm_file *, void *buffer, uint32_t bytes);
/* Non-consuming upstream file poll; 1/0 or negative errno. */
int linuxdrm_events_ready(struct linuxdrm_file *);
/* One ioctl on the file through the driver's file_operations
 * (unlocked_ioctl, i.e. drm_ioctl or the driver's wrapper of it), with
 * Linux v6.1.100 semantics. argument is the kernel's copy of the caller's
 * argument (argument_bytes, which must equal _IOC_SIZE(cmd)) taken from
 * argument_address; upstream drm_ioctl's copy_from_user/copy_to_user of
 * the argument use that copy, every other user pointer goes through user.
 * argument_address is a user address as struct linuxdrm_user names it
 * (64-bit, zero-extended for CiukiOS clients); one the layer's unsigned long
 * cannot hold is -EFAULT. 0 or -errno (upstream's). Ordinary clients cannot
 * create global GEM names. A trusted display master may export them;
 * authenticated files of the same master may import them (open_display).
 * A provider's gem_names policy admits global names for every file; other
 * imports require the module's name_open grant. GET_CAP answers 0 for
 * PRIME and syncobj, which the layer refuses (doc 4.2, section 3). */
int linuxdrm_ioctl(struct linuxdrm_file *, uint32_t cmd, void *argument, uint32_t argument_bytes,
                   linuxdrm_u64 argument_address, const struct linuxdrm_user *user);
/* fx-gpunv A9: DRM_IOCTL_WAIT_VBLANK (Linux v6.1.100 drm_vblank.c
 * drm_wait_vblank_ioctl, DRM_UNLOCKED) for the lease holder's WGL client
 * (V/drm/drm.h wait_vblank, the four words of abi.h ciuki_drm_wait_vblank),
 * through drm_ioctl on its file; a render client's wait (refused there by
 * drm_ioctl_permit) runs on the display server's file as the X server's
 * DRI2 scheduler waits for its clients: the DDX master's, else the owner's
 * in-kernel KMS client's. _DRM_VBLANK_EVENT is refused (-EINVAL, abi.h):
 * no event is queued on a file the client cannot read. The caller holds
 * the service reservation for this call only and sleeps outside it:
 * restart 1 makes the vblank wait end after one wait step and one check as
 * a signalled wait ends (ldrm_wait_restart); upstream's -EINTR then leaves the
 * absolute request (RELATIVE and NEXTONMISS consumed) in the record and
 * this call answers LINUXDRM_VBLANK_PENDING, for the restart. restart 2 is
 * the caller's 3 s bound: upstream's -EBUSY with the reply. fx-gpunv review
 * r1 finding 4: a device held across its owner's Stand by cycle refuses the
 * wait for now with -EAGAIN on every route, never -EBUSY (which the client
 * reads as the expired bound and withdraws its swap control on:
 * sdk/gallium/frontend.c vblank_wait). 0 (or any other answer) is
 * upstream's, the record holding the copied-back union (_IOWR). */
#define LINUXDRM_VBLANK_PENDING 1
struct linuxdrm_vblank { uint32_t type, sequence, tval_sec, tval_usec; };
int linuxdrm_wait_vblank(struct linuxdrm_file *, struct linuxdrm_vblank *, int restart);
/* Same original ioctl, with an explicit file-to-VMA transport for vm_mmap.
 * Ordinary process ioctls cannot obtain a kernel pointer through it. */
int linuxdrm_ioctl_mapped(struct linuxdrm_file *, uint32_t cmd, void *argument, uint32_t argument_bytes,
                          linuxdrm_u64 argument_address, const struct linuxdrm_user *,
                          const struct linuxdrm_file_mapper *);
int linuxdrm_unmap_address(struct linuxdrm_file *, unsigned long address, linuxdrm_u64 bytes);
/* Explicit mmap offset through the same trusted alias/lifetime service. */
int linuxdrm_map_mapped(struct linuxdrm_file *, linuxdrm_u64 offset, linuxdrm_u64 bytes, int writable,
                        const struct linuxdrm_file_mapper *, unsigned long *address);
/* The bytes of the argument the last linuxdrm_ioctl of cmd wrote back:
 * upstream drm_ioctl's copy_to_user of out_size bytes of its kdata after
 * the handler (also after a handler error), which lands in the transport's
 * copy; 0 when the call never reached drm_ioctl's copy, for another
 * command, or when argument_bytes is not _IOC_SIZE(cmd). Consumed by the
 * call (the transport asks once, right after the ioctl, under the same
 * service reservation); no entry frame. */
uint32_t linuxdrm_ioctl_out(const struct linuxdrm_device *, uint32_t cmd, uint32_t argument_bytes);
/* Runs fn(arg) as one layer operation (entry frame, deferred work and RCU
 * callbacks at the end), for module glue that runs Linux code outside a
 * bind (a library unit's module_init) and for host tests. Returns fn's
 * result, or -EIO/-ETIMEDOUT when it was unwound (BUG, hung wait). */
int linuxdrm_call(int (*fn)(void *), void *arg);
/* fx-radeonops round after the final round (row 4, family-neutral): the
 * platform's stolen_memory answer for a module's integrated frame buffer,
 * recorded ("[linuxdrm] stolen memory accepted|refused module=..."). 0 or
 * the refusal's negative errno; no platform or no member: -ENODEV. The
 * module refuses its bind on any nonzero answer. Not an entry: callable
 * before linuxdrm_bind, outside the layer's frames. */
int linuxdrm_stolen_memory(const char *module, linuxdrm_u64 base, linuxdrm_u64 bytes);
/* A native display callback on a retained device. The platform serializes
 * it with the DRM service and owns the CPU exception/fault execution scope.
 * A failed native BO data fault may unwind the current frame with backing
 * quarantined, exactly like an upstream BUG or failed wait. */
int linuxdrm_execute(struct linuxdrm_device *, int (*fn)(void *), void *arg);
int linuxdrm_execution_active(const struct linuxdrm_device *);
void linuxdrm_execution_fault(struct linuxdrm_device *, int error) __attribute__((noreturn));
/* fx-i915 round 11 (listed for fx-gpuplat): linuxdrm_call for an in-kernel
 * DRM client (upstream drm_client.c: a drm_file on dev->filelist_internal,
 * whose requests are the ioctl functions called in the kernel with that
 * file, as drm_client_buffer_create calls drm_mode_create_dumb). `user`
 * serves the user pointers those functions read and write during fn (a
 * kernel client's name kernel memory); it is in force for fn only. */
int linuxdrm_call_user(int (*fn)(void *), void *arg, const struct linuxdrm_user *user);
/* Polled progress: the owner's step, due timers, irq work and work items.
 * Nonzero (-EIO) once the device is quarantined. */
int linuxdrm_poll(struct linuxdrm_device *);
int linuxdrm_quarantined(const struct linuxdrm_device *);
/* Round 6 (fx-r300 D20; doc 16.7): the owner takes its bound device out of
 * service, as a display owner does when it lost the hardware (its mapping
 * revoked, a reset that failed): from then on the module's interrupt
 * action is never dispatched (interrupt or polled mode, as a
 * disable_irq_nosync would), and the clients' requests are refused with
 * -EIO: linuxdrm_open, linuxdrm_ioctl (but DRM_IOCTL_GEM_CLOSE, which still
 * releases), linuxdrm_map and the faults of existing mappings
 * (linuxdrm_map_pages), linuxdrm_bo_vmap; linuxdrm_close and
 * linuxdrm_unmap still release. Unlike the layer's own quarantine (a BUG
 * or a hung wait, which keeps the module and everything for the boot), the
 * owner's teardown still runs module code (linuxdrm_call: stopping the
 * engine, forcing fence completion) and linuxdrm_unbind unloads it. The
 * owner revokes its clients' mappings itself (the adapter's revoke). Never
 * enters the module, never sleeps: callable in any context, also from the
 * owner's interrupt-time loss detection and during a layer operation of
 * the device (that operation runs to its end). 0; -EINVAL for a device
 * that is not the bound one or the one being bound; again: 0, the first
 * reason kept. */
int linuxdrm_quarantine_by_owner(struct linuxdrm_device *, const char *reason);
int linuxdrm_owner_lost(const struct linuxdrm_device *);
/* Owner-only reversible exclusion. Rejected client operations retain their
 * files/VMAs and may be retried after release; owner calls can still resume.
 * Success synchronously revokes existing client PTEs through platform.unmap;
 * live mappings without that hook refuse the hold with -EOPNOTSUPP. */
int linuxdrm_device_hold(struct linuxdrm_device *);
/* fx-nvops round A6 (retained power management, docs/design/
 * f7-family-nvidia-nv30.md section 33): the same exclusion for an owner
 * whose own kernel views (linuxdrm_bo_vmap of objects it keeps pinned)
 * stay across it. `views` is the count the owner accounts for; any other
 * live view (a client's, a present's) still refuses with -EBUSY. The owner
 * proves its views unused and revokes their CPU pages itself. */
int linuxdrm_device_hold_views(struct linuxdrm_device *, unsigned views);
int linuxdrm_device_release(struct linuxdrm_device *);
int linuxdrm_device_held(const struct linuxdrm_device *);
/* fx-nvops round A6: kernel/irq/pm.c suspend_device_irqs/resume_device_irqs
 * for the device's one action (flags only, any context, never enters the
 * module). While suspended the action is neither dispatched (interrupt or
 * polled) nor its thread run. suspend: 0, -EINVAL for a device that is not
 * the bound one, -EBUSY while a threaded handler is still queued (Linux's
 * synchronize_irq would wait for it; nothing is changed), 0 also without a
 * requested action. resume: 0 (also when not suspended or freed meanwhile). */
int linuxdrm_irq_suspend(struct linuxdrm_device *);
int linuxdrm_irq_resume(struct linuxdrm_device *);
int linuxdrm_irq_suspended(const struct linuxdrm_device *);
/* Round 3 (doc 4.7): the interrupt callback of the device's line (the
 * platform's chain member calls it with interrupts disabled). Runs the
 * module's handler (request_irq/request_threaded_irq) in an interrupt
 * frame: 1 when it claimed the interrupt (IRQ_HANDLED or IRQ_WAKE_THREAD),
 * 0 otherwise (not attached, freed, disabled, quarantined, or IRQ_NONE).
 * Never sleeps; a BUG in the handler quarantines the device and answers 0.
 * The thread half of a threaded handler and the irq_work it queued run
 * after it, outside the interrupt (irq work at its end, as
 * kernel/irq_work.c's self-interrupt). linuxdrm_irq_thread drains a queued
 * threaded action in process context under the DRM reservation; the
 * kernel's real worker calls it. Wait steps can also drain the action
 * under that same reservation. */
int linuxdrm_irq_thread(struct linuxdrm_device *);
int linuxdrm_irq(struct linuxdrm_device *);
/* Round 3 (doc 4.4): the registered shrinkers (ttm_pool's) release up to
 * `pages` cached pages back to the platform; the pages freed. For the
 * kernel's memory-pressure path; one layer operation. */
unsigned long linuxdrm_shrink(unsigned long pages);

/* ---- round 4: client mappings and object views (doc 4.3, 12.7, 13.1) -----
 * linuxdrm_map is mmap(2) of the file at the GEM object's fake offset
 * (bytes rounded up to pages, at most 64 MiB, offset page-aligned) through
 * the driver's own file_operations.mmap (drm_gem_mmap: lookup, the
 * drm_vma_node_is_allowed check, the object's vm_ops), never executable.
 * *space is the address_space the platform's unmap hook names when TTM
 * revokes the object's mappings (drm_vma_node_unmap: the file's f_mapping,
 * offsets in bytes of the fake offset space). The mapping holds the file:
 * linuxdrm_close answers -EBUSY until every mapping of the file is
 * unmapped. linuxdrm_map_pages runs the module's fault handler
 * (ttm_bo_vm_fault) for pages [first, first + count) and reports each
 * frame: physical address, whether it is a page of the layer's page
 * service (ram) and the caching the page service applied to it (for ram
 * frames; what the pgprot asked otherwise). -EOPNOTSUPP when a frame is not
 * a layer page (a VRAM/BAR frame: lead decision D2), -EFAULT for SIGBUS,
 * -ENOMEM for OOM. linuxdrm_unmap is the vma's close (munmap). */
struct linuxdrm_mapping;
struct linuxdrm_map_page {
    linuxdrm_u64 frame;
    int caching;                       /* LINUXDRM_CACHING_* */
    int ram;                           /* a page of the layer's page service */
    int valid;
};
int linuxdrm_map(struct linuxdrm_file *, linuxdrm_u64 offset, linuxdrm_u64 bytes, int writable,
                 struct linuxdrm_mapping **, const void **space);
int linuxdrm_map_pages(struct linuxdrm_mapping *, uint32_t first, uint32_t count, struct linuxdrm_map_page *);
int linuxdrm_unmap(struct linuxdrm_mapping *);
uint32_t linuxdrm_map_size(const struct linuxdrm_mapping *);   /* pages */
/* A kernel view of the object behind a file's handle (drm_gem_object_lookup
 * and drm_gem_vmap, the module's callback taking the reservation as in
 * v6.1.100: fx-nv30 amendment request 20), for PRESENT; release
 * with linuxdrm_bo_vunmap. -ENOENT for an unknown handle. */
struct linuxdrm_bo_view {
    const void *pixels;
    linuxdrm_u64 bytes;
    int iomem;
    void *priv[4];
};
int linuxdrm_bo_vmap(struct linuxdrm_file *, uint32_t handle, struct linuxdrm_bo_view *);
int linuxdrm_bo_vunmap(struct linuxdrm_file *, struct linuxdrm_bo_view *);
/* Both release entry points: 0 clears the view; an error keeps its record.
 * A held device returns -EBUSY without entering the driver; retry after release.
 * After an unwound driver callback the view must not be retried or freed
 * without an owner stop proof: the callback may have partly run. */
int linuxdrm_bo_vunmap_checked(struct linuxdrm_file *, struct linuxdrm_bo_view *);
/* fx-gpuhist round 25 (lead decision 2): a reference to a file's GEM object
 * held across requests, as a framebuffer holds its objects in Linux v6.1.100
 * (drm_gem_framebuffer_helper.c drm_gem_fb_init_with_funcs: the handle is
 * looked up once at creation, drm_gem_object_lookup taking the reference;
 * drm_gem_fb_destroy: drm_gem_object_put), so a later DRM_IOCTL_GEM_CLOSE of
 * the handle leaves the object alive until the holder drops it. The pointer
 * is the Linux side's struct drm_gem_object (incomplete here, as struct
 * drm_file above): the module's own code uses it inside its layer
 * operations, the CiukiOS side only passes it on.
 * linuxdrm_bo_hold: 0 with *object; -ENOENT for an unknown handle (the
 * answer of drm_gem_fb_init_with_funcs), -EIO for a quarantined device or a
 * lost owner, -EBUSY while the device is held for the firmware (as
 * linuxdrm_bo_vmap), -EINVAL without a file. linuxdrm_bo_put drops the reference
 * (drm_gem_object_put: the module's free when it was the last one) as one
 * operation of the file's device, before linuxdrm_close of that file; on a
 * quarantined device it enters nothing and the reference stays with the
 * retained module (every object of a quarantined module stays for the
 * boot): the caller forgets the pointer in every case. linuxdrm_bo_size is
 * the object's size (fixed for its life). linuxdrm_bo_vmap_object is
 * linuxdrm_bo_vmap of a held object (the view takes its own reference,
 * released by linuxdrm_bo_vunmap). linuxdrm_stats.bo_holds_ciuki counts the
 * references held. */
struct drm_gem_object;
int linuxdrm_bo_hold(struct linuxdrm_file *, uint32_t handle, struct drm_gem_object **);
void linuxdrm_bo_put(struct linuxdrm_file *, struct drm_gem_object *);
linuxdrm_u64 linuxdrm_bo_size(const struct drm_gem_object *);
int linuxdrm_bo_vmap_object(struct linuxdrm_file *, struct drm_gem_object *, struct linuxdrm_bo_view *);

/* ---- round 4: the mode provider's seam (doc 13.2; PROVIDER modules) -----
 * The CiukiOS owner of a PROVIDER module sets modes as Linux's fbdev
 * emulation does, through an in-kernel DRM client (drivers/gpu/drm/
 * drm_client.c, drm_client_modeset.c, unchanged): linuxdrm_kms_open
 * registers it (-EACCES for OBJECTS or non-KMS modules, -EOPNOTSUPP without
 * dumb buffers); linuxdrm_kms_output probes connector `index` (the
 * module's detect and get_modes: drm_helper_probe_single_connector_modes)
 * and reports its status and up to `max` modes; linuxdrm_kms_set picks the
 * outputs and modes for width x height (drm_client_modeset_probe), creates
 * one XRGB8888 scanout framebuffer from a dumb buffer
 * (drm_client_framebuffer_create) and commits (drm_client_modeset_commit),
 * returning the scanout's kernel view; linuxdrm_kms_off turns the outputs
 * off (drm_client_modeset_dpms); linuxdrm_kms_suspend/resume save and
 * restore the whole display state around a DOS session's VGA ownership
 * (drm_mode_config_helper_suspend/resume, doc 4.8). */
struct linuxdrm_kms;
struct linuxdrm_kms_mode {
    uint32_t clock;                    /* kHz */
    uint16_t hdisplay, hsync_start, hsync_end, htotal;
    uint16_t vdisplay, vsync_start, vsync_end, vtotal;
    uint32_t flags, type, vrefresh;
    char name[32];
};
struct linuxdrm_kms_output {
    uint32_t connector_id, connector_type;
    uint32_t status;                   /* 1 connected, 2 disconnected, 3 unknown (drm_connector_status) */
    uint32_t modes;                    /* modes the probe found (also beyond max) */
    uint32_t width_mm, height_mm;
    char name[32];
};
int linuxdrm_kms_open(struct linuxdrm_device *, struct linuxdrm_kms **);
void linuxdrm_kms_close(struct linuxdrm_kms *);
int linuxdrm_kms_output(struct linuxdrm_kms *, uint32_t index, struct linuxdrm_kms_output *,
                        struct linuxdrm_kms_mode *modes, uint32_t max);
int linuxdrm_kms_set(struct linuxdrm_kms *, uint32_t width, uint32_t height, void **pixels, uint32_t *pitch);
int linuxdrm_kms_off(struct linuxdrm_kms *);
int linuxdrm_kms_suspend(struct linuxdrm_device *);
int linuxdrm_kms_resume(struct linuxdrm_device *);

struct linuxdrm_stats {
    linuxdrm_u64 operations, ioctls, opens, closes, polls;
    linuxdrm_u64 allocations_live, bytes_live, allocation_failures;
    uint32_t bugs, warns, hangs, records, records_dropped;
    uint32_t files_open, quarantined;
    char last_bug[64];
    /* round 3 (appended): page service, interrupts, firmware */
    uint32_t pages_live, pages_peak, page_refusals, runs_live;
    uint32_t vmaps_live, ioremaps_live;
    linuxdrm_u64 interrupts, interrupts_handled, interrupts_polled;
    uint32_t irq_mode;                  /* LINUXDRM_IRQ_* of the bound device */
    uint32_t firmware_loaded, firmware_refused;
    /* round 4 (appended): KMS */
    uint32_t kms_policy, kms_refused, kms_hotplugs, kms_commits, kms_restores;
    /* round 5 (appended): the verifier sync service (linuxdrm_vsync) */
    uint32_t syncs, sync_refused;
    linuxdrm_u64 sync_wait_ns;
    /* round 6 (appended, N7): write-combining requests left write-back (no
     * PAT), cache write-backs before requests with such pages AGP-bound */
    uint32_t caching_kept_wb, agp_coherence_flushes;
    /* round 6 (appended, D20): owner quarantines, client requests refused by them */
    uint32_t owner_lost, owner_lost_refusals;
    /* fx-i915 round 8 (appended): user-memory pins (pin_user_pages_fast) */
    uint32_t user_pins_ciuki;
    /* fx-i915 round 9 (appended): runs a WC/UC view changed (PAT), user
     * releases (exit) and invalidations run */
    uint32_t caching_converted_ciuki, user_releases_ciuki, user_invalidations_ciuki;
    /* fx-gpuhist round 25 (appended): object references held (linuxdrm_bo_hold) */
    uint32_t bo_holds_ciuki;
    /* Explicit I2C device/driver binding; clients counts registrations. */
    uint32_t i2c_clients, i2c_probes, i2c_probe_failures;
};
#define LINUXDRM_IRQ_NONE      0u      /* no handler requested */
#define LINUXDRM_IRQ_INTERRUPT 1u      /* attached to the owner's line */
#define LINUXDRM_IRQ_POLLED    2u      /* no proven route: run at wait steps and polls */
/* Process-wide counters of the layer, plus the device's (may be NULL). */
void linuxdrm_get_stats(const struct linuxdrm_device *, struct linuxdrm_stats *);

/* ---- round 5: the verifier sync service (doc 14.2; fx-nv30 amendments 6
 * and 10, lead decision D5) ------------------------------------------------
 * A module whose kernel verifies command streams (a CiukiOS verifier built
 * from the upstream command definitions, D5) and must read GPU memory that
 * verified commands earlier in the same submission wrote has the verified
 * prefix executed and the engines idle before the read. Called from the
 * module's own code inside a layer operation (its ioctl), never from an
 * interrupt: queue_prefix queues the verified words not yet queued, up to
 * `word` of `range`, and returns a fence that signals when they completed
 * (a reference the layer drops), NULL when nothing was queued, or an
 * ERR_PTR; engines_idle (may be NULL) answers 0 when the engines the
 * prefix used are idle, -EBUSY while they are not, another -errno to stop.
 * The layer waits on the fence (dma_fence_wait_timeout, uninterruptible,
 * timeout_ms: 1..LINUXDRM_UNBOUNDED_WAIT_MS) and then polls engines_idle at
 * its wait steps within the same bound. 0 when both are done; an expired
 * bound is a hung wait: the device is quarantined and the operation
 * unwinds with -ETIMEDOUT (the caller never sees the return); -EIO when the
 * device is already quarantined; -EINVAL for a bad record or outside an
 * operation; queue_prefix's, the fence's or engines_idle's own error. */
struct dma_fence;
struct linuxdrm_vsync {
    void *ctx;
    struct dma_fence *(*queue_prefix)(void *ctx, uint32_t range, uint32_t word);
    int (*engines_idle)(void *ctx);
};
int linuxdrm_vsync(const struct linuxdrm_vsync *, uint32_t range, uint32_t word, unsigned timeout_ms);
/* Module unload's shared-layer retained-reference scan (KM10.7). */
unsigned linuxdrm_layer_references(uint32_t lo, uint32_t hi);

#endif
