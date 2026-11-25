/* SPDX-License-Identifier: MIT
 * fx-svga round 2: the VMware SVGA3D Gallium family (CG_FAMILY_SVGA), Mesa
 * 21.3.9 "svga" pipe driver on the unmodified "svga/drm" winsys, through the
 * module's one libdrm personality (cg_drm.h, libdrm.c; fx-gpuplat round 2,
 * docs/design/gpu-platform-complete.md 7.4).
 *
 * Screen creation is what Mesa's static DRM target does for vmwgfx
 * (src/gallium/auxiliary/target-helpers/drm_helper.h:237-253,
 * pipe_vmwgfx_create_screen): svga_drm_winsys_screen_create(fd), then
 * svga_screen_create(sws). The descriptor is the personality's for the
 * display's device. Before that, the family does what the pipe loader does
 * before it picks the vmwgfx descriptor (pipe_loader_drm.c:141-158 ->
 * loader.c:102-117: the kernel driver name from drmGetVersion), and it
 * refuses kernels older than vmwgfx 2.17: below that
 * vmw_svga_winsys_host_log (vmw_msg.c:451-466, reached from
 * svga_screen_create's init_logging, svga_screen.c:853-872) falls back to
 * the VMware backdoor (in/out on port 0x5658 from user mode), which the
 * CiukiOS module must never execute. Linux 6.1.100 vmwgfx is 2.20
 * (vmwgfx_drv.h:58-60).
 *
 * Descriptor lifetime: the winsys dup()s the descriptor (vmw_screen.c:153)
 * and the personality names a device by the file identity every duplicate
 * shares, forgetting it at cg_drm_close. As upstream's pipe loader keeps
 * its descriptor until after screen->destroy (dri_screen.c:497-509,
 * pipe_loader_drm.c:240-249), the family keeps its descriptor for the
 * screen's lifetime and closes it after the screen's own destroy. The
 * personality also keeps the cm_display pointer it is given; the frontend
 * passes cm_create's argument, which may not outlive the screen, so each
 * screen owns a copy.
 *
 * Differences from the target, all glue (third_party/mesa-21.3.9/PATCHES.md):
 *   - debug_screen_wrap (environment-selected trace/rbug/noop wrappers,
 *     inline_debug_helper.h) is not applied: the provider never depends on
 *     the environment and those libraries are not in the core link (the
 *     softpipe family makes the same choice);
 *   - when svga_screen_create fails the winsys is destroyed; upstream's
 *     target leaks it (svga_screen.c:1127-1130 frees only the screen);
 *   - have_coherent is cleared before the screen is created (below).
 *
 * Presentation (round 3, decision S11.2: a GPU present through
 * CG_DRM_IOCTL_PRESENT, fx-gpuplat 4.8, with the linear-BO path from svga
 * surfaces; CPU readback only until the kernel side answers). The finished
 * colour resource is read through the driver's own transfer path
 * (texture_map with PIPE_MAP_READ, svga_texture_transfer_map_dma,
 * svga_resource_texture.c:270-330): the device writes the surface into a
 * linear guest buffer object with SURFACE_DMA (svga_transfer_dma,
 * SVGA3D_READ_HOST_VRAM). That buffer object (the transfer's hwbuf, its
 * handle and offset from the winsys' own vmw_gmr_bufmgr_region_ptr,
 * vmw_buffer.c:281-299) is then named in a CG_DRM_IOCTL_PRESENT record and
 * the kernel shows it with the device (the vmwgfx port's vmw_port_present:
 * SVGA_CMD_DEFINE_GMRFB + SVGA_CMD_BLIT_GMRFB_TO_SCREEN, the upstream
 * screen-object path), at the place the kernel owner gives the client.
 * When the kernel has no side for the request yet (-ENOTTY: upstream
 * drm_ioctl's answer to a foreign ioctl type, until the request's records
 * move into abi.h) or the host has no screen objects (-EOPNOTSUPP), and the
 * transfer did not use one buffer for the whole frame (the direct map of a
 * guest-backed host without gb_dma, or the split swbuf path), the CPU copies
 * the mapped buffer into the display plane of the cm_display, bounds checked
 * as the softpipe family's present is. A buffer-object display of
 * sdk/mesa/device.c carries no plane: there the CPU fallback answers
 * -EINVAL. Every other kernel answer is the present's result. */
