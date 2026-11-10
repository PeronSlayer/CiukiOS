/* fx-exitcost (docs/directives/fx-exitcost.md, T23 trial 93d20d3f): the OPL,
 * PIC and PIT byte ports retire at trap entry (dosvm_trap_fast) with exactly
 * the state the lean path leaves; the ISA delay of a retired access reaches
 * the PIT at the next sync, once per access; sampled exits report their
 * phases (vm_perf_phase). Production monitor, fake trap transport.
 * Included by dosvm_test.c. SPDX-License-Identifier: GPL-2.0-only */

struct exitcost_state {
    uint16_t opl_regs[512], opl_address;
    uint32_t opl_writes, event_writes, eip, eax;
    struct v86_pic pic[2];
    struct dosvm_pit_channel pit[3];
    uint64_t pit_us, pit_clocks, insn_in, insn_out, edges;
    uint32_t cost_io, cost_pic, gp;
    bool decode_valid; uint16_t decode_cs; uint32_t decode_eip;
};
static void exitcost_capture(struct dosvm *v, struct exitcost_state *s)
{
    memset(s, 0, sizeof(*s));
    for (unsigned i = 0; i < 512; i++) s->opl_regs[i] = v->audio.opl.regs[i];
    s->opl_address = v->audio.opl.address; s->opl_writes = v->audio.opl_writes;
    s->event_writes = v->audio.q.event_writes;
    s->eip = cur.tf.eip; s->eax = cur.tf.eax;
    memcpy(s->pic, v->monitor.pic, sizeof(s->pic));
    memcpy(s->pit, v->pit.channel, sizeof(s->pit));
    s->pit_us = v->pit.us; s->pit_clocks = v->pit.clocks; s->edges = v->pit.edges;
    s->insn_in = v->monitor.stats.insn[V86_IN]; s->insn_out = v->monitor.stats.insn[V86_OUT];
    s->cost_io = v->perf.cost_count[DOSVM_COST_IO]; s->cost_pic = v->perf.cost_count[DOSVM_COST_PIT_PIC];
    s->gp = v->perf.exits[0];
    s->decode_valid = v->dpmi.decode_valid; s->decode_cs = v->dpmi.decode_cs; s->decode_eip = v->dpmi.decode_eip;
}
/* Duke Nukem 3D's music path: Apogee Sound System AL_SendOutputToPort
 * (AL_MIDI.C: OUT port,reg; six IN port; OUT port+1,data; 27 IN port) to
 * both banks of the SB16's OPL3 (220h, 222h), then the AdLib status port,
 * a PIC EOI and IMR read, and a PIT latch and counter read. Each exit runs
 * through trap entry (entry) or dosvm_trap (the lean path); the VM clock is
 * calibrated and frozen, so the PIT advances by the retired ISA cycles only. */
