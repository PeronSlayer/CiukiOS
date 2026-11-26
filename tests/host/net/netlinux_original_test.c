#include "netlinux_model.inc"
static unsigned mapped(void)
{unsigned count=0;for(unsigned i=0;i<NLC_DMA_MAPS;i++)count+=context.core.maps[i].active;return count;}
static void sis_tests(unsigned id)
{
    init();const struct pci_driver *driver=nlc_sis900_driver();
    T(driver->id_table[0].vendor==0x1039 && driver->id_table[0].device==0x0900);
    context.pci.device=device.pci.device=(u16)driver->id_table[id].device;
    T(!driver->probe(&context.pci,&driver->id_table[id]));
    struct net_device *n=context.netdev;T(n && n->registered && !context.core.fault);
    T(!memcmp(n->dev_addr,"\x52\x54\x00\x12\x34\x56",6));
    T(!n->netdev_ops->ndo_open(n));n->running=true;
    T(context.interrupt && mapped()==8 && !context.core.fault);
    u32 rx=get(model.registers+0x30,4),tx=get(model.registers+0x20,4);
    for(unsigned i=0;i<8;i++) {
        struct descriptor *r=bus_pointer(rx+i*sizeof(*r),sizeof(*r));
        T(r->link==rx+((i+1)%8)*sizeof(*r));T(r->status==1536);
        T(r->buffer>=device.dma_phys+4096 && r->buffer+1536<=device.dma_phys+sizeof(dma));
    }
    for(unsigned i=0;i<4;i++) {
        struct descriptor *t=bus_pointer(tx+i*sizeof(*t),sizeof(*t));
        T(t->link==tx+((i+1)%4)*sizeof(*t));T(!t->status);
    }
    uint8_t frame[60];for(unsigned i=0;i<sizeof(frame);i++)frame[i]=(uint8_t)i;
    for(unsigned repeat=0;repeat<32;repeat++) {
        struct sk_buff *s=nlc_linux_alloc_skb(n,60);T(s!=0);
        memcpy(nlc_linux_skb_put(s,60),frame,60);
        T(n->netdev_ops->ndo_start_xmit(s,n)==NETDEV_TX_OK);
        T(context.interrupt(11,context.irq_cookie)==IRQ_HANDLED);
        T(n->stats.tx_packets==repeat+1 && mapped()==8);
        T(!memcmp(model.frame,frame,60));
        struct descriptor *r=bus_pointer(rx+(repeat%8)*sizeof(*r),sizeof(*r));
        memcpy(bus_pointer(r->buffer,64),frame,60);r->status=0x88000040;model.status|=1;
        T(context.interrupt(11,context.irq_cookie)==IRQ_HANDLED);
        uint8_t output[1514];T(nlc_rx_copy(&context.core,output,sizeof(output))==60);
        T(!memcmp(frame,output,60));T(mapped()==8 && !context.core.fault);
    }
    /* Link transitions run the original timer and its MDIO transactions. */
    model.phy[1][1]&=~4u;model.now+=1000;
    T(nlc_dispatch(&context.core,model.now,16)==1);T(!n->carrier);
    model.phy[1][1]|=4;model.now+=5000; /* original SiS timer's next_tick */
    T(nlc_dispatch(&context.core,model.now,16)==1);T(n->carrier);
    T(!driver->driver.pm->suspend(&context.pci.dev));
    T(n->detached && n->queue_stopped && !(get(model.registers,4)&5));
    T(!mapped() && !context.interrupt);
    T(!driver->driver.pm->resume(&context.pci.dev));
    T(!n->detached && !n->queue_stopped && mapped()==8 && context.interrupt);
    T(!n->netdev_ops->ndo_stop(n));n->running=false;
    T(!mapped());driver->remove(&context.pci);
    T(!context.netdev && !context.core.fault);
    nlc_linux_release(&context);T(!allocations);nlc_linux_leave(&context);
}
static int mii_read_fixture(struct net_device *n,int phy,int reg)
{(void)n;T(phy>=0 && phy<32 && reg>=0 && reg<32);return model.phy[phy][reg];}
static void mii_write_fixture(struct net_device *n,int phy,int reg,int value)
{(void)n;T(phy>=0 && phy<32 && reg>=0 && reg<32);model.phy[phy][reg]=(u16)value;}
static int napi_fixture(struct napi_struct *n,int budget)
{T(budget==2);T(napi_complete_done(n,1));return 1;}
static void service_tests(void)
{
    init();T(nlc_linux_enter(&context)==-EBUSY);
    struct net_device n={.context=&context};
    struct mii_if_info mii={.dev=&n,.phy_id=1,.mdio_read=mii_read_fixture,.mdio_write=mii_write_fixture};
    T(nlc_linux_mii_link(&mii));model.phy[1][0]|=BMCR_ANRESTART;
    T(!nlc_linux_mii_link(&mii));model.phy[1][0]&=~BMCR_ANRESTART;
    model.phy[1][1]&=~BMSR_ANEGCOMPLETE;T(!nlc_linux_mii_link(&mii));
    model.phy[1][1]|=BMSR_ANEGCOMPLETE;T(nlc_linux_mii_link(&mii));
    T(!nlc_linux_mii_restart(&mii));T(model.phy[1][0]&BMCR_ANRESTART);
    struct napi_struct *napi=nlc_linux_alloc(sizeof(*napi),true);T(napi!=0);
    netif_napi_add(&n,napi,napi_fixture);T(napi->core.owner==&context.core);
    napi_enable(napi);T(napi_schedule_prep(napi));__napi_schedule(napi);
    T(!napi_schedule(napi));T(nlc_napi_poll(&napi->core,2)==1);T(!napi->core.scheduled);
    napi_disable(napi);nlc_linux_free(napi);
    for(unsigned i=0;i<NLC_CALLBACKS;i++)T(!context.core.napi[i]);
    struct net_device apc={.context=&context};
    inventory_count=1;inventory[0]=(struct pci_func){.vendor=0x1039,.device=8,.dev=1};
    bridge_config[0x48]=0x61;
    T(nlc_linux_sis_apc(&context.pci,&apc)==1);T(bridge_config[0x48]==0x61);
    T(!memcmp(apc.dev_addr,"\x52\x54\x00\x12\x34\x56",6));
    inventory[0].device=0x18;bridge_config[0x48]=0x21;
    T(nlc_linux_sis_apc(&context.pci,&apc)==1);T(bridge_config[0x48]==0x21);
    T(!context.auxiliary_used[0] && !context.auxiliary_used[1]);inventory_count=0;
    T(!context.core.fault && !allocations);nlc_linux_release(&context);nlc_linux_leave(&context);
    init();put(model.config+4,0,2);const struct pci_driver *driver=nlc_sis900_driver();
    T(driver->probe(&context.pci,&driver->id_table[0])==-EIO);
    T(!allocations && !context.netdev);nlc_linux_release(&context);nlc_linux_leave(&context);
}
static const u32 *firmware_words;
static size_t firmware_size;
static unsigned firmware_releases,firmware_loads,firmware_delay,writes;
static int firmware_result;
static int load_fw(void *cookie,const char *name,const u8 **data,size_t *size,void **handle)
{T(cookie==&model);T(!strncmp(name,"rtl_nic/",8));firmware_loads++;*data=(const u8 *)firmware_words;*size=firmware_size;*handle=&writes;return firmware_result;}
static void release_fw(void *cookie,void *handle)
{T(cookie==&model && handle==&writes);firmware_releases++;}
static int phy_read_fw(struct rtl8169_private *tp,int reg)
{(void)tp;T(reg==2);return 0x10;}
static void phy_write_fw(struct rtl8169_private *tp,int reg,int value)
{(void)tp;T(reg==3 && value==0x11);writes++;}
static void firmware_tests(void)
{
    init();context.firmware.load=load_fw;context.firmware.release=release_fw;context.firmware.cookie=&model;
    struct rtl_fw fw={.dev=&context.pci.dev,.fw_name="rtl_nic/rtl8168d-1.fw",
        .phy_read=phy_read_fw,.phy_write=phy_write_fw};
    static const u32 words[]={0x00020000,0x10000001,0xc0030000,0xe0000002};
    firmware_words=words;firmware_size=sizeof(words);
    T(!rtl_fw_request_firmware(&fw));T(fw.phy_action.size==4);
    firmware_delay=(unsigned)model.now;rtl_fw_write_firmware(0,&fw);
    T(writes==1 && model.now==firmware_delay+2);rtl_fw_release_firmware(&fw);
    T(firmware_releases==1 && !allocations);
    static const u32 invalid[]={0xf0000001};firmware_words=invalid;firmware_size=sizeof(invalid);
    T(rtl_fw_request_firmware(&fw)==-EINVAL);T(firmware_releases==2 && !allocations);
    firmware_size=3;T(rtl_fw_request_firmware(&fw)==-EINVAL);T(firmware_releases==3 && !allocations);
    firmware_size=sizeof(words);firmware_result=-ENOENT;
    T(rtl_fw_request_firmware(&fw)==-ENOENT);T(firmware_releases==3 && !allocations);
    fw.fw_name="rtl_nic/../bad.fw";unsigned loads=firmware_loads;
    T(rtl_fw_request_firmware(&fw)==-EINVAL);T(firmware_loads==loads && !allocations);
    fw.fw_name="rtl_nic/rtl8168d-1.fw";firmware_result=0;firmware_words=words;
    T(!rtl_fw_request_firmware(&fw));T(allocations==1);
    T(!context.core.fault);nlc_linux_release(&context);
    T(!allocations && firmware_releases==4);nlc_linux_leave(&context);
}
#include "netlinux_forcedeth_test.inc"
#include "netlinux_phy_test.inc"
#include "netlinux_realtek_test.inc"
#include "netlinux_file_test.inc"
#include "netlinux_services_test.inc"
#include "netlinux_phy_lifecycle_test.inc"
#include "netlinux_native_test.inc"
#include "netlinux_remaining_test.inc"
#include "netlinux_skge_test.inc"
#include "netlinux_sky2_test.inc"
#include "netlinux_velocity_test.inc"
#include "netlinux_b44_test.inc"

