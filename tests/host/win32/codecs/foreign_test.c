/* Authored installable-codec peer, implementing Windows DriverProc messages. */
#include "codec.h"
#include <assert.h>
#include <stdbool.h>
#include <stdatomic.h>
#include <pthread.h>
#include <time.h>
#include <stdio.h>
#include <string.h>
typedef intptr_t (W32API *procedure)(uintptr_t,uintptr_t,uint32_t,uintptr_t,uintptr_t);
uint32_t W32API acmDriverAddA(uintptr_t *,void *,uintptr_t,uint32_t,uint32_t);
uint32_t W32API acmDriverAddW(uintptr_t *,void *,uintptr_t,uint32_t,uint32_t);
uint32_t W32API acmDriverRemove(uintptr_t,uint32_t);
uint32_t W32API acmDriverPriority(uintptr_t,uint32_t,uint32_t);
uint32_t W32API acmDriverEnum(int (W32API *)(uintptr_t,uintptr_t,uint32_t),uintptr_t,uint32_t);
uint32_t W32API acmMetrics(uintptr_t,uint32_t,uint32_t *);
uint32_t W32API acmDriverOpen(uintptr_t *,uintptr_t,uint32_t);
uint32_t W32API acmDriverClose(uintptr_t,uint32_t);
uint32_t W32API acmDriverID(uintptr_t,uintptr_t *,uint32_t);
intptr_t W32API acmDriverMessage(uintptr_t,uint32_t,uintptr_t,uintptr_t);
uint32_t W32API acmStreamOpen(uintptr_t *,uintptr_t,const struct cc_wave *,const struct cc_wave *,void *,uintptr_t,uintptr_t,uint32_t);
uint32_t W32API acmStreamClose(uintptr_t,uint32_t);
uint32_t W32API acmStreamReset(uintptr_t,uint32_t);
uint32_t W32API acmStreamSize(uintptr_t,uint32_t,uint32_t *,uint32_t);
uint32_t W32API acmStreamPrepareHeader(uintptr_t,struct cc_acm_header *,uint32_t);
uint32_t W32API acmStreamUnprepareHeader(uintptr_t,struct cc_acm_header *,uint32_t);
uint32_t W32API acmStreamConvert(uintptr_t,struct cc_acm_header *,uint32_t);
uintptr_t W32API ICOpen(uint32_t,uint32_t,uint32_t);
uintptr_t W32API ICOpenFunction(uint32_t,uint32_t,uint32_t,procedure);
int32_t W32API ICClose(uintptr_t);
intptr_t W32API ICSendMessage(uintptr_t,uint32_t,uintptr_t,uintptr_t);
int W32API ICInstall(uint32_t,uint32_t,uintptr_t,const char *,uint32_t);
int W32API ICRemove(uint32_t,uint32_t,uint32_t);
int W32API ICInfo(uint32_t,uint32_t,struct cc_icinfo *);
static _Atomic unsigned loads,frees,opens,closes,prepared,unprepared,resets,converted,unloaded,modules;
static _Atomic bool fail_load;
static unsigned refuse_close,stream_closes,notifications;
static _Atomic unsigned registry_opens;
static uintptr_t reenter_id,nested_handle,reenter_close_handle;
static unsigned reenter_kind;
static _Thread_local unsigned recursion;
static _Atomic bool overlap;
static pthread_mutex_t peer_lock=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t peer_cond=PTHREAD_COND_INITIALIZER;
static unsigned arrivals;
static uintptr_t live_instances[128];
static void opened(uintptr_t handle) {
  pthread_mutex_lock(&peer_lock);
  unsigned free_slot=128;
  for(unsigned n=0;n<128;n++) {
    assert(live_instances[n]!=handle);
    if(!live_instances[n])free_slot=n;
  }
  assert(free_slot<128);live_instances[free_slot]=handle;
  if(overlap) {
    arrivals++;pthread_cond_broadcast(&peer_cond);
    struct timespec until;assert(timespec_get(&until,TIME_UTC)==TIME_UTC);until.tv_sec+=5;
    while(arrivals<2)assert(!pthread_cond_timedwait(&peer_cond,&peer_lock,&until));
  }
  pthread_mutex_unlock(&peer_lock);
}
static void closed(uintptr_t handle) {
  pthread_mutex_lock(&peer_lock);
  unsigned n=0;while(n<128 && live_instances[n]!=handle)n++;
  assert(n<128);live_instances[n]=0;
  pthread_mutex_unlock(&peer_lock);
}
static intptr_t W32API peer(uintptr_t id,uintptr_t handle,uint32_t message,uintptr_t a,uintptr_t b) {
  if(message==1){loads++;return !fail_load;}
  if(message==2 || message==5) {
    if(message==5 && reenter_close_handle)assert(ICClose(reenter_close_handle)==CC_BADHANDLE);
    return 1;
  }
  if(message==6){frees++;return 1;}
  if(message==3) {
    struct open_descriptor {uint32_t size,type,handler,version,flags,error;
      const WCHAR *section,*alias;uint32_t devnode;};
    const struct open_descriptor *o=(void *)b;
    assert(!a && o && o->size==sizeof(*o));
    if(o->section) {
      static const char section[]="Drivers32",alias[]="msacm.test";
      assert(o->type==CC_FOUR('a','u','d','c') && o->alias);
      for(unsigned n=0;n<sizeof(section);n++)assert(o->section[n]==(uint8_t)section[n]);
      for(unsigned n=0;n<sizeof(alias);n++)assert(o->alias[n]==(uint8_t)alias[n]);
      registry_opens++;
    } else assert(!o->alias);
    opened(handle);opens++;
    if(reenter_kind && !recursion++) {
      if(reenter_kind==1)assert(!acmDriverOpen(&nested_handle,reenter_id,0));
      else nested_handle=ICOpen(CC_FOUR('v','i','d','c'),(uint32_t)reenter_id,2);
      assert(nested_handle);
    }
    if(reenter_kind)recursion--;
    return 42;
  }
  assert(id==42);
  if(message==4){if(refuse_close){refuse_close--;return 0;}closed(handle);closes++;return 1;}
  if(message==0x5002) {
    struct cc_icinfo *info=(void *)a;assert(b==sizeof(*info));
    info->type=CC_FOUR('v','i','d','c');info->handler=CC_FOUR('t','e','s','t');
    return sizeof(*info);
  }
  if(message==0x500a)return a==123 ? 77 : 0; /* live configuration route */
  struct cc_drvstream *stream=(void *)a;
  if(message>=0x604c && message<=0x6052)assert(stream && stream->size==sizeof(*stream));
  if(message==0x604c) {
    if(stream->src->tag!=0x7777 || stream->dst->tag!=1)return CC_NOTPOSSIBLE;
    stream->driver=0xabcd;return 0;
  }
  if(message==0x604d){assert(stream->driver==0xabcd);stream_closes++;return 0;}
  if(message==0x604e){struct cc_drvsize *size=(void *)b;assert(size->size==16);
    if(size->flags)size->src=size->dst/2;else size->dst=size->src*2;return 0;}
  if(message==0x6050){resets++;return 0;}
  if(message==0x6051){prepared++;return 0;}
  if(message==0x6052){unprepared++;return 0;}
  if(message==0x604f) {
    struct cc_acm_header *h=(void *)b;
    assert(stream->driver==0xabcd && h->reserved[0]==0x30);
    assert(h->src_len==4 && h->dst_len>=8);
    for(unsigned i=0;i<4;i++){h->dst[i*2]=h->src[i];h->dst[i*2+1]=0;}
    h->src_used=4;h->dst_used=8;converted++;return 0;
  }
  return CC_NOTSUPPORTED;
}
static int32_t W32API key_open(uintptr_t root,const char *path,uint32_t o,uint32_t access,uintptr_t *key) {
  assert(root==0x80000002u && !o && access==1);
  if(!strstr(path,"Drivers32"))return 2; /* Absent Win98 metadata key. */
  *key=strstr(path,"Windows NT") ? 9 : 10;return 0;
}
static int32_t W32API key_query(uintptr_t key,const char *name,uint32_t *reserved,uint32_t *type,uint8_t *out,uint32_t *n) {
  assert(key==9 && !reserved && !strcmp(name,"msacm.test") && *n>=14);
  memcpy(out,"fakeaudio.dll",14);*n=14;*type=1;return 0;
}
static int32_t W32API key_close(uintptr_t key){assert(key==9 || key==10);return 0;}
static int32_t W32API key_enum(uintptr_t key,uint32_t index,char *name,uint32_t *names,
    uint32_t *reserved,uint32_t *type,uint8_t *out,uint32_t *bytes) {
  assert((key==9 || key==10) && !reserved);
  if(key==10 || index)return 259;
  assert(*names>=11 && *bytes>=14);memcpy(name,"msacm.test",11);*names=10;
  memcpy(out,"fakeaudio.dll",14);*bytes=14;*type=1;return 0;
}
static int W32API post(uintptr_t window,uint32_t message,uintptr_t a,uintptr_t b) {
  assert(window==0x1234 && message==0x4567 && !a && !b);notifications++;return 1;
}
void *W32API GetModuleHandleA(const char *name) {return !strcmp(name,"user32.dll") ? (void *)4 : 0;}
void *W32API LoadLibraryA(const char *name) {
  if(!strcmp(name,"advapi32.dll")){modules++;return (void *)2;}
  if(!strcmp(name,"fakevideo.dll") || !strcmp(name,"fakeaudio.dll")){modules++;return (void *)3;}
  return 0;
}
void *W32API LoadLibraryW(const WCHAR *name){(void)name;modules++;return (void *)3;}
void *W32API GetProcAddress(void *module,const char *name) {
  if(module==(void *)3){assert(!strcmp(name,"DriverProc"));return (void *)peer;}
  if(module==(void *)4){assert(!strcmp(name,"PostMessageA"));return (void *)post;}
  assert(module==(void *)2);
  if(!strcmp(name,"RegOpenKeyExA"))return (void *)key_open;
  if(!strcmp(name,"RegQueryValueExA"))return (void *)key_query;
  if(!strcmp(name,"RegEnumValueA"))return (void *)key_enum;
  if(!strcmp(name,"RegCloseKey"))return (void *)key_close;
  return 0;
}
int W32API FreeLibrary(void *module){assert(module==(void *)2 || module==(void *)3);unloaded++;return 1;}
struct enumeration {uintptr_t ids[20];uint32_t support[20];unsigned count;};
static int W32API collect(uintptr_t id,uintptr_t user,uint32_t support) {
  struct enumeration *e=(void *)user;assert(e->count<20);
  e->ids[e->count]=id;e->support[e->count++]=support;return 1;
}
static struct enumeration enumerate(uint32_t flags) {
  struct enumeration e={0};assert(!acmDriverEnum(collect,(uintptr_t)&e,flags));return e;
}
static void *defer_other_thread(void *unused) {
  (void)unused;assert(acmDriverPriority(0,0,0x10000)==4);return 0;
}
static uintptr_t global_driver;
static void priorities(uintptr_t local) {
  struct enumeration e=enumerate(0);assert(e.count==7 && e.ids[0]==local); /* fx-bc-ax9: five stock drivers */
  assert(e.support[0]==0x40000001u);
  e=enumerate(0x40000000u);assert(e.count==6 && e.ids[0]==49);
  global_driver=e.ids[5];assert(global_driver!=local && global_driver>49);
  assert(acmDriverPriority(local,1,0)==CC_NOTSUPPORTED);
  assert(!acmDriverPriority(local,0,2));e=enumerate(0);assert(e.count==6);
  e=enumerate(0x80000000u);assert(e.count==7 && e.ids[0]==local && e.support[0]==0xc0000001u);
  assert(!acmDriverPriority(local,0,1));
  uintptr_t notify=0;assert(!acmDriverAddA(&notify,0,0x1234,0x4567,4));
  assert(acmDriverPriority(notify,1,0)==CC_NOTSUPPORTED);
  assert(!acmDriverPriority(0,0,0x10000) && !acmDriverPriority(0,0,0x10000));
  pthread_t t;assert(!pthread_create(&t,0,defer_other_thread,0) && !pthread_join(t,0));
  assert(!acmDriverPriority(global_driver,1,0));
  uint32_t priority=0;assert(!acmMetrics(global_driver,101,&priority) && priority==1);
  e=enumerate(0x40000000u);assert(e.ids[0]==global_driver);
  assert(!acmDriverPriority(global_driver,0,2));
  e=enumerate(0xc0000000u);assert(e.ids[0]==global_driver && e.support[0]==0x80000001u);
  assert(!acmDriverPriority(global_driver,0,1) && !notifications);
  assert(!acmDriverPriority(0,0,0x20000) && !notifications);
  assert(!acmDriverPriority(0,0,0x20000) && notifications==1);
  assert(acmDriverPriority(0,0,0x20000)==CC_INVALID);
  assert(!acmDriverPriority(global_driver,UINT32_MAX,0));
  e=enumerate(0x40000000u);assert(e.ids[5]==global_driver && notifications==2);
  assert(!acmDriverRemove(notify,0));
}
struct job {uintptr_t driver,handle;unsigned video;};
static void *open_thread(void *arg) {
  struct job *j=arg;
  if(j->video)j->handle=ICOpen(CC_FOUR('v','i','d','c'),(uint32_t)j->driver,2);
  else assert(!acmDriverOpen(&j->handle,j->driver,0));
  assert(j->handle);return 0;
}
static void concurrent_opens(uintptr_t id,unsigned video) {
  arrivals=0;overlap=true;
  struct job jobs[2]={{id,0,video},{id,0,video}};pthread_t threads[2];
  for(unsigned n=0;n<2;n++)assert(!pthread_create(&threads[n],0,open_thread,&jobs[n]));
  for(unsigned n=0;n<2;n++)assert(!pthread_join(threads[n],0));
  overlap=false;assert(jobs[0].handle!=jobs[1].handle);
  for(unsigned n=0;n<2;n++) {
    if(video)assert(!ICClose(jobs[n].handle));else assert(!acmDriverClose(jobs[n].handle,0));
  }
}
static void reentrant_opens(uintptr_t id,unsigned video) {
  reenter_id=id;reenter_kind=video ? 2 : 1;nested_handle=0;
  uintptr_t outer=0;
  if(video)outer=ICOpen(CC_FOUR('v','i','d','c'),(uint32_t)id,2);
  else assert(!acmDriverOpen(&outer,id,0));
  reenter_kind=0;assert(outer && nested_handle && outer!=nested_handle);
  if(video){assert(!ICClose(outer));assert(!ICClose(nested_handle));}
  else {assert(!acmDriverClose(outer,0));assert(!acmDriverClose(nested_handle,0));}
}
int main(void) {
  setvbuf(stdout,NULL,_IONBF,0);
  uintptr_t id=0,h=0,s=0;uint32_t size;
  fail_load=true;assert(acmDriverAddA(&id,0,(uintptr_t)peer,0,3)==3 && !id);
  fail_load=false;assert(!acmDriverAddA(&id,0,(uintptr_t)peer,0,3) && id);
  priorities(id);reentrant_opens(id,0);concurrent_opens(id,0);
  assert(!acmDriverOpen(&h,id,0) && h!=id);
  uintptr_t copy=0;assert(!acmDriverID(h,&copy,0) && copy==id);
  assert(acmDriverRemove(id,0)==33);
  assert(acmDriverMessage(h,0x500a,123,0)==77);
  struct cc_wave from={.tag=0x7777,.channels=1,.rate=8000,.average=8000,.align=1,.bits=8},
      to={.tag=1,.channels=1,.rate=8000,.average=16000,.align=2,.bits=16};
  assert(!acmStreamOpen(0,h,&from,&to,0,0,0,1));
  assert(!acmStreamOpen(&s,h,&from,&to,0,0,0,0));
  assert(acmDriverClose(h,0)==33 && !acmDriverID(s,&copy,0) && copy==id);
  assert(!acmStreamSize(s,4,&size,0) && size==8);
  assert(!acmStreamSize(s,8,&size,1) && size==4);
  uint8_t input[]={1,2,3,4},output[8]={0};
  struct cc_acm_header header={.size=sizeof(header),.src=input,.src_len=4,.dst=output,.dst_len=8};
  assert(!acmStreamPrepareHeader(s,&header,0) && prepared==1);
  assert(acmStreamClose(s,0)==33);
  assert(!acmStreamConvert(s,&header,0x30) && header.src_used==4 && header.dst_used==8);
  assert(!memcmp(output,(uint8_t[]){1,0,2,0,3,0,4,0},8) && converted==1);
  assert(!acmStreamReset(s,0) && resets==1);
  assert(!acmStreamUnprepareHeader(s,&header,0) && unprepared==1);
  assert(!acmStreamClose(s,0) && !acmDriverClose(h,0));
  assert(acmDriverClose(h,0)==5);
  assert(!acmDriverPriority(id,0,2));assert(acmDriverOpen(&h,id,0)==3);
  assert(!acmDriverPriority(id,0,1));
  assert(!acmStreamOpen(&s,0,&from,&to,0,0,0,0)); /* mapper finds local driver */
  unsigned stream_closed=stream_closes;
  refuse_close=1;assert(acmStreamClose(s,0)==3 && stream_closes==stream_closed+1);
  assert(acmStreamSize(s,1,&size,0)==5 && acmDriverRemove(id,0)==33);
  assert(!acmStreamClose(s,0) && stream_closes==stream_closed+1);
  assert(!acmDriverOpen(&h,id,0));refuse_close=1;
  assert(acmDriverClose(h,0)==3 && !acmDriverID(h,&copy,0) && copy==id);
  assert(!acmDriverClose(h,0));
  refuse_close=2;assert(acmDriverMessage(id,0x500a,123,0)==3);
  assert(acmDriverRemove(id,0)==33); /* Refused query close retains its exact HDRVR. */
  assert(!acmDriverRemove(id,0) && acmDriverRemove(id,0)==5);
  assert(!acmDriverOpen(&h,global_driver,0) && registry_opens);
  assert(!acmDriverClose(h,0));
  assert(!acmDriverRemove(global_driver,0));
  assert(!acmDriverAddA(&id,0,(uintptr_t)"msacm.test",0,1));
  assert(!acmDriverOpen(&h,id,0));assert(!acmDriverClose(h,0));
  assert(!acmDriverRemove(id,0) && unloaded==modules);
  unsigned type=CC_FOUR('v','i','d','c'),kind=CC_FOUR('t','e','s','t');
  assert(ICInstall(type,kind,(uintptr_t)"fakevideo.dll",0,2));
  assert(!ICInstall(type,kind,(uintptr_t)peer,0,1));
  reentrant_opens(kind,1);concurrent_opens(kind,1);
  struct cc_icinfo info;refuse_close=2;assert(!ICInfo(type,kind,&info));
  assert(!ICRemove(type,kind,0)); /* Still refuses the retained query. */
  assert(ICInfo(type,kind,&info) && info.handler==kind);
  h=ICOpen(type,kind,2);assert(h && !ICRemove(type,kind,0));
  assert(ICSendMessage(h,0x500a,123,0)==77);
  refuse_close=1;assert(ICClose(h)==CC_ERROR && !ICRemove(type,kind,0));
  assert(!ICClose(h) && ICRemove(type,kind,0) && !ICRemove(type,kind,0));
  h=ICOpenFunction(type,kind,2,peer);assert(h);
  reenter_close_handle=h;assert(!ICClose(h));reenter_close_handle=0;
  for(unsigned n=0;n<128;n++)assert(!live_instances[n]);
  assert(loads==frees+1 && opens==closes && prepared==unprepared && unloaded==modules);
  puts("PASS foreign ACM/VfW: function/DLL/registry install, real DriverProc dispatch, mapper, immutable instances, prepare/convert/reset, configuration, busy/stale handles, module lifetime, local/global priorities, batched notifications, refused-close retry, reentrant and concurrent opens");
}
