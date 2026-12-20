/* fx-ndis round 33 (agent E, lead decision 6): the Windows 98 Configuration
 * Manager model for non-PCI NDIS devices (isa_cm.h). Freestanding: no
 * kernel service, bounded tables, no allocation.
 * Sources: Windows 98 Resource Kit ch. 24, 28 and appendix C; Microsoft
 * "INF LogConfig directive"; Windows SDK shared/cfg.h (LCPRI_*, CM_PROB_*);
 * ReactOS 0.4.15 drivers/bus/isapnp (pdo.c, isapnp.c), drivers/bus/acpi/
 * buspdo.c, sdk/include/xdk/cmtypes.h (CM_RESOURCE_* flags, INTERFACE_TYPE).
 * SPDX-License-Identifier: GPL-2.0-only */
#include "isa_cm.h"
#if __STDC_HOSTED__ || defined(__CIUKIOS__)
#include <string.h>                     /* the Control Panel's importer (driver_pack.c) checks LogConfig with it */
#else
#include <ciuki/kernel.h>
#endif
#include "../../../sdk/pe/pe.h"
#define CM_PARTIAL 16u
/* CM_PARTIAL_RESOURCE_DESCRIPTOR types and flags (cmtypes.h). */
#define CM_TYPE_PORT 1u
#define CM_TYPE_INTERRUPT 2u
#define CM_TYPE_MEMORY 3u
#define CM_TYPE_DMA 4u
#define SHARE_DEVICE_EXCLUSIVE 1u
#define SHARE_SHARED 3u
#define PORT_IO 0x0001u
#define PORT_10_BIT 0x0004u
#define PORT_12_BIT 0x0008u
#define PORT_16_BIT 0x0010u
#define PORT_POSITIVE 0x0020u
#define INTERRUPT_LATCHED 0x0001u
#define MEMORY_READ_ONLY 0x0001u
#define MEMORY_WRITE_ONLY 0x0002u
#define MEMORY_PREFETCHABLE 0x0004u
#define MEMORY_COMBINEDWRITE 0x0008u
#define MEMORY_24 0x0010u
#define MEMORY_CACHEABLE 0x0020u
#define DMA_16 0x0001u
#define DMA_32 0x0002u
#define DMA_BUS_MASTER 0x0008u

static int upper(int c) { return c>='a' && c<='z'?c-32:c; }
static int same_text(const char *a,const char *b)
{
    while(*a && *b) if(upper((unsigned char)*a++)!=upper((unsigned char)*b++)) return 0;
    return !*a && !*b;
}
/* One token of value [p, end): leading/trailing blanks dropped. */
static void trim(const char **p,const char **end)
{
    while(*p<*end && (**p==' ' || **p=='\t')) (*p)++;
    while(*end>*p && ((*end)[-1]==' ' || (*end)[-1]=='\t')) (*end)--;
}
static int hex_number(const char *p,const char *end,uint32_t *out)
{
    trim(&p,&end);
    if(end-p>2 && p[0]=='0' && (p[1]|32)=='x') p+=2;
    if(p==end) return 0;
    uint64_t v=0;
    for(;p<end;p++) {
        int c=upper((unsigned char)*p),d=c>='0' && c<='9'?c-'0':c>='A' && c<='F'?c-'A'+10:-1;
        if(d<0) return 0;
        v=v*16u+(unsigned)d;if(v>0xffffffffull) return 0;
    }
    *out=(uint32_t)v;return 1;
}
static int decimal_number(const char *p,const char *end,uint32_t *out)
{
    trim(&p,&end);
    if(p==end) return 0;
    uint32_t v=0;
    for(;p<end;p++) { if(*p<'0' || *p>'9') return 0;v=v*10u+(uint32_t)(*p-'0');if(v>1000) return 0; }
    *out=v;return 1;
}
static const char *find(const char *p,const char *end,char c) { while(p<end && *p!=c) p++;return p; }
static uint32_t lowest_bit(uint32_t v) { return v?v&(~v+1u):1u; }

