/* SPDX-License-Identifier: MIT
 * CiukiOS addition (fx-i740 round 3): the DRI bootstrap of the Mesa 6.5.3
 * Intel740 renderer on the shared copied device (sdk/mesa/device.c,
 * sdk/mesa/driver.h). It plays the part a DRI1 loader plays for the
 * same-era Mesa drivers (the screen/context/drawable creation of
 * drivers/dri/common/dri_util.c and the drivers' span setup, e.g. Mesa 6.5.3
 * drivers/dri/i810/i810span.c and i810screen.c), with the CiukiOS transport:
 *   - streams travel as CIUKI_DRM_CONTROL I740 SUBMIT records (i740_wire.h),
 *     copied, verified and executed by the kernel (src/kernel/drivers/video/
 *     i740/i740_3d_drm.c); IDLE is the glFinish barrier;
 *   - texels go to the kernel's range with display.upload; the device keeps
 *     them in its sparse RAM image of the range (cm_display.agp, backed
 *     granule by granule: cm_driver.agp_sparse, fx-i740 round 5), so a
 *     reopened lease replays them (cm_device_follow);
 *   - the software fallback (swrast) draws into the device's RAM aperture:
 *     SpanRenderStart flushes the hardware stream and reads the three planes
 *     (display.span, CIUKI_DRM_READ), SpanRenderFinish writes them back
 *     (CIUKI_DRM_UPLOAD); the kernel proves the engine idle before each copy.
 *   - fx-i740win: a window drawable's device is the kernel's windowed session
 *     (private planes of the window's size); the swap is shown by
 *     CIUKI_DRM_PRESENT_WINDOW (cm_driver.window_present).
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
#include "swrast/swrast.h"
#include "i740_context.h"
#include "i740_wire.h"
#include "driver.h"

#define I740_LOADER_SLOTS 16u

struct i740_loader;
struct i740_rb {
    struct gl_renderbuffer base;   /* first: the renderbuffer pointer is the record */
    struct i740_loader *loader;
    unsigned plane;                /* 0 front, 1 back, 2 depth (sdk/mesa/device.c aperture order) */
};
struct i740_loader {
    struct cm_display display;
    GLvisual *visual;
    GLframebuffer *fb;
    GLcontext *gl;
    struct i740_rb rb[3];
    struct cm_cost cost;
    unsigned slot;
    int span_error;
};
static struct i740_loader *slots[I740_LOADER_SLOTS];

/* ---- transport ------------------------------------------------------- */
static int t_submit(void *ctx, const uint32_t *words, unsigned dwords)
{
    struct i740_loader *c = ctx;
    if (c->display.read_only) return -EACCES;
    if (!words || !dwords || dwords > CM_I740_MAX_DWORDS) return -EINVAL;
    int e = c->display.ioctl(c->display.opaque, CM_I740_CMD_SUBMIT, (void *)words, dwords * 4u);
    if (e) { c->cost.error = e; return e; }
    c->cost.submissions++;
    c->cost.command_bytes += dwords * 4u;
    return 0;
}
static int t_upload(void *ctx, uint32_t offset, const void *bytes, unsigned n)
{
    struct i740_loader *c = ctx;
    const struct cm_display *d = &c->display;
    if (d->read_only) return -EACCES;
    if (!d->agp || !d->upload || offset > d->agp_texture_bytes || n > d->agp_texture_bytes - offset) return -EINVAL;
    /* fx-i740 round 5: the device backs its sparse RAM image of the range and
     * keeps these bytes there for the replay (cm_driver.agp_sparse) */
    int e = d->upload(d->opaque, d->agp_texture + offset, bytes, n);
    if (e) { c->cost.error = e; return e; }
    c->cost.upload_bytes += n;
    return 0;
}
static int t_idle(void *ctx)
{
    struct i740_loader *c = ctx;
    if (c->display.read_only) return 0;
    int e = c->display.ioctl(c->display.opaque, CM_I740_CMD_IDLE, NULL, 0);
    if (e) c->cost.error = e;
    return e;
}
/* The family's wire encoder (sdk/mesa/driver.h wire_control): one CONTROL
 * record per stream, the stream itself as the copied payload. */
