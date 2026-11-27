/* Winsock notifications use a single bounded worker and existing Win32
 * threads/events/window messages. No desktop protocol or syscall allocation. */
#include <w32/ldr.h>
static void *async_proc(const char *dll,const char *name)
{
#ifdef W32_HOST_MODEL
    extern void *ws_async_proc(const char *,const char *);
    return ws_async_proc(dll,name);
#else
    WCHAR wide[32];unsigned i=0;for(;dll[i] && i<31;i++)wide[i]=(unsigned char)dll[i];wide[i]=0;
    UNICODE_STRING module={(uint16_t)(i*2),(uint16_t)((i+1)*2),wide};void *base=0,*proc=0;
    if(LdrGetDllHandle(0,0,&module,&base))return 0;
    ANSI_STRING function={(uint16_t)w32_strlen(name),(uint16_t)(w32_strlen(name)+1),(char *)name};
    if(LdrGetProcedureAddress(base,&function,0,&proc))return 0;return proc;
#endif
}
static HANDLE (W32API *async_thread)(void *,DWORD,DWORD(W32API *)(void *),void *,DWORD,DWORD *);
static BOOL (W32API *async_close)(HANDLE);
static void (W32API *async_sleep)(DWORD);
static BOOL (W32API *async_post)(HWND,UINT,WPARAM,LPARAM);
static BOOL (W32API *async_is_window)(HWND);
static BOOL (W32API *async_set)(HANDLE), (W32API *async_reset)(HANDLE);
static HANDLE (W32API *async_create_event)(void *,BOOL,BOOL,const char *);
static DWORD (W32API *async_wait)(DWORD,const HANDLE *,BOOL,DWORD,BOOL);
static unsigned async_worker_live;
struct ws_async_host {
    uintptr_t token;
    HWND window;
    UINT message;
    char name[254];
    char *buffer;
    int bytes;
    int kind,number,busy;
    uint32_t generation;
    char protocol[8];
    struct ciuki_resolve_query query;
};
static struct ws_async_host async_hosts[8];
static uint32_t next_async=1;
struct ws_network_events { int32_t events;int errors[10]; };
static struct ws_slot *async_slot(uintptr_t s)
{ for(unsigned i=0;i<WS_SLOTS;i++)if(sockets[i].handle==s && s && sockets[i].fd>=0)return &sockets[i];return 0; }
static void async_rearm(uintptr_t s,unsigned events)
{ lock();struct ws_slot *slot=async_slot(s);if(slot)slot->armed|=events&slot->mask;unlock(); }
static int async_record(struct ws_slot *,unsigned,int);
static void async_connect(uintptr_t s,int result_)
{
    int error=result_<0?WSAGetLastError():0;
    lock();struct ws_slot *slot=async_slot(s);
    if(slot) { slot->connecting=result_==0 || error==10035;if(error && error!=10035)async_record(slot,16,error); }
    unlock();
}
static void async_inherit(uintptr_t parent,uintptr_t child)
{
    lock();struct ws_slot *p=async_slot(parent),*c=async_slot(child);
    if(p && c) { c->nonblocking=p->nonblocking;c->send_ms=p->send_ms;c->receive_ms=p->receive_ms;c->overlapped=p->overlapped; }
    if(p && c && p->mask) {
        c->window=p->window;c->event=p->event;c->message=p->message;c->mask=c->armed=p->mask;
        int flags=native(CIUKI_SYS_FCNTL,(uintptr_t)c->fd,F_GETFL,0,0);
        if(flags>=0)(void)native(CIUKI_SYS_FCNTL,(uintptr_t)c->fd,F_SETFL,(unsigned)flags|O_NONBLOCK,0);
    }
    unlock();
}
static int async_record(struct ws_slot *s,unsigned bit,int error)
{
    if(!(s->mask&s->armed&bit))return 0;
    unsigned index=0;for(unsigned b=bit;b>1;b>>=1)index++;
    if(s->window) {
        if(!async_post || !async_post(s->window,s->message,(WPARAM)s->handle,(LPARAM)(bit|((unsigned)error<<16))))return 0;
    } else {
        s->recorded|=bit;s->errors[index]=error;
        if(s->event && async_set)async_set(s->event);
    }
    s->armed&=~bit;return 1;
}
static void overlapped_step(void);
static void overlapped_cleanup(void);
static void async_lookup_step(unsigned);
static void async_step(void)
{
    /* A duplicated fd is retained only for this nonblocking poll. Recheck the
     * monotonically allocated public handle before writing any notification. */
    for(unsigned i=0;i<WS_SLOTS;i++) {
        lock();struct ws_slot *s=&sockets[i];uintptr_t h=s->handle;
        int fd=-1;
        if(starts && h && s->fd>=0 && s->mask) {
            fd=native(CIUKI_SYS_FCNTL,(uintptr_t)s->fd,F_DUPFD_CLOEXEC,0,0);
            if(fd>=0)lease_add(fd,1,h);
        }
        unlock();if(fd<0)continue;
        struct ciuki_pollfd p={fd,POLLIN|POLLPRI|POLLOUT|POLLERR,0};
        int r=native(CIUKI_SYS_POLL,(uintptr_t)&p,1,0,0);
        lock();s=&sockets[i];
        if(starts && s->handle==h && s->fd>=0 && r>0) {
            int error=0;
            if(p.revents&POLLERR) {
                unsigned length=4;struct ciuki_socket_option o={.size=sizeof(o),.version=1,.fd=fd,.level=SOL_SOCKET,.name=SO_ERROR,.value=WP(&error),.length=WP(&length)};
                if(native(CIUKI_SYS_SOCKOPT,(uintptr_t)&o,0,0,0)<0)error=ENETDOWN;
                error=error?win_error(error):0;
            }
            if(s->connecting && (p.revents&(POLLOUT|POLLERR|POLLHUP))) {
                if(async_record(s,16,error))s->connecting=0;
            }
            if(p.revents&POLLOUT)async_record(s,2,error);
            if(p.revents&POLLPRI)async_record(s,4,error); /* FD_OOB */
            if(p.revents&POLLIN) {
                if(s->listening)async_record(s,8,error);
                else {
                    unsigned available=0,length=4;struct ciuki_socket_option o={.size=sizeof(o),.version=1,.fd=fd,.level=SOL_SOCKET,.name=SO_RX_BYTES,.value=WP(&available),.length=WP(&length)};
                    int e=native(CIUKI_SYS_SOCKOPT,(uintptr_t)&o,0,0,0);
                    if(s->type!=SOCK_STREAM || available)async_record(s,1,error);
                    else if(!e)async_record(s,32,error);
                }
            }
            if(p.revents&POLLHUP)async_record(s,32,error);
        }
        unlock();release(fd);
    }
    overlapped_step();
    for(unsigned i=0;i<8;i++)async_lookup_step(i);
}
static DWORD W32API async_main(void *unused)
{
    uint32_t epoch=(uint32_t)(uintptr_t)unused;
    for(;;) {
        lock();int alive=starts && epoch==generation;if(!alive && epoch==async_worker_live)async_worker_live=0;unlock();if(!alive)return 0;
        async_step();async_sleep(10);
    }
}
static int async_initialize(void)
{
    lock();
    if(draining) { unlock();return fail(10093); }
    if(!async_thread) {
        async_thread=async_proc("kernel32.dll","CreateThread");async_close=async_proc("kernel32.dll","CloseHandle");
        async_sleep=async_proc("kernel32.dll","Sleep");async_post=async_proc("user32.dll","PostMessageA");
        async_is_window=async_proc("user32.dll","IsWindow");
        async_set=async_proc("kernel32.dll","SetEvent");async_reset=async_proc("kernel32.dll","ResetEvent");
        async_create_event=async_proc("kernel32.dll","CreateEventA");async_wait=async_proc("kernel32.dll","WaitForMultipleObjectsEx");
    }
    int ready=async_thread && async_close && async_sleep && async_set && async_reset;
    int launch=ready && async_worker_live!=generation;uint32_t epoch=generation;if(launch)async_worker_live=epoch;
    unlock();if(!ready)return fail(10045);
    if(launch) {
        HANDLE thread=async_thread(0,128*1024,async_main,(void *)(uintptr_t)epoch,0,0);
        if(!thread) { lock();async_worker_live=0;unlock();return fail(10055); }
        async_close(thread);
    }
    return 0;
}
static void async_cleanup(void)
{
    /* Called under guard by final WSACleanup. Cancellation is serialized
     * against both completion-buffer writes and completion posting. */
    overlapped_cleanup();
    if(w32_exit_takeover())async_worker_live=0;
    for(unsigned i=0;i<8;i++)if(w32_exit_takeover())async_hosts[i].busy=0;
    for(unsigned i=0;i<8;i++)if(async_hosts[i].token) {
        struct ciuki_resolve_query *q=&async_hosts[i].query;
        if(q->token && q->status==4) { q->action=CIUKI_RESOLVE_CANCEL;(void)native(CIUKI_SYS_RESOLVE4,(uintptr_t)q,0,0,0); }
        async_hosts[i].token=0;
    }
}
static int async_select(uintptr_t h,HWND window,UINT message,HANDLE event,unsigned mask)
{
    if(!initialized())return -1;if(mask&~0x3fu)return fail(10022);
    if(mask && ((!window && !event) || (window && !message)))return fail(10022);
    if(async_initialize())return -1;
    if(window && !async_post)return fail(10045);
    int fd=acquire(h,0);if(fd<0)return -1;
    int r=native(CIUKI_SYS_FCNTL,(uintptr_t)fd,F_GETFL,0,0);
    if(r>=0)r=native(CIUKI_SYS_FCNTL,(uintptr_t)fd,F_SETFL,(unsigned)r|O_NONBLOCK,0);
    release(fd);if(r<0)return result(r);
    lock();struct ws_slot *s=async_slot(h);if(!s) { unlock();return fail(10038); }
    s->window=window;s->message=message;s->event=event;s->mask=s->armed=mask;s->recorded=0;
    s->nonblocking=1;
    w32_fill(s->errors,0,sizeof(s->errors));unlock();return 0;
}
int W32API WSAAsyncSelect(uintptr_t s,HWND w,UINT msg,int32_t events) { return async_select(s,w,msg,0,(unsigned)events); }
int W32API WSAEventSelect(uintptr_t s,HANDLE e,int32_t events) { return async_select(s,0,0,e,(unsigned)events); }
int W32API WSAEnumNetworkEvents(uintptr_t h,HANDLE event,struct ws_network_events *out)
{
    if(!initialized())return -1;if(!out)return fail(10014);
    lock();struct ws_slot *s=async_slot(h);if(!s) { unlock();return fail(10038); }
    if(event && (!async_reset || !async_reset(event))) { unlock();return fail(10022); }
    w32_fill(out,0,sizeof(*out));out->events=(int32_t)s->recorded;
    for(unsigned i=0;i<6;i++)out->errors[i]=s->errors[i];s->recorded=0;unlock();return 0;
}
HANDLE W32API WSACreateEvent(void)
{ if(async_initialize() || !async_create_event)return 0;return async_create_event(0,1,0,0); }
BOOL W32API WSACloseEvent(HANDLE e) { if(async_initialize())return 0;return async_close(e); }
BOOL W32API WSASetEvent(HANDLE e) { if(async_initialize())return 0;return async_set(e); }
BOOL W32API WSAResetEvent(HANDLE e) { if(async_initialize())return 0;return async_reset(e); }
DWORD W32API WSAWaitForMultipleEvents(DWORD count,const HANDLE *events,BOOL all,DWORD timeout,BOOL alertable)
{ if(!count || count>64 || !events) { fail(10022);return ~0u; }if(async_initialize() || !async_wait)return ~0u;return async_wait(count,events,all,timeout,alertable); }
uintptr_t W32API WSAAsyncGetHostByName(HWND window,UINT message,const char *name,char *buffer,int bytes)
{
    if(!initialized())return 0;
    if(!window || !message || !name || !buffer || bytes<0) { fail(10014);return 0; }
    unsigned n=0;while(n<254 && name[n])n++;if(!n || n==254) { fail(11001);return 0; }
    if(async_initialize() || !async_post)return 0;
    struct ws_thread *owner=thread_data();if(!owner)return 0;
    uint32_t address=0;int local=resolve_local(name,&address);
    lock();struct ws_async_host *h=0;
    if(!starts) { unlock();thread_done(owner);fail(10093);return 0; }
    if(next_async<0x7fffffffU)for(unsigned i=0;i<8;i++)if(!async_hosts[i].token && !async_hosts[i].busy) { h=&async_hosts[i];break; }
    if(!h) { unlock();thread_done(owner);fail(10055);return 0; }
    *h=(struct ws_async_host){.token=next_async++,.window=window,.message=message,.buffer=buffer,.bytes=bytes,.kind=1,.generation=generation};
    w32_copy(h->name,name,n+1);
    h->query=(struct ciuki_resolve_query){.size=sizeof(h->query),.version=2,.action=CIUKI_RESOLVE_START,.address=address};
    if(!local) {
        h->query.name=WP(h->name);h->query.name_bytes=n+1;
        int r=native(CIUKI_SYS_RESOLVE4,(uintptr_t)&h->query,0,0,0);h->query.name=h->query.name_bytes=0;
        if(r<0) { h->token=0;unlock();thread_done(owner);fail(win_error(-r));return 0; }
    }
    uintptr_t token=h->token;unlock();thread_done(owner);return token;
}
int W32API WSACancelAsyncRequest(uintptr_t token)
{
    if(!initialized())return -1;lock();
    for(unsigned i=0;i<8;i++)if(token && async_hosts[i].token==token) {
        struct ciuki_resolve_query *q=&async_hosts[i].query;
        if(q->token && q->status==4) { q->action=CIUKI_RESOLVE_CANCEL;(void)native(CIUKI_SYS_RESOLVE4,(uintptr_t)q,0,0,0); }
        async_hosts[i].token=0;unlock();return 0;
    }
    unlock();return fail(10022);
}

