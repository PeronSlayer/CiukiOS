/* SPDX-License-Identifier: GPL-2.0-only
 * fx-i915 round 2: the DRM core the i915 units call (platform glue; the
 * "thin adapter" of directive fx-i915 round 2).
 *
 * Linux v6.1.100 provides these in drivers/gpu/drm (drm_file.c, drm_gem.c,
 * drm_ioctl.c, drm_managed.c, drm_auth.c). The shared linuxdrm layer of
 * docs/design/gpu-platform-complete.md (fx-gpuplat round 2, not merged when
 * this was written) compiles those units unchanged for every whole-module
 * port; until it lands, this file reproduces the parts the i915 module
 * reaches, each naming the upstream function and lines it follows, and is
 * replaced by linuxdrm_bind/open/ioctl when that layer is merged
 * (f7-family-intel-gen2-gen3.md section 13, "Thin adapters"):
 *  - drm_file: drm_file_alloc (drm_file.c 145-200) and drm_file_free
 *    (drm_file.c 240-300) with i915_driver_open/postclose (i915_driver.c
 *    1030-1072);
 *  - GEM: drm_gem_private_object_init (drm_gem.c 149-165), handles
 *    (drm_gem_handle_create_tail 360-410, drm_gem_handle_delete 300-330,
 *    drm_gem_object_release_handle 245-265, drm_gem_release 905-915),
 *    flink/open (drm_gem_flink_ioctl 520-560, drm_gem_open_ioctl 580-620)
 *    with CiukiOS's rule that a name opens only in the file that made it
 *    (gpu-platform-complete.md section 3: no cross-process sharing; the
 *    DRI2 buffers of a client are its own);
 *  - drm_ioctl (drm_ioctl.c 770-890): the argument sizes and copies,
 *    drm_ioctl_permit (520-545), the i915 table (i915_driver.c 1835-1893:
 *    the entries of units the port compiles; the others (i915_ioctl.c
 *    REG_READ, mman, display, overlay, perf, query, userptr) have no function
 *    and fail with -EINVAL, as drm_ioctl does for a NULL func);
 *  - drm_managed.c: device-managed actions run at destroy. */
#include "port.h"
#include <drm/drm_ioctl.h>
#include <drm/drm_managed.h>
#include <drm/drm_auth.h>
#include <drm/drm_vma_manager.h>
#include <drm/drm_prime.h>
#include "gem/i915_gem_context.h"
#include "gem/i915_gem_ioctls.h"
#include "gem/i915_gem_create.h"
#include "gem/i915_gem_domain.h"
#include "gem/i915_gem_tiling.h"
#include "gem/i915_gem_object.h"
#include "i915_getparam.h"
#include "i915_drm_client.h"
#include "i915_file_private.h"

int drm_noop(struct drm_device *dev, void *data, struct drm_file *file_priv) { return 0; }
int drm_invalid_op(struct drm_device *dev, void *data, struct drm_file *file_priv) { return -EINVAL; }

/* ---- GEM objects and handles ------------------------------------------- */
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
    INIT_LIST_HEAD(&obj->lru_node);
}
void drm_gem_object_free(struct kref *kref)
{
    struct drm_gem_object *obj = container_of(kref, struct drm_gem_object, refcount);
    if (WARN_ON(!obj->funcs->free)) return;
    obj->funcs->free(obj);
}
/* drm_gem.c drm_gem_object_lookup (objects_lookup 680-700): a reference. */
struct drm_gem_object *drm_gem_object_lookup(struct drm_file *filp, u32 handle)
{
    spin_lock(&filp->table_lock);
    struct drm_gem_object *obj = idr_find(&filp->object_idr, handle);
    if (obj) drm_gem_object_get(obj);
    spin_unlock(&filp->table_lock);
    return obj;
}
/* No mmap offsets are created (the client's maps are copies). */
void drm_gem_free_mmap_offset(struct drm_gem_object *obj) { }
void drm_vma_node_revoke(struct drm_vma_offset_node *node, struct drm_file *tag) { }
void drm_vma_offset_remove(struct drm_vma_offset_manager *mgr, struct drm_vma_offset_node *node) { }
void drm_prime_gem_destroy(struct drm_gem_object *obj, struct sg_table *sg) { ciuki_i915_fault("prime_import"); }
/* drm_auth.c: the client holds the display owner's lease, its master. */
bool drm_is_current_master(struct drm_file *fpriv) { return fpriv && fpriv->is_master; }

