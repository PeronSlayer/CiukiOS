/* Private installable codec lifecycle. Original code, LGPL-2.1-or-later.
 * DriverProc contracts: Windows multimedia DDK, Wine 10.0 msacmdrv.h/vfw.h.
 * Each codec manager DLL owns its own bounded process-local table. */
#ifndef CIUKI_CODEC_DRIVER_H
#define CIUKI_CODEC_DRIVER_H
typedef intptr_t (W32API *cc_driver_proc)(uintptr_t, uintptr_t, uint32_t,
                                         uintptr_t, uintptr_t);
extern void *W32API GetModuleHandleA(const char *);
extern void *W32API LoadLibraryA(const char *);
extern void *W32API LoadLibraryW(const WCHAR *);
extern void *W32API GetProcAddress(void *, const char *);
extern int W32API FreeLibrary(void *);
#ifdef W32_HOST_MODEL
#pragma weak GetModuleHandleA
#pragma weak LoadLibraryA
#pragma weak LoadLibraryW
#pragma weak GetProcAddress
#pragma weak FreeLibrary
#endif
/* Every exported manager entry is guarded. The guard is recursive for native
 * callbacks and is dropped around foreign calls. Records carry their own busy
 * pins while unlocked; a callback can reenter or wait for another thread. */
#ifdef W32_HOST_MODEL
#include <sched.h>
static _Thread_local unsigned char cc_thread_key;
static inline uintptr_t cc_thread(void) { return (uintptr_t)&cc_thread_key; }
static inline void cc_yield(void) { sched_yield(); }
#else
/* The first lookup precedes guard acquisition. Recursive acquisition must
 * never revisit the loader while owning the manager guard. */
static uintptr_t cc_thread_proc,cc_sleep_proc; /* 0: not looked up, 1: unavailable */
/* A loader that cannot resolve kernel32 (GetModuleHandleA or GetProcAddress
 * returning NULL, as in the H1 host loader) must not make the guard call
 * address 0. The failed lookup is cached so the guard never revisits it. */
