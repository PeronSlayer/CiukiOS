/* fx-ndis round 33 (agent E, lead decision 6): non-PCI NDIS candidates and
 * their Configuration Manager allocation against the resource registry
 * (isa_kernel.h). SPDX-License-Identifier: GPL-2.0-only */
#include "isa_kernel.h"
#include <ciuki/kernel.h>
#include <ciuki/kpages.h>
#include <ciuki/desktop.h>
#include <ciuki/isapnp_inventory.h>
#include <ciuki/firmware.h>
#include <ciuki/keyed_attempt.h>
#include "package.h"
int audiomore_pnp_inventory_describe(unsigned,struct ciuki_isapnp_logical *) __attribute__((weak));
int audiomore_pnp_inventory_activate(const struct ciuki_isapnp_device *,int,gen_t,int,gen_t,int,gen_t) __attribute__((weak));
int firmware_inventory_page(struct ciuki_firmware_page *) __attribute__((weak));
static struct ndis_isa_device *devices[NDIS_ISA_DEVICES];
static unsigned device_count;

static enum res_type res_of(unsigned type)
{ return type==NDIS_CM_IO?RES_PORT:type==NDIS_CM_IRQ?RES_IRQ:type==NDIS_CM_DMA?RES_DMA:RES_MMIO; }
int ndis_isa_registry_busy(void *owner,unsigned type,uint32_t start,uint32_t length,bool shared)
{
    enum res_type want=res_of(type);
    if(!length || start>UINT32_MAX-length) return 1;
    for(unsigned i=0;i<registry_count();i++) {
        const struct resource *r=registry_get(i);
        if(!r || r->type!=want || r->state==RS_RELEASED || r->state==RS_DISCOVERED) continue;
        if(!(start<r->end && r->start<start+length)) continue;
        if(owner && r->owner && !strncmp(r->owner,(const char *)owner,64)) continue;
        if(want==RES_IRQ && shared && r->shareable && r->state!=RS_QUARANTINED) continue;
        return 1;
    }
    return 0;
}
static int held_by_other(const struct ndis_cm_assignment *a)
{
    for(unsigned i=0;i<a->count;i++)
        if(ndis_isa_registry_busy(0,a->item[i].type,a->item[i].start,a->item[i].length,false)) return 1;
    return 0;
}
static struct ndis_isa_device *slot_new(void)
{
    if(device_count==NDIS_ISA_DEVICES) return 0;
    struct ndis_isa_device *d=devices[device_count];
    if(!d && !(d=devices[device_count]=kpages_alloc_owner(sizeof(*d),MM_NET))) return 0;
    memset(d,0,sizeof(*d));ndis_cm_requirements_init(&d->requirements);
    return d;
}
/* ISA PnP resource data to logical configurations: one per dependent
 * function (the independent entries first), or one with the independent
 * entries when the card has no dependent functions. I/O and memory
 * descriptors give base bounds and an alignment step; the CM range's max
 * is the last byte. */
