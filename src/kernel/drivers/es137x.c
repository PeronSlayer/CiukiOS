/* AudioPCI DAC2: AK4531 / ES1371 SRC + AC'97. No imported code.
 * Sources: docs/design/f4-audio-second-set.md. SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/audio_backend.h>
#define ES_DAC2_ENABLE (1u << 5)
#define ES_P2_IRQ (1u << 9)
#define ES_SRC_DISABLE (1u << 22)
#define ES_SRC_MASK (15u << 19)
static void es_midi_pump(struct audio_dma_device *);
bool es137x_match(const struct pci_func *p, enum audio_backend_kind *kind)
{
    if (p->class_code != 4 || p->subclass != 1 || p->vendor != 0x1274) return false;
    if (p->device == 0x5000) *kind = AUDIO_ES1370;
    else if (p->device == 0x1371 || p->device == 0x5880) *kind = AUDIO_ES1371;
    else return false;
    return true;
}
static int es_src_wait(struct audio_dma_device *d)
{ return audio_hw_wait(d, 0x10, 1u << 23, 0, 100); }
static int es_src_write(struct audio_dma_device *d, unsigned reg, unsigned data)
{
    int e = es_src_wait(d); if (e) return e;
    uint32_t state = audio_hw_read(d, 0x10, 4) & ES_SRC_MASK;
    audio_hw_write(d, 0x10, state | reg << 25 | 1u << 24 | (data & 0xffff), 4);
    return es_src_wait(d);
}
static int es_window_wait(struct audio_dma_device *d, uint32_t value)
{
    uint64_t end=audio_hw_deadline(d,100);
    unsigned polls=0;
    do {
        uint32_t state=audio_hw_read(d,0x10,4);
        if (state==UINT32_MAX) return -EIO;
        if ((state&0x00870000)==value) return 0;
        if (++polls%128==0) d->io.sleep(d->io.cookie,1);
    } while ((int64_t)(d->io.now(d->io.cookie)-end)<0);
    return -ETIMEDOUT;
}
static int es_codec_access(struct audio_dma_device *d, uint16_t reg, uint16_t *v, bool read)
{
    int e = audio_hw_wait(d, 0x14, 1u << 30, 0, 100);
    if (!e) e = es_src_wait(d);
    if (e) return e;
    uint32_t saved = audio_hw_read(d, 0x10, 4) & ES_SRC_MASK;
    audio_hw_write(d, 0x10, saved | 0x10000, 4);
    e = es_window_wait(d,0);
    if (!e) e = es_window_wait(d,0x10000);
    if (!e) audio_hw_write(d, 0x14, (uint32_t)reg << 16 | (read ? 1u << 23 : *v), 4);
    if (!e) e = es_src_wait(d);
    audio_hw_write(d, 0x10, saved, 4); /* always close the safe window */
    if (!e) e = audio_hw_wait(d, 0x14, (1u << 30) | (read ? 1u << 31 : 0), read ? 1u << 31 : 0, 100);
    if (!e && read) { *v = audio_hw_read(d, 0x14, 4); if (*v == 0xffff) e = -EIO; }
    return e;
}
int es137x_codec_read(struct audio_dma_device *d, uint16_t reg, uint16_t *v)
{ return es_codec_access(d,reg,v,true); }
int es137x_codec_write(struct audio_dma_device *d, uint16_t reg, uint16_t value)
{
    int e = es_codec_access(d,reg,&value,false);
    uint16_t got;
    if (!e) e = es137x_codec_read(d,reg,&got);
    const struct ac97_codec_profile *p=ac97_codec_lookup(d->state.codec_id);
    unsigned mask = reg == 0x26 ? 0xff00 : reg==0x2a ? 0x000f : reg == 2 ? p->master_mask : reg == 0x18 ? p->pcm_mask : reg==4 ? p->headphone_mask : 0xffff;
    if (!mask) mask=0x8000;
    return e ? e : ((got ^ value) & mask) ? -EIO : 0;
}
static int es_ak_write(struct audio_dma_device *d, unsigned reg, unsigned v)
{
    int e = audio_hw_wait(d, 4, 0x700, 0, 100);
    if (e) return e;
    audio_hw_write(d, 0x10, reg << 8 | v, 2);
    e = audio_hw_wait(d, 4, 0x700, 0, 100);
    if (!e) d->ak[reg] = v;
    return e;
}
int es1370_mixer_write(struct audio_dma_device *d,unsigned reg,unsigned value)
{ if(d->kind!=AUDIO_ES1370 || reg>=26 || value>255)return -EINVAL;return es_ak_write(d,reg,value); }
static int es_mute(struct audio_dma_device *d, bool mute)
{
    if (d->kind == AUDIO_ES1371) return audio_dma_codec_mute(d,mute,es137x_codec_write);
    int e = es_ak_write(d,0,mute ? 0x80 : 0);
    if (!e) e = es_ak_write(d,1,mute ? 0x80 : 0);
    if (!e) { d->state.master = mute ? 0x8000 : 0; d->state.pcm_volume = 0x0606; }
    return e;
}
static int es_cursor(struct audio_dma_device *d, unsigned *frame)
{
    uint32_t flags = irq_save();
    audio_hw_write(d, 0xc, 0xc, 4);
    uint32_t v = audio_hw_read(d, 0x3c, 4);
    irq_restore(flags);
    if (v == UINT32_MAX || (v & 0xffff) != AUDIO_HW_SLOTS * AUDIO_QUANTUM - 1) return -EIO;
    *frame = v >> 16;
    return *frame >= AUDIO_HW_SLOTS * AUDIO_QUANTUM ? -EIO : 0;
}
static void es_inhibit(struct audio_dma_device *d)
{ audio_hw_write(d, 0, d->control & ~ES_DAC2_ENABLE, 4); }
static int es_halt(struct audio_dma_device *d)
{
    es_inhibit(d);
    audio_hw_write(d,0x20,d->serial & ~ES_P2_IRQ,4);
    uint64_t end = audio_hw_deadline(d,500);
    do {
        uint32_t a=audio_hw_read(d,0x3c,4);
        if (!(audio_hw_read(d,0,4) & ES_DAC2_ENABLE) && a!=UINT32_MAX) {
            d->io.sleep(d->io.cookie,1);
            uint32_t b=audio_hw_read(d,0x3c,4);
            if (a==b) { d->state.running=false; return 0; }
        }
        d->io.sleep(d->io.cookie,1);
    } while ((int64_t)(d->io.now(d->io.cookie) - end) < 0);
    d->reason="dma_stop_unproved"; return -EIO;
}
static int es_start(struct audio_dma_device *d, bool proof)
{
    uint32_t flags=irq_save();
    audio_hw_write(d,0xc,0xc,4);
    audio_hw_write(d,0x38,d->phys,4);
    audio_hw_write(d,0x3c,AUDIO_HW_SLOTS * AUDIO_QUANTUM - 1,4);
    audio_hw_write(d,0x28,AUDIO_QUANTUM - 1,4); /* stereo frame count, not words */
    audio_hw_write(d,0x20,d->serial | (proof ? 0 : ES_P2_IRQ),4);
    audio_hw_write(d,0,d->control | ES_DAC2_ENABLE,4);
    unsigned got=audio_hw_read(d,0,4);
    irq_restore(flags);
    return (got & ES_DAC2_ENABLE) ? 0 : -EIO;
}
static bool es_ack(struct audio_dma_device *d)
{
    uint32_t status=audio_hw_read(d,4,4);
    d->midi_irq_only=false;
    if (status == UINT32_MAX || !(status & (d->midi_owner ? 10u : 2u))) return false;
    if((status&8) && d->midi_owner)es_midi_pump(d);
    if(status&2) {
        audio_hw_write(d,0x20,d->serial & ~ES_P2_IRQ,4);
        audio_hw_write(d,0x20,d->serial | ES_P2_IRQ,4);
    }else d->midi_irq_only=true;
    return true;
}
static int es_input_start(struct audio_dma_device *);
static int es_input_halt(struct audio_dma_device *);
static int es_input_cursor(struct audio_dma_device *,unsigned *);
/* Virtual record-select/gain pair saves all four AK4531 input switches;
 * these are not AC97 registers. Used only by the copied-input owner. */
