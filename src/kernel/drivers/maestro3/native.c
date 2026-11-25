/* SPDX-License-Identifier: GPL-2.0-only
 * Native transport over the unmodified Linux v6.12 Maestro3/Allegro unit.
 * Contract: docs/design/fx-audioqual-maestro3.md. The backend owns claims,
 * pins, the IRQ chain and the 32-slot software ring; upstream owns every
 * chip, ASSP kernel/minisrc, AC-link and amplifier register sequence. */
#include "internal.h"
#define MAESTRO3_FRAMES (AUDIO_HW_SLOTS*AUDIO_QUANTUM)
#define MAESTRO3_HOST_INT_CTRL 0x18
#define MAESTRO3_HOST_INT_STATUS 0x1a

/* Linux v6.12 snd_m3_ids: vendor ESS (125dh), class 0401h, eight devices.
 * The Allegro/Canyon3D-2 subset is selected inside upstream snd_m3_create. */
bool maestro3_match(const struct pci_func *p,enum audio_backend_kind *kind)
{
    if(p->vendor!=0x125d || p->class_code!=4 || p->subclass!=1)return false;
    switch(p->device) {
    case 0x1988: case 0x1989: case 0x1990: case 0x1992:
    case 0x1998: case 0x1999: case 0x199a: case 0x199b:
        *kind=AUDIO_MAESTRO3;return true;
    default:
        return false; /* 1968/1978 are es1968 (maestro.c); 1969 is Solo-1 */
    }
}
/* Linux enables the function in D0 before probing. Never program a function
 * that firmware left in D1-D3: the bounded capability walk refuses it. */
