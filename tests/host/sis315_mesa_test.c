/* SPDX-License-Identifier: MIT
 * fx-sis315 rounds 2-3: the SiS 315/330 renderer inside the pinned Mesa 6.5.3 core. Real GL calls go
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
#include "texobj.h"
#include "swrast/swrast.h"
#include "swrast_setup/swrast_setup.h"
#include "tnl/tnl.h"
#include "tnl/t_context.h"
#include "tnl/t_pipeline.h"
#include "vbo/vbo.h"
#include "drivers/common/driverfuncs.h"
#include "GL/gl.h"
#include "sis315_render.h"
#include "sis315_spans.h"
#include "sis315_model.h"
#include "../../src/kernel/drivers/video/sis/sis315_3d_owner.h"
#include <errno.h>
#include <math.h>
#include <stddef.h>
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
static void zs_record(const uint32_t *words, unsigned count);
static void lit_record(const uint32_t *words, unsigned count);
static float bitmap_corner[16][2];
static unsigned bitmap_quads;
/* Round 8: the colour word of every untextured vertex (four-word vertices, spec 6.3) while set. */
static int vc_capture;
static uint32_t vc_words[64];
static unsigned vc_count;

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
        static const unsigned show[] = {0x8adc, 0x8ae0, 0x8aac, 0x8ab0, 0x8ab4, 0x8b00, 0x8b04, 0x9400, 0x9a00, 0x9a04};
        fprintf(stderr, "refused word %u of %u: %08x %08x\n", at, count, words[at], at + 1 < count ? words[at + 1] : 0);
        for (unsigned k = 0; k < sizeof show / sizeof show[0]; ++k)
            for (unsigned i = at; i-- > 0;)
                if (words[i] == (SIS315_W3D | show[k]) && i + 1 < at) {
                    fprintf(stderr, "  %04x = %08x\n", show[k], words[i + 1]);
                    break;
                }
        ++refused;
        return -EINVAL;
    }
    model.allowed = allowed;
    model.error = 0;
    if (sis315_model_run(&model, words, count)) { fprintf(stderr, "model: %s\n", model.error); exit(1); }
    violations += model.violations;
    model.violations = 0;
    ++submitted;
    zs_record(words, count);
    lit_record(words, count);
    /* Round 8: the colour words of untextured vertices (0x8AE0 = 4 << 20, colour the fourth word). */
    if (vc_capture) {
        unsigned vw = 0;
        for (unsigned i = 0; i + 1 < count; ++i) {
            if (words[i] == (SIS315_W3D | 0x8ae0u)) { vw = words[i + 1] >> 20 & 0x3fu; ++i; continue; }
            if (words[i] == SIS315_PACKET3D && (words[i + 1] & 0xfff00000u) == SIS315_PACKET_LEN && vw == 4) {
                unsigned n = words[i + 1] & 0xfffffu;
                for (unsigned k = 0; k + 3 < n && i + 2 + k + 3 < count; k += 4)
                    if (vc_count < 64) vc_words[vc_count++] = words[i + 2 + k + 3];
                i += 1 + n;
            }
        }
    }
    /* Round 7: the first corner of every bitmap quad (six seven-word vertices). */
    for (unsigned i = 0; i + 9 < count; ++i)
        if (words[i] == SIS315_PACKET3D && words[i + 1] == (SIS315_PACKET_LEN | 42u) && bitmap_quads < 16) {
            memcpy(&bitmap_corner[bitmap_quads][0], &words[i + 2], 4);
            memcpy(&bitmap_corner[bitmap_quads++][1], &words[i + 3], 4);
        }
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

/* The 24/8 surface's first stencil use: the planes are the simulated video memory itself, so the
 * conversion of sis315_planes_stencil_layout is the platform's whole job (sis315_dri.c adds the
 * read and write-back of card memory). */
static struct sis315_planes planes;
static unsigned long layout_calls;
static int stencil_layout_hook(void *ctx)
{
    (void)ctx;
    ++layout_calls;
    return sis315_planes_stencil_layout(&planes);
}

/* ---- renderbuffers over the simulated video memory (sdk/mesa-historical/sis315_spans.c) ---- */