#include <errno.h>
#include <stdbool.h>
#include <string.h>
#include <xf86drm.h>
#include "ciuki_gallium.h"
#include "cg_drm.h"
#include "pipe/p_context.h"
#include "pipe/p_defines.h"
#include "pipe/p_screen.h"
#include "pipe/p_state.h"
#include "util/format/u_format.h"
#include "util/simple_mtx.h"
#include "util/u_box.h"
#include "svga/svga_public.h"
#include "svga/drm/svga_drm_public.h"
#include "svga_winsys.h"
#include "svga_transfer.h"

#define VMWGFX_MIN_MINOR 17 /* first vmwgfx with DRM_VMW_MSG (vmw_screen_ioctl.c:1002-1003, vmw_msg.c:451) */

/* One record per screen of this family (at most one per personality device). */
struct svga_device {
    bool used;
    struct cm_display display;            /* the personality's display (stable copy) */
    int fd;                               /* the personality's descriptor */
    struct pipe_screen *screen;
    void (*destroy)(struct pipe_screen *); /* svga_destroy_screen */
};
static struct svga_device devices[CG_DRM_DEVICES];
static simple_mtx_t devices_lock = _SIMPLE_MTX_INITIALIZER_NP;

/* The kernel driver behind a descriptor is vmwgfx >= 2.17. */
static bool kernel_is_vmwgfx(int fd) {
    drmVersionPtr v = drmGetVersion(fd);
    bool ok = v && v->name && !strcmp(v->name, "vmwgfx") &&
              (v->version_major > 2 || (v->version_major == 2 && v->version_minor >= VMWGFX_MIN_MINOR));
    drmFreeVersion(v);
    return ok;
}

static void device_release(struct svga_device *dev) {
    simple_mtx_lock(&devices_lock);
    memset(dev, 0, sizeof(*dev));
    simple_mtx_unlock(&devices_lock);
}

/* screen->destroy of every svga screen: the driver's destroy (which
 * destroys the winsys and closes its duplicate, vmw_screen.c:190), then the
 * family's descriptor. */
static void screen_destroy(struct pipe_screen *screen) {
    struct svga_device *dev = NULL;
    simple_mtx_lock(&devices_lock);
    for (unsigned i = 0; i < CG_DRM_DEVICES && !dev; i++)
        if (devices[i].used && devices[i].screen == screen)
            dev = &devices[i];
    simple_mtx_unlock(&devices_lock);
    if (!dev)
        return; /* not a screen of this family: nothing of ours to release */
    dev->destroy(screen);
    cg_drm_close(dev->fd);
    device_release(dev);
}

static struct pipe_screen *screen_create(const struct cm_display *d) {
    if (!d || d->driver != CG_FAMILY_SVGA || !d->ioctl)
        return NULL;
    struct svga_device *dev = NULL;
    simple_mtx_lock(&devices_lock);
    for (unsigned i = 0; i < CG_DRM_DEVICES && !dev; i++)
        if (!devices[i].used)
            dev = &devices[i];
    if (dev) {
        dev->used = true;
        dev->display = *d;
        dev->fd = -1;
    }
    simple_mtx_unlock(&devices_lock);
    if (!dev)
        return NULL;
    int fd = cg_drm_open(&dev->display);
    if (fd < 0) {
        device_release(dev);
        return NULL;
    }
    struct pipe_screen *screen = NULL;
    if (kernel_is_vmwgfx(fd)) {
        struct svga_winsys_screen *sws = svga_drm_winsys_screen_create(fd);
        if (sws) {
            /* The CiukiOS vmwgfx port refuses coherent buffer objects: they
             * need write-protect dirty tracking of the client's mappings
             * (vmwgfx_page_dirty.c), which the owner's client mappings do
             * not provide yet (port pending.c vmw_bo_dirty_add, fx-gpuplat
             * D2). The winsys enables coherent memory for every vmwgfx >=
             * 2.16 (vmw_screen_ioctl.c:1142-1143) and the driver reports it
             * as PIPE_CAP_BUFFER_MAP_PERSISTENT_COHERENT (svga_screen.c:367),
             * after which st/mesa maps its vertex buffers persistently and
             * every such buffer surface is created coherent
             * (svga_resource_buffer_upload.c:193-199) and refused. The
             * family therefore runs the winsys in its pre-2.16 state, the
             * one upstream uses for kernels without coherent support. */
            sws->have_coherent = FALSE;
            screen = svga_screen_create(sws);
            if (!screen)
                sws->destroy(sws);
        }
    }
    if (!screen) {
        cg_drm_close(fd);
        device_release(dev);
        return NULL;
    }
    simple_mtx_lock(&devices_lock);
    dev->fd = fd;
    dev->screen = screen;
    dev->destroy = screen->destroy;
    simple_mtx_unlock(&devices_lock);
    screen->destroy = screen_destroy;
    return screen;
}

