/* SPDX-License-Identifier: GPL-2.0-only
 * Private Linux services. Thread entry is serialized by native.c; IRQs never
 * allocate. Port lookup uses the owning BAR, independently of allocator scope. */
#include "internal.h"
#include <ciuki/timing.h>
struct emu_linux_context emu_linux_contexts[3];
struct emu_linux_context *emu_linux_active;
const struct snd_pcm_chmap_elem snd_pcm_std_chmaps[]={{0,{0}}};

struct emu_linux_context *emu_linux_context(struct audio_dma_device *d)
{
    for(unsigned i=0;i<ARRAY_SIZE(emu_linux_contexts);i++)
        if(emu_linux_contexts[i].owner==d)return &emu_linux_contexts[i];
    return NULL;
}
void emu_linux_log(const char *fmt,...) {(void)fmt;}
void emu_linux_error(const char *fmt,...)
{(void)fmt;if(emu_linux_active && !emu_linux_active->error)emu_linux_active->error=-EIO;}
bool emu_linux_bug(bool bad)
{if(bad)emu_linux_error("upstream assertion");return bad;}
unsigned long emu_linux_ticks(void)
{struct audio_dma_device *d=emu_linux_active?emu_linux_active->owner:NULL;return d?(unsigned long)d->io.now(d->io.cookie):0;}
void emu_linux_delay(unsigned us)
{
    struct audio_dma_device *d=emu_linux_active?emu_linux_active->owner:NULL;
    if(!d)return;
#ifdef CIUKI_EMU_HOST
    d->io.sleep(d->io.cookie,(us+999)/1000);
#else
    if(kwork_current && kwork_current() && (read_eflags()&0x200)) {
        uint64_t cycles=ktime_cycles();
        if(cycles-emu_linux_active->work_yield_at>=g_tsc_per_ms) {
            kwork_yield();emu_linux_active->work_yield_at=ktime_cycles();
        }
    }
    /* Upstream polls codec/SPI under spinlocks: never schedule with IF clear. */
    if(us>=1000 && (read_eflags()&0x200)) {
        /* Millisecond upstream waits occur in thread context only. */
        d->io.sleep(d->io.cookie,(us+999)/1000);return;
    }
    uint64_t start=ktime_cycles(),cycles=(g_tsc_per_ms*us+999)/1000;
    for(unsigned bound=0;bound<1000000;bound++) {
        if(ktime_cycles()-start>=cycles)return;
        __asm__ volatile("pause");
    }
    emu_linux_active->error=-ETIMEDOUT;
#endif
}
static struct emu_linux_context *port_context(unsigned long port,unsigned width)
{
    for(unsigned i=0;i<ARRAY_SIZE(emu_linux_contexts);i++) {
        struct audio_dma_device *d=emu_linux_contexts[i].owner;
        if(d && width && width<=d->bytes && port>=d->base &&
           port-d->base<=d->bytes-width && !(port&(width-1)))return &emu_linux_contexts[i];
    }
    emu_linux_error("unowned port");return NULL;
}
u32 emu_linux_port_in(unsigned long port,unsigned width)
{
    struct emu_linux_context *c=port_context(port,width);
    if(c && c->in_irq && (port-c->owner->base==8 || port-c->owner->base==0x28) && ++c->irq_reads>64) {
        c->error=-EIO;return 0; /* bound upstream P16V's status loop */
    }
    return c?c->owner->io.read(c->owner->io.cookie,(u16)port,width):width==1?255:width==2?65535:UINT32_MAX;
}
void emu_linux_port_out(unsigned long port,u32 value,unsigned width)
{
    struct emu_linux_context *c=port_context(port,width);
    if(c) {
        unsigned off=(unsigned)(port-c->owner->base);
        if(off==0)c->ptr_shadow=value;
        /* The backend registers its IRQ chain after silent DMA proof. Keep
         * every interrupt source disabled until that ownership exists. */
        if(c->suppress_irq && (off==0x0c || off==0x2c))value=0;
        if(c->suppress_irq && !c->is_x && off==4) {
            unsigned reg=c->ptr_shadow>>16;
            if(reg==0x58 || reg==0x59 || reg==0x66 || reg==0x67)value=0;
        }
        if(off==4 && c->dsp_loading) {
            unsigned base=c->owner->kind==AUDIO_EMU10K1?0x400:0x600;
            unsigned reg=c->ptr_shadow>>16,words=c->owner->kind==AUDIO_EMU10K1?1024:2048;
            if(reg>=base && reg-base<words && !(c->ptr_shadow&63)) {
                c->dsp_expected[reg-base]=value;c->dsp_writes++;
            }
        }
        c->owner->io.write(c->owner->io.cookie,(u16)port,value,width);
    }
}
unsigned long emu_linux_resource(struct pci_dev *p,unsigned bar)
{return bar==0?p->dev.context->owner->base:0;}
void emu_linux_config_dword(struct pci_dev *p,unsigned off,u32 *v)
{struct audio_dma_device *d=p->dev.context->owner;*v=audio_pci_read(&d->io,&d->pci,off);}
void emu_linux_config_word(struct pci_dev *p,unsigned off,u16 *v)
{u32 data;emu_linux_config_dword(p,off,&data);*v=(u16)(data>>((off&3)*8));}
void emu_linux_config_write_dword(struct pci_dev *p,unsigned off,u32 v)
{(void)p;(void)off;(void)v;emu_linux_error("unexpected PCI write");}
void emu_linux_config_write_word(struct pci_dev *p,unsigned off,u16 v)
{(void)p;(void)off;(void)v;emu_linux_error("unexpected PCI write");}
void emu_linux_master(struct pci_dev *p)
{
    struct audio_dma_device *d=p->dev.context->owner;
    audio_pci_write(&d->io,&d->pci,4,d->command|5,2);
    if((audio_pci_read(&d->io,&d->pci,4)&0xffff)!=(d->command|5u))p->dev.context->error=-EIO;
}
int emu_linux_dma_mask(struct device *d,u64 mask)
{
    u64 expected=d->context->owner->pci.device==2?0x7fffffffull:
                 d->context->owner->pci.device==6?0x0fffffffull:0xffffffffull;
    return mask==expected?0:-EIO;
}
static void *alloc_record(size_t n,bool zero,bool dma)
{
    struct emu_linux_context *c=emu_linux_active;
    if(!c || !n || n>1024*1024 || c->allocation_count>=1024)return NULL;
    struct emu_linux_allocation *a=(kmalloc)(sizeof(*a));if(!a)return NULL;
    memset(a,0,sizeof(*a));a->dma=dma;a->claim=-1;
    a->pages=dma || n>KHEAP_MAX_REQUEST?PAGE_ALIGN_UP(n)/PAGE_SIZE:0;
    a->phys=a->pages?pmm_alloc_contig(a->pages):0;
    a->ptr=a->pages?(a->phys?P2V(a->phys):NULL):(kmalloc)(n);
    if(!a->ptr){(kfree)(a);return NULL;}
    if(a->pages){mm_claim(a->phys,a->pages,dma?MM_DMA:MM_KERNEL);audio.commitment_pages+=a->pages;}
    if(dma) {
        uint32_t mask=c->owner->pci.device==2?0x7fffffffu:c->is_x?0x0fffffffu:UINT32_MAX;
        int e=a->phys>mask-(a->pages*PAGE_SIZE-1)?-ENOMEM:0;
        if(!e) {
            a->claim=registry_claim(RES_MMIO,a->phys,a->phys+a->pages*PAGE_SIZE,
                c->owner->playback_owner[0]?c->owner->playback_owner:c->owner->name,false);
            if(a->claim<0)e=a->claim;
            else {
                a->claim_generation=registry_get((unsigned)a->claim)->generation;
                e=registry_activate(a->claim,a->claim_generation);
            }
        }
        if(!e && mm_pin) {
            a->pin=(struct mm_pin){.generation=c->owner->generations[1],.first_pfn=a->phys/PAGE_SIZE,
                .pages=a->pages,.address_mask=mask,.alignment=PAGE_SIZE,.direction=MM_PIN_BIDIRECTIONAL};
            e=mm_pin(&a->pin);
        }
        if(e) {
            if(a->claim>=0) {
                /* A failed lease/pin has never been given to hardware. Retain
                 * it for the common proved cleanup, including failed activate. */
                a->next=c->allocations;c->allocations=a;c->allocation_count++;
            } else {
                for(unsigned j=0;j<a->pages;j++){mm_free(a->phys+j*PAGE_SIZE,MM_DMA);audio.commitment_pages--;}
                (kfree)(a);
            }
            return NULL;
        }
    }
    if(zero)memset(a->ptr,0,n);
    a->next=c->allocations;c->allocations=a;c->allocation_count++;
    return a->ptr;
}
void *emu_linux_alloc(size_t n,bool zero) {return alloc_record(n,zero,false);}
void *emu_linux_array(size_t n,size_t s,bool zero)
{return s && n<=SIZE_MAX/s?emu_linux_alloc(n*s,zero):NULL;}
void *emu_linux_memdup(const void *p,size_t n)
{void *d=emu_linux_alloc(n,false);if(d)memcpy(d,p,n);return d;}
char *emu_linux_strdup(const char *p) {return emu_linux_memdup(p,strlen(p)+1);}
static bool dma_idle(int h,gen_t generation)
{
    for(unsigned i=0;i<ARRAY_SIZE(emu_linux_contexts);i++)
        for(struct emu_linux_allocation *a=emu_linux_contexts[i].allocations;a;a=a->next)
            if(a->claim==h && a->claim_generation==generation)return emu_linux_contexts[i].quiesced;
    return false;
}
void emu_linux_free(void *p)
{
    if(!p)return;
    for(unsigned i=0;i<ARRAY_SIZE(emu_linux_contexts);i++) {
        struct emu_linux_context *c=&emu_linux_contexts[i];
        struct emu_linux_allocation **link=&c->allocations;
        for(;*link;link=&(*link)->next)if((*link)->ptr==p) {
            struct emu_linux_allocation *a=*link;
            if(c->defer_free)return;
            if(a->dma && !c->quiesced){c->error=-EIO;return;}
            if(a->pin.ticket && mm_unpin && mm_unpin(&a->pin,a->pin.generation)){c->error=-EIO;return;}
            a->pin.ticket=0;
            if(a->claim>=0) {
                const struct resource *r=registry_get((unsigned)a->claim);
                if((r->state==RS_ACTIVE && registry_quiesce(a->claim,a->claim_generation,dma_idle)) ||
                   registry_release(a->claim,a->claim_generation)){c->error=-EIO;return;}
            }
            *link=a->next;c->allocation_count--;
            if(a->pages)for(unsigned j=0;j<a->pages;j++){mm_free(a->phys+j*PAGE_SIZE,a->dma?MM_DMA:MM_KERNEL);audio.commitment_pages--;}
            else (kfree)(a->ptr);
            (kfree)(a);return;
        }
    }
    emu_linux_error("unknown allocation");
}
int emu_linux_dma_alloc(int type,struct device *dev,size_t n,struct snd_dma_buffer *b)
{
    if(!dev || dev->context!=emu_linux_active)return -EINVAL;
    void *p=alloc_record(n,true,true);if(!p)return -ENOMEM;
    struct emu_linux_allocation *a=emu_linux_active->allocations;
    *b=(struct snd_dma_buffer){.dev={type,dev},.area=p,.addr=a->phys,.bytes=n};return 0;
}
void emu_linux_dma_free(struct snd_dma_buffer *b)
{
    if(!b || !b->area)return;
    /* A sample's upstream free unmaps it, but cached reads may still be in
     * flight. Retire its pages into the context until the global stop proof.
     * Reallocation stays bounded by allocation_count, never reuses a live pin. */
    if(emu_linux_active && !emu_linux_active->quiesced) {
        for(struct emu_linux_allocation *a=emu_linux_active->allocations;a;a=a->next)
            if(a->ptr==b->area && a->dma) {memset(b,0,sizeof(*b));return;}
        emu_linux_error("unknown DMA allocation");return;
    }
    emu_linux_free(b->area);
    if(!emu_linux_active->error)memset(b,0,sizeof(*b));
}
struct snd_dma_buffer *emu_linux_devm_dma(struct device *dev,int type,size_t n)
{
    struct snd_dma_buffer *b=emu_linux_alloc(sizeof(*b),true);
    if(!b || emu_linux_dma_alloc(type,dev,n,b))return NULL;return b;
}
int emu_linux_irq(struct device *dev,unsigned irq,irqreturn_t (*fn)(int,void *),unsigned flags,const char *name,void *data)
{
    (void)flags;(void)name;
    if(irq!=dev->context->owner->state.irq)return -EINVAL;
    dev->context->interrupt=fn;dev->context->irq_cookie=data;return 0;
}
struct snd_card *emu_linux_card(struct device *d) {return &d->context->card;}
int emu_linux_card_new(struct device *d,int index,const char *id,void *module,size_t n,struct snd_card **out)
{
    (void)index;(void)id;(void)module;
    d->context->card.private_data=emu_linux_alloc(n,true);
    if(!d->context->card.private_data)return -ENOMEM;
    *out=&d->context->card;return 0;
}
int emu_linux_pcm_new(struct snd_card *card,const char *name,int dev,int play,int capture,struct snd_pcm **out)
{
    if(dev<0 || dev>=8 || play>32 || capture>1)return -EINVAL;
    struct snd_pcm *p=emu_linux_alloc(sizeof(*p),true);if(!p)return -ENOMEM;
    p->card=card;p->private_data=card->private_data;p->device=dev;strscpy(p->name,name,sizeof(p->name));
    for(unsigned s=0;s<2;s++) {
        struct snd_pcm_substream **link=&p->streams[s].substream;
        unsigned count=s?(unsigned)capture:(unsigned)play;
        for(unsigned i=0;i<count;i++) {
            struct snd_pcm_substream *sub=emu_linux_alloc(sizeof(*sub),true);
            struct snd_pcm_runtime *r=emu_linux_alloc(sizeof(*r),true);
            struct snd_pcm_control *ctl=emu_linux_alloc(sizeof(*ctl),true);
            if(!sub || !r || !ctl)return -ENOMEM;
            *sub=(struct snd_pcm_substream){.pcm=p,.runtime=r,.stream=(int)s,.number=i};
            r->control=ctl;r->boundary=0x40000000;*link=sub;link=&sub->next;
        }
    }
    emu_linux_active->pcms[dev]=p;*out=p;return 0;
}
int emu_linux_pcm_malloc(struct snd_pcm_substream *sub,size_t n)
{
    struct snd_pcm_runtime *r=sub->runtime;
    if(!r->dma_area || r->dma_bytes!=n)return -EINVAL;
    bool changed=sub->dma_buffer.addr!=r->dma_addr || sub->dma_buffer.bytes!=n;
    sub->dma_buffer=(struct snd_dma_buffer){.area=r->dma_area,.addr=r->dma_addr,.bytes=n};
    return changed?1:0; /* ALSA: positive means remap the voice page table. */
}
int emu_linux_pcm_free(struct snd_pcm_substream *sub) {memset(&sub->dma_buffer,0,sizeof(sub->dma_buffer));return 0;}
void emu_linux_period(struct snd_pcm_substream *sub)
{if(sub && sub->pcm && sub->pcm->card)sub->pcm->card->dev->context->periods[sub->stream]++;}
int emu_linux_ac97_bus(struct snd_card *card,int n,const struct snd_ac97_bus_ops *ops,void *data,struct snd_ac97_bus **out)
{
    (void)card;(void)n;
    struct snd_ac97_bus *b=emu_linux_alloc(sizeof(*b),true);if(!b)return -ENOMEM;
    b->ops=ops;b->private_data=data;*out=b;return 0;
}
int emu_linux_ac97_mixer(struct snd_ac97_bus *b,const struct snd_ac97_template *t,struct snd_ac97 **out)
{
    struct snd_ac97 *a=emu_linux_alloc(sizeof(*a),true);if(!a)return -ENOMEM;
    a->bus=b;a->private_data=t->private_data;a->private_free=t->private_free;a->num=t->num;a->scaps=t->scaps;
    a->id=(u32)b->ops->read(a,0x7c)<<16|b->ops->read(a,0x7e);
    if(!a->id || a->id==UINT32_MAX){emu_linux_free(a);return -ENODEV;}
    for(unsigned r=0;r<64;r++)a->regs[r]=b->ops->read(a,(u16)(r*2));
    emu_linux_active->codec=a;*out=a;return emu_linux_codec_prepare(emu_linux_active);
}
void emu_linux_ac97_suspend(struct snd_ac97 *a)
{if(a)for(unsigned r=1;r<64;r++)a->regs[r]=snd_ac97_read(a,(u16)(r*2));}
void emu_linux_ac97_resume(struct snd_ac97 *a)
{
    if(!a)return;
    for(unsigned r=1;r<0x3c/2;r++)if(r!=0x26/2 && r!=0x28/2)snd_ac97_write(a,(u16)(r*2),a->regs[r]);
    snd_ac97_write(a,AC97_POWERDOWN,a->regs[AC97_POWERDOWN/2]);
}
struct snd_kcontrol *emu_linux_control_new(const struct snd_kcontrol_new *n,void *data)
{
    struct snd_kcontrol *k=emu_linux_alloc(sizeof(*k),true);if(!k)return NULL;
    k->private_data=data;k->private_value=n->private_value;k->id.iface=n->iface;k->id.device=n->device;
    k->id.subdevice=n->subdevice;k->id.index=n->index;k->count=n->count?n->count:1;
    if(k->count>ARRAY_SIZE(k->vd)){emu_linux_free(k);return NULL;}
    for(unsigned i=0;i<k->count;i++)k->vd[i].access=n->access;
    strscpy(k->id.name,n->name,sizeof(k->id.name));k->info=n->info;k->get=n->get;k->put=n->put;k->tlv.p=n->tlv.p;
    INIT_LIST_HEAD(&k->list);return k;
}
int emu_linux_control_add(struct snd_card *card,struct snd_kcontrol *k)
{if(!k)return -ENOMEM;list_add_tail(&k->list,&card->controls);return 0;}
struct snd_kcontrol *emu_linux_find_id(struct snd_card *card,const struct snd_ctl_elem_id *id)
{
    struct snd_kcontrol *k;
    list_for_each_entry(k,&card->controls,list)
        if(k->id.iface==id->iface && k->id.device==id->device && k->id.subdevice==id->subdevice &&
           id->index>=k->id.index && id->index-k->id.index<k->count && !strcmp(k->id.name,id->name))return k;
    return NULL;
}
struct snd_kcontrol *emu_linux_find_control(struct snd_card *card,const char *name)
{
    struct snd_ctl_elem_id id={.iface=SNDRV_CTL_ELEM_IFACE_MIXER};strscpy(id.name,name,sizeof(id.name));
    return emu_linux_find_id(card,&id);
}
int emu_linux_control_remove(struct snd_card *card,struct snd_kcontrol *k)
{(void)card;if(!k)return -ENOENT;list_del(&k->list);if(k->private_free)k->private_free(k);emu_linux_free(k);return 0;}
int emu_linux_control_remove_id(struct snd_card *card,const struct snd_ctl_elem_id *id)
{return emu_linux_control_remove(card,emu_linux_find_id(card,id));}
int emu_linux_enum_info(struct snd_ctl_elem_info *i,unsigned count,unsigned n,const char *const *names)
{
    if(!n)return -EINVAL;i->type=SNDRV_CTL_ELEM_TYPE_ENUMERATED;i->count=count;i->value.enumerated.items=n;
    if(i->value.enumerated.item>=n)i->value.enumerated.item=n-1;
    strscpy(i->value.enumerated.name,names[i->value.enumerated.item],sizeof(i->value.enumerated.name));return 0;
}
int emu_linux_hwdep_new(struct snd_card *c,const char *name,int dev,struct snd_hwdep **out)
{(void)c;(void)dev;*out=emu_linux_alloc(sizeof(**out),true);if(!*out)return -ENOMEM;strscpy((*out)->name,name,sizeof((*out)->name));return 0;}
int emu_linux_timer_new(struct snd_card *c,const char *name,struct snd_timer_id *id,struct snd_timer **out)
{(void)c;(void)name;(void)id;*out=emu_linux_alloc(sizeof(**out),true);return *out?0:-ENOMEM;}
bool emu_linux_bitmap_empty(const unsigned long *b,unsigned n)
{for(unsigned i=0;i<n;i++)if(test_bit(i,b))return false;return true;}

