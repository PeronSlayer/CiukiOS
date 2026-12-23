/* SPDX-License-Identifier: GPL-2.0-only
 * fx-gpuplat round 2: the seam of the shared Linux DRM layer (linuxdrm.h)
 * and the registration it replaces (docs/design/gpu-platform-complete.md
 * section 3).
 *
 * - Initialisation runs the core's own: radix_tree_init (start_kernel) and
 *   drm_core_init (drm_drv.c's module_init).
 * - A bind runs the module's probe, which allocates and registers its
 *   drm_device through the unchanged drm_drv.c; the registration of the
 *   primary minor (drm_minor_register -> device_add) is how the layer
 *   learns the device. sysfs, debugfs and the character device are
 *   replaced; the minors stay upstream (drm_minors_idr, drm_minor_acquire).
 * - A file is opened as Linux's drm_stub_open does (the minor's driver
 *   file_operations, their open: drm_open) and closed by their release.
 * - An ioctl enters the driver's unlocked_ioctl (drm_ioctl, or the driver's
 *   wrapper of it) with the caller's argument address; the argument window
 *   of port.c makes upstream drm_ioctl's copy_from_user/copy_to_user of the
 *   argument use the transport's kernel copy (doc 4.2). */
#include "port.h"
#include <linux/list.h>
#include <drm/drm_device.h>
#include <drm/drm_drv.h>
#include <drm/drm_file.h>
#include <drm/drm_auth.h>
#include <drm/drm_ioctl.h>
#include <drm/drm_print.h>
#include <drm/drm_vblank.h>
#include "drm_internal.h"

int ldrm_init_drm_drv(void);   /* module_init(drm_core_init), drm_drv.c */

/* ---- registration replacements: sysfs of the minors ---------------------- */
static void minor_release(struct device *kdev)
{
    ldrm_kfree(kdev);
}

/* drm_sysfs.c drm_sysfs_minor_alloc without the class: the minor's device
 * (devt, parent, drvdata = minor, release), named as upstream names it. */
struct device *drm_sysfs_minor_alloc(struct drm_minor *minor)
{
    struct device *kdev = ldrm_kmalloc(sizeof(*kdev), GFP_KERNEL | __GFP_ZERO);
    if (!kdev) return ERR_PTR(-ENOMEM);
    device_initialize(kdev);
    kdev->devt = MKDEV(DRM_MAJOR, minor->index);
    kdev->parent = minor->dev->dev;
    kdev->release = minor_release;
    dev_set_drvdata(kdev, minor);
    ldrm_snprintf(kdev->name_ciuki, sizeof(kdev->name_ciuki),
                  minor->type == DRM_MINOR_RENDER ? "renderD%d" : "card%d", minor->index);
    kdev->init_name = kdev->name_ciuki;
    return kdev;
}

int drm_sysfs_init(void) { return 0; }
void drm_sysfs_destroy(void) { }

/* drm_minor_register's device_add: the minor becomes visible. The primary
 * minor of the bind in progress names the device the bind registered. */
int ldrm_device_add(struct device *d)
{
    d->registered_ciuki = true;
    if (d->release == minor_release && ldrm.binding) {
        struct drm_minor *minor = dev_get_drvdata(d);
        if (minor && minor->type == DRM_MINOR_PRIMARY && !ldrm.binding->drm) ldrm.binding->drm = minor->dev;
    }
    return 0;
}

void ldrm_device_del(struct device *d) { d->registered_ciuki = false; }
bool ldrm_device_is_registered(struct device *d) { return d->registered_ciuki; }

/* ---- initialisation ------------------------------------------------------ */
int linuxdrm_init(const struct linuxdrm_platform *platform)
{
    struct ldrm_frame f;
    if (ldrm.initialised) return -EBUSY;
    if (!platform || !platform->alloc || !platform->free || !platform->now_ns) return -EINVAL;
    ldrm.platform_copy = *platform;
    ldrm.platform = &ldrm.platform_copy;
    INIT_LIST_HEAD(&ldrm.timers);
    INIT_LIST_HEAD(&ldrm.works);
    INIT_LIST_HEAD(&ldrm.irq_works);
    ldrm.rcu_last = &ldrm.rcu_first;
    ldrm.task.state = TASK_RUNNING;
    memcpy(ldrm.task.comm, "ciuki", 6);
    ldrm.initialised = 1;
    int ret = ldrm_enter(&f, NULL);
    if (ret) return ret;
    if (__builtin_setjmp(f.jmp)) {
        ret = ldrm_unwound(&f);
        ldrm.initialised = 0;
        return ret;
    }
    radix_tree_init();
    ret = ldrm_init_drm_drv();
    ldrm_leave(&f);
    if (ret) ldrm.initialised = 0;
    return ret;
}

