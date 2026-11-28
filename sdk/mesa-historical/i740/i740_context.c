/* SPDX-License-Identifier: MIT
 * CiukiOS addition: the Intel740 renderer in Mesa 6.5.3. See i740_context.h
 * and PATCHES.md. */
#include "glheader.h"
#include "context.h"
#include "macros.h"
#include "colormac.h"
#include "imports.h"
#include "texformat.h"
#include "texstore.h"
#include "teximage.h"
#include "texobj.h"
#include "framebuffer.h"
#include "swrast/swrast.h"
#include "swrast_setup/swrast_setup.h"
#include "vbo/vbo.h"
#include "tnl/tnl.h"
#include "tnl/t_context.h"
#include "tnl/t_pipeline.h"
#include "tnl/t_vertex.h"
#include "drivers/common/driverfuncs.h"
#include "i740_context.h"
#include "i740_hw.h"

#define I740_STREAM_DWORDS 8192u
#define I740_STREAM_SLACK 512u          /* the largest single instruction we emit */
#define I740_TEX_ALIGN 256u
#define I740_MAX_LEVELS 11u

struct i740_texture {
    GLboolean dirty;
    GLuint generation;                  /* resident when it equals the heap's */
    unsigned format, layout, levels, log2_long, log2_short;
    uint32_t offset[I740_MAX_LEVELS];
    uint32_t bytes;
};

struct i740_context {
    GLcontext *gl;
    struct i740_target target;
    struct i740_transport transport;
    uint32_t stream[I740_STREAM_DWORDS];
    struct i740_emit emit;
    uint16_t hw[I740_NREGS];            /* registers as the stream last left them */
    GLboolean hw_known, buffers_sent;
    uint32_t colour_offset;
    uint32_t heap_next;                 /* bump allocator over the texture range */
    GLuint heap_generation;             /* starts at 1; a reset evicts every texture */
    GLfloat hw_viewport[16];
    struct tnl_attr_map attrs[8];
    GLuint attr_count, vertex_dwords;
    GLboolean fallback;
    GLuint fallback_reasons;
    GLenum render_prim;
    struct i740_texture *bound;
    struct i740_stats stats;
};

#define I740_CONTEXT(ctx) ((struct i740_context *)(ctx)->DriverCtx)

/* ------------------------------------------------------------------ */
/* stream                                                             */
/* ------------------------------------------------------------------ */
static void flush_stream(struct i740_context *c)
{
    int e;
    if (!c->emit.n) return;
    if (c->emit.overflow) {
        c->stats.error = -1;
        _mesa_error(c->gl, GL_OUT_OF_MEMORY, "i740 stream overflow");
    } else {
        e = c->transport.submit(c->transport.ctx, c->stream, c->emit.n);
        if (e) {
            c->stats.error = e;
            _mesa_error(c->gl, GL_INVALID_OPERATION, "i740 stream refused (%d)", e);
        } else {
            c->stats.streams++;
            c->stats.dwords += c->emit.n;
        }
    }
    i740_emit_init(&c->emit, c->stream, I740_STREAM_DWORDS);
}

/* Room for `dwords` more; a new stream inherits the kernel's verified state. */
static void make_room(struct i740_context *c, unsigned dwords)
{
    if (c->emit.n + dwords + I740_STREAM_SLACK > I740_STREAM_DWORDS) flush_stream(c);
}

/* ------------------------------------------------------------------ */
/* state                                                              */
/* ------------------------------------------------------------------ */
static unsigned cmp_func(GLenum f)
{
    switch (f) {
    case GL_NEVER: return I740_CMP_NEVER; case GL_LESS: return I740_CMP_LESS;
    case GL_EQUAL: return I740_CMP_EQUAL; case GL_LEQUAL: return I740_CMP_LEQUAL;
    case GL_GREATER: return I740_CMP_GREATER; case GL_NOTEQUAL: return I740_CMP_NOTEQUAL;
    case GL_GEQUAL: return I740_CMP_GEQUAL; default: return I740_CMP_ALWAYS;
    }
}
/* With no destination alpha the vendor driver substitutes DST_ALPHA by ONE and
 * ONE_MINUS_DST_ALPHA / SRC_ALPHA_SATURATE by ZERO (docs: State registers). */
static unsigned blend_factor(GLenum f)
{
    switch (f) {
    case GL_ZERO: return I740_BF_ZERO; case GL_ONE: return I740_BF_ONE;
    case GL_SRC_COLOR: return I740_BF_SRCCOLOR; case GL_ONE_MINUS_SRC_COLOR: return I740_BF_INVSRCCOLOR;
    case GL_SRC_ALPHA: return I740_BF_SRCALPHA; case GL_ONE_MINUS_SRC_ALPHA: return I740_BF_INVSRCALPHA;
    case GL_DST_ALPHA: return I740_BF_ONE; case GL_ONE_MINUS_DST_ALPHA: return I740_BF_ZERO;
    case GL_DST_COLOR: return I740_BF_DSTCOLOR; case GL_ONE_MINUS_DST_COLOR: return I740_BF_INVDSTCOLOR;
    case GL_SRC_ALPHA_SATURATE: return I740_BF_ZERO;
    default: return 0;
    }
}

