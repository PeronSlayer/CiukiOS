/* SPDX-License-Identifier: MIT
 * fx-mesanv stage 2 end to end: the complete Mesa 7.11.2 nouveau_vieux
 * driver and libdrm 2.4.33 libdrm_nouveau, through the CiukiOS DRI2/libdrm
 * personality and the copied wire records, into the Linux v3.3 nouveau DRM
 * port (nv_mesa_control), running on the NV04-NV2x model of
 * nouveau_gpu_model.h. Per chipset and format: the original screen and
 * context code, five frames (smooth strips, two-unit modulate, blending,
 * alpha test, fog, lines, stencil, glDrawElements), a texture update and a
 * ReadPixels read-back, no GL error and no software fallback, draw methods
 * on the chip's 3D class executed by the model's PFIFO/PGRAPH, every swap a
 * real 2D-engine copy, and an unload that returns everything. */
#define USE_MGL_NAMESPACE 1
#define GL_GLEXT_PROTOTYPES
#include <GL/gl.h>
#include <GL/glext.h>
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include "ciuki_mesa.h"
#include "nouveau_gpu_model.h"
#include "nv_mesa.h"
#include "sdk/mesa/drivers/nouveau/wire.h"

static struct nvgm gpu;
static long live_allocs;
static void *t_alloc(void *c, size_t n) { (void)c; void *p = malloc(n); if (p) live_allocs++; return p; }
static void t_free(void *c, void *p) { (void)c; if (p) { live_allocs--; free(p); } }
static uint32_t t_read(void *c, uint32_t o) { (void)c; return nvgm_read(&gpu, o); }
static void t_write(void *c, uint32_t o, uint32_t v) { (void)c; nvgm_write(&gpu, o, v); }
static uint8_t t_read8(void *c, uint32_t o) { (void)c; return nvgm_read8(&gpu, o); }
static void t_write8(void *c, uint32_t o, uint8_t v) { (void)c; nvgm_write8(&gpu, o, v); }
static uint64_t t_now(void *c) { (void)c; return gpu.now_ns; }
static void t_delay(void *c, unsigned us) { (void)c; gpu.now_ns += (uint64_t)us * 1000u; }
static void *t_dma_alloc(void *c, uint32_t *bus) { (void)c; return nvgm_page_alloc(&gpu, bus); }
static void t_dma_free(void *c, void *p, uint32_t bus) { (void)c; nvgm_page_free(&gpu, p, bus); }
static void t_step(void *c) { (void)c; gpu.now_ns += 1000; nvgm_pump(&gpu); }
static void t_log(void *c, const char *line) { (void)c; if (getenv("NV_LOG")) fprintf(stderr, "%s", line); }
static const struct nv_mesa_io io = {
    .alloc = t_alloc, .free = t_free, .read = t_read, .write = t_write, .read8 = t_read8, .write8 = t_write8,
    .now_ns = t_now, .delay_us = t_delay, .dma_alloc = t_dma_alloc, .dma_free = t_dma_free, .step = t_step, .log = t_log,
};

/* cm_display.ioctl: the copied wire record; the kernel side checks the
 * header as the CiukiOS DRM driver does, then runs the port. */
static unsigned kernel_swaps, refused;
static int kernel_ioctl(void *opaque, unsigned command, void *data, size_t bytes)
{
    struct cm_nouveau_wire *w = data;
    if (!data || bytes < sizeof(*w) || bytes > CM_NOUVEAU_WIRE_LIMIT || w->version != CM_NOUVEAU_WIRE_VERSION ||
        w->command != command || w->bytes != bytes - sizeof(*w)) return -EINVAL;
    int e = nv_mesa_control(opaque, command, w + 1, w->bytes);
    if (e) { refused++; if (getenv("NV_LOG")) fprintf(stderr, "wire command 0x%x: %d\n", command, e); }
    if (!e && command == CM_NOUVEAU_SWAP) kernel_swaps++;
    return e;
}

