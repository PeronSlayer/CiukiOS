/* SPDX-License-Identifier: MIT
 * fx-legacydrm: the shared DRI1 interrupt and vblank core
 * (src/kernel/drivers/video/drm/dri1_irq.c) against the Linux v6.1.100
 * drm_irq.c / drm_vblank.c legacy semantics, with a simulated clock, a
 * simulated CRTC that raises a vblank interrupt every refresh and a
 * module-shaped driver (status/enable registers, hardware frame counter). */
#include "../../src/kernel/drivers/video/drm/dri1_irq.h"
#include <stdio.h>
#include <string.h>

#define EINVAL_ 22
#define EBUSY_ 16
#define EINTR_ 4
#define EOPNOTSUPP_ 95
#define ENOSPC_ 28

static int failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

/* ---- simulated platform -------------------------------------------------- */
struct sim {
    uint64_t now, period, next_vblank;
    int interrupt;           /* wait returns -EINTR */
    int attached, attach_error, detach_error, locks, waits, wakes[DRI1_CRTCS + DRI1_QUEUES];
    unsigned attached_irq;
    struct dri1_device *dev;
    void (*fire)(struct sim *);
    unsigned fire_at_wait;   /* a one-shot wake of a module queue at this wait */
    unsigned wake_queue;
    unsigned uninstall_at_wait; /* drm_legacy_irq_uninstall from another thread */
    int uninstall_result;
} sim;

static int p_attach(void *c, unsigned slot, unsigned irq) { (void)c; (void)slot; if (sim.attach_error) return sim.attach_error; sim.attached = 1; sim.attached_irq = irq; return 0; }
static int p_detach(void *c, unsigned slot, unsigned irq) { (void)c; (void)slot; CHECK(irq == sim.attached_irq); if (sim.detach_error) return sim.detach_error; sim.attached = 0; return 0; }
static uint64_t p_now(void *c) { (void)c; return sim.now; }
static uint32_t p_lock(void *c) { (void)c; sim.locks++; return 7; }
static void p_unlock(void *c, uint32_t f) { (void)c; CHECK(f == 7); sim.locks--; }
static void p_wake(void *c, unsigned slot, unsigned q) { (void)c; (void)slot; sim.wakes[q]++; }
static int p_wait(void *c, unsigned slot, unsigned q, const volatile uint32_t *word, uint32_t seen, uint32_t ms)
{
    (void)c; (void)slot; (void)q;
    CHECK(sim.locks == 0);   /* never sleeps with the IRQ masked */
    sim.waits++;
    if (sim.interrupt) return -EINTR_;
    if (sim.fire_at_wait && (unsigned)sim.waits == sim.fire_at_wait) {
        sim.fire_at_wait = 0;
        dri1_wake_up(sim.dev, sim.wake_queue);
    }
    if (sim.uninstall_at_wait && (unsigned)sim.waits == sim.uninstall_at_wait) {
        sim.uninstall_at_wait = 0;
        sim.uninstall_result = dri1_irq_uninstall(sim.dev);
    }
    uint64_t end = sim.now + (uint64_t)ms * 1000u;
    while (*word == seen) {
        if (sim.period && sim.next_vblank <= end) {
            sim.now = sim.next_vblank;
            sim.next_vblank += sim.period;
            if (sim.fire) sim.fire(&sim);
            continue;
        }
        sim.now = end;
        break;
    }
    return 0;
}
static const struct dri1_platform platform = {NULL, p_attach, p_detach, p_now, p_lock, p_unlock, p_wait, p_wake};

/* ---- a module-shaped device: radeon_irq.c's register model --------------- */
#define ST_VBLANK0 1u
#define ST_VBLANK1 2u
#define ST_SW 4u
struct module {
    int irq_enabled;         /* dev->irq_enabled as the module sees it */
    uint32_t cntl, status, frame[2], max;
    int pre, post, uninst, post_error, enables, disables;
    struct dri1_device core;
    int sw_queue;
    uint32_t swi_done;
} mod;

