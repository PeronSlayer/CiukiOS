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
 * Round 9: cant_use_aperture=0, as Linux x86. The layer admits ioremap of
 * the acquired bridge's aperture through the platform's freeable device
 * mappings (radeon_ttm_io_mem_reserve: is_iomem = !cant_use_aperture). */
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#include <ciuki/agp.h>
#include <ciuki/registry.h>
#include "linuxdrm.h"
#include "agp_kernel.h"

#define LDK_AGP_PAGE 4096u

static struct {
    bool up, failed;
    const struct pci_func *requester;
    struct linuxdrm_kernel_agp_binding *explicit_holder;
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

static int up_for(const struct pci_func *bound)
{
    if (ka.up) {
        const struct pci_func *f = bound ? bound : requester();
        return f == ka.requester ? 0 : f ? -EBUSY : -ENODEV;
    }
    if (ka.failed) return -ENODEV;
    if (!ciuki_agp_bringup || !ciuki_agp_drm_acquire || !ciuki_agp_drm_release || !ciuki_agp_drm_info ||
        !ciuki_agp_drm_enable || !ciuki_agp_user_alloc || !ciuki_agp_user_bind || !ciuki_agp_user_unbind ||
        !ciuki_agp_user_free || !ciuki_agp_flush) {
        ka.failed = true;
        ka.reason = "no_port";
        klog("[linuxdrm] agp seam: no agpgart port linked, PCI GART");
        return -ENODEV;
    }
    const struct pci_func *f = bound ? bound : requester();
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
    ka.requester = f;
    ka.up = true;
    klog("[linuxdrm] agp seam: bridge %04x:%04x (%s) up for %04x:%04x, AGP %u.%u status %08x aperture %08x+%u",
         status.vendor, status.device, status.chipset ? status.chipset : "?", f->vendor, f->device, status.major,
         status.minor, status.mode, status.aperture_base, status.aperture_bytes);
    return 0;
}

static int ka_acquire(void *ctx)
{ (void)ctx; if (ka.explicit_holder) return -EBUSY; int e = up_for(NULL); return e ? e : ciuki_agp_drm_acquire(); }
static void ka_release(void *ctx) { (void)ctx; if (ka.up && !ka.explicit_holder) (void)ciuki_agp_drm_release(); }
static int read_info(struct linuxdrm_agp_info *out)
{
    if (!out) return -EINVAL;
    struct ciuki_agp_info i;
    int e = ciuki_agp_drm_info(&i);
    if (e) return e;
    *out = (struct linuxdrm_agp_info){.mode = i.mode, .aperture_base = i.aperture_base,
        .aperture_bytes = i.aperture_bytes, .max_memory_pages = i.memory_allowed / LDK_AGP_PAGE,
        .current_memory_pages = i.memory_used / LDK_AGP_PAGE, .vendor = i.bridge_vendor, .device = i.bridge_device,
        .version_major = i.version_major, .version_minor = i.version_minor, .cant_use_aperture = 0};
    return 0;
}
static int ka_info(void *ctx, struct linuxdrm_agp_info *out)
{ (void)ctx; int e = up_for(NULL); return e ? e : read_info(out); }
static int ka_enable(void *ctx, uint32_t mode) { (void)ctx; return ka.explicit_holder ? -EBUSY : ka.up ? ciuki_agp_drm_enable(mode) : -ENODEV; }
static int ka_alloc(void *ctx, uint32_t pages, int cached, uint32_t *handle)
{ (void)ctx; return ka.explicit_holder ? -EBUSY : ka.up ? ciuki_agp_user_alloc(pages, cached != 0, handle) : -ENODEV; }
static int ka_bind(void *ctx, uint32_t handle, uint32_t pg_start, const uint32_t *bus, uint32_t pages)
{ (void)ctx; return ka.explicit_holder ? -EBUSY : ka.up ? ciuki_agp_user_bind(handle, pg_start, bus, pages) : -ENODEV; }
static int ka_unbind(void *ctx, uint32_t handle) { (void)ctx; return ka.explicit_holder ? -EBUSY : ka.up ? ciuki_agp_user_unbind(handle) : -ENODEV; }
static void ka_free(void *ctx, uint32_t handle) { (void)ctx; if (ka.up && !ka.explicit_holder) (void)ciuki_agp_user_free(handle); }
static int ka_flush(void *ctx) { (void)ctx; return ka.explicit_holder ? -EBUSY : ka.up ? ciuki_agp_flush() : -ENODEV; }

const struct linuxdrm_agp linuxdrm_kernel_agp = {
    .ctx = NULL, .acquire = ka_acquire, .release = ka_release, .info = ka_info, .enable = ka_enable,
    .alloc = ka_alloc, .bind = ka_bind, .unbind = ka_unbind, .free = ka_free, .flush = ka_flush,
};

void linuxdrm_kernel_agp_stats(struct linuxdrm_kernel_agp_stats *out)
{
    *out = (struct linuxdrm_kernel_agp_stats){.bringups = ka.bringups, .bringup_refusals = ka.bringup_refusals,
        .no_requester = ka.no_requester, .masters = ka.masters, .up = ka.up, .reason = ka.reason};
}

/* Explicit consumers use a stable registry function and their own acquisition
 * token. No v6.1 active-device lookup occurs on this path. Serialized by the
 * display owner's presenter, as the existing default seam is. */
static int kb_live(struct linuxdrm_kernel_agp_binding *b)
{
    if (!b || !b->requester) return -ENODEV;
    if (b->error) return b->error;
    return b->acquired && ka.explicit_holder == b ? 0 : -ENODEV;
}
static int kb_acquire(void *ctx)
{
    struct linuxdrm_kernel_agp_binding *b = ctx;
    if (b->error) return b->error;
    if (b->acquired || ka.explicit_holder) return -EBUSY;
    int e = up_for(b->requester);
    if (!e) e = ciuki_agp_drm_acquire();
    if (!e) { b->acquired = true; ka.explicit_holder = b; }
    return e;
}
static void kb_release(void *ctx)
{
    struct linuxdrm_kernel_agp_binding *b = ctx;
    if (kb_live(b)) return;
    int e = ciuki_agp_drm_release();
    if (e) b->error = e;
    else { b->acquired = false; ka.explicit_holder = NULL; }
}
static int kb_info(void *ctx, struct linuxdrm_agp_info *out)
{
    struct linuxdrm_kernel_agp_binding *b = ctx;
    if (!out) return -EINVAL;
    if (b->error) return b->error;
    int e = up_for(b->requester);
    return e ? e : read_info(out);
}
static int kb_enable(void *ctx, uint32_t mode)
{ int e = kb_live(ctx); return e ? e : ciuki_agp_drm_enable(mode); }
static int kb_alloc(void *ctx, uint32_t pages, int cached, uint32_t *handle)
{ int e = kb_live(ctx); return e ? e : ciuki_agp_user_alloc(pages, cached != 0, handle); }
static int kb_bind(void *ctx, uint32_t handle, uint32_t start, const uint32_t *bus, uint32_t pages)
{ int e = kb_live(ctx); return e ? e : ciuki_agp_user_bind(handle, start, bus, pages); }
static int kb_unbind(void *ctx, uint32_t handle)
{ int e = kb_live(ctx); return e ? e : ciuki_agp_user_unbind(handle); }
static void kb_free(void *ctx, uint32_t handle)
{
    struct linuxdrm_kernel_agp_binding *b = ctx;
    if (kb_live(b)) return;
    int e = ciuki_agp_user_free(handle);
    if (e) b->error = e;
}
static int kb_flush(void *ctx)
{ int e = kb_live(ctx); return e ? e : ciuki_agp_flush(); }

int linuxdrm_kernel_agp_bind(const struct pci_func *f, struct linuxdrm_kernel_agp_binding *b)
{
    if (!f || !b) return -EINVAL;
    if (b->acquired || b->error) return -EBUSY; /* never erase retained ownership */
    const struct pci_func *found = NULL;
    for (unsigned i = 0, n = pci_count(); i < n; i++) {
        const struct pci_func *p = pci_get(i);
        if (p && p->bus == f->bus && p->dev == f->dev && p->fn == f->fn && p->vendor == f->vendor &&
            p->device == f->device) { found = p; break; }
    }
    if (!found) return -ENODEV;
    *b = (struct linuxdrm_kernel_agp_binding){.requester = found,
        .ops = {.ctx = b, .acquire = kb_acquire, .release = kb_release, .info = kb_info, .enable = kb_enable,
            .alloc = kb_alloc, .bind = kb_bind, .unbind = kb_unbind, .free = kb_free, .flush = kb_flush}};
    return 0;
}

int linuxdrm_kernel_agp_unbind(struct linuxdrm_kernel_agp_binding *b)
{
    if (!b) return -EINVAL;
    if (b->acquired || b->error || ka.explicit_holder == b) return -EBUSY;
    *b = (struct linuxdrm_kernel_agp_binding){0};
    return 0;
}

unsigned linuxdrm_kernel_agp_references(uint32_t lo, uint32_t hi)
{
    uint32_t holder = (uint32_t)(uintptr_t)ka.explicit_holder;
    return holder && holder >= lo && holder < hi;
}
