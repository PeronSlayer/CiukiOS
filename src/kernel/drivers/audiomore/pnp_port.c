/* SPDX-License-Identifier: GPL-2.0-only
 * Private bounded PnP framework for the complete upstream ISA enumerator. */
#include "pnp.h"
#include <ciuki/boot_buffers.h>
#include <ciuki/kpages.h>
#define PNP_CARDS 16u
#define PNP_DEVICES 64u
static struct {
 struct ac97_io io;
 struct pnp_card *cards;
 struct pnp_dev *devices;
 struct audiomore_linux_resource claims[20];
 unsigned ncards,ndevices,nclaims,bytes,accesses;
 int error;
 bool initialized;
} pnp;
int audiomore_pnp_reserve(void)
{
 if(pnp.cards)return 0;
 /* One resident run; the second array retains its natural alignment. */
 struct pnp_pool {struct pnp_card cards[PNP_CARDS];struct pnp_dev devices[PNP_DEVICES];};
 struct pnp_pool *pool=kpages_alloc(sizeof(*pool));
 if(!pool)return -ENOMEM;
 pnp.cards=pool->cards;pnp.devices=pool->devices;return 0;
}
struct pnp_card *audiomore_pnp_cards;
bool audiomore_pnp_failed(void){return pnp.error!=0;}
void audiomore_pnp_malformed(void){pnp.error=-EIO;}
bool audiomore_pnp_bytes(int n)
{
 if(n<0 || n>32768 || pnp.bytes>32768u-(unsigned)n){pnp.error=-EIO;return false;}
 pnp.bytes+=n;return !pnp.error;
}
static bool pnp_port_owned(unsigned port)
{
 for(unsigned i=0;i<pnp.nclaims;i++)if(pnp.claims[i].claim>=0 && port>=pnp.claims[i].start && port<pnp.claims[i].end)return true;
 return false;
}
unsigned char audiomore_pnp_in(unsigned port)
{
 if(pnp.error || ++pnp.accesses>500000 || !pnp_port_owned(port)){pnp.error=-EIO;return 0xff;}
 return pnp.io.read(pnp.io.cookie,port,1);
}
void audiomore_pnp_out(unsigned port,unsigned char value)
{
 if(pnp.error || ++pnp.accesses>500000 || !pnp_port_owned(port)){pnp.error=-EIO;return;}
 pnp.io.write(pnp.io.cookie,port,value,1);
}
void audiomore_pnp_delay(unsigned us)
{if(!pnp.error && pnp.io.sleep)pnp.io.sleep(pnp.io.cookie,(us+999)/1000);}
static bool pnp_claim_idle(int h,gen_t g)
{
 for(unsigned i=0;i<pnp.nclaims;i++)if(pnp.claims[i].claim==h && pnp.claims[i].generation==g)return true;
 return false;
}
struct audiomore_linux_resource *audiomore_pnp_claim(unsigned b,unsigned bytes)
{
 if(!bytes || b>65536-bytes || pnp.nclaims>=ARRAY_SIZE(pnp.claims))return 0;
 for(unsigned i=0;i<pnp.nclaims;i++)if(pnp.claims[i].claim>=0 && b==pnp.claims[i].start && b+bytes==pnp.claims[i].end)return &pnp.claims[i];
 int h=registry_claim(RES_PORT,b,b+bytes,"isapnp",false);if(h<0)return 0;
 struct audiomore_linux_resource *r=&pnp.claims[pnp.nclaims++];
 *r=(struct audiomore_linux_resource){.start=b,.end=b+bytes,.claim=h,.generation=registry_get(h)->generation};
 if(registry_activate(h,r->generation)){pnp.error=-EIO;return 0;}
 return r;
}
void audiomore_pnp_unclaim(unsigned b,unsigned bytes)
{
 for(unsigned i=0;i<pnp.nclaims;i++) {
  struct audiomore_linux_resource *r=&pnp.claims[i];
  if(r->claim>=0 && r->start==b && r->end==b+bytes) {
   int e=registry_quiesce(r->claim,r->generation,pnp_claim_idle);
   if(!e)e=registry_release(r->claim,r->generation);
   if(e){pnp.error=-EIO;registry_quarantine(r->claim,r->generation);}else r->claim=-1;
   return;
  }
 }
}
void audiomore_pnp_id_string(u32 id,char *str)
{
 unsigned b0=id&255,b1=(id>>8)&255,b2=(id>>16)&255,b3=id>>24;
 static const char hex[]="0123456789abcdef";
 str[0]='A'-1+((b0>>2)&31);str[1]='A'-1+(((b0&3)<<3)|(b1>>5));str[2]='A'-1+(b1&31);
 str[3]=hex[b2>>4];str[4]=hex[b2&15];str[5]=hex[b3>>4];str[6]=hex[b3&15];str[7]=0;
}
struct pnp_card *audiomore_pnp_alloc_card(struct pnp_protocol *proto,int number,char *id)
{
 if(!pnp.cards || pnp.error || pnp.ncards>=PNP_CARDS || number<1 || number>255){pnp.error=-ENOMEM;return 0;}
 struct pnp_card *c=&pnp.cards[pnp.ncards++];c->protocol=proto;c->number=number;memcpy(c->id,id,8);return c;
}
struct pnp_dev *audiomore_pnp_alloc_dev(struct pnp_protocol *proto,int number,const char *id)
{
 (void)proto;
 /* v6.12 cfg_begin supports logical device numbers 0..10. */
 if(!pnp.devices){pnp.error=-ENOMEM;return 0;}
 if(pnp.error || pnp.ndevices>=PNP_DEVICES || number<0 || number>10){pnp.error=-ENOTSUP;return 0;}
 struct pnp_dev *d=&pnp.devices[pnp.ndevices++];d->number=number;memcpy(d->ids[0],id,8);d->id_count=1;return d;
}
int audiomore_pnp_add_card(struct pnp_card *c)
{
 if(pnp.error || c->checksum){pnp.error=-EIO;return -EIO;}
 struct pnp_card **tail=&audiomore_pnp_cards;while(*tail)tail=&(*tail)->next;*tail=c;return 0;
}
int audiomore_pnp_add_card_device(struct pnp_card *c,struct pnp_dev *d)
{struct pnp_dev **tail=&c->first;while(*tail)tail=&(*tail)->next;*tail=d;return 0;}
void audiomore_pnp_add_id(struct pnp_dev *d,const char *id)
{if(d->id_count>=5){pnp.error=-ENOMEM;return;}memcpy(d->ids[d->id_count++],id,8);}
int audiomore_pnp_register_protocol(struct pnp_protocol *p){(void)p;return 0;}
void audiomore_pnp_init_resources(struct pnp_dev *d)
{
 memset(d->counts,0,sizeof(d->counts));
 for(unsigned i=0;i<8;i++)d->io[i].flags=IORESOURCE_DISABLED;
 for(unsigned i=0;i<4;i++)d->mem[i].flags=IORESOURCE_DISABLED;
 for(unsigned i=0;i<2;i++)d->irq[i].flags=d->dma[i].flags=IORESOURCE_DISABLED;
}
static int pnp_option(struct pnp_dev *d,unsigned type,unsigned set,unsigned min,unsigned max,unsigned align,unsigned size,unsigned mask,unsigned flags)
{
 if(d->noptions>=ARRAY_SIZE(d->options)){pnp.error=-ENOMEM;return -ENOMEM;}
 d->options[d->noptions++]=(struct pnp_option){type,set,min,max,align,size,mask,flags};return 0;
}
int audiomore_pnp_register_irq_resource(struct pnp_dev *d,unsigned set,pnp_irq_mask_t *map,unsigned char f)
{return pnp_option(d,IORESOURCE_IRQ,set,0,0,0,0,map->bits[0]&0xffff,f);}
int audiomore_pnp_register_dma_resource(struct pnp_dev *d,unsigned set,unsigned char map,unsigned char f)
{return pnp_option(d,IORESOURCE_DMA,set,0,0,0,0,map,f);}
int audiomore_pnp_register_port_resource(struct pnp_dev *d,unsigned set,resource_size_t min,resource_size_t max,resource_size_t align,resource_size_t size,unsigned char f)
{return pnp_option(d,IORESOURCE_IO,set,min,max,align,size,0,f);}
int audiomore_pnp_register_mem_resource(struct pnp_dev *d,unsigned set,resource_size_t min,resource_size_t max,resource_size_t align,resource_size_t size,unsigned char f)
{return pnp_option(d,IORESOURCE_MEM,set,min,max,align,size,0,f);}
unsigned audiomore_pnp_new_dependent_set(struct pnp_dev *d,int priority)
{return 0x80000000u|((d->num_dependent_sets++&0xffff)<<12)|((unsigned)priority&0xfff);}
static void pnp_add_resource(struct pnp_dev *d,unsigned type,resource_size_t min,resource_size_t max,unsigned flags)
{
 unsigned at=type==IORESOURCE_IO?0:type==IORESOURCE_MEM?1:type==IORESOURCE_IRQ?2:3;
 unsigned max_count=at==0?8:at==1?4:2,n=d->counts[at]++;
 if(n>=max_count){pnp.error=-EIO;return;}
 struct audiomore_linux_resource *r=at==0?&d->io[n]:at==1?&d->mem[n]:at==2?&d->irq[n]:&d->dma[n];
 *r=(struct audiomore_linux_resource){.start=min,.end=max,.flags=flags,.claim=-1};
}
void audiomore_pnp_add_io_resource(struct pnp_dev *d,resource_size_t a,resource_size_t b,unsigned f){pnp_add_resource(d,IORESOURCE_IO,a,b,f);}
void audiomore_pnp_add_mem_resource(struct pnp_dev *d,resource_size_t a,resource_size_t b,unsigned f){pnp_add_resource(d,IORESOURCE_MEM,a,b,f);}
void audiomore_pnp_add_irq_resource(struct pnp_dev *d,resource_size_t a,unsigned f){pnp_add_resource(d,IORESOURCE_IRQ,a,a,f);}
void audiomore_pnp_add_dma_resource(struct pnp_dev *d,resource_size_t a,unsigned f){pnp_add_resource(d,IORESOURCE_DMA,a,a,f);}
struct audiomore_linux_resource *audiomore_pnp_get_resource(struct pnp_dev *d,unsigned t,unsigned n)
{return t==IORESOURCE_IO && n<8?&d->io[n]:t==IORESOURCE_MEM && n<4?&d->mem[n]:t==IORESOURCE_IRQ && n<2?&d->irq[n]:t==IORESOURCE_DMA && n<2?&d->dma[n]:0;}
int audiomore_pnp_scan(const struct ac97_io *io)
{
 if(!pnp.cards)return -ENOMEM;
 if(pnp.initialized)return pnp.error;
 if(!io || !io->read || !io->write || !io->sleep)return -EINVAL;
 pnp.initialized=true;pnp.io=*io;
 if(!audiomore_pnp_claim(0x279,1) || !audiomore_pnp_claim(0xa79,1))return pnp.error=-EBUSY;
 int e=audiomore_isapnp_enumerate();
 if(!e && !pnp.error)for(struct pnp_card *c=audiomore_pnp_cards;c;c=c->next)for(struct pnp_dev *d=c->first;d;d=d->next) {
  int got=audiomore_isapnp_read_resources(d);if(got){e=got;break;}
 }
 return pnp.error ? pnp.error : e;
}

