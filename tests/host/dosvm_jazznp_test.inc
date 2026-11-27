/* fx-jazznp: Jazz Jackrabbit (calibrations a99e03ba, 78cd2fa9, 17d4edfd on
 * Beta image ee36794b) returned to DOS right after Borland RTM's demand-load
 * faults ("[dpmi] exception n=0b error=0000026c cs=00b7 eip=0000362a",
 * LES BX,[BP-0Ah] on a block RTM allocated not present), with no record of
 * what ended it: the exception records stop after eight and then allow one
 * per second, and nothing names the client's exit.
 *
 * Part 1 (CPU probe). RTM.EXE's #NP handler (00B7:9576 in the host replay of
 * the shareware archive) does not restart the instruction itself: it keeps
 * the fault in globals, pushes an IRET frame (IP, CS, FLAGS of the fault)
 * below the faulting SS:SP, clears TF in the frame's FLAGS, points the
 * frame's CS:IP at its loader (00B7:951B), subtracts 6 from the frame's SP
 * and returns with RETF. The loader then runs on the client's own stack at
 * depth 0, makes the descriptor present (INT 31h 0009h/000Ch; DOS reads for
 * code) and IRETs to the faulting instruction. Independent probe, no game or
 * RTM bytes: libx86emu runs a 16-bit client that follows that protocol for
 * JZ_SEGS not-present selectors; the production monitor takes every exit.
 * IRQ 0 is raised at every instruction boundary of the run (one VM per
 * boundary), optionally followed 2 ms later by the f3-15 forced restore,
 * with: a protected-mode IRQ 0 handler or none (reflected to a real-mode
 * handler); a loader that also calls DOS (INT 21h through the MS-DOS
 * translation and a real-mode reflection); a loader that itself faults on a
 * second not-present selector first (a nested demand load, redirected to a
 * second loader instance); the fault inside a PUSHF/CLI ... POPF region (an
 * armed flags image, fx-16/fx-tfleak); the return tracker under QEMU's TF
 * selection and the breakpoint selection. Every run must reach the client's
 * HLT with every segment written once, the selectors present, no record
 * left, virtual IF enabled, the IRQ delivered once and no #DB at the client.
 * A #NP inside a protected-mode IRQ handler is not part of the probe: the
 * host runs that handler on the locked stack, the nested exception frame goes
 * right below the handler's SP (DPMI 0.9 section 3.1.2, HDPMI lpms_call_exc)
 * and RTM's own push of the restart frame overwrites it on any such host.
 *
 * Part 2 (records). After RTM-style #NP records fill the budget, the first
 * record of another vector is still written, suppressed records are counted,
 * and a client's termination writes "[dpmi] exit" with its exit code and the
 * last exception, printed or not.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifdef CIUKI_DOSVM_GUEST_CPU
#define JZ_SEGS 3u
#define JZ_MAIN 0x2F0u
#define JZ_NP 0x500u            /* RTM-style #NP handler */
#define JZ_LOADER 0x580u        /* its loader, entered through the edited frame */
#define JZ_IRQ0 0x700u          /* protected-mode IRQ 0 handler */
#define JZ_DB 0x7C0u            /* client #DB handler: HLT (a host step reached the client) */
#define JZ_TABLE 0x100u         /* DS: JZ_SEGS far pointers (offset 0, selector) */
#define JZ_GLOBAL 0x80u         /* DS: the fault's error code, as RTM's [704Eh] block */
#define JZ_EXTRA_PTR 0x90u      /* DS: far pointer the nested loader loads first */
#define JZ_SEG_AT 0x400u        /* DS: segment i at JZ_SEG_AT + 40h * i, limit 3Fh */
#define JZ_RM_IRQ 0x0054u       /* real-mode IRQ 0 handler segment (reflected variant) */
struct jznp {
    bool tracker_tf, dos, region, nested, rm_irq;
    unsigned ms;                /* 0, or DPMI_IF_WAIT_MS: a second exit forcing virtual IF */
    unsigned inject;            /* iteration at which IRQ 0 is raised; ~0u: none */
    uint16_t code, data, sel[JZ_SEGS], extra_sel;
    uint32_t base, data_base, stop;
    unsigned steps, client_db;
    char why[160];
};
static int jznp_cpu(struct dosvm *v, struct gcpu_event *ev)
{
    bool pm = !(cur.tf.eflags & V86_VM);
    struct gcpu_state s = {.eax=cur.tf.eax, .ebx=cur.tf.ebx, .ecx=cur.tf.ecx, .edx=cur.tf.edx,
        .esi=cur.tf.esi, .edi=cur.tf.edi, .ebp=cur.tf.ebp, .esp=pm ? iret_user_esp(v, &cur) : cur.tf.user_esp,
        .eip=cur.tf.eip, .eflags=cur.tf.eflags, .cs=cur.tf.cs, .ss=cur.tf.user_ss,
        .ds=pm ? cur.tf.ds : cur.ds, .es=pm ? cur.tf.es : cur.es, .fs=pm ? cur.tf.fs : cur.fs, .gs=pm ? cur.tf.gs : cur.gs,
        .ldt_limit=DPMI_LDT_ENTRIES * 8 - 1, .pm=pm};
    memcpy(s.dr, debug_addr, sizeof(s.dr)); s.dr7 = debug_dr7;
    if_cpu_vm = v;
    int rc = gcpu_run(&s, 1, ev);
    cur.tf.eax=s.eax; cur.tf.ebx=s.ebx; cur.tf.ecx=s.ecx; cur.tf.edx=s.edx;
    cur.tf.esi=s.esi; cur.tf.edi=s.edi; cur.tf.ebp=s.ebp; cur.tf.user_esp=s.esp;
    cur.tf.eip=s.eip; cur.tf.eflags=s.eflags | (cur.tf.eflags & V86_VM); cur.tf.cs=s.cs; cur.tf.user_ss=s.ss;
    if (pm) { cur.tf.ds=s.ds; cur.tf.es=s.es; cur.tf.fs=s.fs; cur.tf.gs=s.gs; }
    else { cur.ds=s.ds; cur.es=s.es; cur.fs=s.fs; cur.gs=s.gs; }
    return rc;
}
static void jz_put(uint8_t *c, unsigned *at, const uint8_t *bytes, unsigned n)
{ memcpy(c + *at, bytes, n); *at += n; }
static void jz_imm16(uint8_t *c, unsigned *at, uint8_t op, uint16_t value)
{ c[(*at)++] = op; c[(*at)++] = (uint8_t)value; c[(*at)++] = (uint8_t)(value >> 8); }
/* The client: main loop, RTM's #NP protocol, its loader, IRQ 0 and #DB. */
static void jznp_code(struct dosvm *v, struct jznp *t)
{
    uint8_t c[0x500] = {0};
    unsigned at = 0;
    /* main: mov si,TABLE; mov cx,N; L: [pushf; cli;] les bx,[si];
     * mov es:[bx],cx; [popf;] add si,4; loop L; hlt */
    jz_imm16(c, &at, 0xBE, JZ_TABLE);
    jz_imm16(c, &at, 0xB9, JZ_SEGS);
    unsigned loop = at;
    if (t->region) jz_put(c, &at, (const uint8_t[]){0x9C, 0xFA}, 2);
    jz_put(c, &at, (const uint8_t[]){0xC4, 0x1C, 0x26, 0x89, 0x0F}, 5);
    if (t->region) jz_put(c, &at, (const uint8_t[]){0x9D}, 1);
    jz_put(c, &at, (const uint8_t[]){0x83, 0xC6, 0x04, 0xE2}, 4);
    c[at] = (uint8_t)(loop - (at + 1)); at++;
    t->stop = JZ_MAIN + at;
    c[at++] = 0xF4;
    CHECK(at < JZ_NP - JZ_MAIN);
    /* #NP handler (RTM.EXE 00B7:9576): ten word pushes, BP frame:
     * [BP+18h] error, 1Ah IP, 1Ch CS, 1Eh FLAGS, 20h SP, 22h SS. */
    at = JZ_NP - JZ_MAIN;
    jz_put(c, &at, (const uint8_t[]){0x50, 0x51, 0x52, 0x53, 0x54, 0x55, 0x56, 0x57, 0x1E, 0x06, 0x8B, 0xEC}, 12);
    jz_imm16(c, &at, 0xB8, t->data);
    jz_put(c, &at, (const uint8_t[]){0x8E, 0xD8,                    /* mov ds,ax */
        0x8B, 0x46, 0x18, 0xA3, JZ_GLOBAL, 0x00,                    /* mov ax,[bp+18h]; mov [GLOBAL],ax */
        0x83, 0x6E, 0x20, 0x06,                                     /* sub word [bp+20h],6 */
        0xC4, 0x5E, 0x20,                                           /* les bx,[bp+20h] */
        0x8B, 0x46, 0x1A, 0x26, 0x89, 0x07,                         /* IP */
        0x8B, 0x46, 0x1C, 0x26, 0x89, 0x47, 0x02,                   /* CS */
        0x8B, 0x46, 0x1E, 0x26, 0x89, 0x47, 0x04,                   /* FLAGS */
        0x81, 0x66, 0x1E, 0xFF, 0xFE,                               /* and word [bp+1Eh],0FEFFh */
        0xC7, 0x46, 0x1A, (uint8_t)JZ_LOADER, (uint8_t)(JZ_LOADER >> 8),
        0x8C, 0x4E, 0x1C,                                           /* mov [bp+1Ch],cs */
        0x07, 0x1F, 0x5F, 0x5E, 0x5D, 0x5B, 0x5B, 0x5A, 0x59, 0x58, 0xCB}, 59);
    CHECK(at <= JZ_LOADER - JZ_MAIN);
    /* Loader (RTM 00B7:951B): on the faulting stack, the IRET frame on top.
     * It takes the fault's selector from the globals first (as RTM pushes
     * them), then optionally touches another not-present selector. */
    at = JZ_LOADER - JZ_MAIN;
    jz_put(c, &at, (const uint8_t[]){0x50, 0x53, 0x51, 0x52, 0x1E, 0x06}, 6);
    jz_imm16(c, &at, 0xB8, t->data);
    jz_put(c, &at, (const uint8_t[]){0x8E, 0xD8, 0x8B, 0x1E, JZ_GLOBAL, 0x00}, 6);       /* mov bx,[GLOBAL] */
    if (t->nested) {
        uint16_t extra = t->extra_sel & (uint16_t)~3u;                                    /* its #NP error code */
        jz_put(c, &at, (const uint8_t[]){0x81, 0xFB, (uint8_t)extra, (uint8_t)(extra >> 8), 0x74, 0x09}, 6); /* cmp bx,extra; je */
        jz_put(c, &at, (const uint8_t[]){0x53, 0xC4, 0x1E, JZ_EXTRA_PTR, 0x00,          /* push bx; les bx,[EXTRA] */
                                         0x26, 0xFF, 0x07, 0x5B}, 9);                    /* inc word es:[bx]; pop bx */
    }
    jz_put(c, &at, (const uint8_t[]){0x83, 0xCB, 0x03, 0xB9, 0xF2, 0x00, 0xB8, 0x09, 0x00, 0xCD, 0x31}, 11);
    if (t->dos) jz_put(c, &at, (const uint8_t[]){0xB4, 0x30, 0xCD, 0x21}, 4);            /* mov ah,30h; int 21h */
    jz_put(c, &at, (const uint8_t[]){0x07, 0x1F, 0x5A, 0x59, 0x5B, 0x58, 0xCF}, 7);
    CHECK(at <= JZ_IRQ0 - JZ_MAIN);
    at = JZ_IRQ0 - JZ_MAIN;
    jz_put(c, &at, (const uint8_t[]){0x50, 0xB0, 0x20, 0xE6, 0x20, 0x58, 0xCF}, 7);
    c[JZ_DB - JZ_MAIN] = 0xF4;
    CHECK(!dosvm_write(v, t->base + JZ_MAIN, c, sizeof(c)));
    const uint8_t rm_irq[] = {0x50, 0xB0, 0x20, 0xE6, 0x20, 0x58, 0xCF};
    CHECK(!dosvm_write(v, (uint32_t)JZ_RM_IRQ << 4, rm_irq, sizeof(rm_irq)));
}
/* JZ_SEGS + 1 data selectors in the client's data segment, not present
 * (0009h CL=72h: P=0, DPL 3, read/write data), as RTM marks its segments. */
