/* SPDX-License-Identifier: GPL-2.0-or-later
 * Both upstream SB16 card tables, matched against enumerated logical IDs.
 * Assignment is checked against one complete dependent-resource option set. */
#include "pnp.h"
struct pnp_card_device_id {char id[8];unsigned long driver_data;struct {char id[8];} devs[8];};
#define snd_sb16_pnpids audiomore_sb16_ids
#include "sb16_tables.inc"
#undef snd_sb16_pnpids
#define SNDRV_SBAWE
#define snd_sb16_pnpids audiomore_sbawe_ids
#include "sb16_tables.inc"
#undef snd_sb16_pnpids
#undef SNDRV_SBAWE
static struct {
 struct pnp_dev *audio,*awe;
 struct audiomore_pnp_assignment assignment;
 unsigned char saved[22],awe_saved[22];
 bool saved_valid,changed,awe_changed;
} card;
static bool id_equal(const char *a,const char *b)
{
 for(unsigned i=0;i<7;i++) {
  unsigned x=(unsigned char)a[i],y=(unsigned char)b[i];
  if(x>='A' && x<='Z')x+=32;if(y>='A' && y<='Z')y+=32;
  if(x!=y)return false;
 }
 return !a[7] && !b[7];
}
static bool card_equal(const char *pattern,const char *id)
{return id_equal(pattern,id) || (!strncmp(pattern,"CTLXXXX",8) && !strncmp(id,"CTL",3));}
static struct pnp_dev *logical(struct pnp_card *c,const char *id)
{
 for(struct pnp_dev *d=c->first;d;d=d->next)for(unsigned i=0;i<d->id_count;i++)if(id_equal(d->ids[i],id))return d;
 return 0;
}
static bool occupied(struct pnp_dev *,unsigned,unsigned,unsigned,unsigned);
static unsigned awe_port(struct pnp_dev *w)
{
 if(!w)return 0;
 unsigned sets=w->num_dependent_sets ? w->num_dependent_sets : 1;
 for(unsigned set=0;set<sets;set++)for(unsigned base=0x620;base<=0x680;base+=0x20) {
  unsigned n=0;bool ok=true;
  for(unsigned i=0;i<w->noptions;i++) {
   const struct pnp_option *o=&w->options[i];
   if(o->type!=IORESOURCE_IO || ((o->set&0x80000000u) && ((o->set>>12)&0xffff)!=set))continue;
   unsigned b=base+n*0x400;
   if(n>=3 || o->size<4 || b<o->min || b>o->max || (o->align && (b-o->min)%o->align))ok=false;
   n++;
  }
  for(unsigned i=0;i<3;i++)if(occupied(w,base+i*0x400,UINT32_MAX,UINT32_MAX,UINT32_MAX))ok=false;
  if(ok && n)return base;
 }
 return 0;
}
static bool option_set(const struct pnp_option *o,unsigned set)
{return !(o->set&0x80000000u) || ((o->set>>12)&0xffff)==set;}
static bool assignment_allowed(struct pnp_dev *d,unsigned base,unsigned irq,unsigned dma8,unsigned dma16)
{
 unsigned sets=d->num_dependent_sets ? d->num_dependent_sets : 1;
 for(unsigned set=0;set<sets;set++) {
  unsigned ports=0,irqs=0,dmas=0;bool ok=true;
  for(unsigned i=0;i<d->noptions;i++) {
   const struct pnp_option *o=&d->options[i];if(!option_set(o,set))continue;
   if(o->type==IORESOURCE_IO) {
    if(!ports++)ok=ok && o->size>=16 && base>=o->min && base<=o->max && (!o->align || !((base-o->min)%o->align));
   } else if(o->type==IORESOURCE_IRQ) {
    if(!irqs++)ok=ok && (o->mask&(1u<<irq)) && (o->flags&IORESOURCE_IRQ_HIGHEDGE);
   } else if(o->type==IORESOURCE_DMA) {
    if(dmas<2){unsigned channel=dmas ? dma16 : dma8;ok=ok && (o->mask&(1u<<channel));}
    dmas++;
   }
  }
  if(ok && ports && irqs && dmas>=2)return true;
 }
 return false;
}
static bool occupied(struct pnp_dev *selected,unsigned base,unsigned irq,unsigned dma8,unsigned dma16)
{
 for(struct pnp_card *c=audiomore_pnp_cards;c;c=c->next)for(struct pnp_dev *d=c->first;d;d=d->next) {
  if(d==selected || !d->active)continue;
  for(unsigned i=0;i<8;i++)if(!(d->io[i].flags&IORESOURCE_DISABLED)) {
   unsigned b=d->io[i].start,length=1,n=0;
   for(unsigned j=0;j<d->noptions;j++)if(d->options[j].type==IORESOURCE_IO){if(n++==i)length=max(length,d->options[j].size);}
   if(base<b+length && b<base+16)return true;
  }
  for(unsigned i=0;i<2;i++) {
   if(!(d->irq[i].flags&IORESOURCE_DISABLED) && d->irq[i].start==irq)return true;
   if(!(d->dma[i].flags&IORESOURCE_DISABLED) && (d->dma[i].start==dma8 || d->dma[i].start==dma16))return true;
  }
 }
 return false;
}
int audiomore_pnp_assignment(struct audiomore_pnp_assignment *out)
{
 if(!out || audiomore_pnp_failed())return -EINVAL;
 if(card.audio){*out=card.assignment;return 0;}
 const struct pnp_card_device_id *tables[]={audiomore_sbawe_ids,audiomore_sb16_ids};
 for(struct pnp_card *c=audiomore_pnp_cards;c;c=c->next)for(unsigned t=0;t<2;t++)for(const struct pnp_card_device_id *id=tables[t];id->id[0];id++) {
  if(!card_equal(id->id,c->id))continue;
  struct pnp_dev *a=logical(c,id->devs[0].id);
  struct pnp_dev *w=id->devs[1].id[0] ? logical(c,id->devs[1].id) : 0;
  if(!a || (id->devs[1].id[0] && !w))continue;
  /* The existing native transport owns this resource tuple. Never activate
   * an incompatible option and then hope its mixer registers happen to fit. */
  if(!assignment_allowed(a,0x220,5,1,5) || occupied(a,0x220,5,1,5))continue;
  unsigned wp=awe_port(w);if(w && !wp)continue;
  card.audio=a;card.awe=w;
  card.assignment=(struct audiomore_pnp_assignment){.csn=c->number,.ldn=a->number,.awe_ldn=w ? w->number : UINT32_MAX,.base=0x220,.irq=5,.dma8=1,.dma16=5,.awe_port=wp};
  memcpy(card.assignment.card_id,c->id,8);memcpy(card.assignment.audio_id,a->ids[0],8);
  if(w)memcpy(card.assignment.awe_id,w->ids[0],8);
  *out=card.assignment;return 0;
 }
 return -ENODEV;
}
static const unsigned config_registers[22]={0x30,0x60,0x61,0x62,0x63,0x64,0x65,0x66,0x67,0x68,0x69,0x6a,0x6b,0x6c,0x6d,0x6e,0x6f,0x70,0x71,0x72,0x74,0x75};
static bool has_lease(struct audio_dma_device *d,unsigned slot,enum res_type type,unsigned base,unsigned size)
{
 int h=d->claims[slot];if(h<0 || !registry_valid(h,d->generations[slot]))return false;
 const __typeof__(*registry_get(0)) *r=registry_get(h);
 return r && r->type==type && r->start==base && r->end==base+size && !r->shareable;
}
int audiomore_pnp_configure(struct audio_dma_device *d,const struct audiomore_pnp_assignment *a)
{
 if(!d || !a || !card.audio || memcmp(a,&card.assignment,sizeof(*a)))return -EINVAL;
 if(card.changed)return 0;
 if(!has_lease(d,0,RES_PORT,a->base,16) || !has_lease(d,1,RES_IRQ,a->irq,1) ||
    !has_lease(d,2,RES_DMA,a->dma8,1) || !has_lease(d,3,RES_DMA,a->dma16,1))return -EBUSY;
 int e=isapnp_cfg_begin(a->csn,a->ldn);if(e)return e;
 for(unsigned i=0;i<ARRAY_SIZE(config_registers);i++)card.saved[i]=isapnp_read_byte(config_registers[i]);
 card.saved_valid=true;
 isapnp_write_byte(0x30,0);
 for(unsigned i=0x60;i<0x70;i++)isapnp_write_byte(i,0); /* disable unleased MPU/FM ranges */
 isapnp_cfg_end();
 pnp_init_resources(card.audio);
 card.audio->io[0]=(struct resource){.start=a->base,.end=a->base+15};
 card.audio->irq[0]=(struct resource){.start=a->irq,.end=a->irq};
 card.audio->dma[0]=(struct resource){.start=a->dma8,.end=a->dma8};
 card.audio->dma[1]=(struct resource){.start=a->dma16,.end=a->dma16};
 card.changed=true;e=audiomore_isapnp_write_resources(card.audio);if(e)return e;
 klog("[audio] ISA PnP card=%s logical=%s csn=%u ldn=%u port=%x irq=%u dma=%u/%u awe=%s",a->card_id,a->audio_id,a->csn,a->ldn,a->base,a->irq,a->dma8,a->dma16,a->awe_id);
 e=isapnp_cfg_begin(a->csn,a->ldn);if(e)return e;
 unsigned got=(unsigned)isapnp_read_byte(0x60)<<8|isapnp_read_byte(0x61);
 bool valid=isapnp_read_byte(0x30)==1 && got==a->base && (unsigned)isapnp_read_byte(0x70)==a->irq && (unsigned)isapnp_read_byte(0x74)==a->dma8 && (unsigned)isapnp_read_byte(0x75)==a->dma16;
 isapnp_cfg_end();return valid && !audiomore_pnp_failed() ? 0 : -EIO;
}
int audiomore_pnp_restore(void)
{
 if(!card.changed || !card.saved_valid)return 0;
 const struct audiomore_pnp_assignment *a=&card.assignment;
 int e=isapnp_cfg_begin(a->csn,a->ldn);if(e)return e;
 isapnp_write_byte(0x30,0);
 for(unsigned i=1;i<ARRAY_SIZE(config_registers);i++)isapnp_write_byte(config_registers[i],card.saved[i]);
 isapnp_write_byte(0x30,card.saved[0]);
 bool valid=true;
 for(unsigned i=0;i<ARRAY_SIZE(config_registers);i++)if(isapnp_read_byte(config_registers[i])!=card.saved[i])valid=false;
 isapnp_cfg_end();if(!valid || audiomore_pnp_failed())return -EIO;
 card.changed=false;return 0;
}
int audiomore_isapnp_init(const struct ac97_io *io)
{
 int e=audiomore_pnp_scan(io);if(e)return e;
 struct audiomore_pnp_assignment a;return audiomore_pnp_assignment(&a);
}
int audiomore_pnp_awe_activate(unsigned port,const int claims[3],const gen_t generations[3])
{
 if(!card.awe || port!=card.assignment.awe_port)return -EINVAL;
 if(card.awe_changed)return 0;
 for(unsigned i=0;i<3;i++) {
  if(claims[i]<0 || !registry_valid(claims[i],generations[i]))return -EBUSY;
  const __typeof__(*registry_get(0)) *r=registry_get(claims[i]);
  if(!r || r->type!=RES_PORT || r->start!=port+i*0x400 || r->end!=port+i*0x400+4 || r->shareable)return -EBUSY;
 }
 int e=isapnp_cfg_begin(card.assignment.csn,card.assignment.awe_ldn);if(e)return e;
 for(unsigned i=0;i<ARRAY_SIZE(config_registers);i++)card.awe_saved[i]=isapnp_read_byte(config_registers[i]);
 card.awe_changed=true;isapnp_write_byte(0x30,0);
 for(unsigned i=0;i<3;i++){unsigned b=port+i*0x400;isapnp_write_byte(0x60+i*2,b>>8);isapnp_write_byte(0x61+i*2,b&255);}
 isapnp_write_byte(0x30,1);
 bool valid=isapnp_read_byte(0x30)==1;
 for(unsigned i=0;i<3;i++)if(((unsigned)isapnp_read_byte(0x60+i*2)<<8|isapnp_read_byte(0x61+i*2))!=port+i*0x400)valid=false;
 isapnp_cfg_end();return valid && !audiomore_pnp_failed() ? 0 : -EIO;
}
int audiomore_pnp_awe_restore(void)
{
 if(!card.awe_changed)return 0;
 int e=isapnp_cfg_begin(card.assignment.csn,card.assignment.awe_ldn);if(e)return e;
 isapnp_write_byte(0x30,0);
 for(unsigned i=1;i<ARRAY_SIZE(config_registers);i++)isapnp_write_byte(config_registers[i],card.awe_saved[i]);
 isapnp_write_byte(0x30,card.awe_saved[0]);bool valid=true;
 for(unsigned i=0;i<ARRAY_SIZE(config_registers);i++)if(isapnp_read_byte(config_registers[i])!=card.awe_saved[i])valid=false;
 isapnp_cfg_end();if(!valid || audiomore_pnp_failed())return -EIO;
 card.awe_changed=false;return 0;
}

int audiomore_awe_prepare(struct audio_dma_device *,unsigned);
int audiomore_sb16_configure(struct audio_dma_device *d)
{
 if(!card.audio)return 0;
 int e=audiomore_pnp_configure(d,&card.assignment);
 if(card.changed)d->touched=true;
 if(!e && card.awe)e=audiomore_awe_prepare(d,card.assignment.awe_port);
 return e;
}
int audiomore_sb16_restore(struct audio_dma_device *d)
{
 int e=audiomore_release(d);
 return e ? e : audiomore_pnp_restore();
}
