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
 * The units: drm_prime.c (refused); drm_syncobj.c (when a module's
 * userspace needs it, doc 4.5); drm_cache.c (SSE4.1 copy detection, not
 * used); dma-buf.c (PRIME, refused); drm_sysfs.c (registration: the
 * connectors' sysfs nodes and uevents become records and the owner's
 * hotplug hook, round 4). Round 4 compiles the KMS object core (doc 13.2):
 * its refusals and empty-registry stand-ins left this file. */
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

/* ---- ioctls of excluded units: -EOPNOTSUPP ------------------------------- *
 * Round 4: the KMS ioctls are upstream's own (the KMS object core is
 * compiled, doc 13.2); what remains refused is PRIME and syncobj. */
#define KMS_REFUSED(name) \
    int name(struct drm_device *dev, void *data, struct drm_file *file_priv) \
    { (void)dev; (void)data; (void)file_priv; return -EOPNOTSUPP; }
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

/* drm_cache.c: the SSE4.1 copy is never selected (no SIMD in the kernel). */
void drm_memcpy_init_early(void) { }

/* ---- round 3: ttm_bo_util.c's drm_cache.c copy ------------------------------
 * (Round 4: the KMS lookups drm_vblank.c made here, drm_crtc_from_index,
 * drm_mode_object_find, drm_modeset_lock/unlock, drm_mode_copy and
 * drm_lease_held, are the compiled upstream units now.) */
#include <linux/iosys-map.h>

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

/* ---- round 4: what the KMS object core calls in units not compiled -------- */
#include <drm/drm_connector.h>
#include <drm/drm_device.h>
#include <drm/drm_panel.h>
#include <drm/drm_utils.h>

/* drm_sysfs.c (registration, doc section 3): a connector has no sysfs node
 * (drm_sysfs_connector_add answers 0 with connector->kdev NULL, as upstream
 * does for an already-added one); uevents become the owner's hotplug hook
 * (linuxdrm_platform.hotplug) and a record. */
int drm_sysfs_connector_add(struct drm_connector *connector) { (void)connector; return 0; }
void drm_sysfs_connector_remove(struct drm_connector *connector) { (void)connector; }
void drm_sysfs_lease_event(struct drm_device *dev) { (void)dev; }
void drm_sysfs_hotplug_event(struct drm_device *dev) { ldrm_kms_hotplug(dev, 0); }
void drm_sysfs_connector_hotplug_event(struct drm_connector *connector)
{ ldrm_kms_hotplug(connector->dev, connector->base.id); }
void drm_sysfs_connector_status_event(struct drm_connector *connector, struct drm_property *property)
{ (void)property; ldrm_kms_hotplug(connector->dev, connector->base.id); }

/* drm_panel_orientation_quirks.c: the DMI quirk table of tablets and
 * 2-in-1 panels (2014 and later, outside the hardware baseline) is not
 * compiled; upstream's answer when no entry matches (503-506). */
int drm_get_panel_orientation_quirk(int width, int height)
{ (void)width; (void)height; return DRM_MODE_PANEL_ORIENTATION_UNKNOWN; }

/* dma-buf.c: CPU access to an imported buffer (drm_gem_framebuffer_helper.c
 * calls it only for objects with import_attach, which PRIME's refusal never
 * creates). */
int dma_buf_begin_cpu_access(struct dma_buf *dmabuf, enum dma_data_direction dir)
{ (void)dir; WARN_ON(dmabuf); return -EOPNOTSUPP; }
int dma_buf_end_cpu_access(struct dma_buf *dmabuf, enum dma_data_direction dir)
{ (void)dir; WARN_ON(dmabuf); return -EOPNOTSUPP; }
