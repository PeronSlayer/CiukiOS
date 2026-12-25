/* ActiveMovie FilterGraph: COM activation, graph-owned renderer thread,
 * transport, media-time seeking and completion events over real MCI streams.
 * Interface layouts follow Microsoft control.idl/strmif.idl (Windows 98 SDK).
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/base.h>
#include "mci.h"
typedef void *HANDLE;
#ifndef W32_HOST_MODEL
int _fltused;
#endif
#ifndef W32_HOST_MODEL
#define IMPORT __declspec(dllimport)
#else
#define IMPORT
#endif
IMPORT void *W32API GetProcessHeap(void);
IMPORT void *W32API HeapAlloc(void *,uint32_t,uint32_t);
IMPORT int W32API HeapFree(void *,uint32_t,void *);
IMPORT HANDLE W32API CreateEventA(void *,int,int,const char *);
IMPORT int W32API SetEvent(HANDLE);
IMPORT int W32API ResetEvent(HANDLE);
IMPORT uint32_t W32API WaitForSingleObject(HANDLE,uint32_t);
IMPORT uint32_t W32API WaitForMultipleObjects(uint32_t,const HANDLE *,int,uint32_t);
IMPORT uint32_t W32API GetCurrentThreadId(void);
IMPORT int W32API CloseHandle(HANDLE);
IMPORT HANDLE W32API CreateThread(void *,uint32_t,uint32_t(W32API *)(void *),void *,uint32_t,uint32_t *);
IMPORT void W32API InitializeCriticalSection(void *);
IMPORT void W32API EnterCriticalSection(void *);
IMPORT void W32API LeaveCriticalSection(void *);
IMPORT void W32API DeleteCriticalSection(void *);
IMPORT uint32_t W32API GetTickCount(void);
IMPORT uint32_t W32API mciSendCommandW(uint32_t,uint32_t,uintptr_t,void *);
IMPORT int W32API PostMessageA(uintptr_t,uint32_t,uintptr_t,intptr_t);
IMPORT int W32API SetParent(uintptr_t,uintptr_t);
IMPORT uintptr_t W32API GetParent(uintptr_t);
IMPORT int32_t W32API GetWindowLongA(uintptr_t,int);
IMPORT int32_t W32API SetWindowLongA(uintptr_t,int,int32_t);
IMPORT int W32API IsWindowVisible(uintptr_t);
IMPORT int W32API ShowWindow(uintptr_t,int);
IMPORT int W32API SetWindowPos(uintptr_t,uintptr_t,int,int,int,int,uint32_t);
IMPORT int W32API SetPropA(uintptr_t,const char *,void *);
IMPORT void *W32API GetPropA(uintptr_t,const char *);
IMPORT void *W32API RemovePropA(uintptr_t,const char *);
struct graph_msg {uintptr_t window;uint32_t message;uintptr_t wp;intptr_t lp;uint32_t time;int32_t point[2];};
IMPORT int W32API PeekMessageA(struct graph_msg *,uintptr_t,uint32_t,uint32_t,uint32_t);
IMPORT int W32API TranslateMessage(const struct graph_msg *);
IMPORT intptr_t W32API DispatchMessageA(const struct graph_msg *);
IMPORT uint32_t W32API MsgWaitForMultipleObjects(uint32_t,const HANDLE *,int,uint32_t,uint32_t);
IMPORT uintptr_t W32API CreateWindowExA(uint32_t,const char *,const char *,uint32_t,int,int,int,int,uintptr_t,uintptr_t,void *,void *);
IMPORT int W32API DestroyWindow(uintptr_t);
#define HR_BAD ((int32_t)0x80070057u)
#define HR_PTR ((int32_t)0x80004003u)
#define HR_NOINTERFACE ((int32_t)0x80004002u)
#define HR_NOTIMPL ((int32_t)0x80004001u)
#define HR_FAIL ((int32_t)0x80004005u)
#define HR_NOTREADY ((int32_t)0x80040209u)
#define HR_ABORT ((int32_t)0x80004004u)
#define HR_WRONG_STATE ((int32_t)0x80040227u) /* VFW_E_WRONG_STATE */
#define WAIT_INFINITE 0xffffffffu
#define WAIT_TIMEOUT_CODE 258u
#define WAIT_FAILED_CODE 0xffffffffu
#define QUEUE_POSTMESSAGE 0x0008u /* QS_POSTMESSAGE */
#define QUEUE_SENDMESSAGE 0x0040u /* QS_SENDMESSAGE */
#define QUEUE_ALLINPUT 0x00ffu    /* QS_ALLINPUT (Windows 98) */
#define WINDOW_MESSAGE_ONLY ((uintptr_t)(intptr_t)-3) /* HWND_MESSAGE */
#define STYLE_INDEX (-16)         /* GWL_STYLE */
#define STYLE_CHILD 0x40000000    /* WS_CHILD */
/* Event codes (evcode.h). */
#define EC_COMPLETE 1
#define EC_USERABORT 2
#define EC_ERRORABORT 3
#define GRAPH_EVENTS 8u
/* Completion poll when the graph has no notification thread (it could not
 * start): the worker queries MCI_STATUS MODE while a PLAY is active. */
#define GRAPH_POLL_MS 10u
struct am_guid {uint32_t a;uint16_t b,c;uint8_t d[8];};
#define G(a,b,c,d0,d1,d2,d3,d4,d5,d6,d7) {a,b,c,{d0,d1,d2,d3,d4,d5,d6,d7}}
static const struct am_guid unknown=G(0,0,0,0xc0,0,0,0,0,0,0,0x46);
static const struct am_guid dispatch_id=G(0x20400,0,0,0xc0,0,0,0,0,0,0,0x46);
static const struct am_guid basic_video_id=G(0x56a868b5,0x0ad4,0x11ce,0xb0,0x3a,0,0x20,0xaf,0xb,0xa7,0x70);
static const struct am_guid position_id=G(0x56a868b2,0x0ad4,0x11ce,0xb0,0x3a,0,0x20,0xaf,0xb,0xa7,0x70);
static const struct am_guid factory_id=G(1,0,0,0xc0,0,0,0,0,0,0,0x46);
static const struct am_guid graph_id=G(0x56a868a9,0x0ad4,0x11ce,0xb0,0x3a,0,0x20,0xaf,0xb,0xa7,0x70);
static const struct am_guid filter_id=G(0x56a8689f,0x0ad4,0x11ce,0xb0,0x3a,0,0x20,0xaf,0xb,0xa7,0x70);
static const struct am_guid control_id=G(0x56a868b1,0x0ad4,0x11ce,0xb0,0x3a,0,0x20,0xaf,0xb,0xa7,0x70);
static const struct am_guid event_id=G(0x56a868b6,0x0ad4,0x11ce,0xb0,0x3a,0,0x20,0xaf,0xb,0xa7,0x70);
static const struct am_guid event_ex_id=G(0x56a868c0,0x0ad4,0x11ce,0xb0,0x3a,0,0x20,0xaf,0xb,0xa7,0x70);
static const struct am_guid seeking_id=G(0x36b73880,0xc2c8,0x11cf,0x8b,0x46,0,0x80,0x5f,0x6c,0xef,0x60);
static const struct am_guid audio_id=G(0x56a868b3,0x0ad4,0x11ce,0xb0,0x3a,0,0x20,0xaf,0xb,0xa7,0x70);
static const struct am_guid window_id=G(0x56a868b4,0x0ad4,0x11ce,0xb0,0x3a,0,0x20,0xaf,0xb,0xa7,0x70);
static const struct am_guid media_time=G(0x7b785574,0x8c82,0x11cf,0xbc,0xc,0,0xaa,0,0xac,0x74,0xf6);
static const struct am_guid clsid=G(0xe436ebb3,0x524f,0x11ce,0x9f,0x53,0,0x20,0xaf,0xb,0xa7,0x70);
static int same(const void *a,const void *b){if(!a || !b)return 0;const uint8_t *p=a,*q=b;for(unsigned i=0;i<16;i++)if(p[i]!=q[i])return 0;return 1;}
static uint32_t time_ms(int64_t value){uint64_t n=(uint64_t)value,q=0,r=0;for(int i=63;i>=0;i--){r=(r<<1)|((n>>i)&1);if(r>=10000){r-=10000;q|=(uint64_t)1<<i;}}return (uint32_t)q;}
struct graph;
struct iface {const void *vtable;struct graph *owner;};
struct graph {
  struct iface builder,control,seeking,event,window,audio,basic_video,position;
  volatile uint32_t refs;
  RTL_CRITICAL_SECTION guard,event_guard,audio_guard;
  /* halted: set while the graph is not running (WaitForCompletion ends). */
  HANDLE thread,request,response,complete,halted,notifier,notifier_quit;
  uint32_t message,flags,result;
  _Atomic uint32_t device,state,quit,event_cancelled,notify_flags,sender,dead,doomed;
  /* fx-gtad3d round 4: the event queue (event_guard). */
  struct {int32_t code;intptr_t param;} events[GRAPH_EVENTS];
  uint32_t event_head,event_count;
  /* fx-gtad3d round 5 (event_guard): the stream's end as a renderer caches
   * it (DirectShow BaseClasses renbase.cpp CBaseRenderer m_bEOS and
   * m_bEOSDelivered): eos is 0 or the EC_COMPLETE/EC_USERABORT/EC_ERRORABORT
   * that ended it; delivered once its EC_COMPLETE was queued; changing while
   * a state transition runs. issued counts the PLAYs sent with MCI_NOTIFY to
   * the notification window, received the notifications it got (MCI posts
   * exactly one per such PLAY, in order: Microsoft Learn MM_MCINOTIFY), and
   * live is the PLAY whose notification ends the stream (0: none). */
  uint32_t eos,delivered,changing;
  uint32_t issued,received,live;
  uintptr_t video;
  _Atomic uintptr_t notify_target;
  void *params;
  _Atomic uint32_t end,active,has_video;
  _Atomic int32_t volume,balance,auto_show;
  _Atomic uintptr_t notify_window,notify_data;
  _Atomic uint32_t notify_message;
};
static volatile uint32_t objects,locks,factory_refs;
static struct graph *owner(void *p){return ((struct iface *)p)->owner;}
static uint32_t W32API addref(void *p){return __atomic_add_fetch(&owner(p)->refs,1,__ATOMIC_RELAXED);}
/* fx-gtad3d round 4: an application thread waiting for the graph's worker
 * keeps answering the messages other threads send it. The worker owns the
 * video window; it sends to the application's windows (WM_PARENTNOTIFY of a
 * click on the child video window or of its destruction, WM_STYLECHANGING of
 * a cross-thread put_WindowStyle) and cannot finish the request while the
 * caller only waits. DirectShow's BaseClasses (wxutil.cpp
 * WaitDispatchingMessages, used by winutil.cpp CBaseWindow::DoneWithWindow):
 * "While waiting messages sent to windows on our thread by SendMessage will
 * be processed. Using this function to do waits and mutual exclusion avoids
 * some deadlocks in objects with windows": a zero wait first, then
 * MsgWaitForMultipleObjects(QS_SENDMESSAGE) in slices of at most 10 ms, and
 * PeekMessage(PM_NOREMOVE) after each wake or slice to deliver the sent
 * messages. A thread without a message queue falls back to a plain wait.
 * The first of N handles signalled is returned (WaitForMultipleObjects). */
