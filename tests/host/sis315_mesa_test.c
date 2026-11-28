/* SPDX-License-Identifier: MIT
 * fx-sis315 round 2: the SiS 315/330 renderer inside the pinned Mesa 6.5.3 core. Real GL calls go
 * through Mesa 6.5.3 (vbo, tnl, the CiukiOS stage of sdk/mesa-historical/sis315_render.c), every
 * submitted stream through the kernel verifier (src/kernel/drivers/video/sis/sis315_3d_verify.c)
 * and the host chip model (sis315_model.c) into a simulated video memory, whose front, back and
 * depth surfaces are also Mesa's renderbuffers (swrast fallback and glReadPixels use them). Each
 * scene is drawn twice, by the hardware path and by Mesa's own swrast path, and the images are
 * compared as a diagnostic (directive item 4: not a gate). The gates are: the stage ran on the
 * hardware path where expected, every stream was accepted, no model write left the binding, and
 * the fallback scenes stayed on swrast. Output is bounded: one line per scene and class. */
#include "glheader.h"
#include "context.h"
#include "mtypes.h"
#include "imports.h"
#include "framebuffer.h"
#include "renderbuffer.h"
#include "extensions.h"
#include "swrast/swrast.h"
#include "swrast_setup/swrast_setup.h"
#include "tnl/tnl.h"
#include "tnl/t_context.h"
#include "tnl/t_pipeline.h"
#include "vbo/vbo.h"
#include "drivers/common/driverfuncs.h"
#include "GL/gl.h"
#include "sis315_render.h"
#include "sis315_model.h"
#include "../../src/kernel/drivers/video/sis/sis315_3d_owner.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define W 128u
#define H 128u
#define VRAM (8u << 20)
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)

static uint8_t vram[VRAM];
static struct sis315_3d_layout layout;
static struct sis315_3d_binding binding;
static struct sis315_model model;
static unsigned long submitted, refused, violations;
static struct sis315_render render;

/* ---- the platform stand-in: kernel verifier + chip model -------------------------------- */

static int allowed(void *ctx, unsigned long offset, unsigned bytes)
{
    const struct sis315_3d_surface *s[3] = {&binding.colour[0], &binding.colour[1], &binding.depth};
    (void)ctx;
    for (unsigned i = 0; i < 3; ++i)
        if (offset >= s[i]->offset && offset + bytes <= s[i]->offset + (uint64_t)s[i]->pitch * binding.height)
            return 1;
    return 0;
}
static int submit(void *ctx, const uint32_t *words, unsigned count)
{
    unsigned at = 0;
    (void)ctx;
    if (sis315_3d_verify_at(&binding, words, count, &at)) {
        fprintf(stderr, "refused word %u of %u: %08x %08x\n", at, count, words[at], at + 1 < count ? words[at + 1] : 0);
        ++refused;
        return -EINVAL;
    }
    model.allowed = allowed;
    model.error = 0;
    if (sis315_model_run(&model, words, count)) { fprintf(stderr, "model: %s\n", model.error); exit(1); }
    violations += model.violations;
    model.violations = 0;
    ++submitted;
    return 0;
}
static int upload(void *ctx, unsigned offset, const void *data, unsigned bytes)
{
    (void)ctx;
    if (offset < binding.texture_offset || bytes > binding.texture_bytes ||
        offset - binding.texture_offset > binding.texture_bytes - bytes) return -EINVAL;
    memcpy(vram + offset, data, bytes);
    return 0;
}

/* ---- renderbuffers over the simulated video memory --------------------------------------- */

