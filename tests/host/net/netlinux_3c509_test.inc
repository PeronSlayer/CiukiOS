/* 3Com command/window/FIFO model, independent of the Linux donor. */
static struct {
    u16 window,status,mask,status_mask,filter,diag,eeprom[64],ee_index,media;
    unsigned tx_length,tx_offset,tx_headers,tx_packets,rx_length,rx_offset,acks;
    u8 frame[1520],received[1520];
    bool missing,hold_stop,hold_discard,hold_tx;
} el;
static u32 el_read(void *cookie,u16 port,unsigned width)
{
    (void)cookie;T(port>=device.base && port+width<=device.base+16);
    unsigned r=port-device.base;
    if(el.missing)return width==1 ? 255 : width==2 ? 65535 : UINT32_MAX;
    if(r==14 && width==2)return (el.window<<13)|el.status|(el.hold_discard ? 0x1000 : 0);
    if(!el.window && r==12)return el.eeprom[el.ee_index];
    if(!el.window && !r)return 0x6d50;
    if(el.window==4 && r==6)return el.diag;
    if(el.window==4 && r==10)return el.media;
    if(el.window==1) {
        if(r==12)return 4096;
        if(r==11)return 0;
        if(r==8)return el.rx_length;
        if(!r && width==4) {
            T(el.rx_offset+4<=sizeof(el.received));u32 v=get(el.received+el.rx_offset,4);el.rx_offset+=4;return v;
        }
    }
    if(el.window==6 && r==6 && width==1) {unsigned n=el.tx_packets;el.tx_packets=0;return n;}
    return 0;
}
static void el_write(void *cookie,u16 port,u32 v,unsigned width)
{
    (void)cookie;T(port>=device.base && port+width<=device.base+16);unsigned r=port-device.base;
    if(el.missing)return;
    if(r==14 && width==2) {
        switch(v>>11) {
        case 1:el.window=v&7;break;
        case 3:if(!el.hold_stop)el.diag&=~0x400;break;
        case 4:el.diag|=0x400;break;
        case 5:el.rx_length=el.rx_offset=0;el.diag&=~0x400;break;
        case 8:if(!el.hold_discard){el.rx_length=el.rx_offset=0;el.status&=~0x10;}break;
        case 9:el.diag|=0x800;break;
        case 10:if(!el.hold_stop)el.diag&=~0xa00;break;
        case 11:el.tx_headers=el.tx_offset=0;el.diag&=~0xa00;break;
        case 13:el.status&=~(v&0x7ff);el.acks++;break;
        case 14:el.mask=v&0x7ff;break;
        case 15:el.status_mask=v&0x7ff;break;
        case 16:el.filter=v&15;break;
        }
        return;
    }
    if(!el.window && r==10) {T((v&0xc0)==0x80);el.ee_index=v&63;return;}
    if(el.window==4 && r==6) {el.diag=(el.diag&0x0fff)|(v&0xf000);return;}
    if(el.window==4 && r==10) {el.media=v;return;}
    if(el.window==1 && !r) {
        if(width==2) {if(!el.tx_headers)el.tx_length=v;el.tx_headers++;return;}
        T(width==4 && el.tx_headers==2 && el.tx_offset+4<=sizeof(el.frame));
        put(el.frame+el.tx_offset,v,4);el.tx_offset+=4;
        if(el.tx_offset>=el.tx_length) {if(!el.hold_tx)el.tx_packets++;el.tx_headers=0;el.tx_offset=0;el.status|=9;}
    }
}
static void el_setup(void)
{
    init();nlc_linux_release(&context);nlc_linux_leave(&context);memset(&el,0,sizeof(el));
    device.driver=&nlc_net_3c509;device.base=0x300;device.isa=true;device.pci.irq_line=11;
    device.io.read=el_read;device.io.write=el_write;device.driver_context=0;
    el.eeprom[0]=0x5254;el.eeprom[1]=0x0012;el.eeprom[2]=0x3456;el.media=0x800;
    T(nlc_native_idle(&device));T(!nlc_native_init(&device));
    T(!memcmp(device.address,"\x52\x54\x00\x12\x34\x56",6));
    T(!nlc_native_start(&device));device.running=true;device.ready=true;
    T(!el.mask && (el.diag&0xc00)==0xc00);nlc_native_irq_enable(&device,true);T(el.mask);
}
static void el_receive(const u8 *frame,unsigned bytes)
{T(bytes<=sizeof(el.received));memcpy(el.received,frame,bytes);el.rx_length=bytes;el.rx_offset=0;el.status|=0x11;}
static void el_tests(void)
{
    el_setup();u8 frame[1514],out[1514];for(unsigned i=0;i<sizeof(frame);i++)frame[i]=(u8)i;
    for(unsigned i=0;i<96;i++) {
        unsigned bytes=i&1 ? 1514 : 60;
        T(!nlc_native_transmit(&device,frame,bytes));T(!memcmp(frame,el.frame,bytes));
        el_receive(frame,bytes);T(nlc_native_interrupt(&device));T(!el.mask);
        T(nlc_native_poll(&device,out)==(int)bytes);T(!memcmp(frame,out,bytes));T(!el.status);
        nlc_native_irq_enable(&device,true);T(el.mask);
    }
    T(!nlc_native_promiscuous(&device,true));T(el.filter==15);
    el.media&=~0x800;T(nlc_native_link(&device)==NET_LINK_DOWN);
    el.media|=0x800;T(nlc_native_link(&device)==NET_LINK_UP);
    el.rx_length=1600;el.status|=0x11;T(!nlc_native_poll(&device,out));T(!el.rx_length);
    T(!nlc_native_stop(&device));T(!device.driver_context && !allocations && !(el.diag&0xe00));
    el_setup();el.hold_tx=true;T(!nlc_native_transmit(&device,frame,60));model.now+=1001;
    T(nlc_native_poll(&device,out)==-EIO);struct nlc_linux *late=device.driver_context;
    T(late && allocations);late->core.fault=device.fault_pending=false;el.hold_tx=false;
    T(!nlc_native_stop(&device));T(!allocations);
    el_setup();el.hold_stop=true;T(nlc_native_stop(&device)==-EIO);T(device.driver_context && allocations);
    struct nlc_linux *c=device.driver_context;c->core.fault=device.fault_pending=false;el.hold_stop=false;
    T(!nlc_native_stop(&device));T(!allocations);
    el_setup();el.rx_length=0x4000;el.status|=0x11;el.hold_discard=true;
    T(nlc_native_poll(&device,out)==-EIO);T(device.driver_context && allocations);
    c=device.driver_context;c->core.fault=device.fault_pending=false;el.hold_discard=false;el.status&=~0x10;el.rx_length=0;
    T(!nlc_native_stop(&device));T(!allocations);
}
