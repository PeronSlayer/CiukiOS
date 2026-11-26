/* SPDX-License-Identifier: GPL-2.0-only */
#include "isa.h"
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wunused-variable"
#pragma clang diagnostic ignored "-Wunused-parameter"
#pragma clang diagnostic ignored "-Wunused-but-set-variable"
#pragma clang diagnostic ignored "-Wsign-compare"
#pragma clang diagnostic ignored "-Wmissing-field-initializers"
static void nlc_el3_write(u32,unsigned long);
#undef outw
#define outw(v,p) nlc_el3_write(v,p)
#include <ciuki_netport2/3com/3c509.c>

#include "native.h"
static void nlc_el3_write(u32 value,unsigned long port)
{
    struct nlc_linux *c=nlc_linux_active;
    if(c && port==c->owner->base+EL3_CMD && (value&0xf800)==SetIntrEnb) {
        if(value&0x7ff)c->desired_mask=value&0x7ff;
        value=SetIntrEnb; /* worker owns physical rearm */
    }
    nlc_isa_write(port,value,2);
}
static bool nlc_el3_idle(struct netif *d)
{
    u32 status=net_read(d,EL3_STATUS,2);
    if(status==0xffff || (status&CmdBusy))return false;
    /* Rx/Tx status is readable in window 4 without resetting the chip. */
    u32 flags=irq_save();net_write(d,EL3_CMD,SelectWindow|4,2);
    u32 diag=net_read(d,WN4_NETDIAG,2);
    net_write(d,EL3_CMD,SelectWindow|((status>>13)&7),2);irq_restore(flags);
    return diag!=0xffff && !(diag&0x0e00);
}
static int nlc_el3_probe(struct nlc_linux *c)
{
    if(el3_cards>=EL3_MAX_CARDS)return -ENODEV;
    struct pnp_dev p={.dev={.context=c},.port=c->owner->base,.irq=c->owner->pci.irq_line};
    int e=el3_pnp_probe(&p,&el3_pnp_ids[0]);
    if(!e)c->pci.driver_data=p.data;
    return e;
}
static void nlc_el3_remove(struct nlc_linux *c)
{
    struct net_device *n=c->netdev;
    for(int i=0;i<el3_cards;i++)if(el3_devs[i]==n) {
        el3_devs[i]=el3_devs[--el3_cards];el3_devs[el3_cards]=NULL;break;
    }
    el3_common_remove(n);c->pci.driver_data=NULL;
}
static int nlc_el3_guard(struct nlc_linux *c)
{
    u32 s=nlc_linux_read_raw(c,EL3_STATUS,2);
    return s==0xffff || (s&AdapterFailure) ? -EIO : 0;
}
static int nlc_el3_quiesce(struct nlc_linux *c)
{
    el3_down(c->netdev);
    for(unsigned i=0;i<1000;i++) {
        if(nlc_el3_idle(c->owner))return 0;
        nlc_linux_delay(1);
    }
    return -EIO;
}
static void nlc_el3_link(struct nlc_linux *c)
{
    if(el3_get_link(c->netdev))netif_carrier_on(c->netdev);else netif_carrier_off(c->netdev);
    c->owner->speed=10;c->owner->duplex=1;
}
static void nlc_el3_mask(struct nlc_linux *c,bool enable)
{
    u32 flags=irq_save();
    nlc_linux_write_raw(c,EL3_CMD,SetIntrEnb|(enable ? c->desired_mask : 0),2);
    irq_restore(flags);
}
static bool nlc_el3_irq(struct netif *d)
{
    struct nlc_linux *c=d->driver_context;u32 status=nlc_linux_read_raw(c,EL3_STATUS,2);
    if(status!=0xffff && !(status&IntLatch))return false;
    nlc_el3_mask(c,false);d->pending|=1;
    if(status==0xffff || (status&AdapterFailure))d->fault_pending=c->core.fault=true;
    return true; /* donor acknowledges in worker, no window change in top half */
}
const struct netif_driver nlc_net_3c509=NLC_NATIVE_DRIVER("3c509",NULL,16,0);
const struct nlc_port_ops nlc_3c509_port={.pio=true,.idle=nlc_el3_idle,.isa_probe=nlc_el3_probe,
    .isa_remove=nlc_el3_remove,.guard=nlc_el3_guard,.quiesce=nlc_el3_quiesce,
    .link=nlc_el3_link,.irq_top=nlc_el3_irq,.irq_mask=nlc_el3_mask};

bool nlc_3c509_id(const char *id)
{
    for(const struct pnp_device_id *p=el3_pnp_ids;p->id[0];p++) {
        bool same=true;
        for(unsigned i=0;i<8;i++) {
            unsigned a=(unsigned char)id[i],b=(unsigned char)p->id[i];
            if(a>='A' && a<='Z')a+='a'-'A';if(b>='A' && b<='Z')b+='a'-'A';
            if(a!=b) {same=false;break;}if(!a)break;
        }
        if(same)return true;
    }
    return false;
}
