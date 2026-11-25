/* SPDX-License-Identifier: GPL-2.0-only
 * Platform services for the complete Linux Crystal driver units. Ownership
 * stays in backend.c/voice.c; this adapter cannot grant users DMA mappings. */
#include "internal.h"
#include <ciuki/timing.h>
struct crystal_context crystal;

void crystal_log(const char *fmt,...)
{ (void)fmt; } /* upstream debug text is not native evidence */
void crystal_error(const char *fmt,...)
{ (void)fmt; if (crystal.initializing && !crystal.error) crystal.error=-EIO; }
bool crystal_bug(bool bad)
{ if (bad) crystal.error=-EIO; return bad; }
unsigned long crystal_ticks(void)
{ return crystal.owner ? (unsigned long)crystal.owner->io.now(crystal.owner->io.cookie) : 0; }
void crystal_delay(unsigned us)
{
    struct audio_dma_device *d=crystal.owner;
    if (!d) return;
    if (us>=1000 || d->mmio_read) d->io.sleep(d->io.cookie,(us+999)/1000);
    else {
        /* Sub-ms codec polls also occur with interrupts disabled. TSC is
         * required here; an uncalibrated clock refuses device admission. */
        uint64_t start=ktime_cycles(), cycles=(g_tsc_per_ms*us+999)/1000;
        for (unsigned bound=0;bound<1000000;bound++) {
            if (ktime_cycles()-start>=cycles) return;
            __asm__ volatile("pause");
        }
        crystal.error=-ETIMEDOUT;
    }
}
void *crystal_alloc(size_t n,bool zero)
{
    if (!n || n>1024*1024) return 0;
    for (unsigned i=0;i<CRYSTAL_ALLOCATIONS;i++) if (!crystal.allocation[i].ptr) {
        uint32_t pages=n>KHEAP_MAX_REQUEST ? PAGE_ALIGN_UP(n)/PAGE_SIZE : 0;
        uint32_t phys=pages ? pmm_alloc_contig(pages) : 0;
        void *ptr=pages ? (phys ? P2V(phys) : 0) : (kmalloc)(n);
        if (!ptr) return 0;
        if (pages) {mm_claim(phys,pages,MM_KERNEL);audio.commitment_pages+=pages;}
        if (zero) memset(ptr,0,n);
        crystal.allocation[i].ptr=ptr;crystal.allocation[i].phys=phys;crystal.allocation[i].pages=pages;
        return ptr;
    }
    return 0;
}
void crystal_free(void *p)
{
    if (!p) return;
    for (unsigned i=0;i<CRYSTAL_ALLOCATIONS;i++) if (crystal.allocation[i].ptr==p) {
        uint32_t pages=crystal.allocation[i].pages,phys=crystal.allocation[i].phys;
        if (pages) for(unsigned j=0;j<pages;j++) {mm_free(phys+j*PAGE_SIZE,MM_KERNEL);audio.commitment_pages--;}
        else (kfree)(p);
        memset(&crystal.allocation[i],0,sizeof(crystal.allocation[i]));return;
    }
    crystal.error=-EIO;
}
void *crystal_array(size_t n,size_t s,bool zero)
{ return s && n<=SIZE_MAX/s ? crystal_alloc(n*s,zero) : 0; }
char *crystal_strdup(const char *s)
{ size_t n=strlen(s)+1;char *p=crystal_alloc(n,false);if(p)memcpy(p,s,n);return p; }
struct snd_card *crystal_card(struct device *d) {return &d->context->card;}