static int wire_control(void *opaque, cm_exchange exchange, unsigned command, void *data, size_t bytes)
{
    if (command == CM_I740_CMD_SUBMIT) {
        if (!data || !bytes || (bytes & 3u) || bytes > CM_I740_MAX_DWORDS * 4u) return -EINVAL;
    } else if (command != CM_I740_CMD_IDLE || bytes) return -EINVAL;
    struct ciuki_w32_render3d_args a = {.kind = CIUKI_DRM_CONTROL, .resource = command, .bytes = (uint32_t)bytes};
    return exchange(opaque, &a, data);
}

/* ---- CPU spans over the device's RAM aperture -------------------------- */
static uint8_t *at(struct gl_renderbuffer *rb, GLint x, GLint y)
{
    struct i740_rb *r = (struct i740_rb *)rb;
    const struct cm_display *d = &r->loader->display;
    if (x < 0 || y < 0 || (GLuint)x >= d->width || (GLuint)y >= d->height) return NULL;
    return d->aperture + (size_t)r->plane * d->aperture_pitch * d->height +
        (size_t)(d->height - 1u - (GLuint)y) * d->aperture_pitch + (size_t)x * 2u;
}
static uint16_t ld16(const uint8_t *p) { uint16_t v; memcpy(&v, p, 2); return v; }
static void st16(uint8_t *p, uint16_t v) { memcpy(p, &v, 2); }
static void unpack565(uint16_t v, GLubyte out[4])
{
    unsigned r = v >> 11, g = (v >> 5) & 63u, b = v & 31u;
    out[0] = (GLubyte)(r << 3 | r >> 2); out[1] = (GLubyte)(g << 2 | g >> 4); out[2] = (GLubyte)(b << 3 | b >> 2);
    out[3] = 255;
}
static uint16_t pack565(const GLubyte *c) { return (uint16_t)((c[0] >> 3) << 11 | (c[1] >> 2) << 5 | c[2] >> 3); }

