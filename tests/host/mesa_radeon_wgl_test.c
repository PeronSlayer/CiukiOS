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
BOOL w32_user_gl_target(DWORD dc, DWORD *v)
{
    if (dc != model.dc) return 0;
    v[0] = 640; v[1] = 480; v[2] = 7; v[3] = !window_model.on;
    return 1;
}
BOOL w32_user_gl_damage(DWORD dc) { if (window_model.on && dc == model.dc) window_model.damage++; return dc == model.dc; }
BOOL w32_user_display_mode(DWORD *v) { v[0] = 640; v[1] = 480; v[2] = 32; return 1; }
#include <w32/display_lease.h>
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
    model.opens++;
    return 0;
}
static int guards(void *ctx, const struct radeon_mesa_config *c) { (void)c; return idle(ctx); }
static int release(void *ctx) { (void)ctx; model.releases++; return 0; }
int gl_mesa_host_exchange(struct ciuki_w32_render3d_args *a, void *data)
{
    int window_refused = window_model_open(a); /* fx-d3dsav round 5 */
    if (window_refused) return window_refused;
    struct fb_device fb = {.width = 640, .height = 480, .bpp = 32, .pitch = 2560, .generation = model.generation};
    int lease = a->token == model.token && a->generation == model.generation;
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

static void session(const char *name, uint32_t pci, uint32_t family, int r200)
{
    memset(&model.gpu, 0, sizeof(model.gpu));
    model.gpu.r200 = (uint32_t)r200;
    model.gpu.vram = calloc(1, 0x1000000);
    model.gpu.gart = calloc(1, RADEON_MESA_HEAP_BYTES);
    assert(model.gpu.vram && model.gpu.gart);
    model.token = 11; model.generation = 12; model.qualified = 1; model.no_lease = 0;
    model.opens = model.releases = 0;
    struct radeon_mesa_owner owner = {.transport = {.ctx = &model.gpu, .submit = submit, .idle = idle,
        .gart_write = gart_write, .memory = memory_transfer, .gart_write_user = gart_write_user},
        .chip = {.pci_id = pci, .family = family, .r200 = (uint32_t)r200, .mc_fb_location = TEST_MC_FB_LOCATION,
                 .config_aper_size = 0x04000000u},
        .generation = 12, .ready = 1, .initialize = initialize, .guards = guards, .release = release};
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
    window_model_case("Radeon", model.dc, model.service, &model.opens, 0); /* fx-d3dsav round 5 */
    HGLRC rc = wglCreateContext(model.dc);
    assert(rc && wglMakeCurrent(model.dc, rc));
    assert(gl_current()->mesa_private && model.opens == 1);
    /* fx-cxwglswap: this integration head has no kernel vblank callback.
     * Procedure lookup and both WGL strings must reflect that absence. */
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
    assert(DeleteDC(model.dc));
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
    /* fx-q3cpu round 5: a 32-bit build sends every command as CONTROL_REF;
     * command buffers, textures and GART bytes are copied by the kernel
     * once, where upstream copies them. */
    printf("Radeon wire: %u CONTROL_REF, %u inline CONTROL, %llu data bytes read (%s build)\n", drm_model.refs,
           drm_model.controls, (unsigned long long)drm_model.data_read, sizeof(void *) == 4 ? "32-bit" : "64-bit");
    assert(sizeof(void *) == 4 ? drm_model.refs && !drm_model.controls && drm_model.data_read : drm_model.controls && !drm_model.refs);
    return 0;
}