static uintptr_t async_lookup(HWND window,UINT message,int kind,const char *name,int number,
    const char *protocol,char *buffer,int bytes)
{
    if(!initialized())return 0;
    if(!window || !message || !buffer || bytes<0 || ((kind==4 || kind==6) && !name)) { fail(10014);return 0; }
    unsigned n=0,p=0;
    if(name) { while(n<254 && name[n])n++;if(n==254) { fail(10014);return 0; } }
    if(protocol) { while(p<8 && protocol[p])p++;if(p==8) { fail(11004);return 0; } }
    if(async_initialize() || !async_post)return 0;
    lock();struct ws_async_host *h=0;
    if(starts && next_async<0x7fffffffU)for(unsigned i=0;i<8;i++)if(!async_hosts[i].token && !async_hosts[i].busy) { h=&async_hosts[i];break; }
    if(!h) { unlock();fail(starts?10055:10093);return 0; }
    *h=(struct ws_async_host){.token=next_async++,.window=window,.message=message,.buffer=buffer,.bytes=bytes,
        .kind=kind,.number=number,.generation=generation};
    if(name)w32_copy(h->name,name,n+1);if(protocol)w32_copy(h->protocol,protocol,p+1);
    uintptr_t token=h->token;unlock();return token;
}
uintptr_t W32API WSAAsyncGetHostByAddr(HWND w,UINT m,const char *a,int n,int family,char *b,int bytes)
{
    if(!initialized())return 0;
    if(!a || n!=4 || family!=AF_INET) { fail(family!=AF_INET?10047:10014);return 0; }
    int ip;w32_copy(&ip,a,4);return async_lookup(w,m,2,0,ip,0,b,bytes);
}
uintptr_t W32API WSAAsyncGetProtoByNumber(HWND w,UINT m,int n,char *b,int bytes)
{ return async_lookup(w,m,3,0,n,0,b,bytes); }
uintptr_t W32API WSAAsyncGetProtoByName(HWND w,UINT m,const char *n,char *b,int bytes)
{ return async_lookup(w,m,4,n,0,0,b,bytes); }
uintptr_t W32API WSAAsyncGetServByPort(HWND w,UINT m,int n,const char *p,char *b,int bytes)
{ return async_lookup(w,m,5,0,n,p,b,bytes); }
uintptr_t W32API WSAAsyncGetServByName(HWND w,UINT m,const char *n,const char *p,char *b,int bytes)
{ return async_lookup(w,m,6,n,0,p,b,bytes); }

