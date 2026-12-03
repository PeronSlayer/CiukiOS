/* CiukiOS host probe: GL 1.1 programs through the Mesa 6.5.3 i740 renderer
 * (sdk/mesa-historical/i740). Every stream goes through the kernel verifier
 * (src/kernel/drivers/video/i740/i740_3d_verify.c) and the chip model
 * (tests/host/i740_3d_model.h); texture uploads land in the model's AGP range.
 *   i740_mesa_probe                 run the scenes and check pixels
 *   i740_mesa_probe dump <scene> <out.raw>   write the model's front buffer */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "glheader.h"
#include "context.h"
#include "framebuffer.h"
#include "extensions.h"
#include "renderbuffer.h"
#include "GL/gl.h"
#include "i740_context.h"
#include "i740_hw.h" /* fx-i740 round 6: texture format words */
#include "swrast/swrast.h"
#include "swrast_setup/swrast_setup.h"
#include "tnl/tnl.h"
#include "tnl/t_context.h"
#include "tnl/t_pipeline.h"
#include "vbo/vbo.h"
#include "drivers/common/driverfuncs.h"
#include "i740_3d_model.h"
#ifdef I740_PROBE_LOADER
#include "device.h"
#include "ciuki_mesa.h"
#include "i740_wire.h"
#endif

enum { W = 320, H = 200, PITCH = 640, LOCAL = 2u << 20, TEXBUS = 0x10000000u, TEXBYTES = 1u << 20 };
static struct i740_3d_binding bind;
static struct i740_3d_state vstate;
static struct i740_model model;
static uint8_t *local, *texmem;
static unsigned refused, streams;
static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

/* fx-i740 round 6: what the streams carried last (texture record format,
 * palette bulk-load entries, registers 08 and 13) */
static unsigned seen_format, seen_palette, seen_palettes, seen_r08, seen_r13 = 0x78;
static void inspect(const uint32_t *w, unsigned n)
{
    for (unsigned at = 0, len; at < n; at += len) {
        len = i740_3d_insn_dwords(w + at, n - at);
        if (!len) return;
        if (w[at] >> 29 == 2 && ((w[at] >> 16) & 0x1fffu) == 1) { seen_palette = len - 2; seen_palettes++; }
        if (w[at] >> 29 == 1 && ((w[at] >> 16) & 0xffu) == 0x80) seen_format = w[at + 2] >> 16;
        if (w[at] >> 29 == 1 && ((w[at] >> 16) & 0xffu) == 0x08) seen_r08 = w[at] & 0xffffu;
        if (w[at] >> 29 == 1 && ((w[at] >> 16) & 0xffu) == 0x13) seen_r13 = w[at] & 0xffffu;
    }
}
static int submit(void *ctx, const uint32_t *w, unsigned n)
{
    (void)ctx;
    inspect(w, n);
    if (getenv("I740_PROBE_TRACE")) {
        fprintf(stderr, "stream %u dwords:", n);
        for (unsigned i = 0; i < n && i < 64; ++i) fprintf(stderr, " %08x", w[i]);
        fprintf(stderr, "\n");
    }
    if (i740_3d_verify(&bind, &vstate, w, n)) {
        refused++;
        fprintf(stderr, "verifier refused a %u-dword stream (first %08x)\n", n, w[0]);
        return -22;
    }
    streams++;
    if (model_run(&model, w, n)) return -5;
    return 0;
}
/* fx-i740 round 5: the kernel range's commitment, modelled at 64 KiB: a
 * piece is committed at its first write; with memory_full a write reaching an
 * uncommitted piece fails -12 (agpgart out of memory) after the bytes before
 * it, as gl3d_agp_transfer writes piece by piece. */
enum { PIECE = 65536u };
static uint8_t committed[TEXBYTES / PIECE];
static int memory_full;
static unsigned enomem_uploads;
static int upload(void *ctx, uint32_t off, const void *bytes, unsigned n)
{
    (void)ctx;
    if (off > TEXBYTES || n > TEXBYTES - off) return -14;
    for (uint32_t at = off; at < off + n;) {
        uint32_t piece = at / PIECE, end = (piece + 1u) * PIECE < off + n ? (piece + 1u) * PIECE : off + n;
        if (!committed[piece] && memory_full) { enomem_uploads++; return -12; }
        committed[piece] = 1;
        memcpy(texmem + at, (const uint8_t *)bytes + (at - off), end - at);
        at = end;
    }
    return 0;
}
static int idle(void *ctx) { (void)ctx; return 0; }

static uint16_t px(uint32_t base, int x, int y) { uint16_t v; memcpy(&v, local + base + (uint32_t)y * PITCH + (uint32_t)x * 2, 2); return v; }
/* GL window coordinates (origin bottom-left) to the device row */
static uint16_t glpx(uint32_t base, int x, int y) { return px(base, x, H - 1 - y); }

static GLcontext *ctx;
static GLframebuffer *fb;
static GLvisual *vis;

static void setup(void)
{
    struct i740_target target;
    struct i740_transport transport = { 0, submit, upload, idle };
    local = calloc(1, LOCAL);
    texmem = calloc(1, TEXBYTES);
    bind = (struct i740_3d_binding){ .owner = 1, .generation = 1, .width = W, .height = H, .pitch = PITCH,
        .front = 0, .back = 0x20000, .depth = 0x40000, .local_bytes = LOCAL, .texture_bus = TEXBUS,
        .texture_bytes = TEXBYTES };
    target = (struct i740_target){ W, H, PITCH, bind.front, bind.back, bind.depth, TEXBUS, TEXBYTES, NULL };
    model_init(&model, &bind, local, texmem);
    vis = _mesa_create_visual(GL_TRUE, GL_TRUE, GL_FALSE, 5, 6, 5, 0, 0, 16, 0, 0, 0, 0, 0, 1);
    ctx = i740_create_context(vis, NULL, &target, &transport);
    if (!ctx) { fprintf(stderr, "i740_create_context failed\n"); exit(2); }
    fb = _mesa_create_framebuffer(vis);
    /* software renderbuffers for the fallback path only (8-bit channels: the
     * Mesa 6.5.3 soft helper refuses unequal 5-6-5 depths) */
    _mesa_add_color_renderbuffers(NULL, fb, 8, 0, GL_TRUE, GL_TRUE, GL_FALSE, GL_FALSE);
    _mesa_add_depth_renderbuffer(NULL, fb, 16);
    _mesa_resize_framebuffer(ctx, fb, W, H);
    _mesa_make_current(ctx, fb, fb);
}

#ifdef I740_PROBE_LOADER
static struct cm_context *loader_gl;   /* the loader phase's context (cm_swap) */
#endif
static void swap_now(void)
{
#ifdef I740_PROBE_LOADER
    if (loader_gl) { CHECK(cm_swap(loader_gl) == 0); return; }
#endif
    i740_swap_buffers(ctx);
}

