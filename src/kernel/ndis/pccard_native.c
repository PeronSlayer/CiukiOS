/* Exact socket resource loans to the isolated host. GPL-2.0-only */
#include "pccard.h"
#include "native.h"
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
bool ndis_pccard_claim(struct ndis_native *n,int claim,uint32_t generation)
{
    if(!n || !n->pccard) return false;
    struct ndis_pccard *c=n->pccard;
    struct pcc_state state;
    if(pcc_cleanup_snapshot(c->device,c->generation,&state)) return false;
    for(unsigned i=0;i<PCC_RESOURCES;i++) {
        int h;uint32_t g;
        if(!pcc_resource_lease(c->device,c->generation,i,&h,&g) && h==claim && g==generation) return true;
    }
    return false;
}
int ndis_pccard_grants(struct ndis_native *n)
{
    struct ndis_pccard *c=n?n->pccard:NULL;
    if(!c || !c->configured || !pcc_owned(c->device,c->generation) ||
       pcc_snapshot(c->device,c->generation,&c->state) || !c->state.irq || c->state.irq>=16) return 0;
    n->nonpci=true;n->isa_id=c->identity;n->pci.irq_line=(uint8_t)c->state.irq;
    memset(&n->isa,0,sizeof(n->isa));n->isa.config=NDIS_CM_NO_CONFIG;
    n->isa.item[n->isa.count++]=(struct ndis_cm_item){NDIS_CM_IRQ,NDIS_CM_IRQ_LEVEL|NDIS_CM_IRQ_SHARE,0,c->state.irq,1};
    unsigned grant=0;uint32_t va=0x80000000u;
    for(unsigned i=0;i<PCC_RESOURCES;i++) {
        const struct pcc_resource *r=&c->state.resource[i];
        if(!r->start || r->end<r->start || !(r->flags&0x300u)) continue;
        unsigned type=(r->flags&0x100u)?NDIS_CM_IO:NDIS_CM_MEM;
        uint32_t bytes=r->end-r->start+1u;int h;uint32_t g;
        if(!bytes || pcc_resource_lease(c->device,c->generation,i,&h,&g)) return 0;
        n->isa.item[n->isa.count++]=(struct ndis_cm_item){(uint8_t)type,0,0,r->start,bytes};
        if(type==NDIS_CM_IO) {
            unsigned k=n->host.port_count;
            if(k>=sizeof(n->host.ports)/sizeof(n->host.ports[0]) || r->start>=65536 || bytes>65536-r->start) return 0;
            n->host.ports[k]=(struct arch_io_range){r->start,r->end+1};
            n->port_claim[k]=h;n->port_generation[k]=g;n->host.port_count++;
        } else {
            if(grant>=NDIS_HOST_MAPS || bytes>0xb0000000u-va || !ndis_user_grant_window(&n->memory,grant,h,g,r->start,bytes)) return 0;
            n->memory.grant[grant++].view.va=va;va+=bytes;
        }
    }
    return ndis_native_isa_setup(n); /* shared CM projection, distinct socket methods */
}
