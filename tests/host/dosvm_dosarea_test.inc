/* fx-dosarea: a DPMI client's own protected-mode INT 21h/1Ah/33h handler
 * reached at trap entry. T23 da2b6d17, Warcraft II intro (full screen):
 * INT 21h AH=2Ch from PM about 8,500 times a second, every call refused by
 * the entry route at its hooked-vector gate (control_refused hooked=42422
 * per 5 s window: DOS/4GW hooks INT 21h) and delivered to the hook on the
 * ordinary route at 29.7 us a call (vm_perf_cost pm_int 42,493 exits,
 * 1,264 ms per 5 s; vm_perf_phase 2.4/12.3/0/13.2/3.0 us). The ordinary
 * route's work for such an INT is software_int -> dpmi_pm_interrupt: an
 * IRET frame on the client's stack and CS:EIP from the client's vector.
 * The entry route must leave the same frame, stack bytes, virtual IF, IF
 * proof and decode seed, and must refuse (no state changed) whatever it
 * cannot deliver. Included by dosvm_test.c after dosvm_perfdos_test.inc.
 * SPDX-License-Identifier: GPL-2.0-only */
/* The 16 bytes below a frame's stack pointer before the INT. */
static void dosarea_stack(struct dosvm *v, const struct v86_frame *at, uint8_t out[16])
{
    CHECK(!dosvm_read(v, seg_base(v, (uint16_t)at->tf.user_ss) + at->tf.user_esp - 16, out, 16));
}
static void dosarea_stack_put(struct dosvm *v, const struct v86_frame *at, const uint8_t in[16])
{
    CHECK(!dosvm_write(v, seg_base(v, (uint16_t)at->tf.user_ss) + at->tf.user_esp - 16, in, 16));
}
static void test_dosarea_hooked(void)
{
    unsigned delivered = 0;
    for (unsigned bits = 0; bits < 2; bits++) {
        struct dosvm *v = dpmi_vm(true); v86_start(); enter(v, bits != 0);
        perfdos_code(v, bits != 0, bits ? 0x1FFFFu : 0xFFFFu, bits ? 0x10105u : 0x105u);
        perfdos_settled(v);
        uint32_t ip = cur.tf.eip, hook = ip + 0x40;
        const uint8_t code[] = {0xCD, 0x21, 0x90, 0xCD, 0x1A, 0x90, 0xCD, 0x33, 0x90};
        const uint8_t iret = 0xCF;
        uint32_t base = seg_base(v, (uint16_t)cur.tf.cs);
        CHECK(!dosvm_write(v, base + ip, code, sizeof(code)) && !dosvm_write(v, base + hook, &iret, 1));
        kernel_int21 = (uint32_t)DOS_SEG << 16;
        time_ticks(v, 1000);
        const struct v86_frame initial = cur;
        static const uint8_t vectors[] = {0x21, 0x1A, 0x33};
        static const uint16_t ax[] = {0x2C00, 0x0000, 0x0003};
        for (unsigned k = 0; k < 3; k++) for (unsigned held = 0; held < 3; held++) {
            /* held 0: IF set; 1: IF clear, proof at the INT; 2: IF clear,
             * proof left behind (the client moved on): dropped by both. */
            uint8_t n = vectors[k];
            struct dpmi_vec saved = v->dpmi.vec[n];
            v->dpmi.vec[n] = (struct dpmi_vec){hook, (uint16_t)initial.tf.cs};
            struct v86_frame start = initial;
            start.tf.eip = ip + 3 * k; start.tf.eax = 0xBEEF0000u | ax[k];
            start.tf.ecx = 0xCAFE0000; start.tf.edx = 0xFACE0000; start.tf.eflags = V86_IF | 2;
            uint8_t before[16], ordinary[16], fast[16];
            struct v86_frame expected;
            bool vif = false, traced = false, live = false;
            uint32_t trace_eip = 0;
            unsigned depth = v->dpmi.depth;
            for (unsigned route = 0; route < 2; route++) {
                cur = start;
                /* held: Warcraft II polls inside its own CLI region; the
                 * proof sits at the INT exactly as in the AH=2Ch test. */
                v->monitor.vif = !held; v->dpmi.shadow = false;
                v->dpmi.if_traced = v->dpmi.if_trace_live = held != 0;
                v->dpmi.if_trace_cs = (uint16_t)cur.tf.cs; v->dpmi.if_trace_eip = cur.tf.eip - (held == 2);
                v->dpmi.if_trace_ss = (uint16_t)cur.tf.user_ss; v->dpmi.if_trace_esp = cur.tf.user_esp;
                v->dpmi.if_trace_depth = (uint8_t)v->dpmi.depth; v->dpmi.if_trace_client = (uint8_t)v->dpmi.clients;
                if (!route) dosarea_stack(v, &start, before);
                else dosarea_stack_put(v, &start, before);
                unsigned fast_count = v->perf.fast_exits, hooked = v->perf.control_fast[9];
                unsigned time_count = v->perf.control_fast[1], mouse_count = v->perf.control_fast[2];
                if (!route) step(v, 13, (uint32_t)n << 3 | 2);
                else {
                    CHECK(perfdos_fast(v, (uint32_t)n << 3 | 2));
                    CHECK(v->perf.fast_exits == fast_count + 1 && v->perf.control_fast[9] == hooked + 1);
                    CHECK(v->perf.control_fast[1] == time_count && v->perf.control_fast[2] == mouse_count);
                    delivered++;
                }
                CHECK(!left && cur.tf.cs == initial.tf.cs && cur.tf.eip == hook && v->dpmi.depth == depth);
                /* The hook, not the monitor, answers: registers untouched. */
                CHECK(cur.tf.eax == start.tf.eax && cur.tf.ecx == start.tf.ecx && cur.tf.edx == start.tf.edx);
                CHECK(cur.tf.user_esp == start.tf.user_esp - (bits ? 12u : 6u));
                CHECK(v->dpmi.decode_cs == cur.tf.cs && v->dpmi.decode_eip == cur.tf.eip);
                dosarea_stack(v, &start, route ? fast : ordinary);
                if (!route) {
                    expected = cur; vif = v->monitor.vif; traced = v->dpmi.if_traced;
                    live = v->dpmi.if_trace_live; trace_eip = v->dpmi.if_trace_eip;
                    CHECK(vif == !held);
                    if (held) CHECK(traced == (held == 1));
                } else {
                    CHECK(!memcmp(&cur, &expected, sizeof(cur)) && !memcmp(ordinary, fast, sizeof(fast)));
                    CHECK(v->monitor.vif == vif && v->dpmi.if_traced == traced &&
                          v->dpmi.if_trace_live == live && v->dpmi.if_trace_eip == trace_eip);
                }
                /* The return frame: EIP after the INT, the caller's CS, flags. */
                uint32_t frame[3] = {0};
                if (bits) memcpy(frame, (route ? fast : ordinary) + 4, 12);
                else for (unsigned w = 0; w < 3; w++) {
                    uint16_t x; memcpy(&x, (route ? fast : ordinary) + 10 + 2 * w, 2); frame[w] = x;
                }
                CHECK(frame[0] == start.tf.eip + 2 && (uint16_t)frame[1] == (uint16_t)start.tf.cs);
            }
            v->dpmi.vec[n] = saved;
        }
        /* Refusals leave everything as it was for the ordinary route. */
        for (unsigned guard = 0; guard < 5; guard++) {
            cur = initial; cur.tf.eip = ip; cur.tf.eax = 0xBEEF2C00;
            v->monitor.vif = true; v->dpmi.shadow = false; v->dpmi.if_traced = v->dpmi.if_trace_live = false;
            struct dpmi_vec saved = v->dpmi.vec[0x21];
            v->dpmi.vec[0x21] = (struct dpmi_vec){hook, (uint16_t)initial.tf.cs};
            if (guard == 0) v->dpmi.vec[0x21].sel = (uint16_t)(initial.tf.cs + 0x40); /* not a live selector */
            if (guard == 1) v->dpmi.vec[0x21] = (struct dpmi_vec){DPMI_PM_INT + 0x22, DPMI_HOST_CS};
            if (guard == 2) g_need_resched = true;
            if (guard == 3) { v->monitor.vif = false; v->monitor.pic[0].imr = 0xFE; v86_irq_raise(&v->monitor, 0); }
            if (guard == 4) { uint8_t prefix[3] = {0x66, 0xCD, 0x21}; CHECK(!dosvm_write(v, base + ip + 0x60, prefix, 3)); cur.tf.eip = ip + 0x60; }
            uint8_t stack[16]; dosarea_stack(v, &cur, stack);
            struct v86_frame was = cur;
            unsigned refused = v->perf.control_fast[6], form = v->perf.control_fast[7], hooked = v->perf.control_fast[9];
            CHECK(!perfdos_fast(v, 0x21u << 3 | 2) && !v->fast_retired);
            CHECK(!memcmp(&cur, &was, sizeof(cur)) && v->perf.control_fast[9] == hooked);
            uint8_t after[16]; dosarea_stack(v, &was, after);
            CHECK(!memcmp(stack, after, sizeof(after)));
            CHECK(v->perf.control_fast[6] == refused + (guard < 2) && v->perf.control_fast[7] == form + (guard == 4));
            g_need_resched = false; v->dpmi.vec[0x21] = saved;
            v->monitor.pic[0].irr = 0; v->monitor.pic[0].imr = 0xFF; v->monitor.vif = true;
        }
        /* item 2 question 3: the AH=2Ch the default handler serves advances
         * with the BIOS tick count, as MS-DOS/FreeDOS (55 ms steps of 5-6
         * hundredths), never stalls between ticks it has seen. */
        unsigned last = 0;
        for (unsigned t = 0; t < 40; t++) {
            time_ticks(v, 1000 + t);
            struct v86_frame q = initial; q.tf.eax = 0x2C00;
            CHECK(dosvm_dos_time(v, &q));
            unsigned cs100 = ((q.tf.ecx >> 8) & 255) * 360000u + (q.tf.ecx & 255) * 6000u +
                             ((q.tf.edx >> 8) & 255) * 100u + (q.tf.edx & 255);
            if (t) CHECK(cs100 - last == 5 || cs100 - last == 6);
            last = cs100;
        }
        kernel_int21 = 0; destroy(v, true); empty();
    }
    /* T23 model of the figure (not a host timing): the ordinary route's
     * phases above sum to 30.9 us a call; an entry-route exit on the same
     * trial costs 6.9 us (vm_perf_phase pm_flags 0.8/3.1/0/0.15/2.9). At
     * the intro's 8,500 calls a second: 263 ms -> 59 ms of monitor time. */
    printf("fx-dosarea hooked PM INT: %u deliveries at trap entry, frames/stack/IF proof identical; "
           "T23 model 8500 calls/s x 30.9 us = 263 ms/s -> x 6.9 us = 59 ms/s PASS\n", delivered);
}
