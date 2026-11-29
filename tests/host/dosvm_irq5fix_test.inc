/* fx-irq5fix: Duke Nukem 3D's Sound Blaster test on IRQ 5 in protected mode
 * (upd12y acc-dos-duke3d: [dpmi] exit ax=4c01 after irq_wait irq=5 irr=0020
 * imr=ff78). The guest's own PIC accesses are trapped protected-mode
 * instructions (IN AL,21h / AND / OUT 21h,AL), as Apogee's BLASTER_Init,
 * BLASTER_EnableInterrupt and BLASTER_Shutdown execute them under DOS/4GW;
 * the mixer 82h status read, the 2xEh acknowledge, the DSP reset/version and
 * command bytes and the EOI are guest instructions too. The vectors are set
 * as DOS/4GW's INT 21h/25h does inside its auto-passup range: a protected-
 * mode handler (0205h) and a real-mode passup through a callback (0303h,
 * 0201h); DOS/4GW's own exception handlers for 0Dh/0Fh (0203h) must never
 * see a hardware interrupt. DPMI host, virtual 8259A, SB16 DSP/mixer and
 * 8237A are production code. Protocol models written from Apogee's BLASTER.C
 * and MULTIVOC.C (GPL release with ROTT), the DPMI 0.9 specification and
 * the Intel 8259A data sheet; no Apogee, Duke Nukem 3D or DOS/4GW bytes.
 * Root cause and sources: docs/validation/fx-irq5fix.md.
 * SPDX-License-Identifier: GPL-2.0-only */
static const char *irq5fix_only;
static bool irq5fix_case(const char *name)
{
    if (irq5fix_only && *irq5fix_only && strcmp(irq5fix_only, "all") && strcmp(irq5fix_only, name)) return false;
    printf("fx-irq5fix case %s\n", name); fflush(stdout);
    return true;
}
#define IRQ5FIX_SB_HANDLER 0x700u    /* BLASTER_ServiceInterrupt */
#define IRQ5FIX_TIMER 0x780u         /* the game's INT 8 hook */
#define IRQ5FIX_EXC_0D 0x7C0u        /* DOS/4GW's #GP handler (0203h BL=0Dh) */
#define IRQ5FIX_EXC_0F 0x7E0u        /* exception 0Fh handler (0203h BL=0Fh) */
#define IRQ5FIX_PASSUP 0x900u        /* CODE_SEG:0900h real-mode passup stub */
#define IRQ5FIX_CALLBACK 0x740u      /* callback target of the passup */

/* Guest port I/O at CS:EIP, trapped and emulated by the host. A delivered
 * interrupt may follow the instruction boundary; callers check where they are. */
static uint8_t irq5fix_in(struct dosvm *v, uint16_t port)
{
    uint8_t imm[2] = {0xE4, (uint8_t)port}, dx = 0xEC;
    if (port > 0xFF) cur.tf.edx = (cur.tf.edx & 0xFFFF0000u) | port;
    exec(v, port > 0xFF ? &dx : imm, port > 0xFF ? 1 : 2, 13, 0);
    return (uint8_t)cur.tf.eax;
}
static void irq5fix_out(struct dosvm *v, uint16_t port, uint8_t value)
{
    uint8_t imm[2] = {0xE6, (uint8_t)port}, dx = 0xEE;
    cur.tf.eax = (cur.tf.eax & 0xFFFFFF00u) | value;
    if (port > 0xFF) cur.tf.edx = (cur.tf.edx & 0xFFFF0000u) | port;
    exec(v, port > 0xFF ? &dx : imm, port > 0xFF ? 1 : 2, 13, 0);
}
/* BLASTER.C BLASTER_WriteDSP / BLASTER_ReadDSP / BLASTER_ResetDSP, guest side. */
static void irq5fix_dsp_write(struct dosvm *v, uint8_t b)
{
    unsigned polls = 0;
    while ((irq5fix_in(v, SB + 0xC) & 0x80) && polls++ < 100) {}
    CHECK(polls < 100);
    irq5fix_out(v, SB + 0xC, b);
}
static uint8_t irq5fix_dsp_read(struct dosvm *v)
{
    unsigned polls = 0;
    while (!(irq5fix_in(v, SB + 0xE) & 0x80) && polls++ < 100) {}
    CHECK(polls < 100);
    return irq5fix_in(v, SB + 0xA);
}
static void irq5fix_dsp_reset(struct dosvm *v)
{
    irq5fix_out(v, SB + 6, 1); irq5fix_out(v, SB + 6, 0);
    CHECK(irq5fix_dsp_read(v) == 0xAA);
}
static uint16_t irq5fix_imr(const struct dosvm *v)
{ return v->monitor.pic[0].imr | (uint16_t)v->monitor.pic[1].imr << 8; }

