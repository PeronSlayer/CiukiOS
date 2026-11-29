/* SPDX-License-Identifier: MIT
 * fx-r300 rounds 2-3: the Gallium r300 family of the CiukiOS module (ATI
 * Radeon R300/R350/RV350/RV380 and R420/R423/RV410; contract
 * docs/design/f7-family-radeon-r300.md, gpu-platform-complete.md 7.3).
 *
 * The screen is created exactly as Mesa 21.3.9's DRM target helper does it
 * (src/gallium/auxiliary/target-helpers/drm_helper.h:185-191,
 * pipe_r300_create_screen): the upstream radeon winsys constructor with the
 * upstream r300 screen constructor, radeon_drm_winsys_create(fd, config,
 * r300_screen_create). Not taken from there: debug_screen_wrap (the
 * GALLIUM_TRACE/RBUG/DDEBUG/NOOP wrappers, drivers the module does not
 * build) and the driconf option cache (config->options; r300 reads none).
 *
 * CiukiOS glue around that call (no upstream logic changed):
 *  - the device descriptor comes from the module's libdrm personality
 *    (fx-gpuplat round 2: libdrm.c, cg_drm.h; round 3 of this lane replaced
 *    the lane's thin drm_thin.c with it) and stays open while the screen
 *    lives: screen->destroy is wrapped to close it after the upstream
 *    destroy (the winsys keeps and closes its own duplicate). cg_drm_open
 *    owns a copy of cm_display, including for the frontend's stack argument;
 *  - buffer objects are mapped through the personality: the radeon winsys
 *    units are compiled with drm_platform.h forced in (sdk/gallium/build.py
 *    LIBRARY_FORCED_INCLUDE), so radeon_bo_do_map's os_mmap of the DRM
 *    descriptor (radeon_drm_bo.c:473) is a CG_DRM_IOCTL_MAP request;
 *  - two probes refuse a device before the upstream code runs, because
 *    upstream does not fail boundedly there:
 *      DRM_IOCTL_VERSION must answer: the winsys dereferences drmGetVersion's
 *        result unchecked (radeon_drm_winsys.c:155-157);
 *      RADEON_INFO_DEVICE_ID must be an R300/R4xx entry of Mesa's own
 *        r300_pci_ids.h: the winsys also accepts R600 and SI IDs
 *        (radeon_drm_winsys.c:179-197) and r300_parse_chipset abort()s on any
 *        ID outside the r300 table (r300_chipset.c:77-79); IGP (RS4xx/RS6xx)
 *        and R5xx IDs are outside this lane (design section 2);
 *    D-G3: ACCEL_WORKING2 is the DDX's check, as upstream Mesa does it.
 *  - present (round 4; gpu-platform-complete.md 4.8, cg_drm.h): the
 *    colour attachment is blitted by the GPU (pipe->blit: r300_blit ->
 *    util_blitter_blit, a textured point sprite drawn by
 *    r300_blitter_draw_rectangle, r300_blit.c:807-871, r300_render.c:
 *    1143-1238) into one linear buffer object per screen, in the display's
 *    format (XRGB8888 or RGB565); the context is flushed before PRESENT.
 *    Round 11 delegates the source writer wait to kernel PRESENT's
 *    reservation/reset path; the object's GEM handle and pitch
 *    (screen->resource_get_handle, WINSYS_HANDLE_TYPE_KMS,
 *    r300_texture.c:1024-1041, radeon_drm_bo.c:1330-1365) go to the kernel
 *    in one CG_DRM_IOCTL_PRESENT, whose display owner copies the rows into
 *    its scanout. The object is linear because it is created with
 *    PIPE_BIND_SCANOUT | PIPE_BIND_LINEAR (r300_texture.c:1137-1141) and
 *    sits in GTT because its usage is PIPE_USAGE_STAGING
 *    (r300_texture.c:1069-1072, r300_texture_desc.c:486-489): the owner's
 *    CPU reads snooped system pages, never the VRAM aperture. One present
 *    at a time (present_lock), so the shared object is never written by one
 *    context while another presents it. A frame is reported shown only when
 *    the kernel answered 0.
 *  - present, round 7 (owner decision 2026-11-25: PRESENT by the GPU blit as
 *    Mesa r300 does it; design f7-family-radeon-r300.md section 15): when
 *    the kernel's OPEN layout names the owner's scanout object
 *    (ciuki_drm_info.front = its GEM flink name, color_pitch = its pitch;
 *    given only for a client of the whole mode), the frame is blitted by the
 *    GPU straight into it, as Mesa's DRI2 path draws into the X server's
 *    real front buffer: the buffer is imported by name as st/dri imports
 *    DRI2 buffers (frontends/dri/dri2.c 529-578 dri2_allocate_textures:
 *    WINSYS_HANDLE_TYPE_SHARED, whandle.stride = the buffer's pitch,
 *    resource_from_handle; 939-960 dri2_create_image_from_name and 882-883:
 *    PIPE_HANDLE_USAGE_FRAMEBUFFER_WRITE) -> r300_texture_from_handle
 *    (r300_texture.c 1152-1193) -> radeon_winsys_bo_from_handle's
 *    DRM_IOCTL_GEM_OPEN (radeon_drm_bo.c 1231-1242), once per screen; the
 *    frame goes in with pipe->blit as dri2_flush_frontbuffer resolves into
 *    the real front (dri2.c 691-719: dri_pipe_blit, dri_drawable.c 344-380,
 *    then flush_resource, a no-op on r300: r300_blit.c 873-876), then the
 *    context is flushed with a fence and that legacy fence is awaited. No
 *    CG_DRM_IOCTL_PRESENT is sent: the stream that writes the scanout object
 *    is the legacy present. Round 11 pipelines the kernel submission and
 *    excludes CPU borrowing while the scanout reservation is busy. The
 *    client's direct-scanout wait remains until the actual DDX provider
 *    can supply the required previous-front throttle and CopyArea.
 *    The CPU path above stays the fallback, taken when the layout offers no
 *    scanout object (front or color_pitch 0), the attachment is not the
 *    whole offered size, or the import is refused (unknown name, a GEM_OPEN
 *    the kernel refuses, a layout r300 cannot take); a refused import is not
 *    retried for the same name. */
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <xf86drm.h>
#include "radeon_drm.h"
#include "ciuki_gallium.h"
#include "cg_drm.h"
#include "pipe/p_context.h"
#include "pipe/p_screen.h"
#include "pipe/p_state.h"
#include "frontend/winsys_handle.h"
#include "util/u_box.h"
#include "util/u_inlines.h"
#include "radeon/radeon_winsys.h"
#include "radeon/drm/radeon_drm_public.h"
#include "r300/r300_public.h"
#include "util/simple_mtx.h"

