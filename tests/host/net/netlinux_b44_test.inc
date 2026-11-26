#include "../../../third_party/linux-netport2-6.12/broadcom/b44.h"
/* BCM4401 model: SSB windows, ROM CRC, MDIO, fixed 4 KiB rings and W1C IRQ.
 * SPDX-License-Identifier: GPL-2.0-only */
static struct {
    u8 regs[3][4096],rom[128];u16 phy[32];
    unsigned tx_cursor,rx_cursor,transfers,acks,window_changes,mdio_reads;
    bool hold_tx,hold_stop,hold_mdio,hold_window,hold_core,missing;
} bcm;
static unsigned bcm_window(void)
{
    u32 win=get(model.config+0x80,4);T(win>=0x18000000 && win<0x18003000);
    return (win-0x18000000)/4096;
}
static u32 bcm_read_model(void *cookie,unsigned reg,unsigned width)
{
    (void)cookie;T(reg+width<=8192);unsigned core=bcm_window();
    if(bcm.missing)return width==2 ? 0xffff : UINT32_MAX;
    if(reg>=4096) {T(width==2 && reg-4096+width<=128);return get(bcm.rom+(reg-4096),width);}
    u32 value=get(bcm.regs[core]+reg,width);
    if(!core && reg>=0x500 && reg<=0x5d8 && (get(bcm.regs[0]+0x438,4)&1))put(bcm.regs[0]+reg,0,width);
    return value;
}
static void bcm_write_model(void *cookie,unsigned reg,u32 value,unsigned width)
{
    (void)cookie;T(reg+width<=4096 && (width==4 || (reg==0x800 && width==2)));unsigned core=bcm_window();u8 *r=bcm.regs[core];
    if(bcm.missing)return;
    if(!core && (reg==0x20 || reg==0x41c)) {put(r+reg,get(r+reg,4)&~value,4);if(reg==0x20)bcm.acks++;return;}
    if(reg==0xf98 && (value&1)) {
        if(bcm.hold_core)return;
        if(!core) {
            put(r+0x200,0,4);put(r+0x210,0,4);put(r+0x20c,0,4);put(r+0x21c,0,4);
            bcm.tx_cursor=bcm.rx_cursor=0;
        }
    }
    if(reg==0xf9c && bcm.hold_core)value|=4;
    if(!core && reg==0x42c && (value&2))value&=~3u;
    if(!core && reg==0x428)value&=~0x80000000u;
    if(!core && reg==0x414 && !bcm.hold_mdio) {
        unsigned phy=(value>>23)&31,which=(value>>18)&31,op=(value>>28)&3;
        if(op==2) {value=(value&0xffff0000)|(phy==1 ? bcm.phy[which] : 0xffff);bcm.mdio_reads++;}
        else if(op==1 && phy==1) {bcm.phy[which]=(u16)value;if(!which)bcm.phy[0]&=~(BMCR_RESET|BMCR_ANRESTART);}
        put(r+0x41c,get(r+0x41c,4)|1,4);
    }
    if(!core && (reg==0x200 || reg==0x210)) {
        if(bcm.hold_stop && !value)value=1;
        put(r+(reg==0x200 ? 0x20c : 0x21c),value&1 ? 0x2000 : 0,4);
    }
    put(r+reg,value,width);
    if(!core && reg==0x208 && !bcm.hold_tx) {
        T((get(bcm.regs[1]+0xf98,4)&0x10001)==0x10000);
        T((get(bcm.regs[1]+0x800,2)>>12)==1);
        if((get(bcm.regs[1]+0xffc,4)&15)>=6)T(get(model.config+0x94,4)&0x100);
        else T(get(bcm.regs[1]+0xf94,4)&2);
        for(unsigned count=0;bcm.tx_cursor!=value/8 && count<512;count++) {
            u32 base=get(r+0x204,4);T(base>=0x40000000 && !(base&4095));
            u32 *desc=bus_pointer(base-0x40000000+bcm.tx_cursor*8,8);
            unsigned bytes=desc[0]&8191;T(bytes>=60 && bytes<=1514);
            T((desc[0]&0xe0000000)==0xe0000000);
            T(!!(desc[0]&0x10000000)==(bcm.tx_cursor==511));
            memcpy(model.frame,bus_pointer(desc[1]-0x40000000,bytes),bytes);
            bcm.transfers++;bcm.tx_cursor=(bcm.tx_cursor+1)&511;
            put(r+0x20,get(r+0x20,4)|0x01000000,4);
            put(r+0x500,get(r+0x500,4)+bytes,4);put(r+0x504,get(r+0x504,4)+1,4);
            put(r+0x508,get(r+0x508,4)+bytes,4);put(r+0x50c,get(r+0x50c,4)+1,4);
        }
        put(r+0x20c,0x2000|bcm.tx_cursor*8,4);
    }
}
static u32 bcm_io_read(void *cookie,u16 port,unsigned width)
{return io_read(cookie,port,width);}
static void bcm_io_write(void *cookie,u16 port,u32 value,unsigned width)
{
    if(port==0xcfc && (model.config_address&0xfc)==0x80) {
        bcm.window_changes++;
        if(bcm.hold_window)return;
    }
    io_write(cookie,port,value,width);
}
static u32 bcm_mmio_read(void *cookie,volatile void *mapping,unsigned reg)
{T(mapping==bcm.regs[0]);return bcm_read_model(cookie,reg,4);}
static void bcm_mmio_write(void *cookie,volatile void *mapping,unsigned reg,u32 value)
{T(mapping==bcm.regs[0]);bcm_write_model(cookie,reg,value,4);}
static u32 bcm_narrow_read(const volatile void *mapping,unsigned reg,unsigned width)
{T(mapping==bcm.regs[0]);return bcm_read_model(0,reg,width);}
static void bcm_narrow_write(volatile void *mapping,unsigned reg,u32 value,unsigned width)
{T(mapping==bcm.regs[0]);bcm_write_model(0,reg,value,width);}
static void bcm_rom_crc(void)
{
    /* Independent table-free polynomial evaluation for the ROM fixture. */
    unsigned crc=255;
    for(unsigned i=0;i<127;i++) {
        crc^=bcm.rom[i];
        for(unsigned b=0;b<8;b++)crc=(crc&1) ? (crc>>1)^0xab : crc>>1;
    }
    bcm.rom[127]=(u8)(crc^255);
}
static void bcm_init_model(unsigned identity,unsigned revision,bool external)
{
    init();nlc_linux_release(&context);nlc_linux_leave(&context);memset(&bcm,0,sizeof(bcm));
    device.driver=&nlc_net_b44;device.mmio=bcm.regs[0];device.mmio_phys=0xf0000000;
    device.pci.vendor=0x14e4;device.pci.device=(u16)identity;device.pci.class_code=2;
    device.pci.bar[0]=0xf0000000;device.pci.command=2;put(model.config+4,6,2);
    put(model.config+0x80,0x18000000,4);model.config[0xb0]=0x40;
    device.io.read=bcm_io_read;device.io.write=bcm_io_write;
    device.io.read_mmio=bcm_mmio_read;device.io.write_mmio=bcm_mmio_write;
    additional_narrow_read=bcm_narrow_read;additional_narrow_write=bcm_narrow_write;
    put(bcm.regs[0]+0xffc,0x42438060|revision,4);
    put(bcm.regs[1]+0xffc,0x42438040|(revision>=7 ? 6 : 3),4);
    put(bcm.regs[2]+0xffc,0x42438050,4);
    for(unsigned i=0;i<3;i++) {put(bcm.regs[i]+0xff8,0x80,4);put(bcm.regs[i]+0xf98,1,4);}
    put(bcm.regs[0]+0xf18,1,4);put(bcm.regs[0],external ? 0 : 0x400,4);
    bcm.phy[0]=BMCR_ANENABLE;bcm.phy[1]=0x782c;bcm.phy[2]=0x143;bcm.phy[3]=0xbc30;
    bcm.phy[4]=bcm.phy[5]=0x5e1;bcm.phy[24]=3;
    put(bcm.rom+0x4e,0x5254,2);put(bcm.rom+0x50,0x0012,2);put(bcm.rom+0x52,0x3456,2);
    put(bcm.rom+0x5a,1,2);bcm.rom[126]=1;bcm_rom_crc();
}
static void bcm_setup(unsigned identity,unsigned revision,bool external)
{
    bcm_init_model(identity,revision,external);
    T(!nlc_linux_init(&context,&device));T(!nlc_linux_enter(&context));
    context.registers.read=bcm_read_model;context.registers.write=bcm_write_model;
    context.port=&nlc_b44_port;device.driver_context=&context;context.native=true;
    const struct pci_driver *d=context.port->driver();const struct pci_device_id *id=d->id_table;
    while(id->vendor && id->device!=identity)id++;
    int e=d->probe(&context.pci,id);
    if(e)fprintf(stderr,"b44 probe %d fault=%u mdio=%u windows=%u\n",e,context.core.fault,bcm.mdio_reads,bcm.window_changes);
    T(!e && context.netdev && !context.core.fault);context.probed=true;
    T(!memcmp(context.netdev->dev_addr,"\x52\x54\x00\x12\x34\x56",6));
    memcpy(device.address,context.netdev->dev_addr,6);nlc_linux_leave(&context);
    e=nlc_native_start(&device);
    if(e)fprintf(stderr,"b44 start %d fault=%u maps=%u rx=%x tx=%x\n",e,context.core.fault,mapped(),get(bcm.regs[0]+0x214,4),get(bcm.regs[0]+0x204,4));
    T(!e && mapped()==4 && !context.core.fault);device.running=true;
    T(context.descriptor_pages==3 && context.core.bytes==16384);
}
static void bcm_rx(const u8 *frame,unsigned bytes,unsigned error)
{
    u8 *r=bcm.regs[0];u32 base=get(r+0x214,4);T(!(base&4095));
    u32 *desc=bus_pointer(base-0x40000000+bcm.rx_cursor*8,8);
    T((desc[0]&8191)==1566);u8 *data=bus_pointer(desc[1]-0x40000000,1566);
    put(data,bytes+4,2);put(data+2,error,2);memcpy(data+30,frame,bytes);
    bcm.rx_cursor=(bcm.rx_cursor+1)&511;
    put(r+0x21c,0x2000|bcm.rx_cursor*8,4);put(r+0x20,get(r+0x20,4)|0x10000,4);
    put(r+0x580,get(r+0x580,4)+bytes,4);put(r+0x584,get(r+0x584,4)+1,4);
    put(r+0x588,get(r+0x588,4)+bytes,4);put(r+0x58c,get(r+0x58c,4)+1,4);
}
static void bcm_bad_receive_tests(void)
{
    bcm_setup(0x4401,7,false);u8 frame[60],out[1514];memset(frame,0x5a,sizeof(frame));
    for(unsigned kind=0;kind<5;kind++) {
        unsigned cursor=bcm.rx_cursor;
        bcm_rx(frame,60,kind==4 ? 2 : 0);
        u32 *desc=bus_pointer(get(bcm.regs[0]+0x214,4)-0x40000000+cursor*8,8);
        unsigned len=kind==0 ? 0 : kind==1 ? 1 : kind==2 ? 3 : kind==3 ? 1600 : 64;
        put(bus_pointer(desc[1]-0x40000000,2),len,2);
        T(nlc_native_interrupt(&device));T(!nlc_native_poll(&device,out));
        T(mapped()==4 && !context.core.fault && context.netdev->stats.rx_dropped==kind+1);
    }
    bcm.hold_tx=true;
    for(unsigned i=0;i<3;i++)T(!nlc_native_transmit(&device,frame,60));
    T(nlc_native_transmit(&device,frame,60)==-EBUSY && mapped()==7);
    bcm.hold_tx=false;bcm_write_model(0,0x208,get(bcm.regs[0]+0x208,4),4);
    T(nlc_native_interrupt(&device));T(!nlc_native_poll(&device,out));T(mapped()==4);
    T(!nlc_native_stop(&device));T(!allocations && !mapped());
    additional_narrow_read=0;additional_narrow_write=0;
}
static void bcm_probe_rejection_tests(void)
{
    for(unsigned kind=0;kind<6;kind++) {
        bcm_init_model(0x4401,7,false);
        if(kind==0)bcm.rom[0]^=1;
        if(kind==1) {bcm.rom[126]=3;bcm_rom_crc();}
        if(kind==2) {memset(bcm.rom+0x4e,0,6);bcm_rom_crc();}
        if(kind==3)put(bcm.regs[1]+0xffc,0xffffffff,4);
        if(kind==4)bcm.hold_window=true;
        if(kind==5) {put(bcm.rom+0x5a,31,2);bcm_rom_crc();}
        T(!nlc_linux_init(&context,&device));T(!nlc_linux_enter(&context));
        context.registers.read=bcm_read_model;context.registers.write=bcm_write_model;
        context.port=&nlc_b44_port;device.driver_context=&context;
        const struct pci_driver *d=context.port->driver();
        T(d->probe(&context.pci,d->id_table)<0);
        T(!context.netdev && !mapped() && !context.registered);
        bcm.hold_window=false;context.core.fault=false;device.fault_pending=false;
        nlc_linux_release(&context);nlc_linux_leave(&context);T(!allocations);
        additional_narrow_read=0;additional_narrow_write=0;
    }
}
static void bcm_tests(unsigned identity,unsigned revision,bool external)
{
    bcm_setup(identity,revision,external);u8 frame[1514],out[1514];memset(frame,0x5a,sizeof(frame));
    memcpy(frame,device.address,6);frame[12]=8;frame[13]=0;
    for(unsigned i=0;i<520;i++) {
        unsigned bytes=i&1 ? 1514 : 60;
        T(!nlc_native_transmit(&device,frame,bytes));T(bcm.transfers==i+1);
        T(nlc_native_interrupt(&device));T(!nlc_native_poll(&device,out));T(!memcmp(frame,model.frame,bytes));
        bcm_rx(frame,bytes,0);T(nlc_native_interrupt(&device));
        int n=nlc_native_poll(&device,out);
        if(n!=(int)bytes)fprintf(stderr,"b44 rx %u got %d fault=%u maps=%u\n",i,n,context.core.fault,mapped());
        T(n==(int)bytes && !memcmp(frame,out,bytes));T(mapped()==4 && !context.core.fault);
    }
    T(nlc_native_link(&device)==NET_LINK_UP && device.speed==100 && device.duplex==2);
    bcm.phy[1]&=~4u;T(nlc_native_link(&device)==NET_LINK_DOWN);
    bcm.phy[1]|=4;T(nlc_native_link(&device)==NET_LINK_UP);
    T(!nlc_native_promiscuous(&device,true));T(!nlc_native_promiscuous(&device,false));
    T(!nlc_linux_enter(&context));model.now+=1000;T(nlc_dispatch(&context.core,model.now,16)>0);nlc_linux_leave(&context);
    T(device.stats.tx_completed==520 && bcm.acks && bcm.mdio_reads && bcm.window_changes);
    T(!nlc_native_stop(&device));T(!mapped() && !allocations && !context.core.fault);
    T(get(model.config+0x80,4)==0x18000000);additional_narrow_read=0;additional_narrow_write=0;
}
static void bcm_fault_tests(unsigned kind)
{
    bcm_setup(0x4401,7,false);unsigned maps=mapped(),records=allocations;u8 out[1514];u32 *word=0,saved=0;
    struct b44 *private=context.netdev->private;
    unsigned rx_cons=private->rx_cons,rx_prod=private->rx_prod;
    if(kind==0) {word=bus_pointer(get(bcm.regs[0]+0x214,4)-0x40000000+4,4);saved=*word;*word=UINT32_MAX;T(nlc_native_poll(&device,out)==-EIO);*word=saved;}
    if(kind==1) {bcm.hold_stop=bcm.hold_core=true;put(bcm.regs[0]+0xf9c,4,4);T(nlc_native_stop(&device)==-EIO);bcm.hold_stop=bcm.hold_core=false;put(bcm.regs[0]+0xf9c,0,4);}
    if(kind==2) {bcm.missing=true;T(nlc_native_interrupt(&device));bcm.missing=false;}
    if(kind==3) {bcm.hold_mdio=true;T(nlc_native_link(&device)==NET_LINK_UNKNOWN);bcm.hold_mdio=false;}
    if(kind==4) {put(bcm.regs[0]+0x21c,0x2030,4);T(nlc_native_poll(&device,out)==-EIO);put(bcm.regs[0]+0x21c,0x2000,4);}
    if(kind==5 || kind==6) {
        /* A producer can change after the native guard's snapshot. Exercise
         * the donor directly to verify its second check precedes retirement. */
        put(bcm.regs[0]+(kind==5 ? 0x21c : 0x20c),kind==5 ? 0x2030 : 0x2008,4);
        put(bcm.regs[0]+0x20,kind==5 ? 0x10000 : 0x01000000,4);
        T(!nlc_linux_enter(&context));T(context.interrupt(11,context.irq_cookie)==IRQ_HANDLED);
        for(unsigned i=0;i<NLC_CALLBACKS;i++)if(context.core.napi[i])nlc_napi_poll(context.core.napi[i],8);
        nlc_linux_leave(&context);
        put(bcm.regs[0]+0x21c,0x2000,4);put(bcm.regs[0]+0x20c,0x2000,4);
    }
    T(context.core.fault && device.fault_pending && mapped()==maps && allocations==records);
    T(nlc_native_stop(&device)==-EIO && mapped()==maps && allocations==records);
    /* Only the fixture can clear a fault; production has no such API. */
    if(kind==1) {private->rx_cons=rx_cons;private->rx_prod=rx_prod;}
    context.core.fault=false;device.fault_pending=false;int stopped=nlc_native_stop(&device);
    if(stopped)fprintf(stderr,"b44 cleanup kind=%u result=%d fault=%u regs=%x,%x indices=%x,%x\n",kind,stopped,context.core.fault,get(bcm.regs[0]+0x200,4),get(bcm.regs[0]+0x210,4),get(bcm.regs[0]+0x20c,4),get(bcm.regs[0]+0x21c,4));
    T(!stopped);T(!mapped() && !allocations);
    additional_narrow_read=0;additional_narrow_write=0;
}