/* The fake DOS entry (DOS_SEG:0000h) is a bare IRET; a real INT 21h
 * dispatcher re-enables interrupts (STI) before serving the call. The STI is
 * a real trapped instruction at DOS_SEG:0010h, with its successor retired;
 * DOS then sits at its entry again. */
static void irq5fix_dos_sti(struct dosvm *v)
{
    CHECK(!in_pm() && cur.tf.cs == DOS_SEG && !cur.tf.eip);
    cur.tf.eip = 0x10;
    op1(v, 0xFB); cur.tf.eip++;
    CHECK(!in_pm() && cur.tf.cs == DOS_SEG && v86_vif(&v->monitor));
    cur.tf.eip = 0;
}
struct irq5fix_run {
    uint16_t code;
    unsigned cfg_irq;            /* the title's BlasterInterrupt */
    unsigned mixpage;            /* MV_MixPage: SB services */
    unsigned from_rm;            /* services whose interrupted frame was real mode */
    unsigned timer, exceptions, passups;
    uint16_t imr_in_play;        /* the IMR the guest wrote */
    bool imr_moved;              /* the IMR changed without a guest write */
    uint16_t irr_end, isr_end;   /* 16-bit PIC view after the test loop */
    uint16_t dma_pos;            /* BLASTER_GetCurrentPos: 8237 address - buffer */
    uint32_t merged;             /* DSP blocks that ended while the request waited */
};
/* One step's worth of guest interrupt work. Returns true when a handler ran. */
static bool irq5fix_dispatch(struct dosvm *v, struct irq5fix_run *r)
{
    if (!in_pm()) {
        if (r16(cur.tf.cs) == CODE_SEG && cur.tf.eip == IRQ5FIX_PASSUP) r->passups++;
        return false;
    }
    if (r16(cur.tf.cs) != r->code) return false;
    if (cur.tf.eip == IRQ5FIX_EXC_0D || cur.tf.eip == IRQ5FIX_EXC_0F) { r->exceptions++; return false; }
    if (cur.tf.eip == IRQ5FIX_TIMER) {
        CHECK(v->monitor.pic[0].isr & 1);
        irq5fix_out(v, 0x20, 0x20);
        pm_iret(v); at_stub(v, DPMI_PM_IRQRET);
        r->timer++;
        return true;
    }
    if (cur.tf.eip != IRQ5FIX_SB_HANDLER) return false;
    /* BLASTER_ServiceInterrupt: the card's line is in service, 82h names the
     * 8-bit DMA cause, 2xEh acknowledges, non-specific EOI, IRET. */
    CHECK(v->dpmi.depth >= 1 && dukeirq_hwint(v) >= 1);
    CHECK(v->monitor.pic[0].isr & (1u << r->cfg_irq));
    irq5fix_out(v, SB + 4, 0x82);
    uint8_t status = irq5fix_in(v, SB + 5);
    CHECK(status & 1);
    (void)irq5fix_in(v, SB + 0xE);
    CHECK(!(v->audio.sb.causes & 1));
    r->mixpage++;
    irq5fix_out(v, 0x20, 0x20);
    CHECK(!(v->monitor.pic[0].isr & (1u << r->cfg_irq)));
    pm_iret(v); at_stub(v, DPMI_PM_IRQRET);
    if (!in_pm()) r->from_rm++;
    return true;
}
/* A DOS/4GW client playing Apogee's init, sound test and shutdown. The card
 * is on `card_irq` (factory 5; the title's own setup moved it through mixer
 * 80h otherwise); the title's configuration says `cfg_irq`. With `rm_wait`
 * the test loop polls the DOS clock (Watcom clock(): INT 21h AH=2Ch,
 * reflected to real mode), as the owner's record shows (pc ... ax=2c00), so
 * block interrupts also arrive while the client is inside real-mode DOS. */