static unsigned char *plane_address(void *ctx, unsigned plane, unsigned x, unsigned row)
{
    (void)ctx;
    if (plane == 2) return vram + layout.depth + row * layout.depth_pitch + x * (layout.depth_bpp / 8u);
    return vram + (plane ? layout.back : layout.front) + row * layout.pitch + x * (layout.bpp / 8u);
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
static struct sis315_rb front, back, depth, stencil;

/* Round 11: scene zpka runs with a 16-bit-per-channel software accumulation buffer (every pixel
 * format of sisgl.dll has a 64-bit one). */
static int with_accum;
static void create(unsigned cls, int hardware, enum sis315_depth mode)
{
    GLint accum = with_accum ? 16 : 0;
    struct dd_function_table functions;
    unsigned zbits = sis315_visual_depth_bits(mode), sbits = mode == SIS315_Z24S8 ? 8u : 0u;
    memset(vram, 0, sizeof vram);
    CHECK(!sis315_3d_plan(cls, W, H, 32, mode == SIS315_Z16 ? 16 : 32, W * 4u, 0, 1u << 20, VRAM - (1u << 20), VRAM,
                          &layout));
    sis315_3d_binding_of(&layout, &binding);
    sis315_model_init(&model, vram, VRAM, 0, cls);
    submitted = refused = violations = 0;
    visual = _mesa_create_visual(GL_TRUE, GL_TRUE, GL_FALSE, 8, 8, 8, 8, 0, (GLint)zbits, (GLint)sbits, accum, accum,
                                 accum, accum, 1);
    CHECK(visual);
    _mesa_init_driver_functions(&functions);
    functions.UpdateState = update_state;
    functions.GetBufferSize = NULL;
    context = _mesa_create_context(visual, NULL, &functions, NULL);
    CHECK(context);
    _mesa_enable_sw_extensions(context);
    _mesa_enable_1_3_extensions(context);
    _mesa_enable_1_4_extensions(context);
    framebuffer = _mesa_create_framebuffer(visual);
    CHECK(framebuffer);
    planes = (struct sis315_planes){0, plane_address, W, H, 32, mode, 0};
    CHECK(!sis315_rb_colour(&front, &planes, 0) && !sis315_rb_colour(&back, &planes, 1) && !sis315_rb_depth(&depth, &planes));
    _mesa_add_renderbuffer(framebuffer, BUFFER_FRONT_LEFT, &front.base);
    _mesa_add_renderbuffer(framebuffer, BUFFER_BACK_LEFT, &back.base);
    _mesa_add_renderbuffer(framebuffer, BUFFER_DEPTH, &depth.base);
    if (sbits) {
        CHECK(!sis315_rb_stencil(&stencil, &planes));
        _mesa_add_renderbuffer(framebuffer, BUFFER_STENCIL, &stencil.base);
    }
    if (with_accum) _mesa_add_soft_renderbuffers(framebuffer, GL_FALSE, GL_FALSE, GL_FALSE, GL_TRUE, GL_FALSE, GL_FALSE);
    CHECK(_swrast_CreateContext(context) && _vbo_CreateContext(context) && _tnl_CreateContext(context) &&
          _swsetup_CreateContext(context));
    _swsetup_Wakeup(context);
    TNL_CONTEXT(context)->Driver.RunPipeline = _tnl_run_pipeline;
    _mesa_make_current(context, framebuffer, framebuffer);
    _mesa_resize_framebuffer(context, framebuffer, W, H);
    memset(&render, 0, sizeof render);
    render.target = (struct sis315_target){.chip_class = cls, .width = W, .height = H, .colour_bpp = 32,
                                           .colour_offset = layout.back, .colour_pitch = layout.pitch,
                                           .depth_bpp = layout.depth_bpp, .depth_mode = mode,
                                           .depth_offset = layout.depth, .depth_pitch = layout.depth_pitch,
                                           .vram_bytes = VRAM};
    render.front_offset = layout.front;
    render.back_offset = layout.back;
    render.heap_offset = layout.texture;
    render.heap_bytes = layout.texture_bytes;
    render.hooks = (struct sis315_render_hooks){0, submit, upload, stencil_layout_hook};
    layout_calls = 0;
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

static void perspective(void)
{
    glMatrixMode(GL_PROJECTION); glLoadIdentity(); glFrustum(-1, 1, -1, 1, 1, 10);
    glMatrixMode(GL_MODELVIEW); glLoadIdentity();
}
static void identity(void)
{
    glMatrixMode(GL_PROJECTION); glLoadIdentity(); glMatrixMode(GL_MODELVIEW); glLoadIdentity();
}

static void scene_fog_clip(void)
{
    /* Linear and EXP2 fog on the chip, and a triangle crossing the near plane (the engine clips). */
    static const GLfloat colour[4] = {0.25f, 0.5f, 0.75f, 1};
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    perspective();
    glEnable(GL_FOG); glFogfv(GL_FOG_COLOR, colour);
    glFogi(GL_FOG_MODE, GL_LINEAR); glFogf(GL_FOG_START, 2); glFogf(GL_FOG_END, 6);
    glBegin(GL_TRIANGLES);
    glColor3f(1, 0, 0); glVertex3f(-2, -2, -3); glColor3f(0, 1, 0); glVertex3f(0, -2, -5); glColor3f(1, 1, 1); glVertex3f(-1, 0, -3);
    glEnd();
    glFogi(GL_FOG_MODE, GL_EXP2); glFogf(GL_FOG_DENSITY, 0.2f);
    glBegin(GL_TRIANGLES);
    glColor3f(1, 1, 0); glVertex3f(0.5f, -2, -3); glVertex3f(2, -2, -4); glVertex3f(1, 0, -3);
    glEnd();
    glDisable(GL_FOG);
    glBegin(GL_TRIANGLES); /* one vertex behind the eye */
    glColor3f(0, 1, 1); glVertex3f(-1, 0.5f, -2); glVertex3f(1, 0.5f, -2); glVertex3f(0, 1.5f, 1);
    glEnd();
    glFinish();
    identity();
}

static void scene_stencil(void)
{
    /* Z24S8: the 2D depth clear before the first stencil use, the switch, a stencil mask, drawing
     * through it, depth on the word, a scissored 3D stencil clear. */
    glClearColor(0, 0, 0, 1);
    glClearStencil(0); glClearDepth(1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    glFinish();
    {
        /* Round 4, both passes: the clear before the first stencil use leaves the 32-bit word of 1.0
         * (a stencil clear must not touch it: the surface has no stencil storage yet), and the
         * switch converts it to the 24/8 field. */
        uint32_t z;
        memcpy(&z, plane_address(0, 2, 2, H - 3u), 4);
        CHECK(z == 0x02000000u && !planes.stencil_layout);
        glEnable(GL_STENCIL_TEST);
        memcpy(&z, plane_address(0, 2, 2, H - 3u), 4);
        CHECK(z == sis315_model_z24s8(1.0f, 0) && planes.stencil_layout);
    }
    glStencilFunc(GL_ALWAYS, 1, 0xff); glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    glBegin(GL_TRIANGLES);
    glVertex2f(-0.8f, -0.8f); glVertex2f(0.8f, -0.8f); glVertex2f(0, 0.8f);
    glEnd();
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glStencilFunc(GL_EQUAL, 1, 0xff); glStencilOp(GL_KEEP, GL_KEEP, GL_INCR);
    glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LESS);
    glBegin(GL_QUADS);
    glColor3f(1, 0.5f, 0); glVertex3f(-1, -1, 0.2f); glVertex3f(1, -1, 0.2f); glVertex3f(1, 1, 0.2f); glVertex3f(-1, 1, 0.2f);
    glEnd();
    glDisable(GL_STENCIL_TEST);
    glBegin(GL_TRIANGLES); /* depth test against the Z24S8 word */
    glColor3f(0, 0, 1); glVertex3f(-1, -1, 0.5f); glVertex3f(1, -1, -0.5f); glVertex3f(0, 1, 0);
    glEnd();
    glDisable(GL_DEPTH_TEST);
    /* a scissored stencil-only clear */
    glEnable(GL_SCISSOR_TEST); glScissor(0, 0, 64, 64); glClearStencil(7); glClear(GL_STENCIL_BUFFER_BIT);
    glDisable(GL_SCISSOR_TEST);
    glFinish();
}

/* Round 4: the 24/8 surface's depth drawn in the 32-bit layout, then the first stencil use
 * (glEnable(GL_STENCIL_TEST)) converts it and the stencil layout depth-tests against it. */
static void scene_layout_switch(void)
{
    glClearColor(0, 0, 0, 1); glClearDepth(1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);     /* 2D fill of the 32-bit word */
    glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LESS);
    glBegin(GL_QUADS);                                      /* left half at window z 0.5 */
    glColor3f(0, 1, 0); glVertex3f(-1, -1, 0); glVertex3f(0, -1, 0); glVertex3f(0, 1, 0); glVertex3f(-1, 1, 0);
    glEnd();
    CHECK(!render.target.stencil_layout && !planes.stencil_layout);
    glEnable(GL_STENCIL_TEST);                              /* the switch */
    CHECK(render.target.stencil_layout && planes.stencil_layout);
    glStencilFunc(GL_ALWAYS, 3, 0xff); glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
    glBegin(GL_QUADS);                                      /* window z 0.75: passes on the right only */
    glColor3f(1, 0, 0); glVertex3f(-1, -1, .5f); glVertex3f(1, -1, .5f); glVertex3f(1, 1, .5f); glVertex3f(-1, 1, .5f);
    glEnd();
    glDisable(GL_STENCIL_TEST); glDisable(GL_DEPTH_TEST);
    glFinish();
    {
        uint32_t left, right;
        memcpy(&left, plane_address(0, 2, 10, 64), 4);
        memcpy(&right, plane_address(0, 2, 100, 64), 4);
        CHECK(left >> 24 == 0 && right >> 24 == 3);
        /* The hardware pass's exact words (swrast rounds depth through Mesa's 24-bit value). */
        if (!render.force_software)
            CHECK(left == sis315_model_z24s8(.5f, 0) && (right & 0xffffffu) == sis315_model_z24s8(.75f, 0));
    }
}

static void scene_z32(void)
{
    glClearColor(0, 0, 0, 1); glClearDepth(1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LEQUAL);
    glBegin(GL_TRIANGLES);
    glColor3f(1, 0, 0); glVertex3f(-1, -1, -0.5f); glVertex3f(1, -1, 0.5f); glVertex3f(0, 1, 0);
    glColor3f(0, 1, 0); glVertex3f(-1, 1, -0.2f); glVertex3f(1, 1, 0.2f); glVertex3f(0, -1, 0.1f);
    glEnd();
    glDisable(GL_DEPTH_TEST);
    glFinish();
}

static void upload_levels(GLint internal, GLenum format, GLenum type, unsigned size, int chain)
{
    static GLubyte texels[64 * 64 * 4];
    for (unsigned level = 0, s = size; s >= 1; ++level, s /= 2) {
        for (unsigned i = 0; i < s * s * 4; ++i) texels[i] = (GLubyte)((i * 37u + level * 80u + 11u) & 255u);
        glTexImage2D(GL_TEXTURE_2D, (GLint)level, internal, (GLsizei)s, (GLsizei)s, 0, format, type, texels);
        if (!chain) break;
    }
}

static void scene_textures(void)
{
    /* Mipmaps (trilinear), two units (MODULATE then ADD), BLEND with an environment colour,
     * the ICD's formats (RGBA4 -> A4R4G4B4, RGB5 -> X1R5G5B5, LUMINANCE -> X8R8G8B8, GL_RGB from
     * 5-6-5 -> X1R5G5B5), a 4x4 texture with 16-byte rows, mirror and clamp wrapping. */
    static const GLfloat env[4] = {0.2f, 0.4f, 1.0f, 1};
    GLuint t[6];
    glClearColor(0.1f, 0.1f, 0.1f, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    glGenTextures(6, t);
    glBindTexture(GL_TEXTURE_2D, t[0]);
    upload_levels(GL_RGBA, GL_RGBA, GL_UNSIGNED_BYTE, 64, 1);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glEnable(GL_TEXTURE_2D);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glBegin(GL_QUADS); /* minified: 64 texels over about 24 pixels */
    glColor3f(1, 1, 1);
    glTexCoord2f(0, 0); glVertex2f(-1, -1); glTexCoord2f(1, 0); glVertex2f(-0.6f, -1);
    glTexCoord2f(1, 1); glVertex2f(-0.6f, -0.6f); glTexCoord2f(0, 1); glVertex2f(-1, -0.6f);
    glEnd();
    /* two units */
    glActiveTextureARB(GL_TEXTURE1_ARB);
    glBindTexture(GL_TEXTURE_2D, t[1]);
    upload_levels(GL_RGB, GL_RGB, GL_UNSIGNED_BYTE, 4, 0);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glEnable(GL_TEXTURE_2D);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_ADD);
    glBegin(GL_QUADS);
    glColor3f(0.5f, 0.5f, 0.5f);
    glMultiTexCoord2fARB(GL_TEXTURE0_ARB, 0, 0); glMultiTexCoord2fARB(GL_TEXTURE1_ARB, 0, 0); glVertex2f(-0.5f, -1);
    glMultiTexCoord2fARB(GL_TEXTURE0_ARB, 1, 0); glMultiTexCoord2fARB(GL_TEXTURE1_ARB, 2, 0); glVertex2f(0, -1);
    glMultiTexCoord2fARB(GL_TEXTURE0_ARB, 1, 1); glMultiTexCoord2fARB(GL_TEXTURE1_ARB, 2, 2); glVertex2f(0, -0.5f);
    glMultiTexCoord2fARB(GL_TEXTURE0_ARB, 0, 1); glMultiTexCoord2fARB(GL_TEXTURE1_ARB, 0, 2); glVertex2f(-0.5f, -0.5f);
    glEnd();
    glDisable(GL_TEXTURE_2D);
    glActiveTextureARB(GL_TEXTURE0_ARB);
    /* BLEND with a luminance texture, and the formats */
    {
        static const struct { GLint internal; GLenum format, type; GLenum mode; float x, y; } f[5] = {
            {GL_LUMINANCE, GL_LUMINANCE, GL_UNSIGNED_BYTE, GL_BLEND, 0.1f, -1},
            {GL_RGBA4, GL_RGBA, GL_UNSIGNED_BYTE, GL_REPLACE, 0.6f, -1},
            {GL_RGB5, GL_RGB, GL_UNSIGNED_BYTE, GL_REPLACE, -1, -0.4f},
            {GL_RGB, GL_RGB, GL_UNSIGNED_SHORT_5_6_5, GL_DECAL, -0.5f, -0.4f},
            {GL_INTENSITY, GL_LUMINANCE, GL_UNSIGNED_BYTE, GL_MODULATE, 0, -0.4f},
        };
        glTexEnvfv(GL_TEXTURE_ENV, GL_TEXTURE_ENV_COLOR, env);
        for (unsigned i = 0; i < 5; ++i) {
            glBindTexture(GL_TEXTURE_2D, t[2 + (i % 4)]);
            upload_levels(f[i].internal, f[i].format, f[i].type, 16, 0);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, i == 1 ? GL_MIRRORED_REPEAT : GL_REPEAT);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, i == 2 ? GL_CLAMP_TO_EDGE : GL_REPEAT);
            glEnable(GL_TEXTURE_2D);
            glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, f[i].mode);
            glBegin(GL_QUADS);
            glColor4f(1, 1, 1, 0.75f);
            glTexCoord2f(0, 0); glVertex2f(f[i].x, f[i].y); glTexCoord2f(2, 0); glVertex2f(f[i].x + 0.4f, f[i].y);
            glTexCoord2f(2, 2); glVertex2f(f[i].x + 0.4f, f[i].y + 0.4f); glTexCoord2f(0, 2); glVertex2f(f[i].x, f[i].y + 0.4f);
            glEnd();
        }
    }
    glDisable(GL_TEXTURE_2D);
    glFinish();
    glDeleteTextures(6, t);
}

