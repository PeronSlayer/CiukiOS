/* F1 registry evidence, using the production registry and chain algorithm.
 * Research: https://www.kernel.org/doc/html/v6.12/core-api/genericirq.html
 * The live chain API unmasks its first participant's physical PIC line. To
 * exercise it without asserting hardware, compile the SAME registry.c in
 * this TU with private state and fake PIC/work/register boundaries (as in
 * kernel_sync_test.c). No second chain implementation or live-handler swap.
 * A free live PCI IRQ is exclusively reserved and kept physically masked.
 * Invoke the handler published to the fake dispatcher with a synthesized
 * vector=0x20+irq frame under irq_save; count synthetic EOI after return,
 * then drain its continuation with IF=1. Never call trap_dispatch: doing so
 * would send a physical EOI for an interrupt that never occurred.
 *
 * fx-irqchain (docs/design/irq-continuations.md): the chain's continuation
 * and its detach report are latches (work.h kwork_latch_raise), no longer
 * work-ring entries. The work boundary of the fixture is therefore a model
 * of core/work.c's latch (raised bit, FIFO through the latch's own link, bit
 * cleared before the callback). deferred_fixture then makes a pass that
 * cannot finish in the interrupt (a member's virtual cost over the aggregate
 * budget) twice: on that model, and with core/work.c's own latch while the
 * production work ring holds KWORK_CAPACITY entries, so the device worker
 * itself runs the shadow chain's continuation. That is the state in which
 * the continuation used to be refused and the line quarantined.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/arch.h>
#include <ciuki/registry.h>
#include <ciuki/work.h>
#include <ciuki/timing.h>
#include <ciuki/irq_budget.h>
#include <ciuki/init.h>
#include <ciuki/probe.h>
#include <ciuki/boot_buffers.h>
#include <ciuki/task.h>
#include <ciuki/sync.h>

static struct {
    irq_handler_t handlers[16];
    bool masked[16];
    unsigned masks, unmasks, eois, writes, calls_a, calls_b;
    bool asserted, failed, eoi_pending;
    char conflict[160];
    /* fx-irqchain: the latch model's counters and the deferred-pass case
     * (members c and d). late_us is the virtual time the members of the
     * current pass have taken; slow_us is what member c adds to it. */
    unsigned latched, folded, latch_turns;
    unsigned calls_c, calls_d, slow_us, late_us, budget_logs;
    unsigned thread_calls_d, fill_seen, fill_at_resume;
    bool production, resumed_on_worker;
} fixture_pic;
static struct ciuki_boot_info fixture_boot;
static void fixture_outb(uint16_t p, uint8_t v) { (void)p; (void)v; fixture_pic.writes++; }
static void fixture_outl(uint16_t p, uint32_t v) { (void)p; (void)v; fixture_pic.writes++; }
static uint32_t fixture_inl(uint16_t p) { (void)p; return UINT32_MAX; }
static uint16_t fixture_inw(uint16_t p) { (void)p; return UINT16_MAX; }
static void fixture_outw(uint16_t p, uint16_t v) { (void)p; (void)v; fixture_pic.writes++; }
static void fixture_mask(unsigned irq) { fixture_pic.masked[irq] = true; fixture_pic.masks++; }
static void fixture_unmask(unsigned irq)
{
    if (fixture_pic.eoi_pending) fixture_pic.failed = true;
    fixture_pic.masked[irq] = false; fixture_pic.unmasks++;
}
static void fixture_handler(unsigned irq, irq_handler_t h) { fixture_pic.handlers[irq] = h; }
static void fixture_log(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    kvsnprintf(fixture_pic.conflict, sizeof(fixture_pic.conflict), fmt, ap);
    va_end(ap);
    if (!strncmp(fixture_pic.conflict, "[irq] budget exceeded ", 22)) fixture_pic.budget_logs++;
}
static int fixture_work_init(void) { return 0; }
/* The latch boundary (above). In the production mode the raise is
 * core/work.c's: this function is defined before the name is substituted. */