static int pnp_entry(struct ndis_cm_requirements *r,const struct ciuki_isapnp_option *o)
{
    if(o->type==CIUKI_ISAPNP_IRQ) {
        uint16_t mask=(uint16_t)(o->mask&0xfffbu);
        if(o->mask&4u) mask|=1u<<9;                           /* IRQ2 is line 9 on an AT */
        return mask?ndis_cm_add_mask(r,NDIS_CM_IRQ,0,mask):1;
    }
    if(o->type==CIUKI_ISAPNP_DMA) {
        uint16_t mask=(uint16_t)(o->mask&0xefu);
        return mask?ndis_cm_add_mask(r,NDIS_CM_DMA,NDIS_CM_DMA_8,mask):1;
    }
    if(!o->size || o->max<o->min || o->max>UINT32_MAX-(o->size-1u)) return 0;
    uint32_t align=o->align?o->align:1u;
    if(align&(align-1u)) align=1u;                            /* a non-power-of-two step: every base */
    if(o->min&(align-1u)) align=o->min&(~o->min+1u);
    struct ndis_cm_range g={o->min,o->max+o->size-1u,o->size,align,
        o->type==CIUKI_ISAPNP_IO?((o->flags&1u)?NDIS_CM_DECODE_16:NDIS_CM_DECODE_10):0u};
    return ndis_cm_add_ranges(r,o->type==CIUKI_ISAPNP_IO?NDIS_CM_IO:NDIS_CM_MEM,0,&g,1);
}
static int pnp_requirements(struct ndis_cm_requirements *r,const struct ciuki_isapnp_logical *l)
{
    static const uint16_t priority[3]={NDIS_LCPRI_DESIRED,NDIS_LCPRI_NORMAL,NDIS_LCPRI_SUBOPTIMAL};
    unsigned sets=l->dependent_sets?l->dependent_sets:1;
    for(unsigned s=0;s<sets;s++) {
        if(!ndis_cm_config_begin(r)) return 0;
        for(unsigned i=0;i<l->option_count;i++) {
            const struct ciuki_isapnp_option *o=&l->option[i];
            if(o->set!=CIUKI_ISAPNP_INDEPENDENT) continue;
            if(!pnp_entry(r,o)) return 0;
        }
        for(unsigned i=0;l->dependent_sets && i<l->option_count;i++) {
            const struct ciuki_isapnp_option *o=&l->option[i];
            if(o->set!=s) continue;
            r->config[r->configs-1].priority=o->priority<3?priority[o->priority]:NDIS_LCPRI_SUBOPTIMAL;
            if(!pnp_entry(r,o)) return 0;
        }
    }
    return 1;
}
static void pnp_boot(struct ndis_isa_device *d,const struct ciuki_isapnp_logical *l)
{
    if(!l->active || !l->current_count) return;
    struct ndis_cm_assignment *a=&d->boot;
    for(unsigned i=0;i<l->current_count && a->count<NDIS_CM_ASSIGNED;i++) {
        const struct ciuki_isapnp_current *c=&l->current[i];
        if(c->end<c->start) return;
        unsigned type=c->type==CIUKI_ISAPNP_IO?NDIS_CM_IO:c->type==CIUKI_ISAPNP_MEM?NDIS_CM_MEM:
                      c->type==CIUKI_ISAPNP_IRQ?NDIS_CM_IRQ:NDIS_CM_DMA;
        uint8_t flags=type==NDIS_CM_IO?NDIS_CM_DECODE_10:0;
        a->item[a->count++]=(struct ndis_cm_item){(uint8_t)type,flags,0,c->start,
            type==NDIS_CM_IRQ || type==NDIS_CM_DMA?1u:c->end-c->start+1u};
    }
    d->has_boot=true;
}
static void pnp_candidates(void)
{
    if(!audiomore_pnp_inventory_describe) return;
    struct ciuki_isapnp_logical *l=desktop_buffer_alloc(sizeof(*l),MM_NET);
    if(!l) return;
    for(unsigned index=0;index<64;index++) {
        int e=audiomore_pnp_inventory_describe(index,l);
        if(e) break;
        if(l->leased || !l->id_count) continue;                  /* a native network client owns it */
        char compatible[4][8];unsigned n=0;
        for(unsigned k=1;k<l->id_count && k<5;k++) memcpy(compatible[n++],l->ids[k],8);
        struct ndis_isa_device *d=slot_new();if(!d) break;
        if(!ndis_isa_pnp_identity(&d->id,l->card_id,l->ldn,l->devices_on_card>1,l->serial,l->ids[0],compatible,n) ||
           !pnp_requirements(&d->requirements,l)) {
            klog("[ndis] ISA PnP device %u (%s): resource data not usable",index,l->ids[0]);continue;
        }
        pnp_boot(d,l);
        if(d->has_boot && held_by_other(&d->boot)) continue;      /* active and owned (audio, a native driver) */
        d->source=index;device_count++;
    }
    desktop_buffer_free(l,sizeof(*l),MM_NET);
}
/* Firmware record resources (inventory.c extent types: 0 I/O, 1 IRQ,
 * 2 DMA, 3 memory) as a boot configuration. */