static void m_irq_enabled(void *c, bool on) { struct module *m = c; m->irq_enabled = on; }
/* radeon_driver_irq_preinstall: dev->irq_enabled is already set (Linux
 * drm_legacy_irq_install sets it before the hooks run). */
static void m_pre(void *c) { struct module *m = c; CHECK(m->irq_enabled); m->pre++; m->cntl = 0; m->status = 0; }
static int m_post(void *c) {
    struct module *m = c; m->post++;
    if (m->post_error) return m->post_error;
    m->sw_queue = dri1_queue_init(&m->core);
    dri1_set_max_vblank_count(&m->core, m->max);
    m->cntl |= ST_SW;
    return 0;
}
/* radeon_driver_irq_uninstall runs with dev->irq_enabled already clear. */
static void m_uninst(void *c) { struct module *m = c; CHECK(!m->irq_enabled); m->uninst++; m->cntl = 0; }
static bool m_handler(void *c)
{
    struct module *m = c;
    uint32_t stat = m->status & (ST_VBLANK0 | ST_VBLANK1 | ST_SW);
    if (!stat) return false;
    m->status &= ~stat;          /* acknowledge */
    stat &= m->cntl;
    if (stat & ST_SW) dri1_wake_up(&m->core, (unsigned)m->sw_queue);
    if (stat & ST_VBLANK0) dri1_handle_vblank(&m->core, 0);
    if (stat & ST_VBLANK1) dri1_handle_vblank(&m->core, 1);
    return true;
}
static int m_enable(void *c, unsigned pipe) { struct module *m = c; if (pipe > 1) return -EINVAL_; m->enables++; m->cntl |= pipe ? ST_VBLANK1 : ST_VBLANK0; return 0; }
static void m_disable(void *c, unsigned pipe) { struct module *m = c; m->disables++; m->cntl &= ~(pipe ? ST_VBLANK1 : ST_VBLANK0); }
static uint32_t m_counter(void *c, unsigned pipe) { struct module *m = c; return m->frame[pipe]; }

/* The CRTC: the frame counter advances, the status latches, the line raises. */
static void crtc_tick(struct sim *s)
{
    for (unsigned p = 0; p < 2; p++) mod.frame[p] = (mod.frame[p] + 1) & (mod.max ? mod.max : 0xffffffffu);
    mod.status |= ST_VBLANK0 | ST_VBLANK1;
    if (s->attached) dri1_irq_dispatch(&mod.core);
}

static void setup(unsigned crtcs, bool hw_counter, uint32_t max)
{
    memset(&sim, 0, sizeof(sim));
    memset(&mod, 0, sizeof(mod));
    sim.now = 1000000;
    sim.period = 16667;
    sim.next_vblank = sim.now + sim.period;
    sim.fire = crtc_tick;
    sim.dev = &mod.core;
    mod.max = max;
    mod.frame[0] = 100; mod.frame[1] = 5000;
    struct dri1_driver d = {&mod, "test", m_irq_enabled, m_pre, m_post, m_uninst, m_handler, m_enable, m_disable,
                            hw_counter ? m_counter : NULL};
    CHECK(dri1_init(&mod.core, &d, &platform, 0, crtcs) == 0);
}

static void test_init(void)
{
    struct dri1_device d;
    struct dri1_driver drv = {&mod, "t", NULL, NULL, NULL, NULL, m_handler, m_enable, m_disable, NULL};
    CHECK(dri1_init(&d, &drv, &platform, DRI1_SLOTS, 1) == -EINVAL_);
    CHECK(dri1_init(&d, &drv, &platform, 0, 0) == -EINVAL_);
    CHECK(dri1_init(&d, &drv, &platform, 0, DRI1_CRTCS + 1) == -EINVAL_);
    drv.irq_handler = NULL;
    CHECK(dri1_init(&d, &drv, &platform, 0, 1) == -EINVAL_);
    drv.irq_handler = m_handler;
    struct dri1_platform bad = platform; bad.wait = NULL;
    CHECK(dri1_init(&d, &drv, &bad, 0, 1) == -EINVAL_);
    CHECK(dri1_init(&d, &drv, &platform, 1, 2) == 0 && d.offdelay_ms == 5000 && !d.irq_enabled);
}

