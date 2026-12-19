/* Hardware resources are measured, not selected by an evidence oracle.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "src/kernel/ndis/native.h"
#include <assert.h>
#include <stdio.h>
static unsigned measured;
static uint32_t replacement_extent=4096;
uint32_t pci_bar_bytes(const struct pci_func *p,unsigned bar)
{ assert(p && bar<6);measured++;return bar==1?32:bar==0?replacement_extent:0; }
bool ndis_native_pci_intx_mask(struct ndis_native *n,bool mask) { (void)n;(void)mask;return true; }
int ndis_native_pci_intx_cause(struct ndis_native *n) { (void)n;return 0; }
bool ndis_native_no_idle_proof(struct ndis_native *n) { (void)n;return false; }
int main(void)
{
    struct pci_func p={.bus=0,.dev=3,.vendor=0x1234,.device=0x5678,.revision=7,.class_code=2};
    uint8_t hash[32]={0},seal[32]={0};
    assert(ndis_qualified_package(hash,&p,seal));hash[0]=7;seal[1]=8;
    assert(ndis_qualified_package(hash,&p,seal));p.revision=99;assert(ndis_qualified_package(hash,&p,seal));
    p.sub_vendor=0x9999;p.sub_device=0x1234;assert(ndis_qualified_package(hash,&p,seal));
    struct ndis_flag_table flags={.sealed=true};
    struct ntimage image={.loaded=true,.platform={.user_host=true,.flag_table=&flags}};
    const struct ndis_hardware *a=ndis_hardware_resources(&image,&p);
    assert(a && a->bar_bytes[0]==4096 && a->bar_bytes[1]==32 && measured==6);
    assert(ndis_hardware_resources(&image,&p)==a && measured==12);
    p.vendor=0x4321;p.device=0x8765;p.revision=3;replacement_extent=8192;
    assert(ndis_hardware_resources(&image,&p)==a && measured==18);
    assert(a->vendor==p.vendor && a->device==p.device && a->revision==3 && a->bar_bytes[0]==8192);
    p.dev=4;const struct ndis_hardware *b=ndis_hardware_resources(&image,&p);assert(b!=a && measured==24);
    /* A cleanly released host does not consume a profile for every BDF it
     * ever occupied. A different owner/BDF cannot release this profile. */
    struct pci_func previous=p;previous.dev=3;
    ndis_hardware_retire(&p,a);assert(ndis_hardware_resources(&image,&previous)==a);
    ndis_hardware_retire(&previous,a);
    assert(ndis_hardware_resources(&image,&p)==b); /* hole before another live owner */
    struct pci_func next=p;next.dev=5;
    assert(ndis_hardware_resources(&image,&next)==a);
    for(unsigned i=0;i<NDIS_HOST_MAX+3;i++) {
        ndis_hardware_retire(&next,a);next.dev=(uint8_t)(6+i%20);next.bus=(uint8_t)(1+i/20);
        assert(ndis_hardware_resources(&image,&next)==a);
    }
    image.quarantined=true;assert(!ndis_hardware_resources(&image,&p));image.quarantined=false;
    flags.sealed=false;assert(!ndis_hardware_resources(&image,&p));
    p.class_code=3;assert(!ndis_qualified_package(hash,&p,seal));
    puts("PASS runtime measured PCI resources; arbitrary installed image/seal/revision admitted to functional attempt; malformed and quarantined boundaries refused");
}
