/* SPDX-License-Identifier: MIT
 * CiukiOS addition (fx-sis315 round 2): the SiS 315/330 renderer inside Mesa 6.5.3. See
 * sis315_render.h; the command grammar is docs/design/sis315-3d-commands.md. The structure follows
 * the Mesa 6.5.3 DRI drivers of the same era (sis_tris.c, trident_tris.c): a render stage that
 * decomposes the vertex buffer's primitives, a fallback to swrast for every unsupported state, and
 * flushes at Finish/Flush and before swrast touches the buffers. Unlike those drivers the vertex
 * transform stays on the chip, which is why this is a pipeline stage rather than tnl render
 * functions on window coordinates.
 */
#include "sis315_render.h"
#include "glheader.h"
#include "context.h"
#include "mtypes.h"
#include "tnl/t_context.h"
#include "tnl/t_pipeline.h"
#include "swrast/swrast.h"
#include <errno.h>
#include <string.h>

/* ---- context registry ------------------------------------------------------------------ */

#define CONTEXTS 16u
static struct { GLcontext *ctx; struct sis315_render *r; } contexts[CONTEXTS];

static struct sis315_render *lookup(GLcontext *ctx)
{
    for (unsigned i = 0; i < CONTEXTS; ++i)
        if (contexts[i].ctx == ctx) return contexts[i].r;
    return 0;
}

/* Saved driver hooks (r->saved[]). */
enum { SAVED_CLEAR, SAVED_FINISH, SAVED_FLUSH, SAVED_TEXIMAGE2D, SAVED_TEXSUBIMAGE2D,
       SAVED_DELETETEXTURE, SAVED_SPANSTART, SAVED_COPYTEX };

/* ---- submission ---------------------------------------------------------------------- */

int sis315_render_flush(struct sis315_render *r)
{
    struct sis315_stream s;
    int e;
    if (!r) return -EINVAL;
    if (!r->count) return 0;
    s = (struct sis315_stream){r->words, r->count, SIS315_RENDER_WORDS};
    e = sis315_emit_pad(&s);
    if (!e) e = r->hooks.submit(r->hooks.ctx, r->words, s.count);
    r->count = 0;
    if (e && !r->error) r->error = e;
    else if (!e) r->submissions++;
    return e;
}

/* Appends with an initialisation block at the start of every submission; flushes and retries
 * once when the stream is full. */
typedef int (*emitter)(struct sis315_stream *, void *);
static int append(struct sis315_render *r, emitter fn, void *arg)
{
    for (int attempt = 0; attempt < 2; ++attempt) {
        struct sis315_stream s = {r->words, r->count, SIS315_RENDER_WORDS - 4u};
        int e = 0;
        if (!s.count) e = sis315_emit_init(&s, &r->target);
        if (!e) e = fn(&s, arg);
        if (!e) { r->count = s.count; return 0; }
        if (e != -ENOSPC || !r->count) return e;
        e = sis315_render_flush(r);
        if (e) return e;
    }
    return -ENOSPC;
}

/* ---- texture heap ------------------------------------------------------------------------ */

static void invalidate(struct sis315_render *r, const void *object)
{
    for (unsigned i = 0; i < SIS315_RENDER_TEXTURES; ++i)
        if (r->cache[i].object && (!object || r->cache[i].object == object)) {
            /* Draws already in the stream must execute with the old texels. */
            (void)sis315_render_flush(r);
            r->cache[i].object = 0;
        }
}

static int texel_row(struct sis315_render *r, const struct gl_texture_image *img, unsigned y,
                     uint32_t *row)
{
    GLfloat t[4];
    (void)r;
    for (unsigned x = 0; x < (unsigned)img->Width; ++x) {
        uint32_t c = 0;
        img->FetchTexelf(img, (GLint)x, (GLint)y, 0, t);
        if (img->_BaseFormat == GL_ALPHA) t[0] = t[1] = t[2] = 1.0f; /* Ct unused: Cf * 1 */
        for (unsigned k = 0; k < 4; ++k) {
            GLfloat v = t[k] < 0 ? 0 : t[k] > 1 ? 1 : t[k];
            c |= (uint32_t)(v * 255.0f + 0.5f) << (k == 3 ? 24 : 16 - 8 * k);
        }
        row[x] = c;
    }
    return 0;
}

