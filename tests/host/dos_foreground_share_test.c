/* fx-dossched: production run queues/budgets/accounting, deterministic CPU.
 * The img18 device band (including the refill) is also replayed, rounded
 * from 157/204 to 160/210 permille at this model's 10 us resolution.
 * SPDX-License-Identifier: GPL-2.0-only */
#define main latency_fixture_main
#include "kernel_latency_test.c"
#undef main

static bool irqoff_measure;
static unsigned irqoff_blocks;
__attribute__((no_sanitize("coverage")))
void __sanitizer_cov_trace_pc_guard_init(uint32_t *first, uint32_t *last)
{ for (; first != last; first++) *first = 1; }
__attribute__((no_sanitize("coverage")))
void __sanitizer_cov_trace_pc_guard(uint32_t *guard)
{ (void)guard; if (irqoff_measure && !(flags & 0x200)) irqoff_blocks++; }

static bool foreground;
static struct task *sb_due;
const struct task *dosvm_task_foreground(void) { return foreground ? audio_focus : 0; }
const struct task *dosvm_task_audio_irq(void)
{
    struct task *t = sb_due;
    if (t && t->state == T_READY) sb_due = 0;
    return t;
}

static void policy_reset(void)
{
    reset(); foreground = false; sb_due = 0;
#ifndef FX_DOSSCHED_OLD
    focus_budget = FOCUS_BUDGET; share_rate = SHARE_PERMILLE;
    memset(audio_irq_history, 0, sizeof(audio_irq_history));
    audio_irq_used = audio_irq_slot = 0; audio_irq_tick = 0;
#endif
}

static void mix(const char *title, unsigned service_us, unsigned guest_ratio, bool feasible)
{
    policy_reset(); foreground = true; audio_focus = &normal;
    task_set_base(&normal, P_NORMAL, SCHED_FOREGROUND);
    task_set_share_group(&ui, true);
    hog.state = T_BLOCKED;
    rq_push(&normal); rq_push(&ui); schedule();
    uint64_t vm_us = 0, desktop_us = 0, device_us = 0;
    uint64_t guest_us = 0;
    unsigned guest_fraction = 0;
    unsigned remaining = 0, service_gap = 0, maximum_service_gap = 0;
    for (unsigned us = 0; us < 5000000; us += 10) {
        if (!(us % 1000)) {
            CHECK(!remaining); remaining = service_us;
            task_device_deadline(&hog, g_ticks ? g_ticks : 1);
            task_start(&hog);
        }
        if (g_need_resched) schedule();
        CHECK(g_current == &normal || g_current == &ui || g_current == &hog);
        if (g_current == &normal) {
            vm_us += 10;
            guest_fraction += 10 * guest_ratio;
            guest_us += guest_fraction / 1000; guest_fraction %= 1000;
        }
        else if (g_current == &ui) desktop_us += 10;
        else {
            CHECK(remaining >= 10); remaining -= 10; device_us += 10;
            if (service_gap > maximum_service_gap) maximum_service_gap = service_gap;
            service_gap = 0;
        }
        if (remaining) service_gap += 10;
        cycles += 10; cpu_account();
        if ((us + 10) % 1000 == 0) { g_ticks++; sched_tick(); }
        if (g_current == &hog && !remaining) { hog.state = T_BLOCKED; schedule(); }
    }
    unsigned off = (unsigned)((5000000 - vm_us) * 1000u / 5000000);
    CHECK(desktop_us >= 240000 && desktop_us <= 270000);
    CHECK(device_us == (uint64_t)service_us * 5000);
    CHECK(maximum_service_gap <= 1000);
    unsigned guest_of_share = (unsigned)(guest_us * 1000 / vm_us);
    CHECK(guest_of_share >= 85); /* stated minimum, per mille of VM CPU */
    if (feasible) CHECK(off < 100);
    else CHECK(service_us >= 100 && off >= service_us); /* demand alone makes <10% impossible */
    printf("fx-dossched %s service=%u us/ms VM=%llu desktop=%llu device=%llu off_cpu_pm=%u guest_of_share_pm=%u deadline_gap_us=%u target=%s PASS\n",
           title, service_us, (unsigned long long)vm_us, (unsigned long long)desktop_us,
           (unsigned long long)device_us, off, guest_of_share, maximum_service_gap,
           feasible ? "met" : "infeasible-at-observed-service-demand");
}