enum {
    FB_TEXTURE = 1, FB_BLEND = 2, FB_STATE = 4, FB_DRAWBUFFER = 8, FB_TEXFORMAT = 16
};

static void set_fallback(struct i740_context *c, GLuint reasons);

/* Computes every register from the GL state; returns the fallback reasons. */
static GLuint compute_registers(struct i740_context *c, uint16_t *r)
{
    GLcontext *ctx = c->gl;
    GLuint fb = 0;
    memcpy(r, i740_default_regs, sizeof(i740_default_regs));
    r[I740_R_DITHER] = ctx->Color.DitherFlag ? 0x000f : 0;
    if (ctx->Depth.Test) {
        r[I740_R_ZTEST] = 1;
        r[I740_R_ZMODE] = ctx->Depth.Mask ? 3 : 2;
        r[I740_R_ZFUNC] = (uint16_t)cmp_func(ctx->Depth.Func);
    }
    if (ctx->Color.AlphaEnabled) {
        GLubyte ref;
        r[I740_R_ATEST] = 1;
        r[I740_R_AFUNC] = (uint16_t)cmp_func(ctx->Color.AlphaFunc);
        CLAMPED_FLOAT_TO_UBYTE(ref, ctx->Color.AlphaRef);
        r[I740_R_AREF] = ref;
    }
    if (ctx->Color.BlendEnabled) {
        unsigned s = blend_factor(ctx->Color.BlendSrcRGB), d = blend_factor(ctx->Color.BlendDstRGB);
        if (!s || !d || ctx->Color.BlendEquationRGB != GL_FUNC_ADD ||
            ctx->Color.BlendSrcRGB != ctx->Color.BlendSrcA || ctx->Color.BlendDstRGB != ctx->Color.BlendDstA)
            fb |= FB_BLEND;
        r[I740_R_BLEND] = 1;
        r[I740_R_SRCBLEND] = (uint16_t)(s ? s : I740_BF_ONE);
        r[I740_R_DSTBLEND] = (uint16_t)(d ? d : I740_BF_ZERO);
    }
    if (ctx->Fog.Enabled) r[I740_R_FOG] = 1;
    if (ctx->Polygon.StippleFlag) r[I740_R_STIPPLE] = 1;
    if (ctx->Texture._EnabledUnits) {
        const struct gl_texture_unit *u = &ctx->Texture.Unit[0];
        const struct gl_texture_object *t = u->_Current;
        if ((ctx->Texture._EnabledUnits & ~1u) || u->_ReallyEnabled != TEXTURE_2D_BIT || !t)
            fb |= FB_TEXTURE;
        else {
            GLenum mn = t->MinFilter;
            r[I740_R_TEXTURE] = 1;
            r[I740_R_ADDRU] = t->WrapS == GL_REPEAT ? I740_ADDR_WRAP : I740_ADDR_CLAMP;
            r[I740_R_ADDRV] = t->WrapT == GL_REPEAT ? I740_ADDR_WRAP : I740_ADDR_CLAMP;
            r[I740_R_MAGF] = t->MagFilter == GL_LINEAR ? I740_FILT_LINEAR : I740_FILT_NEAREST;
            r[I740_R_MINF] = mn == GL_NEAREST ? I740_FILT_NEAREST : mn == GL_LINEAR ? I740_FILT_LINEAR :
                             (mn == GL_NEAREST_MIPMAP_NEAREST || mn == GL_NEAREST_MIPMAP_LINEAR) ? I740_FILT_MIP_NEAREST :
                             I740_FILT_MIP_LINEAR;
            if (mn == GL_NEAREST_MIPMAP_LINEAR || mn == GL_LINEAR_MIPMAP_LINEAR) {
                r[I740_R_MIPMODE] = 0; r[I740_R_MIPAUX] = 0x70;
            }
            if ((t->WrapS != GL_REPEAT && t->WrapS != GL_CLAMP && t->WrapS != GL_CLAMP_TO_EDGE) ||
                (t->WrapT != GL_REPEAT && t->WrapT != GL_CLAMP && t->WrapT != GL_CLAMP_TO_EDGE))
                fb |= FB_TEXTURE;
            switch (u->EnvMode) {
            case GL_MODULATE: r[I740_R_TEXBLEND] = I740_TB_MODULATE; break;
            case GL_DECAL: r[I740_R_TEXBLEND] = I740_TB_DECAL; break;
            case GL_REPLACE: r[I740_R_TEXBLEND] = I740_TB_REPLACE; break;
            default: fb |= FB_TEXTURE; /* GL_BLEND/ADD: no observed hardware mode */
            }
        }
    }
    /* features the observed grammar has no register for */
    if (ctx->Color.ColorLogicOpEnabled || ctx->Stencil.Enabled || ctx->Line.StippleFlag ||
        ctx->Polygon.FrontMode != GL_FILL || ctx->Polygon.BackMode != GL_FILL ||
        ctx->Light.Model.TwoSide || ctx->Polygon.OffsetFill || ctx->Line.SmoothFlag ||
        ctx->Point.SmoothFlag || ctx->Polygon.SmoothFlag || ctx->Line.Width != 1.0F ||
        ctx->Point._Size != 1.0F || NEED_SECONDARY_COLOR(ctx) ||
        !ctx->Color.ColorMask[RCOMP] || !ctx->Color.ColorMask[GCOMP] || !ctx->Color.ColorMask[BCOMP])
        fb |= FB_STATE;
    if (!ctx->DrawBuffer || ctx->DrawBuffer->_NumColorDrawBuffers[0] != 1 ||
        (ctx->DrawBuffer->_ColorDrawBufferMask[0] != BUFFER_BIT_FRONT_LEFT &&
         ctx->DrawBuffer->_ColorDrawBufferMask[0] != BUFFER_BIT_BACK_LEFT))
        fb |= FB_DRAWBUFFER;
    return fb;
}

