/* fx-ndis round 26: the PnP manager's resource assignment (pnp_resources.h).
 * Ported from ReactOS 0.4.15 ntoskrnl/io/pnpmgr/pnpres.c
 * (IopAssignDeviceResources, IopFixupResourceListWithRequirements,
 * IopFind*Resource, IopTranslateDeviceResources); the conflict test is the
 * isolated host's (the PCI function's own resources).
 * SPDX-License-Identifier: GPL-2.0-only */
#include "pnp_resources.h"
#include <ciuki/kernel.h>
#include "../../../sdk/pe/pe.h"
#define CM_HEADER 4u        /* CM_RESOURCE_LIST.Count */
#define CM_FULL 16u         /* InterfaceType, BusNumber, Version, Revision, Count */
#define CM_PARTIAL 16u
#define IO_HEADER 0x20u     /* IO_RESOURCE_REQUIREMENTS_LIST up to List[] */
#define IO_LIST 8u          /* Version, Revision, Count */
#define IO_DESCRIPTOR 32u
#define PCI_BUS 5u          /* INTERFACE_TYPE PCIBus */
static uint64_t u64(const uint8_t *p) { return (uint64_t)pe_u32(p)|(uint64_t)pe_u32(p+4)<<32; }
static void put64(uint8_t *p,uint64_t v) { pe_put32(p,(uint32_t)v);pe_put32(p+4,(uint32_t)(v>>32)); }
int ndis_pnp_function_from_partial(struct ndis_pnp_function *f,const uint8_t *partial,uint32_t bytes,uint32_t bus_number)
{
    if(!f || !partial || bytes<8) return 0;
    uint32_t count=pe_u32(partial+4);
    if(count>16 || bytes<8+count*CM_PARTIAL) return 0;
    memset(f,0,sizeof(*f));f->bus_number=bus_number;
    for(uint32_t i=0;i<count;i++) {
        const uint8_t *d=partial+8+i*CM_PARTIAL;
        if(d[0]==NDIS_PNP_PORT || d[0]==NDIS_PNP_MEMORY) {
            uint64_t start=u64(d+4);uint32_t length=pe_u32(d+12);
            if(!length || start>0xffffffffull || length>0xffffffffull-start+1 || f->count==NDIS_PNP_FUNCTION_RANGES) return 0;
            f->range[f->count].type=d[0];f->range[f->count].start=(uint32_t)start;f->range[f->count].length=length;f->count++;
        } else if(d[0]==NDIS_PNP_INTERRUPT) {
            if(f->irq || !pe_u32(d+8) || pe_u32(d+8)>15) return 0;
            f->irq=pe_u32(d+8);
        } else return 0;
    }
    return 1;
}
/* One partial list at p (Version, Revision, Count, descriptors) within end:
 * its size, or 0. A device-specific descriptor carries DataSize bytes after
 * it and must be the list's last. */
static uint32_t partial_size(const uint8_t *p,const uint8_t *end)
{
    if(end-p<8) return 0;
    uint32_t count=pe_u32(p+4),at=8;
    if(count>256) return 0;
    for(uint32_t i=0;i<count;i++) {
        if((uint32_t)(end-p)<at+CM_PARTIAL) return 0;
        const uint8_t *d=p+at;at+=CM_PARTIAL;
        if(d[0]==NDIS_PNP_DEVICE_SPECIFIC) {
            uint32_t data=pe_u32(d+4);
            if(i+1!=count || data>(uint32_t)(end-p)-at) return 0;
            at+=data;
        }
    }
    return at;
}
int ndis_pnp_cm_valid(const uint8_t *list,uint32_t bytes,uint32_t *size)
{
    if(!list || bytes<CM_HEADER) return 0;
    uint32_t count=pe_u32(list),at=CM_HEADER;
    if(count>8) return 0;
    for(uint32_t i=0;i<count;i++) {
        if(bytes-at<CM_FULL) return 0;
        uint32_t n=partial_size(list+at+8,list+bytes);
        if(!n) return 0;
        at+=8+n;
    }
    if(size) *size=at;
    return 1;
}
int ndis_pnp_io_valid(const uint8_t *list,uint32_t bytes)
{
    if(!list || bytes<IO_HEADER) return 0;
    uint32_t size=pe_u32(list),alternatives=pe_u32(list+0x1c),at=IO_HEADER;
    if(size<IO_HEADER || size>bytes || !alternatives || alternatives>64) return 0;
    for(uint32_t i=0;i<alternatives;i++) {
        if(size-at<IO_LIST) return 0;
        uint32_t count=pe_u32(list+at+4);
        if(!count || count>=1000 || count>(size-at-IO_LIST)/IO_DESCRIPTOR) return 0;   /* IopGetNextResourceList's bound */
        at+=IO_LIST+count*IO_DESCRIPTOR;
    }
    return 1;
}
int ndis_pnp_partial_of(const uint8_t *list,uint32_t bytes,uint32_t *offset,uint32_t *size)
{
    uint32_t total;
    if(!ndis_pnp_cm_valid(list,bytes,&total) || !pe_u32(list)) return 0;
    *offset=CM_HEADER+8;*size=partial_size(list+CM_HEADER+8,list+total);return *size!=0;
}
/* IopDetectResourceConflict, the host's arbiter: a partial descriptor is
 * free when it lies inside the function's resources. */