static void async_lookup_step(unsigned i)
{
    lock();struct ws_async_host *h=&async_hosts[i];
    if(!starts || !h->token || h->busy || h->generation!=generation) { unlock();return; }
    h->busy=1;struct ws_async_host job=*h;unlock();
    int error=0;char name[254]={0},protocol[8]={0};uint32_t address=0;int16_t number=0;
    if(job.kind==1) {
        if(job.query.status==4) {
            /* The token stays in the shared record so cleanup/cancel can
             * cancel the exact DNS request, serialized against this poll. */
            lock();
            if(h->token==job.token) {
                h->query.action=CIUKI_RESOLVE_POLL;
                int r=native(CIUKI_SYS_RESOLVE4,(uintptr_t)&h->query,0,0,0);
                if(r<0)error=win_error(-r);job.query=h->query;
            }
            unlock();
        }
        if(!error && job.query.status==4) { lock();h->busy=0;unlock();return; }
        if(!error && job.query.status)error=job.query.status==2?11002:11001;
        address=job.query.address;w32_copy(name,job.name,w32_strlen(job.name)+1);
    } else if(job.kind==2) {
        struct ws_hostent *r=gethostbyaddr((const char *)&job.number,4,AF_INET);
        if(!r)error=WSAGetLastError();else { w32_copy(name,r->name,w32_strlen(r->name)+1);w32_copy(&address,r->addresses[0],4); }
    } else if(job.kind==3 || job.kind==4) {
        struct ws_protoent *r=job.kind==3?getprotobynumber(job.number):getprotobyname(job.name);
        if(!r)error=WSAGetLastError();else { number=r->protocol;w32_copy(name,r->name,w32_strlen(r->name)+1); }
    } else {
        struct ws_servent *r=job.kind==5?getservbyport(job.number,*job.protocol?job.protocol:0):getservbyname(job.name,*job.protocol?job.protocol:0);
        if(!r)error=WSAGetLastError();else { number=r->port;w32_copy(name,r->name,w32_strlen(r->name)+1);w32_copy(protocol,r->protocol,w32_strlen(r->protocol)+1); }
    }
    unsigned name_bytes=w32_strlen(name)+1,protocol_bytes=w32_strlen(protocol)+1;
    unsigned required=job.kind<=2?sizeof(struct ws_hostent)+sizeof(char *)*3+4+name_bytes:
        job.kind<=4?sizeof(struct ws_protoent)+sizeof(char *)+name_bytes:
        sizeof(struct ws_servent)+sizeof(char *)+name_bytes+protocol_bytes;
    lock();h=&async_hosts[i];
    if(starts && h->token==job.token && h->generation==generation && (!async_is_window || async_is_window(job.window))) {
        if(!error && (unsigned)job.bytes<required)error=10055;
        if(!error) {
            char *base=job.buffer,*zero=0;
            unsigned record_bytes=job.kind<=2?sizeof(struct ws_hostent):job.kind<=4?sizeof(struct ws_protoent):sizeof(struct ws_servent);
            char **aliases=(void *)(base+record_bytes);w32_copy(aliases,&zero,sizeof(zero));
            char *text=(char *)(aliases+1);
            if(job.kind<=2) {
                char **addresses=(void *)text;char *ip=(char *)(addresses+2);text=ip+4;
                w32_copy(addresses,&ip,sizeof(ip));w32_copy(addresses+1,&zero,sizeof(zero));w32_copy(ip,&address,4);
                struct ws_hostent r={text,aliases,AF_INET,4,addresses};w32_copy(base,&r,sizeof(r));
            } else if(job.kind<=4) {
                struct ws_protoent r={text,aliases,number};w32_copy(base,&r,sizeof(r));
            } else {
                char *p=text+name_bytes;struct ws_servent r={text,aliases,number,p};
                w32_copy(base,&r,sizeof(r));w32_copy(p,protocol,protocol_bytes);
            }
            w32_copy(text,name,name_bytes);
        }
        if(async_post)async_post(job.window,job.message,(WPARAM)job.token,(LPARAM)(required|((unsigned)error<<16)));
    }
    h->token=0;h->busy=0;unlock();
}

#include "wsoverlapped.inc"
static unsigned async_pending(void)
{
    unsigned n=async_worker_live!=0;for(unsigned i=0;i<8;i++) {
        n+=async_hosts[i].busy!=0;
        n+=overlapped_jobs[i] && overlapped_jobs[i]->busy==1;
    }
    return n;
}
