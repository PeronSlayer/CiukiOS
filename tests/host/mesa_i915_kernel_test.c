/* SPDX-License-Identifier: GPL-2.0-only
 * fx-i915 end to end (round 2; round 4 on the shared Linux DRM layer): the
 * complete Mesa 7.11.2 classic i915 driver (its i830 context, as on every
 * gen2 chip) and libdrm 2.4.33 libdrm_intel, through the CiukiOS
 * DRI2/libdrm personality (sdk/mesa/drivers/i915) and the copied ioctl
 * records, into the production kernel path: the layer's CiukiOS adapter
 * (src/kernel/drivers/video/linuxdrm/adapter.c, linuxdrm_ciuki_driver: OPEN =
 * a layer file, CONTROL_REF = one Linux ioctl through drm_ioctl, PRESENT =
 * the owner's present_bo, CLOSE = the file's release) and the intel2d
 * owner's i915 platform (src/kernel/drivers/video/intel2d/i915_platform.c:
 * the hardware probe that qualifies the backend, the render3d reserve =
 * engine hand-over + module bind, present_bo = GEM PREAD into the scanout,
 * unreserve = unbind + take-back), into the Linux v6.1.100 i915 module
 * (src/kernel/drivers/video/intel2d/i915) running on the gen2 model of
 * i915_gpu_model.h. The intel2d owner's lease services (driver.c
 * intel2d_i915_*) are this file's, over the model and the real 2D engine
 * (intel2d/engine.c), which every gen2 chip hands over and takes back. Per
 * chip: the probe, the upstream screen and context set-up, a clear and a
 * flat-shaded triangle rendered by the model's command streamer from Mesa's
 * own batches, read back through glReadPixels (the shadow map path) and
 * through the kernel's present into the scanout, a mip-mapped 2D texture
 * and a cube map drawn through the verifier's texture checks, no GL error,
 * no software fallback, a clean context, unbind and hand-back. */
#include "i915_gpu_model.h"
#define USE_MGL_NAMESPACE 1
#include <GL/gl.h>
#include "ciuki_mesa.h"
#include "sdk/mesa/drivers/i915/wire.h"
#include "i915_drm.h"   /* libdrm 2.4.33 */
#include "src/kernel/drivers/video/drm/drm.h"
#include "src/kernel/drivers/video/render3d.h"
#include "src/kernel/drivers/video/linuxdrm/adapter.h"
#include "src/kernel/drivers/video/intel2d/i915_platform.h"
#include <stdarg.h>

/* The SDK's private copy of the adapter's PRESENT request (wire.h). */
_Static_assert(CM_I915_PRESENT == CIUKI_DRM_IOCTL_PRESENT, "wire.h CM_I915_PRESENT");
_Static_assert(sizeof(struct cm_i915_present) == sizeof(struct ciuki_drm_present), "wire.h cm_i915_present");
const struct render3d_backend *render3d_intel_i915_backend(void);

/* ---- the transport: a 32-bit client address space -------------------------
 * The kernel's user copies (drm_user_copy) take 32-bit addresses, as an
 * i686 CiukiOS process has. This 64-bit host process names the memory a
 * request points to by tokens below 4 GiB, valid for that request: the
 * argument's own pointers are rewritten in the kernel's copy of it, and the
 * EXECBUFFER2 object array (which holds the relocation pointers) is staged
 * with tokens and its offsets copied back after the call. */
#define TOKEN_BASE 0x10000000u
static struct token { uint8_t *host; uint32_t bytes, base; } tokens[80];
static unsigned ntokens;
static uint32_t next_token;
static uint64_t token(const void *host, uint64_t bytes)
{
    if (!host || !bytes) return 0;
    CHECK(ntokens < sizeof(tokens) / sizeof(tokens[0]) && bytes < (64u << 20));
    tokens[ntokens++] = (struct token){(uint8_t *)host, (uint32_t)bytes, next_token};
    uint32_t t = next_token;
    next_token += (((uint32_t)bytes + 4095u) & ~4095u) + 4096u;
    return t;
}
static uint8_t *untoken(uint32_t address, uint32_t bytes)
{
    for (unsigned i = 0; i < ntokens; i++) {
        struct token *t = &tokens[i];
        if (address >= t->base && address - t->base <= t->bytes && bytes <= t->bytes - (address - t->base))
            return t->host + (address - t->base);
    }
    return NULL;
}
static unsigned user_reads, user_writes;
static int t_read(void *ctx, void *dst, uint32_t address, uint32_t bytes)
{
    (void)ctx;
    if (!bytes) return 0;
    uint8_t *p = untoken(address, bytes);
    if (!p) return -EFAULT;
    memcpy(dst, p, bytes); user_reads++;
    return 0;
}
static int t_write(void *ctx, uint32_t address, const void *src, uint32_t bytes)
{
    (void)ctx;
    if (!bytes) return 0;
    uint8_t *p = untoken(address, bytes);
    if (!p) return -EFAULT;
    memcpy(p, src, bytes); user_writes++;
    return 0;
}
static const struct drm_user_copy TOKENS = {NULL, t_read, t_write};