static int texture_offset(struct sis315_render *r, const struct gl_texture_object *obj,
                          const struct gl_texture_image *img, unsigned *offset)
{
    static uint32_t row[2048];
    unsigned bytes = (unsigned)img->Width * (unsigned)img->Height * 4u, slot = SIS315_RENDER_TEXTURES;
    for (unsigned i = 0; i < SIS315_RENDER_TEXTURES; ++i) {
        if (r->cache[i].object == obj && r->cache[i].width == (unsigned)img->Width &&
            r->cache[i].height == (unsigned)img->Height) {
            *offset = r->cache[i].offset;
            return 0;
        }
        if (!r->cache[i].object && slot == SIS315_RENDER_TEXTURES) slot = i;
    }
    if (bytes > r->heap_bytes) return -ENOSPC;
    if (slot == SIS315_RENDER_TEXTURES || r->heap_bytes - r->heap_used < bytes) {
        /* Heap full: everything referencing it completes first, then it starts over. */
        int e = sis315_render_flush(r);
        if (e) return e;
        memset(r->cache, 0, sizeof r->cache);
        r->heap_used = 0;
        slot = 0;
    }
    *offset = r->heap_offset + r->heap_used;
    for (unsigned y = 0; y < (unsigned)img->Height; ++y) {
        int e;
        texel_row(r, img, y, row);
        e = r->hooks.upload(r->hooks.ctx, *offset + y * (unsigned)img->Width * 4u, row,
                            (unsigned)img->Width * 4u);
        if (e) return e;
    }
    r->uploads++;
    r->heap_used += (bytes + 63u) & ~63u;
    r->cache[slot].object = obj;
    r->cache[slot].offset = *offset;
    r->cache[slot].width = (unsigned)img->Width;
    r->cache[slot].height = (unsigned)img->Height;
    return 0;
}

/* ---- state ------------------------------------------------------------------------------ */

static int blend_factor(GLenum f, unsigned *code)
{
    static const GLenum table[11] = {GL_ZERO, GL_ONE, GL_SRC_COLOR, GL_ONE_MINUS_SRC_COLOR,
                                     GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_DST_ALPHA,
                                     GL_ONE_MINUS_DST_ALPHA, GL_DST_COLOR, GL_ONE_MINUS_DST_COLOR,
                                     GL_SRC_ALPHA_SATURATE};
    for (unsigned i = 0; i < 11; ++i)
        if (table[i] == f) { *code = i; return 1; }
    return 0;
}

static int pow2(GLint v) { return v > 0 && !(v & (v - 1)); }

/* GL 1.x texture environment for one base format (only the combinations the specification's
 * combiner words express). */
static int environment(GLenum mode, GLenum base, struct sis315_texture *t)
{
    int alpha_texture = base == GL_RGBA || base == GL_LUMINANCE_ALPHA || base == GL_INTENSITY ||
                        base == GL_ALPHA;
    if (base != GL_RGB && base != GL_LUMINANCE && !alpha_texture) return 0;
    switch (mode) {
    case GL_MODULATE:
        t->env = SIS315_ENV_MODULATE;
        t->alpha = alpha_texture ? SIS315_ALPHA_MODULATE : SIS315_ALPHA_FRAGMENT;
        return 1;
    case GL_REPLACE:
        t->env = base == GL_ALPHA ? SIS315_ENV_MODULATE : SIS315_ENV_REPLACE; /* ALPHA: C = Cf */
        t->alpha = alpha_texture ? SIS315_ALPHA_TEXTURE : SIS315_ALPHA_FRAGMENT;
        return 1;
    case GL_DECAL:
        if (base == GL_RGB) { t->env = SIS315_ENV_REPLACE; t->alpha = SIS315_ALPHA_FRAGMENT; return 1; }
        if (base == GL_RGBA) { t->env = SIS315_ENV_DECAL; t->alpha = SIS315_ALPHA_FRAGMENT; return 1; }
        return 0;
    default:
        return 0;
    }
}

