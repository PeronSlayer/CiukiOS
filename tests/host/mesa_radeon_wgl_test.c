/* SPDX-License-Identifier: MIT
 * fx-gap61 (G5): production WGL stdcall front end -> shared Mesa (R100 and
 * R200 drivers) -> copied DRM dispatcher -> radeon2d/mesa_owner.c -> the
 * original Linux v4.4 radeon verifier -> independent CP decoder. Display
 * lease and the owner transport are mocked; no hardware timing is inferred. */
#include "sdk/win32/opengl32/internal.h"
#include "sdk/win32/opengl32/mesa.h"
#undef NDEBUG
#include <assert.h>
#include <ciuki/w32_diagnostics.h>
#include <ciuki/present_abi.h>
#define GL_TEXTURE1_ARB (GL_TEXTURE0_ARB + 1)
#include "tests/host/win32/gdi32/support.h"
#include "radeon_drm.h"
#include "mesa_radeon_mock.h"
#include "tests/host/drm_transport_model.h"
#include "src/kernel/drivers/video/radeon2d/radeon3d.h"
#include "src/kernel/drivers/video/radeon2d/mesa_owner.h"
#include "src/kernel/drivers/video/drm/dri1_irq.h"
#include "src/kernel/drivers/video/drm/drm.h"
#include "src/kernel/drivers/video/render3d.h"
#include <ciuki/fbdev.h>
#include "mesa_window_refusal.h" /* fx-d3dsav round 5 */
static struct {
    struct mock gpu;
    struct render3d_service *service;
    unsigned opens, releases;
    unsigned token, generation;
    int qualified, no_lease;
    HDC dc;
} model;
static const struct ciuki_w32_compat empty_compat;
const struct ciuki_w32_compat *w32_shim_current(void) { return &empty_compat; }
int w32_strcmp(const char *a, const char *b) { return strcmp(a, b); }
void w32_diag(const char *event, const char *module, const char *detail) { (void)event; (void)module; (void)detail; }
#include "mesa_caps_extent.h" /* fx-gtad3d */
BOOL w32_user_gl_target(DWORD dc, DWORD *v)
{ if (caps_extent_target(dc, v)) return 1;
    if (dc != model.dc) return 0;
    v[0] = 640; v[1] = 480; v[2] = 7; v[3] = !window_model.on;
    return 1;
}
BOOL w32_user_gl_damage(DWORD dc) { if (window_model.on && dc == model.dc) window_model.damage++; return dc == model.dc; }
BOOL w32_user_display_mode(DWORD *v) { v[0] = 640; v[1] = 480; v[2] = 32; return 1; }
#include <w32/display_lease.h>
#include "mesa_open_sequence.h" /* fx-i740 round 6 */
int32_t w32_user_display_lease(uintptr_t window, DWORD w, DWORD h, DWORD bpp, struct dd_lease *l)
{
    assert(window == 7);
    *l = (struct dd_lease){!model.no_lease, model.token, model.generation, w, h, bpp, w * (bpp / 8),
                           bpp == 32 ? 1u : bpp == 16 ? 2u : 4u};
    return 0;
}
void w32_user_display_release(uintptr_t window) { assert(window == 7); }
int32_t gl_host_display_frame(struct ciuki_w32_display_args *a, const void *p) { (void)p; a->result = 1; return 0; }
static bool qualified(void *ctx, uint32_t generation) { (void)ctx; return model.qualified && generation == model.generation; }
static int initialize(void *ctx, const struct radeon_mesa_config *c)
{
    struct mock *m = ctx;
    m->config = *c;
    /* fx-gpuhist round 24: the owner's initialize starts the original CP lifecycle for this client, whose
     * radeon_cp_init_ring_buffer zeroes LAST_FRAME/LAST_DISPATCH/LAST_CLEAR (Linux v4.4 radeon_cp.c 838-844);
     * the window case's client now precedes the full-screen one in each session, so the model does too. */
    assert(!m->async.count);
    m->registers[0x15e0 / 4] = m->registers[0x15e4 / 4] = m->registers[0x15e8 / 4] = 0;
    model.opens++;
    return 0;
}
static int guards(void *ctx, const struct radeon_mesa_config *c) { (void)c; return idle(ctx); }
static int release(void *ctx) { (void)ctx; model.releases++; return 0; }
/* fx-legacydrm round 5: the radeon transport's drm_wait_vblank_ioctl (the
 * shared DRI1 core) as a counter; a target ahead is reached at once. */
