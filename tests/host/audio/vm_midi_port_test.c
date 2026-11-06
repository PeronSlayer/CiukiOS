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
    slot_reset(s,8);CHECK(!owner && closes==2);
    /* The automatic FM route never takes the physical port. */
    s->ev_head=0;s->ev_count=1;s->probe_allow=true;s->next_t=0;
    s->ev[0]=(struct dosvm_audio_event){.generation=7,.kind=DOSVM_EVENT_MIDI_BYTE,.value=0x90};
    CHECK(events_due(s,1)==UINT64_MAX && count==3 && opens==2);
    slot_reset(s,9);CHECK(closes==2);
    puts("PASS DOS physical MIDI: due times, exact byte retry, busy owner, immutable route, stale generation, reset/detach cancellation, FM fallback");
}
