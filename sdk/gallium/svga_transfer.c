/* SPDX-License-Identifier: MIT
 * fx-svga round 3: the buffer object behind an svga READ transfer, for the
 * family's GPU present (svga.c, decision S11.2 of
 * docs/design/f7-family-vmware-svga3d.md).
 *
 * svga_texture_transfer_map_dma (svga_resource_texture.c:270-330) reads a
 * surface with SURFACE_DMA (SVGA3D_READ_HOST_VRAM) into st->hwbuf, a linear
 * winsys buffer of st->base.stride bytes per row; when it cannot allocate a
 * buffer for the whole box it reads in slices through st->swbuf, and a
 * guest-backed host without gb_dma maps the surface's own backing instead
 * (st->use_direct_map, :502-566). Only the first case leaves the whole
 * frame in one buffer object. The svga/drm winsys names a buffer's region
 * and offset with vmw_gmr_bufmgr_region_ptr (vmw_buffer.c:281-299:
 * pb_get_base_buffer, then vmw_ioctl_region_ptr: gmrId = the region's
 * buffer-object handle, vmw_screen_ioctl.c). This unit includes the driver's
 * private header for struct svga_transfer, so it compiles where the svga
 * driver's own units compile (the CiukiOS i686 profile of libsvga is
 * fx-gpuplat round 4); svga.c keeps to public headers. */
#include <errno.h>
#include "svga_transfer.h"
#include "svga_resource_texture.h"
#include "svga/drm/vmw_buffer.h"

int cg_svga_transfer_bo(struct pipe_transfer *transfer, uint32_t *handle, uint32_t *offset) {
    struct svga_transfer *st = svga_transfer(transfer);
    SVGAGuestPtr ptr;
    if (st->use_direct_map || st->swbuf || !st->hwbuf || !vmw_gmr_bufmgr_region_ptr(vmw_pb_buffer(st->hwbuf), &ptr) ||
        ptr.gmrId == SVGA_GMR_FRAMEBUFFER)
        return -EOPNOTSUPP;
    *handle = ptr.gmrId;
    *offset = ptr.offset;
    return 0;
}
