/* VT6122 model: set/clear aliases, MDIO/autopoll, DMA and W1C causes.
 * SPDX-License-Identifier: GPL-2.0-only */
static bool velocity_hold_mib;
static u32 velocity_read_model(void *cookie,unsigned reg,unsigned width)
{(void)cookie;T(reg+width<=256);return get(more.regs+reg,width);}
static void velocity_write_model(void *cookie,unsigned reg,u32 value,unsigned width)
{
    (void)cookie;T(reg+width<=256);
    if(reg==0x24) {put(more.regs+reg,get(more.regs+reg,4)&~value,4);more.acks++;return;}
    if(reg>=8 && reg<16) {
        unsigned shift=(reg&3)*8;
        u32 bits=value<<shift,current=get(more.regs+8,4);
        if(reg<12)current|=bits;else current&=~bits;
        if(current&0x8000)current=2;
        if((bits&2) && reg<12 && !more.hold_stop)current&=~12u;
        put(more.regs+8,current,4);return;
    }
    if(reg==0x84 && !velocity_hold_mib)value&=~5u;
    if(reg==0x93)value&=~0x20u;
    if(reg==0x70) {
        unsigned r=more.regs[0x71]&31;
        if(value&0x40) {put(more.regs+0x72,more.phy[r],2);value&=~0x40u;}
        if(value&0x20) {more.phy[r]=(u16)get(more.regs+0x72,2);if(!r)more.phy[0]&=~(BMCR_RESET|BMCR_ANRESTART);value&=~0x20u;}
        more.regs[0x6d]=value&0x80 ? 0 : 0x80;
    }
    if(reg==0x34 || reg==0x36) {
        unsigned target=reg-4;put(more.regs+target,get(more.regs+target,width)&~value,width);return;
    }
    if(reg==0x30 || reg==0x32)value|=get(more.regs+reg,width);
    put(more.regs+reg,value,width);
    if(reg==0x30 && (value&4) && !more.hold_tx)for(unsigned i=0;i<4;i++) {
        u32 base=get(more.regs+0x40,4);u32 *r=bus_pointer(base+more.tx_cursor*64,64);
        if(!(r[0]&0x80000000))break;
        unsigned bytes=(r[0]>>16)&0x3fff;T(bytes>=60 && bytes<=1514);
        memcpy(model.frame,bus_pointer(r[2],bytes),bytes);more.transfers++;
        r[0]&=~0x80000000u;more.tx_cursor=(more.tx_cursor+1)%4;
        put(more.regs+0x24,get(more.regs+0x24,4)|2,4);
    }
}
static void velocity_setup_model(void)
{
    init();nlc_linux_release(&context);nlc_linux_leave(&context);memset(&more,0,sizeof(more));
    velocity_hold_mib=false;device.driver=&nlc_net_velocity;device.mmio=more.regs;device.mmio_phys=0xf0000000;
    device.pci.vendor=0x1106;device.pci.device=0x3119;device.pci.class_code=2;device.pci.command=2;
    device.pci.bar[0]=0x1001;device.pci.bar[1]=0xf0000000;put(model.config+4,6,2);
    memcpy(more.regs,"\x52\x54\x00\x12\x34\x56",6);more.regs[0x86]=0x10;more.regs[0x6e]=0x58;
    more.phy[0]=BMCR_ANENABLE;more.phy[1]=0x782c;more.phy[2]=0x141;more.phy[3]=0x0c50;
    more.phy[4]=more.phy[5]=0x1e1;more.phy[9]=0x200;more.phy[10]=0x800;
    T(!nlc_linux_init(&context,&device));T(!nlc_linux_enter(&context));
    context.registers.read=velocity_read_model;context.registers.write=velocity_write_model;
    context.port=&nlc_velocity_port;device.driver_context=&context;context.native=true;
    const struct pci_driver *driver=context.port->driver();T(!driver->probe(&context.pci,driver->id_table));
    context.probed=true;T(!memcmp(context.netdev->dev_addr,more.regs,6));nlc_linux_leave(&context);
    int e=nlc_native_start(&device);if(e)fprintf(stderr,"velocity start %d fault %u\n",e,context.core.fault);
    T(!e && mapped()==8 && !context.core.fault);device.running=true;
}
static void velocity_tests(void)
{
    velocity_setup_model();u8 frame[1514],out[1514];memset(frame,0x5a,sizeof(frame));frame[0]=0x52;
    for(unsigned i=0;i<24;i++) {
        unsigned bytes=i&1 ? 1514 : 60;
        T(!nlc_native_transmit(&device,frame,bytes));T(more.transfers==i+1);
        T(nlc_native_interrupt(&device));T(!nlc_native_poll(&device,out));
        T(!memcmp(frame,model.frame,bytes));
        u32 base=get(more.regs+0x38,4);u32 *r=bus_pointer(base+(i%8)*16,16);
        T(r[0]&0x80000000);memcpy(bus_pointer(r[2],bytes+4),frame,bytes);
        r[0]=((bytes+4)<<16)|0x8000;put(more.regs+0x24,1,4);
        T(nlc_native_interrupt(&device));int n=nlc_native_poll(&device,out);
        if(n!=(int)bytes)fprintf(stderr,"velocity rx %u got %d fault %u\n",i,n,context.core.fault);
        T(n==(int)bytes && !memcmp(frame,out,bytes));T(mapped()==8 && !context.core.fault);
    }
    T(nlc_native_link(&device)==NET_LINK_UP && device.speed==1000 && device.duplex==2);
    more.regs[0x6e]&=~0x40u;more.phy[1]=0;T(nlc_native_link(&device)==NET_LINK_DOWN);
    T(!nlc_native_stop(&device));T(!mapped() && !allocations && more.acks);
}
static void velocity_fault_tests(unsigned kind)
{
    velocity_setup_model();unsigned maps=mapped(),records=allocations;u8 out[1514];
    if(!kind) {
        u32 *word=bus_pointer(get(more.regs+0x38,4)+8,4),saved=*word;*word=0xfffffff0;
        T(nlc_native_poll(&device,out)==-EIO);*word=saved;
    } else if(kind==1) {
        more.hold_stop=true;T(nlc_native_stop(&device)==-EIO);more.hold_stop=false;
    } else {
        velocity_hold_mib=true;T(nlc_linux_enter(&context)==0);
        u64 begin=model.now;
        /* Exercise the actual donor MIB query with a stuck flush bit. */
        put(more.regs+0x84,4,1);context.netdev->netdev_ops->ndo_get_stats(context.netdev);
        T(model.now-begin<=2);nlc_linux_leave(&context);velocity_hold_mib=false;put(more.regs+0x84,0,1);
    }
    T(context.core.fault && device.fault_pending && mapped()==maps && allocations==records);
    T(nlc_native_stop(&device)==-EIO && mapped()==maps && allocations==records);
    context.core.fault=false;device.fault_pending=false;
    T(!nlc_native_stop(&device));T(!mapped() && !allocations);
}
