/* SPDX-License-Identifier: MIT
 * CiukiOS addition (fx-sis315 round 3): the DRI bootstrap of the Mesa 6.5.3 SiS 315/330 renderer
 * (sis315_render.c) on the shared copied device (sdk/mesa/device.c, sdk/mesa/driver.h). It plays
 * the part a DRI1 loader plays for the same-era Mesa drivers (the screen/context/drawable creation
 * of drivers/dri/common/dri_util.c and the span setup of e.g. drivers/dri/sis/sis_span.c), with
 * the CiukiOS transport, as ciukigl-i740.dll's i740_dri.c does:
 *   - streams travel as CIUKI_DRM_CONTROL SUBMIT records (sis315_wire.h), copied, verified and
 *     executed by the kernel (src/kernel/drivers/video/sis/sis315_3d_gl.c); IDLE is glFinish;
 *   - texels go to the session's texture heap with display.upload, from the device's RAM image of
 *     card memory (display.framebuffer), so a reopened lease replays them (cm_device_follow);
 *   - the swap is the kernel's PRESENT (the back buffer onto the leased scanout);
 *   - fx-sis315win: a window drawable's device (the kernel's windowed session, sis315_3d_gl.c drm_open:
 *     front == back in the layout) has one picture per window, its private back plane, which the
 *     kernel's PRESENT_WINDOW copies into the window's visible boxes (opengl32 mesa.c names FRONT after
 *     the swap). The front renderbuffer of such a device is that plane, so a single-buffered context,
 *     glDrawBuffer(GL_FRONT) and glReadBuffer(GL_FRONT) work on the picture the next present shows, as
 *     the Trident and Riva 128 loaders do (docs/design/gpu-historical-ports.md "Round 17j");
 *   - the software fallback (swrast) draws into the device's RAM aperture through
 *     sis315_spans.c: SpanRenderStart submits the hardware stream and reads the three planes
 *     (display.span, CIUKI_DRM_READ), SpanRenderFinish writes them back (CIUKI_DRM_UPLOAD);
 *   - round 4: the 24/8 surface's first stencil use converts the depth plane the same way
 *     (t_stencil_layout), as the vendor ICD does.
 * No change to upstream Mesa: listed in PATCHES.md as a CiukiOS addition. */
#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "glheader.h"
#include "context.h"
#include "framebuffer.h"
#include "renderbuffer.h"
#include "imports.h"
#include "extensions.h"
#include "swrast/swrast.h"
#include "swrast_setup/swrast_setup.h"
#include "tnl/tnl.h"
#include "tnl/t_context.h"
#include "tnl/t_pipeline.h"
#include "vbo/vbo.h"
#include "drivers/common/driverfuncs.h"
#include "sis315_render.h"
#include "sis315_spans.h"
#include "sis315_wire.h"
#include "driver.h"

#define SIS315_LOADER_SLOTS 16u

struct sis315_loader {
    struct cm_display display;
    GLvisual *visual;
    GLframebuffer *fb;
    GLcontext *gl;
    struct sis315_planes planes;
    struct sis315_rb rb[4];        /* front, back, depth, stencil */
    struct sis315_render *render;
    struct cm_cost cost;
    unsigned slot;
    int span_error;
};
static struct sis315_loader *slots[SIS315_LOADER_SLOTS];

/* The ICD's chip classes by PCI device (docs/design/sis315-3d-commands.md Section 2; the kernel's
 * sis315_3d_class makes the same choice and refuses the others). */
static unsigned chip_class(uint32_t device)
{
    switch (device) {
    case 0x0325: case 0x6325: return SIS315_CLASS_325;
    case 0x0330: case 0x6330: return SIS315_CLASS_330;
    default: return 0;
    }
}

