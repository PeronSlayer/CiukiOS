/* DDEML bookkeeping and the authenticated PROGMAN service transport.
 * Synchronous XTYP_EXECUTE/REQUEST; private memory handles stay in USER.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "unicode.h"
#include "dde_transport.h"
#define DMLERR_NO_ERROR 0u
#define DMLERR_DLL_USAGE 0x4004u
#define DMLERR_INVALIDPARAMETER 0x4006u
#define DMLERR_MEMORY_ERROR 0x4008u
#define DMLERR_NO_CONV_ESTABLISHED 0x400au
#define DMLERR_DLL_NOT_INITIALIZED 0x4003u
#define DMLERR_REENTRANCY 0x400du
#define DMLERR_EXECACKTIMEOUT 0x4005u
#define DMLERR_DATAACKTIMEOUT 0x4002u
#define DMLERR_SYS_ERROR 0x400fu
#define APPCMD_CLIENTONLY 0x10u
#define CP_WINANSI 1004u
#define CP_WINUNICODE 1200u
#define INSTANCES 16u
#define STRINGS 128u
#define DATA 64u
#define NAMES 16u
typedef void *(W32API *PFNCALLBACK)(UINT, UINT, void *, uintptr_t, uintptr_t,
                                     void *, uintptr_t, uintptr_t);
static struct {
  DWORD id, tid, flags, error;
  PFNCALLBACK callback;
  BOOL unicode;
  uintptr_t names[NAMES];
  HWND windows[NAMES];
  HWND client;
  HWND enumeration_peer;
  uintptr_t enumeration;
  BOOL blocked; /* fx-gap61 w32r4: DdeEnableCallback(EC_DISABLE) of the instance */
} instances[INSTANCES];
static struct {
  UINT refs;
  char text[256];
} strings[STRINGS];
static struct {
  DWORD instance, size, format, flags;
  uintptr_t item,handle;
  uint8_t *data;
} data_handles[DATA];
static DWORD serial,data_serial;
/* fx-gap61 w32r4: service/topic string handles owned by the conversation (DdeQueryConvInfo), the
 * requested service name (DdeReconnect), DdeSetUserHandle's value and the EC_DISABLE state. */
static struct {DWORD instance,id;uintptr_t handle;HWND server;BOOL raw;char topic[256];
  char service[256];uintptr_t service_hsz,topic_hsz,user;BOOL blocked,terminated,closing;} conversations[32];
static DWORD conv_serial;
static UINT conv_index(uintptr_t h) {
  for(UINT i=0;i<32;i++)if(h && conversations[i].handle==h)return i;
  return 32;
}
uintptr_t W32API DdeCreateDataHandle(DWORD,const void *,DWORD,DWORD,uintptr_t,UINT,UINT);
BOOL W32API DdeDisconnect(uintptr_t);
BOOL W32API DdeFreeDataHandle(uintptr_t);
static void unregister_name(UINT,UINT);
static UINT data_index(uintptr_t);
struct dq_wire;
static int raw_dq_send(HWND,HWND,const struct dq_wire *,const void *);
static BOOL raw_ml_client(HWND,UINT,WPARAM,LPARAM,LRESULT *);
static BOOL raw_ml_server(HWND,UINT,WPARAM,LPARAM,LRESULT *);
static BOOL raw_initiate(HWND,HWND,const char *,const char *,DWORD *);
static void raw_ml_cleanup(HWND,HWND);

static LRESULT W32API queue_client(HWND,UINT,WPARAM,LPARAM);
static BOOL queue_server(HWND,WPARAM,LPARAM,LRESULT *);
static uintptr_t queue_transaction(void *,DWORD,uintptr_t,uintptr_t,UINT,UINT,DWORD,DWORD *);
static void queue_cleanup(DWORD,uintptr_t);
static BOOL queue_enable(DWORD,uintptr_t,UINT);
static BOOL queue_advise(DWORD,uintptr_t,uintptr_t);
static BOOL queue_abandon(DWORD,uintptr_t,DWORD);
static void dq_drain(DWORD,uintptr_t,BOOL);
static BOOL dq_blocked(DWORD,uintptr_t);
static void dq_server_cleanup(DWORD);
static void dq_terminated(HWND,HWND,DWORD);
static UINT server_conv(uintptr_t);
static BOOL queue_user(uintptr_t,DWORD,DWORD,BOOL,DWORD *);
static UINT instance_of(DWORD id) {
  for (UINT i = 0; id && i < INSTANCES; i++)
    if (instances[i].id == id)
      return i;
  return INSTANCES;
}
/* Application callbacks run without USER's process lock, as window
 * procedures do: a callback may wait for another GUI thread. */
