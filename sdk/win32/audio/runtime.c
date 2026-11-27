/* One process stream and interactive worker, owned by winmm.dll.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "audio.h"
#include "worker_wait.h"
#include <ciuki/abi.h>
#include <w32/kernel32.h>
extern void W32API Sleep(DWORD);
extern HANDLE W32API CreateThread(SECURITY_ATTRIBUTES *, DWORD,
                                  DWORD(W32API *)(void *), void *, DWORD,
                                  DWORD *);
extern BOOL W32API SetThreadPriority(HANDLE, int);
extern DWORD W32API ResumeThread(HANDLE);
extern BOOL W32API SetEvent(HANDLE);
extern BOOL W32API PulseEvent(HANDLE);
extern HANDLE W32API CreateEventA(SECURITY_ATTRIBUTES *, BOOL, BOOL, const char *);
extern BOOL W32API ResetEvent(HANDLE);
extern HANDLE W32API GetModuleHandleA(const char *);
extern HANDLE W32API LoadLibraryA(const char *);
extern void *W32API GetProcAddress(HANDLE, const char *);
extern void W32API InitializeCriticalSection(RTL_CRITICAL_SECTION *);
extern void W32API EnterCriticalSection(RTL_CRITICAL_SECTION *);
extern void W32API LeaveCriticalSection(RTL_CRITICAL_SECTION *);
static struct wa_engine engine;
#define WA_OUTPUT_CONTEXTS 4u /* mapper plus three concrete physical outputs */
struct output_context {struct wa_engine *engine;int fd;uint32_t identity,device,resolved_identity;};
static struct output_context outputs[WA_OUTPUT_CONTEXTS];
static int audio_fd=-1; /* primary transport fixture/diagnostic alias */
static RTL_CRITICAL_SECTION guard;
static volatile uint32_t initialized;
/* Account the worker stack and bounded static/heap bookkeeping too. */
#define WA_RUNTIME_RESERVE (128u * 1024u)
static uint32_t private_bytes;

static HANDLE worker;
static HANDLE changed;
/* fx-q3mesa: set under the guard with every SetEvent(changed). The worker
 * resets the auto-reset event only after a signal, instead of one
 * ResetEvent system call per pass (about 190 passes/s per 44.1-kHz stream). */