/* Round 7: glBitmap on the chip (spec 7.3), against Mesa's own bitmap: sizes that need padding,
 * origins, a bitmap crossing the window edge, the scissor, the depth test with the raster depth, the
 * unpack state (CiukiOS follows GL; sisgl.dll ignores it), with an axis-aligned quad drawn in
 * between. Every raster position minus origin has a fraction below one half: there the vendor's quad
 * (x - 0.5, y from the top - 0.5 - 2^-11) covers the pixels GL's floor() names in the host model
 * (spec 7.3; at fractions of one half and more it is one pixel off GL, E15). The scene must match
 * Mesa's bitmap pixel for pixel. */
extern void GLAPIENTRY glWindowPos2iARB(GLint x, GLint y);
#define BITMAPS 9u
static void bitmap_pos(float x, float y, float z)
{
    glRasterPos3f(2.0f * x / (float)W - 1.0f, 2.0f * y / (float)H - 1.0f, z);
}
static void bitmap_calls(void)
{
    static GLubyte bits[64 * 64 / 8];
    for (unsigned i = 0; i < sizeof bits; ++i) bits[i] = (GLubyte)(i * 37u + 11u);
    glClearColor(0.25f, 0.25f, 0.25f, 1);
    glClearDepth(1.0);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glColor3f(0.2f, 0.6f, 0.8f);
    bitmap_pos(6.25f, 6.25f, 0);
    glBitmap(4, 2, 0, 0, 6, 1, bits);
    glBitmap(13, 5, 0, 0, 0, 0, bits);
    glColor4f(1, 0.25f, 0.75f, 1);
    glWindowPos2iARB(20, 30);
    glBitmap(33, 17, 1.75f, 0.75f, 0, 0, bits);
    glWindowPos2iARB(100, 100);
    glBitmap(64, 64, 0, 0, 0, 0, bits);                   /* crosses the window's top and right edges */
    glPixelStorei(GL_UNPACK_LSB_FIRST, GL_TRUE);
    glWindowPos2iARB(5, 60);
    glBitmap(13, 3, 0, 0, 0, 0, bits);
    glPixelStorei(GL_UNPACK_LSB_FIRST, GL_FALSE);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glWindowPos2iARB(5, 70);
    glBitmap(13, 3, 0, 0, 0, 0, bits);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glEnable(GL_SCISSOR_TEST);
    glScissor(40, 60, 20, 20);
    glWindowPos2iARB(35, 55);
    glBitmap(64, 64, 0, 0, 0, 0, bits);
    glDisable(GL_SCISSOR_TEST);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glBegin(GL_QUADS);
    glColor3f(0, 1, 0); glVertex3f(-1, 0, 0); glVertex3f(0, 0, 0); glVertex3f(0, 1, 0); glVertex3f(-1, 1, 0);
    glEnd();
    glColor3f(1, 1, 0);
    bitmap_pos(3.25f, 67.25f, 0.5f);                      /* behind the quad: hidden */
    glBitmap(32, 32, 0, 0, 0, 0, bits);
    bitmap_pos(28.25f, 67.25f, -0.5f);                    /* in front of it */
    glBitmap(32, 32, 0, 0, 0, 0, bits);
    glDisable(GL_DEPTH_TEST);
}
static void scene_bitmap(void)
{
    bitmap_quads = 0;
    bitmap_calls();
    glFinish();
    CHECK(render.force_software ? !render.bitmaps_hw : render.bitmaps_hw == BITMAPS && !render.bitmaps_sw);
    /* The third bitmap's exact origin (1.75, 0.75) at window position (20, 30): the vendor's words. */
    if (!render.force_software)
        CHECK(bitmap_quads == BITMAPS && bitmap_corner[2][0] == 17.75f &&
              bitmap_corner[2][1] == (float)(128.0 - 29.25 - 0.5 - 1.0 / 2048.0));
}
static void scene_bitmap_stencil(void)
{
    glEnable(GL_STENCIL_TEST);
    glClearStencil(0);
    glClear(GL_STENCIL_BUFFER_BIT);
    glStencilFunc(GL_ALWAYS, 0x21, 0xff);
    glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
    bitmap_calls();
    /* Only where a bitmap bit was drawn the stencil is 0x21: draw through it. */
    glStencilFunc(GL_EQUAL, 0x21, 0xff);
    glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
    glBegin(GL_QUADS);
    glColor3f(1, 0, 1); glVertex3f(-1, -1, 0); glVertex3f(1, -1, 0); glVertex3f(1, 1, 0); glVertex3f(-1, 1, 0);
    glEnd();
    glDisable(GL_STENCIL_TEST);
    glFinish();
    CHECK(render.force_software ? !render.bitmaps_hw : render.bitmaps_hw == BITMAPS && !render.bitmaps_sw);
}

/* Round 8 (spec 7.4): the vertex colour words follow sisgl.dll's packer, through Mesa's colour
 * path. Vertex i has the colour (v[i], v[i+1], v[i+2], v[i+3]) of the values below: the steps
 * 0.25/0.5/0.75, one ulp below 0.25 and above 0.5, 0.75 plus 2^-13 and 2^-12 steps, 0.5 minus
 * 2^-16 and 2^-15 steps, 0, 1, -1.5, 2, 1/255 and 254/255 (as single floats, by bit pattern). The
 * expected words are the vendor's for those values (test_sis315_vendor.py vertex_colour, pinned to
 * the zvc captures) after GL's clamp to [0, 1] (round 9, lead decision 1: -1.5 packs as 0, where the
 * vendor's packer alone would give 255 for the negative sum). */
static const uint32_t vc_bits[15] = {0x3e800000u, 0x3f000000u, 0x3f400000u, 0x3e7fffffu, 0x3f000001u, 0x3f400008u,
                                     0x3f400010u, 0x3efffffeu, 0x3efffffcu, 0x00000000u, 0x3f800000u, 0xbfc00000u,
                                     0x40000000u, 0x3b808081u, 0x3f7efeffu};
