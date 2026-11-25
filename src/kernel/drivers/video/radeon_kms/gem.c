/* SPDX-License-Identifier: GPL-2.0-only
 * fx-r300 round 2: thin adapter for the Linux v6.1.100 GEM services the
 * radeon units call (drivers/gpu/drm/drm_gem.c, drm_vma_manager.c) and the
 * CiukiOS buffer-object mapping of decision D3. Each Linux function follows
 * the upstream function of the same name; the differences (design section
 * 10.3): a per-client handle array instead of an idr (lowest free id from
 * 1, as idr_alloc(.., 1, 0, ..)), an offset list instead of drm_mm, no
 * global names (GEM_FLINK/GEM_OPEN refused at dispatch), PRIME refused
 * (gpu-platform-complete.md 4.2). fx-gpuplat replaces this file with
 * drm_gem.c and drm_vma_manager.c compiled once (4.3). */
#include "include/ciuki_radeon_kms_linux.h"
#include "radeon.h"
#include "adapter.h"

/* ---- drm_vma_manager.c ----------------------------------------------------- */
/* DRM_FILE_PAGE_OFFSET_START/SIZE of drm_gem.h for a 32-bit kernel: fake
 * offsets above 256 MiB + 64 KiB, 4 GiB of offset space. */
#define OFFSET_START ((0xFFFFFFFUL >> PAGE_SHIFT) + 16)
#define OFFSET_SIZE ((0xFFFFFFFUL >> PAGE_SHIFT) * 16)
struct drm_vma_offset_manager { struct list_head nodes; };

struct drm_vma_offset_manager *ciuki_radeon_kms_vma_manager_create(void)
{
    struct drm_vma_offset_manager *mgr = kzalloc(sizeof(*mgr), GFP_KERNEL);
    if (mgr) INIT_LIST_HEAD(&mgr->nodes);
    return mgr;
}

void ciuki_radeon_kms_vma_manager_destroy(struct drm_vma_offset_manager *mgr)
{
    if (!mgr) return;
    WARN_ON(!list_empty(&mgr->nodes)); /* drm_vma_offset_manager_destroy: drm_mm_takedown */
    kfree(mgr);
}

int drm_vma_offset_add(struct drm_vma_offset_manager *mgr, struct drm_vma_offset_node *node, unsigned long pages)
{
    struct drm_vma_offset_node *n;
    struct list_head *after = &mgr->nodes;
    u64 start = OFFSET_START;
    if (drm_vma_node_has_offset(node)) return 0;
    list_for_each_entry(n, &mgr->nodes, link) {
        if (start + pages <= n->start) break;
        start = n->start + n->size;
        after = &n->link;
    }
    if (start + pages > OFFSET_START + OFFSET_SIZE) return -ENOSPC;
    node->start = start;
    node->size = pages;
    list_add(&node->link, after);
    return 0;
}

void drm_vma_offset_remove(struct drm_vma_offset_manager *mgr, struct drm_vma_offset_node *node)
{
    (void)mgr;
    if (!drm_vma_node_has_offset(node)) return;
    list_del(&node->link);
    node->start = 0;
    node->size = 0;
}

struct drm_vma_offset_node *ciuki_radeon_kms_vma_lookup(struct drm_vma_offset_manager *mgr, u64 start_page, u64 pages)
{
    struct drm_vma_offset_node *n;
    /* drm_vma_offset_lookup_locked: the node containing start; the range
     * must lie inside it (drm_gem_mmap's checks) */
    list_for_each_entry(n, &mgr->nodes, link)
        if (start_page >= n->start && start_page < n->start + n->size)
            return start_page + pages <= n->start + n->size ? n : NULL;
    return NULL;
}

int drm_vma_node_allow(struct drm_vma_offset_node *node, struct drm_file *tag)
{
    unsigned i, free = DRM_VMA_NODE_FILES;
    for (i = 0; i < DRM_VMA_NODE_FILES; i++) {
        if (node->files[i].file == tag) { node->files[i].count++; return 0; }
        if (!node->files[i].file && free == DRM_VMA_NODE_FILES) free = i;
    }
    if (free == DRM_VMA_NODE_FILES) return -ENOMEM;
    node->files[free].file = tag;
    node->files[free].count = 1;
    return 0;
}

void drm_vma_node_revoke(struct drm_vma_offset_node *node, struct drm_file *tag)
{
    for (unsigned i = 0; i < DRM_VMA_NODE_FILES; i++)
        if (node->files[i].file == tag && !--node->files[i].count) node->files[i].file = NULL;
}

bool drm_vma_node_is_allowed(struct drm_vma_offset_node *node, struct drm_file *tag)
{
    for (unsigned i = 0; i < DRM_VMA_NODE_FILES; i++)
        if (node->files[i].file == tag) return true;
    return false;
}

