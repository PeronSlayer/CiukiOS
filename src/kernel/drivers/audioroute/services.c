/* SPDX-License-Identifier: GPL-2.0-only
 * Headless ALSA services. No service takes ownership of an unclaimed BAR or
 * invents a DMA mapping. The native owner must supply every platform lease. */
#include "internal.h"
struct audioroute_context *audioroute_active;
static int fail(int e)
{
    if(audioroute_active) {
        audioroute_active->failures++;
        if(!audioroute_active->error)audioroute_active->error=e;
    }
    return e;
}
int audioroute_bind(struct audioroute_context *c)
{
    if(!c || audioroute_active || c->quarantine || c->card.private_data)return -EBUSY;
    const struct audioroute_platform *p=&c->platform;
    if(!p->alloc || !p->free || !p->enable || !p->regions || !p->master ||
       !p->find_pci || !p->config_read || !p->config_write || !p->dma_alloc || !p->dma_free ||
       !p->quiesce || !p->restore || !p->tune || !c->io.read || !c->io.write ||
       !c->io.now || !c->io.sleep || !c->irq_owned)return -EINVAL;
    c->pci.dev.context=c;c->card.dev=&c->pci.dev;
    audioroute_active=c;return 0;
}
void audioroute_log(const char *fmt,...) {(void)fmt;}
void audioroute_error(const char *fmt,...) {if(audioroute_active && !audioroute_active->failure)audioroute_active->failure=fmt;(void)fail(-EIO);}
bool audioroute_bug(bool bad) {if(bad)(void)fail(-EIO);return bad;}
void audioroute_delay(unsigned us)
{
    struct audioroute_context *c=audioroute_active;
    if(!c || !us)return;
    /* Upstream uses short udelay inside reg_lock and in its IRQ cursor path.
     * Never schedule there. Larger waits are probe/thread-only sleeps. */
    if(us<=50) {if((udelay)(us))(void)fail(-EIO);}
    else c->io.sleep(c->io.cookie,us/1000u+(us%1000u!=0));
}
unsigned long audioroute_ticks(void)
{
    struct audioroute_context *c=audioroute_active;
    return c ? (unsigned long)c->io.now(c->io.cookie) : 0;
}
void *audioroute_alloc(size_t n,bool zero)
{
    struct audioroute_context *c=audioroute_active;
    if(!c || !n || n>KHEAP_MAX_REQUEST)return 0;
    for(unsigned i=0;i<AUDIOROUTE_ALLOCS;i++)if(!c->allocation[i]) {
        void *p=c->platform.alloc(c->platform.cookie,n);if(!p)return 0;
        if(zero)memset(p,0,n);c->allocation[i]=p;return p;
    }
    return 0;
}
void *audioroute_array(size_t n,size_t s,bool zero)
{return s && n<=SIZE_MAX/s ? audioroute_alloc(n*s,zero) : 0;}
void audioroute_free(void *p)
{
    struct audioroute_context *c=audioroute_active;
    if(!p)return;
    if(c)for(unsigned i=0;i<AUDIOROUTE_ALLOCS;i++)if(c->allocation[i]==p) {
        c->platform.free(c->platform.cookie,p);c->allocation[i]=0;return;
    }
    (void)fail(-EINVAL);
}
struct snd_card *audioroute_card(struct device *d) {return d ? &d->context->card : 0;}
int audioroute_enable(struct pci_dev *p)
{
    struct audioroute_context *c=p->dev.context;
    int e=c->platform.enable(c->platform.cookie);
    if(e)return fail(e);c->enabled=true;return 0;
}
int audioroute_regions(struct pci_dev *p,const char *name)
{
    (void)name;struct audioroute_context *c=p->dev.context;
    int e=c->enabled ? c->platform.regions(c->platform.cookie) : -EACCES;
    if(e)return fail(e);c->regions_owned=true;return 0;
}
void audioroute_master(struct pci_dev *p)
{
    struct audioroute_context *c=p->dev.context;
    if(!c->regions_owned) {(void)fail(-EACCES);return;}
    c->touched=true; /* a failed posted-write readback may follow a real write */
    int e=c->platform.master(c->platform.cookie);
    if(e)(void)fail(e);
}
static bool window(const volatile void *ptr,unsigned width,unsigned *bar,unsigned *offset)
{
    struct audioroute_context *c=audioroute_active;
    uintptr_t a=(uintptr_t)ptr;
    if(c && c->regions_owned && (width==1 || width==2 || width==4) && !(a&(width-1)))
        for(unsigned i=0;i<6;i++) {
            uintptr_t b=c->bar[i].address;unsigned n=c->bar[i].bytes;
            if(b && n>=width && a>=b && a-b<=n-width) {*bar=i;*offset=(unsigned)(a-b);return true;}
        }
    (void)fail(-EACCES);return false;
}
u32 audioroute_ioread(const volatile void *p,unsigned width)
{
    unsigned i,o;if(!window(p,width,&i,&o))return UINT32_MAX;
    struct audioroute_context *c=audioroute_active;
    if(!c->bar[i].memory)return c->io.read(c->io.cookie,(uint16_t)(c->bar[i].address+o),width);
    if(width==1)return *(volatile const u8 *)p;
    if(width==2)return *(volatile const u16 *)p;
    return *(volatile const u32 *)p;
}
void audioroute_iowrite(volatile void *p,u32 v,unsigned width)
{
    unsigned i,o;if(!window(p,width,&i,&o))return;
    struct audioroute_context *c=audioroute_active;c->touched=true;
    if(!c->bar[i].memory)c->io.write(c->io.cookie,(uint16_t)(c->bar[i].address+o),v,width);
    else if(width==1)*(volatile u8 *)p=(u8)v;
    else if(width==2)*(volatile u16 *)p=(u16)v;
    else *(volatile u32 *)p=v;
}
u32 audioroute_port_read(unsigned long p,unsigned width)
{
    unsigned i,o;if(p>UINT16_MAX || !window((void *)p,width,&i,&o) || audioroute_active->bar[i].memory)return UINT32_MAX;
    return audioroute_ioread((void *)p,width);
}
void audioroute_port_write(unsigned long p,u32 v,unsigned width)
{
    unsigned i,o;if(p>UINT16_MAX || !window((void *)p,width,&i,&o) || audioroute_active->bar[i].memory) {(void)fail(-EACCES);return;}
    audioroute_iowrite((void *)p,v,width);
}
void *audioroute_iomap(struct pci_dev *p,unsigned b,size_t n)
{
    struct audioroute_context *c=p->dev.context;
    if(!c->regions_owned || b>=6 || !c->bar[b].bytes || n>c->bar[b].bytes) {(void)fail(-EACCES);return 0;}
    return (void *)c->bar[b].address;
}
unsigned audioroute_resource_flags(struct pci_dev *p,unsigned b)
{return b<6 && p->dev.context->bar[b].memory ? IORESOURCE_MEM : 0;}
unsigned long audioroute_resource(struct pci_dev *p,unsigned b)
{return b<6 ? p->dev.context->bar[b].address : 0;}
static u32 config_read(struct pci_dev *p,unsigned o,unsigned width)
{
    if(o>256-width || (o&(width-1))) {(void)fail(-EINVAL);return UINT32_MAX;}
    return p->dev.context->platform.config_read(p->dev.context->platform.cookie,p,o,width);
}
void audioroute_config_byte(struct pci_dev *p,unsigned o,u8 *v) {*v=(u8)config_read(p,o,1);}
void audioroute_config_word(struct pci_dev *p,unsigned o,u16 *v) {*v=(u16)config_read(p,o,2);}
void audioroute_config_dword(struct pci_dev *p,unsigned o,u32 *v) {*v=config_read(p,o,4);}
void audioroute_config_write(struct pci_dev *p,unsigned o,u32 v,unsigned width)
{
    struct audioroute_context *c=p->dev.context;
    if(!c->enabled || (width!=1 && width!=2 && width!=4) || o>256-width || (o&(width-1))) {(void)fail(-EACCES);return;}
    c->touched=true;
    int e=c->platform.config_write(c->platform.cookie,p,o,v,width);
    if(e)(void)fail(e);
}
/* The VIA Award-BIOS workaround uses the MC97 companion. Only the native
 * owner can enumerate/claim it and restore its configuration later; silently
 * pretending it is absent would omit a complete upstream hardware path. */
