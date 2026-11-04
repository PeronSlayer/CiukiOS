/* Trap-entry control exits, compared with the production ordinary route.
 * SPDX-License-Identifier: GPL-2.0-only */
static bool perfdos_fast(struct dosvm *v, unsigned err)
{
    struct v86_frame hw = cur;
    hw.tf.vector = 13; hw.tf.err = err;
    left = false;
    g_current = v->task; v->continuation = 0x12345678; cli();
    bool fast = dosvm_trap_fast(&hw.tf);
    g_current = &caller; sti();
    cur = hw; cur.tf.vector = cur.tf.err = 0;
    return fast;
}
static void perfdos_settled(struct dosvm *v)
{
    v->info.dos_ready = true;
    v->monitor.pic[0].imr = v->monitor.pic[1].imr = 0xFF;
    v->dpmi.cli_settled = true; v->dpmi.cli_miss_tick = 0;
    if (g_ticks < 5000) g_ticks = 5000;
}
static void perfdos_code(struct dosvm *v, bool bits32, uint32_t limit, uint32_t ip)
{
    /* DPMI entry starts with CS.D=0 even for a 32-bit client. */
    int i = dpmi_alloc_ldt(v, 1, DPMI_CLIENT, (uint8_t)dpmi_id(v));
    CHECK(i >= 0);
    dpmi_desc_set(v->dpmi.ldt[i], CODE_SEG << 4, limit, 0xFA, bits32 ? 0x40 : 0);
    cur.tf.cs = DPMI_SEL(i); cur.tf.eip = ip;
    struct dpmi_seg cs;
    CHECK(dpmi_seg(v, (uint16_t)cur.tf.cs, &cs) && cs.present && cs.code &&
          cs.big == bits32 && cs.limit == limit && ip <= cs.limit);
}
static void test_perfdos_limits(void)
{
    for (unsigned bits = 0; bits < 2; bits++) {
        for (unsigned mouse = 0; mouse < 2; mouse++) {
            for (unsigned edge = 0; edge < 4; edge++) {
                if (edge == 3 && !bits) continue;
                /* Invalid successor, last valid successor, 64-KiB
                 * wrap (PM16 only), and a PM32 high-offset limit. */
                uint32_t limit = edge == 2 ? 0xFFFFu :
                    edge == 3 && bits ? 0x101FFu : 0x1FFu;
                uint32_t ip = limit - (edge == 1 ? 2u : 1u);
                uint32_t next = (ip + 2) & (bits ? UINT32_MAX : 0xFFFFu);
                bool valid = next <= limit;
                unsigned vector = mouse ? 0x33 : 0x21, err = vector << 3 | 2;
                struct v86_frame expected = {0};
                uint32_t fault_eip = 0;
                /* Independent VMs for the ordinary and entry transports. */
                for (unsigned fast = 0; fast < 2; fast++) {
                    struct dosvm *v = dpmi_vm(true); v86_start(); enter(v, bits != 0);
                    perfdos_code(v, bits != 0, limit, ip); perfdos_settled(v);
                    const uint8_t code[] = {0xCD, (uint8_t)vector};
                    CHECK(!dosvm_write(v, cs_linear(v), code, sizeof(code)));
                    kernel_int21 = (uint32_t)DOS_SEG << 16; time_ticks(v, 65535);
                    cur.tf.eax = mouse ? 0xBEEF0003 : 0xBEEF2C19;
                    cur.tf.ebx = 0xABCD0000; cur.tf.ecx = 0xCAFE0000; cur.tf.edx = 0xFACE0000;
                    v->mouse.wheel = -7;
                    unsigned faults = v->dpmi.stats.faults, fast_count = v->perf.fast_exits;
                    if (fast) {
                        CHECK(perfdos_fast(v, err) == valid);
                        CHECK(v->fast_retired == !valid && cur.tf.eip == next);
                        CHECK(v->perf.fast_exits == fast_count + valid);
                        CHECK(v->info.state < DOSVM_STOPPING);
                        CHECK(v->mouse.wheel == (mouse ? 0 : -7));
                        if (!valid) {
                            /* New movement after retirement must survive
                             * the fault tail: no second mouse query. */
                            v->mouse.wheel = 5;
                            step(v, 13, err);
                            CHECK(!v->fast_retired && v->mouse.wheel == 5);
                        }
                    } else step(v, 13, err);
                    CHECK(cur.tf.eip == next && v->dpmi.stats.faults == faults + !valid);
                    if (valid) CHECK(v->info.state < DOSVM_STOPPING && !left);
                    else CHECK(left && v->info.state == DOSVM_STOPPING &&
                               v->info.reason == DOSVM_FAULT && v->info.fault_vector == 13);
                    if (mouse) CHECK((uint16_t)cur.tf.ebx == 0xF900);
                    if (!fast) { expected = cur; fault_eip = v->info.fault_eip; }
                    else CHECK(!memcmp(&cur, &expected, sizeof(cur)) && v->info.fault_eip == fault_eip);
                    kernel_int21 = 0; destroy(v, true); empty();
                }
            }
        }
    }
    puts("perfdos limits: PM16/CS.D=1 INT21/INT33 inclusive limits, 64-KiB boundary, VM faults and once-only wheel consumption PASS");
}
static void test_perfdos(void)
{
    for (unsigned bits = 0; bits < 2; bits++) {
        struct dosvm *v = dpmi_vm(true); v86_start(); enter(v, bits != 0);
        perfdos_code(v, bits != 0, bits ? 0x1FFFFu : 0xFFFFu, bits ? 0x10105u : 0x105u);
        perfdos_settled(v);
        const uint8_t code[] = {0xCD, 0x21, 0xFA, 0xFB, 0x90};
        uint32_t ip = cur.tf.eip;
        CHECK(!dosvm_write(v, seg_base(v, cur.tf.cs) + ip, code, sizeof(code)));
        kernel_int21 = (uint32_t)DOS_SEG << 16;
        time_ticks(v, 65535);
        /* All outputs, EFLAGS, virtual IF and decode seed agree. */
        cur.tf.eax = 0xBEEF2C19; cur.tf.ecx = 0xCAFE0000; cur.tf.edx = 0xFACE0000;
        struct v86_frame initial = cur;
        unsigned depth = v->dpmi.depth, fast_count = v->perf.fast_exits;
        step(v, 13, 0x21u << 3 | 2);
        struct v86_frame expected = cur;
        cur = initial;
        CHECK(perfdos_fast(v, 0x21u << 3 | 2));
        CHECK(cur.tf.eip == ip + 2);
        CHECK(!memcmp(&cur, &expected, sizeof(cur)) && v->dpmi.depth == depth);
        CHECK(v->perf.fast_exits == fast_count + 1 && !v->perf.io_valid);
        CHECK(v->dpmi.decode_cs == cur.tf.cs && v->dpmi.decode_eip == cur.tf.eip);
        for (unsigned op = 0; op < 2; op++) {
            cur.tf.eip = ip + 2 + op;
            v->monitor.vif = !op; v->dpmi.shadow = false;
            initial = cur;
            step(v, 13, 0); expected = cur;
            bool vif = v->monitor.vif, shadow = v->dpmi.shadow;
            bool traced = v->dpmi.if_traced, trace_live = v->dpmi.if_trace_live;
            cur = initial; v->monitor.vif = !op; v->dpmi.shadow = false;
            CHECK(perfdos_fast(v, 0));
            CHECK(cur.tf.eip == ip + 3 + op);
            CHECK(!memcmp(&cur, &expected, sizeof(cur)) && v->monitor.vif == vif && v->dpmi.shadow == shadow);
            CHECK(v->dpmi.if_traced == traced && v->dpmi.if_trace_live == trace_live);
        }
        /* A #GP at the instruction following STI retires its shadow. */
        cur.tf.eip = ip + 2;
        CHECK(perfdos_fast(v, 0) && !v->monitor.vif && !v->dpmi.shadow);
        /* A flags-saving neighbour must keep the full image proof. */
        uint8_t pop = 0x58, original = 0x21;
        CHECK(!dosvm_write(v, seg_base(v, cur.tf.cs) + ip + 1, &pop, 1));
        cur.tf.eip = ip + 2; v->monitor.vif = true;
        CHECK(!perfdos_fast(v, 0) && !v->fast_retired && !v->dpmi.if_armed);
        CHECK(!dosvm_write(v, seg_base(v, cur.tf.cs) + ip + 1, &original, 1));
        /* The mouse shortcut uses the same model and consumes wheel once. */
        uint8_t query[] = {0xCD, 0x33, 0x90};
        CHECK(!dosvm_write(v, seg_base(v, cur.tf.cs) + ip + 8, query, sizeof(query)));
        cur.tf.eip = ip + 8; cur.tf.eax = 0xBEEF0003;
        v->monitor.vif = true; v->dpmi.if_traced = v->dpmi.if_trace_live = false;
        cur.tf.ebx = 0xABCD0000; cur.tf.ecx = 0xCAFE0000; cur.tf.edx = 0xFACE0000;
        initial = cur; v->mouse.wheel = -7;
        step(v, 13, 0x33u << 3 | 2); expected = cur;
        CHECK(!left && !v->mouse.wheel);
        cur = initial; v->mouse.wheel = -7;
        CHECK(perfdos_fast(v, 0x33u << 3 | 2) && !v->mouse.wheel);
        CHECK(cur.tf.eip == ip + 10);
        CHECK(!memcmp(&cur, &expected, sizeof(cur)) && v->perf.control_fast[2] == 1);
        uint32_t hook = 0x70000010, mouse_stub = 0xF0000330;
        CHECK(!dosvm_write(v, 0x33 * 4, &hook, 4));
        cur = initial; v->mouse.wheel = 9;
        CHECK(!perfdos_fast(v, 0x33u << 3 | 2) && !v->fast_retired && v->mouse.wheel == 9);
        CHECK(!dosvm_mouse_query(v, &cur) && v->mouse.wheel == 9);
        CHECK(!dosvm_write(v, 0x33 * 4, &mouse_stub, 4));
        struct dpmi_vec mouse_vec = v->dpmi.vec[0x33]; v->dpmi.vec[0x33].off++;
        CHECK(!perfdos_fast(v, 0x33u << 3 | 2) && !v->fast_retired && v->mouse.wheel == 9);
        v->dpmi.vec[0x33] = mouse_vec;
        /* Entry obligations refuse without retiring the service. */
        for (unsigned guard = 0; guard < 8; guard++) {
            cur = initial; cur.tf.eip = ip; cur.tf.eax = 0x2C00;
            v->dpmi.shadow = false;
            struct dpmi_vec vec = v->dpmi.vec[0x21];
            if (guard == 0) g_need_resched = true;
            if (guard == 1) cur.tf.eflags |= V86_TF;
            if (guard == 2) v->fullscreen_hold = true;
            if (guard == 3) v->dpmi.vec[0x21].off++;
            if (guard == 4) kernel_int21 = 0;
            if (guard == 5) v->midnight = 1;
            if (guard == 6) v->dpmi.return_steps = 1;
            if (guard == 7) { v->monitor.vif = false; v->dpmi.if_traced = true; }
            CHECK(!perfdos_fast(v, 0x21u << 3 | 2) && !v->fast_retired && cur.tf.eip == ip);
            g_need_resched = false; v->fullscreen_hold = false; v->dpmi.vec[0x21] = vec;
            kernel_int21 = (uint32_t)DOS_SEG << 16; v->midnight = 0; v->dpmi.return_steps = 0;
            v->monitor.vif = true; v->dpmi.if_traced = v->dpmi.if_trace_live = false;
        }
        /* Pending IRQ: the service is retired once, ordinary tail delivers. */
        cur.tf.eip = ip; cur.tf.eax = 0x2C00; cur.tf.eflags = V86_IF | 2;
        v->monitor.vif = true; v->monitor.pic[0].imr = 0xFE;
        v86_irq_raise(&v->monitor, 0);
        unsigned delivered = v->monitor.stats.delivered[0];
        CHECK(!perfdos_fast(v, 0x21u << 3 | 2) && v->fast_retired);
        step(v, 13, 0x21u << 3 | 2);
        CHECK(v->info.state < DOSVM_STOPPING && !v->fast_retired && v->monitor.stats.delivered[0] == delivered + 1);
        CHECK(v->dpmi.depth == depth + 1 && v->dpmi.rec[depth].saved.tf.eip == ip + 2);
        kernel_int21 = 0; destroy(v, true); empty();
    }
    test_perfdos_limits();
    puts("perfdos: PM16/PM32 time, mouse/wheel and CLI/STI match ordinary exits; hooks, flags saves, TF, reschedule, holds, midnight, tracker and IRQ tail PASS");
}
