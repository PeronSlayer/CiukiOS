/* SPDX-License-Identifier: GPL-2.0-only
 * fx-gap61 tdfxddx merge: serialisation of the 3dfx command FIFO between the
 * 2D owner (the X.Org DDX, whose requests the fbdev presenter serialises)
 * and the Mesa tdfx DRM submissions (mesa_platform.c), which the display
 * worker issues without the presenter. The real mesa_platform.c and
 * mesa_transport.c run against a host chip whose register file and command
 * FIFO 0 are shared by every producer; fbdev_render3d_enter/leave are the
 * presenter mutex as in drivers/fbdev.c.
 *
 * Every access to the shared register file, every FIFO lend and give-back
 * must come from the thread holding the presenter and owning the current
 * register section; a desktop 2D request must never see the FIFO lent.
 * Scenarios: concurrent (one desktop 2D producer and two Mesa submitters at
 * once), refused (a refused presenter section touches nothing and costs no
 * loss), fault (a failed lend releases the presenter), transport (a failed
 * submission releases the presenter). No guest, no image. */
#define _GNU_SOURCE
#undef NDEBUG
#include <assert.h>
#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#undef CLOCKS_PER_SEC /* <pthread.h> brings <time.h>; the kernel ABI defines its own */
#include <ciuki/kernel.h>
#include "src/kernel/drivers/video/tdfx/tdfx3d.h"
#include "src/kernel/drivers/video/tdfx/registers.h"
#include "src/kernel/drivers/video/tdfx/mesa_owner.h"
#include "src/kernel/drivers/video/tdfx/mesa_transport.h"

#define GEN 7u
#define FIRST 0x100000u
#define BYTES 0x400000u
#define ITERATIONS 400u
#define FIFO_BASEADDR0 0x80020u
#define FIFO_BASESIZE0 0x80024u
#define FIFO_RDPTRL0 0x8002cu
#define FIFO_DEPTH0 0x80044u

static uint8_t *vram;              /* the owner's heap: card offsets FIRST..FIRST+BYTES */
static uint32_t regs[TDFX_MMIO_BYTES / 4];
static bool enabled;
static _Thread_local int me;       /* producer tag of this thread */
static _Atomic int holder;         /* presenter holder */
static _Atomic int section;        /* owner of the register section (2D request or lent FIFO) */
static _Atomic int lent;
static atomic_uint unlocked, overlaps, accesses, lends, returns;
static pthread_mutex_t presenter = PTHREAD_MUTEX_INITIALIZER;
static int refuse, fail_release;
static bool refuse_linear;
static struct tdfx_engine engine;
static struct pci_func pci = {.vendor = 0x121a, .device = 0x0005, .class_code = 3};
static struct tdfx3d_experiment device3d;
static unsigned quarantines;

/* ---- kernel services mesa_platform.c links against ---- */
void klog(const char *fmt, ...) { (void)fmt; }
const struct pci_func *display_driver_owner(void) { return &pci; }
volatile uint8_t *tdfx3d_owner_linear(const void *ctx, uint32_t generation, uint32_t *first, uint32_t *bytes,
                                      struct tdfx_engine **e)
{
    if (refuse_linear || ctx != &device3d || generation != GEN) return 0;
    *first = FIRST; *bytes = BYTES; *e = &engine;
    return vram;
}
void tdfx_engine_quarantine(struct tdfx_engine *e, const char *reason)
{
    (void)reason;
    assert(e == &engine);
    e->quarantined = true; e->active = false;
    quarantines++;
}
/* drivers/fbdev.c: the presenter mutex; refused sections return before it. */
int fbdev_render3d_enter(uint32_t generation)
{
    if (refuse || generation != engine.fb.generation) return -EBUSY;
    pthread_mutex_lock(&presenter);
    holder = me;
    return 0;
}
void fbdev_render3d_leave(void)
{
    assert(holder == me);
    holder = 0;
    pthread_mutex_unlock(&presenter);
}