static struct kwork_latch *fixture_latch_head, **fixture_latch_tail = &fixture_latch_head;
static void fixture_latch_raise(struct kwork_latch *latch)
{
    if (fixture_pic.production) { kwork_latch_raise(latch); return; }
    uint32_t f = irq_save();
    if (latch->raised) fixture_pic.folded++;
    else {
        latch->raised = true;
        latch->next = 0;
        *fixture_latch_tail = latch;
        fixture_latch_tail = &latch->next;
        fixture_pic.latched++;
    }
    irq_restore(f);
}
/* The chain's continuation yields between members: on the device worker
 * (production mode) that is kwork_yield, in the probe's own thread a plain
 * yield. */
static void fixture_yield(void)
{
    if (kwork_current && kwork_current()) kwork_yield();
    else task_yield();
}
static void fixture_seed(void) { }
/* Virtual member cost on top of the measured time (irq_budget.c). */
static struct irq_elapsed fixture_elapsed(struct irq_stamp start)
{
    struct irq_elapsed e = irq_budget_elapsed(start);
    e.us += fixture_pic.late_us;
    e.work_us += fixture_pic.late_us;
    return e;
}

/* Namespace the fixture, including static symbols for host inclusion. */
#define res fixture_res
#define nres fixture_nres
#define inventory_generation fixture_inventory_generation
#define inventory_truncated fixture_inventory_truncated
#define idle_proven fixture_idle_proven
#define takeover_owner fixture_takeover_owner
#define res_owner fixture_res_owner
#define takeover_revision fixture_takeover_revision
#define counters fixture_counters
#define pci fixture_pci
#define npci fixture_npci
#define irq_claim_attached fixture_irq_claim_attached
#define irq_quarantine_claim fixture_irq_quarantine_claim
#define irq_line_accepts_peer fixture_irq_line_accepts_peer
#define overlaps fixture_overlaps
#define matches fixture_matches
#define claim fixture_claim
#define pci_read fixture_pci_read
#define pci_scan fixture_pci_scan
#define dma_init fixture_dma_init
#define irq_member fixture_irq_member
#define irq_chain fixture_irq_chain
#define chains fixture_chains
#define same_owner fixture_same_owner
#define chain_mask fixture_chain_mask
#define chain_threads_pending fixture_chain_threads_pending
#define chain_thread_rearm fixture_chain_thread_rearm
#define irq_chain_thread_hold fixture_irq_chain_thread_hold
#define irq_chain_thread_complete fixture_irq_chain_thread_complete
#define chain_detach fixture_chain_detach
#define chain_detached_report fixture_chain_detached_report
#define chain_quarantine fixture_chain_quarantine
#define chain_service fixture_chain_service
#define chain_finish fixture_chain_finish
#define chain_resume fixture_chain_resume
#define chain_irq fixture_chain_irq
#define chain_latch fixture_chain_latch
#define detach_latch fixture_detach_latch
#define registry_init fixture_registry_init
#define registry_valid fixture_registry_valid
#define registry_claim fixture_registry_claim
#define registry_discover fixture_registry_discover
#define registry_claim_reserved fixture_registry_claim_reserved
#define registry_activate fixture_registry_activate
#define registry_mmio_partition fixture_registry_mmio_partition
#define registry_quarantine fixture_registry_quarantine
#define registry_offer_takeover fixture_registry_offer_takeover
#define registry_quiesce fixture_registry_quiesce
#define release_failure fixture_release_failure
#define quiesce_failure fixture_quiesce_failure
#define registry_check_leaks fixture_registry_check_leaks
#define registry_release fixture_registry_release
#define registry_snapshot fixture_registry_snapshot
#define registry_inventory fixture_registry_inventory
#define registry_generation fixture_registry_generation
#define registry_smi_snapshot fixture_registry_smi_snapshot
#define registry_count fixture_registry_count
#define registry_get fixture_registry_get
#define pci_count fixture_pci_count
#define pci_get fixture_pci_get
#define pci_inventory_complete fixture_pci_inventory_complete
#define irq_chain_add fixture_irq_chain_add
#define irq_chain_remove fixture_irq_chain_remove
#define irq_chain_pending fixture_irq_chain_pending
#define irq_chain_resolve_pending fixture_irq_chain_resolve_pending
#define irq_chain_snapshot fixture_irq_chain_snapshot
#define irq_chain_references fixture_irq_chain_references
#define irq_chain_spurious fixture_irq_chain_spurious
#define outb fixture_outb
#define outl fixture_outl
#define inl fixture_inl
#define cpu_inw fixture_inw
#define cpu_outw fixture_outw
/* fx-gpuplat rounds 5-6: BAR sizing at enumeration (registry.c pci_size_bars
 * and its helpers, pci_bar_bytes/pci_bar_flags). */