static void exitcost_replay(bool pm, bool entry, struct exitcost_state *out, unsigned *fast)
{
    uint64_t rate = g_tsc_per_ms, tsc = fake_tsc;
    g_tsc_per_ms = 1130000; fake_tsc = 1ull << 42;
    struct dosvm *v = fx27_vm(pm);
    dosvm_pit_init(v); dosvm_opl_init(v);
    v->monitor.vif = false; v->dpmi.if_armed = false; v->dpmi.return_steps = 0;
    /* fx-wc2-pmflags: an OPL write starts a run too (dosvm_opl_poll.inc),
     * so the byte after the OUT is CLD, which no run retires: every access
     * of this replay stays its own exit, as the sequence below requires. */
    const uint8_t code[] = {0xEE, 0xFC, 0xEC, 0x90, 0xE6, 0x20, 0x90, 0xE4, 0x21, 0x90,
                            0xE6, 0x43, 0x90, 0xE4, 0x40, 0x90};
    CHECK(!dosvm_write(v, fx27_linear(pm), code, sizeof(code)));
    uint32_t base = fx27_code(pm);
    *fast = 0;
    struct exitcost_access { uint8_t at; uint16_t dx; uint8_t al; } seq[160];
    unsigned n = 0;
    for (unsigned bank = 0; bank < 2; bank++) {
        uint16_t port = bank ? 0x222 : 0x220;
        for (unsigned w = 0; w < 2; w++) {
            seq[n++] = (struct exitcost_access){0, port, (uint8_t)(w ? 0xB0 : 0x20)};
            for (unsigned i = 0; i < 6; i++) seq[n++] = (struct exitcost_access){2, port, 0};
            seq[n++] = (struct exitcost_access){0, (uint16_t)(port + 1), (uint8_t)(w ? 0x31 : 0x01)};
            for (unsigned i = 0; i < 27; i++) seq[n++] = (struct exitcost_access){2, port, 0};
        }
    }
    seq[n++] = (struct exitcost_access){2, 0x388, 0};
    seq[n++] = (struct exitcost_access){4, 0, 0x20};
    seq[n++] = (struct exitcost_access){7, 0, 0};
    seq[n++] = (struct exitcost_access){10, 0, 0x00};
    seq[n++] = (struct exitcost_access){13, 0, 0};
    CHECK(n <= ARRAY_SIZE(seq));
    for (unsigned i = 0; i < n; i++) {
        cur.tf.eip = base + seq[i].at; cur.tf.edx = seq[i].dx; cur.tf.eax = seq[i].al;
        uint32_t next = cur.tf.eip + (seq[i].at >= 4 ? 2 : 1);
        if (entry) *fast += step_entry(v); else step(v, 13, 0);
        CHECK(!left && cur.tf.eip == next && !v->pit.io_delay_us);
    }
    exitcost_capture(v, out);
    out->eip = cur.tf.eip; out->eax = cur.tf.eax;
    destroy(v, true); empty();
    g_tsc_per_ms = rate; fake_tsc = tsc;
}
static void test_exitcost_fast_ports(void)
{
    for (unsigned pm = 0; pm < 2; pm++) {
        struct exitcost_state lean, fast;
        unsigned none = 0, taken = 0;
        exitcost_replay(pm, false, &lean, &none);
        exitcost_replay(pm, true, &fast, &taken);
        /* The four imm8 sites (EOI, IMR, latch, counter) are learned by
         * their first, lean exit: 141 of 145 exits at trap entry. */
        CHECK(!none && taken == 141);
        CHECK(!memcmp(&lean, &fast, sizeof(lean)));
        /* 140 OPL accesses and the AdLib status read: one ISA microsecond
         * each, nothing else (the clock is frozen). */
        CHECK(fast.pit_us == 141 && fast.opl_writes == 4 && fast.opl_regs[0x20] == 0x01);
        /* Bank-1 indexes reach array 0 while NEW is clear (OPL2 mode). */
        CHECK(fast.opl_regs[0xB0] == 0x31 && fast.cost_io == 141 && fast.cost_pic == 4);
    }
    /* Refused at entry with nothing changed: a PUSHF, a word IN, a PIT read
     * an INs burst could continue, a PIT counter write, an STI shadow. */
    struct dosvm *v = fx27_vm(false);
    const uint8_t code[] = {0x9C, 0x90, 0xED, 0x90, 0xE4, 0x40, 0xE4, 0x40, 0xE6, 0x40, 0x90, 0xEC, 0x90};
    CHECK(!dosvm_write(v, fx27_linear(false), code, sizeof(code)));
    for (unsigned k = 0; k < 5; k++) {
        static const uint8_t at[] = {0, 2, 4, 8, 11};
        cur.tf.eip = at[k]; cur.tf.edx = 0x220; cur.tf.eax = 0;
        if (k == 4) { v->monitor.shadow = true; v->monitor.shadow_cs = (uint16_t)(cur.tf.cs - 1);
                      v->monitor.shadow_ip = v->monitor.shadow_next = 0x10; }
        struct v86_frame hw = cur; hw.tf.vector = 13; hw.tf.err = 0;
        g_current = v->task; v->continuation = 0x12345678; cpu_flags = 0;
        struct exitcost_state before, after;
        exitcost_capture(v, &before);
        unsigned fast0 = v->perf.fast_exits;
        CHECK(!dosvm_trap_fast(&hw.tf) && !v->fast_retired && !v->perf.io_raw);
        CHECK(hw.tf.eip == cur.tf.eip && hw.tf.eax == cur.tf.eax);
        exitcost_capture(v, &after);
        CHECK(!memcmp(&before, &after, sizeof(before)) && v->perf.fast_exits == fast0);
        g_current = &caller; sti();
        v->monitor.shadow = false;
    }
    /* An EOI that exposes a pending IRQ: retired at entry once, then the
     * ordinary tail delivers it with the PIC's cause (lean_io's result 2). */
    const uint8_t eoi[] = {0xE6, 0x20, 0x90};
    CHECK(!dosvm_write(v, fx27_linear(false) + 0x20, eoi, sizeof(eoi)));
    v->monitor.pic[0].imr = 0xFC; v->monitor.pic[0].isr = 1; v->monitor.pic[0].irr = 2;
    unsigned irqs = v->monitor.stats.delivered[1], pic = v->perf.cost_count[DOSVM_COST_PIT_PIC];
    unsigned fast0 = v->perf.fast_exits;
    cur.tf.eip = 0x20; cur.tf.eax = 0x20;
    CHECK(!step_entry(v));
    CHECK(v->monitor.stats.delivered[1] == irqs + 1 && v->perf.fast_exits == fast0 &&
          v->perf.cost_count[DOSVM_COST_PIT_PIC] == pic + 1 && !(v->monitor.pic[0].isr & 1));
    destroy(v, true); empty();
    puts("fx-exitcost trap-entry ports: Apogee AL_SendOutputToPort on both OPL3 banks, 388h, PIC EOI/IMR and a PIT latch/read (V86 and PM32) leave the lean path's state; one ISA microsecond per access reaches the PIT; PUSHF, word IN, a burstable PIT read, a PIT write and a shadow refused unchanged; an EOI exposing an IRQ gets the ordinary tail PASS");
}
/* Every DOSVM_PHASE_EVERY-th exit is timed by phase; the window's report
 * names the costliest causes with the sampled exits per route. */
