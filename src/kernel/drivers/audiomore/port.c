/* SPDX-License-Identifier: GPL-2.0-only
 * Private Linux services. Hardware accesses are confined to native leases;
 * allocator and metadata publication do not create additional DMA owners. */
#include "internal.h"
#include <ciuki/timing.h>
struct audiomore_context audiomore;
void audiomore_log(const char *fmt,...) {(void)fmt;}
void audiomore_error(const char *fmt,...)
{
 if(!audiomore.error) {
  char message[160];va_list args;va_start(args,fmt);kvsnprintf(message,sizeof(message),fmt,args);va_end(args);
  klog("[audio] audiomore upstream failure: %s",message);audiomore.error=-EIO;
 }
}
bool audiomore_bug(bool b) {if(b)audiomore.error=-EIO;return b;}
unsigned long audiomore_ticks(void) {return audiomore.owner ? audiomore.owner->io.now(audiomore.owner->io.cookie) : 0;}
void audiomore_delay(unsigned us)
{
 struct audio_dma_device *d=audiomore.owner;if(!d)return;
 if(us>=1000 || d->mmio_read)d->io.sleep(d->io.cookie,(us+999)/1000);
 else {
  uint64_t begin=ktime_cycles(),need=(g_tsc_per_ms*us+999)/1000;
  if(!g_tsc_per_ms){audiomore.error=-EIO;return;}
  for(unsigned n=0;n<1000000;n++) {if(ktime_cycles()-begin>=need)return;cpu_relax();}
  audiomore.error=-ETIMEDOUT;
 }
}
void *audiomore_alloc(size_t n,bool zero)
{
 if(!n || n>1024*1024)return 0;
 for(unsigned i=0;i<AUDIOMORE_ALLOCATIONS;i++)if(!audiomore.allocation[i].ptr) {
  unsigned pages=n>KHEAP_MAX_REQUEST ? PAGE_ALIGN_UP(n)/PAGE_SIZE : 0;
  unsigned phys=pages ? pmm_alloc_contig(pages) : 0;
  void *p=pages ? (phys ? P2V(phys) : 0) : (kmalloc)(n);
  if(!p)return 0;
  if(pages){mm_claim(phys,pages,MM_KERNEL);audio.commitment_pages+=pages;}
  if(zero)memset(p,0,n);
  audiomore.allocation[i].ptr=p;audiomore.allocation[i].phys=phys;audiomore.allocation[i].pages=pages;audiomore.allocation[i].bytes=n;return p;
 }
 return 0;
}
void audiomore_free(void *p)
{
 if(!p)return;
 for(unsigned i=0;i<AUDIOMORE_ALLOCATIONS;i++)if(audiomore.allocation[i].ptr==p) {
  unsigned pages=audiomore.allocation[i].pages,phys=audiomore.allocation[i].phys;
  if(pages)for(unsigned j=0;j<pages;j++){mm_free(phys+j*PAGE_SIZE,MM_KERNEL);audio.commitment_pages--;}
  else (kfree)(p);
  memset(&audiomore.allocation[i],0,sizeof(audiomore.allocation[i]));return;
 }
 audiomore.error=-EIO;
}
void *audiomore_array(size_t n,size_t s,bool zero) {return s && n<=SIZE_MAX/s ? audiomore_alloc(n*s,zero) : 0;}
char *audiomore_strdup(const char *s) {size_t n=strlen(s)+1;char *p=audiomore_alloc(n,false);if(p)memcpy(p,s,n);return p;}
struct snd_card *audiomore_card(struct device *d) {return &d->context->card;}
unsigned audiomore_in(unsigned long p,unsigned w)
{
 struct audio_dma_device *d=audiomore.owner;
 if(d && (w==1 || w==2 || w==4))for(unsigned i=0;i<5;i++) {
  unsigned b=audiomore.ports[i].base,s=audiomore.ports[i].size;
  if(b && s>=w && p>=b && p-b<=s-w && !(p&(w-1)))return d->io.read(d->io.cookie,p,w);
 }
 audiomore.error=-EIO;return UINT32_MAX;
}
void audiomore_out(unsigned long p,unsigned v,unsigned w)
{
 struct audio_dma_device *d=audiomore.owner;
 if(d && (w==1 || w==2 || w==4))for(unsigned i=0;i<5;i++) {
  unsigned b=audiomore.ports[i].base,s=audiomore.ports[i].size;
  if(b && s>=w && p>=b && p-b<=s-w && !(p&(w-1))) {d->io.write(d->io.cookie,p,v,w);return;}
 }
 audiomore.error=-EIO;
}
static int am_address(const volatile void *p,unsigned *region,unsigned *offset)
{
 uintptr_t address=(uintptr_t)p;
 for(unsigned i=0;i<5;i++) {
  uintptr_t b=(uintptr_t)audiomore.mapping[i].ptr;unsigned s=audiomore.mapping[i].size;
  if(b && s>=4 && address>=b && address-b<=s-4 && !(address&3)){*region=i;*offset=address-b;return 0;}
 }
 audiomore.error=-EIO;return -EIO;
}
u32 audiomore_readl(const volatile void *p)
{
 unsigned r,o;if(am_address(p,&r,&o))return UINT32_MAX;
 struct audio_dma_device *d=audiomore.owner;
 return d->mmio_read ? d->mmio_read(d->io.cookie,audiomore.mapping[r].offset+o,4) : *(volatile const u32 *)p;
}
void audiomore_writel(u32 v,volatile void *p)
{
 unsigned r,o;if(am_address(p,&r,&o))return;
 struct audio_dma_device *d=audiomore.owner;
 if(d->mmio_write)d->mmio_write(d->io.cookie,audiomore.mapping[r].offset+o,v,4);else *(volatile u32 *)p=v;
}
void *audiomore_map(struct device *dev,unsigned long phys,size_t size)
{
 struct audiomore_context *c=dev->context;
 for(unsigned i=0;i<5;i++)if(c->mapping[i].ptr && c->mapping[i].phys==phys && size<=c->mapping[i].size)return c->mapping[i].ptr;
 return 0;
}
int audiomore_iomap_regions(struct pci_dev *p) {return p->dev.context->mapping[0].ptr ? 0 : -ENOMEM;}
void **audiomore_iomap_table(struct pci_dev *p) {struct audiomore_context *c=p->dev.context;for(unsigned i=0;i<5;i++)c->iomap[i]=c->mapping[i].ptr;return c->iomap;}
unsigned long audiomore_resource(struct pci_dev *p,unsigned b)
{
 struct audiomore_context *c=p->dev.context;
 if(b>=5)return 0;
 return c->ports[b].base ? c->ports[b].base : c->mapping[b].phys;
}
void audiomore_master(struct pci_dev *p)
{
 struct audio_dma_device *d=p->dev.context->owner;
 unsigned command=d->command|4u|(d->mmio_phys ? 2u : 1u);
 audio_pci_write(&d->io,&d->pci,4,command,2);
 if((audio_pci_read(&d->io,&d->pci,4)&0xffff)!=command)audiomore.error=-EIO;
}
int audiomore_config_dword(struct pci_dev *p,unsigned o,u32 *v)
{
 struct audio_dma_device *d=p->dev.context->owner;
 if(o>252 || (o&3))return -EINVAL;
 struct audiomore_context *c=p->dev.context;
 if(p==&c->bridge && (!c->bridge_valid || o!=0x40))return -EINVAL;
 *v=audio_pci_read(&d->io,p==&c->bridge ? &c->bridge_function : &d->pci,o);return *v==UINT32_MAX ? -EIO : 0;
}
int audiomore_config_word(struct pci_dev *p,unsigned o,u16 *v)
{u32 r;int e=audiomore_config_dword(p,o&~3u,&r);*v=(r>>((o&3)*8))&0xffff;return e;}
int audiomore_config_byte(struct pci_dev *p,unsigned o,u8 *v)
{u32 r;int e=audiomore_config_dword(p,o&~3u,&r);*v=r>>((o&3)*8);return e;}
int audiomore_config_write(struct pci_dev *p,unsigned o,u32 v,unsigned w)
{
 struct audiomore_context *c=p->dev.context;struct audio_dma_device *d=c->owner;
 if(p==&c->bridge) {
  if(!c->bridge_valid || o!=0x42 || w!=1)return c->error=-EACCES;
  uint32_t flags=irq_save();unsigned current=audio_pci_read(&d->io,&c->bridge_function,0x40);
  if(current==UINT32_MAX || v!=(((current>>16)&255)|0x10)){irq_restore(flags);return c->error=-EIO;}
  c->bridge_changed=true;audio_pci_write(&d->io,&c->bridge_function,0x42,v,1);
  unsigned got=audio_pci_read(&d->io,&c->bridge_function,0x40);irq_restore(flags);
  return got==UINT32_MAX || ((got>>16)&255)!=v ? (c->error=-EIO) : 0;
 }
 if(!c->config_valid || !((o==0x40 && (w==1 || w==2)) || (o==0x50 && w==4) || (o==0x60 && w==2))) {c->error=-EIO;return -EIO;}
 audio_pci_write(&d->io,&d->pci,o,v,w);return 0;
}
struct pci_dev *audiomore_pci_get(unsigned vendor,unsigned device,struct pci_dev *previous)
{
 struct audiomore_context *c=&audiomore;
 if(previous)return 0;
 if(!((vendor==0x1106 && (device==0x8305 || device==0x8598)) || (vendor==0x1022 && device==0x7007)))return 0;
 for(unsigned i=0;i<pci_count();i++) {
  const struct pci_func *p=pci_get(i);
  if(p->vendor!=vendor || p->device!=device)continue;
  if(p->class_code!=6 || (p->header_type&0x7f)>1){c->error=-ENODEV;return 0;}
  if(c->bridge_valid)return c->bridge_function.bus==p->bus && c->bridge_function.dev==p->dev && c->bridge_function.fn==p->fn ? &c->bridge : 0;
  unsigned id=audio_pci_read(&c->owner->io,p,0),value=audio_pci_read(&c->owner->io,p,0x40);
  if(id!=((u32)device<<16|vendor) || value==UINT32_MAX){c->error=-ENODEV;return 0;}
  int h=registry_claim(RES_PORT,0xcf8,0xd00,"audiomore",true);if(h<0){c->error=h;return 0;}
  c->ports[2].claim=h;c->ports[2].generation=registry_get(h)->generation;
  if(registry_activate(h,c->ports[2].generation)){c->error=-EIO;return 0;}
  c->bridge_function=*p;c->bridge_saved=value>>16;c->bridge_valid=true;
  c->bridge=(struct pci_dev){.dev={c},.vendor=vendor,.device=device,.revision=p->revision};
  return &c->bridge;
 }
 return 0;
}
int audiomore_bridge_restore(void)
{
 struct audiomore_context *c=&audiomore;if(!c->bridge_changed)return 0;
 struct audio_dma_device *d=c->owner;
 uint32_t flags=irq_save();unsigned current=audio_pci_read(&d->io,&c->bridge_function,0x40);
 if(current==UINT32_MAX){irq_restore(flags);return -EIO;}
 unsigned value=((current>>16)&~0x10u&255)|(c->bridge_saved&0x10);
 audio_pci_write(&d->io,&c->bridge_function,0x42,value,1);
 unsigned got=audio_pci_read(&d->io,&c->bridge_function,0x40);irq_restore(flags);
 if(got==UINT32_MAX || ((got>>16)&255)!=value)return -EIO;
 c->bridge_changed=false;return 0;
}
int audiomore_dma_mask(struct device *dev,u32 mask)
{
 struct audio_dma_device *d=dev->context->owner;
 return d->phys && mask>=AUDIO_HW_BYTES && d->phys<=mask-(AUDIO_HW_BYTES-1) ? 0 : -EIO;
}
int audiomore_irq(struct device *dev,unsigned irq,irqreturn_t (*fn)(int,void *),unsigned flags,const char *name,void *cookie)
{
 (void)flags;(void)name;struct audiomore_context *c=dev->context;
 if(irq!=c->owner->state.irq || c->interrupt)return -EBUSY;
 c->interrupt=fn;c->irq_cookie=cookie;return 0;
}
int audiomore_request_irq(unsigned irq,irqreturn_t (*fn)(int,void *),void *cookie)
{return audiomore_irq(&audiomore.pci.dev,irq,fn,0,0,cookie);}
void audiomore_free_irq(unsigned irq,void *cookie)
{if(irq==audiomore.pci.irq && audiomore.irq_cookie==cookie){audiomore.interrupt=0;audiomore.irq_cookie=0;}}
int audiomore_card_new(struct device *dev,int idx,const char *id,void *module,size_t size,struct snd_card **out)
{
 (void)id;(void)module;struct audiomore_context *c=dev->context;
 c->card.dev=dev;c->card.number=idx;c->card.private_data=audiomore_alloc(size,true);
 if(!c->card.private_data)return -ENOMEM;*out=&c->card;return 0;
}
int audiomore_pcm_new(struct snd_card *card,const char *name,int dev,int play,int capture,struct snd_pcm **out)
{
 if(dev<0 || dev>=5 || play<0 || play>64 || capture<0 || capture>16)return -EINVAL;
 struct snd_pcm *p=audiomore_alloc(sizeof(*p),true);if(!p)return -ENOMEM;
 p->card=card;p->private_data=card->private_data;p->device=dev;ksnprintf(p->name,sizeof(p->name),"%s",name);
 for(unsigned s=0;s<2;s++) {
  struct snd_pcm_substream **tail=&p->streams[s].substream;
  for(int n=0;n<(s ? capture : play);n++) {
   struct snd_pcm_substream *sub=audiomore_alloc(sizeof(*sub),true);
   struct snd_pcm_runtime *r=audiomore_alloc(sizeof(*r),true);
   struct snd_pcm_control *control=audiomore_alloc(sizeof(*control),true);
   if(!sub || !r || !control)return -ENOMEM;
   *sub=(struct snd_pcm_substream){.pcm=p,.runtime=r,.stream=s,.number=n};r->control=control;
   *tail=sub;tail=&sub->next;
  }
 }
 audiomore.pcms[dev]=p;*out=p;return 0;
}
int audiomore_ac97_bus(struct snd_card *card,int n,const struct snd_ac97_bus_ops *ops,void *data,struct snd_ac97_bus **out)
{
 (void)card;(void)n;struct snd_ac97_bus *bus=audiomore_alloc(sizeof(*bus),true);if(!bus)return -ENOMEM;
 bus->ops=ops;bus->private_data=data;*out=bus;return 0;
}
int audiomore_ac97_mixer(struct snd_ac97_bus *bus,const struct snd_ac97_template *t,struct snd_ac97 **out)
{
 struct snd_ac97 *a=audiomore_alloc(sizeof(*a),true);if(!a)return -ENOMEM;
 a->bus=bus;a->private_data=t->private_data;a->num=t->num;
 a->id=(u32)bus->ops->read(a,0x7c)<<16|bus->ops->read(a,0x7e);a->ext_id=bus->ops->read(a,0x28);
 if(!a->id || a->id==UINT32_MAX)return -ENODEV;
 *out=a;audiomore.codec=a;return 0;
}
struct snd_kcontrol *audiomore_control_new(const struct snd_kcontrol_new *n,void *data)
{
 struct snd_kcontrol *c=audiomore_alloc(sizeof(*c),true);if(!c)return 0;
 c->private_data=data;c->private_value=n->private_value;c->id.iface=n->iface;c->id.index=n->index;
 c->info=n->info;c->get=n->get;c->put=n->put;c->vd[0].access=n->access;
 ksnprintf(c->id.name,sizeof(c->id.name),"%s",n->name);return c;
}
int audiomore_control_add(struct snd_card *card,struct snd_kcontrol *c)
{
 (void)card;if(!c)return -ENOMEM;
 if(audiomore.ncontrols>=ARRAY_SIZE(audiomore.controls))return -ENOMEM;
 audiomore.controls[audiomore.ncontrols++]=c;return 0;
}
int audiomore_enum_info(struct snd_ctl_elem_info *i,unsigned count,unsigned items,const char *const *names)
{(void)names;if(!items)return -EINVAL;i->type=SNDRV_CTL_ELEM_TYPE_ENUMERATED;i->count=count;return 0;}
size_t copy_to_iter(const void *p,size_t n,struct iov_iter *it)
{if(it->at>it->size || n>it->size-it->at)return 0;memcpy(it->data+it->at,p,n);it->at+=n;return n;}
u8 audiomore_readb(const volatile void *p)
{
 uintptr_t address=(uintptr_t)p;
 for(unsigned i=0;i<5;i++) {
  uintptr_t b=(uintptr_t)audiomore.mapping[i].ptr;unsigned n=audiomore.mapping[i].size;
  if(b && address>=b && address-b<n) {
   struct audio_dma_device *d=audiomore.owner;
   return d->mmio_read ? d->mmio_read(d->io.cookie,audiomore.mapping[i].offset+address-b,1) : *(volatile const u8 *)p;
  }
 }
 audiomore.error=-EIO;return 255;
}
void audiomore_writeb(u8 value,volatile void *p)
{
 uintptr_t address=(uintptr_t)p;
 for(unsigned i=0;i<5;i++) {
  uintptr_t b=(uintptr_t)audiomore.mapping[i].ptr;unsigned n=audiomore.mapping[i].size;
  if(b && address>=b && address-b<n) {
   struct audio_dma_device *d=audiomore.owner;
   if(d->mmio_write)d->mmio_write(d->io.cookie,audiomore.mapping[i].offset+address-b,value,1);else *(volatile u8 *)p=value;
   return;
  }
 }
 audiomore.error=-EIO;
}
int audiomore_device_new(struct snd_card *c,int type,void *data,const struct snd_device_ops *ops)
{
 (void)type;if(audiomore.ndevices>=ARRAY_SIZE(audiomore.devices))return -ENOMEM;
 audiomore.devices[audiomore.ndevices++]=(struct snd_device){c,data,ops};return 0;
}
int audiomore_device_free(struct snd_card *c,void *data)
{
 (void)c;
 for(unsigned i=0;i<audiomore.ndevices;i++) {
  struct snd_device *d=&audiomore.devices[i];
  if(d->device_data==data) {int e=d->ops && d->ops->dev_free ? d->ops->dev_free(d) : 0;if(!e)d->device_data=0;return e;}
 }
 return -ENOENT;
}
int audiomore_mod_timer(struct timer_list *t,unsigned long expires)
{
 for(unsigned i=0;i<ARRAY_SIZE(audiomore.timers);i++)if(!audiomore.timers[i] || audiomore.timers[i]==t) {
  audiomore.timers[i]=t;t->expires=expires;t->pending=true;return 0;
 }
 audiomore.error=-ENOMEM;return -ENOMEM;
}
int audiomore_rawmidi_new(struct snd_card *c,const char *name,int dev,int out,int in,struct snd_rawmidi **result)
{
 (void)dev;if(out!=1 || in!=1 || audiomore.rawmidi)return -ENOTSUP;
 struct snd_rawmidi *r=audiomore_alloc(sizeof(*r),true);if(!r)return -ENOMEM;
 r->dev=c->dev;ksnprintf(r->name,sizeof(r->name),"%s",name);audiomore.rawmidi=r;*result=r;return 0;
}
int audiomore_rawmidi_receive(struct snd_rawmidi_substream *s,const u8 *b,int n)
{
 if(!s || n<0 || (unsigned)n>sizeof(s->buffer)-s->count)return -EAGAIN;
 for(int i=0;i<n;i++)s->buffer[(s->head+s->count++)%sizeof(s->buffer)]=b[i];
 return n;
}
int audiomore_rawmidi_peek(struct snd_rawmidi_substream *s,u8 *b,int n)
{
 if(!s || n<0)return -EINVAL;
 if((unsigned)n>s->count)n=s->count;
 for(int i=0;i<n;i++)b[i]=s->buffer[(s->head+i)%sizeof(s->buffer)];return n;
}
int audiomore_rawmidi_ack(struct snd_rawmidi_substream *s,int n)
{
 if(!s || n<0 || (unsigned)n>s->count)return -EINVAL;
 s->head=(s->head+n)%sizeof(s->buffer);s->count-=n;return n;
}
int audiomore_rawmidi_transmit(struct snd_rawmidi_substream *s,u8 *b,int n)
{int got=audiomore_rawmidi_peek(s,b,n);if(got>0)audiomore_rawmidi_ack(s,got);return got;}

