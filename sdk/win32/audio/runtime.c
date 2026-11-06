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
static RTL_CRITICAL_SECTION guard;
static volatile uint32_t initialized;
/* Account the worker stack and bounded static/heap bookkeeping too. */
#define WA_RUNTIME_RESERVE (128u * 1024u)
static uint32_t private_bytes;
static int audio_fd = -1;
static HANDLE worker;
static HANDLE changed;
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
  if (n > WA_PRIVATE_LIMIT - sizeof(engine) - sizeof(guard) -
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
  return private_bytes + sizeof(engine) + sizeof(guard) + WA_RUNTIME_RESERVE;
}
static int dev_open(void *o, uint32_t rate) {
  (void)o;
  audio_fd = native(CIUKI_SYS_OPEN, (uintptr_t)"/dev/audio",
                    O_WRONLY | O_NONBLOCK, 0, 0);
  if (audio_fd < 0)
    return audio_fd;
  struct ciuki_audio_format f = {.version = 1,
                                 .size = sizeof(f),
                                 .rate = rate,
                                 .format = CIUKI_AUDIO_S16LE,
                                 .channels = 2};
  int r = native(CIUKI_SYS_DEVCTL, audio_fd, AUDIO_SET_FORMAT, (uintptr_t)&f,
                 sizeof(f));
  if (!r) {
    struct ciuki_audio_producer_target target = {.version=1, .size=sizeof(target),
        .output_frames=WA_LEAD * f.output_rate / rate};
    r=native(CIUKI_SYS_DEVCTL,audio_fd,AUDIO_SET_PRODUCER_TARGET,
             (uintptr_t)&target,sizeof(target));
  }
  if (!r) {
    struct ciuki_audio_route route={.version=1,.size=sizeof(route),.source=CIUKI_AUDIO_MIXED};
    r=native(CIUKI_SYS_DEVCTL,audio_fd,AUDIO_SET_SOURCE,(uintptr_t)&route,sizeof(route));
  }
  if (r<0) { native(CIUKI_SYS_CLOSE,audio_fd,0,0,0); audio_fd=-1; }
  return r;
}
void W32API CiukiAudioNotify(uint32_t kind, uintptr_t hwnd) {
  /* Resolve USER identity before taking the audio guard (USER can call audio). */
  if (!hwnd) {
    typedef HANDLE(W32API *active_fn)(void);
    active_fn active=(active_fn)GetProcAddress(GetModuleHandleA("user32.dll"),"GetActiveWindow");
    if (active) hwnd=(uintptr_t)active();
  }
  struct ciuki_sound_event e={.version=1,.size=sizeof(e),.window=(uint32_t)hwnd,
                             .kind=kind,.flags=CIUKI_SOUND_HWND};
  CiukiAudioLock();
  if (audio_fd>=0) native(CIUKI_SYS_DEVCTL,audio_fd,AUDIO_NOTIFY_SOUND,(uintptr_t)&e,sizeof(e));
  CiukiAudioUnlock();
}
static int dev_status(void *o, uint64_t *n, uint32_t *g) {
  (void)o;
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
  (void)o;
  int n = native(CIUKI_SYS_WRITE, audio_fd, (uintptr_t)p, frames * 4, 0);
  return n < 0 ? n : n / 4;
}
static void dev_close(void *o) {
  (void)o;
  if (audio_fd >= 0)
    native(CIUKI_SYS_CLOSE, audio_fd, 0, 0, 0);
  audio_fd = -1;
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
    struct wa_transport t = {0,         dev_open,  dev_status,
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
  if (changed)
    SetEvent(changed);
  LeaveCriticalSection(&guard);
}
static uint32_t lines_previous;
static int lines_have;
static void lines_poll(void) {
  uint32_t now=GetTickCount();
  if (lines_have && now-lines_previous<100) return;
  lines_previous=now; lines_have=1;
  int fd=native(CIUKI_SYS_OPEN,(uintptr_t)"/dev/mixer",O_RDONLY,0,0);
  if (fd<0) return;
  for (unsigned i=0;i<3;i++) {
    struct ciuki_mixer_line line={.version=1,.size=sizeof(line),.line=i+1};
    if (!native(CIUKI_SYS_DEVCTL,fd,MIXER_GET_LINE,(uintptr_t)&line,sizeof(line)) &&
        line.available && line.left<=100 && line.right<=100) {
      engine.line_gain[i][0]=line.mute ? 0 : line.left;
      engine.line_gain[i][1]=line.mute ? 0 : line.right;
    }
  }
  native(CIUKI_SYS_CLOSE,fd,0,0,0);
}
static uint32_t worker_pass(void) {
  EnterCriticalSection(&guard);
  ResetEvent(changed);
  lines_poll();
  uint32_t input_observed = GetTickCount();
  wa_input_tick();
  wa_capture_tick();
  uint32_t observed = GetTickCount();
  uint32_t r = wa_poll(&engine);
  /* fx-dosaudioidle: as DirectSound stops its primary buffer when no
   * secondary buffer plays, an idle engine stops feeding silence. */
  int idle = !r && wa_idle(&engine);
  if (!r && !idle && engine.opened && engine.accepted - engine.consumed < WA_LEAD) {
    /* Output quanta retire fractional source quanta after resampling. Refill
     * any consumed frames; waiting for a whole source quantum would leave
     * 44.1 kHz streams retrying at 1 ms with 277 frames still queued. */
    /* One pump writes at most a quantum. Bound work even on partial writes,
     * callback backpressure or a temporarily full native stream. */
    for (unsigned i = 0; i < WA_LEAD / WA_QUANTUM; i++) {
      uint64_t before = engine.accepted;
      r = wa_pump(&engine);
      if (r || engine.accepted == before ||
          engine.accepted - engine.consumed >= WA_LEAD)
        break;
    }
  }
  wa_dispatch(&engine);
  wa_timers_tick(GetTickCount()); /* guard held; callbacks release it */
  uint32_t now = GetTickCount();
  uint32_t elapsed = now - observed;
  uint32_t wait = wa_timers_wait(now);
  uint32_t line_elapsed = now - lines_previous;
  uint32_t line_wait = line_elapsed >= 100 ? 1 : 100 - line_elapsed;
  if (line_wait < wait) wait = line_wait;
  uint32_t input_wait = wa_input_wait();
  uint32_t capture_wait = wa_capture_wait();
  if (capture_wait < input_wait) input_wait = capture_wait;
  if (input_wait != UINT32_MAX) {
    uint32_t input_elapsed = now - input_observed;
    input_wait = input_elapsed >= input_wait ? 1 : input_wait - input_elapsed;
  }
  if (input_wait < wait) wait = input_wait;
  /* An input/reset callback backlog is ready even without an output stream. */
  for (unsigned i = 0; i < engine.callback_count; i++)
    if (engine.events[(engine.callback_head + i) % WA_CALLBACKS].due <= engine.consumed)
      wait = 1;
  if (engine.opened && !idle) {
    uint32_t refill = wa_refill_wait((uint32_t)(engine.accepted - engine.consumed),
                                    engine.rate);
    /* Earliest completion can precede the refill. Keep the same consumed
     * clock used by wave DONE and DirectSound position notifications. */
    for (unsigned i = 0; i < engine.callback_count; i++) {
      uint64_t due = engine.events[(engine.callback_head + i) % WA_CALLBACKS].due;
      uint32_t ms = due <= engine.consumed ? 1 :
          (uint32_t)(due - engine.consumed) * 1000u / engine.rate;
      if (!ms) ms = 1;
      if (ms < refill) refill = ms;
    }
    refill = elapsed >= refill ? 1 : refill - elapsed;
    if (refill < wait) wait = refill;
  }
  LeaveCriticalSection(&guard);
  if (r)
    w32_diag("audio", "winmm.dll", "transport-error");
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
struct wa_engine *W32API CiukiAudioAcquire(uint32_t rate, uint32_t *error) {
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
void W32API CiukiAudioFocus(uint32_t focused) {
  CiukiAudioLock();
  engine.focused = !!focused;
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
      wa_close(&engine); /* OS teardown closes worker/native descriptors even on
                            forced exit. */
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