static uint32_t wait_dispatching(uint32_t n,const HANDLE *h){
  for(;;){
    uint32_t r=WaitForMultipleObjects(n,h,0,0);
    if(r!=WAIT_TIMEOUT_CODE)return r;
    r=MsgWaitForMultipleObjects(n,h,0,10,QUEUE_SENDMESSAGE);
    if(r==WAIT_FAILED_CODE)return WaitForMultipleObjects(n,h,0,WAIT_INFINITE);
    if(r!=n && r!=WAIT_TIMEOUT_CODE)return r;
    struct graph_msg m;PeekMessageA(&m,0,0,0,0);
  }
}
static void graph_end(struct graph *g);
static void graph_close_handles(struct graph *g);
static int32_t send(struct graph *g,uint32_t msg,uint32_t flags,void *params){
  if(!g->has_video && (msg==MCI_WINDOW || msg==MCI_PUT || msg==MCI_WHERE ||
      msg==MCI_UPDATE || (msg==MCI_STATUS && params && ((struct mci_status *)params)->item==MCI_DGV_STATUS_FRAME_RATE)))return HR_NOINTERFACE;
  /* A message the worker sends this thread while it serves this thread's
   * request may call the graph again (a window procedure): the request in
   * flight cannot be replaced, so the nested call fails. */
  uint32_t self=GetCurrentThreadId();
  if(g->sender==self)return HR_WRONG_STATE;
  EnterCriticalSection(&g->guard);
  /* A worker that has ended (it never answers again) fails the call instead
   * of leaving the caller waiting on the response for ever. */
  if(g->dead){LeaveCriticalSection(&g->guard);return HR_FAIL;}
  g->sender=self;g->message=msg;g->flags=flags;g->params=params;
  ResetEvent(g->response);SetEvent(g->request);
  HANDLE waits[2]={g->response,g->thread};uint32_t woke=wait_dispatching(2,waits);
  if(woke!=0)g->dead=1;
  uint32_t result=woke==0?g->result:1;g->sender=0;LeaveCriticalSection(&g->guard);
  /* fx-gtad3d round 5: the final Release ran inside a message the worker
   * sent this thread during the request (release): the request is answered
   * now, so the graph's threads end here. The object's memory stays
   * allocated, because the method that called send() may still read it. */
  if(g->doomed){g->doomed=0;graph_end(g);graph_close_handles(g);}
  return result?HR_FAIL:0;
}
/* Queue one event for IMediaEvent (event_guard held). */
static void event_push(struct graph *g,int32_t code,intptr_t param){
  if(g->event_count==GRAPH_EVENTS){g->event_head=(g->event_head+1)%GRAPH_EVENTS;g->event_count--;}
  uint32_t i=(g->event_head+g->event_count)%GRAPH_EVENTS;
  g->events[i].code=code;g->events[i].param=param;g->event_count++;SetEvent(g->complete);
}
/* Take the oldest event (event_guard held); the handle stays set while any
 * event remains, as IMediaEvent::GetEventHandle's manual-reset event. */
static int event_pop(struct graph *g,int32_t *code,intptr_t *param){
  if(!g->event_count)return 0;
  *code=g->events[g->event_head].code;*param=g->events[g->event_head].param;
  g->event_head=(g->event_head+1)%GRAPH_EVENTS;if(!--g->event_count)ResetEvent(g->complete);return 1;
}
/* A transition to running drops the queued EC_COMPLETE events (event_guard
 * held). Wine 10.0 dlls/quartz/filtergraph.c graph_start; its conformance
 * test (dlls/quartz/tests/filtergraph.c test_events): "Pausing and then
 * running the graph clears pending EC_COMPLETE events. This remains true
 * even with default handling canceled." Stop and Pause keep them. */
static void event_drop_complete(struct graph *g){
  uint32_t kept=0;struct {int32_t code;intptr_t param;} keep[GRAPH_EVENTS];
  for(uint32_t i=0;i<g->event_count;i++){uint32_t at=(g->event_head+i)%GRAPH_EVENTS;
    if(g->events[at].code!=EC_COMPLETE){keep[kept].code=g->events[at].code;keep[kept].param=g->events[at].param;kept++;}}
  for(uint32_t i=0;i<kept;i++){g->events[i].code=keep[i].code;g->events[i].param=keep[i].param;}
  g->event_head=0;g->event_count=kept;if(!kept)ResetEvent(g->complete);
}
/* One message to the application's notify window per queued event. */
static void event_post(struct graph *g){
  if(g->notify_window && !(g->notify_flags&1))PostMessageA(g->notify_window,g->notify_message,0,(intptr_t)g->notify_data);
}
/* A running graph delivers the cached end of its stream once (event_guard
 * held). Microsoft Learn EC_COMPLETE: "If the renderer is paused, it does
 * not send EC_COMPLETE until the IMediaFilter::Run method is called.
 * Furthermore, it continues to send EC_COMPLETE events for each transition
 * from pause to run, until the filter is either stopped or flushed."
 * The event is queued whether or not the application cancelled the default
 * handling (IMediaEvent::CancelDefaultHandling: "The event notification is
 * passed to the application"; EC_COMPLETE: "If the default action is
 * disabled for this event, the application receives all of the EC_COMPLETE
 * events from the renderers"). The graph has one renderer, the MCI device,
 * so both cases queue one EC_COMPLETE (lParam1 S_OK; lParam2 0, which the
 * EC_COMPLETE page allows: "Zero, or a pointer to the renderer's IBaseFilter
 * interface"). */
static void stream_deliver(struct graph *g){
  if(g->eos!=EC_COMPLETE || g->delivered || g->state!=2 || g->changing)return;
  g->delivered=1;event_push(g,EC_COMPLETE,0);event_post(g);
}
/* Playback ended without the application (event_guard held): the clip
 * completed (EC_COMPLETE), the renderer stopped on its own (EC_USERABORT:
 * "video renderers send this event if the user closes the video window",
 * Microsoft Learn EC_USERABORT) or failed (EC_ERRORABORT). The graph keeps
 * its state: Microsoft Learn, Responding to Events, "an EC_COMPLETE event
 * does not cause the filter graph to stop"; IMediaControl::Run, "When
 * playback reaches the end of the stream, the graph continues to run, but
 * the filters do not stream any more data"; EC_USERABORT, default action
 * "None. The application must decide whether to stop the graph". */
