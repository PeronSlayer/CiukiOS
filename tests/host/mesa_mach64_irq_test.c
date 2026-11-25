/* SPDX-License-Identifier: MIT
 * fx-legacydrm round 2: the unmodified drm.git (libdrm-2.4.14 shared-core)
 * mach64_irq.c on the shared DRI1 core (src/kernel/drivers/video/drm/
 * dri1_irq.c), through the port's device instance (mach64/mesa/port.c
 * mach64_mesa_irq_*). The CRTC_INT_CNTL model follows the register list of
 * mach64_drv.h 410-470 (ATI Rage Pro register reference): *_INT_EN bits are
 * read/write enables, *_INT bits latch their event and clear when written
 * with 1, CRTC_VBLANK_INT latches every vertical blank. */
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "src/kernel/drivers/video/drm/dri1_irq.h"
#include "src/kernel/drivers/video/mach64/mesa/mach64_mesa.h"

#define INT_CNTL 0x418u
#define VBLANK_EN 0x2u
#define VBLANK_INT 0x4u
#define I2C_EN 0x200u
#define ACKS 0xcaaaa514u      /* MACH64_CRTC_INT_ACKS: bits 2,4,8,10,13,15,17,19,21,23,25,27,30,31 */
#define READ_ONLY 0x10000861u /* VBLANK, VLINE_SYNC, FRAME, CRTC2_VBLANK, CRTC2_VLINE_SYNC */

static uint32_t int_cntl;
static bool all_ones;
static unsigned writes, refused, allocations;
static uint32_t rd(void *c, unsigned reg)
{
    (void)c; assert(reg < 0x800 && !(reg & 3));
    return all_ones ? 0xffffffffu : reg == INT_CNTL ? int_cntl : 0u;
}
static int wr(void *c, unsigned reg, uint32_t v)
{
    (void)c;
    if (reg != INT_CNTL) { refused++; return -13; }
    writes++;
    int_cntl = (v & ~ACKS & ~READ_ONLY) | (int_cntl & ACKS & ~(v & ACKS)) | (int_cntl & READ_ONLY);
    return 0;
}
static void *alloc(void *c, size_t n) { (void)c; allocations++; return calloc(1, n); }
static void dealloc(void *c, void *p) { (void)c; if (p) { allocations--; free(p); } }

static struct dri1_device core;
static uint64_t now_us;
static bool attached;
static int detach_error;
static int p_attach(void *c, unsigned s, unsigned irq) { (void)c; (void)s; assert(irq == 10); attached = true; return 0; }
static int p_detach(void *c, unsigned s, unsigned irq) { (void)c; (void)s; (void)irq; if (detach_error) return detach_error; attached = false; return 0; }
static uint64_t p_now(void *c) { (void)c; return now_us; }
static uint32_t p_lock(void *c) { (void)c; return 0; }
static void p_unlock(void *c, uint32_t f) { (void)c; (void)f; }
static void p_wake(void *c, unsigned s, unsigned q) { (void)c; (void)s; (void)q; }
static void refresh(void)
{
    now_us += 14286;   /* 70 Hz */
    int_cntl |= VBLANK_INT;
    if (attached && (int_cntl & VBLANK_EN)) assert(dri1_irq_dispatch(&core));
}
static int p_wait(void *c, unsigned s, unsigned q, const volatile uint32_t *word, uint32_t seen, uint32_t ms)
{
    (void)c; (void)s; (void)q;
    uint64_t end = now_us + (uint64_t)ms * 1000u;
    while (*word == seen && now_us < end) refresh();
    return 0;
}
static const struct dri1_platform platform = {NULL, p_attach, p_detach, p_now, p_lock, p_unlock, p_wait, p_wake};