static void emit_buffers(struct i740_context *c)
{
    GLcontext *ctx = c->gl;
    uint32_t colour = ctx->DrawBuffer && ctx->DrawBuffer->_ColorDrawBufferMask[0] == BUFFER_BIT_FRONT_LEFT ?
                      c->target.front : c->target.back;
    if (c->buffers_sent && colour == c->colour_offset) return;
    make_room(c, 8);
    i740_emit_colour(&c->emit, colour, c->target.pitch, c->target.height);
    i740_emit_depth(&c->emit, c->target.depth, c->target.pitch);
    c->colour_offset = colour;
    c->buffers_sent = GL_TRUE;
}

static void emit_registers(struct i740_context *c, const uint16_t *r)
{
    make_room(c, I740_NREGS + 4);
    for (unsigned i = 0; i < I740_NREGS; ++i)
        if (!c->hw_known || c->hw[i] != r[i]) i740_emit_reg(&c->emit, i, r[i]);
    memcpy(c->hw, r, sizeof c->hw);
    c->hw_known = GL_TRUE;
}

/* ------------------------------------------------------------------ */
/* textures                                                           */
/* ------------------------------------------------------------------ */
static const struct gl_texture_format *choose_format(GLcontext *ctx, GLint internal, GLenum format, GLenum type)
{
    (void)ctx; (void)format; (void)type;
    switch (internal) {
    case 3: case GL_RGB: case GL_R3_G3_B2: case GL_RGB4: case GL_RGB5: case GL_RGB8: case GL_RGB10:
    case GL_RGB12: case GL_RGB16: case 1: case GL_LUMINANCE: case GL_LUMINANCE4: case GL_LUMINANCE8:
    case GL_LUMINANCE12: case GL_LUMINANCE16:
        return &_mesa_texformat_rgb565;
    default:
        return &_mesa_texformat_argb4444;
    }
}

static struct i740_texture *tex_data(struct gl_texture_object *t)
{
    if (!t->DriverData) t->DriverData = CALLOC_STRUCT(i740_texture);
    if (t->DriverData) ((struct i740_texture *)t->DriverData)->dirty = GL_TRUE;
    return t->DriverData;
}

static void tex_image_2d(GLcontext *ctx, GLenum target, GLint level, GLint internal, GLint w, GLint h,
                         GLint border, GLenum format, GLenum type, const GLvoid *pixels,
                         const struct gl_pixelstore_attrib *packing, struct gl_texture_object *t,
                         struct gl_texture_image *img)
{
    _mesa_store_teximage2d(ctx, target, level, internal, w, h, border, format, type, pixels, packing, t, img);
    tex_data(t);
}
static void tex_sub_image_2d(GLcontext *ctx, GLenum target, GLint level, GLint x, GLint y, GLsizei w,
                             GLsizei h, GLenum format, GLenum type, const GLvoid *pixels,
                             const struct gl_pixelstore_attrib *packing, struct gl_texture_object *t,
                             struct gl_texture_image *img)
{
    _mesa_store_texsubimage2d(ctx, target, level, x, y, w, h, format, type, pixels, packing, t, img);
    tex_data(t);
}
static void delete_texture(GLcontext *ctx, struct gl_texture_object *t)
{
    struct i740_context *c = I740_CONTEXT(ctx);
    if (c && c->bound == t->DriverData) c->bound = NULL;
    if (t->DriverData) { FREE(t->DriverData); t->DriverData = NULL; }
    _mesa_delete_texture_object(ctx, t);
}

