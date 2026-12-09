/* Real graph thread/event lifecycle and public COM vtable execution.
 * Host models only the final WinMM renderer; parser/decoder fixtures are separate.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define _POSIX_C_SOURCE 200809L
#include <w32/base.h>
#include "mci.h"
#include <pthread.h>
#include <stdlib.h>
#include <stdio.h>
#include <time.h>
#include <errno.h>
#include <assert.h>
#include <string.h>
struct guid {uint32_t a;uint16_t b,c;uint8_t d[8];};
#define G(a,b,c,d0,d1,d2,d3,d4,d5,d6,d7) {a,b,c,{d0,d1,d2,d3,d4,d5,d6,d7}}
static const struct guid clsid=G(0xe436ebb3,0x524f,0x11ce,0x9f,0x53,0,0x20,0xaf,0xb,0xa7,0x70);
static const struct guid factory=G(1,0,0,0xc0,0,0,0,0,0,0,0x46);
static const struct guid builder=G(0x56a868a9,0xad4,0x11ce,0xb0,0x3a,0,0x20,0xaf,0xb,0xa7,0x70);
static const struct guid control=G(0x56a868b1,0xad4,0x11ce,0xb0,0x3a,0,0x20,0xaf,0xb,0xa7,0x70);
static const struct guid seeking=G(0x36b73880,0xc2c8,0x11cf,0x8b,0x46,0,0x80,0x5f,0x6c,0xef,0x60);
static const struct guid events=G(0x56a868c0,0xad4,0x11ce,0xb0,0x3a,0,0x20,0xaf,0xb,0xa7,0x70);
static const struct guid media_position=G(0x56a868b2,0xad4,0x11ce,0xb0,0x3a,0,0x20,0xaf,0xb,0xa7,0x70);
static const struct guid basic_audio=G(0x56a868b3,0xad4,0x11ce,0xb0,0x3a,0,0x20,0xaf,0xb,0xa7,0x70);
static const struct guid video=G(0x56a868b4,0xad4,0x11ce,0xb0,0x3a,0,0x20,0xaf,0xb,0xa7,0x70);
extern int32_t DllGetClassObject(const void *,const void *,void **);
extern int32_t DllCanUnloadNow(void);
struct object {void **v;};
typedef int32_t (*query_fn)(void *,const void *,void **);
typedef uint32_t (*ref_fn)(void *);
static unsigned audio_only;
static unsigned allocated,open_calls,close_calls,plays,parents,visible,positions,left_volume=1000,right_volume=1000;
struct handle {int kind,manual,signaled,joined;pthread_mutex_t lock;pthread_cond_t cond;pthread_t thread;uint32_t (*start)(void *);void *arg;};
void *GetProcessHeap(void){return (void *)1;}
void *HeapAlloc(void *heap,uint32_t flags,uint32_t n){(void)heap;void *p=flags&8?calloc(1,n):malloc(n);if(p)__atomic_add_fetch(&allocated,1,__ATOMIC_RELAXED);return p;}
int HeapFree(void *heap,uint32_t flags,void *p){(void)heap;(void)flags;if(p)__atomic_sub_fetch(&allocated,1,__ATOMIC_RELAXED);free(p);return 1;}
void InitializeCriticalSection(void *p){RTL_CRITICAL_SECTION *c=p;pthread_mutex_t *m=malloc(sizeof(*m));assert(m);assert(!pthread_mutex_init(m,0));c->DebugInfo=m;}
void EnterCriticalSection(void *p){assert(!pthread_mutex_lock(((RTL_CRITICAL_SECTION *)p)->DebugInfo));}
void LeaveCriticalSection(void *p){assert(!pthread_mutex_unlock(((RTL_CRITICAL_SECTION *)p)->DebugInfo));}
void DeleteCriticalSection(void *p){pthread_mutex_t *m=((RTL_CRITICAL_SECTION *)p)->DebugInfo;assert(!pthread_mutex_destroy(m));free(m);}
void *CreateEventA(void *s,int manual,int initial,const char *name){(void)s;(void)name;struct handle *h=calloc(1,sizeof(*h));assert(h);h->manual=manual;h->signaled=initial;assert(!pthread_mutex_init(&h->lock,0));assert(!pthread_cond_init(&h->cond,0));return h;}
int SetEvent(void *p){struct handle *h=p;pthread_mutex_lock(&h->lock);h->signaled=1;pthread_cond_broadcast(&h->cond);pthread_mutex_unlock(&h->lock);return 1;}
int ResetEvent(void *p){struct handle *h=p;pthread_mutex_lock(&h->lock);h->signaled=0;pthread_mutex_unlock(&h->lock);return 1;}
uint32_t WaitForSingleObject(void *p,uint32_t timeout){struct handle *h=p;if(h->kind){if(!h->joined){pthread_join(h->thread,0);h->joined=1;}return 0;}
 pthread_mutex_lock(&h->lock);int error=0;struct timespec deadline;clock_gettime(CLOCK_REALTIME,&deadline);
 deadline.tv_sec+=timeout/1000;deadline.tv_nsec+=(long)(timeout%1000)*1000000;if(deadline.tv_nsec>=1000000000){deadline.tv_sec++;deadline.tv_nsec-=1000000000;}
 while(!h->signaled && !error)error=timeout==0xffffffffu?pthread_cond_wait(&h->cond,&h->lock):pthread_cond_timedwait(&h->cond,&h->lock,&deadline);
 if(!error && !h->manual)h->signaled=0;pthread_mutex_unlock(&h->lock);return error?258:0;}
static void *thread_start(void *p){struct handle *h=p;h->start(h->arg);return 0;}
void *CreateThread(void *s,uint32_t stack,uint32_t (*fn)(void *),void *arg,uint32_t flags,uint32_t *id){(void)s;(void)stack;(void)flags;(void)id;struct handle *h=calloc(1,sizeof(*h));assert(h);h->kind=1;h->start=fn;h->arg=arg;assert(!pthread_create(&h->thread,0,thread_start,h));return h;}
int CloseHandle(void *p){struct handle *h=p;if(!h->kind){pthread_mutex_destroy(&h->lock);pthread_cond_destroy(&h->cond);}free(h);return 1;}
uint32_t GetTickCount(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return (uint32_t)((uint64_t)t.tv_sec*1000+(uint32_t)t.tv_nsec/1000000);}
/* fx-d3d89 round 4: posted messages are logged (the graph worker posts the
 * IMediaEventEx notification, the avivideo window procedure the drained
 * input); one window property models SetPropA/GetPropA/RemovePropA. */
