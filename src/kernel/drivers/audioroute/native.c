/* SPDX-License-Identifier: GPL-2.0-only
 * Registry/PMM binding for the complete v6.12 controllers. Each owner keeps
 * its leases through final IRQ drain and readback; failure retains the owner.
 */
#include "internal.h"
#include <ciuki/kpages.h>
#undef kmalloc
#undef kfree
#define NATIVE_DMAS 8u
#define NATIVE_CONFIGS 32u
struct native_dma {
    struct snd_dma_buffer buffer;
    struct mm_pin pin;
    int claim;
    gen_t generation;
    unsigned pages,stream;
    bool uncached;
};
struct audioroute_native {
    struct audioroute_context context;
    struct audio_dma_device *owner;
    struct native_dma dma[NATIVE_DMAS];
    struct { struct pci_dev *pci; unsigned offset,width; u32 value; } config[NATIVE_CONFIGS];
    struct pci_dev companion;
    struct pci_func companion_function;
    int companion_claim;
    gen_t companion_generation;
    struct {struct snd_ac97 *codec;u16 reg,value,mask;} codec_saved[128];
    unsigned codec_saves;
    u16 master_register,last_master;
    bool bind_hp,invert_eapd,mute_led;
    unsigned configs,opened,prepared,running,allocating_stream;
    bool via,stopped,payload_uncached;
};
/* Contexts outlive their device and IRQ membership. The headless Linux service
 * uses one active pointer; calls in thread context hold this global mutex.
 * IRQ dispatch saves/restores that pointer with IF clear and never sleeps. */