/* ---- drm_gem.c -------------------------------------------------------------- */
#define HANDLES_MAX 65536u /* per client; bounded so one client cannot exhaust kernel memory */
struct ciuki_radeon_kms_handles { u32 size; struct drm_gem_object **objs; };

bool ciuki_radeon_kms_handles_init(struct drm_file *file)
{
    file->object_idr = kzalloc(sizeof(*file->object_idr), GFP_KERNEL);
    spin_lock_init(&file->table_lock);
    return file->object_idr != NULL;
}

static int idr_alloc_handle(struct ciuki_radeon_kms_handles *h, struct drm_gem_object *obj)
{
    u32 i;
    for (i = 0; i < h->size; i++)
        if (!h->objs[i]) { h->objs[i] = obj; return (int)i + 1; }
    if (h->size >= HANDLES_MAX) return -ENOSPC;
    u32 size = h->size ? min(h->size * 2, HANDLES_MAX) : 16;
    struct drm_gem_object **objs = kcalloc(size, sizeof(*objs), GFP_KERNEL);
    if (!objs) return -ENOMEM;
    if (h->size) memcpy(objs, h->objs, h->size * sizeof(*objs));
    kfree(h->objs);
    h->objs = objs;
    h->size = size;
    h->objs[i] = obj;
    return (int)i + 1;
}

static struct drm_gem_object *idr_find_handle(struct ciuki_radeon_kms_handles *h, u32 handle)
{
    return handle && handle <= h->size ? h->objs[handle - 1] : NULL;
}

void drm_gem_private_object_init(struct drm_device *dev, struct drm_gem_object *obj, size_t size)
{
    BUG_ON((size & (PAGE_SIZE - 1)) != 0);
    obj->dev = dev;
    obj->filp = NULL;
    kref_init(&obj->refcount);
    obj->handle_count = 0;
    obj->size = size;
    dma_resv_init(&obj->_resv);
    if (!obj->resv) obj->resv = &obj->_resv;
    drm_vma_node_reset(&obj->vma_node);
}

void drm_gem_object_release(struct drm_gem_object *obj)
{
    WARN_ON(obj->dma_buf);
    dma_resv_fini(&obj->_resv);
    drm_vma_offset_remove(obj->dev->vma_offset_manager, &obj->vma_node); /* drm_gem_free_mmap_offset */
}

void drm_gem_object_free(struct kref *kref)
{
    struct drm_gem_object *obj = container_of(kref, struct drm_gem_object, refcount);
    if (WARN_ON(!obj->funcs || !obj->funcs->free)) return;
    obj->funcs->free(obj);
}

static void handle_put(struct drm_gem_object *obj)
{
    if (WARN_ON(obj->handle_count == 0)) return;
    if (--obj->handle_count == 0) drm_gem_object_put(obj);
}

int drm_gem_handle_create(struct drm_file *file_priv, struct drm_gem_object *obj, u32 *handlep)
{
    int ret;
    u32 handle;
    if (obj->handle_count++ == 0) drm_gem_object_get(obj);
    spin_lock(&file_priv->table_lock);
    ret = idr_alloc_handle(file_priv->object_idr, obj);
    spin_unlock(&file_priv->table_lock);
    if (ret < 0) goto err_unref;
    handle = (u32)ret;
    ret = drm_vma_node_allow(&obj->vma_node, file_priv);
    if (ret) goto err_remove;
    if (obj->funcs && obj->funcs->open) {
        ret = obj->funcs->open(obj, file_priv);
        if (ret) goto err_revoke;
    }
    *handlep = handle;
    return 0;
err_revoke:
    drm_vma_node_revoke(&obj->vma_node, file_priv);
err_remove:
    file_priv->object_idr->objs[handle - 1] = NULL;
err_unref:
    handle_put(obj);
    return ret;
}

static void release_handle(struct drm_file *file_priv, struct drm_gem_object *obj)
{
    if (obj->funcs && obj->funcs->close) obj->funcs->close(obj, file_priv);
    ciuki_radeon_kms_revoke(obj, file_priv); /* D3: the client's mappings of it end with the handle */
    drm_vma_node_revoke(&obj->vma_node, file_priv);
    handle_put(obj);
}

int drm_gem_handle_delete(struct drm_file *filp, u32 handle)
{
    struct drm_gem_object *obj;
    spin_lock(&filp->table_lock);
    obj = idr_find_handle(filp->object_idr, handle);
    if (obj) filp->object_idr->objs[handle - 1] = NULL;
    spin_unlock(&filp->table_lock);
    if (!obj) return -EINVAL;
    release_handle(filp, obj);
    return 0;
}

