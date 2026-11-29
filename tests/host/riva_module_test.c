/* SPDX-License-Identifier: MIT
 * Host harness for the Riva 128 GL module (sdk/utah-historical riva_module.c, ciukigl-riva128.dll):
 * the cm_* boundary opengl32 drives, through the module's real DRM client (riva_wire.c, the client
 * library riva_client.c), the module-private server emulation (riva_gl.c) and the whole Utah-GLX
 * closure, against a model of the kernel's session (tests/host/riva_chip_model.h: the display owner's
 * VRAM partition, the D5 verifier, the executor and the chip model). The kernel side of the records
 * is the model's own reading of src/kernel/drivers/video/riva128/nv3_3d_drm.c (QUERY/OPEN answers,
 * CONTROL SUBMIT/IDLE, UPLOAD/READ regions, CLOSE); the production driver has its own adapter test
 * (riva128_adapter_test.c, 64 bit). The chip model is not NVIDIA documentation. */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <assert.h>
#include "ciuki_mesa.h"
#include "device.h"
#include "riva_chip_model.h"
#include "riva_drm.h"

#include "riva_kernel_model.h"

/* ---- the module's GL entry points, by name ----------------------------- */
#define F(ret, name, args) static ret (*name) args
F(void, clear_color, (float, float, float, float));
F(void, clear, (unsigned));
F(void, enable, (unsigned));
F(void, disable, (unsigned));
F(void, shade_model, (unsigned));
F(void, matrix_mode, (unsigned));
F(void, load_identity, (void));
F(void, ortho, (double, double, double, double, double, double));
F(void, begin, (unsigned));
F(void, end, (void));
F(void, color3f, (float, float, float));
F(void, color4f, (float, float, float, float));
F(void, vertex3f, (float, float, float));
F(void, tex_coord2f, (float, float));
F(void, depth_func, (unsigned));
F(void, tex_parameteri, (unsigned, unsigned, int));
F(void, tex_envi, (unsigned, unsigned, int));
F(void, tex_image2d, (unsigned, int, int, int, int, int, unsigned, unsigned, const void *));
F(void, blend_func, (unsigned, unsigned));
F(void, fogf, (unsigned, float));
F(void, scissor, (int, int, int, int));
F(void, point_size, (float));
F(void, draw_buffer, (unsigned));
F(void, read_buffer, (unsigned));
F(void, finish, (void));
F(void, flush, (void));
F(unsigned, get_error, (void));
F(const unsigned char *, get_string, (unsigned));
F(void, get_integerv, (unsigned, int *));
F(void, stencil_func, (unsigned, int, unsigned));
F(void, stencil_op, (unsigned, unsigned, unsigned));
F(void, stencil_mask, (unsigned));
F(void, clear_stencil, (int));
#define GL_DEPTH_TEST 0x0B71
#define GL_COLOR_BUFFER_BIT 0x4000
#define GL_DEPTH_BUFFER_BIT 0x0100
#define GL_STENCIL_BUFFER_BIT 0x0400
#define GL_SMOOTH 0x1D01
#define GL_PROJECTION 0x1701
#define GL_MODELVIEW 0x1700
#define GL_TRIANGLES 0x0004
#define GL_QUADS 0x0007
#define GL_LINES 0x0001
#define GL_POINTS 0x0000
#define GL_LESS 0x0201
#define GL_TEXTURE_2D 0x0DE1
#define GL_TEXTURE_MIN_FILTER 0x2801
#define GL_TEXTURE_MAG_FILTER 0x2800
#define GL_LINEAR 0x2601
#define GL_RGB 0x1907
#define GL_RGBA 0x1908
#define GL_UNSIGNED_BYTE 0x1401
#define GL_TEXTURE_ENV 0x2300
#define GL_TEXTURE_ENV_MODE 0x2200
#define GL_MODULATE 0x2100
#define GL_BLEND 0x0BE2
#define GL_SRC_ALPHA 0x0302
#define GL_ONE_MINUS_SRC_ALPHA 0x0303
#define GL_FOG 0x0B60
#define GL_FOG_START 0x0B63
#define GL_FOG_END 0x0B64
#define GL_SCISSOR_TEST 0x0C11
#define GL_FRONT 0x0404
#define GL_BACK 0x0405
#define GL_VERSION 0x1F02
#define GL_VENDOR 0x1F00
#define GL_RENDERER 0x1F01
#define GL_EXTENSIONS 0x1F03
#define GL_DRAW_BUFFER 0x0C01
#define GL_INVALID_ENUM 0x0500
#define GL_STENCIL_TEST 0x0B90
#define GL_KEEP 0x1E00
#define GL_INCR 0x1E02
#define GL_ALWAYS 0x0207
#define GL_EQUAL 0x0202

static int bind_entries(void)
{
#define B(var, name) do { *(void **)&var = cm_get_proc(name); if (!var) { fprintf(stderr, "no %s\n", name); return 0; } } while (0)
    B(clear_color, "glClearColor"); B(clear, "glClear"); B(enable, "glEnable"); B(disable, "glDisable");
    B(shade_model, "glShadeModel"); B(matrix_mode, "glMatrixMode"); B(load_identity, "glLoadIdentity");
    B(ortho, "glOrtho"); B(begin, "glBegin"); B(end, "glEnd"); B(color3f, "glColor3f"); B(color4f, "glColor4f");
    B(vertex3f, "glVertex3f"); B(tex_coord2f, "glTexCoord2f"); B(depth_func, "glDepthFunc");
    B(tex_parameteri, "glTexParameteri"); B(tex_envi, "glTexEnvi"); B(tex_image2d, "glTexImage2D");
    B(blend_func, "glBlendFunc"); B(fogf, "glFogf"); B(scissor, "glScissor"); B(point_size, "glPointSize");
    B(draw_buffer, "glDrawBuffer"); B(read_buffer, "glReadBuffer"); B(finish, "glFinish"); B(flush, "glFlush");
    B(get_error, "glGetError"); B(get_string, "glGetString"); B(get_integerv, "glGetIntegerv");
    B(stencil_func, "glStencilFunc"); B(stencil_op, "glStencilOp"); B(stencil_mask, "glStencilMask");
    B(clear_stencil, "glClearStencil");
    return 1;
}

