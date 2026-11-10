/* fx-oplpoll (docs/directives/fx-oplpoll.md, T23 trial 93d20d3f): an OPL
 * status-read delay retired in one exit. Synthetic code with the instruction
 * shapes of the real delay loops (no game bytes): id's alOut (IN AL,DX in
 * line, 6 and 35), id's AdLib detection (IN/LOOP, 100), ROTT's Watcom build
 * of AL_SendOutputToPort (SUB/IN/DEC/JNZ), Duke Nukem 3D's (MOV EDX,ECX/DEC/
 * SUB/IN/TEST/JG), DMX (the port reloaded from memory each pass, or rebuilt
 * as XOR/MOV DX,CX/INC: base+1 reads). Each runs three times on the
 * production monitor with libcvx as the CPU for the instructions that do not
 * trap: every exit on the ordinary path (the reference: one exit per read,
 * as before fx-oplpoll), through dosvm_trap (lean) and through trap entry.
 * The registers, flags, EIP, OPL and PIT state, the V86 instruction counts
 * and the boundary where an IRQ becomes pending must be identical; the
 * exit counts must drop as stated. fx-wc2-pmflags: the AIL/Miles shape
 * (DEC AH, FE CC), the ModRM INC/DEC forms (FF /0 /1) and the register
 * write's OUTs retire in the same run: one exit per OPL register write.
 * Included by dosvm_test.c.
 * SPDX-License-Identifier: GPL-2.0-only */

/* The CPU for one instruction at CS:EIP (libcvx): true when it would trap
 * instead (a port cycle, IRET), with nothing changed. */
static bool oplpoll_native(struct dosvm *v)
{
    bool pm = in_pm();
    struct fx27_native ctx = {v, false};
    cvx_bus bus = {.read = fx27_read, .write = fx27_write, .fetch = fx27_read, .context = &ctx,
                   .segment_base = pm ? fx27_base : 0, .port = fx27_port};
    cvx_cpu c = {0};
    if (pm) {
        struct dpmi_seg cs; CHECK(dpmi_seg(v, (uint16_t)cur.tf.cs, &cs));
        uint32_t sel[] = {cur.tf.es, cur.tf.cs, cur.tf.user_ss, cur.tf.ds, cur.tf.fs, cur.tf.gs};
        for (unsigned i = 0; i < 6; i++) c.sreg[i] = (uint16_t)sel[i];
        c.code32 = cs.big; c.seg_base[CVX_CS] = cs.base; c.base_valid = 1u << CVX_CS;
    } else {
        uint32_t seg[] = {cur.es, cur.tf.cs, cur.tf.user_ss, cur.ds, cur.fs, cur.gs};
        for (unsigned i = 0; i < 6; i++) { c.sreg[i] = (uint16_t)seg[i]; c.seg_base[i] = seg[i] << 4; }
    }
    c.gpr[0] = cur.tf.eax; c.gpr[1] = cur.tf.ecx; c.gpr[2] = cur.tf.edx; c.gpr[3] = cur.tf.ebx;
    c.gpr[4] = cur.tf.user_esp; c.gpr[5] = cur.tf.ebp; c.gpr[6] = cur.tf.esi; c.gpr[7] = cur.tf.edi;
    c.eip = cur.tf.eip; c.eflags = cur.tf.eflags;
    cvx_result r;
    int e = cvx_execute(&c, &bus, 4096, &r);
    if (ctx.port || e == CVX_UNSUPPORTED) return true;
    CHECK(e == CVX_DONE);
    cur.tf.eax = c.gpr[0]; cur.tf.ecx = c.gpr[1]; cur.tf.edx = c.gpr[2]; cur.tf.ebx = c.gpr[3];
    cur.tf.user_esp = c.gpr[4]; cur.tf.ebp = c.gpr[5]; cur.tf.esi = c.gpr[6]; cur.tf.edi = c.gpr[7];
    cur.tf.eip = c.eip; cur.tf.eflags = c.eflags;
    return false;
}
/* Code builders (x86 encodings written out; no game bytes). */
struct oplpoll_code { uint8_t b[160]; unsigned n; };
static void oc(struct oplpoll_code *c, unsigned count, ...)
{
    va_list ap; va_start(ap, count);
    for (unsigned i = 0; i < count; i++) { CHECK(c->n < sizeof(c->b)); c->b[c->n++] = (uint8_t)va_arg(ap, int); }
    va_end(ap);
}
static void oc_rep(struct oplpoll_code *c, uint8_t byte, unsigned count)
{ for (unsigned i = 0; i < count; i++) oc(c, 1, byte); }
static void oc_jcc(struct oplpoll_code *c, uint8_t op, unsigned target)
{ oc(c, 2, op, (uint8_t)(int8_t)((int)target - (int)(c->n + 2))); }

