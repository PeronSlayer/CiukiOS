/* SPDX-License-Identifier: MIT
 * CiukiOS additions using Mesa 6.5.3's renderbuffer/swrast contracts.
 * drirenderbuffer.[ch]: pitches in pixels, per-attachment drawable origins.
 * This is CPU fallback glue, never an alternative software rasterizer.
 */
#include "trident_context.h"
#include "trident_dri.h"
#include "trident_span.h"
#include "context.h"
#include "swrast/swrast.h"
#include "tnl/t_context.h"
#include "tnl/tnl.h"
#include <errno.h>
#include <stdint.h>
#include <string.h>

#define SPAN_LIMIT 4096u
#define CPU_FALLBACK 4u /* Private, distinct from upstream texture/draw-buffer. */
struct view {
    unsigned char *base;
    unsigned pitch;
    unsigned cpp;
    unsigned width;
    unsigned height;
    int x;
    int y;
    int clips;
    const drm_clip_rect_t *clip;
    unsigned format;
};

static void refuse(GLcontext *ctx, int error)
{
    tridentContextPtr t = TRIDENT_CONTEXT(ctx);
    if (!t->gpuhist_cpu.error) t->gpuhist_cpu.error = error;
    _mesa_error(ctx, GL_INVALID_OPERATION, "Trident CPU access refused");
}

static int begin(GLcontext *ctx)
{
    tridentContextPtr t = TRIDENT_CONTEXT(ctx);
    int error = t->gpuhist_cpu.error;
    if (!error && (!t->gpuhist_cpu.begin || !t->gpuhist_cpu.end)) error = -ENODEV;
    if (!error) error = t->gpuhist_cpu.begin(t->gpuhist_cpu.owner);
    if (error) { refuse(ctx, error < 0 ? error : -EIO); return 0; }
    return 1;
}

static void end(GLcontext *ctx)
{
    tridentContextPtr t = TRIDENT_CONTEXT(ctx);
    t->gpuhist_cpu.end(t->gpuhist_cpu.owner);
}

/* Called with the owner's CPU lease held. A view is a snapshot; no pixel
 * pointer is computed until its entire drawable and every clip are valid. */
static int make_view(GLcontext *ctx, struct gl_renderbuffer *rb, struct view *v)
{
    if (!rb) return -EINVAL;
    tridentContextPtr t = TRIDENT_CONTEXT(ctx);
    __DRIscreenPrivate *s = t->driScreen;
    tridentScreenPtr screen = t->tridentScreen;
    driRenderbuffer *drb = (driRenderbuffer *)rb;
    __DRIdrawablePrivate *d = drb->dPriv;
    if (!s || !screen || !s->pFB || s->fbSize <= 4096 || !d ||
        s->private != screen || d->driScreenPriv != s || !d->driverPrivate ||
        !screen->width || !screen->height || screen->width > 4095 ||
        screen->height > 4095 || d->w <= 0 || d->h <= 0 ||
        d->w > (int)screen->width || d->h > (int)screen->height ||
        rb->Width != (unsigned)d->w || rb->Height != (unsigned)d->h)
        return -EINVAL;
    struct gl_framebuffer *fb = d->driverPrivate;
    unsigned index, cpp, offset, pitch;
    if (fb->Attachment[BUFFER_FRONT_LEFT].Renderbuffer == rb) {
        index = BUFFER_FRONT_LEFT;
        cpp = screen->cpp; offset = screen->frontOffset; pitch = screen->frontPitch;
    } else if (fb->Attachment[BUFFER_BACK_LEFT].Renderbuffer == rb) {
        index = BUFFER_BACK_LEFT;
        cpp = screen->cpp; offset = screen->backOffset; pitch = screen->backPitch;
    } else if (fb->Attachment[BUFFER_DEPTH].Renderbuffer == rb) {
        index = BUFFER_DEPTH;
        cpp = rb->InternalFormat == GL_DEPTH_COMPONENT16 ? 2 : 4;
        offset = screen->depthOffset; pitch = screen->depthPitch;
    } else return -EINVAL;
    if ((index == BUFFER_DEPTH && rb->InternalFormat != GL_DEPTH_COMPONENT16 &&
         rb->InternalFormat != GL_DEPTH_COMPONENT24) ||
        (index != BUFFER_DEPTH && rb->InternalFormat != GL_RGBA) ||
        rb->DataType != (index == BUFFER_DEPTH ? GL_UNSIGNED_INT : GL_UNSIGNED_BYTE) ||
        rb->_BaseFormat != (index == BUFFER_DEPTH ? GL_DEPTH_COMPONENT : GL_RGBA) ||
        (cpp != 2 && cpp != 4) || pitch < screen->width || pitch > 4096 ||
        drb->cpp != (int)cpp || drb->offset < 0 || (unsigned)drb->offset != offset ||
        drb->pitch != (int)pitch || drb->flippedOffset != drb->offset ||
        drb->flippedPitch != drb->pitch || offset % cpp ||
        (uintptr_t)s->pFB % cpp || (uintptr_t)s->pFB > UINTPTR_MAX - (unsigned)s->fbSize)
        return -EINVAL;
    v->x = index == BUFFER_BACK_LEFT ? d->backX : d->x;
    v->y = index == BUFFER_BACK_LEFT ? d->backY : d->y;
    v->clips = index == BUFFER_BACK_LEFT ? d->numBackClipRects : d->numClipRects;
    v->clip = index == BUFFER_BACK_LEFT ? d->pBackClipRects : d->pClipRects;
    if (v->x < 0 || v->y < 0 || v->x > (int)screen->width - d->w ||
        v->y > (int)screen->height - d->h || v->clips < 0 ||
        v->clips > (int)SPAN_LIMIT || (v->clips && !v->clip)) return -EINVAL;
    for (int i = 0; i < v->clips; ++i)
        if (v->clip[i].x1 >= v->clip[i].x2 || v->clip[i].y1 >= v->clip[i].y2 ||
            v->clip[i].x2 > screen->width || v->clip[i].y2 > screen->height)
            return -EINVAL;
    uint64_t last = (uint64_t)offset +
        ((uint64_t)(v->y + d->h - 1) * pitch + v->x + d->w) * cpp;
    /* Same reserved cursor page as the original DDX and command decoder.
     * Both span access and swap use this guard before computing a pointer. */
    if (last > (unsigned)s->fbSize - 4096u) return -EINVAL;
    v->base = (unsigned char *)s->pFB + offset;
    v->pitch = pitch * cpp; v->cpp = cpp;
    v->width = d->w; v->height = d->h;
    v->format = rb->InternalFormat;
    return 0;
}

