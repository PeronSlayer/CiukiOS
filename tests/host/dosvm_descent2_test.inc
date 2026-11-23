/* fx-descent2 round 2 (docs/validation/fx-descent2.md, sections 5-8):
 * 1. MPU-401 status and data reads take the lean route, V86 and PM, with
 *    the ordinary route's results and side effects (fx-wc2-pmflags's
 *    DSP-read rule), including HMI SOS's 262,143-read exit loop;
 * 2. HMI SOS's SB16 driver (sw168s.com) shutdown after the MPU-401 exit,
 *    replayed instruction by instruction: no unbounded wait;
 * 3. the devices are reset at the outer EXEC return when a program in the
 *    chain ended abnormally (DOS termination type 1 or 2).
 * Round 3 (sections 9-12):
 * 4. a DPMI client that ends inside its own IRQ handler (exit_in_irq) is an
 *    abnormal end for that reset;
 * 5. HMI SOS's MPU-401 status-poll loops retired in one exit
 *    (dosvm_mpu_poll.inc), against the same code one exit per read.
 * Included by dosvm_test.c after dosvm_duke3daudio_test.inc: it uses the
 * HMI MPU replay (dosvm_audio_test.inc), the trapped-step helpers
 * (dosvm_dpmi_test.inc), duke_exec_return/duke_audio_start and fx-oplpoll's
 * libcvx CPU and code builders (dosvm_oplpoll_test.inc).
 * SPDX-License-Identifier: GPL-2.0-only */

/* One trapped IN AL,DX at CS:ip. Returns 1 when it retired on the lean
 * route. AH and the upper EAX bits are the guest's and must survive. */
static unsigned d2_in(struct dosvm *v, uint32_t ip, uint16_t port, uint8_t *al)
{
    unsigned lean = v->perf.lean_exits;
    cur.tf.eip = ip; cur.tf.edx = port; cur.tf.eax = 0x5A5A5A00u;
    step(v, 13, 0);
    CHECK(!left && cur.tf.eip == ip + 1 && (cur.tf.eax & 0xFFFFFF00u) == 0x5A5A5A00u);
    *al = (uint8_t)cur.tf.eax;
    return v->perf.lean_exits - lean;
}
/* The MPU read sequence a driver performs around a command-mode reset and
 * Enter UART: ACK pending (331h=3Fh), its read (330h=FEh), DSR set again,
 * empty data (FFh). `route` 0: lean expected, 1: ordinary (an IPX binding
 * refuses lean_before, as in the exit bench). */
struct d2_seq { uint8_t al[8]; uint32_t rd[2]; unsigned lean; bool uart, ack; };
static void d2_mpu_sequence(struct dosvm *v, uint32_t ip, unsigned route, struct d2_seq *o)
{
    static const uint16_t ports[8] = {0x331, 0x330, 0x331, 0x330, 0x331, 0x330, 0x331, 0x330};
    memset(o, 0, sizeof(*o));
    v->network_attached = route == 1;
    uint32_t rd0 = v->audio.mpu_diag.rd[0], rd1 = v->audio.mpu_diag.rd[1];
    a_out(v, 0x331, 0xFF);                        /* command-mode reset: ACK queued */
    for (unsigned i = 0; i < 4; i++) o->lean += d2_in(v, ip, ports[i], &o->al[i]);
    a_out(v, 0x331, 0x3F);                        /* Enter UART: ACK queued */
    for (unsigned i = 4; i < 8; i++) o->lean += d2_in(v, ip, ports[i], &o->al[i]);
    o->rd[0] = v->audio.mpu_diag.rd[0] - rd0; o->rd[1] = v->audio.mpu_diag.rd[1] - rd1;
    o->uart = v->audio.mpu_uart; o->ack = v->audio.mpu_ack;
    a_out(v, 0x331, 0xFF);                        /* leave UART mode (no ACK) */
    v->network_attached = false;
}
static void test_descent2_mpu_lean(void)
{
    static const uint8_t expect[8] = {0x3F, 0xFE, 0xBF, 0xFF, 0x3F, 0xFE, 0xBF, 0xFF};
    const uint8_t in_dx = 0xEC;
    for (unsigned pm = 0; pm < 2; pm++) {
        struct dosvm *v = dpmi_vm(true); v86_start(); perfdos_settled(v);
        if (pm) {
            /* A running client, as the exit bench settles it: entry's CLI
             * seed demand and return tracking are over. */
            enter(v, true); CHECK(in_pm());
            perfdos_settled(v); v->dpmi.if_armed = false; v->dpmi.return_steps = 0;
        }
        uint32_t ip = cur.tf.eip + 0x40;
        cur.tf.eip = ip; CHECK(!dosvm_write(v, cs_linear(v), &in_dx, 1));
        struct d2_seq lean, ordinary;
        d2_mpu_sequence(v, ip, 1, &ordinary);
        d2_mpu_sequence(v, ip, 0, &lean);
        /* The same answers, counts and device state on both routes. */
        CHECK(!memcmp(lean.al, expect, 8) && !memcmp(ordinary.al, expect, 8));
        CHECK(lean.rd[0] == 4 && lean.rd[1] == 4 && ordinary.rd[0] == 4 && ordinary.rd[1] == 4);
        CHECK(lean.uart && !lean.ack && ordinary.uart && !ordinary.ack);
        if (lean.lean != 8) printf("fx-descent2: MPU reads lean=%u of 8 (pm=%u)\n", lean.lean, pm);
        CHECK(lean.lean == 8 && ordinary.lean == 0);
        /* A word read (330h+331h) and writes keep the ordinary route. */
        const uint8_t in_ax = 0xED, out_dx = 0xEE;
        unsigned before = v->perf.lean_exits;
        cur.tf.eip = ip + 8; CHECK(!dosvm_write(v, cs_linear(v), &in_ax, 1));
        cur.tf.edx = 0x330; step(v, 13, 0); CHECK(!left && v->perf.lean_exits == before);
        cur.tf.eip = ip + 16; CHECK(!dosvm_write(v, cs_linear(v), &out_dx, 1));
        cur.tf.edx = 0x331; cur.tf.eax = 0x3F; step(v, 13, 0);
        CHECK(!left && v->perf.lean_exits == before && v->audio.mpu_uart);
        uint8_t al = 0;
        CHECK(d2_in(v, ip, 0x330, &al) == 1 && al == 0xFE);      /* init's read of the UART ACK */
        /* HMI SOS mpu401.com exit (uninit 01D2h) through the production trap
         * path: loop 1 at 01FEh, 3FFFFh status reads with nothing at MIDI
         * IN, the reset at 0209h (ordinary), loop 2 at 0211h ends at once,
         * the data read at 021Ch. */
        unsigned reads = 0, lean_reads = 0;
        for (uint32_t ecx = 0x3FFFF; ecx; ecx--) {
            lean_reads += d2_in(v, ip, 0x331, &al); reads++;
            if (!(al & 0x80)) break;
        }
        CHECK(reads == 0x3FFFF && lean_reads == reads && al == 0xBF);
        cur.tf.eip = ip + 16; cur.tf.edx = 0x331; cur.tf.eax = 0xFF; step(v, 13, 0);
        CHECK(!left && !v->audio.mpu_uart && !v->audio.mpu_ack);
        lean_reads += d2_in(v, ip, 0x331, &al); CHECK(al & 0x80);
        lean_reads += d2_in(v, ip, 0x330, &al); CHECK(al == 0xFF && lean_reads == 0x3FFFF + 2);
        destroy(v, true); empty();
    }
    puts("fx-descent2: MPU-401 330h/331h byte reads lean in V86 and PM, same answers/counts/ACK as the ordinary route; "
         "HMI exit loop 262143/262143 lean PASS");
}