struct posted {uintptr_t window;uint32_t message;uintptr_t wp;intptr_t lp;};
static struct posted posts[16];static unsigned post_count;static pthread_mutex_t post_lock=PTHREAD_MUTEX_INITIALIZER;
int PostMessageA(uintptr_t w,uint32_t m,uintptr_t a,intptr_t b){pthread_mutex_lock(&post_lock);
 if(post_count<16)posts[post_count]=(struct posted){w,m,a,b};post_count++;pthread_mutex_unlock(&post_lock);return 1;}
static unsigned posted_count(void){pthread_mutex_lock(&post_lock);unsigned n=post_count;pthread_mutex_unlock(&post_lock);return n;}
static void *drain_prop;static unsigned prop_sets,prop_removes;
int SetPropA(uintptr_t w,const char *name,void *value){assert(w==1 && !strcmp(name,MCI_CIUKI_DRAIN_PROP) && value);drain_prop=value;prop_sets++;return 1;}
void *GetPropA(uintptr_t w,const char *name){assert(!strcmp(name,MCI_CIUKI_DRAIN_PROP));return w==1?drain_prop:0;}
void *RemovePropA(uintptr_t w,const char *name){assert(w==1 && !strcmp(name,MCI_CIUKI_DRAIN_PROP));void *old=drain_prop;drain_prop=0;prop_removes++;return old;}
uintptr_t GetParent(uintptr_t w){(void)w;return 42;}
int32_t GetWindowLongA(uintptr_t w,int index){(void)w;(void)index;return 0x40000000;}
int32_t SetWindowLongA(uintptr_t w,int index,int32_t value){(void)w;(void)index;return value;}
int IsWindowVisible(uintptr_t w){(void)w;return 1;}
int SetParent(uintptr_t w,uintptr_t p){assert(w==1 && p==42);parents++;return 1;}
int ShowWindow(uintptr_t w,int n){assert(w==1 && n==5);visible++;return 1;}
int SetWindowPos(uintptr_t w,uintptr_t after,int x,int y,int cx,int cy,uint32_t flags){(void)after;(void)flags;assert(w==1 && x==3 && y==4 && cx==320 && cy==200);positions++;return 1;}
int PeekMessageA(void *p,uintptr_t w,uint32_t a,uint32_t b,uint32_t remove){(void)p;(void)w;(void)a;(void)b;(void)remove;return 0;}
int TranslateMessage(const void *p){(void)p;return 1;}
intptr_t DispatchMessageA(const void *p){(void)p;return 0;}
uint32_t graph_mci_endpoint(uint32_t,uint32_t *);
static uint32_t mode=MCI_MODE_STOP,position,end=80,start_tick;
static int hold_play; /* fx-d3d89 round 4: the clip does not end while set */
uint32_t mciSendCommandW(uint32_t device,uint32_t message,uintptr_t flags,void *params){
 if(message==MCI_OPEN){struct mci_open *p=params;assert(!device && (flags&MCI_OPEN_ELEMENT));assert(((const WCHAR *)p->element)[0]=='f' || ((const WCHAR *)p->element)[0]=='m');audio_only=((const WCHAR *)p->element)[7]=='a';p->device=7;mode=MCI_MODE_STOP;position=0;open_calls++;return 0;}
 assert(device==7);
 if(message==MCI_CLOSE){close_calls++;return 0;}
 if(message==MCI_SET)return 0;
 if(message==MCI_GETDEVCAPS){struct mci_caps *p=params;assert(p->item==MCI_GETDEVCAPS_HAS_VIDEO);p->value=!audio_only;return 0;}
 if(message==MCI_WINDOW){if(flags&MCI_DGV_WINDOW_STATE){visible++;assert(((struct mci_window *)params)->show==5);}return 0;}
 if(message==MCI_PUT)return 0;
 if(message==MCI_SETAUDIO){struct mci_setaudio *p=params;assert(p->item==MCI_DGV_SETAUDIO_VOLUME && p->value<=1000);
  if(flags&MCI_DGV_SETAUDIO_LEFT)left_volume=p->value;if(flags&MCI_DGV_SETAUDIO_RIGHT)right_volume=p->value;return 0;}

 if(message==MCI_STATUS){struct mci_status *p=params;if(mode==MCI_MODE_PLAY && !__atomic_load_n(&hold_play,__ATOMIC_ACQUIRE) && GetTickCount()-start_tick>=end-position){position=end;mode=MCI_MODE_STOP;}
  switch(p->item){case MCI_STATUS_LENGTH:p->value=80;break;case MCI_STATUS_MODE:p->value=mode;break;case MCI_STATUS_POSITION:p->value=position;break;case MCI_DGV_STATUS_HWND:p->value=1;break;default:assert(0);}return 0;}
 if(message==MCI_PLAY){struct mci_play *p=params;uint32_t frame;
  if(!audio_only && (flags&MCI_TO)){uint32_t error=graph_mci_endpoint(p->to,&frame);if(error)return error;}
  end=flags&MCI_TO?p->to:80;start_tick=GetTickCount();mode=MCI_MODE_PLAY;plays++;return 0;}
 if(message==MCI_PAUSE){mode=MCI_MODE_PAUSE;return 0;}
 if(message==MCI_RESUME){start_tick=GetTickCount();mode=MCI_MODE_PLAY;return 0;}
 if(message==MCI_STOP){mode=MCI_MODE_STOP;return 0;}
 if(message==MCI_SEEK){position=((struct mci_seek *)params)->to;mode=MCI_MODE_STOP;return 0;}
 if(message==MCI_WHERE){struct mci_put *p=params;p->rect=(struct mci_rect){3,4,320,200};return 0;}
 assert(0);return 1;
}
#define METHOD(obj,slot,type) ((type)((struct object *)(obj))->v[slot])
static void paused_bounds(void *g,void *c,void *s,void *e){
 typedef int32_t (*simple_fn)(void *);
 typedef int32_t (*seek_fn)(void *,int64_t *,uint32_t,int64_t *,uint32_t);
 typedef int32_t (*time_fn)(void *,int64_t *);
 typedef int32_t (*state_fn)(void *,int32_t,int32_t *);
 typedef int32_t (*wait_fn)(void *,int32_t,int32_t *);
 typedef int32_t (*put_fn)(void *,double);
 void *p=0;assert(!METHOD(g,0,query_fn)(g,&media_position,&p));
 /* Shrink and extend without seeking, then change both bounds while paused.
  * The public getters, renderer endpoint and completion must agree. */
 const uint32_t stops[]={40,80,60};
 for(unsigned i=0;i<3;i++){
  int64_t from=0,stop=800000,actual=0;
  assert(!METHOD(s,14,seek_fn)(s,&from,1,&stop,1));
  assert(!METHOD(c,8,simple_fn)(c));
  if(i==1){stop=400000;assert(!METHOD(s,14,seek_fn)(s,0,0,&stop,1));}
  from=i==2?200000:0;stop=(int64_t)stops[i]*10000;
  assert(!METHOD(s,14,seek_fn)(s,i==2?&from:0,i==2?1:0,&stop,1));
  int32_t state=-1;assert(!METHOD(c,10,state_fn)(c,0,&state) && state==1);
  assert(!METHOD(s,11,time_fn)(s,&actual) && actual==stop);
  assert(!METHOD(s,12,time_fn)(s,&actual) && actual==from);
  assert(!METHOD(c,7,simple_fn)(c));
  int32_t code=0;assert(!METHOD(e,9,wait_fn)(e,1000,&code) && code==1);
  assert(!METHOD(s,12,time_fn)(s,&actual));
  assert(actual==(int64_t)(stops[i]<80?stops[i]-1:80)*10000);
 }
 /* IMediaPosition's automation-era stop setter shares the same transport. */
 int64_t from=0,stop=800000,actual=0;
 assert(!METHOD(s,14,seek_fn)(s,&from,1,&stop,1));
 assert(!METHOD(c,8,simple_fn)(c));
 assert(!METHOD(p,11,put_fn)(p,0.04));
 int32_t state=-1;assert(!METHOD(c,10,state_fn)(c,0,&state) && state==1);
 assert(!METHOD(c,7,simple_fn)(c));
 int32_t code=0;assert(!METHOD(e,9,wait_fn)(e,1000,&code) && code==1);
 assert(!METHOD(s,12,time_fn)(s,&actual) && actual==390000);
 METHOD(p,2,ref_fn)(p);
 puts("PASS graph paused stop shrink/extend/seek and IMediaPosition completion");
}
void graph_mci_boundaries(void);
int graph_mci_drain(uintptr_t,uint32_t,uintptr_t,intptr_t);
/* fx-d3d89 round 4: GTA III's PlayMovieInWindow and its window procedure
 * (re3/reVC src/skel/win/win.cpp, PlayMovieInWindow and CenterVideo, the
 * WM_USER+13 GetEvent/FreeEventParams loop, WM_ACTIVATEAPP's GetState then
 * Pause or Run), as far as the host runs it: the factory path of
 * CoCreateInstance(CLSID_FilterGraph, IID_IGraphBuilder), RenderFile, the
 * four QueryInterface calls, put_Owner, put_WindowStyle, SetNotifyWindow,
 * SetWindowPosition, put_MessageDrain, Run, completion and Stop. The video
 * window's input reaches the drain through the production avivideo window
 * procedure (mciavi.c avi_drain). */