static void *dde_callback(UINT i,UINT type,UINT format,void *conversation,
    uintptr_t topic,uintptr_t item,void *data,uintptr_t a,uintptr_t b) {
  PFNCALLBACK callback=instances[i].callback;
  if(!callback)return 0;
  UINT saved=u32_suspend();
  void *result=callback(type,format,conversation,topic,item,data,a,b);
  u32_resume(saved);
  return result;
}
static BOOL fail(UINT i, DWORD error) {
  if (i < INSTANCES)
    instances[i].error = error;
  return 0;
}
static UINT initialize(DWORD *id, PFNCALLBACK callback, DWORD flags,
                       DWORD reserved, BOOL unicode) {
  U32_GUARD;
  if (!id || reserved)
    return DMLERR_INVALIDPARAMETER;
  if (*id) {
    /* Reinitialization changes the command and filter flags only. */
    UINT i = instance_of(*id);
    if (i == INSTANCES || instances[i].tid != u32_tid())
      return DMLERR_INVALIDPARAMETER;
    instances[i].flags = flags;
    return DMLERR_NO_ERROR;
  }
  if (!callback)
    return DMLERR_INVALIDPARAMETER;
  for (UINT i = 0; i < INSTANCES; i++)
    if (!instances[i].id) {
      w32_fill(&instances[i], 0, sizeof(instances[i]));
      if (!++serial)
        serial = 1;
      instances[i].id = serial;
      instances[i].tid = u32_tid();
      instances[i].flags = flags;
      instances[i].callback = callback;
      instances[i].unicode = unicode;
      *id = instances[i].id;
      return DMLERR_NO_ERROR;
    }
  return DMLERR_SYS_ERROR;
}
UINT W32API DdeInitializeA(DWORD *id, PFNCALLBACK callback, DWORD flags,
                           DWORD reserved) {
  return initialize(id, callback, flags, reserved, 0);
}
UINT W32API DdeInitializeW(DWORD *id, PFNCALLBACK callback, DWORD flags,
                           DWORD reserved) {
  return initialize(id, callback, flags, reserved, 1);
}
static BOOL valid_string(uintptr_t h) {
  return h >= 0xc000u && h < 0xc000u + STRINGS && strings[h - 0xc000u].refs;
}
BOOL W32API DdeUninitialize(DWORD id) {
  U32_GUARD;
  UINT i = instance_of(id);
  if (i == INSTANCES)
    return 0;
  if(u32_thread()->dde_active)return fail(i,DMLERR_REENTRANCY);
  queue_cleanup(id,0);
  for(UINT k=0;k<32;k++)if(conversations[k].instance==id)DdeDisconnect(conversations[k].handle);
  for (UINT k = 0; k < DATA; k++)
    if (data_handles[k].instance == id) {
      u32_free(data_handles[k].data);
      w32_fill(&data_handles[k], 0, sizeof(data_handles[k]));
    }
  for(UINT k=0;k<NAMES;k++)unregister_name(i,k);
  if(instances[i].client && IsWindow(instances[i].client))DestroyWindow(instances[i].client);
  w32_fill(&instances[i], 0, sizeof(instances[i]));
  return 1;
}
UINT W32API DdeGetLastError(DWORD id) {
  U32_GUARD;
  UINT i = instance_of(id);
  if (i == INSTANCES)
    return DMLERR_DLL_NOT_INITIALIZED;
  UINT e = instances[i].error;
  instances[i].error = DMLERR_NO_ERROR;
  return e;
}
static uintptr_t create_string(DWORD id, const char *text) {
  UINT i = instance_of(id);
  if (i == INSTANCES)
    return 0;
  if (!text || w32_strlen(text) > 255)
    return fail(i, DMLERR_INVALIDPARAMETER);
  /* String handles are case-insensitive and shared, like global atoms. */
  for (UINT k = 0; k < STRINGS; k++)
    if (strings[k].refs && !u32_stricmp(strings[k].text, text)) {
      strings[k].refs++;
      return 0xc000u + k;
    }
  for (UINT k = 0; k < STRINGS; k++)
    if (!strings[k].refs) {
      strings[k].refs = 1;
      u32_strcpy(strings[k].text, sizeof(strings[k].text), text);
      return 0xc000u + k;
    }
  return fail(i, DMLERR_MEMORY_ERROR);
}
uintptr_t W32API DdeCreateStringHandleA(DWORD id, const char *text, int page) {
  U32_GUARD;
  (void)page;
  return create_string(id, text);
}
uintptr_t W32API DdeCreateStringHandleW(DWORD id, const WCHAR *text, int page) {
  U32_GUARD;
  (void)page;
  if (!text || u32_wlen(text) > 255)
    return fail(instance_of(id), DMLERR_INVALIDPARAMETER);
  char a[256];
  u32_to_ansi(a, sizeof(a), text, -1);
  return create_string(id, a);
}
BOOL W32API DdeFreeStringHandle(DWORD id, uintptr_t h) {
  U32_GUARD;
  UINT i = instance_of(id);
  if (i == INSTANCES)
    return 0;
  if (!valid_string(h))
    return fail(i, DMLERR_INVALIDPARAMETER);
  strings[h - 0xc000u].refs--;
  return 1;
}
/* DdeCmpStringHandles (Microsoft; Wine 10.0 dlls/user32/dde_misc.c): a
 * case-insensitive comparison of the two strings, -1/0/1; a zero handle
 * sorts first. Windows 98 USER exports it. */
int W32API DdeCmpStringHandles(uintptr_t a, uintptr_t b) {
  U32_GUARD;
  if (a == b)
    return 0;
  if (!a || !valid_string(a))
    return -1;
  if (!b || !valid_string(b))
    return 1;
  int r = u32_stricmp(strings[a - 0xc000u].text, strings[b - 0xc000u].text);
  return r < 0 ? -1 : r > 0;
}
DWORD W32API DdeQueryStringA(DWORD id, uintptr_t h, char *out, DWORD cap,
                             int page) {
  U32_GUARD;
  UINT i = instance_of(id);
  if (i == INSTANCES)
    return 0;
  if (!valid_string(h) || (page && page != (int)CP_WINANSI))
    return fail(i, DMLERR_INVALIDPARAMETER);
  const char *s = strings[h - 0xc000u].text;
  DWORD n = w32_strlen(s);
  if (!out)
    return n;
  if (!cap)
    return 0;
  DWORD k = n < cap - 1 ? n : cap - 1;
  w32_copy(out, s, k);
  out[k] = 0;
  return k;
}
DWORD W32API DdeQueryStringW(DWORD id, uintptr_t h, WCHAR *out, DWORD cap,
                             int page) {
  U32_GUARD;
  UINT i = instance_of(id);
  if (i == INSTANCES)
    return 0;
  if (!valid_string(h) || (page && page != (int)CP_WINUNICODE))
    return fail(i, DMLERR_INVALIDPARAMETER);
  const char *s = strings[h - 0xc000u].text;
  DWORD n = w32_strlen(s);
  if (!out)
    return n;
  if (!cap)
    return 0;
  return u32_to_wide(out, cap, s, (int)n);
}
/* DDEML servers own hidden top-level windows. Their real USER message loop
 * receives copied connect/execute/close packets on the initializing thread.
 * PROGMAN remains the existing authenticated registry service. */
