/* SPDX-License-Identifier: MIT
 * fx-gap61 (G5): production WGL stdcall front end -> shared Mesa -> the
 * complete Mesa 7.11.2 tdfx driver over the complete Glide3x h5 DRI library
 * -> copied DRM wire -> the tdfx DRM module (mesa_owner.c, the Linux v6.2
 * tdfx id table), the command-FIFO verifier (mesa_drm.c) and transport
 * (mesa_transport.c) -> an independent chip model (mesa_tdfx_mock.h).
 * Display lease and MMIO are mocked; no raster, timing or hardware claim.
 * Glide keeps one board per process, so each chip runs in its own process.
 * The H1 GL harness is the Half-Life hw.dll workload (mesa_hlgl.inc). */
#include "sdk/win32/opengl32/internal.h"
#include "sdk/win32/opengl32/mesa.h"
#undef NDEBUG
#include <assert.h>
#include <ciuki/w32_diagnostics.h>
#include <ciuki/present_abi.h>
#define GL_TEXTURE1_ARB (GL_TEXTURE0_ARB+1)
#include "tests/host/win32/gdi32/support.h"
#include "ciuki_mesa.h"
#include "mesa_tdfx_mock.h"
#include "src/kernel/drivers/video/drm/drm.h"
#include "src/kernel/drivers/video/render3d.h"
#include <ciuki/fbdev.h>
/* <unistd.h>/<sys/wait.h> clash with abi.h's signal and sysconf names. */
extern int fork(void);
extern int waitpid(int, int *, int);
#define WINDOW_MODEL_CAPS 1 /* fx-d3dsav round 6: the model answers the read-only QUERY */
#include "mesa_window_refusal.h" /* fx-d3dsav round 5 */
static struct {
    struct { unsigned rejected, triangles; } gpu;   /* mesa_hlgl.inc's view */
    struct chip *chip;
    struct tdfx_mesa_owner owner;
    struct render3d_service *service;
    struct render3d_backend backend;
    unsigned presents, opens, closes, submits;
    unsigned token, generation;
    int qualified, no_lease;
    uint16_t device;
    HDC dc;
} model;
static unsigned display_bpp = 16;
static struct tdfx_fifo_stats fifo_stats;
/* fx-gpuhist round 24: above the largest desktop the test presents to (the window case's 1024x768 at 32 bpp, 3 MiB
 * from scanout 0), as the owner's heap excludes the scanout on the target (render3d.h struct render3d_service). */
static const uint32_t heap_first = 0x300000u;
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
BOOL w32_user_display_mode(DWORD *v) { v[0] = 640; v[1] = 480; v[2] = display_bpp; return 1; }
extern DWORD W32API w32_gdi_gamma_presenter(BOOL);
#include <w32/display_lease.h>
#include "mesa_open_sequence.h" /* fx-i740 round 6 */
int32_t w32_user_display_lease(uintptr_t window, DWORD w, DWORD h, DWORD bpp, struct dd_lease *l)
{
    assert(window == 7);
    *l = (struct dd_lease){!model.no_lease, model.token, model.generation, w, h, bpp, w * (bpp / 8),
                           bpp == 32 ? 1u : bpp == 16 ? 2u : 4u /* CIUKI_PRESENT_* */};
    return 0;
}
void w32_user_display_release(uintptr_t window) { assert(window == 7); }
int32_t gl_host_display_frame(struct ciuki_w32_display_args *a, const void *p) { (void)p; a->result = 1; return 0; }