static int firmware_boot(struct ndis_isa_device *d,const struct ciuki_firmware_record *r)
{
    for(unsigned i=0;i<r->resource_count && i<8;i++) {
        const struct ciuki_firmware_resource *x=&r->resources[i];
        if(x->end<=x->start || x->end>0x100000000ull || x->type>3 || d->boot.count==NDIS_CM_ASSIGNED) return 0;
        static const uint8_t types[4]={NDIS_CM_IO,NDIS_CM_IRQ,NDIS_CM_DMA,NDIS_CM_MEM};
        uint8_t flags=x->type==1?(uint8_t)(((x->flags&1u)?0u:NDIS_CM_IRQ_LEVEL)|((x->flags&2u)?0u:NDIS_CM_IRQ_SHARE)):0;
        d->boot.item[d->boot.count++]=(struct ndis_cm_item){types[x->type],flags,0,(uint32_t)x->start,(uint32_t)(x->end-x->start)};
    }
    d->has_boot=d->boot.count>0;d->boot.config=NDIS_CM_NO_CONFIG;
    return d->has_boot;
}
static int firmware_candidates(void)
{
    if(!firmware_inventory_page) return 0;
    struct ciuki_firmware_page *p=desktop_buffer_alloc(sizeof(*p),MM_NET);
    if(!p) return -ENOMEM;
    *p=(struct ciuki_firmware_page){.version=CIUKI_FIRMWARE_VERSION,.size=sizeof(*p)};
    int e=firmware_inventory_page(p);
    if(!e && (p->flags&CIUKI_FIRMWARE_PENDING)) e=-EAGAIN;
    while(!e) {
        for(unsigned i=0;i<p->count && i<CIUKI_FIRMWARE_PAGE_RECORDS;i++) {
            const struct ciuki_firmware_record *r=&p->records[i];
            if(r->origin!=CIUKI_FIRMWARE_ACPI || !r->hid[0] || !r->resource_count || r->state==CIUKI_FIRMWARE_UNSUPPORTED ||
               (r->flags&CIUKI_FIRMWARE_TRUNCATED)) continue;
            struct ndis_isa_device *d=slot_new();if(!d) break;
            char cid[4][32];unsigned n=0;
            for(unsigned c=0;c<r->cid_count && c<4;c++) { memcpy(cid[n],r->cid[c],32);cid[n][31]=0;if(cid[n][0]) n++; }
            char hid[32];memcpy(hid,r->hid,32);hid[31]=0;
            if(!ndis_isa_firmware_identity(&d->id,true,hid,cid,n,r->id) || !firmware_boot(d,r) || held_by_other(&d->boot)) continue;
            d->source=r->id;device_count++;
        }
        if(!p->next) break;
        p->cursor=p->next;e=firmware_inventory_page(p);
    }
    desktop_buffer_free(p,sizeof(*p),MM_NET);
    return e;
}
int ndis_isa_enumerate(void)
{
    /* Root devices (installed legacy cards) are kept; the enumerated ones
     * are found again. */
    unsigned kept=0;
    for(unsigned i=0;i<device_count;i++) if(devices[i]->id.origin==NDIS_ISA_ROOT || devices[i]->pinned) {
        struct ndis_isa_device *t=devices[kept];devices[kept++]=devices[i];devices[i]=t;
    }
    device_count=kept;
    pnp_candidates();
    return firmware_candidates();
}
unsigned ndis_isa_count(void) { return device_count; }
void ndis_isa_pin(unsigned i) { if(i<device_count) devices[i]->pinned=true; }
const struct ndis_isa_device *ndis_isa_get(unsigned i) { return i<device_count?devices[i]:0; }
static int same_id(const char *a,const char *b)
{
    for(;*a && *b;a++,b++) { int x=*a>='a' && *a<='z'?*a-32:*a,y=*b>='a' && *b<='z'?*b-32:*b;if(x!=y) return 0; }
    return !*a && !*b;
}
const struct ndis_isa_device *ndis_isa_find(const char *id)
{
    for(unsigned i=0;id && i<device_count;i++) if(same_id(devices[i]->id.device_id,id)) return devices[i];
    return 0;
}
int ndis_isa_add_root(const char *inf_id,unsigned instance,const struct ndis_cm_requirements *r)
{
    struct ndis_isa_identity id;
    if(!r || !ndis_isa_root_identity(&id,inf_id,instance)) return -EINVAL;
    if(ndis_isa_find(id.device_id)) return -EEXIST;
    struct ndis_isa_device *d=slot_new();if(!d) return -ENOSPC;
    d->id=id;d->requirements=*r;d->source=instance;device_count++;
    return 0;
}
static int busy_exclusive(void *owner,unsigned type,uint32_t start,uint32_t length,bool shared)
{ (void)shared;return ndis_isa_registry_busy(owner,type,start,length,false); }
static int allocate(unsigned i,const struct ndis_cm_assignment *forced,bool exclusive)
{
    if(i>=device_count) return -ENODEV;
    struct ndis_isa_device *d=devices[i];
    const struct ndis_cm_claims claims={exclusive?busy_exclusive:ndis_isa_registry_busy,0};
    d->allocated=ndis_cm_allocate(&d->requirements,forced,d->has_boot?&d->boot:0,&claims,&d->assignment,&d->problem,&d->why)!=0;
    if(!d->allocated) klog("[ndis] %s: no resources (code %u, %s)",d->id.device_id,(unsigned)d->problem,d->why?d->why:"?");
    if(d->allocated && exclusive) for(unsigned j=0;j<d->assignment.count;j++)
        if(d->assignment.item[j].type==NDIS_CM_IRQ) d->assignment.item[j].flags&=(uint8_t)~NDIS_CM_IRQ_SHARE;
    return d->allocated?0:-EBUSY;
}
int ndis_isa_allocate(unsigned i,const struct ndis_cm_assignment *forced) { return allocate(i,forced,false); }
int ndis_isa_allocate_exclusive(unsigned i,const struct ndis_cm_assignment *forced) { return allocate(i,forced,true); }
int ndis_isa_claim(const struct ndis_cm_assignment *a,const char *owner,struct ndis_isa_claims *c)
{
    if(!a || !owner || !c || a->count>NDIS_CM_ASSIGNED) return -EINVAL;
    memset(c,0,sizeof(*c));
    int e=0;
    for(unsigned i=0;i<a->count && !e;i++) {
        const struct ndis_cm_item *x=&a->item[i];
        bool share=x->type==NDIS_CM_IRQ && (x->flags&NDIS_CM_IRQ_SHARE);
        if(!x->length || x->start>UINT32_MAX-x->length) { e=-EINVAL;break; }
        int h=registry_claim(res_of(x->type==NDIS_CM_IO && (x->flags&NDIS_CM_IO_MEMORY)?NDIS_CM_MEM:x->type),
                             x->start,x->start+x->length,owner,share);
        if(h<0) { e=h;break; }
        c->handle[c->count]=h;c->generation[c->count]=registry_get((unsigned)h)->generation;c->count++;
    }
    if(e) {                                                   /* nothing touched the hardware: CLAIMED rollback */
        for(unsigned i=c->count;i--;) (void)registry_release(c->handle[i],c->generation[i]);
        c->count=0;return e;
    }
    for(unsigned i=0;i<c->count && !e;i++) e=registry_activate(c->handle[i],c->generation[i]);
    if(e) { ndis_isa_quarantine(c);return e; }
    return 0;
}
void ndis_isa_quarantine(struct ndis_isa_claims *c)
{
    for(unsigned i=0;c && i<c->count;i++) (void)registry_quarantine(c->handle[i],c->generation[i]);
}
int ndis_isa_activate(unsigned index,const struct ndis_cm_assignment *a,const struct ndis_isa_claims *claims)
{
    const struct ndis_isa_device *d=ndis_isa_get(index);
    if(!d || !a || !claims || a->count!=claims->count) return -EINVAL;
    if(d->id.origin!=NDIS_ISA_PNP) return 0; /* root jumpers or firmware _CRS */
    if(!audiomore_pnp_inventory_activate || !audiomore_pnp_inventory_describe) return -ENOTSUP;
    struct ciuki_isapnp_logical *l=desktop_buffer_alloc(sizeof(*l),MM_NET);if(!l) return -ENOMEM;
    int e=audiomore_pnp_inventory_describe(d->source,l);
    struct ciuki_isapnp_device tuple={.index=d->source};
    int h[3]={-1,-1,-1};gen_t g[3]={0};
    if(!e) {
        tuple.id_count=l->id_count;tuple.active=l->active;memcpy(tuple.ids,l->ids,sizeof(tuple.ids));
        for(unsigned i=0;i<a->count;i++) {
            const struct ndis_cm_item *x=&a->item[i];
            unsigned slot=x->type==NDIS_CM_IO && !(x->flags&NDIS_CM_IO_MEMORY)?0u:x->type==NDIS_CM_IRQ?1u:x->type==NDIS_CM_DMA?2u:3u;
            if(slot==3 || h[slot]>=0) { e=-ENOTSUP;break; }
            h[slot]=claims->handle[i];g[slot]=claims->generation[i];
            if(!slot) { tuple.base=x->start;tuple.span=x->length; }
            else if(slot==1) tuple.irq=x->start;else tuple.dma=x->start;
        }
        if(!e) e=audiomore_pnp_inventory_activate(&tuple,h[0],g[0],h[1],g[1],h[2],g[2]);
    }
    desktop_buffer_free(l,sizeof(*l),MM_NET);
    if(e) klog("[ndis] %s: ISA PnP activation failed (%d)",d->id.device_id,e);
    return e;
}
/* HKR\LogConfig\<NNNN> values (the importer's multi-strings of "Key=Value"
 * lines) back into requirements, in value-name order. */
