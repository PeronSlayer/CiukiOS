/* SPDX-License-Identifier: GPL-2.0-only
 * fx-gpuplat round 2: what the compiled DRM core units call in the units
 * the layer does not compile yet (docs/design/gpu-platform-complete.md,
 * sections 3, 4.2, 4.7, 4.8). Each entry is either
 *  - a refusal of a feature path a later round or a family lane provides,
 *    answering exactly what upstream answers when the feature is absent
 *    (KMS ioctls as for a driver without DRIVER_MODESET, vblank ioctls as
 *    for a device without vblank, syncobj as without DRIVER_SYNCOBJ), or
 *    -EOPNOTSUPP where upstream would proceed (PRIME: refused, doc 4.2);
 *  - or the file/device bookkeeping of such a unit for the state in which
 *    none of its objects can exist (no framebuffer, property blob, lease,
 *    PRIME buffer or syncobj is ever created while its ioctls refuse).
 * The units: drm_mode_config.c, drm_crtc.c, drm_plane.c, drm_connector.c,
 * drm_encoder.c, drm_framebuffer.c, drm_property.c, drm_color_mgmt.c,
 * drm_atomic_uapi.c, drm_dumb_buffers.c, drm_lease.c (KMS: decision D3,
 * family lanes); drm_prime.c (refused);
 * drm_syncobj.c (when a module's userspace needs it, doc 4.5);
 * drm_client.c (fbdev emulation, not compiled); drm_cache.c (SSE4.1 copy
 * detection, not used); dma-buf.c (PRIME, refused). */
#include "port.h"
#include <linux/dma-buf.h>
#include <drm/drm_device.h>
#include <drm/drm_drv.h>
#include <drm/drm_file.h>
#include <drm/drm_auth.h>
#include <drm/drm_lease.h>
#include <drm/drm_prime.h>
#include <drm/drm_client.h>
#include <drm/drm_cache.h>
#include "drm_crtc_internal.h"
#include "drm_internal.h"
#include "drm_legacy.h"

/* ---- KMS ioctls: -EOPNOTSUPP, as upstream for a driver without modeset --- */
#define KMS_REFUSED(name) \
    int name(struct drm_device *dev, void *data, struct drm_file *file_priv) \
    { (void)dev; (void)data; (void)file_priv; return -EOPNOTSUPP; }
KMS_REFUSED(drm_mode_getresources)
KMS_REFUSED(drm_mode_getplane_res)
KMS_REFUSED(drm_mode_getcrtc)
KMS_REFUSED(drm_mode_setcrtc)
KMS_REFUSED(drm_mode_getplane)
KMS_REFUSED(drm_mode_setplane)
KMS_REFUSED(drm_mode_cursor_ioctl)
KMS_REFUSED(drm_mode_cursor2_ioctl)
KMS_REFUSED(drm_mode_gamma_get_ioctl)
KMS_REFUSED(drm_mode_gamma_set_ioctl)
KMS_REFUSED(drm_mode_getencoder)
KMS_REFUSED(drm_mode_getconnector)
KMS_REFUSED(drm_connector_property_set_ioctl)
KMS_REFUSED(drm_mode_getproperty_ioctl)
KMS_REFUSED(drm_mode_getblob_ioctl)
KMS_REFUSED(drm_mode_createblob_ioctl)
KMS_REFUSED(drm_mode_destroyblob_ioctl)
KMS_REFUSED(drm_mode_getfb)
KMS_REFUSED(drm_mode_getfb2_ioctl)
KMS_REFUSED(drm_mode_addfb_ioctl)
KMS_REFUSED(drm_mode_addfb2_ioctl)
KMS_REFUSED(drm_mode_rmfb_ioctl)
KMS_REFUSED(drm_mode_page_flip_ioctl)
KMS_REFUSED(drm_mode_dirtyfb_ioctl)
KMS_REFUSED(drm_mode_create_dumb_ioctl)
KMS_REFUSED(drm_mode_mmap_dumb_ioctl)
KMS_REFUSED(drm_mode_destroy_dumb_ioctl)
KMS_REFUSED(drm_mode_obj_get_properties_ioctl)
KMS_REFUSED(drm_mode_obj_set_property_ioctl)
KMS_REFUSED(drm_mode_atomic_ioctl)
KMS_REFUSED(drm_mode_create_lease_ioctl)
KMS_REFUSED(drm_mode_list_lessees_ioctl)
KMS_REFUSED(drm_mode_get_lease_ioctl)
KMS_REFUSED(drm_mode_revoke_lease_ioctl)
/* drm_prime.c: PRIME is refused (no cross-process buffer sharing, doc 4.2). */
KMS_REFUSED(drm_prime_handle_to_fd_ioctl)
KMS_REFUSED(drm_prime_fd_to_handle_ioctl)
/* drm_syncobj.c: as upstream without DRIVER_SYNCOBJ (doc 4.5). */
KMS_REFUSED(drm_syncobj_create_ioctl)
KMS_REFUSED(drm_syncobj_destroy_ioctl)
KMS_REFUSED(drm_syncobj_handle_to_fd_ioctl)
KMS_REFUSED(drm_syncobj_fd_to_handle_ioctl)
KMS_REFUSED(drm_syncobj_transfer_ioctl)
KMS_REFUSED(drm_syncobj_wait_ioctl)
KMS_REFUSED(drm_syncobj_timeline_wait_ioctl)
KMS_REFUSED(drm_syncobj_reset_ioctl)
KMS_REFUSED(drm_syncobj_signal_ioctl)
KMS_REFUSED(drm_syncobj_timeline_signal_ioctl)
KMS_REFUSED(drm_syncobj_query_ioctl)
#undef KMS_REFUSED