/* The qualified tdfx owner (tdfx3d_owner.c/mesa_platform.c on the target). */
static int owner_submit(void *ctx, const struct tdfx_mesa_config *c, const uint32_t *w, uint32_t n)
{
    (void)ctx;
    model.submits++;
    int e = tdfx_fifo_submit(&chip_io, c, w, n, &fifo_stats);
    if (!e) chip_assert_restored(model.chip);
    model.gpu.triangles = (unsigned)model.chip->triangles;
    return e;
}
static int owner_memory(void *ctx, uint32_t at, void *data, uint32_t bytes, int write)
{
    (void)ctx;
    assert(at >= heap_first && bytes <= VRAM_BYTES - at && !model.chip->enabled);
    if (write) memcpy(model.chip->vram + at, data, bytes);
    else memcpy(data, model.chip->vram + at, bytes);
    return 0;
}
static void owner_lost(void *ctx) { (void)ctx; assert(!"owner lost"); }
#ifdef TDFX_MESA_SLI
/* Independent per-die fixture beneath the actual WGL/DRM front end. */
static struct chip *chip;
static uint64_t moved_back, moved_front, moved_depth;
static uint32_t plane_back, plane_depth, plane_front, plane_front_end;
#define owner model.owner
#define submits model.submits
#define heap_end (model.service->heap_end)
#include "tdfx_sli_fixture.h"
#undef heap_end
#undef submits
#undef owner
static int sli_wgl_submit(void *ctx, const struct tdfx_mesa_config *k,
                          const uint32_t *const words[4], const uint32_t count[4])
{
    int e = sli_group_fixture(ctx, k, words, count);
    model.gpu.triangles = (unsigned)model.chip->triangles;
    return e;
}
#endif
struct tdfx_mesa_owner *tdfx3d_mesa_owner(void *device) { return device == &model.owner ? &model.owner : NULL; }
static bool qualified(void *ctx, uint32_t generation) { (void)ctx; return model.qualified && generation == model.generation; }
int gl_mesa_host_exchange(struct ciuki_w32_render3d_args *a, void *data)
{
    open_sequence_note(a); /* fx-i740 round 6 */
    struct fb_device fb = {.width = 640, .height = 480, .bpp = display_bpp, .pitch = 640 * (display_bpp / 8),
                           .generation = model.generation};
    fb.size = fb.pitch * fb.height;
    fb.mapped = model.chip->vram;
    int window_result; /* fx-d3dsav round 5; fx-gpuhist round 24: the window drawable's side */
    if (window_model_request(a, &fb, &window_result)) return window_result;
    int lease = (a->token == model.token && a->generation == model.generation) || window_model_lease(a);
    int e = drm_dispatch(model.service, 10, a, data, a->bytes, &fb, lease);
#ifdef TDFX_MESA_SLI
    if (!e && window_model.on && a->kind == CIUKI_DRM_CONTROL && a->resource == CM_TDFX_CONFIGURE_AA) {
        /* Seed the independent physical samples used by the window witness.
         * Configuration completed without a submission; these are fixture
         * memory contents, not a software substitute for a GPU triangle. */
        const struct cm_tdfx_aa *aa = data;
        unsigned samples = aa->samples, per = aa->force_old || samples > model.owner.chips ? 2 : 1;
        unsigned groups = model.owner.chips*per/samples, peers = model.owner.chips/groups;
        struct tdfx_mesa_config layout;
        assert(!tdfx_mesa_layout(model.device,640,480,display_bpp,display_bpp == 32 ? 24 : 16,
            heap_first,model.service->heap_end,&layout));
        for (unsigned y=0;y<480;y++) for (unsigned x=0;x<640;x++)
            for (unsigned peer=0;peer<peers;peer++) for (unsigned sample=0;sample<per;sample++) {
                uint32_t v = (x*7u+y*13u+1u) | 0x01000100u;
                uint32_t at = tdfx_tile_address(sample ? aa->back : layout.back,layout.tile_stride,
                    x*(display_bpp/8),y/groups);
                memcpy(sli_dies[(y%groups)*peers+peer]->vram+at,&v,display_bpp/8);
            }
    }
#endif
    if (e) fprintf(stderr, "DRM kind=%u command=%#x bytes=%u error=%d\n", a->kind, a->resource, a->bytes, e);
    if (e && a->kind == CIUKI_DRM_CONTROL) model.gpu.rejected++;
    if (!e && a->kind == CIUKI_DRM_OPEN) model.opens++;
    if (!e && a->kind == CIUKI_DRM_CLOSE) model.closes++;
    if (!e && a->kind == CIUKI_DRM_PRESENT) model.presents++;
    return e;
}
static unsigned q3_fallback_check(const char *name)
{
    struct cm_cost cost;
    cm_get_cost(gl_mesa_context(gl_current()), &cost);
    if (cost.fallback_mask || cost.error) printf("state \"%s\": fallback_mask=%x error=%d\n", name, cost.fallback_mask, cost.error);
    assert(w32_glGetError() == GL_NO_ERROR);
    return cost.fallback_mask || cost.error;
}
static void triangle(unsigned units)
{
    w32_glBegin(GL_TRIANGLES);
    w32_glColor4f(1, .5f, .25f, .5f);
    w32_glMultiTexCoord2fARB(GL_TEXTURE0_ARB, 0, 0); if (units > 1) w32_glMultiTexCoord2fARB(GL_TEXTURE1_ARB, 0, 0);
    w32_glVertex3f(-.5f, -.5f, 0);
    w32_glMultiTexCoord2fARB(GL_TEXTURE0_ARB, 1, 0); if (units > 1) w32_glMultiTexCoord2fARB(GL_TEXTURE1_ARB, 1, 0);
    w32_glVertex3f(.5f, -.5f, 0);
    w32_glMultiTexCoord2fARB(GL_TEXTURE0_ARB, 0, 1); if (units > 1) w32_glMultiTexCoord2fARB(GL_TEXTURE1_ARB, 0, 1);
    w32_glVertex3f(-.5f, .5f, 0);
    w32_glEnd();
}
#ifndef CIUKI_SKIP_H1
#include "mesa_hlgl.inc" /* the H1 GL harness: Half-Life hw.dll states */
#endif

