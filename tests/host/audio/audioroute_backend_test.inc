/* Whole-source provider through the production cyclic backend, copied ADC,
 * shared IRQ dispatch and suspend/rebuild. The register model is second_hw. */
static void test_audioroute_backend(void)
{
    unsigned baseline=pages_used;
    uint32_t flags=g_boot.flags;
    for(unsigned which=0;which<3;which++) {
        unsigned revision=which==2?0x40:0x30;
        second_setup(which==0?AUDIO_VIA686:AUDIO_VIA8233,revision);
        struct audio_dma_device *d=&audio_dma;
        d->ops=&audioroute_native_ops;d->pci.bar[0]=0x1001;d->channel=which==2?0x40:0;
        second.cfg[0]=(uint32_t)d->pci.device<<16|d->pci.vendor;second.cfg[4]=0x1001;
        second.cfg[0x60/4]=11u<<24; /* dev 0 / INTA -> PIRQ D on this QEMU fixture */
        second_pci_count=1;second_pci[0]=(struct pci_func){.vendor=0x8086,.device=0x7110,.dev=1,.class_code=6,.subclass=1};
        g_boot.flags=flags|CBI_F_SMBIOS_QEMU;
        int e=backend_dma_init(d);
        if(e)printf("audioroute backend init which=%u e=%d reason=%s\n",which,e,d->reason?d->reason:"none");
        CHECK(!e && d->audioroute && d->state.ready && d->irq_attached);
        CHECK(audioroute_backend_pins==2);
        audio.ready=true;
        struct audio_frame quantum[AUDIO_QUANTUM]={0};
        isodevices_audio_mix(quantum);
        CHECK(!audio_dma_publish(d,quantum) && !audio_dma_publish(d,quantum));
        CHECK(!audio_dma_start(d));second_sleep(&second,1);
        CHECK(!audio_dma_progress(d));CHECK(!audio_dma_stop(d));
        for(unsigned capture=0;capture<2;capture++) {
            uint32_t generation;
            CHECK(!audio_capture_open(d,&generation));second_sleep(&second,8);
            struct audio_frame samples[8];CHECK(audio_capture_read(d,generation,samples,8)==8);
            CHECK(!audio_capture_close(d,generation));CHECK(audioroute_backend_pins==2);
        }
        uint32_t resumed_capture;CHECK(!audio_capture_open(d,&resumed_capture));
        unsigned removals=irq_removals;
        CHECK(!audio_backend_suspend());CHECK(!audio_backend_resume());
        CHECK(d->audioroute && d->irq_attached && d->state.ready && irq_removals==removals+1 && d->capture.running);
        second_sleep(&second,8);struct audio_frame resumed[8];
        CHECK(audio_capture_read(d,resumed_capture,resumed,8)==8);
        CHECK(!audio_capture_close(d,resumed_capture));
        backend_dma_shutdown(d);
        CHECK(!d->audioroute && !d->state.quarantine && !audioroute_backend_pins && pages_used==baseline);
        CHECK(!audio.commitment_pages && !audio.quarantined);
    }
    g_boot.flags=flags;second_pci_count=0;dma_selected=false;audio.ready=false;
    memset(&audio_dma,0,sizeof(audio_dma));
    puts("fx-audioroute production VIA686/8233/8233A: claims/pins, silent proof, playback, copied capture/reopen, IRQ drain and resume rebuild PASS");
}

/* Reuse the independent ICH register/codec model, supplying its PCI identity
 * and physical descriptor leases instead of the historical scattered ring.
 * fx-irqstall: GLOB_STA bits 5-7 are RO and follow the bus-master status
 * registers (ICH4 14.2.9, QEMU GS_RO_MASK); a GLOB_STA write clears only
 * RCS/S1R1/S0R1/GSCI. The earlier fixture let that write clear POINT, which
 * hid an acknowledgement that never cleared SR. With ich_faithful the PCM
 * bus masters are the ich_irq_model.inc register model. */
#include "ich_irq_model.inc"
static struct ichm ich_model;
static bool ich_faithful,ich_sleep_irqs;
static unsigned ich_sleep_passes;
/* fx-vmac97: PCI command writes that set BME, and those made while an engine
 * of the faithful model was running, paused without DCH or in reset. */