/* The whole state of a batch, or 0 when anything is outside the hardware path. */
static int hardware_state(GLcontext *ctx, struct sis315_render *r, struct sis315_state *st,
                          const struct gl_texture_object **tex_obj, const struct gl_texture_image **tex_img)
{
    GLenum draw = ctx->Color.DrawBuffer[0];
    memset(st, 0, sizeof *st);
    *tex_obj = 0;
    *tex_img = 0;
    if (r->force_software || r->error || ctx->RenderMode != GL_RENDER || !ctx->Visual.rgbMode ||
        ctx->VertexProgram._Enabled || ctx->FragmentProgram._Enabled || ctx->Transform.ClipPlanesEnabled ||
        ctx->Fog.Enabled || ctx->Stencil.Enabled || ctx->Color._LogicOpEnabled || NEED_SECONDARY_COLOR(ctx) ||
        (ctx->Light.Enabled && ctx->Light.Model.TwoSide) ||
        ctx->Polygon.FrontMode != GL_FILL || ctx->Polygon.BackMode != GL_FILL ||
        ctx->Polygon.OffsetFill || ctx->Polygon.SmoothFlag || ctx->Polygon.StippleFlag ||
        ctx->Line.Width != 1.0f || ctx->Line.SmoothFlag || ctx->Line.StippleFlag ||
        ctx->Point.Size != 1.0f || ctx->Point.SmoothFlag || ctx->Point._Attenuated ||
        ctx->Point.PointSprite || ctx->Multisample.Enabled || ctx->Visual.depthBits != 16)
        return 0;
    if (draw == GL_BACK || draw == GL_BACK_LEFT) r->target.colour_offset = r->back_offset;
    else if (draw == GL_FRONT || draw == GL_FRONT_LEFT) r->target.colour_offset = r->front_offset;
    else return 0;

    memcpy(st->matrix, ctx->_ModelProjectMatrix.m, sizeof st->matrix);
    st->vp_x = ctx->Viewport.X;
    st->vp_y = ctx->Viewport.Y;
    if (ctx->Viewport.Width <= 0 || ctx->Viewport.Height <= 0) return 0;
    st->vp_w = (unsigned)ctx->Viewport.Width;
    st->vp_h = (unsigned)ctx->Viewport.Height;
    st->depth_near = ctx->Viewport.Near;
    st->depth_far = ctx->Viewport.Far;
    if (ctx->Scissor.Enabled) {
        if (ctx->Scissor.Width < 0 || ctx->Scissor.Height < 0) return 0;
        st->scissor = 1;
        st->sc_x = ctx->Scissor.X;
        st->sc_y = ctx->Scissor.Y;
        st->sc_w = (unsigned)ctx->Scissor.Width;
        st->sc_h = (unsigned)ctx->Scissor.Height;
    }
    if (ctx->Depth.Test) {
        st->depth_test = 1;
        st->depth_write = ctx->Depth.Mask ? 1u : 0u;
        st->depth_func = ctx->Depth.Func - GL_NEVER;
    }
    if (ctx->Color.AlphaEnabled) {
        GLfloat ref = ctx->Color.AlphaRef < 0 ? 0 : ctx->Color.AlphaRef > 1 ? 1 : ctx->Color.AlphaRef;
        st->alpha_test = 1;
        st->alpha_func = ctx->Color.AlphaFunc - GL_NEVER;
        st->alpha_ref = (unsigned)(ref * 255.0f + 0.5f);
    }
    if (ctx->Color.BlendEnabled) {
        if (ctx->Color.BlendEquationRGB != GL_FUNC_ADD || ctx->Color.BlendEquationA != GL_FUNC_ADD ||
            ctx->Color.BlendSrcRGB != ctx->Color.BlendSrcA || ctx->Color.BlendDstRGB != ctx->Color.BlendDstA ||
            !blend_factor(ctx->Color.BlendSrcRGB, &st->blend_src) ||
            !blend_factor(ctx->Color.BlendDstRGB, &st->blend_dst) ||
            st->blend_dst == 10)
            return 0;
        st->blend = 1;
    }
    st->colour_mask = (ctx->Color.ColorMask[3] ? 0xff000000u : 0) | (ctx->Color.ColorMask[0] ? 0x00ff0000u : 0) |
                      (ctx->Color.ColorMask[1] ? 0x0000ff00u : 0) | (ctx->Color.ColorMask[2] ? 0x000000ffu : 0);
    if (ctx->Texture._EnabledUnits) {
        const struct gl_texture_unit *u = &ctx->Texture.Unit[0];
        const struct gl_texture_object *o = u->_Current;
        const struct gl_texture_image *img;
        int linear;
        if (ctx->Texture._EnabledUnits != 1u || u->_ReallyEnabled != TEXTURE_2D_BIT || !o || !o->Complete)
            return 0;
        img = o->Image[0][o->BaseLevel];
        if (!img || img->Border || !pow2(img->Width) || !pow2(img->Height) || img->Width < 16 ||
            img->Width > 2048 || img->Height > 2048 || !img->FetchTexelf)
            return 0;
        if ((o->MinFilter != GL_NEAREST && o->MinFilter != GL_LINEAR) ||
            (o->MagFilter == GL_LINEAR) != (o->MinFilter == GL_LINEAR))
            return 0;
        linear = o->MagFilter == GL_LINEAR;
        if (o->WrapS != o->WrapT ||
            (o->WrapS != GL_REPEAT && o->WrapS != GL_CLAMP && o->WrapS != GL_CLAMP_TO_EDGE))
            return 0;
        st->textured = 1;
        st->tex.width = (unsigned)img->Width;
        st->tex.height = (unsigned)img->Height;
        st->tex.format = SIS315_TEX_ARGB8888;
        st->tex.linear = (unsigned)linear;
        st->tex.clamp_s = st->tex.clamp_t = o->WrapS != GL_REPEAT;
        if (!environment(u->EnvMode, img->_BaseFormat, &st->tex)) return 0;
        *tex_obj = o;
        *tex_img = img;
    }
    return 1;
}