static void stream_end(struct graph *g,int32_t code,intptr_t param){
  g->active=0;g->eos=(uint32_t)code;g->delivered=0;
  if(code==EC_COMPLETE)stream_deliver(g);
  else{event_push(g,code,param);event_post(g);}
}
/* State transitions of the graph (IMediaControl Run, Pause, Stop and a
 * seek). While one runs, the stream's end is cached, not delivered; a
 * transition to running first drops the queued EC_COMPLETE events. */
static void state_begin(struct graph *g,int start){
  EnterCriticalSection(&g->event_guard);g->changing++;if(start)event_drop_complete(g);LeaveCriticalSection(&g->event_guard);
}
/* The transition ends in STATE. A renderer that stops streaming delivers its
 * cached end again at the next run (renbase.cpp StopStreaming clears
 * m_bEOSDelivered); Stop forgets the end ("Stopping a renderer resets any
 * end-of-stream state that was cached", Microsoft Learn EC_COMPLETE; renbase
 * ResetEndOfStream). A running graph delivers a cached EC_COMPLETE now. */
static void state_end(struct graph *g,uint32_t state){
  EnterCriticalSection(&g->event_guard);
  g->changing--;g->state=state;
  if(state!=2)g->delivered=0;
  if(!state)g->eos=0;
  if(state==2)ResetEvent(g->halted);else SetEvent(g->halted);
  stream_deliver(g);
  LeaveCriticalSection(&g->event_guard);
}
/* MM_MCINOTIFY on the notification window. MCI posts exactly one
 * notification (successful, superseded, aborted or failure) for each PLAY
 * sent with MCI_NOTIFY, in order; only the live PLAY's notification ends the
 * stream: a Stop, Seek, Play or Close of the graph made it not live first. */
static void notified(struct graph *g,uint32_t status){
  EnterCriticalSection(&g->event_guard);
  if(++g->received==g->live){
    g->live=0;
    if(status==MCI_NOTIFY_SUCCESSFUL)stream_end(g,EC_COMPLETE,0);
    else if(status==MCI_NOTIFY_ABORTED)stream_end(g,EC_USERABORT,0);
    else if(status==MCI_NOTIFY_FAILURE)stream_end(g,EC_ERRORABORT,HR_FAIL);
  }
  LeaveCriticalSection(&g->event_guard);
}
/* fx-gtad3d round 5: the end of a clip reaches the graph through a thread of
 * its own that owns only a message-only window (HWND_MESSAGE: no input, no
 * broadcasts) and never sends a message, so it does not depend on the
 * worker's message queue. The worker owns the video window; it can sit in a
 * synchronous send to the application's thread (DefWindowProc forwards
 * WM_SETCURSOR to the parent on every mouse message, WM_PARENTNOTIFY on a
 * click), and an application waiting in WaitForCompletion or GetEvent
 * answers nothing ("threads cannot process any messages while waiting in
 * GetEvent", Microsoft Learn IMediaEvent::GetEvent). On Windows the end of
 * stream comes from the streaming thread, not the renderer's window thread. */
static uint32_t W32API notifier(void *context){
  struct graph *g=context;
  uintptr_t window=CreateWindowExA(0,"STATIC",0,0,0,0,0,0,WINDOW_MESSAGE_ONLY,0,0,0);
  g->notify_target=window;SetEvent(g->response);
  if(!window)return 0;
  for(;;){
    HANDLE quit=g->notifier_quit;
    uint32_t r=MsgWaitForMultipleObjects(1,&quit,0,WAIT_INFINITE,QUEUE_POSTMESSAGE|QUEUE_SENDMESSAGE);
    if(r==WAIT_FAILED_CODE)r=WaitForSingleObject(quit,GRAPH_POLL_MS);
    struct graph_msg m;
    while(PeekMessageA(&m,0,0,0,1)){
      if(m.message==MM_MCINOTIFY && m.window==window){notified(g,(uint32_t)m.wp);continue;}
      DispatchMessageA(&m);
    }
    if(r==0)break;
  }
  DestroyWindow(window);
  return 0;
}
/* Before MCI closes the device (and destroys the video window on this
 * thread), the window stops being a child: no WM_PARENTNOTIFY is sent to the
 * owner's thread. Wine 10.0 dlls/quartz/window.c video_window_cleanup: "clear
 * the child style first. Just like Windows, we don't actually unparent the
 * window". The close aborts a pending notification, which is not live. */
static void close_device(struct graph *g){
  if(g->video){int32_t style=GetWindowLongA(g->video,STYLE_INDEX);if(style&STYLE_CHILD)SetWindowLongA(g->video,STYLE_INDEX,style&~STYLE_CHILD);}
  EnterCriticalSection(&g->event_guard);g->live=0;g->active=0;LeaveCriticalSection(&g->event_guard);
  if(g->device)mciSendCommandW(g->device,MCI_CLOSE,0,0);
  g->video=0;
}
static void pump(void){
  struct graph_msg message;
  while(PeekMessageA(&message,0,0,0,1)){TranslateMessage(&message);DispatchMessageA(&message);}
}
/* fx-gtad3d round 4: the worker owns the video window, so it waits for its
 * requests and its window's input together (MsgWaitForMultipleObjects
 * QS_ALLINPUT): a click is retrieved when it arrives, not after a 10 ms
 * request poll and an MCI status query that waits for the MCI service
 * thread's frame decoding. Round 5: every PLAY reports its end through
 * MCI_NOTIFY to the notification thread's window; only a graph without that
 * thread polls MCI_STATUS. */
static uint32_t W32API worker(void *context){
  struct graph *g=context;
  SetEvent(g->response); /* running: create() returns */
  for(;;){
    HANDLE request=g->request;
    int poll=g->active && !g->notify_target;
    uint32_t r=MsgWaitForMultipleObjects(1,&request,0,poll?GRAPH_POLL_MS:WAIT_INFINITE,QUEUE_ALLINPUT);
    if(r==WAIT_FAILED_CODE)r=WaitForSingleObject(request,GRAPH_POLL_MS);
    if(r==0){
      uint32_t msg=g->message;
      if(!msg){close_device(g);SetEvent(g->response);break;}
      if(msg==MCI_OPEN){
        close_device(g);
        EnterCriticalSection(&g->event_guard);
        g->device=0;g->has_video=0;g->active=0;g->state=0;g->eos=g->delivered=0;SetEvent(g->halted);
        g->event_head=g->event_count=0;ResetEvent(g->complete);
        LeaveCriticalSection(&g->event_guard);
        g->result=mciSendCommandW(0,msg,g->flags,g->params)&65535;
        if(!g->result){g->device=((struct mci_open *)g->params)->device;struct mci_set f={.time_format=0};g->result=mciSendCommandW(g->device,MCI_SET,MCI_SET_TIME_FORMAT,&f)&65535;
          if(!g->result){struct mci_caps caps={.item=MCI_GETDEVCAPS_HAS_VIDEO};
            if(!(mciSendCommandW(g->device,MCI_GETDEVCAPS,MCI_GETDEVCAPS_ITEM,&caps)&65535))g->has_video=!!caps.value;}
          if(!g->result && g->has_video){struct mci_status s={.item=MCI_DGV_STATUS_HWND};
            if(!(mciSendCommandW(g->device,MCI_STATUS,MCI_STATUS_ITEM,&s)&65535))g->video=s.value;}}
      }else{
        uint32_t flags=g->flags,seq=0,saved_live=0,saved_active=0,saved_eos=0,saved_delivered=0;uintptr_t target=g->notify_target;
        /* A Play, Stop or Seek of the graph makes the previous PLAY's end not
         * live and flushes the cached end (Wine 10.0 strmbase renderer.c
         * sink_end_flush clears eos); a PLAY is active from its request, so
         * an end notified before the command returns is not lost. */
        if(msg==MCI_PLAY || msg==MCI_STOP || msg==MCI_SEEK){
          EnterCriticalSection(&g->event_guard);
          saved_live=g->live;saved_active=g->active;saved_eos=g->eos;saved_delivered=g->delivered;
          g->live=0;g->eos=g->delivered=0;g->active=msg==MCI_PLAY;
          if(msg==MCI_PLAY && target)g->live=seq=++g->issued;
          LeaveCriticalSection(&g->event_guard);
          if(seq){flags|=MCI_NOTIFY;((struct mci_play *)g->params)->callback=target;}
        }
        g->result=g->device?(mciSendCommandW(g->device,msg,flags,g->params)&65535):1;
        /* A failed PLAY posts no notification (winmm mci.c notifies only a
         * command that succeeded). */
        if(msg==MCI_PLAY && g->result){
          EnterCriticalSection(&g->event_guard);
          if(seq){g->issued--;if(g->live==seq)g->live=0;}
          g->active=0;
          LeaveCriticalSection(&g->event_guard);
        }
        /* fx-gtad3d round 6: a refused Stop or Seek changed nothing in MCI
         * (mciavi checks the command before it halts playback), so the
         * running PLAY's end stays live and the cached end stays. If that
         * PLAY's notification arrived while its end was not live, the clip
         * ended during the command: the stream ends now. */
        else if((msg==MCI_STOP || msg==MCI_SEEK) && g->result){
          EnterCriticalSection(&g->event_guard);
          if(!g->live && !g->active && !g->eos){
            g->eos=saved_eos;g->delivered=saved_delivered;
            if(saved_live && g->received>=saved_live){if(saved_active)stream_end(g,EC_COMPLETE,0);}
            else{g->live=saved_live;g->active=saved_active;}
          }
          LeaveCriticalSection(&g->event_guard);
        }
      }
      SetEvent(g->response);
    }
    pump();
    if(g->active && !g->notify_target){
      struct mci_status s={.item=MCI_STATUS_MODE};
      if(!(mciSendCommandW(g->device,MCI_STATUS,MCI_STATUS_ITEM,&s)&65535) && (s.value&65535)==MCI_MODE_STOP){
        EnterCriticalSection(&g->event_guard);if(g->active)stream_end(g,EC_COMPLETE,0);LeaveCriticalSection(&g->event_guard);}
    }
  }
  return 0;
}
/* End the graph's threads: the worker closes the device and returns; the
 * notification thread destroys its window. Waits keep answering sent
 * messages (wait_dispatching). */