static void ortho(void)
{
    glViewport(0, 0, W, H);
    glMatrixMode(GL_PROJECTION); glLoadIdentity(); glOrtho(0, W, 0, H, -1, 1);
    glMatrixMode(GL_MODELVIEW); glLoadIdentity();
}

static void scene_triangle(void)
{
    ortho();
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    glShadeModel(GL_SMOOTH);
    glBegin(GL_TRIANGLES);
    glColor3f(1, 0, 0); glVertex2f(20, 20);
    glColor3f(0, 1, 0); glVertex2f(180, 20);
    glColor3f(0, 0, 1); glVertex2f(20, 180);
    glEnd();
    glFinish();
}

static int software_pass;
static void scene_features(void)
{
    GLuint tex;
    GLubyte img[8 * 8 * 4], pat[128];
    ortho();
    glClearColor(0, 0, 0.5f, 1);
    glClearDepth(1.0);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    /* depth: under this glOrtho z_eye +0.5 is nearer than -0.5, so the red
     * triangle drawn second wins where they overlap */
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glBegin(GL_TRIANGLES);
    glColor3f(0, 1, 0); glVertex3f(40, 120, -0.5f); glVertex3f(100, 120, -0.5f); glVertex3f(40, 180, -0.5f);
    glColor3f(1, 0, 0); glVertex3f(20, 100, 0.5f); glVertex3f(140, 100, 0.5f); glVertex3f(20, 150, 0.5f);
    glEnd();
    glDisable(GL_DEPTH_TEST);
    /* blend: white at alpha 0.5 over the clear colour */
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glBegin(GL_QUADS);
    glColor4f(1, 1, 1, 0.5f); glVertex2f(160, 120); glVertex2f(220, 120); glVertex2f(220, 180); glVertex2f(160, 180);
    glEnd();
    glDisable(GL_BLEND);
    /* texture: an 8x8 red/green checker, GL_REPLACE */
    for (int y = 0; y < 8; ++y)
        for (int x = 0; x < 8; ++x) {
            GLubyte *p = img + 4 * (y * 8 + x);
            int odd = (x ^ y) & 1;
            p[0] = odd ? 255 : 0; p[1] = odd ? 0 : 255; p[2] = 0; p[3] = 255;
        }
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 8, 8, 0, GL_RGBA, GL_UNSIGNED_BYTE, img);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    glEnable(GL_TEXTURE_2D);
    glBegin(GL_QUADS);
    glTexCoord2f(0, 0); glVertex2f(240, 120);
    glTexCoord2f(1, 0); glVertex2f(304, 120);
    glTexCoord2f(1, 1); glVertex2f(304, 184);
    glTexCoord2f(0, 1); glVertex2f(240, 184);
    glEnd();
    glDisable(GL_TEXTURE_2D);
    /* fog: linear fog to yellow, the triangle sits at the far plane */
    {
        GLfloat yellow[4] = { 1, 1, 0, 1 };
        glEnable(GL_FOG);
        glFogi(GL_FOG_MODE, GL_LINEAR);
        glFogf(GL_FOG_START, 0.0f);
        glFogf(GL_FOG_END, 1.0f);
        glFogfv(GL_FOG_COLOR, yellow);
        glBegin(GL_TRIANGLES);
        glColor3f(0, 0, 1); glVertex3f(20, 10, -1.0f); glVertex3f(100, 10, -1.0f); glVertex3f(20, 80, -1.0f);
        glEnd();
        glDisable(GL_FOG);
    }
    /* stipple */
    /* Mesa 6.5.3 image.c:790 shifts the first byte of each row by 24 in int:
     * bytes >= 0x80 there are upstream undefined behaviour under UBSan, so the
     * pattern keeps them below 0x80 (0x55 / 0x2a alternate per pixel either way). */
    for (int i = 0; i < 128; ++i) pat[i] = (i & 4) ? 0x2a : 0x55;
    glPolygonStipple(pat);
    glEnable(GL_POLYGON_STIPPLE);
    glBegin(GL_TRIANGLES);
    glColor3f(1, 1, 1); glVertex2f(130, 10); glVertex2f(210, 10); glVertex2f(130, 80);
    glEnd();
    glDisable(GL_POLYGON_STIPPLE);
    /* cull: the clockwise (back-facing) triangle is dropped */
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glBegin(GL_TRIANGLES);
    glColor3f(1, 0, 1); glVertex2f(230, 10); glVertex2f(230, 60); glVertex2f(300, 10);
    glEnd();
    glDisable(GL_CULL_FACE);
    /* lines and points */
    glBegin(GL_LINES);
    glColor3f(1, 1, 0); glVertex2f(230.5f, 90.5f); glVertex2f(310.5f, 90.5f);
    glEnd();
    glBegin(GL_POINTS);
    glColor3f(0, 1, 1); glVertex2f(5.5f, 5.5f);
    glEnd();
    if (!software_pass) swap_now();
    glFinish();
    glDeleteTextures(1, &tex);
}

/* ---- fx-i740 round 5: texture memory as Intel's raster layer manages it ----
 * (i740_context.c make_resident; gfxgldev 0x1000A300/0x1000A8C0): first fit
 * in page-rounded blocks, eviction by GL priority then creation order (not by
 * use), a victim still read by the unsubmitted stream flushed first, -ENOMEM
 * from the kernel retried inside written pages, software when nothing helps. */
