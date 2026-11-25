/* SPDX-License-Identifier: GPL-2.0-only
 * fx-svga round 2: the entry points of the Linux v6.1.100 vmwgfx units the
 * port does not compile (build.py VMWGFX_EXCLUDED / TTM_EXCLUDED):
 *
 *  - KMS display units (vmwgfx_kms.c, vmwgfx_ldu.c, vmwgfx_scrn.c,
 *    vmwgfx_stdu.c): decision S11.2 / fx-gpuplat D3 is open, so no mode
 *    object exists. vmw_kms_init makes upstream's display-unit choice (the
 *    predicates of vmw_kms_stdu_init_display, vmw_kms_sou_init_display and
 *    the legacy fallback, vmwgfx_kms.c:1998-2003) without creating units;
 *    everything that walks CRTCs finds none, as upstream does on a device
 *    with zero CRTCs; vmw_kms_cursor_snoop is upstream's (pure memory).
 *  - Hypervisor backdoor (vmwgfx_msg.c, decision S11.5): upstream's answers
 *    when the backdoor is unavailable (vmw_host_printf -ENODEV when
 *    !vmw_msg_enabled, vmwgfx_msg.c:501-502; vmw_msg_ioctl's channel-open
 *    failure -EINVAL, :580-583; mksstat without stats, :905-1000).
 *  - Client mmap and its dirty tracking (vmwgfx_ttm_glue.c,
 *    vmwgfx_page_dirty.c; ttm_bo_vm.c is the layer's since fx-gpuplat
 *    round 3, its fault collector unused here): the owner maps buffer-object pages
 *    into the client (vmw_port_map, fx-gpuplat D2) instead of Linux page
 *    faults, so write-protect based dirty tracking (coherent buffer
 *    objects) cannot exist: vmw_bo_dirty_add refuses, which upstream
 *    reports to the caller (coherent surfaces and validation of a coherent
 *    resource fail with -ENOMEM, vmwgfx_surface.c:1525-1531,
 *    vmwgfx_validation.c:605-612); the other dirty helpers are only reached
 *    with vbo->dirty set and are therefore unreachable.
 *  - sync_file (drivers/dma-buf/sync_file.c): no fence file descriptors
 *    (the overlay refuses them, include/ciuki_vmwgfx_overlay.h).
 *
 * Every refusal is counted and logged once (ciuki_vmw_pending). Listed in
 * third_party/linux-vmwgfx-6.1.100/PATCHES.md and the design section S10. */
#include "vmwgfx_glue.h"
#include "vmwgfx_kms.h"
#include <drm/drm_file.h>
#include <drm/drm_mode_config.h>

int ciuki_vmw_pending(const char *what)
{
    struct vmw_port *port = ciuki_vmw_port;
    if (port) {
        port->pending_calls++;
        if (port->pending_calls == 1 || port->pending_calls % 1024 == 0)
            pr_warn("vmwgfx: %s not ported, refused\n", what);
    }
    return -ENOSYS;
}

/* ---- KMS ------------------------------------------------------------------ */

/* vmw_kms_init (vmwgfx_kms.c:1974-2009): the mode configuration and the
 * display-unit choice, no display units. fx-gpuplat round 5: the layer
 * compiles the KMS object core (drm_mode_config.c and the object units), so
 * the mode configuration is initialised as upstream does (drm_mode_config_
 * init, :1985; its limits :1987-1990), which drm_dev_register's
 * drm_mode_config_validate and drm_modeset_register_all walk; it stays
 * empty (no CRTC, plane, encoder or connector), mode_config.funcs is NULL
 * (vmw_kms_funcs lives in vmwgfx_kms.c, not compiled) and the layer's
 * OBJECTS guard refuses framebuffer creation and every commit. The
 * suggested-offset and hotplug properties (:1994-1995) are not created:
 * only the display units read them. Unlike upstream, a failed
 * drm_mode_config_init is returned (upstream ignores it). */
int vmw_kms_init(struct vmw_private *dev_priv)
{
    struct drm_device *dev = &dev_priv->drm;
    int ret = drm_mode_config_init(dev);
    if (ret) return ret;
    dev->mode_config.min_width = 1;
    dev->mode_config.min_height = 1;
    dev->mode_config.max_width = dev_priv->texture_max_width;
    dev->mode_config.max_height = dev_priv->texture_max_height;
    if (dev_priv->has_mob && (dev_priv->capabilities & SVGA_CAP_GBOBJECTS))       /* vmwgfx_stdu.c:1900-1905 */
        dev_priv->active_display_unit = vmw_du_screen_target;
    else if (dev_priv->has_gmr && (dev_priv->capabilities & SVGA_CAP_SCREEN_OBJECT_2)) /* vmwgfx_scrn.c:930-936 */
        dev_priv->active_display_unit = vmw_du_screen_object;
    else                                                                           /* vmwgfx_ldu.c */
        dev_priv->active_display_unit = vmw_du_legacy;
    return 0;
}