static int log2u(unsigned v) { int l = 0; while ((1u << l) < v) ++l; return (1u << l) == v ? l : -1; }

/* Uploads the bound texture in the strip layout; GL_FALSE means fallback. */
static GLboolean validate_texture(struct i740_context *c)
{
    GLcontext *ctx = c->gl;
    struct gl_texture_object *t = ctx->Texture.Unit[0]._Current;
    struct gl_texture_image *base;
    struct i740_texture *d;
    unsigned first, last, bits;
    int lw, lh;
    if (!t || !t->Complete) return GL_FALSE;
    first = t->BaseLevel;
    base = t->Image[0][first];
    if (!base || base->Border) return GL_FALSE;
    lw = log2u(base->Width); lh = log2u(base->Height);
    if (lw < 0 || lh < 0 || lw > 10 || lh > 10) return GL_FALSE;
    if (base->TexFormat != &_mesa_texformat_rgb565 && base->TexFormat != &_mesa_texformat_argb4444) return GL_FALSE;
    d = t->DriverData ? t->DriverData : tex_data(t);
    if (!d) return GL_FALSE;
    if (!d->dirty && d->generation == c->heap_generation) { c->bound = d; return GL_TRUE; }
    last = first;
    if (t->MinFilter != GL_NEAREST && t->MinFilter != GL_LINEAR)
        last = t->_MaxLevel;
    if (last - first + 1 > I740_MAX_LEVELS) last = first + I740_MAX_LEVELS - 1;
    d->format = base->TexFormat == &_mesa_texformat_rgb565 ? I740_TF_RGB565 : I740_TF_ARGB4444;
    d->layout = base->Height > base->Width ? I740_TL_TALL : I740_TL_WIDE;
    d->log2_long = (unsigned)(lw > lh ? lw : lh);
    d->log2_short = (unsigned)(lw > lh ? lh : lw);
    d->levels = last - first + 1;
    bits = i740_format_bits(d->format);
    d->bytes = 0;
    for (unsigned l = 0; l < d->levels; ++l) d->bytes += i740_tex_level_bytes(bits, d->log2_long, d->log2_short, l);
    if (d->bytes > c->target.texture_bytes) return GL_FALSE;
    if (d->generation != c->heap_generation || d->dirty) {
        if (c->heap_next + d->bytes > c->target.texture_bytes) {
            /* the kernel idles each stream: nothing submitted still reads the heap */
            flush_stream(c);
            c->heap_next = 0;
            c->heap_generation++;
        }
        d->offset[0] = c->heap_next;
        c->heap_next = (c->heap_next + d->bytes + I740_TEX_ALIGN - 1u) & ~(I740_TEX_ALIGN - 1u);
    }
    for (unsigned l = 0, at = d->offset[0]; l < d->levels; ++l) {
        struct gl_texture_image *img = t->Image[0][first + l];
        uint32_t size = i740_tex_level_bytes(bits, d->log2_long, d->log2_short, l);
        uint8_t *tmp;
        if (!img || !img->Data) return GL_FALSE;
        d->offset[l] = at;
        tmp = _mesa_calloc(size);
        if (!tmp) return GL_FALSE;
        if (img->RowStride == img->Width) i740_tex_store(d->format, img->Width, img->Height, img->Data, tmp);
        else {
            uint16_t *packed = _mesa_malloc(img->Width * img->Height * 2);
            if (!packed) { _mesa_free(tmp); return GL_FALSE; }
            for (GLuint y = 0; y < img->Height; ++y)
                memcpy(packed + y * img->Width, (uint16_t *)img->Data + y * img->RowStride, img->Width * 2);
            i740_tex_store(d->format, img->Width, img->Height, packed, tmp);
            _mesa_free(packed);
        }
        if (c->transport.upload(c->transport.ctx, at, tmp, size)) { _mesa_free(tmp); return GL_FALSE; }
        c->stats.uploads++;
        _mesa_free(tmp);
        at += size;
    }
    d->dirty = GL_FALSE;
    d->generation = c->heap_generation;
    c->bound = d;
    return GL_TRUE;
}

static void emit_texture(struct i740_context *c)
{
    uint32_t bus[I740_MAX_LEVELS];
    struct i740_texture *d = c->bound;
    for (unsigned l = 0; l < d->levels; ++l) bus[l] = c->target.texture_bus + d->offset[l];
    make_room(c, 4 + d->levels);
    i740_emit_texture(&c->emit, d->levels, d->format, d->layout, d->log2_long, d->log2_short, bus);
}

