/* fx-q1track: DOS Quake kept the DPMI return tracker armed for the whole
 * game (T23 trial 93d20d3f on beta-img9, gen=58564: vm_perf_tracker
 * armed=41,700 hits=27,793 per 5 s, one #DB exit at 39 us each, lean=0,
 * cadence_clock cli_hits=cli_learned=cli_missed=0). QUAKE.EXE is DJGPP v2:
 * its disable()/enable() are __dpmi_get_and_{disable,enable}_virtual_
 * interrupt_state (INT 31h 0900h/0901h, DPMI 0.9 section 17), so the game
 * never executes a PM CLI and never proves a CLI site; fx-16's "before any
 * site was proven" seed demand never lapsed and every PM trap re-seeded the
 * tracker. Independent model, no game bytes: Sys_FloatTime's PIT latch read
 * through dos_outportb/dos_inportb (Quake's GPL sys_dos.c, dos_v2.c), the
 * 0900h/0901h wrappers and a busy loop, one physical timer exit per simulated
 * millisecond, run by libx86emu under the production monitor (#GP(0) in
 * trap_dispatch's order: dosvm_trap_fast, then dosvm_trap). Both tracker
 * selections (T23 breakpoint, QEMU TF). Reports the debug exits and
 * tracker counts per simulated second. Control cases: a client whose
 * PUSHFD; POP EAX; CLI site appears only after the first second (Watcom/
 * Apogee style) is armed at its first execution and settles the demand.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifdef CIUKI_DOSVM_GUEST_CPU
#define Q1T_MAIN 0x300u
struct q1t_count { unsigned db, db_return, pit, fast, lean, armed, hits, fallbacks, wanted, cli_armed; };
static void q1t_take(struct dosvm *v, struct q1t_count *c, unsigned db, unsigned db_return, unsigned pit, unsigned wanted)
{
    *c = (struct q1t_count){.db = db, .db_return = db_return, .pit = pit, .fast = v->perf.fast_exits,
        .lean = v->perf.lean_exits, .armed = v->perf.return_armed, .hits = v->perf.return_hits,
        .fallbacks = v->perf.return_fallbacks, .wanted = wanted, .cli_armed = v->dpmi.stats.if_armed};
}
static struct q1t_count q1t_diff(const struct q1t_count *a, const struct q1t_count *b)
{
    return (struct q1t_count){b->db - a->db, b->db_return - a->db_return, b->pit - a->pit, b->fast - a->fast,
        b->lean - a->lean, b->armed - a->armed, b->hits - a->hits, b->fallbacks - a->fallbacks,
        b->wanted - a->wanted, b->cli_armed - a->cli_armed};
}
/* main: call floattime; call disable (0900h); push eax; nop; pop eax;
 * call enable (0901h); call hook; mov ecx,8; l: add eax,ecx; loop l;
 * jmp main. floattime: push ebp; mov ebp,esp; push 0; push 43h; call
 * outportb; add esp,8; push 40h; call inportb; add esp,4; mov ebx,eax;
 * push 40h; call inportb; add esp,4; mov esp,ebp; pop ebp; ret.
 * outportb: mov edx,[esp+4]; mov eax,[esp+8]; out dx,al; ret.
 * inportb: mov edx,[esp+4]; xor eax,eax; in al,dx; ret. disable/enable:
 * push ebp; mov ebp,esp; mov ax,090xh; int 31h; movzx eax,al; mov esp,ebp;
 * pop ebp; ret. hook: ret, or (late site) pushfd; pop eax; cli; nop;
 * push eax; popfd; ret. Offsets from Q1T_MAIN. */
