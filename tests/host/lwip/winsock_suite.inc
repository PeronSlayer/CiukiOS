/* Ownership and transport proof through wsock.c and the pinned native stack. */
#include "winsock_adapter.inc"
extern void ws_test_enter(void),ws_test_exit(void),ws_test_step(void);
extern unsigned ws_test_allocations(void),ws_test_blocked(void),ws_test_leases(void);
extern int ws_test_startup(void),ws_test_async_variants(void),ws_test_catalog(void);
extern int ws_test_teb_reuse(void);
extern uintptr_t ws_test_catalog_socket(unsigned);
extern int WSACleanup(void),WSAGetLastError(void),WSAIsBlocking(void),WSACancelBlockingCall(void);
extern void *WSASetBlockingHook(void *);
extern uintptr_t ws_socket(int,int,int),ws_accept(uintptr_t,void *,int *);
extern int closesocket(uintptr_t),ws_bind(uintptr_t,const void *,int),ws_connect(uintptr_t,const void *,int),ws_listen(uintptr_t,int);
extern int ws_recv(uintptr_t,char *,int,int),ws_send(uintptr_t,const char *,int,int);
extern int ws_getsockname(uintptr_t,void *,int *),ws_sendto(uintptr_t,const char *,int,int,const void *,int);
extern int ioctlsocket(uintptr_t,int,uint32_t *);
extern int ws_setsockopt(uintptr_t,int,int,const char *,int),ws_getsockopt(uintptr_t,int,int,char *,int *);
struct facade_set { uint32_t count;uintptr_t socket[64]; };
extern int ws_select(int,struct facade_set *,struct facade_set *,struct facade_set *,const void *);
extern void *ws_gethostbyname(const char *);
extern int ws_getaddrinfo(const char *,const char *,const void *,void **);
extern void ws_freeaddrinfo(void *);
struct facade_host { char *name,**aliases;int16_t family,length;char **addresses; };
struct facade_job { unsigned kind;uintptr_t socket;int result,error;_Atomic int done; };
static void *facade_block(void *arg)
{
    struct facade_job *j=arg;ws_test_enter();char byte=0;
    if(j->kind==0)j->result=ws_recv(j->socket,&byte,1,0);
    if(j->kind==1)j->result=(int)ws_accept(j->socket,0,0);
    if(j->kind==2) { struct ciuki_sockaddr_in a={.family=AF_INET,.port=PP_HTONS(443),.address=PP_HTONL(0xc0000201)};j->result=ws_connect(j->socket,&a,16); }
    if(j->kind==3) { struct facade_set set={.count=1,.socket={j->socket}};j->result=ws_select(0,&set,0,0,0); }
    if(j->kind==4) { void *answer=0;j->result=ws_getaddrinfo("cancelled-winsock.test","80",0,&answer);if(answer)ws_freeaddrinfo(answer); }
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
        CHECK(!ws_getsockopt(s,0xffff,opts[i],(char *)&value,&n) && n==4 && value==(i==2?1:11680));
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
            CHECK(closesocket(s)==-1 && WSAGetLastError()==10035);
            int type=0,bytes=4;CHECK(!ws_getsockopt(s,0xffff,0x1008,(char *)&type,&bytes) && type==SOCK_STREAM);
            nonblock=0;CHECK(!ioctlsocket(s,(int)0x8004667eU,&nonblock));start=cu_now();
        }
        CHECK(!closesocket(s));if(linger)CHECK(cu_now()-start>=900 && cu_now()-start<3000);drain();CHECK(wire_resets>resets);
    }
    uintptr_t s=facade_wire();int on=1;CHECK(!ws_setsockopt(s,0xffff,8,(char *)&on,4));
    CHECK(tcpip_callback_wait(keepalive_expire,NULL)==ERR_OK);
    int error=0,bytes=4;CHECK(!ws_getsockopt(s,0xffff,0x1007,(char *)&error,&bytes) && error==10060);
    CHECK(!closesocket(s));drain();wire_blackhole=false;
    puts("PASS Winsock listener linger layouts, pending-data abortive/one-second linger RST; real keepalive timer exhaustion on silent peer");
}
static void winsock_tests(void)
{
    ws_test_enter();CHECK(!ws_test_startup());
    facade_options();CHECK(!ws_test_catalog());drain();facade_catalog_traffic();facade_pressure();facade_linger_keepalive();CHECK(!ws_test_async_variants());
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
}
