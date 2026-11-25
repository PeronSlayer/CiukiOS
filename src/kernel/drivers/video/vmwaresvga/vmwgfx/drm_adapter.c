/* SPDX-License-Identifier: GPL-2.0-only
 * fx-svga round 2: the thin DRM core adapter of the vmwgfx port.
 *
 * The unmodified vmwgfx module calls the Linux v6.1.100 DRM core for device
 * allocation and registration (drm_drv.c), DRM file open/release
 * (drm_file.c), ioctl dispatch (drm_ioctl.c), master queries (drm_auth.c),
 * managed resources (drm_managed.c) and a few helpers. fx-gpuplat round 2
 * compiles those files unchanged in src/kernel/drivers/video/linuxdrm
 * (docs/design/gpu-platform-complete.md 4.1-4.3, 5); until the port binds
 * through linuxdrm, this file provides the subset vmwgfx uses, each
 * function copied from or reduced to the cited upstream lines. The GEM core
 * (drm_gem.c) and the vma offset manager are already the upstream units.
 * Every reduction is listed in third_party/linux-vmwgfx-6.1.100/PATCHES.md
 * ("linuxdrm adapter") and disappears with the adapter. */
#include "port.h"
#include <drm/drm_drv.h>
#include <drm/drm_file.h>
#include <drm/drm_ioctl.h>
#include <drm/drm_managed.h>
#include <drm/drm_auth.h>
#include <drm/drm_print.h>
#include <drm/drm_aperture.h>
#include <drm/drm_framebuffer.h>
#include <drm/drm_prime.h>
#include <drm/drm_cache.h>
#include <drm/ttm/ttm_bo_api.h>
#include "drm_internal.h"

/* ---- drm_managed.c (6.1.100 :34-170): actions run in reverse order at the
 * device's release; drmm_kmalloc memory is freed there too. */
struct drmm_node { struct list_head link; drmres_release_t release; void *data; size_t bytes; };

int __drmm_add_action(struct drm_device *dev, drmres_release_t action, void *data, const char *name)
{
    struct drmm_node *n = kzalloc(sizeof(*n), GFP_KERNEL);
    (void)name;
    if (!n) return -ENOMEM;
    n->release = action;
    n->data = data;
    list_add(&n->link, &dev->managed.resources);
    return 0;
}

void *drmm_kmalloc(struct drm_device *dev, size_t size, gfp_t gfp)
{
    struct drmm_node *n = kmalloc(sizeof(*n) + size, gfp);
    if (!n) return NULL;
    memset(n, 0, sizeof(*n));
    n->bytes = size;
    if (gfp & __GFP_ZERO) memset(n + 1, 0, size);
    list_add(&n->link, &dev->managed.resources);
    return n + 1;
}

/* drm_managed_release (drm_managed.c:67-87), then the final kfree of the
 * container (drmm_add_final_kfree). */
static void managed_release(struct drm_device *dev, void *container)
{
    struct drmm_node *n, *t;
    list_for_each_entry_safe(n, t, &dev->managed.resources, link) {
        list_del(&n->link);
        if (n->release) n->release(dev, n->data);
        kfree(n);
    }
    kfree(container);
}

/* ---- drm_drv.c ------------------------------------------------------------
 * __devm_drm_dev_alloc (:685-703) with drm_dev_init (:585-660): one primary
 * and one render minor (no chrdev registration: CiukiOS's /dev/dri/card0 is
 * the render3d service), an anonymous inode without a mapping (client
 * mappings are the owner's, fx-gpuplat D2), the upstream drm_gem_init. The
 * devres action that puts the device at unbind is the port's
 * ciuki_vmw_drm_release (device.c, after the module's remove). */
struct adapter_dev {
    void *container;
    struct drm_minor primary, render;
    struct inode inode;
    struct drm_master *master;
    bool registered;
};
static struct adapter_dev adapter;