#ifndef OPLPOLL_HEAD_BASELINE   /* dosvm_exit_bench's baseline build: the CPU and code builders only */
enum { OPLPOLL_REF, OPLPOLL_LEAN, OPLPOLL_ENTRY };
struct oplpoll_state {
    uint32_t r[8], eip, cs, flags;
    uint16_t opl_address;
    uint8_t opl_regs[512];
    uint64_t opl_us, pit_us, pit_clocks, edges, opl_trigger[2];
    bool opl_overflow[2];
    uint32_t pit_phase;
    uint64_t insn_in, insn_out;
    uint8_t irr, isr;
};
struct oplpoll_obs {
    unsigned exits;
    bool irq;                   /* IRQ 0 requested or in service after an exit */
    uint32_t irq_eip, irq_ecx;  /* the guest boundary of that exit */
};
static void oplpoll_capture(struct dosvm *v, struct oplpoll_state *s)
{
    memset(s, 0, sizeof(*s));
    uint32_t r[8] = {cur.tf.eax, cur.tf.ecx, cur.tf.edx, cur.tf.ebx, cur.tf.user_esp, cur.tf.ebp, cur.tf.esi, cur.tf.edi};
    memcpy(s->r, r, sizeof(r));
    s->eip = cur.tf.eip; s->cs = cur.tf.cs; s->flags = cur.tf.eflags;
    dosvm_pit_sync(v);
    s->opl_address = v->audio.opl.address;
    memcpy(s->opl_regs, v->audio.opl.regs, sizeof(s->opl_regs));
    s->opl_us = v->audio.opl.timer_us;
    for (unsigned i = 0; i < 2; i++) {
        s->opl_trigger[i] = v->audio.opl.timer[i].trigger;
        s->opl_overflow[i] = v->audio.opl.timer[i].overflow;
    }
    s->pit_us = v->pit.us; s->pit_clocks = v->pit.clocks; s->edges = v->pit.edges;
    s->pit_phase = v->pit.channel[0].phase;
    s->insn_in = v->monitor.stats.insn[V86_IN]; s->insn_out = v->monitor.stats.insn[V86_OUT];
    s->irr = v->monitor.pic[0].irr; s->isr = v->monitor.pic[0].isr;
}
/* Execute until CS:EIP reaches end_cs:end. Instructions libcvx refuses
 * (port cycles, IRET) are the CPU's #GP: one exit through the route. */
static void oplpoll_exec(struct dosvm *v, uint32_t end_cs, uint32_t end, unsigned mode, struct oplpoll_obs *o)
{
    unsigned budget = 200000;
    memset(o, 0, sizeof(*o));
    while (cur.tf.cs != end_cs || cur.tf.eip != end) {
        CHECK(budget--);
        if (!budget) return;
        if (!oplpoll_native(v)) continue;
        g_need_resched = mode == OPLPOLL_REF;   /* the f3-14 scalar control: no lean exit */
        if (mode == OPLPOLL_ENTRY) step_entry(v); else step(v, 13, 0);
        g_need_resched = false;
        o->exits++;
        CHECK(!left && v->info.state < DOSVM_STOPPING);
        if (!o->irq && ((v->monitor.pic[0].irr | v->monitor.pic[0].isr) & 1)) {
            o->irq = true; o->irq_ecx = cur.tf.ecx; o->irq_eip = cur.tf.eip;
            if (in_pm() || cur.tf.cs != IRET_SEG) continue;
            uint16_t ip = 0;                    /* delivered: the interrupted IP */
            CHECK(!dosvm_read(v, ((cur.tf.user_ss & 0xFFFFu) << 4) + (uint16_t)cur.tf.user_esp, &ip, 2));
            o->irq_eip = ip;
        }
    }
}
/* A shape: code at the VM's code address, its entry registers, an optional
 * setup hook (timers, IRQs), and the exits each route must take. */