static struct {
  DWORD instance,id;
  HWND window,client;
  uintptr_t topic,service;
  uintptr_t user;BOOL blocked,raw; /* DdeSetUserHandle, callback state and raw peer */
} incoming[32];
static DWORD incoming_serial;
static void incoming_close(UINT k) {
  UINT i=instance_of(incoming[k].instance);
  DWORD id=incoming[k].id;uintptr_t topic=incoming[k].topic,service=incoming[k].service;
  dq_terminated(incoming[k].client,incoming[k].window,id);
  if(incoming[k].raw)raw_ml_cleanup(incoming[k].window,incoming[k].client);
  dq_server_cleanup(id);
  w32_fill(&incoming[k],0,sizeof(incoming[k]));
  if(valid_string(service))strings[service-0xc000u].refs++;
  if(i<INSTANCES && instances[i].callback && !(instances[i].flags&0x200000u))
    dde_callback(i,0x80c2u,0,(void *)(uintptr_t)(0x60000000u+id),topic,service,0,0,0);
  if(valid_string(topic))strings[topic-0xc000u].refs--;
  if(valid_string(service))strings[service-0xc000u].refs--;
}
static LRESULT W32API dde_window(HWND h,UINT message,WPARAM wp,LPARAM lp) {
  U32_GUARD;
  LRESULT queued;
  if(raw_ml_server(h,message,wp,lp,&queued))return queued;
  if(message==WM_COPYDATA && queue_server(h,wp,lp,&queued))return queued;
  if(message!=WM_COPYDATA)return DefWindowProcA(h,message,wp,lp);
  const COPYDATASTRUCT *copy=(const void *)lp;
  if(!copy || copy->dwData!=CIUKI_DDE_COPYDATA || !copy->lpData ||
      copy->cbData<sizeof(struct ciuki_dde_packet))return 0;
  struct ciuki_dde_packet a;w32_copy(&a,copy->lpData,sizeof(a));
  const char *text=(const char *)copy->lpData+sizeof(a);
  if(a.version!=1 || a.bytes!=copy->cbData-sizeof(a) || a.bytes>W32R_PATH)return 0;
  UINT i=INSTANCES,n=NAMES;
  for(UINT j=0;j<INSTANCES && i==INSTANCES;j++)for(UINT k=0;k<NAMES;k++)
    if(instances[j].windows[k]==h){i=j;n=k;break;}
  if(i==INSTANCES || instances[i].tid!=u32_tid() || !wp || !IsWindow((HWND)wp))return 0;
  for(UINT j=0;j<32;j++)if(incoming[j].id && !IsWindow(incoming[j].client))incoming_close(j);
  if(a.action==CIUKI_DDE_CONNECT) {
    if(a.conversation || !a.bytes || a.bytes>256 || text[a.bytes-1])return 0;
    for(DWORD j=0;j+1<a.bytes;j++)if(!text[j])return 0;
    uintptr_t topic=create_string(instances[i].id,text);
    if(!topic)return 0;
    uintptr_t service=instances[i].names[n];DWORD instance=instances[i].id;
    if((instances[i].flags&0x2000u) || !dde_callback(i,0x1062u,0,0,topic,service,0,0,0) ||
       instances[i].id!=instance || instances[i].windows[n]!=h || instances[i].names[n]!=service) {
      if(valid_string(topic))strings[topic-0xc000u].refs--;return 0;
    }
    for(UINT k=0;k<32;k++)if(!incoming[k].id && incoming_serial<0x0ffffffeu) {
      incoming[k].instance=instances[i].id;incoming[k].window=h;incoming[k].client=(HWND)wp;
      incoming[k].id=++incoming_serial;incoming[k].topic=topic;incoming[k].service=service;
      if(!(instances[i].flags&0x40000u))
        dde_callback(i,0x8072u,0,(void *)(uintptr_t)(0x60000000u+incoming[k].id),topic,service,0,0,0);
      return incoming[k].id;
    }
    strings[topic-0xc000u].refs--;return 0;
  }
  UINT k=0;while(k<32 && (incoming[k].id!=a.conversation || incoming[k].window!=h || incoming[k].client!=(HWND)wp))k++;
  if(k==32)return 0;
  if(a.action==CIUKI_DDE_CLOSE) {
    if(a.bytes)return 0;
    incoming_close(k);return 1;
  }
  if(a.action!=CIUKI_DDE_EXECUTE || !a.bytes || text[a.bytes-1] ||
      (instances[i].flags&0x8000u))return 0;
  /* fx-gap61 w32r4: callbacks disabled (DdeEnableCallback EC_DISABLE). Windows queues the transaction
   * until they are enabled; this synchronous transport cannot hold the client's send, so it answers
   * DDE_FBUSY and the client sees DMLERR_BUSY. */
  if(instances[i].blocked || incoming[k].blocked)return 0x4000;
  for(DWORD j=0;j+1<a.bytes;j++)if(!text[j])return 0;
  uintptr_t data;
  if(instances[i].unicode) {
    WCHAR *wide=u32_alloc(a.bytes*2);if(!wide)return 0;
    UINT count=u32_to_wide(wide,a.bytes,text,-1);
    data=DdeCreateDataHandle(instances[i].id,wide,(count+1)*2,0,0,0,0);u32_free(wide);
  } else data=DdeCreateDataHandle(instances[i].id,text,a.bytes,0,0,0,0);
  if(!data)return 0;
  uintptr_t ack=(uintptr_t)dde_callback(i,0x4050u,0,
      (void *)(uintptr_t)(0x60000000u+incoming[k].id),incoming[k].topic,0,(void *)data,0,0);
  /* A server may release this handle during its callback. */
  DdeFreeDataHandle(data);
  return (LRESULT)(ack&0xc000u);
}
static void unregister_name(UINT i,UINT k) {
  if(!instances[i].names[k])return;
  uintptr_t name=instances[i].names[k];HWND window=instances[i].windows[k];
  instances[i].names[k]=0;instances[i].windows[k]=0;
  for(UINT j=0;j<32;j++)if(incoming[j].id && incoming[j].window==window)incoming_close(j);
  if(window && IsWindow(window))DestroyWindow(window);
  if(valid_string(name))strings[name-0xc000u].refs--;
}
static DWORD remote_packet_kind(HWND server,HWND client,DWORD kind,DWORD action,DWORD conversation,const void *text,DWORD bytes,DWORD timeout,DWORD *result) {
  if(bytes>W32R_PATH)return 87;
  uint8_t *wire=u32_alloc(sizeof(struct ciuki_dde_packet)+bytes);if(!wire)return 8;
  struct ciuki_dde_packet a={1,action,conversation,bytes};w32_copy(wire,&a,sizeof(a));
  if(bytes)w32_copy(wire+sizeof(a),text,bytes);
  COPYDATASTRUCT copy={kind,sizeof(a)+bytes,wire};uintptr_t answer=0;
  BOOL ok=SendMessageTimeoutA(server,WM_COPYDATA,(WPARAM)client,(LPARAM)&copy,2,timeout,&answer);
  u32_free(wire);if(result)*result=(DWORD)answer;
  return ok?0:GetLastError()?GetLastError():1460;
}
static DWORD remote_packet(HWND server,HWND client,DWORD action,DWORD conversation,const char *text,DWORD timeout,DWORD *result) {
  return remote_packet_kind(server,client,CIUKI_DDE_COPYDATA,action,conversation,text,text?w32_strlen(text)+1:0,timeout,result);
}
/* Raw WM_DDE servers need their HGLOBAL and packed ACK inside the server's
 * address space. A copied request invokes the original WNDPROC through a
 * local surrogate client. No foreign pointer or global-memory handle crosses
 * the kernel message transport. */
