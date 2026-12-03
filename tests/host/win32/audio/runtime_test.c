/* Production facade, worker creation and native transport over copied mocks. */
#include "../../../../sdk/win32/audio/runtime.c"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
static uint32_t now, opened, closed, thread_created, priority, callback_count;
static uint64_t native_consumed, native_accepted;
static int unavailable;
static unsigned sound_notices;
static uint32_t sound_kinds;
static uint32_t waits, lock_entries, stop_at, device_rate, device_periods, underruns;
static int signalled, event_failure, thread_failure, priority_failure;
static int target_failure;
static int write_blocked;
static uint32_t write_limit, callback_cost;
static void (*before_wait)(void);
static unsigned preferred_capture=CIUKI_CAPTURE_MIC, opened_capture, started_capture;
static unsigned capture_available=1, capture_running, capture_frames, capture_reads;
static int capture_failure, reservation_failure;
static uint64_t clock_us;
static uint32_t device_phase_us, resample_phase, dispatch_us, processing_us;
static uint32_t input_fraction, input_peak, first_write_ms;
static struct wa_header *completion_header;
static uint64_t completion_due;
static unsigned completions;
/* The device clock is 48 kHz OUTPUT, independent of the engine/source rate.
 * Retire source frames with the production mixer's rational phase and its
 * final interpolation tap rule. Time continues during work and preemption. */
static void advance_us(uint32_t us) {
  uint64_t old=clock_us;
  clock_us+=us;
  now+=(uint32_t)(clock_us/1000-old/1000);
  if (capture_running) {
    input_fraction+=us*48;
    capture_frames+=input_fraction/1000;
    input_fraction%=1000;
    if (capture_frames>input_peak) input_peak=capture_frames;
  }
  if (!device_rate) return;
  uint32_t periods=(uint32_t)((clock_us+device_phase_us)*48/1000/256);
  while (device_periods<periods) {
    if (!native_accepted) { device_periods++; continue; } /* stream not started */
    unsigned gap=0;
    for (unsigned i=0;i<256;i++) {
      while (resample_phase>=48000 && native_consumed<native_accepted) {
        resample_phase-=48000; native_consumed++;
      }
      uint64_t available=native_accepted-native_consumed;
      if (!available || (resample_phase && available==1)) { gap=1; continue; }
      resample_phase+=device_rate;
      while (resample_phase>=48000 && native_consumed<native_accepted) {
        resample_phase-=48000; native_consumed++;
      }
    }
    underruns+=gap;
    device_periods++;
  }
  if (completion_header && native_consumed<completion_due)
    assert(!(completion_header->flags&WA_DONE));
}
HANDLE W32API GetProcessHeap(void) { return (HANDLE)1; }
void *W32API HeapAlloc(HANDLE h, DWORD flags, DWORD n) {
  (void)h;
  (void)flags;
  return calloc(1, n);
}
BOOL W32API HeapFree(HANDLE h, DWORD flags, void *p) {
  (void)h;
  (void)flags;
  free(p);
  return 1;
}
void W32API InitializeCriticalSection(RTL_CRITICAL_SECTION *s) {
  memset(s, 0, sizeof(*s));
}
void W32API EnterCriticalSection(RTL_CRITICAL_SECTION *s) {
  lock_entries++;
  s->RecursionCount++;
}
void W32API LeaveCriticalSection(RTL_CRITICAL_SECTION *s) {
  assert(s->RecursionCount);
  s->RecursionCount--;
}
void W32API Sleep(DWORD n) { advance_us(n*1000); }
DWORD W32API GetTickCount(void) { return now; }
HANDLE W32API CreateThread(SECURITY_ATTRIBUTES *s, DWORD stack,
                           DWORD(W32API *fn)(void *), void *arg, DWORD flags,
                           DWORD *id) {
  (void)s;
  (void)arg;
  (void)id;
  assert(stack == 65536 && fn && flags == 4);
  if (thread_failure) return 0;
  thread_created++;
  return (HANDLE)9;
}
BOOL W32API SetThreadPriority(HANDLE h, int p) {
  assert(h == (HANDLE)9);
  priority = (uint32_t)p;
  return !priority_failure;
}
DWORD W32API ResumeThread(HANDLE h) {
  assert(h == (HANDLE)9);
  return 1;
}
BOOL W32API TerminateThread(HANDLE h, DWORD code) {
  (void)h;
  (void)code;
  return 1;
}
BOOL W32API CloseHandle(HANDLE h) {
  (void)h;
  return 1;
}
BOOL W32API SetEvent(HANDLE h) {
  assert(h);
  if (h == (HANDLE)13) { signalled=1; return 1; }
  callback_count++;
  if (completion_header && (completion_header->flags&WA_DONE)) {
    assert(native_consumed>=completion_due);
    completions++;
  }
  advance_us(callback_cost*1000);
  return 1;
}
BOOL W32API PulseEvent(HANDLE h) { return SetEvent(h); }
HANDLE W32API CreateEventA(SECURITY_ATTRIBUTES *sa, BOOL manual, BOOL initial,
                           const char *name) {
  assert(!sa && !manual && !initial && !name);
  signalled=0;
  return event_failure ? 0 : (HANDLE)13;
}
BOOL W32API ResetEvent(HANDLE h) {
  assert(h == (HANDLE)13 && guard.RecursionCount == 1);
  signalled=0;
  return 1;
}
DWORD W32API WaitForSingleObject(HANDLE h, DWORD ms) {
  assert(h == (HANDLE)13 && !guard.RecursionCount && ms && ms<=100);
  waits++;
  if (before_wait) { void (*fn)(void)=before_wait; before_wait=0; fn(); }
  if (signalled) { signalled=0; return 0; }
  advance_us(ms*1000+dispatch_us);
  if (stop_at && now>=stop_at) quitting=1;
  return 258;
}
HANDLE W32API LoadLibraryA(const char *n) {
  assert(!strcmp(n, "winmm.dll"));
  return (HANDLE)11;
}
HANDLE W32API GetModuleHandleA(const char *n) {
  (void)n;
  return 0;
}
static HANDLE W32API active_sound_window(void) { return (HANDLE)0x778899; }
void *W32API GetProcAddress(HANDLE h, const char *n) {
  (void)h;
  if (!strcmp(n,"GetActiveWindow")) {
    assert(!guard.RecursionCount); /* USER lookup must precede the audio lock. */
    return (void *)active_sound_window;
  }
  return 0;
}
void w32_diag(const char *a, const char *b, const char *c) {
  (void)a;
  (void)b;
  (void)c;
}
int32_t w32_ciuki_call(void *p, uint32_t n) {
  (void)p;
  (void)n;
  return 0;
}
/* Two physical endpoint protocol fixtures. The production worker and wave
 * handles must retain separate engines, submission clocks and preferences. */
