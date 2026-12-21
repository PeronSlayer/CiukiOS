/* SPDX-License-Identifier: GPL-2.0-only
 * fx-i915 round 4: the full stack of the gen2 hardware OpenGL path, as a
 * CiukiOS Win32 game reaches it: the production WGL stdcall front end
 * (sdk/win32/opengl32) -> the shared device adapter (sdk/mesa/device.c) ->
 * the complete Mesa 7.11.2 classic i915 driver and libdrm 2.4.33 through the
 * i915 wire (sdk/mesa/drivers/i915: every libdrm ioctl one CONTROL_REF with
 * the Linux record, a 32-bit address space as on CiukiOS: this test is an
 * i686 build) -> the production transport's copies
 * (tests/host/drm_transport_model.h) -> the chip-independent DRM dispatcher
 * (src/kernel/drivers/video/drm/drm.c: reserve before the OPEN, unreserve
 * after the CLOSE) -> the layer's CiukiOS adapter
 * (src/kernel/drivers/video/linuxdrm/adapter.c) -> the intel2d owner's i915
 * platform (src/kernel/drivers/video/intel2d/i915_platform.c: the hardware
 * probe, engine hand-over + module bind at the reserve, present_bo, unbind +
 * take-back) -> the Linux v6.1.100 i915 module on the shared layer
 * (src/kernel/drivers/video/intel2d/i915) -> the 855GM model of
 * i915_gpu_model.h, with the real intel2d 2D engine (intel2d/engine.c)
 * handing over and taking back. Frames (clear, textured triangles, swap =
 * PRESENT into the scanout), read-back, the share group, the windowed
 * context (fx-gpuhist round 24: the adapter's window present, the classic
 * i915 adapter's window_present; the acceptance case of
 * mesa_window_refusal.h on a 1024x768 desktop, the window's two boxes
 * checked on the scanout), single buffer and the software provider without
 * qualification. */
#include "sdk/win32/opengl32/internal.h"
#include "sdk/win32/opengl32/mesa.h"
#undef NDEBUG
#include <assert.h>
#include <stdarg.h>
#include <ciuki/w32_diagnostics.h>
#include <ciuki/present_abi.h>
#define GL_TEXTURE1_ARB (GL_TEXTURE0_ARB+1)
#include "tests/host/win32/gdi32/support.h"
#include "sdk/mesa/ciuki_mesa.h"
/* fx-gpuhist round 24: the desktop is 1024x768 XRGB8888 (3 MiB of firmware
 * scanout), the screen of mesa_window_refusal.h's window acceptance case.
 * fx-gpumerge round 2: the firmware's stolen range (SCAN_PAGES, the whole
 * range the module's stolen region covers) is 4 MiB, so it holds the 3 MiB
 * initial plane object and, after it, the ring and the scratch page, as
 * the installed line's 640x480 model did (round 10, contract 21: 2 MiB of
 * stolen memory, a 1.2 MiB plane). With a range exactly the plane's size,
 * Linux v6.1.100 correctly puts both in internal memory instead
 * (gt/intel_ring.c 119-122 and gt/intel_gt.c 423-426: stolen when the GGTT
 * has an aperture and there is no LLC, else i915_gem_object_create_internal),
 * which the round-10 assertion below does not describe. */
#define SCAN_PAGES 0x400u
#include "i915_gpu_model.h"
#include "src/kernel/drivers/video/drm/drm.h"
#include "src/kernel/drivers/video/render3d.h"
#include "src/kernel/drivers/video/linuxdrm/adapter.h"
#include "src/kernel/drivers/video/intel2d/i915_platform.h"
#include "i915_aperture_host.h"   /* round 8: the client's GTT maps (the kernel's map hooks) */
#include <ciuki/fbdev.h>
#include "tests/host/drm_transport_model.h"
#include "mesa_window_refusal.h" /* fx-d3dsav round 5 */
#include "mesa_caps_extent.h" /* fx-gtad3d round 2 (review r1 finding 2) */
const struct render3d_backend *render3d_intel_i915_backend(void);

