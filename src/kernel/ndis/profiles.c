/* Runtime resource description, not a binary/evidence allowlist.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "native.h"
static struct { bool used;uint8_t bus,dev,fn;struct ndis_hardware resources; } slots[NDIS_HOST_MAX];
bool ndis_qualified_package(const uint8_t hash[32],const struct pci_func *p,const uint8_t seal[32])
{
    /* Compatibility name for the existing query ABI: eligible for a functional
     * attempt, never proof of success. The installed gate verifies the bytes. */
    return hash && seal && p && p->class_code==2 && !p->subclass && !(p->header_type&0x7f);
}
const struct ndis_hardware *ndis_hardware_resources(const struct ntimage *image,const struct pci_func *p)
{
    if(!image || !p || !image->loaded || image->quarantined || !image->platform.user_host ||
       !image->platform.flag_table || !image->platform.flag_table->sealed ||
       p->class_code!=2 || p->subclass || (p->header_type&0x7f)) return 0;
    unsigned slot=0;
    while(slot<NDIS_HOST_MAX && slots[slot].used &&
          (slots[slot].bus!=p->bus || slots[slot].dev!=p->dev || slots[slot].fn!=p->fn)) slot++;
    if(slot==NDIS_HOST_MAX) return 0;
    if(!slots[slot].used) {
        struct ndis_hardware *q=&slots[slot].resources;
        q->name="installed INF";q->shared_mask=true;
        q->vendor=p->vendor;q->device=p->device;q->sub_vendor=p->sub_vendor;
        q->sub_device=p->sub_device;q->revision=p->revision;
        for(unsigned i=0;i<6;i++) q->bar_bytes[i]=pci_bar_bytes(p,i);
        /* PCI function mask writes are verified before any host runs. A device
         * that cannot mask fails its functional start; no shared-line fallback. */
        q->mask=ndis_native_pci_intx_mask;q->cause=ndis_native_pci_intx_cause;
        q->stop=ndis_native_no_idle_proof;
        slots[slot].bus=p->bus;slots[slot].dev=p->dev;slots[slot].fn=p->fn;slots[slot].used=true;
    }
    return &slots[slot].resources;
}