static inline uintptr_t cc_kernel_export(uintptr_t *slot,const char *name) {
  uintptr_t address=__atomic_load_n(slot,__ATOMIC_ACQUIRE);
  if(!address){void *kernel=GetModuleHandleA("kernel32.dll");
    address=kernel ? (uintptr_t)GetProcAddress(kernel,name) : 0;
    if(!address)address=1;
    __atomic_store_n(slot,address,__ATOMIC_RELEASE);}
  return address==1 ? 0 : address;
}
static inline uintptr_t cc_thread(void) {
  typedef uint32_t (W32API *fn)(void);
  uintptr_t address=cc_kernel_export(&cc_thread_proc,"GetCurrentThreadId");
  /* Without the export the process has one identifiable thread: Win32
   * thread IDs are never 0, so 1 stays distinct from the unowned guard. */
  return address ? ((fn)address)() : 1u;
}
static inline void cc_yield(void) {
  typedef void (W32API *fn)(uint32_t);
  uintptr_t address=cc_kernel_export(&cc_sleep_proc,"Sleep");
  if(address)((fn)address)(1); /* Block briefly so a preempted lower-priority owner can run. */
}
#endif
static struct { uintptr_t owner; unsigned depth; } cc_manager;
static inline void cc_lock(void) {
  uintptr_t self=cc_thread();
  if(__atomic_load_n(&cc_manager.owner,__ATOMIC_RELAXED)==self) {
    cc_manager.depth++;return;
  }
  uintptr_t expected=0;
  while(!__atomic_compare_exchange_n(&cc_manager.owner,&expected,self,0,
                                    __ATOMIC_ACQUIRE,__ATOMIC_RELAXED)) {
    expected=0;cc_yield();
  }
  cc_manager.depth=1;
}
static inline void cc_unlock(void) {
  if(!--cc_manager.depth)__atomic_store_n(&cc_manager.owner,0,__ATOMIC_RELEASE);
}
static inline unsigned cc_suspend(void) {
  unsigned n=cc_manager.depth;
  cc_manager.depth=0;__atomic_store_n(&cc_manager.owner,0,__ATOMIC_RELEASE);return n;
}
static inline void cc_resume(unsigned n) { cc_lock();cc_manager.depth=n; }
static inline void cc_guard_cleanup(int *unused) { (void)unused;cc_unlock(); }
#define CC_GUARD int cc_guard __attribute__((cleanup(cc_guard_cleanup)))=0; cc_lock()
static inline intptr_t cc_call(cc_driver_proc proc,uintptr_t id,uintptr_t h,
                               uint32_t message,uintptr_t a,uintptr_t b) {
  unsigned depth=cc_suspend();
  intptr_t r=proc(id,h,message,a,b);
  cc_resume(depth);return r;
}
static inline void cc_library_free(void *module) {
  unsigned depth=cc_suspend();FreeLibrary(module);cc_resume(depth);
}
static inline void *cc_module_proc(const char *module,const char *symbol) {
  unsigned depth=cc_suspend();
  void *handle=GetModuleHandleA(module);
  void *proc=handle ? GetProcAddress(handle,symbol) : 0;
  cc_resume(depth);return proc;
}
struct cc_driver_open {
  uint32_t size, type, handler, version, flags, error;
  const void *section, *alias;
  uint32_t devnode;
};
struct cc_external_driver {
  cc_driver_proc proc;
  void *module;
  uintptr_t token;
  uint32_t type, handler, users, disabled, priority;
  uint32_t loading, local;
  uintptr_t notify_window;
  uint32_t notify_message;
  WCHAR registry_alias[260];
};
struct cc_external_instance {
  struct cc_external_driver *driver;
  uintptr_t id;
  unsigned calls, opening, closing;
};
static inline intptr_t cc_driver_send(struct cc_external_instance *i,
                                      uint32_t message, uintptr_t a, uintptr_t b) {
  if(!i->driver || i->opening || i->closing)return 3;
  i->calls++;
  intptr_t r=cc_call(i->driver->proc,i->id,(uintptr_t)i,message,a,b);
  i->calls--;return r;
}
static inline int cc_driver_install(struct cc_external_driver *d,
                                    uintptr_t proc, int function, int wide) {
  if (!proc) return 0;
  d->loading=1;
  if (function) d->proc=(cc_driver_proc)proc;
  else {
#ifdef W32_HOST_MODEL
    if (!LoadLibraryA || !LoadLibraryW || !GetProcAddress || !FreeLibrary) {
      cc_zero(d,sizeof(*d));return 0;
    }
#endif
    /* A loader callback also sees the reserved slot. */
    unsigned depth=cc_suspend();
    void *module=wide ? LoadLibraryW((void *)proc) : LoadLibraryA((void *)proc);
    cc_driver_proc entry=module ? (cc_driver_proc)GetProcAddress(module,"DriverProc") : 0;
    cc_resume(depth);d->module=module;d->proc=entry;
    if (!d->module) {cc_zero(d,sizeof(*d));return 0;}
    if (!d->proc) { cc_library_free(d->module); cc_zero(d,sizeof(*d)); return 0; }
  }
  if (!cc_call(d->proc,0,0,1,0,0)) {
    if (d->module) cc_library_free(d->module);
    cc_zero(d,sizeof(*d)); return 0;
  }
  (void)cc_call(d->proc,0,0,2,0,0); /* DRV_ENABLE */
  d->loading=0;return 1;
}
static inline void cc_driver_remove(struct cc_external_driver *d) {
  d->loading=1;
  (void)cc_call(d->proc,0,0,5,0,0); /* DRV_DISABLE */
  (void)cc_call(d->proc,0,0,6,0,0); /* DRV_FREE */
  if (d->module) cc_library_free(d->module);
  cc_zero(d,sizeof(*d));
}
static inline int cc_driver_open(struct cc_external_instance *i,
                                 struct cc_external_driver *d, uint32_t mode) {
  if(!d || !d->proc || d->loading)return 0;
  struct cc_driver_open o={.size=sizeof(o),.type=d->type,.handler=d->handler,
      .version=d->type==CC_FOUR('v','i','d','c') ? 0x01040000 : 0x04000000,.flags=mode};
  static const WCHAR drivers32[]={'D','r','i','v','e','r','s','3','2',0};
  if(d->registry_alias[0]){o.section=drivers32;o.alias=d->registry_alias;}
  i->driver=d;i->opening=1;d->users++;
  i->id=cc_call(d->proc,0,(uintptr_t)i,3,0,(uintptr_t)&o);
  i->opening=0;
  /* DRV_OPEN returns zero on failure; dwError supplies diagnostic detail. */
  if (!i->id) { d->users--;cc_zero(i,sizeof(*i)); return 0; }
  return 1;
}
static inline int cc_driver_close(struct cc_external_instance *i) {
  if(!i->driver || i->calls || i->opening || i->closing)return 0;
  i->closing=1;
  intptr_t r=cc_call(i->driver->proc,i->id,(uintptr_t)i,4,0,0);
  i->closing=0;
  if(!r)return 0;
  i->driver->users--; cc_zero(i,sizeof(*i)); return 1;
}
/* Temporary queries also need stable HDRVR addresses when DRV_CLOSE refuses.
 * Keep the exact instance, retry later, and pin its loaded module meanwhile. */
