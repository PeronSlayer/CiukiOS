/* PnP BIOS node manager over a modeled real-mode broker.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "runtime.h"
#include "pnpbios.h"
#include "../vm/pnpbios.h"
#include "../ndis/firmware_resources.h"
#include <ciuki/registry.h>
const struct resource *registry_get(unsigned i) { (void)i;return NULL; }
bool registry_valid(int h,gen_t g) { (void)h;(void)g;return false; }
unsigned pci_count(void) { return 0; }
const struct pci_func *pci_get(unsigned i) { (void)i;return NULL; }
void *fw_inventory_storage(size_t n) { return calloc(1,n); }
static unsigned live,calls,sets;
static void *allocate(size_t n) { void *p=malloc(n);if(p) live++;return p; }
static void release(void *p) { assert(p && live);live--;free(p); }
static uint32_t lock(void) { return 0x200; }
static void unlock(uint32_t f) { assert(f==0x200); }
static const struct fw_ops ops={.alloc=allocate,.free=release,.lock=lock,.unlock=unlock};
static uint8_t original[128],hardware[128];static unsigned size;
static bool swallow,cycle,malformed;
static const uint8_t resources[]={0x47,1,0xf8,2,0xf8,2,8,8,0x23,8,0,1,
                                 0x47,1,0x30,1,0x30,1,8,8,0x2a,2,0,0x79,0};
int biosvm_pnp_call(const struct pnpbios_entry *e,unsigned function,uint8_t *node,uint8_t *buffer,unsigned cap,bool current)
{
    assert(e->offset==0x100 && e->segment==0xf000 && e->data_segment==0x1000 && current);calls++;
    if(!function) { assert(cap==4);buffer[0]=1;buffer[1]=0;buffer[2]=128;buffer[3]=0;return 0; }
    assert(cap>=size);
    if(function==1) {
        uint8_t previous=*node;memcpy(buffer,hardware,size);*node=cycle?previous:255;
        if(malformed) buffer[0]=10;
        return 0;
    }
    assert(function==2 && *node==7 && cap==size);sets++;
    /* A Set Node must retain both the possible and compatible streams. */
    assert(!memcmp(buffer+12+sizeof(resources),original+12+sizeof(resources),size-12-sizeof(resources)));
    if(!swallow) memcpy(hardware,buffer,size);return 0;
}
static void setup(void)
{
    fw_pnp_reset();calls=sets=0;swallow=cycle=malformed=false;
    memset(original,0,sizeof(original));original[2]=7;
    original[3]=0x4d;original[4]=0xa3;original[5]=0xf0;original[6]=0x10; /* SMCF010 */
    original[10]=0x80; /* dynamically configurable */
    unsigned at=12;memcpy(original+at,resources,sizeof(resources));at+=sizeof(resources);
    uint8_t possible[sizeof(resources)];memcpy(possible,resources,sizeof(possible));
    possible[5]=3;possible[9]=0x28;
    memcpy(original+at,possible,sizeof(possible));at+=sizeof(possible);
    const uint8_t compatible[]={0x1c,0x41,0xd0,5,0x10,0x79,0};
    memcpy(original+at,compatible,sizeof(compatible));at+=sizeof(compatible);
    size=at;original[0]=(uint8_t)size;memcpy(hardware,original,size);
    uint8_t header[0x21]={0};memcpy(header,"$PnP",4);header[4]=0x10;header[5]=sizeof(header);
    header[14]=1;header[16]=0xf0;header[28]=0x10;
    uint8_t sum=0;for(unsigned i=0;i<sizeof(header);i++) sum+=header[i];header[8]=(uint8_t)-sum;
    assert(!fw_pnp_prepare(header,sizeof(header)));
    header[8]++;assert(fw_pnp_prepare(header,sizeof(header))==-22);
}
int main(void)
{
    fw_bind(&ops);setup();
    struct ndis_isa_identity id;struct ndis_cm_requirements q;struct ndis_cm_assignment boot,a;
    assert(firmware_pnp_resources(7,&id,&q,&boot)==-11);
    assert(!fw_pnp_scan(true) && !calls && firmware_pnp_resources(7,&id,&q,&boot)==-2); /* ACPI has priority */
    assert(!fw_pnp_scan(false) && calls==2);
    assert(!firmware_pnp_resources(7,&id,&q,&boot) && !strcmp(id.device_id,"BIOS\\*SMCF010"));
    assert(!strcmp(id.compatible_ids,"*PNP0510") && boot.count==4 && q.configs==1);
    a=boot;a.item[0].start=0x3f8;a.item[1].start=5;
    assert(!firmware_pnp_apply(7,&a) && sets==1);
    assert(!firmware_pnp_apply(7,NULL) && sets==2 && !memcmp(original,hardware,size));
    assert(!firmware_pnp_apply(7,NULL) && sets==2); /* no duplicate hardware write */
    swallow=true;assert(firmware_pnp_apply(7,&a)==-5 && sets==3);
    assert(firmware_pnp_apply(7,&a)==-5 && sets==3); /* uncertain state remains contained */
    setup();hardware[10]=2;assert(!fw_pnp_scan(false));
    assert(firmware_pnp_apply(7,&a)==-95 && !sets); /* no live config capability */
    assert(!firmware_pnp_apply(7,&boot) && !sets); /* unchanged boot tuple needs no programming */
    setup();cycle=true;assert(fw_pnp_scan(false)==-5); /* malformed enumeration cannot loop */
    setup();malformed=true;assert(fw_pnp_scan(false)==-5 && firmware_pnp_resources(7,&id,&q,&boot)==-2);
    fw_pnp_reset();assert(!live);
    puts("PASS PnP BIOS: validated entry, ACPI priority, current-node enumeration, IDs/requirements, Set Node readback, restore, refusal and no leaks");
}
