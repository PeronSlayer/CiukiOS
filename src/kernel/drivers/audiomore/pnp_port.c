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