/* ---- the chip: one register file, command FIFO 0 in VRAM ---- */
static void access_check(void)
{
    accesses++;
    if (holder != me) unlocked++;
    if (section != me) overlaps++;
}
static uint32_t ring_base(void) { return regs[FIFO_BASEADDR0 / 4] << 12; }
/* The transport's TDFXSendNOPFifo2D/3D trailer marks the end of each chunk. */
static uint32_t read_pointer(void)
{
    static const uint32_t nops[] = {(0x04000000u << 3) | 2u, 1u << 8, (1u << 15) | (0x48u << 3) | 4u, 0};
    uint32_t base = ring_base();
    const uint32_t *ring = (const uint32_t *)(const void *)(vram + (base - FIRST));
    for (uint32_t i = 0; i + 4u <= CM_TDFX_FIFO_BYTES / 4u; i++)
        if (!memcmp(ring + i, nops, sizeof(nops))) return base + 4u * (i + 4u);
    return base;
}
static uint32_t chip_read(void *ctx, uint32_t r)
{
    (void)ctx;
    if (r == VIDEO_DESKTOP_START_ADDR) {
        /* OPEN owns the presenter but does not borrow the command FIFO. */
        accesses++;
        if (holder != me) unlocked++;
        if (section || lent) overlaps++;
        return regs[r / 4];
    }
    access_check();
    assert(r < TDFX_MMIO_BYTES && !(r & 3u));
    if (r == STATUS) return 0x1fu;                  /* free PCI FIFO entries, idle */
    if (r == FIFO_DEPTH0) return 0;
    if (r == FIFO_RDPTRL0 && enabled) return read_pointer();
    return regs[r / 4];
}
static void chip_write(void *ctx, uint32_t r, uint32_t v)
{
    (void)ctx;
    access_check();
    assert(r < TDFX_MMIO_BYTES && !(r & 3u));
    regs[r / 4] = v;
    if (r == FIFO_BASESIZE0) {
        enabled = (v >> 8) & 1u;
        if (enabled) {
            assert(ring_base() >= FIRST && ring_base() - FIRST + CM_TDFX_FIFO_BYTES <= BYTES);
            memset(vram + (ring_base() - FIRST), 0, CM_TDFX_FIFO_BYTES);
        }
    }
}
static atomic_ullong clock_us;
static uint64_t chip_now(void *ctx) { (void)ctx; return ++clock_us; }
static int chip_delay(void *ctx, uint32_t us) { (void)ctx; (void)us; return 0; }
static void chip_drain(void *ctx) { (void)ctx; }

/* ---- the 2D owner (driver.c fifo_release/fifo_reclaim, op_fill) ---- */
static int fifo_release(struct tdfx_engine *e)
{
    assert(e == &engine);
    if (holder != me) unlocked++;
    if (section) overlaps++;
    section = me; lent = 1; lends++;
    sched_yield();
    return fail_release ? -EIO : 0;
}
static int fifo_reclaim(struct tdfx_engine *e)
{
    assert(e == &engine);
    if (holder != me) unlocked++;
    if (section != me) overlaps++;
    lent = 0; section = 0; returns++;
    return 0;
}
/* One desktop 2D request: fbdev holds the presenter around the accel op;
 * the DDX's FIFO must be its own (installed, not lent). */
static void desktop_request(unsigned i)
{
    pthread_mutex_lock(&presenter);
    holder = me;
    if (section || lent) overlaps++;
    section = me;
    for (unsigned k = 0; k < 6; k++) {
        chip_write(0, 0x100010u + 4u * (k & 3u), i);  /* 2D registers the transport also saves */
        sched_yield();
        if (lent) overlaps++;
    }
    section = 0;
    holder = 0;
    pthread_mutex_unlock(&presenter);
}