static struct kmutex native_lock;
static bool native_lock_ready;
static struct audioroute_native *native_owner[8];
static void enter(struct audioroute_native *n)
{
    kmutex_lock(&native_lock);
    audioroute_active=&n->context;
}
static void leave(void)
{
    audioroute_active=0;
    kmutex_unlock(&native_lock);
}
static bool lease(int h,gen_t generation,enum res_type type,u32 start,u32 end)
{
    if(h<0 || !registry_valid(h,generation))return false;
    const struct resource *r=registry_get((unsigned)h);
    return r && r->state==RS_ACTIVE && r->type==type && r->start<=start && r->end>=end;
}
static const char *owner_name(struct audioroute_native *n)
{return n->owner->playback_owner[0]?n->owner->playback_owner:n->owner->name;}
static bool owned(struct audioroute_native *n,enum res_type type,u32 start,u32 end)
{
    struct audio_dma_device *d=n->owner;
    for(unsigned i=0;i<8;i++)if(lease(d->claims[i],d->generations[i],type,start,end))return true;
    return false;
}
static const struct pci_func *function(struct audioroute_native *n,struct pci_dev *p)
{
    if(p==&n->context.pci)return &n->owner->pci;
    if(p==&n->companion && n->companion_claim>=0)return &n->companion_function;
    return 0;
}
static int identity(struct audioroute_native *n,const struct pci_func *p)
{
    struct audio_dma_device *d=n->owner;
    u32 id=audio_pci_read(&d->io,p,0),status=audio_pci_read(&d->io,p,4);
    if(id!=((u32)p->device<<16|p->vendor) || status==UINT32_MAX)return -ENODEV;
    if(!(status&(1u<<20)))return 0;
    u32 seen[2]={0,0};unsigned next=audio_pci_read(&d->io,p,0x34)&0xfc;
    for(unsigned count=0;next && count<48;count++) {
        if(next<0x40 || next>0xf8 || (seen[next/128]&(1u<<((next%128)/4))))return -EIO;
        seen[next/128]|=1u<<((next%128)/4);
        u32 cap=audio_pci_read(&d->io,p,next);
        if(cap==UINT32_MAX)return -ENODEV;
        if((cap&255)==1) {
            u32 pm=audio_pci_read(&d->io,p,next+4);
            if(pm==UINT32_MAX || (pm&3))return -ENODEV;
        }
        next=(cap>>8)&0xfc;
    }
    return next ? -EIO : 0;
}
static int regions(void *cookie)
{
    struct audioroute_native *n=cookie;
    if(!owned(n,RES_IRQ,n->owner->state.irq,n->owner->state.irq+1u))return -EACCES;
    for(unsigned i=0;i<6;i++)if(n->context.bar[i].bytes) {
        u32 base=(u32)n->context.bar[i].address;
        if(n->context.bar[i].memory || !owned(n,RES_PORT,base,base+n->context.bar[i].bytes))return -EACCES;
        u32 raw=audio_pci_read(&n->owner->io,&n->owner->pci,0x10+4*i);
        if(!(raw&1) || (raw&~3u)!=base)return -ENODEV;
    }
    return 0;
}
static int enable(void *cookie)
{
    struct audioroute_native *n=cookie;
    int e=identity(n,&n->owner->pci);
    if(!e)e=regions(n);
    return e;
}
static void *allocate(void *cookie,size_t bytes)
{(void)cookie;return (kmalloc)(bytes);}
static void release(void *cookie,void *ptr)
{(void)cookie;(kfree)(ptr);}
static u32 config_read(void *cookie,struct pci_dev *p,unsigned offset,unsigned width)
{
    struct audioroute_native *n=cookie;
    const struct pci_func *f=function(n,p);
    if(!f || (width!=1 && width!=2 && width!=4) || offset>256-width || (offset&(width-1)))return UINT32_MAX;
    u32 value=audio_pci_read(&n->owner->io,f,offset&~3u);
    return width==4 ? value : value>>((offset&3)*8)&(width==1 ? 255u : 65535u);
}
static int config_write(void *cookie,struct pci_dev *p,unsigned offset,u32 value,unsigned width)
{
    struct audioroute_native *n=cookie;const struct pci_func *f=function(n,p);
    if(!f || identity(n,f) || (width!=1 && width!=2 && width!=4) ||
       offset>256-width || (offset&(width-1)) ||
       !((offset==4 && width==2) || (offset>=0x40 && offset+width<=0x50)))return -EACCES;
    if(p==&n->companion && !lease(n->companion_claim,n->companion_generation,RES_PORT,
       n->companion_function.bar[0]&~255u,(n->companion_function.bar[0]&~255u)+256))return -EACCES;
    /* First-write snapshots use exact widths: never replay PCI Status W1C.
     * Overlapping accesses are refused, rather than restoring in wrong order. */
    unsigned i;
    for(i=0;i<n->configs;i++)if(n->config[i].pci==p) {
        unsigned a=n->config[i].offset,b=a+n->config[i].width;
        if(a==offset && n->config[i].width==width)break;
        if(offset<b && offset+width>a)return -EACCES;
    }
    if(i==n->configs) {
        if(i==NATIVE_CONFIGS)return -ENOMEM;
        u32 old=config_read(n,p,offset,width);
        if(old==(width==1 ? 255u : width==2 ? 65535u : UINT32_MAX))return -EIO;
        n->config[i].pci=p;n->config[i].offset=offset;n->config[i].width=width;n->config[i].value=old;n->configs++;
    }
    /* Account before posting, including failed readbacks. */
    n->context.touched=n->owner->touched=true;
    audio_pci_write(&n->owner->io,f,offset,value,width);
    u32 mask=width==1 ? 255u : width==2 ? 65535u : UINT32_MAX;
    u32 got=config_read(n,p,offset,width);
    /* VT8233 does not implement BME (Linux snd_via82xx_create). Decode and
     * every other command bit still require exact readback. */
    if(n->owner->kind==AUDIO_VIA8233 && p==&n->context.pci && offset==4 && width==2)mask&=~4u;
    return got!=65535 && !((got^value)&mask) ? 0 : -EIO;
}
static int master(void *cookie)
{
    struct audioroute_native *n=cookie;struct audio_dma_device *d=n->owner;
    int e=enable(n);if(e)return e;
    if(!d->phys || !d->pcm || !owned(n,RES_MMIO,d->phys,d->phys+d->dma_pages*PAGE_SIZE) ||
       (!mm_pin_valid || !mm_pin_valid(&d->playback_pins[0],d->playback_pins[0].generation)))return -EACCES;
    for(unsigned i=0;i<NATIVE_DMAS;i++)if(n->dma[i].buffer.area &&
        ((!mm_pin_valid || !mm_pin_valid(&n->dma[i].pin,n->dma[i].pin.generation)) || !lease(n->dma[i].claim,n->dma[i].generation,RES_MMIO,
         (u32)n->dma[i].buffer.addr,(u32)n->dma[i].buffer.addr+n->dma[i].pages*PAGE_SIZE)))return -EACCES;
    /* Intel has its BDL before this call. VIA builds BDLs lazily in hw_params;
     * the proved idle engines cannot fetch before their first START. */
    u32 cmd=config_read(n,&n->context.pci,4,2);
    return config_write(n,&n->context.pci,4,cmd|5u,2);
}
static bool dma_idle(int h,gen_t generation)
{
    for(unsigned j=0;j<8;j++)if(native_owner[j]) {
        struct audioroute_native *n=native_owner[j];
        if(n->companion_claim==h && n->companion_generation==generation)
            return n->stopped && !n->owner->irq_attached && !n->context.quarantine;
        for(unsigned i=0;i<NATIVE_DMAS;i++)if(n->dma[i].claim==h && n->dma[i].generation==generation)
            return (n->stopped || (n->dma[i].stream<2 && !(n->running&(1u<<n->dma[i].stream)))) && !n->context.quarantine;
    }
    return false;
}
static int free_dma(void *cookie,struct snd_dma_buffer *b)
{
    struct audioroute_native *n=cookie;
    for(unsigned i=0;i<NATIVE_DMAS;i++) {
        struct native_dma *a=&n->dma[i];
        if(!a->buffer.area || a->buffer.area!=b->area || a->buffer.addr!=b->addr)continue;
        if((!n->stopped && (a->stream>=2 || (n->running&(1u<<a->stream)))) || n->context.quarantine)return -EBUSY;
        if(a->uncached) {
            if(vmm_dma_uncached((u32)b->addr,a->pages,false))return -EIO;
            a->uncached=false;
        }
        if(a->pin.ticket) {
            if(!mm_unpin || mm_unpin(&a->pin,a->pin.generation))return -EIO;
            a->pin.ticket=0;
        }
        if(a->claim>=0) {
            const struct resource *r=registry_get((unsigned)a->claim);
            int e=r->state==RS_CLAIMED ? 0 : registry_quiesce(a->claim,a->generation,dma_idle);
            if(!e)e=registry_release(a->claim,a->generation);
            if(e)return e;
            a->claim=-1;
        }
        for(unsigned j=0;j<a->pages;j++) {mm_free((u32)b->addr+j*PAGE_SIZE,MM_DMA);audio.commitment_pages--;}
        memset(a,0,sizeof(*a));return 0;
    }
    return -EINVAL;
}
static int alloc_dma(void *cookie,int type,size_t bytes,struct snd_dma_buffer *b)
{
    struct audioroute_native *n=cookie;
    if(!bytes || bytes>16*PAGE_SIZE || (type!=SNDRV_DMA_TYPE_DEV && type!=SNDRV_DMA_TYPE_DEV_WC))return -EINVAL;
    struct native_dma *a=0;
    for(unsigned i=0;i<NATIVE_DMAS;i++)if(!n->dma[i].buffer.area) {a=&n->dma[i];break;}
    if(!a)return -ENOMEM;
    unsigned pages=(unsigned)(bytes+PAGE_SIZE-1)/PAGE_SIZE;
    u32 phys=pmm_alloc_dma_run(pages,1);if(!phys)return -ENOMEM;
    memset(a,0,sizeof(*a));a->claim=-1;a->pages=pages;a->stream=n->allocating_stream;
    a->buffer=(struct snd_dma_buffer){.area=P2V(phys),.addr=phys,.bytes=pages*PAGE_SIZE};
    mm_claim(phys,pages,MM_DMA);audio.commitment_pages+=pages;
    int e=0;
    a->claim=registry_claim(RES_MMIO,phys,phys+pages*PAGE_SIZE,owner_name(n),false);
    if(a->claim<0)e=a->claim;
    else {
        a->generation=registry_get((unsigned)a->claim)->generation;
        e=registry_activate(a->claim,a->generation);
    }
    if(!e) {
        a->pin=(struct mm_pin){.generation=a->generation,.first_pfn=phys/PAGE_SIZE,.pages=pages,
            .address_mask=UINT32_MAX,.alignment=8,.direction=MM_PIN_TO_DEVICE};
        e=mm_pin ? mm_pin(&a->pin) : -ENOTSUP;
    }
    if(!e && type==SNDRV_DMA_TYPE_DEV_WC) {
        e=vmm_dma_uncached(phys,pages,true);if(!e)a->uncached=true;
    }
    if(e) {
        /* This fresh allocation was never handed to hardware. Unwind only
         * this lease; running playback may still own other descriptor pages. */
        bool stopped=n->stopped;n->stopped=true;
        if(free_dma(n,&a->buffer))n->context.quarantine=true;
        n->stopped=stopped;return e;
    }
    memset(a->buffer.area,0,pages*PAGE_SIZE);*b=a->buffer;return 0;
}
static struct pci_dev *find_pci(void *cookie,unsigned vendor,unsigned device,struct pci_dev *from)
{
    struct audioroute_native *n=cookie;
    if(n->companion_claim>=0)return from ? 0 :
        vendor==n->companion.vendor && device==n->companion.device ? &n->companion : 0;
    if(from || !n->via)return 0;
    for(unsigned i=0;i<pci_count();i++) {
        const struct pci_func *p=pci_get(i);
        if(p->vendor!=vendor || p->device!=device)continue;
        /* The Award-BIOS quirk only borrows an idle MC97 on our own bridge.
         * Presence without an exclusive lease is an error, not absence. */
        u32 base=p->bar[0]&~255u;
        if(p->bus!=n->owner->pci.bus || p->dev!=n->owner->pci.dev || p->class_code!=7 || p->subclass!=3 ||
           (p->command&5) || (audio_pci_read(&n->owner->io,p,4)&5) ||
           audio_pci_read(&n->owner->io,p,0x10)!=p->bar[0] || !(p->bar[0]&1) || (p->bar[0]&254) || !base || base>0xff00 || identity(n,p)) {
            audioroute_error("unqualified VIA MC97 companion");return 0;
        }
        int h=registry_claim(RES_PORT,base,base+256,owner_name(n),false);
        if(h<0) {audioroute_error("unclaimed VIA MC97 companion");return 0;}
        n->companion_claim=h;n->companion_generation=registry_get((unsigned)h)->generation;
        n->companion_function=*p;
        n->companion=(struct pci_dev){.dev={.context=&n->context},.vendor=p->vendor,.device=p->device};
        if(registry_activate(h,n->companion_generation)) {audioroute_error("inactive VIA MC97 companion");return 0;}
        return &n->companion;
    }
    return 0;
}
static struct snd_pcm_substream *stream(struct audioroute_native *n,unsigned s)
{return n->context.pcm[0] ? n->context.pcm[0]->streams[s].substream : 0;}
static int stop_stream(struct audioroute_native *n,unsigned s)
{
    if(!(n->prepared&(1u<<s)))return 0;
    struct snd_pcm_substream *sub=stream(n,s);
    /* fx-irqstall: SUSPEND is the ALSA power-management command. VIA's is
     * TERMINATE without channel reset and gates nothing; intel8x0's latches
     * ichdev->suspended, which stops the IRQ acknowledgement, so that family
     * halts through the glue (same CR writes, no PM state). */
    int e=n->via ? sub->ops->trigger(sub,SNDRV_PCM_TRIGGER_SUSPEND) : audioroute_intel_halt(&n->context,s);
    if(!e)e=n->via ? audioroute_via_stopped(&n->context,s) : audioroute_intel_stopped(&n->context,s);
    return e;
}
static int quiesce(void *cookie)
{
    struct audioroute_native *n=cookie;
    int e=n->via ? audioroute_via_quiesce(&n->context) : audioroute_intel_quiesce(&n->context);
    if(!e) {n->stopped=true;n->running=0;}
    return e;
}
static u16 codec_mask(struct snd_ac97 *a,u16 reg)
{
    const struct ac97_codec_profile *p=ac97_codec_lookup(a->id);
    return reg==0x26?0xff00:reg==0x2a?0x000f:reg==2?p->master_mask:reg==0x18?p->pcm_mask:reg==4?p->headphone_mask:65535;
}
static int save_codec(void *cookie,struct snd_ac97 *a,u16 reg)
{
    struct audioroute_native *n=cookie;
    for(unsigned i=0;i<n->codec_saves;i++)if(n->codec_saved[i].codec==a && n->codec_saved[i].reg==reg)return 0;
    if(n->codec_saves==128)return -ENOMEM;
    u16 old=a->bus->ops->read(a,reg);if(old==65535)return -EIO;
    unsigned i=n->codec_saves++;
    n->codec_saved[i].codec=a;n->codec_saved[i].reg=reg;n->codec_saved[i].value=old;n->codec_saved[i].mask=codec_mask(a,reg);
    return 0;
}
static int restore_codec(struct audioroute_native *n)
{
    /* Vendor page selectors are first-write journal entries, hence restore
     * after their dependent registers. Power is always restored last. */
    for(unsigned pass=0;pass<2;pass++)for(unsigned i=n->codec_saves;i;i--) {
        unsigned j=i-1;u16 reg=n->codec_saved[j].reg;
        if((reg==0x26)!=(pass==1))continue;
        struct snd_ac97 *a=n->codec_saved[j].codec;
        a->bus->ops->write(a,reg,n->codec_saved[j].value);
        u16 got=a->bus->ops->read(a,reg);
        if(got==65535 || ((got^n->codec_saved[j].value)&n->codec_saved[j].mask))return -EIO;
    }
    return 0;
}
static int restore(void *cookie)
{
    struct audioroute_native *n=cookie;
    if(!n->stopped || n->owner->irq_attached)return -EBUSY;
    int codec_error=restore_codec(n);if(codec_error)return codec_error;
    /* Reverse first-write order. Restore command last, never restore BME. */
    for(unsigned i=n->configs;i;i--) {
        unsigned j=i-1;if(n->config[j].offset==4)continue;
        struct pci_dev *p=n->config[j].pci;const struct pci_func *f=function(n,p);
        if(!f || identity(n,f))return -ENODEV;
        audio_pci_write(&n->owner->io,f,n->config[j].offset,n->config[j].value,n->config[j].width);
        if(config_read(n,p,n->config[j].offset,n->config[j].width)!=n->config[j].value)return -EIO;
    }
    for(unsigned i=0;i<n->configs;i++)if(n->config[i].offset==4) {
        struct pci_dev *p=n->config[i].pci;const struct pci_func *f=function(n,p);
        u32 value=n->config[i].value&~4u;
        audio_pci_write(&n->owner->io,f,4,value,2);
        if(config_read(n,p,4,2)!=value)return -EIO;
    }
    if(n->companion_claim>=0) {
        const struct resource *r=registry_get((unsigned)n->companion_claim);
        int e=r->state==RS_CLAIMED ? 0 : registry_quiesce(n->companion_claim,n->companion_generation,dma_idle);
        if(!e)e=registry_release(n->companion_claim,n->companion_generation);
        if(e)return e;n->companion_claim=-1;
    }
    return 0;
}
static int quirk_update(struct snd_ac97 *a,u16 reg,u16 mask,u16 value)
{
    u16 old=snd_ac97_read(a,reg);if(old==65535)return -EIO;
    snd_ac97_write(a,reg,(old&~mask)|(value&mask));
    u16 got=snd_ac97_read(a,reg);
    return got==65535 || ((got^value)&mask) || audioroute_active->error ? -EIO : 0;
}
static int tune(void *cookie,struct snd_ac97 *a,int type)
{
    struct audioroute_native *n=cookie;
    /* Linux ac97_codec.c tuning, bound to native controls instead of ALSA
     * control names. Every physical write is journalled before publication. */
    switch(type) {
    case AC97_TUNE_NONE:return 0;
    case AC97_TUNE_HP_ONLY:n->bind_hp=true;return 0;
    case AC97_TUNE_SWAP_HP:
        if(!(a->caps&0x10))return -ENOTSUP;
        n->master_register=4;return 0;
    case AC97_TUNE_SWAP_SURROUND:
        if(!(a->ext_id&AC97_EI_SDAC))return -ENOTSUP;
        n->master_register=0x38;return 0;
    case AC97_TUNE_AD_SHARING:
        if((a->id&0xffffff00)!=0x41445300)return -EINVAL;
        return quirk_update(a,AC97_AD_SERIAL_CFG,0x0200,0x0200);
    case AC97_TUNE_ALC_JACK: {
        if((a->id&0xffffff00)!=0x414c4700)return -EINVAL;
        int e=quirk_update(a,0x7a,0x21,0x21);
        if(!e && a->id==0x414c4781)e=quirk_update(a,0x74,0x0800,0x0800);
        return e;
    }
    case AC97_TUNE_INV_EAPD:n->invert_eapd=true;return 0;
    case AC97_TUNE_HP_MUTE_LED:n->bind_hp=true; /* fall through */
        fallthrough;
    case AC97_TUNE_MUTE_LED:
        n->mute_led=true;n->last_master=0x8000;
        return quirk_update(a,0x26,0x8000,0x8000);
    default:return -ENOTSUP;
    }
}
static u16 mapped_register(struct audioroute_native *n,u16 reg)
{
    if(n->master_register) {
        if(reg==2)return n->master_register;
        if(reg==n->master_register)return 2;
    }
    return reg;
}
static int codec_read(struct audio_dma_device *d,u16 reg,u16 *value)
{
    struct audioroute_native *n=d->audioroute;
    if(!n || !value)return -EINVAL;
    enter(n);struct snd_ac97 *a=n->via ? audioroute_via_codec(&n->context) : audioroute_intel_codec(&n->context);
    int e=a ? 0 : -ENODEV;
    if(!e) {*value=snd_ac97_read(a,mapped_register(n,reg));
        if(*value==65535 || n->context.error)e=-EIO;
        else if(reg==0x26 && n->invert_eapd && d->codec.eapd!=0x8000)*value^=0x8000;}
    leave();return e;
}
static int codec_write(struct audio_dma_device *d,u16 reg,u16 value)
{
    struct audioroute_native *n=d->audioroute;if(!n)return -EINVAL;
    enter(n);struct snd_ac97 *a=n->via ? audioroute_via_codec(&n->context) : audioroute_intel_codec(&n->context);
    int e=a ? 0 : -ENODEV;
    if(!e) {
        u16 physical=mapped_register(n,reg),desired=value;
        if(reg==0x26) {
            if(n->invert_eapd && d->codec.eapd!=0x8000)desired^=0x8000; /* existing X31 policy is already physical */
            if(n->mute_led)desired=(desired&~0x8000u)|(n->last_master&0x8000u);
        }
        snd_ac97_write(a,physical,desired);u16 got=snd_ac97_read(a,physical);
        unsigned mask=codec_mask(a,physical);
        if(got==65535 || ((got^desired)&mask) || n->context.error)e=-EIO;
        if(!e && reg==2) {
            n->last_master=value;
            if(n->bind_hp) {
                snd_ac97_write(a,4,value);got=snd_ac97_read(a,4);
                if(got==65535 || ((got^value)&codec_mask(a,4)))e=-EIO;
            }
            if(!e && n->mute_led)e=quirk_update(a,0x26,0x8000,value&0x8000);
        }
    }
    leave();return e;
}
static int prepare_stream(struct audio_dma_device *d,unsigned s)
{
    struct audioroute_native *n=d->audioroute;if(!n)return -ENODEV;
    enter(n);struct snd_pcm_substream *sub=stream(n,s);int e=0;
    if(!sub || !sub->ops)e=-ENODEV;
    if(!e && !(n->opened&(1u<<s))) {e=sub->ops->open(sub);if(!e)n->opened|=1u<<s;}
    u32 phys=s?d->capture.phys:d->phys;
    if(!e && (!phys || (s && (!mm_pin_valid || !mm_pin_valid(&d->capture.pin,d->capture.pin.generation)))))e=-EACCES;
    if(!e) {
        struct snd_pcm_runtime *r=sub->runtime;
        if((n->prepared&(1u<<s)) && r->dma_addr!=phys)e=-EBUSY;
        else {
            r->format=SNDRV_PCM_FORMAT_S16_LE;r->channels=2;r->rate=48000;r->sample_bits=16;
            r->buffer_size=AUDIO_HW_SLOTS*AUDIO_QUANTUM;r->period_size=AUDIO_QUANTUM;r->periods=AUDIO_HW_SLOTS;
            r->dma_area=(u8 *)(s?d->capture.pcm:d->pcm);r->dma_addr=phys;r->dma_bytes=AUDIO_HW_BYTES;
            struct snd_pcm_hw_params hp={48000,AUDIO_QUANTUM*4,AUDIO_HW_SLOTS,AUDIO_HW_BYTES,2};
            n->allocating_stream=s;
            e=sub->ops->hw_params(sub,&hp);
            n->allocating_stream=2;
            if(!e)e=sub->ops->prepare(sub);
            if(!e)n->prepared|=1u<<s;
        }
    }
    if(!e && n->context.error)e=n->context.error;
    leave();return e;
}
static int start_stream(struct audio_dma_device *d,unsigned s)
{
    int e=prepare_stream(d,s);if(e)return e;
    struct audioroute_native *n=d->audioroute;enter(n);
    /* Clear stopped before a posted START, even if the callback fails. */
    n->stopped=false;n->running|=1u<<s;e=stream(n,s)->ops->trigger(stream(n,s),SNDRV_PCM_TRIGGER_START);
    if(!e && n->context.error)e=n->context.error;leave();return e;
}
static void quarantine(struct audioroute_native *n)
{
    n->context.quarantine=true;n->owner->state.quarantine=true;
    for(unsigned i=0;i<NATIVE_DMAS;i++)if(n->dma[i].buffer.area &&
        registry_valid(n->dma[i].claim,n->dma[i].generation))
        registry_quarantine(n->dma[i].claim,n->dma[i].generation);
    if(registry_valid(n->companion_claim,n->companion_generation))
        registry_quarantine(n->companion_claim,n->companion_generation);
}
static int halt_stream(struct audio_dma_device *d,unsigned s)
{
    struct audioroute_native *n=d->audioroute;if(!n)return 0;
    enter(n);int e=stop_stream(n,s);
    if(!e)n->running&=~(1u<<s);
    if(!e && (n->opened&(1u<<s))) {
        struct snd_pcm_substream *sub=stream(n,s);
        /* The halt does not reset before proof. Now STOP/reset is safe. */
        e=sub->ops->trigger(sub,SNDRV_PCM_TRIGGER_STOP);
        if(!e && s) {e=sub->ops->hw_free(sub);if(!e)e=sub->ops->close(sub);if(!e)n->opened&=~2u;}
        if(!e)n->prepared&=~(1u<<s);
    }
    if(!e && n->context.quarantine)e=-EIO;
    if(e)quarantine(n);
    leave();return e;
}
static int position(struct audio_dma_device *d,unsigned s,unsigned *frame)
{
    struct audioroute_native *n=d->audioroute;if(!n || !(n->prepared&(1u<<s)))return -EIO;
    u32 flags=irq_save();struct audioroute_context *previous=audioroute_active;audioroute_active=&n->context;
    int e=n->via?audioroute_via_position(&n->context,s,frame):audioroute_intel_position(&n->context,s,frame);
    audioroute_active=previous;irq_restore(flags);return e;
}
static int start(struct audio_dma_device *d,bool proof) {(void)proof;return start_stream(d,0);}
static int halt(struct audio_dma_device *d) {int e=halt_stream(d,0);if(!e)d->state.running=false;return e;}
static int cursor(struct audio_dma_device *d,unsigned *p) {return position(d,0,p);}
static int input_start(struct audio_dma_device *d) {return start_stream(d,1);}
static int input_halt(struct audio_dma_device *d) {return halt_stream(d,1);}
static int input_cursor(struct audio_dma_device *d,unsigned *p) {return position(d,1,p);}
static int mute(struct audio_dma_device *d,bool value) {return audio_dma_codec_mute(d,value,codec_write);}
static void inhibit(struct audio_dma_device *d)
{
    struct audioroute_native *n=d->audioroute;if(!n)return;
    u32 flags=irq_save();struct audioroute_context *previous=audioroute_active;audioroute_active=&n->context;
    if(n->via)audioroute_via_inhibit(&n->context);else audioroute_intel_inhibit(&n->context);
    audioroute_active=previous;irq_restore(flags);
}
static bool ack(struct audio_dma_device *d)
{
    struct audioroute_native *n=d->audioroute;if(!n || !n->context.interrupt)return false;
    u32 flags=irq_save();struct audioroute_context *previous=audioroute_active;audioroute_active=&n->context;
    bool valid=true;
    if(n->via) {
        unsigned count=d->kind==AUDIO_VIA686?3:8;
        for(unsigned i=0;i<count;i++)if(i!=5 && audio_hw_read(d,i*16,1)==255)valid=false;
    } else {
        unsigned offset=d->pci.vendor==0x10b9?0x18:0x30;
        if(audio_hw_read(d,offset,4)==UINT32_MAX)valid=false;
    }
    bool handled=valid && n->context.interrupt(d->state.irq,n->context.irq_cookie)==IRQ_HANDLED;
    audioroute_active=previous;irq_restore(flags);return handled;
}
int audioroute_native_release(struct audio_dma_device *d)
{
    struct audioroute_native *n=d->audioroute;if(!n)return 0;
    if(d->state.quarantine || n->context.quarantine) {quarantine(n);return -EIO;}
    if(d->irq_attached)return -EBUSY;
    enter(n);int e=n->context.touched ? quiesce(n) : 0;
    if(e)d->reason="audioroute_stop_unproved";
    for(unsigned s=0;!e && s<2;s++)if(n->opened&(1u<<s)) {
        struct snd_pcm_substream *sub=stream(n,s);
        e=sub->ops->hw_free(sub);if(!e)e=sub->ops->close(sub);
        if(!e)n->opened&=~(1u<<s);
    }
    if(!e) {e=audioroute_close(&n->context);if(e)d->reason="audioroute_context_release";}
    if(!e && n->payload_uncached) {
        e=vmm_dma_uncached(d->phys,d->dma_pages,false);if(!e)n->payload_uncached=false;
    }
    if(e)quarantine(n);
    leave();
    if(!e) {
        for(unsigned i=0;i<8;i++)if(native_owner[i]==n)native_owner[i]=0;
        d->audioroute=0;kpages_free(n,sizeof(*n));
    }
    return e;
}
/* fx-vmac97: how far the whole-source probe got, from the state the compat
 * services keep (Linux v6.12 __snd_intel8x0_probe/__snd_via82xx_probe order:
 * card, snd_intel8x0_init/snd_via82xx_create (PCI enable, regions, BME,
 * chip_init, request_irq), mixer, pcm, snd_card_register). */
