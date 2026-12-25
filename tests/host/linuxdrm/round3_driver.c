/* SPDX-License-Identifier: GPL-2.0-only
 * fx-gpuplat round 3, host tests only: Linux 6.1 test modules written
 * against the upstream TTM, DMA, AGP, IRQ, vblank and firmware APIs and
 * compiled against the shared layer's headers exactly as a whole module is
 * (tests/host/test_linuxdrm.py links them with combine_module).
 *
 * - "ciukittm": a TTM driver as radeon/nouveau/vmwgfx are written: one
 *   ttm_device with the layer's pool, a VRAM range manager over the
 *   owner's reserved 3D heap inside BAR 0 (io_mem_reserve: BAR 0 +
 *   vram_first + offset), a TT range manager with a PCI-GART-like table
 *   the move callback fills from ttm_tt->dma_address (ttm_sg_tt_init), the
 *   system manager; CPU moves (ttm_bo_move_memcpy) to and from VRAM;
 *   evict_flags VRAM -> TT -> SYSTEM. Variants: use_dma_alloc (the pool's
 *   dma_alloc_attrs path) and AGP (ttm_agp_tt_create on the layer's agp_*).
 * - "ciukiirq": a KMS driver with one CRTC on a primary plane (round 4:
 *   the KMS object core's drmm_mode_config_init, drm_universal_plane_init
 *   and drm_crtc_init_with_planes; LINUXDRM_SVC_KMS with the OBJECTS
 *   policy of doc 13.2, as a module whose DDX is UMS), drm_vblank_init, a
 *   request_irq handler over a register model (status/enable/ack), fences
 *   signalled by the handler, a threaded variant, firmware requests.
 *
 * Each test is a function run as one layer operation (linuxdrm_call);
 * failures go to the host (ciuki_r3_fail) with the line. */
#include <ciuki_linuxdrm.h>
#include <linux/dma-fence.h>
#include <linux/dma-resv.h>
#include <linux/firmware.h>
#include <linux/agp_backend.h>
#include <asm/agp.h>
#include <linux/iosys-map.h>
#include <drm/drm_drv.h>
#include <drm/drm_device.h>
#include <drm/drm_file.h>
#include <drm/drm_vma_manager.h>
#include <drm/drm_gem.h>
#include <drm/drm_ioctl.h>
#include <drm/drm_managed.h>
#include <drm/drm_crtc.h>
#include <drm/drm_fourcc.h>
#include <drm/drm_mode_config.h>
#include <drm/drm_plane.h>
#include <drm/drm_vblank.h>
#include <drm/drm_vblank_work.h>
#include <drm/ttm/ttm_bo_api.h>
#include <drm/ttm/ttm_bo_driver.h>
#include <drm/ttm/ttm_device.h>
#include <drm/ttm/ttm_placement.h>
#include <drm/ttm/ttm_range_manager.h>
#include <drm/ttm/ttm_tt.h>
#include <drm/ttm/ttm_execbuf_util.h>
#include "port.h"
#include "round3_test.h"

void ciuki_r3_fail(const char *what, int line);
#define T(c) do { if (!(c)) { ciuki_r3_fail(#c, __LINE__); return -EINVAL; } } while (0)
#define TE(e) do { int __e = (e); if (__e) { ciuki_r3_fail(#e, __LINE__); return __e < 0 ? __e : -EINVAL; } } while (0)

/* Fixed-size resident files: the graphics module sees the same cached
 * page after dropping its pin. Cache removal and last fput drop only
 * their own references, including when a reader outlives the inode. */
int ciuki_r3_shmem(void *unused)
{
    (void)unused;
    struct file *file = shmem_file_setup("gem-test", 4 * PAGE_SIZE + 17, VM_NORESERVE);
    struct page *first = NULL, *again = NULL, *last = NULL;
    int ret = -ENOMEM;
    if (IS_ERR(file)) return PTR_ERR(file);
    struct address_space *m = file->f_mapping;
    T(PTR_ERR(shmem_read_mapping_page(NULL, 0)) == -EINVAL);
    T(file_inode(file)->i_mapping == m && m->host == file_inode(file));
    T(IS_ERR(shmem_read_mapping_page(m, 5)) && PTR_ERR(shmem_read_mapping_page(m, 5)) == -EINVAL);
    T(!find_lock_page(m, 0));
    first = shmem_read_mapping_page(m, 0);
    if (IS_ERR(first)) { ret = PTR_ERR(first); first = NULL; goto out; }
    T(ldrm_pfn_to_page(page_to_pfn(first)) == first);
    for (unsigned i = 0; i < PAGE_SIZE; i++) T(!((unsigned char *)page_address(first))[i]);
    memset(page_address(first), 0x7b, PAGE_SIZE);
    again = shmem_read_mapping_page(m, 0);
    if (IS_ERR(again)) { ret = PTR_ERR(again); again = NULL; goto out; }
    T(again == first && first->shmem_refs_ciuki == 3);
    put_page(again); again = NULL;
    struct writeback_control wbc = {.for_reclaim = 1};
    T(m->a_ops->writepage(first, &wbc) == AOP_WRITEPAGE_ACTIVATE);
    T(clear_page_dirty_for_io(first) && !clear_page_dirty_for_io(first));
    wbc.for_reclaim = 0;
    T(!m->a_ops->writepage(first, &wbc) && clear_page_dirty_for_io(first));
    T(m->a_ops->writepage(first, NULL) == -EINVAL);
    mapping_set_unevictable(m); T(m->unevictable_ciuki);
    mapping_clear_unevictable(m); T(!m->unevictable_ciuki);
    shmem_truncate_range(file_inode(file), 7, 12);
    T(((unsigned char *)page_address(first))[6] == 0x7b && !((unsigned char *)page_address(first))[7] &&
      !((unsigned char *)page_address(first))[12] && ((unsigned char *)page_address(first))[13] == 0x7b);
    shmem_truncate_range(file_inode(file), 0, PAGE_SIZE - 1);
    T(first->shmem_refs_ciuki == 1 && !find_lock_page(m, 0));
    again = shmem_read_mapping_page(m, 0);
    if (IS_ERR(again)) { ret = PTR_ERR(again); again = NULL; goto out; }
    T(again != first && !((unsigned char *)page_address(again))[6]);
    last = shmem_read_mapping_page(m, 4);
    if (IS_ERR(last)) { ret = PTR_ERR(last); last = NULL; goto out; }
    struct page *written = NULL;
    void *data = NULL;
    T(!m->a_ops->write_begin(file, m, 4 * PAGE_SIZE + 3, 14, &written, &data));
    T(written == last);
    memset((char *)page_address(written) + 3, 0x9c, 14);
    T(m->a_ops->write_end(file, m, 4 * PAGE_SIZE + 3, 14, 14, written, data) == 14);
    T(m->a_ops->write_begin(file, m, 4 * PAGE_SIZE + 17, 1, &written, &data) == -EINVAL);
    /* mm/truncate.c invalidate_mapping_pages (fx-h6land): only a clean page
     * that nobody else holds leaves the cache; a dirty page and the held
     * pages 0 and 4 stay, and an empty range or a NULL mapping drops nothing. */
    struct page *clean = shmem_read_mapping_page(m, 2), *kept = NULL;
    if (IS_ERR(clean)) { ret = PTR_ERR(clean); goto out; }
    memset(page_address(clean), 0x5a, PAGE_SIZE);
    put_page(clean); clean = NULL;
    kept = shmem_read_mapping_page(m, 3);
    if (IS_ERR(kept)) { ret = PTR_ERR(kept); goto out; }
    set_page_dirty(kept);
    put_page(kept); kept = NULL;
    T(!invalidate_mapping_pages(m, 3, 2) && !invalidate_mapping_pages(NULL, 0, 0));
    T(invalidate_mapping_pages(m, 0, (pgoff_t)-1) == 1);
    T(!find_lock_page(m, 2));
    kept = find_lock_page(m, 3);
    T(kept && kept->shmem_refs_ciuki == 2 && (kept->flags & LDRM_PAGE_DIRTY));
    put_page(kept); kept = NULL;
    T(again->shmem_refs_ciuki == 2 && last->shmem_refs_ciuki == 2);
    clean = shmem_read_mapping_page(m, 2);
    if (IS_ERR(clean)) { ret = PTR_ERR(clean); goto out; }
    T(!((unsigned char *)page_address(clean))[0]);
    put_page(clean); clean = NULL;
    get_file(file); fput(file);
    T(last->shmem_refs_ciuki == 2);
    fput(file); file = NULL;
    T(last->shmem_refs_ciuki == 1 && ((unsigned char *)page_address(last))[16] == 0x9c);
    T(first->shmem_refs_ciuki == 1 && ((unsigned char *)page_address(first))[13] == 0x7b);
    ret = 0;
out:
    if (file) fput(file);
    if (first) put_page(first);
    if (again) put_page(again);
    if (last) put_page(last);
    return ret;
}

/* ======================================================================
 * ciukittm
 * ==================================================================== */
#define GART_PAGES 1024u
struct r3_dev {
    struct drm_device drm;
    struct ttm_device bdev;
    const struct linuxdrm_owner *owner;
    dma_addr_t gart[GART_PAGES];
    struct agp_bridge_data *agp;
    struct agp_kern_info agp_info;
    enum ttm_caching tt_caching;
    unsigned moves, memcpy_moves, binds, unbinds, destroyed;
};
static struct r3_dev *r3;
struct r3_bo { struct ttm_buffer_object tbo; u32 tag; };

