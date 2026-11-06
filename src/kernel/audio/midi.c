/* Native FM MIDI output, copied queue and refill-worker ownership.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/mm.h>
#include <ciuki/desktop.h>
#include <ciuki/audio.h>
#include <ciuki/midi_fm.h>
#include <ciuki/opl3.h>
#include <ciuki/audio_backend.h>
#pragma weak audio_midi_port
#pragma weak es137x_midi_open
#pragma weak es137x_midi_write
#pragma weak es137x_midi_close
#pragma weak es137x_midi_pending
#pragma weak audio_dma
#pragma weak audio_playback_device
struct audio_midi {
    struct opl3_chip chip;
    struct midi_fm control;
    uint8_t bytes[512];
    unsigned head, count;
    unsigned phase;
    int32_t cached[2];
    bool have_cached;
    bool physical, failed;
    struct audio_dma_device *device;
};
static void midi_register(void *ctx,unsigned reg,uint8_t value)
{ opl3_write(&((struct audio_midi *)ctx)->chip,reg,value); }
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
        int port=audio_midi_port ? audio_midi_port(s->midi_endpoint) : 0;
        if(port<0){desktop_buffer_free(m,sizeof(*m),MM_IO_REQUEST);return port;}
        if(port) {
            m->device=audio_playback_device?audio_playback_device((unsigned)port-1):port==1?&audio_dma:NULL;
            int e=m->device && es137x_midi_open ? es137x_midi_open(m->device,m) : -EOPNOTSUPP;
            if(e){desktop_buffer_free(m,sizeof(*m),MM_IO_REQUEST);return e;}
            m->physical=true;
        }else{opl3_init(&m->chip); midi_fm_reset(&m->control,midi_register,m);}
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
    if(s->midi->physical && es137x_midi_close)es137x_midi_close(s->midi->device,s->midi);
    desktop_buffer_free(s->midi,sizeof(*s->midi),MM_IO_REQUEST); s->midi=0;
}
bool audio_midi_active(struct audio_stream *s)
{ return s && s->midi && !s->midi->failed && (s->midi->count || (s->midi->physical ?
    es137x_midi_pending && es137x_midi_pending(s->midi->device,s->midi) : !opl3_silent(&s->midi->chip))); }
/* The same two physical rates as the VM mixer. One retained frame prevents
 * a refill boundary from discarding the fractional source position. This
 * bounded repeat/drop converter does not claim band-limited conversion. */
static int32_t midi_samples[(AUDIO_QUANTUM*OPL3_RATE/44100+2)*2];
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
    unsigned pending=m->count;
    for (unsigned i=0;i<pending;i++) {
        uint8_t byte=m->bytes[m->head]; m->head=(m->head+1)%sizeof(m->bytes); m->count--;
        midi_fm_byte(&m->control,byte,midi_register,m);
    }
    unsigned end=m->phase+frames*OPL3_RATE, consumed=end/rate, count=consumed+1;
    unsigned cached=m->have_cached ? 1 : 0;
    if (cached) for (unsigned c=0;c<2;c++) midi_samples[c]=m->cached[c];
    opl3_generate(&m->chip,midi_samples+cached*2,count-cached);
    unsigned phase=m->phase;
    for (unsigned i=0;i<frames;i++,phase+=OPL3_RATE) for (unsigned c=0;c<2;c++)
        sum[i][c]+=(midi_samples[(phase/rate)*2+c]*(int32_t)s->gain[c]/100)*
            (int32_t)audio_source_gain(CIUKI_MIXER_MIDI,c)/100;
    for (unsigned c=0;c<2;c++) m->cached[c]=midi_samples[consumed*2+c];
    m->phase=end%rate; m->have_cached=true;
    s->last_output=(audio_playback_output?audio_playback_output(s->playback_endpoint):audio.output)+frames;
}
