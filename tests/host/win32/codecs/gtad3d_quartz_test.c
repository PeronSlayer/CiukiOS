/* fx-gtad3d round 4 (item 4): GTA III's intro movies through the production
 * ActiveMovie graph (sdk/win32/audio/active_graph.c) on real host threads.
 *
 * The program's main thread holds a full-screen Direct3D 8 lease (modelled:
 * a frame is presented only while the lease is held) and plays Logo.mpg into
 * a child video window (re3/reVC src/skel/win/win.cpp PlayMovieInWindow, as
 * active_graph_test.c gta3_movie: put_Owner, put_WindowStyle(WS_CHILD...),
 * SetNotifyWindow(WM_USER+13), SetWindowPosition, put_MessageDrain, Run).
 * A click on the video window skips it: the window thread retrieves the
 * click, its drain posts it to the game window, the game closes the clip
 * (Stop, SetNotifyWindow(NULL), the releases) and plays GTAtitles.mpg, which
 * ends normally (MM_MCINOTIFY or the status poll, WM_USER+13, GetEvent
 * EC_COMPLETE). The main thread must then reach its next frames.
 *
 * USER is modelled with the Windows rules the graph depends on (Microsoft
 * Learn: SendMessage "If the specified window was created by a different
 * thread, the system switches to that thread and calls the appropriate
 * window procedure. Messages sent between threads are processed only when
 * the receiving thread executes message retrieval code"; WM_PARENTNOTIFY is
 * sent to the parent when a child window is destroyed and when a mouse
 * button is pressed over it; a thread waiting in WaitForSingleObject does not
 * process sent messages; MsgWaitForMultipleObjects wakes for QS_SENDMESSAGE
 * and posted input; SetWindowLong(GWL_STYLE) sends WM_STYLECHANGING and
 * WM_STYLECHANGED), as CiukiOS USER implements them (messages.c send,
 * input.c u32_mouse_notify, windows.c u32_parent_notify). MCI is modelled at
 * mciSendCommandW with mciavi32's window ownership (mciavi.c avi_open creates
 * the window on the opening thread, avi_close destroys it there, WM_CLOSE
 * halts the clip) and winmm's lock: every command and the service thread's
 * frame pass hold one MCI lock (mci.c mci_execute, mci_service_pass); a
 * PLAY with MCI_NOTIFY ends in one MM_MCINOTIFY to its callback window.
 *
 * Two defects of the round 3 graph fail here: the video window thread polls
 * MCI status every pass, so a click waits behind the service thread's frame
 * decoding (T23: click-delay queue_ms 2400-4700), and the final release
 * destroys the child video window on the worker, which sends WM_PARENTNOTIFY
 * to the game thread while that thread waits for the worker without
 * dispatching (a deadlock: the main thread never reaches its next frame).
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define _GNU_SOURCE
#include <w32/base.h>
#include "mci.h"
#include <pthread.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define FAIL(...) do{printf("gtad3d-quartz: CHECK " __VA_ARGS__);printf("\n");fflush(stdout);_exit(1);}while(0)
#define CHECK(c) do{if(!(c))FAIL("%s:%d %s",__FILE__,__LINE__,#c);}while(0)
static uint32_t now_ms(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return (uint32_t)((uint64_t)t.tv_sec*1000+(uint64_t)t.tv_nsec/1000000);}
static void sleep_ms(unsigned ms){struct timespec t={ms/1000,(long)(ms%1000)*1000000};nanosleep(&t,0);}

/* ---- one lock and one condition for every kernel32/USER object ---- */
static pthread_mutex_t big=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t changed=PTHREAD_COND_INITIALIZER;
static void wait_changed(uint32_t until){
  if(until==0xffffffffu){struct timespec t;clock_gettime(CLOCK_REALTIME,&t);t.tv_nsec+=20000000;if(t.tv_nsec>=1000000000){t.tv_sec++;t.tv_nsec-=1000000000;}pthread_cond_timedwait(&changed,&big,&t);return;}
  int32_t left=(int32_t)(until-now_ms());if(left<=0)return;if(left>20)left=20;
  struct timespec t;clock_gettime(CLOCK_REALTIME,&t);t.tv_nsec+=(long)left*1000000;if(t.tv_nsec>=1000000000){t.tv_sec++;t.tv_nsec-=1000000000;}
  pthread_cond_timedwait(&changed,&big,&t);
}

/* ---- threads ---- */
struct sent {struct sent *next;uintptr_t window;uint32_t message;uintptr_t wp;intptr_t lp;intptr_t result;int done;};
struct msg {uintptr_t window;uint32_t message;uintptr_t wp;intptr_t lp;uint32_t time;int32_t point[2];};
struct posted {struct msg m;int hardware;};
#define QUEUE 64
struct uthread {uint32_t id;const char *name;struct sent *sent;struct posted queue[QUEUE];unsigned head,count;char doing[96];};
static __thread struct uthread *self;
static struct uthread threads[16];static unsigned thread_count;
static struct uthread *register_thread(const char *name){
  pthread_mutex_lock(&big);CHECK(thread_count<16);struct uthread *t=&threads[thread_count++];t->id=thread_count;t->name=name;pthread_mutex_unlock(&big);
  self=t;return t;
}
static void doing(const char *what){if(self)snprintf(self->doing,sizeof(self->doing),"%s",what);}

/* ---- kernel32 ---- */
struct handle {int kind,manual,signaled,fail;pthread_t thread;uint32_t (*start)(void *);void *arg;const char *name;};
void *GetProcessHeap(void){return (void *)1;}
static unsigned allocated;
void *HeapAlloc(void *heap,uint32_t flags,uint32_t n){(void)heap;void *p=flags&8?calloc(1,n):malloc(n);if(p)__atomic_add_fetch(&allocated,1,__ATOMIC_RELAXED);return p;}
int HeapFree(void *heap,uint32_t flags,void *p){(void)heap;(void)flags;if(p)__atomic_sub_fetch(&allocated,1,__ATOMIC_RELAXED);free(p);return 1;}
void InitializeCriticalSection(void *p){RTL_CRITICAL_SECTION *c=p;pthread_mutex_t *m=malloc(sizeof(*m));CHECK(m);
  pthread_mutexattr_t a;pthread_mutexattr_init(&a);pthread_mutexattr_settype(&a,PTHREAD_MUTEX_RECURSIVE);pthread_mutex_init(m,&a);pthread_mutexattr_destroy(&a);c->DebugInfo=(void *)m;}