static void jznp_selectors(struct dosvm *v, struct jznp *t)
{
    cur.tf.ecx = JZ_SEGS + 1; int31(v, 0x0000); CHECK(!cf());
    uint16_t first = r16(cur.tf.eax);
    int31(v, 0x0003); CHECK(!cf());
    uint16_t step_by = r16(cur.tf.eax);
    for (unsigned i = 0; i <= JZ_SEGS; i++) {
        uint16_t sel = (uint16_t)(first + i * step_by);
        uint32_t linear = t->data_base + JZ_SEG_AT + 0x40u * i;
        cur.tf.ebx = sel; cur.tf.ecx = linear >> 16; cur.tf.edx = linear & 0xFFFFu; int31(v, 0x0007); CHECK(!cf());
        cur.tf.ebx = sel; cur.tf.ecx = 0; cur.tf.edx = 0x3F; int31(v, 0x0008); CHECK(!cf());
        cur.tf.ebx = sel; cur.tf.ecx = 0x0072; int31(v, 0x0009); CHECK(!cf());
        struct dpmi_seg s; CHECK(dpmi_seg(v, sel, &s) && !s.present && s.base == linear);
        uint16_t far[2] = {0, sel};
        if (i < JZ_SEGS) { t->sel[i] = sel; CHECK(!dosvm_write(v, t->data_base + JZ_TABLE + 4 * i, far, 4)); }
        else { t->extra_sel = sel; CHECK(!dosvm_write(v, t->data_base + JZ_EXTRA_PTR, far, 4)); }
        uint16_t zero = 0; CHECK(!dosvm_write(v, linear, &zero, 2));
    }
}
static struct dosvm *jznp_vm(struct jznp *t)
{
    struct dosvm *v = dpmi_vm(true);
    irqstack_prepare(v, false, &t->code, &t->base);
    v->return_tracker_tf = t->tracker_tf;
    t->data = r16(cur.tf.ds);
    t->data_base = seg_base(v, t->data);
    jznp_selectors(v, t);
    cur.tf.ebx = 0x0B; cur.tf.ecx = t->code; cur.tf.edx = JZ_NP; int31(v, 0x0203); CHECK(!cf());
    cur.tf.ebx = 0x01; cur.tf.ecx = t->code; cur.tf.edx = JZ_DB; int31(v, 0x0203); CHECK(!cf());
    if (!t->rm_irq) { cur.tf.ebx = 0x08; cur.tf.ecx = t->code; cur.tf.edx = JZ_IRQ0; int31(v, 0x0205); CHECK(!cf()); }
    uint16_t ivt[2] = {0, JZ_RM_IRQ};
    CHECK(!dosvm_write(v, 8 * 4, ivt, 4));
    jznp_code(v, t);
    cur.tf.eip = JZ_MAIN; cur.tf.eflags = V86_IF | 2; v->monitor.vif = true;
    device_out(v, 0x21, 0xFE);
    step(v, 0x20, 0);                           /* an observed boundary: the decode seed */
    CHECK(!left && in_pm() && cur.tf.eip == JZ_MAIN && v->monitor.vif && !v->dpmi.depth);
    return v;
}
/* A physical timer interrupt exits at the current boundary with IRQ 0
 * raised; with ms a second exit follows that much later. A delivery that
 * switches to V86 (the reflected handler) re-enters the VM (left). */
