/* Production DLL facade, in its own TU to keep Windows/POSIX names separate.
 * The native adapter is winsock_adapter.inc in the real-stack fixture.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <stdlib.h>
#include <string.h>
#include <stdatomic.h>
#include <stdint.h>
#include <pthread.h>
#undef CLOCKS_PER_SEC
#define W32_HOST_MODEL
#include <w32/kernel32.h>
#define socket ws_socket
#define bind ws_bind
#define connect ws_connect
#define accept ws_accept
#define listen ws_listen
#define send ws_send
#define recv ws_recv
#define select ws_select
#define shutdown ws_shutdown
#define getsockname ws_getsockname
#define getpeername ws_getpeername
#define getsockopt ws_getsockopt
#define setsockopt ws_setsockopt
#define sendto ws_sendto
#define recvfrom ws_recvfrom
#define inet_addr ws_inet_addr
#define inet_ntoa ws_inet_ntoa
#define inet_ntop ws_inet_ntop
#define gethostbyname ws_gethostbyname
#define gethostbyaddr ws_gethostbyaddr
#define gethostname ws_gethostname
#define getprotobyname ws_getprotobyname
#define getprotobynumber ws_getprotobynumber
#define getservbyname ws_getservbyname
#define getservbyport ws_getservbyport
#define getaddrinfo ws_getaddrinfo
#define freeaddrinfo ws_freeaddrinfo
#define getnameinfo ws_getnameinfo
#define htons ws_htons
#define ntohs ws_ntohs
#define htonl ws_htonl
#define ntohl ws_ntohl
static uint32_t encode_pointer(uintptr_t);
#define WP(p) encode_pointer((uintptr_t)(p))
#include "../../../sdk/win32/offline/wsock.c"

static _Thread_local struct w32_teb teb;
_Thread_local struct w32_teb *w32_model_teb;
static _Atomic unsigned thread_serial,allocations;
static _Thread_local uintptr_t pointers[512];
static _Thread_local unsigned pointer_count;
static uint32_t encode_pointer(uintptr_t p)
{
    if(!p)return 0;
    for(unsigned i=0;i<pointer_count;i++)if(pointers[i]==p)return i+1;
    if(pointer_count==512)abort();pointers[pointer_count++]=p;return pointer_count;
}
void *ws_test_pointer(uint32_t p)
{ if(p>pointer_count)abort();return p?(void *)pointers[p-1]:0; }
void ws_test_enter(void)
{ memset(&teb,0,sizeof(teb));w32_model_teb=&teb;teb.ClientId.UniqueThread=(void *)(uintptr_t)(atomic_fetch_add(&thread_serial,1)+1); }
unsigned ws_test_allocations(void) { return atomic_load(&allocations); }
unsigned ws_test_blocked(void)
{ unsigned n=0;lock();for(unsigned i=0;i<CIUKI_OPEN_MAX;i++)n+=leases[i].used && leases[i].blocked;for(unsigned i=0;i<64;i++)n+=threads[i] && threads[i]->blocked;unlock();return n; }
unsigned ws_test_leases(void)
{ unsigned n=0;lock();for(unsigned i=0;i<CIUKI_OPEN_MAX;i++)n+=leases[i].used;unlock();return n; }
int ws_test_startup(void) { struct ws_data d;return WSAStartup(0x101,&d); }
void ws_test_exit(void) { CiukiWinsockThreadExit(); }
unsigned ws_test_tid(void) { return (unsigned)(uintptr_t)NtCurrentTeb()->ClientId.UniqueThread; }
void ws_test_terminated(unsigned tid) { CiukiWinsockThreadCleanup(tid); }
unsigned ws_test_dns_token(unsigned tid) {
    unsigned token=0;lock();
    for(unsigned i=0;i<64;i++)if(threads[i] && threads[i]->tid==tid)token=threads[i]->dns_token;
    unlock();return token;
}
unsigned ws_test_pending(uintptr_t h) {
    /* Stable tokens even when ASan gives each invocation a fresh fake stack. */
    static _Thread_local unsigned pending,bytes;
    int fd=acquire(h,0);if(fd<0)abort();pending=0;bytes=sizeof(pending);
    struct ciuki_socket_option q={.size=sizeof(q),.version=1,.fd=fd,.level=SOL_SOCKET,
        .name=SO_TX_BYTES,.value=WP(&pending),.length=WP(&bytes)};
    if(native(CIUKI_SYS_SOCKOPT,(uintptr_t)&q,0,0,0))abort();release(fd);return pending;
}
void ws_test_step(void) { async_step(); }
int ws_test_teb_reuse(void)
{
    uint32_t previous=0;
    for(unsigned i=0;i<97;i++) {
        ws_test_enter();struct ws_hostent *h=ws_gethostbyname("127.0.0.3");
        if(!h || strcmp(h->name,"127.0.0.3"))return 1;
        struct ws_thread *t=thread_data();if(!t)return 2;
        uint32_t epoch=t->generation;thread_done(t);if(epoch<=previous)return 3;previous=epoch;
    }
    ws_test_exit();return 0;
}
static void *allocate(void *unused,uint32_t bytes)
{ (void)unused;void *p=calloc(1,bytes);if(p)atomic_fetch_add(&allocations,1);return p; }
static void deallocate(void *unused,void *p,uint32_t bytes)
{ (void)unused;(void)bytes;free(p);atomic_fetch_sub(&allocations,1); }
static const struct w32_services services={.alloc=allocate,.free=deallocate};
const struct w32_services *w32_get_services(void) { return &services; }
void *w32_copy(void *a,const void *b,uint32_t n) { return memcpy(a,b,n); }
void *w32_fill(void *a,uint8_t b,uint32_t n) { return memset(a,b,n); }
uint32_t w32_strlen(const char *s) { return (uint32_t)strlen(s); }
int w32_strcmp(const char *a,const char *b) { return strcmp(a,b); }
int w32_stricmp(const char *a,const char *b)
{ while(*a && *b) { int x=*a++,y=*b++;if(x>='A' && x<='Z')x+=32;if(y>='A' && y<='Z')y+=32;if(x!=y)return x-y; }return *a-*b; }
/* Native object transport model for production kernel32's self-termination.
 * A successful terminate never returns; no ExitThread or detach is simulated.
 * The kernel object fixture separately proves duplicate/query identity. */
