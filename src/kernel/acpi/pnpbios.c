/* PnP BIOS 1.0A node format and functions 00h/01h/02h. Current (control 1)
 * is volatile; boot (control 2) is not a substitute for live programming.
 * Compare Linux drivers/pnp/pnpbios/{core,bioscalls,rsparser}.c.
 * ACPI and PnP BIOS do not enumerate the same machine concurrently.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "runtime.h"
#include "acclib.h"
#include "pnpbios.h"
#include "../vm/pnpbios.h"
#include "../ndis/firmware_resources.h"
#include "../../../sdk/pe/pe.h"
int biosvm_pnp_call(const struct pnpbios_entry *,unsigned,uint8_t *,uint8_t *,unsigned,bool) __attribute__((weak));
/* A BIOS handle is one byte; FF is the end-of-enumeration sentinel. */
struct bios_node { uint8_t *original;uint16_t size,allocated;bool changed,uncertain; };
static struct bios_node nodes[255];
static struct pnpbios_entry entry;
static bool present,complete,busy;
void fw_pnp_reset(void)
{
    for(unsigned i=0;i<255;i++) if(nodes[i].original) fw_os->free(nodes[i].original);
    memset(nodes,0,sizeof(nodes));present=complete=busy=false;
}
int fw_pnp_prepare(const uint8_t *p,unsigned bytes)
{
    if(!p || bytes<0x21 || p[5]<0x21 || p[5]>bytes || p[0]!='$' || p[1]!='P' || p[2]!='n' || p[3]!='P' || p[4]<0x10) return -22;
    uint8_t sum=0;for(unsigned i=0;i<p[5];i++) sum+=p[i];if(sum) return -22;
    entry=(struct pnpbios_entry){pe_u16(p+13),pe_u16(p+15),pe_u16(p+27)};
    uint32_t address=(uint32_t)entry.segment*16u+entry.offset;
    if(address<0xc0000 || address>=0x100000) return -22;
    present=true;return 0;
}
static int status(int e) { return e>0?(e==0x81 || e==0x82?-95:e==0x83?-19:-5):e; }
static int node_streams(const uint8_t *p,unsigned bytes,struct ndis_cm_assignment *boot,uint16_t *allocated)
{
    if(bytes<18 || pe_u16(p)<18 || pe_u16(p)>bytes || p[2]==255) return 0;
    unsigned n=pe_u16(p);uint32_t first;
    if(!ndis_fw_current(p+12,n-12,boot,&first) || first>UINT16_MAX) return 0;
    *allocated=(uint16_t)first;
    /* A complete possible-resource stream follows allocated resources.
     * Compatible IDs follow its EndTag. Validate both before storing. */
    uint32_t at=12+first;
    for(unsigned stream=0;stream<2;stream++) {
        bool ended=false;uint32_t begin=at;
        while(at<n) {
            unsigned tag=p[at++],len=tag&7u;
            if(tag&0x80u) { if(n-at<2) return 0;len=pe_u16(p+at);at+=2; }
            if(len>n-at) return 0;
            if(tag==0x79) {
                if(len!=1) return 0;
                if(p[at]) { uint8_t sum=0;for(unsigned i=begin;i<=at;i++) sum+=p[i];if(sum) return 0; }
                ended=true;at++;break;
            }
            at+=len;
        }
        if(!ended) return 0;
    }
    return at==n;
}
int fw_pnp_scan(bool acpi_owned)
{
    complete=false;
    if(acpi_owned || !present || !biosvm_pnp_call) { complete=true;return 0; }
    uint8_t info[4];int e=status(biosvm_pnp_call(&entry,0,NULL,info,sizeof(info),true));
    if(e) { complete=true;return e; }
    unsigned count=pe_u16(info)&255u,max=pe_u16(info+2);
    if(!count) { complete=true;return 0; }
    if(max<18) { complete=true;return -5; }
    uint8_t *buffer=fw_os->alloc(max);if(!buffer) { complete=true;return -12; }
    uint8_t handle=0;bool seen[255]={0};
    for(unsigned i=0;i<count && handle!=255;i++) {
        uint8_t requested=handle;
        if(seen[requested]) { e=-5;break; }seen[requested]=true;
        memset(buffer,0,max);e=status(biosvm_pnp_call(&entry,1,&handle,buffer,max,true));if(e) break;
        struct ndis_cm_assignment boot;uint16_t allocated;
        unsigned id=buffer[2],size=pe_u16(buffer);
        if(id==255 || nodes[id].original || !node_streams(buffer,max,&boot,&allocated)) { e=-5;break; }
        uint8_t *copy=fw_os->alloc(size);if(!copy) { e=-12;break; }
        memcpy(copy,buffer,size);nodes[id]=(struct bios_node){copy,(uint16_t)size,allocated,false,false};
        if(handle==requested) { e=-5;break; }
    }
    if(!e && handle!=255) e=-5;
    fw_os->free(buffer);complete=true;return e;
}
int firmware_pnp_resources(unsigned handle,struct ndis_isa_identity *id,struct ndis_cm_requirements *q,struct ndis_cm_assignment *boot)
{
    if(!complete) return -11;
    if(handle>=255 || !id || !q || !boot) return -22;
    const struct bios_node *d=&nodes[handle];const uint8_t *p=d->original;if(!p) return -2;
    uint32_t consumed;
    if(!ndis_fw_current(p+12,d->allocated,boot,NULL) ||
       !ndis_fw_requirements(p+12+d->allocated,d->size-12u-d->allocated,q,&consumed)) return -95;
    char hid[8],cid[NDIS_ISA_ID_BYTES/9][32];unsigned count=0;
    if(!ndis_isa_eisa_text(p+3,hid)) return -5;
    unsigned at=12u+d->allocated+consumed;
    while(at<d->size) {
        unsigned tag=p[at++],len=tag&7u;
        if(tag&0x80u) { if(d->size-at<2) return -5;len=pe_u16(p+at);at+=2; }
        if(len>d->size-at) return -5;
        if(tag==0x79) break;
        if(tag==0x1c) {
            if(count==NDIS_ISA_ID_BYTES/9 || !ndis_isa_eisa_text(p+at,cid[count])) return -95;
            count++;
        }
        at+=len;
    }
    return ndis_isa_firmware_identity(id,false,hid,cid,count,handle)?0:-95;
}
int firmware_pnp_apply(unsigned handle,const struct ndis_cm_assignment *assignment)
{
    if(handle>=255 || !complete || !nodes[handle].original || !biosvm_pnp_call) return -19;
    uint32_t flags=fw_os->lock();if(busy) { fw_os->unlock(flags);return -16; }busy=true;fw_os->unlock(flags);
    struct bios_node *d=&nodes[handle];int e=0;
    if(d->uncertain) { e=-5;goto done; }
    if(!assignment && !d->changed) goto done;
    if(!(pe_u16(d->original+10)&0x80u) || (pe_u16(d->original+10)&2u)) {
        struct ndis_cm_assignment boot;
        if(!assignment || !ndis_fw_current(d->original+12,d->allocated,&boot,NULL) || !ndis_fw_same(assignment,&boot)) e=-95;
        goto done;
    }
    uint8_t *buffer=fw_os->alloc(d->size);if(!buffer) { e=-12;goto done; }
    memcpy(buffer,d->original,d->size);
    if(assignment && !ndis_fw_encode(d->original+12,d->allocated,assignment,buffer+12,d->allocated)) { fw_os->free(buffer);e=-22;goto done; }
    d->changed=true;uint8_t node=(uint8_t)handle;
    e=status(biosvm_pnp_call(&entry,2,&node,buffer,d->size,true));
    if(!e) {
        node=(uint8_t)handle;e=status(biosvm_pnp_call(&entry,1,&node,buffer,d->size,true));
        struct ndis_cm_assignment actual,wanted;uint16_t allocated;
        if(!e && (buffer[2]!=handle || !node_streams(buffer,d->size,&actual,&allocated) ||
                  (!assignment && !ndis_fw_current(d->original+12,d->allocated,&wanted,NULL)) ||
                  !ndis_fw_same(assignment?assignment:&wanted,&actual))) e=-5;
    }
    fw_os->free(buffer);if(e) d->uncertain=true;else d->changed=assignment!=NULL;
done:
    flags=fw_os->lock();busy=false;fw_os->unlock(flags);return e;
}
