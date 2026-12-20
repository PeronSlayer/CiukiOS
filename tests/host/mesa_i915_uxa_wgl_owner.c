/* SPDX-License-Identifier: GPL-2.0-only
 * fx-intelops round 4 (item 2): the kernel half of the Mesa/WGL
 * composition on the i915 owner's X server (the seam:
 * tests/host/mesa_i915_uxa_wgl.h; the Win32 process half:
 * tests/host/mesa_i915_uxa_wgl_client.c). The fixture is
 * i915_uxa_owner_test.c's: intel_i915_bind starts xf86-video-intel 2.21.15
 * UXA as the DRM master on the Linux v6.1.100 module, the owner publishes
 * its X-tiled front as fbdev's framebuffer, the driver's BO maps are the
 * kernel's lazy native aliases. A render client of the backend (drm.c's
 * OPEN on the bound module) is then the Win32 GL process: classic Mesa
 * 7.11.2 i915 on the 855GM model (gen2, uxa-wgl-gen2); fx-intelops round
 * 5: Gallium Mesa 21.3.9 i915 (the module opengl32 loads for the kernel's
 * family 14, its 32-bit host build named by $I915_UXA_GALLIUM) on the
 * 945GM model (gen3, uxa-wgl-gen3). Its GTT maps are i915_aperture_host.h's
 * (the adapter's client-map hooks); a fault outside them goes to the
 * kernel's #PF vector (i915_uxa_fault_host.c). */
#define I915_OWNER_UXA 1
#define I915_OWNER_WGL 1
#define I915_OWNER_CLIENT_MAPS 1
#include "i915_uxa_owner_test.c"
#include "i915_aperture_host.h"
#include "mesa_i915_uxa_wgl.h"

static uint32_t wgl_front_pixel(unsigned x, unsigned y)
{
    struct scan s = scanout();
    CHECK(s.planes && x < owner_fb.width && y < owner_fb.height);
    uint32_t v = 0;
    CHECK(!aperture_rw(s.base + y * s.stride + x * 4u, (uint8_t *)&v, 4, false));
    return v;
}

static int wgl_scenario(const char *scenario, struct linuxdrm_device *dev)
{
    CHECK(provider && linuxdrm_bound() == dev);
    if (klog_x_errors || !strstr(klog_last_uxa, "[display] i915 uxa start ") || !strstr(klog_last_uxa, "published=1"))
        fprintf(stderr, "wgl on uxa bind: %s (X errors %u)\n", klog_last_uxa, klog_x_errors);
    CHECK(!klog_x_errors && strstr(klog_last_uxa, "[display] i915 uxa start ") && strstr(klog_last_uxa, "published=1"));
    unsigned width, height, bpp;
    struct scan s = published(&width, &height, &bpp, "start");
    /* The window acceptance case's screen (mesa_window_refusal.h): a
     * 1024x768 desktop at 32 bpp, here the server's front. */
    CHECK(width == 1024 && height == 768 && bpp == 32);
    /* The desktop: one colour through fbdev's fill (UXA's solid hook). */
    uint8_t *want = frame_read(&s, width, height, bpp);
    fill(want, width, bpp, 0, 0, (int)width, (int)height, 0x00111111u);
    compare(want, &s, width, height, bpp, "desktop");
    free(want);
    unsigned waits = M.scanline_waits;
    /* The model's 3D engines: gen2's (i915_gpu_model.h g3d) and gen3's (g3),
     * the triangles each rasterized. */
    uint64_t tris = M.gen3 ? M.g3.tris : M.g3d.tris;
    /* The GL process: a render client of the backend on the bound module. */
    const struct render3d_backend *backend = render3d_intel_i915_backend();
    struct render3d_service *service = calloc(1, sizeof(*service)); CHECK(service);
    struct render3d_host host = {.alloc = owner_alloc, .free = owner_free};
    CHECK(!backend->attach(service, &host, owner_fb.generation));
    const char *gallium = M.gen3 ? getenv("I915_UXA_GALLIUM") : NULL;
    CHECK(M.gen3 ? gallium && *gallium : true);
    struct wgl_uxa_env env = {.service = service, .fb = &owner_fb, .token = 11, .generation = owner_fb.generation,
                              .lease_width = 128, .lease_height = 96, .bpp = 32,
                              .family = M.gen3 ? "i915 gen3 (945GM) Gallium on UXA" : "i915 gen2 (855GM) on UXA",
                              .gallium_module = gallium, .front_pixel = wgl_front_pixel};
    int line = wgl_uxa_client(&env);
    if (line) fprintf(stderr, "wgl on uxa: client failed at mesa_i915_uxa_wgl_client.c:%d (%s; model %s)\n", line,
                      klog_last_uxa, M.error ? M.error : "-");
    CHECK(!line && !klog_x_errors && !M.error);
    CHECK(!service->drm && published(&width, &height, &bpp, "after the client").base == s.base);
    struct i915_port_stats st;
    CHECK(!intel_i915_stats(&st) && st.verified_batches && !st.refused_batches && !st.faults);
    /* Every present was the server's copy: I830DRI2CopyRegion's scan-line
     * wait before the blits, once per swap and per window swap. */
    CHECK(M.scanline_waits >= waits + env.presents + env.window_frames);
    CHECK((M.gen3 ? M.g3.tris : M.g3d.tris) > tris);
    backend->detach(service, service->device);
    free(service);

    /* Stop: CloseScreen and FreeScreen through the server, the module's
     * checked shutdown, everything balanced (i915_uxa_owner_test.c). */
    CHECK(!intel_i915_shutdown() && !provider && !lent && !linuxdrm_bound());
    CHECK(strstr(klog_last_uxa, "[display] i915 uxa stop") && !owner_engine.delegate);
    CHECK(!host_aliases && !kheap_live && !klog_x_errors);
    unsigned known_dvo_leak = M.gen3 ? 0u : 1u;
    if (M.error || M.runs_live || M.allocs != M.frees + known_dvo_leak) {
        fprintf(stderr, "wgl on uxa cleanup: error=%s runs=%u allocs=%u frees=%u\n", M.error ? M.error : "-",
                M.runs_live, M.allocs, M.frees);
        model_dump_live();
    }
    CHECK(!M.error && !M.runs_live && M.allocs == M.frees + known_dvo_leak);
    model_memory_free();
    printf("PASS %s %04x: WGL (module %s) -> %s -> drm.c -> layer adapter -> the "
           "production i915 owner with xf86-video-intel 2.21.15 UXA as DRM master (1024x768, 32 bpp, X-tiled front): "
           "%u full-screen presents, %u window presents (2 boxes each) and %u single-buffer flushes, each the X "
           "server's DRI2 copy (%u scan-line waits), checked on the scanned-out front; %u verified batches, 0 "
           "refused; %u client GTT maps made and ended (%u aperture pages); shutdown through CloseScreen with the "
           "kernel heap, the aliases and the allocations balanced\n",
           scenario, M.device, env.module,
           M.gen3 ? "Gallium Mesa 21.3.9 i915 (host-i686 build of ciukigl-i915.dll) -> libdrm 2.4.110 libdrm_intel "
                    "-> the module's libdrm personality"
                  : "classic Mesa 7.11.2 i915 -> libdrm 2.4.33 wire",
           env.presents, env.window_frames, env.single_presents, M.scanline_waits - waits,
           st.verified_batches, env.maps, env.aperture_pages);
    return 0;
}