struct vrb { struct gl_renderbuffer base; unsigned offset, pitch; };
static uint8_t *at(struct gl_renderbuffer *rb, GLint x, GLint y)
{
    struct vrb *v = (struct vrb *)rb;
    unsigned bpp = rb->_BaseFormat == GL_DEPTH_COMPONENT ? 2u : 4u;
    return vram + v->offset + (H - 1u - (unsigned)y) * v->pitch + (unsigned)x * bpp;
}
static void c_get(const uint8_t *p, GLubyte *out) { out[0] = p[2]; out[1] = p[1]; out[2] = p[0]; out[3] = p[3]; }
static void c_put(uint8_t *p, const GLubyte *in, int alpha) { p[0] = in[2]; p[1] = in[1]; p[2] = in[0]; p[3] = alpha ? in[3] : 0xff; }
static void c_getrow(GLcontext *ctx, struct gl_renderbuffer *rb, GLuint n, GLint x, GLint y, void *values)
{ (void)ctx; for (GLuint i = 0; i < n; ++i) c_get(at(rb, x + (GLint)i, y), (GLubyte *)values + 4 * i); }
static void c_getvalues(GLcontext *ctx, struct gl_renderbuffer *rb, GLuint n, const GLint x[], const GLint y[], void *values)
{ (void)ctx; for (GLuint i = 0; i < n; ++i) c_get(at(rb, x[i], y[i]), (GLubyte *)values + 4 * i); }
static void c_putrow(GLcontext *ctx, struct gl_renderbuffer *rb, GLuint n, GLint x, GLint y, const void *values, const GLubyte *mask)
{ (void)ctx; for (GLuint i = 0; i < n; ++i) if (!mask || mask[i]) c_put(at(rb, x + (GLint)i, y), (const GLubyte *)values + 4 * i, 1); }
static void c_putrowrgb(GLcontext *ctx, struct gl_renderbuffer *rb, GLuint n, GLint x, GLint y, const void *values, const GLubyte *mask)
{ (void)ctx; for (GLuint i = 0; i < n; ++i) if (!mask || mask[i]) c_put(at(rb, x + (GLint)i, y), (const GLubyte *)values + 3 * i, 0); }
static void c_putmonorow(GLcontext *ctx, struct gl_renderbuffer *rb, GLuint n, GLint x, GLint y, const void *value, const GLubyte *mask)
{ (void)ctx; for (GLuint i = 0; i < n; ++i) if (!mask || mask[i]) c_put(at(rb, x + (GLint)i, y), value, 1); }
static void c_putvalues(GLcontext *ctx, struct gl_renderbuffer *rb, GLuint n, const GLint x[], const GLint y[], const void *values, const GLubyte *mask)
{ (void)ctx; for (GLuint i = 0; i < n; ++i) if (!mask || mask[i]) c_put(at(rb, x[i], y[i]), (const GLubyte *)values + 4 * i, 1); }
static void c_putmonovalues(GLcontext *ctx, struct gl_renderbuffer *rb, GLuint n, const GLint x[], const GLint y[], const void *value, const GLubyte *mask)
{ (void)ctx; for (GLuint i = 0; i < n; ++i) if (!mask || mask[i]) c_put(at(rb, x[i], y[i]), value, 1); }

static void z_getrow(GLcontext *ctx, struct gl_renderbuffer *rb, GLuint n, GLint x, GLint y, void *values)
{ (void)ctx; memcpy(values, at(rb, x, y), n * 2u); }
static void z_getvalues(GLcontext *ctx, struct gl_renderbuffer *rb, GLuint n, const GLint x[], const GLint y[], void *values)
{ (void)ctx; for (GLuint i = 0; i < n; ++i) memcpy((GLushort *)values + i, at(rb, x[i], y[i]), 2); }
static void z_putrow(GLcontext *ctx, struct gl_renderbuffer *rb, GLuint n, GLint x, GLint y, const void *values, const GLubyte *mask)
{ (void)ctx; for (GLuint i = 0; i < n; ++i) if (!mask || mask[i]) memcpy(at(rb, x + (GLint)i, y), (const GLushort *)values + i, 2); }
static void z_putmonorow(GLcontext *ctx, struct gl_renderbuffer *rb, GLuint n, GLint x, GLint y, const void *value, const GLubyte *mask)
{ (void)ctx; for (GLuint i = 0; i < n; ++i) if (!mask || mask[i]) memcpy(at(rb, x + (GLint)i, y), value, 2); }
static void z_putvalues(GLcontext *ctx, struct gl_renderbuffer *rb, GLuint n, const GLint x[], const GLint y[], const void *values, const GLubyte *mask)
{ (void)ctx; for (GLuint i = 0; i < n; ++i) if (!mask || mask[i]) memcpy(at(rb, x[i], y[i]), (const GLushort *)values + i, 2); }
static void z_putmonovalues(GLcontext *ctx, struct gl_renderbuffer *rb, GLuint n, const GLint x[], const GLint y[], const void *value, const GLubyte *mask)
{ (void)ctx; for (GLuint i = 0; i < n; ++i) if (!mask || mask[i]) memcpy(at(rb, x[i], y[i]), value, 2); }

static GLboolean storage(GLcontext *ctx, struct gl_renderbuffer *rb, GLenum format, GLuint w, GLuint h)
{ (void)ctx; (void)format; rb->Width = w; rb->Height = h; return w == W && h == H; }
static void *no_pointer(GLcontext *ctx, struct gl_renderbuffer *rb, GLint x, GLint y)
{ (void)ctx; (void)rb; (void)x; (void)y; return NULL; }
static void no_delete(struct gl_renderbuffer *rb) { (void)rb; }

