/* fx-tfleak: Duke Nukem 3D (5dd86ddd on Beta image 847d5a3b) left the game
 * mid-level with "[dpmi] exception n=01 cs=01f7 eip=0027624c code=595b8bc0c38d":
 * a single-step trap reached its 32-bit DPMI client at depth 0, outside any
 * IRQ. DUKE3D.EXE (v1.3d) has those bytes once; before them is the Apogee
 * timer code TS_SetTaskRate: PUSHFD; POP EAX; CLI; MOV ESI,EAX (the saved
 * image), the rate computation, CALL TS_SetClockSpeed/TS_SetTimerToMaxTaskRate
 * (each its own PUSHFD; POP EAX; CLI ... PUSH EAX; POPFD), then MOV EAX,ESI;
 * PUSH EAX; POPFD; POP ESI, and the #DB EIP is the POP ECX after POP ESI.
 * The f3-06 monitor planted TF in EAX at the outer CLI (a register image).
 * Once virtual IF is set inside that region (the f3-15 2 ms recovery forces
 * it while IRQ 0 is pending, or a nested STI), the inner CLI arms its own
 * image and armed_prune forgot the register image, whose TF still sat in
 * ESI: the outer POPFD's trap had no owner and was reflected.
 * Independent probe, no game bytes: libx86emu runs the client one
 * instruction per slice and the production monitor takes every exit, so a
 * physical IRQ can be placed at any instruction boundary. Each case arms a
 * host single step at one boundary (saved register/stack image, f3-15
 * recovery step, return tracker under QEMU's TF selection and the
 * breakpoint selection, STI-shadow step) and must reach its HLT without a
 * #DB at the client's handler; a client that sets TF itself (POPF, or its
 * exception handler's frame, as a DPMI debugger does) must get its #DB.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifdef CIUKI_DOSVM_GUEST_CPU
#define TFLEAK_DB 0x7C0u       /* client #DB handler: HLT */
#define TFLEAK_IRQ0 0x700u     /* client IRQ 0 handler */
#define TFLEAK_EXC0 0x7A0u     /* client #DE handler */
#define TFLEAK_EXC3 0x780u     /* client #BP handler */
static int tfleak_cpu(struct dosvm *v, struct gcpu_event *ev, unsigned max)
{
    struct gcpu_state s = {.eax=cur.tf.eax, .ebx=cur.tf.ebx, .ecx=cur.tf.ecx, .edx=cur.tf.edx,
        .esi=cur.tf.esi, .edi=cur.tf.edi, .ebp=cur.tf.ebp, .esp=iret_user_esp(v, &cur),
        .eip=cur.tf.eip, .eflags=cur.tf.eflags, .cs=cur.tf.cs, .ss=cur.tf.user_ss,
        .ds=cur.tf.ds, .es=cur.tf.es, .fs=cur.tf.fs, .gs=cur.tf.gs,
        .ldt_limit=DPMI_LDT_ENTRIES * 8 - 1, .pm=!(cur.tf.eflags & V86_VM)};
    memcpy(s.dr, debug_addr, sizeof(s.dr)); s.dr7 = debug_dr7;
    if_cpu_vm = v;
    int rc = gcpu_run(&s, max, ev);
    cur.tf.eax=s.eax; cur.tf.ebx=s.ebx; cur.tf.ecx=s.ecx; cur.tf.edx=s.edx;
    cur.tf.esi=s.esi; cur.tf.edi=s.edi; cur.tf.ebp=s.ebp; cur.tf.user_esp=s.esp;
    cur.tf.eip=s.eip; cur.tf.eflags=s.eflags | (cur.tf.eflags & V86_VM); cur.tf.cs=s.cs; cur.tf.user_ss=s.ss;
    cur.tf.ds=s.ds; cur.tf.es=s.es; cur.tf.fs=s.fs; cur.tf.gs=s.gs;
    return rc;
}
struct tfleak {
    const char *name;
    bool bits32, tracker_tf;
    unsigned variant;
    uint16_t code;
    uint32_t base, stop;
    unsigned phase, client_db, exceptions, steps;
    bool frame_tf;              /* a client exception frame carried TF */
    void (*hook)(struct dosvm *, struct tfleak *);
};
static void tfleak_put(uint8_t *c, unsigned *at, const uint8_t *bytes, unsigned n)
{ memcpy(c + *at, bytes, n); *at += n; }
/* CALL rel16/rel32 at buffer offset *at to buffer offset target. */
static void tfleak_call(uint8_t *c, unsigned *at, bool bits32, unsigned target)
{
    unsigned len = bits32 ? 5 : 3;
    int32_t rel = (int32_t)target - (int32_t)(*at + len);
    c[*at] = 0xE8; memcpy(c + *at + 1, &rel, len - 1); *at += len;
}
static bool tfleak_at(struct dosvm *v, const struct tfleak *t, uint32_t eip, unsigned depth)
{ return in_pm() && r16(cur.tf.cs) == t->code && cur.tf.eip == eip && v->dpmi.depth == depth; }
/* A physical timer interrupt exits at the current boundary with IRQ 0
 * raised; with ms > 0 a second exit follows that much later (the f3-15
 * recovery's DPMI_IF_WAIT_MS forced restore). */