/* ---- transport --------------------------------------------------------------------------- */
static int t_submit(void *ctx, const uint32_t *words, unsigned count)
{
    struct sis315_loader *c = ctx;
    int e;
    if (c->display.read_only) return -EACCES;
    if (!words || !count || count > CM_SIS315_MAX_WORDS) return -EINVAL;
    e = c->display.ioctl(c->display.opaque, CM_SIS315_CMD_SUBMIT, (void *)words, count * 4u);
    if (e) { c->cost.error = e; return e; }
    c->cost.submissions++;
    c->cost.command_bytes += count * 4u;
    return 0;
}
static int t_upload(void *ctx, unsigned offset, const void *data, unsigned bytes)
{
    struct sis315_loader *c = ctx;
    const struct cm_display *d = &c->display;
    int e;
    if (d->read_only) return -EACCES;
    if (!d->upload || !d->framebuffer || offset < d->texture || offset - d->texture > d->texture_bytes ||
        bytes > d->texture_bytes - (offset - d->texture) || offset > d->framebuffer_bytes ||
        bytes > d->framebuffer_bytes - offset)
        return -EINVAL;
    /* The RAM image keeps the texels for a reopened lease (sdk/mesa/device.c replays it). */
    memcpy(d->framebuffer + offset, data, bytes);
    e = d->upload(d->opaque, offset, d->framebuffer + offset, bytes);
    if (e) { c->cost.error = e; return e; }
    c->cost.upload_bytes += bytes;
    return 0;
}
static int t_idle(struct sis315_loader *c)
{
    int e;
    if (c->display.read_only) return 0;
    e = c->display.ioctl(c->display.opaque, CM_SIS315_CMD_IDLE, NULL, 0);
    if (e) c->cost.error = e;
    return e;
}
/* The 24/8 surface's first stencil use (sis315_render.h stencil_layout; spec 6.2): the depth plane
 * comes from card memory, every word is shifted right by two on the CPU, as sisgl.dll converts its
 * depth buffer (0x69077BB4), and it goes back; the spans read the stencil layout from then on. */
static int t_stencil_layout(void *ctx)
{
    struct sis315_loader *c = ctx;
    const struct cm_display *d = &c->display;
    int e = 0;
    if (!d->read_only && !d->span_planes && !d->span) return -EINVAL; /* no CPU path to card memory */
    if (!d->read_only) {
        e = d->span_planes ? d->span_planes(d->opaque, 0, 4u) : d->span(d->opaque, 0);
        if (e) { c->cost.error = e; return e; }
    }
    e = sis315_planes_stencil_layout(&c->planes);
    if (e) return e;
    if (!d->read_only) {
        e = d->span_planes ? d->span_planes(d->opaque, 1, 4u) : d->span(d->opaque, 1);
        if (e) { c->cost.error = e; return e; }
    }
    return 0;
}
/* The family's wire encoder (sdk/mesa/driver.h wire_control): one CONTROL record per stream, the
 * stream itself as the copied payload. */
static int wire_control(void *opaque, cm_exchange exchange, unsigned command, void *data, size_t bytes)
{
    struct ciuki_w32_render3d_args a;
    if (command == CM_SIS315_CMD_SUBMIT) {
        if (!data || !bytes || (bytes & 3u) || bytes > CM_SIS315_MAX_WORDS * 4u) return -EINVAL;
    } else if (command != CM_SIS315_CMD_IDLE || bytes) {
        return -EINVAL;
    }
    memset(&a, 0, sizeof a);
    a.kind = CIUKI_DRM_CONTROL;
    a.resource = command;
    a.bytes = (uint32_t)bytes;
    return exchange(opaque, &a, data);
}

/* ---- CPU spans over the device's RAM aperture -------------------------------------------- */
/* fx-sis315win: the kernel's windowed session (front == back): the front renderbuffer's RAM image is the
 * back plane's, so both names reach one picture (sdk/mesa/device.c reads and writes FRONT before BACK, so
 * the BACK image, which carries every CPU write, is the one the kernel keeps). */