static unsigned q1t_code(uint8_t *c)
{
    unsigned at = 0;
    tfleak_call(c, &at, true, 0x40); tfleak_call(c, &at, true, 0xA0);
    tfleak_put(c, &at, (const uint8_t[]){0x50, 0x90, 0x58}, 3);
    tfleak_call(c, &at, true, 0xB0); tfleak_call(c, &at, true, 0xC0);
    tfleak_put(c, &at, (const uint8_t[]){0xB9, 0x08, 0x00, 0x00, 0x00, 0x01, 0xC8, 0xE2, 0xFC, 0xEB}, 10);
    c[at] = (uint8_t)(0 - (at + 1)); at++;
    unsigned end = at;
    at = 0x40;
    tfleak_put(c, &at, (const uint8_t[]){0x55, 0x89, 0xE5, 0x6A, 0x00, 0x6A, 0x43}, 7);
    tfleak_call(c, &at, true, 0x80);
    tfleak_put(c, &at, (const uint8_t[]){0x83, 0xC4, 0x08, 0x6A, 0x40}, 5);
    tfleak_call(c, &at, true, 0x90);
    tfleak_put(c, &at, (const uint8_t[]){0x83, 0xC4, 0x04, 0x89, 0xC3, 0x6A, 0x40}, 7);
    tfleak_call(c, &at, true, 0x90);
    tfleak_put(c, &at, (const uint8_t[]){0x83, 0xC4, 0x04, 0x89, 0xEC, 0x5D, 0xC3}, 7);
    at = 0x80; tfleak_put(c, &at, (const uint8_t[]){0x8B, 0x54, 0x24, 0x04, 0x8B, 0x44, 0x24, 0x08, 0xEE, 0xC3}, 10);
    at = 0x90; tfleak_put(c, &at, (const uint8_t[]){0x8B, 0x54, 0x24, 0x04, 0x31, 0xC0, 0xEC, 0xC3}, 8);
    for (unsigned k = 0; k < 2; k++) {
        at = 0xA0 + k * 0x10;
        tfleak_put(c, &at, (const uint8_t[]){0x55, 0x89, 0xE5, 0x66, 0xB8, (uint8_t)k, 0x09, 0xCD, 0x31,
                                             0x0F, 0xB6, 0xC0, 0x89, 0xEC, 0x5D, 0xC3}, 16);
    }
    c[0xC0] = 0xC3;
    return end;
}
static const uint8_t q1t_site[] = {0x9C, 0x58, 0xFA, 0x90, 0x50, 0x9D, 0xC3};
/* Runs ms simulated milliseconds of the loop; per second the counts. With
 * late_site the hook becomes a PUSHFD; POP EAX; CLI region at 1.5 s. */
