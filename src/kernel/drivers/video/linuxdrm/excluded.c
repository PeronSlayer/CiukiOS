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
 * family lanes); drm_vblank.c (round 3, doc 4.7); drm_prime.c (refused);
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
/* drm_vblank.c: a device without vblank support (doc 4.7, round 3). */
KMS_REFUSED(drm_wait_vblank_ioctl)
KMS_REFUSED(drm_crtc_get_sequence_ioctl)
KMS_REFUSED(drm_crtc_queue_sequence_ioctl)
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

/* drm_vblank.c drm_legacy_modeset_ctl_ioctl: "If drm_vblank_init() hasn't
 * been called yet, just no-op". */
int drm_legacy_modeset_ctl_ioctl(struct drm_device *dev, void *data, struct drm_file *file_priv)
{
    (void)dev; (void)data; (void)file_priv;
    return 0;
}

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