/* ------------------------------------------------------------------ */
/* vertices and primitives                                            */
/* ------------------------------------------------------------------ */
static void calc_viewport(struct i740_context *c)
{
    GLcontext *ctx = c->gl;
    const GLfloat *v = ctx->Viewport._WindowMap.m;
    GLfloat *m = c->hw_viewport;
    GLfloat depth = ctx->DrawBuffer && ctx->DrawBuffer->_DepthMaxF ? 1.0F / ctx->DrawBuffer->_DepthMaxF : 1.0F / 65535.0F;
    /* window origin bottom-left -> i740 top-left; the vendor raster layer
     * subtracts 1/256 from y (docs: Primitives) */
    m[MAT_SX] = v[MAT_SX];
    m[MAT_TX] = v[MAT_TX];
    m[MAT_SY] = -v[MAT_SY];
    m[MAT_TY] = (GLfloat)c->target.height - v[MAT_TY] - 1.0F / 256.0F;
    m[MAT_SZ] = v[MAT_SZ] * depth;
    m[MAT_TZ] = v[MAT_TZ] * depth;
}

#define ATTR(A, F, O) do { c->attrs[c->attr_count].attrib = (A); c->attrs[c->attr_count].format = (F); \
                           c->attrs[c->attr_count].offset = (O); c->attr_count++; } while (0)
static void choose_vertex_format(struct i740_context *c)
{
    GLcontext *ctx = c->gl;
    TNLcontext *tnl = TNL_CONTEXT(ctx);
    c->attr_count = 0;
    tnl->vb.AttribPtr[VERT_ATTRIB_POS] = tnl->vb.NdcPtr;
    ATTR(_TNL_ATTRIB_POS, EMIT_4F_VIEWPORT, 0);          /* x y z rhw */
    ATTR(_TNL_ATTRIB_COLOR0, EMIT_4UB_4F_BGRA, 0);       /* A R G B */
    ATTR(0, EMIT_PAD, 3);                                /* specular RGB: 0 */
    if (ctx->Fog.Enabled) ATTR(_TNL_ATTRIB_FOG, EMIT_1UB_1F, 0); /* fog factor in specular alpha */
    else ATTR(0, EMIT_PAD, 1);
    if (ctx->Texture._EnabledUnits & 1u) ATTR(_TNL_ATTRIB_TEX0, EMIT_2F, 0);
    else ATTR(0, EMIT_PAD, 8);
    c->vertex_dwords = _tnl_install_attrs(ctx, c->attrs, c->attr_count, c->hw_viewport, 0) / 4u;
}

static uint32_t *vertex_at(struct i740_context *c, GLuint e)
{
    return (uint32_t *)_tnl_get_vertex(c->gl, e);
}
static void copy_vertex(struct i740_context *c, uint32_t *dst, GLuint e)
{
    memcpy(dst, vertex_at(c, e), 32);
    /* EMIT_PAD leaves holes untouched: specular RGB is 0, fog factor 1 when
     * fog is off, u/v 0 when texturing is off */
    dst[5] = c->gl->Fog.Enabled ? (dst[5] & 0xff000000u) : 0xff000000u;
    if (!(c->gl->Texture._EnabledUnits & 1u)) dst[6] = dst[7] = 0;
}

static GLboolean culled(struct i740_context *c, GLuint e0, GLuint e1, GLuint e2)
{
    GLcontext *ctx = c->gl;
    const GLfloat *a = (const GLfloat *)vertex_at(c, e0), *b = (const GLfloat *)vertex_at(c, e1),
                  *d = (const GLfloat *)vertex_at(c, e2);
    GLfloat area = (b[0] - a[0]) * (d[1] - a[1]) - (b[1] - a[1]) * (d[0] - a[0]);
    GLboolean front;
    if (!ctx->Polygon.CullFlag) return GL_FALSE;
    if (ctx->Polygon.CullFaceMode == GL_FRONT_AND_BACK) return GL_TRUE;
    /* y points down on the device: a GL counter-clockwise triangle has area < 0 */
    front = (area < 0.0F) == (ctx->Polygon.FrontFace == GL_CCW);
    return ctx->Polygon.CullFaceMode == GL_FRONT ? front : !front;
}

static void flat_colour(struct i740_context *c, uint32_t *v, unsigned count)
{
    if (c->gl->Light.ShadeModel != GL_FLAT) return;
    for (unsigned i = 0; i + 1 < count; ++i) v[i * 8 + 4] = v[(count - 1) * 8 + 4];
}