static uint32_t change_signalled;
static volatile uint32_t quitting;
static volatile uint32_t module_pinned;
extern void wa_timers_tick(uint32_t);
extern uint32_t wa_timers_wait(uint32_t);
extern uint32_t wa_input_wait(void);
extern uint32_t wa_capture_wait(void);
static int native(uint32_t n, uintptr_t a, uintptr_t b, uintptr_t c,
                  uintptr_t d) {
#ifdef W32_HOST_MODEL
  extern int wa_native_model(uint32_t, uintptr_t, uintptr_t, uintptr_t,
                             uintptr_t);
  return wa_native_model(n, a, b, c, d);
#else
  int r;
  __asm__ volatile("int $0x80"
                   : "=a"(r)
                   : "a"(n), "b"(a), "c"(b), "d"(c), "S"(d)
                   : "memory", "cc");
  return r;
#endif
}
void *wa_alloc(uint32_t n) {
  if (n > WA_PRIVATE_LIMIT - sizeof(engine) - sizeof(outputs) - sizeof(guard) -
              WA_RUNTIME_RESERVE - private_bytes ||
      n > UINT32_MAX - 16)
    return 0;
  uint32_t *p = HeapAlloc(GetProcessHeap(), 8, n + 16);
  if (!p)
    return 0;
  p[0] = n;
  private_bytes += n;
  return p + 4;
}
void wa_free(void *v) {
  if (v) {
    uint32_t *p = (uint32_t *)v - 4;
    private_bytes -= p[0];
    HeapFree(GetProcessHeap(), 0, p);
  }
}
uint32_t wa_private_bytes(void) {
  return private_bytes + sizeof(engine) + sizeof(outputs) + sizeof(guard) + WA_RUNTIME_RESERVE;
}
static int dev_open(void *o, uint32_t rate) {
  struct output_context *ctx=o;
  int fd = native(CIUKI_SYS_OPEN, (uintptr_t)"/dev/audio",
                    O_WRONLY | O_NONBLOCK, 0, 0);
  if (fd < 0)
    return fd;
  ctx->fd=fd;if(ctx==&outputs[0])audio_fd=fd;
  ctx->resolved_identity=ctx->identity;
  if(!ctx->identity){struct ciuki_audio_endpoint endpoint;for(unsigned n=0;n<WA_OUTPUT_CONTEXTS-1 && !wa_output_endpoint(n,&endpoint);n++)if(endpoint.selected){ctx->resolved_identity=endpoint.identity;ctx->device=n;break;}}
  if(ctx->identity){struct ciuki_audio_endpoint endpoint={.version=1,.size=sizeof(endpoint),.role=CIUKI_ENDPOINT_PLAYBACK,.identity=ctx->identity};
    int selected=native(CIUKI_SYS_DEVCTL,fd,AUDIO_PLAYBACK_SELECT,(uintptr_t)&endpoint,sizeof(endpoint));
    if(selected<0){native(CIUKI_SYS_CLOSE,fd,0,0,0);ctx->fd=-1;if(ctx==&outputs[0])audio_fd=-1;return selected;}}
  struct ciuki_audio_format f = {.version = 1,
                                 .size = sizeof(f),
                                 .rate = rate,
                                 .format = CIUKI_AUDIO_S16LE,
                                 .channels = 2};
  int r = native(CIUKI_SYS_DEVCTL, fd, AUDIO_SET_FORMAT, (uintptr_t)&f,
                 sizeof(f));
  if (!r) {
    struct ciuki_audio_producer_target target = {.version=1, .size=sizeof(target),
        .output_frames=WA_LEAD * f.output_rate / rate};
    r=native(CIUKI_SYS_DEVCTL,fd,AUDIO_SET_PRODUCER_TARGET,
             (uintptr_t)&target,sizeof(target));
  }
  if (!r) {
    struct ciuki_audio_route route={.version=1,.size=sizeof(route),.source=CIUKI_AUDIO_MIXED};
    r=native(CIUKI_SYS_DEVCTL,fd,AUDIO_SET_SOURCE,(uintptr_t)&route,sizeof(route));
  }
  if (r<0) { native(CIUKI_SYS_CLOSE,fd,0,0,0); ctx->fd=-1;if(ctx==&outputs[0])audio_fd=-1; }
  return r;
}
void wa_output_notify(struct wa_engine *target,uint32_t kind,uintptr_t hwnd) {
  /* Resolve USER identity before taking the audio guard (USER can call audio). */
  if (!hwnd) {
    typedef HANDLE(W32API *active_fn)(void);
    active_fn active=(active_fn)GetProcAddress(GetModuleHandleA("user32.dll"),"GetActiveWindow");
    if (active) hwnd=(uintptr_t)active();
  }
  struct ciuki_sound_event e={.version=1,.size=sizeof(e),.window=(uint32_t)hwnd,
                             .kind=kind,.flags=CIUKI_SOUND_HWND};
  CiukiAudioLock();
  for(unsigned i=0;i<WA_OUTPUT_CONTEXTS;i++)if(outputs[i].engine==target && outputs[i].fd>=0)native(CIUKI_SYS_DEVCTL,i?outputs[i].fd:audio_fd,AUDIO_NOTIFY_SOUND,(uintptr_t)&e,sizeof(e));
  CiukiAudioUnlock();
}
void W32API CiukiAudioNotify(uint32_t kind,uintptr_t hwnd){wa_output_notify(&engine,kind,hwnd);}
static int dev_status(void *o, uint64_t *n, uint32_t *g) {
  struct output_context *ctx=o;int audio_fd=ctx->fd;
  struct ciuki_audio_status s = {.version = 1, .size = sizeof(s)};
  int r = native(CIUKI_SYS_DEVCTL, audio_fd, AUDIO_GET_STATUS, (uintptr_t)&s,
                 sizeof(s));
  if (r < 0)
    return r;
  *n = s.consumed_frames;
  *g = s.stream_generation;
  return 0;
}
static int dev_write(void *o, const int16_t *p, uint32_t frames) {
  struct output_context *ctx=o;
  int n = native(CIUKI_SYS_WRITE, ctx->fd, (uintptr_t)p, frames * 4, 0);
  return n < 0 ? n : n / 4;
}
static void dev_close(void *o) {
  struct output_context *ctx=o;
  if (ctx->fd >= 0)native(CIUKI_SYS_CLOSE,ctx->fd,0,0,0);
  ctx->fd=-1;if(ctx==&outputs[0])audio_fd=-1;
}
void wa_deliver(const struct wa_event *e) {
  uint32_t kind = e->callback.kind & 0x70000;
  uintptr_t t = e->callback.target;
  if (!t)
    return;
  if (kind == WA_CALLBACK_EVENT) {
    if (e->p2)
      PulseEvent((HANDLE)t);
    else
      SetEvent((HANDLE)t);
  } else if (kind == WA_CALLBACK_WINDOW) {
    typedef BOOL(W32API * post)(HANDLE, DWORD, uintptr_t, intptr_t);
    post fn =
        (post)GetProcAddress(GetModuleHandleA("user32.dll"), "PostMessageA");
    if (fn)
      fn((HANDLE)t, e->message, e->handle, (intptr_t)e->p1);
  } else if (kind == WA_CALLBACK_THREAD) {
    struct ciuki_w32_message_args a = {.action = W32_MSG_POST, .tid = (DWORD)t};
    a.header = K32_HEADER(W32_MESSAGE, a);
    a.message.message = e->message;
    a.message.wparam = (DWORD)e->handle;
    a.message.lparam = (DWORD)e->p1;
    w32_ciuki_call(&a, sizeof(a));
  } else if (kind == WA_CALLBACK_FUNCTION) {
    typedef void(W32API * fn)(uintptr_t, uint32_t, uintptr_t, uintptr_t,
                              uintptr_t);
    ((fn)t)(e->handle, e->message, e->callback.instance, e->p1, e->p2);
  }
}
static uintptr_t dispatch_instance;
static uint32_t dispatch_active;
static void dispatch(void *o, const struct wa_event *e) {
    (void)o; /* release around foreign code; callbacks may reenter */
  dispatch_instance=e->callback.instance;
  dispatch_active=1;
  LeaveCriticalSection(&guard);
  wa_deliver(e);
  EnterCriticalSection(&guard);
  dispatch_active=0;
}
/* A nonblocking per-client barrier. After reset/close or successful
 * unprepare, the caller may retire callback cookies/header storage only
 * when neither the queue nor a fetched foreign callback references it.
 * The single WinMM worker changes these fields under the audio guard. */