static bool range_free(const struct ndis_pnp_function *f,uint8_t type,uint64_t start,uint32_t length)
{
    if(!length) return false;
    for(unsigned i=0;i<f->count;i++) {
        uint64_t base=f->range[i].start,end=base+f->range[i].length;
        if(f->range[i].type==type && start>=base && start+length<=end) return true;
    }
    return false;
}
static bool descriptor_free(const struct ndis_pnp_function *f,const uint8_t *d)
{
    switch(d[0]) {
    case NDIS_PNP_PORT: case NDIS_PNP_MEMORY: return range_free(f,d[0],u64(d+4),pe_u32(d+12));
    case NDIS_PNP_INTERRUPT: return f->irq && pe_u32(d+8)==f->irq;
    case NDIS_PNP_DMA: case NDIS_PNP_BUS_NUMBER: return false;
    default: return true;
    }
}
/* IopFindPortResource / IopFindMemoryResource: the lowest Start of
 * MinimumAddress + k*Alignment (Alignment 0 read as 1, ReactOS' "HACK")
 * with [Start, Start+Length) inside [Min, Max] and free. */
static bool find_range(const struct ndis_pnp_function *f,const uint8_t *io,uint8_t *cm)
{
    uint32_t length=pe_u32(io+8),alignment=pe_u32(io+12);uint64_t min=u64(io+16),max=u64(io+24),best=UINT64_MAX;
    if(!alignment) alignment=1;
    if(!length || max<min || max-min<(uint64_t)length-1) return false;
    for(unsigned i=0;i<f->count;i++) {
        if(f->range[i].type!=io[1]) continue;
        uint64_t base=f->range[i].start,last=base+f->range[i].length-1,lo=base>min?base:min;
        uint64_t start=min+(lo-min+alignment-1)/alignment*alignment,top=last<max?last:max;
        if(start>=lo && start<=top && top-start>=(uint64_t)length-1 && start<best) best=start;
    }
    if(best==UINT64_MAX) return false;
    put64(cm+4,best);pe_put32(cm+12,length);return true;
}
/* IopFindInterruptResource: the lowest vector in [Min, Max] that is free;
 * Level = Vector, Affinity all processors. */
static bool find_interrupt(const struct ndis_pnp_function *f,const uint8_t *io,uint8_t *cm)
{
    uint32_t min=pe_u32(io+8),max=pe_u32(io+12);
    if(!f->irq || f->irq<min || f->irq>max) return false;
    pe_put32(cm+4,f->irq);pe_put32(cm+8,f->irq);pe_put32(cm+12,0xffffffffu);return true;
}
/* Does an existing partial descriptor satisfy the requirement (the match
 * loop of IopFixupResourceListWithRequirements)? */
static bool satisfies(const uint8_t *cm,const uint8_t *io)
{
    if(cm[0]!=io[1]) return false;
    switch(io[1]) {
    case NDIS_PNP_INTERRUPT: return pe_u32(cm+8)>=pe_u32(io+8) && pe_u32(cm+8)<=pe_u32(io+12);
    case NDIS_PNP_PORT: case NDIS_PNP_MEMORY: {
        uint64_t start=u64(cm+4);uint32_t length=pe_u32(cm+12);
        return length==pe_u32(io+8) && start>=u64(io+16) && length && start+length-1<=u64(io+24);
    }
    case NDIS_PNP_BUS_NUMBER: {
        uint32_t start=pe_u32(cm+4),length=pe_u32(cm+8);
        return length==pe_u32(io+8) && start>=pe_u32(io+12) && length && start+length-1<=pe_u32(io+16);
    }
    case NDIS_PNP_DMA: return pe_u32(cm+4)>=pe_u32(io+8) && pe_u32(cm+4)<=pe_u32(io+12);
    default: return true;
    }
}
/* The working list: one full descriptor, its partial descriptors (fixed
 * 16-byte ones; a device-specific tail is kept separately, last). */