static void test_install(void)
{
    setup(2, true, 0x1fffff);
    CHECK(dri1_irq_install(&mod.core, 0) == -EINVAL_);
    CHECK(dri1_irq_install(&mod.core, 11) == 0);
    CHECK(mod.pre == 1 && mod.post == 1 && sim.attached && sim.attached_irq == 11 && mod.core.irq == 11 && mod.irq_enabled);
    CHECK(mod.core.max_vblank_count == 0x1fffff && mod.sw_queue == 0 && (mod.cntl & ST_SW));
    CHECK(dri1_irq_install(&mod.core, 11) == -EBUSY_);
    /* Not ours on the shared line: IRQ_NONE, counted. */
    CHECK(!dri1_irq_dispatch(&mod.core) && mod.core.stats.unclaimed == 1);
    mod.status = ST_SW;
    CHECK(dri1_irq_dispatch(&mod.core) && mod.core.stats.handled == 1 && sim.wakes[DRI1_CRTCS] == 1);
    /* During uninstall, after dev->irq_enabled is clear and before the
     * module masks its sources, an asserted line is still the module's. */
    mod.status = ST_SW;
    mod.core.irq_enabled = false;
    CHECK(dri1_irq_dispatch(&mod.core) && !mod.status);
    mod.core.irq_enabled = true;
    CHECK(dri1_irq_uninstall(&mod.core) == 0 && mod.uninst == 1 && !sim.attached && !mod.core.irq_enabled);
    CHECK(dri1_irq_uninstall(&mod.core) == -EINVAL_);
    CHECK(!dri1_irq_dispatch(&mod.core));
    /* request_irq failure: nothing installed. */
    setup(1, false, 0);
    sim.attach_error = -EBUSY_;
    CHECK(dri1_irq_install(&mod.core, 9) == -EBUSY_ && !mod.core.irq_enabled && !mod.irq_enabled && mod.pre == 1 &&
          mod.post == 0);
    /* postinstall failure: the line is freed again. */
    setup(1, false, 0);
    mod.post_error = -EINVAL_;
    CHECK(dri1_irq_install(&mod.core, 9) == -EINVAL_ && !mod.core.irq_enabled && !mod.irq_enabled && !sim.attached &&
          mod.core.irq == 0);
    /* A refused free_irq keeps the slot bound and says so; the module is
     * no longer entered (its uninstall masked it; upstream r128 frees
     * dev_private right after whatever drm_legacy_irq_uninstall returned). */
    setup(1, false, 0);
    CHECK(dri1_irq_install(&mod.core, 9) == 0);
    CHECK(dri1_irq_detach(&mod.core) == -EBUSY_ && sim.attached);   /* installed: uninstall first */
    sim.detach_error = -EINVAL_;
    int woke = sim.wakes[DRI1_CRTCS];
    CHECK(dri1_irq_uninstall(&mod.core) == -EBUSY_ && sim.attached && mod.core.irq == 9 && mod.core.sources_masked);
    CHECK(sim.wakes[DRI1_CRTCS] == woke + 1);   /* module queues woken also when the detach is refused */
    mod.status = ST_SW;
    uint64_t seen = mod.core.stats.interrupts;
    CHECK(!dri1_irq_dispatch(&mod.core) && mod.status == ST_SW && mod.core.stats.interrupts == seen);
    CHECK(dri1_irq_install(&mod.core, 9) == -EBUSY_ && mod.pre == 1);   /* the line is still held */
    CHECK(dri1_irq_detach(&mod.core) == -EBUSY_ && sim.attached && mod.core.irq == 9);
    sim.detach_error = 0;
    CHECK(dri1_irq_detach(&mod.core) == 0 && !sim.attached && mod.core.irq == 0);
    CHECK(dri1_irq_detach(&mod.core) == 0);
    /* A new install dispatches to the module again. */
    CHECK(dri1_irq_install(&mod.core, 9) == 0 && !mod.core.sources_masked && mod.pre == 2);
    mod.status = ST_SW;
    CHECK(dri1_irq_dispatch(&mod.core) && !mod.status);
    CHECK(dri1_irq_uninstall(&mod.core) == 0 && !sim.attached);
    /* A refused free_irq after a failed postinstall keeps the module
     * dispatched (it was never uninstalled): the caller keeps it. */
    setup(1, false, 0);
    mod.post_error = -EINVAL_;
    sim.detach_error = -EINVAL_;
    CHECK(dri1_irq_install(&mod.core, 9) == -EBUSY_ && mod.core.irq == 9 && sim.attached && !mod.core.sources_masked);
    CHECK(dri1_irq_detach(&mod.core) == -EBUSY_);
}