/* ---- bind / unbind -------------------------------------------------------- */
/* drivers/pci/pci-driver.c pci_bus_type: the bus type dev_is_pci compares
 * (fx-chromeh6 part 3, ciuki_linuxdrm.h). Read-only: no driver core here. */
const struct bus_type pci_bus_type = { .name = "pci" };

static int generic_probe(struct linuxdrm_device *dev, const struct linuxdrm_owner *owner)
{
    (void)owner;
    struct drm_device *drm = drm_dev_alloc(dev->module->driver, &dev->parent);
    if (IS_ERR(drm)) return (int)PTR_ERR(drm);
    int ret = drm_dev_register(drm, 0);
    if (ret) drm_dev_put(drm);
    return ret;
}

static void generic_remove(struct linuxdrm_device *dev)
{
    drm_dev_unregister(dev->drm);
    drm_dev_put(dev->drm);
}

int linuxdrm_bind(const struct linuxdrm_module *m, const struct linuxdrm_owner *o, struct linuxdrm_device **out)
{
    struct ldrm_frame f;
    /* fx-nv30 round 4 (amendment 11 of gpu-platform-complete.md): a module
     * whose own probe allocates and registers its drm_device (nouveau's
     * driver_pci is static in nouveau_drm.c) names no generic driver. */
    if (!m || !o || !out || (!m->driver && !m->probe) || o->size < sizeof(struct linuxdrm_owner)) return -EINVAL;
    *out = NULL;
    if (!ldrm.initialised) return -ENODEV;
    if (ldrm.bound || ldrm.binding) return -EBUSY;
    if (!ldrm.native_devices.next) INIT_LIST_HEAD(&ldrm.native_devices);
    if (!list_empty(&ldrm.native_devices)) return -EBUSY;
    /* Round 4: every service (the KMS object core with the module's D3
     * policy, doc 13.2); AGP and firmware only with the platform's seam for
     * them (doc 4.1). */
    uint32_t provided = LINUXDRM_SVC_ROUND4;
    if (!ldrm.platform->agp) provided &= ~LINUXDRM_SVC_AGP;
    if (!ldrm.platform->firmware || !ldrm.platform->firmware_release) provided &= ~LINUXDRM_SVC_FIRMWARE;
    if (m->services & ~provided) {
        ldrm_record("[linuxdrm] %s: services 0x%x not provided (the layer provides 0x%x here)",
                    m->name ? m->name : "module", m->services & ~provided, provided);
        return -EOPNOTSUPP;
    }
    /* Round 4: the module's D3 mode policy, before anything is touched. */
    int policy = ldrm_kms_policy(m);
    if (policy < 0) return policy;
    /* A detach of the previous module's interrupt still refused. */
    if (ldrm_irq_busy()) return -EBUSY;
    int ret = ldrm_enter(&f, NULL);
    if (ret) return ret;
    struct linuxdrm_device *volatile dev = NULL;
    if (__builtin_setjmp(f.jmp)) {
        /* A BUG during probe: the device stays allocated and quarantined
         * (doc section 6); it is never published. */
        ldrm.binding = NULL;
        if (dev && !dev->quarantined) { dev->quarantined = 1; ldrm.stats.quarantined++; ldrm_backlight_lost(dev); }
        return ldrm_unwound(&f);
    }
    dev = ldrm_kmalloc(sizeof(*dev), GFP_KERNEL | __GFP_ZERO);
    if (!dev) { ldrm_leave(&f); return -ENOMEM; }
    list_add_tail(&dev->retained_ciuki, &ldrm.native_devices);
    f.device = dev;
    dev->module = m;
    dev->kms_policy = (uint32_t)policy;
    memcpy(&dev->owner, o, sizeof(dev->owner));
    dev->owner.size = sizeof(dev->owner);
    dev->parent.init_name = o->name ? o->name : m->name;
    device_initialize(&dev->parent);
    ldrm.binding = dev;
    ret = ldrm_dmi_setup();
    if (!ret) ret = m->probe ? m->probe(dev, &dev->owner) : generic_probe(dev, &dev->owner);
    ldrm.binding = NULL;
    if (!ret && !dev->drm) {
        ldrm_record("[linuxdrm] %s: probe registered no drm_device", m->name ? m->name : "module");
        ret = -ENODEV;
    }
    if (!ret && drm_core_check_feature(dev->drm, DRIVER_LEGACY)) {
        /* No DRI1 core in the layer (CONFIG_DRM_LEGACY is off). */
        ldrm_record("[linuxdrm] %s: legacy (DRI1) driver refused", m->name ? m->name : "module");
        if (m->remove) m->remove(dev); else generic_remove(dev);
        ret = -EOPNOTSUPP;
    }
    /* Round 4 (D3): an OBJECTS device's commit entry points are wrapped
     * before any client or later in-kernel path can reach them (the
     * module's own probe ran before; doc 13.2 lists what it may do). */
    if (!ret && (ret = ldrm_kms_bind(dev))) {
        if (m->remove) m->remove(dev); else generic_remove(dev);
    }
    if (ret) {
        ldrm_devres_release_all(&dev->parent);
        int detached = ldrm_irq_unbind(dev);
        ldrm_agp_unbind();
        ldrm_kms_unbind(dev);
        ldrm_synchronize_rcu();
        if (detached || ldrm_callbacks_pending() || dev->parent.refs_ciuki > 1) {
            dev->quarantined = 1;
            ldrm_backlight_lost(dev);
            ldrm_record("[linuxdrm] failed probe retained: callbacks, device or interrupt");
            ldrm_leave_quiet(&f);
            return ret;
        }
        ldrm_put_device(&dev->parent);
        list_del_init(&dev->retained_ciuki);
        ldrm_dmi_release();
        ldrm_acpi_release();
        ldrm_backlight_release(dev);
        ldrm_kfree(dev);
        ldrm_leave(&f);
        return ret;
    }
    ldrm.bound = dev;
    ldrm_leave(&f);
    *out = dev;
    return 0;
}

