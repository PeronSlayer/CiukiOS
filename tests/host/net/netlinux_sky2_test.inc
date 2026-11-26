/* Independent Yukon-2 list-element/status-ring model. Numeric values follow
 * the pinned register specification, not the generated donor's ring sizes.
 * SPDX-License-Identifier: GPL-2.0-only */
static struct {
    u8 regs[0x4000],page[2];u16 phy[2][32][32];
    u32 cause;unsigned producer,ports,transfers[2],acks,phy_reads,irq_reads;
    bool hold_tx,hold_stop,hold_mdio,missing;
} sy;
struct sy_le {u32 data;u16 length;u8 control,opcode;} __attribute__((packed));
static unsigned sy_pref(unsigned port,bool tx) {return 0x450+(tx ? (port ? 0x380 : 0x280) : port ? 0x80 : 0);}
static unsigned sy_queue(unsigned port,bool tx) {return 0x400+(tx ? (port ? 0x380 : 0x280) : port ? 0x80 : 0);}
static void sy_status(unsigned opcode,unsigned port,u32 value,unsigned length)
{
    unsigned base=get(sy.regs+0xe88,4),size=get(sy.regs+0xe84,2)+1;
    T((get(sy.regs+0xe80,4)&8) && size && size<=128);
    struct sy_le *le=bus_pointer(base+sy.producer*8,8);T(!(le->opcode&0x80));
    le->data=value;le->length=(u16)length;le->control=(u8)port;le->opcode=(u8)(opcode|0x80);
    sy.producer=(sy.producer+1)&(size-1);put(sy.regs+0xe9c,sy.producer,2);sy.cause|=0x40000000;
}
static u32 sy_read(void *cookie,unsigned reg,unsigned width)
{
    (void)cookie;T(reg+width<=sizeof(sy.regs));
    if(sy.missing)return width==1 ? 0xff : width==2 ? 0xffff : UINT32_MAX;
    if(reg==0x1c) {T(width==4);sy.irq_reads++;put(sy.regs+0xc,0,4);return sy.cause;}
    if(reg==8 || reg==0x24)return sy.cause;
    return get(sy.regs+reg,width);
}
static void sy_write(void *cookie,unsigned reg,u32 value,unsigned width)
{
    (void)cookie;T(reg+width<=sizeof(sy.regs));T(reg!=0x1c);
    if(sy.missing)return;
    if(reg==0xe80) {
        u32 old=get(sy.regs+reg,4);
        if(value&1) {old=0;sy.producer=0;put(sy.regs+0xe9c,0,2);}
        if(value&8)old|=8;
        if((value&4) && !sy.hold_stop)old&=~8u;
        if(value&16) {sy.cause&=~0x40000000u;sy.acks++;}
        put(sy.regs+reg,old,4);return;
    }
    for(unsigned port=0;port<2;port++) {
        if(reg==mv_gma(port,0x80)) {
            T(width==2);unsigned r=(value>>6)&31;u16 *phy=sy.phy[port][sy.page[port]];
            if(sy.hold_mdio) {put(sy.regs+reg,8,2);return;}
            if(value&0x20) {
                put(sy.regs+mv_gma(port,0x84),phy[r],2);value=16;sy.phy_reads++;
                if(r==0x13 && !sy.page[port]) {phy[r]=0;sy.cause&=~(port ? 0x1000u : 0x10u);}
            } else {
                u16 next=(u16)get(sy.regs+mv_gma(port,0x84),2);
                if(r==22) {T(next<32);sy.page[port]=(u8)next;}
                else if(r!=2 && r!=3) {
                    phy[r]=next;
                    if(!r && !sy.page[port]) {
                        if((next&0x200) && (phy[0x11]&0x400)) {phy[0x13]|=0x800;sy.cause|=port ? 0x1000 : 0x10;}
                        phy[r]&=~0x8200u;
                    }
                }
                value=0;
            }
        }
        for(unsigned tx=0;tx<2;tx++) {
            unsigned pref=sy_pref(port,tx),q=sy_queue(port,tx);
            if(reg==q+0x34) {
                u32 old=get(sy.regs+reg,4);
                if((value&0x211) && !sy.hold_stop)old=0x80000000;
                if(value&0x188)old&=~0x80000000u;
                put(sy.regs+reg,old,4);return;
            }
            if(reg==pref) {
                u32 old=get(sy.regs+reg,4);
                if(value&1) {
                    if(!sy.hold_stop)old=0;
                    put(sy.regs+pref+0x10,0,2);put(sy.regs+pref+0x14,0,2);
                }
                if(value&8)old|=8;
                if((value&4) && !sy.hold_stop)old&=~8u;
                put(sy.regs+reg,old,4);return;
            }
            if(reg==pref+0x14 && tx) {
                put(sy.regs+reg,value,width);if(sy.hold_tx)return;
                unsigned index=get(sy.regs+pref+0x10,2),base=get(sy.regs+pref+8,4);
                unsigned mask=get(sy.regs+pref+4,2);
                for(unsigned n=0;index!=value && n<16;n++) {
                    struct sy_le *le=bus_pointer(base+index*8,8);T(le->opcode&0x80);
                    if((le->opcode&0x7f)==0x21)T(!le->data);
                    else {
                        T((le->opcode&0x7f)==0x41 && (le->control&0x80));
                        T(le->length>=60 && le->length<=1514);
                        memcpy(model.frame,bus_pointer(le->data,le->length),le->length);sy.transfers[port]++;
                    }
                    index=(index+1)&mask;
                }
                T(index==value);put(sy.regs+pref+0x10,index,2);
                u32 p0=get(sy.regs+sy_pref(0,true)+0x10,2),p1=get(sy.regs+sy_pref(1,true)+0x10,2);
                sy_status(0x68,0,p0|(p1<<24),p1>>8);return;
            }
        }
    }
    put(sy.regs+reg,value,width);
}
static u32 sy_mmio_read(void *cookie,volatile void *mapping,unsigned reg)
{T(mapping==sy.regs);return sy_read(cookie,reg,4);}
static void sy_mmio_write(void *cookie,volatile void *mapping,unsigned reg,u32 value)
{T(mapping==sy.regs);sy_write(cookie,reg,value,4);}
static u32 sy_narrow_read(const volatile void *mapping,unsigned reg,unsigned width)
{T(mapping==sy.regs);return sy_read(0,reg,width);}
static void sy_narrow_write(volatile void *mapping,unsigned reg,u32 value,unsigned width)
{T(mapping==sy.regs);sy_write(0,reg,value,width);}
static void sy_init_model(unsigned chip,unsigned ports,bool ram)
{
    init();nlc_linux_release(&context);nlc_linux_leave(&context);
    memset(&sy,0,sizeof(sy));memset(&mv_endpoint,0,sizeof(mv_endpoint));sy.ports=ports;
    device.driver=&nlc_net_sky2;device.pci.vendor=0x11ab;device.pci.device=0x4362;
    device.pci.class_code=2;device.pci.command=2;device.pci.bar[0]=0xf0000000;
    device.mmio=sy.regs;device.mmio_phys=0xf0000000;device.running=true;device.generation=1;
    device.io.read_mmio=sy_mmio_read;device.io.write_mmio=sy_mmio_write;
    put(model.config+4,6,2);
    put(sy.regs+0x11b,chip,1);put(sy.regs+0x11a,0x20,1);put(sy.regs+0x11e,ports==2 ? 3 : 1,1);
    put(sy.regs+0x119,'T',1);put(sy.regs+0x11c,ram ? 32 : 0,1);
    for(unsigned port=0;port<2;port++) {
        const u8 mac[]={0x52,0x54,0,0x12,0x34,(u8)(0x56+port)};
        memcpy(sy.regs+0x100+port*8,mac,6);
        for(unsigned tx=0;tx<2;tx++)put(sy.regs+sy_queue(port,tx)+0x34,0x80000000,4);
        sy.phy[port][0][2]=0x141;sy.phy[port][0][3]=0xc91;
        sy.phy[port][0][0x11]=0xac00;sy.phy[port][0][0x13]=0x800;
        sy.phy[port][0][1]=0x782c;sy.phy[port][0][4]=sy.phy[port][0][5]=0x1e1;
    }
    additional_narrow_read=sy_narrow_read;additional_narrow_write=sy_narrow_write;
}
static void sy_setup(unsigned chip,unsigned ports,bool ram)
{
    sy_init_model(chip,ports,ram);T(!nlc_linux_init(&context,&device));
    device.driver_context=&context;context.port=&nlc_sky2_port;context.native=true;
    context.registers.read=sy_read;context.registers.write=sy_write;
    T(!nlc_linux_enter(&context));const struct pci_driver *driver=context.port->driver();
    const struct pci_device_id *id=driver->id_table;while(id->vendor && id->device!=0x4362)id++;
    int e=driver->probe(&context.pci,id);
    if(e)fprintf(stderr,"sy probe %d fault=%u\n",e,context.core.fault);
    T(!e);context.probed=true;nlc_linux_leave(&context);
    if(ports==2) {device.sibling=&mv_endpoint;mv_endpoint.generation=1;mv_endpoint.running=true;mv_endpoint.io=device.io;}
    e=nlc_native_start(&device);
    if(e)fprintf(stderr,"sy start %d fault=%u ports=%u\n",e,context.core.fault,ports);
    T(!e);T(mapped()==ports*4);
    for(unsigned port=0;port<ports;port++) {
        context.netdev=context.netdevs[port];T(nlc_native_link(&device)==NET_LINK_UP);
    }
    context.netdev=context.netdevs[0];
}
static void sy_receive(unsigned port,const u8 *frame,unsigned bytes,unsigned error)
{
    unsigned pref=sy_pref(port,false),index=get(sy.regs+pref+0x10,2),put_index=get(sy.regs+pref+0x14,2);
    unsigned base=get(sy.regs+pref+8,4),mask=get(sy.regs+pref+4,2);
    bool found=false;
    for(unsigned n=0;index!=put_index && n<64;n++) {
        struct sy_le *le=bus_pointer(base+index*8,8);T(le->opcode&0x80);index=(index+1)&mask;
        if((le->opcode&0x7f)==0x12)continue;
        T((le->opcode&0x7f)==0x41 && le->length==1520 && bytes<=1520);
        memcpy(bus_pointer(le->data,bytes),frame,bytes);found=true;break;
    }
    T(found);put(sy.regs+pref+0x10,index,2);sy_status(0x60,port,(bytes<<16)|0x100|error,bytes);
}
static void sy_tests(unsigned chip,unsigned ports,bool ram)
{
    sy_setup(chip,ports,ram);u8 frame[1514],out[1514];memset(frame,0x5a,sizeof(frame));frame[0]=0x52;
    for(unsigned repeat=0;repeat<80;repeat++) {
        unsigned bytes=repeat&1 ? sizeof(frame) : 60;
        for(unsigned port=0;port<ports;port++) {
            frame[1]=(u8)port;context.netdev=context.netdevs[port];
            T(!nlc_native_transmit(&device,frame,bytes));T(sy.transfers[port]==repeat+1);
            T(!memcmp(model.frame,frame,bytes));sy_receive(port,frame,bytes,0);
        }
        T(nlc_native_interrupt(&device));
        for(unsigned port=ports;port-- >0;) {
            context.netdev=context.netdevs[port];T(nlc_native_poll(&device,out)==(int)bytes);
            T(out[1]==port && nlc_native_endpoint(&context)->stats.tx_completed==repeat+1);
        }
    }
    for(unsigned port=0;port<ports;port++) {
        context.netdev=context.netdevs[port];sy.phy[port][0][0x11]&=~0x400u;
        sy.phy[port][0][0x13]=0x400;T(nlc_native_link(&device)==NET_LINK_DOWN);
        sy.phy[port][0][0x11]|=0x400;sy.phy[port][0][0x13]=0x800;
        T(nlc_native_link(&device)==NET_LINK_UP);
        T(!nlc_native_promiscuous(&device,true));T(!nlc_native_promiscuous(&device,false));
        sy_receive(port,frame,60,2);T(!nlc_native_poll(&device,out));T(context.netdev->stats.rx_errors==1);
    }
    context.netdev=context.netdevs[0];T(sy.acks && sy.phy_reads && sy.irq_reads);
    T(!nlc_native_stop(&device));T(!allocations && !mapped() && !context.core.fault);
    additional_narrow_read=0;additional_narrow_write=0;
}
static void sy_fault_tests(unsigned kind)
{
    sy_setup(0xb6,kind==6 || kind==8 ? 1 : 2,false);u8 out[1514];
    u32 *word=0,saved=0;
    if(kind==0) {
        unsigned base=get(sy.regs+sy_pref(1,false)+8,4);
        word=bus_pointer(base+8,4);saved=*word;*word+=1;
        T(nlc_native_poll(&device,out)==-EIO);
    } else if(kind==1) {sy.hold_stop=true;T(nlc_native_stop(&device)==-EIO);}
    else if(kind==2) {sy.missing=true;T(nlc_native_interrupt(&device));}
    else if(kind==3) {sy.hold_mdio=true;T(nlc_native_link(&device)==NET_LINK_UNKNOWN);}
    else if(kind==4) {put(sy.regs+0xe9c,0xffff,2);T(nlc_native_poll(&device,out)==-EIO);put(sy.regs+0xe9c,0,2);}
    else if(kind==5) {sy_status(0x68,0,15,0);T(nlc_native_poll(&device,out)==-EIO);}
    else if(kind==6) {sy_status(0x60,1,(60<<16)|0x100,60);T(nlc_native_poll(&device,out)==-EIO);}
    else if(kind==7) {sy_status(0x7f,0,0,0);T(nlc_native_poll(&device,out)==-EIO);}
    else if(kind==8) {sy.cause|=0x1000;T(nlc_native_poll(&device,out)==-EIO);}
    else {
        u8 frame[60];memset(frame,0x5a,sizeof(frame));sy.hold_tx=true;
        for(unsigned i=0;i<4;i++)T(!nlc_native_transmit(&device,frame,sizeof(frame)));
        T(nlc_native_transmit(&device,frame,sizeof(frame))==-EBUSY);
        model.now+=NET_TX_TIMEOUT_MS+1;T(nlc_native_poll(&device,out)==-EIO);
    }
    T(context.core.fault && device.fault_pending && mapped()==sy.ports*4+(kind==9 ? 4 : 0) && allocations);
    unsigned retained=allocations;T(nlc_native_stop(&device)==-EIO);T(retained==allocations);
    /* Test fixture repairs the hardware and fault bits only after proving
     * that the production fault path cannot retire the live mappings. */
    if(word)*word=saved;
    sy.hold_stop=sy.hold_mdio=sy.missing=false;context.core.fault=false;device.fault_pending=false;
    T(!nlc_native_stop(&device));T(!mapped() && !allocations);
    additional_narrow_read=0;additional_narrow_write=0;
}
static void sy_unowned_status_test(void)
{
    sy_setup(0xb6,1,false);u8 out[1514];
    /* A published producer with a not-yet-owned LE must not spin inside
     * one NAPI pass. It stays pending for another bounded pass. */
    put(sy.regs+0xe9c,1,2);T(!nlc_native_poll(&device,out));
    T(!nlc_native_poll(&device,out) && !context.core.fault && mapped()==4);
    put(sy.regs+0xe9c,0,2);T(!nlc_native_stop(&device));T(!allocations && !mapped());
    additional_narrow_read=0;additional_narrow_write=0;
}