#define pci_bar_size fixture_pci_bar_size
#define pci_bar_flag fixture_pci_bar_flag
#define pci_bars_sized fixture_pci_bars_sized
#define pci_roms_sized fixture_pci_roms_sized
#define pci_index fixture_pci_index
#define pci_bar_bytes fixture_pci_bar_bytes
#define pci_bar_flags fixture_pci_bar_flags
#define pci_write fixture_pci_write
#define pci_write16 fixture_pci_write16
#define bar_size fixture_bar_size
#define decode_bar fixture_decode_bar
#define pci_read_base fixture_pci_read_base
#define non_compliant_bars fixture_non_compliant_bars
#define pci_size_bars fixture_pci_size_bars
#define pic_mask fixture_mask
#define pic_unmask fixture_unmask
#define irq_set_handler fixture_handler
#define klog fixture_log
#define kwork_init fixture_work_init
#define kwork_latch_raise fixture_latch_raise
#define kwork_yield fixture_yield
#define irq_budget_elapsed fixture_elapsed
#define g_boot fixture_boot
#define stackprot_init fixture_seed
#define registry_buffers_reserve fixture_buffers_reserve
#include "../core/registry.c"
#undef registry_buffers_reserve
int registry_fixture_buffers_reserve(void) { return fixture_buffers_reserve(); }
#undef res
#undef nres
#undef inventory_generation
#undef inventory_truncated
#undef idle_proven
#undef takeover_owner
#undef res_owner
#undef takeover_revision
#undef counters
#undef pci
#undef npci
#undef irq_claim_attached
#undef irq_quarantine_claim
#undef irq_line_accepts_peer
#undef overlaps
#undef matches
#undef claim
#undef pci_read
#undef pci_scan
#undef dma_init
#undef irq_member
#undef irq_chain
#undef chains
#undef same_owner
#undef chain_mask
#undef chain_threads_pending
#undef chain_thread_rearm
#undef irq_chain_thread_hold
#undef irq_chain_thread_complete
#undef chain_detach
#undef chain_detached_report
#undef chain_quarantine
#undef chain_service
#undef chain_finish
#undef chain_resume
#undef chain_irq
#undef chain_latch
#undef detach_latch
#undef registry_init
#undef registry_valid
#undef registry_claim
#undef registry_discover
#undef registry_claim_reserved
#undef registry_activate
#undef registry_mmio_partition
#undef registry_quarantine
#undef registry_offer_takeover
#undef registry_quiesce
#undef release_failure
#undef quiesce_failure
#undef registry_check_leaks
#undef registry_release
#undef registry_snapshot
#undef registry_inventory
#undef registry_generation
#undef registry_smi_snapshot
#undef registry_count
#undef registry_get
#undef pci_count
#undef pci_get
#undef pci_inventory_complete
#undef irq_chain_add
#undef irq_chain_remove
#undef irq_chain_pending
#undef irq_chain_resolve_pending
#undef irq_chain_snapshot
#undef irq_chain_references
#undef irq_chain_spurious
#undef outb
#undef outl
#undef inl
#undef cpu_inw
#undef cpu_outw
#undef pci_bar_size
#undef pci_bar_flag
#undef pci_bars_sized
#undef pci_roms_sized
#undef pci_index
#undef pci_bar_bytes
#undef pci_bar_flags
#undef pci_write
#undef pci_write16
#undef bar_size
#undef decode_bar
#undef pci_read_base
#undef non_compliant_bars
#undef pci_size_bars
#undef pic_mask
#undef pic_unmask
#undef irq_set_handler
#undef klog
#undef kwork_init
#undef kwork_latch_raise
#undef kwork_yield
#undef irq_budget_elapsed
#undef g_boot
#undef stackprot_init

static void *scratch_buffer;
static unsigned scratch_allocated, scratch_freed;
static bool probe_idle(int h, gen_t generation)
{
    const struct resource *r = registry_get((unsigned)h);
    if (!r || r->generation != generation || r->state != RS_QUIESCING) return false;
    if (scratch_buffer) {
        kfree(scratch_buffer);
        scratch_buffer = 0;
        scratch_freed++;
    }
    return true;
}
static bool probe_busy(int h, gen_t generation) { (void)h; (void)generation; return false; }

