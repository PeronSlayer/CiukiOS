/* SPDX-License-Identifier: MIT
 * fx-gpuplat: the CiukiOS Gallium frontend. It implements the private cm_*
 * boundary of sdk/mesa/ciuki_mesa.h (the WGL bridge and native GL call it;
 * the classic Mesa 7.11.2 library implements the same boundary) on the
 * Mesa 21.3.9 st_api, the way the upstream OSMesa
 * (src/gallium/frontends/osmesa/osmesa.c), Haiku (frontends/hgl/hgl.c) and
 * drisw (frontends/dri/drisw.c) frontends do:
 *
 *   - one st_manager per pipe_screen, one pipe_screen per (family, device);
 *   - one st_framebuffer_iface per context, sized by its cm_display, whose
 *     validate() creates the attachments st/mesa asks for and whose
 *     flush_front() presents the front buffer (glFlush/glFinish);
 *   - swap = st flush(ST_FLUSH_FRONT), present the back buffer, then copy
 *     it into the front buffer when one exists (WGL SwapBuffers exchanges
 *     the buffers; drisw_swap_buffers presents the back buffer).
 *
 * The family seam (ciuki_gallium.h) supplies screens and presentation, so
 * hardware Gallium drivers reuse this file unchanged. */
#include <errno.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include "ciuki_gallium.h"
#include "pipe/p_context.h"
#include "pipe/p_defines.h"
#include "pipe/p_screen.h"
#include "pipe/p_state.h"
#include "util/simple_mtx.h"
#include "util/u_atomic.h"
#include "util/u_box.h"
#include "util/u_inlines.h"
#include "frontend/api.h"
#include "glapi/glapi.h"
#include "main/context.h"
#include "main/errors.h"
#include "state_tracker/st_gl_api.h"

#define CG_MAX_SIZE 2048u /* the classic adapters' bound (sdk/mesa/device.c) */

struct cg_screen {
    struct st_manager manager; /* first: st_manager pointers name the screen */
    const struct cg_family *family;
    void *device;
    unsigned refs;
    struct cg_screen *next;
};

struct cm_context {
    const struct cg_family *family;
    struct cg_screen *screen;
    struct st_context_iface *st;
    struct st_framebuffer_iface fb;
    struct st_visual visual;
    struct cm_display display;
    struct pipe_resource *textures[ST_ATTACHMENT_COUNT];
    struct cm_cost cost;
};

static struct st_api *stapi;
static struct cg_screen *screens;
static simple_mtx_t screens_lock = _SIMPLE_MTX_INITIALIZER_NP;
static uint32_t framebuffer_ids;

void cm_platform_initialize(void) {
    simple_mtx_lock(&screens_lock);
    if (!stapi)
        stapi = st_gl_api_create();
    simple_mtx_unlock(&screens_lock);
}

void cm_platform_shutdown(void) {}

static int manager_param(struct st_manager *manager, enum st_manager_param param) {
    (void)manager; (void)param;
    return 0;
}

static const struct cg_family *family_of(uint32_t id) {
    for (unsigned i = 0; cg_families[i]; i++)
        if (cg_families[i]->id == id)
            return cg_families[i];
    return NULL;
}

static struct cg_screen *screen_get(const struct cg_family *family, const struct cm_display *d) {
    simple_mtx_lock(&screens_lock);
    struct cg_screen *s = screens;
    while (s && (s->family != family || s->device != d->opaque))
        s = s->next;
    if (s) {
        s->refs++;
    } else if ((s = calloc(1, sizeof(*s)))) {
        s->manager.screen = family->screen_create(d);
        if (!s->manager.screen) {
            free(s);
            s = NULL;
        } else {
            s->manager.get_param = manager_param;
            s->family = family;
            s->device = d->opaque;
            s->refs = 1;
            s->next = screens;
            screens = s;
        }
    }
    simple_mtx_unlock(&screens_lock);
    return s;
}

