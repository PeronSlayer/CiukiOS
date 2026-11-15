/* fx-midisf: one renderer endpoint ("CiukiOS Wavetable Synth") for native,
 * Win32 and DOS MIDI. The kernel only copies bounded byte events; the
 * desktop's MIDI worker owns the SoundFont, synthesis and PCM output.
 * No FPU, no file I/O, no allocation. Every entry point runs with
 * audio_lock.service held: the audio worker (native streams, DOS refill),
 * the AUDIO_MIDI_WRITE/AUDIO_RESET devctls and audio_device_close.
 * midi_service_pending is the one lock-free reader (a wait predicate).
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/midi_service.h>
#define QUEUE 2048u
static struct file_description *renderer;
static bool enabled;
static unsigned head,count,generation;
static const void *sources[CIUKI_SYNTH_SOURCES];
static bool closing[CIUKI_SYNTH_SOURCES];
static unsigned closes;
static struct ciuki_synth_event queue[QUEUE];
static void signal_renderer(void) { if(midi_service_signal)midi_service_signal(); }
bool midi_service_ready(void) {return renderer && enabled;}
unsigned midi_service_epoch(void) {return generation;}
bool midi_service_pending(const struct file_description *d)
{ return renderer!=d || !enabled || __atomic_load_n(&count,__ATOMIC_RELAXED) || __atomic_load_n(&closes,__ATOMIC_RELAXED); }
static bool valid_byte(unsigned byte)
{
    if(byte<=CIUKI_SYNTH_CLOSE)return byte!=CIUKI_SYNTH_CLOSE; /* CLOSE is the service's own event */
    return (byte&0xffff0000u)==CIUKI_SYNTH_GAIN && (byte&0xff00u)<=(100u<<8) && (byte&255u)<=100;
}
int midi_service_byte(const void *owner,unsigned byte)
{
    if(!owner || !valid_byte(byte))return -EINVAL;
    if(!midi_service_ready())return -ENODEV;
    unsigned source=0,free_slot=CIUKI_SYNTH_SOURCES;
    for(;source<CIUKI_SYNTH_SOURCES && sources[source]!=owner;source++)
        if(!sources[source] && free_slot==CIUKI_SYNTH_SOURCES)free_slot=source;
    /* A retired owner's address can be reused before the worker saw its
     * CLOSE: retain the byte until the old source is gone. */
    if(source<CIUKI_SYNTH_SOURCES && closing[source])return -EAGAIN;
    if(count==QUEUE)return -EAGAIN;
    if(source==CIUKI_SYNTH_SOURCES) {
        if(free_slot==CIUKI_SYNTH_SOURCES)return -EAGAIN;
        source=free_slot;sources[source]=owner;
    }
    queue[(head+count)%QUEUE]=(struct ciuki_synth_event){source,byte};
    if(!count++)signal_renderer();
    return 0;
}
void midi_service_close(const void *owner)
{
    if(!owner)return;
    for(unsigned source=0;source<CIUKI_SYNTH_SOURCES;source++)if(sources[source]==owner && !closing[source]) {
        /* A close must reach the worker even when the byte queue is full.
         * Purge only this client's bytes, retaining every other one's order;
         * the worker's CLOSE silences the source's notes. */
        unsigned kept=0;
        for(unsigned i=0;i<count;i++) {struct ciuki_synth_event e=queue[(head+i)%QUEUE];if(e.source!=source)queue[(head+kept++)%QUEUE]=e;}
        count=kept;closing[source]=true;closes++;signal_renderer();return;
    }
}
static void clear(void)
{
    head=count=closes=0;generation++;if(!generation)generation=1;
    memset(sources,0,sizeof(sources));memset(closing,0,sizeof(closing));
}
void midi_service_detach(struct file_description *d)
{if(d && renderer==d){renderer=NULL;enabled=false;clear();signal_renderer();}}
int midi_service_control(struct file_description *d,struct ciuki_synth_batch *r)
{
    if(!d || r->count || r->generation || r->enabled>1 || r->reserved || r->wait_ms>CIUKI_SYNTH_WAIT_MAX)return -EINVAL;
    if(r->wait_ms && r->action!=CIUKI_SYNTH_POLL)return -EINVAL;
    for(unsigned i=0;i<CIUKI_SYNTH_EVENTS;i++)if(r->events[i].source || r->events[i].byte)return -EINVAL;
    if(r->action==CIUKI_SYNTH_CLAIM) {
        if(renderer && renderer!=d)return -EBUSY;
        /* Every readiness change starts a new generation: clients resend
         * their volume and the worker forgets every source's state. */
        if(!renderer || enabled!=(bool)r->enabled)clear();
        renderer=d;enabled=r->enabled;
    }else {
        if(renderer!=d)return -EACCES;
        if(r->enabled)return -EINVAL;
        if(r->action==CIUKI_SYNTH_RELEASE)midi_service_detach(d);
        else if(r->action==CIUKI_SYNTH_POLL) {
            for(unsigned i=0;closes && i<CIUKI_SYNTH_SOURCES && r->count<CIUKI_SYNTH_EVENTS;i++)if(closing[i]) {
                r->events[r->count++]=(struct ciuki_synth_event){i,CIUKI_SYNTH_CLOSE};
                closing[i]=false;sources[i]=NULL;closes--;
            }
            while(count && r->count<CIUKI_SYNTH_EVENTS){r->events[r->count++]=queue[head];head=(head+1)%QUEUE;count--;}
        }else return -EINVAL;
    }
    r->wait_ms=0;r->generation=generation;return 0;
}
