/* fx-claude-exitcost (T23 img25 BOOT.LOG, Duke Nukem 3D gen=5602: lean=0
 * fast=0 in every window, every exit on the 15 us ordinary tail): the
 * lean/trap-entry route ledger names the refusing predicate; the V86
 * redirection bitmap follows the PIC bases without a rebuild per return;
 * the periodic services run once per host tick on the ordinary tail; the
 * worker-to-VM map is one cache line. Production monitor, fake transport.
 * Included by dosvm_test.c. SPDX-License-Identifier: GPL-2.0-only */
/* Exact ledger semantics (dosvm_internal.h): the exit is one candidate
 * (checks + 1). lean_retires: an entry refusal the lean route then retires
 * (an STI/MOV SS shadow ends at dosvm_trap's first step) commits no
 * reason. Otherwise exactly one reason is committed: `why`, or any single
 * one when why == DOSVM_LEAN_REFUSALS (the last refusal of the exit). */
static void exitcost2_refused(struct dosvm *v, unsigned why, bool entry, bool lean_retires)
{
    struct dosvm_pm_flags_count before = v->perf.pm_flags;
    unsigned lean = v->perf.lean_exits, fast = v->perf.fast_exits;
    if (entry) CHECK(!step_entry(v)); else step(v, 13, 0);
    CHECK(!left);
    CHECK(v->perf.lean_exits == lean + (lean_retires ? 1u : 0u) && v->perf.fast_exits == fast);
    if (v->perf.pm_flags.lean_checks != before.lean_checks + 1)
        fprintf(stderr, "exitcost2: why=%u entry=%u pm=%u checks+%u counted=%u reason=%u\n", why, entry, v->frame_pm,
                v->perf.pm_flags.lean_checks - before.lean_checks, v->route_counted, v->route_reason);
    CHECK(v->perf.pm_flags.lean_checks == before.lean_checks + 1);
    CHECK(!v->route_counted && !v->route_reason);
    unsigned committed = 0, which = DOSVM_LEAN_REFUSALS;
    for (unsigned i = 0; i < DOSVM_LEAN_REFUSALS; i++) {
        unsigned d = v->perf.pm_flags.lean_refused[i] - before.lean_refused[i];
        CHECK(d <= 1);
        if (d) { committed++; which = i; }
    }
    if (lean_retires) CHECK(committed == 0);
    else {
        if (committed != 1 || (why != DOSVM_LEAN_REFUSALS && which != why))
            fprintf(stderr, "exitcost2: why=%u entry=%u pm=%u committed=%u which=%u\n", why, entry, v->frame_pm, committed, which);
        CHECK(committed == 1 && (why == DOSVM_LEAN_REFUSALS || which == why));
    }
}
/* Each predicate that sends an OPL status read (Duke's 220h/222h polls) or
 * a PM CLI to the ordinary tail is counted once, under its own name; the
 * same exit with nothing pending retires on the lean or trap-entry route
 * with no refusal. */