static bool fixture_a(unsigned irq, const char *owner)
{
    if (((read_eflags() & 0x200) && !fixture_pic.masked[irq]) ||
        strncmp(owner, "fixture-a", 10)) fixture_pic.failed = true;
    fixture_pic.calls_a++;
    return fixture_pic.asserted;
}
static bool fixture_b(unsigned irq, const char *owner)
{
    if (((read_eflags() & 0x200) && !fixture_pic.masked[irq]) ||
        strncmp(owner, "fixture-b", 10)) fixture_pic.failed = true;
    fixture_pic.calls_b++;
    return fixture_pic.asserted;
}
static bool fixture_c(unsigned irq, const char *owner)
{
    if (((read_eflags() & 0x200) && !fixture_pic.masked[irq]) ||
        strncmp(owner, "fixture-c", 10)) fixture_pic.failed = true;
    fixture_pic.calls_c++;
    fixture_pic.late_us += fixture_pic.slow_us;
    return fixture_pic.asserted;
}
static bool fixture_d(unsigned irq, const char *owner)
{
    bool thread = (read_eflags() & 0x200) != 0;
    if ((thread && !fixture_pic.masked[irq]) || strncmp(owner, "fixture-d", 10)) fixture_pic.failed = true;
    fixture_pic.calls_d++;
    if (thread) {                       /* the continuation, after EOI */
        if (fixture_pic.eoi_pending) fixture_pic.failed = true;
        fixture_pic.thread_calls_d++;
        fixture_pic.resumed_on_worker = kwork_current && kwork_current();
        fixture_pic.fill_at_resume = fixture_pic.fill_seen;
    }
    return fixture_pic.asserted;
}
static void fixture_fill(void *arg) { (void)arg; fixture_pic.fill_seen++; }
/* The fixture's worker turn(s): every raised latch of the model, oldest
 * first, the bit cleared before its callback as core/work.c does. */
static void fixture_drain(void)
{
    for (;;) {
        uint32_t f = irq_save();
        struct kwork_latch *latch = fixture_latch_head;
        if (latch) {
            fixture_latch_head = latch->next;
            if (!fixture_latch_head) fixture_latch_tail = &fixture_latch_head;
            latch->next = 0;
            latch->raised = false;
        }
        irq_restore(f);
        if (!latch) return;
        fixture_pic.latch_turns++;
        latch->fn(latch->arg);
    }
}
static bool fixture_pass(unsigned irq)
{
    if (!fixture_pic.handlers[irq] || fixture_pic.masked[irq]) return false;
    struct trap_frame tf = { .vector = 0x20 + irq, .cs = SEL_KCODE };
    uint32_t f = irq_save();
    fixture_pic.eoi_pending = true;
    fixture_pic.handlers[irq](&tf);
    struct irq_chain_stats s;
    fixture_irq_chain_snapshot(irq, &s);
    bool mask_ok = fixture_pic.masked[irq] == (s.deferred || s.quarantined);
    fixture_pic.eois++;               /* dispatcher epilogue, no physical EOI */
    fixture_pic.eoi_pending = false;
    irq_restore(f);
    fixture_drain();
    return mask_ok && !fixture_pic.failed;
}
static bool fixture_idle(int h, gen_t generation)
{
    return fixture_registry_get((unsigned)h)->generation == generation;
}
static bool fixture_release(int h)
{
    gen_t generation = fixture_registry_get((unsigned)h)->generation;
    return !fixture_registry_quiesce(h, generation, fixture_idle) &&
           !fixture_registry_release(h, generation);
}

/* fx-irqchain: one pass that cannot finish in the interrupt. Member c's
 * virtual cost exceeds the aggregate budget, so the pass stops before
 * member d, masks the line and raises the line's latch; the continuation
 * runs d in thread context with the line still masked, reports the budget
 * and unmasks once, after EOI. In the production mode the work ring is
 * filled first (IF=1: the kernel is not preemptible, so the worker cannot
 * take an entry before this thread sleeps) and the continuation is run by
 * the device worker. */