static void screen_put(struct cg_screen *s) {
    simple_mtx_lock(&screens_lock);
    bool last = !--s->refs;
    if (last) {
        struct cg_screen **link = &screens;
        while (*link != s)
            link = &(*link)->next;
        *link = s->next;
    }
    simple_mtx_unlock(&screens_lock);
    if (!last)
        return;
    if (s->manager.destroy) /* set by st/mesa: its framebuffer table */
        s->manager.destroy(&s->manager);
    s->manager.screen->destroy(s->manager.screen);
    free(s);
}

/* The visual of a display: the colour and depth formats the module renders
 * for color_bits/alpha_bits and depth_bits/stencil_bits, as the classic
 * adapters accept them (16/32-bit colour, 16/24-bit depth, 8-bit stencil
 * only with 24-bit depth, alpha only in 32-bit colour). */
static bool visual_of(const struct cm_display *d, struct pipe_screen *screen, struct st_visual *v) {
    memset(v, 0, sizeof(*v));
    if (d->color_bits == 32 && (!d->alpha_bits || d->alpha_bits == 8))
        v->color_format = d->alpha_bits ? PIPE_FORMAT_B8G8R8A8_UNORM : PIPE_FORMAT_B8G8R8X8_UNORM;
    else if (d->color_bits == 16 && !d->alpha_bits)
        v->color_format = PIPE_FORMAT_B5G6R5_UNORM;
    else
        return false;
    if (!d->depth_bits && !d->stencil_bits)
        v->depth_stencil_format = PIPE_FORMAT_NONE;
    else if (d->depth_bits == 16 && !d->stencil_bits)
        v->depth_stencil_format = PIPE_FORMAT_Z16_UNORM;
    else if (d->depth_bits == 24 && (!d->stencil_bits || d->stencil_bits == 8)) {
        /* The 24-bit layout the screen supports, depth bits last when it
         * can, as the DRI frontend chooses (Mesa 21.3.9
         * src/gallium/frontends/dri/dri_screen.c:184-215 d/sd_depth_bits_last,
         * 394-402): softpipe takes Z24X8/Z24S8, r300 only X8Z24/S8Z24
         * (r300_texture.c:192-195), nv30 only S8Z24 (nv30_format.c).
         * fx-r300 and fx-nv30 amendment, 2026-11-25. */
        enum pipe_format last = d->stencil_bits ? PIPE_FORMAT_Z24_UNORM_S8_UINT : PIPE_FORMAT_Z24X8_UNORM;
        enum pipe_format first = d->stencil_bits ? PIPE_FORMAT_S8_UINT_Z24_UNORM : PIPE_FORMAT_X8Z24_UNORM;
        v->depth_stencil_format =
            screen->is_format_supported(screen, last, PIPE_TEXTURE_2D, 0, 0, PIPE_BIND_DEPTH_STENCIL) ? last : first;
    } else
        return false;
    v->accum_format = PIPE_FORMAT_NONE;
    v->samples = 0;
    v->buffer_mask = ST_ATTACHMENT_FRONT_LEFT_MASK | (d->double_buffer ? ST_ATTACHMENT_BACK_LEFT_MASK : 0) |
                     (v->depth_stencil_format != PIPE_FORMAT_NONE ? ST_ATTACHMENT_DEPTH_STENCIL_MASK : 0);
    unsigned color_bind = PIPE_BIND_RENDER_TARGET | PIPE_BIND_SAMPLER_VIEW | PIPE_BIND_DISPLAY_TARGET;
    if (!screen->is_format_supported(screen, v->color_format, PIPE_TEXTURE_2D, 0, 0, color_bind))
        return false;
    return v->depth_stencil_format == PIPE_FORMAT_NONE ||
           screen->is_format_supported(screen, v->depth_stencil_format, PIPE_TEXTURE_2D, 0, 0,
                                       PIPE_BIND_DEPTH_STENCIL);
}

