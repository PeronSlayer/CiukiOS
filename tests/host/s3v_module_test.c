/* SPDX-License-Identifier: MIT
 * fx-gpuhist round 20: the ViRGE GL module (sdk/mesa-historical/s3v_module.c) with the ORIGINAL Mesa 6.5.3 s3v
 * client behind it (X-less loader s3v_gl.c, client library s3v_session.c, the whole matching core), driven through
 * the cm_* boundary opengl32 uses, against a model of the kernel's DRM frontend (src/kernel/drivers/video/
 * s3virge/s3v_3d_drm.c) built from the REAL kernel owner of the ViRGE session: the partition planner, the pins,
 * the D5 verifier (DB019-B grammar) and the kernel's own swap stream. Every SUBMIT is verified by the real
 * verifier on exactly the staged copy the client uploaded; a refused stream fails the scenario. The "chip" is a
 * VRAM array: UPLOAD/READ move bytes, the swap executes the BitBLT the real swap composer made (back plane to
 * the screen plane inside the boxes). Triangle rasterization is not modelled (the host model cannot show exact
 * chip pixels): the CPU-written planes (glClear through the original span routines, which run on the RAM shadow)
 * and the textures are the pixel evidence, the stream grammar the hardware-path evidence.
 * One scenario per process: argv[1]. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stddef.h>
#include "device.h"
#include "../../src/kernel/drivers/video/historical/s3v_3d_owner.h"

#include "s3v_kernel_model.h"

/* ---- GL through opengl32's own door: cm_get_proc -------------------------------------------------------------- */
typedef void (*fn_u)(unsigned);
typedef void (*fn_ffff)(float, float, float, float);
typedef void (*fn_fff)(float, float, float);
typedef void (*fn_ff)(float, float);
typedef void (*fn_v)(void);
typedef void (*fn_tex)(unsigned, int, int, int, int, int, unsigned, unsigned, const void *);
typedef void (*fn_i)(unsigned, unsigned);
typedef void (*fn_iii)(unsigned, unsigned, int);
typedef void (*fn_gen)(int, unsigned *);
typedef unsigned (*fn_err)(void);
typedef void (*fn_d)(double);
typedef void (*fn_b)(unsigned char);
typedef void (*fn_iiii)(int, int, int, int);
typedef void (*fn_read)(int, int, int, int, unsigned, unsigned, void *);
typedef void (*fn_mask)(unsigned char, unsigned char, unsigned char, unsigned char);
#define GLP(type, name) ((type)cm_get_proc(name))
#define GL_COLOR_BUFFER_BIT 0x4000u
#define GL_DEPTH_BUFFER_BIT 0x100u
#define GL_TRIANGLES 4u
#define GL_TEXTURE_2D 0x0DE1u
#define GL_RGB 0x1907u
#define GL_UNSIGNED_BYTE 0x1401u
#define GL_DEPTH_TEST 0x0B71u
#define GL_TEXTURE_MIN_FILTER 0x2801u
#define GL_TEXTURE_MAG_FILTER 0x2800u
#define GL_LINEAR 0x2601u
#define GL_NEAREST 0x2600u
#define GL_SCISSOR_TEST 0x0C11u

static struct cm_context *open_context(const struct ciuki_w32_render3d_args *r, struct cm_device **dev, int dbl)
{
    struct cm_context *c;
    *dev = cm_device_open(exchange, NULL, r);
    if (!*dev) return NULL;
    c = cm_device_context(*dev, NULL, dbl, 0, 0);
    if (!c) return NULL;
    CHECK(cm_make_current(c));
    return c;
}

static void triangle(float x0, float y0, float x1, float y1, float x2, float y2)
{
    GLP(fn_u, "glBegin")(GL_TRIANGLES);
    GLP(fn_fff, "glColor3f")(1, 0, 0); GLP(fn_ff, "glVertex2f")(x0, y0);
    GLP(fn_fff, "glColor3f")(0, 1, 0); GLP(fn_ff, "glVertex2f")(x1, y1);
    GLP(fn_fff, "glColor3f")(0, 0, 1); GLP(fn_ff, "glVertex2f")(x2, y2);
    GLP(fn_v, "glEnd")();
}

static void scenario_proc(void)
{
    static const char *names[] = {"glClear", "glClearColor", "glBegin", "glEnd", "glVertex2f", "glColor3f",
        "glTexImage2D", "glBindTexture", "glGenTextures", "glEnable", "glFinish", "glFlush", "glGetError",
        "glViewport", "glTexParameteri", "glDrawArrays", "glReadPixels", "glMatrixMode", "glLoadIdentity"};
    for (unsigned i = 0; i < sizeof(names) / sizeof(names[0]); ++i) CHECK(cm_get_proc(names[i]) != NULL);
    CHECK(cm_get_proc("wglFoo") == NULL && cm_get_proc(NULL) == NULL && cm_get_proc("g") == NULL);
    printf("module: proc table resolved through the original glapi\n");
}