static void tfleak_irq0(struct dosvm *v, unsigned ms)
{
    CHECK(dosvm_irq_raise(dosvm_key(v), 0)); step(v, 0x20, 0); CHECK(!left);
    if (ms) { g_ticks += ms; step(v, 0x20, 0); CHECK(!left); }
}
/* A TF left in the client's frame belongs to a live host step. */
static bool tfleak_tf_owned(const struct dosvm *v)
{ return !(cur.tf.eflags & V86_TF) || v->dpmi.if_step || v->dpmi.return_step || v->dpmi.shadow_step; }
static void tfleak_report(struct dosvm *v, const struct tfleak *t, bool ok)
{
    if (ok) return;
#ifdef DPMI_IF_LOOSE_MAX
    unsigned loose = v->dpmi.cli.loose, claimed = v->dpmi.cli.loose_claimed;
#else
    unsigned loose = 0, claimed = 0;    /* the same file builds against the monitor before fx-tfleak */
#endif
    fprintf(stderr, "fx-tfleak %s: LEAK/FAIL client #DB=%u exceptions=%u frame_tf=%u phase=%u at %04x:%08x tf=%u vif=%u armed=%u "
            "loose=%u/%u steps=%u/%u/%u irq0=%u (%s)\n",
            t->name, t->client_db, t->exceptions, t->frame_tf, t->phase, r16(cur.tf.cs), cur.tf.eip, !!(cur.tf.eflags & V86_TF),
            v->monitor.vif, v->dpmi.if_armed, loose, claimed, v->dpmi.if_step,
            v->dpmi.return_step, v->dpmi.shadow_step, (unsigned)v->monitor.stats.delivered[0],
            dpmi_exception_logs ? dpmi_exception_log : "no exception record");
}
/* Runs the client one instruction per slice until the HLT at code:stop
 * (true) or at the #DB handler (a reflected single step, false). A real-mode
 * reflection runs the fake DOS IRET and the host's return stub. */
