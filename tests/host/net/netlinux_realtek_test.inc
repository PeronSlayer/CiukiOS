/* Original Realtek MAC + PHY + firmware units, mock PCI/DMA device.
 * SPDX-License-Identifier: GPL-2.0-only */
static u8 rt_regs[256];
static u16 rt_phy[6][32],rt_page;
static unsigned rt_tx_cursor,rt_rx_cursor,rt_transfers;
static bool rt_hold,rt_hold_reset;
static bool rt_hold_tally;
static u8 rt_tally[64];
static unsigned rt_mdio_reads;
static unsigned rt_bank(void)
{if(rt_page==0xa61)return 4;if(rt_page==0xa43)return 5;T(rt_page<4);return rt_page;}
struct rt_desc {u32 flags,vlan;u64 bus;};
static u32 rt_read(void *cookie,unsigned reg,unsigned width)
{(void)cookie;T(reg+width<=sizeof(rt_regs));return get(rt_regs+reg,width);}
static void rt_write(void *cookie,unsigned reg,u32 value,unsigned width)
{
    (void)cookie;T(reg+width<=sizeof(rt_regs));
    if(reg==0x3e) {put(rt_regs+reg,get(rt_regs+reg,width)&~value,width);return;}
    if(reg==0x40)value=(value&~0xfcf00000u)|(get(rt_regs+reg,4)&0xfcf00000u);
    if(reg==0x37 && (value&0x10) && !rt_hold_reset) {value=0;rt_tx_cursor=rt_rx_cursor=0;}
    if(reg==0x64 && (value&0x80000000))value&=~0x80000000u;
    if(reg==0x60) {
        unsigned r=(value>>16)&31;T(width==4);
        if(value&0x80000000) {
            if(r==31)rt_page=(u16)value;
            else {
                unsigned bank=rt_bank();u16 v=(u16)value;
                if(!rt_page && !r)v&=~(BMCR_RESET|BMCR_ANRESTART);
                rt_phy[bank][r]=v;
            }
            value=0;
        } else {rt_mdio_reads++;value=0x80000000|(r==31 ? rt_page : rt_phy[rt_bank()][r]);}
    }
    /* Counter command completes only after hardware has written its target. */
    if(reg==0x10 && (value&8) && !rt_hold_tally) {
        memcpy(bus_pointer(value&~63u,64),rt_tally,64);value&=~8u;
    }
    put(rt_regs+reg,value,width);
    if(reg==0x38 && !rt_hold)for(unsigned i=0;i<4;i++) {
        struct rt_desc *t=bus_pointer(get(rt_regs+0x20,4)+rt_tx_cursor*sizeof(*t),sizeof(*t));
        if(!(t->flags&0x80000000))break;
        unsigned bytes=t->flags&0x3fff;T(bytes>=60 && bytes<=1514 && !t->vlan && !(t->bus>>32) && (get(model.config+4,2)&4));
        memcpy(model.frame,bus_pointer((u32)t->bus,bytes),bytes);rt_transfers++;
        t->flags&=~0x80000000u;put(rt_regs+0x3e,get(rt_regs+0x3e,2)|4,2);
        rt_tx_cursor=t->flags&0x40000000 ? 0 : rt_tx_cursor+1;
    }
}
static u32 rt_bus_read(void *cookie,volatile void *mapping,unsigned reg)
{(void)cookie;T(mapping==rt_regs);return rt_read(0,reg,4);}
static void rt_bus_write(void *cookie,volatile void *mapping,unsigned reg,u32 value)
{(void)cookie;T(mapping==rt_regs);rt_write(0,reg,value,4);}
static void realtek_tests(unsigned xid)
{
    init();nlc_linux_release(&context);nlc_linux_leave(&context);
    memset(rt_regs,0,sizeof(rt_regs));memset(rt_phy,0,sizeof(rt_phy));rt_page=0;rt_transfers=0;rt_hold=false;
    memset(rt_tally,0,sizeof(rt_tally));rt_hold_tally=false;
    device.driver=&net_r8169;device.mmio=rt_regs;device.mmio_phys=0xf0000000;
    device.io.read_mmio=rt_bus_read;device.io.write_mmio=rt_bus_write;
    device.pci.vendor=0x10ec;device.pci.device=xid==0x300 ? 0x8168 : 0x8169;device.pci.command=2;put(model.config+4,2,2);
    device.pci.bar[0]=0x1001;device.pci.bar[1]=0;device.pci.bar[2]=0;
    device.pci.bar[xid==0x300 ? 2 : 1]=0xf0000000;
    if(xid==0x300) {put(model.config+6,0x10,2);model.config[0x34]=0x40;put(model.config+0x40,0x10,2);put(model.config+0x42,1,2);put(model.config+0x50,2,2);}
    memcpy(rt_regs,"\x52\x54\x00\x12\x34\x56",6);put(rt_regs+0x40,xid<<20,4);
    rt_phy[0][0]=0x1000;rt_phy[0][1]=0x782c;rt_phy[0][2]=0x001c;rt_phy[0][3]=0xc912;
    rt_phy[0][4]=rt_phy[0][5]=0x5e1;
    T(!nlc_linux_init(&context,&device));T(!nlc_linux_enter(&context));
    context.registers.read=rt_read;context.registers.write=rt_write;context.registers.cookie=&model;
    const struct pci_driver *driver=nlc_r8169_driver();
    const struct pci_device_id *id=driver->id_table;
    while(id->vendor && id->device!=device.pci.device)id++;T(id->device==device.pci.device);
    T(!driver->probe(&context.pci,id));struct net_device *n=context.netdev;
    T(n && n->registered && !context.core.fault);
    T(!memcmp(n->dev_addr,"\x52\x54\x00\x12\x34\x56",6));
    T(!n->netdev_ops->ndo_set_features(n,0));n->features=n->hw_features=0;
    n->running=true;T(!n->netdev_ops->ndo_open(n));
    T(!context.core.fault && n->carrier && mapped()==8 && context.interrupt);
    u32 rx=get(rt_regs+0xe4,4);T(rx && !get(rt_regs+0xe8,4));
    T(get(rt_regs+0xda,2)==2048 && get(rt_regs+0x37,1)==12);
    u8 frame[60];for(unsigned i=0;i<sizeof(frame);i++)frame[i]=(u8)(i+2);frame[12]=8;frame[13]=0;
    for(unsigned repeat=0;repeat<32;repeat++) {
        struct sk_buff *s=nlc_linux_alloc_skb(n,60);T(s);memcpy(nlc_linux_skb_put(s,60),frame,60);
        T(n->netdev_ops->ndo_start_xmit(s,n)==NETDEV_TX_OK);T(rt_transfers==repeat+1);
        T(!memcmp(frame,model.frame,60));T(context.interrupt(11,context.irq_cookie)==IRQ_HANDLED);
        T(mapped()==9);nf_poll();T(mapped()==8 && !n->queue_bytes && !n->queue_packets);
        struct rt_desc *r=bus_pointer(rx+rt_rx_cursor*sizeof(*r),sizeof(*r));T(r->flags&0x80000000);
        memcpy(bus_pointer((u32)r->bus,64),frame,60);
        r->flags=(r->flags&0x40000000)|0x30000000|64;rt_rx_cursor=(rt_rx_cursor+1)%8;
        put(rt_regs+0x3e,get(rt_regs+0x3e,2)|1,2);
        T(context.interrupt(11,context.irq_cookie)==IRQ_HANDLED);T(!context.core.rx_count);nf_poll();
        u8 out[1514];T(nlc_rx_copy(&context.core,out,sizeof(out))==60);T(!memcmp(out,frame,60));
    }
    rt_phy[0][1]&=~BMSR_LSTATUS;put(rt_regs+0x3e,0x20,2);
    T(context.interrupt(11,context.irq_cookie)==IRQ_HANDLED);T(!n->carrier);
    rt_phy[0][1]|=BMSR_LSTATUS;put(rt_regs+0x3e,0x20,2);
    T(context.interrupt(11,context.irq_cookie)==IRQ_HANDLED);T(n->carrier);
    T(!driver->driver.pm->suspend(&context.pci.dev));T(n->detached && mapped()==8);
    T(!driver->driver.pm->resume(&context.pci.dev));T(!n->detached && n->carrier && mapped()==8 && (get(model.config+4,2)&4));
    T(!n->netdev_ops->ndo_stop(n));n->running=false;T(!mapped());
    driver->remove(&context.pci);nlc_linux_release(&context);T(!context.netdev && !context.core.fault && !allocations);
    for(unsigned i=0;i<NLC_ALLOCATIONS;i++)T(!context.allocations[i]);
    nlc_linux_leave(&context);
}
static u32 (*additional_narrow_read)(const volatile void *,unsigned,unsigned);
static void (*additional_narrow_write)(volatile void *,unsigned,u32,unsigned);
u32 netlinux_host_mmio_narrow_read(const volatile void *mapping,unsigned reg,unsigned width)
{
    if(mapping==rt_regs)return rt_read(0,reg,width);
    if(additional_narrow_read)return additional_narrow_read(mapping,reg,width);
    T(width==1 || width==2);return get((const u8 *)mapping+reg,width);
}
void netlinux_host_mmio_narrow_write(volatile void *mapping,unsigned reg,u32 value,unsigned width)
{
    if(mapping==rt_regs) {rt_write(0,reg,value,width);return;}
    if(additional_narrow_write) {additional_narrow_write(mapping,reg,value,width);return;}
    T(width==1 || width==2);put((u8 *)mapping+reg,value,width);
}