static void graph_end(struct graph *g){
  EnterCriticalSection(&g->guard);
  if(!g->dead){
    g->sender=GetCurrentThreadId();g->message=0;g->flags=0;g->params=0;
    ResetEvent(g->response);SetEvent(g->request);
    HANDLE waits[2]={g->response,g->thread};wait_dispatching(2,waits);
    g->sender=0;g->dead=1;
  }
  LeaveCriticalSection(&g->guard);
  HANDLE thread=g->thread;wait_dispatching(1,&thread);
  if(g->notifier){SetEvent(g->notifier_quit);HANDLE notifier=g->notifier;wait_dispatching(1,&notifier);}
}
/* The fields are cleared: after a nested final Release (send) the outer
 * method still sets or resets the graph's events, and a closed handle's
 * value can name another object by then. */
static void graph_close_handles(struct graph *g){
  CloseHandle(g->thread);if(g->notifier)CloseHandle(g->notifier);
  CloseHandle(g->request);CloseHandle(g->response);CloseHandle(g->complete);CloseHandle(g->halted);CloseHandle(g->notifier_quit);
  g->thread=g->notifier=g->request=g->response=g->complete=g->halted=g->notifier_quit=0;
}
static uint32_t W32API release(void *p){
  struct graph *g=owner(p);uint32_t n=__atomic_sub_fetch(&g->refs,1,__ATOMIC_ACQ_REL);if(n)return n;
  /* fx-gtad3d round 5: the final Release inside a message the worker sent
   * this thread while it serves this thread's request (send waits) cannot
   * end the worker now: the outer send() ends the threads once the request
   * is answered. The object is not freed: the outer method still uses it
   * (on Windows that method would run on a freed object). */
  if(g->sender==GetCurrentThreadId()){g->doomed=1;return 0;}
  graph_end(g);graph_close_handles(g);
  DeleteCriticalSection(&g->guard);DeleteCriticalSection(&g->event_guard);DeleteCriticalSection(&g->audio_guard);
  HeapFree(GetProcessHeap(),0,g);__atomic_sub_fetch(&objects,1,__ATOMIC_RELAXED);return 0;
}
static int32_t W32API query(void *p,const void *iid,void **out){
  if(!out)return HR_PTR;*out=0;struct graph *g=owner(p);
  if(same(iid,&unknown) || same(iid,&graph_id) || same(iid,&filter_id))*out=&g->builder;
  else if(same(iid,&control_id))*out=&g->control;
  else if(same(iid,&seeking_id))*out=&g->seeking;
  else if(same(iid,&event_id) || same(iid,&event_ex_id))*out=&g->event;
  else if(same(iid,&window_id))*out=&g->window;
  else if(same(iid,&audio_id))*out=&g->audio;
  else if(same(iid,&basic_video_id))*out=&g->basic_video;
  else if(same(iid,&position_id))*out=&g->position;
  else if(same(iid,&dispatch_id))*out=(p==&g->builder || p==&g->seeking)?(void *)&g->control:p;
  else return HR_NOINTERFACE;
  addref(*out);return 0;
}
static int32_t W32API type_count(void *p,uint32_t *out){(void)p;if(!out)return HR_PTR;*out=0;return 0;}
static int32_t W32API type_info(void *p,uint32_t a,uint32_t b,void **out){(void)p;(void)a;(void)b;if(out)*out=0;return HR_NOTIMPL;}
static int32_t W32API ids(void *p,void *a,void *b,uint32_t c,uint32_t d,void *e){(void)p;(void)a;(void)b;(void)c;(void)d;(void)e;return HR_NOTIMPL;}
static int32_t W32API invoke(void *p,int32_t a,void *b,uint32_t c,uint16_t d,void *e,void *f,void *g,void *h){(void)p;(void)a;(void)b;(void)c;(void)d;(void)e;(void)f;(void)g;(void)h;return HR_NOTIMPL;}
static int32_t W32API unsupported0(void *p){(void)p;return HR_NOTIMPL;}
static int32_t W32API unsupported1(void *p,void *a){(void)p;(void)a;return HR_NOTIMPL;}
static int32_t W32API unsupported2(void *p,void *a,void *b){(void)p;(void)a;(void)b;return HR_NOTIMPL;}
static int32_t W32API unsupported3(void *p,void *a,void *b,void *c){(void)p;(void)a;(void)b;(void)c;return HR_NOTIMPL;}
static int32_t status(struct graph *g,uint32_t item,uint32_t *value){struct mci_status s={.item=item};int32_t hr=send(g,MCI_STATUS,MCI_STATUS_ITEM,&s);if(!hr)*value=(uint32_t)s.value;return hr;}
static int32_t W32API render(void *p,const WCHAR *file,const WCHAR *playlist){
  if(!file || playlist)return HR_BAD;struct graph *g=owner(p);struct mci_open o={.element=(uintptr_t)file};
  int32_t hr=send(g,MCI_OPEN,MCI_OPEN_ELEMENT,&o);if(hr)return hr;
  uint32_t length=0;hr=status(g,MCI_STATUS_LENGTH,&length);g->end=length;return hr;
}
static int32_t W32API render_control(void *p,const WCHAR *file){return render(p,file,0);}
static int32_t play_graph(struct graph *g){
  uint32_t length=0;int32_t hr=status(g,MCI_STATUS_LENGTH,&length);if(hr)return hr;
  /* MCI defaults to media end. A selected exclusive stop uses the preceding
   * millisecond; the video renderer maps that inclusive endpoint down. */
  struct mci_play play={.to=g->end?g->end-1:0};
  return send(g,MCI_PLAY,g->end<length?MCI_TO:0,&play);
}
/* fx-gtad3d round 5: IMediaControl as Microsoft Learn documents it.
 * Run: "If the graph is already running, the method returns S_OK but has no
 * effect"; it "does not seek to the beginning of the stream ... if you run
 * the graph, pause it, and then run it again, playback resumes from the
 * paused position"; "If you run the graph after it has reached the end of
 * the stream, nothing is rendered". A stopped graph plays from the current
 * position; a paused one resumes; a paused stream that already ended
 * renders nothing, and the transition delivers its cached EC_COMPLETE. */
static int32_t W32API run_graph(void *p){
  struct graph *g=owner(p);if(!g->device)return HR_NOTREADY;
  uint32_t from=g->state;if(from==2)return 0;
  state_begin(g,1);
  int32_t hr=0;
  if(from==1 && g->active)hr=send(g,MCI_RESUME,0,0);
  else if(from==0 || !g->eos)hr=play_graph(g);
  state_end(g,hr?from:2);return hr;
}
/* Pause cues a stopped graph at its current position (PLAY, then PAUSE) and
 * holds a running stream; a running stream that already ended only changes
 * state (no replay). If the cue's PAUSE fails, the started PLAY is stopped:
 * "If the method fails, it stops the graph before returning" (Microsoft
 * Learn IMediaControl::Pause). */