BOOL W32API CiukiAudioCallbackDrained(uintptr_t instance) {
  CiukiAudioLock();
  BOOL drained=!(dispatch_active && dispatch_instance==instance);
  for(unsigned i=0;drained && i<engine.callback_count;i++)
    if(engine.events[(engine.callback_head+i)%WA_CALLBACKS].callback.instance==instance)
      drained=0;
  CiukiAudioUnlock();
  return drained;
}
static void init(void) {
  uint32_t expected = 0;
  if (__atomic_compare_exchange_n(&initialized, &expected, 1, 0,
                                  __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
    InitializeCriticalSection(&guard);
    for(unsigned i=0;i<WA_OUTPUT_CONTEXTS;i++)outputs[i].fd=-1;outputs[0].engine=&engine;
    struct wa_transport t = {&outputs[0],         dev_open,  dev_status,
                             dev_write, dev_close, dispatch};
    wa_init(&engine, &t);
    __atomic_store_n(&initialized, 2, __ATOMIC_RELEASE);
  } else
    while (__atomic_load_n(&initialized, __ATOMIC_ACQUIRE) != 2)
      Sleep(0);
}
void W32API CiukiAudioLock(void) {
  init();
  EnterCriticalSection(&guard);
}
void W32API CiukiAudioUnlock(void) {
  /* The frozen cross-DLL API uses unlock as its conservative change signal.
   * Signal while locked: the worker cannot clear a newer observation. */
  if (changed) {
    change_signalled = 1;
    SetEvent(changed);
  }
  LeaveCriticalSection(&guard);
}
/* fx-q3mesa: DirectSound GetCurrentPosition, Lock and Unlock run once or
 * more per game frame (Quake III win_snd.c SNDDMA_GetDMAPos,
 * SNDDMA_BeginPainting, SNDDMA_Submit). Signalling there made the
 * priority-15 worker preempt the game for a whole mixer pass per call.
 * None of them changes what the worker waits for: a playing source is never
 * idle (wa_idle), cursor reads only observe the device, and the mixer reads
 * the application's bytes at its own cadence, as DirectSound mixes a
 * streaming secondary buffer ahead of its play cursor. Play, Stop, format,
 * notification and waveOut changes keep CiukiAudioUnlock. */
void W32API CiukiAudioUnlockQuiet(void) {
  LeaveCriticalSection(&guard);
}
static uint32_t lines_previous;
static int lines_have;
/* fx-q3mesa: the worker keeps one read-only /dev/mixer description for its
 * 10-Hz line poll instead of a path lookup, open and close (which takes the
 * kernel audio service lock) every 100 ms. Any refused read drops it; the
 * next poll opens a fresh one. Process teardown closes it. */
static int lines_fd=-1;
static void lines_poll(void) {
  uint32_t now=GetTickCount();
  if (lines_have && now-lines_previous<100) return;
  lines_previous=now; lines_have=1;
  if (lines_fd<0) lines_fd=native(CIUKI_SYS_OPEN,(uintptr_t)"/dev/mixer",O_RDONLY,0,0);
  int fd=lines_fd;
  if (fd<0) return;
  for (unsigned i=0;i<3;i++) {
    struct ciuki_mixer_line line={.version=1,.size=sizeof(line),.line=i+1};
    int r=native(CIUKI_SYS_DEVCTL,fd,MIXER_GET_LINE,(uintptr_t)&line,sizeof(line));
    if (!r && line.available && line.left<=100 && line.right<=100) {
      for(unsigned n=0;n<WA_OUTPUT_CONTEXTS;n++)if(outputs[n].engine){outputs[n].engine->line_gain[i][0]=line.mute ? 0 : line.left;outputs[n].engine->line_gain[i][1]=line.mute ? 0 : line.right;}
    }
    /* A missing line is a normal answer; a refused descriptor is not. */
    if (r==-EBADF || r==-EACCES || r==-ENOTTY || r==-EIO) {
      native(CIUKI_SYS_CLOSE,fd,0,0,0); lines_fd=-1; break;
    }
  }
}
static uint32_t output_pass(struct wa_engine *e)
{
    uint32_t observed=GetTickCount();
  uint32_t r = wa_poll(e);
  /* fx-dosaudioidle: as DirectSound stops its primary buffer when no
   * secondary buffer plays, an idle engine stops feeding silence. */
  int idle = !r && wa_idle(e);
  if (!r && !idle && e->opened && e->accepted - e->consumed < WA_LEAD) {
    /* Output quanta retire fractional source quanta after resampling. Refill
     * any consumed frames; waiting for a whole source quantum would leave
     * 44.1 kHz streams retrying at 1 ms with 277 frames still queued. */
    /* One pump writes at most a quantum. Bound work even on partial writes,
     * callback backpressure or a temporarily full native stream. */
    for (unsigned i = 0; i < WA_LEAD / WA_QUANTUM; i++) {
      uint64_t before = e->accepted;
      r = wa_pump_polled(e); /* wa_poll above observed this pass's counter */
      if (r || e->accepted == before ||
          e->accepted - e->consumed >= WA_LEAD)
        break;
    }
  }
  wa_dispatch(e);
    uint32_t elapsed=GetTickCount()-observed,wait=UINT32_MAX;
  /* An input/reset callback backlog is ready even without an output stream. */
  for (unsigned i = 0; i < e->callback_count; i++)
    if (e->events[(e->callback_head + i) % WA_CALLBACKS].due <= e->consumed)
      wait = 1;
  if (e->opened && !idle) {
    uint32_t refill = wa_refill_wait((uint32_t)(e->accepted - e->consumed),
                                    e->rate);
    /* Earliest completion can precede the refill. Keep the same consumed
     * clock used by wave DONE and DirectSound position notifications. */
    for (unsigned i = 0; i < e->callback_count; i++) {
      uint64_t due = e->events[(e->callback_head + i) % WA_CALLBACKS].due;
      uint32_t ms = due <= e->consumed ? 1 :
          (uint32_t)(due - e->consumed) * 1000u / e->rate;
      if (!ms) ms = 1;
      if (ms < refill) refill = ms;
    }
    refill = elapsed >= refill ? 1 : refill - elapsed;
    if (refill < wait) wait = refill;
  }
    if(r)w32_diag("audio","winmm.dll","transport-error");return wait;
}
static uint32_t worker_pass(void) {
  EnterCriticalSection(&guard);
  if (change_signalled) {
    change_signalled = 0;
    ResetEvent(changed);
  }
  lines_poll();
  uint32_t input_observed = GetTickCount();
  wa_input_tick();
  extern void wa_midi_input_tick(void);
  wa_midi_input_tick();
  wa_capture_tick();
  uint32_t output_wait=UINT32_MAX;
  for(unsigned i=0;i<WA_OUTPUT_CONTEXTS;i++)if(outputs[i].engine){uint32_t wait=output_pass(outputs[i].engine);if(wait<output_wait)output_wait=wait;}
  wa_timers_tick(GetTickCount()); /* guard held; callbacks release it */
  uint32_t now = GetTickCount();
  uint32_t wait = wa_timers_wait(now);
  uint32_t line_elapsed = now - lines_previous;
  uint32_t line_wait = line_elapsed >= 100 ? 1 : 100 - line_elapsed;
  if (line_wait < wait) wait = line_wait;
  uint32_t input_wait = wa_input_wait();
  extern uint32_t wa_midi_input_wait(void);
  uint32_t midi_wait=wa_midi_input_wait();
  if(midi_wait<input_wait)input_wait=midi_wait;
  uint32_t capture_wait = wa_capture_wait();
  if (capture_wait < input_wait) input_wait = capture_wait;
  if (input_wait != UINT32_MAX) {
    uint32_t input_elapsed = now - input_observed;
    input_wait = input_elapsed >= input_wait ? 1 : input_wait - input_elapsed;
  }
  if (input_wait < wait) wait = input_wait;
  if(output_wait<wait)wait=output_wait;
  LeaveCriticalSection(&guard);
  return wait;
}
static DWORD W32API mixer_thread(void *p) {
  (void)p;
  while (!quitting) {
#ifndef W32_HOST_MODEL
    extern void wa_media_wait(void);
    wa_media_wait();
#endif
    uint32_t wait = worker_pass();
    if (WaitForSingleObject(changed, wait) == UINT32_MAX) {
      w32_diag("audio", "winmm.dll", "wait-error");
      Sleep(wait); /* a failed wait must not turn into a runnable spin */
    }
  }
  return 0;
}
/* The worker's code/data must outlive application FreeLibrary calls. The
 * retained loader reference is released by process teardown, with the stream.
 * Acquire it outside the audio lock to preserve loader/audio lock ordering. */
static int pin_runtime(void) {
  uint32_t expected = 0;
  if (__atomic_compare_exchange_n(&module_pinned, &expected, 1, 0,
                                  __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
    int ok = LoadLibraryA("winmm.dll") != 0;
    __atomic_store_n(&module_pinned, ok ? 2 : 0, __ATOMIC_RELEASE);
    return ok;
  }
  while (__atomic_load_n(&module_pinned, __ATOMIC_ACQUIRE) == 1)
    Sleep(0);
  return __atomic_load_n(&module_pinned, __ATOMIC_ACQUIRE) == 2;
}
static struct wa_engine *process_acquire(uint32_t rate, uint32_t *error) {
  if (!pin_runtime()) {
    if (error)
      *error = WA_ALLOCATED;
    return 0;
  }
  CiukiAudioLock();
  uint32_t r = rate ? wa_open(&engine, rate) : 0;
  if (!r && !worker) {
    changed = CreateEventA(0, 0, 0, 0);
    if (changed)
      worker = CreateThread(0, 65536, mixer_thread, 0, 4, 0);
    /* Event-driven, bounded rendering; timers/capture need urgency even with
     * no output producer. Wine's dsound mixer and winmm timer use this class. */
    if (!worker || !SetThreadPriority(worker, 15)) {
      if (worker) {
        extern BOOL W32API TerminateThread(HANDLE, DWORD);
        TerminateThread(worker, 0);
        CloseHandle(worker);
        worker = 0;
      }
      if (changed) CloseHandle(changed);
      changed = 0;
      wa_close(&engine);
      r = WA_ALLOCATED;
    } else
      ResumeThread(worker);
  }
  CiukiAudioUnlock();
  if (error)
    *error = r;
  return r ? 0 : &engine;
}
int wa_output_endpoint(unsigned id,struct ciuki_audio_endpoint *out)
{
    if(!out)return -22;int fd=native(CIUKI_SYS_OPEN,(uintptr_t)"/dev/mixer",O_RDONLY,0,0);if(fd<0)return fd;
    *out=(struct ciuki_audio_endpoint){.version=1,.size=sizeof(*out),.role=CIUKI_ENDPOINT_PLAYBACK,.index=id};
    int result=native(CIUKI_SYS_DEVCTL,fd,MIXER_ENUM_ENDPOINT,(uintptr_t)out,sizeof(*out));native(CIUKI_SYS_CLOSE,fd,0,0,0);
    /* Legacy native services without endpoint identities have one default. */
    if((result==-22 || result==-38 || (!result && !out->identity)) && !id){out->selected=1;out->name[0]=0;return 0;}
    return result<0?result:out->identity?0:-2;
}
int wa_capture_endpoint(unsigned wanted,struct ciuki_audio_endpoint *out)
{
    if(!out || wanted>=3)return -22;
    int fd=native(CIUKI_SYS_OPEN,(uintptr_t)"/dev/mixer",O_RDONLY,0,0);if(fd<0)return fd;
    struct ciuki_audio_endpoint choices[3];uint32_t controllers[3]={0};unsigned count=0;int legacy=0;
    for(unsigned n=0;n<12;n++){
        struct ciuki_audio_endpoint row={.version=1,.size=sizeof(row),.role=CIUKI_ENDPOINT_CAPTURE,.index=n};
        int result=native(CIUKI_SYS_DEVCTL,fd,MIXER_ENUM_ENDPOINT,(uintptr_t)&row,sizeof(row));
        if(result<0 || !row.identity){if(!n && (result==-22 || result==-38 || !result))legacy=1;break;}
        unsigned at=0;while(at<count && controllers[at]!=(row.identity>>3))at++;
        if(at==count){if(count==3)continue;controllers[count]=row.identity>>3;choices[count++]=row;}else if(row.selected)choices[at]=row;
    }
    native(CIUKI_SYS_CLOSE,fd,0,0,0);
    if(legacy && !wanted){*out=(struct ciuki_audio_endpoint){.selected=1};return 0;}
    if(wanted>=count)return -2;*out=choices[wanted];out->index=wanted;return 0;
}
uint32_t wa_output_count(void)
{unsigned n=0;struct ciuki_audio_endpoint endpoint;while(n<WA_OUTPUT_CONTEXTS-1 && !wa_output_endpoint(n,&endpoint))n++;return n;}
struct wa_engine *wa_output_acquire(unsigned id,uint32_t rate,uint32_t *error)
{
    if(id==UINT32_MAX){struct ciuki_audio_endpoint preferred;unsigned at=0;for(;at<WA_OUTPUT_CONTEXTS-1 && !wa_output_endpoint(at,&preferred);at++)if(preferred.selected){id=at;break;}if(id==UINT32_MAX){if(error)*error=2;return NULL;}}
    struct ciuki_audio_endpoint endpoint;int found=wa_output_endpoint(id,&endpoint);
    if(found || id>=WA_OUTPUT_CONTEXTS-1){if(error)*error=2;return NULL;}
    if((engine.opened && outputs[0].resolved_identity==endpoint.identity) ||
       (endpoint.selected && !engine.opened && !outputs[id+1].engine))return process_acquire(rate,error);
  uint32_t result=0;if(!process_acquire(0,&result)){if(error)*error=result;return NULL;}
    CiukiAudioLock();struct output_context *ctx=&outputs[id+1];
    if(!ctx->engine){ctx->engine=wa_alloc(sizeof(*ctx->engine));if(ctx->engine){ctx->identity=endpoint.identity;ctx->device=id;ctx->fd=-1;struct wa_transport transport={ctx,dev_open,dev_status,dev_write,dev_close,dispatch};wa_init(ctx->engine,&transport);}else result=WA_NOMEM;}
    if(!result && rate)result=wa_open(ctx->engine,rate);CiukiAudioUnlock();if(error)*error=result;return result?NULL:ctx->engine;
}
/* Positive-rate callers (including DirectSound/PlaySound) request the current
 * default. Engines already retained by open objects remain frozen. */
struct wa_engine *W32API CiukiAudioAcquire(uint32_t rate, uint32_t *error) {
  return rate ? wa_output_acquire(UINT32_MAX,rate,error) : process_acquire(0,error);
}
void W32API CiukiAudioFocus(uint32_t focused) {
  CiukiAudioLock();
  for(unsigned i=0;i<WA_OUTPUT_CONTEXTS;i++)if(outputs[i].engine)outputs[i].engine->focused=!!focused;
  CiukiAudioUnlock();
}
struct wa_engine *wa_process_engine(void) {
  init();
  return &engine;
}
BOOL W32API AudioDllMain(void *module, DWORD why, void *reserved) {
  (void)module;
  (void)reserved;
  if (!why) {
    quitting = 1;
    if (changed) SetEvent(changed);
    if (initialized == 2)
      for(unsigned i=0;i<WA_OUTPUT_CONTEXTS;i++)if(outputs[i].engine){wa_close(outputs[i].engine);if(i){wa_free(outputs[i].engine);outputs[i].engine=NULL;}} /* process teardown owns workers */
  }
  return 1;
}
void wa_master(uint32_t out[2]) {
  struct ciuki_mixer_master m = {.version = 1, .size = sizeof(m)};
  int fd = native(CIUKI_SYS_OPEN, (uintptr_t)"/dev/mixer", O_RDONLY, 0, 0);
  int r = fd < 0 ? fd
                 : native(CIUKI_SYS_DEVCTL, fd, MIXER_GET_MASTER, (uintptr_t)&m,
                          sizeof(m));
  if (fd >= 0)
    native(CIUKI_SYS_CLOSE, fd, 0, 0, 0);
  out[0] = r < 0 ? 0 : m.left * 65535 / 100;
  out[1] = r < 0 ? 0 : m.right * 65535 / 100;
}

int wa_capture_native(uint32_t n, uintptr_t a, uintptr_t b, uintptr_t c, uintptr_t d)
{ return native(n,a,b,c,d); }