void ndis_cm_requirements_init(struct ndis_cm_requirements *r) { if(r) memset(r,0,sizeof(*r)); }
int ndis_cm_config_begin(struct ndis_cm_requirements *r)
{
    if(!r || r->configs>=NDIS_CM_CONFIGS) return 0;
    r->config[r->configs++]=(struct ndis_cm_config){NDIS_LCPRI_NORMAL,(uint16_t)r->entries,0};
    return 1;
}
int ndis_cm_priority(const char *name,uint16_t *out)
{
    static const struct { const char *name;uint16_t value; } table[]={
        {"DESIRED",NDIS_LCPRI_DESIRED},{"NORMAL",NDIS_LCPRI_NORMAL},{"SUBOPTIMAL",NDIS_LCPRI_SUBOPTIMAL},
        {"RESTART",NDIS_LCPRI_RESTART},{"REBOOT",NDIS_LCPRI_REBOOT},{"POWEROFF",NDIS_LCPRI_POWEROFF},
        {"HARDRECONFIG",NDIS_LCPRI_HARDRECONFIG},{"HARDWIRED",NDIS_LCPRI_HARDWIRED},
        {"IMPOSSIBLE",NDIS_LCPRI_IMPOSSIBLE},{"DISABLED",NDIS_LCPRI_DISABLED}};
    if(!name || !out) return 0;
    for(unsigned i=0;i<sizeof(table)/sizeof(table[0]);i++) if(same_text(name,table[i].name)) { *out=table[i].value;return 1; }
    return 0;
}
static struct ndis_cm_entry *entry_new(struct ndis_cm_requirements *r,unsigned type,unsigned flags)
{
    if(!r || !r->configs || r->entries>=NDIS_CM_ENTRIES) return 0;
    struct ndis_cm_config *c=&r->config[r->configs-1];
    struct ndis_cm_entry *e=&r->entry[r->entries++];
    *e=(struct ndis_cm_entry){(uint8_t)type,(uint8_t)flags,0,(uint16_t)r->ranges,0};
    c->count++;return e;
}
static int range_valid(unsigned type,const struct ndis_cm_range *g)
{
    if(!g->length || g->min>g->max || g->length-1u>g->max-g->min || !g->align || (g->align&(g->align-1u))) return 0;
    if(type==NDIS_CM_IO && !(g->flags&NDIS_CM_IO_MEMORY) && g->max>0xffffu) return 0;
    return 1;
}
int ndis_cm_add_ranges(struct ndis_cm_requirements *r,unsigned type,unsigned flags,const struct ndis_cm_range *g,unsigned count)
{
    if(!r || !g || !count || (type!=NDIS_CM_IO && type!=NDIS_CM_MEM) || count>NDIS_CM_RANGES-r->ranges) return 0;
    for(unsigned i=0;i<count;i++) if(!range_valid(type,&g[i])) return 0;
    struct ndis_cm_entry *e=entry_new(r,type,flags);if(!e) return 0;
    for(unsigned i=0;i<count;i++) r->range[r->ranges++]=g[i];
    e->count=(uint16_t)count;return 1;
}
int ndis_cm_add_mask(struct ndis_cm_requirements *r,unsigned type,unsigned flags,uint16_t mask)
{
    if(!mask || (type!=NDIS_CM_IRQ && type!=NDIS_CM_DMA) || (type==NDIS_CM_DMA && (mask&0xff00u))) return 0;
    struct ndis_cm_entry *e=entry_new(r,type,flags);if(!e) return 0;
    e->mask=mask;return 1;
}
static int no(const char **why,const char *reason) { if(why) *why=reason;return 0; }
/* io-range / mem-range: start-end[(...)] or size@min-max[%align][(...)]. */
static int range_parse(unsigned type,const char *p,const char *end,struct ndis_cm_range *g,const char **why)
{
    trim(&p,&end);
    const char *paren=find(p,end,'(');
    uint32_t flags=0;
    if(paren<end) {
        const char *close=find(paren,end,')');
        if(close+1!=end) return no(why,"logconfig-range-syntax");
        const char *a=paren+1;
        if(type==NDIS_CM_IO) {
            /* [decode-mask][:alias-offset][:attr] */
            const char *colon=find(a,close,':');uint32_t mask=0xffffu;
            if(colon>a && !hex_number(a,colon,&mask)) return no(why,"logconfig-decode-mask");
            if(colon>a) flags|=mask==0x3ffu?NDIS_CM_DECODE_10:mask==0xfffu?NDIS_CM_DECODE_12:mask==0xffffu?NDIS_CM_DECODE_16:
                                 mask==0?NDIS_CM_DECODE_POSITIVE:0xffu;
            if(flags==0xffu) return no(why,"logconfig-decode-mask");
            if(colon<close) {                                  /* alias offset: "Not used" */
                const char *attr=find(colon+1,close,':');
                if(attr<close) {
                    const char *x=attr+1,*y=close;trim(&x,&y);
                    if(y-x==1 && upper((unsigned char)*x)=='M') flags|=NDIS_CM_IO_MEMORY;
                    else if(y!=x) return no(why,"logconfig-io-attribute");
                }
            }
        } else {
            for(const char *x=a;x<close;x++) {
                int c=upper((unsigned char)*x);
                if(c=='R') flags|=NDIS_CM_MEM_READONLY;
                else if(c=='W') flags|=NDIS_CM_MEM_WRITEONLY;
                else if(c=='C') flags|=NDIS_CM_MEM_COMBINED;
                else if(c=='H') flags|=NDIS_CM_MEM_CACHEABLE;
                else if(c=='F') flags|=NDIS_CM_MEM_PREFETCH;
                else if(c=='D') flags|=NDIS_CM_MEM_32BIT;
                else if(c!=' ') return no(why,"logconfig-memory-attribute");
            }
            /* "If both R and W are specified or if neither is specified,
             * read/write is assumed." */
            if((flags&(NDIS_CM_MEM_READONLY|NDIS_CM_MEM_WRITEONLY))==(NDIS_CM_MEM_READONLY|NDIS_CM_MEM_WRITEONLY))
                flags&=~(uint32_t)(NDIS_CM_MEM_READONLY|NDIS_CM_MEM_WRITEONLY);
        }
        end=paren;
    }
    const char *at=find(p,end,'@');
    *g=(struct ndis_cm_range){0,0,0,1,flags};
    if(at<end) {                                               /* Type 2 */
        const char *dash=find(at+1,end,'-'),*percent=find(at+1,end,'%');
        uint32_t size,min,max,mask=type==NDIS_CM_MEM?0xfffff000u:0;   /* memory: 4K by default */
        if(dash>=end || percent<dash || !hex_number(p,at,&size) || !hex_number(at+1,dash,&min) ||
           !hex_number(dash+1,percent,&max) || (percent<end && !hex_number(percent+1,end,&mask)))
            return no(why,"logconfig-range-syntax");
        g->min=min;g->max=max;g->length=size;g->align=mask?lowest_bit(mask):1u;
    } else {                                                   /* Type 1 */
        const char *dash=find(p,end,'-');uint32_t start,last;
        if(dash>=end || !hex_number(p,dash,&start) || !hex_number(dash+1,end,&last) || last<start) return no(why,"logconfig-range-syntax");
        g->min=start;g->max=last;g->length=last-start+1u;
    }
    if(!range_valid(type,g)) return no(why,"logconfig-range-bounds");
    return 1;
}
static int number_list(struct ndis_cm_requirements *r,unsigned type,const char *p,const char *end,const char **why)
{
    trim(&p,&end);
    const char *colon=find(p,end,':');unsigned flags=0;
    if(colon<end) {
        const char *a=p,*b=colon;trim(&a,&b);
        for(;a<b;a++) {
            int c=upper((unsigned char)*a);
            if(type==NDIS_CM_IRQ && c=='L') flags|=NDIS_CM_IRQ_LEVEL;
            else if(type==NDIS_CM_IRQ && c=='S') flags|=NDIS_CM_IRQ_SHARE;
            else if(type==NDIS_CM_DMA && c=='D') flags=(flags&~3u)|NDIS_CM_DMA_32;
            else if(type==NDIS_CM_DMA && c=='W') flags=(flags&~3u)|NDIS_CM_DMA_16;
            else if(type==NDIS_CM_DMA && c=='N') flags=(flags&~3u)|NDIS_CM_DMA_8;
            else if(type==NDIS_CM_DMA && c=='M') flags|=NDIS_CM_DMA_MASTER;
            else if(type==NDIS_CM_DMA && (c=='A' || c=='B' || c=='F')) { }  /* bus-master channel types */
            else return no(why,type==NDIS_CM_IRQ?"logconfig-irq-attribute":"logconfig-dma-attribute");
        }
        p=colon+1;
    }
    uint32_t mask=0;
    while(p<end) {
        const char *comma=find(p,end,',');uint32_t n;
        if(!decimal_number(p,comma,&n)) return no(why,"logconfig-number");
        if(type==NDIS_CM_IRQ) {
            if(n>15) return no(why,"logconfig-irq-range");
            if(n==2) n=9;                                     /* the AT bus's IRQ2 pin is line 9 */
        } else if(n>7 || n==4) return no(why,"logconfig-dma-range");   /* 4 cascades the controllers */
        mask|=1u<<n;p=comma<end?comma+1:end;
    }
    if(!ndis_cm_add_mask(r,type,flags,(uint16_t)mask)) return no(why,"logconfig-capacity");
    return 1;
}
int ndis_cm_config_line(struct ndis_cm_requirements *r,const char *key,const char *value,const char **why)
{
    if(!r || !key || !value || !r->configs) return no(why,"logconfig-no-section");
    const char *end=value+strlen(value);
    if(same_text(key,"ConfigPriority")) {
        const char *comma=find(value,end,','),*a=value,*b=comma;trim(&a,&b);
        char name[16];size_t n=(size_t)(b-a);
        if(!n || n>=sizeof(name)) return no(why,"logconfig-priority");
        memcpy(name,a,n);name[n]=0;
        uint16_t priority;if(!ndis_cm_priority(name,&priority)) return no(why,"logconfig-priority");
        if(comma<end) {
            const char *c=comma+1,*d=end;trim(&c,&d);n=(size_t)(d-c);
            if(!n || n>=sizeof(name)) return no(why,"logconfig-config-type");
            memcpy(name,c,n);name[n]=0;
            if(same_text(name,"FORCECONFIG")) priority=NDIS_LCPRI_FORCECONFIG;
            else if(!same_text(name,"BASICCONFIG") && !same_text(name,"OVERRIDECONFIG")) return no(why,"logconfig-config-type");
        }
        r->config[r->configs-1].priority=priority;return 1;
    }
    if(same_text(key,"OptionDesc")) return 1;                 /* the configuration's description */
    if(same_text(key,"IRQConfig")) return number_list(r,NDIS_CM_IRQ,value,end,why);
    if(same_text(key,"DMAConfig")) return number_list(r,NDIS_CM_DMA,value,end,why);
    unsigned type=same_text(key,"IOConfig") || same_text(key,"I/OConfig")?NDIS_CM_IO:same_text(key,"MemConfig")?NDIS_CM_MEM:0;
    if(!type && (same_text(key,"PcCardConfig") || same_text(key,"MfCardConfig"))) return no(why,"logconfig-pc-card");
    /* Any other entry is not a resource: ignored, as the INF processors
     * ignore entries a section does not define (nettpro.inf has a stray
     * line of asterisks inside [*PNP8132.LogConfig]). */
    if(!type) { if(why) *why="logconfig-key-ignored";return 1; }
    struct ndis_cm_range g[NDIS_CM_RANGES>32?32:NDIS_CM_RANGES];unsigned count=0;
    for(const char *p=value;p<end;) {
        const char *comma=find(p,end,',');
        if(count==sizeof(g)/sizeof(g[0])) return no(why,"logconfig-capacity");
        if(!range_parse(type,p,comma,&g[count++],why)) return 0;
        p=comma<end?comma+1:end;
    }
    if(!count) return no(why,"logconfig-range-syntax");
    if(!ndis_cm_add_ranges(r,type,0,g,count)) return no(why,"logconfig-capacity");
    return 1;
}