int linuxdrm_unbind(struct linuxdrm_device *dev)
{
    struct ldrm_frame f;
    if (!dev || dev != ldrm.bound) return -EINVAL;
    if (dev->held || dev->files || dev->kms_client) return -EBUSY;
    int ret = ldrm_enter(&f, dev);
    if (ret) return ret;        /* quarantined: everything is retained */
    if (__builtin_setjmp(f.jmp)) return ldrm_unwound(&f);
    if (dev->module->remove) dev->module->remove(dev); else generic_remove(dev);
    ldrm_devres_release_all(&dev->parent);
    ldrm_kms_unbind(dev);      /* the OBJECTS guard's funcs copies, after the objects' teardown */
    /* Round 3: what the module left behind is released with a record (an
     * interrupt handler, the AGP bridge); pages still allocated stay and
     * are recorded (doc section 6). A refused final interrupt detach keeps
     * the device quarantined and blocks replacement until restart. */
    int detached=ldrm_irq_unbind(dev);
    ldrm_agp_unbind();
    ldrm_synchronize_rcu();
    if (detached || ldrm_callbacks_pending() || dev->parent.refs_ciuki>1) {
        /* Removal has crossed its commit point. Retain the device/module
         * and block all future dispatch rather than freeing callback data. */
        dev->quarantined=1;
        ldrm_backlight_lost(dev);
        ldrm_record("[linuxdrm] unbind refused: retained callbacks, device or interrupt");
        ldrm_leave_quiet(&f);
        return -EBUSY;
    }
    ldrm_put_device(&dev->parent);
    list_del_init(&dev->retained_ciuki);
    ldrm.bound = NULL;
    ldrm_dmi_release();
    ldrm_acpi_release();
    ldrm_backlight_release(dev);
    ldrm_kfree(dev);
    ldrm_leave(&f);
    ldrm_mem_unbind_check();
    return 0;
}

struct linuxdrm_device *linuxdrm_bound(void) { return ldrm.bound; }
struct linuxdrm_device *linuxdrm_active(void) { return ldrm.binding ? ldrm.binding : ldrm.bound; }
struct device *linuxdrm_parent_device(struct linuxdrm_device *dev) { return dev ? &dev->parent : NULL; }
struct drm_device *linuxdrm_drm_device(const struct linuxdrm_device *dev) { return dev ? dev->drm : NULL; }
const struct linuxdrm_owner *linuxdrm_owner_of(const struct linuxdrm_device *dev) { return dev ? &dev->owner : NULL; }
int linuxdrm_quarantined(const struct linuxdrm_device *dev) { return dev ? dev->quarantined : 0; }

static int device_hold(struct linuxdrm_device *dev, unsigned views)
{
    if (!dev || dev != ldrm.bound) return -EINVAL;
    unsigned long flags = ldrm_irq_save();
    int ret = dev->owner_lost || dev->quarantined ? -EIO : dev->held || dev->views != views || ldrm.frame ||
        ldrm.owner_operation || ldrm.running_deferred ? -EBUSY : 0;
    if (!ret) {
        dev->held = 1; /* close the fault gate before revoking installed PTEs */
        ret = ldrm_revoke_mappings(dev);
        if (ret) dev->held = 0;
    }
    ldrm_irq_restore(flags);
    return ret;
}
int linuxdrm_device_hold(struct linuxdrm_device *dev) { return device_hold(dev, 0); }
/* fx-nvops round A6 (linuxdrm.h): the owner's own pinned views stay. */
int linuxdrm_device_hold_views(struct linuxdrm_device *dev, unsigned views) { return device_hold(dev, views); }
int linuxdrm_device_release(struct linuxdrm_device *dev)
{
    if (!dev || dev != ldrm.bound) return -EINVAL;
    unsigned long flags = ldrm_irq_save();
    int ret = dev->owner_lost || dev->quarantined ? -EIO : !dev->held ? -EINVAL : 0;
    if (!ret) dev->held = 0;
    ldrm_irq_restore(flags);
    return ret;
}
int linuxdrm_device_held(const struct linuxdrm_device *dev) { return dev && dev->held; }

