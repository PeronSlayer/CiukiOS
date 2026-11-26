/* Bounded PCI SSB bus services for the BCM4401. See netport2-linux-units.md.
 * Register sequences follow Linux v6.12 drivers/ssb/{pci,main,scan}.c.
 * SSB sequences: Copyright 2005 Broadcom Corporation; Copyright 2006-2007
 * Michael Buesch.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "ssb.h"
static int bad(void) {nlc_linux_warn(true);return -EIO;}
static int window(struct ssb_bus *b,unsigned index)
{
    if(!b || index>=3)return bad();
    if(b->mapped==index)return 0;
    u32 expected=0x18000000+4096*index,actual;
    for(unsigned tries=0;tries<51;tries++) {
        if(pci_write_config_dword(b->host_pci,0x80,expected) ||
           pci_read_config_dword(b->host_pci,0x80,&actual))return bad();
        if(actual==expected) {b->mapped=index;return 0;}
        nlc_linux_delay(10);
    }
    return bad();
}
static void *address(const struct ssb_device *d,unsigned reg)
{
    struct nlc_linux *c=d ? d->dev->context : 0;
    if(!c || c!=nlc_linux_active || !d->bus || reg>=4096 || (reg&3) ||
       window(d->bus,d->core_index)) {bad();return 0;}
    return (u8 *)c->owner->mmio+reg;
}
u32 nlc_ssb_read(const struct ssb_device *d,unsigned reg)
{void *p=address(d,reg);return p ? nlc_linux_read(p,4) : UINT32_MAX;}
void nlc_ssb_write(struct ssb_device *d,unsigned reg,u32 v)
{void *p=address(d,reg);if(p)nlc_linux_write(v,p,4);}
static bool wait_bits(struct ssb_device *d,unsigned reg,u32 mask,bool set)
{
    for(unsigned i=0;i<1000;i++) {
        u32 v=nlc_ssb_read(d,reg);
        if(v==UINT32_MAX)break;
        if(set ? (v&mask)==mask : !(v&mask))return true;
        nlc_linux_delay(10);
    }
    bad();return false;
}
static u32 reject(struct ssb_device *d)
{return (nlc_ssb_read(d,0xff8)&0xf0000000)==0x10000000 ? 4 : 2;}
static void low(struct ssb_device *d,u32 v)
{nlc_ssb_write(d,0xf98,v);(void)nlc_ssb_read(d,0xf98);nlc_linux_delay(1);}
bool nlc_ssb_enabled(struct ssb_device *d)
{return (nlc_ssb_read(d,0xf98)&(0x10001|reject(d)))==0x10000;}
void nlc_ssb_disable(struct ssb_device *d,u32 flags)
{
    u32 v=nlc_ssb_read(d,0xf98),r=reject(d);
    if(v==UINT32_MAX) {bad();return;}
    if(v&1)return;
    if(v&0x10000) {
        nlc_ssb_write(d,0xf98,r|0x10000);
        if(!wait_bits(d,0xf98,r,true) || !wait_bits(d,0xf9c,4,false))return;
        bool initiator=!!(nlc_ssb_read(d,0xff8)&0x80);
        if(initiator) {
            v=nlc_ssb_read(d,0xf90);nlc_ssb_write(d,0xf90,v|0x02000000);
            if(!wait_bits(d,0xf90,0x01800000,false))return;
        }
        low(d,0x30001|r|flags);
        if(initiator)nlc_ssb_write(d,0xf90,nlc_ssb_read(d,0xf90)&~0x02000000u);
    }
    low(d,r|1|flags);
}
void nlc_ssb_enable(struct ssb_device *d,u32 flags)
{
    nlc_ssb_disable(d,flags);
    if(d->dev->context->core.fault)return;
    low(d,0x30001|flags);
    if(nlc_ssb_read(d,0xf9c)&1)nlc_ssb_write(d,0xf9c,0);
    u32 v=nlc_ssb_read(d,0xf90);
    if(v&0x60000)nlc_ssb_write(d,0xf90,v&~0x60000u);
    low(d,0x30000|flags);low(d,0x10000|flags);
    if(!nlc_ssb_enabled(d))bad();
}
int nlc_ssb_powerup(struct ssb_bus *b,bool dynamic)
{
    (void)dynamic;u32 in,out,enable;u16 status;
    struct pci_dev *p=b->host_pci;
    if(pci_read_config_dword(p,0xb0,&in) || pci_read_config_dword(p,0xb4,&out) ||
       pci_read_config_dword(p,0xb8,&enable))return bad();
    if(!(in&0x40)) {
        if(pci_write_config_dword(p,0xb4,out|0xc0) ||
           pci_write_config_dword(p,0xb8,enable|0xc0))return bad();
        nlc_linux_sleep(1);
        if(pci_write_config_dword(p,0xb4,(out|0x40)&~0x80u))return bad();
        nlc_linux_sleep(5);
    }
    if(pci_read_config_word(p,PCI_STATUS,&status) ||
       pci_write_config_word(p,PCI_STATUS,status&~0x800u))return bad();
    return 0;
}
int nlc_ssb_irq(struct ssb_pcicore *pc,struct ssb_device *d)
{
    if(!pc || !pc->dev || !d)return bad();
    struct ssb_device *p=pc->dev;struct ssb_bus *b=d->bus;u32 v;int e=0;
    /* The native top half can access the MAC concurrently. Keep its window
     * stable throughout this short routing/configuration transaction. */
    u32 flags=irq_save();
    if(p->id.revision>=6) {
        if(pci_read_config_dword(b->host_pci,0x94,&v) ||
           pci_write_config_dword(b->host_pci,0x94,v|BIT(d->core_index+8)))e=bad();
    } else {
        u32 flag=nlc_ssb_read(d,0xf18)&63;
        v=nlc_ssb_read(p,0xf94);
        if(flag>=32)e=bad();else nlc_ssb_write(p,0xf94,v|BIT(flag));
    }
    if(!e && !pc->setup_done) {
        v=nlc_ssb_read(p,0x108);nlc_ssb_write(p,0x108,v|12);
        if(p->id.revision<5) {
            v=nlc_ssb_read(p,0xfa8);nlc_ssb_write(p,0xfa8,(v&~0x77u)|0x32);
            nlc_ssb_write(p,0x50,0xfd8);(void)nlc_ssb_read(p,0x50);
            nlc_ssb_write(p,0x54,0);(void)nlc_ssb_read(p,0x54);
        } else if(p->id.revision>=11) {
            v=nlc_ssb_read(p,0x108);nlc_ssb_write(p,0x108,v|0x20);
        }
        pc->setup_done=true;
    }
    if(window(b,d->core_index))e=bad();
    irq_restore(flags);return e;
}
static u8 crc_byte(u8 crc,u8 value)
{
    crc^=value;
    for(unsigned i=0;i<8;i++)crc=(crc>>1)^((crc&1) ? 0xabu : 0);
    return crc;
}
struct ssb_bus *nlc_ssb_probe(struct pci_dev *p)
{
    if(!p || !p->dev.context->owner->mmio || pci_enable_device(p))return 0;
    struct ssb_bus *b=nlc_linux_alloc(sizeof(*b),true);if(!b)return 0;
    b->host_pci=p;b->bustype=SSB_BUSTYPE_PCI;b->mapped=UINT32_MAX;
    p->dev.context->bus_private=b;
    if(pci_read_config_dword(p,0x80,&b->original_window) || nlc_ssb_powerup(b,false))goto fail;
    for(unsigned i=0;i<3;i++) {
        if(window(b,i))goto fail;
        struct ssb_device *d=&b->cores[i];
        *d=(struct ssb_device){.bus=b,.dev=&p->dev,.dma_dev=&p->dev,.core_index=i,.irq=p->irq};
        u32 id=nlc_ssb_read(d,0xffc);
        if(id==UINT32_MAX || (id>>16)!=SSB_VENDOR_BROADCOM)goto fail;
        d->id=(struct ssb_device_id){.vendor=(u16)(id>>16),.coreid=(u16)((id&0x8ff0)>>4),
            .revision=(u8)((id&15)|((id&0x7000)>>8))};
        if(d->id.coreid==SSB_DEV_ETHERNET) {if(b->ethernet)goto fail;b->ethernet=d;}
        else if(d->id.coreid==0x804) {if(b->pcicore.dev)goto fail;b->pcicore.dev=d;}
        else if(d->id.coreid!=0x805)goto fail;
    }
    if(!b->ethernet || !b->pcicore.dev || window(b,b->ethernet->core_index))goto fail;
    u16 rom[64];u8 crc=0xff;
    for(unsigned i=0;i<64;i++) {
        rom[i]=(u16)nlc_linux_read((u8 *)p->dev.context->owner->mmio+0x1000+i*2,2);
        crc=crc_byte(crc,(u8)rom[i]);if(i<63)crc=crc_byte(crc,(u8)(rom[i]>>8));
    }
    if((u8)(crc^0xff)!=(rom[63]>>8) || ((u8)rom[63]!=1 && (u8)rom[63]!=2))goto fail;
    for(unsigned i=0;i<3;i++) {
        b->sprom.et0mac[2*i]=(u8)(rom[0x27+i]>>8);b->sprom.et0mac[2*i+1]=(u8)rom[0x27+i];
        b->sprom.et1mac[2*i]=(u8)(rom[0x2a+i]>>8);b->sprom.et1mac[2*i+1]=(u8)rom[0x2a+i];
    }
    b->sprom.et0phyaddr=rom[0x2d]&31;b->sprom.et1phyaddr=(rom[0x2d]>>5)&31;
    b->sprom.boardflags_lo=rom[0x39]==0xffff ? 0 : rom[0x39];
    if(!is_valid_ether_addr(b->sprom.et0mac))goto fail;
    /* Linux ssb_pcicore_init: enable the bridge before DMA can reach PCI,
     * repair its SPROM shadow core selector, and begin with routing off. */
    struct ssb_device *pc=b->pcicore.dev;
    if(!nlc_ssb_enabled(pc))nlc_ssb_enable(pc,0);
    if(p->dev.context->core.fault || window(b,pc->core_index))goto fail;
    void *shadow=(u8 *)p->dev.context->owner->mmio+0x800;
    u16 selector=(u16)nlc_linux_read(shadow,2);
    if(selector==0xffff)goto fail;
    u16 next=(selector&0xfff)|(pc->core_index<<12);
    if(selector!=next)nlc_linux_write(next,shadow,2);
    if(nlc_linux_read(shadow,2)!=next)goto fail;
    nlc_ssb_write(pc,0xf94,0);
    if(window(b,b->ethernet->core_index))goto fail;
    return b;
fail:
    nlc_ssb_restore(b);nlc_linux_free(b);p->dev.context->bus_private=0;return 0;
}
int nlc_ssb_restore(struct ssb_bus *b)
{
    u32 value;
    if(pci_write_config_dword(b->host_pci,0x80,b->original_window) ||
       pci_read_config_dword(b->host_pci,0x80,&value) || value!=b->original_window)return bad();
    b->mapped=UINT32_MAX;return 0;
}
struct mii_bus *nlc_ssb_mdio_alloc(void)
{return nlc_linux_mdio_alloc(&nlc_linux_active->pci.dev);}
int nlc_ssb_mdio_register(struct mii_bus *b)
{
    struct ssb_bus *bus=nlc_linux_active->bus_private;
    if(!bus || bus->mii)return -EBUSY;
    nlc_linux_active->legacy_copper=true;
    int e=nlc_linux_mdio_register(b->parent,b);
    if(!e)bus->mii=b;
    return e;
}
void nlc_ssb_mdio_unregister(struct mii_bus *b)
{
    struct ssb_bus *bus=nlc_linux_active->bus_private;
    if(!bus || bus->mii!=b || b->phy.attached_dev || b->phy.started) {bad();return;}
    bus->mii=0;
}
struct phy_device *nlc_ssb_phy_connect(struct net_device *n,const char *id,void (*adjust)(struct net_device *),int mode)
{
    struct ssb_bus *bus=n->context->bus_private;
    struct mii_bus *b=bus ? bus->mii : 0;char expected[MII_BUS_ID_SIZE+3];
    if(!b)return ERR_PTR(-ENODEV);
    snprintf(expected,sizeof(expected),PHY_ID_FMT,b->id,b->phy.mdio.addr);
    if(strncmp(id,expected,sizeof(expected)))return ERR_PTR(-ENODEV);
    int e=nlc_phy_connect(n,&b->phy,adjust,mode);
    return e ? ERR_PTR(e) : &b->phy;
}