static int crystal_address(const volatile void *p,unsigned *which,unsigned *off)
{
    uintptr_t address=(uintptr_t)p;
    for(unsigned i=0;i<5;i++) {
        uintptr_t base=(uintptr_t)crystal.mapping[i].ptr;
        if (base && address>=base && address-base<=crystal.mapping[i].size-4 && !(address&3)) {
            *which=i;*off=address-base;return 0;
        }
    }
    crystal.error=-EIO;return -EIO;
}
uint32_t crystal_readl(const volatile void *p)
{
    unsigned i,off;if(crystal_address(p,&i,&off))return UINT32_MAX;
    struct audio_dma_device *d=crystal.owner;
    uint32_t v=d->mmio_read ? d->mmio_read(d->io.cookie,crystal.mapping[i].offset+off,4) : *(volatile const u32 *)p;
    /* A read of all ones is legal DSP data (notably a muted volume). Never
     * confuse that value with PCI removal; control/pointer callers check it. */
    return v;
}
void crystal_writel(uint32_t v,volatile void *p)
{
    unsigned i,off;if(crystal_address(p,&i,&off))return;
    struct audio_dma_device *d=crystal.owner;
    if(d->mmio_write)d->mmio_write(d->io.cookie,crystal.mapping[i].offset+off,v,4);
    else *(volatile u32 *)p=v;
}
void *crystal_map(struct device *dev,unsigned long phys,size_t size)
{
    struct crystal_context *c=dev->context;
    struct audio_dma_device *d=c->owner;
    if(phys==d->mmio_phys && size==d->bytes) {
        c->mapping[0].ptr=(void *)d->mmio;c->mapping[0].phys=phys;c->mapping[0].size=size;
        return c->mapping[0].ptr;
    }
    uint32_t base=d->pci.bar[1], limit=d->kind==AUDIO_CS4281 ? 0x10000 : 0x40000;
    if(phys<base || size<4 || size>limit || phys-base>limit-size)return 0;
    for(unsigned i=1;i<5;i++) if(c->mapping[i].ptr && c->mapping[i].phys==phys && c->mapping[i].size==size)return c->mapping[i].ptr;
    for(unsigned i=1;i<5;i++) if(!c->mapping[i].ptr) {
        void *p=vmm_map_mmio(phys,size,true);if(!p)return 0;
        c->mapping[i].ptr=p;c->mapping[i].phys=phys;c->mapping[i].size=size;
        c->mapping[i].offset=0x10000+phys-base;return p;
    }
    return 0;
}
int crystal_iomap_regions(struct pci_dev *p)
{
    struct crystal_context *c=p->dev.context;
    c->iomap[0]=crystal_map(&p->dev,c->owner->mmio_phys,4096);
    c->iomap[1]=crystal_map(&p->dev,c->owner->pci.bar[1],0x10000);
    return c->iomap[0] && c->iomap[1] ? 0 : -ENOMEM;
}
void **crystal_iomap_table(struct pci_dev *p) {return p->dev.context->iomap;}
int crystal_irq(struct device *d,unsigned irq,irqreturn_t (*fn)(int,void *),unsigned flags,const char *name,void *cookie)
{
    (void)flags;(void)name;
    if(irq!=d->context->owner->state.irq)return -EINVAL;
    d->context->interrupt=fn;d->context->irq_cookie=cookie;return 0;
}
unsigned long crystal_resource(struct pci_dev *p,unsigned bar)
{ return bar<2 ? p->dev.context->owner->pci.bar[bar] : 0; }
void crystal_master(struct pci_dev *p)
{
    struct audio_dma_device *d=p->dev.context->owner;
    audio_pci_write(&d->io,&d->pci,4,d->command|6,2);
    if((audio_pci_read(&d->io,&d->pci,4)&0xffff)!=(d->command|6u))crystal.error=-EIO;
}
void crystal_config_word(struct pci_dev *p,unsigned off,u16 *out)
{
    struct audio_dma_device *d=p->dev.context->owner;
    const struct pci_func *func=p==&crystal.bridge ? pci_get((unsigned)(uintptr_t)p->driver_data) : &d->pci;
    *out=func ? audio_pci_read(&d->io,func,off)>>((off&3)*8) : 0xffff;
}
void crystal_config_byte(struct pci_dev *p,unsigned off,u8 *out)
{u16 value;crystal_config_word(p,off,&value);*out=value;}
struct pci_dev *crystal_pci_get(unsigned v,unsigned id,struct pci_dev *last)
{
    if(last)return 0;
    for(unsigned i=0;i<pci_count();i++) {
        const struct pci_func *p=pci_get(i);
        if(p->vendor==v && p->device==id) {
            crystal.bridge=(struct pci_dev){.dev={&crystal},.vendor=v,.device=id,.driver_data=(void *)(uintptr_t)i};
            return &crystal.bridge;
        }
    }
    return 0;
}
static bool crystal_port_claim(unsigned port)
{
    struct audio_dma_device *d=crystal.owner;
    if(port>0xfffe || !crystal.bridge.vendor)goto refused;
    if(crystal.clkrun_port)return crystal.clkrun_port==port;
    int h=d->claims[2];
    if(h<0) {
        h=registry_claim(RES_PORT,port,port+2,d->name,true);
        if(h<0)goto refused;
        d->claims[2]=h;d->generations[2]=registry_get(h)->generation;
        if(registry_activate(h,d->generations[2]))goto refused;
    } else {
        const struct resource *r=registry_get(h);
        if(r->type!=RES_PORT || r->start!=port || r->end!=port+2)goto refused;
    }
    crystal.clkrun_saved=d->io.read(d->io.cookie,port,2);
    if(crystal.clkrun_saved==0xffff)goto refused;
    crystal.clkrun_port=port;return true;
refused:crystal.error=-EBUSY;d->reason="crystal_clkrun_resource";return false;
}
u16 crystal_port_read(unsigned p)
{struct audio_dma_device *d=crystal.owner;return crystal_port_claim(p) ? d->io.read(d->io.cookie,p,2) : 0xffff;}
void crystal_port_write(unsigned p,u16 v)
{struct audio_dma_device *d=crystal.owner;if(crystal_port_claim(p))d->io.write(d->io.cookie,p,v,2);}
int crystal_dma_alloc(int type,struct device *dev,size_t n,struct snd_dma_buffer *b)
{
    (void)type;struct crystal_context *c=dev->context;
    if(n!=PAGE_SIZE || c->allocating_stream>1)return -EINVAL;
    unsigned s=c->allocating_stream;
    /* backend owns and pins both pages before upstream sees their addresses. */
    uint32_t phys=c->owner->desc_phys+s*PAGE_SIZE;
    if(!phys || (mm_pin && !c->owner->playback_pins[1].ticket))return -EIO;
    *b=(struct snd_dma_buffer){P2V(phys),phys,PAGE_SIZE};c->dma[s]=*b;
    memset(b->area,0,PAGE_SIZE);return 0;
}
void crystal_dma_free(struct snd_dma_buffer *b) {memset(b,0,sizeof(*b));}
int crystal_pcm_new(struct snd_card *card,const char *name,int dev,int play,int capture,struct snd_pcm **out)
{
    (void)dev;(void)play;(void)capture;
    struct snd_pcm *p=crystal_alloc(sizeof(*p),true);if(!p)return -ENOMEM;
    p->card=card;p->private_data=card->private_data;ksnprintf(p->name,sizeof(p->name),"%s",name);
    for(unsigned s=0;s<2;s++) {
        struct snd_pcm_substream *sub=crystal_alloc(sizeof(*sub),true);
        struct snd_pcm_runtime *run=crystal_alloc(sizeof(*run),true);
        if(!sub || !run)return -ENOMEM;
        *sub=(struct snd_pcm_substream){.pcm=p,.runtime=run,.stream=s};
        run->control=&crystal.appl[s];run->boundary=0x40000000;
        p->streams[s].substream=sub;
    }
    crystal.pcm=p;*out=p;return 0;
}
int crystal_ac97_bus(struct snd_card *card,int n,const struct snd_ac97_bus_ops *ops,void *data,struct snd_ac97_bus **out)
{
    (void)card;(void)n;struct snd_ac97_bus *bus=crystal_alloc(sizeof(*bus),true);
    if(!bus)return -ENOMEM;bus->ops=ops;bus->private_data=data;*out=bus;return 0;
}
int crystal_ac97_mixer(struct snd_ac97_bus *bus,const struct snd_ac97_template *t,struct snd_ac97 **out)
{
    struct snd_ac97 *a=crystal_alloc(sizeof(*a),true);if(!a)return -ENOMEM;
    a->private_data=t->private_data;a->private_free=t->private_free;a->num=t->num;a->scaps=t->scaps;a->bus=bus;
    a->id=(u32)bus->ops->read(a,0x7c)<<16 | bus->ops->read(a,0x7e);
    if(!a->id || a->id==UINT32_MAX) {crystal_free(a);return -ENODEV;}
    /* Ciuki's shared codec policy supplies the actual native mixer and codec
     * quirks. Do not reset twice or run ALSA's unrelated device publication. */
    *out=a;return 0;
}
struct snd_kcontrol *crystal_control_new(const struct snd_kcontrol_new *n,void *data)
{
    struct snd_kcontrol *c=crystal_alloc(sizeof(*c),true);if(!c)return 0;
    c->private_data=data;c->private_value=n->private_value;c->id.iface=n->iface;c->id.index=n->index;
    ksnprintf(c->id.name,sizeof(c->id.name),"%s",n->name);return c;
}
int crystal_control_add(struct snd_card *c,struct snd_kcontrol *k) {(void)c;return k?0:-ENOMEM;}
int crystal_card_new(struct device *d,int i,const char *id,void *module,size_t size,struct snd_card **out)
{(void)i;(void)id;(void)module;(void)size;*out=&d->context->card;return 0;}
