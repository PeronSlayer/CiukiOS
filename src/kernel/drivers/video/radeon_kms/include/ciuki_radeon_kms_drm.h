/* SPDX-License-Identifier: GPL-2.0-only
 * fx-r300 round 1: the Linux v6.1.100 DRM, KMS-type, dma-fence, dma-resv
 * and TTM declarations the radeon units use; included by
 * ciuki_radeon_kms_linux.h. Field names and types follow Linux v6.1.100
 * (include/drm/drm_gem.h, drm_device.h, drm_file.h, drm_crtc.h,
 * drm_modes.h, drm_framebuffer.h, drm_fourcc.h, display/drm_dp_helper.h,
 * include/linux/dma-fence.h, dma-resv.h, include/drm/ttm/ headers), reduced to
 * the members the compiled units use. The function bodies of dma-fence,
 * dma-resv, GEM and TTM are the shared fx-gpuplat services; round 1's host
 * tests link a test double (tests/host/radeon_kms_services.c). KMS helpers
 * are declared for the display paths of r100.c, which the CiukiOS owner
 * never calls (design section 3.2): ../excluded.c refuses them. */
#ifndef CIUKI_RADEON_KMS_DRM_H
#define CIUKI_RADEON_KMS_DRM_H

/* ---- uapi drm.h pieces radeon_drm.h uses -------------------------------- */
#include "drm.h"

/* ---- dma-fence (include/linux/dma-fence.h) ------------------------------ */
struct dma_fence;
struct dma_fence_cb;
typedef void (*dma_fence_func_t)(struct dma_fence *fence, struct dma_fence_cb *cb);
struct dma_fence_cb { struct list_head node; dma_fence_func_t func; };
struct rcu_head { void *next; void (*func)(struct rcu_head *); };
struct dma_fence {
    spinlock_t *lock;
    const struct dma_fence_ops *ops;
    union { struct list_head cb_list; ktime_t timestamp; struct rcu_head rcu; };
    u64 context;
    u64 seqno;
    unsigned long flags;
    struct kref refcount;
    int error;
};
enum dma_fence_flag_bits {
    DMA_FENCE_FLAG_SIGNALED_BIT,
    DMA_FENCE_FLAG_TIMESTAMP_BIT,
    DMA_FENCE_FLAG_ENABLE_SIGNAL_BIT,
    DMA_FENCE_FLAG_USER_BITS,
};
struct dma_fence_ops {
    bool use_64bit_seqno;
    const char *(*get_driver_name)(struct dma_fence *fence);
    const char *(*get_timeline_name)(struct dma_fence *fence);
    bool (*enable_signaling)(struct dma_fence *fence);
    bool (*signaled)(struct dma_fence *fence);
    signed long (*wait)(struct dma_fence *fence, bool intr, signed long timeout);
    void (*release)(struct dma_fence *fence);
    void (*fence_value_str)(struct dma_fence *fence, char *str, int size);
    void (*timeline_value_str)(struct dma_fence *fence, char *str, int size);
};
void dma_fence_init(struct dma_fence *fence, const struct dma_fence_ops *ops, spinlock_t *lock, u64 context, u64 seqno);
void dma_fence_release(struct kref *kref);
void dma_fence_free(struct dma_fence *fence);
u64 dma_fence_context_alloc(unsigned num);
int dma_fence_signal(struct dma_fence *fence);
int dma_fence_signal_locked(struct dma_fence *fence);
signed long dma_fence_default_wait(struct dma_fence *fence, bool intr, signed long timeout);
signed long dma_fence_wait_timeout(struct dma_fence *, bool intr, signed long timeout);
int dma_fence_add_callback(struct dma_fence *fence, struct dma_fence_cb *cb, dma_fence_func_t func);
bool dma_fence_remove_callback(struct dma_fence *fence, struct dma_fence_cb *cb);
void dma_fence_enable_sw_signaling(struct dma_fence *fence);
static inline struct dma_fence *dma_fence_get(struct dma_fence *fence) { if (fence) kref_get(&fence->refcount); return fence; }
static inline void dma_fence_put(struct dma_fence *fence) { if (fence) kref_put(&fence->refcount, dma_fence_release); }
static inline bool dma_fence_is_signaled(struct dma_fence *fence)
{
    if (test_bit(DMA_FENCE_FLAG_SIGNALED_BIT, &fence->flags)) return true;
    if (fence->ops->signaled && fence->ops->signaled(fence)) { dma_fence_signal(fence); return true; }
    return false;
}
static inline bool dma_fence_is_signaled_locked(struct dma_fence *fence)
{
    if (test_bit(DMA_FENCE_FLAG_SIGNALED_BIT, &fence->flags)) return true;
    if (fence->ops->signaled && fence->ops->signaled(fence)) { dma_fence_signal_locked(fence); return true; }
    return false;
}
static inline signed long dma_fence_wait(struct dma_fence *fence, bool intr)
{ signed long ret = dma_fence_wait_timeout(fence, intr, MAX_SCHEDULE_TIMEOUT); return ret < 0 ? ret : 0; }
static inline bool dma_fence_is_later(struct dma_fence *f1, struct dma_fence *f2) { return f1->seqno > f2->seqno; }

/* ---- dma-resv (include/linux/dma-resv.h) --------------------------------
 * The fence slots (struct dma_resv_list) are the thin adapter's (../fence.c)
 * until fx-gpuplat compiles drivers/dma-buf/dma-resv.c once. The ww_mutex is
 * the module's plain lock word; ctx records the acquire ticket that holds it
 * (ttm_eu_reserve_buffers' -EALREADY test). */