void *__devm_drm_dev_alloc(struct device *parent, const struct drm_driver *driver, size_t size, size_t offset)
{
    struct drm_device *dev;
    void *container;
    int ret;

    if (adapter.container) return ERR_PTR(-EBUSY);   /* one display owner per boot */
    container = kzalloc(size, GFP_KERNEL);
    if (!container) return ERR_PTR(-ENOMEM);
    dev = (struct drm_device *)((u8 *)container + offset);

    kref_init(&dev->ref);
    dev->dev = get_device(parent);
    dev->driver = driver;
    INIT_LIST_HEAD(&dev->managed.resources);
    spin_lock_init(&dev->managed.lock);
    dev->driver_features = ~0u;
    INIT_LIST_HEAD(&dev->filelist);
    INIT_LIST_HEAD(&dev->filelist_internal);
    INIT_LIST_HEAD(&dev->clientlist);
    INIT_LIST_HEAD(&dev->vblank_event_list);
    spin_lock_init(&dev->event_lock);
    mutex_init(&dev->struct_mutex);
    mutex_init(&dev->filelist_mutex);
    mutex_init(&dev->clientlist_mutex);
    mutex_init(&dev->master_mutex);

    memset(&adapter, 0, sizeof(adapter));
    adapter.container = container;
    dev->anon_inode = &adapter.inode;
    adapter.primary.type = DRM_MINOR_PRIMARY;
    adapter.primary.index = 0;
    adapter.primary.dev = dev;
    dev->primary = &adapter.primary;
    if (drm_core_check_feature(dev, DRIVER_RENDER)) {
        adapter.render.type = DRM_MINOR_RENDER;
        adapter.render.index = 128;
        adapter.render.dev = dev;
        dev->render = &adapter.render;
    }
    if (drm_core_check_feature(dev, DRIVER_GEM)) {
        ret = drm_gem_init(dev);
        if (ret) {
            DRM_ERROR("Cannot initialize graphics execution manager (GEM)\n");
            managed_release(dev, container);
            memset(&adapter, 0, sizeof(adapter));
            return ERR_PTR(ret);
        }
    }
    dev->unique = (char *)"vmwgfx";
    return container;
}

/* The devres release of __devm_drm_dev_alloc: drm_dev_put's last reference
 * (drm_dev_release, :776-790; vmwgfx has no driver->release). */
void ciuki_vmw_drm_release(struct drm_device *dev)
{
    void *container = adapter.container;
    if (!container || !dev) return;
    if (adapter.master) { kfree(adapter.master); adapter.master = NULL; }
    managed_release(dev, container);
    memset(&adapter, 0, sizeof(adapter));
}

/* drm_dev_register (:885-939) / drm_dev_unregister (:957-982): minors and
 * sysfs are CiukiOS registration; no driver->load or ->unload in vmwgfx. */
int drm_dev_register(struct drm_device *dev, unsigned long flags)
{
    (void)flags;
    dev->registered = true;
    adapter.registered = true;
    return 0;
}

void drm_dev_unregister(struct drm_device *dev)
{
    dev->registered = false;
    adapter.registered = false;
}

/* drm_dev_enter/exit (:432-468): the srcu read side without hot-unplug. */
bool drm_dev_enter(struct drm_device *dev, int *idx)
{
    *idx = 0;
    return !dev->unplugged;
}

void drm_dev_exit(int idx) { (void)idx; }

/* drm_aperture.c: removing the firmware framebuffer is the display owner's
 * business (fx-gpuplat section 3, vgaarb/drm_aperture row). */
int drm_aperture_remove_conflicting_pci_framebuffers(struct pci_dev *pdev, const struct drm_driver *req_driver)
{
    (void)pdev; (void)req_driver;
    return 0;
}

/* drm_nomodeset.c: no "nomodeset" option in CiukiOS. */
bool drm_firmware_drivers_only(void) { return false; }

/* drm_sysfs.c: hotplug uevents are registration. */
void drm_sysfs_hotplug_event(struct drm_device *dev) { (void)dev; }

/* ---- drm_auth.c: the lease holder is the master (fx-gpuplat 3/4.2) -------- */
bool drm_is_current_master(struct drm_file *fpriv) { return fpriv->is_master; }

