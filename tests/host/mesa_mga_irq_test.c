/* SPDX-License-Identifier: MIT
 * fx-legacydrm round 2: the original Linux v6.1.100 mga_irq.c, mga_set_fence,
 * mga_wait_fence and mga_getparam on the shared DRI1 core
 * (src/kernel/drivers/video/drm/dri1_irq.c), through the owner's device
 * instance (matrox/mesa_drm.c mga_mesa_device_create). The register model
 * follows the Matrox G400 specification (MGA-G400 spec, section 4.1.9.2 step
 * 14 and the SOFTRAP/STATUS/ICLEAR/IEN/PRIMEND descriptions): a SOFTRAP
 * written by the primary channel stops it with STATUS softrapen and
 * endprdmasts set; ICLEAR clears pending bits; writing PRIMEND restarts the
 * channel from PRIMADDRESS; STATUS vlinepen latches every refresh. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "src/kernel/drivers/video/drm/dri1_irq.h"
#include "src/kernel/drivers/video/matrox/mesa_drm.h"
#include "sdk/mesa/drivers/mga/mga_wire.h"
#include "mga_drm.h"

#define R_STATUS 0x1e14u
#define R_ICLEAR 0x1e18u
#define R_IEN 0x1e1cu
#define R_PRIMADDRESS 0x1e58u
#define R_PRIMEND 0x1e5cu
#define S_SOFTRAP 0x1u
#define S_VLINE 0x20u
#define S_ENDPRDMA 0x20000u

static struct {
    uint32_t reg[0x4000 / 4];
    uint32_t primary[4096];       /* the primary channel's bus memory */
    uint32_t base;                /* its bus address */
    unsigned primend_writes, iclear_writes, softraps, kicks;
    bool all_ones;
} gpu;

static uint32_t rd(void *ctx, unsigned reg)
{
    assert(ctx == &gpu && reg < 0x4000 && !(reg & 3));
    return gpu.all_ones ? 0xffffffffu : gpu.reg[reg / 4];
}

/* Execute primary blocks from PRIMADDRESS up to PRIMEND or a SOFTRAP. */
static void run_primary(void)
{
    uint32_t at = gpu.reg[R_PRIMADDRESS / 4], end = gpu.reg[R_PRIMEND / 4] & ~3u;
    gpu.reg[R_STATUS / 4] &= ~S_ENDPRDMA;
    while (at < end) {
        const uint32_t *block = &gpu.primary[(at - gpu.base) / 4];
        bool trap = false;
        for (unsigned slot = 0; slot < 4; slot++) {
            unsigned selector = (block[0] >> (8 * slot)) & 255u;
            unsigned target = (selector & 128u ? 0x2c00u : 0x1c00u) + (selector & 127u) * 4u;
            if (target == 0x2c48u) trap = true;
        }
        at += 20;
        if (trap) { gpu.softraps++; gpu.reg[R_STATUS / 4] |= S_SOFTRAP; break; }
    }
    gpu.reg[R_PRIMADDRESS / 4] = at;
    gpu.reg[R_STATUS / 4] |= S_ENDPRDMA;
}

static void wr(void *ctx, unsigned reg, uint32_t v)
{
    assert(ctx == &gpu && reg < 0x4000 && !(reg & 3));
    if (gpu.all_ones) return;
    if (reg == R_ICLEAR) { gpu.iclear_writes++; gpu.reg[R_STATUS / 4] &= ~(v & 0x25u); return; }
    gpu.reg[reg / 4] = v;
    if (reg == R_PRIMEND) {
        gpu.primend_writes++;
        if (!(gpu.reg[R_STATUS / 4] & S_SOFTRAP) || !(v & 1u)) run_primary();
    }
}

/* The shared DRI1 core's platform: a 60 Hz CRTC whose VLINE status latches. */
static struct dri1_device core;
static uint64_t now_us;
static bool attached;
static int detach_error;
static unsigned line;
static unsigned wakes;
static int p_attach(void *c, unsigned s, unsigned irq) { (void)c; (void)s; attached = true; line = irq; return 0; }
static int p_detach(void *c, unsigned s, unsigned irq)
{
    (void)c; (void)s; assert(irq == line);
    if (detach_error) return detach_error;
    attached = false; return 0;
}
static uint64_t p_now(void *c) { (void)c; return now_us; }
static uint32_t p_lock(void *c) { (void)c; return 0; }
static void p_unlock(void *c, uint32_t f) { (void)c; (void)f; }
static void p_wake(void *c, unsigned s, unsigned q) { (void)c; (void)s; (void)q; wakes++; }
static void refresh(void)
{
    now_us += 16667;
    gpu.reg[R_STATUS / 4] |= S_VLINE;
    if (attached && (gpu.reg[R_STATUS / 4] & gpu.reg[R_IEN / 4] & 0x21u)) assert(dri1_irq_dispatch(&core));
}
static int p_wait(void *c, unsigned s, unsigned q, const volatile uint32_t *word, uint32_t seen, uint32_t ms)
{
    (void)c; (void)s; (void)q;
    uint64_t end = now_us + (uint64_t)ms * 1000u;
    while (*word == seen && now_us < end) refresh();
    return 0;
}
static const struct dri1_platform platform = {NULL, p_attach, p_detach, p_now, p_lock, p_unlock, p_wait, p_wake};