/* Queue the static context, not the dynamically allocated upstream work item.
 * Cancellation under the platform mutex serializes with a running callback.
 * A stale queued turn only sees an empty context, or coalesces current work. */
static void work_run(void *arg)
{
    struct emu_linux_context *c=arg;
    emu_linux_scope_enter(c);
    struct work_struct *w=c->owner?c->queued_work:NULL;
    c->queued_work=NULL;
    if(w && w->pending){w->pending=false;w->func(w);}
    emu_linux_scope_leave();
}
/* fx-irqchain (docs/design/irq-continuations.md): the hand-off is one latch
 * per static context (work.h kwork_latch_raise). It was a work-ring entry;
 * a ring holding 64 other entries refused it and the context took -EIO,
 * which inhibits the card until the driver starts again (native.c). The
 * caller is upstream's interrupt (emu10k1_main.c emu1010_interrupt:
 * schedule_work(&emu->emu1010.work)), and Linux's schedule_work has no
 * failure path: kernel/workqueue.c v6.12 queue_work_on, "Return: %false if
 * @work was already on a queue, %true otherwise", by test_and_set_bit
 * (WORK_STRUCT_PENDING_BIT). work_run reads c->queued_work when it runs, so
 * a turn after a cancel sees an empty context, as before.
 *
 * Round 2 (lead decision 2: EMU10K1 as a module). The latch has a cancel
 * and a flush (work.h), so the three latches, their callback and the
 * contexts may be module storage:
 *   emu_linux_work_cancel (upstream's cancel_work_sync, emu10k1.c
 *     snd_emu10k1_suspend and emu10k1_main.c snd_emu10k1_free) also
 *     withdraws the raised latch (kwork_latch_cancel). Its callers hold the
 *     platform mutex, which every work function runs under, so the function
 *     is not running; a work thread already waiting for that mutex finds an
 *     empty context when it gets it.
 *   emu_linux_work_shutdown, called by the release once the context is
 *     gone and the mutex dropped (native.c emu10k1_restore), is
 *     kwork_latch_cancel_sync: on return the latch is neither raised nor
 *     running, which is what an unload of the module needs (the KM10.7 scan
 *     kwork_references refuses the unload otherwise). */