static struct ttm_tt *r3_tt_create(struct ttm_buffer_object *bo, uint32_t page_flags)
{
    if (r3->agp) return ttm_agp_tt_create(bo, r3->agp, page_flags);
    struct ttm_tt *tt = kzalloc(sizeof(*tt), GFP_KERNEL);
    if (!tt) return NULL;
    if (ttm_sg_tt_init(tt, bo, page_flags, r3->tt_caching)) { kfree(tt); return NULL; }
    return tt;
}

static void r3_tt_destroy(struct ttm_device *bdev, struct ttm_tt *tt)
{
    (void)bdev;
    if (r3->agp) { ttm_agp_destroy(tt); return; }
    ttm_tt_fini(tt);
    kfree(tt);
}

static const struct ttm_place place_vram = { .mem_type = TTM_PL_VRAM };
static const struct ttm_place place_tt = { .mem_type = TTM_PL_TT };
static const struct ttm_place place_sys = { .mem_type = TTM_PL_SYSTEM };
static struct ttm_placement placement_of(const struct ttm_place *p)
{
    struct ttm_placement pl = { 1, p, 1, p };
    return pl;
}

static void r3_evict_flags(struct ttm_buffer_object *bo, struct ttm_placement *placement)
{
    *placement = placement_of(bo->resource->mem_type == TTM_PL_VRAM ? &place_tt : &place_sys);
}

static int gart_bind(struct ttm_buffer_object *bo, struct ttm_resource *mem)
{
    struct ttm_tt *tt = bo->ttm;
    if (r3->agp) { r3->binds++; return ttm_agp_bind(tt, mem); }
    if (mem->start + tt->num_pages > GART_PAGES) return -EINVAL;
    for (u32 i = 0; i < tt->num_pages; i++) r3->gart[mem->start + i] = tt->dma_address[i];
    r3->binds++;
    return 0;
}

static void gart_unbind(struct ttm_buffer_object *bo, struct ttm_resource *mem)
{
    if (r3->agp) { ttm_agp_unbind(bo->ttm); r3->unbinds++; return; }
    for (u32 i = 0; i < mem->num_pages && mem->start + i < GART_PAGES; i++) r3->gart[mem->start + i] = 0;
    r3->unbinds++;
}

static int r3_move(struct ttm_buffer_object *bo, bool evict, struct ttm_operation_ctx *ctx,
                   struct ttm_resource *new_mem, struct ttm_place *hop)
{
    struct ttm_resource *old = bo->resource;
    int r;
    r3->moves++;
    if (new_mem->mem_type == TTM_PL_TT) {
        r = gart_bind(bo, new_mem);
        if (r) return r;
    }
    if (!old || (old->mem_type == TTM_PL_SYSTEM && !bo->ttm)) {
        ttm_bo_move_null(bo, new_mem);
        return 0;
    }
    if ((old->mem_type == TTM_PL_SYSTEM && new_mem->mem_type == TTM_PL_TT) ||
        (old->mem_type == TTM_PL_TT && new_mem->mem_type == TTM_PL_SYSTEM)) {
        if (old->mem_type == TTM_PL_TT) gart_unbind(bo, old);
        ttm_bo_move_null(bo, new_mem);
        return 0;
    }
    if (old->mem_type == TTM_PL_TT) gart_unbind(bo, old);
    r3->memcpy_moves++;
    return ttm_bo_move_memcpy(bo, ctx, new_mem);
}

static int r3_io_mem_reserve(struct ttm_device *bdev, struct ttm_resource *mem)
{
    if (mem->mem_type != TTM_PL_VRAM) return 0;
    mem->bus.offset = (u64)r3->owner->bar[0] + r3->owner->vram_first + ((u64)mem->start << PAGE_SHIFT);
    mem->bus.is_iomem = true;
    mem->bus.caching = ttm_write_combined;
    return 0;
}

static struct ttm_device_funcs r3_ttm_funcs = {
    .ttm_tt_create = r3_tt_create,
    .ttm_tt_destroy = r3_tt_destroy,
    .eviction_valuable = ttm_bo_eviction_valuable,
    .evict_flags = r3_evict_flags,
    .move = r3_move,
    .io_mem_reserve = r3_io_mem_reserve,
};

/* Round 6 (N7 test): files of the TTM/AGP device (drm_open, drm_ioctl). */
DEFINE_DRM_GEM_FOPS(r3_fops);
static const struct drm_driver r3_ttm_driver = {
    .driver_features = DRIVER_GEM | DRIVER_RENDER, .fops = &r3_fops,
    .name = "ciukittm", .desc = "round 3 TTM test", .date = "20261125",
};

static int r3_ttm_probe_mode(struct linuxdrm_device *ldev, const struct linuxdrm_owner *owner, bool dma_alloc,
                             bool agp)
{
    struct device *parent = linuxdrm_parent_device(ldev);
    struct r3_dev *d = devm_drm_dev_alloc(parent, &r3_ttm_driver, struct r3_dev, drm);
    if (IS_ERR(d)) return (int)PTR_ERR(d);
    r3 = d;
    d->owner = owner;
    d->tt_caching = ttm_cached;
    int ret = dma_set_mask_and_coherent(parent, DMA_BIT_MASK(32));
    if (ret) return ret;
    if (agp) {
        /* radeon_agp.c: find (or acquire, copy, release) the bridge, then
         * acquire it for the device and enable the mode. */
        d->agp = agp_find_bridge(NULL);
        if (!d->agp || !agp_backend_acquire(NULL)) return -ENODEV;
        agp_copy_info(d->agp, &d->agp_info);
        agp_enable(d->agp, (u32)d->agp_info.mode);
    }
    ret = ttm_device_init(&d->bdev, &r3_ttm_funcs, parent, d->drm.anon_inode->i_mapping,
                          d->drm.vma_offset_manager, dma_alloc, true);
    if (ret) return ret;
    ret = ttm_range_man_init(&d->bdev, TTM_PL_VRAM, false, owner->vram_bytes >> PAGE_SHIFT);
    if (!ret) ret = ttm_range_man_init(&d->bdev, TTM_PL_TT, true, GART_PAGES);
    if (!ret) ret = drm_dev_register(&d->drm, 0);
    return ret;
}

static void r3_ttm_remove(struct linuxdrm_device *ldev)
{
    drm_dev_unregister(linuxdrm_drm_device(ldev));
    ttm_range_man_fini(&r3->bdev, TTM_PL_TT);
    ttm_range_man_fini(&r3->bdev, TTM_PL_VRAM);
    ttm_device_fini(&r3->bdev);
    if (r3->agp) agp_backend_release(r3->agp);
}

static int r3_probe(struct linuxdrm_device *l, const struct linuxdrm_owner *o) { return r3_ttm_probe_mode(l, o, false, false); }
static int r3_probe_dma(struct linuxdrm_device *l, const struct linuxdrm_owner *o) { return r3_ttm_probe_mode(l, o, true, false); }
static int r3_probe_agp(struct linuxdrm_device *l, const struct linuxdrm_owner *o) { return r3_ttm_probe_mode(l, o, false, true); }

const struct linuxdrm_module ciuki_r3_ttm_module = {
    .name = "ciukittm", .family = 0x8003u, .driver = &r3_ttm_driver,
    .services = LINUXDRM_SVC_GEM | LINUXDRM_SVC_FENCE | LINUXDRM_SVC_TTM, .probe = r3_probe, .remove = r3_ttm_remove,
};
const struct linuxdrm_module ciuki_r3_ttm_dma_module = {
    .name = "ciukittm-dma", .family = 0x8003u, .driver = &r3_ttm_driver,
    .services = LINUXDRM_SVC_GEM | LINUXDRM_SVC_FENCE | LINUXDRM_SVC_TTM, .probe = r3_probe_dma,
    .remove = r3_ttm_remove,
};
const struct linuxdrm_module ciuki_r3_agp_module = {
    .name = "ciukittm-agp", .family = 0x8003u, .driver = &r3_ttm_driver,
    .services = LINUXDRM_SVC_GEM | LINUXDRM_SVC_FENCE | LINUXDRM_SVC_TTM | LINUXDRM_SVC_AGP, .probe = r3_probe_agp,
    .remove = r3_ttm_remove,
};

/* ---- buffer objects ------------------------------------------------------- */
static void r3_bo_destroy(struct ttm_buffer_object *tbo)
{
    struct r3_bo *bo = container_of(tbo, struct r3_bo, tbo);
    drm_gem_object_release(&tbo->base);
    kfree(bo);
    r3->destroyed++;
}

static struct r3_bo *bo_create(size_t bytes, const struct ttm_place *where, int *err)
{
    struct r3_bo *bo = kzalloc(sizeof(*bo), GFP_KERNEL);
    struct ttm_placement pl = placement_of(where);
    if (!bo) { *err = -ENOMEM; return NULL; }
    drm_gem_private_object_init(&r3->drm, &bo->tbo.base, PAGE_ALIGN(bytes));
    /* ttm_bo_init_validate frees the object through destroy on failure. */
    *err = ttm_bo_init_validate(&r3->bdev, &bo->tbo, ttm_bo_type_device, &pl, 0, false, NULL, NULL, r3_bo_destroy);
    return *err ? NULL : bo;
}

static int bo_validate(struct r3_bo *bo, const struct ttm_place *where)
{
    struct ttm_operation_ctx ctx = { .interruptible = false, .no_wait_gpu = false };
    struct ttm_placement pl = placement_of(where);
    int r = ttm_bo_reserve(&bo->tbo, false, false, NULL);
    if (r) return r;
    r = ttm_bo_validate(&bo->tbo, &pl, &ctx);
    ttm_bo_unreserve(&bo->tbo);
    return r;
}