void EnterCriticalSection(void *p){pthread_mutex_lock((pthread_mutex_t *)((RTL_CRITICAL_SECTION *)p)->DebugInfo);}
void LeaveCriticalSection(void *p){pthread_mutex_unlock((pthread_mutex_t *)((RTL_CRITICAL_SECTION *)p)->DebugInfo);}
void DeleteCriticalSection(void *p){pthread_mutex_t *m=(void *)((RTL_CRITICAL_SECTION *)p)->DebugInfo;pthread_mutex_destroy(m);free(m);}
void *CreateEventA(void *s,int manual,int initial,const char *name){(void)s;(void)name;struct handle *h=calloc(1,sizeof(*h));CHECK(h);h->manual=manual;h->signaled=initial;return h;}
/* A null handle fails (ERROR_INVALID_HANDLE), as on Windows. */
int SetEvent(void *p){if(!p)return 0;pthread_mutex_lock(&big);((struct handle *)p)->signaled=1;pthread_cond_broadcast(&changed);pthread_mutex_unlock(&big);return 1;}
int ResetEvent(void *p){if(!p)return 0;pthread_mutex_lock(&big);((struct handle *)p)->signaled=0;pthread_mutex_unlock(&big);return 1;}
static int take(struct handle *h){if(!h->signaled)return 0;if(!h->kind && !h->manual)h->signaled=0;return 1;}
static uint32_t deadline(uint32_t timeout){return timeout==0xffffffffu?0xffffffffu:now_ms()+timeout;}
static int expired(uint32_t until){return until!=0xffffffffu && (int32_t)(now_ms()-until)>=0;}
/* A plain wait: sent messages are not processed (Windows). */
uint32_t WaitForSingleObject(void *p,uint32_t timeout){
  struct handle *h=p;uint32_t until=deadline(timeout);char was[96];if(self)memcpy(was,self->doing,sizeof(was));
  if(self && timeout)snprintf(self->doing,sizeof(self->doing),"WaitForSingleObject(%s,%s) [plain wait]",h->kind?"thread":"event",timeout==0xffffffffu?"INFINITE":"timed");
  pthread_mutex_lock(&big);uint32_t r;
  for(;;){if(take(h)){r=0;break;}if(expired(until) || !timeout){r=258;break;}wait_changed(until);}
  pthread_mutex_unlock(&big);if(self)memcpy(self->doing,was,sizeof(was));return r;
}
uint32_t WaitForMultipleObjects(uint32_t n,void *const *hs,int all,uint32_t timeout){
  CHECK(!all && n<=4);uint32_t until=deadline(timeout);pthread_mutex_lock(&big);uint32_t r;
  for(;;){r=258;for(uint32_t i=0;i<n;i++)if(take(hs[i])){r=i;break;}if(r!=258 || expired(until) || !timeout)break;wait_changed(until);}
  pthread_mutex_unlock(&big);return r;
}
/* CIUKI_GTAD3D_ATTACH_FAIL=1: the second graph's worker ends before its
 * routine, as kernel32 thread_entry ends a thread whose DLL thread attach
 * failed (ExitThread(1114)). */
static int attach_fail;static unsigned graph_workers;
static void *thread_start(void *p){struct handle *h=p;register_thread(h->name);if(!h->fail){h->start(h->arg);doing("exited");}else doing("exited (thread attach failed)");
  pthread_mutex_lock(&big);h->signaled=1;pthread_cond_broadcast(&changed);pthread_mutex_unlock(&big);return 0;}
/* The graph starts its worker first (round 4), then its notification
 * thread (round 5): threads are named by their routine. */
static uint32_t (*worker_routine)(void *);
void *CreateThread(void *s,uint32_t stack,uint32_t (*fn)(void *),void *arg,uint32_t flags,uint32_t *id){(void)s;(void)stack;(void)flags;(void)id;
  if(!worker_routine)worker_routine=fn;int worker=fn==worker_routine;
  struct handle *h=calloc(1,sizeof(*h));CHECK(h);h->kind=worker?1:2;h->start=fn;h->arg=arg;h->name=worker?"graph worker":"graph notifier";h->fail=worker && attach_fail && ++graph_workers==2;
  CHECK(!pthread_create(&h->thread,0,thread_start,h));return h;}
static unsigned threads_joined,notifiers_joined;
int CloseHandle(void *p){struct handle *h=p;if(h->kind){pthread_join(h->thread,0);if(h->kind==1)threads_joined++;else notifiers_joined++;}free(h);return 1;}
uint32_t GetTickCount(void){return now_ms();}
uint32_t GetCurrentThreadId(void){return self?self->id:0;}

