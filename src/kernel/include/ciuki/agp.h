/* SPDX-License-Identifier: GPL-2.0-only
 * fx-agpport: AGP GART, the Linux v6.1.100 agpgart core and chipset
 * backends ported whole (third_party/linux-agpgart, docs/validation/
 * fx-agpport.md). Two halves:
 *
 *  - the seam (drivers/agp/linux_port.c, linked with the unmodified Linux
 *    sources into one object): bring-up through the original pci_driver
 *    probes, and the DRM AGP calls of drivers/gpu/drm/drm_agpsupport.c that
 *    libdrm's drmAgpAcquire/Enable/Alloc/Bind/Unbind/Free/Release reach on
 *    Linux. Graphics drivers call these exactly where the X.Org DDX or the
 *    Linux DRM module call libdrm/DRM.
 *  - the platform (drivers/agpgart.c in the kernel, a modelled chipset in
 *    host tests): PCI configuration cycles, physical pages, the CPU cache
 *    write-back, MMIO mappings, MSRs, time and the log.
 *
 * Every seam entry point is weak: a kernel or fixture without the port
 * sees NULL and keeps the local-memory path. A failed bring-up disables
 * AGP for the boot; it never retries and never blocks. */
#ifndef CIUKI_AGP_H
#define CIUKI_AGP_H
#include <stdint.h>
#include "ckm_export.h"   /* fx-kmod K2: CKM_EXPORT, any include path */
#include <stddef.h>
#include <stdbool.h>
#include <stdarg.h>

/* One PCI function as the CiukiOS inventory records it. */
struct ciuki_agp_pci {
    uint8_t bus, dev, fn, header_type;
    uint16_t vendor, device, sub_vendor, sub_device;
    uint8_t class_code, subclass, prog_if, revision;
    uint32_t bar[6];
};

struct ciuki_agp_platform {
    void *ctx;
    unsigned (*pci_count)(void *ctx);
    bool (*pci_get)(void *ctx, unsigned index, struct ciuki_agp_pci *out);
    /* Configuration mechanism #1 cycles of 1, 2 or 4 bytes. */
    uint32_t (*cfg_read)(void *ctx, uint8_t bus, uint8_t devfn, uint16_t where, unsigned bytes);
    void (*cfg_write)(void *ctx, uint8_t bus, uint8_t devfn, uint16_t where, unsigned bytes, uint32_t value);
    /* Physically contiguous pages below 4 GiB, zeroed when asked; 0 = none. */
    uint32_t (*alloc_pages)(void *ctx, unsigned count, bool zero);
    void (*free_pages)(void *ctx, uint32_t phys, unsigned count);
    void *(*phys_to_virt)(void *ctx, uint32_t phys);
    uint32_t (*virt_to_phys)(void *ctx, const volatile void *virt);
    /* Zeroed kernel heap of any size; free accepts NULL. */
    void *(*alloc)(void *ctx, size_t bytes);
    void (*free)(void *ctx, void *p);
    /* asm/agp.h flush_agp_cache(): wbinvd on the uniprocessor kernel. */
    void (*flush_caches)(void *ctx);
    void *(*ioremap)(void *ctx, uint32_t phys, uint32_t bytes);
    void (*iounmap)(void *ctx, void *virt, uint32_t bytes);
    uint64_t (*rdmsr)(void *ctx, uint32_t msr);
    void (*wrmsr)(void *ctx, uint32_t msr, uint64_t value);
    uint64_t (*now_us)(void *ctx);
    void (*delay_us)(void *ctx, unsigned us);
    uint32_t (*total_pages)(void *ctx);
    /* CiukiOS resource ownership of the aperture window; 0 = granted. */
    int (*claim_aperture)(void *ctx, uint32_t base, uint32_t bytes);
    void (*release_aperture)(void *ctx);
    /* fx-bootmap: the port's PCI device and bus tables (about 13 KB), a zeroed
     * NORMAL page run taken by the first scan and kept for the boot, never
     * image storage in the boot map. NULL: the port falls back to alloc. */
    void *(*storage)(void *ctx, size_t bytes);
    int (*vformat)(char *buf, size_t size, const char *fmt, va_list ap);
    void (*log)(void *ctx, const char *line);
    /* fx-gq3b, optional: pages the device may read through the GART (the
     * GATT, the scratch page, every bound page) are pinned for as long as a
     * GATT entry or the bridge's ATTBASE names them, so no other path can
     * free or recycle them under an in-flight fetch (the kernel: the page
     * descriptor pin that pmm_free refuses with a panic record). The seam
     * unpins only on its own unbind/free/shutdown, after the owner's idle
     * proof. Pages outside the platform's RAM are ignored. */
    void (*pin_pages)(void *ctx, uint32_t phys, unsigned count);
    void (*unpin_pages)(void *ctx, uint32_t phys, unsigned count);
};