static GLuint solid_texture(unsigned size, GLubyte r, GLubyte g, GLubyte b)
{
    GLuint t;
    GLubyte *img = malloc(size * size * 3);
    for (unsigned i = 0; i < size * size; ++i) { img[3 * i] = r; img[3 * i + 1] = g; img[3 * i + 2] = b; }
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, (GLsizei)size, (GLsizei)size, 0, GL_RGB, GL_UNSIGNED_BYTE, img);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    free(img);
    return t;
}
static void textured_quad(GLuint t, float x, float y)
{
    glBindTexture(GL_TEXTURE_2D, t);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    glEnable(GL_TEXTURE_2D);
    glBegin(GL_QUADS);
    glTexCoord2f(0, 0); glVertex2f(x, y); glTexCoord2f(1, 0); glVertex2f(x + 8, y);
    glTexCoord2f(1, 1); glVertex2f(x + 8, y + 8); glTexCoord2f(0, 1); glVertex2f(x, y + 8);
    glEnd();
    glDisable(GL_TEXTURE_2D);
}
static GLboolean resident(GLuint t) { GLboolean r = GL_FALSE; return glAreTexturesResident(1, &t, &r); }
/* RGB565 of colour index i (0..15): distinct, exact in 5-6-5 */
static void colour_of(unsigned i, GLubyte rgb[3]) { rgb[0] = (i & 1) ? 248 : 0; rgb[1] = (i & 2) ? 252 : (i & 8) ? 128 : 0; rgb[2] = (i & 4) ? 248 : 0; }
static uint16_t c565(unsigned i) { GLubyte c[3]; colour_of(i, c); return (uint16_t)((c[0] >> 3) << 11 | (c[1] >> 2) << 5 | (c[2] >> 3)); }
static void scene_texture_memory(void)
{
    struct i740_stats s0, s;
    GLuint tex[9];
    GLubyte c[3];
    ortho();
    glClearColor(0, 0, 0, 1); glClear(GL_COLOR_BUFFER_BIT);
    i740_get_stats(ctx, &s0);
    /* 256x256 RGB565 = 128 KiB: eight fill the 1 MiB range; the ninth evicts the
     * oldest (tex[0]), whose quad is still in the unsubmitted stream: that stream
     * goes before tex[8] overwrites tex[0]'s block */
    for (unsigned i = 0; i < 9; ++i) { colour_of(i + 1, c); tex[i] = solid_texture(256, c[0], c[1], c[2]); }
    for (unsigned i = 0; i < 9; ++i) textured_quad(tex[i], 10.0f + 20.0f * (float)i, 10);
    glFinish();
    i740_get_stats(ctx, &s);
    CHECK(s.evictions == s0.evictions + 1 && s.refusals == s0.refusals && s.fallbacks == s0.fallbacks);
    CHECK(s.resident == 8 && s.resident_bytes == 8u * 131072u);
    for (unsigned i = 0; i < 9; ++i) CHECK(glpx(bind.back, 14 + 20 * (int)i, 14) == c565(i + 1));
    CHECK(!resident(tex[0]) && resident(tex[1]) && resident(tex[8]));
    /* not by use: tex[0] comes back and evicts tex[1], the oldest record */
    textured_quad(tex[0], 10, 30);
    glFinish();
    CHECK(!resident(tex[1]) && resident(tex[0]) && resident(tex[2]));
    CHECK(glpx(bind.back, 14, 34) == c565(1));
    /* glPrioritizeTextures: a lower priority goes first (tex[5] before tex[0]) */
    { GLclampf low = 0.5f; glPrioritizeTextures(1, &tex[5], &low); }
    textured_quad(tex[1], 30, 30);
    glFinish();
    CHECK(!resident(tex[5]) && resident(tex[0]) && resident(tex[1]));
    /* reprioritised at the same value: tex[0] becomes the newest of priority 1,
     * so tex[2] is the next victim (Intel's reposition, 0x1000AA60) */
    { GLclampf same = 1.0f; glPrioritizeTextures(1, &tex[0], &same); }
    glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_PRIORITY, 1.0f);   /* tex[1] is bound: newest too */
    textured_quad(tex[5], 50, 30);
    glFinish();
    CHECK(!resident(tex[2]) && resident(tex[0]) && resident(tex[1]) && resident(tex[5]));
    CHECK(glpx(bind.back, 54, 34) == c565(6) && glpx(bind.back, 34, 34) == c565(2));
    i740_get_stats(ctx, &s);
    CHECK(s.evictions == s0.evictions + 4 && s.refusals == s0.refusals && model.violations == 0 && refused == 0);
    glDeleteTextures(9, tex);
    i740_get_stats(ctx, &s);
    CHECK(s.resident == 0);
    printf("i740 texture memory: first fit, eviction by priority then creation order, pending stream flushed, %u evictions\n",
           s.evictions - s0.evictions);
}
/* fx-i740 round 5: separate specular (OpenGL 1.2 colour sum) on the chip through
 * register 08: black diffuse, white specular with shininess 0, a red texture under
 * GL_REPLACE: the colour sum makes it white; without it the quad stays red. */
static void scene_specular(void)
{
    struct i740_stats s0, s;
    GLfloat black[4] = {0, 0, 0, 1}, white[4] = {1, 1, 1, 1}, dir[4] = {0, 0, 1, 0};
    GLuint t = solid_texture(8, 248, 0, 0);
    ortho();
    glClearColor(0, 0, 0, 1); glClear(GL_COLOR_BUFFER_BIT);
    i740_get_stats(ctx, &s0);
    glEnable(GL_LIGHTING); glEnable(GL_LIGHT0);
    glLightfv(GL_LIGHT0, GL_POSITION, dir);
    glLightfv(GL_LIGHT0, GL_AMBIENT, black); glLightfv(GL_LIGHT0, GL_DIFFUSE, black); glLightfv(GL_LIGHT0, GL_SPECULAR, white);
    glLightModelfv(GL_LIGHT_MODEL_AMBIENT, black);
    glMaterialfv(GL_FRONT_AND_BACK, GL_AMBIENT, black); glMaterialfv(GL_FRONT_AND_BACK, GL_DIFFUSE, black);
    glMaterialfv(GL_FRONT_AND_BACK, GL_SPECULAR, white); glMaterialf(GL_FRONT_AND_BACK, GL_SHININESS, 0);
    glNormal3f(0, 0, 1);
    glLightModeli(GL_LIGHT_MODEL_COLOR_CONTROL, GL_SEPARATE_SPECULAR_COLOR);
    textured_quad(t, 20, 20);
    glLightModeli(GL_LIGHT_MODEL_COLOR_CONTROL, GL_SINGLE_COLOR);
    textured_quad(t, 40, 20);
    glDisable(GL_LIGHTING);
    glFinish();
    i740_get_stats(ctx, &s);
    CHECK(s.fallbacks == s0.fallbacks && model.violations == 0 && refused == 0);
    CHECK(glpx(bind.back, 24, 24) == 0xffff && glpx(bind.back, 44, 24) == 0xf800);
    printf("i740 colour sum: separate specular added on the chip (register 08), no software fallback\n");
    glDeleteTextures(1, &t);
}
/* ---- fx-i740 round 6: the extensions the renderer exports ----
 * GL_EXT_paletted_texture as Intel's ICD sends it (RGB palette: 5-6-5 entries,
 * format 028B; RGBA: 4-4-4-4, 0293; COLOR_INDEX4 as 8-bit indices; the palette
 * before every texture record, a changed palette sent again), GL_EXT_secondary_color
 * (glColorSumEXT on register 08), GL_EXT_fog_coord (the fog factor from
 * glFogCoordf), GL_EXT_texture_lod_bias (register 13): all on the chip. */