static unsigned char *pixel(const struct view *v, int64_t x, int64_t y)
{
    if (x < 0 || y < 0 || x >= v->width || y >= v->height) return NULL;
    x += v->x; y = v->y + v->height - 1 - y;
    for (int i = 0; i < v->clips; ++i)
        if (x >= v->clip[i].x1 && x < v->clip[i].x2 &&
            y >= v->clip[i].y1 && y < v->clip[i].y2)
            return v->base + y * v->pitch + x * v->cpp;
    return NULL;
}

static void store(const struct view *v, unsigned char *p, const unsigned char *value,
                  unsigned components)
{
    uint32_t bits;
    if (v->format != GL_RGBA) {
        memcpy(&bits, value, 4);
        if (v->cpp == 2) { uint16_t depth = bits; memcpy(p, &depth, 2); }
        else { /* Z24 in a 32-bit slot, preserving its unused upper byte. */
            uint32_t old; memcpy(&old, p, 4);
            bits = (old & 0xff000000u) | (bits & 0xffffffu);
            memcpy(p, &bits, 4);
        }
    } else if (v->cpp == 2) {
        uint16_t rgb = ((value[0] & 0xf8u) << 8) | ((value[1] & 0xfcu) << 3) |
                       (value[2] >> 3);
        memcpy(p, &rgb, 2);
    } else {
        bits = ((uint32_t)(components == 3 ? 255 : value[3]) << 24) |
               ((uint32_t)value[0] << 16) | ((uint32_t)value[1] << 8) | value[2];
        memcpy(p, &bits, 4);
    }
}

static void load(const struct view *v, const unsigned char *p, unsigned char *value)
{
    uint32_t bits = 0;
    if (v->cpp == 2) { uint16_t word; memcpy(&word, p, 2); bits = word; }
    else memcpy(&bits, p, 4);
    if (v->format != GL_RGBA) {
        bits &= v->cpp == 2 ? 0xffffu : 0xffffffu;
        memcpy(value, &bits, 4);
    } else if (v->cpp == 2) {
        unsigned r = (bits >> 11) & 31, g = (bits >> 5) & 63, b = bits & 31;
        value[0] = (r << 3) | (r >> 2); value[1] = (g << 2) | (g >> 4);
        value[2] = (b << 3) | (b >> 2); value[3] = 255;
    } else {
        value[0] = bits >> 16; value[1] = bits >> 8;
        value[2] = bits; value[3] = bits >> 24;
    }
}

