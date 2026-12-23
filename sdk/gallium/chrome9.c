/* SPDX-License-Identifier: MIT
 * fx-chromeh6 part 4 (owner decision D1): the VIA Chrome9 HD (VX900, PCI
 * 1106:7122) Gallium family of the CiukiOS module (CG_FAMILY_CHROME9): the
 * Chrome9 Gallium driver of the pinned upstream (third_party/via-chrome9-
 * f27a5925, mesa/src/gallium/drivers/chrome9, written for Mesa 26.2.2)
 * back-ported onto this 21.3.9 core (sdk/gallium/build.py chrome9_commands),
 * on the module's one libdrm personality (libdrm.c, cg_drm.h; design
 * gpu-platform-complete.md 7.3, 7.4). The driver is its own winsys: it calls
 * the kernel module's DRM requests on the descriptor it is given
 * (chrome9_drm.c), which the personality routes to the display's ioctl path
 * (drm_platform.h binds the driver's ioctl/mmap/munmap there).
 *
 * Screen creation is what upstream's DRM target does for the driver
 * (chrome9_public.h chrome9_screen_create(fd, config); the driver duplicates
 * the descriptor, F_DUPFD_CLOEXEC, and closes its duplicate in its destroy).
 * Glue around the call, no upstream logic changed:
 *
 *  - The kernel driver is "chrome9" (drmGetVersion; chrome9_drv.c
 *    CHROME9_DRIVER_NAME). The driver itself refuses any device other than
 *    0x7122 and any module without GEM and cached shmem objects
 *    (chrome9_screen.c), boundedly.
 *  - The family keeps its descriptor until the screen is destroyed: the
 *    personality names a display by the open file (libdrm.c device_of), and
 *    the driver's duplicate refers to the same file.
 *
 *  - Present (gpu-platform-complete.md 4.8, cg_drm.h). The CiukiOS frontend
 *    creates the window colour buffer with PIPE_BIND_DISPLAY_TARGET
 *    (frontend.c), which the driver lays out linear (chrome9_resource.c:
 *    "a scanout buffer that is not a back buffer stays linear"); its GEM
 *    handle, offset and pitch (resource_get_handle, WINSYS_HANDLE_TYPE_KMS)
 *    go to the kernel in one CG_DRM_IOCTL_PRESENT after the context is
 *    flushed with a fence and the fence awaited: the kernel owner copies the
 *    rows into the scanout as the X server's copy does
 *    (src/kernel/drivers/video/unichrome/chrome9_owner.c present_bo). While
 *    the kernel has no side for the request (-ENOTTY, or -EOPNOTSUPP), the
 *    frame is read back through the driver's transfer path and copied into
 *    the display plane, as the other families do. */
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <xf86drm.h>
#include "ciuki_gallium.h"
#include "cg_drm.h"
#include "pipe/p_context.h"
#include "pipe/p_defines.h"
#include "pipe/p_screen.h"
#include "pipe/p_state.h"
#include "frontend/winsys_handle.h"
#include "util/format/u_format.h"
#include "util/simple_mtx.h"
#include "util/u_box.h"

/* third_party/via-chrome9-f27a5925/mesa/src/gallium/drivers/chrome9/
 * chrome9_public.h:12-13 (its only entry point the family calls). */
struct pipe_screen_config;
struct pipe_screen *chrome9_screen_create(int fd, const struct pipe_screen_config *config);

/* ---- devices ------------------------------------------------------------- */

struct device {
    bool busy;
    struct pipe_screen *screen;
    void (*destroy)(struct pipe_screen *);
    int fd;
};

/* One record per screen of this family; `lock` guards the table. */
static struct device devices[CG_DRM_DEVICES];
static simple_mtx_t lock = _SIMPLE_MTX_INITIALIZER_NP;

static void device_release(struct device *d) {
    simple_mtx_lock(&lock);
    memset(d, 0, sizeof(*d));
    simple_mtx_unlock(&lock);
}

static struct device *device_of_screen(const struct pipe_screen *screen) {
    struct device *d = NULL;
    simple_mtx_lock(&lock);
    for (unsigned i = 0; i < CG_DRM_DEVICES && !d; i++)
        if (devices[i].busy && devices[i].screen == screen)
            d = &devices[i];
    simple_mtx_unlock(&lock);
    return d;
}

/* ---- screens ------------------------------------------------------------- */

/* screen->destroy: the driver's destroy (it closes its duplicate and every
 * object on it), then the family's descriptor and record. */
static void screen_destroy(struct pipe_screen *screen) {
    struct device *d = device_of_screen(screen);
    if (!d)
        return;
    d->destroy(screen);
    cg_drm_close(d->fd);
    device_release(d);
}