static unsigned ich_bme_sets,ich_bme_unhalted,ich_rr_before_bme;
static uint32_t ich_glob_int(const struct mock_hw *h)
{
    if(ich_faithful)return ichm_glob_int(&ich_model);
    return (h->input_sr&0x1c?1u<<5:0)|(h->sr&0x1c?1u<<6:0)|(h->mic_sr&0x1c?1u<<7:0);
}
static uint32_t audioroute_ich_read(void *cookie,uint16_t port,unsigned width)
{
    struct mock_hw *h=cookie;
    if(ich_faithful)ich_model.accesses++;
    if(ich_faithful && port>=0x200 && ichm_owns(port-0x200u))return ichm_read(&ich_model,port-0x200u,width);
    if(port==0x230)return (mock_read(cookie,port,width)&~0xe0u)|ich_glob_int(h);
    if(port==0x4d1)return 0xde;
    /* Upstream chip_init reads codec RESET to clear CAS without acquiring it. */
    if(port==0x100 && !h->cas_owned && !h->posted)h->cas_owned=true;
    if(port==0xcfc) {
        switch(h->pci_address&0xfc) {
        case 0:return 0x24158086;
        case 4:return h->pci_command;
        case 0x10:return 0x101;
        case 0x14:return 0x201;
        case 0x60:return 11u<<8;
        default:return 0;
        }
    }
    return mock_read(cookie,port,width);
}
static void audioroute_ich_write(void *cookie,uint16_t port,uint32_t value,unsigned width)
{
    struct mock_hw *h=cookie;
    if(ich_faithful)ich_model.accesses++;
    if(ich_faithful && port>=0x200 && ichm_owns(port-0x200u)) {ichm_write(&ich_model,port-0x200u,value,width);return;}
    if(port==0x230) {h->global_status&=~(value&0x8c01u);if(ich_faithful)ich_model.glob_writes++;return;}
    if(port==0xcfc && (h->pci_address&0xfc)==4 && (value&4)) {
        if(!ich_bme_sets && ich_faithful)ich_rr_before_bme=ich_model.resets[0]+ich_model.resets[1]+ich_model.resets[2];
        ich_bme_sets++;if(ich_faithful && !ichm_all_halted(&ich_model))ich_bme_unhalted++;
    }
    /* Self-clearing AC-link warm reset. DevIchAc97 never stores a GLOB_CNT
     * write with bit 1 or 2 set (hw.qemu_model), so the value goes unchanged. */
    if(port==0x22c && !(ich_faithful && ich_model.vbox))value&=~4u;
    if(port==0x210) {
        ac97.bdl_phys=value;ac97.bdl=P2V(value);
        for(unsigned i=0;i<32;i++)ac97.pcm[i]=P2V(ac97.bdl[i].address);
    }
    mock_write(cookie,port,value,width);
}
static void audioroute_ich_sleep(void *cookie,uint32_t ms)
{
    struct mock_hw *h=cookie;h->tick+=ms;
    if((h->cr&1) && h->remaining && !h->no_progress) {
        unsigned used=ms*96;
        h->remaining-=used<h->remaining?used:h->remaining-1;
    }
}
static void test_audioroute_ich_backend(void)
{
    unsigned baseline=pages_used;uint32_t flags=g_boot.flags;g_boot.flags=0;
    hardware_setup(&ac97);hw.any_pcm=true;hw.pci_command=1;
    memset(&audio_dma,0,sizeof(audio_dma));struct audio_dma_device *d=&audio_dma;
    d->kind=AUDIO_ICH;d->ops=&audioroute_native_ops;d->name="ac97";d->command=1;d->state.irq=11;
    d->pci=(struct pci_func){.vendor=0x8086,.device=0x2415,.dev=31,.fn=5,.class_code=4,.subclass=1,
        .command=1,.irq_line=11,.irq_pin=2,.bar={0x101,0x201}};
    d->io=(struct ac97_io){&hw,audioroute_ich_read,audioroute_ich_write,mock_now,audioroute_ich_sleep};
    for(unsigned i=0;i<8;i++)d->claims[i]=-1;
    second_claim_next=12;second_claim_failure=-1;dma_selected=true;
    second_pci_count=1;second_pci[0]=(struct pci_func){.vendor=0x8086,.device=0x2410,.dev=31,.class_code=6,.subclass=1};
    audio.quarantined=false;audio.error=0;audio.master=(struct ciuki_mixer_master){.left=100,.right=100};
    CHECK(!audioroute_native_resources(d));
    int e=backend_dma_init(d);if(e)printf("audioroute ICH init e=%d reason=%s\n",e,d->reason?d->reason:"none");
    CHECK(!e && d->audioroute && d->irq_attached && audioroute_backend_pins==2);
    struct audio_frame quantum[AUDIO_QUANTUM];isodevices_audio_mix(quantum);
    CHECK(!audio_dma_publish(d,quantum) && !audio_dma_publish(d,quantum));
    CHECK(!audio_dma_start(d));audioroute_ich_sleep(&hw,1);CHECK(!audio_dma_progress(d));
    CHECK(d->state.fetched);
    hw.civ=1;hw.remaining=512;hw.sr=AC97_BCIS;hw.global_status|=1u<<6;
    CHECK(backend_irq(11,"ac97") && d->state.irqs==1 && d->state.retired==1);
    CHECK(!backend_irq(11,"ac97"));
    CHECK(!audio_dma_stop(d));
    audio.ready=true;unsigned removals=irq_removals;
    CHECK(!audio_backend_suspend() && !audio_backend_resume());
    CHECK(d->irq_attached && irq_removals==removals+1);
    backend_dma_shutdown(d);CHECK(!d->audioroute && !audioroute_backend_pins && pages_used==baseline && !d->state.quarantine);
    g_boot.flags=flags;second_pci_count=0;dma_selected=false;memset(&ac97,0,sizeof(ac97));memset(d,0,sizeof(*d));
    puts("fx-audioroute production Intel: native firmware proof, complete probe, claimed/pinned BDL/payload, silent proof, physical cursor, playback/stop/IRQ drain PASS");
}

