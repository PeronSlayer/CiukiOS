/* SPDX-License-Identifier: MIT
 * fx-gap61 (G5): the complete Mesa 7.11.2 R100 and R200 drivers replayed
 * through the original Linux v4.4 radeon verifier into an independent CP
 * decoder (mesa_radeon_mock.h), for a software-TCL R100 (RV100), a TCL
 * R100 (RV200) and an R200. Default sanitizers and leak detection. */
#define USE_MGL_NAMESPACE 1
#define GL_GLEXT_PROTOTYPES
#include <GL/gl.h>
#include <GL/glext.h>
#include "radeon_drm.h"
#include "mesa_radeon_mock.h"

static void triangle(void)
{
    glBegin(GL_TRIANGLES);
    glColor4f(1, .5f, .25f, .5f);
    glMultiTexCoord2fARB(GL_TEXTURE0_ARB, 0, 0); glMultiTexCoord2fARB(GL_TEXTURE1_ARB, 0, 0); glVertex3f(-.5f, -.5f, 0);
    glMultiTexCoord2fARB(GL_TEXTURE0_ARB, 1, 0); glMultiTexCoord2fARB(GL_TEXTURE1_ARB, 1, 0); glVertex3f(.5f, -.5f, 0);
    glMultiTexCoord2fARB(GL_TEXTURE0_ARB, 0, 1); glMultiTexCoord2fARB(GL_TEXTURE1_ARB, 0, 1); glVertex3f(-.5f, .5f, 0);
    glEnd();
}

static void arrays(void)
{
    static const GLfloat v[] = {-.8f, -.8f, 0, .8f, -.8f, 0, .8f, .8f, 0, -.8f, .8f, 0};
    static const GLfloat t[] = {0, 0, 1, 0, 1, 1, 0, 1};
    static const GLushort ix[] = {0, 1, 2, 0, 2, 3};
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_TEXTURE_COORD_ARRAY);
    glVertexPointer(3, GL_FLOAT, 0, v);
    glTexCoordPointer(2, GL_FLOAT, 0, t);
    glLockArraysEXT(0, 4);
    glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, ix);
    glUnlockArraysEXT();
    glDisableClientState(GL_TEXTURE_COORD_ARRAY);
    glDisableClientState(GL_VERTEX_ARRAY);
}

static int reject(struct mock *m, unsigned command, void *w, unsigned bytes)
{
    unsigned before = m->submits;
    struct radeon_mesa_result r;
    int e = radeon_mesa_control(m->drm, command, w, bytes, &r);
    assert(e < 0 && before == m->submits);
    return e;
}

static uint32_t *find_packet(struct cm_radeon_wire *w, unsigned id)
{
    uint32_t *p = (uint32_t *)(w + 1);
    unsigned n = w->payload_bytes / 4;
    for (unsigned i = 0; i < n; i++) {
        drm_radeon_cmd_header_t h = {.i = (int)p[i]};
        if (h.header.cmd_type == RADEON_CMD_PACKET && h.packet.packet_id == id) return p + i;
    }
    return NULL;
}

/* Every policy and original check, on the client's own last command buffer
 * and on hand-made records: nothing staged reaches the transport. */
