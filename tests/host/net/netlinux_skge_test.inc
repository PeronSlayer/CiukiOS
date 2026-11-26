/* Yukon register/DMA model, independent of the compiled donor unit.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "../../../src/kernel/drivers/netlinux/marvell.h"
#include "../../../third_party/linux-netport2-6.12/marvell/skge.h"
static struct {
    u8 regs[0x4000];u16 phy[2][32];u32 tx[2],rx[2],cause;
    unsigned ports,transfers[2],acks,phy_reads,sp_reads;
    bool hold_tx,hold_stop,hold_mdio,missing;
} mv;
static struct netif mv_endpoint;
static unsigned mv_gma(unsigned port,unsigned reg) {return 0x2800+port*0x1000+reg;}
static u32 mv_mib_get(unsigned port,unsigned reg)
{unsigned off=mv_gma(port,reg);return get(mv.regs+off,2)|(get(mv.regs+off+4,2)<<16);}
static void mv_mib_add(unsigned port,unsigned reg,unsigned amount)
{u32 value=mv_mib_get(port,reg)+amount;unsigned off=mv_gma(port,reg);put(mv.regs+off,value,2);put(mv.regs+off+4,value>>16,2);}
static u32 mv_read(void *cookie,unsigned reg,unsigned width)
{
    (void)cookie;T(reg+width<=sizeof(mv.regs));
    if(mv.missing)return width==1 ? 0xff : width==2 ? 0xffff : UINT32_MAX;
    if(reg==B0_SP_ISRC) {T(width==4);mv.sp_reads++;put(mv.regs+B0_IMSK,0,4);return mv.cause;}
    if(reg==B0_ISRC)return mv.cause;
    return get(mv.regs+reg,width);
}
static void mv_write(void *cookie,unsigned reg,u32 value,unsigned width)
{
    (void)cookie;T(reg+width<=sizeof(mv.regs));T(reg!=B0_SP_ISRC);
    if(mv.missing)return;
    for(unsigned port=0;port<2;port++) {
        if(reg==mv_gma(port,GM_SMI_CTRL)) {
            T(width==2);unsigned r=(value>>6)&31,phy=value>>11;
            if(mv.hold_mdio) {put(mv.regs+reg,GM_SMI_CT_BUSY,2);return;}
            T(phy==PHY_ADDR_MARV);
            if(value&GM_SMI_CT_OP_RD) {
                put(mv.regs+mv_gma(port,GM_SMI_DATA),mv.phy[port][r],2);
                value=GM_SMI_CT_RD_VAL;mv.phy_reads++;
                if(r==PHY_MARV_INT_STAT) {
                    mv.phy[port][r]=0;
                    if(!mv.phy[0][r] && !mv.phy[1][r])mv.cause&=~IS_EXT_REG;
                }
            } else {
                mv.phy[port][r]=(u16)get(mv.regs+mv_gma(port,GM_SMI_DATA),2);
                if(r==0) {
                    if((mv.phy[port][r]&BMCR_ANRESTART) &&
                       (mv.phy[port][PHY_MARV_PHY_STAT]&PHY_M_PS_LINK_UP)) {
                        mv.phy[port][PHY_MARV_INT_STAT]|=PHY_M_IS_AN_COMPL;mv.cause|=IS_EXT_REG;
                    }
                    mv.phy[port][r]&=~(BMCR_RESET|BMCR_ANRESTART);
                }
                value=0;
            }
        }
        for(unsigned tx=0;tx<2;tx++) {
            unsigned q=tx ? (port ? Q_XA2 : Q_XA1) : (port ? Q_R2 : Q_R1);
            u32 bit=tx ? (port ? IS_XA2_F : IS_XA1_F) : (port ? IS_R2_F : IS_R1_F);
            if(reg==Q_ADDR(q,Q_DA_L)) {if(tx)mv.tx[port]=value;else mv.rx[port]=value;}
            if(reg==Q_ADDR(q,Q_CSR)) {
                u32 old=get(mv.regs+reg,4);
                if(value&CSR_IRQ_CL_F) {mv.cause&=~bit;mv.acks++;}
                if(value&(CSR_SET_RESET|CSR_STOP)) {
                    if(!mv.hold_stop)old=CSR_SV_IDLE;
                } else if(value&CSR_START)old&=~CSR_SV_IDLE;
                put(mv.regs+reg,old,4);
                if(!tx || !(value&CSR_START) || mv.hold_tx)return;
                for(unsigned count=0;count<8;count++) {
                    struct skge_tx_desc *d=bus_pointer(mv.tx[port],32);
                    if(!(d->control&BMU_OWN))break;
                    unsigned bytes=d->control&BMU_BBC;T(bytes>=60 && bytes<=1514 && !d->dma_hi);
                    T((d->control&(BMU_STF|BMU_EOF))==(BMU_STF|BMU_EOF));
                    memcpy(model.frame,bus_pointer(d->dma_lo,bytes),bytes);
                    d->control&=~BMU_OWN;mv.transfers[port]++;mv.cause|=bit;
                    mv_mib_add(port,GM_TXO_OK_LO,bytes);mv_mib_add(port,GM_TXF_UC_OK,1);
                    mv.tx[port]=d->next_offset;
                }
                put(mv.regs+Q_ADDR(q,Q_DA_L),mv.tx[port],4);return;
            }
        }
    }
    put(mv.regs+reg,value,width);
}
static u32 mv_mmio_read(void *cookie,volatile void *mapping,unsigned reg)
{T(mapping==mv.regs);return mv_read(cookie,reg,4);}
static void mv_mmio_write(void *cookie,volatile void *mapping,unsigned reg,u32 value)
{T(mapping==mv.regs);mv_write(cookie,reg,value,4);}
static u32 mv_narrow_read(const volatile void *mapping,unsigned reg,unsigned width)
{T(mapping==mv.regs);return mv_read(0,reg,width);}
static void mv_narrow_write(volatile void *mapping,unsigned reg,u32 value,unsigned width)
{T(mapping==mv.regs);mv_write(0,reg,value,width);}
static void mv_init_model(unsigned chip,unsigned ports,bool fiber)
{
    init();nlc_linux_release(&context);nlc_linux_leave(&context);
    memset(&mv,0,sizeof(mv));memset(&mv_endpoint,0,sizeof(mv_endpoint));mv.ports=ports;
    device.driver=&nlc_net_skge;device.pci.vendor=0x11ab;device.pci.device=0x4320;
    device.pci.class_code=2;device.pci.command=2;device.pci.bar[0]=0xf0000000;
    device.mmio=mv.regs;device.mmio_phys=0xf0000000;device.running=true;device.generation=1;
    device.io.read_mmio=mv_mmio_read;device.io.write_mmio=mv_mmio_write;
    put(model.config+4,6,2);model.config[0x0c]=8;
    put(mv.regs+B2_CHIP_ID,chip,1);put(mv.regs+B2_MAC_CFG,0x30|(ports==1 ? CFG_SNG_MAC : 0),1);
    put(mv.regs+B2_E_0,32,1);put(mv.regs+B2_E_1,SK_PHY_MARV_COPPER,1);
    put(mv.regs+B2_PMD_TYP,fiber ? 'S' : 'T',1);
    for(unsigned port=0;port<2;port++) {
        const u8 mac[]={0x52,0x54,0,0x12,0x34,(u8)(0x56+port)};
        memcpy(mv.regs+B2_MAC_1+port*8,mac,6);
        for(unsigned tx=0;tx<2;tx++) {
            unsigned q=tx ? (port ? Q_XA2 : Q_XA1) : (port ? Q_R2 : Q_R1);
            put(mv.regs+Q_ADDR(q,Q_CSR),CSR_SV_IDLE,4);
        }
        mv.phy[port][PHY_MARV_PHY_STAT]=PHY_M_PS_LINK_UP|PHY_M_PS_SPDUP_RES|PHY_M_PS_SPEED_1000|PHY_M_PS_FULL_DUP;
        mv.phy[port][PHY_MARV_INT_STAT]=PHY_M_IS_AN_COMPL;
    }
    additional_narrow_read=mv_narrow_read;additional_narrow_write=mv_narrow_write;
}
static void mv_setup(unsigned chip,unsigned ports,bool fiber)
{
    mv_init_model(chip,ports,fiber);
    T(nlc_net_skge.match(&device.pci));T(!nlc_linux_init(&context,&device));
    device.driver_context=&context;context.port=&nlc_skge_port;context.native=true;
    context.registers.read=mv_read;context.registers.write=mv_write;
    T(!nlc_linux_enter(&context));const struct pci_driver *driver=context.port->driver();
    const struct pci_device_id *id=driver->id_table;
    while(id->vendor && (id->vendor!=device.pci.vendor || id->device!=device.pci.device))id++;
    T(id->vendor && !driver->probe(&context.pci,id));context.probed=true;
    T(context.registered && !!context.netdevs[1]==(ports==2));
    nlc_linux_leave(&context);
    if(ports==2) {
        device.sibling=&mv_endpoint;mv_endpoint.generation=1;mv_endpoint.running=true;
        mv_endpoint.io=device.io;mv_endpoint.driver_context=&device;
        memcpy(mv_endpoint.address,context.netdevs[1]->dev_addr,6);
    }
    int e=nlc_native_start(&device);
    if(e)fprintf(stderr,"mv start %d fault=%u ports=%u\n",e,context.core.fault,ports);
    T(!e);T(mapped()==4*ports && !context.core.fault);
    for(unsigned port=0;port<ports;port++) {
        context.netdev=context.netdevs[port];
        T(nlc_native_link(&device)==NET_LINK_UP);
        T(nlc_native_endpoint(&context)->speed==1000 && nlc_native_endpoint(&context)->duplex==2);
    }
    context.netdev=context.netdevs[0];
}
static void mv_receive(unsigned port,const u8 *frame,unsigned bytes,u32 errors)
{
    struct skge_rx_desc *d=bus_pointer(mv.rx[port],32);
    T(d->control&BMU_OWN);T(!d->dma_hi && (d->control&BMU_BBC)==1536);
    memcpy(bus_pointer(d->dma_lo,bytes),frame,bytes);
    d->status=(bytes<<16)|GMR_FS_RX_OK|errors;d->control=BMU_STF|BMU_EOF|bytes;
    mv.rx[port]=d->next_offset;mv.cause|=port ? IS_R2_F : IS_R1_F;
    put(mv.regs+Q_ADDR(port ? Q_R2 : Q_R1,Q_DA_L),mv.rx[port],4);
    mv_mib_add(port,GM_RXO_OK_LO,bytes);mv_mib_add(port,GM_RXF_UC_OK,1);
}
static void mv_tests(unsigned chip,unsigned ports,bool fiber)
{
    mv_setup(chip,ports,fiber);u8 frame[1514],out[1514];memset(frame,0x5a,sizeof(frame));frame[0]=0x52;
    for(unsigned i=0;i<40;i++) {
        unsigned bytes=i&1 ? sizeof(frame) : 60;
        for(unsigned port=0;port<ports;port++) {
            frame[1]=(u8)port;context.netdev=context.netdevs[port];
            T(!nlc_native_transmit(&device,frame,bytes));
            T(mv.transfers[port]==i+1 && !memcmp(model.frame,frame,bytes));
            mv_receive(port,frame,bytes,0);
        }
        context.netdev=context.netdevs[0];T(nlc_native_interrupt(&device));
        /* Reverse dequeue order proves separation, even with both queued. */
        for(unsigned port=ports;port-- >0;) {
            context.netdev=context.netdevs[port];
            T(nlc_native_poll(&device,out)==(int)bytes);T(out[1]==port);
            T(!nlc_native_poll(&device,out));
            struct netif *d=nlc_native_endpoint(&context);
            T(d->stats.tx_completed==i+1);
            for(unsigned slot=0;slot<4;slot++)T(!d->tx_used[slot]);
        }
    }
    for(unsigned port=0;port<ports;port++) {
        context.netdev=context.netdevs[port];
        mv.phy[port][PHY_MARV_PHY_STAT]&=~PHY_M_PS_LINK_UP;
        mv.phy[port][PHY_MARV_INT_STAT]=PHY_M_IS_LST_CHANGE;mv.cause|=IS_EXT_REG;
        T(nlc_native_interrupt(&device));T(!nlc_native_poll(&device,out));
        T(nlc_native_link(&device)==NET_LINK_DOWN);
        mv.phy[port][PHY_MARV_PHY_STAT]|=PHY_M_PS_LINK_UP;
        mv.phy[port][PHY_MARV_INT_STAT]=PHY_M_IS_AN_COMPL;
        T(nlc_native_link(&device)==NET_LINK_UP);
        T(!nlc_native_promiscuous(&device,true));
        T(!(get(mv.regs+mv_gma(port,GM_RX_CTRL),2)&(GM_RXCR_UCF_ENA|GM_RXCR_MCF_ENA)));
        T(!nlc_native_promiscuous(&device,false));
        mv_receive(port,frame,60,GMR_FS_CRC_ERR);T(!nlc_native_poll(&device,out));
        T(context.netdev->stats.rx_crc_errors==1);
    }
    context.netdev=context.netdevs[0];T(mv.acks && mv.sp_reads && mv.phy_reads);
    T(!nlc_native_stop(&device));T(!allocations && !mapped() && !context.core.fault);
    T(!device.driver_context);additional_narrow_read=0;additional_narrow_write=0;
}
static void mv_fault_tests(unsigned kind)
{
    mv_setup(CHIP_ID_YUKON_LITE,2,false);u8 out[1514];
    u32 *word=0,saved=0;
    if(kind==0) {
        struct skge_rx_desc *d=bus_pointer(mv.rx[1],32);word=&d->dma_lo;saved=*word;*word+=1;
        T(nlc_native_poll(&device,out)==-EIO);
    } else if(kind==1) {
        mv.hold_stop=true;T(nlc_native_stop(&device)==-EIO);
    } else if(kind==2) {
        mv.missing=true;T(nlc_native_interrupt(&device));
    } else if(kind==3) {
        mv.hold_mdio=true;T(nlc_native_link(&device)==NET_LINK_UNKNOWN);
    } else {
        word=(u32 *)(mv.regs+Q_ADDR(Q_XA2,Q_DA_L));saved=*word;*word=0;
        T(nlc_native_poll(&device,out)==-EIO);
    }
    T(context.core.fault && device.fault_pending && mapped()==8 && allocations);
    unsigned retained=allocations;T(nlc_native_stop(&device)==-EIO);
    T(allocations==retained && device.driver_context==&context);
    /* Fixture-only repair; production exposes no fault-clear operation. */
    if(word)*word=saved;
    mv.hold_stop=mv.missing=mv.hold_mdio=false;context.core.fault=false;device.fault_pending=false;
    T(!nlc_native_stop(&device));T(!mapped() && !allocations);
    additional_narrow_read=0;additional_narrow_write=0;
}
