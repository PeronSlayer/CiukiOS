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

/* ---- dma-resv (include/linux/dma-resv.h) -------------------------------- */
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
void dma_resv_assert_held(struct dma_resv *obj);
#define dma_resv_assert_held(obj) ((void)(obj))
static inline int dma_resv_lock(struct dma_resv *obj, struct ww_acquire_ctx *ctx) { (void)ctx; mutex_lock(&obj->lock.base); return 0; }
static inline void dma_resv_unlock(struct dma_resv *obj) { mutex_unlock(&obj->lock.base); }

/* ---- DRM core (drm_device.h, drm_file.h, drm_gem.h, drm_vma_manager.h) --- */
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
/* drm_drv.h: the members the compiled units read; the dispatcher's own
 * driver record is fx-gpuplat's. */
struct drm_driver { const char *name, *desc, *date; int major, minor, patchlevel; u32 driver_features; };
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
};
#define DRM_SWITCH_POWER_ON 0
#define DRM_SWITCH_POWER_OFF 1
#define DRM_SWITCH_POWER_CHANGING 2
#define DRM_SWITCH_POWER_DYNAMIC_OFF 3
void drm_kms_helper_poll_enable(struct drm_device *dev);
int drm_vblank_init(struct drm_device *dev, unsigned int num_vblanks);
void drm_helper_hpd_irq_event(struct drm_device *dev);
void drm_modeset_lock_all(struct drm_device *dev);
void drm_modeset_unlock_all(struct drm_device *dev);
static inline bool drm_need_swiotlb(int dma_bits) { (void)dma_bits; return false; }
void drm_kms_helper_poll_disable(struct drm_device *dev);
struct drm_file {
    void *driver_priv;
    struct pid *pid;
    bool authenticated;
    int minor_type;
};
struct drm_vma_offset_node { u64 start; unsigned long size; };
static inline u64 drm_vma_node_offset_addr(struct drm_vma_offset_node *node) { return node->start << PAGE_SHIFT; }
struct drm_gem_object;
struct drm_gem_object_funcs {
    void (*free)(struct drm_gem_object *obj);
    int (*open)(struct drm_gem_object *obj, struct drm_file *file);
    void (*close)(struct drm_gem_object *obj, struct drm_file *file);
    struct dma_buf *(*export)(struct drm_gem_object *obj, int flags);
    int (*pin)(struct drm_gem_object *obj);
    void (*unpin)(struct drm_gem_object *obj);
    struct sg_table *(*get_sg_table)(struct drm_gem_object *obj);
    int (*mmap)(struct drm_gem_object *obj, struct vm_area_struct *vma);
    const void *vm_ops;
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
struct drm_gem_object *drm_gem_object_lookup(struct drm_file *filp, u32 handle);
void drm_gem_object_free(struct kref *kref);
static inline void drm_gem_object_get(struct drm_gem_object *obj) { kref_get(&obj->refcount); }
static inline void drm_gem_object_put(struct drm_gem_object *obj) { if (obj) kref_put(&obj->refcount, drm_gem_object_free); }
int drm_gem_handle_create(struct drm_file *file_priv, struct drm_gem_object *obj, u32 *handlep);
struct drm_ioctl_desc;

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
    struct list_head head;
};
#define DRM_MODE_FLAG_PHSYNC (1 << 0)
#define DRM_MODE_FLAG_NHSYNC (1 << 1)
#define DRM_MODE_FLAG_PVSYNC (1 << 2)
#define DRM_MODE_FLAG_NVSYNC (1 << 3)
#define DRM_MODE_FLAG_INTERLACE (1 << 4)
#define DRM_MODE_FLAG_DBLSCAN (1 << 5)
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
struct drm_crtc {
    struct drm_device *dev;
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
 * ttm_device.h, ttm_bo_api.h, ttm_bo_driver.h, ttm_execbuf_util.h) ------- */