static struct { uint32_t count; unsigned queries, waits, calls; int fail; } vbl;
static int model_vblank(void *ctx, struct dri1_wait_vblank *w)
{
    (void)ctx;
    vbl.calls++;
    if (vbl.fail) return vbl.fail;
    if (w->type & ~DRI1_VBLANK_RELATIVE) return -22;
    int relative = (w->type & DRI1_VBLANK_RELATIVE) != 0;
    uint32_t want = relative ? vbl.count + w->sequence : w->sequence;
    if (relative && !w->sequence) vbl.queries++;
    else { vbl.waits++; if ((int32_t)(want - vbl.count) > 0) vbl.count = want; }
    w->type &= ~DRI1_VBLANK_RELATIVE;
    w->sequence = vbl.count;
    return 0;
}

int gl_mesa_host_exchange(struct ciuki_w32_render3d_args *a, void *data)
{
    open_sequence_note(a); /* fx-i740 round 6 */
    struct fb_device fb = {.width = 640, .height = 480, .bpp = 32, .pitch = 2560, .generation = model.generation};
    int window_result; /* fx-d3dsav round 5; fx-gpuhist round 24: the window drawable's side */
    if (window_model_request(a, &fb, &window_result)) return window_result;
    int lease = (a->token == model.token && a->generation == model.generation) || window_model_lease(a);
    /* fx-q3cpu round 5: through the production transport's copies. */
    int e = drm_model_dispatch(model.service, 10, a, data, &fb, lease);
    if (e) fprintf(stderr, "DRM kind=%u command=%#x bytes=%u error=%d\n", a->kind, a->resource, a->bytes, e);
    return e;
}
static void triangle(void)
{
    w32_glBegin(GL_TRIANGLES); w32_glColor4f(1, .5f, .25f, .5f);
    w32_glMultiTexCoord2fARB(GL_TEXTURE0_ARB, 0, 0); w32_glMultiTexCoord2fARB(GL_TEXTURE1_ARB, 0, 0); w32_glVertex3f(-.5f, -.5f, 0);
    w32_glMultiTexCoord2fARB(GL_TEXTURE0_ARB, 1, 0); w32_glMultiTexCoord2fARB(GL_TEXTURE1_ARB, 1, 0); w32_glVertex3f(.5f, -.5f, 0);
    w32_glMultiTexCoord2fARB(GL_TEXTURE0_ARB, 0, 1); w32_glMultiTexCoord2fARB(GL_TEXTURE1_ARB, 0, 1); w32_glVertex3f(-.5f, .5f, 0);
    w32_glEnd();
}

/* fx-legacydrm round 5: the session over the asynchronous transport (the
 * mock's late engine as the owner's queue/ages). */