/* Network clients share enumeration, configuration serialization and claims;
 * they never rerun serial isolation over an audio owner's active inventory. */
#include <ciuki/isapnp_inventory.h>
struct network_saved_resources {
    struct audiomore_linux_resource io[8],mem[4],irq[2],dma[2];
    unsigned counts[4];
};
static struct {
    struct pnp_dev *device;
    unsigned index;
    u8 saved[79];
    bool changed,memory,wide;
    struct network_saved_resources *resources;
} network_leases[PNP_DEVICES];
static const unsigned network_registers[]={
    0x30,0x40,0x41,0x42,0x43,0x44,0x48,0x49,0x4a,0x4b,
    0x4c,0x50,0x51,0x52,0x53,0x54,0x58,0x59,0x5a,0x5b,
    0x5c,0x60,0x61,0x62,0x63,0x64,0x65,0x66,0x67,0x68,
    0x69,0x6a,0x6b,0x6c,0x6d,0x6e,0x6f,0x70,0x71,0x72,
    0x73,0x74,0x75,0x76,0x77,0x78,0x79,0x7a,0x7b,0x7c,
    0x7d,0x7e,0x80,0x81,0x82,0x83,0x84,0x85,0x86,0x87,
    0x88,0x90,0x91,0x92,0x93,0x94,0x95,0x96,0x97,0x98,
    0xa0,0xa1,0xa2,0xa3,0xa4,0xa5,0xa6,0xa7,0xa8
};
static bool network_register_used(unsigned slot,unsigned at)
{
    unsigned r=network_registers[at];
    if(r==0x30 || (r>=0x60 && r<=0x75)) return true;
    /* An undescribed memory bank can be vendor-private on older cards.
     * Native PIO clients never touch it; a memory client uses only the
     * descriptor bank the card actually advertised. */
    return network_leases[slot].memory && (network_leases[slot].wide?r>=0x76:r>=0x40 && r<0x60);
}