/* --- Allocation --- */
struct search {
    const struct ndis_cm_requirements *r;
    const struct ndis_cm_claims *claims;
    struct ndis_cm_assignment *a;
    uint32_t steps;
};
/* The aliases of a range: a 10-bit decoder answers every 0x400 bytes, a
 * 12-bit one every 0x1000, up to 0xFFFF. */
static unsigned alias_step(const struct ndis_cm_item *i)
{
    if(i->type!=NDIS_CM_IO || (i->flags&NDIS_CM_IO_MEMORY)) return 0;
    unsigned d=i->flags&3u;return d==NDIS_CM_DECODE_10?0x400u:d==NDIS_CM_DECODE_12?0x1000u:0u;
}
static unsigned claim_type(const struct ndis_cm_item *i)
{ return i->type==NDIS_CM_IO && (i->flags&NDIS_CM_IO_MEMORY)?NDIS_CM_MEM:i->type; }
static int overlap(uint32_t a,uint32_t an,uint32_t b,uint32_t bn) { return a<b+bn && b<a+an; }
/* Does any alias of [a, a+an) (every step bytes up to 0xFFFF; step 0: the
 * range alone) overlap [b, b+bn)? */
static int alias_hits(uint32_t a,uint32_t an,unsigned step,uint32_t b,uint32_t bn)
{
    for(uint32_t at=a;;at+=step) {
        if(overlap(at,an,b,bn)) return 1;
        if(!step || at+step>0xffffu) return 0;
    }
}
static int items_conflict(const struct ndis_cm_item *x,const struct ndis_cm_item *y)
{
    if(claim_type(x)!=claim_type(y)) return 0;
    if(x->type==NDIS_CM_IRQ) return x->start==y->start && !((x->flags&y->flags)&NDIS_CM_IRQ_SHARE);
    if(x->type==NDIS_CM_DMA) return x->start==y->start;
    unsigned sx=alias_step(x),sy=alias_step(y);
    if(!sx || !sy) return sx?alias_hits(x->start,x->length,sx,y->start,y->length):alias_hits(y->start,y->length,sy,x->start,x->length);
    /* Both decoders alias: the coarser set is periodic in the finer step,
     * so they meet when the ranges meet modulo it. */
    uint32_t s=sx<sy?sx:sy,a=x->start%s,b=y->start%s;
    if(x->length>=s || y->length>=s) return 1;
    return overlap(a,x->length,b,y->length) || overlap(a+s,x->length,b,y->length) || overlap(a,x->length,b+s,y->length);
}
static int claimed(const struct ndis_cm_claims *c,const struct ndis_cm_item *i)
{
    if(!c || !c->busy) return 0;
    bool share=i->type==NDIS_CM_IRQ && (i->flags&NDIS_CM_IRQ_SHARE);
    unsigned step=alias_step(i);
    for(uint32_t at=i->start;;at+=step) {
        if(c->busy(c->context,claim_type(i),at,i->length,share)) return 1;
        if(!step || at+step>0xffffu || at+step+i->length-1u>0xffffu) return 0;
    }
}
/* Candidate k of entry e (0, 1, ...): 1 with the item, 0 past the end. */
static int candidate(const struct ndis_cm_requirements *r,const struct ndis_cm_entry *e,uint32_t k,struct ndis_cm_item *out)
{
    if(e->type==NDIS_CM_IRQ || e->type==NDIS_CM_DMA) {
        for(unsigned n=0;n<16;n++) if(e->mask&(1u<<n)) {
            unsigned flags=e->flags;
            if(e->type==NDIS_CM_DMA && (flags&NDIS_CM_DMA_CHANNEL_WIDTH))
                flags=(flags&~(NDIS_CM_DMA_CHANNEL_WIDTH|3u))|(n>=5?NDIS_CM_DMA_16:NDIS_CM_DMA_8);
            if(!k--) { *out=(struct ndis_cm_item){e->type,(uint8_t)flags,0,n,1};return 1; }
        }
        return 0;
    }
    for(unsigned i=0;i<e->count;i++) {
        const struct ndis_cm_range *g=&r->range[e->first+i];
        uint64_t base=((uint64_t)g->min+g->align-1u)&~(uint64_t)(g->align-1u);
        if(base+g->length-1u>g->max) continue;
        uint64_t n=((uint64_t)g->max-(g->length-1u)-base)/g->align+1u;
        if(k<n) { *out=(struct ndis_cm_item){e->type,(uint8_t)g->flags,0,(uint32_t)(base+(uint64_t)k*g->align),g->length};return 1; }
        k-=(uint32_t)n;
    }
    return 0;
}
static int place(struct search *s,const struct ndis_cm_config *c,unsigned e)
{
    if(e==c->count) return 1;
    const struct ndis_cm_entry *entry=&s->r->entry[c->first+e];
    struct ndis_cm_item item;
    for(uint32_t k=0;candidate(s->r,entry,k,&item);k++) {
        if(++s->steps>NDIS_CM_STEPS) return 0;
        bool ok=!claimed(s->claims,&item);
        for(unsigned j=0;ok && j<e;j++) if(items_conflict(&s->a->item[j],&item)) ok=false;
        if(!ok) continue;
        s->a->item[e]=item;
        if(place(s,c,e+1)) return 1;
        if(s->steps>NDIS_CM_STEPS) return 0;
    }
    return 0;
}
static int assignment_free(const struct ndis_cm_assignment *a,const struct ndis_cm_claims *claims)
{
    for(unsigned i=0;i<a->count;i++) {
        if(claimed(claims,&a->item[i])) return 0;
        for(unsigned j=0;j<i;j++) if(items_conflict(&a->item[j],&a->item[i])) return 0;
    }
    return 1;
}
static int item_fits(const struct ndis_cm_requirements *r,const struct ndis_cm_entry *e,const struct ndis_cm_item *i)
{
    if(i->type!=e->type) return 0;
    if(e->type==NDIS_CM_IRQ || e->type==NDIS_CM_DMA) {
        unsigned flags=e->flags;
        if(e->type==NDIS_CM_DMA && (flags&NDIS_CM_DMA_CHANNEL_WIDTH))
            flags=(flags&~(NDIS_CM_DMA_CHANNEL_WIDTH|3u))|(i->start>=5?NDIS_CM_DMA_16:NDIS_CM_DMA_8);
        return i->start<16 && (e->mask&(1u<<i->start)) && i->length==1 && i->flags==flags;
    }
    for(unsigned k=0;k<e->count;k++) {
        const struct ndis_cm_range *g=&r->range[e->first+k];
        if(i->length==g->length && i->flags==g->flags && i->start>=g->min && !(i->start&(g->align-1u)) &&
           (uint64_t)i->start+i->length-1u<=g->max) return 1;
    }
    return 0;
}
int ndis_cm_fits(const struct ndis_cm_requirements *r,const struct ndis_cm_assignment *a,const char **why)
{
    if(!r || !a || a->config>=r->configs) return no(why,"cm-no-configuration");
    const struct ndis_cm_config *c=&r->config[a->config];
    if(a->count!=c->count || a->count>NDIS_CM_ASSIGNED) return no(why,"cm-entry-count");
    for(unsigned i=0;i<a->count;i++) if(!item_fits(r,&r->entry[c->first+i],&a->item[i])) return no(why,"cm-value-outside-configuration");
    return 1;
}
int ndis_cm_allocate(const struct ndis_cm_requirements *r,const struct ndis_cm_assignment *forced,
                     const struct ndis_cm_assignment *boot,const struct ndis_cm_claims *claims,
                     struct ndis_cm_assignment *out,uint32_t *problem,const char **why)
{
    if(!r || !out || !problem) return 0;
    *problem=0;if(why) *why=0;
    memset(out,0,sizeof(*out));
    if(forced) {
        /* The user's choice is kept as set: it must still describe one of
         * the device's configurations and be free. */
        if(!ndis_cm_fits(r,forced,why)) { *problem=NDIS_CM_PROB_NORMAL_CONFLICT;return 0; }
        if(!assignment_free(forced,claims)) { *problem=NDIS_CM_PROB_NORMAL_CONFLICT;return no(why,"cm-forced-configuration-conflict"); }
        *out=*forced;return 1;
    }
    if(boot && boot->count<=NDIS_CM_ASSIGNED) {
        if(assignment_free(boot,claims)) {
            *out=*boot;out->config=NDIS_CM_NO_CONFIG;
            for(unsigned c=0;c<r->configs && out->config==NDIS_CM_NO_CONFIG;c++) {
                struct ndis_cm_assignment t=*boot;t.config=(uint16_t)c;
                if(ndis_cm_fits(r,&t,0)) out->config=(uint16_t)c;
            }
            return 1;
        }
        if(!r->configs) { *problem=NDIS_CM_PROB_BOOT_CONFIG_CONFLICT;return no(why,"cm-boot-configuration-conflict"); }
    }
    if(!r->configs) return 1;                                 /* no resources required */
    /* Priority order, ties in INF order (a stable selection). */
    bool used[NDIS_CM_CONFIGS]={0};
    struct search s={r,claims,out,0};
    for(unsigned pass=0;pass<r->configs;pass++) {
        int best=-1;
        for(unsigned c=0;c<r->configs;c++) if(!used[c] && (best<0 || r->config[c].priority<r->config[best].priority)) best=(int)c;
        used[best]=true;
        const struct ndis_cm_config *c=&r->config[best];
        if(c->priority>=NDIS_LCPRI_IMPOSSIBLE || c->count>NDIS_CM_ASSIGNED) continue;
        out->config=(uint16_t)best;out->count=c->count;
        if(place(&s,c,0)) return 1;
        if(s.steps>NDIS_CM_STEPS) break;
    }
    memset(out,0,sizeof(*out));
    *problem=NDIS_CM_PROB_NORMAL_CONFLICT;
    return no(why,s.steps>NDIS_CM_STEPS?"cm-search-bound":"cm-no-free-configuration");
}
int ndis_cm_choice(const struct ndis_cm_requirements *r,unsigned c,unsigned e,uint32_t cursor,struct ndis_cm_item *out)
{
    return r && out && c<r->configs && e<r->config[c].count && candidate(r,&r->entry[r->config[c].first+e],cursor,out);
}
int ndis_cm_value(const struct ndis_cm_requirements *r,unsigned c,unsigned e,const struct ndis_cm_claims *claims,
                  uint32_t *at,uint32_t *start,uint32_t *length,int *conflict)
{
    if(!r || !at || !start || !length || !conflict || c>=r->configs || e>=r->config[c].count) return 0;
    struct ndis_cm_item item;
    if(!candidate(r,&r->entry[r->config[c].first+e],*at,&item)) return 0;
    (*at)++;*start=item.start;*length=item.length;*conflict=claimed(claims,&item);
    return 1;
}
int ndis_cm_resc_value(const struct ndis_cm_assignment *a,unsigned type,unsigned index,uint32_t *value)
{
    if(!a || !value) return 0;
    for(unsigned i=0;i<a->count && i<NDIS_CM_ASSIGNED;i++) {
        const struct ndis_cm_item *x=&a->item[i];
        if(claim_type(x)!=type || index--) continue;
        *value=x->start;return 1;
    }
    return 0;
}