#define SW 128u   /* the leased mode and the GL drawable */
#define SH 96u
static struct {
    struct render3d_service *service;
    unsigned token, generation;
    HDC dc;
} model;

/* ---- the Win32 USER/GDI services the front end asks (as the other WGL
 * kernel tests: tests/host/mesa_nouveau_wgl_kernel_test.c) -------------- */
static const struct ciuki_w32_compat empty_compat;
const struct ciuki_w32_compat *w32_shim_current(void) { return &empty_compat; }
int w32_strcmp(const char *a, const char *b) { return strcmp(a, b); }
void w32_diag(const char *event, const char *module, const char *detail) { (void)event; (void)module; (void)detail; }
BOOL w32_user_gl_target(DWORD dc, DWORD *v)
{
    if (caps_extent_target(dc, v)) return 1;
    if (dc != model.dc) return 0;
    /* The windowed case's client area is the 640x480 region its USER model
     * hands out (mesa_window_refusal.h); the fullscreen lease is SW x SH. */
    v[0] = window_model.on ? 640u : SW; v[1] = window_model.on ? 480u : SH; v[2] = 7; v[3] = !window_model.on;
    return 1;
}
BOOL w32_user_gl_damage(DWORD dc) { if (window_model.on && dc == model.dc) window_model.damage++; return dc == model.dc; }
BOOL w32_user_display_mode(DWORD *v) { v[0] = SW; v[1] = SH; v[2] = 32; caps_extent_display(v); return 1; }
#include <w32/display_lease.h>
#include "mesa_open_sequence.h" /* fx-i740 round 6 */
int32_t w32_user_display_lease(uintptr_t window, DWORD w, DWORD h, DWORD bpp, struct dd_lease *l)
{
    assert(window == 7);
    *l = (struct dd_lease){1, model.token, model.generation, w, h, bpp, w * (bpp / 8), bpp == 32 ? 1u : bpp == 16 ? 2u : 4u};
    return 0;
}
void w32_user_display_release(uintptr_t window) { assert(window == 7); }
int32_t gl_host_display_frame(struct ciuki_w32_display_args *a, const void *p) { (void)p; a->result = 1; return 0; }

/* ---- the intel2d owner's lease services (driver.c intel2d_i915_*) over the
 * model and the real 2D engine, and the kernel services i915_platform.c
 * calls (as tests/host/mesa_i915_kernel_test.c) ------------------------------ */