/* Round 6 (fx-r300 D20): linuxdrm.h. Flags only (any context). */
int linuxdrm_quarantine_by_owner(struct linuxdrm_device *dev, const char *reason)
{
    if (!ldrm.initialised || !dev || (dev != ldrm.bound && dev != ldrm.binding)) return -EINVAL;
    unsigned long flags = ldrm_irq_save();
    int first = !dev->owner_lost;
    dev->owner_lost = 1;
    dev->held = 0; /* permanent containment permits the existing teardown paths */
    if (first) ldrm.stats.owner_lost++;
    ldrm_irq_restore(flags);
    ldrm_backlight_lost(dev);   /* fx-intelops round 2, addendum 2 */
    if (first) ldrm_record("[linuxdrm] device taken out of service by its owner: %.40s", reason ? reason : "lost");
    return 0;
}
int linuxdrm_owner_lost(const struct linuxdrm_device *dev) { return dev ? dev->owner_lost : 0; }
static int owner_lost_refusal(struct linuxdrm_device *dev)
{
    if (!dev->owner_lost) return 0;
    ldrm.stats.owner_lost_refusals++;
    return -EIO;
}
struct drm_file *linuxdrm_drm_file(const struct linuxdrm_file *file) { return file ? file->file.private_data : NULL; }

/* ---- files ----------------------------------------------------------------- */
int linuxdrm_open(struct linuxdrm_device *dev, uint32_t pid, int render, struct linuxdrm_file **out)
{
    struct ldrm_frame f;
    struct linuxdrm_file *file;
    if (!dev || !out || dev != ldrm.bound) return -EINVAL;
    *out = NULL;
    if (dev->held) return -EBUSY;
    if (owner_lost_refusal(dev)) return -EIO;   /* round 6, D20 */
    int ret = ldrm_enter(&f, dev);
    if (ret) return ret;
    if (__builtin_setjmp(f.jmp)) return ldrm_unwound(&f);
    ret = ldrm_set_pid(pid);
    if (ret) { ldrm_leave(&f); return ret; }
    if (render == LINUXDRM_OPEN_RENDER_ONLY && !drm_core_check_feature(dev->drm, DRIVER_RENDER)) {
        ldrm_leave(&f);   /* fx-drmrender: no render node, no render client */
        return -EOPNOTSUPP;
    }
    struct drm_minor *minor = render && drm_core_check_feature(dev->drm, DRIVER_RENDER)
                            ? dev->drm->render : dev->drm->primary;
    if (!minor) { ldrm_leave(&f); return -ENODEV; }
    file = ldrm_kmalloc(sizeof(*file), GFP_KERNEL | __GFP_ZERO);
    if (!file) { ldrm_leave(&f); return -ENOMEM; }
    file->device = dev;
    file->pid = pid;
    file->render_only = render == LINUXDRM_OPEN_RENDER_ONLY;
    file->inode.i_rdev = MKDEV(DRM_MAJOR, minor->index);
    file->file.f_inode = &file->inode;
    file->file.f_flags = O_RDWR;
    file->file.f_mode = FMODE_READ | FMODE_WRITE;
    file->file.kind_ciuki = LDRM_FILE_CLIENT;   /* fx-i915 round 8: vmas count it (ldrm_fput) */
    /* drm_drv.c drm_stub_open: the minor's driver file_operations. */
    struct drm_minor *m = drm_minor_acquire(iminor(&file->inode));
    if (IS_ERR(m)) { ret = (int)PTR_ERR(m); goto fail; }
    const struct file_operations *fops = m->dev->driver->fops;
    if (!fops) ret = -ENODEV;
    else {
        file->file.f_op = fops;
        ret = fops->open ? fops->open(&file->inode, &file->file) : 0;
    }
    drm_minor_release(m);
    if (ret) goto fail;
    dev->files++;
    dev->opens++;
    ldrm_leave(&f);
    *out = file;
    return 0;
fail:
    ldrm_kfree(file);
    ldrm_leave(&f);
    return ret;
}

