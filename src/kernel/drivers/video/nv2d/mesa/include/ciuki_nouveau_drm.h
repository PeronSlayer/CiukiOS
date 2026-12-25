/* SPDX-License-Identifier: GPL-2.0-only
 * fx-mesanv stage 2: the DRM core interface (Linux v3.3 include/drm/drmP.h)
 * that the unmodified nouveau, TTM and drm_gem/drm_mm/drm_hashtab/drm_global
 * units use. Records keep the v3.3 field names the units touch; the inline
 * GEM reference helpers are copied from v3.3 drmP.h (lines 1557-1631)
 * unchanged. The DRM core functions that live in drm_stub.c, drm_drv.c,
 * drm_fops.c and drm_irq.c (device creation, open/release, ioctl dispatch,
 * irq install) are implemented by the port (port.c) with the v3.3
 * semantics, because the CiukiOS DRM dispatcher replaces the character
 * device and the interrupt line. */
#ifndef CIUKI_NOUVEAU_DRM_H
#define CIUKI_NOUVEAU_DRM_H
#include "ciuki_nouveau_linux.h"
#include "drm.h"
#include "drm_sarea.h"
#include "drm_mm.h"
#include "drm_hashtab.h"

#define DRM_NAME "drm"
#define DRM_UT_CORE 0x01
#define DRM_UT_DRIVER 0x02
#define DRM_UT_KMS 0x04
#define DRM_UT_PRIME 0x08
extern unsigned int drm_debug;
#define DRM_ERROR(fmt, ...) printk(KERN_ERR "[" DRM_NAME ":%s] *ERROR* " fmt, __func__, ##__VA_ARGS__)
#define DRM_INFO(fmt, ...) printk(KERN_INFO "[" DRM_NAME "] " fmt, ##__VA_ARGS__)
#define DRM_DEBUG(fmt, ...) do { if (drm_debug & DRM_UT_CORE) printk(KERN_DEBUG "[" DRM_NAME "] " fmt, ##__VA_ARGS__); } while (0)
#define DRM_DEBUG_DRIVER(fmt, ...) do { if (drm_debug & DRM_UT_DRIVER) printk(KERN_DEBUG "[" DRM_NAME "] " fmt, ##__VA_ARGS__); } while (0)
#define DRM_DEBUG_KMS(fmt, ...) do { if (drm_debug & DRM_UT_KMS) printk(KERN_DEBUG "[" DRM_NAME "] " fmt, ##__VA_ARGS__); } while (0)
#define DRM_LOG_KMS DRM_DEBUG_KMS
#define DRM_CURRENTPID 0
#define DRM_UDELAY(d) udelay(d)
#define DRM_IRQ_ARGS int irq, void *arg
#define pci_name(p) "0000:01:00.0"

#define DRIVER_USE_AGP 0x1
#define DRIVER_REQUIRE_AGP 0x2
#define DRIVER_USE_MTRR 0x4
#define DRIVER_PCI_DMA 0x8
#define DRIVER_SG 0x10
#define DRIVER_HAVE_DMA 0x20
#define DRIVER_HAVE_IRQ 0x40
#define DRIVER_IRQ_SHARED 0x80
#define DRIVER_IRQ_VBL 0x100
#define DRIVER_DMA_QUEUE 0x200
#define DRIVER_FB_DMA 0x400
#define DRIVER_IRQ_VBL2 0x800
#define DRIVER_GEM 0x1000
#define DRIVER_MODESET 0x2000
#define DRIVER_PRIME 0x4000

#define DRM_AUTH 0x1
#define DRM_MASTER 0x2
#define DRM_ROOT_ONLY 0x4
#define DRM_CONTROL_ALLOW 0x8
#define DRM_UNLOCKED 0x10
/* fx-gpunv render minor: render nodes came after v3.3. Linux v6.1.100
 * include/drm/drm_ioctl.h (enum drm_ioctl_flags) DRM_RENDER_ALLOW = BIT(5);
 * patches/nouveau_channel.c.patch puts it on the v3.3 nouveau_ioctls[] as
 * v6.1.100 nouveau_drm.c nouveau_ioctls[] (1183-1198) has it, and
 * mesa/device.c applies v6.1.100 drm_ioctl.c drm_ioctl_permit (531-553) to a
 * file of the render minor. */