static struct mga_mesa_drm *device;

/* The owner's submission: copy the stream into bus memory, kick, and wait
 * for the idle proof, servicing soft traps as matrox_engine_dma_sync does
 * (the installed interrupt, or the polled original handler). */
static int submit(void *ctx, const uint32_t *words, unsigned count, const void *v, unsigned bytes,
                  const void *warp, unsigned code)
{
    (void)ctx; (void)v; (void)bytes; (void)warp; assert(code == 32768 && count % 5 == 0 && count <= 4096);
    memcpy(gpu.primary, words, count * 4u);
    gpu.reg[R_PRIMADDRESS / 4] = gpu.base;
    gpu.kicks++;
    wr(&gpu, R_PRIMEND, gpu.base + count * 4u);
    for (unsigned polls = 0; (gpu.reg[R_STATUS / 4] & (S_SOFTRAP | S_ENDPRDMA)) != S_ENDPRDMA; polls++) {
        assert(polls < 8);
        if (gpu.reg[R_STATUS / 4] & S_SOFTRAP) {
            if (attached && (gpu.reg[R_IEN / 4] & 1u)) assert(dri1_irq_dispatch(&core));
            else assert(mga_mesa_irq_poll(device) == 1);
        }
    }
    return 0;
}
static void *host_alloc(void *c, size_t n) { (void)c; return calloc(1, n); }
static void host_free(void *c, void *p) { (void)c; free(p); }
static const struct mga_mesa_host host = {NULL, host_alloc, host_free, submit, NULL, NULL};
static const struct mga_mesa_config config = {
    .chipset = MGA_CARD_TYPE_G400, .width = 640, .height = 480, .color_bits = 32, .depth_bits = 24,
    .heap_first = 0x200000, .heap_bytes = 0xe00000, .front = 0x201000, .back = 0x32f000, .depth = 0x45d000,
    .color_pitch = 2560, .depth_pitch = 2560, .texture = 0x600000, .texture_bytes = 0x800000,
    .warp_bus = 0x1000000, .vertex_bus = 0x1100000, .primary_bus = 0x1200000};

struct wire4 { struct cm_mga_wire h; uint32_t value; drm_mga_sarea_t state; };
struct wire8 { struct cm_mga_wire h; uint32_t words[2]; drm_mga_sarea_t state; };

static int fence_call(struct mga_mesa_drm *client, unsigned cmd, uint32_t *value)
{
    static struct wire4 w;
    memset(&w, 0, sizeof(w));
    w.h = (struct cm_mga_wire){4, sizeof(w.state), 0, 0};
    w.value = *value;
    int e = mga_mesa_control(client, cmd, &w, sizeof(w));
    assert(mga_mesa_reply_bytes(cmd, &w, sizeof(w)) == sizeof(w.h) + 4 + sizeof(w.state));
    *value = w.value;
    return e;
}
static int getparam(struct mga_mesa_drm *client, uint32_t param, int *value)
{
    static struct wire8 w;
    memset(&w, 0, sizeof(w));
    w.h = (struct cm_mga_wire){8, sizeof(w.state), 0, 0};
    w.words[0] = param;
    int e = mga_mesa_control(client, DRM_MGA_GETPARAM, &w, sizeof(w));
    *value = (int)w.words[1];
    return e;
}

