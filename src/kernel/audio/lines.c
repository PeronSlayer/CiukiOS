/* Device-dependent mixer lines. SPDX-License-Identifier: GPL-2.0-only
 * AC97 register semantics: Linux v6.12 include/sound/ac97/regs.h.
 * The caller holds audio.control; codec transactions use register_lock. */
#include <ciuki/kernel.h>
#include <ciuki/audio_backend.h>
#include <ciuki/cpu.h>
#include <ciuki/emu10k1.h>
#pragma weak audio_playback_device
static void line_defaults(void)
{
    if (audio.lines_initialized) return;
    for (unsigned i=1;i<=5;i++) audio.lines[i]=(struct ciuki_mixer_line){
        .version=1,.size=sizeof(struct ciuki_mixer_line),.line=i,.left=100,.right=100};
    for (unsigned i=0;i<4;i++) audio.recording[i]=(struct ciuki_mixer_line){
        .version=1,.size=sizeof(struct ciuki_mixer_line),.recording=1,.left=100,.right=100};
    audio.record_gain=100; audio.record_source=CIUKI_CAPTURE_MIC;
    audio.lines_initialized=true;
}
/* CT1745-compatible indexed mixers. IRQ exclusion protects the selector;
 * the sleepable register_lock serializes whole read/modify/write operations. */
static uint8_t native_mixer_read(struct audio_dma_device *d,unsigned reg)
{
    if(d->kind==AUDIO_ES1370)return d->ak[reg];
    unsigned select=d->kind==AUDIO_CMIPCI ? 0x23 : 4, data=d->kind==AUDIO_CMIPCI ? 0x22 : 5;
    uint32_t f=irq_save();audio_hw_write(d,select,reg,1);
    uint8_t value=audio_hw_read(d,data,1);irq_restore(f);return value;
}
static int native_mixer_write(struct audio_dma_device *d,unsigned reg,uint8_t value)
{
    if(d->kind==AUDIO_ES1370)return es1370_mixer_write(d,reg,value);
    unsigned select=d->kind==AUDIO_CMIPCI ? 0x23 : 4,data=d->kind==AUDIO_CMIPCI ? 0x22 : 5;
    uint32_t f=irq_save();audio_hw_write(d,select,reg,1);audio_hw_write(d,data,value,1);
    uint8_t got=audio_hw_read(d,data,1);irq_restore(f);return got==value ? 0 : -EIO;
}
/* Caller owns register_lock. Use the destination attenuator, so a mono
 * monitor source still follows both master channels independently. */