struct oplpoll_case {
    const char *name;
    bool pm;
    const uint8_t *code;
    unsigned len;
    uint32_t eax, ecx, edx, ebx, flags;
    uint16_t sb;                        /* the SB16's OPL3 (220h) or 0: AdLib 388h */
    void (*setup)(struct dosvm *);
    unsigned ref_exits, exits;          /* reference; lean and trap entry */
    uint32_t place;                     /* code offset inside the page (0: 0x100) */
};
static uint64_t oplpoll_rate, oplpoll_tsc;
static unsigned oplpoll_route(const struct oplpoll_case *k, unsigned mode, struct oplpoll_state *s, struct oplpoll_obs *o,
                              unsigned *runs, unsigned *reads)
{
    g_tsc_per_ms = 1130000; fake_tsc = 1ull << 42;      /* calibrated and frozen: ISA time only */
    struct dosvm *v = fx27_vm(k->pm);
    dosvm_pit_init(v); dosvm_opl_init(v);
    CHECK(!k->sb || v->audio.sb.base == k->sb);     /* the fixture's SB16 at 220h */
    v->monitor.vif = false; v->dpmi.if_armed = false; v->dpmi.return_steps = 0;
    uint32_t place = k->place ? k->place : 0x100;
    CHECK(!dosvm_write(v, fx27_linear(k->pm) + place, k->code, k->len));
    const uint32_t data = 0x2345;                       /* DMX's port variable (DS) */
    uint16_t port = k->sb ? k->sb : 0x388;
    CHECK(!dosvm_write(v, (k->pm ? 0 : 0x20000u) + data, &port, 2));
    cur.tf.eip = fx27_code(k->pm) + place;
    cur.tf.eax = k->eax; cur.tf.ecx = k->ecx; cur.tf.edx = k->edx; cur.tf.ebx = k->ebx;
    cur.tf.esi = cur.tf.edi = cur.tf.ebp = 0;
    cur.tf.eflags = (cur.tf.eflags & ~0x8D5u) | k->flags;
    if (!k->pm) { cur.tf.user_ss = 0x2000; cur.tf.user_esp = 0x1000; }
    if (k->setup) k->setup(v);
    unsigned runs0 = v->perf.oplpoll.runs, reads0 = v->perf.oplpoll.reads + v->perf.oplpoll.writes;
    oplpoll_exec(v, cur.tf.cs, fx27_code(k->pm) + place + k->len - 1, mode, o);
    oplpoll_capture(v, s);
    *runs = v->perf.oplpoll.runs - runs0; *reads = v->perf.oplpoll.reads + v->perf.oplpoll.writes - reads0;
    destroy(v, true); empty();
    g_tsc_per_ms = oplpoll_rate; fake_tsc = oplpoll_tsc;
    return o->exits;
}
static void oplpoll_check(const struct oplpoll_case *k)
{
    struct oplpoll_state ref, lean, entry;
    struct oplpoll_obs ro, lo, eo;
    unsigned runs[3], reads[3];
    oplpoll_route(k, OPLPOLL_REF, &ref, &ro, &runs[0], &reads[0]);
    oplpoll_route(k, OPLPOLL_LEAN, &lean, &lo, &runs[1], &reads[1]);
    oplpoll_route(k, OPLPOLL_ENTRY, &entry, &eo, &runs[2], &reads[2]);
    bool same = !memcmp(&ref, &lean, sizeof(ref)) && !memcmp(&ref, &entry, sizeof(ref));
    bool irq = ro.irq == lo.irq && ro.irq == eo.irq && (!ro.irq ||
        (ro.irq_eip == lo.irq_eip && ro.irq_eip == eo.irq_eip && ro.irq_ecx == lo.irq_ecx && ro.irq_ecx == eo.irq_ecx));
    bool counts = ro.exits == k->ref_exits && lo.exits == k->exits && eo.exits == k->exits &&
        !runs[0] && !reads[0] && reads[1] == ro.exits - lo.exits && reads[2] == ro.exits - eo.exits;
    printf("fx-oplpoll %s %s: exits ref=%u lean=%u entry=%u (expected %u/%u), runs=%u/%u reads=%u/%u, eip=%08x flags=%03x al=%02x%s %s\n",
           k->pm ? "PM32" : "V86", k->name, ro.exits, lo.exits, eo.exits, k->ref_exits, k->exits,
           runs[1], runs[2], reads[1], reads[2], ref.eip, ref.flags & 0x8D5u, ref.r[0] & 0xFF,
           ro.irq ? " irq-boundary" : "", same && irq && counts ? "PASS" : "FAIL");
    if (!same) {
        for (unsigned i = 0; i < 8; i++)
            if (ref.r[i] != lean.r[i] || ref.r[i] != entry.r[i])
                printf("  r%u ref=%08x lean=%08x entry=%08x\n", i, ref.r[i], lean.r[i], entry.r[i]);
        printf("  eip %08x/%08x/%08x flags %08x/%08x/%08x pit_us %llu/%llu/%llu opl_us %llu/%llu/%llu in %llu/%llu/%llu\n",
               ref.eip, lean.eip, entry.eip, ref.flags, lean.flags, entry.flags,
               (unsigned long long)ref.pit_us, (unsigned long long)lean.pit_us, (unsigned long long)entry.pit_us,
               (unsigned long long)ref.opl_us, (unsigned long long)lean.opl_us, (unsigned long long)entry.opl_us,
               (unsigned long long)ref.insn_in, (unsigned long long)lean.insn_in, (unsigned long long)entry.insn_in);
    }
    if (!irq) printf("  irq ref=%u/%08x/%08x lean=%u/%08x/%08x entry=%u/%08x/%08x\n", ro.irq, ro.irq_eip, ro.irq_ecx,
                     lo.irq, lo.irq_eip, lo.irq_ecx, eo.irq, eo.irq_eip, eo.irq_ecx);
    CHECK(same); CHECK(irq); CHECK(counts);
}