/* HMI SOS digital driver "sw168s.com" ("HMI DMA Driver For SB16 8 Stereo",
 * device E016h: DESCENT.CFG DigiDeviceID=0xe016, DigiPort=0x220, DigiIrq=7,
 * DigiDma=1), HMIDRV.386 entry 2: header at file offset 31F5h, image at
 * 3225h, 6E2h bytes, SHA-256 ea346e54…c9660f. Entry 0000h jumps to 01E9h,
 * which dispatches call [AX*4+0102h]: 0 init 0229h, 1 uninit 0354h, 2 rate
 * 039Bh, 3 format 03CBh, 4 start 0405h, 5 stop 0372h, 6 pause 04EDh,
 * 7 continue 04FDh. Offsets below are the driver's. */
struct hmi_sb { struct dosvm *v; uint16_t base; uint8_t irq_bit; unsigned ch; unsigned waits, wait_reads, longest; bool stuck; };
/* 0514h: "L: in al,dx; and al,80h; jnz L" on base+0Ch, with no bound in the
 * driver. The replay stops after 1,000,000 reads and records it. */
static void hmi_sb_wait(struct hmi_sb *s)
{
    unsigned n = 0;
    do {
        if (++n > 1000000) { s->stuck = true; break; }
    } while (a_in(s->v, s->base + 0xC) & 0x80);
    s->waits++; s->wait_reads += n; if (n > s->longest) s->longest = n;
}
static void hmi_sb_irq_mask(struct hmi_sb *s, bool mask)   /* 0650h mask, 062Eh unmask */
{
    uint8_t imr = a_in(s->v, 0x21);
    a_out(s->v, 0x21, mask ? (uint8_t)(imr | s->irq_bit) : (uint8_t)(imr & ~s->irq_bit));
}
/* The DSP reset of init (02E7h-032Fh); sbstdrvw.com 0542h and sbdrvw.com
 * 0575h are the same code. Both polls end after FFFFh reads at most. */
