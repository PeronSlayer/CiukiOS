/* SPDX-License-Identifier: GPL-2.0-only
 * Native ownership/lifecycle bridge; hardware sequences are upstream. Service
 * operations hold the audio engine lock. IRQ operations never change at_active,
 * allocate or sleep; their I/O resolves context by the claimed port address. */
#include "internal.h"
#include <ciuki/timing.h>
static struct at_context *at_select(struct audio_dma_device *d)
{struct at_context *c=at_context(d);if(c)at_set_active(c);return c;}
int at_codec_read(struct audio_dma_device *d,u16 r,u16 *v)
{
    struct at_context *c=at_select(d);
    if(!c || !v || r>0x7e || (r&1))return -EINVAL;
    if(c->ak) {
        if(r!=0x1a && r!=0x1c)return -EINVAL;
        unsigned n=r==0x1a ? 0x12 : 0x14;*v=c->ak->regs[n]|(u16)c->ak->regs[n+1]<<8;return 0;
    }
    if(!c->codec)return -EIO;
    *v=c->codec->bus->ops->read(c->codec,r);
    return *v==0xffff || c->error ? -EIO : 0;
}
int at_ak_write(struct audio_dma_device *d,unsigned reg,unsigned val)
{
    struct at_context *c=at_select(d);if(!c || !c->ak || reg>=26 || val>255)return -EINVAL;
    c->ak->write(c->ak,(u16)reg,(u16)val);
    if(c->error)return c->error;
    c->ak->regs[reg]=(u8)val;d->ak[reg]=(u8)val;return 0;
}
int at_codec_write(struct audio_dma_device *d,u16 r,u16 v)
{
    struct at_context *c=at_select(d);
    if(!c || r>0x7e || (r&1))return -EINVAL;
    if(c->ak) {
        if(r!=0x1a && r!=0x1c)return -EINVAL;
        unsigned n=r==0x1a ? 0x12 : 0x14;int e=at_ak_write(d,n,v&255);
        return e ? e : at_ak_write(d,n+1,v>>8);
    }
    if(!c->codec)return -EIO;
    c->codec->bus->ops->write(c->codec,r,v);
    u16 got;int e=at_codec_read(d,r,&got);
    const struct ac97_codec_profile *p=ac97_codec_lookup(d->state.codec_id);
    unsigned mask=r==0x26 ? 0xff00 : r==0x2a ? 15 : r==2 ? p->master_mask :
        r==0x18 ? p->pcm_mask : r==4 ? p->headphone_mask : 0xffff;
    return e ? e : ((got^v)&mask) ? -EIO : 0;
}
static int at_source(struct audio_dma_device *d,unsigned source)
{
    unsigned l=source==CIUKI_CAPTURE_MIC ? 1 : source==CIUKI_CAPTURE_LINE ? 16 : source==CIUKI_CAPTURE_CD ? 4 : 21;
    unsigned r=source==CIUKI_CAPTURE_MIC ? 1 : source==CIUKI_CAPTURE_LINE ? 8 : source==CIUKI_CAPTURE_CD ? 2 : 11;
    int e=at_codec_write(d,0x1a,l|(r<<8));
    return e ? e : at_codec_write(d,0x1c,source==CIUKI_CAPTURE_MIX ? 0x0404 : 0);
}
int at_mute(struct audio_dma_device *d,bool mute)
{
    if(d->kind!=AUDIO_ES1370)return audio_dma_codec_mute(d,mute,at_codec_write);
    int e=at_ak_write(d,0,mute ? 0x9f : 0);
    if(!e)e=at_ak_write(d,1,mute ? 0x9f : 0);
    if(!e){d->state.master=mute ? 0x8000 : 0;d->state.pcm_volume=0x0606;}
    return e;
}
static int at_stream_prepare(struct at_context *c,unsigned s)
{
    struct audio_dma_device *d=c->owner;struct snd_pcm_substream *sub=c->stream[s];
    u32 phys=s ? d->capture.phys : d->phys;
    u32 mask=d->kind==AUDIO_ES1370 || d->kind==AUDIO_ES1371 ? UINT32_MAX : 0x3fffffff;
    if(!sub || !sub->ops || !phys || phys>mask-(AUDIO_HW_BYTES-1))return -EIO;
    bool opened=(c->opened&(1u<<s))!=0;
    if(!opened) {int e=sub->ops->open(sub);if(e)return e;c->opened|=1u<<s;}
    struct snd_pcm_runtime *r=sub->runtime;
    bool changed=!opened || r->dma_addr!=phys;
    if(changed && opened && sub->ops->hw_free) {int e=sub->ops->hw_free(sub);if(e)return e;}
    r->format=SNDRV_PCM_FORMAT_S16_LE;r->channels=2;r->rate=d->kind==AUDIO_ES1370 ? 44100 : AUDIO_RATE;
    r->buffer_size=AUDIO_HW_BYTES/4;r->period_size=AUDIO_QUANTUM;r->periods=AUDIO_HW_SLOTS;
    r->dma_area=(u8 *)(s ? d->capture.pcm : d->pcm);r->dma_addr=phys;r->dma_bytes=AUDIO_HW_BYTES;r->buffer_changed=changed;
    struct snd_pcm_hw_params params={r->rate,AUDIO_QUANTUM*4,AUDIO_HW_SLOTS,AUDIO_HW_BYTES};
    int e=changed && sub->ops->hw_params ? sub->ops->hw_params(sub,&params) : 0;
    if(!e)e=sub->ops->prepare(sub);
    if(!e && c->error)e=c->error;
    if(!e)c->prepared|=1u<<s;
    return e;
}
static int at_position(struct audio_dma_device *d,unsigned s,unsigned *f)
{
    struct at_context *c=at_context(d);if(!c || !(c->prepared&(1u<<s)))return -EIO;
    return c->position(c,s,f);
}
int at_cursor(struct audio_dma_device *d,unsigned *f) {return at_position(d,0,f);}
static int at_capture_cursor(struct audio_dma_device *d,unsigned *f) {return at_position(d,1,f);}
static int at_stop_stream(struct audio_dma_device *d,unsigned s)
{
    struct at_context *c=at_select(d);if(!c || !(c->prepared&(1u<<s)))return 0;
    int e=c->stream[s]->ops->trigger(c->stream[s],SNDRV_PCM_TRIGGER_STOP);if(e)return e;
    uint64_t end=audio_hw_deadline(d,500);
    do {
        unsigned a,b;
        if(!c->idle(c,s) && !c->position(c,s,&a)) {
            d->io.sleep(d->io.cookie,2);
            if(!c->idle(c,s) && !c->position(c,s,&b) && a==b)return 0;
        }
        d->io.sleep(d->io.cookie,1);
    }while((int64_t)(d->io.now(d->io.cookie)-end)<0);
    d->reason="dma_stop_unproved";return -EIO;
}
int at_halt(struct audio_dma_device *d)
{int e=at_stop_stream(d,0);if(!e)d->state.running=false;return e;}
void at_inhibit(struct audio_dma_device *d)
{
    struct at_context *c=at_context(d);
    if(c && (c->prepared&1)) (void)c->stream[0]->ops->trigger(c->stream[0],SNDRV_PCM_TRIGGER_STOP);
}
int at_start(struct audio_dma_device *d,bool proof)
{
    (void)proof;struct at_context *c=at_select(d);if(!c || d->state.quarantine)return -EIO;
    int e=at_stream_prepare(c,0);if(!e)e=c->stream[0]->ops->trigger(c->stream[0],SNDRV_PCM_TRIGGER_START);
    return e ? e : c->error;
}
static int at_capture_start(struct audio_dma_device *d)
{
    struct at_context *c=at_select(d);if(!c || d->state.quarantine)return -EIO;
    d->capture.rate=d->state.rate;
    int e=at_stream_prepare(c,1);if(!e)e=c->stream[1]->ops->trigger(c->stream[1],SNDRV_PCM_TRIGGER_START);
    return e ? e : c->error;
}
static int at_capture_halt(struct audio_dma_device *d) {return at_stop_stream(d,1);}
bool at_ack(struct audio_dma_device *d)
{
    struct at_context *c=at_context(d);if(!c || !c->interrupt)return false;
    unsigned off=d->kind==AUDIO_ES1370 || d->kind==AUDIO_ES1371 ? 4 : 0xb0;
    u32 status=audio_hw_read(d,off,4);
    if(status==UINT32_MAX || !(status&(off==4 ? 0x80000000u : 0x28u)))return false;
    d->midi_irq_only=off==4 && !(status&7);
    c->midi_rx_budget=128;c->midi_rx_poll=off==4;
    bool handled=c->interrupt(d->state.irq,c->irq_cookie)==IRQ_HANDLED;
    c->midi_rx_poll=false;return handled;
}
static bool at_dma_idle_proof(int handle,gen_t generation)
{
    for(unsigned n=0;at_contexts && n<AT_CONTEXTS;n++)for(unsigned i=0;i<AT_ALLOCATIONS;i++) {
        struct at_context *c=&at_contexts[n];
        if(c->owner && c->allocations[i].dma && c->allocations[i].claim==handle && c->allocations[i].generation==generation)
            return !c->owner->state.quarantine && !c->allocations[i].pin.ticket && c->dma_idle;
    }
    return false;
}
static int at_release(struct audio_dma_device *d)
{
    struct at_context *c=at_select(d);if(!c)return 0;if(d->state.quarantine)return -EIO;
    for(unsigned s=0;s<2;s++)if(at_stop_stream(d,s))return -EIO;
    if(c->quiesce && c->quiesce(c)) {d->reason="upstream_stop_unproved";return -EIO;}
    audio_pci_write(&d->io,&d->pci,4,d->command&~4u,2);
    if((audio_pci_read(&d->io,&d->pci,4)&0xffff)!=(d->command&~4u))return -EIO;
    c->dma_idle=true;
    /* Unpin every private DMA allocation before destructive cleanup. Failure
     * retains all pages, leases, and upstream state. No forced unpin. */
    for(unsigned i=0;i<AT_ALLOCATIONS;i++)if(c->allocations[i].pin.ticket) {
        struct mm_pin *p=&c->allocations[i].pin;
        if(mm_unpin && mm_unpin(p,p->generation))return -EIO;
        p->ticket=0;
    }
    for(unsigned s=0;s<2;s++)if(c->opened&(1u<<s)) {
        struct snd_pcm_substream *sub=c->stream[s];
        if(sub->ops->hw_free)(void)sub->ops->hw_free(sub);
        if(sub->ops->close)(void)sub->ops->close(sub);
        if(sub->runtime->private_free)sub->runtime->private_free(sub->runtime);
        sub->runtime->private_free=0;sub->runtime->private_data=0;
        c->opened&=~(1u<<s);c->prepared&=~(1u<<s);
    }
    if(c->card.private_free) {c->card.private_free(&c->card);c->card.private_free=0;}
    if(c->config_saved) {
        for(unsigned i=0;i<2;i++)audio_pci_write(&d->io,&d->pci,0x40+4*i,c->config[i],4);
        for(unsigned i=0;i<2;i++)if(audio_pci_read(&d->io,&d->pci,0x40+4*i)!=c->config[i])return -EIO;
    }
    for(unsigned i=0;i<AT_ALLOCATIONS;i++)if(c->allocations[i].dma && c->allocations[i].claim>=0) {
        int h=c->allocations[i].claim;gen_t g=c->allocations[i].generation;
        if(registry_quiesce(h,g,at_dma_idle_proof) || registry_release(h,g))return -EIO;
        c->allocations[i].claim=-1;
    }
    for(unsigned i=0;i<AT_ALLOCATIONS;i++)if(c->allocations[i].ptr) {
        if(c->allocations[i].dma) {
            for(unsigned j=0;j<c->allocations[i].pages;j++) {
                mm_free(c->allocations[i].phys+j*PAGE_SIZE,MM_DMA);audio.commitment_pages--;
            }
        }else at_free(c->allocations[i].ptr);
    }
    memset(c,0,sizeof(*c));if(at_active==c)at_set_active(0);return 0;
}
static int at_power(struct audio_dma_device *d)
{
    u32 status=audio_pci_read(&d->io,&d->pci,4);if(status==UINT32_MAX)return -ENODEV;
    if(!(status&(1u<<20)))return 0;
    unsigned next=audio_pci_read(&d->io,&d->pci,0x34)&0xfc;u32 seen[2]={0,0};
    for(unsigned n=0;next && n<48;n++) {
        if(next<0x40 || next>0xf8 || (seen[next/128]&(1u<<((next%128)/4))))return -ENODEV;
        seen[next/128]|=1u<<((next%128)/4);
        u32 cap=audio_pci_read(&d->io,&d->pci,next);if(cap==UINT32_MAX)return -ENODEV;
        if((cap&255)==1 && (audio_pci_read(&d->io,&d->pci,next+4)&3))return -ENODEV;
        next=(cap>>8)&0xfc;
    }
    return next ? -ENODEV : 0;
}
int at_prepare(struct audio_dma_device *d)
{
    if(!at_contexts)return -ENOMEM;
    struct at_context *c=at_select(d);
    if(c) {int e=at_release(d);if(e)return e;}
    if(!d->base || !d->phys || !d->pcm || (d->bytes!=64 && d->bytes!=256))return -EINVAL;
#ifndef CIUKI_AT_HOST
    if(!g_tsc_per_ms)return -ENODEV;
#endif
    int e=at_power(d);if(e){d->reason="power_state_unqualified";return e;}
    bool ens=d->kind==AUDIO_ES1370 || d->kind==AUDIO_ES1371;
    u32 run=audio_hw_read(d,ens ? 0 : 0x80,4);
    if(run==UINT32_MAX){d->reason="device_absent";return -ENODEV;}
    if(ens ? (run&0x7c)!=0 : run!=0 || audio_hw_read(d,0xb4,4)!=0 || audio_hw_read(d,0xc4,1)!=0) {
        d->reason="firmware_engine_active";return -EBUSY;
    }
    for(unsigned i=0;at_contexts && i<AT_CONTEXTS;i++)if(!at_contexts[i].owner){c=&at_contexts[i];break;}
    if(!c)return -EBUSY;
    c->owner=d;at_set_active(c);
    c->pci=(struct pci_dev){.dev={c},.irq=d->state.irq,.vendor=d->pci.vendor,.device=d->pci.device,
        .subsystem_vendor=d->pci.sub_vendor,.subsystem_device=d->pci.sub_device,.revision=d->pci.revision};
    c->card.dev=&c->pci.dev;
    if(!ens) {
        for(unsigned i=0;i<2;i++) {
            c->config[i]=audio_pci_read(&d->io,&d->pci,0x40+4*i);
            if(c->config[i]==UINT32_MAX){memset(c,0,sizeof(*c));at_set_active(0);return -ENODEV;}
        }
        c->config_saved=true;
    }
    d->touched=true;d->voice_restore=at_release;c->creating=true;
    e=d->kind==AUDIO_ES1370 ? at_create_ens1370(c) : d->kind==AUDIO_ES1371 ? at_create_ens1371(c) : at_create_trident(c);
    c->creating=false;
    if(!e && c->error)e=c->error;
    d->voice_codec_read=at_codec_read;d->voice_codec_write=at_codec_write;
    if(!e && c->ak) {
        memcpy(d->ak,c->ak->regs,sizeof(d->ak));d->codec_changed=true;
        e=at_mute(d,true);d->state.codec_id=0x414b4531;
    }else if(!e)e=audio_dma_codec_prepare(d,at_codec_read,at_codec_write);
    if(!e)e=at_stream_prepare(c,0);
    if(e){if(!d->reason)d->reason="upstream_initialization";return e;}
    static const struct audio_capture_ops ac97_capture={at_capture_start,at_capture_halt,at_capture_cursor,0};
    static const struct audio_capture_ops ak_capture={at_capture_start,at_capture_halt,at_capture_cursor,0};
    d->capture_source=c->ak ? at_source : 0;
    d->capture_ops=c->ak ? &ak_capture : &ac97_capture;d->state.rate=d->kind==AUDIO_ES1370 ? 44100 : AUDIO_RATE;d->reason=0;return 0;
}
int at_midi_open(struct audio_dma_device *d,const void *owner)
{
    struct at_context *c=at_select(d);
    if(!c || !c->midi_ops || !owner || !d->state.ready || d->state.quarantine)return -ENODEV;
    if(d->midi_owner)return -EBUSY;
    if(audio_hw_read(d,9,1)==0xff)return -ENODEV;
    uint32_t f=irq_save();int e=c->midi_ops->open(c->midi);
    if(!e)d->midi_owner=owner;irq_restore(f);return e;
}
bool at_midi_input_ready(struct audio_dma_device *d)
{
    struct at_context *c=at_select(d);
    return c && c->midi_input_ops && d->state.ready && !d->state.quarantine && audio_hw_read(d,9,1)!=0xff;
}
int at_midi_input_open(struct audio_dma_device *d,const void *owner)
{
    if(!owner || !at_midi_input_ready(d))return -ENODEV;
    struct at_context *c=at_select(d);uint32_t f=irq_save();
    int e=d->midi_input_owner ? -EBUSY : c->midi_input_ops->open(&c->midi_input);
    if(!e){d->midi_input_owner=owner;c->midi_input_ops->trigger(&c->midi_input,1);}
    irq_restore(f);return e;
}
int at_midi_input_read(struct audio_dma_device *d,const void *owner,uint8_t *bytes,unsigned count)
{
    if(!at_midi_input_ready(d) || d->midi_input_owner!=owner)return -ENODEV;
    struct at_context *c=at_select(d);uint32_t f=irq_save();
    (void)at_ack(d);
    struct snd_rawmidi_substream *s=&c->midi_input;
    if(count>s->count)count=s->count;
    for(unsigned i=0;i<count;i++)bytes[i]=s->buffer[(s->head+i)%sizeof(s->buffer)];
    s->head=(s->head+count)%sizeof(s->buffer);s->count-=count;irq_restore(f);return (int)count;
}
void at_midi_input_close(struct audio_dma_device *d,const void *owner)
{
    if(!d || !owner || d->midi_input_owner!=owner)return;
    struct at_context *c=at_select(d);
    uint32_t f=irq_save();
    if(!d->midi_input_suspended && c && c->midi_input_ops) {
        c->midi_input_ops->trigger(&c->midi_input,0);(void)c->midi_input_ops->close(&c->midi_input);
        c->midi_input.count=c->midi_input.head=0;
    }
    d->midi_input_owner=0;d->midi_input_started=false;d->midi_input_suspended=false;irq_restore(f);
}
int at_midi_write(struct audio_dma_device *d,const void *owner,u8 byte)
{
    struct at_context *c=at_select(d);if(!c || !c->midi_ops || !d->state.ready || d->state.quarantine || d->midi_owner!=owner)return -ENODEV;
    if(audio_hw_read(d,9,1)==0xff)return -ENODEV;
    uint32_t f=irq_save();int e=0;
    if(d->midi_count==sizeof(d->midi_tx))e=-EAGAIN;
    else {
        d->midi_tx[(d->midi_head+d->midi_count++)%sizeof(d->midi_tx)]=byte;
        c->midi_ops->trigger(c->midi,1);
    }
    irq_restore(f);return e;
}
void at_midi_close(struct audio_dma_device *d,const void *owner)
{
    struct at_context *c=at_select(d);if(!c || !c->midi_ops || !owner || d->midi_owner!=owner)return;
    uint32_t f=irq_save();d->midi_head=d->midi_count=0;irq_restore(f);
    for(unsigned channel=0;channel<16;channel++)for(unsigned control=0;control<2;control++) {
        (void)at_midi_write(d,owner,(u8)(0xb0|channel));
        (void)at_midi_write(d,owner,control ? 123 : 120);(void)at_midi_write(d,owner,0);
    }
    uint64_t end=audio_hw_deadline(d,100);
    while(d->midi_count && (int64_t)(d->io.now(d->io.cookie)-end)<0) {
        c->midi_ops->trigger(c->midi,1);d->io.sleep(d->io.cookie,1);
    }
    f=irq_save();c->midi_ops->trigger(c->midi,0);(void)c->midi_ops->close(c->midi);
    d->midi_owner=0;d->midi_count=d->midi_head=0;irq_restore(f);
}