struct deferred_result {
    unsigned ring, entries, first, ran;
    bool held, resumed, worker, drained;
};
static bool deferred_pass(unsigned irq, bool production, struct deferred_result *r)
{
    struct irq_chain_stats s;
    struct kwork_stats w;
    unsigned c0 = fixture_pic.calls_c, d0 = fixture_pic.calls_d, t0 = fixture_pic.thread_calls_d;
    unsigned m0 = fixture_pic.masks, u0 = fixture_pic.unmasks, b0 = fixture_pic.budget_logs;
    unsigned fill0 = fixture_pic.fill_seen;
    memset(r, 0, sizeof(*r));
    if (!fixture_pic.handlers[irq] || fixture_pic.masked[irq]) return false;
    fixture_irq_chain_snapshot(irq, &s);
    uint64_t violations = s.budget_violations, handled = s.handled;
    if (production)
        for (unsigned i = 1; i <= KWORK_CAPACITY; i++) {
            kwork_snapshot(&w);
            if (w.pending >= KWORK_CAPACITY) break;     /* never ask for a 65th: nothing is refused or counted lost */
            if (kwork_queue(fixture_fill, (void *)(uintptr_t)i)) r->entries++;
        }
    struct trap_frame tf = { .vector = 0x20 + irq, .cs = SEL_KCODE };
    fixture_pic.asserted = true;
    fixture_pic.late_us = 0;
    fixture_pic.slow_us = 2 * CRIT_BUDGET_US;
    uint32_t f = irq_save();
    kwork_snapshot(&w);
    r->ring = w.pending;
    fixture_pic.production = production;
    fixture_pic.eoi_pending = true;
    fixture_pic.handlers[irq](&tf);
    fixture_irq_chain_snapshot(irq, &s);
    r->held = s.deferred && !s.quarantined && fixture_pic.masked[irq] && fixture_chain_latch[irq].raised &&
              fixture_pic.calls_c == c0 + 1 && fixture_pic.calls_d == d0 && fixture_pic.masks == m0 + 1;
    fixture_pic.handlers[irq](&tf);   /* a dispatch the PIC had already latched: returns at once, no second mask */
    r->held = r->held && fixture_pic.calls_c == c0 + 1 && fixture_pic.calls_d == d0 && fixture_pic.masks == m0 + 1;
    fixture_pic.eoi_pending = false;  /* dispatcher epilogue, no physical EOI */
    irq_restore(f);
    if (!production) fixture_drain();
    else {
        uint64_t until = deadline_after_ms(2000);
        for (;;) {
            fixture_irq_chain_snapshot(irq, &s);
            if ((!s.deferred && fixture_pic.fill_seen == fill0 + r->entries) || deadline_passed(until)) break;
            task_sleep_ms(1);
        }
    }
    fixture_pic.production = false;
    fixture_pic.slow_us = fixture_pic.late_us = 0;
    fixture_irq_chain_snapshot(irq, &s);
    r->first = fixture_pic.fill_at_resume - fill0;
    r->ran = fixture_pic.fill_seen - fill0;
    r->worker = fixture_pic.resumed_on_worker;
    r->drained = r->ran == r->entries;
    r->resumed = !s.deferred && !s.quarantined && !fixture_pic.masked[irq] && !fixture_chain_latch[irq].raised &&
                 fixture_pic.calls_c == c0 + 1 && fixture_pic.calls_d == d0 + 1 &&
                 fixture_pic.thread_calls_d == t0 + 1 && fixture_pic.unmasks == u0 + 1 &&
                 fixture_pic.masks == m0 + 1 && fixture_pic.budget_logs == b0 + 1 &&
                 s.budget_violations == violations + 1 && s.handled == handled + 1 && s.participants == 2;
    return r->held && r->resumed && !fixture_pic.failed;
}
/* The shadow line is an index of the fixture's private chain state: no PIC
 * or device is behind it (physical_unmasks=0, device_writes=0 above). */