static void hostile(struct mock *m)
{
    assert(m->saved);
    unsigned n = m->saved_bytes;
    struct cm_radeon_wire *w = malloc(n + 64);
    assert(w);
    unsigned rejected = 0;
    memcpy(w, m->saved, n);
    uint32_t *pp = find_packet(w, RADEON_EMIT_PP_CNTL);
    if (pp) {
        pp[1 + (0x1c40 - 0x1c38) / 4] = FB_BASE; /* colour target = visible scanout */
        reject(m, DRM_RADEON_CMDBUF, w, n); rejected++;
    }
    memcpy(w, m->saved, n);
    uint32_t *misc = find_packet(w, RADEON_EMIT_PP_MISC);
    if (misc) {
        misc[1 + (0x1c24 - 0x1c14) / 4] = FB_BASE + m->config.front; /* depth over the colour buffer */
        reject(m, DRM_RADEON_CMDBUF, w, n); rejected++;
        memcpy(w, m->saved, n);
        misc[1 + (0x1c28 - 0x1c14) / 4] ^= 0x100u; /* wider depth pitch */
        reject(m, DRM_RADEON_CMDBUF, w, n); rejected++;
    }
    memcpy(w, m->saved, n);
    uint32_t *cp = find_packet(w, RADEON_EMIT_RB3D_COLORPITCH);
    if (cp) { cp[1] += 64; reject(m, DRM_RADEON_CMDBUF, w, n); rejected++; }
    assert(rejected >= 3);
    /* Client 2D blits, DMA discards, unknown packets and bad tails. */
    struct { struct cm_radeon_wire w; uint32_t p[16]; } k;
    memset(&k, 0, sizeof(k));
    k.w.version = CM_RADEON_WIRE_VERSION;
    drm_radeon_cmd_header_t h = {.i = 0};
    h.header.cmd_type = RADEON_CMD_PACKET3;
    k.p[0] = (uint32_t)h.i; k.p[1] = 0xC0009B00u | (5u << 16);
    k.w.payload_bytes = 8 * 4;
    reject(m, DRM_RADEON_CMDBUF, &k, sizeof(k.w) + 32);
    h.i = 0; h.dma.cmd_type = RADEON_CMD_DMA_DISCARD; k.p[0] = (uint32_t)h.i; k.w.payload_bytes = 4;
    reject(m, DRM_RADEON_CMDBUF, &k, sizeof(k.w) + 4);
    h.i = 0; h.packet.cmd_type = RADEON_CMD_PACKET; h.packet.packet_id = 200; k.p[0] = (uint32_t)h.i;
    reject(m, DRM_RADEON_CMDBUF, &k, sizeof(k.w) + 4);
    h.i = 0; h.vectors.cmd_type = RADEON_CMD_VECTORS; h.vectors.count = 0; k.p[0] = (uint32_t)h.i;
    reject(m, DRM_RADEON_CMDBUF, &k, sizeof(k.w) + 4);
    memcpy(w, m->saved, n);
    reject(m, DRM_RADEON_CMDBUF, w, n - 1);
    w->payload_bytes -= 4; /* truncated tail: the original parser refuses it */
    if (w->payload_bytes) {
        uint32_t *p = (uint32_t *)(w + 1);
        unsigned last = 0;
        for (unsigned i = 0; i < w->payload_bytes / 4; i++) {
            drm_radeon_cmd_header_t x = {.i = (int)p[i]};
            if (x.header.cmd_type == RADEON_CMD_PACKET3_CLIP) last = i;
        }
        w->payload_bytes = (last + 2) * 4; /* header and only the first packet word */
        reject(m, DRM_RADEON_CMDBUF, w, sizeof(*w) + w->payload_bytes);
    }
    memcpy(w, m->saved, n); w->nbox = 2; reject(m, DRM_RADEON_CMDBUF, w, n);
    memcpy(w, m->saved, n); w->nbox = 1; w->boxes[0].x2 = 641; reject(m, DRM_RADEON_CMDBUF, w, n);
    /* Device parameters, regions, uploads outside the texture extent. */
    memset(&k, 0, sizeof(k)); k.w.version = CM_RADEON_WIRE_VERSION;
    k.w.argument[0] = RADEON_SETPARAM_NEW_MEMMAP; reject(m, DRM_RADEON_SETPARAM, &k, sizeof(k.w));
    k.w.argument[0] = RADEON_SETPARAM_PCIGART_LOCATION; reject(m, DRM_RADEON_SETPARAM, &k, sizeof(k.w));
    k.w.argument[0] = RADEON_MEM_REGION_FB; k.w.argument[2] = 4096; reject(m, DRM_RADEON_ALLOC, &k, sizeof(k.w));
    memset(&k, 0, sizeof(k)); k.w.version = CM_RADEON_WIRE_VERSION;
    reject(m, DRM_RADEON_FLIP, &k, sizeof(k.w));
    reject(m, DRM_RADEON_CP_INIT, &k, sizeof(k.w));
    reject(m, DRM_RADEON_INDIRECT, &k, sizeof(k.w));
    uint32_t tex[9] = {FB_BASE + m->config.front, 16, 6 /* RADEON_TXFORMAT_ARGB8888 */, 64, 1, 0, 0, 64, 1};
    memcpy(k.w.argument, tex, sizeof(tex)); k.w.payload_bytes = 16 * 4;
    reject(m, DRM_RADEON_TEXTURE, &k, sizeof(k.w) + 64); /* into the front buffer */
    k.w.argument[0] = FB_BASE + m->config.texture + m->config.texture_bytes - 512;
    k.w.argument[8] = 1; k.w.argument[6] = 0;
    k.w.argument[1] = 16; /* 1024-byte rows, 1 row fits */
    struct radeon_mesa_result r;
    unsigned before = m->submits;
    assert(!radeon_mesa_control(m->drm, DRM_RADEON_TEXTURE, &k, sizeof(k.w) + 64, &r) || m->submits == before);
    k.w.argument[6] = 1; reject(m, DRM_RADEON_TEXTURE, &k, sizeof(k.w) + 64); /* second row past the end */
    k.w.argument[0] = 0; k.w.argument[6] = 0;
    reject(m, DRM_RADEON_TEXTURE, &k, sizeof(k.w) + 64);
    memset(&k, 0, sizeof(k)); k.w.version = CM_RADEON_WIRE_VERSION;
    k.w.argument[0] = RADEON_MESA_HEAP_BYTES - 4; k.w.payload_bytes = 8;
    reject(m, CM_RADEON_GART_WRITE, &k, sizeof(k.w) + 8);
    free(w);
    puts("radeon verifier: private colour/depth targets and pitches, client 2D/DMA/unknown packets, bad tails, clips, device parameters, regions and texture footprints refused with no submitted prefix PASS");
}