static void irq_dispatch(void)
{
    policy_reset(); foreground = true; audio_focus = &normal;
    task_set_share_group(&ui, true); rq_push(&ui); rq_push(&hog); rq_push(&normal);
    sb_due = &normal; schedule();
    CHECK(g_current == &normal && slice_left == 1 && !sb_due);
    /* A held/CLI IRQ cannot receive another boost without another edge. */
    schedule(); CHECK(g_current == &hog);
    sb_due = &normal; schedule(); CHECK(g_current == &normal && !sb_due);
    sb_due = &normal; schedule(); CHECK(g_current == &hog && sb_due == &normal);
    g_ticks += 10; schedule(); CHECK(g_current == &normal && !sb_due);
    /* Physical deadlines and service lock donation retain precedence. */
    policy_reset(); g_ticks = 1; task_device_deadline(&hog, g_ticks);
    sb_due = &normal; rq_push(&normal); rq_push(&hog); schedule();
    CHECK(g_current == &hog && sb_due == &normal);
    hog.state = T_BLOCKED; schedule(); CHECK(g_current == &normal && !sb_due);
    policy_reset(); task_set_inherited(&ui, SCHED_SERVICE_MIN);
    sb_due = &normal; rq_push(&normal); rq_push(&ui); schedule();
    CHECK(g_current == &ui && sb_due == &normal);
    puts("fx-dossched SB execution preference: one 1ms turn per edge, two turns/10ms, urgent device and lock owner first PASS");
}

#ifndef FX_DOSSCHED_OLD
static void irq_safe_point_budget(void)
{
    for (unsigned full = 0; full < 2; full++) {
        unsigned budget = full ? FOCUS_PERIOD : FOCUS_BUDGET;
        for (unsigned used = FOCUS_BUDGET - 1; used <= FOCUS_PERIOD; used++) {
            policy_reset(); foreground = full; audio_focus = &normal;
            task_set_base(&normal, P_NORMAL, SCHED_FOREGROUND);
            task_set_base(&hog, P_NORMAL, SCHED_FOREGROUND);
            normal.state = T_BLOCKED;
            rq_push(&hog); schedule();
            CHECK(g_current == &hog && focus_task == &normal && focus_budget == budget);
            task_start(&normal);
            /* Reproduce a peer's unexpired slice after this much focused CPU.
             * IRQ0 urgency must itself request the reschedule. */
            focus_ticks = used;
            g_need_resched = false;
            CHECK(normal.state == T_READY && hog.effective_priority == normal.effective_priority);
            CHECK(slice_left && !sb_due);
            kpreempt_point(); CHECK(g_current == &hog && !g_need_resched); /* no IRQ */
            irq_focus = &normal;
            kpreempt_hold(); kpreempt_point();
            CHECK(g_current == &hog && !g_need_resched);
            kpreempt_release(); flags = 0; kpreempt_point();
            CHECK(g_current == &hog && !g_need_resched);
            flags = 0x200; kpreempt_point();
            CHECK(g_current == (used < budget ? &normal : &hog));
            CHECK(!g_need_resched && focus_ticks == used); /* no renewed allowance */
        }
    }
    puts("fx-dossched IRQ0 safe point: foreground ticks 8/9 preempt equal peer; ordinary 8-tick/full 10-tick exhaustion, no-IRQ/IF/lock guards PASS");
}
#endif

static void irqoff_population(void)
{
    policy_reset();
#ifndef FX_DOSSCHED_OLD
    CHECK(!cpu_irqoff_bounded(CPU_IRQOFF_DEVICE_REFRESH));
#endif
    static struct task sleeping[1360];
    idle.all_next = sleeping;
    for (unsigned i = 0; i < 1360; i++)
        sleeping[i] = (struct task){.id = i + 100, .prio = P_DEVICE, .state = T_BLOCKED,
            .all_next = i + 1 < 1360 ? &sleeping[i + 1] : 0};
    device_cpu_refresh = true; rq_push(&normal);
    irqoff_blocks = 0; irqoff_measure = true; schedule(); irqoff_measure = false;
    printf("fx-dossched IRQ-off schedule work: executed_blocks=%u bound=16384 sleeping=1360\n", irqoff_blocks);
    CHECK(irqoff_blocks > 0 && irqoff_blocks <= 16384);
    for (unsigned i = 0; i < 1360; i++) CHECK(!sleeping[i].priority_valid);
    /* A sleeping consumer is refreshed before its eventual enqueue. */
    task_start(&sleeping[900]); CHECK(sleeping[900].priority_valid);
    CHECK(g_current == &normal);
    puts("fx-dossched IRQ-off population: 1360 sleeping service tasks untouched, wake refresh retained PASS");
}

int main(int argc, char **argv)
{
#ifndef FX_DOSSCHED_OLD
    if (argc == 2 && !strcmp(argv[1], "--safe-point")) { irq_safe_point_budget(); return 0; }
    irq_safe_point_budget();
#endif
    if (argc == 2 && !strcmp(argv[1], "--irqoff")) { irqoff_population(); return 0; }
    if (argc == 2 && !strcmp(argv[1], "--audio")) { irq_dispatch(); return 0; }
    mix("Duke-capacity", 20, 857, true);
    mix("Warcraft-capacity", 20, 338, true);
    mix("img18-Duke-device-band", 160, 857, false);
    mix("img18-Warcraft-device-band", 210, 338, false);
    irq_dispatch(); irqoff_population();
    return 0;
}