struct ciuki_name { struct drm_gem_object *obj; struct drm_file *file; };
static void drop_name(struct drm_gem_object *obj)
{
    struct i915_port *p = ciuki_i915_current;
    if (!obj->name) return;
    struct ciuki_name *n = idr_remove(&p->names, obj->name);
    kfree(n);
    obj->name = 0;
    drm_gem_object_put(obj);          /* the name's reference (drm_gem_object_handle_free) */
}
static int handle_create_tail(struct drm_file *file, struct drm_gem_object *obj, u32 *handlep)
{
    struct drm_device *dev = obj->dev;
    if (obj->handle_count++ == 0) drm_gem_object_get(obj);   /* drm_gem_object_handle_get */
    idr_preload(GFP_KERNEL);
    int ret = idr_alloc(&file->object_idr, obj, 1, 0, GFP_NOWAIT);
    idr_preload_end();
    mutex_unlock(&dev->object_name_lock);
    if (ret < 0) goto err;
    u32 handle = (u32)ret;
    if (obj->funcs->open) {
        ret = obj->funcs->open(obj, file);
        if (ret) { idr_remove(&file->object_idr, handle); goto err; }
    }
    *handlep = handle;
    return 0;
err:
    if (--obj->handle_count == 0) { drop_name(obj); drm_gem_object_put(obj); }
    return ret;
}
int drm_gem_handle_create(struct drm_file *file_priv, struct drm_gem_object *obj, u32 *handlep)
{
    mutex_lock(&obj->dev->object_name_lock);
    return handle_create_tail(file_priv, obj, handlep);
}
static int release_handle(int id, void *ptr, void *data)
{
    struct drm_file *file = data;
    struct drm_gem_object *obj = ptr;
    if (obj->funcs->close) obj->funcs->close(obj, file);
    if (--obj->handle_count == 0) drop_name(obj);
    drm_gem_object_put(obj);
    return 0;
}
static int handle_delete(struct drm_file *file, u32 handle)
{
    struct drm_gem_object *obj = idr_replace(&file->object_idr, NULL, handle);
    if (IS_ERR_OR_NULL(obj)) return -EINVAL;
    release_handle((int)handle, obj, file);
    idr_remove(&file->object_idr, handle);
    return 0;
}
static int gem_close_ioctl(struct drm_device *dev, void *data, struct drm_file *file)
{
    struct drm_gem_close *args = data;
    return handle_delete(file, args->handle);
}
static int gem_flink_ioctl(struct drm_device *dev, void *data, struct drm_file *file)
{
    struct i915_port *p = ciuki_i915_current;
    struct drm_gem_flink *args = data;
    struct drm_gem_object *obj = drm_gem_object_lookup(file, args->handle);
    if (!obj) return -ENOENT;
    int ret = 0;
    mutex_lock(&dev->object_name_lock);
    if (obj->handle_count == 0) { ret = -ENOENT; goto out; }
    if (!obj->name) {
        struct ciuki_name *n = kzalloc(sizeof(*n), GFP_KERNEL);
        if (!n) { ret = -ENOMEM; goto out; }
        ret = idr_alloc(&p->names, n, 1, 0, GFP_KERNEL);
        if (ret < 0) { kfree(n); goto out; }
        n->obj = obj; n->file = file;
        obj->name = ret;
        drm_gem_object_get(obj);
        ret = 0;
    }
    args->name = (u64)obj->name;
out:
    mutex_unlock(&dev->object_name_lock);
    drm_gem_object_put(obj);
    return ret;
}
static int gem_open_ioctl(struct drm_device *dev, void *data, struct drm_file *file)
{
    struct i915_port *p = ciuki_i915_current;
    struct drm_gem_open *args = data;
    mutex_lock(&dev->object_name_lock);
    struct ciuki_name *n = idr_find(&p->names, (unsigned long)args->name);
    if (!n || n->file != file) { mutex_unlock(&dev->object_name_lock); return -ENOENT; }
    struct drm_gem_object *obj = n->obj;
    drm_gem_object_get(obj);
    u32 handle;
    int ret = handle_create_tail(file, obj, &handle);
    if (!ret) { args->handle = handle; args->size = obj->size; }
    drm_gem_object_put(obj);
    return ret;
}