static bool tfleak_run(struct dosvm *v, struct tfleak *t)
{
    for (unsigned n = 0; n < 4000; n++) {
        if (!in_pm()) { rm_iret_roundtrip_dos(v); CHECK(in_pm()); continue; }  /* a mode switch re-enters (left) */
        if (t->hook) t->hook(v, t);
        struct gcpu_event ev;
        int rc = tfleak_cpu(v, &ev, 1);
        t->steps++;
        if (rc == GCPU_BUDGET) continue;
        if (r16(cur.tf.cs) == t->code && ev.vector == 13 && !ev.err) {
            if (cur.tf.eip == t->stop) return true;
            if (cur.tf.eip == TFLEAK_DB) { t->client_db++; return false; }
        }
        if (ev.vector == 1) debug_dr6 = ev.dr6;
        if (ev.vector == 14) fake_cr2 = ev.cr2;
        unsigned exceptions = v->dpmi.stats.exceptions;
        step(v, ev.vector, ev.err);
        if (v->info.state >= DOSVM_STOPPING) {
            fprintf(stderr, "fx-tfleak %s: VM stopped at %04x:%08x\n", t->name, r16(cur.tf.cs), cur.tf.eip);
            return false;
        }
        if (v->dpmi.stats.exceptions != exceptions) {
            t->exceptions++;
            /* The client handler's frame: EFLAGS in slot 5 of the client's width. */
            uint32_t w = t->bits32 ? 4 : 2, lin, flags = 0;
            if (dpmi_ptr(v, (uint16_t)cur.tf.user_ss, (t->bits32 ? cur.tf.user_esp : (uint16_t)cur.tf.user_esp) + 5 * w,
                         w, false, &lin) && !dosvm_read(v, lin, &flags, w) && (flags & V86_TF)) t->frame_tf = true;
        }
    }
    fprintf(stderr, "fx-tfleak %s: no HLT (at %04x:%08x depth %u)\n", t->name, r16(cur.tf.cs), cur.tf.eip, v->dpmi.depth);
    return false;
}
/* A 32-bit (DOS/4GW) or 16-bit client, code from 2F0h; IRQ 0 hooked at
 * TFLEAK_IRQ0, #DB at TFLEAK_DB (HLT), #DE (skip the 2-byte DIV) and #BP
 * (set TF in the frame, a debugger's step); IRQ 0 alone unmasked. */
static struct dosvm *tfleak_vm(struct tfleak *t, const uint8_t *main, unsigned main_len,
                               const uint8_t *isr, unsigned isr_len)
{
    struct dosvm *v = dpmi_vm(true);
    irqstack_prepare(v, t->bits32, &t->code, &t->base);
    v->return_tracker_tf = t->tracker_tf;
    cur.tf.ebx = 0x08; cur.tf.ecx = t->code; cur.tf.edx = TFLEAK_IRQ0; int31(v, 0x0205); CHECK(!cf());
    cur.tf.ebx = 0x01; cur.tf.ecx = t->code; cur.tf.edx = TFLEAK_DB; int31(v, 0x0203); CHECK(!cf());
    cur.tf.ebx = 0x00; cur.tf.ecx = t->code; cur.tf.edx = TFLEAK_EXC0; int31(v, 0x0203); CHECK(!cf());
    cur.tf.ebx = 0x03; cur.tf.ecx = t->code; cur.tf.edx = TFLEAK_EXC3; int31(v, 0x0203); CHECK(!cf());
    CHECK(!dosvm_write(v, t->base + 0x2F0, main, main_len));
    CHECK(!dosvm_write(v, t->base + TFLEAK_IRQ0, isr, isr_len));
    const uint8_t hlt = 0xF4;
    CHECK(!dosvm_write(v, t->base + TFLEAK_DB, &hlt, 1));
    const uint8_t de[] = {0x83, 0x44, 0x24, 0x0C, 0x02, 0xCB}, de16[] = {0x67, 0x83, 0x44, 0x24, 0x06, 0x02, 0xCB};
    const uint8_t bp[] = {0x81, 0x4C, 0x24, 0x14, 0x00, 0x01, 0x00, 0x00, 0xCB};
    const uint8_t bp16[] = {0x67, 0x81, 0x4C, 0x24, 0x0A, 0x00, 0x01, 0xCB};
    CHECK(!dosvm_write(v, t->base + TFLEAK_EXC0, t->bits32 ? de : de16, t->bits32 ? sizeof(de) : sizeof(de16)));
    CHECK(!dosvm_write(v, t->base + TFLEAK_EXC3, t->bits32 ? bp : bp16, t->bits32 ? sizeof(bp) : sizeof(bp16)));
    cur.tf.eip = 0x2F0; cur.tf.eflags = V86_IF | 2; v->monitor.vif = true;
    device_out(v, 0x21, 0xFE);
    step(v, 0x20, 0);                           /* an observed boundary: the decode seed */
    CHECK(!left && in_pm() && cur.tf.eip == 0x2F0 && v->monitor.vif && !v->dpmi.depth);
    return v;
}
static const uint8_t tfleak_eoi[] = {0xB0, 0x20, 0xE6, 0x20, 0xCF};                 /* mov al,20h; out 20h,al; iret */
/* The handler re-enables (STI) and runs its own PUSHF; POP AX; CLI ... POPF
 * region before the EOI: its arm and its owned trap prune older images. */
