/* ACPI _PRS/_CRS/_SRS and PnP BIOS use the same tagged resource format.
 * ACPI 6.5 6.2.16 requires _SRS to retain _CRS descriptor shapes, even
 * IRQ versus IRQNoFlags. No ACPICA internal resource layout is exposed.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "firmware_resources.h"
#if __STDC_HOSTED__
#include <string.h>
#else
#include <ciuki/kernel.h>
#endif
#include "../../../sdk/pe/pe.h"

struct tag { const uint8_t *p;uint32_t offset,size;unsigned id,header; };
static int next(const uint8_t *p,uint32_t bytes,uint32_t *at,struct tag *t)
{
    if(*at>=bytes) return 0;
    uint32_t i=*at;unsigned h=(p[i]&0x80)?3:1;
    if(bytes-i<h) return 0;
    uint32_t n=h==3?pe_u16(p+i+1):p[i]&7u;
    if(n>bytes-i-h) return 0;
    *t=(struct tag){p+i+h,i,n,h==3?p[i]:p[i]>>3,h};*at=i+h+n;return 1;
}
static int stream(const uint8_t *p,uint32_t bytes,uint32_t *end)
{
    if(!p) return 0;
    struct tag t;uint32_t at=0;
    while(next(p,bytes,&at,&t)) if(t.id==15 && t.header==1) {
        if(t.size!=1) return 0;
        uint8_t sum=0;for(uint32_t i=0;i<at;i++) sum+=p[i];
        if(t.p[0] && sum) return 0;
        *end=at;return 1;
    }
    return 0;
}
/* Unknown standard resources cannot silently disappear from the CM list.
 * Vendor descriptors are opaque and retained verbatim on reconfiguration. */