static void draw_triangle(void)
{
    clear_color(0.0f, 0.0f, 0.0f, 0.0f);
    clear(GL_COLOR_BUFFER_BIT);
    disable(GL_DEPTH_TEST);
    shade_model(GL_SMOOTH);
    matrix_mode(GL_PROJECTION);
    load_identity();
    ortho(0.0, WIDTH, 0.0, HEIGHT, -1.0, 1.0);
    matrix_mode(GL_MODELVIEW);
    load_identity();
    begin(GL_TRIANGLES);
    color3f(1.0f, 0.0f, 0.0f); vertex3f(100.0f, 100.0f, 0.0f);
    color3f(0.0f, 1.0f, 0.0f); vertex3f(400.0f, 120.0f, 0.0f);
    color3f(0.0f, 0.0f, 1.0f); vertex3f(200.0f, 380.0f, 0.0f);
    end();
}
static void draw_features(void)
{
    static unsigned char texels[256 * 256 * 4];
    for (unsigned i = 0; i < sizeof(texels); ++i) texels[i] = (unsigned char)(i * 37u + (i >> 8));
    enable(GL_DEPTH_TEST);
    depth_func(GL_LESS);
    clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    begin(GL_TRIANGLES);
    color3f(1, 1, 0); vertex3f(50, 50, -0.5f); vertex3f(300, 60, -0.5f); vertex3f(150, 300, -0.5f);
    color3f(0, 1, 1); vertex3f(80, 80, 0.2f); vertex3f(350, 90, 0.2f); vertex3f(200, 330, 0.2f);
    end();
    enable(GL_TEXTURE_2D);
    tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    tex_image2d(GL_TEXTURE_2D, 0, GL_RGB, 64, 64, 0, GL_RGB, GL_UNSIGNED_BYTE, texels);
    tex_envi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    begin(GL_QUADS);
    color3f(1, 1, 1);
    tex_coord2f(0, 0); vertex3f(400, 100, 0.1f);
    tex_coord2f(1, 0); vertex3f(600, 100, 0.1f);
    tex_coord2f(1, 1); vertex3f(600, 300, 0.1f);
    tex_coord2f(0, 1); vertex3f(400, 300, 0.1f);
    end();
    tex_image2d(GL_TEXTURE_2D, 0, GL_RGBA, 256, 256, 0, GL_RGBA, GL_UNSIGNED_BYTE, texels);
    enable(GL_BLEND);
    blend_func(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    begin(GL_TRIANGLES);
    color4f(1, 1, 1, 0.5f);
    tex_coord2f(0, 0); vertex3f(20, 340, 0.3f);
    tex_coord2f(1, 0); vertex3f(220, 340, 0.3f);
    tex_coord2f(0.5f, 1); vertex3f(120, 460, 0.3f);
    end();
    disable(GL_TEXTURE_2D);
    disable(GL_BLEND);
    enable(GL_FOG);
    fogf(GL_FOG_START, 0.0f); fogf(GL_FOG_END, 1.0f);
    enable(GL_SCISSOR_TEST);
    scissor(300, 20, 200, 200);
    begin(GL_LINES);
    color3f(1, 0, 1); vertex3f(10, 10, 0.1f); vertex3f(630, 470, 0.1f);
    vertex3f(10, 470, 0.1f); vertex3f(630, 10, 0.1f);
    end();
    point_size(5.0f);
    begin(GL_POINTS);
    vertex3f(320, 240, 0.1f); vertex3f(1000, 1000, 0.1f);
    end();
    disable(GL_SCISSOR_TEST);
    disable(GL_FOG);
}
static unsigned coverage(const unsigned char *base)
{
    unsigned n = 0;
    for (unsigned y = 0; y < HEIGHT; ++y)
        for (unsigned x = 0; x < WIDTH; ++x) n += ((const unsigned short *)(base + (size_t)y * layout.pitch))[x] != 0;
    return n;
}

static struct ciuki_w32_render3d_args lease(unsigned token, unsigned generation)
{
    struct ciuki_w32_render3d_args a;
    memset(&a, 0, sizeof(a));
    a.token = token; a.generation = generation; a.width = WIDTH; a.height = HEIGHT; a.format = 16; a.levels = 16;
    return a;
}

static void bring_up(void)
{
    CHECK(nv3_3d_plan(WIDTH, HEIGHT, 15, WIDTH * 2, 0, VRAM, &layout) == 0);
    vram = calloc(1, VRAM);
    for (unsigned i = 0; i < layout.texture_bytes; ++i) vram[layout.texture + i] = (unsigned char)(i * 13u + (i >> 9));
    binding = (struct nv3_3d_binding){.owner = 1, .generation = 1, .width = WIDTH, .height = HEIGHT,
        .bpp = 15, .ram_bytes = USABLE, .front = {FRONT, WIDTH * 2}, .back = {BACK, WIDTH * 2},
        .depth = {DEPTH, WIDTH * 2}, .texture_offset = TEXTURE, .texture_bytes = layout.texture_bytes};
}

/* ---- scenarios ---------------------------------------------------------- */
static void scenario_proc_table(void)
{
    CHECK(cm_get_proc("glBegin") && cm_get_proc("glDrawElements") && cm_get_proc("glTexImage3D"));
    CHECK(cm_get_proc("glActiveTextureARB") && cm_get_proc("glLockArraysEXT"));
    CHECK(!cm_get_proc("glActiveTexture"));       /* a Mesa 3.2 core: no OpenGL 1.3 names */
    CHECK(!cm_get_proc("glXSwapBuffers") && !cm_get_proc("wglCreateContext") && !cm_get_proc("gl") &&
          !cm_get_proc("glcontexts") && !cm_get_proc("glContexts") && !cm_get_proc("") && !cm_get_proc(0));
    CHECK(cm_get_proc("glBegin") != cm_get_proc("glEnd"));
}

/* Capability contexts: the same driver without any hardware work. */
static void scenario_probe(void)
{
    struct ciuki_w32_render3d_args a = lease(0, 0);
    struct cm_device *d;
    struct cm_context *c;
    const unsigned char *version;
    a.token = 0; a.generation = 0;
    CHECK(!cm_device_probe(kernel_call, 0, &(struct ciuki_w32_render3d_args){.width = 320, .height = 240, .format = 16, .levels = 16}));
    {
        struct ciuki_w32_render3d_args b = a; b.format = 32;
        CHECK(!cm_device_probe(kernel_call, 0, &b));
    }
    d = cm_device_probe(kernel_call, 0, &a);
    CHECK(d && !kernel.open && !kernel.opens);                    /* QUERY only */
    c = d ? cm_device_context(d, 0, 1, 0, 0) : 0;
    CHECK(c && bind_entries());
    if (c) {
        CHECK(cm_make_current(c) && cm_flipped(c) == 0);
        version = get_string(GL_VERSION);
        CHECK(version && version[0]);
        CHECK(cm_swap(c) < 0 && !cm_finish(c));
        CHECK(cm_device_present(d) < 0);
        CHECK(!kernel.open && !kernel.uploads && !accepted_streams);
        /* one Utah session per process: a rendering device is refused beside the capability context */
        {
            struct ciuki_w32_render3d_args l = lease(0x77, 7);
            CHECK(!cm_device_open(kernel_call, 0, &l));
        }
        cm_destroy(c);
    }
    cm_device_close(d);
}

static void scenario_render(void)
{
    struct ciuki_w32_render3d_args l = lease(0x77, 7);
    struct cm_device *d, *second;
    struct cm_context *c, *c2;
    struct cm_device_status st;
    struct cm_cost cost;
    unsigned streams;
    /* refusals before any kernel request */
    {
        struct ciuki_w32_render3d_args bad = l;
        /* round 20: format 32 is a window drawable's request; the lease token of this model is no window, and its OPEN
         * needs the screen-sized context (nv3_3d_drm.c drm_open), so a smaller one is refused by the kernel */
        bad.format = 32; bad.width = 320;
        CHECK(!cm_device_open(kernel_call, 0, &bad) && !kernel.opens && !kernel.open);
        bad = l; bad.levels = 24;
        CHECK(!cm_device_open(kernel_call, 0, &bad) && !kernel.opens);
        bad = l; bad.width = 320;
        CHECK(!cm_device_open(kernel_call, 0, &bad) && !kernel.open);
        CHECK(!cm_device_open(0, 0, &l) && !cm_device_open(kernel_call, 0, 0));
    }
    d = cm_device_open(kernel_call, 0, &l);
    CHECK(d && kernel.open && kernel.opens == 1 && kernel.token == 0x77 && kernel.generation == 7);
    if (!d) return;
    CHECK(!cm_device_open(kernel_call, 0, &l));                   /* one session */
    CHECK(!cm_device_probe(kernel_call, 0, &l));                  /* the client library is a singleton */
    /* refused configurations */
    CHECK(!cm_device_context(d, 0, 1, 8, 0));                     /* the driver has no alpha buffer */
    CHECK(!cm_device_context(d, 0, 1, 0, 16));
    c = cm_device_context(d, 0, 1, 0, 0);
    CHECK(c);
    if (!c) { cm_device_close(d); return; }
    CHECK(bind_entries());
    CHECK(cm_flipped(c) == 1 && cm_swap_control(c) == 0 && cm_set_swap_interval(c, 1) < 0 && cm_wait_swap(c) < 0);
    CHECK(!cm_device_lease_gamma(d) && cm_device_window_present(d) == 1 && cm_device_can_follow(d));
    /* the lease: the same tuple is followed; another one is asked for (OPEN) and, while the old session is
     * alive, the kernel says busy: the device keeps its lease and stays usable (1); a lease of another
     * layout is refused (-1) */
    CHECK(cm_device_follow(d, &l) == 1);
    {
        struct ciuki_w32_render3d_args other = l;
        unsigned opens = kernel.opens;
        other.generation = 8;
        CHECK(cm_device_follow(d, &other) == 1 && kernel.opens == opens);
        other = l; other.token = 0x78;
        CHECK(cm_device_follow(d, &other) == 1 && kernel.opens == opens);
        other = l; other.width = 320;
        CHECK(cm_device_follow(d, &other) == -1);
        other = l; other.format = 32;
        CHECK(cm_device_follow(d, &other) == -1);
    }
    cm_device_state(d, &st);
    CHECK(!st.lost && st.token == 0x77 && st.generation == 7 && st.rebinds == 0);
    /* the first triangle */
    CHECK(cm_make_current(c));
    draw_triangle();
    CHECK(!cm_finish(c));
    CHECK(accepted_streams >= 1 && rejected_streams == 0 && !ciuki_riva_capture_error());
    {
        unsigned covered = coverage(vram + BACK);
        printf("module: first triangle %u streams, back plane coverage %u (analytic 41000)\n", accepted_streams, covered);
        CHECK(covered > 41000u - 800u && covered < 41000u + 800u);
    }
    cm_get_cost(c, &cost);
    CHECK(cost.submissions >= 1 && cost.draws >= 1 && cost.command_bytes >= 8 && !cost.error);
    /* the original swap, the frame on the shown plane, nothing for the kernel to present */
    {
        unsigned before = blits;
        CHECK(!cm_swap(c));
        CHECK(blits > before && !memcmp(vram + FRONT, vram + BACK, (size_t)WIDTH * HEIGHT * 2u));
        CHECK(!cm_device_present(d) && !cm_device_present_plane(d, CIUKI_DRM_FRONT) &&
              cm_device_present_plane(d, CIUKI_DRM_BACK) < 0 && cm_device_present_window(d, CIUKI_DRM_FRONT, 0) < 0 &&
              cm_device_present_plane(d, 9) < 0);
    }
    /* the feature scene: depth, textures in two formats, blending, fog, scissor, lines, points */
    streams = accepted_streams;
    CHECK(cm_make_current(c));
    draw_features();
    CHECK(!cm_finish(c));
    printf("module: feature scene %u stream(s), rejected %u, error %d\n", accepted_streams - streams,
           rejected_streams, ciuki_riva_capture_error());
    CHECK(accepted_streams > streams && rejected_streams == 0 && !ciuki_riva_capture_error());
    CHECK(get_error() == 0);
    cm_get_cost(c, &cost);
    CHECK(!cost.error && cost.upload_bytes >= 4096);               /* the textures travelled */
    /* a second context shares the first one's objects and takes over */
    c2 = cm_device_context(d, c, 1, 0, 0);
    CHECK(c2);
    if (c2) {
        CHECK(cm_make_current(c2));
        draw_triangle();
        CHECK(!cm_swap(c2) && rejected_streams == 0);
        CHECK(!cm_share(c2, c) && !cm_share(c, c2));               /* Mesa 3.2 shares at creation only */
        cm_destroy(c2);
    }
    CHECK(cm_make_current(c));
    draw_triangle();
    CHECK(!cm_swap(c) && rejected_streams == 0);
    /* cm_create takes the device the display names, nothing else */
    {
        struct cm_display bad = {.driver = CIUKI_RIVA_DRIVER_ID, .width = WIDTH, .height = HEIGHT, .opaque = (void *)&bad};
        CHECK(!cm_create(&bad, 0) && !cm_create(0, 0));
        bad.opaque = d; bad.driver = 15;
        CHECK(!cm_create(&bad, 0));
        bad.driver = CIUKI_RIVA_DRIVER_ID; bad.width = 320;
        CHECK(!cm_create(&bad, 0));
        bad.width = WIDTH; bad.double_buffer = 1;
        {
            struct cm_context *x = cm_create(&bad, 0);
            CHECK(x);
            cm_destroy(x);
        }
    }
    /* a GL error raised by opengl32's own checks reaches the current context */
    CHECK(cm_make_current(c));
    (void)get_error();
    cm_error(GL_INVALID_ENUM);
    CHECK(get_error() == GL_INVALID_ENUM && get_error() == 0);
    /* a single-buffered context finishes instead of swapping */
    {
        struct cm_context *s = cm_device_context(d, 0, 0, 0, 0);
        CHECK(s);
        if (s) {
            unsigned b = blits;
            CHECK(cm_make_current(s));
            draw_buffer(GL_FRONT);
            read_buffer(GL_FRONT);
            draw_triangle();
            CHECK(!cm_swap(s) && blits == b);                      /* no copy, nothing is behind */
            CHECK(!cm_finish(s));
            cm_destroy(s);
        }
    }
    CHECK(cm_make_current(c));
    /* the lease is gone: the first refused request marks the device lost and everything after it is discarded
     * (the program keeps running, its frames are dropped) until the next grant is followed */
    kernel.force_submit_error = -13;
    draw_triangle();
    CHECK(cm_finish(c) == 0);
    kernel.force_submit_error = 0;
    cm_device_state(d, &st);
    CHECK(st.lost == 1 && st.rebinds == 0);
    CHECK(cm_device_follow(d, &l) == 0);                          /* lost: the same lease is not it */
    (void)ciuki_riva_flush();
    {
        /* the kernel really ends the session; the next grant (another token and generation, same layout) opens
         * a new one and the device follows it */
        struct ciuki_w32_render3d_args next = lease(0x78, 8);
        unsigned uploaded = kernel.uploads;
        kernel_revoke();
        CHECK(cm_device_follow(d, &next) == 2);
        cm_device_state(d, &st);
        CHECK(!st.lost && st.rebinds == 1 && st.token == 0x78 && st.generation == 8 && st.replayed_bytes >= layout.texture_bytes);
        CHECK(kernel.open && kernel.token == 0x78 && kernel.generation == 8 && kernel.uploads > uploaded);
        CHECK(cm_device_follow(d, &next) == 1);
        CHECK(cm_make_current(c));
        draw_triangle();
        CHECK(!cm_swap(c) && rejected_streams == 0);
    }
    cm_get_cost(c, &cost);
    cm_destroy(c);
    /* close hands the session back; a new device on a new generation works again */
    cm_device_close(d);
    CHECK(!kernel.open && kernel.closes == 1);
    l = lease(0x78, 9);
    second = cm_device_open(kernel_call, 0, &l);
    CHECK(second && kernel.opens == 3 && kernel.generation == 9);
    if (second) {
        struct cm_context *n = cm_device_context(second, 0, 1, 0, 0);
        CHECK(n);
        if (n) {
            unsigned accepted = accepted_streams;
            CHECK(bind_entries() && cm_make_current(n));
            draw_triangle();
            CHECK(!cm_swap(n) && accepted_streams > accepted && rejected_streams == 0);
            CHECK(memcmp(vram + FRONT, vram + BACK, (size_t)WIDTH * HEIGHT * 2u) == 0);
            /* the process ends with the context and the device still open */
        }
        cm_platform_shutdown();
        CHECK(!kernel.open && kernel.closes == 2);
    }
}

/* Round 18, lease rebinding: a scene that needs the texture heap and the render state of the driver, drawn on
 * a session, the session revoked (the card's memory is garbage afterwards), the next grant followed: the same
 * scene drawn again WITHOUT specifying the texture again gives the same picture. */
static unsigned char picture[2][WIDTH * HEIGHT * 2];
static void draw_textured_only(int specify)
{
    static unsigned char texels[64 * 64 * 4];
    unsigned i;
    for (i = 0; i < sizeof(texels); ++i) texels[i] = (unsigned char)(i * 37u + (i >> 8));
    enable(GL_DEPTH_TEST);
    depth_func(GL_LESS);
    clear_color(0.1f, 0.2f, 0.3f, 0.0f);
    clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    enable(GL_TEXTURE_2D);
    tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    tex_parameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    if (specify) tex_image2d(GL_TEXTURE_2D, 0, GL_RGB, 64, 64, 0, GL_RGB, GL_UNSIGNED_BYTE, texels);
    tex_envi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    begin(GL_QUADS);
    color3f(1, 1, 1);
    tex_coord2f(0, 0); vertex3f(100, 100, 0.1f);
    tex_coord2f(1, 0); vertex3f(300, 100, 0.1f);
    tex_coord2f(1, 1); vertex3f(300, 300, 0.1f);
    tex_coord2f(0, 1); vertex3f(100, 300, 0.1f);
    end();
    begin(GL_TRIANGLES);
    color3f(1, 0, 0); vertex3f(350, 100, 0.2f);
    color3f(0, 1, 0); vertex3f(550, 120, 0.2f);
    color3f(0, 0, 1); vertex3f(450, 380, 0.2f);
    end();
    disable(GL_TEXTURE_2D);
}
static void scenario_rebind(void)
{
    struct ciuki_w32_render3d_args l = lease(0x91, 21), next = lease(0x92, 22), third = lease(0x93, 23);
    struct cm_device *d = cm_device_open(kernel_call, 0, &l);
    struct cm_context *c;
    struct cm_device_status st;
    unsigned before_state;
    CHECK(d);
    if (!d) return;
    c = cm_device_context(d, 0, 1, 0, 0);
    CHECK(c && bind_entries() && cm_make_current(c));
    if (!c) { cm_device_close(d); return; }
    draw_textured_only(1);
    CHECK(!cm_swap(c) && rejected_streams == 0);
    memcpy(picture[0], vram + FRONT, sizeof(picture[0]));
    CHECK(coverage(vram + FRONT) > 30000u);
    /* the first revoke: the texels exist only in the client library's shadow now */
    kernel_revoke();
    CHECK(coverage(vram + FRONT) > 30000u);                            /* garbage, but not zero: proves the wipe */
    CHECK(cm_device_follow(d, &l) == 1);                               /* nothing refused yet */
    CHECK(cm_make_current(c));
    draw_textured_only(0);
    CHECK(!cm_swap(c));                                                /* discarded: the program keeps running */
    cm_device_state(d, &st);
    CHECK(st.lost == 1 && st.rebinds == 0);
    CHECK(cm_device_follow(d, &l) == 0);
    before_state = rejected_streams;
    CHECK(cm_device_follow(d, &next) == 2);
    cm_device_state(d, &st);
    CHECK(!st.lost && st.rebinds == 1 && st.token == 0x92 && st.generation == 22 && st.replayed_bytes >= layout.texture_bytes);
    CHECK(kernel.open && kernel.token == 0x92);
    CHECK(cm_make_current(c));
    draw_textured_only(0);                                             /* no tex_image2d: the heap was replayed */
    CHECK(!cm_swap(c) && rejected_streams == before_state && !ciuki_riva_capture_error());
    memcpy(picture[1], vram + FRONT, sizeof(picture[1]));
    CHECK(!memcmp(picture[0], picture[1], sizeof(picture[0])));        /* the same picture */
    CHECK(get_error() == 0);
    /* a second revoke, followed before any request notices it (the grant arrives first): the session is
     * moved at once and the picture is the same again */
    kernel_revoke();
    CHECK(cm_device_follow(d, &third) == 2);
    CHECK(cm_make_current(c));
    draw_textured_only(0);
    CHECK(!cm_swap(c) && !memcmp(picture[0], vram + FRONT, sizeof(picture[0])));
    cm_device_state(d, &st);
    CHECK(!st.lost && st.rebinds == 2 && st.generation == 23 && kernel.generation == 23);
    printf("module: rebind 2 revokes, %llu bytes replayed, the picture is the same (%u pixels shown)\n",
           (unsigned long long)st.replayed_bytes, coverage(vram + FRONT));
    /* a grant of another layout is refused without a kernel request */
    {
        struct ciuki_w32_render3d_args odd = lease(0x94, 24);
        unsigned opens = kernel.opens;
        odd.width = 320;
        CHECK(cm_device_follow(d, &odd) == -1 && kernel.opens == opens);
    }
    cm_destroy(c);
    cm_device_close(d);
    CHECK(!kernel.open);
}

/* Software stencil (nvInitVisuals: faked in SW): a context asking for it is served. */
static void scenario_stencil(void)
{
    struct ciuki_w32_render3d_args l = lease(0x79, 11);
    struct cm_device *d = cm_device_open(kernel_call, 0, &l);
    struct cm_context *c;
    CHECK(d);
    if (!d) return;
    c = cm_device_context(d, 0, 1, 0, 8);
    CHECK(c);
    if (c) {
        unsigned accepted = accepted_streams;
        CHECK(bind_entries() && cm_make_current(c));
        clear_stencil(0);
        clear(GL_COLOR_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
        enable(GL_STENCIL_TEST);
        stencil_func(GL_ALWAYS, 1, 0xff);
        stencil_op(GL_KEEP, GL_KEEP, GL_INCR);
        draw_triangle();
        CHECK(!cm_swap(c) && rejected_streams == 0);
        printf("module: stencil context drew %u stream(s), capture error %d\n", accepted_streams - accepted,
               ciuki_riva_capture_error());
        CHECK(get_error() == 0);
        /* the software fallback (Mesa's rasterizer through the checked pixel) filled the same triangle */
        {
            unsigned covered = coverage(vram + FRONT);
            printf("module: stencil software triangle, front plane coverage %u\n", covered);
            CHECK(covered > 41000u - 1500u && covered < 41000u + 1500u);
        }
        cm_destroy(c);
    }
    /* a single-buffered context draws the front plane: the software fallback goes through the GC
     * operations of the emulated server, and the finish completes it on the card */
    c = cm_device_context(d, 0, 0, 0, 8);
    CHECK(c);
    if (c) {
        unsigned accepted = accepted_streams;
        memset(vram + FRONT, 0, (size_t)layout.pitch * HEIGHT);
        CHECK(cm_make_current(c));
        draw_buffer(GL_FRONT);
        read_buffer(GL_FRONT);
        clear_stencil(0);
        enable(GL_STENCIL_TEST);
        stencil_func(GL_ALWAYS, 1, 0xff);
        stencil_op(GL_KEEP, GL_KEEP, GL_INCR);
        draw_triangle();
        CHECK(!cm_finish(c) && rejected_streams == 0 && get_error() == 0);
        {
            unsigned covered = coverage(vram + FRONT);
            printf("module: single-buffered stencil, %u stream(s), front plane coverage %u\n",
                   accepted_streams - accepted, covered);
            CHECK(covered > 41000u - 1500u && covered < 41000u + 1500u);
        }
        cm_destroy(c);
    }
    cm_device_close(d);
}


/* ---- round 20: windowed contexts --------------------------------------------------------------------------------
 * A window drawable (token 0x21, the desktop's handle): the kernel model is the real owner, verifier and executor under
 * the chip model with the desktop's boxes of the window. The picture of the module is the drawable's own box at the origin
 * of the back plane; the kernel copies it, at each box, to the screen. */
#define WIN_W 320u
#define WIN_H 240u
#define SENTINEL 0x2d6bu                       /* the desktop's pixels on the screen plane */
static unsigned short *screen_pixel(unsigned x, unsigned y) { return (unsigned short *)(vram + FRONT + (size_t)y * layout.pitch) + x; }
static unsigned short *back_pixel(unsigned x, unsigned y) { return (unsigned short *)(vram + BACK + (size_t)y * layout.pitch) + x; }
static void set_window(int x, int y, unsigned count, const int32_t (*boxes)[4])
{
    kernel.win.x = x; kernel.win.y = y; kernel.win.width = WIN_W; kernel.win.height = WIN_H;
    kernel.win.count = count; ++kernel.win.stamp;
    for (unsigned i = 0; i < count; ++i) memcpy(kernel.win.box[i], boxes[i], sizeof(kernel.win.box[i]));
}
static int in_boxes(unsigned x, unsigned y)
{
    for (unsigned i = 0; i < kernel.win.count; ++i)
        if ((int)x >= kernel.win.box[i][0] && (int)y >= kernel.win.box[i][1] && (int)x < kernel.win.box[i][2] && (int)y < kernel.win.box[i][3])
            return 1;
    return 0;
}
static void paint_desktop(void)
{
    for (unsigned y = 0; y < HEIGHT; ++y)
        for (unsigned x = 0; x < WIDTH; ++x) *screen_pixel(x, y) = SENTINEL;
}
/* the desktop's own 2D drawing (its accelerator, on the objects the kernel handed back): a patch the window never covers */
static void desktop_patch(void)
{
    for (unsigned y = 0; y < 40; ++y)
        for (unsigned x = 0; x < 80; ++x) *screen_pixel(x, y) = 0x1111u;
}
/* the client's picture: the clear colour over the whole window and a triangle larger than it, in window coordinates */
static void draw_window_picture(void)
{
    clear_color(0.2f, 0.4f, 0.6f, 0.0f);
    clear(GL_COLOR_BUFFER_BIT);
    disable(GL_DEPTH_TEST);
    shade_model(GL_SMOOTH);
    matrix_mode(GL_PROJECTION);
    load_identity();
    ortho(0.0, WIN_W, 0.0, WIN_H, -1.0, 1.0);
    matrix_mode(GL_MODELVIEW);
    load_identity();
    begin(GL_TRIANGLES);
    color3f(1.0f, 0.0f, 0.0f); vertex3f(-40.0f, 20.0f, 0.0f);
    color3f(0.0f, 1.0f, 0.0f); vertex3f(360.0f, 60.0f, 0.0f);
    color3f(1.0f, 1.0f, 0.0f); vertex3f(120.0f, 330.0f, 0.0f);
    end();
}
/* the back plane: the window's rectangle painted, nothing at all outside it */
static unsigned back_window_checks(void)
{
    unsigned inside = 0, outside = 0;
    for (unsigned y = 0; y < HEIGHT; ++y)
        for (unsigned x = 0; x < WIDTH; ++x) {
            if (!*back_pixel(x, y)) continue;
            if (x < WIN_W && y < WIN_H) ++inside; else ++outside;
        }
    CHECK(outside == 0);                                   /* the hardware clip is the drawable's own box */
    return inside;
}
/* the screen: each box shows the back plane at box - origin, everything else is the desktop's */
static unsigned screen_checks(void)
{
    unsigned shown = 0;
    for (unsigned y = 0; y < HEIGHT; ++y)
        for (unsigned x = 0; x < WIDTH; ++x) {
            unsigned short p = *screen_pixel(x, y);
            if (in_boxes(x, y)) {
                if (p != *back_pixel(x - (unsigned)kernel.win.x, y - (unsigned)kernel.win.y)) { CHECK(0); return shown; }
                ++shown;
            } else if (p != SENTINEL && p != 0x1111u) { CHECK(0); return shown; }
        }
    return shown;
}
static void scenario_window(void)
{
    static const int32_t boxes[2][4] = {{100, 50, 260, 290}, {300, 50, 420, 150}};
    static const int32_t moved[2][4] = {{300, 100, 460, 340}, {500, 100, 620, 200}};
    struct ciuki_w32_render3d_args w;
    struct cm_device *d;
    struct cm_context *c;
    struct cm_device_status st;
    struct ciuki_riva_glue_stats glue;
    unsigned out[4], streams, snapshot_bytes = (unsigned)layout.pitch * HEIGHT;
    unsigned opens0 = kernel.opens, closes0 = kernel.closes;
    const unsigned blits0 = blits;
    unsigned char *snapshot = malloc(snapshot_bytes);
    kernel.window_token = 0x21;
    memset(vram + layout.back, 0, layout.texture - layout.back);    /* the planes of an earlier scenario */
    memset(&w, 0, sizeof(w));
    w.token = 0x21; w.generation = 5; w.width = WIN_W; w.height = WIN_H; w.format = 32; w.levels = 16;
    paint_desktop();
    /* refusals before a kernel request: the depth buffer is the NV03's 16 bits, a window has a size, a capability context
     * is never a window's */
    {
        struct ciuki_w32_render3d_args bad = w;
        bad.levels = 24;
        CHECK(!cm_device_open(kernel_call, 0, &bad) && kernel.opens == opens0);
        const unsigned queries0 = kernel.queries, refusals0 = kernel.window_refusals;
        bad = w; bad.width = 0;
        CHECK(!cm_device_open(kernel_call, 0, &bad) && kernel.opens == opens0);
        bad = w; bad.width = 1601;
        CHECK(!cm_device_open(kernel_call, 0, &bad) && kernel.opens == opens0);
        /* round 21: a 16-bit request with a drawable token (a 15/16-bit desktop's window: opengl32 names the context's format, 16,
         * and the request does not say whether its token is a lease's): the kernel refuses the plain OPEN for want of the
         * windowed request, and the module repeats it as that one */
        bad = w; bad.format = 16;
        {
            struct cm_device *sixteen = cm_device_open(kernel_call, 0, &bad);
            CHECK(sixteen && kernel.open && kernel.windowed && kernel.opens == opens0 + 1 &&
                  kernel.window_refusals == refusals0 + 1 && ciuki_riva_drm_windowed() && cm_device_window_present(sixteen) == 1);
            if (sixteen) cm_device_close(sixteen);
            CHECK(!kernel.open && kernel.closes == closes0 + 1);
            opens0 = kernel.opens; closes0 = kernel.closes;
        }
        /* a lease's token needs the screen's size, and a window of the wrong size under a lease token is refused both ways */
        bad = w; bad.token = 0x77; bad.format = 16;
        {
            const unsigned lease_refusals = kernel.window_refusals;
            CHECK(!cm_device_open(kernel_call, 0, &bad) && kernel.opens == opens0 && !kernel.windowed && !kernel.open);
            CHECK(kernel.window_refusals == lease_refusals);       /* a lease's OPEN is not a window refusal: no second attempt that opens */
        }
        {
            const unsigned before = kernel.window_refusals;
            CHECK(!cm_device_probe(kernel_call, 0, &w) && kernel.queries == queries0);
            CHECK(kernel.window_refusals == before);               /* a capability context asks nothing of a window */
        }
        /* the kernel's own limit: not larger than the screen */
        bad = w; bad.width = WIDTH + 8;
        {
            const unsigned before = kernel.window_refusals;
            CHECK(!cm_device_open(kernel_call, 0, &bad) && kernel.opens == opens0 && !kernel.open);
            CHECK(kernel.window_refusals == before + 1);
        }
    }
    d = cm_device_open(kernel_call, 0, &w);
    CHECK(d && kernel.open && kernel.windowed && kernel.opens == opens0 + 1 && kernel.token == 0x21 && kernel.generation == 5);
    if (!d) { free(snapshot); return; }
    CHECK(ciuki_riva_drm_windowed());
    CHECK(cm_device_window_present(d) == 1 && !cm_device_lease_gamma(d) && cm_device_can_follow(d));
    CHECK(!cm_device_open(kernel_call, 0, &w));                    /* one session */
    /* a window has no alpha buffer: that context is the software's. Round 22: a single-buffered one is served (its front buffer is
     * the window's picture, the plane the kernel copies into the boxes) */
    CHECK(!cm_device_context(d, 0, 1, 8, 0));
    {
        struct cm_context *single = cm_device_context(d, 0, 0, 0, 0);
        CHECK(single);
        if (single) cm_destroy(single);
    }
    {
        struct cm_display disp = {.driver = CIUKI_RIVA_DRIVER_ID, .width = WIN_W, .height = WIN_H, .opaque = d, .double_buffer = 0};
        struct cm_context *single = cm_create(&disp, 0);
        CHECK(single);
        if (single) cm_destroy(single);
        disp.double_buffer = 1; disp.width = WIDTH; disp.height = HEIGHT;
        CHECK(!cm_create(&disp, 0));                               /* the screen's size is not this window's */
        disp.width = WIN_W; disp.height = WIN_H;
        {
            struct cm_context *x = cm_create(&disp, 0);
            CHECK(x);
            cm_destroy(x);
        }
    }
    c = cm_device_context(d, 0, 1, 0, 0);
    CHECK(c && bind_entries());
    if (!c) { cm_device_close(d); free(snapshot); return; }
    CHECK(cm_flipped(c) == 0 && cm_swap_control(c) == 0);
    CHECK(cm_device_present(d) < 0 && cm_device_present_plane(d, CIUKI_DRM_FRONT) < 0);
    CHECK(cm_make_current(c));
    /* the desktop has not published boxes yet: nothing is visible, the client still renders its picture */
    set_window(100, 50, 0, 0);
    draw_window_picture();
    CHECK(!cm_finish(c) && rejected_streams == 0 && !ciuki_riva_capture_error());
    {
        unsigned inside = back_window_checks();
        printf("module: window picture %u of %u pixels painted, nothing outside the window\n", inside, WIN_W * WIN_H);
        CHECK(inside >= WIN_W * WIN_H - 64u);
    }
    CHECK(!cm_swap(c));                                            /* no blit of the module: the kernel's present is the swap */
    CHECK(blits == blits0 && !kernel.present_windows);
    CHECK(!cm_device_present_window(d, CIUKI_DRM_FRONT, out) && out[0] == 0 && out[2] == WIN_W && out[3] == WIN_H);
    CHECK(screen_checks() == 0 && kernel.present_windows == 1);     /* nothing visible: nothing copied */
    /* the boxes arrive: two of them, the window partly covered */
    set_window(100, 50, 2, boxes);
    draw_window_picture();
    CHECK(!cm_swap(c));
    CHECK(!cm_device_present_window(d, CIUKI_DRM_BACK, out) && out[0] == 2 && out[1] == kernel.win.stamp &&
          out[2] == WIN_W && out[3] == WIN_H);
    {
        unsigned shown = screen_checks();
        printf("module: window present %u pixels in 2 boxes, %u blits, front plane outside the boxes untouched\n", shown, blits - blits0);
        CHECK(shown == 160u * 240u + 120u * 100u && blits == blits0 + 2);
    }
    /* every request after the first starts from a state the kernel forgot: the glue replays it, the verifier agrees */
    ciuki_riva_glue_stats(&glue);
    CHECK(glue.replayed_pairs >= 11 && rejected_streams == 0 && chip.dst2d == FRONT && chip.src2d == FRONT);
    CHECK(chip.cx1 == 0 && chip.cy1 == 0 && chip.cx2 == WIDTH && chip.cy2 == HEIGHT && kernel.handbacks >= 3);   /* the desktop's objects */
    /* A capture that is nearly full ends at a boundary between primitives. A point is drawn as a quad of two triangles whose
     * second one reuses two vertex slots the first loaded: a split between them would leave the second without its slots, the
     * kernel having forgotten them with everything else after the request. Four batches start the points at four different
     * alignments of that boundary (a triangle is 24 pairs, three slots of four). */
    for (unsigned k = 0; k < 4; ++k) {
        unsigned accepted = accepted_streams;
        draw_window_picture();
        for (unsigned i = 0; i < k; ++i) {
            begin(GL_TRIANGLES);
            color3f(1.0f, 1.0f, 1.0f); vertex3f(10.0f + i, 10.0f, 0.0f);
            vertex3f(60.0f + i, 10.0f, 0.0f); vertex3f(30.0f + i, 50.0f, 0.0f);
            end();
        }
        point_size(3.0f);
        begin(GL_POINTS);
        for (unsigned i = 0; i < 400; ++i) {
            color3f((float)(i % 7) / 7.0f, 1.0f, 0.5f);
            vertex3f(8.0f + (float)(i % 38) * 8.0f, 8.0f + (float)(i / 38) * 20.0f, 0.0f);
        }
        end();
        CHECK(!cm_swap(c) && rejected_streams == 0 && !ciuki_riva_capture_error());
        CHECK(accepted_streams >= accepted + 3);                   /* the points alone did not fit one capture */
    }
    CHECK(!cm_device_present_window(d, CIUKI_DRM_FRONT, out) && out[0] == 2);
    CHECK(screen_checks() == 160u * 240u + 120u * 100u);
    /* the desktop draws with its own 2D engine between two requests and moves the window: the client changes nothing */
    paint_desktop();                                               /* the old place is the desktop's again */
    desktop_patch();
    set_window(300, 100, 2, moved);
    streams = accepted_streams;
    draw_window_picture();
    CHECK(!cm_swap(c) && accepted_streams > streams && rejected_streams == 0);
    CHECK(!cm_device_present_window(d, CIUKI_DRM_FRONT, out) && out[0] == 2);
    CHECK(screen_checks() == 160u * 240u + 120u * 100u);
    CHECK(*screen_pixel(10, 10) == 0x1111u && *screen_pixel(110, 60) == SENTINEL);   /* the desktop's pixels are not the client's */
    /* the window is hidden again: the requests still run, the present copies nothing */
    set_window(300, 100, 0, 0);
    memcpy(snapshot, vram + FRONT, snapshot_bytes);
    draw_window_picture();
    CHECK(!cm_swap(c) && !cm_device_present_window(d, CIUKI_DRM_FRONT, out) && out[0] == 0);
    CHECK(!memcmp(snapshot, vram + FRONT, snapshot_bytes));
    /* Round 22: the FRONT buffer of a window is the window's picture, not the screen plane (riva_wire.c layout_of: the layout names the
     * back plane for it), so glDrawBuffer(GL_FRONT) is an ordinary draw into the plane the kernel copies into the boxes: the stream
     * is verified, the desktop's pixels around are never written, and the present (opengl32 presents a front-buffer flush through
     * the same PRESENT_WINDOW) shows the picture. Before round 22 such a stream wrote the screen plane at drawable coordinates, was
     * refused whole by the kernel and the program lost the draw. */
    {
        unsigned rejected = rejected_streams;
        set_window(100, 50, 2, boxes);
        paint_desktop();
        desktop_patch();
        memcpy(snapshot, vram + FRONT, snapshot_bytes);
        memset(vram + layout.back, 0, layout.texture - layout.back);
        draw_buffer(GL_FRONT);
        draw_window_picture();
        CHECK(!cm_finish(c));
        CHECK(rejected_streams == rejected && !ciuki_riva_capture_error());
        CHECK(!memcmp(snapshot, vram + FRONT, snapshot_bytes));       /* nothing reached the screen before the present */
        CHECK(back_window_checks() >= WIN_W * WIN_H - 64u);           /* the picture is in the window's plane */
        CHECK(!cm_device_present_window(d, CIUKI_DRM_FRONT, out) && out[0] == 2);
        CHECK(screen_checks() == 160u * 240u + 120u * 100u);          /* and the present showed it in the boxes */
        draw_buffer(GL_BACK);
        draw_window_picture();
        CHECK(!cm_swap(c));
        CHECK(!cm_device_present_window(d, CIUKI_DRM_FRONT, out) && out[0] == 2);
        CHECK(screen_checks() == 160u * 240u + 120u * 100u);
    }
    /* a single-buffered context draws that same picture by default (its draw buffer is the front buffer) and its flush is the frame */
    {
        struct cm_context *one = cm_device_context(d, 0, 0, 0, 0);
        CHECK(one);
        if (one) {
            unsigned rejected = rejected_streams;
            memset(vram + layout.back, 0, layout.texture - layout.back);
            paint_desktop();
            desktop_patch();
            CHECK(cm_make_current(one));
            draw_window_picture();
            CHECK(!cm_swap(one));                                  /* a single-buffered swap finishes */
            CHECK(rejected_streams == rejected && !ciuki_riva_capture_error() && back_window_checks() >= WIN_W * WIN_H - 64u);
            CHECK(!cm_device_present_window(d, CIUKI_DRM_FRONT, out) && out[0] == 2);
            CHECK(screen_checks() == 160u * 240u + 120u * 100u);
            CHECK(*screen_pixel(10, 10) == 0x1111u);               /* the desktop's own pixels are untouched */
            cm_destroy(one);
        }
        CHECK(cm_make_current(c));
    }
    /* A software fallback (the stencil test) writes the back plane through the checked pixel, rows the client library holds in
     * its shadow: they reach the card before the kernel copies the plane, even when no stream follows them (the swap drains). */
    {
        struct cm_context *s = cm_device_context(d, 0, 1, 0, 8);
        unsigned inside;
        CHECK(s);
        if (s) {
            memset(vram + layout.back, 0, layout.texture - layout.back);
            paint_desktop();
            desktop_patch();
            CHECK(cm_make_current(s));
            clear_color(0.0f, 0.0f, 0.0f, 0.0f);
            clear_stencil(0);
            clear(GL_COLOR_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
            enable(GL_STENCIL_TEST);
            stencil_func(GL_ALWAYS, 1, 0xff);
            stencil_op(GL_KEEP, GL_KEEP, GL_INCR);
            matrix_mode(GL_PROJECTION);
            load_identity();
            ortho(0.0, WIN_W, 0.0, WIN_H, -1.0, 1.0);
            matrix_mode(GL_MODELVIEW);
            load_identity();
            begin(GL_TRIANGLES);
            color3f(1.0f, 1.0f, 1.0f); vertex3f(20.0f, 20.0f, 0.0f);
            vertex3f(220.0f, 40.0f, 0.0f); vertex3f(100.0f, 200.0f, 0.0f);
            end();
            CHECK(!cm_swap(s) && get_error() == 0);
            inside = back_window_checks();
            printf("module: window software fallback, back plane coverage %u (analytic 17200)\n", inside);
            CHECK(inside > 17200u - 600u && inside < 17200u + 600u);
            CHECK(!cm_device_present_window(d, CIUKI_DRM_FRONT, out) && out[0] == 2);
            CHECK(screen_checks() > 0);
            /* the same fallback drawing the FRONT buffer: round 22, the front buffer is the window's picture, so its CPU pixels are
             * the back plane's (one shadow, no screen plane transfer is asked) and the present shows them */
            {
                unsigned refusals = kernel.front_transfer_refusals;
                memcpy(snapshot, vram + FRONT, snapshot_bytes);
                draw_buffer(GL_FRONT);
                begin(GL_TRIANGLES);
                vertex3f(30.0f, 30.0f, 0.0f); vertex3f(230.0f, 50.0f, 0.0f); vertex3f(110.0f, 210.0f, 0.0f);
                end();
                CHECK(!cm_finish(s));
                CHECK(kernel.front_transfer_refusals == refusals && !ciuki_riva_capture_error());
                CHECK(!memcmp(snapshot, vram + FRONT, snapshot_bytes));   /* not shown before the present */
                CHECK(!cm_device_present_window(d, CIUKI_DRM_FRONT, out) && out[0] == 2);
                CHECK(screen_checks() > 0);
                draw_buffer(GL_BACK);
            }
            disable(GL_STENCIL_TEST);
            cm_destroy(s);
        }
        CHECK(cm_make_current(c));
    }
    /* the lease of the drawable ends (a mode change, the program deactivated): the first refused request marks the device
     * lost and discards; the next generation is followed with a new OPEN, the client's texture heap is replayed and the
     * same picture appears. The desktop's pixels survive the revoke. */
    {
        static unsigned char before[WIN_W * WIN_H * 2];
        struct ciuki_w32_render3d_args next = w;
        next.generation = 6;
        draw_window_picture();
        CHECK(!cm_swap(c));
        for (unsigned y = 0; y < WIN_H; ++y) memcpy(before + (size_t)y * WIN_W * 2, back_pixel(0, y), WIN_W * 2);
        memcpy(snapshot, vram + FRONT, snapshot_bytes);
        kernel_revoke();
        CHECK(!kernel.open && !memcmp(snapshot, vram + FRONT, snapshot_bytes));
        CHECK(cm_device_follow(d, &w) == 1);                       /* nothing refused yet */
        draw_window_picture();
        CHECK(!cm_swap(c));                                        /* discarded */
        cm_device_state(d, &st);
        CHECK(st.lost == 1 && st.rebinds == 0);
        CHECK(!cm_device_present_window(d, CIUKI_DRM_FRONT, out) && out[0] == 0);   /* lost: dropped, with no error */
        CHECK(cm_device_follow(d, &w) == 0);
        {
            unsigned opens = kernel.opens;
            CHECK(cm_device_follow(d, &next) == 2 && kernel.opens == opens + 1 && kernel.windowed);
        }
        cm_device_state(d, &st);
        CHECK(!st.lost && st.rebinds == 1 && st.generation == 6 && kernel.generation == 6);
        CHECK(ciuki_riva_drm_windowed());
        draw_window_picture();
        CHECK(!cm_swap(c));
        CHECK(!cm_device_present_window(d, CIUKI_DRM_FRONT, out) && out[0] == 2);
        for (unsigned y = 0; y < WIN_H; ++y) CHECK(!memcmp(before + (size_t)y * WIN_W * 2, back_pixel(0, y), WIN_W * 2));
        CHECK(screen_checks() == 160u * 240u + 120u * 100u);
        printf("module: window follow after a revoke, %llu bytes replayed, the picture is the same\n",
               (unsigned long long)st.replayed_bytes);
        /* another size of window or another layout is not this device's */
        {
            struct ciuki_w32_render3d_args odd = next;
            unsigned opens = kernel.opens;
            odd.width = 160;
            CHECK(cm_device_follow(d, &odd) == -1 && kernel.opens == opens);
        }
    }
    cm_destroy(c);
    cm_device_close(d);
    CHECK(!kernel.open && !kernel.windowed && kernel.closes == closes0 + 1 && kernel.window_quarantines == 0);
    /* the device is single-session per process: a lease session can follow a window's */
    {
        struct ciuki_w32_render3d_args l = lease(0x77, 9);
        struct cm_device *second = cm_device_open(kernel_call, 0, &l);
        CHECK(second && kernel.open && !kernel.windowed && !ciuki_riva_drm_windowed());
        if (second) {
            struct cm_context *n = cm_device_context(second, 0, 1, 0, 0);
            CHECK(n && cm_flipped(n) == 1);
            cm_destroy(n);
            CHECK(cm_device_present_window(second, CIUKI_DRM_FRONT, out) < 0);
            cm_device_close(second);
        }
    }
    free(snapshot);
}

int main(int argc, char **argv)
{
    const char *which = argc > 1 ? argv[1] : "all";
    bring_up();
    cm_platform_initialize();
    if (!strcmp(which, "all") || !strcmp(which, "probe")) scenario_probe();
    if (!strcmp(which, "all") || !strcmp(which, "proc")) scenario_proc_table();
    if (!strcmp(which, "all") || !strcmp(which, "render")) scenario_render();
    if (!strcmp(which, "all") || !strcmp(which, "stencil")) scenario_stencil();
    if (!strcmp(which, "all") || !strcmp(which, "rebind")) scenario_rebind();
    if (!strcmp(which, "all") || !strcmp(which, "window")) scenario_window();
    printf("riva-module %s: %s\n", which, failures ? "FAIL" : "PASS");
    return failures ? 1 : 0;
}