struct ciuki_agp_status {
    bool up;
    const char *reason;            /* "up", or why AGP is disabled */
    const char *chipset;           /* upstream chipset name (intel_agp_chipsets, via_agp_device_ids...) */
    uint16_t vendor, device;       /* host bridge */
    uint32_t aperture_base;        /* bus address (pci_bus_address BAR 0) */
    uint32_t aperture_bytes;
    uint32_t gatt_phys, gatt_entries;
    uint32_t mode;                 /* bridge AGP status (agp_kern_info.mode) */
    uint32_t max_pages;            /* agp_find_max */
    unsigned major, minor;         /* AGP version of the bridge */
};
struct ciuki_agp_info {            /* drm_agp_info (include/uapi/drm/drm.h) */
    uint32_t mode, aperture_base, aperture_bytes, memory_allowed, memory_used;
    uint16_t bridge_vendor, bridge_device;
    unsigned version_major, version_minor;
    /* fx-i740 round 4: the requester's own AGP status register (PCI_AGP_STATUS
     * of the bound function, as agp_collect_device_status reads it); 0 when it
     * has no AGP capability. drm_agp_info has no such field: CiukiOS addition. */
    uint32_t device_mode;
};
struct ciuki_agp_stats {
    uint64_t allocs, frees, binds, unbinds, bound_pages, flushes, tlb_flushes, errors;
    uint32_t command_bridge, command_device;  /* AGP command registers after enable */
    uint32_t pinned_pages;                    /* fx-gq3b: pages pinned for the device now */
};

/* Seam (drivers/agp/linux_port.c). The platform comes from
 * ciuki_agp_platform_get(): the kernel's drivers/agpgart.c or a fixture. */
const struct ciuki_agp_platform *ciuki_agp_platform_get(void) __attribute__((weak));
CKM_EXPORT int ciuki_agp_bringup(const struct ciuki_agp_pci *requester, struct ciuki_agp_status *out) __attribute__((weak));
void ciuki_agp_status_get(struct ciuki_agp_status *out) __attribute__((weak));
CKM_EXPORT void ciuki_agp_disable(const char *reason) __attribute__((weak));
void ciuki_agp_shutdown(void) __attribute__((weak));
/* drm_agpsupport.c, as reached by libdrm's drmAgp* calls. */
CKM_EXPORT int ciuki_agp_drm_acquire(void) __attribute__((weak));
CKM_EXPORT int ciuki_agp_drm_release(void) __attribute__((weak));
CKM_EXPORT int ciuki_agp_drm_info(struct ciuki_agp_info *out) __attribute__((weak));
/* AGPIOC_INFO's read-only bridge snapshot, including current allocations.
 * Unlike the DRM ioctl it needs no acquire (X queries before acquire). */
CKM_EXPORT int ciuki_agp_gart_info(struct ciuki_agp_info *out) __attribute__((weak));
CKM_EXPORT int ciuki_agp_drm_enable(uint32_t mode) __attribute__((weak));
CKM_EXPORT int ciuki_agp_drm_alloc(uint32_t bytes, uint32_t *handle) __attribute__((weak));
/* drm_agp_buffer.type/physical, forwarded to the same agpgart bridge.
 * i81x: 0 normal, 1 local dcache, 2 physically contiguous cursor (one or
 * four pages). Outputs are published only on success. No second GTT. */
CKM_EXPORT int ciuki_agp_drm_alloc_typed(uint32_t bytes, uint32_t type, uint32_t *handle,
                                      uint32_t *physical) __attribute__((weak));
