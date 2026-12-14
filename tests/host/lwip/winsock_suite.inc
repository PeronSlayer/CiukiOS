/* Ownership and transport proof through wsock.c and the pinned native stack. */
#include "winsock_adapter.inc"
/* Linux host-only bounded join, without enabling unrelated GNU macros in
 * lwIP's endian headers. */
extern int pthread_timedjoin_np(pthread_t,void **,const struct timespec *);
extern void ws_test_enter(void),ws_test_exit(void),ws_test_step(void);
extern unsigned ws_test_allocations(void),ws_test_blocked(void),ws_test_leases(void);
extern int ws_test_socket_fd(uintptr_t),ws_test_hold_lease(uintptr_t),ws_test_release_lease(int);
extern int ws_test_draining(void);
extern int ws_test_startup(void),ws_test_async_variants(void),ws_test_catalog(void);
extern int ws_test_teb_reuse(void),ws_test_wsc(void);
extern int ws_test_pointer_growth(void);
extern unsigned ws_test_pointer_tables(void);
extern int ws_test_linger_receive(uintptr_t,uintptr_t);
extern int ws_test_large_buffers(void),ws_test_failure_records(void);
extern int ws_test_receive_post(uintptr_t),ws_test_receive_finish(unsigned *);
extern int ws_test_send_vector(uintptr_t,const char *,unsigned,unsigned *);
extern void *GetCurrentProcess(void),*GetCurrentThread(void);
extern int DuplicateHandle(void *,void *,void *,void **,uint32_t,int,uint32_t);
extern int TerminateThread(void *,uint32_t);
extern unsigned ws_test_tid(void);
extern unsigned ws_test_pending(uintptr_t);
extern unsigned ws_test_dns_token(unsigned);
extern void ws_test_terminated(unsigned);
extern uintptr_t ws_test_catalog_socket(unsigned);
extern int WSACleanup(void),WSAGetLastError(void),WSAIsBlocking(void),WSACancelBlockingCall(void);
extern void *WSASetBlockingHook(void *);
extern int WSAUnhookBlockingHook(void);
extern uintptr_t ws_socket(int,int,int),ws_accept(uintptr_t,void *,int *);
extern int closesocket(uintptr_t),ws_bind(uintptr_t,const void *,int),ws_connect(uintptr_t,const void *,int),ws_listen(uintptr_t,int);
extern int ws_recv(uintptr_t,char *,int,int),ws_send(uintptr_t,const char *,int,int);
extern int ws_getsockname(uintptr_t,void *,int *),ws_sendto(uintptr_t,const char *,int,int,const void *,int);
extern int ws_recvfrom(uintptr_t,char *,int,int,void *,int *);
extern int ioctlsocket(uintptr_t,int,uint32_t *);
extern int ws_setsockopt(uintptr_t,int,int,const char *,int),ws_getsockopt(uintptr_t,int,int,char *,int *);
struct facade_set { uint32_t count;uintptr_t socket[64]; };
extern int ws_select(int,struct facade_set *,struct facade_set *,struct facade_set *,const void *);
extern void *ws_gethostbyname(const char *);
extern int ws_getaddrinfo(const char *,const char *,const void *,void **);
extern void ws_freeaddrinfo(void *);
struct facade_host { char *name,**aliases;int16_t family,length;char **addresses; };
static unsigned facade_fd_count(void)
{
    unsigned count=0;sys_prot_t f=sys_arch_protect();
    for(unsigned i=0;i<CIUKI_OPEN_MAX;i++)count+=client.fds[i].object!=NULL;
    sys_arch_unprotect(f);return count;
}
struct facade_job { unsigned kind,tid,token;uintptr_t socket;int result,error;_Atomic int done; };
static void *facade_block(void *arg)
{
    struct facade_job *j=arg;ws_test_enter();j->tid=ws_test_tid();char byte=0;
    if(j->kind==0)j->result=ws_recv(j->socket,&byte,1,0);
    if(j->kind==1)j->result=(int)ws_accept(j->socket,0,0);
    if(j->kind==2) { struct ciuki_sockaddr_in a={.family=AF_INET,.port=PP_HTONS(443),.address=PP_HTONL(0xc0000201)};j->result=ws_connect(j->socket,&a,16); }
    if(j->kind==3) { struct facade_set set={.count=1,.socket={j->socket}};j->result=ws_select(0,&set,0,0,0); }
    if(j->kind==4) { void *answer=0;j->result=ws_getaddrinfo("cancelled-winsock.test","80",0,&answer);if(answer)ws_freeaddrinfo(answer); }
    if(j->kind==5)j->result=closesocket(j->socket);
    j->error=WSAGetLastError();ws_test_exit();atomic_store(&j->done,1);return NULL;
}
static unsigned hook_calls;
static int facade_hook(void)
{
    hook_calls++;CHECK(WSAIsBlocking());
    CHECK(ws_socket(AF_INET,SOCK_DGRAM,0)==UINTPTR_MAX && WSAGetLastError()==10036);
    CHECK(WSACleanup()==-1 && WSAGetLastError()==10036);
    CHECK(!WSACancelBlockingCall());return 0;
}
static void *resolver_worker(void *arg)
{
    ws_test_enter();char name[16];snprintf(name,sizeof(name),"127.0.0.%u",(unsigned)(uintptr_t)arg);
    struct facade_host *h=ws_gethostbyname(name);CHECK(h && !strcmp(h->name,name));
    ws_test_exit();return NULL;
}
static pthread_barrier_t resolver_barrier;
static void *resolver_parallel(void *arg)
{
    ws_test_enter();const char *name=(uintptr_t)arg==1?"127.0.0.11":"127.0.0.12";
    struct facade_host *h=ws_gethostbyname(name);CHECK(h);
    pthread_barrier_wait(&resolver_barrier);pthread_barrier_wait(&resolver_barrier);
    CHECK(!strcmp(h->name,name));ws_test_exit();return NULL;
}
static void facade_options(void)
{
    uintptr_t s=ws_socket(AF_INET,SOCK_STREAM,0),u=ws_socket(AF_INET,SOCK_DGRAM,0);CHECK(s!=UINTPTR_MAX && u!=UINTPTR_MAX);
    const int opts[]={0x1001,0x1002,8};
    for(unsigned i=0;i<3;i++) {
        int value=i==2?7:8192,n=4;CHECK(!ws_setsockopt(s,0xffff,opts[i],(char *)&value,4));value=0;
        /* SO_SNDBUF reports the fixed TCP_SND_BUF and SO_RCVBUF the fixed
         * receive window TCP_WND (sockets.c); fx-acc26 split the two when it
         * raised TCP_WND to 65535 (network-contract.md, TCP row). */
        CHECK(!ws_getsockopt(s,0xffff,opts[i],(char *)&value,&n) && n==4 && value==(i==2?1:i==0?TCP_SND_BUF:TCP_WND));
        n=3;CHECK(ws_getsockopt(s,0xffff,opts[i],(char *)&value,&n)==-1 && WSAGetLastError()==10014);
    }
    int value=4096,n=4;CHECK(!ws_setsockopt(u,0xffff,0x1002,(char *)&value,4));value=0;
    CHECK(!ws_getsockopt(u,0xffff,0x1002,(char *)&value,&n) && value==4096);
    value=-1;CHECK(ws_setsockopt(u,0xffff,0x1002,(char *)&value,4)==-1 && WSAGetLastError()==10022);
    uint16_t linger[2]={1,1},out[2]={0};n=4;
    CHECK(!ws_setsockopt(s,0xffff,0x80,(char *)linger,4));
    CHECK(!ws_getsockopt(s,0xffff,0x80,(char *)out,&n) && out[0]==1 && out[1]==1);
    linger[1]=31;CHECK(ws_setsockopt(s,0xffff,0x80,(char *)linger,4)==-1 && WSAGetLastError()==10022);
    CHECK(!closesocket(s) && !closesocket(u));drain();
    puts("PASS Winsock real options: fixed TCP/send budgets, mutable bounded UDP receive, BOOL keepalive, 4-byte linger, errors");
}
static void facade_q3_loopback(void)
{
    unsigned fds=facade_fd_count();
    uintptr_t server=ws_socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP),client_=ws_socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP);
    CHECK(server!=UINTPTR_MAX && client_!=UINTPTR_MAX);
    struct ciuki_sockaddr_in bind_address={.family=AF_INET,.port=PP_HTONS(27960)},
        loop={.family=AF_INET,.port=PP_HTONS(27960),.address=PP_HTONL(0x7f000001)},from={0};
    CHECK(!ws_bind(server,&bind_address,16));
    bind_address.port=PP_HTONS(27961);CHECK(!ws_bind(client_,&bind_address,16));
    uint32_t nonblock=1;
    CHECK(!ioctlsocket(server,(int)0x8004667eu,&nonblock) && !ioctlsocket(client_,(int)0x8004667eu,&nonblock));
    struct { int32_t seconds,microseconds; } timeout={0,0};
    struct facade_set set={.count=1,.socket={server}};
    CHECK(!ws_select(0,&set,0,0,&timeout) && !set.count);
    char packet[1400],reply[1400];int length=16;
    CHECK(ws_recvfrom(server,reply,sizeof(reply),0,&from,&length)==-1 && WSAGetLastError()==10035);
    /* The requested NET_Sleep-style select(socket+1,...), followed by
     * Sys_GetPacket's recvfrom. id's released win32 NET_Sleep is empty;
     * numeric UDP loopback is distinct from its internal NA_LOOPBACK.
     * Exercise binary OOB headers and full-sized Q3 UDP fragments. */
    for(unsigned turn=0;turn<8;turn++) {
        unsigned bytes=turn?sizeof(packet):17;
        for(unsigned i=0;i<bytes;i++)packet[i]=(char)(i+turn);
        memset(packet,0xff,4);
        CHECK(ws_sendto(client_,packet,(int)bytes,0,&loop,16)==(int)bytes);
        set=(struct facade_set){.count=1,.socket={server}};timeout.microseconds=20000;
        CHECK(ws_select((int)server+1,&set,0,0,&timeout)==1 && set.count==1 && set.socket[0]==server);
        CHECK(timeout.seconds==0 && timeout.microseconds==20000);
        uint32_t available=0;
        CHECK(!ioctlsocket(server,(int)0x4004667fu,&available) && available==bytes);
        length=16;
        CHECK(ws_recvfrom(server,reply,sizeof(reply),0,&from,&length)==(int)bytes && !memcmp(packet,reply,bytes));
        CHECK(length==16 && from.family==AF_INET && from.port==PP_HTONS(27961) && from.address==loop.address);
        CHECK(ws_sendto(server,reply,(int)bytes,0,&from,16)==(int)bytes);
        set=(struct facade_set){.count=1,.socket={client_}};
        CHECK(ws_select(0,&set,0,0,&timeout)==1 && set.count==1);
        length=16;
        CHECK(ws_recvfrom(client_,reply,sizeof(reply),0,&from,&length)==(int)bytes && !memcmp(packet,reply,bytes));
        CHECK(from.port==loop.port && from.address==loop.address);
    }
    /* Numeric loopback can also send to the same process's single socket. */
    CHECK(ws_sendto(server,"self",4,0,&loop,16)==4);
    set=(struct facade_set){.count=1,.socket={server}};
    CHECK(ws_select(0,&set,0,0,&timeout)==1);length=16;
    CHECK(ws_recvfrom(server,reply,sizeof(reply),0,&from,&length)==4 && !memcmp(reply,"self",4) && from.port==loop.port);
    set=(struct facade_set){.count=1,.socket={server}};timeout.microseconds=2000;uint64_t start=cu_now();
    CHECK(!ws_select(0,&set,0,0,&timeout) && !set.count && cu_now()>=start+2);
    CHECK(!closesocket(server) && !closesocket(client_));drain();CHECK(facade_fd_count()==fds);
    puts("PASS fx-t23q3 Winsock UDP 127.0.0.1: ANY bind, nonblocking recvfrom, NET_Sleep select, binary/1400-byte request/reply, self-send, timeout, fd baseline");
}
static void facade_catalog_traffic(void)
{
    for(unsigned i=0;i<5;i++) {
        uintptr_t listener=ws_test_catalog_socket(i),sender=ws_test_catalog_socket(i);CHECK(listener!=UINTPTR_MAX && sender!=UINTPTR_MAX);
        struct ciuki_sockaddr_in target=i>=2?(struct ciuki_sockaddr_in){.family=AF_IPX}:address(34100+i);
        int length=i>=2?14:16;
        CHECK(!ws_bind(listener,&target,length));
        int cap=length;CHECK(!ws_getsockname(listener,&target,&cap) && cap==length);
        uintptr_t receiver=listener;
        if(i!=1 && i!=2) {
            CHECK(!ws_listen(listener,1));CHECK(!ws_connect(sender,&target,length));
            receiver=ws_accept(listener,0,0);CHECK(receiver!=UINTPTR_MAX);
            CHECK(ws_send(sender,"catalog",7,0)==7);
        } else CHECK(ws_sendto(sender,"catalog",7,0,&target,length)==7);
        char text[16];CHECK(ws_recv(receiver,text,sizeof(text),0)==7 && !memcmp(text,"catalog",7));
        if(i>=3) { uint16_t zero[2]={1,0};CHECK(!ws_setsockopt(sender,0xffff,0x80,(char *)zero,4));CHECK(!ws_setsockopt(receiver,0xffff,0x80,(char *)zero,4)); }
        CHECK(!closesocket(sender) && !closesocket(receiver));if(receiver!=listener)CHECK(!closesocket(listener));drain();
    }
    puts("PASS Winsock communication from every returned catalogue record: TCP, UDP, IPX, SPX stream and sequenced packets");
}
static void facade_pressure(void)
{
    uintptr_t a=ws_test_catalog_socket(1),b=ws_test_catalog_socket(1);struct ciuki_sockaddr_in target=address(34120);
    CHECK(a!=UINTPTR_MAX && b!=UINTPTR_MAX && !ws_bind(b,&target,16));
    int cap=1024;CHECK(!ws_setsockopt(b,0xffff,0x1002,(char *)&cap,4));char packet[512]={0};
    for(unsigned i=0;i<3;i++)CHECK(ws_sendto(a,packet,sizeof(packet),0,&target,16)==sizeof(packet));
    CHECK(tcpip_callback_wait(core_barrier,NULL)==ERR_OK);
    uint32_t nonblock=1;CHECK(!ioctlsocket(b,(int)0x8004667eU,&nonblock));
    CHECK(ws_recv(b,packet,sizeof(packet),0)==512 && ws_recv(b,packet,sizeof(packet),0)==512);
    CHECK(ws_recv(b,packet,sizeof(packet),0)==-1 && WSAGetLastError()==10035);
    CHECK(!closesocket(a) && !closesocket(b));drain();
    uintptr_t l=ws_test_catalog_socket(0);a=ws_test_catalog_socket(0);target=address(34121);
    CHECK(!ws_bind(l,&target,16) && !ws_listen(l,1) && !ws_connect(a,&target,16));b=ws_accept(l,0,0);CHECK(b!=UINTPTR_MAX);
    CHECK(!ioctlsocket(a,(int)0x8004667eU,&nonblock));unsigned sent=0;int r;
    uint64_t deadline=cu_now()+2000;
    do { r=ws_send(a,packet,sizeof(packet),0);if(r>0)sent+=(unsigned)r; }while(r>=0 && sent<65536 && cu_now()<deadline);
    CHECK(r==-1 && WSAGetLastError()==10035 && sent<=2*TCP_WND+TCP_SND_BUF && sent>0);
    uint16_t zero[2]={1,0};CHECK(!ws_setsockopt(a,0xffff,0x80,(char *)zero,4));CHECK(!ws_setsockopt(b,0xffff,0x80,(char *)zero,4));
    CHECK(!closesocket(a) && !closesocket(b) && !closesocket(l));drain();
    puts("PASS Winsock bounded UDP receive pressure/drop and TCP send/receive backpressure within fixed budgets");
}
static unsigned facade_fill(int *held)
{
    int fd=net_socket_create(&client,AF_INET,SOCK_DGRAM,0);CHECK(fd>=0);
    held[0]=fd;unsigned count=1;int r;
    while((r=ws_native_model(CIUKI_SYS_FCNTL,(uintptr_t)fd,F_DUPFD_CLOEXEC,0,0))>=0)held[count++]=r;
    CHECK(r==-EMFILE && facade_fd_count()==CIUKI_OPEN_MAX);return count;
}
static void facade_unfill(const int *held,unsigned count)
{ for(unsigned i=0;i<count;i++)CHECK(!ws_native_model(CIUKI_SYS_CLOSE,(uintptr_t)held[i],0,0,0)); }
static void facade_full_close(void)
{
    unsigned baseline=facade_fd_count();uintptr_t u=ws_socket(AF_INET,SOCK_DGRAM,0),t=ws_socket(AF_INET,SOCK_STREAM,0);
    CHECK(u!=UINTPTR_MAX && t!=UINTPTR_MAX);int held[CIUKI_OPEN_MAX];unsigned count=facade_fill(held);
    CHECK(!closesocket(u) && !closesocket(t) && facade_fd_count()==CIUKI_OPEN_MAX-2 && !ws_test_leases());
    facade_unfill(held,count);drain();CHECK(facade_fd_count()==baseline);
    puts("PASS Winsock UDP/TCP close with all 128 native fds occupied by retained descriptions");
}
static void facade_abortive_idle(void)
{
    for(unsigned acknowledged=0;acknowledged<2;acknowledged++) {
        uintptr_t l=ws_socket(AF_INET,SOCK_STREAM,0),s=ws_socket(AF_INET,SOCK_STREAM,0);
        struct ciuki_sockaddr_in a=address(34140+acknowledged);
        CHECK(l!=UINTPTR_MAX && s!=UINTPTR_MAX && !ws_bind(l,&a,16) && !ws_listen(l,1) && !ws_connect(s,&a,16));
        uintptr_t peer=ws_accept(l,0,0);CHECK(peer!=UINTPTR_MAX);char text[8];
        if(acknowledged) {
            CHECK(ws_send(s,"acked",5,0)==5 && ws_recv(peer,text,sizeof(text),0)==5);
            uint64_t until=cu_now()+2000;while(ws_test_pending(s) && cu_now()<until)cu_sleep(1);
            CHECK(!ws_test_pending(s));
        }
        uint16_t zero[2]={1,0};CHECK(!ws_setsockopt(s,0xffff,0x80,(char *)zero,4));
        CHECK(!closesocket(s));CHECK(ws_recv(peer,text,sizeof(text),0)==-1 && WSAGetLastError()==10054);
        CHECK(!closesocket(peer) && !closesocket(l));drain();
    }
    puts("PASS Winsock abortive close resets idle and fully acknowledged streams; peer receives WSAECONNRESET");
}
static uintptr_t facade_wire(void)
{
    wire_syns=1;uintptr_t s=ws_test_catalog_socket(0);CHECK(s!=UINTPTR_MAX);
    struct ciuki_sockaddr_in a={.family=AF_INET,.address=PP_HTONL(0xc0000201),.port=PP_HTONS(33334)};
    CHECK(!ws_connect(s,&a,16));return s;
}
static void keepalive_expire(void *unused)
{ (void)unused;for(unsigned i=0;i<16000;i++)tcp_slowtmr(); }
static void facade_linger_keepalive(void)
{
    for(unsigned seconds=0;seconds<2;seconds++) {
        uintptr_t listener=ws_test_catalog_socket(0);struct ciuki_sockaddr_in a=address(34130+seconds);
        uint16_t policy[2]={1,(uint16_t)seconds};
        CHECK(listener!=UINTPTR_MAX && !ws_setsockopt(listener,0xffff,0x80,(char *)policy,4));
        CHECK(!ws_bind(listener,&a,16) && !ws_listen(listener,1) && !closesocket(listener));drain();
    }
    wire_blackhole=true;
    for(unsigned linger=0;linger<2;linger++) {
        uintptr_t s=facade_wire();uint16_t policy[2]={1,(uint16_t)linger};
        CHECK(!ws_setsockopt(s,0xffff,0x80,(char *)policy,4));
        CHECK(ws_send(s,"pending",7,0)==7);unsigned resets=wire_resets;uint64_t start=cu_now();
        if(linger) {
            uint32_t nonblock=1;CHECK(!ioctlsocket(s,(int)0x8004667eU,&nonblock));
            int held[CIUKI_OPEN_MAX];unsigned count=facade_fill(held);
            CHECK(closesocket(s)==-1 && WSAGetLastError()==10035);
            CHECK(facade_fd_count()==CIUKI_OPEN_MAX && !ws_test_leases());facade_unfill(held,count);
            int type=0,bytes=4;CHECK(!ws_getsockopt(s,0xffff,0x1008,(char *)&type,&bytes) && type==SOCK_STREAM);
            nonblock=0;CHECK(!ioctlsocket(s,(int)0x8004667eU,&nonblock));
            CHECK(WSASetBlockingHook(facade_hook));
            CHECK(closesocket(s)==-1 && WSAGetLastError()==10004 && !WSAIsBlocking());
            CHECK(!WSAUnhookBlockingHook());type=0;bytes=4;
            CHECK(!ws_getsockopt(s,0xffff,0x1008,(char *)&type,&bytes) && type==SOCK_STREAM);
            start=cu_now();
        }
        CHECK(!closesocket(s));if(linger)CHECK(cu_now()-start>=900 && cu_now()-start<3000);drain();CHECK(wire_resets>resets);
    }
    uintptr_t s=facade_wire();int on=1;CHECK(!ws_setsockopt(s,0xffff,8,(char *)&on,4));
    CHECK(tcpip_callback_wait(keepalive_expire,NULL)==ERR_OK);
    int error=0,bytes=4;CHECK(!ws_getsockopt(s,0xffff,0x1007,(char *)&error,&bytes) && error==10060);
    CHECK(!closesocket(s));drain();wire_blackhole=false;
    puts("PASS Winsock listener linger layouts, pending-data abortive/one-second linger RST; real keepalive timer exhaustion on silent peer");
}
static void facade_refused_receive(void)
{
    unsigned fds=facade_fd_count(),allocs=ws_test_allocations();
    uintptr_t l=ws_test_catalog_socket(0),s=ws_test_catalog_socket(0);
    struct ciuki_sockaddr_in a=address(34150);
    CHECK(l!=UINTPTR_MAX && s!=UINTPTR_MAX && !ws_bind(l,&a,16) && !ws_listen(l,1) && !ws_connect(s,&a,16));
    uintptr_t peer=ws_accept(l,0,0);CHECK(peer!=UINTPTR_MAX);
    uint32_t nonblock=1;uint16_t policy[2]={1,1};
    CHECK(!ioctlsocket(s,(int)0x8004667eU,&nonblock) && !ws_setsockopt(s,0xffff,0x80,(char *)policy,4));
    char data[512]={0};unsigned sent=0;int r;uint64_t until=cu_now()+2000;
    do { r=ws_send(s,data,sizeof(data),0);if(r>0)sent+=(unsigned)r; }while(r>=0 && sent<65536 && cu_now()<until);
    CHECK(r==-1 && WSAGetLastError()==10035 && ws_test_pending(s));
    int regression=ws_test_linger_receive(s,peer);
    if(regression)fprintf(stderr,"linger receive stage %d\n",regression);
    CHECK(!regression);
    uint16_t zero[2]={1,0};CHECK(!ws_setsockopt(s,0xffff,0x80,(char *)zero,4));
    CHECK(!closesocket(s) && !closesocket(peer) && !closesocket(l));drain();
    CHECK(!ws_test_leases() && facade_fd_count()==fds && ws_test_allocations()==allocs);
    puts("PASS Winsock refused linger close: worker interleaved after fd transfer preserves WSARecv, then exact payload/event completion and fd/allocation baselines");
}
static _Thread_local struct facade_job *self_victim;
static int facade_self_terminate(void)
{
    CHECK(WSAIsBlocking());void *self=GetCurrentThread(),*duplicate=NULL;
    if(self_victim->kind==4) { self_victim->token=ws_test_dns_token(self_victim->tid);CHECK(self_victim->token); }
    CHECK(DuplicateHandle(GetCurrentProcess(),self,GetCurrentProcess(),&duplicate,0,0,2) && duplicate && duplicate!=self);
    CHECK(TerminateThread(duplicate,42));CHECK(false);return 0;
}
static void *facade_self_block(void *arg)
{
    struct facade_job *j=arg;ws_test_enter();j->tid=ws_test_tid();self_victim=j;
    CHECK(WSASetBlockingHook(facade_self_terminate));char byte;
    if(j->kind==4) { void *answer=NULL;j->result=ws_getaddrinfo("self-terminated-winsock.test","80",NULL,&answer); }
    else j->result=ws_recv(j->socket,&byte,1,0);
    CHECK(false);return NULL;
}
static void facade_self_termination(void)
{
    for(unsigned kind=0;kind<=4;kind+=4) {
        CHECK(!ws_test_startup());unsigned fds=facade_fd_count(),allocs=ws_test_allocations();
        struct facade_job j={.kind=kind};pthread_t worker;dns_drop=true;
        if(!kind) {
            j.socket=ws_socket(AF_INET,SOCK_DGRAM,0);struct ciuki_sockaddr_in a=address(34151);
            CHECK(j.socket!=UINTPTR_MAX && !ws_bind(j.socket,&a,16));
        }
        CHECK(!pthread_create(&worker,NULL,facade_self_block,&j));
        /* Bound the wait before joining so a stranded cleanup cannot hang
         * the fixture indefinitely. No normal thread-exit release runs. */
        void *status=NULL;struct timespec deadline;CHECK(!clock_gettime(CLOCK_REALTIME,&deadline));deadline.tv_sec+=3;
        CHECK(!pthread_timedjoin_np(worker,&status,&deadline) && status==(void *)42);
        CHECK(!ws_test_leases() && ws_test_allocations()==allocs && !ws_test_dns_token(j.tid));
        if(kind==4) {
            struct ciuki_resolve_query q={.size=sizeof(q),.version=2,.action=CIUKI_RESOLVE_POLL,.token=j.token};
            CHECK(j.token && net_resolve_query(&client,&q,NULL)==-EINVAL);
        }
        uint64_t start=cu_now();CHECK(!WSACleanup() && cu_now()-start<1000);
        CHECK(!ws_test_startup() && !WSACleanup());drain();
        CHECK(facade_fd_count()==fds && ws_test_allocations()==allocs);dns_drop=false;
    }
    puts("PASS Winsock real duplicated self-handle termination from blocked recv/DNS: pre-cleanup, bounded restart and fd/allocation baselines");
}
struct udp_close_job { uintptr_t socket; _Atomic bool done; int result,error; };
static void *udp_close_run(void *arg)
{
    struct udp_close_job *job=arg;ws_test_enter();
    job->result=closesocket(job->socket);job->error=WSAGetLastError();job->done=true;ws_test_exit();return NULL;
}
static void *udp_cleanup_run(void *arg)
{
    struct udp_close_job *job=arg;ws_test_enter();
    job->result=WSACleanup();job->done=true;ws_test_exit();return NULL;
}
static void *udp_other_socket_run(void *arg)
{
    struct udp_close_job *job=arg;ws_test_enter();uint32_t nonblocking=1;char byte;
    CHECK(!ioctlsocket(job->socket,(int)0x8004667eU,&nonblocking));
    CHECK(ws_recv(job->socket,&byte,1,0)==-1 && WSAGetLastError()==10035);
    job->result=0;job->done=true;ws_test_exit();return NULL;
}
static int udp_close_call(int fd)
{
    struct ciuki_socket_option q={.size=sizeof(q),.version=1,.fd=fd,.operation=CIUKI_SOCKOPT_CLOSE_WAIT_UDP};
    memcpy(user+4096,&q,sizeof(q));return call(CIUKI_SYS_SOCKOPT,4096,0,0,0);
}
static void udp_close_validation(int fd)
{
    struct ciuki_socket_option base={.size=sizeof(base),.version=1,.fd=fd,.operation=CIUKI_SOCKOPT_CLOSE_WAIT_UDP};
    for(unsigned i=0;i<9;i++) {
        struct ciuki_socket_option q=base;
        switch(i) {
        case 0:q.size--;break;case 1:q.version++;break;case 2:q.operation++;break;
        case 3:q.level=1;break;case 4:q.name=1;break;case 5:q.value=UINT32_MAX;break;
        case 6:q.length=1;break;case 7:q.reserved[0]=1;break;case 8:q.reserved[1]=1;break;
        }
        memcpy(user+4096,&q,sizeof(q));
        CHECK(call(CIUKI_SYS_SOCKOPT,4096,0,0,0)==-EINVAL && file_fd_object(&client,fd) && !live_pins);
    }
    memcpy(user+4096,&base,sizeof(base));
    CHECK(call(CIUKI_SYS_SOCKOPT,4096,1,0,0)==-EINVAL && file_fd_object(&client,fd));
    CHECK(call(CIUKI_SYS_SOCKOPT,4096,0,1,0)==-EINVAL && file_fd_object(&client,fd));
    CHECK(call(CIUKI_SYS_SOCKOPT,4096,0,0,1)==-EINVAL && file_fd_object(&client,fd));
    CHECK(call(CIUKI_SYS_SOCKOPT,UINT32_MAX,0,0,0)==-EFAULT);
    CHECK(udp_close_call(-1)==-EBADF);
    int regular_fd=file_fd_slot(&client,0);CHECK(regular_fd>=0);
    client.fds[regular_fd]=(struct proc_fd){&regular.object,0};
    CHECK(udp_close_call(regular_fd)==-ENOTSOCK && file_fd_object(&client,regular_fd)==&regular.object);
    client.fds[regular_fd]=(struct proc_fd){0};
}
static void winsock_udp_close_wait_tests(void)
{
    drain();unsigned before=net_socket_count();
    ws_test_enter();CHECK(!ws_test_startup());
    uintptr_t s=ws_socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP);CHECK(s!=UINTPTR_MAX);
    struct ciuki_sockaddr_in a={.family=AF_INET,.port=PP_HTONS(27960)};
    CHECK(!ws_bind(s,&a,sizeof(a)));
    int old_fd=ws_test_socket_fd(s);CHECK(old_fd>=0);
    uintptr_t other=ws_socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP);CHECK(other!=UINTPTR_MAX);
    struct ciuki_sockaddr_in other_address=address(27961);CHECK(!ws_bind(other,&other_address,sizeof(other_address)));
    control_paused=control_unpause=false;pause_control=true;
    struct udp_close_job job={.socket=s};pthread_t worker;
    CHECK(!pthread_create(&worker,NULL,udp_close_run,&job));
    uint64_t end=cu_now()+2000;while(!control_paused) { CHECK(cu_now()<end);cu_sleep(1); }
    cu_sleep(20);CHECK(!job.done);
    /* A third thread must finish a real nonblocking facade receive while
     * close waits. A bounded join catches the old process-wide spinlock. */
    struct udp_close_job progress={.socket=other};pthread_t peer;
    CHECK(!pthread_create(&peer,NULL,udp_other_socket_run,&progress));
    struct timespec deadline;CHECK(!clock_gettime(CLOCK_REALTIME,&deadline));deadline.tv_sec+=3;
    CHECK(!pthread_timedjoin_np(peer,NULL,&deadline) && progress.done && !progress.result && !job.done);
    /* Keep a NEW lease at the old native fd across close completion. A
     * startup generation alone cannot distinguish these two uses. */
    int held=ws_test_hold_lease(other);CHECK(held==old_fd && ws_test_leases()==1);
    /* The worker still owns the old endpoint and its UDP port. */
    int fresh=net_socket_create(&client,AF_INET,SOCK_DGRAM,0);CHECK(fresh>=0);
    CHECK(net_socket_bind(&client,fresh,&a,NULL)==-EADDRINUSE);
    pause_control=false;control_unpause=true;
    CHECK(!clock_gettime(CLOCK_REALTIME,&deadline));deadline.tv_sec+=3;
    CHECK(!pthread_timedjoin_np(worker,NULL,&deadline) && job.done && !job.result);
    CHECK(ws_test_leases()==1 && !ws_test_release_lease(held) && !ws_test_leases());
    CHECK(!closesocket(other));
    CHECK(!net_socket_bind(&client,fresh,&a,NULL));
    /* Exercise the production SOCKOPT dispatcher, not only the facade's
     * descriptor adapter. Malformed controls do not consume the descriptor. */
    udp_close_validation(fresh);
    sys_prot_t f=sys_arch_protect();int duplicate=file_fd_slot(&client,0);CHECK(duplicate>=0);
    struct proc_object *o=file_fd_object(&client,fresh);o->retain(o);
    client.fds[duplicate]=(struct proc_fd){o,0};net_fd_changed(&client,(unsigned)duplicate);sys_arch_unprotect(f);
    CHECK(!udp_close_call(fresh));
    int conflict=net_socket_create(&client,AF_INET,SOCK_DGRAM,0);CHECK(conflict>=0);
    CHECK(net_socket_bind(&client,conflict,&a,NULL)==-EADDRINUSE);
    CHECK(!udp_close_call(duplicate));
    CHECK(!net_socket_bind(&client,conflict,&a,NULL));
    CHECK(!udp_close_call(conflict));
    CHECK(!WSACleanup());ws_test_exit();CHECK(net_socket_count()==before);

    /* A reused and then released lease must not hide a still pending close
     * from final cleanup. Cleanup cancels it and waits before restart. */
    ws_test_enter();CHECK(!ws_test_startup());
    s=ws_socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP);other=ws_socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP);
    CHECK(s!=UINTPTR_MAX && other!=UINTPTR_MAX && !ws_bind(s,&a,sizeof(a)));
    old_fd=ws_test_socket_fd(s);control_paused=control_unpause=false;pause_control=true;
    job=(struct udp_close_job){.socket=s};CHECK(!pthread_create(&worker,NULL,udp_close_run,&job));
    end=cu_now()+2000;while(!control_paused) { CHECK(cu_now()<end);cu_sleep(1); }
    held=ws_test_hold_lease(other);CHECK(held==old_fd && !ws_test_release_lease(held) && !ws_test_leases());
    struct udp_close_job cleanup={0};CHECK(!pthread_create(&peer,NULL,udp_cleanup_run,&cleanup));
    end=cu_now()+2000;while(!ws_test_draining()) { CHECK(cu_now()<end);cu_sleep(1); }
    cu_sleep(20);CHECK(!cleanup.done && !job.done);
    pause_control=false;control_unpause=true;
    CHECK(!clock_gettime(CLOCK_REALTIME,&deadline));deadline.tv_sec+=3;
    CHECK(!pthread_timedjoin_np(worker,NULL,&deadline) && job.done && job.result==-1 && job.error==10004);
    CHECK(!pthread_timedjoin_np(peer,NULL,&deadline) && cleanup.done && !cleanup.result);
    CHECK(!ws_test_leases() && !ws_test_startup() && !WSACleanup());ws_test_exit();drain();
    CHECK(net_socket_count()==before);
    puts("PASS Winsock UDP paused deletion: unrelated facade progress, fd/lease generation reuse, immediate rebind, duplicate lifetime and production SOCKOPT validation");
    puts("PASS Winsock final cleanup waits for pending UDP deletion after fd/lease reuse, cancels close and restarts cleanly");
}
static void native_linger_bound(void)
{
    wire_blackhole=true;wire_syns=1;
    int fd=net_socket_create(&client,AF_INET,SOCK_STREAM|SOCK_NONBLOCK,0);CHECK(fd>=0);
    struct ciuki_sockaddr_in a={.family=AF_INET,.address=PP_HTONL(0xc0000201),.port=PP_HTONS(33334)};
    CHECK(net_socket_connect(&client,fd,&a,NULL)==-EINPROGRESS);
    struct ciuki_pollfd p={fd,POLLOUT,0};CHECK(net_poll(&client,&p,1,2000,NULL)==1);
    struct ciuki_socket_linger policy={1,30},out={0};unsigned n=sizeof(policy);
    CHECK(!net_socket_option(&client,fd,1,SOL_SOCKET,SO_LINGER,&policy,&n,NULL));n=sizeof(out);
    CHECK(!net_socket_option(&client,fd,0,SOL_SOCKET,SO_LINGER,&out,&n,NULL) && out.seconds==30);
    CHECK(net_socket_io(&client,fd,"unacked",7,0,NULL,true,NULL)==7);
    int unrelated=net_socket_create(&client,AF_INET,SOCK_DGRAM,0);CHECK(unrelated>=0);
    control_paused=control_unpause=false;pause_control=true;unsigned resets=wire_resets;
    uint64_t start=cu_now();CHECK(!file_close(&client,fd) && cu_now()-start<250);
    uint64_t until=cu_now()+2000;while(!control_paused && cu_now()<until)cu_sleep(1);CHECK(control_paused);
    CHECK(!file_close(&client,unrelated));start=cu_now();pause_control=false;control_unpause=true;
    drain();uint64_t elapsed=cu_now()-start;CHECK(elapsed>=500 && elapsed<2000 && wire_resets>resets);
    wire_blackhole=false;
    printf("PASS native 30-second linger round trip, immediate close, control worker and unrelated socket reclaimed in %llu ms (<2000)\n",(unsigned long long)elapsed);
}
/* fx-bc-nw6: TCP urgent data through the facade and the pinned stack's URG
 * flag (patch 0012), as "Protocol-Independent Out-of-Band Data" describes. */