static void init_rb(struct vrb *v, unsigned offset, unsigned pitch, int depth)
{
    _mesa_init_renderbuffer(&v->base, 0);
    v->offset = offset;
    v->pitch = pitch;
    v->base.Delete = no_delete;
    v->base.AllocStorage = storage;
    v->base.GetPointer = no_pointer;
    if (depth) {
        v->base.InternalFormat = v->base._ActualFormat = GL_DEPTH_COMPONENT16;
        v->base._BaseFormat = GL_DEPTH_COMPONENT;
        v->base.DataType = GL_UNSIGNED_SHORT;
        v->base.DepthBits = 16;
        v->base.GetRow = z_getrow; v->base.GetValues = z_getvalues; v->base.PutRow = z_putrow;
        v->base.PutMonoRow = z_putmonorow; v->base.PutValues = z_putvalues; v->base.PutMonoValues = z_putmonovalues;
    } else {
        v->base.InternalFormat = v->base._ActualFormat = GL_RGBA8;
        v->base._BaseFormat = GL_RGBA;
        v->base.DataType = GL_UNSIGNED_BYTE;
        v->base.RedBits = v->base.GreenBits = v->base.BlueBits = v->base.AlphaBits = 8;
        v->base.GetRow = c_getrow; v->base.GetValues = c_getvalues; v->base.PutRow = c_putrow;
        v->base.PutRowRGB = c_putrowrgb; v->base.PutMonoRow = c_putmonorow; v->base.PutValues = c_putvalues;
        v->base.PutMonoValues = c_putmonovalues;
    }
}

static void update_state(GLcontext *ctx, GLuint new_state)
{
    _swrast_InvalidateState(ctx, new_state);
    _swsetup_InvalidateState(ctx, new_state);
    _vbo_InvalidateState(ctx, new_state);
    _tnl_InvalidateState(ctx, new_state);
}

static GLcontext *context;
static GLvisual *visual;
static struct gl_framebuffer *framebuffer;
static struct vrb front, back, depth;

static void create(unsigned cls, int hardware)
{
    struct dd_function_table functions;
    memset(vram, 0, sizeof vram);
    CHECK(!sis315_3d_plan(cls, W, H, 32, W * 4u, 0, 1u << 20, VRAM - (1u << 20), VRAM, &layout));
    sis315_3d_binding_of(&layout, &binding);
    sis315_model_init(&model, vram, VRAM, 0, cls);
    submitted = refused = violations = 0;
    visual = _mesa_create_visual(GL_TRUE, GL_TRUE, GL_FALSE, 8, 8, 8, 8, 0, 16, 0, 0, 0, 0, 0, 1);
    CHECK(visual);
    _mesa_init_driver_functions(&functions);
    functions.UpdateState = update_state;
    functions.GetBufferSize = NULL;
    context = _mesa_create_context(visual, NULL, &functions, NULL);
    CHECK(context);
    _mesa_enable_sw_extensions(context);
    framebuffer = _mesa_create_framebuffer(visual);
    CHECK(framebuffer);
    init_rb(&front, layout.front, layout.pitch, 0);
    init_rb(&back, layout.back, layout.pitch, 0);
    init_rb(&depth, layout.depth, layout.depth_pitch, 1);
    _mesa_add_renderbuffer(framebuffer, BUFFER_FRONT_LEFT, &front.base);
    _mesa_add_renderbuffer(framebuffer, BUFFER_BACK_LEFT, &back.base);
    _mesa_add_renderbuffer(framebuffer, BUFFER_DEPTH, &depth.base);
    CHECK(_swrast_CreateContext(context) && _vbo_CreateContext(context) && _tnl_CreateContext(context) &&
          _swsetup_CreateContext(context));
    _swsetup_Wakeup(context);
    TNL_CONTEXT(context)->Driver.RunPipeline = _tnl_run_pipeline;
    _mesa_make_current(context, framebuffer, framebuffer);
    _mesa_resize_framebuffer(context, framebuffer, W, H);
    memset(&render, 0, sizeof render);
    render.target = (struct sis315_target){cls, W, H, 32, layout.back, layout.pitch, 16, layout.depth,
                                           layout.depth_pitch, VRAM};
    render.front_offset = layout.front;
    render.back_offset = layout.back;
    render.heap_offset = layout.texture;
    render.heap_bytes = layout.texture_bytes;
    render.hooks = (struct sis315_render_hooks){0, submit, upload};
    render.force_software = !hardware;
    CHECK(!sis315_render_install(context, &render));
    glViewport(0, 0, W, H);
    glDrawBuffer(GL_BACK);
    glReadBuffer(GL_BACK);
}