struct drm_gem_object *drm_gem_object_lookup(struct drm_file *filp, u32 handle)
{
    struct drm_gem_object *obj;
    spin_lock(&filp->table_lock);
    obj = idr_find_handle(filp->object_idr, handle);
    if (obj) drm_gem_object_get(obj);
    spin_unlock(&filp->table_lock);
    return obj;
}

void drm_gem_release(struct drm_device *dev, struct drm_file *file_private)
{
    struct ciuki_radeon_kms_handles *h = file_private->object_idr;
    (void)dev;
    if (!h) return;
    for (u32 i = 0; i < h->size; i++) {
        struct drm_gem_object *obj = h->objs[i];
        h->objs[i] = NULL;
        if (obj) release_handle(file_private, obj);
    }
    kfree(h->objs);
    kfree(h);
    file_private->object_idr = NULL;
}

/* ---- drm_prime.c: refused (no cross-process sharing) ----------------------- */
struct sg_table *drm_prime_pages_to_sg(struct drm_device *dev, struct page **pages, unsigned int nr_pages)
{ (void)dev; (void)pages; (void)nr_pages; return ERR_PTR(-EOPNOTSUPP); }
struct dma_buf *drm_gem_prime_export(struct drm_gem_object *obj, int flags) { (void)obj; (void)flags; return ERR_PTR(-EOPNOTSUPP); }
void drm_prime_gem_destroy(struct drm_gem_object *obj, struct sg_table *sg) { (void)obj; (void)sg; WARN_ON(1); }
int drm_prime_sg_to_dma_addr_array(struct sg_table *sgt, dma_addr_t *addrs, int max_pages)
{ (void)sgt; (void)addrs; (void)max_pages; return -EOPNOTSUPP; }
int drm_gem_prime_handle_to_fd(struct drm_device *dev, struct drm_file *file_priv, u32 handle, u32 flags, int *prime_fd)
{ (void)dev; (void)file_priv; (void)handle; (void)flags; (void)prime_fd; return -EOPNOTSUPP; }
int drm_gem_prime_fd_to_handle(struct drm_device *dev, struct drm_file *file_priv, int prime_fd, u32 *handle)
{ (void)dev; (void)file_priv; (void)prime_fd; (void)handle; return -EOPNOTSUPP; }
int drm_gem_prime_mmap(struct drm_gem_object *obj, struct vm_area_struct *vma) { (void)obj; (void)vma; return -EOPNOTSUPP; }
int drm_gem_mmap(struct file *filp, struct vm_area_struct *vma) { (void)filp; (void)vma; return -EOPNOTSUPP; }

/* ---- decision D3: client mappings ------------------------------------------ */
#define MAPS_MAX 1024u /* live mappings for all clients; bounded */
static struct map {
    struct drm_file *file;
    void *client;
    struct ttm_buffer_object *bo;
    u64 offset;
    u32 pages;
} maps[MAPS_MAX];

int ciuki_radeon_kms_map_add(struct drm_file *file, void *client, struct ttm_buffer_object *bo, u64 offset, u32 pages)
{
    for (unsigned i = 0; i < MAPS_MAX; i++)
        if (!maps[i].file) {
            /* The mapping holds the object, as a Linux vma does (ttm_bo_vm_open). */
            ttm_bo_get(bo);
            maps[i] = (struct map){file, client, bo, offset, pages};
            ciuki_radeon_kms_adapter.maps_live++;
            return 0;
        }
    return -ENOSPC;
}

static void map_drop(struct map *m)
{
    struct ttm_buffer_object *bo = m->bo;
    ciuki_radeon_kms_unmap_client(m->client, m->offset, m->pages);
    memset(m, 0, sizeof(*m));
    ciuki_radeon_kms_adapter.maps_live--;
    ciuki_radeon_kms_adapter.revokes++;
    ttm_bo_put(bo);
}

int ciuki_radeon_kms_map_remove(struct drm_file *file, u64 offset)
{
    for (unsigned i = 0; i < MAPS_MAX; i++)
        if (maps[i].file == file && maps[i].offset == offset) { map_drop(&maps[i]); return 0; }
    return -EINVAL;
}

/* obj and file NULL never both; obj NULL: every mapping of the client. The
 * object reference a mapping holds is dropped last, so a revoke never
 * destroys the object its caller is working on (ttm_bo_unmap_virtual during
 * a move holds its own reference, as Linux's caller does). */
void ciuki_radeon_kms_revoke(struct drm_gem_object *obj, struct drm_file *file)
{
    for (unsigned i = 0; i < MAPS_MAX; i++) {
        if (!maps[i].file) continue;
        if (obj && &maps[i].bo->base != obj) continue;
        if (file && maps[i].file != file) continue;
        map_drop(&maps[i]);
    }
}