/* ---- file and device bookkeeping of the excluded units -------------------- */
void drm_syncobj_open(struct drm_file *file_private) { (void)file_private; }
void drm_syncobj_release(struct drm_file *file_private) { (void)file_private; }

/* drm_prime.c: the per-file PRIME lookup trees stay empty. */
void drm_prime_init_file_private(struct drm_prime_file_private *prime_fpriv)
{
    mutex_init(&prime_fpriv->lock);
    prime_fpriv->dmabufs = RB_ROOT;
    prime_fpriv->handles = RB_ROOT;
}

void drm_prime_destroy_file_private(struct drm_prime_file_private *prime_fpriv)
{
    WARN_ON(!RB_EMPTY_ROOT(&prime_fpriv->dmabufs));
}

void drm_prime_remove_buf_handle(struct drm_prime_file_private *prime_fpriv, uint32_t handle)
{
    (void)handle;
    WARN_ON(!RB_EMPTY_ROOT(&prime_fpriv->handles));
}

/* dma-buf.c: drm_gem_object_exported_dma_buf_free only with obj->dma_buf,
 * which no object has while PRIME refuses. */
void dma_buf_put(struct dma_buf *dmabuf) { WARN_ON(dmabuf); }

/* drm_framebuffer.c, drm_property.c: no framebuffer or blob is created. */
void drm_fb_release(struct drm_file *file_priv) { WARN_ON(!list_empty(&file_priv->fbs)); }

void drm_property_destroy_user_blobs(struct drm_device *dev, struct drm_file *file_priv)
{
    (void)dev;
    WARN_ON(!list_empty(&file_priv->blobs));
}

/* drm_lease.c: no lease is created (its ioctls refuse); a master is its own
 * owner and has neither lessor nor lessees. */
struct drm_master *drm_lease_owner(struct drm_master *master)
{
    while (master->lessor != NULL) master = master->lessor;
    return master;
}

void drm_lease_destroy(struct drm_master *master)
{
    WARN_ON(!list_empty(&master->lessees));
    WARN_ON(master->lessee_id || master->lessor);
    list_del(&master->lessee_list);
}

void drm_lease_revoke(struct drm_master *master)
{
    WARN_ON(!list_empty(&master->lessees));
}

/* drm_mode_config.c / drm_connector.c: no mode objects are registered. */
int drm_modeset_register_all(struct drm_device *dev) { (void)dev; return 0; }
void drm_modeset_unregister_all(struct drm_device *dev) { (void)dev; }
void drm_mode_config_validate(struct drm_device *dev) { (void)dev; }
void drm_connector_ida_init(void) { }
void drm_connector_ida_destroy(void) { }

/* drm_client.c: no in-kernel client (fbdev emulation is not compiled). */
void drm_client_dev_restore(struct drm_device *dev) { (void)dev; }
void drm_client_dev_unregister(struct drm_device *dev) { (void)dev; }

/* drm_cache.c: the SSE4.1 copy is never selected (no SIMD in the kernel). */
void drm_memcpy_init_early(void) { }