static bool q1t_case(bool tracker_tf, bool late_site, unsigned ms, struct q1t_count *first, struct q1t_count *steady)
{
    struct dosvm *v = dpmi_vm(true);
    uint16_t code; uint32_t base;
    irqstack_prepare(v, true, &code, &base);
    v->return_tracker_tf = tracker_tf;
    uint8_t c[0x100] = {0};
    q1t_code(c);
    CHECK(!dosvm_write(v, base + Q1T_MAIN, c, sizeof(c)));
    cur.tf.eip = Q1T_MAIN; cur.tf.eflags = V86_IF | 2; v->monitor.vif = true;
    device_out(v, 0x21, 0xFF);                  /* the BIOS IRQ 0 is not the point here */
    step(v, 0x20, 0);
    CHECK(!left && in_pm() && cur.tf.eip == Q1T_MAIN);
    uint64_t t0 = g_ticks;
    unsigned db = 0, db_return = 0, pit = 0, wanted = 0, slices = 0, ints = 0;
    struct q1t_count mark[4];
    unsigned marks = 0;
    q1t_take(v, &mark[marks++], 0, 0, 0, 0);
    bool ok = true, patched = false;
    while (g_ticks - t0 < ms && ok) {
        if (!in_pm()) { fprintf(stderr, "fx-q1track: left PM at %04x:%08x\n", r16(cur.tf.cs), cur.tf.eip); ok = false; break; }
        if (late_site && !patched && g_ticks - t0 >= 1500 && r16(cur.tf.cs) == code && cur.tf.eip == Q1T_MAIN) {
            CHECK(!dosvm_write(v, base + Q1T_MAIN + 0xC0, q1t_site, sizeof(q1t_site)));
            patched = true;
        }
        struct gcpu_event ev;
        int rc = tfleak_cpu(v, &ev, 8);
        if (rc != GCPU_BUDGET) {
            if (ev.vector == 1) {
                db++; debug_dr6 = ev.dr6;
                if (v->dpmi.return_steps || v->dpmi.return_step) db_return++;
            }
            if (ev.vector == 13 && (ev.err & 3) == 2) ints++;
            if (ev.vector == 13 && !ev.err) {
                if (r16(cur.tf.cs) == code && (cur.tf.eip == Q1T_MAIN + 0x88 || cur.tf.eip == Q1T_MAIN + 0x96)) pit++;
                step_entry(v);
            } else step(v, ev.vector, ev.err);
            if (v->info.state >= DOSVM_STOPPING || v->dpmi.stats.exceptions) { ok = false; break; }
        }
        if (++slices % 8 == 0) {                /* one physical timer exit per simulated ms */
            g_ticks++;
            step(v, 0x20, 0);
            wanted += dpmi_seed_wanted(v);
            if (g_ticks - t0 == 1000 && marks < 4) q1t_take(v, &mark[marks++], db, db_return, pit, wanted);
        }
    }
    q1t_take(v, &mark[marks++], db, db_return, pit, wanted);
    ok = ok && marks == 3 && ints && pit && (!late_site || patched);
    *first = q1t_diff(&mark[0], &mark[1]);
    *steady = q1t_diff(&mark[1], &mark[2]);
    printf("fx-q1track %s tracker=%s: first 1000 ms db=%u (tracker %u) pit=%u fast=%u lean=%u armed=%u hits=%u fallback=%u "
           "seed_ms=%u | then %u ms db=%u (tracker %u) pit=%u fast=%u lean=%u armed=%u hits=%u fallback=%u seed_ms=%u cli_armed=%u\n",
           late_site ? "late-site" : "quake", tracker_tf ? "tf" : "breakpoint",
           first->db, first->db_return, first->pit, first->fast, first->lean, first->armed, first->hits, first->fallbacks,
           first->wanted, ms - 1000, steady->db, steady->db_return, steady->pit, steady->fast, steady->lean,
           steady->armed, steady->hits, steady->fallbacks, steady->wanted, steady->cli_armed);
    destroy(v, true); empty();
    return ok;
}
static void test_q1track(void)
{
    const struct gcpu_ops ops = {if_cpu_read, if_cpu_write, bios_cpu_descriptor, if_cpu_unexpected, 0};
    gcpu_init(&ops);
    if (g_ticks < 5000) g_ticks = 5000;
    unsigned failed = 0;
    for (unsigned tf = 0; tf < 2; tf++) {
        struct q1t_count first, steady;
        bool ok = q1t_case(tf, false, 3000, &first, &steady);
        /* The first second keeps fx-16's demand (no site yet); after it no
         * seed, no tracker, no #DB; the PIT reads retire at trap entry. */
        ok = ok && (first.armed || first.fallbacks) && first.db && !steady.db && !steady.armed && !steady.hits && !steady.fallbacks &&
             !steady.wanted && steady.pit && steady.lean >= steady.pit;    /* fast exits are a subset */
        failed += !ok;
        bool late = q1t_case(tf, true, 3000, &first, &steady);
        /* The late PUSHFD; POP EAX; CLI site is armed at once (its own
         * planted TF retires at the POPFD) and settles: the demand it
         * restarts, if any, lapses again within a second. */
        late = late && steady.cli_armed && steady.wanted < 1000 && steady.pit;
        failed += !late;
        if (!ok || !late) fprintf(stderr, "fx-q1track tracker=%s: FAIL (quake %u, late-site %u)\n", tf ? "tf" : "breakpoint", ok, late);
    }
    gcpu_done(); if_cpu_vm = 0;
    CHECK(!failed);
    printf("fx-q1track: %u of 4 cases fail\n", failed);
    puts("fx-q1track DJGPP Quake model (PIT latch reads, INT 31h 0900h/0901h, no PM CLI): the seed demand lapses after the first second, then no tracker and no #DB exit; a late CLI site still arms and settles PASS");
}
#else
static void test_q1track(void) { puts("fx-q1track CPU probe: SKIP (no libx86emu headers)"); }
#endif
