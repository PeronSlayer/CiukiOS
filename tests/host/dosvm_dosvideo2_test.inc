/* fx-dosvideo round 2 (docs/directives/fx-dosvideo.md, T23 5aa45cc4,
 * Warcraft II intro in full screen): the timer read of an 8254 latch
 * command and two counter reads retires in one trap-entry exit, and the
 * stutter records (vm_perf_sched, vm_perf_irqlat, vm_perf_ifs,
 * vm_perf_frames, vm_perf_site) count what they state. Synthetic code with
 * the instruction shapes of timer-read routines (no game bytes), run on the
 * production monitor with libcvx as the CPU for the instructions that do
 * not trap, through the reference route (every port cycle an ordinary
 * exit), dosvm_trap (lean) and trap entry, as fx-oplpoll's shapes are.
 * Included by dosvm_test.c. SPDX-License-Identifier: GPL-2.0-only */

/* T23 5aa45cc4 window n=15 (vm_perf_port): the 43h latch at trap entry
 * 283594 us / 34877 exits, the 40h read pair on the lean burst 856358 us /
 * 35571 exits. The model the time bound below uses. */
#define PITRUN_FAST_NS 8131u
#define PITRUN_LEAN_NS 24074u

struct pitrun_case {
    const char *name;
    bool pm;
    const uint8_t *code;
    unsigned len;
    uint32_t edx;
    void (*setup)(struct dosvm *);
    unsigned reads, ref_exits, lean_exits, entry_exits;
    bool irq;                       /* an IRQ boundary inside: counts unchecked */
};
struct pitrun_result {
    struct oplpoll_state s;
    struct oplpoll_obs o;
    unsigned fast, runs;
};
/* The oscillator is frozen during a route (no PIT ISA delay): before the
 * loop it runs 1234 us, so every read returns the same mid-period count,
 * which the direct latch read below gives (the byte order check). */
static uint16_t pitrun_count;
static void pitrun_advance(struct dosvm *v)
{
    dosvm_pit_io_delay(v, 1234); dosvm_pit_sync(v);
    device_out(v, 0x43, 0);
    pitrun_count = device_in(v, 0x40); pitrun_count |= (uint16_t)(device_in(v, 0x40) << 8);
}
/* IRQ 0 pending with virtual IF set when the run starts (V86 IVT 08h: IRET
 * at IRET_SEG:0): every route delivers it after the latch command, at the
 * same boundary; the trap-entry run stops there. */
static void pitrun_irq_pending(struct dosvm *v)
{
    oplpoll_irq_deliver(v);
    dosvm_pit_io_delay(v, 100); dosvm_pit_sync(v);
    CHECK(v->monitor.pic[0].irr & 1u);
}