static struct irq5fix_run irq5fix_apogee(bool bits32, unsigned card_irq, unsigned cfg_irq, bool rm_wait,
                                         unsigned want)
{
    struct irq5fix_run r = {0};
    struct dosvm *v = dpmi_vm(true);
    v86_start(); enter(v, bits32);
    r.code = (uint16_t)cur.tf.cs; r.cfg_irq = cfg_irq;
    uint16_t data = (uint16_t)cur.tf.ds;
    v->started = true; v->ticks = g_ticks; v->monitor.vif = true;
    /* The VM's BIOS state: timer, keyboard and cascade open, every other line
     * masked until its owner opens it (dosvm.c game_create; a PC BIOS leaves
     * IR5 without an owner). The card's factory line is 5. */
    CHECK(irq5fix_imr(v) == 0xFFF8 && v->audio.sb.irq == 5);
    uint32_t d5 = v->monitor.stats.delivered[5], d7 = v->monitor.stats.delivered[7];
    uint32_t pm_irqs = v->dpmi.stats.irqs_pm;
    lock_region_call(v, 0x0600, CODE_SEG * 16 + 0x700, 0x300); CHECK(!cf());
    /* DOS/4GW's exception handlers and the game's timer hook. */
    cur.tf.ebx = 0x0D; cur.tf.ecx = r.code; cur.tf.edx = IRQ5FIX_EXC_0D; int31(v, 0x0203); CHECK(!cf());
    cur.tf.ebx = 0x0F; cur.tf.ecx = r.code; cur.tf.edx = IRQ5FIX_EXC_0F; int31(v, 0x0203); CHECK(!cf());
    cur.tf.ebx = 0x08; cur.tf.ecx = r.code; cur.tf.edx = IRQ5FIX_TIMER; int31(v, 0x0205); CHECK(!cf());
    CHECK(irq5fix_imr(v) == 0xFFF8);
    /* A title or its setup that programs the jumperless card (SBCONFIG,
     * DUKESB.COM): mixer 80h, one IRQ-select bit (Creative guide 2-6). */
    if (card_irq != 5) {
        irq5fix_out(v, SB + 4, 0x80); irq5fix_out(v, SB + 5, card_irq == 7 ? 0x04 : card_irq == 10 ? 0x08 : 0x01);
        CHECK(v->audio.sb.irq == card_irq);
    }
    /* BLASTER_Init: save both masks, reset the DSP, read the version. */
    uint8_t saved_master = irq5fix_in(v, 0x21), saved_slave = irq5fix_in(v, 0xA1);
    CHECK(saved_master == 0xF8 && saved_slave == 0xFF && in_pm());
    irq5fix_dsp_reset(v);
    irq5fix_dsp_write(v, 0xE1);
    CHECK(irq5fix_dsp_read(v) == 4 && irq5fix_dsp_read(v) == 5);
    /* _dos_setvect(BLASTER_Interrupts[irq]) under DOS/4GW. */
    uint8_t vector = (uint8_t)(0x08 + cfg_irq);
    cur.tf.ebx = vector; int31(v, 0x0204); CHECK(!cf());
    uint16_t old_cs = r16(cur.tf.ecx); uint32_t old_ip = cur.tf.edx;
    cur.tf.ds = r.code; cur.tf.esi = IRQ5FIX_CALLBACK; cur.tf.es = data; cur.tf.edi = 0x200;
    int31(v, 0x0303); CHECK(!cf());
    uint16_t callback = r16(cur.tf.edx);
    const uint8_t passup[] = {0x9A, (uint8_t)callback, (uint8_t)(callback >> 8), 0, 0xF0, 0xCF};
    CHECK(!dosvm_write(v, (CODE_SEG << 4) + IRQ5FIX_PASSUP, passup, sizeof(passup)));
    cur.tf.ds = data;
    cur.tf.ebx = vector; int31(v, 0x0200); CHECK(!cf());
    uint16_t old_rm_seg = r16(cur.tf.ecx), old_rm_off = r16(cur.tf.edx);
    cur.tf.ebx = vector; cur.tf.ecx = CODE_SEG; cur.tf.edx = IRQ5FIX_PASSUP; int31(v, 0x0201); CHECK(!cf());
    cur.tf.ebx = vector; cur.tf.ecx = r.code; cur.tf.edx = IRQ5FIX_SB_HANDLER; int31(v, 0x0205); CHECK(!cf());
    CHECK(irq5fix_imr(v) == 0xFFF8);       /* hooking a vector never touches the mask */
    /* BLASTER_BeginBufferedPlayback: DMA, BLASTER_EnableInterrupt (only the
     * configured IRQ: mask = inp(0x21) & ~(1 << Irq); outp(0x21, mask)),
     * speaker, rate and the auto-init command. */
    op1(v, 0xFA);
    dma8(v, 1, 0x20000, 4095, true);
    uint8_t mask = irq5fix_in(v, 0x21);
    CHECK(mask == 0xF8);
    mask &= (uint8_t)~(1u << cfg_irq);
    irq5fix_out(v, 0x21, mask);
    r.imr_in_play = 0xFF00 | mask;
    CHECK(irq5fix_imr(v) == r.imr_in_play && in_pm() && cur.tf.eip != IRQ5FIX_SB_HANDLER);
    irq5fix_dsp_write(v, 0xD1);
    irq5fix_dsp_write(v, 0x41); irq5fix_dsp_write(v, 0x2A); irq5fix_dsp_write(v, 0xF8);   /* 11000 Hz */
    irq5fix_dsp_write(v, 0xC6); irq5fix_dsp_write(v, 0x00); irq5fix_dsp_write(v, 0xFF); irq5fix_dsp_write(v, 0x01);
    /* MV_TestPlayback: interrupts enabled, two seconds for MV_MixPage to move. */
    op1(v, 0xFB); cur.tf.eip++;
    uint32_t foreground = cur.tf.eip;
    for (unsigned t = 0; t < 2000 && r.mixpage < want; t++) {
        if (rm_wait && !(t % 4)) {
            cur.tf.eax = 0x2C00; pm_int(v, 0x21);              /* clock(): DOS get time */
            CHECK(!in_pm() && cur.tf.cs == DOS_SEG && !cur.tf.eip && !v86_vif(&v->monitor));
            irq5fix_dos_sti(v);
            for (unsigned k = 0; k < 3; k++, t++) {
                ms(1); step(v, 0x20, 0);
                while (irq5fix_dispatch(v, &r)) {}
                CHECK(!in_pm() && cur.tf.cs == DOS_SEG && !cur.tf.eip);
                if (irq5fix_imr(v) != r.imr_in_play) r.imr_moved = true;
            }
            dos_roundtrip(v);
            CHECK(in_pm() && r16(cur.tf.cs) == r.code && !v->dpmi.depth);
            foreground = cur.tf.eip;
            continue;
        }
        ms(1); step(v, 0x20, 0);
        while (irq5fix_dispatch(v, &r)) {}
        if (irq5fix_imr(v) != r.imr_in_play) r.imr_moved = true;
        CHECK(r.exceptions == 0 && r.passups == 0);
        CHECK(in_pm() && r16(cur.tf.cs) == r.code && cur.tf.eip == foreground && !v->dpmi.depth);
    }
    CHECK(!r.imr_moved && irq5fix_imr(v) == r.imr_in_play);
    r.irr_end = v->monitor.pic[0].irr | (uint16_t)v->monitor.pic[1].irr << 8;
    r.isr_end = v->monitor.pic[0].isr | (uint16_t)v->monitor.pic[1].isr << 8;
    r.merged = v->audio.sb.irq_merged;
    /* BLASTER_GetCurrentPos: the 8237 channel's current address (flip-flop
     * clear, low, high) minus the buffer's start (0000h in page 2). */
    op1(v, 0xFA);
    irq5fix_out(v, 0x0C, 0);
    uint8_t lo = irq5fix_in(v, 0x02), hi = irq5fix_in(v, 0x02);
    r.dma_pos = (uint16_t)(lo | hi << 8);
    unsigned services = r.mixpage;
    CHECK(v->monitor.stats.delivered[card_irq] - (card_irq == 5 ? d5 : d7) == (card_irq == cfg_irq ? services : 0));
    if (card_irq != cfg_irq) {
        /* The card's request waits on its own masked line, as on an SB16 at 5
         * driven by a game configured for 7: the owner's record exactly. */
        CHECK(!services && (v->audio.sb.causes & 1) && !v->monitor.pic[0].isr);
        CHECK(v->monitor.pic[0].irr & (1u << card_irq));
        CHECK(!(v->monitor.pic[0].irr & (1u << cfg_irq)));
        CHECK(v->monitor.stats.delivered[cfg_irq] == (cfg_irq == 5 ? d5 : d7));
    } else {
        CHECK(v->dpmi.stats.irqs_pm >= pm_irqs + services);
    }
    CHECK(r.exceptions == 0 && r.passups == 0);
    /* BLASTER_Shutdown: BLASTER_StopPlayback -> BLASTER_DisableInterrupt puts
     * back only the BLASTER IRQ's own saved bit (mask = inp(0x21) & ~(1 << Irq);
     * mask |= BLASTER_IntController1Mask & (1 << Irq)), halts and resets the
     * DSP, then restores the vector (_dos_setvect(Interrupt, BLASTER_OldInt)). */
    op1(v, 0xFA);
    irq5fix_dsp_write(v, 0xD0);
    mask = (uint8_t)(irq5fix_in(v, 0x21) & ~(1u << cfg_irq));
    mask |= saved_master & (1u << cfg_irq);
    irq5fix_out(v, 0x21, mask);
    CHECK(irq5fix_imr(v) == (0xFF00 | saved_master) && irq5fix_in(v, 0xA1) == saved_slave);
    irq5fix_dsp_reset(v);
    CHECK(!v->audio.sb.causes && !(v->monitor.pic[0].irr & 0xA0));
    cur.tf.ebx = vector; cur.tf.ecx = old_cs; cur.tf.edx = old_ip; int31(v, 0x0205); CHECK(!cf());
    cur.tf.ebx = vector; cur.tf.ecx = old_rm_seg; cur.tf.edx = old_rm_off; int31(v, 0x0201); CHECK(!cf());
    CHECK(irq5fix_imr(v) == 0xFFF8);
    destroy(v, true); empty();
    return r;
}
/* IR5 changes only when the guest writes the mask (OCW1) or initialises the
 * PIC (ICW1 clears the IMR, 8259A data sheet). Every VMM event a DOS/4GW
 * game produces around its sound code leaves an open IR5 open and a closed
 * one closed: DSP reset and commands, mixer reset and 80h/81h, virtual
 * CLI/STI in protected mode, DPMI calls, INT 21h reflection, the timer and
 * SB interrupts. LPT2 (polled since fx-sbirq5: no IR5 request, Config B 00h)
 * is dosvm_lpt.c, outside this binary: tests/host/dos_print_test.c. */