/* --- Resource lists --- */
int ndis_cm_partial_list(const struct ndis_cm_assignment *a,uint8_t *out,uint32_t capacity,uint32_t *bytes)
{
    if(!a || !out || !bytes || a->count>NDIS_CM_ASSIGNED || capacity<8u+a->count*CM_PARTIAL) return 0;
    memset(out,0,8u+a->count*CM_PARTIAL);
    pe_put16(out,1);pe_put16(out+2,1);pe_put32(out+4,a->count);
    for(unsigned i=0;i<a->count;i++) {
        const struct ndis_cm_item *x=&a->item[i];uint8_t *d=out+8u+i*CM_PARTIAL;
        d[1]=SHARE_DEVICE_EXCLUSIVE;
        if(x->type==NDIS_CM_IO) {
            unsigned decode=x->flags&3u;
            uint16_t f=(uint16_t)((x->flags&NDIS_CM_IO_MEMORY)?0u:PORT_IO);
            f|=(uint16_t)(decode==NDIS_CM_DECODE_10?PORT_10_BIT:decode==NDIS_CM_DECODE_12?PORT_12_BIT:
                          decode==NDIS_CM_DECODE_POSITIVE?PORT_POSITIVE:PORT_16_BIT);
            d[0]=CM_TYPE_PORT;pe_put16(d+2,f);pe_put32(d+4,x->start);pe_put32(d+12,x->length);
        } else if(x->type==NDIS_CM_MEM) {
            uint16_t f=(uint16_t)((x->flags&NDIS_CM_MEM_32BIT)?0u:MEMORY_24);
            if(x->flags&NDIS_CM_MEM_READONLY) f|=MEMORY_READ_ONLY;
            if(x->flags&NDIS_CM_MEM_WRITEONLY) f|=MEMORY_WRITE_ONLY;
            if(x->flags&NDIS_CM_MEM_PREFETCH) f|=MEMORY_PREFETCHABLE;
            if(x->flags&NDIS_CM_MEM_COMBINED) f|=MEMORY_COMBINEDWRITE;
            if(x->flags&NDIS_CM_MEM_CACHEABLE) f|=MEMORY_CACHEABLE;
            d[0]=CM_TYPE_MEMORY;pe_put16(d+2,f);pe_put32(d+4,x->start);pe_put32(d+12,x->length);
        } else if(x->type==NDIS_CM_IRQ) {
            bool level=x->flags&NDIS_CM_IRQ_LEVEL;
            d[0]=CM_TYPE_INTERRUPT;d[1]=(uint8_t)((x->flags&NDIS_CM_IRQ_SHARE)?SHARE_SHARED:SHARE_DEVICE_EXCLUSIVE);
            pe_put16(d+2,(uint16_t)(level?0u:INTERRUPT_LATCHED));
            pe_put32(d+4,x->start);pe_put32(d+8,x->start);pe_put32(d+12,0xffffffffu);
        } else if(x->type==NDIS_CM_DMA) {
            unsigned w=x->flags&3u;
            uint16_t f=(uint16_t)(w==NDIS_CM_DMA_16?DMA_16:w==NDIS_CM_DMA_32?DMA_32:0u);
            if(x->flags&NDIS_CM_DMA_MASTER) f|=DMA_BUS_MASTER;
            d[0]=CM_TYPE_DMA;pe_put16(d+2,f);pe_put32(d+4,x->start);
        } else return 0;
    }
    *bytes=8u+a->count*CM_PARTIAL;return 1;
}
int ndis_cm_resource_list(const struct ndis_cm_assignment *a,uint8_t *out,uint32_t capacity,uint32_t *bytes)
{
    uint32_t n=0;
    if(!out || !bytes || capacity<12u || !ndis_cm_partial_list(a,out+12,capacity-12u,&n)) return 0;
    pe_put32(out,1);pe_put32(out+4,NDIS_CM_INTERFACE_ISA);pe_put32(out+8,0);
    *bytes=12u+n;return 1;
}