int linuxdrm_open_display(struct linuxdrm_device *dev, uint32_t pid, struct linuxdrm_file **out)
{
    if (!out) return -EINVAL;
    *out = NULL;
    if (!dev || dev != ldrm.bound || dev->kms_policy != LINUXDRM_KMS_PROVIDER) return -EACCES;
    if (dev->display_file) return -EBUSY;
    struct linuxdrm_file *file = NULL;
    int ret = linuxdrm_open(dev, pid, 0, &file);
    if (ret) return ret;
    /* drm_open makes the first primary file master. Never steal an
     * existing master's display or grant a render file this capability. */
    if (!drm_is_current_master(linuxdrm_drm_file(file))) {
        ret = linuxdrm_close(file);
        return ret ? ret : -EACCES;
    }
    dev->display_file = file;
    *out = file;
    return 0;
}

long linuxdrm_read(struct linuxdrm_file *file, linuxdrm_u64 address, uint32_t bytes,
                   const struct linuxdrm_user *user)
{
    struct ldrm_frame f;
    if (!file || !user || !user->write || !address || address != (unsigned long)address ||
        !bytes || bytes > 65536u) return -EINVAL;
    struct linuxdrm_device *dev = file->device;
    if (dev->held) return -EBUSY;
    if (owner_lost_refusal(dev)) return -EIO;
    int ret = ldrm_enter(&f, dev);
    if (ret) return ret;
    if (__builtin_setjmp(f.jmp)) return ldrm_unwound(&f);
    ldrm_set_pid(file->pid);
    ldrm_set_window(user, 0, NULL, 0);
    unsigned saved_flags = file->file.f_flags;
    file->file.f_flags |= O_NONBLOCK;
    loff_t pos = 0;
    long got = file->file.f_op && file->file.f_op->read ?
        file->file.f_op->read(&file->file, (char *)(uintptr_t)address, bytes, &pos) : -EOPNOTSUPP;
    file->file.f_flags = saved_flags;
    ldrm_leave(&f);
    return got;
}

int linuxdrm_close(struct linuxdrm_file *file)
{
    struct ldrm_frame f;
    if (!file) return 0;
    /* Round 4: a mapping holds its file, as a vma holds vm_file on Linux:
     * the release runs only after every linuxdrm_unmap (doc 13.1). */
    if (file->mappings) return -EBUSY;
    struct linuxdrm_device *dev = file->device;
    if (dev->held) return -EBUSY;
    int ret = ldrm_enter(&f, dev);
    if (ret) return ret;
    if (__builtin_setjmp(f.jmp)) return ldrm_unwound(&f);
    ldrm_set_pid(file->pid);
    /* close(2) ignores the release's result (fs/file_table.c __fput). */
    if (file->file.f_op && file->file.f_op->release) file->file.f_op->release(&file->inode, &file->file);
    if (dev->display_file == file) dev->display_file = NULL;
    dev->files--;
    dev->closes++;
    ldrm_kfree(file);
    ldrm_leave(&f);
    return 0;
}

int linuxdrm_file_is_master(struct linuxdrm_file *file)
{
    if (!file || owner_lost_refusal(file->device)) return 0;
    struct ldrm_frame f;
    int ret = ldrm_enter(&f, file->device);
    if (ret) return ret;
    if (__builtin_setjmp(f.jmp)) return ldrm_unwound(&f);
    struct drm_file *priv = file->file.private_data;
    ret = priv && drm_is_current_master(priv);
    ldrm_leave(&f);
    return ret;
}

int linuxdrm_events_ready(struct linuxdrm_file *file)
{
    struct ldrm_frame f;
    if (!file) return -EINVAL;
    if (owner_lost_refusal(file->device)) return -EIO;
    if (!file->file.f_op || !file->file.f_op->poll) return -EOPNOTSUPP;
    int ret = ldrm_enter(&f, file->device);
    if (ret) return ret;
    if (__builtin_setjmp(f.jmp)) return ldrm_unwound(&f);
    ldrm_set_pid(file->pid);
    /* drm_poll checks the actual event list under its lock. NULL wait
     * registers no sleeper: the native display worker polls without blocking. */
    __poll_t mask = file->file.f_op->poll(&file->file, NULL);
    ret = !!(mask & (EPOLLIN | EPOLLRDNORM));
    ldrm_leave(&f);
    return ret;
}

