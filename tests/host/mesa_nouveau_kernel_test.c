/* SPDX-License-Identifier: MIT
 * fx-mesanv stage 2 end to end: the complete Mesa 7.11.2 nouveau_vieux
 * driver and libdrm 2.4.33 libdrm_nouveau, through the CiukiOS DRI2/libdrm
 * personality and the copied wire records, into the Linux v3.3 nouveau DRM
 * port (nv_mesa_control), running on the NV04-NV2x model of
 * nouveau_gpu_model.h. Per chipset and format: the original screen and
 * context code, five frames (smooth strips, two-unit modulate, blending,
 * alpha test, fog, lines, stencil, glDrawElements), a texture update and a
 * ReadPixels read-back, no GL error and no software fallback, draw methods
 * on the chip's 3D class executed by the model's PFIFO/PGRAPH, the private
 * native/PE triangle checker on an explicitly rasterized untextured subset
 * (two colours, exterior preservation, drop/corruption mutations, Gouraud
 * interpolation and scissor), every swap a
 * real 2D-engine copy, and an unload that returns everything. */
#define USE_MGL_NAMESPACE 1
#define GL_GLEXT_PROTOTYPES
#include <GL/gl.h>
#include <GL/glext.h>
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ciuki_mesa.h"
#include "sdk/mesa/device.h"
#include "sdk/mesa/drivers/nouveau/admission.h"
#include <sys/mman.h>
#include "nouveau_gpu_model.h"
#include "nv_mesa.h"
#include "sdk/mesa/drivers/nouveau/wire.h"

static struct nvgm gpu;
#include "nouveau_agp_model.h"
static int use_agp, agp_fault, master, native_display, retained_pm;
static int ddx_display;
#ifdef NVGM_DDX
int nouveau_ddx_vieux_model_begin(struct nv_mesa *, uint16_t, unsigned, void **);
int nouveau_ddx_vieux_model_end(void *);
#endif
static unsigned hsync_samples;
static int t_master(void *ctx, int enabled) { (void)ctx; master = enabled; return 0; }
static long live_allocs;
static void *t_alloc(void *c, size_t n) { (void)c; void *p = malloc(n); if (p) live_allocs++; return p; }
static void t_free(void *c, void *p) { (void)c; if (p) { live_allocs--; free(p); } }
static uint32_t t_read(void *c, uint32_t o)
{
    (void)c;
    if (native_display && o == 0x6013da) return ++hsync_samples & 1u;
    if (native_display && (o == 0x680608 || o == 0x682608 || o == 0x680670))
        return nvgm_read(&gpu, o) | (1u << 28);
    return nvgm_read(&gpu, o);
}
static void t_write(void *c, uint32_t o, uint32_t v) { (void)c; nvgm_write(&gpu, o, v); }
static uint8_t t_read8(void *c, uint32_t o)
{
    (void)c;
    if (native_display && (o == 0x6013da || o == 0x6013ba)) return ++hsync_samples & 1u;
    if (native_display && o == 0x6013c2) return 0x10;
    return nvgm_read8(&gpu, o);
}
static void t_write8(void *c, uint32_t o, uint8_t v) { (void)c; nvgm_write8(&gpu, o, v); }
static uint64_t t_now(void *c) { (void)c; return gpu.now_ns; }
static void t_delay(void *c, unsigned us) { (void)c; gpu.now_ns += (uint64_t)us * 1000u; }
static void *t_dma_alloc(void *c, uint32_t *bus) { (void)c; return nvgm_page_alloc(&gpu, bus); }
static void t_dma_free(void *c, void *p, uint32_t bus) { (void)c; nvgm_page_free(&gpu, p, bus); }
static void t_step(void *c) { (void)c; gpu.now_ns += 1000; nvgm_pump(&gpu); }
static void t_log(void *c, const char *line) { (void)c; if (getenv("NV_LOG")) fprintf(stderr, "%s", line); }
static void *t_cpu_reserve(void *ctx, uint32_t bytes)
{ (void)ctx; return nvgm_cpu_reserve(&gpu, bytes); }
static int t_cpu_bind(void *ctx, void *view, const uint32_t *frames, uint32_t count, int iomem)
{ (void)ctx; return nvgm_cpu_bind(&gpu, view, frames, count, iomem); }
static void t_cpu_release(void *ctx, void *view, uint32_t bytes)
{ (void)ctx; nvgm_cpu_release(&gpu, view, bytes); }
static const struct nv_mesa_io io = {
    .cpu_reserve = t_cpu_reserve, .cpu_bind = t_cpu_bind, .cpu_release = t_cpu_release,
    .alloc = t_alloc, .free = t_free, .read = t_read, .write = t_write, .read8 = t_read8, .write8 = t_write8,
    .now_ns = t_now, .delay_us = t_delay, .dma_alloc = t_dma_alloc, .dma_free = t_dma_free, .step = t_step, .log = t_log, .bus_master = t_master,
};