/* ---- USER ---- */
#define WM_DESTROY 0x0002u
#define WM_CLOSE 0x0010u
#define WM_PARENTNOTIFY 0x0210u
#define WM_LBUTTONDOWN 0x0201u
#define WM_LBUTTONUP 0x0202u
#define WM_STYLECHANGING 0x007Cu
#define WM_STYLECHANGED 0x007Du
#define WM_WINDOWPOSCHANGING 0x0046u
#define WM_SETCURSOR 0x0020u
#define WM_MOUSEMOVE 0x0200u
#define HTCLIENT 1u
#define HWND_MESSAGE_ID ((uintptr_t)(intptr_t)-3)
#define WM_GRAPHNOTIFY (0x0400u+13)
#define WS_CHILD 0x40000000
#define WS_POPUP ((int32_t)0x80000000)
typedef intptr_t (*wndproc)(uintptr_t,uint32_t,uintptr_t,intptr_t);
struct window {uintptr_t h;struct uthread *owner;uintptr_t parent;int32_t style;int visible,alive;void *drain;wndproc proc;};
static struct window windows[16];static unsigned window_count;
static struct window *window_of(uintptr_t h){for(unsigned i=0;i<window_count;i++)if(windows[i].h==h && windows[i].alive)return &windows[i];return 0;}
static uintptr_t create_window(wndproc proc,int32_t style){
  pthread_mutex_lock(&big);CHECK(window_count<16);struct window *w=&windows[window_count++];
  *w=(struct window){.h=0x1000+window_count*0x10,.owner=self,.style=style,.alive=1,.proc=proc};uintptr_t h=w->h;pthread_mutex_unlock(&big);return h;
}
/* Deliver the messages other threads sent this thread (big held). */
static unsigned parent_notifies,parent_destroy_notifies;
static void deliver_sent(void){
  while(self->sent){struct sent *s=self->sent;self->sent=s->next;struct window *w=window_of(s->window);wndproc proc=w?w->proc:0;
    pthread_mutex_unlock(&big);intptr_t r=proc?proc(s->window,s->message,s->wp,s->lp):0;pthread_mutex_lock(&big);
    s->result=r;s->done=1;pthread_cond_broadcast(&changed);}
}
intptr_t SendMessageA(uintptr_t h,uint32_t m,uintptr_t wp,intptr_t lp){
  pthread_mutex_lock(&big);struct window *w=window_of(h);
  if(!w){pthread_mutex_unlock(&big);return 0;}
  if(w->owner==self){wndproc proc=w->proc;pthread_mutex_unlock(&big);return proc(h,m,wp,lp);}
  if(m==WM_PARENTNOTIFY){parent_notifies++;if((wp&0xffff)==WM_DESTROY)parent_destroy_notifies++;}
  struct sent s={.window=h,.message=m,.wp=wp,.lp=lp};struct uthread *to=w->owner;
  struct sent **tail=&to->sent;while(*tail)tail=&(*tail)->next;*tail=&s;pthread_cond_broadcast(&changed);
  char was[96];memcpy(was,self->doing,sizeof(was));snprintf(self->doing,sizeof(self->doing),"SendMessage(msg=%#x) to the %s thread",m,to->name);
  /* A sender processes the messages sent to it while it waits (Windows). */
  while(!s.done){deliver_sent();if(!s.done)wait_changed(0xffffffffu);}
  memcpy(self->doing,was,sizeof(was));pthread_mutex_unlock(&big);return s.result;
}
/* A mouse move replaces a mouse move still queued for the same window, as
 * Windows coalesces WM_MOUSEMOVE (Wine 10.0 server/queue.c merge_message). */
static void post(uintptr_t h,uint32_t m,uintptr_t wp,intptr_t lp,int hardware){
  pthread_mutex_lock(&big);struct window *w=window_of(h);
  if(w){struct uthread *t=w->owner;struct posted *last=t->count?&t->queue[(t->head+t->count-1)%QUEUE]:0;
    if(hardware && m==0x0200u && last && last->hardware && last->m.message==m && last->m.window==h)last->m=(struct msg){h,m,wp,lp,now_ms(),{0,0}};
    else{CHECK(t->count<QUEUE);t->queue[(t->head+t->count++)%QUEUE]=(struct posted){{h,m,wp,lp,now_ms(),{0,0}},hardware};}
    pthread_cond_broadcast(&changed);}
  pthread_mutex_unlock(&big);
}
int PostMessageA(uintptr_t h,uint32_t m,uintptr_t wp,intptr_t lp){post(h,m,wp,lp,0);return 1;}
/* The click on the video window, as the window thread retrieves it. */
static volatile uint32_t click_queued,click_retrieved,click_during_hold;
static volatile int decoder_holding;
int PeekMessageA(struct msg *out,uintptr_t h,uint32_t lo,uint32_t hi,uint32_t flags){
  CHECK(!h && !lo && !hi);pthread_mutex_lock(&big);deliver_sent();
  if(!self->count){pthread_mutex_unlock(&big);return 0;}
  struct posted p=self->queue[self->head];
  if(flags&1){self->head=(self->head+1)%QUEUE;self->count--;}
  struct window *w=window_of(p.m.window);int32_t style=w?w->style:0;uintptr_t parent=w?w->parent:0;
  pthread_mutex_unlock(&big);*out=p.m;
  if((flags&1) && p.hardware && p.m.message==WM_LBUTTONDOWN && !click_retrieved){click_retrieved=now_ms();click_during_hold=__atomic_load_n(&decoder_holding,__ATOMIC_ACQUIRE);}
  /* Round 5: CiukiOS input.c u32_mouse_notify sends WM_SETCURSOR to the
   * window of each mouse message it removes (DefWindowProc forwards it to the
   * parent, windows.c), then WM_PARENTNOTIFY for a button pressed over a
   * child window (Wine win32u send_parent_notify). */
  if((flags&1) && p.hardware && p.m.message>=WM_MOUSEMOVE && p.m.message<=0x209u)
    SendMessageA(p.m.window,WM_SETCURSOR,p.m.window,(intptr_t)(HTCLIENT|(p.m.message<<16)));
  if((flags&1) && p.hardware && p.m.message==WM_LBUTTONDOWN && (style&(WS_CHILD|WS_POPUP))==WS_CHILD && parent)
    SendMessageA(parent,WM_PARENTNOTIFY,WM_LBUTTONDOWN,0);
  return 1;
}
int TranslateMessage(const struct msg *m){(void)m;return 1;}
intptr_t DispatchMessageA(const struct msg *m){pthread_mutex_lock(&big);struct window *w=window_of(m->window);wndproc proc=w?w->proc:0;pthread_mutex_unlock(&big);
  return proc?proc(m->window,m->message,m->wp,m->lp):0;}
