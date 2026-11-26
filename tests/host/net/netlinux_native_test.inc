/* Exercise the native callbacks with original Linux translation units.
 * Independent register models above supply only hardware, not driver logic.
 * SPDX-License-Identifier: GPL-2.0-only */
static unsigned native_family;
static bool native_tbi;
static u32 native_phy_id=0x001cc912;
static void native_setup(unsigned family,unsigned identity)
{
    native_family=family;init();
    if(family==1) {
        nlc_linux_release(&context);nlc_linux_leave(&context);
        memset(nf_regs,0,sizeof(nf_regs));memset(nf_phy,0,sizeof(nf_phy));
        nf_format=identity==0x01c3 || identity==0x0066 || identity==0x00d6 ? 1 :
            identity==0x0086 || identity==0x008c || identity==0x00e6 || identity==0x00df ? 2 : 3;
        nf_transfers=nf_tx_cursor=nf_rx_cursor=0;device.driver=&net_forcedeth;
        device.mmio=nf_regs;device.mmio_phys=0xf0000000;
        device.pci.vendor=0x10de;device.pci.device=(u16)identity;device.pci.command=2;
        device.io.read_mmio=nf_read;device.io.write_mmio=nf_write;put(model.config+4,6,2);
        nf_regs[0x188/4]=0x123456;nf_regs[0x184/4]=8;nf_regs[0x180/4]=15;
        nf_regs[0xa8/4]=0x00123456;nf_regs[0xac/4]=0x5254;
        nf_phy[1]=0x782c;nf_phy[2]=0x1234;nf_phy[3]=0x5678;nf_phy[4]=1;nf_phy[5]=0x5e1;
        T(!nlc_linux_init(&context,&device));T(!nlc_linux_enter(&context));
        context.port=&nlc_forcedeth_port;
    } else if(family==2) {
        nlc_linux_release(&context);nlc_linux_leave(&context);
        memset(rt_regs,0,sizeof(rt_regs));memset(rt_phy,0,sizeof(rt_phy));
        rt_page=0;rt_transfers=rt_tx_cursor=rt_rx_cursor=0;rt_hold=false;
        rt_mdio_reads=0;
        memset(rt_tally,0,sizeof(rt_tally));rt_hold_tally=false;
        device.driver=&net_r8169;device.mmio=rt_regs;device.mmio_phys=0xf0000000;
        device.io.read_mmio=rt_bus_read;device.io.write_mmio=rt_bus_write;
        device.pci.vendor=0x10ec;device.pci.device=identity==0x300 ? 0x8168 : 0x8169;device.pci.command=2;put(model.config+4,6,2);
    device.pci.bar[0]=0x1001;device.pci.bar[1]=0;device.pci.bar[2]=0;
    device.pci.bar[identity==0x300 ? 2 : 1]=0xf0000000;
        if(identity==0x300) {put(model.config+6,0x10,2);model.config[0x34]=0x40;put(model.config+0x40,0x10,2);put(model.config+0x42,1,2);put(model.config+0x50,2,2);}
    memcpy(rt_regs,"\x52\x54\x00\x12\x34\x56",6);put(rt_regs+0x40,identity<<20,4);
        rt_phy[0][0]=0x1000;rt_phy[0][1]=0x782c;
        rt_phy[0][2]=(u16)(native_phy_id>>16);rt_phy[0][3]=(u16)native_phy_id;
        rt_phy[0][4]=rt_phy[0][5]=0x5e1;
        rt_phy[5][0x12]=0x10;
        if(native_tbi) {rt_regs[0x6c]=0x80;put(rt_regs+0x64,0x02000000,4);}
        T(!nlc_linux_init(&context,&device));T(!nlc_linux_enter(&context));
        context.registers.read=rt_read;context.registers.write=rt_write;
        context.port=&nlc_r8169_port;
    } else {
        context.pci.device=device.pci.device=(u16)identity;
        context.port=&nlc_sis900_port;put(model.config+4,5,2);
    }
    device.driver_context=&context;context.native=true;
    const struct pci_driver *driver=context.port->driver();
    const struct pci_device_id *id=driver->id_table;
    while(id->vendor && (id->vendor!=device.pci.vendor || id->device!=identity) && family!=2)id++;
    if(family==2) {id=driver->id_table;while(id->vendor && id->device!=device.pci.device)id++;}
    T(id->vendor);T(!driver->probe(&context.pci,id));context.probed=true;
    memcpy(device.address,context.netdev->dev_addr,6);
    nlc_linux_leave(&context);int started=nlc_native_start(&device);
    if(started)fprintf(stderr,"native family %u identity %x start %d fault %u\n",family,identity,started,context.core.fault);
    T(!started);T(!context.core.fault);
    device.running=true;T(!nlc_native_idle(&device));
}
static u32 native_mask(void)
{return nlc_linux_read_raw(&context,context.port->mask_reg,context.port->irq_width);}
static bool native_top(void)
{
    unsigned before=allocations;u64 before_time=model.now;
    unsigned phy_reads=model.md_reads;T(!nlc_linux_active);
    u32 f=irq_save();bool result=nlc_native_interrupt(&device);irq_restore(f);
    T(allocations==before && model.now==before_time && model.md_reads==phy_reads);
    return result;
}
static void native_rx(const u8 *frame)
{
    if(native_family==1) {
        u32 *r=nf_desc(false,nf_rx_cursor);memcpy(bus_pointer(nf_buffer(r),60),frame,60);
        *nf_flags(r)=(nf_format==1?0x10000:0x20000000)|60;
        nf_rx_cursor=(nf_rx_cursor+1)%8;nf_regs[0]|=2;
    } else if(native_family==2) {
        struct rt_desc *r=bus_pointer(get(rt_regs+0xe4,4)+rt_rx_cursor*sizeof(*r),sizeof(*r));
        memcpy(bus_pointer((u32)r->bus,64),frame,60);
        r->flags=(r->flags&0x40000000)|0x30000000|64;
        rt_rx_cursor=(rt_rx_cursor+1)%8;put(rt_regs+0x3e,get(rt_regs+0x3e,2)|1,2);
    } else {
        struct descriptor *r=bus_pointer(get(model.registers+0x30,4)+device.rx_head*sizeof(*r),sizeof(*r));
        memcpy(bus_pointer(r->buffer,64),frame,60);r->status=0x88000040;model.status|=1;
        device.rx_head=(device.rx_head+1)%8;
    }
}
static void native_traffic_tests(unsigned family,unsigned identity)
{
    native_setup(family,identity);
    u8 frame[60],out[1514];memset(frame,0x42,sizeof(frame));frame[12]=8;frame[13]=0;
    for(unsigned i=0;i<32;i++) {
        T(!native_mask());nlc_native_irq_enable(&device,true);T(native_mask());
        T(!nlc_native_transmit(&device,frame,sizeof(frame)));
        T(!memcmp(model.frame,frame,sizeof(frame)));
        unsigned before=mapped();T(native_top());T(!native_mask());
        T(mapped()==before && !context.core.rx_count);
        T(!nlc_native_poll(&device,out));T(!context.core.fault);
        T(device.stats.tx_completed==i+1 && device.stats.tx_bytes==(i+1)*60);
        for(unsigned j=0;j<4;j++)T(!device.tx_used[j]);
        native_rx(frame);T(native_top());T(!context.core.rx_count);
        /* A duplicate top half observes no new cause. */
        T(!native_top());T(nlc_native_poll(&device,out)==60);T(!memcmp(out,frame,60));
        T(!nlc_native_poll(&device,out));T(!native_mask());
    }
    T(!nlc_native_promiscuous(&device,true));T(context.netdev->flags&IFF_PROMISC);
    T(!nlc_native_promiscuous(&device,false));T(!(context.netdev->flags&IFF_PROMISC));
    /* A missing IRQ must not strand either original completion path. */
    T(!nlc_native_transmit(&device,frame,60));native_rx(frame);
    T(nlc_native_poll(&device,out)==60);T(!memcmp(out,frame,60));
    T(device.stats.tx_completed==33);
    /* Raw acknowledgement must outlive service admission and ndo_stop.
     * Neither closing nor opened may suppress the attached member's ack. */
    for(unsigned state=0;state<2;state++) {
        nlc_native_irq_enable(&device,true);native_rx(frame);
        context.closing=state==0;context.opened=state==0;
        device.irq_attached=false;T(!native_top());
        device.irq_attached=true;
        T(native_top() && !native_top() && !native_mask());
        context.closing=false;context.opened=true;device.irq_attached=false;
        T(nlc_native_poll(&device,out)==60);T(!memcmp(out,frame,60));
    }
    /* Queued RX must not survive a power-style close/reopen. */
    native_rx(frame);T(native_top());
    T(!nlc_native_stop(&device));T(!device.driver_context && !allocations && !mapped());
    T(nlc_native_idle(&device));T(!nlc_linux_active);
    if(native_tbi)T(!rt_mdio_reads);
}
/* Fault fixtures repair only the modeled device after asserting retention.
 * Runtime has no API to clear these faults; netif quarantines the arena. */