#include "nouveau_pm_model.h"

/* cm_display.ioctl: the copied wire record; the kernel side checks the
 * header as the CiukiOS DRM driver does, then runs the port. */
static unsigned kernel_swaps, refused;
struct kernel_device { struct nv_mesa *nv; struct ciuki_drm_info info; int fail_cleanup; };
static int kernel_exchange(void *opaque, struct ciuki_w32_render3d_args *a, void *data)
{
    struct kernel_device *d = opaque;
    if (a->kind == CIUKI_DRM_OPEN) {
        if (a->bytes != sizeof(d->info)) return -EINVAL;
        memcpy(data, &d->info, sizeof(d->info)); a->context = 1; return 0;
    }
    if (a->kind == CIUKI_DRM_CLOSE) return 0; /* test owns module lifetime */
    if (a->kind != CIUKI_DRM_CONTROL) return -EINVAL;
    int e = nv_mesa_wire(d->nv, a->resource, data, a->bytes);
    if (!e && d->fail_cleanup && a->resource == DRM_NOUVEAU_CHANNEL_FREE) {
        d->fail_cleanup = 0;
        return -EIO; /* lost reply during void libdrm/Mesa destructor */
    }
    if (e) { refused++; if (getenv("NV_LOG")) fprintf(stderr, "wire command 0x%x: %d\n", a->resource, e); }
    if (!e && a->resource == CM_NOUVEAU_SWAP) kernel_swaps++;
    return e;
}

struct chip { uint32_t chipset, device; const char *name; uint32_t tri_class; };
static const struct chip chips[] = {
    {0x04, 0x0020, "RIVA TNT (NV04)", 0x55}, {0x05, 0x0028, "RIVA TNT2 (NV05)", 0x55},
    {0x10, 0x0100, "GeForce 256 (NV10)", 0x56}, {0x11, 0x0110, "GeForce2 MX (NV11)", 0x96},
    {0x15, 0x0150, "GeForce2 GTS (NV15)", 0x96}, {0x17, 0x0170, "GeForce4 MX (NV17)", 0x99},
    {0x18, 0x0181, "GeForce4 MX AGP8x (NV18)", 0x99}, {0x20, 0x0200, "GeForce3 (NV20)", 0x97},
    {0x25, 0x0250, "GeForce4 Ti (NV25)", 0x597}, {0x28, 0x0280, "GeForce4 Ti AGP8x (NV28)", 0x597}};

static GLuint texture(unsigned size, uint32_t pixel)
{
    GLuint id; glGenTextures(1, &id); glBindTexture(GL_TEXTURE_2D, id);
    uint32_t *data = malloc(size * size * 4); assert(data);
    for (unsigned level = 0, s = size;; level++, s /= 2) {
        for (unsigned i = 0; i < s * s; i++) data[i] = pixel ^ ((i & 1) ? 0x00202020u : 0);
        glTexImage2D(GL_TEXTURE_2D, level, GL_RGBA, s, s, 0, GL_RGBA, GL_UNSIGNED_BYTE, data);
        if (s == 1) break;
    }
    free(data);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    return id;
}