static int es_ak_input_read(struct audio_dma_device *d,uint16_t reg,uint16_t *v)
{
    if(reg!=0x1a && reg!=0x1c)return -EINVAL;
    unsigned at=reg==0x1a ? 0x12 : 0x14;
    *v=d->ak[at]|(uint16_t)d->ak[at+1]<<8;return 0;
}
static int es_ak_input_write(struct audio_dma_device *d,uint16_t reg,uint16_t v)
{
    if(reg!=0x1a && reg!=0x1c)return -EINVAL;
    unsigned at=reg==0x1a ? 0x12 : 0x14;
    int e=es_ak_write(d,at,v&255);
    return e ? e : es_ak_write(d,at+1,v>>8);
}
static int es_ak_input_source(struct audio_dma_device *d,unsigned source)
{
    /* SW1: Mic bit0, CD L/R bits2/1, Line L/R bits4/3.
     * SW2 bit2 selects PCM. Preserve stereo orientation on both ADCs. */
    unsigned l=source==CIUKI_CAPTURE_MIC ? 1 : source==CIUKI_CAPTURE_LINE ? 16 : source==CIUKI_CAPTURE_CD ? 4 : 21;
    unsigned r=source==CIUKI_CAPTURE_MIC ? 1 : source==CIUKI_CAPTURE_LINE ? 8 : source==CIUKI_CAPTURE_CD ? 2 : 11;
    int e=es_ak_input_write(d,0x1a,l|(r<<8));
    return e ? e : es_ak_input_write(d,0x1c,source==CIUKI_CAPTURE_MIX ? 0x0404 : 0);
}
static int es_prepare(struct audio_dma_device *d)
{
    if ((d->command & 1) && (audio_hw_read(d,0,4) & 0x7c)) { d->reason="firmware_engine_active"; return -EBUSY; }
    d->touched=true;
    audio_pci_write(&d->io,&d->pci,4,(d->command | 1) & ~4u,2);
    if ((audio_pci_read(&d->io,&d->pci,4)&0xffff) != ((d->command|1u)&~4u)) return -EIO;
    d->control = d->kind == AUDIO_ES1370 ? (30u << 16) | 0x103 : 0;
    d->serial = (2u << 19) | 12;
    audio_hw_write(d,0,d->control,4); audio_hw_write(d,0x20,d->serial,4);
    int e=0;
    if (d->kind == AUDIO_ES1370) {
        /* Allocate phantom address inside the same pinned ring, distinct from
         * DAC2; Linux programs it for the ES1370 bus-master erratum. */
        audio_hw_write(d,0xc,0xd,4); audio_hw_write(d,0x38,d->phys,4); audio_hw_write(d,0x3c,0,4);
        e=es_ak_write(d,0x16,2); d->io.sleep(d->io.cookie,1);
        if (!e) e=es_ak_write(d,0x16,3);
        if (!e) e=es_ak_write(d,0x17,0);
        /* Mute external analog inputs; voice is the sole output source. */
        for (unsigned i=0; !e && i<26; i++) {
            if (i==0x16 || i==0x17) continue;
            unsigned v=i<2 ? 0x80 : i<4 ? 6 : i<16 ? 0x80 : i==0x11 ? 0x0c : 0;
            e=es_ak_write(d,i,v);
        }
        d->codec_changed=true; d->state.codec_id=0x414b4531; d->state.rate=44100;
        if (!e) e=es_mute(d,audio.master.mute);
        if(!e){d->voice_codec_read=es_ak_input_read;d->voice_codec_write=es_ak_input_write;d->capture_source=es_ak_input_source;}
    } else {
        if ((d->pci.device==0x5880 && d->pci.revision>=2 && d->pci.revision<=4) ||
            (d->pci.device==0x1371 && (d->pci.revision==7 || d->pci.revision==8))) {
            audio_hw_write(d,4,1u << 29,4); d->io.sleep(d->io.cookie,20);
        }
        audio_hw_write(d,0x18,0,4); /* legacy traps disabled */
        audio_hw_write(d,0,d->control | 1u << 14,4); d->io.sleep(d->io.cookie,1); audio_hw_write(d,0,d->control,4);
        e=es_src_wait(d);
        if (!e) audio_hw_write(d,0x10,ES_SRC_DISABLE,4);
        for (unsigned i=0; !e && i<128; i++) e=es_src_write(d,i,0);
        for (unsigned ch=0x70; !e && ch<=0x78; ch+=4) {
            e=es_src_write(d,ch,16u << 4);
            if (!e) e=es_src_write(d,ch+1,16u << 10);
            if (!e) e=es_src_write(d,ch+3,0);
        }
        /* DAC2 48k: freq=(48000<<15)/3000=0x80000; int=0x4000, frac=0. */
        for (unsigned i=0x6c; !e && i<=0x7f; i++)
            if (i==0x6c || i==0x6d || i>=0x7c) e=es_src_write(d,i,1u << 12);
        if (!e) audio_hw_write(d,0x10,0,4);
        d->io.sleep(d->io.cookie,750);
        if (!e) e=audio_dma_codec_prepare(d,es137x_codec_read,es137x_codec_write);
        d->state.rate=48000;
        /* Linux ES1371 SRC: rate 48k, n=16, truncm capped at 239. */
        if(!e)e=es_src_write(d,0x78,0x0100);
        if(!e)e=es_src_write(d,0x79,0x4000);
        if(!e)e=es_src_write(d,0x7b,0);
        if(!e)e=es_src_write(d,0x6c,0x1000);
        if(!e)e=es_src_write(d,0x6d,0x1000);
        if(!e){d->voice_codec_read=es137x_codec_read;d->voice_codec_write=es137x_codec_write;}
    }
    static const struct audio_capture_ops input={es_input_start,es_input_halt,es_input_cursor,0};
    if(!e)d->capture_ops=&input;
    if (e) { d->reason="codec_prepare"; return e; }
    audio_pci_write(&d->io,&d->pci,4,d->command | 5,2);
    return (audio_pci_read(&d->io,&d->pci,4)&0xffff)==(d->command|5u) ? 0 : -EIO;
}
const struct audio_dma_ops es137x_ops={es_prepare,es_start,es_halt,es_cursor,es_mute,es_ack,es_inhibit};

