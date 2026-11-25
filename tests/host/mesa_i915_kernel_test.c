/* SPDX-License-Identifier: GPL-2.0-only
 * fx-i915 round 2 end to end: the complete Mesa 7.11.2 classic i915 driver
 * (its i830 context, as on every gen2 chip) and libdrm 2.4.33 libdrm_intel,
 * through the CiukiOS DRI2/libdrm personality (sdk/mesa/drivers/i915) and
 * the copied ioctl records, into the kernel's DRM driver of the intel2d
 * owner (src/kernel/drivers/video/intel2d/i915_drm.c: OPEN = engine
 * hand-over + port create + DRM file, CONTROL_REF = one Linux ioctl,
 * INTEL_I915_SWAP = present, CLOSE = port destroy + take-back) and the Linux
 * v6.1.100 i915 module port (src/kernel/drivers/video/intel2d/i915) running
 * on the gen2 model of i915_gpu_model.h. Every gen2 chip hands the real 2D
 * owner (intel2d/engine.c) over and takes it back (830M and 865G since the
 * lead's round-3 decision 7 admitted them to the 2D owner; they had a direct
 * lease before). Per chip: the upstream screen and context
 * set-up, a clear and a flat-shaded triangle rendered by the model's command
 * streamer from Mesa's own batches, read back through glReadPixels (the
 * shadow map path) and through the kernel's present into the scanout, a
 * mip-mapped 2D texture and a cube map drawn through the verifier's texture
 * checks, no GL error, no software fallback, a clean context, port teardown
 * and hand-back. */
#include "i915_gpu_model.h"
#define USE_MGL_NAMESPACE 1
#include <GL/gl.h>
#include "ciuki_mesa.h"
#include "sdk/mesa/drivers/i915/wire.h"
#include "i915_drm.h"   /* libdrm 2.4.33 */
#include "src/kernel/drivers/video/drm/drm.h"
#include "src/kernel/drivers/video/render3d.h"
#include "src/kernel/drivers/video/intel2d/i915_drm.h"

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

/* ---- the owner: intel2d's hand-over (every gen2 chip since round 3) or a direct lease */
static struct {
    uint16_t device, bridge;
    bool with_2d;
    struct intel_engine engine;
    struct intel_handover handed;
    uint32_t scan_pitch;
    unsigned begins, ends, quarantines;
} own;
static int owner_begin(void *ctx, struct i915_port_config *cfg, struct intel_i915_scanout *scan)
{
    (void)ctx;
    *cfg = config(own.device, own.bridge, false);
    if (own.with_2d) {
        int e = intel_engine_handover(&own.engine, &own.handed);
        if (e) return e;
        cfg->gtt_first = own.handed.window_first; cfg->gtt_count = own.handed.window_pages;
        cfg->hws_pga = own.handed.hws; cfg->hwstam = own.handed.hwstam;
        M.win_first = own.handed.window_first; M.win_pages = own.handed.window_pages;
    }
    *scan = (struct intel_i915_scanout){M.scan, own.scan_pitch, 64, 48, 4};
    own.begins++;
    return 0;
}
static int owner_end(void *ctx, int lost)
{
    (void)ctx;
    own.ends++;
    if (lost) return -EIO;
    return own.with_2d ? intel_engine_takeback(&own.engine, o_now(0) + INTEL_WAIT_US) : 0;
}
static void q_quarantine(void *device) { (void)device; own.quarantines++; }
static const struct render3d_backend backend = {.drm = &intel_i915_drm_driver, .quarantine = q_quarantine};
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
    if (command == CM_I915_SWAP) swaps++;
    if (command == DRM_IOCTL_GEM_FLINK || command == DRM_IOCTL_GEM_OPEN) global_names++;
    struct ciuki_w32_render3d_args a = {.kind = CIUKI_DRM_CONTROL_REF, .resource = command, .bytes = sizeof(struct ciuki_drm_ioctl_ref)};
    struct drm_control_ref ref = {.user = &TOKENS, .ioctl = {0, r->bytes, 0, 0}, .argument = copy, .argument_bytes = r->bytes,
                                  .record_bytes = sizeof(struct ciuki_drm_ioctl_ref)};
    int e = intel_i915_drm_driver.control_ref(opaque, &a, &ref);
    uint32_t out = intel_i915_drm_driver.control_out(command, copy, r->bytes);
    if (out) {
        /* The caller's own pointers, not the tokens, go back. */
        if (command == DRM_IOCTL_I915_GETPARAM) ((struct drm_i915_getparam *)copy)->value = ((struct drm_i915_getparam *)r->argument)->value;
        memcpy(r->argument, copy, out);
    }
    for (unsigned i = 0; i < count; i++) objects[i].offset = staged[i].offset;
    if (e) { refused++; if (getenv("I915_PORT_VERBOSE")) fprintf(stderr, "ioctl %08x: %d\n", command, e); }
    return e;
}