/* vmwgfx_kms.c:2011-2025: upstream's cleanup (no legacy display unit was
 * created, so vmw_kms_ldu_close_display has nothing to close). */
int vmw_kms_close(struct vmw_private *dev_priv)
{
    drm_mode_config_cleanup(&dev_priv->drm);
    return 0;
}

/* vmwgfx_kms.c:2027-2063 with an empty CRTC list. */
int vmw_kms_cursor_bypass_ioctl(struct drm_device *dev, void *data, struct drm_file *file_priv)
{
    struct drm_vmw_cursor_bypass_arg *arg = data;
    (void)dev; (void)file_priv;
    return (arg->flags & DRM_VMW_CURSOR_BYPASS_ALL) ? 0 : -ENOENT;
}

/* vmwgfx_kms.c:2214-2240: walks display units (none). */
void vmw_kms_cursor_post_execbuf(struct vmw_private *dev_priv) { (void)dev_priv; }
/* vmwgfx_kms.c:365-381: walks CRTCs (none). */
void vmw_kms_legacy_hotspot_clear(struct vmw_private *dev_priv) { (void)dev_priv; }
/* vmwgfx_kms.c: drm_atomic_helper_shutdown of no CRTCs. */
void vmw_kms_lost_device(struct drm_device *dev) { (void)dev; }
/* Power management is the owner's (DOS switch, design S3): never called. */
int vmw_kms_suspend(struct drm_device *dev) { (void)dev; return ciuki_vmw_pending("vmw_kms_suspend"); }
int vmw_kms_resume(struct drm_device *dev) { (void)dev; return ciuki_vmw_pending("vmw_kms_resume"); }

/* Reached only with a KMS framebuffer, which drm_framebuffer_lookup never
 * returns (drm_adapter.c). */
int vmw_kms_present(struct vmw_private *dev_priv, struct drm_file *file_priv, struct vmw_framebuffer *vfb,
                    struct vmw_surface *surface, uint32_t sid, int32_t destX, int32_t destY,
                    struct drm_vmw_rect *clips, uint32_t num_clips)
{
    (void)dev_priv; (void)file_priv; (void)vfb; (void)surface; (void)sid; (void)destX; (void)destY;
    (void)clips; (void)num_clips;
    return ciuki_vmw_pending("vmw_kms_present");
}

int vmw_kms_readback(struct vmw_private *dev_priv, struct drm_file *file_priv, struct vmw_framebuffer *vfb,
                     struct drm_vmw_fence_rep __user *user_fence_rep, struct drm_vmw_rect *vclips,
                     uint32_t num_clips)
{
    (void)dev_priv; (void)file_priv; (void)vfb; (void)user_fence_rep; (void)vclips; (void)num_clips;
    return ciuki_vmw_pending("vmw_kms_readback");
}

/* DRM_VMW_UPDATE_LAYOUT (master only) programs display units. */
int vmw_kms_update_layout_ioctl(struct drm_device *dev, void *data, struct drm_file *file_priv)
{
    (void)dev; (void)data; (void)file_priv;
    return ciuki_vmw_pending("DRM_VMW_UPDATE_LAYOUT (KMS display units)");
}

/* vmw_kms_cursor_snoop (vmwgfx_kms.c:270-357), copied unchanged: the
 * legacy cursor snooper copies a cursor surface's DMA into its image. */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wsign-compare"   /* Linux builds vmwgfx_kms.c without -Wextra */
