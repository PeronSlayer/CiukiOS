/* SPDX-License-Identifier: GPL-2.0-only
 * Platform services for the unmodified Linux Maestro3/Allegro unit. Ownership
 * stays in backend.c: this adapter only reaches the already claimed I/O BAR,
 * three saved PCI configuration registers and pinned DMA pages. */
#include "internal.h"
struct maestro3_context maestro3;
const unsigned maestro3_config_offsets[MAESTRO3_CONFIGS]={0x40,0x50,0x58};

void maestro3_log(const char *fmt,...)
{ (void)fmt; } /* upstream informational text is not native evidence */
void maestro3_error(const char *fmt,...)
{ (void)fmt; if(maestro3.initializing && !maestro3.error)maestro3.error=-EIO; }
bool maestro3_bug(bool bad)
{ if(bad)maestro3.error=-EIO; return bad; }
/* Every upstream delay runs in thread context (chip init, codec reset, ASSP
 * halt). Sub-millisecond holds round up to the scheduler tick: longer AC-link
 * reset holds stay within AC'97 2.3 timing; no clock calibration is needed. */
void maestro3_delay(unsigned us)
{
    struct audio_dma_device *d=maestro3.owner;
    if(d)d->io.sleep(d->io.cookie,(us+999)/1000);
}
void *maestro3_alloc(size_t n,bool zero)
{
    if(!n || n>KHEAP_MAX_REQUEST)return 0;
    for(unsigned i=0;i<MAESTRO3_ALLOCATIONS;i++) if(!maestro3.allocation[i].ptr) {
        void *ptr=(kmalloc)(n);
        if(!ptr)return 0;
        if(zero)memset(ptr,0,n);
        maestro3.allocation[i].ptr=ptr;return ptr;
    }
    return 0;
}
void maestro3_free(void *p)
{
    if(!p)return;
    for(unsigned i=0;i<MAESTRO3_ALLOCATIONS;i++) if(maestro3.allocation[i].ptr==p) {
        (kfree)(p);memset(&maestro3.allocation[i],0,sizeof(maestro3.allocation[i]));return;
    }
    maestro3.error=-EIO;
}
void *maestro3_array(size_t n,size_t s)
{ return s && n<=SIZE_MAX/s ? maestro3_alloc(n*s,true) : 0; }
struct snd_card *maestro3_card(struct device *d) {return &d->context->card;}

/* Upstream addresses ports as iobase+register. Only the claimed 256-byte I/O
 * BAR is reachable; anything else is refused and fails initialization. */
static bool maestro3_port(unsigned long port,unsigned width)
{
    struct audio_dma_device *d=maestro3.owner;
    if(d && port>=d->base && port-d->base<=MAESTRO3_PORTS-width && !(port&(width-1)))return true;
    maestro3.error=-EIO;return false;
}
u8 maestro3_inb(unsigned long port)
{struct audio_dma_device *d=maestro3.owner;return maestro3_port(port,1) ? d->io.read(d->io.cookie,port,1) : 0xff;}
u16 maestro3_inw(unsigned long port)
{struct audio_dma_device *d=maestro3.owner;return maestro3_port(port,2) ? d->io.read(d->io.cookie,port,2) : 0xffff;}
void maestro3_outb(u8 v,unsigned long port)
{struct audio_dma_device *d=maestro3.owner;if(maestro3_port(port,1))d->io.write(d->io.cookie,port,v,1);}
void maestro3_outw(u16 v,unsigned long port)
{struct audio_dma_device *d=maestro3.owner;if(maestro3_port(port,2))d->io.write(d->io.cookie,port,v,2);}

static int maestro3_config_slot(unsigned off,unsigned width)
{
    for(unsigned i=0;i<MAESTRO3_CONFIGS;i++)
        if(off==maestro3_config_offsets[i] && width==(i ? 4u : 2u))return (int)i;
    return -1;
}
void maestro3_config_read(struct pci_dev *p,int off,unsigned width,u32 *out)
{
    struct audio_dma_device *d=p->dev.context->owner;
    if(maestro3_config_slot((unsigned)off,width)<0) {maestro3.error=-EIO;*out=UINT32_MAX;return;}
    u32 v=audio_pci_read(&d->io,&d->pci,(unsigned)off);
    *out=width==2 ? (v>>((off&3)*8))&0xffff : v;
}
void maestro3_config_write(struct pci_dev *p,int off,unsigned width,u32 v)
{
    struct audio_dma_device *d=p->dev.context->owner;
    if(!maestro3.config_valid || maestro3_config_slot((unsigned)off,width)<0) {maestro3.error=-EIO;return;}
    audio_pci_write(&d->io,&d->pci,(unsigned)off,v,width);
}
/* The backend allocated, claimed and pinned the playback arena below 16 MiB;
 * capture pages use audio_voice_mask(), which reports 28 bits for this engine. */
