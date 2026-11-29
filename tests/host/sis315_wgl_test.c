/* SPDX-License-Identifier: MIT
 * fx-sis315 round 3: the WGL module path of ciukigl-sis315.dll on the host. GL programs go through
 * the module's boundary (sdk/mesa-historical/sis315_module.c cm_*), the DRI bootstrap
 * (sis315_dri.c, cm_driver 17) and the shared copied device (sdk/mesa/device.c), whose requests
 * reach this fake kernel: DRM QUERY/OPEN answer the layout the kernel frontend reports
 * (sis315_3d_gl.c drm_open: sis315_3d_plan, depth from the request), CONTROL SUBMIT goes through
 * the kernel owner (sis315_3d_owner.c: copy, verifier, executor) into the host chip model, IDLE
 * proves nothing more, UPLOAD/READ of the texture heap and of the planes (packed rows onto pitched
 * surfaces, as the kernel transfer), PRESENT copies the back buffer onto the front. Output: one
 * line per phase. */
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
static void k_quarantine(void *ctx, const char *why)
{
    (void)ctx;
    fprintf(stderr, "quarantine %s (model: %s)\n", why, model.error ? model.error : "ok");
    exit(1);
}

static int wire(void *opaque, struct ciuki_w32_render3d_args *a, void *data)
{
    (void)opaque;
    switch (a->kind) {
    case CIUKI_DRM_QUERY: case CIUKI_DRM_OPEN: {
        struct ciuki_drm_info *i = data;
        unsigned depth = a->levels;
        if (a->bytes != sizeof(*i) || a->width != W || a->height != H || a->format != 32 ||
            (depth != 16 && depth != 24 && depth != 32))
            return -EOPNOTSUPP;
        CHECK(!sis315_3d_plan(cls, W, H, 32, depth == 16 ? 16 : 32, W * 4u, 0, 1u << 20, 4u << 20, VRAM, &layout));
        *i = (struct ciuki_drm_info){.version = CIUKI_DRM_VERSION, .driver = CM_SIS315_DRIVER_ID,
            .chipset = cls == 0x400 ? 0x0325u : 0x0330u, .generation = a->generation, .width = W, .height = H,
            .color_bits = 32, .depth_bits = depth, .heap_first = layout.back, .heap_bytes = layout.free_end - layout.back,
            .front = layout.front, .back = layout.back, .depth = layout.depth, .color_pitch = layout.pitch,
            .depth_pitch = layout.depth_pitch, .texture = layout.texture, .texture_bytes = layout.texture_bytes,
            .aperture_pitch = W * 4u};
        if (a->kind == CIUKI_DRM_OPEN) {
            struct sis315_3d_owner_ops ops = {0, {0, k_queue, k_idle}, k_copy, k_reset, k_read, k_quarantine};
            memset(&owner, 0, sizeof owner);
            CHECK(!sis315_3d_owner_open(&owner, &layout, &ops, 9, &generation));
            CHECK(!sis315_3d_owner_selftest(&owner)); /* the session's first-use functional test */
            a->context = 77;
            opens++;
        }
        return 0;
    }
    case CIUKI_DRM_CLOSE:
        closes++;
        CHECK(!sis315_3d_owner_revoke(&owner) && !sis315_3d_owner_restore2d(&owner) && !sis315_3d_owner_close(&owner));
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
        row = W * (plane == CIUKI_DRM_DEPTH ? layout.depth_bpp / 8u : 4u);
        if (off > row * H || n > row * H - off) return -EINVAL;
        for (unsigned k = 0; k < n; ++k) {
            uint8_t *v = vram + base + ((off + k) / row) * pitch + (off + k) % row;
            if (a->kind == CIUKI_DRM_UPLOAD) *v = p[k]; else p[k] = *v;
        }
        if (a->kind == CIUKI_DRM_UPLOAD) writes++; else reads++;
        return 0;
    }
    case CIUKI_DRM_PRESENT:
        presents++;
        for (unsigned y = 0; y < H; ++y) memcpy(vram + layout.front + y * layout.pitch, vram + layout.back + y * layout.pitch, W * 4u);
        return 0;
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

int main(void)
{
    run_class(0x400);
    run_class(0x800);
    printf("sis315 wgl: all checks PASS\n");
    return 0;
}