/* fx-dplaylan round 4: receive buffers above one native transfer (dpwsockx's
 * 64 KiB WSARecv with a completion routine and 64 KiB recvfrom), scattered and
 * event-signalled receives, a 70000-byte overlapped stream send, and the
 * WSAEMSGSIZE of a datagram above one transfer. */
static void facade_large_buffers(void)
{
    unsigned fds=facade_fd_count();int r=ws_test_large_buffers();
    if(r)printf("FAIL large buffers step %d\n",r);
    CHECK(!r);drain();CHECK(facade_fd_count()==fds);
    r=ws_test_failure_records();if(r)printf("FAIL failure records step %d\n",r);
    CHECK(!r);drain();CHECK(facade_fd_count()==fds);
    puts("PASS fx-dplaylan Winsock failure records: refusing function and error, no record for WSAEWOULDBLOCK, 65 per process");
    puts("PASS fx-dplaylan Winsock receive buffers above one native transfer: 64 KiB overlapped WSARecv with completion routine, 64 KiB recvfrom, scattered/event WSARecvFrom, 70000-byte stream WSASend/WSARecv, oversized datagram WSAEMSGSIZE");
}
/* fx-cxwssend: payload exceeds both the native chunk and the peer's receive
 * window. A delayed reader forces the send to retain ownership while full. */
