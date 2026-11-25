/* SPDX-License-Identifier: GPL-2.0-only
 * Native fixed-rate AC97 binding for the complete controller units. Codec
 * vendor patches and analogue policy belong to the platform's tune hook;
 * an unavailable required quirk fails the context rather than being ignored.
 * Slots are leased and released explicitly, following Linux ac97_pcm.c. */
#include "internal.h"
static int codec_fail(int e)
{
    if(audioroute_active) {
        audioroute_active->failures++;
        if(!audioroute_active->error)audioroute_active->error=e;
    }
    return e;
}
int snd_ac97_bus(struct snd_card *card,int n,const struct snd_ac97_bus_ops *ops,void *private_data,struct snd_ac97_bus **out)
{
    if(!card || !ops || !ops->read || !ops->write || !out || n!=0)return -EINVAL;
    struct snd_ac97_bus *b=audioroute_alloc(sizeof(*b),true);if(!b)return -ENOMEM;
    b->card=card;b->clock=48000;b->ops=ops;b->private_data=private_data;
    spin_lock_init(&b->bus_lock);*out=b;return 0;
}
int snd_ac97_mixer(struct snd_ac97_bus *bus,struct snd_ac97_template *t,struct snd_ac97 **out)
{
    if(!bus || !t || !out || t->num>=4 || bus->codec[t->num])return -EINVAL;
    struct snd_ac97 *a=audioroute_alloc(sizeof(*a),true);if(!a)return -ENOMEM;
    a->bus=bus;a->private_data=t->private_data;a->private_free=t->private_free;
    a->pci=t->pci;a->num=t->num;a->addr=t->addr;a->scaps=t->scaps|AC97_SCAP_AUDIO;
    if(t->pci) {a->subsystem_vendor=t->pci->subsystem_vendor;a->subsystem_device=t->pci->subsystem_device;}
    if(bus->ops->wait)bus->ops->wait(a);
    u16 hi=bus->ops->read(a,AC97_VENDOR_ID1),lo=bus->ops->read(a,AC97_VENDOR_ID2);
    if(!hi || hi==0xffff || lo==0xffff) {audioroute_free(a);return -ENODEV;}
    a->id=(u32)hi<<16|lo;a->caps=bus->ops->read(a,AC97_RESET);a->ext_id=bus->ops->read(a,AC97_EXTENDED_ID);
    if(a->caps==0xffff || a->ext_id==0xffff) {audioroute_free(a);return -EIO;}
    /* Native contract is 48 kHz stereo. No optional DAC/rate is advertised
     * without its capability bit, even though the full controller has ops. */
    a->rates[AC97_RATES_FRONT_DAC]=SNDRV_PCM_RATE_48000;
    a->rates[AC97_RATES_ADC]=SNDRV_PCM_RATE_48000;
    if(a->ext_id&AC97_EI_VRM)a->rates[AC97_RATES_MIC_ADC]=SNDRV_PCM_RATE_48000;
    if(a->ext_id&AC97_EI_SPDIF)a->rates[AC97_RATES_SPDIF]=SNDRV_PCM_RATE_48000;
    mutex_init(&a->reg_mutex);mutex_init(&a->page_mutex);
    bus->codec[a->num]=a;*out=a;return 0;
}
const char *snd_ac97_get_short_name(struct snd_ac97 *a)
{return a ? ac97_codec_lookup(a->id)->name : "absent";}
u16 snd_ac97_read(struct snd_ac97 *a,u16 r)
{
    if(!a || r>0x7e || (r&1)) {(void)codec_fail(-EINVAL);return 0xffff;}
    return a->bus->ops->read(a,r);
}
void snd_ac97_write(struct snd_ac97 *a,u16 r,u16 v)
{
    if(!a || r>0x7e || (r&1)) {(void)codec_fail(-EINVAL);return;}
    struct audioroute_context *c=audioroute_active;
    if(c && c->platform.codec_save) {
        int e=c->platform.codec_save(c->platform.cookie,a,r);
        if(e) {(void)codec_fail(e);return;}
    }
    a->bus->ops->write(a,r,v);
}
void snd_ac97_write_cache(struct snd_ac97 *a,u16 r,u16 v)
{snd_ac97_write(a,r,v);if(a && r<=0x7e && !(r&1))a->regs[r]=v;}
int snd_ac97_update(struct snd_ac97 *a,u16 r,u16 v)
{
    u16 old=snd_ac97_read(a,r);if(old==0xffff)return codec_fail(-EIO);
    if(old==v)return 0;snd_ac97_write_cache(a,r,v);return 1;
}
int snd_ac97_update_bits(struct snd_ac97 *a,u16 r,u16 mask,u16 v)
{
    u16 old=snd_ac97_read(a,r);if(old==0xffff)return codec_fail(-EIO);
    u16 next=(old&~mask)|(v&mask);if(old==next)return 0;
    snd_ac97_write_cache(a,r,next);return 1;
}
int snd_ac97_tune_hardware(struct snd_ac97 *a,const struct ac97_quirk *q,const char *override)
{
    if(!a || !q || !audioroute_active)return -EINVAL;
    /* Module options are not public native controls. Refuse unknown overrides;
     * both complete drivers use their NULL module default. */
    if(override && strcmp(override,"-1") && strcmp(override,"default"))return codec_fail(-ENOTSUP);
    for(;q->subvendor;q++)if(q->subvendor==a->subsystem_vendor &&
        ((!q->mask && q->subdevice==a->subsystem_device) || q->subdevice==(q->mask&a->subsystem_device)) &&
        (!q->codec_id || q->codec_id==a->id)) {
        int e=audioroute_active->platform.tune(audioroute_active->platform.cookie,a,q->type);
        return e ? codec_fail(e) : 0;
    }
    return 0;
}
int snd_ac97_set_rate(struct snd_ac97 *a,int reg,unsigned rate)
{
    if(!a || rate!=48000)return -ENOTSUP;
    if(reg==AC97_SPDIF)return a->ext_id&AC97_EI_SPDIF ? 0 : -ENOTSUP;
    bool dac=reg==AC97_PCM_FRONT_DAC_RATE,adc=reg==AC97_PCM_LR_ADC_RATE;
    bool mic=reg==AC97_PCM_MIC_ADC_RATE && (a->ext_id&AC97_EI_VRM);
    if(!dac && !adc && !mic)return -ENOTSUP;
    /* VRA/VRM disabled means 48 kHz; optional rate registers may be absent. */
    if(!(a->ext_id&(mic?AC97_EI_VRM:AC97_EI_VRA)))return 0;
    snd_ac97_write_cache(a,(u16)reg,48000);
    return snd_ac97_read(a,(u16)reg)==48000 ? 0 : codec_fail(-EIO);
}
int snd_ac97_pcm_assign(struct snd_ac97_bus *bus,unsigned short count,const struct ac97_pcm *defs)
{
    if(!bus || !defs || !count || count>6 || !bus->codec[0] || bus->pcms)return -EINVAL;
    struct ac97_pcm *p=audioroute_array(count,sizeof(*p),true);if(!p)return -ENOMEM;
    for(unsigned i=0;i<count;i++) {
        p[i]=defs[i];p[i].bus=bus;
        unsigned slots=defs[i].r[0].slots;
        /* Keep only native front L/R (or the codec's real mic/SPDIF slots).
         * This never claims surround/DRA slots the native ABI cannot use. */
        if(p[i].spdif) {
            if(!(bus->codec[0]->ext_id&AC97_EI_SPDIF))slots=0;
        } else if(p[i].stream && slots==(1u<<AC97_SLOT_MIC)) {
            if(!(bus->codec[0]->ext_id&AC97_EI_VRM))slots=0;
        } else slots&=(1u<<AC97_SLOT_PCM_LEFT)|(1u<<AC97_SLOT_PCM_RIGHT);
        p[i].r[0].slots=(u16)slots;p[i].r[0].rslots[0]=(u16)slots;
        p[i].r[0].codec[0]=bus->codec[0];memset(&p[i].r[1],0,sizeof(p[i].r[1]));
        p[i].rates=slots?SNDRV_PCM_RATE_48000:0;
    }
    bus->pcms=p;bus->pcms_count=count;return 0;
}
int snd_ac97_pcm_open(struct ac97_pcm *p,unsigned rate,enum ac97_pcm_cfg cfg,unsigned short slots)
{
    if(!p || !p->bus || rate!=48000 || (cfg!=AC97_PCM_CFG_FRONT && cfg!=1) || !slots ||
       (slots&~p->r[0].slots) || p->aslots || !p->rates)return -EINVAL;
    struct snd_ac97_bus *b=p->bus;
    spin_lock(&b->bus_lock);
    if(b->used_slots[p->stream][0]&slots) {spin_unlock(&b->bus_lock);return -EBUSY;}
    b->used_slots[p->stream][0]|=slots;p->aslots=slots;spin_unlock(&b->bus_lock);
    int reg=p->spdif ? AC97_SPDIF : p->stream ? ((slots&(1u<<AC97_SLOT_MIC)) ? AC97_PCM_MIC_ADC_RATE : AC97_PCM_LR_ADC_RATE) : AC97_PCM_FRONT_DAC_RATE;
    int e=snd_ac97_set_rate(b->codec[0],reg,rate);
    if(e)snd_ac97_pcm_close(p);
    return e;
}
int snd_ac97_pcm_close(struct ac97_pcm *p)
{
    if(!p || !p->bus)return -EINVAL;
    spin_lock(&p->bus->bus_lock);
    p->bus->used_slots[p->stream][0]&=~p->aslots;p->aslots=0;
    spin_unlock(&p->bus->bus_lock);return 0;
}
int snd_ac97_pcm_double_rate_rules(struct snd_pcm_runtime *r)
{return r ? audioroute_noresample(r,48000) : -EINVAL;}
int snd_ac97_reset(struct snd_ac97 *a,bool warm,unsigned id,unsigned mask)
{
    if(!a)return -EINVAL;
    if(warm && a->bus->ops->warm_reset)a->bus->ops->warm_reset(a);
    else if(a->bus->ops->reset)a->bus->ops->reset(a);
    else return -ENOTSUP;
    unsigned actual=(u32)snd_ac97_read(a,AC97_VENDOR_ID1)<<16|snd_ac97_read(a,AC97_VENDOR_ID2);
    return actual && actual!=UINT32_MAX && (actual&mask)==(id&mask) ? 0 : -ENODEV;
}