/* The boot-selected native providers, including failures before and after
 * DMA preparation. Never select the historical via82xx_ops for these rows. */
static void test_iso_native_silent_failures(void)
{
    unsigned baseline=pages_used;uint32_t flags=g_boot.flags;
    for(unsigned chip=0;chip<3;chip++)for(unsigned fault=0;fault<3;fault++) {
        struct audio_dma_device *d=&audio_dma;
        if(!chip) {
            g_boot.flags=0;hardware_setup(&ac97);hw.any_pcm=true;hw.pci_command=1;
            memset(d,0,sizeof(*d));
            d->kind=AUDIO_ICH;d->ops=&audioroute_native_ops;d->name="ac97";d->command=1;d->state.irq=11;
            d->pci=(struct pci_func){.vendor=0x8086,.device=0x2415,.dev=31,.fn=5,.class_code=4,.subclass=1,
                .command=1,.irq_line=11,.irq_pin=2,.bar={0x101,0x201}};
            d->io=(struct ac97_io){&hw,audioroute_ich_read,audioroute_ich_write,mock_now,audioroute_ich_sleep};
            for(unsigned i=0;i<8;i++)d->claims[i]=-1;
            second_claim_next=12;second_claim_failure=-1;dma_selected=true;
            second_pci_count=1;second_pci[0]=(struct pci_func){.vendor=0x8086,.device=0x2410,.dev=31,.class_code=6,.subclass=1};
            CHECK(!audioroute_native_resources(d));
            hw.ready_stuck=fault==0;hw.busy=fault==1;hw.no_progress=fault==2;
        } else {
            second_setup(chip==1?AUDIO_VIA686:AUDIO_VIA8233,0x30);
            d->ops=&audioroute_native_ops;d->pci.bar[0]=0x1001;
            second.cfg[0]=(uint32_t)d->pci.device<<16|d->pci.vendor;second.cfg[4]=0x1001;
            second.cfg[0x60/4]=11u<<24;
            second_pci_count=1;second_pci[0]=(struct pci_func){.vendor=0x8086,.device=0x7110,.dev=1,.class_code=6,.subclass=1};
            g_boot.flags=CBI_F_SMBIOS_QEMU;
            second.zero_codec=fault==0;second.codec_busy=fault==1;second.no_progress=fault==2;
        }
        audio.ready=audio.running=audio.quarantined=false;audio.error=0;
        CHECK(d->ops==&audioroute_native_ops);
        int e=backend_dma_init(d);
        if(!e)fprintf(stderr,"native silent row chip=%u fault=%u unexpectedly initialized\n",chip,fault);
        CHECK(e<0 && !d->state.ready && !audio.ready && !audio.running);
        CHECK(!d->audioroute && !audioroute_backend_pins && !d->irq_attached);
        CHECK(!d->state.quarantine && pages_used==baseline && !audio.commitment_pages);
        struct audio_stream *s=NULL;CHECK(audio_stream_open(&s)==-ENODEV && !s);
        unsigned writes=chip?second.writes:hw.writes;
        for(unsigned pass=0;pass<20;pass++)audio_service();
        CHECK((chip?second.writes:hw.writes)==writes && pages_used==baseline && !audio.running);
        audio_backend_shutdown();CHECK(pages_used==baseline);
        printf("PASS fx-isodevices native %s failure=%u -> silent service, prompt open refusal, released DMA/pins/IRQ\n",
               chip==0?"ICH":chip==1?"VIA686":"VIA8233",fault);
    }
    g_boot.flags=flags;second_pci_count=0;dma_selected=false;memset(&ac97,0,sizeof(ac97));memset(&audio_dma,0,sizeof(audio_dma));
}

