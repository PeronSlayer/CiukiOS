#include "../boot_buffers_fixture.h"
/* MIDI parser, native output queue and real FM renderer. SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kheap_limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#undef CLOCKS_PER_SEC
#undef WIFEXITED
#undef WEXITSTATUS
#undef WIFSIGNALED
#undef WTERMSIG
#include <ciuki/kernel.h>
#include <ciuki/mm.h>
#include <ciuki/desktop.h>
#include <ciuki/audio.h>
#include <ciuki/midi_fm.h>
#include <ciuki/opl3.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr,"FAIL %u: %s\n",__LINE__,#x); exit(1); } } while (0)
struct audio_state audio;
static unsigned allocations,wakes;
static bool refuse_allocation;
void *(kzalloc)(size_t bytes) { if (bytes > KHEAP_MAX_REQUEST) return 0; if (refuse_allocation) return NULL; void *p=calloc(1,bytes); if (p) allocations++; return p; }
void kfree(void *p) { if (p) { CHECK(allocations); allocations--; free(p); } }
void *desktop_buffer_alloc(uint32_t bytes,enum mm_owner owner)
{ CHECK(owner==MM_IO_REQUEST); if (refuse_allocation) return 0; void *p=calloc(1,bytes); if (p) allocations++; return p; }
void desktop_buffer_free(void *p,uint32_t bytes,enum mm_owner owner)
{ CHECK(bytes && owner==MM_IO_REQUEST); kfree(p); }
void audio_wake(void) { wakes++; }
static uint8_t regs[MIDI_FM_REGISTERS];
static void reg_write(void *ctx,unsigned reg,uint8_t value)
{ (void)ctx; CHECK(reg<MIDI_FM_REGISTERS); regs[reg]=value; }
static void bytes(struct midi_fm *m,const uint8_t *data,unsigned count)
{ for (unsigned i=0;i<count;i++) midi_fm_byte(m,data[i],reg_write,NULL); }
static unsigned keys(const struct midi_fm *m)
{ unsigned n=0; for (unsigned i=0;i<MIDI_FM_VOICES;i++) n+=m->voice[i].key; return n; }
/* Sounding notes: both hardware layers of one DMXOPL3 note share an age. */
static unsigned notes(const struct midi_fm *m)
{
    unsigned n=0;
    for (unsigned v=0;v<MIDI_FM_VOICES;v++) if (m->voice[v].key) {
        bool first=true;
        for (unsigned k=0;k<v;k++) if (m->voice[k].key && m->voice[k].age==m->voice[v].age) first=false;
        n+=first;
    }
    return n;
}
static void parser(void)
{
    struct midi_fm m; midi_fm_reset(&m,reg_write,NULL);
    CHECK(!keys(&m) && regs[0x105]==1 && m.channel[0].bend==8192);
    bytes(&m,(const uint8_t[]){0x90,60},2); CHECK(!keys(&m));
    bytes(&m,(const uint8_t[]){0xf8,100,64,80},4); CHECK(keys(&m)==4 && m.status==0x90);
    CHECK((regs[0xb0]&32) && (regs[0xb1]&32));
    bytes(&m,(const uint8_t[]){60,0},2); CHECK(keys(&m)==2); /* running zero velocity releases both layers */
    bytes(&m,(const uint8_t[]){0xb0,64,127,0x80,64,0},6); CHECK(keys(&m)==2 && m.voice[2].held);
    bytes(&m,(const uint8_t[]){0xb0,64,0},3); CHECK(!keys(&m));
    bytes(&m,(const uint8_t[]){0x90,65,0xf0,1,2,0xf8,0xf7,100},8); CHECK(!keys(&m) && !m.status);
    bytes(&m,(const uint8_t[]){0x90,60,100,0xf2,0,0,62,100},8); CHECK(keys(&m)==2 && !m.status);
    bytes(&m,(const uint8_t[]){0xc1,40,0x91,70,100,0xe1,127,127},8);
    CHECK(m.channel[1].program==40 && m.channel[1].bend==16383);
    for (unsigned n=0;n<128;n++) bytes(&m,(const uint8_t[]){0x92,(uint8_t)n,127},3);
    CHECK(keys(&m)==MIDI_FM_VOICES);
    bytes(&m,(const uint8_t[]){0xb2,120,0},3); CHECK(keys(&m)<MIDI_FM_VOICES);
    bytes(&m,(const uint8_t[]){0xff},1); CHECK(!keys(&m) && !m.status);
    bytes(&m,(const uint8_t[]){0x90,60,127,0xf0,0x7f,0x7f,4,1,0,0xf8,0,0xf7},12);
    CHECK(keys(&m)==2 && !m.master && regs[0x43]==63 && !m.sysex);
    bytes(&m,(const uint8_t[]){0xf0,0x7f,0,4,1,127,127,0xf7},8);
    CHECK(m.master==16383 && regs[0x43]<63);
    bytes(&m,(const uint8_t[]){0xf0,0x7f,2,4,1,0,0,0xf7},8); CHECK(m.master==16383);
    bytes(&m,(const uint8_t[]){0xf0,0x7f,0,4,1,0,0,0,0xf7},9); CHECK(m.master==16383);
    bytes(&m,(const uint8_t[]){0xc0,40,0xf0,0x7e,0x7f,9,1,0xf8,0xf7},9);
    CHECK(!keys(&m) && !m.status && m.channel[0].program==0 && m.master==16383);
    uint32_t random=7;
    for (unsigned i=0;i<100000;i++) { random=random*1664525+1013904223; midi_fm_byte(&m,(uint8_t)(random>>24),reg_write,NULL); }
}
static void bank(void)
{
    struct midi_fm m;
    unsigned timbres=0;uint32_t previous=0;
    for(unsigned instrument=0;instrument<175;instrument++) {
        midi_fm_reset(&m,reg_write,NULL);
        unsigned ch=instrument>=128 ? 9 : 0,note=instrument>=128 ? 35+instrument-128 : 60;
        bytes(&m,(const uint8_t[]){(uint8_t)(0xc0|ch),(uint8_t)(instrument<128 ? instrument : 99),
            (uint8_t)(0x90|ch),(uint8_t)note,127},5);
        unsigned layers=midi_fm_bank[instrument][0]&4 ? 2 : 1;
        CHECK(keys(&m)==layers && m.age==1);
        for(unsigned layer=0;layer<layers;layer++) {
            const uint8_t *patch=midi_fm_bank[instrument]+4+16*layer;
            unsigned op=midi_fm_op(layer),reg=midi_fm_ch(layer);
            CHECK(m.voice[layer].instrument==instrument && m.voice[layer].layer==layer);
            CHECK(regs[0x20+op]==patch[0] && regs[0x23+op]==patch[7]);
            CHECK(regs[0x60+op]==patch[1] && regs[0x63+op]==patch[8]);
            CHECK((regs[0xc0+reg]&15)==(patch[6]&15));
        }
        uint32_t hash=2166136261u;
        for(unsigned i=0;i<36;i++)hash=(hash^midi_fm_bank[instrument][i])*16777619u;
        if(hash!=previous)timbres++;previous=hash;
        bytes(&m,(const uint8_t[]){(uint8_t)(0x80|ch),(uint8_t)note,0},3);CHECK(!keys(&m));
    }
    CHECK(timbres>160);
    midi_fm_reset(&m,reg_write,NULL);
    bytes(&m,(const uint8_t[]){0x99,34,127,0x99,82,127},6);CHECK(!keys(&m));
}
static void native_output(void)
{
    audio.caps.output_rate=48000;
    struct audio_stream a={.gain={100,100}},b={.gain={100,100}};
    struct ciuki_midi_data d={.version=1,.size=sizeof(d),.bytes=3,.data={0x90,60,100}};
    refuse_allocation=true; CHECK(audio_midi_write(&a,&d)==-ENOMEM && !a.midi && !d.accepted && !allocations);
    refuse_allocation=false;
    CHECK(!audio_midi_write(&a,&d) && d.accepted==3 && a.source==CIUKI_MIXER_MIDI && allocations==1);
    CHECK(audio_midi_active(&a));
    static int64_t sum[AUDIO_QUANTUM][2];
    audio_midi_mix(&a,sum,AUDIO_QUANTUM);
    int64_t energy=0;
    for (unsigned i=0;i<AUDIO_QUANTUM;i++) energy+=sum[i][0]<0 ? -sum[i][0] : sum[i][0];
    CHECK(energy>0 && audio_midi_active(&a));
    memset(sum,0,sizeof(sum)); audio_midi_mix(&b,sum,AUDIO_QUANTUM); CHECK(!sum[100][0]);
    d.accepted=0; d.bytes=128; memset(d.data,0xf8,sizeof(d.data));
    for (unsigned i=0;i<4;i++) { d.accepted=0; CHECK(!audio_midi_write(&a,&d) && d.accepted==128); }
    d.accepted=0; CHECK(audio_midi_write(&a,&d)==-EAGAIN && !d.accepted);
    audio_midi_mix(&a,sum,AUDIO_QUANTUM); d.accepted=0; CHECK(!audio_midi_write(&a,&d));
    d.accepted=0; d.bytes=129; CHECK(audio_midi_write(&a,&d)==-EINVAL);
    d.bytes=1; d.accepted=1; CHECK(audio_midi_write(&a,&d)==-EINVAL);
    audio_midi_close(&a); CHECK(!allocations && !a.midi && !audio_midi_active(&a));
    a=(struct audio_stream){.gain={100,100}};
    audio.caps.output_rate=32000; d.accepted=0; CHECK(audio_midi_write(&a,&d)==-EOPNOTSUPP && !allocations);
    CHECK(wakes==6);
}
static void resampling(void)
{
    static int64_t reference[2048][2], partitioned[2048][2];
    for (unsigned rate=44100;rate<=48000;rate+=3900) {
        audio.caps.output_rate=rate;
        struct audio_stream a={.gain={100,100}}, b={.gain={100,100}};
        struct ciuki_midi_data d={.bytes=3,.data={0x90,60,100}};
        CHECK(!audio_midi_write(&a,&d)); d.accepted=0;
        CHECK(!audio_midi_write(&b,&d));
        memset(reference,0,sizeof(reference)); memset(partitioned,0,sizeof(partitioned));
        for (unsigned at=0;at<2048;at+=AUDIO_QUANTUM) audio_midi_mix(&a,reference+at,AUDIO_QUANTUM);
        for (unsigned at=0;at<2048;) {
            unsigned n=(at*17+31)%AUDIO_QUANTUM+1;
            if (n>2048-at) n=2048-at;
            audio_midi_mix(&b,partitioned+at,n); at+=n;
        }
        CHECK(!memcmp(reference,partitioned,sizeof(reference)));
        int64_t energy=0; for (unsigned i=0;i<2048;i++) energy+=llabs(reference[i][0]);
        CHECK(energy>0);
        audio_midi_close(&a); audio_midi_close(&b); CHECK(!allocations);
    }
}
/* MMA GM Level 1: 24 dynamic voices shared between melody and percussion,
 * all sixteen channels, and the specified power-up/reset controller state. */