/* OPL timer 1 (80 us) started before the poll: the status bits follow
 * the timer model at the emulated time (each read one ISA microsecond). */
static void oplpoll_timer(struct dosvm *v)
{
    uint32_t x;
    x = 4; CHECK(!v86_io(&v->monitor, 0x388, 1, true, &x)); x = 0x80; CHECK(!v86_io(&v->monitor, 0x389, 1, true, &x));
    x = 2; CHECK(!v86_io(&v->monitor, 0x388, 1, true, &x)); x = 0xFF; CHECK(!v86_io(&v->monitor, 0x389, 1, true, &x));
    x = 4; CHECK(!v86_io(&v->monitor, 0x388, 1, true, &x)); x = 0x21; CHECK(!v86_io(&v->monitor, 0x389, 1, true, &x));
    dosvm_pit_sync(v);
}
/* PIT channel 0 at 48 clocks (about 40 us), IRQ 0 unmasked, virtual IF
 * clear: the request becomes pending inside the delay. */
static void oplpoll_irq_pending(struct dosvm *v)
{
    device_out(v, 0x43, 0x34); device_out(v, 0x40, 48); device_out(v, 0x40, 0);
    v->monitor.pic[0].imr = 0xFE;
    dosvm_pit_sync(v);
}
/* The same with virtual IF set: delivered (V86 IVT 08h: IRET at IRET_SEG:0). */
static void oplpoll_irq_deliver(struct dosvm *v)
{
    uint16_t ivt[2] = {0, IRET_SEG};
    const uint8_t iret = 0xCF;
    CHECK(!dosvm_write(v, 8 * 4, ivt, sizeof(ivt)) && !dosvm_write(v, IRET_SEG << 4, &iret, 1));
    oplpoll_irq_pending(v);
    v->monitor.vif = true;
}
static void oplpoll_vga_ds(struct dosvm *v) { (void)v; cur.ds = 0xA000; }