struct pci_dev *audioroute_pci_get(unsigned vendor,unsigned device,struct pci_dev *from)
{
    struct audioroute_context *c=audioroute_active;
    if(!c)return 0;
    struct pci_dev *p=c->platform.find_pci(c->platform.cookie,vendor,device,from);
    if(p && (p->dev.context!=c || p->vendor!=vendor || p->device!=device)) {(void)fail(-EACCES);return 0;}
    return p;
}
const struct snd_pci_quirk *audioroute_quirk(struct pci_dev *p,const struct snd_pci_quirk *q)
{
    for(;q->subvendor;q++)if(q->subvendor==p->subsystem_vendor &&
        q->subdevice==(p->subsystem_device&q->subdevice_mask))return q;
    return 0;
}
int audioroute_request_irq(unsigned irq,irqreturn_t (*fn)(int,void *),unsigned flags,const char *name,void *cookie)
{
    (void)flags;(void)name;struct audioroute_context *c=audioroute_active;
    if(!c || !c->irq_owned || !c->regions_owned || irq!=c->pci.irq || !fn || c->interrupt)return fail(-EBUSY);
    c->interrupt=fn;c->irq_cookie=cookie;return 0;
}
int audioroute_irq(struct device *dev,unsigned irq,irqreturn_t (*fn)(int,void *),unsigned f,const char *n,void *v)
{return dev && dev->context==audioroute_active ? audioroute_request_irq(irq,fn,f,n,v) : -EINVAL;}
void audioroute_free_irq(unsigned irq,void *cookie)
{
    struct audioroute_context *c=audioroute_active;
    if(!c || irq!=c->pci.irq || cookie!=c->irq_cookie) {(void)fail(-EINVAL);return;}
    c->interrupt=0;c->irq_cookie=0;
}
int audioroute_dma_alloc(int type,struct device *dev,size_t n,struct snd_dma_buffer *b)
{
    struct audioroute_context *c=audioroute_active;
    if(!c || !dev || dev->context!=c || !c->regions_owned || !n || !b)return fail(-EINVAL);
    unsigned slot=0;
    while(slot<c->dmas && c->dma[slot].buffer.area)slot++;
    if(slot==AUDIOROUTE_ALLOCS)return fail(-ENOMEM);
    if(slot==c->dmas)c->dmas++;
    struct snd_dma_buffer tmp={0};
    int e=c->platform.dma_alloc(c->platform.cookie,type,n,&tmp);
    if(e)return fail(e);
    if(!tmp.area || !tmp.addr || tmp.addr>UINT32_MAX || n>tmp.bytes ||
       tmp.bytes>UINT32_MAX || tmp.addr>UINT32_MAX-(tmp.bytes-1) || (tmp.addr&7)) {
        /* Keep a malformed granted lease until the owner proves stop. */
        c->dma[slot].buffer=tmp;c->quarantine=true;return fail(-EIO);
    }
    *b=tmp;c->dma[slot].buffer=tmp;c->dma[slot].handle=b;
    memset(b->area,0,n);return 0;
}
void audioroute_dma_free(struct snd_dma_buffer *b)
{
    struct audioroute_context *c=audioroute_active;
    if(!c || !b || !b->area)return;
    for(unsigned i=0;i<c->dmas;i++)if(c->dma[i].handle==b && c->dma[i].buffer.area) {
        int e=c->platform.dma_free(c->platform.cookie,&c->dma[i].buffer);
        if(e) {c->quarantine=true;(void)fail(e);return;}
        memset(&c->dma[i],0,sizeof(c->dma[i]));memset(b,0,sizeof(*b));return;
    }
    (void)fail(-EINVAL);
}
struct snd_dma_buffer *audioroute_devm_pages(struct device *d,int type,size_t n)
{
    struct snd_dma_buffer *b=audioroute_alloc(sizeof(*b),true);
    if(!b)return 0;
    if(audioroute_dma_alloc(type,d,n,b)) {audioroute_free(b);return 0;}
    return b;
}
int audioroute_card_new(struct device *d,int idx,const char *id,void *module,size_t n,struct snd_card **out)
{
    (void)idx;(void)id;(void)module;
    if(!d || d->context!=audioroute_active || !out || d->context->card.private_data)return -EINVAL;
    struct snd_card *c=&d->context->card;
    c->private_data=audioroute_alloc(n,true);if(!c->private_data)return -ENOMEM;
    c->dev=d;*out=c;return 0;
}
int audioroute_pcm_new(struct snd_card *card,const char *name,int dev,int play,int capture,struct snd_pcm **out)
{
    struct audioroute_context *c=audioroute_active;
    if(!c || card!=&c->card || dev<0 || dev>=(int)AUDIOROUTE_PCMS || c->pcm[dev] || play<0 || play>4 || capture<0 || capture>4)return -EINVAL;
    struct snd_pcm *p=audioroute_alloc(sizeof(*p),true);if(!p)return -ENOMEM;
    p->device=(unsigned)dev;p->card=card;ksnprintf(p->name,sizeof(p->name),"%s",name);
    for(unsigned s=0;s<2;s++) {
        struct snd_pcm_substream **next=&p->streams[s].substream;
        for(int j=0;j<(s?capture:play);j++) {
            struct snd_pcm_substream *sub=audioroute_alloc(sizeof(*sub),true);
            struct snd_pcm_runtime *r=audioroute_alloc(sizeof(*r),true);
            struct snd_pcm_control *ctl=audioroute_alloc(sizeof(*ctl),true);
            if(!sub || !r || !ctl)return -ENOMEM;
            sub->pcm=p;sub->runtime=r;sub->stream=(int)s;sub->number=(unsigned)j;
            r->control=ctl;r->boundary=0x40000000u;*next=sub;next=&sub->next;
        }
    }
    c->pcm[dev]=p;*out=p;return 0;
}
void audioroute_set_ops(struct snd_pcm *p,int stream,const struct snd_pcm_ops *ops)
{
    if(!p || stream<0 || stream>1) {(void)fail(-EINVAL);return;}
    for(struct snd_pcm_substream *s=p->streams[stream].substream;s;s=s->next)s->ops=ops;
}
void audioroute_managed_buffer(struct snd_pcm *p,int type,struct device *dev,size_t min_bytes,size_t max_bytes)
{
    if(!p || dev!=p->card->dev || !max_bytes || min_bytes>max_bytes) {(void)fail(-EINVAL);return;}
    p->buffer_type=(unsigned)type;p->buffer_min=min_bytes;p->buffer_max=max_bytes;
    /* Native payloads are bound at stream open from already pinned leases;
     * unused internal ALSA endpoints do not allocate speculative DMA memory. */
}
int audioroute_pcm_malloc(struct snd_pcm_substream *s,size_t n)
{
    if(!s || !s->runtime || !s->runtime->dma_area || n!=s->runtime->dma_bytes || !s->runtime->dma_addr)return -EINVAL;
    return n<=s->pcm->buffer_max ? 0 : -EINVAL;
}
int audioroute_pcm_free(struct snd_pcm_substream *s)
{
    if(!s || !s->runtime)return -EINVAL;
    /* Detach metadata only. The native owner retains and releases the lease. */
    s->runtime->dma_area=0;s->runtime->dma_addr=0;s->runtime->dma_bytes=0;return 0;
}
int audioroute_register(struct snd_card *card)
{
    struct audioroute_context *c=audioroute_active;
    if(!c || card!=&c->card || !c->regions_owned || !c->interrupt)return -EINVAL;
    if(c->error)return c->error;
    if(!c->pcm[0])return -ENODEV;
    c->registered=true;return 0;
}
void audioroute_disconnect(struct snd_card *card)
{if(audioroute_active && card==&audioroute_active->card)audioroute_active->registered=false;}
void audioroute_period_elapsed(struct snd_pcm_substream *s)
{if(s && audioroute_active)audioroute_active->periods++;}
void audioroute_notify(struct snd_card *c,unsigned mask,const struct snd_ctl_elem_id *id)
{(void)mask;if(id && audioroute_active && c==&audioroute_active->card)audioroute_active->notifications++;}
int audioroute_constraint_integer(struct snd_pcm_runtime *r,unsigned param)
{return r && param==SNDRV_PCM_HW_PARAM_PERIODS ? 0 : -EINVAL;}
int audioroute_noresample(struct snd_pcm_runtime *r,unsigned hz)
{if(!r || !hz)return -EINVAL;r->hw.rate_min=r->hw.rate_max=hz;return 0;}
void audioroute_limit_rates(struct snd_pcm_runtime *r)
{
    /* Every native stream is configured at 48 kHz. Refuse a codec which did
     * not advertise that bit instead of silently inventing a valid rate. */
    if(!r || !(r->hw.rates&SNDRV_PCM_RATE_48000)) {(void)fail(-ENOTSUP);return;}
    r->hw.rate_min=r->hw.rate_max=48000;
}
int audioroute_msbits(struct snd_pcm_runtime *r,unsigned cond,unsigned width,unsigned bits)
{(void)cond;return r && bits && bits<=width ? 0 : -EINVAL;}
int audioroute_constraint_list(struct snd_pcm_runtime *r,unsigned cond,unsigned param,const struct snd_pcm_hw_constraint_list *l)
{
    (void)cond;if(!r || param!=SNDRV_PCM_HW_PARAM_CHANNELS || !l)return -EINVAL;
    for(unsigned i=0;i<l->count;i++)if(l->list[i]==2)return 0;
    return -ENOTSUP;
}
int audioroute_chmap(struct snd_pcm *p,int s,const void *maps,int channels,int mask,struct snd_pcm_chmap **out)
{
    (void)maps;(void)mask;
    if(!p || s<0 || s>1 || channels<2 || !out)return -EINVAL;
    *out=audioroute_alloc(sizeof(**out),true);return *out ? 0 : -ENOMEM;
}
struct snd_kcontrol *audioroute_control_new(const struct snd_kcontrol_new *n,void *data)
{
    if(!n || !n->name)return 0;
    struct snd_kcontrol *c=audioroute_alloc(sizeof(*c),true);if(!c)return 0;
    c->ops=n;c->count=n->count?n->count:1;c->private_data=data;c->private_value=n->private_value;
    c->id.iface=n->iface;c->id.index=n->index;c->id.device=n->device;c->vd[0].access=n->access;
    ksnprintf(c->id.name,sizeof(c->id.name),"%s",n->name);return c;
}
int audioroute_control_add(struct snd_card *card,struct snd_kcontrol *k)
{
    struct audioroute_context *c=audioroute_active;
    if(!k)return -ENOMEM;
    if(!c || card!=&c->card || c->controls>=AUDIOROUTE_CONTROLS)return -EINVAL;
    c->control[c->controls++]=k;return 0;
}
struct snd_kcontrol *audioroute_find_control(struct snd_card *card,const char *name)
{
    struct audioroute_context *c=audioroute_active;
    if(c && card==&c->card)for(unsigned i=0;i<c->controls;i++)
        if(!strcmp(c->control[i]->id.name,name))return c->control[i];
    return 0;
}
int audioroute_enum_info(struct snd_ctl_elem_info *i,unsigned count,unsigned items,const char *const *text)
{
    if(!i || !items || !text)return -EINVAL;
    i->type=3;i->count=count;i->value.enumerated.items=items;
    unsigned n=min(i->value.enumerated.item,items-1);
    ksnprintf(i->value.enumerated.name,sizeof(i->value.enumerated.name),"%s",text[n]);return 0;
}
struct resource *audioroute_request_region(struct device *d,unsigned long p,size_t n,const char *name)
{(void)d;(void)p;(void)n;(void)name;return 0;} /* no MPU lease supplied */
int audioroute_mpu_new(struct snd_card *c,int d,int h,unsigned long p,unsigned i,int irq,struct snd_rawmidi **out)
{(void)c;(void)d;(void)h;(void)p;(void)i;(void)irq;if(out)*out=0;return -ENOTSUP;}
irqreturn_t audioroute_mpu_interrupt(int irq,void *cookie) {(void)irq;(void)cookie;return IRQ_NONE;}
int audioroute_probe(struct audioroute_context *c,bool via)
{
    if(!c || (c->pci.class>>8)!=0x0401)return -ENODEV;
    int e=audioroute_bind(c);if(e)return e;
    if(via)audioroute_via_defaults();else audioroute_intel_defaults();
    const struct pci_driver *d=via ? audioroute_driver_via82xx_driver() : audioroute_driver_intel8x0_driver();
    const struct pci_device_id *id=d->id_table;
    for(;id->vendor;id++)if(id->vendor==c->pci.vendor && id->device==c->pci.device)return d->probe(&c->pci,id);
    return -ENODEV;
}
int audioroute_close(struct audioroute_context *c)
{
    if(!c || c!=audioroute_active)return -EINVAL;
    if(c->quarantine)return -EIO;
    if(c->touched && c->platform.quiesce(c->platform.cookie)) {c->quarantine=true;return -EIO;}
    unsigned failures=c->failures;
    if(c->card.private_free) {c->card.private_free(&c->card);c->card.private_free=0;}
    if(c->quarantine || c->failures!=failures) {c->quarantine=true;return -EIO;}
    if(c->touched && c->platform.restore(c->platform.cookie)) {c->quarantine=true;return -EIO;}
    for(unsigned i=0;i<c->dmas;i++)if(c->dma[i].buffer.area) {
        if(c->platform.dma_free(c->platform.cookie,&c->dma[i].buffer)) {c->quarantine=true;return -EIO;}
        memset(&c->dma[i],0,sizeof(c->dma[i]));
    }
    c->interrupt=0;c->irq_cookie=0;
    for(unsigned i=0;i<AUDIOROUTE_ALLOCS;i++)if(c->allocation[i])audioroute_free(c->allocation[i]);
    c->registered=false;c->card.private_data=0;c->dmas=0;c->controls=0;
    memset(c->pcm,0,sizeof(c->pcm));c->quarantine=false;audioroute_active=0;return 0;
}

/* Atomic-context polling: finite I/O-read budget; no fabricated completion,
 * no reset after timeout, and retained ownership on either failure. */
int audioroute_wait8(const volatile void *p,u8 mask,u8 wanted)
{
    for(unsigned n=0;n<10000;n++) {
        u32 v=audioroute_ioread(p,1);
        if(v==0xff || v==UINT32_MAX) {
            if(audioroute_active)audioroute_active->quarantine=true;
            return fail(-EIO);
        }
        if((v&mask)==wanted)return 0;
        __asm__ volatile("pause");
    }
    if(audioroute_active)audioroute_active->quarantine=true;
    return fail(-ETIMEDOUT);
}