void vmw_kms_cursor_snoop(struct vmw_surface *srf,
			  struct ttm_object_file *tfile,
			  struct ttm_buffer_object *bo,
			  SVGA3dCmdHeader *header)
{
	struct ttm_bo_kmap_obj map;
	unsigned long kmap_offset;
	unsigned long kmap_num;
	SVGA3dCopyBox *box;
	unsigned box_count;
	void *virtual;
	bool dummy;
	struct vmw_dma_cmd {
		SVGA3dCmdHeader header;
		SVGA3dCmdSurfaceDMA dma;
	} *cmd;
	int i, ret;

	(void)tfile;
	cmd = container_of(header, struct vmw_dma_cmd, header);

	/* No snooper installed */
	if (!srf->snooper.image)
		return;

	if (cmd->dma.host.face != 0 || cmd->dma.host.mipmap != 0) {
		DRM_ERROR("face and mipmap for cursors should never != 0\n");
		return;
	}

	if (cmd->header.size < 64) {
		DRM_ERROR("at least one full copy box must be given\n");
		return;
	}

	box = (SVGA3dCopyBox *)&cmd[1];
	box_count = (cmd->header.size - sizeof(SVGA3dCmdSurfaceDMA)) /
			sizeof(SVGA3dCopyBox);

	if (cmd->dma.guest.ptr.offset % PAGE_SIZE ||
	    box->x != 0    || box->y != 0    || box->z != 0    ||
	    box->srcx != 0 || box->srcy != 0 || box->srcz != 0 ||
	    box->d != 1    || box_count != 1 ||
	    box->w > 64 || box->h > 64) {
		/* TODO handle none page aligned offsets */
		/* TODO handle more dst & src != 0 */
		/* TODO handle more then one copy */
		DRM_ERROR("Can't snoop dma request for cursor!\n");
		DRM_ERROR("(%u, %u, %u) (%u, %u, %u) (%ux%ux%u) %u %u\n",
			  box->srcx, box->srcy, box->srcz,
			  box->x, box->y, box->z,
			  box->w, box->h, box->d, box_count,
			  cmd->dma.guest.ptr.offset);
		return;
	}

	kmap_offset = cmd->dma.guest.ptr.offset >> PAGE_SHIFT;
	kmap_num = (64*64*4) >> PAGE_SHIFT;

	ret = ttm_bo_reserve(bo, true, false, NULL);
	if (unlikely(ret != 0)) {
		DRM_ERROR("reserve failed\n");
		return;
	}

	ret = ttm_bo_kmap(bo, kmap_offset, kmap_num, &map);
	if (unlikely(ret != 0))
		goto err_unreserve;

	virtual = ttm_kmap_obj_virtual(&map, &dummy);

	if (box->w == 64 && cmd->dma.guest.pitch == 64*4) {
		memcpy(srf->snooper.image, virtual, 64*64*4);
	} else {
		/* Image is unsigned pointer. */
		for (i = 0; i < box->h; i++)
			memcpy(srf->snooper.image + i * 64,
			       virtual + i * cmd->dma.guest.pitch,
			       box->w * 4);
	}

	srf->snooper.age++;

	ttm_bo_kunmap(&map);
err_unreserve:
	ttm_bo_unreserve(bo);
}
#pragma GCC diagnostic pop

/* ---- hypervisor backdoor (vmwgfx_msg.c) ------------------------------------- */
int vmw_host_printf(const char *fmt, ...)
{
    (void)fmt;
    return -ENODEV;                       /* !vmw_msg_enabled, vmwgfx_msg.c:501-502 */
}

int vmw_msg_ioctl(struct drm_device *dev, void *data, struct drm_file *file_priv)
{
    (void)dev; (void)data; (void)file_priv;
    (void)ciuki_vmw_pending("DRM_VMW_MSG (hypervisor backdoor)");
    return -EINVAL;                       /* vmw_open_channel failure, vmwgfx_msg.c:580-583, 611-614 */
}

int vmw_mksstat_remove_all(struct vmw_private *dev_priv)
{
    (void)dev_priv;
    return 0;                             /* nothing was ever added */
}

int vmw_mksstat_reset_ioctl(struct drm_device *dev, void *data, struct drm_file *file_priv)
{
    (void)dev; (void)data; (void)file_priv;
    return 0;                             /* vmw_mksstat_remove_all of nothing */
}

int vmw_mksstat_add_ioctl(struct drm_device *dev, void *data, struct drm_file *file_priv)
{
    (void)dev; (void)data; (void)file_priv;
    return ciuki_vmw_pending("DRM_VMW_MKSSTAT_ADD (hypervisor statistics)");
}

int vmw_mksstat_remove_ioctl(struct drm_device *dev, void *data, struct drm_file *file_priv)
{
    (void)dev; (void)data; (void)file_priv;
    return -EINVAL;                       /* no such descriptor (vmwgfx_msg.c:1160-1180) */
}

/* ---- client mmap ----------------------------------------------------------------- */
int vmw_mmap(struct file *filp, struct vm_area_struct *vma)
{
    (void)filp; (void)vma;
    return ciuki_vmw_pending("vmw_mmap (client mappings are vmw_port_map's)");
}

int vmw_bo_dirty_add(struct vmw_buffer_object *vbo)
{
    (void)vbo;
    (void)ciuki_vmw_pending("coherent buffer objects (vmw_bo_dirty_add: no write-protect tracking)");
    return -ENOMEM;
}

/* Only reached when vbo->dirty is set, which vmw_bo_dirty_add never does. */
void vmw_bo_dirty_scan(struct vmw_buffer_object *vbo) { (void)vbo; BUG(); }
void vmw_bo_dirty_transfer_to_res(struct vmw_resource *res) { (void)res; BUG(); }
void vmw_bo_dirty_clear_res(struct vmw_resource *res) { (void)res; BUG(); }
void vmw_bo_dirty_release(struct vmw_buffer_object *vbo) { (void)vbo; BUG(); }
void vmw_bo_dirty_unmap(struct vmw_buffer_object *vbo, pgoff_t start, pgoff_t end)
{
    (void)vbo; (void)start; (void)end;
    BUG();
}