static _Thread_local uint32_t real_thread;
ULONG W32API RtlNtStatusToDosError(NTSTATUS s) { return s?317:0; }
int32_t w32_ciuki_call(void *record,uint32_t n)
{
    struct ciuki_w32_header *h=record;
    if(h->operation==W32_OBJECT && n==sizeof(struct ciuki_w32_object_args)) {
        struct ciuki_w32_object_args *a=record;
        if(a->action==W32_OBJ_DUPLICATE && a->handle==0xfffffffeu && a->source==0xffffffffu && a->target==0xffffffffu) {
            real_thread=0x400000u+ws_test_tid();a->result=real_thread;return 0;
        }
        if(a->action==W32_OBJ_QUERY && (a->handle==0xfffffffeu || (real_thread && a->handle==real_thread))) {
            a->type=W32_OBJ_THREAD;a->value=ws_test_tid();a->access=UINT32_MAX;return 0;
        }
    }
    if(h->operation==W32_SYSTEM && n==sizeof(struct ciuki_w32_system_args)) {
        struct ciuki_w32_system_args *a=record;
        if(a->action==W32_S_TERMINATE_THREAD && (a->handle==0xfffffffeu || (real_thread && a->handle==real_thread)))
            pthread_exit((void *)(uintptr_t)a->value);
    }
    return -1;
}
HANDLE W32API GetModuleHandleA(const char *name)
{ return !strcmp(name,"wsock32.dll")?(HANDLE)1:0; }
void *W32API GetProcAddress(HANDLE h,const char *name)
{ return h==(HANDLE)1 && !strcmp(name,"CiukiWinsockThreadCleanup")?(void *)CiukiWinsockThreadCleanup:0; }
/* The suite explicitly ticks async_step; it controls cancellation before
 * completion and never creates an unobserved background fixture thread. */