CKM_EXPORT int ciuki_agp_drm_bind(uint32_t handle, uint32_t offset, uint32_t *bus) __attribute__((weak));
CKM_EXPORT int ciuki_agp_drm_unbind(uint32_t handle) __attribute__((weak));
CKM_EXPORT int ciuki_agp_drm_free(uint32_t handle) __attribute__((weak));
/* The requester's driver load on Linux v6.1.100: drm_pci.c
 * drm_legacy_get_pci_dev -> pci_enable_device (pci.c
 * pci_enable_device_flags, which first runs pci_enable_bridge on every
 * upstream bridge: decode bits of its open windows and bus mastering), then
 * savage_drv.c savage_driver_load -> pci_set_master on the requester
 * (fx-savageagp: the upstream-bridge part was missing). */
CKM_EXPORT int ciuki_agp_set_master(void) __attribute__((weak));
/* fx-q3cpu round 6: the same driver load for a requester without AGP (the
 * agp=0 boot, or a bring-up that failed): pci_enable_device (upstream
 * bridges first) and pci_set_master on the given function, enumerating the
 * PCI functions if no bring-up did; no chipset probe, GATT or aperture.
 * Record: [pci] master device= command= bridge= bridge_command= agp=. */
CKM_EXPORT int ciuki_agp_pci_master(const struct ciuki_agp_pci *requester) __attribute__((weak));
/* fx-savageagp: 0 when the handle's pages may be fetched by the device now:
 * bound in the GATT, pinned, and no CPU write since the last cache
 * write-back; -ENODEV/-EINVAL/-EIO otherwise. Called before every command
 * buffer of a client with an AGP texture heap. */
CKM_EXPORT int ciuki_agp_ready(uint32_t handle) __attribute__((weak));
/* Kernel upload path: CPU writes into bound pages, then one write-back of
 * the CPU caches before the device may read them (asm/agp.h
 * flush_agp_cache; Linux keeps these pages uncached instead). */
CKM_EXPORT int ciuki_agp_write(uint32_t handle, uint32_t offset, const void *data, uint32_t bytes) __attribute__((weak));
CKM_EXPORT int ciuki_agp_read(uint32_t handle, uint32_t offset, void *data, uint32_t bytes) __attribute__((weak));
void ciuki_agp_stats_get(struct ciuki_agp_stats *out) __attribute__((weak));
/* fx-gpuplat round 3: AGP_USER_MEMORY objects whose pages the caller owns,
 * for the shared Linux DRM layer's AGP seam (linuxdrm.h struct
 * linuxdrm_agp: ttm_agp_backend.c, radeon_agp.c). Need the bridge acquired
 * through ciuki_agp_drm_acquire. alloc: generic.c agp_allocate_memory with
 * AGP_USER_(CACHED_)MEMORY, `pages` slots, a handle (never a drm_agp_mem
 * handle); bind: the physical addresses enter the GATT at page pg_start
 * (agp_bind_memory, CPU caches written back first, pages pinned while
 * bound); unbind/free: as agp_unbind_memory/agp_free_memory, the caller's
 * pages are never freed. flush: flush_agp_cache() (wbinvd), for CPU writes
 * into bound pages after the bind. */
int ciuki_agp_user_alloc(uint32_t pages, bool cached, uint32_t *handle) __attribute__((weak));
int ciuki_agp_user_bind(uint32_t handle, uint32_t pg_start, const uint32_t *phys, uint32_t pages) __attribute__((weak));
int ciuki_agp_user_unbind(uint32_t handle) __attribute__((weak));
int ciuki_agp_user_free(uint32_t handle) __attribute__((weak));
int ciuki_agp_flush(void) __attribute__((weak));
/* fx-legacydrm round 6 (docs/design/mesa-drm-port.md L.12.5): an
 * integrated i810/i815 graphics device as the requester, as the Linux i810
 * DRM gets its ring, buffers and planes from agpgart memory bound by
 * intel-gtt.c's i81x_gtt_driver. Called by its display owner before
 * ciuki_agp_bringup: the GTT entries [first, first + entries) agpgart may
 * clear and bind (after the firmware framebuffer's last entry, before the
 * 2D owner's private pages). The firmware's table stays the GTT
 * (PGETBL_CTL is never rewritten, disabled or freed); the aperture is the
 * device's own BAR, already the display owner's (no claim); a bind outside
 * the range is refused. 0 = recorded; -EINVAL for an empty or misaligned
 * range; -EBUSY once a bring-up ran. */
int ciuki_agp_i81x_range(uint32_t first, uint32_t entries) __attribute__((weak));
#endif