static void test_exitcost2_lean_ledger(void)
{
    for (unsigned pm = 0; pm < 2; pm++) {
        struct dosvm *v = fx27_vm(pm != 0);
        dosvm_pit_init(v); dosvm_opl_init(v);
        v->monitor.vif = false; v->dpmi.if_armed = false; v->dpmi.return_steps = 0;
        const uint8_t in_dx[] = {0xEC, 0x90};
        CHECK(!dosvm_write(v, fx27_linear(pm != 0), in_dx, sizeof(in_dx)));
        struct v86_frame original = cur;
        original.tf.eip = fx27_code(pm != 0); original.tf.edx = 0x222;
        cur = original;
        struct dosvm_pm_flags_count before = v->perf.pm_flags;
        unsigned lean = v->perf.lean_exits, fast = v->perf.fast_exits;
        step(v, 13, 0); CHECK(!left && v->perf.lean_exits == lean + 1 && v->perf.fast_exits == fast);
        for (unsigned i = 0; i < DOSVM_LEAN_REFUSALS; i++)
            CHECK(v->perf.pm_flags.lean_refused[i] == before.lean_refused[i]);
        CHECK(v->perf.pm_flags.lean_checks == before.lean_checks + 1);
        /* The entry route: one check, lean_exits and fast_exits both +1
         * (the vm_perf_lean row prints lean - fast); no reason. */
        cur = original; before = v->perf.pm_flags;
        CHECK(step_entry(v) && !left && v->perf.lean_exits == lean + 2 && v->perf.fast_exits == fast + 1);
        CHECK(v->perf.pm_flags.lean_checks == before.lean_checks + 1);
        for (unsigned i = 0; i < DOSVM_LEAN_REFUSALS; i++)
            CHECK(v->perf.pm_flags.lean_refused[i] == before.lean_refused[i]);
        /* Burst-boundary checks inside one exit (fx-oplpoll) are no route
         * decisions: with an obligation present they count nothing. */
        v->idle.depth = 1; v->idle.poll[0].cs = 0xFFFFFFFFu;
        before = v->perf.pm_flags;
        for (unsigned i = 0; i < 64; i++) CHECK(!opl_poll_quiet(v, &cur));
        CHECK(v->perf.pm_flags.lean_checks == before.lean_checks && !v->route_reason && !v->route_counted);
        for (unsigned i = 0; i < DOSVM_LEAN_REFUSALS; i++)
            CHECK(v->perf.pm_flags.lean_refused[i] == before.lean_refused[i]);
        v->idle.depth = 0;
        /* A non-candidate #GP (a V86 INT reflection, a PM INT 31h service)
         * counts nothing either. */
        before = v->perf.pm_flags;
        cur = original; cur.tf.eip += 0x100; /* its own code bytes, away from the IN */
        if (pm) { cur.tf.eax = 0x0400; pm_int(v, 0x31); }
        else { v86_int(v, 0x1C); step(v, 13, 0); }
        CHECK(v->perf.pm_flags.lean_checks == before.lean_checks);
        cur = original;
#define LEAN_REASON(field, value, reason, entry, lean_retires) do { \
    __typeof__(v->field) saved = v->field; v->field = (value); cur = original; \
    exitcost2_refused(v, reason, entry, lean_retires); v->field = saved; cur = original; \
} while (0)
        LEAN_REASON(idle.depth, 1, DOSVM_LEAN_IDLE, false, false);
        v->idle.poll[0].cs = 0xFFFFFFFFu;
        LEAN_REASON(idle.depth, 1, DOSVM_LEAN_IDLE, true, false);
        LEAN_REASON(network_attached, true, DOSVM_LEAN_NETWORK, false, false);
        LEAN_REASON(audio.sb.irq_entry_ready, true, DOSVM_LEAN_SB_IRQ, true, false);
        /* fullscreen_hold/suspended park the VM in the ordinary tail
         * (dosvm_fullscreen_checkpoint waits for the unhold): not steppable here. */
        if (pm) {
            /* The DPMI return tracker refuses every lean exit (fx-exitcost's
             * DOS Quake finding); the ledger now names it. */
            LEAN_REASON(dpmi.return_steps, 1, DOSVM_LEAN_DPMI, true, false);
            /* PM: the entry route refuses the shadow, dosvm_trap's lean_io
             * ends it and dpmi_lean_eligible refuses the retry: one reason. */
            LEAN_REASON(dpmi.shadow, true, DOSVM_LEAN_REFUSALS, true, false);
        } else {
            LEAN_REASON(monitor.shadow, true, DOSVM_LEAN_SHADOW, true, true);
        }
        /* A virtual IRQ raised by the instruction's own time: the exit
         * retires the IN and continues through the ordinary tail (lean_io
         * result 2); counted as pending, never as a lost exit. */
        v->monitor.pic[0].imr = 0xFE; v->monitor.pic[0].irr |= 1;
        cur = original;
        exitcost2_refused(v, pm ? DOSVM_LEAN_DPMI : DOSVM_LEAN_PENDING, false, false); /* PM: dpmi_lean_eligible sees the pending IRQ first */
        v->monitor.pic[0].irr &= ~1u; v->monitor.pic[0].imr = 0xFF; v->monitor.pic[0].isr = 0;
#undef LEAN_REASON
        /* At least two idle refusals (lean and entry route; the entry attempt also counts in dosvm_trap);
         * the 5 s record carries the same struct as the PVI ledger (PM_DELTA). */
        CHECK(v->perf.pm_flags.lean_refused[DOSVM_LEAN_IDLE] == before.lean_refused[DOSVM_LEAN_IDLE] + 2);
        destroy(v, true); empty();
    }
}
/* The int_redirection bitmap depends on the PIC bases only: a return after
 * ICW2 reprogramming installs the new vectors, a return without it reuses
 * the map (no rebuild), and the installed map is bit-identical to a map
 * built from scratch at every return. */
