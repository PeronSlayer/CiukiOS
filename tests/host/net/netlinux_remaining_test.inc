/* Independent chip models for complete Linux PCI units.
 * SPDX-License-Identifier: GPL-2.0-only */
static struct {
    u8 regs[256];u16 eeprom[256],phy[32];
    unsigned family,pins,bits,command,sample,tx_cursor,rx_cursor,transfers,acks,ee_reads;
    unsigned mdpins,mdphase,mdbits,mdword,mdreg,mdphy,mdsample;
    bool hold_tx,hold_stop;
} more;
static unsigned more_variant;
static void ns_mdio(u32 v)
{
    if((v&64) && !(more.mdpins&64)) {
        unsigned bit=!!(v&16);
        if(v&32) {
            if(!more.mdphase) {
                if(more.mdbits || !bit) {
                    more.mdword=(more.mdword<<1)|bit;
                    if(++more.mdbits==14) {
                        more.mdphy=(more.mdword>>5)&31;more.mdreg=more.mdword&31;
                        more.mdphase=(more.mdword&0x3c00)==0x1800 ? 1 : 2;
                        more.mdbits=more.mdword=0;
                    }
                }
            } else if(more.mdphase==2) {
                more.mdword=(more.mdword<<1)|bit;
                if(++more.mdbits==18) {
                    if(more.mdphy==1) {more.phy[more.mdreg]=(u16)more.mdword;if(!more.mdreg)more.phy[0]&=~(BMCR_RESET|BMCR_ANRESTART);}
                    more.mdphase=more.mdbits=more.mdword=0;
                }
            }
        } else if(more.mdphase==1) {
            u16 value=more.mdphy==1 ? more.phy[more.mdreg] : 0xffff;
            more.mdsample=more.mdbits==0 || more.mdbits>16 ? 0 : (value>>(16-more.mdbits))&1;
            if(++more.mdbits==18)more.mdphase=more.mdbits=more.mdword=0;
        }
    }
    more.mdpins=v;
}
static unsigned more_status(void) {return more.family==0 ? 0x3e : more.family==1 ? 0x10 : 4;}
static void more_serial(u32 v)
{
    unsigned cs=more.family==2 ? 2 : 8,di=more.family==0 ? 2 : more.family==1 ? 1 : 8;
    unsigned command_bits=more.family==0 ? (more.ee_reads%4 ? 9 : 11) : more.family==1 ? 11 : 13;
    if(!(v&cs)) {if(more.bits)more.ee_reads++;more.bits=more.command=more.sample=0;}
    else if((v&4) && !(more.pins&4)) {
        if(more.bits<command_bits)more.command=(more.command<<1)|!!(v&di);
        else {
            unsigned bit=more.bits-command_bits;T(bit<16);
            unsigned address=more.command&(more.family==2 ? 255u : 63u);
            more.sample=(more.eeprom[address]>>(more.family==1 ? bit : 15-bit))&1;
        }
        more.bits++;
    }
    more.pins=v;
}
static u32 more_read(void *cookie,unsigned reg,unsigned width)
{
    (void)cookie;T(reg+width<=256);
    if(reg==(more.family==0 ? 0x50 : more.family==1 ? 8 : 0x14)) {
        unsigned out=more.family==0 ? 1 : more.family==1 ? 2 : 16;
        return (more.pins&~out)|(more.sample ? out : 0)|(more.family==1 && more.mdsample ? 16 : 0);
    }
    u32 value=get(more.regs+reg,width);
    if(more.family==1 && (reg==0x10 || reg==0x64 || reg==0x68))put(more.regs+reg,0,width);
    return value;
}
static void more_write(void *cookie,unsigned reg,u32 value,unsigned width)
{
    (void)cookie;T(reg+width<=256);
    unsigned family=more.family;
    if(reg==more_status()) {
        T(family!=1);more.acks++;put(more.regs+reg,get(more.regs+reg,width)&~(value&0xffff),width);return;
    }
    if(reg==(family==0 ? 0x50 : family==1 ? 8 : 0x14)) {
        if(family==1 && ((value&0x70) || more.mdpins || more.mdphase))ns_mdio(value);
        else more_serial(value);
        return;
    }
    if(family==0 && reg==0x37 && (value&0x10)) {value=0;more.tx_cursor=more.rx_cursor=0;}
    if(family==0 && more.hold_stop && reg==0x37 && !value)value=12;
    if(family==1 && reg==0x0c)value&=~4u;
    if(family==1 && !reg) {
        if(value&0x100) {value=0;more.tx_cursor=more.rx_cursor=0;}
        else if(value&0x0a) {if(!more.hold_stop)value=0;else value=5;}
        else value|=get(more.regs,4)&5;
    }
    if(family==1 && reg>=0x80 && width==2 && !((reg-0x80)&3)) {
        unsigned r=(reg-0x80)/4;
        if(!r)value&=~(BMCR_RESET|BMCR_ANRESTART);
        more.phy[r]=(u16)value;
    }
    if(family==2 && reg==0x30) {
        unsigned r=(value>>4)&31,phy=(value>>9)&31;
        if(value&1)put(more.regs+0x34,phy==1 && more_variant!=2 ? more.phy[r] : 0xffff,2);
        if(value&2) {more.phy[r]=(u16)get(more.regs+0x34,2);if(!r)more.phy[0]&=~(BMCR_RESET|BMCR_ANRESTART);}
        value=0;
    }
    if(family==2 && !reg) {
        u32 status=get(more.regs+4,4);
        if(value&2)status&=~0x20000u;
        if((value&0x61)==0x61 && !more.hold_stop)status|=0x60000;
        put(more.regs+4,status,4);
    }
    put(more.regs+reg,value,width);
    if((family==0 && reg==0xd9) || (family==1 && !reg && (value&1)) ||
       (family==2 && !reg && (value&4))) {
        if(more.hold_tx)return;
        unsigned base=family==0 ? get(more.regs+0x20,4) : family==1 ? get(more.regs+0x20,4) : get(more.regs+0xc4,4);
        for(unsigned i=0;i<4;i++) {
            u32 *r=bus_pointer(base+more.tx_cursor*16,16);
            unsigned own=family==2 ? 0x8000 : 0x80000000;
            if(!(r[family==1 ? 1 : 0]&own))break;
            unsigned bytes=family==2 ? r[0]>>16 : r[family==1 ? 1 : 0]&0xfff;
            u32 address=family==2 ? r[1] : r[2];T(bytes>=60 && bytes<=1514);
            memcpy(model.frame,bus_pointer(address,bytes),bytes);more.transfers++;
            if(family==2)r[0]=(r[0]&~own)|1;
            else if(family==1)r[1]=(r[1]&~own)|0x08000000;
            else r[0]&=~own;
            more.tx_cursor=(more.tx_cursor+1)%4;
            unsigned status=more_status();put(more.regs+status,get(more.regs+status,family==0 ? 2 : 4)|
                (family==0 ? 4 : family==1 ? 0x40 : 0x10020),family==0 ? 2 : 4);
        }
    }
}
static void more_setup(unsigned family)
{
    init();nlc_linux_release(&context);nlc_linux_leave(&context);memset(&more,0,sizeof(more));more.family=family;
    device.driver=family==0 ? &nlc_net_8139cp : family==1 ? &nlc_net_natsemi : &nlc_net_epic100;
    device.pci.vendor=family==0 ? 0x10ec : family==1 ? 0x100b : 0x10b8;
    device.pci.device=family==0 ? 0x8139 : family==1 ? 0x20 : 5;
    if(family==2 && more_variant==1)device.pci.device=6;
    if(family==1 && more_variant==2) {device.pci.sub_vendor=0x12d9;device.pci.sub_device=0xc;}
    if(family==2 && more_variant==2) {device.pci.sub_vendor=0x1092;device.pci.sub_device=0xab4;}
    device.pci.class_code=2;device.pci.revision=family==0 ? 0x20 : 1;
    device.pci.command=family==2 ? 1 : 2;
    if(family!=2) {device.mmio=more.regs;device.mmio_phys=0xf0000000;}
    put(model.config+4,family==2 ? 5 : 6,2);model.config[0x0c]=8;
    more.eeprom[7]=0x5452;more.eeprom[8]=0x1200;more.eeprom[9]=0x5634;
    more.phy[0]=BMCR_ANENABLE;more.phy[1]=0x782c;more.phy[2]=0x2000;more.phy[3]=0x5c90;
    more.phy[4]=more.phy[5]=0x1e1;
    if(family==1) {
        /* DP83815 EEPROM MAC starts one bit into word 6. */
        more.eeprom[6]=0;more.eeprom[7]=0x2a29;more.eeprom[8]=0x0900;more.eeprom[9]=0x2b1a;
        put(more.regs+4,0xc8002000|(more_variant ? 0x1000 : 0),4);put(more.regs+0x58,0x505,4);
        for(unsigned r=0;r<32;r++)put(more.regs+0x80+r*4,more.phy[r],2);
    } else if(family==2) {
        more.eeprom[0]=0x5452;more.eeprom[1]=0x1200;more.eeprom[2]=0x5634;
        put(more.regs+0x40,0x5452,2);put(more.regs+0x44,0x1200,2);put(more.regs+0x48,0x5634,2);
        put(more.regs+4,0x60000,4);
    } else {
        put(more.regs+0x62,more.phy[0],2);put(more.regs+0x64,more.phy[1],2);
        put(more.regs+0x66,more.phy[4],2);put(more.regs+0x68,more.phy[5],2);
    }
    T(!nlc_linux_init(&context,&device));T(!nlc_linux_enter(&context));
    context.registers.read=more_read;context.registers.write=more_write;
    context.port=family==0 ? &nlc_8139cp_port : family==1 ? &nlc_natsemi_port : &nlc_epic100_port;
    device.driver_context=&context;context.native=true;
    const struct pci_driver *driver=context.port->driver();
    const struct pci_device_id *id=driver->id_table;
    if(family==1 && more_variant!=2)id++;
    if(family==2)id+=more_variant==2 ? 0 : more_variant==1 ? 2 : 1;
    int probed=driver->probe(&context.pci,id);
    if(probed)fprintf(stderr,"more family %u probe %d fault %u\n",family,probed,context.core.fault);
    T(!probed);context.probed=true;
    T(!memcmp(context.netdev->dev_addr,"\x52\x54\x00\x12\x34\x56",6));
    nlc_linux_leave(&context);int e=nlc_native_start(&device);
    if(e)fprintf(stderr,"more family %u start %d fault %u\n",family,e,context.core.fault);
    T(!e);T(mapped()==8 && !context.core.fault);device.running=true;
}
static void more_tests(unsigned family)
{
    more_setup(family);u8 frame[60],out[1514];memset(frame,0x5a,sizeof(frame));frame[0]=0x52;
    for(unsigned i=0;i<24;i++) {
        T(!nlc_native_transmit(&device,frame,sizeof(frame)));T(more.transfers==i+1);
        if(i)T(nlc_native_interrupt(&device));T(nlc_native_poll(&device,out)==0);
        T(!memcmp(model.frame,frame,sizeof(frame)));
        unsigned base=get(more.regs+(family==0 ? 0xe4 : family==1 ? 0x30 : 0x84),4);
        u32 *r=bus_pointer(base+(i%8)*16,16);unsigned address=family==2 ? r[1] : r[2];
        memcpy(bus_pointer(address,64),frame,sizeof(frame));
        if(family==0)r[0]=(r[0]&0x40000000)|0x30000040;
        else if(family==1)r[1]=0x88000040;
        else r[0]=0x00400001;
        unsigned status=more_status(),width=family==0 ? 2 : 4;
        put(more.regs+status,get(more.regs+status,width)|(family==2 ? 0x10001 : 1),width);
        T(nlc_native_interrupt(&device));int received=nlc_native_poll(&device,out);
        if(received!=60)fprintf(stderr,"more family %u receive %u result %d fault %u\n",family,i,received,context.core.fault);
        T(received==60);
        T(!memcmp(frame,out,sizeof(frame)));T(mapped()==8 && !context.core.fault);
    }
    T(nlc_native_link(&device)==(more_variant==2 ? NET_LINK_UNKNOWN : NET_LINK_UP));
    if(family==0)put(more.regs+0x64,0,2);
    else if(family==1) {more.phy[1]=0;put(more.regs+4,get(more.regs+4,4)&~0x80000000u,4);put(more.regs+0x84,0,2);}
    else more.phy[1]=0;
    T(nlc_native_link(&device)==(more_variant==2 ? NET_LINK_UNKNOWN : NET_LINK_DOWN));
    T(!nlc_native_stop(&device));T(!mapped() && !allocations && !device.driver_context);
    T(family==1 || more.acks>0);
    if(family==0) {
        /* QEMU's RTL8139C+ powers on with Cmd = CmdReset|RxBufEmpty (0x11), both engines off: not
         * firmware activity. An enabled engine, legacy (RxOn/TxOn) or C+ (CpRxOn/CpTxOn), is. */
        put(more.regs+0x37,0x11,1);put(more.regs+0xe0,0,2);T(nlc_native_idle(&device));
        put(more.regs+0x37,0x19,1);T(!nlc_native_idle(&device));
        put(more.regs+0x37,0x15,1);T(!nlc_native_idle(&device));
        put(more.regs+0x37,0x01,1);put(more.regs+0xe0,2,2);T(!nlc_native_idle(&device));
        put(more.regs+0xe0,1,2);T(!nlc_native_idle(&device));
        put(more.regs+0xe0,0,2);T(nlc_native_idle(&device));
    }
}
static void more_fault_tests(unsigned family,unsigned kind)
{
    more_setup(family);unsigned maps=mapped(),records=allocations;u8 out[1514];u32 *word=0,saved=0;
    if(kind==0) {
        u32 base=get(more.regs+(family==0 ? 0xe4 : family==1 ? 0x30 : 0x84),4);
        word=bus_pointer(base+(family==2 ? 4 : 8),4);saved=*word;*word=0xfffffff0;
        T(nlc_native_poll(&device,out)==-EIO);*word=saved;
    } else if(kind==1) {
        more.hold_stop=true;T(nlc_native_stop(&device)==-EIO);more.hold_stop=false;
    } else {
        unsigned width=family==0 ? 2 : 4;put(more.regs+more_status(),width==2 ? 0xffff : UINT32_MAX,width);
        T(nlc_native_interrupt(&device));put(more.regs+more_status(),family==2 ? 0x40000 : 0,width);
    }
    T(context.core.fault && device.fault_pending && mapped()==maps && allocations==records);
    T(nlc_native_stop(&device)==-EIO && mapped()==maps && allocations==records);
    /* Repair only the modeled chip after proving quarantine. */
    context.core.fault=false;device.fault_pending=false;
    T(!nlc_native_stop(&device));T(!mapped() && !allocations);
}