static void irq5fix_mask_only_by_guest(bool bits32)
{
    struct dosvm *v = dpmi_vm(true);
    v86_start(); enter(v, bits32);
    uint16_t code = (uint16_t)cur.tf.cs;
    v->started = true; v->ticks = g_ticks; v->monitor.vif = true;
    lock_region_call(v, 0x0600, CODE_SEG * 16 + 0x700, 0x300); CHECK(!cf());
    cur.tf.ebx = 0x0D; cur.tf.ecx = code; cur.tf.edx = IRQ5FIX_SB_HANDLER; int31(v, 0x0205); CHECK(!cf());
    cur.tf.ebx = 0x08; cur.tf.ecx = code; cur.tf.edx = IRQ5FIX_TIMER; int31(v, 0x0205); CHECK(!cf());
    struct irq5fix_run r = {.code = code, .cfg_irq = 5};
    for (unsigned open = 0; open < 2; open++) {
        op1(v, 0xFA);
        uint8_t m = irq5fix_in(v, 0x21);
        m = open ? (uint8_t)(m & ~0x20u) : (uint8_t)(m | 0x20u);
        irq5fix_out(v, 0x21, m);
        const uint16_t want = 0xFF00 | m;
        CHECK(irq5fix_imr(v) == want);
        /* DSP reset, version, 8-bit single-cycle block, mixer reset and the
         * factory 80h/81h values written back. */
        irq5fix_dsp_reset(v); CHECK(irq5fix_imr(v) == want);
        irq5fix_dsp_write(v, 0xE1); (void)irq5fix_dsp_read(v); (void)irq5fix_dsp_read(v);
        irq5fix_out(v, SB + 4, 0x00); irq5fix_out(v, SB + 5, 0x00); CHECK(irq5fix_imr(v) == want);
        irq5fix_out(v, SB + 4, 0x80); irq5fix_out(v, SB + 5, 0x02); CHECK(irq5fix_imr(v) == want && v->audio.sb.irq == 5);
        irq5fix_out(v, SB + 4, 0x81); irq5fix_out(v, SB + 5, 0x22); CHECK(irq5fix_imr(v) == want);
        /* Virtual CLI/STI and DPMI calls (0400h, 0900h-0902h virtual IF). */
        op1(v, 0xFB); cur.tf.eip++; op1(v, 0xFA); CHECK(irq5fix_imr(v) == want);
        int31(v, 0x0400); CHECK(!cf() && irq5fix_imr(v) == want);
        int31(v, 0x0901); int31(v, 0x0900); int31(v, 0x0902); CHECK(irq5fix_imr(v) == want);
        /* INT 21h reflected to real-mode DOS and back. */
        cur.tf.eax = 0x2C00; pm_int(v, 0x21); irq5fix_dos_sti(v); dos_roundtrip(v);
        CHECK(in_pm() && irq5fix_imr(v) == want);
        /* A DSP block end on IR5 and the PIT on IR0, with interrupts enabled. */
        dma8(v, 1, 0x20000, 511, false);
        irq5fix_dsp_write(v, 0x14); irq5fix_dsp_write(v, 0xFF); irq5fix_dsp_write(v, 0x01);
        op1(v, 0xFB); cur.tf.eip++;
        unsigned before = r.mixpage;
        for (unsigned t = 0; t < 120; t++) {
            ms(1); step(v, 0x20, 0);
            while (irq5fix_dispatch(v, &r)) {}
            CHECK(irq5fix_imr(v) == want);
        }
        if (open) CHECK(r.mixpage == before + 1);
        else {
            /* Closed: the request waits in IRR5, nothing is delivered; the
             * guest's own unmask delivers it at once. */
            CHECK(r.mixpage == before && (v->monitor.pic[0].irr & 0x20) && (v->audio.sb.causes & 1));
            op1(v, 0xFA);
            irq5fix_out(v, 0x21, (uint8_t)(m & ~0x20u));
            CHECK(irq5fix_imr(v) == (0xFF00 | (uint8_t)(m & ~0x20u)));
            op1(v, 0xFB); cur.tf.eip++;
            step(v, 0x20, 0);
            while (irq5fix_dispatch(v, &r)) {}
            CHECK(r.mixpage == before + 1);
            irq5fix_out(v, 0x21, m);
            CHECK(irq5fix_imr(v) == want);
        }
    }
    CHECK(r.exceptions == 0 && r.passups == 0);
    /* ICW1: the guest re-initialises the master; its IMR is cleared (8259A
     * data sheet, Initialization Command Words) and only the guest's next
     * OCW1 masks IR5 again. */
    op1(v, 0xFA);
    irq5fix_out(v, 0x20, 0x11); irq5fix_out(v, 0x21, 0x08); irq5fix_out(v, 0x21, 0x04); irq5fix_out(v, 0x21, 0x01);
    CHECK(v->monitor.pic[0].imr == 0x00);
    irq5fix_out(v, 0x21, 0xF8 | 0x20);
    CHECK(v->monitor.pic[0].imr == 0xF8);
    irq5fix_dsp_reset(v);
    destroy(v, true); empty();
}
/* The card's own line follows mixer 80h (Creative guide 2-6) and nothing
 * else: the guest's mask is untouched both ways. */
