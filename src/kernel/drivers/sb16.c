/* Firmware-assigned ISA SB16, DSP4 signed stereo auto-init DMA5.
 * Idle acquisition gives ADC16 DMA5 and DAC8 DMA1. Active DAC16 retains
 * ADC8 DMA1; never change a playing DAC format or share one DMA engine.
 * Creative Hardware Programming Guide sections 2-7, 6-3; Linux v6.12
 * sound/isa/sb/sb16_main.c duplex arbitration and DSP pause workaround.
 * SPDX-License-Identifier: GPL-2.0-only; docs/design/f4-audio-second-set.md. */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/audio_backend.h>
static uint8_t sb_mix_read(struct audio_dma_device *d, uint8_t reg)
{
    uint32_t f=irq_save(); audio_hw_write(d,4,reg,1);
    uint8_t v=audio_hw_read(d,5,1); irq_restore(f); return v;
}
static int sb_mix_write(struct audio_dma_device *d, uint8_t reg, uint8_t v)
{
    uint32_t f=irq_save(); audio_hw_write(d,4,reg,1); audio_hw_write(d,5,v,1);
    uint8_t got=audio_hw_read(d,5,1); irq_restore(f); return got==v ? 0 : -EIO;
}
static int sb_send(struct audio_dma_device *d, uint8_t command)
{
    uint64_t end=audio_hw_deadline(d,100);
    do {
        uint8_t v=audio_hw_read(d,0xc,1);
        if (v==0xff) return -EIO;
        if (!(v&0x80)) { audio_hw_write(d,0xc,command,1); return 0; }
        d->io.sleep(d->io.cookie,1);
    } while ((int64_t)(d->io.now(d->io.cookie)-end)<0);
    return -ETIMEDOUT;
}
static int sb_receive(struct audio_dma_device *d, uint8_t *value)
{
    uint64_t end=audio_hw_deadline(d,100);
    do {
        unsigned v=audio_hw_read(d,0xe,1);
        if (v==0xff) return -EIO;
        if (v&0x80) { *value=audio_hw_read(d,0xa,1); return 0; }
        d->io.sleep(d->io.cookie,1);
    } while ((int64_t)(d->io.now(d->io.cookie)-end)<0);
    return -ETIMEDOUT;
}
static int sb_reset(struct audio_dma_device *d)
{
    audio_hw_write(d,6,1,1); d->io.sleep(d->io.cookie,1); audio_hw_write(d,6,0,1);
    uint8_t v; int e=sb_receive(d,&v); return e ? e : v==0xaa ? 0 : -EIO;
}
static void sb_inhibit(struct audio_dma_device *d)
{ d->io.write(d->io.cookie,d->sb_playback8?0xa:0xd4,5,1); /* playback channel only */ }
static int sb_count(struct audio_dma_device *d, unsigned *words)
{
    /* Clear the shared flip-flop and take two agreeing full reads, bounded.
     * No status read (would clear every channel's terminal-count bits). */
    uint32_t f=irq_save(); unsigned previous=0x10000;
    for (unsigned i=0;i<8;i++) {
        d->io.write(d->io.cookie,0xd8,0,1);
        unsigned lo=d->io.read(d->io.cookie,0xc6,1), hi=d->io.read(d->io.cookie,0xc6,1);
        unsigned v=lo | hi<<8;
        if (v==previous && v<AUDIO_HW_BYTES/2) { *words=v+1; irq_restore(f); return 0; }
        previous=v;
    }
    irq_restore(f); return -EIO;
}
static int sb_byte_count(struct audio_dma_device *d,unsigned *bytes)
{
    uint32_t flags=irq_save();unsigned previous=65536;
    for(unsigned i=0;i<8;i++) {
        d->io.write(d->io.cookie,0xc,0,1);
        unsigned lo=d->io.read(d->io.cookie,3,1),hi=d->io.read(d->io.cookie,3,1);
        unsigned count=lo|(hi<<8);
        if(count==previous && count<AUDIO_HW_BYTES/2) {*bytes=count+1;irq_restore(flags);return 0;}
        previous=count;
    }
    irq_restore(flags);return -EIO;
}
static int sb_cursor(struct audio_dma_device *d, unsigned *frame)
{
    if(d->sb_playback8) {unsigned bytes;int e=sb_byte_count(d,&bytes);if(!e)*frame=(AUDIO_HW_BYTES/2-bytes)/2;return e;}
    unsigned words; int e=sb_count(d,&words);
    if (!e) *frame=(AUDIO_HW_BYTES/2-words)/2; /* stereo: two words/frame */
    return e;
}
static int sb_halt(struct audio_dma_device *d)
{
    sb_inhibit(d); /* mask is the DMA safety boundary, independent of DSP */
    int e=sb_send(d,d->sb_playback8?0xd0:0xd5); /* pause only the DAC precision */
    if (!e && !d->capture.running) e=sb_reset(d); /* reset would destroy active input */
    if (!e && d->capture.running)e=sb_send(d,d->sb_playback8?0xd6:0xd4); /* DSP4 duplex pause workaround */
    unsigned a,b;
    if (!e) e=sb_cursor(d,&a);
    if (!e) { d->io.sleep(d->io.cookie,1); e=sb_cursor(d,&b); if (!e && a!=b) e=-EIO; }
    if (!e) {
        (void)audio_hw_read(d,d->sb_playback8?0xe:0xf,1); d->state.running=false;
        if(!d->capture.running)d->sb_playback8=false;
    }
    else d->reason="dma_stop_unproved";
    return e;
}
static int sb_mute(struct audio_dma_device *d, bool mute)
{
    /* CT1745 attenuation at unity, master software gain. Zero is the
     * hardware path's maximum attenuation; DSP speaker-off also silences. */
    int e=sb_send(d,mute ? 0xd3 : 0xd1);
    for (unsigned i=0; !e && i<4; i++) e=sb_mix_write(d,0x30+i,mute ? 0 : 0xf8);
    if (!e) { d->state.master=mute ? 0x8000 : 0; d->state.pcm_volume=mute ? 0x8000 : 0; }
    return e;
}
static int sb_input_start(struct audio_dma_device *);
static int sb_input_halt(struct audio_dma_device *);
static int sb_input_cursor(struct audio_dma_device *,unsigned *);
static struct audio_frame sb_input_sample(struct audio_dma_device *,unsigned);
static int sb_input_read(struct audio_dma_device *d,uint16_t reg,uint16_t *v)
{
    if(reg!=0x1a && reg!=0x1c)return -EINVAL;
    unsigned at=reg==0x1a ? 0x3d : 0x3f;
    *v=sb_mix_read(d,at)|(uint16_t)sb_mix_read(d,at+1)<<8;return 0;
}
static int sb_input_write(struct audio_dma_device *d,uint16_t reg,uint16_t v)
{
    if(reg!=0x1a && reg!=0x1c)return -EINVAL;
    unsigned at=reg==0x1a ? 0x3d : 0x3f;
    int e=sb_mix_write(d,at,v&255);return e ? e : sb_mix_write(d,at+1,v>>8);
}
static int sb_input_source(struct audio_dma_device *d,unsigned source)
{
    unsigned left=source==CIUKI_CAPTURE_MIC ? 1 : source==CIUKI_CAPTURE_LINE ? 16 : source==CIUKI_CAPTURE_CD ? 4 : 85;
    unsigned right=source==CIUKI_CAPTURE_MIC ? 1 : source==CIUKI_CAPTURE_LINE ? 8 : source==CIUKI_CAPTURE_CD ? 2 : 43;
    int e=sb_input_write(d,0x1a,left|(right<<8));
    return e ? e : sb_input_write(d,0x1c,0); /* 0 dB ADC gain, separate from monitor */
}
int sb16_restore(struct audio_dma_device *d)
{
    int e=0;
    for (unsigned i=0; !e && i<6; i++) e=sb_mix_write(d,0x30+i,d->saved_mixer[i]);
    d->codec_changed=e!=0; return e;
}
/* CT1745 Synth Playback Volume (Linux v6.12 sb_mixer.c). AWE is
 * physically mixed beside the DAC, so the software MIDI gain alone cannot
 * control it. The original values remain in saved_mixer[4..5]. */