static void c_get_row(GLcontext *ctx, struct gl_renderbuffer *rb, GLuint n, GLint x, GLint y, void *values)
{
    GLubyte (*out)[4] = values; (void)ctx;
    for (GLuint i = 0; i < n; ++i) { uint8_t *p = at(rb, x + (GLint)i, y); if (p) unpack565(ld16(p), out[i]); }
}
static void c_get_values(GLcontext *ctx, struct gl_renderbuffer *rb, GLuint n, const GLint x[], const GLint y[], void *values)
{
    GLubyte (*out)[4] = values; (void)ctx;
    for (GLuint i = 0; i < n; ++i) { uint8_t *p = at(rb, x[i], y[i]); if (p) unpack565(ld16(p), out[i]); }
}
static void c_put_row(GLcontext *ctx, struct gl_renderbuffer *rb, GLuint n, GLint x, GLint y, const void *values,
                      const GLubyte *mask)
{
    const GLubyte (*in)[4] = values; (void)ctx;
    for (GLuint i = 0; i < n; ++i) if (!mask || mask[i]) { uint8_t *p = at(rb, x + (GLint)i, y); if (p) st16(p, pack565(in[i])); }
}
static void c_put_row_rgb(GLcontext *ctx, struct gl_renderbuffer *rb, GLuint n, GLint x, GLint y, const void *values,
                          const GLubyte *mask)
{
    const GLubyte (*in)[3] = values; (void)ctx;
    for (GLuint i = 0; i < n; ++i) if (!mask || mask[i]) { uint8_t *p = at(rb, x + (GLint)i, y); if (p) st16(p, pack565(in[i])); }
}
static void c_put_mono_row(GLcontext *ctx, struct gl_renderbuffer *rb, GLuint n, GLint x, GLint y, const void *value,
                           const GLubyte *mask)
{
    uint16_t v = pack565(value); (void)ctx;
    for (GLuint i = 0; i < n; ++i) if (!mask || mask[i]) { uint8_t *p = at(rb, x + (GLint)i, y); if (p) st16(p, v); }
}
static void c_put_values(GLcontext *ctx, struct gl_renderbuffer *rb, GLuint n, const GLint x[], const GLint y[],
                         const void *values, const GLubyte *mask)
{
    const GLubyte (*in)[4] = values; (void)ctx;
    for (GLuint i = 0; i < n; ++i) if (!mask || mask[i]) { uint8_t *p = at(rb, x[i], y[i]); if (p) st16(p, pack565(in[i])); }
}
static void c_put_mono_values(GLcontext *ctx, struct gl_renderbuffer *rb, GLuint n, const GLint x[], const GLint y[],
                              const void *value, const GLubyte *mask)
{
    uint16_t v = pack565(value); (void)ctx;
    for (GLuint i = 0; i < n; ++i) if (!mask || mask[i]) { uint8_t *p = at(rb, x[i], y[i]); if (p) st16(p, v); }
}
static void z_get_row(GLcontext *ctx, struct gl_renderbuffer *rb, GLuint n, GLint x, GLint y, void *values)
{
    GLushort *out = values; (void)ctx;
    for (GLuint i = 0; i < n; ++i) { uint8_t *p = at(rb, x + (GLint)i, y); out[i] = p ? ld16(p) : 0; }
}
static void z_get_values(GLcontext *ctx, struct gl_renderbuffer *rb, GLuint n, const GLint x[], const GLint y[], void *values)
{
    GLushort *out = values; (void)ctx;
    for (GLuint i = 0; i < n; ++i) { uint8_t *p = at(rb, x[i], y[i]); out[i] = p ? ld16(p) : 0; }
}
static void z_put_row(GLcontext *ctx, struct gl_renderbuffer *rb, GLuint n, GLint x, GLint y, const void *values,
                      const GLubyte *mask)
{
    const GLushort *in = values; (void)ctx;
    for (GLuint i = 0; i < n; ++i) if (!mask || mask[i]) { uint8_t *p = at(rb, x + (GLint)i, y); if (p) st16(p, in[i]); }
}
static void z_put_mono_row(GLcontext *ctx, struct gl_renderbuffer *rb, GLuint n, GLint x, GLint y, const void *value,
                           const GLubyte *mask)
{
    GLushort v = *(const GLushort *)value; (void)ctx;
    for (GLuint i = 0; i < n; ++i) if (!mask || mask[i]) { uint8_t *p = at(rb, x + (GLint)i, y); if (p) st16(p, v); }
}
static void z_put_values(GLcontext *ctx, struct gl_renderbuffer *rb, GLuint n, const GLint x[], const GLint y[],
                         const void *values, const GLubyte *mask)
{
    const GLushort *in = values; (void)ctx;
    for (GLuint i = 0; i < n; ++i) if (!mask || mask[i]) { uint8_t *p = at(rb, x[i], y[i]); if (p) st16(p, in[i]); }
}
static void z_put_mono_values(GLcontext *ctx, struct gl_renderbuffer *rb, GLuint n, const GLint x[], const GLint y[],
                              const void *value, const GLubyte *mask)
{
    GLushort v = *(const GLushort *)value; (void)ctx;
    for (GLuint i = 0; i < n; ++i) if (!mask || mask[i]) { uint8_t *p = at(rb, x[i], y[i]); if (p) st16(p, v); }
}
/* The planes are the device's fixed full-screen surfaces: no storage to allocate. */
static GLboolean rb_storage(GLcontext *ctx, struct gl_renderbuffer *rb, GLenum format, GLuint w, GLuint h)
{
    struct i740_rb *r = (struct i740_rb *)rb;
    (void)ctx; (void)format;
    if (w > r->loader->display.width || h > r->loader->display.height) return GL_FALSE;
    rb->Width = w; rb->Height = h;
    return GL_TRUE;
}
static void rb_delete(struct gl_renderbuffer *rb) { (void)rb; } /* embedded in the loader */

