/* SPDX-License-Identifier: GPL-2.0-only
 * fx-gpuplat round 3: the AGP seam of the shared Linux DRM layer
 * (docs/design/gpu-platform-complete.md section 4.6).
 *
 * The upstream agp_* API of include/linux/agp_backend.h (v6.1.100,
 * vendored unchanged), which ttm_agp_backend.c and radeon_agp.c call,
 * implemented over the bridge seam of linuxdrm.h (struct linuxdrm_agp;
 * the kernel: the agpgart port's ciuki_agp_* entry points, which run
 * drivers/char/agp/backend.c and generic.c of the same release). Semantics
 * of drivers/char/agp (v6.1.100):
 *  - agp_backend_acquire: NULL while the bridge is held (backend.c,
 *    atomic agp_in_use); agp_backend_release drops it;
 *  - agp_find_bridge: the bridge when one is up, without acquiring it
 *    (agp_generic_find_bridge);
 *  - agp_allocate_memory with type >= AGP_USER_TYPES (the only types the
 *    TTM backend and radeon use): agp_generic_alloc_user, an object with
 *    page_count page slots that the caller fills, page_count 0; refused
 *    beyond the bridge's max_memory_agp; other types are refused here
 *    (they allocate pages inside the agpgart driver: the classic DRI1
 *    ports keep using ciuki_agp_drm_* for those);
 *  - agp_bind_memory: -EINVAL for NULL or a bound object; the port's
 *    insert_memory enters the pages at pg_start; agp_unbind_memory:
 *    -EINVAL when not bound; agp_free_memory unbinds a bound object first.
 * CiukiOS difference: the port writes back the CPU caches at every bind
 * whatever is_flushed says (flush_agp_cache, asm/agp.h), as for its
 * classic users. Round 6 (lead decision N7): TT pages are write-combined
 * through PAT as set_pages_array_wc makes them (the kernel platform's
 * set_caching); on a CPU without PAT they stay write-back, and while such
 * pages are bound ldrm_agp_coherence writes the CPU caches back before
 * each request of a client (whose stores the device must then see). */
#include "port.h"
#include <linux/agp_backend.h>
#include <asm/agp.h>

struct agp_bridge_data { int acquired; uint32_t max_pages, current_pages, bound_pages, coherence_flushes; };
/* An object and the number of page slots it was created with. */
struct ldrm_agp_memory { struct agp_memory m; size_t capacity; };
static struct agp_bridge_data bridge;

/* x86 TTM may ioremap the acquired bridge aperture (not a device BAR).
 * Do not admit arbitrary physical memory or an unowned bridge. */
int ldrm_agp_aperture(u64 address, size_t bytes)
{
    const struct linuxdrm_agp *a = ldrm.platform ? ldrm.platform->agp : NULL;
    struct linuxdrm_agp_info info;
    if (!bridge.acquired || !a || !bytes || a->info(a->ctx, &info) || info.cant_use_aperture) return 0;
    return address >= info.aperture_base && bytes <= info.aperture_bytes &&
           address - info.aperture_base <= info.aperture_bytes - bytes;
}

struct agp_bridge_data *agp_bridge = &bridge;
LIST_HEAD(agp_bridges);

static const struct linuxdrm_agp *seam(void)
{
    return ldrm.platform ? ldrm.platform->agp : NULL;
}

static struct agp_bridge_data *find_bridge(struct pci_dev *pdev)
{
    (void)pdev;
    const struct linuxdrm_agp *a = seam();
    struct linuxdrm_agp_info info;
    if (!a || a->info(a->ctx, &info)) return NULL;
    return &bridge;
}
struct agp_bridge_data *(*agp_find_bridge)(struct pci_dev *) = find_bridge;

struct agp_bridge_data *agp_backend_acquire(struct pci_dev *pdev)
{
    (void)pdev;
    const struct linuxdrm_agp *a = seam();
    if (!a || bridge.acquired || a->acquire(a->ctx)) return NULL;
    bridge.acquired = 1;
    return &bridge;
}

void agp_backend_release(struct agp_bridge_data *b)
{
    const struct linuxdrm_agp *a = seam();
    if (b != &bridge || !bridge.acquired || !a) return;
    a->release(a->ctx);
    bridge.acquired = 0;
}

/* drivers/char/agp/backend.c agp_copy_info: info->device is the bridge's
 * PCI function (bridge->dev); radeon_agp_head_info reads its vendor and
 * device for the host-bridge quirk table (radeon_agp.c 210-211, 275-284).
 * Round 5 (fx-r300 D17): the function the platform's seam reports, with no
 * subsystem ids (a quirk keyed by a subsystem does not match: the upstream
 * default mode applies). */
static struct pci_dev host_bridge;

int agp_copy_info(struct agp_bridge_data *b, struct agp_kern_info *info)
{
    const struct linuxdrm_agp *a = seam();
    struct linuxdrm_agp_info i;
    memset(info, 0, sizeof(*info));
    if (!b || !a || a->info(a->ctx, &i)) { info->chipset = NOT_SUPPORTED; return -EIO; }
    info->version.major = (u16)i.version_major;
    info->version.minor = (u16)i.version_minor;
    info->chipset = SUPPORTED;
    info->mode = i.mode;
    info->aper_base = i.aperture_base;
    info->aper_size = i.aperture_bytes >> 20;     /* backend.c: in MiB */
    info->max_memory = (int)i.max_memory_pages;
    info->current_memory = (int)i.current_memory_pages;
    info->cant_use_aperture = i.cant_use_aperture != 0;
    info->page_mask = ~0UL;
    memset(&host_bridge, 0, sizeof(host_bridge));
    host_bridge.vendor = i.vendor;
    host_bridge.device = i.device;
    host_bridge.class = PCI_CLASS_BRIDGE_HOST << 8;
    host_bridge.hdr_type = 0;
    info->device = &host_bridge;
    bridge.max_pages = i.max_memory_pages;
    bridge.current_pages = i.current_memory_pages;
    return 0;
}