struct drm_master *drm_file_get_master(struct drm_file *file_priv)
{
    struct drm_master *m = file_priv->master;
    if (m) kref_get(&m->refcount);
    return m;
}

static void master_free(struct kref *k)
{
    struct drm_master *m = container_of(k, struct drm_master, refcount);
    if (m == adapter.master) adapter.master = NULL;
    kfree(m);
}

void drm_master_put(struct drm_master **master)
{
    if (*master) kref_put(&(*master)->refcount, master_free);
    *master = NULL;
}

/* ---- drm_file.c --------------------------------------------------------------
 * drm_open (:405-436) with drm_open_helper (:329-399) and drm_file_alloc
 * (:149-209): the minor is the inode's (i_private, set by the port's open),
 * file->authenticated is true (CiukiOS opens a DRM file only for a client
 * holding the render3d lease; fx-gpuplat: "DRM_AUTH means this client's
 * lease"), a master client gets the device's master (drm_master_open). No
 * syncobjs (no DRIVER_SYNCOBJ in vmwgfx), no PRIME file state (export is
 * refused). */
int drm_open(struct inode *inode, struct file *filp)
{
    struct drm_minor *minor = inode->i_private;
    struct drm_device *dev = minor->dev;
    struct drm_file *file;
    int ret;

    if (!adapter.registered) return -ENODEV;
    file = kzalloc(sizeof(*file), GFP_KERNEL);
    if (!file) return -ENOMEM;
    file->minor = minor;
    file->authenticated = true;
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
    if (drm_core_check_feature(dev, DRIVER_GEM)) drm_gem_open(dev, file);
    if (dev->driver->open) {
        ret = dev->driver->open(dev, file);
        if (ret < 0) {
            if (drm_core_check_feature(dev, DRIVER_GEM)) drm_gem_release(dev, file);
            kfree(file);
            return ret;
        }
    }
    filp->private_data = file;
    file->filp = filp;
    /* drm_master_open (drm_auth.c:333-352, from drm_open_helper when the
     * file is a primary client): with no current master the file becomes
     * it (drm_new_set_master; vmw_master_set is the driver's hook), else it
     * holds a reference of the current master; render clients get no
     * master object. Round 3: the same rule linuxdrm_open follows (its
     * render flag), replacing round 2's explicit master flag. */
    if (drm_is_primary_client(file)) {
        if (!adapter.master) {
            adapter.master = kzalloc(sizeof(*adapter.master), GFP_KERNEL);
            if (adapter.master) {
                kref_init(&adapter.master->refcount);
                adapter.master->dev = dev;
                file->master = adapter.master;
                file->is_master = 1;
                if (dev->driver->master_set) dev->driver->master_set(dev, file, true);
            }
        } else {
            kref_get(&adapter.master->refcount);
            file->master = adapter.master;
        }
    }
    mutex_lock(&dev->filelist_mutex);
    list_add(&file->lhead, &dev->filelist);
    mutex_unlock(&dev->filelist_mutex);
    return 0;
}

/* drm_events_release (drm_file.c:205-227), copied: pending events lose
 * their file, unconsumed ones are freed. */
static void drm_events_release(struct drm_file *file_priv)
{
	struct drm_device *dev = file_priv->minor->dev;
	struct drm_pending_event *e, *et;
	unsigned long flags;

	spin_lock_irqsave(&dev->event_lock, flags);

	/* Unlink pending events */
	list_for_each_entry_safe(e, et, &file_priv->pending_event_list,
				 pending_link) {
		list_del(&e->pending_link);
		e->file_priv = NULL;
	}

	/* Remove unconsumed events */
	list_for_each_entry_safe(e, et, &file_priv->event_list, link) {
		list_del(&e->link);
		kfree(e);
	}

	spin_unlock_irqrestore(&dev->event_lock, flags);
}

/* drm_release (:479-497) with drm_close_helper (:294-305) and drm_file_free
 * (:239-292), in upstream order: events, GEM handles, master, postclose. */