static int32_t W32API pause_graph(void *p){
  struct graph *g=owner(p);if(!g->device)return HR_NOTREADY;
  uint32_t from=g->state;if(from==1)return 0;
  state_begin(g,0);
  int32_t hr=0;
  if(from==0){hr=play_graph(g);if(!hr && (hr=send(g,MCI_PAUSE,0,0))!=0 && hr!=HR_WRONG_STATE)send(g,MCI_STOP,0,0);}
  else if(g->active)hr=send(g,MCI_PAUSE,0,0);
  state_end(g,hr?from:1);return hr;
}
static int32_t W32API stop_graph(void *p){
  struct graph *g=owner(p);if(!g->device)return 0;
  uint32_t from=g->state;state_begin(g,0);int32_t hr=send(g,MCI_STOP,0,0);state_end(g,hr?from:0);return hr;
}
static int32_t W32API state_graph(void *p,int32_t timeout,int32_t *out){(void)timeout;if(!out)return HR_PTR;*out=(int32_t)owner(p)->state;return 0;}
static int32_t W32API capability(void *p,uint32_t *out){(void)p;if(!out)return HR_PTR;*out=0x3f;return 0;}
static int32_t W32API check_capability(void *p,uint32_t *out){(void)p;if(!out)return HR_PTR;uint32_t old=*out;*out&=0x3f;return *out==old?0:*out?1:HR_FAIL;}
static int32_t W32API supported_format(void *p,const void *format){(void)p;return same(format,&media_time)?0:1;}
static int32_t W32API get_format(void *p,void *format){(void)p;if(!format)return HR_PTR;uint8_t *d=format;const uint8_t *s=(const void *)&media_time;for(unsigned i=0;i<16;i++)d[i]=s[i];return 0;}
static int32_t W32API set_format(void *p,const void *format){return supported_format(p,format)?HR_BAD:0;}
static int32_t W32API duration(void *p,int64_t *out){if(!out)return HR_PTR;uint32_t n=0;int32_t hr=status(owner(p),MCI_STATUS_LENGTH,&n);if(!hr)*out=(int64_t)n*10000;return hr;}
static int32_t W32API stop_position(void *p,int64_t *out){if(!out)return HR_PTR;*out=(int64_t)owner(p)->end*10000;return 0;}
static int32_t W32API current(void *p,int64_t *out){if(!out)return HR_PTR;uint32_t n=0;int32_t hr=status(owner(p),MCI_STATUS_POSITION,&n);if(!hr)*out=(int64_t)n*10000;return hr;}
static int32_t W32API convert_time(void *p,int64_t *out,const void *target,int64_t in,const void *source){(void)p;if(!out)return HR_PTR;if((target&&!same(target,&media_time)) || (source&&!same(source,&media_time)))return HR_BAD;*out=in;return 0;}
static int32_t W32API positions(void *p,int64_t *cur,uint32_t cf,int64_t *end,uint32_t ef){
  struct graph *g=owner(p);if((cf&~0x3bu) || (ef&~0x3bu) || (cf&3)==3 || ((cf&3)&&!cur) || ((ef&3)&&!end))return HR_BAD;
  int64_t pos=0,length=0;if(current(p,&pos) || duration(p,&length))return HR_NOTREADY;
  int64_t target=pos,stop=(int64_t)g->end*10000;
  if(cf&3)target=(cf&3)==1?*cur:pos+*cur;
  if(ef&3)stop=(ef&3)==1?*end:(ef&3)==3?target+*end:stop+*end;
  if(target<0 || target>length || stop<target || stop>length)return HR_BAD;
  /* fx-gtad3d round 5: a running graph keeps running across the seek and
   * plays from the new position, also after the end of its stream (a
   * seek-to-0 loop on EC_COMPLETE). Wine 10.0 filtergraph.c
   * MediaSeeking_SetPositions pauses a running graph, seeks and runs it
   * again (graph_start drops the queued EC_COMPLETE); here the graph stays
   * running and WaitForCompletion waiters stay. */
  uint32_t state=g->state;int32_t hr=0,at_end=0;
  if(state)state_begin(g,state==2);
  if(cf&3){struct mci_seek s={.to=time_ms(target)};hr=send(g,MCI_SEEK,MCI_TO,&s);
    /* fx-gtad3d round 6: the duration and any time inside the last frame
     * are valid positions (the range check above), but mciavi refuses a
     * seek there (MCIERR_OUTOFRANGE). On Windows the renderer shows the last
     * frame and its stream ends at once (a program that skips its movie
     * with SetPositions(duration) gets EC_COMPLETE). Seek to the last frame
     * instead; the stream has ended, nothing is played. */
    if(hr && target>0){struct mci_seek e={0};if(!send(g,MCI_SEEK,MCI_SEEK_TO_END,&e)){hr=0;at_end=1;}}}
  if(!hr && at_end){
    g->end=time_ms(stop);
    if(state){EnterCriticalSection(&g->event_guard);stream_end(g,EC_COMPLETE,0);LeaveCriticalSection(&g->event_guard);}
  }else if(!hr){g->end=time_ms(stop);if(state==2)hr=play_graph(g);else if(state==1){
    /* RESUME retains MCI's old TO bound. Reprogram it even when only the
     * stop changed, then restore pause at the existing current position. */
    hr=play_graph(g);if(!hr)hr=send(g,MCI_PAUSE,0,0);
  }}
  if(state)state_end(g,state);
  if(!hr && (cf&8))*cur=target;if(!hr && (ef&8))*end=stop;return hr;
}
static int32_t W32API get_positions(void *p,int64_t *a,int64_t *b){int32_t hr=current(p,a);return hr?hr:stop_position(p,b);}
static int32_t W32API available(void *p,int64_t *a,int64_t *b){if(!a || !b)return HR_PTR;*a=0;return duration(p,b);}
static int32_t W32API set_rate(void *p,double rate){(void)p;return rate==1.0?0:HR_NOTIMPL;}
static int32_t W32API get_rate(void *p,double *out){(void)p;if(!out)return HR_PTR;*out=1.0;return 0;}
static int32_t W32API preroll(void *p,int64_t *out){(void)p;if(!out)return HR_PTR;*out=0;return 0;}
static int32_t W32API event_handle(void *p,uintptr_t *out){if(!out)return HR_PTR;*out=(uintptr_t)owner(p)->complete;return 0;}
static int32_t W32API event_get(void *p,int32_t *code,intptr_t *a,intptr_t *b,int32_t timeout){
  if(!code || !a || !b)return HR_PTR;struct graph *g=owner(p);
  /* A plain wait: "threads cannot process any messages while waiting in
   * GetEvent" (Microsoft Learn IMediaEvent::GetEvent). With no event left
   * the handle is reset (Wine's test_events: "GetEvent() resets the event
   * object if there are no events available"). */
  if(WaitForSingleObject(g->complete,(uint32_t)timeout)!=0)return HR_ABORT;
  EnterCriticalSection(&g->event_guard);int got=event_pop(g,code,a);if(!got)ResetEvent(g->complete);LeaveCriticalSection(&g->event_guard);
  if(!got)return HR_ABORT;*b=0;return 0;
}
/* IMediaEvent::WaitForCompletion (Microsoft Learn): "The filter graph must
 * be running or the method fails" (VFW_E_WRONG_STATE); it returns the
 * EC_COMPLETE, EC_ERRORABORT or EC_USERABORT that ends the wait, "During the
 * wait, the method discards all other event notifications", E_ABORT when the
 * time-out expires, and "When the method returns, the filter graph is still
 * running". A Stop or Pause on another thread releases the waiter
 * (VFW_E_WRONG_STATE); a seek does not (round 5: the graph keeps running). */
static int32_t W32API event_wait(void *p,int32_t timeout,int32_t *code){
  if(!code)return HR_PTR;*code=0;struct graph *g=owner(p);uint32_t start=GetTickCount();
  for(;;){
    int32_t c;intptr_t param;
    EnterCriticalSection(&g->event_guard);
    if(g->state!=2){LeaveCriticalSection(&g->event_guard);return HR_WRONG_STATE;}
    while(event_pop(g,&c,&param))if(c==EC_COMPLETE || c==EC_USERABORT || c==EC_ERRORABORT){LeaveCriticalSection(&g->event_guard);*code=c;return 0;}
    /* fx-gtad3d round 6: a stream that already completed in this run ends
     * the wait at once, also when its EC_COMPLETE was taken before (Wine
     * 10.0 filtergraph.c MediaEvent_WaitForCompletion waits on the graph's
     * completion event, which stays set once EC_COMPLETE arrived). Here a
     * new run or a seek clears the completed state (review r3). */
    if(g->eos==EC_COMPLETE && g->delivered){LeaveCriticalSection(&g->event_guard);*code=EC_COMPLETE;return 0;}
    LeaveCriticalSection(&g->event_guard);
    uint32_t left=WAIT_INFINITE;
    if(timeout!=-1){uint32_t spent=GetTickCount()-start;if(spent>=(uint32_t)timeout)return HR_ABORT;left=(uint32_t)timeout-spent;}
    HANDLE h[2]={g->complete,g->halted};
    uint32_t r=WaitForMultipleObjects(2,h,0,left);
    if(r==WAIT_TIMEOUT_CODE)return HR_ABORT;
    if(r>1)return HR_FAIL;
  }
}
/* CancelDefaultHandling(EC_COMPLETE) is recorded; the graph's single
 * renderer gives one EC_COMPLETE either way (stream_deliver). */