static int maestro3_power_state(struct audio_dma_device *d)
{
    u32 status=audio_pci_read(&d->io,&d->pci,4);
    if(status==UINT32_MAX)return -EIO;
    if(!(status&(1u<<20)))return 0;
    unsigned next=audio_pci_read(&d->io,&d->pci,0x34)&0xfc;
    u32 seen[2]={0,0};
    for(unsigned count=0;next && count<48;count++) {
        if(next<0x40 || next>0xf8 || (seen[next/128]&(1u<<((next%128)/4))))return -ENODEV;
        seen[next/128]|=1u<<((next%128)/4);
        u32 cap=audio_pci_read(&d->io,&d->pci,next);
        if(cap==UINT32_MAX)return -EIO;
        if((cap&255)==1 && (audio_pci_read(&d->io,&d->pci,next+4)&3)) {d->reason="power_state_unqualified";return -ENODEV;}
        next=(cap>>8)&0xfc;
    }
    return next ? -ENODEV : 0;
}
static struct snd_pcm_substream *maestro3_stream(unsigned s)
{return maestro3.pcm ? maestro3.pcm->streams[s].substream : 0;}
static int maestro3_codec_read(struct audio_dma_device *d,uint16_t r,uint16_t *v)
{
    if(maestro3.owner!=d || !maestro3.codec || r>0x7e || (r&1) || !v)return -EINVAL;
    *v=maestro3.codec->bus->ops->read(maestro3.codec,r);
    return *v==0xffff || maestro3.error ? -EIO : 0;
}
static int maestro3_codec_write(struct audio_dma_device *d,uint16_t r,uint16_t v)
{
    if(maestro3.owner!=d || !maestro3.codec || r>0x7e || (r&1))return -EINVAL;
    maestro3.codec->bus->ops->write(maestro3.codec,r,v);
    u16 got;int e=maestro3_codec_read(d,r,&got);
    const struct ac97_codec_profile *p=ac97_codec_lookup(d->state.codec_id);
    unsigned mask=r==0x26?0xff00:r==0x2a?0x000f:r==2?p->master_mask:r==0x18?p->pcm_mask:r==4?p->headphone_mask:0xffff;
    return e ? e : ((got^v)&mask) ? -EIO : 0;
}
static int maestro3_mute(struct audio_dma_device *d,bool mute)
{return audio_dma_codec_mute(d,mute,maestro3_codec_write);}
static int maestro3_open_stream(struct audio_dma_device *d,unsigned s)
{
    struct snd_pcm_substream *sub=maestro3_stream(s);
    if(!sub || !sub->ops)return -EIO;
    int e=sub->ops->open(sub);if(e)return e;
    maestro3.opened|=1u<<s;
    struct snd_pcm_runtime *r=sub->runtime;
    r->format=SNDRV_PCM_FORMAT_S16_LE;r->channels=2;r->rate=AUDIO_RATE;
    r->buffer_size=MAESTRO3_FRAMES;r->period_size=AUDIO_QUANTUM;r->periods=AUDIO_HW_SLOTS;
    r->dma_area=(u8 *)(s?d->capture.pcm:d->pcm);r->dma_addr=s?d->capture.phys:d->phys;r->dma_bytes=AUDIO_HW_BYTES;
    struct snd_pcm_hw_params params={AUDIO_RATE,AUDIO_QUANTUM*4,AUDIO_HW_SLOTS,AUDIO_HW_BYTES};
    return sub->ops->hw_params(sub,&params);
}
static int maestro3_prepare_stream(struct audio_dma_device *d,unsigned s)
{
    if(!(maestro3.opened&(1u<<s))) {int e=maestro3_open_stream(d,s);if(e)return e;}
    struct snd_pcm_substream *sub=maestro3_stream(s);
    struct snd_pcm_runtime *r=sub->runtime;
    u32 phys=s?d->capture.phys:d->phys;
    if(!phys || phys>0x0fffffffu-(AUDIO_HW_BYTES-1))return -EIO;
    if(r->dma_addr!=phys) {
        /* Capture pages are reallocated per open: rebind the upstream ring. */
        r->dma_area=(u8 *)(s?d->capture.pcm:d->pcm);r->dma_addr=phys;
        struct snd_pcm_hw_params params={AUDIO_RATE,AUDIO_QUANTUM*4,AUDIO_HW_SLOTS,AUDIO_HW_BYTES};
        int e=sub->ops->hw_params(sub,&params);if(e)return e;
    }
    int e=sub->ops->prepare(sub);
    if(!e && maestro3.error)e=maestro3.error;
    if(!e)maestro3.prepared|=1u<<s;
    return e;
}
static int maestro3_stop_stream(struct audio_dma_device *d,unsigned s)
{
    if(maestro3.owner!=d || !(maestro3.prepared&(1u<<s)))return 0;
    struct snd_pcm_substream *sub=maestro3_stream(s);
    int e=sub->ops->trigger(sub,SNDRV_PCM_TRIGGER_STOP);if(e)return e;
    uint64_t end=audio_hw_deadline(d,500);
    do {
        unsigned a,b;
        if(!maestro3_stream_idle(&maestro3,s) && !maestro3_hw_position(&maestro3,s,&a)) {
            d->io.sleep(d->io.cookie,2);
            if(!maestro3_stream_idle(&maestro3,s) && !maestro3_hw_position(&maestro3,s,&b) && a==b)return 0;
        }
        d->io.sleep(d->io.cookie,1);
    } while((int64_t)(d->io.now(d->io.cookie)-end)<0);
    d->reason="dma_stop_unproved";return -EIO;
}
static void maestro3_inhibit(struct audio_dma_device *d)
{
    /* IRQ context: one locked INSTANCE_READY/task write, no waits. */
    if(maestro3.owner!=d || !(maestro3.prepared&1))return;
    struct snd_pcm_substream *sub=maestro3_stream(0);
    (void)sub->ops->trigger(sub,SNDRV_PCM_TRIGGER_STOP);
}
static int maestro3_halt(struct audio_dma_device *d)
{
    int e=maestro3_stop_stream(d,0);
    if(!e)d->state.running=false;
    return e;
}
static int maestro3_start(struct audio_dma_device *d,bool proof)
{
    (void)proof; /* the cyclic ring has no application pointer register */
    int e=maestro3_prepare_stream(d,0);if(e)return e;
    struct snd_pcm_substream *sub=maestro3_stream(0);
    e=sub->ops->trigger(sub,SNDRV_PCM_TRIGGER_START);
    return !e && maestro3.error ? maestro3.error : e;
}
static int maestro3_position(struct audio_dma_device *d,unsigned s,unsigned *frame)
{
    if(maestro3.owner!=d || !(maestro3.prepared&(1u<<s)))return -EIO;
    unsigned bytes;int e=maestro3_hw_position(&maestro3,s,&bytes);
    if(e)return e;
    if(bytes/4>=MAESTRO3_FRAMES)return -EIO;
    *frame=bytes/4;return 0;
}
static int maestro3_cursor(struct audio_dma_device *d,unsigned *frame)
{return maestro3_position(d,0,frame);}
static int maestro3_capture_cursor(struct audio_dma_device *d,unsigned *frame)
{return maestro3_position(d,1,frame);}
static int maestro3_capture_start(struct audio_dma_device *d)
{
    int e=maestro3_prepare_stream(d,1);if(e)return e;
    struct snd_pcm_substream *sub=maestro3_stream(1);
    return sub->ops->trigger(sub,SNDRV_PCM_TRIGGER_START);
}
static int maestro3_capture_halt(struct audio_dma_device *d)
{return maestro3_stop_stream(d,1);}
static bool maestro3_ack(struct audio_dma_device *d)
{
    if(maestro3.owner!=d || !maestro3.interrupt)return false;
    /* Qualify an asserted source on this function before upstream's handler,
     * which writes the status back; a removed device reads all ones. */
    unsigned status=audio_hw_read(d,MAESTRO3_HOST_INT_STATUS,1);
    if(status==0xff || !status)return false;
    return maestro3.interrupt(d->state.irq,maestro3.irq_cookie)==IRQ_HANDLED;
}
static int maestro3_restore_config(struct audio_dma_device *d)
{
    if(!maestro3.config_valid)return 0;
    for(unsigned i=0;i<MAESTRO3_CONFIGS;i++)
        audio_pci_write(&d->io,&d->pci,maestro3_config_offsets[i],maestro3.config_saved[i],i ? 4 : 2);
    for(unsigned i=0;i<MAESTRO3_CONFIGS;i++) {
        u32 v=audio_pci_read(&d->io,&d->pci,maestro3_config_offsets[i]);
        if(i ? v!=maestro3.config_saved[i] : (v&0xffff)!=maestro3.config_saved[i])return -EIO;
    }
    return 0;
}
int maestro3_release(struct audio_dma_device *d)
{
    if(maestro3.owner!=d)return 0;
    if(d->state.quarantine)return -EIO;
    for(unsigned s=0;s<2;s++) if(maestro3.prepared&(1u<<s)) {
        int e=maestro3_stop_stream(d,s);if(e)return e;
    }
    for(unsigned s=0;s<2;s++) if(maestro3.opened&(1u<<s)) {
        struct snd_pcm_substream *sub=maestro3_stream(s);
        (void)sub->ops->hw_free(sub);
        (void)sub->ops->close(sub);
        maestro3.opened&=~(1u<<s);maestro3.prepared&=~(1u<<s);
    }
    /* Prove DSP reset and disabled interrupt sources while the context is
     * still valid; a refused readback retains everything for quarantine. */
    int e=maestro3_quiesce(&maestro3);
    if(e) {d->reason="maestro3_dsp_stop_unproved";return e;}
    if(maestro3_restore_config(d)) {d->reason="maestro3_config_restore_unproved";return -EIO;}
    for(unsigned i=0;i<MAESTRO3_ALLOCATIONS;i++)if(maestro3.allocation[i].ptr)maestro3_free(maestro3.allocation[i].ptr);
    memset(&maestro3,0,sizeof(maestro3));return 0;
}
static int maestro3_prepare(struct audio_dma_device *d)
{
    if(maestro3.owner && maestro3.owner!=d)return -EBUSY;
    if(maestro3.owner==d) {int e=maestro3_release(d);if(e)return e;}
    if(!d->base || !d->phys || !d->pcm || d->bytes!=MAESTRO3_PORTS)return -EINVAL;
    int e=maestro3_power_state(d);if(e)return e;
    if(audio_hw_read(d,MAESTRO3_HOST_INT_CTRL,2)==0xffff) {d->reason="maestro3_absent";return -ENODEV;}
    maestro3.owner=d;
    for(unsigned i=0;i<MAESTRO3_CONFIGS;i++) {
        u32 v=audio_pci_read(&d->io,&d->pci,maestro3_config_offsets[i]);
        if(v==UINT32_MAX) {memset(&maestro3,0,sizeof(maestro3));d->reason="firmware_state_unreadable";return -ENODEV;}
        maestro3.config_saved[i]=i ? v : (v&0xffff);
    }
    maestro3.config_valid=true;
    maestro3.pci=(struct pci_dev){.dev={&maestro3},.irq=d->state.irq,.vendor=d->pci.vendor,.device=d->pci.device,
        .subsystem_vendor=d->pci.sub_vendor,.subsystem_device=d->pci.sub_device,
        .class=(u32)d->pci.class_code<<16 | (u32)d->pci.subclass<<8 | d->pci.prog_if};
    maestro3.card.dev=&maestro3.pci.dev;
    maestro3.initializing=true;d->touched=true;d->voice_restore=maestro3_release;
    /* Claim/pin ownership has completed. Upstream may now program the chip. */
    e=maestro3_create(&maestro3);
    maestro3.initializing=false;
    if(!e && maestro3.error)e=maestro3.error;
    if(!e) {
        d->voice_codec_read=maestro3_codec_read;d->voice_codec_write=maestro3_codec_write;
        e=audio_dma_codec_prepare(d,maestro3_codec_read,maestro3_codec_write);
    }
    if(!e)e=maestro3_prepare_stream(d,0);
    if(e) {if(!d->reason)d->reason="maestro3_initialization";return e;}
    static const struct audio_capture_ops capture={maestro3_capture_start,maestro3_capture_halt,maestro3_capture_cursor,0};
    d->capture_ops=&capture;
    d->state.rate=AUDIO_RATE;d->reason=0;maestro3.live=true;return 0;
}
const struct audio_dma_ops maestro3_ops={maestro3_prepare,maestro3_start,maestro3_halt,maestro3_cursor,maestro3_mute,maestro3_ack,maestro3_inhibit};