static struct {
    struct intel_engine engine;
    struct fb_device fb;
    unsigned takebacks, quarantines, losses;
    char lastklog[200];
} own;
int intel2d_i915_view(struct intel2d_i915_view *v)
{
    if (!own.engine.active && !own.engine.handed) return -ENODEV;
    *v = (struct intel2d_i915_view){.engine = &own.engine, .fb = own.fb, .device = M.device, .bridge_device = M.bridge,
        .subsystem_vendor = 0x8086, .subsystem_device = M.device, .revision = 2, .mmio_bus = MMIO_BUS,
        .aperture_bus = GMADR_BUS, .aperture_bytes = APERTURE,
        /* Round 9: the model's firmware scanout in stolen memory (1:1). */
        .stolen_bus = SCAN_BUS, .stolen_bytes = SCAN_BYTES, .plane_pipe = 0};
    return 0;
}
bool intel2d_i915_mmio_ok(uint32_t offset, unsigned bytes, bool write) { (void)write; return offset < MMIO_BYTES && bytes <= 4; }
uint32_t intel2d_i915_mmio_read(uint32_t offset, unsigned bytes) { return mmio_read(NULL, offset, bytes); }
void intel2d_i915_mmio_write(uint32_t offset, uint32_t value, unsigned bytes) { mmio_write(NULL, offset, value, bytes); }
uint32_t intel2d_i915_pte_read(unsigned index) { return pte_read(NULL, index); }
void intel2d_i915_pte_write(unsigned index, uint32_t pte) { pte_write(NULL, index, pte); }
unsigned intel2d_i915_pte_count(void) { return ENTRIES; }
int intel2d_i915_config_read(unsigned function, unsigned where, uint32_t *value, unsigned bytes)
{ return pci_read(NULL, function, where, value, bytes); }
void intel2d_i915_clflush(void *address, unsigned long bytes) { clflush(NULL, address, bytes); }
/* Round 5: the gen3 owner services; a gen2 platform never calls them. */
void intel2d_i915_ifp_write(uint32_t offset, uint32_t value) { (void)offset; (void)value; M.error = "gen2 flush-page write"; }
int intel2d_i915_config_write(unsigned function, unsigned where, uint32_t value, unsigned bytes)
{ (void)function; (void)where; (void)value; (void)bytes; M.error = "gen2 configuration write"; return -EPERM; }
void intel2d_i915_wbinvd(void) { wbinvd(NULL); }
bool intel2d_i915_live(void) { return !M.lost; }
uint64_t intel2d_i915_now_us(void) { return M.clock / 1000u; }
int intel2d_i915_handover(struct intel_handover *h)
{
    int e = intel_engine_handover(&own.engine, h);
    if (!e) { M.win_first = h->window_first; M.win_pages = h->window_pages; }
    return e;
}
int intel2d_i915_takeback(void) { own.takebacks++; return intel_engine_takeback(&own.engine, o_now(0) + INTEL_WAIT_US); }
int intel2d_i915_release(void) { return intel_engine_release(&own.engine); }   /* fx-intelops round 2 addendum: the owner stop */
void intel2d_i915_quarantine(const char *why) { own.quarantines++; intel_engine_quarantine(&own.engine, why); }
int fbdev_render3d_enter(uint32_t generation) { return generation == own.fb.generation ? 0 : -EBUSY; }
void fbdev_render3d_leave(void) { }
int linuxdrm_kernel_init(void) { model_platform_init(); return 0; }
uint32_t pmm_total_usable(void) { return 4096u; }
void klog(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(own.lastklog, sizeof(own.lastklog), fmt, ap);
    va_end(ap);
    if (getenv("I915_PORT_VERBOSE")) fprintf(stderr, "klog: %s\n", own.lastklog);
}
void render3d_init(struct render3d_service *s, const struct render3d_host *host, uint32_t generation,
                   const struct render3d_backend *backend, void *device, struct render3d_extent heap)
{
    (void)heap;
    s->host = *host; s->generation = generation; s->backend = backend; s->device = device; s->admission = true;
}
void render3d_device_lost(struct render3d_service *s) { own.losses++; s->quarantined = true; s->admission = false; }
static void *allocate(void *ctx, size_t n) { (void)ctx; return calloc(1, n); }
static void deallocate(void *ctx, void *p) { (void)ctx; free(p); }

/* The kernel side of the client's DRM requests: the production transport's
 * copies into drm.c (the leased scanout is the owner's fb). */