/* ---- drm_managed.c ------------------------------------------------------ */
int __drmm_add_action_or_reset(struct drm_device *dev, drmres_release_t action, void *data, const char *name)
{
    struct i915_port *p = ciuki_i915_current;
    struct ciuki_drmm *m = kzalloc(sizeof(*m), GFP_KERNEL);
    if (!m) { action(dev, data); return -ENOMEM; }
    m->action = action; m->data = data;
    list_add(&m->link, &p->drmm);
    return 0;
}
static void drmm_free(struct drm_device *dev, void *data) { kfree(data); }
void *drmm_kmalloc(struct drm_device *dev, size_t size, gfp_t gfp)
{
    void *ptr = kmalloc(size, gfp);
    if (ptr && __drmm_add_action_or_reset(dev, drmm_free, ptr, "kmalloc")) return NULL;
    return ptr;
}
static void drmm_release(struct i915_port *p)
{
    while (!list_empty(&p->drmm)) {   /* reverse order of addition (drm_managed_release) */
        struct ciuki_drmm *m = list_first_entry(&p->drmm, struct ciuki_drmm, link);
        list_del(&m->link);
        m->action(&p->i915->drm, m->data);
        kfree(m);
    }
}

/* ---- the device's core state ------------------------------------------- */
int ciuki_i915_drm_init(struct i915_port *p)
{
    struct drm_device *dev = &p->i915->drm;
    mutex_init(&dev->object_name_lock);
    idr_init_base(&dev->object_name_idr, 1);
    idr_init_base(&p->names, 1);
    INIT_LIST_HEAD(&dev->filelist);
    mutex_init(&dev->filelist_mutex);
    dev->anon_inode = &p->anon_inode;
    p->minor.index = 0;
    p->minor.type = DRM_MINOR_PRIMARY;
    p->minor.dev = dev;
    dev->primary = &p->minor;
    return 0;
}
void ciuki_i915_drm_fini(struct i915_port *p)
{
    drmm_release(p);
    idr_destroy(&p->names);
    idr_destroy(&p->i915->drm.object_name_idr);
}

/* ---- the ioctl table --------------------------------------------------- */
static int reject_pin_ioctl(struct drm_device *dev, void *data, struct drm_file *file) { return -ENODEV; }
/* i915_driver.c 1835-1893, in order. NULL: the handler's unit is not part
 * of the port (mmap: copies instead of mappings; display, overlay, perf,
 * query, userptr: not offered), so drm_ioctl's "no function" -EINVAL. */