static bool hmi_sb_dsp_reset(struct hmi_sb *s, unsigned *e_reads, unsigned *a_reads)
{
    struct dosvm *v = s->v;
    a_out(v, s->base + 6, 1);                                  /* 02E7h-02F4h */
    /* 02F5h-0304h: FFFFh x 10h LOOP iterations, no port access. */
    a_out(v, s->base + 6, 0);                                  /* 0306h-0308h */
    unsigned n;
    for (n = 1; n < 0xFFFF && !(a_in(v, s->base + 0xE) & 0x80); n++) {}   /* 030Dh-031Bh */
    *e_reads = n;
    bool aa = false;
    for (n = 1; n <= 0xFFFF; n++) if (a_in(v, s->base + 0xA) == 0xAA) { aa = true; break; }   /* 0321h-032Fh */
    *a_reads = n;
    return aa;
}
static bool hmi_sb_init(struct hmi_sb *s, unsigned *e_reads, unsigned *a_reads)   /* 0229h */
{
    struct dosvm *v = s->v;
    bool aa = hmi_sb_dsp_reset(s, e_reads, a_reads);
    hmi_sb_irq_mask(s, true);                                  /* 0530h: 0650h */
    a_out(v, 0x20, 0x20);                                      /* 056Ah-0570h: EOI after the vector hook */
    a_out(v, s->base + 4, 0x83); a_out(v, s->base + 5, 0x0B);  /* 033Ch-034Eh */
    return aa;
}
static void hmi_sb_rate(struct hmi_sb *s, uint16_t rate)   /* 039Bh: DSP 41h */
{
    hmi_sb_wait(s); a_out(s->v, s->base + 0xC, 0x41);
    hmi_sb_wait(s); a_out(s->v, s->base + 0xC, (uint8_t)(rate >> 8));
    hmi_sb_wait(s); a_out(s->v, s->base + 0xC, (uint8_t)rate);
}
static void hmi_sb_start(struct hmi_sb *s, uint32_t address, uint16_t bytes)   /* 0405h */
{
    struct dosvm *v = s->v; uint16_t count = (uint16_t)(bytes - 1);
    static const uint8_t page[4] = {0x87, 0x83, 0x81, 0x82};
    a_out(v, 0x0B, (uint8_t)(0x50 | s->ch | 8));               /* 044Ch-0462h: single, auto-init, read */
    a_out(v, page[s->ch], (uint8_t)(address >> 16));           /* 0463h-046Fh */
    a_out(v, 0x0C, 0);
    a_out(v, (uint16_t)(s->ch * 2), (uint8_t)address); a_out(v, (uint16_t)(s->ch * 2), (uint8_t)(address >> 8));
    a_out(v, 0x0C, 0);
    a_out(v, (uint16_t)(s->ch * 2 + 1), (uint8_t)count); a_out(v, (uint16_t)(s->ch * 2 + 1), (uint8_t)(count >> 8));
    hmi_sb_irq_mask(s, false);                                 /* 04A0h: 062Eh */
    a_out(v, 0x0A, (uint8_t)s->ch);                            /* 04A5h-04AEh: unmask DMA */
    (void)a_in(v, s->base + 0xE);                              /* 04AFh-04BAh: acknowledge */
    hmi_sb_wait(s); a_out(v, s->base + 0xC, 0xC4);             /* 8-bit, auto-init */
    hmi_sb_wait(s); a_out(v, s->base + 0xC, 0x20);             /* stereo, unsigned */
    hmi_sb_wait(s); a_out(v, s->base + 0xC, (uint8_t)count);
    hmi_sb_wait(s); a_out(v, s->base + 0xC, (uint8_t)(count >> 8));
}
static void hmi_sb_isr(struct hmi_sb *s)                   /* 0674h (PM) / 06C0h (RM) */
{
    CHECK(dosvm_pic_ack(&s->v->monitor) == 0x0F);              /* IRQ 7 at vector 0Fh */
    dosvm_audio_irq_enter(s->v, 7);
    (void)a_in(s->v, s->base + 0xE);
    a_out(s->v, 0x20, 0x67);                                   /* specific EOI, [016Dh]=60h|7 */
}
static void hmi_sb_stop(struct hmi_sb *s)                  /* 0372h */
{
    hmi_sb_irq_mask(s, true);
    a_out(s->v, s->base + 0xC, 0xDA);                          /* exit 8-bit auto-init, no ready poll */
    a_out(s->v, 0x0A, (uint8_t)(s->ch | 4));                   /* mask the DMA channel */
}
static void hmi_sb_uninit(struct hmi_sb *s)                /* 0354h, then 05D9h */
{
    a_out(s->v, s->base + 0xC, 0xDA);
    hmi_sb_irq_mask(s, true);
    /* 05E0h-062Dh: DPMI 0201h, INT 21h/25h, DPMI 0101h: no port access. */
}
static void test_descent2_hmi_sb_exit(void)
{
    for (unsigned irq_pending = 0; irq_pending < 2; irq_pending++) {
        struct dosvm *v = dpmi_vm(true); v86_start(); perfdos_settled(v);
        v->started = true; v->ticks = g_ticks;
        device_pic_reset(v, 1); a_out(v, 0x21, 0xFD); a_out(v, 0xA1, 0xFF); /* the game's IRQ 1 */
        v->monitor.pic[0].irr = 0;
        struct hmi_sb s = {v, SB, 0x80, 1, 0, 0, 0, false};
        unsigned e_reads, a_reads;
        CHECK(hmi_sb_init(&s, &e_reads, &a_reads) && e_reads == 1 && a_reads == 1);
        CHECK(v->monitor.pic[0].imr & 0x80);
        uint8_t pcm[4096]; memset(pcm, 0x80, sizeof(pcm)); CHECK(!dosvm_write(v, 0x40000, pcm, sizeof(pcm)));
        hmi_sb_rate(&s, 22050);
        hmi_sb_start(&s, 0x40000, 1024);
        CHECK(v->audio.sb.x.active && v->audio.sb.x.auto_init && !(v->monitor.pic[0].imr & 0x80));
        /* The game's MIDI driver is in UART mode (fx-descent2 round 1). */
        struct hmi_mpu h = {{v, 0, 0}, 0, 0, 0, 0, 0};
        hmi_init(&h); CHECK(!h.err && v->audio.mpu_uart);
        for (unsigned i = 0; !v->audio.sb.causes && i < 60; i++) ms(1);
        CHECK(v->audio.sb.causes == 1 && v86_irq_pending(&v->monitor) == 7);
        hmi_sb_isr(&s); CHECK(!v->audio.sb.causes && !v->monitor.pic[0].isr);
        /* Descent's exit: the MIDI driver first (its loops leave only IRQ 1
         * open: IRQ 7 can become pending, masked, as in fx-gamecal's
         * imr=fffd), then the digital driver's stop and uninit. */
        if (irq_pending) for (unsigned i = 0; !v->audio.sb.causes && i < 60; i++) ms(1);
        hmi_uninit(&h);
        CHECK(h.loop1 == 0x3FFFF && h.loop2 == 1 && !v->audio.mpu_uart && !(v->monitor.pic[0].imr & 0x80));
        if (irq_pending) { CHECK(v86_irq_pending(&v->monitor) == 7); hmi_sb_isr(&s); }
        unsigned waits = s.waits, reads = s.wait_reads, st = v->audio.mpu_diag.rd[1];
        hmi_sb_stop(&s);
        hmi_sb_uninit(&s);
        /* Neither function polls: no SB or MPU read, only the IMR (0650h). */
        CHECK(s.waits == waits && s.wait_reads == reads && v->audio.mpu_diag.rd[1] == st);
        CHECK(v->audio.sb.x.exit_pending && v->audio.dma.ch[1].masked && (v->monitor.pic[0].imr & 0x80));
        /* Every 0514h wait so far ended at its first read. */
        CHECK(!s.stuck && s.longest == 1 && s.waits == 3 + 4);
        /* The DSP keeps waiting for its masked channel: no IRQ reaches the
         * guest, and the DSP stays ready for a write (22Ch bit 7 clear), so
         * a later 0514h in this state ends at once too. */
        ms(80);
        CHECK(v86_irq_pending(&v->monitor) < 0);
        hmi_sb_wait(&s); CHECK(!s.stuck && s.longest == 1);
        /* The next start of either Descent: reset answers AAh at once, and
         * both drivers initialize again. */
        CHECK(hmi_sb_init(&s, &e_reads, &a_reads) && e_reads == 1 && a_reads == 1 && !v->audio.sb.x.active);
        struct hmi_mpu again = {{v, 0, 0}, 0, 0, 0, 0, 0};
        hmi_init(&again); CHECK(!again.err && v->audio.mpu_uart);
        hmi_uninit(&again);
        /* The other two Sound Blaster drivers of the same HMIDRV.386 (SETUP
         * choices): sbstdrvw.com (SB Pro, E001h; stop 035Bh, uninit 0333h)
         * and sbdrvw.com (SB, E000h; stop 0336h, uninit 0321h). Stop masks
         * the IRQ and the DMA channel; uninit (SB Pro: mixer 0Eh=0 first)
         * masks the IRQ, restores the vectors and resets the DSP. */
        for (unsigned pro = 0; pro < 2; pro++) {
            dma8(v, 1, 0x40000, 1023, true); dsp(v, 0x40); dsp(v, 0xD3);
            dsp(v, 0x48); dsp(v, 0xFF); dsp(v, 0x03); dsp(v, 0x1C);  /* 8-bit auto-init (DSP 2.00+) */
            CHECK(v->audio.sb.x.active);
            hmi_sb_irq_mask(&s, true); a_out(v, 0x0A, 5);           /* stop */
            if (pro) { a_out(v, SB + 4, 0x0E); a_out(v, SB + 5, 0); }  /* 0333h-0345h */
            hmi_sb_irq_mask(&s, true);                               /* 063Dh/0671h: 06B4h/06E8h */
            CHECK(hmi_sb_dsp_reset(&s, &e_reads, &a_reads) && e_reads == 1 && a_reads == 1);
            CHECK(!v->audio.sb.x.active);
        }
        destroy(v, true); empty();
    }
    puts("fx-descent2: HMI SOS sw168s.com (SB16, E016h) stop/uninit after the MPU-401 exit: no SB/MPU read, every "
         "0514h ready poll 1 read, masked DMA leaves no IRQ, next DSP reset AAh at once; sbstdrvw/sbdrvw uninit "
         "DSP reset 1+1 reads PASS");
}