/* fx-q3cpu round 5: a command buffer of a whole number of pages (here
 * 4096 and 8192 bytes of RADEON_CMD_WAIT) takes a zero-byte last page in
 * drm_buffer_alloc (nr_pages = size / PAGE_SIZE + 1); kmalloc(0) is
 * ZERO_SIZE_PTR as in mm/slab.c, the port's NULL refused the buffer with
 * -ENOMEM. The same buffers through CONTROL_REF are staged once at the
 * pages drm_buffer takes and accepted with identical output. */
static int ref_read(void *ctx, void *dst, uint32_t address, uint32_t bytes)
{
    memcpy(dst, (const unsigned char *)ctx + address, bytes);
    return 0;
}
static void page_multiple(struct mock *m)
{
    static struct { struct cm_radeon_wire w; uint32_t p[2048]; } k;
    for (unsigned pages = 1; pages <= 2; pages++) {
        memset(&k, 0, sizeof(k));
        k.w.version = CM_RADEON_WIRE_VERSION;
        drm_radeon_cmd_header_t h = {.i = 0};
        h.wait.cmd_type = RADEON_CMD_WAIT;
        h.wait.flags = RADEON_WAIT_3D;
        for (unsigned i = 0; i < pages * 1024u; i++) k.p[i] = (uint32_t)h.i;
        k.w.payload_bytes = pages * 4096u;
        struct radeon_mesa_result r;
        unsigned before = m->submits;
        int e = radeon_mesa_control(m->drm, DRM_RADEON_CMDBUF, &k, sizeof(k.w) + k.w.payload_bytes, &r);
        assert(!e && m->submits == before + 1);
        /* CONTROL_REF: address 4 of a "user" space whose base is k.p - 1. */
        struct radeon_mesa_user user = {(unsigned char *)k.p - 4, ref_read};
        struct radeon_mesa_stats s0, s1;
        radeon_mesa_get_stats(m->drm, &s0);
        e = radeon_mesa_control_ref(m->drm, DRM_RADEON_CMDBUF, &k.w, sizeof(k.w), 4, k.w.payload_bytes, &user, &r);
        radeon_mesa_get_stats(m->drm, &s1);
        assert(!e && m->submits == before + 2);
        /* one copy: drm_buffer_copy_from_user found every byte in place */
        assert(s1.staged_bytes - s0.staged_bytes == k.w.payload_bytes);
        e = radeon_mesa_control_ref(m->drm, DRM_RADEON_CMDBUF, &k.w, sizeof(k.w), 4, k.w.payload_bytes - 4, &user, &r);
        assert(e == -22 && m->submits == before + 2); /* data range shorter than payload_bytes */
    }
    puts("radeon port: command buffers of one and two whole pages accepted (kmalloc(0) = ZERO_SIZE_PTR), inline and through CONTROL_REF PASS");
}

