/* SPDX-License-Identifier: MIT
 * Real Mesa 7.11.2 mach64 driver -> copied wire -> the unmodified drm.git
 * mach64 module (pseudo-DMA) -> independent register/VRAM decoder.
 * fx-legacydrm round 6 (docs/design/mesa-drm-port.md L.12.4): the same
 * session again in the DDX's default bus-master mode (DMAMode "async")
 * against the mock's descriptor engine running late, the module's DMA test
 * and its fallback, and the port's whole-run vertex check. */
#define USE_MGL_NAMESPACE 1
#define GL_GLEXT_PROTOTYPES
#include <GL/gl.h>
#include <GL/glext.h>
#include "ciuki_mesa.h"
#include "mesa_mach64_mock.h"
#include "sdk/mesa/drivers/mach64/wire.h"
#include "src/kernel/drivers/video/mach64/mesa_drm.h"
static struct mock gpu;
static int control(void *ctx, unsigned command, void *data, size_t bytes)
{
    struct mock *m = ctx;
    struct cm_mach64_wire *w = data;
    if (command == DRM_MACH64_VERTEX && w->payload_bytes) {
        free(m->saved); m->saved = malloc(bytes); assert(m->saved);
        memcpy(m->saved, data, bytes); m->saved_bytes = (unsigned)bytes;
    }
    uint32_t result = 0;
    int e = mach64_mesa_control(m->drm, command, data, (uint32_t)bytes, &result);
    if (!e) w->argument[7] = result;
    return e;
}
static void triangle(void)
{
    glBegin(GL_TRIANGLES); glColor4f(1, .5f, .25f, .5f);
    glMultiTexCoord2fARB(GL_TEXTURE0_ARB, 0, 0); glMultiTexCoord2fARB(GL_TEXTURE1_ARB, 0, 0); glVertex3f(-.5f, -.5f, 0);
    glMultiTexCoord2fARB(GL_TEXTURE0_ARB, 1, 0); glMultiTexCoord2fARB(GL_TEXTURE1_ARB, 1, 0); glVertex3f(.5f, -.5f, 0);
    glMultiTexCoord2fARB(GL_TEXTURE0_ARB, 0, 1); glMultiTexCoord2fARB(GL_TEXTURE1_ARB, 0, 1); glVertex3f(-.5f, .5f, 0);
    glEnd();
}
#define reject(m, command, w, bytes, expected) reject_at(__LINE__, m, command, w, bytes, expected)
static void reject_at(int line, struct mock *m, unsigned command, void *w, unsigned bytes, int expected)
{
    unsigned writes = m->writes, restores = m->restores; uint32_t r = 0;
    int e = mach64_mesa_control(m->drm, command, w, bytes, &r);
    if (expected ? e != expected : e >= 0) fprintf(stderr, "line %d: error %d, expected %d\n", line, e, expected);
    if (expected) assert(e == expected); else assert(e < 0);
    assert(m->writes == writes && m->restores == restores); /* no prefix reached the engine */
}
static void hostile(struct mock *m)
{
    assert(m->saved);
    unsigned n = m->saved_bytes;
    struct cm_mach64_wire *w = malloc(n + 8); assert(w);
    const struct mach64_mesa_config *c = &m->config;
#define AGAIN memcpy(w, m->saved, n)
    AGAIN; w->state.context_state.dst_off_pitch = 0; reject(m, DRM_MACH64_VERTEX, w, n, -22);           /* visible scanout */
    AGAIN; w->state.context_state.dst_off_pitch = mock_offset_pitch(c->depth, c->pitch); reject(m, DRM_MACH64_VERTEX, w, n, -22);
    AGAIN; w->state.context_state.z_off_pitch ^= 1u << 22; reject(m, DRM_MACH64_VERTEX, w, n, -22);     /* depth pitch */
    AGAIN; w->state.context_state.dp_pix_width ^= 2u; reject(m, DRM_MACH64_VERTEX, w, n, -22);          /* format */
    AGAIN; w->state.context_state.scale_3d_cntl = (w->state.context_state.scale_3d_cntl & ~0xc0u) | 0x40u;
    reject(m, DRM_MACH64_VERTEX, w, n, -22);                                                            /* scaler */
    AGAIN; w->state.context_state.scale_3d_cntl = (w->state.context_state.scale_3d_cntl & ~0xc0u) | 0x80u;
    w->state.context_state.tex_offset = c->texture + c->texture_bytes - 8; reject(m, DRM_MACH64_VERTEX, w, n, -22);
    AGAIN; w->state.context_state.scale_3d_cntl = (w->state.context_state.scale_3d_cntl & ~0xc0u) | 0x80u;
    w->state.context_state.tex_cntl |= 1u << 20; reject(m, DRM_MACH64_VERTEX, w, n, -22);               /* AGP source */
    AGAIN; w->state.boxes[0].x2 = (unsigned short)(c->width + 1); w->state.nbox = 1; reject(m, DRM_MACH64_VERTEX, w, n, -22);
    AGAIN; w->state.nbox = 9; reject(m, DRM_MACH64_VERTEX, w, n, -22);
    AGAIN; w->state.dirty = 0x2000; reject(m, DRM_MACH64_VERTEX, w, n, -22);
    AGAIN; w->argument[0] = 10; reject(m, DRM_MACH64_VERTEX, w, n, -22);                                /* prim */
    AGAIN; w->argument[1] += 4; reject(m, DRM_MACH64_VERTEX, w, n, -22);                                /* used vs payload */
    AGAIN; w->argument[5] = 1; reject(m, DRM_MACH64_VERTEX, w, n, -22);                                 /* unused argument */
    AGAIN; w->version = 2; reject(m, DRM_MACH64_VERTEX, w, n, -22);
    AGAIN; reject(m, DRM_MACH64_VERTEX, w, n - 4, -22); reject(m, DRM_MACH64_VERTEX, w, n + 4, -22);   /* bad tails */
    AGAIN; reject(m, 0 /* DRM_MACH64_INIT */, w, n, -95);
    /* The module's own verification: a register outside the setup engine
     * (SETUP_CNTL, DMA index 0x1c1) anywhere in the stream emits nothing. */
    AGAIN; uint32_t *v = (uint32_t *)(w + 1); unsigned words = w->payload_bytes / 4;
    assert(words >= 2 && (v[0] & 0xffffu) >= 0x0190u);  /* the first word is a register header */
    v[0] = (v[0] & 0xffff0000u) | 0x01c1u; reject(m, DRM_MACH64_VERTEX, w, n, -13);
    AGAIN; v[0] = (v[0] & 0xffff0000u) | 0x0028u; /* DMA index of BUS_CNTL */ reject(m, DRM_MACH64_VERTEX, w, n, -13);
    AGAIN; v[0] = (0xffffu << 16) | (v[0] & 0xffffu); reject(m, DRM_MACH64_VERTEX, w, n, -22);           /* count overrun */
    /* fx-legacydrm round 6 (L.12.4-S1): a run whose first register is in
     * the setup engine (0x1c0, ONE_OVER_AREA_UC) but whose second is
     * SETUP_CNTL (0x1c1): upstream checks only the first; the port checks
     * every register before the module runs (the chip would execute it). */
    AGAIN; v[0] = (1u << 16) | 0x01c0u; reject(m, DRM_MACH64_VERTEX, w, n, -13);
    AGAIN; v[0] = ((words - 2u < 0x3fu ? words - 2u : 0x3fu) << 16) | 0x01c0u;                         /* 0x1c0 onwards */
    reject(m, DRM_MACH64_VERTEX, w, n, -13);
    free(w);
    /* Blits must land inside the texture extent. */
    unsigned bytes = sizeof(struct cm_mach64_wire) + 64 * 4;
    struct cm_mach64_wire *b = calloc(1, bytes); assert(b);
    b->version = CM_MACH64_WIRE_VERSION; b->payload_bytes = 64 * 4;
    b->argument[0] = 8; b->argument[1] = c->texture; b->argument[2] = 6; b->argument[5] = 64; b->argument[6] = 1;
    uint32_t r = 0; unsigned blits = m->blits;
    assert(!mach64_mesa_control(m->drm, DRM_MACH64_BLIT, b, bytes, &r));
    assert(!mach64_mesa_release(m->drm) && m->blits == blits + 1);   /* a bus-master run: ended first */
    b->argument[1] = c->texture - 64; reject(m, DRM_MACH64_BLIT, b, bytes, -22);
    b->argument[1] = c->texture + c->texture_bytes - 128; reject(m, DRM_MACH64_BLIT, b, bytes, -22);
    b->argument[1] = c->front; reject(m, DRM_MACH64_BLIT, b, bytes, -22);
    b->argument[1] = c->texture + 4; reject(m, DRM_MACH64_BLIT, b, bytes, -22);                       /* 8-byte offset */
    b->argument[1] = c->texture; b->argument[2] = 1; reject(m, DRM_MACH64_BLIT, b, bytes, -22);        /* format */
    b->argument[2] = 6; b->argument[3] = 8; reject(m, DRM_MACH64_BLIT, b, bytes, -22);                 /* x+w > pitch */
    free(b);
    puts("mach64 verifier: private targets, texture/blit footprints, scaler/AGP refusal, clips, lengths, module register check, bad tails PASS");
}
static void transfers(void)
{
    for (unsigned format = 0; format < 2; format++) {
        struct mock m = {0};
        m.vram = calloc(1, MOCK_VRAM); assert(m.vram);
        assert(!mach64_mesa_layout(0x4c4d, 0x96000, 0x7fe000, 640, 480, format ? 16 : 32, &m.config));
        struct mach64_mesa_host h = mock_host(&m);
        m.drm = mach64_mesa_create(&h, &m.config); assert(m.drm);
        unsigned bpp = format ? 2 : 4, row = 640 * bpp;
        uint32_t source[9] = {0x81abcdef, 0x23456789, 0x12ffffff, 0x44000000, 0x55aaaaaa, 0x66bbbbbb, 0x77cccccc, 0x88dddddd, 0x99eeeeee};
        unsigned char output[sizeof(source)];
        for (unsigned plane = 2; plane <= 4; plane++) {
            assert(!mach64_mesa_transfer(m.drm, plane, row - 4, source, sizeof(source), 1));
            memset(output, 0, sizeof(output));
            assert(!mach64_mesa_transfer(m.drm, plane, row - 4, output, sizeof(output), 0));
            assert(!memcmp(source, output, sizeof(output)));
        }
        /* Row crossing lands at the pitch of the next row. */
        uint32_t base = m.config.depth, stride = m.config.pitch * 2;
        assert(!mach64_mesa_transfer(m.drm, 4, 640 * 2 - 4, source, 8, 1));
        assert(!memcmp(m.vram + base + stride, (unsigned char *)source + 4, 4) &&
               !memcmp(m.vram + base + 640 * 2 - 4, source, 4));
        assert(mach64_mesa_transfer(m.drm, 4, 640 * 480 * 2 - 2, output, 4, 1) == -22);
        assert(mach64_mesa_transfer(m.drm, 1, m.config.texture_bytes - 2, output, 4, 1) == -22);
        assert(mach64_mesa_transfer(m.drm, 7, 0, output, 4, 1) == -22);
        mach64_mesa_destroy(m.drm); assert(!m.allocations); free(m.vram);
    }
    puts("mach64 attachments: linear colour/D16 rows at the Mach64 pitch, bounds PASS");
}
static void lifecycle(void)
{
    struct mock m = {0};
    m.vram = calloc(1, MOCK_VRAM); assert(m.vram);
    assert(!mach64_mesa_layout(0x4c4d, 0x96000, 0x7fe000, 640, 480, 16, &m.config));
    struct mach64_mesa_host h = mock_host(&m);
    m.drm = mach64_mesa_create(&h, &m.config); assert(m.drm);
    /* atidri.c / mach64_do_dma_init on a PCI board in DMAMode "mmio". */
    assert(mock_logged(&m, "[mach64-drm] Setting FIFO size to 128 entries"));
    assert(mock_logged(&m, "[mach64-drm] descriptor ring: cpu addr"));
    assert(mock_logged(&m, "[mach64-drm] Forcing pseudo-DMA mode"));
    assert((m.reg[R_GUI_CNTL / 4] & 3u) == 1u);                       /* CMDFIFO_SIZE_128 */
    assert((m.reg[R_BUS_CNTL / 4] & ((1u << 6) | (1u << 27))) == ((1u << 6) | (1u << 27))); /* master off, block 1 on */
    assert(m.restores == 1 && !m.draws);
    unsigned restores = m.restores;
    struct mach64_mesa_stats stats; mach64_mesa_get_stats(m.drm, &stats);
    /* A hung engine fails within the module's bounded waits. */
    m.busy = 1; assert(mach64_mesa_idle(m.drm) < 0 && m.delays >= 1000000u); m.busy = 0;
    assert(!mach64_mesa_idle(m.drm));
    m.refuse_restore = 1;
    struct cm_mach64_wire w = {.version = CM_MACH64_WIRE_VERSION, .state = {.nbox = 1, .boxes = {{0, 0, 640, 480}}}};
    uint32_t r = 0;
    assert(mach64_mesa_control(m.drm, DRM_MACH64_SWAP, &w, sizeof(w), &r) == -5 && m.restores == restores);
    m.refuse_restore = 0;
    assert(!mach64_mesa_control(m.drm, DRM_MACH64_SWAP, &w, sizeof(w), &r) && m.swaps == 2 && m.restores == restores + 1);
    w.argument[0] = MACH64_PARAM_FRAMES_QUEUED;
    unsigned writes = m.writes;
    assert(!mach64_mesa_control(m.drm, DRM_MACH64_GETPARAM, &w, sizeof(w), &r) && !r && m.writes == writes);
    w.argument[0] = 3; assert(mach64_mesa_control(m.drm, DRM_MACH64_GETPARAM, &w, sizeof(w), &r) == -22);
    /* fx-legacydrm: MACH64_PARAM_IRQ_NR is the original mach64_getparam's
     * dev->irq: the device instance's installed line, 0 when irq-free. */
    w.argument[0] = MACH64_PARAM_IRQ_NR;
    assert(!mach64_mesa_control(m.drm, DRM_MACH64_GETPARAM, &w, sizeof(w), &r) && !r);
    mach64_mesa_set_irq(m.drm, 10);
    assert(!mach64_mesa_control(m.drm, DRM_MACH64_GETPARAM, &w, sizeof(w), &r) && r == 10 && m.writes == writes);
    mach64_mesa_set_irq(m.drm, 0);
    assert(!mach64_mesa_control(m.drm, DRM_MACH64_GETPARAM, &w, sizeof(w), &r) && !r);
    mach64_mesa_destroy(m.drm); assert(!m.allocations);
    /* Initialization failure (the engine's first write refused) frees all. */
    m.fail_write = 1; assert(!mach64_mesa_create(&h, &m.config) && !m.allocations); m.fail_write = 0;
    free(m.vram);
    /* Layout: the DDX's minimum local texture heap and its granularity. */
    struct mach64_mesa_config c;
    assert(!mach64_mesa_layout(0x4c4d, 0x180000, 0x7fe000, 1024, 768, 16, &c));
    assert(c.texture_log2_granularity >= 16 && (c.texture_bytes >> c.texture_log2_granularity) <= 64 &&
           c.texture_bytes >= 256u * 256u * 2u * 2u && c.pitch == 1024);
    assert(mach64_mesa_layout(0x4c4d, 0x300000, 0x7fe000, 1024, 768, 32, &c) == -12);  /* 8 MiB: no room */
    assert(!mach64_mesa_layout(0x4c4d, 0x96000, 0x7fe000, 637, 480, 32, &c) && c.pitch == 640);
    /* fx-m64true round 2: per client, as the ATI Windows driver decided
     * hardware 3D per application. Armada E500 (VBE total 8323072 bytes,
     * 0x7f0000) at its native 1024x768x32 desktop (heap from 3 MiB): a
     * desktop-sized or 800x600x32 client does not fit with the DDX's
     * minimum texture heap (-ENOMEM: that program goes on in software), a
     * 640x480x32 window does; a full-screen game in its own 640x480x16 mode
     * (heap after a 600 KiB frame) gets the hardware with 4 MiB or more of
     * textures. */
    assert(mach64_mesa_layout(0x4c4d, 0x300000, 0x7f0000, 1024, 768, 32, &c) == -12);
    assert(mach64_mesa_layout(0x4c4d, 0x300000, 0x7f0000, 800, 600, 32, &c) == -12);
    assert(!mach64_mesa_layout(0x4c4d, 0x300000, 0x7f0000, 640, 480, 32, &c));
    assert(!mach64_mesa_layout(0x4c4d, 0x96000, 0x7f0000, 640, 480, 16, &c) && c.texture_bytes >= 4u * 1024u * 1024u);
    assert(mach64_mesa_resident_bytes() <= MACH64_MESA_RESIDENT_BYTES);
    puts("mach64 module lifecycle: DRM_MACH64_INIT_DMA (PCI, pseudo-DMA) log lines, FIFO 128, bounded idle, restore failure, GETPARAM, init failure, layout PASS");
}
/* fx-legacydrm round 6 (L.12.4): the bus-master instance's life. */
static void bus_master_lifecycle(void)
{
    struct mock m = {0};
    m.vram = calloc(1, MOCK_VRAM); assert(m.vram);
    assert(!mach64_mesa_layout(0x4c4d, 0x96000, 0x7fe000, 640, 480, 16, &m.config));
    struct mach64_mesa_host h = mock_bus_master(&m, 3);
    m.drm = mach64_mesa_create(&h, &m.config); assert(m.drm);
    /* mach64_bm_dma_test on the engine: PAT_REG0/1 written by the bus
     * master, then restored; the DDX's default asynchronous mode kept. */
    assert(mock_logged(&m, "DMA test succeeded, using asynchronous DMA mode") && mach64_mesa_bus_master(m.drm));
    assert(m.bm_kicks == 1 && m.bm_descriptors == 1 && m.bm_writes == 2u * 340u + 1u);
    assert(m.reg[R_PAT_REG0 / 4] == 0 && m.reg[R_PAT_REG1 / 4] == 0 && !m.bm_running);
    assert(m.reg[R_BUS_CNTL / 4] & (1u << 6));   /* the first idle stopped the bus master */
    /* A swap queued: the request returns with the engine late, no restore. */
    unsigned restores = m.restores, swaps = m.swaps;
    struct cm_mach64_wire w = {.version = CM_MACH64_WIRE_VERSION, .state = {.nbox = 1, .boxes = {{0, 0, 640, 480}}}};
    uint32_t r = 0;
    assert(!mach64_mesa_control(m.drm, DRM_MACH64_SWAP, &w, sizeof(w), &r) && m.restores == restores && m.bm_running);
    assert(mach64_mesa_busy(m.drm) && m.swaps == swaps);
    /* The owner's release: the module's idle drains the ring, stops the
     * bus master, then the 2D context is restored. */
    assert(!mach64_mesa_release(m.drm) && !m.bm_running && m.swaps == swaps + 1 && m.restores == restores + 1);
    assert(!mach64_mesa_busy(m.drm) && (m.reg[R_BUS_CNTL / 4] & (1u << 6)) && !(m.reg[R_SRC_CNTL / 4] & (1u << 8)));
    /* A bus master that never finishes: the release fails bounded (the
     * module's usec_timeout through the port's call budget), upstream's
     * reset kills the transfer, the owner would quarantine. */
    assert(!mach64_mesa_control(m.drm, DRM_MACH64_SWAP, &w, sizeof(w), &r));
    m.lag = 0x7fffffffu;   /* the engine stops advancing */
    struct mach64_mesa_stats stats; mach64_mesa_get_stats(m.drm, &stats);
    assert(mach64_mesa_release(m.drm) < 0 && !m.bm_running);
    struct mach64_mesa_stats after; mach64_mesa_get_stats(m.drm, &after); assert(after.faults == stats.faults + 1);
    m.lag = 3;
    mach64_mesa_destroy(m.drm); assert(!m.allocations);
    /* The DMA test fails (the bus master never runs): the module falls back
     * to pseudo-DMA by itself and the instance runs synchronously. */
    struct mock f = {0};
    f.vram = m.vram; f.config = m.config; f.bm_broken = 1;
    h = mock_bus_master(&f, 0);
    f.drm = mach64_mesa_create(&h, &f.config); assert(f.drm && !mach64_mesa_bus_master(f.drm));
    assert(mock_logged(&f, "using pseudo-DMA mode") && f.reg[R_PAT_REG0 / 4] == 0);
    restores = f.restores;
    assert(!mach64_mesa_control(f.drm, DRM_MACH64_SWAP, &w, sizeof(w), &r) && f.swaps == 1 && f.restores == restores + 1);
    assert(!mach64_mesa_release(f.drm) && !mach64_mesa_busy(f.drm));
    mach64_mesa_destroy(f.drm); assert(!f.allocations);
    free(m.vram);
    puts("mach64 bus master (fx-legacydrm round 6): DMA test on the engine and asynchronous mode kept, requests returning with the engine late, release drains/stops/restores, a stalled engine's bounded failure and reset, DMA-test fallback to pseudo-DMA PASS");
}
static void session(int bus_master, unsigned lag)
{
    struct mock *m = &gpu;
    memset(m, 0, sizeof(*m));
    m->vram = calloc(1, MOCK_VRAM); assert(m->vram);
    assert(!mach64_mesa_layout(0x4c4d, 0x96000, 0x7fe000, 640, 480, 16, &m->config));
    struct mach64_mesa_host h = bus_master ? mock_bus_master(m, lag) : mock_host(m);
    m->drm = mach64_mesa_create(&h, &m->config); assert(m->drm);
    assert(mach64_mesa_bus_master(m->drm) == bus_master);
    unsigned char *fb = calloc(1, 0x800000); assert(fb);
    const struct mach64_mesa_config *c = &m->config;
    struct cm_display d = {.driver = 8, .chipset = 0x4c4d, .width = 640, .height = 480, .color_bits = 16, .depth_bits = 16,
        .double_buffer = 1, .front = c->front, .back = c->back, .depth = c->depth,
        .color_pitch = c->pitch * 2, .depth_pitch = c->pitch * 2, .texture = c->texture, .texture_bytes = c->texture_bytes,
        .framebuffer = fb, .framebuffer_bytes = c->heap_first + c->heap_bytes, .opaque = m, .ioctl = control};
    struct cm_context *ctx = cm_create(&d, NULL); assert(ctx);
    printf("Mesa vendor=%s renderer=%s\n", glGetString(GL_VENDOR), glGetString(GL_RENDERER));
    assert(strstr((const char *)glGetString(GL_RENDERER), "Mach64"));
    glViewport(0, 0, 640, 480); glMatrixMode(GL_PROJECTION); glLoadIdentity(); glMatrixMode(GL_MODELVIEW); glLoadIdentity();
    GLuint textures[2]; glGenTextures(2, textures);
    unsigned char *pixels = malloc(256 * 256 * 4); assert(pixels);
    for (unsigned i = 0; i < 256 * 256 * 4; i++) pixels[i] = (unsigned char)(i * 7);
    for (unsigned i = 0; i < 2; i++) {
        glActiveTextureARB(GL_TEXTURE0_ARB + i); glBindTexture(GL_TEXTURE_2D, textures[i]);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, i ? GL_CLAMP : GL_REPEAT); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
        glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, i ? 8 : 256, i ? 8 : 256, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels); glEnable(GL_TEXTURE_2D);
    }
    glActiveTextureARB(GL_TEXTURE0_ARB); glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LEQUAL); glEnable(GL_BLEND);
    for (unsigned i = 0; i < 4; i++) {
        glBlendFunc(i & 1 ? GL_ONE : GL_SRC_ALPHA, i & 1 ? GL_ONE : GL_ONE_MINUS_SRC_ALPHA);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT); triangle(); assert(!cm_finish(ctx));
        /* Z_CNTL: Z_EN, Z_TEST_LEQUAL (2 << 4) (Mesa 7.11.2 mach64_reg.h). */
        assert((m->last_z & 0x71u) == 0x21u);
        /* SCALE_3D_CNTL ALPHA_BLEND_SRC (bits 16-18) / _DST (19-21):
         * SRCALPHA(4)/INVSRCALPHA(5), then ONE(1)/ONE(1). */
        assert(((m->last_scale >> 16) & 0x3fu) == (i & 1 ? 0x09u : 0x2cu));
        assert(((m->last_scale >> 6) & 3u) == 2u);  /* texture mapping */
        assert(m->last_tex_cntl & 0x100u);                   /* composite: both units */
        assert(m->last_dst == mock_offset_pitch(c->back, c->pitch)); /* double-buffered: back */
        assert(!cm_swap(ctx));
        assert(glGetError() == GL_NO_ERROR);
    }
    /* fx-dxextras (MACH64-0001): glDrawBuffer retargets DST_OFF_PITCH;
     * upstream kept the back plane for GL_FRONT (Direct3D 7 flips). */
    glDrawBuffer(GL_FRONT); triangle(); assert(!cm_finish(ctx));
    assert(m->last_dst == mock_offset_pitch(c->front, c->pitch));
    glDrawBuffer(GL_BACK); triangle(); assert(!cm_finish(ctx));
    assert(m->last_dst == mock_offset_pitch(c->back, c->pitch));
    assert(glGetError() == GL_NO_ERROR);
    puts("Mesa mach64 glDrawBuffer: GL_FRONT draws into the front plane, GL_BACK into the back plane PASS");
    /* fx-legacydrm round 6: a bus-master run ends at the owner's release
     * (here directly); pseudo-DMA: nothing to do. */
    assert(!mach64_mesa_release(m->drm));
    struct cm_cost cost; cm_get_cost(ctx, &cost);
    printf("Mesa mach64 draws=%u textured=%u multi=%u depth=%u clears=%u depth_clears=%u swaps=%u blits=%u upload=%llu restores=%u\n",
        m->draws, m->textured, m->multitextured, m->depth_tests, m->clears, m->depth_clears, m->swaps, m->blits,
        (unsigned long long)m->uploaded, m->restores);
    assert(m->draws >= 4 && m->multitextured >= 4 && m->depth_tests >= 4 && m->clears >= 8 && m->depth_clears >= 4 &&
           m->swaps == 4 && m->blits && !cost.software_spans && !cost.fallback_mask && !cost.error);
    /* GL_RGBA on a 16 bpp screen is ARGB4444 (mach64_tex.c): 256x256, and
     * the 8x8 image as one 64-texel blit row (mach64_texmem.c), reach VRAM
     * once. */
    assert(m->uploaded == 256u * 256u * 2u + 64u * 2u);
    uint64_t uploaded = m->uploaded; triangle(); assert(!cm_finish(ctx) && m->uploaded == uploaded);
    assert(!mach64_mesa_release(m->drm));
    hostile(m);
    if (bus_master)
        printf("Mesa mach64 bus-master DMA (engine %u status reads per descriptor): %u draws, %u texture blits, %llu upload bytes, %llu descriptors (%llu hostdata bytes), %llu register writes executed by the bus master, all inside the client's allow-list, %llu kicks, zero software spans/fallback PASS\n",
            lag, m->draws, m->blits, (unsigned long long)m->uploaded, (unsigned long long)m->bm_descriptors,
            (unsigned long long)m->bm_hostdata, (unsigned long long)m->bm_writes, (unsigned long long)m->bm_kicks);
    else
        printf("Mesa mach64 Q3 states: %u draws, %u texture blits, %llu upload bytes, zero software spans/fallback PASS\n",
            m->draws, m->blits, (unsigned long long)m->uploaded);
    struct cm_context *shared = cm_create(&d, ctx); assert(shared && cm_share(shared, ctx));
    GLuint partner; glGenTextures(1, &partner);
    glActiveTextureARB(GL_TEXTURE1_ARB); glDisable(GL_TEXTURE_2D); glActiveTextureARB(GL_TEXTURE0_ARB);
    glBindTexture(GL_TEXTURE_2D, partner);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 64, 64, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels); glEnable(GL_TEXTURE_2D);
    triangle(); assert(!cm_finish(shared));
    uint64_t partner_upload = m->uploaded;
    cm_destroy(shared); assert(cm_make_current(ctx));
    glActiveTextureARB(GL_TEXTURE1_ARB); glDisable(GL_TEXTURE_2D); glActiveTextureARB(GL_TEXTURE0_ARB);
    glBindTexture(GL_TEXTURE_2D, partner);
    triangle(); assert(!cm_finish(ctx) && !mach64_mesa_release(m->drm) && m->uploaded > partner_upload);
    cm_get_cost(ctx, &cost); assert(!cost.software_spans && !cost.fallback_mask && !cost.error);
    assert(glGetError() == GL_NO_ERROR);
    puts("Mesa mach64 share group: partner heap retired, shared texture uploaded again by survivor PASS");
    glDeleteTextures(1, &partner); glDeleteTextures(2, textures); cm_destroy(ctx); cm_platform_shutdown();
    assert(!mach64_mesa_release(m->drm));
    mach64_mesa_destroy(m->drm); assert(!m->allocations);
    free(m->saved); free(pixels); free(fb); free(m->vram);
}
int main(void)
{
    setbuf(stdout, NULL);
    transfers();
    lifecycle();
    bus_master_lifecycle();
    session(0, 0);
    session(1, 2);
    return 0;
}