static bool deferred_fixture(unsigned irq)
{
    int c = fixture_registry_claim(RES_IRQ, irq, irq + 1, "fixture-c", true);
    int d = fixture_registry_claim(RES_IRQ, irq, irq + 1, "fixture-d", true);
    if (c < 0 || d < 0) return false;
    bool ok = !fixture_registry_activate(c, fixture_registry_get((unsigned)c)->generation);
    ok = !fixture_registry_activate(d, fixture_registry_get((unsigned)d)->generation) && ok;
    ok = !fixture_irq_chain_add(irq, fixture_c, "fixture-c") && ok;
    ok = !fixture_irq_chain_add(irq, fixture_d, "fixture-d") && ok;
    struct deferred_result model, full;
    struct irq_chain_stats s;
    unsigned c0 = fixture_pic.calls_c, d0 = fixture_pic.calls_d;
    bool first = deferred_pass(irq, false, &model);
    fixture_irq_chain_snapshot(irq, &s);
    first = first && !model.worker && !model.first;
    rec_emit("registry", "DATA", "case=deferred_irq irq=%u latch=model budget_us=%u callbacks_c=%u callbacks_d=%u held=%u resumed=%u quarantined=%u ok=%u",
             irq, 2 * CRIT_BUDGET_US, fixture_pic.calls_c - c0, fixture_pic.calls_d - d0, model.held, model.resumed,
             s.quarantined, first);
    /* New members for the second pass: member c's budget strikes start again. */
    ok = !fixture_irq_chain_remove(irq, fixture_c, "fixture-c") && ok;
    ok = !fixture_irq_chain_remove(irq, fixture_d, "fixture-d") && ok;
    ok = !fixture_irq_chain_add(irq, fixture_c, "fixture-c") && ok;
    ok = !fixture_irq_chain_add(irq, fixture_d, "fixture-d") && ok;
    bool second = deferred_pass(irq, true, &full);
    fixture_irq_chain_snapshot(irq, &s);
    second = second && full.ring == KWORK_CAPACITY && full.first <= 1 && full.worker && full.drained;
    /* entries: what the probe added to reach a full ring (64 unless another
     * producer's entry was pending at that instant). */
    rec_emit("registry", "DATA", "case=deferred_irq_ring_full irq=%u latch=production ring=%u capacity=%u entries=%u entries_first=%u entries_run=%u worker=%u held=%u resumed=%u quarantined=%u ok=%u",
             irq, full.ring, KWORK_CAPACITY, full.entries, full.first, full.ran, full.worker, full.held, full.resumed,
             s.quarantined, second);
    ok = !fixture_irq_chain_remove(irq, fixture_c, "fixture-c") && ok;
    ok = !fixture_irq_chain_remove(irq, fixture_d, "fixture-d") && ok;
    ok = fixture_release(c) && ok;
    ok = fixture_release(d) && ok;
    return ok && first && second && !fixture_pic.writes && !fixture_pic.failed;
}

static int free_irq(void)
{
    static const unsigned candidates[] = { 11, 10, 9, 5 };
    for (unsigned n = 0; n < ARRAY_SIZE(candidates); n++) {
        unsigned irq = candidates[n];
        bool used = false;
        for (unsigned i = 0; i < registry_count(); i++) {
            const struct resource *r = registry_get(i);
            if (r->type == RES_IRQ && r->state != RS_RELEASED && r->start == irq) used = true;
        }
        for (unsigned i = 0; i < pci_count(); i++) {
            const struct pci_func *p = pci_get(i);
            if (p->irq_pin && p->irq_line == irq) used = true;
        }
        if (!used) return (int)irq;
    }
    return -ENOSPC;
}