/* A display a context may draw for: bounded size and, unless it is a
 * read-only capability display, a plane inside its memory.
 * fx-r300 round 7: a device display without process memory (the
 * buffer-object families' layout from sdk/mesa/device.c bo_device_open:
 * framebuffer NULL, front/color_pitch the family's own words) is valid as
 * well: its family presents through the device (r300.c: a GPU blit into the
 * owner's scanout object or CG_DRM_IOCTL_PRESENT; svga.c: its present with
 * a CPU plane only when one is given, svga.c 225-226). Before this, every
 * non-capability context of such a layout was refused here. */
static bool display_valid(const struct cm_display *d) {
    if (!d->width || !d->height || d->width > CG_MAX_SIZE || d->height > CG_MAX_SIZE)
        return false;
    if (d->read_only)
        return true;
    unsigned bpp = d->color_bits / 8;
    if (!d->framebuffer && d->ioctl && d->opaque)
        return bpp == 2 || bpp == 4;
    if (!d->framebuffer || !bpp || d->color_pitch < (uint64_t)d->width * bpp || d->color_pitch % bpp)
        return false;
    return (uint64_t)d->front + (uint64_t)(d->height - 1) * d->color_pitch + (uint64_t)d->width * bpp <=
           d->framebuffer_bytes;
}

static struct cm_context *context_of(struct st_framebuffer_iface *fb) { return fb->st_manager_private; }

/* The resource of one attachment of the context's drawable (NULL: not in
 * its visual, or no memory). Colour buffers can be presented. */
static struct pipe_resource *attachment_create(struct cm_context *c, enum st_attachment_type a) {
    struct pipe_screen *screen = c->screen->manager.screen;
    struct pipe_resource templat;
    memset(&templat, 0, sizeof(templat));
    templat.target = PIPE_TEXTURE_2D;
    templat.width0 = c->display.width;
    templat.height0 = c->display.height;
    templat.depth0 = 1;
    templat.array_size = 1;
    templat.usage = PIPE_USAGE_DEFAULT;
    if (a == ST_ATTACHMENT_FRONT_LEFT || a == ST_ATTACHMENT_BACK_LEFT) {
        templat.format = c->visual.color_format;
        templat.bind = PIPE_BIND_RENDER_TARGET | PIPE_BIND_SAMPLER_VIEW | PIPE_BIND_DISPLAY_TARGET;
    } else if (a == ST_ATTACHMENT_DEPTH_STENCIL && c->visual.depth_stencil_format != PIPE_FORMAT_NONE) {
        templat.format = c->visual.depth_stencil_format;
        templat.bind = PIPE_BIND_DEPTH_STENCIL;
    } else {
        return NULL; /* not in the visual: st/mesa never asks */
    }
    struct pipe_resource *r = screen->resource_create(screen, &templat);
    if (!r)
        c->cost.error = -ENOMEM;
    return r;
}

static bool fb_validate(struct st_context_iface *st, struct st_framebuffer_iface *fbi,
                        const enum st_attachment_type *statts, unsigned count, struct pipe_resource **out) {
    (void)st;
    struct cm_context *c = context_of(fbi);
    for (unsigned i = 0; i < count; i++) {
        enum st_attachment_type a = statts[i];
        if (a < 0 || a >= ST_ATTACHMENT_COUNT)
            return false;
        if (!c->textures[a] && !(c->textures[a] = attachment_create(c, a)))
            return false;
        pipe_resource_reference(&out[i], c->textures[a]);
    }
    return true;
}

static int present(struct cm_context *c, struct pipe_resource *color) {
    int e = c->family->present(&c->display, c->screen->manager.screen, c->st->pipe, color);
    if (e)
        c->cost.error = e;
    else
        c->cost.submissions++;
    return e;
}

/* glFlush/glFinish with the front buffer drawn (st_manager_flush_frontbuffer).
 * Only the front buffer reaches the display here, as in OSMesa and hgl: a
 * double-buffered context shows its back buffer only on swap. */