/* fx-irqstall: the production shared-IRQ entry (backend_irq -> native ack ->
 * snd_intel8x0_interrupt) over the ICH status/ack model. A level INTx stays
 * asserted until SR's FIFOE/BCIS/LVBCI are written back, so each period
 * interrupt must deassert after exactly one pass and refill LVI, after the
 * silent-DMA proof's stop and after every stop/restart; an interrupt that
 * becomes pending as a stop begins is taken during the stop proof. Image
 * 9372c8d2f failed all three: its stop latched upstream ichdev->suspended. */
static void *ich_p2v(uint32_t phys) { return P2V(phys); }
static unsigned ich_deliver(void)
{
    unsigned passes=0;
    while(ich_model.level && passes<8) {(void)backend_irq(11,"ac97");passes++;}
    return passes;
}
static void ich_faithful_sleep(void *cookie,uint32_t ms)
{
    struct mock_hw *h=cookie;
    for(uint32_t i=0;i<ms;i++) {
        h->tick++;ichm_consume(&ich_model,1,96); /* 48 kHz stereo: 96 samples/ms */
        if(ich_sleep_irqs)ich_sleep_passes+=ich_deliver(); /* IF=1 while the thread sleeps */
    }
}
static void test_audioroute_ich_irq(void)
{
    unsigned baseline=pages_used;uint32_t flags=g_boot.flags;g_boot.flags=0;
    hardware_setup(&ac97);hw.any_pcm=true;hw.pci_command=1;
    ichm_reset(&ich_model,ich_p2v);ich_faithful=true;ich_bme_sets=ich_bme_unhalted=ich_rr_before_bme=0;ich_sleep_irqs=false;ich_sleep_passes=0;
    memset(&audio_dma,0,sizeof(audio_dma));struct audio_dma_device *d=&audio_dma;
    d->kind=AUDIO_ICH;d->ops=&audioroute_native_ops;d->name="ac97";d->command=1;d->state.irq=11;
    d->pci=(struct pci_func){.vendor=0x8086,.device=0x2415,.dev=31,.fn=5,.class_code=4,.subclass=1,
        .command=1,.irq_line=11,.irq_pin=2,.bar={0x101,0x201}};
    d->io=(struct ac97_io){&hw,audioroute_ich_read,audioroute_ich_write,mock_now,ich_faithful_sleep};
    for(unsigned i=0;i<8;i++)d->claims[i]=-1;
    second_claim_next=12;second_claim_failure=-1;dma_selected=true;
    second_pci_count=1;second_pci[0]=(struct pci_func){.vendor=0x8086,.device=0x2410,.dev=31,.class_code=6,.subclass=1};
    audio.quarantined=false;audio.error=0;audio.master=(struct ciuki_mixer_master){.left=100,.right=100};
    CHECK(!audioroute_native_resources(d));
    int e=backend_dma_init(d);if(e)printf("fx-irqstall ICH init e=%d reason=%s\n",e,d->reason?d->reason:"none");
    CHECK(!e && d->audioroute && d->irq_attached && d->state.ready);
    /* rv-vmac97: engines at the Intel default (DCH set) get no RR before BME. */
    CHECK(ich_bme_sets && !ich_rr_before_bme && !ich_bme_unhalted);
    CHECK(!ich_model.level && (ich_model.bm[1].sr&ICHM_DCH)); /* the silent proof stopped and reset */
    unsigned period_accesses=0;
    for(unsigned cycle=0;cycle<2;cycle++) {
        struct audio_frame quantum[AUDIO_QUANTUM]={0};
        for(unsigned i=0;i<4;i++)CHECK(!audio_dma_publish(d,quantum));
        CHECK(!audio_dma_start(d));CHECK(ichm_running(&ich_model,1));
        unsigned lvi=ich_model.bm[1].lvi,irqs=d->state.irqs,storms=0,stale_lvi=0;
        for(unsigned period=0;period<40;period++) {
            hw.tick+=5;ichm_consume(&ich_model,1,480);ichm_complete(&ich_model,1);
            CHECK(ich_model.level);
            unsigned before=ich_model.accesses,passes=ich_deliver();
            if(passes!=1 || ich_model.level)storms++;
            if(ich_model.bm[1].lvi!=(lvi+period+1)%32)stale_lvi++;
            if(!cycle && !period)period_accesses=ich_model.accesses-before;
            if(!ichm_running(&ich_model,1))break;    /* halted at the last valid index */
            CHECK(!audio_dma_publish(d,quantum));
        }
        if(storms || stale_lvi || ich_model.halts)
            printf("fx-irqstall cycle=%u: %u periods left INTx asserted after a pass, %u without LVI refill, %u halts at LVI\n",
                   cycle,storms,stale_lvi,ich_model.halts);
        CHECK(!storms && !stale_lvi && !ich_model.halts);
        CHECK(d->state.irqs==irqs+40 && !(ich_model.bm[1].sr&ICHM_INT));
        /* A completion that lands as the stop starts is taken by the proof. */
        hw.tick+=5;ichm_consume(&ich_model,1,480);ichm_complete(&ich_model,1);CHECK(ich_model.level);
        ich_sleep_passes=0;ich_sleep_irqs=true;
        CHECK(!audio_dma_stop(d));ich_sleep_irqs=false;
        if(ich_sleep_passes!=1)printf("fx-irqstall cycle=%u: %u passes on the asserted line during the stop proof\n",cycle,ich_sleep_passes);
        CHECK(ich_sleep_passes==1 && !ich_model.level && (ich_model.bm[1].sr&ICHM_DCH) && !(ich_model.bm[1].sr&ICHM_INT));
    }
    CHECK(period_accesses && period_accesses<=16);
    printf("fx-irqstall native ICH period IRQ: %u port accesses (ack + cursor)\n",period_accesses);
    backend_dma_shutdown(d);CHECK(!d->audioroute && !audioroute_backend_pins && pages_used==baseline && !d->state.quarantine);
    CHECK(!ich_model.level);
    ich_faithful=false;g_boot.flags=flags;second_pci_count=0;dma_selected=false;memset(&ac97,0,sizeof(ac97));memset(d,0,sizeof(*d));
    puts("fx-irqstall production Intel: each period IRQ clears SR and deasserts INTx in one pass, refills LVI (no halt over 40 periods), after the silent proof and a restart; IRQ during the stop proof acknowledged PASS");
}