void agp_enable(struct agp_bridge_data *b, u32 mode)
{
    const struct linuxdrm_agp *a = seam();
    if (b != &bridge || !a) return;
    if (a->enable(a->ctx, mode)) ldrm_record("[linuxdrm] agp_enable 0x%x failed", mode);
}

struct agp_memory *agp_allocate_memory(struct agp_bridge_data *b, size_t page_count, u32 type)
{
    const struct linuxdrm_agp *a = seam();
    struct linuxdrm_agp_info info;
    uint32_t handle = 0;
    if (!b || !a) return NULL;
    if (type < AGP_USER_TYPES) {
        ldrm_record("[linuxdrm] agp_allocate_memory type %u refused: only user types", type);
        return NULL;
    }
    /* generic.c agp_allocate_memory: the bridge's limit first. */
    if (a->info(a->ctx, &info) || info.current_memory_pages + page_count > info.max_memory_pages ||
        info.current_memory_pages + page_count < page_count) return NULL;
    struct ldrm_agp_memory *lm = ldrm_kmalloc(sizeof(*lm), GFP_KERNEL | __GFP_ZERO);
    if (!lm) return NULL;
    struct agp_memory *m = &lm->m;
    lm->capacity = page_count;
    m->pages = page_count ? ldrm_kmalloc(page_count * sizeof(struct page *), GFP_KERNEL | __GFP_ZERO) : NULL;
    if ((page_count && !m->pages) ||
        a->alloc(a->ctx, (uint32_t)page_count, type == AGP_USER_CACHED_MEMORY, &handle)) {
        ldrm_kfree(m->pages);
        ldrm_kfree(lm);
        return NULL;
    }
    m->bridge = b;
    m->key = (int)handle;
    m->type = type;
    m->page_count = 0;                         /* agp_generic_alloc_user */
    m->num_scratch_pages = (int)((page_count + 1023) / 1024);
    INIT_LIST_HEAD(&m->mapped_list);
    return m;
}

int agp_bind_memory(struct agp_memory *m, off_t pg_start)
{
    const struct linuxdrm_agp *a = seam();
    if (!m || m->is_bound || !a) return -EINVAL;
    if (m->page_count > container_of(m, struct ldrm_agp_memory, m)->capacity) BUG();  /* slots overrun */
    uint32_t *bus = m->page_count ? ldrm_kmalloc(m->page_count * sizeof(uint32_t), GFP_KERNEL) : NULL;
    if (m->page_count && !bus) return -ENOMEM;
    for (size_t i = 0; i < m->page_count; i++) {
        if (!m->pages[i]) { ldrm_kfree(bus); return -EINVAL; }
        bus[i] = (uint32_t)m->pages[i]->bus_ciuki;
    }
    int ret = a->bind(a->ctx, (uint32_t)m->key, (uint32_t)pg_start, bus, (uint32_t)m->page_count);
    ldrm_kfree(bus);
    if (ret) return ret;
    m->is_flushed = true;
    m->is_bound = true;
    m->pg_start = pg_start;
    bridge.bound_pages += (uint32_t)m->page_count;
    return 0;
}

int agp_unbind_memory(struct agp_memory *m)
{
    const struct linuxdrm_agp *a = seam();
    if (!m || !a) return -EINVAL;
    if (!m->is_bound) return -EINVAL;
    int ret = a->unbind(a->ctx, (uint32_t)m->key);
    if (ret) return ret;
    m->is_bound = false;
    m->pg_start = 0;
    bridge.bound_pages -= (uint32_t)m->page_count;
    return 0;
}

void agp_free_memory(struct agp_memory *m)
{
    const struct linuxdrm_agp *a = seam();
    if (!m) return;
    if (m->is_bound && agp_unbind_memory(m)) {
        /* generic.c: "agp_free_memory: unbind failed" keeps the object. */
        ldrm_record("[linuxdrm] agp_free_memory: unbind failed, object kept");
        return;
    }
    if (a) a->free(a->ctx, (uint32_t)m->key);
    ldrm_kfree(m->pages);
    ldrm_kfree(container_of(m, struct ldrm_agp_memory, m));
}

/* asm/agp.h flush_agp_cache(): wbinvd through the port. */
void ldrm_agp_flush(void)
{
    const struct linuxdrm_agp *a = seam();
    if (a && a->flush && a->flush(a->ctx)) ldrm_record("[linuxdrm] flush_agp_cache: no AGP bridge");
}

/* Round 6 (N7): before a client's request, when write-combining was
 * unavailable (no PAT) and write-back pages are bound in the aperture: the
 * caches written back, so the client's stores through its write-back
 * mapping reach memory before the device can read them (the AGP aperture
 * is not snooped). Kernel-side stores into bound pages remain the module's
 * flush_agp_cache, as on Linux (doc 12.4). */
void ldrm_agp_coherence(void)
{
    if (!bridge.bound_pages || !ldrm_mem_kept_wb()) return;
    ldrm_agp_flush();
    bridge.coherence_flushes++;
}

uint32_t ldrm_agp_coherence_flushes(void) { return bridge.coherence_flushes; }

/* A module that kept the bridge at unbind: released with a record (the
 * classic users of the same port must be able to acquire it). */
void ldrm_agp_unbind(void)
{
    if (!bridge.acquired) return;
    ldrm_record("[linuxdrm] unbind: AGP bridge still acquired, released");
    agp_backend_release(&bridge);
}