/* Mesa families of include/pci_ids/r300_pci_ids.h this lane admits: the
 * discrete R3xx/R4xx parts. Linux v6.1.100 groups the same IDs as
 * CHIP_R300/R350/RV350/RV380 and CHIP_R420/R423/RV410 (Mesa's RV370 IDs are
 * Linux RV380 ones, its R430/R480/R481 Linux R420/R423 ones; the host test
 * checks the two tables against each other). */
static const char *const admitted_families[] = {"R300", "R350",  "RV350", "RV370", "RV380", "R420",
                                                "R423", "R430",  "R480",  "R481",  "RV410"};

static const struct {
    uint32_t id;
    const char *family;
} chips[] = {
#define CHIPSET(pci_id, name, family) {pci_id, #family},
#include "pci_ids/r300_pci_ids.h"
#undef CHIPSET
};

static bool admitted(uint32_t id) {
    for (unsigned i = 0; i < sizeof(chips) / sizeof(chips[0]); i++) {
        if (chips[i].id != id)
            continue;
        for (unsigned f = 0; f < sizeof(admitted_families) / sizeof(admitted_families[0]); f++)
            if (!strcmp(chips[i].family, admitted_families[f]))
                return true;
        return false;
    }
    return false;
}

static bool info(int fd, uint32_t request, uint32_t *value) {
    struct drm_radeon_info q;
    memset(&q, 0, sizeof(q));
    q.request = request;
    q.value = (uint64_t)(uintptr_t)value;
    return drmCommandWriteRead(fd, DRM_RADEON_INFO, &q, sizeof(q)) == 0;
}