/* --- Persistent record --- */
static uint32_t fnv(const uint8_t *p,uint32_t n)
{
    uint32_t h=2166136261u;
    for(uint32_t i=0;i<n;i++) { h^=p[i];h*=16777619u; }
    return h;
}
static int id_text(const char *id,size_t cap)
{
    size_t n=0;
    if(!id) return 0;
    for(;id[n];n++) { unsigned char c=(unsigned char)id[n];if(n+1>=cap || c<0x20 || c>0x7e) return 0; }
    return n>0;
}
int ndis_cm_record_write(const char *device_id,uint32_t flags,const struct ndis_cm_assignment *a,uint8_t out[NDIS_CM_RECORD_BYTES])
{
    if(!out || !a || a->count>NDIS_CM_ASSIGNED || !id_text(device_id,64) || (flags&~NDIS_CM_RECORD_FORCED)) return 0;
    memset(out,0,NDIS_CM_RECORD_BYTES);
    memcpy(out,"CKCM",4);pe_put32(out+4,1);pe_put32(out+8,flags);pe_put16(out+12,a->config);pe_put16(out+14,a->count);
    memcpy(out+24,device_id,strlen(device_id));
    for(unsigned i=0;i<a->count;i++) {
        uint8_t *p=out+88u+i*12u;const struct ndis_cm_item *x=&a->item[i];
        if(x->type<NDIS_CM_MEM || x->type>NDIS_CM_IRQ || !x->length) return 0;
        p[0]=x->type;p[1]=x->flags;pe_put32(p+4,x->start);pe_put32(p+8,x->length);
    }
    pe_put32(out+16,fnv(out,NDIS_CM_RECORD_BYTES));          /* over the record, this field zero */
    return 1;
}
int ndis_cm_record_read(const uint8_t *in,uint32_t bytes,char device_id[64],uint32_t *flags,struct ndis_cm_assignment *a)
{
    if(!in || bytes!=NDIS_CM_RECORD_BYTES || !device_id || !flags || !a || memcmp(in,"CKCM",4) || pe_u32(in+4)!=1 ||
       (pe_u32(in+8)&~NDIS_CM_RECORD_FORCED) || pe_u16(in+14)>NDIS_CM_ASSIGNED || pe_u32(in+20)) return 0;
    uint8_t copy[NDIS_CM_RECORD_BYTES];memcpy(copy,in,sizeof(copy));pe_put32(copy+16,0);
    if(pe_u32(in+16)!=fnv(copy,sizeof(copy))) return 0;
    char id[64];memcpy(id,in+24,64);
    if(id[63] || !id_text(id,64)) return 0;
    for(size_t n=strlen(id);n<64;n++) if(id[n]) return 0;
    struct ndis_cm_assignment t;memset(&t,0,sizeof(t));
    t.config=pe_u16(in+12);t.count=pe_u16(in+14);
    for(unsigned i=0;i<NDIS_CM_ASSIGNED;i++) {
        const uint8_t *p=in+88u+i*12u;
        if(i>=t.count) { for(unsigned k=0;k<12;k++) if(p[k]) return 0;continue; }
        if(p[0]<NDIS_CM_MEM || p[0]>NDIS_CM_IRQ || p[2] || p[3] || !pe_u32(p+8)) return 0;
        t.item[i]=(struct ndis_cm_item){p[0],p[1],0,pe_u32(p+4),pe_u32(p+8)};
        if((t.item[i].type==NDIS_CM_IRQ || t.item[i].type==NDIS_CM_DMA) && (t.item[i].start>15 || t.item[i].length!=1)) return 0;
    }
    memcpy(device_id,id,64);*flags=pe_u32(in+8);*a=t;return 1;
}