static struct tdfx_mesa_owner *owner;
static struct tdfx_mesa_config config;
/* mesa_owner.c present: the kernel's 2D screen-to-screen blit, valid packets. */
static void blit(uint32_t out[16])
{
    const uint32_t words[16] = {
        1u | (0x02u << 3) | (1u << 14) | (1u << 15) | (4u << 16), 0, 64u | (64u << 16), owner->scanout,
        owner->scanout_pitch | (3u << 16),
        1u | (0x0du << 3) | (1u << 14) | (1u << 16), config.front,
        1u | (0x15u << 3) | (1u << 14) | (1u << 16), config.color_pitch | (3u << 16),
        1u | (0x17u << 3) | (1u << 14) | (1u << 16), 0,
        1u | (0x1au << 3) | (1u << 14) | (1u << 15) | (3u << 16), 64u | (64u << 16), 0, (0xccu << 24) | (1u << 8) | 1u,
        0};
    memcpy(out, words, sizeof(words));
}
static void *desktop(void *arg)
{
    (void)arg;
    me = 1;
    for (unsigned i = 0; i < ITERATIONS; i++) desktop_request(i);
    return 0;
}
static void *mesa(void *arg)
{
    me = (int)(intptr_t)arg;
    uint32_t w[16];
    blit(w);
    uint8_t out[64], back[64];
    for (unsigned i = 0; i < ITERATIONS; i++) {
        assert(!owner->submit(owner->ctx, &config, w, 15));
        for (unsigned k = 0; k < sizeof(out); k++) out[k] = (uint8_t)(i + k + me);
        uint32_t at = config.texture + 4096u * (uint32_t)me;
        assert(!owner->memory(owner->ctx, at, out, sizeof(out), 1));
        assert(!owner->memory(owner->ctx, at, back, sizeof(back), 0));
        assert(!memcmp(out, back, sizeof(out)));
    }
    return 0;
}

static void setup(void)
{
    vram = calloc(1, BYTES);
    assert(vram);
    engine = (struct tdfx_engine){.active = true, .cpu_safe = true, .fifo_release = fifo_release,
                                  .fifo_reclaim = fifo_reclaim};
    engine.io = (struct tdfx_io){0, chip_read, chip_write, chip_now, chip_delay, chip_drain};
    engine.fb.generation = GEN; engine.fb.pitch = 2048;
    regs[VIDEO_DESKTOP_START_ADDR / 4] = 0;
    device3d.generation = GEN;
    device3d.claimed = true;
    me = 9;
    owner = tdfx3d_mesa_owner(&device3d);
    assert(owner && owner->ready && owner->generation == GEN && owner->submit && owner->memory);
    assert(!unlocked && !overlaps && !holder && !section && !lent);
    /* mesa_owner.c tdfx_mesa_layout's order: ring, front, textures. */
    config = (struct tdfx_mesa_config){.device = 0x0005, .width = 64, .height = 64, .color_bits = 16,
                                       .depth_bits = 16, .fifo = FIRST, .color_pitch = 128};
    config.front = config.fifo + CM_TDFX_FIFO_BYTES + 4096u;
    config.texture = config.front + 128u * 64u + 4096u;
    unlocked = overlaps = accesses = lends = returns = 0;
}
static bool presenter_free(void)
{
    if (pthread_mutex_trylock(&presenter)) return false;
    pthread_mutex_unlock(&presenter);
    return holder == 0;
}

