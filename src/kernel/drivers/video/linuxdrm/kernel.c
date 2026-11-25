/* SPDX-License-Identifier: GPL-2.0-only
 * fx-gpuplat round 4: the kernel's side of the shared Linux DRM layer's
 * page service and of client mappings (docs/design/gpu-platform-complete.md
 * 12.1, 13.1). A normal kernel file, linked with the layer by the
 * first module lane, whose platform record takes these hooks
 * (linuxdrm_kernel_vm_hooks) and whose owner record takes the mapping hooks
 * (linuxdrm_kernel_owner_hooks); allocation, clock, log, interrupts and
 * firmware stay the lane's (12.1).
 *
 * Page service: page runs are PMM runs (pmm_alloc_contig, or
 * pmm_alloc_dma_run below 16 MiB for GFP_DMA), claimed MM_DMA, zeroed,
 * never reclaimed by the pager; set_caching is vmm_direct_caching (every
 * alias of a page has one memory type: the direct map changes, splitting
 * a 4 MiB page in every directory, and WC is PAT index 1, mtrr.c); vmap is
 * vmm_vmap with the pages' direct-map type (never a mixed alias, whatever
 * the caller asked); ram_bytes is the PMM's usable RAM; unmap is the
 * adapter's revoke.
 *
 * Client mappings (lead decision D2): a MAP becomes a device area of the
 * calling process (ua_map_shared with ua_shared.fault): pages are the
 * object's frames with their memory type, never executable (maximum =
 * the MAP's protection; the area is never pinned). A revoke makes pages
 * absent (ua_revoke_shared); the next access faults in the frame the
 * module's fault handler gives now, under the DRM service reservation
 * (w32_render3d_locked); the last reference of the area (munmap, process
 * exit) releases the adapter's record under the same reservation. */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/mm.h>
#include <ciuki/process.h>
#include <ciuki/uaddr.h>
#include "../render3d.h"
#include "adapter.h"
#include "linuxdrm.h"

#define K_MAX_RUN_PAGES 1024u     /* ttm_pool's largest order on i686 (MAX_ORDER 11 -> 4 MiB) */

/* ---- page service --------------------------------------------------------- */
static void *k_run_alloc(void *ctx, uint32_t pages, uint32_t limit, uint32_t *bus)
{
    (void)ctx;
    if (!pages || pages > K_MAX_RUN_PAGES) return NULL;
    uint32_t p = limit < 0x01000000u ? pmm_alloc_dma_run(pages, 1) : pmm_alloc_contig(pages);
    if (!p) return NULL;
    uint64_t end = (uint64_t)p + (uint64_t)pages * PAGE_SIZE;
    /* Below the device's mask, in the direct map, write-back everywhere. */
    if (end - 1 > limit || !vmm_cache_alias_ok(p, pages * PAGE_SIZE, 0)) {
        for (uint32_t i = 0; i < pages; i++) pmm_free(p + i * PAGE_SIZE);
        return NULL;
    }
    for (uint32_t i = 0; i < pages; i++) {
        uint32_t pte = vmm_kernel_pte((uint32_t)(uintptr_t)P2V(p + i * PAGE_SIZE));
        if ((pte & ~0xFFFu) != p + i * PAGE_SIZE || (pte & (PTE_P | PTE_W)) != (PTE_P | PTE_W)) {
            for (uint32_t k = 0; k < pages; k++) pmm_free(p + k * PAGE_SIZE);
            return NULL;
        }
    }
    mm_claim(p, pages, MM_DMA);
    memset(P2V(p), 0, (size_t)pages * PAGE_SIZE);
    *bus = p;
    return P2V(p);
}

static void k_run_free(void *ctx, void *virt, uint32_t bus, uint32_t pages)
{
    (void)ctx; (void)virt;
    for (uint32_t i = 0; i < pages; i++) mm_free(bus + i * PAGE_SIZE, MM_DMA);
}

static int k_set_caching(void *ctx, void *virt, uint32_t bus, uint32_t pages, int caching)
{
    (void)ctx; (void)virt;
    return vmm_direct_caching(bus, pages, vmm_cache_pte(caching));
}

static void *k_vmap(void *ctx, void *const *pages, const uint32_t *bus, uint32_t count, int caching)
{
    (void)ctx; (void)pages; (void)caching;
    if (!count) return NULL;
    /* The pages' own type (set_caching applied it, or it failed and they
     * stayed write-back): one type for every alias. */
    uint32_t cache = vmm_kernel_pte((uint32_t)(uintptr_t)P2V(bus[0])) & (PTE_PCD | PTE_PWT);
    return vmm_vmap(bus, count, cache);
}

static void k_vunmap(void *ctx, void *mapping, uint32_t count) { (void)ctx; vmm_vunmap(mapping, count); }