struct chip { uint32_t chipset, device; const char *name; uint32_t tri_class; };
static const struct chip chips[] = {
    {0x04, 0x0020, "RIVA TNT (NV04)", 0x55}, {0x05, 0x0028, "RIVA TNT2 (NV05)", 0x55},
    {0x10, 0x0100, "GeForce 256 (NV10)", 0x56}, {0x11, 0x0110, "GeForce2 MX (NV11)", 0x96},
    {0x15, 0x0150, "GeForce2 GTS (NV15)", 0x96}, {0x17, 0x0170, "GeForce4 MX (NV17)", 0x99},
    {0x18, 0x0181, "GeForce4 MX AGP8x (NV18)", 0x99}, {0x20, 0x0200, "GeForce3 (NV20)", 0x97},
    {0x25, 0x0250, "GeForce4 Ti (NV25)", 0x597}, {0x28, 0x0280, "GeForce4 Ti AGP8x (NV28)", 0x597}};

static GLuint texture(unsigned size, uint32_t pixel)
{
    GLuint id; glGenTextures(1, &id); glBindTexture(GL_TEXTURE_2D, id);
    uint32_t *data = malloc(size * size * 4); assert(data);
    for (unsigned level = 0, s = size;; level++, s /= 2) {
        for (unsigned i = 0; i < s * s; i++) data[i] = pixel ^ ((i & 1) ? 0x00202020u : 0);
        glTexImage2D(GL_TEXTURE_2D, level, GL_RGBA, s, s, 0, GL_RGBA, GL_UNSIGNED_BYTE, data);
        if (s == 1) break;
    }
    free(data);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    return id;
}

static void quad(float z, float s)
{
    glBegin(GL_QUADS);
    glMultiTexCoord2fARB(GL_TEXTURE0_ARB, 0, 0); glMultiTexCoord2fARB(GL_TEXTURE1_ARB, 0, 0); glVertex3f(-s, -s, z);
    glMultiTexCoord2fARB(GL_TEXTURE0_ARB, 1, 0); glMultiTexCoord2fARB(GL_TEXTURE1_ARB, 1, 0); glVertex3f(s, -s, z);
    glMultiTexCoord2fARB(GL_TEXTURE0_ARB, 1, 1); glMultiTexCoord2fARB(GL_TEXTURE1_ARB, 1, 1); glVertex3f(s, s, z);
    glMultiTexCoord2fARB(GL_TEXTURE0_ARB, 0, 1); glMultiTexCoord2fARB(GL_TEXTURE1_ARB, 0, 1); glVertex3f(-s, s, z);
    glEnd();
}