int audiomore_pnp_inventory_scan(const struct ac97_io *io)
{int e=audiomore_pnp_reserve();return e ? e : audiomore_pnp_scan(io);}
static struct pnp_dev *inventory_device(unsigned index)
{
    unsigned at=0;
    for(struct pnp_card *c=audiomore_pnp_cards;c;c=c->next)
        for(struct pnp_dev *d=c->first;d;d=d->next)if(at++==index)return d;
    return NULL;
}
static bool network_available(struct pnp_dev *selected,unsigned base,unsigned span,unsigned irq)
{
    for(unsigned i=0;i<registry_count();i++) {
        const __typeof__(*registry_get(0)) *r=registry_get(i);if(!r)break;
        if(r->state==RS_RELEASED || r->state==RS_DISCOVERED)continue;
        if((r->type==RES_PORT && base<r->end && r->start<base+span) ||
           (r->type==RES_IRQ && irq>=r->start && irq<r->end))return false;
    }
    for(struct pnp_card *c=audiomore_pnp_cards;c;c=c->next)for(struct pnp_dev *d=c->first;d;d=d->next) {
        if(d==selected || !d->active)continue;
        for(unsigned i=0;i<8;i++)if(!(d->io[i].flags&IORESOURCE_DISABLED)) {
            unsigned b=d->io[i].start,length=1,n=0;
            for(unsigned j=0;j<d->noptions;j++)if(d->options[j].type==IORESOURCE_IO && n++==i)length=max(length,d->options[j].size);
            if(base<b+length && b<base+span)return false;
        }
        for(unsigned i=0;i<2;i++)if(!(d->irq[i].flags&IORESOURCE_DISABLED) && d->irq[i].start==irq)return false;
    }
    return true;
}
int audiomore_pnp_inventory_select(unsigned index,unsigned span,struct ciuki_isapnp_device *out)
{
    struct pnp_dev *d=inventory_device(index);
    if(!d)return -ENODEV;
    if(!out || !span || span>256 || d->id_count>5 || audiomore_pnp_failed())return -EINVAL;
    memset(out,0,sizeof(*out));out->index=index;out->span=span;
    out->active=d->active;out->id_count=d->id_count;memcpy(out->ids,d->ids,sizeof(out->ids));
    for(unsigned i=0;i<ARRAY_SIZE(network_leases);i++)if(network_leases[i].device==d)return -EBUSY;
    /* A disabled logical device has options, but no current resources.
     * Select one complete dependent set. PIO clients require exactly one
     * I/O range and one high-edge IRQ, with no memory resource. Corkscrew
     * may additionally require one leased cascade DMA channel. */
    unsigned sets=d->num_dependent_sets ? d->num_dependent_sets : 1;
    for(unsigned set=0;set<sets;set++) {
        const struct pnp_option *port=NULL,*irq=NULL,*dma=NULL;bool valid=true;
        for(unsigned i=0;i<d->noptions;i++) {
            const struct pnp_option *o=&d->options[i];
            if((o->set&0x80000000u) && ((o->set>>12)&0xffff)!=set)continue;
            if(o->type==IORESOURCE_IO) {if(port)valid=false;port=o;}
            else if(o->type==IORESOURCE_IRQ) {if(irq)valid=false;irq=o;}
            else if(o->type==IORESOURCE_DMA) {if(dma)valid=false;dma=o;}
            else valid=false;
        }
        if(!valid || !port || !irq || port->size!=span || !(irq->flags&IORESOURCE_IRQ_HIGHEDGE))continue;
        for(unsigned pass=0;pass<2;pass++)for(unsigned base=port->min;base<=port->max && base<=65536-span;) {
            if(base>=0x100 && (!port->align || !((base-port->min)%port->align)))
                for(unsigned line=3;line<16;line++)if(line!=4 && (irq->mask&(1u<<line))) {
                    /* Prefer firmware's valid tuple. Never move a live device. */
                    if(d->active && (base!=d->io[0].start || line!=d->irq[0].start))continue;
                    if(!pass && !d->active)continue;
                    if(network_available(d,base,span,line)) {
                        unsigned channel=0;
                        if(dma)for(unsigned ch=5;ch<=7;ch++)if(dma->mask&(1u<<ch)) {
                            bool free=true;
                            for(unsigned h=0;h<registry_count();h++) {
                                const __typeof__(*registry_get(0)) *r=registry_get(h);
                                if(r && r->type==RES_DMA && r->state!=RS_RELEASED && ch>=r->start && ch<r->end)free=false;
                            }
                            for(struct pnp_card *pc=audiomore_pnp_cards;pc;pc=pc->next)for(struct pnp_dev *pd=pc->first;pd;pd=pd->next)
                                if(pd!=d && pd->active)for(unsigned j=0;j<2;j++)if(!(pd->dma[j].flags&IORESOURCE_DISABLED) && pd->dma[j].start==ch)free=false;
                            if(d->active && ch!=d->dma[0].start)free=false;
                            if(free) {channel=ch;break;}
                        }
                        if(dma && !channel)continue;
                        out->base=base;out->irq=line;out->dma=channel;return 0;
                    }
                }
            unsigned step=port->align ? port->align : 1;
            if(base>UINT32_MAX-step)break;base+=step;
        }
    }
    return -EBUSY;
}
int audiomore_pnp_inventory_activate(const struct ciuki_isapnp_device *a,int ph,gen_t pg,int ih,gen_t ig,int dh,gen_t dg)
{
    if(!a || !registry_valid(ph,pg) || !registry_valid(ih,ig))return -EBUSY;
    const __typeof__(*registry_get(0)) *p=registry_get(ph),*r=registry_get(ih);
    if(!p || !r || p->type!=RES_PORT || p->start!=a->base || p->end!=a->base+a->span || p->shareable ||
       r->type!=RES_IRQ || r->start!=a->irq || r->end!=a->irq+1 || r->shareable)return -EBUSY;
    struct pnp_dev *d=inventory_device(a->index);if(!d || a->id_count!=d->id_count || memcmp(a->ids,d->ids,sizeof(a->ids)))return -EINVAL;
    if(a->dma) {
        if(!registry_valid(dh,dg))return -EBUSY;
        const __typeof__(*registry_get(0)) *dr=registry_get(dh);
        if(!dr || dr->type!=RES_DMA || dr->start!=a->dma || dr->end!=a->dma+1 || dr->shareable)return -EBUSY;
    }
    /* Revalidate the complete selected option set against the leased tuple. */
    bool allowed=false;
    unsigned sets=d->num_dependent_sets ? d->num_dependent_sets : 1;
    for(unsigned set=0;set<sets;set++) {
        unsigned ports=0,irqs=0,dmas=0;bool good=true;
        for(unsigned i=0;i<d->noptions;i++) {
            const struct pnp_option *o=&d->options[i];
            if((o->set&0x80000000u) && ((o->set>>12)&0xffff)!=set)continue;
            if(o->type==IORESOURCE_IO) {ports++;good=good && o->size==a->span && a->base>=o->min && a->base<=o->max && (!o->align || !((a->base-o->min)%o->align));}
            else if(o->type==IORESOURCE_IRQ) {irqs++;good=good && a->irq<16 && (o->mask&(1u<<a->irq)) && (o->flags&IORESOURCE_IRQ_HIGHEDGE);}
            else if(o->type==IORESOURCE_DMA) {dmas++;good=good && a->dma>=5 && a->dma<=7 && (o->mask&(1u<<a->dma));}
            else good=false;
        }
        if(good && ports==1 && irqs==1 && dmas==!!a->dma)allowed=true;
    }
    if(!allowed)return -EINVAL;
    unsigned slot=ARRAY_SIZE(network_leases);
    for(unsigned i=0;i<ARRAY_SIZE(network_leases);i++) {
        if(network_leases[i].device==d)return -EBUSY;
        if(!network_leases[i].device)slot=i;
    }
    if(slot==ARRAY_SIZE(network_leases))return -EBUSY;
    int e=isapnp_cfg_begin(d->card->number,d->number);if(e)return e;
    __typeof__(network_leases[0]) *lease=&network_leases[slot];lease->device=d;lease->index=a->index;
    for(unsigned i=0;i<ARRAY_SIZE(network_registers);i++)if(network_register_used(slot,i))lease->saved[i]=isapnp_read_byte(network_registers[i]);
    lease->changed=true;isapnp_write_byte(0x30,0);
    for(unsigned i=0x60;i<0x70;i++)isapnp_write_byte(i,0);
    isapnp_write_byte(0x60,a->base>>8);isapnp_write_byte(0x61,a->base);
    isapnp_write_byte(0x70,a->irq);isapnp_write_byte(0x71,2); /* high true, edge */
    isapnp_write_byte(0x72,0);isapnp_write_byte(0x74,a->dma ? a->dma : 4);isapnp_write_byte(0x75,4);
    isapnp_write_byte(0x30,1);
    bool good=isapnp_read_byte(0x30)==1 && isapnp_read_byte(0x60)==(a->base>>8) &&
        isapnp_read_byte(0x61)==(a->base&255) && isapnp_read_byte(0x70)==a->irq && isapnp_read_byte(0x71)==2 && isapnp_read_byte(0x74)==(a->dma ? a->dma : 4);
    isapnp_cfg_end();
    if(!good || audiomore_pnp_failed())return -EIO;
    d->active=1;return 0;
}
/* Complete multi-range activation. Validate every claim and one entire
 * dependent option set before entering configuration mode. Register readback
 * determines success; failed writes retain the lease for restore/quarantine. */