static const uint32_t vc_expect[15] = {0x3f4080c0u, 0x7f80c040u, 0xbfc04080u, 0xc04080c0u, 0x7f80c0c0u, 0x7fc0c080u,
                                       0x00c0807fu, 0xff807f00u, 0x007f00ffu, 0xff00ff00u, 0x01ff00ffu, 0xfe00ff01u,
                                       0x3fff01feu, 0x7f01fe40u, 0xbffe4080u};
static void scene_vertex_colours(void)
{
    float v[15];
    for (unsigned i = 0; i < 15; ++i) memcpy(&v[i], &vc_bits[i], 4);
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    vc_capture = 1;
    vc_count = 0;
    glBegin(GL_TRIANGLES);
    for (unsigned i = 0; i < 15; ++i) {
        float x = -0.9f + 0.35f * (float)(i / 3u);
        glColor4f(v[i], v[(i + 1) % 15], v[(i + 2) % 15], v[(i + 3) % 15]);
        glVertex2f(i % 3 == 1 ? x + 0.3f : x, i % 3 == 2 ? 0.5f : -0.5f);
    }
    glEnd();
    glFinish();
    vc_capture = 0;
    if (!render.force_software) {
        CHECK(vc_count == 15);
        for (unsigned i = 0; i < 15 && i < vc_count; ++i) {
            if (vc_words[i] != vc_expect[i]) fprintf(stderr, "vertex %u: colour %08x, expected %08x\n", i, vc_words[i], vc_expect[i]);
            CHECK(vc_words[i] == vc_expect[i]);
        }
    }
}

/* Round 9 (spec 5.1): lighting on the chip. A tessellated cap lit by a directional light with a
 * specular term and an attenuated positional spot light, then a colour-material patch: the stage
 * lights on the chip (lit_hw), the model evaluates the chip's lighting words (spec 5.1 model reading,
 * E16), compared with Mesa's own lighting as a diagnostic. */
static void scene_lighting(void)
{
    static const GLfloat pos0[4] = {0.3f, 0.5f, 1.0f, 0.0f}, spec[4] = {1, 1, 1, 1}, pos1[4] = {-0.5f, 0.2f, 0.8f, 1.0f};
    static const GLfloat dir1[3] = {0.4f, -0.1f, -1.0f}, dif1[4] = {0.2f, 0.4f, 1.0f, 1.0f};
    unsigned long hw0 = render.lit_hw;
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_LIGHTING);
    glEnable(GL_LIGHT0);
    glLightfv(GL_LIGHT0, GL_POSITION, pos0);
    glLightfv(GL_LIGHT0, GL_SPECULAR, spec);
    glEnable(GL_LIGHT1);
    glLightfv(GL_LIGHT1, GL_POSITION, pos1);
    glLightfv(GL_LIGHT1, GL_SPOT_DIRECTION, dir1);
    glLightf(GL_LIGHT1, GL_SPOT_CUTOFF, 40.0f);
    glLightf(GL_LIGHT1, GL_SPOT_EXPONENT, 2.0f);
    glLightfv(GL_LIGHT1, GL_DIFFUSE, dif1);
    glLightf(GL_LIGHT1, GL_LINEAR_ATTENUATION, 0.3f);
    glMaterialfv(GL_FRONT_AND_BACK, GL_SPECULAR, spec);
    glMaterialf(GL_FRONT_AND_BACK, GL_SHININESS, 20.0f);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glRotatef(20.0f, 1.0f, 0.0f, 0.0f);
    glBegin(GL_TRIANGLES);
    for (int i = 0; i < 8; ++i)
        for (int j = 0; j < 8; ++j) {
            float u[2] = {-0.8f + 0.2f * (float)i, -0.6f + 0.2f * (float)i}, v[2] = {-0.8f + 0.2f * (float)j, -0.6f + 0.2f * (float)j};
            static const int k[6][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 0}, {1, 1}, {0, 1}};
            for (int c = 0; c < 6; ++c) {
                float x = u[k[c][0]], y = v[k[c][1]], z = sqrtf(fmaxf(0.0f, 1.0f - x * x - y * y));
                glNormal3f(x, y, z);
                glVertex3f(x * 0.9f, y * 0.9f, z * 0.1f - 0.05f);
            }
        }
    glEnd();
    glEnable(GL_COLOR_MATERIAL);
    glBegin(GL_TRIANGLES);
    glColor3f(1, 0, 0); glNormal3f(0, 0, 1); glVertex3f(0.5f, 0.5f, 0.1f);
    glColor3f(0, 1, 0); glNormal3f(0.3f, 0, 0.95f); glVertex3f(0.95f, 0.5f, 0.1f);
    glColor3f(0, 0, 1); glNormal3f(0, 0.3f, 0.95f); glVertex3f(0.5f, 0.95f, 0.1f);
    glEnd();
    glFinish();
    glDisable(GL_COLOR_MATERIAL);
    glDisable(GL_LIGHT1);
    glDisable(GL_LIGHT0);
    glDisable(GL_LIGHTING);
    glDisable(GL_DEPTH_TEST);
    if (!render.force_software) CHECK(render.lit_hw > hw0 && !render.lit_sw);
}

static void scene_fallback(void)
{
    /* Line polygon mode and a texture LOD bias: both stay on Mesa's swrast path. */
    static GLubyte texels[16 * 16 * 4];
    GLuint t;
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    glPolygonMode(GL_FRONT_AND_BACK, GL_LINE);
    glBegin(GL_TRIANGLES);
    glColor3f(1, 0, 0); glVertex2f(-0.5f, -0.5f); glVertex2f(0.5f, -0.5f); glVertex2f(0, 0.5f);
    glEnd();
    glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    memset(texels, 200, sizeof texels);
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 16, 16, 0, GL_RGBA, GL_UNSIGNED_BYTE, texels);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexEnvf(GL_TEXTURE_FILTER_CONTROL_EXT, GL_TEXTURE_LOD_BIAS_EXT, 1.5f);
    glEnable(GL_TEXTURE_2D);
    glBegin(GL_TRIANGLES);
    glTexCoord2f(0, 0); glVertex2f(0.5f, 0.5f); glTexCoord2f(1, 0); glVertex2f(0.9f, 0.5f); glTexCoord2f(0, 1); glVertex2f(0.5f, 0.9f);
    glEnd();
    glDisable(GL_TEXTURE_2D);
    glFinish();
    glDeleteTextures(1, &t);
}

/* ---- round 5: the GL call orders of tests/host/sis315_vendor/zs_orders.inc --------------------- */

/* The scenes run here exactly as the vendor-ICD harness runs them; each mark's 0x8B0C words are
 * parsed as zs_summary in test_sis315_vendor.py parses the vendor's captures and compared with the
 * table of the vendor's words. */
#define ZS_STEPS 32   /* marks per scene (zpx has 11) */
struct zs_step { const char *mark; unsigned packets; uint32_t state, clear, last; unsigned bit11; int have_last, inclear, stated; };
static struct zs_step zs_steps[ZS_STEPS];
static int zs_nsteps, zs_on;
static uint32_t zs_logged[3][4][2];