static bool shared_fixture(void)
{
    int irq = free_irq();
    if (irq < 0) {
        rec_emit("registry", "DATA", "case=shared_irq error=%d reason=no_unused_line", irq);
        return false;
    }
    int live = registry_claim(RES_IRQ, (unsigned)irq, (unsigned)irq + 1, "registry-fixture", false);
    if (live < 0) return false;
    gen_t live_gen = registry_get((unsigned)live)->generation;
    bool ok = !registry_activate(live, live_gen);
    pic_mask((unsigned)irq);          /* this fixture NEVER physically unmasks */
    memset(&fixture_pic, 0, sizeof(fixture_pic));
    for (unsigned i = 0; i < 16; i++) fixture_pic.masked[i] = true;
    int a = fixture_registry_claim(RES_IRQ, (unsigned)irq, (unsigned)irq + 1, "fixture-a", true);
    int b = fixture_registry_claim(RES_IRQ, (unsigned)irq, (unsigned)irq + 1, "fixture-b", true);
    if (a < 0 || b < 0) ok = false;
    else {
        ok = !fixture_registry_activate(a, fixture_registry_get((unsigned)a)->generation) && ok;
        ok = !fixture_registry_activate(b, fixture_registry_get((unsigned)b)->generation) && ok;
        ok = !fixture_irq_chain_add((unsigned)irq, fixture_a, "fixture-a") && ok;
        ok = !fixture_irq_chain_add((unsigned)irq, fixture_b, "fixture-b") && ok;
        fixture_pic.asserted = true;
        ok = fixture_pass((unsigned)irq) && ok;
        ok = fixture_pic.calls_a == 1 && fixture_pic.calls_b == 1 && ok;
        /* Remove the stopped participant after a complete shared pass. The
         * host budget fixture separately covers removal during deferral. */
        struct trap_frame tf = { .vector = 0x20 + (unsigned)irq, .cs = SEL_KCODE };
        uint32_t f = irq_save();
        if (fixture_pic.handlers[irq]) fixture_pic.handlers[irq](&tf);
        else ok = false;
        fixture_pic.eois++;
        irq_restore(f);
        ok = !fixture_irq_chain_remove((unsigned)irq, fixture_a, "fixture-a") && ok;
        ok = fixture_release(a) && ok;
        fixture_drain();
        ok = fixture_pass((unsigned)irq) && ok;
        ok = fixture_pic.calls_a == 2 && fixture_pic.calls_b == 3 && ok;
        fixture_pic.asserted = false;
        for (unsigned i = 0; i < IRQ_CHAIN_STUCK_PASSES; i++) {
            if (!fixture_pass((unsigned)irq)) { ok = false; break; }
            if (!(i % 32)) task_yield();
        }
        struct irq_chain_stats s;
        fixture_irq_chain_snapshot((unsigned)irq, &s);
        ok = s.quarantined && s.unclaimed == IRQ_CHAIN_STUCK_PASSES && s.passes == 1003 &&
             s.participants == 0 && s.quarantines == 1 && fixture_pic.masked[irq] &&
             fixture_registry_get((unsigned)b)->state == RS_QUARANTINED && !fixture_pic.writes && ok;
        rec_emit("registry", "DATA", "case=shared_irq irq=%u boundary=production_shadow frame=synthetic physical_unmasks=0 device_writes=%u callbacks_a=%u callbacks_b=%u",
                 (unsigned)irq, fixture_pic.writes, fixture_pic.calls_a, fixture_pic.calls_b);
        rec_emit("registry", "DATA", "case=stuck_irq owner=fixture-b generation=%u passes=%llu unclaimed=%llu quarantined=%u eois=%u removed_a=1 masked=%u ok=%u",
                 fixture_registry_get((unsigned)b)->generation, s.passes, s.unclaimed, s.quarantined,
                 fixture_pic.eois, fixture_pic.masked[irq], ok);
        ok = fixture_irq_chain_remove((unsigned)irq, fixture_b, "fixture-b") == -ENOENT && ok; /* detached by the quarantine */
        ok = deferred_fixture((unsigned)irq == 10 ? 11u : 10u) && ok;   /* another shadow line: this one is quarantined */
    }
    ok = !registry_quiesce(live, live_gen, probe_idle) && ok;
    ok = !registry_release(live, live_gen) && ok;
    return ok;
}