static int32_t W32API event_cancel(void *p,int32_t code){if(code!=1)return HR_BAD;owner(p)->event_cancelled=1;return 0;}
static int32_t W32API event_restore(void *p,int32_t code){if(code!=1)return HR_BAD;owner(p)->event_cancelled=0;return 0;}
static int32_t W32API event_free(void *p,int32_t code,intptr_t a,intptr_t b){(void)p;(void)code;(void)a;(void)b;return 0;}
static int32_t W32API event_notify(void *p,uintptr_t window,int32_t message,intptr_t data){struct graph *g=owner(p);g->notify_window=window;g->notify_message=(uint32_t)message;g->notify_data=(uintptr_t)data;return 0;}
static int32_t W32API event_flags(void *p,int32_t flags){if(flags&~1)return HR_BAD;owner(p)->notify_flags=(uint32_t)flags;return 0;}
static int32_t W32API event_getflags(void *p,int32_t *flags){if(!flags)return HR_PTR;*flags=(int32_t)owner(p)->notify_flags;return 0;}
static uintptr_t video_window(struct graph *g){if(!g->has_video)return 0;struct mci_status s={.item=MCI_DGV_STATUS_HWND};return send(g,MCI_STATUS,MCI_STATUS_ITEM,&s)?0:s.value;}
/* IVideoWindow::put_Owner "changes the parent of the video window and sets
 * the WS_CHILD style" (Microsoft Learn); NULL makes it top-level again. Wine
 * 10.0 dlls/quartz/window.c BaseControlWindowImpl_put_Owner: the style first,
 * then SetParent. */
static int32_t W32API window_owner(void *p,uintptr_t parent){uintptr_t window=video_window(owner(p));if(!window)return owner(p)->has_video?HR_NOTREADY:HR_NOINTERFACE;
  int32_t style=GetWindowLongA(window,STYLE_INDEX);SetWindowLongA(window,STYLE_INDEX,parent?style|STYLE_CHILD:style&~STYLE_CHILD);SetParent(window,parent);return 0;}
static int32_t W32API window_visible(void *p,int32_t show){struct mci_window w={.show=show?5u:0u};return send(owner(p),MCI_WINDOW,MCI_DGV_WINDOW_STATE,&w);}
static int32_t W32API window_position(void *p,int32_t x,int32_t y,int32_t w,int32_t h){if(w<=0 || h<=0)return HR_BAD;uintptr_t window=video_window(owner(p));if(!window)return owner(p)->has_video?HR_NOTREADY:HR_NOINTERFACE;SetWindowPos(window,0,x,y,w,h,4);return 0;}
static int32_t W32API window_getposition(void *p,int32_t *x,int32_t *y,int32_t *w,int32_t *h){if(!x || !y || !w || !h)return HR_PTR;struct mci_put r={0};int32_t hr=send(owner(p),MCI_WHERE,MCI_DGV_WHERE_WINDOW,&r);if(!hr){*x=r.rect.left;*y=r.rect.top;*w=r.rect.right;*h=r.rect.bottom;}return hr;}
static int32_t W32API window_getvisible(void *p,int32_t *out){if(!out)return HR_PTR;uintptr_t w=video_window(owner(p));if(!w)return owner(p)->has_video?HR_NOTREADY:HR_NOINTERFACE;*out=IsWindowVisible(w)?-1:0;return 0;}
static int32_t W32API window_getowner(void *p,uintptr_t *out){if(!out)return HR_PTR;uintptr_t w=video_window(owner(p));if(!w)return owner(p)->has_video?HR_NOTREADY:HR_NOINTERFACE;*out=GetParent(w);return 0;}
/* fx-d3d89 round 4: IVideoWindow::put_MessageDrain/get_MessageDrain (slots
 * 31/32, control.idl). The drain belongs to the video window, as in Wine 10.0
 * quartz (dlls/quartz/window.c: put stores hwndDrain, the window procedure
 * posts the input messages to it, get returns it): quartz stores it as the
 * window's MCI_CIUKI_DRAIN_PROP and mciavi32's window procedure forwards
 * (mciavi.c avi_drain). NULL stops the forwarding. Without a connected video
 * renderer the graph returns VFW_E_NOT_CONNECTED (HR_NOTREADY), as Wine, and
 * without a video stream E_NOINTERFACE, as the other IVideoWindow methods. */
static int32_t W32API window_drain(void *p,intptr_t drain){uintptr_t w=video_window(owner(p));if(!w)return owner(p)->has_video?HR_NOTREADY:HR_NOINTERFACE;
  if(!drain){RemovePropA(w,MCI_CIUKI_DRAIN_PROP);return 0;}return SetPropA(w,MCI_CIUKI_DRAIN_PROP,(void *)drain)?0:(int32_t)0x8007000eu;}