static void triangle(GLcontext *ctx, GLuint e0, GLuint e1, GLuint e2)
{
    struct i740_context *c = I740_CONTEXT(ctx);
    uint32_t *v;
    if (culled(c, e0, e1, e2)) return;
    make_room(c, 2 + 24);
    v = i740_emit_prim(&c->emit, I740_KIND_TRIANGLES, 1);
    if (!v) return;
    copy_vertex(c, v, e0); copy_vertex(c, v + 8, e1); copy_vertex(c, v + 16, e2);
    flat_colour(c, v, 3);
}
static void quad(GLcontext *ctx, GLuint e0, GLuint e1, GLuint e2, GLuint e3)
{
    struct i740_context *c = I740_CONTEXT(ctx);
    uint32_t *v, provoking;
    if (culled(c, e0, e1, e3)) return;
    make_room(c, 2 + 48);
    v = i740_emit_prim(&c->emit, I740_KIND_TRIANGLES, 2);
    if (!v) return;
    copy_vertex(c, v, e0); copy_vertex(c, v + 8, e1); copy_vertex(c, v + 16, e3);
    copy_vertex(c, v + 24, e1); copy_vertex(c, v + 32, e2); copy_vertex(c, v + 40, e3);
    if (ctx->Light.ShadeModel == GL_FLAT) {
        provoking = vertex_at(c, e3)[4];
        for (unsigned i = 0; i < 6; ++i) v[i * 8 + 4] = provoking;
    }
}
static void line(GLcontext *ctx, GLuint e0, GLuint e1)
{
    struct i740_context *c = I740_CONTEXT(ctx);
    uint32_t *v;
    make_room(c, 2 + 16);
    v = i740_emit_prim(&c->emit, I740_KIND_LINES, 1);
    if (!v) return;
    copy_vertex(c, v, e0); copy_vertex(c, v + 8, e1);
    flat_colour(c, v, 2);
}
/* A point is the vendor's 0.5-pixel diagonal line (docs: Primitives). */
static void points(GLcontext *ctx, GLuint first, GLuint last)
{
    struct i740_context *c = I740_CONTEXT(ctx);
    struct vertex_buffer *VB = &TNL_CONTEXT(ctx)->vb;
    for (GLuint i = first; i < last; ++i) {
        GLuint e = VB->Elts ? VB->Elts[i] : i;
        uint32_t *v;
        float x, y;
        if (VB->ClipMask && VB->ClipMask[e]) continue;
        make_room(c, 2 + 16);
        v = i740_emit_prim(&c->emit, I740_KIND_LINES, 1);
        if (!v) return;
        copy_vertex(c, v, e); copy_vertex(c, v + 8, e);
        memcpy(&x, &v[0], 4); memcpy(&y, &v[1], 4);
        x = (float)(int)x + 0.25F; y = (float)(int)y + 0.25F;
        v[0] = i740_f2u(x); v[1] = i740_f2u(y);
        v[8] = i740_f2u(x + 0.5F); v[9] = i740_f2u(y + 0.5F);
    }
}

static void render_start(GLcontext *ctx)
{
    struct i740_context *c = I740_CONTEXT(ctx);
    uint16_t regs[I740_NREGS];
    GLuint fb = compute_registers(c, regs);
    if (!fb && regs[I740_R_TEXTURE] && !validate_texture(c)) fb |= FB_TEXFORMAT;
    set_fallback(c, fb);
    if (c->fallback) return;
    calc_viewport(c);
    choose_vertex_format(c);
    emit_buffers(c);
    if (regs[I740_R_TEXTURE]) emit_texture(c);
    if (ctx->Fog.Enabled) {
        GLubyte rgb[3];
        CLAMPED_FLOAT_TO_UBYTE(rgb[0], ctx->Fog.Color[0]);
        CLAMPED_FLOAT_TO_UBYTE(rgb[1], ctx->Fog.Color[1]);
        CLAMPED_FLOAT_TO_UBYTE(rgb[2], ctx->Fog.Color[2]);
        make_room(c, 2);
        i740_emit_fog_colour(&c->emit, (uint32_t)rgb[0] << 16 | (uint32_t)rgb[1] << 8 | rgb[2]);
    }
    if (ctx->Polygon.StippleFlag) {
        uint32_t rows[32];
        /* rows in GL order, as the vendor stream sends them (docs: Bulk loads;
         * the device's row origin is an exact-chip item) */
        for (unsigned y = 0; y < 32; ++y) rows[y] = ctx->PolygonStipple[y];
        make_room(c, 34);
        i740_emit_stipple(&c->emit, rows);
    }
    emit_registers(c, regs);
}
static void render_finish(GLcontext *ctx) { (void)ctx; }
static void render_primitive(GLcontext *ctx, GLenum prim) { I740_CONTEXT(ctx)->render_prim = prim; }