static int multiple_model;
static unsigned multiple_preferred,multiple_opened,multiple_closed;
static struct {unsigned physical;uint64_t accepted,consumed;int16_t marker;} multiple_fd[8];
static int multiple_native(uint32_t n,uintptr_t a,uintptr_t b,uintptr_t c,uintptr_t d)
{
  if(n==CIUKI_SYS_OPEN){if(!strcmp((const char *)a,"/dev/mixer"))return 80;
    assert(!strcmp((const char *)a,"/dev/audio") && b==(O_WRONLY|O_NONBLOCK));assert(multiple_opened<8);
    multiple_fd[multiple_opened].physical=multiple_preferred;return 100+(int)multiple_opened++;}
  if(n==CIUKI_SYS_CLOSE){if(a!=80){assert(a>=100 && a<108);multiple_closed++;}return 0;}
  if(n==CIUKI_SYS_DEVCTL && a==80){if(b!=MIXER_ENUM_ENDPOINT)return -ENODEV;
    struct ciuki_audio_endpoint *q=(void *)c;assert(d==sizeof(*q));if(q->role!=CIUKI_ENDPOINT_PLAYBACK || q->index>=2)return -ENOENT;
    q->identity=0x1001+q->index*0x1000;q->selected=q->index==multiple_preferred;strcpy(q->name,q->index?"Second physical output":"First physical output");return 0;}
  assert(a>=100 && a<108);unsigned at=(unsigned)a-100;
  if(n==CIUKI_SYS_DEVCTL){
    if(b==AUDIO_PLAYBACK_SELECT){const struct ciuki_audio_endpoint *q=(const void *)c;assert(d==sizeof(*q) && (q->identity==0x1001 || q->identity==0x2001));multiple_fd[at].physical=q->identity==0x2001;return 0;}
    if(b==AUDIO_SET_FORMAT){struct ciuki_audio_format *f=(void *)c;assert(d==sizeof(*f) && f->rate==48000);f->output_rate=48000;return 0;}
    if(b==AUDIO_SET_SOURCE || b==AUDIO_SET_PRODUCER_TARGET || b==AUDIO_NOTIFY_SOUND)return 0;
    assert(b==AUDIO_GET_STATUS);struct ciuki_audio_status *q=(void *)c;assert(d==sizeof(*q));q->consumed_frames=multiple_fd[at].consumed;q->stream_generation=1;return 0;}
  assert(n==CIUKI_SYS_WRITE && !(c%4));const int16_t *pcm=(const void *)b;
  for(unsigned i=0;i<c/2;i++)if(pcm[i]){if(!multiple_fd[at].marker)multiple_fd[at].marker=pcm[i];break;}
  multiple_fd[at].accepted+=c/4;return (int)c;
}
static unsigned mixer_opens, line_reads, line_refusal;
int wa_native_model(uint32_t n, uintptr_t a, uintptr_t b, uintptr_t c,
                    uintptr_t d) {
  if(multiple_model)return multiple_native(n,a,b,c,d);
  if (n == CIUKI_SYS_OPEN) {
    if (!strcmp((const char *)a, "/dev/mixer")) { mixer_opens++; return 19; }
    assert(!strcmp((const char *)a, "/dev/audio"));
    if (b == (O_RDONLY | O_NONBLOCK)) { opened_capture=preferred_capture; return capture_available ? 18 : -19; }
    assert(b == (O_WRONLY | O_NONBLOCK));
    if (unavailable)
      return -12;
    opened++;
    return 17;
  }
  if (n == CIUKI_SYS_CLOSE) {
    if (a == 18 || a==19) return 0;
    assert(a == 17);
    closed++;
    return 0;
  }
  if (n == CIUKI_SYS_DEVCTL) {
    if(a==19){if(b==MIXER_GET_LINE){line_reads++;if(line_refusal)return line_refusal;}
      if(b!=MIXER_ENUM_ENDPOINT)return -ENODEV;
      struct ciuki_audio_endpoint *q=(void *)c;assert(d==sizeof(*q));
      if(q->role==CIUKI_ENDPOINT_PLAYBACK){if(q->index)return -ENOENT;q->identity=0x1001;q->selected=1;strcpy(q->name,"Primary fixture output");return 0;}
      if(q->role==CIUKI_ENDPOINT_CAPTURE){if(!capture_available || q->index>=4)return -ENOENT;q->source=q->index;q->identity=0x1004+q->source;q->selected=q->source==preferred_capture;strcpy(q->name,"Fixture capture");return 0;}return -ENOENT;
    }
    if (a == 18) {
      if(b==AUDIO_CAPTURE_SELECT){struct ciuki_audio_endpoint *q=(void *)c;assert(d==sizeof(*q) && q->role==CIUKI_ENDPOINT_CAPTURE && q->identity>=0x1004 && q->identity<=0x1007);opened_capture=(q->identity&7)-4;return 0;}
      if (b == AUDIO_CAPTURE_READ) {
        struct ciuki_audio_capture_data *p=(void *)c;
        assert(d==sizeof(*p) && p->frames==128 && capture_running);
        if (capture_failure) return capture_failure;
        if (!capture_frames) return -EAGAIN;
        p->captured=capture_frames<128 ? capture_frames : 128;
        capture_frames-=p->captured; capture_reads++;
        for (unsigned i=0;i<p->captured;i++) { p->pcm[i*2]=8192; p->pcm[i*2+1]=-4096; }
        return 0;
      }
      struct ciuki_audio_capture *p=(void *)c;
      assert(d==sizeof(*p));
      if (b==AUDIO_CAPTURE_ACQUIRE) return reservation_failure;
      if (b==AUDIO_CAPTURE_CAPS) { p->available=capture_available; p->source=opened_capture; }
      else if (b==AUDIO_CAPTURE_START) { assert(p->gain==100 && p->rate==48000); started_capture=p->source; capture_running=1; }
      else if (b==AUDIO_CAPTURE_STOP) capture_running=0;
      else assert(0);
      return 0;
    }
    assert(a == 17);
    if (b == AUDIO_SET_FORMAT) {
      struct ciuki_audio_format *f = (void *)c;
      assert(d == sizeof(*f) && f->version == 1 && f->channels == 2 &&
             f->format == 2);
      f->output_rate=48000;
      device_rate=f->rate;
      return 0;
    }
    if (b==AUDIO_NOTIFY_SOUND) {
      const struct ciuki_sound_event *e=(void *)c;
      assert(d==sizeof(*e) && e->version==1 && !e->pid && !e->count && !e->reserved);
      assert(e->flags==CIUKI_SOUND_HWND && e->window==0x778899);
      sound_notices++; sound_kinds|=e->kind; return 0;
    }
    if (b==AUDIO_SET_PRODUCER_TARGET) {
      struct ciuki_audio_producer_target *p=(void *)c;
      assert(d==sizeof(*p) && p->version==1 && !p->reserved);
      assert(p->output_frames==512*48000/device_rate);
      return target_failure;
    }
    if (b==AUDIO_SET_SOURCE) {
      struct ciuki_audio_route *p=(void *)c;
      assert(d==sizeof(*p) && p->source==CIUKI_AUDIO_MIXED); return 0;
    }
    assert(b == AUDIO_GET_STATUS);
    advance_us(processing_us);
    struct ciuki_audio_status *s = (void *)c;
    assert(d == sizeof(*s));
    s->consumed_frames = native_consumed;
    s->stream_generation = 1;
    return 0;
  }
  assert(n == CIUKI_SYS_WRITE && a == 17 && c % 4 == 0);
  if (write_blocked) return -EAGAIN;
  if (write_limit && c/4>write_limit) c=write_limit*4;
  /* Price actual rendering and submission before the samples reach the ring. */
  advance_us(processing_us ? processing_us+(uint32_t)c/4*2 : 0);
  if (!native_accepted) first_write_ms=now;
  native_accepted += c / 4;
  assert(native_accepted - native_consumed <= 512);
  return (int)c;
}
extern uint32_t W32API waveOutOpen(uintptr_t *, uint32_t,
                                   const struct wa_format *, uintptr_t,
                                   uintptr_t, uint32_t);
