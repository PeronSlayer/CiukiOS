/* Native FM MIDI output, copied queue and refill-worker ownership.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/mm.h>
#include <ciuki/desktop.h>
#include <ciuki/audio.h>
#include <ciuki/midi_fm.h>
#include <ciuki/opl3.h>
#include <ciuki/audio_backend.h>
#include <ciuki/midi_service.h>
#pragma weak audio_midi_port
#pragma weak es137x_midi_open
#pragma weak es137x_midi_write
#pragma weak es137x_midi_close
#pragma weak es137x_midi_pending
#pragma weak audio_dma
#pragma weak audio_playback_device
extern bool audio_opl_adapt(void); /* fx-opl3-adaptive, vm_source.c */
#pragma weak audio_opl_adapt
struct audio_midi {
    struct opl3_chip chip[MIDI_FM_CHIPS]; /* fx-bc-dos: 36 FM voices on two OPL3s */
    struct midi_fm control;
    struct midi_mapper mapper;
    bool mapped;
    uint8_t bytes[512];
    unsigned head, count;
    unsigned phase;
    int32_t cached[2];
    bool have_cached;
    bool physical, failed;
    bool service;
    unsigned service_epoch,service_gain[2];
    struct audio_dma_device *device;
};
static void midi_register(void *ctx,unsigned reg,uint8_t value)
{ if (reg<MIDI_FM_REGISTERS) opl3_write(&((struct audio_midi *)ctx)->chip[reg/512],reg%512,value); }
static void mapper_fm(void *ctx,unsigned byte)
{
    struct audio_midi *m=ctx;
    if(byte==CIUKI_SYNTH_RESET){for(unsigned i=0;i<MIDI_FM_CHIPS;i++)opl3_init(&m->chip[i]);midi_fm_reset(&m->control,midi_register,m);}
    else if(byte<=255)midi_fm_byte(&m->control,(uint8_t)byte,midi_register,m);
}
/* Called with audio.service held. The worker owns synthesis; the writer
 * only appends bytes. A failed allocation or rejected batch changes nothing. */
int audio_midi_write(struct audio_stream *s,struct ciuki_midi_data *data)
{
    if (!s || !data || !data->bytes || data->bytes>CIUKI_MIDI_BYTES || data->accepted) return -EINVAL;
    if (s->draining || (!s->midi && s->configured)) return -EBUSY;
    unsigned rate=audio_stream_output_rate(s);
    if (rate!=OPL3_RATE && rate!=44100) return -EOPNOTSUPP;
    if (!s->midi) {
        struct audio_midi *m=desktop_buffer_alloc(sizeof(*m),MM_IO_REQUEST);
        if (!m) return -ENOMEM;
        m->mapped=!s->midi_endpoint && midi_mapper_enabled && midi_mapper_enabled();
        int port=m->mapped ? midi_mapper_init(&m->mapper) : audio_midi_port ? audio_midi_port(s->midi_endpoint) : 0;
        if(port<0){desktop_buffer_free(m,sizeof(*m),MM_IO_REQUEST);return port;}
        if(port) {
            m->device=audio_playback_device?audio_playback_device((unsigned)port-1):port==1?&audio_dma:NULL;
            int e=m->device && es137x_midi_open ? es137x_midi_open(m->device,m) : -EOPNOTSUPP;
            if(e){desktop_buffer_free(m,sizeof(*m),MM_IO_REQUEST);return e;}
            m->physical=true;
        }else{for(unsigned i=0;i<MIDI_FM_CHIPS;i++)opl3_init(&m->chip[i]); midi_fm_reset(&m->control,midi_register,m);}
        s->midi=m; s->source=CIUKI_MIXER_MIDI;
    }
    struct audio_midi *m=s->midi;
    if(m->failed)return -EIO;
    unsigned count=sizeof(m->bytes)-m->count;
    if (!count) return -EAGAIN;
    if (count>data->bytes) count=data->bytes;
    for (unsigned i=0;i<count;i++) m->bytes[(m->head+m->count+i)%sizeof(m->bytes)]=data->data[i];
    m->count+=count; data->accepted=count;
    s->configured=s->started=true; audio_wake();
    return 0;
}
void audio_midi_close(struct audio_stream *s)
{
    if (!s || !s->midi) return;
    if(s->midi->mapped && midi_mapper_close)midi_mapper_close(&s->midi->mapper,s->midi);
    else if(midi_service_close)midi_service_close(s->midi);
    if(s->midi->physical && es137x_midi_close)es137x_midi_close(s->midi->device,s->midi);
    desktop_buffer_free(s->midi,sizeof(*s->midi),MM_IO_REQUEST); s->midi=0;
}
static bool midi_fm_sounding(const struct audio_midi *m)
{ for (unsigned i=0;i<MIDI_FM_CHIPS;i++) if (!opl3_silent(&m->chip[i])) return true; return false; }
bool audio_midi_active(struct audio_stream *s)
{ return s && s->midi && !s->midi->failed && (s->midi->count || (s->midi->physical ?
    es137x_midi_pending && es137x_midi_pending(s->midi->device,s->midi) : midi_fm_sounding(s->midi))); }