static void run(uint16_t device, uint16_t bridge, const char *name, bool with_2d, uint32_t scan_pitch)
{
    model_reset(device, bridge, false);
    memset(&own, 0, sizeof(own));
    own.device = device; own.bridge = bridge; own.with_2d = with_2d; own.scan_pitch = scan_pitch;
    if (with_2d) {
        /* The 2D owner runs first, as at boot: reservation, ring start and
         * self-check (no window at boot since round 3: decision 2). */
        M.regs[R_HWS_PGA / 4] = OWNER_HWS;
        struct fb_device fd = {.width = 64, .height = 48, .pitch = scan_pitch, .size = scan_pitch * 48u, .phys = GMADR_BUS,
            .mapped = M.scan, .bpp = 32, .present = true, .handle = 1, .generation = 42, .red_size = 8, .red_pos = 16,
            .green_size = 8, .green_pos = 8, .blue_size = 8};
        owner_io = (struct intel_io){0, o_read, o_write, o_pte, o_set_pte, o_publish, o_status, o_now, o_relax, o_valid};
        CHECK(!intel_reserve(&own.engine, &fd, &owner_io, (uint32_t *)(M.window + WINDOW_PAGES * 4096u),
                             WINDOW_BUS + WINDOW_PAGES * 4096u, ENTRIES, device));
        CHECK(!intel_engine_start(&own.engine));
        CHECK(!intel_engine_selfcheck(&own.engine, o_now(0) + INTEL_WAIT_US));
    }
    struct intel_i915_owner owner = {.io = &IO, .generation = 7, .pci_device = device, .ready = 1, .begin = owner_begin,
                                     .end = owner_end};
    struct render3d_service *svc = calloc(1, sizeof(*svc));
    CHECK(svc);
    svc->host = (struct render3d_host){.alloc = h_alloc, .free = h_free};
    svc->backend = &backend; svc->device = &owner; svc->generation = 7; svc->admission = true;
    svc->heap_first = WINDOW_FIRST * 4096u; svc->heap_end = (WINDOW_FIRST + WINDOW_PAGES) * 4096u;
    struct ciuki_w32_render3d_args oa = {.kind = CIUKI_DRM_QUERY, .format = 32, .levels = 24, .width = 64, .height = 48};
    struct ciuki_drm_info info;
    void *client = NULL;
    CHECK(!intel_i915_drm_driver.open(svc, &oa, &info, &client) && !client && !own.begins);   /* QUERY: no hardware */
    oa.kind = CIUKI_DRM_OPEN;
    int e = intel_i915_drm_driver.open(svc, &oa, &info, &client);
    if (e) { fprintf(stderr, "%s: OPEN %d %s\n", name, e, M.lastlog); exit(1); }
    CHECK(client && info.driver == CM_I915_DRIVER_ID && info.chipset == device && own.begins == 1);
    if (with_2d) CHECK(own.engine.handed);             /* the 2D path is stopped while the port runs */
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
    CHECK(!intel_i915_drm_stats(client, &st));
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
    e = intel_i915_drm_driver.close(client);
    if (e) { fprintf(stderr, "%s: CLOSE %d %s\n", name, e, M.lastlog); exit(1); }
    CHECK(own.ends == 1 && !own.quarantines && !svc->quarantined);
    if (with_2d) {
        /* Taken back: the 2D ring runs again and draws. */
        CHECK(own.engine.active && !own.engine.handed && !own.engine.quarantined);
        struct fb_rect rect = {0, 0, 8, 4};
        CHECK(!own.engine.ops.fill_rect(&own.engine, &rect, 0x0000ff00u));
        uint32_t px; memcpy(&px, M.scan, 4); CHECK(px == 0x0000ff00u);
        CHECK(!intel_engine_stop(&own.engine));
        for (unsigned i = 0; i < own.handed.window_pages; i++) CHECK(!(M.gtt[own.handed.window_first + i] & 1u));
        for (unsigned i = 0; i < OWNER_PAGES; i++) CHECK(M.gtt[own.engine.first + i] == 0);
        CHECK(!M.runs_live);
        CHECK(M.regs[R_HWS_PGA / 4] == OWNER_HWS && !(M.regs[R_CTL / 4] & 1u) && !M.error);
        if (M.warns) { fprintf(stderr, "upstream WARN during the run: %s\n", M.lastlog); exit(1); }
    } else check_handback();
    free(svc);
    printf("PASS mesa i915 %04x (%s): %s; %s; %u verified batches (run from the shadow), %u ioctls through DRM driver %u "
           "(%u user reads, %u writes; DRI2 names process-local), 3D: %u primitives, %u triangles, %u pixels, %u state packets; blits %u (%u mirrored: Mesa's flipped glCopyTexSubImage2D); glReadPixels "
           "and the kernel present agree (scanout pitch %u); hand-back\n", device, name, renderer,
           with_2d ? "intel2d hand-over and take-back" : "direct lease", st.verified_batches,
           ioctls, info.driver, user_reads, user_writes, M.g3d.prims, M.g3d.tris, M.g3d.pixels, M.g3d.states, M.nblits, M.mirrored, scan_pitch);
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    M.window = aligned_alloc(4096, (WINDOW_PAGES + OWNER_PAGES) * 4096u);
    M.scan = aligned_alloc(4096, SCAN_BYTES);
    uint8_t *w = M.window, *scan = M.scan;
    run(0x3577, 0x3575, "830M", true, 512);      /* lead decision 7: the 2D owner admits it */
    run(0x2562, 0x2560, "845G", true, 256);
    run(0x3582, 0x3580, "855GM", true, 512);
    run(0x2572, 0x2570, "865G", true, 256);      /* lead decision 7 */
    free(w); free(scan);
    printf("PASS mesa i915 -> Linux v6.1.100 i915 port: Mesa 7.11.2 i830 end to end on the gen2 model\n");
    return 0;
}