/* ---- the render stage --------------------------------------------------------------------- */

struct batch {
    struct sis315_render *r;
    const struct sis315_state *st;
    enum sis315_prim prim;
    struct sis315_vertex *v;
    unsigned n;
};
static int emit_batch(struct sis315_stream *s, void *arg)
{
    struct batch *b = arg;
    return sis315_emit_draw(s, &b->r->target, b->st, b->prim, b->v, b->n);
}

#define BATCH 510u /* vertices: a multiple of 6 that fits one textured packet */
struct stage_data {
    struct sis315_vertex v[BATCH];
    unsigned n;
    enum sis315_prim prim;
};
static struct stage_data stage_data;

static int drain(struct sis315_render *r, const struct sis315_state *st)
{
    struct batch b = {r, st, stage_data.prim, stage_data.v, stage_data.n};
    int e;
    if (!stage_data.n) return 0;
    e = append(r, emit_batch, &b);
    if (!e) { r->hw_batches++; r->hw_vertices += stage_data.n; }
    stage_data.n = 0;
    return e;
}

static const GLfloat *vec(const GLvector4f *v, GLuint i)
{
    return (const GLfloat *)((const GLubyte *)v->data + (size_t)i * v->stride);
}

static uint32_t argb(const GLfloat *c, GLuint size)
{
    GLfloat ch[4] = {c[0], size > 1 ? c[1] : 0, size > 2 ? c[2] : 0, size > 3 ? c[3] : 1};
    uint32_t out = 0;
    for (unsigned k = 0; k < 4; ++k) {
        GLfloat v = ch[k] < 0 ? 0 : ch[k] > 1 ? 1 : ch[k];
        out |= (uint32_t)(v * 255.0f + 0.5f) << (k == 3 ? 24 : 16 - 8 * k);
    }
    return out;
}

struct walk {
    GLcontext *ctx;
    struct vertex_buffer *vb;
    struct sis315_render *r;
    const struct sis315_state *st;
    int flat, textured, cull;
    GLenum front_face, cull_mode;
};

static void vertex(const struct walk *w, GLuint e, GLuint provoking, struct sis315_vertex *out)
{
    const GLfloat *p = vec(w->vb->ObjPtr, e);
    const GLfloat *c = vec(w->vb->ColorPtr[0], w->flat ? provoking : e);
    out->x = p[0];
    out->y = w->vb->ObjPtr->size > 1 ? p[1] : 0;
    out->z = w->vb->ObjPtr->size > 2 ? p[2] : 0;
    out->argb = argb(c, w->vb->ColorPtr[0]->size);
    out->s = out->t = 0;
    if (w->textured) {
        const GLfloat *t = vec(w->vb->TexCoordPtr[0], e);
        out->s = t[0];
        out->t = w->vb->TexCoordPtr[0]->size > 1 ? t[1] : 0;
    }
}

static int add(const struct walk *w, enum sis315_prim prim, const GLuint *e, unsigned count, GLuint provoking)
{
    if (stage_data.n && (stage_data.prim != prim || stage_data.n + count > BATCH)) {
        int err = drain(w->r, w->st);
        if (err) return err;
    }
    stage_data.prim = prim;
    for (unsigned i = 0; i < count; ++i) vertex(w, e[i], provoking, &stage_data.v[stage_data.n++]);
    return 0;
}