uint32_t MsgWaitForMultipleObjects(uint32_t n,void *const *hs,int all,uint32_t timeout,uint32_t mask){
  CHECK(!all && n<=4 && mask && !(mask&~0xffu));uint32_t until=deadline(timeout);pthread_mutex_lock(&big);uint32_t r;
  char was[96];memcpy(was,self->doing,sizeof(was));snprintf(self->doing,sizeof(self->doing),"MsgWaitForMultipleObjects(mask=%#x)",mask);
  for(;;){r=258;for(uint32_t i=0;i<n;i++)if(take(hs[i])){r=i;break;}if(r!=258)break;
    if(((mask&0x40) && self->sent) || ((mask&~0x40u) && self->count)){r=n;break;}
    if(expired(until) || !timeout)break;wait_changed(until);}
  memcpy(self->doing,was,sizeof(was));pthread_mutex_unlock(&big);return r;
}
static int keep_child;
static int32_t set_style(uintptr_t h,int32_t value){
  pthread_mutex_lock(&big);struct window *w=window_of(h);int32_t old=w?w->style:0;pthread_mutex_unlock(&big);if(!w)return 0;
  struct {uint32_t old_style,new_style;} change={(uint32_t)old,(uint32_t)value};
  SendMessageA(h,WM_STYLECHANGING,(uintptr_t)-16,(intptr_t)&change);
  /* CIUKI_GTAD3D_KEEP_CHILD=1: the window stays a child (as if its style
   * change were refused), so its destruction notifies the program's thread
   * and only a dispatching wait of that thread avoids the deadlock. */
  if(keep_child && (old&WS_CHILD) && !(value&WS_CHILD))value|=WS_CHILD;
  pthread_mutex_lock(&big);if((w=window_of(h)))w->style=value;pthread_mutex_unlock(&big);
  SendMessageA(h,WM_STYLECHANGED,(uintptr_t)-16,(intptr_t)&change);return old;
}
int32_t SetWindowLongA(uintptr_t h,int index,int32_t value){CHECK(index==-16);return set_style(h,value);}
int32_t GetWindowLongA(uintptr_t h,int index){CHECK(index==-16);pthread_mutex_lock(&big);struct window *w=window_of(h);int32_t v=w?w->style:0;pthread_mutex_unlock(&big);return v;}
int SetParent(uintptr_t h,uintptr_t parent){pthread_mutex_lock(&big);struct window *w=window_of(h);if(w)w->parent=parent;pthread_mutex_unlock(&big);return !!w;}
uintptr_t GetParent(uintptr_t h){pthread_mutex_lock(&big);struct window *w=window_of(h);uintptr_t p=w?w->parent:0;pthread_mutex_unlock(&big);return p;}
int IsWindowVisible(uintptr_t h){pthread_mutex_lock(&big);struct window *w=window_of(h);int v=w && w->visible;pthread_mutex_unlock(&big);return v;}
int ShowWindow(uintptr_t h,int n){pthread_mutex_lock(&big);struct window *w=window_of(h);if(w)w->visible=!!n;pthread_mutex_unlock(&big);return !!w;}
int SetWindowPos(uintptr_t h,uintptr_t after,int x,int y,int cx,int cy,uint32_t flags){(void)after;(void)x;(void)y;(void)cx;(void)cy;(void)flags;
  return (int)SendMessageA(h,WM_WINDOWPOSCHANGING,0,0)+1;}
int SetPropA(uintptr_t h,const char *name,void *value){CHECK(!strcmp(name,MCI_CIUKI_DRAIN_PROP));pthread_mutex_lock(&big);struct window *w=window_of(h);if(w)w->drain=value;pthread_mutex_unlock(&big);return !!w;}
void *GetPropA(uintptr_t h,const char *name){CHECK(!strcmp(name,MCI_CIUKI_DRAIN_PROP));pthread_mutex_lock(&big);struct window *w=window_of(h);void *v=w?w->drain:0;pthread_mutex_unlock(&big);return v;}
void *RemovePropA(uintptr_t h,const char *name){CHECK(!strcmp(name,MCI_CIUKI_DRAIN_PROP));pthread_mutex_lock(&big);struct window *w=window_of(h);void *v=w?w->drain:0;if(w)w->drain=0;pthread_mutex_unlock(&big);return v;}
static void destroy_window(uintptr_t h);
/* Round 5: the graph's notification thread creates a message-only STATIC
 * window (HWND_MESSAGE) and destroys it at the end. */
static unsigned message_windows,message_windows_destroyed;
uintptr_t CreateWindowExA(uint32_t ex,const char *klass,const char *title,uint32_t style,int x,int y,int cx,int cy,uintptr_t parent,uintptr_t menu,void *instance,void *param){
  (void)title;(void)x;(void)y;(void)cx;(void)cy;(void)menu;(void)instance;(void)param;
  CHECK(!ex && !strcmp(klass,"STATIC") && !style && parent==HWND_MESSAGE_ID);
  uintptr_t h=create_window(0,0);pthread_mutex_lock(&big);window_of(h)->parent=HWND_MESSAGE_ID;message_windows++;pthread_mutex_unlock(&big);return h;}
int DestroyWindow(uintptr_t h){pthread_mutex_lock(&big);struct window *w=window_of(h);CHECK(w && w->parent==HWND_MESSAGE_ID);message_windows_destroyed++;pthread_mutex_unlock(&big);destroy_window(h);return 1;}
/* DestroyWindow on the owner thread: a child notifies its parent first. */
static void destroy_window(uintptr_t h){
  pthread_mutex_lock(&big);struct window *w=window_of(h);CHECK(w && w->owner==self);int32_t style=w->style;uintptr_t parent=w->parent;pthread_mutex_unlock(&big);
  if((style&(WS_CHILD|WS_POPUP))==WS_CHILD && parent)SendMessageA(parent,WM_PARENTNOTIFY,WM_DESTROY,(intptr_t)h);
  pthread_mutex_lock(&big);if((w=window_of(h))){w->alive=0;
    /* posted messages of a destroyed window are discarded */
    struct uthread *t=self;unsigned kept=0;struct posted q[QUEUE];
    for(unsigned i=0;i<t->count;i++){struct posted p=t->queue[(t->head+i)%QUEUE];if(p.m.window!=h)q[kept++]=p;}
    for(unsigned i=0;i<kept;i++)t->queue[i]=q[i];t->head=0;t->count=kept;}
  pthread_mutex_unlock(&big);
}

/* ---- MCI (mciSendCommandW boundary) ---- */
static pthread_mutex_t mci_lock=PTHREAD_MUTEX_INITIALIZER;
struct clip {uint32_t id,mode,length,position,started,to;uintptr_t window,notify;int notify_pending;struct uthread *owner;};
static struct clip clips[4];static uint32_t clip_ids;static unsigned mci_status_calls_by_window_thread;
static struct clip *clip_of(uint32_t id){for(unsigned i=0;i<4;i++)if(clips[i].id==id)return &clips[i];return 0;}
static void mci_post(struct clip *c,uint32_t status){if(c->notify_pending){c->notify_pending=0;PostMessageA(c->notify,MM_MCINOTIFY,status,(intptr_t)c->id);}}
static void halt(struct clip *c){if(c->mode==MCI_MODE_PLAY || c->mode==MCI_MODE_PAUSE){c->position=c->mode==MCI_MODE_PLAY?c->position+(now_ms()-c->started):c->position;if(c->position>c->to)c->position=c->to;}c->mode=MCI_MODE_STOP;mci_post(c,MCI_NOTIFY_ABORTED);}
#define WM_CIUKI_AVI_DESTROY 0x8002u /* mciavi.c */
/* mciavi.c window_proc: the drain posts the input to the program's window;
 * WM_CLOSE halts the clip (host->abort: MCI_NOTIFY_ABORTED) and hides. */