int audio_dma_master_locked(struct audio_dma_device *d,const struct ciuki_mixer_master *m)
{
    if(emu10k1_kind(d->kind))return emu10k1_master(d,m);
    static const uint16_t step2[32]={10000,7943,6310,5012,3981,3162,2512,1995,
        1585,1259,1000,794,631,501,398,316,251,200,158,126,100,79,63,50,40,32,25,20,16,13,10,8};
    static const uint16_t step15[32]={10000,8414,7079,5957,5012,4217,3548,2985,
        2512,2113,1778,1496,1259,1059,891,750,631,531,447,376,316,266,224,188,158,133,112,94,79,67,56,47};
    bool ak=d->kind==AUDIO_ES1370;
    bool ct=d->kind==AUDIO_SB16 || d->kind==AUDIO_CMIPCI;
    const struct ac97_codec_profile *p=d->codec.profile ? d->codec.profile : ac97_codec_lookup(d->state.codec_id);
    bool codec=d->codec_read && d->codec_write && p->master_mask;
    bool master_in_codec=ak || ct || codec;
    if(d==&audio_dma)audio.master_in_codec=master_in_codec;
    if(!master_in_codec)return 0;
    unsigned gain[2]={m->left,m->right},code[2];
    const uint16_t *table=codec ? step15 : step2;
    for(unsigned c=0;c<2;c++) {
        unsigned target=(d==&audio_dma && audio.master_in_hardware ? 100 : gain[c])*100,best=0,distance=UINT32_MAX;
        for(unsigned i=0;i<32;i++) {unsigned diff=table[i]>target ? table[i]-target : target-table[i];
            if(diff<distance){distance=diff;best=i;}}
        code[c]=best;
    }
    if(codec) {
        uint16_t old;int e=d->codec_read(d,2,&old);
        uint16_t v=(code[0]<<8)|code[1]|(m->mute ? p->master_mask&0x8080 : 0);
        if(!e)e=d->codec_write(d,2,(old&~p->master_mask)|(v&p->master_mask));
        if(!e && (d->codec.caps&0x10) && p->headphone_mask) {
            e=d->codec_read(d,4,&old);
            if(!e)e=d->codec_write(d,4,(old&~p->headphone_mask)|((v+p->headphone_unity)&p->headphone_mask));
        }
        if(!e)d->state.master=v;
        return e;
    }
    for(unsigned c=0;c<2;c++) {
        unsigned reg=ak ? c : 0x30+c;
        uint8_t old=native_mixer_read(d,reg);
        uint8_t v=ak ? (old&0x60)|code[c]|(m->mute ? 0x80 : 0) :
            (old&7)|((m->mute ? 0 : 31-code[c])<<3);
        int e=native_mixer_write(d,reg,v);if(e)return e;
    }
    d->state.master=(m->mute ? 0x8000 : 0)|(code[0]<<8)|code[1];
    return 0;
}
static int native_mixer_line(struct audio_dma_device *d,struct ciuki_mixer_line *r,bool set,const struct ciuki_mixer_master *master)
{
    static const uint8_t regs[]={0x36,0x38,0x3a},routes[]={6,24,1};
    bool ak=d->kind==AUDIO_ES1370;
    static const uint8_t akregs[]={6,8,14};
    unsigned line=r->line-CIUKI_MIXER_CD,reg=ak ? akregs[line] : regs[line],route=ak ? 0x10 : 0x3c;
    kmutex_lock(&d->register_lock);
    uint8_t left=native_mixer_read(d,reg),right=line==2 ? left : native_mixer_read(d,reg+1);
    uint8_t routing=native_mixer_read(d,route);int e=0;
    if(set) {
        bool hardware=audio.master_in_codec || audio.master_in_hardware;
        bool muted=r->mute || (!hardware && master->mute);
        unsigned left_gain=hardware ? r->left : r->left*(master->mute ? 0 : master->left)/100;
        unsigned right_gain=hardware ? r->right : r->right*(master->mute ? 0 : master->right)/100;
        if(!(d->mixer_native_mask&(1u<<line))) {
            d->mixer_native_saved[2*line]=left;d->mixer_native_saved[2*line+1]=right;
            d->mixer_native_mask|=1u<<line;
        }
        if(!d->mixer_switch_changed){d->mixer_switch_saved=routing;d->mixer_switch_changed=true;}
        e=native_mixer_write(d,reg,ak ? (left&0x60)|(muted ? 0x80 : 0)|((100-left_gain)*31/100) : (left&7)|(left_gain*31/100)<<3);
        if(!e && line!=2)e=native_mixer_write(d,reg+1,ak ? (right&0x60)|(muted ? 0x80 : 0)|((100-right_gain)*31/100) : (right&7)|(right_gain*31/100)<<3);
        if(!e)e=native_mixer_write(d,route,(routing&~routes[line])|(muted ? 0 : routes[line]));
    } else if(!(d->mixer_native_mask&(1u<<line))) {
        r->left=ak ? 100-(left&31)*100/31 : (left>>3)*100/31;
        r->right=ak ? 100-(right&31)*100/31 : (right>>3)*100/31;
        r->mute=!(routing&routes[line]) || (ak && (left&0x80));
    } else { r->left=audio.lines[r->line].left;r->right=audio.lines[r->line].right;r->mute=audio.lines[r->line].mute; }
    kmutex_unlock(&d->register_lock);return e;
}
static int microphone_boost(struct audio_dma_device *d,struct ciuki_mixer_line *r,bool set,bool codec)
{
    bool cmi=d->kind==AUDIO_CMIPCI,ak=d->kind==AUDIO_ES1370;
    bool available=audio.ready && !audio.error && !d->state.quarantine && (codec || cmi || ak);
    if(set && (!available || r->recording || r->selected || r->mute || r->available ||
        (r->left!=0 && r->left!=100) || r->right!=r->left))return available ? -EINVAL : -EOPNOTSUPP;
    if(!available){r->available=0;return 0;}
    kmutex_lock(&d->register_lock);int e=0;uint16_t old=0;
    if(ak)old=d->ak[0x19];else if(cmi)old=audio_hw_read(d,0x25,1);else e=d->codec_read(d,0x0e,&old);
    bool enabled=ak ? !!(old&1) : cmi ? !(old&1) : !!(old&0x40);
    if(!e && set) {
        if(!d->mixer_boost_changed){d->mixer_ac97_boost_saved=old;d->mixer_boost_changed=true;}
        uint16_t value=ak ? (old&~1u)|(r->left ? 1 : 0) : cmi ? (old&~1u)|(r->left ? 0 : 1) : (old&~0x40u)|(r->left ? 0x40 : 0);
        if(ak)e=es1370_mixer_write(d,0x19,value);
        else if(cmi){audio_hw_write(d,0x25,value,1);e=audio_hw_read(d,0x25,1)==value ? 0 : -EIO;}
        else e=d->codec_write(d,0x0e,value);
        if(!e)enabled=r->left!=0;
    }
    kmutex_unlock(&d->register_lock);
    if(!e)*r=(struct ciuki_mixer_line){.version=1,.size=sizeof(*r),.line=CIUKI_MIXER_MIC_BOOST,
        .left=enabled ? 100 : 0,.right=enabled ? 100 : 0,.available=1};
    return e;
}
/* AC97 2.1 tone control: 0..14 attenuator codes, 15 is bypass.
 * A single uniform fader owns one nibble; retain the other nibble and all
 * reserved bits. The reset capability bit is mandatory before accessing it. */