static bool format_presentable(enum pipe_format format, uint32_t color_bits) {
    if (color_bits == 32)
        return format == PIPE_FORMAT_B8G8R8X8_UNORM || format == PIPE_FORMAT_B8G8R8A8_UNORM;
    return color_bits == 16 && format == PIPE_FORMAT_B5G6R5_UNORM;
}

/* The record of a screen of this family, NULL for a foreign screen. */
static const struct svga_device *device_of(const struct pipe_screen *screen) {
    const struct svga_device *dev = NULL;
    simple_mtx_lock(&devices_lock);
    for (unsigned i = 0; i < CG_DRM_DEVICES && !dev; i++)
        if (devices[i].used && devices[i].screen == screen)
            dev = &devices[i];
    simple_mtx_unlock(&devices_lock);
    return dev;
}

/* The GPU present of a finished READ transfer: the linear buffer object the
 * device wrote the whole frame into (svga_transfer.c), shown by the kernel.
 * -EOPNOTSUPP when the transfer has no such buffer object; else the
 * kernel's answer. */
static int gpu_present(int fd, const struct cm_display *d, struct pipe_transfer *transfer, unsigned bpp) {
    uint32_t handle = 0, offset = 0;
    int e = cg_svga_transfer_bo(transfer, &handle, &offset);
    if (e)
        return e;
    struct cg_drm_present p = {
        .handle = handle,
        .offset = offset,
        .pitch = transfer->stride,
        .width = d->width,
        .height = d->height,
        .cpp = bpp,
    };
    return drmIoctl(fd, CG_DRM_IOCTL_PRESENT, &p) ? -errno : 0;
}

static int present(const struct cm_display *d, struct pipe_screen *screen, struct pipe_context *pipe,
                   struct pipe_resource *color) {
    if (!d || !screen || !pipe || !color || d->read_only)
        return -EINVAL;
    unsigned bpp = util_format_get_blocksize(color->format);
    if (!format_presentable(color->format, d->color_bits) || color->width0 != d->width ||
        color->height0 != d->height || !d->width || !d->height)
        return -EINVAL;
    uint64_t last = (uint64_t)d->front + (uint64_t)(d->height - 1) * d->color_pitch + (uint64_t)d->width * bpp;
    bool plane = d->framebuffer && d->color_pitch >= (uint64_t)d->width * bpp && last <= d->framebuffer_bytes;
    const struct svga_device *dev = device_of(screen);
    struct pipe_box box;
    u_box_2d(0, 0, (int)d->width, (int)d->height, &box);
    struct pipe_transfer *transfer = NULL;
    const unsigned char *map = pipe->texture_map(pipe, color, 0, PIPE_MAP_READ, &box, &transfer);
    if (!map || !transfer)
        return -EIO;
    int ret = dev ? gpu_present(dev->fd, d, transfer, bpp) : -EOPNOTSUPP;
    if (ret == -ENOTTY || ret == -EOPNOTSUPP) {
        if (!plane) {
            ret = -EINVAL;
        } else if (transfer->stride < d->width * bpp) {
            ret = -EIO;
        } else {
            /* Row 0 of a window-system colour buffer is the top row (st/mesa
             * draws winsys framebuffers inverted), as in the softpipe family. */
            for (uint32_t y = 0; y < d->height; y++)
                memcpy(d->framebuffer + d->front + (size_t)y * d->color_pitch, map + (size_t)y * transfer->stride,
                       (size_t)d->width * bpp);
            ret = 0;
        }
    }
    pipe->texture_unmap(pipe, transfer);
    return ret;
}

const struct cg_family cg_svga_family = {
    .id = CG_FAMILY_SVGA,
    .name = "svga",
    .screen_create = screen_create,
    .present = present,
};