/* Write (fill) or check a pattern through a kernel mapping of the whole BO. */
static int bo_pattern(struct r3_bo *bo, u32 seed, bool fill)
{
    struct ttm_bo_kmap_obj map;
    bool iomem;
    int r = ttm_bo_reserve(&bo->tbo, false, false, NULL);
    if (r) return r;
    r = ttm_bo_kmap(&bo->tbo, 0, bo->tbo.resource->num_pages, &map);
    if (!r) {
        u32 *v = ttm_kmap_obj_virtual(&map, &iomem);
        size_t words = (bo->tbo.resource->num_pages << PAGE_SHIFT) / 4;
        for (size_t i = 0; i < words && !r; i++) {
            if (fill) v[i] = seed + (u32)i;
            else if (v[i] != seed + (u32)i) r = -EIO;
        }
        ttm_bo_kunmap(&map);
    }
    ttm_bo_unreserve(&bo->tbo);
    return r;
}

static u64 vram_offset(struct r3_bo *bo) { return r3->owner->vram_first + ((u64)bo->tbo.resource->start << PAGE_SHIFT); }

int ciuki_r3_ttm_basic(void *arg)
{
    struct r3_ttm_report *rep = arg;
    int err;
    struct linuxdrm_stats st;
    linuxdrm_get_stats(NULL, &st);
    T(st.pages_live >= 1);                       /* ttm_global_init's dummy read page */
    /* A 3-page BO in SYSTEM: populated by the kernel map; the pool takes
     * order 1 then order 0 (ttm_pool_alloc), two runs. */
    struct r3_bo *a = bo_create(3 * PAGE_SIZE, &place_sys, &err);
    T(a && !err);
    TE(bo_pattern(a, 0x1000, true));
    T(a->tbo.ttm && a->tbo.ttm->num_pages == 3);
    rep->sys_vmapped = !(a->tbo.ttm->pages[1]->bus_ciuki == a->tbo.ttm->pages[0]->bus_ciuki + PAGE_SIZE &&
                         a->tbo.ttm->pages[2]->bus_ciuki == a->tbo.ttm->pages[0]->bus_ciuki + 2 * PAGE_SIZE);
    /* The pattern is in the pages themselves (through their linear addresses). */
    for (u32 p = 0; p < 3; p++) {
        u32 *w = page_address(a->tbo.ttm->pages[p]);
        T(w[0] == 0x1000 + p * (PAGE_SIZE / 4) && w[1023] == 0x1000 + p * (PAGE_SIZE / 4) + 1023);
    }
    /* SYSTEM -> TT: bound in the GART with the pool's DMA addresses. */
    TE(bo_validate(a, &place_tt));
    T(a->tbo.resource->mem_type == TTM_PL_TT);
    for (u32 p = 0; p < 3; p++) {
        T(a->tbo.ttm->dma_address[p] == a->tbo.ttm->pages[p]->bus_ciuki);
        T(r3->gart[a->tbo.resource->start + p] == a->tbo.ttm->dma_address[p]);
    }
    /* TT -> VRAM: a CPU copy into the BAR through ioremap of the owner's
     * mapping; the TT pages go back to the platform (cached pages are not
     * pooled, ttm_pool_select_type). */
    unsigned before = r3->memcpy_moves;
    TE(bo_validate(a, &place_vram));
    T(a->tbo.resource->mem_type == TTM_PL_VRAM && r3->memcpy_moves == before + 1);
    T(!a->tbo.ttm || !ttm_tt_is_populated(a->tbo.ttm));
    for (u32 p = 0; p < 3; p++) {
        const u32 *w = (const u32 *)((const char *)r3->owner->bar_map[0] + vram_offset(a) + p * PAGE_SIZE);
        T(w[0] == 0x1000 + p * (PAGE_SIZE / 4) && w[1023] == 0x1000 + p * (PAGE_SIZE / 4) + 1023);
    }
    TE(bo_pattern(a, 0x1000, false));             /* kmap of VRAM: the iomap path */
    rep->vram_offset = (u32)vram_offset(a);
    /* VRAM -> SYSTEM and back to TT keep the contents. */
    TE(bo_validate(a, &place_sys));
    TE(bo_pattern(a, 0x1000, false));
    TE(bo_validate(a, &place_tt));
    TE(bo_pattern(a, 0x1000, false));
    ttm_bo_put(&a->tbo);
    T(r3->destroyed >= 1);
    return 0;
}

/* VRAM pressure: the LRU object is evicted to TT with its contents; pinned
 * objects are not; a placement with no room and nothing evictable fails. */
int ciuki_r3_ttm_evict(void *arg)
{
    struct r3_ttm_report *rep = arg;
    unsigned vram_pages = r3->owner->vram_bytes >> PAGE_SHIFT, n = 0;
    struct r3_bo *bos[64];
    int err;
    u32 obj_pages = vram_pages / 4;
    for (n = 0; n < 4; n++) {
        bos[n] = bo_create((size_t)obj_pages << PAGE_SHIFT, &place_vram, &err);
        T(bos[n] && !err && bos[n]->tbo.resource->mem_type == TTM_PL_VRAM);
        TE(bo_pattern(bos[n], 0x20000 * (n + 1), true));
    }
    /* VRAM is full: a fifth object evicts the least recently used one. */
    struct r3_bo *extra = bo_create((size_t)obj_pages << PAGE_SHIFT, &place_vram, &err);
    T(extra && !err && extra->tbo.resource->mem_type == TTM_PL_VRAM);
    unsigned evicted = 0;
    for (unsigned i = 0; i < 4; i++) {
        if (bos[i]->tbo.resource->mem_type == TTM_PL_TT) {
            evicted++;
            TE(bo_pattern(bos[i], 0x20000 * (i + 1), false));
        } else T(bos[i]->tbo.resource->mem_type == TTM_PL_VRAM);
    }
    T(evicted == 1);
    rep->evicted = evicted;
    /* Pin everything in VRAM: no room, nothing evictable. */
    for (unsigned i = 0; i < 4; i++) {
        if (bos[i]->tbo.resource->mem_type != TTM_PL_VRAM) continue;
        TE(ttm_bo_reserve(&bos[i]->tbo, false, false, NULL)); ttm_bo_pin(&bos[i]->tbo); ttm_bo_unreserve(&bos[i]->tbo);
    }
    TE(ttm_bo_reserve(&extra->tbo, false, false, NULL)); ttm_bo_pin(&extra->tbo); ttm_bo_unreserve(&extra->tbo);
    struct r3_bo *none = bo_create(PAGE_SIZE, &place_vram, &err);
    T(!none && err == -ENOMEM);
    rep->pinned_refusal = err;
    for (unsigned i = 0; i < 4; i++) {
        if (!bos[i]->tbo.pin_count) continue;
        TE(ttm_bo_reserve(&bos[i]->tbo, false, false, NULL)); ttm_bo_unpin(&bos[i]->tbo); ttm_bo_unreserve(&bos[i]->tbo);
    }
    TE(ttm_bo_reserve(&extra->tbo, false, false, NULL)); ttm_bo_unpin(&extra->tbo); ttm_bo_unreserve(&extra->tbo);
    for (unsigned i = 0; i < 4; i++) ttm_bo_put(&bos[i]->tbo);
    ttm_bo_put(&extra->tbo);
    return 0;
}

/* Write-combined TT pages: the platform's caching hook, the pool keeps
 * them at free, the shrinker gives them back write-back. */
int ciuki_r3_ttm_wc(void *arg)
{
    struct r3_ttm_report *rep = arg;
    int err;
    struct linuxdrm_stats st0, st1, st2;
    linuxdrm_get_stats(NULL, &st0);
    r3->tt_caching = ttm_write_combined;
    struct r3_bo *bo = bo_create(8 * PAGE_SIZE, &place_tt, &err);
    T(bo && !err && bo->tbo.ttm && bo->tbo.ttm->caching == ttm_write_combined);
    TE(bo_pattern(bo, 0x777, true));
    TE(bo_pattern(bo, 0x777, false));
    ttm_bo_put(&bo->tbo);
    linuxdrm_get_stats(NULL, &st1);
    T(st1.pages_live == st0.pages_live + 8);    /* pooled (global_write_combined, ttm_pool_type_give) */
    r3->tt_caching = ttm_cached;
    rep->pooled = st1.pages_live - st0.pages_live;
    return 0;
    (void)st2;
}

/* The execbuf helpers, a fence-delayed destroy and ttm_bo_wait. */
static DEFINE_SPINLOCK(r3_fence_lock);
static const char *r3_fence_name(struct dma_fence *f) { return "ciukittm"; }
static const struct dma_fence_ops r3_fence_ops = { .get_driver_name = r3_fence_name, .get_timeline_name = r3_fence_name };
struct r3_fence { struct dma_fence base; u32 due; struct list_head node; };
static LIST_HEAD(r3_fences);
static u64 r3_fence_context;
static atomic64_t r3_fence_seqno;

static struct dma_fence *r3_fence_new(u32 steps)
{
    struct r3_fence *f = kzalloc(sizeof(*f), GFP_KERNEL);
    if (!f) return NULL;
    if (!r3_fence_context) r3_fence_context = dma_fence_context_alloc(1);
    dma_fence_init(&f->base, &r3_fence_ops, &r3_fence_lock, r3_fence_context, atomic64_inc_return(&r3_fence_seqno));
    f->due = steps;
    unsigned long fl;
    spin_lock_irqsave(&r3_fence_lock, fl);
    list_add_tail(&f->node, &r3_fences);
    spin_unlock_irqrestore(&r3_fence_lock, fl);
    return &f->base;
}