static void scenario_render(void)
{
    struct ciuki_w32_render3d_args r = lease_request(LEASE_TOKEN, SCREEN_W, SCREEN_H, 16);
    struct cm_device *d;
    struct cm_context *c;
    struct cm_cost cost;
    unsigned short back_clear, front;
    model_reset(0);
    c = open_context(&r, &d, 1);
    CHECK(d && c);
    if (!c) return;
    CHECK(!cm_device_window_present(d) && !cm_flipped(NULL));
    CHECK(cm_flipped(c));                                   /* the kernel's swap showed the frame: no PRESENT */
    CHECK(cm_device_present(d) == 0);
    GLP(fn_ffff, "glClearColor")(1.0f, 0.0f, 0.0f, 0.0f);
    GLP(fn_u, "glClear")(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    /* round 21 (lead decision 4): glClear of the back and depth planes is the engine's 2D Rectangle Fill (DB019-B 15.4.4.2),
     * verified by the real D5 verifier and executed by the model's fill: both planes are painted by the hardware, and the CPU
     * read of a pixel flushes the stream and refreshes the plane (the shadow was stale) */
    CHECK(cm_finish(c) == 0);
    CHECK(k.fills == 2 && k.refused == 0 && k.fill_pixels == 2u * SCREEN_W * SCREEN_H);
    CHECK(pixel(k.owner.layout.back, 0, 0) == 0x7c00 && pixel(k.owner.layout.back, SCREEN_W - 1, SCREEN_H - 1) == 0x7c00 &&
          pixel(k.owner.layout.depth, 0, 0) == 0xffff && pixel(k.owner.layout.depth, SCREEN_W - 1, SCREEN_H - 1) == 0xffff);
    CHECK(pixel(0, 5, 5) == 0xa5a5);                         /* the screen plane is nobody's until the swap */
    {
        unsigned char rgb[3] = {0, 0, 0};
        GLP(fn_read, "glReadPixels")(5, 5, 1, 1, GL_RGB, GL_UNSIGNED_BYTE, rgb);
        CHECK(rgb[0] == 248 && rgb[1] == 0 && rgb[2] == 0);   /* the CPU sees what the engine wrote (5 bits of red: the 555 span's 0xf8) */
    }
    /* round 27 (lead decision 1): a scissored clear is the engine's fill too, as upstream s3vDDClear always clears through the 2D
     * engine: the scissor box (the cx/cy/cw/ch upstream computed and ignored) is the fills' hardware clip, so exactly the box is
     * painted, by the engine (no CPU span: the WineD3D harness forbids CPU clears), and every packet passes the real verifier.
     * A colour mask stays on the CPU path (the fill has no write mask); a depth-only clear is the depth fill alone. */
    {
        const unsigned fills = k.fills;
        unsigned pixels;
        struct cm_cost before, after;
        cm_get_cost(c, &before);
        pixels = k.fill_pixels;
        GLP(fn_ffff, "glClearColor")(0.0f, 1.0f, 0.0f, 0.0f);
        GLP(fn_d, "glClearDepth")(0.5);
        GLP(fn_u, "glEnable")(GL_SCISSOR_TEST);
        GLP(fn_iiii, "glScissor")(10, 10, 20, 20);
        GLP(fn_u, "glClear")(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        CHECK(cm_finish(c) == 0 && k.fills == fills + 2 && k.refused == 0 && k.fill_pixels - pixels == 2u * 20u * 20u);
        cm_get_cost(c, &after);
        CHECK(after.software_spans == before.software_spans);   /* no CPU span wrote the box */
        /* GL rows 10..29 are the engine's rows SCREEN_H - 30 .. SCREEN_H - 11, columns 10..29: the corners in, their neighbours out */
        CHECK(pixel(k.owner.layout.back, 15, SCREEN_H - 1 - 15) == 0x03e0 && pixel(k.owner.layout.back, 35, SCREEN_H - 1 - 15) == 0x7c00 &&
              pixel(k.owner.layout.back, 15, SCREEN_H - 1 - 35) == 0x7c00);
        CHECK(pixel(k.owner.layout.back, 10, SCREEN_H - 11) == 0x03e0 && pixel(k.owner.layout.back, 29, SCREEN_H - 30) == 0x03e0 &&
              pixel(k.owner.layout.back, 9, SCREEN_H - 11) == 0x7c00 && pixel(k.owner.layout.back, 30, SCREEN_H - 30) == 0x7c00 &&
              pixel(k.owner.layout.back, 10, SCREEN_H - 10) == 0x7c00 && pixel(k.owner.layout.back, 29, SCREEN_H - 31) == 0x7c00);
        CHECK(pixel(k.owner.layout.depth, 10, SCREEN_H - 11) == 0x7fff && pixel(k.owner.layout.depth, 29, SCREEN_H - 30) == 0x7fff &&
              pixel(k.owner.layout.depth, 9, SCREEN_H - 11) == 0xffff && pixel(k.owner.layout.depth, 30, SCREEN_H - 30) == 0xffff &&
              pixel(k.owner.layout.depth, 10, SCREEN_H - 10) == 0xffff && pixel(k.owner.layout.depth, 29, SCREEN_H - 31) == 0xffff);
        /* an empty box clears nothing and sends nothing to the engine or the CPU */
        GLP(fn_iiii, "glScissor")(10, 10, 0, 0);
        GLP(fn_u, "glClear")(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        CHECK(cm_finish(c) == 0 && k.fills == fills + 2 && k.refused == 0);
        cm_get_cost(c, &after);
        CHECK(after.software_spans == before.software_spans);
        GLP(fn_d, "glClearDepth")(1.0);
        GLP(fn_u, "glDisable")(GL_SCISSOR_TEST);
        GLP(fn_u, "glClear")(GL_DEPTH_BUFFER_BIT);
        CHECK(cm_finish(c) == 0 && k.fills == fills + 3 && pixel(k.owner.layout.depth, 10, SCREEN_H - 11) == 0xffff);
        k.fills = fills;                                          /* the counts below are relative to the scissor-less start */
        GLP(fn_mask, "glColorMask")(1, 1, 0, 1);
        GLP(fn_ffff, "glClearColor")(1.0f, 1.0f, 1.0f, 0.0f);
        GLP(fn_u, "glClear")(GL_COLOR_BUFFER_BIT);
        CHECK(cm_finish(c) == 0 && k.fills == fills);          /* a masked channel: the CPU's write mask, not the fill */
        GLP(fn_mask, "glColorMask")(1, 1, 1, 1);
        GLP(fn_d, "glClearDepth")(0.5);
        GLP(fn_u, "glClear")(GL_DEPTH_BUFFER_BIT);
        CHECK(cm_finish(c) == 0 && k.fills == fills + 1 && pixel(k.owner.layout.depth, 3, 3) == 0x7fff &&
              pixel(k.owner.layout.back, 3, 3) != 0xa5a5);     /* the depth fill alone: the colour plane is not repainted */
        GLP(fn_b, "glDepthMask")(0);                              /* a read-only depth buffer: Mesa's _mesa_Clear drops the depth bit itself (buffers.c), so no fill and no write */
        GLP(fn_d, "glClearDepth")(0.25);
        GLP(fn_u, "glClear")(GL_DEPTH_BUFFER_BIT);
        CHECK(cm_finish(c) == 0 && k.fills == fills + 1 && pixel(k.owner.layout.depth, 3, 3) == 0x7fff);
        GLP(fn_b, "glDepthMask")(1);
        /* back to the full clear the rest of the scenario expects */
        GLP(fn_d, "glClearDepth")(1.0);
        GLP(fn_ffff, "glClearColor")(1.0f, 0.0f, 0.0f, 0.0f);
        GLP(fn_u, "glClear")(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        CHECK(cm_finish(c) == 0 && k.fills == fills + 3 && pixel(k.owner.layout.back, 15, SCREEN_H - 1 - 15) == 0x7c00 &&
              pixel(k.owner.layout.depth, 3, 3) == 0xffff);
    }
    /* round 21: opengl32 makes the context current before every GL call, also between glBegin and glEnd (Mesa 6.5.3's
     * _mesa_make_current resizes the buffers and raises GL_INVALID_OPERATION there): the current context stays bound */
    GLP(fn_u, "glBegin")(GL_TRIANGLES);
    CHECK(cm_make_current(c) && cm_make_current(c));
    GLP(fn_v, "glEnd")();
    CHECK(GLP(fn_err, "glGetError")() == 0);
    /* hardware path: Gouraud triangles through the original DMA emitters, verified by the real D5 verifier */
    GLP(fn_u, "glEnable")(GL_DEPTH_TEST);
    triangle(-0.8f, -0.8f, 0.8f, -0.8f, 0.0f, 0.8f);
    triangle(-0.5f, -0.5f, 0.5f, -0.5f, 0.0f, 0.5f);
    CHECK(cm_finish(c) == 0);
    CHECK(k.submits >= 1 && k.refused == 0 && k.packets >= 2 && k.bad_index == 0);
    CHECK(GLP(fn_err, "glGetError")() == 0);
    CHECK(cm_swap(c) == 0);                                 /* CONTROL SWAP: the kernel's BitBLT */
    CHECK(k.swaps == 1);
    back_clear = pixel(k.owner.layout.back, 5, 5);
    front = pixel(0, 5, 5);
    CHECK(back_clear != 0xa5a5 && back_clear == front);     /* the CPU-cleared back plane reached the card and the screen */
    CHECK(pixel(0, SCREEN_W - 1, SCREEN_H - 1) == pixel(k.owner.layout.back, SCREEN_W - 1, SCREEN_H - 1));
    if (getenv("S3V_TRACE")) {
        int bits = -1;
        typedef void (*fn_geti)(unsigned, int *);
        GLP(fn_geti, "glGetIntegerv")(0x0D56 /* GL_DEPTH_BITS */, &bits);
        printf("depth bits %d, depth(7,7)=%04x back(5,5)=%04x\n", bits, pixel(k.owner.layout.depth, 7, 7), back_clear);
    }
    CHECK(pixel(k.owner.layout.depth, 7, 7) != 0xa5a5);     /* the depth clear reached the card too */
    /* round 26: DirectDraw's Flip (WineD3D D3D7) is PRESENT_PLANE: BACK is the kernel's swap, FRONT copies nothing */
    {
        const unsigned swaps = k.swaps;
        GLP(fn_ffff, "glClearColor")(0.0f, 0.0f, 1.0f, 0.0f);
        GLP(fn_u, "glClear")(GL_COLOR_BUFFER_BIT);
        CHECK(cm_finish(c) == 0 && pixel(k.owner.layout.back, 9, 9) == 0x001f && pixel(0, 9, 9) != 0x001f);
        CHECK(cm_device_present_plane(d, CIUKI_DRM_BACK) == 0 && k.plane_presents == 1 && k.swaps == swaps + 1);
        CHECK(pixel(0, 9, 9) == 0x001f && pixel(0, SCREEN_W - 1, SCREEN_H - 1) == 0x001f);
        CHECK(cm_device_present_plane(d, CIUKI_DRM_FRONT) == 0 && k.plane_presents == 2 && k.swaps == swaps + 1);
        CHECK(cm_device_present_plane(d, 9) == E_INVAL && k.plane_presents == 2);
        /* round 27: a failed presentation fails that request only, as sdk/mesa/device.c returns it: no sticky session error
         * (cm_get_cost's error would make opengl32 raise GL_INVALID_OPERATION after every later GL call), and the next
         * presentation and drawing work */
        k.fail_present = 1;
        CHECK(cm_device_present_plane(d, CIUKI_DRM_BACK) == -5 && k.swaps == swaps + 1);
        cm_get_cost(c, &cost);
        CHECK(cost.error == 0);
        CHECK(cm_device_present_plane(d, CIUKI_DRM_BACK) == 0 && k.swaps == swaps + 2);
        CHECK(GLP(fn_err, "glGetError")() == 0);
    }
    cm_get_cost(c, &cost);
    CHECK(cost.submissions == k.submits && cost.error == 0 && cost.upload_bytes > 0);
    /* textured triangle: the original uploader writes the heap shadow; the diff reaches the kernel's heap */
    {
        unsigned char texels[64 * 64 * 3];
        unsigned name = 0, before = k.uploads;
        for (unsigned i = 0; i < sizeof texels; ++i) texels[i] = (unsigned char)(i * 7u + 3u);
        GLP(fn_gen, "glGenTextures")(1, &name);
        GLP(fn_i, "glBindTexture")(GL_TEXTURE_2D, name);
        GLP(fn_tex, "glTexImage2D")(GL_TEXTURE_2D, 0, GL_RGB, 64, 64, 0, GL_RGB, GL_UNSIGNED_BYTE, texels);
        GLP(fn_iii, "glTexParameteri")(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        GLP(fn_iii, "glTexParameteri")(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        GLP(fn_u, "glEnable")(GL_TEXTURE_2D);
        triangle(-0.9f, -0.9f, 0.9f, -0.9f, 0.0f, 0.9f);
        CHECK(cm_finish(c) == 0);
        CHECK(k.refused == 0 && k.uploads > before);
        {
            unsigned nonzero = 0, first = 0;
            for (unsigned i = 0; i < k.owner.layout.texture_bytes; ++i)
                if (k.vram[k.owner.layout.texture + i] != 0xa5 && !nonzero++) first = i;
            if (getenv("S3V_TRACE")) printf("texture heap at %x size %x: %u bytes changed, first at %x; depth(7,7)=%04x\n",
                k.owner.layout.texture, k.owner.layout.texture_bytes, nonzero, first, pixel(k.owner.layout.depth, 7, 7));
            CHECK(nonzero > 0);
        }
    }
    cm_destroy(c);
    cm_device_close(d);
    CHECK(k.closed_count == 1 && !k.open);
    printf("module: ViRGE hardware frame verified (%u streams, %u packets), kernel swap executed, planes coherent\n",
           k.submits, k.packets);
}

/* Round 22 (lead decision 4): a single-buffered context on a lease draws on the screen plane (the lease's own pixels) and its
 * glClear is the engine's 2D Rectangle Fill of that plane too. The front branch of s3vUpdateClipping programmed a height of
 * h - 1 lines (upstream (x1 << 16) | y1), which left the last row uncleared; with the patch the fill is W - 1 and H as the
 * databook states, the whole plane is painted by the engine, and every packet passes the real verifier (k.refused == 0). */
static void scenario_front(void)
{
    struct ciuki_w32_render3d_args r = lease_request(LEASE_TOKEN, SCREEN_W, SCREEN_H, 16);
    struct cm_device *d;
    struct cm_context *c;
    model_reset(0);
    c = open_context(&r, &d, 0);
    CHECK(d && c);
    if (!c) return;
    GLP(fn_ffff, "glClearColor")(0.0f, 0.0f, 1.0f, 0.0f);
    GLP(fn_u, "glClear")(GL_COLOR_BUFFER_BIT);
    CHECK(cm_finish(c) == 0);
    CHECK(k.fills == 1 && k.refused == 0 && k.fill_pixels == SCREEN_W * SCREEN_H);
    CHECK(pixel(0, 0, 0) == 0x001f && pixel(0, SCREEN_W - 1, 0) == 0x001f && pixel(0, 0, SCREEN_H - 1) == 0x001f &&
          pixel(0, SCREEN_W - 1, SCREEN_H - 1) == 0x001f);     /* the last row and column too (upstream stopped a line short) */
    CHECK(pixel(k.owner.layout.back, 5, 5) == 0xa5a5);          /* nothing else was written */
    {
        unsigned char rgb[3] = {0, 0, 0};
        GLP(fn_read, "glReadPixels")(7, SCREEN_H - 1, 1, 1, GL_RGB, GL_UNSIGNED_BYTE, rgb);
        CHECK(rgb[0] == 0 && rgb[1] == 0 && rgb[2] == 248);     /* the CPU sees the engine's last row */
    }
    /* round 27: a scissored clear of the screen plane is the engine's fill cut by the box (screen coordinates: the front
     * branch's clip is relative to the screen); a masked channel stays on the CPU */
    {
        const unsigned fills = k.fills, pixels = k.fill_pixels;
        GLP(fn_ffff, "glClearColor")(1.0f, 0.0f, 0.0f, 0.0f);
        GLP(fn_u, "glEnable")(GL_SCISSOR_TEST);
        GLP(fn_iiii, "glScissor")(10, 10, 20, 20);
        GLP(fn_u, "glClear")(GL_COLOR_BUFFER_BIT);
        CHECK(cm_finish(c) == 0 && k.fills == fills + 1 && k.refused == 0 && k.fill_pixels - pixels == 400u);
        CHECK(pixel(0, 10, SCREEN_H - 11) == 0x7c00 && pixel(0, 29, SCREEN_H - 30) == 0x7c00 &&
              pixel(0, 9, SCREEN_H - 11) == 0x001f && pixel(0, 30, SCREEN_H - 30) == 0x001f &&
              pixel(0, 10, SCREEN_H - 10) == 0x001f && pixel(0, 29, SCREEN_H - 31) == 0x001f);
        k.fills = fills;
        GLP(fn_u, "glDisable")(GL_SCISSOR_TEST);
        GLP(fn_mask, "glColorMask")(1, 0, 1, 1);
        GLP(fn_u, "glClear")(GL_COLOR_BUFFER_BIT);
        CHECK(cm_finish(c) == 0 && k.fills == fills && k.refused == 0);
        GLP(fn_mask, "glColorMask")(1, 1, 1, 1);
        GLP(fn_u, "glClear")(GL_COLOR_BUFFER_BIT);
        CHECK(cm_finish(c) == 0 && k.fills == fills + 1 && pixel(0, 3, 3) == 0x7c00 && k.refused == 0);
    }
    cm_device_close(d);
    printf("module: single-buffered lease context cleared by the engine's rectangle fill, whole plane, verified\n");
}

static void scenario_window(void)
{
    struct ciuki_w32_render3d_args r = lease_request(WINDOW_TOKEN, 200, 150, 16);
    struct cm_device *d;
    struct cm_context *c;
    unsigned out[4] = {0, 0, 0, 0};
    model_reset(1);
    /* the plain OPEN is refused (a window drawable's client asks for the windowed session) and repeated */
    d = cm_device_open(exchange, NULL, &r);
    CHECK(d != NULL);
    if (!d) return;
    CHECK(cm_device_window_present(d) == 1);
    CHECK(cm_device_context(d, NULL, 0, 0, 0) == NULL);      /* single buffered: the front plane is the desktop's */
    c = cm_device_context(d, NULL, 1, 0, 0);
    CHECK(c != NULL && cm_make_current(c));
    if (!c) return;
    CHECK(!cm_flipped(c));
    CHECK(cm_device_present(d) == E_OPNOTSUPP);
    CHECK(cm_device_present_plane(d, CIUKI_DRM_BACK) == E_OPNOTSUPP && k.plane_presents == 0);   /* round 26: a window's is PRESENT_WINDOW */
    GLP(fn_ffff, "glClearColor")(0.0f, 1.0f, 0.0f, 0.0f);
    GLP(fn_u, "glClear")(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    triangle(-0.5f, -0.5f, 0.5f, -0.5f, 0.0f, 0.5f);
    {
        int e = cm_swap(c);
        if (e) printf("window cm_swap=%d submits=%u refused=%u\n", e, k.submits, k.refused);
        CHECK(e == 0);                                       /* flush and drain only: the present is the desktop's */
    }
    CHECK(k.swaps == 0 && k.refused == 0 && k.submits >= 1);
    /* round 21: the windowed client's glClear is the hardware's fill of its OWN planes, the window's size and no more (the
     * plane's other pixels are another window's or nobody's); the screen plane is untouched until the kernel's swap */
    CHECK(k.fills == 2 && k.fill_pixels == 2u * 200u * 150u);
    CHECK(pixel(k.owner.layout.back, 0, 0) == 0x03e0 && pixel(k.owner.layout.back, 199, 149) == 0x03e0 &&
          pixel(k.owner.layout.back, 200, 0) == 0xa5a5 && pixel(k.owner.layout.back, 0, 150) == 0xa5a5 &&
          pixel(k.owner.layout.depth, 199, 149) == 0xffff && pixel(k.owner.layout.depth, 200, 149) == 0xa5a5);
    CHECK(pixel(0, 100, 100) == 0xa5a5);
    /* the desktop's two boxes of the window; the sentinel everywhere else is the other windows' content */
    k.box_count = 2;
    k.boxes[0][0] = 100; k.boxes[0][1] = 100; k.boxes[0][2] = 160; k.boxes[0][3] = 130;
    k.boxes[1][0] = 100; k.boxes[1][1] = 130; k.boxes[1][2] = 140; k.boxes[1][3] = 150;
    memset(k.vram, 0xa5, (size_t)PITCH * SCREEN_H);
    CHECK(cm_device_present_window(d, CIUKI_DRM_BACK, out) == 0);
    CHECK(out[0] == 2 && k.swaps == 1);
    {
        unsigned short clear = pixel(k.owner.layout.back, 3, 3);
        if (getenv("S3V_TRACE")) printf("window clear=%04x p(100,100)=%04x p(159,129)=%04x p(100,149)=%04x p(139,149)=%04x\n",
            clear, pixel(0, 100, 100), pixel(0, 159, 129), pixel(0, 100, 149), pixel(0, 139, 149));
        if (getenv("S3V_TRACE")) printf("back p(3,3)=%04x p(100,100)=%04x p(199,149)=%04x p(200,150)=%04x row1 p(0,1)=%04x\n",
            pixel(k.owner.layout.back, 3, 3), pixel(k.owner.layout.back, 100, 100), pixel(k.owner.layout.back, 199, 149),
            pixel(k.owner.layout.back, 200, 150), pixel(k.owner.layout.back, 0, 1));
        CHECK(clear != 0xa5a5);
        CHECK(pixel(0, 100, 100) == clear && pixel(0, 159, 129) == clear && pixel(0, 100, 149) == clear &&
              pixel(0, 139, 149) == clear);
        CHECK(pixel(0, 99, 100) == 0xa5a5 && pixel(0, 160, 100) == 0xa5a5 && pixel(0, 140, 140) == 0xa5a5 &&
              pixel(0, 100, 150) == 0xa5a5 && pixel(0, 0, 0) == 0xa5a5);
    }
    CHECK(cm_device_present_window(d, 99, out) != 0);
    /* a kernel refusal of the screen plane to the CPU is the family's rule, not an error of the client */
    cm_destroy(c);
    cm_device_close(d);
    CHECK(k.closed_count == 1);
    printf("module: ViRGE windowed session: back plane drawn, swap composed by the kernel into the desktop's boxes only\n");
}

static void scenario_rebind(void)
{
    struct ciuki_w32_render3d_args r = lease_request(LEASE_TOKEN, SCREEN_W, SCREEN_H, 16), next;
    struct cm_device *d;
    struct cm_context *c;
    struct cm_device_status st;
    unsigned before;
    model_reset(0);
    c = open_context(&r, &d, 1);
    CHECK(d && c);
    if (!c) return;
    {
        unsigned char texels[64 * 64 * 3];
        unsigned name = 0;
        memset(texels, 0x5c, sizeof texels);
        GLP(fn_gen, "glGenTextures")(1, &name);
        GLP(fn_i, "glBindTexture")(GL_TEXTURE_2D, name);
        GLP(fn_tex, "glTexImage2D")(GL_TEXTURE_2D, 0, GL_RGB, 64, 64, 0, GL_RGB, GL_UNSIGNED_BYTE, texels);
        GLP(fn_iii, "glTexParameteri")(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        GLP(fn_iii, "glTexParameteri")(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        GLP(fn_u, "glEnable")(GL_TEXTURE_2D);
        triangle(-0.5f, -0.5f, 0.5f, -0.5f, 0.0f, 0.5f);
        CHECK(cm_finish(c) == 0 && k.refused == 0);
    }
    CHECK(cm_device_follow(d, &r) == 1);
    /* the kernel revokes the lease: the first lease-bound request is refused and the session is lost */
    k.revoked = 1;
    triangle(-0.5f, -0.5f, 0.5f, -0.5f, 0.0f, 0.5f);
    CHECK(cm_swap(c) == 0);                                  /* discarded, the program keeps running */
    cm_device_state(d, &st);
    CHECK(st.lost == 1);
    CHECK(cm_device_follow(d, &r) == 0);
    /* a new lease of the same mode */
    k.revoked = 0;
    k.closed_count = 0;
    k.open = 0;                                              /* the revoke ended the kernel's session */
    k.generation = 8;
    next = r;
    next.generation = 8;
    before = k.uploads;
    memset(k.vram + k.owner.layout.texture, 0xa5, 4096);
    {
        struct gpuhist_dri_physical p = physical();
        (void)p;
    }
    CHECK(cm_device_follow(d, &next) == 2);
    CHECK(k.uploads > before);                                /* the heap was replayed */
    cm_device_state(d, &st);
    CHECK(st.lost == 0 && st.rebinds == 1 && st.replayed_bytes >= k.owner.layout.texture_bytes);
    {
        unsigned nonzero = 0;
        for (unsigned i = 0; i < 65536; ++i) nonzero += k.vram[k.owner.layout.texture + i] != 0xa5;
        CHECK(nonzero > 0);                                  /* the texels of the old session are the new one's */
    }
    triangle(-0.5f, -0.5f, 0.5f, -0.5f, 0.0f, 0.5f);
    CHECK(cm_finish(c) == 0 && k.refused == 0);
    CHECK(cm_swap(c) == 0 && k.swaps == 1);
    cm_destroy(c);
    cm_device_close(d);
    printf("module: ViRGE lease revoked and followed: session lost, new session replayed, drawing resumed\n");
}

static void scenario_probe(void)
{
    struct ciuki_w32_render3d_args r = lease_request(LEASE_TOKEN, SCREEN_W, SCREEN_H, 16);
    struct cm_device *d;
    struct cm_context *c;
    model_reset(0);
    d = cm_device_probe(exchange, NULL, &r);
    CHECK(d != NULL);
    if (!d) return;
    CHECK(!k.open && !cm_device_can_follow(d));
    c = cm_device_context(d, NULL, 1, 0, 0);
    CHECK(c != NULL && cm_make_current(c));
    if (!c) return;
    triangle(-0.5f, -0.5f, 0.5f, -0.5f, 0.0f, 0.5f);
    CHECK(cm_finish(c) == 0);
    CHECK(cm_swap(c) != 0 && cm_device_present(d) != 0);
    CHECK(k.submits == 0 && k.uploads == 0 && !k.open);
    CHECK(cm_device_open(exchange, NULL, &r) == NULL);        /* a capability context excludes a rendering device */
    cm_destroy(c);
    cm_device_close(d);
    printf("module: capability context rendered nothing and sent nothing\n");
}

static void scenario_refuse(void)
{
    struct ciuki_w32_render3d_args r = lease_request(LEASE_TOKEN, SCREEN_W, SCREEN_H, 16), bad;
    struct cm_device *d;
    struct cm_context *c;
    model_reset(0);
    bad = r; bad.format = 32;               CHECK(cm_device_open(exchange, NULL, &bad) == NULL);
    bad = r; bad.levels = 24;               CHECK(cm_device_open(exchange, NULL, &bad) == NULL);
    bad = r; bad.width = 1601;              CHECK(cm_device_open(exchange, NULL, &bad) == NULL);
    bad = r; bad.width = 320;               CHECK(cm_device_open(exchange, NULL, &bad) == NULL);   /* the kernel: not the leased size */
    bad = r; bad.token = 9;                 CHECK(cm_device_open(exchange, NULL, &bad) == NULL);
    CHECK(!k.open && k.closed_count == 0);
    d = cm_device_open(exchange, NULL, &r);
    CHECK(d != NULL);
    if (!d) return;
    CHECK(cm_device_open(exchange, NULL, &r) == NULL);        /* one session per process */
    CHECK(cm_device_context(d, NULL, 1, 8, 0) == NULL);       /* no alpha buffer */
    CHECK(cm_device_context(d, NULL, 1, 0, 8) == NULL);       /* no stencil buffer */
    c = cm_device_context(d, NULL, 1, 0, 0);
    CHECK(c != NULL);
    CHECK(cm_device_context(d, NULL, 1, 0, 0) == NULL);       /* the staging buffers belong to the first context */
    cm_destroy(c);
    c = cm_device_context(d, NULL, 0, 0, 0);                  /* a single buffered context draws on the screen plane */
    CHECK(c != NULL && cm_make_current(c));
    CHECK(cm_device_context(NULL, NULL, 1, 0, 0) == NULL);
    cm_destroy(c);
    CHECK(cm_device_follow(d, &(struct ciuki_w32_render3d_args){.width = 320, .height = 200}) == -1);
    cm_device_close(d);
    cm_device_close(d);                                        /* a stale handle is ignored */
    CHECK(k.closed_count == 1);
    printf("module: ViRGE refusals (format, depth, size, alpha, stencil, second context, second session)\n");
}

/* Round 25 (addendum 2): glDrawElements through the shared Mesa 6.5.3 core under ASan and UBSan with every check fatal
 * (pointer-overflow included). Client-side indices of the three index types (tnl/t_draw.c bind_indices: NULL buffer
 * object) and indices in a bound element buffer object at offset 0 (main/api_validate.c: the offset branch) each draw the
 * triangle glBegin/glEnd draws: the same number of packets, every stream accepted by the real verifier, no GL error; an
 * element buffer too small for the count is refused with GL's own warning (Mesa 7.11.2's test) and draws nothing. */
typedef void (*fn_ptr)(int, unsigned, int, const void *);
typedef void (*fn_elements)(unsigned, int, unsigned, const void *);
typedef void (*fn_buffer)(unsigned, ptrdiff_t, const void *, unsigned);
typedef void (*fn_del)(int, const unsigned *);
static void scenario_elements(void)
{
    struct ciuki_w32_render3d_args r = lease_request(LEASE_TOKEN, SCREEN_W, SCREEN_H, 16);
    struct cm_device *d;
    struct cm_context *c;
    static const float xy[] = {-0.8f, -0.8f, 0.8f, -0.8f, 0.0f, 0.8f};
    static const unsigned char i8[] = {0, 1, 2};
    static const unsigned short i16[] = {0, 1, 2};
    static const unsigned i32[] = {0, 1, 2};
    unsigned packets, one, name = 0;
    model_reset(0);
    c = open_context(&r, &d, 1);
    CHECK(d && c);
    if (!c) return;
    GLP(fn_ffff, "glClearColor")(0.0f, 0.0f, 0.0f, 0.0f);
    GLP(fn_u, "glClear")(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    CHECK(cm_finish(c) == 0);
    packets = k.packets;
    triangle(xy[0], xy[1], xy[2], xy[3], xy[4], xy[5]);
    CHECK(cm_finish(c) == 0 && k.refused == 0);
    one = k.packets - packets;
    CHECK(one > 0);
    /* The same triangle again after the flush: the original client writes no state block (the primitive kind did not change,
     * restore_primitive stays), and the transport repeats the chip's state in front of it (s3v_transport.c, round 25): the stream
     * is accepted and has the same packets. Before round 25 the verifier refused it (a stream that draws begins with state). */
    packets = k.packets;
    triangle(xy[0], xy[1], xy[2], xy[3], xy[4], xy[5]);
    CHECK(cm_finish(c) == 0 && k.refused == 0 && k.packets - packets == one);
    /* A run longer than one 64 KiB DMA buffer (S3V_DMA_BUF_SZ, about 900 Gouraud triangles of 18 words): the original
     * DMAOUT_CHECK flushes in the middle of the run and the next buffer starts with triangles; every stream is accepted. */
    {
        const unsigned submits = k.submits;
        GLP(fn_u, "glBegin")(GL_TRIANGLES);
        for (unsigned n = 0; n < 2400; n++) {
            float o = (float)(n % 40) * 0.01f;
            GLP(fn_fff, "glColor3f")(1, 0, 0); GLP(fn_ff, "glVertex2f")(-0.5f + o, -0.5f);
            GLP(fn_fff, "glColor3f")(0, 1, 0); GLP(fn_ff, "glVertex2f")(0.0f + o, -0.5f);
            GLP(fn_fff, "glColor3f")(0, 0, 1); GLP(fn_ff, "glVertex2f")(-0.25f + o, 0.0f);
        }
        GLP(fn_v, "glEnd")();
        CHECK(cm_finish(c) == 0 && k.refused == 0 && k.submits >= submits + 3);
        CHECK(GLP(fn_err, "glGetError")() == 0);
    }
    GLP(fn_u, "glEnableClientState")(0x8074 /* GL_VERTEX_ARRAY */);
    GLP(fn_ptr, "glVertexPointer")(2, 0x1406 /* GL_FLOAT */, 0, xy);
    GLP(fn_fff, "glColor3f")(0, 1, 0);
    {
        static const struct { unsigned type; const void *indices; } client[] = {
            {GL_UNSIGNED_BYTE, i8}, {0x1403 /* GL_UNSIGNED_SHORT */, i16}, {0x1405 /* GL_UNSIGNED_INT */, i32}};
        for (unsigned n = 0; n < 3; n++) {
            packets = k.packets;
            GLP(fn_elements, "glDrawElements")(GL_TRIANGLES, 3, client[n].type, client[n].indices);
            CHECK(cm_finish(c) == 0 && k.refused == 0 && k.packets - packets == one);
            CHECK(GLP(fn_err, "glGetError")() == 0);
        }
    }
    /* Indexed lines after the triangles: the tnl path's s3vRasterPrimitive (s3v_tris.c) switches the engine to 3D LINE with a
     * command record and no new state block, so the state the chip holds is the triangle state block plus that command; the
     * transport repeats both (a line packet under the triangle command alone is refused by the verifier). Twice, each in a
     * stream of its own. */
    {
        static const unsigned char line[] = {0, 1};
        for (unsigned n = 0; n < 2; n++) {
            packets = k.packets;
            GLP(fn_elements, "glDrawElements")(1 /* GL_LINES */, 2, GL_UNSIGNED_BYTE, line);
            CHECK(cm_finish(c) == 0 && k.refused == 0 && k.packets > packets);
            CHECK(GLP(fn_err, "glGetError")() == 0);
        }
    }
    GLP(fn_gen, "glGenBuffersARB")(1, &name);
    GLP(fn_i, "glBindBufferARB")(0x8893 /* GL_ELEMENT_ARRAY_BUFFER */, name);
    GLP(fn_buffer, "glBufferDataARB")(0x8893, sizeof i16, i16, 0x88E4 /* GL_STATIC_DRAW */);
    CHECK(name && GLP(fn_err, "glGetError")() == 0);
    packets = k.packets;
    GLP(fn_elements, "glDrawElements")(GL_TRIANGLES, 3, 0x1403, (const void *)0);   /* offset 0 into the buffer */
    CHECK(cm_finish(c) == 0 && k.refused == 0 && k.packets - packets == one);
    packets = k.packets;
    GLP(fn_elements, "glDrawElements")(GL_TRIANGLES, 6, 0x1403, (const void *)0);   /* 12 bytes of a 6-byte buffer */
    CHECK(cm_finish(c) == 0 && k.refused == 0 && k.packets == packets);
    CHECK(GLP(fn_err, "glGetError")() == 0);
    GLP(fn_i, "glBindBufferARB")(0x8893, 0);
    GLP(fn_del, "glDeleteBuffersARB")(1, &name);
    GLP(fn_u, "glDisableClientState")(0x8074);
    CHECK(GLP(fn_err, "glGetError")() == 0);
    /* Round 26: a flush between a command record and the next state block. Mesa 6.5.3's s3vUpdateZMode (glDepthFunc,
     * S3V_NEW_DEPTH) changes vmesa->CMD and s3vDDUpdateHWState writes it as a command record (CMDCHANGE) without clearing
     * restore_primitive, so the next triangle has no state block: the stream is [state A][triangle][command B][triangle].
     * After cm_finish the next triangle starts a stream with nothing in front of it; the transport repeats the state block
     * AND the command record after it, so the chip's command register reads B at that triangle, exactly as it would have
     * without the repetition (the kernel model's register: the command in effect at each primitive). Repeating the state
     * block alone would draw it under A (the depth compare of before the glDepthFunc). */
    {
        GLP(fn_u, "glEnable")(GL_DEPTH_TEST);
        GLP(fn_u, "glDepthFunc")(0x0201 /* GL_LESS */);
        GLP(fn_ffff, "glClearColor")(0.0f, 0.0f, 0.0f, 0.0f);
        GLP(fn_u, "glClear")(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        CHECK(cm_finish(c) == 0);
        triangle(xy[0], xy[1], xy[2], xy[3], xy[4], xy[5]);
        GLP(fn_u, "glDepthFunc")(0x0207 /* GL_ALWAYS */);
        triangle(xy[0], xy[1], xy[2], xy[3], xy[4], xy[5]);
        CHECK(cm_finish(c) == 0 && k.refused == 0);
        const uint32_t under_a = k.first_prim_cmd, under_b = k.last_prim_cmd;
        CHECK(under_a != under_b && ((under_a >> 20) & 7u) != ((under_b >> 20) & 7u));   /* ZB COMP differs: the record was there */
        packets = k.packets;
        triangle(xy[0], xy[1], xy[2], xy[3], xy[4], xy[5]);
        CHECK(cm_finish(c) == 0 && k.refused == 0 && k.packets - packets == one + 1);    /* the repeated state, command, triangle */
        CHECK(k.first_prim_cmd == under_b && k.last_prim_cmd == under_b);
        if (k.first_prim_cmd != under_b)
            printf("command after the flush %08x, expected %08x (state block's %08x)\n", k.first_prim_cmd, under_b, under_a);
        GLP(fn_u, "glDepthFunc")(0x0201);
        GLP(fn_u, "glDisable")(GL_DEPTH_TEST);
        CHECK(GLP(fn_err, "glGetError")() == 0);
    }
    cm_destroy(c);
    cm_device_close(d);
    CHECK(k.closed_count == 1 && !k.open);
    printf("module: ViRGE glDrawElements (client ubyte/ushort/uint indices, element buffer at offset 0) as glBegin's "
           "triangle (%u packets each), indexed lines after them, short element buffer refused, no sanitizer exemption; state repeated at the head "
           "of a stream after a flush and across DMA buffers (2400 triangles), the command record after the state block repeated "
           "too (the chip's command register at the first triangle after the flush)\n", one);
}

/* ---- round 27 (round 26 addendum): successive contexts on one device ------------------------------------------------
 * The X-less loader keeps one DRI drawable; Mesa 6.5.3 keeps the visual and the draw/read buffers in that drawable's
 * framebuffer, made with the modes of the first context bound to it, and _mesa_make_current re-applies neither. Contexts
 * made one after another on one lease (opengl32 may destroy a context and create another of a different pixel format on
 * the same device) must each draw where GL says:
 *   A double buffered (GL_BACK: its clear is the engine's fill of the back plane, shown by the kernel's swap),
 *   B single buffered (GL_FRONT: its clear is the fill of the screen plane, shown at once, no swap),
 *   C double buffered after the single one (bound at all: a single-buffered drawable refuses it in check_compatible;
 *     GL_BACK; then glDrawBuffer(GL_FRONT)), and
 *   D double buffered after one that left GL_FRONT (GL_BACK again, as every new context starts).
 * The clears are the engine's verified fills (round 21-22), so the planes the model's chip painted are the evidence. */
#define GL_DRAW_BUFFER 0x0C01u
#define GL_READ_BUFFER 0x0C02u
#define GL_FRONT 0x0404u
#define GL_BACK 0x0405u
typedef void (*fn_uip)(unsigned, int *);
static int draw_buffer_is(unsigned want)
{
    int draw = 0, read = 0;
    GLP(fn_uip, "glGetIntegerv")(GL_DRAW_BUFFER, &draw);
    GLP(fn_uip, "glGetIntegerv")(GL_READ_BUFFER, &read);
    if ((unsigned)draw != want || (unsigned)read != want)
        printf("draw buffer 0x%x, read buffer 0x%x, want 0x%x\n", (unsigned)draw, (unsigned)read, want);
    return (unsigned)draw == want && (unsigned)read == want;
}
static void clear_to(float r, float g, float b)
{
    GLP(fn_ffff, "glClearColor")(r, g, b, 0.0f);
    GLP(fn_u, "glClear")(GL_COLOR_BUFFER_BIT);
}
static void scenario_contexts(void)
{
    struct ciuki_w32_render3d_args r = lease_request(LEASE_TOKEN, SCREEN_W, SCREEN_H, 16);
    struct cm_device *d;
    struct cm_context *c;
    unsigned swaps;
    model_reset(0);
    d = cm_device_open(exchange, NULL, &r);
    CHECK(d != NULL);
    if (!d) return;

    /* A: double buffered */
    c = cm_device_context(d, NULL, 1, 0, 0);
    CHECK(c && cm_make_current(c));
    if (!c) { cm_device_close(d); return; }
    CHECK(draw_buffer_is(GL_BACK));
    clear_to(0, 0, 1);
    CHECK(cm_finish(c) == 0 && pixel(k.owner.layout.back, 7, 7) == 0x001f && pixel(0, 7, 7) == 0xa5a5);
    CHECK(cm_swap(c) == 0 && k.swaps == 1 && pixel(0, 7, 7) == 0x001f);
    CHECK(GLP(fn_err, "glGetError")() == 0);
    cm_destroy(c);

    /* B: single buffered on the same device: its clear paints the screen plane, the back plane stays as A left it */
    swaps = k.swaps;
    c = cm_device_context(d, NULL, 0, 0, 0);
    CHECK(c && cm_make_current(c));
    if (!c) { cm_device_close(d); return; }
    CHECK(draw_buffer_is(GL_FRONT));
    clear_to(1, 0, 1);
    CHECK(cm_finish(c) == 0 && pixel(0, 7, 7) == 0x7c1f && pixel(0, SCREEN_W - 1, SCREEN_H - 1) == 0x7c1f &&
          pixel(k.owner.layout.back, 7, 7) == 0x001f);
    CHECK(cm_swap(c) == 0 && k.swaps == swaps);              /* a single-buffered SwapBuffers is a finish */
    CHECK(k.refused == 0 && GLP(fn_err, "glGetError")() == 0);
    cm_destroy(c);

    /* C: double buffered after the single-buffered one */
    c = cm_device_context(d, NULL, 1, 0, 0);
    CHECK(c != NULL);
    if (!c) { cm_device_close(d); return; }
    CHECK(cm_make_current(c));
    CHECK(draw_buffer_is(GL_BACK));
    clear_to(1, 1, 0);
    CHECK(cm_finish(c) == 0 && pixel(k.owner.layout.back, 7, 7) == 0x7fe0 && pixel(0, 7, 7) == 0x7c1f);
    CHECK(cm_swap(c) == 0 && pixel(0, 7, 7) == 0x7fe0);
    /* round 27: glDrawBuffer(GL_FRONT) on a double-buffered lease context moves the ENGINE to the screen plane (upstream's
     * s3vDDSetDrawBuffer only recorded drawOffset): the clear is the engine's fill of the screen, no CPU span, and a
     * triangle there is a verified stream on the screen plane; GL_BACK moves it back */
    {
        struct cm_cost before, after;
        const unsigned fills = k.fills, submits = k.submits;
        cm_get_cost(c, &before);
        GLP(fn_u, "glDrawBuffer")(GL_FRONT);
        GLP(fn_u, "glReadBuffer")(GL_FRONT);
        clear_to(0, 1, 0);
        CHECK(cm_finish(c) == 0 && pixel(0, 7, 7) == 0x03e0 && pixel(k.owner.layout.back, 7, 7) == 0x7fe0);
        CHECK(k.fills == fills + 1 && k.fill_pixels >= SCREEN_W * SCREEN_H);
        triangle(-0.5f, -0.5f, 0.5f, -0.5f, 0.0f, 0.5f);
        CHECK(cm_finish(c) == 0 && k.submits > submits && k.refused == 0);
        cm_get_cost(c, &after);
        CHECK(after.software_spans == before.software_spans);   /* the engine drew and cleared the front, not the CPU */
        /* front then back work with no finish between: the draw-buffer change sends the pending stream first, so each
         * stream names one surface (the verifier refuses a stream whose packets name two) */
        triangle(-0.5f, -0.5f, 0.5f, -0.5f, 0.0f, 0.5f);
        GLP(fn_u, "glDrawBuffer")(GL_BACK);
        clear_to(0, 1, 1);
        triangle(-0.5f, -0.5f, 0.5f, -0.5f, 0.0f, 0.5f);
        CHECK(cm_finish(c) == 0 && pixel(k.owner.layout.back, 7, 7) == 0x03ff && pixel(0, 7, 7) == 0x03e0 && k.fills == fills + 2);
        CHECK(k.refused == 0);
        GLP(fn_u, "glDrawBuffer")(GL_FRONT);
    }
    CHECK(k.refused == 0 && GLP(fn_err, "glGetError")() == 0);
    cm_destroy(c);

    /* D: double buffered after one that left GL_FRONT: GL_BACK, the screen untouched until the swap */
    c = cm_device_context(d, NULL, 1, 0, 0);
    CHECK(c && cm_make_current(c));
    if (!c) { cm_device_close(d); return; }
    CHECK(draw_buffer_is(GL_BACK));
    clear_to(1, 0, 0);
    CHECK(cm_finish(c) == 0 && pixel(k.owner.layout.back, 7, 7) == 0x7c00 && pixel(0, 7, 7) == 0x03e0);
    CHECK(cm_swap(c) == 0 && pixel(0, 7, 7) == 0x7c00);
    CHECK(k.refused == 0 && GLP(fn_err, "glGetError")() == 0);
    cm_destroy(c);
    cm_device_close(d);
    CHECK(k.closed_count == 1 && !k.open);
    printf("module: ViRGE successive contexts on one lease (double, single, double, double after GL_FRONT): each draws where "
           "GL says, its drawable collected with it\n");
}

/* Round 28 (lead decision a). A: the triangle the round 27 WineD3D D3D7 run sent (build/codex/r27/vdbg: the parked-device
 * frame's second triangle, as the original s3v_tritmp.h SET_XY/SET_DIR computed it) has its 02 edge left of the 12 edge
 * on all 239 rows while L/R = 0 says right to left: the real verifier refuses it, the client's check flags it, and the same
 * words with L/R = 1 pass both. Through GL, a sliver whose vertices 0 and 1 share X and one integer scanline (SET_DIR's
 * integer dy01 hides their 0.6 px height, tmp = 0, L/R = 0 while the 02 edge is 0.9 px left of the 12 edge) is dropped by
 * the client as the original setup drops a triangle with no whole scanline: no refused stream, no GL error, no triangle
 * packet, and the next triangle draws. C: a stream the kernel refuses (-EINVAL) fails that request only: glFinish answers
 * 0, cm_get_cost reports no error, glGetError GL_NO_ERROR, the session counts it, and the next stream (with the state block
 * restated at its head, which the real verifier requires) is accepted and draws. */
#include "../../src/kernel/drivers/video/historical/s3v_verify.h"
/* the client's own entries (s3v_session.h and s3v_transport.h; the session header's layout record has the owner's name) */
int gpuhist_s3v_edges_cross(int, int, int, int, int, int, unsigned);
int gpuhist_s3v_wire_error(void);
int gpuhist_s3v_wire_take_refusal(void);
static void scenario_crossed(void)
{
    static const uint32_t refused[18] = {0x2d4f0011u, 0, 0, 0, 0, 0x7f807f80u, 0x40007f80u, 0, 0, 0,
        0xffea9c41u, 0x13fd08a0u, 0x00000000u, 0x14000000u, 0xffea9c41u, 0x13f52360u, 0xefu, 0xefu};
    static const uint32_t first[18] = {0x2d4f0011u, 0, 0, 0, 0, 0x7f807f80u, 0x40007f80u, 0, 0, 0,
        0x00000000u, 0x0007e000u, 0x00000000u, 0x14000000u, 0xffea9c41u, 0x13f52360u, 0xefu, 0xefu};
    uint32_t flipped[18];
    const uint32_t *r = refused + 1;
    struct ciuki_w32_render3d_args a = lease_request(LEASE_TOKEN, SCREEN_W, SCREEN_H, 16);
    struct cm_device *d;
    struct cm_context *c;
    struct cm_cost cost;
    unsigned tris;
    /* the recorded words (Z registers zeroed: the standalone packet check admits no Z), on a 640x480 surface */
    CHECK(gpuhist_s3v_verify_triangle(refused, 18, SCREEN_W, SCREEN_H) == -22);
    CHECK(gpuhist_s3v_edges_cross((int)r[14], (int)r[13], (int)r[12], (int)r[11], (int)r[10], (int)r[9], r[16]) == 1);
    memcpy(flipped, refused, sizeof flipped);
    flipped[17] |= 0x80000000u;
    CHECK(gpuhist_s3v_verify_triangle(flipped, 18, SCREEN_W, SCREEN_H) == 0);
    CHECK(gpuhist_s3v_edges_cross((int)r[14], (int)r[13], (int)r[12], (int)r[11], (int)r[10], (int)r[9], flipped[17]) == 0);
    r = first + 1;
    CHECK(gpuhist_s3v_verify_triangle(first, 18, SCREEN_W, SCREEN_H) == 0);
    CHECK(gpuhist_s3v_edges_cross((int)r[14], (int)r[13], (int)r[12], (int)r[11], (int)r[10], (int)r[9], r[16]) == 0);

    model_reset(0);
    c = open_context(&a, &d, 1);
    CHECK(d && c);
    if (!c) return;
    GLP(fn_u, "glClear")(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    CHECK(cm_finish(c) == 0 && k.refused == 0);
    /* engine (s3v) coordinates y = 480 - window y: v0 (600, 400.8), v1 (600, 400.2), v2 (300, 200.5) */
    tris = k.triangles;
    triangle(600.0f / 320.0f - 1.0f, 79.2f / 240.0f - 1.0f, 600.0f / 320.0f - 1.0f, 79.8f / 240.0f - 1.0f,
             300.0f / 320.0f - 1.0f, 279.5f / 240.0f - 1.0f);
    CHECK(cm_finish(c) == 0 && k.refused == 0 && k.triangles == tris);
    CHECK(GLP(fn_err, "glGetError")() == 0);
    triangle(-0.5f, -0.5f, 0.5f, -0.5f, 0.0f, 0.5f);
    CHECK(cm_finish(c) == 0 && k.refused == 0 && k.triangles == tris + 1);
    /* C: the kernel refuses the next stream */
    k.refuse_submit = 1;
    tris = k.triangles;
    triangle(-0.5f, -0.5f, 0.5f, -0.5f, 0.0f, 0.5f);
    CHECK(cm_finish(c) == 0 && k.refused == 1 && k.triangles == tris);
    cm_get_cost(c, &cost);
    CHECK(cost.error == 0);
    CHECK(GLP(fn_err, "glGetError")() == 0);
    CHECK(gpuhist_s3v_wire_error() == 0 && gpuhist_s3v_wire_take_refusal() == 0);   /* taken by the transport */
    triangle(-0.5f, -0.5f, 0.5f, -0.5f, 0.0f, 0.5f);
    CHECK(cm_finish(c) == 0 && k.refused == 1 && k.triangles == tris + 1);
    /* a refused stream inside a swap: the swap still shows the frame, and the next frame draws */
    k.refuse_submit = 1;
    triangle(-0.5f, -0.5f, 0.5f, -0.5f, 0.0f, 0.5f);
    CHECK(cm_swap(c) == 0 && k.refused == 2 && k.swaps >= 1);
    triangle(-0.5f, -0.5f, 0.5f, -0.5f, 0.0f, 0.5f);
    CHECK(cm_finish(c) == 0 && k.refused == 2 && k.triangles == tris + 2);
    cm_get_cost(c, &cost);
    CHECK(cost.error == 0);
    cm_destroy(c);
    cm_device_close(d);
    printf("module: crossed setup dropped by the client (r27 words refused by the verifier, flagged by the check), "
           "refused streams fail alone (%u refused, triangles %u)\n", k.refused, k.triangles);
}

/* Round 28 (found by the sanitized WineD3D tier): the original s3vUploadTexLevel reads Mesa's copy of a level as GLubyte
 * components of its base format, so the driver's ChooseTextureFormat stores every internal format that way. WineD3D's
 * sized formats: GL_RGBA8 (the generic chooser stored rgba8888, one word with R in the high byte, and the converter took
 * A for R), GL_RGB5 and GL_RGB5_A1 (rgb565/argb1555, 2 bytes a texel: the converter read past the level, ASan). Each
 * 64x64 level reaches the kernel's heap as 4096 texels of the converter's own packing (DB019-B texel formats ARGB4444
 * for an alpha base, ARGB1555 otherwise), and no stream is refused. */
static unsigned heap_count(unsigned short value)
{
    unsigned n = 0;
    for (unsigned i = 0; i + 1 < k.owner.layout.texture_bytes; i += 2) {
        unsigned short v;
        memcpy(&v, k.vram + k.owner.layout.texture + i, 2);
        n += v == value;
    }
    return n;
}
static void scenario_texformats(void)
{
    static const struct { int internal; unsigned format; unsigned char c[4]; unsigned short want; } cases[] = {
        {0x8058 /* GL_RGBA8 */, 0x1908 /* GL_RGBA */, {0x10, 0x20, 0x30, 0xF0}, 0xf123},   /* 4444: A R G B */
        {0x8050 /* GL_RGB5 */, 0x1907 /* GL_RGB */, {0xF8, 0x80, 0x08, 0}, 0xfe01},         /* 555 + the opaque bit */
        {0x8057 /* GL_RGB5_A1 */, 0x1908, {0x40, 0x50, 0x60, 0x70}, 0x7456},
        {0x8051 /* GL_RGB8 */, 0x1907, {0x08, 0x80, 0xF8, 0}, 0x861f},
    };
    static unsigned char texels[64 * 64 * 4];
    struct ciuki_w32_render3d_args a = lease_request(LEASE_TOKEN, SCREEN_W, SCREEN_H, 16);
    struct cm_device *d;
    struct cm_context *c;
    struct cm_cost cost;
    model_reset(0);
    c = open_context(&a, &d, 1);
    CHECK(d && c);
    if (!c) return;
    for (unsigned n = 0; n < sizeof cases / sizeof cases[0]; ++n) {
        unsigned comps = cases[n].format == 0x1907u ? 3u : 4u, name = 0;
        for (unsigned i = 0; i < 64u * 64u; ++i) memcpy(texels + i * comps, cases[n].c, comps);
        CHECK(heap_count(cases[n].want) == 0);
        GLP(fn_gen, "glGenTextures")(1, &name);
        GLP(fn_i, "glBindTexture")(GL_TEXTURE_2D, name);
        GLP(fn_tex, "glTexImage2D")(GL_TEXTURE_2D, 0, cases[n].internal, 64, 64, 0, cases[n].format, GL_UNSIGNED_BYTE, texels);
        GLP(fn_iii, "glTexParameteri")(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        GLP(fn_iii, "glTexParameteri")(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        GLP(fn_u, "glEnable")(GL_TEXTURE_2D);
        triangle(-0.9f, -0.9f, 0.9f, -0.9f, 0.0f, 0.9f);
        CHECK(cm_finish(c) == 0 && k.refused == 0);
        CHECK(GLP(fn_err, "glGetError")() == 0);
        if (heap_count(cases[n].want) != 64u * 64u)
            printf("case %u: %u texels %04x in the heap\n", n, heap_count(cases[n].want), cases[n].want);
        CHECK(heap_count(cases[n].want) == 64u * 64u);
    }
    cm_get_cost(c, &cost);
    CHECK(cost.error == 0);
    cm_destroy(c);
    cm_device_close(d);
    printf("module: sized texture formats (RGBA8, RGB5, RGB5_A1, RGB8) stored as the original converter reads them, "
           "each 64x64 level in the heap as 4096 texels of its packing\n");
}

int main(int argc, char **argv)
{
    const char *name = argc > 1 ? argv[1] : "";
    cm_platform_initialize();
    if (!strcmp(name, "proc")) scenario_proc();
    else if (!strcmp(name, "render")) scenario_render();
    else if (!strcmp(name, "front")) scenario_front();
    else if (!strcmp(name, "window")) scenario_window();
    else if (!strcmp(name, "rebind")) scenario_rebind();
    else if (!strcmp(name, "probe")) scenario_probe();
    else if (!strcmp(name, "refuse")) scenario_refuse();
    else if (!strcmp(name, "elements")) scenario_elements();
    else if (!strcmp(name, "contexts")) scenario_contexts();
    else if (!strcmp(name, "crossed")) scenario_crossed();
    else if (!strcmp(name, "texformats")) scenario_texformats();
    else { printf("unknown scenario\n"); return 2; }
    cm_platform_shutdown();
    if (failures) { printf("s3v-module %s: FAIL (%d)\n", name, failures); return 1; }
    printf("s3v-module %s: PASS\n", name);
    return 0;
}