/* ---- the intel2d owner's lease services (driver.c intel2d_i915_*) over the
 * model and the real 2D engine, and the kernel services i915_platform.c
 * calls (fbdev's presenter section, the layer's kernel platform, PMM, klog,
 * the render3d framework's init and loss). */
static struct {
    uint16_t device, bridge;
    struct intel_engine engine;
    struct fb_device fb;
    unsigned sections, takebacks, quarantines, losses, klogs;
    char lastklog[200];
} own;
int intel2d_i915_view(struct intel2d_i915_view *v)
{
    if (!own.engine.active && !own.engine.handed) return -ENODEV;
    *v = (struct intel2d_i915_view){.engine = &own.engine, .fb = own.fb, .device = own.device, .bridge_device = own.bridge,
        .subsystem_vendor = 0x8086, .subsystem_device = own.device, .revision = 2, .mmio_bus = MMIO_BUS,
        .aperture_bus = GMADR_BUS, .aperture_bytes = APERTURE};
    return 0;
}
bool intel2d_i915_mmio_ok(uint32_t offset, unsigned bytes, bool write) { return offset < MMIO_BYTES && bytes <= 4; }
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
void intel2d_i915_quarantine(const char *why) { own.quarantines++; intel_engine_quarantine(&own.engine, why); }
int fbdev_render3d_enter(uint32_t generation) { own.sections++; return generation == own.fb.generation ? 0 : -EBUSY; }
void fbdev_render3d_leave(void) { }
int linuxdrm_kernel_init(void) { model_platform_init(); return 0; }
uint32_t pmm_total_usable(void) { return 4096u; }        /* 16 MiB: below the aperture; no longer a bound (owner decision) */
void klog(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(own.lastklog, sizeof(own.lastklog), fmt, ap);
    va_end(ap);
    own.klogs++;
    if (getenv("I915_PORT_VERBOSE")) fprintf(stderr, "klog: %s\n", own.lastklog);
}
void render3d_init(struct render3d_service *s, const struct render3d_host *host, uint32_t generation,
                   const struct render3d_backend *backend, void *device, struct render3d_extent heap)
{
    (void)heap;
    s->host = *host; s->generation = generation; s->backend = backend; s->device = device; s->admission = true;
}
void render3d_device_lost(struct render3d_service *s) { own.losses++; s->quarantined = true; s->admission = false; }
static void *h_alloc(void *ctx, size_t bytes) { (void)ctx; return calloc(1, bytes); }
static void h_free(void *ctx, void *p) { (void)ctx; free(p); }

/* The kernel side of the wire: the production transport's copies
 * (render3d_transport.c: the argument copied once, the family's out bytes
 * copied back) around the DRM driver's control_ref. */
