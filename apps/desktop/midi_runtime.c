/* fx-midisf: the desktop's MIDI worker, the user-space half of the system
 * MIDI synthesizer "CiukiOS Wavetable Synth" (kernel half:
 * src/kernel/audio/midi_service.c). One thread:
 *  - claims the kernel service on its /dev/mixer handle while a valid
 *    SoundFont is configured and fits in memory (otherwise every client
 *    keeps the FM renderer, the fallback);
 *  - reads the session's settings once a second, so Control Panel changes
 *    apply without a restart (a new bank starts a new service generation);
 *  - loads the bank lazily at the first MIDI event and unloads it after 30 s
 *    without clients or sound, like the Windows 98 software synthesizer,
 *    which holds its sample set only while the device is open;
 *  - blocks in the kernel between events (POLL wait) and renders 256-frame
 *    blocks into one 22.05 kHz stream routed to the MIDI mixer line.
 * SPDX-License-Identifier: MIT */
#include "midi_synth.h"
#include "midi_config_map.h"
#include "worker_role.h"
#include <ciuki/audio.h>
#include <ciuki/proc.h>
#include <pthread.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <time.h>
#include <sys/stat.h>
#define SECOND 1000000000ull
#define IDLE_UNLOAD (30ull*SECOND)
#define RETRY (30ull*SECOND)
#define SILENT_CLOSE (250ull*1000000ull)
#define QUEUE_FRAMES (2u*MS_BLOCK) /* ~23 ms queued ahead of the mixer */
static struct {
    int mixer,output,claimed; /* claimed: -1 unknown, 0 FM (paused), 1 synth */
    unsigned generation;
    struct ms_engine *engine;
    void *bank;
    struct sf_store store;
    char user[200],settings[260];
    struct sf_options options;        /* effective: path resolved to a bank */
    struct stat bank_stat;            /* of options.path when it was admitted */
    int default_bank;                 /* options.path is the bundled default */
    char failed[260];uint64_t retry;  /* a bank that failed, retried after RETRY */
    uint64_t next_settings,idle_since,silent_since,open_sources;
    int16_t pending[MS_BLOCK*2];unsigned frames,sent;
} rt={.mixer=-1,.output=-1,.claimed=-1};
static uint64_t now_ns(void)
{struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return (uint64_t)t.tv_sec*SECOND+(uint64_t)t.tv_nsec;}
static void pause_ns(uint64_t ns)
{struct timespec t={.tv_sec=(time_t)(ns/SECOND),.tv_nsec=(long)(ns%SECOND)};while(nanosleep(&t,&t) && errno==EINTR){}}
static int memory(uint64_t *total,uint64_t *available)
{
    static uint8_t buffer[CIUKI_PROC_LIST_MIN+CIUKI_PROCESS_MAX*sizeof(struct ciuki_proc_record)];
    if(ciuki_proc_list(buffer,sizeof(buffer))<=0)return -EIO;
    struct ciuki_proc_system s;memcpy(&s,buffer,sizeof(s));
    if(s.version!=CIUKI_PROC_VERSION)return -EIO;
    *total=(uint64_t)s.usable_pages*4096u;*available=(uint64_t)s.free_pages*4096u;return 0;
}
static int claim(unsigned enabled)
{
    struct ciuki_synth_batch b={.version=1,.size=sizeof(b),.action=CIUKI_SYNTH_CLAIM,.enabled=enabled};
    int e=ciuki_devctl(rt.mixer,MIXER_SYNTH_CONTROL,&b,sizeof(b)) ? -errno : 0;
    if(!e){rt.claimed=(int)enabled;rt.generation=b.generation;rt.open_sources=0;}
    return e;
}
static void output_close(void)
{if(rt.output>=0)close(rt.output);rt.output=-1;rt.frames=rt.sent=0;rt.silent_since=0;}
static void unload(void)
{
    output_close();
    ms_destroy(rt.engine);rt.engine=NULL;free(rt.bank);rt.bank=NULL;rt.idle_since=0;
}
static void fail(const char *path,int e)
{
    snprintf(rt.failed,sizeof(rt.failed),"%s",path);rt.retry=now_ns()+RETRY;
    fprintf(stderr,"desktop: MIDI SoundFont %s unavailable (%d); FM synthesis\n",path,e);
}
/* The bank resident only while clients play: read, validate and hand to
 * TinySoundFont at the first event. Failure returns the service to FM. */