static int tone_control(struct audio_dma_device *d,struct ciuki_mixer_line *r,bool set,bool codec)
{
    bool available=codec && (d->codec.caps&4);
    if (r->recording || (set && (r->mute || r->selected || r->left!=r->right))) return -EINVAL;
    if (!available) {
        if (set) return -EOPNOTSUPP;
        *r=(struct ciuki_mixer_line){.version=1,.size=sizeof(*r),.line=r->line};
        return 0;
    }
    unsigned shift=r->line==CIUKI_MIXER_BASS ? 8 : 0;
    uint16_t mask=(uint16_t)(15u<<shift),old=0;
    kmutex_lock(&d->register_lock);
    int error=d->codec_read(d,8,&old);
    if (!error && set) {
        if (!d->mixer_tone_changed) { d->mixer_tone_saved=old; d->mixer_tone_value=old; d->mixer_tone_changed=true; }
        unsigned code=((100-r->left)*14+50)/100;
        uint16_t value=(uint16_t)((old&~mask)|(code<<shift));
        error=d->codec_write(d,8,value);
        if (!error) error=d->codec_read(d,8,&old); /* optional 3 dB resolution */
        if (!error) d->mixer_tone_value=old;
    }
    kmutex_unlock(&d->register_lock);
    if (!error) {
        unsigned code=(old>>shift)&15;
        unsigned level=code==15 ? 50 : 100-code*100/14;
        *r=(struct ciuki_mixer_line){.version=1,.size=sizeof(*r),.line=r->line,
            .left=level,.right=level,.available=1};
    }
    return error;
}
static int line_control(struct ciuki_mixer_line *r, bool set,const struct ciuki_mixer_master *master,bool reapply)
{
    if (!r || r->line<CIUKI_MIXER_WAVE || r->line>CIUKI_MIXER_TREBLE || r->recording>1 ||
        (r->recording && (r->line==CIUKI_MIXER_MIDI || r->line>=CIUKI_MIXER_MIC_BOOST))) return -EINVAL;
    if (set && (r->left>100 || r->right>100 || r->mute>1 || r->selected>1 || (!r->recording && r->selected) || r->available)) return -EINVAL;
    line_defaults();
    unsigned line=r->line, rec=r->recording;
    struct audio_dma_device *d=&audio_dma;
    if(rec && audio_capture_resolve){unsigned preferred_source=0;struct audio_dma_device *preferred=NULL;if(!audio_capture_resolve(0,&preferred,&preferred_source))d=preferred;}
    bool codec=(audio.ready || reapply) && !audio.error && d->codec_read && d->codec_write && !d->state.quarantine;
    if(line==CIUKI_MIXER_MIC_BOOST)return microphone_boost(d,r,set,codec);
    if(line>=CIUKI_MIXER_BASS)return tone_control(d,r,set,codec);
    bool native=d->kind==AUDIO_SB16 || d->kind==AUDIO_CMIPCI || d->kind==AUDIO_ES1370;
    bool available=rec ? d->capture_ops && (audio.ready || reapply) && !audio.error && !d->state.quarantine :
        line<=CIUKI_MIXER_CD ? (audio.ready || reapply) && !audio.error : (codec || (native && (audio.ready || reapply) && !audio.error && !d->state.quarantine));
    if (set && !available) return -EOPNOTSUPP;
    if (rec) {
        unsigned source=line==CIUKI_MIXER_MIC ? CIUKI_CAPTURE_MIC :
            line==CIUKI_MIXER_LINE ? CIUKI_CAPTURE_LINE : line==CIUKI_MIXER_CD ? CIUKI_CAPTURE_CD : CIUKI_CAPTURE_MIX;
        available=available && audio_capture_has_source(d,source);
        if (set && !available) return -EOPNOTSUPP;
        if (set) {
            /* Source/gain changes affect an active copied recording too. */
            if (r->selected && d->capture.generation) {
                int e=audio_capture_source(d,d->capture.generation,source); if (e) return e;
            }
            if (r->selected) audio.record_source=source;
            audio.recording[source]=*r;
            if (audio.record_source==source) audio.record_gain=r->mute ? 0 : (r->left+r->right)/2;
        }
        *r=(struct ciuki_mixer_line){.version=1,.size=sizeof(*r),.line=line,.recording=1,
            .left=audio.recording[source].left,.right=audio.recording[source].right,
            .mute=audio.recording[source].mute,
            .selected=audio.record_source==source,.available=available};
        return 0;
    }
    /* Digital CD and analog CD share the same visible column. PCM/MIDI
     * attenuation is applied before summation; analog inputs use codec regs. */
    if (line>=CIUKI_MIXER_CD && codec) {
        static const uint16_t regs[]={0,0,0,0x12,0x10,0x0e};
        uint16_t old; kmutex_lock(&d->register_lock);
        int e=d->codec_read(d,regs[line],&old);
        if (!e && set) {
            unsigned bit=1u<<(line-CIUKI_MIXER_CD);
            if (!(d->mixer_line_mask & bit)) {
                d->mixer_line_saved[line-CIUKI_MIXER_CD]=old;
                if(line==CIUKI_MIXER_MIC && d->mixer_boost_changed)
                    d->mixer_line_saved[2]=(old&~0x40u)|(d->mixer_ac97_boost_saved&0x40);
                d->mixer_line_mask |= bit; /* save before a possibly posted write */
            }
            unsigned left_gain=r->left,right_gain=r->right;
            if(!audio.master_in_codec && !audio.master_in_hardware) {
                left_gain=left_gain*(master->mute ? 0 : master->left)/100;
                right_gain=right_gain*(master->mute ? 0 : master->right)/100;
            }
            unsigned l=(100-left_gain)*31/100, right=(100-right_gain)*31/100;
            const struct ac97_codec_profile *profile=d->codec.profile ? d->codec.profile : ac97_codec_lookup(d->state.codec_id);
            uint16_t mask=line==CIUKI_MIXER_MIC ? 0x801f :
                (uint16_t)(0x9f1f | (profile->master_mask & 0x80));
            bool muted=r->mute || (!audio.master_in_codec && !audio.master_in_hardware && master->mute);
            uint16_t value=(old & ~mask) | (muted ? (mask & 0x8080) : 0) | right;
            if (line!=CIUKI_MIXER_MIC) value |= l<<8;
            e=d->codec_write(d,regs[line],value);
        }
        kmutex_unlock(&d->register_lock);
        if (e) return e;
        if (!set && line>CIUKI_MIXER_CD && !(d->mixer_line_mask&(1u<<(line-CIUKI_MIXER_CD)))) {
            audio.lines[line].left=100-((old>>8)&31)*100/31;
            audio.lines[line].right=100-(old&31)*100/31;
            if (line==CIUKI_MIXER_MIC) audio.lines[line].left=audio.lines[line].right;
            audio.lines[line].mute=!!(old&0x8000);
        }
    }
    if(line>=CIUKI_MIXER_CD && native && available) {
        int e=native_mixer_line(d,r,set,master);if(e)return e;
        if(!set)audio.lines[line]=*r;
    }
    if(set && line==CIUKI_MIXER_MIDI && audiomore_awe_ready(d)) {
        kmutex_lock(&d->register_lock);
        int e=native_mixer_write(d,0x34,r->mute ? 0 : (r->left*31/100)<<3);
        if(!e)e=native_mixer_write(d,0x35,r->mute ? 0 : (r->right*31/100)<<3);
        kmutex_unlock(&d->register_lock);if(e)return e;
    }
    if (set) audio.lines[line]=*r;
    *r=audio.lines[line]; r->available=available;
    return 0;
}