int main(void)
{
    setbuf(stdout, NULL);
    const struct mach64_mesa_host h = {.alloc = alloc, .free = dealloc, .read = rd, .write = wr};
    assert(!mach64_mesa_irq_create(NULL));
    struct mach64_mesa *d = mach64_mesa_irq_create(&h);
    assert(d && allocations == 2);
    struct dri1_wait_vblank w = {DRI1_VBLANK_RELATIVE, 1, 0, 0};
    assert(mach64_mesa_irq_wait_vblank(d, &w) == -95 && !mach64_mesa_irq_line(d));
    assert(mach64_mesa_irq_install(d, 10) == -22);                            /* before irq_init */
    assert(!mach64_mesa_irq_init(d, &core, &platform, 0) && core.num_crtcs == 1 && !core.max_vblank_count);
    /* Stale state: vblank enabled and latched, another source's enable set. */
    int_cntl = VBLANK_EN | VBLANK_INT | I2C_EN;
    assert(!mach64_mesa_irq_install(d, 10) && attached && mach64_mesa_irq_line(d) == 10);
    /* mach64_driver_irq_preinstall (mach64_disable_vblank_local): vblank off,
     * its latch acknowledged, the other enable preserved. */
    assert(int_cntl == I2C_EN && !refused);
    assert(!dri1_irq_dispatch(&core) && core.stats.unclaimed == 1);          /* shared line, not ours */
    /* Vblank waits: mach64_enable_vblank sets VBLANK_INT_EN; the handler
     * acknowledges with the enables kept and only VBLANK_INT set (its NOTE),
     * counts vbl_received, drm_handle_vblank. */
    w = (struct dri1_wait_vblank){DRI1_VBLANK_RELATIVE, 2, 0, 0};
    assert(!mach64_mesa_irq_wait_vblank(d, &w) && w.sequence == 2);
    assert(int_cntl == (I2C_EN | VBLANK_EN) && mach64_mesa_irq_vblanks(d) == 2 && core.stats.vblanks[0] == 2);
    w = (struct dri1_wait_vblank){DRI1_VBLANK_RELATIVE | DRI1_VBLANK_SECONDARY, 1, 0, 0};
    assert(mach64_mesa_irq_wait_vblank(d, &w) == -22);                       /* one CRTC */
    /* Upstream mach64_disable_vblank is a FIXME no-op: after the off-delay
     * the core stops counting; the handler keeps acknowledging. */
    for (unsigned i = 0; i < 400; i++) refresh();
    assert(!core.vblank[0].enabled && core.stats.offs == 1 && (int_cntl & VBLANK_EN));
    /* A latched event of another source is not this module's interrupt. */
    int_cntl |= 0x400u;   /* CRTC_I2C_INT */
    assert(!dri1_irq_dispatch(&core));
    int_cntl &= ~0x400u;
    /* The owner gone: all-ones reads are IRQ_NONE, nothing written. */
    unsigned before = writes;
    all_ones = true; int_cntl |= VBLANK_INT;
    assert(!dri1_irq_dispatch(&core) && writes == before);
    all_ones = false;
    /* drmCtlUninstHandler: mach64_driver_irq_uninstall disables and acks. */
    assert(!mach64_mesa_irq_uninstall(d) && !attached && int_cntl == I2C_EN && !mach64_mesa_irq_line(d));
    assert(!refused);
    /* A refused free_irq: the instance is freed at once; the gated member
     * never enters it (ASan); the platform's retry removes it. */
    assert(!mach64_mesa_irq_init(d, &core, &platform, 0) && !mach64_mesa_irq_install(d, 10));
    detach_error = -16;
    assert(mach64_mesa_irq_uninstall(d) == -16 && attached && core.sources_masked);
    mach64_mesa_irq_destroy(d); assert(!allocations);
    int_cntl |= VBLANK_INT | VBLANK_EN;
    assert(!dri1_irq_dispatch(&core) && dri1_irq_detach(&core) == -16);
    detach_error = 0;
    assert(!dri1_irq_detach(&core) && !attached);
    puts("mach64 interrupt (fx-legacydrm): original mach64_irq.c preinstall/handler/enable/disable_vblank/uninstall and "
         "vbl_received on the shared DRI1 core through the device instance (CRTC_INT_CNTL only); stale latch "
         "acknowledged, other enables preserved, shared-line IRQ_NONE, vblank waits, one CRTC, all-ones IRQ_NONE, "
         "refused free_irq with the instance freed PASS");
    return 0;
}