static void lit_mark(const char *what);
static void mark(const char *what)
{
    lit_mark(what);
    if (!zs_on) return;
    CHECK(zs_nsteps < ZS_STEPS);
    zs_steps[zs_nsteps++] = (struct zs_step){what, 0, 0x1u, 0x2u, 0, 0, 0, 0, 0};
}
static void zs_record(const uint32_t *w, unsigned n)
{
    struct zs_step *m = zs_on && zs_nsteps ? &zs_steps[zs_nsteps - 1] : 0;
    for (unsigned i = 0; m && i < n;) {
        uint32_t h = w[i];
        if (h == SIS315_NIL || i + 1 >= n) {
            ++i;
        } else if ((h & 0x1ff00000u) == 0x16800000u && !(h >> 30)) {
            unsigned reg = h & 0xffffu;
            uint32_t v = w[i + 1];
            if (reg == 0x8b0c) {
                if (m->inclear && m->clear == 0x1u) m->clear = v;
                else if (!m->inclear) { m->last = v; m->have_last = 1; }
            } else if (reg == 0x8b00 && v == 0x00500000u && m->clear == 0x2u) {
                if (!m->stated && m->have_last) { m->state = m->last; m->stated = 1; }
                m->inclear = 1;
                m->clear = 0x1u;
            } else if (reg == 0x8b04 && m->inclear) {
                m->bit11 = (v >> 11) & 1u;
            }
            i += 2;
        } else if (h >> 30 == 2) {
            ++m->packets;
            if ((h & 0xffff0000u) == SIS315_PACKET3D && !m->stated && m->have_last) { m->state = m->last; m->stated = 1; }
            m->inclear = 0;
            i += 2 + (w[i + 1] & 0xfffffu);
        } else {
            ++i;
        }
    }
}
static void tri(void *tbl, float z0, float z1, float z2)
{
    (void)tbl;
    glBegin(GL_TRIANGLES);
    glColor3f(1, 0, 0); glVertex3f(-0.5f, -0.5f, z0);
    glColor3f(0, 1, 0); glVertex3f(0.5f, -0.5f, z1);
    glColor3f(0, 0, 1); glVertex3f(0.0f, 0.5f, z2);
    glEnd();
}
static void zs_log(const char *when, int i)
{
    unsigned k = !strcmp(when, "before") ? 0u : !strcmp(when, "cleared") ? 1u : 2u;
    uint32_t a, b;
    memcpy(&a, plane_address(0, 2, (unsigned)i, 0), 4);
    memcpy(&b, plane_address(0, 2, 100u + (unsigned)i, 100), 4);
    zs_logged[k][i][0] = a;
    zs_logged[k][i][1] = b;
}
#define ZS_TABLE void *tbl
#define ZS_WORD(k, i) ((uint32_t *)(void *)plane_address(0, 2, (k) ? 100u + (unsigned)(i) : (unsigned)(i), (k) ? 100u : 0u))
#define ZS_LOG(when, i) zs_log(when, i)
/* Round 6: the pixel scenes' stored values, checked against zs_pix_expect as they are logged. */
#define ZS_W W
#define ZS_H H
#define ZS_PIX(x, y) ((uint32_t *)(void *)plane_address(0, 2, (unsigned)(x), H - 1u - (unsigned)(y)))
static unsigned zs_pix_checked;
static void zs_plog_check(const char *scene, const char *tag, int i, uint32_t value);
#define ZS_PLOG(scene, tag, i, value) zs_plog_check(scene, tag, i, value)
#define ZS_WINDOWPOS2I(x, y) glWindowPos2iARB((x), (y))
#include "sis315_vendor/zs_orders.inc"
static void zs_plog_check(const char *scene, const char *tag, int i, uint32_t value)
{
    for (unsigned k = 0; k < sizeof zs_pix_expect / sizeof zs_pix_expect[0]; ++k) {
        const struct zs_pix *e = &zs_pix_expect[k];
        if (strcmp(e->scene, scene) || strcmp(e->tag, tag) || e->i != i) continue;
        if (e->value != value) {
            fprintf(stderr, "%s/%s[%d]: stored %08x, sisgl.dll %08x\n", scene, tag, i, value, e->value);
            exit(1);
        }
        ++zs_pix_checked;
        return;
    }
    fprintf(stderr, "%s/%s[%d]: no vendor row\n", scene, tag, i);
    exit(1);
}

static void check_zs_orders(unsigned cls)
{
    unsigned compared = 0, vendor_only = 0;
    zs_pix_checked = 0;
    for (unsigned sc = 0; sc < sizeof zs_scenes / sizeof zs_scenes[0]; ++sc) {
        create(cls, 1, SIS315_Z24S8);
        zs_nsteps = 0;
        zs_on = 1;
        /* The harness's preamble (sisload_scene.inc run_scene). */
        mark("begin");
        glMatrixMode(GL_PROJECTION); glLoadIdentity();
        glMatrixMode(GL_MODELVIEW); glLoadIdentity();
        mark("clear");
        glClearColor(0.25f, 0.5f, 0.75f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        glFinish();
        CHECK(zs_orders(0, zs_scenes[sc]));
        glFinish();
        zs_on = 0;
        CHECK(!glGetError() && !render.error && !refused && !violations);
        for (unsigned r = 0; r < sizeof zs_expect / sizeof zs_expect[0]; ++r) {
            const struct zs_expect *e = &zs_expect[r];
            const struct zs_step *m = 0;
            if (strcmp(e->scene, zs_scenes[sc])) continue;
            if (e->flags & ZS_VENDOR_ONLY) { ++vendor_only; continue; }
            for (int i = 0; i < zs_nsteps; ++i)
                if (!strcmp(zs_steps[i].mark, e->mark)) m = &zs_steps[i];
            CHECK(m);
            if (m->packets != e->packets || m->state != e->state || m->clear != e->clear ||
                (e->clear != ZS_NOCLEAR && m->bit11 != e->bit11)) {
                fprintf(stderr, "class 0x%x %s/%s: packets %u state %08x clear %08x bit11 %u; vendor %u %08x %08x %u\n",
                        cls, e->scene, e->mark, m->packets, m->state, m->clear, m->bit11, e->packets, e->state,
                        e->clear, e->bit11);
                exit(1);
            }
            ++compared;
        }
        if (!strcmp(zs_scenes[sc], "zstop")) {
            /* The stencil clear to 0 before the switch left the words; the switch shifted them, so
             * the top bits became the stencil (0 where they were zero, 0x3F where planted). */
            for (int i = 0; i < 4; ++i)
                for (int k = 0; k < 2; ++k) {
                    CHECK(zs_logged[0][i][k] == (zs_planted[i] | (k ? 0xfc000000u : 0)));
                    CHECK(zs_logged[1][i][k] == zs_logged[0][i][k]);
                    CHECK(zs_logged[2][i][k] == zs_logged[0][i][k] >> 2);
                    CHECK(zs_logged[2][i][k] >> 24 == (k ? 0x3fu : 0u));
                }
            CHECK(render.layout_switches == 1);
        }
        if (!strcmp(zs_scenes[sc], "zsel")) CHECK(!render.layout_switches && !planes.stencil_layout);
        /* Round 6: glPopAttrib never switches; the non-zero glClearStencil at r_sclear does. */
        if (!strcmp(zs_scenes[sc], "zpop")) CHECK(render.layout_switches == 1 && planes.stencil_layout);
        destroy();
    }
    CHECK(compared + vendor_only == sizeof zs_expect / sizeof zs_expect[0]);
    CHECK(zs_pix_checked == sizeof zs_pix_expect / sizeof zs_pix_expect[0]);
    printf("sis315 mesa class 0x%x zs call orders: %u marks match the vendor's 0x8B0C words, %u vendor-only; "
           "%u stored pixel values match\n", cls, compared, vendor_only, zs_pix_checked);
}

/* ---- round 9: the lighting scenes of tests/host/sis315_vendor/lit_scenes.inc ------------------- */

/* The scenes run here exactly as the vendor-ICD harness runs them; each mark's digest (the comment
 * above lit_expect in lit_scenes.inc) is computed over the CiukiOS streams as lit_digest in
 * test_sis315_vendor.py computes it over the vendor's captures, and compared with the vendor's. */
#define LIT_MARKS 720
static struct {
    int on;
    unsigned cls;
    uint32_t regs[0x2000 / 4];
    uint8_t set[0x2000 / 4];
    int n;
    /* round 13: sh, sn the light-slot writes of the mark's first block (clb_slots), sdone at its first fill or
     * packet; fill_end the first 0x8B04 after the first fill of the mark's first submission (fstate: 0
     * none yet, 1 after the fill, 2 done), first_sub the mark's first submission */
    struct { char mark[32]; uint32_t h; unsigned packets; uint32_t sh, fill_end; unsigned sn; int sdone, fstate, subs; } m[LIT_MARKS];
    const char *detail;   /* SIS315_LIT_DETAIL: a mark whose fed words are printed */
} lit;
static void lit_mark(const char *what)
{
    static unsigned long sw_seen;
    if (!lit.on) return;
    if (render.lit_sw != sw_seen && lit.n && getenv("SIS315_LIT_DUMP"))   /* diagnostic: the mark Mesa lit */
        fprintf(stderr, "lit by Mesa in %s\n", lit.m[lit.n - 1].mark);
    sw_seen = render.lit_sw;
    CHECK(lit.n < LIT_MARKS);
    snprintf(lit.m[lit.n].mark, sizeof lit.m[lit.n].mark, "%s", what);
    lit.m[lit.n].h = 0x811c9dc5u;
    lit.m[lit.n].sh = 0x811c9dc5u;
    lit.m[lit.n].fill_end = 0;
    lit.m[lit.n].sn = 0;
    lit.m[lit.n].sdone = lit.m[lit.n].fstate = lit.m[lit.n].subs = 0;
    lit.m[lit.n++].packets = 0;
}
static uint32_t lit_feed(uint32_t h, uint32_t w)
{
    for (unsigned b = 0; b < 4; ++b) h = (h ^ ((w >> (8 * b)) & 0xffu)) * 0x01000193u;
    return h;
}
static int lit_in_set(unsigned reg)
{
    static const unsigned fixed[] = {0x8aac, 0x8ab0, 0x8ab4, 0x8adc, 0x8ae0, 0x8b00, 0x8b04, 0x9400, 0x9a00, 0x9a04,
                                     0x9aa4, 0x9aa8, 0x9aac};
    unsigned slot_bytes = lit.cls == 0x400 ? 0x80u : 0x60u;
    for (unsigned i = 0; i < sizeof fixed / sizeof fixed[0]; ++i)
        if (reg == fixed[i]) return 1;
    if ((reg >= 0x9610 && reg <= 0x9630) || (reg >= 0x9a10 && reg <= 0x9a50)) return 1;
    if (reg >= 0x9a60 && reg <= 0x9aa0) return (lit.regs[(0x9400 - 0x8000) / 4] & 9u) == 9u;
    if (reg >= 0x9b00 && reg < 0x9b00 + 8 * slot_bytes && lit.regs[(0x8adc - 0x8000) / 4] == 1u)
        return (lit.regs[(0x9a00 - 0x8000) / 4] >> ((reg - 0x9b00) / slot_bytes)) & 1u;
    return 0;
}
static void lit_record(const uint32_t *w, unsigned n)
{
    int first_sub = lit.on && lit.n && lit.m[lit.n - 1].subs++ == 0;
    for (unsigned i = 0; lit.on && i < n;) {
        uint32_t h = w[i];
        if (h == SIS315_NIL || i + 1 >= n) {
            ++i;
        } else if ((h & 0x1ff00000u) == 0x16800000u && !(h >> 30)) {
            unsigned reg = h & 0xffffu;
            if (reg >= 0x8000 && reg < 0xa000) { lit.regs[(reg - 0x8000) / 4] = w[i + 1]; lit.set[(reg - 0x8000) / 4] = 1; }
            if (lit.n && first_sub) {   /* round 13: clb_slots */
                if (reg >= 0x9b00 && reg < 0xa000 && !lit.m[lit.n - 1].sdone) {
                    lit.m[lit.n - 1].sh = lit_feed(lit_feed(lit.m[lit.n - 1].sh, reg), w[i + 1]);
                    lit.m[lit.n - 1].sn++;
                }
                if (reg == 0x8b04 && lit.m[lit.n - 1].fstate == 1) {
                    lit.m[lit.n - 1].fill_end = w[i + 1];
                    lit.m[lit.n - 1].fstate = 2;
                }
            }
            i += 2;
        } else if (h >> 30 == 2) {
            unsigned len = w[i + 1] & 0xfffffu;
            if (lit.n && first_sub) {
                lit.m[lit.n - 1].sdone = 1;
                if (h == SIS315_PACKET2D_FILL && !lit.m[lit.n - 1].fstate) lit.m[lit.n - 1].fstate = 1;
            }
            if ((h & 0xffff0000u) == SIS315_PACKET3D && lit.n) {
                uint32_t d = lit.m[lit.n - 1].h;
                int show = lit.detail && !strcmp(lit.detail, lit.m[lit.n - 1].mark);
                for (unsigned reg = 0x95e0; show && reg < 0x9610; reg += 4)
                    fprintf(stderr, "  mv %04x = %08x\n", reg, lit.regs[(reg - 0x8000) / 4]);
                for (unsigned reg = 0x8000; reg < 0xa000; reg += 4)
                    if (lit.set[(reg - 0x8000) / 4] && lit_in_set(reg)) {
                        uint32_t v = lit.regs[(reg - 0x8000) / 4] & (reg == 0x8b00 ? ~0x200u : reg == 0x9a00 ? ~0xe0000u : ~0u);
                        d = lit_feed(lit_feed(d, reg), v);
                        if (show) fprintf(stderr, "  %04x = %08x\n", reg, v);
                    }
                d = lit_feed(d, len);
                for (unsigned k = 0; k < len && i + 2 + k < n; ++k) {
                    d = lit_feed(d, w[i + 2 + k]);
                    if (show) fprintf(stderr, "  v%u %08x\n", k, w[i + 2 + k]);
                }
                lit.m[lit.n - 1].h = d;
                lit.m[lit.n - 1].packets++;
            }
            i += 2 + len;
        } else {
            ++i;
        }
    }
}
#define LIT_TABLE void *tbl
#define LIT_MTC(u, s, t) glMultiTexCoord2fARB((GLenum)(u), (s), (t))
#define LIT_ACT(u) glActiveTextureARB((GLenum)(u))
#define LIT_EXPECT_ERROR(e) CHECK(glGetError() == (GLenum)(e))
#define LIT_CALL GLAPIENTRY
#define LIT_PROC(n) sis315_render_proc(n)
#define PX_TEXIMAGE3D glTexImage3D
#define PX_COPYTEXSUB3D glCopyTexSubImage3D
#define PX_ERROR(vendor, ciukios) do {                                                                    \
        GLenum got_ = glGetError();                                                                   \
        if (got_ != (GLenum)(ciukios)) fprintf(stderr, "px_calls.inc:%d: error %x, expected %x\n", __LINE__, got_, (unsigned)(ciukios)); \
        CHECK(got_ == (GLenum)(ciukios));                                                             \
        (void)(vendor);                                                                               \
    } while (0)
