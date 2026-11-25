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
 * and physical descriptor leases instead of the historical scattered ring. */
static uint32_t audioroute_ich_read(void *cookie,uint16_t port,unsigned width)
{
    struct mock_hw *h=cookie;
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
    if(port==0x230) {h->global_status&=~value;return;}
    if(port==0x22c)value&=~4u; /* self-clearing AC-link warm reset */
    if(port==0x210) {
        ac97.bdl_phys=value;ac97.bdl=P2V(value);
        for(unsigned i=0;i<32;i++)ac97.pcm[i]=P2V(ac97.bdl[i].address);
    }
    mock_write(cookie,port,value,width);
}
static void audioroute_ich_sleep(void *cookie,uint32_t ms)
{
    struct mock_hw *h=cookie;h->tick+=ms;
    if((h->cr&1) && h->remaining) {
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
    struct audio_frame quantum[AUDIO_QUANTUM]={0};CHECK(!audio_dma_publish(d,quantum) && !audio_dma_publish(d,quantum));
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