static int triangle(const struct walk *w, GLuint a, GLuint b, GLuint c, GLuint provoking)
{
    GLuint e[3] = {a, b, c};
    if (w->cull) {
        const GLfloat *pa = vec(w->vb->NdcPtr, a), *pb = vec(w->vb->NdcPtr, b), *pc = vec(w->vb->NdcPtr, c);
        GLfloat area = (pb[0] - pa[0]) * (pc[1] - pa[1]) - (pb[1] - pa[1]) * (pc[0] - pa[0]);
        int front = (area > 0) == (w->front_face == GL_CCW);
        if (w->cull_mode == GL_FRONT_AND_BACK || (front && w->cull_mode == GL_FRONT) ||
            (!front && w->cull_mode == GL_BACK))
            return 0;
    }
    return add(w, SIS315_TRIANGLES, e, 3, provoking);
}

static int line(const struct walk *w, GLuint a, GLuint b)
{
    GLuint e[2] = {a, b};
    return add(w, SIS315_LINES, e, 2, b);
}

static int primitive(const struct walk *w, const struct _mesa_prim *p)
{
    const GLuint *elts = w->vb->Elts;
    GLuint n = p->count, s = p->start;
    int e = 0;
#define EL(i) (elts ? elts[s + (i)] : s + (i))
    switch (p->mode) {
    case GL_POINTS:
        for (GLuint i = 0; i < n && !e; ++i) { GLuint x = EL(i); e = add(w, SIS315_POINTS, &x, 1, x); }
        break;
    case GL_LINES:
        for (GLuint i = 0; i + 1 < n && !e; i += 2) e = line(w, EL(i), EL(i + 1));
        break;
    case GL_LINE_STRIP:
    case GL_LINE_LOOP:
        for (GLuint i = 0; i + 1 < n && !e; ++i) e = line(w, EL(i), EL(i + 1));
        if (p->mode == GL_LINE_LOOP && p->end && n > 1 && !e) e = line(w, EL(n - 1), EL(0));
        break;
    case GL_TRIANGLES:
        for (GLuint i = 0; i + 2 < n && !e; i += 3) e = triangle(w, EL(i), EL(i + 1), EL(i + 2), EL(i + 2));
        break;
    case GL_TRIANGLE_STRIP:
        for (GLuint i = 0; i + 2 < n && !e; ++i)
            e = i & 1 ? triangle(w, EL(i + 1), EL(i), EL(i + 2), EL(i + 2))
                      : triangle(w, EL(i), EL(i + 1), EL(i + 2), EL(i + 2));
        break;
    case GL_TRIANGLE_FAN:
        for (GLuint i = 1; i + 1 < n && !e; ++i) e = triangle(w, EL(0), EL(i), EL(i + 1), EL(i + 1));
        break;
    case GL_QUADS:
        for (GLuint i = 0; i + 3 < n && !e; i += 4) {
            e = triangle(w, EL(i), EL(i + 1), EL(i + 3), EL(i + 3));
            if (!e) e = triangle(w, EL(i + 1), EL(i + 2), EL(i + 3), EL(i + 3));
        }
        break;
    case GL_QUAD_STRIP:
        for (GLuint i = 0; i + 3 < n && !e; i += 2) {
            e = triangle(w, EL(i), EL(i + 1), EL(i + 3), EL(i + 3));
            if (!e) e = triangle(w, EL(i), EL(i + 3), EL(i + 2), EL(i + 3));
        }
        break;
    case GL_POLYGON:
        for (GLuint i = 1; i + 1 < n && !e; ++i) e = triangle(w, EL(0), EL(i), EL(i + 1), EL(0));
        break;
    default:
        return -EINVAL;
    }
#undef EL
    return e;
}

static int inputs_ok(struct vertex_buffer *vb, int textured)
{
    if (!vb->ObjPtr || !vb->ColorPtr[0] || !vb->NdcPtr || vb->ClipOrMask) return 0;
    if (vb->ObjPtr->size == 4)
        for (GLuint i = 0; i < vb->Count; ++i)
            if (vec(vb->ObjPtr, i)[3] != 1.0f) return 0;
    if (textured) {
        if (!vb->TexCoordPtr[0]) return 0;
        if (vb->TexCoordPtr[0]->size == 4)
            for (GLuint i = 0; i < vb->Count; ++i)
                if (vec(vb->TexCoordPtr[0], i)[3] != 1.0f) return 0;
    }
    return 1;
}