static void test_oplpoll_shapes(void)
{
    oplpoll_rate = g_tsc_per_ms; oplpoll_tsc = fake_tsc;
    /* id alOut (V86): mov dx,388h; mov al,20h; out dx,al; 6x in; inc dx;
     * mov al,1; out dx,al; dec dx; 35x in; nop. */
    struct oplpoll_code id = {0};
    oc(&id, 3, 0xBA, 0x88, 0x03); oc(&id, 2, 0xB0, 0x20); oc(&id, 1, 0xEE); oc_rep(&id, 0xEC, 6);
    oc(&id, 1, 0x42); oc(&id, 2, 0xB0, 0x01); oc(&id, 1, 0xEE); oc(&id, 1, 0x4A); oc_rep(&id, 0xEC, 35); oc(&id, 1, 0x90);
    /* id AdLib detection (V86): mov dx,388h; mov cx,100; L: in al,dx; loop L; nop. */
    struct oplpoll_code loop = {0};
    oc(&loop, 3, 0xBA, 0x88, 0x03); oc(&loop, 3, 0xB9, 100, 0); unsigned l = loop.n;
    oc(&loop, 1, 0xEC); oc_jcc(&loop, 0xE2, l); oc(&loop, 1, 0x90);
    /* ROTT (Watcom, PM32): mov edx,220h; mov ebx,6; out dx,al;
     * L: sub eax,eax; in al,dx; dec ebx; jnz L; ...27...; nop. */
    struct oplpoll_code rott = {0};
    for (unsigned w = 0; w < 2; w++) {
        oc(&rott, 5, 0xBA, w ? 0x21 : 0x20, 0x02, 0, 0); oc(&rott, 2, 0xB0, w ? 0x31 : 0xB0); oc(&rott, 1, 0xEE);
        oc(&rott, 5, 0xBA, 0x20, 0x02, 0, 0); oc(&rott, 5, 0xBB, w ? 27 : 6, 0, 0, 0); l = rott.n;
        oc(&rott, 2, 0x29, 0xC0); oc(&rott, 1, 0xEC); oc(&rott, 1, 0x4B); oc_jcc(&rott, 0x75, l);
    }
    oc(&rott, 1, 0x90);
    /* Duke Nukem 3D (Watcom AL_SendOutputToPort, PM32), on bank 1 (222h):
     * mov ecx,222h; mov al,0B0h; mov edx,ecx; mov ebx,6; out dx,al;
     * L1: mov edx,ecx; dec ebx; sub eax,eax; in al,dx; test ebx,ebx; jg L1;
     * mov al,31h; mov edx,ecx; inc edx; mov ebx,27; out dx,al;
     * L2: (the same); nop. CF set on entry: DEC keeps it. */
    struct oplpoll_code duke = {0};
    oc(&duke, 5, 0xB9, 0x22, 0x02, 0, 0);
    for (unsigned w = 0; w < 2; w++) {
        oc(&duke, 2, 0xB0, w ? 0x31 : 0xB0); oc(&duke, 2, 0x89, 0xCA);
        if (w) oc(&duke, 1, 0x42);
        oc(&duke, 5, 0xBB, w ? 27 : 6, 0, 0, 0); oc(&duke, 1, 0xEE); l = duke.n;
        oc(&duke, 2, 0x89, 0xCA); oc(&duke, 1, 0x4B); oc(&duke, 2, 0x29, 0xC0); oc(&duke, 1, 0xEC);
        oc(&duke, 2, 0x85, 0xDB); oc_jcc(&duke, 0x7F, l);
    }
    oc(&duke, 1, 0x90);
    /* DMX (PM32): mov edx,[2345h]; out dx,al (index 20h);
     * L1: mov edx,[2345h]; dec ebx; sub eax,eax; in al,dx; test ebx,ebx; jg L1 (6);
     * xor edx,edx; mov dx,cx; inc edx; out dx,al;
     * L2: xor edx,edx; mov dx,cx; inc edx; dec ebx; sub eax,eax; in al,dx; test; jg (27, base+1); nop. */
    struct oplpoll_code dmx = {0};
    oc(&dmx, 6, 0x8B, 0x15, 0x45, 0x23, 0, 0); oc(&dmx, 2, 0xB0, 0x20); oc(&dmx, 1, 0xEE);
    oc(&dmx, 5, 0xBB, 6, 0, 0, 0); l = dmx.n;
    oc(&dmx, 6, 0x8B, 0x15, 0x45, 0x23, 0, 0); oc(&dmx, 1, 0x4B); oc(&dmx, 2, 0x29, 0xC0); oc(&dmx, 1, 0xEC);
    oc(&dmx, 2, 0x85, 0xDB); oc_jcc(&dmx, 0x7F, l);
    oc(&dmx, 2, 0x31, 0xD2); oc(&dmx, 3, 0x66, 0x89, 0xCA); oc(&dmx, 1, 0x42); oc(&dmx, 2, 0xB0, 0x01); oc(&dmx, 1, 0xEE);
    oc(&dmx, 5, 0xBB, 27, 0, 0, 0); l = dmx.n;
    oc(&dmx, 2, 0x31, 0xD2); oc(&dmx, 3, 0x66, 0x89, 0xCA); oc(&dmx, 1, 0x42); oc(&dmx, 1, 0x4B); oc(&dmx, 2, 0x29, 0xC0);
    oc(&dmx, 1, 0xEC); oc(&dmx, 2, 0x85, 0xDB); oc_jcc(&dmx, 0x7F, l); oc(&dmx, 1, 0x90);
    /* DMX's 16-bit build (V86): mov dx,[2345h] reloads through DS. */
    struct oplpoll_code dmx16 = {0};
    oc(&dmx16, 3, 0xBB, 27, 0); l = dmx16.n;
    oc(&dmx16, 4, 0x8B, 0x16, 0x45, 0x23); oc(&dmx16, 1, 0x4B); oc(&dmx16, 2, 0x29, 0xC0); oc(&dmx16, 1, 0xEC);
    oc(&dmx16, 2, 0x85, 0xDB); oc_jcc(&dmx16, 0x7F, l); oc(&dmx16, 1, 0x90);
    /* Straight line in 32-bit code (9 reads) and LOOPNE/LOOPE with ZF set. */
    struct oplpoll_code line = {0};
    oc(&line, 5, 0xBA, 0x88, 0x03, 0, 0); oc_rep(&line, 0xEC, 9); oc(&line, 1, 0x90);
    struct oplpoll_code loopne = {0}, loope = {0};
    oc(&loopne, 3, 0xBA, 0x88, 0x03); oc(&loopne, 3, 0xB9, 5, 0); oc(&loopne, 2, 0x39, 0xC0); l = loopne.n;
    oc(&loopne, 1, 0xEC); oc_jcc(&loopne, 0xE0, l); oc(&loopne, 1, 0x90);
    oc(&loope, 3, 0xBA, 0x88, 0x03); oc(&loope, 3, 0xB9, 5, 0); oc(&loope, 2, 0x39, 0xC0); l = loope.n;
    oc(&loope, 1, 0xEC); oc_jcc(&loope, 0xE1, l); oc(&loope, 1, 0x90);
    /* Timer poll: L: in al,dx; cmp al,0C0h; jne L (CMP: defined flags). */
    struct oplpoll_code poll = {0};
    oc(&poll, 3, 0xBA, 0x88, 0x03); l = poll.n;
    oc(&poll, 1, 0xEC); oc(&poll, 2, 0x3C, 0xC0); oc_jcc(&poll, 0x75, l); oc(&poll, 1, 0x90);
    /* Refused shapes, one exit per read as before. AF undefined at the read
     * (TEST right before IN); an SP write inside the loop; a load from the
     * VGA aperture; the loop's branch back across a page boundary. */
    struct oplpoll_code undef = {0};
    oc(&undef, 3, 0xBA, 0x88, 0x03); oc(&undef, 3, 0xBB, 10, 0); l = undef.n;
    oc(&undef, 1, 0x4B); oc(&undef, 2, 0x85, 0xDB); oc(&undef, 1, 0xEC); oc_jcc(&undef, 0x75, l); oc(&undef, 1, 0x90);
    struct oplpoll_code sp = {0};
    oc(&sp, 3, 0xBA, 0x88, 0x03); oc(&sp, 3, 0xB9, 10, 0); l = sp.n;
    oc(&sp, 1, 0xEC); oc(&sp, 1, 0x4C); oc(&sp, 1, 0x44); oc_jcc(&sp, 0xE2, l); oc(&sp, 1, 0x90);
    struct oplpoll_code vga = {0};
    oc(&vga, 3, 0xBA, 0x88, 0x03); oc(&vga, 3, 0xB9, 10, 0); l = vga.n;
    oc(&vga, 4, 0x8B, 0x36, 0x00, 0x00); oc(&vga, 1, 0xEC); oc_jcc(&vga, 0xE2, l); oc(&vga, 1, 0x90);
    /* IN/DEC CX/JNZ (16-bit) with CF set on entry: DEC keeps it. */
    struct oplpoll_code dec = {0};
    oc(&dec, 3, 0xBA, 0x88, 0x03); oc(&dec, 3, 0xB9, 20, 0); l = dec.n;
    oc(&dec, 1, 0xEC); oc(&dec, 1, 0x49); oc_jcc(&dec, 0x75, l); oc(&dec, 1, 0x90);
    struct oplpoll_code cross = {0};
    oc(&cross, 3, 0xBA, 0x88, 0x03); oc(&cross, 3, 0xB9, 10, 0); l = cross.n;
    oc(&cross, 1, 0xEC); oc_jcc(&cross, 0xE2, l); oc(&cross, 1, 0x90);
    /* fx-wc2-pmflags: the AIL/Miles real-mode OPL3 write (Warcraft II's
     * driver, V86): mov dx,220h; mov al,bl; out dx,al; mov ah,6;
     * L1: in al,dx; dec ah; jnz L1; mov al,cl; inc dx; out dx,al; dec dx;
     * mov ah,8; L2: in al,dx; dec ah; jnz L2; nop. Three register writes. */
    struct oplpoll_code ail = {0};
    oc(&ail, 3, 0xBA, 0x20, 0x02);
    for (unsigned w = 0; w < 3; w++) {
        oc(&ail, 2, 0xB3, 0x20 + w); oc(&ail, 2, 0xB1, 0x40 + w);
        oc(&ail, 2, 0x8A, 0xC3); oc(&ail, 1, 0xEE); oc(&ail, 2, 0xB4, 6); l = ail.n;
        oc(&ail, 1, 0xEC); oc(&ail, 2, 0xFE, 0xCC); oc_jcc(&ail, 0x75, l);
        oc(&ail, 2, 0x8A, 0xC1); oc(&ail, 1, 0x42); oc(&ail, 1, 0xEE); oc(&ail, 1, 0x4A); oc(&ail, 2, 0xB4, 8); l = ail.n;
        oc(&ail, 1, 0xEC); oc(&ail, 2, 0xFE, 0xCC); oc_jcc(&ail, 0x75, l);
    }
    oc(&ail, 1, 0x90);
    /* The ModRM forms in 32-bit code: L: in al,dx; dec ecx (FF C9); jnz L;
     * inc ebx (FF C3); 8-bit INC through 7Fh: inc bl (FE C3) sets OF. */
    struct oplpoll_code ffdec = {0};
    oc(&ffdec, 5, 0xBA, 0x88, 0x03, 0, 0); oc(&ffdec, 5, 0xB9, 12, 0, 0, 0); oc(&ffdec, 2, 0xB3, 0x7F); l = ffdec.n;
    oc(&ffdec, 1, 0xEC); oc(&ffdec, 2, 0xFF, 0xC9); oc_jcc(&ffdec, 0x75, l);
    oc(&ffdec, 2, 0xFE, 0xC3); oc(&ffdec, 1, 0xEC); oc(&ffdec, 1, 0x90);
    /* A write to another port ends the run (the PIC's EOI here); the read
     * after it starts again with its own exit. */
    struct oplpoll_code other = {0};
    oc(&other, 3, 0xBA, 0x88, 0x03); oc(&other, 3, 0xB9, 5, 0); l = other.n;
    oc(&other, 1, 0xEC); oc_jcc(&other, 0xE2, l);
    oc(&other, 3, 0xBA, 0x20, 0x00); oc(&other, 2, 0xB0, 0x20); oc(&other, 1, 0xEE);
    oc(&other, 3, 0xBA, 0x88, 0x03); oc(&other, 1, 0xEC); oc(&other, 1, 0x90);
    /* An IRQ inside the delay: id detection and Duke's loop (100 reads). */
    struct oplpoll_code duke100 = {0};
    oc(&duke100, 5, 0xB9, 0x88, 0x03, 0, 0); oc(&duke100, 5, 0xBB, 100, 0, 0, 0); l = duke100.n;
    oc(&duke100, 2, 0x89, 0xCA); oc(&duke100, 1, 0x4B); oc(&duke100, 2, 0x29, 0xC0); oc(&duke100, 1, 0xEC);
    oc(&duke100, 2, 0x85, 0xDB); oc_jcc(&duke100, 0x7F, l); oc(&duke100, 1, 0x90);

    const struct oplpoll_case cases[] = {
        {"id alOut 6+35", false, id.b, id.n, 0, 0, 0, 0, 0, 0, 0, 43, 1, 0},
        {"id detection IN/LOOP 100", false, loop.b, loop.n, 0, 0, 0, 0, 0, 0, 0, 100, 2, 0},
        {"ROTT SUB/IN/DEC/JNZ 6+27", true, rott.b, rott.n, 0, 0, 0, 0, 0, 0x220, 0, 35, 1, 0},
        {"Duke3D MOV/DEC/SUB/IN/TEST/JG 6+27 bank 1", true, duke.b, duke.n, 0, 0, 0, 0, V86_CF, 0x220, 0, 35, 1, 0},
        {"DMX reload [mem] 6, base+1 27", true, dmx.b, dmx.n, 0, 0x220, 0, 0, 0, 0x220, 0, 35, 1, 0},
        {"AIL OUT/IN/DEC AH/JNZ 6+8, 3 writes", false, ail.b, ail.n, 0, 0, 0, 0, V86_CF, 0x220, 0, 48, 1, 0},
        {"FF DEC ECX/JNZ 12, FE INC BL OF", true, ffdec.b, ffdec.n, 0, 0, 0, 0, 0, 0, 0, 13, 1, 0},
        {"OUT to the PIC ends the run", false, other.b, other.n, 0, 0, 0, 0, 0, 0, 0, 7, 3, 0},
        {"AIL 3 writes, IRQ 0 pending inside (IF clear)", false, ail.b, ail.n, 0, 0, 0, 0, 0, 0x220, oplpoll_irq_pending, 48, 7, 0},
        {"DMX16 MOV DX,[mem] 27", false, dmx16.b, dmx16.n, 0, 0, 0, 0, 0, 0, 0, 27, 1, 0},
        {"straight line 9", true, line.b, line.n, 0, 0, 0, 0, 0, 0, 0, 9, 1, 0},
        {"IN/LOOPNE ZF set", false, loopne.b, loopne.n, 0, 0, 0, 0, 0, 0, 0, 1, 1, 0},
        {"IN/LOOPE ZF set", false, loope.b, loope.n, 0, 0, 0, 0, 0, 0, 0, 5, 1, 0},
        {"IN/LOOP 100, OPL timer 1 overflow", false, loop.b, loop.n, 0, 0, 0, 0, 0, 0, oplpoll_timer, 100, 2, 0},
        {"status poll until timer 1", false, poll.b, poll.n, 0, 0, 0, 0, 0, 0, oplpoll_timer, 74, 2, 0},
        {"AF undefined at the read (TEST/IN)", false, undef.b, undef.n, 0, 0, 0, 0, 0, 0, 0, 10, 10, 0},
        {"SP written in the loop", false, sp.b, sp.n, 0, 0, 0, 0, 0, 0, 0, 10, 10, 0},
        {"IN/DEC CX/JNZ 20, CF kept", false, dec.b, dec.n, 0, 0, 0, 0, V86_CF, 0, 0, 20, 1, 0},
        {"load from the VGA aperture", false, vga.b, vga.n, 0, 0, 0, 0, 0, 0, oplpoll_vga_ds, 10, 10, 0},
        {"branch back across a page", false, cross.b, cross.n, 0, 0, 0, 0, 0, 0, 0, 10, 10, 0xFF9},
        {"IRQ 0 pending inside (IF clear)", false, loop.b, loop.n, 0, 0, 0, 0, 0, 0, oplpoll_irq_pending, 100, 59, 0},
        {"IRQ 0 pending inside (IF clear)", true, duke100.b, duke100.n, 0, 0, 0, 0, 0, 0, oplpoll_irq_pending, 100, 59, 0},
        {"IRQ 0 delivered inside", false, loop.b, loop.n, 0, 0, 0, 0, 0, 0, oplpoll_irq_deliver, 101, 3, 0},
    };
    for (unsigned i = 0; i < ARRAY_SIZE(cases); i++) oplpoll_check(&cases[i]);
}
/* The window's vm_perf_cpu row carries oplpoll=runs/reads/insns, its
 * vm_perf_share row oplw=, the retired writes (fx-wc2-pmflags). */
