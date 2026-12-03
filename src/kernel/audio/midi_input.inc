/* Copied MIDI RX on admitted ports; caller holds audio.control. */
#pragma weak audiomore_midi_input_ready
#pragma weak audiomore_midi_input_open
#pragma weak audiomore_midi_input_read
#pragma weak audiomore_midi_input_close
#pragma weak es137x_midi_input_ready
#pragma weak es137x_midi_input_open
#pragma weak es137x_midi_input_read
#pragma weak es137x_midi_input_close
#pragma weak audio_playback_device
static struct audio_dma_device *midi_input_device(unsigned slot)
{return slot ? (audio_playback_device ? audio_playback_device(slot) : NULL) : &audio_dma;}
static bool midi_input_es(struct audio_dma_device *d)
{return d->kind==AUDIO_ES1370 || d->kind==AUDIO_ES1371;}
static bool midi_input_ready(struct audio_dma_device *d)
{
    return d && d->state.ready && !d->state.quarantine && (midi_input_es(d) ?
        es137x_midi_input_ready && es137x_midi_input_ready(d) :
        audiomore_midi_input_ready && audiomore_midi_input_ready(d));
}
static int midi_input_read(struct audio_dma_device *d,const void *owner,uint8_t *bytes,unsigned count)
{
    return midi_input_es(d) ? (es137x_midi_input_read ? es137x_midi_input_read(d,owner,bytes,count) : -ENODEV) :
        (audiomore_midi_input_read ? audiomore_midi_input_read(d,owner,bytes,count) : -ENODEV);
}
static void midi_input_close(struct audio_dma_device *d,const void *owner)
{
    if(!d || d->midi_input_owner!=owner)return;
    if(midi_input_es(d)){if(es137x_midi_input_close)es137x_midi_input_close(d,owner);}
    else if(audiomore_midi_input_close)audiomore_midi_input_close(d,owner);
}
static int midi_input_control(const void *owner,struct ciuki_midi_input *q)
{
    if(q->action<1 || q->action>CIUKI_MIDI_INPUT_STOP || q->count || q->reserved)return -EINVAL;
    for(unsigned i=0;i<sizeof(q->data);i++)if(q->data[i])return -EINVAL;
    if(q->action==CIUKI_MIDI_INPUT_ENUM) {
        unsigned at=0;
        for(unsigned i=0;i<3;i++)if(midi_input_ready(midi_input_device(i)) && at++==q->device) {q->device=i+1;return 0;}
        return -ENOENT;
    }
    if(!q->device || q->device>3)return -ENODEV;
    struct audio_dma_device *d=midi_input_device(q->device-1);
    if(!d)return -ENODEV;
    if(q->action==CIUKI_MIDI_INPUT_CLOSE){midi_input_close(d,owner);return 0;}
    if(!midi_input_ready(d))return -ENODEV;
    if(q->action==CIUKI_MIDI_INPUT_OPEN)return midi_input_es(d) ?
        (es137x_midi_input_open ? es137x_midi_input_open(d,owner) : -ENODEV) :
        (audiomore_midi_input_open ? audiomore_midi_input_open(d,owner) : -ENODEV);
    if(d->midi_input_owner!=owner)return -EACCES;
    if(q->action==CIUKI_MIDI_INPUT_START || q->action==CIUKI_MIDI_INPUT_STOP) {
        uint8_t discarded[128];
        /* Empty the software RX ring and the UART on both edges. Bound the
         * work even if an instrument continues transmitting during the call. */
        for(unsigned i=0;i<8;i++)if(midi_input_read(d,owner,discarded,sizeof(discarded))<(int)sizeof(discarded))break;
        d->midi_input_started=q->action==CIUKI_MIDI_INPUT_START;return 0;
    }
    int n=midi_input_read(d,owner,q->data,sizeof(q->data));
    if(n<0)return n;
    q->count=d->midi_input_started ? (unsigned)n : 0;
    if(!q->count)memset(q->data,0,sizeof(q->data));
    return 0;
}
