/* Original-unit MMIO/MDIO model, independent register literals.
 * SPDX-License-Identifier: GPL-2.0-only */
static u32 nf_regs[4096/4];
static u16 nf_phy[32];
static unsigned nf_format,nf_tx_cursor,nf_rx_cursor,nf_transfers;
static u32 *nf_desc(bool tx,unsigned slot)
{
    return bus_pointer(nf_regs[(tx?0x100:0x104)/4]+slot*(nf_format==3?16:8),nf_format==3?16:8);
}
static u32 nf_buffer(u32 *d) {if(nf_format==3) {T(!d[0]);return d[1];}return d[0];}
static u32 *nf_flags(u32 *d) {return d+(nf_format==3?3:1);}
static u32 nf_read(void *cookie,volatile void *mapping,unsigned reg)
{
    (void)cookie;T(mapping==nf_regs && !(reg&3) && reg<4096);
    u32 v=nf_regs[reg/4];
    if(reg>=0x280 && reg<=0x2d0)nf_regs[reg/4]=0;
    return v;
}
static void nf_write(void *cookie,volatile void *mapping,unsigned reg,u32 value)
{
    (void)cookie;T(mapping==nf_regs && !(reg&3) && reg<4096);
    if(!reg || reg==0x180) {nf_regs[reg/4]&=~value;return;}
    if(reg==0x88 || reg==0x98)return;
    if(reg==0x190) {
        if(value==0x8000) {nf_regs[reg/4]=0;return;}
        nf_regs[reg/4]=value&~0x8000u;
        unsigned phy=(value>>5)&31,r=value&31;
        if(phy!=1) {nf_regs[0x180/4]|=1;nf_regs[0x194/4]=0xffff;return;}
        if(value&0x400) {
            nf_phy[r]=(u16)nf_regs[0x194/4];
            if(!r)nf_phy[r]&=~(0x8000u|0x0200u);
        } else nf_regs[0x194/4]=nf_phy[r];
        return;
    }
    nf_regs[reg/4]=value;
    if(reg==0x144) {
        if(value&0x10)nf_tx_cursor=nf_rx_cursor=0;
        if(value&2)nf_regs[0x130/4]=0x80000000;
        if((value&1) && (nf_regs[0x84/4]&1))for(unsigned i=0;i<4;i++) {
            u32 *d=nf_desc(true,nf_tx_cursor),*f=nf_flags(d);
            if(!(*f&0x80000000))break;
            unsigned length=(*f&(nf_format==1?0xffff:0x3fff))+1;
            T(length>=60 && length<=1514 && (get(model.config+4,2)&4));
            memcpy(model.frame,bus_pointer(nf_buffer(d),length),length);
            *f&=~0x80000000u;nf_transfers++;nf_tx_cursor=(nf_tx_cursor+1)%4;nf_regs[0]|=16;
        }
    }
}
static void nf_poll(void)
{
    for(unsigned i=0;i<NLC_CALLBACKS;i++)if(context.core.napi[i])
        T(nlc_napi_poll(context.core.napi[i],8)>=0);
    T(!context.core.fault);
}
static void forcedeth_tests(unsigned id)
{
    init();nlc_linux_release(&context);nlc_linux_leave(&context);
    memset(nf_regs,0,sizeof(nf_regs));memset(nf_phy,0,sizeof(nf_phy));
    nf_format=id==0x01c3 || id==0x0066 || id==0x00d6 ? 1 :
        id==0x0086 || id==0x008c || id==0x00e6 || id==0x00df ? 2 : 3;
    nf_transfers=0;device.driver=&net_forcedeth;
    device.mmio=nf_regs;device.mmio_phys=0xf0000000;
    device.pci.vendor=0x10de;device.pci.device=(u16)id;device.pci.command=2;
    device.io.read_mmio=nf_read;device.io.write_mmio=nf_write;put(model.config+4,2,2);
    nf_regs[0x188/4]=0x123456;nf_regs[0x184/4]=8;nf_regs[0x180/4]=15;
    nf_regs[0xa8/4]=0x00123456;nf_regs[0xac/4]=0x5254;
    nf_phy[1]=0x782c;nf_phy[2]=0x1234;nf_phy[3]=0x5678;nf_phy[4]=1;nf_phy[5]=0x5e1;
    T(!nlc_linux_init(&context,&device));T(!nlc_linux_enter(&context));
    const struct pci_driver *driver=nlc_forcedeth_driver();
    const struct pci_device_id *match=driver->id_table;
    while(match->vendor && match->device!=id)match++;
    T(match->device==id);int probe=driver->probe(&context.pci,match);if(probe)fprintf(stderr,"forcedeth %x probe %d fault %u alloc %u\n",id,probe,context.core.fault,allocations);T(!probe);
    struct net_device *n=context.netdev;T(n && n->registered && !context.core.fault);
    /* Copied-frame producer does not offer checksum, SG, VLAN or TSO. */
    if(n->netdev_ops->ndo_set_features)T(!n->netdev_ops->ndo_set_features(n,0));
    n->features=n->hw_features=0;n->running=true;
    T(!n->netdev_ops->ndo_open(n));T(!context.core.fault && n->carrier && !n->queue_stopped);
    put(model.config+4,6,2); /* native owner enables DMA after published rings */
    T(nf_regs[0x108/4]==0x70003);T(mapped()==7);T(context.interrupt!=0);
    uint8_t frame[60];for(unsigned i=0;i<sizeof(frame);i++)frame[i]=(u8)(i+1);
    frame[12]=8;frame[13]=0;
    for(unsigned repeat=0;repeat<32;repeat++) {
        struct sk_buff *s=nlc_linux_alloc_skb(n,sizeof(frame));T(s);
        memcpy(nlc_linux_skb_put(s,sizeof(frame)),frame,sizeof(frame));
        T(n->netdev_ops->ndo_start_xmit(s,n)==NETDEV_TX_OK);
        T(nf_transfers==repeat+1 && !memcmp(frame,model.frame,sizeof(frame)));
        T(context.interrupt(11,context.irq_cookie)==IRQ_HANDLED);
        T(mapped()==8); /* deferred TX completion */
        nf_poll();T(mapped()==7 && !n->queue_bytes && !n->queue_packets);
        u32 *d=nf_desc(false,nf_rx_cursor);T(*nf_flags(d)&0x80000000);
        memcpy(bus_pointer(nf_buffer(d),sizeof(frame)),frame,sizeof(frame));
        *nf_flags(d)=(nf_format==1?0x10000:0x20000000)|sizeof(frame);
        nf_rx_cursor=(nf_rx_cursor+1)%8;nf_regs[0]|=2;
        T(context.interrupt(11,context.irq_cookie)==IRQ_HANDLED);T(!context.core.rx_count);
        nf_poll();uint8_t output[1514];T(nlc_rx_copy(&context.core,output,sizeof(output))==60);
        T(!memcmp(output,frame,60));
    }
    nf_phy[1]&=~4u;nf_regs[0x180/4]|=8;nf_regs[0]|=0x40;
    T(context.interrupt(11,context.irq_cookie)==IRQ_HANDLED);nf_poll();T(!n->carrier);
    nf_phy[1]|=4;nf_regs[0x180/4]|=8;nf_regs[0]|=0x40;
    T(context.interrupt(11,context.irq_cookie)==IRQ_HANDLED);nf_poll();T(n->carrier);
    T(driver->driver.pm && !driver->driver.pm->suspend(&context.pci.dev));
    T(n->detached && n->queue_stopped && !mapped() && !context.interrupt);
    T(!driver->driver.pm->resume(&context.pci.dev));
    T(!n->detached && n->carrier && mapped()==7 && context.interrupt);
    T(!context.core.rx_count && !n->queue_bytes);
    T(!n->netdev_ops->ndo_stop(n));n->running=false;
    driver->remove(&context.pci);T(!context.netdev && !context.core.fault);
    nlc_linux_release(&context);T(!allocations);nlc_linux_leave(&context);
}