static intptr_t video_proc(uintptr_t h,uint32_t m,uintptr_t wp,intptr_t lp){
  if(m==WM_LBUTTONDOWN || m==WM_LBUTTONUP){void *drain=GetPropA(h,MCI_CIUKI_DRAIN_PROP);if(drain){PostMessageA((uintptr_t)drain,m,wp,lp);return 0;}}
  if(m==WM_CIUKI_AVI_DESTROY){destroy_window(h);return 0;}
  if(m==WM_CLOSE){pthread_mutex_lock(&mci_lock);for(unsigned i=0;i<4;i++)if(clips[i].id && clips[i].window==h)halt(&clips[i]);pthread_mutex_unlock(&mci_lock);ShowWindow(h,0);return 0;}
  /* mciavi's window procedure leaves WM_SETCURSOR to DefWindowProc, which
   * sends it to the parent first (CiukiOS windows.c, Microsoft Learn
   * WM_SETCURSOR: "The DefWindowProc function passes the WM_SETCURSOR
   * message to a parent window before processing"). */
  if(m==WM_SETCURSOR){uintptr_t parent=GetParent(h);if(parent && parent!=HWND_MESSAGE_ID && SendMessageA(parent,m,wp,lp))return 1;return 0;}
  return 0;
}
static uintptr_t current_video;
uint32_t mciSendCommandW(uint32_t device,uint32_t message,uintptr_t flags,void *params){
  char was[96];memcpy(was,self->doing,sizeof(was));snprintf(self->doing,sizeof(self->doing),"mciSendCommand(%#x) waiting for the MCI lock",message);
  pthread_mutex_lock(&mci_lock);snprintf(self->doing,sizeof(self->doing),"mciSendCommand(%#x)",message);uint32_t r=0;
  if(message==MCI_OPEN){struct mci_open *p=params;CHECK(!device && (flags&MCI_OPEN_ELEMENT));
    const WCHAR *name=(const WCHAR *)p->element;struct clip *c=clip_of(0);CHECK(c);
    *c=(struct clip){.id=++clip_ids,.mode=MCI_MODE_STOP,.length=name[7]=='L'?4000:300,.owner=self};c->to=c->length;
    c->window=create_window(video_proc,0);current_video=c->window;p->device=c->id;
  }else{
    struct clip *c=clip_of(device);CHECK(c);
    switch(message){
    case MCI_CLOSE:
      halt(c);
      /* mciavi avi_close: DestroyWindow on the window's thread, a posted
       * request otherwise; under the MCI lock (mci.c close_locked). */
      if(c->owner==self)destroy_window(c->window);else PostMessageA(c->window,WM_CIUKI_AVI_DESTROY,0,0);
      if(current_video==c->window)current_video=0;
      *c=(struct clip){0};break;
    case MCI_SET:case MCI_PUT:case MCI_WHERE:case MCI_SETAUDIO:break;
    case MCI_GETDEVCAPS:((struct mci_caps *)params)->value=1;break;
    case MCI_WINDOW:if(flags&MCI_DGV_WINDOW_STATE)ShowWindow(c->window,(int)((struct mci_window *)params)->show);break;
    case MCI_STATUS:{struct mci_status *s=params;
      if(self==c->owner)mci_status_calls_by_window_thread++;
      if(s->item==MCI_STATUS_LENGTH)s->value=c->length;
      else if(s->item==MCI_STATUS_MODE)s->value=c->mode;
      else if(s->item==MCI_STATUS_POSITION)s->value=c->mode==MCI_MODE_PLAY?c->position+(now_ms()-c->started):c->position;
      else if(s->item==MCI_DGV_STATUS_HWND)s->value=c->window;
      else FAIL("status item %u",s->item);break;}
    case MCI_PLAY:{struct mci_play *p=params;
      if(c->notify_pending && (flags&MCI_NOTIFY))mci_post(c,MCI_NOTIFY_SUPERSEDED);
      c->to=(flags&MCI_TO)?p->to+1:c->length;c->mode=MCI_MODE_PLAY;c->started=now_ms();
      if(flags&MCI_NOTIFY){c->notify=p->callback;c->notify_pending=1;}break;}
    case MCI_PAUSE:if(c->mode==MCI_MODE_PLAY){c->position+=now_ms()-c->started;c->mode=MCI_MODE_PAUSE;}break;
    case MCI_RESUME:if(c->mode==MCI_MODE_PAUSE){c->mode=MCI_MODE_PLAY;c->started=now_ms();}break;
    case MCI_STOP:halt(c);break;
    case MCI_SEEK:halt(c);c->position=((struct mci_seek *)params)->to;break;
    default:FAIL("MCI message %#x",message);
    }
  }
  pthread_mutex_unlock(&mci_lock);memcpy(self->doing,was,sizeof(was));return r;
}
/* winmm's service thread (mci.c worker_main): a frame pass under the MCI
 * lock every 5 ms; a clip that reached its end completes (MM_MCINOTIFY). On
 * request one pass is a slow frame: the lock stays held until the click has
 * been retrieved or 1500 ms passed. */
static volatile int quit_service,hold_request;
static volatile uint32_t hold_for_ms; /* round 5: a slow frame of this length (0: until the click) */
static void *service_thread(void *p){(void)p;register_thread("MCI service");
  while(!__atomic_load_n(&quit_service,__ATOMIC_ACQUIRE)){
    doing("frame pass (MCI lock)");pthread_mutex_lock(&mci_lock);
    if(__atomic_exchange_n(&hold_request,0,__ATOMIC_ACQ_REL)){
      __atomic_store_n(&decoder_holding,1,__ATOMIC_RELEASE);uint32_t start=now_ms();
      uint32_t hold=__atomic_load_n(&hold_for_ms,__ATOMIC_ACQUIRE);
      while(hold?now_ms()-start<hold:!click_retrieved && now_ms()-start<1500)sleep_ms(2);
      __atomic_store_n(&decoder_holding,0,__ATOMIC_RELEASE);
    }
    for(unsigned i=0;i<4;i++){struct clip *c=&clips[i];
      if(c->id && c->mode==MCI_MODE_PLAY && c->position+(now_ms()-c->started)>=c->to){c->position=c->to;c->mode=MCI_MODE_STOP;mci_post(c,MCI_NOTIFY_SUCCESSFUL);}}
    pthread_mutex_unlock(&mci_lock);doing("Sleep(5)");sleep_ms(5);}
  return 0;}