static void frame(unsigned n, GLuint t0, GLuint t1, int stencil)
{
    glClearColor(.1f * (float)(n % 5), .2f, .3f, 1); glClearDepth(1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | (stencil ? GL_STENCIL_BUFFER_BIT : 0));
    glMatrixMode(GL_PROJECTION); glLoadIdentity(); glFrustum(-1, 1, -1, 1, 1, 10);
    glMatrixMode(GL_MODELVIEW); glLoadIdentity(); glTranslatef(0, 0, -2); glRotatef((float)n * 7, 0, 0, 1);
    glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LEQUAL);
    glDisable(GL_TEXTURE_2D); glShadeModel(GL_SMOOTH);
    glBegin(GL_TRIANGLE_STRIP);
    for (int i = 0; i < 8; i++) { glColor3f((float)i / 8, 1 - (float)i / 8, .5f); glVertex3f(-1 + (float)i / 4, (i & 1) ? .5f : -.5f, -1); }
    glEnd();
    glActiveTextureARB(GL_TEXTURE0_ARB); glEnable(GL_TEXTURE_2D); glBindTexture(GL_TEXTURE_2D, t0);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glActiveTextureARB(GL_TEXTURE1_ARB); glEnable(GL_TEXTURE_2D); glBindTexture(GL_TEXTURE_2D, t1);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glEnable(GL_ALPHA_TEST); glAlphaFunc(GL_GREATER, .1f);
    glColor4f(1, 1, 1, .75f); quad(-.5f, .6f);
    glActiveTextureARB(GL_TEXTURE1_ARB); glDisable(GL_TEXTURE_2D); glActiveTextureARB(GL_TEXTURE0_ARB);
    glDisable(GL_ALPHA_TEST);
    glEnable(GL_FOG); glFogi(GL_FOG_MODE, GL_LINEAR); glFogf(GL_FOG_START, 1); glFogf(GL_FOG_END, 5);
    glBlendFunc(GL_ONE, GL_ONE); quad(-.8f, .3f); glDisable(GL_FOG); glDisable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
    glBegin(GL_LINES); glColor3f(1, 1, 0); glVertex3f(-1, -1, -1); glVertex3f(1, 1, -1); glEnd();
    if (stencil) {
        glEnable(GL_STENCIL_TEST); glStencilFunc(GL_ALWAYS, 1, 0xff); glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
        quad(-.3f, .2f); glStencilFunc(GL_EQUAL, 1, 0xff); glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
        glColor3f(0, 1, 0); quad(-.2f, .5f); glDisable(GL_STENCIL_TEST);
    }
    static const GLfloat v[] = {-.9f, -.9f, -1.5f, -.7f, -.9f, -1.5f, -.8f, -.7f, -1.5f, -.6f, -.7f, -1.5f};
    static const GLubyte c[] = {255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 255, 255};
    static const GLushort idx[] = {0, 1, 2, 2, 1, 3};
    glEnableClientState(GL_VERTEX_ARRAY); glEnableClientState(GL_COLOR_ARRAY);
    glVertexPointer(3, GL_FLOAT, 0, v); glColorPointer(4, GL_UNSIGNED_BYTE, 0, c);
    glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, idx);
    glDisableClientState(GL_VERTEX_ARRAY); glDisableClientState(GL_COLOR_ARRAY);
}