/* The "GPU" of the TTM test: called from the host's wait step. */
void ciuki_r3_ttm_gpu_step(void)
{
    struct r3_fence *f, *n;
    unsigned long fl;
    spin_lock_irqsave(&r3_fence_lock, fl);
    list_for_each_entry_safe(f, n, &r3_fences, node) {
        if (f->due && --f->due) continue;
        list_del_init(&f->node);
        dma_fence_signal_locked(&f->base);
    }
    spin_unlock_irqrestore(&r3_fence_lock, fl);
}

int ciuki_r3_ttm_execbuf(void *arg)
{
    struct r3_ttm_report *rep = arg;
    int err;
    struct r3_bo *a = bo_create(PAGE_SIZE, &place_tt, &err), *b = bo_create(2 * PAGE_SIZE, &place_vram, &err);
    T(a && b);
    struct ttm_validate_buffer va = { .bo = &a->tbo, .num_shared = 1 }, vb = { .bo = &b->tbo, .num_shared = 0 };
    struct ww_acquire_ctx ticket;
    LIST_HEAD(list);
    list_add_tail(&va.head, &list);
    list_add_tail(&vb.head, &list);
    TE(ttm_eu_reserve_buffers(&ticket, &list, false, NULL));
    T(dma_resv_is_locked(a->tbo.base.resv) && dma_resv_is_locked(b->tbo.base.resv));
    struct dma_fence *f = r3_fence_new(30);
    T(f);
    ttm_eu_fence_buffer_objects(&ticket, &list, f);     /* unreserves */
    T(!dma_resv_is_locked(a->tbo.base.resv) && !dma_resv_is_locked(b->tbo.base.resv));
    T(!dma_fence_is_signaled(f));
    /* ttm_bo_wait: bounded by the GPU's steps. */
    TE(ttm_bo_reserve(&b->tbo, false, false, NULL));
    T(ttm_bo_wait(&b->tbo, false, true) == -EBUSY);   /* no_wait */
    TE(ttm_bo_wait(&b->tbo, false, false));
    ttm_bo_unreserve(&b->tbo);
    T(dma_fence_is_signaled(f));
    dma_fence_put(f);
    /* A destroy with an unsignalled fence is delayed (ttm_bo_release's
     * ddestroy list), then completed by the device's delayed work once the
     * fence signals. */
    f = r3_fence_new(40);
    TE(dma_resv_lock(a->tbo.base.resv, NULL));
    TE(dma_resv_reserve_fences(a->tbo.base.resv, 1));
    dma_resv_add_fence(a->tbo.base.resv, f, DMA_RESV_USAGE_WRITE);
    dma_resv_unlock(a->tbo.base.resv);
    unsigned destroyed = r3->destroyed;
    ttm_bo_put(&a->tbo);
    rep->delayed_pending = r3->destroyed == destroyed;
    long left = dma_fence_wait_timeout(f, false, msecs_to_jiffies(1000));
    T(left > 0);
    dma_fence_put(f);
    /* The device's delayed work runs at wait steps; give it time. */
    for (unsigned i = 0; i < 200 && r3->destroyed == destroyed; i++) schedule_timeout_uninterruptible(1);
    T(r3->destroyed == destroyed + 1);
    ttm_bo_put(&b->tbo);
    return 0;
}

/* Pages from several runs: the kernel map goes through the platform's vmap
 * (the host aliases the same pages), writes land in the pages. */
int ciuki_r3_ttm_vmap(void *arg)
{
    struct r3_ttm_report *rep = arg;
    int err;
    struct r3_bo *bo = bo_create(8 * PAGE_SIZE, &place_sys, &err);
    T(bo && !err);
    TE(bo_pattern(bo, 0x4242, true));
    struct ttm_tt *tt = bo->tbo.ttm;
    unsigned runs = 1;
    for (u32 p = 1; p < tt->num_pages; p++) if (tt->pages[p]->run_ciuki != tt->pages[p - 1]->run_ciuki) runs++;
    rep->vmap_runs = runs;
    for (u32 p = 0; p < tt->num_pages; p++) {
        const u32 *w = page_address(tt->pages[p]);
        T(w[5] == 0x4242 + p * (PAGE_SIZE / 4) + 5);
    }
    /* ttm_bo_vmap (iosys_map) of the same object. */
    struct iosys_map map;
    TE(ttm_bo_reserve(&bo->tbo, false, false, NULL));
    TE(ttm_bo_vmap(&bo->tbo, &map));
    T(!map.is_iomem && ((u32 *)map.vaddr)[1024 * 7 + 9] == 0x4242 + 1024 * 7 + 9);
    ttm_bo_vunmap(&bo->tbo, &map);
    ttm_bo_unreserve(&bo->tbo);
    ttm_bo_put(&bo->tbo);
    return 0;
}

/* The client-mapping fault path (doc 4.3): ttm_bo_mmap_obj and the
 * upstream fault handler feed the layer's collector with the object's own
 * page frames (TT) or the BAR frames (VRAM, is_iomem). */
struct r3_sink { struct ldrm_fault_sink base; unsigned long addr[32], pfn[32]; int caching[32]; unsigned n; };
static int r3_sink_insert(struct ldrm_fault_sink *s, unsigned long addr, unsigned long pfn, int caching)
{
    struct r3_sink *k = container_of(s, struct r3_sink, base);
    if (k->n >= 32) return -ENOSPC;
    k->addr[k->n] = addr; k->pfn[k->n] = pfn; k->caching[k->n] = caching; k->n++;
    return 0;
}

static int fault_all(struct r3_bo *bo, struct r3_sink *sink, unsigned pages)
{
    struct vm_area_struct vma = { .vm_start = 0x40000000UL, .vm_end = 0x40000000UL + pages * PAGE_SIZE,
                                  .vm_flags = VM_READ | VM_WRITE | VM_SHARED | VM_MAYWRITE | VM_MAYSHARE,
                                  .vm_pgoff = (unsigned long)drm_vma_node_start(&bo->tbo.base.vma_node) };
    vma.vm_page_prot = vm_get_page_prot(vma.vm_flags);
    TE(ttm_bo_mmap_obj(&vma, &bo->tbo));
    T(vma.vm_ops && vma.vm_ops->fault && (vma.vm_flags & VM_PFNMAP));
    sink->base.insert = r3_sink_insert;
    ldrm_set_fault_sink(&sink->base);
    for (unsigned long a = vma.vm_start; a < vma.vm_end; a += PAGE_SIZE) {
        struct vm_fault vmf = { .vma = &vma, .address = a, .flags = 0 };
        bool seen = false;
        for (unsigned i = 0; i < sink->n; i++) if (sink->addr[i] == a) seen = true;
        if (seen) continue;                     /* prefaulted */
        vm_fault_t r = vma.vm_ops->fault(&vmf);
        if (r != VM_FAULT_NOPAGE) { ldrm_set_fault_sink(NULL); vma.vm_ops->close(&vma); return -EFAULT; }
    }
    ldrm_set_fault_sink(NULL);
    vma.vm_ops->close(&vma);
    return 0;
}

int ciuki_r3_ttm_fault(void *arg)
{
    struct r3_ttm_report *rep = arg;
    int err;
    struct r3_bo *bo = bo_create(4 * PAGE_SIZE, &place_tt, &err);
    T(bo && !err);
    struct r3_sink sink = { .n = 0 };
    TE(fault_all(bo, &sink, 4));
    T(sink.n == 4);
    for (unsigned i = 0; i < 4; i++) {
        T(sink.pfn[i] == page_to_pfn(bo->tbo.ttm->pages[i]));
        T(sink.caching[i] == LINUXDRM_CACHING_CACHED);
    }
    TE(bo_validate(bo, &place_vram));
    struct r3_sink vs = { .n = 0 };
    TE(fault_all(bo, &vs, 4));
    T(vs.n == 4);
    for (unsigned i = 0; i < 4; i++) {
        T(vs.pfn[i] == ((r3->owner->bar[0] + vram_offset(bo)) >> PAGE_SHIFT) + i);
        T(vs.caching[i] == LINUXDRM_CACHING_WC);
    }
    rep->fault_pages = sink.n + vs.n;
    /* Outside a mapping request the collector refuses. */
    struct vm_area_struct vma = { .vm_start = 0x50000000UL, .vm_end = 0x50001000UL };
    T(vmf_insert_pfn_prot(&vma, 0x50000000UL, 1, PAGE_KERNEL) == VM_FAULT_SIGBUS);
    ttm_bo_put(&bo->tbo);
    return 0;
}

/* The page budget: an object beyond it fails with -ENOMEM; the DMA mask
 * rules of dma_map_page and dma_alloc_coherent. */
