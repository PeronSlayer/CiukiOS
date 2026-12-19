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
 * engine hand-over + module bind, present_bo = the object's GTT view into
 * the scanout (round 8: i915_port_present_gtt, through the GTT and the
 * fence registers; GEM PREAD before round 7),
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
 * no software fallback, a clean context, unbind and hand-back.
 * Round 6 (lead decision: E7221 3D through the classic driver): the same on
 * the E7221 (0x258a) on the gen3 model, where Mesa 7.11.2 creates its i915
 * context (intel_screen.c 507-511) and draws from vertex buffers (S0/S1 and
 * sequential indirect primitives, intel_tris.c 243-276) through the gen3
 * verifier tables; the owner's gen3 services (GTTADR lease, the flush page
 * the owner enabled, its admitted configuration writes), as
 * gallium_i915_port_kernel.c gives the production gen3 platform. Extra
 * E7221 scenes: a wide mip-mapped map (the 915 layout), a non-mip-mapped
 * map whose MAX_LOD carries the whole chain (the sampler's mip filter), and
 * a rendering into mip level 1 through a framebuffer object (a drawing
 * offset: the drawing rectangle in buffer coordinates).
 * fx-drmrender: per chip, WineD3D's capability screen beside the lease
 * holder: a render client (adapter.c ld_open_render, a render-minor file of
 * the i915 module), the classic driver's read_only screen on it (no DRI2
 * buffers), its strings and limits, every request answered by upstream
 * drm_ioctl_permit for a render file without a refusal. */
#include "i915_gpu_model.h"
#define USE_MGL_NAMESPACE 1
#define GL_GLEXT_PROTOTYPES             /* round 6: EXT_framebuffer_object (glapitemp.h static entry points) */
#include <GL/gl.h>
#include "ciuki_mesa.h"
#include "sdk/mesa/drivers/i915/wire.h"
#include "i915_drm.h"   /* libdrm 2.4.33 */
#include "src/kernel/drivers/video/drm/drm.h"
#include "src/kernel/drivers/video/render3d.h"
#include "src/kernel/drivers/video/linuxdrm/adapter.h"
#include "src/kernel/drivers/video/intel2d/i915_platform.h"
#include "i915_aperture_host.h"   /* round 8: the client's GTT maps over the model's aperture */
#include <stdarg.h>
static uint32_t fixture_generation=42;

/* The SDK's private copies of the adapter's PRESENT, MAP and UNMAP requests (wire.h). */
_Static_assert(CM_I915_PRESENT == CIUKI_DRM_IOCTL_PRESENT, "wire.h CM_I915_PRESENT");
_Static_assert(sizeof(struct cm_i915_present) == sizeof(struct ciuki_drm_present), "wire.h cm_i915_present");
_Static_assert(CM_I915_MAP == CIUKI_DRM_IOCTL_MAP && CM_I915_UNMAP == CIUKI_DRM_IOCTL_UNMAP, "wire.h MAP/UNMAP");
_Static_assert(sizeof(struct cm_i915_map) == sizeof(struct ciuki_drm_map), "wire.h cm_i915_map");
_Static_assert(sizeof(struct cm_i915_unmap) == sizeof(struct ciuki_drm_unmap), "wire.h cm_i915_unmap");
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
    bool gen3;                          /* round 6: the E7221 on the gen3 model */
    unsigned cfg_writes;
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
        .aperture_bus = GMADR_BUS, .aperture_bytes = APERTURE,
        /* Round 9: the model's firmware scanout lies in stolen memory 1:1
         * from GGTT 0 (model_reset), plane A on pipe A. */
        .stolen_bus = SCAN_BUS, .stolen_bytes = SCAN_BYTES, .plane_pipe = 0};
    if (own.gen3) { v->gtt_bus = GTT_BUS; v->ifp_bus = IFP_BUS; v->gen3 = true; }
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
/* Round 5: the gen3 owner services; a gen2 platform never calls them.
 * Round 6: the E7221's, with driver.c's admitted writes (the flush page the
 * owner enabled, GDRST 0/1), as gallium_i915_port_kernel.c. */