struct work {
    uint32_t interface,bus,count;uint16_t version,revision;
    uint8_t partial[(NDIS_PNP_LIST_BYTES-CM_HEADER-CM_FULL)/CM_PARTIAL][CM_PARTIAL];
    uint8_t specific[NDIS_PNP_LIST_BYTES];uint32_t specific_bytes;bool has;
};
#define WORK_MAX ((NDIS_PNP_LIST_BYTES-CM_HEADER-CM_FULL)/CM_PARTIAL)
static bool fixup(const struct ndis_pnp_function *f,const uint8_t *req,struct work *w)
{
    const uint32_t old=w->count;const bool had=w->has;
    uint32_t at=IO_HEADER;
    for(uint32_t list=0;list<pe_u32(req+0x1c);list++) {
        const uint32_t count=pe_u32(req+at+4);const uint8_t *desc=req+at+IO_LIST;
        at+=IO_LIST+count*IO_DESCRIPTOR;
        w->count=old;w->has=had;                                      /* back to the boot list for each alternative list */
        if(!had) { w->interface=pe_u32(req+4);w->bus=pe_u32(req+8);w->version=w->revision=1; }
        bool alternate=false,broke=false;
        for(uint32_t i=0;i<count;i++) {
            const uint8_t *io=desc+i*IO_DESCRIPTOR;
            if(!alternate && (io[0]&NDIS_PNP_ALTERNATIVE)) continue;  /* an unneeded alternate */
            if(alternate && !(io[0]&NDIS_PNP_ALTERNATIVE)) { broke=true;break; }
            if(io[1]==NDIS_PNP_CONFIG_DATA) { alternate=false;continue; } /* the list's priority, not a resource */
            bool matched=false;
            for(uint32_t k=0;k<w->count && !matched;k++) matched=satisfies(w->partial[k],io);
            if(matched) { alternate=false;continue; }
            uint8_t cm[CM_PARTIAL]={0};cm[0]=io[1];cm[1]=io[2];pe_put16(cm+2,pe_u16(io+4));
            bool found;
            switch(io[1]) {
            case NDIS_PNP_INTERRUPT: found=find_interrupt(f,io,cm);break;
            case NDIS_PNP_PORT: case NDIS_PNP_MEMORY: found=find_range(f,io,cm);break;
            case NDIS_PNP_DEVICE_PRIVATE: memcpy(cm+4,io+8,12);found=true;break;  /* passed through, as Windows does */
            default: found=false;break;                               /* DMA, bus numbers: none in the host */
            }
            if(!found && !io[0]) { broke=true;break; }                /* a required descriptor */
            if(!found) { alternate=true;continue; }
            alternate=false;
            if(w->count==WORK_MAX) return false;
            memcpy(w->partial[w->count++],cm,CM_PARTIAL);w->has=true;
        }
        if(broke || alternate) continue;
        return true;
    }
    w->count=old;w->has=had;return false;                             /* STATUS_CONFLICTING_ADDRESSES */
}
static uint32_t emit(const struct work *w,uint8_t *out,uint32_t capacity)
{
    uint32_t bytes=CM_HEADER+CM_FULL+w->count*CM_PARTIAL+w->specific_bytes;
    if(bytes>capacity) return 0;
    memset(out,0,bytes);pe_put32(out,1);pe_put32(out+4,w->interface);pe_put32(out+8,w->bus);
    pe_put16(out+12,w->version);pe_put16(out+14,w->revision);pe_put32(out+16,w->count+(w->specific_bytes?1u:0u));
    for(uint32_t i=0;i<w->count;i++) memcpy(out+20+i*CM_PARTIAL,w->partial[i],CM_PARTIAL);
    if(w->specific_bytes) memcpy(out+20+w->count*CM_PARTIAL,w->specific,w->specific_bytes);
    return bytes;
}
/* IopTranslateDeviceResources with the x86 HAL: ports and memory as they
 * are; an interrupt line L to vector 0x30+L at IRQL 27-L. */
