/* Timestamped DOS MPU bytes through the production refill worker. */
#include <stdio.h>
#include <stdlib.h>
#undef CLOCKS_PER_SEC
#undef WIFEXITED
#undef WEXITSTATUS
#undef WIFSIGNALED
#undef WTERMSIG
#include "../vm_audio_shim.h"
#include "../../../src/kernel/audio/vm_source.c"
/* fx-t23logs D2: evidence collection (output.c), as the acceptance runs. */
bool rec_active(void) { return true; }
struct audio_state audio;
struct audio_dma_device { unsigned unused; } audio_dma,auxiliary_midi;
volatile uint64_t g_ticks;
#define CHECK(x) do { if(!(x)){fprintf(stderr,"FAIL %u: %s\n",__LINE__,#x);exit(1);} } while(0)
static unsigned preference=2,opens,closes,count;
struct audio_dma_device *audio_playback_device(unsigned slot)
{ return !slot?&audio_dma:slot==1?&auxiliary_midi:NULL; }
static const void *owner;
static bool busy,blocked;
static uint8_t wire[128];
void klog_periodic(const char *f,...) { (void)f; }
int audio_midi_port(uint32_t identity) { CHECK(!identity);return (int)preference; }
int es137x_midi_open(struct audio_dma_device *d,const void *p) {
    CHECK(d==&auxiliary_midi);if(busy)return -EBUSY;
    CHECK(!owner);owner=p;opens++;return 0;
}
int es137x_midi_write(struct audio_dma_device *d,const void *p,uint8_t byte) {
    CHECK(d==&auxiliary_midi && p==owner);
    if(blocked)return -EAGAIN;
    CHECK(count<sizeof(wire));wire[count++]=byte;return 0;
}
void es137x_midi_close(struct audio_dma_device *d,const void *p) {
    CHECK(d==&auxiliary_midi && owner==p);owner=0;closes++;
}
int dosvm_audio_events(struct dosvm_key k,uint32_t token,struct dosvm_audio_event *e,unsigned n)
{ (void)k;(void)token;(void)e;(void)n;return 0; }
bool dosvm_audio_opl_registers(struct dosvm_key k,uint8_t r[512],uint64_t *clock)
{ (void)k;(void)r;(void)clock;return false; }
/* Scratch-capacity boundaries, including a request over two quanta.
 * Compare both MIDI chips plus direct FM against independent whole-block
 * generators, with canaries on both sides of the caller's stereo buffer. */