int probe_registry(void)
{
    if (!fixture_res) return -ENOMEM;
    rec_emit("registry", "BEGIN", 0);
    struct registry_stats before, after;
    registry_snapshot(&before);
    bool ok = true;
    gen_t last = 0;
    unsigned writes = 0, cycles = 0;
    for (; cycles < 100; cycles++) {
        int h = registry_claim(RES_PORT, 0xE00, 0xE10, "registry-scratch", false);
        if (h < 0) { ok = false; break; }
        gen_t generation = registry_get((unsigned)h)->generation;
        scratch_buffer = kzalloc(64);
        if (!scratch_buffer) {
            registry_quarantine(h, generation);
            ok = false;
            break;
        }
        scratch_allocated++;
        ok = generation > last && !registry_activate(h, generation) && ok;
        int conflict = registry_claim(RES_PORT, 0xE08, 0xE10, "registry-conflict", false);
        int unknown = registry_claim(RES_PORT, 0xE00, 0xE00, "registry-unknown", false);
        int stale = registry_activate(h, last);
        /* A device write is allowed ONLY for an accepted request. No port
         * I/O occurs in this scratch fixture, including successful cycles. */
        if (conflict >= 0 || unknown >= 0 || !stale) writes++;
        ok = conflict == -EINVAL && unknown == -EINVAL && stale == -EINVAL && ok;
        if (!cycles || cycles == 99)
            rec_emit("registry", "DATA", "case=cycle cycle=%u owner=registry-scratch other_owner=registry-conflict generation=%u stale_generation=%u conflict=%d unknown=%d stale=%d device_writes=%u",
                     cycles + 1, generation, last, conflict, unknown, stale, writes);
        if (!cycles) {
            rec_emit("registry", "DATA", "case=unknown_size owner=registry-unknown other_owner=registry-scratch error=%d device_writes=%u",
                     unknown, writes);
            rec_emit("registry", "DATA", "case=stale owner=registry-stale other_owner=registry-scratch generation=%u supplied=%u error=%d device_writes=%u",
                     generation, last, stale, writes);
        }
        ok = !registry_quiesce(h, generation, probe_idle) && ok;
        ok = !registry_release(h, generation) && ok;
        last = generation;
    }
    registry_snapshot(&after);
    ok = cycles == 100 && !writes && before.live == after.live &&
         after.claims - before.claims == 100 && after.releases - before.releases == 100 &&
         scratch_allocated == 100 && scratch_freed == 100 && !scratch_buffer && ok;
    rec_emit("registry", "DATA", "case=ledger cycles=%u live_before=%u live_after=%u claims=%llu releases=%llu device_writes=%u mappings=0 buffers=0 ok=%u",
             cycles, before.live, after.live, after.claims - before.claims, after.releases - before.releases, writes, ok);
    rec_emit("registry", "DATA", "case=resources buffers_allocated=%u buffers_freed=%u mappings=0 callbacks_pending=0 states=claimed,active,quiescing,released",
             scratch_allocated, scratch_freed);
    int h = registry_claim(RES_PORT, 0xE00, 0xE10, "registry-quarantine", false);
    bool held = false;
    if (h < 0) ok = false;
    else {
        gen_t generation = registry_get((unsigned)h)->generation;
        int active = registry_activate(h, generation);
        int idle = registry_quiesce(h, generation, probe_busy);
        int release = registry_release(h, generation);
        int retry = registry_claim(RES_PORT, 0xE00, 0xE10, "registry-retry", false);
        held = !active && idle == -EFAULT && release == -EINVAL && retry == -EINVAL &&
               registry_get((unsigned)h)->state == RS_QUARANTINED;
        rec_emit("registry", "DATA", "case=quarantine owner=registry-quarantine other_owner=registry-retry generation=%u idle=%d release=%d retry=%d retained=%u device_writes=0",
                 generation, idle, release, retry, held);
        ok = held && ok;
    }
    bool shared = shared_fixture();
    ok = shared && ok;
    if (registry_check_leaks("registry-scratch") || registry_check_leaks("registry-fixture")) ok=false;
    rec_emit("registry", "DATA", "group=registry cycles=%u claim_delta=%d mapping_delta=0 buffer_delta=%d conflict_writes=%u stale_writes=%u unknown_size_writes=%u",
             cycles, (int)after.live - (int)before.live, (int)scratch_allocated - (int)scratch_freed,
             writes, writes, writes);
    rec_emit("registry", "DATA", "group=registry quarantine_retained=%u second_claim_refused=%u irq_owner_errors=%u",
             held, held, !shared);
    rec_emit("registry", "DATA", "group=metadata subcase=lifecycle owner=registry-scratch generation=%u errors=%u gate=registry timing_domain=%s",
             last, !ok, (g_boot.flags & CBI_F_SMBIOS_QEMU) ? "icount" : "hardware");
    rec_emit("registry", "END", "status=%s reason=%s", ok ? "PASS" : "FAIL", ok ? "lifecycle" : "registry_contract");
    return ok ? 0 : 1;
}
CIUKI_F1_PROBE("registry", probe_registry);