int drm_release(struct inode *inode, struct file *filp)
{
    struct drm_file *file = filp->private_data;
    struct drm_device *dev = file->minor->dev;
    (void)inode;

    mutex_lock(&dev->filelist_mutex);
    list_del(&file->lhead);
    mutex_unlock(&dev->filelist_mutex);
    drm_events_release(file);                           /* drm_file_free :262 */
    if (drm_core_check_feature(dev, DRIVER_GEM)) drm_gem_release(dev, file);
    if (file->is_master && dev->driver->master_drop) dev->driver->master_drop(dev, file);
    if (file->master) drm_master_put(&file->master);   /* drm_master_release (drm_auth.c:354-380) */
    file->is_master = 0;
    if (dev->driver->postclose) dev->driver->postclose(dev, file);
    WARN_ON(!list_empty(&file->event_list));
    kfree(file);
    filp->private_data = NULL;
    return 0;
}

/* drm_read/drm_poll (:563-690): DRM events reach CiukiOS clients through
 * the render3d service, not file reads; vmwgfx's fops entries are never
 * called by the port. */
ssize_t drm_read(struct file *filp, char __user *buffer, size_t count, loff_t *offset)
{
    (void)filp; (void)buffer; (void)count; (void)offset;
    return -ENOSYS;
}

__poll_t drm_poll(struct file *filp, struct poll_table_struct *wait)
{
    (void)filp; (void)wait;
    return 0;
}

/* The DRM event queue (drm_file.c:686-845), copied unchanged except that
 * the poll wake-up of a reader is the plain wake-up (no poll keys in the
 * service layer). vmwgfx queues fence events (vmw_event_fence_action_queue,
 * DRM_VMW_FENCE_EVENT); CiukiOS clients do not read() the DRM file, so an
 * event a client never consumes stays charged against its 4096-byte
 * event_space until release, as on Linux for a client that never reads. */
/* Linux builds drm_file.c without -Wextra (scripts/Makefile.extrawarn);
 * the copied lines stay as they are. */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wsign-compare"
int drm_event_reserve_init_locked(struct drm_device *dev,
				  struct drm_file *file_priv,
				  struct drm_pending_event *p,
				  struct drm_event *e)
{
	(void)dev;
	if (file_priv->event_space < e->length)
		return -ENOMEM;

	file_priv->event_space -= e->length;

	p->event = e;
	list_add(&p->pending_link, &file_priv->pending_event_list);
	p->file_priv = file_priv;

	return 0;
}

int drm_event_reserve_init(struct drm_device *dev,
			   struct drm_file *file_priv,
			   struct drm_pending_event *p,
			   struct drm_event *e)
{
	unsigned long flags;
	int ret;

	spin_lock_irqsave(&dev->event_lock, flags);
	ret = drm_event_reserve_init_locked(dev, file_priv, p, e);
	spin_unlock_irqrestore(&dev->event_lock, flags);

	return ret;
}

void drm_event_cancel_free(struct drm_device *dev,
			   struct drm_pending_event *p)
{
	unsigned long flags;

	spin_lock_irqsave(&dev->event_lock, flags);
	if (p->file_priv) {
		p->file_priv->event_space += p->event->length;
		list_del(&p->pending_link);
	}
	spin_unlock_irqrestore(&dev->event_lock, flags);

	if (p->fence)
		dma_fence_put(p->fence);

	kfree(p);
}

static void drm_send_event_helper(struct drm_device *dev,
			   struct drm_pending_event *e, ktime_t timestamp)
{
	assert_spin_locked(&dev->event_lock);

	if (e->completion) {
		complete_all(e->completion);
		e->completion_release(e->completion);
		e->completion = NULL;
	}

	if (e->fence) {
		if (timestamp)
			dma_fence_signal_timestamp(e->fence, timestamp);
		else
			dma_fence_signal(e->fence);
		dma_fence_put(e->fence);
	}

	if (!e->file_priv) {
		kfree(e);
		return;
	}

	list_del(&e->pending_link);
	list_add_tail(&e->link,
		      &e->file_priv->event_list);
	wake_up_interruptible(&e->file_priv->event_wait);
}

void drm_send_event_locked(struct drm_device *dev, struct drm_pending_event *e)
{
	drm_send_event_helper(dev, e, 0);
}
#pragma GCC diagnostic pop