static const uint8_t tfleak_arming_isr[] = {0xFB, 0x9C, 0x58, 0xFA, 0x90, 0x50, 0x9D, 0x90,
                                            0xB0, 0x20, 0xE6, 0x20, 0xCF};
/* Variants of TS_SetTaskRate (main at 300h, called from 2F0h, which HLTs):
 * push bx/cx/si; pushf; pop ax; cli; mov si,ax; nop; at 309h call inner
 * (or nop); mov ax,si; push ax; popf; pop si; pop cx; pop bx; mov ax,ax; ret.
 * 0 duke-forced-inner: IRQ 0 pending 2 ms forces IF at 309h, the handler
 *   EOIs, the inner PUSHF; POP AX; CLI arms (the evidence path);
 * 1 duke-sti-inner: no IRQ, the inner function starts with STI;
 * 2 duke-forced-arming-isr: no inner call, the IRQ 0 handler arms;
 * 3 duke-sti-int21: as 1, and the outer POPF is followed by INT 21h AH=30h
 *   (a reflection to real mode) whose #GP carries the loaded TF. */
static void tfleak_duke_hook(struct dosvm *v, struct tfleak *t)
{
    if (t->phase == 0 && tfleak_at(v, t, 0x309, 0)) {
        CHECK(v->dpmi.if_armed == 1 && !v->monitor.vif && (cur.tf.esi & V86_TF));
        if (t->variant == 0 || t->variant == 2) {
            tfleak_irq0(v, DPMI_IF_WAIT_MS);
            CHECK(v->dpmi.depth == 1 && cur.tf.eip == TFLEAK_IRQ0);
        }
        t->phase = 1;
    }
}
static bool tfleak_case_duke(bool bits32, bool tracker_tf, unsigned variant)
{
    static const char *names[] = {"duke-forced-inner", "duke-sti-inner", "duke-forced-arming-isr", "duke-sti-int21"};
    char name[80]; snprintf(name, sizeof(name), "%s bits32=%u tracker=%s", names[variant], bits32, tracker_tf ? "tf" : "bp");
    struct tfleak t = {.name = name, .bits32 = bits32, .tracker_tf = tracker_tf, .variant = variant, .hook = tfleak_duke_hook};
    uint8_t c[0x70] = {0};
    unsigned at = 0;
    tfleak_call(c, &at, bits32, 0x10);
    t.stop = 0x2F0 + at;
    c[at] = 0xF4;
    at = 0x10;
    tfleak_put(c, &at, (const uint8_t[]){0x53, 0x51, 0x56, 0x9C, 0x58, 0xFA, 0x89, 0xC6, 0x90}, 9);
    CHECK(at == 0x19);
    if (variant == 2) tfleak_put(c, &at, (const uint8_t[]){0x90}, 1);
    else tfleak_call(c, &at, bits32, 0x50);
    if (variant == 3) tfleak_put(c, &at, (const uint8_t[]){0x89, 0xF0, 0x50, 0xB4, 0x30, 0x9D, 0xCD, 0x21,
                                                           0x5E, 0x59, 0x5B, 0x8B, 0xC0, 0xC3}, 14);
    else tfleak_put(c, &at, (const uint8_t[]){0x89, 0xF0, 0x50, 0x9D, 0x5E, 0x59, 0x5B, 0x8B, 0xC0, 0xC3}, 10);
    at = 0x50;
    if (variant == 1 || variant == 3) tfleak_put(c, &at, (const uint8_t[]){0xFB}, 1);
    tfleak_put(c, &at, (const uint8_t[]){0x9C, 0x58, 0xFA, 0x90, 0x50, 0x9D, 0xC3}, 7);
    const uint8_t *isr = variant == 2 ? tfleak_arming_isr : tfleak_eoi;
    unsigned isr_len = variant == 2 ? sizeof(tfleak_arming_isr) : sizeof(tfleak_eoi);
    struct dosvm *v = tfleak_vm(&t, c, sizeof(c), isr, isr_len);
    bool ok = tfleak_run(v, &t) && t.phase == 1 && !t.exceptions && tfleak_tf_owned(v);
    if (variant == 0 || variant == 2) ok = ok && v->monitor.stats.delivered[0] == 1;
    tfleak_report(v, &t, ok);
    destroy(v, true); empty();
    return ok;
}
/* A saved stack image loaded by POPF while virtual IF is already set
 * (Watcom's TEST/CLI/JZ/STI restore before its POPFD) and IRQ 0 lands
 * right after the POPF, before its single step: the interrupted frame goes
 * into a kernel record with the loaded TF, and the arming handler forgets
 * the image (on another stack: its bytes are unplanted) before its IRET. */