extern HANDLE W32API GlobalFree(HANDLE);
extern BOOL W32API GlobalUnlock(HANDLE);
extern DWORD W32API GlobalSize(HANDLE);
extern BOOL W32API UnpackDDElParam(UINT,LPARAM,uintptr_t *,uintptr_t *);
extern BOOL W32API FreeDDElParam(UINT,LPARAM);
extern LPARAM W32API PackDDElParam(UINT,uintptr_t,uintptr_t);
extern ATOM W32API RegisterClassW(const WNDCLASSW *);
static struct {
  DWORD id;
  HWND target,proxy,peer;
  HANDLE block;
  DWORD ack;
  BOOL connected,ready,closing,terminated,executing;
} raw_servers[32];
static DWORD raw_serial;
static ATOM raw_atom(const char *text) {
  struct w32r_reply r;
  return u32_directory(W32R_ATOM_ADD,0,0,0,0,text,0,0,&r,0,0)?(ATOM)r.key:0;
}
static void raw_atom_drop(ATOM atom) {
  if(atom){struct w32r_reply r;u32_directory(W32R_ATOM_DELETE,(HWND)(uintptr_t)atom,0,0,0,"",0,0,&r,0,0);}
}
static LRESULT W32API raw_client(HWND h,UINT message,WPARAM wp,LPARAM lp) {
  UINT k=0;while(k<32 && raw_servers[k].proxy!=h)k++;
  if(k==32)return DefWindowProcA(h,message,wp,lp);
  if((HWND)wp!=raw_servers[k].target)return 0;
  if(message==0x3e4u) {
    if(!raw_servers[k].connected) {
      raw_servers[k].connected=1;
      raw_atom_drop((ATOM)((uintptr_t)lp&65535u));
      raw_atom_drop((ATOM)(((uintptr_t)lp>>16)&65535u));
    } else {
      uintptr_t bits=0,handle=0;
      if(UnpackDDElParam(message,lp,&bits,&handle) && (HANDLE)handle==raw_servers[k].block) {
        raw_servers[k].ack=(DWORD)bits&0xc000u;raw_servers[k].ready=1;
      }
      FreeDDElParam(message,lp);
    }
    return 0;
  }
  if(message==0x3e1u) {
    raw_servers[k].terminated=1;
    if(!raw_servers[k].closing)PostMessageA(raw_servers[k].target,message,(WPARAM)h,0);
    return 0;
  }
  return DefWindowProcA(h,message,wp,lp);
}
static void raw_pump(void) {
  MSG message;
  if(u32_modal_peek(&message,PM_NOREMOVE) && message.message!=WM_QUIT &&
     u32_modal_peek(&message,PM_REMOVE)) {
    TranslateMessage(&message);DispatchMessageA(&message);
  }
  UINT saved=u32_suspend();u32_backend.pause(1);u32_resume(saved);
}
static void raw_close(UINT k) {
  if(!raw_servers[k].id)return;
  raw_servers[k].closing=1;
  if(IsWindow(raw_servers[k].target) && !raw_servers[k].terminated) {
    SendMessageA(raw_servers[k].target,0x3e1u,(WPARAM)raw_servers[k].proxy,0);
    DWORD begin=u32_ticks();
    while(!raw_servers[k].terminated && (DWORD)(u32_ticks()-begin)<1000)raw_pump();
  }
  HWND proxy=raw_servers[k].proxy;HANDLE block=raw_servers[k].block;
  w32_fill(&raw_servers[k],0,sizeof(raw_servers[k]));
  if(block)GlobalFree(block);
  if(proxy && IsWindow(proxy))DestroyWindow(proxy);
}
BOOL u32_dde_raw_message(HWND target,WPARAM wp,LPARAM lp,LRESULT *result) {
  const COPYDATASTRUCT *copy=(const void *)lp;
  if(!copy || copy->dwData!=CIUKI_DDE_RAW_COPYDATA)return 0;
  *result=0;
  if(!copy->lpData || copy->cbData<sizeof(struct ciuki_dde_packet) || !wp || !IsWindow((HWND)wp))return 1;
  struct ciuki_dde_packet a;w32_copy(&a,copy->lpData,sizeof(a));
  const uint8_t *data=(const uint8_t *)copy->lpData+sizeof(a);
  if(a.version!=1 || a.bytes!=copy->cbData-sizeof(a) || a.bytes>W32R_PATH)return 1;
  for(UINT j=0;j<32;j++)if(raw_servers[j].id && !raw_servers[j].executing &&
      (!IsWindow(raw_servers[j].peer) || !IsWindow(raw_servers[j].target)))raw_close(j);
  if(a.action==CIUKI_DDE_CONNECT) {
    if(a.conversation || a.bytes<4 || a.bytes>512 || data[a.bytes-1])return 1;
    DWORD first=0;while(first<a.bytes && data[first])first++;
    if(!first || first>255 || first+2>=a.bytes || a.bytes-first-2>255)return 1;
    for(DWORD j=first+1;j+1<a.bytes;j++)if(!data[j])return 1;
    UINT k=0;while(k<32 && raw_servers[k].id)k++;
    if(k==32 || raw_serial>=0x0ffffffeu)return 1;
    HWND proxy;
    if(IsWindowUnicode(target)) {
      static const WCHAR name[]={'C','i','u','k','i',' ','r','a','w',' ','D','D','E',' ','c','l','i','e','n','t',' ','W',0};
      WNDCLASSW cls={.lpfnWndProc=raw_client,.lpszClassName=name};RegisterClassW(&cls);
      static const WCHAR title[]={0};proxy=CreateWindowExW(0,name,title,0x80000000u,0,0,1,1,0,0,0,0);
    } else {
      WNDCLASSA cls={.lpfnWndProc=raw_client,.lpszClassName="Ciuki raw DDE client"};RegisterClassA(&cls);
      proxy=CreateWindowExA(0,cls.lpszClassName,"",0x80000000u,0,0,1,1,0,0,0,0);
    }
    if(!proxy)return 1;
    raw_servers[k].id=++raw_serial;raw_servers[k].target=target;raw_servers[k].proxy=proxy;raw_servers[k].peer=(HWND)wp;
    ATOM service=raw_atom((const char *)data),topic=raw_atom((const char *)data+first+1);
    if(service && topic)SendMessageA(target,0x3e0u,(WPARAM)proxy,(LPARAM)((DWORD)service|((DWORD)topic<<16)));
    raw_atom_drop(service);raw_atom_drop(topic);
    if(!raw_servers[k].connected) {
      HWND unused=raw_servers[k].proxy;w32_fill(&raw_servers[k],0,sizeof(raw_servers[k]));DestroyWindow(unused);return 1;
    }
    *result=raw_servers[k].id;return 1;
  }
  UINT k=0;while(k<32 && (raw_servers[k].id!=a.conversation || raw_servers[k].target!=target || raw_servers[k].peer!=(HWND)wp))k++;
  if(k==32)return 1;
  if(a.action==CIUKI_DDE_CLOSE) {
    if(!a.bytes && !raw_servers[k].executing){raw_close(k);*result=1;}return 1;
  }
  if(a.action!=CIUKI_DDE_EXECUTE || a.bytes<5 || data[a.bytes-1])return 1;
  if(raw_servers[k].executing || raw_servers[k].block){*result=0x4000u;return 1;}
  DWORD timeout=w32_u32(data);if(!timeout || timeout>30000)return 1;
  const char *text=(const char *)data+4;DWORD bytes=a.bytes-4;
  for(DWORD j=0;j+1<bytes;j++)if(!text[j])return 1;
  BOOL wide=IsWindowUnicode(target);DWORD size=wide?bytes*2:bytes;
  HANDLE block=GlobalAlloc(0x2002u,size);void *buffer=block?GlobalLock(block):0;
  if(!buffer){if(block)GlobalFree(block);return 1;}
  if(wide)u32_to_wide(buffer,bytes,text,-1);else w32_copy(buffer,text,bytes);
  GlobalUnlock(block);raw_servers[k].block=block;raw_servers[k].ready=0;raw_servers[k].executing=1;
  DWORD begin=u32_ticks();
  SendMessageA(target,0x3e8u,(WPARAM)raw_servers[k].proxy,(LPARAM)block);
  while(!raw_servers[k].ready && !raw_servers[k].terminated && IsWindow(target) &&
      (DWORD)(u32_ticks()-begin)<timeout)raw_pump();
  raw_servers[k].executing=0;
  if(raw_servers[k].ready) {
    *result=raw_servers[k].ack;raw_servers[k].block=0;GlobalFree(block);
  }
  if(!raw_servers[k].ready && !raw_servers[k].terminated && IsWindow(target))*result=0x10000u;
  /* On timeout retain the local block until disconnect/termination. The
   * server can still post its ACK; freeing it early would invalidate it. */
  return 1;
}