static void test_vblank_refcount(void)
{
    setup(2, true, 0x1fffff);
    CHECK(dri1_irq_install(&mod.core, 5) == 0);
    CHECK(dri1_vblank_get(&mod.core, 2) == -EINVAL_);
    CHECK(dri1_vblank_get(&mod.core, 0) == 0 && mod.enables == 1 && mod.core.vblank[0].enabled);
    /* drm_vblank_enable's update: the hardware counter is the baseline
     * (count advances by (cur - last) & max from last = 0). */
    CHECK(mod.core.vblank[0].count == 100 && mod.core.vblank[0].time_us == 0);
    CHECK(dri1_vblank_get(&mod.core, 0) == 0 && mod.enables == 1 && mod.core.vblank[0].refcount == 2);
    dri1_vblank_put(&mod.core, 0);
    dri1_vblank_put(&mod.core, 0);
    CHECK(mod.core.vblank[0].refcount == 0 && mod.core.vblank[0].enabled &&
          mod.core.vblank[0].off_at_us == sim.now + 5000000u);
    dri1_vblank_put(&mod.core, 0);   /* refcount 0: WARN and return */
    CHECK(mod.core.vblank[0].refcount == 0);
    /* Interrupts keep counting until the disable deadline passes. */
    sim.now += 1000000; crtc_tick(&sim);
    CHECK(mod.core.vblank[0].count == 101 && mod.core.vblank[0].enabled && mod.core.vblank[0].time_us == sim.now);
    sim.now += 4000001; crtc_tick(&sim);
    CHECK(!mod.core.vblank[0].enabled && mod.disables == 1 && mod.core.stats.offs == 1);
    /* Disabled: drm_handle_vblank does nothing (spurious after disable). */
    uint64_t before = mod.core.vblank[0].count;
    CHECK(!dri1_handle_vblank(&mod.core, 0) && mod.core.vblank[0].count == before);
    /* Re-enable: the frames missed while off are accounted from the hw counter. */
    mod.frame[0] += 40;
    CHECK(dri1_vblank_get(&mod.core, 0) == 0 && mod.core.vblank[0].count == before + 40);
    /* A get after the deadline but before an interrupt disables first, then
     * re-enables (the timer ran). */
    dri1_vblank_put(&mod.core, 0);
    sim.now += 6000000;
    CHECK(dri1_vblank_get(&mod.core, 0) == 0 && mod.disables == 2 && mod.enables == 3);
    dri1_vblank_put(&mod.core, 0);
    /* offdelay < 0: immediate disable; 0: never. */
    mod.core.offdelay_ms = -1;
    CHECK(dri1_vblank_get(&mod.core, 1) == 0);
    dri1_vblank_put(&mod.core, 1);
    CHECK(!mod.core.vblank[1].enabled);
    mod.core.offdelay_ms = 0;
    CHECK(dri1_vblank_get(&mod.core, 1) == 0);
    dri1_vblank_put(&mod.core, 1);
    CHECK(mod.core.vblank[1].enabled && !mod.core.vblank[1].off_at_us);
}

static int failing_enable(void *c, unsigned p) { (void)c; (void)p; return -EINVAL_; }