_Static_assert(ARRAY_SIZE(emu_linux_contexts)==3,"one work latch per context");
static struct kwork_latch work_latch[3]={
    KWORK_LATCH(work_run,&emu_linux_contexts[0]),KWORK_LATCH(work_run,&emu_linux_contexts[1]),
    KWORK_LATCH(work_run,&emu_linux_contexts[2])};
bool emu_linux_work_submit(struct work_struct *w)
{
    if(!w || !w->context || !w->context->owner)return false;
    uint32_t flags=irq_save();
    struct emu_linux_context *c=w->context;
    bool was_pending=w->pending;w->pending=true;
    if(!c->queued_work) {
        c->queued_work=w;
        kwork_latch_raise(&work_latch[c-emu_linux_contexts]);
    }
    irq_restore(flags);return !was_pending && !c->error;
}
void emu_linux_work_cancel(struct work_struct *w)
{
    if(!w)return;
    uint32_t flags=irq_save();w->pending=false;
    if(w->context && w->context->queued_work==w) {
        w->context->queued_work=NULL;
        (void)kwork_latch_cancel(&work_latch[w->context-emu_linux_contexts]);
    }
    irq_restore(flags);
}
bool emu_linux_work_shutdown(struct emu_linux_context *c)
{
    /* Thread context, platform mutex not held: a running work_run needs it. */
    return kwork_latch_cancel_sync(&work_latch[c-emu_linux_contexts]);
}