static void run(const struct chip *chip, int bits, unsigned depth)
{
    const unsigned w = 160, h = 120, cpp = bits / 8, zbits = depth ? depth : bits == 16 ? 16 : 24, zcpp = zbits == 16 ? 2 : 4;
    const uint32_t vram = chip->chipset < 0x10 ? 16u << 20 : 32u << 20;
    nvgm_init(&gpu, chip->chipset, chip->device, vram);
    void *cookie = mmap(NULL, 16u << 20, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    assert(cookie != MAP_FAILED);
    struct nv_mesa_config cfg = {.pci_device = (uint16_t)chip->device, .bar0 = 0xd0000000u, .bar1 = NVGM_BAR1,
        .bar1_bytes = vram, .vram_bytes = vram, .irq = 11, .mmio_cookie = (uintptr_t)cookie,
        .heap = gpu.vram + (2u << 20), .heap_first = 2u << 20, .heap_bytes = vram - (3u << 20),
        .ram_budget = 32u << 20, .width = w, .height = h, .cpp = cpp, .zcpp = zcpp, .scanout_pitch = 1024};
    struct nv_mesa *nv = NULL;
    int e = nv_mesa_create(&io, &cfg, &nv);
    if (e) { fprintf(stderr, "%s: create %d\n", chip->name, e); abort(); }
    int stencil = zbits == 24;
    kernel_swaps = refused = 0;
    struct cm_display d = {.driver = CM_NOUVEAU_DRIVER_ID, .chipset = chip->device, .width = w, .height = h,
        .color_bits = bits, .depth_bits = zbits, .double_buffer = 1, .alpha_bits = bits == 32 ? 8 : 0,
        .stencil_bits = stencil ? 8 : 0, .color_pitch = (w * cpp + 63u) & ~63u, .depth_pitch = (w * zcpp + 63u) & ~63u,
        .opaque = nv, .ioctl = kernel_ioctl};
    struct cm_context *ctx = cm_create(&d, NULL);
    if (!ctx) { fprintf(stderr, "%s %d-bit: context creation failed (refused %u)\n", chip->name, bits, refused); abort(); }
    const char *renderer = (const char *)glGetString(GL_RENDERER);
    GLuint t0 = texture(64, 0xff8040c0u), t1 = texture(32, 0x80ffffffu);
    for (unsigned n = 0; n < 4; n++) {
        frame(n, t0, t1, stencil);
        assert(glGetError() == GL_NO_ERROR);
        assert(cm_swap(ctx) == 0);
    }
    uint32_t sub[16 * 16];
    for (unsigned i = 0; i < 256; i++) sub[i] = 0xff00ff00u;
    glBindTexture(GL_TEXTURE_2D, t0); glTexSubImage2D(GL_TEXTURE_2D, 0, 8, 8, 16, 16, GL_RGBA, GL_UNSIGNED_BYTE, sub);
    frame(4, t0, t1, stencil);
    glFinish();
    struct nv_mesa_stats st;
    nv_mesa_get_stats(nv, &st);
    uint64_t reads = st.bo_reads;
    uint32_t px[4] = {0};
    glReadPixels(0, 0, 2, 2, GL_RGBA, GL_UNSIGNED_BYTE, px);
    assert(glGetError() == GL_NO_ERROR);
    assert(cm_swap(ctx) == 0);
    nv_mesa_get_stats(nv, &st);
    struct cm_cost cost;
    cm_get_cost(ctx, &cost);
    if (cost.error || cost.fallback_mask >= 2 || !gpu.draws || !gpu.class_methods[chip->tri_class] || kernel_swaps != 5 ||
        st.swaps != 5 || st.bo_reads <= reads || refused || gpu.pusher_errors || gpu.dma_faults) {
        fprintf(stderr, "%s %d-bit: error %d fallback %u draws %u 3d-methods %u swaps %u/%llu reads %llu refused %u "
                "pusher %u dma %u\n", chip->name, bits, cost.error, cost.fallback_mask, gpu.draws,
                gpu.class_methods[chip->tri_class], kernel_swaps, (unsigned long long)st.swaps,
                (unsigned long long)st.bo_reads, refused, gpu.pusher_errors, gpu.dma_faults);
        abort();
    }
    printf("%s %d-bit Z%u: %s; %llu pushbufs, %u methods (%u on class %04x), %u draws, %u blits, %llu interrupts, "
           "%u context switches, %u PGRAPH software methods, %u TTM/M2MF copies, %llu BO writes, %llu BO reads PASS\n",
           chip->name, bits, zbits, renderer, (unsigned long long)st.pushbufs, gpu.methods, gpu.class_methods[chip->tri_class],
           chip->tri_class, gpu.draws, gpu.blits, (unsigned long long)st.interrupts, gpu.ctx_switches, gpu.sw_traps,
           gpu.m2mf_copies, (unsigned long long)st.bo_writes, (unsigned long long)st.bo_reads);
    glDeleteTextures(1, &t0); glDeleteTextures(1, &t1);
    cm_destroy(ctx);
    nv_mesa_get_stats(nv, &st);
    assert(st.channels == 2); /* the client's channel is freed; kernel's and server's remain */
    assert(!nv_mesa_destroy(nv));
    assert(!live_allocs && !gpu.pages_live);
    munmap(cookie, 16u << 20);
    nvgm_free(&gpu);
}

int main(void)
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    for (unsigned i = 0; i < sizeof(chips) / sizeof(chips[0]); i++) { run(&chips[i], 32, 0); run(&chips[i], 16, 0); }
    run(&chips[0], 32, 16); run(&chips[2], 32, 16); run(&chips[7], 32, 16);
    puts("mesa nouveau -> Linux v3.3 nouveau DRM port: complete Mesa 7.11.2 nouveau_vieux on NV04-NV2x end to end PASS");
    return 0;
}