static HANDLE W32API fake_thread(void *s,DWORD n,DWORD(W32API *f)(void *),void *a,DWORD flags,DWORD *id)
{ (void)s;(void)n;(void)f;(void)a;(void)flags;(void)id;async_worker_live=0;return (HANDLE)1; }
static BOOL W32API fake_close(HANDLE h) { (void)h;return 1; }
static void W32API fake_sleep(DWORD ms) { (void)ms; }
static unsigned event_signals;
static BOOL W32API fake_event(HANDLE h) { (void)h;event_signals++;return 1; }
static BOOL W32API fake_reset(HANDLE h) { (void)h;return 1; }
static unsigned posts;
static uintptr_t post_token,post_payload;
static int window_live=1;
static BOOL W32API fake_window(HWND h) { return h && window_live; }
static BOOL W32API fake_post(HWND h,UINT m,WPARAM w,LPARAM l)
{ (void)h;(void)m;posts++;post_token=w;post_payload=(uintptr_t)l;return 1; }
void *ws_async_proc(const char *dll,const char *name)
{
    (void)dll;
    if(!strcmp(name,"CreateThread"))return fake_thread;
    if(!strcmp(name,"CloseHandle"))return fake_close;
    if(!strcmp(name,"Sleep"))return fake_sleep;
    if(!strcmp(name,"SetEvent"))return fake_event;
    if(!strcmp(name,"ResetEvent"))return fake_reset;
    if(!strcmp(name,"PostMessageA"))return fake_post;
    if(!strcmp(name,"IsWindow"))return fake_window;
    return 0;
}
extern void ws_test_close_probe(void (*)(void));
static OVERLAPPED *linger_receive;
static uintptr_t linger_socket;
static int linger_interleaved;
static void linger_worker_step(void)
{
    /* Called inside close's native option query, after fd ownership transfer. */
    lock();int transferred=0;
    for(unsigned i=0;i<WS_SLOTS;i++)if(sockets[i].handle==linger_socket)transferred=sockets[i].fd<0;
    unlock();
    unsigned before=event_signals;async_step();
    linger_interleaved=transferred && linger_receive->internal==997 && !linger_receive->internal_high && event_signals==before;
}
int ws_test_linger_receive(uintptr_t s,uintptr_t peer)
{
    char data[5];memset(data,0x5a,sizeof(data));
    struct ws_buffer b={sizeof(data),data};ULONG done=0,flags=0;
    OVERLAPPED ov={.event=(HANDLE)2};unsigned before=event_signals,allocated=ws_test_allocations();
    if(WSARecv(s,&b,1,&done,&flags,&ov,0)!=-1 || WSAGetLastError()!=997 || done || ov.internal!=997)return 1;
    linger_receive=&ov;linger_socket=s;linger_interleaved=0;ws_test_close_probe(linger_worker_step);
    if(closesocket(s)!=-1 || WSAGetLastError()!=10035 || !linger_interleaved)return 2;
    if(ov.internal!=997 || ov.internal_high || event_signals!=before || memcmp(data,"ZZZZZ",5))return 3;
    if(ws_send(peer,"reply",5,0)!=5)return 4;
    uint64_t until=sync_now()+2000;
    while(ov.internal==997 && sync_now()<until) { async_step();native(CIUKI_SYS_SLEEP_MS,1,0,0,0); }
    DWORD bytes=0,result_flags=0;
    if(!WSAGetOverlappedResult(s,&ov,&bytes,0,&result_flags) || bytes!=5 || result_flags || memcmp(data,"reply",5))return 5;
    if(event_signals!=before+1 || ws_test_allocations()!=allocated)return 6;
    linger_receive=0;return 0;
}
int ws_test_async_variants(void)
{
    char storage[1025];char *b=storage+1;uint32_t ip=0x0100007f;
    for(unsigned kind=0;kind<5;kind++) {
        memset(storage,0x5a,sizeof(storage));uintptr_t token;
        if(!kind)token=WSAAsyncGetHostByAddr((HWND)1,0x401,(char *)&ip,4,AF_INET,b,1024);
        else if(kind==1)token=WSAAsyncGetProtoByNumber((HWND)1,0x401,6,b,1024);
        else if(kind==2)token=WSAAsyncGetProtoByName((HWND)1,0x401,"udp",b,1024);
        else if(kind==3)token=WSAAsyncGetServByPort((HWND)1,0x401,ws_htons(53),"udp",b,1024);
        else token=WSAAsyncGetServByName((HWND)1,0x401,"http","tcp",b,1024);
        unsigned before=posts;if(!token)return 1;async_step();
        if(posts!=before+1 || post_token!=token || post_payload>>16 || storage[0]!=0x5a)return 2;
        if(!kind) {
            struct ws_hostent h;memcpy(&h,b,sizeof(h));
            unsigned required=sizeof(h)+3*sizeof(char *)+4+10;
            char *a;w32_copy(&a,(const char *)h.addresses,sizeof(a));uint32_t address;memcpy(&address,a,4);
            if(post_payload!=required || strcmp(h.name,"localhost") || address!=ip)return 3;
        } else if(kind<3) {
            struct ws_protoent p;memcpy(&p,b,sizeof(p));
            if(post_payload!=sizeof(p)+sizeof(char *)+4 || p.protocol!=(kind==1?6:17))return 4;
        } else {
            struct ws_servent s;memcpy(&s,b,sizeof(s));
            unsigned required=sizeof(s)+sizeof(char *)+strlen(s.name)+1+strlen(s.protocol)+1;
            if(post_payload!=required || s.port!=(int16_t)ws_htons(kind==3?53:80))return 5;
        }
    }
    unsigned before=posts;memset(storage,0x5a,sizeof(storage));
    uintptr_t token=WSAAsyncGetProtoByName((HWND)1,0x401,"udp",b,1);async_step();
    if(!token || posts!=before+1 || post_payload>>16!=10055 || b[0]!=0x5a)return 6;
    token=WSAAsyncGetProtoByName((HWND)1,0x401,"missing",b,1024);async_step();
    if(!token || post_payload>>16!=11004)return 7;
    before=posts;token=WSAAsyncGetServByName((HWND)1,0x401,"http","tcp",b,1024);
    if(!token || WSACancelAsyncRequest(token))return 8;async_step();if(posts!=before)return 9;
    token=WSAAsyncGetServByName((HWND)1,0x401,"http","tcp",b,1024);window_live=0;async_step();window_live=1;
    if(!token || posts!=before || b[0]!=0x5a)return 10;
    return 0;
}
int ws_test_catalog(void)
{
    struct ws_protocol_a a[5];struct ws_protocol_w w[5];ULONG bytes=0;
    if(WSAEnumProtocolsA(0,0,&bytes)!=-1 || WSAGetLastError()!=10055 || bytes!=sizeof(a))return 1;
    bytes--;if(WSAEnumProtocolsA(0,a,&bytes)!=-1 || bytes!=sizeof(a))return 2;
    if(WSAEnumProtocolsA(0,a,&bytes)!=5)return 3;bytes=sizeof(w);
    if(WSAEnumProtocolsW(0,w,&bytes)!=5 || bytes!=sizeof(w))return 4;
    for(unsigned i=0;i<5;i++) {
        if(memcmp(&a[i].info,&w[i].info,116) || a[i].info.service1&(0x400|0x2000))return 5;
        for(unsigned j=0;j<256;j++)if((unsigned char)a[i].name[j]!=w[i].name[j])return 6;
        uintptr_t h=WSASocketA(-1,-1,-1,&a[i],0,1);if(h==WS_INVALID || closesocket(h))return 7;
        h=WSASocketW(-1,-1,-1,&w[i],0,0);if(h==WS_INVALID)return 8;
        struct ws_buffer buffer={1,"x"};ULONG done=0;OVERLAPPED ov={0};
        if(WSASend(h,&buffer,1,&done,0,&ov,0)!=-1 || WSAGetLastError()!=10022 || done || ov.internal)return 14;
        if(closesocket(h))return 8;
        h=WSASocketA(a[i].info.family,a[i].info.type,0,&a[i],0,0);if(h==WS_INVALID || closesocket(h))return 13;
    }
    a[0].info.provider[0]^=1;if(WSASocketA(-1,-1,-1,a,0,0)!=WS_INVALID || WSAGetLastError()!=10022)return 9;
    int filter[]={17,0};bytes=sizeof(a);if(WSAEnumProtocolsA(filter,a,&bytes)!=1 || bytes!=sizeof(*a) || a[0].info.protocol!=17)return 10;
    filter[0]=999;bytes=0;if(WSAEnumProtocolsA(filter,0,&bytes) || bytes)return 11;
    if(WSASocketA(2,2,17,0,0,2)!=WS_INVALID)return 12;
    return 0;
}
/* fx-bc-nw6: WSCEnumProtocols lists the whole catalogue (hidden raw ICMP
 * included) in W records; WSAEnumProtocols keeps it hidden. */