static void gta3_movie(void *f){
 typedef int32_t (*create_fn)(void *,void *,const void *,void **);
 typedef int32_t (*render_fn)(void *,const WCHAR *,const WCHAR *);
 typedef int32_t (*simple_fn)(void *);
 typedef int32_t (*owner_fn)(void *,uintptr_t);
 typedef int32_t (*style_fn)(void *,int32_t);
 typedef int32_t (*notify_fn)(void *,uintptr_t,int32_t,intptr_t);
 typedef int32_t (*putpos_fn)(void *,int32_t,int32_t,int32_t,int32_t);
 typedef int32_t (*drain_fn)(void *,intptr_t);
 typedef int32_t (*getdrain_fn)(void *,intptr_t *);
 typedef int32_t (*event_fn)(void *,int32_t *,intptr_t *,intptr_t *,int32_t);
 typedef int32_t (*free_fn)(void *,int32_t,intptr_t,intptr_t);
 typedef int32_t (*state_fn)(void *,int32_t,int32_t *);
 const uintptr_t game=42;const uint32_t wm_graphnotify=0x0400+13;
 void *g=0,*c=0,*e=0,*s=0,*w=0;
 assert(!METHOD(f,3,create_fn)(f,0,&builder,&g) && g);
 /* Before RenderFile there is no video renderer: E_NOINTERFACE, nothing stored. */
 assert(!METHOD(g,0,query_fn)(g,&video,&w));
 assert(METHOD(w,31,drain_fn)(w,(intptr_t)game)==(int32_t)0x80004002u && !prop_sets);
 const WCHAR logo[]={'m','o','v','i','e','s','\\','L','o','g','o','.','m','p','g',0};
 assert(!METHOD(g,13,render_fn)(g,logo,0));
 assert(!METHOD(g,0,query_fn)(g,&control,&c));assert(!METHOD(g,0,query_fn)(g,&events,&e));
 assert(!METHOD(g,0,query_fn)(g,&seeking,&s));
 unsigned parents0=parents,positions0=positions,plays0=plays;
 assert(!METHOD(w,29,owner_fn)(w,game));
 assert(!METHOD(w,9,style_fn)(w,0x40000000|0x04000000|0x02000000)); /* WS_CHILD|WS_CLIPSIBLINGS|WS_CLIPCHILDREN */
 assert(!METHOD(e,13,notify_fn)(e,game,(int32_t)wm_graphnotify,0));
 /* CenterVideo: SetWindowPosition(client rect), put_MessageDrain(game window). */
 assert(!METHOD(w,39,putpos_fn)(w,3,4,320,200));
 assert(!METHOD(w,31,drain_fn)(w,(intptr_t)game) && prop_sets==1 && drain_prop==(void *)game);
 intptr_t got=0;assert(!METHOD(w,32,getdrain_fn)(w,&got) && got==(intptr_t)game);
 assert(METHOD(w,32,getdrain_fn)(w,0)==(int32_t)0x80004003u);
 /* A key and a click on the video window are posted to the game window and consumed;
  * WM_CHAR, WM_PAINT and the wheel stay with the video window (Wine 10.0's list). */
 unsigned before=posted_count();
 assert(graph_mci_drain(1,0x0100,0x20,0x00390001));   /* WM_KEYDOWN, VK_SPACE */
 assert(graph_mci_drain(1,0x0201,0x0001,0x00050006)); /* WM_LBUTTONDOWN, MK_LBUTTON, (6,5) */
 assert(graph_mci_drain(1,0x00A1,2,0x00100010));      /* WM_NCLBUTTONDOWN, HTCAPTION */
 assert(graph_mci_drain(1,0x0021,game,0x02010001));   /* WM_MOUSEACTIVATE */
 assert(!graph_mci_drain(1,0x0102,' ',0x00390001));   /* WM_CHAR */
 assert(!graph_mci_drain(1,0x000F,0,0));              /* WM_PAINT */
 assert(!graph_mci_drain(1,0x020A,0x00780000,0));     /* WM_MOUSEWHEEL */
 assert(!graph_mci_drain(2,0x0100,0x20,0));            /* another window: no drain */
 assert(posted_count()==before+4);
 const struct posted want[4]={{game,0x0100,0x20,0x00390001},{game,0x0201,1,0x00050006},{game,0x00A1,2,0x00100010},{game,0x0021,game,0x02010001}};
 for(unsigned i=0;i<4;i++)assert(posts[before+i].window==want[i].window && posts[before+i].message==want[i].message &&
  posts[before+i].wp==want[i].wp && posts[before+i].lp==want[i].lp);
 /* Run; WM_ACTIVATEAPP while playing: GetState, Pause (focus lost), Run (focus back). */
 __atomic_store_n(&hold_play,1,__ATOMIC_RELEASE);
 assert(!METHOD(c,7,simple_fn)(c));
 int32_t state=-1;assert(!METHOD(c,10,state_fn)(c,10,&state) && state==2);
 assert(!METHOD(c,8,simple_fn)(c) && !METHOD(c,10,state_fn)(c,10,&state) && state==1);
 assert(!METHOD(c,7,simple_fn)(c) && !METHOD(c,10,state_fn)(c,10,&state) && state==2);
 /* The clip ends: the graph posts WM_USER+13; the handler drains GetEvent(0). */
 __atomic_store_n(&hold_play,0,__ATOMIC_RELEASE);
 for(unsigned i=0;i<400 && posted_count()==before+4;i++){struct timespec t={0,5000000};nanosleep(&t,0);}
 assert(posted_count()==before+5 && posts[before+4].window==game && posts[before+4].message==wm_graphnotify && !posts[before+4].lp);
 int32_t code=0;intptr_t a1=1,a2=1;unsigned events_seen=0;
 while(!METHOD(e,8,event_fn)(e,&code,&a1,&a2,0)){assert(code==1);events_seen++;assert(!METHOD(e,12,free_fn)(e,code,a1,a2));}
 assert(events_seen==1);
 /* EC_COMPLETE: the game stops the clip and releases the graph. */
 assert(!METHOD(c,9,simple_fn)(c) && !METHOD(c,10,state_fn)(c,10,&state) && state==0);
 /* NULL stops the forwarding: the key stays with the video window. */
 assert(!METHOD(w,31,drain_fn)(w,0) && prop_removes==1 && !drain_prop);
 assert(!METHOD(w,32,getdrain_fn)(w,&got) && !got);
 assert(!graph_mci_drain(1,0x0100,0x20,0x00390001) && posted_count()==before+5);
 assert(parents==parents0+1 && positions==positions0+1 && plays==plays0+1);
 METHOD(s,2,ref_fn)(s);METHOD(w,2,ref_fn)(w);METHOD(e,2,ref_fn)(e);METHOD(c,2,ref_fn)(c);METHOD(g,2,ref_fn)(g);
 puts("PASS GTA III PlayMovieInWindow sequence and IVideoWindow message drain");
}
int main(void){
 graph_mci_boundaries();
 assert(!DllCanUnloadNow());void *f=0,*g=0,*c=0,*s=0,*e=0,*w=0,*a=0;
 assert(!DllGetClassObject(&clsid,&factory,&f));assert(f && DllCanUnloadNow()==1);
 typedef int32_t (*create_fn)(void *,void *,const void *,void **);
 assert(!METHOD(f,3,create_fn)(f,0,&builder,&g));assert(g);
 assert(!METHOD(g,0,query_fn)(g,&control,&c));assert(!METHOD(g,0,query_fn)(g,&seeking,&s));assert(!METHOD(g,0,query_fn)(g,&events,&e));assert(!METHOD(g,0,query_fn)(g,&video,&w));assert(!METHOD(g,0,query_fn)(g,&basic_audio,&a));
 const WCHAR name[]={'f','i','x','t','u','r','e',0};typedef int32_t (*render_fn)(void *,const WCHAR *,const WCHAR *);
 assert(!METHOD(g,13,render_fn)(g,name,0));assert(open_calls==1);
 typedef int32_t (*putaudio_fn)(void *,int32_t);typedef int32_t (*getaudio_fn)(void *,int32_t *);
 assert(!METHOD(a,7,putaudio_fn)(a,-2000));assert(left_volume==100 && right_volume==100);
 assert(!METHOD(a,9,putaudio_fn)(a,10000));assert(left_volume==0 && right_volume==100);
 int32_t volume=0;assert(!METHOD(a,8,getaudio_fn)(a,&volume));assert(volume==-2000);
 int64_t length=0;typedef int32_t (*time_fn)(void *,int64_t *);assert(!METHOD(s,10,time_fn)(s,&length));assert(length==800000);
 int64_t to=200000;typedef int32_t (*seek_fn)(void *,int64_t *,uint32_t,int64_t *,uint32_t);assert(!METHOD(s,14,seek_fn)(s,&to,1,0,0));
 int64_t at=0;assert(!METHOD(s,12,time_fn)(s,&at));assert(at==to);
 typedef int32_t (*owner_fn)(void *,uintptr_t);assert(!METHOD(w,29,owner_fn)(w,42));
 typedef int32_t (*visible_fn)(void *,int32_t);assert(!METHOD(w,19,visible_fn)(w,1));
 typedef int32_t (*putpos_fn)(void *,int32_t,int32_t,int32_t,int32_t);assert(!METHOD(w,39,putpos_fn)(w,3,4,320,200));
 int32_t x,y,cx,cy;typedef int32_t (*getpos_fn)(void *,int32_t *,int32_t *,int32_t *,int32_t *);assert(!METHOD(w,40,getpos_fn)(w,&x,&y,&cx,&cy));assert(x==3 && y==4 && cx==320 && cy==200);
 typedef int32_t (*simple_fn)(void *);assert(!METHOD(c,7,simple_fn)(c));
 int32_t code=0;typedef int32_t (*wait_fn)(void *,int32_t,int32_t *);assert(!METHOD(e,9,wait_fn)(e,1000,&code));assert(code==1);
 assert(parents==1 && visible==1 && positions==1 && plays==1);
 /* A selected stop inside the final frame crosses the real MCI converter. */
 to=0;int64_t stop=790000;
 assert(!METHOD(s,14,seek_fn)(s,&to,1,&stop,1));
 assert(!METHOD(c,7,simple_fn)(c));
 assert(!METHOD(e,9,wait_fn)(e,1000,&code) && code==1);
 assert(plays==2);

 const WCHAR sound[]={'f','i','x','t','u','r','e','a',0};
 assert(!METHOD(g,13,render_fn)(g,sound,0));assert(open_calls==2 && close_calls==1);
 assert(METHOD(w,29,owner_fn)(w,42)==(int32_t)0x80004002u);
 assert(METHOD(w,19,visible_fn)(w,1)==(int32_t)0x80004002u);
 assert(!METHOD(a,7,putaudio_fn)(a,-1000));
 assert(!METHOD(s,10,time_fn)(s,&length) && length==800000);
 assert(!METHOD(c,7,simple_fn)(c));assert(!METHOD(e,9,wait_fn)(e,1000,&code));assert(code==1);
 assert(parents==1 && visible==1 && positions==1 && plays==3);
 paused_bounds(g,c,s,e);
 assert(!METHOD(g,13,render_fn)(g,name,0));
 paused_bounds(g,c,s,e);
 METHOD(a,2,ref_fn)(a);METHOD(w,2,ref_fn)(w);METHOD(e,2,ref_fn)(e);METHOD(s,2,ref_fn)(s);METHOD(c,2,ref_fn)(c);METHOD(g,2,ref_fn)(g);METHOD(f,2,ref_fn)(f);
 assert(!DllCanUnloadNow());assert(allocated==0 && close_calls==3);puts("PASS ActiveMovie COM graph render/seek/run/event/window/lifecycle");
 f=0;assert(!DllGetClassObject(&clsid,&factory,&f));gta3_movie(f);METHOD(f,2,ref_fn)(f);
 assert(!DllCanUnloadNow() && allocated==0 && close_calls==4);return 0;
}