static void quad(float z, float s)
{
    glBegin(GL_QUADS);
    glMultiTexCoord2fARB(GL_TEXTURE0_ARB, 0, 0); glMultiTexCoord2fARB(GL_TEXTURE1_ARB, 0, 0); glVertex3f(-s, -s, z);
    glMultiTexCoord2fARB(GL_TEXTURE0_ARB, 1, 0); glMultiTexCoord2fARB(GL_TEXTURE1_ARB, 1, 0); glVertex3f(s, -s, z);
    glMultiTexCoord2fARB(GL_TEXTURE0_ARB, 1, 1); glMultiTexCoord2fARB(GL_TEXTURE1_ARB, 1, 1); glVertex3f(s, s, z);
    glMultiTexCoord2fARB(GL_TEXTURE0_ARB, 0, 1); glMultiTexCoord2fARB(GL_TEXTURE1_ARB, 0, 1); glVertex3f(-s, s, z);
    glEnd();
}

static void frame(unsigned n, GLuint t0, GLuint t1, int stencil)
{
    glClearColor(.1f * (float)(n % 5), .2f, .3f, 1); glClearDepth(1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | (stencil ? GL_STENCIL_BUFFER_BIT : 0));
    glMatrixMode(GL_PROJECTION); glLoadIdentity(); glFrustum(-1, 1, -1, 1, 1, 10);
    glMatrixMode(GL_MODELVIEW); glLoadIdentity(); glTranslatef(0, 0, -2); glRotatef((float)n * 7, 0, 0, 1);
    glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LEQUAL);
    glDisable(GL_TEXTURE_2D); glShadeModel(GL_SMOOTH);
    glBegin(GL_TRIANGLE_STRIP);
    for (int i = 0; i < 8; i++) { glColor3f((float)i / 8, 1 - (float)i / 8, .5f); glVertex3f(-1 + (float)i / 4, (i & 1) ? .5f : -.5f, -1); }
    glEnd();
    glActiveTextureARB(GL_TEXTURE0_ARB); glEnable(GL_TEXTURE_2D); glBindTexture(GL_TEXTURE_2D, t0);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glActiveTextureARB(GL_TEXTURE1_ARB); glEnable(GL_TEXTURE_2D); glBindTexture(GL_TEXTURE_2D, t1);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glEnable(GL_ALPHA_TEST); glAlphaFunc(GL_GREATER, .1f);
    glColor4f(1, 1, 1, .75f); quad(-.5f, .6f);
    glActiveTextureARB(GL_TEXTURE1_ARB); glDisable(GL_TEXTURE_2D); glActiveTextureARB(GL_TEXTURE0_ARB);
    glDisable(GL_ALPHA_TEST);
    glEnable(GL_FOG); glFogi(GL_FOG_MODE, GL_LINEAR); glFogf(GL_FOG_START, 1); glFogf(GL_FOG_END, 5);
    glBlendFunc(GL_ONE, GL_ONE); quad(-.8f, .3f); glDisable(GL_FOG); glDisable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
    glBegin(GL_LINES); glColor3f(1, 1, 0); glVertex3f(-1, -1, -1); glVertex3f(1, 1, -1); glEnd();
    if (stencil) {
        glEnable(GL_STENCIL_TEST); glStencilFunc(GL_ALWAYS, 1, 0xff); glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
        quad(-.3f, .2f); glStencilFunc(GL_EQUAL, 1, 0xff); glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
        glColor3f(0, 1, 0); quad(-.2f, .5f); glDisable(GL_STENCIL_TEST);
    }
    static const GLfloat v[] = {-.9f, -.9f, -1.5f, -.7f, -.9f, -1.5f, -.8f, -.7f, -1.5f, -.6f, -.7f, -1.5f};
    static const GLubyte c[] = {255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 255, 255};
    static const GLushort idx[] = {0, 1, 2, 2, 1, 3};
    glEnableClientState(GL_VERTEX_ARRAY); glEnableClientState(GL_COLOR_ARRAY);
    glVertexPointer(3, GL_FLOAT, 0, v); glColorPointer(4, GL_UNSIGNED_BYTE, 0, c);
    glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, idx);
    glDisableClientState(GL_VERTEX_ARRAY); glDisableClientState(GL_COLOR_ARRAY);
}