#ifdef CIUKI_MIDISF_ROUTE_TEST
void cpu_totals_snapshot(struct cpu_totals *out) { memset(out,0,sizeof(*out)); }
static void render_capacity(struct vm_slot *s) {
    enum { MAX_FRAMES = AUDIO_QUANTUM * 2 + 17 };
    static int32_t actual[MAX_FRAMES*2+2], expected[MAX_FRAMES*2], scratch[MAX_FRAMES*2];
    static struct opl3_chip original[3], reference;
    original[0]=s->midi_chip[0]; original[1]=original[0]; original[2]=original[0];
    const unsigned lengths[]={0,1,AUDIO_QUANTUM-1,AUDIO_QUANTUM,AUDIO_QUANTUM+1,512,MAX_FRAMES};
    for (unsigned light=0;light<2;light++) for (unsigned k=0;k<sizeof(lengths)/sizeof(lengths[0]);k++) {
        unsigned n=lengths[k];
        opl_window.primed=true;opl_window.tick=g_ticks;opl_policy.light=light!=0;
        s->opl_used=true;s->midi_used=true;s->midi_port=4;
        s->chip=original[0];s->midi_chip[0]=original[1];s->midi_chip[1]=original[2];
        memset(actual,0,sizeof(actual));memset(expected,0,sizeof(expected));
        actual[0]=actual[n*2+1]=0x12345678;
        reference=original[0];opl3_set_light(&reference,light);opl3_generate(&reference,expected,n);
        for(unsigned chip=1;chip<3;chip++) {
            reference=original[chip];opl3_set_light(&reference,light);opl3_generate(&reference,scratch,n);
            for(unsigned i=0;i<n*2;i++)expected[i]+=sat16(scratch[i]);
        }
        fm_render(s,actual+1,n);
        CHECK(actual[0]==0x12345678 && actual[n*2+1]==0x12345678);
        CHECK(!memcmp(actual+1,expected,n*2*sizeof(actual[0])));
    }
    s->opl_used=false;opl_policy.light=false;opl_window.primed=false;
    puts("PASS VM FM/MIDI stereo frame capacity: zero, odd, quantum boundaries, 512 and two-quanta-plus-17; exact/light samples and canaries");
}
#endif
int main(void) {
    struct vm_slot *s=&vm_slots[0];
    s->key=(struct dosvm_key){1,7};s->probe_allow=true;s->next_t=100;
    s->ev_count=3;
    const uint8_t message[]={0x90,60,100};
    for(unsigned i=0;i<3;i++)s->ev[i]=(struct dosvm_audio_event){.clock=100+i,
        .generation=7,.kind=DOSVM_EVENT_MIDI_BYTE,.value=message[i]};
    busy=true;CHECK(events_due(s,1)==UINT64_MAX && s->ev_count==3 && !count);
    preference=1;CHECK(s->midi_device==&auxiliary_midi); /* freeze even while exclusive open retries */
    busy=false;blocked=true;CHECK(events_due(s,1)==UINT64_MAX && s->ev_count==3 && opens==1);
    blocked=false;CHECK(events_due(s,1)==101 && count==1 && wire[0]==0x90);
    preference=0; /* stream identity stays fixed across preference changes */
    s->next_t=102;CHECK(events_due(s,1)==UINT64_MAX && count==3 && !memcmp(wire,message,3));
    CHECK(opens==1);
    s->ev_head=0;s->ev_count=1;
    s->ev[0]=(struct dosvm_audio_event){.clock=102,.generation=6,.kind=DOSVM_EVENT_MIDI_BYTE,.value=99};
    CHECK(events_due(s,1)==UINT64_MAX && count==3);
    s->ev_head=0;s->ev_count=1;
    s->ev[0]=(struct dosvm_audio_event){.clock=102,.generation=7,.kind=DOSVM_EVENT_MIDI_BYTE,.reg=1};
    CHECK(events_due(s,1)==UINT64_MAX && count==3 && closes==1 && opens==2);
    /* fx-duke3dsvga (5db7eaab6): events_due/render stop at an epoch the
     * slot has not been reset to; production resets at the live epoch
     * (vm_source.c slot_reset(s, s->epoch)), so the fixture does too. */
    s->epoch=8;slot_reset(s,8);CHECK(!owner && closes==2);
    /* The automatic FM route never takes the physical port. */
    s->ev_head=0;s->ev_count=1;s->probe_allow=true;s->next_t=0;
    s->ev[0]=(struct dosvm_audio_event){.generation=7,.kind=DOSVM_EVENT_MIDI_BYTE,.value=0x90};
    CHECK(events_due(s,1)==UINT64_MAX && count==3 && opens==2);
    s->epoch=9;slot_reset(s,9);CHECK(closes==2);
#ifdef CIUKI_MIDISF_ROUTE_TEST
    /* fx-midisf: with the system synth claimed, the VM's MPU-401/SB MIDI
     * bytes reach the same service after the VM's volume (VM volume/mute
     * with the SB master and FM levels, as the FM fallback hears them). */
    struct file_description *renderer=(void *)(uintptr_t)1;
    struct ciuki_synth_batch batch={.action=CIUKI_SYNTH_CLAIM,.enabled=1};
    CHECK(!midi_service_control(renderer,&batch));
    s->ev_head=0;s->ev_count=3;s->probe_allow=true;s->next_t=200;
    for(unsigned i=0;i<3;i++)s->ev[i]=(struct dosvm_audio_event){.clock=200,.generation=7,.kind=DOSVM_EVENT_MIDI_BYTE,.value=message[i]};
    CHECK(events_due(s,1)==UINT64_MAX && s->midi_port==1);
    batch=(struct ciuki_synth_batch){.action=CIUKI_SYNTH_POLL};CHECK(!midi_service_control(renderer,&batch) && batch.count==4);
    CHECK(batch.events[0].byte==(CIUKI_SYNTH_GAIN|(100u<<8)|100u));
    for(unsigned i=0;i<3;i++)CHECK(batch.events[i+1].byte==message[i] && batch.events[i+1].source==batch.events[0].source);
    struct dosvm_audio_info info={0};
    for(unsigned c=0;c<2;c++){info.master[c]=31;info.fm[c]=31;info.output_gain[c]=0;}
    s->gain[0]=50;s->gain[1]=100;synth_volume(s,&info);
    batch=(struct ciuki_synth_batch){.action=CIUKI_SYNTH_POLL};CHECK(!midi_service_control(renderer,&batch) && batch.count==1);
    CHECK(batch.events[0].byte==(CIUKI_SYNTH_GAIN|(50u<<8)|100u));
    s->muted=true;synth_volume(s,&info);s->muted=false;
    batch=(struct ciuki_synth_batch){.action=CIUKI_SYNTH_POLL};CHECK(!midi_service_control(renderer,&batch) && batch.count==1 && batch.events[0].byte==CIUKI_SYNTH_GAIN);
    synth_volume(s,&info);synth_volume(s,&info); /* unchanged: one event */
    batch=(struct ciuki_synth_batch){.action=CIUKI_SYNTH_POLL};CHECK(!midi_service_control(renderer,&batch) && batch.count==1);
    s->ev_head=0;s->ev_count=1;
    s->ev[0]=(struct dosvm_audio_event){.clock=200,.generation=7,.kind=DOSVM_EVENT_MIDI_BYTE,.reg=1}; /* MPU reset */
    CHECK(events_due(s,1)==UINT64_MAX);
    batch=(struct ciuki_synth_batch){.action=CIUKI_SYNTH_POLL};CHECK(!midi_service_control(renderer,&batch) && batch.count==1 && batch.events[0].byte==CIUKI_SYNTH_RESET);
    s->epoch=10;slot_reset(s,10);batch=(struct ciuki_synth_batch){.action=CIUKI_SYNTH_POLL};
    CHECK(!midi_service_control(renderer,&batch) && batch.count==1 && batch.events[0].byte==CIUKI_SYNTH_CLOSE);
    /* Without a renderer the VM's own FM converter plays again. */
    midi_service_detach(renderer);CHECK(!midi_service_ready());
    struct ciuki_midi_map map={.version=1,.size=sizeof(map),.enabled=1};map.channel[1]=CIUKI_MIDI_FM;
    CHECK(!midi_mapper_control(&map,true));
    batch=(struct ciuki_synth_batch){.action=CIUKI_SYNTH_CLAIM,.enabled=1};CHECK(!midi_service_control(renderer,&batch));
    s->ev_head=0;s->ev_count=6;s->probe_allow=true;s->next_t=300;
    const uint8_t mixed[]={0x90,60,100,0x91,64,100};
    for(unsigned i=0;i<6;i++)s->ev[i]=(struct dosvm_audio_event){.clock=300,.generation=7,.kind=DOSVM_EVENT_MIDI_BYTE,.value=mixed[i]};
    CHECK(events_due(s,1)==UINT64_MAX && s->midi_port==4 && s->mapped_fm.channel[1].program==0);
    batch=(struct ciuki_synth_batch){.action=CIUKI_SYNTH_POLL};CHECK(!midi_service_control(renderer,&batch) && batch.count==4);
    CHECK(batch.events[1].byte==0x90 && batch.events[2].byte==60 && batch.events[3].byte==100);
    static int32_t pcm[512*2];fm_render(s,pcm,512);uint64_t energy=0;
    for(unsigned i=0;i<1024;i++)energy+=(uint64_t)abs(pcm[i]);CHECK(energy);
    render_capacity(s);
    s->epoch=11;slot_reset(s,11);map.enabled=0;CHECK(!midi_mapper_control(&map,true));midi_service_detach(renderer);
    puts("PASS DOS custom scheme: timestamped UART routes channel 1 to synth and channel 2 to audible FM while synth is ready");
    puts("PASS DOS MPU-401/SB MIDI UART bytes reach the shared service after the VM volume; reset, close, FM fallback");
#endif
    puts("PASS DOS physical MIDI: due times, exact byte retry, busy owner, immutable route, stale generation, reset/detach cancellation, FM fallback");
}
