#include "../boot_buffers_fixture.h"
/* Production shared MIDI Mapper: routing, fanout and exact retries. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#undef CLOCKS_PER_SEC
#undef WIFEXITED
#undef WEXITSTATUS
#undef WIFSIGNALED
#undef WTERMSIG
#include <ciuki/kernel.h>
#include <ciuki/midi_service.h>
#include <ciuki/audio_backend.h>
static struct audio_dma_device devices[2];
static const void *owners[2];
static unsigned wire[2][512],counts[2],fm[512],fm_count;
static int block=-1;
int audio_midi_port(uint32_t id){return id==100 ? 1 : id==200 ? 2 : -ENODEV;}
struct audio_dma_device *audio_playback_device(unsigned i){return i<2 ? &devices[i] : NULL;}
int es137x_midi_open(struct audio_dma_device *d,const void *owner)
{unsigned i=(unsigned)(d-devices);assert(i<2);if(owners[i])return -EBUSY;owners[i]=owner;return 0;}
int es137x_midi_write(struct audio_dma_device *d,const void *owner,uint8_t b)
{unsigned i=(unsigned)(d-devices);assert(i<2 && owners[i]==owner);if((int)i==block)return -EAGAIN;assert(counts[i]<512);wire[i][counts[i]++]=b;return 0;}
void es137x_midi_close(struct audio_dma_device *d,const void *owner)
{unsigned i=(unsigned)(d-devices);assert(i<2);if(owners[i]==owner)owners[i]=NULL;}
static void fm_byte(void *ctx,unsigned b){assert(ctx==fm);assert(fm_count<512);fm[fm_count++]=b;}
static void send(struct midi_mapper *m,const void *owner,unsigned b)
{assert(!midi_mapper_byte(m,owner,b,fm_byte,fm));}
static unsigned poll(struct file_description *renderer,unsigned *bytes)
{struct ciuki_synth_batch b={.action=CIUKI_SYNTH_POLL};assert(!midi_service_control(renderer,&b));for(unsigned i=0;i<b.count;i++)bytes[i]=b.events[i].byte;return b.count;}
int main(void)
{
    setvbuf(stdout,NULL,_IONBF,0);
    struct ciuki_midi_map map={.version=1,.size=sizeof(map),.enabled=1};
    assert(!midi_mapper_enabled());map.reserved=1;assert(midi_mapper_control(&map,true)==-EINVAL);map.reserved=0;
    for(unsigned i=0;i<16;i++)map.channel[i]=(const unsigned[]){0,1,100,200}[i%4];
    assert(!midi_mapper_control(&map,true) && midi_mapper_enabled());
    struct file_description *renderer=(void *)(uintptr_t)1;struct ciuki_synth_batch claim={.action=CIUKI_SYNTH_CLAIM,.enabled=1};
    assert(!midi_service_control(renderer,&claim));struct midi_mapper m={0};int source=0;
    assert(!midi_mapper_init(&m));unsigned result[64];
    /* Every channel and every channel message class preserves status/channel. */
    for(unsigned ch=0;ch<16;ch++)for(unsigned kind=8;kind<=14;kind++) {
        unsigned a=counts[0],b=counts[1],f=fm_count,status=(kind<<4)|ch;
        send(&m,&source,status);send(&m,&source,60);if(kind!=12 && kind!=13)send(&m,&source,100);
        unsigned n=kind==12 || kind==13 ? 2 : 3;
        if(ch%4==0){assert(poll(renderer,result)==n && result[0]==status && fm_count==f && counts[0]==a && counts[1]==b);}
        if(ch%4==1){assert(!poll(renderer,result) && fm_count==f+n && fm[f]==status && counts[0]==a && counts[1]==b);}
        if(ch%4==2){assert(!poll(renderer,result) && counts[0]==a+n && wire[0][a]==status && fm_count==f && counts[1]==b);}
        if(ch%4==3){assert(!poll(renderer,result) && counts[1]==b+n && wire[1][b]==status && fm_count==f && counts[0]==a);}
    }
    /* Running status remains independent of realtime and UART backpressure. */
    send(&m,&source,0x92);send(&m,&source,60);send(&m,&source,100);
    unsigned a=counts[0],b=counts[1],f=fm_count;block=1;
    assert(midi_mapper_byte(&m,&source,0xf8,fm_byte,fm)==-EAGAIN);
    assert(poll(renderer,result)==1 && result[0]==0xf8 && fm_count==f+1 && counts[0]==a+1 && counts[1]==b);
    assert(midi_mapper_byte(&m,&source,0xf8,fm_byte,fm)==-EAGAIN && !poll(renderer,result));
    block=-1;send(&m,&source,0xf8);assert(fm_count==f+1 && counts[0]==a+1 && counts[1]==b+1);
    send(&m,&source,64);send(&m,&source,90);assert(counts[0]==a+3);
    /* SysEx and system common fan out once; stray bytes cannot inherit a
     * cancelled channel running status. */
    const unsigned system[]={0xf0,0x7e,0x7f,9,1,0xf7,0xf2,0,0};
    a=counts[0];b=counts[1];f=fm_count;
    for(unsigned i=0;i<sizeof(system)/sizeof(*system);i++)send(&m,&source,system[i]);
    assert(poll(renderer,result)==9 && counts[0]==a+9 && counts[1]==b+9 && fm_count==f+9);
    send(&m,&source,10);assert(!poll(renderer,result) && counts[0]==a+9 && fm_count==f+9);
    assert(!midi_mapper_gain(&m,&source,CIUKI_SYNTH_GAIN|(50u<<8)|100));assert(poll(renderer,result)==1);
    /* Map changes affect new sources; the current source retains its route. */
    for(unsigned i=0;i<16;i++)map.channel[i]=1;assert(!midi_mapper_control(&map,true));
    a=counts[0];send(&m,&source,0x92);assert(counts[0]==a+1);
    midi_mapper_close(&m,&source);assert(!owners[0] && !owners[1]);assert(poll(renderer,result)==1 && result[0]==CIUKI_SYNTH_CLOSE);
    struct midi_mapper only_fm={0};assert(!midi_mapper_init(&only_fm));f=fm_count;send(&only_fm,&source,0x90);assert(fm_count==f+1 && !poll(renderer,result));
    midi_mapper_close(&only_fm,&source);
    /* Fallback deduplicates synth and explicit FM for system messages. */
    map.channel[0]=0;assert(!midi_mapper_control(&map,true));midi_service_detach(renderer);
    struct midi_mapper fallback={0};assert(!midi_mapper_init(&fallback));f=fm_count;send(&fallback,&source,0xff);assert(fm_count==f+1);midi_mapper_close(&fallback,&source);
    /* A renderer can disappear/reload between a channel status and its
     * data. Never reinterpret data under another forced-FM channel. */
    map.channel[0]=0;assert(!midi_mapper_control(&map,true));
    claim=(struct ciuki_synth_batch){.action=CIUKI_SYNTH_CLAIM,.enabled=1};assert(!midi_service_control(renderer,&claim));
    struct midi_mapper switching={0};assert(!midi_mapper_init(&switching));
    send(&switching,&source,0x91);send(&switching,&source,64);send(&switching,&source,100);
    send(&switching,&source,0x90);assert(poll(renderer,result)==1 && result[0]==0x90);
    midi_service_detach(renderer);f=fm_count;send(&switching,&source,60);send(&switching,&source,100);
    assert(fm_count==f+3 && fm[f]==0x90 && fm[f+1]==60 && fm[f+2]==100);
    claim=(struct ciuki_synth_batch){.action=CIUKI_SYNTH_CLAIM,.enabled=1};assert(!midi_service_control(renderer,&claim));
    send(&switching,&source,62);send(&switching,&source,100);
    assert(poll(renderer,result)==3 && result[0]==0x90 && result[1]==62 && result[2]==100);
    midi_mapper_close(&switching,&source);midi_service_detach(renderer);
    map.channel[0]=300;assert(!midi_mapper_control(&map,true));struct midi_mapper absent={0};assert(midi_mapper_init(&absent)==-ENODEV);
    puts("PASS MIDI Mapper: all 16 channels x 7 message classes, synth/FM/two physical ports, running status, realtime/SysEx/common fanout, exact partial retries, volume, frozen maps, close, absent-port failure FM fallback deduplication and renderer-transition running status");
}
