/* SPDX-License-Identifier: MIT
 * fx-sis315 round 3: the WGL module path of ciukigl-sis315.dll on the host. GL programs go through
 * the module's boundary (sdk/mesa-historical/sis315_module.c cm_*), the DRI bootstrap
 * (sis315_dri.c, cm_driver 17) and the shared copied device (sdk/mesa/device.c), whose requests
 * reach this fake kernel: DRM QUERY/OPEN answer the layout the kernel frontend reports
 * (sis315_3d_gl.c drm_open: sis315_3d_plan, depth from the request), CONTROL SUBMIT goes through
 * the kernel owner (sis315_3d_owner.c: copy, verifier, executor) into the host chip model, IDLE
 * proves nothing more, UPLOAD/READ of the texture heap and of the planes (packed rows onto pitched
 * surfaces, as the kernel transfer), PRESENT copies the back buffer onto the front. Output: one
 * line per phase. fx-sis315win: a window drawable's device (the kernel's windowed session: the layout of
 * sis315_3d_plan_window, front == back, the scanout excluded) and its CIUKI_DRM_PRESENT_WINDOW, which the
 * kernel owner's sis315_3d_owner_present serves with a 2D copy executed here on the video memory; the
 * module's window path (sis315_dri.c: the front renderbuffer is the window's one picture) is checked on the
 * screen after each present. */
#include "glheader.h"
#include "context.h"
#include "GL/gl.h"
#include "device.h"
#include "ciuki_mesa.h"
#include "sis315_wire.h"
#include "sis315_emit.h"
#include "sis315_model.h"
#include "../../src/kernel/drivers/video/sis/sis315_3d_owner.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define W 160u
#define H 120u
#define VRAM (8u << 20)
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)

static uint8_t vram[VRAM];
static struct sis315_model model;
static struct sis315_3d_owner owner;
static struct sis315_3d_layout layout;
static unsigned cls, generation, opens, controls, idles, uploads, reads, writes, presents, closes, refusals;
/* fx-sis315win: the window drawable (its size, screen position and one visible box) on a W x H scanout at 0. */
#define WINW 96u
#define WINH 72u
#define WINX 40
#define WINY 30
static int windowed;
static unsigned window_presents, window_rects;
/* fx-chromefin part 15: an accelerator recovery stop retired the client (drm.c drm_close_excluded); until the next OPEN
 * every request of the old client answers EACCES, as drm.c drm_client_request and CLOSE answer when no client is open. */
static int retired;
static unsigned stops, refused_after_stop;
/* fx-chromefin part 16 (review r7 finding 5): drm.c's client rules. Every OPEN gives a fresh handle (drm.c handles never
 * repeat); a request other than QUERY/OPEN whose handle, token or generation is not the open client's answers EACCES
 * (drm_client_request, drm.c:547-550; CLOSE: drm.c:516-517), as with no client. wrong_handles counts those while a client
 * is open. pause_controls: the lease composes (display_present.c admission answers EAGAIN to a CONTROL). */
static unsigned next_handle = 76, live_handle, client_token, client_generation, wrong_handles, pause_controls, ages;

/* The queue is a word stream: records may straddle the executor's chunks, so the model runs on
 * what was queued when the idle proof is asked for. */
static uint32_t queued[SIS315_3D_MAX_WORDS + 4];
static unsigned queued_n;
static int k_queue(void *ctx, const uint32_t *w, unsigned n)
{
    (void)ctx;
    if (n > sizeof queued / 4u - queued_n) return -EIO;
    memcpy(queued + queued_n, w, n * 4u);
    queued_n += n;
    return 0;
}
static int k_idle(void *ctx)
{
    int e;
    (void)ctx;
    e = queued_n && sis315_model_run(&model, queued, queued_n) ? -EIO : 0;
    queued_n = 0;
    return e;
}
static int k_copy(void *ctx, void *dst, const void *src, unsigned bytes) { (void)ctx; memcpy(dst, src, bytes); return 0; }
static int k_reset(void *ctx) { (void)ctx; return 0; }
static int k_read(void *ctx, unsigned offset, unsigned bytes, uint32_t *v)
{
    (void)ctx;
    *v = 0;
    memcpy(v, vram + offset, bytes);
    return 0;
}
/* The DDX's plane copy (sis_engine.ddx_copy3d; its queue words: tests/host/sis_ddx_test.c), executed after the
 * queued 3D words, as the one queue orders them. */