static int async_session;
static void session(const char *name, uint32_t pci, uint32_t family, int r200)
{
    memset(&model.gpu, 0, sizeof(model.gpu));
    if (async_session) { model.gpu.async.on = 1; model.gpu.async.lag = 24; model.gpu.async.tick_every = 64; }
    model.gpu.r200 = (uint32_t)r200;
    model.gpu.vram = calloc(1, 0x1000000);
    model.gpu.gart = calloc(1, RADEON_MESA_HEAP_BYTES);
    assert(model.gpu.vram && model.gpu.gart);
    model.token = 11; model.generation = 12; model.qualified = 1; model.no_lease = 0;
    model.opens = model.releases = 0;
    static unsigned sessions; /* fx-i740 round 6: the module is selected once per process */
    open_sequence_reset();
    struct radeon_mesa_owner owner = {.transport = {.ctx = &model.gpu, .submit = submit, .idle = idle,
        .gart_write = gart_write, .memory = memory_transfer, .gart_write_user = gart_write_user},
        .chip = {.pci_id = pci, .family = family, .r200 = (uint32_t)r200, .mc_fb_location = TEST_MC_FB_LOCATION,
                 .config_aper_size = 0x04000000u},
        .generation = 12, .ready = 1, .initialize = initialize, .guards = guards, .release = release};
    if (async_session) {
        owner.transport.queue = mock_queue;
        owner.transport.ages = mock_ages;
    }
    unsigned ages_before = drm_model.ages;
    struct radeon_engine engine = {.fb = {.width = 640, .height = 480, .bpp = 32, .pitch = 2560}};
    struct radeon3d_device device = {.mesa_owner = &owner, .engine = &engine};
    const struct render3d_backend backend = {.drm = &radeon_mesa_drm_driver, .qualified = qualified};
    model.service = calloc(1, sizeof(*model.service));
    assert(model.service);
    model.service->backend = &backend; model.service->admission = true; model.service->generation = 12;
    model.service->host = (struct render3d_host){.ctx = &model.gpu, .alloc = allocate, .free = deallocate};
    model.service->device = &device; model.service->heap_first = 0x200000; model.service->heap_end = 0x1000000;
    static uint32_t pixels[640 * 480];
    struct w32_dib dib = test_dib(pixels, 640, 480, 32, 0, 1);
    model.dc = w32_gdi_surface_dc(&dib, (POINT){0}, 0, 0);
    assert(model.dc);
    PIXELFORMATDESCRIPTOR pfd = {.nSize = 40, .nVersion = 1, .dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER,
        .iPixelType = PFD_TYPE_RGBA, .cColorBits = 32, .cDepthBits = 24, .cStencilBits = 8};
    int format = ChoosePixelFormat(model.dc, &pfd);
    assert(format && SetPixelFormat(model.dc, format, &pfd));
    model.gpu.windowing = 1; /* fx-gpuhist round 24 */
    window_model_case("Radeon", model.dc, model.service, &model.opens, 0); /* fx-d3dsav round 5 */
    /* fx-gpuhist round 24: two swaps as PRESENT_WINDOW, two boxes each, through the real mesa_owner.c and the verifier's
     * per-box swap blits; the window's client was opened, swapped twice in its planes and released; the counters below
     * start from the full-screen case. */
    assert(model.gpu.window_blits == 4 && model.opens == 1 && model.releases == 1 && model.gpu.swaps == 2 && !model.gpu.presents);
    model.gpu.windowing = 0; model.opens = model.releases = 0; model.gpu.swaps = 0;
    HGLRC rc = wglCreateContext(model.dc);
    assert(rc && wglMakeCurrent(model.dc, rc));
    /* fx-i740 round 6: the first session's QUERY selects the classic module;
     * later sessions of the process add no QUERY */
    open_sequence_first("Radeon", sessions++ ? "OCO" : "QOCO"); /* fx-gpumerge round 4: the window context OPEN/CLOSE */
    assert(gl_current()->mesa_private && model.opens == 1);
    /* fx-cxwglswap, fx-legacydrm round 5: the device has the kernel's wait
     * hook, but this owner installed no interrupt (IRQ_NR 0): procedure
     * lookup and both WGL strings show no swap control. */
    const char *(W32API *wgl_ext)(void)=wglGetProcAddress("wglGetExtensionsStringEXT");
    const char *(W32API *wgl_arb)(HDC)=wglGetProcAddress("wglGetExtensionsStringARB");
    assert(wgl_ext && wgl_arb && !strstr(wgl_ext(),"WGL_EXT_swap_control"));
    assert(!strcmp(wgl_ext(),wgl_arb(model.dc)));
    assert(!wglGetProcAddress("wglSwapIntervalEXT") && !wglGetProcAddress("wglGetSwapIntervalEXT"));

    printf("Mesa vendor=%s renderer=%s\n", w32_glGetString(GL_VENDOR), w32_glGetString(GL_RENDERER));
    w32_glViewport(0, 0, 640, 480);
    w32_glEnable(GL_DEPTH_TEST); w32_glDepthFunc(GL_LEQUAL); w32_glEnable(GL_BLEND);
    w32_glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    GLuint textures[2];
    w32_glGenTextures(2, textures);
    for (unsigned unit = 0; unit < 2; unit++) {
        unsigned side = unit ? 8 : 256;
        uint32_t *data = malloc(side * side * 4);
        assert(data);
        for (unsigned i = 0; i < side * side; i++) data[i] = 0xff000000u | (i * 2654435761u >> 8);
        w32_glActiveTextureARB(GL_TEXTURE0_ARB + unit);
        w32_glBindTexture(GL_TEXTURE_2D, textures[unit]);
        w32_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        w32_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        w32_glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
        w32_glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, side, side, 0, GL_RGBA, GL_UNSIGNED_BYTE, data);
        w32_glEnable(GL_TEXTURE_2D);
        free(data);
    }
    uint64_t uploaded = 0;
    for (unsigned frame = 0; frame < 10; frame++) {
        w32_glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        triangle();
        GLenum error = w32_glGetError();
        if (error) fprintf(stderr, "GL error=0x%x before swap\n", error);
        assert(error == GL_NO_ERROR && w32_gl_swap(model.dc));
        struct cm_cost cost;
        cm_get_cost(gl_mesa_context(gl_current()), &cost);
        assert(!cost.error && !cost.fallback_mask && !cost.software_spans);
        if (!frame) uploaded = model.gpu.uploaded;
        else assert(model.gpu.uploaded == uploaded); /* resident textures stay resident */
    }
    printf("WGL %s: %u presents, %u draws, %u swaps, %llu upload bytes, %u GART writes (%u read from the caller once)\n", name,
           model.gpu.presents, model.gpu.draws, model.gpu.swaps, (unsigned long long)uploaded, model.gpu.gart_writes,
           model.gpu.gart_user_writes);
    assert(model.gpu.presents == 10 && model.gpu.draws >= 10 && model.gpu.swaps == 10 && uploaded);
    /* fx-q3cpu round 6: a 32-bit client sends every command as CONTROL_REF,
     * so every GART write is the one copy from the caller; the 64-bit model
     * keeps the inline record (its payload is already in the kernel copy). */
    if (sizeof(void *) == 4) assert(model.gpu.gart_writes && model.gpu.gart_user_writes == model.gpu.gart_writes);
    else assert(!model.gpu.gart_user_writes);
    if (async_session) {
        /* fx-legacydrm round 5: the texture re-specified while the engine
         * still runs the frames that sample it: Mesa's legacy BO manager
         * waits for its age (usleep -> CIUKI_DRM_AGES through device.c and
         * the kernel handler) before writing it again. */
        uint32_t *data = malloc(256 * 256 * 4);
        assert(data);
        w32_glActiveTextureARB(GL_TEXTURE0_ARB);
        w32_glBindTexture(GL_TEXTURE_2D, textures[0]);
        for (unsigned frame = 0; frame < 4; frame++) {
            for (unsigned i = 0; i < 256 * 256; i++) data[i] = 0xff000000u | (i * 2246822519u >> 8) | frame;
            w32_glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 256, 256, 0, GL_RGBA, GL_UNSIGNED_BYTE, data);
            w32_glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
            triangle();
            assert(w32_glGetError() == GL_NO_ERROR && w32_gl_swap(model.dc));
        }
        free(data);
    }
    /* Software spans through the shared device. Mesa's radeon drivers draw
     * pixels with meta (GPU quads, not rasterised by this decoder); reads
     * use swrast spans on the static back buffer: a word placed in VRAM at
     * GL (320, 240) is read back, and the span write-back leaves VRAM as it
     * was. */
    w32_glFinish();
    unsigned char *at = model.gpu.vram + model.gpu.config.back + (479u - 240u) * model.gpu.config.color_pitch + 320u * 4u;
    const uint32_t argb = 0xff563412u;
    memcpy(at, &argb, 4);
    uint32_t readback = 0;
    w32_glReadBuffer(GL_BACK);
    w32_glReadPixels(320, 240, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, &readback);
    assert(readback == 0xff123456u); /* R, G, B, A bytes */
    uint32_t after;
    memcpy(&after, at, 4);
    assert(after == argb);
    struct cm_cost spans;
    cm_get_cost(gl_mesa_context(gl_current()), &spans);
    assert(!spans.error && spans.software_spans && w32_glGetError() == GL_NO_ERROR);
    /* A shared context reuses the device and the share group. */
    HGLRC peer = wglCreateContext(model.dc);
    assert(peer && wglShareLists(rc, peer));
    assert(wglMakeCurrent(model.dc, peer) && w32_glIsTexture(textures[0]));
    w32_glViewport(0, 0, 640, 480);
    w32_glBindTexture(GL_TEXTURE_2D, textures[0]); w32_glEnable(GL_TEXTURE_2D);
    unsigned draws = model.gpu.draws;
    triangle();
    assert(w32_glGetError() == GL_NO_ERROR && w32_gl_swap(model.dc));
    assert(model.gpu.draws > draws && model.opens == 1);
    assert(wglMakeCurrent(model.dc, rc) && wglDeleteContext(peer) && !model.releases);
    w32_glDeleteTextures(2, textures);
    assert(wglMakeCurrent(0, 0) && wglDeleteContext(rc));
    assert(!model.service->drm && model.releases == 1);
    /* No lease or no qualification: the existing provider keeps the context. */
    model.qualified = 0;
    rc = wglCreateContext(model.dc);
    assert(rc && wglMakeCurrent(model.dc, rc) && !gl_current()->mesa_private && model.opens == 1);
    assert(wglMakeCurrent(0, 0) && wglDeleteContext(rc));
    {
        /* fx-legacydrm round 5 + fx-cxwglswap, end to end: the module's
         * interrupt installed (IRQ_NR 11). WGL -> Mesa driWaitForVBlank ->
         * libdrm drmWaitVBlank -> cm_device CIUKI_DRM_WAIT_VBLANK -> the
         * transport's copies -> drm_wait_vblank -> radeon owner -> the
         * module's wait. */
        model.qualified = 1;
        owner.irq = 11; owner.wait_vblank = model_vblank;
        memset(&vbl, 0, sizeof(vbl));
        rc = wglCreateContext(model.dc);
        assert(rc && wglMakeCurrent(model.dc, rc) && gl_current()->mesa_private && model.opens == 2);
        const char *(W32API *ext)(void) = wglGetProcAddress("wglGetExtensionsStringEXT");
        BOOL (W32API *set_interval)(int) = wglGetProcAddress("wglSwapIntervalEXT");
        int (W32API *get_interval)(void) = wglGetProcAddress("wglGetSwapIntervalEXT");
        assert(ext && strstr(ext(), "WGL_EXT_swap_control") && set_interval && get_interval && get_interval() == 1);
        w32_glViewport(0, 0, 640, 480);
        unsigned presents = model.gpu.presents, kernel = drm_model.vblank_waits;
        triangle();
        assert(w32_gl_swap(model.dc) && model.gpu.presents == presents + 1);
        assert(vbl.waits == 1 && vbl.count == 1 && vbl.queries == 2 && drm_model.vblank_waits == kernel + 3);
        assert(set_interval(2) && get_interval() == 2);
        triangle();
        assert(w32_gl_swap(model.dc) && vbl.waits == 2 && vbl.count == 3);
        assert(set_interval(0));
        unsigned calls = vbl.calls;
        triangle();
        assert(w32_gl_swap(model.dc) && vbl.calls == calls && model.gpu.presents == presents + 3);
        assert(set_interval(1));
        vbl.fail = -16; calls = vbl.calls;
        triangle();
        assert(w32_gl_swap(model.dc) && model.gpu.presents == presents + 4 && vbl.calls == calls + 1);
        vbl.fail = 0; calls = vbl.calls;
        assert(!strstr(ext(), "WGL_EXT_swap_control") && !wglGetProcAddress("wglSwapIntervalEXT") && !set_interval(1));
        triangle();
        assert(w32_gl_swap(model.dc) && vbl.calls == calls && model.gpu.presents == presents + 5);
        assert(w32_glGetError() == GL_NO_ERROR);
        assert(wglMakeCurrent(0, 0) && wglDeleteContext(rc) && !model.service->drm);
        printf("WGL %s swap control end to end on the kernel handler (IRQ_NR 11): interval 1/2/0, timeout fallback "
               "presents and withdraws PASS\n", name);
    }
    caps_extent_case(name, 32, model.service); /* fx-gtad3d */
    assert(DeleteDC(model.dc));
    if (async_session) {
        /* Every queued submission ran; the GL client's register copy was
         * refreshed through device.c -> CIUKI_DRM_AGES -> drm_ages ->
         * mesa_owner.c ages_op while Mesa waited for its buffers. */
        printf("WGL %s asynchronous CP: %u queued submissions (engine up to %u behind), waits: %u buffer, %u frame, "
               "%u IRQ, %u CIUKI_DRM_AGES through the kernel handler, %u DMA copies and %u GART writes checked PASS\n",
               name, model.gpu.async.queued, model.gpu.async.max_pending, model.gpu.async.buffer_waits,
               model.gpu.async.frame_waits, model.gpu.async.irq_waits, drm_model.ages - ages_before,
               model.gpu.async.dma_checked, model.gpu.async.gart_checked);
        assert(model.gpu.async.queued && !model.gpu.async.count && model.gpu.async.frame_waits);
        assert(model.gpu.async.max_pending >= 2 && drm_model.ages > ages_before);
    }
    test_reset();
    free(model.service);
    free(model.gpu.vram); free(model.gpu.gart); free(model.gpu.saved);
    assert(!model.gpu.allocations);
    printf("WGL -> shared Mesa %s -> copied DRM -> original Linux radeon verifier: 10 GPU frames presented through the "
           "original swap, resident textures, software span read and write-back, one DRI screen for a share group, "
           "release and software fallback without qualification PASS\n", name);
}

int main(void)
{
    setbuf(stdout, NULL);
    session("R100 (RV200)", 0x5157, FAMILY_RV200, 0);
    session("R200", 0x514C, FAMILY_R200, 1);
    async_session = 1;
    session("R200 (asynchronous CP)", 0x514C, FAMILY_R200, 1);
    async_session = 0;
    /* fx-q3cpu round 5: a 32-bit build sends every command as CONTROL_REF;
     * command buffers, textures and GART bytes are copied by the kernel
     * once, where upstream copies them. */
    printf("Radeon wire: %u CONTROL_REF, %u inline CONTROL, %llu data bytes read (%s build)\n", drm_model.refs,
           drm_model.controls, (unsigned long long)drm_model.data_read, sizeof(void *) == 4 ? "32-bit" : "64-bit");
    assert(sizeof(void *) == 4 ? drm_model.refs && !drm_model.controls && drm_model.data_read : drm_model.controls && !drm_model.refs);
    return 0;
}