static void destroy(void)
{
    sis315_render_uninstall(context);
    _mesa_make_current(NULL, NULL, NULL);
    _swsetup_DestroyContext(context);
    _tnl_DestroyContext(context);
    _vbo_DestroyContext(context);
    _swrast_DestroyContext(context);
    _mesa_destroy_context(context);
    _mesa_unreference_framebuffer(&framebuffer);
    _mesa_destroy_visual(visual);
}

/* ---- scenes ----------------------------------------------------------------------------- */

static void scene_triangle(void)
{
    glClearColor(0.25f, 0.25f, 0.25f, 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glBegin(GL_TRIANGLES);
    glColor3f(1, 0, 0); glVertex3f(-0.5f, -0.5f, 0);
    glColor3f(0, 1, 0); glVertex3f(0.5f, -0.5f, 0);
    glColor3f(0, 0, 1); glVertex3f(0, 0.5f, 0);
    glEnd();
    glFinish();
}

static void scene_depth(void)
{
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glMatrixMode(GL_PROJECTION); glLoadIdentity(); glFrustum(-1, 1, -1, 1, 1, 10);
    glMatrixMode(GL_MODELVIEW); glLoadIdentity(); glTranslatef(0, 0, -3); glRotatef(30, 0, 1, 0);
    glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LESS);
    glEnable(GL_CULL_FACE); glCullFace(GL_BACK);
    glBegin(GL_QUADS); /* a cube without its back faces: depth, culling and perspective */
    glColor3f(1, 0, 0); glVertex3f(-1, -1, 1); glVertex3f(1, -1, 1); glVertex3f(1, 1, 1); glVertex3f(-1, 1, 1);
    glColor3f(0, 1, 0); glVertex3f(1, -1, 1); glVertex3f(1, -1, -1); glVertex3f(1, 1, -1); glVertex3f(1, 1, 1);
    glColor3f(0, 0, 1); glVertex3f(-1, 1, 1); glVertex3f(1, 1, 1); glVertex3f(1, 1, -1); glVertex3f(-1, 1, -1);
    glColor3f(1, 1, 0); glVertex3f(-1, -1, -1); glVertex3f(-1, 1, -1); glVertex3f(1, 1, -1); glVertex3f(1, -1, -1);
    glColor3f(0, 1, 1); glVertex3f(-1, -1, -1); glVertex3f(-1, -1, 1); glVertex3f(-1, 1, 1); glVertex3f(-1, 1, -1);
    glEnd();
    glShadeModel(GL_FLAT);
    glBegin(GL_TRIANGLE_STRIP); /* flat-shaded strip in front of the cube */
    glColor3f(1, 1, 1); glVertex3f(-0.5f, -0.9f, 1.5f); glVertex3f(0.5f, -0.9f, 1.5f);
    glColor3f(1, 0, 1); glVertex3f(-0.5f, -0.6f, 1.5f);
    glColor3f(0, 0, 0); glVertex3f(0.5f, -0.6f, 1.5f);
    glEnd();
    glShadeModel(GL_SMOOTH);
    glFinish();
    glDisable(GL_CULL_FACE); glDisable(GL_DEPTH_TEST);
    glMatrixMode(GL_PROJECTION); glLoadIdentity(); glMatrixMode(GL_MODELVIEW); glLoadIdentity();
}

static void scene_texture(void)
{
    static GLubyte texels[32 * 32 * 4];
    GLuint t;
    for (unsigned y = 0; y < 32; ++y)
        for (unsigned x = 0; x < 32; ++x) {
            GLubyte *p = texels + 4 * (y * 32 + x);
            int on = ((x / 4) ^ (y / 4)) & 1;
            p[0] = on ? 255 : 30; p[1] = on ? 255 : 90; p[2] = on ? 255 : 200; p[3] = on ? 255 : 100;
        }
    glClearColor(0.1f, 0.2f, 0.1f, 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 32, 32, 0, GL_RGBA, GL_UNSIGNED_BYTE, texels);
    glEnable(GL_TEXTURE_2D);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glBegin(GL_QUADS);
    glColor3f(1, 1, 1);
    glTexCoord2f(0, 0); glVertex2f(-0.9f, -0.9f); glTexCoord2f(2, 0); glVertex2f(0.1f, -0.9f);
    glTexCoord2f(2, 2); glVertex2f(0.1f, 0.1f); glTexCoord2f(0, 2); glVertex2f(-0.9f, 0.1f);
    glEnd();
    /* blended, alpha-tested, replace environment */
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glEnable(GL_ALPHA_TEST); glAlphaFunc(GL_GREATER, 0.2f);
    glBegin(GL_TRIANGLE_FAN);
    glTexCoord2f(0, 0); glVertex2f(-0.2f, -0.2f); glTexCoord2f(1, 0); glVertex2f(0.9f, -0.2f);
    glTexCoord2f(1, 1); glVertex2f(0.9f, 0.9f); glTexCoord2f(0, 1); glVertex2f(-0.2f, 0.9f);
    glEnd();
    glDisable(GL_ALPHA_TEST); glDisable(GL_BLEND); glDisable(GL_TEXTURE_2D);
    glFinish();
    glDeleteTextures(1, &t);
}