static void test_oplpoll_record(void)
{
    uint64_t rate = g_tsc_per_ms, tsc = fake_tsc;
    g_tsc_per_ms = 1130000; fake_tsc = 1ull << 42;
    struct dosvm *v = fx27_vm(false);
    dosvm_pit_init(v); dosvm_opl_init(v);
    v->monitor.vif = false;
    /* mov cx,27; L: sub ax,ax; in al,dx; dec cx; jnz L; inc dx; mov al,1;
     * out dx,al; nop: 26 reads, 104 instructions after the first, then
     * (fx-wc2-pmflags) the data write in the same run: DEC, JNZ, INC, MOV and
     * the OUT, 5 instructions. */
    const uint8_t code[] = {0xB9, 27, 0, 0x29, 0xC0, 0xEC, 0x49, 0x75, 0xFA, 0x42, 0xB0, 0x01, 0xEE, 0x90};
    CHECK(!dosvm_write(v, fx27_linear(false), code, sizeof(code)));
    v->perf.report_tick = g_ticks;
    struct oplpoll_obs o;
    cur.tf.eip = 0; cur.tf.edx = 0x388;
    oplpoll_exec(v, cur.tf.cs, sizeof(code) - 1, OPLPOLL_ENTRY, &o);
    CHECK(o.exits == 1 && v->perf.oplpoll.runs == 1 && v->perf.oplpoll.reads == 26 && v->perf.oplpoll.writes == 1 &&
          v->perf.oplpoll.insns == 26 * 4 + 5);
    cpu_row[0] = share_row[0] = 0;
    g_ticks += DOSVM_PERF_INTERVAL; sti();
    dosvm_perf_report(v);
    const char *row = strstr(cpu_row, "oplpoll="), *w = strstr(share_row, " oplw=");
    CHECK(row && !strncmp(row, "oplpoll=1/26/109", 16) && w && !strcmp(w, " oplw=1"));
    destroy(v, true); empty();
    g_tsc_per_ms = rate; fake_tsc = tsc;
    printf("fx-oplpoll record: %s PASS\n", row ? row : "(missing)");
}
/* Refused before any decode, frame and counters unchanged: TF, an STI/MOV
 * SS shadow (V86), armed debug registers and the fx-tfleak return tracker
 * (PM32); the same frame without the condition retires the loop. */