static GLboolean run(GLcontext *ctx, struct tnl_pipeline_stage *stage)
{
    struct sis315_render *r = lookup(ctx);
    struct vertex_buffer *vb = &TNL_CONTEXT(ctx)->vb;
    const struct gl_texture_object *obj;
    const struct gl_texture_image *img;
    struct sis315_state st;
    struct walk w;
    int e = 0;
    (void)stage;
    if (!r) return GL_TRUE;
    if (!hardware_state(ctx, r, &st, &obj, &img) || !inputs_ok(vb, st.textured) ||
        (st.textured && texture_offset(r, obj, img, &st.tex.offset))) {
        /* Mesa's own path for this batch: the buffers must hold every earlier hardware draw. */
        (void)sis315_render_flush(r);
        r->sw_batches++;
        return GL_TRUE;
    }
    w = (struct walk){ctx, vb, r, &st, ctx->Light.ShadeModel == GL_FLAT, (int)st.textured,
                      ctx->Polygon.CullFlag, ctx->Polygon.FrontFace, ctx->Polygon.CullFaceMode};
    stage_data.n = 0;
    for (GLuint i = 0; i < vb->PrimitiveCount && !e; ++i) e = primitive(&w, &vb->Primitive[i]);
    if (!e) e = drain(r, &st);
    if (e && !r->error) r->error = e;
    /* A stream refused by the encoder (an encoding error) leaves this batch undrawn; later batches
     * take the software path (r->error). */
    return GL_FALSE;
}

static const struct tnl_pipeline_stage sis315_stage = {"sis315 render", 0, 0, 0, 0, run};

/* ---- driver hooks ------------------------------------------------------------------------- */

static void span_start(GLcontext *ctx)
{
    struct sis315_render *r = lookup(ctx);
    if (r) {
        void (*saved)(GLcontext *) = (void (*)(GLcontext *))r->saved[SAVED_SPANSTART];
        (void)sis315_render_flush(r);
        if (saved) saved(ctx);
    }
}

static void finish(GLcontext *ctx)
{
    struct sis315_render *r = lookup(ctx);
    if (r) {
        void (*saved)(GLcontext *) = (void (*)(GLcontext *))r->saved[SAVED_FINISH];
        (void)sis315_render_flush(r);
        if (saved) saved(ctx);
    }
}

static void flush(GLcontext *ctx)
{
    struct sis315_render *r = lookup(ctx);
    if (r) {
        void (*saved)(GLcontext *) = (void (*)(GLcontext *))r->saved[SAVED_FLUSH];
        (void)sis315_render_flush(r);
        if (saved) saved(ctx);
    }
}

struct fill_args { const struct sis315_target *t; unsigned depth; uint32_t value; };
static int emit_fill(struct sis315_stream *s, void *arg)
{
    struct fill_args *f = arg;
    return sis315_emit_fill(s, f->t, f->depth, 0, 0, f->t->width, f->t->height, f->value);
}

static void clear(GLcontext *ctx, GLbitfield mask)
{
    struct sis315_render *r = lookup(ctx);
    void (*saved)(GLcontext *, GLbitfield) = r ? (void (*)(GLcontext *, GLbitfield))r->saved[SAVED_CLEAR] : 0;
    GLbitfield rest = mask;
    int whole = r && !r->force_software && !r->error && ctx->DrawBuffer &&
                (!ctx->Scissor.Enabled ||
                 (ctx->Scissor.X <= 0 && ctx->Scissor.Y <= 0 &&
                  ctx->Scissor.X + ctx->Scissor.Width >= (GLint)r->target.width &&
                  ctx->Scissor.Y + ctx->Scissor.Height >= (GLint)r->target.height)) &&
                ctx->DrawBuffer->Width == r->target.width && ctx->DrawBuffer->Height == r->target.height;
    if (whole && ctx->Color.ColorMask[0] && ctx->Color.ColorMask[1] && ctx->Color.ColorMask[2] &&
        ctx->Color.ColorMask[3]) {
        static const GLbitfield bits[2] = {BUFFER_BIT_FRONT_LEFT, BUFFER_BIT_BACK_LEFT};
        const GLfloat *c = ctx->Color.ClearColor;
        uint32_t value = argb(c, 4);
        for (unsigned i = 0; i < 2; ++i) {
            struct sis315_target t = r->target;
            struct fill_args f = {&t, 0, value};
            if (!(mask & bits[i])) continue;
            t.colour_offset = i ? r->back_offset : r->front_offset;
            r->target.colour_offset = t.colour_offset;
            if (!append(r, emit_fill, &f)) { rest &= ~bits[i]; r->clears_hw++; }
        }
    }
    if (whole && (mask & BUFFER_BIT_DEPTH) && ctx->Depth.Mask) {
        GLclampd d = ctx->Depth.Clear < 0 ? 0 : ctx->Depth.Clear > 1 ? 1 : ctx->Depth.Clear;
        struct fill_args f = {&r->target, 1, (uint32_t)(d * 65535.0 + 0.5)};
        if (!append(r, emit_fill, &f)) { rest &= ~BUFFER_BIT_DEPTH; r->clears_hw++; }
    }
    if (rest && saved) {
        if (r) { (void)sis315_render_flush(r); r->clears_sw++; }
        saved(ctx, rest);
    }
}