static void scene_lines(void)
{
    glClearColor(0, 0, 0.3f, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    glEnable(GL_SCISSOR_TEST); glScissor(8, 8, 96, 64);
    glColorMask(GL_TRUE, GL_TRUE, GL_FALSE, GL_TRUE);
    glBegin(GL_LINE_LOOP);
    glColor3f(1, 1, 1); glVertex2f(-0.8f, -0.8f); glVertex2f(0.8f, -0.75f); glVertex2f(0.7f, 0.8f);
    glEnd();
    glBegin(GL_POINTS);
    for (int i = 0; i < 16; ++i) { glColor3f(1, 0.5f, 0.25f); glVertex2f(-0.9f + 0.11f * (float)i, 0.3f); }
    glEnd();
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDisable(GL_SCISSOR_TEST);
    glFinish();
}

static void scene_fallback(void)
{
    /* Fog and a partly clipped triangle: both must stay on Mesa's swrast path. */
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glEnable(GL_FOG); glFogi(GL_FOG_MODE, GL_LINEAR); glFogf(GL_FOG_START, 0); glFogf(GL_FOG_END, 1);
    glBegin(GL_TRIANGLES);
    glColor3f(1, 0, 0); glVertex3f(-0.5f, -0.5f, -0.5f); glVertex3f(0.5f, -0.5f, 0); glVertex3f(0, 0.5f, 0.5f);
    glEnd();
    glDisable(GL_FOG);
    glBegin(GL_TRIANGLES);
    glColor3f(0, 1, 0); glVertex3f(-1.5f, -0.5f, 0); glVertex3f(0.5f, 0.9f, 0); glVertex3f(0.2f, -0.9f, 0);
    glEnd();
    glFinish();
}

struct scene { const char *name; void (*draw)(void); int expect_hw; };
static const struct scene scenes[] = {
    {"triangle", scene_triangle, 1}, {"depth/cull/perspective/flat", scene_depth, 1},
    {"texture/blend/alpha", scene_texture, 1}, {"lines/points/scissor/mask", scene_lines, 1},
    {"fog+clipped (swrast)", scene_fallback, 0},
};

static uint8_t image[2][W * H * 4];

static void run(unsigned cls, const struct scene *s)
{
    unsigned long hw_batches, sw_batches, same = 0, close = 0, differ = 0;
    for (int pass = 0; pass < 2; ++pass) {
        create(cls, pass == 0);
        s->draw();
        CHECK(!glGetError());
        CHECK(!render.error && !refused && !violations);
        if (pass == 0) { hw_batches = render.hw_batches; sw_batches = render.sw_batches; }
        else CHECK(!render.hw_batches && !submitted);
        glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, image[pass]);
        destroy();
    }
    if (s->expect_hw) CHECK(hw_batches > 0);
    else CHECK(hw_batches == 0 && sw_batches > 0);
    for (unsigned i = 0; i < W * H; ++i) {
        int max = 0;
        for (unsigned k = 0; k < 4; ++k) {
            int d = abs((int)image[0][4 * i + k] - (int)image[1][4 * i + k]);
            if (d > max) max = d;
        }
        if (!max) ++same; else if (max <= 8) ++close; else ++differ;
    }
    printf("sis315 mesa class 0x%x %-30s hw batches %3lu, sw batches %3lu; vs swrast: identical %5lu, within 8/255 %5lu, "
           "different %5lu (diagnostic)\n", cls, s->name, hw_batches, sw_batches, same, close, differ);
}

int main(void)
{
    static const unsigned classes[2] = {0x400, 0x800};
    for (unsigned c = 0; c < 2; ++c)
        for (unsigned i = 0; i < sizeof scenes / sizeof scenes[0]; ++i) run(classes[c], &scenes[i]);
    printf("sis315 mesa: all checks PASS\n");
    return 0;
}