int ciuki_r3_ttm_limits(void *arg)
{
    struct r3_ttm_report *rep = arg;
    int err;
    struct r3_bo *big = bo_create((size_t)r3->owner->ram_budget + PAGE_SIZE, &place_tt, &err);
    T(!big && err == -ENOMEM);
    rep->budget_refusal = err;
    struct device *dev = r3->drm.dev;
    T(dma_set_mask(dev, DMA_BIT_MASK(20)) == -EIO);      /* below the ISA zone */
    TE(dma_set_mask_and_coherent(dev, DMA_BIT_MASK(24)));
    dma_addr_t h = 0;
    void *v = dma_alloc_coherent(dev, 3 * PAGE_SIZE, &h, GFP_KERNEL);
    T(v && h && h + 4 * PAGE_SIZE - 1 <= DMA_BIT_MASK(24) && !(h & (PAGE_SIZE - 1)));
    T(((u8 *)v)[0] == 0 && ((u8 *)v)[4 * PAGE_SIZE - 1] == 0);     /* order 2, zeroed */
    rep->coherent_bus = (u32)h;
    struct page *p = alloc_page(GFP_KERNEL);        /* allocated high by the host platform */
    T(p);
    T(dma_mapping_error(dev, dma_map_page(dev, p, 0, PAGE_SIZE, DMA_BIDIRECTIONAL)));
    TE(dma_set_mask_and_coherent(dev, DMA_BIT_MASK(32)));
    dma_addr_t m = dma_map_page(dev, p, 16, 64, DMA_TO_DEVICE);
    T(!dma_mapping_error(dev, m) && m == p->bus_ciuki + 16);
    dma_unmap_page(dev, m, 64, DMA_TO_DEVICE);
    __free_page(p);
    dma_free_coherent(dev, 3 * PAGE_SIZE, v, h);
    /* ioremap: only inside the owner's BARs. */
    void __iomem *io = ioremap(r3->owner->bar[0] + PAGE_SIZE, PAGE_SIZE);
    T(io == (char *)r3->owner->bar_map[0] + PAGE_SIZE);
    iounmap(io);
    T(!ioremap(r3->owner->bar[0] + r3->owner->bar_bytes[0] - 16, 64));
    T(!ioremap(0xfec00000u, PAGE_SIZE));
    T(!ioremap_wc(0xe0001000u, PAGE_SIZE));   /* no acquired AGP bridge */
    /* fx-r300 round 8 (D24): BAR 1, which the owner neither maps whole nor
     * maps itself: the platform's freeable ioremap, only the range asked
     * for (WC, then UC), each given back by iounmap; a cached request is
     * refused (device memory is never write-back). */
    io = ioremap_wc(r3->owner->bar[1] + 0x1010, 64);
    T(io);
    iowrite8(0xa5, io);
    iounmap(io);
    io = ioremap(r3->owner->bar[1] + 0x2010, 64);
    T(io);
    iowrite8(0x5a, io);
    iounmap(io);
    T(!ioremap_cache(r3->owner->bar[1], PAGE_SIZE));
    T(!ioremap_wc(r3->owner->bar[1] + r3->owner->bar_bytes[1] - 16, 64));
    return 0;
}

/* Actual I/O-map metadata, separate from TTM's requested bus.caching. */
static unsigned char query_area[256];
static struct { linuxdrm_u64 bus; unsigned bytes; int type, fault, live, unmaps; } query_owner;
static void *query_map(void *ctx, u32 bar, u32 offset, u32 bytes, int caching)
{
    (void)ctx;
    if (bar != 1 || query_owner.live || bytes > sizeof(query_area)) return NULL;
    query_owner.bus = ldrm.bound->owner.bar[bar] + (linuxdrm_u64)offset;
    query_owner.bytes = bytes;
    query_owner.type = caching == LINUXDRM_CACHING_WC ? LINUXDRM_CACHING_UC : caching;
    query_owner.live = 1;
    return query_area;
}
static void query_unmap(void *ctx, void *address, u32 bytes)
{
    (void)ctx;
    if (address != query_area || !query_owner.live || bytes != query_owner.bytes)
        ciuki_r3_fail("query owner unmap mismatch", __LINE__);
    query_owner.live = 0;
    query_owner.unmaps++;
}
static int query_metadata(void *ctx, const void *address, u32 bytes, linuxdrm_u64 *physical, int *applied)
{
    (void)ctx;
    uintptr_t at = (uintptr_t)address, first = (uintptr_t)query_area;
    if (query_owner.live && at >= first && at - first < query_owner.bytes &&
        bytes <= query_owner.bytes - (at - first)) {
        *physical = query_owner.bus + (at - first);
        *applied = query_owner.type;
    } else {
        first = (uintptr_t)ldrm.bound->owner.bar_map[0];
        if (at < first || at - first >= ldrm.bound->owner.bar_bytes[0] ||
            bytes > ldrm.bound->owner.bar_bytes[0] - (at - first)) return -ENOENT;
        *physical = ldrm.bound->owner.bar[0] + (at - first);
        *applied = LINUXDRM_CACHING_UC;
    }
    switch (query_owner.fault) {
    case 1: (*physical)++; break;
    case 2: *applied = LINUXDRM_CACHING_CACHED; break;
    case 3: return -EACCES; /* outputs deliberately written before error */
    case 4: return 1;
    case 5: ldrm.bound->owner_lost = 1; break;
    case 6: *applied = 99; break;
    case 7: *applied = LINUXDRM_CACHING_WC; break;
    }
    return 0;
}
int ciuki_r3_iomap_queries(void *arg)
{
    (void)arg;
    linuxdrm_u64 bus = 99;
    int type = 99;
    struct linuxdrm_device *d = ldrm.bound;
    T(d);
    /* Whole-BAR aliases require their actual owner's metadata. */
    void *io = ioremap(d->owner.bar[0] + PAGE_SIZE, 64);
    T(io && linuxdrm_iomap_query(io, 64, &bus, &type) == -EOPNOTSUPP && bus == 99 && type == 99);
    d->owner.io_query = query_metadata;
    TE(linuxdrm_iomap_query((char *)io + 3, 61, &bus, &type));
    T(bus == d->owner.bar[0] + PAGE_SIZE + 3 && type == LINUXDRM_CACHING_UC);
    bus = 99; type = 99;
    T(linuxdrm_iomap_query((char *)io + 63, 2, &bus, &type) == -ENOENT && bus == 99 && type == 99);
    for (unsigned fault = 1; fault <= 7; fault++) {
        const int errors[] = {0, -EIO, -EOPNOTSUPP, -EACCES, -EIO, -EIO, -EOPNOTSUPP, -EIO};
        query_owner.fault = fault;
        T(linuxdrm_iomap_query(io, 64, &bus, &type) == errors[fault] && bus == 99 && type == 99);
        d->owner_lost = 0;
    }
    query_owner.fault = 0;
    d->quarantined = 1;
    T(linuxdrm_iomap_query(io, 64, &bus, &type) == -EIO && bus == 99 && type == 99);
    d->quarantined = 0;
    iounmap(io);
    T(linuxdrm_iomap_query(io, 1, &bus, &type) == -ENOENT && bus == 99 && type == 99);
    d->owner.io_query = NULL;
    /* Platform WC, UC, WC strengthened to UC, WB and unknown result. */
    for (unsigned n = 1; n <= 5; n++) {
        io = ioremap_wc(d->owner.bar[1] + n * PAGE_SIZE + 16, 64);
        T(io);
        int e = linuxdrm_iomap_query((char *)io + 1, 63, &bus, &type);
        if (n < 4) {
            T(!e && bus == d->owner.bar[1] + n * PAGE_SIZE + 17 &&
              type == (n == 3 ? LINUXDRM_CACHING_UC : LINUXDRM_CACHING_WC));
        } else T(e == -EOPNOTSUPP && bus == 99 && type == 99);
        iounmap(io);
        bus = 99; type = 99;
        T(linuxdrm_iomap_query(io, 1, &bus, &type) == -ENOENT && bus == 99 && type == 99);
    }
    d->owner.io_map = query_map;
    d->owner.io_unmap = query_unmap;
    io = ioremap_wc(d->owner.bar[1] + PAGE_SIZE + 11, 64);
    T(io && linuxdrm_iomap_query(io, 64, &bus, &type) == -EOPNOTSUPP && bus == 99 && type == 99);
    d->owner.io_query = query_metadata;
    TE(linuxdrm_iomap_query((char *)io + 1, 63, &bus, &type));
    T(bus == d->owner.bar[1] + PAGE_SIZE + 12 && type == LINUXDRM_CACHING_UC);
    bus = 99; type = 99;
    T(linuxdrm_iomap_query(io, 0, &bus, &type) == -EINVAL && bus == 99 && type == 99);
    T(linuxdrm_iomap_query(NULL, 1, &bus, &type) == -EINVAL && bus == 99 && type == 99);
    T(linuxdrm_iomap_query(io, 1, NULL, &type) == -EINVAL && type == 99);
    T(linuxdrm_iomap_query(io, 1, &bus, NULL) == -EINVAL && bus == 99);
    T(linuxdrm_iomap_query((void *)(UINTPTR_MAX - 1), 4, &bus, &type) == -EINVAL && bus == 99 && type == 99);
    T(linuxdrm_iomap_query(io, ~0ull, &bus, &type) == -EINVAL && bus == 99 && type == 99);
    T(linuxdrm_iomap_query((char *)io + 64, 1, &bus, &type) == -ENOENT && bus == 99 && type == 99);
    iounmap(io);
    T(!query_owner.live && query_owner.unmaps == 1);
    T(linuxdrm_iomap_query(io, 64, &bus, &type) == -ENOENT && bus == 99 && type == 99);
    d->owner.io_map = NULL;
    d->owner.io_unmap = NULL;
    d->owner.io_query = NULL;
    return 0;
}

/* The pool's dma_alloc_attrs path (use_dma_alloc): virt_to_page of the
 * coherent allocation, the DMA addresses from it. */
int ciuki_r3_ttm_dma_alloc(void *arg)
{
    (void)arg;
    int err;
    T(r3->bdev.pool.use_dma_alloc);
    struct r3_bo *bo = bo_create(5 * PAGE_SIZE, &place_tt, &err);
    T(bo && !err);
    for (u32 p = 0; p < 5; p++) {
        T(bo->tbo.ttm->dma_address[p] == bo->tbo.ttm->pages[p]->bus_ciuki);
        T(r3->gart[bo->tbo.resource->start + p] == bo->tbo.ttm->dma_address[p]);
    }
    TE(bo_pattern(bo, 0x5150, true));
    TE(bo_pattern(bo, 0x5150, false));
    ttm_bo_put(&bo->tbo);
    return 0;
}