static bool fb_flush_front(struct st_context_iface *st, struct st_framebuffer_iface *fbi,
                           enum st_attachment_type statt) {
    (void)st;
    struct cm_context *c = context_of(fbi);
    if (statt != ST_ATTACHMENT_FRONT_LEFT)
        return false;
    if (c->textures[ST_ATTACHMENT_FRONT_LEFT] && !c->display.read_only)
        (void)present(c, c->textures[ST_ATTACHMENT_FRONT_LEFT]);
    return true;
}

static bool bind(struct cm_context *c) {
    if (stapi->get_current(stapi) == c->st)
        return true;
    return stapi->make_current(stapi, c->st, &c->fb, &c->fb);
}

struct cm_context *cm_create(const struct cm_display *d, struct cm_context *share) {
    if (!d)
        return NULL;
    cm_platform_initialize();
    const struct cg_family *family = family_of(d->driver);
    if (!family || !display_valid(d) || (share && (share->family != family || share->screen->device != d->opaque)))
        return NULL;
    struct cm_context *c = calloc(1, sizeof(*c));
    if (!c)
        return NULL;
    c->family = family;
    c->display = *d;
    c->screen = screen_get(family, d);
    if (!c->screen || !visual_of(d, c->screen->manager.screen, &c->visual)) {
        if (c->screen)
            screen_put(c->screen);
        free(c);
        return NULL;
    }
    struct st_context_attribs attribs;
    memset(&attribs, 0, sizeof(attribs));
    attribs.profile = ST_PROFILE_DEFAULT; /* compatibility profile: WGL 1.x programs */
    attribs.major = 1;
    attribs.minor = 0;
    attribs.visual = c->visual;
    enum st_context_error error = ST_CONTEXT_SUCCESS;
    c->st = stapi->create_context(stapi, &c->screen->manager, &attribs, &error, share ? share->st : NULL);
    if (!c->st) {
        screen_put(c->screen);
        free(c);
        return NULL;
    }
    c->st->st_manager_private = c;
    c->fb.visual = &c->visual;
    c->fb.flush_front = fb_flush_front;
    c->fb.validate = fb_validate;
    c->fb.state_manager = &c->screen->manager;
    c->fb.st_manager_private = c;
    p_atomic_set(&c->fb.stamp, 1);
    c->fb.ID = p_atomic_inc_return(&framebuffer_ids);
    /* The classic loader returns its new context current (sdk/mesa/loader.c
     * reads _mesa_get_current_context() after create); the WGL bridge relies
     * on it for capability contexts. */
    if (!bind(c)) {
        cm_destroy(c);
        return NULL;
    }
    return c;
}

void cm_destroy(struct cm_context *c) {
    if (!c)
        return;
    if (stapi->get_current(stapi) == c->st)
        stapi->make_current(stapi, NULL, NULL, NULL);
    c->st->destroy(c->st);
    stapi->destroy_drawable(stapi, &c->fb);
    for (unsigned i = 0; i < ST_ATTACHMENT_COUNT; i++)
        pipe_resource_reference(&c->textures[i], NULL);
    screen_put(c->screen);
    free(c);
}

int cm_make_current(struct cm_context *c) {
    if (!c)
        return stapi ? stapi->make_current(stapi, NULL, NULL, NULL) : 1;
    return bind(c);
}

int cm_finish(struct cm_context *c) {
    if (!c || !bind(c))
        return -EINVAL;
    void (*finish)(void) = (void (*)(void))_glapi_get_proc_address("glFinish");
    finish(); /* st_glFinish: waits, then st_manager_flush_frontbuffer -> fb_flush_front */
    return c->cost.error;
}

