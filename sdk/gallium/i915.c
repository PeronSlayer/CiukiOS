/* SPDX-License-Identifier: MIT
 * fx-i915 round 4 (gen3, P6 client half; round 5: 945GME): the Intel 915G/915GM/945G/945GM/945GME
 * Gallium family of the CiukiOS module (CG_FAMILY_I915): Mesa 21.3.9's i915
 * pipe driver (src/gallium/drivers/i915) on its unmodified DRM winsys
 * (src/gallium/winsys/i915/drm) and libdrm 2.4.110's libdrm_intel
 * (the intel subset of third_party/libdrm-2.4.110), through the module's one libdrm
 * personality (libdrm.c, cg_drm.h; docs/design/gpu-platform-complete.md 7.3,
 * 7.4; docs/design/f7-family-intel-gen2-gen3.md 13, "Gen3 (P6)").
 *
 * Screen creation is what Mesa's static DRM target does for i915
 * (src/gallium/auxiliary/target-helpers/drm_helper.h:76-88,
 * pipe_i915_create_screen): i915_drm_winsys_create(fd), then
 * i915_screen_create(iws). Not taken from there: debug_screen_wrap (the
 * environment-selected trace/rbug/noop wrappers, drivers the module does not
 * build). Glue around the two calls, no upstream logic changed:
 *
 *  - Probes before the upstream code runs, because upstream does not fail
 *    boundedly there: the kernel driver is "i915" (drmGetVersion);
 *    I915_PARAM_CHIPSET_ID answers an admitted chip (the winsys only asserts
 *    the request, i915_drm_winsys.c:19-29, and i915_screen_create also takes
 *    G33/Q33/Q35/Pineview, i915_screen.c:661-682, which are outside the
 *    1998-2004 baseline: lead decision 3 of fx-i915 round 4);
 *    I915_PARAM_HAS_EXECBUF2 answers: without it drm_intel_bufmgr_gem_init
 *    returns NULL (libdrm 2.4.110 intel_bufmgr_gem.c:3611-3618) and the
 *    winsys dereferences it (drm_intel_bufmgr_gem_enable_reuse,
 *    i915_drm_winsys.c:76).
 *  - When i915_screen_create fails the winsys is destroyed; upstream's
 *    target leaks it (drm_helper.h:86-87).
 *
 *  - Buffer-object maps (fx-i915 round 8: as Linux). The winsys maps every
 *    object with drm_intel_gem_bo_map_gtt (i915_drm_buffer.c:185):
 *    DRM_IOCTL_I915_GEM_MMAP_GTT, mmap(2) of the returned offset on the DRM
 *    descriptor and SET_DOMAIN(GTT, GTT) (intel_bufmgr_gem.c:1477-1582).
 *    All three reach the kernel unchanged: the module's MMAP_GTT gives the
 *    object's mmap offset (gem/i915_gem_mman.c), the personality's mmap is
 *    the display's MAP request (libdrm.c cg_drm_mmap), and the module's GTT
 *    fault handler pins the object mappable with a fence register and maps
 *    the aperture frames into this process, write-combined (the layer's
 *    client mappings through the BAR window, gpu-platform-complete.md 16.5,
 *    D2 amended; f7-family-intel-gen2-gen3.md 19). A tiled object reads and
 *    writes as its linear rows: the fence detiles and swizzles, as on
 *    Linux. Rounds 4-7 served maps from a process-local shadow exchanged
 *    with GEM_PWRITE/PREAD and (round 7) the private GTT_COPY request; both
 *    are gone. One setting differs from upstream's default (lead decision,
 *    fx-i915 round 9: kept, with this reason):
 *    drm_intel_bufmgr_gem_set_vma_cache_size(0) (libdrm's own knob,
 *    intel_bufmgr_gem.c:3047-3056, 1233-1273): libdrm unmaps an object when
 *    its last user unmaps it, because a CiukiOS process has at most
 *    CIUKI_MAPPING_MAX (256) mappings and the personality's table as many
 *    (libdrm.c CG_DRM_MAPPINGS), where Linux allows vm.max_map_count
 *    (65530: include/linux/mm.h DEFAULT_MAX_MAP_COUNT, USHRT_MAX less the
 *    ELF core margin of 5) and libdrm's default (vma_max = -1, "unlimited
 *    by default", intel_bufmgr_gem.c:3738) keeps every mapping it ever
 *    made: a texture-heavy client would run out of mappings (MAP -ENOMEM)
 *    long before Linux's limit. Each map is then a kernel MAP with its
 *    pages faulted, each last unmap an UNMAP.
 *
 *  - Tiling (fx-i915 round 7, lead directive: upstream's default). The
 *    driver tiles as Mesa 21.3.9 does by default (I915_NO_TILING unset,
 *    I915_USE_BLITTER set: i915_debug.c 52-62; i915_texture_tiling,
 *    i915_resource_texture.c 163-180: X tiles for every 2D, cube and volume
 *    texture; window colour buffers X, i9x5_display_target_layout 226-253);
 *    the winsys' buffer_create_tiled reaches the kernel's SET_TILING
 *    (libdrm 2.4.110 drm_intel_bo_alloc_tiled).
 *
 *  - Present (gpu-platform-complete.md 4.8, cg_drm.h). The colour
 *    attachment is already a system-memory object in the display's format
 *    (X-tiled; round 8: the kernel's present reads it through the GTT with
 *    its fence register), so no blit
 *    is needed: the context is flushed with a fence, the
 *    fence awaited, and the object's GEM handle and pitch
 *    (resource_get_handle, WINSYS_HANDLE_TYPE_KMS, i915_resource_texture.c:
 *    768-782, i915_drm_buffer.c:154-155) go to the kernel in one
 *    CG_DRM_IOCTL_PRESENT, whose display owner copies the rows into its
 *    scanout. While the kernel has no side for the request (-ENOTTY, or
 *    -EOPNOTSUPP), the frame is read back through the driver's transfer
 *    path and copied into the display plane, as the svga family does. */
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <xf86drm.h>
#include "drm-uapi/i915_drm.h"
#include "ciuki_gallium.h"
#include "cg_drm.h"
#include "pciaccess.h"
#include "pipe/p_context.h"
#include "pipe/p_defines.h"
#include "pipe/p_screen.h"
#include "pipe/p_state.h"
#include "frontend/winsys_handle.h"
#include "util/format/u_format.h"
#include "util/simple_mtx.h"
#include "util/u_box.h"
#include "i915/i915_public.h"
#include "i915/i915_reg.h"
#include "i915/i915_winsys.h"
#include "i915/drm/i915_drm_public.h"
#include "i915/drm/i915_drm_winsys.h"

