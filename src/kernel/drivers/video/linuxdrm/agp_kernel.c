/* SPDX-License-Identifier: GPL-2.0-only
 * fx-r300 round 8 (owner decision 2026-11-25 15:32: AGP on by default for
 * the R300/R4xx module, CiukiOS radeon.agpmode=0; a listed layer change for
 * fx-gpuplat's review, docs/design/f7-family-radeon-r300.md 16.3): the
 * kernel platform's AGP seam (linuxdrm.h struct linuxdrm_agp; doc
 * gpu-platform-complete.md 12.4, which kernel.h left to "the first AGP
 * module lane") over the agpgart port (include/ciuki/agp.h), as 12.4 has
 * it:
 *  - acquire, release, info, enable: ciuki_agp_drm_* (drm_agpsupport.c's
 *    drm_legacy_agp_* on the port's drm_device: the ownership a classic
 *    DRI1 user takes the same way, so the two never hold the bridge
 *    together; the second acquire answers -EBUSY and radeon takes the PCI
 *    GART, radeon_agp_head_acquire -> radeon_agp_disable);
 *  - alloc, bind, unbind, free: ciuki_agp_user_* (generic.c's
 *    AGP_USER_(CACHED_)MEMORY objects over the caller's pages, pinned while
 *    bound; the port writes the CPU caches back at every bind);
 *  - flush: ciuki_agp_flush (asm/agp.h flush_agp_cache, wbinvd).
 * Bring-up: the bridge is brought up at the first request of a whole
 * module, with the active device's owner function as the requester (the PCI
 * registry function at the owner's bus/slot/function with its IDs, as
 * irq_kernel.c's default route finds it), as savage3d_owner.c brings it up
 * for its first client: ciuki_agp_bringup (the chipset drivers' probes),
 * then ciuki_agp_set_master (Linux's driver load: pci_enable_device, upstream
 * bridges first, and pci_set_master). The port never retries a failed
 * bring-up (no AGP chipset driver, a requester without the AGP capability):
 * every request then answers -ENODEV and upstream radeon takes the PCI GART
 * (radeon_agp_head_init NULL -> radeon_agp_init -ENODEV -> radeon_agp_disable).
 * cant_use_aperture: 1. CiukiOS reaches TT pages through the kernel's linear
 * map (write-combined through PAT, lead decision N7), never through the
 * aperture: the layer's ioremap serves only the owner's BARs. Linux's x86
 * chipset drivers report 0, and TTM would then ioremap the aperture
 * (radeon_ttm_io_mem_reserve: is_iomem = !cant_use_aperture), which the
 * layer refuses (radeon then falls back to the PCI GART through
 * radeon_device_init's retry). */
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#include <ciuki/agp.h>
#include <ciuki/registry.h>
#include "linuxdrm.h"
#include "agp_kernel.h"

#define LDK_AGP_PAGE 4096u

static struct {
    bool up, failed;
    uint32_t bringups, bringup_refusals, no_requester, masters;
    const char *reason;
} ka = {.reason = "not_started"};

/* The requester: the active device's owner function in the PCI registry. */
static const struct pci_func *requester(void)
{
    const struct linuxdrm_owner *o = linuxdrm_owner_of(linuxdrm_active());
    if (!o) return NULL;
    for (unsigned i = 0, n = pci_count(); i < n; i++) {
        const struct pci_func *c = pci_get(i);
        if (c && c->bus == o->bus && c->dev == o->slot && c->fn == o->function && c->vendor == o->vendor &&
            c->device == o->device)
            return c;
    }
    return NULL;
}