static void pitrun_route(const struct pitrun_case *k, unsigned mode, struct pitrun_result *r)
{
    uint64_t rate = g_tsc_per_ms, tsc = fake_tsc;
    g_tsc_per_ms = 1130000; fake_tsc = 1ull << 42;      /* calibrated and frozen: ISA time only */
    struct dosvm *v = fx27_vm(k->pm);
    dosvm_pit_init(v); dosvm_opl_init(v);
    /* Warcraft II's divisor (vm_perf_service pit=1000/5966): 200 Hz, mode 2. */
    device_out(v, 0x43, 0x34); device_out(v, 0x40, 5966 & 255); device_out(v, 0x40, 5966 >> 8);
    v->monitor.vif = false; v->dpmi.if_armed = false; v->dpmi.return_steps = 0;
    CHECK(!dosvm_write(v, fx27_linear(k->pm) + 0x100, k->code, k->len));
    cur.tf.eip = fx27_code(k->pm) + 0x100;
    cur.tf.eax = cur.tf.ebx = cur.tf.esi = cur.tf.edi = cur.tf.ebp = 0;
    cur.tf.ecx = k->reads; cur.tf.edx = k->edx;
    cur.tf.eflags &= ~0x8D5u;
    if (!k->pm) { cur.tf.user_ss = 0x2000; cur.tf.user_esp = 0x1000; }
    pitrun_advance(v);
    if (k->setup) k->setup(v);
    unsigned fast0 = v->perf.fast_exits, runs0 = v->cad.w[v->cad.bank].pit_run;
    oplpoll_exec(v, cur.tf.cs, fx27_code(k->pm) + 0x100 + k->len - 1, mode, &r->o);
    oplpoll_capture(v, &r->s);
    r->fast = v->perf.fast_exits - fast0; r->runs = v->cad.w[v->cad.bank].pit_run - runs0;
    destroy(v, true); empty();
    g_tsc_per_ms = rate; fake_tsc = tsc;
}
static void pitrun_check(const struct pitrun_case *k)
{
    struct pitrun_result ref, lean, entry;
    pitrun_route(k, OPLPOLL_REF, &ref);
    pitrun_route(k, OPLPOLL_LEAN, &lean);
    pitrun_route(k, OPLPOLL_ENTRY, &entry);
    bool same = !memcmp(&ref.s, &lean.s, sizeof(ref.s)) && !memcmp(&ref.s, &entry.s, sizeof(ref.s));
    bool irq = ref.o.irq == lean.o.irq && ref.o.irq == entry.o.irq && (!ref.o.irq ||
        (ref.o.irq_eip == lean.o.irq_eip && ref.o.irq_eip == entry.o.irq_eip &&
         ref.o.irq_ecx == lean.o.irq_ecx && ref.o.irq_ecx == entry.o.irq_ecx));
    bool counts = k->irq ? entry.o.exits <= lean.o.exits && ref.o.irq :
        ref.o.exits == k->ref_exits && lean.o.exits == k->lean_exits && entry.o.exits == k->entry_exits &&
        entry.fast == entry.o.exits && (uint16_t)ref.s.r[0] == pitrun_count && pitrun_count;
    /* The T23 cost model: trap-entry exits at the 43h latch's cost, the
     * others at the lean read pair's. Bound: 10 us per timer read (before:
     * one exit of each, 32.2 us). */
    uint64_t model_ns = (uint64_t)entry.fast * PITRUN_FAST_NS + (uint64_t)(entry.o.exits - entry.fast) * PITRUN_LEAN_NS;
    uint64_t per_read = model_ns / k->reads;
    bool bound = k->irq || per_read <= 10000;
    printf("fx-dosvideo pit-run %s %s: exits ref=%u lean=%u entry=%u (expected %u/%u/%u), entry fast=%u runs=%u, model %llu ns/read, ax=%04x count=%04x%s %s\n",
           k->pm ? "PM32" : "V86", k->name, ref.o.exits, lean.o.exits, entry.o.exits,
           k->ref_exits, k->lean_exits, k->entry_exits, entry.fast, entry.runs, (unsigned long long)per_read,
           ref.s.r[0] & 0xFFFF, pitrun_count, ref.o.irq ? " irq-boundary" : "", same && irq && counts && bound ? "PASS" : "FAIL");
    if (!same)
        for (unsigned i = 0; i < 8; i++)
            if (ref.s.r[i] != lean.s.r[i] || ref.s.r[i] != entry.s.r[i])
                printf("  r%u ref=%08x lean=%08x entry=%08x\n", i, ref.s.r[i], lean.s.r[i], entry.s.r[i]);
    if (!same) printf("  eip %08x/%08x/%08x flags %08x/%08x/%08x pit_us %llu/%llu/%llu in %llu/%llu/%llu\n",
                      ref.s.eip, lean.s.eip, entry.s.eip, ref.s.flags, lean.s.flags, entry.s.flags,
                      (unsigned long long)ref.s.pit_us, (unsigned long long)lean.s.pit_us, (unsigned long long)entry.s.pit_us,
                      (unsigned long long)ref.s.insn_in, (unsigned long long)lean.s.insn_in, (unsigned long long)entry.s.insn_in);
    if (!irq) printf("  irq ref=%u/%08x/%08x lean=%u/%08x/%08x entry=%u/%08x/%08x\n",
                     ref.o.irq, ref.o.irq_eip, ref.o.irq_ecx, lean.o.irq, lean.o.irq_eip, lean.o.irq_ecx,
                     entry.o.irq, entry.o.irq_eip, entry.o.irq_ecx);
    CHECK(same); CHECK(irq); CHECK(counts); CHECK(bound);
}
static void test_dosvideo_pitrun(void)
{
    oplpoll_rate = g_tsc_per_ms; oplpoll_tsc = fake_tsc;
    enum { READS = 20 };
    /* A: L: mov al,0; out 43h,al; jmp $+2; in al,40h; mov ah,al; in al,40h;
     * xchg ah,al; mov ebx,eax; dec ecx; jnz L; nop. */
    struct oplpoll_code a = {0};
    unsigned l = a.n;
    oc(&a, 2, 0xB0, 0x00); oc(&a, 2, 0xE6, 0x43); oc(&a, 2, 0xEB, 0x00); oc(&a, 2, 0xE4, 0x40);
    oc(&a, 2, 0x88, 0xC4); oc(&a, 2, 0xE4, 0x40); oc(&a, 2, 0x86, 0xC4); oc(&a, 2, 0x89, 0xC3);
    oc(&a, 1, 0x49); oc_jcc(&a, 0x75, l); oc(&a, 1, 0x90);
    /* B: a zeroed accumulator before the read (xor eax,eax), MOV AH,AL in
     * its 8A form and XCHG in its E0 form. */
    struct oplpoll_code b = {0};
    l = b.n;
    oc(&b, 2, 0xB0, 0x00); oc(&b, 2, 0xE6, 0x43); oc(&b, 2, 0x31, 0xC0); oc(&b, 2, 0xE4, 0x40);
    oc(&b, 2, 0x8A, 0xE0); oc(&b, 2, 0xE4, 0x40); oc(&b, 2, 0x86, 0xE0);
    oc(&b, 2, 0x89, 0xC3); oc(&b, 1, 0x49); oc_jcc(&b, 0x75, l); oc(&b, 1, 0x90);
    /* C: no filler, MOV AH,AL in its 8A form (not a burst setup). */
    struct oplpoll_code c = {0};
    l = c.n;
    oc(&c, 2, 0xB0, 0x00); oc(&c, 2, 0xE6, 0x43); oc(&c, 2, 0xE4, 0x40); oc(&c, 2, 0x8A, 0xE0);
    oc(&c, 2, 0xE4, 0x40); oc(&c, 2, 0x86, 0xE0); oc(&c, 2, 0x89, 0xC3);
    oc(&c, 1, 0x49); oc_jcc(&c, 0x75, l); oc(&c, 1, 0x90);
    /* D (V86): mov dx,43h; mov al,0; out dx,al; mov dx,40h; in al,dx;
     * mov ah,al; in al,dx; xchg ah,al; mov bx,ax; dec cx; jnz; nop. */
    struct oplpoll_code d = {0};
    l = d.n;
    oc(&d, 3, 0xBA, 0x43, 0x00); oc(&d, 2, 0xB0, 0x00); oc(&d, 1, 0xEE); oc(&d, 3, 0xBA, 0x40, 0x00);
    oc(&d, 1, 0xEC); oc(&d, 2, 0x88, 0xC4); oc(&d, 1, 0xEC); oc(&d, 2, 0x86, 0xC4); oc(&d, 2, 0x89, 0xC3);
    oc(&d, 1, 0x49); oc_jcc(&d, 0x75, l); oc(&d, 1, 0x90);
    /* E: A's run beside the PIC (in al,21h after the pair): the lean burst
     * keeps that route, the trap-entry run never takes it. */
    struct oplpoll_code e = {0};
    l = e.n;
    oc(&e, 2, 0xB0, 0x00); oc(&e, 2, 0xE6, 0x43); oc(&e, 2, 0xE4, 0x40); oc(&e, 2, 0x88, 0xC4);
    oc(&e, 2, 0xE4, 0x40); oc(&e, 2, 0xE4, 0x21); oc(&e, 2, 0x89, 0xC3);
    oc(&e, 1, 0x49); oc_jcc(&e, 0x75, l); oc(&e, 1, 0x90);
    const struct pitrun_case cases[] = {
        {"latch, jmp $+2, read pair", true, a.b, a.n, 0x40, 0, READS, 3 * READS, 2 * READS, READS, false},
        {"latch, xor eax,eax, read pair", true, b.b, b.n, 0x40, 0, READS, 3 * READS, 3 * READS, READS, false},
        {"latch, read, 8A mov ah,al, read", true, c.b, c.n, 0x40, 0, READS, 3 * READS, 2 * READS, READS, false},
        {"DX forms", false, d.b, d.n, 0x43, 0, READS, 3 * READS, READS, READS, false},
        {"V86 latch, jmp $+2, read pair", false, a.b, a.n, 0x40, 0, READS, 3 * READS, 2 * READS, READS, false},
        {"IRQ 0 pending at the latch", false, a.b, a.n, 0x40, pitrun_irq_pending, READS, 0, 0, 0, true},
    };
    for (unsigned i = 0; i < ARRAY_SIZE(cases); i++) pitrun_check(&cases[i]);
    /* E: the PIC read after the pair: the old routes, unchanged counts. */
    const struct pitrun_case pic = {"pair then PIC read (lean burst kept)", true, e.b, e.n, 0x40, 0, READS, 4 * READS, READS, READS, false};
    struct pitrun_result lean, entry;
    pitrun_route(&pic, OPLPOLL_LEAN, &lean);
    pitrun_route(&pic, OPLPOLL_ENTRY, &entry);
    printf("fx-dosvideo pit-run PM32 %s: exits lean=%u entry=%u fast=%u %s\n", pic.name, lean.o.exits, entry.o.exits,
           entry.fast, lean.o.exits == READS && entry.o.exits == READS && !entry.fast && !memcmp(&lean.s, &entry.s, sizeof(lean.s)) ? "PASS" : "FAIL");
    CHECK(lean.o.exits == READS && entry.o.exits == READS && !entry.fast && !memcmp(&lean.s, &entry.s, sizeof(lean.s)));
}