static char stream_sent[180000],stream_got[180000];
struct facade_send_job { uintptr_t socket;unsigned kind,bytes;int result,error;_Atomic int done; };
static int facade_send_call(uintptr_t s,unsigned kind,unsigned *bytes)
{
    if(kind==2)return ws_test_send_vector(s,stream_sent,sizeof(stream_sent),bytes);
    if(kind==1)return ws_sendto(s,stream_sent,sizeof(stream_sent),0,0,0);
    return ws_send(s,stream_sent,sizeof(stream_sent),0);
}
static void *facade_send_worker(void *arg)
{
    struct facade_send_job *j=arg;ws_test_enter();
    j->result=facade_send_call(j->socket,j->kind,&j->bytes);j->error=WSAGetLastError();
    ws_test_exit();atomic_store(&j->done,1);return NULL;
}
static void facade_send_join(pthread_t worker)
{
    struct timespec deadline;CHECK(!clock_gettime(CLOCK_REALTIME,&deadline));deadline.tv_sec+=4;
    CHECK(!pthread_timedjoin_np(worker,NULL,&deadline));
}
static void facade_stream_pair(uintptr_t *s,uintptr_t *peer)
{
    uintptr_t listener=ws_socket(AF_INET,SOCK_STREAM,0);*s=ws_socket(AF_INET,SOCK_STREAM,0);
    struct ciuki_sockaddr_in a=address(0);int length=16;
    CHECK(listener!=UINTPTR_MAX && *s!=UINTPTR_MAX && !ws_bind(listener,&a,16) &&
        !ws_getsockname(listener,&a,&length) && !ws_listen(listener,1) && !ws_connect(*s,&a,16));
    *peer=ws_accept(listener,0,0);CHECK(*peer!=UINTPTR_MAX && !closesocket(listener));
}
static void facade_stream_close(uintptr_t s,uintptr_t peer)
{
    if(s!=UINTPTR_MAX) {
        uint16_t abortive[2]={1,0};CHECK(!ws_setsockopt(s,0xffff,0x80,(char *)abortive,4));
        CHECK(!closesocket(s));
    }
    CHECK(!closesocket(peer));drain();
}
static void facade_stream_sends(void)
{
    unsigned fds=facade_fd_count(),allocs=ws_test_allocations();
    for(unsigned i=0;i<sizeof(stream_sent);i++)stream_sent[i]=(char)(i*11+i/251);
    for(unsigned kind=0;kind<3;kind++) {
        uintptr_t s,peer;facade_stream_pair(&s,&peer);uint32_t timeout=3000,on=1;
        CHECK(!ws_setsockopt(s,0xffff,0x1005,(char *)&timeout,4));
        CHECK(!ioctlsocket(peer,(int)0x8004667eU,&on));
        struct facade_send_job j={.socket=s,.kind=kind,.bytes=0xdeadbeef};pthread_t worker;
        CHECK(!pthread_create(&worker,NULL,facade_send_worker,&j));
        uint64_t until=cu_now()+2000;while(!ws_test_blocked() && !atomic_load(&j.done) && cu_now()<until)cu_sleep(1);
        CHECK(ws_test_blocked()==1 && !atomic_load(&j.done));
        unsigned got=0;until=cu_now()+3000;
        while(got<sizeof(stream_got) && cu_now()<until) {
            int n=ws_recv(peer,stream_got+got,sizeof(stream_got)-got,0);
            if(n>0)got+=(unsigned)n;else { CHECK(n==-1 && WSAGetLastError()==10035);cu_sleep(1); }
        }
        facade_send_join(worker);
        CHECK(got==sizeof(stream_got) && !memcmp(stream_got,stream_sent,got));
        CHECK(j.result==(kind==2?0:(int)sizeof(stream_sent)) && (kind!=2 || j.bytes==sizeof(stream_sent)));
        facade_stream_close(s,peer);
    }
    for(unsigned kind=0;kind<=2;kind+=2) {
        uintptr_t s,peer;facade_stream_pair(&s,&peer);uint32_t timeout=60;
        CHECK(!ws_setsockopt(s,0xffff,0x1005,(char *)&timeout,4));unsigned bytes=0xdeadbeef;
        uint64_t start=cu_now();CHECK(facade_send_call(s,kind,&bytes)==-1 && WSAGetLastError()==10060);
        CHECK(cu_now()-start>=50 && cu_now()-start<1000 && bytes==0xdeadbeef);
        int n=ws_recv(peer,stream_got,sizeof(stream_got),0);
        CHECK(n>0 && n<(int)sizeof(stream_sent) && !memcmp(stream_got,stream_sent,(unsigned)n));
        facade_stream_close(s,peer);
        /* Nonblocking semantics are unchanged even with SO_SNDTIMEO. */
        facade_stream_pair(&s,&peer);uint32_t on=1;timeout=1;
        CHECK(!ws_setsockopt(s,0xffff,0x1005,(char *)&timeout,4) && !ioctlsocket(s,(int)0x8004667eU,&on));
        bytes=0xdeadbeef;int r=facade_send_call(s,kind,&bytes);
        unsigned first=kind==2?bytes:(unsigned)r;
        CHECK(r>=0 && first>0 && first<=CIUKI_SOCKET_IO_MAX && first<sizeof(stream_sent));
        uint64_t until=cu_now()+2000;unsigned total=first;
        while(r>=0 && total<2000000 && cu_now()<until) {
            bytes=0xdeadbeef;r=facade_send_call(s,kind,&bytes);
            if(r>=0)total+=kind==2?bytes:(unsigned)r;
        }
        CHECK(r==-1 && WSAGetLastError()==10035 && (kind!=2 || bytes==0xdeadbeef));
        facade_stream_close(s,peer);
    }
    /* The legacy hook cancels after some data was queued. */
    uintptr_t s,peer;facade_stream_pair(&s,&peer);CHECK(WSASetBlockingHook(facade_hook));
    CHECK(ws_send(s,stream_sent,sizeof(stream_sent),0)==-1 && WSAGetLastError()==10004 && !WSAIsBlocking());
    CHECK(!WSAUnhookBlockingHook());
    int n=ws_recv(peer,stream_got,sizeof(stream_got),0);CHECK(n>0 && !memcmp(stream_got,stream_sent,(unsigned)n));
    facade_stream_close(s,peer);
    /* A peer thread closes the public sending handle while it is blocked. */
    facade_stream_pair(&s,&peer);struct facade_send_job j={.socket=s,.kind=2,.bytes=0xdeadbeef};pthread_t worker;
    CHECK(!pthread_create(&worker,NULL,facade_send_worker,&j));
    uint64_t until=cu_now()+2000;while(!ws_test_blocked() && !atomic_load(&j.done) && cu_now()<until)cu_sleep(1);
    CHECK(ws_test_blocked()==1 && !atomic_load(&j.done) && !closesocket(s));facade_send_join(worker);
    CHECK(j.result==-1 && j.error==10004 && j.bytes==0xdeadbeef);facade_stream_close(UINTPTR_MAX,peer);
    CHECK(!ws_test_leases() && facade_fd_count()==fds && ws_test_allocations()==allocs);
    puts("PASS fx-cxwssend real streams: delayed-reader 180000-byte send/sendto/scattered WSASend, partial-progress timeout, nonblocking short/wouldblock, hook/close cancellation, fd/allocation baselines");
}
/* fx-dplaylan round 5 (lan-departure-kill, three qemu-t23 guests): the
 * leaver's machine stopped right after its process was killed, so its peers
 * saw no FIN and no RST. Their DirectPlay sends kept its stream busy until
 * the send buffer (TCP_SND_BUF 11680) was full, about 104 s later; the next
 * blocking send then waited for TCP to give up, which upstream's TCP_MAXRTX
 * 12 puts about 19 minutes away, while dplayx held its session lock.
 * Windows 98 aborts after MaxDataRetries 5: when the fifth retransmission's
 * timer expires, 63 x RTO after the first transmission (189 s from the
 * initial 3 s RTO, 378 slow ticks); the blocked send then fails with
 * WSAECONNABORTED ("The virtual circuit was terminated due to a time-out
 * or other failure", send() in Winsock).
 * A live zero-window receiver is still probed indefinitely; one that
 * vanishes is dropped after six unanswered probes. A killed peer process on
 * a running machine resets the stream: the blocked send and dpwsockx's
 * pending overlapped receive fail with WSAECONNRESET as soon as a segment
 * reaches it. */