/* ---- the program ---- */
struct guid {uint32_t a;uint16_t b,c;uint8_t d[8];};
#define G(a,b,c,d0,d1,d2,d3,d4,d5,d6,d7) {a,b,c,{d0,d1,d2,d3,d4,d5,d6,d7}}
static const struct guid clsid=G(0xe436ebb3,0x524f,0x11ce,0x9f,0x53,0,0x20,0xaf,0xb,0xa7,0x70);
static const struct guid factory_iid=G(1,0,0,0xc0,0,0,0,0,0,0,0x46);
static const struct guid builder_iid=G(0x56a868a9,0xad4,0x11ce,0xb0,0x3a,0,0x20,0xaf,0xb,0xa7,0x70);
static const struct guid control_iid=G(0x56a868b1,0xad4,0x11ce,0xb0,0x3a,0,0x20,0xaf,0xb,0xa7,0x70);
static const struct guid seeking_iid=G(0x36b73880,0xc2c8,0x11cf,0x8b,0x46,0,0x80,0x5f,0x6c,0xef,0x60);
static const struct guid event_iid=G(0x56a868c0,0xad4,0x11ce,0xb0,0x3a,0,0x20,0xaf,0xb,0xa7,0x70);
static const struct guid window_iid=G(0x56a868b4,0xad4,0x11ce,0xb0,0x3a,0,0x20,0xaf,0xb,0xa7,0x70);
extern int32_t DllGetClassObject(const void *,const void *,void **);
extern int32_t DllCanUnloadNow(void);
struct object {void **v;};
#define METHOD(obj,slot,type) ((type)((struct object *)(obj))->v[slot])
typedef int32_t (*query_fn)(void *,const void *,void **);
typedef uint32_t (*ref_fn)(void *);
typedef int32_t (*create_fn)(void *,void *,const void *,void **);
typedef int32_t (*render_fn)(void *,const WCHAR *,const WCHAR *);
typedef int32_t (*simple_fn)(void *);
typedef int32_t (*owner_fn)(void *,uintptr_t);
typedef int32_t (*style_fn)(void *,int32_t);
typedef int32_t (*notify_fn)(void *,uintptr_t,int32_t,intptr_t);
typedef int32_t (*putpos_fn)(void *,int32_t,int32_t,int32_t,int32_t);
typedef int32_t (*drain_fn)(void *,intptr_t);
typedef int32_t (*event_fn)(void *,int32_t *,intptr_t *,intptr_t *,int32_t);
typedef int32_t (*free_fn)(void *,int32_t,intptr_t,intptr_t);
typedef int32_t (*wait_fn)(void *,int32_t,int32_t *);
typedef int32_t (*handle_fn)(void *,uintptr_t *);
typedef int32_t (*time_fn)(void *,int64_t *);
static void *gb,*mc,*me,*ms,*vw;
static uintptr_t game;
static volatile int movie_done,skip,lease_held;
static unsigned completes,drained_clicks,game_parent_notifies;
static unsigned failed_creations;
/* Round 5 scenarios. CIUKI_GTAD3D_WAIT=1/2/3: after Run, GTAtitles.mpg is
 * waited for without pumping messages, in IMediaEvent::WaitForCompletion
 * (1), GetEvent(INFINITE) (2) or a wait on the GetEventHandle event (3),
 * while the mouse moves over the child video window. CIUKI_GTAD3D_NESTED=1:
 * End Task's WM_CLOSE reaches the game window while the main thread is
 * inside a graph call (IMediaSeeking::GetCurrentPosition), and the handler
 * releases the graph. CIUKI_GTAD3D_NESTED=2: the same inside
 * IMediaControl::Pause, a state transition that still updates the graph's
 * events after the nested final Release ended its threads. */
static int wait_mode,nested_mode;
static volatile int waiting_unpumped,in_graph_call,closed_by_wm_close;
static unsigned mouse_moves,game_setcursors,nested_refusals;
/* PlayMovieInWindow; a failed CoCreateInstance leaves no clip (re3: the
 * program goes on without the movie). */
static int play_movie(const char *file){
  void *f=0;CHECK(!DllGetClassObject(&clsid,&factory_iid,&f));
  doing("CoCreateInstance(CLSID_FilterGraph)");int32_t hr=METHOD(f,3,create_fn)(f,0,&builder_iid,&gb);METHOD(f,2,ref_fn)(f);
  if(hr){CHECK(hr==(int32_t)0x80004005u && !gb);failed_creations++;doing("main loop");return 0;}
  CHECK(gb);doing("RenderFile");
  WCHAR name[32];unsigned i=0;for(;file[i];i++)name[i]=(WCHAR)file[i];name[i]=0;
  CHECK(!METHOD(gb,13,render_fn)(gb,name,0));
  CHECK(!METHOD(gb,0,query_fn)(gb,&control_iid,&mc) && !METHOD(gb,0,query_fn)(gb,&event_iid,&me));
  CHECK(!METHOD(gb,0,query_fn)(gb,&seeking_iid,&ms) && !METHOD(gb,0,query_fn)(gb,&window_iid,&vw));
  CHECK(!METHOD(vw,29,owner_fn)(vw,game));
  CHECK(!METHOD(vw,9,style_fn)(vw,WS_CHILD|0x04000000|0x02000000));
  CHECK(!METHOD(me,13,notify_fn)(me,game,(int32_t)WM_GRAPHNOTIFY,0));
  CHECK(!METHOD(vw,39,putpos_fn)(vw,0,0,640,480));
  CHECK(!METHOD(vw,31,drain_fn)(vw,(intptr_t)game));
  movie_done=0;CHECK(!METHOD(mc,7,simple_fn)(mc));doing("main loop");return 1;
}
/* CIUKI_GTAD3D_ATTACH_FAIL=1 also closes as the DirectShow PlayWnd sample's
 * CloseInterfaces: "Relinquish ownership (IMPORTANT!) after hiding video
 * window" (put_Visible(OAFALSE), put_Owner(NULL); Microsoft Learn,
 * IVideoWindow::put_Owner: "Reset the owner to NULL before releasing the
 * Filter Graph Manager"), so the clip's release does not depend on the
 * child's WM_PARENTNOTIFY. */