static void tex_image_2d(GLcontext *ctx, GLenum target, GLint level, GLint internal, GLint width,
                         GLint height, GLint border, GLenum format, GLenum type, const GLvoid *pixels,
                         const struct gl_pixelstore_attrib *packing, struct gl_texture_object *obj,
                         struct gl_texture_image *img)
{
    struct sis315_render *r = lookup(ctx);
    void (*saved)(GLcontext *, GLenum, GLint, GLint, GLint, GLint, GLint, GLenum, GLenum, const GLvoid *,
                  const struct gl_pixelstore_attrib *, struct gl_texture_object *, struct gl_texture_image *) =
        r ? (void (*)(GLcontext *, GLenum, GLint, GLint, GLint, GLint, GLint, GLenum, GLenum, const GLvoid *,
                      const struct gl_pixelstore_attrib *, struct gl_texture_object *, struct gl_texture_image *))
                r->saved[SAVED_TEXIMAGE2D] : 0;
    if (r) invalidate(r, obj);
    if (saved) saved(ctx, target, level, internal, width, height, border, format, type, pixels, packing, obj, img);
}

static void tex_sub_image_2d(GLcontext *ctx, GLenum target, GLint level, GLint x, GLint y, GLsizei width,
                             GLsizei height, GLenum format, GLenum type, const GLvoid *pixels,
                             const struct gl_pixelstore_attrib *packing, struct gl_texture_object *obj,
                             struct gl_texture_image *img)
{
    struct sis315_render *r = lookup(ctx);
    void (*saved)(GLcontext *, GLenum, GLint, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, const GLvoid *,
                  const struct gl_pixelstore_attrib *, struct gl_texture_object *, struct gl_texture_image *) =
        r ? (void (*)(GLcontext *, GLenum, GLint, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, const GLvoid *,
                      const struct gl_pixelstore_attrib *, struct gl_texture_object *, struct gl_texture_image *))
                r->saved[SAVED_TEXSUBIMAGE2D] : 0;
    if (r) invalidate(r, obj);
    if (saved) saved(ctx, target, level, x, y, width, height, format, type, pixels, packing, obj, img);
}

static void copy_tex_sub_image_2d(GLcontext *ctx, GLenum target, GLint level, GLint xo, GLint yo, GLint x,
                                  GLint y, GLsizei width, GLsizei height)
{
    struct sis315_render *r = lookup(ctx);
    void (*saved)(GLcontext *, GLenum, GLint, GLint, GLint, GLint, GLint, GLsizei, GLsizei) =
        r ? (void (*)(GLcontext *, GLenum, GLint, GLint, GLint, GLint, GLint, GLsizei, GLsizei))r->saved[SAVED_COPYTEX] : 0;
    if (r) invalidate(r, 0);
    if (saved) saved(ctx, target, level, xo, yo, x, y, width, height);
}

static void delete_texture(GLcontext *ctx, struct gl_texture_object *obj)
{
    struct sis315_render *r = lookup(ctx);
    void (*saved)(GLcontext *, struct gl_texture_object *) =
        r ? (void (*)(GLcontext *, struct gl_texture_object *))r->saved[SAVED_DELETETEXTURE] : 0;
    if (r) invalidate(r, obj);
    if (saved) saved(ctx, obj);
}

