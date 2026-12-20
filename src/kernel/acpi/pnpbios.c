/* PnP BIOS 1.0A node format and functions 00h/01h/02h. Current (control 1)
 * is volatile; boot (control 2) is not a substitute for live programming.
 * Compare Linux drivers/pnp/pnpbios/{core,bioscalls,rsparser}.c.
 * ACPI and PnP BIOS do not enumerate the same machine concurrently.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "runtime.h"
#include "acclib.h"
#include "pnpbios.h"
#include "device.h"
#include "../vm/pnpbios.h"
#include "../ndis/firmware_resources.h"
#include "../../../sdk/pe/pe.h"
int biosvm_pnp_call(const struct pnpbios_entry *,unsigned,uint8_t *,uint8_t *,unsigned,bool) __attribute__((weak));
/* A BIOS handle is one byte; FF is the end-of-enumeration sentinel. */
struct bios_node {
    uint8_t *original,*current;
    uint16_t size,allocated,current_size,current_allocated;
    bool present,changed,uncertain,inactive;
};
static struct bios_node nodes[255];
static struct pnpbios_entry entry;
static bool present,complete,busy,acpi_enumerates,events_enabled,os_active,prepare_pending;
static unsigned event_method,pending_event;
static uint64_t event_at;
static int scan_error;
bool ndis_installed_firmware_notify(unsigned,unsigned,unsigned) __attribute__((weak));
static int message(unsigned value)
{
    uint8_t buffer[2]={(uint8_t)value,(uint8_t)(value>>8)};
    return biosvm_pnp_call?biosvm_pnp_call(&entry,4,NULL,buffer,2,true):-95;
}
void fw_pnp_reset(void)
{
    if(os_active) (void)message(0x43);
    for(unsigned i=0;i<255;i++) {
        if(nodes[i].original) fw_os->free(nodes[i].original);
        if(nodes[i].current) fw_os->free(nodes[i].current);
    }
    memset(nodes,0,sizeof(nodes));present=complete=busy=acpi_enumerates=events_enabled=os_active=prepare_pending=false;
    event_method=pending_event=0;event_at=0;scan_error=0;
}
int fw_pnp_prepare(const uint8_t *p,unsigned bytes)
{
    if(!p || bytes<0x21 || p[5]<0x21 || p[5]>bytes || p[0]!='$' || p[1]!='P' || p[2]!='n' || p[3]!='P' || p[4]<0x10) return -22;
    uint8_t sum=0;for(unsigned i=0;i<p[5];i++) sum+=p[i];if(sum) return -22;
    entry=(struct pnpbios_entry){pe_u16(p+13),pe_u16(p+15),pe_u16(p+27)};
    uint32_t address=(uint32_t)entry.segment*16u+entry.offset;
    if(address<0xc0000 || address>=0x100000) return -22;
    event_method=pe_u16(p+6)&3u;
    if(event_method==3) return -22;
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
static int scan(void)
{
    complete=false;
    if(acpi_enumerates || !present || !biosvm_pnp_call) { complete=true;return 0; }
    uint8_t info[4];int e=status(biosvm_pnp_call(&entry,0,NULL,info,sizeof(info),true));
    if(e) { complete=true;return e; }
    unsigned count=pe_u16(info)&255u,max=pe_u16(info+2);
    if(!count) { for(unsigned i=0;i<255;i++) nodes[i].present=false;complete=true;return 0; }
    if(max<18) { complete=true;return -5; }
    uint8_t *buffer=fw_os->alloc(max);if(!buffer) { complete=true;return -12; }
    uint8_t handle=0;bool seen[255]={0},found[255]={0};
    for(unsigned i=0;i<count && handle!=255;i++) {
        uint8_t requested=handle;
        if(seen[requested]) { e=-5;break; }seen[requested]=true;
        memset(buffer,0,max);e=status(biosvm_pnp_call(&entry,1,&handle,buffer,max,true));if(e) break;
        struct ndis_cm_assignment boot;uint16_t allocated;
        unsigned id=buffer[2],size=pe_u16(buffer);
        if(id==255 || found[id] || !node_streams(buffer,max,&boot,&allocated)) { e=-5;break; }
        found[id]=true;
        uint8_t *copy=fw_os->alloc(size);if(!copy) { e=-12;break; }
        memcpy(copy,buffer,size);struct bios_node *d=&nodes[id];
        if(!d->original) {
            d->original=fw_os->alloc(size);
            if(!d->original) { fw_os->free(copy);e=-12;break; }
            memcpy(d->original,buffer,size);d->size=(uint16_t)size;d->allocated=allocated;
        } else if(memcmp(d->original+3,buffer+3,7)) {
            /* A reused BIOS handle must not acquire the previous device's
             * restore record or let its old owner release uncertain claims. */
            fw_os->free(copy);d->uncertain=true;e=-5;break;
        }
        uint32_t f=fw_os->lock();uint8_t *old=d->current;
        d->current=copy;d->current_size=(uint16_t)size;d->current_allocated=allocated;d->present=true;d->inactive=!boot.count;
        fw_os->unlock(f);if(old) fw_os->free(old);
        if(handle==requested) { e=-5;break; }
    }
    if(!e && handle!=255) e=-5;
    if(!e) for(unsigned i=0;i<255;i++) { if(!found[i]) nodes[i].present=false; }
    else for(unsigned i=0;i<255;i++) if(nodes[i].original) nodes[i].uncertain=true;
    fw_os->free(buffer);complete=true;return e;
}
int fw_pnp_scan(bool acpi_owned)
{
    acpi_enumerates=acpi_owned;
    int e=scan();scan_error=e;
    if(!e && !acpi_owned && present && event_method && biosvm_pnp_call) {
        int active=message(0x42);
        os_active=!active;
        /* PNP_OS_ACTIVE is optional. Its refusal does not turn a working
         * Get Event interface into unsupported enumeration. */
        events_enabled=!active || active==0x81 || active==0x82 || active==0x8e;
    }
    return e;
}
int firmware_pnp_requery(void)
{
    if(!present || acpi_enumerates || !biosvm_pnp_call) return -95;
    uint32_t f=fw_os->lock();if(busy) { fw_os->unlock(f);return -16; }busy=true;fw_os->unlock(f);
    int e=scan();f=fw_os->lock();scan_error=e;busy=false;fw_os->unlock(f);return e;
}
int firmware_pnp_resources(unsigned handle,struct ndis_isa_identity *id,struct ndis_cm_requirements *q,struct ndis_cm_assignment *boot)
{
    if(!complete) return -11;
    if(handle>=255 || !id || !q || !boot) return -22;
    if(acpi_enumerates) return -2;
    uint32_t f=fw_os->lock();
    const struct bios_node *d=&nodes[handle];const uint8_t *p=d->current;
    if(!d->original) { fw_os->unlock(f);return -2; }
    if(scan_error) { int e=scan_error;fw_os->unlock(f);return e; }
    if(d->uncertain) { fw_os->unlock(f);return -5; }
    if(!d->present) { fw_os->unlock(f);return -19; }
    /* Parsing happens while pointers cannot be replaced by a requery. */
    int result=-95;
    uint32_t consumed;
    if(!p || !ndis_fw_current(p+12,d->current_allocated,boot,NULL) ||
       !ndis_fw_requirements(p+12+d->current_allocated,d->current_size-12u-d->current_allocated,q,&consumed)) goto done;
    char hid[8],cid[NDIS_ISA_ID_BYTES/9][32];unsigned count=0;
    if(!ndis_isa_eisa_text(p+3,hid)) { result=-5;goto done; }
    unsigned at=12u+d->current_allocated+consumed;
    while(at<d->current_size) {
        unsigned tag=p[at++],len=tag&7u;
        if(tag&0x80u) { if(d->current_size-at<2) { result=-5;goto done; }len=pe_u16(p+at);at+=2; }
        if(len>d->current_size-at) { result=-5;goto done; }
        if(tag==0x79) break;
        if(tag==0x1c) {
            if(count==NDIS_ISA_ID_BYTES/9 || !ndis_isa_eisa_text(p+at,cid[count])) goto done;
            count++;
        }
        at+=len;
    }
    result=ndis_isa_firmware_identity(id,false,hid,cid,count,handle)?0:-95;
done:
    fw_os->unlock(f);return result;
}
bool firmware_pnp_configurable(unsigned handle)
{
    if(handle>=255 || !complete || acpi_enumerates || scan_error || !nodes[handle].current || !nodes[handle].present || nodes[handle].uncertain) return false;
    return (pe_u16(nodes[handle].current+10)&0x82u)==0x80u;
}
int firmware_pnp_original_resources(unsigned handle,struct ndis_cm_assignment *out)
{
    if(handle>=255 || !out || !fw_os) return -22;
    uint32_t f=fw_os->lock();const struct bios_node *d=&nodes[handle];
    int e=!d->original?-2:ndis_fw_current(d->original+12,d->allocated,out,NULL)?0:-95;
    fw_os->unlock(f);return e;
}
int firmware_pnp_apply(unsigned handle,const struct ndis_cm_assignment *assignment)
{
    if(acpi_enumerates) return -95;
    if(handle>=255 || !complete || !nodes[handle].original || !biosvm_pnp_call) return -19;
    uint32_t flags=fw_os->lock();if(busy) { fw_os->unlock(flags);return -16; }busy=true;fw_os->unlock(flags);
    struct bios_node *d=&nodes[handle];int e=0;
    if(scan_error) { e=scan_error;goto done; }
    if(d->uncertain) { e=-5;goto done; }
    if(!d->present) { if(assignment) e=-19;else d->changed=false;goto done; }
    if(!assignment && !d->changed) goto done;
    if(!(pe_u16(d->current+10)&0x80u) || (pe_u16(d->current+10)&2u)) {
        struct ndis_cm_assignment boot;
        if(!assignment || !ndis_fw_current(d->current+12,d->current_allocated,&boot,NULL) || !ndis_fw_same(assignment,&boot)) e=-95;
        goto done;
    }
    bool use_current=assignment!=NULL;
    unsigned size=use_current?d->current_size:d->size,allocated_template=use_current?d->current_allocated:d->allocated;
    const uint8_t *source=use_current?d->current:d->original;
    const uint8_t *resource_template=assignment && d->inactive?d->original+12:source+12;
    if(assignment && d->inactive && d->allocated!=allocated_template) { e=-95;goto done; }
    uint8_t *buffer=fw_os->alloc(size);if(!buffer) { e=-12;goto done; }
    memcpy(buffer,source,size);
    if(assignment && !ndis_fw_encode(resource_template,allocated_template,assignment,buffer+12,allocated_template)) { fw_os->free(buffer);e=-22;goto done; }
    d->changed=true;uint8_t node=(uint8_t)handle;
    e=status(biosvm_pnp_call(&entry,2,&node,buffer,size,true));
    if(!e) {
        node=(uint8_t)handle;e=status(biosvm_pnp_call(&entry,1,&node,buffer,size,true));
        struct ndis_cm_assignment actual,wanted;uint16_t allocated;
        if(!e && (buffer[2]!=handle || !node_streams(buffer,size,&actual,&allocated) ||
                  (!assignment && !ndis_fw_current(d->original+12,d->allocated,&wanted,NULL)) ||
                  !ndis_fw_same(assignment?assignment:&wanted,&actual))) e=-5;
    }
    if(e) { d->uncertain=true;fw_os->free(buffer); }
    else {
        struct ndis_cm_assignment actual;uint16_t allocated;
        (void)node_streams(buffer,size,&actual,&allocated);
        flags=fw_os->lock();uint8_t *old=d->current;
        d->current=buffer;d->current_size=pe_u16(buffer);d->current_allocated=allocated;d->changed=assignment!=NULL;d->inactive=!actual.count;
        fw_os->unlock(flags);if(old) fw_os->free(old);
    }
done:
    flags=fw_os->lock();busy=false;fw_os->unlock(flags);return e;
}
int firmware_pnp_restore_inactive(unsigned handle)
{
    if(acpi_enumerates) return -95;
    if(handle>=255 || !complete || !nodes[handle].original || !biosvm_pnp_call) return -19;
    uint32_t f=fw_os->lock();if(busy) { fw_os->unlock(f);return -16; }busy=true;fw_os->unlock(f);
    struct bios_node *d=&nodes[handle];int e=0;
    if(scan_error) { e=scan_error;goto done; }
    if(d->uncertain) { e=-5;goto done; }
    if(!d->present) { d->changed=false;goto done; }
    if(d->inactive && !d->changed) goto done;
    if((pe_u16(d->current+10)&1u) || !(pe_u16(d->current+10)&0x80u)) { e=-95;goto done; }
    /* Linux pnpbios/core.c pnpbios_zero_data_stream: preserve every
     * descriptor tag/size, clear its allocated payload up to EndTag, leave
     * the possible/compatible streams untouched. No boot NVRAM write. */
    unsigned size=d->current_size;
    uint8_t *buffer=fw_os->alloc(size);if(!buffer) { e=-12;goto done; }
    memcpy(buffer,d->current,size);
    unsigned at=12,end=12u+d->current_allocated;
    while(at<end) {
        unsigned tag=buffer[at++],len=tag&7u;
        if((tag&0x78u)==0x78u && !(tag&0x80u)) { buffer[at]=0;break; }
        if(tag&0x80u) { if(end-at<2) { e=-5;break; }len=pe_u16(buffer+at);at+=2; }
        if(len>end-at) { e=-5;break; }
        memset(buffer+at,0,len);at+=len;
    }
    if(!e) {
        d->changed=true;uint8_t node=(uint8_t)handle;
        e=status(biosvm_pnp_call(&entry,2,&node,buffer,size,true));
        if(!e) {
            node=(uint8_t)handle;e=status(biosvm_pnp_call(&entry,1,&node,buffer,size,true));
            struct ndis_cm_assignment current;uint16_t allocated;
            if(!e && (buffer[2]!=handle || !node_streams(buffer,size,&current,&allocated) || current.count)) e=-5;
            if(!e) {
                f=fw_os->lock();uint8_t *old=d->current;
                d->current=buffer;d->current_size=pe_u16(buffer);d->current_allocated=allocated;d->changed=false;d->inactive=true;
                fw_os->unlock(f);if(old) fw_os->free(old);buffer=NULL;
            }
        }
    }
    if(buffer) fw_os->free(buffer);
    if(e) d->uncertain=true;
done:
    f=fw_os->lock();busy=false;fw_os->unlock(f);return e;
}
int firmware_pnp_respond(bool accept)
{
    if(!prepare_pending || !present || acpi_enumerates) return -22;
    uint32_t f=fw_os->lock();if(busy) { fw_os->unlock(f);return -16; }busy=true;fw_os->unlock(f);
    bool veto=false;
    if(accept) {
        f=fw_os->lock();
        if(scan_error) veto=true;
        /* ABOUT_TO_CHANGE_CONFIG identifies no node. A native client's
         * claimed current or original tuple is therefore not a quiescence
         * proof. BIOS/discovery descriptions alone are not owners. */
        for(unsigned i=0;i<255 && !veto;i++) {
            const struct bios_node *d=&nodes[i];
            if(!d->original) continue;
            if(d->uncertain) { veto=true;break; }
            for(unsigned pass=0;pass<2 && !veto;pass++) {
                const uint8_t *p=pass?d->original:d->current;
                unsigned bytes=pass?d->allocated:d->current_allocated;
                if(!p) continue;
                struct ndis_cm_assignment a;
                if(!ndis_fw_current(p+12,bytes,&a,NULL) || fw_isa_owner_busy(&a)) veto=true;
            }
        }
        fw_os->unlock(f);
    }
    if(veto) accept=false;
    int e=status(message(accept?0:1));
    f=fw_os->lock();busy=false;if(!e) prepare_pending=false;fw_os->unlock(f);
    return !e && veto?1:e; /* ABORT delivered, acceptance refused. */
}
void firmware_pnp_poll(void)
{
    if(!events_enabled || !complete || acpi_enumerates || !fw_os->clock) return;
    uint64_t now=fw_os->clock();if(now<event_at) return;
    event_at=now+1000000; /* 100 ms; one Get Event per pass, ABORT replies are immediate. */
    if(pending_event) {
        if(ndis_installed_firmware_notify && ndis_installed_firmware_notify(NDIS_ISA_BIOS,FIRMWARE_ISA_ALL,pending_event)) pending_event=0;
        else if(pending_event==FIRMWARE_ISA_PREPARE && !firmware_pnp_respond(false)) pending_event=0;
        return;
    }
    uint32_t f=fw_os->lock();
    if(busy || prepare_pending) { fw_os->unlock(f);return; }busy=true;fw_os->unlock(f);
    uint8_t buffer[2]={0xff,0xff};int raw=biosvm_pnp_call(&entry,3,NULL,buffer,2,true);
    f=fw_os->lock();busy=false;fw_os->unlock(f);
    unsigned event=pe_u16(buffer);
    if(raw==0x86 || raw==-11 || raw==-16) return; /* No event, broker busy: retry. */
    if(raw==0x81 || raw==0x82) { events_enabled=false;return; }
    unsigned kind=FIRMWARE_ISA_CHECK;
    if(event==1 && !raw) { prepare_pending=true;kind=FIRMWARE_ISA_PREPARE; }
    else if(raw || event==4) kind=FIRMWARE_ISA_FAILURE;
    else if(event!=2 && event!=3) kind=FIRMWARE_ISA_CHECK;
    bool queued=ndis_installed_firmware_notify && ndis_installed_firmware_notify(NDIS_ISA_BIOS,FIRMWARE_ISA_ALL,kind);
    if(!queued) {
        if(prepare_pending) { if(firmware_pnp_respond(false)) pending_event=FIRMWARE_ISA_PREPARE; }
        else pending_event=kind;
    }
}