void intel2d_i915_ifp_write(uint32_t offset, uint32_t value)
{
    if (!own.gen3) { M.error = "gen2 flush-page write"; return; }
    ifp_write(NULL, offset, value);
}
int intel2d_i915_config_write(unsigned function, unsigned where, uint32_t value, unsigned bytes)
{
    if (own.gen3 && ((function == 1 && where == 0x60 && bytes == 4 && value == (IFP_BUS | 1u)) ||
                     (function == 0 && where == 0xc0 && bytes == 1 && value <= 1u))) {
        own.cfg_writes++;
        return pci_write(NULL, function, where, value, bytes);
    }
    M.error = own.gen3 ? "configuration write outside the owner's admitted set" : "gen2 configuration write";
    return -EPERM;
}
/* The 2D owner's gen3 publication: the flush-page write. */
static int o_publish3(void *c, const void *p, unsigned bytes, struct intel_wait *w)
{ (void)c; (void)p; (void)bytes; (void)w; M.ifp_writes++; return 0; }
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
static unsigned swaps, refused, ioctls, global_names, gtt_maps;
static int kernel_ioctl(void *opaque, unsigned command, void *data, size_t bytes)
{
    const struct cm_i915_request *r = data;
    if (!data || bytes != sizeof(*r) || r->command != command || !r->argument || r->bytes > CM_I915_ARGUMENT_MAX) return -EINVAL;
    /* Round 8: the client's stores through its GTT maps reach the aperture
     * before the kernel (and the GPU) runs; the pages fault in again after. */
    ap_sync();
    if (command == CM_I915_MAP) gtt_maps++;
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

static void gen3_scenes(const char *name);
static void tiled_scenes(const char *name, bool gen3);
static void run(uint16_t device, uint16_t bridge, const char *name, uint32_t scan_pitch, uint32_t dcc, bool unreadable)
{
    bool gen3 = device == 0x258a;
    model_reset(device, bridge, gen3);
    /* Round 7: the memory configuration Linux reads at the GGTT's fence
     * setup (DCC, intel_mchbar_regs.h 36-42; detect_bit_6_swizzle). Round
     * 8: or a machine whose MCHBAR read fails while its memory controller
     * swizzles by `dcc` (Linux: GEM_QUIRK_PIN_SWIZZLED_PAGES). */
    M.regs[0x10200u / 4] = dcc;
    M.dcc_unreadable = unreadable;
    M.hw_dcc = dcc;
    unsigned maps0 = aps.maps;
    memset(&own, 0, sizeof(own));
    own.device = device; own.bridge = bridge; own.gen3 = gen3;
    if (gen3) M.ifpaddr = IFP_BUS | 1u;                 /* driver.c start(): the owner enabled its flush page */
    /* The 2D owner runs first, as at boot: reservation, ring start and
     * self-check (no window at boot since round 3: decision 2). */
    M.regs[R_HWS_PGA / 4] = OWNER_HWS;
    own.fb = (struct fb_device){.width = 64, .height = 48, .pitch = scan_pitch, .size = scan_pitch * 48u, .phys = GMADR_BUS,
        .mapped = M.scan, .bpp = 32, .present = true, .handle = 1, .generation = ++fixture_generation, .red_size = 8, .red_pos = 16,
        .green_size = 8, .green_pos = 8, .blue_size = 8};
    /* Round 10: the scanout entries the platform leases to the module. */
    M.lease_pages = (own.fb.pitch * own.fb.height + 4095u) / 4096u;
    owner_io = (struct intel_io){0, o_read, o_write, o_pte, o_set_pte, gen3 ? o_publish3 : o_publish, o_status, o_now,
                                 o_relax, o_valid};
    CHECK(!intel_reserve(&own.engine, &own.fb, &owner_io, (uint32_t *)(M.window + RAM_PAGES * 4096u),
                         WINDOW_BUS + RAM_PAGES * 4096u, ENTRIES, device));
    CHECK(!intel_engine_start(&own.engine));
    CHECK(!intel_engine_selfcheck(&own.engine, o_now(0) + INTEL_WAIT_US));
    /* The self-test check's hardware probe qualifies the backend for this
     * display generation (i915_platform.c intel_i915_probe): hand-over,
     * bind, two verified COLOR_BLT batches read back, unbind, take-back. */
    const struct render3d_backend *backend = render3d_intel_i915_backend();
    int e = backend->prepare(own.fb.generation);
    if (e) { fprintf(stderr, "%s: probe %d %s / %s\n", name, e, own.lastklog, M.lastlog); exit(1); }
    CHECK(own.engine.active && !own.engine.handed && own.takebacks == 1);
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
    swaps = refused = ioctls = global_names = user_reads = user_writes = gtt_maps = 0;
    const unsigned w = 64, h = 48;
    struct cm_display d = {.driver = info.driver, .chipset = info.chipset, .width = w, .height = h, .color_bits = 32,
        .depth_bits = 24, .double_buffer = 1, .alpha_bits = 8, .stencil_bits = 8, .color_pitch = info.color_pitch,
        .depth_pitch = info.depth_pitch, .opaque = client, .ioctl = kernel_ioctl};
    struct cm_context *ctx = cm_create(&d, NULL);
    if (!ctx) { fprintf(stderr, "%s: context creation failed (refused %u, %s, %s)\n", name, refused, M.error ? M.error : "-", M.lastlog); exit(1); }
    const char *renderer = (const char *)glGetString(GL_RENDERER);
    char renderer_copy[128];   /* fx-drmrender: intelGetString's static buffer is reused */
    snprintf(renderer_copy, sizeof(renderer_copy), "%s", renderer);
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
    unsigned prims = gen3 ? M.g3.prims : M.g3d.prims, tris = gen3 ? M.g3.tris : M.g3d.tris;
    unsigned pixels = gen3 ? M.g3.pixels : M.g3d.pixels, states = gen3 ? M.g3.states : M.g3d.states;
    if (M.error || cost.error || cost.fallback_mask || refused || (px[0] & 0xffffff) != 0xff0000u || (px[1] & 0xffffff) != 0x0000ffu ||
        swaps != 1 || !tris || !pixels || (gen3 && !M.g3.indirect)) {
        fprintf(stderr, "%s: model error %s, GL error %d, fallback %u, refused %u, inside %08x outside %08x, swaps %u, "
                "3D prims %u tris %u pixels %u states %u (indirect %u), blits %u\n", name, M.error ? M.error : "-", cost.error,
                cost.fallback_mask, refused, px[0], px[1], swaps, prims, tris, pixels, states, M.g3.indirect, M.nblits);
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
    /* Round 6: the i915 context draws cube maps only with CLAMP or
     * CLAMP_TO_EDGE coordinates (Mesa 7.11.2 i915_texstate.c 311-317; the
     * default REPEAT is a software fallback there); the i830 context takes
     * either. */
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    /* Round 6: the same combiner (MODULATE) as the 2D map above. Mesa
     * 7.11.2's i915 context re-uploads a fragment program only when its
     * instructions differ (i915_program.c 549-557, up to 21.3.9), not its
     * declarations, and these two programs differ only in DCL S0's sample
     * type: the cube would be sampled through the 2D declaration and the
     * next 2D map through the cube one (which the verifier refuses: a cube
     * layout's extent past a 2D object). The listed patch
     * (sdk/mesa/drivers/i915/patches/0001-i915-upload-program-declarations.patch)
     * compares the declarations too; the cube's texels below and the
     * REPLACE scenes after it prove both directions. */
    unsigned cube_texels = M.g3.cube_texels;
    glEnable(GL_TEXTURE_CUBE_MAP);
    glBegin(GL_TRIANGLES); glTexCoord3f(1, 0, 0); glVertex2f(40, 10); glTexCoord3f(0, 1, 0); glVertex2f(60, 10);
    glTexCoord3f(0, 0, 1); glVertex2f(40, 30); glEnd();
    glDisable(GL_TEXTURE_CUBE_MAP);
    glFinish();
    glDeleteTextures(2, tex);
    if (glGetError() != GL_NO_ERROR || refused || M.error || (gen3 && M.g3.cube_texels == cube_texels)) {
        fprintf(stderr, "%s: textured primitives: GL error, refused %u, model %s, cube texels %u, %s\n", name, refused,
                M.error ? M.error : "-", M.g3.cube_texels - cube_texels, M.lastlog);
        exit(1);
    }
    if (gen3) gen3_scenes(name);
    tiled_scenes(name, gen3);
    struct i915_port_stats st;
    CHECK(!intel_i915_stats(&st));
    /* Round 9 (contract 20.3): the module took the firmware scanout over and
     * every present was the X server's blitter copy (scan-line wait). */
    CHECK(st.front && st.blt_presents && st.scanline_waits == st.blt_presents && !st.gtt_presents);
    /* Round 10 (contract 21): the production platform lent the whole stolen
     * range and leased the scanout's entries: the plane object at its
     * fixed GGTT address 0, bound with the leased values; the ring and the
     * scratch in stolen memory, the ring's CPU path the owner's view. */
    if (!st.front_fixed || st.front_gtt || st.stolen_pages != SCAN_BYTES / 4096u || !st.ring_stolen ||
        !st.scratch_stolen || st.stolen_views_live != 1 || st.lease_writes != M.lease_pages) {
        fprintf(stderr, "%s: front_fixed %d gtt %x stolen %u ring %d scratch %d views %u lease %u/%u\n",
                name, st.front_fixed, st.front_gtt, st.stolen_pages, st.ring_stolen, st.scratch_stolen,
                st.stolen_views_live, st.lease_writes, M.lease_pages);
        exit(1);
    }
    /* Owner decision 2026-11-25 14:35: the chip's whole GTT aperture, no
     * bound below it (the round-4 quarter of RAM would be 1024 pages here). */
    CHECK(st.ram_pages == APERTURE / 4096u);
    /* Every Mesa batch went through the CiukiOS verifier (D5) and ran from
     * its shadow; Mesa's one-past drawing rectangle was narrowed (the i830
     * context; the i915 context programs width - 1, i915_vtbl.c 666-668,
     * and draws through sequential indirect primitives). */
    if (!st.verified_batches || st.refused_batches || (!gen3 && !st.clamped_rects) || (gen3 && !st.indirect_prims) ||
        st.faults) {
        fprintf(stderr, "%s: verifier %u verified, %u refused, %u clamped, %u indirect primitives, %u faults\n", name,
                st.verified_batches, st.refused_batches, st.clamped_rects, st.indirect_prims, st.faults);
        exit(1);
    }
    cm_destroy(ctx);
    /* N5 (round 3): the DRI2 names never reach the kernel. */
    CHECK(!global_names);
    /* Round 8: libdrm unmapped every GTT map (its bufmgr's destroy), every
     * store reached the aperture, the module answered each fault. */
    if (aps.live || aps.failure || aps.maps == maps0) {
        fprintf(stderr, "%s: GTT maps: %u live, %u made, failure %s\n", name, aps.live, aps.maps - maps0,
                aps.failure ? aps.failure : "-");
        exit(1);
    }
    /* fx-drmrender: the capability screen on a render client, beside the
     * lease holder's file (still open). sdk/mesa/device.c gives the screen
     * the QUERY's layout (classic path) and opens the render client with
     * the same request. */
    unsigned probe_ioctls = 0;
    GLint probe_texture = 0, probe_units = 0;
    {
        struct ciuki_w32_render3d_args qa = {.kind = CIUKI_DRM_QUERY, .format = 32, .levels = 24, .width = 64, .height = 48};
        struct ciuki_drm_info qinfo, rinfo;
        void *none = NULL, *rclient = NULL;
        CHECK(!linuxdrm_ciuki_driver.open(svc, &qa, &qinfo, &none) && !none);
        struct ciuki_w32_render3d_args ra = qa;
        ra.kind = CIUKI_DRM_OPEN;
        CHECK(linuxdrm_ciuki_driver.open_render);
        e = linuxdrm_ciuki_driver.open_render(svc, &ra, &rinfo, &rclient);
        if (e) { fprintf(stderr, "%s: render OPEN %d %s\n", name, e, M.lastlog); exit(1); }
        CHECK(rclient && rinfo.driver == qinfo.driver && rinfo.chipset == device && !rinfo.front && !rinfo.back &&
              !rinfo.color_pitch && !rinfo.flags);
        unsigned refused0 = refused, ioctls0 = ioctls, names0 = global_names, swaps0 = swaps;
        struct cm_display pd = {.driver = qinfo.driver, .chipset = qinfo.chipset, .width = w, .height = h,
            .color_bits = 32, .depth_bits = 24, .double_buffer = 1, .alpha_bits = 8, .stencil_bits = 8,
            .color_pitch = qinfo.color_pitch, .depth_pitch = qinfo.depth_pitch, .read_only = 1, .render = 1,
            .opaque = rclient, .ioctl = kernel_ioctl};
        struct cm_context *pctx = cm_create(&pd, NULL);
        if (!pctx) { fprintf(stderr, "%s: capability screen refused (refused %u, %s)\n", name, refused - refused0, M.lastlog); exit(1); }
        const char *prenderer = (const char *)glGetString(GL_RENDERER);
        glGetIntegerv(GL_MAX_TEXTURE_SIZE, &probe_texture);
        glGetIntegerv(GL_MAX_TEXTURE_UNITS, &probe_units);
        CHECK(glGetError() == GL_NO_ERROR);
        if (!prenderer || strcmp(prenderer, renderer_copy)) {
            fprintf(stderr, "%s: capability renderer \"%s\", context renderer \"%s\"\n", name, prenderer ? prenderer : "-",
                    renderer_copy);
            exit(1);
        }
        /* i830_context.c 84-95 (I830_TEX_UNITS 4), i915_context.c 131-146 (I915_TEX_UNITS 8); MaxTextureLevels 12. */
        CHECK(probe_texture == 2048 && probe_units == (gen3 ? 8 : 4));
        cm_destroy(pctx);
        probe_ioctls = ioctls - ioctls0;
        if (refused != refused0 || global_names != names0 || swaps != swaps0 || !probe_ioctls) {
            fprintf(stderr, "%s: capability screen: %u refused, %u names, %u presents, %u ioctls\n", name,
                    refused - refused0, global_names - names0, swaps - swaps0, probe_ioctls);
            exit(1);
        }
        e = linuxdrm_ciuki_driver.close(rclient);
        if (e) { fprintf(stderr, "%s: render CLOSE %d %s\n", name, e, M.lastlog); exit(1); }
    }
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
    if (gen3) CHECK(M.ifp_writes && M.ifpaddr == (IFP_BUS | 1u));     /* gen3: flushed through the owner's page, left enabled */
    if (M.warns) { fprintf(stderr, "upstream WARN during the run: %s\n", M.lastlog); exit(1); }
    backend->detach(svc, svc->device);
    free(svc);
    printf("PASS mesa i915 %04x (%s): %s; hardware probe qualified the backend; reserve = intel2d hand-over + module bind, "
           "unreserve = unbind + take-back; %u verified batches (run from the shadow), %u ioctls through the layer's CiukiOS "
           "adapter (family %u; %u user reads, %u writes; DRI2 names process-local), 3D: %u primitives, %u triangles, %u pixels, "
           "%u state packets; blits %u (%u mirrored: Mesa's flipped glCopyTexSubImage2D); fx-drmrender: the capability screen "
           "on a render client beside it (same renderer, max texture %d, %d units, %u ioctls, none refused, no name, no "
           "present); glReadPixels and the kernel present "
           "(round 9: present_bo by the blitter into the initial plane object, %u presents, %u scan-line waits; %u through the "
           "GTT) agree (scanout pitch %u); RAM budget %u pages%s; round 8: %u GTT maps "
           "(MAP of the module's mmap offsets), %u pages loaded through the aperture, %u written back, %u kernel faults after "
           "revokes, %u CPU spans through a fence, %u fenced blit spans, %u bit-6-swizzled tiled accesses (DCC %08x%s)\n",
           device, name, renderer_copy,
           st.verified_batches, ioctls, info.driver, user_reads, user_writes, prims, tris, pixels,
           states, M.nblits, M.mirrored, probe_texture, probe_units, probe_ioctls, st.blt_presents, st.scanline_waits, st.gtt_presents, scan_pitch, st.ram_pages,
           gen3 ? "; gen3: the classic i915 context, sequential indirect primitives from vertex buffers" : "",
           aps.maps - maps0, aps.aperture_pages, aps.writebacks, aps.kernel_faults, M.cpu_fenced_spans, M.fenced_spans,
           M.swizzled_spans, dcc, unreadable ? ", MCHBAR unreadable: Linux reports no swizzle and pins the pages" : "");
    if (gen3) printf("  %s: %u indirect primitives verified (vertex buffers inside the client), %u drawn by the model; "
                     "%u texels, %u cube texels; %u flush-page writes\n", name, st.indirect_prims, M.g3.indirect,
                     M.g3.texels, M.g3.cube_texels, M.ifp_writes);
}

/* Round 6: the E7221 scenes for the verifier's gen3 rules of the classic
 * driver (verifier.c gen3 block, round 6). */
static uint32_t texel_at(const uint32_t *map, unsigned pitch, unsigned x, unsigned y) { return map[y * pitch + x] & 0xffffffu; }
static void gen3_scenes(const char *name)
{
    unsigned refused0 = refused;
    /* (1) A wide mip-mapped map, 32x8 with its whole chain (6 levels): the
     * classic 915 layout stacks the levels below ALIGN(height, 2) rows
     * (i915_tex_layout.c i915_miptree_layout_2d): 8 + 4 + 2 + 2 + 2 + 2 =
     * 20 rows of 128 bytes. The round-4 extent (level 1 below max(w, h)
     * = 32 rows) exceeded Mesa's object. Sampled at level 0 by the model:
     * texel (5, 2) of the map (green ramp) lands in the triangle. */
    static uint32_t wide[32 * 8];
    for (unsigned i = 0; i < 32 * 8; i++) wide[i] = 0xff000000u | ((i % 32) * 8u << 8) | (i / 32) * 30u;
    GLuint t[3];
    glGenTextures(3, t);
    glBindTexture(GL_TEXTURE_2D, t[0]);
    for (int level = 0, w = 32, h = 8; w >= 1; level++, w /= 2, h = h > 1 ? h / 2 : 1)
        glTexImage2D(GL_TEXTURE_2D, level, GL_RGBA, w, h, 0, GL_BGRA, GL_UNSIGNED_BYTE, wide);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST_MIPMAP_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    glEnable(GL_TEXTURE_2D);
    unsigned texels = M.g3.texels;
    glBegin(GL_QUADS); glTexCoord2f(0, 0); glVertex2f(0, 0); glTexCoord2f(1, 0); glVertex2f(32, 0);
    glTexCoord2f(1, 1); glVertex2f(32, 8); glTexCoord2f(0, 1); glVertex2f(0, 8); glEnd();
    uint32_t px = 0;
    glReadPixels(5, 2, 1, 1, GL_BGRA, GL_UNSIGNED_BYTE, &px);
    if (glGetError() != GL_NO_ERROR || refused != refused0 || M.error || M.g3.texels == texels ||
        (px & 0xffffff) != texel_at(wide, 32, 5, 2)) {
        fprintf(stderr, "%s: wide mip-mapped map: refused %u, model %s, pixel %08x want %08x, %s\n", name, refused - refused0,
                M.error ? M.error : "-", px, texel_at(wide, 32, 5, 2), M.lastlog);
        exit(1);
    }
    /* (2) A 64x16 map without mip filtering (GL_NEAREST minification): Mesa
     * keeps its miptree at level 0 (16 rows) while MS4 MAX_LOD carries the
     * texture object's whole chain (i915_texstate.c 185-190): the sampler's
     * MIPFILTER_NONE bounds the read to level 0. 64 texels wide: round 7,
     * upstream's default driconf texture_tiling, Mesa allocates it X-tiled
     * (intel_mipmap_tree.c 124-130) and programs MS3_TILED_SURFACE: the
     * verifier bounds its tile rows, the model samples it in tiles. */
    unsigned tiled_texels = M.g3.tiled_texels;
    static uint32_t flat[64 * 16];
    for (unsigned i = 0; i < 64 * 16; i++) flat[i] = 0xff000000u | ((i % 64) * 4u << 16) | (i / 64) * 16u;
    glBindTexture(GL_TEXTURE_2D, t[1]);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 64, 16, 0, GL_BGRA, GL_UNSIGNED_BYTE, flat);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glBegin(GL_QUADS); glTexCoord2f(0, 0); glVertex2f(0, 16); glTexCoord2f(1, 0); glVertex2f(64, 16);
    glTexCoord2f(1, 1); glVertex2f(64, 32); glTexCoord2f(0, 1); glVertex2f(0, 32); glEnd();
    glReadPixels(40, 16 + 9, 1, 1, GL_BGRA, GL_UNSIGNED_BYTE, &px);
    if (glGetError() != GL_NO_ERROR || refused != refused0 || M.error || (px & 0xffffff) != texel_at(flat, 64, 40, 9) ||
        M.g3.tiled_texels == tiled_texels) {
        fprintf(stderr, "%s: map without mip filtering: refused %u, model %s, pixel %08x want %08x, tiled texels %u, %s\n", name,
                refused - refused0, M.error ? M.error : "-", px, texel_at(flat, 64, 40, 9), M.g3.tiled_texels - tiled_texels,
                M.lastlog);
        exit(1);
    }
    glDisable(GL_TEXTURE_2D);
    glDeleteTextures(1, &t[1]);
    /* (3) Rendering into mip level 1 of a 32x32 map through a framebuffer
     * object: Mesa draws with the level's offset in the miptree (draw_y =
     * ALIGN(32, 2) = 32 rows) as the drawing rectangle's minimum and origin
     * and offset + size - 1 as its maximum (i915_vtbl.c 640-669). The
     * miptree (untiled below 64 texels; the whole chain, guessed at the
     * level-0 upload: 32 + 16 + 8 + 4 + 2 + 2 = 64 rows of 128 bytes) fills
     * its 8 KiB object exactly, so the round-2..5 reading (max + origin
     * inside the buffer: rows 32..47 + 32) narrowed the rectangle to
     * nothing. The level is read back through the texture. */
    static uint32_t base16[32 * 32], level1[16 * 16];
    for (unsigned i = 0; i < 32 * 32; i++) base16[i] = 0xff202020u;
    glBindTexture(GL_TEXTURE_2D, t[2]);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 32, 32, 0, GL_BGRA, GL_UNSIGNED_BYTE, base16);
    glTexImage2D(GL_TEXTURE_2D, 1, GL_RGBA, 16, 16, 0, GL_BGRA, GL_UNSIGNED_BYTE, base16);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST_MIPMAP_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 1);
    GLuint fbo;
    glGenFramebuffersEXT(1, &fbo);
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, fbo);
    glFramebufferTexture2DEXT(GL_FRAMEBUFFER_EXT, GL_COLOR_ATTACHMENT0_EXT, GL_TEXTURE_2D, t[2], 1);
    GLenum status = glCheckFramebufferStatusEXT(GL_FRAMEBUFFER_EXT);
    unsigned pixels = M.g3.pixels;
    glViewport(0, 0, 16, 16);
    glMatrixMode(GL_PROJECTION); glLoadIdentity(); glOrtho(0, 16, 0, 16, -1, 1);
    glColor3f(0, 1, 0);
    glBegin(GL_QUADS); glVertex2f(0, 0); glVertex2f(16, 0); glVertex2f(16, 16); glVertex2f(0, 16); glEnd();
    glFinish();
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, 0);
    glGetTexImage(GL_TEXTURE_2D, 1, GL_BGRA, GL_UNSIGNED_BYTE, level1);
    glGetTexImage(GL_TEXTURE_2D, 0, GL_BGRA, GL_UNSIGNED_BYTE, base16);
    glDeleteFramebuffersEXT(1, &fbo);
    glDeleteTextures(1, &t[0]);
    glDeleteTextures(1, &t[2]);
    struct i915_port_stats st;
    CHECK(!intel_i915_stats(&st));
    /* Every texel of level 1 drawn (the model draws a quad's shared
     * diagonal twice: at least 256 pixels), every texel of level 0 kept. */
    unsigned green = 0, kept = 0;
    for (unsigned i = 0; i < 16 * 16; i++) green += (level1[i] & 0xffffff) == 0x00ff00u;
    for (unsigned i = 0; i < 32 * 32; i++) kept += (base16[i] & 0xffffff) == 0x202020u;
    if (status != GL_FRAMEBUFFER_COMPLETE_EXT || glGetError() != GL_NO_ERROR || refused != refused0 || M.error ||
        M.g3.pixels - pixels < 16 * 16 || green != 16 * 16 || kept != 32 * 32) {
        fprintf(stderr, "%s: render into mip level 1: status %04x, refused %u, model %s, %u pixels, %u green texels of 256, "
                "%u level-0 texels kept of 1024, clamped %u, %s\n", name, status, refused - refused0, M.error ? M.error : "-",
                M.g3.pixels - pixels, green, kept, st.clamped_rects, M.lastlog);
        exit(1);
    }
    printf("  %s: wide mip-mapped map (915 layout), a map without mip filtering under a whole-chain MAX_LOD (64 wide: "
           "X-tiled, sampled in tiles), and a rendering into mip level 1 (drawing offset 32 rows, 256 pixels, level 0 "
           "untouched) through the verifier\n", name);
}