/* Open screens and their device descriptors (one per display device).
 * cg_drm_open owns the display copy. A slot is reserved (busy)
 * from the start of screen_create until its screen is destroyed. */
#define SCREENS 16
static simple_mtx_t lock = _SIMPLE_MTX_INITIALIZER_NP;
static struct {
    bool busy;
    struct pipe_screen *screen;
    void (*destroy)(struct pipe_screen *);
    int fd;
    /* The linear GTT colour object present() blits into (NULL until the
     * first present; recreated when the drawable's size or format
     * changes). Released before the upstream destroy. */
    struct pipe_resource *target;
    /* Round 7: the owner's scanout object imported by its GEM flink name
     * (NULL until the first GPU present), the name, pitch, format and size
     * it was imported with, and a name whose import was refused (the CPU
     * fallback then serves that layout without a GEM_OPEN per frame).
     * Released before the upstream destroy, as target. */
    struct pipe_resource *scanout;
    uint32_t scanout_name, scanout_pitch, refused_name;
    enum pipe_format scanout_format;
    /* fx-r300 c24 (design f7-family-radeon-r300.md 21.42): the layout asked
     * again after the kernel's ESTALE (cm_display.buffers, DRI2GetBuffers
     * after DRI2InvalidateBuffers), replacing the display's front, back,
     * pitch and size while the display still names the layout it was asked
     * for (base_front, base_back). */
    bool requeried;
    uint32_t base_front, base_back, rq_front, rq_back, rq_pitch, rq_width, rq_height;
} screens[SCREENS];

/* One present at a time, for every screen: blit, fence wait and the
 * kernel's answer form one operation on the shared target object. */
static simple_mtx_t present_lock = _SIMPLE_MTX_INITIALIZER_NP;

static void slot_release(unsigned slot) {
    simple_mtx_lock(&lock);
    memset(&screens[slot], 0, sizeof(screens[slot]));
    simple_mtx_unlock(&lock);
}

static void screen_destroy(struct pipe_screen *screen) {
    unsigned slot = SCREENS;
    simple_mtx_lock(&lock);
    for (unsigned i = 0; i < SCREENS; i++)
        if (screens[i].busy && screens[i].screen == screen)
            slot = i;
    simple_mtx_unlock(&lock);
    if (slot == SCREENS)
        return;
    /* The present target belongs to this screen: release it first (its
     * GEM handle is closed by the winsys, which still exists). The upstream
     * destroy still issues ioctls on the winsys' duplicate, which names this
     * descriptor's display: close the device, then free the slot. */
    simple_mtx_lock(&present_lock);
    pipe_resource_reference(&screens[slot].target, NULL);
    pipe_resource_reference(&screens[slot].scanout, NULL);
    simple_mtx_unlock(&present_lock);
    screens[slot].destroy(screen);
    cg_drm_close(screens[slot].fd);
    slot_release(slot);
}