int main(void)
{
    setbuf(stdout, NULL);
    gpu.base = config.primary_bus;
    device = mga_mesa_device_create(&host, MGA_CARD_TYPE_G400, &gpu, rd, wr);
    assert(device);
    assert(!mga_mesa_device_create(&host, 3, &gpu, rd, wr));                 /* G450 id: not a DRI chipset */
    struct mga_mesa_drm *a = mga_mesa_create(&host, &config), *b = mga_mesa_create(&host, &config);
    assert(a && b);
    mga_mesa_attach(a, device); mga_mesa_attach(b, device);
    uint32_t posted, retired, vblanks;

    /* 1. The irq-free path (no proven route): the original mga_set_fence
     * posts the device's next fence with a SOFTRAP as the stream's last
     * block; the owner's poll runs the original handler (acknowledge, no
     * restart at the end of the list, last_fence_retired). */
    uint32_t fence = 77;
    assert(!fence_call(a, DRM_MGA_SET_FENCE, &fence) && fence == 0);
    assert(gpu.kicks == 1 && gpu.softraps == 1 && gpu.iclear_writes == 1 && gpu.primend_writes == 1);
    assert(gpu.primary[0] == 0x92151515u && !gpu.primary[4]);              /* DMAPAD x3, SOFTRAP */
    mga_mesa_fence_state(device, &posted, &retired, &vblanks);
    assert(posted == 1 && retired == 1 && !vblanks);
    fence = 0;
    assert(!fence_call(b, DRM_MGA_SET_FENCE, &fence) && fence == 1);       /* device-global sequence */
    assert(!fence_call(b, DRM_MGA_WAIT_FENCE, &fence) && fence == 2);      /* returns last retired */
    fence = 9;                                                             /* never posted: no IRQ, no sleep */
    uint64_t before = now_us;
    assert(!fence_call(a, DRM_MGA_WAIT_FENCE, &fence) && fence == 2 && now_us == before);
    int value = -1;
    assert(!getparam(a, MGA_PARAM_IRQ_NR, &value) && value == 0);
    assert(!getparam(a, MGA_PARAM_CARD_TYPE, &value) && value == MGA_CARD_TYPE_G400);
    assert(getparam(a, 99, &value) == -22);
    struct dri1_wait_vblank w = {DRI1_VBLANK_RELATIVE, 1, 0, 0};
    assert(mga_mesa_wait_vblank(device, &w) == -95 && mga_mesa_wait_vblank(a, &w) == -95);

    /* A soft trap in the middle of a list (prim_start != prim_end): the
     * handler acknowledges it and rewrites PRIMEND, restarting the channel. */
    gpu.reg[R_PRIMADDRESS / 4] = gpu.base + 20; gpu.reg[R_PRIMEND / 4] = gpu.base + 40;
    memset(gpu.primary, 0, 64); gpu.primary[5] = 0x15151515u;              /* DMAPAD only */
    gpu.reg[R_STATUS / 4] = S_SOFTRAP | S_ENDPRDMA;
    unsigned primend = gpu.primend_writes;
    assert(mga_mesa_irq_poll(device) == 1);
    assert(gpu.primend_writes == primend + 1 && gpu.reg[R_PRIMADDRESS / 4] == gpu.base + 40);
    assert(gpu.reg[R_STATUS / 4] == S_ENDPRDMA);
    assert(mga_mesa_irq_poll(device) == 0);                                /* nothing pending */
    mga_mesa_fence_state(device, &posted, &retired, NULL);
    assert(posted == 2 && retired == 3);

    /* 2. The interrupt installed as MGADRIIrqInit does: preinstall turns
     * every source off and acknowledges stale ones, postinstall enables the
     * soft trap only (vblank waits enable VLINE). */
    gpu.reg[R_IEN / 4] = 0x7fu; gpu.reg[R_STATUS / 4] = S_ENDPRDMA | S_VLINE | S_SOFTRAP;
    assert(mga_mesa_irq_install(device, 11) == -22);                       /* before irq_init */
    assert(mga_mesa_irq_init(a, &core, &platform, 0) == -22);              /* a client is not the device */
    assert(!mga_mesa_irq_init(device, &core, &platform, 0) && core.num_crtcs == 1 && !core.max_vblank_count);
    assert(!mga_mesa_irq_install(device, 11) && attached && line == 11 && mga_mesa_irq(device) == 11);
    assert(gpu.reg[R_IEN / 4] == 1u && gpu.reg[R_STATUS / 4] == S_ENDPRDMA);
    assert(!getparam(b, MGA_PARAM_IRQ_NR, &value) && value == 11);
    assert(!dri1_irq_dispatch(&core) && core.stats.unclaimed == 1);        /* shared line, not ours */
    /* A pending trap while the interrupt is installed is the interrupt's: the
     * poll leaves it (no unclaimed pass on the line), the dispatch takes it. */
    gpu.reg[R_STATUS / 4] = S_SOFTRAP | S_ENDPRDMA;
    gpu.reg[R_PRIMADDRESS / 4] = gpu.reg[R_PRIMEND / 4] = gpu.base + 40;
    assert(mga_mesa_irq_poll(device) == 0 && gpu.reg[R_STATUS / 4] == (S_SOFTRAP | S_ENDPRDMA));
    assert(dri1_irq_dispatch(&core) && gpu.reg[R_STATUS / 4] == S_ENDPRDMA && core.stats.handled == 1);
    mga_mesa_fence_state(device, &posted, &retired, NULL);
    assert(retired == 4);

    /* SET_FENCE: the soft trap's interrupt retires the fence and wakes the
     * fence queue; WAIT_FENCE of it returns at once. */
    unsigned wakes_before = wakes;
    fence = 0;
    assert(!fence_call(a, DRM_MGA_SET_FENCE, &fence) && fence == 2);
    assert(core.stats.handled == 2 && wakes == wakes_before + 1);
    before = now_us;
    assert(!fence_call(b, DRM_MGA_WAIT_FENCE, &fence) && fence == 5 && now_us == before);
    /* A fence never posted: mga_driver_fence_wait sleeps on the queue up to
     * its 3 s bound (vblanks keep arriving only if enabled: none here), then
     * returns the current one (Linux semantics, never an error). */
    fence = 40;
    assert(!fence_call(b, DRM_MGA_WAIT_FENCE, &fence) && fence == 5 && now_us - before >= 3000000u);

    /* drm_wait_vblank_ioctl: mga_enable_vblank sets VLINEIEN|SOFTRAPEN; the
     * handler acknowledges VLINE, counts vbl_received, drm_handle_vblank. */
    w = (struct dri1_wait_vblank){DRI1_VBLANK_RELATIVE, 3, 0, 0};
    assert(!mga_mesa_wait_vblank(device, &w) && w.sequence == 3 && gpu.reg[R_IEN / 4] == 0x21u);
    mga_mesa_fence_state(device, &posted, &retired, &vblanks);
    assert(vblanks == 3 && core.stats.vblanks[0] == 3);
    w = (struct dri1_wait_vblank){DRI1_VBLANK_RELATIVE | DRI1_VBLANK_SECONDARY, 1, 0, 0};
    assert(mga_mesa_wait_vblank(device, &w) == -22);                       /* one CRTC */
    /* mga_disable_vblank leaves VLINE on (upstream: no hardware counter);
     * after the off-delay the core stops counting, the handler still acks. */
    for (unsigned i = 0; i < 400; i++) refresh();
    assert(!core.vblank[0].enabled && core.stats.offs == 1 && gpu.reg[R_IEN / 4] == 0x21u);
    /* An owner gone (all-ones reads): IRQ_NONE, nothing written. */
    uint64_t handled = core.stats.handled;
    gpu.all_ones = true;
    assert(!dri1_irq_dispatch(&core) && core.stats.handled == handled);
    gpu.all_ones = false;

    /* 3. Teardown as mga_do_cleanup_dma: uninstall (IEN 0, line freed). */
    assert(!mga_mesa_irq_uninstall(device) && !attached && !gpu.reg[R_IEN / 4] && !mga_mesa_irq(device));
    assert(!getparam(a, MGA_PARAM_IRQ_NR, &value) && value == 0);
    fence = 0;
    assert(!fence_call(a, DRM_MGA_SET_FENCE, &fence) && fence == 3);       /* back on the polled path */

    /* 4. A refused free_irq: the device instance is freed right after (as
     * Linux frees dev_private); the core no longer enters it (ASan), and
     * the member stays bound until the platform's retry. */
    assert(!mga_mesa_irq_init(device, &core, &platform, 0) && !mga_mesa_irq_install(device, 11));
    detach_error = -16;
    assert(mga_mesa_irq_uninstall(device) == -16 && attached && core.sources_masked);
    mga_mesa_attach(a, NULL); mga_mesa_attach(b, NULL);
    mga_mesa_destroy(device); device = NULL;
    gpu.reg[R_STATUS / 4] |= S_VLINE | S_SOFTRAP;
    assert(!dri1_irq_dispatch(&core));
    assert(dri1_irq_detach(&core) == -16);
    detach_error = 0;
    assert(!dri1_irq_detach(&core) && !attached && !core.irq);
    gpu.reg[R_STATUS / 4] = S_ENDPRDMA;

    /* Without a device instance a client still runs the original fence code
     * on its own private state (the host replay recipe). */
    fence = 0;
    assert(!fence_call(a, DRM_MGA_WAIT_FENCE, &fence) && fence == 0);
    mga_mesa_destroy(a); mga_mesa_destroy(b);
    puts("MGA interrupt and fences (fx-legacydrm): original mga_irq.c preinstall/postinstall/handler/uninstall, "
         "enable/disable_vblank and vbl_received on the shared DRI1 core; original mga_set_fence (device-global "
         "sequence, SOFTRAP last), mga_wait_fence (immediate when retired, 3 s bound otherwise), mga_getparam "
         "(IRQ_NR, CARD_TYPE); polled soft traps on the irq-free path incl. PRIMEND restart; vblank waits, one CRTC, "
         "all-ones IRQ_NONE, refused free_irq with the device freed PASS");
    return 0;
}
