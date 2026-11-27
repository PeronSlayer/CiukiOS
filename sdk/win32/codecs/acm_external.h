/* Private process-local foreign ACM manager. Original LGPL-2.1-or-later.
 * Win32 acmDriverAdd entries are local even with DRIVERADDF_GLOBAL; registry
 * discovery and the stock codecs are global. See Microsoft acmDriverAdd,
 * acmDriverEnum and acmDriverPriority contracts. */
#include "driver.h"
static struct cc_external_driver foreign_audio[16];
static struct {
  uintptr_t token;
  struct cc_external_instance instance;
  unsigned streams, pending;
} foreign_handles[32];
static uint32_t foreign_serial;
/* fx-bc-ax9: CCITT G.711 (6) joins the stock drivers. */
#define BUILTIN_COUNT 5u
static const uintptr_t builtin_ids[BUILTIN_COUNT]={49,17,2,6,1};
static uint32_t builtin_priority[BUILTIN_COUNT]={1,2,3,4,5},builtin_disabled[BUILTIN_COUNT];
static uintptr_t defer_owner;
static unsigned defer_depth,notify_pending;
static void external_scan(void);
static struct cc_external_driver *external_id(uintptr_t id) {
  for(unsigned i=0;i<16;i++)if(foreign_audio[i].token==id && id &&
      !foreign_audio[i].loading)return &foreign_audio[i];
  return 0;
}
static int external_handle(uintptr_t h) {
  for(unsigned i=0;i<32;i++)if(h && foreign_handles[i].token==h &&
      !foreign_handles[i].instance.opening && !foreign_handles[i].instance.closing)
    return (int)i;
  return -1;
}
static uintptr_t external_token(unsigned bits,unsigned slot,uint32_t base) {
  foreign_serial=(foreign_serial+1)&0xfffffu;if(!foreign_serial)foreign_serial=1;
  return base|(foreign_serial<<bits)|slot;
}
static void external_reap(void) {
  cc_reap_queries();
  for(unsigned i=0;i<32;i++)if(foreign_handles[i].pending &&
      cc_driver_close(&foreign_handles[i].instance))
    cc_zero(&foreign_handles[i],sizeof(foreign_handles[i]));
}
static void external_discard(unsigned h) {
  if(cc_driver_close(&foreign_handles[h].instance))
    cc_zero(&foreign_handles[h],sizeof(foreign_handles[h]));
  else foreign_handles[h].pending=1;
}
static void external_notify(void) {
  notify_pending=1;
  if(defer_depth)return;
  notify_pending=0;
#ifdef W32_HOST_MODEL
  if(!GetModuleHandleA || !GetProcAddress)return;
#endif
  typedef int (W32API *post_fn)(uintptr_t,uint32_t,uintptr_t,uintptr_t);
  post_fn post=(post_fn)cc_module_proc("user32.dll","PostMessageA");
  if(!post)return;
  uintptr_t windows[16];uint32_t messages[16];unsigned count=0;
  for(unsigned n=0;n<16;n++)if(foreign_audio[n].notify_window && !foreign_audio[n].disabled) {
    windows[count]=foreign_audio[n].notify_window;messages[count++]=foreign_audio[n].notify_message;
  }
  for(unsigned n=0;n<count;n++) {
    unsigned depth=cc_suspend();post(windows[n],messages[n],0,0);cc_resume(depth);
  }
}
/* Dense, real global priority values, including the four stock drivers. */
static unsigned external_globals(uintptr_t ids[CC_ACM_IDS],uint32_t priorities[CC_ACM_IDS]) {
  unsigned count=0;
  for(unsigned n=0;n<BUILTIN_COUNT;n++){ids[count]=builtin_ids[n];priorities[count++]=builtin_priority[n];}
  for(unsigned n=0;n<16;n++)if(foreign_audio[n].token && foreign_audio[n].proc &&
      !foreign_audio[n].loading && !foreign_audio[n].local) {
    ids[count]=foreign_audio[n].token;priorities[count++]=foreign_audio[n].priority;
  }
  for(unsigned n=1;n<count;n++) {
    uintptr_t id=ids[n];uint32_t priority=priorities[n];unsigned at=n;
    while(at && priorities[at-1]>priority){ids[at]=ids[at-1];priorities[at]=priorities[at-1];at--;}
    ids[at]=id;priorities[at]=priority;
  }
  return count;
}
static unsigned external_priority(uintptr_t id) {
  struct cc_external_driver *d=external_id(id);if(d)return d->local ? 0 : d->priority;
  for(unsigned n=0;n<BUILTIN_COUNT;n++)if(id==builtin_ids[n])return builtin_priority[n];
  return 0;
}
static int external_disabled(uintptr_t id) {
  struct cc_external_driver *d=external_id(id);if(d)return d->disabled!=0;
  for(unsigned n=0;n<BUILTIN_COUNT;n++)if(id==builtin_ids[n])return builtin_disabled[n]!=0;
  return 1;
}
static void external_reorder(uintptr_t id,uint32_t priority) {
  uintptr_t ids[CC_ACM_IDS];uint32_t priorities[CC_ACM_IDS];unsigned count=external_globals(ids,priorities),from=0;
  while(from<count && ids[from]!=id)from++;
  if(from==count)return;
  unsigned to=priority>=count ? count-1 : priority-1;
  if(from<to)for(unsigned n=from;n<to;n++)ids[n]=ids[n+1];
  else for(unsigned n=from;n>to;n--)ids[n]=ids[n-1];
  ids[to]=id;
  for(unsigned n=0;n<count;n++) {
    struct cc_external_driver *d=external_id(ids[n]);
    if(d)d->priority=n+1;
    else for(unsigned b=0;b<BUILTIN_COUNT;b++)if(builtin_ids[b]==ids[n])builtin_priority[b]=n+1;
  }
}
static void external_normalize(void) {
  uintptr_t ids[CC_ACM_IDS];uint32_t priorities[CC_ACM_IDS];unsigned count=external_globals(ids,priorities);
  for(unsigned n=0;n<count;n++) {
    struct cc_external_driver *d=external_id(ids[n]);
    if(d)d->priority=n+1;
    else for(unsigned b=0;b<BUILTIN_COUNT;b++)if(builtin_ids[b]==ids[n])builtin_priority[b]=n+1;
  }
}
static unsigned external_snapshot(uintptr_t ids[CC_ACM_IDS],uint32_t supports[CC_ACM_IDS],uint32_t flags) {
  unsigned count=0;
  if(!(flags&0x40000000u))for(unsigned n=0;n<16;n++) {
    struct cc_external_driver *d=&foreign_audio[n];
    if(d->proc && !d->loading && d->local && (!d->disabled || (flags&0x80000000u))) {
      ids[count]=d->token;supports[count++]=1|0x40000000u|(d->disabled ? 0x80000000u : 0);
    }
  }
  uintptr_t global[CC_ACM_IDS];uint32_t priorities[CC_ACM_IDS];unsigned globals=external_globals(global,priorities);
  for(unsigned n=0;n<globals;n++) {
    int disabled=external_disabled(global[n]);if(disabled && !(flags&0x80000000u))continue;
    ids[count]=global[n];supports[count++]=(global[n]==1 ? 2u : 1u)|(disabled ? 0x80000000u : 0);
  }
  return count;
}
static uintptr_t external_search_next(unsigned index) {
  uintptr_t ids[CC_ACM_IDS];uint32_t supports[CC_ACM_IDS];external_scan();
  unsigned count=external_snapshot(ids,supports,0);return index<count ? ids[index] : 0;
}
uintptr_t cc_acm_search_next(unsigned index) {
  CC_GUARD;return external_search_next(index);
}
int cc_acm_external(uintptr_t id) {
  CC_GUARD;struct cc_external_driver *d=external_id(id);
  return (d && d->proc) || external_handle(id)>=0;
}
uintptr_t cc_acm_external_next(unsigned index) {
  CC_GUARD;
  for(unsigned n=0;n<CC_ACM_IDS;n++) {
    uintptr_t id=external_search_next(n);if(!id)break;
    if(external_id(id) && !index--)return id;
  }
  return 0;
}
uint32_t cc_acm_external_support(uintptr_t id) {
  CC_GUARD;
  int h=external_handle(id);
  struct cc_external_driver *d=h>=0 ? foreign_handles[h].instance.driver : external_id(id);
  return d ? (d->local ? 0x40000000u : 0)|(d->disabled ? 0x80000000u : 0) : 0;
}
intptr_t cc_acm_external_message(uintptr_t id,uint32_t message,uintptr_t a,uintptr_t b) {
  CC_GUARD;
  int h=external_handle(id);
  if(h>=0)return cc_driver_send(&foreign_handles[h].instance,message,a,b);
  struct cc_external_driver *d=external_id(id);
  if(!d || !d->proc)return 5;
  return cc_driver_query(d,0,message,a,b,3);
}
uint32_t W32API acmDriverAddA(uintptr_t *out,void *module,uintptr_t value,
                             uint32_t priority,uint32_t flags) {
  CC_GUARD;(void)module;
  if(!out)return CC_INVALID;
  *out=0;
  unsigned kind=flags&7;
  if((flags&~15u) || (kind!=3 && kind!=1 && kind!=4) || (kind==4 && (flags&8)))return 10;
  if((kind!=4 && priority) || !value)return CC_INVALID;
  char path[260];const char *alias=kind==1 ? (void *)value : 0;
  if(kind==1) {
    if(!cc_driver_registered((void *)value,path))return CC_INVALID;
    value=(uintptr_t)path;
  }
  external_reap();
  for(unsigned i=0;i<16;i++)if(!foreign_audio[i].token && !foreign_audio[i].loading) {
    struct cc_external_driver *d=&foreign_audio[i];
    d->token=external_token(4,i,0x40000000u);d->type=CC_FOUR('a','u','d','c');d->local=1;
    if(alias)for(unsigned n=0;n<259 && alias[n];n++)d->registry_alias[n]=(uint8_t)alias[n];
    if(kind==4){d->notify_window=value;d->notify_message=priority;}
    else if(!cc_driver_install(d,value,kind==3,0))return 3;
    *out=d->token;return 0;
  }
  return 7;
}
uint32_t W32API acmDriverAddW(uintptr_t *out,void *module,uintptr_t value,
                             uint32_t priority,uint32_t flags) {
  CC_GUARD;
  if((flags&7u)==1) {
    char name[260];const WCHAR *wide=(void *)value;
    if(!wide)return CC_INVALID;
    unsigned n=0;
    for(;n<259 && wide[n];n++){if(wide[n]>127)return CC_INVALID;name[n]=(char)wide[n];}
    if(wide[n])return CC_INVALID;name[n]=0;
    return acmDriverAddA(out,module,(uintptr_t)name,priority,flags);
  }
  return acmDriverAddA(out,module,value,priority,flags);
}
static void external_registered(const char *name,const char *path) {
  static const char prefix[]="msacm.";
  for(unsigned i=0;i<6;i++)if(!name[i] || (name[i]|32)!=prefix[i])return;
  /* One installed alias can be mirrored in NT/compatibility Drivers32,
   * SYSTEM.INI and MediaResources. Preserve the first source's precedence. */
  for(unsigned i=0;i<16;i++)if(!foreign_audio[i].local && foreign_audio[i].registry_alias[0]) {
    unsigned n=0;for(;name[n] && foreign_audio[i].registry_alias[n];n++)
      if(cl_fold((uint8_t)name[n])!=cl_fold(foreign_audio[i].registry_alias[n]))break;
    if(!name[n] && !foreign_audio[i].registry_alias[n])return;
  }
  for(unsigned i=0;i<16;i++)if(!foreign_audio[i].token && !foreign_audio[i].loading) {
    struct cc_external_driver *d=&foreign_audio[i];
    d->token=external_token(4,i,0x40000000u);d->type=CC_FOUR('a','u','d','c');
    for(unsigned n=0;n<259 && name[n];n++)d->registry_alias[n]=(uint8_t)name[n];
    if(!cc_driver_install(d,(uintptr_t)path,0,0))return;
    uintptr_t ids[CC_ACM_IDS];uint32_t priorities[CC_ACM_IDS];unsigned count=external_globals(ids,priorities);
    d->priority=count; /* Default after the installed stock drivers. */
    return;
  }
}
static void external_scan(void) {
  static int scanned;
  if(scanned)return;scanned=1;
  cc_driver_visit(external_registered);
}
uint32_t W32API acmDriverRemove(uintptr_t id,uint32_t flags) {
  CC_GUARD;
  struct cc_external_driver *d=external_id(id);
  if(!d)return 5;
  if(flags)return CC_INVALID;
  d->users++;external_reap();d->users--;
  if(d->users)return 33;
  int global=!d->local;
  if(d->proc)cc_driver_remove(d);else cc_zero(d,sizeof(*d));
  if(global){external_normalize();external_notify();}
  return 0;
}
uint32_t W32API acmDriverPriority(uintptr_t id,uint32_t priority,uint32_t flags) {
  CC_GUARD;
  if((flags&~0x30003u) || (flags&3)==3 || (flags&0x30000u)==0x30000u)return 10;
  if(flags&0x30000u) {
    if(id || priority || (flags&3))return CC_INVALID;
    uintptr_t self=cc_thread();
    if(defer_depth && defer_owner!=self)return 4;
    if(flags&0x10000u){defer_owner=self;defer_depth++;return 0;}
    if(!defer_depth)return CC_INVALID;
    if(!--defer_depth){defer_owner=0;if(notify_pending)external_notify();}
    return 0;
  }
  external_scan();
  struct cc_external_driver *d=external_id(id);unsigned builtin=BUILTIN_COUNT;
  for(unsigned n=0;n<BUILTIN_COUNT;n++)if(builtin_ids[n]==id)builtin=n;
  if(!d && builtin==BUILTIN_COUNT)return 5;
  if(d && d->local && priority)return CC_NOTSUPPORTED;
  uint32_t *disabled=d ? &d->disabled : &builtin_disabled[builtin];
  uint32_t before=*disabled,old=external_priority(id);
  if(flags&1)*disabled=0;
  if(flags&2)*disabled=1;
  if(priority)external_reorder(id,priority);
  if((!d || !d->local) && (before!=*disabled || old!=external_priority(id)))external_notify();
  return 0;
}
static uint32_t external_open(uintptr_t *out,struct cc_external_driver *d) {
  if(!d || !d->proc || d->disabled || d->loading)return 3;
  d->users++;external_reap();d->users--;
  for(unsigned i=0;i<32;i++)if(!foreign_handles[i].token) {
    foreign_handles[i].token=external_token(5,i,0x50000000u);
    if(!cc_driver_open(&foreign_handles[i].instance,d,0)) {
      cc_zero(&foreign_handles[i],sizeof(foreign_handles[i]));return 3;
    }
    foreign_handles[i].streams=0;
    *out=foreign_handles[i].token;return 0;
  }
  return 7;
}