/* Round 5 (fx-nv30 amendment 8, doc 14.5): kernel-owned command memory as
 * a TTM kernel object (ttm_bo_type_kernel): ttm_bo_init_reserved gives a
 * vma node (mmap offset) only to device and sg objects (ttm_bo.c), so no
 * client MAP can name it; the kernel maps it (ttm_bo_kmap) wherever it
 * lives, and it moves and is evicted like any TTM object. */
int ciuki_r3_ttm_kernel_bo(void *arg)
{
    (void)arg;
    struct r3_bo *bo = kzalloc(sizeof(*bo), GFP_KERNEL);
    T(bo);
    struct ttm_placement pl = placement_of(&place_tt);
    drm_gem_private_object_init(&r3->drm, &bo->tbo.base, 3 * PAGE_SIZE);
    TE(ttm_bo_init_validate(&r3->bdev, &bo->tbo, ttm_bo_type_kernel, &pl, 0, false, NULL, NULL, r3_bo_destroy));
    T(bo->tbo.type == ttm_bo_type_kernel && !drm_vma_node_offset_addr(&bo->tbo.base.vma_node));
    T(bo->tbo.resource->mem_type == TTM_PL_TT);
    TE(bo_pattern(bo, 0xc0de, true));
    TE(bo_validate(bo, &place_vram));                /* moved: contents kept, still no offset */
    T(bo->tbo.resource->mem_type == TTM_PL_VRAM && !drm_vma_node_offset_addr(&bo->tbo.base.vma_node));
    TE(bo_pattern(bo, 0xc0de, false));
    TE(bo_validate(bo, &place_sys));
    TE(bo_pattern(bo, 0xc0de, false));
    ttm_bo_put(&bo->tbo);
    return 0;
}

/* Round 6 (N7): ttm_agp_tt_create's TT is ttm_write_combined
 * (ttm_agp_backend.c), so its pages ask the platform for write-combining
 * (ttm_pool_apply_caching); the object stays bound until hold 0. */
static struct r3_bo *agp_held;
int ciuki_r3_agp_hold(void *arg)
{
    int hold = *(int *)arg, err;
    if (!hold) {
        T(agp_held);
        ttm_bo_put(&agp_held->tbo);
        agp_held = NULL;
        return 0;
    }
    T(!agp_held);
    agp_held = bo_create(4 * PAGE_SIZE, &place_tt, &err);
    T(agp_held && !err && ttm_agp_is_bound(agp_held->tbo.ttm) && agp_held->tbo.ttm->caching == ttm_write_combined);
    return 0;
}

/* AGP: the TTM AGP backend binds the object's pages through the layer's
 * agp_* into the platform's GATT; unbind clears; the semantics of the
 * upstream API around it. */
int ciuki_r3_agp(void *arg)
{
    struct r3_agp_report *rep = arg;
    int err;
    T(r3->agp && r3->agp_info.chipset == SUPPORTED && r3->agp_info.aper_size == 64);
    /* Round 5 (fx-r300 D17): the host bridge's PCI function, as backend.c fills it. */
    T(r3->agp_info.device && r3->agp_info.device->vendor == 0x8086 && r3->agp_info.device->device == 0x1130 &&
      r3->agp_info.device->class >> 8 == PCI_CLASS_BRIDGE_HOST && !r3->agp_info.device->subsystem_vendor);
    T(!agp_backend_acquire(NULL));                    /* held by the device */
    /* Linux x86 cant_use_aperture=0: the platform maps the aperture. */
    void __iomem *aperture = ioremap_wc(r3->agp_info.aper_base + 0x1010, 64);
    T(aperture);
    iowrite8(0x3d, aperture);
    iounmap(aperture);
    T(!ioremap_cache(r3->agp_info.aper_base, PAGE_SIZE));
    T(!ioremap_wc(r3->agp_info.aper_base + (64u << 20) - 16, 64));
    struct r3_bo *bo = bo_create(6 * PAGE_SIZE, &place_tt, &err);
    T(bo && !err && ttm_agp_is_bound(bo->tbo.ttm));
    rep->bound_start = (u32)bo->tbo.resource->start;
    rep->bound_pages = 6;
    for (u32 p = 0; p < 6; p++) {
        rep->bus[p] = (u32)bo->tbo.ttm->pages[p]->bus_ciuki;
        T(rep->gatt_after_unbind(rep->ctx, rep->bound_start + p) == (rep->bus[p] | 1u));   /* the fixture's valid bit */
    }
    TE(bo_pattern(bo, 0xa6a6, true));
    flush_agp_cache();                               /* CPU writes into bound write-back pages */
    TE(bo_validate(bo, &place_sys));                 /* out of TT: agp_unbind_memory */
    rep->unbinds = r3->unbinds;
    T(!rep->gatt_after_unbind(rep->ctx, rep->bound_start));
    /* Upstream v6.1.100 ttm_agp_backend.c:87-99: ttm_agp_unbind of a bound
     * object unbinds and keeps agp_be->mem, and ttm_agp_bind returned 0 at
     * once while mem was set (:58-59), so moving the object back into TT
     * did not enter its pages into the GATT again (unchanged in mainline,
     * 2026). Round 5, lead decision N8: the listed patch 0001 binds the
     * kept agp_memory again with the object's current pages at its new
     * place (doc 14.4). */
    TE(bo_validate(bo, &place_tt));
    rep->rebind_start = (u32)bo->tbo.resource->start;
    rep->rebind_gatt = rep->gatt_after_unbind(rep->ctx, rep->rebind_start);
    rep->rebind_bound = bo->tbo.ttm && ttm_agp_is_bound(bo->tbo.ttm);
    rep->rebind_pages_ok = 1;
    for (u32 p = 0; p < 6; p++)
        if (rep->gatt_after_unbind(rep->ctx, rep->rebind_start + p) != ((u32)bo->tbo.ttm->pages[p]->bus_ciuki | 1u))
            rep->rebind_pages_ok = 0;
    TE(bo_pattern(bo, 0xa6a6, false));               /* the contents survived the trip */
    /* A second trip out of TT and back: the same agp_memory again. */
    TE(bo_validate(bo, &place_sys));
    T(!rep->gatt_after_unbind(rep->ctx, rep->rebind_start));
    TE(bo_validate(bo, &place_tt));
    rep->rebind_twice_ok = rep->gatt_after_unbind(rep->ctx, (u32)bo->tbo.resource->start) ==
                           ((u32)bo->tbo.ttm->pages[0]->bus_ciuki | 1u);
    /* Destroyed while bound: ttm_agp_destroy's first unbind keeps the
     * agp_memory, the second (patch 0001) frees it (no leak, checked by the
     * host after the unbind of the device). */
    ttm_bo_put(&bo->tbo);
    /* Direct API semantics (generic.c): user types only, the limit, bind. */
    T(!agp_allocate_memory(r3->agp, 4, AGP_NORMAL_MEMORY));
    T(!agp_allocate_memory(r3->agp, 1u << 20, AGP_USER_MEMORY));
    struct agp_memory *m = agp_allocate_memory(r3->agp, 2, AGP_USER_CACHED_MEMORY);
    T(m && m->page_count == 0 && m->type == AGP_USER_CACHED_MEMORY);
    T(agp_unbind_memory(m) == -EINVAL);
    struct page *pg = alloc_pages(GFP_KERNEL, 1);
    T(pg);
    m->pages[m->page_count++] = pg;
    m->pages[m->page_count++] = pg + 1;
    TE(agp_bind_memory(m, 100));
    T(m->is_bound && m->pg_start == 100);
    T(agp_bind_memory(m, 200) == -EINVAL);
    agp_free_memory(m);                              /* unbinds first */
    __free_pages(pg, 1);
    rep->direct_ok = 1;
    return 0;
}

/* ======================================================================
 * ciukiirq: interrupts, vblank, firmware
 * ==================================================================== */
struct r3_hw ciuki_r3_hw;          /* the register model, raised by the host */
#define HW_VBLANK R3_HW_VBLANK
#define HW_FENCE R3_HW_FENCE
#define HW_THREAD R3_HW_THREAD

struct r3_irq_dev {
    struct drm_device drm;
    struct drm_plane plane;
    struct drm_crtc crtc;
    wait_queue_head_t fence_wq;
    bool threaded;
    unsigned enables, disables, works_done;
    struct drm_vblank_work work;
};
static struct r3_irq_dev *ri;
static DEFINE_SPINLOCK(ri_fence_lock);
struct ri_fence { struct dma_fence base; u32 seq; struct list_head node; };
static LIST_HEAD(ri_fences);
static u64 ri_context;
static u32 ri_seq;

static void ri_signal(u32 done)
{
    struct ri_fence *f, *n;
    unsigned long fl;
    spin_lock_irqsave(&ri_fence_lock, fl);
    list_for_each_entry_safe(f, n, &ri_fences, node) {
        if ((s32)(done - f->seq) < 0) continue;
        list_del_init(&f->node);
        dma_fence_signal_locked(&f->base);
    }
    spin_unlock_irqrestore(&ri_fence_lock, fl);
}

/* The module's primary handler: its own sources only (shared line). */
void (*ciuki_r3_probe_irq_hook)(void);
unsigned int ciuki_r3_probe_handled;