static uint64_t exitcost_clock;
static uint64_t exitcost_moving(void) { return exitcost_clock += 97; }
static void test_exitcost_phases(void)
{
    uint64_t rate = g_tsc_per_ms, (*hook)(void) = tsc_clock_hook;
    exitcost_clock = 1ull << 42; tsc_clock_hook = exitcost_moving; g_tsc_per_ms = 1130000;
    struct dosvm *v = fx27_vm(false);
    dosvm_pit_init(v); dosvm_opl_init(v);
    v->monitor.vif = false;
    const uint8_t code[] = {0xEC, 0x90, 0x9C, 0x90};
    CHECK(!dosvm_write(v, fx27_linear(false), code, sizeof(code)));
    v->perf.report_tick = g_ticks;
    v->perf.phase_seq = 0;
    for (unsigned i = 0; i < 64; i++) { cur.tf.eip = 0; cur.tf.edx = 0x220; CHECK(step_entry(v)); }
    for (unsigned i = 0; i < 64; i++) {
        cur.tf.eip = 2; cur.tf.user_esp = 0x1000; step(v, 13, 0); CHECK(!left && cur.tf.eip == 3);
    }
    CHECK(!v->perf.phase_on);
    phase_row_count = 0;
    g_ticks += DOSVM_PERF_INTERVAL; sti();
    dosvm_perf_report(v);
    CHECK(phase_row_count == 2);
    unsigned fast, lean, ordinary;
    unsigned long long ns[5];
    for (unsigned r = 0; r < 2; r++) {
        const char *row = strstr(phase_rows[r], "cause=");
        CHECK(row);
        bool io = !strncmp(row, "cause=io ", 9);
        CHECK(io || !strncmp(row, "cause=rm_pushf ", 15));
        CHECK(sscanf(strstr(row, "exits="), "exits=%u/%u/%u ns=%llu/%llu/%llu/%llu/%llu",
                     &fast, &lean, &ordinary, &ns[0], &ns[1], &ns[2], &ns[3], &ns[4]) == 8);
        CHECK(fast + lean + ordinary == 8 && (io ? fast == 8 : ordinary == 8));
        CHECK(ns[1] && ns[4] && (io ? ns[2] && !ns[3] : ns[3] && !ns[2]));
    }
    destroy(v, true); empty();
    tsc_clock_hook = hook; g_tsc_per_ms = rate;
    puts("fx-exitcost phase records: one exit in eight timed; status reads report trap-entry exits with dispatch, handler and return time, PUSHF ordinary exits with dispatch, tail and return time PASS");
}
static void test_exitcost(void)
{
    test_exitcost_fast_ports();
    test_exitcost_phases();
}