/* fx-descent2: the unified kernel's SDA at 3300:0000 (K2043 _internal_data:
 * current PSP at +10h, the INT 21h/4Dh word at +14h, fx-bc-dospipe). */
static struct dos_unified *d2_bind(struct dosvm *v, uint16_t parent)
{
    struct dos_unified *session = calloc(1, sizeof(*session)); CHECK(session);
    v->unified = session; session->bound = true;
    session->layout.field[DFV2_PSP] = (struct dos_file_far){0x10, 0x3300};
    session->layout.sda = (struct dos_file_far){0, 0x3300}; session->layout.sda_bytes = 0x78C;
    CHECK(!dosvm_write(v, 0x33010, &parent, 2));
    return session;
}
static void d2_term(struct dosvm *v, uint16_t word) { CHECK(!dosvm_write(v, 0x33000 + DFV2_SDA_RETURN_CODE, &word, 2)); }
static bool d2_running(const struct dosvm *v) { return v->audio.mpu_uart && v->audio.sb.x.active; }
static void test_descent2_abnormal_end(void)
{
    struct dosvm *v = dpmi_vm(true); v86_start(); perfdos_settled(v);
    v->started = true; v->ticks = g_ticks;
    struct dos_unified *session = d2_bind(v, PSP_SEG);
    uint32_t boot_flags = g_boot.flags; g_boot.flags = 0;
    v->audio.diag.attachment = true; v->audio.diag.midi_activity = true;
    /* A normal end (errorlevel 1, a setup's answer) keeps the batch chain's
     * devices until the shell's input boundary (fx-duke3daudio). */
    duke_audio_start(v); ms(1); CHECK(d2_running(v));
    d2_term(v, 0x0001); duke_exec_return(v, false, 1);
    CHECK(v->audio.reset_pending && d2_running(v) && !v->audio.abnormal_term && !v->audio.abnormal_record);
    /* So the next line's HMI start inherits UART mode (Roland 4.1: no ACK
     * for the reset that leaves it) and runs without music: the class. */
    struct hmi_mpu inherited = {{v, 0, 0}, 0, 0, 0, 0, 0};
    hmi_init(&inherited); CHECK(inherited.err == 8);
    dosvm_audio_reset(v);
    /* Ctrl-C (type 1) at the outer EXEC return: reset at once. */
    duke_audio_start(v); ms(1); CHECK(d2_running(v));
    d2_term(v, 0x0100); duke_exec_return(v, false, 1);
    if (v->audio.mpu_uart) printf("fx-descent2: Ctrl-C end left the MPU-401 in UART mode\n");
    CHECK(!v->audio.mpu_uart && !v->audio.mpu_ack && !v->audio.sb.x.active && !v->audio.reset_pending);
    for (unsigned i = 0; i < 8; i++) CHECK(v->audio.dma.ch[i].masked);
    CHECK(v->audio.abnormal_record == (0x80 | 1 | 4 | 8) && !v->audio.abnormal_term);
    unsigned logs = dosvm_logs; bool printed = false;
    for (unsigned i = 0; i < 16 && !printed; i++) {
        g_ticks += 100; dosvm_audio_log(v);
        printed = dosvm_logs > logs && strstr(last_dosvm_log, "[dosvm] audio reset cause=abnormal term=1 irq=- mpu_uart=1 sb_active=1 vm=");
    }
    CHECK(printed && !v->audio.abnormal_record);
    struct hmi_mpu next = {{v, 0, 0}, 0, 0, 0, 0, 0};
    hmi_init(&next); CHECK(!next.err && v->audio.mpu_uart);       /* the next line has music */
    hmi_uninit(&next);
    /* A critical-error Abort (type 2) inside a launcher: the devices stay
     * while the launcher runs, the outer return resets them. */
    duke_audio_start(v); ms(1);
    d2_term(v, 0x0253); duke_exec_return(v, false, 2);
    CHECK(v->exec_pending == 1 && v->audio.abnormal_term == 2 && d2_running(v) && !v->audio.reset_pending);
    d2_term(v, 0x0000); duke_exec_return(v, false, 1);
    CHECK(!d2_running(v) && !v->audio.reset_pending && v->audio.abnormal_record == (0x80 | 2 | 4 | 8));
    v->audio.abnormal_record = 0;
    /* Not abnormal: TSR (type 3), a failed EXEC with a stale word, an
     * unbound kernel (no SDA word). The deferred rule applies. */
    duke_audio_start(v); ms(1);
    d2_term(v, 0x0300); duke_exec_return(v, false, 1); CHECK(d2_running(v) && v->audio.reset_pending);
    v->audio.reset_pending = false;
    d2_term(v, 0x0100); duke_exec_return(v, true, 1);
    CHECK(d2_running(v) && !v->audio.reset_pending && !v->audio.abnormal_term);
    session->bound = false; duke_exec_return(v, false, 1);
    CHECK(d2_running(v) && v->audio.reset_pending && !v->audio.abnormal_term);
    session->bound = true; v->audio.reset_pending = false;
    /* A DPMI client still present or an overflowed EXEC stack: no reset
     * at the return (the shell boundary's guards); the mark is consumed. */
    v->dpmi.clients = 1; duke_exec_return(v, false, 1);
    CHECK(d2_running(v) && v->audio.reset_pending && !v->audio.abnormal_term && !v->audio.abnormal_record);
    v->dpmi.clients = 0; v->audio.reset_pending = false;
    v->exec_overflow = true; duke_exec_return(v, false, 1);
    CHECK(d2_running(v) && !v->audio.reset_pending && !v->audio.abnormal_term);
    v->exec_overflow = false;
    /* The shell boundary still retires a deferred chain. */
    d2_term(v, 0x0000); duke_exec_return(v, false, 1);
    CHECK(v->audio.reset_pending && d2_running(v));
    idle_wait(v, DOSVM_IDLE_28);
    CHECK(!v->audio.reset_pending && !d2_running(v) && !v->audio.abnormal_record);
    g_boot.flags = boot_flags;
    v->unified = NULL; free(session); destroy(v, true); empty();
    puts("fx-descent2: Ctrl-C/critical-error end resets MPU-401 UART, DSP and DMA at the outer EXEC return (record "
         "cause=abnormal), launcher/TSR/failed/unbound/DPMI/overflow keep the deferred rule, next HMI start has music PASS");
}