static unsigned presents_seen;
int gl_mesa_host_exchange(struct ciuki_w32_render3d_args *a, void *data)
{
    open_sequence_note(a); /* fx-i740 round 6 */
    { int f = caps_extent_fault(a); if (f) return f; } /* fx-gtad3d round 2 */
    ap_sync();                    /* round 8: the client's stores through its GTT maps reach the aperture first */
    /* fx-gpuhist round 24: the window drawable's side first (its refusals
     * and PRESENT_WINDOW through the real kernel table); the drawable
     * authorises its client's other requests (display_drawable_drm_control). */
    int window_result = 0;
    if (window_model_request(a, &own.fb, &window_result)) return window_result;
    /* The window drawable's OPEN is drm_dispatch's, authorised by the
     * drawable but not the present lease (core/display_drawable.c): drm.c
     * then marks the client a window drawable's (window_open), which the
     * transport model's lease path (drm_dispatch_lease) would not. */
    if (window_model_lease(a) && a->kind == CIUKI_DRM_OPEN)
        return drm_dispatch(model.service, 10, a, data, a->bytes, &own.fb, true);
    int lease = (a->token == model.token && a->generation == model.generation) || window_model_lease(a);
    if (a->kind == CIUKI_DRM_CONTROL_REF && a->resource == CIUKI_DRM_IOCTL_PRESENT) presents_seen++;
    int e = drm_model_dispatch(model.service, 10, a, data, &own.fb, lease);
    if (e && getenv("I915_PORT_VERBOSE"))
        fprintf(stderr, "DRM kind=%u command=%08x bytes=%u error=%d\n", a->kind, a->resource, a->bytes, e);
    return e;
}
/* fx-intelops round 6 (lead decision R5-2): gdi32's render3d syscall
 * (render3d.c exchange). gdi32 ranks the pixel formats through the family's
 * DRM QUERY when the render3d capability query ranks none
 * (pixelformat.c accelerated_formats, gdi_render3d_drm_rank); the kernel
 * answers that QUERY through the same drm.c path as opengl32's (the
 * transport model, no lease: a QUERY needs none). It is gdi32's request,
 * not opengl32's module selection, so the open sequence does not note it.
 * Every other render3d request keeps the answer it had with no host
 * exchange linked (-ENOSYS). */
int w32_render3d_host_exchange(struct ciuki_w32_render3d_args *a, void *payload)
{
    if (a->action != CIUKI_R3D_DRM || a->kind != CIUKI_DRM_QUERY) return -ENOSYS;
    return drm_model_dispatch(model.service, 10, a, payload, &own.fb, false);
}
static void triangle(void)
{
    w32_glBegin(GL_TRIANGLES); w32_glColor4f(1, .5f, .25f, 1);
    w32_glMultiTexCoord2fARB(GL_TEXTURE0_ARB, 0, 0); w32_glMultiTexCoord2fARB(GL_TEXTURE1_ARB, 0, 0); w32_glVertex3f(-.5f, -.5f, 0);
    w32_glMultiTexCoord2fARB(GL_TEXTURE0_ARB, 1, 0); w32_glMultiTexCoord2fARB(GL_TEXTURE1_ARB, 1, 0); w32_glVertex3f(.5f, -.5f, 0);
    w32_glMultiTexCoord2fARB(GL_TEXTURE0_ARB, 0, 1); w32_glMultiTexCoord2fARB(GL_TEXTURE1_ARB, 0, 1); w32_glVertex3f(-.5f, .5f, 0);
    w32_glEnd();
}
static uint32_t scan_pixel(unsigned x, unsigned y) { uint32_t v; memcpy(&v, M.scan + y * own.fb.pitch + x * 4u, 4); return v; }

