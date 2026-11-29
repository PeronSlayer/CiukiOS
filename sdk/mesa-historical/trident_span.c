/* SPDX-License-Identifier: MIT
 * CiukiOS additions using Mesa 6.5.3's renderbuffer/swrast contracts.
 * drirenderbuffer.[ch]: pitches in pixels, per-attachment drawable origins.
 * This is CPU fallback glue, never an alternative software rasterizer.
 */
#include "trident_context.h"
#include "trident_dri.h"
#include "trident_span.h"
#include "trident_xp.h"
#include "probe.h"
#include "trident_render.h"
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
    unsigned zmode;   /* round 5: the engine's storage of a 24-bit Mesa depth value in a 32-bit word (ZMODE_*) */
    unsigned x555;    /* round 9: the front plane of a 5:5:5 desktop (X1R5G5B5 pixels) */
};
/* fx-tridentxp round 9 (lead decision 1): the desktop is X1R5G5B5 (the kernel's TRIDENT_DRM_INFO_FRONT_X1R5G5B5,
 * set by the loader, trident_gl.c). The 3D planes stay R5G6B5 (the visual, the back plane, every engine record);
 * the screen plane holds the desktop's 5:5:5 pixels, which the kernel converts from the back plane on every swap
 * and window present (drm.c drm_present_convert: pixman 0.42.2 convert_pixel, green 6 -> 5 keeps its top five
 * bits). The client therefore never lets the engine write the front plane (draws and clears go to Mesa's software
 * path through these spans), and its CPU spans store and load the front plane as X1R5G5B5 with the same channel
 * rule (store: the top five bits of each 8-bit channel, bit 15 zero; load: replicate the high bits, as pixman's
 * expansion), so a front pixel equals the kernel's conversion of the same colour drawn into the back plane. One
 * device per process (trident_gl.c), so one flag. */
static int front_x1r5g5b5;
void gpuhist_trident_span_front_x1r5g5b5(int on) { front_x1r5g5b5 = on != 0; }
int gpuhist_trident_front_is_x1r5g5b5(void) { return front_x1r5g5b5; }
/* fx-tridentxp round 5 (lead decision 1): the Mesa visual keeps a 24-bit depth (0..0xffffff); the CPU path stores
 * it as the engine does, so software and hardware fragments agree. Blade 24-bit Z (Trident's Blade 3D ICD, -z=24:
 * (1 - z) x 0xffffff in bits 23-0, VT8601A p.133 MSB byte unused): 0xffffff - d, upper byte kept. XP 32-bit Z
 * (0x2c28 bit 17; the Blade XP ICD clears it to z x 0xffffffff): d x 0xffffffff / 0xffffff = d << 8 | d >> 16. */