/* The driver's own table (i915_screen.c:661-682; i915_reg.h:945-954), as
 * upstream lists it (fx-i915 round 5: admission follows upstream, 945GME
 * included), less G33/Q33/Q35/Pineview, outside the 1998-2004 baseline
 * (lead decision 3 of round 4). The E7221 (0x258A), which the kernel module
 * binds (Linux INTEL_I915G_IDS), is not in this driver's table: its screen
 * would fail upstream ("unknown pci id"), so the family is refused here
 * before any object exists and the client keeps the software provider. */
static bool admitted(uint32_t id) {
    return id == PCI_CHIP_I915_G || id == PCI_CHIP_I915_GM || id == PCI_CHIP_I945_G || id == PCI_CHIP_I945_GM ||
           id == PCI_CHIP_I945_GME;
}

/* libpciaccess for libdrm_intel's aperture probe (compat/i915/pciaccess.h):
 * a system without PCI access. */
int pci_system_init(void) { return ENOSYS; }
void pci_system_cleanup(void) {}
struct pci_device *pci_device_find_by_slot(uint32_t domain, uint32_t bus, uint32_t dev, uint32_t func) {
    (void)domain;
    (void)bus;
    (void)dev;
    (void)func;
    return NULL;
}
int pci_device_probe(struct pci_device *p) {
    (void)p;
    return ENOSYS;
}

/* ---- devices ------------------------------------------------------------- */

struct device {
    bool busy;
    struct pipe_screen *screen;
    void (*destroy)(struct pipe_screen *);
    int fd;
    /* The driver's context entry points the family decorates (contexts). */
    struct pipe_context *(*context_create)(struct pipe_screen *, void *, unsigned);
    void (*context_destroy)(struct pipe_context *);
};

/* One record per screen of this family; `lock` guards the table (one
 * display owner per boot: one device in practice). */
static struct device devices[CG_DRM_DEVICES];
static simple_mtx_t lock = _SIMPLE_MTX_INITIALIZER_NP;

/* ---- screens ------------------------------------------------------------- */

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

/* ---- contexts ------------------------------------------------------------ */