/* fx-vmac97: VirtualBox 7.2.22's 82801AA (8086:2415 at 00:05.0 behind a PIIX3
 * 8086:7000, INTA on IRQ 11, profile --audio-controller ac97 --audio-codec
 * stac9700). Image 3d1e65c7 logged error=-16 reason=audioroute_probe_failed on
 * every boot: ac97_platform_admit read x_SR=0000h and refused an idle engine.
 * DevIchAc97 semantics of the registers the probe touches (v7.2.22):
 * - bus masters: ich_irq_model.inc, ichm_reset_vbox (SR 0000h until RR; DCH
 *   changes only on RR or an RPBM change);
 * - GLOB_CNT: a write with bit 1 (cold) or 2 (warm) runs ichac97ColdReset or
 *   ichac97WarmReset (both empty) and is not stored; GLOB_CNT reads 0 after
 *   power-on; GLOB_STA reads glob_sta | AC97_GS_S0CR (ichac97IoPortNabmRead/
 *   Write, AC97_GLOB_CNT/AC97_GLOB_STA). hw.qemu_model has these semantics;
 * - CAS: a read returns the flag and sets it, a codec access clears it (the
 *   mock is stricter: an access needs a prior CAS read);
 * - STAC9700 mixer reset values (ichac97R3MixerReset): 8384:7600, 26h=000Fh,
 *   48000 Hz, the hardware_setup codec;
 * - PCI command 0001h: DevPCI.cpp pci_bios_init_device enables I/O decode for
 *   the I/O BARs, never bus mastering. */