static void test_counters(void)
{
    /* Hardware counter with a 21-bit wrap (radeon dev->max_vblank_count). */
    setup(1, true, 0x1fffff);
    CHECK(dri1_irq_install(&mod.core, 5) == 0);
    mod.frame[0] = 0x1ffffe;
    CHECK(dri1_vblank_get(&mod.core, 0) == 0);
    uint64_t base = mod.core.vblank[0].count;
    sim.now += 16667; crtc_tick(&sim);   /* 0x1fffff */
    sim.now += 16667; crtc_tick(&sim);   /* wraps to 0 */
    CHECK(mod.core.vblank[0].count == base + 2 && mod.core.vblank[0].last == 0);
    /* A lost interrupt is recovered from the counter at the next one. */
    mod.frame[0] = (mod.frame[0] + 3) & 0x1fffff;
    sim.now += 16667; crtc_tick(&sim);
    CHECK(mod.core.vblank[0].count == base + 6);
    /* A redundant interrupt (counter unchanged) adds nothing. */
    mod.status |= ST_VBLANK0;
    CHECK(dri1_irq_dispatch(&mod.core) && mod.core.vblank[0].count == base + 6);
    /* No hardware counter: one per interrupt (drm_update_vblank_count's
     * in_vblank_irq default) and none on enable. */
    setup(1, false, 0);
    CHECK(dri1_irq_install(&mod.core, 5) == 0);
    CHECK(dri1_vblank_get(&mod.core, 0) == 0 && mod.core.vblank[0].count == 0);
    sim.now += 16667; crtc_tick(&sim);
    sim.now += 16667; crtc_tick(&sim);
    CHECK(dri1_vblank_count(&mod.core, 0) == 2 && mod.core.stats.vblanks[0] == 2);
    CHECK(dri1_vblank_count(&mod.core, 1) == 0);
    /* An enable failure drops the reference and reports it. */
    mod.core.driver.enable_vblank = failing_enable;
    mod.core.vblank[0].enabled = false; mod.core.vblank[0].refcount = 0;
    CHECK(dri1_vblank_get(&mod.core, 0) == -EINVAL_ && mod.core.vblank[0].refcount == 0);
}