static GLuint index_texture(GLenum internal, unsigned size, unsigned entries)
{
    GLuint t;
    GLubyte idx[16 * 16];
    for (unsigned i = 0; i < size * size; ++i) idx[i] = (GLubyte)((i / size / (size / 2)) * 2 + (i % size) / (size / 2)) % entries;
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    glTexImage2D(GL_TEXTURE_2D, 0, (GLint)internal, (GLsizei)size, (GLsizei)size, 0, GL_COLOR_INDEX, GL_UNSIGNED_BYTE, idx);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    return t;
}
/* level l of a 16x16 RGB565 texture: level_rgb[l] */
static const GLubyte level_rgb[5][3] = {{248, 0, 0}, {0, 252, 0}, {0, 0, 248}, {248, 252, 248}, {248, 252, 0}};
static GLuint mip_texture(void)
{
    GLuint t;
    GLubyte img[16 * 16 * 3];
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    for (unsigned l = 0, n = 16; l < 5; ++l, n /= 2) {
        for (unsigned i = 0; i < n * n; ++i) memcpy(img + 3 * i, level_rgb[l], 3);
        glTexImage2D(GL_TEXTURE_2D, (GLint)l, GL_RGB, (GLsizei)n, (GLsizei)n, 0, GL_RGB, GL_UNSIGNED_BYTE, img);
    }
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST_MIPMAP_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    return t;
}
static void square(float x, float y, float size)
{
    glBegin(GL_QUADS);
    glTexCoord2f(0, 0); glVertex2f(x, y); glTexCoord2f(1, 0); glVertex2f(x + size, y);
    glTexCoord2f(1, 1); glVertex2f(x + size, y + size); glTexCoord2f(0, 1); glVertex2f(x, y + size);
    glEnd();
}
static uint16_t rgb565(const GLubyte *c) { return (uint16_t)((c[0] >> 3) << 11 | (c[1] >> 2) << 5 | (c[2] >> 3)); }
/* checks of the i740 context only (the software comparison runs the same calls) */
#define HW_CHECK(c) do { if (!software_pass) CHECK(c); } while (0)
static void scene_extensions(void)
{
    struct i740_stats s0, s;
    const char *ext = (const char *)glGetString(GL_EXTENSIONS);
    GLubyte pal[256 * 4];
    GLfloat range = 0;
    ortho();
    glClearColor(0, 0, 0, 1); glClear(GL_COLOR_BUFFER_BIT);
    HW_CHECK(ext && strstr(ext, "GL_EXT_paletted_texture") && strstr(ext, "GL_EXT_secondary_color") &&
          strstr(ext, "GL_EXT_fog_coord") && strstr(ext, "GL_EXT_texture_lod_bias") && strstr(ext, "GL_EXT_cull_vertex") &&
          strstr(ext, "GL_ARB_vertex_buffer_object") && !strstr(ext, "GL_EXT_pixel_buffer_object") &&
          !strstr(ext, "GL_ARB_pixel_buffer_object") && !strstr(ext, "GL_EXT_shared_texture_palette"));
    glGetFloatv(GL_MAX_TEXTURE_LOD_BIAS_EXT, &range);
    HW_CHECK(range == 4.0f);
    i740_get_stats(ctx, &s0);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    glEnable(GL_TEXTURE_2D);
    /* RGB palette, COLOR_INDEX8: entries 0..3 = red, green, blue, white (exact in 5-6-5) */
    static const GLubyte four[4][4] = {{248, 0, 0, 255}, {0, 252, 0, 255}, {0, 0, 248, 255}, {248, 252, 248, 255}};
    GLuint t8 = index_texture(GL_COLOR_INDEX8_EXT, 16, 4);
    glColorTableEXT(GL_TEXTURE_2D, GL_RGB, 4, GL_RGBA, GL_UNSIGNED_BYTE, four);
    unsigned before = seen_palettes;
    square(10, 10, 16);
    glFinish();
    HW_CHECK(seen_format == I740_TF_CI8_565 && seen_palette == 4 && seen_palettes == before + 1);
    HW_CHECK(glpx(bind.back, 12, 12) == 0xf800 && glpx(bind.back, 22, 12) == 0x07e0 &&
          glpx(bind.back, 12, 22) == 0x001f && glpx(bind.back, 22, 22) == 0xffff);
    /* a new palette for the same texture: sent again, no texel upload */
    i740_get_stats(ctx, &s);
    unsigned uploads = s.uploads;
    static const GLubyte four2[4][4] = {{0, 0, 248, 255}, {248, 0, 0, 255}, {0, 252, 0, 255}, {0, 0, 0, 255}};
    glColorTableEXT(GL_TEXTURE_2D, GL_RGB, 4, GL_RGBA, GL_UNSIGNED_BYTE, four2);
    square(30, 10, 16);
    glFinish();
    i740_get_stats(ctx, &s);
    HW_CHECK(s.uploads == uploads && seen_palettes == before + 2);
    HW_CHECK(glpx(bind.back, 32, 12) == 0x001f && glpx(bind.back, 42, 12) == 0xf800 && glpx(bind.back, 42, 22) == 0);
    /* RGBA palette: 4-4-4-4 entries, format 0293, 256 entries */
    for (unsigned i = 0; i < 256; ++i) { pal[4 * i] = (GLubyte)(i * 16); pal[4 * i + 1] = (GLubyte)(255 - i * 8); pal[4 * i + 2] = (GLubyte)(i * 4); pal[4 * i + 3] = 255; }
    glColorTableEXT(GL_TEXTURE_2D, GL_RGBA, 256, GL_RGBA, GL_UNSIGNED_BYTE, pal);
    square(50, 10, 16);
    glFinish();
    HW_CHECK(seen_format == I740_TF_CI8_4444 && seen_palette == 256);
    /* palette entry 1 = (16, 247, 4, 255) in 4-4-4-4 (0xF1F0), shown in 5-6-5 by the model */
    {
        uint32_t got = m_565(glpx(bind.back, 62, 12)), want = m_4444(0xf1f0);
        int close = 1;
        for (int sh = 0; sh < 24; sh += 8) close &= abs((int)((got >> sh) & 255) - (int)((want >> sh) & 255)) <= 8;
        HW_CHECK(close);
    }
    /* COLOR_INDEX4 (16 entries): stored as 8-bit indices, as Intel's driver does */
    GLuint t4 = index_texture(GL_COLOR_INDEX4_EXT, 16, 4);
    glColorTableEXT(GL_TEXTURE_2D, GL_RGB, 16, GL_RGBA, GL_UNSIGNED_BYTE, pal);
    square(70, 10, 16);
    glFinish();
    HW_CHECK(seen_format == I740_TF_CI8_565 && seen_palette == 16);
    /* GL_LUMINANCE table: grey 5-6-5 entries */
    static const GLubyte grey[4] = {0, 64, 128, 248};
    glColorTableEXT(GL_TEXTURE_2D, GL_LUMINANCE, 4, GL_LUMINANCE, GL_UNSIGNED_BYTE, grey);
    square(90, 10, 16);
    glFinish();
    HW_CHECK(seen_format == I740_TF_CI8_565 && glpx(bind.back, 92, 12) == 0 &&
          glpx(bind.back, 102, 22) == rgb565((const GLubyte[]){248, 248, 248}));
    glDisable(GL_TEXTURE_2D);
    glDeleteTextures(1, &t8); glDeleteTextures(1, &t4);

    /* GL_EXT_secondary_color: red REPLACE texture + secondary blue = magenta */
    GLuint red = solid_texture(8, 248, 0, 0);
    glEnable(GL_COLOR_SUM_EXT);
    glBindTexture(GL_TEXTURE_2D, red); glEnable(GL_TEXTURE_2D);
    glSecondaryColor3fEXT(0, 0, 1);
    square(10, 40, 8);
    glFinish();
    HW_CHECK(seen_r08 == 1);                              /* the colour sum on register 08 */
    glDisable(GL_COLOR_SUM_EXT);
    square(30, 40, 8);
    glDisable(GL_TEXTURE_2D);
    glFinish();
    HW_CHECK(glpx(bind.back, 12, 42) == 0xf81f && glpx(bind.back, 32, 42) == 0xf800);
    glDeleteTextures(1, &red);

    /* GL_EXT_fog_coord: linear fog 0..1 from glFogCoordf: 1 -> fog colour, 0 -> none */
    GLfloat yellow[4] = {1, 1, 0, 1};
    glEnable(GL_FOG);
    glFogi(GL_FOG_MODE, GL_LINEAR); glFogf(GL_FOG_START, 0); glFogf(GL_FOG_END, 1); glFogfv(GL_FOG_COLOR, yellow);
    glFogi(GL_FOG_COORDINATE_SOURCE_EXT, GL_FOG_COORDINATE_EXT);
    glColor3f(0, 0, 1);
    glFogCoordfEXT(1.0f); square(50, 40, 8);
    glFogCoordfEXT(0.0f); square(70, 40, 8);
    glFogi(GL_FOG_COORDINATE_SOURCE_EXT, GL_FRAGMENT_DEPTH_EXT);
    glDisable(GL_FOG);
    glFinish();
    HW_CHECK(glpx(bind.back, 52, 42) == 0xffe0 && glpx(bind.back, 72, 42) == 0x001f);

    /* GL_EXT_cull_vertex (Mesa's tnl cull stage): the default eye position
     * (0, 0, 1, 0) culls vertices whose normal faces away (-z); off, both draw */
    glColor3f(0, 1, 0);
    glEnable(GL_CULL_VERTEX_EXT);
    glNormal3f(0, 0, -1); square(90, 40, 8);
    glNormal3f(0, 0, 1); square(110, 40, 8);
    glDisable(GL_CULL_VERTEX_EXT);
    glNormal3f(0, 0, -1); square(130, 40, 8);
    glNormal3f(0, 0, 1);
    glFinish();
    HW_CHECK(glpx(bind.back, 92, 42) == 0 && glpx(bind.back, 112, 42) == 0x07e0 && glpx(bind.back, 132, 42) == 0x07e0);

    /* GL_EXT_texture_lod_bias: a 16x16 mip chain drawn 8x8 (LOD 1, nearest mip):
     * no bias -> level 1 (0x78); +1 -> level 2 (register 13 0x08); object bias
     * (OpenGL 1.4 GL_TEXTURE_LOD_BIAS) adds; -1 -> level 0 (0x68); linear mip +1 -> 0x00 */
    GLuint mip = mip_texture();
    glEnable(GL_TEXTURE_2D);
    square(10, 60, 8); glFinish();
    HW_CHECK(seen_r13 == 0x78 && glpx(bind.back, 12, 62) == rgb565(level_rgb[1]));
    glTexEnvf(GL_TEXTURE_FILTER_CONTROL_EXT, GL_TEXTURE_LOD_BIAS_EXT, 1.0f);
    square(30, 60, 8); glFinish();
    HW_CHECK(seen_r13 == 0x08 && glpx(bind.back, 32, 62) == rgb565(level_rgb[2]));
    glTexEnvf(GL_TEXTURE_FILTER_CONTROL_EXT, GL_TEXTURE_LOD_BIAS_EXT, 0.0f);
    glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_LOD_BIAS, -1.0f);
    square(50, 60, 8); glFinish();
    HW_CHECK(seen_r13 == 0x68 && glpx(bind.back, 52, 62) == rgb565(level_rgb[0]));
    glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_LOD_BIAS, 0.0f);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexEnvf(GL_TEXTURE_FILTER_CONTROL_EXT, GL_TEXTURE_LOD_BIAS_EXT, 1.0f);
    square(70, 60, 8); glFinish();
    HW_CHECK(seen_r13 == 0x00);
    glTexEnvf(GL_TEXTURE_FILTER_CONTROL_EXT, GL_TEXTURE_LOD_BIAS_EXT, 0.0f);
    glDisable(GL_TEXTURE_2D);
    glDeleteTextures(1, &mip);

    i740_get_stats(ctx, &s);
    HW_CHECK(s.fallbacks == s0.fallbacks && model.violations == 0 && refused == 0);
    if (!software_pass)
        printf("i740 extensions: paletted textures (5-6-5/4-4-4-4 palettes, CI4 as CI8, palette resent), colour sum, "
           "fog coordinate, LOD bias (registers 08, 13), vertex cull on the chip, no software fallback\n");
}
static const struct tnl_pipeline_stage *sw_cull_pipeline[] = {
    &_tnl_vertex_transform_stage, &_tnl_vertex_cull_stage, &_tnl_normal_transform_stage, &_tnl_lighting_stage,
    &_tnl_fog_coordinate_stage, &_tnl_texgen_stage, &_tnl_texture_transform_stage, &_tnl_point_attenuation_stage,
    &_tnl_vertex_program_stage, &_tnl_render_stage, NULL,
};
static void scene_extensions_sw(void)
{
    /* the same programs on Mesa's software path (diagnostic): the same extensions */
    GET_CURRENT_CONTEXT(sw);
    _mesa_enable_extension(sw, "GL_EXT_paletted_texture");
    _mesa_enable_extension(sw, "GL_EXT_secondary_color");
    _mesa_enable_extension(sw, "GL_EXT_fog_coord");
    _mesa_enable_extension(sw, "GL_EXT_texture_lod_bias");
    _mesa_enable_extension(sw, "GL_EXT_cull_vertex");
    _tnl_destroy_pipeline(sw);                  /* the same stages as the i740's pipeline */
    _tnl_install_pipeline(sw, sw_cull_pipeline);
    sw->Const.MaxTextureLodBias = 4.0F;
    scene_extensions();
}

