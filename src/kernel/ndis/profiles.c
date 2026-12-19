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
    unsigned slot=NDIS_HOST_MAX,free_slot=NDIS_HOST_MAX;
    for(unsigned i=0;i<NDIS_HOST_MAX;i++) {
        if(!slots[i].used) { if(free_slot==NDIS_HOST_MAX) free_slot=i;continue; }
        if(slots[i].bus==p->bus && slots[i].dev==p->dev && slots[i].fn==p->fn) { slot=i;break; }
    }
    if(slot==NDIS_HOST_MAX) slot=free_slot;
    if(slot==NDIS_HOST_MAX) return 0;
    if(!slots[slot].used) {
        struct ndis_hardware *q=&slots[slot].resources;
        q->name="installed INF";q->shared_mask=true;
        q->vendor=p->vendor;q->device=p->device;q->sub_vendor=p->sub_vendor;
        q->sub_device=p->sub_device;q->revision=p->revision;
        /* PCI function mask writes are verified before any host runs. A device
         * that cannot mask fails its functional start; no shared-line fallback. */
        q->mask=ndis_native_pci_intx_mask;q->cause=ndis_native_pci_intx_cause;
        q->stop=ndis_native_no_idle_proof;
        slots[slot].bus=p->bus;slots[slot].dev=p->dev;slots[slot].fn=p->fn;slots[slot].used=true;
    }
    /* A cleanly retired CardBus insertion can be replaced at the same
     * BDF by a different card. Never inherit its old identity/apertures. */
    struct ndis_hardware *q=&slots[slot].resources;
    q->vendor=p->vendor;q->device=p->device;q->sub_vendor=p->sub_vendor;
    q->sub_device=p->sub_device;q->revision=p->revision;
    for(unsigned i=0;i<6;i++) q->bar_bytes[i]=pci_bar_bytes(p,i);
    return &slots[slot].resources;
}
void ndis_hardware_retire(const struct pci_func *p,const struct ndis_hardware *resources)
{
    if(!p || !resources) return;
    for(unsigned i=0;i<NDIS_HOST_MAX;i++)
        if(slots[i].used && &slots[i].resources==resources && slots[i].bus==p->bus &&
           slots[i].dev==p->dev && slots[i].fn==p->fn) { slots[i].used=false;return; }
}