static void tfleak_loaded_hook(struct dosvm *v, struct tfleak *t)
{
    if (t->phase == 0 && tfleak_at(v, t, 0x2F6, 0)) {
        CHECK((cur.tf.eflags & V86_TF) && v->monitor.vif && v->dpmi.if_armed == 1);
        tfleak_irq0(v, 0);
        CHECK(v->dpmi.depth == 1 && cur.tf.eip == TFLEAK_IRQ0 && !(cur.tf.eflags & V86_TF));
        t->phase = 1;
    }
}
static bool tfleak_case_loaded(bool bits32, bool tracker_tf)
{
    char name[80]; snprintf(name, sizeof(name), "loaded-image-at-irq bits32=%u tracker=%s", bits32, tracker_tf ? "tf" : "bp");
    struct tfleak t = {.name = name, .bits32 = bits32, .tracker_tf = tracker_tf, .stop = 0x2F8, .hook = tfleak_loaded_hook};
    const uint8_t c[] = {0x9C, 0xFA, 0x90, 0xFB, 0x90, 0x9D, 0x90, 0x90, 0xF4};   /* pushf; cli; nop; sti; nop; popf */
    struct dosvm *v = tfleak_vm(&t, c, sizeof(c), tfleak_arming_isr, sizeof(tfleak_arming_isr));
    bool ok = tfleak_run(v, &t) && t.phase == 1 && !t.exceptions && v->monitor.vif && tfleak_tf_owned(v) &&
              v->monitor.stats.delivered[0] == 1;
    tfleak_report(v, &t, ok);
    destroy(v, true); empty();
    return ok;
}
/* RestoreInterrupts(flags); flags = DisableInterrupts(); back to back:
 * PUSHF is the instruction after the POPF that loaded the image, so it
 * saves the host's TF, and that copy becomes the next region's image. Its
 * POP r; CLI follows the boundary of the POPF's trap, so no proof arms it
 * (the forward decode from that boundary sees POP r; CLI only). */
static bool tfleak_case_pushf(bool bits32, bool tracker_tf)
{
    char name[80]; snprintf(name, sizeof(name), "pushf-after-popf bits32=%u tracker=%s", bits32, tracker_tf ? "tf" : "bp");
    struct tfleak t = {.name = name, .bits32 = bits32, .tracker_tf = tracker_tf, .stop = 0x2FE};
    const uint8_t c[] = {0x9C, 0x58, 0xFA, 0x90, 0x50, 0x9D, 0x9C, 0x58, 0xFA, 0x90, 0x50, 0x9D, 0x90, 0x90, 0xF4};
    struct dosvm *v = tfleak_vm(&t, c, sizeof(c), tfleak_eoi, sizeof(tfleak_eoi));
    unsigned restored = v->dpmi.stats.if_restored;
    bool ok = tfleak_run(v, &t) && !t.exceptions && v->dpmi.stats.if_restored >= restored + 1 &&
              !(cur.tf.eax & V86_TF) && tfleak_tf_owned(v);
    tfleak_report(v, &t, ok);
    destroy(v, true); empty();
    return ok;
}
/* f3-15 recovery step: an unarmed region (NOP before the CLI) with IRQ 0
 * pending plants TF on the next instruction. Then (variant 0) IRQ 0 lands
 * again before that instruction and the 2 ms bound forces delivery, or
 * (variant 1) the stepped instruction faults (DIV by zero; the client's #DE
 * handler skips it): the client's exception frame must not carry TF. */