/* agpgart out of memory: a second context (its own range manager, nothing written yet) */
static void scene_texture_enomem(void)
{
    struct i740_transport transport = { 0, submit, upload, idle };
    struct i740_target target = { W, H, PITCH, bind.front, bind.back, bind.depth, TEXBUS, TEXBYTES, NULL };
    GLcontext *c2 = i740_create_context(vis, NULL, &target, &transport);
    struct i740_stats s0, s;
    GLuint t[3], d, big;
    GLubyte c[3];
    CHECK(c2 != NULL);
    if (!c2) return;
    memset(committed, 0, sizeof committed);
    _mesa_make_current(c2, fb, fb);
    ctx = c2;
    ortho();
    glClearColor(0, 0, 0, 1); glClear(GL_COLOR_BUFFER_BIT);
    for (unsigned i = 0; i < 3; ++i) { colour_of(i + 1, c); t[i] = solid_texture(256, c[0], c[1], c[2]); textured_quad(t[i], 10.0f + 20.0f * (float)i, 50); }
    glFinish();
    i740_get_stats(c2, &s0);
    CHECK(s0.resident == 3 && !s0.evictions && enomem_uploads == 0);
    /* the next block is new memory the kernel cannot commit: tex t[0], the oldest,
     * makes room inside written pages and d takes its place */
    memory_full = 1;
    colour_of(9, c); d = solid_texture(256, c[0], c[1], c[2]);
    textured_quad(d, 70, 50);
    glFinish();
    i740_get_stats(c2, &s);
    CHECK(enomem_uploads == 1 && s.evictions == 1 && s.refusals == 0 && s.fallbacks == s0.fallbacks);
    CHECK(!resident(t[0]) && resident(d) && resident(t[1]) && glpx(bind.back, 74, 54) == c565(9));
    /* 512x512 (512 KiB) is more than the 384 KiB written: everything is evicted,
     * the stream flushed and idled, then the texture stays non-resident and the
     * primitive is drawn in software (Intel's fallback bit 0x100) */
    colour_of(10, c); big = solid_texture(512, c[0], c[1], c[2]);
    textured_quad(big, 90, 50);
    glFinish();
    i740_get_stats(c2, &s);
    CHECK(enomem_uploads == 2 && s.evictions == 4 && s.refusals == 1 && s.fallbacks == s0.fallbacks + 1 && !resident(big));
    /* memory again: the same texture becomes resident and draws on the chip */
    memory_full = 0;
    glClear(GL_COLOR_BUFFER_BIT);
    textured_quad(big, 110, 50);
    glFinish();
    i740_get_stats(c2, &s);
    CHECK(resident(big) && s.refusals == 1 && glpx(bind.back, 114, 54) == c565(10) && model.violations == 0);
    printf("i740 texture memory: agpgart out of memory -> eviction into written pages (%u evictions), then software (%u refusal)\n",
           s.evictions, s.refusals);
    glDeleteTextures(3, t); glDeleteTextures(1, &d); glDeleteTextures(1, &big);
    _mesa_make_current(NULL, NULL, NULL);
    i740_destroy_context(c2);
}