/* ---- fx-descent2 round 3 ---- */

/* Decision 1: a DPMI client that ends inside its own hardware interrupt
 * handler (DOS/4GW's register dump after a fault in the game's IRQ 7 path,
 * fx-dosvm-beta1 section 4) leaves through INT 21h/4Ch, termination type 0;
 * dpmi_terminate's exit_in_irq marks the chain and the outer EXEC return
 * resets the devices (record irq=7). Inside a launcher the mark waits for
 * the outer return. */
static void test_descent2_exit_in_irq(void)
{
    for (unsigned launcher = 0; launcher < 2; launcher++) {
        struct dosvm *v = dpmi_vm(true); v86_start(); perfdos_settled(v);
        v->started = true; v->ticks = g_ticks;
        uint32_t boot_flags = g_boot.flags; g_boot.flags = 0;
        v->audio.diag.attachment = true; v->audio.diag.midi_activity = true;
        duke_audio_start(v); ms(1); CHECK(d2_running(v));
        enter(v, true); CHECK(in_pm());
        struct dpmi *d = &v->dpmi;
        d->vec[15] = (struct dpmi_vec){.sel = (uint16_t)cur.tf.cs, .off = 0x720};   /* the client's IRQ 7 handler */
        device_out(v, 0x21, 0x7F); v->monitor.vif = true;
        CHECK(dosvm_irq_raise(v->info.key, 7)); step(v, 0x20, 0);
        CHECK(in_pm() && cur.tf.eip == 0x720 && d->depth == 1 && (d->rec[0].flags & DPMI_RF_HWINT) &&
              d->rec[0].isr_irq == 7);
        unsigned exit_logs = dpmi_exit_logs;
        cur.tf.eax = 0x4C01; pm_int(v, 0x21);                  /* the end, from inside the handler */
        CHECK(!in_pm() && !d->clients && dpmi_exit_logs == exit_logs + 1 && strstr(dpmi_exit_log, " irq=7 "));
        CHECK(v->audio.abnormal_irq == 8 && d2_running(v));
        struct dos_unified *session = d2_bind(v, PSP_SEG);
        d2_term(v, 0x0001);                                    /* type 0, errorlevel 1 */
        if (launcher) {
            duke_exec_return(v, false, 2);
            CHECK(v->exec_pending == 1 && v->audio.abnormal_irq == 8 && d2_running(v));
        }
        duke_exec_return(v, false, 1);
        if (v->audio.mpu_uart) printf("fx-descent2: an end inside IRQ 7 left the MPU-401 in UART mode\n");
        CHECK(!d2_running(v) && !v->audio.mpu_uart && !v->audio.reset_pending && !v->audio.abnormal_irq);
        CHECK(v->audio.abnormal_record == (0x80 | 4 | 8 | 8 << 8));
        unsigned logs = dosvm_logs; bool printed = false;
        for (unsigned i = 0; i < 16 && !printed; i++) {
            g_ticks += 100; dosvm_audio_log(v);
            printed = dosvm_logs > logs &&
                strstr(last_dosvm_log, "[dosvm] audio reset cause=abnormal term=0 irq=7 mpu_uart=1 sb_active=1 vm=");
        }
        CHECK(printed && !v->audio.abnormal_record);
        struct hmi_mpu next = {{v, 0, 0}, 0, 0, 0, 0, 0};
        hmi_init(&next); CHECK(!next.err && v->audio.mpu_uart);   /* the batch's next line has music */
        g_boot.flags = boot_flags;
        v->unified = NULL; free(session); destroy(v, true); empty();
    }
    puts("fx-descent2: a client ending inside its IRQ 7 handler (exit_in_irq, type 0) resets MPU-401 UART and DSP "
         "at the outer EXEC return (record term=0 irq=7), after its launcher's return when nested PASS");
}

/* Decision 2: the HMI MPU-401 poll loops in one exit. The CPU between
 * exits is libcvx (oplpoll_native) plus the near Jcc it lacks, decoded
 * here independently of the kernel's decoder (Intel SDM Vol. 2A, Jcc:
 * rel16 with a 16-bit operand size, EIP truncated to 16 bits). */
static bool d2_cc(uint32_t f, unsigned cc)
{
    bool cf = f & 0x001u, pf = f & 0x004u, zf = f & 0x040u, sf = f & 0x080u, of = f & 0x800u, r;
    switch (cc >> 1) {
    case 0: r = of; break;
    case 1: r = cf; break;
    case 2: r = zf; break;
    case 3: r = cf || zf; break;
    case 4: r = sf; break;
    case 5: r = pf; break;
    case 6: r = sf != of; break;
    default: r = zf || sf != of; break;
    }
    return (cc & 1u) ? !r : r;
}
static bool d2_native(struct dosvm *v)
{
    uint32_t base = (cur.tf.cs & 0xFFFFu) << 4;
    bool big = false;
    if (in_pm()) { struct dpmi_seg cs; CHECK(dpmi_seg(v, (uint16_t)cur.tf.cs, &cs)); base = cs.base; big = cs.big; }
    uint8_t b[6];
    CHECK(!dosvm_read(v, base + cur.tf.eip, b, 2));
    if (b[0] != 0x0F || b[1] < 0x80 || b[1] > 0x8F) return oplpoll_native(v);
    unsigned n = big ? 4 : 2;
    CHECK(!dosvm_read(v, base + cur.tf.eip + 2, b + 2, n));
    uint32_t disp = big ? (uint32_t)b[2] | (uint32_t)b[3] << 8 | (uint32_t)b[4] << 16 | (uint32_t)b[5] << 24 :
        (uint32_t)(int32_t)(int16_t)(b[2] | b[3] << 8);
    uint32_t next = cur.tf.eip + 2 + n, eip = d2_cc(cur.tf.eflags, b[1] & 15u) ? next + disp : next;
    cur.tf.eip = big ? eip : eip & 0xFFFFu;
    return false;
}
static void d2_jcc_near(struct oplpoll_code *c, uint8_t cc, unsigned target, bool big)
{
    unsigned n = big ? 4 : 2;
    uint32_t disp = (uint32_t)((int32_t)target - (int32_t)(c->n + 2 + n));
    oc(c, 2, 0x0F, 0x80 | cc);
    for (unsigned i = 0; i < n; i++) oc(c, 1, (uint8_t)(disp >> (8 * i)));
}
struct d2_state {
    uint32_t r[8], eip, flags, rd[2], wr[2];
    uint64_t pit_us, pit_clocks, edges, insn_in, insn_out;
    uint8_t irr, isr;
    bool uart, ack;
};
static void d2_capture(struct dosvm *v, struct d2_state *s)
{
    memset(s, 0, sizeof(*s));
    uint32_t r[8] = {cur.tf.eax, cur.tf.ecx, cur.tf.edx, cur.tf.ebx, cur.tf.user_esp, cur.tf.ebp, cur.tf.esi, cur.tf.edi};
    memcpy(s->r, r, sizeof(r));
    s->eip = cur.tf.eip; s->flags = cur.tf.eflags;
    dosvm_pit_sync(v);
    s->pit_us = v->pit.us; s->pit_clocks = v->pit.clocks; s->edges = v->pit.edges;
    s->insn_in = v->monitor.stats.insn[V86_IN]; s->insn_out = v->monitor.stats.insn[V86_OUT];
    s->irr = v->monitor.pic[0].irr; s->isr = v->monitor.pic[0].isr;
    memcpy(s->rd, v->audio.mpu_diag.rd, sizeof(s->rd)); memcpy(s->wr, v->audio.mpu_diag.wr, sizeof(s->wr));
    s->uart = v->audio.mpu_uart; s->ack = v->audio.mpu_ack;
}
enum { D2_REF, D2_LEAN };
/* A shape: code (placed at offset 100h), ECX on entry, arithmetic flags on
 * entry, the MPU state (0: UART mode, status BFh; 1: Enter UART's ACK
 * pending, 3Fh), the master IMR, a hook after each exit, and the exits the
 * reference (every exit ordinary) and the lean route must take. */