struct raw_search {HWND client,server;const char *service,*topic;DWORD conversation,started;};
static BOOL W32API raw_search_window(HWND window,LPARAM context) {
  struct raw_search *s=(void *)context;
  if((DWORD)(u32_ticks()-s->started)>=30000)return 0;
  if(window==s->client)return 1;
  if(raw_initiate(window,s->client,s->service,s->topic,&s->conversation)) {
    s->server=window;return 0;
  }
  char text[512];DWORD a=w32_strlen(s->service)+1,b=w32_strlen(s->topic)+1;
  if(a+b>sizeof(text))return 0;
  w32_copy(text,s->service,a);w32_copy(text+a,s->topic,b);DWORD id=0;
  if(!remote_packet_kind(window,s->client,CIUKI_DDE_RAW_COPYDATA,CIUKI_DDE_CONNECT,0,text,a+b,1000,&id) && id) {
    s->server=window;s->conversation=id;return 0;
  }
  return 1;
}
uintptr_t W32API DdeNameService(DWORD id, uintptr_t name, uintptr_t reserved,
                                UINT command) {
  U32_GUARD;
  UINT i = instance_of(id);
  if (i == INSTANCES)
    return 0;
  if (instances[i].flags & APPCMD_CLIENTONLY)
    return fail(i, DMLERR_DLL_USAGE);
  if (reserved || (command & ~0xfu) || (name && !valid_string(name)))
    return fail(i, DMLERR_INVALIDPARAMETER);
  if (command & 1) { /* DNS_REGISTER */
    if (!name)
      return fail(i, DMLERR_INVALIDPARAMETER);
    for (UINT k = 0; k < NAMES; k++)
      if (!instances[i].names[k] || instances[i].names[k] == name) {
        if(instances[i].names[k]==name)return 1;
        WNDCLASSA cls={.lpfnWndProc=dde_window,.lpszClassName=CIUKI_DDE_CLASS};RegisterClassA(&cls);
        HWND window=CreateWindowExA(0,CIUKI_DDE_CLASS,strings[name-0xc000u].text,0x80000000u,0,0,1,1,0,0,0,0);
        if(!window)return fail(i,DMLERR_SYS_ERROR);
        instances[i].names[k] = name;instances[i].windows[k]=window;strings[name-0xc000u].refs++;
        return 1;
      }
    return fail(i, DMLERR_MEMORY_ERROR);
  }
  if (command & 2) /* DNS_UNREGISTER: one name, or all with a zero name */
    for (UINT k = 0; k < NAMES; k++)
      if (!name || instances[i].names[k] == name)
        unregister_name(i,k);
  return 1;
}
static uintptr_t connect_server(DWORD id, uintptr_t service, uintptr_t topic,
                            void *context, HWND selected) {
  U32_GUARD;
  (void)context;
  UINT i = instance_of(id);
  if (i == INSTANCES)
    return 0;
  if ((service && !valid_string(service)) || (topic && !valid_string(topic)))
    return fail(i, DMLERR_INVALIDPARAMETER);
  const char *app=service?strings[service-0xc000u].text:"PROGMAN";
  const char *subject=topic?strings[topic-0xc000u].text:"PROGMAN";
  struct w32r_reply r;
  HWND server=selected ? selected : FindWindowA(CIUKI_DDE_CLASS,app);
  DWORD remote=0;
  BOOL raw=0;
  if(!instances[i].client) {
      WNDCLASSA cls={.lpfnWndProc=queue_client,.lpszClassName="Ciuki DDEML client"};RegisterClassA(&cls);
      instances[i].client=CreateWindowExA(0,cls.lpszClassName,"",0x80000000u,0,0,1,1,0,0,0,0);
      if(!instances[i].client)return fail(i,DMLERR_MEMORY_ERROR);
  }
  if(!server) {
    struct raw_search search={instances[i].client,0,app,subject,0,u32_ticks()};
    EnumWindows(raw_search_window,(LPARAM)&search);
    if(search.server){server=search.server;remote=search.conversation;raw=(remote&0x80000000u) ? 2 : 1;remote&=0x7fffffffu;}
  }
  if(server) {
    if(!raw && (remote_packet(server,instances[i].client,CIUKI_DDE_CONNECT,0,subject,30000,&remote) || !remote))
      return fail(i,DMLERR_NO_CONV_ESTABLISHED);
    w32_fill(&r,0,sizeof(r));r.key=remote;
  }
  if(!server && u32_progman_rpc(W32R_PROGMAN_OPEN,0,app,subject,&r,0,0))
    return fail(i,DMLERR_NO_CONV_ESTABLISHED);
  for(UINT k=0;k<32;k++)if(!conversations[k].handle){
    if(conv_serial==0x0ffffffeu)break;
    conversations[k].handle=0x50000000u+(++conv_serial);
    conversations[k].instance=id;conversations[k].id=r.key;conversations[k].server=server;conversations[k].raw=raw;
    u32_strcpy(conversations[k].topic,sizeof(conversations[k].topic),subject);
    u32_strcpy(conversations[k].service,sizeof(conversations[k].service),app);
    conversations[k].service_hsz=create_string(id,app);conversations[k].topic_hsz=create_string(id,subject);
    return conversations[k].handle;
  }
  if(server)remote_packet_kind(server,instances[i].client,raw?CIUKI_DDE_RAW_COPYDATA:CIUKI_DDE_COPYDATA,CIUKI_DDE_CLOSE,r.key,0,0,30000,0);
  else u32_progman_rpc(W32R_PROGMAN_CLOSE,r.key,"","",&r,0,0);
  return fail(i,DMLERR_MEMORY_ERROR);
}
uintptr_t W32API DdeConnect(DWORD id, uintptr_t service, uintptr_t topic, void *context) {
  return connect_server(id,service,topic,context,0);
}
BOOL W32API DdeDisconnect(uintptr_t conversation) {
  U32_GUARD;
  UINT k=conv_index(conversation);if(k==32){UINT s=server_conv(conversation);if(s==32)return 0;incoming_close(s);return 1;}
  if(u32_thread()->dde_active)return fail(instance_of(conversations[k].instance),DMLERR_REENTRANCY);
  queue_cleanup(conversations[k].instance,conversation);
  struct w32r_reply r;
  if(conversations[k].raw==2) {
    HWND client=instances[instance_of(conversations[k].instance)].client;
    conversations[k].closing=1;
    PostMessageA(conversations[k].server,0x3e1,(WPARAM)client,0);
    DWORD begin=u32_ticks();
    while(!conversations[k].terminated && IsWindow(conversations[k].server) && (DWORD)(u32_ticks()-begin)<1000)raw_pump();
    raw_ml_cleanup(client,conversations[k].server);
  }
  else if(conversations[k].server)remote_packet_kind(conversations[k].server,instances[instance_of(conversations[k].instance)].client,conversations[k].raw?CIUKI_DDE_RAW_COPYDATA:CIUKI_DDE_COPYDATA,CIUKI_DDE_CLOSE,conversations[k].id,0,0,30000,0);
  else u32_progman_rpc(W32R_PROGMAN_CLOSE,conversations[k].id,"","",&r,0,0);
  if(valid_string(conversations[k].service_hsz))strings[conversations[k].service_hsz-0xc000u].refs--;
  if(valid_string(conversations[k].topic_hsz))strings[conversations[k].topic_hsz-0xc000u].refs--;
  w32_fill(&conversations[k],0,sizeof(conversations[k]));return 1;
}
uintptr_t W32API DdeClientTransaction(void *data,DWORD bytes,uintptr_t conversation,
    uintptr_t item,UINT format,UINT type,DWORD timeout,DWORD *result) {
  U32_GUARD;
  UINT k=conv_index(conversation);
  if (k==32) { if(result)*result=0; return 0; }
  return queue_transaction(data,bytes,conversation,item,format,type,timeout,result);
}
static uintptr_t legacy_transaction(void *data,DWORD bytes,uintptr_t conversation,
                                      uintptr_t item,UINT format,UINT type,DWORD timeout,DWORD *result) {
  U32_GUARD;
  if(result)*result=0;
  UINT k=conv_index(conversation);if(k==32)return 0;
  UINT i=instance_of(conversations[k].instance);
  if(i==INSTANCES)return 0;
  if(u32_thread()->dde_active)return fail(i,DMLERR_REENTRANCY);
  if(instances[i].tid!=u32_tid() || timeout==0xffffffffu || !timeout ||
     (type!=0x4050u && type!=0x20b0u))return fail(i,DMLERR_INVALIDPARAMETER);
  struct w32r_reply r;DWORD e;
  if(type==0x4050u){
    if(item || !data)return fail(i,DMLERR_INVALIDPARAMETER);
    uint8_t *p=data;DWORD size=bytes;
    if(bytes==0xffffffffu){
      UINT d=data_index((uintptr_t)data);
      if(d>=DATA || data_handles[d].instance!=instances[i].id)return fail(i,DMLERR_INVALIDPARAMETER);
      p=data_handles[d].data;size=data_handles[d].size;
    }
    if(!size || size>W32R_PATH)return fail(i,DMLERR_INVALIDPARAMETER);
    char *text=u32_alloc(W32R_PATH);if(!text)return fail(i,DMLERR_MEMORY_ERROR);
    if(instances[i].unicode){
      if(size%2 || size<2 || p[size-1] || p[size-2]){u32_free(text);return fail(i,DMLERR_INVALIDPARAMETER);}
      u32_to_ansi(text,W32R_PATH,(WCHAR *)p,(int)(size/2));
    }else{
      if(p[size-1]){u32_free(text);return fail(i,DMLERR_INVALIDPARAMETER);}
      w32_copy(text,p,size);
    }
    if(conversations[k].server) {
      DWORD ack=0;
      u32_thread()->dde_active=1;
      if(conversations[k].raw) {
        DWORD length=w32_strlen(text)+1;uint8_t *request=u32_alloc(length+4);
        if(!request)e=8;
        else {
          w32_put32(request,timeout);w32_copy(request+4,text,length);
          e=remote_packet_kind(conversations[k].server,instances[i].client,CIUKI_DDE_RAW_COPYDATA,
              CIUKI_DDE_EXECUTE,conversations[k].id,request,length+4,timeout,&ack);u32_free(request);
        }
      } else e=remote_packet(conversations[k].server,instances[i].client,CIUKI_DDE_EXECUTE,conversations[k].id,text,timeout,&ack);
      u32_thread()->dde_active=0;
      u32_free(text);
      if(e)return fail(i,e==1460?DMLERR_EXECACKTIMEOUT:DMLERR_SYS_ERROR);
      if(conversations[k].raw && ack==0x10000u)return fail(i,DMLERR_EXECACKTIMEOUT);
      if(result)*result=ack;
      if(!(ack&0x8000u))return fail(i,ack&0x4000u?0x4001u:0x4009u);
      return 1;
    }
    char *utf8=u32_alloc(W32R_PATH);if(!utf8){u32_free(text);return fail(i,DMLERR_MEMORY_ERROR);}
    if(!u32_utf8(utf8,W32R_PATH,text)){u32_free(text);u32_free(utf8);return fail(i,DMLERR_INVALIDPARAMETER);}
    e=u32_progman_rpc_wait(W32R_PROGMAN_EXECUTE,conversations[k].id,utf8,"",&r,0,0,timeout,conversations[k].topic);
    u32_free(text);u32_free(utf8);
    if(e)return fail(i,e==1460?DMLERR_EXECACKTIMEOUT:e==170?DMLERR_REENTRANCY:DMLERR_SYS_ERROR);
    if(result)*result=r.key;
    if(!(r.key&0x8000u))return fail(i,r.key&0x4000u?0x4001u:0x4009u);
    return 1;
  }
  if(conversations[k].server)return fail(i,DMLERR_INVALIDPARAMETER);
  if(!valid_string(item) || format!=1)return fail(i,DMLERR_INVALIDPARAMETER);
  char *out=u32_alloc(W32R_DATA);if(!out)return fail(i,DMLERR_MEMORY_ERROR);
  char name[1021];u32_utf8(name,sizeof(name),strings[item-0xc000u].text);
  e=u32_progman_rpc_wait(W32R_PROGMAN_REQUEST,conversations[k].id,"",name,&r,out,W32R_DATA,timeout,conversations[k].topic);
  uintptr_t h=0;
  if(!e && r.data_bytes && !out[r.data_bytes-1]){
    u32_progman_ansi(out);h=DdeCreateDataHandle(instances[i].id,out,w32_strlen(out)+1,0,item,1,0);
    if(result)*result=0x8000;
  }else fail(i,e==1460?DMLERR_DATAACKTIMEOUT:e==170?DMLERR_REENTRANCY:e==2?0x4009u:DMLERR_SYS_ERROR);
  u32_free(out);return h;
}
static UINT data_index(uintptr_t h) {
  for(UINT k=0;k<DATA;k++)if(h && data_handles[k].instance && data_handles[k].handle==h)return k;
  return DATA;
}
uintptr_t W32API DdeCreateDataHandle(DWORD id, const void *source, DWORD bytes,
                                     DWORD offset, uintptr_t item, UINT format,
                                     UINT flags) {
  U32_GUARD;
  UINT i = instance_of(id);
  if (i == INSTANCES)
    return 0;
  if (bytes > (1u << 24) || (item && !valid_string(item)))
    return fail(i, DMLERR_INVALIDPARAMETER);
  for (UINT k = 0; k < DATA; k++)
    if (!data_handles[k].instance) {
      if(data_serial>=0x0ffffffeu)return fail(i,DMLERR_MEMORY_ERROR);
      uint8_t *p = u32_alloc(bytes ? bytes : 1);
      if (!p)
        return fail(i, DMLERR_MEMORY_ERROR);
      if (source && bytes)
        w32_copy(p, (const uint8_t *)source + offset, bytes);
      data_handles[k].instance = id;
      data_handles[k].size = bytes;
      data_handles[k].format = format;
      data_handles[k].flags = flags;
      data_handles[k].item = item;
      data_handles[k].data = p;
      data_handles[k].handle=0x40000000u+(++data_serial);
      return data_handles[k].handle;
    }
  return fail(i, DMLERR_MEMORY_ERROR);
}
DWORD W32API DdeGetData(uintptr_t h, void *out, DWORD cap, DWORD offset) {
  U32_GUARD;
  UINT k = data_index(h);
  if (k == DATA)
    return 0;
  DWORD size = data_handles[k].size;
  if (!out)
    return size;
  if (offset > size)
    return fail(instance_of(data_handles[k].instance), DMLERR_INVALIDPARAMETER);
  DWORD n = size - offset < cap ? size - offset : cap;
  w32_copy(out, data_handles[k].data + offset, n);
  return n;
}
BOOL W32API DdeFreeDataHandle(uintptr_t h) {
  U32_GUARD;
  UINT k = data_index(h);
  if (k == DATA)
    return 0;
  u32_free(data_handles[k].data);
  w32_fill(&data_handles[k], 0, sizeof(data_handles[k]));
  return 1;
}