static void test_wait_vblank(void)
{
    struct dri1_wait_vblank w;
    setup(2, true, 0x1fffff);
    w = (struct dri1_wait_vblank){DRI1_VBLANK_RELATIVE, 1, 0, 0};
    CHECK(dri1_wait_vblank(&mod.core, &w) == -EOPNOTSUPP_);   /* no IRQ installed */
    CHECK(dri1_irq_install(&mod.core, 5) == 0);
    w = (struct dri1_wait_vblank){DRI1_VBLANK_RELATIVE | DRI1_VBLANK_SIGNAL, 1, 0, 0};
    CHECK(dri1_wait_vblank(&mod.core, &w) == -EINVAL_);
    w = (struct dri1_wait_vblank){DRI1_VBLANK_RELATIVE | 0x80u, 1, 0, 0};
    CHECK(dri1_wait_vblank(&mod.core, &w) == -EINVAL_);
    w = (struct dri1_wait_vblank){DRI1_VBLANK_RELATIVE | (2u << DRI1_VBLANK_HIGH_CRTC_SHIFT), 1, 0, 0};
    CHECK(dri1_wait_vblank(&mod.core, &w) == -EINVAL_);       /* pipe 2 of 2 */
    w = (struct dri1_wait_vblank){DRI1_VBLANK_RELATIVE | DRI1_VBLANK_EVENT, 1, 0, 0};
    CHECK(dri1_wait_vblank(&mod.core, &w) == -EINVAL_ && mod.core.vblank[0].refcount == 0);
    w = (struct dri1_wait_vblank){DRI1_VBLANK_RELATIVE | DRI1_VBLANK_FLIP, 1, 0, 0};
    CHECK(dri1_wait_vblank(&mod.core, &w) == -EINVAL_);       /* FLIP is not in the accepted masks */
    /* Relative query (sequence 0): no sleep, the current count. */
    sim.waits = 0;
    w = (struct dri1_wait_vblank){DRI1_VBLANK_RELATIVE, 0, 0, 0};
    CHECK(dri1_wait_vblank(&mod.core, &w) == 0 && sim.waits == 0 && w.sequence == 100 && w.type == 0);
    /* Relative 2: sleeps over two simulated refreshes; reply = the target. */
    uint64_t t0 = sim.now;
    w = (struct dri1_wait_vblank){DRI1_VBLANK_RELATIVE, 2, 0, 0};
    CHECK(dri1_wait_vblank(&mod.core, &w) == 0);
    CHECK(w.sequence == 102 && w.type == DRI1_VBLANK_ABSOLUTE && sim.now - t0 <= 2u * 16667u + 16667u);
    CHECK(w.tval_sec == sim.now / 1000000u && w.tval_usec == sim.now % 1000000u);
    /* Absolute in the past: immediate; NEXTONMISS turns it into the next one. */
    sim.waits = 0;
    w = (struct dri1_wait_vblank){DRI1_VBLANK_ABSOLUTE, 50, 0, 0};
    CHECK(dri1_wait_vblank(&mod.core, &w) == 0 && sim.waits == 0);
    uint32_t cur = (uint32_t)dri1_vblank_count(&mod.core, 0);
    w = (struct dri1_wait_vblank){DRI1_VBLANK_ABSOLUTE | DRI1_VBLANK_NEXTONMISS, 50, 0, 0};
    CHECK(dri1_wait_vblank(&mod.core, &w) == 0 && w.sequence == cur + 1 && !(w.type & DRI1_VBLANK_NEXTONMISS));
    /* Secondary CRTC by flag and by high-crtc field. */
    w = (struct dri1_wait_vblank){DRI1_VBLANK_RELATIVE | DRI1_VBLANK_SECONDARY, 1, 0, 0};
    CHECK(dri1_wait_vblank(&mod.core, &w) == 0 && mod.core.vblank[1].enabled && w.sequence > 5000);
    w = (struct dri1_wait_vblank){DRI1_VBLANK_RELATIVE | (1u << DRI1_VBLANK_HIGH_CRTC_SHIFT), 1, 0, 0};
    CHECK(dri1_wait_vblank(&mod.core, &w) == 0 && w.sequence > 5000);
    /* No interrupts arrive: -EBUSY after 3 s, reply still filled. */
    sim.period = 0;
    t0 = sim.now;
    uint64_t timeouts = mod.core.stats.wait_timeouts;
    w = (struct dri1_wait_vblank){DRI1_VBLANK_RELATIVE, 1, 0, 0};
    CHECK(dri1_wait_vblank(&mod.core, &w) == -EBUSY_ && sim.now - t0 >= 3000000u && sim.now - t0 < 3010000u);
    CHECK(mod.core.stats.wait_timeouts == timeouts + 1 && w.sequence == (uint32_t)dri1_vblank_count(&mod.core, 0));
    CHECK(mod.core.vblank[0].refcount == 0);
    /* Interrupted: -EINTR, no reply written. */
    sim.interrupt = 1;
    w = (struct dri1_wait_vblank){DRI1_VBLANK_RELATIVE, 1, 0, 0};
    uint32_t requested;
    {
        int e = dri1_wait_vblank(&mod.core, &w);
        requested = w.sequence;
        CHECK(e == -EINTR_ && w.tval_sec == 0 && w.tval_usec == 0);
    }
    CHECK(requested == (uint32_t)dri1_vblank_count(&mod.core, 0) + 1);
    sim.interrupt = 0;
    /* Uninstall (another thread) wakes a sleeper at once: its wait ends
     * because vblank is disabled, with a reply (Linux: the condition's
     * !vblank->enabled, wait_event returns > 0). */
    sim.period = 0; sim.waits = 0; sim.uninstall_at_wait = 1; sim.uninstall_result = 1;
    t0 = sim.now;
    w = (struct dri1_wait_vblank){DRI1_VBLANK_RELATIVE, 5, 0, 0};
    CHECK(dri1_wait_vblank(&mod.core, &w) == 0 && sim.uninstall_result == 0 && sim.now == t0 && sim.waits == 1);
    CHECK(!mod.core.vblank[0].enabled && sim.wakes[0] >= 1 && !mod.core.irq_enabled);
    w = (struct dri1_wait_vblank){DRI1_VBLANK_RELATIVE, 1, 0, 0};
    CHECK(dri1_wait_vblank(&mod.core, &w) == -EOPNOTSUPP_);
}