bool audiomore_poll_at(const char *function,unsigned line)
{
 if(audiomore.poll_budget){audiomore.poll_budget--;return true;}
 if(!audiomore.error)klog("[audio] bounded poll exhausted function=%s line=%u",function,line);
 audiomore.error=-ETIMEDOUT;return false;
}

bool audiomore_access(const void *ptr,size_t bytes)
{
 uintptr_t p=(uintptr_t)ptr,b=(uintptr_t)audiomore.input;
 if(b && bytes<=audiomore.input_bytes && p>=b && p-b<=audiomore.input_bytes-bytes)return true;
 for(unsigned i=0;i<AUDIOMORE_ALLOCATIONS;i++) {
  b=(uintptr_t)audiomore.allocation[i].ptr;size_t n=audiomore.allocation[i].bytes;
  if(b && bytes<=n && p>=b && p-b<=n-bytes)return true;
 }
 return false;
}

int audiomore_control_remove(struct snd_card *card,struct snd_kcontrol *c)
{
 (void)card;if(!c)return 0;
 for(unsigned i=0;i<audiomore.ncontrols;i++)if(audiomore.controls[i]==c) {
  if(c->private_free)c->private_free(c);
  memmove(&audiomore.controls[i],&audiomore.controls[i+1],(--audiomore.ncontrols-i)*sizeof(c));
  audiomore_free(c);return 0;
 }
 return -ENOENT;
}
size_t audiomore_copy_from_iter(void *p,size_t n,struct iov_iter *it)
{if(it->at>it->size || n>it->size-it->at)return 0;memcpy(p,it->data+it->at,n);it->at+=n;return n;}
struct resource *audiomore_region(unsigned long base,size_t size)
{
 static struct resource result[5];
 for(unsigned i=0;i<5;i++)if(audiomore.ports[i].base==base && audiomore.ports[i].size>=size) {
  result[i]=(struct resource){.start=base,.end=base+size-1};return &result[i];
 }
 audiomore.error=-EBUSY;return 0;
}
void audiomore_timers(void)
{
 for(unsigned i=0;i<ARRAY_SIZE(audiomore.timers);i++) {
  struct timer_list *t=audiomore.timers[i];
  if(t && t->pending && time_after_eq(jiffies,t->expires)) {
   t->pending=false;if(t->function)t->function(t);
  }
 }
}