#define TTM_PL_SYSTEM 0
#define TTM_PL_TT 1
#define TTM_PL_VRAM 2
#define TTM_PL_PRIV 3
#define TTM_PL_FLAG_CONTIGUOUS (1 << 0)
#define TTM_PL_FLAG_TOPDOWN (1 << 1)
#define TTM_PL_FLAG_TEMPORARY (1 << 2)
#define TTM_NUM_MEM_TYPES 8
enum ttm_caching { ttm_uncached, ttm_write_combined, ttm_cached };
struct ttm_place { unsigned fpfn; unsigned lpfn; u32 mem_type; u32 flags; };
struct ttm_placement { unsigned num_placement; const struct ttm_place *placement; unsigned num_busy_placement; const struct ttm_place *busy_placement; };
struct ttm_bus_placement { void *addr; phys_addr_t offset; bool is_iomem; enum ttm_caching caching; };
struct ttm_buffer_object;
struct ttm_resource {
    unsigned long start;
    unsigned long num_pages;
    u32 mem_type;
    u32 placement;
    struct ttm_bus_placement bus;
    struct ttm_buffer_object *bo;
    struct list_head lru;
};
struct ttm_tt {
    struct page **pages;
    u32 page_flags;
    u32 num_pages;
    struct sg_table *sg;
    dma_addr_t *dma_address;
    struct file *swap_storage;
    enum ttm_caching caching;
};
struct ttm_resource_manager { bool use_type, use_tt; u64 size; };
struct ttm_device_funcs;
struct ttm_device {
    struct list_head device_list;
    const struct ttm_device_funcs *funcs;
    struct ttm_resource_manager sysman;
    struct ttm_resource_manager *man_drv[TTM_NUM_MEM_TYPES];
    struct drm_vma_offset_manager *vma_manager;
    struct list_head pinned;
    struct device *dev;
};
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
    struct work_struct delayed_delete;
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
struct ttm_operation_ctx {
    bool interruptible, no_wait_gpu, gfp_retry_mayfail, allow_res_evict, force_alloc;
    struct dma_resv *resv;
    u64 bytes_moved;
};
struct ttm_validate_buffer { struct list_head head; struct ttm_buffer_object *bo; unsigned int num_shared; };
/* Upstream static inlines of ttm_bo_driver.h (ttm_bo_reserve/unreserve)
 * become the shared service's functions. */
int ttm_bo_reserve(struct ttm_buffer_object *bo, bool interruptible, bool no_wait, struct ww_acquire_ctx *ticket);
void ttm_bo_unreserve(struct ttm_buffer_object *bo);
int ttm_bo_validate(struct ttm_buffer_object *bo, struct ttm_placement *placement, struct ttm_operation_ctx *ctx);
int ttm_bo_wait(struct ttm_buffer_object *bo, bool interruptible, bool no_wait);
void ttm_bo_put(struct ttm_buffer_object *bo);
static inline struct ttm_buffer_object *ttm_bo_get_unless_zero(struct ttm_buffer_object *bo)
{ return kref_get_unless_zero(&bo->base.refcount) ? bo : NULL; }
int ttm_bo_kmap(struct ttm_buffer_object *bo, unsigned long start_page, unsigned long num_pages, struct ttm_bo_kmap_obj *map);
void ttm_bo_kunmap(struct ttm_bo_kmap_obj *map);
void ttm_bo_pin(struct ttm_buffer_object *bo);
void ttm_bo_unpin(struct ttm_buffer_object *bo);
void ttm_bo_move_to_lru_tail_unlocked(struct ttm_buffer_object *bo);
int ttm_bo_lock_delayed_workqueue(struct ttm_device *bdev);
void ttm_bo_unlock_delayed_workqueue(struct ttm_device *bdev, int resched);
int ttm_eu_reserve_buffers(struct ww_acquire_ctx *ticket, struct list_head *list, bool intr, struct list_head *dups);
void ttm_eu_backoff_reservation(struct ww_acquire_ctx *ticket, struct list_head *list);
void ttm_eu_fence_buffer_objects(struct ww_acquire_ctx *ticket, struct list_head *list, struct dma_fence *fence);
#endif