static const struct drm_ioctl_desc i915_ioctls[] = {
    DRM_IOCTL_DEF_DRV(I915_INIT, drm_noop, DRM_AUTH|DRM_MASTER|DRM_ROOT_ONLY),
    DRM_IOCTL_DEF_DRV(I915_FLUSH, drm_noop, DRM_AUTH),
    DRM_IOCTL_DEF_DRV(I915_FLIP, drm_noop, DRM_AUTH),
    DRM_IOCTL_DEF_DRV(I915_BATCHBUFFER, drm_noop, DRM_AUTH),
    DRM_IOCTL_DEF_DRV(I915_IRQ_EMIT, drm_noop, DRM_AUTH),
    DRM_IOCTL_DEF_DRV(I915_IRQ_WAIT, drm_noop, DRM_AUTH),
    DRM_IOCTL_DEF_DRV(I915_GETPARAM, i915_getparam_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_SETPARAM, drm_noop, DRM_AUTH|DRM_MASTER|DRM_ROOT_ONLY),
    DRM_IOCTL_DEF_DRV(I915_ALLOC, drm_noop, DRM_AUTH),
    DRM_IOCTL_DEF_DRV(I915_FREE, drm_noop, DRM_AUTH),
    DRM_IOCTL_DEF_DRV(I915_INIT_HEAP, drm_noop, DRM_AUTH|DRM_MASTER|DRM_ROOT_ONLY),
    DRM_IOCTL_DEF_DRV(I915_CMDBUFFER, drm_noop, DRM_AUTH),
    DRM_IOCTL_DEF_DRV(I915_DESTROY_HEAP, drm_noop, DRM_AUTH|DRM_MASTER|DRM_ROOT_ONLY),
    DRM_IOCTL_DEF_DRV(I915_SET_VBLANK_PIPE, drm_noop, DRM_AUTH|DRM_MASTER|DRM_ROOT_ONLY),
    DRM_IOCTL_DEF_DRV(I915_GET_VBLANK_PIPE, drm_noop, DRM_AUTH),
    DRM_IOCTL_DEF_DRV(I915_VBLANK_SWAP, drm_noop, DRM_AUTH),
    DRM_IOCTL_DEF_DRV(I915_HWS_ADDR, drm_noop, DRM_AUTH|DRM_MASTER|DRM_ROOT_ONLY),
    DRM_IOCTL_DEF_DRV(I915_GEM_INIT, drm_noop, DRM_AUTH|DRM_MASTER|DRM_ROOT_ONLY),
    DRM_IOCTL_DEF_DRV(I915_GEM_EXECBUFFER, drm_invalid_op, DRM_AUTH),
    DRM_IOCTL_DEF_DRV(I915_GEM_EXECBUFFER2_WR, i915_gem_execbuffer2_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_GEM_PIN, reject_pin_ioctl, DRM_AUTH|DRM_ROOT_ONLY),
    DRM_IOCTL_DEF_DRV(I915_GEM_UNPIN, reject_pin_ioctl, DRM_AUTH|DRM_ROOT_ONLY),
    DRM_IOCTL_DEF_DRV(I915_GEM_BUSY, i915_gem_busy_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_GEM_SET_CACHING, i915_gem_set_caching_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_GEM_GET_CACHING, i915_gem_get_caching_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_GEM_THROTTLE, i915_gem_throttle_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_GEM_ENTERVT, drm_noop, DRM_AUTH|DRM_MASTER|DRM_ROOT_ONLY),
    DRM_IOCTL_DEF_DRV(I915_GEM_LEAVEVT, drm_noop, DRM_AUTH|DRM_MASTER|DRM_ROOT_ONLY),
    DRM_IOCTL_DEF_DRV(I915_GEM_CREATE, i915_gem_create_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_GEM_CREATE_EXT, i915_gem_create_ext_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_GEM_PREAD, i915_gem_pread_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_GEM_PWRITE, i915_gem_pwrite_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_GEM_MMAP, NULL, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_GEM_MMAP_OFFSET, NULL, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_GEM_SET_DOMAIN, i915_gem_set_domain_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_GEM_SW_FINISH, i915_gem_sw_finish_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_GEM_SET_TILING, i915_gem_set_tiling_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_GEM_GET_TILING, i915_gem_get_tiling_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_GEM_GET_APERTURE, i915_gem_get_aperture_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_GET_PIPE_FROM_CRTC_ID, NULL, 0),
    DRM_IOCTL_DEF_DRV(I915_GEM_MADVISE, i915_gem_madvise_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_OVERLAY_PUT_IMAGE, NULL, DRM_MASTER),
    DRM_IOCTL_DEF_DRV(I915_OVERLAY_ATTRS, NULL, DRM_MASTER),
    DRM_IOCTL_DEF_DRV(I915_SET_SPRITE_COLORKEY, NULL, DRM_MASTER),
    DRM_IOCTL_DEF_DRV(I915_GET_SPRITE_COLORKEY, drm_noop, DRM_MASTER),
    DRM_IOCTL_DEF_DRV(I915_GEM_WAIT, i915_gem_wait_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_GEM_CONTEXT_CREATE_EXT, i915_gem_context_create_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_GEM_CONTEXT_DESTROY, i915_gem_context_destroy_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_REG_READ, NULL, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_GET_RESET_STATS, i915_gem_context_reset_stats_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_GEM_USERPTR, NULL, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_GEM_CONTEXT_GETPARAM, i915_gem_context_getparam_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_GEM_CONTEXT_SETPARAM, i915_gem_context_setparam_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_PERF_OPEN, NULL, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_PERF_ADD_CONFIG, NULL, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_PERF_REMOVE_CONFIG, NULL, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_QUERY, NULL, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_GEM_VM_CREATE, i915_gem_vm_create_ioctl, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(I915_GEM_VM_DESTROY, i915_gem_vm_destroy_ioctl, DRM_RENDER_ALLOW),
};
/* drm_ioctl.c drm_ioctls[]: the core entries a GEM client of this module
 * uses (the rest are -EINVAL: no core function in the port). */
static const struct drm_ioctl_desc core_ioctls[] = {
    [DRM_IOCTL_NR(DRM_IOCTL_GEM_CLOSE)] = { DRM_IOCTL_GEM_CLOSE, DRM_RENDER_ALLOW, gem_close_ioctl, "DRM_IOCTL_GEM_CLOSE" },
    [DRM_IOCTL_NR(DRM_IOCTL_GEM_FLINK)] = { DRM_IOCTL_GEM_FLINK, DRM_AUTH, gem_flink_ioctl, "DRM_IOCTL_GEM_FLINK" },
    [DRM_IOCTL_NR(DRM_IOCTL_GEM_OPEN)] = { DRM_IOCTL_GEM_OPEN, DRM_AUTH, gem_open_ioctl, "DRM_IOCTL_GEM_OPEN" },
};
static const struct drm_ioctl_desc *lookup(u32 cmd)
{
    unsigned nr = DRM_IOCTL_NR(cmd);
    if (nr >= DRM_COMMAND_BASE && nr < DRM_COMMAND_END) {
        unsigned index = nr - DRM_COMMAND_BASE;
        return index < ARRAY_SIZE(i915_ioctls) ? &i915_ioctls[index] : NULL;
    }
    return nr < ARRAY_SIZE(core_ioctls) && core_ioctls[nr].func ? &core_ioctls[nr] : NULL;
}
/* drm_ioctl_permit (drm_ioctl.c 520-545). */
static int permit(u32 flags, struct drm_file *file)
{
    if ((flags & DRM_ROOT_ONLY) && !capable(CAP_SYS_ADMIN)) return -EACCES;
    if ((flags & DRM_AUTH) && !drm_is_render_client(file) && !file->authenticated) return -EACCES;
    if ((flags & DRM_MASTER) && !drm_is_current_master(file)) return -EACCES;
    if (!(flags & DRM_RENDER_ALLOW) && drm_is_render_client(file)) return -EACCES;
    return 0;
}
uint32_t i915_port_ioctl_out(uint32_t cmd, uint32_t bytes)
{
    const struct drm_ioctl_desc *d = lookup(cmd);
    if (!d || !d->func || bytes != _IOC_SIZE(cmd) || !(cmd & d->cmd & IOC_OUT)) return 0;
    return _IOC_SIZE(cmd);
}

/* ---- files -------------------------------------------------------------- */
int i915_port_open(struct i915_port *p, uint32_t pid, struct i915_port_file **out)
{
    if (!p || !out) return -EINVAL;
    ciuki_i915_enter(p);
    int err = -ENODEV;
    /* A client needs the render engine (gen3: not before the IFP lease). */
    if (p->fault || !p->gt_init || !p->io.valid(p->io.ctx)) goto out;
    struct i915_port_file *f = kzalloc(sizeof(*f), GFP_KERNEL);
    err = -ENOMEM;
    if (!f) goto out;
    struct drm_file *file = &f->file;
    f->port = p;
    f->pid.nr = (int)pid;
    /* drm_file_alloc (drm_file.c 145-200) on the primary node, as the
     * lease holder (authenticated master). */
    file->pid = &f->pid;
    file->minor = &p->minor;
    file->authenticated = true;
    file->is_master = true;
    INIT_LIST_HEAD(&file->lhead);
    INIT_LIST_HEAD(&file->fbs);
    mutex_init(&file->fbs_lock);
    INIT_LIST_HEAD(&file->blobs);
    INIT_LIST_HEAD(&file->pending_event_list);
    INIT_LIST_HEAD(&file->event_list);
    init_waitqueue_head(&file->event_wait);
    file->event_space = 4096;
    spin_lock_init(&file->master_lookup_lock);
    mutex_init(&file->event_read_lock);
    idr_init_base(&file->object_idr, 1);      /* drm_gem_open */
    spin_lock_init(&file->table_lock);
    err = i915_gem_open(p->i915, file);       /* i915_driver_open */
    if (err) { idr_destroy(&file->object_idr); kfree(f); goto out; }
    f->opened = true;
    list_add_tail(&f->link, &p->files);
    p->stats.files++;
    *out = f;
out:
    ciuki_i915_leave();
    return err;
}
int i915_port_close(struct i915_port_file *f)
{
    if (!f) return 0;
    struct i915_port *p = f->port;
    ciuki_i915_enter(p);
    struct drm_file *file = &f->file;
    /* drm_file_free: drm_gem_release, then i915_driver_postclose. */
    idr_for_each(&file->object_idr, release_handle, file);
    idr_destroy(&file->object_idr);
    i915_gem_context_close(file);
    struct drm_i915_file_private *file_priv = file->driver_priv;
    i915_drm_client_put(file_priv->client);
    kfree(file_priv);
    i915_gem_flush_free_objects(p->i915);
    /* Flink names this file made die with it (the name's reference). */
    struct ciuki_name *n;
    int id;
    idr_for_each_entry(&p->names, n, id) if (n->file == file) drop_name(n->obj);
    list_del(&f->link);
    p->stats.files--;
    kfree(f);
    ciuki_i915_leave();
    return 0;
}
int i915_port_ioctl(struct i915_port_file *f, uint32_t cmd, void *argument, uint32_t bytes, const struct i915_port_user *user)
{
    if (!f || (bytes && !argument) || bytes != _IOC_SIZE(cmd)) return -EINVAL;
    struct i915_port *p = f->port;
    const struct drm_ioctl_desc *d = lookup(cmd);
    if (!d) return -EINVAL;
    ciuki_i915_enter(p);
    int ret = -EIO;
    if (p->fault || !p->io.valid(p->io.ctx)) goto out;
    p->stats.ioctls++;
    /* drm_ioctl: the sizes of the caller's and the table's records. */
    u32 drv_size = _IOC_SIZE(d->cmd), in_size = _IOC_SIZE(cmd), out_size = in_size;
    if (!(cmd & d->cmd & IOC_IN)) in_size = 0;
    if (!(cmd & d->cmd & IOC_OUT)) out_size = 0;
    u32 ksize = max(max(in_size, out_size), drv_size);
    if (!d->func) { ret = -EINVAL; goto out; }
    u8 stack_kdata[128], *kdata = stack_kdata;
    if (ksize > sizeof(stack_kdata)) { kdata = kmalloc(ksize, GFP_KERNEL); if (!kdata) { ret = -ENOMEM; goto out; } }
    if (in_size) memcpy(kdata, argument, in_size);
    if (ksize > in_size) memset(kdata + in_size, 0, ksize - in_size);
    ret = permit(d->flags, &f->file);
    if (!ret) {
        p->user = user;
        ret = d->func(&p->i915->drm, kdata, &f->file);
        p->user = NULL;
    }
    if (out_size) memcpy(argument, kdata, out_size);
    if (kdata != stack_kdata) kfree(kdata);
out:
    ciuki_i915_leave();
    return ret;
}
int i915_port_pread(struct i915_port_file *f, uint32_t handle, uint64_t offset, uint64_t bytes, uint64_t to,
                    const struct i915_port_user *user)
{
    struct drm_i915_gem_pread pr = { .handle = handle, .offset = offset, .size = bytes, .data_ptr = to };
    return i915_port_ioctl(f, DRM_IOCTL_I915_GEM_PREAD, &pr, sizeof(pr), user);
}
