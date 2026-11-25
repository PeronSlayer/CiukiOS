#include "audioroute_ids.inc"
static void test_route_admission(void)
{
    const unsigned vendors[]={0x8086,0x1039,0x10de,0x1022,0x10b9};
    for(unsigned v=0;v<ARRAY_SIZE(vendors);v++) for(unsigned id=0;id<65536;id++) {
        bool found=false;
        for(unsigned n=0;n<ARRAY_SIZE(upstream_ac97_ids);n++)
            if(upstream_ac97_ids[n].vendor==vendors[v] && upstream_ac97_ids[n].device==id) found=true;
        struct pci_func p={.vendor=vendors[v],.device=id,.class_code=4,.subclass=1};
        CHECK(supported(&p)==found);
    }
    for(unsigned n=0;n<ARRAY_SIZE(upstream_ac97_ids);n++) {
        struct ac97_device d={0};
        d.pci=(struct pci_func){.vendor=upstream_ac97_ids[n].vendor,.device=upstream_ac97_ids[n].device,
            .class_code=4,.subclass=1,.bar={0x1001,0x2001}};
        CHECK(controller_layout(&d,0) && d.nabm_bytes==upstream_ac97_ids[n].bytes);
        d.pci.subclass=3; CHECK(!supported(&d.pci));
        d.pci.subclass=1; d.pci.class_code=7; CHECK(!supported(&d.pci));
    }
    puts("fx-audioroute admission: exact upstream 23-ID set, all vendor IDs, layout and class exclusions PASS");
}
static void test_new_pir_routes(void)
{
    second_setup(AUDIO_VIA8233,0x60);
    uint8_t table[48]={0}; memcpy(table,"$PIR",4); table[5]=1; table[6]=48; table[9]=11;
    table[33]=5*8; table[36]=8;
    struct pci_func card={.vendor=0x1022,.device=0x7445,.dev=5,.irq_pin=1,.irq_line=11};
    const unsigned routers[]={0x740b,0x7413,0x7443,0x746b};
    second_pci_count=1;
    for(unsigned r=0;r<ARRAY_SIZE(routers);r++) {
        second_pci[0]=(struct pci_func){.vendor=0x1022,.device=routers[r],.dev=1,.fn=3,.class_code=0x0c,.subclass=5};
        for(unsigned link=1;link<=4;link++) {
            table[34]=link; route_identity(table,sizeof(table));
            /* Literal DevB:3x56 nibbles A,B,C,D (all other nibbles differ). */
            second.cfg[0x54/4]=(0x2222u | (11u<<((link-1)*4)))<<16;
            CHECK(audio_pir_route(&audio_dma.io,&card,table,sizeof(table)));
            second.cfg[0x54/4]=0; CHECK(!audio_pir_route(&audio_dma.io,&card,table,sizeof(table)));
            second.cfg[0x54/4]=UINT32_MAX; CHECK(!audio_pir_route(&audio_dma.io,&card,table,sizeof(table)));
        }
        table[34]=0; route_identity(table,sizeof(table)); CHECK(!audio_pir_route(&audio_dma.io,&card,table,sizeof(table)));
        table[34]=5; route_identity(table,sizeof(table)); CHECK(!audio_pir_route(&audio_dma.io,&card,table,sizeof(table)));
    }
    const unsigned nforce[]={0x003a,0x0059,0x026b};
    second_pci[0]=(struct pci_func){.vendor=0x10de,.device=0x0050,.dev=1,.fn=3,.class_code=6,.subclass=1};
    for(unsigned i=0;i<ARRAY_SIZE(nforce);i++) {
        card.vendor=0x10de; card.device=nforce[i]; table[34]=1; route_identity(table,sizeof(table));
        CHECK(audio_pir_route(&audio_dma.io,&card,table,sizeof(table)));
        table[36]=4; route_identity(table,sizeof(table)); CHECK(!audio_pir_route(&audio_dma.io,&card,table,sizeof(table)));
        table[36]=8; route_identity(table,sizeof(table)); table[14]^=1; table[31]^=1;
        CHECK(!audio_pir_route(&audio_dma.io,&card,table,sizeof(table)));
    }
    second_pci[0]=(struct pci_func){.vendor=0x8086,.device=0x7198,.dev=1,.fn=3,.class_code=6,.subclass=1};
    card.vendor=0x8086; card.device=0x7195; table[34]=0x61; route_identity(table,sizeof(table));
    second.cfg[0x60/4]=11u<<8; CHECK(audio_pir_route(&audio_dma.io,&card,table,sizeof(table)));
    second.cfg[0x60/4]=0x8bu<<8; CHECK(!audio_pir_route(&audio_dma.io,&card,table,sizeof(table)));
    second_pci_count=0; dma_selected=false;
    puts("fx-audioroute PIR: AMD four routers/all nibbles/link bounds, MCP bitmap/identity, 440MX config-byte route PASS");
}
static uint32_t route_elcr_read(void *cookie,uint16_t port,unsigned width)
{
    if(port==0x4d0 || port==0x4d1) {
        CHECK(width==1);
        return qualification_elcr[port-0x4d0];
    }
    return second_read(cookie,port,width);
}
static void test_route_elcr(void)
{
    second_setup(AUDIO_VIA8233,0x60);
    struct ac97_io io=audio_dma.io; io.read=route_elcr_read;
    uint32_t saved_flags=g_boot.flags; g_boot.flags&=~CBI_F_SMBIOS_QEMU;
    uint8_t *table=P2V(0xf0000);
    memset(table,0,48); memcpy(table,"$PIR",4); table[5]=1; table[6]=48; table[9]=11;
    table[33]=5*8;
    struct pci_func card={.vendor=0x1022,.device=0x7445,.dev=5,.irq_pin=1};
    const unsigned routers[]={0x740b,0x7413,0x7443,0x746b};
    second_pci_count=1;
    for(unsigned r=0;r<ARRAY_SIZE(routers);r++) {
        second_pci[0]=(struct pci_func){.vendor=0x1022,.device=routers[r],.dev=1,.fn=3,.class_code=0x0c,.subclass=5};
        for(unsigned pin=1;pin<=4;pin++) for(unsigned link=1;link<=4;link++) {
            card.irq_pin=pin;
            unsigned at=34+(pin-1)*3;
            table[at]=link; table[at+1]=table[at+2]=255; route_identity(table,48);
            for(unsigned line=0;line<16;line++) {
                card.irq_line=line;
                /* Independent literal AMD config 56h word, one live nibble. */
                second.cfg[0x54/4]=line<<(16+(link-1)*4);
                qualification_elcr[0]=0xf8; qualification_elcr[1]=0xde;
                CHECK(audio_pci_routed(&io,&card)==!!(0xdef8u&(1u<<line)));
                if(!(0xdef8u&(1u<<line)))continue;
                qualification_elcr[line/8]=0xff;
                CHECK(!audio_pci_routed(&io,&card));
                qualification_elcr[line/8]=0;
                CHECK(!audio_pci_routed(&io,&card));
            }
        }
    }
    /* Every ELCR byte on each bank, through the real $PIR/AMD lookup. */
    for(unsigned bank=0;bank<2;bank++) {
        card.irq_pin=1; card.irq_line=bank ? 11 : 5;
        memset(table+34,0,12); table[34]=2; table[35+bank]=1u<<(card.irq_line%8);
        route_identity(table,48); second.cfg[0x54/4]=card.irq_line<<20;
        for(unsigned value=0;value<256;value++) {
            qualification_elcr[bank]=value;
            CHECK(audio_pci_routed(&io,&card)==(value!=255 && !!(value&(1u<<(card.irq_line%8)))));
        }
    }
    memset(table,0,48);
    /* The native Intel route also refuses a floating ELCR on both banks. */
    second_pci[0]=(struct pci_func){.vendor=0x8086,.device=0x24d0,.dev=31,.class_code=6,.subclass=1};
    ac97.io=audio_dma.io;
    card=(struct pci_func){.vendor=0x8086,.device=0x24d5,.dev=31,.fn=5,.irq_pin=2};
    for(unsigned bank=0;bank<2;bank++) {
        card.irq_line=bank ? 11 : 5; second.cfg[0x60/4]=card.irq_line<<8;
        for(unsigned value=0;value<256;value++) {
            qualification_elcr[bank]=value;
            CHECK(routed(&card)==(value!=255 && !!(value&(1u<<(card.irq_line%8)))));
        }
    }
    g_boot.flags=saved_flags; qualification_elcr[0]=qualification_elcr[1]=0;
    second_pci_count=0; dma_selected=false; memset(&ac97,0,sizeof(ac97));
    puts("fx-audioroute ELCR: both banks/all byte values, AMD four routers/all pins/links/IRQs, floating bus refusal PASS");
}
static void test_d30_routes(void)
{
    static const struct {unsigned audio, bridge;} pairs[]={
        {0x266e,0x2640},{0x266e,0x2641},{0x266e,0x2642},
        {0x27de,0x27b0},{0x27de,0x27b8},{0x27de,0x27b9},{0x27de,0x27bd},{0x2698,0x2670}};
    for(unsigned i=0;i<ARRAY_SIZE(pairs);i++) {
        second_setup(AUDIO_VIA8233,0x60); ac97.io=audio_dma.io;
        second_pci_count=1;
        second_pci[0]=(struct pci_func){.vendor=0x8086,.device=pairs[i].bridge,.dev=31,.class_code=6,.subclass=1};
        struct pci_func card={.vendor=0x8086,.device=pairs[i].audio,.dev=30,.fn=2,.irq_line=11};
        second.cfg[0xf0/4]=0xfe000001;
        routing_mmio=true; routing_map_failure=false; qualification_elcr[1]=8;
        for(unsigned pin=1;pin<=4;pin++) for(unsigned pirq=0;pirq<8;pirq++) {
            card.irq_pin=pin; second_claim_next=12;
            routing_registers[0x104/4]=pin<<8;
            routing_registers[0x140/4]=pirq<<((pin-1)*4+16);
            second.cfg[0x60/4]=second.cfg[0x68/4]=0x80808080u;
            unsigned reg=pirq<4 ? 0x60+pirq : 0x68+pirq-4;
            second.cfg[reg/4]=(0x80808080u & ~(255u<<((reg&3)*8))) | 11u<<((reg&3)*8);
            unsigned maps=routing_maps, revokes=routing_revokes;
            CHECK(routed(&card) && routing_maps==maps+1 && routing_revokes==revokes+1);
            CHECK(audio_resources[12].state==RS_RELEASED);
            second_claim_next=12; second.cfg[reg/4]|=0x80u<<((reg&3)*8); CHECK(!routed(&card));
        }
        card.irq_pin=1; routing_registers[0x104/4]=0x100; routing_registers[0x140/4]=0;
        second.cfg[0x60/4]=11;
        second_claim_next=12; routing_map_failure=true; CHECK(!routed(&card)); routing_map_failure=false;
        second_claim_next=12; routing_registers[0x140/4]=8u<<16; CHECK(!routed(&card));
        second_claim_next=12; routing_registers[0x140/4]=0; routing_registers[0x104/4]=0x200; CHECK(!routed(&card));
        second_claim_next=12; routing_registers[0x104/4]=0x100; qualification_elcr[1]=0; CHECK(!routed(&card));
        qualification_elcr[1]=8;
        second_claim_next=12; second.cfg[0xf0/4]=0xfe000000; CHECK(!routed(&card));
        second.cfg[0xf0/4]=UINT32_MAX; CHECK(!routed(&card));
        second.cfg[0xf0/4]=1; CHECK(!routed(&card));
        second.cfg[0xf0/4]=0x100001; CHECK(!routed(&card)); /* WB RAM alias */
        second.cfg[0xf0/4]=0xfe000003; CHECK(!routed(&card));
        second.cfg[0xf0/4]=0xfe000001;
        card.fn=5; CHECK(!routed(&card)); card.fn=2;
        card.bus=1; CHECK(!routed(&card)); card.bus=0;
        second_claim_failure=12; CHECK(!routed(&card)); second_claim_failure=-1;
        second_pci[0].device=0x24d0; card.dev=31; card.fn=5; card.irq_pin=2;
        second.cfg[0x60/4]=11u<<8; CHECK(!routed(&card)); /* wrong chipset cannot use old topology */
        routing_mmio=false;
    }
    second_setup(AUDIO_VIA8233,0x60); ac97.io=audio_dma.io;
    second_pci_count=1; second_pci[0]=(struct pci_func){.vendor=0x8086,.device=0x25a1,.dev=31,.class_code=6,.subclass=1};
    struct pci_func card={.vendor=0x8086,.device=0x25a6,.dev=31,.fn=5,.irq_pin=2,.irq_line=11};
    second.cfg[0x60/4]=11u<<8; CHECK(routed(&card));
    card.dev=30; card.fn=2; CHECK(!routed(&card));
    qualification_elcr[1]=0; second_pci_count=0; dma_selected=false;
    memset(&ac97,0,sizeof(ac97));
    puts("fx-audioroute ICH6/7/ESB2: D30IP/D30IR all pins/PIRQs, RCBA/claim/map/ELCR failures; 6300ESB D31:F5 PASS");
}
static void test_440mx_playback_cache(void)
{
    unsigned before=pages_used;
    for(unsigned fail=0;fail<=9;fail++) {
        hardware_setup(&ac97); ac97.pci.vendor=0x8086; ac97.pci.device=0x7195;
        for(unsigned i=0;i<12;i++) ac97.claims[i]=-1;
        audio.commitment_pages=0; audio.quarantined=false;
        unsigned set=cache_set_calls, restored=cache_restore_calls;
        for(unsigned i=0;i<fail;i++) CHECK(!ac97_allocate_page(&ac97,i));
        CHECK(cache_count==fail && ac97.uncached_pages==(1u<<fail)-1);
        ac97_shutdown();
        CHECK(!ac97.quarantine && !cache_count && pages_used==before && !audio.commitment_pages);
        CHECK(cache_set_calls==set+fail && cache_restore_calls==restored+fail);
    }
    for(unsigned fail=0;fail<9;fail++) {
        hardware_setup(&ac97); ac97.pci.vendor=0x8086; ac97.pci.device=0x7195;
        for(unsigned i=0;i<12;i++) ac97.claims[i]=-1;
        audio.commitment_pages=0; audio.quarantined=false;
        cache_set_failure=fail;
        for(unsigned i=0;i<fail;i++) CHECK(!ac97_allocate_page(&ac97,i));
        CHECK(ac97_allocate_page(&ac97,fail)==-ENOMEM);
        cache_set_failure=-1; ac97_shutdown();
        CHECK(!ac97.quarantine && !cache_count && pages_used==before && !audio.commitment_pages);
    }
    hardware_setup(&ac97); ac97.pci.vendor=0x8086; ac97.pci.device=0x7195;
    for(unsigned i=0;i<12;i++) ac97.claims[i]=-1;
    CHECK(!ac97_allocate_page(&ac97,0));
    cache_restore_failure=true; ac97_shutdown();
    CHECK(ac97.quarantine && ac97.uncached_pages==1 && cache_count==1 && pages_used==before+1);
    /* External reset of the fixture only; production exposes no recovery. */
    cache_restore_failure=false; CHECK(!vmm_dma_uncached(ac97.bdl_phys,1,false)); pmm_free(ac97.bdl_phys);
    audio.commitment_pages=0; audio.quarantined=false; memset(&ac97,0,sizeof(ac97));
    puts("fx-audioroute 440MX playback: every partial allocation, UC restore/free and restoration-failure retention PASS");
}
