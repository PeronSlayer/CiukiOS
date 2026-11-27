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
        /* Codex review P2: the PM-served mouse query inside a CLI region
         * keeps a held proof (re-marked after the INT) and drops a left
         * one, exactly as the ordinary route; frames agree. */
        for (unsigned at = 0; at < 2; at++) for (unsigned fast = 0; fast < 2; fast++) {
            cur = initial; cur.tf.eip = ip + 8; cur.tf.eax = 0xBEEF0003; cur.tf.eflags = V86_IF | 2;
            v->mouse.wheel = -3; v->monitor.vif = false; v->dpmi.shadow = false;
            v->dpmi.if_traced = v->dpmi.if_trace_live = true;
            v->dpmi.if_trace_cs = (uint16_t)cur.tf.cs; v->dpmi.if_trace_eip = at ? ip + 8 : ip + 7;
            v->dpmi.if_trace_ss = (uint16_t)cur.tf.user_ss; v->dpmi.if_trace_esp = cur.tf.user_esp;
            v->dpmi.if_trace_depth = (uint8_t)v->dpmi.depth; v->dpmi.if_trace_client = (uint8_t)v->dpmi.clients;
            if (!fast) { step(v, 13, 0x33u << 3 | 2); expected = cur; }
            else CHECK(perfdos_fast(v, 0x33u << 3 | 2));
            CHECK(!left && cur.tf.eip == ip + 10 && !v->monitor.vif && !v->mouse.wheel);
            CHECK(v->dpmi.if_traced == (at != 0) && v->dpmi.if_trace_live == (at != 0));
            if (at) CHECK(v->dpmi.if_trace_eip == ip + 10 && v->dpmi.if_trace_cs == (uint16_t)cur.tf.cs);
            if (fast) CHECK(!memcmp(&cur, &expected, sizeof(cur)));
        }
        v->monitor.vif = true; v->dpmi.if_traced = v->dpmi.if_trace_live = false;
        uint32_t hook = 0x70000010, mouse_stub = 0xF0000330;
        CHECK(!dosvm_write(v, 0x33 * 4, &hook, 4));
        cur = initial; v->mouse.wheel = 9;
        CHECK(!perfdos_fast(v, 0x33u << 3 | 2) && !v->fast_retired && v->mouse.wheel == 9);
        CHECK(!dosvm_mouse_query(v, &cur) && v->mouse.wheel == 9);
        CHECK(!dosvm_write(v, 0x33 * 4, &mouse_stub, 4));
        struct dpmi_vec mouse_vec = v->dpmi.vec[0x33]; v->dpmi.vec[0x33].off++;
        unsigned hooked = v->perf.control_fast[6], form = v->perf.control_fast[7];
        CHECK(!perfdos_fast(v, 0x33u << 3 | 2) && !v->fast_retired && v->mouse.wheel == 9);
        /* fx-dosvideo: a client-hooked PM vector is counted as such. */
        CHECK(v->perf.control_fast[6] == hooked + 1 && v->perf.control_fast[7] == form);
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
            /* fx-claude-dosperf: IF clear with an IRQ pending: the ordinary
             * route arms IF recovery (if_recovery_prepare). */
            if (guard == 7) { v->monitor.vif = false; v->monitor.pic[0].imr = 0xFE; v86_irq_raise(&v->monitor, 0); }
            unsigned hooked_before = v->perf.control_fast[6];
            CHECK(!perfdos_fast(v, 0x21u << 3 | 2) && !v->fast_retired && cur.tf.eip == ip);
            /* fx-dosvideo: only the hooked-vector guard is a silent gate;
             * the others keep their lean refusal reasons. */
            CHECK(v->perf.control_fast[6] == hooked_before + (guard == 3));
            g_need_resched = false; v->fullscreen_hold = false; v->dpmi.vec[0x21] = vec;
            kernel_int21 = (uint32_t)DOS_SEG << 16; v->midnight = 0; v->dpmi.return_steps = 0;
            v->monitor.vif = true; v->dpmi.if_traced = v->dpmi.if_trace_live = false;
            v->monitor.pic[0].irr = 0; v->monitor.pic[0].imr = 0xFF;
        }
        /* fx-claude-dosperf: Warcraft II polls AH=2Ch inside its own CLI
         * region (img23 04876b555: cli_off once per call, control_fast
         * time=0, every call on the 28 us ordinary route). A proof boundary
         * at the INT survives the entry service exactly as on the ordinary
         * route (re-marked after the INT); a boundary the client has left
         * is dropped by both. Frame, VIF and decode seed agree. */
        for (unsigned at = 0; at < 2; at++) {
            struct dosvm_key key = dosvm_key(v);
            for (unsigned fast = 0; fast < 2; fast++) {
                cur.tf.eip = ip; cur.tf.eax = 0xBEEF2C19; cur.tf.ecx = 0xCAFE0000; cur.tf.edx = 0xFACE0000;
                cur.tf.eflags = V86_IF | 2;
                v->monitor.vif = false; v->dpmi.shadow = false;
                v->dpmi.if_traced = v->dpmi.if_trace_live = true;
                v->dpmi.if_trace_cs = (uint16_t)cur.tf.cs; v->dpmi.if_trace_eip = at ? ip : ip - 1;
                v->dpmi.if_trace_ss = (uint16_t)cur.tf.user_ss; v->dpmi.if_trace_esp = cur.tf.user_esp;
                v->dpmi.if_trace_depth = (uint8_t)v->dpmi.depth; v->dpmi.if_trace_client = (uint8_t)v->dpmi.clients;
                unsigned fast_count = v->perf.fast_exits, time_count = v->perf.control_fast[1];
                if (!fast) { step(v, 13, 0x21u << 3 | 2); expected = cur; }
                else CHECK(perfdos_fast(v, 0x21u << 3 | 2) && v->perf.fast_exits == fast_count + 1 &&
                           v->perf.control_fast[1] == time_count + 1);
                CHECK(!left && cur.tf.eip == ip + 2 && !v->monitor.vif && dosvm_valid(key));
                CHECK(v->dpmi.if_traced == (at != 0) && v->dpmi.if_trace_live == (at != 0));
                if (at) CHECK(v->dpmi.if_trace_cs == (uint16_t)cur.tf.cs && v->dpmi.if_trace_eip == ip + 2 &&
                              v->dpmi.if_trace_esp == cur.tf.user_esp);
                if (fast) CHECK(!memcmp(&cur, &expected, sizeof(cur)));
                CHECK(v->dpmi.decode_cs == cur.tf.cs && v->dpmi.decode_eip == cur.tf.eip);
            }
        }
        v->monitor.vif = true; v->dpmi.if_traced = v->dpmi.if_trace_live = false;
        /* INT 1Ah AH=00h: the default PM handler reflects it to the BIOS
         * stub; the entry service answers with the same tick count, the
         * same consumed midnight flag and CF clear. A hooked real-mode
         * vector or another function keeps the reflection. */
        {
            uint8_t ticks_call[] = {0xCD, 0x1A, 0x90};
            CHECK(!dosvm_write(v, seg_base(v, cur.tf.cs) + ip + 12, ticks_call, sizeof(ticks_call)));
            uint32_t stub_1a = 0xF000u << 16 | 0x1A * 16, hook_1a = 0x70000020;
            uint8_t one = 1;
            for (unsigned fast = 0; fast < 2; fast++) {
                time_ticks(v, 0x12345); v->midnight = 1;
                CHECK(!dosvm_write(v, 0x470, &one, 1) && !dosvm_write(v, 0x1A * 4, &stub_1a, 4));
                cur.tf.eip = ip + 12; cur.tf.eax = 0xBEEF00FF; cur.tf.ecx = 0xCAFE0000; cur.tf.edx = 0xFACE0000;
                cur.tf.eflags = V86_IF | 2 | 1; v->monitor.vif = true; v->dpmi.shadow = false;
                unsigned time_count = v->perf.control_fast[1];
                if (!fast) {
                    /* The reflection switches modes (the harness's `left`):
                     * the BIOS stub at F000:01A0, its IRET and INT FEh. */
                    step(v, 13, 0x1Au << 3 | 2);
                    CHECK(!in_pm() && cur.tf.cs == 0xF000 && cur.tf.eip == 0x1A * 16);
                    for (unsigned n = 0; n < 8 && !in_pm() && v->info.state < DOSVM_STOPPING; n++) step(v, 13, 0);
                    expected = cur;
                } else CHECK(perfdos_fast(v, 0x1Au << 3 | 2) && v->perf.control_fast[1] == time_count + 1);
                CHECK(in_pm() && v->info.state < DOSVM_STOPPING && cur.tf.eip == ip + 14);
                CHECK((uint16_t)cur.tf.ecx == 1 && (uint16_t)cur.tf.edx == 0x2345 && (cur.tf.eax & 0xFF) == 1);
                CHECK(!(cur.tf.eflags & 1) && !v->midnight);
                uint8_t flag = 0xFF; CHECK(!dosvm_read(v, 0x470, &flag, 1) && !flag);
                if (fast) CHECK(!memcmp(&cur, &expected, sizeof(cur)));
            }
            cur.tf.eip = ip + 12; cur.tf.eax = 0xBEEF0000; v->monitor.vif = true; v->dpmi.shadow = false;
            CHECK(!dosvm_write(v, 0x1A * 4, &hook_1a, 4));
            CHECK(!perfdos_fast(v, 0x1Au << 3 | 2) && !v->fast_retired && cur.tf.eip == ip + 12);
            CHECK(!dosvm_write(v, 0x1A * 4, &stub_1a, 4));
            cur.tf.eax = 0xBEEF0200;
            unsigned silent[3] = { v->perf.control_fast[6], v->perf.control_fast[7], v->perf.control_fast[8] };
            CHECK(!perfdos_fast(v, 0x1Au << 3 | 2) && !v->fast_retired && cur.tf.eip == ip + 12);
            /* fx-dosvideo: another function is not a candidate: no count. */
            CHECK(v->perf.control_fast[6] == silent[0] && v->perf.control_fast[7] == silent[1] &&
                  v->perf.control_fast[8] == silent[2]);
            cur.tf.eax = 0xBEEF0000; struct dpmi_vec vec_1a = v->dpmi.vec[0x1A]; v->dpmi.vec[0x1A].off++;
            CHECK(!perfdos_fast(v, 0x1Au << 3 | 2) && !v->fast_retired);
            v->dpmi.vec[0x1A] = vec_1a;
            /* Codex review: INT 1Ah with virtual IF clear at a held and at
             * a left proof boundary, and with an IRQ pending (refused). The
             * ordinary route reflects to real mode, whose V86 boundary
             * drops the proof either way; the entry route does the same. */
            for (unsigned at = 0; at < 2; at++) for (unsigned fast = 0; fast < 2; fast++) {
                time_ticks(v, 0x777); v->midnight = 1;
                CHECK(!dosvm_write(v, 0x470, &one, 1));
                cur.tf.eip = ip + 12; cur.tf.eax = 0xBEEF0033; cur.tf.eflags = V86_IF | 2;
                v->monitor.vif = false; v->dpmi.shadow = false;
                v->dpmi.if_traced = v->dpmi.if_trace_live = true;
                v->dpmi.if_trace_cs = (uint16_t)cur.tf.cs; v->dpmi.if_trace_eip = at ? ip + 12 : ip + 11;
                v->dpmi.if_trace_ss = (uint16_t)cur.tf.user_ss; v->dpmi.if_trace_esp = cur.tf.user_esp;
                v->dpmi.if_trace_depth = (uint8_t)v->dpmi.depth; v->dpmi.if_trace_client = (uint8_t)v->dpmi.clients;
                if (!fast) {
                    step(v, 13, 0x1Au << 3 | 2);
                    for (unsigned n = 0; n < 8 && !in_pm() && v->info.state < DOSVM_STOPPING; n++) step(v, 13, 0);
                    expected = cur;
                } else CHECK(perfdos_fast(v, 0x1Au << 3 | 2));
                CHECK(in_pm() && cur.tf.eip == ip + 14 && !v->monitor.vif && !v->midnight);
                CHECK((uint16_t)cur.tf.edx == 0x777 && (cur.tf.eax & 0xFF) == 1);
                CHECK(!v->dpmi.if_traced && !v->dpmi.if_trace_live);
                if (fast) CHECK(!memcmp(&cur, &expected, sizeof(cur)));
            }
            cur.tf.eip = ip + 12; cur.tf.eax = 0xBEEF0000; v->monitor.vif = false; v->dpmi.shadow = false;
            v->dpmi.if_traced = v->dpmi.if_trace_live = false;
            v->monitor.pic[0].imr = 0xFE; v86_irq_raise(&v->monitor, 0);
            CHECK(!perfdos_fast(v, 0x1Au << 3 | 2) && !v->fast_retired && cur.tf.eip == ip + 12);
            v->monitor.pic[0].irr = 0; v->monitor.pic[0].imr = 0xFF; v->monitor.vif = true;
            /* The midnight flag is consumed exactly once: the second call
             * returns AL=0 on the entry route as on the stub. */
            time_ticks(v, 0x1800AF); v->midnight = 1; CHECK(!dosvm_write(v, 0x470, &one, 1));
            cur.tf.eip = ip + 12; cur.tf.eax = 0xBEEF0000;
            CHECK(perfdos_fast(v, 0x1Au << 3 | 2) && (cur.tf.eax & 0xFF) == 1 && !v->midnight);
            cur.tf.eip = ip + 12; cur.tf.eax = 0xBEEF0000;
            CHECK(perfdos_fast(v, 0x1Au << 3 | 2) && !(cur.tf.eax & 0xFF));
            uint8_t after = 0xFF; CHECK(!dosvm_read(v, 0x470, &after, 1) && !after);
        }
        /* Codex review: CLI, time call, STI as Warcraft II's loop issues
         * them, with IRQ0 raised while IF is clear. The entry route
         * retires the CLI and the call (proof held and re-marked) and
         * leaves the STI to the ordinary route, which delivers the IRQ
         * after its shadow; frames and delivery counts agree. */
        {
            const uint8_t loop[] = {0xFA, 0xCD, 0x21, 0xFB, 0x90, 0x90, 0x90};
            CHECK(!dosvm_write(v, seg_base(v, cur.tf.cs) + ip + 20, loop, sizeof(loop)));
            /* IRQ0 keeps its default PM vector: delivery reflects to the
             * real-mode handler (the fixture's generic IRET at 0051:0000),
             * whose IRET and INT FEh bring the client back to the
             * interrupted PM frame, compared between variants. */
            uint32_t ivt8 = 0; CHECK(!dosvm_read(v, 8 * 4, &ivt8, 4));
            uint16_t ivt_iret[2] = {0, IRET_SEG}; CHECK(!dosvm_write(v, 8 * 4, ivt_iret, 4));
            struct v86_frame start = cur, frames[2]; unsigned delivered[2];
            for (unsigned fast = 0; fast < 2; fast++) {
                time_ticks(v, 4242); cur = start;
                cur.tf.eip = ip + 20; cur.tf.eax = 0xBEEF2C00; cur.tf.ecx = cur.tf.edx = 0; cur.tf.eflags = V86_IF | 2;
                v->monitor.vif = true; v->dpmi.shadow = false; v->dpmi.if_traced = v->dpmi.if_trace_live = false;
                v->monitor.pic[0].irr = 0; v->monitor.pic[0].imr = 0xFE;
                unsigned before = v->monitor.stats.delivered[0];
                if (fast) CHECK(perfdos_fast(v, 0)); else step(v, 13, 0);     /* CLI */
                CHECK(cur.tf.eip == ip + 21 && !v->monitor.vif && v->dpmi.if_traced);
                if (fast) CHECK(perfdos_fast(v, 0x21u << 3 | 2)); else step(v, 13, 0x21u << 3 | 2);
                CHECK(cur.tf.eip == ip + 23 && !v->monitor.vif && v->dpmi.if_traced && v->dpmi.if_trace_eip == ip + 23);
                v86_irq_raise(&v->monitor, 0);
                if (fast) CHECK(!perfdos_fast(v, 0) && !v->fast_retired);
                step(v, 13, 0);                                              /* STI, ordinary */
                CHECK(cur.tf.eip == ip + 24 && v->monitor.vif && v->dpmi.shadow && v->monitor.stats.delivered[0] == before);
                CHECK(cur.tf.eflags & V86_TF);                               /* the planted shadow step */
                /* The NOP after STI retires natively; its #DB ends the
                 * shadow and delivers IRQ0 into the PM handler. */
                cur.tf.eip++; debug_dr6 = 1u << 14; step(v, 1, 0);
                CHECK(v->monitor.stats.delivered[0] == before + 1 && v->info.state < DOSVM_STOPPING && !in_pm());
                CHECK(cur.tf.cs == IRET_SEG && !cur.tf.eip);
                for (unsigned n = 0; n < 8 && !in_pm() && v->info.state < DOSVM_STOPPING; n++) step(v, 13, 0);
                CHECK(in_pm() && cur.tf.eip == ip + 25 && (uint16_t)cur.tf.cs == (uint16_t)start.tf.cs && v->monitor.vif);
                CHECK(v->info.state < DOSVM_STOPPING && !v->dpmi.depth && !v->dpmi.shadow);
                frames[fast] = cur; delivered[fast] = v->monitor.stats.delivered[0] - before;
                v->monitor.pic[0].irr = 0; v->monitor.pic[0].isr = 0; v->monitor.pic[0].imr = 0xFF;
                v->monitor.vif = true; v->dpmi.if_traced = v->dpmi.if_trace_live = false;
            }
            CHECK(delivered[0] == delivered[1] && !memcmp(&frames[0], &frames[1], sizeof(frames[0])));
            CHECK(!dosvm_write(v, 8 * 4, &ivt8, 4)); cur = start;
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
    /* Codex review: an invalid successor after the entry service hands the
     * retired call to the ordinary tail, which faults the VM without
     * repeating the service: the midnight flag was consumed once and AL
     * keeps it. PM32 (PM16 wraps at 64 KiB). Its own VM: the fault ends it. */
    {
        struct dosvm *v = dpmi_vm(true); v86_start(); enter(v, true);
        uint32_t edge = 0x1FFFFu - 1;
        perfdos_code(v, true, 0x1FFFFu, edge); perfdos_settled(v);
        const uint8_t last[] = {0xCD, 0x1A};
        CHECK(!dosvm_write(v, seg_base(v, cur.tf.cs) + edge, last, sizeof(last)));
        time_ticks(v, 99); v->midnight = 1; uint8_t one = 1; CHECK(!dosvm_write(v, 0x470, &one, 1));
        cur.tf.eax = 0xBEEF0000; cur.tf.eflags = V86_IF | 2; v->monitor.vif = true; v->dpmi.shadow = false;
        CHECK(!perfdos_fast(v, 0x1Au << 3 | 2) && v->fast_retired && !v->midnight && (cur.tf.eax & 0xFF) == 1);
        v->midnight = 0; uint8_t zero = 0; CHECK(!dosvm_write(v, 0x470, &zero, 1));
        step(v, 13, 0x1Au << 3 | 2);
        CHECK(left && v->info.state == DOSVM_STOPPING && v->info.reason == DOSVM_FAULT && v->info.fault_vector == 13);
        CHECK(!v->midnight && (cur.tf.eax & 0xFF) == 1 && (uint16_t)cur.tf.edx == 99);
        destroy(v, true); empty();
    }
    test_perfdos_limits();
    puts("perfdos: PM16/PM32 time, mouse/wheel and CLI/STI match ordinary exits; hooks, flags saves, TF, reschedule, holds, midnight, tracker and IRQ tail PASS");
    puts("PASS fx-claude-dosperf: AH=2Ch inside a traced CLI region keeps/drops the proof as the ordinary route, refuses with an IRQ pending; INT 1Ah AH=00h entry service equals the reflected BIOS stub, hooked IVT/other functions refused");
    puts("PASS fx-claude-dosperf review: INT 1Ah with IF clear at held/left proof boundaries and with an IRQ pending, midnight consumed once, CLI/time/STI loop with IRQ0 pending matches the ordinary route, invalid successor consumes once");
}