/* ---- round 3: what drm_vblank.c and ttm_bo_util.c call in units the layer
 * does not compile yet (the KMS object core: drm_crtc.c, drm_mode_object.c,
 * drm_modeset_lock.c, drm_modes.c, drm_lease.c; and drm_cache.c). Each is
 * the upstream function's behaviour for the state in which the KMS core has
 * registered no object (no CRTC list until a module's KMS objects exist,
 * LINUXDRM_SVC_KMS), quoted from v6.1.100; the KMS round replaces them with
 * the units themselves. */
#include <drm/drm_crtc.h>
#include <drm/drm_modes.h>
#include <drm/drm_modeset_lock.h>
#include <linux/iosys-map.h>

/* drm_crtc.c:87-96, walking dev->mode_config.crtc_list; a device whose
 * module never initialised its mode config has no list and no CRTC. */
struct drm_crtc *drm_crtc_from_index(struct drm_device *dev, int idx)
{
    struct drm_crtc *crtc;
    if (!dev->mode_config.crtc_list.next) return NULL;
    drm_for_each_crtc(crtc, dev)
        if ((unsigned int)idx == crtc->index) return crtc;   /* upstream compares int with unsigned */
    return NULL;
}

/* drm_mode_object.c:173-181 (__drm_mode_object_find over the mode config's
 * object idr): no mode object is registered, so no id names one. */
struct drm_mode_object *drm_mode_object_find(struct drm_device *dev, struct drm_file *file_priv, uint32_t id,
                                             uint32_t type)
{
    (void)dev; (void)file_priv; (void)id; (void)type;
    return NULL;
}

/* drm_modeset_lock.c:392-400 and 422-426, the acquire-context-free forms
 * drm_vblank.c uses (an acquire context exists only with the KMS core). */
int drm_modeset_lock(struct drm_modeset_lock *lock, struct drm_modeset_acquire_ctx *ctx)
{
    if (ctx) BUG();
    ww_mutex_lock(&lock->mutex, NULL);
    return 0;
}

void drm_modeset_unlock(struct drm_modeset_lock *lock)
{
    list_del_init(&lock->head);
    ww_mutex_unlock(&lock->mutex);
}

/* drm_modes.c:939-945. */
void drm_mode_copy(struct drm_display_mode *dst, const struct drm_display_mode *src)
{
    struct list_head head = dst->head;
    *dst = *src;
    dst->head = head;
}

/* drm_lease.c:126-140: without a lease (the layer refuses lease creation)
 * every object is held. */
bool drm_lease_held(struct drm_file *file_priv, int id)
{
    (void)id;
    if (!file_priv) return true;
    struct drm_master *master = drm_file_get_master(file_priv);
    if (!master) return true;
    WARN_ON(master->lessor);
    drm_master_put(&master);
    return true;
}

/* drm_cache.c drm_memcpy_from_wc (v6.1.100 lines 214-246 and the
 * !has_movntdqa path of 305-330): the CiukiOS kernel has no SSE, so the
 * movntdqa copy is never selected (drm_memcpy_init_early above leaves it
 * off) and the fallback copies. One difference: upstream's bounce tail
 * copies a whole MEMCPY_BOUNCE_SIZE block even when fewer bytes remain;
 * here it copies the remaining bytes (TTM copies whole pages, so no tail
 * is ever reached by the upstream callers). */
#define LDRM_MEMCPY_BOUNCE_SIZE 128
void drm_memcpy_from_wc(struct iosys_map *dst, const struct iosys_map *src, unsigned long len)
{
    WARN_ON(in_interrupt());
    if (!dst->is_iomem && !src->is_iomem) {
        memcpy(dst->vaddr, src->vaddr, len);
    } else if (!src->is_iomem) {
        iosys_map_memcpy_to(dst, 0, src->vaddr, len);
    } else if (!dst->is_iomem) {
        memcpy_fromio(dst->vaddr, src->vaddr_iomem, len);
    } else {
        char bounce[LDRM_MEMCPY_BOUNCE_SIZE];
        void __iomem *s = src->vaddr_iomem;
        void __iomem *d = dst->vaddr_iomem;
        while (len) {
            unsigned long n = len < LDRM_MEMCPY_BOUNCE_SIZE ? len : LDRM_MEMCPY_BOUNCE_SIZE;
            memcpy_fromio(bounce, s, n);
            memcpy_toio(d, bounce, n);
            s = (char __iomem *)s + n;
            d = (char __iomem *)d + n;
            len -= n;
        }
    }
}