extern uint32_t W32API waveOutPrepareHeader(uintptr_t, struct wa_header *,
                                            uint32_t);
extern uint32_t W32API waveOutWrite(uintptr_t, struct wa_header *, uint32_t);
extern uint32_t W32API waveOutReset(uintptr_t);
extern uint32_t W32API waveOutClose(uintptr_t);
extern uint32_t W32API timeSetEvent(uint32_t, uint32_t, uintptr_t, uintptr_t,
                                    uint32_t);
extern uint32_t W32API timeKillEvent(uint32_t);
void wa_midi_tick(void) {}
void wa_midi_input_tick(void) {}
uint32_t wa_midi_input_wait(void) {return UINT32_MAX;}
extern uint32_t W32API waveInGetNumDevs(void);
extern uint32_t W32API waveInOpen(uintptr_t *,uint32_t,const struct wa_format *,uintptr_t,uintptr_t,uint32_t);
extern uint32_t W32API waveInPrepareHeader(uintptr_t,struct wa_header *,uint32_t);
extern uint32_t W32API waveInUnprepareHeader(uintptr_t,struct wa_header *,uint32_t);
extern uint32_t W32API waveInAddBuffer(uintptr_t,struct wa_header *,uint32_t);
extern uint32_t W32API waveInStart(uintptr_t);
extern uint32_t W32API waveInStop(uintptr_t);
extern uint32_t W32API waveInReset(uintptr_t);
extern uint32_t W32API waveInClose(uintptr_t);
extern uint32_t W32API waveInGetID(uintptr_t,uint32_t *);
extern uint32_t W32API waveInGetErrorTextA(uint32_t,char *,uint32_t);
static void test_input(void) {
  struct wa_format f={1,1,24000,24000,1,8,0};
  uintptr_t h=0,other=0;
  assert(waveInGetNumDevs()==1);
  assert(!waveInOpen(0,UINT32_MAX,&f,0,0,1) && !capture_running);
  capture_available=0; assert(!waveInGetNumDevs()); capture_available=1;
  reservation_failure=-EBUSY;
  assert(waveInOpen(&h,0,&f,0,0,0)==4 && !h);
  reservation_failure=0;
  preferred_capture=CIUKI_CAPTURE_LINE;
  assert(!waveInOpen(&h,UINT32_MAX,&f,123,0,WA_CALLBACK_EVENT) && h);
  preferred_capture=CIUKI_CAPTURE_MIC; /* changes affect the next open */
  assert(waveInOpen(&other,0,&f,0,0,0)==4 && !other);
  uint32_t id=99; char error_text[16];
  assert(!waveInGetID(h,&id) && !id && waveInGetID(h,0)==11);
  assert(!waveInGetErrorTextA(4,error_text,sizeof(error_text)) && !error_text[15]);
  assert(waveInGetErrorTextA(12345,error_text,sizeof(error_text))==9);
  char pcm[100]={0};
  struct wa_header a={.data=pcm,.bytes=sizeof(pcm)}, b={.data=pcm,.bytes=20};
  assert(waveInAddBuffer(h,&a,sizeof(a))==34);
  assert(!waveInPrepareHeader(h,&a,sizeof(a)) && !waveInPrepareHeader(h,&b,sizeof(b)));
  assert(!waveInAddBuffer(h,&a,sizeof(a)));
  assert(waveInAddBuffer(h,&a,sizeof(a))==33 && waveInClose(h)==33);
  assert(waveInUnprepareHeader(h,&a,sizeof(a))==33);
  assert(!waveInStart(h) && capture_running && started_capture==CIUKI_CAPTURE_LINE);
  assert(wa_input_wait()==5);
  callback_cost=4;
  assert(worker_pass()==1); /* callback time counts against capture deadline */
  callback_cost=0;
  capture_frames=200; CiukiAudioLock(); wa_input_tick(); wa_dispatch(&engine); CiukiAudioUnlock();
  assert(a.recorded==100 && (a.flags&WA_DONE) && !(a.flags&WA_QUEUED));
  for (unsigned i=0;i<100;i++) assert((unsigned char)pcm[i]==136); /* stereo average, 8-bit */
  assert(capture_reads==2);
  assert(!waveInAddBuffer(h,&a,sizeof(a)) && !waveInAddBuffer(h,&b,sizeof(b)));
  capture_frames=20; assert(!waveInStop(h));
  assert(a.recorded==10 && (a.flags&WA_DONE) && (b.flags&WA_QUEUED));
  assert(!capture_running && !waveInReset(h) && (b.flags&WA_DONE) && !b.recorded);
  assert(wa_input_wait()==UINT32_MAX);
  CiukiAudioLock(); wa_dispatch(&engine); CiukiAudioUnlock();
  assert(!waveInUnprepareHeader(h,&a,sizeof(a)) && !waveInUnprepareHeader(h,&b,sizeof(b)));
  assert(!waveInStart(h)); capture_failure=-EIO;
  CiukiAudioLock(); wa_input_tick(); CiukiAudioUnlock();
  assert(!capture_running && waveInStart(h)==6);
  capture_failure=0; assert(!waveInClose(h) && waveInClose(h)==5);
  CiukiAudioLock(); wa_dispatch(&engine); CiukiAudioUnlock();
  assert(!private_bytes);
  puts("PASS waveIn query/caps/ownership/PCM/queue/stop/reset/error/callbacks/cleanup");
}
/* PlaySound's memory-WAV path uses the production parser/registry; file and
 * resource boundaries are absent here and explicitly fail. */