/* --- Device identity --- */
int ndis_isa_eisa_valid(const char *id)
{
    if(!id) return 0;
    for(unsigned i=0;i<7;i++) {
        int c=upper((unsigned char)id[i]);
        if(i<3?!(c>='A' && c<='Z'):!((c>='0' && c<='9') || (c>='A' && c<='F'))) return 0;
    }
    return !id[7];
}
int ndis_isa_eisa_text(const uint8_t c[4],char out[8])
{
    static const char hex[]="0123456789ABCDEF";
    if(!c || !out || (c[0]&0x80)) return 0;
    unsigned v=(unsigned)c[0]<<8|c[1],l[3]={(v>>10)&31u,(v>>5)&31u,v&31u};
    for(unsigned i=0;i<3;i++) { if(!l[i] || l[i]>26) return 0;out[i]=(char)('A'+l[i]-1); }
    out[3]=hex[c[2]>>4];out[4]=hex[c[2]&15];out[5]=hex[c[3]>>4];out[6]=hex[c[3]&15];out[7]=0;
    return 1;
}
/* Append text to a multi-string of cap bytes (each ID NUL-terminated, a
 * final empty string). */
static int multi_add(char *m,unsigned cap,const char *a,const char *b)
{
    unsigned at=0;
    while(at<cap && m[at]) { while(at<cap && m[at]) at++;at++; }
    size_t na=strlen(a),nb=b?strlen(b):0;
    if(at+na+nb+2>cap) return 0;
    memcpy(m+at,a,na);if(nb) memcpy(m+at+na,b,nb);
    m[at+na+nb]=0;m[at+na+nb+1]=0;return 1;
}
static void upper_copy(char *out,const char *in,unsigned cap)
{
    unsigned i=0;
    for(;in[i] && i+1<cap;i++) out[i]=(char)upper((unsigned char)in[i]);
    out[i]=0;
}
static void hex4(char *out,unsigned v)
{ static const char hex[]="0123456789ABCDEF";for(unsigned i=0;i<4;i++) out[i]=hex[(v>>(12-4*i))&15];out[4]=0; }
int ndis_isa_pnp_identity(struct ndis_isa_identity *d,const char card[8],unsigned ldn,bool multiple,uint32_t serial,
                          const char logical[8],const char compatible[][8],unsigned compatible_count)
{
    if(!d || !ndis_isa_eisa_valid(card) || !ndis_isa_eisa_valid(logical) || ldn>0xffff || (compatible_count && !compatible)) return 0;
    memset(d,0,sizeof(*d));d->origin=NDIS_ISA_PNP;
    char c[8],l[8],dev[12]="";upper_copy(c,card,8);upper_copy(l,logical,8);
    if(multiple) { memcpy(dev,"_DEV",4);hex4(dev+4,ldn); }
    memcpy(d->device_id,"ISAPNP\\",7);memcpy(d->device_id+7,c,7);memcpy(d->device_id+14,dev,strlen(dev)+1);
    static const char hex[]="0123456789ABCDEF";
    for(unsigned i=0;i<8;i++) d->instance[i]=hex[(serial>>(28-4*i))&15];
    if(!multi_add(d->hardware_ids,sizeof(d->hardware_ids),d->device_id,0) ||
       !multi_add(d->hardware_ids,sizeof(d->hardware_ids),"*",l)) return 0;
    for(unsigned i=0;i<compatible_count;i++) {
        char x[8];if(!ndis_isa_eisa_valid(compatible[i])) return 0;
        upper_copy(x,compatible[i],8);
        if(!multi_add(d->compatible_ids,sizeof(d->compatible_ids),"*",x)) return 0;
    }
    return 1;
}
static int firmware_id(const char *id)
{
    size_t n=id?strlen(id):0;
    if(!n || n>=24) return 0;
    for(size_t i=0;i<n;i++) { unsigned char c=(unsigned char)id[i];if(c<=0x20 || c>0x7e || c=='\\' || c==',' || c=='*') return 0; }
    return 1;
}
int ndis_isa_firmware_identity(struct ndis_isa_identity *d,bool acpi,const char *hid,const char cid[][32],unsigned cid_count,unsigned node)
{
    if(!d || !firmware_id(hid) || (cid_count && !cid) || node>9999) return 0;
    memset(d,0,sizeof(*d));d->origin=(uint8_t)(acpi?NDIS_ISA_ACPI:NDIS_ISA_BIOS);
    char h[24];upper_copy(h,hid,sizeof(h));
    if(acpi) { memcpy(d->device_id,"ACPI\\",5);memcpy(d->device_id+5,h,strlen(h)+1); }
    else { memcpy(d->device_id,"BIOS\\*",6);memcpy(d->device_id+6,h,strlen(h)+1); }
    unsigned v=node;for(int i=3;i>=0;i--) { d->instance[i]=(char)('0'+v%10u);v/=10u; }
    if(acpi && !multi_add(d->hardware_ids,sizeof(d->hardware_ids),"ACPI\\",h)) return 0;
    if(!multi_add(d->hardware_ids,sizeof(d->hardware_ids),"*",h)) return 0;
    for(unsigned i=0;i<cid_count;i++) {
        char x[24];if(!firmware_id(cid[i])) return 0;
        upper_copy(x,cid[i],sizeof(x));
        if((acpi && !multi_add(d->compatible_ids,sizeof(d->compatible_ids),"ACPI\\",x)) ||
           !multi_add(d->compatible_ids,sizeof(d->compatible_ids),"*",x)) return 0;
    }
    return 1;
}
int ndis_isa_root_identity(struct ndis_isa_identity *d,const char *inf_id,unsigned instance)
{
    size_t n=inf_id?strlen(inf_id):0;
    if(!d || !n || n>=64 || instance>9999) return 0;
    for(size_t i=0;i<n;i++) { unsigned char c=(unsigned char)inf_id[i];if(c<=0x20 || c>0x7e || c==',') return 0; }
    memset(d,0,sizeof(*d));d->origin=NDIS_ISA_ROOT;
    memcpy(d->device_id,"ROOT\\NET\\",9);
    unsigned v=instance;for(int i=3;i>=0;i--) { d->device_id[9+i]=(char)('0'+v%10u);v/=10u; }
    memcpy(d->instance,d->device_id+9,5);
    char h[64];upper_copy(h,inf_id,sizeof(h));
    return multi_add(d->hardware_ids,sizeof(d->hardware_ids),h,0);
}
unsigned ndis_isa_id_rank(const struct ndis_isa_identity *d,const char *id)
{
    if(!d || !id || !id[0]) return 0;
    const char *lists[2]={d->hardware_ids,d->compatible_ids};
    for(unsigned l=0;l<2;l++) {
        unsigned at=0,index=0;
        while(at<NDIS_ISA_ID_BYTES && lists[l][at]) {
            if(same_text(lists[l]+at,id)) return (l?15u:31u)-(index<15?index:14u);
            while(at<NDIS_ISA_ID_BYTES && lists[l][at]) at++;
            at++;index++;
        }
    }
    return 0;
}
/* "TCM5090" (three letters, four hex digits) to its compressed form. */
static int eisa_compress(const char *id,uint32_t *vendor,uint32_t *product)
{
    if(!ndis_isa_eisa_valid(id)) return 0;
    unsigned v=0;
    for(unsigned i=0;i<3;i++) v=v<<5|(unsigned)(upper((unsigned char)id[i])-'A'+1);
    uint32_t p=0;
    for(unsigned i=3;i<7;i++) { int c=upper((unsigned char)id[i]);p=p<<4|(uint32_t)(c<='9'?c-'0':c-'A'+10); }
    *vendor=v;*product=p;return 1;
}
static int digits(const char *p,unsigned n,unsigned base,uint32_t *out)
{
    uint32_t v=0;
    for(unsigned i=0;i<n;i++) {
        int c=upper((unsigned char)p[i]),d=c>='0' && c<='9'?c-'0':base==16 && c>='A' && c<='F'?c-'A'+10:-1;
        if(d<0) return 0;
        v=v*base+(uint32_t)d;
    }
    *out=v;return 1;
}
static size_t bounded_length(const char *s,size_t limit) { size_t n=0;while(n<limit && s[n]) n++;return n; }
int ndis_isa_device_key(const struct ndis_isa_identity *d,uint32_t out[8])
{
    if(!d || !out) return 0;
    memset(out,0,8*sizeof(uint32_t));
    out[0]=NDIS_ISA_DEVICE_BUS;out[1]=d->origin;
    if(d->origin==NDIS_ISA_PNP) {
        char card[8];uint32_t serial,ldn=0;
        if(strncmp(d->device_id,"ISAPNP\\",7) || strlen(d->instance)!=8 || !digits(d->instance,8,16,&serial)) return 0;
        memcpy(card,d->device_id+7,7);card[7]=0;
        const char *rest=d->device_id+14;
        if(*rest && (strncmp(rest,"_DEV",4) || strlen(rest)!=8 || !digits(rest+4,4,16,&ldn))) return 0;
        if(!eisa_compress(card,&out[3],&out[4])) return 0;
        out[2]=ldn;out[5]=serial>>16;out[6]=serial&0xffffu;return 1;
    }
    if(d->origin==NDIS_ISA_PCCARD) {
        /* ndis_pccard_identity: the first ID is the Windows device ID,
         * <prefix>-CRC; a second <prefix>-mmmm-cccc gives the manufacturer
         * and card codes (FFFF without one). The hash names the first. */
        uint32_t node,hash=2166136261u,crc,vendor=0xffffu,product=0xffffu,v,p;
        if(strncmp(d->device_id,"PCMCIA\\",7) || strlen(d->instance)!=4 || !digits(d->instance,4,16,&node)) return 0;
        const char *id=d->hardware_ids;size_t len=bounded_length(id,NDIS_ISA_ID_BYTES);
        if(len>=NDIS_ISA_ID_BYTES-1 || len<12 || strncmp(id,"PCMCIA\\",7) || id[len-5]!='-' || !digits(id+len-4,4,16,&crc)) return 0;
        for(const unsigned char *c=(const unsigned char *)id;*c;c++) hash=(hash^(uint32_t)upper(*c))*16777619u;
        const char *second=id+len+1;
        if(len+1+len+5<NDIS_ISA_ID_BYTES && bounded_length(second,len+6)==len+5 && !strncmp(second,id,len-5) &&
           second[len-5]=='-' && second[len]=='-' && digits(second+len-4,4,16,&v) && digits(second+len+1,4,16,&p)) { vendor=v;product=p; }
        out[2]=node;out[3]=vendor;out[4]=product;out[5]=hash>>16;out[6]=hash&65535u;return 1;
    }
    uint32_t node;
    if(strlen(d->instance)!=4 || !digits(d->instance,4,10,&node)) return 0;
    out[2]=node;
    const char *first=d->hardware_ids;
    const char *eisa=d->origin==NDIS_ISA_ACPI?d->device_id+5:first[0]=='*'?first+1:0;
    if(d->origin==NDIS_ISA_ACPI && strncmp(d->device_id,"ACPI\\",5)) return 0;
    if(d->origin==NDIS_ISA_BIOS && strncmp(d->device_id,"BIOS\\*",6)) return 0;
    if(d->origin!=NDIS_ISA_ACPI && d->origin!=NDIS_ISA_BIOS && d->origin!=NDIS_ISA_ROOT) return 0;
    if(!eisa || !eisa_compress(eisa,&out[3],&out[4])) { out[3]=0xffffu;out[4]=0xffffu; }
    return 1;
}
int ndis_isa_attempt_id(const struct ndis_isa_identity *d,char out[16],uint16_t *vendor,uint16_t *product)
{
    static const char hex[]="0123456789abcdef";
    uint32_t k[8];
    if(!out || !vendor || !product || !ndis_isa_device_key(d,k) || k[2]>(d->origin==NDIS_ISA_PNP?0xffu:0xffffu)) return 0;
    memset(out,0,16);memcpy(out,"ndis",4);
    unsigned at=5;
    if(d->origin==NDIS_ISA_PNP) {
        uint32_t serial=k[5]<<16|k[6];out[4]='p';
        out[at++]=hex[(k[2]>>4)&15];out[at++]=hex[k[2]&15];
        for(int i=7;i>=0;i--) out[at++]=hex[(serial>>(i*4))&15];
    } else {
        out[4]=d->origin==NDIS_ISA_PCCARD?'c':d->origin==NDIS_ISA_ACPI?'a':d->origin==NDIS_ISA_BIOS?'b':'r';
        for(int i=3;i>=0;i--) out[at++]=d->origin==NDIS_ISA_ROOT?(char)('0'+(k[2]/(i==3?1000u:i==2?100u:i==1?10u:1u))%10u):hex[(k[2]>>(i*4))&15];
    }
    *vendor=(uint16_t)k[3];*product=(uint16_t)k[4];
    return 1;
}