static void test_exitcost2_vme_bitmap_cache(void)
{
    struct dosvm *v = dpmi_vm(true);
    v86_start();
    v->monitor.pic[0].base = 8; v->monitor.pic[1].base = 0x70;
    v86_set_vif(&v->monitor, false); vme_arm(v); CHECK(vme_installed);
    CHECK(v->vme_map_valid && v->vme_map_base[0] == 8 && v->vme_map_base[1] == 0x70);
    uint8_t first[32]; memcpy(first, vme_installed_map, sizeof(first));
    for (unsigned n = 0; n < 256; n++) {
        bool irq = (n >= 8 && n < 16) || (n >= 0x70 && n < 0x78);
        if (irq) CHECK(vme_bit(first, n));
    }
    /* Same bases: the map is reused as is (the cache stays valid). */
    v->int_redirection[31] = 0xA5; /* a marker a rebuild would clear */
    vme_arm(v); CHECK(vme_installed && vme_installed_map[31] == 0xA5);
    v->int_redirection[31] = first[31];
    /* ICW2 moves the master to 50h: the next return installs the new map. */
    v->monitor.pic[0].base = 0x50;
    vme_arm(v); CHECK(vme_installed);
    CHECK(v->vme_map_base[0] == 0x50 && !vme_bit(vme_installed_map, 8) && vme_bit(vme_installed_map, 0x50));
    for (unsigned n = 0; n < 256; n++) {
        bool expect = (n >= 0x50 && n < 0x58) || (n >= 0x70 && n < 0x78);
        bool was = (n >= 8 && n < 16) || (n >= 0x70 && n < 0x78);
        if (expect) CHECK(vme_bit(vme_installed_map, n));
        if (!expect && !was) CHECK(vme_bit(vme_installed_map, n) == vme_bit(first, n));
    }
    /* A direct write of the slave base (restore paths, tests) is seen too. */
    v->monitor.pic[1].base = 0xA0;
    vme_arm(v); CHECK(vme_installed && vme_bit(vme_installed_map, 0xA0) && !vme_bit(vme_installed_map, 0x70));
    g_cpu_vme = false; arch_vme_install(0, false);
    destroy(v, true); empty();
}
/* The ordinary tail's periodic services (UART, printer, network) run once
 * per host tick; a second ordinary exit in the same tick skips them, the
 * next tick runs them again. */
static void test_exitcost2_services_per_tick(void)
{
    struct dosvm *v = fx27_vm(false);
    dosvm_pit_init(v); dosvm_opl_init(v);
    const uint8_t pushf[] = {0x9C, 0x90};
    CHECK(!dosvm_write(v, fx27_linear(false), pushf, sizeof(pushf)));
    g_ticks = 7000; v->service_tick = v->uart_tick = 0;
    cur.tf.eip = 0; cur.tf.user_ss = 0x2000; cur.tf.user_esp = 0x1000;
    step(v, 13, 0); CHECK(!left && v->service_tick == 7000 && v->uart_tick == 7000);
    v->service_tick = v->uart_tick = 6999; /* stale stamps from an earlier tick */
    cur.tf.eip = 0; cur.tf.user_esp = 0x1000;
    step(v, 13, 0); CHECK(!left && v->service_tick == 7000 && v->uart_tick == 7000);
    /* An IRQ-off delivery (the exit's IF-clear return) serves the UART only
     * and leaves the printer/network tick unclaimed; the next IF-on
     * delivery of the same tick claims it (Codex review P2). */
    g_ticks = 7001; v->service_tick = v->uart_tick = 7000;
    struct v86_frame f = cur;
    g_current = v->task; cli(); CHECK(!dosvm_deliver_irq(v, &f)); sti(); g_current = &caller;
    CHECK(v->uart_tick == 7001 && v->service_tick == 7000);
    g_current = v->task; CHECK(!dosvm_deliver_irq(v, &f)); g_current = &caller;
    CHECK(v->uart_tick == 7001 && v->service_tick == 7001);
    g_ticks = 7002;
    cur.tf.eip = 0; cur.tf.user_esp = 0x1000;
    step(v, 13, 0); CHECK(!left && v->service_tick == 7002 && v->uart_tick == 7002);
    destroy(v, true); empty();
}
/* The worker-to-VM map: each live worker finds its VM, a reaped worker
 * finds none, and a slot reused by a new VM maps its new worker only. */