static void test_oplpoll_refusals(void)
{
    static const char *const name[] = {"TF", "shadow", "DR7", "return tracker"};
    for (unsigned k = 0; k < 4; k++) {
        bool pm = k >= 2;
        struct dosvm *v = fx27_vm(pm);
        dosvm_pit_init(v); dosvm_opl_init(v);
        v->monitor.vif = false; v->dpmi.if_armed = false; v->dpmi.return_steps = 0;
        const uint8_t code[] = {0xEC, 0xE2, 0xFD, 0x90};    /* L: in al,dx; loop L; nop */
        CHECK(!dosvm_write(v, fx27_linear(pm) + 0x100, code, sizeof(code)));
        cur.tf.eip = fx27_code(pm) + 0x101; cur.tf.ecx = 10; cur.tf.edx = 0x388;
        v->frame_pm = pm;
        struct dpmi_seg seg, *cs = 0;
        if (pm) { CHECK(dpmi_seg(v, (uint16_t)cur.tf.cs, &seg)); cs = &seg; }
        struct v86_frame f = cur;
        if (k == 0) f.tf.eflags |= V86_TF;
        if (k == 1) { v->monitor.shadow = true; v->monitor.shadow_cs = (uint16_t)cur.tf.cs; }
        if (k == 2) v->dpmi.dr7 = 0x401;
        if (k == 3) v->dpmi.return_steps = 1;
        struct v86_frame before = f;
        unsigned reads = v->perf.oplpoll.reads, insns = v->perf.oplpoll.insns;
        CHECK(!dosvm_opl_poll(v, &f, cs));
        CHECK(!memcmp(&f, &before, sizeof(f)) && v->perf.oplpoll.reads == reads && v->perf.oplpoll.insns == insns);
        v->monitor.shadow = false; v->dpmi.dr7 = 0; v->dpmi.return_steps = 0;
        f = cur;
        CHECK(!dosvm_opl_poll(v, &f, cs));
        CHECK(v->perf.oplpoll.reads == reads + 9 && (f.tf.ecx & 0xFFFF) == 1 && f.tf.eip == fx27_code(pm) + 0x101);
        printf("fx-oplpoll refusal %s (%s): frame and counters unchanged; without it 9 reads retired PASS\n",
               name[k], pm ? "PM32" : "V86");
        destroy(v, true); empty();
    }
}
static void test_oplpoll(void)
{
    test_oplpoll_shapes();
    test_oplpoll_refusals();
    test_oplpoll_record();
}
#endif