HANDLE wa_file_open(const void *p,int wide) { (void)p; (void)wide; return K32_INVALID; }
void *W32API FindResourceA(void *m,const char *n,const char *t) { (void)m;(void)n;(void)t;return 0; }
void *wa_resource_w(void *m,const WCHAR *n) { (void)m;(void)n;return 0; }
void *W32API LoadResource(void *m,void *r) { (void)m;(void)r;return 0; }
void *W32API LockResource(void *r) { (void)r;return 0; }
uint32_t W32API SizeofResource(void *m,void *r) { (void)m;(void)r;return 0; }
DWORD W32API GetFileSize(HANDLE h,DWORD *hi) { (void)h;(void)hi;return 0; }
BOOL W32API ReadFile(HANDLE h,void *p,DWORD n,DWORD *got,OVERLAPPED *o)
{ (void)h;(void)p;(void)n;(void)got;(void)o;return 0; }
extern int W32API PlaySoundA(const char *,void *,uint32_t);
static void memory_wav(uint8_t wav[48])
{
  w32_fill(wav,0,48);
  w32_put32(wav,0x46464952); w32_put32(wav+4,40); w32_put32(wav+8,0x45564157);
  w32_put32(wav+12,0x20746d66); w32_put32(wav+16,16);
  w32_put16(wav+20,1); w32_put16(wav+22,1); w32_put32(wav+24,44100);
  w32_put32(wav+28,88200); w32_put16(wav+32,2); w32_put16(wav+34,16);
  w32_put32(wav+36,0x61746164); w32_put32(wav+40,4); w32_put32(wav+44,0x00020001);
 }