/* Firmware-active UARTs were refused at prepare; the admitted BAR/IRQ lease
 * owns this native UART. Poll TXRDY once per byte, never sleep in the mixer. */
int es137x_midi_open(struct audio_dma_device *d,const void *owner)
{
    if(d->kind!=AUDIO_ES1370 && d->kind!=AUDIO_ES1371)return audiomore_midi_open(d,owner);
    if(!owner || (d->kind!=AUDIO_ES1370 && d->kind!=AUDIO_ES1371))return -EOPNOTSUPP;
    kmutex_lock(&d->register_lock);
    int e=!d->state.ready || d->state.quarantine ? -ENODEV : d->midi_owner ? -EBUSY : 0;
    if(!e) {
        audio_hw_write(d,9,3,1);audio_hw_write(d,9,0,1); /* UART reset; no RX/TX interrupts */
        d->control|=8;audio_hw_write(d,0,audio_hw_read(d,0,4)|8,4);
        unsigned v=audio_hw_read(d,9,1);
        if(v==255){d->control&=~8u;audio_hw_write(d,0,audio_hw_read(d,0,4)&~8u,4);e=-ENODEV;}
        else d->midi_owner=owner;
    }
    kmutex_unlock(&d->register_lock);return e;
}
int es137x_midi_write(struct audio_dma_device *d,const void *owner,uint8_t byte)
{
    if(d->kind!=AUDIO_ES1370 && d->kind!=AUDIO_ES1371)return audiomore_midi_write(d,owner,byte);
    kmutex_lock(&d->register_lock);
    int e=d->midi_owner!=owner || !d->state.ready || d->state.quarantine ? -ENODEV : 0;
    if(!e) {
        unsigned status=audio_hw_read(d,9,1);
        if(status==255)e=-ENODEV;
        else if(d->midi_count==sizeof(d->midi_tx))e=-EAGAIN;
        else {
            uint32_t flags=irq_save();
            d->midi_tx[(d->midi_head+d->midi_count++)%sizeof(d->midi_tx)]=byte;
            es_midi_pump(d);irq_restore(flags);
        }
    }
    kmutex_unlock(&d->register_lock);return e;
}
/* IRQ context owns removal, threads publish with IF excluded. No sleeping,
 * allocations, codec locks or refill wake per transmitted MIDI byte. */
