/* fx-midisf: the CiukiOS Wavetable Synth renderer. TinySoundFont runs once,
 * in the desktop's MIDI worker, at the Windows 98 software synthesizer's
 * budget: 22.05 kHz stereo and 32 voices (Microsoft GS Wavetable SW Synth
 * MIDIOUTCAPS: MOD_SWSYNTH, 32 voices/notes). Each kernel source (a native
 * MIDI stream or a DOS VM) owns 16 TinySoundFont channels with its own
 * running status, SysEx state, master volume and stream/VM volume.
 * Message semantics follow sdk/win32/audio/synth.c (fx-bc-ax9: SoundFont
 * 2.01 8.4.3/8.4.4 vibrato modulators, RP-015 Reset All Controllers, GM/GS
 * resets, GM Master Volume). SPDX-License-Identifier: MIT */
#include "midi_synth.h"
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#define TSF_NO_STDIO
#define TSF_STATIC
#define TSF_CIUKI_S16
#define TSF_CIUKI_MODULATORS
#define TSF_IMPLEMENTATION
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#include "../../sdk/win32/audio/tsf/tsf.h"
#pragma GCC diagnostic pop
#include "sf3_decode.h"
_Static_assert(sizeof(struct tsf_region)<=SF_REGION_BYTES,"SoundFont admission estimate: region");
_Static_assert(sizeof(struct tsf_preset)<=SF_PRESET_BYTES,"SoundFont admission estimate: preset");
#define TAIL_FRAMES (MS_RATE*2u)        /* reverb/chorus decay after the last voice */
#define CHEAP_BLOCKS 200u               /* ~2.3 s of cheap blocks restore one voice */
struct source {
    unsigned status,count,data[2],left,right,master,sysex_count;
    int in_sysex,initialized;
    uint8_t sysex[16],modulation[16],pressure[16];
};
/* Freeverb-style network at 22.05 kHz (comb/allpass lengths halved from
 * Jezar's 44.1 kHz tunings), integer arithmetic, one per output channel. */
#define COMBS 4u
#define ALLPASSES 2u
static const unsigned comb_len[COMBS]={558,594,638,678},allpass_len[ALLPASSES]={278,220};
#define SPREAD 12u
#define CHORUS_LEN 1024u
struct reverb {
    int32_t comb[2][COMBS][678+SPREAD],allpass[2][ALLPASSES][278+SPREAD],damp[2][COMBS];
    unsigned comb_at[2][COMBS],allpass_at[2][ALLPASSES];
};
struct ms_engine {
    tsf *font;
    void *expanded_bank;
    struct source source[CIUKI_SYNTH_SOURCES];
    struct sf_options options;
    struct ms_cost cost;
    struct reverb reverb;
    int32_t chorus[CHORUS_LEN][2];
    unsigned chorus_at,lfo,tail,cheap;
};
struct ms_engine *ms_create(void)
{
    struct ms_engine *s=calloc(1,sizeof(*s));
    if(s){sf_options_default(&s->options);s->cost.cap=MS_VOICES;}
    return s;
}
void ms_destroy(struct ms_engine *s) {if(s){if(s->font)tsf_close(s->font);free(s->expanded_bank);free(s);}}
static void source_init(struct source *p) {*p=(struct source){.left=100,.right=100,.master=16383};}
static void effects_clear(struct ms_engine *s)
{memset(&s->reverb,0,sizeof(s->reverb));memset(s->chorus,0,sizeof(s->chorus));s->tail=0;}
int ms_load(struct ms_engine *s,const void *data,unsigned bytes,uint64_t available)
{
    struct sf_info info;int e=sf_validate(data,bytes,available,&info);if(e)return e;
    void *expanded=NULL;unsigned expanded_bytes=0;
    e=sf_expand(data,bytes,&expanded,&expanded_bytes,sf3_decode);if(e)return e;
    tsf *next=tsf_load_memory(expanded ? expanded : data,(int)(expanded ? expanded_bytes : bytes));
    if(!next){free(expanded);return -ENOMEM;}
    tsf_set_output(next,TSF_STEREO_INTERLEAVED,MS_RATE,-6);
    if(!tsf_set_max_voices(next,MS_VOICES)) {tsf_close(next);free(expanded);return -ENOMEM;}
    if(s->font)tsf_close(s->font);
    free(s->expanded_bank);s->expanded_bank=expanded;
    s->font=next;
    for(unsigned i=0;i<CIUKI_SYNTH_SOURCES;i++)source_init(&s->source[i]);
    effects_clear(s);s->cost.cap=MS_VOICES;s->cheap=0;
    return 0;
}
void ms_options(struct ms_engine *s,const struct sf_options *o)
{
    if(!o->reverb && !o->chorus)effects_clear(s);
    s->options=*o;
}
static int channel(struct ms_engine *s,unsigned c)
{ return s->font->channels && c<(unsigned)s->font->channels->channelNum; }
/* TinySoundFont's channel volume: the CC7 x CC11 cubic curve times the
 * source's GM master volume, balanced by its stream/VM left/right volume. */