/* ---- drm_ioctl.c ---------------------------------------------------------------
 * The core table holds the entries a render client of vmwgfx uses (VERSION,
 * GET_CAP, SET_CLIENT_CAP, GEM_CLOSE; PRIME refused); the other core
 * numbers keep upstream's "no function" answer (-EINVAL). drm_copy_field,
 * drm_version, drm_getcap's render part, drm_ioctl_permit,
 * drm_ioctl_kernel, drm_ioctl and drm_ioctl_flags are upstream's. */
static int drm_copy_field(char __user *buf, size_t *buf_len, const char *value)   /* :473-496 */
{
    size_t len;
    if (WARN_ONCE(!value, "BUG: the value to copy was not set!")) { *buf_len = 0; return 0; }
    len = strlen(value);
    if (len > *buf_len) len = *buf_len;
    *buf_len = strlen(value);
    if (len && buf)
        if (copy_to_user(buf, value, len)) return -EFAULT;
    return 0;
}

int drm_version(struct drm_device *dev, void *data, struct drm_file *file_priv)   /* :510-529 */
{
    struct drm_version *version = data;
    int err;
    (void)file_priv;
    version->version_major = dev->driver->major;
    version->version_minor = dev->driver->minor;
    version->version_patchlevel = dev->driver->patchlevel;
    err = drm_copy_field(version->name, &version->name_len, dev->driver->name);
    if (!err) err = drm_copy_field(version->date, &version->date_len, dev->driver->date);
    if (!err) err = drm_copy_field(version->desc, &version->desc_len, dev->driver->desc);
    return err;
}

/* drm_getcap (:235-304), the part that does not need KMS objects; the KMS
 * capabilities answer -EOPNOTSUPP as for a driver without DRIVER_MODESET
 * (no mode objects are created, fx-gpuplat D3 for vmware 13.4.0 UMS). */
static int drm_getcap(struct drm_device *dev, void *data, struct drm_file *file_priv)
{
    struct drm_get_cap *req = data;
    (void)file_priv;
    req->value = 0;
    switch (req->capability) {
    case DRM_CAP_TIMESTAMP_MONOTONIC: req->value = 1; return 0;
    case DRM_CAP_PRIME:
        /* Upstream reports the driver's hooks (:247-250); the PRIME ioctls
         * are refused here, so the answer is 0, as fx-gpuplat's linuxdrm
         * answers (linuxdrm.h, linuxdrm_ioctl). */
        req->value = 0;
        return 0;
    case DRM_CAP_SYNCOBJ: req->value = drm_core_check_feature(dev, DRIVER_SYNCOBJ); return 0;
    case DRM_CAP_SYNCOBJ_TIMELINE: req->value = drm_core_check_feature(dev, DRIVER_SYNCOBJ_TIMELINE); return 0;
    }
    return -EOPNOTSUPP;
}

/* drm_setclientcap (:309-366): the KMS client caps need DRIVER_MODESET
 * objects; refused like that driver class. */
static int drm_setclientcap(struct drm_device *dev, void *data, struct drm_file *file_priv)
{
    (void)dev; (void)data; (void)file_priv;
    return -EOPNOTSUPP;
}

/* drm_prime.c handle<->fd: no cross-process buffer sharing in CiukiOS. */
static int prime_refused(struct drm_device *dev, void *data, struct drm_file *file_priv)
{
    (void)dev; (void)data; (void)file_priv;
    return -EOPNOTSUPP;
}