int sis315_render_install(GLcontext *ctx, struct sis315_render *r)
{
    static const struct tnl_pipeline_stage *pipeline[] = {
        &_tnl_vertex_transform_stage, &_tnl_normal_transform_stage, &_tnl_lighting_stage,
        &_tnl_fog_coordinate_stage, &_tnl_texgen_stage, &_tnl_texture_transform_stage,
        &_tnl_point_attenuation_stage, &_tnl_vertex_program_stage, &sis315_stage, &_tnl_render_stage, 0};
    struct swrast_device_driver *sw;
    unsigned slot = CONTEXTS;
    if (!ctx || !r || !r->hooks.submit || !r->hooks.upload || !r->heap_bytes) return -EINVAL;
    for (unsigned i = 0; i < CONTEXTS; ++i)
        if (!contexts[i].ctx && slot == CONTEXTS) slot = i;
    if (slot == CONTEXTS) return -ENOSPC;
    contexts[slot].ctx = ctx;
    contexts[slot].r = r;
    r->target.colour_offset = r->back_offset;
    r->saved[SAVED_CLEAR] = (void *)ctx->Driver.Clear;
    r->saved[SAVED_FINISH] = (void *)ctx->Driver.Finish;
    r->saved[SAVED_FLUSH] = (void *)ctx->Driver.Flush;
    r->saved[SAVED_TEXIMAGE2D] = (void *)ctx->Driver.TexImage2D;
    r->saved[SAVED_TEXSUBIMAGE2D] = (void *)ctx->Driver.TexSubImage2D;
    r->saved[SAVED_COPYTEX] = (void *)ctx->Driver.CopyTexSubImage2D;
    r->saved[SAVED_DELETETEXTURE] = (void *)ctx->Driver.DeleteTexture;
    ctx->Driver.Clear = clear;
    ctx->Driver.Finish = finish;
    ctx->Driver.Flush = flush;
    ctx->Driver.TexImage2D = tex_image_2d;
    ctx->Driver.TexSubImage2D = tex_sub_image_2d;
    ctx->Driver.CopyTexSubImage2D = copy_tex_sub_image_2d;
    ctx->Driver.DeleteTexture = delete_texture;
    sw = _swrast_GetDeviceDriverReference(ctx);
    r->saved[SAVED_SPANSTART] = (void *)sw->SpanRenderStart;
    sw->SpanRenderStart = span_start;
    _tnl_destroy_pipeline(ctx);
    _tnl_install_pipeline(ctx, pipeline);
    return 0;
}

void sis315_render_uninstall(GLcontext *ctx)
{
    for (unsigned i = 0; i < CONTEXTS; ++i)
        if (contexts[i].ctx == ctx) {
            struct sis315_render *r = contexts[i].r;
            (void)sis315_render_flush(r);
            /* Mesa's own hooks again: the context's destruction deletes its texture objects
             * through Driver.DeleteTexture after this record is gone. */
            ctx->Driver.Clear = (void (*)(GLcontext *, GLbitfield))r->saved[SAVED_CLEAR];
            ctx->Driver.Finish = (void (*)(GLcontext *))r->saved[SAVED_FINISH];
            ctx->Driver.Flush = (void (*)(GLcontext *))r->saved[SAVED_FLUSH];
            ctx->Driver.TexImage2D = (void (*)(GLcontext *, GLenum, GLint, GLint, GLint, GLint, GLint, GLenum,
                                               GLenum, const GLvoid *, const struct gl_pixelstore_attrib *,
                                               struct gl_texture_object *, struct gl_texture_image *))
                                         r->saved[SAVED_TEXIMAGE2D];
            ctx->Driver.TexSubImage2D = (void (*)(GLcontext *, GLenum, GLint, GLint, GLint, GLsizei, GLsizei,
                                                  GLenum, GLenum, const GLvoid *,
                                                  const struct gl_pixelstore_attrib *, struct gl_texture_object *,
                                                  struct gl_texture_image *))r->saved[SAVED_TEXSUBIMAGE2D];
            ctx->Driver.CopyTexSubImage2D = (void (*)(GLcontext *, GLenum, GLint, GLint, GLint, GLint, GLint,
                                                      GLsizei, GLsizei))r->saved[SAVED_COPYTEX];
            ctx->Driver.DeleteTexture = (void (*)(GLcontext *, struct gl_texture_object *))
                                            r->saved[SAVED_DELETETEXTURE];
            _swrast_GetDeviceDriverReference(ctx)->SpanRenderStart =
                (void (*)(GLcontext *))r->saved[SAVED_SPANSTART];
            contexts[i].ctx = 0;
            contexts[i].r = 0;
        }
}