static void test_memory_sound(void)
{
  uint8_t wav[48];memory_wav(wav);
  unsigned before=sound_notices;
  assert(PlaySoundA((const char *)wav,0,5));
  assert(sound_notices==before+1 && (sound_kinds&CIUKI_SOUND_PLAYSOUND));
  assert(PlaySoundA(0,0,0));
  wav[0]=0; before=sound_notices;
  assert(!PlaySoundA((const char *)wav,0,5) && sound_notices==before);
}
static void reset_worker(uint32_t rate) {
  wa_close(&engine);
  struct wa_transport transport=engine.transport;
  wa_init(&engine,&transport);
  now=waits=lock_entries=device_periods=underruns=0;
  clock_us=0; resample_phase=0; device_rate=0;
  device_phase_us=dispatch_us=processing_us=0;
  completion_header=0; completions=0;
  native_consumed=native_accepted=0;
  lines_have=0; lines_fd=-1; quitting=0; stop_at=1000;
  if (rate) assert(!wa_open(&engine,rate));
}
static uint32_t fired[32], fire_count;
static void W32API timer_callback(uintptr_t id, uint32_t msg, uintptr_t user,
                                  uintptr_t p1, uintptr_t p2) {
  (void)id; (void)msg; (void)user; (void)p1; (void)p2;
  assert(!guard.RecursionCount && fire_count<32);
  fired[fire_count++]=now;
}
static void add_early_timer(void) {
  /* A new API deadline after the pass has unlocked must interrupt its wait. */
  assert(timeSetEvent(2,0,(uintptr_t)timer_callback,0,0));
}
static uint32_t cancel_timer;
static void W32API reentrant_timer(uintptr_t id, uint32_t msg, uintptr_t user,
                                   uintptr_t p1, uintptr_t p2) {
  (void)id; (void)msg; (void)user; (void)p1; (void)p2;
  assert(!guard.RecursionCount && !timeKillEvent(cancel_timer));
  assert(timeSetEvent(2,0,(uintptr_t)timer_callback,0,0));
}
static void looping_source(struct wa_source *s, unsigned rate) {
  struct wa_format f={1,2,rate,rate*4,4,16,0};
  wa_source_init(s,&f);
  s->samples=wa_alloc(sizeof(*s->samples)+8); assert(s->samples);
  s->samples->bytes=8; s->samples->refs=1;
  s->playing=s->looping=1;
  assert(!wa_register(&engine,s));
}
static void drop_source(struct wa_source *s) {
  wa_unregister(&engine,s); wa_free(s->samples);
}
static void test_output_clock(void) {
  static const unsigned rates[]={11025,22050,44100,48000};
  static const unsigned delays[]={0,500,1000,2000};
  unsigned cases=0;
  for (unsigned n=0;n<4;n++) for (unsigned phase=0;phase<5333;phase+=333)
    for (unsigned d=0;d<4;d++) {
      reset_worker(rates[n]); stop_at=200;
      device_phase_us=phase; dispatch_us=delays[d]; processing_us=30;
      struct wa_source s; looping_source(&s,rates[n]);
      mixer_thread(0);
      if (underruns) fprintf(stderr,"sweep rate=%u phase=%u delay=%u gaps=%u\n",rates[n],phase,delays[d],underruns);
      assert(!underruns && native_consumed && native_consumed<=native_accepted);
      assert(engine.rate==(rates[n]==11025 ? 44100 : rates[n]));
      drop_source(&s); cases++;
    }
  printf("PASS output-clock sweep cases=%u rates=11025/22050/44100/48000 "
         "output=48000 phase=0..5328us dispatch=0/500/1000/2000us work=30us+2us/frame gaps=0\n",cases);
}
static uintptr_t late_wave;
static struct wa_header late_header;
static int16_t late_pcm[64*2];
static unsigned late_rate;
static void start_during_sleep(void) {
  struct wa_format f={1,2,late_rate,late_rate*4,4,16,0};
  assert(!waveOutOpen(&late_wave,0,&f,123,0,WA_CALLBACK_EVENT));
  late_header=(struct wa_header){.data=(void *)late_pcm,.bytes=sizeof(late_pcm)};
  assert(!waveOutPrepareHeader(late_wave,&late_header,sizeof(late_header)));
  assert(!waveOutWrite(late_wave,&late_header,sizeof(late_header)));
  completion_header=&late_header;
  completion_due=64*engine.rate/late_rate;
}
static void test_sleep_start_and_completion(void) {
  static const unsigned rates[]={11025,22050,44100,48000};
  for (unsigned i=0;i<4;i++) {
    reset_worker(0); stop_at=40; late_rate=rates[i];
    processing_us=30; dispatch_us=1000; before_wait=start_during_sleep;
    mixer_thread(0);
    assert(first_write_ms<2 && (late_header.flags&WA_DONE) && completions==1);
    assert(!underruns);
    completion_header=0;
    assert(!waveOutClose(late_wave));
  }
  puts("PASS buffer started during 100ms sleep interrupts wait; completion after consumed clock, exactly once at all rates");
}
static void test_capture_and_short_timers(void) {
  reset_worker(0); stop_at=20; fire_count=0;
  dispatch_us=1000;
  unsigned timer=timeSetEvent(2,0,(uintptr_t)timer_callback,0,1);
  assert(timer); mixer_thread(0);
  assert(fire_count==9);
  for (unsigned i=0;i<fire_count;i++)
    assert(fired[i]>=2*(i+1) && fired[i]<=2*(i+1)+1);
  assert(!timeKillEvent(timer) && !engine.opened);
  reset_worker(0); stop_at=40; dispatch_us=1000;
  input_fraction=input_peak=capture_frames=capture_reads=0;
  struct wa_format f={1,2,48000,192000,4,16,0};
  uintptr_t h;
  int16_t data[4096];
  struct wa_header hdr={.data=(void *)data,.bytes=sizeof(data)};
  assert(!waveInOpen(&h,0,&f,0,0,0));
  assert(!waveInPrepareHeader(h,&hdr,sizeof(hdr)));
  assert(!waveInAddBuffer(h,&hdr,sizeof(hdr)) && !waveInStart(h));
  mixer_thread(0);
  assert(!engine.opened && input_peak<=288 && capture_reads && hdr.recorded>=6000);
  assert(!waveInReset(h) && !waveInUnprepareHeader(h,&hdr,sizeof(hdr)) && !waveInClose(h));
  puts("PASS timer-only 2ms deadlines and capture-only 5ms service with 1ms dispatch delay, peak=288/512 frames");
}
static void test_pass_cpu_bound(void) {
  reset_worker(48000); stop_at=0;
  struct wa_source sources[WA_SOURCES];
  for (unsigned i=0;i<WA_SOURCES;i++) looping_source(&sources[i],48000);
  clock_t maximum=0,total=0;
  for (unsigned i=0;i<400;i++) {
    uint64_t accepted=native_accepted;
    clock_t begin=clock();
    (void)worker_pass();
    clock_t cost=clock()-begin;
    assert(native_accepted-accepted<=512);
    total+=cost; if (cost>maximum) maximum=cost;
    advance_us(5000);
  }
  double max_us=maximum*1000000.0/CLOCKS_PER_SEC;
  assert(max_us<5000); /* host CPU regression ceiling; not a physical T23 claim */
  printf("PASS host pass CPU: 64 looping PCM sources, 400 passes mean=%.1fus max=%.1fus ceiling=5000us (host only)\n",
         total*1000000.0/CLOCKS_PER_SEC/400,max_us);
  for (unsigned i=0;i<WA_SOURCES;i++) drop_source(&sources[i]);
}
/* fx-dosaudioidle: an open engine with nothing playing feeds silence for one
 * second, then stops (as DirectSound stops its primary buffer when no
 * secondary buffer plays) and waits at the 10 Hz idle cadence, so the native
 * stream drains and the transport can stop. Play resumes feeding at once. */