/* fx-tdfxfin Part 11: the GL/WGL multisample contract of the upstream
 * drivers. Mesa 7.11.2 tdfx offers zero-sample visuals only
 * (tdfx_screen.c:378); Mesa core keeps GL_ARB_multisample state
 * (extensions.c default_extensions, enable.c, get.c), whose derived enable
 * needs a sample buffer (state.c update_multisample). Glide's forced FSAA
 * (FX_GLIDE_AA_SAMPLE, gpci.c; Mesa 6.2.1 fxapi.c SSTH3_SLI_AA_CONFIGURATION)
 * is a driver override below GL: no sample buffer is reported and the GL
 * enable is retained state that does not change the hardware AA (the frame
 * loop alternates it under the FSAA sessions' aaCtrl checks). WGL offers no
 * sample attribute: no WGL_ARB_pixel_format, WGL_ARB_multisample or
 * WGL_3DFX_multisample. */
#ifndef GL_MULTISAMPLE_ARB
#define GL_MULTISAMPLE_ARB 0x809D
#endif
#ifndef GL_SAMPLE_BUFFERS_ARB
#define GL_SAMPLE_BUFFERS_ARB 0x80A8
#endif
#ifndef GL_SAMPLES_ARB
#define GL_SAMPLES_ARB 0x80A9
#endif
static void multisample_contract(HDC dc)
{
    GLint sample_buffers = -1, samples = -1;
    w32_glGetIntegerv(GL_SAMPLE_BUFFERS_ARB, &sample_buffers);
    w32_glGetIntegerv(GL_SAMPLES_ARB, &samples);
    assert(!sample_buffers && !samples && w32_glGetError() == GL_NO_ERROR);
    assert(w32_glIsEnabled(GL_MULTISAMPLE_ARB)); /* ARB_multisample: initially TRUE */
    w32_glDisable(GL_MULTISAMPLE_ARB);
    assert(!w32_glIsEnabled(GL_MULTISAMPLE_ARB));
    w32_glEnable(GL_MULTISAMPLE_ARB);
    assert(w32_glIsEnabled(GL_MULTISAMPLE_ARB) && w32_glGetError() == GL_NO_ERROR);
    const char *gl = (const char *)w32_glGetString(GL_EXTENSIONS);
    assert(gl && !strstr(gl, "GL_3DFX_multisample"));
    const char *(W32API *ext)(void) = (const char *(W32API *)(void))gl_wgl_extension("wglGetExtensionsStringEXT");
    const char *(W32API *arb)(HDC) = (const char *(W32API *)(HDC))gl_wgl_extension("wglGetExtensionsStringARB");
    assert(ext && arb);
    const char *wgl[2] = {ext(), arb(dc)};
    for (unsigned i = 0; i < 2; i++)
        assert(wgl[i] && !strstr(wgl[i], "multisample") && !strstr(wgl[i], "WGL_ARB_pixel_format"));
}