enum dma_resv_usage { DMA_RESV_USAGE_KERNEL, DMA_RESV_USAGE_WRITE, DMA_RESV_USAGE_READ, DMA_RESV_USAGE_BOOKKEEP };
static inline enum dma_resv_usage dma_resv_usage_rw(bool write) { return write ? DMA_RESV_USAGE_READ : DMA_RESV_USAGE_WRITE; }
struct dma_resv_list;
struct dma_resv { struct ww_mutex lock; struct dma_resv_list *fences; };
struct dma_resv_iter {
    struct dma_resv *obj;
    enum dma_resv_usage usage;
    struct dma_fence *fence;
    enum dma_resv_usage fence_usage;
    unsigned int index;
    struct dma_resv_list *fences;
    unsigned int num_fences;
    bool is_restarted;
};
static inline void dma_resv_iter_begin(struct dma_resv_iter *cursor, struct dma_resv *obj, enum dma_resv_usage usage)
{ cursor->obj = obj; cursor->usage = usage; cursor->fence = NULL; cursor->index = 0; cursor->fences = NULL; cursor->num_fences = 0; cursor->is_restarted = false; }
static inline void dma_resv_iter_end(struct dma_resv_iter *cursor) { (void)cursor; }
struct dma_fence *dma_resv_iter_first(struct dma_resv_iter *cursor);
struct dma_fence *dma_resv_iter_next(struct dma_resv_iter *cursor);
#define dma_resv_for_each_fence(cursor, obj, usage, fence) \
    for (dma_resv_iter_begin(cursor, obj, usage), fence = dma_resv_iter_first(cursor); fence; fence = dma_resv_iter_next(cursor))
void dma_resv_init(struct dma_resv *obj);
void dma_resv_fini(struct dma_resv *obj);
int dma_resv_reserve_fences(struct dma_resv *obj, unsigned int num_fences);
void dma_resv_add_fence(struct dma_resv *obj, struct dma_fence *fence, enum dma_resv_usage usage);
long dma_resv_wait_timeout(struct dma_resv *obj, enum dma_resv_usage usage, bool intr, unsigned long timeout);
bool dma_resv_test_signaled(struct dma_resv *obj, enum dma_resv_usage usage);
int dma_resv_get_singleton(struct dma_resv *obj, enum dma_resv_usage usage, struct dma_fence **fence);
#define dma_resv_assert_held(obj) ((void)(obj))
/* ww_mutex_lock: a second acquisition under the same ticket is -EALREADY
 * (ttm_eu_reserve_buffers moves the duplicate entry aside). */
static inline int dma_resv_lock(struct dma_resv *obj, struct ww_acquire_ctx *ctx)
{
    if (ctx && obj->lock.base.locked && obj->lock.ctx == ctx) return -EALREADY;
    mutex_lock(&obj->lock.base);
    obj->lock.ctx = ctx;
    return 0;
}
static inline int dma_resv_lock_interruptible(struct dma_resv *obj, struct ww_acquire_ctx *ctx) { return dma_resv_lock(obj, ctx); }
static inline bool dma_resv_trylock(struct dma_resv *obj)
{ if (!mutex_trylock(&obj->lock.base)) return false; obj->lock.ctx = NULL; return true; }
static inline bool dma_resv_is_locked(struct dma_resv *obj) { return mutex_is_locked(&obj->lock.base); }
static inline void dma_resv_unlock(struct dma_resv *obj) { if (obj->lock.base.locked == 1) obj->lock.ctx = NULL; mutex_unlock(&obj->lock.base); }
static inline void ww_acquire_init(struct ww_acquire_ctx *ctx, struct ww_class *ww_class) { (void)ctx; (void)ww_class; }
static inline void ww_acquire_done(struct ww_acquire_ctx *ctx) { (void)ctx; }
static inline void ww_acquire_fini(struct ww_acquire_ctx *ctx) { (void)ctx; }
extern struct ww_class reservation_ww_class;

/* ---- DRM core (drm_device.h, drm_file.h, drm_gem.h, drm_vma_manager.h,
 * drm_ioctl.h, drm_drv.h, drm_prime.h of Linux v6.1.100), reduced to what
 * the radeon units and the thin GEM adapter (../gem.c) use. The handle table
 * and the offset manager are the adapter's until fx-gpuplat compiles
 * drm_gem.c and drm_vma_manager.c once (gpu-platform-complete.md 4.3). ---- */
struct drm_minor { int index; struct dentry *debugfs_root; struct drm_device *dev; };
struct drm_mode_config {
    struct mutex mutex;
    int num_connector, num_encoder, num_crtc;
    struct list_head connector_list, encoder_list, crtc_list, plane_list, fb_list;
    int min_width, min_height, max_width, max_height;
    const void *funcs;
    resource_size_t fb_base;
    bool poll_enabled;
    u32 preferred_depth, prefer_shadow;
    bool async_page_flip;
    void *helper_private;
};
struct drm_vblank_crtc;
struct drm_device;
struct drm_file;
/* linux/fs.h: a CiukiOS client of the module is one struct file whose
 * private_data is its drm_file (drm_open semantics, ../device.c). */