static int describe(const struct tag *t,unsigned *type,unsigned *flags,uint16_t *mask,struct ndis_cm_range *g)
{
    const uint8_t *p=t->p;*type=*flags=*mask=0;memset(g,0,sizeof(*g));
    switch(t->id) {
    case 4: /* IRQ */
        if(t->size!=2 && t->size!=3) return 0;
        *type=NDIS_CM_IRQ;*mask=pe_u16(p);
        if(*mask&4u) { *mask&=(uint16_t)~4u;*mask|=1u<<9; }
        /* Small IRQ flags in ACPI: bit 0 edge, bit 3 low, bit 4 shared. */
        *flags=(t->size==3 && !(p[2]&1u)?NDIS_CM_IRQ_LEVEL:0)|
               (t->size==3 && (p[2]&16u)?NDIS_CM_IRQ_SHARE:0);return 1;
    case 5: /* DMA */
        if(t->size!=2 || (p[1]&3u)==3) return 0;
        *type=NDIS_CM_DMA;*mask=p[0]&0xefu;
        *flags=(p[1]&4u)?NDIS_CM_DMA_MASTER:0;
        if((p[1]&3u)==0) *mask&=15;
        else if((p[1]&3u)==2) { *mask&=0xe0;*flags|=NDIS_CM_DMA_16; }
        else *flags|=NDIS_CM_DMA_CHANNEL_WIDTH;
        return 1;
    case 8: /* I/O */
        if(t->size!=7) return 0;
        *type=NDIS_CM_IO;g->min=pe_u16(p+1);g->max=pe_u16(p+3);g->align=p[5];g->length=p[6];
        g->flags=(p[0]&1u)?NDIS_CM_DECODE_16:NDIS_CM_DECODE_10;break;
    case 9: /* Fixed I/O (ten-bit decode per PnP BIOS 1.0A 6.2.7). */
        if(t->size!=3) return 0;
        *type=NDIS_CM_IO;g->min=g->max=pe_u16(p);g->length=p[2];g->align=1;g->flags=NDIS_CM_DECODE_10;break;
    case 0x81: /* Bases/length use 256 bytes; alignment is bytes, 0 = 64 KiB. */
        if(t->size!=9) return 0;
        *type=NDIS_CM_MEM;g->min=(uint32_t)pe_u16(p+1)<<8;g->max=(uint32_t)pe_u16(p+3)<<8;
        g->align=pe_u16(p+5);if(!g->align) g->align=65536;
        g->length=(uint32_t)pe_u16(p+7)<<8;
        g->flags=(p[0]&1u)?0:NDIS_CM_MEM_READONLY;break;
    case 0x85:
        if(t->size!=17) return 0;
        *type=NDIS_CM_MEM;g->min=pe_u32(p+1);g->max=pe_u32(p+5);g->align=pe_u32(p+9);g->length=pe_u32(p+13);
        g->flags=NDIS_CM_MEM_32BIT|((p[0]&1u)?0:NDIS_CM_MEM_READONLY);break;
    case 0x86:
        if(t->size!=9) return 0;
        *type=NDIS_CM_MEM;g->min=g->max=pe_u32(p+1);g->length=pe_u32(p+5);g->align=1;
        g->flags=NDIS_CM_MEM_32BIT|((p[0]&1u)?0:NDIS_CM_MEM_READONLY);break;
    case 14: case 0x84: return 1; /* vendor */
    default: return 0;
    }
    if(!g->length) return 1; /* disabled _CRS: retain the descriptor for _SRS */
    if(g->max<g->min || g->max>UINT32_MAX-(g->length-1u)) return 0;
    g->max+=g->length-1u;if(!g->align) g->align=1;
    if(t->id==0x81 && g->max>0xffffffu) return 0;
    /* CM's alignment representation is a power-of-two mask. */
    return !(g->align&(g->align-1u));
}
int ndis_fw_requirements(const uint8_t *p,uint32_t bytes,struct ndis_cm_requirements *q,uint32_t *consumed)
{
    uint32_t end;if(!q || !stream(p,bytes,&end)) return 0;
    unsigned alternatives[NDIS_CM_CONFIGS]={0},groups=0,active=0;
    struct tag t;uint32_t at=0;
    while(next(p,end,&at,&t)) {
        if(t.id==6) {
            if(t.size>1 || (t.size && ((t.p[0]&3u)==3 || ((t.p[0]>>2)&3u)==3))) return 0;
            if(!active) { if(groups==NDIS_CM_CONFIGS) return 0;groups++;active=1; }
            alternatives[groups-1]++;
        } else if(t.id==7) { if(t.size || !active) return 0;active=0; }
    }
    if(active) return 0;
    unsigned variants=1;
    for(unsigned i=0;i<groups;i++) {
        if(alternatives[i]>NDIS_CM_CONFIGS/variants) return 0;
        variants*=alternatives[i];
    }
    ndis_cm_requirements_init(q);
    for(unsigned variant=0;variant<variants;variant++) {
        if(!ndis_cm_config_begin(q)) return 0;
        if(groups) q->config[q->configs-1].priority=NDIS_LCPRI_DESIRED;
        at=0;unsigned group=0,alternative=0,divisor=1;bool use=true,in=false;
        while(next(p,end,&at,&t)) {
            if(t.id==15) break;
            if(t.id==6) {
                if(in) alternative++;else { alternative=0;in=true; }
                use=alternative==(variant/divisor)%alternatives[group];
                if(use && t.size) {
                    static const uint16_t pri[]={NDIS_LCPRI_DESIRED,NDIS_LCPRI_NORMAL,NDIS_LCPRI_SUBOPTIMAL};
                    uint16_t v=(uint16_t)(pri[t.p[0]&3u]+((t.p[0]>>2)&3u)*0x100u);
                    if(v>q->config[q->configs-1].priority) q->config[q->configs-1].priority=v;
                }
                continue;
            }
            if(t.id==7) { divisor*=alternatives[group++];use=true;in=false;continue; }
            if(!use) continue;
            unsigned type,flags;uint16_t mask;struct ndis_cm_range g;
            if(!describe(&t,&type,&flags,&mask,&g)) return 0;
            if(type && !((type==NDIS_CM_IRQ || type==NDIS_CM_DMA)?ndis_cm_add_mask(q,type,flags,mask):ndis_cm_add_ranges(q,type,flags,&g,1))) return 0;
        }
    }
    if(consumed) *consumed=end;return 1;
}
int ndis_fw_current(const uint8_t *p,uint32_t bytes,struct ndis_cm_assignment *a,uint32_t *consumed)
{
    uint32_t end;if(!a || !stream(p,bytes,&end)) return 0;
    *a=(struct ndis_cm_assignment){.config=NDIS_CM_NO_CONFIG};
    uint32_t at=0;struct tag t;
    while(next(p,end,&at,&t)) {
        if(t.id==15) break;
        unsigned type,flags;uint16_t mask;struct ndis_cm_range g;
        if(!describe(&t,&type,&flags,&mask,&g)) return 0;
        if(!type) continue;
        if((type==NDIS_CM_IRQ || type==NDIS_CM_DMA) && !mask) continue;
        if((type==NDIS_CM_IO || type==NDIS_CM_MEM) && !g.length) continue;
        if(a->count==NDIS_CM_ASSIGNED || (mask && (mask&(mask-1u))) || (!mask && g.max-g.min!=g.length-1u)) return 0;
        uint32_t start=g.min;
        if(mask) { start=0;while(!(mask&(1u<<start))) start++; }
        else flags=g.flags;
        if(type==NDIS_CM_DMA && (flags&NDIS_CM_DMA_CHANNEL_WIDTH))
            flags=(flags&~NDIS_CM_DMA_CHANNEL_WIDTH)|(start>=5?NDIS_CM_DMA_16:NDIS_CM_DMA_8);
        a->item[a->count++]=(struct ndis_cm_item){(uint8_t)type,(uint8_t)flags,0,start,mask?1:g.length};
    }
    if(consumed) *consumed=end;return 1;
}
/* Validate the whole replacement before the first byte changes. */
static int encode(const uint8_t *p,uint32_t end,const struct ndis_cm_assignment *a,uint8_t *out)
{
    uint32_t at=0;unsigned used[5]={0},total=0;struct tag t;
    while(next(p,end,&at,&t)) {
        if(t.id==15) break;
        unsigned type,flags;uint16_t mask;struct ndis_cm_range g;
        if(!describe(&t,&type,&flags,&mask,&g)) return 0;
        if(!type) continue;
        const struct ndis_cm_item *x=NULL;unsigned ordinal=0;
        for(unsigned i=0;i<a->count;i++) if(a->item[i].type==type && ordinal++==used[type]) { x=&a->item[i];break; }
        if(!x || !x->length || x->reserved || x->start>UINT32_MAX-(x->length-1u)) return 0;
        used[type]++;total++;
        /* The template fixes resource kind and width, not the selected base. */
        if(type==NDIS_CM_IRQ || type==NDIS_CM_DMA) {
            if(x->length!=1 || x->start>15 || (type==NDIS_CM_DMA && (x->start>7 || x->start==4))) return 0;
            if(type==NDIS_CM_IRQ && t.size==2 && (x->flags&NDIS_CM_IRQ_LEVEL)) return 0;
            if(type==NDIS_CM_IRQ && (x->flags&~(NDIS_CM_IRQ_LEVEL|NDIS_CM_IRQ_SHARE))) return 0;
            if(type==NDIS_CM_DMA) {
                unsigned width=x->start>=5?NDIS_CM_DMA_16:NDIS_CM_DMA_8;
                unsigned expected=(flags&NDIS_CM_DMA_CHANNEL_WIDTH)?
                    ((flags&~NDIS_CM_DMA_CHANNEL_WIDTH)|width):flags;
                if(x->flags!=expected || (x->flags&3u)!=width) return 0;
            }
        } else if(type==NDIS_CM_IO && (x->start+x->length-1u>65535 || x->length>255)) return 0;
        if((type==NDIS_CM_IO || type==NDIS_CM_MEM) && x->flags!=g.flags) return 0;
        if(t.id==0x81 && ((x->start|x->length)&255u || x->start>0xffff00u ||
                         x->length>0xffff00u || x->start+x->length-1u>0xffffffu)) return 0;
        if(!out) continue;
        uint8_t *v=out+t.offset+t.header;
        if(t.id==4) {
            pe_put16(v,(uint16_t)(1u<<x->start));
            if(t.size==3) v[2]=(uint8_t)((v[2]&~17u)|((x->flags&NDIS_CM_IRQ_LEVEL)?0u:1u)|((x->flags&NDIS_CM_IRQ_SHARE)?16u:0u));
        } else if(t.id==5) { v[0]=(uint8_t)(1u<<x->start); }
        else if(t.id==8) { pe_put16(v+1,(uint16_t)x->start);pe_put16(v+3,(uint16_t)x->start);v[6]=(uint8_t)x->length; }
        else if(t.id==9) { pe_put16(v,(uint16_t)x->start);v[2]=(uint8_t)x->length; }
        else if(t.id==0x81) { pe_put16(v+1,(uint16_t)(x->start>>8));pe_put16(v+3,(uint16_t)(x->start>>8));pe_put16(v+7,(uint16_t)(x->length>>8)); }
        else if(t.id==0x85) { pe_put32(v+1,x->start);pe_put32(v+5,x->start);pe_put32(v+13,x->length); }
        else if(t.id==0x86) { pe_put32(v+1,x->start);pe_put32(v+5,x->length); }
    }
    return total==a->count;
}
int ndis_fw_encode(const uint8_t *p,uint32_t bytes,const struct ndis_cm_assignment *a,uint8_t *out,uint32_t cap)
{
    uint32_t end;
    if(!a || !out || a->count>NDIS_CM_ASSIGNED || !stream(p,bytes,&end) || end!=bytes || cap<end || !encode(p,end,a,NULL)) return 0;
    memmove(out,p,end);(void)encode(out,end,a,out);
    /* ACPI permits checksum 0; otherwise regenerate the supplied checksum. */
    if(out[end-1]) { out[end-1]=0;uint8_t sum=0;for(uint32_t i=0;i<end;i++) sum+=out[i];out[end-1]=(uint8_t)-sum; }
    return 1;
}
bool ndis_fw_same(const struct ndis_cm_assignment *a,const struct ndis_cm_assignment *b)
{
    if(!a || !b || a->count!=b->count || a->count>NDIS_CM_ASSIGNED) return false;
    unsigned used[5]={0};
    for(unsigned i=0;i<a->count;i++) {
        const struct ndis_cm_item *x=&a->item[i];if(x->type<1 || x->type>4) return false;
        const struct ndis_cm_item *y=NULL;unsigned ordinal=0;
        for(unsigned j=0;j<b->count;j++) if(b->item[j].type==x->type && ordinal++==used[x->type]) { y=&b->item[j];break; }
        used[x->type]++;
        /* An IRQ's sharing bit is allocator policy; the electrical mode is hardware. */
        unsigned m=x->type==NDIS_CM_IRQ?NDIS_CM_IRQ_LEVEL:255u;
        if(!y || x->start!=y->start || x->length!=y->length || ((x->flags^y->flags)&m)) return false;
    }
    return true;
}