static const char *probe_milestone(struct audioroute_native *n)
{
    struct audioroute_context *c=&n->context;
    if(!c->pci.dev.context)return "bind";
    if(!c->card.private_data)return "card";
    if(!c->enabled)return "pci_enable";
    if(!c->interrupt)return "controller";
    if(!(n->via ? audioroute_via_codec(c) : audioroute_intel_codec(c)))return "codec";
    if(!c->pcm[0])return "pcm";
    return c->registered ? "after_register" : "register";
}
/* One record before the [audio] summary, whose reason stays
 * audioroute_probe_failed: the failing step, its detail, the first upstream
 * dev_err text and the controller state read through the owned window.
 * Bounded by klog's 256-byte line. */
static void probe_record(struct audioroute_native *n,const char *step,const char *detail,int e)
{
    struct audio_dma_device *d=n->owner;struct audioroute_context *c=&n->context;
    const char *text=c->failure?c->failure:"";
    /* audioroute_error keeps only the dev_err format: cut it before its first
     * conversion so no literal "%x" reaches the serial. */
    int length=0;while(length<48 && text[length] && text[length]!='\n' && text[length]!='%')length++;
    while(length && (text[length-1]==' ' || text[length-1]=='[' || text[length-1]=='(' || text[length-1]=='=' ||
                     text[length-1]==':'))length--;
    char state[96]="";
    if(c->regions_owned && n->via) {
        ksnprintf(state,sizeof(state)," sgd=%02x,%02x,%02x",audio_hw_read(d,0,1)&255,
            audio_hw_read(d,0x10,1)&255,audio_hw_read(d,0x20,1)&255);
    } else if(c->regions_owned) {
        bool ali=d->pci.vendor==0x10b9;
        unsigned first=ali?0x40:0,sr=ali?6:d->pci.vendor==0x1039?8:6,width=ali?1:2,mask=ali?255:65535;
        ksnprintf(state,sizeof(state)," %s=%08x %s=%08x cr=%02x,%02x,%02x sr=%04x,%04x,%04x",
            ali?"scr":"cnt",audio_hw_read(d,ali?0:0x2c,4),ali?"isr":"sta",audio_hw_read(d,ali?0x18:0x30,4),
            audio_hw_read(d,first+11,1)&255,audio_hw_read(d,first+0x1b,1)&255,audio_hw_read(d,first+0x2b,1)&255,
            audio_hw_read(d,first+sr,width)&mask,audio_hw_read(d,first+0x10+sr,width)&mask,
            audio_hw_read(d,first+0x20+sr,width)&mask);
    }
    klog("[audio] audioroute probe failed controller=%04x:%04x step=%s detail=%s error=%d upstream=\"%.*s\"%s",
        d->pci.vendor,d->pci.device,step,detail&&detail[0]?detail:"-",e,length,text,state);
}
/* Production primary/auxiliary selection calls this only after the backend
 * has claimed its BARs, IRQ and payload, and pinned the payload lease. */
