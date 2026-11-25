/* SPDX-License-Identifier: GPL-2.0-only
 * fx-svga round 1: the symbols the compiled vmwgfx units reference from
 * units that later rounds port unchanged (TTM buffer objects, vmwgfx_bo.c /
 * vmwgfx_ttm_buffer.c placements, vmwgfx_execbuf.c, the DRM core event
 * queue of drm_file.c). Each refuses the way the upstream caller already
 * handles a failure, counts the call and logs it once; no stub pretends to
 * succeed. The host tests assert that the round-1 transport scenarios never
 * reach them (stats.pending_calls == 0). Replacement plan per symbol:
 * docs/design/f7-family-vmware-svga3d.md, fx-svga section, "Round plan". */
#include "port.h"
#include <drm/drm_file.h>

int ciuki_vmw_pending(const char *what)
{
    struct ciuki_vmw_port *p = ciuki_vmw_current;
    char line[96];
    if (p && !p->pending_calls++) {
        ciuki_vmw_snprintf(line, sizeof(line), "vmwgfx: %s needs a later port round, refused", what);
        ciuki_vmw_log(line);
    }
    return -ENOSYS;
}

/* vmwgfx_ttm_buffer.c: no MOB placement exists before the TTM round. The
 * only round-1 reader is vmw_cmdbuf_set_pool_size's MOB fallback, which
 * requires has_mob (false until then). */
struct ttm_placement vmw_mob_placement = { 0 };

/* vmwgfx_bo.c: kernel buffer objects need TTM (round 2). */
int vmw_bo_create_kernel(struct vmw_private *dev_priv, unsigned long size,
                         struct ttm_placement *placement, struct ttm_buffer_object **p_bo)
{
    (void)dev_priv; (void)size; (void)placement;
    *p_bo = NULL;
    return ciuki_vmw_pending("vmw_bo_create_kernel");
}

/* drivers/gpu/drm/ttm/ttm_bo_util.c, ttm_bo.c (round 2). */
int ttm_bo_kmap(struct ttm_buffer_object *bo, unsigned long start_page,
                unsigned long num_pages, struct ttm_bo_kmap_obj *map)
{
    (void)bo; (void)start_page; (void)num_pages;
    memset(map, 0, sizeof(*map));
    return ciuki_vmw_pending("ttm_bo_kmap");
}

void ttm_bo_kunmap(struct ttm_bo_kmap_obj *map)
{
    (void)map;
    (void)ciuki_vmw_pending("ttm_bo_kunmap");
}

void ttm_bo_put(struct ttm_buffer_object *bo)
{
    (void)bo;
    (void)ciuki_vmw_pending("ttm_bo_put");
}

/* vmwgfx_execbuf.c:3609-3651, copied: vmw_cmdbuf_work_func uses it to skip
 * exactly the failing command after SVGA_CB_STATUS_COMMAND_ERROR, so the
 * sizes must be upstream's. The one change: a 3D command's name comes from
 * the static vmw_cmd_entries table of the not yet compiled execbuf unit; it
 * is only printed by VMW_DEBUG_USER, so a fixed "SVGA_3D_CMD" stands in. */
bool vmw_cmd_describe(const void *buf, u32 *size, char const **cmd)
{
	u32 cmd_id = ((u32 *) buf)[0];

	if (cmd_id >= SVGA_CMD_MAX) {
		SVGA3dCmdHeader *header = (SVGA3dCmdHeader *) buf;

		*size = header->size + sizeof(SVGA3dCmdHeader);
		cmd_id = header->id;
		if (cmd_id >= SVGA_3D_CMD_MAX)
			return false;

		*cmd = "SVGA_3D_CMD";
		return true;
	}

	switch (cmd_id) {
	case SVGA_CMD_UPDATE:
		*cmd = "SVGA_CMD_UPDATE";
		*size = sizeof(u32) + sizeof(SVGAFifoCmdUpdate);
		break;
	case SVGA_CMD_DEFINE_GMRFB:
		*cmd = "SVGA_CMD_DEFINE_GMRFB";
		*size = sizeof(u32) + sizeof(SVGAFifoCmdDefineGMRFB);
		break;
	case SVGA_CMD_BLIT_GMRFB_TO_SCREEN:
		*cmd = "SVGA_CMD_BLIT_GMRFB_TO_SCREEN";
		*size = sizeof(u32) + sizeof(SVGAFifoCmdBlitGMRFBToScreen);
		break;
	case SVGA_CMD_BLIT_SCREEN_TO_GMRFB:
		*cmd = "SVGA_CMD_BLIT_SCREEN_TO_GMRFB";
		*size = sizeof(u32) + sizeof(SVGAFifoCmdBlitGMRFBToScreen);
		break;
	default:
		*cmd = "UNKNOWN";
		*size = 0;
		return false;
	}

	return true;
}

int vmw_execbuf_fence_commands(struct drm_file *file_priv, struct vmw_private *dev_priv,
                               struct vmw_fence_obj **p_fence, uint32_t *p_handle)
{
    (void)file_priv; (void)dev_priv;
    *p_fence = NULL;
    if (p_handle) *p_handle = 0;
    return ciuki_vmw_pending("vmw_execbuf_fence_commands");
}

int vmw_execbuf_copy_fence_user(struct vmw_private *dev_priv, struct vmw_fpriv *vmw_fp,
                                int ret, struct drm_vmw_fence_rep __user *user_fence_rep,
                                struct vmw_fence_obj *fence, uint32_t fence_handle,
                                int32_t out_fence_fd)
{
    (void)dev_priv; (void)vmw_fp; (void)user_fence_rep; (void)fence; (void)fence_handle; (void)out_fence_fd;
    (void)ciuki_vmw_pending("vmw_execbuf_copy_fence_user");
    return ret;
}

/* drivers/gpu/drm/drm_file.c: the event queue of a DRM file arrives with
 * the ioctl round (fence events of vmw_fence_event_ioctl). */
int drm_event_reserve_init(struct drm_device *dev, struct drm_file *file_priv,
                           struct drm_pending_event *p, struct drm_event *e)
{
    (void)dev; (void)file_priv; (void)p; (void)e;
    return ciuki_vmw_pending("drm_event_reserve_init");
}

void drm_event_cancel_free(struct drm_device *dev, struct drm_pending_event *p)
{
    (void)dev; (void)p;
    (void)ciuki_vmw_pending("drm_event_cancel_free");
}

void drm_send_event_locked(struct drm_device *dev, struct drm_pending_event *e)
{
    (void)dev; (void)e;
    (void)ciuki_vmw_pending("drm_send_event_locked");
}