int audio_line_control(struct ciuki_mixer_line *r,bool set)
{ return line_control(r,set,&audio.master,false); }
int audio_lines_master(const struct ciuki_mixer_master *master)
{
    struct audio_dma_device *d=&audio_dma;
    if(!d->state.ready)return 0;
    for(unsigned i=CIUKI_MIXER_CD;i<=CIUKI_MIXER_MIC;i++) {
        unsigned bit=1u<<(i-CIUKI_MIXER_CD);
        if(!((d->mixer_line_mask|d->mixer_native_mask)&bit))continue;
        struct ciuki_mixer_line line=audio.lines[i];line.available=0;
        int e=line_control(&line,true,master,true);if(e)return e;
    }
    if (d->mixer_tone_changed && d->codec_read && d->codec_write && (d->codec.caps&4)) {
        kmutex_lock(&d->register_lock);uint16_t current=0;
        int e=d->codec_read(d,8,&current);
        uint16_t value=(current&~0x0f0fu)|(d->mixer_tone_value&0x0f0f);
        if (!e && value!=current) e=d->codec_write(d,8,value);
        kmutex_unlock(&d->register_lock);if(e)return e;
    }
    return 0;
}

int audio_lines_restore(void)
{
    struct audio_dma_device *d=&audio_dma;
    if(d->mixer_native_mask || d->mixer_switch_changed || d->mixer_boost_changed) {
        if(d->state.quarantine)return -EIO;
        kmutex_lock(&d->register_lock);int error=0;
        for(unsigned i=0;i<3 && !error;i++)if(d->mixer_native_mask&(1u<<i)) {
            unsigned reg=d->kind==AUDIO_ES1370 ? (i==2 ? 14 : 6+2*i) : 0x36+2*i;
            error=native_mixer_write(d,reg,d->mixer_native_saved[2*i]);
            if(!error && i!=2)error=native_mixer_write(d,reg+1,d->mixer_native_saved[2*i+1]);
            if(!error)d->mixer_native_mask&=~(1u<<i);
        }
        if(!error && d->mixer_switch_changed){error=native_mixer_write(d,d->kind==AUDIO_ES1370 ? 0x10 : 0x3c,d->mixer_switch_saved);if(!error)d->mixer_switch_changed=false;}
        if(!error && d->mixer_boost_changed) {
            if(d->kind==AUDIO_ES1370)error=es1370_mixer_write(d,0x19,d->mixer_ac97_boost_saved);
            else if(d->kind==AUDIO_CMIPCI){audio_hw_write(d,0x25,d->mixer_ac97_boost_saved,1);error=audio_hw_read(d,0x25,1)==d->mixer_ac97_boost_saved ? 0 : -EIO;}
            else {
                uint16_t current;error=d->codec_read(d,0x0e,&current);
                if(!error)error=d->codec_write(d,0x0e,(current&~0x40u)|(d->mixer_ac97_boost_saved&0x40));
            }
            if(!error)d->mixer_boost_changed=false;
        }
        kmutex_unlock(&d->register_lock);if(error)return error;
    }
    if (d->mixer_tone_changed) {
        if (!d->codec_write || d->state.quarantine) return -EIO;
        kmutex_lock(&d->register_lock);
        int e=d->codec_write(d,8,d->mixer_tone_saved);
        if (!e) d->mixer_tone_changed=false;
        kmutex_unlock(&d->register_lock);
        if (e) return e;
    }
    if (!d->mixer_line_mask) return 0;
    if (!d->codec_write || d->state.quarantine) return -EIO;
    static const uint16_t regs[]={0x12,0x10,0x0e};
    kmutex_lock(&d->register_lock); int e=0;
    for (unsigned i=3;i>0 && !e;i--) if (d->mixer_line_mask & (1u<<(i-1))) {
        e=d->codec_write(d,regs[i-1],d->mixer_line_saved[i-1]);
        if (!e) d->mixer_line_mask &= ~(1u<<(i-1));
    }
    kmutex_unlock(&d->register_lock); return e;
}