static void jznp_irq0(struct dosvm *v, unsigned ms)
{
    CHECK(dosvm_irq_raise(dosvm_key(v), 0)); step(v, 0x20, 0);
    if (ms) { g_ticks += ms; step(v, 0x20, 0); }
}
static bool jznp_run(struct dosvm *v, struct jznp *t)
{
    bool shadow = false;
    for (unsigned n = 0; n < 20000; n++) {
        if (n == t->inject && !shadow) jznp_irq0(v, t->ms);
        else if (n == t->inject) t->inject++;            /* no physical IRQ inside a MOV SS shadow */
        struct gcpu_event ev;
        int rc = jznp_cpu(v, &ev);
        t->steps++;
        shadow = ev.ss_shadow;
        if (rc == GCPU_BUDGET) continue;
        if (in_pm() && r16(cur.tf.cs) == t->code && ev.vector == 13 && !ev.err) {
            if (cur.tf.eip == t->stop) return true;
            if (cur.tf.eip == JZ_DB) { t->client_db++; snprintf(t->why, sizeof(t->why), "client #DB"); return false; }
        }
        if (ev.vector == 1) debug_dr6 = ev.dr6;
        if (ev.vector == 14) fake_cr2 = ev.cr2;
        step(v, ev.vector, ev.err);
        if (v->info.state >= DOSVM_STOPPING) {
            snprintf(t->why, sizeof(t->why), "VM stopped reason=%u vector=%u at %04x:%08x", v->info.reason,
                     v->info.fault_vector, r16(cur.tf.cs), cur.tf.eip);
            return false;
        }
    }
    snprintf(t->why, sizeof(t->why), "no HLT (at %04x:%08x depth %u)", r16(cur.tf.cs), cur.tf.eip, v->dpmi.depth);
    return false;
}
/* One run; the expectations every boundary must meet. */
static bool jznp_case(struct jznp *t, unsigned *steps)
{
    struct dosvm *v = jznp_vm(t);
    unsigned exceptions = v->dpmi.stats.exceptions;
    bool ok = jznp_run(v, t);
    unsigned loads = JZ_SEGS + t->nested;
    if (ok) {
        for (unsigned i = 0; i < JZ_SEGS && ok; i++) {
            struct dpmi_seg s = {0}; uint16_t value = 0;
            ok = dpmi_seg(v, t->sel[i], &s) && s.present &&
                 !dosvm_read(v, t->data_base + JZ_SEG_AT + 0x40u * i, &value, 2) && value == JZ_SEGS - i;
            if (!ok) snprintf(t->why, sizeof(t->why), "segment %u present=%u value=%u", i, s.present, value);
        }
    }
    if (ok && t->nested) {
        uint16_t count = 0;
        ok = !dosvm_read(v, t->data_base + JZ_SEG_AT + 0x40u * JZ_SEGS, &count, 2) && count == JZ_SEGS;
        if (!ok) snprintf(t->why, sizeof(t->why), "nested loads counted %u", count);
    }
    if (ok && (v->dpmi.depth || v->dpmi.stats.exceptions - exceptions != loads || !v->monitor.vif ||
               (cur.tf.eflags & V86_TF) || v->dpmi.client_tf)) {
        ok = false;
        snprintf(t->why, sizeof(t->why), "depth=%u exceptions=%u/%u vif=%u tf=%u client_tf=%u", v->dpmi.depth,
                 v->dpmi.stats.exceptions - exceptions, loads, v->monitor.vif, !!(cur.tf.eflags & V86_TF), v->dpmi.client_tf);
    }
    if (ok && t->inject != ~0u && v->monitor.stats.delivered[0] != 1) {
        ok = false;
        snprintf(t->why, sizeof(t->why), "IRQ 0 delivered %u times", (unsigned)v->monitor.stats.delivered[0]);
    }
    if (steps) *steps = t->steps;
    destroy(v, true); empty();
    return ok;
}
static void test_jazznp_cpu(void)
{
    const struct gcpu_ops ops = {if_cpu_read, if_cpu_write, bios_cpu_descriptor, if_cpu_unexpected, 0};
    gcpu_init(&ops);
    unsigned runs = 0, failed = 0, variants = 0;
    for (unsigned tracker = 0; tracker < 2; tracker++)
    for (unsigned rm = 0; rm < 2; rm++)
    for (unsigned nested = 0; nested < 2; nested++)
    for (unsigned dos = 0; dos < 2; dos++)
    for (unsigned region = 0; region < 2; region++)
    for (unsigned forced = 0; forced < 2; forced++) {
        struct jznp base = {.tracker_tf = tracker, .rm_irq = rm, .nested = nested, .dos = dos, .region = region,
                            .ms = forced ? DPMI_IF_WAIT_MS : 0, .inject = ~0u};
        struct jznp t = base;
        unsigned total = 0;
        variants++;
        char name[96];
        snprintf(name, sizeof(name), "tracker=%s irq=%s nested=%u dos=%u region=%u forced=%u",
                 tracker ? "tf" : "bp", rm ? "real-mode" : "pm", nested, dos, region, forced);
        if (!jznp_case(&t, &total)) {
            failed++; runs++;
            fprintf(stderr, "fx-jazznp %s no IRQ: %s\n", name, t.why);
            continue;
        }
        unsigned variant_failed = 0;
        for (unsigned b = 0; b < total; b++) {
            t = base; t.inject = b;
            runs++;
            if (jznp_case(&t, 0)) continue;
            failed++;
            if (variant_failed++ < 3) fprintf(stderr, "fx-jazznp %s IRQ at boundary %u/%u: %s\n", name, b, total, t.why);
        }
    }
    gcpu_done(); if_cpu_vm = 0;
    printf("fx-jazznp: %u of %u runs fail (%u variants)\n", failed, runs, variants);
    CHECK(!failed && variants == 64);
    puts("fx-jazznp RTM demand loads (#NP handler edits the frame to its loader, loader IRETs to the fault) with IRQ 0 at every boundary (PM and real-mode handler, DOS and a nested demand load in the loader, armed CLI region, forced IF, tracker tf/bp) PASS");
}
#else
static void test_jazznp_cpu(void) { puts("fx-jazznp CPU probe: SKIP (no libx86emu headers)"); }
#endif
/* Part 2: nine RTM-style #NP faults within one tick (the eight-record budget
 * full), then a #GP the client also handles, then INT 21h/4CD8h from
 * protected mode (Borland Pascal's exit code 216 after a GP fault). */