static int windowed(const struct cm_display *d) { return d->front == d->back; }
static unsigned char *plane_address(void *ctx, unsigned plane, unsigned x, unsigned row)
{
    struct sis315_loader *c = ctx;
    const struct cm_display *d = &c->display;
    unsigned bpp = plane == 2 ? (d->depth_bits == 16 ? 2u : 4u) : d->color_bits / 8u;
    if (plane == 0 && windowed(d)) plane = 1;
    return d->aperture + (size_t)plane * d->aperture_pitch * d->height + (size_t)row * d->aperture_pitch +
           (size_t)x * bpp;
}
static struct sis315_loader *loader_of(GLcontext *ctx)
{
    for (unsigned i = 0; i < SIS315_LOADER_SLOTS; ++i)
        if (slots[i] && slots[i]->gl == ctx) return slots[i];
    return NULL;
}
static void span_start(GLcontext *ctx)
{
    struct sis315_loader *c = loader_of(ctx);
    if (!c) return;
    (void)sis315_render_flush(c->render);   /* the stream before the CPU reads what it drew */
    c->cost.software_spans++;
    if (!c->display.read_only && c->display.span && !c->span_error)
        c->span_error = c->display.span(c->display.opaque, 0);
}
static void span_finish(GLcontext *ctx)
{
    struct sis315_loader *c = loader_of(ctx);
    if (!c) return;
    _swrast_flush(ctx);
    if (!c->display.read_only && c->display.span && !c->span_error)
        c->span_error = c->display.span(c->display.opaque, 1);
}

static void update_state(GLcontext *ctx, GLuint new_state)
{
    _swrast_InvalidateState(ctx, new_state);
    _swsetup_InvalidateState(ctx, new_state);
    _vbo_InvalidateState(ctx, new_state);
    _tnl_InvalidateState(ctx, new_state);
}