static bool translate(const uint8_t *raw,uint32_t bytes,uint8_t *out)
{
    memcpy(out,raw,bytes);
    uint32_t count=pe_u32(out+16);
    for(uint32_t i=0;i<count;i++) {
        uint8_t *d=out+20+i*CM_PARTIAL;
        if(d[0]==NDIS_PNP_DEVICE_SPECIFIC) break;
        if(d[0]==NDIS_PNP_INTERRUPT) {
            uint32_t line=pe_u32(d+8);
            if(line>15) return false;
            pe_put32(d+4,27u-line);pe_put32(d+8,0x30u+line);
        }
    }
    return true;
}
int ndis_pnp_translate(const uint8_t *raw,uint32_t bytes,uint8_t *out)
{
    uint32_t size=0;
    if(!raw || !out || !ndis_pnp_cm_valid(raw,bytes,&size) || size!=bytes) return 0;
    /* Every full descriptor (a boot configuration may carry several);
     * ndis_pnp_cm_valid proved each descriptor and device-specific block
     * lies inside the list. */
    memcpy(out,raw,bytes);
    uint32_t at=4;
    for(uint32_t full=pe_u32(out);full;full--) {
        uint32_t count=pe_u32(out+at+12);at+=16;
        for(uint32_t i=0;i<count;i++,at+=CM_PARTIAL) {
            uint8_t *d=out+at;
            if(d[0]==NDIS_PNP_DEVICE_SPECIFIC) { at+=pe_u32(d+4);continue; }
            if(d[0]==NDIS_PNP_INTERRUPT) {
                uint32_t line=pe_u32(d+8);
                if(line>15) return 0;
                pe_put32(d+4,27u-line);pe_put32(d+8,0x30u+line);
            }
        }
    }
    return 1;
}
int ndis_pnp_assign(const struct ndis_pnp_function *f,const uint8_t *boot,uint32_t boot_bytes,
                    const uint8_t *requirements,uint32_t requirements_bytes,
                    uint8_t *raw,uint8_t *translated,uint32_t capacity,uint32_t *bytes,
                    uint32_t *problem,const char **why)
{
    if(!f || !raw || !translated || !bytes || !problem || !why) return 0;
    *bytes=0;*problem=0;*why=0;
    uint32_t boot_size=0;
    const bool has_boot=boot && boot_bytes && ndis_pnp_cm_valid(boot,boot_bytes,&boot_size) && pe_u32(boot);
    const bool has_requirements=requirements && requirements_bytes;
    if(has_requirements && !ndis_pnp_io_valid(requirements,requirements_bytes)) {
        *problem=NDIS_PNP_PROBLEM_NORMAL_CONFLICT;*why="requirements-malformed";return 0;
    }
    if(!has_boot && !has_requirements) return 1;                      /* DNF_NO_RESOURCE_REQUIRED */
    static struct work w;                                             /* one assignment at a time (the PnP worker) */
    memset(&w,0,sizeof(w));
    if(has_boot) {
        /* The boot configuration, kept when it conflicts with nothing;
         * otherwise dropped and made from the requirements. One full
         * descriptor (IopFixupResourceListWithRequirements works on
         * List[0]); a longer list is a conflict here. */
        bool ok=pe_u32(boot)==1;
        const uint8_t *p=boot+CM_HEADER;
        uint32_t count=ok?pe_u32(p+12):0;
        for(uint32_t i=0;ok && i<count;i++) {
            const uint8_t *d=p+16+i*CM_PARTIAL;
            if(d[0]==NDIS_PNP_DEVICE_SPECIFIC) {
                uint32_t n=CM_PARTIAL+pe_u32(d+4);
                memcpy(w.specific,d,n);w.specific_bytes=n;break;
            }
            if(!descriptor_free(f,d) || w.count==WORK_MAX) { ok=false;break; }
            memcpy(w.partial[w.count++],d,CM_PARTIAL);
        }
        if(ok) { w.interface=pe_u32(p);w.bus=pe_u32(p+4);w.version=pe_u16(p+8);w.revision=pe_u16(p+10);w.has=true; }
        else memset(&w,0,sizeof(w));
    }
    if(has_requirements && !fixup(f,requirements,&w)) {
        *problem=NDIS_PNP_PROBLEM_NORMAL_CONFLICT;*why="resource-conflict";return 0;
    }
    /* Nothing assigned: a conflicting boot configuration without
     * requirements (ReactOS drops it and goes on with a NULL list), or
     * requirements that add nothing. The device starts without resources. */
    if(!w.has && !w.specific_bytes) return 1;
    uint32_t n=emit(&w,raw,capacity);
    if(!n) { *problem=NDIS_PNP_PROBLEM_NORMAL_CONFLICT;*why="resource-list-size";return 0; }
    if(!translate(raw,n,translated)) { *problem=NDIS_PNP_PROBLEM_TRANSLATION_FAILED;*why="translation-failed";return 0; }
    *bytes=n;return 1;
}
int ndis_pnp_function_lists(const uint8_t *partial,uint32_t partial_bytes,uint32_t bus_number,
                            uint8_t *raw,uint8_t *translated,uint32_t capacity,uint32_t *bytes)
{
    struct ndis_pnp_function f;
    if(!raw || !translated || !bytes || !ndis_pnp_function_from_partial(&f,partial,partial_bytes,bus_number)) return 0;
    uint32_t count=pe_u32(partial+4),n=CM_HEADER+8+8+count*CM_PARTIAL;
    if(n>capacity) return 0;
    pe_put32(raw,1);pe_put32(raw+4,PCI_BUS);pe_put32(raw+8,bus_number);memcpy(raw+12,partial,8+count*CM_PARTIAL);
    if(!translate(raw,n,translated)) return 0;
    *bytes=n;return 1;
}