static void gm_minimum(void)
{
    struct midi_fm m;midi_fm_reset(&m,reg_write,NULL);
    for(unsigned ch=0;ch<16;ch++){
        CHECK(m.channel[ch].volume==100 && m.channel[ch].bend==8192 && m.channel[ch].bend_semitones==2);
        bytes(&m,(const uint8_t[]){(uint8_t)(0x90|ch),(uint8_t)(ch==9 ? 35 : 48+ch),100},3);
    }
    for(unsigned n=0;n<8;n++)bytes(&m,(const uint8_t[]){(uint8_t)(n<4 ? 0x99 : 0x90),(uint8_t)(n<4 ? 36+n : 76+n),110},3);
    CHECK(notes(&m)==24);
    unsigned drums=0;for(unsigned n=0;n<MIDI_FM_VOICES;n++){bool first=m.voice[n].key && m.voice[n].channel==9;for(unsigned k=0;k<n;k++)if(m.voice[k].key && m.voice[k].age==m.voice[n].age)first=false;drums+=first;}
    CHECK(drums==5);
    bytes(&m,(const uint8_t[]){0xf0,0x7e,0x7f,9,1,0xf7},6);CHECK(!notes(&m));
    for(unsigned ch=0;ch<16;ch++)CHECK(m.channel[ch].volume==100 && m.channel[ch].bend==8192 && m.channel[ch].bend_semitones==2 && !m.channel[ch].program);
    puts("PASS fx-bc GM1 minimum: 24 simultaneous melodic/percussion voices, sixteen channels, reset volume and two-semitone bend");
}
static void universal_messages(void)
{
    struct midi_fm m; midi_fm_reset(&m,reg_write,NULL);
    bytes(&m,(const uint8_t[]){0xc0,40,0x90,60,127,0xb0,64,127},8);
    CHECK(notes(&m)==1 && m.channel[0].program==40 && m.channel[0].sustain);
    bytes(&m,(const uint8_t[]){0xf0,0x7e,0x7f,9,1},5);
    CHECK(notes(&m)==1); /* no partial SysEx effect */
    bytes(&m,(const uint8_t[]){0xf8,0xf7},2);
    CHECK(!notes(&m) && !m.channel[0].program && !m.channel[0].sustain && !m.sysex && !m.status);
    bytes(&m,(const uint8_t[]){0x90,60,127},3); uint8_t normal=regs[0x43];
    bytes(&m,(const uint8_t[]){0xf0,0x7f,0x7f,4,1,0,0,0xf7},8);
    CHECK(notes(&m)==1 && (regs[0x43]&63)==63);
    bytes(&m,(const uint8_t[]){0xf0,0x7f,0x7f,4,1,127,127,0xf7},8);
    CHECK(regs[0x43]==normal);
    /* Truncated, overlong, other-device and interrupted messages change
     * nothing. Real-time bytes never corrupt the in-progress message. */
    bytes(&m,(const uint8_t[]){0xf0,0x7f,0x7f,4,1,0,0xf7},7); CHECK(regs[0x43]==normal);
    bytes(&m,(const uint8_t[]){0xf0,0x7e,0x7f,9,1,0,0xf7},7); CHECK(notes(&m)==1);
    bytes(&m,(const uint8_t[]){0xf0,0x7e,2,9,1,0xf7},6); CHECK(notes(&m)==1);
    bytes(&m,(const uint8_t[]){0xf0,0x7e,0x7f,9,1,0x90,64,127,0xf7},9); CHECK(notes(&m)==2);
    midi_fm_byte(&m,0xf0,reg_write,NULL);
    for (unsigned i=0;i<10000;i++) midi_fm_byte(&m,0,reg_write,NULL);
    midi_fm_byte(&m,0xf7,reg_write,NULL); CHECK(notes(&m)==2);
    bytes(&m,(const uint8_t[]){0xf0,0x7e,0,9,1,0xf7},6); CHECK(!notes(&m));
    puts("PASS fx-bc MIDI GM System On and Master Volume: complete bounded SysEx, real-time interleave, device filtering, malformed/long messages");
}
static struct opl3_chip gm_chip[MIDI_FM_CHIPS];
static void controllers(void)
{
    struct midi_fm m; midi_fm_reset(&m,reg_write,NULL);
    bytes(&m,(const uint8_t[]){0x90,60,110,0xe0,127,127},6);
    unsigned original=regs[0xa0]|(unsigned)(regs[0xb0]&31)<<8;
    bytes(&m,(const uint8_t[]){0xb0,101,0,100,0,6,12,38,50},9);
    CHECK(m.channel[0].bend_semitones==12 && m.channel[0].bend_cents==50);
    CHECK(original!=(regs[0xa0]|(unsigned)(regs[0xb0]&31)<<8));
    bytes(&m,(const uint8_t[]){100,1,6,80,38,12,96,0},8);
    CHECK(m.channel[0].fine==80*128+13);
    bytes(&m,(const uint8_t[]){97,0,100,2,6,70,38,0},8);
    CHECK(m.channel[0].fine==80*128+12 && m.channel[0].coarse==70);
    bytes(&m,(const uint8_t[]){101,127,100,127,6,0,99,0,100,1,6,0},12);
    CHECK(m.channel[0].fine==80*128+12 && m.channel[0].coarse==70); /* null and NRPN */
    bytes(&m,(const uint8_t[]){1,127},2); CHECK(regs[0x23]&0x40);
    bytes(&m,(const uint8_t[]){1,0,0xa0,60,100},5); CHECK(m.voice[0].pressure==100 && (regs[0x23]&0x40));
    bytes(&m,(const uint8_t[]){0xa0,60,0,0xd0,100},5); CHECK(m.channel[0].pressure==100 && (regs[0x23]&0x40));
    bytes(&m,(const uint8_t[]){0xb0,7,80,10,0,11,10,64,127,0x80,60,0,0xc0,40,0xb0,121,0},17);
    CHECK(!notes(&m) && m.channel[0].volume==80 && m.channel[0].pan==0 && m.channel[0].program==40);
    CHECK(m.channel[0].expression==127 && m.channel[0].bend==8192 && !m.channel[0].pressure);
    CHECK(m.channel[0].fine==80*128+12 && m.channel[0].bend_semitones==12 && m.channel[0].rpn_msb==127);
    midi_fm_reset(&m,reg_write,NULL);
    bytes(&m,(const uint8_t[]){0x90,60,100,0xb0,66,127,0x90,64,100,0x80,60,0,64,0},14);
    CHECK(notes(&m)==1 && m.voice[0].sostenuto && m.voice[0].held);
    bytes(&m,(const uint8_t[]){0xb0,64,127,66,0},5); CHECK(notes(&m)==1);
    bytes(&m,(const uint8_t[]){64,0},2); CHECK(!notes(&m));
    bytes(&m,(const uint8_t[]){0x90,60,100,60,110,0x80,60,0},8);
    CHECK(notes(&m)==1); /* one Note Off consumes the oldest physical key */
    bytes(&m,(const uint8_t[]){0xb0,64,127,123,0},5); CHECK(notes(&m)==1);
    bytes(&m,(const uint8_t[]){120,0},2); CHECK(!notes(&m) && (regs[0x43]&63)==63);
    bytes(&m,(const uint8_t[]){64,0,126,1,0x90,60,100,64,100},9); CHECK(notes(&m)==1 && m.channel[0].mono);
    bytes(&m,(const uint8_t[]){0xb0,127,0,0x90,60,100,64,100},8); CHECK(notes(&m)==2 && !m.channel[0].mono);
    unsigned normal=regs[0x43]&63;
    bytes(&m,(const uint8_t[]){0xb0,67,127},3); CHECK((regs[0x43]&63)>normal);
    puts("PASS fx-bc GM controllers: RPN tuning/range/null/NRPN, modulation/pressure, reset preservation, independent pedals, repeated keys, channel modes");
}
static void gm_write(void *ctx,unsigned reg,uint8_t value)
{
    (void)ctx; CHECK(reg<MIDI_FM_REGISTERS);
    opl3_write(&gm_chip[reg/512],reg%512,value);
    regs[reg]=value;
}
static void gm_bytes(struct midi_fm *m,const uint8_t *d,unsigned n)
{ for (unsigned i=0;i<n;i++) midi_fm_byte(m,d[i],gm_write,NULL); }
static void gm_sound_set(void)
{
    struct midi_fm m;
    static int32_t samples[480*2];
    uint32_t grand=0;
    for (unsigned p=0;p<128+47;p++) {
        for (unsigned i=0;i<MIDI_FM_CHIPS;i++) opl3_init(&gm_chip[i]);
        midi_fm_reset(&m,gm_write,NULL);
        unsigned ch=p<128 ? 0 : 9, note=p<128 ? 60 : 35+p-128;
        gm_bytes(&m,(const uint8_t[]){0xc0,(uint8_t)(p&127),0xb0,7,127},5);
        gm_bytes(&m,(const uint8_t[]){(uint8_t)(0x90|ch),(uint8_t)note,127},3);
        uint64_t energy=0; uint32_t signature=2166136261u;
        for (unsigned block=0;block<200;block++) {
            opl3_generate(&gm_chip[0],samples,480);
            for (unsigned i=0;i<960;i++) {
                energy+=samples[i]<0 ? -(int64_t)samples[i] : samples[i];
                signature=(signature^(uint32_t)samples[i])*16777619u;
            }
        }
        if (!energy) fprintf(stderr,"silent GM patch %u\n",p);
        CHECK(energy>0); /* every program and percussion note actually renders */
        if (!p) grand=signature;
        if (p==1) CHECK(signature!=grand); /* old /8 family mapper sounds identical */
    }
    for (unsigned i=0;i<MIDI_FM_CHIPS;i++) opl3_init(&gm_chip[i]);
    midi_fm_reset(&m,gm_write,NULL);
    for (unsigned n=0;n<MIDI_FM_VOICES;n++)
        gm_bytes(&m,(const uint8_t[]){(uint8_t)(0x90|(n%16)),(uint8_t)(40+n),100},3);
    CHECK(keys(&m)==36 && (regs[512+0xb0]&32));
    gm_bytes(&m,(const uint8_t[]){0xc0,127,0xb0,7,0},5);
    CHECK(m.voice[0].instrument==0 && (regs[0x43]&63)==63); /* active patch stays */
    gm_bytes(&m,(const uint8_t[]){0xff},1); CHECK(!notes(&m));
    puts("PASS fx-bc GM sound set: 128 melodic and 47 percussion patches audible; 36 voices across 16 channels; bank two/reset/active-patch lifetime");
}
#ifdef CIUKI_MIDISF_ROUTE_TEST
#include <ciuki/midi_service.h>
static unsigned signals;
void midi_service_signal(void) { signals++; }
static struct ciuki_synth_batch poll_batch(struct file_description *renderer)
{
    struct ciuki_synth_batch b={.version=1,.size=sizeof(b),.action=CIUKI_SYNTH_POLL};
    CHECK(!midi_service_control(renderer,&b));return b;
}
/* fx-midisf: a native MIDI stream (Win32 midiOut/midiStream/MCI and native
 * apps all write AUDIO_MIDI_WRITE) reaches the system synth service as
 * copied bytes after its volume, falls back to FM without a renderer, and
 * the service's bounds hold. */