/* Round 7 (lead directive): Mesa 7.11.2 with its default driconf
 * texture_tiling (intel_screen.c 54-56): X tiles for textures at least 64
 * texels wide and for framebuffer-object renderbuffers (intel_mipmap_tree.c
 * 124-130, intel_fbo.c 162-172). The kernel's SET_TILING; uploads and reads
 * through the GTT map (intel_regions.c 121-122: drm_intel_gem_bo_map_gtt;
 * round 8: the kernel's GTT mmap path, the CPU's accesses through the
 * fence registers); clears and copies by the BLT through the fence
 * registers (intel_blit.c OUT_RELOC_FENCED); the 3D engine reading and
 * drawing tiled surfaces through their own tiled bits. Every chip; on the
 * E7221 also under the dual-channel swizzles (main). */
static void tiled_scenes(const char *name, bool gen3)
{
    unsigned refused0 = refused, maps0 = gtt_maps, fenced0 = M.fenced_spans, cpu0 = M.cpu_fenced_spans;
    unsigned pixels0 = gen3 ? M.g3.tiled_pixels : M.g3d.tiled_pixels, texels0 = M.g3.tiled_texels;
    struct i915_port_stats st0, st;
    CHECK(!intel_i915_stats(&st0));
    /* (1) A 64x32 texture: uploaded and read back through the GTT view. */
    static uint32_t img[64 * 32], back[64 * 32];
    for (unsigned i = 0; i < 64 * 32; i++) img[i] = 0xff000000u | ((i % 64) * 4u << 16) | ((i / 64) * 8u << 8) | 0x40u;
    GLuint tex;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 64, 32, 0, GL_BGRA, GL_UNSIGNED_BYTE, img);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    memset(back, 0, sizeof(back));
    glGetTexImage(GL_TEXTURE_2D, 0, GL_BGRA, GL_UNSIGNED_BYTE, back);
    unsigned same = 0;
    for (unsigned i = 0; i < 64 * 32; i++) same += back[i] == img[i];
    /* (2) Drawn 1:1 into the window (the gen3 model samples it in tiles;
     * the gen2 model draws flat: its batches only pass the verifier). */
    glViewport(0, 0, 64, 48);
    glMatrixMode(GL_PROJECTION); glLoadIdentity(); glOrtho(0, 64, 0, 48, -1, 1);
    glMatrixMode(GL_MODELVIEW); glLoadIdentity();
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    glEnable(GL_TEXTURE_2D);
    glBegin(GL_QUADS); glTexCoord2f(0, 0); glVertex2f(0, 0); glTexCoord2f(1, 0); glVertex2f(64, 0);
    glTexCoord2f(1, 1); glVertex2f(64, 32); glTexCoord2f(0, 1); glVertex2f(0, 32); glEnd();
    glDisable(GL_TEXTURE_2D);
    /* Whole images are compared: a CPU/GPU disagreement on the bit-6
     * swizzle moves every other 64-byte half of a tile row, so a few probes
     * could miss it. */
    static uint32_t frame[64 * 32];
    glReadPixels(0, 0, 64, 32, GL_BGRA, GL_UNSIGNED_BYTE, frame);
    unsigned drawn_ok = 0;
    for (unsigned i = 0; i < 64 * 32; i++) drawn_ok += (frame[i] & 0xffffff) == (img[i] & 0xffffff);
    uint32_t drawn = frame[21 * 64 + 37];
    /* (3) A 64x32 RGBA8 renderbuffer (X-tiled): cleared red (a fenced BLT),
     * a green quad over its left half (the 3D engine in tiles), read back
     * through the GTT view. */
    GLuint fbo, rb;
    glGenFramebuffersEXT(1, &fbo);
    glGenRenderbuffersEXT(1, &rb);
    glBindRenderbufferEXT(GL_RENDERBUFFER_EXT, rb);
    glRenderbufferStorageEXT(GL_RENDERBUFFER_EXT, GL_RGBA8, 64, 32);
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, fbo);
    glFramebufferRenderbufferEXT(GL_FRAMEBUFFER_EXT, GL_COLOR_ATTACHMENT0_EXT, GL_RENDERBUFFER_EXT, rb);
    GLenum status = glCheckFramebufferStatusEXT(GL_FRAMEBUFFER_EXT);
    glViewport(0, 0, 64, 32);
    glMatrixMode(GL_PROJECTION); glLoadIdentity(); glOrtho(0, 64, 0, 32, -1, 1);
    glClearColor(1, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    glColor3f(0, 1, 0);
    glBegin(GL_QUADS); glVertex2f(0, 0); glVertex2f(32, 0); glVertex2f(32, 32); glVertex2f(0, 32); glEnd();
    glReadPixels(0, 0, 64, 32, GL_BGRA, GL_UNSIGNED_BYTE, frame);
    unsigned rb_ok = 0;
    for (unsigned i = 0; i < 64 * 32; i++) rb_ok += (frame[i] & 0xffffff) == (i % 64 < 32 ? 0x00ff00u : 0xff0000u);
    uint32_t left = frame[8 * 64 + 8], right = frame[20 * 64 + 48];
    /* (4) The renderbuffer copied into the tiled texture (BLT, both through
     * fences) and read back. */
    glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, 64, 32);
    glFinish();
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, 0);
    memset(back, 0, sizeof(back));
    glGetTexImage(GL_TEXTURE_2D, 0, GL_BGRA, GL_UNSIGNED_BYTE, back);
    unsigned copy_ok = 0;
    for (unsigned i = 0; i < 64 * 32; i++) copy_ok += (back[i] & 0xffffff) == (i % 64 < 32 ? 0x00ff00u : 0xff0000u);
    glDeleteFramebuffersEXT(1, &fbo);
    glDeleteRenderbuffersEXT(1, &rb);
    glDeleteTextures(1, &tex);
    glClearColor(0, 0, 1, 1);
    glViewport(0, 0, 64, 48);
    glMatrixMode(GL_PROJECTION); glLoadIdentity(); glOrtho(0, 64, 0, 48, -1, 1);
    CHECK(!intel_i915_stats(&st));
    unsigned tiled_pixels = (gen3 ? M.g3.tiled_pixels : M.g3d.tiled_pixels) - pixels0;
    if (status != GL_FRAMEBUFFER_COMPLETE_EXT || glGetError() != GL_NO_ERROR || refused != refused0 || M.error ||
        same != 64 * 32 || (gen3 && drawn_ok != 64 * 32) || (gen3 && M.g3.tiled_texels == texels0) ||
        rb_ok != 64 * 32 || copy_ok != 64 * 32 ||
        gtt_maps == maps0 || M.cpu_fenced_spans == cpu0 || !tiled_pixels || M.fenced_spans == fenced0) {
        fprintf(stderr, "%s: tiled scenes: FBO status %04x, GL error, refused %u, model %s, texture round trip %u of 2048, drawn "
                "%u of 2048 (%08x want %08x), renderbuffer %u of 2048 (left %08x right %08x), copied %u of 2048 (%08x %08x), "
                "GTT maps %u, CPU spans through a fence %u, tiled pixels %u, tiled texels %u, fenced spans %u, maps %s, %s\n",
                name, status, refused - refused0, M.error ? M.error : "-", same, drawn_ok, drawn, img[21 * 64 + 37], rb_ok, left,
                right, copy_ok, back[8 * 64 + 8], back[20 * 64 + 48], gtt_maps - maps0, M.cpu_fenced_spans - cpu0,
                tiled_pixels, M.g3.tiled_texels - texels0, M.fenced_spans - fenced0, aps.failure ? aps.failure : "-", M.lastlog);
        exit(1);
    }
    printf("  %s: texture_tiling (upstream default): a 64x32 X-tiled texture uploaded and read back through the kernel's "
           "GTT mmap path (%u GTT maps, %u CPU spans through a fence register)%s, an X-tiled renderbuffer cleared by a fenced "
           "BLT and drawn in tiles (%u tiled pixels), read back whole, copied into the tiled texture through two fences (%u "
           "fenced spans) and read back whole\n", name, gtt_maps - maps0, M.cpu_fenced_spans - cpu0,
           gen3 ? ", sampled in tiles by the 3D engine (the whole 64x32 image)" : "", tiled_pixels, M.fenced_spans - fenced0);
    (void)st0;
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    M.window = aligned_alloc(4096, (size_t)(RAM_PAGES + OWNER_PAGES) * 4096u);
    M.scan = aligned_alloc(4096, SCAN_BYTES);
    uint8_t *w = M.window, *scan = M.scan;
    model_platform_init();
    run(0x3577, 0x3575, "830M", 512, 0, false);      /* lead decision 7: the 2D owner admits it */
    run(0x2562, 0x2560, "845G", 256, 0, false);
    run(0x3582, 0x3580, "855GM", 512, 0, false);
    run(0x2572, 0x2570, "865G", 256, 0, false);      /* lead decision 7 */
    run(0x258a, 0x2588, "E7221", 512, 0, false);     /* round 6: the classic driver's i915 context on gen3 */
    CHECK(!M.swizzled_spans);                 /* single channel: no swizzle (model_reset clears the counts per run) */
    /* Round 7: dual-channel interleaved memory (DCC addressing mode 2,
     * intel_mchbar_regs.h 37-42): with the channel XOR disabled the GPU's
     * bit-6 swizzle is bits 9/10 (I915_BIT_6_SWIZZLE_9_10); with it enabled
     * on bit 17 the CPU adds bit 17 (9_10_17, which GET_TILING reports as
     * 9_10: the GTT view needs each page's physical address). */
    run(0x258a, 0x2588, "E7221 dual-channel, swizzle 9/10", 512, 2u | (1u << 10), false);
    CHECK(M.swizzled_spans);
    run(0x258a, 0x2588, "E7221 dual-channel, swizzle 9/10/17", 512, 2u | (1u << 9), false);
    CHECK(M.swizzled_spans);
    /* Round 8 (directive: Linux's own path handles them): the MCHBAR read
     * of DCC fails, the memory still swizzles 9/10/17. Round 7 refused the
     * tiled maps there (GTT_COPY -EOPNOTSUPP); through the fence registers
     * every access is the hardware's, so nothing needs the swizzle. */
    run(0x258a, 0x2588, "E7221 MCHBAR unreadable, swizzle 9/10/17", 512, 2u | (1u << 9), true);
    CHECK(M.swizzled_spans);
    free(w); free(scan);
    printf("PASS mesa i915 -> layer adapter -> intel2d i915 platform -> Linux v6.1.100 i915 module: Mesa 7.11.2 i830 end to end on the gen2 model, "
           "its i915 context on the E7221 (gen3 model; round 7: tiled textures and renderbuffers by upstream's default, also "
           "under the 9/10 and 9/10/17 swizzles; round 8: through the GTT mmap path, also with the MCHBAR unreadable)\n");
    return 0;
}