static void test_idle_engine(void) {
  static const unsigned rates[]={22050,44100,48000};
  for (unsigned n=0;n<3;n++) {
    unsigned rate=rates[n];
    reset_worker(rate); stop_at=3000;
    mixer_thread(0);
    uint64_t fed=native_accepted;
    assert(engine.opened && wa_idle(&engine));
    assert(fed>=rate && fed<=rate+2*WA_LEAD);   /* one second of silence, then none */
    assert(native_accepted-native_consumed<=1); /* the stream drained (interpolation keeps one) */
    stop_at=now+1000; quitting=0; waits=0;
    mixer_thread(0);
    assert(native_accepted==fed && waits<=11);  /* no 1 ms refill polling while idle */
    struct wa_source source; looping_source(&source,rate);
    for (unsigned i=0;i<8;i++) source.samples->data[i]=(uint8_t)(0x40+i); /* audible */
    assert(!wa_idle(&engine));
    stop_at=now+200; quitting=0; underruns=0;
    mixer_thread(0);
    assert(native_accepted>=fed+rate/5-2*WA_LEAD);   /* feeding resumed */
    drop_source(&source);
    assert(!wa_idle(&engine));                  /* a fresh second before idling again */
    stop_at=now+1500; quitting=0;
    mixer_thread(0);
    assert(wa_idle(&engine));
    printf("PASS idle engine rate=%u fed=%llu then stopped; resumed on play\n",rate,(unsigned long long)fed);
  }
  /* MIDI output open or a callback pending: never idle. */
  reset_worker(48000);
  engine.rendered=engine.audible+48000;
  assert(wa_idle(&engine));
  engine.synth=(void (*)(void *,int32_t *,uint32_t,uint32_t))1; assert(!wa_idle(&engine)); engine.synth=0;
  engine.callback_count=1; assert(!wa_idle(&engine)); engine.callback_count=0;
  struct wa_source paused; looping_source(&paused,48000); paused.paused=1;
  assert(wa_idle(&engine)); drop_source(&paused);
  reset_worker(0);
}
static void test_worker(void) {
  static const unsigned rates[]={11025,22050,44100,48000};
  for (unsigned n=0;n<4;n++) {
    unsigned rate=rates[n];
    reset_worker(rate);
    struct wa_format format={1,2,rate,rate*4,4,16,0};
    struct wa_source source;
    wa_source_init(&source,&format);
    source.samples=wa_alloc(sizeof(*source.samples)+8);
    assert(source.samples);
    source.samples->bytes=8; source.samples->refs=1;
    source.playing=source.looping=1;
    assert(!wa_register(&engine,&source));
    mixer_thread(0);
    assert(waits>=80 && waits<=220 && !underruns);
    assert(lock_entries==waits); /* one guard acquisition per empty-timer pass */
    printf("PASS worker rate=%u wakes_per_second=%u underruns=%u locks=%u\n",
           rate,waits,underruns,lock_entries);
    wa_unregister(&engine,&source); wa_free(source.samples);
  }
  reset_worker(0);
  mixer_thread(0);
  assert(waits==10 && lock_entries==10); /* no 1-ms timer-only idle polling */
  reset_worker(48000);
  stop_at=100; fire_count=0;
  uint32_t timer=timeSetEvent(7,0,(uintptr_t)timer_callback,0,1);
  assert(timer);
  mixer_thread(0);
  assert(fire_count==14);
  for (unsigned i=0;i<fire_count;i++) assert(fired[i]==7*(i+1));
  assert(!timeKillEvent(timer) && !underruns);
  reset_worker(0);
  stop_at=10; fire_count=0; before_wait=add_early_timer;
  mixer_thread(0);
  assert(fire_count==1 && fired[0]==2); /* event survives unlock-to-wait race */
  reset_worker(0);
  unsigned before=lock_entries;
  assert(worker_pass()==100 && lock_entries==before+1);
  reset_worker(0);
  stop_at=10; fire_count=0;
  assert(timeSetEvent(3,0,(uintptr_t)reentrant_timer,0,0));
  cancel_timer=timeSetEvent(3,0,(uintptr_t)timer_callback,0,0);
  assert(cancel_timer);
  mixer_thread(0);
  assert(fire_count==1 && fired[0]==5);
  reset_worker(48000);
  write_blocked=1;
  assert(worker_pass()==1 && !native_accepted);
  write_blocked=0; write_limit=64;
  assert(worker_pass()==1 && native_accepted==128);
  write_limit=0;
  assert(worker_pass()==5 && native_accepted==512);
  puts("PASS worker idle=10Hz timers=7ms exact API wake race callback lock release/reentry EAGAIN/short-write");
  test_output_clock();
  test_sleep_start_and_completion();
  test_capture_and_short_timers();
  test_pass_cpu_bound();
  test_idle_engine();
  wa_close(&engine);
  unsigned close_before=closed;
  uint32_t target_error=0;
  target_failure=-EINVAL;
  assert(!CiukiAudioAcquire(48000,&target_error) && target_error==6 && audio_fd==-1);
  assert(closed==close_before+1 && !engine.opened);
  target_failure=0;
  worker=0; changed=0;
  for (unsigned i=0;i<3;i++) {
    event_failure=i==0; thread_failure=i==1; priority_failure=i==2;
    uint32_t error=0;
    assert(!CiukiAudioAcquire(0,&error) && error==WA_ALLOCATED && !worker && !changed);
  }
  event_failure=thread_failure=priority_failure=0;
  puts("PASS worker event/thread/priority creation failures roll back");
}
extern uint32_t W32API waveOutGetNumDevs(void);
extern uint32_t W32API waveOutGetID(uintptr_t,uint32_t *);
struct position_fixture {uint32_t type,value[2];};
extern uint32_t W32API waveOutGetPosition(uintptr_t,struct position_fixture *,uint32_t);
static void test_multiple_outputs(void)
{
  wa_close(&engine);multiple_model=1;multiple_preferred=0;quitting=0;lines_fd=-1;lines_have=0;
  struct wa_format f={1,2,48000,192000,4,16,0};uintptr_t first,other,mapper;
  assert(waveOutGetNumDevs()==2);
  assert(!waveOutOpen(&first,0,&f,0,0,0) && !waveOutOpen(&other,1,&f,0,0,0));
  assert(multiple_opened==2 && !multiple_fd[0].physical && multiple_fd[1].physical==1);
  int16_t a[1024],b[1024];for(unsigned i=0;i<1024;i++){a[i]=1200;b[i]=3400;}
  struct wa_header ah={.data=(void *)a,.bytes=sizeof(a)},bh={.data=(void *)b,.bytes=sizeof(b)};
  assert(!waveOutPrepareHeader(first,&ah,sizeof(ah)) && !waveOutPrepareHeader(other,&bh,sizeof(bh)));
  assert(!waveOutWrite(first,&ah,sizeof(ah)) && !waveOutWrite(other,&bh,sizeof(bh)));
  worker_pass();assert(multiple_fd[0].accepted==512 && multiple_fd[1].accepted==512);
  assert(multiple_fd[0].marker==1200 && multiple_fd[1].marker==3400);
  multiple_fd[0].consumed=128;multiple_fd[1].consumed=384;worker_pass();
  struct position_fixture pa={.type=2},pb={.type=2};
  assert(!waveOutGetPosition(first,&pa,sizeof(pa)) && !waveOutGetPosition(other,&pb,sizeof(pb)));
  assert(pa.value[0]==128 && pb.value[0]==384 && !(ah.flags&WA_DONE) && !(bh.flags&WA_DONE));
  multiple_preferred=1;assert(!waveOutOpen(&mapper,UINT32_MAX,&f,0,0,0) && multiple_opened==2);
  uintptr_t retained;assert(!waveOutOpen(&retained,0,&f,0,0,0) && multiple_opened==2);assert(!waveOutClose(retained));
  uint32_t id=99;assert(!waveOutGetID(mapper,&id) && id==1);assert(!waveOutGetID(first,&id) && id==0);
  uint32_t error=99;
  struct wa_engine *preferred=CiukiAudioAcquire(48000,&error);
  assert(preferred==outputs[2].engine && !error); /* DirectSound's default entry */
  uint8_t wav[48];memory_wav(wav);
  unsigned first_sources=engine.source_count,other_sources=preferred->source_count;
  multiple_preferred=0;assert(PlaySoundA((const char *)wav,0,5));
  assert(engine.source_count==first_sources+1 && preferred->source_count==other_sources);
  multiple_preferred=1;
  assert(!PlaySoundA((const char *)wav,0,5|0x10)); /* NOSTOP retains the old sound */
  assert(engine.source_count==first_sources+1 && preferred->source_count==other_sources);
  assert(PlaySoundA((const char *)wav,0,5));
  assert(engine.source_count==first_sources && preferred->source_count==other_sources+1);
  multiple_preferred=2; /* no selectable default; the old source still belongs to output 1 */
  assert(PlaySoundA(0,0,0));
  multiple_preferred=0;
  assert(engine.source_count==first_sources && preferred->source_count==other_sources);
  assert(!waveOutClose(mapper));
  multiple_fd[0].consumed=multiple_fd[0].accepted;multiple_fd[1].consumed=multiple_fd[1].accepted;worker_pass();
  assert((ah.flags&WA_DONE) && (bh.flags&WA_DONE));assert(!waveOutClose(first) && !waveOutClose(other));
  wa_close(&engine);for(unsigned i=1;i<WA_OUTPUT_CONTEXTS;i++)if(outputs[i].engine){wa_close(outputs[i].engine);wa_free(outputs[i].engine);outputs[i]=(struct output_context){.fd=-1};}
  assert(multiple_closed==multiple_opened && !private_bytes);multiple_model=0;lines_fd=-1;lines_have=0;
  puts("PASS two physical waveOut engines: separate PCM, consumed positions, frozen handles, mapper preference, callbacks and teardown");
}
static unsigned barrier_calls;
static void W32API barrier_callback(uintptr_t handle,uint32_t message,uintptr_t user,uintptr_t p1,uintptr_t p2) {
  (void)handle;(void)message;(void)p1;(void)p2;
  assert(user==0xcafef00d && !CiukiAudioCallbackDrained(user));barrier_calls++;
}
int main(void) {
  struct wa_format f = {1, 1, 44100, 88200, 2, 16, 0};
  uintptr_t wave;
  assert(!waveOutOpen(0, 0, &f, 0, 0, 1) && !opened);
  assert(!sound_notices);
  unavailable = 1;
  assert(waveOutOpen(&wave, 0, &f, 0, 0, 0) == 4 && !wave && !thread_created);
  unavailable = 0;
  assert(!waveOutOpen(&wave, 0, &f, 123, 0, WA_CALLBACK_EVENT));
  assert(opened == 1 && thread_created == 1 && priority == 15);
  assert(sound_notices==1 && sound_kinds==CIUKI_SOUND_WAVEOUT);
  uintptr_t other;
  assert(!waveOutOpen(&other, 0, &f, 0, 0, 0) && opened == 1);
  struct wa_event barrier={.due=engine.consumed,.callback={(uintptr_t)barrier_callback,0xcafef00d,WA_CALLBACK_FUNCTION}};
  CiukiAudioLock();assert(!wa_event(&engine,&barrier));CiukiAudioUnlock();
  assert(!CiukiAudioCallbackDrained(0xcafef00d) && CiukiAudioCallbackDrained(0xabcdef01));
  CiukiAudioLock();wa_dispatch(&engine);CiukiAudioUnlock();
  assert(barrier_calls==1 && CiukiAudioCallbackDrained(0xcafef00d));
  int16_t pcm[20] = {1, 2, 3};
  struct wa_header h = {.data = (void *)pcm, .bytes = sizeof(pcm)};
  assert(!waveOutPrepareHeader(wave, &h, sizeof(h)));
  assert(!waveOutWrite(wave, &h, sizeof(h)));
  assert(waveOutClose(wave) == 33);
  CiukiAudioLock();
  wa_pump(&engine);
  wa_dispatch(&engine);
  CiukiAudioUnlock();
  assert(callback_count == 1 && !(h.flags & WA_DONE));
  native_consumed = 20;
  CiukiAudioLock();
  wa_pump(&engine);
  wa_dispatch(&engine);
  CiukiAudioUnlock();
  assert((h.flags & WA_DONE) && callback_count == 2);
  assert(!waveOutClose(wave) && !waveOutClose(other));
  uint32_t timers[16];
  now = UINT32_MAX - 3;
  for (unsigned i = 0; i < 16; i++) {
    timers[i] = timeSetEvent(5, 0, 456, 0, 0x11);
    assert(timers[i]);
  }
  assert(!timeSetEvent(5, 0, 456, 0, 0x11));
  CiukiAudioLock(); wa_timers_tick(0); CiukiAudioUnlock();
  assert(callback_count == 2);
  CiukiAudioLock(); wa_timers_tick(2); CiukiAudioUnlock();
  assert(callback_count == 18);
  CiukiAudioLock(); wa_timers_tick(52); CiukiAudioUnlock();
  assert(callback_count == 34);
  for (unsigned i = 0; i < 16; i++)
    assert(!timeKillEvent(timers[i]));
  CiukiAudioLock(); wa_timers_tick(60); CiukiAudioUnlock();
  assert(callback_count == 34);
  assert(opened == 1 && thread_created == 1);
  test_memory_sound();
  wa_close(&engine);
  assert(closed == 1);
  test_input();
  test_worker();
  test_multiple_outputs();
  /* fx-exitproc audit: ExitProcess terminated the mixer worker inside an
   * MCI/wave call, holding the audio lock. winmm's process detach
   * (lpReserved non-NULL) neither takes that lock nor waits for the
   * worker: the mock WaitForSingleObject asserts on the held lock. */
  /* fx-q3mesa: one /dev/mixer description serves every 100-ms line poll;
   * a refused descriptor is dropped and reopened by the next poll. */
  lines_fd = -1; lines_have = 0; mixer_opens = line_reads = 0;
  uint32_t saved_now = now;
  for (unsigned i = 0; i < 5; i++) { now = saved_now + i * 100; lines_poll(); }
  assert(mixer_opens == 1 && line_reads == 15 && lines_fd == 19);
  line_refusal = -EBADF; now += 100; lines_poll();
  assert(lines_fd < 0 && line_reads == 16);
  line_refusal = 0; now += 100; lines_poll();
  assert(mixer_opens == 2 && lines_fd == 19 && line_reads == 19);
  now = saved_now;
  puts("PASS fx-q3mesa mixer line poll keeps one descriptor");
  uint32_t entries = lock_entries, waited = waits;
  guard.RecursionCount = 1;
  guard.OwningThread = 9;
  assert(AudioDllMain(0, 0, (void *)1));
  assert(lock_entries == entries && waits == waited && quitting);
  guard.RecursionCount = 0;
  guard.OwningThread = 0;
  puts("PASS fx-exitproc winmm process detach: no audio lock, no worker wait");
  printf("PASS native audio "
         "singleton/format/ENOMEM/priority/queue/callbacks/wave/timers/wrap; "
         "private=%u\n",
         wa_private_bytes());
  return 0;
}