static void concurrent(void)
{
    pthread_t t[3];
    assert(!pthread_create(&t[0], 0, desktop, 0));
    assert(!pthread_create(&t[1], 0, mesa, (void *)(intptr_t)2));
    assert(!pthread_create(&t[2], 0, mesa, (void *)(intptr_t)3));
    for (unsigned i = 0; i < 3; i++) assert(!pthread_join(t[i], 0));
    fprintf(stderr, "concurrent: accesses=%u lends=%u returns=%u unlocked=%u overlaps=%u\n", accesses, lends,
            returns, unlocked, overlaps);
    assert(!unlocked && !overlaps);
    assert(lends == returns && lends == 2u * 3u * ITERATIONS);
    assert(!quarantines && owner->ready && !engine.quarantined && engine.cpu_safe && presenter_free());
}
static void refused(void)
{
    me = 2;
    uint32_t w[16];
    uint8_t data[16] = {0};
    blit(w);
    refuse = 1;
    assert(!tdfx3d_mesa_owner(&device3d));
    assert(owner->submit(owner->ctx, &config, w, 15) == -EBUSY);
    assert(owner->memory(owner->ctx, config.texture, data, sizeof(data), 1) == -EBUSY);
    assert(!accesses && !lends && !quarantines && owner->ready && !engine.quarantined && presenter_free());
    refuse = 0;
    struct tdfx3d_experiment stale = device3d;
    stale.generation++;
    assert(!tdfx3d_mesa_owner(&stale) && !accesses && presenter_free());
    refuse_linear = true;
    assert(!tdfx3d_mesa_owner(&device3d) && !accesses && presenter_free());
    refuse_linear = false;
    regs[VIDEO_DESKTOP_START_ADDR / 4] = UINT32_MAX;
    assert(!tdfx3d_mesa_owner(&device3d) && presenter_free());
    assert(owner->scanout == 0 && owner->scanout_pitch == 2048 && owner->ready);
    regs[VIDEO_DESKTOP_START_ADDR / 4] = 0;
    assert(!owner->submit(owner->ctx, &config, w, 15));
    assert(lends == 1 && returns == 1 && !unlocked && !overlaps && presenter_free());
}
static void fault(void)
{
    me = 2;
    uint32_t w[16];
    blit(w);
    fail_release = 1;
    assert(owner->submit(owner->ctx, &config, w, 15) == -EIO);
    assert(quarantines == 1 && !owner->ready && engine.quarantined && presenter_free());
}
static void transport(void)
{
    me = 2;
    uint32_t w[16];
    blit(w);
    struct tdfx_mesa_config bad = config;
    bad.fifo += 4;                                  /* refused by tdfx_fifo_submit */
    assert(owner->submit(owner->ctx, &bad, w, 15) == -EINVAL);
    assert(quarantines == 1 && !owner->ready && presenter_free() && !unlocked);
}
static void reset_epoch(void)
{
    uint32_t w[16]; uint8_t data[16] = {0}; blit(w);
    engine.reset_epoch++; /* a desktop or another borrower reset the chip */
    assert(owner->submit(owner->ctx, &config, w, 15) == -EACCES);
    assert(owner->memory(owner->ctx, config.texture, data, sizeof(data), 1) == -EINVAL);
    assert(!accesses && !lends && !quarantines && presenter_free());
    /* A repeated loss notification from mesa_owner's old client must not
     * charge the newly recovered desktop or issue another reset. */
    owner->lost(owner->ctx); owner->lost(owner->ctx);
    assert(!owner->ready && !quarantines && engine.cpu_safe && engine.active);
    /* A freshly qualified owner at the same mode/engine but new reset
     * epoch creates new platform state, never inherits the loss latch. */
    owner=tdfx3d_mesa_owner(&device3d);
    assert(owner && owner->ready);
    assert(!owner->submit(owner->ctx, &config, w, 15));
    assert(!quarantines && engine.cpu_safe && presenter_free());
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    setup();
    if (!strcmp(argv[1], "concurrent")) concurrent();
    else if (!strcmp(argv[1], "refused")) refused();
    else if (!strcmp(argv[1], "fault")) fault();
    else if (!strcmp(argv[1], "transport")) transport();
    else if (!strcmp(argv[1], "reset_epoch")) reset_epoch();
    else return 2;
    free(vram);
    fprintf(stderr, "tdfx mesa platform %s: PASS\n", argv[1]);
    return 0;
}