int linuxdrm_read_events(struct linuxdrm_file *file, void *buffer, uint32_t bytes)
{
    struct ldrm_frame f;
    if (!file || !buffer || !bytes || bytes > INT_MAX) return -EINVAL;
    if (owner_lost_refusal(file->device)) return -EIO;
    if (!file->file.f_op || !file->file.f_op->read) return -EOPNOTSUPP;
    unsigned int flags = file->file.f_flags;
    int ret = ldrm_enter(&f, file->device);
    if (ret) return ret;
    if (__builtin_setjmp(f.jmp)) {
        file->file.f_flags = flags;
        return ldrm_unwound(&f);
    }
    ldrm_set_pid(file->pid);
    /* drm_read copies only complete events into this trusted kernel
     * buffer. No process pointer or arbitrary user copy is admitted. */
    ldrm_set_window(NULL, (uintptr_t)buffer, buffer, bytes);
    file->file.f_flags = flags | O_NONBLOCK;
    loff_t offset = 0;
    ret = (int)file->file.f_op->read(&file->file, buffer, bytes, &offset);
    file->file.f_flags = flags;
    ldrm_leave(&f);
    return ret;
}

/* ---- ioctls ---------------------------------------------------------------- */
/* PRIME and syncobj are refused (excluded.c); upstream drm_getcap answers
 * from the driver's features, so the answer is made truthful here, the
 * one CiukiOS change to a core ioctl's result (doc 4.2). */
static void truthful_caps(uint32_t cmd, void *argument, long ret)
{
    if (cmd != DRM_IOCTL_GET_CAP || ret || !argument) return;
    struct drm_get_cap *cap = argument;
    if (cap->capability == DRM_CAP_PRIME || cap->capability == DRM_CAP_SYNCOBJ ||
        cap->capability == DRM_CAP_SYNCOBJ_TIMELINE) cap->value = 0;
}

static int ioctl_frame(struct linuxdrm_file *file, uint32_t cmd, void *argument, uint32_t argument_bytes,
                       linuxdrm_u64 argument_address, const struct linuxdrm_user *user, int restart);
int linuxdrm_ioctl_mapped(struct linuxdrm_file *file, uint32_t cmd, void *argument, uint32_t argument_bytes,
                          linuxdrm_u64 argument_address, const struct linuxdrm_user *user,
                          const struct linuxdrm_file_mapper *mapper)
{
    if (!file || !mapper || !mapper->map || !mapper->release || !mapper->revoke) return -EINVAL;
    if (file->device->held) return -EBUSY;
    if (owner_lost_refusal(file->device)) return -EIO;
    struct ldrm_frame frame;
    int e = ldrm_enter(&frame, file->device);
    if (e) return e;
    if (__builtin_setjmp(frame.jmp)) return ldrm_unwound(&frame);
    ldrm.implicit_file = file;
    ldrm.file_mapper = mapper;
    e = linuxdrm_ioctl(file, cmd, argument, argument_bytes, argument_address, user);
    ldrm_leave(&frame);
    return e;
}

int linuxdrm_ioctl(struct linuxdrm_file *file, uint32_t cmd, void *argument, uint32_t argument_bytes,
                   linuxdrm_u64 argument_address, const struct linuxdrm_user *user)
{
    return ioctl_frame(file, cmd, argument, argument_bytes, argument_address, user, 0);
}

/* fx-gpunv A9 (linuxdrm.h linuxdrm_wait_vblank). The union is its own user
 * window: drm_ioctl's copies of the argument land in it; nothing else of a
 * user is read. */
static int no_user_read(void *ctx, void *dst, linuxdrm_u64 address, uint32_t bytes)
{ (void)ctx; (void)dst; (void)address; (void)bytes; return -EFAULT; }
static int no_user_write(void *ctx, linuxdrm_u64 address, const void *src, uint32_t bytes)
{ (void)ctx; (void)address; (void)src; (void)bytes; return -EFAULT; }
static const struct linuxdrm_user no_user = {NULL, no_user_read, no_user_write};
int linuxdrm_wait_vblank(struct linuxdrm_file *file, struct linuxdrm_vblank *w, int restart)
{
    if (!file || !w || restart < 0 || restart > 2) return -EINVAL;
    /* abi.h CIUKI_DRM_WAIT_VBLANK refuses EVENT (EINVAL): the caller has no
     * readable DRM file, and a routed wait must never queue an event on the
     * display server's file. FLIP and SIGNAL get upstream's EINVAL. */
    if (w->type & _DRM_VBLANK_EVENT) return -EINVAL;
    union drm_wait_vblank u;
    memset(&u, 0, sizeof(u));
    u.request.type = (enum drm_vblank_seq_type)w->type;
    u.request.sequence = w->sequence;
    /* A render client's file (the lease holder of a module with
     * DRIVER_RENDER, adapter.c ld_open) is refused WAIT_VBLANK upstream
     * (drm_ioctl_permit: not DRM_RENDER_ALLOW); its swaps are scheduled by
     * the display server on its own primary file, as the X server's DRI2
     * scheduler waits for its clients: the DDX master's file
     * (linuxdrm_open_display) or the CiukiOS owner's in-kernel client
     * (linuxdrm_kms_open). Without either, the render file's own answer. */
    struct linuxdrm_device *dev = file->device;
    struct drm_file *client = linuxdrm_drm_file(file);
    int ret;
    /* The owner's Stand by hold (every route: ioctl_frame refuses a held
     * device too): a transient refusal (linuxdrm.h). */
    if (dev->held) return -EAGAIN;
    if (client && drm_is_render_client(client) && dev->display_file)
        ret = ioctl_frame(dev->display_file, DRM_IOCTL_WAIT_VBLANK, &u, sizeof(u), (uintptr_t)&u, &no_user, restart);
    else if (client && drm_is_render_client(client) && dev->kms_client)
        ret = owner_lost_refusal(dev) ? -EIO : ldrm_kms_wait_vblank(dev, &u, restart);
    else
        ret = ioctl_frame(file, DRM_IOCTL_WAIT_VBLANK, &u, sizeof(u), (uintptr_t)&u, &no_user, restart);
    if (ret == -EINTR && restart == 1) {
        *w = (struct linuxdrm_vblank){(uint32_t)u.request.type, u.request.sequence, 0, 0};
        return LINUXDRM_VBLANK_PENDING;
    }
    *w = (struct linuxdrm_vblank){(uint32_t)u.reply.type, u.reply.sequence, (uint32_t)u.reply.tval_sec,
                                  (uint32_t)u.reply.tval_usec};
    return ret;
}

