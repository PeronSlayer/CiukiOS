/* SPDX-License-Identifier: GPL-2.0-only
 * Private ALSA services. Backend claims/pins its PCM rings; additional TLB,
 * silent and phantom DMA have independent leases and pins in this context. */
#include "internal.h"
#include <ciuki/boot_buffers.h>
#include <ciuki/kpages.h>
#include <ciuki/timing.h>
struct at_context *at_contexts;
int at_buffers_reserve(void)
{
    if (!at_contexts) at_contexts=kpages_alloc(AT_CONTEXTS*sizeof(*at_contexts));
    return at_contexts ? 0 : -ENOMEM;
}
static struct at_context *at_boot_context;
struct at_context *at_active_context(void)
{
    if(!g_current)return at_boot_context;
    for(unsigned i=0;at_contexts && i<AT_CONTEXTS;i++)if(at_contexts[i].service_task==g_current)return &at_contexts[i];
    return 0;
}
void at_set_active(struct at_context *c)
{
    if(!g_current){at_boot_context=c;return;}
    for(unsigned i=0;at_contexts && i<AT_CONTEXTS;i++)if(at_contexts[i].service_task==g_current)at_contexts[i].service_task=0;
    if(c)c->service_task=g_current;
}
struct at_context *at_context(struct audio_dma_device *d)
{for(unsigned i=0;at_contexts && i<AT_CONTEXTS;i++)if(at_contexts[i].owner==d)return &at_contexts[i];return 0;}
void at_log(const char *f,...) {(void)f;}
void at_error(const char *f,...)
{
    /* Upstream explicitly tolerates a missing optional secondary SiS codec. */
    if(at_active && strncmp(f,"SI7018: the secondary codec",26))at_active->error=-EIO;
}
bool at_bug(bool bad) {if(bad && at_active)at_active->error=-EIO;return bad;}
unsigned long at_ticks(void)
{return at_active ? (unsigned long)at_active->owner->io.now(at_active->owner->io.cookie) : 0;}
void at_delay(unsigned us)
{
    if(!at_active)return;
    struct audio_dma_device *d=at_active->owner;
#ifdef CIUKI_AT_HOST
    d->io.sleep(d->io.cookie,(us+999)/1000);
#else
    if(us>=1000)d->io.sleep(d->io.cookie,(us+999)/1000);
    else {
        uint64_t start=ktime_cycles(),cycles=(g_tsc_per_ms*us+999)/1000;
        for(unsigned n=0;n<1000000;n++) {
            if(ktime_cycles()-start>=cycles)return;
            cpu_relax();
        }
        at_active->error=-ETIMEDOUT;
    }
#endif
}
void *at_alloc(size_t n,bool zero)
{
    if(!at_active || !n || n>128*1024)return 0;
    for(unsigned i=0;i<AT_ALLOCATIONS;i++)if(!at_active->allocations[i].ptr) {
        unsigned pages=n>KHEAP_MAX_REQUEST ? PAGE_ALIGN_UP(n)/PAGE_SIZE : 0;
        u32 phys=pages ? pmm_alloc_contig(pages) : 0;
        void *p=pages ? (phys ? P2V(phys) : 0) : (kmalloc)(n);if(!p)return 0;
        if(pages){mm_claim(phys,pages,MM_KERNEL);audio.commitment_pages+=pages;}
        if(zero)memset(p,0,n);
        at_active->allocations[i].ptr=p;at_active->allocations[i].phys=phys;at_active->allocations[i].pages=pages;
        return p;
    }
    return 0;
}
void at_free(void *p)
{
    if(!p)return;
    for(unsigned n=0;at_contexts && n<AT_CONTEXTS;n++)for(unsigned i=0;i<AT_ALLOCATIONS;i++)
        if(at_contexts[n].allocations[i].ptr==p && !at_contexts[n].allocations[i].dma) {
            unsigned pages=at_contexts[n].allocations[i].pages;
            if(pages)for(unsigned j=0;j<pages;j++) {mm_free(at_contexts[n].allocations[i].phys+j*PAGE_SIZE,MM_KERNEL);audio.commitment_pages--;}
            else (kfree)(p);
            memset(&at_contexts[n].allocations[i],0,sizeof(at_contexts[n].allocations[i]));return;
        }
    if(at_active)at_active->error=-EIO;
}
void *at_array(size_t n,size_t s,bool z)
{return s && n<=SIZE_MAX/s ? at_alloc(n*s,z) : 0;}
char *at_strdup(const char *s)
{size_t n=strlen(s)+1;char *p=at_alloc(n,false);if(p)memcpy(p,s,n);return p;}
struct snd_card *at_card(struct device *d) {return &d->context->card;}
static struct audio_dma_device *at_port(unsigned long p,unsigned w)
{
    for(unsigned n=0;at_contexts && n<AT_CONTEXTS;n++) {
        struct audio_dma_device *d=at_contexts[n].owner;
        if(d && (w==1 || w==2 || w==4) && p>=d->base &&
           p-d->base<=d->bytes-w)return d;
    }
    if(at_active)at_active->error=-EIO;
    return 0;
}
u32 at_port_read(unsigned long p,unsigned w)
{
    struct audio_dma_device *d=at_port(p,w);if(!d)return UINT32_MAX;
    struct at_context *c=at_context(d);
    if(c->creating && c->error)return 0;
    u32 value=d->io.read(d->io.cookie,p,w);
    if(c->midi_rx_poll && w==1 && p==d->base+9) {
        if(value==0xff)return 0;
        if(value&1) {
            if(!c->midi_rx_budget)return value&~1u;
            c->midi_rx_budget--;
        }
    }
    return value;
}
void at_port_write(unsigned long p,u32 v,unsigned w)
{
    struct audio_dma_device *d=at_port(p,w);if(!d)return;
    struct at_context *c=at_context(d);
    if(!c->creating || !c->error)d->io.write(d->io.cookie,p,v,w);
}
unsigned long at_resource(struct pci_dev *p,unsigned bar)
{return bar==0 ? p->dev.context->owner->base : 0;}
void at_master(struct pci_dev *p)
{
    struct audio_dma_device *d=p->dev.context->owner;
    audio_pci_write(&d->io,&d->pci,4,d->command|5,2);
    if((audio_pci_read(&d->io,&d->pci,4)&0xffff)!=(d->command|5u))p->dev.context->error=-EIO;
}
void at_config_write(struct pci_dev *p,unsigned off,u32 val,unsigned width)
{
    struct at_context *c=p->dev.context;struct audio_dma_device *d=c->owner;
    if(!c->config_saved || (width!=1 && width!=4) ||
       off<0x40 || off>0x46 || (width==4 && off!=0x40)) {c->error=-EIO;return;}
    audio_pci_write(&d->io,&d->pci,off,val,width);
}
void at_config_word(struct pci_dev *p,unsigned off,u16 *v)
{struct audio_dma_device *d=p->dev.context->owner;*v=(u16)(audio_pci_read(&d->io,&d->pci,off)>>((off&3)*8));}
void at_config_byte(struct pci_dev *p,unsigned off,u8 *v)
{u16 val;at_config_word(p,off,&val);*v=(u8)val;}
int at_dma_mask(struct device *dev,u32 mask)
{
    struct audio_dma_device *d=dev->context->owner;
    return mask==0x3fffffff && d->phys && d->phys<=mask-(AUDIO_HW_BYTES-1) ? 0 : -EIO;
}
const struct snd_pci_quirk *at_quirk(struct pci_dev *p,const struct snd_pci_quirk *q)
{
    for(;q->subvendor;q++)if(q->subvendor==p->subsystem_vendor &&
        q->subdevice==(p->subsystem_device&q->subdevice_mask))return q;
    return 0;
}
int at_irq(struct device *d,unsigned irq,irqreturn_t (*fn)(int,void *),unsigned flags,const char *name,void *arg)
{
    (void)flags;(void)name;if(irq!=d->context->owner->state.irq)return -EINVAL;
    d->context->interrupt=fn;d->context->irq_cookie=arg;return 0;
}
struct snd_dma_buffer *at_devm_pages(struct device *dev,unsigned type,size_t n)
{
    struct at_context *c=dev->context;struct audio_dma_device *d=c->owner;
    if(c!=at_active || !n || n>32768 || type!=SNDRV_DMA_TYPE_DEV)return 0;
    struct snd_dma_buffer *b=at_alloc(sizeof(*b),true);if(!b)return 0;
    unsigned i;for(i=0;i<AT_ALLOCATIONS;i++)if(!c->allocations[i].ptr)break;
    if(i==AT_ALLOCATIONS)return 0;
    unsigned pages=PAGE_ALIGN_UP(n)/PAGE_SIZE;
    u32 phys=pmm_alloc_dma_run(pages,n>=16384 ? 4 : 1);if(!phys)return 0;
    mm_claim(phys,pages,MM_DMA);audio.commitment_pages+=pages;
    c->allocations[i].ptr=P2V(phys);c->allocations[i].phys=phys;c->allocations[i].pages=pages;
    c->allocations[i].claim=-1;c->allocations[i].dma=true;
    int h=registry_claim(RES_MMIO,phys,phys+pages*PAGE_SIZE,d->playback_owner[0]?d->playback_owner:d->name,false);
    if(h<0)return 0;
    c->allocations[i].claim=h;c->allocations[i].generation=registry_get(h)->generation;
    if(registry_activate(h,c->allocations[i].generation))return 0;
    c->allocations[i].pin=(struct mm_pin){.generation=d->generations[1],.first_pfn=phys/PAGE_SIZE,
        .pages=pages,.address_mask=0x3fffffff,.alignment=n>=16384 ? 16384 : PAGE_SIZE,.direction=MM_PIN_TO_DEVICE};
    if(mm_pin && mm_pin(&c->allocations[i].pin))return 0;
    *b=(struct snd_dma_buffer){.area=P2V(phys),.addr=phys,.bytes=n,.dev={type,dev}};
    memset(b->area,0,pages*PAGE_SIZE);return b;
}
int at_pcm_new(struct snd_card *card,const char *name,int dev,int play,int capture,struct snd_pcm **out)
{
    if(dev<0 || dev>=4 || play<0 || play>32 || capture<0 || capture>4)return -EINVAL;
    struct snd_pcm *p=at_alloc(sizeof(*p),true);if(!p)return -ENOMEM;
    p->card=card;p->private_data=card->private_data;ksnprintf(p->name,sizeof(p->name),"%s",name);
    for(unsigned s=0;s<2;s++) {
        struct snd_pcm_substream **next=&p->streams[s].substream;
        unsigned count=s ? (unsigned)capture : (unsigned)play;
        for(unsigned i=0;i<count;i++) {
            struct snd_pcm_substream *sub=at_alloc(sizeof(*sub),true);
            struct snd_pcm_runtime *r=at_alloc(sizeof(*r),true);
            if(!sub || !r)return -ENOMEM;
            *sub=(struct snd_pcm_substream){.pcm=p,.runtime=r,.stream=(int)s,.number=i};
            r->control=&at_active->appl[s];r->boundary=0x40000000;
            *next=sub;next=&sub->next;
        }
    }
    at_active->pcm[dev]=p;*out=p;return 0;
}
int at_ac97_bus(struct snd_card *card,int n,const struct snd_ac97_bus_ops *ops,void *data,struct snd_ac97_bus **out)
{
    (void)card;(void)n;struct snd_ac97_bus *b=at_alloc(sizeof(*b),true);if(!b)return -ENOMEM;
    b->ops=ops;b->private_data=data;*out=b;return 0;
}
int at_ac97_mixer(struct snd_ac97_bus *b,const struct snd_ac97_template *t,struct snd_ac97 **out)
{
    struct snd_ac97 *a=at_alloc(sizeof(*a),true);if(!a)return -ENOMEM;
    a->private_data=t->private_data;a->num=t->num;a->bus=b;a->private_free=t->private_free;
    if(b->ops->wait)b->ops->wait(a);
    a->id=(u32)b->ops->read(a,AC97_VENDOR_ID1)<<16 | b->ops->read(a,AC97_VENDOR_ID2);
    if(!a->id || a->id==UINT32_MAX) {at_free(a);return -ENODEV;}
    a->ext_id=b->ops->read(a,0x28);*out=a;return 0;
}
struct snd_kcontrol *at_control_new(const struct snd_kcontrol_new *n,void *data)
{
    struct snd_kcontrol *k=at_alloc(sizeof(*k),true);if(!k)return 0;
    k->private_data=data;k->private_value=n->private_value;k->id.iface=n->iface;k->id.index=n->index;k->put=n->put;
    for(unsigned i=0;i<32;i++)k->vd[i].access=n->access;
    ksnprintf(k->id.name,sizeof(k->id.name),"%s",n->name);return k;
}
int at_control_add(struct snd_card *c,struct snd_kcontrol *k) {(void)c;return k ? 0 : -ENOMEM;}
int at_card_new(struct device *dev,int i,const char *id,void *module,size_t size,struct snd_card **out)
{(void)i;(void)id;(void)module;(void)size;*out=&dev->context->card;return 0;}
int at_rawmidi_new(struct snd_card *card,const char *name,int dev,int play,int cap,struct snd_rawmidi **out)
{
    (void)dev;(void)play;(void)cap;
    struct snd_rawmidi *r=at_alloc(sizeof(*r),true);if(!r)return -ENOMEM;
    r->private_data=card->private_data;ksnprintf(r->name,sizeof(r->name),"%s",name);*out=r;return 0;
}
int at_rawmidi_transmit(struct snd_rawmidi_substream *s,u8 *byte,unsigned count)
{
    if(!count)return 0;
    for(unsigned i=0;at_contexts && i<AT_CONTEXTS;i++)if(at_contexts[i].midi==s) {
        struct audio_dma_device *d=at_contexts[i].owner;
        if(!d || !d->midi_count)return 0;
        *byte=d->midi_tx[d->midi_head];d->midi_head=(d->midi_head+1)%sizeof(d->midi_tx);d->midi_count--;return 1;
    }
    return 0;
}
int at_rawmidi_receive(struct snd_rawmidi_substream *s,const u8 *bytes,unsigned count)
{
    if(!s || count>sizeof(s->buffer)-s->count)return -EAGAIN;
    for(unsigned i=0;i<count;i++)s->buffer[(s->head+s->count++)%sizeof(s->buffer)]=bytes[i];
    return (int)count;
}