static void tfleak_recovery_hook(struct dosvm *v, struct tfleak *t)
{
    if (t->phase == 0 && tfleak_at(v, t, 0x2F6, 0)) {
        CHECK(!v->monitor.vif && !v->dpmi.if_armed);
        tfleak_irq0(v, 0);
        CHECK(v->dpmi.if_step && (cur.tf.eflags & V86_TF) && cur.tf.eip == 0x2F6);
        if (t->variant == 0) {
            g_ticks += DPMI_IF_WAIT_MS; step(v, 0x20, 0); CHECK(!left);
            CHECK(v->dpmi.depth == 1 && cur.tf.eip == TFLEAK_IRQ0 && !v->dpmi.if_step);
        }
        t->phase = 1;
    }
}
static bool tfleak_case_recovery(bool bits32, bool tracker_tf, bool fault)
{
    char name[80]; snprintf(name, sizeof(name), "recovery-%s bits32=%u tracker=%s", fault ? "fault" : "irq", bits32, tracker_tf ? "tf" : "bp");
    struct tfleak t = {.name = name, .bits32 = bits32, .tracker_tf = tracker_tf, .variant = fault, .hook = tfleak_recovery_hook};
    /* pushf; pop ax; nop; cli; xor cx,cx; div cx; push ax; popf; nop; nop; nop; hlt */
    uint8_t c[] = {0x9C, 0x58, 0x90, 0xFA, 0x31, 0xC9, 0xF7, 0xF1, 0x50, 0x9D, 0x90, 0x90, 0x90, 0xF4};
    if (!fault) c[4] = c[5] = c[6] = c[7] = 0x90;
    t.stop = 0x2F0 + sizeof(c) - 1;
    struct dosvm *v = tfleak_vm(&t, c, sizeof(c), tfleak_eoi, sizeof(tfleak_eoi));
    bool ok = tfleak_run(v, &t) && t.phase == 1 && !t.frame_tf && t.exceptions == (fault ? 1u : 0u) &&
              tfleak_tf_owned(v);
    tfleak_report(v, &t, ok);
    destroy(v, true); empty();
    return ok;
}
/* STI-shadow step: IRQ 0 pending while virtually disabled, STI, and a
 * physical IRQ at the shadowed instruction: the monitor steps it. */
static void tfleak_shadow_hook(struct dosvm *v, struct tfleak *t)
{
    if (t->phase == 0 && tfleak_at(v, t, 0x2F1, 0)) {
        CHECK(!v->monitor.vif);
        CHECK(dosvm_irq_raise(dosvm_key(v), 0));
        t->phase = 1;
    }
    if (t->phase == 1 && tfleak_at(v, t, 0x2F2, 0)) {
        CHECK(v->monitor.vif && v->dpmi.shadow);
        step(v, 0x20, 0); CHECK(!left);
        CHECK(v->dpmi.shadow_step && (cur.tf.eflags & V86_TF) && cur.tf.eip == 0x2F2);
        t->phase = 2;
    }
}
static bool tfleak_case_shadow(bool bits32, bool tracker_tf)
{
    char name[80]; snprintf(name, sizeof(name), "sti-shadow-step bits32=%u tracker=%s", bits32, tracker_tf ? "tf" : "bp");
    struct tfleak t = {.name = name, .bits32 = bits32, .tracker_tf = tracker_tf, .stop = 0x2F5, .hook = tfleak_shadow_hook};
    const uint8_t c[] = {0xFA, 0xFB, 0x90, 0x90, 0x90, 0xF4};
    struct dosvm *v = tfleak_vm(&t, c, sizeof(c), tfleak_eoi, sizeof(tfleak_eoi));
    bool ok = tfleak_run(v, &t) && t.phase == 2 && !t.exceptions && v->monitor.stats.delivered[0] == 1 &&
              tfleak_tf_owned(v);
    tfleak_report(v, &t, ok);
    destroy(v, true); empty();
    return ok;
}
/* The client's own TF: (variant 0) PUSHF; OR [SP],100h; POPF with no host
 * image; (variant 1) its #BP handler sets TF in the exception frame (a DPMI
 * debugger's step) right after a register image was abandoned without
 * POPF (its region ended by STI) and a second region armed and restored.
 * Both must reach the client's #DB handler. */