struct d2_case {
    const char *name;
    bool pm;
    const struct oplpoll_code *code;
    uint32_t ecx, flags;
    unsigned mpu;
    uint8_t imr;
    void (*hook)(struct dosvm *, unsigned exits);
    unsigned ref_exits, exits, runs;
};
struct d2_obs { unsigned exits, runs, reads; uint64_t pit_us; };
static void d2_route(const struct d2_case *k, unsigned mode, struct d2_state *s, struct d2_obs *o)
{
    uint64_t rate = g_tsc_per_ms, tsc = fake_tsc;
    g_tsc_per_ms = 1130000; fake_tsc = 1ull << 42;      /* calibrated and frozen: ISA time only */
    struct dosvm *v = fx27_vm(k->pm);
    dosvm_pit_init(v);
    v->monitor.vif = false; v->dpmi.if_armed = false; v->dpmi.return_steps = 0;
    a_out(v, 0x331, 0x3F);                              /* Enter UART: ACK queued */
    if (!k->mpu) CHECK(a_in(v, 0x330) == 0xFE);         /* read: UART mode, status BFh */
    v->monitor.pic[0].imr = k->imr;
    CHECK(!dosvm_write(v, fx27_linear(k->pm) + 0x100, k->code->b, k->code->n));
    uint32_t start = fx27_code(k->pm) + 0x100, end = start + k->code->n - 1;
    cur.tf.eip = start;
    cur.tf.eax = 0x5A5A5A00u; cur.tf.ecx = k->ecx; cur.tf.edx = 0; cur.tf.ebx = 0x1234;
    cur.tf.esi = cur.tf.edi = cur.tf.ebp = 0;
    cur.tf.eflags = (cur.tf.eflags & ~0x8D5u) | k->flags;
    if (!k->pm) { cur.tf.user_ss = 0x2000; cur.tf.user_esp = 0x1000; }
    dosvm_pit_sync(v);
    uint64_t us = v->pit.us;
    uint32_t runs = v->audio.mpu_diag.poll_runs, reads = v->audio.mpu_diag.poll_reads;
    unsigned budget = 3000000;
    memset(o, 0, sizeof(*o));
    while (cur.tf.eip != end) {
        CHECK(budget--);
        if (!budget) break;
        if (!d2_native(v)) continue;
        g_need_resched = mode == D2_REF;    /* the f3-14 scalar control: no lean exit */
        step(v, 13, 0);
        g_need_resched = false;
        o->exits++;
        CHECK(!left && v->info.state < DOSVM_STOPPING);
        if (k->hook) k->hook(v, o->exits);
    }
    d2_capture(v, s);
    o->runs = v->audio.mpu_diag.poll_runs - runs; o->reads = v->audio.mpu_diag.poll_reads - reads;
    o->pit_us = v->pit.us - us;
    destroy(v, true); empty();
    g_tsc_per_ms = rate; fake_tsc = tsc;
}
static void d2_poll_check(const struct d2_case *k)
{
    struct d2_state ref, lean;
    struct d2_obs ro, lo;
    d2_route(k, D2_REF, &ref, &ro);
    d2_route(k, D2_LEAN, &lean, &lo);
    bool same = !memcmp(&ref, &lean, sizeof(ref));
    bool counts = ro.exits == k->ref_exits && lo.exits == k->exits && !ro.runs && !ro.reads && lo.runs == k->runs &&
        lo.reads == ro.exits - lo.exits && ro.pit_us == lo.pit_us;
    printf("fx-descent2 MPU poll %s %s: exits ref=%u lean=%u (expected %u/%u), runs=%u reads=%u, pit_us=%llu, "
           "rd331=%u eip=%08x ecx=%08x flags=%03x al=%02x %s\n", k->pm ? "PM32" : "V86", k->name, ro.exits, lo.exits,
           k->ref_exits, k->exits, lo.runs, lo.reads, (unsigned long long)lo.pit_us, lean.rd[1], ref.eip, ref.r[1],
           ref.flags & 0x8D5u, ref.r[0] & 0xFF, same && counts ? "PASS" : "FAIL");
    if (!same) {
        for (unsigned i = 0; i < 8; i++)
            if (ref.r[i] != lean.r[i]) printf("  r%u ref=%08x lean=%08x\n", i, ref.r[i], lean.r[i]);
        printf("  eip %08x/%08x flags %08x/%08x pit_us %llu/%llu edges %llu/%llu in %llu/%llu rd331 %u/%u "
               "uart %u/%u ack %u/%u irr %02x/%02x\n", ref.eip, lean.eip, ref.flags, lean.flags,
               (unsigned long long)ref.pit_us, (unsigned long long)lean.pit_us, (unsigned long long)ref.edges,
               (unsigned long long)lean.edges, (unsigned long long)ref.insn_in, (unsigned long long)lean.insn_in,
               ref.rd[1], lean.rd[1], ref.uart, lean.uart, ref.ack, lean.ack, ref.irr, lean.irr);
    }
    CHECK(same); CHECK(counts);
}
/* A host timer exit between the loop's second and third reads: the third
 * has no witness, the fourth starts the run. */