static void rb_init(struct i740_loader *c, unsigned plane)
{
    struct i740_rb *r = &c->rb[plane];
    struct gl_renderbuffer *rb = &r->base;
    _mesa_init_renderbuffer(rb, 0);
    r->loader = c; r->plane = plane;
    rb->Delete = rb_delete; rb->AllocStorage = rb_storage;
    if (plane < 2) {
        rb->InternalFormat = GL_RGB5; rb->_ActualFormat = GL_RGB5; rb->_BaseFormat = GL_RGBA;
        rb->DataType = GL_UNSIGNED_BYTE; rb->RedBits = 5; rb->GreenBits = 6; rb->BlueBits = 5;
        rb->GetRow = c_get_row; rb->GetValues = c_get_values; rb->PutRow = c_put_row; rb->PutRowRGB = c_put_row_rgb;
        rb->PutMonoRow = c_put_mono_row; rb->PutValues = c_put_values; rb->PutMonoValues = c_put_mono_values;
    } else {
        rb->InternalFormat = GL_DEPTH_COMPONENT16; rb->_ActualFormat = GL_DEPTH_COMPONENT16;
        rb->_BaseFormat = GL_DEPTH_COMPONENT; rb->DataType = GL_UNSIGNED_SHORT; rb->DepthBits = 16;
        rb->GetRow = z_get_row; rb->GetValues = z_get_values; rb->PutRow = z_put_row;
        rb->PutMonoRow = z_put_mono_row; rb->PutValues = z_put_values; rb->PutMonoValues = z_put_mono_values;
    }
}
static struct i740_loader *loader_of(GLcontext *ctx)
{
    for (unsigned i = 0; i < I740_LOADER_SLOTS; ++i)
        if (slots[i] && slots[i]->gl == ctx) return slots[i];
    return NULL;
}
static void span_start(GLcontext *ctx)
{
    struct i740_loader *c = loader_of(ctx);
    if (!c) return;
    ctx->Driver.Flush(ctx);    /* the stream before the CPU reads what it drew */
    c->cost.software_spans++;
    if (!c->display.read_only && c->display.span && !c->span_error)
        c->span_error = c->display.span(c->display.opaque, 0);
}
static void span_finish(GLcontext *ctx)
{
    struct i740_loader *c = loader_of(ctx);
    if (!c) return;
    _swrast_flush(ctx);
    if (!c->display.read_only && c->display.span && !c->span_error)
        c->span_error = c->display.span(c->display.opaque, 1);
}

/* ---- the cm_driver ------------------------------------------------------ */
static int make_current(void *ctx)
{
    struct i740_loader *c = ctx;
    if (!c) return _mesa_make_current(NULL, NULL, NULL), 1;
    if (_mesa_get_current_context() != c->gl) _mesa_make_current(c->gl, c->fb, c->fb);
    return _mesa_get_current_context() == c->gl;
}
static void destroy(void *ctx)
{
    struct i740_loader *c = ctx;
    if (!c) return;
    if (c->gl && _mesa_get_current_context() == c->gl) _mesa_make_current(NULL, NULL, NULL);
    if (c->gl) i740_destroy_context(c->gl);
    if (c->fb) _mesa_unreference_framebuffer(&c->fb);
    if (c->visual) _mesa_destroy_visual(c->visual);
    slots[c->slot] = NULL;
    free(c);
}
static int display_ok(const struct cm_display *d)
{
    return d && d->driver == CM_I740_DRIVER_ID && d->ioctl && d->aperture && d->width && d->height &&
        d->width <= 1600u && d->height <= 1200u && d->color_bits == 16 && d->depth_bits == 16 &&
        d->color_pitch == d->depth_pitch && d->color_pitch >= d->width * 2u && !d->alpha_bits && !d->stencil_bits &&
        d->aperture_pitch >= d->width * 4u &&
        (uint64_t)d->aperture_pitch * d->height * 3u <= d->aperture_bytes &&
        (!d->agp_texture_bytes || d->agp);
}
static void *create(const struct cm_display *d, void *shared)
{
    struct i740_loader *share = shared, *c;
    unsigned slot;
    if (!display_ok(d)) return NULL;
    for (slot = 0; slot < I740_LOADER_SLOTS && slots[slot]; ++slot) {}
    if (slot == I740_LOADER_SLOTS) return NULL;
    c = calloc(1, sizeof(*c));
    if (!c) return NULL;
    c->display = *d; c->slot = slot; slots[slot] = c;
    c->visual = _mesa_create_visual(GL_TRUE, d->double_buffer ? GL_TRUE : GL_FALSE, GL_FALSE, 5, 6, 5, 0, 0, 16, 0,
                                    0, 0, 0, 0, 1);
    if (!c->visual) goto fail;
    struct i740_target target = {d->width, d->height, d->color_pitch, d->front, d->back, d->depth,
                                 d->agp_texture, d->agp_texture_bytes, d->opaque};   /* one texture manager per device */
    struct i740_transport transport = {c, t_submit, t_upload, t_idle};
    c->gl = i740_create_context(c->visual, share ? share->gl : NULL, &target, &transport);
    if (!c->gl) goto fail;
    c->fb = _mesa_create_framebuffer(c->visual);
    if (!c->fb) goto fail;
    rb_init(c, 0); rb_init(c, 1); rb_init(c, 2);
    _mesa_add_renderbuffer(c->fb, BUFFER_FRONT_LEFT, &c->rb[0].base);
    if (d->double_buffer) _mesa_add_renderbuffer(c->fb, BUFFER_BACK_LEFT, &c->rb[1].base);
    _mesa_add_renderbuffer(c->fb, BUFFER_DEPTH, &c->rb[2].base);
    _mesa_resize_framebuffer(c->gl, c->fb, d->width, d->height);
    {
        struct swrast_device_driver *sw = _swrast_GetDeviceDriverReference(c->gl);
        sw->SpanRenderStart = span_start;
        sw->SpanRenderFinish = span_finish;
    }
    _mesa_make_current(c->gl, c->fb, c->fb);
    return c;
fail:
    destroy(c);
    return NULL;
}
static int finish(void *ctx)
{
    struct i740_loader *c = ctx;
    if (!make_current(c)) return -EINVAL;
    c->gl->Driver.Finish(c->gl);
    return c->cost.error ? c->cost.error : c->span_error;
}
static int swap(void *ctx)
{
    struct i740_loader *c = ctx;
    if (!make_current(c)) return -EINVAL;
    if (!c->display.double_buffer) return finish(c);
    int e = i740_swap_buffers(c->gl);
    return e ? e : c->cost.error ? c->cost.error : c->span_error;
}
static void cost(void *ctx, struct cm_cost *out)
{
    struct i740_loader *c = ctx;
    struct i740_stats s;
    i740_get_stats(c->gl, &s);
    *out = c->cost;
    out->draws = s.streams;
    out->fallback_mask = i740_fallback_reasons(c->gl);
    if (!out->error) out->error = s.error ? s.error : c->span_error;
}
static int share(void *a, void *b)
{
    struct i740_loader *d = a, *s = b;
    if (!d || !s) return 0;
    if (d->gl->Shared == s->gl->Shared) return 1;
    return _mesa_share_state(d->gl, s->gl) == GL_TRUE;
}
/* q3vid: admitted again (sdk/mesa/device.c): a paused lease resumed on the
 * session it kept, or reopened on the program's next lease (cm_device_follow,
 * after reopened below): the AGP texture granules were written again from the
 * RAM image; every register and buffer record goes again with the next
 * stream. */