#ifndef CIUKI_SKIP_H1
/* An H1 session (Half-Life's GL renderer in one of the chip's modes).
 * fx-tdfxfin Part 13 (review r1 finding 17): with SLI, each H1 session
 * compares its own replicated textures on every die at its end, against
 * the layout of its own mode (HL's request answers D24 at 32 bpp, Z16 at
 * 16 bpp: mesa_hlgl.inc). */
static void hl_gl_session(uint16_t device, unsigned bpp)
{
#ifdef TDFX_MESA_SLI
    sli_session_start();
#endif
    hl_gl(bpp);
#ifdef TDFX_MESA_SLI
    struct tdfx_mesa_config hl;
    assert(!tdfx_mesa_layout(device, 640, 480, bpp, bpp == 32 ? 24 : 16, heap_first,
                             model.service->heap_end, &hl));
    sli_check_textures(&hl);
    printf("SLI H1 %u bpp session: replicated textures on %u dies PASS\n", bpp, model.owner.chips);
#else
    (void)device;
#endif
}
#endif
static void chip_session(uint16_t device, unsigned bits, const char *name)
{
    unsigned units = device == 3 ? 1 : 2, depth = bits == 32 ? 24 : 16;
    model.device = device;
    model.token = 11; model.generation = 12; model.qualified = 1;
    display_bpp = bits;
    model.chip = chip_new();
    model.owner = (struct tdfx_mesa_owner){.ready = 1, .generation = 12, .device = device, .scanout = 0,
        .scanout_pitch = 640 * (bits / 8), .ctx = &model, .submit = owner_submit, .memory = owner_memory,
        .lost = owner_lost};
    model.backend = (struct render3d_backend){.drm = &tdfx_mesa_drm_driver, .qualified = qualified};
    model.service = calloc(1, sizeof(*model.service));
    assert(model.service);
    *model.service = (struct render3d_service){.host = {.alloc = allocate, .free = deallocate},
        .backend = &model.backend, .device = &model.owner, .generation = 12, .heap_first = heap_first,
        .heap_end = tdfx_mesa_napalm(device) ? 0x2000000u : 0x1000000u, .admission = true};
#ifdef TDFX_MESA_SLI
    chip = model.chip;
    sli_start_fixture();
    model.owner.sli_submit = sli_wgl_submit;
#endif
    static uint32_t pixels[640 * 480];
    struct w32_dib dib = test_dib(pixels, 640, 480, 32, 0, 1);
    model.dc = w32_gdi_surface_dc(&dib, (POINT){0}, 0, 0);
    assert(model.dc);
    PIXELFORMATDESCRIPTOR pfd = {.nSize = 40, .nVersion = 1,
        .dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER, .iPixelType = PFD_TYPE_RGBA,
        .cColorBits = (unsigned char)bits, .cDepthBits = (unsigned char)depth, .cStencilBits = bits == 32 ? 8 : 0};
    int format = ChoosePixelFormat(model.dc, &pfd);
    assert(format && SetPixelFormat(model.dc, format, &pfd));
    /* fx-gpuhist round 24: the window case runs on a 1024x768 desktop (mesa_window_refusal.h
     * window_model_request), whose scanout pitch the owner reports. Glide's tiled back buffer of the window's
     * client holds a pattern: the chip model executes 2D blits only (no raster), so the client's swap
     * (grDRIBufferSwap, back -> its linear front) and then the kernel's present_window (front -> the visible
     * boxes) must land that pattern in the window's two boxes and nowhere else. */
    struct tdfx_mesa_config layout;
    unsigned cpp = bits / 8u;
    assert(!tdfx_mesa_layout(device, 640, 480, bits, depth, heap_first, model.service->heap_end, &layout));
    for (uint32_t y = 0; y < 480; y++)
        for (uint32_t x = 0; x < 640; x++) {
            uint32_t v = (x * 7u + y * 13u + 1u) | 0x01000100u;
#ifdef TDFX_MESA_SLI
            memcpy(sli_dies[y % model.owner.chips]->vram +
                tdfx_tile_address(layout.back, layout.tile_stride, x * cpp, y / model.owner.chips), &v, cpp);
#else
            memcpy(model.chip->vram + tdfx_tile_address(layout.back, layout.tile_stride, x * cpp, y), &v, cpp);
#endif
        }
    model.owner.scanout_pitch = 1024u * cpp;
    uint64_t blits = model.chip->blits;
    window_model_case(name, model.dc, model.service, &model.opens, bits == 16); /* fx-d3dsav round 5 */
    for (uint32_t y = 0; y < 768; y++)
        for (uint32_t x = 0; x < 1024; x++) {
            int boxed = (x >= 100 && x < 420 && y >= 50 && y < 530) || (x >= 420 && x < 740 && y >= 50 && y < 290);
            uint32_t v = 0, want = boxed ? ((x - 100u) * 7u + (y - 50u) * 13u + 1u) | 0x01000100u : 0;
#ifdef TDFX_MESA_SLI
            /* This fixture executes fastfill: the real glClear replaces
             * the preloaded pattern with blue on every contributing die. */
            want = boxed ? (cpp == 2 ? 31u : 0xff0000ffu) : 0;
#endif
            memcpy(&v, model.chip->vram + y * 1024u * cpp + x * cpp, cpp);
            if (cpp == 2) want &= 0xffffu;
            if (v != want) fprintf(stderr, "window mismatch x=%u y=%u got=%#x want=%#x\n", x, y, v, want);
            assert(v == want);
        }
    /* Two client swaps (one blit each) and two PRESENT_WINDOW of two boxes each. */
    /* SLI's cross-die swap and resolved present are CPU copies. */
    assert(model.chip->blits == blits + (model.owner.chips > 1 || getenv("FX_GLIDE_AA_SAMPLE") ? 0 : 6) && model.opens == 1 && model.closes == 1 && !model.presents &&
           !model.gpu.rejected && model.gpu.triangles == 2);
    printf("%s: window frames on the desktop: swap and family present put the back buffer in the 2 visible boxes, "
           "every other pixel of the 1024x768 desktop untouched PASS\n", name);
    model.owner.scanout_pitch = 640u * cpp;
    model.opens = model.closes = 0; model.chip->triangles = 0; model.gpu.triangles = 0;
#ifdef TDFX_MESA_SLI
    for (unsigned die = 1; die < model.owner.chips; die++) sli_dies[die]->triangles = 0;
#endif
    memset(model.chip->vram, 0, 1024u * 768u * cpp);
    HGLRC rc = wglCreateContext(model.dc);
    assert(rc && wglMakeCurrent(model.dc, rc));
    open_sequence_first(name, bits == 16 ? "QQQOCO" : "QQOCO"); /* fx-gpumerge round 4: window16 QUERY on 16 bpp, window context OPEN/CLOSE */ /* fx-i740 round 6 */
    assert(gl_current()->mesa_private && model.opens == 1);
    printf("%s WGL: vendor=%s renderer=%s\n", name, w32_glGetString(GL_VENDOR), w32_glGetString(GL_RENDERER));
#ifdef TDFX_MESA_SLI
    assert(strstr((const char *)w32_glGetString(GL_RENDERER), model.owner.chips > 1 ? "Voodoo5" : "Voodoo4"));
#endif
    GLint stencil = -1;
    w32_glGetIntegerv(GL_STENCIL_BITS, &stencil);
    assert(stencil == (bits == 32 ? 8 : 0));
    /* fx-d3d89 round 3: the upstream tdfxFillInModes visual (R8G8B8A8 at 32 bpp, R5G6B5 at 16) for WGL's
     * XRGB format, so tdfxSetSpanFunctions installs the 4-byte ARGB8888 spans, not the packed RGB888 ones. */
    GLint alpha = -1;
    w32_glGetIntegerv(GL_ALPHA_BITS, &alpha);
    assert(alpha == (bits == 32 ? 8 : 0));
    multisample_contract(model.dc);
    w32_glViewport(0, 0, 640, 480);
    w32_glEnable(GL_DEPTH_TEST); w32_glDepthFunc(GL_LEQUAL); w32_glEnable(GL_BLEND);
    w32_glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    GLuint textures[2];
    w32_glGenTextures(2, textures);
    for (unsigned unit = 0; unit < units; unit++) {
        unsigned side = unit ? 8 : 256;
        uint32_t *data = malloc(side * side * 4);
        assert(data);
        for (unsigned i = 0; i < side * side; i++) data[i] = 0xffffffffu;
        w32_glActiveTextureARB(GL_TEXTURE0_ARB + unit); w32_glBindTexture(GL_TEXTURE_2D, textures[unit]);
        w32_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        w32_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        w32_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
        w32_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP);
        w32_glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
        w32_glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, side, side, 0, GL_RGBA, GL_UNSIGNED_BYTE, data);
        w32_glEnable(GL_TEXTURE_2D);
        free(data);
    }
    uint64_t texture_words = 0;
    for (unsigned frame = 0; frame < 10; frame++) {
        /* Part 11: forced FSAA ignores the GL enable (see multisample_contract) */
        if (frame & 1) w32_glDisable(GL_MULTISAMPLE_ARB); else w32_glEnable(GL_MULTISAMPLE_ARB);
        w32_glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        triangle(units);
        assert(w32_glGetError() == GL_NO_ERROR && w32_gl_swap(model.dc));
        struct cm_cost cost;
        cm_get_cost(gl_mesa_context(gl_current()), &cost);
        assert(!cost.error && !cost.fallback_mask && !cost.software_spans);
#ifdef TDFX_MESA_SLI
        if (getenv("FX_GLIDE_AA_SAMPLE")) for (unsigned die = 0; die < model.owner.chips; die++)
            assert((sli_dies[die]->fbi[0x84] & 0x0fffffffu) == 0x00204081u);
#endif
        if (!frame) texture_words = model.chip->texture_words;
        else assert(model.chip->texture_words == texture_words);   /* textures stay resident */
    }
    printf("%s WGL costs: presents=%u triangles=%u texture_words=%llu submits=%u\n", name, model.presents,
           model.gpu.triangles, (unsigned long long)texture_words, model.submits);
    assert(model.presents == 10 && model.gpu.triangles == 10 && !model.gpu.rejected && !model.chip->dropped_seen);
    /* Shared contexts on one Glide board: the peer draws the shared
     * texture, then leaves the group (glue retire_context). */
    HGLRC peer = wglCreateContext(model.dc);
    assert(peer && wglShareLists(rc, peer));
    assert(wglMakeCurrent(model.dc, peer) && w32_glIsTexture(textures[0]));
    w32_glViewport(0, 0, 640, 480);
    w32_glBindTexture(GL_TEXTURE_2D, textures[0]); w32_glEnable(GL_TEXTURE_2D);
    triangle(1);
    assert(w32_glGetError() == GL_NO_ERROR && w32_gl_swap(model.dc));
    assert(model.gpu.triangles == 11 && model.opens == 1);
    assert(wglMakeCurrent(model.dc, rc) && wglDeleteContext(peer) && !model.closes);
    w32_glActiveTextureARB(GL_TEXTURE0_ARB); w32_glBindTexture(GL_TEXTURE_2D, textures[0]);
    triangle(units);
    assert(w32_glGetError() == GL_NO_ERROR && w32_gl_swap(model.dc) && model.gpu.triangles == 12);
    w32_glDeleteTextures(2, textures);
    assert(wglMakeCurrent(0, 0) && wglDeleteContext(rc));
    assert(model.closes == 1 && !model.service->drm);