static unsigned swaps, refused, ioctls, global_names;
static int kernel_ioctl(void *opaque, unsigned command, void *data, size_t bytes)
{
    const struct cm_i915_request *r = data;
    if (!data || bytes != sizeof(*r) || r->command != command || !r->argument || r->bytes > CM_I915_ARGUMENT_MAX) return -EINVAL;
    unsigned char copy[CM_I915_ARGUMENT_MAX];
    memcpy(copy, r->argument, r->bytes);
    ntokens = 0; next_token = TOKEN_BASE;
    struct drm_i915_gem_exec_object2 staged[64], *objects = NULL;
    unsigned count = 0;
    switch (command) {
    case DRM_IOCTL_I915_GETPARAM: { struct drm_i915_getparam *g = (void *)copy; g->value = (int *)(uintptr_t)token(g->value, sizeof(int)); break; }
    case DRM_IOCTL_I915_GEM_PWRITE: case DRM_IOCTL_I915_GEM_PREAD: {
        struct drm_i915_gem_pwrite *w = (void *)copy;
        w->data_ptr = token((void *)(uintptr_t)w->data_ptr, w->size);
        break;
    }
    case DRM_IOCTL_I915_GEM_EXECBUFFER2: {
        struct drm_i915_gem_execbuffer2 *eb = (void *)copy;
        objects = (void *)(uintptr_t)eb->buffers_ptr;
        count = eb->buffer_count;
        CHECK(count <= 64);
        memcpy(staged, objects, count * sizeof(*staged));
        for (unsigned i = 0; i < count; i++)
            staged[i].relocs_ptr = token((void *)(uintptr_t)objects[i].relocs_ptr,
                                         (uint64_t)objects[i].relocation_count * sizeof(struct drm_i915_gem_relocation_entry));
        eb->buffers_ptr = token(staged, count * sizeof(*staged));
        break;
    }
    }
    ioctls++;
    if (command == CM_I915_PRESENT) swaps++;
    if (command == DRM_IOCTL_GEM_FLINK || command == DRM_IOCTL_GEM_OPEN) global_names++;
    struct ciuki_w32_render3d_args a = {.kind = CIUKI_DRM_CONTROL_REF, .resource = command, .bytes = sizeof(struct ciuki_drm_ioctl_ref)};
    struct drm_control_ref ref = {.user = &TOKENS, .ioctl = {(uint32_t)token(r->argument, r->bytes), r->bytes, 0, 0},
                                  .argument = copy, .argument_bytes = r->bytes, .record_bytes = sizeof(struct ciuki_drm_ioctl_ref)};
    int e = linuxdrm_ciuki_driver.control_ref(opaque, &a, &ref);
    uint32_t out = linuxdrm_ciuki_driver.control_out(command, copy, r->bytes);
    if (out) {
        /* The caller's own pointers, not the tokens, go back. */
        if (command == DRM_IOCTL_I915_GETPARAM) ((struct drm_i915_getparam *)copy)->value = ((struct drm_i915_getparam *)r->argument)->value;
        memcpy(r->argument, copy, out);
    }
    for (unsigned i = 0; i < count; i++) objects[i].offset = staged[i].offset;
    if (e) { refused++; if (getenv("I915_PORT_VERBOSE")) fprintf(stderr, "ioctl %08x: %d\n", command, e); }
    return e;
}