static void gain_channel(struct ms_engine *s,unsigned c)
{
    if(!channel(s,c))return;
    struct tsf_channel *ch=&s->font->channels->channels[c];struct source *p=&s->source[c/16];
    float pan=ch->midiPan/16383.0f,l=p->left/100.0f,r=p->right/100.0f;
    float energy=(1.0f-pan)*l*l+pan*r*r;
    float midi=(ch->midiVolume/16383.0f)*(ch->midiExpression/16383.0f);
    tsf_channel_set_volume(s->font,(int)c,TSF_POWF(midi,3.0f)*(p->master/16383.0f)*TSF_SQRTF(energy));
    tsf_channel_set_pan(s->font,(int)c,energy>0.0f ? pan*r*r/energy : pan);
}
static void vibrato(struct ms_engine *s,unsigned c)
{
    if(channel(s,c))s->font->channels->channels[c].vibratoCents=
        50.0f*s->source[c/16].modulation[c%16]/127.0f+50.0f*s->source[c/16].pressure[c%16]/127.0f;
}
static void reset_source(struct ms_engine *s,unsigned source)
{
    for(int v=0;v<s->font->voiceNum;v++)
        if(s->font->voices[v].playingPreset!=-1 && s->font->voices[v].playingChannel/16==(int)source)tsf_voice_kill(&s->font->voices[v]);
    unsigned left=s->source[source].left,right=s->source[source].right;
    source_init(&s->source[source]);s->source[source].left=left;s->source[source].right=right;
    for(unsigned c=source*16;c<source*16+16 && channel(s,c);c++) {
        tsf_channel_midi_control(s->font,(int)c,121,0); /* TinySoundFont's full reset: volume, pan, bank, RPNs */
        tsf_channel_set_sustain(s->font,(int)c,0);
        tsf_channel_set_presetnumber(s->font,(int)c,0,c%16==9);tsf_channel_set_pitchwheel(s->font,(int)c,8192);
        vibrato(s,c);gain_channel(s,c);
    }
}
/* The oldest sounding voice: the soft polyphony cap and the CPU guard. */
static struct tsf_voice *oldest(struct ms_engine *s)
{
    struct tsf_voice *old=NULL;
    for(int i=0;i<s->font->voiceNum;i++) {
        struct tsf_voice *v=&s->font->voices[i];
        if(v->playingPreset!=-1 && v->ampenv.parameters.release!=0.0f && (!old || v->playIndex<old->playIndex))old=v;
    }
    if(!old)for(int i=0;i<s->font->voiceNum;i++)
        if(s->font->voices[i].playingPreset!=-1 && (!old || s->font->voices[i].playIndex<old->playIndex))old=&s->font->voices[i];
    return old;
}
static void data_step(struct ms_engine *s,unsigned c,int up)
{
    if(!channel(s,c))return;
    struct tsf_channel *ch=&s->font->channels->channels[c];
    unsigned rpn=ch->midiRPN,value,step=rpn==1 ? 1 : 128;
    float fraction=ch->tuning-(float)(int)ch->tuning;
    if(rpn>2)return;
    if(rpn==0) {int cents=(int)((ch->pitchRange-(float)(int)ch->pitchRange)*100.0f+0.5f);value=(unsigned)(int)ch->pitchRange*128u+(unsigned)(cents>99 ? 99 : cents);}
    else if(rpn==1) {int fine=8192+(int)(fraction*8192.0f+(fraction<0 ? -0.5f : 0.5f));value=(unsigned)(fine<0 ? 0 : fine>16383 ? 16383 : fine);}
    else {int coarse=(int)ch->tuning+64;value=(unsigned)(coarse<0 ? 0 : coarse>127 ? 127 : coarse)<<7;}
    if(up && value<=16383-step)value+=step;else if(!up && value>=step)value-=step;else return;
    tsf_channel_midi_control(s->font,(int)c,6,(int)(value>>7));
    if(rpn!=2)tsf_channel_midi_control(s->font,(int)c,38,(int)(value&127));
}
static void message(struct ms_engine *s,unsigned source,unsigned status,unsigned a,unsigned b)
{
    unsigned c=source*16+(status&15),op=status>>4;struct source *p=&s->source[source];
    if(!p->initialized) {
        /* First use of this source: TinySoundFont grows its channel table. */
        if(!tsf_channel_init(s->font,(int)(source*16+15)))return;
        for(unsigned k=source*16;k<source*16+16;k++)
            (void)tsf_channel_set_presetnumber(s->font,(int)k,0,k%16==9);
        for(unsigned k=source*16;k<source*16+16;k++)gain_channel(s,k);
        p->initialized=1;
    }
    switch(op) {
    case 8: tsf_channel_note_off(s->font,(int)c,(int)a);break;
    case 9:
        if(!b){tsf_channel_note_off(s->font,(int)c,(int)a);break;}
        while((unsigned)tsf_active_voice_count(s->font)>=s->cost.cap) {
            struct tsf_voice *v=oldest(s);if(!v)break;
            tsf_voice_kill(v);s->cost.steals++;
        }
        tsf_channel_note_on(s->font,(int)c,(int)a,b/127.0f);break;
    case 10: break; /* polyphonic pressure: no SoundFont 2.01 default modulator */
    case 11:
        if(a==1){p->modulation[c%16]=(uint8_t)b;vibrato(s,c);}
        else if(a==121) {
            /* RP-015: performance controllers only; never volume, pan, bank,
             * program or the registered parameters. */
            p->modulation[c%16]=p->pressure[c%16]=0;vibrato(s,c);
            tsf_channel_set_pitchwheel(s->font,(int)c,8192);tsf_channel_set_sustain(s->font,(int)c,0);
            tsf_channel_midi_control(s->font,(int)c,11,127);tsf_channel_midi_control(s->font,(int)c,43,127);
            tsf_channel_midi_control(s->font,(int)c,101,127);tsf_channel_midi_control(s->font,(int)c,100,127);
        }else if(a==96 || a==97)data_step(s,c,a==96);
        else if(a>=124)tsf_channel_note_off_all(s->font,(int)c); /* mode changes: all notes off */
        else tsf_channel_midi_control(s->font,(int)c,(int)a,(int)b);
        gain_channel(s,c);break;
    case 12: tsf_channel_set_presetnumber(s->font,(int)c,(int)a,c%16==9);break;
    case 13: p->pressure[c%16]=(uint8_t)a;vibrato(s,c);break;
    case 14: tsf_channel_set_pitchwheel(s->font,(int)c,(int)(a|(b<<7)));break;
    }
}
static void sysex(struct ms_engine *s,unsigned source)
{
    struct source *p=&s->source[source];const uint8_t *x=p->sysex;unsigned n=p->sysex_count;
    /* GM System On/Off (7E dd 09 01/02): reset. */
    if(n==4 && x[0]==0x7e && x[2]==9 && (x[3]==1 || x[3]==2)){reset_source(s,source);return;}
    /* GM Master Volume (7F dd 04 01 ll mm). */
    if(n==6 && x[0]==0x7f && x[2]==4 && x[3]==1) {
        p->master=x[4]|(unsigned)x[5]<<7;
        for(unsigned c=source*16;c<source*16+16;c++)gain_channel(s,c);
        return;
    }
    /* Roland GS reset (41 dd 42 12 40 00 7F 00 cs) and Yamaha XG System On (43 1n 4C 00 00 7E 00). */
    static const uint8_t gs[]={0x41,0,0x42,0x12,0x40,0x00,0x7f,0x00},xg[]={0x43,0,0x4c,0x00,0x00,0x7e,0x00};
    if(n==9 && !memcmp(x,gs,1) && !memcmp(x+2,gs+2,6)){reset_source(s,source);return;}
    if(n==7 && x[0]==0x43 && (x[1]&0xf0)==0x10 && !memcmp(x+2,xg+2,5))reset_source(s,source);
}
void ms_event(struct ms_engine *s,const struct ciuki_synth_event *e)
{
    if(!s || !s->font || e->source>=CIUKI_SYNTH_SOURCES)return;
    struct source *p=&s->source[e->source];
    if((e->byte&0xffff0000u)==CIUKI_SYNTH_GAIN) {
        unsigned l=(e->byte>>8)&255,r=e->byte&255;if(l>100 || r>100 || (e->byte&0xffff0000u)!=CIUKI_SYNTH_GAIN)return;
        p->left=l;p->right=r;
        for(unsigned c=e->source*16;c<e->source*16+16;c++)gain_channel(s,c);
        return;
    }
    if(e->byte>CIUKI_SYNTH_CLOSE)return;
    if(e->byte>=CIUKI_SYNTH_RESET) {
        reset_source(s,e->source);
        if(e->byte==CIUKI_SYNTH_CLOSE)source_init(p); /* the next owner starts at full volume */
        return;
    }
    unsigned b=e->byte;
    if(b>=0xf8){if(b==0xff)reset_source(s,e->source);return;} /* real time: never ends running status */
    if(p->in_sysex) {
        if(b<128) {
            /* Only short universal/GS/XG messages matter; a longer one is
             * consumed whole and ignored (count saturates past the buffer). */
            if(p->sysex_count<sizeof(p->sysex))p->sysex[p->sysex_count]=(uint8_t)b;
            if(p->sysex_count<=sizeof(p->sysex))p->sysex_count++;
            return;
        }
        p->in_sysex=0;
        if(b==0xf7){if(p->sysex_count<=sizeof(p->sysex))sysex(s,e->source);return;}
        /* any other status byte ends the SysEx and is processed below */
    }
    if(b&128) {
        if(b==0xf0){p->in_sysex=1;p->sysex_count=0;p->status=0;return;}
        p->status=b<0xf0 ? b : 0;p->count=0;return; /* system common clears running status */
    }
    if(!p->status)return;
    p->data[p->count++]=b;unsigned need=(p->status&0xe0)==0xc0 ? 1 : 2;
    if(p->count==need){message(s,e->source,p->status,p->data[0],need==2 ? p->data[1] : 0);p->count=0;}
}
static int16_t clip(int32_t v) {return v>32767 ? 32767 : v< -32768 ? -32768 : (int16_t)v;}
static int32_t reverb_sample(struct reverb *r,unsigned c,int32_t in)
{
    int32_t out=0;
    for(unsigned k=0;k<COMBS;k++) {
        unsigned len=comb_len[k]+(c ? SPREAD : 0),at=r->comb_at[c][k];
        int32_t y=r->comb[c][k][at];
        r->damp[c][k]=(y*3+r->damp[c][k])/4;                 /* damping 0.25 */
        r->comb[c][k][at]=in/8+r->damp[c][k]*3/4;            /* room 0.75 */
        r->comb_at[c][k]=at+1==len ? 0 : at+1;out+=y;
    }
    for(unsigned k=0;k<ALLPASSES;k++) {
        unsigned len=allpass_len[k]+(c ? SPREAD : 0),at=r->allpass_at[c][k];
        int32_t b=r->allpass[c][k][at];r->allpass[c][k][at]=out+b/2;out=b-out;
        r->allpass_at[c][k]=at+1==len ? 0 : at+1;
    }
    return out/6; /* a sustained input settles near a third of the dry level */
}
unsigned ms_render(struct ms_engine *s,int16_t *out,unsigned frames)
{
    if(!s || !s->font || !frames || frames>MS_BLOCK)return 0;
    unsigned voices=(unsigned)tsf_active_voice_count(s->font);
    int effects=s->options.reverb || s->options.chorus;
    if(!voices && !s->tail)return 0;
    if(voices)s->tail=effects ? TAIL_FRAMES : 0;
    s->cost.frames+=frames;s->cost.voice_frames+=(uint64_t)frames*voices;s->cost.voices=voices;
    tsf_render_short(s->font,out,(int)frames,0);
    for(unsigned i=0;i<frames;i++) {
        int32_t dry[2]={out[2*i],out[2*i+1]},wet[2]={0,0};
        if(s->options.reverb)for(unsigned c=0;c<2;c++)wet[c]+=reverb_sample(&s->reverb,c,dry[c]);
        if(s->options.chorus) {
            /* 0.4 Hz triangle between 10 and 25 ms, opposite phases per side. */
            unsigned span=331,tri=s->lfo<span ? s->lfo : 2*span-s->lfo;
            for(unsigned c=0;c<2;c++) {
                unsigned delay=220+(c ? span-tri : tri);
                wet[c]+=s->chorus[(s->chorus_at+CHORUS_LEN-delay)%CHORUS_LEN][c]/3;
                s->chorus[s->chorus_at][c]=dry[c];
            }
            s->chorus_at=(s->chorus_at+1)%CHORUS_LEN;
            if(!(i&63))s->lfo=(s->lfo+1)%(2*span); /* 2*331*64/22050 s period */
        }
        for(unsigned c=0;c<2;c++)out[2*i+c]=clip((dry[c]+wet[c])*(int32_t)s->options.gain/100);
    }
    if(!voices)s->tail=s->tail>frames ? s->tail-frames : 0;
    return frames;
}
void ms_account(struct ms_engine *s,uint64_t ns,unsigned frames)
{
    if(!s || !s->font || !frames)return;
    s->cost.render_ns+=ns;
    uint64_t budget=(uint64_t)frames*1000000000ull/MS_RATE;
    if(ns>budget/4) {
        /* Rendering took over a quarter of the audio it produced: shed half
         * of the oldest voices now and lower the polyphony cap; it climbs
         * back one voice per CHEAP_BLOCKS cheap blocks (< 1/8 of the time). */
        s->cost.overruns++;s->cheap=0;
        unsigned active=(unsigned)tsf_active_voice_count(s->font),retire=active/2;
        for(unsigned n=0;n<retire;n++){struct tsf_voice *v=oldest(s);if(!v)break;tsf_voice_kill(v);}
        s->cost.cap=s->cost.cap*3/4<MS_MIN_VOICES ? MS_MIN_VOICES : s->cost.cap*3/4;
    }else if(ns<budget/8 && s->cost.cap<MS_VOICES && ++s->cheap>=CHEAP_BLOCKS){s->cost.cap++;s->cheap=0;}
}
void ms_cost(const struct ms_engine *s,struct ms_cost *out) {*out=s->cost;}
unsigned ms_active(const struct ms_engine *s) {return s && s->font ? (unsigned)tsf_active_voice_count(s->font)+(s->tail ? 1u : 0u) : 0;}
