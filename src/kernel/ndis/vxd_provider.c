/* Microsoft Virtual Device Adaptation Guide, Get_Sys_VM_Handle,
 * Get_PM_Int_Vector, VPICD_Convert_IRQ_To_Int; original Win98 PCCARD.VXD
 * services 0/1. See ndis-fullmac-host.md. SPDX-License-Identifier: GPL-2.0-only */
#include "vxd_provider.h"
#include "vxd.h"
#include <ciuki/kernel.h>
#include <ciuki/arch.h>
int ndis_vxd_provider_available(const struct ndis_vxd_provider *p,uint16_t device,uint16_t service)
{
    if(!p || !p->generation || !p->owned || !p->owned(p->context,p->generation)) return 0;
    if(p->available && !p->available(p->context,p->generation,device,service)) return 0;
    if(device==1 && service==3) return p->system_vm!=0;
    if(device==1 && service==0x44) return p->pm_vector!=0;
    if(device==3 && service==0x0d) return p->irq_vector!=0;
    if(device==0x97c && service==0) return p->card_version!=0;
    if(device==0x97c && service==1) return p->card_services!=0;
    return 0;
}
int ndis_vxd_provider_available_name(const struct ndis_vxd_provider *p,const char *name)
{
    static const uint16_t services[][2]={{1,3},{1,0x44},{3,0x0d},{0x97c,0},{0x97c,1}};
    if(!name) return 0;
    for(unsigned i=0;i<sizeof(services)/sizeof(*services);i++) {
        const char *n=vxd_register_host_export(services[i][0],services[i][1]);
        unsigned j=0;if(n) { while(n[j] && n[j]==name[j]) j++; }
        if(n && !n[j] && !name[j]) return ndis_vxd_provider_available(p,services[i][0],services[i][1]);
    }
    return 0;
}
int ndis_vxd_provider_call(const struct ndis_vxd_provider *p,uint16_t device,uint16_t service,struct trap_frame *frame)
{
    if(!frame || !ndis_vxd_provider_available(p,device,service)) return 0;
    struct trap_frame next=*frame;uint32_t value=0;bool ok=false;
    if(device==1 && service==3) {
        ok=p->system_vm(p->context,p->generation,&value);if(!value) ok=false;
        next.ebx=value;
    } else if(device==1 && service==0x44) {
        uint16_t selector=0;bool reflection=false;
        if(next.eax>255 || !next.ebx) return 0;
        ok=p->pm_vector(p->context,p->generation,next.ebx,(uint8_t)next.eax,&selector,&value,&reflection);
        next.ecx=selector;next.edx=value;next.eflags=(next.eflags&~0x40u)|(reflection?0x40u:0u);
    } else if(device==3 && service==0x0d) {
        uint8_t vector=0;
        if(!next.ebx) return 0;
        if(next.eax>15) return 0;
        ok=p->irq_vector(p->context,p->generation,next.ebx,next.eax,&vector);next.eax=vector;
    } else if(device==0x97c && service==0) {
        ok=p->card_version(p->context,p->generation,&value);next.eax=value;next.eflags&=~1u;
    } else if(device==0x97c && service==1) {
        struct ndis_vxd_card_call call={.function=(uint8_t)next.eax,.client=(uint16_t)next.edx,
            .bytes=(uint16_t)next.ecx,.callback=next.esi,.buffer=next.ebx};
        ok=p->card_services(p->context,p->generation,&call);
        next.eax=call.status;next.edx=(next.edx&0xffff0000u)|call.client;
        next.ecx=(next.ecx&0xffff0000u)|call.bytes;next.esi=call.callback;next.ebx=call.buffer;
        /* Original service ends with OR EAX,EAX; JZ success; STC. */
        uint32_t parity=call.status&255u;parity^=parity>>4;parity^=parity>>2;parity^=parity>>1;
        next.eflags=(next.eflags&~0x8c5u)|(call.status?1u:0x40u)|
            ((call.status>>24)&0x80u)|((~parity&1u)<<2);
    }
    if(!ok || !p->owned(p->context,p->generation)) return 0;
    *frame=next;return 1;
}