/* The same two physical rates as the VM mixer. One retained frame prevents
 * a refill boundary from discarding the fractional source position. This
 * bounded repeat/drop converter does not claim band-limited conversion. */
static int32_t midi_samples[(AUDIO_QUANTUM*OPL3_RATE/44100+2)*2],midi_second[(AUDIO_QUANTUM*OPL3_RATE/44100+2)*2];
void audio_midi_mix(struct audio_stream *s,int64_t (*sum)[2],unsigned frames)
{
    struct audio_midi *m=s->midi;
    unsigned rate=audio_stream_output_rate(s);
    if (!m || !frames || frames>AUDIO_QUANTUM || (rate!=OPL3_RATE && rate!=44100)) return;
    if(m->physical) {
        /* MIDI's 31250-baud UART supplies pacing. Never spin while holding
         * the audio worker: a busy transmitter retains the exact suffix. */
        for(unsigned i=0;i<sizeof(m->bytes) && m->count;i++) {
            int e=es137x_midi_write(m->device,m,m->bytes[m->head]);
            if(e==-EAGAIN)break;
            if(e){m->failed=true;m->count=0;break;}
            m->head=(m->head+1)%sizeof(m->bytes);m->count--;
        }
        s->last_output=(audio_playback_output?audio_playback_output(s->playback_endpoint):audio.output)+frames;
        return;
    }
    if(m->mapped) {
        unsigned epoch=midi_service_epoch ? midi_service_epoch() : 0;
        if(m->service_epoch!=epoch || m->service_gain[0]!=s->gain[0] || m->service_gain[1]!=s->gain[1]) {
            int e=midi_mapper_gain(&m->mapper,m,CIUKI_SYNTH_GAIN|(s->gain[0]<<8)|s->gain[1]);
            if(e)return;
            m->service_epoch=epoch;m->service_gain[0]=s->gain[0];m->service_gain[1]=s->gain[1];
        }
        while(m->count) {
            int e=midi_mapper_byte(&m->mapper,m,m->bytes[m->head],mapper_fm,m);
            if(e==-EAGAIN)break;
            if(e){m->failed=true;m->count=0;return;}
            m->head=(m->head+1)%sizeof(m->bytes);m->count--;
        }
        goto render_fm;
    }
    /* fx-midisf: with the system synth claimed, bytes leave as copied events
     * (the stream's own volume first, again after each generation change);
     * the worker's PCM stream carries the MIDI line. FM stays the fallback. */
    bool service=midi_service_ready && midi_service_ready();
    if(service!=m->service) {
        for(unsigned i=0;i<MIDI_FM_CHIPS;i++)opl3_init(&m->chip[i]);
        midi_fm_reset(&m->control,midi_register,m);m->service=service;m->have_cached=false;
    }
    if(service && (m->service_epoch!=midi_service_epoch() || m->service_gain[0]!=s->gain[0] || m->service_gain[1]!=s->gain[1])) {
        if(midi_service_byte(m,CIUKI_SYNTH_GAIN | (s->gain[0]<<8) | s->gain[1]))return;
        m->service_epoch=midi_service_epoch();m->service_gain[0]=s->gain[0];m->service_gain[1]=s->gain[1];
    }
    unsigned pending=m->count;
    for (unsigned i=0;i<pending;i++) {
        uint8_t byte=m->bytes[m->head];
        if(service && midi_service_byte(m,byte))break;
        m->head=(m->head+1)%sizeof(m->bytes); m->count--;
        if(!service)midi_fm_byte(&m->control,byte,midi_register,m);
    }
    if(service) {
        s->last_output=(audio_playback_output?audio_playback_output(s->playback_endpoint):audio.output)+frames;
        return;
    }
render_fm:;
    unsigned end=m->phase+frames*OPL3_RATE, consumed=end/rate, count=consumed+1;
    unsigned cached=m->have_cached ? 1 : 0;
    if (cached) for (unsigned c=0;c<2;c++) midi_samples[c]=m->cached[c];
    bool light=audio_opl_adapt && audio_opl_adapt(); /* exact while the CPU has headroom */
    for (unsigned chip=0;chip<MIDI_FM_CHIPS;chip++) opl3_set_light(&m->chip[chip],light);
    opl3_generate(&m->chip[0],midi_samples+cached*2,count-cached);
    for (unsigned chip=1;chip<MIDI_FM_CHIPS;chip++) {   /* the second OPL3 mixes before rate conversion */
        opl3_generate(&m->chip[chip],midi_second,count-cached);
        for (unsigned i=0;i<(count-cached)*2;i++) midi_samples[cached*2+i]+=midi_second[i];
    }
    unsigned phase=m->phase;
    for (unsigned i=0;i<frames;i++,phase+=OPL3_RATE) for (unsigned c=0;c<2;c++)
        sum[i][c]+=(midi_samples[(phase/rate)*2+c]*(int32_t)s->gain[c]/100)*
            (int32_t)audio_source_gain(CIUKI_MIXER_MIDI,c)/100;
    for (unsigned c=0;c<2;c++) m->cached[c]=midi_samples[consumed*2+c];
    m->phase=end%rate; m->have_cached=true;
    s->last_output=(audio_playback_output?audio_playback_output(s->playback_endpoint):audio.output)+frames;
}