static void test_wait_widen(void)
{
    /* widen_32_to_64 near a 32-bit wrap of the cooked counter. */
    setup(1, false, 0);
    CHECK(dri1_irq_install(&mod.core, 5) == 0);
    CHECK(dri1_vblank_get(&mod.core, 0) == 0);
    mod.core.vblank[0].count = 0xfffffffeull;
    struct dri1_wait_vblank w = {DRI1_VBLANK_ABSOLUTE, 1u, 0, 0};   /* 0x1_0000_0001 */
    CHECK(dri1_wait_vblank(&mod.core, &w) == 0 && dri1_vblank_count(&mod.core, 0) >= 0x100000001ull);
    CHECK(w.sequence == (uint32_t)dri1_vblank_count(&mod.core, 0));
    dri1_vblank_put(&mod.core, 0);
}

static uint32_t swi_target;
static bool swi_reached(void) { return mod.swi_done >= swi_target; }

static void test_wait_on(void)
{
    setup(1, false, 0);
    CHECK(dri1_irq_install(&mod.core, 5) == 0);
    /* DRM_WAIT_ON: woken by the module's handler (SW interrupt). */
    swi_target = 3; mod.swi_done = 0;
    sim.fire = NULL;   /* no vblank */
    sim.period = 0;
    /* The "GPU" finishes at the second sleep: a SW interrupt arrives. */
    sim.fire_at_wait = 2; sim.wake_queue = (unsigned)mod.sw_queue; sim.waits = 0;
    int ret = 0;
    mod.swi_done = 0;
    for (int i = 0; i < 1; i++) {
        DRI1_WAIT_ON(ret, &mod.core, (unsigned)mod.sw_queue, 3000, (sim.waits >= 2 ? (mod.swi_done = 3) : 0, swi_reached()));
    }
    CHECK(ret == 0 && mod.swi_done == 3 && sim.waits == 2);
    /* Timeout: -EBUSY after the full time, slices of 10 ms. */
    swi_target = 10; ret = 0; sim.waits = 0;
    uint64_t t0 = sim.now;
    DRI1_WAIT_ON(ret, &mod.core, (unsigned)mod.sw_queue, 100, swi_reached());
    CHECK(ret == -EBUSY_ && sim.now - t0 >= 100000u && sim.waits == 10);
    /* Interrupted. */
    sim.interrupt = 1; ret = 0;
    DRI1_WAIT_ON(ret, &mod.core, (unsigned)mod.sw_queue, 100, swi_reached());
    CHECK(ret == -EINTR_);
    sim.interrupt = 0;
    /* Queue allocation is bounded. */
    for (unsigned i = 1; i < DRI1_QUEUES; i++) CHECK(dri1_queue_init(&mod.core) == (int)i);
    CHECK(dri1_queue_init(&mod.core) == -ENOSPC_);
    CHECK(dri1_queue_sleep(&mod.core, DRI1_QUEUES, 0, 1) == -EINVAL_);
    /* Uninstall wakes every module queue. */
    int before = sim.wakes[DRI1_CRTCS + 3];
    CHECK(dri1_irq_uninstall(&mod.core) == 0 && sim.wakes[DRI1_CRTCS + 3] == before + 1);
}

int main(void)
{
    test_init();
    test_install();
    test_vblank_refcount();
    test_counters();
    test_wait_vblank();
    test_wait_widen();
    test_wait_on();
    if (failures) { printf("dri1_irq_test: %d failure(s)\n", failures); return 1; }
    printf("dri1_irq_test: install/uninstall (refused free_irq: gated member, detach retry), vblank refcount/offdelay, "
           "hw/no-hw counters, wait_vblank (relative, absolute, nextonmiss, secondary, timeout, interrupt, widen, "
           "uninstall during a wait), DRM_WAIT_ON PASS\n");
    return 0;
}
