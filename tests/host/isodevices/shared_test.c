/* One production registry/dispatcher and four real registered device handlers.
 * Fixture modules retain separate hardware/RAM models, not synthetic ISRs. */
#define CIUKI_ISO_ROUTING
#define main common_fixture_main
#include "../kernel_sync_test.c"
#undef main
#include "device_fixture.h"
static uint8_t iso_bios[65536],iso_bda[256],iso_cfg[32][8][256],iso_elcr[2];
static uint32_t iso_selector;
static unsigned iso_line_writes;
uint32_t iso_route_irq_save(void) {return irq_save();}
void iso_route_irq_restore(uint32_t f) {irq_restore(f);}
void *iso_route_memory(uint32_t p) {CHECK(p==0xf0000 || p==0x400);return p==0xf0000?(void *)iso_bios:(void *)iso_bda;}
uint32_t iso_pci_read(uint16_t p,unsigned width)
{
    if(p==0xcf8)return iso_selector;
    if(p==0x4d0 || p==0x4d1)return iso_elcr[p-0x4d0];
    if(p>=0xcfc && p<=0xcff) {
        if((iso_selector>>16&255)!=0)return UINT32_MAX;
        uint8_t *at=iso_cfg[iso_selector>>11&31][iso_selector>>8&7]+(iso_selector&0xfc)+p-0xcfc;
        uint32_t v=0;memcpy(&v,at,width);return v;
    }
    return 0;
}
void iso_pci_write(uint16_t p,uint32_t v,unsigned width)
{
    if(p==0xcf8) {iso_selector=v;return;}
    if(p==0x4d0 || p==0x4d1) {iso_elcr[p-0x4d0]=v;return;}
    if(p>=0xcfc && p<=0xcff) {
        CHECK(!(iso_selector>>16&255));
        unsigned offset=(iso_selector&0xfc)+p-0xcfc;
        memcpy(iso_cfg[iso_selector>>11&31][iso_selector>>8&7]+offset,&v,width);
        if(offset==0x3c)iso_line_writes++;
    }
}
static const struct pci_func *route_empty_line(unsigned empty)
{
    g_boot.flags=0;memset(iso_cfg,255,sizeof(iso_cfg));memset(iso_bios,0,sizeof(iso_bios));
    struct pci_func router={.vendor=0x8086,.device=0x7000,.dev=1,.class_code=6,.subclass=1};
    struct pci_func nic={.vendor=0x10ec,.device=0x8139,.dev=3,.class_code=2,.command=1,.irq_pin=1,.irq_line=empty,.bar={0x1001}};
    const struct pci_func *rows[]={&router,&nic};uint32_t sizes[PCI_BAR_SLOTS]={0},barflags[PCI_BAR_SLOTS]={0};
    for(unsigned i=0;i<2;i++) {
        const struct pci_func *p=rows[i];uint8_t *c=iso_cfg[p->dev][0];memset(c,0,256);
        memcpy(c,&p->vendor,2);memcpy(c+2,&p->device,2);c[4]=p->command;c[0x3c]=p->irq_line;c[0x3d]=p->irq_pin;
        memcpy(c+0x10,p->bar,24);CHECK(registry_pci_add(p,sizes,barflags)>=0);
    }
    memset(iso_cfg[1][0]+0x60,0x80,4); /* all PIIX links disabled */
    uint8_t *t=iso_bios;memcpy(t,"$PIR",4);t[5]=1;t[6]=48;t[9]=8;
    t[12]=0x86;t[13]=0x80;t[14]=0;t[15]=0x70;
    t[32]=0;t[33]=3*8;t[34]=0x60;t[36]=8; /* INTA -> link 60h, only IRQ11 */
    for(unsigned i=0;i<48;i++)if(i!=31)t[31]-=t[i];
    iso_line_writes=0;pci_irq_init();
    const struct pci_func *r=NULL;
    for(unsigned i=0;i<pci_count();i++)if(pci_get(i)->dev==3)r=pci_get(i);
    CHECK(r && r->irq_line==11 && iso_cfg[3][0][0x3c]==11 && iso_cfg[1][0][0x60]==11);
    CHECK(iso_line_writes && (iso_elcr[1]&8) && pci_irq_routed(r));
    return r;
}
static const struct iso_device *members[4];
static unsigned source_set;
static void dispatch_sources(void)
{
    for(unsigned i=0;i<4;i++)if(source_set&(1u<<i))members[i]->raise();
    for(unsigned i=0;i<4;i++)members[i]->irq_context(true);
    fake_irq(11);
    for(unsigned i=0;i<4;i++)members[i]->irq_context(false);
}
static void deliver_sources(unsigned sources)
{
    source_set=sources;
    if(sources&1)iso_disk_read(dispatch_sources);else dispatch_sources();
    drain_work();CHECK(!masked[11]);
}
static void real_devices(unsigned empty,unsigned fault)
{
    const struct pci_func *nic=route_empty_line(empty);
    iso_net_route_with(pci_irq_routed);
    const struct iso_irq_services services={registry_claim,registry_get,registry_activate,registry_valid,
        registry_quarantine,irq_chain_add,irq_chain_remove};
    iso_usb_bind_irq(&services);
    const struct iso_device **d=members;
    d[0]=iso_disk_setup();d[1]=iso_audio_setup(0);d[2]=iso_net_setup(nic);
    int leases[3];
    for(unsigned i=0;i<3;i++) {leases[i]=irq_claim(11,d[i]->owner);CHECK(!irq_chain_add(11,d[i]->handler,d[i]->owner));}
    d[3]=iso_usb_setup(); /* usb_attach claims/registers its own real lease */
    struct irq_chain_stats s;CHECK(irq_chain_snapshot(11,&s) && s.participants==4);if(failures)exit(1);
    unsigned before=eois;
    for(unsigned sources=1;sources<16;sources++) {
        deliver_sources(sources);CHECK(eois==before+sources);
        for(unsigned i=0;i<4;i++) {if(d[i]->pending()) {fprintf(stderr,"pending owner=%s sources=%u\n",d[i]->owner,sources);exit(1);}d[i]->service();}
    }
    CHECK(registry_claim(RES_IRQ,11,12,"exclusive",false)<0);
    iso_usb_fault(fault);deliver_sources(7);
    d[3]->service();drain_work();iso_usb_fault_check(fault);
    CHECK(!masked[11] && irq_chain_snapshot(11,&s) && s.participants==3);
    /* A second completion after teardown must reach every surviving peer.
     * The failed controller's actual lease/callback must stay detached. */
    for(unsigned turn=0;turn<3;turn++) {
        deliver_sources(7);
        for(unsigned i=0;i<3;i++) {CHECK(!d[i]->pending());d[i]->service();}
        CHECK(irq_chain_snapshot(11,&s) && s.participants==3 && !s.quarantined);
    }
    for(unsigned i=0;i<3;i++) {CHECK(!irq_chain_remove(11,d[i]->handler,d[i]->owner));release_active(leases[i]);}
    for(unsigned i=0;i<4;i++)d[i]->finish();
    if(failures)exit(1);
    printf("PASS fx-isodevices BIOS IRQ=%u -> production PIRQ/config/registry -> RTL8139 attach/IRQ; active ATA DMA reads and ICH/RTL8139/UHCI share IRQ11, 15 source sets, USB fault=%u production containment/teardown preserves peers\n",empty,fault);
}
int main(int argc,char **argv)
{
    setvbuf(stdout,NULL,_IOLBF,0);g_cpu_tsc=true;g_tsc_per_ms=1000;irq_clock_model=true;
    CHECK(argc==3);memset(masked,true,sizeof(masked));
    for(unsigned i=0;i<4;i++)tasks[i]=(struct task){.id=i+1,.generation=1,.state=T_RUNNING};
    current(0);registry_init();CHECK(!kwork_init());real_devices((unsigned)atoi(argv[1]),(unsigned)atoi(argv[2]));
    return failures?1:0;
}