/* pipe->destroy of every context of this family: the context's vertex
 * buffers are unbound through the Gallium interface first, then the
 * driver's destroy runs. i915_set_vertex_buffers keeps a reference to each
 * bound buffer in the context (util_set_vertex_buffers_count,
 * i915_state.c:973-975) and i915_destroy releases the framebuffer and the
 * constant buffers but not those (i915_context.c:137-166; unchanged in Mesa
 * 24.1.7), while st/mesa's cso_unbind_context unbinds no vertex buffer
 * (cso_unbind_context, cso_context.c:295-402): every destroyed context
 * kept its last vertex buffer, the 512 KiB glBegin/glEnd upload buffer of
 * vbo_exec_vtx_map (vbo_exec_draw.c:248, ctx->Const.glBeginEndBufferSize),
 * alive for the life of the process. softpipe
 * releases them in its destroy (sp_context.c:116-117). The unbind is the
 * one st/mesa issues when it changes vertex buffers
 * (cso_set_vertex_buffers_and_elements, cso_context.c:1166); no upstream
 * logic changes. */
static void context_destroy(struct pipe_context *pipe) {
    struct device *d = device_of_screen(pipe->screen);
    if (!d || !d->context_destroy)
        return;
    pipe->set_vertex_buffers(pipe, 0, 0, PIPE_MAX_ATTRIBS, false, NULL);
    d->context_destroy(pipe);
}

static struct pipe_context *context_create(struct pipe_screen *screen, void *priv, unsigned flags) {
    struct device *d = device_of_screen(screen);
    if (!d || !d->context_create)
        return NULL;
    struct pipe_context *pipe = d->context_create(screen, priv, flags);
    if (!pipe)
        return NULL;
    /* Every context of the driver has the same destroy (i915_destroy,
     * i915_context.c:196). */
    simple_mtx_lock(&lock);
    d->context_destroy = pipe->destroy;
    simple_mtx_unlock(&lock);
    pipe->destroy = context_destroy;
    return pipe;
}

/* screen->destroy of every screen of this family: the driver's destroy
 * (i915_destroy_screen destroys the winsys, whose buffer manager closes its
 * objects on the descriptor), then the family's descriptor and records. */
static void screen_destroy(struct pipe_screen *screen) {
    struct device *d = device_of_screen(screen);
    if (!d)
        return;
    d->destroy(screen);
    cg_drm_close(d->fd);
    device_release(d);
}

static bool getparam(int fd, int param, int *value) {
    struct drm_i915_getparam gp;
    memset(&gp, 0, sizeof(gp));
    gp.param = param;
    gp.value = value;
    return drmIoctl(fd, DRM_IOCTL_I915_GETPARAM, &gp) == 0;
}

static struct pipe_screen *screen_create(const struct cm_display *display) {
    if (!display || display->driver != CG_FAMILY_I915 || !display->ioctl)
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
    int id = 0, execbuf2 = 0;
    if (version && version->name && !strcmp(version->name, "i915") && getparam(fd, I915_PARAM_CHIPSET_ID, &id) &&
        admitted((uint32_t)id) && getparam(fd, I915_PARAM_HAS_EXECBUF2, &execbuf2)) {
        struct i915_winsys *iws = i915_drm_winsys_create(fd);
        if (iws) {
            /* Unmap when the last user unmaps (see the head of this file). */
            drm_intel_bufmgr_gem_set_vma_cache_size(i915_drm_winsys(iws)->gem_manager, 0);
            screen = i915_screen_create(iws);
            if (!screen)
                iws->destroy(iws);
        }
    }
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
    d->context_create = screen->context_create;
    simple_mtx_unlock(&lock);
    screen->destroy = screen_destroy;
    screen->context_create = context_create;
    return screen;
}

/* ---- present ------------------------------------------------------------- */

static bool format_presentable(enum pipe_format format, uint32_t color_bits) {
    if (color_bits == 32)
        return format == PIPE_FORMAT_B8G8R8X8_UNORM || format == PIPE_FORMAT_B8G8R8A8_UNORM;
    return color_bits == 16 && format == PIPE_FORMAT_B5G6R5_UNORM;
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
        color->height0 != d->height || !d->width || !d->height || d->width > 4096 || d->height > 4096)
        return -EINVAL;
    struct device *dev = device_of_screen(screen);
    if (!dev)
        return -ENODEV;
    /* Submit what the context still holds and wait for it. The driver's
     * fence_finish answers false even after a completed wait (it compares
     * the winsys' 0 with 1, i915_screen.c:607-617, i915_drm_fence.c:65-80),
     * so the wait's result is read with a second, non-blocking query: the
     * winsys drops the fence's batch object once it has waited. */
    struct pipe_fence_handle *fence = NULL;
    pipe->flush(pipe, &fence, 0);
    if (!fence)
        return -EIO;
    (void)screen->fence_finish(screen, NULL, fence, PIPE_TIMEOUT_INFINITE);
    bool done = screen->fence_finish(screen, NULL, fence, 0);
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

const struct cg_family cg_i915_family = {
    .id = CG_FAMILY_I915,
    .name = "i915",
    .screen_create = screen_create,
    .present = present,
};