#include "sis315_vendor/lit_scenes.inc"

static void check_lighting(unsigned cls)
{
    /* Round 11: zpkt, zpku (unlit) and zpkc, the packet boundaries (pkt_calls.inc). */
    static const char *scenes[] = {"zlit", "zlit2", "zlitv", "zlitcm", "zlitva", "zlitcm2", "zpkt", "zpku", "zpkc", "zpka",
                                   "zpkv", "zcap", "zsgis", "zpkm", "zclb"};
    unsigned compared = 0, deviations = 0;
    uint32_t list_materials = 0, immediate_materials = 1;
    unsigned list_packets = 0, immediate_packets = 0;
    const char *dump = getenv("SIS315_LIT_DUMP");
    lit.detail = getenv("SIS315_LIT_DETAIL");
    const char *only = getenv("SIS315_LIT_SCENE");   /* diagnostic: one scene, no gates on the table */
    for (unsigned sc = 0; sc < sizeof scenes / sizeof scenes[0]; ++sc) {
        unsigned long hw0, batches0;
        if (only && strcmp(only, scenes[sc])) continue;
        int unlit = !strcmp(scenes[sc], "zpku") || !strcmp(scenes[sc], "zsgis");
        with_accum = !strcmp(scenes[sc], "zpka");
        create(cls, 1, SIS315_Z16);
        with_accum = 0;
        memset(&lit, 0, offsetof(__typeof__(lit), detail));
        lit.cls = cls;
        lit.on = 1;
        mark("begin");
        glMatrixMode(GL_PROJECTION); glLoadIdentity();
        glMatrixMode(GL_MODELVIEW); glLoadIdentity();
        mark("clear");
        glClearColor(0.25f, 0.5f, 0.75f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        glFinish();
        hw0 = render.lit_hw;
        batches0 = render.hw_batches;
        CHECK(lit_scenes(0, scenes[sc]));
        glFinish();
        lit.on = 0;
        if (glGetError() || render.error || refused || violations || (!unlit && render.lit_hw <= hw0) || render.lit_sw)
            fprintf(stderr, "class 0x%x %s: error %d refused %lu violations %lu lit on the chip %lu, by Mesa %lu\n", cls,
                    scenes[sc], render.error, refused, violations, render.lit_hw - hw0, render.lit_sw);
        CHECK(!glGetError() && !render.error && !refused && !violations);
        CHECK(dump || ((unlit ? render.hw_batches > batches0 : render.lit_hw > hw0) && !render.lit_sw));
        if (!strcmp(scenes[sc], "zcap")) {
            /* Round 12 (spec 4, "Packet capacity"): the long draws closed packets at the full block. */
            CHECK(render.block_closes >= 100);
            printf("sis315 mesa class 0x%x packet capacity: %lu packets closed past the 32768-word block\n", cls,
                   render.block_closes);
        }
        if (!strcmp(scenes[sc], "zclb")) {
            /* Round 13 (spec 7, item R12-1): the clears that sent sisgl.dll's state block before their
             * fill: the scene's first clear, and in cap_calls.inc b_l0-b_l2, b_blend, b_alpha, b_fog, b_bpts, b_bpts2, b_apts, b_apts2,
             * b_depth (one for both fills), b_sc, b_cc (two), b_l3, b_l6, u_clr; none in b_mid,
             * b_mid2, b_midst (after a draw in the same submission). */
            CHECK(dump || render.clear_blocks == 18);
            /* the light-slot words of each mark's first block and its fill's end word, as sisgl.dll's */
            for (unsigned r = 0; r < sizeof clb_slots / sizeof clb_slots[0]; ++r) {
                int found = 0;
                for (int i = 0; i < lit.n; ++i) {
                    if (strcmp(lit.m[i].mark, clb_slots[r].mark)) continue;
                    found = 1;
                    if (lit.m[i].sh != clb_slots[r].digest[cls == 0x800] || lit.m[i].sn != clb_slots[r].regs[cls == 0x800] ||
                        lit.m[i].fill_end != clb_slots[r].fill_end[cls == 0x800]) {
                        fprintf(stderr, "class 0x%x zclb/%s: slots %08x (%u), fill end %08x; sisgl.dll %08x (%u), %08x\n", cls,
                                lit.m[i].mark, lit.m[i].sh, lit.m[i].sn, lit.m[i].fill_end, clb_slots[r].digest[cls == 0x800],
                                clb_slots[r].regs[cls == 0x800], clb_slots[r].fill_end[cls == 0x800]);
                        CHECK(dump);
                    }
                }
                CHECK(found);
            }
            printf("sis315 mesa class 0x%x zclb slots: %u marks carry sisgl.dll's light-slot words and fill end words\n",
                   cls, (unsigned)(sizeof clb_slots / sizeof clb_slots[0]));
            printf("sis315 mesa class 0x%x clear blocks: %lu glClear calls sent sisgl.dll's state block\n", cls,
                   render.clear_blocks);
        }
        for (int i = 0; i < lit.n; ++i) {
            const struct lit_expect *e = 0;
            if (dump) printf("LIT %s %s %08x %u\n", scenes[sc], lit.m[i].mark, lit.m[i].h, lit.m[i].packets);
            for (unsigned r = 0; r < sizeof lit_expect / sizeof lit_expect[0]; ++r)
                if (!strcmp(lit_expect[r].scene, scenes[sc]) && !strcmp(lit_expect[r].mark, lit.m[i].mark)) e = &lit_expect[r];
            if (!strcmp(lit.m[i].mark, "begin") || !strcmp(lit.m[i].mark, "clear")) continue;
            /* Round 10: per-vertex materials in a display list draw as in immediate mode (the
             * vbo_save_draw.c backport, PATCHES.md item 60): eight per-point draws, the same words. */
            if (!strcmp(scenes[sc], "zlitva") && !strcmp(lit.m[i].mark, "l_materials")) {
                list_materials = lit.m[i].h;
                list_packets = lit.m[i].packets;
            }
            if (!strcmp(scenes[sc], "zlitva") && !strcmp(lit.m[i].mark, "i_materials")) {
                immediate_materials = lit.m[i].h;
                immediate_packets = lit.m[i].packets;
            }
            CHECK(e || dump);
            if (!e) continue;
            if (e->flags & LIT_DEVIATES) { ++deviations; continue; }
            if (lit.m[i].h != e->digest[cls == 0x800]) {
                fprintf(stderr, "class 0x%x %s/%s: digest %08x, sisgl.dll %08x\n", cls, scenes[sc], lit.m[i].mark,
                        lit.m[i].h, e->digest[cls == 0x800]);
                if (!dump) exit(1);
                continue;
            }
            ++compared;
        }
        destroy();
    }
    if (only) {
        printf("sis315 mesa class 0x%x %s: %u marks match, %u recorded deviations\n", cls, only, compared, deviations);
        return;
    }
    if (!dump) CHECK(compared + deviations == sizeof lit_expect / sizeof lit_expect[0]);
    CHECK(list_materials == immediate_materials && list_packets == 8 && immediate_packets == 8);
    printf("sis315 mesa class 0x%x display-list materials: the list's %u per-point draws equal immediate mode's\n",
           cls, list_packets);
    printf("sis315 mesa class 0x%x lighting: %u marks match sisgl.dll's lighting words and lit vertices, %u recorded "
           "deviations\n", cls, compared, deviations);
}

/* Round 11 (spec 4, "Packet boundaries"; vendor scene zpkb, test_sis315_vendor.py
 * test_packet_boundaries): a glBitmap between two lit triangles splits the packet without ending the
 * colour-material batch. The vendor's bitmap quad is in window coordinates of its 256x256 window,
 * so the structure is compared here, not the digest: three packets (triangle, bitmap, triangle),
 * the bitmap on the chip, and the last packet's material words still the colour of the first
 * glBegin (c0, 0x417F0000), not the glColor after it. */
static void check_bitmap_packets(unsigned cls)
{
    static const float c0[4] = {0.0625f, 0.3125f, 0.5625f, 0.8125f}, c1[4] = {0.9375f, 0.6875f, 0.4375f, 0.1875f};
    static const GLubyte b8[32] = {0xff, 0x81, 0x81, 0x81, 0x81, 0x81, 0x81, 0xff};
    unsigned long bitmaps;
    create(cls, 1, SIS315_Z16);
    memset(&lit, 0, offsetof(__typeof__(lit), detail));
    lit.cls = cls;
    lit.on = 1;
    glEnable(GL_LIGHTING); lit_reset(0); lit_light(0, 0, 1); glEnable(GL_COLOR_MATERIAL);
    va_validate(0); glColor4fv(c0);
    glFinish();
    bitmaps = render.bitmaps_hw;
    mark("b_bitmap");
    va_plain_tri(0); glColor4fv(c1); glRasterPos2f(0.5f, 0.5f);
    glBitmap(8, 8, 0.0f, 0.0f, 0.0f, 0.0f, b8); glRasterPos2f(0.0f, 0.0f); va_plain_tri(0); glFinish();
    lit.on = 0;
    CHECK(!glGetError() && !render.error && !refused && !violations && render.bitmaps_hw == bitmaps + 1);
    CHECK(lit.n && lit.m[lit.n - 1].packets == 3 && lit.regs[(0x9a10 - 0x8000) / 4] == 0x417f0000u);
    destroy();
    printf("sis315 mesa class 0x%x packet boundaries: a glBitmap splits the packet, the batch keeps its colour\n", cls);
}

/* Round 12 (lead decision R11-1, spec 9.1): the vendor's extensions Mesa 6.5.3 lacks. GL_EXTENSIONS
 * (now answered by the stage's Driver.GetString, which Mesa 6.5.3 requires) lists every extension
 * sisgl.dll lists but GL_EXT_swap_control; every entry point resolves; GL_KTX_buffer_region saves
 * and restores colour and depth rectangles; glAddSwapHintRectWIN is accepted. GL_SGIS_multitexture
 * is compared with the vendor through the zsgis digests (check_lighting). */
static void check_extensions(unsigned cls)
{
    static const char *const procs[] = {"glSelectTextureSGIS", "glSelectTextureCoordSetSGIS", "glMultiTexCoordPointerSGIS",
                                        "glMTexCoord2fSGIS", "glMultiTexCoord1dSGIS", "glMultiTexCoord4svSGIS",
                                        "glAddSwapHintRectWIN", "glBufferRegionEnabled", "glNewBufferRegion",
                                        "glDeleteBufferRegion", "glReadBufferRegion", "glDrawBufferRegion"};
    static uint8_t before[W * H * 4], after[W * H * 4];
    const char *ext;
    GLuint (GLAPIENTRY *enabled)(void), (GLAPIENTRY *create_region)(GLenum);
    void (GLAPIENTRY *read_region)(GLuint, GLint, GLint, GLsizei, GLsizei);
    void (GLAPIENTRY *draw_region)(GLuint, GLint, GLint, GLsizei, GLsizei, GLint, GLint);
    void (GLAPIENTRY *delete_region)(GLenum);
    void (GLAPIENTRY *hint)(GLint, GLint, GLsizei, GLsizei);
    GLuint colour, depth;
    GLfloat z = 0;
    unsigned listed = 0;
    create(cls, 1, SIS315_Z16);
    ext = (const char *)glGetString(GL_EXTENSIONS);
    CHECK(ext != NULL);
    for (unsigned i = 0; i < sizeof sgis_vendor_extensions / sizeof sgis_vendor_extensions[0]; ++i) {
        const char *name = sgis_vendor_extensions[i], *p = ext;
        size_t n = strlen(name);
        int found = 0;
        if (!strncmp(name, "WGL_", 4) || !strcmp(name, "GL_EXT_swap_control")) continue;
        while ((p = strstr(p, name)) != NULL) {
            if ((p == ext || p[-1] == ' ') && (p[n] == ' ' || !p[n])) { found = 1; break; }
            p += n;
        }
        if (!found) fprintf(stderr, "class 0x%x: %s not in GL_EXTENSIONS\n", cls, name);
        CHECK(found);
        ++listed;
    }
    for (unsigned i = 0; i < sizeof procs / sizeof procs[0]; ++i) CHECK(sis315_render_proc(procs[i]) != NULL);
    CHECK(!sis315_render_proc("glSelectTextureTransformSGIS") && !sis315_render_proc("glNewObjectBufferATI"));
    enabled = (GLuint (GLAPIENTRY *)(void))sis315_render_proc("glBufferRegionEnabled");
    create_region = (GLuint (GLAPIENTRY *)(GLenum))sis315_render_proc("glNewBufferRegion");
    read_region = (void (GLAPIENTRY *)(GLuint, GLint, GLint, GLsizei, GLsizei))sis315_render_proc("glReadBufferRegion");
    draw_region = (void (GLAPIENTRY *)(GLuint, GLint, GLint, GLsizei, GLsizei, GLint, GLint))sis315_render_proc("glDrawBufferRegion");
    delete_region = (void (GLAPIENTRY *)(GLenum))sis315_render_proc("glDeleteBufferRegion");
    hint = (void (GLAPIENTRY *)(GLint, GLint, GLsizei, GLsizei))sis315_render_proc("glAddSwapHintRectWIN");
    CHECK(enabled() == 1 && create_region(4) == 0 && !glGetError());
    /* colour (back buffer) and depth: draw, save, clear, restore, compare */
    glClearColor(0.25f, 0.5f, 0.75f, 1.0f); glClearDepth(0.25);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glColor4f(1, 0, 0, 1);
    glBegin(GL_TRIANGLES); glVertex2f(-0.75f, -0.75f); glVertex2f(0.75f, -0.75f); glVertex2f(0, 0.75f); glEnd();
    glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, before);
    colour = create_region(1);
    depth = create_region(2);
    CHECK(colour && depth && colour != depth);
    read_region(colour, 0, 0, W, H);
    read_region(depth, 0, 0, W, H);
    glClearColor(0, 0, 0, 1); glClearDepth(1.0);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    draw_region(colour, 0, 0, W, H, 0, 0);
    draw_region(depth, 0, 0, W, H, 0, 0);
    read_region(77, 0, 0, 4, 4);   /* an unknown handle: nothing */
    hint(0, 0, -1, 4);
    glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, after);
    glReadPixels(1, 1, 1, 1, GL_DEPTH_COMPONENT, GL_FLOAT, &z);
    CHECK(!glGetError() && !render.error && !refused && !violations);
    CHECK(!memcmp(before, after, sizeof before));
    CHECK(z > 0.24f && z < 0.26f);
    /* a part of the region to another place */
    glClear(GL_COLOR_BUFFER_BIT);
    draw_region(colour, W / 2, H / 2, W / 4, H / 4, 0, 0);
    glReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, after);
    CHECK(!memcmp(after, &before[4 * (W / 2 + (H / 2) * W)], 4));
    delete_region(colour);
    delete_region(depth);
    draw_region(colour, 0, 0, 4, 4, 0, 0);   /* deleted: nothing */
    CHECK(!glGetError());
    destroy();
    printf("sis315 mesa class 0x%x vendor extensions: %u of sisgl.dll's GL extensions listed, KTX regions restored\n",
           cls, listed);
}