/* line stipple has no register: software path, no stream refusal */
static void scene_fallback(void)
{
    struct i740_stats before, after;
    i740_get_stats(ctx, &before);
    ortho();
    glEnable(GL_LINE_STIPPLE);
    glLineStipple(1, 0xf0f0);
    glBegin(GL_LINES); glVertex2f(0, 0); glVertex2f(100, 100); glEnd();
    glDisable(GL_LINE_STIPPLE);
    glBegin(GL_TRIANGLES); glColor3f(1, 1, 1); glVertex2f(0, 0); glVertex2f(10, 0); glVertex2f(0, 10); glEnd();
    glFinish();
    i740_get_stats(ctx, &after);
    CHECK(after.fallbacks == before.fallbacks + 1);
    CHECK(after.streams > before.streams);  /* back on the hardware path */
}

/* The Mesa software path for the same scene (diagnostic, not a gate). */
static void sw_update(GLcontext *c, GLbitfield s)
{ _swrast_InvalidateState(c, s); _swsetup_InvalidateState(c, s); _vbo_InvalidateState(c, s); _tnl_InvalidateState(c, s); }
/* fx-i740 round 6: Driver.GetString is required by glGetString (getstring.c:70) */
static const GLubyte *sw_get_string(GLcontext *c, GLenum name) { (void)c; (void)name; return NULL; }
static void compare_with_software(void (*scene)(void), uint32_t hw_base, const char *name)
{
    struct dd_function_table f;
    GLvisual *v8 = _mesa_create_visual(GL_TRUE, GL_TRUE, GL_FALSE, 8, 8, 8, 0, 0, 16, 0, 0, 0, 0, 0, 1);
    _mesa_init_driver_functions(&f);
    f.UpdateState = sw_update;
    f.GetString = sw_get_string;
    GLcontext *sw = _mesa_create_context(v8, NULL, &f, NULL);
    GLframebuffer *sfb = _mesa_create_framebuffer(v8);
    _mesa_add_soft_renderbuffers(sfb, GL_TRUE, GL_TRUE, GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    _swrast_CreateContext(sw); _vbo_CreateContext(sw); _tnl_CreateContext(sw); _swsetup_CreateContext(sw);
    TNL_CONTEXT(sw)->Driver.RunPipeline = _tnl_run_pipeline;
    _swsetup_Wakeup(sw);
    _mesa_resize_framebuffer(sw, sfb, W, H);
    _mesa_make_current(sw, sfb, sfb);
    software_pass = 1;
    scene();
    software_pass = 0;
    GLubyte *rgb = malloc(W * H * 3);
    glReadBuffer(GL_BACK);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, W, H, GL_RGB, GL_UNSIGNED_BYTE, rgb);
    unsigned close = 0, total = 0;
    double diff = 0;
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            uint32_t hw = m_565(glpx(hw_base, x, y));
            const GLubyte *p = rgb + 3 * (y * W + x);
            int d = abs((int)((hw >> 16) & 255) - p[0]) + abs((int)((hw >> 8) & 255) - p[1]) + abs((int)(hw & 255) - p[2]);
            diff += d; total++;
            if (d <= 24) close++;
        }
    printf("i740 diagnostic vs Mesa software path (%s): %.2f%% of pixels within 24/765, mean |diff| %.2f\n",
           name, 100.0 * close / total, diff / total);
    free(rgb);
    _mesa_make_current(NULL, NULL, NULL);
    _swsetup_DestroyContext(sw); _tnl_DestroyContext(sw); _vbo_DestroyContext(sw); _swrast_DestroyContext(sw);
    _mesa_destroy_context(sw);
    _mesa_unreference_framebuffer(&sfb);
    _mesa_destroy_visual(v8);
    _mesa_make_current(ctx, fb, fb);
}