static void install_render(struct i740_context *c)
{
    TNLcontext *tnl = TNL_CONTEXT(c->gl);
    tnl->Driver.Render.Start = render_start;
    tnl->Driver.Render.Finish = render_finish;
    tnl->Driver.Render.PrimitiveNotify = render_primitive;
    tnl->Driver.Render.ResetLineStipple = _swrast_ResetLineStipple;
    tnl->Driver.Render.BuildVertices = _tnl_build_vertices;
    tnl->Driver.Render.CopyPV = _tnl_copy_pv;
    tnl->Driver.Render.Interp = _tnl_interp;
    tnl->Driver.Render.Points = points;
    tnl->Driver.Render.Line = line;
    tnl->Driver.Render.Triangle = triangle;
    tnl->Driver.Render.Quad = quad;
    tnl->Driver.Render.PrimTabVerts = _tnl_render_tab_verts;
    tnl->Driver.Render.PrimTabElts = _tnl_render_tab_elts;
    tnl->Driver.Render.ClippedLine = _tnl_RenderClippedLine;
    tnl->Driver.Render.ClippedPolygon = _tnl_RenderClippedPolygon;
}

/* Software rasterisation for state the chip has no register for. */
static void set_fallback(struct i740_context *c, GLuint reasons)
{
    TNLcontext *tnl = TNL_CONTEXT(c->gl);
    if (reasons && !c->fallback) {
        flush_stream(c);
        _swsetup_Wakeup(c->gl);
        c->fallback = GL_TRUE;
        c->stats.fallbacks++;
        /* swsetup's Start has already run for this pipeline pass */
        tnl->Driver.Render.Start(c->gl);
    } else if (!reasons && c->fallback) {
        /* only from update_state: while in fallback swsetup owns Render.Start */
        c->fallback = GL_FALSE;
        _swrast_flush(c->gl);
        install_render(c);
        c->vertex_dwords = 0;
    }
    c->fallback_reasons = reasons;
}

/* ------------------------------------------------------------------ */
/* clear, flush, swap                                                 */
/* ------------------------------------------------------------------ */
static void clear(GLcontext *ctx, GLbitfield mask)
{
    struct i740_context *c = I740_CONTEXT(ctx);
    struct gl_framebuffer *fb = ctx->DrawBuffer;
    GLbitfield hw = 0;
    GLint x0 = fb->_Xmin, x1 = fb->_Xmax, y0 = fb->_Ymin, y1 = fb->_Ymax;
    unsigned w, h;
    uint32_t top;
    if (x1 > (GLint)c->target.width) x1 = (GLint)c->target.width;
    if (y1 > (GLint)c->target.height) y1 = (GLint)c->target.height;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 <= x0 || y1 <= y0) return;
    w = (unsigned)(x1 - x0); h = (unsigned)(y1 - y0);
    top = (uint32_t)(c->target.height - (unsigned)y1) * c->target.pitch + (uint32_t)x0 * 2u;
    if (ctx->Color.ColorMask[0] && ctx->Color.ColorMask[1] && ctx->Color.ColorMask[2] && !ctx->Color.ColorLogicOpEnabled) {
        GLubyte rgb[3];
        uint16_t v;
        CLAMPED_FLOAT_TO_UBYTE(rgb[0], ctx->Color.ClearColor[0]);
        CLAMPED_FLOAT_TO_UBYTE(rgb[1], ctx->Color.ClearColor[1]);
        CLAMPED_FLOAT_TO_UBYTE(rgb[2], ctx->Color.ClearColor[2]);
        v = (uint16_t)((rgb[0] >> 3) << 11 | (rgb[1] >> 2) << 5 | (rgb[2] >> 3));
        if (mask & BUFFER_BIT_FRONT_LEFT) { make_room(c, 12); i740_emit_fill(&c->emit, c->target.pitch, c->target.front + top, v, w, h); hw |= BUFFER_BIT_FRONT_LEFT; }
        if (mask & BUFFER_BIT_BACK_LEFT) { make_room(c, 12); i740_emit_fill(&c->emit, c->target.pitch, c->target.back + top, v, w, h); hw |= BUFFER_BIT_BACK_LEFT; }
    }
    if ((mask & BUFFER_BIT_DEPTH) && ctx->Depth.Mask) {
        uint16_t z = (uint16_t)(ctx->Depth.Clear * 65535.0 + 0.5);
        make_room(c, 12);
        i740_emit_fill(&c->emit, c->target.pitch, c->target.depth + top, z, w, h);
        hw |= BUFFER_BIT_DEPTH;
    }
    mask &= ~hw;
    if (mask) {
        flush_stream(c);
        _swrast_Clear(ctx, mask);
    }
}

static void flush(GLcontext *ctx) { flush_stream(I740_CONTEXT(ctx)); }
static void finish(GLcontext *ctx)
{
    struct i740_context *c = I740_CONTEXT(ctx);
    flush_stream(c);
    if (c->transport.idle && c->transport.idle(c->transport.ctx)) _mesa_error(ctx, GL_INVALID_OPERATION, "i740 idle");
}

