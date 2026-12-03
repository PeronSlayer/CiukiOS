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
#include "ownership.h"
#include "../acpi/device.h"
#include "../acpi/pnpbios.h"
int firmware_isa_resources(unsigned,struct ndis_cm_requirements *,struct ndis_cm_assignment *) __attribute__((weak));
int firmware_isa_apply(unsigned,const struct ndis_cm_assignment *) __attribute__((weak));
int firmware_pnp_resources(unsigned,struct ndis_isa_identity *,struct ndis_cm_requirements *,struct ndis_cm_assignment *) __attribute__((weak));
int firmware_pnp_apply(unsigned,const struct ndis_cm_assignment *) __attribute__((weak));
int firmware_isa_restore_inactive(unsigned) __attribute__((weak));
int firmware_pnp_restore_inactive(unsigned) __attribute__((weak));
int firmware_isa_original_resources(unsigned,struct ndis_cm_assignment *) __attribute__((weak));
int firmware_pnp_original_resources(unsigned,struct ndis_cm_assignment *) __attribute__((weak));
bool firmware_isa_configurable(unsigned) __attribute__((weak));
bool firmware_pnp_configurable(unsigned) __attribute__((weak));
bool firmware_isa_affected(unsigned,unsigned) __attribute__((weak));
int ndis_installed_isa_reconfigure(unsigned) __attribute__((weak));
int audiomore_pnp_inventory_describe(unsigned,struct ciuki_isapnp_logical *) __attribute__((weak));
int audiomore_pnp_inventory_activate(const struct ciuki_isapnp_device *,int,gen_t,int,gen_t,int,gen_t) __attribute__((weak));
int audiomore_pnp_inventory_configure(const struct ciuki_isapnp_assignment *) __attribute__((weak));
int audiomore_pnp_inventory_restore(unsigned) __attribute__((weak));
int audiomore_pnp_inventory_restore_inactive(unsigned) __attribute__((weak));
int firmware_inventory_page(struct ciuki_firmware_page *) __attribute__((weak));
int ndis_isa_settings_load(const struct ndis_isa_identity *,uint32_t *,struct ndis_cm_assignment *) __attribute__((weak));
int ndis_isa_settings_save(const struct ndis_isa_identity *,uint32_t,const struct ndis_cm_assignment *) __attribute__((weak));
static struct ndis_isa_device *devices[NDIS_ISA_DEVICES];
static unsigned device_count;
static bool preserve_indices;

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
        if(owner && r->owner && r->state!=RS_QUARANTINED && !strncmp(r->owner,(const char *)owner,64)) continue;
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
        unsigned width=o->flags&3u,flags=(o->flags&4u)?NDIS_CM_DMA_MASTER:0;
        if(width==3) return 0;
        if(width==0) mask&=0x0fu;
        else if(width==2) { mask&=0xe0u;flags|=NDIS_CM_DMA_16; }
        else flags|=NDIS_CM_DMA_CHANNEL_WIDTH;
        return mask?ndis_cm_add_mask(r,NDIS_CM_DMA,flags,mask):0;
    }
    if(!o->size || o->max<o->min || o->max>UINT32_MAX-(o->size-1u)) return 0;
    uint32_t align=o->align?o->align:1u;
    if(align&(align-1u)) align=1u;                            /* a non-power-of-two step: every base */
    if(o->min&(align-1u)) align=o->min&(~o->min+1u);
    struct ndis_cm_range g={o->min,o->max+o->size-1u,o->size,align,
        o->type==CIUKI_ISAPNP_IO?((o->flags&1u)?NDIS_CM_DECODE_16:NDIS_CM_DECODE_10):
        ((o->flags&0x80u)?NDIS_CM_MEM_32BIT:0u)|((o->flags&1u)?0u:NDIS_CM_MEM_READONLY)};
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
        uint32_t base=type==NDIS_CM_IRQ && c->start==2?9u:c->start;
        a->item[a->count++]=(struct ndis_cm_item){(uint8_t)type,flags,0,base,
            type==NDIS_CM_IRQ || type==NDIS_CM_DMA?1u:c->end-c->start+1u};
    }
    /* Linux's current-resource reader reports bases without range lengths.
     * Recover a complete boot tuple from a single matching option set; a
     * one-byte port/MMIO grant would fault an otherwise valid driver. */
    struct ndis_cm_assignment chosen;
    for(unsigned c=0;c<d->requirements.configs;c++) {
        const struct ndis_cm_config *config=&d->requirements.config[c];
        if(config->count!=a->count || config->count>NDIS_CM_ASSIGNED) continue;
        memset(&chosen,0,sizeof(chosen));chosen.config=(uint16_t)c;chosen.count=config->count;
        unsigned used[5]={0};bool valid=true;
        for(unsigned j=0;j<config->count && valid;j++) {
            const struct ndis_cm_entry *e=&d->requirements.entry[config->first+j];
            unsigned ordinal=0;const struct ndis_cm_item *current=NULL;
            for(unsigned k=0;k<a->count;k++) if(a->item[k].type==e->type && ordinal++==used[e->type]) { current=&a->item[k];break; }
            used[e->type]++;
            if(!current) { valid=false;break; }
            chosen.item[j]=*current;chosen.item[j].flags=e->flags;
            if(e->type==NDIS_CM_DMA && (e->flags&NDIS_CM_DMA_CHANNEL_WIDTH))
                chosen.item[j].flags=(uint8_t)((e->flags&~(NDIS_CM_DMA_CHANNEL_WIDTH|3u))|
                    (current->start>=5?NDIS_CM_DMA_16:NDIS_CM_DMA_8));
            if(e->type==NDIS_CM_IO || e->type==NDIS_CM_MEM) {
                bool found=false;
                for(unsigned k=0;k<e->count && !found;k++) {
                    const struct ndis_cm_range *g=&d->requirements.range[e->first+k];
                    if(current->start>=g->min && !(current->start&(g->align-1u)) &&
                       (uint64_t)current->start+g->length-1u<=g->max) {
                        chosen.item[j].length=g->length;chosen.item[j].flags=(uint8_t)g->flags;found=true;
                    }
                }
                if(!found) valid=false;
            }
        }
        if(valid && ndis_cm_fits(&d->requirements,&chosen,NULL)) { d->boot=chosen;d->has_boot=true;return; }
    }
    /* The raw bases remain available for the native-owner exclusion below.
     * Without a matching descriptor set CM allocates and programs a whole
     * configuration instead of trusting an incomplete boot tuple. */
    d->has_boot=false;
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
        bool retained=false;
        struct ndis_isa_identity identity;
        if(ndis_isa_pnp_identity(&identity,l->card_id,l->ldn,l->devices_on_card>1,l->serial,l->ids[0],NULL,0))
            for(unsigned k=0;k<device_count;k++) if((devices[k]->pinned || preserve_indices) &&
                !strncmp(devices[k]->id.device_id,identity.device_id,sizeof(identity.device_id)) &&
                !strncmp(devices[k]->id.instance,identity.instance,sizeof(identity.instance))) retained=true;
        if(retained) continue;
        char compatible[4][8];unsigned n=0;
        for(unsigned k=1;k<l->id_count && k<5;k++) memcpy(compatible[n++],l->ids[k],8);
        struct ndis_isa_device *d=slot_new();if(!d) break;
        if(!ndis_isa_pnp_identity(&d->id,l->card_id,l->ldn,l->devices_on_card>1,l->serial,l->ids[0],compatible,n) ||
           !pnp_requirements(&d->requirements,l)) {
            klog("[ndis] ISA PnP device %u (%s): resource data not usable",index,l->ids[0]);continue;
        }
        pnp_boot(d,l);
        if(l->active && held_by_other(&d->boot)) continue;      /* active and owned (audio, a native driver) */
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
            if(r->origin!=CIUKI_FIRMWARE_ACPI || !r->hid[0] || r->state==CIUKI_FIRMWARE_UNSUPPORTED ||
               (r->flags&CIUKI_FIRMWARE_TRUNCATED)) continue;
            bool retained=false;
            for(unsigned k=0;k<device_count;k++) if((devices[k]->pinned || preserve_indices) && devices[k]->id.origin==NDIS_ISA_ACPI && devices[k]->source==r->id) retained=true;
            if(retained) continue;
            struct ndis_isa_device *d=slot_new();if(!d) break;
            char cid[4][32];unsigned n=0;
            for(unsigned c=0;c<r->cid_count && c<4;c++) { memcpy(cid[n],r->cid[c],32);cid[n][31]=0;if(cid[n][0]) n++; }
            char hid[32];memcpy(hid,r->hid,32);hid[31]=0;
            if(!ndis_isa_firmware_identity(&d->id,true,hid,cid,n,r->id)) continue;
            int cached=firmware_isa_resources?firmware_isa_resources(r->id,&d->requirements,&d->boot):-ENOENT;
            if(cached && (cached!=-ENOENT || !firmware_boot(d,r))) continue;
            if(!cached) d->has_boot=d->boot.count!=0;
            if((!d->has_boot && !d->requirements.configs) || held_by_other(&d->boot)) continue;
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
    unsigned kept=preserve_indices?device_count:0;
    for(unsigned i=0;!preserve_indices && i<device_count;i++) if(devices[i]->id.origin==NDIS_ISA_ROOT || devices[i]->pinned) {
        struct ndis_isa_device *t=devices[kept];devices[kept++]=devices[i];devices[i]=t;
    }
    device_count=kept;
    pnp_candidates();
    int firmware=firmware_candidates();
    if(firmware || !firmware_pnp_resources) return firmware;
    for(unsigned handle=0;handle<255;handle++) {
        bool retained=false;
        for(unsigned i=0;i<device_count;i++) if((devices[i]->pinned || preserve_indices) && devices[i]->id.origin==NDIS_ISA_BIOS && devices[i]->source==handle) retained=true;
        if(retained) continue;
        struct ndis_isa_device *d=slot_new();if(!d) break;
        int e=firmware_pnp_resources(handle,&d->id,&d->requirements,&d->boot);
        if(e==-EAGAIN) return e;
        if(e || held_by_other(&d->boot)) continue;
        d->source=handle;d->has_boot=d->boot.count>0;device_count++;
    }
    return 0;
}
unsigned ndis_isa_count(void) { return device_count; }
void ndis_isa_pin(unsigned i) { if(i<device_count) { devices[i]->pinned=true;preserve_indices=true; } }
int ndis_isa_requery_cached(unsigned origin,unsigned source)
{
    if(origin!=NDIS_ISA_ACPI && origin!=NDIS_ISA_BIOS) return -EINVAL;
    struct ndis_isa_device *fresh=desktop_buffer_alloc(sizeof(*fresh),MM_NET);
    if(!fresh) return -ENOMEM;
    int result=0;
    for(unsigned i=0;i<device_count;i++) {
        struct ndis_isa_device *d=devices[i];
        if(d->id.origin!=origin || (source!=UINT32_MAX && d->source!=source &&
           !(origin==NDIS_ISA_ACPI && firmware_isa_affected && firmware_isa_affected(d->source,source)))) continue;
        if(d->allocated) { if(!result) result=-EBUSY;continue; }
        memset(fresh,0,sizeof(*fresh));
        int e=origin==NDIS_ISA_ACPI?(firmware_isa_resources?
            firmware_isa_resources(d->source,&fresh->requirements,&fresh->boot):-ENOENT):
            (firmware_pnp_resources?firmware_pnp_resources(d->source,&fresh->id,&fresh->requirements,&fresh->boot):-ENOENT);
        if(e==-ENOENT || e==-ENODEV) {
            d->missing=true;d->has_boot=false;memset(&d->boot,0,sizeof(d->boot));
            d->problem=24;d->why="device-not-present";continue;
        }
        if(e) { if(!result) result=e;continue; }
        if(origin==NDIS_ISA_BIOS && (strncmp(d->id.device_id,fresh->id.device_id,sizeof(d->id.device_id)) ||
           strncmp(d->id.instance,fresh->id.instance,sizeof(d->id.instance)))) {
            if(!result) result=-ESTALE;continue;
        }
        d->requirements=fresh->requirements;d->boot=fresh->boot;d->has_boot=d->boot.count!=0;
        d->missing=false;d->problem=0;d->why=NULL;
    }
    desktop_buffer_free(fresh,sizeof(*fresh),MM_NET);return result;
}
const struct ndis_isa_device *ndis_isa_get(unsigned i) { return i<device_count && !devices[i]->retired?devices[i]:0; }
static int same_id(const char *a,const char *b)
{
    for(;*a && *b;a++,b++) { int x=*a>='a' && *a<='z'?*a-32:*a,y=*b>='a' && *b<='z'?*b-32:*b;if(x!=y) return 0; }
    return !*a && !*b;
}
const struct ndis_isa_device *ndis_isa_find(const char *id)
{
    for(unsigned i=0;id && i<device_count;i++) if(!devices[i]->retired && same_id(devices[i]->id.device_id,id)) return devices[i];
    return 0;
}
int ndis_isa_add_root(const char *inf_id,unsigned instance,const struct ndis_cm_requirements *r)
{
    struct ndis_isa_identity id;
    if(!r || !ndis_isa_root_identity(&id,inf_id,instance)) return -EINVAL;
    const struct ndis_isa_device *existing=ndis_isa_find(id.device_id);
    if(existing) {
        /* An updated package may replace LogConfig after the old driver
         * released it; never rewrite the requirements of a live device. */
        for(unsigned i=0;i<device_count;i++) if(devices[i]==existing && !devices[i]->allocated) devices[i]->requirements=*r;
        return -EEXIST;
    }
    for(unsigned i=0;i<device_count;i++) if(devices[i]->retired && same_id(devices[i]->id.device_id,id.device_id)) {
        struct ndis_isa_device *d=devices[i];d->id=id;d->requirements=*r;d->retired=false;return 0;
    }
    struct ndis_isa_device *d=slot_new();if(!d) return -ENOSPC;
    d->id=id;d->requirements=*r;d->source=instance;device_count++;
    return 0;
}
static int busy_exclusive(void *owner,unsigned type,uint32_t start,uint32_t length,bool shared)
{ (void)shared;return ndis_isa_registry_busy(owner,type,start,length,false); }
static int settings_load(struct ndis_isa_device *d)
{
    if(d->settings_loaded) return 0;
    uint32_t flags=0;int e=ndis_isa_settings_load?ndis_isa_settings_load(&d->id,&flags,&d->saved):-ENOENT;
    if(e && e!=-ENOENT) { d->problem=NDIS_CM_PROB_NO_VALID_LOG_CONF;d->why="resource-settings-unreadable";return e; }
    d->forced=!!(flags&NDIS_CM_RECORD_FORCED);d->settings_loaded=true;return 0;
}
static int allocate(unsigned i,const struct ndis_cm_assignment *forced,bool exclusive)
{
    if(!ndis_isa_get(i) || devices[i]->missing) return -ENODEV;
    struct ndis_isa_device *d=devices[i];
    int stored=settings_load(d);if(stored) return stored;
    if(!forced && d->forced) forced=&d->saved;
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
int ndis_isa_release(struct ndis_isa_claims *c,registry_idle_proof_fn proof)
{
    if(!c || !proof || c->count>NDIS_CM_ASSIGNED) return -EINVAL;
    /* No range is reusable until the whole device is demonstrably idle. */
    for(unsigned i=0;i<c->count;i++) {
        int e=registry_quiesce(c->handle[i],c->generation[i],proof);
        if(e) { ndis_isa_quarantine(c);return e; }
    }
    for(unsigned i=0;i<c->count;i++) {
        int e=registry_release(c->handle[i],c->generation[i]);
        if(e) {
            for(unsigned k=i;k<c->count;k++) (void)registry_quarantine(c->handle[k],c->generation[k]);
            return e;
        }
    }
    c->count=0;return 0;
}
static struct ndis_isa_device *identity_device(const struct ndis_isa_identity *id)
{
    for(unsigned i=0;id && i<device_count;i++) if(!strncmp(devices[i]->id.device_id,id->device_id,sizeof(id->device_id)) &&
        !strncmp(devices[i]->id.instance,id->instance,sizeof(id->instance))) return devices[i];
    return NULL;
}
int ndis_isa_restore(const struct ndis_isa_identity *id)
{
    struct ndis_isa_device *d=identity_device(id);if(!d) return -ENODEV;
    if(id->origin==NDIS_ISA_ACPI) return firmware_isa_restore_inactive?firmware_isa_restore_inactive(d->source):-ENOTSUP;
    if(id->origin==NDIS_ISA_BIOS) return firmware_pnp_restore_inactive?firmware_pnp_restore_inactive(d->source):-ENOTSUP;
    if(id->origin==NDIS_ISA_PNP) return audiomore_pnp_inventory_restore_inactive?audiomore_pnp_inventory_restore_inactive(d->source):-ENOTSUP;
    return id->origin==NDIS_ISA_ROOT?0:-EINVAL;
}
int ndis_isa_restore_resources(const struct ndis_isa_identity *id,const char *owner,struct ndis_cm_assignment *a)
{
    struct ndis_isa_device *d=identity_device(id);if(!d || !a || !owner) return -EINVAL;
    memset(a,0,sizeof(*a));int e=0;
    if(id->origin==NDIS_ISA_ACPI) e=firmware_isa_original_resources?firmware_isa_original_resources(d->source,a):-ENOTSUP;
    else if(id->origin==NDIS_ISA_BIOS) e=firmware_pnp_original_resources?firmware_pnp_original_resources(d->source,a):-ENOTSUP;
    else if(id->origin==NDIS_ISA_PNP) *a=d->boot;
    else if(id->origin!=NDIS_ISA_ROOT) e=-EINVAL;
    if(e) return e;
    if(a->count>NDIS_CM_ASSIGNED) return -EINVAL;
    for(unsigned i=0;i<a->count;i++) {
        struct ndis_cm_item *x=&a->item[i];
        if(x->type==NDIS_CM_IRQ && x->start==2) x->start=9; /* AT IRQ2 pin, never mask the slave cascade */
        unsigned type=x->type==NDIS_CM_IO && (x->flags&NDIS_CM_IO_MEMORY)?NDIS_CM_MEM:x->type;
        if(ndis_isa_registry_busy((void *)owner,type,x->start,x->length,false)) return -EBUSY;
    }
    return 0;
}
static int guard_gap(const struct ndis_isa_claims *current,struct ndis_isa_restore_guard *guard,
                     const char *owner,enum res_type type,uint32_t at,uint32_t end,uint32_t *next)
{
    uint32_t covered=at;*next=end;
    for(unsigned i=0;i<current->count;i++) {
        const struct resource *r=registry_get((unsigned)current->handle[i]);
        if(!r || !registry_valid(current->handle[i],current->generation[i]) || r->state!=RS_ACTIVE ||
           !ndis_owner_matches(r->owner,owner)) return -ESTALE;
        if(r->type!=type) continue;
        if(r->start<=at && at<r->end && covered<r->end) covered=r->end;
        else if(r->start>at && r->start<*next) *next=r->start;
    }
    for(;guard;guard=guard->next) {
        const struct resource *r=registry_get((unsigned)guard->handle);
        if(!r || !registry_valid(guard->handle,guard->generation) || !ndis_owner_matches(r->owner,owner)) return -ESTALE;
        if(r->type!=type) continue;
        if(r->start<=at && at<r->end && covered<r->end) covered=r->end;
        else if(r->start>at && r->start<*next) *next=r->start;
    }
    if(covered>at) { *next=covered<end?covered:end;return 1; }
    return 0;
}
void ndis_isa_restore_quarantine(struct ndis_isa_restore_guard *g)
{ for(;g;g=g->next) (void)registry_quarantine(g->handle,g->generation); }
int ndis_isa_restore_reserve(const struct ndis_isa_identity *id,const char *owner,const struct ndis_isa_claims *current,
                           struct ndis_cm_assignment *a,struct ndis_isa_restore_guard **guards)
{
    if(!current || current->count>NDIS_CM_ASSIGNED || !guards || *guards) return -EINVAL;
    int e=ndis_isa_restore_resources(id,owner,a);if(e) return e;
    for(unsigned i=0;i<a->count;i++) {
        const struct ndis_cm_item *x=&a->item[i];
        unsigned type=x->type==NDIS_CM_IO && (x->flags&NDIS_CM_IO_MEMORY)?NDIS_CM_MEM:x->type;
        if(type<NDIS_CM_MEM || type>NDIS_CM_IRQ || !x->length || x->start>UINT32_MAX-x->length) { e=-EINVAL;break; }
        const enum res_type rtype=res_of(type);uint32_t at=x->start,end=at+x->length;
        while(at<end) {
            uint32_t next;int covered=guard_gap(current,*guards,owner,rtype,at,end,&next);
            if(covered<0) { e=covered;break; }
            if(!covered) {
                struct ndis_isa_restore_guard *g=desktop_buffer_alloc(sizeof(*g),MM_NET);
                if(!g) { e=-ENOMEM;break; }
                int h=registry_claim(rtype,at,next,owner,false);
                if(h<0) { desktop_buffer_free(g,sizeof(*g),MM_NET);e=h;break; }
                *g=(struct ndis_isa_restore_guard){*guards,h,registry_get((unsigned)h)->generation};*guards=g;
            }
            at=next;
        }
        if(e) break;
    }
    if(!e) for(struct ndis_isa_restore_guard *g=*guards;g;g=g->next)
        if((e=registry_activate(g->handle,g->generation))) break;
    if(e) { /* No firmware call began. Release only never-active reservations. */
        struct ndis_isa_restore_guard **link=guards;
        while(*link) {
            struct ndis_isa_restore_guard *g=*link;const struct resource *r=registry_get((unsigned)g->handle);
            if(r && r->state==RS_CLAIMED && !registry_release(g->handle,g->generation)) {
                *link=g->next;desktop_buffer_free(g,sizeof(*g),MM_NET);
            } else { (void)registry_quarantine(g->handle,g->generation);link=&g->next; }
        }
    }
    return e;
}
int ndis_isa_restore_release(struct ndis_isa_restore_guard **guards,registry_idle_proof_fn proof)
{
    if(!guards || !proof) return -EINVAL;
    for(struct ndis_isa_restore_guard *g=*guards;g;g=g->next) {
        int e=registry_quiesce(g->handle,g->generation,proof);
        if(e) { ndis_isa_restore_quarantine(*guards);return e; }
    }
    while(*guards) {
        struct ndis_isa_restore_guard *g=*guards;int e=registry_release(g->handle,g->generation);
        if(e) { ndis_isa_restore_quarantine(*guards);return e; }
        *guards=g->next;desktop_buffer_free(g,sizeof(*g),MM_NET);
    }
    return 0;
}
void ndis_isa_stopped(const struct ndis_isa_identity *id)
{
    struct ndis_isa_device *d=identity_device(id);if(!d) return;
    d->allocated=false;memset(&d->assignment,0,sizeof(d->assignment));
    d->restart=false;
}
bool ndis_isa_configurable(unsigned index)
{
    const struct ndis_isa_device *d=ndis_isa_get(index);if(!d) return false;
    return d->id.origin==NDIS_ISA_PNP ||
        (d->id.origin==NDIS_ISA_ACPI && firmware_isa_configurable && firmware_isa_configurable(d->source)) ||
        (d->id.origin==NDIS_ISA_BIOS && firmware_pnp_configurable && firmware_pnp_configurable(d->source));
}
int ndis_isa_retire(unsigned index)
{
    const struct ndis_isa_device *view=ndis_isa_get(index);if(!view) return -ENODEV;
    if(view->allocated) return -EBUSY;
    struct ndis_isa_device *d=devices[index];struct ndis_cm_assignment none={0};
    /* A durable newer automatic record is a tombstone: a crash can never
     * resurrect the older slot's ForcedConfig during removal/reinstallation. */
    int e=ndis_isa_settings_save?ndis_isa_settings_save(&d->id,0,&none):-ENOTSUP;
    if(e) return e;
    d->saved=none;d->forced=d->restart=false;d->settings_loaded=true;
    d->retired=d->id.origin==NDIS_ISA_ROOT;return 0;
}
int ndis_isa_activate(unsigned index,const struct ndis_cm_assignment *a,const struct ndis_isa_claims *claims)
{
    const struct ndis_isa_device *d=ndis_isa_get(index);
    if(!d || !a || !claims || a->count!=claims->count) return -EINVAL;
    if(d->id.origin==NDIS_ISA_ACPI)
        return firmware_isa_apply?firmware_isa_apply(d->source,a):-ENOTSUP;
    if(d->id.origin==NDIS_ISA_BIOS)
        return firmware_pnp_apply?firmware_pnp_apply(d->source,a):-ENOTSUP;
    if(d->id.origin!=NDIS_ISA_PNP) return d->id.origin==NDIS_ISA_ROOT?0:-ENOTSUP;
    if(!audiomore_pnp_inventory_configure || !audiomore_pnp_inventory_describe) return -ENOTSUP;
    struct ciuki_isapnp_logical *l=desktop_buffer_alloc(sizeof(*l),MM_NET);if(!l) return -ENOMEM;
    int e=audiomore_pnp_inventory_describe(d->source,l);
    struct ciuki_isapnp_assignment tuple={.index=d->source};
    if(!e) {
        tuple.id_count=l->id_count;memcpy(tuple.ids,l->ids,sizeof(tuple.ids));
        if(a->count>CIUKI_ISAPNP_ASSIGNMENTS) e=-E2BIG;
        for(unsigned i=0;!e && i<a->count;i++) {
            const struct ndis_cm_item *x=&a->item[i];
            unsigned type=x->type==NDIS_CM_IO && !(x->flags&NDIS_CM_IO_MEMORY)?CIUKI_ISAPNP_IO:
                          x->type==NDIS_CM_MEM?CIUKI_ISAPNP_MEM:x->type==NDIS_CM_IRQ?CIUKI_ISAPNP_IRQ:
                          x->type==NDIS_CM_DMA?CIUKI_ISAPNP_DMA:0;
            if(!type) { e=-EINVAL;break; }
            tuple.item[tuple.count++]=(struct ciuki_isapnp_assigned){type,x->flags,x->start,x->length,claims->handle[i],claims->generation[i]};
        }
        if(!e) e=audiomore_pnp_inventory_configure(&tuple);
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

/* The Resources page operates on copies. No query or save changes a live
 * assignment; SYSTEM persistence must succeed before the restart flag. */
int ndis_isa_resources(struct ciuki_isa_resources *r)
{
    if(!r || !ndis_isa_get(r->index)) return -ENODEV;
    struct ndis_isa_device *d=devices[r->index];uint32_t key[8];
    if(!ndis_isa_device_key(&d->id,key) || memcmp(key,r->key,sizeof(key))) return -ESTALE;
    ndis_isa_pin(r->index); /* the SYSTEM operation may sleep; retain this identity */
    /* A bad boot record blocks activation, but must not prevent an
     * administrator from replacing it through the Resources page. Reads
     * expose the problem and the firmware/basic configurations. */
    (void)settings_load(d);
    const struct ndis_cm_requirements *q=&d->requirements;
    struct ndis_cm_assignment a={0};
    char owner[16];uint16_t vendor,product;
    if(!ndis_isa_attempt_id(&d->id,owner,&vendor,&product)) return -EINVAL;
    const struct ndis_cm_claims claims={ndis_isa_registry_busy,owner};
    const char *why=NULL;
    if(r->action==CIUKI_ISA_RES_STATE || r->action==CIUKI_ISA_RES_CURRENT) {
        a=d->allocated?d->assignment:d->has_boot?d->boot:a;
        /* A pending forced configuration is shown as the editable setting;
         * inventory still reports the live hardware assignment. */
        if(r->action==CIUKI_ISA_RES_STATE && d->forced) a=d->saved;
    } else if(r->action==CIUKI_ISA_RES_CONFIG) {
        if(r->config>=q->configs) return -EINVAL;
        const struct ndis_cm_config *c=&q->config[r->config];
        a.config=(uint16_t)r->config;a.count=c->count;
        if(a.count>NDIS_CM_ASSIGNED) return -E2BIG;
        for(unsigned i=0;i<a.count;i++) {
            if(!ndis_cm_choice(q,r->config,i,0,&a.item[i])) return -EINVAL;
        }
    } else if(r->action==CIUKI_ISA_RES_VALUE) {
        uint32_t cursor=r->cursor;int conflict=0;
        if(!ndis_cm_value(q,r->config,r->entry,&claims,&cursor,&r->start,&r->length,&conflict)) { r->next=0;return 0; }
        struct ndis_cm_item x;
        if(r->entry>=CIUKI_ISA_DEVICE_RESOURCES || !ndis_cm_choice(q,r->config,r->entry,r->cursor,&x)) return -EINVAL;
        r->item[r->entry]=(struct ciuki_isa_resource_item){x.type,x.flags,x.start,x.length};
        r->next=cursor;r->conflict=(uint32_t)conflict;return 0;
    } else if(r->action==CIUKI_ISA_RES_SAVE || r->action==CIUKI_ISA_RES_AUTOMATIC) {
        bool forced=r->action==CIUKI_ISA_RES_SAVE;
        if(forced) {
            if(r->count>NDIS_CM_ASSIGNED || r->config>UINT16_MAX) return -EINVAL;
            a.config=(uint16_t)r->config;a.count=(uint16_t)r->count;
            for(unsigned i=0;i<a.count;i++) {
                const struct ciuki_isa_resource_item *x=&r->item[i];
                if(x->type>UINT8_MAX || x->flags>UINT8_MAX) return -EINVAL;
                a.item[i]=(struct ndis_cm_item){(uint8_t)x->type,(uint8_t)x->flags,0,x->start,x->length};
            }
            if(!ndis_cm_fits(q,&a,&why)) return -EINVAL;
            /* Check the complete tuple, including intra-device aliases.
             * Existing claims of this same identity are ignored, never
             * quarantined claims (which cannot be reclaimed). */
            struct ndis_cm_claims own={ndis_isa_registry_busy,owner};
            struct ndis_cm_assignment checked;uint32_t problem;
            if(!ndis_cm_allocate(q,&a,NULL,&own,&checked,&problem,&why)) { r->problem=problem;return -EBUSY; }
        }
        int e=ndis_isa_settings_save?ndis_isa_settings_save(&d->id,forced?NDIS_CM_RECORD_FORCED:0,&a):-ENOTSUP;
        if(e) return e;
        d->forced=forced;d->saved=a;d->settings_loaded=true;d->restart=true;
        if(ndis_isa_configurable(r->index) && ndis_installed_isa_reconfigure)
            d->restart=ndis_installed_isa_reconfigure(r->index)!=0;
        if(d->problem==NDIS_CM_PROB_NO_VALID_LOG_CONF && d->why && same_id(d->why,"resource-settings-unreadable")) {
            d->problem=0;d->why=NULL;
        }
        if(!forced) a=d->allocated?d->assignment:d->has_boot?d->boot:a;
    } else return -EINVAL;
    /* The containment claim is exclusive, but the editable assignment
     * retains the descriptor's allowed sharing attribute. Otherwise saving
     * an unchanged current tuple would fail ndis_cm_fits. */
    if(a.config<q->configs && a.count==q->config[a.config].count)
        for(unsigned i=0;i<a.count;i++) if(a.item[i].type==NDIS_CM_IRQ)
            a.item[i].flags=q->entry[q->config[a.config].first+i].flags;
    r->configs=q->configs;r->config=a.config;r->count=a.count;r->entries=a.count;
    r->priority=a.config<q->configs?q->config[a.config].priority:NDIS_LCPRI_BOOTCONFIG;
    r->flags=(d->forced?CIUKI_ISA_RES_FORCED:0)|(d->restart?CIUKI_ISA_RES_RESTART:0);
    r->problem=d->problem;
    memset(r->item,0,sizeof(r->item));
    for(unsigned i=0;i<a.count && i<CIUKI_ISA_DEVICE_RESOURCES;i++) {
        const struct ndis_cm_item *x=&a.item[i];
        r->item[i]=(struct ciuki_isa_resource_item){x->type,x->flags,x->start,x->length};
    }
    return 0;
}