static void native_fault_tests(unsigned family,unsigned kind)
{
    native_setup(family,family==1 ? 0x0056 : family==2 ? 0x008 : 0x900);
    u8 out[1514],frame[60];memset(frame,0x42,sizeof(frame));frame[12]=8;frame[13]=0;
    u32 *word=0,saved=0;
    if(kind<3) {
        if(family==1) {
            u32 *r=nf_desc(false,0);
            word=kind==0 ? &r[1] : kind==1 ? &r[0] : nf_flags(r);
            saved=*word;*word=kind==0 ? saved+16 : kind==1 ? 1 : 0x20000000|2049;
        } else if(family==2) {
            struct rt_desc *r=bus_pointer(get(rt_regs+0xe4,4),sizeof(*r));
            word=kind==0 ? (u32 *)&r->bus : kind==1 ? &r->vlan : &r->flags;
            saved=*word;*word=kind==0 ? saved+16 : kind==1 ? 0x40000000 : 0x30000000|3;
        } else {
            struct descriptor *r=bus_pointer(get(model.registers+0x30,4),sizeof(*r));
            word=kind==0 ? &r->buffer : kind==1 ? &r->link : &r->status;
            saved=*word;*word=kind==0 ? saved+16 : kind==1 ? 1 : 0x88000003;
        }
        unsigned maps=mapped(),records=allocations;
        T(nlc_native_poll(&device,out)==-EIO);
        T(context.core.fault && device.fault_pending && mapped()==maps && allocations==records);
        T(nlc_native_stop(&device)==-EIO);T(mapped()==maps && allocations==records);
        *word=saved;
    } else if(kind==3) {
        /* A stuck engine/reset does not authorize retiring even RX buffers. */
        if(family==1)nf_regs[0x88/4]=1;
        else if(family==2)rt_hold_reset=true;
        else model.hold_stop=true;
        unsigned maps=mapped(),records=allocations;u64 begin=model.now;
        T(nlc_native_stop(&device)==-EIO);
        T(context.core.fault && device.fault_pending && context.opened);
        T(mapped()==maps && allocations==records && model.now-begin<2000);
        if(family==1)nf_regs[0x88/4]=0;
        else if(family==2)rt_hold_reset=false;
        else model.hold_stop=false;
    } else if(kind==4) {
        /* All-ones status latches a fault in the bounded top half. */
        if(family==1)nf_regs[0]=UINT32_MAX;
        else if(family==2)put(rt_regs+0x3e,0xffff,2);
        else model.status=UINT32_MAX;
        unsigned maps=mapped();T(native_top());T(context.core.fault && device.fault_pending);
        T(!native_mask() && mapped()==maps);
        if(family==1)nf_regs[0]=0;
        else if(family==2)put(rt_regs+0x3e,0,2);
        else model.status=0;
    } else {
        /* The oldest submitted frame retains its own deadline even if later
         * frames were accepted. A successful register write is not progress. */
        if(family==1)nf_regs[0x84/4]=0;
        else if(family==2)rt_hold=true;
        else model.hold_tx=true;
        T(!nlc_native_transmit(&device,frame,60));
        model.now+=500;int second=nlc_native_transmit(&device,frame,60);
        if(family)T(!second);else T(second==-EBUSY);
        model.now+=501;
        unsigned epoch=device.bridge_epoch;
        T(!nlc_native_poll(&device,out));
        T(context.recovery_used && !context.core.fault && !context.closing);
        T(device.bridge_epoch==epoch+1 && !context.core.rx_count && !device.queue_count);
        for(unsigned i=0;i<4;i++)T(!context.native_tx[i]);
        /* No repeated recovery loop: a second stalled submission faults. */
        if(family==1)nf_regs[0x84/4]=0;
        T(!nlc_native_transmit(&device,frame,60));
        unsigned maps=mapped(),records=allocations;model.now+=1001;
        T(nlc_native_poll(&device,out)==-EIO);
        T(context.core.fault && mapped()==maps && allocations==records);
        if(family==2)rt_hold=false;
        if(!family)model.hold_tx=false;
    }
    context.core.fault=false;device.fault_pending=false;
    T(!nlc_native_stop(&device));T(!allocations && !mapped() && !device.driver_context);
}
static void context_task_tests(void)
{
    init();static struct nlc_linux other,third;static struct netif second,third_device;
    second=device;third_device=device;
    T(!nlc_linux_init(&other,&second));T(!nlc_linux_init(&third,&third_device));
    g_current=(void *)1;T(!nlc_linux_active);T(!nlc_linux_enter(&other));T(nlc_linux_active==&other);
    g_current=0;T(nlc_linux_active==&context);T(nlc_linux_enter(&other)==-EBUSY);
    g_current=(void *)2;T(!nlc_linux_active);T(nlc_linux_enter(&third)==-EBUSY);
    g_current=(void *)1;T(nlc_linux_active==&other);nlc_linux_release(&other);nlc_linux_leave(&other);
    g_current=0;T(nlc_linux_active==&context);nlc_linux_release(&context);nlc_linux_leave(&context);
    T(!nlc_linux_active && !allocations);
}
#include <netlinux_xid_oracle.h>
static void native_admission_tests(void)
{
    for(unsigned i=0;i<4096;i++) {
        T(nlc_r8169_identify(i<<20)==xid_expected[i]);
        T(nlc_r8169_identify((i<<20)|0xfffff)==xid_expected[i]);
    }
    /* Unknown and every active later donor XID are refused before reset,
     * MDIO or descriptor publication, including shared early PCI aliases. */
    static const u16 later[]={0x64a,0x649,0x641,0x609,0x54b,0x54a,0x502,0x541,0x6c0,
        0x5c8,0x509,0x4c0,0x488,0x481,0x480,0x2c8,0x2c1,0x2c0,0x281,0x280,
        0x28a,0x28b,0x3c9,0x3c8,0x3c0,0x3c2,0x3c3,0x3c1,0x3c4,0x3c5,
        0x448,0x440,0x409,0x408,0x349,0x249,0x348,0x248,0x240,0x340,0x777};
    for(unsigned i=0;i<ARRAY_SIZE(later);i++) {
        T(!nlc_r8169_identify((u32)later[i]<<20));
        init();nlc_linux_release(&context);nlc_linux_leave(&context);
        memset(rt_regs,0,sizeof(rt_regs));rt_mdio_reads=0;
        device.driver=&net_r8169;device.mmio=rt_regs;device.mmio_phys=0xf0000000;
        device.pci.vendor=0x10ec;device.pci.device=0x8169;device.pci.command=2;put(model.config+4,2,2);
        put(rt_regs+0x40,(u32)later[i]<<20,4);
        T(!nlc_linux_init(&context,&device));T(!nlc_linux_enter(&context));
        context.registers.read=rt_read;context.registers.write=rt_write;
        const struct pci_driver *driver=nlc_r8169_driver();
        const struct pci_device_id *id=driver->id_table;
        while(id->vendor && id->device!=0x8169)id++;
        T(driver->probe(&context.pci,id)==-ENODEV);
        T(!rt_mdio_reads && !get(rt_regs+0x37,1) && !get(rt_regs+0xe4,4) && !get(rt_regs+0x20,4));
        T(!mapped() && !context.core.fault);
        nlc_linux_release(&context);T(!allocations);nlc_linux_leave(&context);
    }
}
static void native_statistics_tests(void)
{
    native_setup(1,0x0056);u8 out[1514],frame[60];memset(frame,0x42,sizeof(frame));
    /* Clear-on-read registers can disagree while the MAC is updating them.
     * A temporarily negative alignment-minus-extra count never wraps. */
    nf_regs[0x2a8/4]=1;T(!nlc_native_poll(&device,out));T(!device.stats.rx_errors);
    nf_regs[0x2c0/4]=3;T(!nlc_native_poll(&device,out));T(device.stats.rx_errors==2);
    nf_regs[0x2a8/4]=3;T(!nlc_native_poll(&device,out));T(device.stats.rx_errors==2);
    nf_regs[0x2c0/4]=4;T(!nlc_native_poll(&device,out));T(device.stats.rx_errors==3);
    T(!nlc_native_transmit(&device,frame,60));
    *nf_flags(nf_desc(true,0))|=0x40000000;
    nf_regs[0x290/4]=1;
    T(!nlc_native_promiscuous(&device,true));T(!nlc_native_promiscuous(&device,false));
    T(context.software_tx_errors[0]==1);
    T(!nlc_native_poll(&device,out));T(device.stats.tx_errors==1 && !device.stats.tx_completed);
    T(!nlc_native_poll(&device,out));T(device.stats.tx_errors==1);
    T(!nlc_native_stop(&device));T(!allocations);
    /* First-generation parts have no HW statistics. Descriptor errors must
     * still be visible and must not be counted once per guard invocation. */
    native_setup(1,0x01c3);T(!nlc_native_transmit(&device,frame,60));
    *nf_flags(nf_desc(true,0))|=0x40000000;
    T(!nlc_native_promiscuous(&device,true));T(!nlc_native_promiscuous(&device,false));
    T(!nlc_native_poll(&device,out));T(device.stats.tx_errors==1 && !device.stats.tx_completed);
    nf_regs[0x84/4]=0;T(!nlc_native_transmit(&device,frame,60));model.now+=1001;
    T(!nlc_native_poll(&device,out));T(context.recovery_used && device.stats.tx_errors==2);
    T(!nlc_native_poll(&device,out));T(device.stats.tx_errors==2);
    T(!nlc_native_stop(&device));T(!allocations && !mapped());
}
static void native_spin_scope_test(void)
{
    init();context.native=true;spinlock_t lock={0};unsigned long saved;
    spin_lock_irqsave(&lock,saved);T(flags==0x200 && context.lock_depth==1);
    spin_lock_irq(&lock);T(flags==0x200 && context.lock_depth==2);
    spin_unlock_irq(&lock);spin_unlock_irqrestore(&lock,saved);
    T(flags==0x200 && !context.lock_depth && !context.core.fault);
    nlc_linux_release(&context);nlc_linux_leave(&context);T(!allocations);
}
static void native_ring_register_tests(unsigned family)
{
    native_setup(family,family==1 ? 0x0056 : family==2 ? 0x008 : 0x900);
    u8 out[1514];unsigned reg=family==1 ? 0x104 : family==2 ? 0xe4 : 0x30;
    u32 original=nlc_linux_read_raw(&context,reg,4);
    unsigned maps=mapped(),records=allocations;
    nlc_linux_write_raw(&context,reg,original+1,4);
    T(nlc_native_poll(&device,out)==-EIO);
    T(context.core.fault && mapped()==maps && allocations==records);
    nlc_linux_write_raw(&context,reg,original,4);
    context.core.fault=false;device.fault_pending=false;
    T(!nlc_native_stop(&device));T(!allocations);
}
static void native_scd_vlan_test(void)
{
    native_setup(2,0x180);u8 frame[60],out[1514];memset(frame,0x42,sizeof(frame));
    native_rx(frame);
    struct rt_desc *r=bus_pointer(get(rt_regs+0xe4,4),sizeof(*r));r->vlan=0x10000|0x1234;
    T(native_top());T(!nlc_native_poll(&device,out));
    T(!context.core.fault && !context.core.rx_count && device.stats.rx_dropped==1);
    T(!nlc_native_stop(&device));T(!allocations && !mapped());
}
static void native_cold_init_tests(void)
{
    for(unsigned family=0;family<2;family++) {
        native_setup(family,family ? 0x0056 : 0x900);
        T(!nlc_native_stop(&device));T(!device.driver_context && !allocations);
        nlc_native_firmware_bind((struct vfs *)&model);
        T(!nlc_native_init(&device));
        struct nlc_linux *c=device.driver_context;T(c && c->record_owned && c->probed && !c->opened);
        T(c->firmware_vfs==(struct vfs *)&model);
        T(!nlc_native_start(&device));T(c->opened);
        T(!nlc_native_stop(&device));T(!device.driver_context && !allocations);
    }
    nlc_native_firmware_bind(0);
}
static void native_link_tests(unsigned family)
{
    native_setup(family,family==1 ? 0x0056 : family==2 ? 0x008 : 0x900);
    u16 *phy=family==1 ? nf_phy : family==2 ? rt_phy[0] : model.phy[1];
    T(nlc_native_link(&device)==NET_LINK_UP);T(device.speed && device.duplex);
    phy[0]|=BMCR_ANRESTART;
    T(nlc_native_link(&device)==NET_LINK_DOWN);T(!device.speed && !device.duplex && !context.core.fault);
    phy[0]&=~BMCR_ANRESTART;phy[1]&=~BMSR_ANEGCOMPLETE;
    T(nlc_native_link(&device)==NET_LINK_DOWN);T(!device.speed && !device.duplex && !context.core.fault);
    phy[1]|=BMSR_ANEGCOMPLETE;
    T(nlc_native_link(&device)==NET_LINK_UP);T(device.speed && device.duplex);
    u16 saved=phy[1];phy[1]=0xffff;
    T(nlc_native_link(&device)==NET_LINK_UNKNOWN);T(context.core.fault && device.fault_pending);
    phy[1]=saved;context.core.fault=false;device.fault_pending=false;
    if(context.netdev->phydev)context.netdev->phydev->error=0;
    T(!nlc_native_stop(&device));T(!allocations && !mapped());
}
static void native_tally_test(void)
{
    native_setup(2,0x008);T(!nlc_native_stop(&device));
    u64 tx=UINT64_MAX-1;u32 collisions=UINT32_MAX-1;u16 short_counter=0xfffe;
    memcpy(rt_tally+16,&tx,8);memcpy(rt_tally+36,&collisions,4);
    memcpy(rt_tally+28,&short_counter,2);memcpy(rt_tally+60,&short_counter,2);
    T(!nlc_native_init(&device));T(!nlc_native_start(&device));
    struct nlc_linux *c=device.driver_context;u8 out[1514];
    tx=3;collisions=3;short_counter=3;
    memcpy(rt_tally+16,&tx,8);memcpy(rt_tally+36,&collisions,4);
    memcpy(rt_tally+28,&short_counter,2);memcpy(rt_tally+60,&short_counter,2);
    T(!nlc_native_poll(&device,out));T(device.stats.tx_errors==5 && device.stats.rx_dropped==5);
    T(c->tally.collisions==5 && c->tally.aborted==5 && c->tally.missed==5);
    tx=7;collisions=7;short_counter=7;
    memcpy(rt_tally+16,&tx,8);memcpy(rt_tally+36,&collisions,4);
    memcpy(rt_tally+28,&short_counter,2);memcpy(rt_tally+60,&short_counter,2);
    T(!nlc_native_poll(&device,out));T(device.stats.tx_errors==9 && device.stats.rx_dropped==9);
    rt_hold_tally=true;unsigned maps=0;
    for(unsigned i=0;i<NLC_DMA_MAPS;i++)maps+=c->core.maps[i].active;
    T(nlc_native_poll(&device,out)==-EIO && c->core.fault && device.fault_pending);
    unsigned retained=0;for(unsigned i=0;i<NLC_DMA_MAPS;i++)retained+=c->core.maps[i].active;
    T(maps==retained && device.stats.tx_errors==9 && device.stats.rx_dropped==9);
    T(nlc_native_stop(&device)==-EIO);
    rt_hold_tally=false;c->core.fault=false;device.fault_pending=false;
    T(!nlc_native_stop(&device));T(!device.driver_context && !allocations);
}
static void native_bad_frame_test(unsigned family)
{
    native_setup(family,family==1 ? 0x0056 : family==2 ? 0x008 : 0x900);
    u8 frame[60],out[1514];memset(frame,0x42,sizeof(frame));frame[12]=8;frame[13]=0;
    native_rx(frame);
    if(family==1)*nf_flags(nf_desc(false,0))=0x60040008;
    else if(family==2)((struct rt_desc *)bus_pointer(get(rt_regs+0xe4,4),16))->flags=0x30300002;
    else ((struct descriptor *)bus_pointer(get(model.registers+0x30,4),12))->status=0x80200002;
    T(native_top());T(!nlc_native_poll(&device,out));T(!context.core.fault && !device.fault_pending);
    T(device.stats.rx_errors==1 && !context.core.rx_count);
    native_rx(frame);T(native_top());T(nlc_native_poll(&device,out)==60);T(!memcmp(out,frame,60));
    T(!nlc_native_stop(&device));T(!allocations && !mapped());
}