typedef unsigned int __poll_t;
struct poll_table_struct;
struct file { void *private_data; unsigned int f_flags; };
struct file_operations {
    struct module *owner;
    loff_t (*llseek)(struct file *, loff_t, int);
    ssize_t (*read)(struct file *, char __user *, size_t, loff_t *);
    __poll_t (*poll)(struct file *, struct poll_table_struct *);
    long (*unlocked_ioctl)(struct file *, unsigned int, unsigned long);
    long (*compat_ioctl)(struct file *, unsigned int, unsigned long);
    int (*mmap)(struct file *, struct vm_area_struct *);
    int (*open)(struct inode *, struct file *);
    int (*release)(struct inode *, struct file *);
};
int drm_open(struct inode *inode, struct file *filp);
int drm_release(struct inode *inode, struct file *filp);
__poll_t drm_poll(struct file *filp, struct poll_table_struct *wait);
ssize_t drm_read(struct file *filp, char __user *buffer, size_t count, loff_t *offset);
static inline bool drm_can_sleep(void) { return true; }
static inline bool drm_firmware_drivers_only(void) { return false; }
struct drm_gem_object;
struct file_operations;
typedef int drm_ioctl_t(struct drm_device *dev, void *data, struct drm_file *file_priv);
enum drm_ioctl_flags { DRM_AUTH = 1 << 0, DRM_MASTER = 1 << 1, DRM_ROOT_ONLY = 1 << 2, DRM_UNLOCKED = 1 << 4, DRM_RENDER_ALLOW = 1 << 5 };
struct drm_ioctl_desc { unsigned int cmd; enum drm_ioctl_flags flags; drm_ioctl_t *func; const char *name; };
#define DRM_IOCTL_NR(n) _IOC_NR(n)
#define DRM_IOCTL_TYPE(n) _IOC_TYPE(n)
#define DRM_IOCTL_DEF_DRV(ioctl, _func, _flags) \
    [DRM_IOCTL_NR(DRM_IOCTL_##ioctl) - DRM_COMMAND_BASE] = {.cmd = DRM_IOCTL_##ioctl, .flags = _flags, .func = _func, .name = #ioctl}
int drm_invalid_op(struct drm_device *dev, void *data, struct drm_file *file_priv);
long drm_ioctl(struct file *filp, unsigned int cmd, unsigned long arg);
long drm_compat_ioctl(struct file *filp, unsigned int cmd, unsigned long arg);
#define DRIVER_GEM (1u << 0)
#define DRIVER_MODESET (1u << 1)
#define DRIVER_RENDER (1u << 3)
#define DRIVER_ATOMIC (1u << 4)
#define DRIVER_SYNCOBJ (1u << 5)
#define DRIVER_LEGACY (1u << 31)
struct dma_buf;
struct dma_buf_attachment;
struct drm_mode_create_dumb;
/* drm_drv.h struct drm_driver (fx-gpuplat names the shared one
 * drm_driver_linux; this family-local header keeps the upstream name). */
struct drm_driver {
    int (*load)(struct drm_device *, unsigned long flags);
    int (*open)(struct drm_device *, struct drm_file *);
    void (*postclose)(struct drm_device *, struct drm_file *);
    void (*lastclose)(struct drm_device *);
    void (*unload)(struct drm_device *);
    void (*release)(struct drm_device *);
    void (*master_set)(struct drm_device *, struct drm_file *, bool);
    void (*master_drop)(struct drm_device *, struct drm_file *);
    void (*debugfs_init)(struct drm_minor *);
    struct drm_gem_object *(*gem_create_object)(struct drm_device *, size_t);
    int (*prime_handle_to_fd)(struct drm_device *, struct drm_file *, u32 handle, u32 flags, int *prime_fd);
    int (*prime_fd_to_handle)(struct drm_device *, struct drm_file *, int prime_fd, u32 *handle);
    struct drm_gem_object *(*gem_prime_import)(struct drm_device *, struct dma_buf *);
    struct drm_gem_object *(*gem_prime_import_sg_table)(struct drm_device *, struct dma_buf_attachment *, struct sg_table *);
    int (*gem_prime_mmap)(struct drm_gem_object *, struct vm_area_struct *);
    int (*dumb_create)(struct drm_file *, struct drm_device *, struct drm_mode_create_dumb *);
    int (*dumb_map_offset)(struct drm_file *, struct drm_device *, u32 handle, u64 *offset);
    int major, minor, patchlevel;
    const char *name, *desc, *date;
    u32 driver_features;
    const struct drm_ioctl_desc *ioctls;
    int num_ioctls;
    const struct file_operations *fops;
};
struct drm_vma_offset_manager;
struct inode { struct address_space *i_mapping; };
struct drm_device {
    struct device *dev;
    struct pci_dev *pdev;
    void *dev_private;
    struct drm_minor *primary, *render;
    const struct drm_driver *driver;
    struct drm_mode_config mode_config;
    int num_crtcs;
    struct drm_vblank_crtc *vblank;
    bool irq_enabled;
    int switch_power_state;
    atomic_t open_count;
    u32 max_vblank_count;
    bool vblank_disable_immediate;
    spinlock_t event_lock;
    struct mutex struct_mutex;
    struct mutex filelist_mutex;
    struct list_head filelist;
    struct inode *anon_inode;
    struct drm_vma_offset_manager *vma_offset_manager;
    bool unplugged;
};
#define DRM_SWITCH_POWER_ON 0
#define DRM_SWITCH_POWER_OFF 1
#define DRM_SWITCH_POWER_CHANGING 2
#define DRM_SWITCH_POWER_DYNAMIC_OFF 3
static inline bool drm_core_check_feature(const struct drm_device *dev, u32 feature) { return dev->driver->driver_features & feature; }
static inline bool drm_dev_is_unplugged(struct drm_device *dev) { return dev->unplugged; }
void drm_kms_helper_poll_enable(struct drm_device *dev);
int drm_vblank_init(struct drm_device *dev, unsigned int num_vblanks);
void drm_helper_hpd_irq_event(struct drm_device *dev);
void drm_modeset_lock_all(struct drm_device *dev);
void drm_modeset_unlock_all(struct drm_device *dev);
static inline bool drm_need_swiotlb(int dma_bits) { (void)dma_bits; return false; }
static inline bool drm_arch_can_wc_memory(void) { return true; }
void drm_kms_helper_poll_disable(struct drm_device *dev);
void drm_fb_helper_lastclose(struct drm_device *dev);
struct drm_device *drm_dev_alloc(const struct drm_driver *driver, struct device *parent);
int drm_dev_register(struct drm_device *dev, unsigned long flags);
void drm_dev_put(struct drm_device *dev);
void drm_put_dev(struct drm_device *dev);
int drm_aperture_remove_conflicting_pci_framebuffers(struct pci_dev *pdev, const struct drm_driver *req_driver);
/* The per-client handle table of the adapter (drm_gem.c object_idr). */
struct ciuki_radeon_kms_handles;
struct drm_file {
    void *driver_priv;
    struct pid *pid;
    bool authenticated;
    bool is_master;
    int minor_type;
    struct drm_minor *minor;
    struct ciuki_radeon_kms_handles *object_idr;
    spinlock_t table_lock;
    struct list_head lhead;
    struct file *filp;
};
#define DRM_MINOR_PRIMARY 0
#define DRM_MINOR_RENDER 2
static inline bool drm_is_render_client(const struct drm_file *file_priv) { return file_priv->minor_type == DRM_MINOR_RENDER; }
/* drm_vma_manager.h: the fake mmap offset of an object and the clients
 * allowed to map it (drm_vma_node_allow/revoke/is_allowed). */
#define DRM_VMA_NODE_FILES 4
struct drm_vma_offset_node {
    u64 start;              /* in pages, as vm_node.start */
    unsigned long size;     /* pages */
    struct { struct drm_file *file; unsigned int count; } files[DRM_VMA_NODE_FILES];
    struct list_head link;
    void *driver_private;
};
static inline u64 drm_vma_node_start(const struct drm_vma_offset_node *node) { return node->start; }
static inline unsigned long drm_vma_node_size(struct drm_vma_offset_node *node) { return node->size; }
static inline u64 drm_vma_node_offset_addr(struct drm_vma_offset_node *node) { return node->start << PAGE_SHIFT; }
static inline bool drm_vma_node_has_offset(struct drm_vma_offset_node *node) { return node->size != 0; }
static inline void drm_vma_node_reset(struct drm_vma_offset_node *node) { memset(node, 0, sizeof(*node)); }
int drm_vma_offset_add(struct drm_vma_offset_manager *mgr, struct drm_vma_offset_node *node, unsigned long pages);
void drm_vma_offset_remove(struct drm_vma_offset_manager *mgr, struct drm_vma_offset_node *node);
int drm_vma_node_allow(struct drm_vma_offset_node *node, struct drm_file *tag);
void drm_vma_node_revoke(struct drm_vma_offset_node *node, struct drm_file *tag);
bool drm_vma_node_is_allowed(struct drm_vma_offset_node *node, struct drm_file *tag);
struct iosys_map;
struct drm_gem_object_funcs {
    void (*free)(struct drm_gem_object *obj);
    int (*open)(struct drm_gem_object *obj, struct drm_file *file);
    void (*close)(struct drm_gem_object *obj, struct drm_file *file);
    void (*print_info)(void *p, unsigned int indent, const struct drm_gem_object *obj);
    struct dma_buf *(*export)(struct drm_gem_object *obj, int flags);
    int (*pin)(struct drm_gem_object *obj);
    void (*unpin)(struct drm_gem_object *obj);
    struct sg_table *(*get_sg_table)(struct drm_gem_object *obj);
    int (*vmap)(struct drm_gem_object *obj, struct iosys_map *map);
    void (*vunmap)(struct drm_gem_object *obj, struct iosys_map *map);
    int (*mmap)(struct drm_gem_object *obj, struct vm_area_struct *vma);
    const struct vm_operations_struct *vm_ops;
};
struct drm_gem_object {
    struct kref refcount;
    unsigned handle_count;
    struct drm_device *dev;
    struct file *filp;
    struct drm_vma_offset_node vma_node;
    size_t size;
    int name;
    struct dma_buf *dma_buf;
    struct dma_buf_attachment *import_attach;
    struct dma_resv *resv;
    struct dma_resv _resv;
    const struct drm_gem_object_funcs *funcs;
};
void drm_gem_private_object_init(struct drm_device *dev, struct drm_gem_object *obj, size_t size);
void drm_gem_object_release(struct drm_gem_object *obj);
struct drm_gem_object *drm_gem_object_lookup(struct drm_file *filp, u32 handle);
void drm_gem_object_free(struct kref *kref);
static inline void drm_gem_object_get(struct drm_gem_object *obj) { kref_get(&obj->refcount); }
static inline void drm_gem_object_put(struct drm_gem_object *obj) { if (obj) kref_put(&obj->refcount, drm_gem_object_free); }
int drm_gem_handle_create(struct drm_file *file_priv, struct drm_gem_object *obj, u32 *handlep);
int drm_gem_handle_delete(struct drm_file *filp, u32 handle);
void drm_gem_release(struct drm_device *dev, struct drm_file *file_private);
/* drm_prime.h: PRIME export/import is refused (no cross-process sharing,
 * gpu-platform-complete.md 4.2); radeon_prime.c compiles unchanged. */
struct sg_table *drm_prime_pages_to_sg(struct drm_device *dev, struct page **pages, unsigned int nr_pages);
struct dma_buf *drm_gem_prime_export(struct drm_gem_object *obj, int flags);
void drm_prime_gem_destroy(struct drm_gem_object *obj, struct sg_table *sg);
int drm_prime_sg_to_dma_addr_array(struct sg_table *sgt, dma_addr_t *addrs, int max_pages);
int drm_gem_prime_handle_to_fd(struct drm_device *dev, struct drm_file *file_priv, u32 handle, u32 flags, int *prime_fd);
int drm_gem_prime_fd_to_handle(struct drm_device *dev, struct drm_file *file_priv, int prime_fd, u32 *handle);
int drm_gem_prime_mmap(struct drm_gem_object *obj, struct vm_area_struct *vma);
int drm_gem_mmap(struct file *filp, struct vm_area_struct *vma);
struct dma_buf_export_info { const char *exp_name; void *priv; size_t size; int flags; struct dma_resv *resv; };
struct dma_buf { size_t size; void *priv; struct dma_resv *resv; };
struct dma_buf_attachment { struct dma_buf *dmabuf; void *importer_priv; };

/* ---- KMS types (drm_modes.h, drm_crtc.h, drm_framebuffer.h, ...) ---------
 * Present because radeon_mode.h embeds them; the CiukiOS owner never sets
 * a mode through this module (one display owner). */
#define DRM_DISPLAY_MODE_LEN 32
struct drm_display_mode {
    char name[DRM_DISPLAY_MODE_LEN];
    int clock;
    u16 hdisplay, hsync_start, hsync_end, htotal, hskew;
    u16 vdisplay, vsync_start, vsync_end, vtotal, vscan;
    u32 flags;
    int crtc_clock;
    u16 crtc_hdisplay, crtc_hblank_start, crtc_hblank_end, crtc_hsync_start, crtc_hsync_end, crtc_htotal, crtc_hskew;
    u16 crtc_vdisplay, crtc_vblank_start, crtc_vblank_end, crtc_vsync_start, crtc_vsync_end, crtc_vtotal;
    u32 type;
    int width_mm, height_mm;
    struct list_head head;
};
#define DRM_MODE_FLAG_PHSYNC (1 << 0)
#define DRM_MODE_FLAG_NHSYNC (1 << 1)
#define DRM_MODE_FLAG_PVSYNC (1 << 2)
#define DRM_MODE_FLAG_NVSYNC (1 << 3)
#define DRM_MODE_FLAG_INTERLACE (1 << 4)
#define DRM_MODE_FLAG_DBLSCAN (1 << 5)
#define DRM_MODE_FLAG_CSYNC (1 << 6)
#define CRTC_INTERLACE_HALVE_V (1 << 0)
#define EDID_LENGTH 128
void drm_mode_set_crtcinfo(struct drm_display_mode *p, int adjust_flags);
struct edid;
bool drm_edid_is_valid(struct edid *edid);
struct drm_format_info { u32 format; u8 depth; u8 num_planes; u8 cpp[4]; u8 char_per_block[4]; u8 block_w[4]; u8 block_h[4]; u8 hsub, vsub; bool has_alpha, is_yuv; };
struct drm_framebuffer {
    struct drm_device *dev;
    struct list_head head;
    const struct drm_format_info *format;
    const void *funcs;
    unsigned int pitches[4];
    unsigned int offsets[4];
    u64 modifier;
    unsigned int width, height;
    int flags;
    struct drm_gem_object *obj[4];
};
struct drm_plane { struct drm_device *dev; struct drm_framebuffer *fb; struct drm_crtc *crtc; };
struct drm_property { struct list_head head; u32 flags; char name[32]; };
struct drm_pending_vblank_event { struct drm_crtc *crtc; u64 sequence; };
struct drm_crtc_funcs;
struct drm_mode_object { u32 id, type; };
struct drm_crtc {
    struct drm_device *dev;
    struct drm_mode_object base;
    struct list_head head;
    char *name;
    struct drm_plane *primary, *cursor;
    unsigned index;
    bool enabled;
    struct drm_display_mode mode, hwmode;
    int x, y;
    const struct drm_crtc_funcs *funcs;
    u32 gamma_size;
    u16 *gamma_store;
    const void *helper_private;
};
struct drm_encoder {
    struct drm_device *dev;
    struct list_head head;
    char *name;
    int encoder_type;
    unsigned index;
    u32 possible_crtcs, possible_clones;
    struct drm_crtc *crtc;
    const void *funcs;
    const void *helper_private;
};
enum drm_connector_status { connector_status_connected = 1, connector_status_disconnected = 2, connector_status_unknown = 3 };
struct drm_connector {
    struct drm_device *dev;
    struct list_head head;
    char *name;
    int connector_type, connector_type_id;
    bool interlace_allowed, doublescan_allowed;
    enum drm_connector_status status;
    int dpms;
    struct drm_encoder *encoder;
    const void *funcs;
    const void *helper_private;
    u8 polled;
    struct { int dummy; } display_info;
};
#define DP_RECEIVER_CAP_SIZE 0xf
#define DP_MAX_DOWNSTREAM_PORTS 0x10
enum mode_set_atomic { LEAVE_ATOMIC_MODE_SET, ENTER_ATOMIC_MODE_SET };
struct edid { u8 header[8]; u8 data[120]; };
struct drm_dp_aux_msg { unsigned int address; u8 request; u8 reply; void *buffer; size_t size; };
struct drm_dp_aux {
    const char *name;
    struct i2c_adapter ddc;
    struct device *dev;
    struct drm_device *drm_dev;
    struct mutex hw_mutex;
    ssize_t (*transfer)(struct drm_dp_aux *aux, struct drm_dp_aux_msg *msg);
};
struct drm_mode_fb_cmd2 { u32 fb_id, width, height, pixel_format, flags; u32 handles[4], pitches[4], offsets[4]; u64 modifier[4]; };
struct drm_mode_create_dumb { u32 height, width, bpp, flags, handle, pitch; u64 size; };
#define DRM_MODE_CONNECTOR_Unknown 0
#define DRM_MODE_CONNECTOR_VGA 1
#define DRM_MODE_CONNECTOR_DVII 2
#define DRM_MODE_CONNECTOR_DVID 3
#define DRM_MODE_CONNECTOR_DVIA 4
#define DRM_MODE_CONNECTOR_Composite 5
#define DRM_MODE_CONNECTOR_SVIDEO 6
#define DRM_MODE_CONNECTOR_LVDS 7
#define DRM_MODE_CONNECTOR_Component 8
#define DRM_MODE_CONNECTOR_9PinDIN 9
#define DRM_MODE_CONNECTOR_DisplayPort 10
#define DRM_MODE_CONNECTOR_HDMIA 11
#define DRM_MODE_CONNECTOR_HDMIB 12
#define DRM_MODE_CONNECTOR_TV 13
#define DRM_MODE_CONNECTOR_eDP 14
#define DRM_MODE_DPMS_ON 0
#define DRM_MODE_DPMS_STANDBY 1
#define DRM_MODE_DPMS_SUSPEND 2
#define DRM_MODE_DPMS_OFF 3
#define drm_for_each_crtc(crtc, dev) list_for_each_entry(crtc, &(dev)->mode_config.crtc_list, head)
#define drm_for_each_encoder(encoder, dev) list_for_each_entry(encoder, &(dev)->mode_config.encoder_list, head)
struct drm_crtc *drm_crtc_find(struct drm_device *dev, struct drm_file *file_priv, u32 id);
/* drm_vblank.h */
u64 drm_crtc_vblank_count(struct drm_crtc *crtc);
int drm_crtc_vblank_get(struct drm_crtc *crtc);
void drm_crtc_vblank_put(struct drm_crtc *crtc);
bool drm_handle_vblank(struct drm_device *dev, unsigned int pipe);
bool drm_crtc_handle_vblank(struct drm_crtc *crtc);
void drm_crtc_send_vblank_event(struct drm_crtc *crtc, struct drm_pending_vblank_event *e);
struct drm_connector;
int drm_helper_connector_dpms(struct drm_connector *connector, int mode);
void drm_helper_resume_force_mode(struct drm_device *dev);
u32 drm_get_last_vbltimestamp_unused(void);

/* ---- TTM (include/drm/ttm/ttm_placement.h, ttm_resource.h, ttm_tt.h,
 * ttm_pool.h, ttm_device.h, ttm_bo_api.h, ttm_bo_driver.h,
 * ttm_range_manager.h, ttm_execbuf_util.h of Linux v6.1.100). Structure
 * and member names as upstream, reduced to what radeon and the thin adapter
 * (../ttm.c, fx-r300 round 2) use; the upstream static inlines are kept
 * inline. The function bodies are the thin adapter until fx-gpuplat
 * compiles drivers/gpu/drm/ttm/ once (gpu-platform-complete.md 4.4). ---- */
struct ttm_operation_ctx {
    bool interruptible, no_wait_gpu, gfp_retry_mayfail, allow_res_evict, force_alloc;
    struct dma_resv *resv;
    u64 bytes_moved;
};
struct vm_fault;
struct vm_area_struct;
#define TTM_PL_SYSTEM 0
#define TTM_PL_TT 1
#define TTM_PL_VRAM 2
#define TTM_PL_PRIV 3
#define TTM_PL_FLAG_CONTIGUOUS (1 << 0)
#define TTM_PL_FLAG_TOPDOWN (1 << 1)
#define TTM_PL_FLAG_TEMPORARY (1 << 2)
#define TTM_NUM_MEM_TYPES 8
#define TTM_MAX_BO_PRIORITY 4U
enum ttm_caching { ttm_uncached, ttm_write_combined, ttm_cached };
#define TTM_NUM_CACHING_TYPES 3
struct ttm_place { unsigned fpfn; unsigned lpfn; u32 mem_type; u32 flags; };
struct ttm_placement { unsigned num_placement; const struct ttm_place *placement; unsigned num_busy_placement; const struct ttm_place *busy_placement; };
struct ttm_bus_placement { void *addr; phys_addr_t offset; bool is_iomem; enum ttm_caching caching; };
struct ttm_buffer_object;
struct ttm_device;
struct ttm_resource {
    unsigned long start;
    unsigned long num_pages;
    u32 mem_type;
    u32 placement;
    struct ttm_bus_placement bus;
    struct ttm_buffer_object *bo;
    struct list_head lru;
};
struct ttm_resource_manager;
struct ttm_resource_manager_func {
    int (*alloc)(struct ttm_resource_manager *man, struct ttm_buffer_object *bo, const struct ttm_place *place,
                 struct ttm_resource **res);
    void (*free)(struct ttm_resource_manager *man, struct ttm_resource *res);
};
struct ttm_resource_manager {
    bool use_type;
    bool use_tt;
    struct ttm_device *bdev;
    u64 size;
    const struct ttm_resource_manager_func *func;
    spinlock_t move_lock;
    struct dma_fence *move;
    struct list_head lru[TTM_MAX_BO_PRIORITY];
    u64 usage;
};
static inline bool ttm_resource_manager_used(struct ttm_resource_manager *man) { return man->use_type; }
static inline void ttm_resource_manager_set_used(struct ttm_resource_manager *man, bool used) { man->use_type = used; }
u64 ttm_resource_manager_usage(struct ttm_resource_manager *man);
int ttm_resource_manager_evict_all(struct ttm_device *bdev, struct ttm_resource_manager *man);
void ttm_resource_manager_init(struct ttm_resource_manager *man, struct ttm_device *bdev, u64 size);
int ttm_resource_alloc(struct ttm_buffer_object *bo, const struct ttm_place *place, struct ttm_resource **res);
void ttm_resource_free(struct ttm_buffer_object *bo, struct ttm_resource **res);
bool ttm_resource_compat(struct ttm_resource *res, struct ttm_placement *placement);
struct drm_printer;
void ttm_resource_manager_debug(struct ttm_resource_manager *man, struct drm_printer *p);
#define TTM_TT_FLAG_SWAPPED (1 << 0)
#define TTM_TT_FLAG_ZERO_ALLOC (1 << 1)
#define TTM_TT_FLAG_EXTERNAL (1 << 2)
#define TTM_TT_FLAG_EXTERNAL_MAPPABLE (1 << 3)
#define TTM_TT_FLAG_PRIV_POPULATED (1U << 31)
struct ttm_tt {
    struct page **pages;
    u32 page_flags;
    u32 num_pages;
    struct sg_table *sg;
    dma_addr_t *dma_address;
    struct file *swap_storage;
    enum ttm_caching caching;
};
static inline bool ttm_tt_is_populated(struct ttm_tt *tt) { return tt->page_flags & TTM_TT_FLAG_PRIV_POPULATED; }
int ttm_tt_create(struct ttm_buffer_object *bo, bool zero_alloc);
int ttm_tt_init(struct ttm_tt *ttm, struct ttm_buffer_object *bo, u32 page_flags, enum ttm_caching caching,
                unsigned long extra_pages);
int ttm_sg_tt_init(struct ttm_tt *ttm_dma, struct ttm_buffer_object *bo, u32 page_flags, enum ttm_caching caching);
void ttm_tt_fini(struct ttm_tt *ttm);
void ttm_tt_destroy(struct ttm_device *bdev, struct ttm_tt *ttm);
int ttm_tt_populate(struct ttm_device *bdev, struct ttm_tt *ttm, struct ttm_operation_ctx *ctx);
void ttm_tt_unpopulate(struct ttm_device *bdev, struct ttm_tt *ttm);
/* ttm_pool.h: one pool per device. The adapter backs a ttm_tt with one
 * pinned, physically contiguous DMA block (the r128/R100 ports' page pools
 * do the same); pages counts the pages it handed out. */
struct ttm_pool { struct device *dev; bool use_dma_alloc; bool use_dma32; unsigned long pages; };
int ttm_pool_alloc(struct ttm_pool *pool, struct ttm_tt *tt, struct ttm_operation_ctx *ctx);
void ttm_pool_free(struct ttm_pool *pool, struct ttm_tt *tt);
int ttm_pool_debugfs(struct ttm_pool *pool, struct seq_file *m);
struct ttm_device_funcs {
    struct ttm_tt *(*ttm_tt_create)(struct ttm_buffer_object *bo, u32 page_flags);
    int (*ttm_tt_populate)(struct ttm_device *bdev, struct ttm_tt *ttm, struct ttm_operation_ctx *ctx);
    void (*ttm_tt_unpopulate)(struct ttm_device *bdev, struct ttm_tt *ttm);
    void (*ttm_tt_destroy)(struct ttm_device *bdev, struct ttm_tt *ttm);
    bool (*eviction_valuable)(struct ttm_buffer_object *bo, const struct ttm_place *place);
    void (*evict_flags)(struct ttm_buffer_object *bo, struct ttm_placement *placement);
    int (*move)(struct ttm_buffer_object *bo, bool evict, struct ttm_operation_ctx *ctx, struct ttm_resource *new_mem,
                struct ttm_place *hop);
    void (*delete_mem_notify)(struct ttm_buffer_object *bo);
    void (*swap_notify)(struct ttm_buffer_object *bo);
    int (*io_mem_reserve)(struct ttm_device *bdev, struct ttm_resource *mem);
    void (*io_mem_free)(struct ttm_device *bdev, struct ttm_resource *mem);
    unsigned long (*io_mem_pfn)(struct ttm_buffer_object *bo, unsigned long page_offset);
    int (*access_memory)(struct ttm_buffer_object *bo, unsigned long offset, void *buf, int len, int write);
    void (*release_notify)(struct ttm_buffer_object *bo);
};
struct address_space { int unused; };
struct ttm_device {
    struct list_head device_list;
    struct ttm_device_funcs *funcs;
    struct ttm_resource_manager sysman;
    struct ttm_resource_manager *man_drv[TTM_NUM_MEM_TYPES];
    struct drm_vma_offset_manager *vma_manager;
    struct ttm_pool pool;
    spinlock_t lru_lock;
    struct list_head ddestroy;
    struct list_head pinned;
    struct address_space *dev_mapping;
    struct delayed_work wq;
};
static inline struct ttm_resource_manager *ttm_manager_type(struct ttm_device *bdev, int mem_type)
{ return bdev->man_drv[mem_type]; }
static inline void ttm_set_driver_manager(struct ttm_device *bdev, int type, struct ttm_resource_manager *manager)
{ bdev->man_drv[type] = manager; }
int ttm_device_init(struct ttm_device *bdev, struct ttm_device_funcs *funcs, struct device *dev,
                    struct address_space *mapping, struct drm_vma_offset_manager *vma_manager, bool use_dma_alloc,
                    bool use_dma32);
void ttm_device_fini(struct ttm_device *bdev);
int ttm_range_man_init_nocheck(struct ttm_device *bdev, unsigned type, bool use_tt, unsigned long p_size);
int ttm_range_man_fini_nocheck(struct ttm_device *bdev, unsigned type);
static inline int ttm_range_man_init(struct ttm_device *bdev, unsigned int type, bool use_tt, unsigned long p_size)
{ return ttm_range_man_init_nocheck(bdev, type, use_tt, p_size); }
static inline int ttm_range_man_fini(struct ttm_device *bdev, unsigned int type)
{ return ttm_range_man_fini_nocheck(bdev, type); }
enum ttm_bo_type { ttm_bo_type_device, ttm_bo_type_kernel, ttm_bo_type_sg };
struct ttm_lru_bulk_move;
struct ttm_buffer_object {
    struct drm_gem_object base;
    struct ttm_device *bdev;
    enum ttm_bo_type type;
    u32 page_alignment;
    void (*destroy)(struct ttm_buffer_object *);
    struct kref kref;
    struct ttm_resource *resource;
    struct ttm_tt *ttm;
    bool deleted;
    struct ttm_lru_bulk_move *bulk_move;
    unsigned priority;
    unsigned pin_count;
    struct list_head ddestroy;
    struct sg_table *sg;
};
struct ttm_bo_kmap_obj {
    void *virtual;
    struct page *page;
    enum { ttm_bo_map_iomap = 1 | 0x80, ttm_bo_map_vmap = 2, ttm_bo_map_kmap = 3, ttm_bo_map_premapped = 4 | 0x80 } bo_kmap_type;
    struct ttm_buffer_object *bo;
};
static inline void *ttm_kmap_obj_virtual(struct ttm_bo_kmap_obj *map, bool *is_iomem)
{ *is_iomem = !!(map->bo_kmap_type & 0x80); return map->virtual; }
static inline void ttm_bo_get(struct ttm_buffer_object *bo) { kref_get(&bo->kref); }
static inline struct ttm_buffer_object *ttm_bo_get_unless_zero(struct ttm_buffer_object *bo)
{ return kref_get_unless_zero(&bo->kref) ? bo : NULL; }
int ttm_bo_wait(struct ttm_buffer_object *bo, bool interruptible, bool no_wait);
static inline int ttm_bo_wait_ctx(struct ttm_buffer_object *bo, struct ttm_operation_ctx *ctx)
{ return ttm_bo_wait(bo, ctx->interruptible, ctx->no_wait_gpu); }
int ttm_bo_validate(struct ttm_buffer_object *bo, struct ttm_placement *placement, struct ttm_operation_ctx *ctx);
void ttm_bo_put(struct ttm_buffer_object *bo);
void ttm_bo_move_to_lru_tail(struct ttm_buffer_object *bo);
int ttm_bo_lock_delayed_workqueue(struct ttm_device *bdev);
void ttm_bo_unlock_delayed_workqueue(struct ttm_device *bdev, int resched);
bool ttm_bo_eviction_valuable(struct ttm_buffer_object *bo, const struct ttm_place *place);
int ttm_bo_init_reserved(struct ttm_device *bdev, struct ttm_buffer_object *bo, enum ttm_bo_type type,
                         struct ttm_placement *placement, u32 alignment, struct ttm_operation_ctx *ctx,
                         struct sg_table *sg, struct dma_resv *resv, void (*destroy)(struct ttm_buffer_object *));
int ttm_bo_init_validate(struct ttm_device *bdev, struct ttm_buffer_object *bo, enum ttm_bo_type type,
                         struct ttm_placement *placement, u32 alignment, bool interruptible, struct sg_table *sg,
                         struct dma_resv *resv, void (*destroy)(struct ttm_buffer_object *));
int ttm_bo_kmap(struct ttm_buffer_object *bo, unsigned long start_page, unsigned long num_pages, struct ttm_bo_kmap_obj *map);
void ttm_bo_kunmap(struct ttm_bo_kmap_obj *map);
void ttm_bo_pin(struct ttm_buffer_object *bo);
void ttm_bo_unpin(struct ttm_buffer_object *bo);
int ttm_bo_mem_space(struct ttm_buffer_object *bo, struct ttm_placement *placement, struct ttm_resource **mem,
                     struct ttm_operation_ctx *ctx);
void ttm_bo_unmap_virtual(struct ttm_buffer_object *bo);
int ttm_mem_io_reserve(struct ttm_device *bdev, struct ttm_resource *mem);
void ttm_mem_io_free(struct ttm_device *bdev, struct ttm_resource *mem);
int ttm_bo_move_memcpy(struct ttm_buffer_object *bo, struct ttm_operation_ctx *ctx, struct ttm_resource *new_mem);
int ttm_bo_move_accel_cleanup(struct ttm_buffer_object *bo, struct dma_fence *fence, bool evict, bool pipeline,
                              struct ttm_resource *new_mem);
void ttm_bo_move_sync_cleanup(struct ttm_buffer_object *bo, struct ttm_resource *new_mem);
int ttm_bo_pipeline_gutting(struct ttm_buffer_object *bo);
void ttm_bo_tt_destroy(struct ttm_buffer_object *bo);
/* ttm_bo_driver.h static inlines, as upstream */
static inline int ttm_bo_reserve(struct ttm_buffer_object *bo, bool interruptible, bool no_wait, struct ww_acquire_ctx *ticket)
{
    int ret;
    if (no_wait) {
        if (WARN_ON(ticket)) return -EBUSY;
        return dma_resv_trylock(bo->base.resv) ? 0 : -EBUSY;
    }
    ret = interruptible ? dma_resv_lock_interruptible(bo->base.resv, ticket) : dma_resv_lock(bo->base.resv, ticket);
    return ret == -EINTR ? -ERESTARTSYS : ret;
}
static inline void ttm_bo_move_to_lru_tail_unlocked(struct ttm_buffer_object *bo)
{ spin_lock(&bo->bdev->lru_lock); ttm_bo_move_to_lru_tail(bo); spin_unlock(&bo->bdev->lru_lock); }
static inline void ttm_bo_assign_mem(struct ttm_buffer_object *bo, struct ttm_resource *new_mem)
{ WARN_ON(bo->resource); bo->resource = new_mem; }
static inline void ttm_bo_move_null(struct ttm_buffer_object *bo, struct ttm_resource *new_mem)
{ ttm_resource_free(bo, &bo->resource); ttm_bo_assign_mem(bo, new_mem); }
static inline void ttm_bo_unreserve(struct ttm_buffer_object *bo)
{ ttm_bo_move_to_lru_tail_unlocked(bo); dma_resv_unlock(bo->base.resv); }
/* Linux VM fault paths (ttm_bo_vm.c, drm_gem_ttm_helper.c): CiukiOS maps
 * buffer objects through ../gem.c (decision D3), never through a Linux vma. */
typedef unsigned int vm_fault_t;
#define VM_FAULT_OOM 0x000001
#define VM_FAULT_SIGBUS 0x000002
#define VM_FAULT_NOPAGE 0x000100
#define VM_FAULT_RETRY 0x000400
struct vm_operations_struct {
    void (*open)(struct vm_area_struct *area);
    void (*close)(struct vm_area_struct *area);
    vm_fault_t (*fault)(struct vm_fault *vmf);
    int (*access)(struct vm_area_struct *vma, unsigned long addr, void *buf, int len, int write);
};
struct vm_area_struct {
    unsigned long vm_start, vm_end, vm_pgoff, vm_flags;
    pgprot_t vm_page_prot;
    struct file *vm_file;
    void *vm_private_data;
    const struct vm_operations_struct *vm_ops;
    struct mm_struct *vm_mm;
};
struct vm_fault { struct vm_area_struct *vma; unsigned int flags; unsigned long address; };
#define TTM_BO_VM_NUM_PREFAULT 16
vm_fault_t ttm_bo_vm_reserve(struct ttm_buffer_object *bo, struct vm_fault *vmf);
vm_fault_t ttm_bo_vm_fault_reserved(struct vm_fault *vmf, pgprot_t prot, pgoff_t num_prefault);
vm_fault_t ttm_bo_vm_fault(struct vm_fault *vmf);
void ttm_bo_vm_open(struct vm_area_struct *vma);
void ttm_bo_vm_close(struct vm_area_struct *vma);
int ttm_bo_vm_access(struct vm_area_struct *vma, unsigned long addr, void *buf, int len, int write);
struct iosys_map { union { void __iomem *vaddr_iomem; void *vaddr; }; bool is_iomem; };
int drm_gem_ttm_mmap(struct drm_gem_object *gem, struct vm_area_struct *vma);
int drm_gem_ttm_vmap(struct drm_gem_object *gem, struct iosys_map *map);
void drm_gem_ttm_vunmap(struct drm_gem_object *gem, struct iosys_map *map);
/* ttm_execbuf_util.h */
struct ttm_validate_buffer { struct list_head head; struct ttm_buffer_object *bo; unsigned int num_shared; };
int ttm_eu_reserve_buffers(struct ww_acquire_ctx *ticket, struct list_head *list, bool intr, struct list_head *dups);
void ttm_eu_backoff_reservation(struct ww_acquire_ctx *ticket, struct list_head *list);
void ttm_eu_fence_buffer_objects(struct ww_acquire_ctx *ticket, struct list_head *list, struct dma_fence *fence);
/* ttm_tt.h AGP backend: CONFIG_AGP is not set (radeon.agpmode=-1). */
#endif