static int k_blit(void *ctx, unsigned src, unsigned sp, unsigned dst, unsigned dp, unsigned bpp, const uint32_t (*r)[6],
                  unsigned n)
{
    (void)ctx;
    CHECK(!queued_n || !sis315_model_run(&model, queued, queued_n));
    queued_n = 0;
    for (unsigned i = 0; i < n; ++i, ++window_rects)
        for (unsigned j = 0; j < r[i][5]; ++j)
            memmove(vram + dst + (r[i][3] + j) * dp + r[i][2] * (bpp / 8u), vram + src + (r[i][1] + j) * sp + r[i][0] * (bpp / 8u),
                    r[i][4] * (bpp / 8u));
    return 0;
}
static void k_quarantine(void *ctx, const char *why)
{
    (void)ctx;
    fprintf(stderr, "quarantine %s (model: %s)\n", why, model.error ? model.error : "ok");
    exit(1);
}

static int wire(void *opaque, struct ciuki_w32_render3d_args *a, void *data)
{
    (void)opaque;
    if (retired && a->kind != CIUKI_DRM_QUERY && a->kind != CIUKI_DRM_OPEN) { refused_after_stop++; return -EACCES; }
    if (a->kind != CIUKI_DRM_QUERY && a->kind != CIUKI_DRM_OPEN &&
        (!live_handle || a->context != live_handle || a->token != client_token || a->generation != client_generation)) {
        if (live_handle) wrong_handles++;
        return -EACCES;
    }
    if (pause_controls && a->kind == CIUKI_DRM_CONTROL) { pause_controls--; return -EAGAIN; }
    switch (a->kind) {
    case CIUKI_DRM_AGES:   /* drm.c drm_ages: sis315_3d_gl.c's driver has no ages */
        ages++;
        return -EOPNOTSUPP;
    case CIUKI_DRM_QUERY: case CIUKI_DRM_OPEN: {
        struct ciuki_drm_info *i = data;
        unsigned depth = a->levels, ww = windowed ? WINW : W, wh = windowed ? WINH : H;
        if (a->bytes != sizeof(*i) || a->width != ww || a->height != wh || a->format != 32 ||
            (depth != 16 && depth != 24 && depth != 32))
            return -EOPNOTSUPP;
        if (windowed)   /* fx-sis315win: sis315_3d_gl.c drm_open's windowed session */
            CHECK(!sis315_3d_plan_window(cls, WINW, WINH, 32, depth == 16 ? 16 : 32, 0, W * 4u * H, 1u << 20, 4u << 20, VRAM,
                                         &layout));
        else
            CHECK(!sis315_3d_plan(cls, W, H, 32, depth == 16 ? 16 : 32, W * 4u, 0, 1u << 20, 4u << 20, VRAM, &layout));
        *i = (struct ciuki_drm_info){.version = CIUKI_DRM_VERSION, .driver = CM_SIS315_DRIVER_ID,
            .chipset = cls == 0x400 ? 0x0325u : 0x0330u, .generation = a->generation, .width = ww, .height = wh,
            .color_bits = 32, .depth_bits = depth, .heap_first = layout.back, .heap_bytes = layout.free_end - layout.back,
            .front = layout.front, .back = layout.back, .depth = layout.depth, .color_pitch = layout.pitch,
            .depth_pitch = layout.depth_pitch, .texture = layout.texture, .texture_bytes = layout.texture_bytes,
            .aperture_pitch = ww * 4u};
        if (a->kind == CIUKI_DRM_OPEN) {
            struct sis315_3d_owner_ops ops = {0, {0, k_queue, k_idle}, k_copy, k_reset, k_read, k_quarantine, k_blit};
            memset(&owner, 0, sizeof owner);
            CHECK(!sis315_3d_owner_open(&owner, &layout, &ops, 9, &generation));
            CHECK(!sis315_3d_owner_selftest(&owner)); /* the session's first-use functional test */
            a->context = live_handle = ++next_handle;   /* fx-chromefin part 16: never repeated */
            client_token = a->token; client_generation = a->generation;
            opens++;
            retired = 0;
        }
        return 0;
    }
    case CIUKI_DRM_CLOSE:
        closes++;
        CHECK(!sis315_3d_owner_revoke(&owner) && !sis315_3d_owner_restore2d(&owner) && !sis315_3d_owner_close(&owner));
        live_handle = 0;
        return 0;
    case CIUKI_DRM_CONTROL:
        if (a->resource == CM_SIS315_CMD_IDLE) { idles++; return a->bytes ? -EINVAL : 0; }
        if (a->resource != CM_SIS315_CMD_SUBMIT || !a->bytes || a->bytes % 4u) return -ENOTTY;
        controls++;
        {
            int e = sis315_3d_owner_submit(&owner, 9, generation, data, a->bytes / 4u);
            if (e) refusals++;
            return e;
        }
    case CIUKI_DRM_UPLOAD: case CIUKI_DRM_READ: {
        unsigned plane = a->format, off = a->resource, n = a->bytes, base, pitch, row;
        uint8_t *p = data;
        if (plane == CIUKI_DRM_TEXTURE) {
            if (a->kind != CIUKI_DRM_UPLOAD || off > layout.texture_bytes || n > layout.texture_bytes - off) return -EINVAL;
            memcpy(vram + layout.texture + off, data, n);
            uploads++;
            return 0;
        }
        if (plane < CIUKI_DRM_FRONT || plane > CIUKI_DRM_DEPTH) return -EINVAL;
        base = plane == CIUKI_DRM_FRONT ? layout.front : plane == CIUKI_DRM_BACK ? layout.back : layout.depth;
        pitch = plane == CIUKI_DRM_DEPTH ? layout.depth_pitch : layout.pitch;
        row = layout.width * (plane == CIUKI_DRM_DEPTH ? layout.depth_bpp / 8u : 4u);
        if (off > row * layout.height || n > row * layout.height - off) return -EINVAL;
        for (unsigned k = 0; k < n; ++k) {
            uint8_t *v = vram + base + ((off + k) / row) * pitch + (off + k) % row;
            if (a->kind == CIUKI_DRM_UPLOAD) *v = p[k]; else p[k] = *v;
        }
        if (a->kind == CIUKI_DRM_UPLOAD) writes++; else reads++;
        return 0;
    }
    case CIUKI_DRM_PRESENT:
        if (windowed) return -EOPNOTSUPP;   /* a window's swap is PRESENT_WINDOW */
        presents++;
        for (unsigned y = 0; y < H; ++y) memcpy(vram + layout.front + y * layout.pitch, vram + layout.back + y * layout.pitch, W * 4u);
        return 0;
    case CIUKI_DRM_PRESENT_WINDOW: {
        /* fx-sis315win: the window's one visible box (drm.c drm_window_rects: source = box - window origin), the
         * kernel owner's copy onto the scanout at offset 0 (sis315_3d_gl.c present_window). */
        const struct sis315_3d_surface2d screen = {0, W * 4u, W, H};
        const uint32_t rect[1][6] = {{0, 0, WINX, WINY, WINW, WINH}};
        if (!windowed || a->bytes || (a->resource != CIUKI_DRM_FRONT && a->resource != CIUKI_DRM_BACK)) return -EINVAL;
        CHECK(!sis315_3d_owner_present(&owner, 9, generation, &screen, rect, 1));
        window_presents++;
        a->levels = 1;
        return 0;
    }
    default:
        return -EINVAL;
    }
}