typedef int32_t (*visible_fn)(void *,int32_t);
static void close_clip(void){
  doing("CloseClip: Stop");CHECK(!METHOD(mc,9,simple_fn)(mc));
  if(attach_fail){doing("CloseInterfaces: put_Visible(FALSE), put_Owner(NULL)");CHECK(!METHOD(vw,19,visible_fn)(vw,0));CHECK(!METHOD(vw,29,owner_fn)(vw,0));}
  doing("CloseClip: SetNotifyWindow(NULL)");CHECK(!METHOD(me,13,notify_fn)(me,0,0,0));
  doing("CloseClip: releases");
  METHOD(me,2,ref_fn)(me);METHOD(ms,2,ref_fn)(ms);METHOD(mc,2,ref_fn)(mc);METHOD(vw,2,ref_fn)(vw);METHOD(gb,2,ref_fn)(gb);
  gb=mc=me=ms=vw=0;doing("main loop");
}
/* The WM_CLOSE handler's CloseClip inside a graph call of the same thread:
 * the calls that need the worker are refused (VFW_E_WRONG_STATE), and the
 * releases end with the graph's final Release. */
static void close_clip_nested(void){
  doing("WM_CLOSE: CloseClip inside the graph call");
  if(METHOD(mc,9,simple_fn)(mc)==(int32_t)0x80040227u)nested_refusals++;
  METHOD(me,13,notify_fn)(me,0,0,0);
  METHOD(me,2,ref_fn)(me);METHOD(ms,2,ref_fn)(ms);METHOD(mc,2,ref_fn)(mc);METHOD(vw,2,ref_fn)(vw);CHECK(!METHOD(gb,2,ref_fn)(gb));
  gb=mc=me=ms=vw=0;closed_by_wm_close=1;
}
static intptr_t game_proc(uintptr_t h,uint32_t m,uintptr_t wp,intptr_t lp){(void)h;(void)lp;
  if(m==WM_SETCURSOR){game_setcursors++;return 1;}
  if(m==WM_CLOSE && nested_mode && gb && in_graph_call){close_clip_nested();return 0;}
  if(m==WM_GRAPHNOTIFY && me){int32_t code;intptr_t a,b;
    while(!METHOD(me,8,event_fn)(me,&code,&a,&b,0)){if(code==1){completes++;movie_done=1;}METHOD(me,12,free_fn)(me,code,a,b);}}
  if(m==WM_LBUTTONDOWN){drained_clicks++;skip=1;}
  if(m==WM_PARENTNOTIFY)game_parent_notifies++;
  (void)wp;return 0;
}
static volatile uint32_t main_progress;static volatile unsigned frames;static volatile int stage;
static const char *stage_names[]={"Logo.mpg playing","skip: CloseClip(Logo)","GTAtitles.mpg playing","CloseClip(GTAtitles)","game frames","done"};
/* The input path: once Logo plays, a slow frame holds the MCI lock and the
 * user clicks the video window 100 ms into it (button down and up). */
static void *input_thread(void *p){(void)p;register_thread("input");
  while(!current_video || !lease_held)sleep_ms(2);sleep_ms(300);
  __atomic_store_n(&hold_request,1,__ATOMIC_RELEASE);
  while(!__atomic_load_n(&decoder_holding,__ATOMIC_ACQUIRE))sleep_ms(1);
  sleep_ms(100);uintptr_t v=current_video;click_queued=now_ms();
  post(v,WM_LBUTTONDOWN,1,0x00100010,1);post(v,WM_LBUTTONUP,0,0x00100010,1);return 0;}
/* The mouse moves over the video window while the program waits unpumped. */
static void *mouse_thread(void *p){(void)p;register_thread("mouse");
  while(!waiting_unpumped && stage<4)sleep_ms(1);
  for(unsigned i=0;i<200 && waiting_unpumped && stage==2;i++){uintptr_t v=current_video;if(v){post(v,WM_MOUSEMOVE,0,0x00200020,1);mouse_moves++;}sleep_ms(10);}
  return 0;}
/* End Task: WM_CLOSE sent to the game window while the main thread waits
 * inside a graph call that a slow frame holds up. */
static void *end_task_thread(void *p){(void)p;register_thread("End Task");
  while(!(in_graph_call && __atomic_load_n(&decoder_holding,__ATOMIC_ACQUIRE)) && stage<4)sleep_ms(1);
  if(stage<4){sleep_ms(50);doing("SendMessage(WM_CLOSE) to the game window");SendMessageA(game,WM_CLOSE,0,0);doing("done");}
  return 0;}
static void *watchdog(void *p){(void)p;uint32_t last=main_progress,since=now_ms(),start=now_ms();
  for(;;){sleep_ms(50);if(stage==5)return 0;
    if(main_progress!=last){last=main_progress;since=now_ms();}
    if(now_ms()-since>=6000 || now_ms()-start>=30000){
      pthread_mutex_lock(&big);
      printf("gtad3d-quartz: DEADLOCK the main thread made no progress for %u ms at stage \"%s\" (frames=%u)\n",now_ms()-since,stage_names[stage],frames);
      for(unsigned i=0;i<thread_count;i++)printf("gtad3d-quartz: thread %s: %s\n",threads[i].name,threads[i].doing[0]?threads[i].doing:"running");
      printf("gtad3d-quartz: WM_PARENTNOTIFY sent cross-thread=%u (WM_DESTROY %u)\n",parent_notifies,parent_destroy_notifies);
      fflush(stdout);_exit(2);}}}