#include <ciuki/registry_value.h>
void audio_lines_load(struct vfs *v)
{
    line_defaults();
    if (!v || !kernel_registry_int) return;
    int32_t boost;
    if(kernel_registry_int(v,"System\\Audio","Source6",&boost)) {
        unsigned level=(uint32_t)boost&255;
        struct ciuki_mixer_line r={.version=1,.size=sizeof(r),.line=CIUKI_MIXER_MIC_BOOST,.left=level,.right=level};
        (void)audio_line_control(&r,true);
    }
    for (unsigned i=CIUKI_MIXER_BASS;i<=CIUKI_MIXER_TREBLE;i++) {
        char key[]="Source0";key[6]=(char)('0'+i);int32_t value;
        if (!kernel_registry_int(v,"System\\Audio",key,&value)) continue;
        unsigned left=(uint32_t)value&255,right=((uint32_t)value>>8)&255;
        if (((uint32_t)value>>16) || left>100 || left!=right) continue;
        struct ciuki_mixer_line r={.version=1,.size=sizeof(r),.line=i,.left=left,.right=right};
        (void)audio_line_control(&r,true);
    }
    for (unsigned i=1;i<=6;i++) {
        char key[16]="Source0";
        if (i==6) memcpy(key,"Recording",10); else key[6]=(char)('0'+i);
        int32_t packed;
        if (!kernel_registry_int(v,"System\\Audio",key,&packed)) continue;
        uint32_t value=(uint32_t)packed;
        unsigned line=i==6 ? value>>24 : i;
        if ((value & 0x00fe0000u) || (i<6 && (value>>24)) || line<1 || line>5 ||
            (i==6 && line==CIUKI_MIXER_MIDI) || (value&255)>100 || ((value>>8)&255)>100) continue;
        struct ciuki_mixer_line r={.version=1,.size=sizeof(r),.line=line,.recording=i==6,
            .left=value&255,.right=(value>>8)&255,.mute=(value>>16)&1,.selected=i==6};
        int e=audio_line_control(&r,true);
        if (e && e!=-EOPNOTSUPP) klog("[audio] source_preference=%u error=%d",i,e);
    }
}

