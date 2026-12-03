/* SPDX-License-Identifier: MIT
 * CiukiOS addition (fx-sis315 rounds 2-3): the SiS 315/330 renderer inside Mesa 6.5.3. See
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
#include "dispatch.h"
#include "enable.h"
#include "stencil.h"
#include "attrib.h"
#include "rastpos.h"
#include "drawpix.h"
#include "image.h"
#include "imports.h"
#include "light.h"
#include "math/m_matrix.h"
#include "blend.h"
#include "matrix.h"
#include "vbo/vbo_context.h"
#include "vtxfmt.h"
#include "lines.h"
#include "polygon.h"
#include "texstate.h"
#include "buffers.h"
#include "accum.h"
#include "depth.h"
#include "clip.h"
#include "feedback.h"
#include "hint.h"
#include "points.h"
#include "extensions.h"
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-parameter" /* an upstream inline stub in teximage.h */
#include "teximage.h"
#pragma GCC diagnostic pop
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

/* Round 10 (spec 5.1): the entry points after every call of which sisgl.dll runs its lighting
 * validation, a call that leaves the value unchanged included [C:zlitcm, zlitcm2]; glLightfv,
 * glLightiv, glViewport, glHint, glRenderMode, glEnable/glDisable, the stencil calls, glPopAttrib
 * and glBitmap have wrappers of their own below. */
#define SIS315_TRIGGER_ENTRIES(X)                                                                      \
    X(Lightf, (GLenum l, GLenum p, GLfloat v), (l, p, v))                                              \
    X(Lighti, (GLenum l, GLenum p, GLint v), (l, p, v))                                                \
    X(LightModelf, (GLenum p, GLfloat v), (p, v))                                                      \
    X(LightModelfv, (GLenum p, const GLfloat *v), (p, v))                                              \
    X(LightModeli, (GLenum p, GLint v), (p, v))                                                        \
    X(LightModeliv, (GLenum p, const GLint *v), (p, v))                                                \
    X(ShadeModel, (GLenum m), (m))                                                                     \
    X(ColorMask, (GLboolean a, GLboolean b, GLboolean c, GLboolean d), (a, b, c, d))                   \
    X(LineStipple, (GLint f, GLushort pattern), (f, pattern))                                          \
    X(TexGend, (GLenum c, GLenum p, GLdouble v), (c, p, v))                                            \
    X(TexGendv, (GLenum c, GLenum p, const GLdouble *v), (c, p, v))                                    \
    X(TexGenf, (GLenum c, GLenum p, GLfloat v), (c, p, v))                                             \
    X(TexGenfv, (GLenum c, GLenum p, const GLfloat *v), (c, p, v))                                     \
    X(TexGeni, (GLenum c, GLenum p, GLint v), (c, p, v))                                               \
    X(TexGeniv, (GLenum c, GLenum p, const GLint *v), (c, p, v))                                       \
    X(DrawBuffer, (GLenum b), (b))                                                                     \
    X(ReadBuffer, (GLenum b), (b))                                                                     \
    X(ClearAccum, (GLfloat r0, GLfloat g, GLfloat b, GLfloat a), (r0, g, b, a))                        \
    X(ClearDepth, (GLclampd d), (d))                                                                   \
    X(IndexMask, (GLuint m), (m))                                                                      \
    X(LogicOp, (GLenum o), (o))                                                                        \
    X(ClipPlane, (GLenum plane, const GLdouble *e), (plane, e))                                        \
    X(PopClientAttrib, (void), ())

/* Saved driver hooks and dispatch entries (r->saved[]). */
#define SIS315_SAVED_SLOT(name, params, args) SAVED_T_##name,
enum { SAVED_CLEAR, SAVED_FINISH, SAVED_FLUSH, SAVED_TEXIMAGE2D, SAVED_TEXSUBIMAGE2D,
       SAVED_DELETETEXTURE, SAVED_SPANSTART, SAVED_COPYTEX, SAVED_GL_ENABLE, SAVED_GL_DISABLE,
       SAVED_GL_CLEARSTENCIL, SAVED_GL_STENCILFUNC, SAVED_GL_STENCILOP, SAVED_GL_STENCILMASK,
       SAVED_GL_POPATTRIB, SAVED_DRAWPIXELS, SAVED_COPYPIXELS, SAVED_BITMAP,
       SAVED_GL_STENCILFUNCSEP, SAVED_GL_STENCILOPSEP, SAVED_GL_STENCILMASKSEP, SAVED_READPIXELS,
       SAVED_GL_BITMAP, SAVED_GL_LIGHTFV, SAVED_GL_LIGHTIV, SAVED_GL_VIEWPORT, SAVED_GL_BEGIN,
       SAVED_GL_HINT, SAVED_GL_RENDERMODE, SAVED_GL_COLORMATERIAL, SAVED_GL_MATERIALI, SAVED_GL_MATERIALIV,
       SAVED_GETSTRING,
       SIS315_TRIGGER_ENTRIES(SIS315_SAVED_SLOT)
       SAVED_COUNT };
#undef SIS315_SAVED_SLOT
typedef char saved_slots_fit[SAVED_COUNT <= sizeof ((struct sis315_render *)0)->saved /
                                             sizeof ((struct sis315_render *)0)->saved[0] ? 1 : -1];

/* ---- submission ---------------------------------------------------------------------- */

/* Round 11 (spec 4, "Packet boundaries"): the open vertex packet, sisgl.dll's vertex block. */
static int emit_batch(struct sis315_stream *s, void *arg);
static int close_packet(struct sis315_render *r);

/* The stream as it stands (the open packet stays open). */
static int submit_stream(struct sis315_render *r)
{
    struct sis315_stream s;
    int e;
    if (!r->count) return 0;
    s = (struct sis315_stream){r->words, r->count, SIS315_RENDER_WORDS};
    e = sis315_emit_pad(&s);
    if (!e) e = r->hooks.submit(r->hooks.ctx, r->words, s.count);
    r->count = 0;
    r->drawn = 0;               /* round 13: the next submission starts without a draw's block */
    r->block_extra_words = 0;
    if (e && !r->error) r->error = e;
    else if (!e) r->submissions++;
    return e;
}

/* The open packet first, then the stream. */
int sis315_render_flush(struct sis315_render *r)
{
    int e, e2;
    if (!r) return -EINVAL;
    e = close_packet(r);
    e2 = submit_stream(r);
    return e ? e : e2;
}

/* Appends with an initialisation block at the start of every submission; submits and retries
 * once when the stream is full. Every record other than a draw of the open packet closes that
 * packet first, so the stream keeps the GL order. */
typedef int (*emitter)(struct sis315_stream *, void *);
static int append(struct sis315_render *r, emitter fn, void *arg)
{
    if (fn != emit_batch) {
        int e = close_packet(r);
        if (e) return e;
    }
    for (int attempt = 0; attempt < 2; ++attempt) {
        struct sis315_stream s = {r->words, r->count, SIS315_RENDER_WORDS - 4u};
        int e = 0;
        if (!s.count) e = sis315_emit_init(&s, &r->target);
        if (!e) e = fn(&s, arg);
        if (!e) { r->count = s.count; return 0; }
        if (e != -ENOSPC || !r->count) return e;
        e = submit_stream(r);
        if (e) return e;
    }
    return -ENOSPC;
}

/* ---- the 24/8 depth layout (spec 6.2, rounds 4-5) ---------------------------------------- */

/* sisgl.dll keeps the 24/8 surface in the 32-bit layout (0x8B08 0xF08/0xF18, depth cleared with the
 * 2D fill) until the context's first stencil use: glEnable(GL_STENCIL_TEST) (its glEnable at
 * 0x69103B56) or glClearStencil with a value that is non-zero in the stencil bits (0x6910055A).
 * Both call 0x69077BB4, which runs once per context (flag 0x10 of its context byte +0x15F85), only
 * in GL_RENDER mode and with a stencil buffer: it shifts every word of the depth buffer right by
 * two, shifts its depth clear value the same way and programs the stencil layout 0xF0B/0xF1F,
 * which then stays for the context. Nothing else switches (round 5, the zsel captures: calls made
 * in GL_SELECT leave the surface in the 32-bit layout for good, stencil clears then emit nothing).
 * CiukiOS does the same, from the same two entry points (gl_enable, gl_clear_stencil below).
 * 1 when the surface is in the stencil layout. */
static int stencil_layout(GLcontext *ctx, struct sis315_render *r)
{
    int e;
    if (r->target.depth_mode != SIS315_Z24S8) return 0;
    if (r->target.stencil_layout) return 1;
    if (ctx->RenderMode != GL_RENDER || !ctx->Visual.stencilBits || !r->hooks.stencil_layout) return 0;
    /* Draws already in the stream run on the 32-bit layout before the CPU converts the words. */
    e = sis315_render_flush(r);
    if (!e) e = r->hooks.stencil_layout(r->hooks.ctx);
    if (e) {
        if (!r->error) r->error = e;
        return 0;
    }
    r->target.stencil_layout = 1;
    r->layout_switches++;
    return 1;
}

/* The 0x8B0C shadow (spec 6.2, round 5). sisgl.dll keeps the register's value in its context
 * (+0x157AC): 0xFFFFFFFF at creation (0x69017DC3); its stencil derive (0x690778D0, called in the
 * validation pass at 0x69097747) moves the write mask into bits [31:24]; the depth validation that
 * follows (0x69070E74, at 0x69097757) writes 0xFF000000 when stencil is on and depth is not
 * written. The vendor-harness captures (zso_*) show the derive after every glStencilFunc,
 * glStencilOp, glStencilMask, glClearStencil, glEnable/glDisable(GL_STENCIL_TEST) and glPopAttrib,
 * redundant ones included, and never after depth calls or glClear; the validation runs at every
 * draw and every glClear. */
static void zs_update(GLcontext *ctx, struct sis315_render *r)
{
    r->zs_word = sis315_zs_validate(r->zs_word, r->zs_derive, ctx->Stencil.WriteMask[0] & 0xffu,
                                    ctx->Stencil.Enabled && ctx->Visual.stencilBits,
                                    ctx->Depth.Test && ctx->Depth.Mask);
    r->zs_derive = 0;
}
static void zs_validate(GLcontext *ctx, struct sis315_render *r)
{
    if (r->target.depth_mode != SIS315_Z24S8 || ctx->RenderMode != GL_RENDER) return;
    zs_update(ctx, r);
}

/* Mesa drops redundant state calls before its Driver hooks; the ICD acts on every call, so these
 * wrap the context's dispatch table (ctx->Exec: direct calls and display-list execution). */
static struct sis315_render *wrapped(GLcontext **out)
{
    GET_CURRENT_CONTEXT(ctx);
    *out = ctx;
    return ctx ? lookup(ctx) : 0;
}
static int outside_begin_end(GLcontext *ctx) { return ctx->Driver.CurrentExecPrimitive == PRIM_OUTSIDE_BEGIN_END; }
/* Round 11 (spec 4, "Packet boundaries"): a GL call after which sisgl.dll closes its vertex packet.
 * Called after Mesa's own call: the vertices before the call are drawn first (Mesa flushes them
 * itself on a state change; an unchanged value leaves them buffered, so they are flushed here) and
 * the packet holding them is closed. end_batch: the call also ends the colour-material batch (the
 * next packet takes the colour-material colour again, spec 5.1) [C:zpkc]. */
static void call_close(GLcontext *ctx, struct sis315_render *r, int end_batch)
{
    if (!r || !outside_begin_end(ctx)) return;
    if (ctx->Driver.NeedFlush) ctx->Driver.FlushVertices(ctx, FLUSH_STORED_VERTICES | FLUSH_UPDATE_CURRENT);
    (void)close_packet(r);
    if (end_batch) r->batch_open = 0;
}
/* A call after which sisgl.dll runs its lighting validation (spec 5.1). On class 0x800 every one
 * also closes the packet, an unchanged value included [C:zpkt, zpku: the probes of LIT_TRIGGERS,
 * LIT_TRIGGERS2 and LIT_SAME2 split on class 0x800 only]. */
static void light_trigger(GLcontext *ctx, struct sis315_render *r)
{
    if (r->target.chip_class == SIS315_CLASS_330) call_close(ctx, r, 0);
    r->light_pending = 1;
}
/* glEnable/glDisable of cap, before Mesa's call: 2 closes the packet and ends the batch, 1 closes
 * it, 0 neither [C:zpkt, zpku, zpkc]. Both classes: GL_SCISSOR_TEST at every call; the polygon
 * offset modes and GL_TEXTURE_GEN_S/T of the active unit when the state changes; glEnable
 * (GL_COLOR_MATERIAL) at every call (with the batch). Class 0x800 also: GL_LINE_STIPPLE when it
 * changes, GL_VERTEX_PROGRAM_POINT_SIZE_ARB at every call. */
static int cap_close(GLcontext *ctx, const struct sis315_render *r, GLenum cap, int enable)
{
    GLuint gen = ctx->Texture.Unit[ctx->Texture.CurrentUnit].TexGenEnabled;
    int c330 = r->target.chip_class == SIS315_CLASS_330;
    switch (cap) {
    case GL_SCISSOR_TEST: return 1;
    case GL_POLYGON_OFFSET_FILL: return !enable != !ctx->Polygon.OffsetFill;
    case GL_POLYGON_OFFSET_LINE: return !enable != !ctx->Polygon.OffsetLine;
    case GL_POLYGON_OFFSET_POINT: return !enable != !ctx->Polygon.OffsetPoint;
    case GL_TEXTURE_GEN_S: return !enable != !(gen & S_BIT);
    case GL_TEXTURE_GEN_T: return !enable != !(gen & T_BIT);
    case GL_COLOR_MATERIAL: return enable ? 2 : 0;
    case GL_LINE_STIPPLE: return c330 && !enable != !ctx->Line.StippleFlag;
    case GL_VERTEX_PROGRAM_POINT_SIZE_ARB: return c330;
    default: return 0;
    }
}
/* Rounds 9 and 10 (spec 5.1): whether glEnable (enable 1) or glDisable of cap makes sisgl.dll run
 * its lighting validation, decided before Mesa's call [C:zlitcm, zlitcm2, zlitcm2 c2_same*]:
 * - every call, an unchanged state included, for the capabilities listed in the switch;
 * - lights and clip planes: every glEnable, a glDisable only of an enabled one [D:0x69103F67,
 *   0x69103EFA-0x6910404C];
 * - GL_LINE_STIPPLE: a change, on class 0x400 only [D:0x69103A37-0x69103A9F, 0x6910420C-0x69104269];
 * - the others (alpha test, blending, culling, depth test, fog, scissor, texturing, polygon offset,
 *   multisampling, the vertex-program point-size and two-side modes): never. */
static int light_cap(GLcontext *ctx, const struct sis315_render *r, GLenum cap, int enable)
{
    switch (cap) {
    case GL_LIGHTING: case GL_COLOR_MATERIAL: case GL_NORMALIZE: case GL_RESCALE_NORMAL: case GL_STENCIL_TEST:
    case GL_DITHER: case GL_LINE_SMOOTH: case GL_POINT_SMOOTH: case GL_POLYGON_SMOOTH: case GL_POLYGON_STIPPLE:
    case GL_TEXTURE_GEN_S: case GL_TEXTURE_GEN_T: case GL_TEXTURE_GEN_R: case GL_TEXTURE_GEN_Q:
    case GL_AUTO_NORMAL: case GL_COLOR_LOGIC_OP: case GL_INDEX_LOGIC_OP: case GL_COLOR_SUM_EXT:
    case GL_VERTEX_PROGRAM_ARB:
        return 1;
    case GL_LINE_STIPPLE:
        return r->target.chip_class == SIS315_CLASS_325 && !enable != !ctx->Line.StippleFlag;
    default:
        break;
    }
    if ((cap >= GL_MAP1_COLOR_4 && cap <= GL_MAP1_VERTEX_4) || (cap >= GL_MAP2_COLOR_4 && cap <= GL_MAP2_VERTEX_4))
        return 1;
    if (cap >= GL_LIGHT0 && cap <= GL_LIGHT7) return enable || ctx->Light.Light[cap - GL_LIGHT0].Enabled;
    if (cap >= GL_CLIP_PLANE0 && cap <= GL_CLIP_PLANE5)
        return enable || ((ctx->Transform.ClipPlanesEnabled >> (cap - GL_CLIP_PLANE0)) & 1u);
    return 0;
}
static void GLAPIENTRY gl_enable(GLenum cap)
{
    GLcontext *ctx;
    struct sis315_render *r = wrapped(&ctx);
    int light = r && outside_begin_end(ctx) && light_cap(ctx, r, cap, 1);
    int close = r ? cap_close(ctx, r, cap, 1) : 0;
    if (r && cap == GL_STENCIL_TEST && outside_begin_end(ctx)) {
        (void)stencil_layout(ctx, r);
        r->zs_derive = 1;
    }
    if (r) ((void (GLAPIENTRY *)(GLenum))r->saved[SAVED_GL_ENABLE])(cap);
    else _mesa_Enable(cap);
    /* after Mesa's call: it draws the vertices before the change first */
    if (close) call_close(ctx, r, close == 2);
    if (light) light_trigger(ctx, r);
}
static void GLAPIENTRY gl_disable(GLenum cap)
{
    GLcontext *ctx;
    struct sis315_render *r = wrapped(&ctx);
    int light = r && outside_begin_end(ctx) && light_cap(ctx, r, cap, 0);
    int close = r ? cap_close(ctx, r, cap, 0) : 0;
    if (r && cap == GL_STENCIL_TEST && outside_begin_end(ctx)) r->zs_derive = 1;
    if (r) ((void (GLAPIENTRY *)(GLenum))r->saved[SAVED_GL_DISABLE])(cap);
    else _mesa_Disable(cap);
    if (close) call_close(ctx, r, close == 2);
    if (light) light_trigger(ctx, r);
}
/* Round 9 (spec 5.1): the ICD computes a light's eye position and spot direction when they are
 * specified, with its own arithmetic; Mesa keeps only its own eye values. The wrappers repeat the
 * ICD's computation from the parameters and the model-view in force. */
static void light_record(GLcontext *ctx, struct sis315_render *r, GLenum light, GLenum pname, const GLfloat *p)
{
    unsigned l = (unsigned)(light - GL_LIGHT0);
    const GLfloat *m = ctx->ModelviewMatrixStack.Top->m;
    struct sis315_render_light *x;
    if (l >= SIS315_LIGHTS || !p || !outside_begin_end(ctx)) return;
    light_trigger(ctx, r); /* every glLight* call validates [C:zlitcm] */
    x = &r->lights[l];
    if (pname == GL_POSITION) {
        sis315_light_eye_position(m, p, x->position);
        memcpy(x->mesa_position, ctx->Light.Light[l].EyePosition, sizeof x->mesa_position);
        x->position_valid = 1;
    } else if (pname == GL_SPOT_DIRECTION) {
        float inv[16];
        x->direction_valid = sis315_icd_inverse(m, inv);
        if (x->direction_valid) sis315_light_eye_direction(inv, p, x->direction);
        memcpy(x->mesa_direction, ctx->Light.Light[l].EyeDirection, sizeof x->mesa_direction);
    }
}
static void GLAPIENTRY gl_lightfv(GLenum light, GLenum pname, const GLfloat *params)
{
    GLcontext *ctx;
    struct sis315_render *r = wrapped(&ctx);
    if (!r) { _mesa_Lightfv(light, pname, params); return; }
    ((void (GLAPIENTRY *)(GLenum, GLenum, const GLfloat *))r->saved[SAVED_GL_LIGHTFV])(light, pname, params);
    light_record(ctx, r, light, pname, params);
}
static void GLAPIENTRY gl_lightiv(GLenum light, GLenum pname, const GLint *params)
{
    GLcontext *ctx;
    struct sis315_render *r = wrapped(&ctx);
    GLfloat f[4];
    if (!r) { _mesa_Lightiv(light, pname, params); return; }
    ((void (GLAPIENTRY *)(GLenum, GLenum, const GLint *))r->saved[SAVED_GL_LIGHTIV])(light, pname, params);
    /* Mesa's _mesa_Lightiv converts positions and directions with a plain cast. */
    if (params && (pname == GL_POSITION || pname == GL_SPOT_DIRECTION)) {
        for (unsigned i = 0; i < (pname == GL_POSITION ? 4u : 3u); ++i) f[i] = (GLfloat)params[i];
        light_record(ctx, r, light, pname, f);
    } else if (outside_begin_end(ctx)) {
        light_trigger(ctx, r);
    }
}
/* The entry points of SIS315_TRIGGER_ENTRIES: every call validates [C:zlitcm, zlitcm2]. glMaterial*,
 * glColorMaterial, glFrontFace, the matrices, fog, culling, blending, the depth and alpha tests,
 * texture parameters and images, the pixel transfer and store calls, the vertex arrays, the
 * current attributes and the list calls themselves do not (a list replays what it holds). */