static irqreturn_t ri_handler(int irq, void *arg)
{
    struct r3_irq_dev *d = arg;
    u32 pending = READ_ONCE(ciuki_r3_hw.status) & (READ_ONCE(ciuki_r3_hw.enable) | HW_FENCE | HW_THREAD);
    if (!pending) { ciuki_r3_hw.none++; return IRQ_NONE; }
    ciuki_r3_hw.status &= ~pending;          /* ack */
    ciuki_r3_hw.handled++;
    if (pending & HW_VBLANK) drm_crtc_handle_vblank(&d->crtc);
    if (pending & HW_FENCE) {
        ri_signal(READ_ONCE(ciuki_r3_hw.fence_done));
        wake_up_all(&d->fence_wq);
    }
    if ((pending & HW_THREAD) && d->threaded) return IRQ_WAKE_THREAD;
    return IRQ_HANDLED;
}

static irqreturn_t ri_thread(int irq, void *arg)
{
    ciuki_r3_hw.threaded++;
    return IRQ_HANDLED;
}

static int ri_enable_vblank(struct drm_crtc *crtc) { ciuki_r3_hw.enable |= HW_VBLANK; ri->enables++; return 0; }
static void ri_disable_vblank(struct drm_crtc *crtc) { ciuki_r3_hw.enable &= ~HW_VBLANK; ri->disables++; }
static const struct drm_crtc_funcs ri_crtc_funcs = {
    .destroy = drm_crtc_cleanup, .enable_vblank = ri_enable_vblank, .disable_vblank = ri_disable_vblank,
};
static const struct drm_plane_funcs ri_plane_funcs = { .destroy = drm_plane_cleanup };
static const uint32_t ri_formats[] = { DRM_FORMAT_XRGB8888 };

static const char *ri_fence_name(struct dma_fence *f) { return "ciukiirq"; }
static const struct dma_fence_ops ri_fence_ops = { .get_driver_name = ri_fence_name, .get_timeline_name = ri_fence_name };

/* DRM_IOCTL_CIUKIR3_FENCE: a fence that the "hardware" signals when its
 * completion counter passes seq; WAIT waits on it (dma_fence_wait_timeout). */
static struct dma_fence *ri_last;
static int ri_fence_ioctl(struct drm_device *dev, void *data, struct drm_file *file)
{
    struct drm_ciukir3_fence *args = data;
    struct ri_fence *f = kzalloc(sizeof(*f), GFP_KERNEL);
    if (!f) return -ENOMEM;
    if (!ri_context) ri_context = dma_fence_context_alloc(1);
    unsigned long fl;
    spin_lock_irqsave(&ri_fence_lock, fl);
    f->seq = ++ri_seq;
    dma_fence_init(&f->base, &ri_fence_ops, &ri_fence_lock, ri_context, f->seq);
    list_add_tail(&f->node, &ri_fences);
    spin_unlock_irqrestore(&ri_fence_lock, fl);
    if (ri_last) dma_fence_put(ri_last);
    ri_last = dma_fence_get(&f->base);
    dma_fence_put(&f->base);
    args->seq = f->seq;
    return 0;
}

static int ri_wait_ioctl(struct drm_device *dev, void *data, struct drm_file *file)
{
    struct drm_ciukir3_wait *args = data;
    if (!ri_last) return -ENOENT;
    long r = dma_fence_wait_timeout(ri_last, true, msecs_to_jiffies(args->timeout_ms));
    args->result = r;
    return r < 0 ? (int)r : 0;
}

/* Round 5: a verifier's sync (linuxdrm_vsync, doc 14.2) on this module's
 * fences: the prefix is "queued" by emitting a fence the hardware model
 * completes (or one it never completes); the engines answer idle at the
 * third poll (or never, or with an error). */
static struct r3_vsync_report *rv;
static struct dma_fence *rv_queue(void *ctx, u32 range, u32 word)
{
    if (ctx != rv || range != 2 || word != 17) return ERR_PTR(-EINVAL);
    rv->queued++;
    if (rv->mode == R3_VSYNC_NOTHING || rv->mode == R3_VSYNC_IDLE_ERR) return NULL;
    if (rv->mode == R3_VSYNC_ERROR) return ERR_PTR(-ENOSPC);
    struct ri_fence *f = kzalloc(sizeof(*f), GFP_KERNEL);
    if (!f) return ERR_PTR(-ENOMEM);
    if (!ri_context) ri_context = dma_fence_context_alloc(1);
    unsigned long fl;
    spin_lock_irqsave(&ri_fence_lock, fl);
    f->seq = ++ri_seq;
    dma_fence_init(&f->base, &ri_fence_ops, &ri_fence_lock, ri_context, f->seq);
    if (rv->mode != R3_VSYNC_STUCK) list_add_tail(&f->node, &ri_fences);
    else INIT_LIST_HEAD(&f->node);
    spin_unlock_irqrestore(&ri_fence_lock, fl);
    rv->seq = f->seq;
    if (rv->mode != R3_VSYNC_STUCK) rv->emit(rv->ctx, f->seq);
    return &f->base;                     /* the creation reference: the layer drops it */
}
static int rv_idle(void *ctx)
{
    if (ctx != rv) return -EINVAL;
    rv->idle_polls++;
    if (rv->mode == R3_VSYNC_IDLE_ERR) return -EIO;
    if (rv->mode == R3_VSYNC_BUSY) return -EBUSY;
    return rv->idle_polls >= 3 ? 0 : -EBUSY;
}
int ciuki_r3_vsync(void *arg)
{
    rv = arg;
    const struct linuxdrm_vsync v = { rv, rv_queue, rv_idle };
    rv->result = linuxdrm_vsync(&v, 2, 17, rv->mode >= R3_VSYNC_STUCK ? 40 : 3000);
    rv->completed = rv->seq && (s32)(READ_ONCE(ciuki_r3_hw.fence_done) - rv->seq) >= 0;
    /* Refusals: a record without queue_prefix, a zero or unbounded timeout. */
    const struct linuxdrm_vsync bad = { rv, NULL, rv_idle };
    T(linuxdrm_vsync(&bad, 2, 17, 100) == -EINVAL && linuxdrm_vsync(NULL, 2, 17, 100) == -EINVAL);
    T(linuxdrm_vsync(&v, 2, 17, 0) == -EINVAL && linuxdrm_vsync(&v, 2, 17, 10001) == -EINVAL);
    return 0;
}

/* wait_event on the module's own queue, woken by the handler. */
static int ri_wait_queue_ioctl(struct drm_device *dev, void *data, struct drm_file *file)
{
    struct drm_ciukir3_wait *args = data;
    u32 target = args->seq;
    long r = wait_event_timeout(ri->fence_wq, (s32)(READ_ONCE(ciuki_r3_hw.fence_done) - target) >= 0 &&
                                !(READ_ONCE(ciuki_r3_hw.status) & HW_FENCE),
                                msecs_to_jiffies(args->timeout_ms));
    args->result = r;
    return 0;
}

