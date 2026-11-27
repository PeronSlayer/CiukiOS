#include <ciuki/boot_buffers.h>
#include <ciuki/kpages.h>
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
static struct ciuki_synth_event *queue;
int midi_queue_reserve(void)
{
    if (queue) return 0;
    queue=kpages_alloc(QUEUE*sizeof(*queue));
    return queue ? 0 : -ENOMEM;
}
static void signal_renderer(void) { if(midi_service_signal)midi_service_signal(); }
bool midi_service_ready(void) {return queue && renderer && enabled;}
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
    if (!queue) return -ENOMEM;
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

/* fx-midicustom: one map for every default native/Win32/DOS output.
 * Destination masks deduplicate system bytes; pending retains exact fanout
 * progress when either the renderer or a UART applies backpressure. */
#include <ciuki/audio_backend.h>
#pragma weak audio_midi_port
#pragma weak audio_playback_device
#pragma weak es137x_midi_open
#pragma weak es137x_midi_write
#pragma weak es137x_midi_close
static struct ciuki_midi_map mapper_setup;
bool midi_mapper_enabled(void) {return mapper_setup.enabled!=0;}
int midi_mapper_control(struct ciuki_midi_map *q,bool set)
{
    if(q->version!=1 || q->size!=sizeof(*q) || q->reserved || q->enabled>1)return -EINVAL;
    if(set) {
        /* Keep unavailable identities in saved schemes; never redirect them
         * to the user's default. Resolution happens when the source opens. */
        for(unsigned i=0;i<16;i++)if(q->channel[i]>0x7fffffffu)return -EINVAL;
        mapper_setup=*q;
    }else {
        if(q->enabled)return -EINVAL;
        for(unsigned i=0;i<16;i++)if(q->channel[i])return -EINVAL;
        *q=mapper_setup;q->version=1;q->size=sizeof(*q);
    }
    return 0;
}
int midi_mapper_init(struct midi_mapper *m)
{
    if(m->initialized)return 0;
    for(unsigned i=0;i<16;i++) {
        unsigned id=mapper_setup.channel[i],route;
        if(id==CIUKI_MIDI_SYNTH)route=1;
        else if(id==CIUKI_MIDI_FM)route=2;
        else {
            int port=audio_midi_port ? audio_midi_port(id) : -ENODEV;
            if(port<=0 || port>3 || !audio_playback_device)return -ENODEV;
            route=1u<<((unsigned)port+1);
            m->ports[port-1]=audio_playback_device((unsigned)port-1);
            if(!m->ports[port-1])return -ENODEV;
        }
        m->routes[i]=route;m->all|=route;
    }
    m->initialized=true;return 0;
}
/* Open only ports actually used, lazily. Exclusive physical ownership is
 * retained until source close, as for the existing native UART endpoint. */
static int mapper_send(struct midi_mapper *m,const void *owner,unsigned dest,unsigned byte,
                       void (*fm)(void *,unsigned),void *ctx)
{
    if(dest==1) {
        if(!midi_service_ready())dest=2;
        else {
            unsigned epoch=midi_service_epoch();
            if(m->synth_epoch!=epoch){m->synth_epoch=epoch;m->synth_status=0;}
            /* Each renderer generation has a fresh parser. Reassert channel
             * status before data when a renderer resumes mid-message. */
            if(byte<128 && !m->system && m->status && m->synth_status!=m->status) {
                int e=midi_service_byte(owner,m->status);if(e)return e;
                m->synth_status=m->status;
            }
            int e=midi_service_byte(owner,byte);
            if(!e && (byte==CIUKI_SYNTH_RESET || byte==255 || (byte>=128 && byte<248)))
                m->synth_status=byte<240 ? byte : 0;
            return e;
        }
    }
    if(dest==2) {
        /* Synth fallback must not inherit the forced-FM channel's running
         * status; the two routes can coexist in one source. */
        if(byte<128 && !m->system && m->status && m->fm_status!=m->status) {
            fm(ctx,m->status);m->fm_status=m->status;
        }
        fm(ctx,byte);
        if(byte==CIUKI_SYNTH_RESET || byte==255 || (byte>=128 && byte<248))m->fm_status=byte<240 ? byte : 0;
        return 0;
    }
    unsigned port=0;while((4u<<port)!=dest && port<3)port++;
    if(port==3 || !es137x_midi_open || !es137x_midi_write)return -ENODEV;
    struct audio_dma_device *d=m->ports[port];
    int e=0;
    if(!(m->opened&dest)) {
        e=es137x_midi_open(d,owner);if(e)return e==-EBUSY ? -EAGAIN : e;
        m->opened|=dest;
    }
    if(byte==CIUKI_SYNTH_RESET) {
        if(es137x_midi_close)es137x_midi_close(d,owner);
        m->opened&=~dest;
        e=es137x_midi_open(d,owner);if(!e)m->opened|=dest;return e==-EBUSY ? -EAGAIN : e;
    }
    if(byte>255)return 0; /* volume belongs to synth/FM, no wire byte */
    return es137x_midi_write(d,owner,(uint8_t)byte);
}
int midi_mapper_gain(struct midi_mapper *m,const void *owner,unsigned gain)
{
    if(!m || !m->initialized || (gain&0xffff0000u)!=CIUKI_SYNTH_GAIN || !valid_byte(gain))return -EINVAL;
    return (m->all&1) && midi_service_ready() ? midi_service_byte(owner,gain) : 0;
}
int midi_mapper_byte(struct midi_mapper *m,const void *owner,unsigned byte,void (*fm)(void *,unsigned),void *ctx)
{
    if(!m || !owner || !fm || !m->initialized || !valid_byte(byte))return -EINVAL;
    if(!m->retry) {
        if(byte==CIUKI_SYNTH_RESET){m->current=0;m->remaining=0;m->status=0;m->system=m->sysex=false;m->pending=m->all;}
        else if(byte>255)m->pending=m->all&3u;
        else if(byte>=0xf8){m->pending=m->all;if(byte==0xff){m->current=0;m->remaining=0;m->status=0;m->system=m->sysex=false;}} /* realtime preserves running status */
        else if(byte>=0xf0) {
            m->status=0;m->system=true;m->sysex=byte==0xf0;
            m->remaining=byte==0xf2 ? 2 : byte==0xf1 || byte==0xf3 ? 1 : 0;
            m->current=m->sysex || m->remaining ? m->all : 0;
            m->pending=m->all;
        }else if(byte>=0x80) {
            m->system=m->sysex=false;m->remaining=0;m->status=byte;
            m->current=m->routes[byte&15];m->pending=m->current;
        }else {
            m->pending=m->current;
            if(m->system && !m->sysex && m->remaining && !--m->remaining)m->current=0;
        }
        if((m->pending&1) && !midi_service_ready())m->pending=(m->pending&~1u)|2u;
        m->byte=byte;m->retry=true;
    }else if(m->byte!=byte)return -EINVAL;
    if((m->pending&1) && !midi_service_ready())m->pending=(m->pending&~1u)|2u;
    for(unsigned bit=1;bit<=16;bit<<=1)if(m->pending&bit) {
        int e=mapper_send(m,owner,bit,byte,fm,ctx);if(e)return e;
        m->pending&=~bit;
    }
    m->retry=false;return 0;
}
void midi_mapper_close(struct midi_mapper *m,const void *owner)
{
    if(!m || !m->initialized)return;
    midi_service_close(owner);
    for(unsigned i=0;i<3;i++)if((m->opened&(4u<<i)) && m->ports[i] && es137x_midi_close)es137x_midi_close(m->ports[i],owner);
    memset(m,0,sizeof(*m));
}