static linuxdrm_u64 k_ram_bytes(void *ctx) { (void)ctx; return (linuxdrm_u64)pmm_total_usable() * PAGE_SIZE; }

static void k_unmap(void *ctx, const void *space, linuxdrm_u64 offset, linuxdrm_u64 bytes)
{
    (void)ctx;
    linuxdrm_ciuki_revoke(space, offset, bytes);
}

void linuxdrm_kernel_vm_hooks(struct linuxdrm_platform *p)
{
    p->dma_alloc_run = k_run_alloc;
    p->dma_free_run = k_run_free;
    p->set_caching = k_set_caching;
    p->vmap = k_vmap;
    p->vunmap = k_vunmap;
    p->ram_bytes = k_ram_bytes;
    p->unmap = k_unmap;
}

/* ---- client mappings ---------------------------------------------------------- */
struct kmap {
    struct linuxdrm_ciuki_map *map;
    struct uaddr *u;
    uint32_t base, pages;
    uint32_t refs;            /* ua_shared references: extents and faults in flight */
    bool published;           /* ua_map_shared returned: the record is the owner's */
};

static uint32_t frame_bits(uint32_t frame)
{
    if (!(frame & LINUXDRM_CIUKI_FRAME_VALID)) return 0;
    return (frame & ~0xFFFu) | vmm_cache_pte((int)(frame & LINUXDRM_CIUKI_FRAME_CACHING));
}

static void k_retain(void *object)
{
    struct kmap *k = object;
    __atomic_add_fetch(&k->refs, 1, __ATOMIC_ACQ_REL);
}

static int k_released(void *arg)
{
    struct kmap *k = arg;
    linuxdrm_ciuki_map_released(k->map);
    kfree(k);
    return 0;
}

static void k_release(void *object)
{
    struct kmap *k = object;
    if (__atomic_sub_fetch(&k->refs, 1, __ATOMIC_ACQ_REL)) return;
    /* An unpublished area's last reference (ua_map_shared failed) belongs
     * to k_map_client, which frees it. */
    if (k->published) (void)w32_render3d_locked(k_released, k);
}

static uint32_t k_page(void *object, uint32_t index)
{
    struct kmap *k = object;
    return frame_bits(linuxdrm_ciuki_map_frame(k->map, index));
}

struct kfault { struct kmap *k; uint32_t index, frame; };
static int k_fault_locked(void *arg)
{
    struct kfault *f = arg;
    uint32_t frame;
    int e = linuxdrm_ciuki_fault(f->k->map, f->index, &frame);
    if (!e) f->frame = frame_bits(frame);
    return e;
}
static int k_fault(void *object, uint32_t index, uint32_t *frame)
{
    struct kfault f = { object, index, 0 };
    int e = w32_render3d_locked(k_fault_locked, &f);
    *frame = f.frame;
    return e;
}

static int k_map_client(void *ctx, struct linuxdrm_ciuki_map *m, uint32_t pages, uint32_t prot, uint32_t *address,
                        void **cookie)
{
    (void)ctx;
    struct process *p = proc_current();
    if (!p || !p->memory || !pages || pages > (64u << 20) / PAGE_SIZE) return -EINVAL;
    struct kmap *k = kzalloc(sizeof(*k));
    if (!k) return -ENOMEM;
    k->map = m;
    k->u = p->memory;
    k->pages = pages;
    const struct ua_shared shared = { .object = k, .retain = k_retain, .release = k_release, .page = k_page,
                                      .fault = k_fault };
    int32_t base = ua_map_shared(p->memory, pages * PAGE_SIZE, prot, prot, &shared);
    if (base < 0) { kfree(k); return base; }
    k->base = (uint32_t)base;
    k->published = true;
    *address = (uint32_t)base;
    *cookie = k;
    return 0;
}

static void k_revoke_client(void *ctx, void *cookie, uint32_t first, uint32_t count)
{
    (void)ctx;
    struct kmap *k = cookie;
    (void)ua_revoke_shared(k->u, k->base + first * PAGE_SIZE, count * PAGE_SIZE, k);
}

static int k_unmap_client(void *ctx, void *cookie)
{
    (void)ctx;
    struct kmap *k = cookie;
    struct process *p = proc_current();
    if (!p || p->memory != k->u) return -EINVAL;   /* UNMAP runs in the mapping's process */
    return ua_munmap(k->u, k->base, k->pages * PAGE_SIZE);
}

void linuxdrm_kernel_owner_hooks(struct linuxdrm_ciuki_owner *o)
{
    o->map_client = k_map_client;
    o->revoke_client = k_revoke_client;
    o->unmap_client = k_unmap_client;
}
