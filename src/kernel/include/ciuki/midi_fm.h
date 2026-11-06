/* Bounded MIDI byte parser and 36-voice General MIDI FM mapper.
 * Instrument data: Allegro 4 (third_party/allegro4). MIDI semantics: MIDI Association;
 * OPL register renderer: the existing DBOPL port. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_MIDI_FM_H
#define CIUKI_MIDI_FM_H
#include <stdint.h>
#include <stdbool.h>
#include <ciuki/midi_gm_bank.h>
#define MIDI_FM_VOICES 36u
#define MIDI_FM_CHIPS 2u
#define MIDI_FM_REGISTERS (512u*MIDI_FM_CHIPS)
struct midi_fm_channel {
    uint16_t bend, fine;
    uint8_t program, volume, expression, pan, sustain, sostenuto, soft;
    uint8_t modulation, pressure, rpn_msb, rpn_lsb, bend_semitones, bend_cents, coarse, mono;
};
struct midi_fm_voice {
    uint32_t age;
    uint8_t channel, note, velocity, key, held, program, sostenuto, pressure;
};
struct midi_fm {
    struct midi_fm_channel channel[16];
    struct midi_fm_voice voice[MIDI_FM_VOICES];
    uint32_t age;
    uint8_t status, count, data[2];
    bool sysex, initialized;
    uint16_t master_volume;
    uint8_t sysex_data[6], sysex_count;
};
typedef void (*midi_fm_output)(void *,unsigned,uint8_t);
static inline unsigned midi_fm_op(unsigned v)
{ static const uint8_t op[9]={0,1,2,8,9,10,16,17,18}; return (v/18)*512+(v%18/9)*256+op[v%9]; }
static inline unsigned midi_fm_ch(unsigned v) { return (v/18)*512+(v%18/9)*256+v%9; }
static inline void midi_fm_pitch(struct midi_fm *m,unsigned v,midi_fm_output out,void *ctx)
{
    static const uint16_t f[13]={345,365,387,410,434,460,488,517,548,580,615,652,690};
    struct midi_fm_voice *s=&m->voice[v];
    const struct midi_fm_channel *c=&m->channel[s->channel];
    int range=(int)c->bend_semitones*1024+(int)c->bend_cents*1024/100;
    int pitch=(int)s->note*1024+((int)c->bend-8192)*range/8192+
        ((int)c->fine-8192)/8+((int)c->coarse-64)*1024;
    if (pitch<0) pitch=0;
    if (pitch>127*1024) pitch=127*1024;
    unsigned note=(unsigned)pitch/1024, semitone=note%12, frac=(unsigned)pitch%1024;
    unsigned freq=f[semitone]+(f[semitone+1]-f[semitone])*frac/1024;
    int block=(int)(note/12)-1;
    if (block<0) { freq>>=(unsigned)-block; block=0; }
    while (block>7) { freq*=2; block--; }
    if (freq>1023) freq=1023;
    unsigned reg=midi_fm_ch(v);
    out(ctx,0xa0+reg,(uint8_t)freq);
    out(ctx,0xb0+reg,(uint8_t)((freq>>8)|((unsigned)block<<2)|(s->key ? 32 : 0)));
}
static inline void midi_fm_level(struct midi_fm *m,unsigned v,midi_fm_output out,void *ctx)
{
    struct midi_fm_voice *s=&m->voice[v]; struct midi_fm_channel *c=&m->channel[s->channel];
    unsigned level=(unsigned)s->velocity*c->volume*c->expression/(127*127);
    if (c->soft) level/=2;
    level=level*m->master_volume/16383;
    const struct midi_gm_patch *p=s->channel==9 && s->note>=35 && s->note<=81 ?
        &midi_gm_drum[s->note-35] : &midi_gm_program[s->program];
    unsigned op=midi_fm_op(v), attenuation=63-level*63/127;
    out(ctx,0x43+op,(uint8_t)((p->level2&0xc0)|((p->level2&63)+attenuation>63 ? 63 : (p->level2&63)+attenuation)));
    if (p->feedback&1) out(ctx,0x40+op,(uint8_t)((p->level1&0xc0)|((p->level1&63)+attenuation>63 ? 63 : (p->level1&63)+attenuation)));
    out(ctx,0xc0+midi_fm_ch(v),(uint8_t)((c->pan<96 ? 16 : 0)|(c->pan>31 ? 32 : 0)|(p->feedback&15)));
    unsigned vibrato=(c->modulation || c->pressure || s->pressure) ? 0x40 : 0;
    out(ctx,0x20+op,(uint8_t)(p->characteristic1|vibrato));
    out(ctx,0x23+op,(uint8_t)(p->characteristic2|vibrato));
}
static inline void midi_fm_controllers(struct midi_fm_channel *c)
{
    c->expression=127; c->bend=8192;
    c->sustain=c->sostenuto=c->soft=c->modulation=c->pressure=0;
    c->rpn_msb=c->rpn_lsb=127;
}
static inline void midi_fm_channel_init(struct midi_fm_channel *c)
{
    *c=(struct midi_fm_channel){.volume=100,.pan=64,.fine=8192,.coarse=64,.bend_semitones=2};
    midi_fm_controllers(c);
}
static inline void midi_fm_reset(struct midi_fm *m,midi_fm_output out,void *ctx)
{
    *m=(struct midi_fm){0};
    m->master_volume=16383; m->initialized=true;
    for (unsigned c=0;c<16;c++) midi_fm_channel_init(&m->channel[c]);
    for (unsigned chip=0;chip<MIDI_FM_CHIPS;chip++) {
        out(ctx,chip*512+0x105,1); out(ctx,chip*512+0x104,0); out(ctx,chip*512+0xbd,0);
    }
    for (unsigned v=0;v<MIDI_FM_VOICES;v++) {
        out(ctx,0x80+midi_fm_op(v),0xff); out(ctx,0x83+midi_fm_op(v),0xff);
        out(ctx,0xb0+midi_fm_ch(v),0); out(ctx,0x43+midi_fm_op(v),63);
    }
}
static inline void midi_fm_message(struct midi_fm *m,midi_fm_output out,void *ctx)
{
    unsigned ch=m->status&15, type=m->status>>4, a=m->data[0], b=m->data[1];
    struct midi_fm_channel *c=&m->channel[ch];
    if (type==8 || (type==9 && !b)) {
        unsigned oldest=MIDI_FM_VOICES;
        for (unsigned v=0;v<MIDI_FM_VOICES;v++) if (m->voice[v].key && !m->voice[v].held && m->voice[v].channel==ch && m->voice[v].note==a) {
            if (oldest==MIDI_FM_VOICES || m->voice[v].age<m->voice[oldest].age) oldest=v;
        }
        if (oldest<MIDI_FM_VOICES) {
            struct midi_fm_voice *s=&m->voice[oldest]; s->held=1;
            if (!c->sustain && !(c->sostenuto && s->sostenuto)) { s->key=0; midi_fm_pitch(m,oldest,out,ctx); }
        }
    } else if (type==9) {
        if (ch==9 && (a<35 || a>81)) return;
        if (c->mono) for (unsigned k=0;k<MIDI_FM_VOICES;k++) if (m->voice[k].key && m->voice[k].channel==ch) {
            m->voice[k].key=0; midi_fm_pitch(m,k,out,ctx);
        }
        unsigned v=0;
        for (unsigned k=0;k<MIDI_FM_VOICES;k++) {
            if (!m->voice[k].key) { v=k; break; }
            if (m->voice[k].age<m->voice[v].age) v=k;
        }
        out(ctx,0xb0+midi_fm_ch(v),0);
        m->voice[v]=(struct midi_fm_voice){.age=++m->age,.channel=(uint8_t)ch,.note=(uint8_t)a,
            .velocity=(uint8_t)b,.key=1,.program=c->program};
        const struct midi_gm_patch *p=ch==9 ? &midi_gm_drum[a-35] : &midi_gm_program[c->program];
        unsigned op=midi_fm_op(v);
        out(ctx,0x20+op,p->characteristic1); out(ctx,0x23+op,p->characteristic2);
        out(ctx,0x40+op,p->level1); out(ctx,0x43+op,p->level2);
        out(ctx,0x60+op,p->attackdecay1); out(ctx,0x63+op,p->attackdecay2);
        out(ctx,0x80+op,p->sustainrelease1); out(ctx,0x83+op,p->sustainrelease2);
        out(ctx,0xe0+op,p->wave1); out(ctx,0xe3+op,p->wave2);
        midi_fm_level(m,v,out,ctx); midi_fm_pitch(m,v,out,ctx);
    } else if (type==12) c->program=(uint8_t)a;
    else if (type==10 || type==13) {
        if (type==13) c->pressure=(uint8_t)a;
        for (unsigned v=0;v<MIDI_FM_VOICES;v++) if (m->voice[v].key && m->voice[v].channel==ch) {
            if (type==10 && m->voice[v].note==a) m->voice[v].pressure=(uint8_t)b;
            midi_fm_level(m,v,out,ctx);
        }
    }
    else if (type==14) {
        c->bend=(uint16_t)(a|(b<<7));
        for (unsigned v=0;v<MIDI_FM_VOICES;v++) if (m->voice[v].key && m->voice[v].channel==ch) midi_fm_pitch(m,v,out,ctx);
    } else if (type==11) {
        if (a==1) c->modulation=(uint8_t)b;
        if (a==7) c->volume=(uint8_t)b;
        if (a==10) c->pan=(uint8_t)b;
        if (a==11) c->expression=(uint8_t)b;
        if (a==64) c->sustain=b>=64;
        if (a==66) {
            if (!c->sostenuto && b>=64) for (unsigned v=0;v<MIDI_FM_VOICES;v++)
                if (m->voice[v].key && !m->voice[v].held && m->voice[v].channel==ch) m->voice[v].sostenuto=1;
            c->sostenuto=b>=64;
        }
        if (a==67) c->soft=b>=64;
        if (a==101) c->rpn_msb=(uint8_t)b;
        if (a==100) c->rpn_lsb=(uint8_t)b;
        if (a==98 || a==99) c->rpn_msb=c->rpn_lsb=127; /* NRPN cancels RPN */
        if (!c->rpn_msb && (a==6 || a==38 || a==96 || a==97)) {
            unsigned value=0,limit=16383;
            if (c->rpn_lsb==0) { value=c->bend_semitones*128u+c->bend_cents; }
            else if (c->rpn_lsb==1) value=c->fine;
            else if (c->rpn_lsb==2) { value=c->coarse; limit=127; }
            if (c->rpn_lsb<=2) {
                unsigned step=c->rpn_lsb==0 ? 128 : 1;
                if (a==96) { if (value<=limit-step) value+=step; }
                else if (a==97) { if (value>=step) value-=step; }
                else if (c->rpn_lsb==2) { if (a==6) value=b; }
                else if (a==6) value=(b<<7)|(value&127);
                else value=(value&0x3f80)|b;
                if (c->rpn_lsb==0) { c->bend_semitones=(uint8_t)(value>>7); c->bend_cents=(uint8_t)((value&127)>99 ? 99 : value&127); }
                else if (c->rpn_lsb==1) c->fine=(uint16_t)value;
                else c->coarse=(uint8_t)value;
            }
        }
        if (a==121) midi_fm_controllers(c);
        if (a==126 || a==127) c->mono=a==126;
        for (unsigned v=0;v<MIDI_FM_VOICES;v++) if (m->voice[v].channel==ch) {
            struct midi_fm_voice *s=&m->voice[v];
            if (a>=123) s->held=1;
            if (a==121) s->pressure=0;
            if (!c->sostenuto) s->sostenuto=0;
            if (a==120 || (s->held && !c->sustain && !(c->sostenuto && s->sostenuto))) {
                s->key=s->held=s->sostenuto=0; midi_fm_pitch(m,v,out,ctx);
            }
            if (a==120) { s->velocity=0; out(ctx,0x80+midi_fm_op(v),0xff); out(ctx,0x83+midi_fm_op(v),0xff); }
            midi_fm_level(m,v,out,ctx);
            if (a==121 || a==6 || a==38 || a==96 || a==97) midi_fm_pitch(m,v,out,ctx);
        }
    }
}
static inline void midi_fm_byte(struct midi_fm *m,uint8_t b,midi_fm_output out,void *ctx)
{
    if (!m->initialized) midi_fm_reset(m,out,ctx);
    if (b>=0xf8) { if (b==0xff) midi_fm_reset(m,out,ctx); return; }
    if (b==0xf7 && m->sysex) {
        const uint8_t *s=m->sysex_data;
        bool target=m->sysex_count>=2 && (s[1]==0 || s[1]==0x7f); /* this synth's device ID or broadcast */
        if (m->sysex_count==4 && target && s[0]==0x7e && s[2]==9 && s[3]==1)
            midi_fm_reset(m,out,ctx);
        else if (m->sysex_count==6 && target && s[0]==0x7f && s[2]==4 && s[3]==1) {
            m->master_volume=(uint16_t)(s[4]|(unsigned)s[5]<<7);
            for (unsigned v=0;v<MIDI_FM_VOICES;v++) midi_fm_level(m,v,out,ctx);
        }
        m->sysex=false; m->sysex_count=0; return;
    }
    if (b&128) {
        m->count=0;
        if (b>=0xf0) { m->status=0; m->sysex=b==0xf0; m->sysex_count=0; return; }
        m->sysex=false; m->status=b; return;
    }
    if (m->sysex) {
        if (m->sysex_count<sizeof(m->sysex_data)) m->sysex_data[m->sysex_count]=b;
        /* Saturating overflow marker: never accept an overlong prefix as a
         * short valid message and never allocate for a guest SysEx stream. */
        if (m->sysex_count<=sizeof(m->sysex_data)) m->sysex_count++;
        return;
    }
    if (!m->status) return;
    m->data[m->count++]=b;
    unsigned need=(m->status>>4)==12 || (m->status>>4)==13 ? 1 : 2;
    if (m->count==need) { if (need==1) m->data[1]=0; midi_fm_message(m,out,ctx); m->count=0; }
}
#endif
