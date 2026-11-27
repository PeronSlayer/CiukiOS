#include "../../boot_buffers_fixture.h"
/* Real sequencer with authored events and deterministic output-frame clock. */
#define MPLAYER_TEST_FM
#include "../../../../sdk/win32/audio/midi.c"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef CIUKI_MIDISF_ROUTE_TEST
#include <ciuki/midi_service.h>
#endif
#ifdef CIUKI_MIDISF_ROUTE_TEST
static struct midi_mapper test_mapper;
static unsigned mapped_fm,preferred_mapper;
static void mapped_byte(void *ctx,unsigned byte){(void)ctx;if(byte<=255)mapped_fm++;}
#endif
static struct wa_engine engine;
static uint32_t messages[20], at[20], count, done_count;
static uint8_t wire[4096];
static unsigned wire_count,selected_port,native_resets;
static unsigned external_ports=1;
static unsigned gain_left=100,gain_right=100,gain_calls;
static int gain_error;
static int tx_budget=-1;
static uint32_t input_ports,input_owner,input_running,input_clock=100;
static uint8_t rx_bytes[128];
static unsigned rx_count,input_callbacks,input_long,input_opened,input_closed;
static uint32_t input_messages[16],input_stamps[16];
DWORD W32API GetTickCount(void) {return input_clock;}
int wa_capture_native(uint32_t n,uintptr_t a,uintptr_t b,uintptr_t c,uintptr_t bytes) {
  if(n==CIUKI_SYS_OPEN) {
    if(!strcmp((const char *)a,"/dev/mixer"))return 78;
#ifdef CIUKI_MIDISF_ROUTE_TEST
    if(midi_mapper_enabled()){memset(&test_mapper,0,sizeof(test_mapper));assert(!midi_mapper_init(&test_mapper));selected_port=0;}
#endif
    gain_left=gain_right=100;return 77;
  }
  if(n==CIUKI_SYS_CLOSE)return 0;
  assert(n==CIUKI_SYS_DEVCTL);
  if(a==78) {
    if(b==MIXER_MIDI_INPUT) {
      struct ciuki_midi_input *q=(void *)c;
      if(q->action==CIUKI_MIDI_INPUT_ENUM){if(q->device>=input_ports)return -ENOENT;q->device=1;return 0;}
      if(q->device!=1)return -ENODEV;
      if(q->action==CIUKI_MIDI_INPUT_OPEN){if(input_owner)return -EBUSY;input_owner=1;return 0;}
      if(q->action==CIUKI_MIDI_INPUT_CLOSE){input_owner=input_running=0;return 0;}
      if(q->action==CIUKI_MIDI_INPUT_START){input_running=1;rx_count=0;return 0;}
      if(q->action==CIUKI_MIDI_INPUT_STOP){input_running=0;return 0;}
      assert(q->action==CIUKI_MIDI_INPUT_READ);
      q->count=input_running ? rx_count : 0;memcpy(q->data,rx_bytes,q->count);rx_count=0;return 0;
    }
    if(b==MIXER_GET_DEFAULTS){((struct ciuki_audio_defaults *)c)->midi=0;
#ifdef CIUKI_MIDISF_ROUTE_TEST
      ((struct ciuki_audio_defaults *)c)->midi=preferred_mapper;
#endif
      return 0;}
    assert(b==MIXER_ENUM_ENDPOINT);struct ciuki_audio_endpoint *q=(void *)c;
    if(q->index>external_ports)return -ENOENT;q->identity=q->index ? 456+q->index-1 : 123;return 0;
  }
  assert(a==77);
  if(b==AUDIO_SET_GAIN){
    assert(bytes==sizeof(struct ciuki_audio_gain));struct ciuki_audio_gain *g=(void *)c;
    assert(g->version==1 && g->size==sizeof(*g));if(gain_error)return -EIO;
    gain_left=g->left;gain_right=g->right;gain_calls++;return 0;
  }
  if(b==AUDIO_RESET){native_resets++;return 0;}
  if(b==AUDIO_MIDI_SELECT){selected_port=((struct ciuki_audio_endpoint *)c)->identity;return 0;}
  assert(b==AUDIO_MIDI_WRITE && bytes==sizeof(struct ciuki_midi_data));
  struct ciuki_midi_data *q=(void *)c;
  assert(q->bytes && q->bytes<=128 && !q->accepted);
  if(!tx_budget)return -EAGAIN;
  unsigned take=q->bytes;if(tx_budget>0 && take>(unsigned)tx_budget)take=tx_budget;
#ifdef CIUKI_MIDISF_ROUTE_TEST
  if(midi_mapper_enabled() && !selected_port)for(unsigned i=0;i<take;i++)assert(!midi_mapper_byte(&test_mapper,(void *)(uintptr_t)77,q->data[i],mapped_byte,NULL));
  else if(midi_service_ready() && selected_port==123)for(unsigned i=0;i<take;i++)assert(!midi_service_byte((void *)(uintptr_t)77,q->data[i]));
#endif
  assert(wire_count+take<=sizeof(wire));memcpy(wire+wire_count,q->data,take);wire_count+=take;
  if(tx_budget>0)tx_budget-=take;q->accepted=take;return 0;
}
void *wa_alloc(uint32_t n) { return calloc(1, n); }
void wa_free(void *p) { free(p); }
void W32API CiukiAudioLock(void) {}
void W32API CiukiAudioUnlock(void) {}
struct wa_engine *W32API CiukiAudioAcquire(uint32_t rate, uint32_t *err) {
  (void)rate;
  *err = 0;
  return &engine;
}
struct wa_engine *wa_process_engine(void) { return &engine; }
void W32API GlobalMemoryStatus(MEMORYSTATUS *p) { memset(p, 0, sizeof(*p)); }
HANDLE W32API CreateFileA(const char *p, DWORD a, DWORD b,
                          SECURITY_ATTRIBUTES *s, DWORD c, DWORD d, HANDLE h) {
  (void)p;
  (void)a;
  (void)b;
  (void)s;
  (void)c;
  (void)d;
  (void)h;
  return K32_INVALID;
}
DWORD W32API GetFileSize(HANDLE h, DWORD *p) {
  (void)h;
  (void)p;
  return 0;
}
HANDLE W32API CreateFileMappingA(HANDLE h, SECURITY_ATTRIBUTES *s, DWORD a,
                                 DWORD b, DWORD c, const char *p) {
  (void)h;
  (void)s;
  (void)a;
  (void)b;
  (void)c;
  (void)p;
  return 0;
}
BOOL W32API CloseHandle(HANDLE h) {
  (void)h;
  return 1;
}
void *W32API MapViewOfFile(HANDLE h, DWORD a, DWORD b, DWORD c, DWORD d) {
  (void)h;
  (void)a;
  (void)b;
  (void)c;
  (void)d;
  return 0;
}
void w32_diag(const char *a, const char *b, const char *c) {
  (void)a;
  (void)b;
  (void)c;
}
uint32_t wa_synth_load(const void *p, uint32_t n) {
  (void)p;
  (void)n;
  return 0;
}
void wa_synth_render(void *p, int32_t *sum, uint32_t n, uint32_t rate) {
  (void)p;
  (void)sum;
  (void)n;
  (void)rate;
}
uint32_t wa_bank_full(uint32_t a, uint32_t b) {
  (void)a;
  (void)b;
  return 0;
}
uint32_t wa_synth_short(uint32_t msg) {
  assert(count < 20);
  messages[count] = msg;
  at[count++] = (uint32_t)engine.rendered;
  return 0;
}
uint32_t wa_synth_long(const uint8_t *p, uint32_t n) {
  assert(n == 6 && p[0] == 0xf0);
  messages[count] = 0xf0;
  at[count++] = (uint32_t)engine.rendered;
  return 0;
}
void wa_synth_reset(void) {}
void wa_synth_volume(uint32_t v) { (void)v; }
static void dispatch(void *p, const struct wa_event *v) {
  (void)p;
  if (v->message == 0x3c9) {
    struct midi_header *h = (void *)v->p1;
    assert((h->flags & 1) && !(h->flags & 4));
    done_count++;
  }
  if(v->message==0x3c1){assert(!v->p1 && !v->p2);input_opened++;}
  if(v->message==0x3c2){assert(!v->p1 && !v->p2);input_closed++;}
  if(v->message==0x3c3){assert(input_callbacks<16);input_messages[input_callbacks]=(uint32_t)v->p1;input_stamps[input_callbacks++]=(uint32_t)v->p2;}
  if(v->message==0x3c4){struct midi_header *h=(void *)v->p1;assert((h->flags&1) && !(h->flags&4));input_long++;}
}
static void test_midi_input(void) {
  uintptr_t in=0,out=0;uint8_t caps[76];
  assert(!midiInGetNumDevs());input_ports=1;assert(midiInGetNumDevs()==1);
  assert(midiInGetDevCapsA(1,caps,44)==2 && !midiInGetDevCapsW(0,caps,sizeof(caps)));
  assert(midiInOpen(&in,1,0,0,0)==2 && !in);
  assert(!midiInOpen(&in,0,0,0,0));wa_dispatch(&engine);assert(input_opened==1 && wa_midi_input_wait()==2);
  uintptr_t duplicate=0;assert(midiInOpen(&duplicate,0,0,0,0)==4 && !duplicate);
  assert(!midiInGetID(in,&input_ports) && !input_ports);input_ports=1;
  assert(!midiInStart(in));input_clock+=25;
  uint8_t sysex[3],tail[8];struct midi_header a={.data=(char *)sysex,.bytes=sizeof(sysex)},b={.data=(char *)tail,.bytes=sizeof(tail)};
  assert(midiInAddBuffer(in,&a,sizeof(a))==64);
  assert(!midiInPrepareHeader(in,&a,sizeof(a)) && !midiInPrepareHeader(in,&b,sizeof(b)));
  assert(!midiInAddBuffer(in,&a,sizeof(a)) && !midiInAddBuffer(in,&b,sizeof(b)));
  const uint8_t first[]={0x90,60,0xf8,100,61,101,0xf0,1,2,3,0xf8,0xf7};
  memcpy(rx_bytes,first,sizeof(first));rx_count=sizeof(first);wa_midi_input_tick();wa_dispatch(&engine);
  assert(input_callbacks==4 && input_messages[0]==0xf8 && input_messages[1]==0x643c90 && input_messages[2]==0x653d90 && input_messages[3]==0xf8);
  assert(input_stamps[0]==25 && input_long==2 && a.recorded==3 && b.recorded==2 && sysex[0]==0xf0 && tail[1]==0xf7);
  assert(midiInUnprepareHeader(in,&a,1)==11 && !midiInUnprepareHeader(in,&a,sizeof(a)) && !midiInUnprepareHeader(in,&b,sizeof(b)));
  assert(!midiInPrepareHeader(in,&b,sizeof(b)) && !midiInAddBuffer(in,&b,sizeof(b)));
  rx_bytes[0]=0xf0;rx_bytes[1]=1;rx_count=2;wa_midi_input_tick();
  assert(b.recorded==2 && (b.flags&4));assert(!midiInStop(in));
  assert(midiInClose(in)==65);wa_dispatch(&engine);
  assert(input_long==3 && b.recorded==2 && !(b.flags&4));
  assert(!midiInUnprepareHeader(in,&b,sizeof(b)) && !midiInStart(in));
  bank=(const void *)1; /* already loaded host synth bank */
  assert(!midiOutOpen(&out,0,0,0,0));wa_dispatch(&engine);
  count=0;assert(!midiConnect(in,out,0) && midiConnect(in,out,0)==67);
  assert(midiConnect(in,out,(void *)1)==11 && midiConnect(0,out,0)==5 && midiConnect(out,out,0)==8);
  const uint8_t note[]={0x90,64,99};memcpy(rx_bytes,note,3);rx_count=3;wa_midi_input_tick();wa_dispatch(&engine);
  assert(count==1 && messages[0]==0x634090);
  assert(!midiDisconnect(in,out,0));memcpy(rx_bytes,note,3);rx_count=3;wa_midi_input_tick();wa_dispatch(&engine);assert(count==1);
  assert(!midiConnect(in,out,0));assert(!midiOutClose(out));wa_dispatch(&engine);
  memcpy(rx_bytes,note,3);rx_count=3;wa_midi_input_tick();wa_dispatch(&engine);
  bank=0;
  assert(!midiOutOpen(&out,1,0,0,0));wa_dispatch(&engine);assert(!midiConnect(in,out,0));
  unsigned before=wire_count;memcpy(rx_bytes,note,3);rx_count=3;wa_midi_input_tick();wa_dispatch(&engine);
  assert(wire_count==before+3 && !memcmp(wire+before,note,3));
  assert(!midiOutClose(out));wa_dispatch(&engine);
  assert(midiInAddBuffer(in,&b,sizeof(b))==64); /* unprepared remains refused */
  assert(!midiInPrepareHeader(in,&b,sizeof(b)) && !midiInAddBuffer(in,&b,sizeof(b)));
  assert(midiInClose(in)==65);assert(!midiInStop(in) && (b.flags&4));
  assert(!midiInReset(in));assert(midiInClose(in)==65);wa_dispatch(&engine);
  assert(!midiInUnprepareHeader(in,&b,sizeof(b)) && !midiInClose(in));wa_dispatch(&engine);
  assert(input_closed==1 && !input_owner && midiInStart(in)==5 && wa_midi_input_wait()==UINT32_MAX);
  input_ports=0;
  puts("PASS fx-w32gaps Round 2 MIDI input: running status/realtime, SysEx buffers, timestamps, stop/reset, synth/UART thru, detach/close, capabilities and bad handles");
}
int main(void) {
  struct wa_transport t = {.dispatch = dispatch};
  wa_init(&engine, &t);
  engine.synth = midi_render;
  device = wa_alloc(sizeof(*device));
  device->stream = 1;
  device->paused = 1;
  device->tempo = 500000;
  device->division = 480;
  uintptr_t h = (uintptr_t)device;
  uint32_t events[] = {0,          0,          0x007f3c90, 480,        0,
                       0x0103d090, 480,        0,          0x00003c80, 0,
                       0,          0x80000006, 0x097f7ef0, 0x0000f701};
  struct midi_header header = {.data = (void *)events, .bytes = sizeof(events)};
  assert(!midiOutPrepareHeader(h, &header, sizeof(header)));
  assert(!midiStreamOut(h, &header, sizeof(header)));
  assert(midiStreamOut(h, &header, sizeof(header)) == 65);
  assert(!midiStreamRestart(h));
  int16_t out[512];
  while (engine.rendered < 34080) {
    uint32_t n = 34080 - (uint32_t)engine.rendered;
    if (n > 256)
      n = 256;
    assert(wa_render(&engine, out, n) == n);
    engine.accepted += n;
    wa_consumed(&engine, engine.accepted);
    wa_dispatch(&engine);
  }
  assert(count == 3 && messages[0] == 0x7f3c90 && at[0] == 0 &&
         messages[1] == 0x3c80 && at[1] == 33075 && messages[2] == 0xf0 &&
         at[2] == 33075);
  assert(done_count == 1 && device->pending == 0);
  assert(!midiOutUnprepareHeader(h, &header, sizeof(header)));
  uint32_t property[] = {8, 0xe728};
  assert(!midiStreamProperty(h, property, 0x80000001));
  property[1] = 0;
  assert(!midiStreamProperty(h, property, 0x40000001) && property[1] == 0xe728);
  uint32_t malformed[] = {0, 0, 0x80000040};
  header = (struct midi_header){
      .data = (void *)malformed, .bytes = sizeof(malformed), .flags = 2};
  assert(midiStreamOut(h, &header, sizeof(header)) == 11);
  assert(!midiOutClose(h));
  wa_dispatch(&engine);
  assert(midiOutGetNumDevs()==2 && !midiOutOpen(&h,1,0,0,0) && selected_port==456);
  uint32_t id;assert(!midiOutGetID(h,&id) && id==1);
  assert(midiOutSetVolume(h,0)==8 && midiOutGetVolume(h,&id)==8);
  wire_count=0;
  assert(!midiOutShortMsg(h,0xf8) && !midiOutShortMsg(h,0x01c2) && !midiOutShortMsg(h,5));
  assert(wire_count==5 && wire[0]==0xf8 && wire[1]==0xc2 && wire[2]==1 && wire[3]==0xc2 && wire[4]==5);
  uint8_t sysex[513];for(unsigned i=0;i<sizeof(sysex);i++)sysex[i]=i&127;
  sysex[0]=0xf0;sysex[1]=0x7d;sysex[512]=0xf7;
  header=(struct midi_header){.data=(void *)sysex,.bytes=sizeof(sysex)};
  assert(!midiOutPrepareHeader(h,&header,sizeof(header)));
  wire_count=0;tx_budget=200;
  assert(!midiOutLongMsg(h,&header,sizeof(header)) && (header.flags&4) && !wire_count);
  assert(wa_render(&engine,out,256)==256);engine.accepted+=256;wa_consumed(&engine,engine.accepted);wa_dispatch(&engine);
  assert(wire_count==200 && (header.flags&4));
  assert(midiOutShortMsg(h,0xf8)==67 && midiOutClose(h)==65 && midiOutUnprepareHeader(h,&header,sizeof(header))==65);
  tx_budget=-1;
  for(unsigned i=0;i<10;i++){assert(wa_render(&engine,out,256)==256);engine.accepted+=256;wa_consumed(&engine,engine.accepted);wa_dispatch(&engine);}
  assert(wire_count==sizeof(sysex) && !memcmp(wire,sysex,sizeof(sysex)) && (header.flags&1));
  assert(!device->pending && !midiOutUnprepareHeader(h,&header,sizeof(header)));
  assert(done_count==2);
  header.flags=2;tx_budget=0;
  assert(!midiOutLongMsg(h,&header,sizeof(header)) && !midiOutReset(h) && (header.flags&1));
  wa_dispatch(&engine);assert(!midiOutClose(h));wa_dispatch(&engine);
  assert(native_resets>=2 && !device && fm_fd<0);
  puts("PASS native MIDI route/caps/running status, partial 513-byte SysEx ownership/retry/reset");
  puts("PASS MIDI "
       "tempo/fractional-frames/SMPTE/long-event-padding/header-order/"
       "ownership");
  tx_budget=-1;external_ports=3;assert(midiOutGetNumDevs()==4);
  tx_budget=0;assert(midiOutOpen(&h,3,0,0,0)==WA_BUSY && !h && !device);
  assert(fm_fd==-1 && !fm_external && !fm_count && !fm_sent && !midi_output);
  tx_budget=-1;
  assert(!midiOutOpen(&h,3,0,0,0) && selected_port==458);
  assert(!midiOutGetID(h,&id) && id==3 && midiOutSetVolume(h,0)==8);
  assert(!midiOutShortMsg(h,0x7f4090));assert(!midiOutClose(h));wa_dispatch(&engine);
  external_ports=1;
  puts("PASS multiple actual MIDI endpoint identities and explicit auxiliary UART open/GetID");
  assert(!midiOutSetVolume(0,0) && !midiOutOpen(&h,0,0,0,0));
  assert(!gain_left && !gain_right && gain_calls);
  assert(!midiOutClose(h));wa_dispatch(&engine);
  assert(!midiOutOpen(&h,0,0,0,0) && !gain_left && !gain_right);
  assert(!midiOutGetVolume(h,&id) && !id);
  assert(!midiOutSetVolume(h,0xffff7fffu) && gain_left==49 && gain_right==100);
  gain_error=1;assert(midiOutSetVolume(h,0)==6);
  assert(!midiOutGetVolume(h,&id) && id==0xffff7fffu);gain_error=0;
  assert(!midiOutClose(h));wa_dispatch(&engine);
  assert(!midiOutOpen(&h,0,0,0,0) && gain_left==49 && gain_right==100);
  assert(!midiOutClose(h));wa_dispatch(&engine);
  gain_error=1;assert(midiOutOpen(&h,0,0,0,0)==6 && !h && fm_fd<0 && !device);gain_error=0;
  assert(!midiOutSetVolume(0,0xffffffffu));
  puts("PASS Win32 MIDI volume before open, close/reopen mute and balance, failed gain update/open cleanup");
  /* fx-wormsw16: midiOut/midiInGetErrorText (Wine 10.0 winmm.c and the
   * English winmm.rc table): truncation, size 0, NULL, unknown numbers. */
  {
    char text[16];uint16_t wide[8];
    assert(!midiOutGetErrorTextA(64,text,sizeof text) && !strcmp(text,"The MIDI header"));
    assert(!midiInGetErrorTextA(2,text,sizeof text) && !strncmp(text,"A device ID has",15));
    assert(!midiOutGetErrorTextW(0,wide,8) && wide[0]=='T' && wide[5]=='p' && !wide[7]);
    assert(!midiInGetErrorTextW(69,wide,1) && !wide[0]);
    assert(!midiOutGetErrorTextA(64,text,0));
    assert(midiOutGetErrorTextA(64,0,16)==11);
    assert(midiOutGetErrorTextA(12,text,sizeof text)==9 && midiOutGetErrorTextA(70,text,sizeof text)==9);
    puts("PASS MIDI error texts");
  }
#ifdef CIUKI_MIDISF_ROUTE_TEST
  struct file_description *renderer=(void *)(uintptr_t)1;
  struct ciuki_synth_batch batch={.action=CIUKI_SYNTH_CLAIM,.enabled=1};
  assert(!midi_service_control(renderer,&batch));
  assert(!midiOutOpen(&h,0,0,0,0));assert(!midiOutShortMsg(h,0x643c90));assert(!midiOutClose(h));wa_dispatch(&engine);
  batch=(struct ciuki_synth_batch){.action=CIUKI_SYNTH_POLL};assert(!midi_service_control(renderer,&batch) && batch.count>=6);
  assert(batch.events[3].byte==0x90 && batch.events[4].byte==60 && batch.events[5].byte==100);
  struct ciuki_midi_map map={.version=1,.size=sizeof(map),.enabled=1};
  map.channel[1]=CIUKI_MIDI_FM;assert(!midi_mapper_control(&map,true));preferred_mapper=123;
  assert(!midiOutOpen(&h,UINT32_MAX,0,0,0) && !selected_port);
  assert(!midiOutShortMsg(h,0x643c90) && !midiOutShortMsg(h,0x644091));
  batch=(struct ciuki_synth_batch){.action=CIUKI_SYNTH_POLL};assert(!midi_service_control(renderer,&batch) && batch.count==6 && mapped_fm==3);
  assert(!midiOutClose(h));wa_dispatch(&engine);midi_mapper_close(&test_mapper,(void *)(uintptr_t)77);
  unsigned before=mapped_fm;
  assert(!midiOutOpen(&h,1,0,0,0) && selected_port==456);assert(!midiOutShortMsg(h,0x643c91));
  assert(mapped_fm==before);assert(!midiOutClose(h));wa_dispatch(&engine);
  map.enabled=0;assert(!midi_mapper_control(&map,true));
  puts("PASS Win32 MIDI_MAPPER uses default native output and channel scheme; explicit external device bypasses mapper");
  midi_service_detach(renderer);puts("PASS Win32 midiOut uses same system service endpoint as native and DOS UART");
#endif
  test_midi_input();
  return 0;
}
