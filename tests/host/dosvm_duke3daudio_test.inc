/* fx-duke3daudio: production DSP/DMA, park continuation and EXEC observer.
 * No title payload, no host-time or renderer progress substituted for IRQs.
 * SPDX-License-Identifier: GPL-2.0-only */
static struct dosvm *duke_park_vm;
static bool duke_park_clock;
static void duke_park_wait(void)
{
    struct dosvm *v=duke_park_vm;
    CHECK(v->fullscreen_parked && v->audio.suspended);
    struct dosvm_dma dma=v->audio.dma;
    struct dosvm_sb_transfer x=v->audio.sb.x;
    uint64_t clock=v->audio.clock;
    uint32_t units=v->audio.sb.units;
    for (unsigned i=0;i<2;i++) {
        g_ticks+=300;
        if (duke_park_clock) host_clock_tick();
        CHECK(v->audio.clock==clock && v->audio.sb.units==units);
        CHECK(!memcmp(&dma,&v->audio.dma,sizeof(dma)) && !memcmp(&x,&v->audio.sb.x,sizeof(x)));
    }
    v->fullscreen_hold=false;
    dosvm_idle_wake(v);
    sleep_hook=NULL;
}
static void duke_park(struct dosvm *v, bool worker)
{
    uint64_t wall=v->clock_ms,parked=v->parked_ms,clock=v->audio.clock;
    uint64_t began=g_ticks;
    duke_park_vm=v;duke_park_clock=worker;
    v->fullscreen_hold=true;sleep_hook=duke_park_wait;
    dosvm_fullscreen_checkpoint(v);
    CHECK(g_ticks-began>=600 && !v->fullscreen_parked && !v->audio.suspended);
    host_clock_tick(); /* same wall tick: no parked time may become DMA work */
    CHECK(v->audio.clock==clock);
    CHECK(v->clock_ms-wall==g_ticks-began && v->parked_ms-parked==g_ticks-began);
}
static void test_duke_audio_startup(void)
{
    for (unsigned bits=0;bits<2;bits++) for (unsigned auto_init=0;auto_init<2;auto_init++)
    for (unsigned stereo=0;stereo<2;stereo++) for (unsigned phase=0;phase<4;phase++)
    for (unsigned worker=0;worker<2;worker++) {
        struct dosvm *v=dpmi_vm(true);v86_start();perfdos_settled(v);
        v->started=true;v->ticks=g_ticks;
        device_pic_reset(v,1);a_out(v,0x21,0xdf);a_out(v,0xa1,0xff);
        v->monitor.pic[0].irr=0;dsp_reset(v);
        unsigned channel=bits?5:1,cause=bits?2:1;
        uint8_t pcm[1024];memset(pcm,bits?0x31:0xb0,sizeof(pcm));
        CHECK(!dosvm_write(v,0x30000,pcm,sizeof(pcm)));
        if (bits) dma16(v,channel,0x30000,511,auto_init);
        else dma8(v,channel,0x30000,511,auto_init);
        dsp(v,0x41);dsp(v,0x55);dsp(v,0xf0); /* trial's 22000 Hz */
        dsp(v,(bits?0xb0:0xc0)|(auto_init?6:0));
        dsp(v,(bits?0x10:0)|(stereo?0x20:0));dsp(v,0xff);
        if (phase) {
            dsp(v,1); /* 512 DMA units per IRQ, as in the T23 report */
            if (phase!=2) ms(1); /* before the first block */
            else for (unsigned i=0;!v->audio.sb.causes && i<40;i++) ms(1);
            if (phase==3) dsp(v,bits?0xd5:0xd0); /* guest pause is independent */
        }
        struct dosvm_sb16 sb=v->audio.sb;
        struct dosvm_dma dma=v->audio.dma;
        uint8_t irr=v->monitor.pic[0].irr,isr=v->monitor.pic[0].isr;
        bool dispatch=v->sb_irq_dispatch_pending;
        duke_park(v,worker);
        CHECK(!memcmp(&dma,&v->audio.dma,sizeof(dma)));
        CHECK(!memcmp(&sb.x,&v->audio.sb.x,sizeof(sb.x)) && sb.pos==v->audio.sb.pos && sb.phase==v->audio.sb.phase);
        CHECK(sb.command==v->audio.sb.command && sb.in_count==v->audio.sb.in_count && sb.in_need==v->audio.sb.in_need);
        CHECK(!memcmp(sb.in,v->audio.sb.in,sizeof(sb.in)) && sb.causes==v->audio.sb.causes);
        CHECK(irr==v->monitor.pic[0].irr && isr==v->monitor.pic[0].isr && dispatch==v->sb_irq_dispatch_pending);
        if (!phase) dsp(v,1); /* the partial command survives the park */
        if (phase==3) { CHECK(v->audio.sb.x.paused);dsp(v,bits?0xd6:0xd4); }
        for (unsigned i=0;!v->audio.sb.causes && i<40;i++) ms(1);
        CHECK(v->audio.sb.causes==cause && v->audio.sb.boundaries==1 && v->audio.sb.units>=512);
        CHECK(v->audio.sb.x.active==(bool)auto_init && v86_irq_pending(&v->monitor)==5);
        /* ASS needs its ISR callback. Acknowledge through the production
         * PIC and DSP paths; draining PCM would not establish this. */
        CHECK(dosvm_pic_ack(&v->monitor)==0x0D);
        dosvm_audio_irq_enter(v, 5);
        CHECK(v->audio.cadence_irq_entries==1 && !v->sb_irq_dispatch_pending);
        CHECK(v->audio.sb.cadence.irq_latency_max_us<2000);
        a_in(v,SB+(bits?0xf:0xe));a_out(v,0x20,0x20);
        CHECK(!v->audio.sb.causes && v->audio.sb.services==1);
        if (auto_init) {
            for (unsigned i=0;!v->audio.sb.causes && i<40;i++) ms(1);
            CHECK(v->audio.sb.boundaries==2 && v->audio.sb.x.active);
        } else { ms(30);CHECK(v->audio.sb.boundaries==1 && v->audio.dma.ch[channel].masked); }
        destroy(v,true);empty();
    }
    puts("PASS fx-duke3daudio startup: 64 replays, DMA1/5, 8/16-bit mono/stereo, auto/single, partial DSP/start/pending IRQ/guest pause, 600 ms park with/without clock service, guest IRQ ACK");
}
static void duke_exec_return(struct dosvm *v, bool failed, unsigned depth)
{
    uint16_t frame[3]={0x123,CODE_SEG,V86_IF|2|(failed?V86_CF:0)};
    CHECK(!dosvm_write(v,(STACK_SEG<<4)+0x7ea,frame,sizeof(frame)));
    v->exec_pending=depth;v->exec_frame[depth-1].ss=STACK_SEG;v->exec_frame[depth-1].sp=0x7f0;
    v->exec_frame[depth-1].psp=dosvm_file_current_psp(v);
    cur.tf.cs=IRET_SEG;cur.tf.eip=0;cur.tf.user_ss=STACK_SEG;cur.tf.user_esp=0x7ea;
    step(v,13,0);CHECK(v->exec_pending==depth-1);
}
static void test_duke_audio_dpmi_irq(void)
{
    for (unsigned client=0;client<2;client++) for (unsigned bits=0;bits<2;bits++)
    for (unsigned pending=0;pending<2;pending++) for (unsigned worker=0;worker<2;worker++) {
        struct dosvm *v=dpmi_vm(true);v86_start();perfdos_settled(v);enter(v,client);
        v->started=true;v->ticks=g_ticks;
        v->dpmi.vec[13]=(struct dpmi_vec){.sel=(uint16_t)cur.tf.cs,.off=0x720};
        a_out(v,0x21,0xdf);a_out(v,0xa1,0xff);v->monitor.pic[0].irr=0;
        uint8_t pcm[1024];memset(pcm,0x31,sizeof(pcm));CHECK(!dosvm_write(v,0x30000,pcm,sizeof(pcm)));
        dsp_reset(v);
        if (bits) dma16(v,5,0x30000,511,true);else dma8(v,1,0x30000,511,true);
        dsp(v,0x41);dsp(v,0x55);dsp(v,0xf0);
        dsp(v,bits?0xb6:0xc6);dsp(v,bits?0x30:0x20);dsp(v,0xff);dsp(v,1);
        if (pending) for (unsigned i=0;!v->audio.sb.causes && i<40;i++) ms(1);
        duke_park(v,worker);
        for (unsigned i=0;!v->audio.sb.causes && i<40;i++) ms(1);
        CHECK(v->audio.sb.causes==(bits?2:1));
        struct v86_frame interrupted=cur;
        step(v,0x20,0); /* production PIC -> DPMI frame -> IRQ entry boundary */
        CHECK(in_pm() && v->dpmi.depth==1 && cur.tf.eip==0x720);
        CHECK(v->monitor.stats.delivered[5]==1 && v->audio.cadence_irq_entries==1);
        CHECK(!v->audio.sb.irq_entry_pending && !v->sb_irq_dispatch_pending);
        /* Simulate the callback's non-trapping mix-page increment; execute
         * its trapped DSP ACK and PIC EOI, then the real host IRQRET. */
        uint16_t page=1;CHECK(!dosvm_write(v,0x31000,&page,2));
        page++;CHECK(!dosvm_write(v,0x31000,&page,2));
        const uint8_t ack[]={0xec},eoi[]={0xe6,0x20};
        cur.tf.edx=SB+(bits?0xf:0xe);exec(v,ack,sizeof(ack),13,0);
        cur.tf.eax=0x20;exec(v,eoi,sizeof(eoi),13,0);
        CHECK(!v->audio.sb.causes && !v->monitor.pic[0].isr && v->audio.sb.services==1);
        pm_iret(v);at_stub(v,DPMI_PM_IRQRET);
        CHECK(!v->dpmi.depth && cur.tf.cs==interrupted.tf.cs && cur.tf.eip==interrupted.tf.eip);
        CHECK(!dosvm_read(v,0x31000,&page,2) && page==2);
        CHECK(v->audio.sb.x.active && v->audio.sb.boundaries==1);
        destroy(v,true);empty();
    }
    puts("PASS fx-duke3daudio DPMI: 16 replays, 16/32-bit clients, DMA1/5, park before/after first edge, PIC/PM ISR callback, trapped DSP ACK/EOI and IRQRET");
}
static void test_duke_audio_exec_chain(void)
{
    struct dosvm *v=dpmi_vm(true);v86_start();perfdos_settled(v);
    v->started=true;v->ticks=g_ticks;
    duke_audio_start(v);ms(1);
    struct dos_unified *session=calloc(1,sizeof(*session));CHECK(session);
    v->unified=session;session->bound=true;
    session->layout.field[DFV2_PSP]=(struct dos_file_far){0x10,0x3300};
    uint16_t parent=PSP_SEG;
    CHECK(!dosvm_write(v,0x33010,&parent,2));
    duke_exec_return(v,false,2);CHECK(!v->audio.reset_pending && v->audio.sb.x.active);
    v->exec_pending=0;
    duke_exec_return(v,true,1);CHECK(!v->audio.reset_pending && v->audio.sb.x.active);
    /* FreeCOM executes successive batch lines at the same call site. A
     * setup return and then a launcher's return must preserve parent state. */
    for (unsigned line=0;line<2;line++) {
        struct dosvm_dma dma=v->audio.dma;
        duke_exec_return(v,false,1);
        CHECK(v->audio.reset_pending && v->audio.sb.x.active && !memcmp(&dma,&v->audio.dma,sizeof(dma)));
        v->exec_pending=1;
        idle_wait(v,DOSVM_IDLE_28);CHECK(v->audio.sb.x.active);
        v->exec_pending=0;
    }
    /* A real-mode DPMI cleanup/BIOS wait is not the final shell. */
    v->dpmi.clients=1;idle_wait(v,DOSVM_IDLE_16);CHECK(v->audio.sb.x.active);
    v->dpmi.clients=0;v->dpmi.active=true;idle_wait(v,DOSVM_IDLE_28);CHECK(v->audio.sb.x.active);
    v->dpmi.active=false;v->exec_overflow=true;idle_wait(v,DOSVM_IDLE_28);CHECK(v->audio.sb.x.active);
    v->exec_overflow=false;
    uint16_t child=parent+0x100;
    CHECK(!dosvm_write(v,0x33010,&child,2));
    idle_wait(v,DOSVM_IDLE_28);CHECK(v->audio.sb.x.active); /* child/cleanup still selected */
    session->bound=false;idle_wait(v,DOSVM_IDLE_28);CHECK(v->audio.sb.x.active);
    session->bound=true;CHECK(!dosvm_write(v,0x33010,&parent,2));
    idle_wait(v,DOSVM_IDLE_HLT);CHECK(v->audio.sb.x.active);
    idle_wait(v,DOSVM_IDLE_2F);CHECK(v->audio.sb.x.active);
    idle_wait(v,DOSVM_IDLE_28);
    CHECK(!v->audio.reset_pending && !v->audio.sb.x.active && !v->audio.sb.causes);
    for (unsigned i=0;i<8;i++) CHECK(v->audio.dma.ch[i].masked);
    for (unsigned i=0;i<512;i++) CHECK(!v->audio.opl.regs[i]);
    uint64_t clock=v->audio.clock;ms(30);CHECK(!v->audio.sb.units && v->audio.clock>clock);
    v->unified=NULL;free(session);destroy(v,true);empty();
    puts("PASS fx-duke3daudio EXEC: failed/nested/batch setup/launcher returns retain devices, DPMI/overflow/HLT/1680h guards, final input stops stale DMA/OPL");
}