/* fx-q3cpu round 6 (lead decision 2026-11-22 01:58 item 4): the private
 * GART write through CONTROL_REF reads the caller's range once, straight
 * into the heap (host.gart_write_user): no kernel staging copy. An
 * unreadable range is -EFAULT (counted as rejected); a range outside the
 * heap is refused by the verifier before any read. */
static unsigned ref_reads;
static int counted_read(void *ctx, void *dst, uint32_t address, uint32_t bytes)
{
    ref_reads++;
    if (address == 0xdead0000u) return -14;
    return ref_read(ctx, dst, address, bytes);
}
static void gart_ref(struct mock *m)
{
    static unsigned char bytes[4 + 3000];
    for (unsigned i = 0; i < sizeof(bytes); i++) bytes[i] = (unsigned char)(i * 13 + 1);
    struct cm_radeon_wire w = {.version = CM_RADEON_WIRE_VERSION, .payload_bytes = 3000};
    w.argument[0] = 65536;
    struct radeon_mesa_user user = {bytes, counted_read};
    struct radeon_mesa_result r;
    struct radeon_mesa_stats s0, s1;
    unsigned writes = m->gart_writes, user_writes = m->gart_user_writes, reads = ref_reads;
    radeon_mesa_get_stats(m->drm, &s0);
    assert(!radeon_mesa_control_ref(m->drm, CM_RADEON_GART_WRITE, &w, sizeof(w), 4, 3000, &user, &r));
    radeon_mesa_get_stats(m->drm, &s1);
    assert(ref_reads == reads + 1 && m->gart_user_writes == user_writes + 1 && m->gart_writes == writes + 1);
    assert(!memcmp(m->gart + 65536, bytes + 4, 3000) && s1.gart_bytes - s0.gart_bytes == 3000);
    assert(radeon_mesa_control_ref(m->drm, CM_RADEON_GART_WRITE, &w, sizeof(w), 0xdead0000u, 3000, &user, &r) == -14);
    radeon_mesa_get_stats(m->drm, &s0);
    assert(s0.rejected == s1.rejected + 1 && m->gart_user_writes == user_writes + 1);
    w.argument[0] = RADEON_MESA_HEAP_BYTES - 1000;   /* past the heap: refused before any read */
    reads = ref_reads;
    assert(radeon_mesa_control_ref(m->drm, CM_RADEON_GART_WRITE, &w, sizeof(w), 4, 3000, &user, &r) == -22 && ref_reads == reads);
    puts("radeon port: GART write through CONTROL_REF copied once from the caller into the heap, unreadable range -EFAULT, out-of-heap range refused before any read PASS");
}

/* fx-legacydrm: CIUKI_DRM_WAIT_VBLANK as the kernel's shared DRI1 core
 * answers it (drm_wait_vblank_ioctl): a counter that advances one vblank per
 * call; relative requests become absolute, a target ahead of the count is
 * reached after sleeping (counted). */
