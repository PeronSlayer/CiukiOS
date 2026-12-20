/* SPDX-License-Identifier: MIT
 * fx-nv30: the GeForce FX / GeForce 6 Gallium family (CG_FAMILY_NV30):
 * Mesa 21.3.9's nv30 driver (src/gallium/drivers/nouveau/nv30) on the
 * upstream nouveau DRM winsys and libdrm 2.4.110 libdrm_nouveau, all
 * compiled unchanged; contract docs/design/f7-family-nvidia-nv30.md
 * section 7 and docs/design/gpu-platform-complete.md 7.3.
 *
 * screen_create is what a DRI loader does with a DRM descriptor
 * (src/gallium/auxiliary/target-helpers/drm_helper.h pipe_nouveau_create_screen:
 * nouveau_drm_screen_create(fd)); the descriptor names this display's
 * device through the personality (cg_drm.h). The winsys answers NV3x, NV4x
 * and NV6x boards with nv30_screen_create (nouveau_drm_winsys.c:88-93); the
 * kernel only nominates this family for NV30-NV4x boards (design D2).
 *
 * present follows gpuplat 7.3: blit the finished colour buffer into the
 * display's linear scanout object with pipe->blit (nv30 keeps power-of-two
 * render targets swizzled, nv30_miptree.c:443-449; PIPE_BIND_SCANOUT makes
 * the copy linear), flush, and ask the kernel to present that object
 * (CG_DRM_IOCTL_PRESENT; the kernel waits for the object, then copies it
 * into the owner's scanout region).
 *
 * Round 7 (owner correction of 2026-11-25, "trust the hardware"; replaces
 * round-4 lead decision 4, which capped the samplers at 8): every screen
 * answer is upstream's, including the 16 fragment samplers and sampler
 * views of nv30_screen.c:399-401. The kernel's verifier admits the texture
 * methods of units 8-15 at the rnndb strides and bounds what each enabled
 * unit fetches (docs/design/f7-family-nvidia-nv30.md 19.6). */
#include <errno.h>
#include <stdbool.h>
#include <string.h>
#include "ciuki_gallium.h"
#include "cg_drm.h"
#include "frontend/winsys_handle.h"
#include "pipe/p_context.h"
#include "pipe/p_defines.h"
#include "pipe/p_screen.h"
#include "pipe/p_state.h"
#include "util/format/u_format.h"
#include "util/u_inlines.h"
#include "nouveau/drm/nouveau_drm_public.h"

#define CG_NV30_SCREENS 4u

/* One live screen per device (the frontend keeps one per display.opaque). */
struct nv30_device {
    struct pipe_screen *screen;
    void (*destroy)(struct pipe_screen *);
    int fd;
    struct pipe_resource *scanout; /* linear copy target of present */
};
static struct nv30_device devices[CG_NV30_SCREENS];

static struct nv30_device *device_of(struct pipe_screen *screen) {
    for (unsigned i = 0; i < CG_NV30_SCREENS; i++)
        if (devices[i].screen == screen)
            return &devices[i];
    return NULL;
}

/* The upstream destroy, then the descriptor this family opened. The winsys
 * closes its own duplicate in nouveau_screen_fini (nouveau_screen.c:379). */
static void screen_destroy(struct pipe_screen *screen) {
    struct nv30_device *dev = device_of(screen);
    if (!dev)
        return;
    pipe_resource_reference(&dev->scanout, NULL);
    void (*destroy)(struct pipe_screen *) = dev->destroy;
    int fd = dev->fd;
    *dev = (struct nv30_device){0};
    destroy(screen);
    cg_drm_close(fd);
}

static struct pipe_screen *screen_create(const struct cm_display *d) {
    struct nv30_device *dev = device_of(NULL);
    if (!d || !dev)
        return NULL;
    int fd = cg_drm_open(d);
    if (fd < 0)
        return NULL;
    struct pipe_screen *screen = nouveau_drm_screen_create(fd);
    if (!screen) {
        cg_drm_close(fd);
        return NULL;
    }
    *dev = (struct nv30_device){screen, screen->destroy, fd, NULL};
    screen->destroy = screen_destroy;
    return screen;
}

static struct pipe_resource *scanout_of(struct nv30_device *dev, const struct pipe_resource *color) {
    struct pipe_resource *s = dev->scanout;
    if (s && s->width0 == color->width0 && s->height0 == color->height0 && s->format == color->format)
        return s;
    pipe_resource_reference(&dev->scanout, NULL);
    struct pipe_resource templat;
    memset(&templat, 0, sizeof(templat));
    templat.target = PIPE_TEXTURE_2D;
    templat.format = color->format;
    templat.width0 = color->width0;
    templat.height0 = color->height0;
    templat.depth0 = 1;
    templat.array_size = 1;
    templat.usage = PIPE_USAGE_DEFAULT;
    templat.bind = PIPE_BIND_RENDER_TARGET | PIPE_BIND_SCANOUT | PIPE_BIND_SHARED;
    dev->scanout = dev->screen->resource_create(dev->screen, &templat);
    return dev->scanout;
}

static int present(const struct cm_display *d, struct pipe_screen *screen, struct pipe_context *pipe,
                   struct pipe_resource *color) {
    struct nv30_device *dev = device_of(screen);
    if (!d || !dev || !pipe || !color || d->read_only || !d->ioctl)
        return -EINVAL;
    unsigned cpp = util_format_get_blocksize(color->format);
    if (cpp * 8u != d->color_bits || color->width0 != d->width || color->height0 != d->height)
        return -EINVAL;
    struct pipe_resource *scanout = scanout_of(dev, color);
    if (!scanout)
        return -ENOMEM;
    struct pipe_blit_info blit;
    memset(&blit, 0, sizeof(blit));
    blit.src.resource = color;
    blit.src.format = color->format;
    blit.src.box.width = (int)color->width0;
    blit.src.box.height = (int)color->height0;
    blit.src.box.depth = 1;
    blit.dst.resource = scanout;
    blit.dst.format = scanout->format;
    blit.dst.box = blit.src.box;
    blit.mask = PIPE_MASK_RGBA;
    blit.filter = PIPE_TEX_FILTER_NEAREST;
    pipe->blit(pipe, &blit);
    pipe->flush(pipe, NULL, 0);
    struct winsys_handle handle;
    memset(&handle, 0, sizeof(handle));
    handle.type = WINSYS_HANDLE_TYPE_KMS;
    if (!screen->resource_get_handle(screen, pipe, scanout, &handle, 0))
        return -EIO;
    struct cg_drm_present request = {handle.handle, handle.offset, handle.stride, d->width, d->height, cpp};
    return d->ioctl(d->opaque, CG_DRM_IOCTL_PRESENT, &request, sizeof(request));
}

const struct cg_family cg_nv30_family = {
    .id = CG_FAMILY_NV30,
    .name = "nv30",
    .screen_create = screen_create,
    .present = present,
    /* fx-gpunv A9: Linux 6.1.100 nouveau's drm_vblank (nouveau_display.c
     * drm_vblank_init on the NV04-class heads) through the shared layer's
     * WAIT_VBLANK (linuxdrm/adapter.c ld_wait_vblank). */
    .vblank = 1,
};
