/* NS8390/NE2000 byte/word remote-DMA and packet-ring register model. */
static struct {
    u8 command,regs[2][16],ram[32768],status,mask,tx_status;
    unsigned remote,count,tx_bytes,acks,packets;
    u8 frame[1514];bool missing,hold_stop,hold_reset,hold_remote,hold_tx;
} ni;
static unsigned ni_page(void) {return (ni.command>>6)&1;}
static void ni_advance(unsigned width)
{
    ni.remote+=width;T(ni.count>=width);ni.count-=width;
    if(!ni.count && !ni.hold_remote)ni.status|=0x40;
    if(ni.regs[0][2] && ni.remote==((unsigned)ni.regs[0][2]<<8))ni.remote=(unsigned)ni.regs[0][1]<<8;
}
static u32 ni_read(void *cookie,u16 port,unsigned width)
{
    (void)cookie;T(port>=device.base && port+width<=device.base+32);unsigned r=port-device.base;
    if(ni.missing)return width==1 ? 255 : 65535;
    if(!r)return ni.command;
    if(r==31) {if(!ni.hold_reset) {ni.command=0x21;ni.status|=0x80;}return 0;}
    if(r==16) {T(ni.remote+width<=sizeof(ni.ram));u32 v=get(ni.ram+ni.remote,width);ni_advance(width);return v;}
    if(!ni_page()) {
        if(r==7)return ni.status;
        if(r==4)return ni.tx_status;
        if(r>=13 && r<=15)return 0;
    }
    T(width==1 && r<16);return ni.regs[ni_page()][r];
}
static void ni_write(void *cookie,u16 port,u32 value,unsigned width)
{
    (void)cookie;T(port>=device.base && port+width<=device.base+32);unsigned r=port-device.base;u8 v=value;
    if(ni.missing)return;
    if(r==31)return;
    if(!r) {
        u8 stop=ni.command&1;ni.command=v;
        if(!(v&3))ni.command|=stop ? 1 : 2;
        if(ni.hold_stop && (v&1))ni.command=(v&~1u)|2;
        if((v&0x38)==8 || (v&0x38)==16) {
            ni.remote=get(ni.regs[0]+8,2);ni.count=get(ni.regs[0]+10,2);
        }
        if(v&4) {
            ni.tx_bytes=get(ni.regs[0]+5,2);unsigned addr=(unsigned)ni.regs[0][4]<<8;
            T(ni.tx_bytes>=60 && ni.tx_bytes<=1514 && addr+ni.tx_bytes<=sizeof(ni.ram));
            memcpy(ni.frame,ni.ram+addr,ni.tx_bytes);ni.packets++;if(!ni.hold_tx) {ni.tx_status=1;ni.status|=2;ni.command&=~4u;}
        }
        return;
    }
    if(r==16) {T(ni.remote+width<=sizeof(ni.ram));put(ni.ram+ni.remote,value,width);ni_advance(width);return;}
    if(!ni_page() && r==7) {ni.status&=~v;ni.acks++;return;}
    if(!ni_page() && r==15) {ni.mask=v;return;}
    T(width==1 && r<16);ni.regs[ni_page()][r]=v;
}
static void ni_setup(void)
{
    init();nlc_linux_release(&context);nlc_linux_leave(&context);memset(&ni,0,sizeof(ni));
    device.driver=&nlc_net_ne_isa;device.base=0x300;device.isa=true;device.pci.irq_line=11;
    device.io.read=ni_read;device.io.write=ni_write;device.driver_context=0;ni.command=0x21;
    const u8 mac[6]={0x52,0x54,0,0x12,0x34,0x56};
    for(unsigned i=0;i<6;i++)ni.ram[2*i]=ni.ram[2*i+1]=mac[i];
    ni.ram[28]=ni.ram[29]=ni.ram[30]=ni.ram[31]=0x57;
    /* QEMU's NE2000 powers on with CR = 0x00 and ISR = RST: idle. A running chip as lib8390 leaves it
     * (CR = 0x20, RST clear), STA without STP, TXP, or page 1 (register 7 is CURR) is activity. */
    ni.command=0x00;ni.status=0x80;T(nlc_native_idle(&device));
    ni.status=0;T(!nlc_native_idle(&device));
    ni.command=0x20;T(!nlc_native_idle(&device));
    ni.status=0x90;T(!nlc_native_idle(&device));ni.status=0;
    ni.command=0x22;ni.status=0x80;T(!nlc_native_idle(&device));
    ni.command=0x25;T(!nlc_native_idle(&device));
    ni.command=0x40;T(!nlc_native_idle(&device));
    ni.command=0x21;ni.status=0;
    T(nlc_native_idle(&device));T(!nlc_native_init(&device));T(!memcmp(device.address,mac,6));
    T(!nlc_native_start(&device));device.running=device.ready=true;
    T(!ni.mask);nlc_native_irq_enable(&device,true);T(ni.mask);
}
static void ni_receive(const u8 *frame,unsigned bytes)
{
    unsigned page=ni.regs[1][7],next=page+((bytes+4+255)>>8);
    if(next>=0x80)next-=0x34;
    u8 hdr[4]={1,(u8)next,(u8)(bytes+4),(u8)((bytes+4)>>8)};
    memcpy(ni.ram+(page<<8),hdr,4);
    for(unsigned i=0;i<bytes;i++) {
        unsigned addr=(page<<8)+4+i;if(addr>=0x8000)addr-=0x3400;ni.ram[addr]=frame[i];
    }
    ni.regs[1][7]=next;ni.status|=1;
}
static void ni_tests(void)
{
    ni_setup();u8 frame[1514],out[1514];for(unsigned i=0;i<sizeof(frame);i++)frame[i]=(u8)(i*3);
    for(unsigned i=0;i<128;i++) {
        unsigned bytes=i&1 ? 1514 : 61;T(!nlc_native_transmit(&device,frame,bytes));
        T(ni.tx_bytes==bytes && !memcmp(frame,ni.frame,bytes));
        ni_receive(frame,bytes);T(nlc_native_interrupt(&device));T(!ni.mask);
        T(nlc_native_poll(&device,out)==(int)bytes);T(!memcmp(frame,out,bytes));T(!ni.status);
        nlc_native_irq_enable(&device,true);T(ni.mask);
    }
    T(!nlc_native_promiscuous(&device,true));T(ni.regs[0][12]&16);
    T(!nlc_native_stop(&device));T(!allocations && !device.driver_context && (ni.command&1));
    ni_setup();ni.hold_stop=true;T(nlc_native_stop(&device)==-EIO);T(device.driver_context && allocations);
    struct nlc_linux *c=device.driver_context;c->core.fault=device.fault_pending=false;ni.hold_stop=false;
    T(!nlc_native_stop(&device));T(!allocations);
    ni_setup();ni.regs[1][7]=0xff;ni.status|=1;
    T(nlc_native_poll(&device,out)==-EIO);c=device.driver_context;
    T(c->core.fault && allocations);c->core.fault=device.fault_pending=false;ni.regs[1][7]=0x4c;
    T(!nlc_native_stop(&device));T(!allocations);
    ni_setup();ni.hold_tx=true;T(!nlc_native_transmit(&device,frame,60));model.now+=1001;
    T(nlc_native_poll(&device,out)==-EIO);c=device.driver_context;T(c && allocations);
    c->core.fault=device.fault_pending=false;ni.hold_tx=false;ni.command&=~4u;
    T(!nlc_native_stop(&device));T(!allocations);
    ni_setup();ni.hold_remote=true;
    T(nlc_native_transmit(&device,frame,60)==-EIO);T(device.driver_context && allocations);
    c=device.driver_context;c->core.fault=device.fault_pending=false;ni.hold_remote=false;
    T(!nlc_native_stop(&device));T(!allocations);
}