static const struct drm_ioctl_desc ri_ioctls[] = {
    DRM_IOCTL_DEF_DRV(CIUKIR3_FENCE, ri_fence_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(CIUKIR3_WAIT, ri_wait_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(CIUKIR3_WAITQ, ri_wait_queue_ioctl, DRM_RENDER_ALLOW),
};
DEFINE_DRM_GEM_FOPS(ri_fops);

static const struct drm_driver ri_driver = {
    .driver_features = DRIVER_GEM | DRIVER_MODESET | DRIVER_RENDER,
    .ioctls = ri_ioctls, .num_ioctls = ARRAY_SIZE(ri_ioctls), .fops = &ri_fops,
    .name = "ciukiirq", .desc = "round 3 IRQ/vblank test", .date = "20261125",
};

static int ri_probe_mode(struct linuxdrm_device *ldev, const struct linuxdrm_owner *owner, bool threaded)
{
    struct r3_irq_dev *d = devm_drm_dev_alloc(linuxdrm_parent_device(ldev), &ri_driver, struct r3_irq_dev, drm);
    if (IS_ERR(d)) return (int)PTR_ERR(d);
    ri = d;
    d->threaded = threaded;
    init_waitqueue_head(&d->fence_wq);
    memset(&ciuki_r3_hw, 0, sizeof(ciuki_r3_hw));
    ciuki_r3_hw.enable = HW_FENCE;
    /* The CRTC through the KMS object core (round 4), as a non-atomic
     * Linux 6.1 driver registers it: the mode config, a primary plane,
     * the CRTC on it. */
    int ret = drmm_mode_config_init(&d->drm);
    if (!ret) ret = drm_universal_plane_init(&d->drm, &d->plane, 1, &ri_plane_funcs, ri_formats,
                                             ARRAY_SIZE(ri_formats), NULL, DRM_PLANE_TYPE_PRIMARY, NULL);
    if (!ret) ret = drm_crtc_init_with_planes(&d->drm, &d->crtc, &d->plane, NULL, &ri_crtc_funcs, NULL);
    if (ret) return ret;
    ret = drm_vblank_init(&d->drm, 1);
    if (ret) return ret;
    ret = threaded ? request_threaded_irq(owner->irq, ri_handler, ri_thread, IRQF_SHARED, "ciukiirq", d)
                   : request_irq(owner->irq, ri_handler, IRQF_SHARED, "ciukiirq", d);
    if (ret) return ret;
    /* Round 6: an interrupt between request_irq and the end of the probe
     * (radeon's ring/IB tests wait for one) reaches the handler. */
    if (ciuki_r3_probe_irq_hook) {
        unsigned int before = ciuki_r3_hw.handled;
        ciuki_r3_probe_irq_hook();
        ciuki_r3_probe_handled += ciuki_r3_hw.handled - before;
    }
    /* radeon_irq_kms_init's order: vblank, the handler, then the device. */
    ret = drm_dev_register(&d->drm, 0);
    if (ret) free_irq(owner->irq, d);
    return ret;
}

static void ri_remove(struct linuxdrm_device *ldev)
{
    const struct linuxdrm_owner *owner = linuxdrm_owner_of(ldev);
    drm_dev_unregister(linuxdrm_drm_device(ldev));
    /* A KMS driver turns its CRTCs' vblank off before unload (the CRTC
     * disable path); drm_vblank_init_release warns otherwise
     * (drm_vblank.c:505). */
    drm_crtc_vblank_off(&ri->crtc);
    free_irq(owner->irq, ri);
    if (ri_last) { dma_fence_put(ri_last); ri_last = NULL; }
}

static int ri_probe(struct linuxdrm_device *l, const struct linuxdrm_owner *o) { return ri_probe_mode(l, o, false); }
static int ri_probe_threaded(struct linuxdrm_device *l, const struct linuxdrm_owner *o) { return ri_probe_mode(l, o, true); }

static const char *const ri_firmware[] = { "ciuki/r3_cp.bin", "ciuki/bad.bin", "ciuki/missing.bin", NULL };
const struct linuxdrm_module ciuki_r3_irq_module = {
    .name = "ciukiirq", .family = 0x8004u, .driver = &ri_driver, .firmware = ri_firmware,
    .services = LINUXDRM_SVC_GEM | LINUXDRM_SVC_FENCE | LINUXDRM_SVC_IRQ | LINUXDRM_SVC_VBLANK | LINUXDRM_SVC_FIRMWARE |
                LINUXDRM_SVC_KMS,
    .probe = ri_probe, .remove = ri_remove, .kms = LINUXDRM_KMS_OBJECTS,
};
const struct linuxdrm_module ciuki_r3_irq_threaded_module = {
    .name = "ciukiirq-threaded", .family = 0x8004u, .driver = &ri_driver, .firmware = ri_firmware,
    .services = LINUXDRM_SVC_GEM | LINUXDRM_SVC_FENCE | LINUXDRM_SVC_IRQ | LINUXDRM_SVC_VBLANK | LINUXDRM_SVC_KMS,
    .probe = ri_probe_threaded, .remove = ri_remove, .kms = LINUXDRM_KMS_OBJECTS,
};

/* drm_vblank_work: runs from the CRTC's kthread worker once the count is
 * reached. */
static void ri_work_fn(struct kthread_work *base)
{
    struct drm_vblank_work *w = to_drm_vblank_work(base);
    (void)w;
    ri->works_done++;
}

int ciuki_r3_vblank_work(void *arg)
{
    struct r3_irq_report *rep = arg;
    drm_vblank_work_init(&ri->work, &ri->crtc, ri_work_fn);
    u64 now = drm_crtc_vblank_count(&ri->crtc);
    T(drm_vblank_work_schedule(&ri->work, now + 2, false) == 1);   /* 1: scheduled */
    unsigned done = ri->works_done;
    for (unsigned i = 0; i < 2000 && ri->works_done == done; i++) schedule_timeout_uninterruptible(1);
    T(ri->works_done == done + 1);
    rep->vblank_work_count = drm_crtc_vblank_count(&ri->crtc) - now;
    return 0;
}

int ciuki_r3_vblank_state(void *arg)
{
    struct r3_irq_report *rep = arg;
    rep->enables = ri->enables;
    rep->disables = ri->disables;
    rep->vblank_count = (u32)drm_crtc_vblank_count(&ri->crtc);
    rep->vblank_enabled = ri->drm.vblank[0].enabled;
    return 0;
}

/* Pending vblank events of a client file (drm_file.event_list). */
int ciuki_r3_events(void *arg)
{
    struct r3_events *ev = arg;
    struct drm_file *file = ev->file->file.private_data;
    struct drm_pending_event *e, *n;
    unsigned long fl;
    ev->count = 0;
    spin_lock_irqsave(&file->minor->dev->event_lock, fl);
    list_for_each_entry_safe(e, n, &file->event_list, link) {
        struct drm_event_vblank *vb = (struct drm_event_vblank *)e->event;
        if (ev->count < 4) { ev->user_data[ev->count] = vb->user_data; ev->sequence[ev->count] = vb->sequence; }
        ev->count++;
    }
    spin_unlock_irqrestore(&file->minor->dev->event_lock, fl);
    return 0;
}

/* Firmware: the declared, present file; a hash mismatch; missing,
 * undeclared and malformed names; into_buf and partial reads; async. */
static const struct firmware *fw_async;
static int fw_async_calls;
static void fw_done(const struct firmware *fw, void *ctx)
{
    fw_async = fw;
    fw_async_calls++;
    (void)ctx;
}

int ciuki_r3_firmware(void *arg)
{
    struct r3_fw_report *rep = arg;
    const struct firmware *fw = (void *)1;
    struct device *dev = ri->drm.dev;
    TE(request_firmware(&fw, "ciuki/r3_cp.bin", dev));
    T(fw && fw->size == 3000 && fw->data[0] == 0x5a && fw->data[2999] == (u8)(2999 * 7));
    rep->size = (u32)fw->size;
    release_firmware(fw);
    release_firmware(NULL);
    fw = (void *)1;
    T(request_firmware(&fw, "ciuki/bad.bin", dev) == -EBADMSG && !fw);
    fw = (void *)1;
    T(request_firmware(&fw, "ciuki/missing.bin", dev) == -ENOENT && !fw);
    fw = (void *)1;
    T(request_firmware_direct(&fw, "ciuki/other.bin", dev) == -ENOENT && !fw);      /* not declared */
    static const char *const bad[] = { "", "../ciuki/r3_cp.bin", "/lib/firmware/x.bin", "ciuki//x.bin",
                                       "ciuki/./x.bin", "ciuki\\x.bin", "C:x.bin", "ciuki/x.bin/" };
    for (unsigned i = 0; i < ARRAY_SIZE(bad); i++) {
        fw = (void *)1;
        T(request_firmware(&fw, bad[i], dev) == -EINVAL && !fw);
    }
    T(request_firmware(NULL, "ciuki/r3_cp.bin", dev) == -EINVAL);
    fw = (void *)1;
    T(request_firmware(&fw, NULL, dev) == -EINVAL && !fw);
    static u8 buf[4096];
    TE(request_firmware_into_buf(&fw, "ciuki/r3_cp.bin", dev, buf, sizeof(buf)));
    T(fw->data == buf && fw->size == 3000 && buf[7] == (u8)49);
    release_firmware(fw);
    fw = (void *)1;
    T(request_firmware_into_buf(&fw, "ciuki/r3_cp.bin", dev, buf, 100) == -EFBIG && !fw);
    TE(request_partial_firmware_into_buf(&fw, "ciuki/r3_cp.bin", dev, buf, 100, 2950));
    T(fw->size == 50 && buf[0] == (u8)(2950 * 7));
    release_firmware(fw);
    fw_async_calls = 0;
    TE(request_firmware_nowait(THIS_MODULE, true, "ciuki/r3_cp.bin", dev, GFP_KERNEL, NULL, fw_done));
    T(!fw_async_calls);                            /* a work item: runs at the next deferred point */
    schedule_timeout_uninterruptible(1);
    T(fw_async_calls == 1 && fw_async && fw_async->size == 3000);
    release_firmware(fw_async);
    TE(request_firmware_nowait(THIS_MODULE, true, "ciuki/missing.bin", dev, GFP_KERNEL, NULL, fw_done));
    schedule_timeout_uninterruptible(1);
    T(fw_async_calls == 2 && !fw_async);
    rep->ok = 1;
    return 0;
}

/* spin_lock_irqsave masks the interrupt callback: an interrupt raised
 * while the lock is held is taken only at the restore. */
int ciuki_r3_irq_mask(void *arg)
{
    struct r3_mask_report *rep = arg;
    unsigned long fl;
    unsigned before = ciuki_r3_hw.handled;
    spin_lock_irqsave(&ri_fence_lock, fl);
    T(irqs_disabled());
    rep->raise(rep->ctx);                          /* the host asserts the line now */
    rep->handled_inside = ciuki_r3_hw.handled - before;
    spin_unlock_irqrestore(&ri_fence_lock, fl);
    rep->handled_after = ciuki_r3_hw.handled - before;
    T(!irqs_disabled());
    return 0;
}

int ciuki_r3_irq_disable(void *arg)
{
    struct r3_mask_report *rep = arg;
    const struct linuxdrm_owner *o = r3_owner_of_irq();
    unsigned before = ciuki_r3_hw.handled;
    disable_irq(o->irq);
    rep->raise(rep->ctx);
    rep->handled_inside = ciuki_r3_hw.handled - before;
    enable_irq(o->irq);
    rep->raise(rep->ctx);
    rep->handled_after = ciuki_r3_hw.handled - before;
    return 0;
}

const struct linuxdrm_owner *r3_owner_of_irq(void)
{
    return linuxdrm_owner_of(linuxdrm_bound());
}

/* A BUG in the handler: the device is quarantined, the interrupt answered
 * "not mine", the interrupted thread's state intact. */
static irqreturn_t ri_bug_handler(int irq, void *arg) { BUG(); return IRQ_HANDLED; }
int ciuki_r3_irq_bug_setup(void *arg)
{
    const struct linuxdrm_owner *o = r3_owner_of_irq();
    free_irq(o->irq, ri);
    return request_irq(o->irq, ri_bug_handler, IRQF_SHARED, "ciukibug", ri);
}