static int logconfig_requirements(const struct ndp_manifest *m,struct ndis_cm_requirements *r)
{
    ndis_cm_requirements_init(r);
    for(unsigned config=0;config<NDIS_CM_CONFIGS;config++) {
        char name[8];ksnprintf(name,sizeof(name),"%04u",config);
        const struct ndp_value_view *found=0;struct ndp_value_view v;
        for(unsigned i=0;i<m->parameter_count && !found;i++)
            if(ndp_value_at(m,i,&v) && v.type==NDP_MULTI_STRING && same_id(v.key,"adapter/LogConfig") && same_id(v.name,name)) found=&v;
        if(!found) return 1;
        if(!found->bytes || found->data[found->bytes-1] || !ndis_cm_config_begin(r)) return 0;
        for(uint32_t at=0;at<found->bytes && found->data[at];) {
            const char *line=(const char *)found->data+at;size_t n=strlen(line);
            char key[32],value[512];const char *eq=line;while(*eq && *eq!='=') eq++;
            if(!*eq || (size_t)(eq-line)>=sizeof(key) || n-(size_t)(eq-line)>sizeof(value)) return 0;
            memcpy(key,line,(size_t)(eq-line));key[eq-line]=0;memcpy(value,eq+1,n-(size_t)(eq-line));
            const char *why=0;if(!ndis_cm_config_line(r,key,value,&why)) return 0;
            at+=(uint32_t)n+1u;
        }
    }
    return 1;
}
unsigned ndis_isa_roots_from_packages(const struct ndis_nonpci_package *list,unsigned count)
{
    unsigned added=0;
    struct ndis_cm_requirements *r=desktop_buffer_alloc(sizeof(*r),MM_NET);
    if(!r) return 0;
    for(unsigned i=0;list && i<count;i++) {
        const struct ndp_manifest *m=list[i].package;
        if(!m || m->device.slot!=NDIS_ISA_ROOT) continue;
        if(!logconfig_requirements(m,r)) { klog("[ndis] %s: LogConfig not usable (code %u)",m->package,NDIS_CM_PROB_NO_VALID_LOG_CONF);continue; }
        int e=ndis_isa_add_root(m->hardware_id,m->device.function,r);
        if(!e) added++;
        else if(e!=-EEXIST) klog("[ndis] %s: root device not added (%d)",m->package,e);
    }
    desktop_buffer_free(r,sizeof(*r),MM_NET);
    return added;
}
int ndis_isa_package_for(const struct ndis_isa_device *d,const struct ndis_nonpci_package *list,unsigned count)
{
    uint32_t key[8];int best=-1;unsigned best_rank=0;
    if(!d || !list || !ndis_isa_device_key(&d->id,key)) return -1;
    for(unsigned i=0;i<count;i++) {
        const struct ndp_manifest *m=list[i].package;
        if(!m || memcmp(&m->device,key,sizeof(m->device))) continue;
        unsigned rank=ndis_isa_id_rank(&d->id,m->hardware_id);
        if(rank>best_rank) { best_rank=rank;best=(int)i; }
    }
    return best;
}
int ndis_isa_attempt_key(const struct ndis_isa_device *d,struct kattempt_key *k)
{
    char id[16];uint16_t vendor,product;
    return d && k && ndis_isa_attempt_id(&d->id,id,&vendor,&product) && kattempt_key_make(k,id,KATTEMPT_ISAPNP,vendor,product);
}