int ldrm_wait_restart(const struct wait_queue_head *wq)
{
    const struct ldrm_frame *f = ldrm.frame;
    if (!f || !f->restart || ldrm.in_irq || !f->device || !f->device->drm || !f->device->drm->vblank) return 0;
    const struct drm_device *drm = f->device->drm;
    for (unsigned i = 0; i < drm->num_crtcs; i++)
        if (wq == &drm->vblank[i].queue) return f->restart;
    return 0;
}

static int ioctl_frame(struct linuxdrm_file *file, uint32_t cmd, void *argument, uint32_t argument_bytes,
                       linuxdrm_u64 argument_address, const struct linuxdrm_user *user, int restart)
{
    struct ldrm_frame f;
    if (!file) return -EINVAL;
    struct linuxdrm_device *dev = file->device;
    if (dev->held) return -EBUSY;
    dev->reply_valid = 0;
    if (argument_bytes != _IOC_SIZE(cmd) || (argument_bytes && (!argument || !argument_address))) return -EINVAL;
    /* drm_ioctl takes the argument as unsigned long (u64_to_user_ptr). */
    if (argument_address != (unsigned long)argument_address) return -EFAULT;
    /* Round 6 (D20): a device its owner took out of service refuses
     * requests; GEM_CLOSE still releases the client's object. */
    if (cmd != DRM_IOCTL_GEM_CLOSE && owner_lost_refusal(dev)) return -EIO;
    int ret = ldrm_enter(&f, dev);
    if (ret) return ret;
    f.restart = restart;
    if (__builtin_setjmp(f.jmp)) {
        ret = ldrm_unwound(&f);
        dev->reply_cmd = cmd;
        dev->reply_bytes = 0;
        dev->reply_valid = 1;
        return ret;
    }
    ldrm_set_pid(file->pid);
    ldrm_set_window(user, (uintptr_t)argument_address, argument, argument_bytes);
    if (ldrm.implicit_file != file) {
        ldrm.implicit_file = NULL;
        ldrm.file_mapper = NULL;
    }
    ldrm.reply_bytes = 0;
    dev->ioctls++;
    ldrm_agp_coherence();             /* round 6, N7: no PAT, write-back pages bound in the aperture */
    long r;
    struct drm_file *display = dev->display_file ? linuxdrm_drm_file(dev->display_file) : NULL;
    struct drm_file *caller = linuxdrm_drm_file(file);
    bool display_master = display && drm_is_current_master(display);
    bool display_import = display_master && caller && caller->authenticated &&
                          caller->master == display->master;
    /* fx-r300 (linuxdrm.h gem_names): a provider whose names are its DRI2
     * contract admits FLINK and OPEN for every file, as upstream drm_gem.c.
     * fx-drmrender: a render client's file (linuxdrm.h
     * LINUXDRM_OPEN_RENDER_ONLY) gets drm_ioctl's own answer: FLINK and OPEN
     * are not DRM_RENDER_ALLOW, so drm_ioctl_permit refuses them (-EACCES)
     * before any name is made or looked up. */
    bool names = dev->module->gem_names || file->render_only;
    if (!names &&
        ((cmd == DRM_IOCTL_GEM_FLINK && !(display_master && file == dev->display_file)) ||
         (cmd == DRM_IOCTL_GEM_OPEN && !display_import && !dev->module->name_open))) {
        /* Global GEM names share buffers across files and processes: no
         * cross-process sharing (doc section 3). Nothing is copied back. */
        r = -EOPNOTSUPP;
    } else if (!names && cmd == DRM_IOCTL_GEM_OPEN && !display_import &&
               (r = dev->module->name_open(file, ((const struct drm_gem_open *)argument)->name))) {
        /* fx-r300 round 7 (linuxdrm.h name_open): only a name the module
         * made and admits for this file; nothing is copied back. */
    } else if (ldrm_kms_ioctl_refused(dev, cmd, argument)) {
        /* Round 4 (D3): an OBJECTS module's mode objects are never
         * committed; nothing is copied back. */
        dev->kms_refused++;
        r = -EACCES;
    } else r = file->file.f_op && file->file.f_op->unlocked_ioctl ?
        file->file.f_op->unlocked_ioctl(&file->file, cmd, (unsigned long)argument_address) : -ENOTTY;
    truthful_caps(cmd, argument, r);
    dev->reply_cmd = cmd;
    dev->reply_bytes = ldrm.reply_bytes;
    dev->reply_valid = 1;
    ldrm_leave(&f);
    return (int)r;
}