int cm_swap(struct cm_context *c) {
    if (!c || !bind(c))
        return -EINVAL;
    if (!c->display.double_buffer)
        return cm_finish(c);
    c->st->flush(c->st, ST_FLUSH_FRONT, NULL, NULL, NULL);
    struct pipe_resource *back = c->textures[ST_ATTACHMENT_BACK_LEFT];
    if (!back || c->display.read_only)
        return c->cost.error; /* nothing drawn yet, or a capability context */
    if (present(c, back))
        return c->cost.error;
    /* SwapBuffers exchanges the buffers: afterwards the front buffer holds
     * the frame (glReadBuffer(GL_FRONT) reads it). st/mesa creates the front
     * attachment of a double-buffered drawable only when the program first
     * names it, so the frontend creates it here; validate() hands st/mesa
     * this texture, already holding the last frame. */
    struct pipe_resource *front = c->textures[ST_ATTACHMENT_FRONT_LEFT];
    if (!front && !(front = c->textures[ST_ATTACHMENT_FRONT_LEFT] = attachment_create(c, ST_ATTACHMENT_FRONT_LEFT)))
        return c->cost.error;
    struct pipe_box box;
    u_box_2d(0, 0, (int)c->display.width, (int)c->display.height, &box);
    c->st->pipe->resource_copy_region(c->st->pipe, front, 0, 0, 0, 0, back, 0, &box);
    return c->cost.error;
}

/* fx-intelops round 5: the optional cm_flipped export (opengl32 module.c
 * gl_module_flipped; the cm_driver.flipped contract of the classic module,
 * sdk/mesa/drivers/i915/i915.c). A hardware family's swap and single-buffer
 * flush show their frame themselves: the family's present blits into the
 * shared or scanout object and asks the kernel to present it
 * (CG_DRM_IOCTL_PRESENT, which every Gallium owner of the linuxdrm layer
 * shows through its present_bo hook: intel2d/i915_platform.c,
 * nv2d/nouveau61_platform.c, radeon2d/kms_owner.c, vmwaresvga/
 * vmwgfx_owner.c; r300's GPU copy into the X server's front). Those owners
 * have no dispatcher PRESENT hook (linuxdrm/adapter.h `present`), so
 * opengl32 must send none after the swap: the adapter answers it
 * -EOPNOTSUPP and the swap would be reported failed although its frame is
 * on the screen. softpipe presents into the RAM plane opengl32 itself shows
 * (mesa.c's software branch), and a capability context presents nothing. */
int cm_flipped(struct cm_context *c) {
    return c && c->family != &cg_softpipe_family && !c->display.read_only;
}

/* WGL_EXT_swap_control's driver interval (fx-cxwglswap boundary,
 * sdk/mesa/ciuki_mesa.h; the classic loader is sdk/mesa/loader.c). No
 * Gallium family of this module waits for a vertical blank yet: the
 * kernel's vblank service is doc 12.5, and a family's winsys reaches it
 * when its lane wires DRM_IOCTL_WAIT_VBLANK. The module answers as the
 * classic loader answers for a driver without swap_interval/wait_swap: no
 * control, and the Linux numbers that loader returns (-22 for a negative
 * interval, -95 EOPNOTSUPP otherwise; literal, because the PE profile's
 * <errno.h> is msvcrt's). opengl32 then paces the swaps itself
 * (sdk/win32/opengl32/swap_control.c). */
int cm_swap_control(struct cm_context *c) {
    (void)c;
    return 0;
}

int cm_set_swap_interval(struct cm_context *c, int interval) {
    (void)c;
    return interval < 0 ? -22 : -95;
}

int cm_wait_swap(struct cm_context *c) {
    (void)c;
    return -95;
}

void *cm_get_proc(const char *name) {
    if (!name || name[0] != 'g' || name[1] != 'l' || strlen(name) > 250)
        return NULL;
    return (void *)_glapi_get_proc_address(name);
}

void cm_get_cost(struct cm_context *c, struct cm_cost *out) {
    if (c && out)
        *out = c->cost;
}

int cm_share(struct cm_context *d, struct cm_context *s) {
    if (!d || !s || d->family != s->family || d->screen != s->screen)
        return 0;
    return d->st->share(d->st, s->st);
}

void cm_error(unsigned error) {
    GET_CURRENT_CONTEXT(ctx);
    if (ctx)
        _mesa_error(ctx, error, "CiukiOS device control");
}