static void d2_timer_exit(struct dosvm *v, unsigned exits) { if (exits == 2) v->perf.exits[3]++; }
static void test_descent2_mpu_poll(void)
{
    /* HMI SOS mpu401.com uninit (01D2h), PM32: mov edx,331h; mov ecx,3FFFFh;
     * L1: in al,dx; and al,80h; jz X (0F 84 rel32); loop L1; X: mov al,0FFh;
     * out dx,al; mov ecx,0FFFFFh; L2: in al,dx; and al,80h; jnz Y; loop L2;
     * Y: dec dx; in al,dx; nop. The driver's shape; no game bytes. */
    struct oplpoll_code hmi = {0};
    oc(&hmi, 5, 0xBA, 0x31, 0x03, 0, 0); oc(&hmi, 5, 0xB9, 0xFF, 0xFF, 0x03, 0);
    unsigned l = hmi.n, j;
    oc(&hmi, 1, 0xEC); oc(&hmi, 2, 0x24, 0x80); j = hmi.n; d2_jcc_near(&hmi, 4, j + 6 + 2, true); oc_jcc(&hmi, 0xE2, l);
    oc(&hmi, 2, 0xB0, 0xFF); oc(&hmi, 1, 0xEE); oc(&hmi, 5, 0xB9, 0xFF, 0xFF, 0x0F, 0);
    l = hmi.n;
    oc(&hmi, 1, 0xEC); oc(&hmi, 2, 0x24, 0x80); j = hmi.n; d2_jcc_near(&hmi, 5, j + 6 + 2, true); oc_jcc(&hmi, 0xE2, l);
    oc(&hmi, 2, 0x66, 0x4A); oc(&hmi, 1, 0xEC); oc(&hmi, 1, 0x90);
    /* Its init delay (01A4h), after Enter UART (ACK pending): mov edx,331h;
     * mov ecx,0FFFFh; L: in al,dx; loop L; dec dx; in al,dx (the ACK); nop. */
    struct oplpoll_code delay = {0};
    oc(&delay, 5, 0xBA, 0x31, 0x03, 0, 0); oc(&delay, 5, 0xB9, 0xFF, 0xFF, 0, 0); l = delay.n;
    oc(&delay, 1, 0xEC); oc_jcc(&delay, 0xE2, l); oc(&delay, 2, 0x66, 0x4A); oc(&delay, 1, 0xEC); oc(&delay, 1, 0x90);
    /* 16-bit (V86): mov dx,331h; mov cx,0800h; L: in al,dx; and al,80h;
     * jz X (0F 84 rel16); loop L; X: nop. */
    struct oplpoll_code rm = {0};
    oc(&rm, 3, 0xBA, 0x31, 0x03); oc(&rm, 3, 0xB9, 0x00, 0x08); l = rm.n;
    oc(&rm, 1, 0xEC); oc(&rm, 2, 0x24, 0x80); j = rm.n; d2_jcc_near(&rm, 4, j + 4 + 2, false); oc_jcc(&rm, 0xE2, l);
    oc(&rm, 1, 0x90);
    /* 16-bit DSR wait with TEST and LOOPNZ: mov dx,331h; mov cx,1000h;
     * L: in al,dx; test al,80h; loopnz L; nop (ECX's upper half kept). */
    struct oplpoll_code lnz = {0};
    oc(&lnz, 3, 0xBA, 0x31, 0x03); oc(&lnz, 3, 0xB9, 0x00, 0x10); l = lnz.n;
    oc(&lnz, 1, 0xEC); oc(&lnz, 2, 0xA8, 0x80); oc_jcc(&lnz, 0xE0, l); oc(&lnz, 1, 0x90);
    /* Refused, one exit per read as before: a pass that changes another
     * register (INC BX), and one whose path reads the count (CMP CX,100h;
     * JE: the loop ends at CX=100h, 769 reads). */
    struct oplpoll_code incbx = {0};
    oc(&incbx, 3, 0xBA, 0x31, 0x03); oc(&incbx, 3, 0xB9, 0x00, 0x04); l = incbx.n;
    oc(&incbx, 1, 0xEC); oc(&incbx, 1, 0x43); oc_jcc(&incbx, 0xE2, l); oc(&incbx, 1, 0x90);
    struct oplpoll_code cmpcx = {0};
    oc(&cmpcx, 3, 0xBA, 0x31, 0x03); oc(&cmpcx, 3, 0xB9, 0x00, 0x04); l = cmpcx.n;
    oc(&cmpcx, 1, 0xEC); oc(&cmpcx, 4, 0x81, 0xF9, 0x00, 0x01); unsigned je = cmpcx.n; oc(&cmpcx, 2, 0x74, 0);
    oc(&cmpcx, 2, 0xA8, 0x80); oc_jcc(&cmpcx, 0xE0, l);
    cmpcx.b[je + 1] = (uint8_t)(cmpcx.n - (je + 2)); oc(&cmpcx, 1, 0x90);
    struct oplpoll_code lnz4 = {0};
    oc(&lnz4, 3, 0xBA, 0x31, 0x03); oc(&lnz4, 3, 0xB9, 0x00, 0x04); l = lnz4.n;
    oc(&lnz4, 1, 0xEC); oc(&lnz4, 2, 0xA8, 0x80); oc_jcc(&lnz4, 0xE0, l); oc(&lnz4, 1, 0x90);
    const struct d2_case cases[] = {
        {"HMI uninit loop 1 (262,143) + reset + loop 2 + data", true, &hmi, 0, 0, 0, 0xFD, 0, 262146, 6, 1},
        {"HMI init delay IN/LOOP 65,535 + ACK read", true, &delay, 0, 0, 1, 0xFD, 0, 65536, 3, 1},
        {"IN/AND/JZ rel16/LOOP CX 2048", false, &rm, 0xABCD0000u, 0, 0, 0xFD, 0, 2048, 3, 1},
        {"IN/TEST/LOOPNZ CX 4096", false, &lnz, 0xABCD0000u, 0, 0, 0xFD, 0, 4096, 3, 1},
        {"host timer exit between reads 2 and 3", false, &rm, 0, 0, 0, 0xFD, d2_timer_exit, 2048, 4, 1},
        {"IRQ 0 unmasked (refused)", false, &lnz4, 0, 0, 0, 0xFC, 0, 1024, 1024, 0},
        {"INC BX in the pass (refused)", false, &incbx, 0, 0, 0, 0xFD, 0, 1024, 1024, 0},
        {"CMP CX/JE in the pass (refused)", false, &cmpcx, 0, 0, 0, 0xFD, 0, 769, 769, 0},
    };
    for (unsigned i = 0; i < ARRAY_SIZE(cases); i++) d2_poll_check(&cases[i]);
}
/* The bound: 1,572,864 reads (ECX 180000h) take two runs of at most
 * DOSVM_MPU_POLL_MAX reads; every read is counted and charged its ISA
 * microsecond. The lean route only (the reference would take 1.5 million
 * ordinary exits). */