static void rebound(void *device)
{
    for (unsigned i = 0; i < I740_LOADER_SLOTS; ++i) {
        struct i740_loader *c = slots[i];
        if (!c || c->display.opaque != device || c->display.read_only) continue;
        i740_context_lost(c->gl);
        c->cost.error = 0; c->span_error = 0;
    }
}
/* fx-chromefin part 16 (review r7 finding 1): a new kernel session only. The
 * old session's pending stream is dropped; on a resume of the same session
 * the stream the program built (a frame's draws before its swap) still goes. */
static void reopened(void *device)
{
    for (unsigned i = 0; i < I740_LOADER_SLOTS; ++i) {
        struct i740_loader *c = slots[i];
        if (!c || c->display.opaque != device || c->display.read_only) continue;
        i740_session_lost(c->gl);
    }
}
/* fx-i740win: window_present. The kernel's DRM driver presents a window drawable's client
 * (src/kernel/drivers/video/i740/i740_3d_drm.c: a windowed session of private planes of the window's
 * size; CIUKI_DRM_PRESENT_WINDOW copies the named plane into the window's visible boxes with the 2D
 * blitter), so opengl32 binds a window's context to this device (its swap: the swap packet into the
 * private front, then PRESENT_WINDOW of the front) and reports windowed rendering to WineD3D
 * (sdk/win32/opengl32 gl_caps_window, module.h gl_module_window16: the i740 renders at the 16-bit
 * desktop's own R5G6B5). Nothing else of the device changes: the planes the kernel lays out are the
 * target as for a lease. */
const struct cm_driver i740_cm_driver = {.id = CM_I740_DRIVER_ID, .create = create, .destroy = destroy,
    .make_current = make_current, .swap = swap, .finish = finish, .cost = cost, .wire_control = wire_control,
    .share = share, .transfer_bytes = 65536, .rebound = rebound, .window_present = 1, .agp_sparse = 1,
    .reopened = reopened /* fx-chromefin part 16 */};
