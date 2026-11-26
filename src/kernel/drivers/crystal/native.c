/* SPDX-License-Identifier: GPL-2.0-only */
#include "internal.h"
#include <ciuki/timing.h>
#define CRYSTAL_FRAMES (AUDIO_HW_SLOTS*AUDIO_QUANTUM)
bool crystal_match(const struct pci_func *p,enum audio_backend_kind *kind)
{
    if(p->vendor!=0x1013 || p->class_code!=4 || p->subclass!=1)return false;
    if(p->device==0x6005)*kind=AUDIO_CS4281;
    else if(p->device==0x6001 || p->device==0x6003 || p->device==0x6004)*kind=AUDIO_CS46XX;
    else return false;
    return true;
}
int crystal_resources(struct audio_dma_device *d)
{
    unsigned sizes[2]={4096,d->kind==AUDIO_CS4281?0x10000:0x40000};
    if(d->pci.header_type&0x7f)goto bars;
    for(unsigned i=0;i<2;i++) {
        u32 base=d->pci.bar[i];
        if(!base || (base&(sizes[i]-1)) || base>UINT32_MAX-sizes[i])goto bars;
    }
    if(d->pci.bar[0]<d->pci.bar[1]+sizes[1] && d->pci.bar[1]<d->pci.bar[0]+sizes[0])goto bars;
    if(!(d->command&2)) {d->reason="firmware_state_unreadable";return -ENODEV;}
    if(!audio_pci_routed(&d->io,&d->pci)) {d->reason="routing_unqualified";return -ENODEV;}
    /* Check the PCI power capability with a bounded, cycle-safe list walk.
     * Never poke a controller in D3 or infer PMCSR from an unrelated offset. */
    u32 status=audio_pci_read(&d->io,&d->pci,4);
    if(status==UINT32_MAX)return -EIO;
    if(status&(1u<<20)) {
        unsigned next=audio_pci_read(&d->io,&d->pci,0x34)&0xfc;
        u32 seen[2]={0,0};
        for(unsigned count=0;next && count<48;count++) {
            if(next<0x40 || next>0xfc || (seen[next/128]&(1u<<((next%128)/4))))goto bars;
            seen[next/128]|=1u<<((next%128)/4);
            u32 cap=audio_pci_read(&d->io,&d->pci,next);if(cap==UINT32_MAX)return -EIO;
            if((cap&255)==1 && next>0xf8)goto bars;
            if((cap&255)==1 && (audio_pci_read(&d->io,&d->pci,next+4)&3)) {
                d->reason="power_state_unqualified";return -ENODEV;
            }
            next=(cap>>8)&0xfc;
        }
        if(next)goto bars;
    }
    d->mmio_phys=d->pci.bar[0];return 0;
bars:d->reason="invalid_bars";return -ENODEV;
}
static struct snd_pcm_substream *crystal_stream(unsigned s)
{return crystal.pcm ? crystal.pcm->streams[s].substream : 0;}
static int crystal_codec_read(struct audio_dma_device *d,uint16_t r,uint16_t *v)
{
    if(crystal.owner!=d || !crystal.codec || r>0x7e || (r&1) || !v)return -EINVAL;
    *v=crystal.codec->bus->ops->read(crystal.codec,r);
    return *v==0xffff ? -EIO : 0;
}
static int crystal_codec_write(struct audio_dma_device *d,uint16_t r,uint16_t v)
{
    if(crystal.owner!=d || !crystal.codec || r>0x7e || (r&1))return -EINVAL;
    crystal.codec->bus->ops->write(crystal.codec,r,v);
    u16 got;int e=crystal_codec_read(d,r,&got);
    const struct ac97_codec_profile *p=ac97_codec_lookup(d->state.codec_id);
    unsigned mask=r==0x26?0xff00:r==0x2a?0x000f:r==2?p->master_mask:r==0x18?p->pcm_mask:r==4?p->headphone_mask:0xffff;
    return e ? e : ((got^v)&mask) ? -EIO : 0;
}
static int crystal_mute(struct audio_dma_device *d,bool mute)
{return audio_dma_codec_mute(d,mute,crystal_codec_write);}
static int crystal_open_stream(struct audio_dma_device *d,unsigned s)
{
    struct snd_pcm_substream *sub=crystal_stream(s);
    if(!sub || !sub->ops)return -EIO;
    crystal.allocating_stream=s;
    int e=sub->ops->open(sub);if(e)return e;
    crystal.opened|=1u<<s;
    struct snd_pcm_runtime *r=sub->runtime;
    r->format=SNDRV_PCM_FMTBIT_S16_LE;r->channels=2;r->rate=AUDIO_RATE;
    r->buffer_size=CRYSTAL_FRAMES;r->period_size=d->kind==AUDIO_CS46XX?512:AUDIO_QUANTUM;
    r->periods=CRYSTAL_FRAMES/r->period_size;
    r->dma_area=(u8 *)(s?d->capture.pcm:d->pcm);r->dma_addr=s?d->capture.phys:d->phys;r->dma_bytes=AUDIO_HW_BYTES;
    r->control->appl_ptr=0;
    /* With more than two periods Linux uses its indirect transfer path. */
    struct snd_pcm_hw_params params={AUDIO_RATE,r->period_size*4,r->periods,AUDIO_HW_BYTES};
    if(sub->ops->hw_params)e=sub->ops->hw_params(sub,&params);
    return e;
}
static int crystal_prepare_stream(struct audio_dma_device *d,unsigned s)
{
    if(!(crystal.opened&(1u<<s))) {int e=crystal_open_stream(d,s);if(e)return e;}
    struct snd_pcm_substream *sub=crystal_stream(s);
    sub->runtime->control->appl_ptr=0;
    sub->runtime->dma_area=(u8 *)(s?d->capture.pcm:d->pcm);
    sub->runtime->dma_addr=s?d->capture.phys:d->phys;
    sub->runtime->dma_bytes=AUDIO_HW_BYTES;
    int e=sub->ops->prepare(sub);
    if(!e)crystal.prepared|=1u<<s;
    return e;
}
static int crystal_raw_position(unsigned s,unsigned *position)
{
    if(crystal.owner->kind==AUDIO_CS46XX)return crystal46xx_position(&crystal,s,position);
    struct snd_pcm_substream *sub=crystal_stream(s);
    unsigned frame=sub->ops->pointer(sub);
    if(frame>=CRYSTAL_FRAMES)return -EIO;
    *position=frame*4;return 0;
}
static int crystal_stop_stream(struct audio_dma_device *d,unsigned s)
{
    if(crystal.owner!=d || !(crystal.prepared&(1u<<s)))return 0;
    struct snd_pcm_substream *sub=crystal_stream(s);
    int e=sub->ops->trigger(sub,SNDRV_PCM_TRIGGER_STOP);if(e)return e;
    uint64_t end=audio_hw_deadline(d,500);
    do {
        unsigned a,b;
        int idle=d->kind==AUDIO_CS46XX?crystal46xx_idle(&crystal,s):crystal4281_idle(&crystal,s);
        if(!idle && !crystal_raw_position(s,&a)) {
            d->io.sleep(d->io.cookie,2);
            idle=d->kind==AUDIO_CS46XX?crystal46xx_idle(&crystal,s):crystal4281_idle(&crystal,s);
            if(!idle && !crystal_raw_position(s,&b) && a==b)return 0;
        }
        d->io.sleep(d->io.cookie,1);
    } while((int64_t)(d->io.now(d->io.cookie)-end)<0);
    d->reason="dma_stop_unproved";return -EIO;
}
static void crystal_inhibit(struct audio_dma_device *d)
{
    if(crystal.owner!=d || !(crystal.prepared&1))return;
    if(d->kind==AUDIO_CS4281)crystal4281_inhibit(&crystal,0);
    else (void)crystal46xx_disable(&crystal,0);
}
static int crystal_halt(struct audio_dma_device *d)
{
    int e=crystal_stop_stream(d,0);
    if(!e)d->state.running=false;
    return e;
}
static int crystal_start(struct audio_dma_device *d,bool proof)
{
    int e=crystal_prepare_stream(d,0);if(e)return e;
    struct snd_pcm_substream *sub=crystal_stream(0);
    sub->runtime->control->appl_ptr=proof ? AUDIO_LEAD*AUDIO_QUANTUM : d->state.published*AUDIO_QUANTUM;
    if(sub->ops->ack && (e=sub->ops->ack(sub)))return e;
    crystal.observed[0]=d->io.now(d->io.cookie);
    return sub->ops->trigger(sub,SNDRV_PCM_TRIGGER_START);
}
static int crystal_position(struct audio_dma_device *d,unsigned s,unsigned *frame)
{
    if(crystal.owner!=d || !(crystal.prepared&(1u<<s)))return -EIO;
    uint64_t now=d->io.now(d->io.cookie);
    /* CS46xx's modulo hardware cursor wraps every 21.3 ms. A whole missed
     * revolution cannot be reconstructed from the larger software queue. */
    if(d->kind==AUDIO_CS46XX && now-crystal.observed[s]>=PAGE_SIZE*1000/(4*AUDIO_RATE)) {
        d->reason="crystal_service_deadline";return -EIO;
    }
    unsigned raw;int e=crystal_raw_position(s,&raw);if(e)return e;
    struct snd_pcm_substream *sub=crystal_stream(s);
    sub->runtime->control->appl_ptr=s?d->capture.consumed:
        d->proving ? AUDIO_LEAD*AUDIO_QUANTUM : d->state.published*AUDIO_QUANTUM;
    unsigned value=raw/4;
    if(d->kind==AUDIO_CS46XX && crystal46xx_transfer_position(&crystal,s,raw,&value))return -EIO;
    if(value>=CRYSTAL_FRAMES)return -EIO;
    crystal.observed[s]=now;*frame=value;return 0;
}
static int crystal_cursor(struct audio_dma_device *d,unsigned *frame)
{return crystal_position(d,0,frame);}
static int crystal_capture_cursor(struct audio_dma_device *d,unsigned *frame)
{return crystal_position(d,1,frame);}
static int crystal_capture_start(struct audio_dma_device *d)
{
    int e=crystal_prepare_stream(d,1);if(e)return e;
    crystal.observed[1]=d->io.now(d->io.cookie);
    return crystal_stream(1)->ops->trigger(crystal_stream(1),SNDRV_PCM_TRIGGER_START);
}
static int crystal_capture_halt(struct audio_dma_device *d)
{return crystal_stop_stream(d,1);}
static bool crystal_ack(struct audio_dma_device *d)
{
    if(crystal.owner!=d || !crystal.interrupt)return false;
    /* CS46xx HISR is read-to-clear: upstream must own the single snapshot
     * and its HICR EOI, including IRQ_NONE (docs/design/fx-irqack.md).
     * CS4281 qualifies HISR here and consumes DMA status through HDSR. */
    if(d->kind==AUDIO_CS4281) {
        u32 status=audio_hw_read(d,0,4);
        if(status==UINT32_MAX || !(status&0x7fffffff) || !(status&0x80000000u))return false;
    }
    return crystal.interrupt(d->state.irq,crystal.irq_cookie)==IRQ_HANDLED;
}
int crystal_release(struct audio_dma_device *d)
{
    if(crystal.owner!=d)return 0;
    if(d->state.quarantine)return -EIO;
    for(unsigned s=0;s<2;s++) if(crystal.prepared&(1u<<s)) {
        int e=crystal_stop_stream(d,s);if(e)return e;
    }
    /* Prove hardware shutdown and bus isolation while every callback/runtime
     * is still valid. A refused readback must retain the whole context. */
    int e=d->kind==AUDIO_CS4281 ? crystal4281_quiesce(&crystal) : crystal46xx_quiesce(&crystal);
    if(e) {d->reason="crystal_power_stop_unproved";return e;}
    audio_pci_write(&d->io,&d->pci,4,d->command&~4u,2);
    if((audio_pci_read(&d->io,&d->pci,4)&0xffff)!=(d->command&~4u)) {
        d->reason="crystal_busmaster_stop_unproved";return -EIO;
    }
    for(unsigned s=0;s<2;s++) if(crystal.opened&(1u<<s)) {
        struct snd_pcm_substream *sub=crystal_stream(s);
        if(sub->ops->hw_free)(void)sub->ops->hw_free(sub);
        (void)sub->ops->close(sub);
        if(sub->runtime->private_free)sub->runtime->private_free(sub->runtime);
        sub->runtime->private_free=0;sub->runtime->private_data=0;
        crystal.opened&=~(1u<<s);crystal.prepared&=~(1u<<s);
    }
    if(crystal.card.private_free) {
        crystal.card.private_free(&crystal.card);
        crystal.card.private_free=0;
    }
    if(crystal.clkrun_port) {
        d->io.write(d->io.cookie,crystal.clkrun_port,crystal.clkrun_saved,2);
        if(d->io.read(d->io.cookie,crystal.clkrun_port,2)!=crystal.clkrun_saved)return -EIO;
    }
    for(unsigned i=1;i<5;i++)if(crystal.mapping[i].ptr)
        vmm_revoke_mmio(crystal.mapping[i].ptr,crystal.mapping[i].size);
    for(unsigned i=0;i<CRYSTAL_ALLOCATIONS;i++)if(crystal.allocation[i].ptr)crystal_free(crystal.allocation[i].ptr);
    memset(&crystal,0,sizeof(crystal));return 0;
}
static int crystal_prepare(struct audio_dma_device *d)
{
    if(crystal.owner && crystal.owner!=d)return -EBUSY;
    if(crystal.owner==d) {int e=crystal_release(d);if(e)return e;}
    if(!d->mmio || !d->phys || !d->pcm || (d->kind==AUDIO_CS46XX && !d->desc_phys))return -EINVAL;
    if(!d->mmio_read && !g_tsc_per_ms)return -ENODEV;
    if(d->kind==AUDIO_CS4281) {
        for(unsigned i=0;i<4;i++) {
            u32 mode=audio_hw_read(d,0x150+i*8,4);
            if(mode==UINT32_MAX || (mode&0x30000000u)) {d->reason="firmware_dma_active";return -EBUSY;}
        }
    }
    crystal.owner=d;crystal.pci=(struct pci_dev){.dev={&crystal},.irq=d->state.irq,.vendor=d->pci.vendor,.device=d->pci.device};
    crystal.card.dev=&crystal.pci.dev;
    if(d->kind==AUDIO_CS46XX) {
        void *regs=crystal_map(&crystal.pci.dev,d->pci.bar[1]+0x30000,0x100);
        u32 control=regs ? crystal_readl(regs) : UINT32_MAX;
        if(control==UINT32_MAX || (control&1)) {
            if(regs)vmm_revoke_mmio(regs,0x100);
            memset(&crystal,0,sizeof(crystal));
            d->reason="firmware_dsp_active";return -EBUSY;
        }
    }
    crystal.initializing=true;d->touched=true;d->voice_restore=crystal_release;
    /* Claim/pin ownership has completed. Upstream may now program the device. */
    int e=d->kind==AUDIO_CS4281?crystal4281_create(&crystal):crystal46xx_create(&crystal);
    crystal.initializing=false;
    if(!e && crystal.error)e=crystal.error;
    if(!e) {
        /* Rollback may be needed inside codec_prepare. Install this MMIO
         * controller's callbacks before policy can mark the codec changed. */
        d->voice_codec_read=crystal_codec_read;d->voice_codec_write=crystal_codec_write;
        e=audio_dma_codec_prepare(d,crystal_codec_read,crystal_codec_write);
    }
    if(!e)e=crystal_prepare_stream(d,0);
    if(e) {if(!d->reason)d->reason="crystal_initialization";return e;}
    static const struct audio_capture_ops capture={crystal_capture_start,crystal_capture_halt,crystal_capture_cursor,0};
    d->capture_ops=&capture;
    d->state.rate=AUDIO_RATE;d->reason=0;crystal.live=true;return 0;
}
const struct audio_dma_ops crystal_ops={crystal_prepare,crystal_start,crystal_halt,crystal_cursor,crystal_mute,crystal_ack,crystal_inhibit};