enum { ZMODE_PLAIN = 0, ZMODE_BLADE_INVERTED24 = 1, ZMODE_XP_32 = 2 };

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
    v->zmode = ZMODE_PLAIN;
    v->x555 = index == BUFFER_FRONT_LEFT && cpp == 2 && front_x1r5g5b5;
    if (index == BUFFER_DEPTH && cpp == 4 && s->pDevPriv) {
        const unsigned device = (unsigned)((TRIDENTDRIPtr)s->pDevPriv)->deviceID;
        v->zmode = gpuhist_trident_blade_device(device) ? ZMODE_BLADE_INVERTED24 :
                   gpuhist_trident_xp_device(device) ? ZMODE_XP_32 : ZMODE_PLAIN;
    }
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
        else if (v->zmode == ZMODE_XP_32) {
            bits &= 0xffffffu;
            bits = bits << 8 | bits >> 16;
            memcpy(p, &bits, 4);
        } else { /* Z24 in a 32-bit slot, preserving its unused upper byte. */
            uint32_t old; memcpy(&old, p, 4);
            if (v->zmode == ZMODE_BLADE_INVERTED24) bits = 0xffffffu - (bits & 0xffffffu);
            bits = (old & 0xff000000u) | (bits & 0xffffffu);
            memcpy(p, &bits, 4);
        }
    } else if (v->cpp == 2 && v->x555) {
        uint16_t rgb = (uint16_t)(((value[0] & 0xf8u) << 7) | ((value[1] & 0xf8u) << 2) | (value[2] >> 3));
        memcpy(p, &rgb, 2);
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
        if (v->zmode == ZMODE_XP_32) bits >>= 8;
        bits &= v->cpp == 2 ? 0xffffu : 0xffffffu;
        if (v->zmode == ZMODE_BLADE_INVERTED24) bits = 0xffffffu - bits;
        memcpy(value, &bits, 4);
    } else if (v->cpp == 2 && v->x555) {
        unsigned r = (bits >> 10) & 31, g = (bits >> 5) & 31, b = bits & 31;
        value[0] = (r << 3) | (r >> 2); value[1] = (g << 3) | (g >> 2);
        value[2] = (b << 3) | (b >> 2); value[3] = 255;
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

/* ---- i1 scene state and texture residency (CiukiOS additions) ----------
 * Sources: OpenGL 1.5 (glspec15) sections 3.8 (texturing), 4.1.5-4.1.8
 * (alpha test, depth test, blending); VIA VT8601A rev.1.82 pp.126-133 for the
 * hardware encodings. The software path stays Mesa's complete swrast. */
static void (*saved_teximage2d)(GLcontext *, GLenum, GLint, GLint, GLint, GLint, GLint,
    GLenum, GLenum, const GLvoid *, const struct gl_pixelstore_attrib *,
    struct gl_texture_object *, struct gl_texture_image *);
static void (*saved_texsubimage2d)(GLcontext *, GLenum, GLint, GLint, GLint, GLsizei, GLsizei,
    GLenum, GLenum, const GLvoid *, const struct gl_pixelstore_attrib *,
    struct gl_texture_object *, struct gl_texture_image *);
static void (*saved_copyteximage2d)(GLcontext *, GLenum, GLint, GLenum, GLint, GLint,
    GLsizei, GLsizei, GLint);
static void (*saved_copytexsubimage2d)(GLcontext *, GLenum, GLint, GLint, GLint, GLint, GLint,
    GLsizei, GLsizei);
static void (*saved_deletetexture)(GLcontext *, struct gl_texture_object *);
static void tex_changed(GLcontext *ctx)
{
    /* The context record can already be gone while Mesa frees its default textures. */
    if (ctx->DriverCtx) ++TRIDENT_CONTEXT(ctx)->gpuhist_tex.version;
}
static void hook_teximage2d(GLcontext *ctx, GLenum target, GLint level, GLint internalFormat,
    GLint width, GLint height, GLint border, GLenum format, GLenum type, const GLvoid *pixels,
    const struct gl_pixelstore_attrib *packing, struct gl_texture_object *obj,
    struct gl_texture_image *image)
{
    saved_teximage2d(ctx, target, level, internalFormat,
        width, height, border, format, type, pixels, packing, obj, image);
    tex_changed(ctx);
}
static void hook_texsubimage2d(GLcontext *ctx, GLenum target, GLint level, GLint x, GLint y,
    GLsizei width, GLsizei height, GLenum format, GLenum type, const GLvoid *pixels,
    const struct gl_pixelstore_attrib *packing, struct gl_texture_object *obj,
    struct gl_texture_image *image)
{
    saved_texsubimage2d(ctx, target, level, x, y, width,
        height, format, type, pixels, packing, obj, image);
    tex_changed(ctx);
}
static void hook_copyteximage2d(GLcontext *ctx, GLenum target, GLint level, GLenum internalFormat,
    GLint x, GLint y, GLsizei width, GLsizei height, GLint border)
{
    saved_copyteximage2d(ctx, target, level, internalFormat,
        x, y, width, height, border);
    tex_changed(ctx);
}
static void hook_copytexsubimage2d(GLcontext *ctx, GLenum target, GLint level, GLint xoffset,
    GLint yoffset, GLint x, GLint y, GLsizei width, GLsizei height)
{
    saved_copytexsubimage2d(ctx, target, level, xoffset,
        yoffset, x, y, width, height);
    tex_changed(ctx);
}
static void hook_deletetexture(GLcontext *ctx, struct gl_texture_object *obj)
{
    /* A deleted object's address may be reused by a new one. */
    tex_changed(ctx);
    saved_deletetexture(ctx, obj);
}

static unsigned gl_compare(GLenum f) { return f - GL_NEVER; } /* NEVER..ALWAYS are consecutive */
static int source_factor(GLenum f)
{
    switch (f) {
    case GL_ZERO: return TRIDENT_BF_ZERO; case GL_ONE: return TRIDENT_BF_ONE;
    case GL_SRC_ALPHA: return TRIDENT_BF_SRC_ALPHA;
    case GL_ONE_MINUS_SRC_ALPHA: return TRIDENT_BF_ONE_MINUS_SRC_ALPHA;
    case GL_DST_ALPHA: return TRIDENT_BF_DST_ALPHA;
    case GL_ONE_MINUS_DST_ALPHA: return TRIDENT_BF_ONE_MINUS_DST_ALPHA;
    case GL_DST_COLOR: return TRIDENT_SF_DST_COLOR;
    case GL_ONE_MINUS_DST_COLOR: return TRIDENT_SF_ONE_MINUS_DST_COLOR;
    case GL_SRC_ALPHA_SATURATE: return TRIDENT_SF_SRC_ALPHA_SATURATE;
    default: return -1; /* constant colours, GL_SRC_COLOR as a source factor */
    }
}
static int destination_factor(GLenum f)
{
    switch (f) {
    case GL_ZERO: return TRIDENT_BF_ZERO; case GL_ONE: return TRIDENT_BF_ONE;
    case GL_SRC_COLOR: return TRIDENT_DF_SRC_COLOR;
    case GL_ONE_MINUS_SRC_COLOR: return TRIDENT_DF_ONE_MINUS_SRC_COLOR;
    case GL_SRC_ALPHA: return TRIDENT_BF_SRC_ALPHA;
    case GL_ONE_MINUS_SRC_ALPHA: return TRIDENT_BF_ONE_MINUS_SRC_ALPHA;
    case GL_DST_ALPHA: return TRIDENT_BF_DST_ALPHA;
    case GL_ONE_MINUS_DST_ALPHA: return TRIDENT_BF_ONE_MINUS_DST_ALPHA;
    default: return -1;
    }
}
static int wrap_mode(GLenum w)
{
    return w == GL_REPEAT ? TRIDENT_WRAP : w == GL_CLAMP_TO_EDGE ? TRIDENT_CLAMP :
           w == GL_MIRRORED_REPEAT ? TRIDENT_MIRROR : -1; /* GL_CLAMP uses the border */
}
static int pow2_size(GLint n, unsigned *log2)
{
    if (n < 1 || n > 256 || (n & (n - 1))) return 0;
    unsigned l = 0;
    while ((1 << l) < n) ++l;
    *log2 = l;
    return 1;
}

int gpuhist_trident_scene_state(tridentContextPtr t, struct gpuhist_trident_i1_state *st,
                                struct gl_texture_object **texture, unsigned *depth_cpp)
{
    GLcontext *ctx = t->glCtx;
    memset(st, 0, sizeof(*st));
    if (texture) *texture = NULL;
    if (depth_cpp) *depth_cpp = 0;
    if (!ctx || !ctx->DrawBuffer) return -EOPNOTSUPP;
    if (ctx->Depth.Test) {
        struct gl_renderbuffer *rb = ctx->DrawBuffer->Attachment[BUFFER_DEPTH].Renderbuffer;
        if (rb && ctx->DrawBuffer->Visual.depthBits) {
            if (rb->InternalFormat != GL_DEPTH_COMPONENT16 &&
                rb->InternalFormat != GL_DEPTH_COMPONENT24) return -EOPNOTSUPP;
            st->z_test = 1; st->z_write = ctx->Depth.Mask ? 1 : 0;
            st->z_function = gl_compare(ctx->Depth.Func);
            if (depth_cpp) *depth_cpp = rb->InternalFormat == GL_DEPTH_COMPONENT16 ? 2 : 4;
        } /* no depth buffer: the depth test always passes and writes nothing */
    }
    if (ctx->Color.AlphaEnabled) {
        st->alpha_test = 1; st->alpha_function = gl_compare(ctx->Color.AlphaFunc);
        float ref = ctx->Color.AlphaRef;
        st->alpha_reference = (uint8_t)(ref <= 0 ? 0 : ref >= 1 ? 255 : (unsigned)(ref * 255.f + .5f));
    }
    if (ctx->Color.BlendEnabled) {
        int src = source_factor(ctx->Color.BlendSrcRGB), dst = destination_factor(ctx->Color.BlendDstRGB);
        if (ctx->Color.BlendEquationRGB != GL_FUNC_ADD || ctx->Color.BlendEquationA != GL_FUNC_ADD ||
            ctx->Color.BlendSrcA != ctx->Color.BlendSrcRGB || ctx->Color.BlendDstA != ctx->Color.BlendDstRGB ||
            src < 0 || dst < 0) return -EOPNOTSUPP;
        /* A 565 target has no destination alpha to read (exact-chip item). */
        if (t->tridentScreen->cpp == 2 && (src == TRIDENT_BF_DST_ALPHA || src == TRIDENT_BF_ONE_MINUS_DST_ALPHA ||
            src == TRIDENT_SF_SRC_ALPHA_SATURATE || dst == TRIDENT_BF_DST_ALPHA ||
            dst == TRIDENT_BF_ONE_MINUS_DST_ALPHA)) return -EOPNOTSUPP;
        st->blend = 1; st->src_factor = src; st->dst_factor = dst;
    }
    if (ctx->Texture._EnabledUnits) {
        const struct gl_texture_unit *u = &ctx->Texture.Unit[0];
        struct gl_texture_object *o = u->_Current;
        struct gl_texture_image *img = o ? o->Image[0][0] : NULL;
        unsigned lw, lh;
        if (ctx->Texture._EnabledUnits != 1 || u->_ReallyEnabled != TEXTURE_2D_BIT ||
            (u->EnvMode != GL_REPLACE && u->EnvMode != GL_MODULATE && u->EnvMode != GL_DECAL) || !o || !img ||
            o->Target != GL_TEXTURE_2D || !o->Complete || o->BaseLevel || img->Border ||
            img->IsCompressed || !img->Data || !pow2_size(img->Width, &lw) ||
            !pow2_size(img->Height, &lh) ||
            (o->MinFilter != GL_NEAREST && o->MinFilter != GL_LINEAR) ||
            (o->MagFilter != GL_NEAREST && o->MagFilter != GL_LINEAR) ||
            wrap_mode(o->WrapS) < 0 || wrap_mode(o->WrapT) < 0 ||
            (img->_BaseFormat != GL_RGB && img->_BaseFormat != GL_RGBA &&
             img->_BaseFormat != GL_LUMINANCE && img->_BaseFormat != GL_LUMINANCE_ALPHA))
            return -EOPNOTSUPP;
        const int alpha = img->_BaseFormat == GL_RGBA || img->_BaseFormat == GL_LUMINANCE_ALPHA;
        /* OpenGL 1.1 table 3.18 defines GL_DECAL for RGB and RGBA only (round 3) */
        if (u->EnvMode == GL_DECAL && img->_BaseFormat != GL_RGB && img->_BaseFormat != GL_RGBA)
            return -EOPNOTSUPP;
        st->texture = 1;
        st->tex.log2_width = lw; st->tex.log2_height = lh;
        st->tex.texel_format = TRIDENT_TEXEL_8888;
        st->tex.wrap_u = wrap_mode(o->WrapS); st->tex.wrap_v = wrap_mode(o->WrapT);
        st->tex.magnify_bilinear = o->MagFilter == GL_LINEAR;
        st->tex.minify_bilinear = o->MinFilter == GL_LINEAR;   /* round 3: as the vendor ICD (C:texture) */
        st->tex.constant_alpha = 255;
        /* GL_MODULATE multiplies colour (and alpha when the format has it);
         * GL_REPLACE takes texel colour, with the fragment alpha kept for
         * formats without alpha (OpenGL 1.5 table 3.21). */
        st->tex.colour_function = u->EnvMode == GL_MODULATE ? TRIDENT_TEXFN_MODULATE :
            u->EnvMode == GL_DECAL ? TRIDENT_TEXFN_DECAL : TRIDENT_TEXFN_TEXEL;
        st->tex.alpha_function = !alpha || u->EnvMode == GL_DECAL ? TRIDENT_TEXFN_SOURCE :
            u->EnvMode == GL_MODULATE ? TRIDENT_TEXFN_MODULATE : TRIDENT_TEXFN_TEXEL;
        if (texture) *texture = o;
    }
    return 0;
}

int gpuhist_trident_scene_texture(tridentContextPtr t, struct gl_texture_object *o,
                                  struct gpuhist_trident_i1_state *st)
{
    struct gpuhist_trident_cpu_access *c = &t->gpuhist_cpu;
    struct gpuhist_trident_textures *r = &t->gpuhist_tex;
    GLcontext *ctx = t->glCtx;
    struct gl_texture_image *img = o ? o->Image[0][0] : NULL;
    if (!img || !c->texture_bytes || !img->FetchTexelc || !c->begin || !c->end || c->error)
        return -EOPNOTSUPP;
    const unsigned w = img->Width, h = img->Height, row = (w * 4 + 7) & ~7u;
    const uint64_t bytes = (uint64_t)row * h;
    if (bytes > c->texture_bytes || (c->texture_offset & 7) ||
        (uint64_t)c->texture_offset + c->texture_bytes + 4096 > (uint64_t)t->driScreen->fbSize)
        return -EOPNOTSUPP;
    struct gpuhist_trident_texture_slot *slot = NULL;
    for (unsigned i = 0; i < GPUHIST_TRIDENT_TEXTURE_SLOTS; ++i)
        if (r->slot[i].object == o && r->slot[i].version == r->version) slot = &r->slot[i];
    if (slot) { st->tex.base[0] = c->texture_offset + slot->offset; return 0; }
    /* Not resident (or stale): the owner's begin() proves every earlier copied
     * command complete first, so recycling heap space cannot race the engine. */
    if (!begin(ctx)) return -EOPNOTSUPP;
    unsigned free_slot = GPUHIST_TRIDENT_TEXTURE_SLOTS;
    for (unsigned i = 0; i < GPUHIST_TRIDENT_TEXTURE_SLOTS; ++i)
        if (r->slot[i].object == o) free_slot = i;
    if (free_slot == GPUHIST_TRIDENT_TEXTURE_SLOTS)
        for (unsigned i = 0; i < GPUHIST_TRIDENT_TEXTURE_SLOTS; ++i)
            if (!r->slot[i].object) { free_slot = i; break; }
    if (free_slot == GPUHIST_TRIDENT_TEXTURE_SLOTS || r->used + bytes > c->texture_bytes) {
        memset(r->slot, 0, sizeof(r->slot)); /* flush the whole heap, then reuse it */
        r->used = 0; free_slot = 0;
    }
    const unsigned offset = r->used;
    unsigned char *base = (unsigned char *)t->driScreen->pFB + c->texture_offset + offset;
    for (unsigned y = 0; y < h; ++y) for (unsigned x = 0; x < w; ++x) {
        GLchan texel[4];
        img->FetchTexelc(img, x, y, 0, texel);
        uint32_t argb = (uint32_t)texel[ACOMP] << 24 | (uint32_t)texel[RCOMP] << 16 |
                        (uint32_t)texel[GCOMP] << 8 | texel[BCOMP];
        memcpy(base + y * row + x * 4, &argb, 4);
    }
    end(ctx);
    r->slot[free_slot] = (struct gpuhist_trident_texture_slot){o, r->version, offset};
    r->used = (offset + (unsigned)bytes + 7) & ~7u;
    st->tex.base[0] = c->texture_offset + offset;
    return 0;
}

/* The hooks need the driver context, which does not exist yet when the
 * constructor reaches gpuhist_trident_span_init: the first pipeline run
 * installs them (a texture changed before it had no residency to invalidate). */
static void install_texture_hooks(GLcontext *ctx)
{
    struct gpuhist_trident_textures *c = &TRIDENT_CONTEXT(ctx)->gpuhist_tex;
    (void)c;
    if (ctx->Driver.DeleteTexture == hook_deletetexture) return;
    /* Mesa's store runs first; the hooks only mark residency stale. */
    saved_teximage2d = ctx->Driver.TexImage2D; ctx->Driver.TexImage2D = hook_teximage2d;
    saved_texsubimage2d = ctx->Driver.TexSubImage2D; ctx->Driver.TexSubImage2D = hook_texsubimage2d;
    saved_copyteximage2d = ctx->Driver.CopyTexImage2D; ctx->Driver.CopyTexImage2D = hook_copyteximage2d;
    saved_copytexsubimage2d = ctx->Driver.CopyTexSubImage2D;
    ctx->Driver.CopyTexSubImage2D = hook_copytexsubimage2d;
    saved_deletetexture = ctx->Driver.DeleteTexture; ctx->Driver.DeleteTexture = hook_deletetexture;
}

void gpuhist_trident_span_init(GLcontext *ctx)
{
    /* fx-tridentxp round 8 (mexts: on tridicdf.dll: GL_ARB_multitexture, GL_MAX_TEXTURE_UNITS_ARB = 2): the XP engine
     * has the vendor's second texture unit, so the XP chips report two units where upstream's constructor set one
     * (its "Permedia 3" placeholder); the Blade engine keeps one (its ICD offers no multitexture). Upstream's TEX1 vertex
     * emitter reads tmu_source[1], which its constructor leaves zero (unit 0's coordinates): unit 1 is source 1. */
    {
        const tridentContextPtr t = TRIDENT_CONTEXT(ctx);
        const TRIDENTDRIPtr d = t && t->driScreen ? t->driScreen->pDevPriv : NULL;
        if (t) { t->tmu_source[0] = 0; t->tmu_source[1] = 1; }
        /* upstream's tridentDDInitExtensions enables nothing, so the extension (and with it the unit queries and
         * the GL 1.3 version) is enabled here for the XP only, as the XP ICD lists it */
        if (d && gpuhist_trident_xp_device(d->deviceID)) {
            ctx->Const.MaxTextureUnits = 2;
            ctx->Extensions.ARB_multitexture = GL_TRUE;
        }
    }
    /* round 4: glClear with the engines' fills where the vendors use them (trident_probe.c) */
    ctx->Driver.Clear = gpuhist_trident_clear;
    ctx->Driver.ReadPixels = _swrast_ReadPixels;
    ctx->Driver.DrawPixels = _swrast_DrawPixels;
    ctx->Driver.CopyPixels = _swrast_CopyPixels;
    ctx->Driver.Bitmap = _swrast_Bitmap;
    ctx->Driver.Accum = _swrast_Accum;
}

/* fx-tridentxp round 3: the GL state the Blade XP record expresses (trident_xp.h): Z test/write/function,
 * blending with one factor pair for colour and alpha and the ADD equation, alpha test, per-vertex fog (tnl
 * blend factors, C:fog/C:fog2/C:fogexp2). Anything else (textures, stencil, logic op, stipple, per-fragment
 * fog) is -EOPNOTSUPP: Mesa's software path draws. */
static uint32_t float_bits(GLfloat f) { uint32_t b; memcpy(&b, &f, 4); return b; }
static int xp_factor(GLenum f, unsigned *out)
{
    static const GLenum gl[11] = {GL_ZERO, GL_ONE, GL_SRC_COLOR, GL_ONE_MINUS_SRC_COLOR, GL_SRC_ALPHA,
        GL_ONE_MINUS_SRC_ALPHA, GL_DST_ALPHA, GL_ONE_MINUS_DST_ALPHA, GL_DST_COLOR, GL_ONE_MINUS_DST_COLOR,
        GL_SRC_ALPHA_SATURATE};
    for (unsigned i = 0; i < 11; ++i) if (gl[i] == f) { *out = i; return 0; }
    return -EOPNOTSUPP;
}
/* fx-tridentxp round 5: the GL texture state the XP texture unit expresses (trident_xp.h): unit 0, 2D, complete,
 * BaseLevel 0, no border, power-of-two sides up to 256, GL_REPEAT on S and T (the vendor programs no wrap field),
 * MODULATE / DECAL (RGB, RGBA) / REPLACE (not ALPHA), default LOD clamps and bias, and for a mipmap filter the full
 * chain. The texel format follows the vendor's choice per internal format (tex: captures): RGBA 4444 (RGB5_A1:
 * 1555), RGB 565, ALPHA A8, LUMINANCE L8, LUMINANCE_ALPHA A8L8, INTENSITY I8. Round 6: GL_CLAMP on either axis
 * (0x2d00 bits 1 and 4, which the vendor programs; GL_CLAMP_TO_EDGE and GL_MIRRORED_REPEAT it does not know) and
 * BLEND on RGBA, RGB and LUMINANCE with the environment colour in the vendor's encoding for the screen depth.
 * Round 7 (strings, wrap:, geterror captures): the XP ICD reports OpenGL 1.2.1 yet answers GL_INVALID_ENUM to
 * GL_CLAMP_TO_EDGE and GL_MIRRORED_REPEAT (its wrap stays GL_REPEAT), so the vendor never programs them: Mesa draws
 * them. BLEND on ALPHA as MODULATE (the same GL result), on LUMINANCE_ALPHA and INTENSITY with the vendor's words
 * where the alpha result is unobservable. */
static int xp_wrap(GLenum w, unsigned *clamp)
{
    *clamp = w == GL_CLAMP;
    return w == GL_REPEAT || w == GL_CLAMP ? 0 : -EOPNOTSUPP;
}
static uint32_t xp_env_colour(const GLfloat c[4], unsigned cpp)
{
    unsigned q[4];
    for (unsigned i = 0; i < 4; ++i) {
        const GLfloat f = c[i] < 0 ? 0 : c[i] > 1 ? 1 : c[i];
        const float max = cpp == 4 || i == 3 ? 255.f : i == 1 ? 63.f : 31.f;
        /* texenvcolor: (0.1, 0.9, 0.33, 0.6) -> 0x9903390a / 0x991ae654. Round 8 (u01envcol_blend32: 0.3 -> 0x4c): the
         * ICD rounds the binary32 product to nearest with ties to even, where this glue rounded ties up until round 8 */
        const float p = f * max;
        unsigned r = (unsigned)p;
        const float frac = p - (float)r;
        if (frac > .5f || (frac == .5f && (r & 1u))) ++r;
        q[i] = r;
    }
    return q[3] << 24 | q[0] << 16 | q[1] << 8 | q[2];
}
/* Round 8: unit `unit` (0 or 1) of the XP's two (GL_ARB_multitexture), each with the unit-0 rules of rounds 5-7. Unit 1
 * adds the vendor's own limits (texdef:1 captures): its GL_TEXTURE_ENV_COLOR is never programmed (0x2d2c carries unit
 * 0's colour), so its BLEND is sent only with a colour equal to unit 0's; the GL_NEAREST-minify / GL_LINEAR-magnify
 * pair without mipmaps, for which the ICD also sets minify-linear bits in both units (gpuhist_trident_xp_filter_quirk),
 * is sent as the vendor sends it (round 9, lead decision 2). Round 9 (lead decision 3): `stage` 0 for unit 1 enabled
 * alone, which the ICD programs as the first stage (its texture, its coordinates); stage 1 is unit 1 beside unit 0. */
static int xp_texture_state(GLcontext *ctx, unsigned unit, unsigned stage, struct gpuhist_trident_xp_texture *x)
{
    const struct gl_texture_unit *u = &ctx->Texture.Unit[unit];
    const struct gl_texture_object *o = u->_Current;
    const struct gl_texture_image *img = o ? o->Image[0][0] : NULL;
    unsigned lw, lh;
    memset(x, 0, sizeof(*x));
    if (unit > 1 || u->_ReallyEnabled != TEXTURE_2D_BIT || !o || !img ||
        o->Target != GL_TEXTURE_2D || !o->Complete || o->BaseLevel || img->Border || img->IsCompressed ||
        !img->Data || !img->FetchTexelc || !pow2_size(img->Width, &lw) || !pow2_size(img->Height, &lh) ||
        xp_wrap(o->WrapS, &x->clamp_s) || xp_wrap(o->WrapT, &x->clamp_t) || o->MinLod > 0 || o->LodBias != 0 ||
        u->LodBias != 0 ||
        (o->MagFilter != GL_NEAREST && o->MagFilter != GL_LINEAR) || o->CompareFlag || o->CompareMode != GL_NONE)
        return -EOPNOTSUPP;
    switch (img->_BaseFormat) {
    case GL_RGBA: x->format = img->InternalFormat == GL_RGB5_A1 ? TRIDENT_XP_TEX_ARGB1555 : TRIDENT_XP_TEX_ARGB4444; break;
    case GL_RGB: x->format = TRIDENT_XP_TEX_RGB565; break;
    case GL_ALPHA: x->format = TRIDENT_XP_TEX_A8; break;
    case GL_LUMINANCE: x->format = TRIDENT_XP_TEX_L8; break;
    case GL_LUMINANCE_ALPHA: x->format = TRIDENT_XP_TEX_AL88; break;
    case GL_INTENSITY: x->format = TRIDENT_XP_TEX_I8; break;
    default: return -EOPNOTSUPP;
    }
    switch (u->EnvMode) {
    case GL_MODULATE: x->env = TRIDENT_XP_ENV_MODULATE; break;
    case GL_DECAL:
        if (img->_BaseFormat != GL_RGB && img->_BaseFormat != GL_RGBA) return -EOPNOTSUPP;
        x->env = TRIDENT_XP_ENV_DECAL; break;
    case GL_REPLACE:
        if (img->_BaseFormat == GL_ALPHA) return -EOPNOTSUPP;   /* the vendor word keeps the fragment alpha */
        x->env = TRIDENT_XP_ENV_REPLACE; break;
    case GL_BLEND:
        if (img->_BaseFormat == GL_ALPHA) {
            /* round 7: OpenGL 1.1 table 3.18 gives BLEND on ALPHA as C = Cf, A = Af At, which is MODULATE on ALPHA:
             * the vendor's own MODULATE A8 record (its A8 BLEND word reads the A8 texel's undefined colour) */
            x->env = TRIDENT_XP_ENV_MODULATE; break;
        }
        if (img->_BaseFormat == GL_LUMINANCE_ALPHA || img->_BaseFormat == GL_INTENSITY) {
            /* round 7: the vendor's A8L8 and I8 BLEND words give GL's colour but keep the fragment alpha where table
             * 3.18 takes Af At (LUMINANCE_ALPHA) or the intensity blend (INTENSITY): sent only where nothing reads
             * the alpha result (no alpha test, no source-alpha blend factor, no stored alpha); Mesa otherwise */
            const GLenum f[2] = {ctx->Color.BlendSrcRGB, ctx->Color.BlendDstRGB};
            int reads = ctx->Color.AlphaEnabled || !ctx->DrawBuffer || ctx->DrawBuffer->Visual.alphaBits;
            for (unsigned i = 0; ctx->Color.BlendEnabled && i < 2; ++i)
                reads |= f[i] == GL_SRC_ALPHA || f[i] == GL_ONE_MINUS_SRC_ALPHA || f[i] == GL_SRC_ALPHA_SATURATE;
            if (reads) return -EOPNOTSUPP;
        } else if (img->_BaseFormat != GL_RGBA && img->_BaseFormat != GL_RGB && img->_BaseFormat != GL_LUMINANCE)
            return -EOPNOTSUPP;
        x->env = TRIDENT_XP_ENV_BLEND; break;
    default: return -EOPNOTSUPP;
    }
    {
        const tridentContextPtr t = TRIDENT_CONTEXT(ctx);
        const unsigned cpp = t && t->tridentScreen && t->tridentScreen->cpp == 4 ? 4 : 2;
        x->env_colour = xp_env_colour(u->EnvColor, cpp);
        /* round 8: unit 1's BLEND reads the colour the vendor writes, unit 0's (0x2d2c) */
        if (stage && x->env == TRIDENT_XP_ENV_BLEND && x->env_colour != xp_env_colour(ctx->Texture.Unit[0].EnvColor, cpp))
            return -EOPNOTSUPP;
        /* round 9: unit 1 alone (stage 0) takes its own colour, as the ICD writes it (0x2d08/0x2d2c, the r9 captures
         * with differing colours per unit: test_trident_vendor.py test_round9_unit1_alone_match_vendor) */
    }
    x->log2_width = lw; x->log2_height = lh;
    x->magnify_linear = o->MagFilter == GL_LINEAR;
    switch (o->MinFilter) {
    case GL_NEAREST: break;
    case GL_LINEAR: x->minify_linear = 1; break;
    case GL_NEAREST_MIPMAP_NEAREST: x->mipmap = TRIDENT_XP_MIP_NEAREST; break;
    case GL_LINEAR_MIPMAP_NEAREST: x->minify_linear = 1; x->mipmap = TRIDENT_XP_MIP_NEAREST; break;
    case GL_NEAREST_MIPMAP_LINEAR: x->mipmap = TRIDENT_XP_MIP_LINEAR; break;
    case GL_LINEAR_MIPMAP_LINEAR: x->minify_linear = 1; x->mipmap = TRIDENT_XP_MIP_LINEAR; break;
    default: return -EOPNOTSUPP;
    }
    const unsigned chain = (lw > lh ? lw : lh) + 1;
    x->levels = x->mipmap ? chain : 1;
    if (o->MaxLod < (GLfloat)(chain - 1)) return -EOPNOTSUPP;
    /* round 9 (lead decision 2): unit 1's GL_NEAREST-minify / GL_LINEAR-magnify pair is sent as the vendor sends it
     * (the builder sets minify-linear in both units, gpuhist_trident_xp_filter_quirk); the engine's behaviour is
     * exact-chip item 28. Round 8 left it to Mesa. */
    for (unsigned l = 1; l < x->levels; ++l) {
        const struct gl_texture_image *li = o->Image[0][l];
        const unsigned want_w = lw > l ? 1u << (lw - l) : 1u, want_h = lh > l ? 1u << (lh - l) : 1u;
        if (o->_MaxLevel < (GLint)l || !li || !li->Data || !li->FetchTexelc || li->Border || li->IsCompressed ||
            li->Width != want_w || li->Height != want_h || li->_BaseFormat != img->_BaseFormat)
            return -EOPNOTSUPP;
    }
    return 0;
}

/* The heap bytes of a texture's levels, each level starting on a 16-byte boundary (the layout the kernel verifier
 * and the chip model accept: any 2-byte aligned base inside the owner's texture surface). */
static unsigned xp_level_offset(const struct gpuhist_trident_xp_texture *x, unsigned level)
{
    const unsigned bpt = gpuhist_trident_xp_texel_bytes(x->format);
    unsigned at = 0;
    for (unsigned l = 0; l < level; ++l) {
        const unsigned w = x->log2_width > l ? 1u << (x->log2_width - l) : 1u,
                       h = x->log2_height > l ? 1u << (x->log2_height - l) : 1u;
        at += (w * h * bpt + 15u) & ~15u;
    }
    return at;
}

/* One texture object resident (round 5's body, round 8: per unit). *reset is set when the heap was emptied to make
 * room (every other resident texture, including the other unit's, then has to be placed again). */
static int xp_resident_object(struct trident_context *t, struct gl_texture_object *o, struct gpuhist_trident_xp_texture *x,
                              unsigned *reset)
{
    struct gpuhist_trident_cpu_access *c = &t->gpuhist_cpu;
    struct gpuhist_trident_textures *r = &t->gpuhist_tex;
    GLcontext *ctx = t->glCtx;
    if (!ctx || !o || !c->texture_bytes || !c->begin || !c->end || c->error || (c->texture_offset & 15))
        return -EOPNOTSUPP;
    const unsigned bytes = xp_level_offset(x, x->levels);
    if (bytes > c->texture_bytes ||
        (uint64_t)c->texture_offset + c->texture_bytes + 4096 > (uint64_t)t->driScreen->fbSize)
        return -EOPNOTSUPP;
    struct gpuhist_trident_texture_slot *slot = NULL;
    for (unsigned i = 0; i < GPUHIST_TRIDENT_TEXTURE_SLOTS; ++i)
        if (r->slot[i].object == o && r->slot[i].version == r->version) slot = &r->slot[i];
    unsigned offset;
    if (slot) offset = slot->offset;
    else {
        /* not resident (or stale): begin() proves every earlier copied command complete, so reusing heap space
         * cannot race the engine (the same discipline as the Blade residency) */
        if (!begin(ctx)) return -EOPNOTSUPP;
        unsigned free_slot = GPUHIST_TRIDENT_TEXTURE_SLOTS;
        for (unsigned i = 0; i < GPUHIST_TRIDENT_TEXTURE_SLOTS; ++i)
            if (r->slot[i].object == o) free_slot = i;
        if (free_slot == GPUHIST_TRIDENT_TEXTURE_SLOTS)
            for (unsigned i = 0; i < GPUHIST_TRIDENT_TEXTURE_SLOTS; ++i)
                if (!r->slot[i].object) { free_slot = i; break; }
        if (free_slot == GPUHIST_TRIDENT_TEXTURE_SLOTS || r->used + bytes > c->texture_bytes) {
            memset(r->slot, 0, sizeof(r->slot));
            r->used = 0; free_slot = 0;
            *reset = 1;
        }
        offset = r->used;
        const unsigned bpt = gpuhist_trident_xp_texel_bytes(x->format);
        for (unsigned l = 0; l < x->levels; ++l) {
            const struct gl_texture_image *img = o->Image[0][l];
            unsigned char *base = (unsigned char *)t->driScreen->pFB + c->texture_offset + offset + xp_level_offset(x, l);
            /* the vendor's packing (tex: texels notes): row-major, width x bytes per texel per row, truncated */
            for (unsigned y = 0; y < (unsigned)img->Height; ++y) for (unsigned xx = 0; xx < (unsigned)img->Width; ++xx) {
                GLchan tc[4];
                img->FetchTexelc(img, (GLint)xx, (GLint)y, 0, tc);
                const unsigned R = tc[RCOMP], G = tc[GCOMP], B = tc[BCOMP], A = tc[ACOMP];
                uint32_t v;
                switch (x->format) {
                case TRIDENT_XP_TEX_ARGB4444: v = (A >> 4) << 12 | (R >> 4) << 8 | (G >> 4) << 4 | B >> 4; break;
                case TRIDENT_XP_TEX_RGB565: v = (R >> 3) << 11 | (G >> 2) << 5 | B >> 3; break;
                case TRIDENT_XP_TEX_ARGB1555: v = (A >> 7) << 15 | (R >> 3) << 10 | (G >> 3) << 5 | B >> 3; break;
                case TRIDENT_XP_TEX_A8: v = A; break;
                case TRIDENT_XP_TEX_AL88: v = A << 8 | R; break;
                default: v = R; break;   /* L8, I8 */
                }
                unsigned char *at = base + ((size_t)y * (unsigned)img->Width + xx) * bpt;
                at[0] = (unsigned char)v;
                if (bpt == 2) at[1] = (unsigned char)(v >> 8);
            }
        }
        end(ctx);
        r->slot[free_slot] = (struct gpuhist_trident_texture_slot){o, r->version, offset};
        r->used = (offset + bytes + 15u) & ~15u;
    }
    for (unsigned l = 0; l < GPUHIST_TRIDENT_XP_TEX_LEVELS; ++l)
        x->base[l] = l < x->levels ? c->texture_offset + offset + xp_level_offset(x, l) : 0;
    return 0;
}

int gpuhist_trident_xp_texture_resident(struct trident_context *t, struct gpuhist_trident_xp_state *st)
{
    GLcontext *ctx = t ? t->glCtx : NULL;
    if (!ctx || !st || !st->texture || (st->texture1 && ctx->Const.MaxTextureUnits < 2)) return -EOPNOTSUPP;
    /* round 9: unit 1 enabled alone is the first stage (its texture in unit 0's blocks) */
    const unsigned first = (ctx->Texture._EnabledUnits & 3u) == 2u ? 1u : 0u;
    struct gl_texture_object *o0 = ctx->Texture.Unit[first]._Current,
                             *o1 = st->texture1 ? ctx->Texture.Unit[1]._Current : NULL;
    unsigned reset = 0;
    int e = xp_resident_object(t, o0, &st->tex, &reset);
    if (e || !st->texture1) return e;
    /* round 8: both units' textures at once; placing unit 1 may have emptied the heap, then unit 0 is placed again
     * (after unit 1); if that empties it once more the two do not fit together and Mesa draws */
    reset = 0;
    e = xp_resident_object(t, o1, &st->tex1, &reset);
    if (e || !reset) return e;   /* the same object on both units is found resident: no reset */
    reset = 0;
    e = xp_resident_object(t, o0, &st->tex, &reset);
    return e ? e : reset ? -EOPNOTSUPP : 0;
}

int gpuhist_trident_xp_scene_state(struct trident_context *t, struct gpuhist_trident_xp_state *st)
{
    GLcontext *ctx = t ? t->glCtx : NULL;
    if (!ctx || !st) return -EINVAL;
    memset(st, 0, sizeof(*st));
    /* round 4: polygon stipple is the caller's (triangles: 0x2c04 bit 12 with the table record) */
    if (ctx->Stencil.Enabled || ctx->Color.ColorLogicOpEnabled) return -EOPNOTSUPP;
    /* round 5: texture unit 0 as the vendor's XP texture blocks express it (the levels' bases come from
     * gpuhist_trident_xp_texture_resident at draw time). Round 8: and unit 1 beside it (GL_ARB_multitexture, the
     * vendor's second unit). Round 9 (lead decision 3): unit 1 alone is the first stage, as the ICD programs it, with
     * its coordinates in the TEX0 vertex slot (the build copy's tridentChooseVertexState and tmu_source[0] = 1, as
     * Mesa 6.5.3's mga driver does). Units 2..7 do not exist on the XP. */
    const GLbitfield units = ctx->Texture._EnabledUnits;
    const unsigned alone1 = (units & 3u) == 2u;
    if (units && (units & ~3u || xp_texture_state(ctx, alone1 ? 1u : 0u, 0, &st->tex) ||
                  ((units & 3u) == 3u && xp_texture_state(ctx, 1, 1, &st->tex1))))
        return -EOPNOTSUPP;
    st->texture = units ? 1u : 0u;
    st->texture1 = (units & 3u) == 3u ? 1u : 0u;
    if (ctx->Fog.Enabled) {
        /* the vertex carries the factor only when tnl computes blend factors; GL_LINEAR with End == Start has
         * no finite vendor scale */
        if (!TNL_CONTEXT(ctx)->_DoVertexFog || ctx->VertexProgram._Current || ctx->FragmentProgram._Current ||
            (ctx->Fog.Mode == GL_LINEAR && ctx->Fog.End == ctx->Fog.Start)) return -EOPNOTSUPP;
        uint32_t argb = 0;
        static const unsigned shift[4] = {16, 8, 0, 24};   /* R, G, B, A of Fog.Color into ARGB (C:fog2) */
        for (unsigned q = 0; q < 4; ++q) {
            GLfloat c = ctx->Fog.Color[q];
            c = c < 0 ? 0 : c > 1 ? 1 : c;
            argb |= (uint32_t)(c * 255.f + .5f) << shift[q];
        }
        st->fog = 1;
        st->fog_colour = argb;
        st->fog_start = float_bits(ctx->Fog.Start);
        st->fog_scale = ctx->Fog.Mode == GL_LINEAR ? float_bits(1.f / (ctx->Fog.End - ctx->Fog.Start)) : 0;
    }
    if (ctx->Depth.Test) {
        if (!ctx->DrawBuffer || !ctx->DrawBuffer->Visual.depthBits) return -EOPNOTSUPP;
        st->z_test = 1;
        st->z_write = ctx->Depth.Mask ? 1 : 0;
        st->z_function = ctx->Depth.Func - GL_NEVER;
    }
    if (ctx->Color.BlendEnabled) {
        if (ctx->Color.BlendSrcRGB != ctx->Color.BlendSrcA || ctx->Color.BlendDstRGB != ctx->Color.BlendDstA ||
            ctx->Color.BlendEquationRGB != GL_FUNC_ADD || ctx->Color.BlendEquationA != GL_FUNC_ADD ||
            xp_factor(ctx->Color.BlendSrcRGB, &st->src_factor) || xp_factor(ctx->Color.BlendDstRGB, &st->dst_factor))
            return -EOPNOTSUPP;
        /* GL 1.1 source/destination factor rules, as the builder (and the kernel verifier) enforce them */
        if (st->src_factor == TRIDENT_XP_BF_SRC_COLOR || st->src_factor == TRIDENT_XP_BF_ONE_MINUS_SRC_COLOR ||
            st->dst_factor == TRIDENT_XP_BF_DST_COLOR || st->dst_factor == TRIDENT_XP_BF_ONE_MINUS_DST_COLOR ||
            st->dst_factor == TRIDENT_XP_BF_SRC_ALPHA_SATURATE) return -EOPNOTSUPP;
        st->blend = 1;
    }
    if (ctx->Color.AlphaEnabled) {
        GLfloat ref = ctx->Color.AlphaRef < 0 ? 0 : ctx->Color.AlphaRef > 1 ? 1 : ctx->Color.AlphaRef;
        st->alpha_test = 1;
        st->alpha_function = ctx->Color.AlphaFunc - GL_NEVER;
        st->alpha_reference = (uint8_t)(ref * 255.f + .5f);
    }
    return 0;
}

void gpuhist_trident_select_pipeline(GLcontext *ctx)
{
    tridentContextPtr t = TRIDENT_CONTEXT(ctx);
    install_texture_hooks(ctx);
    struct vertex_buffer *vb = &TNL_CONTEXT(ctx)->vb;
    /* Preserve Mesa's complete swsetup path for state absent from the original
     * hardware driver. In particular texture images stay in Mesa's own store. */
    TRIDENTDRIPtr device = t->driScreen ? t->driScreen->pDevPriv : NULL;
    /* i1 expresses Z, alpha test, blending and texture unit 0 in its documented
     * scene grammar; every other state, and XP, keeps Mesa's software path. */
    int i1 = device && gpuhist_trident_blade_device(device->deviceID);
    /* fx-tridentxp round 3: the XP engine's scene records go to a production sink that carries command-DMA
     * words (trident_gl.c); the host probes' MMIO record keeps plain colour only. */
    const struct gpuhist_trident_capture *sink = t->tridentScreen ? (const void *)t->tridentScreen->mmio.map : NULL;
    int xp_dma = device && gpuhist_trident_xp_device(device->deviceID) && sink && sink->words;
    struct gpuhist_trident_i1_state scene;
    struct gpuhist_trident_xp_state xp_st;
    int software = i1 ? gpuhist_trident_scene_state(t, &scene, NULL, NULL) != 0 :
        xp_dma ? gpuhist_trident_xp_scene_state(t, &xp_st) != 0 :
        (ctx->Texture._EnabledUnits || ctx->Depth.Test ||
         ctx->Color.BlendEnabled || ctx->Color.AlphaEnabled);
    /* round 3: fog on the XP engine (vendor fog dword, checked by gpuhist_trident_xp_scene_state) and on the
     * Blade engine untextured (the vendor ICD's CPU fog of the vertex colours) */
    const int fog_ok = !ctx->Fog.Enabled || xp_dma ||
        (i1 && !ctx->Texture._EnabledUnits && TNL_CONTEXT(ctx)->_DoVertexFog && !ctx->VertexProgram._Current &&
         !ctx->FragmentProgram._Current);
    /* round 4: XP polygon stipple (the vendor's table 3, pstip:); the Blade ICD draws no stippled polygon */
    software = software ||
        ctx->Stencil.Enabled ||
        !fog_ok || ctx->Color.ColorLogicOpEnabled ||
        (ctx->Polygon.StippleFlag && !xp_dma) || ctx->Polygon.CullFlag || ctx->Scissor.Enabled ||
        ctx->RenderMode != GL_RENDER ||
        /* round 4: line stipple/width and point size are decided per primitive below */
        (ctx->_TriangleCaps & ~(DD_FLATSHADE | DD_TRI_TWOSTENCIL | DD_LINE_STIPPLE | DD_LINE_WIDTH | DD_POINT_SIZE |
                                DD_POINT_ATTEN | (xp_dma ? DD_TRI_STIPPLE : 0))) ||
        ctx->Color.ColorMask[0] != 0xff || ctx->Color.ColorMask[1] != 0xff ||
        ctx->Color.ColorMask[2] != 0xff || ctx->Color.ColorMask[3] != 0xff ||
        !ctx->DrawBuffer || ctx->DrawBuffer->_NumColorDrawBuffers[0] != 1 ||
        /* round 9: the engine renders R5G6B5; the front plane of a 5:5:5 desktop is drawn by the CPU spans */
        (front_x1r5g5b5 && (ctx->DrawBuffer->_ColorDrawBufferMask[0] & BUFFER_BIT_FRONT_LEFT));
    __DRIdrawablePrivate *d = t->driDrawable;
    tridentScreenPtr s = t->tridentScreen;
    TRIDENTDRIPtr record = t->driScreen->pDevPriv;
    if (!record || (!gpuhist_trident_blade_device(record->deviceID) && record->deviceID != 0x9910 && !xp_dma))
        software = 1;
    /* round 3: a window drawable of the production loader is one rectangle at the origin of its planes */
    if (!d || d->x || d->y || d->w <= 0 || d->h <= 0 || d->w > (int)s->width || d->h > (int)s->height ||
        d->numClipRects != 1 || !d->pClipRects || d->pClipRects[0].x1 ||
        d->pClipRects[0].y1 || d->pClipRects[0].x2 != d->w ||
        d->pClipRects[0].y2 != d->h) software = 1;
    /* round 3: one-pixel lines and points are the XP engine's vendor words (C:lines, C:points). Round 4: the Blade
     * engine's RE lines and points (untextured), wide lines as the vendors draw them (one record per minor
     * offset, up to GPUHIST_TRIDENT_LINE_WIDTH_MAX) and stippled lines on both engines; smooth, attenuated,
     * sprite and wider-than-one-pixel points stay on Mesa's software path. */
    const unsigned line_width = (unsigned)(ctx->Line._Width + .5f);
    /* round 5: textured lines and points stay Mesa's on the XP engine (its texture unit is admitted on triangles).
     * Round 6 (tline:, tpoint:, ps: captures): the Blade engine's RE draws them textured, and points up to
     * GPUHIST_TRIDENT_LINE_WIDTH_MAX pixels wide (one record per column). Round 7 (tline:, tpoint:, ps:N,point: on
     * tridicdf.dll): the XP engine too, textured, and points up to 8 pixels as the vendor's grid of one-pixel points. */
    const int engine_prims = xp_dma || i1;
    const unsigned point_size = (unsigned)(ctx->Point._Size + .5f);
    const int xp_lines = engine_prims && line_width >= 1 && line_width <= GPUHIST_TRIDENT_LINE_WIDTH_MAX &&
        !ctx->Line.SmoothFlag;
    const int xp_points = engine_prims && !ctx->Point.SmoothFlag && !ctx->Point._Attenuated &&
        !ctx->Point.PointSprite && point_size >= 1 &&
        point_size <= (i1 ? GPUHIST_TRIDENT_LINE_WIDTH_MAX : GPUHIST_TRIDENT_XP_POINT_SIZE_MAX);
    for (unsigned i = 0; i < vb->PrimitiveCount; ++i)
        if (((vb->Primitive[i].mode & PRIM_MODE_MASK) == GL_POINTS && !xp_points) ||
            ((vb->Primitive[i].mode & PRIM_MODE_MASK) >= GL_LINES &&
             (vb->Primitive[i].mode & PRIM_MODE_MASK) <= GL_LINE_STRIP && !xp_lines) ||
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
                if (!dst || !src) continue;
                if (front.x555) {   /* round 9: the kernel's conversion (R5G6B5 back -> X1R5G5B5 screen) */
                    unsigned char rgba[4];
                    load(&back, src, rgba);
                    store(&front, dst, rgba, 4);
                } else memmove(dst, src, front.cpp);
            }
    end(ctx);
    if (error) refuse(ctx, error);
}