/* The stutter records, through the production reporter. */
static char cad_rows[7][256];
static void cad_capture(const char *wire)
{
    static const char *const groups[7] = {"group=vm_perf_sched ", "group=vm_perf_irqlat ", "group=vm_perf_ifs ",
                                          "group=vm_perf_frames ", "group=vm_perf_site ",
                                          "group=vm_perf_preempt ", "group=vm_perf_preempt_by "};   /* fx-duke3dperf r3 */
    for (unsigned i = 0; i < 7; i++) if (strstr(wire, groups[i])) strcpy(cad_rows[i], wire);
}
static void test_dosvideo_records(void)
{
    uint64_t rate = g_tsc_per_ms, tsc = fake_tsc;
    g_tsc_per_ms = 1000000; fake_tsc = 1ull << 40;
    const uint64_t ms = g_tsc_per_ms;
    struct dosvm *v = fx27_vm(false);
    dosvm_pit_init(v);
    memset(cad_rows, 0, sizeof(cad_rows));
    v->perf.report_tick = g_ticks;
    /* Scheduling: 300 ms on the CPU, preempted by desktop#47 for 30 ms,
     * 700 ms on, blocked 5 ms (idle), 1000 ms on. */
    static struct task desktop = {.id = 47, .name = "desktop"};
    enum task_state state = v->task->state;
    cli(); dosvm_task_switch(v->task); sti();
    fake_tsc += 300 * ms; v->task->state = T_READY;
    cli(); dosvm_task_switch(&desktop); sti();
    fake_tsc += 30 * ms; v->task->state = T_RUNNING;
    cli(); dosvm_task_switch(v->task); sti();
    fake_tsc += 700 * ms; v->task->state = T_BLOCKED;
    cli(); dosvm_task_switch(&caller); sti();
    fake_tsc += 5 * ms; v->task->state = T_RUNNING;
    cli(); dosvm_task_switch(v->task); sti();
    fake_tsc += 1000 * ms;
    cli(); dosvm_task_switch(&caller); sti();   /* closes the second bucket */
    struct dosvm_cad_window *w = &v->cad.w[v->cad.bank];
    CHECK(w->ready.count == 1 && w->ready.bins[3] == 1 && w->ready.max == 30 * ms);
    CHECK(w->by_id == 47 && !strcmp(w->by_name, "desktop") && w->blocks == 1 && w->block_max == 5 * ms);
    /* IRQ latency: IRQ 0 requested 1.2 ms before its acceptance, the SB
     * line 7 ms (5-20 ms bin); a raise of a line already requested keeps
     * the oldest request. */
    unsigned sb = v->audio.sb.irq;
    CHECK(sb && sb < 16);
    uint64_t now = fake_tsc;
    dosvm_cad_irq_request(v, 0, now - 1200 * ms / 1000);
    dosvm_cad_irq_request(v, sb, now - 7 * ms);
    dosvm_cad_irq_request(v, sb, now - 1 * ms);
    v->monitor.stats.delivered[0]++; v->monitor.stats.delivered[sb]++;
    dosvm_cad_irq_check(v);
    CHECK(w->irq[0].count == 1 && w->irq[0].bins[1] == 1 && w->irq[1].count == 1 && w->irq[1].bins[3] == 1);
    CHECK(!v->cad.irq_request[0] && !v->cad.irq_request[sb]);
    dosvm_cad_irq_check(v); /* no new acceptance: nothing counted */
    CHECK(w->irq[0].count == 1 && w->irq[1].count == 1);
    /* IFS: two served reads (0.05 ms, 3 ms) and one declined. */
    dosvm_cad_ifs(v, 50 * ms / 1000, 4096, true);
    dosvm_cad_ifs(v, 3 * ms, 16384, true);
    dosvm_cad_ifs(v, 2 * ms, 0, false);
    /* Frames: 10 ms samples, a frame every 66 ms, one late frame at 200 ms
     * and a sampler gap of 40 ms. */
    unsigned starts[] = {0, 66, 132, 332, 398};
    uint64_t t0 = fake_tsc;
    for (unsigned t = 0; t <= 400; t += 10) {
        if (t == 210) t = 240;                          /* sampler starved 40 ms */
        fake_tsc = t0 + (uint64_t)t * ms;
        bool dirty = false;
        for (unsigned i = 0; i < ARRAY_SIZE(starts); i++)
            if (t >= starts[i] / 10 * 10 && t < starts[i] / 10 * 10 + 10) dirty = true;
        dosvm_cad_frame_sample(v, dirty);
    }
    CHECK(w->frames == 5 && w->frame_intervals == 4 && w->frame_gap_max == 40 * ms);
    CHECK(w->frame_bins[1] == 3 && w->frame_bins[3] == 1 && w->frame_int_max == 200 * ms);
    g_ticks += DOSVM_PERF_INTERVAL; sti();
    dosvm_perf_report(v);
    for (unsigned i = 0; i < 4; i++) printf("fx-dosvideo record: %s\n", cad_rows[i]);
    CHECK(strstr(cad_rows[0], "pre=1 wait_ms=30/30 hist=0,0,0,1,0 by=desktop#47 blk=1/5"));
    CHECK(strstr(cad_rows[0], " run=") && strstr(cad_rows[0], "/2 pre="));
    char want[96]; snprintf(want, sizeof(want), "irq0=1/1200/1200 h0=0,1,0,0,0 sb=%u:1/7000/7000 hsb=0,0,0,1,0", sb);
    CHECK(strstr(cad_rows[1], want));
    CHECK(strstr(cad_rows[2], "reads=2 bytes=20480 us=3050 max_us=3000 hist=1,0,1,0,0 declined=1 declined_us=2000"));
    CHECK(strstr(cad_rows[3], "frames=5 int_ms=97/200 hist=0,3,0,1,0,0") && strstr(cad_rows[3], "gap_max_ms=40"));
    /* The window restarted. A VM that did not hold the full screen adds
     * no row (the f1-86 four-VM budget); a full-screen window adds its
     * sched row in place of the zero windowed-presenter rows (video,
     * present, presenter, tracker): three fewer rows in all. */
    memset(cad_rows, 0, sizeof(cad_rows));
    unsigned before = disk_records;
    g_ticks += DOSVM_PERF_INTERVAL;
    dosvm_perf_report(v);
    unsigned windowed = disk_records - before;
    CHECK(!cad_rows[0][0] && !cad_rows[1][0] && !cad_rows[2][0] && !cad_rows[3][0]);
    CHECK(!cad_rows[5][0] && !cad_rows[6][0]);   /* fx-duke3dperf r3: full screen only */
    before = disk_records;
    v->fullscreen = true;
    /* fx-duke3dperf round 3: one preemption by desktop#47 for 2 ms (this
     * harness has no scheduler, so its pick reason counts as other). */
    v->task->state = T_RUNNING;
    cli(); dosvm_task_switch(v->task); sti();
    fake_tsc += 10 * ms; v->task->state = T_READY;
    cli(); dosvm_task_switch(&desktop); sti();
    fake_tsc += 2 * ms; v->task->state = T_RUNNING;
    cli(); dosvm_task_switch(v->task); sti();
    fake_tsc += 10 * ms;
    cli(); dosvm_task_switch(&caller); sti();
    g_ticks += DOSVM_PERF_INTERVAL;
    dosvm_perf_report(v);
    v->fullscreen = false;
    unsigned full = disk_records - before;
    printf("fx-dosvideo record rows: windowed=%u full-screen=%u\n", windowed, full);
    printf("fx-duke3dperf record: %s\nfx-duke3dperf record: %s\n", cad_rows[5], cad_rows[6]);
    CHECK(strstr(cad_rows[0], "pre=1") && !cad_rows[1][0] && !cad_rows[2][0] && !cad_rows[3][0]);
    CHECK(strstr(cad_rows[5], " pre=1 svc=0 sb=0 starved=0 dev=0 boost=0 share=0 over=0 present=0 other=1 fg=0/0/0/0/0"));
    CHECK(strstr(cad_rows[6], " top=desktop#47:none:1/2000,none#0:none:0/0,none#0:none:0/0,none#0:none:0/0 rest=0"));
    /* The two preemption rows take the place of two of the skipped presenter rows. */
    CHECK(full + 1 == windowed);
    v->task->state = state;
    destroy(v, true); empty();
    g_tsc_per_ms = rate; fake_tsc = tsc;
    puts("PASS fx-dosvideo records: vm_perf_sched (run per second, ready waits, preemptor, blocks), vm_perf_irqlat, vm_perf_ifs, vm_perf_frames");
}
/* IRQ 0's request is its 8254 edge: with the oscillator frozen and the
 * counter reprogrammed, the edges an ISA-time advance produces carry a
 * request no later than the raise, and an acceptance closes it. */