/* Stable PCI identity (including BDF), not a generation or enumeration index.
 * The low three bits distinguish ports on the same admitted controller. */
static uint32_t device_endpoint_identity(const struct pci_func *p,unsigned kind,unsigned port)
{
    uint32_t h=2166136261u;
    const uint32_t parts[]={p->vendor,p->device,p->sub_vendor,p->sub_device,
        p->bus,p->dev,p->fn,kind};
    for (unsigned i=0;i<ARRAY_SIZE(parts);i++) h=(h^parts[i])*16777619u;
    return ((h&0x07ffffffu)<<3)|port;
}
static uint32_t endpoint_identity(unsigned port)
{ return device_endpoint_identity(&audio.backend_pci,audio.caps.backend,port); }
static bool endpoint_ready(void)
{ return audio.ready && !audio.error && !audio.quarantined && !audio_dma.state.quarantine; }
int audio_midi_port(uint32_t identity)
{
    bool automatic=!identity;
    if(!identity)identity=audio.defaults.midi;
    for(unsigned slot=0;slot<3;slot++){
        struct audio_dma_device *d=slot?(audio_playback_device?audio_playback_device(slot):NULL):&audio_dma;
        if(!d || !d->state.ready || d->state.quarantine || (d->kind!=AUDIO_ES1370 && d->kind!=AUDIO_ES1371 && !audiomore_midi_ready(d)))continue;
        uint32_t wanted=slot?device_endpoint_identity(&d->pci,d->kind,3):endpoint_identity(3);
        if(identity==wanted && endpoint_ready())return (int)slot+1;
    }
    return automatic || identity==endpoint_identity(2) ? 0 : -ENODEV;
}
unsigned audio_default_capture(void)
{
    if(audio_capture_resolve){struct audio_dma_device *device=NULL;unsigned source=0;if(!audio_capture_resolve(0,&device,&source))return source;}
    unsigned fallback=CIUKI_CAPTURE_MIC;
    bool found=false;
    for (unsigned source=0;source<=CIUKI_CAPTURE_MIX;source++) {
        if (!audio_capture_has_source(&audio_dma,source)) continue;
        if (!found) { fallback=source; found=true; }
        if (audio.defaults.capture==endpoint_identity(4+source)) return source;
    }
    return fallback;
}
int audio_defaults_control(struct ciuki_audio_defaults *r, bool set)
{
    if (!r || r->version!=1 || r->size!=sizeof(*r) || r->reserved ||
        (set && (r->playback>0x7fffffffu || r->capture>0x7fffffffu || r->midi>0x7fffffffu))) return -EINVAL;
    if (set) audio.defaults=*r; /* unavailable IDs survive, resolved only at open */
    *r=audio.defaults; r->version=1; r->size=sizeof(*r); return 0;
}
int audio_endpoint_control(struct ciuki_audio_endpoint *r)
{
    if (r->role>CIUKI_ENDPOINT_MIDI) return -EINVAL;
    if(r->role==CIUKI_ENDPOINT_PLAYBACK && audio_playback_enumerate)return audio_playback_enumerate(r);
    if(r->role==CIUKI_ENDPOINT_CAPTURE && audio_capture_enumerate)return audio_capture_enumerate(r);
    unsigned role=r->role,index=r->index,source=0;
    if (!endpoint_ready()) return -ENOENT;
    const char *name=audio.backend_name ? audio.backend_name : "System audio";
    uint32_t identity,flags=0,selected=1;
    if (role==CIUKI_ENDPOINT_CAPTURE) {
        if (!audio_dma.state.ready) return -ENOENT;
        unsigned at=0;
        for (;source<=CIUKI_CAPTURE_MIX;source++) {
            if (!audio_capture_has_source(&audio_dma,source)) continue;
            if (at++==index) break;
        }
        if (source>CIUKI_CAPTURE_MIX) return -ENOENT;
        static const char *const inputs[]={"Microphone","Line in","CD input","Stereo mix"};
        name=inputs[source]; identity=endpoint_identity(4+source);
        flags=CIUKI_ENDPOINT_GAIN; selected=source==audio_default_capture();
    } else {
        if (role==CIUKI_ENDPOINT_PLAYBACK) {if(index)return -ENOENT;identity=endpoint_identity(1);}
        else {
            unsigned physical=0;
            if(!index){identity=endpoint_identity(2);name="CiukiOS Wavetable Synth";}
            else {
                unsigned at=0;struct audio_dma_device *device=NULL;
                for(unsigned slot=0;slot<3;slot++){
                    struct audio_dma_device *d=slot?(audio_playback_device?audio_playback_device(slot):NULL):&audio_dma;
                    if(!d || !d->state.ready || d->state.quarantine || (d->kind!=AUDIO_ES1370 && d->kind!=AUDIO_ES1371 && !audiomore_midi_ready(d)))continue;
                    if(++at==index){device=d;physical=slot+1;break;}
                }
                if(!device)return -ENOENT;
                identity=physical==1?endpoint_identity(3):device_endpoint_identity(&device->pci,device->kind,3);
                *r=(struct ciuki_audio_endpoint){.version=1,.size=sizeof(*r),.role=role,.index=index,.identity=identity,.source=physical,.selected=(unsigned)audio_midi_port(0)==physical};
                ksnprintf(r->name,sizeof(r->name),"%s MIDI (%02x:%02x.%x)",device->kind==AUDIO_SB16 ? "EMU8000" : device->name ? device->name : "AudioPCI",device->pci.bus,device->pci.dev,device->pci.fn);return 0;
            }
            source=physical;selected=(unsigned)audio_midi_port(0)==physical;
        }
    }
    *r=(struct ciuki_audio_endpoint){.version=1,.size=sizeof(*r),.role=role,.index=index,
        .identity=identity,.source=source,.flags=flags,.selected=selected};
    size_t n=strlen(name); if (n>=sizeof(r->name)) n=sizeof(r->name)-1;
    memcpy(r->name,name,n); return 0;
}