static struct pipe_screen *screen_create(const struct cm_display *display) {
    if (!display || display->driver != CG_FAMILY_CHROME9 || !display->ioctl)
        return NULL;
    struct device *d = NULL;
    simple_mtx_lock(&lock);
    for (unsigned i = 0; i < CG_DRM_DEVICES && !d; i++)
        if (!devices[i].busy)
            d = &devices[i];
    if (d) {
        d->busy = true;
        d->fd = -1;
    }
    simple_mtx_unlock(&lock);
    if (!d)
        return NULL;
    int fd = cg_drm_open(display);
    if (fd < 0) {
        device_release(d);
        return NULL;
    }
    struct pipe_screen *screen = NULL;
    drmVersionPtr version = drmGetVersion(fd);
    if (version && version->name && !strcmp(version->name, "chrome9"))
        screen = chrome9_screen_create(fd, NULL);
    drmFreeVersion(version);
    if (!screen) {
        cg_drm_close(fd);
        device_release(d);
        return NULL;
    }
    simple_mtx_lock(&lock);
    d->fd = fd;
    d->screen = screen;
    d->destroy = screen->destroy;
    simple_mtx_unlock(&lock);
    screen->destroy = screen_destroy;
    return screen;
}

/* ---- present ------------------------------------------------------------- */

/* The driver's displayable formats (chrome9_resource_get_handle: B8G8R8X8 and
 * B8G8R8A8 only); its 16-bit colour buffers are not shareable. */
static bool format_presentable(enum pipe_format format, uint32_t color_bits) {
    return color_bits == 32 && (format == PIPE_FORMAT_B8G8R8X8_UNORM || format == PIPE_FORMAT_B8G8R8A8_UNORM);
}

/* The frame through the driver's transfer path into the display plane. */
static int cpu_present(const struct cm_display *d, struct pipe_context *pipe, struct pipe_resource *color,
                       unsigned cpp) {
    uint64_t last = (uint64_t)d->front + (uint64_t)(d->height - 1) * d->color_pitch + (uint64_t)d->width * cpp;
    if (!d->framebuffer || d->color_pitch < (uint64_t)d->width * cpp || last > d->framebuffer_bytes)
        return -EINVAL; /* a buffer-object display of sdk/mesa/device.c carries no plane */
    struct pipe_box box;
    u_box_2d(0, 0, (int)d->width, (int)d->height, &box);
    struct pipe_transfer *transfer = NULL;
    const unsigned char *map = pipe->texture_map(pipe, color, 0, PIPE_MAP_READ, &box, &transfer);
    if (!map || !transfer)
        return -EIO;
    int e = 0;
    if (transfer->stride < d->width * cpp)
        e = -EIO;
    else
        /* Row 0 of a window-system colour buffer is the top row (st/mesa
         * draws winsys framebuffers inverted), as in the softpipe family. */
        for (uint32_t y = 0; y < d->height; y++)
            memcpy(d->framebuffer + d->front + (size_t)y * d->color_pitch, map + (size_t)y * transfer->stride,
                   (size_t)d->width * cpp);
    pipe->texture_unmap(pipe, transfer);
    return e;
}

static int present(const struct cm_display *d, struct pipe_screen *screen, struct pipe_context *pipe,
                   struct pipe_resource *color) {
    if (!d || !screen || !pipe || !color || d->read_only)
        return -EINVAL;
    unsigned cpp = util_format_get_blocksize(color->format);
    if (!format_presentable(color->format, d->color_bits) || color->width0 != d->width ||
        color->height0 != d->height || !d->width || !d->height || d->width > 2048 || d->height > 2048)
        return -EINVAL;
    struct device *dev = device_of_screen(screen);
    if (!dev)
        return -ENODEV;
    /* Submit what the context holds and wait for it (the driver's fences:
     * chrome9_screen.c chrome9_fence_finish on DRM_IOCTL_CHROME9_FENCE). */
    struct pipe_fence_handle *fence = NULL;
    pipe->flush(pipe, &fence, 0);
    if (!fence)
        return -EIO;
    bool done = screen->fence_finish(screen, NULL, fence, PIPE_TIMEOUT_INFINITE);
    screen->fence_reference(screen, &fence, NULL);
    if (!done)
        return -ETIMEDOUT;
    struct winsys_handle handle;
    memset(&handle, 0, sizeof(handle));
    handle.type = WINSYS_HANDLE_TYPE_KMS;
    if (!screen->resource_get_handle(screen, pipe, color, &handle, 0) || !handle.handle ||
        handle.stride < d->width * cpp)
        return -EIO;
    struct cg_drm_present request;
    memset(&request, 0, sizeof(request));
    request.handle = handle.handle;
    request.offset = handle.offset;
    request.pitch = handle.stride;
    request.width = d->width;
    request.height = d->height;
    request.cpp = cpp;
    int e = drmIoctl(dev->fd, CG_DRM_IOCTL_PRESENT, &request) ? -errno : 0;
    if (e == -ENOTTY || e == -EOPNOTSUPP)
        e = cpu_present(d, pipe, color, cpp);
    return e;
}

const struct cg_family cg_chrome9_family = {
    .id = CG_FAMILY_CHROME9,
    .name = "chrome9",
    .screen_create = screen_create,
    .present = present,
    .proxy_depth_level0 = 1,
};