static int prepare(struct audio_dma_device *d)
{
    if(d->audioroute)return -EBUSY; /* resume must release/rebuild after IRQ drain */
    if(!native_lock_ready) {kmutex_init(&native_lock);native_lock_ready=true;}
    unsigned slot=0;while(slot<8 && native_owner[slot])slot++;
    if(slot==8)return -EBUSY;
    struct audioroute_native *n=kpages_alloc(sizeof(*n));if(!n)return -ENOMEM;
    memset(n,0,sizeof(*n));n->owner=d;n->via=d->kind==AUDIO_VIA686 || d->kind==AUDIO_VIA8233;
    n->companion_claim=-1;n->stopped=true;n->allocating_stream=2;
    d->audioroute=n;native_owner[slot]=n;
    struct audioroute_context *c=&n->context;
    c->io=d->io;c->irq_owned=owned(n,RES_IRQ,d->state.irq,d->state.irq+1u);
    c->pci=(struct pci_dev){.irq=d->state.irq,.vendor=d->pci.vendor,.device=d->pci.device,
        .subsystem_vendor=d->pci.sub_vendor,.subsystem_device=d->pci.sub_device,.revision=d->pci.revision,
        .class=(u32)d->pci.class_code<<16|(u32)d->pci.subclass<<8|d->pci.prog_if};
    if(n->via || d->pci.vendor==0x10b9) {c->bar[0].address=d->base;c->bar[0].bytes=d->bytes;}
    else {
        c->bar[0].address=d->audioroute_nam;c->bar[0].bytes=d->audioroute_nam_bytes;
        c->bar[1].address=d->base;c->bar[1].bytes=d->bytes;
    }
    c->platform=(struct audioroute_platform){.cookie=n,.alloc=allocate,.free=release,.enable=enable,.regions=regions,
        .master=master,.find_pci=find_pci,.config_read=config_read,.config_write=config_write,
        .dma_alloc=alloc_dma,.dma_free=free_dma,.quiesce=quiesce,.restore=restore,.codec_save=save_codec,.tune=tune};
    d->voice_restore=audioroute_native_release;
    enter(n);audioroute_active=0;
    const char *step="enable",*detail=0;
    int e=enable(n);
    if(!e) {c->regions_owned=true;step="admit";}
    if(!e && n->via) {
        if(!audio_pci_routed(&d->io,&d->pci)) {e=-ENODEV;detail="admit_route";}
        for(unsigned i=0;!e && i<pci_count();i++) {
            const struct pci_func *peer=pci_get(i);
            if(peer->vendor==d->pci.vendor && peer->class_code==7 && peer->subclass==3 && (peer->command&5)) {
                e=-EBUSY;detail="admit_mc97_peer";
            }
        }
        if(!(d->command&1)) {e=-ENODEV;detail="admit_decode_off";}
        unsigned count=d->kind==AUDIO_VIA686?3:8;
        for(unsigned i=0;!e && i<count;i++)if(i!=5) {
            u32 status=audio_hw_read(d,i*16,1);
            if(status==255 || (status&0x80)) {e=-EBUSY;detail=status==255?"admit_engine_unreadable":"admit_engine_active";}
        }
    } else if(!e) {
        const char *previous=d->reason;
        d->reason=0;e=ac97_platform_admit(d);if(e)detail=d->reason;
        d->reason=previous;
    }
    if(!e) {step="pci_command";e=config_write(n,&c->pci,4,(d->command|1u)&~4u,2);}
    /* fx-vmac97: Linux v6.12 snd_intel8x0_chip_init's CR=0/RR channel reset,
     * with BME still off, then the halted proof, before the probe sets BME. */
    if(!e && !n->via) {
        struct audioroute_reset reset;
        step="channel_reset";audioroute_active=c;e=audioroute_intel_reset(c,&reset);audioroute_active=0;
        if(!reset.unhalted && !e) {} /* nothing written: no record */
        else if(!e)klog("[audio] audioroute channel_reset controller=%04x:%04x channels=%u unhalted=%02x result=halted",
            d->pci.vendor,d->pci.device,reset.channels,reset.unhalted);
        else klog("[audio] audioroute channel_reset controller=%04x:%04x channels=%u unhalted=%02x result=failed error=%d port=%02x cr=%02x sr=%04x",
            d->pci.vendor,d->pci.device,reset.channels,reset.unhalted,e,reset.port,reset.cr&255,reset.sr&65535);
        if(e)detail=e==-EBUSY?"engine_not_halted":e==-ETIMEDOUT?"reset_pending":e==-EIO?"engine_unreadable":"reset_access";
    }
    if(!e && d->pci.vendor==0x8086 && d->pci.device==0x7195) {
        step="uncached";e=vmm_dma_uncached(d->phys,d->dma_pages,true);if(!e)n->payload_uncached=true;
    }
    if(!e) {step="probe";e=audioroute_probe(c,n->via);if(e)detail=probe_milestone(n);}
    if(e)probe_record(n,step,detail,e);
    leave();
    if(e) {d->reason="audioroute_probe_failed";return e;}
    d->voice_codec_read=codec_read;d->voice_codec_write=codec_write;
    e=audio_dma_codec_prepare(d,codec_read,codec_write);
    if(!e)e=prepare_stream(d,0);
    if(e && !d->reason)d->reason="audioroute_pcm_prepare_failed";
    if(!e) {
        static const struct audio_capture_ops input={input_start,input_halt,input_cursor,0};
        d->capture_ops=&input;d->state.rate=48000;
    }
    return e;
}
const struct audio_dma_ops audioroute_native_ops={prepare,start,halt,cursor,mute,ack,inhibit};