static uint32_t vbl_count;
static unsigned vbl_queries, vbl_sleeps;
static int wait_vblank(void *opaque, struct ciuki_drm_wait_vblank *w)
{
    (void)opaque;
    vbl_queries++;
    vbl_count++;
    uint32_t want = w->type & 1u ? vbl_count + w->sequence : w->sequence;
    if ((uint32_t)(want - vbl_count) - 1u < (1u << 23)) { vbl_sleeps++; vbl_count = want; }
    w->type &= ~1u;
    w->sequence = vbl_count;
    w->tval_sec = vbl_count / 60u; w->tval_usec = vbl_count % 60u * 16666u;
    return 0;
}

static void run(const char *name, uint32_t pci, uint32_t family, int r200, unsigned bits, uint32_t irq)
{
    struct mock m = {.config = layout(pci, family, r200, bits), .r200 = (uint32_t)r200};
    /* fx-legacydrm: GETPARAM RADEON_PARAM_IRQ_NR answers the installed line:
     * Mesa enables do_irqs (IRQ_EMIT/IRQ_WAIT throttling, the verifier's
     * synchronous ages) and the vblank path (vblank_mode default interval 0:
     * immediate queries only, no sleep per swap). */
    m.config.irq = irq;
    vbl_queries = vbl_sleeps = 0;
    m.vram = calloc(1, 0x1000000);
    m.gart = calloc(1, RADEON_MESA_HEAP_BYTES);
    assert(m.vram && m.gart);
    struct radeon_mesa_host h = host_of(&m);
    m.drm = radeon_mesa_create(&h, &m.config);
    assert(m.drm);
    unsigned char *fb = calloc(1, 0x1000000);
    assert(fb);
    struct cm_display d = {.driver = CM_RADEON_DRIVER_ID, .chipset = pci, .width = 640, .height = 480,
        .color_bits = bits, .depth_bits = m.config.depth_bits, .double_buffer = 1, .alpha_bits = bits == 32 ? 8 : 0,
        .stencil_bits = bits == 32 ? 8 : 0, .front = m.config.front, .back = m.config.back, .depth = m.config.depth,
        .color_pitch = m.config.color_pitch, .depth_pitch = m.config.depth_pitch, .texture = m.config.texture,
        .texture_bytes = m.config.texture_bytes, .framebuffer = fb, .framebuffer_bytes = 0x1000000,
        .opaque = &m, .ioctl = control, .wait_vblank = irq ? wait_vblank : NULL};
    struct cm_context *c = cm_create(&d, NULL);
    assert(c);
    glViewport(0, 0, 640, 480);
    glMatrixMode(GL_PROJECTION); glLoadIdentity(); glMatrixMode(GL_MODELVIEW); glLoadIdentity();
    GLuint textures[2];
    glGenTextures(2, textures);
    unsigned char *pixels = malloc(256 * 256 * 4);
    assert(pixels);
    for (unsigned i = 0; i < 256 * 256 * 4; i++) pixels[i] = (unsigned char)(i * 7);
    for (unsigned i = 0; i < 2; i++) {
        glActiveTextureARB(GL_TEXTURE0_ARB + i);
        glBindTexture(GL_TEXTURE_2D, textures[i]);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, i ? GL_CLAMP : GL_REPEAT);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, i ? 8 : 256, i ? 8 : 256, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
        glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
        glEnable(GL_TEXTURE_2D);
    }
    glActiveTextureARB(GL_TEXTURE0_ARB);
    glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LEQUAL); glEnable(GL_BLEND);
    for (unsigned i = 0; i < 4; i++) {
        glBlendFunc(i & 1 ? GL_ONE : GL_SRC_ALPHA, i & 1 ? GL_ONE : GL_ONE_MINUS_SRC_ALPHA);
        glClearColor(.1f, .2f, .3f, 1);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        triangle();
        arrays();
        assert(!cm_finish(c));
        assert(!cm_swap(c));
        assert(glGetError() == GL_NO_ERROR);
    }
    struct cm_cost cost;
    cm_get_cost(c, &cost);
    if (!(m.draws >= 8 && m.blits && m.swaps == 4 && m.gart_writes && !cost.software_spans && !cost.error))
        fprintf(stderr, "draws=%u blits=%u swaps=%u gart=%u spans=%llu error=%d submits=%u clears=%u\n", m.draws, m.blits,
                m.swaps, m.gart_writes, (unsigned long long)cost.software_spans, cost.error, m.submits, m.clears);
    for (unsigned i = 0; i < 0x300; i++) if (m.commands[i]) fprintf(stderr, "  command %#x x%u\n", i, m.commands[i]);
    assert(m.draws >= 8 && m.blits && m.swaps == 4 && m.gart_writes && !cost.software_spans && !cost.error);
    if (irq) {
        fprintf(stderr, "  IRQ_NR %u: %u vblank queries, %u sleeps, IRQ_EMIT x%u, IRQ_WAIT x%u\n", irq, vbl_queries,
                vbl_sleeps, m.commands[DRM_RADEON_IRQ_EMIT], m.commands[DRM_RADEON_IRQ_WAIT]);
        assert(!vbl_sleeps);   /* interval 0: a swap never sleeps for a vblank */
    } else assert(!vbl_queries);
    uint64_t uploaded = m.uploaded;
    triangle();
    assert(!cm_finish(c) && m.uploaded == uploaded); /* resident textures are not uploaded again */
    printf("Mesa %s (%u-bit): %u draws (%u vertex-buffer, %u indexed), %u texture blits, %llu DMA-buffer bytes, "
           "%u GART writes (%llu bytes), %u swaps, fallback mask %#x PASS\n", name, bits, m.draws, m.vertex_draws,
           m.index_draws, m.blits, (unsigned long long)m.uploaded, m.gart_writes, (unsigned long long)m.gart_bytes,
           m.swaps, cost.fallback_mask);
    hostile(&m);
    page_multiple(&m);
    gart_ref(&m);
    /* glReadPixels: Mesa's span path reads the private colour buffer. */
    memset(m.vram + m.config.back, 0x5a, m.config.color_pitch * 480u);
    unsigned char out[4 * 4];
    glReadBuffer(GL_BACK);
    glReadPixels(0, 0, 2, 2, GL_RGBA, GL_UNSIGNED_BYTE, out);
    cm_get_cost(c, &cost);
    assert(cost.software_spans && !cost.error);
    /* PRESENT: the original swap from the private front buffer. */
    {
        unsigned presents = m.presents;
        assert(!radeon_mesa_present(m.drm, 0, (640u * bits / 8u + 63u) & ~63u) && m.presents == presents + 1);
        assert(radeon_mesa_present(m.drm, 0, 1000) == -22);
    }
    glDeleteTextures(2, textures);
    cm_destroy(c);
    radeon_mesa_destroy(m.drm);
    assert(!m.allocations);
    free(m.saved); free(pixels); free(fb); free(m.vram); free(m.gart);
}

int main(void)
{
    setbuf(stdout, NULL);
    run("R100 RV100 (software TCL)", 0x5159, FAMILY_RV100, 0, 32, 0);
    run("R100 RV200 (hardware TCL)", 0x5157, FAMILY_RV200, 0, 32, 0);
    run("R100 RV200 (hardware TCL)", 0x5157, FAMILY_RV200, 0, 16, 0);
    run("R200", 0x514C, FAMILY_R200, 1, 32, 0);
    run("RV280", 0x5960, FAMILY_RV280, 1, 16, 0);
    /* fx-legacydrm: the module's interrupt installed (IRQ_NR 11). */
    run("R100 RV200 (hardware TCL, IRQ 11)", 0x5157, FAMILY_RV200, 0, 32, 11);
    run("R200 (IRQ 11)", 0x514C, FAMILY_R200, 1, 32, 11);
    cm_platform_shutdown();
    return 0;
}