/* All seven Mesa Get/Put callback shapes share exactly one preflight. */
static void transfer(GLcontext *ctx, struct gl_renderbuffer *rb, unsigned count,
                     int x, int y, const int *xs, const int *ys, void *values,
                     const unsigned char *mask, int read, int mono, unsigned components)
{
    if (!count) return;
    if (!rb || count > SPAN_LIMIT || !values || ((xs == NULL) != (ys == NULL)) ||
        (components == 3 && rb->InternalFormat != GL_RGBA)) {
        refuse(ctx, -EINVAL); return;
    }
    if (!begin(ctx)) return;
    struct view v;
    int error = make_view(ctx, rb, &v);
    if (error) { end(ctx); refuse(ctx, error); return; }
    unsigned char *data = values;
    for (unsigned i = 0; i < count; ++i) {
        if (mask && !mask[i]) continue;
        unsigned char *p = pixel(&v, xs ? xs[i] : (int64_t)x + i, ys ? ys[i] : y);
        unsigned char *value = data + (mono ? 0 : i * components);
        if (read) {
            if (p) load(&v, p, value);
            else memset(value, 0, 4); /* Obscured reads cannot expose another window. */
        } else if (p) store(&v, p, value, components);
    }
    end(ctx);
}

static void get_row(GLcontext *c, struct gl_renderbuffer *r, GLuint n,
                    GLint x, GLint y, void *v)
{ transfer(c, r, n, x, y, NULL, NULL, v, NULL, 1, 0, 4); }
static void get_values(GLcontext *c, struct gl_renderbuffer *r, GLuint n,
                       const GLint *x, const GLint *y, void *v)
{ if (n && (!x || !y)) { refuse(c, -EINVAL); return; }
  transfer(c, r, n, 0, 0, x, y, v, NULL, 1, 0, 4); }
static void put_row(GLcontext *c, struct gl_renderbuffer *r, GLuint n,
                    GLint x, GLint y, const void *v, const GLubyte *m)
{ transfer(c, r, n, x, y, NULL, NULL, (void *)v, m, 0, 0, 4); }
static void put_rgb(GLcontext *c, struct gl_renderbuffer *r, GLuint n,
                    GLint x, GLint y, const void *v, const GLubyte *m)
{ transfer(c, r, n, x, y, NULL, NULL, (void *)v, m, 0, 0, 3); }
static void put_mono_row(GLcontext *c, struct gl_renderbuffer *r, GLuint n,
                         GLint x, GLint y, const void *v, const GLubyte *m)
{ transfer(c, r, n, x, y, NULL, NULL, (void *)v, m, 0, 1, 4); }
static void put_values(GLcontext *c, struct gl_renderbuffer *r, GLuint n,
                       const GLint *x, const GLint *y, const void *v, const GLubyte *m)
{ if (n && (!x || !y)) { refuse(c, -EINVAL); return; }
  transfer(c, r, n, 0, 0, x, y, (void *)v, m, 0, 0, 4); }
static void put_mono_values(GLcontext *c, struct gl_renderbuffer *r, GLuint n,
                            const GLint *x, const GLint *y, const void *v, const GLubyte *m)
{ if (n && (!x || !y)) { refuse(c, -EINVAL); return; }
  transfer(c, r, n, 0, 0, x, y, (void *)v, m, 0, 1, 4); }

void gpuhist_trident_span_functions(driRenderbuffer *r, const GLvisual *vis)
{
    if (r->Base.InternalFormat == GL_RGBA) {
        r->Base.RedBits = r->cpp == 2 ? 5 : 8;
        r->Base.GreenBits = r->cpp == 2 ? 6 : 8;
        r->Base.BlueBits = r->cpp == 2 ? 5 : 8;
        r->Base.AlphaBits = r->cpp == 2 ? 0 : 8;
    }
    (void)vis;
    r->Base.GetRow = get_row; r->Base.GetValues = get_values;
    r->Base.PutRow = put_row; r->Base.PutRowRGB = put_rgb;
    r->Base.PutMonoRow = put_mono_row; r->Base.PutValues = put_values;
    r->Base.PutMonoValues = put_mono_values;
}

void gpuhist_trident_span_init(GLcontext *ctx)
{
    ctx->Driver.Clear = _swrast_Clear;
    ctx->Driver.ReadPixels = _swrast_ReadPixels;
    ctx->Driver.DrawPixels = _swrast_DrawPixels;
    ctx->Driver.CopyPixels = _swrast_CopyPixels;
    ctx->Driver.Bitmap = _swrast_Bitmap;
    ctx->Driver.Accum = _swrast_Accum;
}