/* Functional admission oracle: compare interior and exterior, without a
 * bit-exact edge rule or a dependency on the unmodelled 2D clear engine. */
static int functional_triangle(unsigned w, unsigned h)
{
    unsigned char before[4], inside[4], outside[4];
    glReadPixels(1, 1, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, before);
    glViewport(0, 0, (GLsizei)w, (GLsizei)h);
    glMatrixMode(GL_PROJECTION); glLoadIdentity();
    glMatrixMode(GL_MODELVIEW); glLoadIdentity();
    for (unsigned pass = 0; pass < 2; pass++) {
        glColor3f(pass ? 0 : 1, pass ? 1 : 0, 0);
        glBegin(GL_TRIANGLES);
        glVertex2f(-.7f, -.7f); glVertex2f(.7f, -.7f); glVertex2f(0, .7f);
        glEnd(); glFinish();
        glReadPixels((GLint)w / 2, (GLint)h / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, inside);
        glReadPixels(1, 1, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, outside);
        if (glGetError() != GL_NO_ERROR || inside[pass] < 200 || inside[1 - pass] > 40 || inside[2] > 40 ||
            memcmp(before, outside, 3)) return 0;
    }
    /* Distinct vertex colours ensure the fixture interpolates, rather than
     * painting an expected sample colour regardless of decoded vertices. */
    glBegin(GL_TRIANGLES);
    glColor3f(1, 0, 0); glVertex2f(-.7f, -.7f);
    glColor3f(0, 1, 0); glVertex2f(.7f, -.7f);
    glColor3f(0, 0, 1); glVertex2f(0, .7f);
    glEnd(); glFinish();
    glReadPixels((GLint)w / 2, (GLint)h / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, inside);
    for (unsigned i = 0; i < 3; i++) if (inside[i] < 35 || inside[i] > 180) return 0;
    unsigned char preserved[4];
    glReadPixels((GLint)w / 2, (GLint)h / 3, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, preserved);
    glEnable(GL_SCISSOR_TEST); glScissor((GLint)w / 2, (GLint)h / 2, (GLsizei)w / 4, (GLsizei)h / 4);
    glColor3f(0, 0, 1);
    glBegin(GL_TRIANGLES);
    glVertex2f(-.7f, -.7f); glVertex2f(.7f, -.7f); glVertex2f(0, .7f);
    glEnd(); glFinish(); glDisable(GL_SCISSOR_TEST);
    glReadPixels((GLint)w / 2 + 1, (GLint)h * 3 / 5, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, inside);
    glReadPixels((GLint)w / 2, (GLint)h / 3, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, outside);
    return glGetError() == GL_NO_ERROR && inside[0] < 40 && inside[1] < 40 && inside[2] > 200 &&
           !memcmp(preserved, outside, 3);
}