static uint32_t front_px(unsigned x, unsigned gl_y)
{
    uint32_t v;
    memcpy(&v, vram + layout.front + (H - 1u - gl_y) * layout.pitch + x * 4u, 4);
    return v;
}

static void run_class(unsigned c)
{
    struct ciuki_w32_render3d_args req = {.token = 1, .generation = 1, .width = W, .height = H, .format = 32, .levels = 16};
    struct cm_device *dev, *probe;
    struct cm_context *gl;
    struct cm_cost cost;
    cls = c;
    memset(vram, 0, sizeof vram);
    sis315_model_init(&model, vram, VRAM, 0, cls);
    opens = controls = idles = uploads = reads = writes = presents = closes = refusals = 0;
    probe = cm_device_probe(wire, 0, &req);
    CHECK(probe && cm_device_info(probe)->driver == CM_SIS315_DRIVER_ID && !opens);
    cm_device_close(probe);
    dev = cm_device_open(wire, 0, &req);
    CHECK(dev && opens == 1);
    gl = cm_device_context(dev, NULL, 1, 8, 0);
    CHECK(gl && cm_make_current(gl) == 1);
    /* 1. a triangle, the swap and the kernel's present */
    glViewport(0, 0, W, H);
    glClearColor(0, 0, 0.5f, 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glBegin(GL_TRIANGLES);
    glColor3f(1, 0, 0); glVertex2f(-1, -1); glVertex2f(1, -1); glVertex2f(-1, 1);
    glEnd();
    CHECK(cm_swap(gl) == 0 && cm_device_present(dev) == 0 && presents == 1);
    CHECK(front_px(10, 10) == 0xffff0000u && front_px(150, 110) == 0xff000080u && !refusals && controls);
    /* 2. a textured quad: the texels travel to the texture heap through the device */
    {
        static GLubyte texels[8 * 8 * 4];
        GLuint t;
        for (unsigned i = 0; i < 64; ++i) {
            texels[4 * i] = (GLubyte)(((i ^ (i >> 3)) & 1) ? 255 : 0);
            texels[4 * i + 1] = (GLubyte)(((i ^ (i >> 3)) & 1) ? 0 : 255);
            texels[4 * i + 2] = 0; texels[4 * i + 3] = 255;
        }
        glGenTextures(1, &t);
        glBindTexture(GL_TEXTURE_2D, t);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 8, 8, 0, GL_RGBA, GL_UNSIGNED_BYTE, texels);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
        glEnable(GL_TEXTURE_2D);
        glClear(GL_COLOR_BUFFER_BIT);
        glBegin(GL_QUADS);
        glTexCoord2f(0, 0); glVertex2f(-1, -1); glTexCoord2f(1, 0); glVertex2f(1, -1);
        glTexCoord2f(1, 1); glVertex2f(1, 1); glTexCoord2f(0, 1); glVertex2f(-1, 1);
        glEnd();
        glDisable(GL_TEXTURE_2D);
        CHECK(cm_swap(gl) == 0 && cm_device_present(dev) == 0);
        CHECK(uploads > 0 && !refusals);
        CHECK(front_px(5, 5) == 0xff00ff00u && front_px(25, 5) == 0xffff0000u);
        glDeleteTextures(1, &t);
    }
    /* 3. the software path: a line-mode polygon is drawn by swrast into the planes the device
     *    read back, and written to the kernel afterwards */
    {
        unsigned r = reads, w = writes;
        glClear(GL_COLOR_BUFFER_BIT);
        glPolygonMode(GL_FRONT_AND_BACK, GL_LINE);
        glBegin(GL_TRIANGLES);
        glColor3f(1, 1, 0); glVertex2f(-0.5f, -0.5f); glVertex2f(0.5f, -0.5f); glVertex2f(0, 0.5f);
        glEnd();
        glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
        CHECK(cm_finish(gl) == 0);
        CHECK(reads > r && writes > w);
        CHECK(cm_swap(gl) == 0 && cm_device_present(dev) == 0);
        {
            unsigned yellow = 0;
            for (unsigned y = 0; y < H; ++y)
                for (unsigned x = 0; x < W; ++x) yellow += front_px(x, y) == 0xffffff00u;
            CHECK(yellow > 100);
        }
    }
    cm_get_cost(gl, &cost);
    CHECK(!cost.error && cost.draws >= 2 && cost.software_spans > 0);
    printf("sis315 wgl class 0x%x: cm_driver 17 over the copied device: %u SUBMIT, %u IDLE, %u texture uploads, "
           "%u plane reads, %u plane writes, %u presents; triangle, texture and software span frames PASS\n",
           cls, controls, idles, uploads, reads, writes, presents);
    cm_make_current(NULL);
    cm_destroy(gl);
    cm_device_close(dev);
    CHECK(closes == 1);
    /* 4. a 24/8 context (depth 24 with stencil): stencil test through the 3D clear */
    req.levels = 24;
    memset(vram, 0, sizeof vram);
    sis315_model_init(&model, vram, VRAM, 0, cls);
    dev = cm_device_open(wire, 0, &req);
    CHECK(dev);
    gl = cm_device_context(dev, NULL, 1, 8, 8);
    CHECK(gl && cm_make_current(gl) == 1);
    glViewport(0, 0, W, H);
    glClearColor(0, 0, 0, 1); glClearStencil(0); glClearDepth(1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    /* Round 4: depth drawn in the 32-bit layout (the right half at window z 0.25), then the
     * first stencil use converts the depth plane through the device (read, shift, write back). */
    glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LESS);
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    glBegin(GL_QUADS); glVertex3f(0, -1, -.5f); glVertex3f(1, -1, -.5f); glVertex3f(1, 1, -.5f); glVertex3f(0, 1, -.5f); glEnd();
    glDisable(GL_DEPTH_TEST);
    {
        unsigned r = reads, w = writes;
        glEnable(GL_STENCIL_TEST);
        CHECK(reads > r && writes > w);
    }
    glStencilFunc(GL_ALWAYS, 1, 0xff); glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
    glBegin(GL_QUADS); glVertex2f(-1, -1); glVertex2f(.5f, -1); glVertex2f(.5f, 1); glVertex2f(-1, 1); glEnd();
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glStencilFunc(GL_EQUAL, 1, 0xff); glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
    glEnable(GL_DEPTH_TEST);   /* window z 0.5 against 1.0 (left) and the converted 0.25 */
    glBegin(GL_QUADS); glColor3f(0, 1, 0); glVertex2f(-1, -1); glVertex2f(1, -1); glVertex2f(1, 1); glVertex2f(-1, 1); glEnd();
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_STENCIL_TEST);
    CHECK(cm_swap(gl) == 0 && cm_device_present(dev) == 0 && !refusals);
    CHECK(front_px(10, 60) == 0xff00ff00u && front_px(100, 60) == 0xff000000u && front_px(150, 60) == 0xff000000u);
    {
        uint32_t z;
        memcpy(&z, vram + layout.depth + 60u * layout.depth_pitch + 100u * 4u, 4);
        CHECK(z == sis315_model_z24s8(.25f, 1));   /* converted depth, stencil 1 */
    }
    printf("sis315 wgl class 0x%x: 24/8 context (depth in the 32-bit layout, the conversion through the device at the "
           "first stencil use, stencil and depth tests) PASS\n", cls);
    cm_make_current(NULL);
    cm_destroy(gl);
    cm_device_close(dev);
}