#define DRM_RENDER_ALLOW 0x20
struct drm_device;
struct drm_file;
typedef int drm_ioctl_t(struct drm_device *dev, void *data, struct drm_file *file_priv);
typedef int drm_ioctl_compat_t(struct file *filp, unsigned int cmd, unsigned long arg);
struct drm_ioctl_desc {
    unsigned int cmd;
    int flags;
    drm_ioctl_t *func;
    unsigned int cmd_drv;
};
#define DRM_IOCTL_NR(n) _IOC_NR(n)
#define DRM_IOCTL_DEF_DRV(ioctl, _func, _flags) \
    [DRM_IOCTL_NR(DRM_##ioctl)] = {.cmd = DRM_##ioctl, .func = _func, .flags = _flags, .cmd_drv = DRM_IOCTL_##ioctl}

struct drm_local_map {
    resource_size_t offset;
    unsigned long size;
    enum drm_map_type type;
    int flags;
    void *handle;
    int mtrr;
};
struct drm_master;
struct drm_map_list {
    struct list_head head;
    struct drm_hash_item hash;
    struct drm_local_map *map;
    uint64_t user_token;
    struct drm_master *master;
    struct drm_mm_node *file_offset_node;
};
struct drm_gem_mm {
    struct drm_mm offset_manager;
    struct drm_open_hash offset_hash;
};
struct drm_gem_object {
    struct kref refcount;
    atomic_t handle_count;
    struct drm_device *dev;
    struct file *filp;
    struct drm_map_list map_list;
    size_t size;
    int name;
    uint32_t read_domains;
    uint32_t write_domain;
    uint32_t pending_read_domains;
    uint32_t pending_write_domain;
    void *driver_private;
};
#include "drm_crtc.h"
#define DRM_MINOR_CONTROL 2
/* v3.3 include/drm/drmP.h 933-936; v6.1.100 drm_file.h drm_is_render_client
 * is minor->type == DRM_MINOR_RENDER. */
#define DRM_MINOR_RENDER 3
struct drm_minor { int index; int type; struct drm_device *dev; struct drm_master *master;
    struct drm_mode_group mode_group; };
struct drm_magic_entry {
    struct list_head head;
    struct drm_hash_item hash_item;
    struct drm_file *priv;
};
struct drm_master {
    struct kref refcount;
    struct drm_minor *minor;
    void *driver_priv;
    struct drm_open_hash magiclist;
    struct list_head magicfree;
};
struct drm_file {
    int authenticated;
    pid_t pid;
    uid_t uid;
    unsigned long ioctl_count;
    struct list_head lhead;
    struct drm_minor *minor;
    struct idr object_idr;
    spinlock_t table_lock;
    struct file *filp;
    void *driver_priv;
    int is_master;
    struct drm_master *master;
    drm_magic_t magic;
    struct list_head fbs;
    wait_queue_head_t event_wait;
    struct list_head event_list;
    int event_space;
};
int drm_getmagic(struct drm_device *, void *, struct drm_file *);
int drm_authmagic(struct drm_device *, void *, struct drm_file *);
int drm_remove_magic(struct drm_master *, drm_magic_t);
/* Original v3.3 drmP.h event records; lists belong to their DRM file. */
struct drm_pending_event {
    struct drm_event *event;
    struct list_head link;
    struct drm_file *file_priv;
    pid_t pid;
    void (*destroy)(struct drm_pending_event *event);
};
struct drm_pending_vblank_event {
    struct drm_pending_event base;
    int pipe;
    struct drm_event_vblank event;
};
struct drm_mode_create_dumb;
struct drm_driver {
    int (*load)(struct drm_device *, unsigned long flags);
    int (*firstopen)(struct drm_device *);
    int (*open)(struct drm_device *, struct drm_file *);
    void (*preclose)(struct drm_device *, struct drm_file *);
    void (*postclose)(struct drm_device *, struct drm_file *);
    void (*lastclose)(struct drm_device *);
    int (*unload)(struct drm_device *);
    void (*reclaim_buffers)(struct drm_device *, struct drm_file *);
    u32 (*get_vblank_counter)(struct drm_device *, int crtc);
    int (*enable_vblank)(struct drm_device *, int crtc);
    void (*disable_vblank)(struct drm_device *, int crtc);
    irqreturn_t (*irq_handler)(DRM_IRQ_ARGS);
    void (*irq_preinstall)(struct drm_device *);
    int (*irq_postinstall)(struct drm_device *);
    void (*irq_uninstall)(struct drm_device *);
    int (*debugfs_init)(struct drm_minor *);
    void (*debugfs_cleanup)(struct drm_minor *);
    int (*gem_init_object)(struct drm_gem_object *);
    void (*gem_free_object)(struct drm_gem_object *);
    int (*gem_open_object)(struct drm_gem_object *, struct drm_file *);
    void (*gem_close_object)(struct drm_gem_object *, struct drm_file *);
    int (*dumb_create)(struct drm_file *, struct drm_device *, struct drm_mode_create_dumb *);
    int (*dumb_map_offset)(struct drm_file *, struct drm_device *, uint32_t handle, uint64_t *offset);
    int (*dumb_destroy)(struct drm_file *, struct drm_device *, uint32_t handle);
    const struct vm_operations_struct *gem_vm_ops;
    int major, minor, patchlevel;
    char *name, *desc, *date;
    u32 driver_features;
    int dev_priv_size;
    struct drm_ioctl_desc *ioctls;
    int num_ioctls;
    const struct file_operations *fops;
    struct list_head device_list;
};
#define DRM_SWITCH_POWER_ON 0
#define DRM_SWITCH_POWER_OFF 1
#define DRM_SWITCH_POWER_CHANGING 2
#include "drm_crtc.h"
/* v3.3 drmP.h records named by the vendored headers. */
struct drm_cmdline_mode {
    bool specified, refresh_specified, bpp_specified;
    int xres, yres, bpp, refresh;
    bool rb, interlace, cvt, margins;
    enum drm_connector_force force;
};
struct drm_info_list { const char *name; int (*show)(struct seq_file *, void *); u32 driver_features; void *data; };
#define DRM_AGP_MEM struct agp_memory
struct drm_agp_mem { unsigned long handle; DRM_AGP_MEM *memory; unsigned long bound; int pages; struct list_head head; };
#define DRM_ARRAY_SIZE(x) ARRAY_SIZE(x)
#define DRM_HZ HZ
struct drm_device {
    struct list_head driver_item;
    char *devname;
    int if_version;
    spinlock_t count_lock;
    struct mutex struct_mutex;
    int open_count;
    atomic_t ioctl_count;
    int buf_use;
    atomic_t buf_alloc;
    struct list_head filelist;
    struct list_head maplist;
    struct drm_open_hash map_hash;
    int vblank_enabled[2];
    int num_crtcs;
    unsigned vblank_refs[2], vblank_inmodeset[2];
    u32 vblank_sequence[2];          /* v3.3 drmP.h _vblank_count (the cooked count) */
    /* fx-gpunv A9, v3.3 drmP.h 1110-1127: the timestamp ring
     * (_vblank_time, DRM_VBLANKTIME_RBSIZE 2 per CRTC), last_vblank_wait and
     * vblank_event_list (queued DRM_EVENT_VBLANK records of drm_queue_vblank_event). */
    struct timeval vblank_time[2][2];
    u32 last_vblank_wait[2];
    struct list_head vblank_event_list;
    struct drm_connector *published_connectors[16];
    u32 hotplug_generation;
    unsigned console_accel_blocked;
    spinlock_t event_lock;
    int irq_enabled;
    struct device *dev;
    struct ciuki_nv_agp_head *agp;
    struct pci_dev *pdev;
    int pci_vendor;
    int pci_device;
    struct drm_driver *driver;
    void *dev_private;
    struct address_space *dev_mapping;
    int kms_init_error; /* first allocation failure of a void v3.3 constructor */
    struct drm_mode_config mode_config;
    struct drm_minor *primary;
    spinlock_t object_name_lock;
    struct idr object_name_idr;
    void *mm_private;
    int switch_power_state;
    atomic_t object_count;
    atomic_t object_memory;
};
static inline int drm_core_check_feature(struct drm_device *dev, int feature)
{ return (dev->driver->driver_features & feature) != 0; }
#define drm_core_has_AGP(dev) drm_core_check_feature((dev), DRIVER_USE_AGP)
#define drm_core_has_MTRR(dev) 0
#define drm_dev_to_irq(dev) ((dev)->pdev->irq)

/* DRM core entry points implemented by the port (drm_stub.c, drm_pci.c,
 * drm_irq.c, drm_fops.c semantics; port.c). */
int drm_pci_init(struct drm_driver *, struct pci_driver *);
void drm_pci_exit(struct drm_driver *, struct pci_driver *);
int drm_get_pci_dev(struct pci_dev *, const struct pci_device_id *, struct drm_driver *);
void drm_put_dev(struct drm_device *);
int drm_irq_install(struct drm_device *);
int drm_irq_uninstall(struct drm_device *);
int drm_open(struct inode *, struct file *);
int drm_release(struct inode *, struct file *);
long drm_ioctl(struct file *, unsigned int, unsigned long);
unsigned int drm_poll(struct file *, struct poll_table_struct *);
int drm_fasync(int, struct file *, int);
ssize_t drm_read(struct file *, char __user *, size_t, loff_t *);
u32 drm_vblank_count(struct drm_device *, int);
int drm_vblank_init(struct drm_device *, int);
void drm_vblank_cleanup(struct drm_device *);
bool drm_handle_vblank(struct drm_device *, int);
void drm_calc_timestamping_constants(struct drm_crtc *);
void drm_sysfs_hotplug_event(struct drm_device *);
void drm_vblank_pre_modeset(struct drm_device *, int);
void drm_vblank_post_modeset(struct drm_device *, int);
int drm_vblank_get(struct drm_device *, int);
void drm_vblank_put(struct drm_device *, int);
/* fx-gpunv A9: Linux v3.3 drm_irq.c 785-802, 1030-1061, 1063-1137, 1153-1238,
 * 1240-1272 (kms.c). drm_wait_vblank and drm_modeset_ctl are the
 * DRM_IOCTL_WAIT_VBLANK (DRM_UNLOCKED) and DRM_IOCTL_MODESET_CTL (0) handlers
 * of v3.3 drm_drv.c 128-130. */
u32 drm_vblank_count_and_time(struct drm_device *, int, struct timeval *);
int drm_wait_vblank(struct drm_device *, void *, struct drm_file *);
int drm_modeset_ctl(struct drm_device *, void *, struct drm_file *);
void drm_handle_vblank_events(struct drm_device *, int);
void drm_core_reclaim_buffers(struct drm_device *, struct drm_file *);
int drm_sysfs_connector_add(struct drm_connector *);
void drm_sysfs_connector_remove(struct drm_connector *);
/* DRM core functions the unmodified units name (port.c: drm_mmap refuses,
 * no mapping exists; drm_order is drm_bufs.c's; the class device is the
 * sysfs node of drm_sysfs.c, which the port does not create). */
int drm_mmap(struct file *, struct vm_area_struct *);
void drm_vm_open_locked(struct vm_area_struct *);
void drm_vm_close_locked(struct vm_area_struct *);
int drm_order(unsigned long size);
/* drm_agpsupport.c semantics over the shared requester-bound AGP owner. */
#define drm_unbind_agp(m) agp_unbind_memory(m)
#define drm_free_agp(m, p) agp_free_memory(m)
int drm_agp_acquire(struct drm_device *);
int drm_agp_release(struct drm_device *);
int drm_agp_info(struct drm_device *, struct drm_agp_info *);
int drm_agp_enable(struct drm_device *, struct drm_agp_mode);

/* drm_gem.c (vendored, unchanged). */
int drm_gem_init(struct drm_device *dev);
void drm_gem_destroy(struct drm_device *dev);
void drm_gem_object_release(struct drm_gem_object *obj);
void drm_gem_object_free(struct kref *kref);
struct drm_gem_object *drm_gem_object_alloc(struct drm_device *dev, size_t size);
int drm_gem_object_init(struct drm_device *dev, struct drm_gem_object *obj, size_t size);
int drm_gem_private_object_init(struct drm_device *dev, struct drm_gem_object *obj, size_t size);
void drm_gem_object_handle_free(struct drm_gem_object *obj);
void drm_gem_vm_open(struct vm_area_struct *vma);
void drm_gem_vm_close(struct vm_area_struct *vma);
int drm_gem_mmap(struct file *filp, struct vm_area_struct *vma);
#include "drm_global.h"
/* v3.3 drmP.h:1557-1631, unchanged. */
static inline void
drm_gem_object_reference(struct drm_gem_object *obj)
{
	kref_get(&obj->refcount);
}

static inline void
drm_gem_object_unreference(struct drm_gem_object *obj)
{
	if (obj != NULL)
		kref_put(&obj->refcount, drm_gem_object_free);
}

static inline void
drm_gem_object_unreference_unlocked(struct drm_gem_object *obj)
{
	if (obj != NULL) {
		struct drm_device *dev = obj->dev;
		mutex_lock(&dev->struct_mutex);
		kref_put(&obj->refcount, drm_gem_object_free);
		mutex_unlock(&dev->struct_mutex);
	}
}

int drm_gem_handle_create(struct drm_file *file_priv,
			  struct drm_gem_object *obj,
			  u32 *handlep);
int drm_gem_handle_delete(struct drm_file *filp, u32 handle);

static inline void
drm_gem_object_handle_reference(struct drm_gem_object *obj)
{
	drm_gem_object_reference(obj);
	atomic_inc(&obj->handle_count);
}

static inline void
drm_gem_object_handle_unreference(struct drm_gem_object *obj)
{
	if (obj == NULL)
		return;

	if (atomic_read(&obj->handle_count) == 0)
		return;
	/*
	 * Must bump handle count first as this may be the last
	 * ref, in which case the object would disappear before we
	 * checked for a name
	 */
	if (atomic_dec_and_test(&obj->handle_count))
		drm_gem_object_handle_free(obj);
	drm_gem_object_unreference(obj);
}

static inline void
drm_gem_object_handle_unreference_unlocked(struct drm_gem_object *obj)
{
	if (obj == NULL)
		return;

	if (atomic_read(&obj->handle_count) == 0)
		return;

	/*
	* Must bump handle count first as this may be the last
	* ref, in which case the object would disappear before we
	* checked for a name
	*/

	if (atomic_dec_and_test(&obj->handle_count))
		drm_gem_object_handle_free(obj);
	drm_gem_object_unreference_unlocked(obj);
}

void drm_gem_free_mmap_offset(struct drm_gem_object *obj);
int drm_gem_create_mmap_offset(struct drm_gem_object *obj);
struct drm_gem_object *drm_gem_object_lookup(struct drm_device *dev, struct drm_file *filp, u32 handle);
int drm_gem_close_ioctl(struct drm_device *dev, void *data, struct drm_file *file_priv);
int drm_gem_flink_ioctl(struct drm_device *dev, void *data, struct drm_file *file_priv);
int drm_gem_open_ioctl(struct drm_device *dev, void *data, struct drm_file *file_priv);
void drm_gem_open(struct drm_device *dev, struct drm_file *file_private);
void drm_gem_release(struct drm_device *dev, struct drm_file *file_private);
#endif