#ifdef I740_PROBE_LOADER
/* ---- fx-i740 round 3: the DRI bootstrap and the DRM wire -----------------
 * The same GL programs through the module's boundary (i740_module.c cm_*),
 * the DRI loader (i740_dri.c, cm_driver 19) and the shared copied device
 * (sdk/mesa/device.c), whose requests reach this fake kernel: DRM QUERY/OPEN
 * answer the layout the kernel frontend reports (i740_3d_drm.c fill_info),
 * CONTROL SUBMIT goes through the kernel verifier and the chip model, UPLOAD
 * into CIUKI_DRM_AGP_TEXTURE lands in the model's AGP range, and the span
 * planes travel as packed rows (CIUKI_DRM_READ/UPLOAD of FRONT/BACK/DEPTH). */
static unsigned wire_controls, wire_idles, wire_uploads, wire_reads, wire_writes, wire_presents, wire_opens, wire_closes;
static int wire(void *opaque, struct ciuki_w32_render3d_args *a, void *data)
{
    (void)opaque;
    switch (a->kind) {
    case CIUKI_DRM_QUERY: case CIUKI_DRM_OPEN: {
        struct ciuki_drm_info *i = data;
        if (a->bytes != sizeof(*i) || a->width != W || a->height != H) return -95;
        *i = (struct ciuki_drm_info){.version = CIUKI_DRM_VERSION, .driver = CM_I740_DRIVER_ID, .chipset = CM_I740_CHIPSET,
            .generation = a->generation, .width = W, .height = H, .color_bits = 16, .depth_bits = 16,
            .heap_first = bind.back, .heap_bytes = bind.depth + PITCH * H - bind.back, .front = bind.front,
            .back = bind.back, .depth = bind.depth, .color_pitch = PITCH, .depth_pitch = PITCH,
            .aperture_pitch = W * 4, .agp_texture = TEXBUS, .agp_texture_bytes = TEXBYTES};
        if (a->kind == CIUKI_DRM_OPEN) { a->context = 77; wire_opens++; }
        return 0;
    }
    case CIUKI_DRM_CLOSE: wire_closes++; return 0;
    case CIUKI_DRM_CONTROL:
        if (a->resource == CM_I740_CMD_IDLE) { wire_idles++; return a->bytes ? -22 : 0; }
        if (a->resource != CM_I740_CMD_SUBMIT || !a->bytes || a->bytes % 4u) return -25;
        wire_controls++;
        return submit(0, data, a->bytes / 4u);
    case CIUKI_DRM_UPLOAD: case CIUKI_DRM_READ: {
        unsigned plane = a->format, off = a->resource, n = a->bytes;
        uint8_t *p = data;
        if (plane == CIUKI_DRM_AGP_TEXTURE) {
            if (a->kind != CIUKI_DRM_UPLOAD || off > TEXBYTES || n > TEXBYTES - off) return -22;
            memcpy(texmem + off, data, n); wire_uploads++; return 0;
        }
        if (plane < CIUKI_DRM_FRONT || plane > CIUKI_DRM_DEPTH || (off | n) & 1u) return -22;
        uint32_t base = plane == CIUKI_DRM_FRONT ? bind.front : plane == CIUKI_DRM_BACK ? bind.back : bind.depth;
        unsigned row = W * 2u;
        if (off > row * H || n > row * H - off) return -22;
        for (unsigned k = 0; k < n; ++k) {
            uint8_t *v = local + base + ((off + k) / row) * PITCH + (off + k) % row;
            if (a->kind == CIUKI_DRM_UPLOAD) *v = p[k]; else p[k] = *v;
        }
        if (a->kind == CIUKI_DRM_UPLOAD) wire_writes++; else wire_reads++;
        return 0;
    }
    case CIUKI_DRM_PRESENT: case CIUKI_DRM_PRESENT_PLANE: wire_presents++; return 0;
    default: return -22;
    }
}

static void loader_scenes(void)
{
    struct ciuki_w32_render3d_args req = {.token = 1, .generation = 1, .width = W, .height = H, .format = 16, .levels = 16};
    unsigned before_refused = refused;
    memset(local, 0, LOCAL); memset(texmem, 0, TEXBYTES); memset(&vstate, 0, sizeof vstate);
    model_init(&model, &bind, local, texmem);
    struct cm_device *probe = cm_device_probe(wire, 0, &req);
    CHECK(probe && cm_device_info(probe)->driver == CM_I740_DRIVER_ID && !wire_opens);
    CHECK(cm_device_agp_backed(probe) == 0);   /* fx-i740 round 5: the sparse image is only reserved */
    cm_device_close(probe);
    struct cm_device *dev = cm_device_open(wire, 0, &req);
    CHECK(dev && wire_opens == 1);
    if (!dev) return;
    struct cm_context *gl = cm_device_context(dev, NULL, 1, 0, 0);
    CHECK(gl != NULL);
    if (!gl) { cm_device_close(dev); return; }
    CHECK(cm_make_current(gl) == 1);
    loader_gl = gl;
    /* the first triangle, then the swap packet and the present */
    scene_triangle();
    CHECK(cm_swap(gl) == 0 && cm_device_present(dev) == 0 && wire_presents == 1);
    CHECK(refused == before_refused && wire_controls > 0 && wire_idles > 0 && model.violations == 0);
    CHECK(glpx(bind.front, 22, 22) >> 11 >= 29 && ((glpx(bind.front, 175, 22) >> 5) & 63) >= 56 &&
          (glpx(bind.front, 22, 175) & 31) >= 29 && glpx(bind.front, 150, 150) == 0);
    printf("i740 loader: first triangle through cm_driver 19, %u SUBMIT records, %u IDLE\n", wire_controls, wire_idles);
    /* the feature scene: the texture travels to the AGP range through the device */
    memset(local, 0, LOCAL);
    scene_features();
    CHECK(refused == before_refused && model.violations == 0 && wire_uploads > 0);
    CHECK(glpx(bind.front, 300, 195) == 0x0010 && glpx(bind.front, 50, 130) == 0xf800);
    CHECK(glpx(bind.front, 242, 122) == 0x07e0 && glpx(bind.front, 250, 122) == 0xf800);
    CHECK(glpx(bind.front, 25, 15) == 0xffe0 && glpx(bind.front, 270, 90) == 0xffe0);
    /* CPU spans: a stippled line has no register; swrast draws it into the planes the
     * device read back, and the device writes them to the kernel afterwards */
    unsigned reads = wire_reads, writes = wire_writes;
    glDrawBuffer(GL_FRONT);
    ortho();
    glClearColor(0, 0, 0, 1); glClear(GL_COLOR_BUFFER_BIT); glFinish();
    glEnable(GL_LINE_STIPPLE); glLineStipple(1, 0xffff);
    glColor3f(1, 1, 1);
    glBegin(GL_LINES); glVertex2f(10.5f, 100.5f); glVertex2f(110.5f, 100.5f); glEnd();
    glDisable(GL_LINE_STIPPLE);
    glFinish();
    struct cm_cost cost; cm_get_cost(gl, &cost);
    CHECK(wire_reads > reads && wire_writes > writes && cost.software_spans > 0 && !cost.error);
    CHECK(glpx(bind.front, 50, 100) == 0xffff && glpx(bind.front, 50, 110) == 0);
    printf("i740 loader: feature scene and CPU spans (%u READ, %u UPLOAD of planes, %u texture uploads), cost %llu submissions\n",
           wire_reads, wire_writes, wire_uploads, (unsigned long long)cost.submissions);
    /* fx-i740 round 5: the device's sparse RAM image of the 1 MiB range backs
     * only the granule the texture reached, and a reopened lease replays it
     * from there (the kernel freed the range: zeros here) */
    CHECK(cm_device_agp_backed(dev) == 65536u);
    {
        uint8_t saved[4096];
        memcpy(saved, texmem, sizeof saved);
        memset(texmem, 0, TEXBYTES);
        unsigned uploads = wire_uploads;
        struct ciuki_w32_render3d_args next = req; next.token = 2; next.generation = 2;
        CHECK(cm_device_follow(dev, &next) == 2);
        struct cm_device_status st; cm_device_state(dev, &st);
        CHECK(wire_uploads == uploads + 1 && st.replayed_bytes == 65536u && !memcmp(texmem, saved, sizeof saved));
        CHECK(cm_device_agp_backed(dev) == 65536u);
        printf("i740 loader: sparse AGP image %u KiB backed of %u KiB, replayed on the next lease\n",
               (unsigned)(cm_device_agp_backed(dev) / 1024u), TEXBYTES / 1024u);
    }
    glDrawBuffer(GL_BACK);
    CHECK(cm_make_current(NULL) == 1);
    loader_gl = NULL;
    cm_destroy(gl);
    cm_device_close(dev);
    CHECK(wire_closes == 1);
}
#endif