int ws_test_wsc(void)
{
    struct ws_protocol_w w[6];ULONG bytes=0;int error=0;
    if(WSCEnumProtocols(0,0,&bytes,&error)!=-1 || error!=10055 || bytes!=sizeof(w))return 1;
    error=0;if(WSCEnumProtocols(0,w,0,&error)!=-1 || error!=10014)return 2;
    if(WSCEnumProtocols(0,w,&bytes,&error)!=6 || bytes!=sizeof(w))return 3;
    if(w[0].info.type!=SOCK_STREAM || !(w[0].info.service1&0x40) || w[0].info.provider_flags!=8)return 4;
    if(w[5].info.type!=SOCK_RAW || w[5].info.protocol!=IPPROTO_ICMP || w[5].info.provider_flags!=4)return 5;
    struct ws_protocol_w visible[6];bytes=sizeof(visible);
    if(WSAEnumProtocolsW(0,visible,&bytes)!=5 || bytes!=5*sizeof(*visible))return 6;
    for(unsigned i=0;i<5;i++)if(visible[i].info.type==SOCK_RAW || memcmp(&visible[i],&w[i],sizeof(*w)))return 7;
    int filter[]={IPPROTO_ICMP,0};bytes=sizeof(w);
    if(WSCEnumProtocols(filter,w,&bytes,&error)!=1 || w[0].info.type!=SOCK_RAW)return 8;
    bytes=sizeof(visible);if(WSAEnumProtocolsW(filter,visible,&bytes) || bytes)return 9;
    uintptr_t h=WSASocketW(-1,-1,-1,&w[0],0,0);if(h==WS_INVALID || closesocket(h))return 10;
    return 0;
}
uintptr_t ws_test_catalog_socket(unsigned index)
{
    struct ws_protocol_a records[5];ULONG bytes=sizeof(records);
    if(index>=5 || WSAEnumProtocolsA(0,records,&bytes)!=5)return WS_INVALID;
    return WSASocketA(-1,-1,-1,&records[index],0,1);
}