bool audioroute_native_match(const struct pci_func *p,enum audio_backend_kind *kind)
{
    if(p->class_code!=4 || p->subclass!=1)return false;
    if(via82xx_match(p,kind))return true;
    const struct pci_device_id *id=audioroute_driver_intel8x0_driver()->id_table;
    for(;id->vendor;id++)if(id->vendor==p->vendor && id->device==p->device) {*kind=AUDIO_ICH;return true;}
    return false;
}
int audioroute_native_resources(struct audio_dma_device *d)
{
    int e=0;
    if(d->kind==AUDIO_ICH)e=ac97_platform_resources(d);
    else {
        u32 raw=d->pci.bar[0],base=raw&~255u;
        if((d->pci.header_type&0x7f) || !(raw&1) || (raw&254) || !base || base>0xff00)e=-ENODEV;
        else {d->base=(u16)base;d->bytes=256;}
    }
    if(e) {d->reason="invalid_bars";return e;}
    if(!(d->command&1) && ((d->command&4) || d->kind!=AUDIO_ICH)) {
        d->reason="firmware_state_unreadable";return -ENODEV;
    }
    /* The Intel-specific D30 proof is done under the claimed BARs in prepare.
     * All other routes use the existing shared $PIR proof before allocation. */
    if((d->kind!=AUDIO_ICH || d->pci.vendor!=0x8086 || d->pci.device==0x7195) && !audio_pci_routed(&d->io,&d->pci)) {
        d->reason="routing_unqualified";return -ENODEV;
    }
    return 0;
}