static struct pipe_screen *screen_create(const struct cm_display *d) {
    if (!d || !d->ioctl)
        return NULL;
    simple_mtx_lock(&lock);
    unsigned slot = 0;
    while (slot < SCREENS && screens[slot].busy)
        slot++;
    if (slot < SCREENS) {
        screens[slot].busy = true;
        screens[slot].fd = -1;
    }
    simple_mtx_unlock(&lock);
    if (slot == SCREENS)
        return NULL;
    int fd = cg_drm_open(d);
    if (fd < 0) {
        slot_release(slot);
        return NULL;
    }
    struct pipe_screen *screen = NULL;
    drmVersionPtr version = drmGetVersion(fd);
    uint32_t id = 0;
    if (version && info(fd, RADEON_INFO_DEVICE_ID, &id) && admitted(id)) {
        struct pipe_screen_config config;
        memset(&config, 0, sizeof(config));
        struct radeon_winsys *rw = radeon_drm_winsys_create(fd, &config, r300_screen_create);
        if (rw)
            screen = rw->screen;
    }
    drmFreeVersion(version);
    if (!screen) {
        cg_drm_close(fd);
        slot_release(slot);
        return NULL;
    }
    simple_mtx_lock(&lock);
    screens[slot].screen = screen;
    screens[slot].destroy = screen->destroy;
    screens[slot].fd = fd;
    screen->destroy = screen_destroy;
    simple_mtx_unlock(&lock);
    return screen;
}

/* Legacy direct-scanout path only. The CPU fallback uses kernel PRESENT's
 * reservation synchronization. A direct present waits for its blit without
 * a deadline of its own
 * (round 5, review finding 5). Mesa's radeon winsys emulates a finite
 * timeout by polling GEM_BUSY (src/gallium/winsys/radeon/drm/radeon_drm_bo.c
 * radeon_bo_wait, 155-160), so a private 2 s deadline gave up before the
 * kernel's lockup detection (radeon.lockup_timeout) could run and left
 * acceleration admitted. PIPE_TIMEOUT_INFINITE takes radeon_bo_wait's other
 * branch, radeon_bo_wait_idle: GEM_WAIT_IDLE, repeated while the kernel
 * answers -EBUSY, whose lockup path is the kernel's D7 policy (upstream
 * radeon_gpu_reset, bounded retries, then quarantine with the VESA
 * fallback; a quarantined module answers -ENODEV, which ends the loop and
 * refuses the PRESENT below). */
#define PRESENT_TIMEOUT_NS PIPE_TIMEOUT_INFINITE

/* The display formats a frame is shown in (ciuki_gallium.h: color_bits 32
 * is XRGB8888 = B,G,R,X bytes, 16 is RGB565); 0 for anything else. */
static enum pipe_format present_format(const struct cm_display *d, unsigned *cpp) {
    if (d->color_bits == 32) {
        *cpp = 4;
        return PIPE_FORMAT_B8G8R8X8_UNORM;
    }
    if (d->color_bits == 16) {
        *cpp = 2;
        return PIPE_FORMAT_B5G6R5_UNORM;
    }
    *cpp = 0;
    return PIPE_FORMAT_NONE;
}

/* The slot's target for a width x height frame in `format`: the existing
 * one when it matches, else a new linear GTT object (the old one is
 * released; a context that still references it in an unflushed stream
 * keeps its buffer alive through the winsys' relocation references). */
static struct pipe_resource *present_target(unsigned slot, struct pipe_screen *screen, enum pipe_format format,
                                            unsigned width, unsigned height) {
    struct pipe_resource *t = screens[slot].target;
    if (t && t->format == format && t->width0 == width && t->height0 == height)
        return t;
    pipe_resource_reference(&screens[slot].target, NULL);
    struct pipe_resource templat;
    memset(&templat, 0, sizeof(templat));
    templat.target = PIPE_TEXTURE_2D;
    templat.format = format;
    templat.width0 = width;
    templat.height0 = (uint16_t)height;
    templat.depth0 = 1;
    templat.array_size = 1;
    templat.usage = PIPE_USAGE_STAGING;
    templat.bind = PIPE_BIND_RENDER_TARGET | PIPE_BIND_SCANOUT | PIPE_BIND_LINEAR;
    screens[slot].target = screen->resource_create(screen, &templat);
    return screens[slot].target;
}