static int up(void)
{
    if (ka.up) return 0;
    if (ka.failed) return -ENODEV;
    if (!ciuki_agp_bringup || !ciuki_agp_drm_acquire || !ciuki_agp_drm_release || !ciuki_agp_drm_info ||
        !ciuki_agp_drm_enable || !ciuki_agp_user_alloc || !ciuki_agp_user_bind || !ciuki_agp_user_unbind ||
        !ciuki_agp_user_free || !ciuki_agp_flush) {
        ka.failed = true;
        ka.reason = "no_port";
        klog("[linuxdrm] agp seam: no agpgart port linked, PCI GART");
        return -ENODEV;
    }
    const struct pci_func *f = requester();
    if (!f) { ka.no_requester++; return -ENODEV; }          /* not now: no whole module is being bound */
    struct ciuki_agp_pci r = {.bus = f->bus, .dev = f->dev, .fn = f->fn, .header_type = f->header_type,
        .vendor = f->vendor, .device = f->device, .sub_vendor = f->sub_vendor, .sub_device = f->sub_device,
        .class_code = f->class_code, .subclass = f->subclass, .prog_if = f->prog_if, .revision = f->revision};
    for (unsigned i = 0; i < 6; i++) r.bar[i] = f->bar[i];
    struct ciuki_agp_status status = {0};
    ka.bringups++;
    int e = ciuki_agp_bringup(&r, &status);
    ka.reason = status.reason ? status.reason : (e ? "bringup" : "up");
    if (e) {
        ka.failed = true;
        ka.bringup_refusals++;
        klog("[linuxdrm] agp seam: bring-up for %04x:%04x refused (%s, error %d): PCI GART", f->vendor, f->device,
             ka.reason, e);
        return -ENODEV;
    }
    if (ciuki_agp_set_master && !ciuki_agp_set_master()) ka.masters++;
    ka.up = true;
    klog("[linuxdrm] agp seam: bridge %04x:%04x (%s) up for %04x:%04x, AGP %u.%u status %08x aperture %08x+%u",
         status.vendor, status.device, status.chipset ? status.chipset : "?", f->vendor, f->device, status.major,
         status.minor, status.mode, status.aperture_base, status.aperture_bytes);
    return 0;
}

static int ka_acquire(void *ctx) { (void)ctx; int e = up(); return e ? e : ciuki_agp_drm_acquire(); }
static void ka_release(void *ctx) { (void)ctx; if (ka.up) (void)ciuki_agp_drm_release(); }
static int ka_info(void *ctx, struct linuxdrm_agp_info *out)
{
    (void)ctx;
    struct ciuki_agp_info i;
    int e = up();
    if (!e) e = ciuki_agp_drm_info(&i);
    if (e) return e;
    *out = (struct linuxdrm_agp_info){.mode = i.mode, .aperture_base = i.aperture_base,
        .aperture_bytes = i.aperture_bytes, .max_memory_pages = i.memory_allowed / LDK_AGP_PAGE,
        .current_memory_pages = i.memory_used / LDK_AGP_PAGE, .vendor = i.bridge_vendor, .device = i.bridge_device,
        .version_major = i.version_major, .version_minor = i.version_minor, .cant_use_aperture = 1};
    return 0;
}
static int ka_enable(void *ctx, uint32_t mode) { (void)ctx; return ka.up ? ciuki_agp_drm_enable(mode) : -ENODEV; }
static int ka_alloc(void *ctx, uint32_t pages, int cached, uint32_t *handle)
{ (void)ctx; return ka.up ? ciuki_agp_user_alloc(pages, cached != 0, handle) : -ENODEV; }
static int ka_bind(void *ctx, uint32_t handle, uint32_t pg_start, const uint32_t *bus, uint32_t pages)
{ (void)ctx; return ka.up ? ciuki_agp_user_bind(handle, pg_start, bus, pages) : -ENODEV; }
static int ka_unbind(void *ctx, uint32_t handle) { (void)ctx; return ka.up ? ciuki_agp_user_unbind(handle) : -ENODEV; }
static void ka_free(void *ctx, uint32_t handle) { (void)ctx; if (ka.up) (void)ciuki_agp_user_free(handle); }
static int ka_flush(void *ctx) { (void)ctx; return ka.up ? ciuki_agp_flush() : -ENODEV; }

const struct linuxdrm_agp linuxdrm_kernel_agp = {
    .ctx = NULL, .acquire = ka_acquire, .release = ka_release, .info = ka_info, .enable = ka_enable,
    .alloc = ka_alloc, .bind = ka_bind, .unbind = ka_unbind, .free = ka_free, .flush = ka_flush,
};

void linuxdrm_kernel_agp_stats(struct linuxdrm_kernel_agp_stats *out)
{
    *out = (struct linuxdrm_kernel_agp_stats){.bringups = ka.bringups, .bringup_refusals = ka.bringup_refusals,
        .no_requester = ka.no_requester, .masters = ka.masters, .up = ka.up, .reason = ka.reason};
}