static void es_midi_pump(struct audio_dma_device *d)
{
    for(unsigned i=0;i<16 && d->midi_count;i++) {
        unsigned status=audio_hw_read(d,9,1);
        if(status==255 || !(status&2))break;
        audio_hw_write(d,8,d->midi_tx[d->midi_head],1);
        d->midi_head=(d->midi_head+1)%sizeof(d->midi_tx);d->midi_count--;
    }
    audio_hw_write(d,9,d->midi_count ? 0x20 : 0,1);
}
bool es137x_midi_pending(struct audio_dma_device *d,const void *owner)
{
    if(d->kind!=AUDIO_ES1370 && d->kind!=AUDIO_ES1371)return audiomore_midi_pending(d,owner);
    uint32_t f=irq_save();bool pending=d->midi_owner==owner && d->midi_count;
    irq_restore(f);return pending;
}
void es137x_midi_close(struct audio_dma_device *d,const void *owner)
{
    if(d->kind!=AUDIO_ES1370 && d->kind!=AUDIO_ES1371){audiomore_midi_close(d,owner);return;}
    kmutex_lock(&d->register_lock);
    if(d->midi_owner==owner) {
        uint32_t f=irq_save();audio_hw_write(d,9,0,1);
        d->midi_head=d->midi_count=0;irq_restore(f);
        if(!d->state.quarantine) {
            /* External notes outlive a process. Cancel sustain and sound on
             * every channel before relinquishing the shared UART. One
             * transaction deadline bounds a disconnected transmitter. */
            uint64_t end=audio_hw_deadline(d,100);bool ready=true;
            for(unsigned ch=0;ch<16 && ready;ch++)for(unsigned i=0;i<6;i++) {
                unsigned status;
                do {
                    status=audio_hw_read(d,9,1);
                    if(status==255 || (int64_t)(d->io.now(d->io.cookie)-end)>=0){ready=false;break;}
                    if(!(status&2))d->io.sleep(d->io.cookie,1);
                }while(!(status&2));
                if(!ready)break;
                const uint8_t stop[]={0xb0|ch,64,0,0xb0|ch,120,0};
                audio_hw_write(d,8,stop[i],1);
            }
        }
        d->midi_owner=0;d->control&=~8u;
        if(!d->state.quarantine){audio_hw_write(d,9,0,1);audio_hw_write(d,0,audio_hw_read(d,0,4)&~8u,4);}
    }
    kmutex_unlock(&d->register_lock);
}