/* ---- the cm_driver ----------------------------------------------------------------------- */
static int make_current(void *ctx)
{
    struct sis315_loader *c = ctx;
    if (!c) return _mesa_make_current(NULL, NULL, NULL), 1;
    if (_mesa_get_current_context() != c->gl) _mesa_make_current(c->gl, c->fb, c->fb);
    return _mesa_get_current_context() == c->gl;
}
static void destroy(void *ctx)
{
    struct sis315_loader *c = ctx;
    if (!c) return;
    if (c->gl && _mesa_get_current_context() == c->gl) _mesa_make_current(NULL, NULL, NULL);
    if (c->gl) {
        if (c->render) sis315_render_uninstall(c->gl);
        _swsetup_DestroyContext(c->gl);
        _tnl_DestroyContext(c->gl);
        _vbo_DestroyContext(c->gl);
        _swrast_DestroyContext(c->gl);
        _mesa_destroy_context(c->gl);
    }
    if (c->fb) _mesa_unreference_framebuffer(&c->fb);
    if (c->visual) _mesa_destroy_visual(c->visual);
    free(c->render);
    slots[c->slot] = NULL;
    free(c);
}
static int display_ok(const struct cm_display *d)
{
    unsigned cbytes = d ? d->color_bits / 8u : 0;
    return d && d->driver == CM_SIS315_DRIVER_ID && chip_class(d->chipset) && d->ioctl && d->aperture &&
           d->framebuffer && d->width && d->height && d->width <= 2048u && d->height <= 2048u &&
           (d->color_bits == 16 || d->color_bits == 32) &&
           (d->depth_bits == 16 || d->depth_bits == 24 || d->depth_bits == 32) &&
           (!d->stencil_bits || (d->stencil_bits == 8 && d->depth_bits == 24)) &&
           (!d->alpha_bits || d->color_bits == 32) && d->color_pitch >= d->width * cbytes &&
           d->depth_pitch >= d->width * (d->depth_bits == 16 ? 2u : 4u) && d->aperture_pitch >= d->width * 4u &&
           (uint64_t)d->aperture_pitch * d->height * 3u <= d->aperture_bytes && d->texture_bytes >= 4096u &&
           (uint64_t)d->texture + d->texture_bytes <= d->framebuffer_bytes;
}
static void *create(const struct cm_display *d, void *shared)
{
    struct sis315_loader *share = shared, *c;
    struct dd_function_table functions;
    enum sis315_depth mode;
    unsigned slot, cbits;
    if (!display_ok(d)) return NULL;
    for (slot = 0; slot < SIS315_LOADER_SLOTS && slots[slot]; ++slot) {}
    if (slot == SIS315_LOADER_SLOTS) return NULL;
    c = calloc(1, sizeof(*c));
    if (!c) return NULL;
    c->display = *d;
    c->slot = slot;
    slots[slot] = c;
    mode = d->depth_bits == 16 ? SIS315_Z16 : d->stencil_bits ? SIS315_Z24S8 : SIS315_Z32;
    cbits = d->color_bits == 32 ? 8u : 5u;
    c->visual = _mesa_create_visual(GL_TRUE, d->double_buffer ? GL_TRUE : GL_FALSE, GL_FALSE, (GLint)cbits,
                                    d->color_bits == 32 ? 8 : 6, (GLint)cbits, d->color_bits == 32 && d->alpha_bits ? 8 : 0,
                                    0, (GLint)sis315_visual_depth_bits(mode), mode == SIS315_Z24S8 ? 8 : 0, 0, 0, 0, 0, 1);
    if (!c->visual) goto fail;
    _mesa_init_driver_functions(&functions);
    functions.UpdateState = update_state;
    functions.GetBufferSize = NULL;
    c->gl = _mesa_create_context(c->visual, share ? share->gl : NULL, &functions, c);
    if (!c->gl) goto fail;
    _mesa_enable_sw_extensions(c->gl);
    _mesa_enable_1_3_extensions(c->gl);
    _mesa_enable_1_4_extensions(c->gl);
    if (!_swrast_CreateContext(c->gl) || !_vbo_CreateContext(c->gl) || !_tnl_CreateContext(c->gl) ||
        !_swsetup_CreateContext(c->gl)) {
        _mesa_destroy_context(c->gl);
        c->gl = NULL;
        goto fail;
    }
    _swsetup_Wakeup(c->gl);
    TNL_CONTEXT(c->gl)->Driver.RunPipeline = _tnl_run_pipeline;
    c->fb = _mesa_create_framebuffer(c->visual);
    if (!c->fb) goto fail;
    c->planes = (struct sis315_planes){c, plane_address, d->width, d->height, d->color_bits, mode, 0};
    if (sis315_rb_colour(&c->rb[0], &c->planes, 0) || sis315_rb_colour(&c->rb[1], &c->planes, 1) ||
        sis315_rb_depth(&c->rb[2], &c->planes) || (mode == SIS315_Z24S8 && sis315_rb_stencil(&c->rb[3], &c->planes)))
        goto fail;
    _mesa_add_renderbuffer(c->fb, BUFFER_FRONT_LEFT, &c->rb[0].base);
    if (d->double_buffer) _mesa_add_renderbuffer(c->fb, BUFFER_BACK_LEFT, &c->rb[1].base);
    _mesa_add_renderbuffer(c->fb, BUFFER_DEPTH, &c->rb[2].base);
    if (mode == SIS315_Z24S8) _mesa_add_renderbuffer(c->fb, BUFFER_STENCIL, &c->rb[3].base);
    {
        struct swrast_device_driver *sw = _swrast_GetDeviceDriverReference(c->gl);
        sw->SpanRenderStart = span_start;   /* wrapped by the renderer's own flush below */
        sw->SpanRenderFinish = span_finish;
    }
    c->render = calloc(1, sizeof(*c->render));
    if (!c->render) goto fail;
    c->render->target = (struct sis315_target){.chip_class = chip_class(d->chipset), .width = d->width,
        .height = d->height, .colour_bpp = d->color_bits, .colour_offset = d->double_buffer ? d->back : d->front,
        .colour_pitch = d->color_pitch, .depth_bpp = d->depth_bits == 16 ? 16u : 32u, .depth_mode = mode,
        .depth_offset = d->depth, .depth_pitch = d->depth_pitch, .vram_bytes = d->framebuffer_bytes};
    c->render->front_offset = d->front;
    c->render->back_offset = d->double_buffer ? d->back : d->front;
    c->render->heap_offset = d->texture;
    c->render->heap_bytes = d->texture_bytes;
    c->render->hooks = (struct sis315_render_hooks){c, t_submit, t_upload, t_stencil_layout};
    c->render->force_software = d->read_only;
    if (sis315_render_install(c->gl, c->render)) { free(c->render); c->render = NULL; goto fail; }
    _mesa_resize_framebuffer(c->gl, c->fb, d->width, d->height);
    _mesa_make_current(c->gl, c->fb, c->fb);
    return c;
fail:
    destroy(c);
    return NULL;
}
static int finish(void *ctx)
{
    struct sis315_loader *c = ctx;
    int e;
    if (!make_current(c)) return -EINVAL;
    _mesa_Flush();   /* current: make_current above; buffered vertices and the stream */
    e = sis315_render_flush(c->render);
    if (!e) e = t_idle(c);
    if (e) return e;
    return c->cost.error ? c->cost.error : c->span_error ? c->span_error : c->render->error;
}
static int swap(void *ctx)
{
    struct sis315_loader *c = ctx;
    int e;
    if (!make_current(c)) return -EINVAL;
    if (!c->display.double_buffer) return finish(c);
    /* The frame's stream; the kernel's PRESENT proves the engine idle and copies the back buffer
     * onto the scanout (sis315_3d_gl.c present_back). */
    _mesa_Flush();   /* current: make_current above; buffered vertices and the stream */
    e = sis315_render_flush(c->render);
    if (e) return e;
    return c->cost.error ? c->cost.error : c->span_error ? c->span_error : c->render->error;
}
static void cost(void *ctx, struct cm_cost *out)
{
    struct sis315_loader *c = ctx;
    *out = c->cost;
    out->draws = c->render->hw_batches;
    out->vertex_bytes = c->render->hw_vertices * 32u;
    out->fallback_mask = c->render->sw_batches ? 1u : 0u;
    if (!out->error) out->error = c->render->error ? c->render->error : c->span_error;
}
static int share(void *a, void *b)
{
    struct sis315_loader *d = a, *s = b;
    if (!d || !s) return 0;
    if (d->gl->Shared == s->gl->Shared) return 1;
    return _mesa_share_state(d->gl, s->gl) == GL_TRUE;
}
/* Admitted again (sdk/mesa/device.c): a paused lease resumed on the client it kept, or reopened on the
 * program's next lease (cm_device_follow): the texture heap was written again from the RAM image; every
 * submission carries its whole state. fx-chromefin part 16 (review r7 finding 1): the error resets hold for a
 * resume as for a reopen; nothing belongs to a new client only (no reopened). */
static void rebound(void *device)
{
    for (unsigned i = 0; i < SIS315_LOADER_SLOTS; ++i) {
        struct sis315_loader *c = slots[i];
        if (!c || c->display.opaque != device || c->display.read_only) continue;
        c->cost.error = 0;
        c->span_error = 0;
        c->render->error = 0;
    }
}
/* fx-sis315win: window_present, the kernel's sis315 DRM driver copies a windowed client's picture into the
 * window's visible boxes (sis315_3d_gl.c present_window over CIUKI_DRM_PRESENT_WINDOW), so opengl32 takes a
 * window drawable's context on the GPU (mesa.c gl_mesa_window_present) and WineD3D may report windowed
 * rendering (w32_gl_caps_window). */
const struct cm_driver sis315_cm_driver = {.id = CM_SIS315_DRIVER_ID, .create = create, .destroy = destroy,
    .make_current = make_current, .swap = swap, .finish = finish, .cost = cost, .wire_control = wire_control,
    .share = share, .transfer_bytes = 65536, .rebound = rebound, .window_present = 1};