static void test_jazznp_records(void)
{
    struct dosvm *v = dpmi_vm(true);
    struct dpmi *d = &v->dpmi;
    v86_start(); enter(v, false);
    uint16_t code = r16(cur.tf.cs);
    cur.tf.ebx = 0x0B; cur.tf.ecx = code; cur.tf.edx = 0x760; int31(v, 0x0203); CHECK(!cf());
    cur.tf.ebx = 0x0D; cur.tf.ecx = code; cur.tf.edx = 0x760; int31(v, 0x0203); CHECK(!cf());
    unsigned records = dpmi_exception_logs, ends = dpmi_end_logs;
    struct v86_frame before = cur;
    for (unsigned i = 0; i < 9; i++) {
        uint8_t les[2] = {0xC4, 0x1C};
        exec(v, les, 2, 11, 0x0174 + 8 * i);                    /* #NP(selector) */
        CHECK(in_pm() && cur.tf.eip == 0x760 && d->depth == 1);
        pm_retf(v); at_stub(v, DPMI_PM_EXCRET);
        CHECK(in_pm() && cur.tf.eip == before.tf.eip && !d->depth);
    }
    unsigned np_records = dpmi_exception_logs - records;
    uint8_t lgdt[3] = {0x0F, 0x01, 0x10};
    exec(v, lgdt, 3, 13, 0);                                       /* #GP(0), same tick */
    CHECK(in_pm() && cur.tf.eip == 0x760 && d->depth == 1);
    bool gp_record = dpmi_exception_logs == records + np_records + 1 && strstr(dpmi_exception_log, " n=0d ") &&
                     strstr(dpmi_exception_log, " suppressed=1");
    uint16_t ex[8]; CHECK(!dosvm_read(v, d->hstack.base + DPMI_HSTACK_BYTES - 16, ex, 16));
    ex[3] = (uint16_t)(before.tf.eip + 3);
    CHECK(!dosvm_write(v, d->hstack.base + DPMI_HSTACK_BYTES - 16, ex, 16));
    pm_retf(v); at_stub(v, DPMI_PM_EXCRET);
    CHECK(in_pm() && !d->depth);
    cur.tf.eax = 0x4CD8; pm_int(v, 0x21);
    bool exit_record = dpmi_end_logs == ends + 1 && strstr(dpmi_end_log, " code=d8 ") &&
                       strstr(dpmi_end_log, " exceptions=10 ") && strstr(dpmi_end_log, " last=0d ") &&
                       strstr(dpmi_end_log, " suppressed=0 ");
    printf("fx-jazznp records: #NP records %u of 9, #GP record %s, exit record %s\n", np_records,
           gp_record ? dpmi_exception_log : "missing", exit_record ? dpmi_end_log : "missing");
    CHECK(np_records == 8 && gp_record && exit_record);
    destroy(v, true); empty();
    puts("fx-jazznp records: a full #NP budget keeps the first #GP and counts the suppressed record; the exit names code d8 and the last exception PASS");
}
static void test_jazznp(void)
{
    test_jazznp_records();
    test_jazznp_cpu();
}