#define SIS315_TRIGGER_WRAPPER(name, params, args)                                                    \
    static void GLAPIENTRY gl_##name params                                                          \
    {                                                                                                \
        GLcontext *ctx;                                                                              \
        struct sis315_render *r = wrapped(&ctx);                                                     \
        if (!r) { _mesa_##name args; return; }                                                       \
        ((void (GLAPIENTRY *) params)r->saved[SAVED_T_##name]) args;                                 \
        if (outside_begin_end(ctx)) light_trigger(ctx, r);                                           \
    }
SIS315_TRIGGER_ENTRIES(SIS315_TRIGGER_WRAPPER)
#undef SIS315_TRIGGER_WRAPPER
/* glViewport validates only when the viewport changes [C:zlitcm/cm_probe35, zlitcm2/c2_same16]. */
static void GLAPIENTRY gl_viewport(GLint x, GLint y, GLsizei w, GLsizei h)
{
    GLcontext *ctx;
    struct sis315_render *r = wrapped(&ctx);
    int changed;
    if (!r) { _mesa_Viewport(x, y, w, h); return; }
    changed = ctx->Viewport.X != x || ctx->Viewport.Y != y || ctx->Viewport.Width != w || ctx->Viewport.Height != h;
    ((void (GLAPIENTRY *)(GLint, GLint, GLsizei, GLsizei))r->saved[SAVED_GL_VIEWPORT])(x, y, w, h);
    /* Round 11: a changed viewport also closes the packet, both classes [C:zpkt/l_s30, l_q16]. */
    if (changed) call_close(ctx, r, 0);
    if (changed && outside_begin_end(ctx)) light_trigger(ctx, r);
}
/* glHint validates for GL_PERSPECTIVE_CORRECTION_HINT, GL_GENERATE_MIPMAP_HINT_SGIS and
 * GL_TEXTURE_COMPRESSION_HINT_ARB with a valid mode [D:0x69100EFC-0x69100FF4; C:zlitcm2/c2_probe40,
 * c2_probe160-165]; the smoothing and fog hints set other state. */
static void GLAPIENTRY gl_hint(GLenum target, GLenum mode)
{
    GLcontext *ctx;
    struct sis315_render *r = wrapped(&ctx);
    if (!r) { _mesa_Hint(target, mode); return; }
    ((void (GLAPIENTRY *)(GLenum, GLenum))r->saved[SAVED_GL_HINT])(target, mode);
    /* Round 11: class 0x800 closes the packet at every GL_POINT_SMOOTH_HINT [C:zpkt/l_p160, l_r30]. */
    if (r->target.chip_class == SIS315_CLASS_330 && target == GL_POINT_SMOOTH_HINT && mode >= GL_DONT_CARE &&
        mode <= GL_NICEST)
        call_close(ctx, r, 0);
    if (outside_begin_end(ctx) && mode >= GL_DONT_CARE && mode <= GL_NICEST &&
        (target == GL_PERSPECTIVE_CORRECTION_HINT || target == GL_GENERATE_MIPMAP_HINT_SGIS ||
         target == GL_TEXTURE_COMPRESSION_HINT_ARB))
        light_trigger(ctx, r);
}
/* glRenderMode validates [D:0x69087471; C:zlitcm2/c2_probe67, c2_probe68, c2_same38]. */
static GLint GLAPIENTRY gl_render_mode(GLenum mode)
{
    GLcontext *ctx;
    struct sis315_render *r = wrapped(&ctx);
    GLint result;
    if (!r) return _mesa_RenderMode(mode);
    result = ((GLint (GLAPIENTRY *)(GLenum))r->saved[SAVED_GL_RENDERMODE])(mode);
    if (outside_begin_end(ctx)) light_trigger(ctx, r);
    return result;
}
/* Round 11 (spec 4, "Packet boundaries"): the other GL calls after which sisgl.dll closes its
 * vertex packet, both classes [C:zpkt, zpku: the probes c29, p45, p122, p124-p129, p131-p133, r5-r13,
 * r15, r23, r33]. These matrix entry points close it at every call while the matrix mode is
 * GL_MODELVIEW or GL_PROJECTION (a texture matrix keeps it open [C:l_p130, l_r14], glPushMatrix
 * alone too [C:l_r32]); glDepthRange and glPolygonStipple close it at every call. */
#define SIS315_MATRIX_ENTRIES(X)                                                                       \
    X(LoadIdentity, (void), ())                                                                        \
    X(LoadMatrixf, (const GLfloat *m), (m))                                                            \
    X(LoadMatrixd, (const GLdouble *m), (m))                                                           \
    X(MultMatrixf, (const GLfloat *m), (m))                                                            \
    X(MultMatrixd, (const GLdouble *m), (m))                                                           \
    X(Rotatef, (GLfloat a, GLfloat x, GLfloat y, GLfloat z), (a, x, y, z))                             \
    X(Rotated, (GLdouble a, GLdouble x, GLdouble y, GLdouble z), (a, x, y, z))                         \
    X(Scalef, (GLfloat x, GLfloat y, GLfloat z), (x, y, z))                                            \
    X(Scaled, (GLdouble x, GLdouble y, GLdouble z), (x, y, z))                                         \
    X(Translatef, (GLfloat x, GLfloat y, GLfloat z), (x, y, z))                                        \
    X(Translated, (GLdouble x, GLdouble y, GLdouble z), (x, y, z))                                     \
    X(Frustum, (GLdouble l, GLdouble r0, GLdouble b, GLdouble t, GLdouble n, GLdouble f), (l, r0, b, t, n, f)) \
    X(Ortho, (GLdouble l, GLdouble r0, GLdouble b, GLdouble t, GLdouble n, GLdouble f), (l, r0, b, t, n, f))   \
    X(PopMatrix, (void), ())                                                                           \
    X(LoadTransposeMatrixfARB, (const GLfloat *m), (m))                                                \
    X(LoadTransposeMatrixdARB, (const GLdouble *m), (m))                                               \
    X(MultTransposeMatrixfARB, (const GLfloat *m), (m))                                                \
    X(MultTransposeMatrixdARB, (const GLdouble *m), (m))
#define SIS315_MATRIX_WRAPPER(name, params, args)                                                     \
    static void GLAPIENTRY mx_##name params                                                          \
    {                                                                                                \
        GLcontext *ctx;                                                                              \
        struct sis315_render *r = wrapped(&ctx);                                                     \
        GLenum mode = ctx ? ctx->Transform.MatrixMode : 0;                                           \
        _mesa_##name args;                                                                           \
        if (r && (mode == GL_MODELVIEW || mode == GL_PROJECTION)) call_close(ctx, r, 0);             \
    }
SIS315_MATRIX_ENTRIES(SIS315_MATRIX_WRAPPER)
#undef SIS315_MATRIX_WRAPPER
static void GLAPIENTRY gl_depth_range(GLclampd n, GLclampd f)
{
    GLcontext *ctx;
    struct sis315_render *r = wrapped(&ctx);
    _mesa_DepthRange(n, f);
    if (r) call_close(ctx, r, 0);
}
static void GLAPIENTRY gl_polygon_stipple(const GLubyte *mask)
{
    GLcontext *ctx;
    struct sis315_render *r = wrapped(&ctx);
    _mesa_PolygonStipple(mask);
    if (r) call_close(ctx, r, 0);
    if (r && outside_begin_end(ctx)) light_trigger(ctx, r); /* round 10 [C:zlitcm2/c2_probe45] */
}
/* glPolygonOffset closes the packet when the offset changes [C:zpkt/l_p133, l_r16]; the EXT form
 * is the same call with the bias scaled as Mesa scales it. */
static void polygon_offset(GLfloat factor, GLfloat units, int ext)
{
    GLcontext *ctx;
    struct sis315_render *r = wrapped(&ctx);
    int changed = 0;
    if (r) {
        GLfloat u = ext ? units * ctx->DrawBuffer->_DepthMaxF : units;
        changed = ctx->Polygon.OffsetFactor != factor || ctx->Polygon.OffsetUnits != u;
    }
    if (ext) _mesa_PolygonOffsetEXT(factor, units);
    else _mesa_PolygonOffset(factor, units);
    if (changed) call_close(ctx, r, 0);
}
static void GLAPIENTRY gl_polygon_offset(GLfloat factor, GLfloat units) { polygon_offset(factor, units, 0); }
static void GLAPIENTRY gl_polygon_offset_ext(GLfloat factor, GLfloat bias) { polygon_offset(factor, bias, 1); }
/* glAccum closes the packet and ends the batch [C:zpkt/l_p80, zpkc/k33; zpka with an accumulation
 * buffer]. */
/* glCopyTexSubImage2D closes the packet and ends the batch at every call, also one that fails
 * (no texture image) before Mesa reaches the driver hook [C:zpkc/k30, zpkt/l_p66]. */
static void GLAPIENTRY gl_copy_tex_sub_image_2d(GLenum target, GLint level, GLint xo, GLint yo, GLint x, GLint y,
                                                GLsizei w, GLsizei h)
{
    GLcontext *ctx;
    struct sis315_render *r = wrapped(&ctx);
    _mesa_CopyTexSubImage2D(target, level, xo, yo, x, y, w, h);
    if (r) call_close(ctx, r, 1);
}
/* Round 12: the other copy-texture calls do the same, each at every call, also one that fails (level
 * -1, a wrong target) [C:zpkm/m_pk0-m_pk5, m_probe0-m_probe5: no lighting validation]. */
#define SIS315_COPYTEX_ENTRIES(X)                                                                      \
    X(CopyTexImage1D, (GLenum t, GLint l, GLenum f, GLint x, GLint y, GLsizei w, GLint b), (t, l, f, x, y, w, b)) \
    X(CopyTexImage2D, (GLenum t, GLint l, GLenum f, GLint x, GLint y, GLsizei w, GLsizei h, GLint b),   \
      (t, l, f, x, y, w, h, b))                                                                       \
    X(CopyTexSubImage1D, (GLenum t, GLint l, GLint xo, GLint x, GLint y, GLsizei w), (t, l, xo, x, y, w)) \
    X(CopyTexSubImage3D, (GLenum t, GLint l, GLint xo, GLint yo, GLint zo, GLint x, GLint y, GLsizei w, GLsizei h), \
      (t, l, xo, yo, zo, x, y, w, h))
#define SIS315_COPYTEX_WRAPPER(name, params, args)                                                    \
    static void GLAPIENTRY ct_##name params                                                          \
    {                                                                                                \
        GLcontext *ctx;                                                                              \
        struct sis315_render *r = wrapped(&ctx);                                                     \
        _mesa_##name args;                                                                           \
        if (r) call_close(ctx, r, 1);                                                                \
    }
SIS315_COPYTEX_ENTRIES(SIS315_COPYTEX_WRAPPER)
#undef SIS315_COPYTEX_WRAPPER
static void GLAPIENTRY gl_accum(GLenum op, GLfloat value)
{
    GLcontext *ctx;
    struct sis315_render *r = wrapped(&ctx);
    _mesa_Accum(op, value);
    if (r) call_close(ctx, r, 1);
}
/* Class 0x800 closes the packet at every point-parameter call [C:zpkt/l_p153, l_p154, l_r28, l_r29]. */
#define SIS315_POINT_ENTRIES(X)                                                                        \
    X(PointParameterfEXT, (GLenum p, GLfloat v), (p, v))                                               \
    X(PointParameterfvEXT, (GLenum p, const GLfloat *v), (p, v))                                       \
    X(PointParameteriNV, (GLenum p, GLint v), (p, v))                                                  \
    X(PointParameterivNV, (GLenum p, const GLint *v), (p, v))
#define SIS315_POINT_WRAPPER(name, params, args)                                                      \
    static void GLAPIENTRY pt_##name params                                                          \
    {                                                                                                \
        GLcontext *ctx;                                                                              \
        struct sis315_render *r = wrapped(&ctx);                                                     \
        _mesa_##name args;                                                                           \
        if (r && r->target.chip_class == SIS315_CLASS_330) call_close(ctx, r, 0);                    \
    }
SIS315_POINT_ENTRIES(SIS315_POINT_WRAPPER)
#undef SIS315_POINT_WRAPPER

/* Round 10 (spec 5.1): the ICD's colour-material colour (r->cm_colour). glBegin and the colour
 * calls are vertex-format entries: they are replaced in vbo's GLvertexformat, which Mesa installs
 * into the dispatch itself (vbo's functions are the same for every context). vbo's glBegin
 * re-enters the dispatch after a state update, so the batch colour is taken only when no state
 * update is pending. */
static void (GLAPIENTRY *vbo_begin)(GLenum);
static void (GLAPIENTRY *vbo_color3f)(GLfloat, GLfloat, GLfloat);
static void (GLAPIENTRY *vbo_color3fv)(const GLfloat *);
static void (GLAPIENTRY *vbo_color4f)(GLfloat, GLfloat, GLfloat, GLfloat);
static void (GLAPIENTRY *vbo_color4fv)(const GLfloat *);
static void (GLAPIENTRY *vbo_attr1f)(GLuint, GLfloat);
static void (GLAPIENTRY *vbo_attr1fv)(GLuint, const GLfloat *);
static void (GLAPIENTRY *vbo_attr2f)(GLuint, GLfloat, GLfloat);
static void (GLAPIENTRY *vbo_attr2fv)(GLuint, const GLfloat *);
static void (GLAPIENTRY *vbo_attr3f)(GLuint, GLfloat, GLfloat, GLfloat);
static void (GLAPIENTRY *vbo_attr3fv)(GLuint, const GLfloat *);
static void (GLAPIENTRY *vbo_attr4f)(GLuint, GLfloat, GLfloat, GLfloat, GLfloat);
static void (GLAPIENTRY *vbo_attr4fv)(GLuint, const GLfloat *);
/* The current colour as vbo holds it (its vertex in progress, else the context's). */
static void current_colour(GLcontext *ctx, float *d)
{
    struct vbo_exec_context *exec = &vbo_context(ctx)->exec;
    unsigned size = exec->vtx.attrsz[VBO_ATTRIB_COLOR0];
    const GLfloat *c = size ? exec->vtx.attrptr[VBO_ATTRIB_COLOR0] : ctx->Current.Attrib[VERT_ATTRIB_COLOR0];
    d[0] = c[0];
    d[1] = !size || size > 1 ? c[1] : 0.0f;
    d[2] = !size || size > 2 ? c[2] : 0.0f;
    d[3] = !size || size > 3 ? c[3] : 1.0f;
}
/* A batch's colour: the ICD's colour-material colour as the batch begins, which a pending
 * validation takes from the current colour first [C:zlitva, the a_* and l_* marks]. */
static void open_batch(GLcontext *ctx, struct sis315_render *r)
{
    if (!r->run_open) {
        if (r->light_pending) current_colour(ctx, r->cm_colour);
        r->run_open = 1;
    }
    /* Round 11: the batch lasts until a call that ends it (glFlush, glFinish, the pixel paths,
     * glAccum, a glMaterial change, glPopAttrib of the lighting group, glEnable(GL_COLOR_MATERIAL)),
     * across packets closed for other reasons [C:zpkc]. */
    if (r->batch_open) return;
    memcpy(r->batch_colour, r->cm_colour, sizeof r->batch_colour);
    r->batch_open = 1;
}
/* glColorMaterial does not validate, but with GL_COLOR_MATERIAL on it takes the current colour
 * [D:0x69100637-0x69100656; C:zlitcm/cm_probe0]. */
static void GLAPIENTRY gl_color_material(GLenum face, GLenum mode)
{
    GLcontext *ctx;
    struct sis315_render *r = wrapped(&ctx);
    if (!r) { _mesa_ColorMaterial(face, mode); return; }
    ((void (GLAPIENTRY *)(GLenum, GLenum))r->saved[SAVED_GL_COLORMATERIAL])(face, mode);
    if (outside_begin_end(ctx) && ctx->Light.ColorMaterialEnabled) current_colour(ctx, r->cm_colour);
}
static void GLAPIENTRY gl_begin(GLenum mode)
{
    GLcontext *ctx;
    struct sis315_render *r = wrapped(&ctx);
    if (r && outside_begin_end(ctx) && !ctx->NewState) open_batch(ctx, r);
    vbo_begin(mode);
}
/* glColor* outside glBegin/glEnd sets the colour-material colour; inside, it is a vertex's colour
 * only [C:zlitva/l_between, zlitxp exploration: i_two, i_next, i_nov, v_lo]. */
static void cm_record(unsigned n, GLfloat x, GLfloat y, GLfloat z, GLfloat w)
{
    GLcontext *ctx;
    struct sis315_render *r = wrapped(&ctx);
    if (!r || !outside_begin_end(ctx)) return;
    r->cm_colour[0] = x;
    r->cm_colour[1] = n > 1 ? y : 0.0f;
    r->cm_colour[2] = n > 2 ? z : 0.0f;
    r->cm_colour[3] = n > 3 ? w : 1.0f;
}
static void GLAPIENTRY gl_color3f(GLfloat x, GLfloat y, GLfloat z) { cm_record(3, x, y, z, 1); vbo_color3f(x, y, z); }
static void GLAPIENTRY gl_color3fv(const GLfloat *v) { cm_record(3, v[0], v[1], v[2], 1); vbo_color3fv(v); }
static void GLAPIENTRY gl_color4f(GLfloat x, GLfloat y, GLfloat z, GLfloat w) { cm_record(4, x, y, z, w); vbo_color4f(x, y, z, w); }
static void GLAPIENTRY gl_color4fv(const GLfloat *v) { cm_record(4, v[0], v[1], v[2], v[3]); vbo_color4fv(v); }
/* A display list replays glColor as glVertexAttrib*NV of attribute 3 (Mesa 6.5.3 dlist.c). */
static void GLAPIENTRY gl_attr1f(GLuint i, GLfloat x)
{
    if (i == VERT_ATTRIB_COLOR0) cm_record(1, x, 0, 0, 1);
    vbo_attr1f(i, x);
}
static void GLAPIENTRY gl_attr1fv(GLuint i, const GLfloat *v)
{
    if (i == VERT_ATTRIB_COLOR0) cm_record(1, v[0], 0, 0, 1);
    vbo_attr1fv(i, v);
}
static void GLAPIENTRY gl_attr2f(GLuint i, GLfloat x, GLfloat y)
{
    if (i == VERT_ATTRIB_COLOR0) cm_record(2, x, y, 0, 1);
    vbo_attr2f(i, x, y);
}
static void GLAPIENTRY gl_attr2fv(GLuint i, const GLfloat *v)
{
    if (i == VERT_ATTRIB_COLOR0) cm_record(2, v[0], v[1], 0, 1);
    vbo_attr2fv(i, v);
}
static void GLAPIENTRY gl_attr3f(GLuint i, GLfloat x, GLfloat y, GLfloat z)
{
    if (i == VERT_ATTRIB_COLOR0) cm_record(3, x, y, z, 1);
    vbo_attr3f(i, x, y, z);
}
static void GLAPIENTRY gl_attr3fv(GLuint i, const GLfloat *v)
{
    if (i == VERT_ATTRIB_COLOR0) cm_record(3, v[0], v[1], v[2], 1);
    vbo_attr3fv(i, v);
}
static void GLAPIENTRY gl_attr4f(GLuint i, GLfloat x, GLfloat y, GLfloat z, GLfloat w)
{
    if (i == VERT_ATTRIB_COLOR0) cm_record(4, x, y, z, w);
    vbo_attr4f(i, x, y, z, w);
}
static void GLAPIENTRY gl_attr4fv(GLuint i, const GLfloat *v)
{
    if (i == VERT_ATTRIB_COLOR0) cm_record(4, v[0], v[1], v[2], v[3]);
    vbo_attr4fv(i, v);
}
/* Round 11: glMaterial* outside glBegin/glEnd closes the packet and ends the batch, glMaterialf and
 * glMaterialfv when a value changes, glMateriali and glMaterialiv at every call [C:zpkt/l_c14-l_c17,
 * l_p31, l_p32, l_r0-l_r4; zpkc/k7, k16-k18, k32]. Mesa's glMaterialf/i/iv loop back into the
 * vertex-format glMaterialfv. */
static void (GLAPIENTRY *vbo_materialfv)(GLenum, GLenum, const GLfloat *);
static const GLfloat *current_material(GLcontext *ctx, unsigned attr)
{
    struct vbo_exec_context *exec = &vbo_context(ctx)->exec;
    return exec->vtx.attrsz[VBO_ATTRIB_MAT_FRONT_AMBIENT + attr] ? exec->vtx.attrptr[VBO_ATTRIB_MAT_FRONT_AMBIENT + attr]
                                                                 : ctx->Light.Material.Attrib[attr];
}
static int material_changes(GLcontext *ctx, GLenum face, GLenum pname, const GLfloat *v)
{
    unsigned first, count = 4, sides = face == GL_FRONT ? 1u : face == GL_BACK ? 2u : face == GL_FRONT_AND_BACK ? 3u : 0u;
    int changed = 0;
    switch (pname) {
    case GL_AMBIENT: first = MAT_ATTRIB_FRONT_AMBIENT; break;
    case GL_DIFFUSE: first = MAT_ATTRIB_FRONT_DIFFUSE; break;
    case GL_SPECULAR: first = MAT_ATTRIB_FRONT_SPECULAR; break;
    case GL_EMISSION: first = MAT_ATTRIB_FRONT_EMISSION; break;
    case GL_SHININESS: first = MAT_ATTRIB_FRONT_SHININESS; count = 1; break;
    case GL_COLOR_INDEXES: first = MAT_ATTRIB_FRONT_INDEXES; count = 3; break;
    case GL_AMBIENT_AND_DIFFUSE:
        return material_changes(ctx, face, GL_AMBIENT, v) || material_changes(ctx, face, GL_DIFFUSE, v);
    default: return 0;
    }
    if (!v) return 0;
    for (unsigned side = 0; side < 2; ++side)
        if (sides & (1u << side)) {
            const GLfloat *c = current_material(ctx, first + side);
            for (unsigned i = 0; i < count; ++i) changed |= c[i] != v[i];
        }
    return changed;
}
static void GLAPIENTRY gl_materialfv(GLenum face, GLenum pname, const GLfloat *v)
{
    GLcontext *ctx;
    struct sis315_render *r = wrapped(&ctx);
    int outside = r && outside_begin_end(ctx), changed = outside && material_changes(ctx, face, pname, v);
    vbo_materialfv(face, pname, v);
    if (changed) {
        call_close(ctx, r, 1);
    } else if (outside && ctx->Driver.NeedFlush) {
        /* The value in force: the packet stays open. vbo took the material into its vertex format;
         * the current value goes back to the context, so the next primitives carry no per-vertex
         * material (they would otherwise be lit by Mesa, round 9). */
        ctx->Driver.FlushVertices(ctx, FLUSH_STORED_VERTICES | FLUSH_UPDATE_CURRENT);
    }
}
static void GLAPIENTRY gl_materiali(GLenum face, GLenum pname, GLint v)
{
    GLcontext *ctx;
    struct sis315_render *r = wrapped(&ctx);
    if (!r) return;
    ((void (GLAPIENTRY *)(GLenum, GLenum, GLint))r->saved[SAVED_GL_MATERIALI])(face, pname, v);
    call_close(ctx, r, 1);
}
static void GLAPIENTRY gl_materialiv(GLenum face, GLenum pname, const GLint *v)
{
    GLcontext *ctx;
    struct sis315_render *r = wrapped(&ctx);
    if (!r) return;
    ((void (GLAPIENTRY *)(GLenum, GLenum, const GLint *))r->saved[SAVED_GL_MATERIALIV])(face, pname, v);
    call_close(ctx, r, 1);
}
/* Round 12 (spec 4, "Packet capacity"): sisgl.dll appends a vertex-array draw in chunks of its own
 * (chunk_size); r->arrays marks the pipeline runs of glDrawArrays, glDrawElements and
 * glDrawRangeElements (glMultiDrawArraysEXT and glMultiDrawElementsEXT call them per draw). The
 * vertices buffered before the call are drawn first, as glBegin/glEnd primitives. */
static void (GLAPIENTRY *vbo_draw_arrays)(GLenum, GLint, GLsizei);
static void (GLAPIENTRY *vbo_draw_elements)(GLenum, GLsizei, GLenum, const GLvoid *);
static void (GLAPIENTRY *vbo_draw_range)(GLenum, GLuint, GLuint, GLsizei, GLenum, const GLvoid *);
static struct sis315_render *arrays_begin(void)
{
    GLcontext *ctx;
    struct sis315_render *r = wrapped(&ctx);
    if (r && outside_begin_end(ctx)) {
        if (ctx->Driver.NeedFlush) ctx->Driver.FlushVertices(ctx, FLUSH_STORED_VERTICES | FLUSH_UPDATE_CURRENT);
        r->arrays = 1;
    }
    return r;
}
static void GLAPIENTRY gl_draw_arrays(GLenum mode, GLint first, GLsizei count)
{
    struct sis315_render *r = arrays_begin();
    vbo_draw_arrays(mode, first, count);
    if (r) r->arrays = 0;
}
static void GLAPIENTRY gl_draw_elements(GLenum mode, GLsizei count, GLenum type, const GLvoid *indices)
{
    struct sis315_render *r = arrays_begin();
    vbo_draw_elements(mode, count, type, indices);
    if (r) r->arrays = 0;
}
static void GLAPIENTRY gl_draw_range(GLenum mode, GLuint start, GLuint end, GLsizei count, GLenum type,
                                     const GLvoid *indices)
{
    struct sis315_render *r = arrays_begin();
    vbo_draw_range(mode, start, end, count, type, indices);
    if (r) r->arrays = 0;
}
#define SIS315_VTXFMT_HOOKS(X)                                                                        \
    X(DrawArrays, vbo_draw_arrays, gl_draw_arrays) X(DrawElements, vbo_draw_elements, gl_draw_elements) \
    X(DrawRangeElements, vbo_draw_range, gl_draw_range)                                              \
    X(Materialfv, vbo_materialfv, gl_materialfv)                                                     \
    X(Color3f, vbo_color3f, gl_color3f) X(Color3fv, vbo_color3fv, gl_color3fv)                       \
    X(Color4f, vbo_color4f, gl_color4f) X(Color4fv, vbo_color4fv, gl_color4fv)                       \
    X(VertexAttrib1fNV, vbo_attr1f, gl_attr1f) X(VertexAttrib1fvNV, vbo_attr1fv, gl_attr1fv)         \
    X(VertexAttrib2fNV, vbo_attr2f, gl_attr2f) X(VertexAttrib2fvNV, vbo_attr2fv, gl_attr2fv)         \
    X(VertexAttrib3fNV, vbo_attr3f, gl_attr3f) X(VertexAttrib3fvNV, vbo_attr3fv, gl_attr3fv)         \
    X(VertexAttrib4fNV, vbo_attr4f, gl_attr4f) X(VertexAttrib4fvNV, vbo_attr4fv, gl_attr4fv)
static void GLAPIENTRY gl_clear_stencil(GLint value)
{
    GLcontext *ctx;
    struct sis315_render *r = wrapped(&ctx);
    if (r && outside_begin_end(ctx)) {
        if ((GLuint)value & ((1u << ctx->Visual.stencilBits) - 1u)) (void)stencil_layout(ctx, r);
        r->zs_derive = 1;
    }
    if (r) ((void (GLAPIENTRY *)(GLint))r->saved[SAVED_GL_CLEARSTENCIL])(value);
    else _mesa_ClearStencil(value);
    if (r && outside_begin_end(ctx)) light_trigger(ctx, r); /* [C:zlitcm2] */
}
static void GLAPIENTRY gl_stencil_func(GLenum func, GLint ref, GLuint mask)
{
    GLcontext *ctx;
    struct sis315_render *r = wrapped(&ctx);
    if (r && outside_begin_end(ctx)) r->zs_derive = 1;
    if (r) ((void (GLAPIENTRY *)(GLenum, GLint, GLuint))r->saved[SAVED_GL_STENCILFUNC])(func, ref, mask);
    else _mesa_StencilFunc(func, ref, mask);
    if (r && outside_begin_end(ctx)) light_trigger(ctx, r); /* [C:zlitcm2] */
}
static void GLAPIENTRY gl_stencil_op(GLenum fail, GLenum zfail, GLenum zpass)
{
    GLcontext *ctx;
    struct sis315_render *r = wrapped(&ctx);
    if (r && outside_begin_end(ctx)) r->zs_derive = 1;
    if (r) ((void (GLAPIENTRY *)(GLenum, GLenum, GLenum))r->saved[SAVED_GL_STENCILOP])(fail, zfail, zpass);
    else _mesa_StencilOp(fail, zfail, zpass);
    if (r && outside_begin_end(ctx)) light_trigger(ctx, r); /* [C:zlitcm2] */
}
static void GLAPIENTRY gl_stencil_mask(GLuint mask)
{
    GLcontext *ctx;
    struct sis315_render *r = wrapped(&ctx);
    if (r && outside_begin_end(ctx)) r->zs_derive = 1;
    if (r) ((void (GLAPIENTRY *)(GLuint))r->saved[SAVED_GL_STENCILMASK])(mask);
    else _mesa_StencilMask(mask);
    if (r && outside_begin_end(ctx)) light_trigger(ctx, r); /* [C:zlitcm2] */
}
/* Round 11: glPopAttrib of a group holding GL_POLYGON_BIT, GL_LIGHTING_BIT, GL_VIEWPORT_BIT,
 * GL_ENABLE_BIT or GL_SCISSOR_BIT closes the packet; with GL_LIGHTING_BIT it also ends the batch
 * [C:zpkt/l_c28, l_p86, l_p92, l_p94, l_p100, l_r24-l_r27, l_r35; zpkc/k19, k34-k38]. Every pop
 * validates, so on class 0x800 every pop closes it (light_trigger). */
static void GLAPIENTRY gl_pop_attrib(void)
{
    GLcontext *ctx;
    struct sis315_render *r = wrapped(&ctx);
    GLbitfield kinds = 0;
    if (r && outside_begin_end(ctx)) {
        r->zs_derive = 1;
        if (ctx->AttribStackDepth)
            for (const struct gl_attrib_node *n = ctx->AttribStack[ctx->AttribStackDepth - 1]; n; n = n->next)
                kinds |= n->kind;
    }
    if (r) ((void (GLAPIENTRY *)(void))r->saved[SAVED_GL_POPATTRIB])();
    else _mesa_PopAttrib();
    if (kinds & (GL_POLYGON_BIT | GL_LIGHTING_BIT | GL_VIEWPORT_BIT | GL_ENABLE_BIT | GL_SCISSOR_BIT))
        call_close(ctx, r, !!(kinds & GL_LIGHTING_BIT));
    if (r && outside_begin_end(ctx)) light_trigger(ctx, r); /* [C:zlitcm/cm_probe28] */
}

/* Round 6: sisgl.dll exports no separate-stencil entry point (DrvGetProcAddress returns NULL for
 * glStencilFuncSeparate, glStencilOpSeparate, glStencilMaskSeparate, their ATI forms and
 * glActiveStencilFaceEXT [C:zgpa]), so it has no behaviour to copy. Mesa 6.5.3 implements them and
 * CiukiOS keeps them (owner rule: no feature gated); as a CiukiOS addition they re-derive the shadow
 * as the one-face calls do, so its top byte follows the front write mask whichever entry set it, and
 * (round 10) mark the lighting validation pending as the one-face calls do. */
static void GLAPIENTRY gl_stencil_func_separate(GLenum face, GLenum func, GLint ref, GLuint mask)
{
    GLcontext *ctx;
    struct sis315_render *r = wrapped(&ctx);
    if (r && outside_begin_end(ctx)) r->zs_derive = 1;
    if (r) ((void (GLAPIENTRY *)(GLenum, GLenum, GLint, GLuint))r->saved[SAVED_GL_STENCILFUNCSEP])(face, func, ref, mask);
    else _mesa_StencilFuncSeparate(face, func, ref, mask);
    if (r && outside_begin_end(ctx)) light_trigger(ctx, r); /* [C:zlitcm2] */
}
static void GLAPIENTRY gl_stencil_op_separate(GLenum face, GLenum fail, GLenum zfail, GLenum zpass)
{
    GLcontext *ctx;
    struct sis315_render *r = wrapped(&ctx);
    if (r && outside_begin_end(ctx)) r->zs_derive = 1;
    if (r) ((void (GLAPIENTRY *)(GLenum, GLenum, GLenum, GLenum))r->saved[SAVED_GL_STENCILOPSEP])(face, fail, zfail, zpass);
    else _mesa_StencilOpSeparate(face, fail, zfail, zpass);
    if (r && outside_begin_end(ctx)) light_trigger(ctx, r); /* [C:zlitcm2] */
}
static void GLAPIENTRY gl_stencil_mask_separate(GLenum face, GLuint mask)
{
    GLcontext *ctx;
    struct sis315_render *r = wrapped(&ctx);
    if (r && outside_begin_end(ctx)) r->zs_derive = 1;
    if (r) ((void (GLAPIENTRY *)(GLenum, GLuint))r->saved[SAVED_GL_STENCILMASKSEP])(face, mask);
    else _mesa_StencilMaskSeparate(face, mask);
    if (r && outside_begin_end(ctx)) light_trigger(ctx, r); /* [C:zlitcm2] */
}

/* Round 6, the pixel operations (vendor harness scenes zpx, zpx_copy, zpx_bitmap). sisgl.dll draws
 * glDrawPixels and glCopyPixels on the CPU (no command; the depth and colour surfaces locked through
 * DirectDraw) and validates its state first, so they move the 0x8B0C shadow as a draw does
 * [C:zpx_draw/w_after, zpx_copy/w_after; round 7: with the raster position set before the depth
 * mask changes, since glRasterPos validates too]; glBitmap (below, round 7: on the chip) validates
 * and leaves the stencil derive pending [C:zpx_bitmap/w_after]. Mesa calls these hooks only in
 * GL_RENDER with a valid raster position. */
/* Round 11: the CPU pixel paths (glDrawPixels, glCopyPixels, glReadPixels, glCopyTexSubImage2D)
 * close the packet and end the batch [C:zpkc/k15, k28-k30; zpkt/l_p66, l_p118, l_p158, l_p159]. */
static void pixel_path(struct sis315_render *r)
{
    (void)close_packet(r);
    r->batch_open = 0;
}
static void draw_pixels(GLcontext *ctx, GLint x, GLint y, GLsizei w, GLsizei h, GLenum format, GLenum type,
                        const struct gl_pixelstore_attrib *unpack, const GLvoid *pixels)
{
    struct sis315_render *r = lookup(ctx);
    if (!r) return;
    zs_validate(ctx, r);
    pixel_path(r);
    ((void (*)(GLcontext *, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, const struct gl_pixelstore_attrib *,
               const GLvoid *))r->saved[SAVED_DRAWPIXELS])(ctx, x, y, w, h, format, type, unpack, pixels);
}
static void copy_pixels(GLcontext *ctx, GLint sx, GLint sy, GLsizei w, GLsizei h, GLint dx, GLint dy, GLenum type)
{
    struct sis315_render *r = lookup(ctx);
    if (!r) return;
    zs_validate(ctx, r);
    pixel_path(r);
    ((void (*)(GLcontext *, GLint, GLint, GLsizei, GLsizei, GLint, GLint, GLenum))r->saved[SAVED_COPYPIXELS])(
        ctx, sx, sy, w, h, dx, dy, type);
}
/* Round 7 [C:zs_orders zpx_rpos, zpx_wpos, zpx_rpos_sel, zpx_none]: sisgl.dll validates its state at
 * glRasterPos and at the glWindowPos*ARB calls it exports, as at a draw; in GL_SELECT it validates
 * too and leaves the stencil derive pending (the next validation in GL_RENDER re-derives the top
 * byte); round 8: in GL_FEEDBACK exactly as in GL_SELECT [C:zs_orders zpx_rpos_fb against the
 * control zpx_fb_none, a glFeedbackBuffer/glRenderMode round trip without a raster position]. Every RasterPos and WindowPos entry of the context's dispatch table (Mesa's WindowPos*MESA
 * entries are the ARB ones; the four-component MESA forms, which the ICD does not export, are kept
 * as Mesa has them and validate the same, a CiukiOS addition) goes through raster_validate. */
static void raster_validate(void)
{
    GLcontext *ctx;
    struct sis315_render *r = wrapped(&ctx);
    if (!r || !outside_begin_end(ctx) || r->target.depth_mode != SIS315_Z24S8) return;
    if (ctx->RenderMode == GL_RENDER) zs_update(ctx, r);
    else if (ctx->RenderMode == GL_SELECT || ctx->RenderMode == GL_FEEDBACK) {
        zs_update(ctx, r);
        r->zs_derive = 1;
    }
}
#define SIS315_RASTER_ENTRIES(X) \
    X(RasterPos2d, (GLdouble x, GLdouble y), (x, y)) \
    X(RasterPos2dv, (const GLdouble *v), (v)) \
    X(RasterPos2f, (GLfloat x, GLfloat y), (x, y)) \
    X(RasterPos2fv, (const GLfloat *v), (v)) \
    X(RasterPos2i, (GLint x, GLint y), (x, y)) \
    X(RasterPos2iv, (const GLint *v), (v)) \
    X(RasterPos2s, (GLshort x, GLshort y), (x, y)) \
    X(RasterPos2sv, (const GLshort *v), (v)) \
    X(RasterPos3d, (GLdouble x, GLdouble y, GLdouble z), (x, y, z)) \
    X(RasterPos3dv, (const GLdouble *v), (v)) \
    X(RasterPos3f, (GLfloat x, GLfloat y, GLfloat z), (x, y, z)) \
    X(RasterPos3fv, (const GLfloat *v), (v)) \
    X(RasterPos3i, (GLint x, GLint y, GLint z), (x, y, z)) \
    X(RasterPos3iv, (const GLint *v), (v)) \
    X(RasterPos3s, (GLshort x, GLshort y, GLshort z), (x, y, z)) \
    X(RasterPos3sv, (const GLshort *v), (v)) \
    X(RasterPos4d, (GLdouble x, GLdouble y, GLdouble z, GLdouble w), (x, y, z, w)) \
    X(RasterPos4dv, (const GLdouble *v), (v)) \
    X(RasterPos4f, (GLfloat x, GLfloat y, GLfloat z, GLfloat w), (x, y, z, w)) \
    X(RasterPos4fv, (const GLfloat *v), (v)) \
    X(RasterPos4i, (GLint x, GLint y, GLint z, GLint w), (x, y, z, w)) \
    X(RasterPos4iv, (const GLint *v), (v)) \
    X(RasterPos4s, (GLshort x, GLshort y, GLshort z, GLshort w), (x, y, z, w)) \
    X(RasterPos4sv, (const GLshort *v), (v)) \
    X(WindowPos2dMESA, (GLdouble x, GLdouble y), (x, y)) \
    X(WindowPos2dvMESA, (const GLdouble *v), (v)) \
    X(WindowPos2fMESA, (GLfloat x, GLfloat y), (x, y)) \
    X(WindowPos2fvMESA, (const GLfloat *v), (v)) \
    X(WindowPos2iMESA, (GLint x, GLint y), (x, y)) \
    X(WindowPos2ivMESA, (const GLint *v), (v)) \
    X(WindowPos2sMESA, (GLshort x, GLshort y), (x, y)) \
    X(WindowPos2svMESA, (const GLshort *v), (v)) \
    X(WindowPos3dMESA, (GLdouble x, GLdouble y, GLdouble z), (x, y, z)) \
    X(WindowPos3dvMESA, (const GLdouble *v), (v)) \
    X(WindowPos3fMESA, (GLfloat x, GLfloat y, GLfloat z), (x, y, z)) \
    X(WindowPos3fvMESA, (const GLfloat *v), (v)) \
    X(WindowPos3iMESA, (GLint x, GLint y, GLint z), (x, y, z)) \
    X(WindowPos3ivMESA, (const GLint *v), (v)) \
    X(WindowPos3sMESA, (GLshort x, GLshort y, GLshort z), (x, y, z)) \
    X(WindowPos3svMESA, (const GLshort *v), (v)) \
    X(WindowPos4dMESA, (GLdouble x, GLdouble y, GLdouble z, GLdouble w), (x, y, z, w)) \
    X(WindowPos4dvMESA, (const GLdouble *v), (v)) \
    X(WindowPos4fMESA, (GLfloat x, GLfloat y, GLfloat z, GLfloat w), (x, y, z, w)) \
    X(WindowPos4fvMESA, (const GLfloat *v), (v)) \
    X(WindowPos4iMESA, (GLint x, GLint y, GLint z, GLint w), (x, y, z, w)) \
    X(WindowPos4ivMESA, (const GLint *v), (v)) \
    X(WindowPos4sMESA, (GLshort x, GLshort y, GLshort z, GLshort w), (x, y, z, w)) \
    X(WindowPos4svMESA, (const GLshort *v), (v))
#define SIS315_RASTER_WRAPPER(name, params, args) \
    static void GLAPIENTRY rp_##name params { raster_validate(); _mesa_##name args; }
SIS315_RASTER_ENTRIES(SIS315_RASTER_WRAPPER)
#undef SIS315_RASTER_WRAPPER

/* Round 7: glReadPixels validates as glDrawPixels does: the two entries make the same five calls
 * before the read (sisgl.dll 0x691068FB-0x69106918 and 0x6910684C-0x69106869) and the shadow moves
 * [C:zs_orders zpx_read, zpx_readz, zpx_readc against the control zpx_none]. */
static void read_pixels(GLcontext *ctx, GLint x, GLint y, GLsizei w, GLsizei h, GLenum format, GLenum type,
                        const struct gl_pixelstore_attrib *pack, GLvoid *pixels)
{
    struct sis315_render *r = lookup(ctx);
    if (!r) return;
    zs_validate(ctx, r);
    pixel_path(r);
    ((void (*)(GLcontext *, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, const struct gl_pixelstore_attrib *,
               GLvoid *))r->saved[SAVED_READPIXELS])(ctx, x, y, w, h, format, type, pack, pixels);
}

/* Round 7: the bitmap's exact origin for the driver hook below. */
static void GLAPIENTRY gl_bitmap(GLsizei w, GLsizei h, GLfloat xorig, GLfloat yorig, GLfloat xmove, GLfloat ymove,
                                 const GLubyte *bits)
{
    GLcontext *ctx;
    struct sis315_render *r = wrapped(&ctx);
    if (!r) { _mesa_Bitmap(w, h, xorig, yorig, xmove, ymove, bits); return; }
    r->bm_xorig = xorig;
    r->bm_yorig = yorig;
    r->bm_orig = 1;
    ((void (GLAPIENTRY *)(GLsizei, GLsizei, GLfloat, GLfloat, GLfloat, GLfloat, const GLubyte *))r->saved[SAVED_GL_BITMAP])(
        w, h, xorig, yorig, xmove, ymove, bits);
    r->bm_orig = 0;
    if (outside_begin_end(ctx)) light_trigger(ctx, r); /* every glBitmap validates [C:zlitcm2/c2_probe121] */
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

static int tagged565(const struct sis315_render *r, const void *img)
{
    for (unsigned i = 0; i < SIS315_RENDER_TAGS; ++i)
        if (r->rgb565[i] == img) return 1;
    return 0;
}
static void tag565(struct sis315_render *r, const void *img, int on)
{
    for (unsigned i = 0; i < SIS315_RENDER_TAGS; ++i)
        if (r->rgb565[i] == img) r->rgb565[i] = 0;
    if (!on) return;
    for (unsigned i = 0; i < SIS315_RENDER_TAGS; ++i)
        if (!r->rgb565[i]) { r->rgb565[i] = img; return; }
    /* Table full: the image is uploaded as XRGB8888 (more precision than the ICD keeps). */
}

enum sis315_texfmt sis315_render_format(const struct sis315_render *r, const struct gl_texture_image *img)
{
    GLint internal = img->InternalFormat;
    if (internal == GL_RGBA4) return SIS315_TEX_ARGB4444;
    if (internal == GL_RGB5 || internal == GL_R3_G3_B2 ||
        ((internal == GL_RGB || internal == 3) && r && tagged565(r, img)))
        return SIS315_TEX_XRGB1555;
    if (img->_BaseFormat == GL_RGB || img->_BaseFormat == GL_LUMINANCE) return SIS315_TEX_XRGB8888;
    return SIS315_TEX_ARGB8888;
}

static unsigned quant(GLfloat v, unsigned max)
{
    v = v < 0 ? 0 : v > 1 ? 1 : v;
    return (unsigned)(v * (GLfloat)max + 0.5f);
}

/* One row of a level in the chip format (spec 6.4): A8R8G8B8, X8R8G8B8 (X = 0xFF), A4R4G4B4,
 * X1R5G5B5 (X = 1), as the ICD stores them. */
static void texel_row(const struct gl_texture_image *img, enum sis315_texfmt f, unsigned y, uint8_t *row)
{
    GLfloat t[4];
    for (unsigned x = 0; x < (unsigned)img->Width; ++x) {
        img->FetchTexelf(img, (GLint)x, (GLint)y, 0, t);
        if (f == SIS315_TEX_ARGB8888 || f == SIS315_TEX_XRGB8888) {
            uint32_t c = (f == SIS315_TEX_XRGB8888 ? 255u : quant(t[3], 255)) << 24 | quant(t[0], 255) << 16 |
                         quant(t[1], 255) << 8 | quant(t[2], 255);
            memcpy(row + 4u * x, &c, 4);
        } else {
            uint16_t c = f == SIS315_TEX_ARGB4444
                ? (uint16_t)(quant(t[3], 15) << 12 | quant(t[0], 15) << 8 | quant(t[1], 15) << 4 | quant(t[2], 15))
                : (uint16_t)(0x8000u | quant(t[0], 31) << 10 | quant(t[1], 31) << 5 | quant(t[2], 31));
            memcpy(row + 2u * x, &c, 2);
        }
    }
}

/* Places the unit's levels in the texture heap (each level 16-byte aligned at its own pitch,
 * sis315_texture_pitch) and uploads them once per object, base image, level count and format. */
static int texture_place(struct sis315_render *r, const struct gl_texture_object *obj, struct sis315_texture *t)
{
    static uint8_t row[2048u * 4u];
    const struct gl_texture_image *base = obj->Image[0][obj->BaseLevel];
    unsigned slot = SIS315_RENDER_TEXTURES, bytes = 0, lw, lh;
    for (unsigned i = 0; i < SIS315_RENDER_TEXTURES; ++i) {
        const struct sis315_render_texture *c = &r->cache[i];
        if (c->object == obj && c->image == base && c->levels == t->levels && c->format == t->format &&
            c->width == t->width && c->height == t->height) {
            memcpy(t->offset, c->offset, sizeof t->offset);
            t->fresh = 0;
            return 0;
        }
        if (!c->object && slot == SIS315_RENDER_TEXTURES) slot = i;
    }
    lw = t->width;
    lh = t->height;
    for (unsigned l = 0; l < t->levels; ++l) {
        bytes += (sis315_texture_pitch(t->format, lw) * lh + 15u) & ~15u;
        lw = lw > 1 ? lw / 2 : 1;
        lh = lh > 1 ? lh / 2 : 1;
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
    lw = t->width;
    lh = t->height;
    for (unsigned l = 0; l < t->levels; ++l) {
        const struct gl_texture_image *img = obj->Image[0][obj->BaseLevel + (GLint)l];
        unsigned pitch = sis315_texture_pitch(t->format, lw), rowbytes = lw * sis315_texel_bytes(t->format);
        if (!img || (unsigned)img->Width != lw || (unsigned)img->Height != lh || !img->FetchTexelf) return -EINVAL;
        t->offset[l] = r->heap_offset + r->heap_used;
        for (unsigned y = 0; y < lh; ++y) {
            int e;
            memset(row, 0, pitch);
            texel_row(img, t->format, y, row);
            e = r->hooks.upload(r->hooks.ctx, t->offset[l] + y * pitch, row, pitch > rowbytes ? pitch : rowbytes);
            if (e) return e;
        }
        r->heap_used += (pitch * lh + 15u) & ~15u;
        lw = lw > 1 ? lw / 2 : 1;
        lh = lh > 1 ? lh / 2 : 1;
    }
    r->uploads++;
    t->fresh = 1; /* the first draw after the upload invalidates the unit (spec 6.4) */
    r->cache[slot] = (struct sis315_render_texture){obj, base, t->levels, t->width, t->height, t->format, {0}};
    memcpy(r->cache[slot].offset, t->offset, sizeof t->offset);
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

static int stencil_op(GLenum op, unsigned *code)
{
    static const GLenum table[8] = {GL_KEEP, GL_ZERO, GL_REPLACE, GL_INCR, GL_DECR, GL_INVERT,
                                    GL_INCR_WRAP_EXT, GL_DECR_WRAP_EXT};
    for (unsigned i = 0; i < 8; ++i)
        if (table[i] == op) { *code = i; return 1; }
    return 0;
}

static int pow2(GLint v) { return v > 0 && !(v & (v - 1)); }
static unsigned log2u(unsigned v) { unsigned l = 0; while (v > 1u) { v >>= 1; ++l; } return l; }

static uint32_t argb(const GLfloat *c, GLuint size)
{
    GLfloat ch[4] = {c[0], size > 1 ? c[1] : 0, size > 2 ? c[2] : 0, size > 3 ? c[3] : 1};
    return quant(ch[3], 255) << 24 | quant(ch[0], 255) << 16 | quant(ch[1], 255) << 8 | quant(ch[2], 255);
}

/* The GL 1.3 texture environment table (OpenGL 1.3 specification, Tables 3.22-3.23) for one
 * base format, in the combiner operations of spec 6.5. The texel was converted so that a
 * luminance texture has Ct = (L, L, L), an intensity texture Ct = At = I, an alpha texture
 * only At. */
static int environment(GLenum mode, GLenum base, unsigned chip_class, struct sis315_texture *t)
{
    int has_alpha = base == GL_RGBA || base == GL_LUMINANCE_ALPHA || base == GL_INTENSITY || base == GL_ALPHA;
    int alpha_only = base == GL_ALPHA;
    if (base != GL_RGB && base != GL_LUMINANCE && !has_alpha) return 0;
    switch (mode) {
    case GL_MODULATE:
        t->colour = alpha_only ? SIS315_C_PASS : SIS315_C_MODULATE;
        t->alpha = has_alpha ? SIS315_A_MODULATE : SIS315_A_PASS;
        return 1;
    case GL_REPLACE:
        t->colour = alpha_only ? SIS315_C_PASS : SIS315_C_REPLACE;
        t->alpha = has_alpha ? SIS315_A_REPLACE : SIS315_A_PASS;
        return 1;
    case GL_DECAL: /* defined for RGB and RGBA only */
        if (base == GL_RGB) { t->colour = SIS315_C_REPLACE; t->alpha = SIS315_A_PASS; return 1; }
        if (base == GL_RGBA) { t->colour = SIS315_C_DECAL; t->alpha = SIS315_A_PASS; return 1; }
        return 0;
    case GL_BLEND:
        t->colour = alpha_only ? SIS315_C_PASS : SIS315_C_BLEND;
        if (base == GL_INTENSITY) {
            if (chip_class != SIS315_CLASS_325) return 0; /* class 0x800: no alpha BLEND (spec 6.5) */
            t->alpha = SIS315_A_BLEND;
        } else {
            t->alpha = has_alpha ? SIS315_A_MODULATE : SIS315_A_PASS;
        }
        return 1;
    case GL_ADD:
        t->colour = alpha_only ? SIS315_C_PASS : SIS315_C_ADD;
        t->alpha = base == GL_INTENSITY ? SIS315_A_ADD : has_alpha ? SIS315_A_MODULATE : SIS315_A_PASS;
        return 1;
    default:
        return 0;
    }
}

static int wrap(const struct gl_texture_object *o, GLenum mode, enum sis315_wrap *out)
{
    switch (mode) {
    case GL_REPEAT: *out = SIS315_WRAP_REPEAT; return 1;
    case GL_CLAMP: /* the ICD sends GL_CLAMP as clamp to edge (the "wrap" captures, spec 6.4) */
    case GL_CLAMP_TO_EDGE: *out = SIS315_WRAP_CLAMP; return 1;
    case GL_MIRRORED_REPEAT: *out = SIS315_WRAP_MIRROR; return 1;
    case GL_CLAMP_TO_BORDER:
        /* The border colour register is not established (E13): transparent black only. */
        if (o->BorderColor[0] || o->BorderColor[1] || o->BorderColor[2] || o->BorderColor[3]) return 0;
        *out = SIS315_WRAP_BORDER;
        return 1;
    default:
        return 0;
    }
}

/* One texture unit's state, or 0 when the unit is outside the hardware path. */
static int unit_state(GLcontext *ctx, const struct sis315_render *r, unsigned unit, struct sis315_texture *t,
                      const struct gl_texture_object **obj)
{
    const struct gl_texture_unit *u = &ctx->Texture.Unit[unit];
    const struct gl_texture_object *o = u->_Current;
    const struct gl_texture_image *img;
    unsigned max_levels;
    memset(t, 0, sizeof *t);
    if (u->_ReallyEnabled != TEXTURE_2D_BIT || !o || !o->Complete || u->LodBias != 0 || o->LodBias != 0 ||
        o->CompareFlag || o->CompareMode != GL_NONE || o->BaseLevel < 0 || o->BaseLevel >= MAX_TEXTURE_LEVELS)
        return 0;
    img = o->Image[0][o->BaseLevel];
    if (!img || img->Border || !pow2(img->Width) || !pow2(img->Height) || img->Width > 2048 ||
        img->Height > 2048 || !img->FetchTexelf)
        return 0;
    t->width = (unsigned)img->Width;
    t->height = (unsigned)img->Height;
    t->format = sis315_render_format(r, img);
    switch (o->MagFilter) {
    case GL_NEAREST: t->mag_linear = 0; break;
    case GL_LINEAR: t->mag_linear = 1; break;
    default: return 0;
    }
    switch (o->MinFilter) {
    case GL_NEAREST: break;
    case GL_LINEAR: t->min_linear = 1; break;
    case GL_NEAREST_MIPMAP_NEAREST: t->mip = 1; break;
    case GL_LINEAR_MIPMAP_NEAREST: t->mip = 1; t->min_linear = 1; break;
    case GL_NEAREST_MIPMAP_LINEAR: t->mip = 2; break;
    case GL_LINEAR_MIPMAP_LINEAR: t->mip = 2; t->min_linear = 1; break;
    default: return 0;
    }
    max_levels = log2u(t->width > t->height ? t->width : t->height) + 1u;
    t->levels = 1;
    if (t->mip) {
        GLint last = o->_MaxLevel;
        /* GL's level-of-detail clamps other than the defaults are not expressed (E7). */
        if (o->MinLod > 0 || o->MaxLod < (GLfloat)(last - o->BaseLevel) || last < o->BaseLevel) return 0;
        t->levels = (unsigned)(last - o->BaseLevel) + 1u;
        if (t->levels > max_levels) t->levels = max_levels;
        if (t->levels > SIS315_LEVELS) t->levels = SIS315_LEVELS;
    }
    if (!wrap(o, o->WrapS, &t->wrap_s) || !wrap(o, o->WrapT, &t->wrap_t)) return 0;
    if (!environment(u->EnvMode, img->_BaseFormat, r->target.chip_class, t)) return 0;
    *obj = o;
    return 1;
}

static void normal_matrix(const GLfloat *m, float out[9])
{
    /* Inverse transpose of the upper 3x3 (column-major), by cofactors; identity when singular. */
    float a = m[0], b = m[4], c = m[8], d = m[1], e = m[5], f = m[9], g = m[2], h = m[6], i = m[10];
    float A = e * i - f * h, B = -(d * i - f * g), C = d * h - e * g;
    float D = -(b * i - c * h), E = a * i - c * g, F = -(a * h - b * g);
    float G = b * f - c * e, H = -(a * f - c * d), I = a * e - b * d;
    float det = a * A + b * B + c * C;
    if (!(det > 1e-20f || det < -1e-20f)) {
        static const float id[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
        memcpy(out, id, sizeof id);
        return;
    }
    /* Inverse transpose = cofactor matrix / det; column-major [col * 3 + row]. */
    out[0] = A / det; out[1] = B / det; out[2] = C / det;
    out[3] = D / det; out[4] = E / det; out[5] = F / det;
    out[6] = G / det; out[7] = H / det; out[8] = I / det;
}

/* Round 9 (spec 5.1): the GL lighting state as the chip's engine takes it. 0 when the batch has to
 * be lit by Mesa instead (a model-view that is not affine or not invertible, more lights than slots
 * cannot happen with eight GL lights). */
static void copy4(float *d, const GLfloat *s) { d[0] = s[0]; d[1] = s[1]; d[2] = s[2]; d[3] = s[3]; }
static void material_side(GLcontext *ctx, unsigned back, struct sis315_material *m)
{
    const GLfloat (*a)[4] = (const GLfloat (*)[4])ctx->Light.Material.Attrib;
    copy4(m->ambient, a[MAT_ATTRIB_FRONT_AMBIENT + back]);
    copy4(m->diffuse, a[MAT_ATTRIB_FRONT_DIFFUSE + back]);
    copy4(m->specular, a[MAT_ATTRIB_FRONT_SPECULAR + back]);
    copy4(m->emission, a[MAT_ATTRIB_FRONT_EMISSION + back]);
    m->shininess = a[MAT_ATTRIB_FRONT_SHININESS + back][0];
}
/* The colour-material components of the material words: the ICD's are its colour-material colour
 * as the batch begins (round 10, r->batch_colour) [C:zlit/l_cm_*, zlit2/m_cm_tex, m_off_after_cm,
 * zlitva]; Mesa's lighting stage has moved its own material to the batch's last vertex by the time
 * this stage runs. */
static const GLuint cm_bit[4] = {MAT_BIT_FRONT_AMBIENT, MAT_BIT_FRONT_DIFFUSE, MAT_BIT_FRONT_SPECULAR,
                                 MAT_BIT_FRONT_EMISSION};
static float *material_component(struct sis315_material *m, unsigned k)
{
    return k == 0 ? m->ambient : k == 1 ? m->diffuse : k == 2 ? m->specular : m->emission;
}
/* c: the batch's colour-material colour with GL_COLOR_MATERIAL on (0 otherwise). The components
 * the mode tracks take c; the ones it no longer tracks keep the colour of the last batch that did
 * [C:zlitcm/cm_probe0, zlit2/m_tex2], unless a glMaterial call changed them since. */
static void cm_material(GLcontext *ctx, struct sis315_render *r, struct sis315_lighting *L, const GLfloat *c)
{
    GLuint bits = c ? ctx->Light.ColorMaterialBitmask : 0;
    struct sis315_material *side[2] = {&L->front, &L->back};
    for (unsigned b = 0; b < 2; ++b)
        for (unsigned k = 0; k < 4; ++k) {
            float *d = material_component(side[b], k);
            unsigned bit = 1u << (4 * b + k);
            if (bits & (cm_bit[k] << b)) {
                copy4(d, c);
                copy4(r->vmat[b][k], c);
                r->vmat_valid |= bit;
            } else if (r->vmat_valid & bit) {
                if (!memcmp(d, r->vmat_mesa[b][k], sizeof r->vmat_mesa[b][k])) copy4(d, r->vmat[b][k]);
                else r->vmat_valid &= ~bit;
            }
        }
}
/* After a batch: Mesa's material for the tracked components is the batch's last colour. */
static void cm_after(GLcontext *ctx, struct sis315_render *r, const GLvector4f *colour, GLuint count)
{
    GLuint bits = ctx->Light.ColorMaterialEnabled ? ctx->Light.ColorMaterialBitmask : 0;
    const GLfloat *c;
    float v[4];
    if (!bits || !count) return;
    c = (const GLfloat *)((const GLubyte *)colour->data + (colour->stride ? (count - 1) * colour->stride : 0));
    v[0] = c[0];
    v[1] = colour->size > 1 ? c[1] : 0;
    v[2] = colour->size > 2 ? c[2] : 0;
    v[3] = colour->size > 3 ? c[3] : 1;
    for (unsigned b = 0; b < 2; ++b)
        for (unsigned k = 0; k < 4; ++k)
            if (bits & (cm_bit[k] << b)) copy4(r->vmat_mesa[b][k], v);
}
static int lighting_state(GLcontext *ctx, struct sis315_render *r, struct sis315_lighting *L)
{
    float inv[16];
    unsigned n = 0;
    sis315_default_lighting(L);
    material_side(ctx, 0, &L->front);
    material_side(ctx, 1, &L->back);
    cm_material(ctx, r, L, ctx->Light.ColorMaterialEnabled ? r->batch_colour : 0);
    copy4(L->model_ambient, ctx->Light.Model.Ambient);
    L->two_side = ctx->Light.Model.TwoSide ? 1u : 0u;
    L->front_cw = ctx->Polygon.FrontFace == GL_CW;
    if (!ctx->Light.Enabled) return 1;
    if (!sis315_icd_inverse(ctx->ModelviewMatrixStack.Top->m, inv)) return 0;
    L->local_viewer = ctx->Light.Model.LocalViewer ? 1u : 0u;
    L->separate_specular = ctx->Light.Model.ColorControl == GL_SEPARATE_SPECULAR_COLOR;
    L->normalize = ctx->Transform.Normalize ? 1u : 0u;
    if (ctx->Light.ColorMaterialEnabled) {
        switch (ctx->Light.ColorMaterialMode) {
        case GL_AMBIENT: L->colour_material = SIS315_CM_AMBIENT; break;
        case GL_DIFFUSE: L->colour_material = SIS315_CM_DIFFUSE; break;
        case GL_SPECULAR: L->colour_material = SIS315_CM_SPECULAR; break;
        case GL_EMISSION: L->colour_material = SIS315_CM_EMISSION; break;
        default: L->colour_material = SIS315_CM_AMBIENT_DIFFUSE; break;
        }
    }
    for (unsigned i = 0; i < SIS315_LIGHTS && i < MAX_LIGHTS; ++i) {
        const struct gl_light *g = &ctx->Light.Light[i];
        const struct sis315_render_light *x = &r->lights[i];
        struct sis315_light *l;
        if (!g->Enabled) continue;
        l = &L->light[n++];
        copy4(l->ambient, g->Ambient);
        copy4(l->diffuse, g->Diffuse);
        copy4(l->specular, g->Specular);
        if (x->position_valid && !memcmp(x->mesa_position, g->EyePosition, sizeof x->mesa_position))
            memcpy(l->position, x->position, sizeof l->position);
        else
            copy4(l->position, g->EyePosition);
        if (x->direction_valid && !memcmp(x->mesa_direction, g->EyeDirection, sizeof x->mesa_direction)) {
            memcpy(l->direction, x->direction, sizeof l->direction);
        } else {
            /* Mesa's eye direction through the ICD's normalisation (an identity inverse). */
            static const float id[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
            sis315_light_eye_direction(id, g->EyeDirection, l->direction);
        }
        l->exponent = g->SpotExponent;
        l->cutoff = g->SpotCutoff;
        l->attenuation[0] = g->ConstantAttenuation;
        l->attenuation[1] = g->LinearAttenuation;
        l->attenuation[2] = g->QuadraticAttenuation;
    }
    L->lights = n;
    L->enabled = 1;
    return 1;
}

/* The whole state of a batch, or 0 when anything is outside the hardware path. lit: the batch is
 * lit on the chip (spec 5.1) when the GL state allows it; 0 when Mesa lights it. Round 10:
 * GL_MULTISAMPLE is not refused: Mesa 6.5.3's visuals have no sample buffers, so it has no effect
 * (GL 1.3 section 3.2.1; Mesa's own path never reads it), and sisgl.dll draws on the chip with it
 * on, its initial state [C:zlitcm2/c2_probe191]. */
static int hardware_state(GLcontext *ctx, struct sis315_render *r, struct sis315_state *st,
                          const struct gl_texture_object *obj[SIS315_UNITS], int lit)
{
    GLenum draw = ctx->Color.DrawBuffer[0];
    unsigned depth_bits = r->target.depth_mode == SIS315_Z16 ? 16u : 24u;
    int chip_light = lit && ctx->Light.Enabled;
    memset(st, 0, sizeof *st);
    obj[0] = obj[1] = 0;
    if (r->force_software || r->error || ctx->RenderMode != GL_RENDER || !ctx->Visual.rgbMode ||
        ctx->VertexProgram._Enabled || ctx->FragmentProgram._Enabled || ctx->Transform.ClipPlanesEnabled ||
        ctx->Color._LogicOpEnabled || ctx->Fog.ColorSumEnabled ||
        (!chip_light && NEED_SECONDARY_COLOR(ctx)) ||
        (ctx->Light.Enabled && ctx->Light.Model.TwoSide && !chip_light) ||
        ctx->Polygon.FrontMode != GL_FILL || ctx->Polygon.BackMode != GL_FILL ||
        ctx->Polygon.OffsetFill || ctx->Polygon.SmoothFlag || ctx->Polygon.StippleFlag ||
        ctx->Line.Width != 1.0f || ctx->Line.SmoothFlag || ctx->Line.StippleFlag ||
        ctx->Point.Size != 1.0f || ctx->Point.SmoothFlag || ctx->Point._Attenuated ||
        ctx->Point.PointSprite ||
        (ctx->Visual.depthBits && (unsigned)ctx->Visual.depthBits != depth_bits) ||
        (ctx->Visual.stencilBits && r->target.depth_mode != SIS315_Z24S8))
        return 0;
    if (draw == GL_BACK || draw == GL_BACK_LEFT) r->target.colour_offset = r->back_offset;
    else if (draw == GL_FRONT || draw == GL_FRONT_LEFT) r->target.colour_offset = r->front_offset;
    else return 0;

    memcpy(st->matrix, ctx->_ModelProjectMatrix.m, sizeof st->matrix);
    memcpy(st->modelview, ctx->ModelviewMatrixStack.Top->m, sizeof st->modelview);
    {
        /* Round 9: the ICD's inverse for the normal-matrix words (spec 5.1); the cofactor
         * matrix when the ICD's path does not apply (an unlit batch only: lit ones go to Mesa). */
        float inv[16];
        const GLmatrix *mv = ctx->ModelviewMatrixStack.Top;
        if (sis315_icd_inverse(mv->m, inv)) {
            /* The ICD's rescale factor (spec 5.1): recomputed when a changed model-view that is
             * not the identity is validated with GL_RESCALE_NORMAL on [C:zlit/l_rescale,
             * zlit2/m_rescale_id, m_rescale_s2]. */
            if (!r->mv_valid || memcmp(r->mv, mv->m, sizeof r->mv)) {
                if (ctx->Transform.RescaleNormals && mv->type != MATRIX_IDENTITY) r->rescale = sis315_rescale_factor(inv);
                memcpy(r->mv, mv->m, sizeof r->mv);
                r->mv_valid = 1;
            }
            sis315_normal_words(inv, ctx->Transform.RescaleNormals, r->rescale, st->normal);
        } else if (chip_light) {
            return 0;
        } else {
            normal_matrix(mv->m, st->normal);
        }
    }
    if (!lighting_state(ctx, r, &st->light)) return 0;
    st->light_tracked = 1;
    memcpy(st->light_shadow, r->light_shadow, sizeof st->light_shadow);
    if (!chip_light && ctx->Light.Enabled) {
        /* Mesa lights this batch: the chip draws it unlit with the words of an unlit validation,
         * the context's words stay as the ICD keeps them. */
        st->light.enabled = 0;
        sis315_light_validate(r->target.chip_class, &st->light, st->light_shadow);
    } else {
        if (!chip_light) st->light.enabled = 0;
        if (r->light_pending) sis315_light_validate(r->target.chip_class, &st->light, st->light_shadow);
    }
    if (!st->light.enabled) {
        /* Round 13 (spec 5.1, item R12-2): an unlit block carries the slots of the last lit draw,
         * whatever glLight and glEnable calls came after it [C:zclb/u_2l, u_chg, u_none]. */
        st->light.lights = r->slots_valid ? r->slot_lights : 0u;
        st->light.unlit_slots = r->slots_valid ? 1u : 0u;
        if (r->slots_valid) memcpy(st->light.light, r->slot_light, sizeof st->light.light);
    }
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
    if (ctx->Depth.Test && ctx->Visual.depthBits) {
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
    /* R5G6B5: the write mask is per byte, not per channel. */
    if (r->target.colour_bpp == 16 && (st->colour_mask & 0x00ffffffu) && (st->colour_mask & 0x00ffffffu) != 0x00ffffffu)
        return 0;
    if (ctx->Polygon.CullFlag && ctx->Polygon.CullFaceMode != GL_FRONT_AND_BACK) {
        st->cull = 1;
        st->cull_ccw = (ctx->Polygon.CullFaceMode == GL_FRONT) == (ctx->Polygon.FrontFace == GL_CCW);
    }
    if (ctx->Fog.Enabled) {
        if (ctx->Fog.FogCoordinateSource != GL_FRAGMENT_DEPTH_EXT) return 0;
        switch (ctx->Fog.Mode) {
        case GL_LINEAR: st->fog_mode = SIS315_FOG_LINEAR; if (ctx->Fog.End == ctx->Fog.Start) return 0; break;
        case GL_EXP: st->fog_mode = SIS315_FOG_EXP; break;
        case GL_EXP2: st->fog_mode = SIS315_FOG_EXP2; break;
        default: return 0;
        }
        st->fog = 1;
        st->fog_start = ctx->Fog.Start;
        st->fog_end = ctx->Fog.End;
        st->fog_density = ctx->Fog.Density;
        st->fog_colour = argb(ctx->Fog.Color, 4) & 0x00ffffffu;
    }
    if (ctx->Stencil.Enabled && ctx->Visual.stencilBits) {
        GLint ref = ctx->Stencil.Ref[0];
        /* Round 6 (lead decision 1): when the first stencil use happened in GL_SELECT the ICD sends
         * the stencil draw in the 32-bit layout [C:zsel/q_sdraw, zpop/r_pop]; CiukiOS sends the
         * same words and the verifier admits them (what the chip does with them is E14). */
        if (ctx->Stencil._TestTwoSide || r->target.depth_mode != SIS315_Z24S8 ||
            !stencil_op(ctx->Stencil.FailFunc[0], &st->stencil_fail) ||
            !stencil_op(ctx->Stencil.ZFailFunc[0], &st->stencil_zfail) ||
            !stencil_op(ctx->Stencil.ZPassFunc[0], &st->stencil_zpass))
            return 0;
        st->stencil = 1;
        st->stencil_func = ctx->Stencil.Function[0] - GL_NEVER;
        st->stencil_ref = ref < 0 ? 0u : ref > 255 ? 255u : (unsigned)ref;
        st->stencil_mask = ctx->Stencil.ValueMask[0] & 0xffu;
        st->stencil_write = ctx->Stencil.WriteMask[0] & 0xffu;
    }
    st->zs_tracked = 1;
    st->zs_word = r->target.depth_mode == SIS315_Z24S8 ? r->zs_word : SIS315_ZS_INIT;
    if (ctx->Texture._EnabledUnits) {
        GLbitfield units = ctx->Texture._EnabledUnits;
        if (units != 1u && units != 3u) return 0;
        st->textures = units == 3u ? 2u : 1u;
        for (unsigned u = 0; u < st->textures; ++u) {
            if (!unit_state(ctx, r, u, &st->tex[u], &obj[u])) return 0;
            st->env_colour[u] = argb(ctx->Texture.Unit[u].EnvColor, 4);
        }
        /* Class 0x400 has one environment colour for both units (spec 6.5). */
        if (r->target.chip_class == SIS315_CLASS_325 && st->textures == 2 &&
            (st->tex[0].colour == SIS315_C_BLEND || st->tex[0].alpha == SIS315_A_BLEND) &&
            (st->tex[1].colour == SIS315_C_BLEND || st->tex[1].alpha == SIS315_A_BLEND) &&
            st->env_colour[0] != st->env_colour[1])
            return 0;
    }
    return 1;
}

/* ---- the render stage --------------------------------------------------------------------- */

struct batch {
    struct sis315_render *r;
    const struct sis315_target *t;
    const struct sis315_state *st;
    enum sis315_prim prim;
    struct sis315_vertex *v;
    unsigned n;
};
static int emit_batch(struct sis315_stream *s, void *arg)
{
    struct batch *b = arg;
    return sis315_emit_draw(s, b->t, b->st, b->prim, b->v, b->n);
}

/* Round 12 (spec 4, "Packet capacity"): the staged vertices of one packet, at most a full vertex
 * block with its last chunk (SIS315_MAX_PACKET_WORDS) of the narrowest layout (four words). */
#define STAGE_VERTICES (SIS315_MAX_PACKET_WORDS / 4u)
#define PREFIX_WORDS 2048u /* the records before a vertex packet: at most about 900 words */
/* Round 11 (spec 4, "Packet boundaries"): the open packet. sisgl.dll keeps one vertex block open
 * across draws and GL calls and closes it only where Section 4 lists; CiukiOS keeps the staged
 * vertices of one context here across Mesa pipeline runs, with the state, target and records they
 * were staged under. A run whose records equal those (sis315_emit_draw_state) joins the packet;
 * any other run, record or listed GL call closes it first. Mesa contexts of one thread, as the
 * pipeline stage itself. */
struct stage_data {
    struct sis315_render *r;          /* owner of the open packet, 0 when none is open */
    struct sis315_state st;
    struct sis315_target t;
    enum sis315_prim prim;
    unsigned n;
    unsigned prefix_n;                /* the records of st, units marked fresh as not fresh */
    uint32_t prefix[PREFIX_WORDS];
    struct sis315_vertex v[STAGE_VERTICES];
};
static struct stage_data stage_data;
static uint32_t prefix_words[PREFIX_WORDS];

/* The staged vertices as one draw; the packet stays open (a full packet or a primitive change). */
static int drain(void)
{
    struct sis315_render *o = stage_data.r;
    struct batch b = {o, &stage_data.t, &stage_data.st, stage_data.prim, stage_data.v, stage_data.n};
    int e;
    if (!o || !stage_data.n) return 0;
    stage_data.n = 0;   /* a submission inside append() finds nothing staged */
    e = append(o, emit_batch, &b);
    if (!e) {
        o->drawn = 1;
        o->hw_batches++;
        o->hw_vertices += b.n;
        for (unsigned u = 0; u < SIS315_UNITS; ++u) stage_data.st.tex[u].fresh = 0; /* invalidated once */
    } else if (!o->error) {
        o->error = e;
    }
    return e;
}
static int close_packet(struct sis315_render *r)
{
    int e;
    if (!r || stage_data.r != r) return 0;
    e = drain();
    stage_data.r = 0;
    return e;
}

/* The records of a state for the comparison: fresh units as already invalidated (the open packet
 * carries the invalidation). 0 words when they do not fit (never joins). */
static unsigned state_prefix(const struct sis315_target *t, const struct sis315_state *st, uint32_t *out)
{
    static struct sis315_state copy;
    struct sis315_stream s = {out, 0, PREFIX_WORDS};
    copy = *st;
    for (unsigned u = 0; u < SIS315_UNITS; ++u) copy.tex[u].fresh = 0;
    return sis315_emit_draw_state(&s, t, &copy, SIS315_TRIANGLES) ? 0u : s.count;
}
/* 1 when a run of state st can join the open packet of r. */
static int joins(const struct sis315_render *r, const struct sis315_state *st)
{
    unsigned n;
    if (stage_data.r != r || !stage_data.prefix_n) return 0;
    for (unsigned u = 0; u < SIS315_UNITS; ++u)
        if (st->tex[u].fresh) return 0;          /* new texels: a new packet invalidates them */
    if (memcmp(&stage_data.t, &r->target, sizeof r->target)) return 0;
    n = state_prefix(&r->target, st, prefix_words);
    return n == stage_data.prefix_n && !memcmp(prefix_words, stage_data.prefix, n * sizeof *prefix_words);
}

static const GLfloat *vec(const GLvector4f *v, GLuint i)
{
    return (const GLfloat *)((const GLubyte *)v->data + (size_t)i * v->stride);
}

struct walk {
    GLcontext *ctx;
    struct vertex_buffer *vb;
    struct sis315_render *r;
    struct sis315_state *st;
    int flat, units, cull_all;
    const GLvector4f *normal, *colour; /* round 9: the object normals and incoming colours (lit) */
};

/* Opens a packet for the state in stage_data.st under the context's target. */
static int open_packet(const struct walk *w)
{
    int e = 0;
    if (stage_data.r && stage_data.r != w->r) e = close_packet(stage_data.r); /* another context's */
    stage_data.r = w->r;
    stage_data.t = w->r->target;
    stage_data.n = 0;
    stage_data.prefix_n = state_prefix(&stage_data.t, &stage_data.st, stage_data.prefix);
    return e;
}

/* Round 9, lead decision 1: colours are clamped to [0, 1] as GL requires before the ICD's packer
 * (spec 7.4; the ICD's own pipeline hands it clamped colours). */
static GLfloat clamp01(GLfloat v) { return v > 0 ? (v < 1 ? v : 1) : 0; }

static void vertex(const struct walk *w, GLuint e, GLuint provoking, struct sis315_vertex *out)
{
    const GLfloat *p = vec(w->vb->ObjPtr, e);
    const GLvector4f *cv = w->st->light.enabled ? w->colour : w->vb->ColorPtr[0];
    const GLfloat *c = vec(cv, w->flat ? provoking : e);
    out->x = p[0];
    out->y = w->vb->ObjPtr->size > 1 ? p[1] : 0;
    out->z = w->vb->ObjPtr->size > 2 ? p[2] : 0;
    {
        /* Round 8: the ICD's vertex colour packer (spec 7.4), on the colour Mesa hands over (lit:
         * the incoming colour, for colour material). */
        GLuint size = cv->size;
        GLfloat ch[4] = {clamp01(c[0]), size > 1 ? clamp01(c[1]) : 0, size > 2 ? clamp01(c[2]) : 0,
                         size > 3 ? clamp01(c[3]) : 1};
        out->argb = sis315_vertex_colour(ch);
    }
    out->nx = out->ny = out->nz = 0;
    if (w->st->light.enabled) {
        /* Spec 5.1: the object normal (flat shading: the provoking vertex's, GL's colour). */
        const GLfloat *n = vec(w->normal, w->flat ? provoking : e);
        out->nx = n[0];
        out->ny = w->normal->size > 1 ? n[1] : 0;
        out->nz = w->normal->size > 2 ? n[2] : 0;
    }
    for (unsigned u = 0; u < SIS315_UNITS; ++u) {
        out->s[u] = out->t[u] = 0;
        if ((int)u < w->units) {
            const GLfloat *t = vec(w->vb->TexCoordPtr[u], e);
            out->s[u] = t[0];
            out->t[u] = w->vb->TexCoordPtr[u]->size > 1 ? t[1] : 0;
        }
    }
}

/* Round 12 (spec 4, "Packet capacity"). sisgl.dll writes a draw's vertices into its command buffer
 * in chunks and, after each chunk and at the end of each draw, closes the packet and submits the
 * buffer once the buffer's write position is past 32768 words from its start [D:0x69019CEC (the
 * block limit), 0x6901AEC6 (the test: position above the limit); C:zcap]. The position here is the
 * one sisgl.dll's buffer would have: the CiukiOS stream since its initialisation block (the ICD sets
 * its context up once, CiukiOS at the head of every submission) plus the open packet's records,
 * header and staged vertices, less the records CiukiOS adds to the state block sisgl.dll sends
 * (block_extra). */
/* The words of a state block's records that sisgl.dll's block does not carry: the alpha word 0x8B18
 * without the alpha test, the blend words 0x8B5C and 0x8B60 without blending, and without texturing
 * the combiner words 0x8D30, 0x8D34, 0x8D44 (CiukiOS sends the complete state; the ICD's block
 * carries them only with their function on) [C:zcap, the first block of every mark, both classes;
 * round 13: zclb/b_alpha, b_blend, b_l1, b_l2, both classes]. */
static unsigned block_extra(const uint32_t *w, unsigned n, const struct sis315_state *st)
{
    unsigned extra = 0;
    for (unsigned i = 0; i + 1 < n;) {
        uint32_t h = w[i];
        if ((h & 0xffff0000u) == SIS315_W3D) {
            unsigned reg = h & 0xffffu;
            if ((reg == 0x8b18 && !st->alpha_test) || ((reg == 0x8b5c || reg == 0x8b60) && !st->blend) ||
                (!st->textures && (reg == 0x8d30 || reg == 0x8d34 || reg == 0x8d44)))
                extra += 2;
            i += 2;
        } else {
            ++i;
        }
    }
    return extra;
}
static unsigned block_position(const struct sis315_render *r)
{
    static struct sis315_state copy;
    struct sis315_stream s = {prefix_words, 0, PREFIX_WORDS};
    unsigned init = 0, rec;
    if (r->count) {
        if (sis315_emit_init(&s, &r->target)) return 0;
        init = s.count;
        s.count = 0;
    }
    copy = stage_data.st;
    if (sis315_emit_draw_state(&s, &stage_data.t, &copy, stage_data.prim)) return 0;
    rec = s.count - block_extra(prefix_words, s.count, &stage_data.st);
    /* Round 13: the clear blocks in the stream count as sisgl.dll's (r->block_extra_words). */
    init += r->block_extra_words;
    return (r->count > init ? r->count - init : 0u) + rec + 2u + stage_data.n * sis315_vertex_words(&stage_data.st);
}
static int block_check(struct sis315_render *r)
{
    int e;
    if (stage_data.r != r || !stage_data.n || block_position(r) <= SIS315_BLOCK_WORDS) return 0;
    e = drain();
    if (!e) e = submit_stream(r);
    r->block_closes++;
    return e;
}
/* The primitives of one chunk [C:zcap, the c*_m*, c*_a*, c*_pre, c*_spre marks]: glBegin/glEnd and
 * display lists 36 input vertices; vertex arrays 144 (points, lines, triangles, quads), 72 (line
 * strips and loops), 36 (triangle and quad strips) and for fans and polygons a first chunk of 144
 * vertices, then 144 new vertices each [D:0x690201FB-0x69020209, 0x690202A3: the 0x90 chunk]. In
 * the primitives CiukiOS stages: points, lines, triangles (a quad is two). */
static unsigned chunk_size(int arrays, GLenum mode, int first)
{
    switch (mode) {
    case GL_POINTS: return arrays ? 144u : 36u;
    case GL_LINES: return arrays ? 72u : 18u;
    case GL_LINE_STRIP: case GL_LINE_LOOP: return arrays ? 71u : 35u;
    case GL_TRIANGLES: return arrays ? 48u : 12u;
    case GL_QUADS: return arrays ? 72u : 18u;
    case GL_TRIANGLE_FAN: case GL_POLYGON: return arrays ? (first ? 142u : 144u) : 34u;
    default: return 34u;   /* GL_TRIANGLE_STRIP, GL_QUAD_STRIP */
    }
}
/* One primitive of the draw in progress staged (or culled); the chunk's last one checks the block. */
static int chunk_step(const struct walk *w)
{
    struct sis315_render *r = w->r;
    if (++r->chunk_units < r->chunk_size) return 0;
    r->chunk_units = 0;
    r->chunk_size = chunk_size(r->arrays, r->chunk_mode, 0);
    return r->chunk_defer ? 0 : block_check(r);
}

static int add(const struct walk *w, enum sis315_prim prim, const GLuint *e, unsigned count, GLuint provoking)
{
    if (stage_data.r != w->r) {
        int err = open_packet(w);
        if (err) return err;
    }
    if (stage_data.n && (stage_data.prim != prim ||
                         (stage_data.n + count) * sis315_vertex_words(&stage_data.st) > SIS315_MAX_PACKET_WORDS)) {
        int err = drain();
        if (err) return err;
    }
    stage_data.prim = prim;
    for (unsigned i = 0; i < count; ++i) vertex(w, e[i], provoking, &stage_data.v[stage_data.n++]);
    return 0;
}

static int triangle(const struct walk *w, GLuint a, GLuint b, GLuint c, GLuint provoking)
{
    GLuint e[3] = {a, b, c};
    /* Front or back culling runs on the chip (0x8B00 bit 11, 0x8AE8 bit 31, spec 4 and 6.1, as
     * the ICD's "cull" captures); GL_FRONT_AND_BACK draws no triangle at all. */
    int err = w->cull_all ? 0 : add(w, SIS315_TRIANGLES, e, 3, provoking);
    return err ? err : chunk_step(w);
}

static int line(const struct walk *w, GLuint a, GLuint b)
{
    GLuint e[2] = {a, b};
    int err = add(w, SIS315_LINES, e, 2, b);
    return err ? err : chunk_step(w);
}

/* Round 9: glMaterial between glBegin and glEnd on points. The ICD sends each point as its own draw
 * under that point's material [C:zvc/v_lit]; the material attributes are Mesa's per-vertex inputs. */
static int per_vertex_material(GLcontext *ctx)
{
    TNLcontext *tnl = TNL_CONTEXT(ctx);
    for (unsigned a = _TNL_ATTRIB_MAT_FRONT_AMBIENT; a <= _TNL_ATTRIB_MAT_BACK_SHININESS; ++a)
        if (tnl->tmp_inputs[a].stride) return 1;
    return 0;
}
static void vertex_material(const struct walk *w, GLuint e)
{
    TNLcontext *tnl = TNL_CONTEXT(w->ctx);
    struct sis315_material *m[2] = {&w->st->light.front, &w->st->light.back};
    for (unsigned side = 0; side < 2; ++side) {
        float *dst[4] = {m[side]->ambient, m[side]->diffuse, m[side]->specular, m[side]->emission};
        for (unsigned k = 0; k < 4; ++k) {
            const GLvector4f *v = &tnl->tmp_inputs[_TNL_ATTRIB_MAT_FRONT_AMBIENT + 2 * k + side];
            const GLfloat *x = vec(v, e);
            dst[k][0] = x[0];
            dst[k][1] = v->size > 1 ? x[1] : 0;
            dst[k][2] = v->size > 2 ? x[2] : 0;
            dst[k][3] = v->size > 3 ? x[3] : 1;
        }
        m[side]->shininess = vec(&tnl->tmp_inputs[_TNL_ATTRIB_MAT_FRONT_SHININESS + side], e)[0];
    }
}

static int primitive(const struct walk *w, const struct _mesa_prim *p)
{
    const GLuint *elts = w->vb->Elts;
    GLuint n = p->count, s = p->start;
    int e = 0;
#define EL(i) (elts ? elts[s + (i)] : s + (i))
    if (p->begin) {
        /* Round 12: a GL draw starts its chunks (a primitive Mesa split continues them). */
        w->r->chunk_mode = p->mode;
        w->r->chunk_units = 0;
        w->r->chunk_size = chunk_size(w->r->arrays, p->mode, 1);
    }
    switch (p->mode) {
    case GL_POINTS:
        for (GLuint i = 0; i < n && !e; ++i) {
            GLuint x = EL(i);
            if (w->st->light.enabled && per_vertex_material(w->ctx)) {
                /* Each point its own packet under its own material words [C:zlitv/v_lit]. */
                e = close_packet(w->r);
                if (e) break;
                vertex_material(w, x);
                e = open_packet(w);
                if (!e) e = add(w, SIS315_POINTS, &x, 1, x);
                if (!e) e = close_packet(w->r);
                continue;
            }
            e = add(w, SIS315_POINTS, &x, 1, x);
            if (!e) e = chunk_step(w);
        }
        break;
    case GL_LINES:
        for (GLuint i = 0; i + 1 < n && !e; i += 2) e = line(w, EL(i), EL(i + 1));
        break;
    case GL_LINE_STRIP:
    case GL_LINE_LOOP:
        /* Round 12: a line loop Mesa split continues with its first vertex and the last one drawn
         * (vbo_copy_vertices); that pair is no segment (t_vb_rendertmp.h render_line_loop draws it
         * only at the loop's begin). */
        for (GLuint i = p->mode == GL_LINE_LOOP && !p->begin ? 1u : 0u; i + 1 < n && !e; ++i) {
            /* Round 12: a loop's closing segment belongs to its last chunk, so a chunk that ends
             * with the loop's last vertex is checked after it (the end-of-draw check) [C:zcap/c0_loops]. */
            w->r->chunk_defer = p->mode == GL_LINE_LOOP && p->end && i + 2 == n;
            e = line(w, EL(i), EL(i + 1));
        }
        w->r->chunk_defer = 0;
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
        /* Round 12: each quad as sisgl.dll splits it, (v0, v1, v2) and (v2, v1, v3), the triangle
         * strip of the same vertices [C:zcap/c0_m8, c0_a8, c8_m8]; GL's flat colour is v3's. */
        for (GLuint i = 0; i + 3 < n && !e; i += 2) {
            e = triangle(w, EL(i), EL(i + 1), EL(i + 2), EL(i + 3));
            if (!e) e = triangle(w, EL(i + 2), EL(i + 1), EL(i + 3), EL(i + 3));
        }
        break;
    case GL_POLYGON:
        for (GLuint i = 1; i + 1 < n && !e; ++i) e = triangle(w, EL(0), EL(i), EL(i + 1), EL(0));
        break;
    default:
        return -EINVAL;
    }
#undef EL
    if (!e && p->end) e = block_check(w->r);   /* round 12: the end of a draw checks the block */
    return e;
}

/* The chip takes x, y, z (w = 1) and s, t (q = 1). Vertices outside the clip volume are sent as
 * they are: the engine clips (the ICD's "clip" captures send them unclipped, spec 5, E11). */
static int inputs_ok(struct vertex_buffer *vb, unsigned units)
{
    if (!vb->ObjPtr || !vb->ColorPtr[0]) return 0;
    if (vb->ObjPtr->size == 4)
        for (GLuint i = 0; i < vb->Count; ++i)
            if (vec(vb->ObjPtr, i)[3] != 1.0f) return 0;
    for (unsigned u = 0; u < units; ++u) {
        if (!vb->TexCoordPtr[u]) return 0;
        if (vb->TexCoordPtr[u]->size == 4) /* projective coordinates: Mesa's path */
            for (GLuint i = 0; i < vb->Count; ++i)
                if (vec(vb->TexCoordPtr[u], i)[3] != 1.0f) return 0;
    }
    return 1;
}

/* Round 9: lighting on the chip needs the primitives' own material; glMaterial between glBegin and
 * glEnd is taken on points only (as the ICD's per-point draws), other primitives are lit by Mesa. */
static int chip_lighting_ok(GLcontext *ctx, struct vertex_buffer *vb)
{
    if (!ctx->Light.Enabled) return 0;
    if (per_vertex_material(ctx))
        for (GLuint i = 0; i < vb->PrimitiveCount; ++i)
            if (vb->Primitive[i].mode != GL_POINTS) return 0;
    return 1;
}

static GLboolean run(GLcontext *ctx, struct tnl_pipeline_stage *stage)
{
    struct sis315_render *r = lookup(ctx);
    TNLcontext *tnl = TNL_CONTEXT(ctx);
    struct vertex_buffer *vb = &tnl->vb;
    const struct gl_texture_object *obj[SIS315_UNITS];
    /* Static: the state with its eight light slots is larger than a stack frame should carry; the
     * stage is not re-entered (Mesa contexts on one thread, as the stage_data above). */
    static struct sis315_state st;
    struct walk w;
    int e = 0, placed = 1, lit;
    (void)stage;
    if (!r) return GL_TRUE;
    open_batch(ctx, r);   /* a draw without glBegin: the colour at the draw */
    r->run_open = 0;
    zs_validate(ctx, r);
    lit = chip_lighting_ok(ctx, vb);
    placed = hardware_state(ctx, r, &st, obj, lit) && inputs_ok(vb, st.textures);
    if (!placed && lit) {
        lit = 0; /* Mesa lights this batch; the chip draws Mesa's colours */
        placed = hardware_state(ctx, r, &st, obj, 0) && inputs_ok(vb, st.textures);
    }
    for (unsigned u = 0; u < st.textures && placed; ++u) placed = !texture_place(r, obj[u], &st.tex[u]);
    if (!placed) {
        /* Mesa's own path for this batch: the buffers must hold every earlier hardware draw. */
        (void)sis315_render_flush(r);
        r->sw_batches++;
        return GL_TRUE;
    }
    if (ctx->Light.Enabled) {
        if (st.light.enabled) r->lit_hw++;
        else r->lit_sw++;
    }
    w = (struct walk){ctx, vb, r, &stage_data.st, ctx->Light.ShadeModel == GL_FLAT, (int)st.textures,
                      ctx->Polygon.CullFlag && ctx->Polygon.CullFaceMode == GL_FRONT_AND_BACK,
                      &tnl->tmp_inputs[_TNL_ATTRIB_NORMAL], &tnl->tmp_inputs[_TNL_ATTRIB_COLOR0]};
    /* Round 11 (spec 4): a run whose records equal the open packet's joins it, as sisgl.dll merges
     * separate draws (glMultiDrawArrays, arrays then immediate primitives, display lists, a glColor
     * between primitives); otherwise the open packet is closed and this run opens the next. */
    if (joins(r, &st)) {
        r->joined++;
    } else {
        if (stage_data.r) e = close_packet(stage_data.r);
        stage_data.st = st;
        if (!e) e = open_packet(&w);
    }
    /* Round 10: one colour-material colour for the whole batch (r->batch_colour, in
     * lighting_state): the ICD neither splits a batch nor changes its material words at a later
     * glBegin [C:zlitva]. */
    for (GLuint i = 0; i < vb->PrimitiveCount && !e; ++i) e = primitive(&w, &vb->Primitive[i]);
    if (!e) cm_after(ctx, r, &tnl->tmp_inputs[_TNL_ATTRIB_COLOR0], vb->Count);
    if (!e) {
        /* The context's lighting words after this draw (spec 5.1). */
        if (st.light.enabled == (unsigned)!!ctx->Light.Enabled) {
            memcpy(r->light_shadow, st.light_shadow, sizeof r->light_shadow);
            r->light_pending = 0;
        }
        /* Round 13 (item R12-2): the slots of this lit draw, repeated by later unlit blocks. */
        if (st.light.enabled) {
            memcpy(r->slot_light, st.light.light, sizeof r->slot_light);
            r->slot_lights = st.light.lights;
            r->slots_valid = 1;
        }
    }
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
        r->batch_open = 0;    /* round 11: glFinish ends the batch [C:zpkc/k23] */
        if (saved) saved(ctx);
    }
}

static void flush(GLcontext *ctx)
{
    struct sis315_render *r = lookup(ctx);
    if (r) {
        void (*saved)(GLcontext *) = (void (*)(GLcontext *))r->saved[SAVED_FLUSH];
        (void)sis315_render_flush(r);
        r->batch_open = 0;    /* round 11: glFlush (and the swap) ends the batch [C:zpkc/k6] */
        if (saved) saved(ctx);
    }
}

/* Round 13 (spec 7, item R12-1): block, when not 0, is the state whose block goes before the fill
 * (under block_t) while no draw has sent its block in the submission (r->drawn); enable and state
 * are the words the fill's end sequence carries; extra receives the block's words that
 * sisgl.dll's block does not carry. */
struct fill_args { const struct sis315_target *t; unsigned depth, x, y, w, h; uint32_t value;
                   const struct sis315_render *r; const struct sis315_state *block; const struct sis315_target *block_t;
                   uint32_t enable, state; unsigned extra; int blocked; };
static int emit_fill(struct sis315_stream *s, void *arg)
{
    struct fill_args *f = arg;
    unsigned start = s->count;
    int e = 0;
    f->extra = 0;
    f->blocked = f->block && !f->r->drawn;
    if (f->blocked) {
        e = sis315_emit_clear_state(s, f->block_t, f->block);
        if (!e) f->extra = block_extra(s->words + start, s->count - start, f->block);
    }
    if (!e) e = sis315_emit_fill_words(s, f->t, f->depth, f->x, f->y, f->w, f->h, f->value, f->enable, f->state);
    if (e) s->count = start;   /* whole records or nothing */
    return e;
}
/* Appends one fill of a glClear: the first carries the clear block (spec 7, round 13). */
static int append_fill(struct sis315_render *r, struct fill_args *f)
{
    int e = append(r, emit_fill, f);
    if (e) return e;
    if (f->blocked) r->clear_blocks++;
    r->block_extra_words += f->extra;
    f->block = 0;
    return 0;
}
/* Round 13 (spec 7, item R12-1): the state sisgl.dll validates at a glClear, as a draw's would be
 * (lit on the chip when GL_LIGHTING is on and the chip can light it); 0 when it is outside the
 * hardware path or a unit's texture is not in the texture heap (the clear uploads nothing; the
 * clear then sends no block, a recorded difference). */
static int clear_state(GLcontext *ctx, struct sis315_render *r, struct sis315_state *st)
{
    const struct gl_texture_object *obj[SIS315_UNITS];
    int placed = hardware_state(ctx, r, st, obj, ctx->Light.Enabled);
    if (!placed && ctx->Light.Enabled) placed = hardware_state(ctx, r, st, obj, 0);
    for (unsigned u = 0; u < st->textures && placed; ++u) {
        const struct gl_texture_image *base = obj[u]->Image[0][obj[u]->BaseLevel];
        placed = 0;
        for (unsigned i = 0; i < SIS315_RENDER_TEXTURES && !placed; ++i) {
            const struct sis315_render_texture *c = &r->cache[i];
            if (c->object == obj[u] && c->image == base && c->levels == st->tex[u].levels &&
                c->format == st->tex[u].format && c->width == st->tex[u].width && c->height == st->tex[u].height) {
                memcpy(st->tex[u].offset, c->offset, sizeof st->tex[u].offset);
                st->tex[u].fresh = 0;
                placed = 1;
            }
        }
    }
    return placed;
}
struct clear3d_args { const struct sis315_target *t; unsigned x, y, w, h; int depth; float z; int stencil;
                      unsigned value, mask; uint32_t zs; };
static int emit_clear3d(struct sis315_stream *s, void *arg)
{
    struct clear3d_args *c = arg;
    return sis315_emit_clear3d(s, c->t, c->x, c->y, c->w, c->h, c->depth, c->z, c->stencil, c->value, c->mask,
                               c->zs);
}

/* Clears in hardware as the ICD does (spec 7): colour and 16/32-bit depth with the 2D fill,
 * the Z24S8 surface (depth and/or stencil) with the 3D clear of spec 7.2 once it is in the
 * stencil layout, its depth with the 2D fill of the 32-bit word before, inside the scissor box
 * (Mesa's _Xmin.._Ymax, GL origin bottom-left). Partial colour masks, partial depth masks and
 * other buffers go to Mesa. */
static void clear(GLcontext *ctx, GLbitfield mask)
{
    struct sis315_render *r = lookup(ctx);
    void (*saved)(GLcontext *, GLbitfield) = r ? (void (*)(GLcontext *, GLbitfield))r->saved[SAVED_CLEAR] : 0;
    GLbitfield rest = mask;
    const struct gl_framebuffer *fb = ctx->DrawBuffer;
    unsigned x = 0, y = 0, w = 0, h = 0;
    int ok = r && !r->force_software && !r->error && fb && fb->Width == r->target.width &&
             fb->Height == r->target.height;
    /* Round 13: the validated state of the clear block and of the fills' end words. Static: the
     * state is larger than a stack frame should carry (the hooks are not re-entered). */
    static struct sis315_state cst;
    static struct sis315_target ctg;
    const struct sis315_state *block = 0;
    uint32_t enable = 0, state = 0;
    if (r) zs_validate(ctx, r);     /* the ICD validates its state at every glClear [C:zso_nodraw] */
    if (ok) {
        GLint x0 = fb->_Xmin < 0 ? 0 : fb->_Xmin, x1 = fb->_Xmax > (GLint)fb->Width ? (GLint)fb->Width : fb->_Xmax;
        GLint y0 = fb->_Ymin < 0 ? 0 : fb->_Ymin, y1 = fb->_Ymax > (GLint)fb->Height ? (GLint)fb->Height : fb->_Ymax;
        if (x1 <= x0 || y1 <= y0) {
            /* Empty scissor box: nothing to clear. */
            return;
        }
        x = (unsigned)x0; w = (unsigned)(x1 - x0);
        y = r->target.height - (unsigned)y1; h = (unsigned)(y1 - y0);
        if (outside_begin_end(ctx) && clear_state(ctx, r, &cst)) {
            ctg = r->target;
            if (!sis315_state_words(&ctg, &cst, &enable, &state)) block = &cst;
            else enable = state = 0;
        }
    }
    if (ok && ctx->Color.ColorMask[0] && ctx->Color.ColorMask[1] && ctx->Color.ColorMask[2] &&
        (ctx->Color.ColorMask[3] || r->target.colour_bpp == 16)) {
        static const GLbitfield bits[2] = {BUFFER_BIT_FRONT_LEFT, BUFFER_BIT_BACK_LEFT};
        const GLfloat *c = ctx->Color.ClearColor;
        uint32_t value = r->target.colour_bpp == 32 ? argb(c, 4)
                         : quant(c[0], 31) << 11 | quant(c[1], 63) << 5 | quant(c[2], 31);
        for (unsigned i = 0; i < 2; ++i) {
            struct sis315_target t = r->target;
            struct fill_args f = {&t, 0, x, y, w, h, value, r, block, &ctg, enable, state, 0, 0};
            if (!(mask & bits[i])) continue;
            t.colour_offset = i ? r->back_offset : r->front_offset;
            r->target.colour_offset = t.colour_offset;
            if (!append_fill(r, &f)) { rest &= ~bits[i]; r->clears_hw++; block = 0; }
        }
    }
    if (ok && ctx->Visual.depthBits) {
        GLclampd d = ctx->Depth.Clear < 0 ? 0 : ctx->Depth.Clear > 1 ? 1 : ctx->Depth.Clear;
        int depth = (mask & BUFFER_BIT_DEPTH) && ctx->Depth.Mask;
        int stencil = (mask & BUFFER_BIT_STENCIL) && ctx->Visual.stencilBits && r->target.depth_mode == SIS315_Z24S8;
        if (stencil && !r->target.stencil_layout) stencil = 0; /* see below */
        if (r->target.depth_mode == SIS315_Z24S8 && r->target.stencil_layout && (depth || stencil)) {
            struct clear3d_args c = {&r->target, x, y, w, h, depth, (float)d, stencil,
                                     ctx->Stencil.Clear & 0xffu, ctx->Stencil.WriteMask[0] & 0xffu, r->zs_word};
            if (!append(r, emit_clear3d, &c)) {
                if (depth) rest &= ~BUFFER_BIT_DEPTH;
                if (stencil) rest &= ~BUFFER_BIT_STENCIL;
                r->clears_hw++;
            }
        } else if (depth) {
            uint32_t value = r->target.depth_mode == SIS315_Z16 ? (uint32_t)(d * 65535.0 + 0.5)
                                                                : sis315_depth32_encode((float)d);
            struct fill_args f = {&r->target, 1, x, y, w, h, value, r, block, &ctg, enable, state, 0, 0};
            if (!append_fill(r, &f)) { rest &= ~BUFFER_BIT_DEPTH; r->clears_hw++; block = 0; }
        }
    }
    /* Round 5: before the first stencil use the ICD emits nothing for the stencil
     * [C:zstrigger/t_cs0, zstop/p_cs0, zsel/q_sclear], with a depth clear only the 2D fill of the
     * 32-bit word [C:depthclr, zsel/q_zsclear]; it relies on bits 26-31 of the 32-bit depth words
     * being zero, which the switch turns into stencil 0 (zstop: words with non-zero top bits keep
     * them as stencil). Mesa's path does not clear it either (round 6: its stencil spans reach bits
     * 31:24 in that layout too, for the pixel operations), whichever path took the rest. */
    if (r && r->target.depth_mode == SIS315_Z24S8 && !r->target.stencil_layout) rest &= ~BUFFER_BIT_STENCIL;
    if ((mask & BUFFER_BIT_DEPTH) && !ctx->Depth.Mask) rest &= ~BUFFER_BIT_DEPTH; /* GL: masked, no effect */
    if (rest && saved) {
        if (r) { (void)sis315_render_flush(r); r->clears_sw++; }
        saved(ctx, rest);
    }
}

/* ---- glBitmap (round 7, spec 7.3) ---------------------------------------------------------- */

struct bitmap_args { const struct sis315_target *t; const struct sis315_state *st; const struct sis315_bitmap *b; };
static int emit_bitmap(struct sis315_stream *s, void *arg)
{
    struct bitmap_args *a = arg;
    return sis315_emit_bitmap(s, a->t, a->st, a->b);
}

/* sisgl.dll draws every bitmap with the 3D engine: a 16-bit texture of format 0x62 whose texels are
 * the bitmap's bits (0xFFFF set, 0 clear), placed in a bitmap cache surface, and a pre-transformed
 * quad in the raster colour [C:zbm]. CiukiOS places the texels in the session's texture heap after
 * the state's textures, starting the heap over (after the pending stream ran) when it is full, as
 * texture_place does. The texels come from Mesa's unpacking of the bitmap, which follows the GL
 * unpack state; sisgl.dll ignores it (rows read tightly packed, most significant bit first, whatever
 * GL_UNPACK_ALIGNMENT, _ROW_LENGTH, _SKIP_* and _LSB_FIRST say [C:zbm/bm_lsb, bm_skip, bm_align4]):
 * texel data that contradicts GL is not copied (round 7 lead decision 1). 0, or -1 for Mesa's path. */
static int hardware_bitmap(GLcontext *ctx, struct sis315_render *r, GLsizei width, GLsizei height,
                           const struct gl_pixelstore_attrib *unpack, const GLubyte *bits)
{
    static uint16_t row[2048];
    const struct gl_texture_object *obj[SIS315_UNITS];
    struct sis315_state st;
    struct sis315_bitmap b;
    struct bitmap_args a = {&r->target, &st, &b};
    unsigned tw, th, pitch, bytes, rowbytes, offset = 0;
    const GLfloat *rp = ctx->Current.RasterPos;
    GLubyte *packed;
    int e = 0;
    if (width <= 0 || height <= 0 || width > 2048 || height > 2048 || !bits ||
        (unpack->BufferObj && unpack->BufferObj->Name) || !(rp[3] != 0))
        return -1;
    tw = sis315_bitmap_extent((unsigned)width, 1);
    th = sis315_bitmap_extent((unsigned)height, 0);
    pitch = sis315_bitmap_pitch(tw);
    bytes = (pitch * th + 15u) & ~15u;
    open_batch(ctx, r);   /* round 10: a draw without glBegin */
    r->run_open = 0;
    for (int attempt = 0; attempt < 2; ++attempt) {
        int placed = hardware_state(ctx, r, &st, obj, 0);
        /* Round 13: no slots in the bitmap's block (item R12-2 is measured on draw and clear blocks;
         * the ICD's bitmap after a lit draw sends only changed registers [C:zpkb]). */
        st.light.unlit_slots = 0;
        st.light.lights = 0;
        for (unsigned u = 0; u < st.textures && placed; ++u) placed = !texture_place(r, obj[u], &st.tex[u]);
        if (!placed) return -1;
        if (bytes <= r->heap_bytes - r->heap_used) {
            offset = r->heap_offset + r->heap_used;
            break;
        }
        if (attempt || bytes > r->heap_bytes || sis315_render_flush(r)) return -1;
        memset(r->cache, 0, sizeof r->cache);
        r->heap_used = 0;
    }
    packed = (GLubyte *)_mesa_unpack_bitmap(width, height, bits, unpack);
    if (!packed) return -1;
    rowbytes = ((unsigned)width + 7u) / 8u;
    for (unsigned y = 0; y < th && !e; ++y) {
        sis315_bitmap_row(y < (unsigned)height ? packed + y * rowbytes : 0, rowbytes, tw, row);
        e = r->hooks.upload(r->hooks.ctx, offset + y * pitch, row, pitch);
    }
    _mesa_free(packed);
    if (e) {
        if (!r->error) r->error = e;
        return -1;
    }
    r->heap_used += bytes;
    b = (struct sis315_bitmap){offset, (unsigned)width, (unsigned)height,
                               r->bm_orig ? rp[0] - r->bm_xorig : (GLfloat)IFLOOR(rp[0]),
                               r->bm_orig ? rp[1] - r->bm_yorig : (GLfloat)IFLOOR(rp[1]), rp[2], rp[3],
                               sis315_raster_colour(ctx->Current.RasterColor)};
    e = append(r, emit_bitmap, &a);
    if (e) {
        if (!r->error) r->error = e;
        return -1;
    }
    return 0;
}

static void bitmap(GLcontext *ctx, GLint x, GLint y, GLsizei w, GLsizei h, const struct gl_pixelstore_attrib *unpack,
                   const GLubyte *bits)
{
    struct sis315_render *r = lookup(ctx);
    if (!r) return;
    zs_validate(ctx, r);
    if (hardware_bitmap(ctx, r, w, h, unpack, bits)) {
        (void)sis315_render_flush(r);
        ((void (*)(GLcontext *, GLint, GLint, GLsizei, GLsizei, const struct gl_pixelstore_attrib *, const GLubyte *))
             r->saved[SAVED_BITMAP])(ctx, x, y, w, h, unpack, bits);
        r->bitmaps_sw++;
    } else {
        r->bitmaps_hw++;
    }
    r->zs_derive = 1;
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
    if (r) {
        invalidate(r, obj);
        /* Spec 6.4: the ICD keeps a GL_RGB image given as 5-6-5 in its 16-bit format. */
        tag565(r, img, (internal == GL_RGB || internal == 3) &&
                       (type == GL_UNSIGNED_SHORT_5_6_5 || type == GL_UNSIGNED_SHORT_5_6_5_REV));
    }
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
    if (r) {
        invalidate(r, 0);
        pixel_path(r);
    }
    if (saved) saved(ctx, target, level, xo, yo, x, y, width, height);
}

static void delete_texture(GLcontext *ctx, struct gl_texture_object *obj)
{
    struct sis315_render *r = lookup(ctx);
    void (*saved)(GLcontext *, struct gl_texture_object *) =
        r ? (void (*)(GLcontext *, struct gl_texture_object *))r->saved[SAVED_DELETETEXTURE] : 0;
    if (r) {
        invalidate(r, obj);
        for (unsigned f = 0; f < MAX_TEXTURE_LEVELS; ++f) tag565(r, obj->Image[0][f], 0);
    }
    if (saved) saved(ctx, obj);
}

/* ---- round 12: the vendor's extensions Mesa 6.5.3 lacks ----------------------------------- */

/* Lead decision R11-1: sisgl.dll advertises GL_KTX_buffer_region, GL_SGIS_multitexture and
 * GL_WIN_swap_hint (its GL_EXTENSIONS string, both classes [C:zext]); Mesa 6.5.3 has no entry point
 * for them. They are implemented here with the behaviour measured in the vendor harness [C:zsgis,
 * zsgis2, zsgis3] (spec 9.1), in software: none of them programs the chip in sisgl.dll either (no
 * stream record, no packet close, no lighting validation [C:zpkx]). sis315_render_proc answers
 * the module's cm_get_proc; sis315_render_get_string adds the names to Mesa's GL_EXTENSIONS. */
#define SIS315_TEXTURE0_SGIS 0x835Eu   /* the tokens sisgl.dll takes [C:zsgis]: an earlier revision of
                                        * the SGIS specification than the registry's 0x83C7 */
#define SIS315_SGIS_UNITS 2u

/* SelectTextureSGIS and SelectTextureCoordSetSGIS: 0x835E + i selects unit i; a unit past the
 * second is GL_INVALID_OPERATION, any other value GL_INVALID_ENUM, inside glBegin/glEnd
 * GL_INVALID_OPERATION [C:zsgis3]. */
static int sgis_unit(GLcontext *ctx, GLenum target, const char *what)
{
    if (!outside_begin_end(ctx)) { _mesa_error(ctx, GL_INVALID_OPERATION, "%s", what); return -1; }
    if (target >= SIS315_TEXTURE0_SGIS && target < SIS315_TEXTURE0_SGIS + 32u) {
        if (target - SIS315_TEXTURE0_SGIS < SIS315_SGIS_UNITS) return (int)(target - SIS315_TEXTURE0_SGIS);
        _mesa_error(ctx, GL_INVALID_OPERATION, "%s", what);
        return -1;
    }
    _mesa_error(ctx, GL_INVALID_ENUM, "%s", what);
    return -1;
}
/* The server-side unit, as glActiveTextureARB: binding, enables, environment, matrix [C:zsgis]. */
static void GLAPIENTRY sgis_select_texture(GLenum target)
{
    GET_CURRENT_CONTEXT(ctx);
    int u = ctx ? sgis_unit(ctx, target, "glSelectTextureSGIS") : -1;
    if (u >= 0) CALL_ActiveTextureARB(ctx->Exec, ((GLenum)(GL_TEXTURE0_ARB + u)));
}
/* Accepted and validated; sisgl.dll leaves glTexCoord and the client arrays on unit 0 [C:zsgis2/q1,
 * qb], so the call has no other effect. */
static void GLAPIENTRY sgis_select_coord_set(GLenum target)
{
    GET_CURRENT_CONTEXT(ctx);
    if (ctx) (void)sgis_unit(ctx, target, "glSelectTextureCoordSetSGIS");
}
/* Accepted; sisgl.dll draws neither unit from the array it names [C:zsgis2/qa, qc, qd]. A size
 * outside 1-4 is GL_INVALID_VALUE [C:zsgis3]. */
static void GLAPIENTRY sgis_coord_pointer(GLenum target, GLint size, GLenum type, GLsizei stride, const GLvoid *p)
{
    GET_CURRENT_CONTEXT(ctx);
    (void)target; (void)type; (void)p;
    if (ctx && (size < 1 || size > 4 || stride < 0)) _mesa_error(ctx, GL_INVALID_VALUE, "glMultiTexCoordPointerSGIS");
}
/* MultiTexCoord<n><T>[v]SGIS: the coordinate of unit 0x835E + i (i < 2), as glMultiTexCoord*ARB;
 * any other target is GL_INVALID_ENUM, the ARB tokens included [C:zsgis2/q2-q5, zsgis3]. */
static int sgis_coord_unit(GLenum target)
{
    GET_CURRENT_CONTEXT(ctx);
    if (target - SIS315_TEXTURE0_SGIS < SIS315_SGIS_UNITS) return (int)(target - SIS315_TEXTURE0_SGIS);
    if (ctx) _mesa_error(ctx, GL_INVALID_ENUM, "glMultiTexCoordSGIS");
    return -1;
}
#define SIS315_SGIS_COORDS(X)                                                                          \
    X(1d, (GLenum t, GLdouble s), (u, s)) X(1f, (GLenum t, GLfloat s), (u, s))                          \
    X(1i, (GLenum t, GLint s), (u, s)) X(1s, (GLenum t, GLshort s), (u, s))                             \
    X(2d, (GLenum t, GLdouble s, GLdouble q), (u, s, q)) X(2f, (GLenum t, GLfloat s, GLfloat q), (u, s, q)) \
    X(2i, (GLenum t, GLint s, GLint q), (u, s, q)) X(2s, (GLenum t, GLshort s, GLshort q), (u, s, q))   \
    X(3d, (GLenum t, GLdouble s, GLdouble q, GLdouble r0), (u, s, q, r0))                               \
    X(3f, (GLenum t, GLfloat s, GLfloat q, GLfloat r0), (u, s, q, r0))                                  \
    X(3i, (GLenum t, GLint s, GLint q, GLint r0), (u, s, q, r0))                                        \
    X(3s, (GLenum t, GLshort s, GLshort q, GLshort r0), (u, s, q, r0))                                  \
    X(4d, (GLenum t, GLdouble s, GLdouble q, GLdouble r0, GLdouble w), (u, s, q, r0, w))                \
    X(4f, (GLenum t, GLfloat s, GLfloat q, GLfloat r0, GLfloat w), (u, s, q, r0, w))                    \
    X(4i, (GLenum t, GLint s, GLint q, GLint r0, GLint w), (u, s, q, r0, w))                            \
    X(4s, (GLenum t, GLshort s, GLshort q, GLshort r0, GLshort w), (u, s, q, r0, w))                    \
    X(1dv, (GLenum t, const GLdouble *v), (u, v)) X(1fv, (GLenum t, const GLfloat *v), (u, v))          \
    X(1iv, (GLenum t, const GLint *v), (u, v)) X(1sv, (GLenum t, const GLshort *v), (u, v))             \
    X(2dv, (GLenum t, const GLdouble *v), (u, v)) X(2fv, (GLenum t, const GLfloat *v), (u, v))          \
    X(2iv, (GLenum t, const GLint *v), (u, v)) X(2sv, (GLenum t, const GLshort *v), (u, v))             \
    X(3dv, (GLenum t, const GLdouble *v), (u, v)) X(3fv, (GLenum t, const GLfloat *v), (u, v))          \
    X(3iv, (GLenum t, const GLint *v), (u, v)) X(3sv, (GLenum t, const GLshort *v), (u, v))             \
    X(4dv, (GLenum t, const GLdouble *v), (u, v)) X(4fv, (GLenum t, const GLfloat *v), (u, v))          \
    X(4iv, (GLenum t, const GLint *v), (u, v)) X(4sv, (GLenum t, const GLshort *v), (u, v))
#define SIS315_SGIS_COORD(sfx, params, args)                                                           \
    static void GLAPIENTRY sgis_coord_##sfx params                                                    \
    {                                                                                                \
        GET_CURRENT_CONTEXT(ctx);                                                                    \
        int i = sgis_coord_unit(t);                                                                  \
        GLenum u = (GLenum)(GL_TEXTURE0_ARB + i);                                                    \
        if (ctx && i >= 0) CALL_MultiTexCoord##sfx##ARB(ctx->Exec, args);                            \
    }
SIS315_SGIS_COORDS(SIS315_SGIS_COORD)
#undef SIS315_SGIS_COORD

/* GL_WIN_swap_hint: the CiukiOS swap copies the whole back buffer, which Microsoft's
 * glAddSwapHintRectWIN reference allows ("some hardware configurations can ignore the hint");
 * sisgl.dll records nothing and raises no error, a negative size included [C:zpkx, zsgis3]. */
static void GLAPIENTRY win_swap_hint(GLint x, GLint y, GLsizei w, GLsizei h) { (void)x; (void)y; (void)w; (void)h; }

/* GL_KTX_buffer_region: saved rectangles of the front (0), back (1), depth (2) or stencil (3)
 * buffer. glNewBufferRegion returns handles counted from 1 for the process, 0 for another type, no
 * error; a read or draw of an unknown handle does nothing [C:zsgis2, zsgis3; D:0x69080D34 New,
 * 0x69080DF0 Delete, 0x69080E4E Read, 0x69080F94 Draw]. The copy is the CPU's through Mesa's
 * renderbuffers (no fragment operations), after the pending chip stream (unlike sisgl.dll, which
 * reads its buffer with the open packet still unsent, report item R12-5). */
#define KTX_REGIONS 32u
static struct ktx_region { GLuint handle; GLenum type; GLint x, y; GLsizei w, h; GLubyte *data; } ktx[KTX_REGIONS];
static GLuint ktx_next = 1;
static struct ktx_region *ktx_find(GLuint handle)
{
    for (unsigned i = 0; handle && i < KTX_REGIONS; ++i)
        if (ktx[i].handle == handle) return &ktx[i];
    return 0;
}
static struct gl_renderbuffer *ktx_buffer(GLcontext *ctx, GLenum type, unsigned *bytes)
{
    static const unsigned attach[4] = {BUFFER_FRONT_LEFT, BUFFER_BACK_LEFT, BUFFER_DEPTH, BUFFER_STENCIL};
    struct gl_renderbuffer *rb;
    if (!ctx->DrawBuffer || type > 3) return 0;
    rb = ctx->DrawBuffer->Attachment[attach[type]].Renderbuffer;
    if (!rb || !rb->GetRow || !rb->PutRow) return 0;
    *bytes = (type < 2 ? 4u : 1u) * (unsigned)_mesa_sizeof_type(rb->DataType);
    return *bytes ? rb : 0;
}
/* The pending chip stream first: the region holds what was drawn so far. */
static void ktx_sync(GLcontext *ctx)
{
    struct sis315_render *r = lookup(ctx);
    if (ctx->Driver.NeedFlush) ctx->Driver.FlushVertices(ctx, FLUSH_STORED_VERTICES | FLUSH_UPDATE_CURRENT);
    if (r) (void)sis315_render_flush(r);
}
static GLuint GLAPIENTRY ktx_enabled(void) { return 1; }
static GLuint GLAPIENTRY ktx_new(GLenum type)
{
    GET_CURRENT_CONTEXT(ctx);
    if (!ctx || type > 3) return 0;
    for (unsigned i = 0; i < KTX_REGIONS; ++i)
        if (!ktx[i].handle) {
            ktx[i] = (struct ktx_region){ktx_next++, type, 0, 0, 0, 0, 0};
            if (!ktx_next) ktx_next = 1;
            return ktx[i].handle;
        }
    return 0;
}
static void GLAPIENTRY ktx_delete(GLenum handle)
{
    struct ktx_region *g = ktx_find(handle);
    if (!g) return;
    _mesa_free(g->data);
    *g = (struct ktx_region){0, 0, 0, 0, 0, 0, 0};
}
static void GLAPIENTRY ktx_read(GLuint handle, GLint x, GLint y, GLsizei w, GLsizei h)
{
    GET_CURRENT_CONTEXT(ctx);
    struct ktx_region *g = ktx_find(handle);
    struct gl_renderbuffer *rb;
    unsigned bytes = 0;
    if (!ctx || !g || !(rb = ktx_buffer(ctx, g->type, &bytes)) || !outside_begin_end(ctx)) return;
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (w > (GLsizei)rb->Width - x) w = (GLsizei)rb->Width - x;
    if (h > (GLsizei)rb->Height - y) h = (GLsizei)rb->Height - y;
    _mesa_free(g->data);
    g->data = 0;
    g->w = g->h = 0;
    if (w <= 0 || h <= 0) return;
    g->data = _mesa_malloc((size_t)w * (size_t)h * bytes);
    if (!g->data) return;
    ktx_sync(ctx);
    g->x = x; g->y = y; g->w = w; g->h = h;
    for (GLsizei row = 0; row < h; ++row)
        rb->GetRow(ctx, rb, (GLuint)w, x, y + row, g->data + (size_t)row * (size_t)w * bytes);
}
/* The part (x, y, w, h) of the saved rectangle, in window coordinates, to (xd, yd). */
static void GLAPIENTRY ktx_draw(GLuint handle, GLint x, GLint y, GLsizei w, GLsizei h, GLint xd, GLint yd)
{
    GET_CURRENT_CONTEXT(ctx);
    struct ktx_region *g = ktx_find(handle);
    struct gl_renderbuffer *rb;
    unsigned bytes = 0;
    if (!ctx || !g || !g->data || !(rb = ktx_buffer(ctx, g->type, &bytes)) || !outside_begin_end(ctx)) return;
    if (x < g->x) { w -= g->x - x; xd += g->x - x; x = g->x; }
    if (y < g->y) { h -= g->y - y; yd += g->y - y; y = g->y; }
    if (w > g->x + g->w - x) w = g->x + g->w - x;
    if (h > g->y + g->h - y) h = g->y + g->h - y;
    if (xd < 0) { w += xd; x -= xd; xd = 0; }
    if (yd < 0) { h += yd; y -= yd; yd = 0; }
    if (w > (GLsizei)rb->Width - xd) w = (GLsizei)rb->Width - xd;
    if (h > (GLsizei)rb->Height - yd) h = (GLsizei)rb->Height - yd;
    if (w <= 0 || h <= 0) return;
    ktx_sync(ctx);
    for (GLsizei row = 0; row < h; ++row)
        rb->PutRow(ctx, rb, (GLuint)w, xd, yd + row,
                   g->data + ((size_t)(y - g->y + row) * (size_t)g->w + (size_t)(x - g->x)) * bytes, NULL);
}

static const struct { const char *name; void *proc; } ext_procs[] = {
#define SIS315_SGIS_ENTRY(sfx, params, args) {"glMultiTexCoord" #sfx "SGIS", (void *)sgis_coord_##sfx},
    SIS315_SGIS_COORDS(SIS315_SGIS_ENTRY)
#undef SIS315_SGIS_ENTRY
    {"glMTexCoord2fSGIS", (void *)sgis_coord_2f},   /* an alias sisgl.dll exports */
    {"glSelectTextureSGIS", (void *)sgis_select_texture},
    {"glSelectTextureCoordSetSGIS", (void *)sgis_select_coord_set},
    {"glMultiTexCoordPointerSGIS", (void *)sgis_coord_pointer},
    {"glAddSwapHintRectWIN", (void *)win_swap_hint},
    {"glBufferRegionEnabled", (void *)ktx_enabled},
    {"glNewBufferRegion", (void *)ktx_new},
    {"glDeleteBufferRegion", (void *)ktx_delete},
    {"glReadBufferRegion", (void *)ktx_read},
    {"glDrawBufferRegion", (void *)ktx_draw},
};
void *sis315_render_proc(const char *name)
{
    for (unsigned i = 0; name && i < sizeof ext_procs / sizeof ext_procs[0]; ++i)
        if (!strcmp(name, ext_procs[i].name)) return ext_procs[i].proc;
    return 0;
}
/* Driver.GetString, which Mesa 6.5.3 requires (getstring.c asserts it; _mesa_init_driver_functions
 * leaves it NULL): GL_EXTENSIONS is Mesa's string with the three names above; everything else is
 * Mesa's own answer. */
#define SIS315_EXT_NAMES " GL_KTX_buffer_region GL_SGIS_multitexture GL_WIN_swap_hint"
static const GLubyte *get_string(GLcontext *ctx, GLenum name)
{
    struct sis315_render *r = lookup(ctx);
    if (!r || name != GL_EXTENSIONS) return 0;
    if (!r->extensions) {
        GLubyte *mesa = _mesa_make_extension_string(ctx);
        size_t n = mesa ? strlen((const char *)mesa) : 0;
        r->extensions = _mesa_malloc(n + sizeof SIS315_EXT_NAMES);
        if (r->extensions) {
            if (n) memcpy(r->extensions, mesa, n);
            memcpy(r->extensions + n, &SIS315_EXT_NAMES[n ? 0 : 1], sizeof SIS315_EXT_NAMES - (n ? 0u : 1u));
        }
        _mesa_free(mesa);
    }
    return (const GLubyte *)r->extensions;
}

int sis315_render_install(GLcontext *ctx, struct sis315_render *r)
{
    static const struct tnl_pipeline_stage *pipeline[] = {
        &_tnl_vertex_transform_stage, &_tnl_normal_transform_stage, &_tnl_lighting_stage,
        &_tnl_fog_coordinate_stage, &_tnl_texgen_stage, &_tnl_texture_transform_stage,
        &_tnl_point_attenuation_stage, &_tnl_vertex_program_stage, &sis315_stage, &_tnl_render_stage, 0};
    struct swrast_device_driver *sw;
    unsigned slot = CONTEXTS;
    if (!ctx || !r || !r->hooks.submit || !r->hooks.upload || !r->heap_bytes ||
        (r->target.depth_mode == SIS315_Z24S8 && !r->hooks.stencil_layout))
        return -EINVAL;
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
    r->saved[SAVED_DRAWPIXELS] = (void *)ctx->Driver.DrawPixels;
    r->saved[SAVED_COPYPIXELS] = (void *)ctx->Driver.CopyPixels;
    r->saved[SAVED_BITMAP] = (void *)ctx->Driver.Bitmap;
    r->saved[SAVED_READPIXELS] = (void *)ctx->Driver.ReadPixels;
    r->bm_orig = 0;
    r->zs_word = SIS315_ZS_INIT;
    r->zs_derive = 0;
    sis315_light_init(r->light_shadow);
    r->light_pending = 1; /* the first draw validates (0x9400 = 0x20 on class 0x400 draws) */
    r->mv_valid = 0;
    r->rescale = 0;
    memset(r->lights, 0, sizeof r->lights);
    r->drawn = 0;
    r->slots_valid = 0;
    r->slot_lights = 0;
    r->block_extra_words = 0;
    r->clear_blocks = 0;
    {
        struct _glapi_table *exec = ctx->Exec;
        r->saved[SAVED_GL_ENABLE] = (void *)GET_Enable(exec);
        r->saved[SAVED_GL_DISABLE] = (void *)GET_Disable(exec);
        r->saved[SAVED_GL_CLEARSTENCIL] = (void *)GET_ClearStencil(exec);
        r->saved[SAVED_GL_STENCILFUNC] = (void *)GET_StencilFunc(exec);
        r->saved[SAVED_GL_STENCILOP] = (void *)GET_StencilOp(exec);
        r->saved[SAVED_GL_STENCILMASK] = (void *)GET_StencilMask(exec);
        r->saved[SAVED_GL_POPATTRIB] = (void *)GET_PopAttrib(exec);
        r->saved[SAVED_GL_STENCILFUNCSEP] = (void *)GET_StencilFuncSeparate(exec);
        r->saved[SAVED_GL_STENCILOPSEP] = (void *)GET_StencilOpSeparate(exec);
        r->saved[SAVED_GL_STENCILMASKSEP] = (void *)GET_StencilMaskSeparate(exec);
        r->saved[SAVED_GL_BITMAP] = (void *)GET_Bitmap(exec);
        r->saved[SAVED_GL_LIGHTFV] = (void *)GET_Lightfv(exec);
        r->saved[SAVED_GL_LIGHTIV] = (void *)GET_Lightiv(exec);
        SET_Lightfv(exec, gl_lightfv);
        SET_Lightiv(exec, gl_lightiv);
#define SIS315_TRIGGER_SET(name, params, args)                                                        \
        r->saved[SAVED_T_##name] = (void *)GET_##name(exec); SET_##name(exec, gl_##name);
        SIS315_TRIGGER_ENTRIES(SIS315_TRIGGER_SET)
#undef SIS315_TRIGGER_SET
        r->saved[SAVED_GL_VIEWPORT] = (void *)GET_Viewport(exec);
        SET_Viewport(exec, gl_viewport);
        r->saved[SAVED_GL_HINT] = (void *)GET_Hint(exec);
        SET_Hint(exec, gl_hint);
        r->saved[SAVED_GL_RENDERMODE] = (void *)GET_RenderMode(exec);
        SET_RenderMode(exec, gl_render_mode);
        r->saved[SAVED_GL_COLORMATERIAL] = (void *)GET_ColorMaterial(exec);
        SET_ColorMaterial(exec, gl_color_material);
        {
            struct vbo_exec_context *vx = &vbo_context(ctx)->exec;
            r->saved[SAVED_GL_BEGIN] = (void *)vx->vtxfmt.Begin;
            vbo_begin = vx->vtxfmt.Begin;
            vx->vtxfmt.Begin = gl_begin;
#define SIS315_VTXFMT_HOOK(field, saved, hook) saved = vx->vtxfmt.field; vx->vtxfmt.field = hook;
            SIS315_VTXFMT_HOOKS(SIS315_VTXFMT_HOOK)
#undef SIS315_VTXFMT_HOOK
            _mesa_install_exec_vtxfmt(ctx, &vx->vtxfmt);
        }
        r->cm_colour[0] = r->cm_colour[1] = r->cm_colour[2] = r->cm_colour[3] = 1.0f; /* GL's initial colour */
        r->batch_open = 0;
        r->run_open = 0;
        r->vmat_valid = 0;
        r->arrays = 0;
        r->chunk_defer = 0;
        r->chunk_mode = GL_POINTS;
        r->chunk_units = 0;
        r->chunk_size = chunk_size(0, GL_POINTS, 1);
        SET_Enable(exec, gl_enable);
        SET_Disable(exec, gl_disable);
        SET_ClearStencil(exec, gl_clear_stencil);
        SET_StencilFunc(exec, gl_stencil_func);
        SET_StencilOp(exec, gl_stencil_op);
        SET_StencilMask(exec, gl_stencil_mask);
        SET_PopAttrib(exec, gl_pop_attrib);
        SET_StencilFuncSeparate(exec, gl_stencil_func_separate);
        SET_StencilOpSeparate(exec, gl_stencil_op_separate);
        SET_StencilMaskSeparate(exec, gl_stencil_mask_separate);
        SET_Bitmap(exec, gl_bitmap);
        /* Round 11: the calls that close the open packet (spec 4). */
        r->saved[SAVED_GL_MATERIALI] = (void *)GET_Materiali(exec);
        r->saved[SAVED_GL_MATERIALIV] = (void *)GET_Materialiv(exec);
        SET_Materiali(exec, gl_materiali);
        SET_Materialiv(exec, gl_materialiv);
        SET_DepthRange(exec, gl_depth_range);
        SET_PolygonStipple(exec, gl_polygon_stipple);
        SET_PolygonOffset(exec, gl_polygon_offset);
        SET_PolygonOffsetEXT(exec, gl_polygon_offset_ext);
        SET_Accum(exec, gl_accum);
        SET_CopyTexSubImage2D(exec, gl_copy_tex_sub_image_2d);
#define SIS315_CLOSE_SET(name, params, args) SET_##name(exec, mx_##name);
        SIS315_MATRIX_ENTRIES(SIS315_CLOSE_SET)
#undef SIS315_CLOSE_SET
#define SIS315_CLOSE_SET(name, params, args) SET_##name(exec, pt_##name);
        SIS315_POINT_ENTRIES(SIS315_CLOSE_SET)
#undef SIS315_CLOSE_SET
#define SIS315_CLOSE_SET(name, params, args) SET_##name(exec, ct_##name);
        SIS315_COPYTEX_ENTRIES(SIS315_CLOSE_SET)
#undef SIS315_CLOSE_SET
#define SIS315_RASTER_SET(name, params, args) SET_##name(exec, rp_##name);
        SIS315_RASTER_ENTRIES(SIS315_RASTER_SET)
#undef SIS315_RASTER_SET
    }
    ctx->Driver.Clear = clear;
    ctx->Driver.Finish = finish;
    ctx->Driver.Flush = flush;
    ctx->Driver.TexImage2D = tex_image_2d;
    ctx->Driver.TexSubImage2D = tex_sub_image_2d;
    ctx->Driver.CopyTexSubImage2D = copy_tex_sub_image_2d;
    ctx->Driver.DeleteTexture = delete_texture;
    ctx->Driver.DrawPixels = draw_pixels;
    ctx->Driver.CopyPixels = copy_pixels;
    ctx->Driver.Bitmap = bitmap;
    ctx->Driver.ReadPixels = read_pixels;
    r->saved[SAVED_GETSTRING] = (void *)ctx->Driver.GetString;
    r->extensions = 0;
    ctx->Driver.GetString = get_string;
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
            ctx->Driver.DrawPixels = (void (*)(GLcontext *, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum,
                                               const struct gl_pixelstore_attrib *, const GLvoid *))
                                         r->saved[SAVED_DRAWPIXELS];
            ctx->Driver.CopyPixels = (void (*)(GLcontext *, GLint, GLint, GLsizei, GLsizei, GLint, GLint, GLenum))
                                         r->saved[SAVED_COPYPIXELS];
            ctx->Driver.Bitmap = (void (*)(GLcontext *, GLint, GLint, GLsizei, GLsizei,
                                           const struct gl_pixelstore_attrib *, const GLubyte *))r->saved[SAVED_BITMAP];
            SET_Enable(ctx->Exec, (void (GLAPIENTRY *)(GLenum))r->saved[SAVED_GL_ENABLE]);
            SET_Disable(ctx->Exec, (void (GLAPIENTRY *)(GLenum))r->saved[SAVED_GL_DISABLE]);
            SET_ClearStencil(ctx->Exec, (void (GLAPIENTRY *)(GLint))r->saved[SAVED_GL_CLEARSTENCIL]);
            SET_StencilFunc(ctx->Exec, (void (GLAPIENTRY *)(GLenum, GLint, GLuint))r->saved[SAVED_GL_STENCILFUNC]);
            SET_StencilOp(ctx->Exec, (void (GLAPIENTRY *)(GLenum, GLenum, GLenum))r->saved[SAVED_GL_STENCILOP]);
            SET_StencilMask(ctx->Exec, (void (GLAPIENTRY *)(GLuint))r->saved[SAVED_GL_STENCILMASK]);
            SET_PopAttrib(ctx->Exec, (void (GLAPIENTRY *)(void))r->saved[SAVED_GL_POPATTRIB]);
            SET_StencilFuncSeparate(ctx->Exec, (void (GLAPIENTRY *)(GLenum, GLenum, GLint, GLuint))
                                                   r->saved[SAVED_GL_STENCILFUNCSEP]);
            SET_StencilOpSeparate(ctx->Exec, (void (GLAPIENTRY *)(GLenum, GLenum, GLenum, GLenum))
                                                 r->saved[SAVED_GL_STENCILOPSEP]);
            SET_StencilMaskSeparate(ctx->Exec, (void (GLAPIENTRY *)(GLenum, GLuint))r->saved[SAVED_GL_STENCILMASKSEP]);
            SET_Bitmap(ctx->Exec, (void (GLAPIENTRY *)(GLsizei, GLsizei, GLfloat, GLfloat, GLfloat, GLfloat,
                                                      const GLubyte *))r->saved[SAVED_GL_BITMAP]);
            SET_Lightfv(ctx->Exec, (void (GLAPIENTRY *)(GLenum, GLenum, const GLfloat *))r->saved[SAVED_GL_LIGHTFV]);
            SET_Lightiv(ctx->Exec, (void (GLAPIENTRY *)(GLenum, GLenum, const GLint *))r->saved[SAVED_GL_LIGHTIV]);
#define SIS315_TRIGGER_RESET(name, params, args) SET_##name(ctx->Exec, (void (GLAPIENTRY *) params)r->saved[SAVED_T_##name]);
            SIS315_TRIGGER_ENTRIES(SIS315_TRIGGER_RESET)
#undef SIS315_TRIGGER_RESET
            SET_Viewport(ctx->Exec, (void (GLAPIENTRY *)(GLint, GLint, GLsizei, GLsizei))r->saved[SAVED_GL_VIEWPORT]);
            SET_Hint(ctx->Exec, (void (GLAPIENTRY *)(GLenum, GLenum))r->saved[SAVED_GL_HINT]);
            SET_RenderMode(ctx->Exec, (GLint (GLAPIENTRY *)(GLenum))r->saved[SAVED_GL_RENDERMODE]);
            SET_ColorMaterial(ctx->Exec, (void (GLAPIENTRY *)(GLenum, GLenum))r->saved[SAVED_GL_COLORMATERIAL]);
            {
                struct vbo_exec_context *vx = &vbo_context(ctx)->exec;
                vx->vtxfmt.Begin = (void (GLAPIENTRY *)(GLenum))r->saved[SAVED_GL_BEGIN];
#define SIS315_VTXFMT_RESET(field, saved, hook) vx->vtxfmt.field = saved;
                SIS315_VTXFMT_HOOKS(SIS315_VTXFMT_RESET)
#undef SIS315_VTXFMT_RESET
                _mesa_install_exec_vtxfmt(ctx, &vx->vtxfmt);
            }
#define SIS315_RASTER_RESET(name, params, args) SET_##name(ctx->Exec, _mesa_##name);
            SIS315_RASTER_ENTRIES(SIS315_RASTER_RESET)
            SIS315_MATRIX_ENTRIES(SIS315_RASTER_RESET)
            SIS315_POINT_ENTRIES(SIS315_RASTER_RESET)
            SIS315_COPYTEX_ENTRIES(SIS315_RASTER_RESET)
#undef SIS315_RASTER_RESET
            SET_DepthRange(ctx->Exec, _mesa_DepthRange);
            SET_PolygonStipple(ctx->Exec, _mesa_PolygonStipple);
            SET_PolygonOffset(ctx->Exec, _mesa_PolygonOffset);
            SET_PolygonOffsetEXT(ctx->Exec, _mesa_PolygonOffsetEXT);
            SET_Accum(ctx->Exec, _mesa_Accum);
            SET_CopyTexSubImage2D(ctx->Exec, _mesa_CopyTexSubImage2D);
            SET_Materiali(ctx->Exec, (void (GLAPIENTRY *)(GLenum, GLenum, GLint))r->saved[SAVED_GL_MATERIALI]);
            SET_Materialiv(ctx->Exec, (void (GLAPIENTRY *)(GLenum, GLenum, const GLint *))r->saved[SAVED_GL_MATERIALIV]);
            ctx->Driver.ReadPixels = (void (*)(GLcontext *, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum,
                                               const struct gl_pixelstore_attrib *, GLvoid *))
                                         r->saved[SAVED_READPIXELS];
            _swrast_GetDeviceDriverReference(ctx)->SpanRenderStart =
                (void (*)(GLcontext *))r->saved[SAVED_SPANSTART];
            ctx->Driver.GetString = (const GLubyte *(*)(GLcontext *, GLenum))r->saved[SAVED_GETSTRING];
            _mesa_free(r->extensions);
            r->extensions = 0;
            contexts[i].ctx = 0;
            contexts[i].r = 0;
        }
}