#include "netlinux_3c509_test.inc"
#include "netlinux_ne_isa_test.inc"
int main(void)
{static const unsigned ids[]={0x01c3,0x0066,0x00d6,0x0086,0x008c,0x00e6,0x00df,0x0056,0x0057,0x0037,0x0038};
for(unsigned i=0;i<ARRAY_SIZE(ids);i++)forcedeth_tests(ids[i]);static const unsigned xids[]={0,0x008,0x040,0x100,0x180,0x980,0x300};
for(unsigned i=0;i<ARRAY_SIZE(xids);i++)realtek_tests(xids[i]);for(unsigned i=0;i<ARRAY_SIZE(ids);i++)native_traffic_tests(1,ids[i]);
for(unsigned i=0;i<ARRAY_SIZE(xids);i++)native_traffic_tests(2,xids[i]);
native_tbi=true;native_traffic_tests(2,0);native_tbi=false;
native_phy_id=0x001cc800;native_traffic_tests(2,0x008);
native_phy_id=0x12345678;native_traffic_tests(2,0);native_phy_id=0x001cc912;
native_traffic_tests(0,0x900);native_traffic_tests(0,0x7016);
for(unsigned family=0;family<3;family++)for(unsigned kind=0;kind<6;kind++)native_fault_tests(family,kind);
context_task_tests();native_admission_tests();native_statistics_tests();native_spin_scope_test();native_tally_test();
for(unsigned family=0;family<3;family++)native_bad_frame_test(family);
for(unsigned family=0;family<3;family++)native_ring_register_tests(family);
for(unsigned family=0;family<3;family++)native_link_tests(family);
native_scd_vlan_test();native_cold_init_tests();
phy_tests();sis_tests(0);sis_tests(1);service_tests();firmware_tests();file_tests();services_round2_tests();shared_hardware_service_tests();phy_lifecycle_tests();
for(unsigned family=0;family<3;family++)more_tests(family);
for(more_variant=1;more_variant<=2;more_variant++) {more_tests(1);more_tests(2);}more_variant=0;
velocity_tests();
bcm_tests(0x4401,3,false);bcm_tests(0x4402,7,false);bcm_tests(0x170c,7,true);
for(unsigned kind=0;kind<7;kind++)bcm_fault_tests(kind);
bcm_bad_receive_tests();bcm_probe_rejection_tests();
mv_tests(CHIP_ID_YUKON,1,false);mv_tests(CHIP_ID_YUKON_LITE,2,false);mv_tests(CHIP_ID_YUKON_LP,1,true);
for(unsigned kind=0;kind<5;kind++)mv_fault_tests(kind);
sy_tests(0xb3,1,true);sy_tests(0xb6,2,false);sy_tests(0xb5,1,false);
for(unsigned kind=0;kind<10;kind++)sy_fault_tests(kind);
sy_unowned_status_test();
el_tests();ni_tests();
for(unsigned family=0;family<3;family++)for(unsigned kind=0;kind<3;kind++)more_fault_tests(family,kind);
for(unsigned kind=0;kind<3;kind++)velocity_fault_tests(kind);
printf("netlinux original units: %u checks passed\n",checks);return 0;}