/* fx-sis315win: a window drawable's device. The screen (offset 0, W x H) holds the desktop's pixels; the window's
 * planes are elsewhere; every PRESENT_WINDOW copies the one picture into the box at WINX, WINY. */
static uint32_t screen_px(unsigned x, unsigned y) { uint32_t v; memcpy(&v, vram + y * W * 4u + x * 4u, 4); return v; }
static uint32_t win_px(unsigned x, unsigned gl_y) { return screen_px(WINX + x, WINY + (WINH - 1u - gl_y)); }
static void desktop(void) { for (unsigned i = 0; i < W * H; ++i) memcpy(vram + i * 4u, &(uint32_t){0x5a5a5a5au}, 4); }
static unsigned outside_box(void)
{
    unsigned changed = 0;
    for (unsigned y = 0; y < H; ++y)
        for (unsigned x = 0; x < W; ++x)
            if ((x < WINX || x >= WINX + WINW || y < WINY || y >= WINY + WINH) && screen_px(x, y) != 0x5a5a5a5au) changed++;
    return changed;
}
static void run_window(unsigned c)
{
    struct ciuki_w32_render3d_args req = {.token = 1, .generation = 1, .width = WINW, .height = WINH, .format = 32, .levels = 16};
    struct cm_device *dev;
    struct cm_context *gl;
    unsigned out[4] = {0, 0, 0, 0}, yellow = 0;
    cls = c;
    windowed = 1;
    memset(vram, 0, sizeof vram);
    desktop();
    sis315_model_init(&model, vram, VRAM, 0, cls);
    opens = controls = idles = uploads = reads = writes = presents = closes = refusals = window_presents = window_rects = 0;
    dev = cm_device_open(wire, 0, &req);
    CHECK(dev && opens == 1 && cm_device_window_present(dev));
    CHECK(cm_device_info(dev)->front == cm_device_info(dev)->back && cm_device_info(dev)->front >= W * 4u * H);
    /* 1. a double-buffered window context: the swap's stream, then the window present names FRONT (opengl32 mesa.c) */
    gl = cm_device_context(dev, NULL, 1, 8, 0);
    CHECK(gl && cm_make_current(gl) == 1);
    glViewport(0, 0, WINW, WINH);
    glClearColor(0, 0, 0.5f, 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glBegin(GL_TRIANGLES);
    glColor3f(1, 0, 0); glVertex2f(-1, -1); glVertex2f(1, -1); glVertex2f(-1, 1);
    glEnd();
    CHECK(cm_swap(gl) == 0 && outside_box() == 0 && win_px(5, 5) == 0x5a5a5a5au);   /* nothing shown before the present */
    CHECK(cm_device_present(dev) != 0);                                              /* a window has no lease PRESENT */
    CHECK(cm_device_present_window(dev, CIUKI_DRM_FRONT, out) == 0 && out[0] == 1 && window_presents == 1);
    CHECK(win_px(5, 5) == 0xffff0000u && win_px(WINW - 5, WINH - 5) == 0xff000080u && outside_box() == 0 && !refusals);
    /* 2. glDrawBuffer(GL_FRONT): the hardware draws the window's picture, the flush's present shows it */
    glDrawBuffer(GL_FRONT);
    glBegin(GL_TRIANGLES);
    glColor3f(0, 1, 0); glVertex2f(1, 1); glVertex2f(-1, 1); glVertex2f(1, -1);
    glEnd();
    CHECK(cm_finish(gl) == 0 && cm_device_present_window(dev, CIUKI_DRM_FRONT, out) == 0);
    CHECK(win_px(WINW - 5, WINH - 5) == 0xff00ff00u && win_px(5, 5) == 0xffff0000u && outside_box() == 0);
    /* 3. software spans on the front buffer (a line-mode polygon is swrast's): the device reads and writes both names
     *    of the one picture, the module keeps one RAM image of it, so the CPU's pixels survive and are shown */
    glClear(GL_COLOR_BUFFER_BIT);
    glPolygonMode(GL_FRONT_AND_BACK, GL_LINE);
    glBegin(GL_TRIANGLES);
    glColor3f(1, 1, 0); glVertex2f(-0.5f, -0.5f); glVertex2f(0.5f, -0.5f); glVertex2f(0, 0.5f);
    glEnd();
    glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    CHECK(cm_finish(gl) == 0 && cm_device_present_window(dev, CIUKI_DRM_FRONT, out) == 0);
    for (unsigned y = 0; y < WINH; ++y)
        for (unsigned x = 0; x < WINW; ++x) yellow += win_px(x, y) == 0xffffff00u;
    CHECK(yellow > 50 && win_px(1, 1) == 0xff000080u && outside_box() == 0);
    glDrawBuffer(GL_BACK);
    cm_make_current(NULL);
    cm_destroy(gl);
    /* 4. a single-buffered context on the same window: its finish is shown by the present */
    gl = cm_device_context(dev, NULL, 0, 8, 0);
    CHECK(gl && cm_make_current(gl) == 1);
    glViewport(0, 0, WINW, WINH);
    glClearColor(1, 1, 1, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    CHECK(cm_finish(gl) == 0 && cm_device_present_window(dev, CIUKI_DRM_FRONT, out) == 0);
    CHECK(win_px(10, 10) == 0xffffffffu && outside_box() == 0 && !refusals);
    printf("sis315 wgl class 0x%x: a window drawable's device (front == back, the scanout excluded): %u PRESENT_WINDOW, "
           "%u 2D copies; double-buffered swap, glDrawBuffer(GL_FRONT), software spans on the front buffer, a "
           "single-buffered context, nothing outside the window's box PASS\n", cls, window_presents, window_rects);
    cm_make_current(NULL);
    cm_destroy(gl);
    cm_device_close(dev);
    CHECK(closes == 1);
    windowed = 0;
}

/* fx-chromefin part 15 (lead decision 1 on the Part 14 report): the same-lease reopen of sdk/mesa/device.c
 * cm_device_follow on the SiS 315's own model. A live full-screen context (a textured quad) loses its kernel client to an
 * accelerator recovery stop (the kernel owner's revoke, 2D restore and close, as drm.c drm_close_excluded closes every
 * client through sis315_3d_gl.c) while the program keeps its lease: the same token and generation. The stop wipes the
 * texture heap (0xa5) and the front plane. The program's presents run as opengl32 mesa.c's swap runs them: follow, swap,
 * present. The old client's next request answers EACCES, the device is lost; the next follow opens the same lease again,
 * writes the touched texture granules back and tells the family (sis315_dri.c rebound: every submission carries its
 * whole state). Afterwards the program draws again: its kept texture's texels are back in the heap and on the screen,
 * and a texture it creates now is uploaded to the new session and shown. Without the same-lease reopen the device stays
 * lost on its own lease and no frame is shown again. */
static void recovery_texture(GLuint *t, const GLubyte *texels)
{
    glGenTextures(1, t);
    glBindTexture(GL_TEXTURE_2D, *t);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 8, 8, 0, GL_RGBA, GL_UNSIGNED_BYTE, texels);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
}
static void recovery_quad(GLuint t)
{
    glViewport(0, 0, W, H);
    glClearColor(0, 0, 0.5f, 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, t);
    glBegin(GL_QUADS);
    glTexCoord2f(0, 0); glVertex2f(-1, -1); glTexCoord2f(1, 0); glVertex2f(1, -1);
    glTexCoord2f(1, 1); glVertex2f(1, 1); glTexCoord2f(0, 1); glVertex2f(-1, 1);
    glEnd();
    glDisable(GL_TEXTURE_2D);
}
/* opengl32 mesa.c's SwapBuffers on a full-screen lease: follow, then the swap, then PRESENT (none while lost). */
static int recovery_present(struct cm_device *dev, struct cm_context *gl, const struct ciuki_w32_render3d_args *req)
{
    int f = cm_device_follow(dev, req);
    CHECK(f >= 0);
    CHECK(cm_swap(gl) == 0);
    if (f) CHECK(cm_device_present(dev) == 0);
    return f;
}
/* Every 64 KiB granule the client wrote (non-zero before the stop or the pause) is back; the wipe filled them with
 * 0xa5. The number of such granules (0: none written, or one differs). */
static unsigned heap_written_back(const uint8_t *saved, unsigned heap)
{
    unsigned written = 0;
    for (unsigned at = 0; at < heap; at += 65536u) {
        unsigned n = heap - at < 65536u ? heap - at : 65536u, used = 0;
        for (unsigned i = 0; i < n && !used; ++i) used = saved[at + i] != 0;
        if (!used) continue;
        if (memcmp(vram + layout.texture + at, saved + at, n)) return 0;
        written++;
    }
    return written;
}
static void run_recovery(unsigned c)
{
    struct ciuki_w32_render3d_args req = {.token = 1, .generation = 1, .width = W, .height = H, .format = 32, .levels = 16};
    static GLubyte checker[8 * 8 * 4], blue[8 * 8 * 4];
    struct cm_device_status st;
    struct cm_cost cost;
    GLuint kept, fresh;
    int reopened = 0;
    cls = c;
    memset(vram, 0, sizeof vram);
    sis315_model_init(&model, vram, VRAM, 0, cls);
    opens = controls = idles = uploads = reads = writes = presents = closes = refusals = stops = refused_after_stop = 0;
    wrong_handles = 0;
    for (unsigned i = 0; i < 64; ++i) {
        checker[4 * i] = (GLubyte)(((i ^ (i >> 3)) & 1) ? 255 : 0);
        checker[4 * i + 1] = (GLubyte)(((i ^ (i >> 3)) & 1) ? 0 : 255);
        checker[4 * i + 2] = 0; checker[4 * i + 3] = 255;
        blue[4 * i] = 0; blue[4 * i + 1] = 0; blue[4 * i + 2] = 255; blue[4 * i + 3] = 255;
    }
    struct cm_device *dev = cm_device_open(wire, 0, &req);
    CHECK(dev && opens == 1 && cm_device_can_follow(dev));
    struct cm_context *gl = cm_device_context(dev, NULL, 1, 8, 0);
    CHECK(gl && cm_make_current(gl) == 1);
    recovery_texture(&kept, checker);
    for (unsigned f = 0; f < 2; ++f) { recovery_quad(kept); CHECK(recovery_present(dev, gl, &req) == 1); }
    CHECK(presents == 2 && front_px(5, 5) == 0xff00ff00u && front_px(25, 5) == 0xffff0000u && !refusals && uploads);
    static uint8_t saved[1u << 20];
    unsigned heap = layout.texture_bytes < sizeof saved ? layout.texture_bytes : (unsigned)sizeof saved;
    memcpy(saved, vram + layout.texture, heap);
    /* The recovery stop: the kernel closes the client, the lease stays. */
    CHECK(!sis315_3d_owner_revoke(&owner) && !sis315_3d_owner_restore2d(&owner) && !sis315_3d_owner_close(&owner));
    retired = 1; stops++;
    unsigned old_handle = live_handle;
    live_handle = 0;   /* drm.c drm_close_excluded: no client */
    memset(vram + layout.texture, 0xa5, layout.texture_bytes);
    memset(vram + layout.front, 0, layout.pitch * H);
    /* Within two presents the device is lost and reopened on its own lease. */
    for (unsigned f = 0; f < 2 && !reopened; ++f) { recovery_quad(kept); reopened = recovery_present(dev, gl, &req) == 2; }
    cm_device_state(dev, &st);
    if (!reopened || opens != 2)
        fprintf(stderr, "part 15 sis315 recovery: reopened %d opens %u lost %d rebinds %u refused %u\n", reopened, opens,
                st.lost, st.rebinds, refused_after_stop);
    CHECK(reopened && opens == 2 && !retired && !st.lost && st.rebinds == 1 && refused_after_stop >= 2);
    CHECK(live_handle && live_handle != old_handle && !wrong_handles);   /* part 16: the new client's own handle */
    CHECK(st.token == req.token && st.generation == req.generation);
    CHECK(heap_written_back(saved, heap));
    /* It draws again: the kept texture's texels on the screen, then a new texture. */
    CHECK(presents == 3 && front_px(5, 5) == 0xff00ff00u && front_px(25, 5) == 0xffff0000u && !refusals);
    unsigned up = uploads;
    recovery_texture(&fresh, blue);
    recovery_quad(fresh);
    CHECK(recovery_present(dev, gl, &req) == 1 && presents == 4 && uploads > up);
    CHECK(front_px(5, 5) == 0xff0000ffu && front_px(150, 110) == 0xff0000ffu && !refusals);
    recovery_quad(kept);
    CHECK(recovery_present(dev, gl, &req) == 1 && front_px(5, 5) == 0xff00ff00u && front_px(25, 5) == 0xffff0000u);
    cm_get_cost(gl, &cost);
    CHECK(!cost.error && !refusals);
    glDeleteTextures(1, &kept);
    glDeleteTextures(1, &fresh);
    cm_make_current(NULL);
    cm_destroy(gl);
    cm_device_close(dev);
    CHECK(closes == 1 && opens == 2 && !wrong_handles);   /* the second session's CLOSE; the first was the stop's */
    printf("sis315 wgl class 0x%x: chromefin P15 recovery stop: same lease reopened (rebinds %u, opens %u, %u requests "
           "refused EACCES after the stop), kept texture written back and shown, new texture shown PASS\n",
           cls, st.rebinds, opens, refused_after_stop);
}

/* fx-chromefin part 16 (review r7 finding 1): a paused lease resumes on the client it kept (sdk/mesa/device.c exchange:
 * EAGAIN on a CONTROL while the display composes; resume: AGES, answered EOPNOTSUPP as drm.c drm_ages answers for a
 * driver without ages, the replay of the touched granules, the family's rebound only). The desktop reused the covered
 * texture heap (0xa5): the replay writes it back, the kept texture is shown again from it, nothing is uploaded again, the
 * client and its handle stay (no OPEN, no CLOSE, rebinds unchanged). The SiS 315 has no reopened hook (sis315_dri.c: its
 * rebound's work holds on a resume as on a reopen), so this case cannot tell a reverted split from the split: it guards
 * the resume path itself. */
static void run_pause(unsigned c)
{
    struct ciuki_w32_render3d_args req = {.token = 1, .generation = 1, .width = W, .height = H, .format = 32, .levels = 16};
    static GLubyte checker[8 * 8 * 4];
    static uint8_t saved[1u << 20];
    struct cm_device_status st;
    struct cm_cost cost;
    GLuint kept;
    cls = c;
    memset(vram, 0, sizeof vram);
    sis315_model_init(&model, vram, VRAM, 0, cls);
    opens = controls = idles = uploads = reads = writes = presents = closes = refusals = 0;
    wrong_handles = ages = 0;
    for (unsigned i = 0; i < 64; ++i) {
        checker[4 * i] = (GLubyte)(((i ^ (i >> 3)) & 1) ? 255 : 0);
        checker[4 * i + 1] = (GLubyte)(((i ^ (i >> 3)) & 1) ? 0 : 255);
        checker[4 * i + 2] = 0; checker[4 * i + 3] = 255;
    }
    struct cm_device *dev = cm_device_open(wire, 0, &req);
    CHECK(dev && opens == 1 && cm_device_can_follow(dev));
    unsigned handle = live_handle;
    struct cm_context *gl = cm_device_context(dev, NULL, 1, 8, 0);
    CHECK(gl && cm_make_current(gl) == 1);
    recovery_texture(&kept, checker);
    for (unsigned f = 0; f < 2; ++f) { recovery_quad(kept); CHECK(recovery_present(dev, gl, &req) == 1); }
    CHECK(front_px(5, 5) == 0xff00ff00u && front_px(25, 5) == 0xffff0000u && !refusals && uploads);
    unsigned heap = layout.texture_bytes < sizeof saved ? layout.texture_bytes : (unsigned)sizeof saved;
    memcpy(saved, vram + layout.texture, heap);
    for (unsigned cycle = 0; cycle < 3; ++cycle) {
        unsigned up = uploads, asked = ages, shown = presents;
        pause_controls = 1;
        memset(vram + layout.texture, 0xa5, layout.texture_bytes);
        recovery_quad(kept);
        (void)recovery_present(dev, gl, &req);   /* the swap's SUBMIT set aside; its PRESENT resumes */
        cm_device_state(dev, &st);
        CHECK(!pause_controls && ages == asked + 1 && uploads > up && !st.lost && !st.rebinds && opens == 1 && !closes);
        CHECK(heap_written_back(saved, heap));   /* the touched granules written back */
        up = uploads;
        recovery_quad(kept);
        CHECK(recovery_present(dev, gl, &req) == 1 && presents >= shown + 2);
        CHECK(front_px(5, 5) == 0xff00ff00u && front_px(25, 5) == 0xffff0000u && uploads == up && !refusals);
    }
    CHECK(live_handle == handle && !wrong_handles);
    cm_get_cost(gl, &cost);
    CHECK(!cost.error && !refusals);
    glDeleteTextures(1, &kept);
    cm_make_current(NULL);
    cm_destroy(gl);
    cm_device_close(dev);
    CHECK(closes == 1 && opens == 1 && !live_handle);
    printf("sis315 wgl class 0x%x: chromefin P16 pause: resumed three times on its own client (handle %u kept, no OPEN, "
           "rebinds 0), texture heap written back by the replay, kept texture shown, nothing uploaded again PASS\n",
           cls, handle);
}

int main(void)
{
    run_class(0x400);
    run_class(0x800);
    run_window(0x400);
    run_window(0x800);
    run_recovery(0x400); /* fx-chromefin part 15 */
    run_recovery(0x800);
    run_pause(0x400); /* fx-chromefin part 16 */
    run_pause(0x800);
    printf("sis315 wgl: all checks PASS\n");
    return 0;
}