#define CIUKI_DRM_IOCTL_DEF(ioctl, _func, _flags) \
    [DRM_IOCTL_NR(ioctl)] = { .cmd = ioctl, .func = _func, .flags = _flags, .name = #ioctl }
static const struct drm_ioctl_desc drm_ioctls[DRM_COMMAND_BASE] = {   /* :570-720, render subset */
    CIUKI_DRM_IOCTL_DEF(DRM_IOCTL_VERSION, drm_version, DRM_RENDER_ALLOW),
    CIUKI_DRM_IOCTL_DEF(DRM_IOCTL_GET_CAP, drm_getcap, DRM_RENDER_ALLOW),
    CIUKI_DRM_IOCTL_DEF(DRM_IOCTL_SET_CLIENT_CAP, drm_setclientcap, 0),
    CIUKI_DRM_IOCTL_DEF(DRM_IOCTL_GEM_CLOSE, drm_gem_close_ioctl, DRM_RENDER_ALLOW),
    CIUKI_DRM_IOCTL_DEF(DRM_IOCTL_PRIME_HANDLE_TO_FD, prime_refused, DRM_RENDER_ALLOW),
    CIUKI_DRM_IOCTL_DEF(DRM_IOCTL_PRIME_FD_TO_HANDLE, prime_refused, DRM_RENDER_ALLOW),
};
#define DRM_CORE_IOCTL_COUNT ARRAY_SIZE(drm_ioctls)

static int drm_ioctl_permit(u32 flags, struct drm_file *file_priv)   /* :531-553 */
{
    if (unlikely((flags & DRM_ROOT_ONLY) && !capable(CAP_SYS_ADMIN))) return -EACCES;
    if (unlikely((flags & DRM_AUTH) && !drm_is_render_client(file_priv) && !file_priv->authenticated)) return -EACCES;
    if (unlikely((flags & DRM_MASTER) && !drm_is_current_master(file_priv))) return -EACCES;
    if (unlikely(!(flags & DRM_RENDER_ALLOW) && drm_is_render_client(file_priv))) return -EACCES;
    return 0;
}

long drm_ioctl_kernel(struct file *file, drm_ioctl_t *func, void *kdata, u32 flags)   /* :771-794 */
{
    struct drm_file *file_priv = file->private_data;
    struct drm_device *dev = file_priv->minor->dev;
    int retcode;
    if (drm_dev_is_unplugged(dev)) return -ENODEV;
    retcode = drm_ioctl_permit(flags, file_priv);
    if (unlikely(retcode)) return retcode;
    return func(dev, kdata, file_priv);   /* vmwgfx is not DRIVER_LEGACY */
}

long drm_ioctl(struct file *filp, unsigned int cmd, unsigned long arg)   /* :811-907 */
{
    struct drm_file *file_priv = filp->private_data;
    struct drm_device *dev;
    const struct drm_ioctl_desc *ioctl = NULL;
    drm_ioctl_t *func;
    unsigned int nr = DRM_IOCTL_NR(cmd);
    int retcode = -EINVAL;
    char stack_kdata[128];
    char *kdata = NULL;
    unsigned int in_size, out_size, drv_size, ksize;
    bool is_driver_ioctl;

    dev = file_priv->minor->dev;
    if (drm_dev_is_unplugged(dev)) return -ENODEV;
    if (DRM_IOCTL_TYPE(cmd) != DRM_IOCTL_BASE) return -ENOTTY;
    is_driver_ioctl = nr >= DRM_COMMAND_BASE && nr < DRM_COMMAND_END;
    if (is_driver_ioctl) {
        unsigned int index = nr - DRM_COMMAND_BASE;
        if (index >= (unsigned)dev->driver->num_ioctls) goto err_i1;
        ioctl = &dev->driver->ioctls[index];
    } else {
        if (nr >= DRM_CORE_IOCTL_COUNT) goto err_i1;
        ioctl = &drm_ioctls[nr];
    }
    drv_size = _IOC_SIZE(ioctl->cmd);
    out_size = in_size = _IOC_SIZE(cmd);
    if ((cmd & ioctl->cmd & IOC_IN) == 0) in_size = 0;
    if ((cmd & ioctl->cmd & IOC_OUT) == 0) out_size = 0;
    ksize = max(max(in_size, out_size), drv_size);
    func = ioctl->func;
    if (unlikely(!func)) { retcode = -EINVAL; goto err_i1; }
    if (ksize <= sizeof(stack_kdata)) {
        kdata = stack_kdata;
    } else {
        kdata = kmalloc(ksize, GFP_KERNEL);
        if (!kdata) { retcode = -ENOMEM; goto err_i1; }
    }
    if (copy_from_user(kdata, (void __user *)arg, in_size) != 0) { retcode = -EFAULT; goto err_i1; }
    if (ksize > in_size) memset(kdata + in_size, 0, ksize - in_size);
    retcode = (int)drm_ioctl_kernel(filp, func, kdata, ioctl->flags);
    if (copy_to_user((void __user *)arg, kdata, out_size) != 0) retcode = -EFAULT;
err_i1:
    if (kdata && kdata != stack_kdata) kfree(kdata);
    return retcode;
}

bool drm_ioctl_flags(unsigned int nr, unsigned int *flags)   /* :923-934 */
{
    if (nr >= DRM_COMMAND_BASE && nr < DRM_COMMAND_END) return false;
    if (nr >= DRM_CORE_IOCTL_COUNT) return false;
    *flags = drm_ioctls[nr].flags;
    return true;
}

/* ---- KMS core lookups --------------------------------------------------------
 * vmw_present_ioctl and vmw_present_readback_ioctl (vmwgfx_ioctl.c) look up
 * a KMS framebuffer under the mode-config locks. The port creates no mode
 * objects (the KMS units are not compiled: design S11.2, fx-gpuplat D3), so
 * drm_framebuffer_lookup (drm_framebuffer.c:1007-1020) finds nothing and
 * the ioctls answer upstream's "Invalid framebuffer id" -ENOENT; the locks
 * are bookkeeping as every lock of the single-operation service layer. */
struct drm_framebuffer *drm_framebuffer_lookup(struct drm_device *dev, struct drm_file *file_priv, uint32_t id)
{
    (void)dev; (void)file_priv; (void)id;
    return NULL;
}

void drm_mode_object_put(struct drm_mode_object *obj) { (void)obj; }
void drm_modeset_lock_all(struct drm_device *dev) { (void)dev; }
void drm_modeset_unlock_all(struct drm_device *dev) { (void)dev; }

/* ---- helpers of other DRM core files ------------------------------------------- */
/* drm_prime.c: no dma-buf exists (export refused), so no handle is in the
 * file's PRIME cache. */
void drm_prime_remove_buf_handle(struct drm_prime_file_private *prime_fpriv, uint32_t handle)
{
    (void)prime_fpriv; (void)handle;
}

struct sg_table *drm_prime_pages_to_sg(struct drm_device *dev, struct page **pages, unsigned int nr_pages)
{
    (void)dev; (void)pages; (void)nr_pages;
    return ERR_PTR(-EOPNOTSUPP);
}

/* drm_cache.c drm_memcpy_from_wc (:330-356): without SSE4.1 streaming
 * loads the upstream fallback is a plain copy (memcpy_fromio/memcpy). */
void drm_memcpy_from_wc(struct iosys_map *dst, const struct iosys_map *src, unsigned long len)
{
    if (dst->is_iomem) memcpy((void *)dst->vaddr_iomem, src->is_iomem ? (const void *)src->vaddr_iomem : src->vaddr, len);
    else memcpy(dst->vaddr, src->is_iomem ? (const void *)src->vaddr_iomem : src->vaddr, len);
}

/* drm_print.c drm_print_bits (:262-284) and the debug printer. */
void drm_print_bits(struct drm_printer *p, unsigned long value, const char * const bits[], unsigned int nbits)
{
    bool first = true;
    unsigned int i;
    if (WARN_ON_ONCE(nbits > BITS_PER_TYPE(value))) nbits = BITS_PER_TYPE(value);
    for_each_set_bit(i, &value, nbits) {
        if (WARN_ON_ONCE(!bits[i])) continue;
        drm_printf(p, "%s%s", first ? "" : ",", bits[i]);
        first = false;
    }
    if (first) drm_printf(p, "(none)");
}

void __drm_printfn_debug(struct drm_printer *p, struct va_format *vaf) { (void)p; (void)vaf; }

void __drm_dev_dbg(struct _ddebug *desc, const struct device *dev, enum drm_debug_category category,
                   const char *format, ...)
{
    (void)desc; (void)dev; (void)category; (void)format;
}