int main(int argc, char **argv)
{
    setup();
    if (argc == 4 && !strcmp(argv[1], "dump")) {
        if (!strcmp(argv[2], "triangle")) scene_triangle();
        else scene_features();
        if (!strcmp(argv[2], "triangle")) i740_swap_buffers(ctx), glFinish();
        FILE *f = fopen(argv[3], "wb");
        if (!f) return 2;
        fwrite(local + bind.front, 1, (size_t)PITCH * H, f);
        fclose(f);
        return refused ? 1 : 0;
    }
    scene_triangle();
    CHECK(refused == 0 && streams > 0 && model.violations == 0);
    CHECK(glpx(bind.back, 22, 22) >> 11 >= 29);                 /* red corner */
    CHECK(((glpx(bind.back, 175, 22) >> 5) & 63) >= 56);          /* green corner */
    CHECK((glpx(bind.back, 22, 175) & 31) >= 29);                 /* blue corner */
    CHECK(glpx(bind.back, 150, 150) == 0);                        /* outside */
    printf("i740 mesa: first triangle %u fragments in %u streams\n", model.pixels, streams);
    compare_with_software(scene_triangle, bind.back, "first triangle");

    /* the chip keeps its registers between frames, as the driver assumes */
    memset(local, 0, LOCAL);
    model.pixels = model.instructions = 0;
    scene_features();
    CHECK(refused == 0 && model.violations == 0);
    if (getenv("I740_PROBE_DEBUG")) {
        struct i740_stats d;
        i740_get_stats(ctx, &d);
        fprintf(stderr, "debug: streams %u dwords %u uploads %u fallbacks %u error %d; front(300,195)=%04x back=%04x (50,130) f=%04x b=%04x\n",
                d.streams, d.dwords, d.uploads, d.fallbacks, d.error, glpx(bind.front, 300, 195), glpx(bind.back, 300, 195),
                glpx(bind.front, 50, 130), glpx(bind.back, 50, 130));
    }
    CHECK(glpx(bind.front, 300, 195) == 0x0010);                  /* clear colour (0,0,0.5) on front */
    CHECK(glpx(bind.front, 50, 130) == 0xf800);                   /* red is nearer */
    CHECK(glpx(bind.front, 45, 170) == 0x07e0);                   /* green above the red triangle */
    uint16_t b = glpx(bind.front, 190, 150);                      /* white x0.5 + (0,0,0.5) x0.5 */
    CHECK((b >> 11) >= 15 && (b >> 11) <= 16 && (b & 31) >= 22 && (b & 31) <= 24);
    uint16_t t0 = glpx(bind.front, 242, 122), t1 = glpx(bind.front, 250, 122);
    CHECK(t0 == 0x07e0 && t1 == 0xf800);                          /* texel (0,0) green, (1,0) red */
    CHECK(glpx(bind.front, 25, 15) == 0xffe0);                    /* fully fogged: yellow */
    CHECK(glpx(bind.front, 140, 20) != glpx(bind.front, 141, 20)); /* stipple alternates */
    CHECK(glpx(bind.front, 260, 20) == 0x0010);                   /* culled triangle absent */
    CHECK(glpx(bind.front, 270, 90) == 0xffe0);                   /* yellow line */
    CHECK(glpx(bind.front, 5, 5) == 0x07ff);                      /* cyan point */
    printf("i740 mesa: feature scene %u fragments, %u streams, %u instructions\n", model.pixels, streams, model.instructions);
    compare_with_software(scene_features, bind.front, "feature scene");

    scene_fallback();
    CHECK(refused == 0);
    scene_texture_memory();
    scene_specular();
    memset(local, 0, LOCAL);
    scene_extensions();
    compare_with_software(scene_extensions_sw, bind.back, "extension scene");
    {
        GLcontext *main_ctx = ctx;
        scene_texture_enomem();
        ctx = main_ctx;
        _mesa_make_current(ctx, fb, fb);
    }
    struct i740_stats st;
    i740_get_stats(ctx, &st);
    printf("i740 mesa: %u streams, %u dwords, %u uploads, %u fallbacks, error %d\n", st.streams, st.dwords, st.uploads, st.fallbacks, st.error);
    _mesa_make_current(NULL, NULL, NULL);
    i740_destroy_context(ctx);
    _mesa_unreference_framebuffer(&fb);
    _mesa_destroy_visual(vis);
#ifdef I740_PROBE_LOADER
    loader_scenes();
#endif
    if (failures) { fprintf(stderr, "%d failures\n", failures); return 1; }
    printf("i740 mesa probe: all checks passed\n");
    return 0;
}