/* Round 10: lit triangles with glMaterial between glBegin and glEnd (Mesa lights them, the chip
 * draws Mesa's colours) look the same compiled into a display list as in immediate mode. Mesa
 * 6.5.3's vbo_bind_vertex_list bound a list's materials to the wrong arrays, so every vertex took
 * the current material; the backport (PATCHES.md item 60) binds them as upstream does. */
static void list_material_draw(void)
{
    static const float diffuse[3][4] = {{1, 0, 0, 1}, {0, 1, 0, 1}, {0, 0, 1, 1}};
    static const float pos[3][2] = {{-0.75f, -0.75f}, {0.75f, -0.75f}, {0, 0.75f}};
    glBegin(GL_TRIANGLES);
    for (int i = 0; i < 3; ++i) {
        glMaterialfv(GL_FRONT_AND_BACK, GL_DIFFUSE, diffuse[i]);
        glNormal3f(0, 0, 1);
        glVertex2f(pos[i][0], pos[i][1]);
    }
    glEnd();
}
static void check_list_materials(unsigned cls)
{
    static uint8_t pixels[2][W * H * 4];
    static const float white[4] = {1, 1, 1, 1}, black[4] = {0, 0, 0, 1}, dir[4] = {0, 0, 1, 0};
    unsigned long batches[2];
    for (int pass = 0; pass < 2; ++pass) {
        create(cls, 1, SIS315_Z16);
        glClearColor(0, 0, 0, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        glEnable(GL_LIGHTING);
        glEnable(GL_LIGHT0);
        glLightfv(GL_LIGHT0, GL_DIFFUSE, white);
        glLightfv(GL_LIGHT0, GL_POSITION, dir);
        glLightModelfv(GL_LIGHT_MODEL_AMBIENT, black);
        if (pass) {
            GLuint list = glGenLists(1);
            glNewList(list, GL_COMPILE);
            list_material_draw();
            glEndList();
            glMaterialfv(GL_FRONT_AND_BACK, GL_DIFFUSE, white);   /* the current material differs */
            glCallList(list);
            glDeleteLists(list, 1);
        } else {
            list_material_draw();
        }
        glFinish();
        CHECK(!glGetError() && !render.error && !refused && !violations);
        batches[pass] = render.hw_batches;
        glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, pixels[pass]);
        destroy();
    }
    CHECK(batches[0] > 0 && batches[1] > 0);
    CHECK(!memcmp(pixels[0], pixels[1], sizeof pixels[0]));
    /* the corners keep their own materials: red, green and blue dominate near each vertex */
    {
        const uint8_t *a = &pixels[0][4 * (W / 8 + 1 + (H / 8 + 1) * W)];
        const uint8_t *b = &pixels[0][4 * (W - W / 8 - 2 + (H / 8 + 1) * W)];
        CHECK(a[0] > a[1] && a[0] > a[2] && b[1] > b[0] && b[1] > b[2]);
    }
    printf("sis315 mesa class 0x%x display-list materials on lit triangles: identical to immediate mode\n", cls);
}