int maestro3_dma_mask(struct device *dev,u32 mask)
{
    struct audio_dma_device *d=dev->context->owner;
    if(mask!=0x0fffffffu || !d->phys || d->phys>mask-(AUDIO_HW_BYTES-1))return -EIO;
    return audio_voice_mask(d)<=mask ? 0 : -EIO;
}
/* Linux snd_pci_quirk_lookup_id: the table ends at subvendor 0. */
const struct snd_pci_quirk *maestro3_quirk(struct pci_dev *p,const struct snd_pci_quirk *list)
{
    for(;list->subvendor;list++)
        if(list->subvendor==p->subsystem_vendor && list->subdevice==(p->subsystem_device&list->subdevice_mask))return list;
    return 0;
}
unsigned long maestro3_resource(struct pci_dev *p,unsigned bar)
{ return bar==0 ? p->dev.context->owner->base : 0; }
void maestro3_master(struct pci_dev *p)
{
    struct audio_dma_device *d=p->dev.context->owner;
    audio_pci_write(&d->io,&d->pci,4,d->command|5,2);
    if((audio_pci_read(&d->io,&d->pci,4)&0xffff)!=(d->command|5u))maestro3.error=-EIO;
}
int maestro3_irq(struct device *dev,unsigned irq,irqreturn_t (*fn)(int,void *),unsigned flags,const char *name,void *cookie)
{
    (void)flags;(void)name;
    if(irq!=dev->context->owner->state.irq)return -EINVAL;
    dev->context->interrupt=fn;dev->context->irq_cookie=cookie;return 0;
}
/* Without CONFIG_SND_MAESTRO3_INPUT and with no ALSA control table, the
 * hardware-volume work only rewrites the four counter ports (I/O, no sleep).
 * It runs where upstream schedules it; native volume stays with the mixer. */
void maestro3_work(struct work_struct *w)
{ if(w && w->func)w->func(w); }
int maestro3_pcm_new(struct snd_card *card,const char *name,int dev,int play,int capture,struct snd_pcm **out)
{
    (void)dev;(void)play;(void)capture;
    struct snd_pcm *p=maestro3_alloc(sizeof(*p),true);if(!p)return -ENOMEM;
    p->card=card;p->private_data=card->private_data;ksnprintf(p->name,sizeof(p->name),"%s",name);
    for(unsigned s=0;s<2;s++) {
        struct snd_pcm_substream *sub=maestro3_alloc(sizeof(*sub),true);
        struct snd_pcm_runtime *run=maestro3_alloc(sizeof(*run),true);
        if(!sub || !run)return -ENOMEM;
        *sub=(struct snd_pcm_substream){.pcm=p,.runtime=run,.stream=(int)s};
        run->control=&maestro3.appl[s];
        p->streams[s].substream=sub;
    }
    maestro3.pcm=p;*out=p;return 0;
}
int maestro3_ac97_bus(struct snd_card *card,int n,const struct snd_ac97_bus_ops *ops,void *data,struct snd_ac97_bus **out)
{
    (void)card;(void)n;struct snd_ac97_bus *bus=maestro3_alloc(sizeof(*bus),true);
    if(!bus)return -ENOMEM;bus->ops=ops;bus->private_data=data;*out=bus;return 0;
}
/* Linux would publish ALSA mixer controls here. The shared Ciuki codec policy
 * owns quirks and the mixer; only the identity read and bus binding remain. */
int maestro3_ac97_mixer(struct snd_ac97_bus *bus,const struct snd_ac97_template *t,struct snd_ac97 **out)
{
    struct snd_ac97 *a=maestro3_alloc(sizeof(*a),true);if(!a)return -ENOMEM;
    a->private_data=t->private_data;a->num=t->num;a->bus=bus;
    a->id=(u32)bus->ops->read(a,AC97_VENDOR_ID1)<<16 | bus->ops->read(a,AC97_VENDOR_ID2);
    if(!a->id || a->id==UINT32_MAX) {maestro3_free(a);return -ENODEV;}
    *out=a;return 0;
}
int maestro3_card_new(struct device *d,int i,const char *id,void *module,size_t size,struct snd_card **out)
{(void)i;(void)id;(void)module;(void)size;*out=&d->context->card;return 0;}