/* ES1371 ADC is independent of DAC2. The selected AC97 input and gain use
 * the common saved-codec path. Capture is polled; no peer IRQ is enabled. */
static int es_input_cursor(struct audio_dma_device *d,unsigned *frame)
{
    uint32_t flags=irq_save();audio_hw_write(d,0xc,0xd,4);
    uint32_t value=audio_hw_read(d,0x34,4);irq_restore(flags);
    if(value==UINT32_MAX || (value&65535)!=AUDIO_HW_SLOTS*AUDIO_QUANTUM-1)return -EIO;
    *frame=value>>16;return *frame<AUDIO_HW_SLOTS*AUDIO_QUANTUM ? 0 : -EIO;
}
static int es_input_halt(struct audio_dma_device *d)
{
    uint32_t flags=irq_save();d->control&=~0x10u;
    /* Preserve the DAC2 engine even when capture stops first. */
    uint32_t current=audio_hw_read(d,0,4);audio_hw_write(d,0,current&~0x10u,4);irq_restore(flags);
    uint64_t end=audio_hw_deadline(d,100);
    do {
        unsigned a,b;
        if(!(audio_hw_read(d,0,4)&0x10) && !es_input_cursor(d,&a)) {
            d->io.sleep(d->io.cookie,1);
            if(!(audio_hw_read(d,0,4)&0x10) && !es_input_cursor(d,&b) && a==b)return 0;
        }
        d->io.sleep(d->io.cookie,1);
    }while((int64_t)(d->io.now(d->io.cookie)-end)<0);
    return -EIO;
}
static int es_input_start(struct audio_dma_device *d)
{
    d->capture.rate=d->state.rate;
    uint32_t current=audio_hw_read(d,0,4);
    if(current==UINT32_MAX || current&0x10){d->capture.running=false;return -EBUSY;}
    uint32_t flags=irq_save();audio_hw_write(d,0xc,0xd,4);
    audio_hw_write(d,0x30,d->capture.phys,4);
    audio_hw_write(d,0x34,AUDIO_HW_SLOTS*AUDIO_QUANTUM-1,4);
    audio_hw_write(d,0x2c,AUDIO_QUANTUM-1,4);
    d->serial=(d->serial&~0x8430u)|0x30; /* looping S16 stereo, polled ADC */
    uint32_t serial=audio_hw_read(d,0x20,4);
    audio_hw_write(d,0x20,(serial&~0x8430u)|0x30,4);
    d->control|=0x10;audio_hw_write(d,0,current|0x10,4);
    unsigned got=audio_hw_read(d,0,4);irq_restore(flags);
    return got!=UINT32_MAX && got&0x10 ? 0 : -EIO;
}