static struct cc_external_instance cc_queries[16];
static inline void cc_reap_queries(void) {
  for(unsigned n=0;n<16;n++)if(cc_queries[n].driver && !cc_queries[n].calls &&
      !cc_queries[n].opening && !cc_queries[n].closing)
    (void)cc_driver_close(&cc_queries[n]);
}
static inline intptr_t cc_driver_query(struct cc_external_driver *d,uint32_t mode,
                                      uint32_t message,uintptr_t a,uintptr_t b,
                                      intptr_t failure) {
  d->users++;cc_reap_queries();d->users--;
  for(unsigned n=0;n<16;n++)if(!cc_queries[n].driver) {
    struct cc_external_instance *i=&cc_queries[n];
    if(!cc_driver_open(i,d,mode))return failure;
    intptr_t r=cc_driver_send(i,message,a,b);
    if(!cc_driver_close(i))return failure;
    return r;
  }
  return failure;
}
#include "registration.h"
static inline int cc_driver_registered_unlocked(const char *alias,char path[260]) {
  int legacy=cl_lookup(alias,path);if(legacy)return legacy>0;
#ifdef W32_HOST_MODEL
  if(!LoadLibraryA || !GetProcAddress || !FreeLibrary)return 0;
#endif
  void *module=LoadLibraryA("advapi32.dll");if(!module)return 0;
  typedef int32_t (W32API *open_fn)(uintptr_t,const char *,uint32_t,uint32_t,uintptr_t *);
  typedef int32_t (W32API *query_fn)(uintptr_t,const char *,uint32_t *,uint32_t *,uint8_t *,uint32_t *);
  typedef int32_t (W32API *close_fn)(uintptr_t);
  open_fn open=(open_fn)GetProcAddress(module,"RegOpenKeyExA");
  query_fn query=(query_fn)GetProcAddress(module,"RegQueryValueExA");
  close_fn close=(close_fn)GetProcAddress(module,"RegCloseKey");
  static const char *const keys[]={"Software\\Microsoft\\Windows NT\\CurrentVersion\\Drivers32",
      "Software\\Microsoft\\Windows\\CurrentVersion\\Drivers32"};
  int found=0;
  if(open && query && close)for(unsigned k=0;k<2 && !found;k++) {
    uintptr_t key=0;
    if(open(0x80000002u,keys[k],0,1,&key))continue;
    uint32_t bytes=260,type=0;
    if(!query(key,alias,0,&type,(void *)path,&bytes) && type==1 && bytes>1 && bytes<=260 &&
       path[bytes-1]==0)found=1;
    close(key);
  }
  FreeLibrary(module);return found;
}
static inline int cc_driver_registered(const char *alias,char path[260]) {
  unsigned depth=cc_suspend();int found=cc_driver_registered_unlocked(alias,path);
  cc_resume(depth);return found;
}
struct cc_legacy_visit_context {void (*visit)(const char *,const char *);};
static inline void cc_driver_legacy_visit(void *context,unsigned source,const char *name,const char *path,const char *description) {
  (void)source;(void)description;struct cc_legacy_visit_context *c=context;
  cc_lock();c->visit(name,path);cc_unlock();
}
static inline void cc_driver_visit_unlocked(void (*visit)(const char *,const char *)) {
#ifdef W32_HOST_MODEL
  if(!LoadLibraryA || !GetProcAddress || !FreeLibrary)return;
#endif
  struct cl_api api;cl_init(&api);struct cc_legacy_visit_context c={visit};
  cl_visit(&api,cc_driver_legacy_visit,&c);cl_finish(&api);
  void *module=LoadLibraryA("advapi32.dll");if(!module)return;
  typedef int32_t (W32API *open_fn)(uintptr_t,const char *,uint32_t,uint32_t,uintptr_t *);
  typedef int32_t (W32API *enum_fn)(uintptr_t,uint32_t,char *,uint32_t *,uint32_t *,uint32_t *,uint8_t *,uint32_t *);
  typedef int32_t (W32API *close_fn)(uintptr_t);
  open_fn open=(open_fn)GetProcAddress(module,"RegOpenKeyExA");
  enum_fn enumerate=(enum_fn)GetProcAddress(module,"RegEnumValueA");
  close_fn close=(close_fn)GetProcAddress(module,"RegCloseKey");
  static const char *const keys[]={"Software\\Microsoft\\Windows NT\\CurrentVersion\\Drivers32",
      "Software\\Microsoft\\Windows\\CurrentVersion\\Drivers32"};
  if(open && enumerate && close)for(unsigned k=0;k<2;k++) {
    uintptr_t key=0;if(open(0x80000002u,keys[k],0,1,&key))continue;
    for(unsigned i=0;i<256;i++) {
      char name[260],path[260];uint32_t names=sizeof(name),bytes=sizeof(path),type=0;
      int32_t error=enumerate(key,i,name,&names,0,&type,(void *)path,&bytes);
      if(error==259)break;
      if(error || type!=1 || names>=sizeof(name) || bytes<2 || bytes>sizeof(path) || path[bytes-1])continue;
      name[names]=0;char active[260];int legacy=cl_lookup(name,active);
      /* Source presence, independent of whether loading succeeded above,
       * prevents a stale compatibility mapping from replacing Win98's one. */
      if(legacy)continue;
      cc_lock();visit(name,path);cc_unlock();
    }
    close(key);
  }
  FreeLibrary(module);
}
static inline void cc_driver_visit(void (*visit)(const char *,const char *)) {
  unsigned depth=cc_suspend();cc_driver_visit_unlocked(visit);cc_resume(depth);
}
#endif