int audiomore_pnp_inventory_configure(const struct ciuki_isapnp_assignment *a)
{
    if(!a || a->count>CIUKI_ISAPNP_ASSIGNMENTS) return -EINVAL;
    struct pnp_dev *d=inventory_device(a->index);
    if(!d || a->id_count!=d->id_count || memcmp(a->ids,d->ids,sizeof(a->ids))) return -ESTALE;
    unsigned slot=ARRAY_SIZE(network_leases);
    for(unsigned i=0;i<ARRAY_SIZE(network_leases);i++) {
        if(network_leases[i].device==d) return -EBUSY;
        if(!network_leases[i].device) slot=i;
    }
    if(slot==ARRAY_SIZE(network_leases)) return -ENOMEM;
    const char *owner=NULL;
    for(unsigned i=0;i<a->count;i++) {
        const struct ciuki_isapnp_assigned *x=&a->item[i];
        if(!x->length || x->start>UINT32_MAX-(x->length-1u) || !registry_valid(x->claim,x->generation)) return -EBUSY;
        const __typeof__(*registry_get(0)) *r=registry_get(x->claim);
        enum res_type type=x->type==CIUKI_ISAPNP_IO?RES_PORT:x->type==CIUKI_ISAPNP_MEM?RES_MMIO:
                           x->type==CIUKI_ISAPNP_IRQ?RES_IRQ:RES_DMA;
        if(x->type<CIUKI_ISAPNP_IO || x->type>CIUKI_ISAPNP_DMA || !r || r->state!=RS_ACTIVE || r->shareable ||
           r->type!=type || r->start!=x->start || r->end-x->start!=x->length || !r->owner) return -EBUSY;
        if(owner && owner!=r->owner && strcmp(owner,r->owner)) return -EBUSY;
        owner=r->owner;
    }
    bool allowed=false;unsigned memory_flags[4]={0},irq_masks[2]={0};
    unsigned sets=d->num_dependent_sets?d->num_dependent_sets:1;
    for(unsigned set=0;set<sets && !allowed;set++) {
        unsigned used[4]={0},selected_memory[4]={0},selected_irq[2]={0};bool good=true;
        for(unsigned n=0;n<d->noptions && good;n++) {
            const struct pnp_option *o=&d->options[n];
            if((o->set&0x80000000u) && ((o->set>>12)&0xffff)!=set) continue;
            unsigned type=o->type==IORESOURCE_IO?CIUKI_ISAPNP_IO:o->type==IORESOURCE_MEM?CIUKI_ISAPNP_MEM:
                          o->type==IORESOURCE_IRQ?CIUKI_ISAPNP_IRQ:CIUKI_ISAPNP_DMA;
            unsigned at=0;const struct ciuki_isapnp_assigned *x=NULL;
            for(unsigned k=0;k<a->count;k++) if(a->item[k].type==type && at++==used[type-1]) { x=&a->item[k];break; }
            used[type-1]++;
            if(type==CIUKI_ISAPNP_MEM) {
                if(used[1]>4) { good=false;break; }
                selected_memory[used[1]-1]=o->flags;
            }
            if(type==CIUKI_ISAPNP_IRQ) {
                if(used[2]>2) { good=false;break; }
                selected_irq[used[2]-1]=o->mask;
            }
            if(!x) { good=false;break; }
            if(type==CIUKI_ISAPNP_IO || type==CIUKI_ISAPNP_MEM)
                good=x->length==o->size && x->start>=o->min && x->start<=o->max && (!o->align || !((x->start-o->min)%o->align));
            else good=x->length==1 && x->start<16 && (o->mask&(1u<<x->start) ||
                (type==CIUKI_ISAPNP_IRQ && x->start==9 && (o->mask&4u)));
            if(type==CIUKI_ISAPNP_IRQ) good=good && x->start && x->start!=2 &&
                ((x->flags&1u)?(o->flags&4u):(o->flags&1u));
            if(type==CIUKI_ISAPNP_DMA) good=good && x->start<8 && x->start!=4 &&
                ((x->start>=5)?((o->flags&3u)==1 || (o->flags&3u)==2):((o->flags&3u)==0 || (o->flags&3u)==1)) &&
                (x->flags&3u)==(x->start>=5?1u:0u) && !!(x->flags&4u)==!!(o->flags&4u);
        }
        unsigned total=used[0]+used[1]+used[2]+used[3];
        if(good && total==a->count && used[0]<=8 && used[1]<=4 && used[2]<=2 && used[3]<=2) {
            allowed=true;memcpy(memory_flags,selected_memory,sizeof(memory_flags));memcpy(irq_masks,selected_irq,sizeof(irq_masks));
        }
    }
    if(!allowed) return -EINVAL;
    bool mem32=false,has_memory=false;
    for(unsigned k=0;k<d->noptions;k++) if(d->options[k].type==IORESOURCE_MEM) {
        bool wide=!!(d->options[k].flags&0x80u);
        if(has_memory && wide!=mem32) return -EINVAL; /* ISA PnP A.3.1 forbids mixing banks */
        has_memory=true;mem32=wide;
    }
    for(unsigned k=0;k<a->count;k++) if(a->item[k].type==CIUKI_ISAPNP_MEM &&
        (!!(a->item[k].flags&0x20u)!=mem32 || (!mem32 &&
         ((a->item[k].start&255u) || (a->item[k].length&255u) ||
          (uint64_t)a->item[k].start+a->item[k].length>0x1000000ull)))) return -EINVAL;
    if(!mem32) for(unsigned i=0;i<4;i++) if(((memory_flags[i]>>3)&3u)==3u) return -EINVAL;
    struct network_saved_resources *saved=kpages_alloc_owner(sizeof(*saved),MM_NET);if(!saved) return -ENOMEM;
    memcpy(saved->io,d->io,sizeof(saved->io));memcpy(saved->mem,d->mem,sizeof(saved->mem));
    memcpy(saved->irq,d->irq,sizeof(saved->irq));memcpy(saved->dma,d->dma,sizeof(saved->dma));memcpy(saved->counts,d->counts,sizeof(saved->counts));
    int e=isapnp_cfg_begin(d->card->number,d->number);if(e) { kpages_free_owner(saved,sizeof(*saved),MM_NET);return e; }
    __typeof__(network_leases[0]) *lease=&network_leases[slot];lease->device=d;lease->index=a->index;lease->resources=saved;lease->memory=has_memory;lease->wide=mem32;
    for(unsigned i=0;i<ARRAY_SIZE(network_registers);i++) if(network_register_used(slot,i)) lease->saved[i]=isapnp_read_byte(network_registers[i]);
    lease->changed=true;isapnp_write_byte(0x30,0);
    unsigned used[4]={0};bool good=true;
    /* Disable unused standard port, IRQ and DMA descriptors. */
    for(unsigned r=0x60;r<0x74;r++) isapnp_write_byte(r,0);
    isapnp_write_byte(0x74,4);isapnp_write_byte(0x75,4);
    static const unsigned wide_memory[4]={0x76,0x80,0x90,0xa0};
    if(has_memory) for(unsigned n=0;n<4;n++) {
        unsigned base=mem32?wide_memory[n]:0x40+8*n;
        unsigned bytes=mem32?4u:2u;
        for(unsigned b=0;b<bytes;b++) {
            isapnp_write_byte(base+b,0);isapnp_write_byte(base+bytes+1+b,0);
        }
    }
    for(unsigned k=0;k<a->count;k++) {
        const struct ciuki_isapnp_assigned *x=&a->item[k];unsigned n=used[x->type-1]++,r,bytes;uint32_t value;
        if(x->type==CIUKI_ISAPNP_IO) { r=0x60+2*n;bytes=2;value=x->start; }
        else if(x->type==CIUKI_ISAPNP_IRQ) {
            r=0x70+2*n;bytes=1;value=x->start;
            /* CM uses AT line 9; a descriptor advertising ISA pin 2 must
             * receive 2 in the card's register (ISA PnP section 4.6.2). */
            if(value==9 && (irq_masks[n]&4u) && !(irq_masks[n]&(1u<<9))) value=2;
            isapnp_write_byte(r+1,(x->flags&1u)?3u:2u); /* high true, level or edge */
            if(isapnp_read_byte(r+1)!=((x->flags&1u)?3u:2u)) good=false;
        } else if(x->type==CIUKI_ISAPNP_DMA) { r=0x74+n;bytes=1;value=x->start; }
        else {
            r=mem32?wide_memory[n]:0x40+8*n;bytes=mem32?4u:2u;value=mem32?x->start:x->start>>8;
            /* Bit 0 is read-only: upper address vs range-length decoder. */
            unsigned control=isapnp_read_byte(r+bytes),width=(memory_flags[n]>>3)&3u;
            /* ISA PnP Tables A-3/A-4: 00=8, 01=16, 11=32;
             * 10 in an option permits 8 or 16 (not 32). */
            unsigned selected=width==0?0u:width==1?2u:width==3?6u:
                              (control&6u)<=2u?(control&6u):2u;
            if((control&6u)!=selected) {
                isapnp_write_byte(r+bytes,(control&1u)|selected);
                if((isapnp_read_byte(r+bytes)&7u)!=((control&1u)|selected)) good=false;
            }
            bool natural=!(x->length&(x->length-1u)) && !(x->start&(x->length-1u));
            /* A.3.1: range mode is a comparator mask, not a byte count
             * (64 KiB -> FF00 in the 24-bit bank); limit mode is end+1. */
            if(!(control&1u) && !natural) { good=false;break; }
            uint32_t limit=(control&1u)?x->start+x->length:~(x->length-1u);
            if(!mem32) limit>>=8;
            for(unsigned b=0;b<bytes;b++) isapnp_write_byte(r+bytes+1+b,(u8)(limit>>(8*(bytes-1-b))));
            for(unsigned b=0;!natural && b<bytes;b++)
                if(isapnp_read_byte(r+bytes+1+b)!=(u8)(limit>>(8*(bytes-1-b)))) good=false;
        }
        for(unsigned b=0;b<bytes;b++) isapnp_write_byte(r+b,(u8)(value>>(8*(bytes-1-b))));
        for(unsigned b=0;b<bytes;b++) if(isapnp_read_byte(r+b)!=(u8)(value>>(8*(bytes-1-b)))) good=false;
    }
    if(good) { isapnp_write_byte(0x30,1);good=isapnp_read_byte(0x30)==1; }
    isapnp_cfg_end();
    if(!good || audiomore_pnp_failed()) return -EIO;
    audiomore_pnp_init_resources(d);
    for(unsigned i=0;i<a->count;i++) {
        const struct ciuki_isapnp_assigned *x=&a->item[i];
        unsigned type=x->type==CIUKI_ISAPNP_IO?IORESOURCE_IO:x->type==CIUKI_ISAPNP_MEM?IORESOURCE_MEM:
                      x->type==CIUKI_ISAPNP_IRQ?IORESOURCE_IRQ:IORESOURCE_DMA;
        pnp_add_resource(d,type,x->start,x->start+x->length-1u,x->flags);
    }
    d->active=1;return 0;
}
static int inventory_restore(unsigned index,bool inactive)
{
    for(unsigned slot=0;slot<ARRAY_SIZE(network_leases);slot++) {
        __typeof__(network_leases[0]) *lease=&network_leases[slot];
        if(!lease->device || lease->index!=index)continue;
        struct pnp_dev *d=lease->device;
        int e=isapnp_cfg_begin(d->card->number,d->number);if(e)return e;
        isapnp_write_byte(0x30,0);
        for(unsigned i=1;i<ARRAY_SIZE(network_registers);i++)if(network_register_used(slot,i))isapnp_write_byte(network_registers[i],lease->saved[i]);
        u8 active=inactive?0:lease->saved[0];
        isapnp_write_byte(0x30,active);bool good=true;
        for(unsigned i=0;i<ARRAY_SIZE(network_registers);i++)if(network_register_used(slot,i) && isapnp_read_byte(network_registers[i])!=(i?lease->saved[i]:active))good=false;
        isapnp_cfg_end();if(!good || audiomore_pnp_failed())return -EIO;
        d->active=active;
        if(lease->resources) {
            struct network_saved_resources *saved=lease->resources;
            memcpy(d->io,saved->io,sizeof(d->io));memcpy(d->mem,saved->mem,sizeof(d->mem));
            memcpy(d->irq,saved->irq,sizeof(d->irq));memcpy(d->dma,saved->dma,sizeof(d->dma));memcpy(d->counts,saved->counts,sizeof(d->counts));
            kpages_free_owner(saved,sizeof(*saved),MM_NET);
        }
        memset(lease,0,sizeof(*lease));return 0;
    }
    return 0; /* no successful cfg_begin, no mutation to restore */
}
int audiomore_pnp_inventory_restore(unsigned index)
{ return inventory_restore(index,false); }
/* NDIS orderly Stop restores the saved assignment while the logical device
 * remains deactivated. Restoring a saved activation bit here would invalidate
 * the caller's DMA/IRQ idle proof. As Linux isapnp_disable_resources does,
 * keep activation zero independently of the retained resource tuple. This is
 * a private kernel interface; audio rollback retains its original behavior. */