int main(void)
{
    setbuf(stdout, NULL);
    model_memory_alloc();
    assert(M.window && M.scan);
    model_platform_init();
    model_reset(0x3582, 0x3580, false);                  /* 855GM */
    model.token = 11; model.generation = 12;
    /* The 2D owner runs first, as at boot. */
    M.regs[R_HWS_PGA / 4] = OWNER_HWS;
    /* The desktop mode the owner scans out is 1024x768 (round 24: the
     * window acceptance case's screen; the window's client area is the
     * 640x480 region at 100,50); the fullscreen GL lease is SW x SH at its
     * origin. */
    own.fb = (struct fb_device){.width = 1024, .height = 768, .pitch = 4096, .size = 4096u * 768u, .phys = GMADR_BUS,
        .mapped = M.scan, .bpp = 32, .present = true, .handle = 1, .generation = model.generation, .red_size = 8,
        .red_pos = 16, .green_size = 8, .green_pos = 8, .blue_size = 8};
    /* Round 10: the scanout entries the platform leases to the module. */
    M.lease_pages = (own.fb.pitch * own.fb.height + 4095u) / 4096u;
    memset(M.scan, 0x11, own.fb.size);
    owner_io = (struct intel_io){0, o_read, o_write, o_pte, o_set_pte, o_publish, o_status, o_now, o_relax, o_valid};
    assert(!intel_reserve(&own.engine, &own.fb, &owner_io, (uint32_t *)(M.window + RAM_PAGES * 4096u),
                          WINDOW_BUS + RAM_PAGES * 4096u, ENTRIES, 0x3582));
    assert(!intel_engine_start(&own.engine) && !intel_engine_selfcheck(&own.engine, o_now(0) + INTEL_WAIT_US));
    /* The self-test check's hardware probe qualifies the backend. */
    int e = intel_i915_probe(model.generation);
    if (e) { fprintf(stderr, "probe %d: %s / %s\n", e, own.lastklog, M.lastlog); return 1; }
    const struct render3d_backend *backend = render3d_intel_i915_backend();
    assert(backend->drm == &linuxdrm_ciuki_driver && own.takebacks == 1);
    model.service = calloc(1, sizeof(*model.service));
    assert(model.service);
    const struct render3d_host host = {.ctx = NULL, .alloc = allocate, .free = deallocate};
    assert(!backend->attach(model.service, &host, model.generation));

    static uint32_t pixels[640 * 480];                  /* the window's DIB (the windowed case renders 640x480) */
    struct w32_dib dib = test_dib(pixels, 640, 480, 32, 0, 1);
    model.dc = w32_gdi_surface_dc(&dib, (POINT){0}, 0, 0);
    assert(model.dc);
    PIXELFORMATDESCRIPTOR pfd = {.nSize = 40, .nVersion = 1, .dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER,
        .iPixelType = PFD_TYPE_RGBA, .cColorBits = 32, .cDepthBits = 24, .cStencilBits = 8};
    int format = ChoosePixelFormat(model.dc, &pfd);
    assert(format && SetPixelFormat(model.dc, format, &pfd));
    HGLRC rc = wglCreateContext(model.dc);
    assert(rc && wglMakeCurrent(model.dc, rc));
    open_sequence_first("i915 (Linux module)", "QO"); /* fx-i740 round 6; fx-gpumerge round 4: on this line the window case (round 24 acceptance) runs after the first context, so the wire is the QUERY and the OPEN */
    if (!gl_current()->mesa_private) { fprintf(stderr, "no hardware context: %s / %s\n", own.lastklog, M.lastlog); return 1; }
    assert(own.engine.handed);                           /* the reserve handed the engine over and bound the module */
    GLint viewport[4] = {0};
    w32_glGetIntegerv(GL_VIEWPORT, viewport);
    assert(viewport[2] == (GLint)SW && viewport[3] == (GLint)SH);
    GLint stencil = -1;
    w32_glGetIntegerv(GL_STENCIL_BITS, &stencil);
    assert(stencil == 8);
    printf("Mesa vendor=%s renderer=%s\n", w32_glGetString(GL_VENDOR), w32_glGetString(GL_RENDERER));
    w32_glEnable(GL_DEPTH_TEST); w32_glDepthFunc(GL_LEQUAL);
    GLuint textures[2];
    w32_glGenTextures(2, textures);
    for (unsigned unit = 0; unit < 2; unit++) {
        unsigned side = unit ? 8 : 32;
        uint32_t *data = malloc(side * side * 4);
        assert(data);
        for (unsigned i = 0; i < side * side; i++) data[i] = 0xffffffffu;
        w32_glActiveTextureARB(GL_TEXTURE0_ARB + unit); w32_glBindTexture(GL_TEXTURE_2D, textures[unit]);
        w32_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        w32_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        w32_glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
        w32_glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, side, side, 0, GL_RGBA, GL_UNSIGNED_BYTE, data);
        w32_glEnable(GL_TEXTURE_2D);
        free(data);
    }
    w32_glActiveTextureARB(GL_TEXTURE0_ARB);
    for (unsigned frame = 0; frame < 6; frame++) {
        w32_glClearColor(0, 0, 1, 1);
        w32_glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        triangle();
        GLenum error = w32_glGetError();
        if (error) fprintf(stderr, "GL error=0x%x before swap\n", error);
        assert(error == GL_NO_ERROR && w32_gl_swap(model.dc));
        struct cm_cost cost;
        cm_get_cost(gl_mesa_context(gl_current()), &cost);
        if (cost.error || cost.fallback_mask || M.error) {
            fprintf(stderr, "frame %u: error %d fallback %u model %s\n", frame, cost.error, cost.fallback_mask, M.error ? M.error : "-");
            return 1;
        }
    }
    /* Every swap is one PRESENT: the client's back buffer read by the
     * module's GTT view copy (round 7; GEM PREAD before) into the leased scanout. The triangle's lower-left
     * half (window coordinates; the scanout's row 0 is the top) is the
     * modulated colour, the corner the clear colour. */
    uint32_t inside = scan_pixel(SW / 2u - 16u, SH / 2u + 16u), corner = scan_pixel(SW - 4u, 4u);
    if (presents_seen != 6 || !M.g3d.tris || (corner & 0xffffff) != 0x0000ffu || (inside & 0xffffff) == 0x0000ffu ||
        (inside & 0xffffff) == 0x111111u) {
        fprintf(stderr, "frames: presents %u tris %u corner %08x inside %08x\n", presents_seen, M.g3d.tris, corner, inside);
        return 1;
    }
    uint32_t readback = 0;
    w32_glReadPixels(4, SH - 4, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, &readback);
    assert(w32_glGetError() == GL_NO_ERROR && (readback & 0xffffff) == 0xff0000u);   /* RGBA bytes: blue in byte 2 */
    printf("WGL frames: 6 swaps presented into the scanout, %u triangles, %u verified batches path, corner %08x inside %08x\n",
           M.g3d.tris, M.batches, corner, inside);
    /* Share group: a second context on the same lease and device. */
    HGLRC peer = wglCreateContext(model.dc);
    assert(peer && wglShareLists(rc, peer));
    assert(wglMakeCurrent(model.dc, peer) && w32_glIsTexture(textures[0]));
    w32_glViewport(0, 0, SW, SH); w32_glBindTexture(GL_TEXTURE_2D, textures[0]); w32_glEnable(GL_TEXTURE_2D);
    triangle();
    assert(w32_glGetError() == GL_NO_ERROR && w32_gl_swap(model.dc));
    assert(wglMakeCurrent(model.dc, rc) && wglDeleteContext(peer) && own.takebacks == 1);
    w32_glDeleteTextures(2, textures);
    struct i915_port_stats st;
    assert(!intel_i915_stats(&st) && st.verified_batches && !st.refused_batches && !st.faults);
    /* Round 10 (contract 21): the whole stolen range, the plane object at
     * its fixed GGTT address, the ring and the scratch in stolen memory. */
    assert(st.front_fixed && !st.front_gtt && st.stolen_pages == SCAN_BYTES / 4096u && st.ring_stolen &&
           st.scratch_stolen && st.lease_writes == M.lease_pages);
    unsigned verified = st.verified_batches;
    assert(wglMakeCurrent(0, 0) && wglDeleteContext(rc));
    /* drm.c's unreserve after the last close: unbind, take-back. */
    if (model.service->drm || own.takebacks != 2 || !own.engine.active || own.engine.handed) {
        fprintf(stderr, "close: drm %p takebacks %u active %d handed %d %s\n", (void *)model.service->drm, own.takebacks,
                own.engine.active, own.engine.handed, own.lastklog);
        return 1;
    }
    puts("WGL i915 (Linux module): frames presented into the scanout, read-back, share group on one DRI screen, close = unbind + take-back PASS");
    /* fx-gpuhist round 24: a windowed context is a hardware context (run
     * after the full-screen frames, so the process's first context is still
     * the one that asks for a 3D add-in board, mesa.c board_bind); its swaps
     * reach the screen through the adapter's window present (the recorded
     * back buffer copied by the blitter into the window's boxes). Its OPEN
     * and CLOSE bind and unbind the module once more. */
    assert(!drm_window_open_refused(model.service));
    window_model_case("i915 (Linux module)", model.dc, model.service, NULL, 0);   /* fx-d3dsav round 5; round 24 acceptance */
    {
        /* The scanout: the frame (clear blue, a red lower-left half) in the
         * two boxes, (100,50)-(420,530) and (420,50)-(740,290); the covered
         * part and the rest of the desktop keep the owner's bytes. */
        uint32_t top_right = scan_pixel(100u + 600u, 50u + 20u), bottom_left = scan_pixel(100u + 10u, 50u + 470u);
        uint32_t covered = scan_pixel(100u + 600u, 50u + 400u), outside = scan_pixel(900u, 700u);
        uint32_t left_edge = scan_pixel(99u, 300u), inside_edge = scan_pixel(100u, 300u);
        if ((top_right & 0xffffff) != 0x0000ffu || (bottom_left & 0xffffff) != 0xff0000u || covered != 0x11111111u ||
            outside != 0x11111111u || left_edge != 0x11111111u || (inside_edge & 0xffffff) != 0xff0000u) {
            fprintf(stderr, "window frame: top right %08x bottom left %08x covered %08x outside %08x edge %08x/%08x\n",
                    top_right, bottom_left, covered, outside, left_edge, inside_edge);
            return 1;
        }
        /* The X server's copy (the port closed with the window's client):
         * I830DRI2CopyRegion's scan-line wait over the boxes' extents, rows
         * 50..529, once per swap, before the blits. */
        if (M.scanline_waits < 2 || M.scanline_window != ((50u << 16) | 529u)) {
            fprintf(stderr, "window copy: %u scan-line waits, window %08x\n", M.scanline_waits, M.scanline_window);
            return 1;
        }
        printf("WGL i915 window: the frame in the window's two boxes on the 1024x768 scanout through the blitter "
               "(%u scan-line waits over rows 50..529), the covered part and the desktop untouched PASS\n", M.scanline_waits);
    }
    assert(own.takebacks == 3 && !own.engine.handed);
    /* Single buffer: glFlush presents the front buffer. */
    assert(DeleteDC(model.dc));
    model.dc = w32_gdi_surface_dc(&dib, (POINT){0}, 0, 0);
    assert(model.dc);
    pfd = (PIXELFORMATDESCRIPTOR){.nSize = 40, .nVersion = 1, .dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL,
        .iPixelType = PFD_TYPE_RGBA, .cColorBits = 32, .cDepthBits = 24};
    format = ChoosePixelFormat(model.dc, &pfd);
    assert(format && SetPixelFormat(model.dc, format, &pfd));
    {
        /* fx-intelops round 6 (R5-2): gdi32 ranks the formats through the
         * DRM QUERY (w32_render3d_host_exchange above), which admits a Z24
         * format only with S8 (Mesa 7.11.2 intel_screen.c 710-760), so the
         * single-buffered D24 request takes the accelerated D24S8 format. */
        PIXELFORMATDESCRIPTOR got;
        assert(DescribePixelFormat(model.dc, format, sizeof(got), &got) && got.cDepthBits == 24 &&
               got.cStencilBits == 8 && !(got.dwFlags & PFD_DOUBLEBUFFER) && !(got.dwFlags & PFD_GENERIC_FORMAT));
    }
    rc = wglCreateContext(model.dc);
    assert(rc && wglMakeCurrent(model.dc, rc) && gl_current()->mesa_private);
    GLboolean double_buffer = 1;
    w32_glGetBooleanv(GL_DOUBLEBUFFER, &double_buffer);
    assert(!double_buffer);
    unsigned presents = presents_seen;
    w32_glViewport(0, 0, SW, SH); w32_glClearColor(0, 1, 0, 1); w32_glClear(GL_COLOR_BUFFER_BIT); w32_glFlush();
    assert(w32_glGetError() == GL_NO_ERROR);
    if (presents_seen < presents + 1 || (scan_pixel(SW - 4u, 4u) & 0xffffff) != 0x00ff00u) {
        fprintf(stderr, "single buffer: presents %u -> %u, corner %08x\n", presents, presents_seen, scan_pixel(SW - 4u, 4u));
        return 1;
    }
    assert(wglMakeCurrent(0, 0) && wglDeleteContext(rc) && !model.service->drm && own.takebacks == 4);
    puts("WGL i915 single buffer: front flush presents into the scanout PASS");
    /* fx-gtad3d round 2 (review r1 finding 2): WineD3D's capability questions
     * on gen2 at a window larger than the mode. The classic i915 driver
     * refuses a read-only display (sdk/mesa/drivers/i915/i915.c create, 479:
     * a capability context opens no GPU client), so the capability context
     * never binds and WineD3D gets no HAL on this family; the formats are
     * still admitted at both extents. An owner decision (report). */
    caps_extent_case_flags("i915 gen2 (855GM)", 32, model.service, CAPS_EXTENT_NO_CAPS_CONTEXT | CAPS_EXTENT_RACE);
    assert(!model.service->drm && own.takebacks == 4);
    /* Without qualification the software provider remains. */
    backend->quarantine(model.service->device);
    rc = wglCreateContext(model.dc);
    assert(rc && wglMakeCurrent(model.dc, rc) && !gl_current()->mesa_private);
    assert(wglMakeCurrent(0, 0) && wglDeleteContext(rc));
    printf("i915 wire: %u CONTROL_REF (%u ioctl records), %u replies (%llu bytes), %llu data bytes read, %llu written (%s build)\n",
           drm_model.refs, drm_model.ioctl_refs, drm_model.replies, (unsigned long long)drm_model.replied,
           (unsigned long long)drm_model.data_read, (unsigned long long)drm_model.data_written,
           sizeof(void *) == 4 ? "32-bit" : "64-bit");
    assert(sizeof(void *) == 4 && drm_model.refs && drm_model.ioctl_refs && drm_model.replies && !drm_model.controls);
    /* fx-gpuhist round 23: opengl32 probes for a 3D add-in board (the Voodoo token) at every context; the production transport
     * answers ENODEV before the display service (display_addin_route), and so does the model: the probe is exercised, and
     * none of it was copied as one of the family's own CONTROL records (checked just above) */
    assert(drm_model.addin_probes);
    /* Round 8: Mesa's GTT maps of tiled objects (libdrm's map_gtt: the
     * module's mmap offsets through the adapter's MAP), every one ended. */
    printf("i915 GTT maps: %u made, %u ended, %u pages loaded through the aperture (%u CPU spans through a fence)\n",
           aps.maps, aps.unmaps, aps.aperture_pages, M.cpu_fenced_spans);
    assert(aps.maps && aps.maps == aps.unmaps && !aps.live && !aps.failure);
    assert(DeleteDC(model.dc));
    test_reset();
    backend->detach(model.service, model.service->device);
    free(model.service);
    assert(!intel_engine_stop(&own.engine) && !M.runs_live && M.allocs == M.frees && !M.error && !M.warns);
    model_memory_free();
    printf("WGL -> shared Mesa i915 (classic 7.11.2) -> copied DRM dispatcher -> layer adapter -> intel2d i915 platform -> "
           "Linux v6.1.100 i915 module: %u verified batches, frames, share group, windowed context, single buffer, "
           "software provider without qualification PASS\n", verified);
    return 0;
}