int sb16_midi_prepare(struct audio_dma_device *d)
{
 bool awe=audiomore_awe_ready(d);
 const struct ciuki_mixer_line *line=&audio.lines[CIUKI_MIXER_MIDI];
 unsigned left=audio.lines_initialized ? line->left : 100,right=audio.lines_initialized ? line->right : 100;
 bool mute=!awe || (audio.lines_initialized && line->mute);
 int e=sb_mix_write(d,0x34,mute ? 0 : (left*31/100)<<3);
 return e ? e : sb_mix_write(d,0x35,mute ? 0 : (right*31/100)<<3);
}
static int sb_prepare(struct audio_dma_device *d)
{
    if (!d->phys || d->phys>=0x1000000 || (d->phys & 0x7fff) ||
        d->phys>0x1000000u-AUDIO_HW_BYTES || (d->phys & 0x1ffff)+AUDIO_HW_BYTES>0x20000) return -EINVAL;
    if (sb_mix_read(d,0x80)!=2 || sb_mix_read(d,0x81)!=0x22 || (sb_mix_read(d,0x82)&7)) {
        d->reason="isa_resources_unqualified"; return -ENODEV;
    }
    d->sb_playback8=false;
    d->touched=true; sb_inhibit(d);
    int e=sb_reset(d);
    if (!e) e=sb_send(d,0xe1);
    if (!e) e=sb_receive(d,&d->dsp_major);
    if (!e) e=sb_receive(d,&d->dsp_minor);
    if (!e && d->dsp_major!=4) e=-ENODEV;
    if (e) { d->reason="dsp_identity"; return e; }
    for (unsigned i=0;i<6;i++) d->saved_mixer[i]=sb_mix_read(d,0x30+i);
    d->codec_changed=true;
    d->state.codec_id=(uint32_t)d->dsp_major<<8 | d->dsp_minor;
    d->state.rate=44100;
    e=sb16_midi_prepare(d);
    if (!e) e=sb_mute(d,audio.master.mute);
    /* Establish a readable DMA count for rollback even before the proof. */
    uint32_t f=irq_save(); d->io.write(d->io.cookie,0xd8,0,1);
    d->io.write(d->io.cookie,0xc6,0xff,1); d->io.write(d->io.cookie,0xc6,0x3f,1); irq_restore(f);
    static const struct audio_capture_ops input={sb_input_start,sb_input_halt,sb_input_cursor,sb_input_sample};
    if(!e){d->capture_ops=&input;d->capture_source=sb_input_source;d->voice_codec_read=sb_input_read;d->voice_codec_write=sb_input_write;}
    return e;
}
static int sb_start(struct audio_dma_device *d, bool proof)
{
    (void)proof;
    if(d->capture.running && d->capture.native16 && !d->sb_playback8)return -EBUSY;
    sb_inhibit(d);
    uint32_t flags=irq_save();
    if(d->sb_playback8) {
        d->io.write(d->io.cookie,0xc,0,1);d->io.write(d->io.cookie,0xb,0x59,1);
        d->io.write(d->io.cookie,0x83,d->phys>>16,1);
        d->io.write(d->io.cookie,2,d->phys&255,1);d->io.write(d->io.cookie,2,(d->phys>>8)&255,1);
        unsigned count=AUDIO_HW_BYTES/2-1;
        d->io.write(d->io.cookie,3,count&255,1);d->io.write(d->io.cookie,3,count>>8,1);
    }else {
        d->io.write(d->io.cookie,0xd8,0,1);
        d->io.write(d->io.cookie,0xd6,0x59,1);
        d->io.write(d->io.cookie,0x8b,(d->phys>>16)&0xfe,1);
        d->io.write(d->io.cookie,0xc4,(d->phys>>1)&255,1);
        d->io.write(d->io.cookie,0xc4,(d->phys>>9)&255,1);
        unsigned count=AUDIO_HW_BYTES/2-1;
        d->io.write(d->io.cookie,0xc6,count&255,1);d->io.write(d->io.cookie,0xc6,count>>8,1);
    }
    irq_restore(flags);
    int e=sb_mute(d,audio.master.mute);
    if(!e)e=audio_dma_master_locked(d,&audio.master);
    if (!e) e=sb_send(d,0x41); if (!e) e=sb_send(d,d->state.rate>>8); if (!e) e=sb_send(d,d->state.rate&255);
    /* DSP block counts words too: 256 stereo frames == 512 words. */
    if (!e) e=sb_send(d,d->sb_playback8?0xc6:0xb6); if (!e) e=sb_send(d,d->sb_playback8?0x20:0x30);
    if (!e) e=sb_send(d,0xff); if (!e) e=sb_send(d,1);
    if (!e) d->io.write(d->io.cookie,d->sb_playback8?0xa:0xd4,1,1);
    return e;
}
static bool sb_ack(struct audio_dma_device *d)
{
    unsigned status=sb_mix_read(d,0x82);
    if (!(status&3)) return false;
    if(status&1)(void)audio_hw_read(d,0xe,1);
    if(status&2)(void)audio_hw_read(d,0xf,1);
    return true;
}
static int sb_input_cursor(struct audio_dma_device *d,unsigned *frame)
{
    unsigned units;
    int e=d->capture.native16?sb_count(d,&units):sb_byte_count(d,&units);
    if(!e)*frame=(AUDIO_HW_BYTES/2-units)/2;
    return e;
}
static int sb_input_start(struct audio_dma_device *d)
{
    if(d->capture.phys>=0x1000000 || (d->capture.phys&0x7fff))return -EINVAL;
    d->capture.rate=44100;
    /* Only an empty, stopped DAC may change storage precision. Existing
     * published bytes and every active output timeline retain their format. */
    d->capture.native16=d->sb_playback8 || (!d->state.running && !d->state.published);
    if(d->capture.native16 && !d->sb_playback8) {
        d->sb_playback8=true;memset(d->pcm,128,AUDIO_HW_BYTES);
    }
    uint32_t f=irq_save();
    if(d->capture.native16) {
        d->io.write(d->io.cookie,0xd4,5,1);d->io.write(d->io.cookie,0xd8,0,1);d->io.write(d->io.cookie,0xd6,0x55,1);
        d->io.write(d->io.cookie,0x8b,(d->capture.phys>>16)&0xfe,1);
        d->io.write(d->io.cookie,0xc4,(d->capture.phys>>1)&255,1);d->io.write(d->io.cookie,0xc4,(d->capture.phys>>9)&255,1);
        unsigned count=AUDIO_HW_BYTES/2-1;
        d->io.write(d->io.cookie,0xc6,count&255,1);d->io.write(d->io.cookie,0xc6,count>>8,1);
    }else {
        d->io.write(d->io.cookie,0xa,5,1);d->io.write(d->io.cookie,0xc,0,1);d->io.write(d->io.cookie,0xb,0x55,1);
        d->io.write(d->io.cookie,0x83,d->capture.phys>>16,1);
        d->io.write(d->io.cookie,2,d->capture.phys&255,1);d->io.write(d->io.cookie,2,(d->capture.phys>>8)&255,1);
        unsigned count=AUDIO_HW_BYTES/2-1;
        d->io.write(d->io.cookie,3,count&255,1);d->io.write(d->io.cookie,3,count>>8,1);
    }
    irq_restore(f);
    int e=sb_send(d,0x42);if(!e)e=sb_send(d,44100>>8);if(!e)e=sb_send(d,44100&255);
    if(!e)e=sb_send(d,d->capture.native16?0xbe:0xce);if(!e)e=sb_send(d,d->capture.native16?0x30:0x20);
    if(!e)e=sb_send(d,0xff);if(!e)e=sb_send(d,1);
    if(!e)d->io.write(d->io.cookie,d->capture.native16?0xd4:0xa,1,1);
    return e;
}
static int sb_input_halt(struct audio_dma_device *d)
{
    d->io.write(d->io.cookie,d->capture.native16?0xd4:0xa,5,1);
    if(!(d->io.read(d->io.cookie,d->capture.native16?0xde:0xf,1)&2))return -EIO;
    int e=sb_send(d,d->capture.native16?0xd5:0xd0);
    if(!e && d->state.running)e=sb_send(d,d->capture.native16?0xd4:0xd6); /* DSP4 duplex pause workaround */
    unsigned a,b;if(!e)e=sb_input_cursor(d,&a);
    if(!e){d->io.sleep(d->io.cookie,2);e=sb_input_cursor(d,&b);if(!e && a!=b)e=-EIO;}
    if(!e)(void)audio_hw_read(d,d->capture.native16?0xf:0xe,1);
    if(!e && d->capture.native16 && !d->state.running && !d->state.published) {
        d->sb_playback8=false;memset(d->pcm,0,AUDIO_HW_BYTES);
    }
    return e;
}
static struct audio_frame sb_input_sample(struct audio_dma_device *d,unsigned at)
{
    if(d->capture.native16) {
        const volatile struct audio_frame *v=d->capture.pcm+at;
        return (struct audio_frame){v->left,v->right};
    }
    const volatile uint8_t *p=(const volatile uint8_t *)d->capture.pcm+at*2;
    return (struct audio_frame){((int)p[0]-128)*256,((int)p[1]-128)*256};
}
const struct audio_dma_ops sb16_ops={sb_prepare,sb_start,sb_halt,sb_cursor,sb_mute,sb_ack,sb_inhibit};