static void slow_ticks(void *count) { for(uintptr_t i=0;i<(uintptr_t)count;i++)tcp_slowtmr(); }
/* One tick per core callback: segments the peer sent meanwhile (queued to
 * the same core mailbox) are processed between ticks, as in real time. */
static void slow_ticks_stepped(unsigned count)
{ for(unsigned i=0;i<count;i++)CHECK(tcpip_callback_wait(slow_ticks,(void *)(uintptr_t)1)==ERR_OK); }
static void departed_wait_blocked(struct facade_send_job *j)
{
    uint64_t until=cu_now()+2000;while(!ws_test_blocked() && !atomic_load(&j->done) && cu_now()<until)cu_sleep(1);
    CHECK(ws_test_blocked()==1 && !atomic_load(&j->done));
}
static void departed_wait_done(struct facade_send_job *j,const char *what)
{
    uint64_t until=cu_now()+2000;while(!atomic_load(&j->done) && cu_now()<until)cu_sleep(1);
    if(!atomic_load(&j->done))printf("FAIL departed peer: %s: blocked send still waiting (%u copies of the first segment)\n",what,wire_lost_copies);
    CHECK(atomic_load(&j->done));
}
static void facade_departed_peer(void)
{
    unsigned fds=facade_fd_count(),allocs=ws_test_allocations();pthread_t worker;
    for(unsigned i=0;i<sizeof(stream_sent);i++)stream_sent[i]=(char)(i*11+i/251);
    /* Vanished machine: nothing answers after the handshake. */
    wire_blackhole=true;wire_lost_copies=0;uintptr_t s=facade_wire();
    struct facade_send_job j={.socket=s};CHECK(!pthread_create(&worker,NULL,facade_send_worker,&j));
    departed_wait_blocked(&j);CHECK(wire_lost_copies==1);
    CHECK(tcpip_callback_wait(slow_ticks,(void *)(uintptr_t)370)==ERR_OK);cu_sleep(20);
    if(atomic_load(&j.done) || wire_lost_copies!=6)
        printf("FAIL departed peer: after 370 slow ticks done=%d copies=%u (expected blocked, 6)\n",(int)atomic_load(&j.done),wire_lost_copies);
    CHECK(!atomic_load(&j.done) && wire_lost_copies==6);
    CHECK(tcpip_callback_wait(slow_ticks,(void *)(uintptr_t)20)==ERR_OK);
    departed_wait_done(&j,"vanished machine after 390 slow ticks");facade_send_join(worker);
    if(j.result!=-1 || j.error!=10053 || wire_lost_copies!=7)
        printf("FAIL departed peer: vanished machine send result=%d error=%d copies=%u (expected -1, 10053, 7)\n",j.result,j.error,wire_lost_copies);
    CHECK(j.result==-1 && j.error==10053 && wire_lost_copies==7);
    int error=0,bytes=4;CHECK(!ws_getsockopt(s,0xffff,0x1007,(char *)&error,&bytes));
    CHECK(!closesocket(s));drain();wire_blackhole=false;
    /* Live zero-window receiver: lwIP restarts its probe count on every
     * segment from the peer, so answered probes never end the stream. */
    wire_zero_open=false;wire_zero_probes=0;s=facade_wire();wire_zero_window=true;
    CHECK(ws_send(s,stream_sent,100,0)==100 && ws_send(s,stream_sent+100,100,0)==100);
    uint64_t until=cu_now()+2000;while(!wire_zero_open && cu_now()<until)cu_sleep(1);
    CHECK(wire_zero_open);cu_sleep(20);CHECK(tcpip_callback_wait(core_barrier,NULL)==ERR_OK);
    slow_ticks_stepped(1000);
    error=-1;bytes=4;int option=ws_getsockopt(s,0xffff,0x1007,(char *)&error,&bytes);
    if(option || error || wire_zero_probes!=12)
        printf("FAIL departed peer: live zero window after 1000 slow ticks option=%d error=%d probes=%u (expected 0, 0, 12)\n",option,error,wire_zero_probes);
    CHECK(!option && !error && wire_zero_probes==12);
    /* The receiver then vanishes: six unanswered probes, 120 ticks apart at
     * the last backoff slot, end the stream as six unanswered retransmissions
     * do (the next probe is due 29 ticks after the 12th answered one). */
    wire_zero_window=false;wire_blackhole=true;wire_lost_copies=0;
    slow_ticks_stepped(600);
    error=-1;bytes=4;option=ws_getsockopt(s,0xffff,0x1007,(char *)&error,&bytes);
    if(option || error || wire_lost_copies!=5)
        printf("FAIL departed peer: silent zero window after 600 slow ticks option=%d error=%d probes=%u (expected 0, 0, 5)\n",option,error,wire_lost_copies);
    CHECK(!option && !error && wire_lost_copies==5);
    slow_ticks_stepped(40);
    error=0;bytes=4;option=ws_getsockopt(s,0xffff,0x1007,(char *)&error,&bytes);
    if(option || error!=10060 || wire_lost_copies!=6)
        printf("FAIL departed peer: silent zero window after 640 slow ticks option=%d error=%d probes=%u (expected 0, 10060, 6)\n",option,error,wire_lost_copies);
    CHECK(!option && error==10060 && wire_lost_copies==6);
    CHECK(!closesocket(s));drain();wire_blackhole=false;
    /* Killed peer process, machine still up: the next segment meets RST. */
    wire_blackhole=true;s=facade_wire();CHECK(!ws_test_receive_post(s));
    j=(struct facade_send_job){.socket=s};CHECK(!pthread_create(&worker,NULL,facade_send_worker,&j));
    departed_wait_blocked(&j);wire_reset_data=true;
    CHECK(tcpip_callback_wait(slow_ticks,(void *)(uintptr_t)7)==ERR_OK);
    departed_wait_done(&j,"reset machine");facade_send_join(worker);
    CHECK(j.result==-1 && j.error==10054);
    unsigned got=1;CHECK(ws_test_receive_finish(&got)==10054 && !got);
    CHECK(!closesocket(s));drain();wire_reset_data=false;wire_blackhole=false;
    CHECK(!ws_test_leases() && facade_fd_count()==fds && ws_test_allocations()==allocs);
    puts("PASS fx-dplaylan departed peer: vanished machine ends a blocked send with WSAECONNABORTED at the Windows 98 MaxDataRetries time (6 retransmissions, 378 slow ticks), live zero-window peer probed indefinitely, vanished zero-window peer dropped after 6 unanswered probes, killed process on a running machine resets a blocked send and a pending overlapped WSARecv (WSAECONNRESET)");
}
static void oob_settle(void) { cu_sleep(60);CHECK(tcpip_callback_wait(core_barrier,NULL)==ERR_OK); }
static void facade_oob(void)
{
    uintptr_t l=ws_socket(AF_INET,SOCK_STREAM,0),a=ws_socket(AF_INET,SOCK_STREAM,0);struct ciuki_sockaddr_in t=address(34150);
    CHECK(l!=UINTPTR_MAX && a!=UINTPTR_MAX && !ws_bind(l,&t,16) && !ws_listen(l,1) && !ws_connect(a,&t,16));
    uintptr_t b=ws_accept(l,0,0);CHECK(b!=UINTPTR_MAX);
    char buf[16];uint32_t mark=0,avail=0;int v=1,n=4;struct { int32_t s,us; } tv={2,0};
    CHECK(!ws_setsockopt(a,6,1,(char *)&v,4)); /* TCP_NODELAY: no Nagle wait between the three sends */
    CHECK(!ioctlsocket(b,(int)0x40047307U,&mark) && mark==1);
    CHECK(ws_recv(b,buf,1,1)==-1 && WSAGetLastError()==10022);
    CHECK(ws_send(a,"abc",3,0)==3 && ws_send(a,"!",1,1)==1 && ws_send(a,"def",3,0)==3);oob_settle();
    struct facade_set ex={.count=1,.socket={b}};CHECK(ws_select(0,0,0,&ex,&tv)==1 && ex.count==1);
    CHECK(!ioctlsocket(b,(int)0x40047307U,&mark) && mark==0);
    CHECK(!ioctlsocket(b,(int)0x4004667fU,&avail) && avail==6);
    CHECK(ws_recv(b,buf,1,1|2)==1 && buf[0]=='!');
    CHECK(ws_recv(b,buf,sizeof(buf),0)==3 && !memcmp(buf,"abc",3));
    CHECK(ws_recv(b,buf,1,1)==1 && buf[0]=='!');
    CHECK(!ioctlsocket(b,(int)0x40047307U,&mark) && mark==1);
    ex=(struct facade_set){.count=1,.socket={b}};tv.s=tv.us=0;CHECK(ws_select(0,0,0,&ex,&tv)==0);
    CHECK(ws_recv(b,buf,sizeof(buf),0)==3 && !memcmp(buf,"def",3));
    /* Normal reads skip the urgent byte, which stays queued for MSG_OOB. */
    CHECK(ws_send(a,"xy",2,0)==2 && ws_send(a,"Z",1,1)==1 && ws_send(a,"w",1,0)==1);oob_settle();
    CHECK(ws_recv(b,buf,sizeof(buf),2)==2 && !memcmp(buf,"xy",2));
    CHECK(ws_recv(b,buf,sizeof(buf),0)==2 && !memcmp(buf,"xy",2));
    CHECK(!ioctlsocket(b,(int)0x40047307U,&mark) && mark==0);
    CHECK(ws_recv(b,buf,sizeof(buf),0)==1 && buf[0]=='w');
    CHECK(!ioctlsocket(b,(int)0x40047307U,&mark) && mark==0);
    CHECK(ws_recv(b,buf,1,1)==1 && buf[0]=='Z' && ws_recv(b,buf,1,1)==-1 && WSAGetLastError()==10022);
    /* A newer mark replaces an unread urgent byte; neither returns in-band. */
    CHECK(ws_send(a,"1",1,1)==1 && ws_send(a,"2",1,1)==1 && ws_send(a,"3",1,0)==1);oob_settle();
    CHECK(ws_recv(b,buf,sizeof(buf),0)==1 && buf[0]=='3');
    CHECK(ws_recv(b,buf,1,1)==1 && buf[0]=='2');
    /* SO_OOBINLINE: three reads, MSG_OOB refused, SIOCATMARK always TRUE. */
    CHECK(!ws_setsockopt(b,0xffff,0x100,(char *)&v,4));v=0;CHECK(!ws_getsockopt(b,0xffff,0x100,(char *)&v,&n) && v==1 && n==4);
    CHECK(ws_send(a,"12",2,0)==2 && ws_send(a,"3",1,1)==1 && ws_send(a,"45",2,0)==2);oob_settle();
    CHECK(!ioctlsocket(b,(int)0x40047307U,&mark) && mark==1);
    ex=(struct facade_set){.count=1,.socket={b}};CHECK(ws_select(0,0,0,&ex,&tv)==0);
    CHECK(ws_recv(b,buf,1,1)==-1 && WSAGetLastError()==10022);
    CHECK(ws_recv(b,buf,sizeof(buf),0)==2 && !memcmp(buf,"12",2));
    CHECK(ws_recv(b,buf,sizeof(buf),0)==1 && buf[0]=='3');
    CHECK(ws_recv(b,buf,sizeof(buf),0)==2 && !memcmp(buf,"45",2));
    uintptr_t u=ws_socket(AF_INET,SOCK_DGRAM,0);struct ciuki_sockaddr_in d=address(34151);v=1;
    CHECK(u!=UINTPTR_MAX && ws_sendto(u,"x",1,1,&d,16)==-1 && WSAGetLastError()==10045);
    CHECK(ws_setsockopt(u,0xffff,0x100,(char *)&v,4)==-1 && WSAGetLastError()==10042);
    CHECK(ioctlsocket(u,(int)0x40047307U,&mark)==-1 && WSAGetLastError()==10022);
    CHECK(!closesocket(u) && !closesocket(a) && !closesocket(b) && !closesocket(l));drain();
    puts("PASS Winsock TCP urgent data: MSG_OOB send/recv/peek, mark not spanned, exceptfds, SIOCATMARK, FIONREAD, replacement, SO_OOBINLINE, datagram refusal");
}
static void winsock_tests(void)
{
    ws_test_enter();CHECK(!ws_test_pointer_growth());CHECK(!ws_test_startup());
    nonblocking_timeouts();
    facade_options();facade_q3_loopback();CHECK(!ws_test_catalog());CHECK(!ws_test_wsc());drain();facade_catalog_traffic();facade_pressure();facade_full_close();facade_abortive_idle();facade_linger_keepalive();facade_refused_receive();facade_large_buffers();facade_stream_sends();facade_departed_peer();facade_oob();native_linger_bound();CHECK(!ws_test_async_variants());
    puts("PASS Winsock real catalogue A/W/filter/create and async lookup payload/cancel/window lifetime");
    for(unsigned i=0;i<96;i++) { pthread_t t;CHECK(!pthread_create(&t,NULL,resolver_worker,(void *)(uintptr_t)(i%250+1)));CHECK(!pthread_join(t,NULL)); }
    pthread_t isolated[2];CHECK(!pthread_barrier_init(&resolver_barrier,NULL,3));
    for(unsigned i=0;i<2;i++)CHECK(!pthread_create(&isolated[i],NULL,resolver_parallel,(void *)(uintptr_t)(i+1)));
    pthread_barrier_wait(&resolver_barrier);
    CHECK(((struct facade_host *)ws_gethostbyname("127.0.0.13"))!=NULL);
    pthread_barrier_wait(&resolver_barrier);
    for(unsigned i=0;i<2;i++)CHECK(!pthread_join(isolated[i],NULL));CHECK(!pthread_barrier_destroy(&resolver_barrier));
    CHECK(!ws_test_teb_reuse());ws_test_enter();
    CHECK(!ws_test_leases());
    unsigned baseline=ws_test_allocations();CHECK(baseline<=1);
    for(unsigned i=0;i<3;i++) { struct facade_host *h=ws_gethostbyname("127.0.0.2");CHECK(h && !strcmp(h->name,"127.0.0.2")); }
    puts("PASS Winsock >64 sequential resolver workers, simultaneous result isolation, TEB generation reuse and allocation baselines");
    uintptr_t hooked=ws_socket(AF_INET,SOCK_DGRAM,0);struct ciuki_sockaddr_in a=address(34001);
    hook_calls=0;
    CHECK(hooked!=UINTPTR_MAX && !ws_bind(hooked,&a,16));CHECK(WSASetBlockingHook(facade_hook));char byte;
    CHECK(ws_recv(hooked,&byte,1,0)==-1 && WSAGetLastError()==10004 && hook_calls==1 && !WSAIsBlocking());
    CHECK(ws_recv(hooked,&byte,1,0)==-1 && WSAGetLastError()==10004 && hook_calls==2 && !WSAIsBlocking());
    CHECK(!closesocket(hooked));drain();
    puts("PASS Winsock hook reentrancy, per-thread blocking/cancel and cleanup refusal within hook");
    struct facade_job closed={.socket=ws_socket(AF_INET,SOCK_DGRAM,0)};pthread_t closer_peer;
    a=address(34002);CHECK(closed.socket!=UINTPTR_MAX && !ws_bind(closed.socket,&a,16));
    CHECK(!pthread_create(&closer_peer,NULL,facade_block,&closed));
    uint64_t closing_deadline=cu_now()+3000;while(!ws_test_blocked() && cu_now()<closing_deadline)cu_sleep(1);CHECK(ws_test_blocked()==1);
    CHECK(!closesocket(closed.socket) && !pthread_join(closer_peer,NULL) && closed.result==-1 && closed.error==10004);drain();
    puts("PASS Winsock closesocket cancels a peer's retained blocking call without descriptor reuse");
    CHECK(!ws_test_startup());
    struct facade_job jobs[4]={0};pthread_t peers[4];
    for(unsigned i=0;i<4;i++) {
        jobs[i].kind=i;jobs[i].socket=ws_socket(AF_INET,i==1 || i==2?SOCK_STREAM:SOCK_DGRAM,0);CHECK(jobs[i].socket!=UINTPTR_MAX);
        if(i!=2) { a=address(34010+i);CHECK(!ws_bind(jobs[i].socket,&a,16)); }
        if(i==1)CHECK(!ws_listen(jobs[i].socket,1));
        CHECK(!pthread_create(&peers[i],NULL,facade_block,&jobs[i]));
    }
    uint64_t until=cu_now()+3000;while(ws_test_blocked()!=4 && cu_now()<until)cu_sleep(1);CHECK(ws_test_blocked()==4);
    CHECK(!WSACleanup() && ws_test_blocked()==4); /* intermediate reference */
    CHECK(!WSACleanup() && !ws_test_leases() && !ws_test_allocations());
    CHECK(!ws_test_startup());
    for(unsigned i=0;i<4;i++) { CHECK(!pthread_join(peers[i],NULL));CHECK(jobs[i].result==-1 && jobs[i].error==10004 && atomic_load(&jobs[i].done)); }
    CHECK(!WSACleanup());drain();CHECK(!ws_test_allocations());
    puts("PASS Winsock blocked recv/accept/connect/select: reference count, final cancel/drain, restart generation and fd/alloc baselines");
    CHECK(!ws_test_startup());dns_drop=true;struct facade_job lookup={.kind=4};pthread_t resolver;
    CHECK(!pthread_create(&resolver,NULL,facade_block,&lookup));until=cu_now()+3000;
    while(!ws_test_blocked() && cu_now()<until)cu_sleep(1);CHECK(ws_test_blocked()==1);
    CHECK(!WSACleanup() && !ws_test_startup());CHECK(!pthread_join(resolver,NULL) && lookup.result==10004);
    CHECK(!WSACleanup() && !ws_test_allocations());dns_drop=false;drain();
    puts("PASS Winsock cancellable getaddrinfo: DNS token and result publication drained before restart");
    CHECK(!ws_test_startup());wire_blackhole=true;
    CHECK(facade_wire()!=UINTPTR_MAX);unsigned resets=wire_resets;
    CHECK(!WSACleanup());drain();CHECK(wire_resets>resets);wire_blackhole=false;
    puts("PASS final WSACleanup resets an idle established stream");
    CHECK(!ws_test_startup());wire_blackhole=true;
    struct facade_job closing={.kind=5,.socket=facade_wire()};pthread_t close_worker;
    uint16_t long_linger[2]={1,30};CHECK(!ws_setsockopt(closing.socket,0xffff,0x80,(char *)long_linger,4));
    CHECK(ws_send(closing.socket,"pending",7,0)==7 && !pthread_create(&close_worker,NULL,facade_block,&closing));
    until=cu_now()+3000;while(!ws_test_blocked() && cu_now()<until)cu_sleep(1);CHECK(ws_test_blocked()==1);resets=wire_resets;
    CHECK(!WSACleanup() && !ws_test_startup());CHECK(!pthread_join(close_worker,NULL) && closing.result==-1 && closing.error==10004);
    CHECK(!WSACleanup());drain();CHECK(wire_resets>resets);wire_blackhole=false;
    puts("PASS final WSACleanup cancels a 30-second linger close and resets its transferred native descriptor");
    for(unsigned kind=0;kind<6;kind++) {
        CHECK(!ws_test_startup());unsigned fds=facade_fd_count();
        struct facade_job victim={.kind=kind};pthread_t worker;dns_drop=true;
        if(kind==5) {
            wire_blackhole=true;victim.socket=facade_wire();
            CHECK(!ws_setsockopt(victim.socket,0xffff,0x80,(char *)long_linger,4) && ws_send(victim.socket,"pending",7,0)==7);
        } else if(kind!=4) {
            victim.socket=ws_socket(AF_INET,kind==1 || kind==2?SOCK_STREAM:SOCK_DGRAM,0);
            a=address(34020+kind);CHECK(victim.socket!=UINTPTR_MAX && !ws_bind(victim.socket,&a,16));
            if(kind==1)CHECK(!ws_listen(victim.socket,1));
        }
        CHECK(!pthread_create(&worker,NULL,facade_block,&victim));until=cu_now()+3000;
        while(!ws_test_blocked() && cu_now()<until)cu_sleep(1);CHECK(ws_test_blocked()==1);
        unsigned token=ws_test_dns_token(victim.tid);if(kind==4)CHECK(token);
        /* No ExitThread/DLL detach: the native victim is stopped before
         * kernel32's external cleanup callout reclaims its ownership. */
        void *status=0;CHECK(!pthread_cancel(worker) && !pthread_join(worker,&status) && status==PTHREAD_CANCELED);
        CHECK(!atomic_load(&victim.done));ws_test_terminated(victim.tid);
        if(token) {
            struct ciuki_resolve_query q={.size=sizeof(q),.version=2,.action=CIUKI_RESOLVE_POLL,.token=token};
            CHECK(net_resolve_query(&client,&q,NULL)==-EINVAL);
        }
        CHECK(!ws_test_leases() && !ws_test_allocations());
        CHECK(!WSACleanup() && !ws_test_startup() && !WSACleanup());drain();
        CHECK(facade_fd_count()==fds);dns_drop=false;wire_blackhole=false;
    }
    puts("PASS Winsock terminated recv/accept/connect/select/DNS/linger workers: no detach, DNS token invalidation, cleanup/restart, fd/allocation baselines");
    facade_self_termination();
    ws_test_exit();CHECK(!ws_test_pointer_tables());
    puts("PASS Winsock host pointer tokens: 1025 distinct addresses survive growth, stable round trips, normal/cancelled thread tables reclaimed");
}