int i740_swap_buffers(GLcontext *ctx)
{
    struct i740_context *c = I740_CONTEXT(ctx);
    _mesa_notifySwapBuffers(ctx);
    make_room(c, 13);
    i740_emit_flush(&c->emit);
    i740_emit_copy(&c->emit, c->target.pitch, c->target.back, c->target.front, c->target.width, c->target.height);
    flush_stream(c);
    return c->stats.error;
}

static void update_state(GLcontext *ctx, GLbitfield new_state)
{
    struct i740_context *c = I740_CONTEXT(ctx);
    if (c && c->fallback) {
        uint16_t regs[I740_NREGS];
        if (!compute_registers(c, regs)) set_fallback(c, 0); /* texture formats are rechecked at render start */
    }
    _swrast_InvalidateState(ctx, new_state);
    _swsetup_InvalidateState(ctx, new_state);
    _vbo_InvalidateState(ctx, new_state);
    _tnl_InvalidateState(ctx, new_state);
}

static const GLubyte *get_string(GLcontext *ctx, GLenum name)
{
    (void)ctx;
    switch (name) {
    case GL_VENDOR: return (const GLubyte *)"CiukiOS";
    case GL_RENDERER: return (const GLubyte *)"Mesa DRI Intel740 (CiukiOS)";
    default: return NULL;
    }
}

GLcontext *i740_create_context(const GLvisual *visual, GLcontext *share,
                               const struct i740_target *target, const struct i740_transport *transport)
{
    struct dd_function_table functions;
    struct i740_context *c;
    GLcontext *ctx;
    if (!visual || !target || !transport || !transport->submit || !transport->upload) return NULL;
    if (visual->redBits != 5 || visual->greenBits != 6 || visual->blueBits != 5 ||
        (visual->depthBits && visual->depthBits != 16)) return NULL;
    c = CALLOC_STRUCT(i740_context);
    if (!c) return NULL;
    c->target = *target;
    c->transport = *transport;
    i740_emit_init(&c->emit, c->stream, I740_STREAM_DWORDS);
    c->heap_generation = 1;
    _mesa_init_driver_functions(&functions);
    functions.GetString = get_string;
    functions.UpdateState = update_state;
    functions.Clear = clear;
    functions.Flush = flush;
    functions.Finish = finish;
    functions.ChooseTextureFormat = choose_format;
    functions.TexImage2D = tex_image_2d;
    functions.TexSubImage2D = tex_sub_image_2d;
    functions.DeleteTexture = delete_texture;
    ctx = _mesa_create_context(visual, share, &functions, c);
    if (!ctx) { FREE(c); return NULL; }
    c->gl = ctx;
    ctx->Const.MaxTextureUnits = 1;
    ctx->Const.MaxTextureImageUnits = 1;
    ctx->Const.MaxTextureCoordUnits = 1;
    ctx->Const.MaxTextureLevels = I740_MAX_LEVELS;
    ctx->Const.MaxLineWidth = ctx->Const.MaxLineWidthAA = 1.0F;
    ctx->Const.MaxPointSize = ctx->Const.MaxPointSizeAA = 1.0F;
    _swrast_CreateContext(ctx);
    _vbo_CreateContext(ctx);
    _tnl_CreateContext(ctx);
    _swsetup_CreateContext(ctx);
    _swrast_allow_pixel_fog(ctx, GL_FALSE);
    _swrast_allow_vertex_fog(ctx, GL_TRUE);
    _tnl_allow_pixel_fog(ctx, GL_FALSE);
    _tnl_allow_vertex_fog(ctx, GL_TRUE);
    _tnl_init_vertices(ctx, ctx->Const.MaxArrayLockSize + 12, 32);
    TNL_CONTEXT(ctx)->Driver.RunPipeline = _tnl_run_pipeline;
    install_render(c);
    return ctx;
}

void i740_destroy_context(GLcontext *ctx)
{
    struct i740_context *c;
    if (!ctx) return;
    c = I740_CONTEXT(ctx);
    if (c) flush_stream(c);
    _swsetup_DestroyContext(ctx);
    _tnl_DestroyContext(ctx);
    _vbo_DestroyContext(ctx);
    _swrast_DestroyContext(ctx);
    _mesa_destroy_context(ctx);
    FREE(c);
}

void i740_context_lost(GLcontext *ctx)
{
    struct i740_context *c = I740_CONTEXT(ctx);
    c->emit.n = 0;              /* nothing of the old session is resubmitted */
    c->emit.overflow = 0;
    c->hw_known = GL_FALSE;
    c->buffers_sent = GL_FALSE;
    c->stats.error = 0;
}

unsigned i740_fallback_reasons(GLcontext *ctx) { return I740_CONTEXT(ctx)->fallback_reasons; }

void i740_get_stats(GLcontext *ctx, struct i740_stats *out)
{
    *out = I740_CONTEXT(ctx)->stats;
}