static void vbox_ac97_setup(void)
{
    g_boot.flags=0; /* SMBIOS "innotek GmbH" / "VirtualBox": not the QEMU twin */
    hardware_setup(&ac97);hw.any_pcm=true;hw.pci_command=1;hw.qemu_model=true;hw.global_control=0;
    ichm_reset_vbox(&ich_model,ich_p2v);ich_faithful=true;ich_sleep_irqs=false;ich_sleep_passes=0;
    ich_bme_sets=ich_bme_unhalted=ich_rr_before_bme=0;audioroute_probe_record[0]=audioroute_reset_record[0]=0;
    memset(&audio_dma,0,sizeof(audio_dma));struct audio_dma_device *d=&audio_dma;
    d->kind=AUDIO_ICH;d->ops=&audioroute_native_ops;d->name="ac97";d->command=1;d->state.irq=11;
    d->pci=(struct pci_func){.vendor=0x8086,.device=0x2415,.dev=5,.fn=0,.class_code=4,.subclass=1,
        .command=1,.irq_line=11,.irq_pin=1,.bar={0x101,0x201}};
    d->io=(struct ac97_io){&hw,audioroute_ich_read,audioroute_ich_write,mock_now,ich_faithful_sleep};
    for(unsigned i=0;i<8;i++)d->claims[i]=-1;
    second_claim_next=12;second_claim_failure=-1;dma_selected=true;
    second_pci_count=1;second_pci[0]=(struct pci_func){.vendor=0x8086,.device=0x7000,.dev=1,.class_code=6,.subclass=1};
    routing_confirms=true; /* the PIIX3 router reads link 60h back as IRQ 11 */
    audio.quarantined=false;audio.error=0;audio.master=(struct ciuki_mixer_master){.left=100,.right=100};
    CHECK(!audioroute_native_resources(d));
}
static void vbox_ac97_teardown(void)
{
    ich_faithful=false;routing_confirms=false;second_pci_count=0;dma_selected=false;
    memset(&ac97,0,sizeof(ac97));memset(&audio_dma,0,sizeof(audio_dma));
}
static void test_audioroute_vbox_ac97(void)
{
    unsigned baseline=pages_used;uint32_t flags=g_boot.flags;
    struct audio_dma_device *d=&audio_dma;
    /* 1. The power-on state: three idle engines with SR=0000h. */
    vbox_ac97_setup();
    CHECK(!ich_model.bm[0].sr && !ich_model.bm[1].sr && !ich_model.bm[2].sr);
    int e=backend_dma_init(d);
    if(e)printf("fx-vmac97 VirtualBox AC'97 init e=%d reason=%s record=%s\n",e,d->reason?d->reason:"none",
                audioroute_probe_record[0]?audioroute_probe_record:"none");
    CHECK(!e && d->audioroute && d->irq_attached && d->state.ready && d->state.codec_id==0x83847600u);
    /* Every engine was stopped and reset before bus mastering, and halted when
     * BME was set: the owner's channel reset and then upstream chip_init. */
    CHECK(ich_bme_sets && !ich_bme_unhalted && ich_rr_before_bme==3);
    for(unsigned i=0;i<3;i++)CHECK(ich_model.resets[i]>=2);
    CHECK(strstr(audioroute_reset_record,"controller=8086:2415") && strstr(audioroute_reset_record,"unhalted=07") &&
          strstr(audioroute_reset_record,"result=halted"));
    CHECK(!audioroute_probe_record[0]);
    /* Playback with the period IRQ, then a stop that DevIchAc97 halts. */
    struct audio_frame quantum[AUDIO_QUANTUM]={0};
    for(unsigned i=0;i<4;i++)CHECK(!audio_dma_publish(d,quantum));
    CHECK(!audio_dma_start(d));CHECK(ichm_running(&ich_model,1));
    unsigned irqs=d->state.irqs;
    for(unsigned period=0;period<8;period++) {
        hw.tick+=5;ichm_consume(&ich_model,1,480);ichm_complete(&ich_model,1);
        CHECK(ich_model.level && ich_deliver()==1 && !ich_model.level);
        CHECK(ichm_running(&ich_model,1));CHECK(!audio_dma_publish(d,quantum));
    }
    CHECK(d->state.irqs==irqs+8);
    CHECK(!audio_dma_stop(d));CHECK(!ich_model.level && (ich_model.bm[1].sr&ICHM_DCH));
    /* Suspend/resume rebuilds the whole-source context over halted engines. */
    audio.ready=true;unsigned removals=irq_removals;audioroute_reset_record[0]=0;
    CHECK(!audio_backend_suspend() && !audio_backend_resume());
    CHECK(d->audioroute && d->irq_attached && d->state.ready && irq_removals==removals+1 && !ich_bme_unhalted);
    CHECK(!audioroute_reset_record[0]); /* halted engines: no owner reset, no record */
    backend_dma_shutdown(d);
    CHECK(!d->audioroute && !audioroute_backend_pins && pages_used==baseline && !d->state.quarantine);
    CHECK(!audio.commitment_pages && !audio.quarantined);
    audio.ready=false;vbox_ac97_teardown();
    puts("fx-vmac97 VirtualBox 82801AA power-on state (x_SR 0000h): admitted, engines reset with BME off and halted before BME, STAC9700 probe, silent proof, period IRQs, stop, resume rebuild PASS");

    /* 2. A running engine is still never taken over: no write reaches it. */
    vbox_ac97_setup();
    ich_model.bm[1].cr=ICHM_RPBM|ICHM_IOCE; /* firmware's PCM out, running */
    struct ichm_bm before[3];memcpy(before,ich_model.bm,sizeof(before));
    e=backend_dma_init(d);
    CHECK(e==-EBUSY && !strcmp(audio.reason,"audioroute_probe_failed"));
    CHECK(!ich_model.cr_writes && !memcmp(before,ich_model.bm,sizeof(before)) && !ich_bme_sets);
    CHECK(strstr(audioroute_probe_record,"controller=8086:2415") && strstr(audioroute_probe_record,"step=admit") &&
          strstr(audioroute_probe_record,"detail=admit_engine_running") && strstr(audioroute_probe_record,"error=-16") &&
          strstr(audioroute_probe_record,"cr=00,11,00") && strstr(audioroute_probe_record,"sr=0000,0000,0000"));
    CHECK(!d->audioroute && !audioroute_backend_pins && pages_used==baseline && !d->state.quarantine);
    vbox_ac97_teardown();
    puts("fx-vmac97 running engine at admission: refused before any write, record names step=admit detail=admit_engine_running with the engine registers PASS");

    /* 3. The probe step of an upstream failure is named too: no codec ready
     * (GLOB_STA PCR never set, GLOB_CNT still DevIchAc97's) fails in chip_init
     * with its upstream message. */
    vbox_ac97_setup();hw.ready_stuck=true;
    e=backend_dma_init(d);
    CHECK(e<0 && !strcmp(audio.reason,"audioroute_probe_failed"));
    CHECK(strstr(audioroute_probe_record,"step=probe") && strstr(audioroute_probe_record,"detail=controller") &&
          strstr(audioroute_probe_record,"upstream=\"codec_ready: codec is not ready"));
    CHECK(!d->audioroute && !audioroute_backend_pins && pages_used==baseline && !d->state.quarantine);
    vbox_ac97_teardown();
    g_boot.flags=flags;
    puts("fx-vmac97 upstream failure: record names step=probe detail=controller and the upstream codec_ready message PASS");
}