static int32_t W32API window_getdrain(void *p,intptr_t *out){if(!out)return HR_PTR;uintptr_t w=video_window(owner(p));if(!w)return owner(p)->has_video?HR_NOTREADY:HR_NOINTERFACE;*out=(intptr_t)GetPropA(w,MCI_CIUKI_DRAIN_PROP);return 0;}
static int32_t window_style(void *p,int which,int32_t value){uintptr_t w=video_window(owner(p));if(!w)return owner(p)->has_video?HR_NOTREADY:HR_NOINTERFACE;SetWindowLongA(w,which,value);return 0;}
static int32_t window_getstyle(void *p,int which,int32_t *out){if(!out)return HR_PTR;uintptr_t w=video_window(owner(p));if(!w)return owner(p)->has_video?HR_NOTREADY:HR_NOINTERFACE;*out=GetWindowLongA(w,which);return 0;}
static int32_t W32API window_putstyle(void *p,int32_t value){return window_style(p,-16,value);}
static int32_t W32API window_getstyle0(void *p,int32_t *out){return window_getstyle(p,-16,out);}
static int32_t W32API window_putstyleex(void *p,int32_t value){return window_style(p,-20,value);}
static int32_t W32API window_getstyleex(void *p,int32_t *out){return window_getstyle(p,-20,out);}
static int32_t W32API window_autoshow(void *p,int32_t value){if(!owner(p)->has_video)return HR_NOINTERFACE;owner(p)->auto_show=!!value;return window_visible(p,value);}
static int32_t W32API window_getautoshow(void *p,int32_t *out){if(!out)return HR_PTR;if(!owner(p)->has_video)return HR_NOINTERFACE;*out=owner(p)->auto_show?-1:0;return 0;}
static int32_t W32API window_caption(void *p,const WCHAR *caption){if(!caption)return HR_PTR;struct mci_window w={.text=(uintptr_t)caption};return send(owner(p),MCI_WINDOW,MCI_DGV_WINDOW_TEXT,&w);}
static int32_t video_rect(void *p,int destination,int maximum,struct mci_rect *rect){struct mci_put r={0};int32_t hr=send(owner(p),MCI_WHERE,(destination?MCI_DGV_WHERE_DESTINATION:MCI_DGV_WHERE_SOURCE)|(maximum?MCI_DGV_WHERE_MAX:0),&r);if(!hr)*rect=r.rect;return hr;}
static int32_t video_putrect(void *p,int destination,int32_t x,int32_t y,int32_t w,int32_t h){if(x<0 || y<0 || w<=0 || h<=0)return HR_BAD;struct mci_put r={.rect={x,y,w,h}};return send(owner(p),MCI_PUT,MCI_DGV_RECT|(destination?MCI_DGV_PUT_DESTINATION:MCI_DGV_PUT_SOURCE),&r);}
static int32_t W32API video_source(void *p,int32_t x,int32_t y,int32_t w,int32_t h){return video_putrect(p,0,x,y,w,h);}
static int32_t W32API video_dest(void *p,int32_t x,int32_t y,int32_t w,int32_t h){return video_putrect(p,1,x,y,w,h);}
static int32_t video_getrect(void *p,int dest,int32_t *x,int32_t *y,int32_t *w,int32_t *h){if(!x || !y || !w || !h)return HR_PTR;struct mci_rect r;int32_t hr=video_rect(p,dest,0,&r);if(!hr){*x=r.left;*y=r.top;*w=r.right;*h=r.bottom;}return hr;}
static int32_t W32API video_getsource(void *p,int32_t *x,int32_t *y,int32_t *w,int32_t *h){return video_getrect(p,0,x,y,w,h);}
static int32_t W32API video_getdest(void *p,int32_t *x,int32_t *y,int32_t *w,int32_t *h){return video_getrect(p,1,x,y,w,h);}
static int32_t W32API video_defaultsource(void *p){struct mci_put r={0};return send(owner(p),MCI_PUT,MCI_DGV_PUT_SOURCE,&r);}
static int32_t W32API video_defaultdest(void *p){struct mci_put r={0};return send(owner(p),MCI_PUT,MCI_DGV_PUT_DESTINATION,&r);}
static int32_t W32API video_size(void *p,int32_t *w,int32_t *h){if(!w || !h)return HR_PTR;struct mci_rect r;int32_t hr=video_rect(p,0,1,&r);if(!hr){*w=r.right;*h=r.bottom;}return hr;}
static int32_t W32API video_width(void *p,int32_t *out){int32_t other;return video_size(p,out,&other);}
static int32_t W32API video_height(void *p,int32_t *out){int32_t other;return video_size(p,&other,out);}
static int32_t W32API video_frame_time(void *p,double *out){if(!out)return HR_PTR;uint32_t fps=0;int32_t hr=status(owner(p),MCI_DGV_STATUS_FRAME_RATE,&fps);if(!hr && fps)*out=1000.0/fps;return hr?hr:fps?0:HR_FAIL;}
static int32_t video_rect_property(void *p,int dest,unsigned field,int32_t value,int32_t *out){struct mci_rect r;int32_t hr=video_rect(p,dest,0,&r);if(hr)return hr;int32_t *a=&r.left;if(out){*out=a[field];return 0;}a[field]=value;return video_putrect(p,dest,r.left,r.top,r.right,r.bottom);}
static int32_t W32API video_put_source_left(void *p,int32_t v){return video_rect_property(p,0,0,v,0);}
static int32_t W32API video_get_source_left(void *p,int32_t *v){if(!v)return HR_PTR;return video_rect_property(p,0,0,0,v);}
static int32_t W32API video_put_source_width(void *p,int32_t v){return video_rect_property(p,0,2,v,0);}
static int32_t W32API video_get_source_width(void *p,int32_t *v){if(!v)return HR_PTR;return video_rect_property(p,0,2,0,v);}
static int32_t W32API video_put_source_top(void *p,int32_t v){return video_rect_property(p,0,1,v,0);}
static int32_t W32API video_get_source_top(void *p,int32_t *v){if(!v)return HR_PTR;return video_rect_property(p,0,1,0,v);}
static int32_t W32API video_put_source_height(void *p,int32_t v){return video_rect_property(p,0,3,v,0);}
static int32_t W32API video_get_source_height(void *p,int32_t *v){if(!v)return HR_PTR;return video_rect_property(p,0,3,0,v);}
static int32_t W32API video_put_dest_left(void *p,int32_t v){return video_rect_property(p,1,0,v,0);}
static int32_t W32API video_get_dest_left(void *p,int32_t *v){if(!v)return HR_PTR;return video_rect_property(p,1,0,0,v);}
static int32_t W32API video_put_dest_width(void *p,int32_t v){return video_rect_property(p,1,2,v,0);}
static int32_t W32API video_get_dest_width(void *p,int32_t *v){if(!v)return HR_PTR;return video_rect_property(p,1,2,0,v);}
static int32_t W32API video_put_dest_top(void *p,int32_t v){return video_rect_property(p,1,1,v,0);}
static int32_t W32API video_get_dest_top(void *p,int32_t *v){if(!v)return HR_PTR;return video_rect_property(p,1,1,0,v);}
static int32_t W32API video_put_dest_height(void *p,int32_t v){return video_rect_property(p,1,3,v,0);}
static int32_t W32API video_get_dest_height(void *p,int32_t *v){if(!v)return HR_PTR;return video_rect_property(p,1,3,0,v);}
static int32_t W32API video_palette(void *p,int32_t start,int32_t count,int32_t *got,int32_t *colors){(void)start;(void)count;(void)colors;if(got)*got=0;if(!owner(p)->has_video)return HR_NOINTERFACE;return (int32_t)0x8004021au;}
static int32_t video_isdefault(void *p,int dest){struct mci_rect a,b;int32_t hr=video_rect(p,dest,0,&a);if(hr)return hr;hr=video_rect(p,dest,1,&b);return hr?hr:(a.left==b.left && a.top==b.top && a.right==b.right && a.bottom==b.bottom)?0:1;}
static int32_t W32API video_isdefaultsource(void *p){return video_isdefault(p,0);}
static int32_t W32API video_isdefaultdest(void *p){return video_isdefault(p,1);}
static int32_t W32API position_duration(void *p,double *out){if(!out)return HR_PTR;int64_t t=0;int32_t hr=duration(p,&t);if(!hr)*out=(double)t/10000000.0;return hr;}
static int32_t W32API position_current(void *p,double *out){if(!out)return HR_PTR;int64_t t=0;int32_t hr=current(p,&t);if(!hr)*out=(double)t/10000000.0;return hr;}
static int32_t W32API position_stop(void *p,double *out){if(!out)return HR_PTR;*out=(double)owner(p)->end/1000.0;return 0;}
static int32_t W32API position_putcurrent(void *p,double value){if(!(value>=0.0 && value<=2147483.0))return HR_BAD;int64_t t=(int64_t)(uint32_t)(value*1000.0)*10000;return positions(p,&t,1,0,0);}
static int32_t W32API position_putstop(void *p,double value){if(!(value>=0.0 && value<=2147483.0))return HR_BAD;int64_t t=(int64_t)(uint32_t)(value*1000.0)*10000;return positions(p,0,0,&t,1);}
static int32_t W32API position_preroll(void *p,double *out){(void)p;if(!out)return HR_PTR;*out=0.0;return 0;}
static int32_t W32API position_putpreroll(void *p,double value){(void)p;return value==0.0?0:HR_NOTIMPL;}
static int32_t W32API position_canseek(void *p,int32_t *out){(void)p;if(!out)return HR_PTR;*out=-1;return 0;}
static uint32_t audio_factor(int32_t attenuation){
  if(attenuation>=10000)return 0;double amplitude=1.0,base=0.9988493699365052;
  for(uint32_t n=(uint32_t)attenuation;n;n>>=1){if(n&1)amplitude*=base;base*=base;}
  return (uint32_t)(amplitude*1000.0+0.5);
}
static int32_t audio_apply(struct graph *g,int32_t volume,int32_t balance){
  struct mci_setaudio left={.item=MCI_DGV_SETAUDIO_VOLUME,.value=audio_factor(-volume+(balance>0?balance:0))};
  struct mci_setaudio right={.item=MCI_DGV_SETAUDIO_VOLUME,.value=audio_factor(-volume+(balance<0?-balance:0))};
  uint32_t flags=MCI_DGV_SETAUDIO_ITEM|MCI_DGV_SETAUDIO_VALUE|MCI_DGV_SETAUDIO_OUTPUT;
  int32_t hr=send(g,MCI_SETAUDIO,flags|MCI_DGV_SETAUDIO_LEFT,&left);
  if(!hr)hr=send(g,MCI_SETAUDIO,flags|MCI_DGV_SETAUDIO_RIGHT,&right);
  return hr;
}
static int32_t W32API audio_volume(void *p,int32_t value){
  if(value< -10000 || value>0)return HR_BAD;struct graph *g=owner(p);
  EnterCriticalSection(&g->audio_guard);int32_t hr=audio_apply(g,value,g->balance);if(!hr)g->volume=value;LeaveCriticalSection(&g->audio_guard);return hr;
}
static int32_t W32API audio_getvolume(void *p,int32_t *value){if(!value)return HR_PTR;*value=owner(p)->volume;return 0;}
static int32_t W32API audio_balance(void *p,int32_t value){
  if(value< -10000 || value>10000)return HR_BAD;struct graph *g=owner(p);
  EnterCriticalSection(&g->audio_guard);int32_t hr=audio_apply(g,g->volume,value);if(!hr)g->balance=value;LeaveCriticalSection(&g->audio_guard);return hr;
}
static int32_t W32API audio_getbalance(void *p,int32_t *value){if(!value)return HR_PTR;*value=owner(p)->balance;return 0;}
static int32_t W32API video_unsupported1(void *p,void *a){(void)a;return owner(p)->has_video?HR_NOTIMPL:HR_NOINTERFACE;}
static int32_t W32API video_unsupported2(void *p,void *a,void *b){(void)a;(void)b;return owner(p)->has_video?HR_NOTIMPL:HR_NOINTERFACE;}
static int32_t W32API video_unsupported4(void *p,void *a,void *b,void *c,void *d){(void)a;(void)b;(void)c;(void)d;return owner(p)->has_video?HR_NOTIMPL:HR_NOINTERFACE;}
#define DISPATCH query,addref,release,type_count,type_info,ids,invoke
static const void *const builder_vtable[]={query,addref,release,unsupported2,unsupported1,unsupported1,unsupported2,unsupported3,unsupported1,unsupported1,unsupported0,unsupported2,unsupported1,render,unsupported3,unsupported1,unsupported0,unsupported0};
static const void *const control_vtable[]={DISPATCH,run_graph,pause_graph,stop_graph,state_graph,render_control,unsupported2,unsupported1,unsupported1,stop_graph};
static const void *const seeking_vtable[]={query,addref,release,capability,check_capability,supported_format,get_format,get_format,supported_format,set_format,duration,stop_position,current,convert_time,positions,get_positions,available,set_rate,get_rate,preroll};
static const void *const basic_video_vtable[]={DISPATCH,video_frame_time,video_unsupported1,video_unsupported1,video_width,video_height,video_put_source_left,video_get_source_left,video_put_source_width,video_get_source_width,video_put_source_top,video_get_source_top,video_put_source_height,video_get_source_height,video_put_dest_left,video_get_dest_left,video_put_dest_width,video_get_dest_width,video_put_dest_top,video_get_dest_top,video_put_dest_height,video_get_dest_height,video_source,video_getsource,video_defaultsource,video_dest,video_getdest,video_defaultdest,video_size,video_palette,video_unsupported2,video_isdefaultsource,video_isdefaultdest};
static const void *const position_vtable[]={DISPATCH,position_duration,position_putcurrent,position_current,position_stop,position_putstop,position_preroll,position_putpreroll,set_rate,get_rate,position_canseek,position_canseek};
static const void *const audio_vtable[]={DISPATCH,audio_volume,audio_getvolume,audio_balance,audio_getbalance};
static const void *const event_vtable[]={DISPATCH,event_handle,event_get,event_wait,event_cancel,event_restore,event_free,event_notify,event_flags,event_getflags};
/* The positional accessors preserve the SDK's IVideoWindow vtable slots. */
static const void *const window_vtable[]={
 query /* 0 */,
 addref /* 1 */,
 release /* 2 */,
 type_count /* 3 */,
 type_info /* 4 */,
 ids /* 5 */,
 invoke /* 6 */,
 window_caption /* 7 */,
 video_unsupported1 /* 8 */,
 window_putstyle /* 9 */,
 window_getstyle0 /* 10 */,
 window_putstyleex /* 11 */,
 window_getstyleex /* 12 */,
 window_autoshow /* 13 */,
 window_getautoshow /* 14 */,
 video_unsupported1 /* 15 */,
 video_unsupported1 /* 16 */,
 video_unsupported1 /* 17 */,
 video_unsupported1 /* 18 */,
 window_visible /* 19 */,
 window_getvisible /* 20 */,
 video_unsupported1 /* 21 */,
 video_unsupported1 /* 22 */,
 video_unsupported1 /* 23 */,
 video_unsupported1 /* 24 */,
 video_unsupported1 /* 25 */,
 video_unsupported1 /* 26 */,
 video_unsupported1 /* 27 */,
 video_unsupported1 /* 28 */,
 window_owner /* 29 */,
 window_getowner /* 30 */,
 window_drain /* 31 put_MessageDrain */,
 window_getdrain /* 32 get_MessageDrain */,
 video_unsupported1 /* 33 */,
 video_unsupported1 /* 34 */,
 video_unsupported1 /* 35 */,
 video_unsupported1 /* 36 */,
 video_unsupported1 /* 37 */,
 video_unsupported4 /* 38 */,
 window_position /* 39 */,
 window_getposition /* 40 */,
 video_unsupported2 /* 41 */,
 video_unsupported2 /* 42 */,
 video_unsupported4 /* 43 */,
 video_unsupported1 /* 44 */,
 video_unsupported1 /* 45 */
};
static int32_t create(const void *iid,void **out){
  if(!out)return HR_PTR;*out=0;struct graph *g=HeapAlloc(GetProcessHeap(),8,sizeof(*g));if(!g)return (int32_t)0x8007000eu;
  g->refs=1;g->builder=(struct iface){builder_vtable,g};g->control=(struct iface){control_vtable,g};g->seeking=(struct iface){seeking_vtable,g};g->event=(struct iface){event_vtable,g};g->window=(struct iface){window_vtable,g};g->audio=(struct iface){audio_vtable,g};g->basic_video=(struct iface){basic_video_vtable,g};g->position=(struct iface){position_vtable,g};g->auto_show=1;
  InitializeCriticalSection(&g->guard);InitializeCriticalSection(&g->event_guard);InitializeCriticalSection(&g->audio_guard);g->request=CreateEventA(0,0,0,0);g->response=CreateEventA(0,0,0,0);g->complete=CreateEventA(0,1,0,0);g->halted=CreateEventA(0,1,1,0);g->notifier_quit=CreateEventA(0,1,0,0);
  if(g->request && g->response && g->complete && g->halted && g->notifier_quit)g->thread=CreateThread(0,0,worker,g,0,0);
  /* fx-gtad3d round 4: the object exists once its worker runs. A thread that
   * ends before (kernel32 ends a thread whose DLL thread attach failed)
   * fails the creation instead of a later RenderFile waiting for ever. */
  if(g->thread){HANDLE waits[2]={g->response,g->thread};
    if(wait_dispatching(2,waits)!=0){WaitForSingleObject(g->thread,WAIT_INFINITE);CloseHandle(g->thread);g->thread=0;}}
  if(!g->thread){if(g->request)CloseHandle(g->request);if(g->response)CloseHandle(g->response);if(g->complete)CloseHandle(g->complete);if(g->halted)CloseHandle(g->halted);if(g->notifier_quit)CloseHandle(g->notifier_quit);DeleteCriticalSection(&g->guard);DeleteCriticalSection(&g->event_guard);DeleteCriticalSection(&g->audio_guard);HeapFree(GetProcessHeap(),0,g);return HR_FAIL;}
  /* fx-gtad3d round 5: the notification thread reports the end of each
   * clip. If it cannot start or create its window, the worker polls MCI
   * instead (the graph still works, its clips' ends depend on the worker). */
  g->notifier=CreateThread(0,0,notifier,g,0,0);
  if(g->notifier){HANDLE waits[2]={g->response,g->notifier};wait_dispatching(2,waits);
    if(!g->notify_target){WaitForSingleObject(g->notifier,WAIT_INFINITE);CloseHandle(g->notifier);g->notifier=0;}}
  __atomic_add_fetch(&objects,1,__ATOMIC_RELAXED);int32_t hr=query(&g->builder,iid,out);release(&g->builder);return hr;
}
struct factory {const void *vtable;};
static int32_t W32API factory_query(void *p,const void *iid,void **out){if(!out)return HR_PTR;*out=0;if(!same(iid,&unknown)&&!same(iid,&factory_id))return HR_NOINTERFACE;*out=p;__atomic_add_fetch(&factory_refs,1,__ATOMIC_RELAXED);return 0;}
static uint32_t W32API factory_ref(void *p){(void)p;return __atomic_add_fetch(&factory_refs,1,__ATOMIC_RELAXED);}
static uint32_t W32API factory_release(void *p){(void)p;return __atomic_sub_fetch(&factory_refs,1,__ATOMIC_RELAXED);}
static int32_t W32API factory_create(void *p,void *outer,const void *iid,void **out){(void)p;if(outer){if(out)*out=0;return (int32_t)0x80040110u;}return create(iid,out);}
static int32_t W32API factory_lock(void *p,int lock){(void)p;if(lock)__atomic_add_fetch(&locks,1,__ATOMIC_RELAXED);else if(__atomic_load_n(&locks,__ATOMIC_RELAXED))__atomic_sub_fetch(&locks,1,__ATOMIC_RELAXED);return 0;}
static const void *const factory_vtable[]={factory_query,factory_ref,factory_release,factory_create,factory_lock};
static struct factory factory={factory_vtable};
int32_t W32API DllGetClassObject(const void *id,const void *iid,void **out){if(!out)return HR_PTR;*out=0;if(!same(id,&clsid))return (int32_t)0x80040111u;return factory_query(&factory,iid,out);}
int32_t W32API DllCanUnloadNow(void){return __atomic_load_n(&objects,__ATOMIC_RELAXED) || __atomic_load_n(&locks,__ATOMIC_RELAXED) || __atomic_load_n(&factory_refs,__ATOMIC_RELAXED)?1:0;}