static void run(uint16_t device, uint16_t bridge, const char *name, uint32_t scan_pitch)
{
    model_reset(device, bridge, false);
    memset(&own, 0, sizeof(own));
    own.device = device; own.bridge = bridge;
    /* The 2D owner runs first, as at boot: reservation, ring start and
     * self-check (no window at boot since round 3: decision 2). */
    M.regs[R_HWS_PGA / 4] = OWNER_HWS;
    own.fb = (struct fb_device){.width = 64, .height = 48, .pitch = scan_pitch, .size = scan_pitch * 48u, .phys = GMADR_BUS,
        .mapped = M.scan, .bpp = 32, .present = true, .handle = 1, .generation = 42, .red_size = 8, .red_pos = 16,
        .green_size = 8, .green_pos = 8, .blue_size = 8};
    owner_io = (struct intel_io){0, o_read, o_write, o_pte, o_set_pte, o_publish, o_status, o_now, o_relax, o_valid};
    CHECK(!intel_reserve(&own.engine, &own.fb, &owner_io, (uint32_t *)(M.window + WINDOW_PAGES * 4096u),
                         WINDOW_BUS + WINDOW_PAGES * 4096u, ENTRIES, device));
    CHECK(!intel_engine_start(&own.engine));
    CHECK(!intel_engine_selfcheck(&own.engine, o_now(0) + INTEL_WAIT_US));
    /* The self-test check's hardware probe qualifies the backend for this
     * display generation (i915_platform.c intel_i915_probe): hand-over,
     * bind, two verified COLOR_BLT batches read back, unbind, take-back. */
    int e = intel_i915_probe(own.fb.generation);
    if (e) { fprintf(stderr, "%s: probe %d %s / %s\n", name, e, own.lastklog, M.lastlog); exit(1); }
    CHECK(own.engine.active && !own.engine.handed && own.takebacks == 1);
    const struct render3d_backend *backend = render3d_intel_i915_backend();
    CHECK(backend->drm == &linuxdrm_ciuki_driver && backend->qualified(NULL, own.fb.generation));
    struct render3d_service *svc = calloc(1, sizeof(*svc));
    CHECK(svc);
    const struct render3d_host host = {.alloc = h_alloc, .free = h_free};
    CHECK(!backend->attach(svc, &host, own.fb.generation));
    struct ciuki_w32_render3d_args oa = {.kind = CIUKI_DRM_QUERY, .format = 32, .levels = 24, .width = 64, .height = 48};
    struct ciuki_drm_info info;
    void *client = NULL;
    unsigned sections = own.sections;
    CHECK(!linuxdrm_ciuki_driver.open(svc, &oa, &info, &client) && !client && own.sections == sections);   /* QUERY: no hardware */
    /* drm.c: the backend's reserve before the first client's open. */
    e = backend->reserve(svc->device);
    if (e) { fprintf(stderr, "%s: reserve %d %s / %s\n", name, e, own.lastklog, M.lastlog); exit(1); }
    CHECK(own.engine.handed);                            /* the 2D path is stopped while the module runs */
    oa.kind = CIUKI_DRM_OPEN;
    e = linuxdrm_ciuki_driver.open(svc, &oa, &info, &client);
    if (e) { fprintf(stderr, "%s: OPEN %d %s\n", name, e, M.lastlog); exit(1); }
    CHECK(client && info.driver == CM_I915_DRIVER_ID && info.chipset == device);
    swaps = refused = ioctls = global_names = user_reads = user_writes = 0;
    const unsigned w = 64, h = 48;
    struct cm_display d = {.driver = info.driver, .chipset = info.chipset, .width = w, .height = h, .color_bits = 32,
        .depth_bits = 24, .double_buffer = 1, .alpha_bits = 8, .stencil_bits = 8, .color_pitch = info.color_pitch,
        .depth_pitch = info.depth_pitch, .opaque = client, .ioctl = kernel_ioctl};
    struct cm_context *ctx = cm_create(&d, NULL);
    if (!ctx) { fprintf(stderr, "%s: context creation failed (refused %u, %s, %s)\n", name, refused, M.error ? M.error : "-", M.lastlog); exit(1); }
    const char *renderer = (const char *)glGetString(GL_RENDERER);
    glViewport(0, 0, (GLsizei)w, (GLsizei)h);
    glClearColor(0, 0, 1, 1); glClearDepth(1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glDisable(GL_DEPTH_TEST); glDisable(GL_BLEND); glDisable(GL_TEXTURE_2D);
    glShadeModel(GL_FLAT);
    glMatrixMode(GL_PROJECTION); glLoadIdentity(); glOrtho(0, w, 0, h, -1, 1);
    glMatrixMode(GL_MODELVIEW); glLoadIdentity();
    glColor3f(1, 0, 0);
    glBegin(GL_TRIANGLES); glVertex2f(4, 4); glVertex2f(40, 4); glVertex2f(4, 40); glEnd();
    glFinish();
    CHECK(glGetError() == GL_NO_ERROR);
    uint32_t px[4] = {0};
    glReadPixels(8, 8, 1, 1, GL_BGRA, GL_UNSIGNED_BYTE, &px[0]);       /* inside the triangle */
    glReadPixels(50, 40, 1, 1, GL_BGRA, GL_UNSIGNED_BYTE, &px[1]);     /* outside: the clear colour */
    CHECK(glGetError() == GL_NO_ERROR);
    /* Lead decision 9: Mesa's flipped copy from the window
     * (intel_tex_copy.c 129-133: negative source pitch, base 0, src_y the
     * rectangle's top row) must pass the verifier and land the right way
     * up: window (24..39, 0..15) into a 16x16 texture. GL row 0 (window
     * bottom) is below the triangle (blue); texel (2, 10) = window (26, 10)
     * is inside it (red); texel (15, 15) = window (39, 15) is past its
     * hypotenuse x + y = 44 (blue). A copy without the flip would put
     * window row 15 (red up to x = 28) into texel row 0. */
    {
        unsigned mirrored = M.mirrored;
        static uint32_t copied[16 * 16];
        GLuint ct;
        glGenTextures(1, &ct);
        glBindTexture(GL_TEXTURE_2D, ct);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 16, 16, 0, GL_BGRA, GL_UNSIGNED_BYTE, NULL);
        glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 24, 0, 16, 16);
        glGetTexImage(GL_TEXTURE_2D, 0, GL_BGRA, GL_UNSIGNED_BYTE, copied);
        glDeleteTextures(1, &ct);
        if (glGetError() != GL_NO_ERROR || refused || M.error || M.mirrored == mirrored ||
            (copied[0] & 0xffffff) != 0x0000ffu || (copied[4] & 0xffffff) != 0x0000ffu ||
            (copied[10 * 16 + 2] & 0xffffff) != 0xff0000u || (copied[15 * 16 + 15] & 0xffffff) != 0x0000ffu) {
            fprintf(stderr, "%s: flipped copy: refused %u, model %s, mirrored blits %u, texels %08x %08x %08x %08x, %s\n", name,
                    refused, M.error ? M.error : "-", M.mirrored - mirrored, copied[0], copied[4], copied[10 * 16 + 2],
                    copied[15 * 16 + 15], M.lastlog);
            exit(1);
        }
    }
    CHECK(!cm_swap(ctx));
    struct cm_cost cost; cm_get_cost(ctx, &cost);
    if (M.error || cost.error || cost.fallback_mask || refused || (px[0] & 0xffffff) != 0xff0000u || (px[1] & 0xffffff) != 0x0000ffu ||
        swaps != 1 || !M.g3d.tris || !M.g3d.pixels) {
        fprintf(stderr, "%s: model error %s, GL error %d, fallback %u, refused %u, inside %08x outside %08x, swaps %u, "
                "3D prims %u tris %u rects %u pixels %u states %u, blits %u\n", name, M.error ? M.error : "-", cost.error,
                cost.fallback_mask, refused, px[0], px[1], swaps, M.g3d.prims, M.g3d.tris, M.g3d.rects, M.g3d.pixels, M.g3d.states,
                M.nblits);
        exit(1);
    }
    /* The presented back buffer in the scanout: row 47 - 8 (GL's origin is
     * the bottom). */
    uint32_t in = 0, outside = 0;
    memcpy(&in, M.scan + (h - 1 - 8) * scan_pitch + 8 * 4, 4);
    memcpy(&outside, M.scan + (h - 1 - 40) * scan_pitch + 50 * 4, 4);
    CHECK((in & 0xffffff) == 0xff0000u && (outside & 0xffffff) == 0x0000ffu);
    /* Textured primitives: a 16x16 2D map with its whole mip chain and an
     * 8x8 cube map. Mesa's own layouts (i915_tex_layout.c) and buffer
     * sizes must pass the verifier's map extents (verifier.c check_maps). */
    static uint32_t texels[16 * 16];
    for (unsigned i = 0; i < 256; i++) texels[i] = 0xff000000u | (i * 0x010203u);
    GLuint tex[2];
    glGenTextures(2, tex);
    glBindTexture(GL_TEXTURE_2D, tex[0]);
    for (int level = 0, size = 16; size >= 1; level++, size /= 2)
        glTexImage2D(GL_TEXTURE_2D, level, GL_RGBA, size, size, 0, GL_BGRA, GL_UNSIGNED_BYTE, texels);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glEnable(GL_TEXTURE_2D);
    glBegin(GL_TRIANGLES); glTexCoord2f(0, 0); glVertex2f(10, 10); glTexCoord2f(1, 0); glVertex2f(30, 10);
    glTexCoord2f(0, 1); glVertex2f(10, 30); glEnd();
    glDisable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_CUBE_MAP, tex[1]);
    for (int face = 0; face < 6; face++)
        glTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + face, 0, GL_RGBA, 8, 8, 0, GL_BGRA, GL_UNSIGNED_BYTE, texels);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glEnable(GL_TEXTURE_CUBE_MAP);
    glBegin(GL_TRIANGLES); glTexCoord3f(1, 0, 0); glVertex2f(40, 10); glTexCoord3f(0, 1, 0); glVertex2f(60, 10);
    glTexCoord3f(0, 0, 1); glVertex2f(40, 30); glEnd();
    glDisable(GL_TEXTURE_CUBE_MAP);
    glFinish();
    glDeleteTextures(2, tex);
    if (glGetError() != GL_NO_ERROR || refused || M.error) {
        fprintf(stderr, "%s: textured primitives: GL error, refused %u, model %s, %s\n", name, refused, M.error ? M.error : "-", M.lastlog);
        exit(1);
    }
    struct i915_port_stats st;
    CHECK(!intel_i915_stats(&st));
    /* Owner decision 2026-11-25 14:35: the chip's whole GTT aperture, no
     * bound below it (the round-4 quarter of RAM would be 1024 pages here). */
    CHECK(st.ram_pages == APERTURE / 4096u);
    /* Every Mesa batch went through the CiukiOS verifier (D5) and ran from
     * its shadow; Mesa's one-past drawing rectangle was narrowed. */
    if (!st.verified_batches || st.refused_batches || !st.clamped_rects || st.faults) {
        fprintf(stderr, "%s: verifier %u verified, %u refused, %u clamped, %u faults\n", name, st.verified_batches,
                st.refused_batches, st.clamped_rects, st.faults);
        exit(1);
    }
    cm_destroy(ctx);
    /* N5 (round 3): the DRI2 names never reach the kernel. */
    CHECK(!global_names);
    e = linuxdrm_ciuki_driver.close(client);
    if (e) { fprintf(stderr, "%s: CLOSE %d %s\n", name, e, M.lastlog); exit(1); }
    /* drm.c: the backend's unreserve after the last close: unbind, take-back. */
    backend->unreserve(svc->device);
    CHECK(own.takebacks == 2 && !own.quarantines && !own.losses && !svc->quarantined);
    CHECK(intel_i915_stats(&st) == -ENODEV);             /* no module bound */
    /* Taken back: the 2D ring runs again and draws. */
    CHECK(own.engine.active && !own.engine.handed && !own.engine.quarantined);
    struct fb_rect rect = {0, 0, 8, 4};
    CHECK(!own.engine.ops.fill_rect(&own.engine, &rect, 0x0000ff00u));
    uint32_t px2; memcpy(&px2, M.scan, 4); CHECK(px2 == 0x0000ff00u);
    CHECK(!intel_engine_stop(&own.engine));
    for (unsigned i = WINDOW_FIRST; i < ENTRIES; i++) if (i < own.engine.first || i >= own.engine.first + OWNER_PAGES) CHECK(!(M.gtt[i] & 1u) || i < 0x200);
    for (unsigned i = 0; i < OWNER_PAGES; i++) CHECK(M.gtt[own.engine.first + i] == 0);
    CHECK(!M.runs_live && M.allocs == M.frees);
    CHECK(M.regs[R_HWS_PGA / 4] == OWNER_HWS && !(M.regs[R_CTL / 4] & 1u) && !M.error);
    if (M.warns) { fprintf(stderr, "upstream WARN during the run: %s\n", M.lastlog); exit(1); }
    backend->detach(svc, svc->device);
    free(svc);
    printf("PASS mesa i915 %04x (%s): %s; hardware probe qualified the backend; reserve = intel2d hand-over + module bind, "
           "unreserve = unbind + take-back; %u verified batches (run from the shadow), %u ioctls through the layer's CiukiOS "
           "adapter (family %u; %u user reads, %u writes; DRI2 names process-local), 3D: %u primitives, %u triangles, %u pixels, "
           "%u state packets; blits %u (%u mirrored: Mesa's flipped glCopyTexSubImage2D); glReadPixels and the kernel present "
           "(present_bo, GEM PREAD into the scanout) agree (scanout pitch %u); RAM budget %u pages\n", device, name, renderer,
           st.verified_batches, ioctls, info.driver, user_reads, user_writes, M.g3d.prims, M.g3d.tris, M.g3d.pixels,
           M.g3d.states, M.nblits, M.mirrored, scan_pitch, st.ram_pages);
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    M.window = aligned_alloc(4096, (WINDOW_PAGES + OWNER_PAGES) * 4096u);
    M.scan = aligned_alloc(4096, SCAN_BYTES);
    uint8_t *w = M.window, *scan = M.scan;
    model_platform_init();
    run(0x3577, 0x3575, "830M", 512);      /* lead decision 7: the 2D owner admits it */
    run(0x2562, 0x2560, "845G", 256);
    run(0x3582, 0x3580, "855GM", 512);
    run(0x2572, 0x2570, "865G", 256);      /* lead decision 7 */
    free(w); free(scan);
    printf("PASS mesa i915 -> layer adapter -> intel2d i915 platform -> Linux v6.1.100 i915 module: Mesa 7.11.2 i830 end to end on the gen2 model\n");
    return 0;
}