void *W32API DdeAccessData(uintptr_t h,DWORD *size) {
  U32_GUARD;UINT k=data_index(h);if(k==DATA)return 0;
  if(size)*size=data_handles[k].size;
  return data_handles[k].data;
}
BOOL W32API DdeUnaccessData(uintptr_t h) { U32_GUARD;return data_index(h)!=DATA; }

/* ---- fx-gap61 w32r4: DDEML functions ported from Wine 10.0 -------------------------------------- */
#define QID_SYNC 0xffffffffu
#define DMLERR_UNFOUND_QUEUE_ID 0x4011u
/* DdeKeepStringHandle (Wine 10.0 dde_misc.c, WDML_IncHSZ): one more reference. */
BOOL W32API DdeKeepStringHandle(DWORD id, uintptr_t h) {
  U32_GUARD;
  if (instance_of(id) == INSTANCES || !valid_string(h))
    return 0;
  strings[h - 0xc000u].refs++;
  return 1;
}
/* DdeAddData (Wine 10.0 dde_misc.c): writes CB bytes at OFFSET, growing the object; the handle stays. */
uintptr_t W32API DdeAddData(uintptr_t h, const void *source, DWORD bytes, DWORD offset) {
  U32_GUARD;
  UINT k = data_index(h);
  if (k == DATA)
    return 0;
  DWORD size = bytes + offset;
  if (size < offset || size > (1u << 24))
    return fail(instance_of(data_handles[k].instance), DMLERR_INVALIDPARAMETER);
  if (size > data_handles[k].size) {
    uint8_t *p = u32_alloc(size);
    if (!p)
      return fail(instance_of(data_handles[k].instance), DMLERR_MEMORY_ERROR);
    w32_fill(p, 0, size);
    w32_copy(p, data_handles[k].data, data_handles[k].size);
    u32_free(data_handles[k].data);
    data_handles[k].data = p;
    data_handles[k].size = size;
  }
  if (source && bytes)
    w32_copy(data_handles[k].data + offset, source, bytes);
  return h;
}
/* The client conversation (0x5xxxxxxx) or the server side of one (0x6xxxxxxx + id). */
static UINT server_conv(uintptr_t h) {
  for (UINT k = 0; k < 32; k++)
    if (incoming[k].id && h == 0x60000000u + incoming[k].id)
      return k;
  return 32;
}
/* DdeSetUserHandle (Wine 10.0 dde_misc.c): QID_SYNC names the conversation; transactions are
 * synchronous here, so any other identifier is an unknown queue identifier. */