static void shared_service(void)
{
    struct file_description *renderer=(void *)(uintptr_t)1,*other=(void *)(uintptr_t)2;
    struct ciuki_synth_batch b={.version=1,.size=sizeof(b),.action=CIUKI_SYNTH_CLAIM,.enabled=1,.wait_ms=5};
    CHECK(midi_service_control(renderer,&b)==-EINVAL); /* a wait belongs to POLL only */
    b=(struct ciuki_synth_batch){.action=CIUKI_SYNTH_POLL};CHECK(midi_service_control(renderer,&b)==-EACCES);
    b=(struct ciuki_synth_batch){.action=CIUKI_SYNTH_CLAIM,.enabled=1};
    CHECK(!midi_service_control(renderer,&b) && midi_service_ready() && b.generation);
    unsigned generation=b.generation;
    CHECK(!midi_service_pending(renderer) && midi_service_pending(other));
    b=(struct ciuki_synth_batch){.action=CIUKI_SYNTH_POLL,.wait_ms=CIUKI_SYNTH_WAIT_MAX+1};CHECK(midi_service_control(renderer,&b)==-EINVAL);
    b=(struct ciuki_synth_batch){.action=CIUKI_SYNTH_POLL,.count=1};CHECK(midi_service_control(renderer,&b)==-EINVAL);
    b=(struct ciuki_synth_batch){.action=CIUKI_SYNTH_POLL};b.events[3].byte=1;CHECK(midi_service_control(renderer,&b)==-EINVAL);
    struct audio_stream stream={.gain={80,60}};audio.caps.output_rate=48000;
    struct ciuki_midi_data d={.bytes=3,.data={0x90,60,100}};
    CHECK(!audio_midi_write(&stream,&d));int64_t sum[AUDIO_QUANTUM][2]={{0}};
    unsigned before=signals;audio_midi_mix(&stream,sum,AUDIO_QUANTUM);
    CHECK(signals==before+1 && midi_service_pending(renderer)); /* one wake per empty->pending */
    b=poll_batch(renderer);CHECK(b.count==4 && b.generation==generation);
    CHECK(b.events[0].byte==(CIUKI_SYNTH_GAIN|(80u<<8)|60u) && b.events[1].byte==0x90 && b.events[2].byte==60 && b.events[3].byte==100);
    for(unsigned i=0;i<AUDIO_QUANTUM;i++)CHECK(!sum[i][0] && !sum[i][1]); /* no local FM while the synth renders */
    CHECK(stream.last_output>=AUDIO_QUANTUM);
    /* A volume change is one event; a new generation resends it. */
    stream.gain[0]=stream.gain[1]=100;audio_midi_mix(&stream,sum,AUDIO_QUANTUM);
    b=poll_batch(renderer);CHECK(b.count==1 && b.events[0].byte==(CIUKI_SYNTH_GAIN|(100u<<8)|100u));
    b=(struct ciuki_synth_batch){.action=CIUKI_SYNTH_CLAIM,.enabled=0};CHECK(!midi_service_control(renderer,&b) && !midi_service_ready());
    /* Paused (a bank reload): the stream renders FM itself. */
    d=(struct ciuki_midi_data){.bytes=3,.data={0x91,64,110}};CHECK(!audio_midi_write(&stream,&d));
    int64_t fm[AUDIO_QUANTUM][2]={{0}};unsigned loud=0;
    for(unsigned q=0;q<8;q++){memset(fm,0,sizeof(fm));audio_midi_mix(&stream,fm,AUDIO_QUANTUM);for(unsigned i=0;i<AUDIO_QUANTUM;i++)loud+=fm[i][0]!=0;}
    CHECK(loud);
    b=(struct ciuki_synth_batch){.action=CIUKI_SYNTH_CLAIM,.enabled=1};CHECK(!midi_service_control(renderer,&b) && b.generation!=generation);
    d=(struct ciuki_midi_data){.bytes=1,.data={0xf8}};CHECK(!audio_midi_write(&stream,&d));audio_midi_mix(&stream,sum,AUDIO_QUANTUM);
    b=poll_batch(renderer);CHECK(b.count==2 && b.events[0].byte==(CIUKI_SYNTH_GAIN|(100u<<8)|100u) && b.events[1].byte==0xf8);
    audio_midi_close(&stream);
    b=poll_batch(renderer);CHECK(b.count==1 && b.events[0].byte==CIUKI_SYNTH_CLOSE);
    /* Bounded queue: backpressure, a close still gets through and purges only its owner's bytes. */
    int source=0,keep=0;CHECK(midi_service_byte(&source,CIUKI_SYNTH_CLOSE)==-EINVAL);
    CHECK(midi_service_byte(&source,CIUKI_SYNTH_GAIN|(101u<<8))==-EINVAL && midi_service_byte(NULL,0x90)==-EINVAL);
    CHECK(!midi_service_byte(&keep,0xfe));
    for(unsigned i=0;i<2047;i++)CHECK(!midi_service_byte(&source,0xf8));
    CHECK(midi_service_byte(&source,0xf8)==-EAGAIN);midi_service_close(&source);
    CHECK(midi_service_byte(&source,0xf8)==-EAGAIN); /* a reused address waits for its CLOSE */
    b=poll_batch(renderer);CHECK(b.count==2 && b.events[0].byte==CIUKI_SYNTH_CLOSE && b.events[1].byte==0xfe);
    CHECK(!midi_service_byte(&source,0x90)); /* after the CLOSE: a fresh source */
    /* 64 sources at most: the 65th waits. */
    static int owners[CIUKI_SYNTH_SOURCES+1];
    for(unsigned i=0;i<CIUKI_SYNTH_SOURCES-2;i++)CHECK(!midi_service_byte(&owners[i],0xfe));
    CHECK(midi_service_byte(&owners[CIUKI_SYNTH_SOURCES],0xfe)==-EAGAIN);
    b=(struct ciuki_synth_batch){.action=CIUKI_SYNTH_CLAIM,.enabled=1};CHECK(midi_service_control(other,&b)==-EBUSY);
    b=(struct ciuki_synth_batch){.action=CIUKI_SYNTH_RELEASE};CHECK(midi_service_control(other,&b)==-EACCES);
    midi_service_detach(other);CHECK(midi_service_ready());
    midi_service_detach(renderer);CHECK(!midi_service_ready() && midi_service_byte(&source,0x90)==-ENODEV);
    b=(struct ciuki_synth_batch){.action=CIUKI_SYNTH_CLAIM,.enabled=1};CHECK(!midi_service_control(other,&b));
    b=(struct ciuki_synth_batch){.action=CIUKI_SYNTH_RELEASE};CHECK(!midi_service_control(other,&b) && !midi_service_ready());
    puts("PASS native shared MIDI service: stream volume then copied bytes, no local FM while claimed, FM while paused, "
         "generation resend, close/purge, bounded queue and sources, exclusive renderer, detach/release FM fallback");
}
static void custom_native(void)
{
    struct file_description *renderer=(void *)(uintptr_t)1;
    struct ciuki_synth_batch b={.action=CIUKI_SYNTH_CLAIM,.enabled=1};CHECK(!midi_service_control(renderer,&b));
    struct ciuki_midi_map map={.version=1,.size=sizeof(map),.enabled=1};map.channel[1]=CIUKI_MIDI_FM;
    CHECK(!midi_mapper_control(&map,true));
    struct audio_stream s={.gain={100,100}};audio.caps.output_rate=48000;
    struct ciuki_midi_data d={.bytes=6,.data={0x90,60,100,0x91,64,100}};CHECK(!audio_midi_write(&s,&d));
    static int64_t sum[AUDIO_QUANTUM][2];memset(sum,0,sizeof(sum));audio_midi_mix(&s,sum,AUDIO_QUANTUM);
    b=poll_batch(renderer);CHECK(b.count==4 && b.events[1].byte==0x90 && b.events[2].byte==60 && b.events[3].byte==100);
    int64_t energy=0;for(unsigned i=0;i<AUDIO_QUANTUM;i++)energy+=llabs(sum[i][0]);CHECK(energy>0);
    audio_midi_close(&s);CHECK(!allocations);b=poll_batch(renderer);CHECK(b.count==1 && b.events[0].byte==CIUKI_SYNTH_CLOSE);
    map.enabled=0;CHECK(!midi_mapper_control(&map,true));midi_service_detach(renderer);
    puts("PASS native custom scheme: one stream routes channel 1 to synth and channel 2 to audible FM; close retires source");
}

#endif
int main(void)
{
    setvbuf(stdout,NULL,_IONBF,0);
    parser(); bank(); native_output(); resampling();
    universal_messages(); controllers(); gm_sound_set(); gm_minimum();
#ifdef CIUKI_MIDISF_ROUTE_TEST
    shared_service();custom_native();
#endif
    printf("MIDI parser/native FM: running status/realtime/GM reset/master volume/SysEx bounds/sustain/bend/voice bound/fuzz/queue/backpressure/close/44100+48000 partition invariance PASS; controller=%zu chip=%zu bytes\n",sizeof(struct midi_fm),sizeof(struct opl3_chip));
    return 0;
}