int main(void){
  setvbuf(stdout,0,_IOLBF,0);register_thread("main");doing("main loop");
  const char *keep=getenv("CIUKI_GTAD3D_KEEP_CHILD");keep_child=keep && *keep=='1';
  const char *fail=getenv("CIUKI_GTAD3D_ATTACH_FAIL");attach_fail=fail && *fail=='1';
  const char *wait=getenv("CIUKI_GTAD3D_WAIT");wait_mode=wait && *wait>='1' && *wait<='3'?*wait-'0':0;
  const char *nest=getenv("CIUKI_GTAD3D_NESTED");nested_mode=nest && (*nest=='1' || *nest=='2')?*nest-'0':0;
  pthread_t helper;int have_helper=0;
  pthread_t service,input,dog;CHECK(!pthread_create(&service,0,service_thread,0));CHECK(!pthread_create(&dog,0,watchdog,0));
  game=create_window(game_proc,0);
  lease_held=1; /* the program's IDirect3D8::CreateDevice(fullscreen 640x480x16) holds the lease */
  CHECK(!pthread_create(&input,0,input_thread,0));
  if(wait_mode){CHECK(!pthread_create(&helper,0,mouse_thread,0));have_helper=1;}
  if(nested_mode){CHECK(!pthread_create(&helper,0,end_task_thread,0));have_helper=1;}
  play_movie("movies\\Logo.mpg");
  uint32_t click_checked=0,late=0;
  for(;;){
    main_progress++;struct msg m;
    while(PeekMessageA(&m,0,0,0,1)){TranslateMessage(&m);DispatchMessageA(&m);}
    if(stage==0 && (skip || movie_done)){
      if(!click_checked && click_retrieved){click_checked=1;late=!click_during_hold;
        printf("gtad3d-quartz: click retrieved %u ms after queueing, %s the slow frame held the MCI lock\n",click_retrieved-click_queued,click_during_hold?"while":"after");
        if(late)printf("gtad3d-quartz: CHECK click-late: the video window thread retrieved the click only after the service thread released the MCI lock\n");}
      stage=1;close_clip();stage=2;if(!play_movie("movies\\GTAtitles.mpg"))stage=4;
    }else if(stage==2 && wait_mode && !movie_done){
      /* Round 5 (item 3): the end must arrive while the program answers no
       * message and the worker sits in WM_SETCURSOR sent to this thread. */
      int32_t code=0,hr;intptr_t a,b;waiting_unpumped=1;
      if(wait_mode==1){doing("WaitForCompletion(INFINITE), not pumping");hr=METHOD(me,9,wait_fn)(me,-1,&code);CHECK(!hr && code==1);}
      else{
        if(wait_mode==3){uintptr_t event=0;CHECK(!METHOD(me,7,handle_fn)(me,&event) && event);doing("wait on the GetEventHandle event, not pumping");CHECK(!WaitForSingleObject((void *)event,0xffffffffu));}
        else doing("GetEvent(INFINITE), not pumping");
        for(;;){hr=METHOD(me,8,event_fn)(me,&code,&a,&b,wait_mode==2?-1:0);CHECK(!hr);METHOD(me,12,free_fn)(me,code,a,b);if(code==1)break;}
      }
      waiting_unpumped=0;completes++;movie_done=1;doing("main loop");
    }else if(stage==2 && nested_mode && !closed_by_wm_close && gb){
      /* Round 5 (item 4): a graph call held up by a slow frame; End Task's
       * WM_CLOSE arrives inside it and releases the graph. */
      __atomic_store_n(&hold_for_ms,400,__ATOMIC_RELEASE);__atomic_store_n(&hold_request,1,__ATOMIC_RELEASE);
      while(!__atomic_load_n(&decoder_holding,__ATOMIC_ACQUIRE))sleep_ms(1);
      int64_t position=-1;int32_t hr;in_graph_call=1;
      if(nested_mode==2){doing("IMediaControl::Pause");hr=METHOD(mc,8,simple_fn)(mc);position=0;}
      else{doing("IMediaSeeking::GetCurrentPosition");hr=METHOD(ms,12,time_fn)(ms,&position);}
      in_graph_call=0;doing("main loop");
      CHECK(closed_by_wm_close && !gb && !hr && position>=0);stage=4;
    }else if(stage==2 && movie_done){stage=3;close_clip();stage=4;}
    else if(stage==4){CHECK(lease_held);frames++; /* IDirect3DDevice8::Present of the next frame */
      if(frames==3)break;}
    sleep_ms(1);
  }
  stage=5;__atomic_store_n(&quit_service,1,__ATOMIC_RELEASE);pthread_join(service,0);pthread_join(input,0);if(have_helper)pthread_join(helper,0);pthread_join(dog,0);
  printf("gtad3d-quartz: frames=%u completes=%u drained_clicks=%u parent_notify(game)=%u destroy_notify=%u window-thread MCI status calls=%u graph threads joined=%u notifiers joined=%u failed creations=%u mouse moves=%u game WM_SETCURSOR=%u nested refusals=%u message windows=%u/%u\n",
    frames,completes,drained_clicks,game_parent_notifies,parent_destroy_notifies,mci_status_calls_by_window_thread,threads_joined,notifiers_joined,failed_creations,mouse_moves,game_setcursors,nested_refusals,message_windows,message_windows_destroyed);
  CHECK(!late);
  CHECK(keep_child?parent_destroy_notifies==(attach_fail?1u:2u):!parent_destroy_notifies);
  CHECK(completes==(attach_fail || nested_mode?0u:1u) && failed_creations==(attach_fail?1u:0u) && drained_clicks>=1 && threads_joined==2);
  /* Round 5: each graph's notification thread ended with its window. */
  CHECK(notifiers_joined==(attach_fail?1u:2u) && message_windows==notifiers_joined && message_windows_destroyed==message_windows);
  if(wait_mode)CHECK(mouse_moves>=1 && game_setcursors>=1);
  /* The nested final Release leaves the graph's memory allocated (the outer
   * call still used it) and the DLL loaded. */
  if(nested_mode)CHECK(nested_refusals==1 && allocated==1 && DllCanUnloadNow()==1);
  else CHECK(!DllCanUnloadNow() && allocated==0);
  if(attach_fail)printf("PASS gtad3d-quartz: click skip of Logo.mpg, a graph whose worker ended fails CoCreateInstance, the main thread presents its next frames under the lease\n");
  else if(wait_mode)printf("PASS gtad3d-quartz: GTAtitles.mpg ends while the program waits unpumped (mode %d) and the mouse moves over the video window, the main thread presents its next frames under the lease\n",wait_mode);
  else if(nested_mode)printf("PASS gtad3d-quartz: End Task's WM_CLOSE inside a graph call (%s) releases the graph without a hang, the main thread presents its next frames under the lease\n",nested_mode==2?"Pause":"GetCurrentPosition");
  else printf("PASS gtad3d-quartz: click skip of Logo.mpg, GTAtitles.mpg ends with EC_COMPLETE, the main thread presents its next frames under the lease\n");
  return 0;
}