BOOL W32API DdeSetUserHandle(uintptr_t conversation, DWORD id, DWORD user) {
  U32_GUARD;
  UINT k = conv_index(conversation), s = k == 32 ? server_conv(conversation) : 32;
  if (k == 32 && s == 32)
    return 0;
  if (id != QID_SYNC)
    return queue_user(conversation,id,user,1,0);
  if (k < 32)
    conversations[k].user = user;
  else
    incoming[s].user = user;
  return 1;
}
/* DdeQueryConvInfo (Wine 10.0 dde_misc.c, WDML_GetLocalConvInfo): CONVINFO of a conversation
 * (Platform SDK ddeml.h, 96 bytes with CONVCONTEXT and the two windows), copied up to cb; returns cb.
 * hConvPartner is the other end when both ends are in this process (ST_ISLOCAL). */
UINT W32API DdeQueryConvInfo(uintptr_t conversation, DWORD id, void *info) {
  U32_GUARD;
  uint8_t ci[96] = {0}, *out = info;
  if (!conversation || !out)
    return 0;
  UINT k = conv_index(conversation), s = k == 32 ? server_conv(conversation) : 32;
  if (k == 32 && s == 32)
    return 0;
  DWORD instance = k < 32 ? conversations[k].instance : incoming[s].instance;
  DWORD transaction_user=0;
  if (id != QID_SYNC && !queue_user(conversation,id,0,0,&transaction_user)) return 0;
  UINT i = instance_of(instance);
  DWORD status = 1u /* ST_CONNECTED */, user, partner = 0, service, topic;
  HWND self, other;
  if (k < 32) {
    user = conversations[k].user;
    service = conversations[k].service_hsz;
    topic = conversations[k].topic_hsz;
    self = i < INSTANCES ? instances[i].client : 0;
    other = conversations[k].server;
    status |= 0x10u /* ST_CLIENT */;
    if (dq_blocked(instance,conversation))
      status |= 2u /* ST_BLOCKED */;
    for (UINT j = 0; other && !conversations[k].raw && j < 32; j++)
      if (incoming[j].id == conversations[k].id && incoming[j].window == other && incoming[j].client == self)
        partner = 0x60000000u + incoming[j].id;
  } else {
    user = incoming[s].user;
    service = incoming[s].service;
    topic = incoming[s].topic;
    self = incoming[s].window;
    other = incoming[s].client;
    if (dq_blocked(instance,conversation))
      status |= 2u;
    for (UINT j = 0; j < 32; j++)
      if (conversations[j].handle && !conversations[j].raw && conversations[j].server == self &&
          conversations[j].id == incoming[s].id)
        partner = conversations[j].handle;
  }
  if (partner)
    status |= 4u /* ST_ISLOCAL */;
  if ((k<32 && conversations[k].terminated) || (other && !IsWindow(other)))
    status = (status & ~1u) | 0x8000u /* ST_TERMINATED */;
  DWORD cb = w32_u32(out);
  w32_put32(ci + 4, id==QID_SYNC ? user : transaction_user);
  w32_put32(ci + 8, partner);
  w32_put32(ci + 12, service); /* hszSvcPartner */
  w32_put32(ci + 16, service); /* hszServiceReq (Wine: the same handle) */
  w32_put32(ci + 20, topic);
  w32_put32(ci + 36, status);
  w32_put32(ci + 40, status & 1u ? 2u /* XST_CONNECTED */ : 0u);
  w32_put32(ci + 52, 36);      /* ConvCtxt.cb */
  w32_put32(ci + 64, 1004u);   /* ConvCtxt.iCodePage: CP_WINANSI */
  w32_put32(ci + 88, U32_PTR(self));
  w32_put32(ci + 92, U32_PTR(other));
  w32_put32(ci, cb);
  w32_copy(out, ci, cb < sizeof(ci) ? cb : sizeof(ci));
  return cb;
}
BOOL W32API DdeEnableCallback(DWORD id, uintptr_t conversation, UINT command) {
  U32_GUARD;
  return queue_enable(id,conversation,command);
}
BOOL W32API DdeAbandonTransaction(DWORD id, uintptr_t conversation, DWORD transaction) {
  U32_GUARD;
  return queue_abandon(id,conversation,transaction);
}
BOOL W32API DdePostAdvise(DWORD id, uintptr_t topic, uintptr_t item) {
  U32_GUARD;
  return queue_advise(id,topic,item);
}
/* DdeReconnect (Wine 10.0 dde_client.c): a client conversation whose server went away connects again
 * to the same service and topic; the new conversation keeps the user handle. A connected conversation,
 * a server-side handle or a failed connection give 0. */
uintptr_t W32API DdeReconnect(uintptr_t conversation) {
  U32_GUARD;
  UINT k = conv_index(conversation);
  if (k == 32 || !conversations[k].server || (!conversations[k].terminated && IsWindow(conversations[k].server)))
    return 0;
  DWORD id = conversations[k].instance;
  uintptr_t service = create_string(id, conversations[k].service);
  uintptr_t topic = create_string(id, conversations[k].topic);
  uintptr_t fresh = service && topic ? DdeConnect(id, service, topic, 0) : 0;
  if (valid_string(service))
    strings[service - 0xc000u].refs--;
  if (valid_string(topic))
    strings[topic - 0xc000u].refs--;
  UINT n = conv_index(fresh);
  k = conv_index(conversation);
  if (n < 32 && k < 32)
    conversations[n].user = conversations[k].user;
  return fresh;
}

#include "dde_queue.inc"
#include "dde_wire.inc"
#include "dde_raw.inc"