int audiomore_pnp_inventory_restore_inactive(unsigned index)
{ return inventory_restore(index,true); }

/* fx-ndis round 33 (agent E, lead decision 6): the NDIS non-PCI path's
 * read-only view of one logical device (isapnp_inventory.h). */
int audiomore_pnp_inventory_describe(unsigned index,struct ciuki_isapnp_logical *out)
{
    struct pnp_dev *d=inventory_device(index);
    if(!out)return -EINVAL;
    if(!d)return -ENODEV;
    if(audiomore_pnp_failed() || d->id_count>5 || d->noptions>ARRAY_SIZE(out->option))return -EIO;
    memset(out,0,sizeof(*out));
    out->index=index;out->ldn=d->number;out->active=d->active;out->id_count=d->id_count;
    out->dependent_sets=d->num_dependent_sets;memcpy(out->ids,d->ids,sizeof(out->ids));
    if(d->card) {
        out->serial=d->card->serial;memcpy(out->card_id,d->card->id,sizeof(out->card_id));out->card_id[7]=0;
        for(struct pnp_dev *x=d->card->first;x;x=x->next)out->devices_on_card++;
    }
    for(unsigned i=0;i<ARRAY_SIZE(network_leases);i++)if(network_leases[i].device==d)out->leased=1;
    for(unsigned i=0;i<d->noptions;i++) {
        const struct pnp_option *o=&d->options[i];struct ciuki_isapnp_option *x=&out->option[out->option_count];
        x->type=o->type==IORESOURCE_IO?CIUKI_ISAPNP_IO:o->type==IORESOURCE_MEM?CIUKI_ISAPNP_MEM:
                o->type==IORESOURCE_IRQ?CIUKI_ISAPNP_IRQ:o->type==IORESOURCE_DMA?CIUKI_ISAPNP_DMA:0;
        if(!x->type)return -EIO;
        x->set=(o->set&0x80000000u)?(o->set>>12)&0xffffu:CIUKI_ISAPNP_INDEPENDENT;x->priority=o->set&0xfffu;
        x->min=o->min;x->max=o->max;x->align=o->align;x->size=o->size;x->mask=o->mask;x->flags=o->flags;
        out->option_count++;
    }
    if(d->active) {
        static const unsigned types[4]={IORESOURCE_IO,IORESOURCE_MEM,IORESOURCE_IRQ,IORESOURCE_DMA};
        for(unsigned t=0;t<4;t++)for(unsigned n=0;;n++) {
            const struct audiomore_linux_resource *r=audiomore_pnp_get_resource(d,types[t],n);
            if(!r || (r->flags&IORESOURCE_DISABLED) || out->current_count==ARRAY_SIZE(out->current))break;
            out->current[out->current_count++]=(struct ciuki_isapnp_current){t+1u,(unsigned)r->start,(unsigned)r->end,r->flags};
        }
    }
    return 0;
}