static void test_dosvideo_irq0_edge(void)
{
    uint64_t rate = g_tsc_per_ms, tsc = fake_tsc;
    g_tsc_per_ms = 1130000; fake_tsc = 1ull << 42;
    struct dosvm *v = fx27_vm(false);
    dosvm_pit_init(v);
    device_out(v, 0x43, 0x34); device_out(v, 0x40, 48); device_out(v, 0x40, 0);
    v->monitor.pic[0].imr = 0xFE;
    CHECK(!v->cad.irq_request[0]);
    dosvm_pit_io_delay(v, 100); dosvm_pit_sync(v);  /* 100 ISA us: two edges */
    CHECK(v->monitor.pic[0].irr & 1u);
    CHECK(v->cad.irq_request[0] && v->cad.irq_request[0] <= fake_tsc);
    CHECK(fake_tsc - v->cad.irq_request[0] < g_tsc_per_ms / 10);  /* within 100 us of the frozen clock */
    v->monitor.stats.delivered[0]++;
    dosvm_cad_irq_check(v);
    CHECK(v->cad.w[v->cad.bank].irq[0].count == 1 && !v->cad.irq_request[0]);
    destroy(v, true); empty();
    g_tsc_per_ms = rate; fake_tsc = tsc;
    puts("PASS fx-dosvideo IRQ 0 latency starts at the 8254 edge");
}
static void test_dosvideo_r2(void)
{
    test_dosvideo_pitrun();
    test_dosvideo_records();
    test_dosvideo_irq0_edge();
}