/* Round 7: the slot's import of the owner's scanout object for a frame of
 * the whole offered size in `format`, or NULL for the CPU fallback (no
 * object offered, another size, a pitch that cannot hold a row, or a
 * refused import). The import is the DRI2 one (header): one GEM_OPEN of the
 * name per screen (the winsys also keys its buffers by name,
 * radeon_drm_bo.c 1204-1222), linear as the kernel reports it
 * (GEM_GET_TILING through buffer_get_metadata, r300_texture.c 1174), in
 * whatever domain the kernel placed it (GEM_OP GET_INITIAL_DOMAIN,
 * radeon_drm_bo.c 177-200, 1312). */
/* c21: `name` is the layout's front (the legacy scanout object) or its back
 * (the KMS provider's DRI2 back buffer); a layout offers one of them. */
static struct pipe_resource *scanout_target(unsigned slot, struct pipe_screen *screen, const struct cm_display *d,
                                            uint32_t name, enum pipe_format format, unsigned cpp, unsigned width,
                                            unsigned height) {
    if (!name || !d->color_pitch || width != d->width || height != d->height ||
        d->color_pitch < (uint64_t)width * cpp || d->color_pitch % cpp || name == screens[slot].refused_name)
        return NULL;
    struct pipe_resource *t = screens[slot].scanout;
    if (t && screens[slot].scanout_name == name && screens[slot].scanout_pitch == d->color_pitch &&
        screens[slot].scanout_format == format && t->width0 == width && t->height0 == height)
        return t;
    pipe_resource_reference(&screens[slot].scanout, NULL);
    if (!screen->is_format_supported(screen, format, PIPE_TEXTURE_2D, 0, 0,
                                     PIPE_BIND_RENDER_TARGET | PIPE_BIND_SCANOUT | PIPE_BIND_SHARED)) {
        screens[slot].refused_name = name;
        return NULL;
    }
    struct pipe_resource templat;
    memset(&templat, 0, sizeof(templat));
    templat.target = PIPE_TEXTURE_2D;
    templat.format = format;
    templat.width0 = width;
    templat.height0 = (uint16_t)height;
    templat.depth0 = 1;
    templat.array_size = 1;
    templat.usage = PIPE_USAGE_DEFAULT;
    templat.bind = PIPE_BIND_RENDER_TARGET | PIPE_BIND_SCANOUT | PIPE_BIND_SHARED;
    struct winsys_handle handle;
    memset(&handle, 0, sizeof(handle));
    handle.type = WINSYS_HANDLE_TYPE_SHARED;
    handle.handle = name;
    handle.stride = d->color_pitch;
    handle.offset = 0;
    handle.format = format;
    screens[slot].scanout = screen->resource_from_handle(screen, &templat, &handle, PIPE_HANDLE_USAGE_FRAMEBUFFER_WRITE);
    if (!screens[slot].scanout) {
        screens[slot].refused_name = name;
        return NULL;
    }
    screens[slot].scanout_name = name;
    screens[slot].scanout_pitch = d->color_pitch;
    screens[slot].scanout_format = format;
    return screens[slot].scanout;
}

/* fx-r300 c24: the kernel's ESTALE (CiukiOS abi.h, Linux's number), as
 * drmIoctl passes the kernel's code through errno unchanged; the PE C
 * library's errno.h has no such name. */
