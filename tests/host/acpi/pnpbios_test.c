/* PnP BIOS node manager over a modeled real-mode broker.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "runtime.h"
#include "pnpbios.h"
#include "device.h"
#include "../vm/pnpbios.h"
#include "../ndis/firmware_resources.h"
#include <ciuki/registry.h>
static unsigned claim_count;
static struct resource claim;
const struct resource *registry_get(unsigned i) { return i<claim_count?&claim:NULL; }
unsigned registry_count(void) { return claim_count; }
bool registry_valid(int h,gen_t g) { (void)h;(void)g;return false; }
unsigned pci_count(void) { return 0; }
const struct pci_func *pci_get(unsigned i) { (void)i;return NULL; }
void *fw_inventory_storage(size_t n) { return calloc(1,n); }
static unsigned live,calls,sets;
static uint64_t now;
static uint64_t clock100ns(void) { return now; }
static bool event_capable,notice_accept=true;
static unsigned node_count=1,event_value=0xffff,event_status=0x86,last_message=0xffff,event_calls,notices,last_notice;
bool ndis_installed_firmware_notify(unsigned origin,unsigned source,unsigned event)
{
    assert(origin==NDIS_ISA_BIOS && source==FIRMWARE_ISA_ALL);notices++;last_notice=event;return notice_accept;
}
static void *allocate(size_t n) { void *p=malloc(n);if(p) live++;return p; }
static void release(void *p) { assert(p && live);live--;free(p); }
static uint32_t lock(void) { return 0x200; }
static void unlock(uint32_t f) { assert(f==0x200); }
static const struct fw_ops ops={.alloc=allocate,.free=release,.lock=lock,.unlock=unlock,.clock=clock100ns};
static uint8_t original[128],hardware[128];static unsigned size;
static bool swallow,cycle,malformed,preserve_current_tail;
static const uint8_t resources[]={0x47,1,0xf8,2,0xf8,2,8,8,0x23,8,0,1,
                                 0x47,1,0x30,1,0x30,1,8,8,0x2a,2,0,0x79,0};
int biosvm_pnp_call(const struct pnpbios_entry *e,unsigned function,uint8_t *node,uint8_t *buffer,unsigned cap,bool current)
{
    assert(e->offset==0x100 && e->segment==0xf000 && e->data_segment==0x1000 && current);calls++;
    if(function==3) { assert(event_capable && cap==2 && !node);event_calls++;buffer[0]=(uint8_t)event_value;buffer[1]=(uint8_t)(event_value>>8);return event_status; }
    if(function==4) { assert(event_capable && cap==2 && !node);last_message=buffer[0]|((unsigned)buffer[1]<<8);return 0; }
    if(!function) { assert(cap==4);buffer[0]=(uint8_t)node_count;buffer[1]=0;buffer[2]=128;buffer[3]=0;return 0; }
    assert(cap>=size);
    if(function==1) {
        uint8_t previous=*node;memcpy(buffer,hardware,size);*node=cycle?previous:255;
        if(malformed) buffer[0]=10;
        return 0;
    }
    assert(function==2 && *node==7 && cap==size);sets++;
    /* A Set Node must retain both the possible and compatible streams. */
    assert(!memcmp(buffer+12+sizeof(resources),(preserve_current_tail?hardware:original)+12+sizeof(resources),size-12-sizeof(resources)));
    if(!swallow) memcpy(hardware,buffer,size);return 0;
}
static void setup(void)
{
    fw_pnp_reset();calls=sets=0;swallow=cycle=malformed=preserve_current_tail=false;
    node_count=1;claim_count=0;now=0;event_calls=notices=0;notice_accept=true;last_message=0xffff;event_status=0x86;event_value=0xffff;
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
    header[6]=event_capable?1:0;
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
    event_capable=true;setup();assert(!fw_pnp_scan(false) && last_message==0x42);
    assert(!firmware_pnp_resources(7,&id,&q,&boot));
    event_value=1;event_status=0;firmware_pnp_poll();
    assert(notices==1 && last_notice==FIRMWARE_ISA_PREPARE && last_message==0x42);
    now+=1000000;firmware_pnp_poll();assert(event_calls==1); /* BIOS waits for CM quiescence. */
    assert(!firmware_pnp_respond(true) && last_message==0);
    assert(firmware_pnp_respond(true)==-22); /* no response without a pending prepare */
    a=boot;a.item[0].start=0x3f8;a.item[1].start=5;
    assert(ndis_fw_encode(hardware+12,sizeof(resources),&a,hardware+12,sizeof(resources)));
    event_value=3;now+=1000000;firmware_pnp_poll();assert(notices==2 && last_notice==FIRMWARE_ISA_CHECK);
    assert(!firmware_pnp_requery() && !firmware_pnp_resources(7,&id,&q,&a) && a.item[0].start==0x3f8);
    struct ndis_cm_assignment saved;
    assert(!firmware_pnp_original_resources(7,&saved) && ndis_fw_same(&saved,&boot));
    hardware[size-3]=0x11;preserve_current_tail=true; /* firmware changed a compatible ID, not the physical identity */
    assert(!firmware_pnp_requery() && !firmware_pnp_resources(7,&id,&q,&saved) && !strcmp(id.compatible_ids,"*PNP0511"));
    assert(!firmware_pnp_restore_inactive(7) && !firmware_pnp_resources(7,&id,&q,&saved) && !saved.count);
    assert(!firmware_pnp_original_resources(7,&saved) && ndis_fw_same(&saved,&boot));
    assert(!firmware_pnp_apply(7,&a)); /* disabled zero descriptor flags do not replace the original template */
    assert(!firmware_pnp_resources(7,&id,&q,&saved) && !strcmp(id.compatible_ids,"*PNP0511"));
    hardware[10]|=1;assert(!firmware_pnp_requery() && firmware_pnp_restore_inactive(7)==-95);
    node_count=0;assert(!firmware_pnp_requery() && firmware_pnp_resources(7,&id,&q,&saved)==-19);
    assert(!firmware_pnp_original_resources(7,&saved) && ndis_fw_same(&saved,&boot));
    node_count=1;assert(!firmware_pnp_requery() && !firmware_pnp_resources(7,&id,&q,&saved));
    claim_count=1;
    const enum res_state states[]={RS_FIRMWARE,RS_DISCOVERED,RS_RELEASED,RS_CLAIMED,RS_ACTIVE,RS_QUIESCING,RS_QUARANTINED};
    for(unsigned i=0;i<sizeof(states)/sizeof(states[0]);i++) {
        claim=(struct resource){RES_PORT,0x2f8,0x300,"native-owner",1,states[i],false};
        event_value=1;event_status=0;now+=1000000;firmware_pnp_poll();
        bool owned=i>=3;assert(firmware_pnp_respond(true)==(owned?1:0) && last_message==(owned?1u:0u));
    }
    claim=(struct resource){RES_PORT,0x3f8,0x400,"native-owner",1,RS_ACTIVE,false};
    now+=1000000;firmware_pnp_poll();assert(firmware_pnp_respond(true)==1 && last_message==1);
    /* A real claim outside every affected tuple is not a blanket veto. */
    claim.start=0x500;claim.end=0x508;claim.state=RS_ACTIVE;
    now+=1000000;firmware_pnp_poll();assert(!firmware_pnp_respond(true) && last_message==0);
    claim_count=0;
    notice_accept=false;event_value=1;now+=1000000;firmware_pnp_poll();assert(last_message==1); /* queue refusal ABORTs; never OK */
    notice_accept=true;event_value=4;event_status=0x8b;now+=1000000;firmware_pnp_poll();assert(last_notice==FIRMWARE_ISA_FAILURE);
    unsigned observed=notices;event_status=0x86;now+=1000000;firmware_pnp_poll();assert(notices==observed);
    fw_pnp_reset();assert(!live);
    puts("PASS PnP BIOS: validated entry, ACPI priority, IDs/resources, retained snapshots, GetEvent/SendMessage delayed OK/ABORT, requery/removal, inactive readback and no leaks");
}