static void test_descent2_mpu_poll_bound(void)
{
    struct oplpoll_code big = {0};
    oc(&big, 5, 0xBA, 0x31, 0x03, 0, 0); oc(&big, 5, 0xB9, 0x00, 0x00, 0x18, 0); unsigned l = big.n;
    oc(&big, 1, 0xEC); oc(&big, 2, 0x24, 0x80); unsigned j = big.n; d2_jcc_near(&big, 4, j + 6 + 2, true);
    oc_jcc(&big, 0xE2, l); oc(&big, 1, 0x90);
    const struct d2_case k = {"bound", true, &big, 0, 0, 0, 0xFD, 0, 0, 4, 2};
    struct d2_state s; struct d2_obs o;
    d2_route(&k, D2_LEAN, &s, &o);
    const uint32_t n = 0x180000;
    bool ok = o.exits == 4 && o.runs == 2 && o.reads == n - 4 && s.rd[1] == n && !s.r[1] && o.pit_us == n &&
        (s.r[0] & 0xFF) == 0x80;
    printf("fx-descent2 MPU poll bound: %u reads in exits=%u runs=%u retired=%u (at most %u a run) pit_us=%llu ecx=%08x %s\n",
           n, o.exits, o.runs, o.reads, DOSVM_MPU_POLL_MAX, (unsigned long long)o.pit_us, s.r[1], ok ? "PASS" : "FAIL");
    CHECK(ok);
}
/* Refused before any decode, frame and counters unchanged: TF, an STI/MOV
 * SS shadow (V86), IRQ 0 unmasked, armed debug registers and the fx-tfleak
 * return tracker (PM32); the same witnessed frame without the condition
 * retires the loop (L: in al,dx; loop L, count 10: 9 reads). */
static void test_descent2_mpu_poll_refusals(void)
{
    static const char *const name[] = {"TF", "shadow", "IRQ 0 unmasked", "DR7", "return tracker"};
    for (unsigned k = 0; k < 5; k++) {
        bool pm = k >= 3;
        struct dosvm *v = fx27_vm(pm);
        dosvm_pit_init(v);
        v->monitor.vif = false; v->dpmi.if_armed = false; v->dpmi.return_steps = 0;
        a_out(v, 0x331, 0x3F); CHECK(a_in(v, 0x330) == 0xFE);     /* UART mode: status BFh */
        v->monitor.pic[0].imr = 0xFD;
        const uint8_t code[] = {0xEC, 0xE2, 0xFD, 0x90};             /* L: in al,dx; loop L; nop */
        CHECK(!dosvm_write(v, fx27_linear(pm) + 0x100, code, sizeof(code)));
        uint32_t site = fx27_code(pm) + 0x100;
        cur.tf.eip = site + 1; cur.tf.ecx = 10; cur.tf.edx = 0x331; cur.tf.eax = 0x5A5A5ABF;
        v->frame_pm = pm;
        struct dpmi_seg seg, *cs = 0;
        if (pm) { CHECK(dpmi_seg(v, (uint16_t)cur.tf.cs, &seg)); cs = &seg; }
        for (unsigned with = 0; with < 2; with++) {
            struct v86_frame f = cur;
            /* The witness: this VM's previous exit, one pass earlier. */
            v->mpu_seen.r[0] = f.tf.eax; v->mpu_seen.r[1] = 11; v->mpu_seen.r[2] = f.tf.edx;
            v->mpu_seen.r[3] = f.tf.ebx; v->mpu_seen.r[4] = f.tf.user_esp; v->mpu_seen.r[5] = f.tf.ebp;
            v->mpu_seen.r[6] = f.tf.esi; v->mpu_seen.r[7] = f.tf.edi;
            v->mpu_seen.site = site; v->mpu_seen.cs = f.tf.cs; v->mpu_seen.flags = f.tf.eflags;
            v->mpu_seen.exit = mpu_poll_exit_seq(v) - 1u; v->mpu_seen.status = 0xBF;
            v->mpu_seen.pm = pm; v->mpu_seen.valid = true;
            if (!with) {
                if (k == 0) f.tf.eflags |= V86_TF;
                if (k == 1) { v->monitor.shadow = true; v->monitor.shadow_cs = (uint16_t)cur.tf.cs; }
                if (k == 2) v->monitor.pic[0].imr = 0xFC;
                if (k == 3) v->dpmi.dr7 = 0x401;
                if (k == 4) v->dpmi.return_steps = 1;
            }
            v->mpu_seen.flags = f.tf.eflags;
            struct v86_frame before = f;
            uint32_t reads = v->audio.mpu_diag.poll_reads, rd = v->audio.mpu_diag.rd[1];
            dosvm_mpu_poll(v, &f, cs, site, f.tf.eax);
            if (!with) CHECK(!memcmp(&f, &before, sizeof(f)) && v->audio.mpu_diag.poll_reads == reads &&
                             v->audio.mpu_diag.rd[1] == rd);
            else CHECK(v->audio.mpu_diag.poll_reads == reads + 9 && v->audio.mpu_diag.rd[1] == rd + 9 &&
                       f.tf.ecx == 1 && f.tf.eip == site + 1 && f.tf.eax == before.tf.eax);
            v->monitor.shadow = false; v->monitor.pic[0].imr = 0xFD; v->dpmi.dr7 = 0; v->dpmi.return_steps = 0;
        }
        printf("fx-descent2 MPU poll refusal %s (%s): frame and counters unchanged; without it 9 reads retired PASS\n",
               name[k], pm ? "PM32" : "V86");
        destroy(v, true); empty();
    }
}
static void test_descent2_round3(void)
{
    test_descent2_exit_in_irq();
    test_descent2_mpu_poll_refusals();
    test_descent2_mpu_poll();
    test_descent2_mpu_poll_bound();
}