static int load(void)
{
    uint64_t total=0,available=0;int e=memory(&total,&available);
    struct sf_info info;void *bank=NULL;struct ms_engine *engine=NULL;
    if(!e)e=sf_read(rt.options.path,available,&bank,&info);
    if(!e && !(engine=ms_create()))e=-ENOMEM;
    /* available was measured before sf_read: it already includes the input
     * buffer. SF3 admission also charges the owned decoded bank. */
    if(!e)e=ms_load(engine,bank,info.bytes,available);
    if(e){ms_destroy(engine);free(bank);fail(rt.options.path,e);(void)claim(0);return e;}
    ms_options(engine,&rt.options);rt.engine=engine;rt.bank=bank;rt.idle_since=0;
    return 0;
}
static int same_file(const struct stat *a,const struct stat *b)
{return a->st_size==b->st_size && a->st_mtime==b->st_mtime;} /* FAT: no stable inode numbers */
/* Once a second: the session's choice, the bank's identity and admission. */
static void settings(uint64_t now)
{
    sf_session_store(&rt.store,rt.user,rt.settings,0);
    char map_path[300];snprintf(map_path,sizeof(map_path),"%s.mapper",rt.settings);
    struct mc_config *config=calloc(1,sizeof(*config));
    if(config) {
        if(!mc_load(map_path,config)) {
            struct ciuki_midi_map map;mc_map(config,&map);
            (void)ciuki_devctl(rt.mixer,MIXER_SET_MIDI_MAP,&map,sizeof(map));
        }
        free(config);
    }
    struct sf_options o;if(sf_options_load(&rt.store,&o))sf_options_default(&o);
    uint64_t total=0,available=0;(void)memory(&total,&available);
    /* No choice: the reduced bundled bank on every machine. Keep a resident
     * default; installing an optional bank must not change the selection. */
    int chosen=o.path[0]!=0;
    if(!chosen) {
        if(rt.engine && rt.default_bank)snprintf(o.path,sizeof(o.path),"%s",rt.options.path);
        else (void)sf_default_bank(&rt.store,total,available,o.path,sizeof(o.path));
    }
    struct stat st;int present=o.path[0] && !stat(o.path,&st) && S_ISREG(st.st_mode);
    int changed=strcmp(o.path,rt.options.path) || (present && !same_file(&st,&rt.bank_stat)) || rt.claimed<0;
    if(!changed) {
        rt.default_bank=!chosen;
        if(o.gain!=rt.options.gain || o.reverb!=rt.options.reverb || o.chorus!=rt.options.chorus) {
            rt.options=o;if(rt.engine)ms_options(rt.engine,&o);
        }
        /* A failed bank is retried later (memory may have been freed). */
        if(rt.claimed==0 && present && rt.failed[0] && now>=rt.retry)changed=1;
        if(!changed)return;
    }
    unload();rt.options=o;rt.default_bank=!chosen;memset(&rt.bank_stat,0,sizeof(rt.bank_stat));
    (void)memory(&total,&available); /* after the old bank was released */
    unsigned want=0;
    if(present) {
        rt.bank_stat=st;
        struct sf_info info;
        /* Admission against the memory free now, plus the bank just released. */
        int e=sf_probe(o.path,available,&info);
        if(!e){want=1;rt.failed[0]=0;}
        else if(strcmp(rt.failed,o.path) || now>=rt.retry)fail(o.path,e);
    }
    /* A bank change (not a mere re-claim) starts a new generation: the
     * clients resend their volume and every source starts from a reset. */
    if(rt.claimed==1)(void)claim(0);
    (void)claim(want);
}
static void sources_reset(void)
{
    rt.open_sources=0;
    if(rt.engine)for(unsigned i=0;i<CIUKI_SYNTH_SOURCES;i++){struct ciuki_synth_event e={i,CIUKI_SYNTH_RESET};ms_event(rt.engine,&e);}
}
/* Keeps about QUEUE_FRAMES queued while voices or effect tails sound. */
static void pump(uint64_t now)
{
    for(;;) {
        if(rt.output>=0) {
            struct ciuki_audio_status s={.version=1,.size=sizeof(s)};
            if(ciuki_devctl(rt.output,AUDIO_GET_STATUS,&s,sizeof(s)) || s.last_error){output_close();return;}
            if(s.queued_frames>QUEUE_FRAMES)return;
        }
        if(!rt.frames) {
            uint64_t start=now_ns();
            rt.frames=ms_render(rt.engine,rt.pending,MS_BLOCK);rt.sent=0;
            if(rt.frames)ms_account(rt.engine,now_ns()-start,rt.frames);
        }
        if(!rt.frames) {
            /* Silence: let the queued tail play out, then free the stream. */
            if(rt.output>=0) {
                if(!rt.silent_since)rt.silent_since=now;
                else if(now-rt.silent_since>=SILENT_CLOSE)output_close();
            }
            return;
        }
        rt.silent_since=0;
        if(rt.output<0) {
            rt.output=open("/dev/audio",O_WRONLY|O_NONBLOCK|O_CLOEXEC);if(rt.output<0)return;
            struct ciuki_audio_format f={.version=1,.size=sizeof(f),.rate=MS_RATE,.format=CIUKI_AUDIO_S16LE,.channels=2};
            struct ciuki_audio_route r={.version=1,.size=sizeof(r),.source=CIUKI_MIXER_MIDI};
            if(ciuki_devctl(rt.output,AUDIO_SET_FORMAT,&f,sizeof(f)) || ciuki_devctl(rt.output,AUDIO_SET_SOURCE,&r,sizeof(r))){output_close();return;}
        }
        ssize_t n=write(rt.output,rt.pending+rt.sent*2,(rt.frames-rt.sent)*4u);
        if(n>0 && n%4==0 && (size_t)n<=4u*(rt.frames-rt.sent)) {
            rt.sent+=(unsigned)n/4u;if(rt.sent<rt.frames)return; /* the queue is full */
            rt.frames=rt.sent=0;
        }else{if(n<0 && errno!=EAGAIN)output_close();return;}
    }
}
static void step(void)
{
    uint64_t now=now_ns();
    if(rt.mixer<0) {
        rt.mixer=open("/dev/mixer",O_RDONLY|O_CLOEXEC);
        if(rt.mixer<0){pause_ns(5*SECOND);return;}
        rt.claimed=-1;
        /* Only the desktop/system identity may render; anything else keeps FM. */
        if(claim(0)){close(rt.mixer);rt.mixer=-1;pause_ns(30*SECOND);return;}
        rt.next_settings=0;
    }
    if(now>=rt.next_settings){rt.next_settings=now+SECOND;settings(now);}
    if(rt.claimed!=1){pause_ns(rt.next_settings>now ? rt.next_settings-now : SECOND);return;}
    int active=rt.output>=0 || (rt.engine && ms_active(rt.engine));
    uint64_t until=rt.next_settings>now ? (rt.next_settings-now)/1000000ull : 0;
    unsigned wait=active ? 5u : until>CIUKI_SYNTH_WAIT_MAX ? CIUKI_SYNTH_WAIT_MAX : until ? (unsigned)until : 1u;
    struct ciuki_synth_batch b={.version=1,.size=sizeof(b),.action=CIUKI_SYNTH_POLL,.wait_ms=wait};
    if(ciuki_devctl(rt.mixer,MIXER_SYNTH_CONTROL,&b,sizeof(b))) {
        if(errno==EINTR)return;
        /* The renderer was lost: start again from a fresh handle. */
        unload();close(rt.mixer);rt.mixer=-1;rt.claimed=-1;pause_ns(SECOND);return;
    }
    now=now_ns();
    if(b.count>CIUKI_SYNTH_EVENTS)return;
    if(b.generation!=rt.generation){rt.generation=b.generation;sources_reset();}
    if(b.count && !rt.engine && load())return;
    for(unsigned i=0;i<b.count;i++) {
        const struct ciuki_synth_event *e=&b.events[i];
        if(e->source>=CIUKI_SYNTH_SOURCES)continue;
        if(e->byte==CIUKI_SYNTH_CLOSE)rt.open_sources&=~(1ull<<e->source);else rt.open_sources|=1ull<<e->source;
        ms_event(rt.engine,e);
    }
    if(!rt.engine)return;
    pump(now);
    if(rt.open_sources || ms_active(rt.engine) || rt.output>=0)rt.idle_since=0;
    else if(!rt.idle_since)rt.idle_since=now;
    else if(now-rt.idle_since>=IDLE_UNLOAD)unload(); /* the service stays claimed */
}
static void *worker(void *arg)
{
    (void)arg;desk_worker_role("midi");
    for(;;)step();
    return NULL;
}
void desk_midi_start(void)
{
    static int started;
    if(started)return;
    pthread_t thread;
    if(pthread_create(&thread,NULL,worker,NULL)){fprintf(stderr,"desktop: MIDI worker unavailable; FM synthesis\n");return;}
    pthread_detach(thread);started=1;
}