static void run(const struct chip *chip, int bits, unsigned depth, unsigned w, unsigned h)
{
    const unsigned cpp = bits / 8, zbits = depth ? depth : bits == 16 ? 16 : 24, zcpp = zbits == 16 ? 2 : 4;
    int small = w < 16 || h < 16;
    const uint32_t vram = chip->chipset < 0x10 ? 16u << 20 : 32u << 20;
    nvgm_init(&gpu, chip->chipset, chip->device, vram);
    struct nv_mesa_io effective = io;
    if (use_agp) {
        model_agp_init(); effective.agp = &model_agp_ops;
        effective.agp_map = model_agp_map; effective.agp_unmap = model_agp_unmap;
    }
    void *cookie = mmap(NULL, 16u << 20, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    assert(cookie != MAP_FAILED);
    struct nv_mesa_config cfg = {.pci_device = (uint16_t)chip->device, .bar0 = 0xd0000000u, .bar1 = NVGM_BAR1,
        .bar1_bytes = vram, .vram_bytes = vram, .irq = 11, .mmio_cookie = (uintptr_t)cookie,
        .heap = gpu.vram + (2u << 20), .heap_first = 2u << 20, .heap_bytes = vram - (3u << 20),
        .ram_budget = 32u << 20, .width = w, .height = h, .cpp = cpp, .zcpp = zcpp, .scanout_pitch = 1024,
        .display_only=native_display};
    if (retained_pm) pm_model_init(&effective,&cfg);
    struct nv_mesa *nv = NULL;
    int e = nv_mesa_create(&effective, &cfg, &nv);
    if (e) { fprintf(stderr, "%s: create %d\n", chip->name, e); abort(); }
    struct nv_mesa_scanout scanout;
    void *ddx = NULL;
    (void)ddx;
    if (native_display) {
        if (ddx_display) {
#ifdef NVGM_DDX
            assert(!nouveau_ddx_vieux_model_begin(nv, chip->device, cpp, &ddx));
            assert(!nv_mesa_display_scanout(nv,&scanout));
#endif
        } else {
            assert(!nv_mesa_kms_set(nv, 0, 640, 480, cpp, &scanout));
            assert(!nv_mesa_kms_cpu(nv, 0, &scanout));
        }
        struct nv_mesa_config drawable = {.width=w,.height=h,.cpp=cpp,.zcpp=zcpp};
        assert(!nv_mesa_drawable_acquire(nv, &drawable));
    }
    int stencil = zbits == 24;
    kernel_swaps = refused = 0;
    struct kernel_device d = {.nv = nv, .info = {.version = CIUKI_DRM_VERSION,
        .driver = CM_NOUVEAU_DRIVER_ID, .chipset = chip->device, .generation = 1,
        .width = w, .height = h, .color_bits = bits, .depth_bits = zbits,
        .color_pitch = (w * cpp + 63u) & ~63u, .depth_pitch = (w * zcpp + 63u) & ~63u,
        .heap_first = cfg.heap_first, .heap_bytes = cfg.heap_bytes, .aperture_pitch = w * 4}};
    struct ciuki_w32_render3d_args request = {.generation = 1, .width = w, .height = h,
        .format = bits, .levels = zbits, .token = 1};
    gpu.raster_enabled = 1;
    /* Production cm_device_context must run the checker itself and refuse
     * to return an application context if the GPU does not render. The
     * refusal is sticky on this device, even if the model recovers. */
    for (unsigned test = 0; test < (small ? 2u : 3u); test++) {
        unsigned fault = small && test == 1 ? 2 : test;
        struct cm_device *bad = cm_device_open(kernel_exchange, &d, &request);
        assert(bad);
        gpu.drop_triangles = fault == 0;
        gpu.smear_triangles = fault == 1;
        d.fail_cleanup = fault == 2;
        assert(!cm_device_context(bad, NULL, 1, bits == 32 ? 8 : 0, stencil ? 8 : 0));
        assert(!d.fail_cleanup);
        struct cm_device_status status;
        cm_device_state(bad, &status);
        if (status.error != -EIO || kernel_swaps) fprintf(stderr, "bootstrap fault %u: error %d swaps %u\n", fault, status.error, kernel_swaps);
        assert(status.error == -EIO && !kernel_swaps);
        gpu.drop_triangles = gpu.smear_triangles = 0;
        unsigned triangles = gpu.triangles;
        assert(!cm_device_context(bad, NULL, 1, bits == 32 ? 8 : 0, stencil ? 8 : 0));
        assert(gpu.triangles == triangles);
        cm_device_close(bad);
    }
    unsigned bootstrap_triangles = gpu.triangles;
    struct cm_device *device = cm_device_open(kernel_exchange, &d, &request);
    assert(device);
    struct cm_context *ctx = cm_device_context(device, NULL, 1, bits == 32 ? 8 : 0, stencil ? 8 : 0);
    if (!ctx) { fprintf(stderr, "%s %d-bit: context creation failed (refused %u)\n", chip->name, bits, refused); abort(); }
    assert(gpu.triangles >= bootstrap_triangles + 2 && !kernel_swaps);
    GLfloat default_colour[4];
    glGetFloatv(GL_CURRENT_COLOR, default_colour);
    assert(default_colour[0] == 1 && default_colour[1] == 1 && default_colour[2] == 1 && default_colour[3] == 1);
    GLint default_matrix;
    glGetIntegerv(GL_MATRIX_MODE, &default_matrix);
    assert(default_matrix == GL_MODELVIEW); /* disposable check did not modify app GL state */
    if (small) {
        assert(glGetError() == GL_NO_ERROR && !gpu.raster_errors && !refused);
        cm_destroy(ctx); cm_device_close(device);
        struct nv_mesa_stats st;
        nv_mesa_get_stats(nv, &st);
        assert(st.channels == 2 && !nv_mesa_destroy(nv));
        assert(!live_allocs && !gpu.pages_live);
        munmap(cookie, 16u << 20); nvgm_free(&gpu);
        printf("%s %ux%u: automatic small-drawable bootstrap, fresh app state, sticky dropped-draw refusal, clean unload PASS\n", chip->name, w, h);
        return;
    }
    const char *renderer = (const char *)glGetString(GL_RENDERER);
    gpu.drop_triangles = 1;
    assert(cm_nouveau_admission_triangle(ctx, w, h) == -EIO); /* fence success is insufficient */
    gpu.drop_triangles = 0;
    gpu.smear_triangles = 1;
    assert(cm_nouveau_admission_triangle(ctx, w, h) == -EIO); /* exterior corruption */
    gpu.smear_triangles = 0;
    assert(cm_nouveau_admission_triangle(NULL, w, h) == -EINVAL);
    assert(cm_nouveau_admission_triangle(ctx, 0, h) == -EINVAL);
    if (cm_nouveau_admission_triangle(ctx, w, h) || !functional_triangle(w, h) || !gpu.triangles || !gpu.fragments || gpu.raster_errors) {
        fprintf(stderr, "%s %d-bit: triangle read-back failed: triangles=%u fragments=%u errors=%u\n",
                chip->name, bits, gpu.triangles, gpu.fragments, gpu.raster_errors);
        abort();
    }
    printf("%s %d-bit: automatic device bootstrap, fresh app state, sticky draw refusals, rendered interior/exterior, Gouraud/scissor PASS\n", chip->name, bits);
    gpu.raster_enabled = 0; /* advanced cases below check methods, not pixels */
    GLuint t0 = texture(64, 0xff8040c0u), t1 = texture(32, 0x80ffffffu);
    for (unsigned n = 0; n < 4; n++) {
        frame(n, t0, t1, stencil);
        assert(glGetError() == GL_NO_ERROR);
        assert(cm_swap(ctx) == 0);
    }
    uint32_t sub[16 * 16];
    for (unsigned i = 0; i < 256; i++) sub[i] = 0xff00ff00u;
    glBindTexture(GL_TEXTURE_2D, t0); glTexSubImage2D(GL_TEXTURE_2D, 0, 8, 8, 16, 16, GL_RGBA, GL_UNSIGNED_BYTE, sub);
    frame(4, t0, t1, stencil);
    glFinish();
    struct nv_mesa_stats st;
    nv_mesa_get_stats(nv, &st);
    uint64_t reads = st.bo_reads;
    uint32_t px[4] = {0};
    glReadPixels(0, 0, 2, 2, GL_RGBA, GL_UNSIGNED_BYTE, px);
    assert(glGetError() == GL_NO_ERROR);
    assert(cm_swap(ctx) == 0);
    nv_mesa_get_stats(nv, &st);
    struct cm_cost cost;
    cm_get_cost(ctx, &cost);
    if (cost.error || cost.fallback_mask >= 2 || !gpu.draws || !gpu.class_methods[chip->tri_class] || kernel_swaps != 5 ||
        st.swaps != 5 || st.bo_reads <= reads || refused || gpu.pusher_errors || gpu.dma_faults) {
        fprintf(stderr, "%s %d-bit: error %d fallback %u draws %u 3d-methods %u swaps %u/%llu reads %llu refused %u "
                "pusher %u dma %u\n", chip->name, bits, cost.error, cost.fallback_mask, gpu.draws,
                gpu.class_methods[chip->tri_class], kernel_swaps, (unsigned long long)st.swaps,
                (unsigned long long)st.bo_reads, refused, gpu.pusher_errors, gpu.dma_faults);
        abort();
    }
    printf("%s %d-bit Z%u: %s; %llu pushbufs, %u methods (%u on class %04x), %u draws, %u blits, %llu interrupts, "
           "%u context switches, %u PGRAPH software methods, %u TTM/M2MF copies, %llu BO writes, %llu BO reads PASS\n",
           chip->name, bits, zbits, renderer, (unsigned long long)st.pushbufs, gpu.methods, gpu.class_methods[chip->tri_class],
           chip->tri_class, gpu.draws, gpu.blits, (unsigned long long)st.interrupts, gpu.ctx_switches, gpu.sw_traps,
           gpu.m2mf_copies, (unsigned long long)st.bo_writes, (unsigned long long)st.bo_reads);
    if (agp_fault) {
        assert(gpu.agp_fetches && model_agp.acquired && model_agp.binds && master);
        if (agp_fault == 1) {
            gpu.hung = 1;
            assert(!nv_mesa_swap(nv)); /* asynchronous queue; next round trip observes the timeout */
            assert(nv_mesa_swap(nv) == -EIO && !master);
        } else {
            gpu.bus_fault = 1;
            assert(nv_mesa_poll(nv) == -EIO && !master);
        }
        assert(nv_mesa_destroy(nv) == -EIO && nv_mesa_unload_ready() == -EBUSY);
        assert(model_agp.acquired && gpu.pages_live && live_allocs);
        assert(nv_mesa_poll(nv) == -EIO);
        /* The application still exits after device loss: its GL context and
         * DRM file close against the quarantined port, which keeps refusing
         * work and retains its kernel, page and AGP backing. */
        glDeleteTextures(1, &t0); glDeleteTextures(1, &t1);
        cm_destroy(ctx);
        cm_device_close(device);
        assert(nv_mesa_unload_ready() == -EBUSY && model_agp.acquired && gpu.pages_live && live_allocs);
        assert(nv_mesa_poll(nv) == -EIO && !master);
        printf("AGP rendered then %s: DMA off, client exit, GATT/pages/bridge retained, unload/reload refused PASS\n",
               agp_fault == 1 ? "hung" : "bus fault");
        return; /* intentional boot quarantine */
    }
    glDeleteTextures(1, &t0); glDeleteTextures(1, &t1);
    cm_destroy(ctx);
    cm_device_close(device);
    nv_mesa_get_stats(nv, &st);
    assert(st.channels == (ddx_display ? 3u : 2u)); /* exact channel-set oracle is also checked in the kernel */
    if (native_display) {
        assert(!nv_mesa_present(nv));
        /* A new borrow must run the disposable checker again; the native
         * port, saved mode, server channel and published front survive. */
        assert(!nv_mesa_drawable_release(nv));
        if (retained_pm) {
            assert(!(ddx_display ? nv_mesa_display_cpu(nv,0) : nv_mesa_kms_cpu(nv,1,&scanout)));
            unsigned binds_before=use_agp ? model_agp.binds : 0;
            /* fx-gpunv review r1 finding 4: the transient refusals of a vblank wait answer -EAGAIN, never
             * the 3 s bound's -EBUSY: the drawable given back (the scanout not lent to a client), then
             * the device in Stand by, at both poll steps. */
            struct nv_mesa_vblank vb={1,0,0,0};
            assert(nv_mesa_wait_vblank(nv,&vb,1)==-EAGAIN && nv_mesa_wait_vblank(nv,&vb,2)==-EAGAIN);
            assert(!nv_mesa_suspend(nv) && !pm_model.heap_live && pm_model.releases==1);
            assert(nv_mesa_wait_vblank(nv,&vb,1)==-EAGAIN && nv_mesa_wait_vblank(nv,&vb,2)==-EAGAIN);
            assert(!nv_mesa_resume(nv,&scanout) && pm_model.heap_live && pm_model.acquisitions==1);
            if (use_agp) assert(model_agp.binds>binds_before && model_agp.acquired);
            assert(!(ddx_display ? nv_mesa_display_cpu(nv,1) : nv_mesa_kms_cpu(nv,0,&scanout)));
        }
        struct nv_mesa_config drawable = {.width=w,.height=h,.cpp=cpp,.zcpp=zcpp};
        assert(!nv_mesa_drawable_acquire(nv, &drawable));
        int32_t premature=0;
        struct { struct cm_nouveau_wire w; int32_t result; } wire={
            {CM_NOUVEAU_WIRE_VERSION,CM_NOUVEAU_ADMISSION,sizeof(int32_t),0},premature};
        assert(nv_mesa_wire(nv,CM_NOUVEAU_ADMISSION,&wire,sizeof(wire))==-EINVAL);
        struct cm_device *again=cm_device_open(kernel_exchange,&d,&request);
        assert(again);
        gpu.raster_enabled=1;
        struct cm_context *fresh=cm_device_context(again,NULL,1,bits==32?8:0,stencil?8:0);
        assert(fresh && !cm_nouveau_admission_triangle(fresh,w,h));
        cm_destroy(fresh);cm_device_close(again);
        if (retained_pm) printf("%s: %s retained PM -> fresh complete Mesa context/triangle/readback PASS\n",chip->name,use_agp ? "requester AGP" : "PCI GART");
        assert(!nv_mesa_drawable_release(nv));
        if (ddx_display) {
#ifdef NVGM_DDX
            assert(!nouveau_ddx_vieux_model_end(ddx));
#endif
        } else assert(!nv_mesa_kms_cpu(nv,1,&scanout) && !nv_mesa_kms_restore(nv));
    }
    assert(!nv_mesa_destroy(nv));
    assert(!live_allocs && !gpu.pages_live && !master);
    if (use_agp) model_agp_fini();
    munmap(cookie, 16u << 20);
    nvgm_free(&gpu);
}

int main(int argc, char **argv)
{
    ddx_display = argc > 1 && strstr(argv[1], "ddx") != NULL;
    retained_pm = argc > 1 && strstr(argv[1], "pm") != NULL;
    native_display = ddx_display || retained_pm || (argc > 1 && !strcmp(argv[1], "--native"));
    use_agp = argc > 1 && !strncmp(argv[1], "--agp", 5);
    agp_fault = argc > 1 ? (!strcmp(argv[1], "--agp-hang") ? 1 : !strcmp(argv[1], "--agp-bus") ? 2 : 0) : 0;
    if (agp_fault) {
        assert(argc == 3); unsigned chip = (unsigned)atoi(argv[2]); assert(chip < 10);
        run(&chips[chip], 32, 0, 160, 120); return 0;
    }
    setvbuf(stdout, NULL, _IOLBF, 0);
    for (unsigned i = 0; i < sizeof(chips) / sizeof(chips[0]); i++) { run(&chips[i], 32, 0, 160, 120); run(&chips[i], 16, 0, 160, 120); }
    run(&chips[0], 32, 16, 160, 120); run(&chips[2], 32, 16, 160, 120); run(&chips[7], 32, 16, 160, 120);
    if (use_agp || native_display) return 0;
    const unsigned tiny_chips[] = {0, 3, 7};
    for (unsigned i = 0; i < 3; i++) {
        run(&chips[tiny_chips[i]], 32, 0, 1, 1);
        run(&chips[tiny_chips[i]], 16, 0, 2, 3);
        run(&chips[tiny_chips[i]], 32, 0, 15, 7);
    }
    puts("mesa nouveau -> Linux v3.3 nouveau DRM port: complete Mesa 7.11.2 nouveau_vieux on NV04-NV2x end to end PASS");
    return 0;
}
