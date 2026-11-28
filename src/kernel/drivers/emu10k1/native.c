/* SPDX-License-Identifier: GPL-2.0-only
 * Native copied PCM over Linux v6.12's complete EMU10K1/Audigy core. */
#include "internal.h"
#include <ciuki/emu10k1.h>
#include <ciuki/timing.h>
#include "../../../../third_party/linux-emu10k1/upstream/sound/pci/emu10k1/p16v.h"
#define EMU_FRAMES (AUDIO_HW_SLOTS*AUDIO_QUANTUM)
static struct kmutex platform_lock;
#define enter emu_linux_scope_enter
#define leave emu_linux_scope_leave
void emu_linux_scope_enter(struct emu_linux_context *c)
{kmutex_lock(&platform_lock);emu_linux_active=c;}
void emu_linux_scope_leave(void) {emu_linux_active=NULL;kmutex_unlock(&platform_lock);}
bool emu10k1_kind(enum audio_backend_kind k)
{return k==AUDIO_EMU10K1 || k==AUDIO_EMU10K2 || k==AUDIO_EMU10K1X;}
bool emu10k1_match(const struct pci_func *p,enum audio_backend_kind *k)
{
    if(p->vendor!=0x1102 || p->class_code!=4 || p->subclass!=1)return false;
    if(p->device==2)*k=AUDIO_EMU10K1;
    else if(p->device==4 || p->device==8)*k=AUDIO_EMU10K2;
    else if(p->device==6)*k=AUDIO_EMU10K1X;
    else return false;
    return true;
}
unsigned emu10k1_io_bytes(const struct pci_func *p) {return p->device==2 || p->device==6?32:64;}
uint32_t emu10k1_dma_mask(enum audio_backend_kind k)
{return k==AUDIO_EMU10K1?0x7fffffffu:k==AUDIO_EMU10K1X?0x0fffffffu:UINT32_MAX;}
static struct snd_pcm_substream *stream(struct emu_linux_context *c,unsigned s)
{struct snd_pcm *p=s?c->pcms[0]:c->play_pcm;return p?p->streams[s].substream:NULL;}
static bool p16v(struct emu_linux_context *c)
{return !c->is_x && c->chip && c->chip->card_capabilities && c->chip->card_capabilities->ca0151_chip;}
static int power_state(struct audio_dma_device *d)
{
    u32 status=audio_pci_read(&d->io,&d->pci,4);
    if(status==UINT32_MAX)return -ENODEV;
    if(!(status&(1u<<20)))return 0;
    unsigned next=audio_pci_read(&d->io,&d->pci,0x34)&0xfc;u32 seen[2]={0,0};
    for(unsigned i=0;next && i<48;i++) {
        if(next<0x40 || next>0xf8 || (seen[next/128]&(1u<<((next%128)/4))))return -ENODEV;
        seen[next/128]|=1u<<((next%128)/4);
        u32 cap=audio_pci_read(&d->io,&d->pci,next);
        if(cap==UINT32_MAX || ((cap&255)==1 && (audio_pci_read(&d->io,&d->pci,next+4)&3)))return -ENODEV;
        next=(cap>>8)&0xfc;
    }
    return next?-ENODEV:0;
}
static int route_capture(struct emu_linux_context *,unsigned);
static u32 index_read(struct audio_dma_device *d,unsigned reg,unsigned voice,bool secondary)
{
    uint32_t flags=irq_save();audio_hw_write(d,secondary?0x20:0,(reg<<16)|voice,4);
    u32 value=audio_hw_read(d,secondary?0x24:4,4);irq_restore(flags);return value;
}
static bool firmware_idle(struct audio_dma_device *d)
{
    if(d->kind==AUDIO_EMU10K1X)return index_read(d,0x40,0,false)==0;
    if(index_read(d,0x49,0,false) || index_read(d,0x4a,0,false) || index_read(d,0x4b,0,false))return false;
    for(unsigned v=0;v<64;v++)if(index_read(d,0,v,false)&0xffff0000u || index_read(d,0x12,v,false)&0x80)return false;
    return d->bytes!=64 || !(index_read(d,0x40,0,true)&0x0f0f);
}
static int codec_read(struct audio_dma_device *d,u16 r,u16 *v)
{
    struct emu_linux_context *c=emu_linux_context(d);
    if(!c || !v || r>0x7e || (r&1))return -EINVAL;
    if(!c->codec) {
        if(r==0x1a)*v=c->capture_select;
        else if(r==0x1c)*v=c->capture_gain;
        else return -EOPNOTSUPP;
        return 0;
    }
    *v=c->codec->bus->ops->read(c->codec,r);
    return *v==0xffff?-EIO:0;
}
int emu10k1_codec_write(struct audio_dma_device *d,u16 r,u16 v)
{
    struct emu_linux_context *c=emu_linux_context(d);
    if(!c || r>0x7e || (r&1))return -EINVAL;
    if(r==0x1a && c->initialized) {
        unsigned source=v==0x0404?CIUKI_CAPTURE_LINE:v==0?CIUKI_CAPTURE_MIC:v==0x0101?CIUKI_CAPTURE_CD:CIUKI_CAPTURE_MIX;
        enter(c);int e=route_capture(c,source);leave();if(e)return e;
    }
    if(!c->codec) {
        /* These two software fields belong to the native copied-capture
         * selector; board controls, never AC97 I/O, perform the actual route. */
        if(r==0x1a)c->capture_select=v;
        else if(r==0x1c)c->capture_gain=v;
        else return -EOPNOTSUPP;
        return 0;
    }
    c->codec->bus->ops->write(c->codec,r,v);u16 got;
    int e=codec_read(d,r,&got);unsigned mask=r==0x26?0xff00:r==0x2a?15:0xffff;
    if(!e && ((got^v)&mask))e=-EIO;
    if(!e)c->codec->regs[r/2]=v;
    return e;
}
int emu_linux_codec_prepare(struct emu_linux_context *c)
{
    struct audio_dma_device *d=c->owner;
    d->voice_codec_read=codec_read;d->voice_codec_write=emu10k1_codec_write;
    int e=audio_dma_codec_prepare(d,codec_read,emu10k1_codec_write);
    if(e)c->error=e;return e;
}
static int control(struct emu_linux_context *c,const char *name,unsigned left,unsigned right,bool required)
{
    struct snd_kcontrol *k=emu_linux_find_control(&c->card,name);
    if(!k)return required?-EOPNOTSUPP:0;
    if(!k->put || !k->info)return -EIO;
    struct snd_ctl_elem_info info={0};int e=k->info(k,&info);if(e)return e;
    struct snd_ctl_elem_value v={.id=k->id};
    if(info.count>ARRAY_SIZE(v.value.integer.value))return -EIO;
    for(unsigned i=0;i<info.count;i++) {
        unsigned gain=i&1?right:left;
        v.value.integer.value[i]=info.value.integer.min+
            (long)((info.value.integer.max-info.value.integer.min)*gain/100);
    }
    e=k->put(k,&v);return e<0?e:0;
}
int emu10k1_master(struct audio_dma_device *d,const struct ciuki_mixer_master *m)
{
    struct emu_linux_context *c=emu_linux_context(d);if(!c)return -ENODEV;
    enter(c);
    unsigned l=m->mute?0:m->left,r=m->mute?0:m->right;
    if(d==&audio_dma && audio.master_in_hardware)l=r=m->mute?0:100;
    int e=0;
    if(c->codec)e=audio_dma_codec_mute(d,m->mute,emu10k1_codec_write);
    if(!e && c->is_x) {
        unsigned left=m->mute?31:(100-l)*31/100,right=m->mute?31:(100-r)*31/100;
        e=emu10k1_codec_write(d,2,(u16)((left<<8)|right|(m->mute?0x8000:0)));
    }
    if(!e && !c->is_x) {
        e=control(c,emu_linux_find_control(&c->card,"Wave Playback Volume")?"Wave Playback Volume":
            emu_linux_find_control(&c->card,"PCM Playback Volume")?"PCM Playback Volume":"OLD PCM Playback Volume",l,r,true);
        if(!e)e=control(c,"Master Playback Volume",m->mute?0:100,m->mute?0:100,false);
        if(!e)e=control(c,"Wave Master Playback Volume",m->mute?0:100,m->mute?0:100,false);
        if(!e && p16v(c))e=control(c,"HD Analog Front Playback Volume",l,r,true);
    }
    if(!e && c->error)e=c->error;
    if(!e){if(d==&audio_dma)audio.master_in_codec=true;d->state.master=m->mute?0x8000:0;}
    leave();return e;
}
static int mute(struct audio_dma_device *d,bool muted)
{
    struct ciuki_mixer_master m=audio.master;m.mute=muted;return emu10k1_master(d,&m);
}
static int prepare_stream(struct emu_linux_context *c,unsigned s)
{
    struct snd_pcm_substream *sub=stream(c,s);if(!sub || !sub->ops)return -EIO;
    struct snd_pcm_runtime *r=sub->runtime;int e=0;
    if(!(c->opened&(1u<<s))) {
        e=sub->ops->open(sub);if(e)return e;c->opened|=1u<<s;
    }
    bool wide=!s && p16v(c);
    unsigned channels=wide?8:2,format=wide?SNDRV_PCM_FORMAT_S32_LE:SNDRV_PCM_FORMAT_S16_LE;
    unsigned periods=wide?8:c->is_x?2:AUDIO_HW_SLOTS;
    if(wide && !c->p16v_pcm.area) {
        e=emu_linux_dma_alloc(SNDRV_DMA_TYPE_DEV,&c->pci.dev,EMU_FRAMES*32,&c->p16v_pcm);
        if(e)return e;
    }
    r->format=format;r->channels=channels;r->rate=AUDIO_RATE;r->frame_bits=wide?256:32;
    r->buffer_size=EMU_FRAMES;r->period_size=EMU_FRAMES/periods;r->periods=periods;
    r->dma_area=wide?c->p16v_pcm.area:(u8 *)(s?c->owner->capture.pcm:c->owner->pcm);
    r->dma_addr=wide?c->p16v_pcm.addr:s?c->owner->capture.phys:c->owner->phys;
    r->dma_bytes=wide?EMU_FRAMES*32:AUDIO_HW_BYTES;
    if(!r->dma_area || !r->dma_addr)return -EINVAL;
    if(!(c->prepared&(1u<<s)) && sub->ops->hw_params) {
        struct snd_pcm_hw_params params={.rate=AUDIO_RATE,.period_bytes=frames_to_bytes(r,r->period_size),
            .periods=periods,.buffer_bytes=(unsigned)r->dma_bytes,.channels=channels,.format=format};
        e=sub->ops->hw_params(sub,&params);if(e)return e;
    }
    e=sub->ops->prepare(sub);if(!e)c->prepared|=1u<<s;return e?e:c->error;
}
static int raw_position(struct emu_linux_context *c,unsigned s,u32 *pos)
{
    if(c->is_x)return emu_linux_x_position(c,s,pos);
    if(!s && p16v(c)) {
        *pos=snd_emu10k1_ptr20_read(c->chip,PLAYBACK_POINTER,0);
        return *pos<frames_to_bytes(stream(c,0)->runtime,stream(c,0)->runtime->period_size)?0:-EIO;
    }
    if(s)*pos=snd_emu10k1_ptr_read(c->chip,c->chip->audigy?A_ADCIDX:ADCIDX,0);
    else {
        struct snd_emu10k1_pcm *p=stream(c,0)->runtime->private_data;
        if(!p || !p->voices[0])return -EIO;
        *pos=snd_emu10k1_ptr_read(c->chip,CCCA,p->voices[0]->number);
    }
    return *pos==UINT32_MAX?-EIO:0;
}
static int stream_idle(struct emu_linux_context *c,unsigned s)
{
    if(c->is_x)return emu_linux_x_idle(c,s);
    if(s)return snd_emu10k1_ptr_read(c->chip,ADCBS,0)==0 && snd_emu10k1_ptr_read(c->chip,ADCCR,0)==0?0:-EIO;
    if(p16v(c))return !(snd_emu10k1_ptr20_read(c->chip,BASIC_INTERRUPT,0)&1) &&
        !(audio_hw_read(c->owner,INTE2,4)&INTE2_PLAYBACK_CH_0_LOOP)?0:-EIO;
    struct snd_emu10k1_pcm *p=stream(c,0)->runtime->private_data;
    if(!p || !p->voices[0] || !p->extra)return -EIO;
    for(unsigned i=0;i<2;i++) {
        unsigned n=i?p->extra->number:p->voices[0]->number;
        if(snd_emu10k1_ptr_read(c->chip,CPF,n)&0xffff0000u || snd_emu10k1_ptr_read(c->chip,PTRX,n)&0xffff0000u)return -EIO;
    }
    return 0;
}
static int stop_stream(struct emu_linux_context *c,unsigned s)
{
    if(!(c->prepared&(1u<<s)))return 0;
    int e=stream(c,s)->ops->trigger(stream(c,s),SNDRV_PCM_TRIGGER_STOP);if(e)return e;
    c->running&=~(1u<<s);
    uint64_t limit=audio_hw_deadline(c->owner,500);
    do {
        u32 a,b;
        if(!stream_idle(c,s) && !raw_position(c,s,&a)) {
            c->owner->io.sleep(c->owner->io.cookie,2);
            if(!stream_idle(c,s) && !raw_position(c,s,&b) && a==b)return 0;
        }
        c->owner->io.sleep(c->owner->io.cookie,1);
    }while((int64_t)(c->owner->io.now(c->owner->io.cookie)-limit)<0);
    c->owner->reason="emu_dma_stop_unproved";return -EIO;
}
static void close_stream(struct emu_linux_context *c,unsigned s)
{
    if(!(c->opened&(1u<<s)))return;
    struct snd_pcm_substream *sub=stream(c,s);
    if(sub->ops->hw_free)(void)sub->ops->hw_free(sub);
    (void)sub->ops->close(sub);
    if(sub->runtime->private_free)sub->runtime->private_free(sub->runtime);
    sub->runtime->private_free=NULL;sub->runtime->private_data=NULL;
    c->opened&=~(1u<<s);c->prepared&=~(1u<<s);
}
static int halt(struct audio_dma_device *d)
{
    struct emu_linux_context *c=emu_linux_context(d);if(!c)return 0;
    enter(c);int e=stop_stream(c,0);
    if(!e && c->p16v_pcm.area)memset(c->p16v_pcm.area,0,c->p16v_pcm.bytes);
    leave();return e;
}
static void inhibit(struct audio_dma_device *d)
{
    struct emu_linux_context *c=emu_linux_context(d);if(!c)return;
    if(c->prepared&1)(void)stream(c,0)->ops->trigger(stream(c,0),SNDRV_PCM_TRIGGER_STOP);
    c->running&=~1u;
}
static int start(struct audio_dma_device *d,bool proof)
{
    struct emu_linux_context *c=emu_linux_context(d);if(!c)return -ENODEV;
    enter(c);c->suppress_irq=proof || !d->irq_attached;
    if(!c->suppress_irq && !c->is_x)snd_emu10k1_intr_enable(c->chip,INTE_PCIERRORENABLE |
        (c->chip->card_capabilities->emu_model?INTE_A_GPIOENABLE:0));
    int e=prepare_stream(c,0);
    if(!e && proof && c->p16v_pcm.area)memset(c->p16v_pcm.area,0,c->p16v_pcm.bytes);
    if(!e)e=stream(c,0)->ops->trigger(stream(c,0),SNDRV_PCM_TRIGGER_START);
    if(!e)c->running|=1;
    if(!e)e=c->error;leave();return e;
}
static int position(struct audio_dma_device *d,unsigned s,unsigned *frame)
{
    struct emu_linux_context *c=emu_linux_context(d);if(!c || !(c->prepared&(1u<<s)))return -EIO;
    u32 raw;int e=raw_position(c,s,&raw);if(e)return e;
    struct snd_pcm_substream *sub=stream(c,s);
    struct emu_linux_context *saved=emu_linux_active;emu_linux_active=c;
    snd_pcm_uframes_t n=sub->ops->pointer(sub);emu_linux_active=saved;
    if(n>=EMU_FRAMES || c->error)return -EIO;*frame=(unsigned)n;return 0;
}
static int cursor(struct audio_dma_device *d,unsigned *n) {return position(d,0,n);}
static int capture_cursor(struct audio_dma_device *d,unsigned *n) {return position(d,1,n);}
static int capture_start(struct audio_dma_device *d)
{
    struct emu_linux_context *c=emu_linux_context(d);if(!c)return -ENODEV;
    enter(c);c->suppress_irq=!d->irq_attached;
    if(!c->suppress_irq && !c->is_x)snd_emu10k1_intr_enable(c->chip,INTE_PCIERRORENABLE |
        (c->chip->card_capabilities->emu_model?INTE_A_GPIOENABLE:0));
    int e=prepare_stream(c,1);
    if(!e)e=stream(c,1)->ops->trigger(stream(c,1),SNDRV_PCM_TRIGGER_START);
    if(!e)c->running|=2;
    if(!e)e=c->error;leave();return e;
}
static int capture_halt(struct audio_dma_device *d)
{
    struct emu_linux_context *c=emu_linux_context(d);if(!c)return 0;
    enter(c);int e=stop_stream(c,1);if(!e)close_stream(c,1);leave();return e;
}
static int route_capture(struct emu_linux_context *c,unsigned source)
{
    if(c->is_x)return c->codec?0:-EOPNOTSUPP;
    if(!c->chip->audigy)return c->codec?0:control(c,"AC97 Capture Volume",100,100,true);
    if(c->chip->card_capabilities->i2c_adc) {
        if(source!=CIUKI_CAPTURE_LINE && source!=CIUKI_CAPTURE_MIC)return -EOPNOTSUPP;
        struct snd_kcontrol *k=emu_linux_find_control(&c->card,"Capture Source");
        if(!k || !k->put)return -EIO;
        struct snd_ctl_elem_value v={.id=k->id};v.value.enumerated.item[0]=source==CIUKI_CAPTURE_LINE?1:0;
        int e=k->put(k,&v);return e<0?e:0;
    }
    static const char *const routes[]={"Mic Capture Volume","Line2 Capture Volume","CD Capture Volume",
        "Audigy CD Capture Volume","Analog Mix Capture Volume","EMU Capture Volume"};
    const char *selected=c->chip->card_capabilities->emu_model?"EMU Capture Volume":
        c->chip->card_capabilities->adc_1361t?"Analog Mix Capture Volume":
        source==CIUKI_CAPTURE_MIC?"Mic Capture Volume":source==CIUKI_CAPTURE_LINE?"Line2 Capture Volume":
        source==CIUKI_CAPTURE_CD?"Audigy CD Capture Volume":NULL;
    if(!selected)return -EOPNOTSUPP;
    for(unsigned i=0;i<ARRAY_SIZE(routes);i++) {
        int e=control(c,routes[i],!strcmp(routes[i],selected)?100:0,!strcmp(routes[i],selected)?100:0,false);
        if(e)return e;
    }
    return emu_linux_find_control(&c->card,selected)?0:-EOPNOTSUPP;
}
static int capture_source(struct audio_dma_device *d,unsigned source)
{
    return emu10k1_codec_write(d,0x1a,source==CIUKI_CAPTURE_LINE?0x0404:
        source==CIUKI_CAPTURE_MIC?0:source==CIUKI_CAPTURE_CD?0x0101:0x0505);
}
static bool ack(struct audio_dma_device *d)
{
    struct emu_linux_context *c=emu_linux_context(d);if(!c || !c->interrupt)return false;
    u32 status=audio_hw_read(d,IPR,4);
    if(!status || status==UINT32_MAX)return false;
    struct emu_linux_context *saved=emu_linux_active;emu_linux_active=c;c->in_irq=true;c->irq_reads=0;
    bool handled=c->interrupt(d->state.irq,c->irq_cookie)==IRQ_HANDLED;
    c->in_irq=false;emu_linux_active=saved;
    if(c->error){inhibit(d);d->inhibited=true;}
    return handled;
}
int emu_linux_stop_proof(struct emu_linux_context *c)
{
    struct audio_dma_device *d=c->owner;
    if(c->is_x) {if(emu_linux_x_stop(c,true))return -EIO;}
    else if(c->chip && c->chip->port) {
        /* P16V is independent of the FX voices and must stop before done. */
        if(p16v(c)) {
            snd_emu10k1_ptr20_write(c->chip,BASIC_INTERRUPT,0,0);audio_hw_write(d,INTE2,0,4);
            if(snd_emu10k1_ptr20_read(c->chip,BASIC_INTERRUPT,0)!=0 || audio_hw_read(d,INTE2,4)!=0)return -EIO;
        }
        snd_emu10k1_done(c->chip);
        if(audio_hw_read(d,INTE,4)!=0 || (audio_hw_read(d,HCFG,4)&(HCFG_AUDIOENABLE|HCFG_LOCKSOUNDCACHE))!=HCFG_LOCKSOUNDCACHE ||
           snd_emu10k1_ptr_read(c->chip,PTB,0)!=0 || snd_emu10k1_ptr_read(c->chip,ADCBS,0)!=0)return -EIO;
        unsigned dbg=c->chip->audigy?A_DBG:DBG,step=c->chip->audigy?A_DBG_SINGLE_STEP:EMU10K1_DBG_SINGLE_STEP;
        if(!(snd_emu10k1_ptr_read(c->chip,dbg,0)&step))return -EIO;
        for(unsigned v=0;v<64;v++)if(snd_emu10k1_ptr_read(c->chip,CPF,v)!=0 || snd_emu10k1_ptr_read(c->chip,PTRX,v)!=0 ||
            snd_emu10k1_ptr_read(c->chip,DCYSUSV,v)!=0)return -EIO;
    }
    audio_pci_write(&d->io,&d->pci,4,(d->command|1u)&~4u,2);
    if((audio_pci_read(&d->io,&d->pci,4)&0xffff)!=((d->command|1u)&~4u))return -EIO;
    c->quiesced=true;return 0;
}
static int restore_read(void *p,u16 r,u16 *v) {return codec_read(p,r,v);}
static int restore_update(void *p,u16 r,u16 v,u16 mask) {(void)mask;return emu10k1_codec_write(p,r,v);}
int emu10k1_restore(struct audio_dma_device *d)
{
    struct emu_linux_context *c=emu_linux_context(d);if(!c)return 0;
    if(d->state.quarantine)return -EIO;
    enter(c);int e=stop_stream(c,0);if(!e)e=stop_stream(c,1);
    if(!e)e=emu_linux_stop_proof(c);
    if(e){
        d->reason="emu_release_unproved";
        for(struct emu_linux_allocation *a=c->allocations;a;a=a->next)
            if(a->claim>=0)registry_quarantine(a->claim,a->claim_generation);
        leave();return e;
    }
    c->error=0;c->defer_free=true;
    close_stream(c,0);close_stream(c,1);
    if(c->codec && d->codec_changed) {
        struct ac97_codec_ops codec_io={d,restore_read,restore_update};
        e=ac97_codec_unpatch(&d->codec,&codec_io);
        static const unsigned regs[]={2,0x18,0x26,0x2a,4};
        static const unsigned order[]={3,1,0,4,2};
        for(unsigned i=0;!e && i<5;i++)if(order[i]<d->codec_saved_count)
            e=emu10k1_codec_write(d,(u16)regs[order[i]],d->codec_saved[order[i]]);
        if(!e)d->codec_changed=false;
    }
    if(!e) {
        /* The upstream private-free may release DMA. Only invoke it after
         * the independent native proof, while the context is still intact. */
        c->defer_free=true;
        emu_linux_synth_remove(c);
        if(c->card.private_free && (c->is_x || (c->chip && c->chip->card_capabilities))) {
            c->card.private_free(&c->card);c->card.private_free=NULL;
        }
        if(d->bytes==64)audio_hw_write(d,HCFG2,c->saved_hcfg2,4);
        audio_hw_write(d,HCFG,c->saved_hcfg,4);
        if(!c->is_x && d->kind==AUDIO_EMU10K2)audio_hw_write(d,A_IOCFG,c->saved_iocfg,2);
        if((d->bytes==64 && audio_hw_read(d,HCFG2,4)!=c->saved_hcfg2) || audio_hw_read(d,HCFG,4)!=c->saved_hcfg || (!c->is_x && d->kind==AUDIO_EMU10K2 && audio_hw_read(d,A_IOCFG,2)!=c->saved_iocfg)) {
            c->error=-EIO;d->state.quarantine=true;
        }
        c->defer_free=false;
        while(c->allocations && !c->error)emu_linux_free(c->allocations->ptr);
        if(c->error)e=c->error;
    }
    if(!e)memset(c,0,sizeof(*c));
    else {
        d->reason="emu_cleanup_unproved";
        for(struct emu_linux_allocation *a=c->allocations;a;a=a->next)
            if(a->claim>=0)registry_quarantine(a->claim,a->claim_generation);
    }
    leave();
    /* fx-irqchain round 2: the released context's work latch withdrawn and
     * its callback returned (Linux cancel_work_sync), after the mutex the
     * callback takes. The release's result is unchanged: a latch still busy
     * after the bounded wait is what the module unload scan refuses on
     * (KM10.7 kwork_references). */
    if(!e)(void)emu_linux_work_shutdown(c);
    return e;
}
int emu10k1_power_suspend(struct audio_dma_device *d)
{
    struct emu_linux_context *c=emu_linux_context(d);if(!c || c->asleep)return 0;
    enter(c);emu_linux_synth_suspend(c);int e=c->is_x?0:emu_linux_pm(c,true);
    if(!e)e=emu_linux_stop_proof(c);
    if(!e)c->asleep=true;leave();return e;
}
static int verify_dsp(struct emu_linux_context *c)
{
    if(c->is_x)return 0;
    unsigned base=c->chip->audigy?0x600:0x400,words=c->chip->audigy?2048:1024;
    if(c->dsp_writes<words)return -EIO;
    for(unsigned i=0;i<words;i++)if(snd_emu10k1_ptr_read(c->chip,base+i,0)!=c->dsp_expected[i]) {
        c->owner->reason="emu_dsp_load_verify";return -EIO;
    }
    return 0;
}
static int prepare(struct audio_dma_device *d)
{
    struct emu_linux_context *c=emu_linux_context(d);
    if(c && c->is_x && c->asleep) {int e=emu10k1_restore(d);if(e)return e;return prepare(d);}
    if(c) {
        if(!c->asleep)return -EBUSY;
        enter(c);c->suppress_irq=true;emu_linux_master(&c->pci);int e=c->is_x?-EOPNOTSUPP:emu_linux_pm(c,false);
        if(!e)e=verify_dsp(c);
        c->quiesced=false;c->asleep=false;if(!e)e=c->error;leave();return e;
    }
    if(!d->base || !d->pcm || !d->phys || d->bytes!=emu10k1_io_bytes(&d->pci) || power_state(d))return -ENODEV;
#ifndef CIUKI_EMU_HOST
    if(!g_tsc_per_ms){d->reason="emu_clock_unqualified";return -ENODEV;}
#endif
    for(unsigned i=0;i<ARRAY_SIZE(emu_linux_contexts);i++)if(!emu_linux_contexts[i].owner){c=&emu_linux_contexts[i];break;}
    if(!c)return -EBUSY;
    const struct snd_emu_chip_details *cap=d->kind==AUDIO_EMU10K1X?NULL:emu_linux_capability(&d->pci);
    if(cap && cap->emu_model && kwork_init())return -ENOMEM;
    c->owner=d;c->suppress_irq=true;c->is_x=d->kind==AUDIO_EMU10K1X;
    c->saved_hcfg2=d->bytes==64?audio_hw_read(d,HCFG2,4):0;
    c->saved_hcfg=audio_hw_read(d,HCFG,4);c->saved_iocfg=c->is_x?0:audio_hw_read(d,A_IOCFG,2);
    if(c->saved_hcfg==UINT32_MAX || c->saved_iocfg==0xffff || audio_hw_read(d,INTE,4) || !firmware_idle(d)) {
        memset(c,0,sizeof(*c));d->reason="emu_firmware_active_or_absent";return -EBUSY;
    }
    c->pci=(struct pci_dev){.dev={c},.irq=d->state.irq,.vendor=d->pci.vendor,.device=d->pci.device,
        .revision=d->pci.revision,.subsystem_vendor=d->pci.sub_vendor,.subsystem_device=d->pci.sub_device};
    c->card.dev=&c->pci.dev;c->pci.driver_data=&c->card;INIT_LIST_HEAD(&c->card.controls);
    enter(c);d->touched=true;d->voice_restore=emu10k1_restore;
    int e=0;
    if(!c->is_x) {
        c->dsp_expected=emu_linux_alloc(2048*sizeof(u32),true);
        if(!c->dsp_expected)e=-ENOMEM;else c->dsp_loading=true;
    }
    if(!e)e=c->is_x?emu_linux_x_create(c):emu_linux_create(c);
    c->dsp_loading=false;
    if(!e)e=verify_dsp(c);
    if(!e) {
        d->voice_codec_read=codec_read;d->voice_codec_write=emu10k1_codec_write;
        static const struct audio_capture_ops capture_ops={capture_start,capture_halt,capture_cursor,NULL};
        d->capture_ops=&capture_ops;d->capture_source=capture_source;
        if(!c->codec)d->capture_sources=(1u<<CIUKI_CAPTURE_LINE)|
            (!c->is_x && c->chip->card_capabilities->i2c_adc?1u<<CIUKI_CAPTURE_MIC:0);
        d->state.rate=AUDIO_RATE;c->initialized=true;
    }
    if(!e)e=c->error;leave();return e;
}
unsigned emu10k1_prefetch_frames(struct audio_dma_device *d)
{
    struct emu_linux_context *c=emu_linux_context(d);
    return c && p16v(c)?EMU_FRAMES/8:AUDIO_QUANTUM;
}
int emu10k1_publish(struct audio_dma_device *d,unsigned slot,const struct audio_frame *pcm)
{
    struct emu_linux_context *c=emu_linux_context(d);
    if(!c || slot>=AUDIO_HW_SLOTS)return -EIO;
    if(!p16v(c))return 0;
    if(!c->p16v_pcm.area)return -EIO;
    s32 *out=(s32 *)c->p16v_pcm.area+slot*AUDIO_QUANTUM*8;
    for(unsigned i=0;i<AUDIO_QUANTUM;i++) {
        out[i*8]=(s32)pcm[i].left*65536;out[i*8+1]=(s32)pcm[i].right*65536;
        for(unsigned ch=2;ch<8;ch++)out[i*8+ch]=0;
    }
    return 0;
}
/* Kept for in-kernel diagnostic callers; copied capture owns all storage. */
int emu10k1_capture_start(struct audio_dma_device *d,unsigned rate)
{
    if(rate!=AUDIO_RATE)return -EINVAL;
    if(d->capture_reserved || d->capture.generation)return -EBUSY;
    uint32_t generation;int e=audio_capture_open(d,&generation);
    if(!e){d->emu.capture_running=true;d->emu.capture_rate=rate;}return e;
}
int emu10k1_capture_read(struct audio_dma_device *d,struct audio_frame *out,unsigned n)
{return d->emu.capture_running?audio_capture_read(d,d->capture.generation,out,n):-EINVAL;}
int emu10k1_capture_stop(struct audio_dma_device *d)
{
    if(!d->emu.capture_running)return d->capture.running?-EBUSY:0;
    int e=audio_capture_close(d,d->capture.generation);if(!e)d->emu.capture_running=false;return e;
}
const struct audio_dma_ops emu10k1_ops={prepare,start,halt,cursor,mute,ack,inhibit};