static void test_exitcost2_owner_map(void)
{
    struct dosvm *a = create(), *b = create();
    CHECK(a->task && b->task && a->task != b->task);
    CHECK(owner(a->task) == a && owner(b->task) == b && !owner(&caller) && !owner(0));
    struct task *old = a->task;
    destroy(a, true);
    CHECK(!owner(old) && owner(b->task) == b);
    struct dosvm *c = create();
    CHECK(owner(c->task) == c && owner(b->task) == b);
    /* malloc may reuse the reaped task's address for c's live worker.
     * The old address was already checked absent before creating c. */
    if (c->task != old) CHECK(!owner(old));
    destroy(b, true); destroy(c, true); empty();
}
/* Hardware-like condition for the img25 question (coordinator): a DPMI
 * client polling INT 16h AH=01h through the default reflection with
 * CR4.VME armed on every V86 return (fx-claude-vme), as Duke Nukem 3D's
 * loader does 38k times per window. Each poll's idle record must pop at
 * the client's return (idle_poll_return), or idle.depth would refuse every
 * lean/entry exit of the session ("idle"); the next OPL status read must
 * still retire on the lean route and the ledger must count no refusal. */
static void test_exitcost2_vme_int16_poll_keeps_lean(void)
{
    for (unsigned bits = 0; bits < 2; bits++) {
        struct dosvm *v = dpmi_vm(true); v86_start(); enter(v, bits != 0);
        g_cpu_vme = true; v->vme_allowed = true; v->monitor.vme = true;
        dosvm_pit_init(v); dosvm_opl_init(v);
        v->info.dos_ready = true; v->monitor.pic[0].imr = v->monitor.pic[1].imr = 0xFF;
        v->dpmi.cli_settled = true; v->dpmi.cli_miss_tick = 0; if (g_ticks < 5000) g_ticks = 5000;
        idle_vm = v; v->owner_pid = 10; CHECK(dosvm_input_focus(v->info.key, true));
        for (unsigned i = 0; i < 3; i++) {
            cur.tf.eax = 0x0100; idle_pm_rom(v, 0x16);
            CHECK((cur.tf.eflags & V86_ZF) && !v->idle.depth && !v->dpmi.depth);
        }
        /* The client's next OPL status read (Duke's 222h poll), from the
         * fx27 fixtures' client code segment (resident, user-mapped). */
        const uint8_t in_dx[] = {0xEC, 0x90};
        client_desc(v, 900, 0, UINT32_MAX, 0xFA, 0x40);
        client_desc(v, 901, 0, UINT32_MAX, 0xF2, 0x40);
        cur.tf.cs = DPMI_SEL(900); cur.tf.ds = cur.tf.es = cur.tf.user_ss = DPMI_SEL(901);
        cur.tf.user_esp = 0x2F000; cur.tf.eip = 0x30000;
        CHECK(!dosvm_write(v, 0x30000, in_dx, sizeof(in_dx)));
        v->monitor.vif = false; v->dpmi.if_armed = false; v->dpmi.return_steps = 0;
        struct dosvm_pm_flags_count before = v->perf.pm_flags;
        unsigned lean = v->perf.lean_exits, fast = v->perf.fast_exits;
        cur.tf.edx = 0x222; bool entry = step_entry(v); CHECK(!left);
        /* The entry route counts in both lean_exits and fast_exits. */
        bool retired_fast = entry && v->perf.fast_exits == fast + 1 && v->perf.lean_exits == lean + 1;
        bool retired_lean = !entry && v->perf.fast_exits == fast && v->perf.lean_exits == lean + 1;
        if (!retired_fast && !retired_lean) {
            fprintf(stderr, "exitcost2: int16-poll bits=%u refused:", bits);
            for (unsigned i = 0; i < DOSVM_LEAN_REFUSALS; i++)
                if (v->perf.pm_flags.lean_refused[i] != before.lean_refused[i]) fprintf(stderr, " %u", i);
            fprintf(stderr, " vif=%u shadow=%u/%u vme_live=%u pm=%u in_pm=%u pending=%d resched=%u\n", v86_vif(&v->monitor),
                    v->monitor.shadow, v->dpmi.shadow, v->vme_live, v->frame_pm, in_pm(), dosvm_pic_pending(&v->monitor), g_need_resched);
        }
        CHECK(retired_fast || retired_lean);
        for (unsigned i = 0; i < DOSVM_LEAN_REFUSALS; i++)
            CHECK(v->perf.pm_flags.lean_refused[i] == before.lean_refused[i]);
        g_cpu_vme = false; arch_vme_install(0, false);
        destroy(v, true); empty();
    }
}
static void test_exitcost2(void)
{
    test_exitcost2_vme_int16_poll_keeps_lean();
    test_exitcost2_lean_ledger();
    test_exitcost2_vme_bitmap_cache();
    test_exitcost2_services_per_tick();
    test_exitcost2_owner_map();
}