#ifdef TDFX_MESA_SLI
    /* fx-tdfxfin Part 12: this session's replicated textures, before the
     * H1 sessions submit their own layouts (tdfx_sli_fixture.h). */
    sli_check_textures(&layout);
#endif
    /* H1: Half-Life's GL renderer in the chip's modes (Voodoo3 and Banshee
     * render 16 bpp only; the VSA-100 both). */
#ifndef CIUKI_SKIP_H1
    if (bits == 32) hl_gl_session(device, 32);
    hl_gl_session(device, 16);
#endif
    /* An unqualified owner keeps the software provider. */
    display_bpp = bits;
    caps_extent_case(name, bits, model.service); /* fx-gtad3d */
    model.qualified = 0;
    rc = wglCreateContext(model.dc);
    assert(rc && wglMakeCurrent(model.dc, rc) && !gl_current()->mesa_private);
    assert(wglMakeCurrent(0, 0) && wglDeleteContext(rc));
    assert(DeleteDC(model.dc));
    test_reset();
#ifdef TDFX_MESA_SLI
    sli_check_fixture(&layout);
#endif
    free(model.service);
    chip_free(model.chip);
    printf("PASS %s: WGL -> Mesa tdfx + Glide3x h5 -> tdfx DRM verifier/transport: 10 GPU frames, resident "
           "textures, shared contexts, software provider when unqualified\n", name);
}
int main(void)
{
    setbuf(stdout, NULL);
    static const struct { uint16_t device; unsigned bits; const char *name; } chips[] = {
#ifdef TDFX_MESA_SLI
        {9, 16, "Voodoo5 SLI 16"}, {9, 32, "Voodoo5 SLI 32"}};
#else
        {5, 16, "Voodoo3"}, {9, 32, "VSA-100"}, {3, 16, "Banshee"}, {7, 32, "VSA-100 0007"},
        {4, 16, "Velocity 0004"}};  /* fx-tdfxold: Glide SST_DEVICE_ID_H4, two TMUs */