uint32_t linuxdrm_ioctl_out(const struct linuxdrm_device *cdev, uint32_t cmd, uint32_t argument_bytes)
{
    struct linuxdrm_device *dev = (struct linuxdrm_device *)cdev;
    if (!dev || !dev->reply_valid || dev->reply_cmd != cmd || argument_bytes != _IOC_SIZE(cmd)) return 0;
    dev->reply_valid = 0;
    return dev->reply_bytes <= argument_bytes ? dev->reply_bytes : argument_bytes;
}

int linuxdrm_call(int (*fn)(void *), void *arg)
{
    struct ldrm_frame f;
    if (!fn) return -EINVAL;
    int ret = ldrm_enter(&f, NULL);
    if (ret) return ret;
    if (__builtin_setjmp(f.jmp)) return ldrm_unwound(&f);
    ret = fn(arg);
    ldrm_leave(&f);
    return ret;
}

int linuxdrm_execute(struct linuxdrm_device *dev, int (*fn)(void *), void *arg)
{
    struct ldrm_frame f;
    if (!dev || !fn) return -EINVAL;
    if (dev->held) return -EBUSY;
    if (dev->owner_lost) return -EIO;
    int ret = ldrm_enter(&f, dev);
    if (ret) return ret;
    if (__builtin_setjmp(f.jmp)) return ldrm_unwound(&f);
    ret = fn(arg);
    ldrm_leave(&f);
    return ret;
}

int linuxdrm_call_user(int (*fn)(void *), void *arg, const struct linuxdrm_user *user)
{
    struct ldrm_frame f;
    if (!fn || !user) return -EINVAL;
    int ret = ldrm_enter(&f, NULL);
    if (ret) return ret;
    if (__builtin_setjmp(f.jmp)) return ldrm_unwound(&f);
    ldrm_set_window(user, 0, NULL, 0);          /* restored by ldrm_leave (the frame's saved window) */
    ret = fn(arg);
    ldrm_leave(&f);
    return ret;
}

/* ---- polled progress, statistics ------------------------------------------ */
int linuxdrm_poll(struct linuxdrm_device *dev)
{
    struct ldrm_frame f;
    if (!dev) return -EINVAL;
    if (dev->held) return -EBUSY;
    int ret = ldrm_enter(&f, dev);
    if (ret) return ret;
    if (__builtin_setjmp(f.jmp)) return ldrm_unwound(&f);
    dev->polls++;
    ldrm_wait_step();
    ldrm_leave(&f);
    return dev->quarantined ? -EIO : 0;
}

void linuxdrm_get_stats(const struct linuxdrm_device *dev, struct linuxdrm_stats *out)
{
    *out = ldrm.stats;
    ldrm_mem_stats(out);
    ldrm_irq_stats(dev, out);
    out->agp_coherence_flushes = ldrm_agp_coherence_flushes();
    ldrm_firmware_stats(out);
    out->ioctls = out->opens = out->closes = out->polls = 0;
    out->files_open = 0;
    if (dev) {
        out->ioctls = dev->ioctls;
        out->opens = dev->opens;
        out->closes = dev->closes;
        out->polls = dev->polls;
        out->files_open = dev->files;
        out->kms_policy = dev->kms_policy;
        out->kms_refused = dev->kms_refused;
        out->kms_hotplugs = dev->kms_hotplugs;
        out->kms_commits = dev->kms_commits;
        out->kms_restores = dev->kms_restores;
    }
}