static void irq5fix_sources(void)
{
    struct dosvm *v = audio_vm_create();
    CHECK(v->audio.sb.irq == 5 && v->monitor.pic[0].imr == 0xDF);
    mixer_w(v, 0x80, 0x04); CHECK(v->audio.sb.irq == 7 && v->monitor.pic[0].imr == 0xDF && mixer_r(v, 0x80) == 0x04);
    mixer_w(v, 0x80, 0x02); CHECK(v->audio.sb.irq == 5 && v->monitor.pic[0].imr == 0xDF && mixer_r(v, 0x80) == 0x02);
    mixer_w(v, 0x00, 0x00); CHECK(v->audio.sb.irq == 5 && v->monitor.pic[0].imr == 0xDF);
    dsp_reset(v); CHECK(v->monitor.pic[0].imr == 0xDF);
    destroy(v, true); empty();
}
static void test_irq5fix(const char *only)
{
    irq5fix_only = only;
    /* 1. Duke's sound test with BlasterInterrupt 5 on the factory card, 16- and
     * 32-bit DOS/4GW clients; the guest's own PM IN/OUT 21h open IR5 only. */
    if (irq5fix_case("pm5")) {
        for (unsigned bits = 0; bits < 2; bits++) {
            struct irq5fix_run r = irq5fix_apogee(bits, 5, 5, false, 8);
            CHECK(r.mixpage == 8 && r.imr_in_play == 0xFFD8 && !(r.isr_end & 0x20));
            printf("fx-irq5fix pm5 %u-bit: IN/OUT 21h in PM opened IR5 (imr %04x), %u SB services on vector 0Dh "
                   "through 0205h, %u timer, no #GP handler, no passup PASS\n", bits ? 32 : 16, r.imr_in_play,
                   r.mixpage, r.timer);
        }
    }
    /* 2. The same while the test loop sits in real-mode DOS (clock(), INT 21h
     * AH=2Ch reflected): the PM handler still takes IR5 (DPMI 0.9 2.4.1). */
    if (irq5fix_case("rm5")) {
        for (unsigned bits = 0; bits < 2; bits++) {
            struct irq5fix_run r = irq5fix_apogee(bits, 5, 5, true, 8);
            CHECK(r.mixpage == 8 && r.from_rm > 0);
            printf("fx-irq5fix rm5 %u-bit: %u SB services, %u of them interrupting real-mode DOS, all in the PM "
                   "handler PASS\n", bits ? 32 : 16, r.mixpage, r.from_rm);
        }
    }
    /* 3. A title and card both on 7 (the card moved by the title's setup) still
     * work: vector 0Fh, exception 0Fh untouched. */
    if (irq5fix_case("pm7")) {
        for (unsigned bits = 0; bits < 2; bits++) {
            struct irq5fix_run r = irq5fix_apogee(bits, 7, 7, bits, 8);
            CHECK(r.mixpage == 8 && r.imr_in_play == 0xFF78);
            printf("fx-irq5fix pm7 %u-bit: card and title on IRQ 7, %u services on vector 0Fh PASS\n",
                   bits ? 32 : 16, r.mixpage);
        }
    }
    /* 4. The owner's upd12y record reproduced as the 8259A/SB16 outcome: the
     * installed DUKE3D.CFG says BlasterInterrupt = 7 (written by SETUP on the
     * IRQ 7 image), the card is on its factory 5. The game opens IR7 (IMR
     * F8h -> 78h), the DSP's request waits masked in IRR5, the DMA keeps
     * moving (pos > 0: MV_IrqFailure) and no handler runs in two seconds. */
    if (irq5fix_case("trial")) {
        for (unsigned bits = 0; bits < 2; bits++) {
            struct irq5fix_run r = irq5fix_apogee(bits, 5, 7, true, 1);
            CHECK(r.mixpage == 0 && r.imr_in_play == 0xFF78);
            CHECK((r.irr_end & ~1u) == 0x0020 && r.isr_end == 0 && r.merged > 0);
            printf("fx-irq5fix trial %u-bit: CFG IRQ 7 on the IRQ 5 card: imr=%04x irr=%04x isr=%04x as the "
                   "upd12y record (imr=ff78 irr=0020 isr=0000), DMA pos %u, %u merged blocks, no service: "
                   "MV_IrqFailure is the hardware outcome PASS\n",
                   bits ? 32 : 16, r.imr_in_play, r.irr_end & ~1u, r.isr_end, r.dma_pos, r.merged);
        }
    }
    /* 5. IR5 is masked only when the guest masks it. */
    if (irq5fix_case("mask")) {
        irq5fix_mask_only_by_guest(false); irq5fix_mask_only_by_guest(true);
        puts("fx-irq5fix mask: DSP, mixer, virtual CLI/STI, DPMI calls, INT 21h reflection, timer and SB "
             "interrupts never move IMR bit 5; guest OCW1 and ICW1 do PASS");
    }
    if (irq5fix_case("sources")) {
        irq5fix_sources();
        puts("fx-irq5fix sources: mixer 80h and the mixer/DSP resets move only the card's line, never the mask PASS");
    }
}