/* exact (round 7): the chip model must match Mesa's software path pixel for pixel (a gate). */
struct scene { const char *name; void (*draw)(void); int expect_hw; enum sis315_depth mode; int exact; };
static const struct scene scenes[] = {
    {"triangle", scene_triangle, 1, SIS315_Z16, 0}, {"depth/cull/perspective/flat", scene_depth, 1, SIS315_Z16, 0},
    {"texture/blend/alpha", scene_texture, 1, SIS315_Z16, 0}, {"lines/points/scissor/mask", scene_lines, 1, SIS315_Z16, 0},
    {"fog/near-plane clip", scene_fog_clip, 1, SIS315_Z16, 0}, {"stencil/Z24S8/3D clear", scene_stencil, 1, SIS315_Z24S8, 0},
    {"Z32 depth", scene_z32, 1, SIS315_Z32, 0}, {"24/8 layout switch", scene_layout_switch, 1, SIS315_Z24S8, 0}, {"mipmaps/2 units/env/formats", scene_textures, 1, SIS315_Z16, 0},
    {"line mode+LOD bias (swrast)", scene_fallback, 0, SIS315_Z16, 0},
    {"bitmaps (round 7)", scene_bitmap, 1, SIS315_Z16, 1},
    {"bitmaps/stencil/Z24S8 (round 7)", scene_bitmap_stencil, 1, SIS315_Z24S8, 1},
    {"vertex colours (round 8)", scene_vertex_colours, 1, SIS315_Z16, 0},
    {"lighting (round 9)", scene_lighting, 1, SIS315_Z16, 0},
};

static uint8_t image[2][W * H * 4];

static void run(unsigned cls, const struct scene *s)
{
    unsigned long hw_batches, sw_batches, same = 0, close = 0, differ = 0;
    for (int pass = 0; pass < 2; ++pass) {
        create(cls, pass == 0, s->mode);
        s->draw();
        CHECK(!glGetError());
        CHECK(!render.error && !refused && !violations);
        /* Round 4: every 24/8 scene uses stencil, so its surface switched layout exactly once. */
        if (s->mode == SIS315_Z24S8) CHECK(render.layout_switches == 1 && layout_calls == 1 && planes.stencil_layout);
        else CHECK(!render.layout_switches && !layout_calls);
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
    if (s->exact) CHECK(!close && !differ);
    printf("sis315 mesa class 0x%x %-30s hw batches %3lu, sw batches %3lu; vs swrast: identical %5lu, within 8/255 %5lu, "
           "different %5lu (%s)\n", cls, s->name, hw_batches, sw_batches, same, close, differ,
           s->exact ? "gate" : "diagnostic");
}

int main(void)
{
    static const unsigned classes[2] = {0x400, 0x800};
    if (getenv("SIS315_LIT_SCENE")) {   /* diagnostic */
        for (unsigned c = 0; c < 2; ++c) check_lighting(classes[c]);
        return 0;
    }
    for (unsigned c = 0; c < 2; ++c)
        for (unsigned i = 0; i < sizeof scenes / sizeof scenes[0]; ++i) run(classes[c], &scenes[i]);
    for (unsigned c = 0; c < 2; ++c) check_zs_orders(classes[c]);
    for (unsigned c = 0; c < 2; ++c) check_lighting(classes[c]);
    for (unsigned c = 0; c < 2; ++c) check_list_materials(classes[c]);
    for (unsigned c = 0; c < 2; ++c) check_bitmap_packets(classes[c]);
    for (unsigned c = 0; c < 2; ++c) check_extensions(classes[c]);
    printf("sis315 mesa: all checks PASS\n");
    return 0;
}
