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
#include "renderbuffer.h"
#include "GL/gl.h"
#include "i740_context.h"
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

static int submit(void *ctx, const uint32_t *w, unsigned n)
{
    (void)ctx;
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
static int upload(void *ctx, uint32_t off, const void *bytes, unsigned n)
{
    (void)ctx;
    if (off > TEXBYTES || n > TEXBYTES - off) return -14;
    memcpy(texmem + off, bytes, n);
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
    target = (struct i740_target){ W, H, PITCH, bind.front, bind.back, bind.depth, TEXBUS, TEXBYTES };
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
static void compare_with_software(void (*scene)(void), uint32_t hw_base, const char *name)
{
    struct dd_function_table f;
    GLvisual *v8 = _mesa_create_visual(GL_TRUE, GL_TRUE, GL_FALSE, 8, 8, 8, 0, 0, 16, 0, 0, 0, 0, 0, 1);
    _mesa_init_driver_functions(&f);
    f.UpdateState = sw_update;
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