#endif
    for (unsigned i = 0; i < sizeof(chips) / sizeof(*chips); i++) {
#ifdef TDFX_MESA_SLI
      for (sli_test_chips = 2; sli_test_chips <= 4; sli_test_chips += 2) {
#endif
        int child = fork();
        assert(child >= 0);
        if (!child) { chip_session(chips[i].device, chips[i].bits, chips[i].name); exit(0); }
        int status = 0;
        assert(waitpid(child, &status, 0) == child && status == 0); /* exited with 0 */
#ifdef TDFX_MESA_SLI
      }
#endif
    }
#ifdef TDFX_MESA_SLI
    for (unsigned dies=1;dies<=4;dies*=2) for (unsigned samples=2;samples<=dies*2;samples*=2)
        for (unsigned bits=16;bits<=32;bits+=16)
        for (unsigned old=0;old<(dies>1 && samples==2?2u:1u);old++) {
            int child=fork(); assert(child>=0);
            if (!child) {
                char value[16]; snprintf(value,sizeof value,"%u",samples); assert(!setenv("FX_GLIDE_AA_SAMPLE",value,1));
                sli_jitter_environment();
                assert(!setenv("FX_GLIDE_FORCE_OLD_AA", old ? "1" : "0", 1));
                sli_test_chips=dies; chip_session(9,bits,"VSA-100 FSAA WGL"); exit(0);
            }
            int status=0; assert(waitpid(child,&status,0)==child && !status);
        }
#endif
    return 0;
}