void gpuhist_trident_select_pipeline(GLcontext *ctx)
{
    tridentContextPtr t = TRIDENT_CONTEXT(ctx);
    struct vertex_buffer *vb = &TNL_CONTEXT(ctx)->vb;
    /* Preserve Mesa's complete swsetup path for state absent from the original
     * hardware driver. In particular texture images stay in Mesa's own store. */
    int software = ctx->Texture._EnabledUnits || ctx->Depth.Test ||
        ctx->Stencil.Enabled || ctx->Color.BlendEnabled || ctx->Color.AlphaEnabled ||
        ctx->Fog.Enabled || ctx->Color.ColorLogicOpEnabled ||
        ctx->Polygon.StippleFlag || ctx->Polygon.CullFlag || ctx->Scissor.Enabled ||
        ctx->RenderMode != GL_RENDER ||
        (ctx->_TriangleCaps & ~(DD_FLATSHADE | DD_TRI_TWOSTENCIL)) ||
        ctx->Color.ColorMask[0] != 0xff || ctx->Color.ColorMask[1] != 0xff ||
        ctx->Color.ColorMask[2] != 0xff || ctx->Color.ColorMask[3] != 0xff ||
        !ctx->DrawBuffer || ctx->DrawBuffer->_NumColorDrawBuffers[0] != 1;
    __DRIdrawablePrivate *d = t->driDrawable;
    tridentScreenPtr s = t->tridentScreen;
    TRIDENTDRIPtr record = t->driScreen->pDevPriv;
    if (!record || (record->deviceID != 0x8500 && record->deviceID != 0x9910)) software = 1;
    if (!d || d->x || d->y || d->w != (int)s->width || d->h != (int)s->height ||
        d->numClipRects != 1 || !d->pClipRects || d->pClipRects[0].x1 ||
        d->pClipRects[0].y1 || d->pClipRects[0].x2 != s->width ||
        d->pClipRects[0].y2 != s->height) software = 1;
    for (unsigned i = 0; i < vb->PrimitiveCount; ++i)
        if ((vb->Primitive[i].mode & PRIM_MODE_MASK) <= GL_LINE_STRIP ||
            ((vb->Primitive[i].mode & PRIM_MODE_MASK) == GL_POLYGON &&
             ctx->Light.ShadeModel == GL_FLAT)) software = 1;
    if (!!(t->Fallback & CPU_FALLBACK) != !!software)
        tridentFallback(t, CPU_FALLBACK, software);
    /* Both the tiny hardware emitter and Mesa swsetup consume NDC. Upstream
     * tridentFallback disables it before restoring hardware callbacks. */
    _tnl_need_projected_coords(ctx, GL_TRUE);
}

void gpuhist_trident_swap(__DRIdrawablePrivate *d)
{
    if (!d || !d->driContextPriv || !d->driContextPriv->driverPrivate) return;
    tridentContextPtr t = d->driContextPriv->driverPrivate;
    GLcontext *ctx = t->glCtx;
    if (!ctx->Visual.doubleBufferMode) return;
    _mesa_notifySwapBuffers(ctx);
    if (!begin(ctx)) return;
    struct gl_framebuffer *fb = d->driverPrivate;
    struct view front, back;
    int error = !fb ? -EINVAL : 0;
    if (!error) error = make_view(ctx, fb->Attachment[BUFFER_FRONT_LEFT].Renderbuffer, &front);
    if (!error) error = make_view(ctx, fb->Attachment[BUFFER_BACK_LEFT].Renderbuffer, &back);
    if (!error && (front.cpp != back.cpp || front.width != back.width ||
                   front.height != back.height)) error = -EINVAL;
    if (!error && front.base == back.base &&
        (front.pitch != back.pitch || front.x != back.x || front.y != back.y)) error = -EINVAL;
    /* Different overlapping surfaces have no upstream-supported swap layout.
     * Refuse them before copying rather than corrupting later source rows. */
    if (!error && front.base != back.base) {
        uintptr_t f0 = (uintptr_t)front.base, b0 = (uintptr_t)back.base;
        uint64_t fsize = (uint64_t)front.pitch * t->tridentScreen->height;
        uint64_t bsize = (uint64_t)back.pitch * t->tridentScreen->height;
        if ((f0 < b0 && b0 - f0 < fsize) || (b0 < f0 && f0 - b0 < bsize)) error = -EINVAL;
    }
    if (!error)
        for (unsigned y = 0; y < front.height; ++y)
            for (unsigned x = 0; x < front.width; ++x) {
                unsigned char *dst = pixel(&front, x, y), *src = pixel(&back, x, y);
                if (dst && src) memmove(dst, src, front.cpp);
            }
    end(ctx);
    if (error) refuse(ctx, error);
}