#define CG_KERNEL_ESTALE 116
static int present(const struct cm_display *d, struct pipe_screen *screen, struct pipe_context *pipe,
                   struct pipe_resource *color) {
    if (!d || !screen || !pipe || !color || d->read_only)
        return -EINVAL;
    unsigned cpp = 0;
    enum pipe_format format = present_format(d, &cpp);
    unsigned width = color->width0, height = color->height0;
    /* The kernel's bounds (CG_DRM_IOCTL_PRESENT: 1..4096 pixels per side). */
    if (format == PIPE_FORMAT_NONE || !width || !height || width > 4096 || height > 4096)
        return -EINVAL;
    if (!screen->is_format_supported(screen, format, PIPE_TEXTURE_2D, 0, 0, PIPE_BIND_RENDER_TARGET))
        return -EINVAL;
    unsigned slot = SCREENS;
    simple_mtx_lock(&lock);
    for (unsigned i = 0; i < SCREENS; i++)
        if (screens[i].busy && screens[i].screen == screen)
            slot = i;
    simple_mtx_unlock(&lock);
    if (slot == SCREENS)
        return -ENODEV;
    int result;
    simple_mtx_lock(&present_lock);
    /* fx-r300 c24: the re-queried layout, while the display names the one
     * it replaced. */
    struct cm_display current = *d;
    if (screens[slot].requeried && screens[slot].base_back == d->back && screens[slot].base_front == d->front) {
        current.front = screens[slot].rq_front;
        current.back = screens[slot].rq_back;
        current.color_pitch = screens[slot].rq_pitch;
        current.width = screens[slot].rq_width;
        current.height = screens[slot].rq_height;
    }
    const struct cm_display *const shown = d;
    d = &current;
    bool asked = false;
again:
    /* fx-r300 c21 (design 21.34): the KMS provider names its X server's
     * DRI2 back buffer (d->back). As Mesa's DRI2 path renders into the
     * server's BackLeft buffer and asks the server to copy it to the front
     * (dri2.c dri2_allocate_textures 529-578, then DRI2CopyRegion /
     * DRI2SwapBuffers), the frame is blitted into the imported back, the
     * context flushed without a wait (the module orders the server's copy
     * after this submission), and PRESENT names the back's handle: the
     * kernel's display owner runs the server's GPU copy into the front. */
    if (d->back) {
        struct pipe_resource *back = scanout_target(slot, screen, d, d->back, format, cpp, width, height);
        if (!back) {
            result = -EIO;
            goto out;
        }
        struct pipe_blit_info copy;
        memset(&copy, 0, sizeof(copy));
        copy.dst.resource = back;
        copy.dst.format = format;
        u_box_2d(0, 0, (int)width, (int)height, &copy.dst.box);
        copy.src.resource = color;
        copy.src.format = color->format;
        u_box_2d(0, 0, (int)width, (int)height, &copy.src.box);
        copy.mask = PIPE_MASK_RGBA;
        copy.filter = PIPE_TEX_FILTER_NEAREST;
        pipe->blit(pipe, &copy);
        pipe->flush_resource(pipe, back);
        struct pipe_fence_handle *fence = NULL;
        pipe->flush(pipe, &fence, 0);
        if (!fence) {
            result = -EIO;
            goto out;
        }
        screen->fence_reference(screen, &fence, NULL);
        struct winsys_handle shared;
        memset(&shared, 0, sizeof(shared));
        shared.type = WINSYS_HANDLE_TYPE_KMS;
        if (!screen->resource_get_handle(screen, pipe, back, &shared, 0) || !shared.handle ||
            shared.stride != d->color_pitch) {
            result = -EIO;
            goto out;
        }
        struct cg_drm_present swap;
        memset(&swap, 0, sizeof(swap));
        swap.handle = shared.handle;
        swap.pitch = shared.stride;
        swap.width = width;
        swap.height = height;
        swap.cpp = cpp;
        result = drmIoctl(screens[slot].fd, CG_DRM_IOCTL_PRESENT, &swap) ? -errno : 0;
        /* fx-r300 c24 (design 21.42): the server invalidated this back (it
         * set another mode or size on the same screen): ESTALE is the
         * DRI2InvalidateBuffers event. Ask the buffers again at the
         * drawable's size (DRI2GetBuffers), drop the stale import and
         * present this frame into the new back, once. */
        if (result == -CG_KERNEL_ESTALE && !asked && shown->buffers) {
            asked = true;
            uint32_t front = 0, back = 0, pitch = 0;
            int e = shown->buffers(shown->opaque, width, height, &front, &back, &pitch);
            if (e) {
                result = e;
                goto out;
            }
            screens[slot].requeried = true;
            screens[slot].base_front = shown->front;
            screens[slot].base_back = shown->back;
            screens[slot].rq_front = front;
            screens[slot].rq_back = back;
            screens[slot].rq_pitch = pitch;
            screens[slot].rq_width = width;
            screens[slot].rq_height = height;
            current.front = front;
            current.back = back;
            current.color_pitch = pitch;
            current.width = width;
            current.height = height;
            pipe_resource_reference(&screens[slot].scanout, NULL);
            screens[slot].scanout_name = 0;
            screens[slot].refused_name = 0;
            goto again;
        }
        goto out;
    }
    /* Round 7: the GPU present into the owner's scanout object. */
    struct pipe_resource *scanout = scanout_target(slot, screen, d, d->front, format, cpp, width, height);
    if (scanout) {
        struct pipe_blit_info blit;
        memset(&blit, 0, sizeof(blit));
        blit.dst.resource = scanout;
        blit.dst.format = format;
        u_box_2d(0, 0, (int)width, (int)height, &blit.dst.box);
        blit.src.resource = color;
        blit.src.format = color->format;
        u_box_2d(0, 0, (int)width, (int)height, &blit.src.box);
        blit.mask = PIPE_MASK_RGBA;
        blit.filter = PIPE_TEX_FILTER_NEAREST;
        pipe->blit(pipe, &blit);
        pipe->flush_resource(pipe, scanout);
        struct pipe_fence_handle *fence = NULL;
        pipe->flush(pipe, &fence, 0);
        if (!fence) {
            result = -EIO;
            goto out;
        }
        bool done = screen->fence_finish(screen, NULL, fence, PRESENT_TIMEOUT_NS);
        screen->fence_reference(screen, &fence, NULL);
        result = done ? 0 : -ETIMEDOUT;
        goto out;
    }
    /* The upstream fallback: the CPU path of round 4. */
    struct pipe_resource *target = present_target(slot, screen, format, width, height);
    if (!target) {
        result = -ENOMEM;
        goto out;
    }
    /* GPU copy of the whole attachment, format converted by the blitter
     * where the visual differs (B8G8R8A8 -> B8G8R8X8). */
    struct pipe_blit_info blit;
    memset(&blit, 0, sizeof(blit));
    blit.dst.resource = target;
    blit.dst.format = format;
    u_box_2d(0, 0, (int)width, (int)height, &blit.dst.box);
    blit.src.resource = color;
    blit.src.format = color->format;
    u_box_2d(0, 0, (int)width, (int)height, &blit.src.box);
    blit.mask = PIPE_MASK_RGBA;
    blit.filter = PIPE_TEX_FILTER_NEAREST;
    pipe->blit(pipe, &blit);
    /* Submit before handing the GEM handle to the kernel. PRESENT waits
     * for the source's reservation writers under the owner's reset policy;
     * a client fence_finish here only duplicates that synchronization. */
    struct pipe_fence_handle *fence = NULL;
    pipe->flush(pipe, &fence, 0);
    if (!fence) {
        result = -EIO;
        goto out;
    }
    screen->fence_reference(screen, &fence, NULL);
    struct winsys_handle handle;
    memset(&handle, 0, sizeof(handle));
    handle.type = WINSYS_HANDLE_TYPE_KMS;
    if (!screen->resource_get_handle(screen, pipe, target, &handle, 0) || !handle.handle ||
        handle.stride < width * cpp) {
        result = -EIO;
        goto out;
    }
    struct cg_drm_present request;
    memset(&request, 0, sizeof(request));
    request.handle = handle.handle;
    request.offset = handle.offset;
    request.pitch = handle.stride;
    request.width = width;
    request.height = height;
    request.cpp = cpp;
    result = drmIoctl(screens[slot].fd, CG_DRM_IOCTL_PRESENT, &request) ? -errno : 0;
out:
    simple_mtx_unlock(&present_lock);
    return result;
}

const struct cg_family cg_r300_family = {
    .id = CG_FAMILY_R300,
    .name = "r300",
    .screen_create = screen_create,
    .present = present,
};