static bool tfleak_case_client(bool bits32, bool tracker_tf, bool frame)
{
    char name[80]; snprintf(name, sizeof(name), "client-tf-%s bits32=%u tracker=%s", frame ? "frame" : "popf", bits32, tracker_tf ? "tf" : "bp");
    struct tfleak t = {.name = name, .bits32 = bits32, .tracker_tf = tracker_tf, .variant = frame, .stop = 0x2F0 + 0x40};
    uint8_t c[0x48] = {0};
    unsigned at = 0;
    if (frame) tfleak_put(c, &at, (const uint8_t[]){0x9C, 0x58, 0xFA, 0xFB, 0x9C, 0x58, 0xFA, 0x90, 0x50, 0x9D, 0x90, 0x90,
                                                    0xCC, 0x90}, 14);
    else if (bits32) tfleak_put(c, &at, (const uint8_t[]){0x9C, 0x81, 0x0C, 0x24, 0x00, 0x01, 0x00, 0x00, 0x9D, 0x90}, 10);
    else tfleak_put(c, &at, (const uint8_t[]){0x9C, 0x89, 0xE3, 0x81, 0x0F, 0x00, 0x01, 0x9D, 0x90}, 9); /* mov bx,sp; or word [bx],100h */
    c[0x40] = 0xF4;
    struct dosvm *v = tfleak_vm(&t, c, sizeof(c), tfleak_eoi, sizeof(tfleak_eoi));
    if (!bits32 && !frame) cur.tf.ds = cur.tf.user_ss;
    bool ok = !tfleak_run(v, &t) && t.client_db == 1 && dpmi_exception_logs && strstr(dpmi_exception_log, " n=01 ") &&
              t.exceptions == (frame ? 2u : 1u);
    tfleak_report(v, &t, ok);
    destroy(v, true); empty();
    return ok;
}
static void test_tfleak(void)
{
    const struct gcpu_ops ops = {if_cpu_read, if_cpu_write, bios_cpu_descriptor, if_cpu_unexpected, 0};
    gcpu_init(&ops);
    unsigned runs = 0, failed = 0;
    for (unsigned bits = 0; bits < 2; bits++) for (unsigned tracker = 0; tracker < 2; tracker++) {
        for (unsigned variant = 0; variant < 4; variant++) { runs++; failed += !tfleak_case_duke(bits, tracker, variant); }
        runs++; failed += !tfleak_case_loaded(bits, tracker);
        runs++; failed += !tfleak_case_pushf(bits, tracker);
        runs++; failed += !tfleak_case_recovery(bits, tracker, false);
        runs++; failed += !tfleak_case_recovery(bits, tracker, true);
        runs++; failed += !tfleak_case_shadow(bits, tracker);
        runs++; failed += !tfleak_case_client(bits, tracker, false);
        runs++; failed += !tfleak_case_client(bits, tracker, true);
    }
    gcpu_done(); if_cpu_vm = 0;
    printf("fx-tfleak: %u of %u cases leak or fail\n", failed, runs);
    CHECK(!failed && runs == 44);
    puts("fx-tfleak host single steps (saved register/stack images, f3-15 recovery, return tracker tf/bp, STI shadow) at IRQ reflection, forced IF, nested arms, PUSHF, faults and INT 21h: every host #DB absorbed, client TF reaches the client PASS");
}
#else
static void test_tfleak(void) { puts("fx-tfleak CPU probe: SKIP (no libx86emu headers)"); }
#endif
